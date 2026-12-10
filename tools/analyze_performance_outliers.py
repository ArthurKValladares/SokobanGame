#!/usr/bin/env python3
"""Exact slow-frame tails and linked diagnostic context from a recorded session.

Only numeric JSONL samples establish whole-session statistics. The optional
bounded CPU trace archive supplies examples, never a representative distribution.
"""
from __future__ import annotations

import argparse
from bisect import bisect_right
from collections import defaultdict
from dataclasses import asdict, dataclass
import html
import json
import math
import os
from pathlib import Path
import sys
from typing import Sequence
from urllib.parse import quote

try:
    from .performance_session_data import SessionData, _decode_json, finite_metric, frame_context, load_session
    from .performance_session_statistics import metric_statistics, tail_count
except ImportError:
    from performance_session_data import SessionData, _decode_json, finite_metric, frame_context, load_session
    from performance_session_statistics import metric_statistics, tail_count


DEFAULT_METRICS = ("application", "start_to_start_interval", "gpu_frame")
LIMITS = (
    "Higher milliseconds are slower. Tails contain exactly the largest ceil(N/20) or ceil(N/100) valid samples; ties use culprit frame ID, then row frame ID.",
    "An interval is stored on row_frame_id but attributed to interval_frame_id, the preceding application frame. It includes that frame's pacing/recording and between-frame setup; attribution is not proof of a cause.",
    "CPU traces are bounded top-K examples, not all slowest-five/one-percent frames. Missing, disabled or truncated scopes are never measured zeroes; retained scopes cannot establish full-session scope percentiles.",
    "CPU trace frame windows end after rendering, before post-render asset prefetch, pacing and CPU-profiler processing. Numeric application includes post-render/profiler work; intervals also include capture overhead. Trace frame duration is not total application time.",
    "CPU args.frame_id identifies the snapshot that collected a completed scope; args.origin_frame_id identifies its starting frame. Worker scopes can cross frames and CPU scopes overlap, so their durations must not be summed as disjoint frame costs.",
    "GPU phases are durations joined by original application frame ID, with executed/available coverage. Nested phases overlap; no GPU-to-CPU clock alignment is available.",
    "scene_particles includes flames and other particle/translucency geometry. Effect counts describe source primitives before culling/tessellation/readiness, not isolated GPU costs; flame billboards are stateless and emittedSmokeParticles is a tagged subset of ordinary emissions.",
    "Streaming/memory snapshots are low cadence observations at their own sample times after CPU-frame start. A preceding observation is context, not proof that an upload or memory peak occurred within a slow frame.",
)


@dataclass(frozen=True)
class OutlierOptions:
    metrics: tuple[str, ...] = DEFAULT_METRICS
    top_frames: int = 20
    neighbors: int = 2
    warmup_frames: int = 0
    contexts: tuple[str, ...] = ()
    puzzle: int | None = None
    overworld_screen: int | None = None
    asset_cohort: str | None = None


def _issue(code: str, message: str) -> dict:
    return {"code": code, "severity": "warning", "message": message}


def _id(value) -> bool:
    return isinstance(value, int) and not isinstance(value, bool) and 0 < value < 1 << 64


def _strict_file(path: Path, max_bytes: int) -> dict:
    if path.stat().st_size > max_bytes:
        raise ValueError(f"{path.name} exceeds diagnostic size limit")
    value = _decode_json(path.read_text(encoding="utf-8"))
    def validate(item):
        if isinstance(item, float) and not math.isfinite(item):
            raise ValueError("nonfinite diagnostic number")
        if isinstance(item, str):
            item.encode("utf-8")
        elif isinstance(item, dict):
            for child in item.values():
                validate(child)
        elif isinstance(item, list):
            for child in item:
                validate(child)
    validate(value)
    if not isinstance(value, dict):
        raise ValueError("diagnostic root must be an object")
    return value


def _archive(session: SessionData) -> tuple[dict, dict[int, list[dict]], list[dict]]:
    info = {"status": "absent", "index_file": None, "trace_file": None,
            "policy": {}, "snapshot_records": {}, "candidates": [], "cpu_frames": {}}
    scopes: dict[int, list[dict]] = defaultdict(list)
    markers: dict[int, list[dict]] = defaultdict(list)
    issues = []
    diagnostic = session.manifest.get("outlier_diagnostics")
    if isinstance(diagnostic, dict):
        info["recorder_diagnostics"] = diagnostic
        if diagnostic.get("write_failed"):
            issues.append(_issue("trace_write_failed", "Optional CPU outlier archive write failed: " + str(diagnostic.get("error", "unknown error"))))
    index_path = session.path / "outliers.json"
    if not index_path.exists():
        issues.append(_issue("trace_archive_absent", "Optional CPU outlier archive is absent; numeric tails remain available."))
        return info, scopes, issues
    try:
        index = _strict_file(index_path, 8 * 1024 * 1024)
        if index.get("schema") != "sokoban.performance.outliers" or index.get("schema_version") != 1:
            raise ValueError("unsupported outlier index schema/version")
        name = index.get("trace_file")
        if not isinstance(name, str) or not name:
            raise ValueError("missing trace_file")
        trace_path = (session.path / name).resolve()
        if trace_path == session.path or session.path not in trace_path.parents:
            raise ValueError("trace_file escapes the session directory")
        frames = index.get("cpu_frames")
        candidates = index.get("candidates")
        if not isinstance(frames, list) or not isinstance(candidates, list):
            raise ValueError("cpu_frames/candidates must be arrays")
        for frame in frames:
            if not isinstance(frame, dict) or not _id(frame.get("frame_id")):
                raise ValueError("invalid CPU trace frame ID")
            if str(frame["frame_id"]) in info["cpu_frames"]:
                raise ValueError("duplicate CPU trace frame ID")
            if not isinstance(frame.get("status"), str) or not isinstance(frame.get("trace_available"), bool):
                raise ValueError("invalid CPU trace frame availability")
            info["cpu_frames"][str(frame["frame_id"])] = frame
        for candidate in candidates:
            if not isinstance(candidate, dict) or not _id(candidate.get("frame_id")) or not _id(candidate.get("row_frame_id")) or finite_metric(candidate.get("ms")) is None:
                raise ValueError("invalid diagnostic candidate")
        info.update(status="index_only", index_file=str(index_path), trace_file=str(trace_path),
                    policy=index.get("policy", {}), snapshot_records=index.get("snapshot_records", {}),
                    candidates=candidates)
        trace = _strict_file(trace_path, 128 * 1024 * 1024)
        events = trace.get("traceEvents")
        if not isinstance(events, list) or len(events) > 131072:
            raise ValueError("invalid or excessive Chrome trace events")
        for event in events:
            if not isinstance(event, dict):
                raise ValueError("invalid Chrome trace event")
            args = event.get("args", {})
            if not isinstance(args, dict) or not _id(args.get("frame_id")):
                continue  # Thread/process metadata has no collector frame.
            if event.get("ph") != "X":
                continue
            duration = finite_metric(event.get("dur"))
            if duration is None or not isinstance(event.get("name"), str):
                raise ValueError("invalid CPU scope duration/name")
            # Chrome durations are microseconds. A negative timestamp is valid
            # for a scope starting before the first retained snapshot.
            timestamp = event.get("ts")
            if isinstance(timestamp, bool) or not isinstance(timestamp, (int, float)) or not math.isfinite(timestamp):
                raise ValueError("invalid CPU scope timestamp")
            if event.get("cat") == "frame":
                markers[args["frame_id"]].append({"duration_ms": duration / 1000, "timestamp_us": timestamp})
                continue
            if event.get("cat") != "cpu":
                continue
            scopes[args["frame_id"]].append({"name": event["name"], "duration_ms": duration / 1000,
                "timestamp_us": timestamp, "thread_id": event.get("tid"),
                "snapshot_frame_id": args["frame_id"], "origin_frame_id": args.get("origin_frame_id"),
                "category": event.get("cat")})
        info["status"] = "available"
        for frame_id, frame in info["cpu_frames"].items():
            actual = len(scopes.get(int(frame_id), []))
            frame["observed_scope_events"] = actual
            frame["validated_trace_available"] = frame["trace_available"] and len(markers.get(int(frame_id), [])) == 1
            frame["scope_count_matches"] = actual == frame.get("retained_events")
            frame["frame_window"] = markers.get(int(frame_id), [None])[0]
            if frame["trace_available"] and (not frame["validated_trace_available"] or not frame["scope_count_matches"]):
                issues.append(_issue("trace_coverage_mismatch", f"Frame {frame_id} CPU trace marker or retained scope count disagrees with its index (observed {actual}, retained {frame.get('retained_events')})."))
        for frame_scopes in scopes.values():
            frame_scopes.sort(key=lambda item: (-item["duration_ms"], item["name"], item["timestamp_us"]))
    except (OSError, UnicodeError, ValueError, RecursionError, OverflowError) as error:
        info["status"] = "invalid" if info["status"] == "absent" else "index_only"
        scopes.clear()
        issues.append(_issue("trace_archive_invalid", f"Optional CPU outlier diagnostics unavailable: {error}"))
    return info, scopes, issues


def _asset_cohort(frame: dict) -> str:
    pending = finite_metric(frame.get("workload", {}).get("unavailableModels"))
    return "unknown" if pending is None else "models_pending" if pending else "models_available"


def _selected(session: SessionData, options: OutlierOptions) -> set[int]:
    return {frame["frame_id"] for frame in session.frames[options.warmup_frames:]
            if (not options.contexts or frame.get("context") in options.contexts)
            and (options.puzzle is None or frame.get("puzzle") == options.puzzle)
            and (options.overworld_screen is None or frame.get("overworldScreen") == options.overworld_screen)
            and (options.asset_cohort is None or _asset_cohort(frame) == options.asset_cohort)}


def _phase_names(session: SessionData) -> dict[int, str]:
    return {phase["index"]: phase["name"] for phase in session.manifest.get("gpu_phases", [])}


def _value(session: SessionData, row: dict, metric: str, phase_names: dict[int, str]) -> float | None:
    if metric == "gpu_frame" or metric.startswith("gpu."):
        gpu = session.gpu_frames.get(row["frame_id"])
        if gpu is None:
            return None
        if metric == "gpu_frame":
            return finite_metric(gpu.get("frame_ms")) if gpu.get("available") else None
        for phase in gpu.get("phases", []):
            if phase_names.get(phase.get("index")) == metric[4:]:
                return finite_metric(phase.get("ms")) if phase.get("executed") and phase.get("available") else None
        return None
    return finite_metric(row.get("cpu_phases_ms" if metric.startswith("cpu.") else "timings_ms", {}).get(metric[4:] if metric.startswith("cpu.") else metric))


def _coverage(ids: list[int], archive: dict, scopes: dict) -> dict:
    available = [frame_id for frame_id in ids if archive["status"] == "available"
                 and archive["cpu_frames"].get(str(frame_id), {}).get("validated_trace_available")]
    complete = [frame_id for frame_id in available if archive["cpu_frames"][str(frame_id)].get("complete") is True
                and archive["cpu_frames"][str(frame_id)].get("scope_count_matches")]
    return {"frames": len(ids), "traced_frames": len(available), "complete_trace_frames": len(complete),
            "fraction": len(available) / len(ids) if ids else None, "frame_ids": available,
            "complete_frame_ids": complete}


def analyze_session(path: str | Path | SessionData, options: OutlierOptions | None = None) -> dict:
    options = options or OutlierOptions()
    if not 1 <= options.top_frames <= 200 or not 0 <= options.neighbors <= 10 or options.warmup_frames < 0:
        raise ValueError("top_frames must be 1..200, neighbors 0..10 and warmup_frames nonnegative")
    if not options.metrics or any(not isinstance(name, str) or not name or name.startswith(("memory.", "counter.")) for name in options.metrics):
        raise ValueError("Select at least one duration metric")
    session = path if isinstance(path, SessionData) else load_session(path)
    archive, scopes, diagnostic_issues = _archive(session)
    rows = {frame["frame_id"]: frame for frame in session.frames}
    order = {frame["frame_id"]: index for index, frame in enumerate(session.frames)}
    selected = _selected(session, options)
    archive["selected_candidates"] = [candidate for candidate in archive["candidates"]
                                      if candidate["frame_id"] in selected]
    phases = _phase_names(session)
    available_metrics = set(DEFAULT_METRICS)
    for row in session.frames:
        available_metrics.update(row.get("timings_ms", {}))
        available_metrics.update("cpu." + name for name in row.get("cpu_phases_ms", {}))
    available_metrics.update("gpu." + name for name in phases.values())
    unknown = set(options.metrics) - available_metrics
    if unknown:
        raise ValueError("Unknown duration metric(s): " + ", ".join(sorted(unknown)))
    report = {"schema": "sokoban.performance.outlier_analysis", "schema_version": 1,
              "session": str(session.path), "capture_complete": session.manifest.get("complete"),
              "numeric_integrity": "incomplete" if any(issue.severity == "error" for issue in session.issues) else "valid",
              "metadata": session.metadata, "options": asdict(options), "recorded_frames": len(rows),
              "selected_frames": len(selected), "target_frame_ms": finite_metric(session.manifest.get("target_frame_ms")),
              "metrics": {}, "frames": {}, "diagnostics": archive,
              "issues": [asdict(issue) for issue in session.issues] + diagnostic_issues,
              "limits": list(LIMITS)}
    wanted = set()
    def neighbors(frame_id):
        index = order[frame_id]
        return [row["frame_id"] for row in session.frames[max(0, index - options.neighbors):index + options.neighbors + 1]]
    for metric in dict.fromkeys(options.metrics):
        samples = []
        unavailable = 0
        unattributed = 0
        for index, row in enumerate(session.frames):
            culprit = row["frame_id"]
            if metric == "start_to_start_interval":
                culprit = row.get("interval_frame_id")
                # Require the actual prior captured row, not a coincidentally
                # matching distant ID. Never manufacture an attribution.
                if culprit not in rows or index == 0 or session.frames[index - 1]["frame_id"] != culprit:
                    if row["frame_id"] in selected and finite_metric(row.get("timings_ms", {}).get(metric)) is not None:
                        unattributed += 1
                    continue
            if culprit not in selected:
                continue
            value = _value(session, row, metric, phases)
            if value is None:
                unavailable += 1
                continue
            samples.append({"frame_id": culprit, "row_frame_id": row["frame_id"], "ms": value})
        samples.sort(key=lambda sample: (-sample["ms"], sample["frame_id"], sample["row_frame_id"]))
        stats = metric_statistics([sample["ms"] for sample in samples], report["target_frame_ms"])
        result = {"statistics": stats, "valid_samples": len(samples), "unavailable_samples": unavailable,
                  "unattributed_intervals": unattributed, "tails": {}, "outliers": []}
        for percent, divisor in ((5, 20), (1, 100)):
            count = tail_count(len(samples), divisor)
            tail = samples[:count]
            ids = [sample["frame_id"] for sample in tail]
            result["tails"][str(percent)] = {"samples": count,
                "mean_ms": stats.get(f"tail{percent}_mean"), "frame_ids": ids,
                "row_frame_ids": [sample["row_frame_id"] for sample in tail],
                "trace_coverage": _coverage(ids, archive, scopes)}
        for rank, sample in enumerate(samples[:options.top_frames], 1):
            window = neighbors(sample["frame_id"])
            wanted.update(window)
            result["outliers"].append({**sample, "rank": rank, "neighbor_frame_ids": window,
                "attribution": "preceding_application_frame" if metric == "start_to_start_interval" else "original_application_frame",
                "row_context": {key: rows[sample["row_frame_id"]].get(key) for key in ("context", "puzzle", "overworldScreen")},
                "trace_coverage": _coverage([sample["frame_id"]], archive, scopes)})
        if unattributed:
            report["issues"].append(_issue("interval_unattributed", f"{unattributed} measured intervals lack their immediately preceding captured frame and were excluded."))
        report["metrics"][metric] = result
    # Include effect/phase candidates even when no primary duration is among its
    # top examples. These remain archive examples, not an exact scope population.
    for candidate in archive["selected_candidates"]:
        wanted.update(neighbors(candidate["frame_id"]))
    events_by_frame = defaultdict(list)
    for event in session.events:
        events_by_frame[event["frame_id"]].append(event)
    streaming = sorted((event for event in session.events if event.get("kind") == "asset_streaming"), key=lambda item: (item["frame_id"], item.get("elapsed_s") or 0))
    memory = sorted(session.memory, key=lambda item: (item["frame_id"], item.get("elapsed_s") or 0))
    streaming_ids = [item["frame_id"] for item in streaming]
    memory_ids = [item["frame_id"] for item in memory]
    def prior(items, ids, frame_id):
        index = bisect_right(ids, frame_id) - 1
        return items[index] if index >= 0 else None
    for frame_id in sorted(wanted, key=order.get):
        row = rows[frame_id]
        gpu = session.gpu_frames.get(frame_id)
        named_gpu = None if gpu is None else {**gpu, "phases": [{**phase, "name": phases.get(phase.get("index"))} for phase in gpu.get("phases", [])]}
        report["frames"][str(frame_id)] = {"frame_id": frame_id, "selected": frame_id in selected,
            "elapsed_s": row.get("elapsed_s"), "puzzle": row.get("puzzle"), "overworldScreen": row.get("overworldScreen"),
            "context": row.get("context"), "context_state": frame_context(session, frame_id),
            "timings_ms": row.get("timings_ms", {}), "cpu_phases_ms": row.get("cpu_phases_ms", {}),
            "workload": row.get("workload", {}), "effects": row.get("effects", {}),
            "asset_cohort": _asset_cohort(row), "gpu": named_gpu,
            "events": events_by_frame.get(frame_id, []), "latest_streaming_sample": prior(streaming, streaming_ids, frame_id),
            "latest_memory_sample": prior(memory, memory_ids, frame_id),
            "cpu_trace": archive["cpu_frames"].get(str(frame_id), {"frame_id": frame_id, "status": "not_archived", "trace_available": False}),
            "longest_retained_cpu_scopes": scopes.get(frame_id, [])[:20]}
    return report


def _escape(value) -> str:
    return html.escape(str(value)).replace("|", "&#124;").replace("\n", " ").replace("\r", " ")


def _number(value) -> str:
    return "unavailable" if value is None else f"{value:.3f}"


def _link(path, output: Path | None) -> str:
    if not path:
        return "unavailable"
    relative = os.path.relpath(path, output) if output else str(path)
    return "[" + _escape(Path(path).name) + "](" + quote(relative.replace("\\", "/"), safe="/:.") + ")"


def render_markdown(report: dict, output_directory: Path | None = None) -> str:
    lines = ["# Slow-frame analysis", "", f"Session: `{_escape(report['session'])}`. Numeric integrity: **{report['numeric_integrity']}**; capture complete: **{report['capture_complete']}**.",
             f"Selected {report['selected_frames']} of {report['recorded_frames']} CPU frames. Higher milliseconds are slower.", "",
             "| Metric | Valid N | p95 ms | p99 ms | Max ms | Slowest 5% mean ms (K) | Slowest 1% mean ms (K) |", "|---|---:|---:|---:|---:|---:|---:|"]
    for metric, value in report["metrics"].items():
        stats = value["statistics"]
        lines.append(f"| {_escape(metric)} | {value['valid_samples']} | {_number(stats.get('p95'))} | {_number(stats.get('p99'))} | {_number(stats.get('max'))} | {_number(stats.get('tail5_mean'))} ({stats.get('tail5_samples', 0)}) | {_number(stats.get('tail1_mean'))} ({stats.get('tail1_samples', 0)}) |")
    diagnostic = report["diagnostics"]
    lines.extend(["", "CPU trace archive: **" + diagnostic["status"] + "**. " + _link(diagnostic["trace_file"], output_directory) + "; index " + _link(diagnostic["index_file"], output_directory) + ". Open the trace in Perfetto/Chrome and search `args.frame_id`; CPU `origin_frame_id` can differ.", ""])
    for metric, result in report["metrics"].items():
        lines.extend(["## " + _escape(metric), ""])
        for percent, tail in result["tails"].items():
            coverage = tail["trace_coverage"]
            lines.append(f"Slowest {percent}%: exactly {tail['samples']} samples; {coverage['traced_frames']}/{coverage['frames']} have retained CPU traces ({coverage['complete_trace_frames']} complete). Full tail frame/row IDs are in outliers.json.")
        lines.extend(["", "| Rank | Cost ms | Culprit frame | Metric row | Context | CPU trace | Neighbors |", "|---:|---:|---:|---:|---|---|---|"])
        for item in result["outliers"]:
            frame = report["frames"][str(item["frame_id"])]
            identity = f"{frame['context']} {frame['puzzle']}/{frame['overworldScreen']}"
            lines.append(f"| {item['rank']} | {_number(item['ms'])} | [#{item['frame_id']}](#frame-{item['frame_id']}) | {item['row_frame_id']} | {_escape(identity)} | {_escape(frame['cpu_trace']['status'])} | {', '.join(map(str, item['neighbor_frame_ids']))} |")
        lines.append("")
    effect_candidates = [candidate for candidate in diagnostic["selected_candidates"]
                         if candidate.get("metric") in ("gpu.scene_particles", "cpu_effect_scope_max")]
    lines.extend(["## Retained effect/particle examples", "",
                  "These are bounded archive examples within the selection, not full-population percentiles. CPU cost is the maximum single inclusive scope, not a sum; scene_particles also includes other particle geometry.", "",
                  "| Trigger | Cost ms | Scope | Scope origin | Snapshot/frame | CPU trace |",
                  "|---|---:|---|---:|---:|---|"])
    for candidate in effect_candidates:
        frame_id = candidate["frame_id"]
        frame = report["frames"][str(frame_id)]
        lines.append(f"| {_escape(candidate['metric'])} | {_number(candidate['ms'])} | {_escape(candidate.get('scope_name', 'shared GPU phase'))} | {_escape(candidate.get('scope_origin_frame_id', 'unavailable'))} | [#{frame_id}](#frame-{frame_id}) | {_escape(frame['cpu_trace']['status'])} |")
    if not effect_candidates:
        lines.extend(["", "No retained effect/particle candidates match the selection."])
    lines.extend(["", "## Linked frame context", "", "GPU phase values are structured durations only. CPU scopes below are the longest retained examples, can overlap, and exclude work outside the trace window.", ""])
    for frame_id, frame in report["frames"].items():
        lines.extend([f'<a id="frame-{frame_id}"></a>', f"### Frame {frame_id}", "",
                      f"Context: {_escape(frame['context'])}, puzzle/overworld screen {frame['puzzle']}/{frame['overworldScreen']}; CPU trace {_escape(frame['cpu_trace']['status'])}, complete={frame['cpu_trace'].get('complete', False)}.", "",
                      "```json", json.dumps({key: frame[key] for key in ("timings_ms", "cpu_phases_ms", "effects", "workload", "gpu", "cpu_trace", "longest_retained_cpu_scopes", "latest_streaming_sample", "latest_memory_sample", "events", "context_state")}, ensure_ascii=True, allow_nan=False, indent=2), "```", ""])
    lines.extend(["## Interpretation limits", ""] + ["- " + item for item in report["limits"]])
    if report["issues"]:
        lines.extend(["", "## Input and diagnostic issues", ""] + [f"- **{item['severity']} / {_escape(item['code'])}**: {_escape(item['message'])}" for item in report["issues"]])
    return "\n".join(lines) + "\n"


def write_reports(report: dict, output: str | Path) -> tuple[Path, Path]:
    directory = Path(output).resolve()
    session = Path(report["session"]).resolve()
    if directory == session or session in directory.parents:
        raise ValueError("Output directory must be outside the input session")
    md_path, json_path = directory / "outliers.md", directory / "outliers.json"
    if md_path.exists() or json_path.exists():
        raise ValueError("Outlier report artifacts already exist; choose a new output directory")
    payload = json.dumps(report, ensure_ascii=True, allow_nan=False, indent=2) + "\n"
    markdown = render_markdown(report, directory)
    directory.mkdir(parents=True, exist_ok=True)
    with json_path.open("x", encoding="utf-8") as target:
        target.write(payload)
    with md_path.open("x", encoding="utf-8") as target:
        target.write(markdown)
    return md_path, json_path


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--session", required=True, type=Path, help="Exact unique session directory")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--metric", action="append", help="Duration name, cpu.PHASE or gpu.PHASE; repeat to select several")
    parser.add_argument("--top-frames", type=int, default=20)
    parser.add_argument("--neighbors", type=int, default=2)
    parser.add_argument("--warmup-frames", type=int, default=0)
    parser.add_argument("--context", action="append", default=[])
    parser.add_argument("--puzzle", type=int)
    parser.add_argument("--overworld-screen", type=int)
    parser.add_argument("--asset-cohort", choices=("models_pending", "models_available", "unknown"))
    args = parser.parse_args(argv)
    try:
        report = analyze_session(args.session, OutlierOptions(tuple(args.metric or DEFAULT_METRICS), args.top_frames,
            args.neighbors, args.warmup_frames, tuple(args.context), args.puzzle, args.overworld_screen, args.asset_cohort))
        md_path, json_path = write_reports(report, args.output)
        print(json.dumps({"numeric_integrity": report["numeric_integrity"], "markdown": str(md_path),
                          "json": str(json_path), "blocking_errors": sum(issue["severity"] == "error" for issue in report["issues"])}))
        return 0
    except (ValueError, OSError, OverflowError, RecursionError) as error:
        print(json.dumps({"error": str(error)}), file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
