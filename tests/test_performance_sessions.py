"""Raw gameplay sessions remain comparable without inventing frame alignment."""
from __future__ import annotations

import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / "tools"
sys.path.insert(0, str(TOOLS))

import performance_session_data as session_data
import compare_performance_sessions as comparison


PHASES = [
    ("shadows", -1), ("scene", -1), ("scene_raster", 1),
    ("scene_faces", 2), ("scene_models", 2), ("scene_depth_publish", 1),
    ("scene_translucency", 1), ("scene_particles", 6),
    ("scene_mirror_continuation", -1), ("ssao", -1),
    ("ssao_snapshot", 9), ("ssao_occlusion", 9), ("ssao_composite", 9),
    ("atmosphere", -1), ("atmosphere_global", 13),
    ("atmosphere_global_integration", 14), ("atmosphere_global_composite", 14),
    ("atmosphere_volumes", 13), ("output", -1),
]


def _write_json(path, value):
    path.write_text(json.dumps(value, allow_nan=False), encoding="utf-8")


def _write_jsonl(path, rows):
    path.write_text("".join(json.dumps(row, allow_nan=False) + "\n" for row in rows),
                    encoding="utf-8")


def _context(frame):
    workload = frame["workload"]
    return {
        "context": frame["context"], "level": str(frame["level"]),
        "screen": str(frame["screen"]),
        "swapchain": f'{workload["swapchainWidth"]}x{workload["swapchainHeight"]}',
        "render": f'{workload["renderWidth"]}x{workload["renderHeight"]}',
        "render_scale_percent": str(workload["renderScalePercent"]),
        "msaa": str(workload["activeSamples"]),
        "current_present_mode": "FIFO", "frame_cap": "60",
        "pacing_activity": "0", "lighting_feature_mask": "31",
        "cpu_instrumentation": "1", "cpu_capture_paused": "0",
        "pipeline_rebuilds": "0", "swapchain_recreations": "0",
        "render_resource_reconfigurations": "0", "submitted": "1",
    }


def make_session(root, name, values=(10.0,), *, ids=None, scenes=None,
                 metadata=None, workload=None, gpu_rows=None, complete=True):
    """Write the actual v1 manifest/JSONL shape, with no canned summary data."""
    directory = root / name
    directory.mkdir()
    values = list(values)
    ids = list(range(1, len(values) + 1)) if ids is None else list(ids)
    scenes = [("gameplay", 5, 3)] * len(values) if scenes is None else list(scenes)
    fields = {
        "game_version": "0.1.0", "source_revision_at_configure": "fixture-revision",
        "source_dirty_at_configure": "false", "build_configuration": "RelWithDebInfo",
        "compiler": "MSVC 19.51", "sanitizers": "disabled", "developer_tools": "enabled",
        "validation_active": "false", "platform": "Windows", "cpu": "Fixture CPU",
        "logical_cpu_cores": "12", "system_ram_mib": "32768", "gpu": "Fixture GPU",
        "gpu_type": "discrete", "gpu_driver_version_raw": "123",
        "vulkan_api_version_raw": "4206592", "present_mode_at_start": "FIFO",
        "fullscreen": "false", "requested_vsync": "true", "frame_rate_limit": "60",
        "analysis_budget_source": "frame_rate_limit", "simulation": "ordinary_wall_clock",
        "memory_sampling": "at most 4 Hz", "cpu_instrumentation_at_start": "enabled",
        "cpu_capture_paused_at_start": "false", "launch_arguments": "sokoban --performance-session fixture",
    }
    if metadata:
        fields.update(metadata)
    frames = []
    events = []
    for index, (frame_id, value, scene) in enumerate(zip(ids, values, scenes, strict=True)):
        counts = {
            "renderer_frame_id": index + 1, "drawCalls": 80, "triangles": 10000,
            "vertices": 30000, "pipelineBinds": 20, "renderPasses": 10,
            "imageBarriers": 12, "scenePreparations": 1, "preparedModels": 30,
            "unavailableModels": 0, "preparedParticles": 0,
            "swapchainWidth": 1920, "swapchainHeight": 1080,
            "renderWidth": 1920, "renderHeight": 1080,
            "renderScalePercent": 100, "activeSamples": 4,
            "pipelineRebuilds": 0, "swapchainRecreations": 0,
            "renderResourceReconfigurations": 0,
        }
        if workload:
            counts.update(workload)
        frame = {
            "type": "frame", "frame_id": frame_id,
            "interval_frame_id": ids[index - 1] if index else 0,
            "elapsed_s": index / 60.0, "context": scene[0],
            "level": scene[1], "screen": scene[2], "context_truncated": False,
            "timings_ms": {
                "application": value, "start_to_start_interval": value if index else None,
                "update": value / 10 if value is not None else None,
                "ui": 0.25, "build": 0.5, "renderer": value,
                "profiler": 0.05, "frame_pacing": 1.0, "recorder_collection": 0.01,
            },
            "cpu_phases_ms": {"command_recording": 0.75, "preview_command_recording": None},
            "workload": counts, "gpu_timestamps_supported": True, "fifo_presentation": True,
        }
        frames.append(frame)
        detail = " ".join(f"{key}={value}" for key, value in _context(frame).items())
        events.append({"type": "event", "frame_id": frame_id, "elapsed_s": index / 60.0,
                       "kind": "context", "detail": detail, "truncated": False})
    if gpu_rows is None:
        gpu_rows = [
            {
                "type": "gpu_frame", "frame_id": frame_id, "available": True,
                "frame_ms": 3.0,
                "phases": [{"index": i, "executed": i == 0, "available": i == 0,
                            "ms": 0.75 if i == 0 else None} for i in range(len(PHASES))],
            }
            for frame_id in ids
        ]
    manifest = {
        "schema": "sokoban.performance.session", "schema_version": 1,
        "start_unix_ms": 1796126400000, "target_frame_ms": 1000.0 / 60.0,
        "complete": complete, "write_failed": False, "error": "",
        "queue_capacity_records": 512, "invalid_metric_values": 0,
        "records": {kind: {"accepted": count, "written": count, "dropped": 0, "failed": 0}
                    for kind, count in (("frames", len(frames)), ("gpu_frames", len(gpu_rows)),
                                        ("events", len(events)), ("memory_samples", 0))},
        "metadata": [{"key": key, "value": value} for key, value in fields.items()],
        "gpu_phases": [{"index": i, "name": name, "parent_index": parent}
                       for i, (name, parent) in enumerate(PHASES)],
        "semantics": {},
    }
    _write_json(directory / "manifest.json", manifest)
    # GPU rows follow CPU rows here, as they do when existing frame fences drain.
    _write_jsonl(directory / "frames.jsonl", frames + list(gpu_rows))
    _write_jsonl(directory / "events.jsonl", events)
    return directory


class SessionLoaderTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="sokoban-session-tests-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)

    def test_asynchronous_gpu_rows_keep_original_ids_and_all_raw_frames(self):
        directory = make_session(self.root, "raw", [40.0] * 20 + [1.0] * 180,
                                 ids=range(71, 271))
        rows = [json.loads(line) for line in (directory / "frames.jsonl").read_text().splitlines()]
        cpu = [row for row in rows if row["type"] == "frame"]
        gpu = [row for row in rows if row["type"] == "gpu_frame"]
        for row in gpu:
            row["frame_ms"] = row["frame_id"] / 100.0
        _write_jsonl(directory / "frames.jsonl", cpu + list(reversed(gpu)))
        loaded = session_data.load_session(directory)
        self.assertEqual(len(loaded.frames), 200)
        self.assertEqual(loaded.gpu_frames[71]["frame_ms"], 0.71)
        self.assertEqual(loaded.gpu_frames[270]["frame_ms"], 2.7)
        self.assertFalse([issue for issue in loaded.issues if issue.severity == "error"])

    def test_invalid_metric_is_unavailable_with_explicit_integrity_issue(self):
        directory = make_session(self.root, "metric")
        rows = [json.loads(line) for line in (directory / "frames.jsonl").read_text().splitlines()]
        rows[0]["timings_ms"]["application"] = True
        _write_jsonl(directory / "frames.jsonl", rows)
        loaded = session_data.load_session(directory)
        self.assertIsNone(loaded.frames[0]["timings_ms"]["application"])
        self.assertTrue(any(issue.severity == "error" for issue in loaded.issues))

    def test_incomplete_and_count_mismatch_are_errors_even_with_usable_rows(self):
        directory = make_session(self.root, "incomplete", complete=False)
        manifest = json.loads((directory / "manifest.json").read_text())
        manifest["records"]["frames"]["written"] += 2
        _write_json(directory / "manifest.json", manifest)
        loaded = session_data.load_session(directory)
        self.assertEqual(len(loaded.frames), 1)
        errors = [issue for issue in loaded.issues if issue.severity == "error"]
        self.assertGreaterEqual(len(errors), 2)

    def test_malformed_jsonl_preserves_valid_rows_but_cannot_be_complete(self):
        directory = make_session(self.root, "malformed")
        with (directory / "frames.jsonl").open("a", encoding="utf-8") as output:
            output.write('{"type":"frame","frame_id":')
        loaded = session_data.load_session(directory)
        self.assertEqual(len(loaded.frames), 1)
        self.assertTrue(any(issue.severity == "error" for issue in loaded.issues))

    def test_missing_manifest_or_parent_directory_is_rejected(self):
        with self.assertRaises(ValueError):
            session_data.load_session(self.root)

    def test_duplicate_and_orphan_gpu_rows_are_explicit_integrity_errors(self):
        directory = make_session(self.root, "duplicate")
        rows = [json.loads(line) for line in (directory / "frames.jsonl").read_text().splitlines()]
        duplicate = copy.deepcopy(rows[-1])
        orphan = copy.deepcopy(rows[-1])
        orphan["frame_id"] = 999
        _write_jsonl(directory / "frames.jsonl", rows + [duplicate, orphan])
        loaded = session_data.load_session(directory)
        codes = {issue.code for issue in loaded.issues}
        self.assertIn("duplicate_gpu_frame_id", codes)
        self.assertIn("orphan_gpu_frame", codes)

    def test_gpu_skipped_unavailable_and_partial_phases_stay_distinct(self):
        directory = make_session(self.root, "phases", [10.0, 11.0])
        rows = [json.loads(line) for line in (directory / "frames.jsonl").read_text().splitlines()]
        first, second = rows[-2:]
        # A missing whole-frame end leaves a valid shadow pair, while a scene
        # region can have executed without a completed timestamp pair.
        first["available"] = False
        first["frame_ms"] = None
        first["phases"][1].update(executed=True, available=False, ms=None)
        second["phases"][0].update(executed=False, available=False, ms=None)
        _write_jsonl(directory / "frames.jsonl", rows)
        loaded = session_data.load_session(directory)
        self.assertIsNone(loaded.gpu_frames[1]["frame_ms"])
        self.assertTrue(loaded.gpu_frames[1]["phases"][0]["available"])
        self.assertEqual(loaded.gpu_frames[1]["phases"][0]["ms"], 0.75)
        self.assertTrue(loaded.gpu_frames[1]["phases"][1]["executed"])
        self.assertIsNone(loaded.gpu_frames[1]["phases"][1]["ms"])
        self.assertFalse(loaded.gpu_frames[2]["phases"][0]["executed"])
        self.assertIsNone(loaded.gpu_frames[2]["phases"][0]["ms"])
        self.assertFalse([issue for issue in loaded.issues if issue.severity == "error"])

    def test_strict_json_rejects_duplicate_keys_nan_and_truncated_rows(self):
        malformed_rows = [
            '{"type":"frame","frame_id":8,"frame_id":9}',
            '{"type":"frame","frame_id":8,"timings_ms":{"application":NaN}}',
            '{"type":"frame","frame_id":',
        ]
        for index, row in enumerate(malformed_rows):
            with self.subTest(row=row):
                directory = make_session(self.root, f"strict-json-{index}")
                with (directory / "frames.jsonl").open("a", encoding="utf-8") as output:
                    output.write(row + "\n")
                loaded = session_data.load_session(directory)
                self.assertEqual(len(loaded.frames), 1)
                self.assertIn("malformed_row", {issue.code for issue in loaded.issues})

    def test_missing_observed_settings_never_produce_a_matching_signature(self):
        for missing in ("renderWidth", "frame_cap"):
            with self.subTest(missing=missing):
                directory = make_session(self.root, f"missing-setting-{missing}")
                if missing == "renderWidth":
                    rows = [json.loads(line) for line in (directory / "frames.jsonl").read_text().splitlines()]
                    rows[0]["workload"].pop(missing)
                    _write_jsonl(directory / "frames.jsonl", rows)
                else:
                    rows = [json.loads(line) for line in (directory / "events.jsonl").read_text().splitlines()]
                    rows[0]["detail"] = rows[0]["detail"].replace("frame_cap=60 ", "")
                    _write_jsonl(directory / "events.jsonl", rows)
                loaded = session_data.load_session(directory)
                self.assertIsNone(session_data.settings_signature(loaded, loaded.frames[0]))
                self.assertIn("missing_settings", {issue.code for issue in loaded.issues})

    def test_present_mode_values_with_spaces_are_preserved_in_context(self):
        directory = make_session(self.root, "fifo-relaxed")
        rows = [json.loads(line) for line in (directory / "events.jsonl").read_text().splitlines()]
        rows[0]["detail"] = rows[0]["detail"].replace("current_present_mode=FIFO ",
                                                                    "current_present_mode=FIFO relaxed ")
        _write_jsonl(directory / "events.jsonl", rows)
        loaded = session_data.load_session(directory)
        self.assertEqual(session_data.frame_context(loaded, 1)["current_present_mode"], "FIFO relaxed")
        self.assertIsNotNone(session_data.settings_signature(loaded, loaded.frames[0]))
        self.assertFalse([issue for issue in loaded.issues if issue.severity == "error"])


class SessionComparisonTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="sokoban-comparison-tests-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)

    def compare(self, before, after, **options):
        options.setdefault("min_samples", 1)
        return comparison.compare_sessions(before, after, comparison.ComparisonOptions(**options))

    @staticmethod
    def application_group(result, level=5, screen=3):
        return next(group for group in result["groups"]
                    if group["id"]["level"] == level and group["id"]["screen"] == screen)

    def test_same_numeric_frame_ids_do_not_pair_different_scenes_between_runs(self):
        first_scene, second_scene = ("gameplay", 5, 3), ("gameplay", 7, 4)
        before = make_session(self.root, "before", [8.0, 20.0],
                              ids=[1, 2], scenes=[first_scene, second_scene])
        after = make_session(self.root, "after", [18.0, 4.0],
                             ids=[1, 2], scenes=[second_scene, first_scene],
                             metadata={"source_revision_at_configure": "optimized-revision"})
        result = self.compare([before], [after])
        first = self.application_group(result)["metrics"]["application"]
        second = self.application_group(result, 7, 4)["metrics"]["application"]
        self.assertEqual((first["before"]["value"], first["after"]["value"]), (8.0, 4.0))
        self.assertEqual((second["before"]["value"], second["after"]["value"]), (20.0, 18.0))
        self.assertEqual(result["overall"]["verdict"], "observed_improvement")

    def test_exact_session_tail_statistics_include_frames_older_than_rolling_window(self):
        before = make_session(self.root, "tail-before", [80.0] * 41 + [2.0] * 160)
        after = make_session(self.root, "tail-after", [2.0] * 201)
        result = self.compare([before], [after], min_samples=120, statistic="p95")
        metric = self.application_group(result)["metrics"]["application"]
        self.assertEqual(metric["before"]["samples"], 201)
        self.assertEqual(metric["before"]["statistics"]["p95"], 80.0)
        self.assertEqual(metric["before"]["statistics"]["max"], 80.0)
        self.assertEqual(metric["after"]["value"], 2.0)
        self.assertEqual(metric["delta"], -78.0)
        self.assertAlmostEqual(metric["percent"], -97.5)

    def test_signed_deltas_and_zero_baseline_never_create_infinite_percent(self):
        scenes = [("gameplay", 5, 3), ("gameplay", 7, 4)]
        before = make_session(self.root, "zero-before", [0.0, 10.0], scenes=scenes)
        after = make_session(self.root, "zero-after", [2.0, 8.0], scenes=scenes)
        result = self.compare([before], [after])
        zero = self.application_group(result)["metrics"]["application"]
        improved = self.application_group(result, 7, 4)["metrics"]["application"]
        self.assertEqual(zero["delta"], 2.0)
        self.assertIsNone(zero["percent"])
        self.assertEqual(zero["verdict"], "observed_regression")
        self.assertEqual(improved["delta"], -2.0)
        self.assertEqual(improved["percent"], -20.0)
        json.dumps(result, allow_nan=False)

    def test_hardware_or_render_settings_mismatches_suppress_a_winner(self):
        before = make_session(self.root, "compatible-before", [20.0] * 4)
        variants = [
            make_session(self.root, "different-gpu", [1.0] * 4,
                         metadata={"gpu": "Different GPU"}),
            make_session(self.root, "different-msaa", [1.0] * 4,
                         workload={"activeSamples": 1}),
            make_session(self.root, "different-validation", [1.0] * 4,
                         metadata={"validation_active": "true"}),
        ]
        for after in variants:
            with self.subTest(after=after.name):
                result = self.compare([before], [after])
                self.assertEqual(result["overall"]["verdict"], "inconclusive")
                self.assertTrue(result["issues"] or any(group["issues"] for group in result["groups"]))

    def test_incomplete_or_malformed_capture_cannot_claim_improvement(self):
        before = make_session(self.root, "intact", [20.0] * 4)
        incomplete = make_session(self.root, "incomplete", [1.0] * 4, complete=False)
        malformed = make_session(self.root, "malformed", [1.0] * 4)
        with (malformed / "frames.jsonl").open("a", encoding="utf-8") as output:
            output.write('{"type":')
        for after in (incomplete, malformed):
            with self.subTest(after=after.name):
                result = self.compare([before], [after])
                self.assertEqual(result["overall"]["verdict"], "inconclusive")

    def test_workload_mixture_reversal_is_not_reported_as_overall_regression(self):
        cheap, expensive = ("gameplay", 5, 3), ("gameplay", 7, 4)
        before = make_session(self.root, "mixture-before", [10.0] * 9 + [100.0],
                              scenes=[cheap] * 9 + [expensive])
        after = make_session(self.root, "mixture-after", [9.0] + [90.0] * 9,
                             scenes=[cheap] + [expensive] * 9)
        result = self.compare([before], [after], statistic="mean")
        self.assertLess(self.application_group(result)["metrics"]["application"]["delta"], 0)
        self.assertLess(self.application_group(result, 7, 4)["metrics"]["application"]["delta"], 0)
        self.assertEqual(result["overall"]["verdict"], "inconclusive")

    def test_repeated_runs_use_median_of_run_statistics_and_report_variation(self):
        before = [make_session(self.root, f"repeat-before-{i}", [value] * 3)
                  for i, value in enumerate((8.0, 10.0, 12.0))]
        after = [make_session(self.root, f"repeat-after-{i}", [value] * 3)
                 for i, value in enumerate((7.0, 8.0, 9.0))]
        result = self.compare(before, after)
        metric = self.application_group(result)["metrics"]["application"]
        self.assertEqual(metric["before"]["value"], 10.0)
        self.assertEqual(metric["after"]["value"], 8.0)
        self.assertEqual(metric["before"]["runs"], 3)
        self.assertEqual(metric["before"]["run_values"], [8.0, 10.0, 12.0])
        self.assertEqual(metric["before"]["min"], 8.0)
        self.assertEqual(metric["before"]["max"], 12.0)
        self.assertEqual(metric["before"]["mad"], 2.0)
        single = self.compare(before[:1], after[:1])
        single_metric = self.application_group(single)["metrics"]["application"]
        self.assertEqual(single_metric["before"]["runs"], 1)
        self.assertEqual(single_metric["evidence"], "single_run_observation")
        self.assertNotIn("confidence_interval", single_metric)

    def test_warmup_is_record_order_not_numeric_id_and_filters_are_explicit(self):
        scenes = [("title", -1, -1)] * 2 + [("gameplay", 5, 3)] * 4
        before = make_session(self.root, "warm-before", [100.0, 90.0, 10.0, 10.0, 10.0, 10.0],
                              ids=range(1001, 1007), scenes=scenes)
        after = make_session(self.root, "warm-after", [100.0, 90.0, 8.0, 8.0, 8.0, 8.0],
                             ids=range(4001, 4007), scenes=scenes)
        result = self.compare([before], [after], warmup_frames=2,
                              contexts=("gameplay",), level=5, screen=3)
        self.assertEqual(len(result["groups"]), 1)
        metric = self.application_group(result)["metrics"]["application"]
        self.assertEqual(metric["before"]["samples"], 4)
        self.assertEqual(metric["before"]["value"], 10.0)
        self.assertEqual(metric["after"]["value"], 8.0)

    def test_unavailable_and_skipped_gpu_rows_are_excluded_not_zero_cost(self):
        before = make_session(self.root, "availability-before", [10.0, 10.0])
        after = make_session(self.root, "availability-after", [10.0, 10.0])
        rows = [json.loads(line) for line in (before / "frames.jsonl").read_text().splitlines()]
        gpu_rows = [row for row in rows if row["type"] == "gpu_frame"]
        gpu_rows[0]["available"] = False
        gpu_rows[0]["frame_ms"] = None
        gpu_rows[1]["phases"][0].update(executed=False, available=False, ms=None)
        _write_jsonl(before / "frames.jsonl", rows)
        result = self.compare([before], [after])
        metrics = self.application_group(result)["metrics"]
        self.assertEqual(metrics["gpu_frame"]["before"]["samples"], 1)
        self.assertEqual(metrics["gpu_frame"]["before"]["value"], 3.0)
        self.assertEqual(metrics["gpu.shadows"]["before"]["samples"], 1)
        self.assertEqual(metrics["gpu.shadows"]["before"]["value"], 0.75)

    def test_sample_requirement_and_missing_provenance_prevent_a_winner(self):
        before = make_session(self.root, "small-before", [10.0] * 3)
        after = make_session(self.root, "small-after", [1.0] * 3)
        insufficient = self.compare([before], [after], min_samples=120)
        self.assertEqual(insufficient["overall"]["verdict"], "inconclusive")
        manifest = json.loads((after / "manifest.json").read_text())
        manifest["metadata"] = [field for field in manifest["metadata"] if field["key"] != "gpu"]
        _write_json(after / "manifest.json", manifest)
        unknown = self.compare([before], [after])
        self.assertEqual(unknown["overall"]["verdict"], "inconclusive")

    def test_no_whole_frame_gpu_timestamps_cannot_produce_an_overall_winner(self):
        before = make_session(self.root, "all-unavailable-before", [20.0] * 4)
        after = make_session(self.root, "all-unavailable-after", [10.0] * 4)
        for directory in (before, after):
            rows = [json.loads(line) for line in (directory / "frames.jsonl").read_text().splitlines()]
            for row in rows:
                if row["type"] == "gpu_frame":
                    row["available"] = False
                    row["frame_ms"] = None
            _write_jsonl(directory / "frames.jsonl", rows)
        result = self.compare([before], [after])
        metric = self.application_group(result)["metrics"]["gpu_frame"]
        self.assertEqual(metric["verdict"], "unavailable")
        self.assertEqual(result["overall"]["verdict"], "inconclusive")

    def test_missing_scene_identity_cannot_produce_an_overall_winner(self):
        before = make_session(self.root, "identity-before", [20.0] * 4)
        for key in ("level", "screen", "context"):
            with self.subTest(key=key):
                after = make_session(self.root, f"identity-after-{key}", [1.0] * 4)
                rows = [json.loads(line) for line in (after / "frames.jsonl").read_text().splitlines()]
                for row in rows:
                    if row["type"] == "frame":
                        row.pop(key)
                _write_jsonl(after / "frames.jsonl", rows)
                loaded = session_data.load_session(after)
                self.assertIn("invalid_row", {issue.code for issue in loaded.issues})
                self.assertIsNone(session_data.settings_signature(loaded, loaded.frames[0]))
                result = self.compare([before], [after])
                self.assertEqual(result["overall"]["verdict"], "inconclusive")

    def test_same_scene_density_mixture_cannot_hide_behind_matching_medians(self):
        before = make_session(self.root, "density-before", [100.0] * 80 + [10.0] * 120)
        after = make_session(self.root, "density-after", [10.0] * 200)
        rows = [json.loads(line) for line in (before / "frames.jsonl").read_text().splitlines()]
        for row in rows[:80]:
            row["workload"]["preparedModels"] = 100
        _write_jsonl(before / "frames.jsonl", rows)
        result = self.compare([before], [after], min_samples=120)
        group = self.application_group(result)
        self.assertIn("workload_mismatch", {issue["code"] for issue in group["issues"]})
        self.assertFalse(group["eligible"])
        self.assertEqual(result["overall"]["verdict"], "inconclusive")

    def test_material_gpu_coverage_shift_is_exposed_and_blocks_a_winner(self):
        before = make_session(self.root, "gpu-coverage-before", [10.0] * 200)
        after = make_session(self.root, "gpu-coverage-after", [10.0] * 200)
        for directory, valid_count, cost in ((before, 120, 8.0), (after, 200, 4.0)):
            rows = [json.loads(line) for line in (directory / "frames.jsonl").read_text().splitlines()]
            gpu_rows = [row for row in rows if row["type"] == "gpu_frame"]
            for index, row in enumerate(gpu_rows):
                row["available"] = index < valid_count
                row["frame_ms"] = cost if row["available"] else None
            _write_jsonl(directory / "frames.jsonl", rows)
        result = self.compare([before], [after], min_samples=120)
        group = self.application_group(result)
        metric = group["metrics"]["gpu_frame"]
        self.assertEqual(metric["before"]["samples"], 120)
        self.assertEqual(metric["after"]["samples"], 200)
        self.assertIn(metric["verdict"], ("uncertain", "incomparable", "unavailable"))
        self.assertEqual(result["overall"]["verdict"], "inconclusive")
        first_coverage = metric["before"]["coverage"]
        second_coverage = metric["after"]["coverage"]
        self.assertEqual((first_coverage["total"], first_coverage["available"]), (200, 120))
        self.assertEqual((second_coverage["total"], second_coverage["available"]), (200, 200))
        self.assertAlmostEqual(first_coverage["available_fraction"], 0.6)
        self.assertEqual(second_coverage["available_fraction"], 1.0)
        self.assertEqual(first_coverage["per_run"][0]["available"], 120)

    def test_system_ram_mismatch_suppresses_a_hardware_comparison(self):
        before = make_session(self.root, "ram-before", [20.0] * 4)
        after = make_session(self.root, "ram-after", [1.0] * 4,
                             metadata={"system_ram_mib": "8192"})
        result = self.compare([before], [after])
        self.assertEqual(result["overall"]["verdict"], "inconclusive")
        diagnostics = json.dumps(result["issues"])
        self.assertIn("system_ram_mib", diagnostics)

    def test_asset_cohort_filter_compares_only_models_available_frames(self):
        before = make_session(self.root, "assets-before", [60.0] * 3 + [10.0] * 5)
        after = make_session(self.root, "assets-after", [50.0] * 3 + [8.0] * 5)
        for directory in (before, after):
            rows = [json.loads(line) for line in (directory / "frames.jsonl").read_text().splitlines()]
            for row in rows[:3]:
                row["workload"]["unavailableModels"] = 5
            _write_jsonl(directory / "frames.jsonl", rows)
        result = self.compare([before], [after], asset_cohort="models_available")
        self.assertEqual(len(result["groups"]), 1)
        group = self.application_group(result)
        self.assertEqual(group["id"]["asset_cohort"], "models_available")
        self.assertEqual(group["metrics"]["application"]["before"]["samples"], 5)
        self.assertEqual(group["metrics"]["application"]["before"]["value"], 10.0)
        self.assertEqual(group["metrics"]["application"]["after"]["value"], 8.0)


class SessionComparisonCliTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="sokoban-comparison-cli-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.before = make_session(self.root, "before", [10.0] * 4)
        self.after = make_session(self.root, "after", [20.0] * 4)

    def run_cli(self, *extra, output="report", before=None):
        return subprocess.run(
            [sys.executable, str(TOOLS / "compare_performance_sessions.py"),
             "--before", str(self.before if before is None else before),
             "--after", str(self.after), "--output", str(self.root / output),
             "--min-samples", "1", *extra],
            text=True, capture_output=True, timeout=30, check=False,
        )

    def test_cli_writes_json_markdown_and_reports_result_on_stdout(self):
        process = self.run_cli()
        self.assertEqual(process.returncode, 0, process.stderr)
        report = self.root / "report"
        machine = json.loads((report / "comparison.json").read_text(encoding="utf-8"))
        markdown = (report / "comparison.md").read_text(encoding="utf-8")
        self.assertEqual(machine["schema_version"], 1)
        self.assertEqual(machine["overall"]["verdict"], "observed_regression")
        self.assertIn("application", markdown.lower())
        self.assertIn("comparison", process.stdout.lower())

    def test_cli_regression_gate_is_opt_in(self):
        process = self.run_cli("--fail-on-regression", output="gate")
        self.assertEqual(process.returncode, 1, process.stderr)
        self.assertTrue((self.root / "gate" / "comparison.json").is_file())

    def test_cli_bad_inputs_and_reused_artifacts_fail_without_traceback(self):
        process = self.run_cli(before=self.root / "missing")
        self.assertEqual(process.returncode, 2)
        self.assertTrue(process.stderr.strip())
        self.assertNotIn("Traceback", process.stderr)
        first = self.run_cli(output="existing")
        self.assertEqual(first.returncode, 0, first.stderr)
        original = (self.root / "existing" / "comparison.json").read_bytes()
        second = self.run_cli(output="existing")
        self.assertEqual(second.returncode, 2)
        self.assertEqual((self.root / "existing" / "comparison.json").read_bytes(), original)

    def test_cli_rejects_invalid_numeric_options(self):
        process = self.run_cli("--warmup-frames", "-1", output="invalid")
        self.assertEqual(process.returncode, 2)
        self.assertTrue(process.stderr.strip())

    def test_cli_malformed_gpu_phase_manifest_reports_diagnostic_without_traceback(self):
        for index, invalid in enumerate((None, [{"index": "invalid", "name": "scene", "parent_index": -1}])):
            with self.subTest(invalid=invalid):
                before = make_session(self.root, f"bad-phases-{index}", [10.0] * 4)
                manifest = json.loads((before / "manifest.json").read_text())
                manifest["gpu_phases"] = invalid
                _write_json(before / "manifest.json", manifest)
                output_name = f"bad-phases-report-{index}"
                process = self.run_cli(output=output_name, before=before)
                self.assertIn(process.returncode, (0, 2))
                if process.returncode == 2:
                    self.assertTrue(process.stderr.strip())
                else:
                    report = json.loads((self.root / output_name / "comparison.json").read_text())
                    self.assertEqual(report["overall"]["verdict"], "inconclusive")
                    self.assertTrue(any(issue["severity"] == "error" for issue in report["issues"]))
                self.assertNotIn("Traceback", process.stderr)

    def test_cli_asset_cohort_filter_is_supported_and_rejects_unknown_cohort(self):
        valid = self.run_cli("--asset-cohort", "models_available", output="available-assets")
        self.assertEqual(valid.returncode, 0, valid.stderr)
        report = json.loads((self.root / "available-assets" / "comparison.json").read_text())
        self.assertTrue(report["groups"])
        self.assertTrue(all(group["id"]["asset_cohort"] == "models_available" for group in report["groups"]))
        invalid = self.run_cli("--asset-cohort", "unknown", output="bad-asset-filter")
        self.assertEqual(invalid.returncode, 2)
        self.assertNotIn("Traceback", invalid.stderr)


if __name__ == "__main__":
    unittest.main()
