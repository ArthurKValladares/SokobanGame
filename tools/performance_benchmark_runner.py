"""Sequential, journaled before/after route experiments (standard library only).

Every launch gets a fresh process and fresh save/cache parent. Discarded warmup
runs warm operating-system/driver/thermal state; they do not preserve in-process
assets or the isolated pipeline cache. No shell, build command or git operation
is invoked. Failed or cancelled launches never produce a partial-run comparison;
completed evidence remains available if a later compatibility/report check fails.
"""
from __future__ import annotations

from dataclasses import asdict, dataclass, field
from datetime import datetime, timezone
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import time
import uuid

try:
    from .compare_performance_sessions import ComparisonOptions, compare_sessions, write_reports
    from .performance_session_data import _decode_json, load_session
    from .performance_session_statistics import STATISTICS
    from .performance_benchmark_provenance import fingerprint_file, inventory_runtime, verify_inventory
except ImportError:
    from compare_performance_sessions import ComparisonOptions, compare_sessions, write_reports
    from performance_session_data import _decode_json, load_session
    from performance_session_statistics import STATISTICS
    from performance_benchmark_provenance import fingerprint_file, inventory_runtime, verify_inventory


@dataclass(frozen=True)
class BuildSpec:
    executable: Path
    cwd: Path | None = None
    arguments: tuple[str, ...] = ()


@dataclass(frozen=True)
class BenchmarkOptions:
    output: Path
    route: Path
    route_kind: str = "auto"
    runs: int = 3
    warmup_runs: int = 1
    timeout_seconds: float = 600.0
    cooldown_seconds: float = 0.0
    solutions_directory: Path | None = None
    comparison_options: ComparisonOptions = field(default_factory=ComparisonOptions)


@dataclass(frozen=True)
class RunPlan:
    sequence: int
    pair: int
    side: str
    phase: str
    iteration: int


_OWNED_FLAGS = frozenset((
    "--record-route", "--replay-route", "--solution-route", "--solutions-directory",
    "--route-frames", "--route-moves", "--save-directory", "--performance-session",
    "--smoke-frames", "--title", "--edit", "--bake-tile-thumbnails", "--continue",
    "--puzzle",
))
_HEX = re.compile(r"[0-9a-f]{16}\Z")
_MAX_INPUT_BYTES = 64 * 1024 * 1024


def _utc() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="milliseconds")


def _path(value: str | Path) -> Path:
    return Path(value).expanduser().resolve()


def _integer(value, low: int, high: int) -> bool:
    return isinstance(value, int) and not isinstance(value, bool) and low <= value <= high


def _validate_options(options: BenchmarkOptions) -> None:
    if not _integer(options.runs, 1, 100) or not _integer(options.warmup_runs, 0, 20):
        raise ValueError("runs must be 1..100 and warmup_runs 0..20")
    if options.route_kind not in ("auto", "solution", "replay"):
        raise ValueError("route_kind must be auto, solution or replay")
    for name, value, positive, maximum in (
        ("timeout_seconds", options.timeout_seconds, True, 86400),
        ("cooldown_seconds", options.cooldown_seconds, False, 3600),
    ):
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value < 0 or (positive and value == 0) or value > maximum:
            raise ValueError(f"{name} must be finite, {'positive' if positive else 'nonnegative'} and <= {maximum}")
    comparison = options.comparison_options
    if not isinstance(comparison, ComparisonOptions):
        raise ValueError("comparison_options must be ComparisonOptions")
    # Reject malformed analysis settings before launching expensive processes.
    if (not _integer(comparison.warmup_frames, 0, (1 << 63) - 1)
            or not _integer(comparison.min_samples, 1, (1 << 63) - 1)
            or comparison.statistic not in STATISTICS
            or comparison.asset_cohort not in (None, "models_available", "models_pending")):
        raise ValueError("Invalid comparison frame warmup/minimum")
    if any(isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value < 0
           for value in (comparison.relative_threshold, comparison.absolute_threshold_ms)):
        raise ValueError("Comparison thresholds must be finite and nonnegative")


def plan_runs(options: BenchmarkOptions) -> list[RunPlan]:
    """AB, BA, AB, ... pairs, including discarded warmups in that order."""
    _validate_options(options)
    plans = []
    for pair in range(options.warmup_runs + options.runs):
        warmup = pair < options.warmup_runs
        iteration = pair + 1 if warmup else pair - options.warmup_runs + 1
        for side in (("before", "after") if pair % 2 == 0 else ("after", "before")):
            plans.append(RunPlan(len(plans) + 1, pair + 1, side, "warmup" if warmup else "measurement", iteration))
    return plans


def _validate_build(build: BuildSpec) -> dict:
    executable = _path(build.executable)
    cwd = _path(build.cwd) if build.cwd is not None else executable.parent
    if not executable.is_file() or not cwd.is_dir():
        raise ValueError(f"Executable or working directory is missing: {executable}; {cwd}")
    if os.name == "nt" and executable.suffix.lower() not in (".exe", ".com"):
        raise ValueError("Windows benchmark executable must be a native .exe or .com, never a batch/shell script")
    if isinstance(build.arguments, (str, bytes)):
        raise ValueError("Build arguments must be a sequence of separate strings")
    arguments = list(build.arguments)
    for argument in arguments:
        if not isinstance(argument, str) or "\0" in argument:
            raise ValueError("Build arguments must be strings without NUL")
        flag = argument.split("=", 1)[0]
        if flag in _OWNED_FLAGS or flag.startswith("--evidence-"):
            raise ValueError(f"Benchmark owns this game argument: {flag}")
    return {"executable": str(executable), "cwd": str(cwd), "arguments": arguments}


def _atomic_manifest(path: Path, value: dict) -> None:
    temporary = path.with_name(path.name + ".tmp")
    with temporary.open("w", encoding="utf-8", newline="\n") as handle:
        json.dump(value, handle, ensure_ascii=True, allow_nan=False, indent=2)
        handle.write("\n")
        handle.flush()
        os.fsync(handle.fileno())
    os.replace(temporary, path)


def _journal(result: dict, kind: str, **details) -> None:
    with Path(result["journal_path"]).open("a", encoding="utf-8", newline="\n") as handle:
        json.dump({"time_utc": _utc(), "event": kind, **details}, handle, ensure_ascii=True, allow_nan=False)
        handle.write("\n")
        handle.flush()
        os.fsync(handle.fileno())


def _persist(result: dict, kind: str, **details) -> None:
    # Journal first: even interruption between these writes leaves a durable
    # transition and the previous manifest, never a false successful manifest.
    _journal(result, kind, **details)
    _atomic_manifest(Path(result["manifest_path"]), result)


def _read_input(path: Path, maximum: int = _MAX_INPUT_BYTES) -> bytes:
    with path.open("rb") as handle:
        data = handle.read(maximum + 1)
    if not data or len(data) > maximum:
        raise ValueError(f"Input is empty or exceeds {maximum} bytes: {path}")
    return data


def _snapshot_file(source: Path, destination: Path, maximum: int = _MAX_INPUT_BYTES) -> dict:
    before = fingerprint_file(source)
    data = _read_input(source, maximum)
    digest = hashlib.sha256(data).hexdigest()
    if before["sha256"] != digest or before != fingerprint_file(source):
        raise ValueError(f"Input changed while snapshotting: {source}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with destination.open("xb") as handle:
        handle.write(data)
        handle.flush()
        os.fsync(handle.fileno())
    snapshot = fingerprint_file(destination)
    return {"source": before, "snapshot": snapshot, "sha256": snapshot["sha256"], "size": snapshot["size"]}


def _fnv_text(data: bytes) -> str:
    digest = 0xcbf29ce484222325
    for byte in data:
        digest = ((digest ^ byte) * 0x100000001b3) & ((1 << 64) - 1)
    return f"{digest:016x}"


def _snapshot_inputs(options: BenchmarkOptions, output: Path) -> dict:
    source = _path(options.route)
    route = _snapshot_file(source, output / "inputs" / "route.json")
    document = _decode_json(Path(route["snapshot"]["path"]).read_text(encoding="utf-8"))
    if not isinstance(document, dict) or not _integer(document.get("schema_version"), 1, 2):
        raise ValueError("Unsupported route schema version")
    schema = document.get("schema")
    kind = "solution" if schema == "sokoban.performance.solution_route" else "replay" if schema == "sokoban.gameplay.route" else None
    if kind is None or options.route_kind not in ("auto", kind):
        raise ValueError("Route schema does not match the requested route kind")
    info = {"route_kind": kind, "route": route, "solutions": [], "bindings": {}}
    if kind == "solution":
        legacy = document["schema_version"] == 1
        selection = "screens" if legacy else "puzzles"
        name, entries, seed = document.get("name"), document.get(selection), document.get("random_seed")
        if (route["size"] > 1024 * 1024 or set(document) != {"schema", "schema_version", "name", "random_seed", selection}
                or not isinstance(name, str) or not 1 <= len(name.encode("utf-8")) <= 128 or not name.strip(" \t")
                or any(ord(character) < 32 or ord(character) == 127 for character in name)
                or not _integer(seed, 0, (1 << 32) - 1) or not isinstance(entries, list) or not 1 <= len(entries) <= 256):
            raise ValueError("Invalid solution route name, seed or puzzle selection")
        solutions = _path(options.solutions_directory) if options.solutions_directory is not None else Path(__file__).resolve().parents[1] / "solutions"
        seen = set()
        framed = bytearray()
        for entry in entries:
            if legacy:
                if (not isinstance(entry, dict) or set(entry) != {"level", "screen"}
                        or any(not _integer(value, 0, (1 << 31) - 1) for value in entry.values())):
                    raise ValueError("Invalid legacy puzzle selection")
                diagonal = entry["level"] + entry["screen"]
                puzzle = diagonal * (diagonal + 1) // 2 + entry["screen"]
            else:
                puzzle = entry
            if not _integer(puzzle, 0, (1 << 31) - 1) or puzzle in seen:
                raise ValueError("Solution route contains an invalid or duplicate puzzle ID")
            seen.add(puzzle)
            filename = f"puzzle{puzzle}.solution"
            source_file = solutions / filename
            if not source_file.exists():
                diagonal = (math.isqrt(8 * puzzle + 1) - 1) // 2
                index = puzzle - diagonal * (diagonal + 1) // 2
                old_name = solutions / f"level{diagonal - index}-screen{index}.solution"
                if old_name.is_file():
                    source_file = old_name
            copied = _snapshot_file(source_file, output / "inputs" / "solutions" / filename)
            info["solutions"].append(copied)
            for part in (f"Puzzle {puzzle}".encode("utf-8"), Path(copied["snapshot"]["path"]).read_bytes()):
                framed.extend(str(len(part)).encode("ascii") + b":" + part)
        info["solutions_directory"] = str(output / "inputs" / "solutions")
        info["bindings"] = {"route_mode": "solution_replay", "route_solution_count": str(len(entries)),
                            "route_solutions_fingerprint": _fnv_text(framed)}
    else:
        if document["schema_version"] != 1:
            raise ValueError("Unsupported gameplay replay version")
        count = document.get("frame_count")
        if not _integer(count, 1, 216000) or not isinstance(document.get("frames"), list) or len(document["frames"]) != count:
            raise ValueError("Replay route must contain 1..216000 frames matching frame_count")
        bindings = {"route_mode": "replay", "route_expected_frames": str(count)}
        for key, metadata in (("payload_fingerprint", "route_id"), ("content_fingerprint", "route_content_fingerprint"),
                              ("initial_state_fingerprint", "route_initial_state_fingerprint"), ("settings_fingerprint", "route_settings_fingerprint")):
            value = document.get(key)
            if not isinstance(value, str) or not _HEX.fullmatch(value):
                raise ValueError(f"Replay route is missing a valid {key}")
            bindings[metadata] = value
        info["bindings"] = bindings
    return info


def _file_changed(expected: dict) -> str | None:
    try:
        current = fingerprint_file(Path(expected["path"]))
        if current["sha256"] != expected["sha256"] or current["size"] != expected["size"]:
            return f"Input changed: {expected['path']}"
    except (OSError, ValueError) as error:
        return f"Input unavailable: {expected['path']}: {error}"
    return None


def _verify_inputs(result: dict) -> list[str]:
    errors = []
    for build in result["builds"].values():
        errors.extend(verify_inventory(build))
        for expected in [build["executable"]] + build["argument_files"]:
            if error := _file_changed(expected):
                errors.append(error)
    for source in [result["inputs"]["route"]] + result["inputs"]["solutions"]:
        if error := _file_changed(source["snapshot"]):
            errors.append(error)
    return errors


def _run_command(build: dict, row: dict, inputs: dict) -> list[str]:
    command = [build["executable"]["path"], *build["arguments"],
               "--solution-route" if inputs["route_kind"] == "solution" else "--replay-route",
               inputs["route"]["snapshot"]["path"]]
    if inputs["route_kind"] == "solution":
        command.extend(("--solutions-directory", inputs["solutions_directory"]))
    command.extend(("--save-directory", row["save_root"], "--performance-session", row["capture_root"]))
    return command


def _one_session(capture_root: Path) -> Path:
    children = list(capture_root.iterdir())
    if len(children) != 1 or not children[0].is_dir() or children[0].is_symlink() or not (children[0] / "manifest.json").is_file():
        raise ValueError(f"Expected exactly one session directory with manifest in {capture_root}; found {len(children)} entries")
    if children[0].resolve().parent != capture_root.resolve():
        raise ValueError("Captured session escapes its reserved directory")
    return children[0].resolve()


def _validate_session(path: Path, inputs: dict) -> tuple[object, dict]:
    session = load_session(path)
    proof = compare_sessions([session], [session], ComparisonOptions(min_samples=1))
    errors = [issue for issue in proof["issues"] if issue["severity"] == "error"]
    if errors or not proof["route_provenance"]["verified"]:
        raise ValueError("Captured route failed integrity/proof validation: " + "; ".join(issue["message"] for issue in errors))
    for key, expected in inputs["bindings"].items():
        if session.metadata.get(key) != expected:
            raise ValueError(f"Captured route does not match snapshotted input: {key}")
    return session, proof["route_provenance"]


def _terminate(process: subprocess.Popen) -> None:
    if process.poll() is None:
        try:
            process.terminate()
        except ProcessLookupError:
            pass
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)


def _finish_failed(result: dict, status: str, error: str) -> dict:
    result["status"] = status
    result["error"] = error
    result["finished_utc"] = _utc()
    for row in result["runs"]:
        if row["status"] == "planned":
            row["status"] = "not_run"
            row["error"] = "Experiment stopped after cancellation/failure; no partial comparison was made"
    _persist(result, "experiment_" + status, error=error)
    return result


def run_benchmarks(before: BuildSpec, after: BuildSpec, options: BenchmarkOptions) -> dict:
    """Run a new experiment, returning its durable manifest and comparison.

    Invalid options/existing output raise before any launch. Once the output is
    reserved, process/proof/input failures and KeyboardInterrupt are recorded as
    terminal failed/cancelled manifests. Remaining runs are explicitly not_run.
    """
    plans = plan_runs(options)
    builds = {"before": _validate_build(before), "after": _validate_build(after)}
    output = _path(options.output)
    for build in builds.values():
        assets = (Path(build["executable"]).parent / "assets").resolve()
        if output == assets or assets in output.parents:
            raise ValueError("Benchmark output must be outside either build's runtime assets")
    output.mkdir(parents=True, exist_ok=False)
    result = {"schema": "sokoban.performance.benchmark", "schema_version": 1, "id": str(uuid.uuid4()),
              "status": "initializing", "error": "", "started_utc": _utc(), "finished_utc": None,
              "manifest_path": str(output / "manifest.json"), "journal_path": str(output / "journal.jsonl"),
              "options": {"route": str(_path(options.route)), "route_kind": options.route_kind,
                          "runs": options.runs, "warmup_runs": options.warmup_runs,
                          "timeout_seconds": options.timeout_seconds, "cooldown_seconds": options.cooldown_seconds,
                          "comparison": asdict(options.comparison_options)},
              "builds": builds, "inputs": {},
              "runs": [{**asdict(plan), "status": "planned", "error": "", "session": None, "returncode": None} for plan in plans],
              "comparison": None, "comparison_paths": [],
              "method": "Sequential fresh-process AB/BA pairs; all warmups verified but excluded from comparison. "
                        "Fresh isolated save/cache parents per launch. Warmups and provenance hashing warm OS/driver caches; this is not a cold-cache experiment. "
                        "Frozen route/solution snapshots define the input workload; later original-source edits do not alter it. "
                        "Run ranges and MAD describe observed variability, not causal or statistical-significance proof."}
    process = None
    active_row = None
    sessions = {"before": [], "after": []}
    environment = os.environ.copy()
    try:
        _persist(result, "experiment_created")
        result["inputs"] = _snapshot_inputs(options, output)
        for build in builds.values():
            runtime = inventory_runtime(Path(build["executable"]), Path(build["cwd"]))
            build.update(runtime)
            build["argument_files"] = []
            # Script/interpreter prefixes are executable inputs. Flag values
            # can deliberately refer to mutable logs or original route sources;
            # they are retained verbatim, not mistaken for executable artifacts.
            for argument in build["arguments"]:
                if argument.startswith("-"):
                    break
                path = Path(argument)
                if not path.is_absolute():
                    path = Path(build["cwd"]) / path
                if path.is_file():
                    build["argument_files"].append(fingerprint_file(path.resolve()))
        result["status"] = "running"
        _persist(result, "inputs_frozen")
        for row in result["runs"]:
            active_row = row
            if changes := _verify_inputs(result):
                raise ValueError("Provenance changed before launch: " + "; ".join(changes))
            run_root = output / "runs" / f"{row['sequence']:03d}-{row['phase']}-{row['side']}-{row['iteration']:02d}"
            run_root.mkdir(parents=True, exist_ok=False)
            save_root, capture_root = run_root / "state", run_root / "captures"
            save_root.mkdir()
            capture_root.mkdir()
            row.update(save_root=str(save_root), capture_root=str(capture_root),
                       stdout=str(run_root / "stdout.log"), stderr=str(run_root / "stderr.log"),
                       cwd=builds[row["side"]]["cwd"], started_utc=_utc())
            row["command"] = _run_command(builds[row["side"]], row, result["inputs"])
            row["status"] = "running"
            _persist(result, "run_starting", sequence=row["sequence"], command=row["command"], cwd=row["cwd"])
            started = time.monotonic()
            with Path(row["stdout"]).open("xb") as stdout, Path(row["stderr"]).open("xb") as stderr:
                process = subprocess.Popen(row["command"], cwd=row["cwd"], env=environment,
                                           stdout=stdout, stderr=stderr, stdin=subprocess.DEVNULL, shell=False)
                row["pid"] = process.pid
                _persist(result, "run_started", sequence=row["sequence"], pid=process.pid)
                try:
                    try:
                        row["returncode"] = process.wait(timeout=options.timeout_seconds)
                    except subprocess.TimeoutExpired:
                        _terminate(process)
                        row["returncode"] = process.returncode
                        raise ValueError(f"Run {row['sequence']} exceeded {options.timeout_seconds:g} seconds")
                    except KeyboardInterrupt:
                        # Stop while the log descriptors are still open, then
                        # fsync all output in finally before recording cancel.
                        _terminate(process)
                        row["returncode"] = process.returncode
                        raise
                finally:
                    row["duration_seconds"] = time.monotonic() - started
                    row["finished_utc"] = _utc()
                    stdout.flush()
                    stderr.flush()
                    os.fsync(stdout.fileno())
                    os.fsync(stderr.fileno())
            process = None
            _persist(result, "run_exited", sequence=row["sequence"], returncode=row["returncode"])
            if changes := _verify_inputs(result):
                raise ValueError("Provenance changed during launch: " + "; ".join(changes))
            if row["returncode"] != 0:
                raise ValueError(f"Run {row['sequence']} exited with status {row['returncode']}; inspect its logs")
            row["session"] = str(_one_session(capture_root))
            session, proof = _validate_session(Path(row["session"]), result["inputs"])
            row["proof"] = proof
            row["status"] = "verified"
            if row["phase"] == "measurement":
                sessions[row["side"]].append(session)
            _persist(result, "run_verified", sequence=row["sequence"], session=row["session"], phase=row["phase"])
            if options.cooldown_seconds and row is not result["runs"][-1]:
                _journal(result, "cooldown", seconds=options.cooldown_seconds)
                time.sleep(options.cooldown_seconds)
            active_row = None
        if changes := _verify_inputs(result):
            raise ValueError("Provenance changed before comparison: " + "; ".join(changes))
        result["status"] = "comparing"
        _persist(result, "comparison_starting")
        comparison = compare_sessions(sessions["before"], sessions["after"], options.comparison_options)
        result["comparison"] = comparison
        errors = [issue for issue in comparison["issues"] if issue["severity"] == "error"]
        if errors or not comparison["route_provenance"]["verified"]:
            raise ValueError("Experiment comparison failed integrity/proof compatibility: " + "; ".join(issue["message"] for issue in errors))
        paths = write_reports(comparison, output / "comparison")
        result["comparison_paths"] = [str(path) for path in paths]
        result["status"] = "complete"
        result["finished_utc"] = _utc()
        _persist(result, "experiment_complete", verdict=comparison["overall"]["verdict"])
        return result
    except KeyboardInterrupt:
        if process is not None:
            _terminate(process)
        if active_row is not None and active_row["status"] == "running":
            active_row.update(status="cancelled", error="Interrupted by user", finished_utc=_utc(),
                              returncode=process.returncode if process else active_row["returncode"])
            _journal(result, "run_cancelled", sequence=active_row["sequence"], returncode=active_row["returncode"])
        return _finish_failed(result, "cancelled", "Interrupted by user; no partial comparison was made")
    except (OSError, ValueError, RuntimeError, OverflowError, RecursionError) as error:
        if process is not None:
            _terminate(process)
        if active_row is not None and active_row["status"] in ("planned", "running"):
            active_row.update(status="failed", error=str(error), finished_utc=_utc())
            if process is not None:
                active_row["returncode"] = process.returncode
            _journal(result, "run_failed", sequence=active_row["sequence"], error=str(error), returncode=active_row["returncode"])
        return _finish_failed(result, "failed", str(error))


def mark_report_failure(result: dict, error: str) -> dict:
    """Preserve comparison evidence while marking a wrapper report failure."""
    return _finish_failed(result, "failed", "Benchmark report write failed: " + str(error))
