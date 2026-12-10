"""Exact tail populations, original-frame attribution and optional trace limits."""
from __future__ import annotations

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from test_performance_sessions import ROOT, make_session, _write_json, _write_jsonl

import analyze_performance_outliers as analyzer
import compare_performance_sessions as comparison
import performance_session_data as data
from performance_session_statistics import metric_statistics


def rows(directory):
    return [json.loads(line) for line in (directory / "frames.jsonl").read_text().splitlines()]


def archive(directory, *, complete=False, status="available"):
    index = {"schema": "sokoban.performance.outliers", "schema_version": 1,
             "trace_file": "outliers.trace.json", "policy": {"top_k_per_metric": 8},
             "snapshot_records": {"accepted": 200, "written": 200, "dropped": 0, "failed": 0},
             "candidates": [{"metric": "cpu_effect_scope_max", "frame_id": 3, "row_frame_id": 3,
                              "ms": 8, "scope_name": "Effects.smoke", "scope_origin_frame_id": 2,
                              "window_frame_ids": [2, 3, 4], "trace_frame_ids": [3]}],
             "cpu_frames": [{"frame_id": 3, "status": status, "trace_available": status == "available",
                             "complete": complete, "source_events": 2048, "retained_events": 1,
                             "truncated_events": 2047, "output_truncated_events": 0,
                             "dropped_events": 0, "truncated_names": 0, "truncated_threads": 0}]}
    _write_json(directory / "outliers.json", index)
    _write_json(directory / "outliers.trace.json", {"traceEvents": [
        {"ph": "M", "name": "thread_name", "args": {"name": "Worker"}},
        {"ph": "X", "name": "Frame 3", "cat": "frame", "ts": 0, "dur": 10000,
         "tid": 0, "args": {"frame_id": 3}},
        {"ph": "X", "name": "Effects.smoke", "cat": "cpu", "ts": -1000, "dur": 8000,
         "tid": 2, "args": {"frame_id": 3, "origin_frame_id": 2}}]})


class TailStatisticsTests(unittest.TestCase):
    def test_exact_tail_count_rounding_and_nearest_rank(self):
        result = metric_statistics(list(range(1, 102)))
        self.assertEqual(result["tail5_samples"], 6)
        self.assertEqual(result["tail1_samples"], 2)
        self.assertEqual(result["tail5_mean"], 98.5)
        self.assertEqual(result["tail1_mean"], 100.5)
        self.assertEqual(result["p95"], 96)
        self.assertEqual(result["p99"], 100)
        self.assertNotEqual(result["p95"], result["tail5_mean"])

    def test_tiny_populations_zero_and_large_finite_samples(self):
        self.assertEqual(metric_statistics([0])["tail1_mean"], 0)
        self.assertEqual(metric_statistics([0])["tail5_samples"], 1)
        self.assertEqual(metric_statistics([]), {})
        self.assertEqual(metric_statistics([1e308, 1e308])["mean"], 1e308)
        for values in ([True], [float("nan")], [float("inf")], [-1]):
            with self.assertRaises(ValueError):
                metric_statistics(values)


class OutlierTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def test_ties_choose_exact_k_by_original_frame_id_and_whole_capture(self):
        path = make_session(self.root, "ties", [10] * 201, ids=range(400, 601))
        result = analyzer.analyze_session(path, analyzer.OutlierOptions(metrics=("application",)))
        metric = result["metrics"]["application"]
        self.assertEqual(metric["tails"]["5"]["samples"], 11)
        self.assertEqual(metric["tails"]["1"]["frame_ids"], [400, 401, 402])
        self.assertEqual(metric["tails"]["5"]["frame_ids"], list(range(400, 411)))
        self.assertEqual(metric["valid_samples"], 201)
        self.assertEqual(metric["tails"]["1"]["trace_coverage"]["traced_frames"], 0)
        self.assertEqual(result["numeric_integrity"], "valid")

    def test_interval_culprit_and_delayed_gpu_join_are_distinct(self):
        path = make_session(self.root, "interval", [1, 2, 100], ids=[70, 71, 72],
                            scenes=[("gameplay", 1, -1), ("gameplay", 1, -1), ("gameplay", 2, -1)])
        raw = rows(path)
        for row in raw:
            if row["type"] == "gpu_frame":
                row["frame_ms"] = row["frame_id"]
        _write_jsonl(path / "frames.jsonl", raw[:3] + list(reversed(raw[3:])))
        result = analyzer.analyze_session(path, analyzer.OutlierOptions(top_frames=1, neighbors=1))
        slow = result["metrics"]["start_to_start_interval"]["outliers"][0]
        self.assertEqual((slow["frame_id"], slow["row_frame_id"]), (71, 72))
        self.assertEqual(slow["neighbor_frame_ids"], [70, 71, 72])
        self.assertEqual(slow["row_context"]["puzzle"], 2)
        self.assertEqual(result["frames"]["71"]["gpu"]["frame_ms"], 71)
        self.assertEqual(result["frames"]["71"]["puzzle"], 1)

    def test_interval_selection_applies_to_culprit_not_ending_row(self):
        path = make_session(self.root, "filter", [1, 10, 100], scenes=[("gameplay", 1, -1), ("gameplay", 2, -1), ("gameplay", 3, -1)])
        result = analyzer.analyze_session(path, analyzer.OutlierOptions(metrics=("start_to_start_interval",), puzzle=2))
        self.assertEqual(result["metrics"]["start_to_start_interval"]["tails"]["1"]["frame_ids"], [2])
        self.assertEqual(result["metrics"]["start_to_start_interval"]["statistics"]["max"], 100)
        result = analyzer.analyze_session(path, analyzer.OutlierOptions(metrics=("start_to_start_interval",), warmup_frames=2))
        self.assertEqual(result["metrics"]["start_to_start_interval"]["valid_samples"], 0)

    def test_unattributable_interval_is_excluded_and_reported(self):
        path = make_session(self.root, "broken", [1, 2, 100])
        raw = rows(path)
        raw[2]["interval_frame_id"] = 1
        _write_jsonl(path / "frames.jsonl", raw)
        result = analyzer.analyze_session(path)
        self.assertEqual(result["metrics"]["start_to_start_interval"]["unattributed_intervals"], 1)
        self.assertEqual(result["metrics"]["start_to_start_interval"]["statistics"]["max"], 2)
        self.assertTrue(any(issue["code"] == "interval_unattributed" for issue in result["issues"]))

    def test_partial_gpu_phase_independent_of_whole_frame_and_missing_never_zero(self):
        path = make_session(self.root, "partial", [1, 2, 3])
        raw = rows(path)
        raw[3]["available"] = False
        raw[3]["frame_ms"] = None
        raw[3]["phases"][7].update(executed=True, available=True, ms=8)
        raw[4]["phases"][7].update(executed=True, available=False, ms=None)
        _write_jsonl(path / "frames.jsonl", raw)
        result = analyzer.analyze_session(path, analyzer.OutlierOptions(metrics=("gpu.scene_particles", "gpu_frame")))
        self.assertEqual(result["metrics"]["gpu.scene_particles"]["statistics"]["mean"], 8)
        self.assertEqual(result["metrics"]["gpu.scene_particles"]["valid_samples"], 1)
        self.assertEqual(result["metrics"]["gpu_frame"]["valid_samples"], 2)
        self.assertIsNone(result["frames"]["1"]["gpu"]["frame_ms"])

    def test_optional_bounded_trace_coverage_origins_and_candidates(self):
        path = make_session(self.root, "trace", [10] * 200)
        archive(path)
        result = analyzer.analyze_session(path, analyzer.OutlierOptions(top_frames=1, neighbors=0))
        coverage = result["metrics"]["application"]["tails"]["5"]["trace_coverage"]
        self.assertEqual((coverage["frames"], coverage["traced_frames"], coverage["complete_trace_frames"]), (10, 1, 0))
        frame = result["frames"]["3"]  # Included by CPU-effect archive candidate.
        scope = frame["longest_retained_cpu_scopes"][0]
        self.assertEqual((scope["snapshot_frame_id"], scope["origin_frame_id"]), (3, 2))
        self.assertEqual(scope["duration_ms"], 8)
        self.assertEqual(scope["timestamp_us"], -1000)
        self.assertEqual(frame["cpu_trace"]["truncated_events"], 2047)
        text = analyzer.render_markdown(result, self.root / "report")
        self.assertIn("../trace/outliers.trace.json", text)
        self.assertIn("before post-render", text)
        self.assertIn("not all slowest", text)
        self.assertIn("no GPU-to-CPU clock alignment", text)
        self.assertIn("Retained effect/particle examples", text)
        self.assertIn("| cpu_effect_scope_max | 8.000 | Effects.smoke | 2 | [#3]", text)
        self.assertIn("not full-population percentiles", text)

    def test_effect_example_table_respects_selection(self):
        path = make_session(self.root, "candidate-selection", [1, 2, 3],
                            scenes=[("gameplay", 1, -1), ("gameplay", 1, -1), ("gameplay", 2, -1)])
        archive(path)
        report = analyzer.analyze_session(path, analyzer.OutlierOptions(metrics=("application",), puzzle=1, neighbors=0))
        self.assertEqual(report["diagnostics"]["selected_candidates"], [])
        text = analyzer.render_markdown(report)
        self.assertIn("No retained effect/particle candidates match", text)
        self.assertNotIn("| cpu_effect_scope_max |", text)

    def test_disabled_and_invalid_diagnostics_do_not_damage_numeric_population(self):
        path = make_session(self.root, "disabled", [1, 2, 3])
        archive(path, status="disabled")
        result = analyzer.analyze_session(path)
        self.assertEqual(result["metrics"]["application"]["tails"]["1"]["trace_coverage"]["traced_frames"], 0)
        (path / "outliers.trace.json").write_text('{"traceEvents":[', encoding="utf-8")
        result = analyzer.analyze_session(path)
        self.assertEqual(result["numeric_integrity"], "valid")
        self.assertEqual(result["metrics"]["application"]["statistics"]["max"], 3)
        self.assertTrue(any(issue["code"] == "trace_archive_invalid" for issue in result["issues"]))

    def test_trace_frame_marker_is_not_cpu_scope_and_zero_scopes_can_be_complete(self):
        path = make_session(self.root, "empty-scopes", [1, 2, 3])
        archive(path, complete=True)
        index = json.loads((path / "outliers.json").read_text())
        index["cpu_frames"][0].update(source_events=0, retained_events=0, truncated_events=0)
        _write_json(path / "outliers.json", index)
        _write_json(path / "outliers.trace.json", {"traceEvents": [{"ph": "X", "cat": "frame", "name": "Frame 3", "ts": 0, "dur": 100, "args": {"frame_id": 3}}]})
        result = analyzer.analyze_session(path)
        self.assertEqual(result["frames"]["3"]["longest_retained_cpu_scopes"], [])
        self.assertEqual(result["metrics"]["application"]["tails"]["1"]["trace_coverage"]["complete_trace_frames"], 1)
        self.assertFalse(any(item["code"] == "trace_coverage_mismatch" for item in result["issues"]))
        index["cpu_frames"][0]["retained_events"] = 10
        _write_json(path / "outliers.json", index)
        result = analyzer.analyze_session(path)
        self.assertEqual(result["metrics"]["application"]["tails"]["1"]["trace_coverage"]["complete_trace_frames"], 0)
        self.assertTrue(any(item["code"] == "trace_coverage_mismatch" for item in result["issues"]))

    def test_trace_path_cannot_escape_capture(self):
        path = make_session(self.root, "escape", [1, 2, 3])
        archive(path)
        index = json.loads((path / "outliers.json").read_text())
        index["trace_file"] = "../other.json"
        _write_json(path / "outliers.json", index)
        result = analyzer.analyze_session(path)
        self.assertEqual(result["diagnostics"]["status"], "invalid")
        self.assertIsNone(result["diagnostics"]["trace_file"])

    def test_effect_context_streaming_and_nulls_preserve_sample_identity(self):
        path = make_session(self.root, "effects", [1, 20, 3])
        raw = rows(path)
        raw[0]["effects"] = None
        raw[1]["effects"] = {"activeFlameJets": 4, "emittedSmokeParticles": 30}
        _write_jsonl(path / "frames.jsonl", raw)
        events = [json.loads(line) for line in (path / "events.jsonl").read_text().splitlines()]
        events.append({"type": "event", "kind": "asset_streaming", "frame_id": 1, "elapsed_s": 0.004, "detail": "pending=8", "truncated": False})
        _write_jsonl(path / "events.jsonl", events)
        manifest = json.loads((path / "manifest.json").read_text())
        manifest["records"]["events"].update(accepted=4, written=4)
        _write_json(path / "manifest.json", manifest)
        result = analyzer.analyze_session(path, analyzer.OutlierOptions(top_frames=1))
        self.assertEqual(result["frames"]["1"]["effects"], {})
        self.assertEqual(result["frames"]["2"]["effects"]["activeFlameJets"], 4)
        self.assertEqual(result["frames"]["2"]["latest_streaming_sample"]["frame_id"], 1)
        self.assertEqual(result["frames"]["2"]["latest_streaming_sample"]["elapsed_s"], 0.004)

    def test_reports_cli_no_overwrite_and_damage_visible(self):
        path = make_session(self.root, "incomplete", [1, 2], complete=False)
        result = analyzer.analyze_session(path)
        self.assertEqual(result["numeric_integrity"], "incomplete")
        with self.assertRaises(ValueError):
            analyzer.write_reports(result, path / "nested")
        analyzer.write_reports(result, self.root / "report")
        with self.assertRaises(ValueError):
            analyzer.write_reports(result, self.root / "report")
        run = subprocess.run([sys.executable, str(ROOT / "tools/analyze_performance_outliers.py"), "--session", str(path), "--output", str(self.root / "cli"), "--metric", "application"], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(json.loads(run.stdout)["numeric_integrity"], "incomplete")
        invalid = subprocess.run([sys.executable, str(ROOT / "tools/analyze_performance_outliers.py"), "--session", str(path), "--output", str(self.root / "bad"), "--metric", "no_such_metric"], capture_output=True, text=True)
        self.assertEqual(invalid.returncode, 2)
        self.assertNotIn("Traceback", invalid.stderr)


class TailComparisonTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def compare(self, before_values, after_values, **options):
        before = [make_session(self.root, f"before-{index}", values) for index, values in enumerate(before_values)]
        after = [make_session(self.root, f"after-{index}", values) for index, values in enumerate(after_values)]
        return comparison.compare_sessions(before, after, comparison.ComparisonOptions(statistic="tail5_mean", **options))

    def test_equal_run_weighting_explicit_counts_and_guards(self):
        result = self.compare([[10] * 120, [30] * 240], [[5] * 120, [8] * 240])
        app = result["groups"][0]["metrics"]["application"]
        self.assertEqual(app["before"]["value"], 20)
        self.assertEqual(app["before"]["tail_samples_per_run"]["tail5_mean"], [6, 12])
        self.assertEqual(app["before"]["statistic_samples"], 18)
        self.assertEqual(app["before"]["minimum_statistic_samples_per_run"], 6)
        self.assertEqual(app["verdict"], "observed_improvement")
        self.assertIn("tail 18 / 18", comparison.render_markdown(result))

    def test_minimum_population_and_repeat_noise_guards_remain(self):
        small = self.compare([[10] * 100], [[5] * 100])
        self.assertEqual(small["groups"][0]["metrics"]["application"]["verdict"], "uncertain")
        noisy_before = [make_session(self.root, "noisy-b1", [10] * 120), make_session(self.root, "noisy-b2", [30] * 120)]
        noisy_after = [make_session(self.root, "noisy-a1", [5] * 120), make_session(self.root, "noisy-a2", [20] * 120)]
        result = comparison.compare_sessions(noisy_before, noisy_after, comparison.ComparisonOptions(statistic="tail1_mean"))
        self.assertEqual(result["groups"][0]["metrics"]["application"]["verdict"], "uncertain")

    def test_effect_density_mismatch_blocks_but_old_missing_counts_only_warn(self):
        before = make_session(self.root, "effects-before", [10] * 120)
        after = make_session(self.root, "effects-after", [5] * 120)
        result = comparison.compare_sessions([before], [after])
        self.assertTrue(result["groups"][0]["eligible"])
        self.assertTrue(any(item["code"] == "effect_counts_unavailable" for item in result["groups"][0]["issues"]))
        for path, count in ((before, 10), (after, 20)):
            raw = rows(path)
            for row in raw:
                if row["type"] == "frame":
                    row["effects"] = {name: count for name in comparison.EFFECT_COUNTERS}
            _write_jsonl(path / "frames.jsonl", raw)
        result = comparison.compare_sessions([before], [after])
        self.assertFalse(result["groups"][0]["eligible"])
        self.assertTrue(any(item["code"] == "workload_mismatch" and "activeFlameJets" in item["message"] for item in result["groups"][0]["issues"]))

    def test_tail_cli(self):
        before = make_session(self.root, "cli-before", [10] * 120)
        after = make_session(self.root, "cli-after", [5] * 120)
        run = subprocess.run([sys.executable, str(ROOT / "tools/compare_performance_sessions.py"), "--before", str(before), "--after", str(after), "--output", str(self.root / "cli"), "--statistic", "tail1_mean"], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        payload = json.loads((self.root / "cli/comparison.json").read_text())
        self.assertEqual(payload["groups"][0]["metrics"]["application"]["before"]["statistic_samples"], 2)


if __name__ == "__main__":
    unittest.main()
