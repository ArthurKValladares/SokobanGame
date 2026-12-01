#!/usr/bin/env python3
"""Compare gameplay performance recordings without modifying either recording.

Uses only the Python standard library. Repeated --before/--after arguments give
each recording equal weight; frames from longer runs do not dominate the result.
"""
from __future__ import annotations

import argparse
from collections import defaultdict
from dataclasses import asdict, dataclass
import html
import json
import math
from pathlib import Path
import statistics
import sys
from typing import Sequence

try:
    from .performance_session_data import SessionData, finite_metric, load_session, settings_signature
except ImportError:
    from performance_session_data import SessionData, finite_metric, load_session, settings_signature


@dataclass(frozen=True)
class ComparisonOptions:
    warmup_frames: int = 0
    min_samples: int = 120
    relative_threshold: float = 0.02
    absolute_threshold_ms: float = 0.1
    statistic: str = "p95"
    contexts: tuple[str, ...] = ()
    level: int | None = None
    screen: int | None = None
    asset_cohort: str | None = None


MATCH_METADATA = (
    "build_configuration", "compiler", "sanitizers", "developer_tools",
    "validation_active", "platform", "cpu", "logical_cpu_cores", "gpu",
    "gpu_type", "gpu_driver_version_raw", "vulkan_api_version_raw", "system_ram_mib", "fullscreen", "simulation",
)
WORKLOAD_DESCRIPTORS = (
    "preparedModels", "preparedParticles", "preparedWaterFaces", "preparedEnergyFaces",
    "preparedEnergyModels", "preparedBlurModels", "persistentRenderables",
)
WORKLOAD_COUNTERS = WORKLOAD_DESCRIPTORS + (
    "drawCalls", "triangles", "vertices", "pipelineBinds", "renderPasses", "imageBarriers",
    "visibleRenderables", "culledRenderables", "unavailableModels", "particleDrawCalls",
    "pointShadowCubeFacesRendered", "pointShadowCubeFacesReused", "recorderScratchGrowths",
)
CURRENT_MEMORY = (
    "processResidentBytes", "processPrivateBytes", "frameArenaReservedBytes",
    "gpuMemoryAllocationBytes", "gpuMemoryBlockBytes", "gpuImageBytes", "gpuBufferBytes",
    "geometryArenaUsedBytes", "geometryArenaReservedBytes", "gpuDeviceLocalBytes", "gpuHostVisibleBytes",
)
PRIMARY_METRICS = ("application", "gpu_frame")
METHOD = {
    "percentiles": "p50 is the exact median; p95/p99 use nearest rank ceil(p*n), from raw selected samples.",
    "repeats": "Median of per-recording statistics, with range and median absolute deviation. Each run has equal weight.",
    "delta": "after - before; negative timing/memory deltas indicate lower observed cost. Percent is null for a zero baseline.",
    "evidence": "Observed differences only. Non-overlapping repeated-run ranges are a heuristic, not a statistical significance test.",
    "groups": "Scene, context, observed settings and current model-availability cohort. IDs are joined only within a recording.",
    "gpu_phases": "Executed, available samples only; execution/skip/missing coverage is separate. Inclusive phases overlap.",
    "memory": "Max sampled current usage per recording. Lifetime peaks/cumulative counters are excluded; short peaks can be missed.",
    "limits": "Recordings lack complete content, camera/input, tuning, thermal/power and exact dirty-build fingerprints. Matching fields cannot prove identical workloads or causation.",
}


def _issue(code: str, severity: str, message: str) -> dict:
    return {"code": code, "severity": severity, "message": message}


def _statistics(values: list[float], budget: float | None = None) -> dict:
    ordered = sorted(values)
    if not ordered:
        return {}
    result = {
        "mean": statistics.fmean(ordered), "p50": statistics.median(ordered),
        "p95": ordered[math.ceil(len(ordered) * 0.95) - 1],
        "p99": ordered[math.ceil(len(ordered) * 0.99) - 1], "max": ordered[-1],
        "min": ordered[0], "samples": len(ordered),
    }
    if budget is not None:
        result["over_budget_count"] = sum(value > budget for value in ordered)
        result["over_budget_fraction"] = result["over_budget_count"] / len(ordered)
    return result


def _group_key(session: SessionData, frame: dict) -> tuple:
    signature = settings_signature(session, frame)
    return (frame.get("level"), frame.get("screen"), frame.get("context"), signature, _asset_cohort(frame))


def _asset_cohort(frame: dict) -> str:
    pending = finite_metric(frame.get("workload", {}).get("unavailableModels"))
    return "unknown" if pending is None else "models_pending" if pending > 0 else "models_available"


def _key_object(key: tuple) -> dict:
    return {"level": key[0], "screen": key[1], "context": key[2],
            "settings": dict(key[3]) if key[3] is not None else {}, "asset_cohort": key[4]}


def _selected(session: SessionData, options: ComparisonOptions) -> list[dict]:
    return [frame for frame in session.frames[options.warmup_frames:]
            if (not options.contexts or frame.get("context") in options.contexts)
            and (options.level is None or frame.get("level") == options.level)
            and (options.screen is None or frame.get("screen") == options.screen)
            and (options.asset_cohort is None or _asset_cohort(frame) == options.asset_cohort)]


def _run_groups(session: SessionData, options: ComparisonOptions) -> tuple[dict, dict]:
    selected = _selected(session, options)
    keys = {frame["frame_id"]: _group_key(session, frame) for frame in selected}
    groups: dict[tuple, dict] = {}
    phases = session.manifest.get("gpu_phases")
    phase_names = {phase["index"]: phase["name"] for phase in phases if isinstance(phase, dict)
                   and isinstance(phase.get("index"), int) and isinstance(phase.get("name"), str)} if isinstance(phases, list) else {}
    budget = finite_metric(session.manifest.get("target_frame_ms"))
    for frame in selected:
        frame_id = frame["frame_id"]
        key = keys[frame_id]
        group = groups.setdefault(key, {"path": str(session.path), "frames": 0, "metrics": defaultdict(list),
                                        "coverage": defaultdict(lambda: defaultdict(int)), "elapsed": []})
        group["frames"] += 1
        elapsed = finite_metric(frame.get("elapsed_s"))
        if elapsed is not None:
            group["elapsed"].append(elapsed)
        metrics = group["metrics"]
        for name, value in frame.get("timings_ms", {}).items():
            # An interval ends at this frame but contains the preceding frame's
            # work. Do not mix a prior scene, settings epoch or excluded warmup.
            if name == "start_to_start_interval" and keys.get(frame.get("interval_frame_id")) != key:
                continue
            if (number := finite_metric(value)) is not None:
                metrics[name].append(number)
        for name, value in frame.get("cpu_phases_ms", {}).items():
            if (number := finite_metric(value)) is not None:
                metrics["cpu." + name].append(number)
        for name in WORKLOAD_COUNTERS:
            if (number := finite_metric(frame.get("workload", {}).get(name))) is not None:
                metrics["counter." + name].append(number)
        gpu = session.gpu_frames.get(frame_id)
        frame_coverage = group["coverage"]["gpu_frame"]
        if frame.get("workload", {}).get("renderer_frame_id", 0):
            frame_coverage["total"] += 1
            frame_coverage["available" if gpu and gpu.get("available") and finite_metric(gpu.get("frame_ms")) is not None
                           else "unavailable"] += 1
        if gpu is None:
            continue
        if gpu.get("available") and (number := finite_metric(gpu.get("frame_ms"))) is not None:
            metrics["gpu_frame"].append(number)
        for phase in gpu.get("phases", []):
            name = phase_names.get(phase.get("index"))
            if name is None:
                continue
            coverage = group["coverage"][name]
            coverage["total"] += 1
            if not phase.get("executed"):
                coverage["skipped"] += 1
            else:
                coverage["executed"] += 1
                value = finite_metric(phase.get("ms")) if phase.get("available") else None
                if value is None:
                    coverage["unavailable"] += 1
                else:
                    coverage["available"] += 1
                    metrics["gpu." + name].append(value)
    for sample in session.memory:
        key = keys.get(sample.get("frame_id"))
        if key not in groups:
            continue
        for name in CURRENT_MEMORY:
            if name.startswith("process") and not sample.get("process_memory_available"):
                continue
            if (number := finite_metric(sample.get("bytes", {}).get(name))) is not None:
                groups[key]["metrics"]["memory." + name].append(number)
    for group in groups.values():
        group["stats"] = {name: _statistics(values, budget if not name.startswith(("memory.", "counter.")) else None)
                          for name, values in group["metrics"].items()}
    elapsed = [value for frame in selected if (value := finite_metric(frame.get("elapsed_s"))) is not None]
    return groups, {"path": str(session.path), "recorded_frames": len(session.frames), "selected_frames": len(selected),
                    "selected_span_seconds": max(elapsed) - min(elapsed) if elapsed else 0.0,
                    "metadata": session.metadata, "capture_complete": session.manifest.get("complete"),
                    "excluded_initial_frames": min(options.warmup_frames, len(session.frames))}


def _aggregate(runs: list[dict], name: str, statistic: str) -> dict | None:
    descriptions = [run["stats"][name] for run in runs if name in run["stats"]]
    if not descriptions:
        return None
    chosen = "max" if name.startswith("memory.") else "p50" if name.startswith("counter.") else statistic
    values = [description[chosen] for description in descriptions]
    median = statistics.median(values)
    result = {"value": median, "runs": len(values), "samples": sum(row["samples"] for row in descriptions),
              "minimum_samples_per_run": min(row["samples"] for row in descriptions),
              "run_values": values, "min": min(values), "max": max(values),
              "mad": statistics.median(abs(value - median) for value in values),
              "statistics": {key: statistics.median(row[key] for row in descriptions)
                             for key in ("mean", "p50", "p95", "p99", "max")}}
    if "over_budget_fraction" in descriptions[0]:
        result["over_budget_fraction"] = statistics.median(row["over_budget_fraction"] for row in descriptions)
    if not name.startswith(("counter.", "memory.")):
        coverage = []
        for run in runs:
            if name == "gpu_frame" or name.startswith("gpu."):
                phase_name = name[4:] if name.startswith("gpu.") else name
                row = {key: run["coverage"].get(phase_name, {}).get(key, 0)
                       for key in ("total", "available", "unavailable")}
                if name.startswith("gpu."):
                    row.update({key: run["coverage"].get(phase_name, {}).get(key, 0)
                                for key in ("executed", "skipped")})
                    row["executed_fraction"] = row["executed"] / row["total"] if row["total"] else 0.0
                denominator = row.get("executed", row["total"])
            else:
                row = {"total": run["frames"], "available": run["stats"].get(name, {}).get("samples", 0)}
                denominator = row["total"]
            row["available_fraction"] = row["available"] / denominator if denominator else 0.0
            coverage.append(row)
        result["coverage"] = {key: sum(row.get(key, 0) for row in coverage)
                              for key in ("total", "available", "unavailable")}
        result["coverage"]["available_fraction"] = statistics.median(row["available_fraction"] for row in coverage)
        result["coverage"]["per_run"] = coverage
        if name.startswith("gpu."):
            result["coverage"].update({key: sum(row[key] for row in coverage) for key in ("executed", "skipped")})
            result["coverage"]["executed_fraction"] = statistics.median(row["executed_fraction"] for row in coverage)
    return result


def _metric(name: str, before: list[dict], after: list[dict], eligible: bool, options: ComparisonOptions) -> dict:
    first, second = _aggregate(before, name, options.statistic), _aggregate(after, name, options.statistic)
    unit = "bytes" if name.startswith("memory.") else "count" if name.startswith("counter.") else "ms"
    result = {"unit": unit, "before": first, "after": second, "delta": None, "percent": None,
              "verdict": "unavailable", "evidence": "unavailable"}
    if first is None or second is None:
        return result
    delta = second["value"] - first["value"]
    result.update(delta=delta, percent=100.0 * delta / first["value"] if first["value"] != 0 else None)
    if "over_budget_fraction" in first and "over_budget_fraction" in second:
        result["over_budget_percentage_point_delta"] = 100.0 * (second["over_budget_fraction"] - first["over_budget_fraction"])
    if not eligible:
        result.update(verdict="incomparable", evidence="compatibility_or_workload_check_failed")
    elif unit == "count":
        result.update(verdict="descriptive", evidence="workload_counter_not_a_timing_verdict")
    elif first["runs"] != len(before) or second["runs"] != len(after):
        result.update(verdict="uncertain", evidence="metric_missing_from_some_runs")
    elif unit == "ms" and (min(first["coverage"]["available_fraction"], second["coverage"]["available_fraction"]) < 0.90
                           or abs(first["coverage"]["available_fraction"] - second["coverage"]["available_fraction"]) > 0.05):
        result.update(verdict="uncertain", evidence="insufficient_or_changed_measurement_coverage")
    elif name.startswith("gpu.") and abs(first["coverage"]["executed_fraction"] - second["coverage"]["executed_fraction"]) > 0.05:
        result.update(verdict="uncertain", evidence="phase_execution_rate_changed")
    elif min(first["minimum_samples_per_run"], second["minimum_samples_per_run"]) < (2 if unit == "bytes" else options.min_samples):
        result.update(verdict="uncertain", evidence="too_few_samples")
    else:
        absolute = 1024.0 * 1024 if unit == "bytes" else options.absolute_threshold_ms
        threshold = max(absolute, abs(first["value"]) * options.relative_threshold)
        repeated = first["runs"] >= 2 and second["runs"] >= 2
        overlapping = max(first["min"], second["min"]) <= min(first["max"], second["max"])
        if abs(delta) <= threshold:
            result.update(verdict="within_threshold", evidence="below_configured_materiality_threshold")
        elif repeated and overlapping:
            result.update(verdict="uncertain", evidence="overlapping_run_ranges")
        else:
            result.update(verdict="observed_improvement" if delta < 0 else "observed_regression",
                          evidence="non_overlapping_run_ranges" if repeated else "single_run_observation")
    return result


def _compatibility(sessions: list[SessionData]) -> list[dict]:
    issues = []
    for session in sessions:
        issues.extend(_issue(item.code, item.severity, f"{session.path.name}: {item.message}") for item in session.issues)
    for key in MATCH_METADATA:
        values = [session.metadata.get(key) for session in sessions]
        if any(value is None or value.strip().lower() in ("", "unknown", "unavailable", "none", "null") for value in values):
            issues.append(_issue("missing_metadata", "error", f"Cannot establish compatibility: missing {key}."))
        elif len(set(values)) > 1:
            issues.append(_issue("metadata_mismatch", "error", f"{key} differs: " + "; ".join(sorted(set(values)))))
    budgets = [finite_metric(session.manifest.get("target_frame_ms")) for session in sessions]
    if any(value is None or value == 0 for value in budgets) or not all(math.isclose(budgets[0], value, rel_tol=1e-8) for value in budgets[1:]):
        issues.append(_issue("budget_mismatch", "error", "Frame budgets are missing or differ."))
    phase_layouts = [session.manifest.get("gpu_phases") for session in sessions]
    if any(layout != phase_layouts[0] for layout in phase_layouts[1:]):
        issues.append(_issue("gpu_phase_layout_mismatch", "error", "GPU phase definitions differ."))
    issues.append(_issue("unrecorded_conditions", "warning", METHOD["limits"]))
    if any(session.metadata.get("source_dirty_at_configure") == "true" for session in sessions):
        issues.append(_issue("dirty_build_provenance", "warning", "Configure-time revision plus a dirty flag does not uniquely identify the measured source."))
    return issues


def compare_sessions(before: Sequence[SessionData | Path | str], after: Sequence[SessionData | Path | str],
                     options: ComparisonOptions | None = None) -> dict:
    options = options or ComparisonOptions()
    if not before or not after:
        raise ValueError("At least one recording is required on each side.")
    if options.warmup_frames < 0 or options.min_samples < 1 or options.statistic not in ("mean", "p50", "p95", "p99", "max"):
        raise ValueError("Invalid warmup, minimum sample count or statistic.")
    if any(not math.isfinite(value) or value < 0 for value in (options.relative_threshold, options.absolute_threshold_ms)):
        raise ValueError("Thresholds must be finite and nonnegative.")
    if options.asset_cohort not in (None, "models_available", "models_pending"):
        raise ValueError("Invalid asset cohort.")
    first = [item if isinstance(item, SessionData) else load_session(item) for item in before]
    second = [item if isinstance(item, SessionData) else load_session(item) for item in after]
    for side in (first, second):
        if len({session.path.resolve() for session in side}) != len(side):
            raise ValueError("A recording cannot be repeated within one side; use independent captures.")
    issues = _compatibility(first + second)
    if {session.path.resolve() for session in first} & {session.path.resolve() for session in second}:
        issues.append(_issue("same_recording", "warning", "The same recording occurs on both sides; this is a sanity comparison, not independent evidence."))
    if len(first) < 2 or len(second) < 2:
        issues.append(_issue("single_run", "warning", "At least one side has one capture. Differences are observations; repeat the same route on each build to assess variability."))
    before_groups, before_info = zip(*(_run_groups(session, options) for session in first))
    after_groups, after_info = zip(*(_run_groups(session, options) for session in second))
    if any(info["selected_frames"] == 0 for info in before_info + after_info):
        issues.append(_issue("empty_selection", "error", "A recording has no frames after selection/warmup."))
    all_keys = set().union(*(mapping.keys() for mapping in before_groups + after_groups))
    errors = any(item["severity"] == "error" for item in issues)
    groups = []
    mixture_changed = False
    for key in sorted(all_keys, key=repr):
        old = [mapping[key] for mapping in before_groups if key in mapping]
        new = [mapping[key] for mapping in after_groups if key in mapping]
        notes = []
        if not old or not new:
            notes.append(_issue("unmatched_group", "warning", "This scene/settings/model-availability cohort occurs on only one side."))
        if key[3] is None or key[4] == "unknown":
            notes.append(_issue("unknown_settings", "warning", "Observed settings or model availability are missing."))
        if len(old) != len(first) or len(new) != len(second):
            notes.append(_issue("partial_run_coverage", "warning", "This cohort is absent from some recordings; repeated-run evidence is incomplete."))
        for descriptor in WORKLOAD_DESCRIPTORS:
            name = "counter." + descriptor
            a, b = _aggregate(old, name, "p50"), _aggregate(new, name, "p50")
            if not a or not b:
                if descriptor in ("preparedModels", "preparedParticles") or bool(a) != bool(b):
                    notes.append(_issue("workload_mismatch", "warning", f"{descriptor} density measurements are missing on at least one side."))
                continue
            differences = [stat for stat in ("mean", "p50", "p95", "p99")
                           if abs(a["statistics"][stat] - b["statistics"][stat]) >
                           max(1.0, max(a["statistics"][stat], b["statistics"][stat]) * 0.10)]
            if differences:
                details = ", ".join(f"{stat} {a['statistics'][stat]:g} -> {b['statistics'][stat]:g}" for stat in differences)
                notes.append(_issue("workload_mismatch", "warning", f"{descriptor} distribution differs ({details}); object/effect density may differ."))
        shares = []
        for mappings, infos in ((before_groups, before_info), (after_groups, after_info)):
            shares.append(statistics.median(mapping.get(key, {}).get("frames", 0) / max(1, info["selected_frames"])
                                             for mapping, info in zip(mappings, infos)))
        changed_share = abs(shares[1] - shares[0]) > 0.10
        mixture_changed |= changed_share
        if changed_share:
            notes.append(_issue("workload_mix_changed", "warning", "This cohort's share differs by more than 10 percentage points; overall session averages would mix different workloads."))
        eligible = not errors and bool(old and new) and key[3] is not None and key[4] != "unknown" and not any(
            note["code"] in ("workload_mismatch", "partial_run_coverage") for note in notes)
        names = set(PRIMARY_METRICS).union(*(run["stats"].keys() for run in old + new))
        metrics = {name: _metric(name, old, new, eligible, options) for name in sorted(names)}
        coverage = {"before": [{name: dict(counts) for name, counts in run["coverage"].items()} for run in old],
                    "after": [{name: dict(counts) for name, counts in run["coverage"].items()} for run in new]}
        groups.append({"id": _key_object(key), "eligible": eligible, "before_runs": len(old), "after_runs": len(new),
                       "before_frames": sum(run["frames"] for run in old), "after_frames": sum(run["frames"] for run in new),
                       "before_share": shares[0], "after_share": shares[1], "issues": notes, "metrics": metrics,
                       "gpu_phase_coverage": coverage})
    primary = [group["metrics"][name]["verdict"] for group in groups for name in PRIMARY_METRICS if name in group["metrics"]]
    unmatched = any(any(note["code"] == "unmatched_group" for note in group["issues"]) for group in groups)
    if errors or not groups or mixture_changed or unmatched or not primary or any(
            value in ("incomparable", "uncertain", "unavailable") for value in primary):
        verdict = "inconclusive"
    elif "observed_improvement" in primary and "observed_regression" in primary:
        verdict = "mixed"
    elif "observed_regression" in primary:
        verdict = "observed_regression"
    elif "observed_improvement" in primary:
        verdict = "observed_improvement"
    else:
        verdict = "no_material_change"
    return {"schema": "sokoban.performance.comparison", "schema_version": 1,
            "overall": {"verdict": verdict, "note": "Verdict considers application and GPU frame costs in every selected matching cohort; no pooled session average is used."},
            "options": asdict(options), "method": METHOD, "issues": issues,
            "metadata_changes": {key: {"before": list(dict.fromkeys(run.metadata.get(key) for run in first)),
                                       "after": list(dict.fromkeys(run.metadata.get(key) for run in second))}
                                 for key in sorted(set().union(*(run.metadata.keys() for run in first + second)))
                                 if {run.metadata.get(key) for run in first} != {run.metadata.get(key) for run in second}},
            "before": list(before_info), "after": list(after_info), "groups": groups}


def _md(value: object) -> str:
    return html.escape(str(value)).replace("|", "\\|").replace("\n", " ").replace("`", "'")


def render_markdown(comparison: dict) -> str:
    options = comparison["options"]
    lines = ["# Performance session comparison", "", f"**{comparison['overall']['verdict'].replace('_', ' ')}**", "",
             f"Statistic: {options['statistic']}. Threshold: greater than both {options['relative_threshold'] * 100:g}% and {options['absolute_threshold_ms']:g} ms.",
             "Negative deltas mean lower observed cost. Repeated runs have equal weight; values are medians of per-run statistics.", "",
             "## Recordings", "", "| Side | Recording | Build / configure-time revision | Recorded / selected frames | Selected span (s) |",
             "|---|---|---|---:|---:|"]
    for side in ("before", "after"):
        for run in comparison[side]:
            build = run["metadata"].get("build_configuration", "unknown")
            revision = run["metadata"].get("source_revision_at_configure", "unknown")
            lines.append(f"| {side} | {_md(run['path'])} | {_md(build)} / {_md(revision)} | {run['recorded_frames']} / {run['selected_frames']} | {run['selected_span_seconds']:.3f} |")
    lines.extend(["", "## Checks and limitations", ""])
    for issue in comparison["issues"]:
        lines.append(f"- **{issue['severity']} / {_md(issue['code'])}:** {_md(issue['message'])}")
    lines.extend(["", "Raw p50 is the median; p95/p99 use nearest rank. Sparse samples cannot establish a stable tail. Run ranges/MAD are in JSON; range overlap is a heuristic, not a significance test.",
                  "Coverage below 90% or a change over 5 percentage points is uncertain. GPU phase execution-rate changes also qualify conditional costs. Missing timings are never zero.",
                  "Memory uses sampled current-usage maxima, with a 1 MiB absolute threshold. Workload counters are descriptive. CPU/GPU times and inclusive parent/child phases must not be added.", ""])
    for number, group in enumerate(comparison["groups"], 1):
        identity = group["id"]
        lines.extend([f"## Cohort {number}: {_md(identity['context'])}, level {identity['level']}, screen {identity['screen']}, {identity['asset_cohort']}", "",
                      f"Comparable: {'yes' if group['eligible'] else 'no'}. Frames: {group['before_frames']} before / {group['after_frames']} after. Runs: {group['before_runs']} / {group['after_runs']}.",
                      "Settings: " + _md(json.dumps(identity["settings"], sort_keys=True)), ""])
        for note in group["issues"]:
            lines.append(f"- **{_md(note['code'])}:** {_md(note['message'])}")
        metrics = group["metrics"]
        for name in PRIMARY_METRICS:
            row = metrics[name]
            first, second = row["before"], row["after"]
            if first and second and "over_budget_fraction" in first and "over_budget_fraction" in second:
                lines.append(f"Budget misses ({name}): {100 * first['over_budget_fraction']:.2f}% before / {100 * second['over_budget_fraction']:.2f}% after.")
        timings = sorted((name for name in metrics if not name.startswith(("memory.", "counter."))),
                         key=lambda name: (name not in PRIMARY_METRICS, -abs(metrics[name]["delta"] or 0), name))[:24]
        supporting = sorted(name for name in metrics if name.startswith(("memory.", "counter.")))
        for label, selected in (("Timing changes", timings), ("Workload counters and sampled memory", supporting)):
            if not selected:
                continue
            lines.extend(["", f"### {label}", "", "| Metric | Unit | Before | After | Delta | Change | Samples B / A | Assessment |",
                          "|---|---|---:|---:|---:|---:|---:|---|"])
            for name in selected:
                row = metrics[name]
                first, second = row["before"], row["after"]
                before = f"{first['value']:.4f}" if first else "unavailable"
                after = f"{second['value']:.4f}" if second else "unavailable"
                delta = f"{row['delta']:+.4f}" if row["delta"] is not None else "—"
                percent = f"{row['percent']:+.2f}%" if row["percent"] is not None else "—"
                samples = f"{first['samples'] if first else 0} / {second['samples'] if second else 0}"
                assessment = row["verdict"].replace('_', ' ')
                if row["verdict"] == "uncertain":
                    assessment += ": " + row["evidence"].replace('_', ' ')
                lines.append(f"| {_md(name)} | {row['unit']} | {before} | {after} | {delta} | {percent} | {samples} | {assessment} |")
        lines.extend(["", "All metrics, per-run variation, budget miss rates and phase execution/availability counts are in comparison.json.", ""])
    return "\n".join(lines)


def write_reports(comparison: dict, output: Path | str) -> tuple[Path, Path]:
    output = Path(output).resolve()
    for run in comparison["before"] + comparison["after"]:
        source = Path(run["path"]).resolve()
        if output == source or source in output.parents:
            raise ValueError("Comparison output must be outside the input recording directories.")
    paths = output / "comparison.json", output / "comparison.md"
    if any(path.exists() for path in paths):
        raise ValueError("Comparison artifacts already exist; choose a new output directory.")
    serialized = json.dumps(comparison, indent=2, ensure_ascii=False, allow_nan=False) + "\n"
    markdown = render_markdown(comparison)
    output.mkdir(parents=True, exist_ok=True)
    for path, content in zip(paths, (serialized, markdown)):
        with path.open("x", encoding="utf-8", newline="\n") as handle:
            handle.write(content)
    return paths


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--before", action="append", required=True, type=Path, help="Baseline session directory; repeat for independent runs.")
    parser.add_argument("--after", action="append", required=True, type=Path, help="Candidate session directory; repeat for independent runs.")
    parser.add_argument("--output", required=True, type=Path, help="New comparison output directory.")
    parser.add_argument("--warmup-frames", type=int, default=0, help="Explicitly exclude this many initial CPU frames in each recording.")
    parser.add_argument("--min-samples", type=int, default=120)
    parser.add_argument("--statistic", choices=("mean", "p50", "p95", "p99", "max"), default="p95")
    parser.add_argument("--threshold-percent", type=float, default=2.0)
    parser.add_argument("--threshold-ms", type=float, default=0.1)
    parser.add_argument("--context", action="append", default=[])
    parser.add_argument("--level", type=int)
    parser.add_argument("--screen", type=int)
    parser.add_argument("--asset-cohort", choices=("models_available", "models_pending"),
                        help="Explicitly select frames with or without currently unavailable models; does not guarantee textures are settled.")
    parser.add_argument("--fail-on-regression", action="store_true", help="Exit 1 for an overall observed regression; inspect JSON for inconclusive/mixed results.")
    args = parser.parse_args(argv)
    try:
        options = ComparisonOptions(args.warmup_frames, args.min_samples, args.threshold_percent / 100,
                                    args.threshold_ms, args.statistic, tuple(args.context), args.level, args.screen, args.asset_cohort)
        comparison = compare_sessions(args.before, args.after, options)
        paths = write_reports(comparison, args.output)
    except (ValueError, OSError, OverflowError) as error:
        print(f"Comparison failed: {error}", file=sys.stderr)
        return 2
    print(json.dumps({"verdict": comparison["overall"]["verdict"], "json": str(paths[0]), "markdown": str(paths[1]),
                      "errors": sum(issue["severity"] == "error" for issue in comparison["issues"])}))
    return int(args.fail_on_regression and comparison["overall"]["verdict"] == "observed_regression")


if __name__ == "__main__":
    raise SystemExit(main())
