#!/usr/bin/env python3
"""Repeat a verified route on before/after builds and compare independent runs."""
from __future__ import annotations

import argparse
import html
import json
import math
import os
from pathlib import Path
import sys
from urllib.parse import quote

try:
    from .compare_performance_sessions import ComparisonOptions
    from .performance_benchmark_runner import BuildSpec, BenchmarkOptions, mark_report_failure, run_benchmarks
    from .performance_session_statistics import STATISTICS
except ImportError:
    from compare_performance_sessions import ComparisonOptions
    from performance_benchmark_runner import BuildSpec, BenchmarkOptions, mark_report_failure, run_benchmarks
    from performance_session_statistics import STATISTICS


def _text(value: object) -> str:
    return html.escape(str(value), quote=False).replace("|", "&#124;").replace("\n", " ").replace("\r", " ")


def _number(value: object) -> str:
    return f"{value:.4f}" if not isinstance(value, bool) and isinstance(value, (int, float)) and math.isfinite(value) else "unavailable"


def _link(path: object, directory: Path, label: str) -> str:
    if not path:
        return "unavailable"
    target = Path(str(path)).resolve()
    try:
        relative = Path(os.path.relpath(target, directory)).as_posix()
    except ValueError:
        relative = target.as_posix()
    return f"[{_text(label)}](<{quote(relative, safe='/:.-_')}>)"


def render_benchmark_markdown(result: dict) -> str:
    """A readable run ledger; exact evidence and all cohorts remain in JSON."""
    directory = Path(result["manifest_path"]).resolve().parent
    comparison = result.get("comparison")
    verdict = comparison["overall"]["verdict"] if comparison else "unavailable"
    options = result.get("options", {})
    lines = ["# Repeated route benchmark", "", f"Execution: **{_text(result['status'])}**. Comparison: **{_text(verdict)}**.", "",
             _link(result["manifest_path"], directory, "Benchmark manifest") + " · " +
             _link(result.get("journal_path"), directory, "Durable run journal"), "",
             f"Requested measured runs per build: {options.get('runs', '?')}; discarded warmup runs per build: {options.get('warmup_runs', '?')}.", "",
             "Each run is a separate game process with fresh save/cache storage. Runs are sequential; before/after order alternates between pairs. Warmups are retained for inspection and excluded from comparisons. Full build hashing and warmups can warm filesystem/driver caches; this is not a cold-cache or resident-GPU-assets benchmark.", ""]
    if result.get("error"):
        lines.extend(["Execution error: " + _text(result["error"]), ""])
    paths = result.get("comparison_paths")
    if paths:
        if isinstance(paths, dict):
            json_path, md_path = paths.get("json"), paths.get("markdown")
        else:
            json_path, md_path = paths[0], paths[1]
        lines.extend([_link(md_path, directory, "Full comparison and compatibility findings") + " · " +
                      _link(json_path, directory, "Structured comparison"), ""])
    lines.extend(["## Build provenance", "", "| Build | Executable | Executable SHA-256 | Assets SHA-256 |", "|---|---|---|---|"])
    for side in ("before", "after"):
        build = result.get("builds", {}).get(side, {})
        inventory = build.get("runtime", build)
        executable = inventory.get("executable", {})
        if not isinstance(executable, dict):
            executable = {"path": executable}
        assets = inventory.get("assets", {})
        lines.append(f"| {side} | {_text(executable.get('path', 'unavailable'))} | {_text(executable.get('sha256', 'unavailable'))} | {_text(assets.get('sha256', 'unavailable'))} |")
    builds = result.get("builds", {})
    identities = [builds.get(side, {}).get("runtime", builds.get(side, {})) for side in ("before", "after")]
    binary_hashes = [value.get("sha256") if isinstance(value, dict) else None
                     for value in (identity.get("executable", {}) for identity in identities)]
    asset_hashes = [value.get("assets", {}).get("sha256") for value in identities]
    if binary_hashes[0] and binary_hashes[0] == binary_hashes[1] and asset_hashes[0] and asset_hashes[0] == asset_hashes[1]:
        lines.extend(["", "Both sides have identical executable and asset hashes. Inspect the recorded arguments and command inputs for any configured variant differences; identical inputs provide a control experiment."])
    lines.extend(["", "The manifest records exact commands, working directories, frozen route/solution inputs, runtime files and build checks. The executable, runtime assets and command-input files are checked for changes around each launch. No result is generated from a subset of successful runs.", "",
                  "## Run ledger", "", "Launch duration includes process startup, route preflight and shutdown; it is not measured frame cost.", "",
                  "| Order | Phase | Pair | Build | Iteration | Status | Launch seconds | Capture | Logs |", "|---:|---|---:|---|---:|---|---:|---|---|"])
    for run in result.get("runs", []):
        session = run.get("session")
        capture = _link(Path(session) / "summary.md", directory, "Session") if session else "unavailable"
        logs = " · ".join(_link(run.get(key), directory, key) for key in ("stdout", "stderr") if run.get(key))
        lines.append(f"| {run.get('sequence', '?')} | {_text(run.get('phase', '?'))} | {run.get('pair', '?')} | {_text(run.get('side', '?'))} | {run.get('iteration', '?')} | {_text(run.get('status', '?'))} | {_number(run.get('duration_seconds'))} | {capture} | {logs} |")
    if comparison:
        lines.extend(["", "## Run-to-run variability", "", "Selected statistic: **" + _text(comparison.get("options", {}).get("statistic", "unavailable")) + "**.", "",
                      "Each entry uses the selected statistic per run, then gives every run equal weight. Median, range, median absolute deviation (MAD), and individual values are milliseconds. Overlapping ranges qualify observed differences; this is a variability heuristic, not a statistical significance test.", "",
                      "| Context / puzzle / overworld screen / assets | Metric | Build | Run values (ms) | Median | Range | MAD | Assessment |",
                      "|---|---|---|---|---:|---|---:|---|"])
        for index, group in enumerate(comparison.get("groups", []), 1):
            key = group.get("id", {})
            cohort = f"{index}: {key.get('context')} / {key.get('puzzle')} / {key.get('overworldScreen')} / {key.get('asset_cohort')}"
            for name in ("application", "gpu_frame"):
                metric = group.get("metrics", {}).get(name, {})
                for side in ("before", "after"):
                    value = metric.get(side)
                    if value:
                        run_values = ", ".join(_number(item) for item in value.get("run_values", []))
                        span = _number(value.get("min")) + "–" + _number(value.get("max"))
                        lines.append(f"| {_text(cohort)} | {name} | {side} | {run_values} | {_number(value.get('value'))} | {span} | {_number(value.get('mad'))} | {_text(metric.get('verdict', 'unavailable'))} |")
        lines.extend(["", "All hardware/settings, route proof, sample counts, measurement coverage, workload/cohort and repeated-range checks remain in force. Inconclusive or mixed evidence is preserved; finishing the runner does not establish that an optimization helped.", ""])
    else:
        lines.extend(["", "No comparison was produced. Completed captures, failed-run artifacts and logs are retained; remaining runs are explicitly not run.", ""])
    return "\n".join(lines)


def write_benchmark_report(result: dict) -> Path:
    destination = Path(result["manifest_path"]).resolve().parent / "benchmark.md"
    markdown = render_benchmark_markdown(result)
    with destination.open("x", encoding="utf-8") as target:
        target.write(markdown + "\n")
    return destination


def _count(value: str) -> int:
    number = int(value)
    if number < 0:
        raise argparse.ArgumentTypeError("must be a nonnegative integer")
    return number


def _duration(value: str) -> float:
    number = float(value)
    if not math.isfinite(number) or number < 0:
        raise argparse.ArgumentTypeError("must be finite and nonnegative")
    return number


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--before-exe", required=True, type=Path)
    parser.add_argument("--after-exe", required=True, type=Path)
    parser.add_argument("--before-cwd", type=Path, help="Defaults to the before executable's directory")
    parser.add_argument("--after-cwd", type=Path, help="Defaults to the after executable's directory")
    route = parser.add_mutually_exclusive_group(required=True)
    route.add_argument("--solution-route", type=Path, help="Saved puzzle solution selection")
    route.add_argument("--replay-route", type=Path, help="Recorded per-frame input route")
    parser.add_argument("--solutions-directory", type=Path, help="Solution mode defaults to ./solutions; selected files are frozen")
    parser.add_argument("--output", type=Path, required=True, help="New benchmark directory; existing paths are never reused")
    parser.add_argument("--runs", type=_count, default=3, help="Measured launches per build (default: 3)")
    parser.add_argument("--warmup-runs", type=_count, default=1, help="Discarded launches per build (default: 1)")
    parser.add_argument("--timeout-seconds", type=_duration, default=600)
    parser.add_argument("--cooldown-seconds", type=_duration, default=0)
    for side in ("common", "before", "after"):
        parser.add_argument(f"--{side}-arg", action="append", default=[], help="One extra argv token; use = for tokens starting with --")
    parser.add_argument("--statistic", choices=STATISTICS, default="p95")
    parser.add_argument("--warmup-frames", type=_count, default=0, help="Frames excluded within every measured recording, independently of discarded launches")
    parser.add_argument("--min-samples", type=_count, default=120)
    parser.add_argument("--threshold-percent", type=_duration, default=2)
    parser.add_argument("--threshold-ms", type=_duration, default=0.1)
    parser.add_argument("--context", action="append", default=[])
    parser.add_argument("--puzzle", type=int)
    parser.add_argument("--overworld-screen", type=int)
    parser.add_argument("--asset-cohort", choices=("models_pending", "models_available"))
    parser.add_argument("--fail-on-regression", action="store_true", help="Exit 1 for an overall observed regression; inspect inconclusive/mixed evidence separately")
    args = parser.parse_args(argv)
    try:
        if args.runs == 0 or args.min_samples == 0 or args.timeout_seconds == 0:
            raise ValueError("runs, min-samples and timeout-seconds must be positive")
        if args.replay_route and args.solutions_directory:
            raise ValueError("--solutions-directory requires --solution-route")
        selected = args.solution_route or args.replay_route
        options = BenchmarkOptions(output=args.output.resolve(), route=selected.resolve(),
            route_kind="solution" if args.solution_route else "replay", runs=args.runs, warmup_runs=args.warmup_runs,
            timeout_seconds=args.timeout_seconds, cooldown_seconds=args.cooldown_seconds,
            solutions_directory=(args.solutions_directory or Path("solutions")).resolve() if args.solution_route else None,
            comparison_options=ComparisonOptions(warmup_frames=args.warmup_frames, min_samples=args.min_samples,
                relative_threshold=args.threshold_percent / 100, absolute_threshold_ms=args.threshold_ms,
                statistic=args.statistic, contexts=tuple(args.context), puzzle=args.puzzle, overworld_screen=args.overworld_screen, asset_cohort=args.asset_cohort))
        before = BuildSpec(args.before_exe.resolve(), args.before_cwd.resolve() if args.before_cwd else None,
                           tuple(args.common_arg + args.before_arg))
        after = BuildSpec(args.after_exe.resolve(), args.after_cwd.resolve() if args.after_cwd else None,
                          tuple(args.common_arg + args.after_arg))
        result = run_benchmarks(before, after, options)
        try:
            report = write_benchmark_report(result)
        except (OSError, ValueError, TypeError, KeyError) as error:
            mark_report_failure(result, str(error))
            report = None
        comparison = result.get("comparison")
        verdict = comparison["overall"]["verdict"] if comparison else None
        print(json.dumps({"status": result["status"], "verdict": verdict, "manifest": result["manifest_path"],
                          "markdown": str(report) if report else None, "comparison": result.get("comparison_paths"),
                          "error": result.get("error")}, allow_nan=False))
        if result["status"] == "cancelled":
            return 130
        if result["status"] != "complete":
            return 2
        return int(args.fail_on_regression and verdict == "observed_regression")
    except (OSError, ValueError, TypeError) as error:
        print(json.dumps({"status": "failed", "error": str(error)}, allow_nan=False))
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
