"""Repeated benchmarks launch real isolated processes and retain failed evidence."""
from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

from test_performance_sessions import ROOT

import compare_performance_sessions as comparison
import performance_benchmark_runner as runner


# A real subprocess writes the production capture shape through the same helpers
# used by loader/comparison tests. No game/GPU, shell quoting or launch mock is
# involved. The shared exclusive lock detects concurrent benchmark launches.
FAKE_GAME = r'''
import argparse
import hashlib
import json
from pathlib import Path
import sys
import time

sys.path.insert(0, TESTS_DIRECTORY)
from test_performance_sessions import make_session, attach_replay, attach_solution_replay

p = argparse.ArgumentParser()
p.add_argument('--fake-label', required=True)
p.add_argument('--fake-log', type=Path, required=True)
p.add_argument('--fake-lock', type=Path, required=True)
p.add_argument('--fake-mode', default='success')
p.add_argument('--fake-source-route', type=Path)
p.add_argument('--fake-source-solution', type=Path)
p.add_argument('--fake-target-executable', type=Path)
p.add_argument('--save-directory', type=Path, required=True)
p.add_argument('--performance-session', type=Path, required=True)
p.add_argument('--solution-route', type=Path)
p.add_argument('--replay-route', type=Path)
p.add_argument('--solutions-directory', type=Path)
args, unknown = p.parse_known_args()
route = args.solution_route or args.replay_route
past = [json.loads(line) for line in args.fake_log.read_text().splitlines()] if args.fake_log.exists() else []
ordinal = sum(row['event'] == 'start' and row['label'] == args.fake_label for row in past) + 1
def log(event, **fields):
 with args.fake_log.open('a', encoding='utf-8') as target:
  target.write(json.dumps(dict(event=event, label=args.fake_label, ordinal=ordinal, **fields)) + '\n')
try:
 with args.fake_lock.open('x') as lock:
  lock.write(args.fake_label)
except FileExistsError:
 log('concurrent_launch')
 raise SystemExit(91)
log('start', cwd=str(Path.cwd()), save=str(args.save_directory), capture=str(args.performance_session),
    route=str(route), route_sha256=hashlib.sha256(route.read_bytes()).hexdigest(),
    solutions=str(args.solutions_directory) if args.solutions_directory else None,
    unknown=unknown)
args.save_directory.mkdir(parents=True, exist_ok=True)
(args.save_directory / 'fake-profile.json').write_text('{"scratch":true}', encoding='utf-8')
print('fake stdout ' + args.fake_label, flush=True)
print('fake stderr ' + args.fake_label, file=sys.stderr, flush=True)
mode = args.fake_mode
if mode == 'nonzero_after_one' and ordinal == 1:
 mode = 'success'
try:
 if mode == 'timeout':
  time.sleep(30)
 if mode in ('nonzero', 'nonzero_after_one'):
  raise SystemExit(17)
 if mode != 'missing':
  args.performance_session.mkdir(parents=True, exist_ok=True)
  for index in range(2 if mode == 'multiple' else 1):
   directory = make_session(args.performance_session, 'session-fake-' + str(index),
      [10.0 if args.fake_label == 'before' else 5.0] * 120,
      complete=mode != 'incomplete')
   result = {'status': 'diverged', 'reason': 'fake divergent state'} if mode == 'divergent' else {}
   if args.solution_route:
    route_document = json.loads(route.read_text())
    payload = bytearray()
    for screen in route_document['screens']:
     location = ('level' + str(screen['level']) + '/screen' + str(screen['screen'])).encode()
     solution = (args.solutions_directory / ('level' + str(screen['level']) + '-screen' + str(screen['screen']) + '.solution')).read_bytes()
     payload.extend(str(len(location)).encode() + b':' + location + str(len(solution)).encode() + b':' + solution)
    digest = 0xcbf29ce484222325
    for byte in payload:
     digest = ((digest ^ byte) * 0x100000001b3) & ((1 << 64) - 1)
    attach_solution_replay(directory,
      metadata={'route_solution_count': '1', 'route_solutions_fingerprint': format(digest, '016x')},
      result=dict(expected_solutions=1, completed_solutions=1, **result))
   else:
    attach_replay(directory, metadata={'route_id': '9999999999999999'} if mode == 'wrong_route_fingerprint' else None, result=result)
 if mode == 'change_script':
  source = Path(__file__)
  source.write_text(source.read_text(encoding='utf-8') + '\n# changed after launch\n', encoding='utf-8')
 if mode == 'change_route':
  args.fake_source_route.write_text(args.fake_source_route.read_text() + '\n ', encoding='utf-8')
 if mode == 'change_solution':
  args.fake_source_solution.write_bytes(args.fake_source_solution.read_bytes() + b'\nchanged')
 if mode == 'change_route_snapshot':
  route.write_text(route.read_text() + '\n ', encoding='utf-8')
 if mode == 'change_solution_snapshot':
  selected = args.solutions_directory / 'level0-screen0.solution'
  selected.write_bytes(selected.read_bytes() + b'\nchanged snapshot')
 if mode == 'change_executable':
  with args.fake_target_executable.open('ab') as target:
   target.write(b'changed executable bytes')
 time.sleep(.005)
 log('finish')
finally:
 args.fake_lock.unlink(missing_ok=True)
'''


class BenchmarkRunnerTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="sokoban benchmark tests ")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.route = self.root / "route with spaces.json"
        self.route.write_text(json.dumps({"schema": "sokoban.performance.solution_route", "schema_version": 1,
            "name": "Portable test route", "random_seed": 123, "screens": [{"level": 0, "screen": 0}]}), encoding="utf-8")
        self.solutions = self.root / "selected solutions"
        self.solutions.mkdir()
        self.solution = self.solutions / "level0-screen0.solution"
        self.solution.write_text("selected solution fixture bytes\n", encoding="utf-8")
        self.log = self.root / "process events.jsonl"
        self.lock = self.root / "active process.lock"
        self.scripts = {}
        self.executables = {}
        environment = {"PYTHONHOME": sys.base_prefix}
        if os.name != "nt":
            environment["LD_LIBRARY_PATH"] = str(Path(sys.base_prefix) / "lib") + os.pathsep + os.environ.get("LD_LIBRARY_PATH", "")
        self.environment = mock.patch.dict(os.environ, environment)
        self.environment.start()
        self.addCleanup(self.environment.stop)
        for side in ("before", "after"):
            directory = self.root / (side + " build with spaces")
            directory.mkdir()
            script = directory / "fake game.py"
            script.write_text("TESTS_DIRECTORY = " + repr(str(ROOT / "tests")) + "\n" + FAKE_GAME, encoding="utf-8")
            self.scripts[side] = script
            executable = directory / Path(sys.executable).name
            shutil.copy2(sys.executable, executable)
            self.executables[side] = executable
            if os.name == "nt":
                for source in {Path(sys.executable).parent, Path(sys.base_prefix)}:
                    for pattern in ("python*.dll", "vcruntime*.dll"):
                        for library in source.glob(pattern):
                            shutil.copy2(library, directory / library.name)
            assets = directory / "assets"
            assets.mkdir()
            (assets / "manifest.json").write_text("{}", encoding="utf-8")
            (assets / "content.index").write_bytes(b"fake content index bytes")
            normal = directory / "ordinary save data"
            normal.mkdir()
            (normal / "profile.json").write_text("untouched", encoding="utf-8")

    def build(self, side, mode="success"):
        arguments = (str(self.scripts[side]), "--fake-label", side,
            "--fake-log", str(self.log), "--fake-lock", str(self.lock), "--fake-mode", mode,
            "--fake-source-route", str(self.route), "--fake-source-solution", str(self.solution),
            "--fake-target-executable", str(self.executables["after"]))
        return runner.BuildSpec(self.executables[side], self.scripts[side].parent, arguments)

    def options(self, **values):
        defaults = dict(output=self.root / "benchmark output", route=self.route, route_kind="solution",
            runs=2, warmup_runs=0, timeout_seconds=10, cooldown_seconds=0,
            solutions_directory=self.solutions, comparison_options=comparison.ComparisonOptions())
        defaults.update(values)
        return runner.BenchmarkOptions(**defaults)

    def run_benchmarks(self, before="success", after="success", **options):
        return runner.run_benchmarks(self.build("before", before), self.build("after", after), self.options(**options))

    def events(self):
        return [json.loads(line) for line in self.log.read_text().splitlines()] if self.log.exists() else []

    def persisted(self):
        return json.loads((self.root / "benchmark output" / "manifest.json").read_text())

    def journal(self):
        return [json.loads(line) for line in (self.root / "benchmark output" / "journal.jsonl").read_text().splitlines()]

    def test_alternating_order_sequential_launches_and_warmups_excluded(self):
        result = self.run_benchmarks(runs=3, warmup_runs=1)
        self.assertEqual(result["status"], "complete", result.get("error"))
        events = self.events()
        self.assertEqual([event["event"] for event in events], ["start", "finish"] * 8)
        measured = [run for run in result["runs"] if run["phase"] == "measurement"]
        self.assertEqual([run["side"] for run in measured], ["after", "before", "before", "after", "after", "before"])
        self.assertEqual(len([run for run in result["runs"] if run["phase"] == "warmup"]), 2)
        self.assertTrue(all(run["status"] == "verified" for run in result["runs"]))
        app = result["comparison"]["groups"][0]["metrics"]["application"]
        self.assertEqual((app["before"]["runs"], app["after"]["runs"]), (3, 3))
        self.assertEqual((app["before"]["samples"], app["after"]["samples"]), (360, 360))
        self.assertEqual(app["before"]["run_values"], [10, 10, 10])
        self.assertEqual(self.persisted()["status"], "complete")
        self.assertGreaterEqual(len(self.journal()), len(events))

    def test_spaces_snapshots_isolated_saves_and_captured_logs(self):
        result = self.run_benchmarks(runs=1)
        self.assertEqual(result["status"], "complete", result.get("error"))
        starts = [event for event in self.events() if event["event"] == "start"]
        self.assertEqual(len({event["save"] for event in starts}), 2)
        self.assertEqual(len({event["capture"] for event in starts}), 2)
        for event in starts:
            self.assertEqual(Path(event["cwd"]), self.scripts[event["label"]].parent)
            self.assertNotEqual(Path(event["route"]), self.route)
            self.assertEqual(Path(event["route"]).read_bytes(), self.route.read_bytes())
            self.assertNotEqual(Path(event["solutions"]), self.solutions)
            self.assertEqual((Path(event["solutions"]) / self.solution.name).read_bytes(), self.solution.read_bytes())
            self.assertTrue((self.root / "benchmark output") in Path(event["save"]).parents)
            self.assertEqual((self.scripts[event["label"]].parent / "ordinary save data/profile.json").read_text(), "untouched")
        contents = [path.read_text(encoding="utf-8", errors="replace") for path in (self.root / "benchmark output").rglob("*.log")]
        self.assertTrue(any("fake stdout before" in value for value in contents))
        self.assertTrue(any("fake stderr after" in value for value in contents))

    def test_failure_modes_retain_journal_and_prevent_partial_comparison(self):
        for mode in ("nonzero", "incomplete", "divergent", "missing", "multiple"):
            with self.subTest(mode=mode):
                output = self.root / ("failure " + mode)
                result = self.run_benchmarks(before=mode, output=output)
                self.assertEqual(result["status"], "failed", result.get("error"))
                self.assertIsNone(result.get("comparison"))
                self.assertTrue(any(run["status"] == "failed" for run in result["runs"]))
                manifest = json.loads((output / "manifest.json").read_text())
                self.assertEqual(manifest["status"], "failed")
                journal = (output / "journal.jsonl").read_text().splitlines()
                self.assertGreaterEqual(len(journal), 2)
                self.assertTrue(all(isinstance(json.loads(line), dict) for line in journal))
                self.assertFalse((output / "comparison.json").exists())

    def test_timeout_terminates_child_and_keeps_partial_logs(self):
        result = self.run_benchmarks(before="timeout", timeout_seconds=.6)
        self.assertEqual(result["status"], "failed", result.get("error"))
        self.assertIsNone(result.get("comparison"))
        self.assertTrue(any("exceeded" in str(run.get("error", "")).lower() for run in result["runs"]))
        self.assertTrue(any(run.get("returncode") is not None for run in result["runs"]))
        self.assertEqual([row["event"] for row in self.events()], ["start"])
        self.assertEqual(self.persisted()["status"], "failed")

    def test_partial_measurements_survive_later_nonzero_exit(self):
        result = self.run_benchmarks(after="nonzero_after_one", runs=3)
        self.assertEqual(result["status"], "failed", result.get("error"))
        self.assertIsNone(result.get("comparison"))
        self.assertGreaterEqual(len([run for run in result["runs"] if run["status"] == "verified"]), 2)
        for run in result["runs"]:
            if run["status"] == "verified":
                self.assertTrue((Path(run["session"]) / "manifest.json").is_file())
        self.assertEqual(self.persisted()["status"], "failed")
        self.assertTrue(self.journal())

    def test_changed_executable_argument_or_consumed_snapshot_blocks_suite(self):
        for mode in ("change_script", "change_route_snapshot", "change_solution_snapshot", "change_executable"):
            with self.subTest(mode=mode):
                self.log.unlink(missing_ok=True)
                result = self.run_benchmarks(before=mode, output=self.root / ("change " + mode))
                self.assertEqual(result["status"], "failed", result.get("error"))
                self.assertIsNone(result.get("comparison"))
                self.assertEqual(len([row for row in self.events() if row["event"] == "start"]), 1)
                self.log.unlink()

    def test_source_edits_after_snapshot_do_not_change_consumed_route(self):
        for mode in ("change_route", "change_solution"):
            with self.subTest(mode=mode):
                self.log.unlink(missing_ok=True)
                route_before = self.route.read_bytes()
                solution_before = self.solution.read_bytes()
                result = self.run_benchmarks(before=mode, output=self.root / ("source edit " + mode), runs=1)
                self.assertEqual(result["status"], "complete", result.get("error"))
                starts = [event for event in self.events() if event["event"] == "start"]
                self.assertEqual(len(starts), 2)
                self.assertTrue(all(Path(event["route"]).read_bytes() == route_before for event in starts))
                self.assertTrue(all((Path(event["solutions"]) / self.solution.name).read_bytes() == solution_before for event in starts))
                self.log.unlink()

    def test_replay_route_expected_count_and_fingerprint_bindings(self):
        self.route.write_text(json.dumps({"schema": "sokoban.gameplay.route", "schema_version": 1,
            "payload_fingerprint": "0123456789abcdef", "content_fingerprint": "1111111111111111",
            "initial_state_fingerprint": "2222222222222222", "settings_fingerprint": "3333333333333333",
            "frame_count": 120, "frames": [{}] * 120}), encoding="utf-8")
        result = self.run_benchmarks(route_kind="replay", runs=1)
        self.assertEqual(result["status"], "complete", result.get("error"))
        self.assertEqual(result["comparison"]["route_provenance"]["mode"], "verified_replay")
        result = self.run_benchmarks(before="wrong_route_fingerprint", route_kind="replay", runs=1,
                                     output=self.root / "wrong raw route binding")
        self.assertEqual(result["status"], "failed", result.get("error"))
        self.assertIsNone(result["comparison"])
        self.assertIn("route_id", result["error"])

    def test_keyboard_interrupt_terminates_launched_process_and_persists_cancelled(self):
        original_wait = subprocess.Popen.wait
        interrupted = False
        def interrupt_once(process, *args, **kwargs):
            nonlocal interrupted
            if not interrupted:
                interrupted = True
                raise KeyboardInterrupt
            return original_wait(process, *args, **kwargs)
        with mock.patch.object(subprocess.Popen, "wait", interrupt_once):
            result = self.run_benchmarks(before="timeout")
        self.assertEqual(result["status"], "cancelled", result.get("error"))
        self.assertIsNone(result["comparison"])
        self.assertEqual(result["runs"][0]["status"], "cancelled")
        self.assertIsNotNone(result["runs"][0]["returncode"])
        self.assertTrue(all(run["status"] == "not_run" for run in result["runs"][1:]))
        self.assertEqual(self.persisted()["status"], "cancelled")
        self.assertEqual(self.journal()[-1]["event"], "experiment_cancelled")

    def test_reserved_game_options_rejected_before_launch(self):
        before = self.build("before")
        overridden = runner.BuildSpec(before.executable, before.cwd, before.arguments + ("--save-directory", "ordinary-save"))
        with self.assertRaises(ValueError):
            runner.run_benchmarks(overridden, self.build("after"), self.options())
        self.assertEqual(self.events(), [])

    def test_completed_batch_preserves_inconclusive_comparison_guards(self):
        result = self.run_benchmarks(runs=1,
            comparison_options=comparison.ComparisonOptions(min_samples=121, statistic="tail1_mean"))
        self.assertEqual(result["status"], "complete", result.get("error"))
        self.assertEqual(result["comparison"]["overall"]["verdict"], "inconclusive")
        app = result["comparison"]["groups"][0]["metrics"]["application"]
        self.assertEqual(app["verdict"], "uncertain")
        self.assertEqual(app["before"]["statistic_samples"], 2)
        self.assertTrue((self.root / "benchmark output/comparison/comparison.json").is_file())

    def test_no_clobber_refuses_existing_output_before_launch(self):
        directory = self.root / "benchmark output"
        directory.mkdir()
        marker = directory / "unrelated.txt"
        marker.write_text("keep")
        with self.assertRaises((ValueError, FileExistsError)):
            self.run_benchmarks(runs=1)
        self.assertEqual(marker.read_text(), "keep")
        self.assertEqual(self.events(), [])

    def test_cli_failed_asset_preflight_still_writes_readable_report(self):
        (self.executables["before"].parent / "assets" / "manifest.json").unlink()
        command = [sys.executable, str(ROOT / "tools/run_performance_benchmarks.py"),
            "--before-exe", str(self.executables["before"]),
            "--after-exe", str(self.executables["after"]),
            "--solution-route", str(self.route), "--solutions-directory", str(self.solutions),
            "--runs", "1", "--warmup-runs", "0", "--output", str(self.root / "benchmark output")]
        completed = subprocess.run(command, capture_output=True, text=True, timeout=15)
        self.assertEqual(completed.returncode, 2, completed.stderr)
        result = json.loads(completed.stdout)
        self.assertEqual(result["status"], "failed")
        self.assertIn("manifest.json", result["error"])
        report = Path(result["markdown"]).read_text(encoding="utf-8")
        self.assertIn("Execution: **failed**", report)
        self.assertIn("unavailable", report)
        self.assertEqual(self.events(), [])

    def test_real_cli_with_copied_python_runtime_and_assets(self):
        command = [sys.executable, str(ROOT / "tools/run_performance_benchmarks.py"),
            "--before-exe", str(self.executables["before"]), "--after-exe", str(self.executables["after"]),
            "--before-cwd", str(self.scripts["before"].parent), "--after-cwd", str(self.scripts["after"].parent),
            "--solution-route", str(self.route), "--solutions-directory", str(self.solutions),
            "--runs", "1", "--warmup-runs", "0", "--timeout-seconds", "10",
            "--output", str(self.root / "benchmark output"), "--statistic", "tail5_mean"]
        for side in ("before", "after"):
            command.extend("--" + side + "-arg=" + argument for argument in self.build(side).arguments)
        run = subprocess.run(command, capture_output=True, text=True, timeout=30)
        self.assertEqual(run.returncode, 0, run.stderr + run.stdout)
        summary = json.loads(run.stdout)
        self.assertEqual(summary["status"], "complete")
        self.assertEqual(self.persisted()["status"], "complete")
        report = self.root / "benchmark output"
        self.assertTrue((report / "benchmark.md").is_file())
        self.assertTrue((report / "comparison/comparison.md").is_file())
        markdown = (report / "benchmark.md").read_text(encoding="utf-8")
        manifest = self.persisted()
        for side in ("before", "after"):
            self.assertIn(manifest["builds"][side]["assets"]["sha256"], markdown)
        self.assertIn("gameplay / 5 / 3 / models_available", markdown)
        payload = json.loads((report / "comparison/comparison.json").read_text())
        self.assertEqual(payload["groups"][0]["metrics"]["application"]["before"]["statistic_samples"], 6)
        self.assertEqual([event["event"] for event in self.events()], ["start", "finish", "start", "finish"])


if __name__ == "__main__":
    unittest.main()
