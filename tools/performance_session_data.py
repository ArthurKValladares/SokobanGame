"""Read and validate version-1 Sokoban performance captures without modifying them.

Usable JSONL rows survive damaged/truncated neighbours, but every integrity
failure is an ``Issue(severity="error")``. Callers must not make a definitive
performance claim from such a capture. Missing measurements remain ``None``;
unavailable GPU queries and unexecuted phases are never measured zeroes.
"""
from __future__ import annotations

from bisect import bisect_right
from dataclasses import dataclass, field
import json
import math
from pathlib import Path
import re
from typing import Any, Iterator


SCHEMA = "sokoban.performance.session"
SCHEMA_VERSION = 1
UINT64_MAX = (1 << 64) - 1
REQUIRED_METADATA_FIELDS = (
    "build_configuration", "compiler", "sanitizers", "developer_tools",
    "validation_active", "platform", "cpu", "logical_cpu_cores", "gpu",
    "gpu_type", "gpu_driver_version_raw", "vulkan_api_version_raw", "simulation",
)
REQUIRED_CONTEXT_SETTINGS = (
    "current_present_mode", "frame_cap", "pacing_activity", "lighting_feature_mask",
    "cpu_instrumentation", "cpu_capture_paused",
)
REQUIRED_WORKLOAD_SETTINGS = (
    "swapchainWidth", "swapchainHeight", "renderWidth", "renderHeight",
    "renderScalePercent", "activeSamples",
)
_UNKNOWN = {"", "unknown", "unavailable", "none", "null"}
_CONTEXT_FIELD = re.compile(r"(?:^|\s)([A-Za-z_][A-Za-z_0-9]*)=")


@dataclass(frozen=True)
class Issue:
    code: str
    severity: str
    message: str


@dataclass
class SessionData:
    path: Path
    manifest: dict[str, Any]
    metadata: dict[str, str]
    frames: list[dict[str, Any]]
    gpu_frames: dict[int, dict[str, Any]]
    events: list[dict[str, Any]]
    memory: list[dict[str, Any]]
    issues: list[Issue]
    contexts_by_frame: dict[int, dict[str, str]] = field(default_factory=dict)
    _issue_keys: set[Issue] = field(default_factory=set, repr=False)


def finite_metric(value: Any) -> float | None:
    """A finite, nonnegative numeric measurement; bool is not a duration."""
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return None
    try:
        number = float(value)
    except (OverflowError, ValueError):
        return None
    return number if math.isfinite(number) and number >= 0 else None


def _uint(value: Any, *, positive: bool = False) -> bool:
    return (isinstance(value, int) and not isinstance(value, bool)
            and (1 if positive else 0) <= value <= UINT64_MAX)


def _issue(session: SessionData, code: str, message: str,
           severity: str = "error") -> None:
    item = Issue(code, severity, message)
    # Context/settings omissions usually affect thousands of adjacent frames.
    # Their summary identifies a representative frame rather than retaining an
    # unbounded list of duplicate diagnostic messages.
    if item not in session._issue_keys:
        session.issues.append(item)
        session._issue_keys.add(item)


def _strict_object(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result: dict[str, Any] = {}
    for key, value in pairs:
        key.encode("utf-8")
        if key in result:
            raise ValueError(f"duplicate JSON key {key[:128]!r}")
        result[key] = value
    return result


def _reject_constant(value: str) -> Any:
    raise ValueError(f"nonstandard JSON numeric constant {value}")


def _decode_json(text: str) -> Any:
    return json.loads(text, object_pairs_hook=_strict_object,
                      parse_constant=_reject_constant)


def _scrub_nonfinite(session: SessionData, value: Any, location: str) -> Any:
    # JSON 1e999 is syntactically legal but overflows Python float. Preserve its
    # row while making the unavailable measurement explicit and safe to export.
    if isinstance(value, float) and not math.isfinite(value):
        _issue(session, "invalid_metric", f"{location}: nonfinite number replaced by null")
        return None
    if isinstance(value, str):
        # Escaped unpaired UTF-16 surrogates are accepted by json.loads but
        # cannot be encoded in a Markdown/UTF-8 report. Reject their row as
        # malformed rather than letting a later output operation crash.
        value.encode("utf-8")
        return value
    if isinstance(value, dict):
        return {key: _scrub_nonfinite(session, item, f"{location}.{key}")
                for key, item in value.items()}
    if isinstance(value, list):
        return [_scrub_nonfinite(session, item, f"{location}[{index}]")
                for index, item in enumerate(value)]
    return value


def _read_jsonl(session: SessionData, name: str) -> Iterator[tuple[int, dict[str, Any]]]:
    path = session.path / name
    try:
        with path.open("rb") as source:
            for line_number, raw in enumerate(source, 1):
                location = f"{name}:{line_number}"
                if not raw.strip():
                    _issue(session, "malformed_row", f"{location}: empty JSONL row")
                    continue
                try:
                    text = raw.decode("utf-8")
                    row = _decode_json(text)
                    if not isinstance(row, dict):
                        raise ValueError("a JSONL row must be an object")
                    row = _scrub_nonfinite(session, row, location)
                except (UnicodeError, ValueError, RecursionError) as error:
                    _issue(session, "malformed_row", f"{location}: invalid or truncated JSON row: {error}")
                    continue
                yield line_number, row
    except OSError as error:
        raise ValueError(f"Cannot read {path}: {error}") from error


def _metric(session: SessionData, container: dict[str, Any], key: str,
            location: str) -> None:
    if key not in container or container[key] is None:
        return
    if finite_metric(container[key]) is None:
        _issue(session, "invalid_metric", f"{location}.{key}: invalid measurement replaced by null")
        container[key] = None


def _metric_map(session: SessionData, row: dict[str, Any], key: str,
                location: str, *, counts: bool = False) -> None:
    value = row.get(key)
    if value is None:
        row[key] = {}
        return
    if not isinstance(value, dict):
        _issue(session, "invalid_row", f"{location}.{key}: expected an object")
        row[key] = {}
        return
    for name, measurement in value.items():
        valid = measurement is None or (_uint(measurement) if counts
                                       else finite_metric(measurement) is not None)
        if not valid:
            _issue(session, "invalid_metric", f"{location}.{key}.{name}: invalid measurement replaced by null")
            value[name] = None


def _legacy_scene_ids(level: int, screen: int) -> tuple[int, int]:
    if level < 0:
        return -1, screen
    if screen < 0:
        return -1, -1
    diagonal = level + screen
    return diagonal * (diagonal + 1) // 2 + screen, -1


def _validate_frame(session: SessionData, row: dict[str, Any], location: str) -> bool:
    if not _uint(row.get("frame_id"), positive=True):
        _issue(session, "invalid_row", f"{location}: frame_id must be a positive integer")
        return False
    if "puzzle" not in row and "overworldScreen" not in row:
        legacy = (row.get("level"), row.get("screen"))
        if all(type(value) is int and value >= -1 for value in legacy):
            row["puzzle"], row["overworldScreen"] = _legacy_scene_ids(*legacy)
    for key in ("puzzle", "overworldScreen"):
        value = row.get(key)
        if not isinstance(value, int) or isinstance(value, bool) or value < -1:
            _issue(session, "invalid_row", f"{location}.{key}: invalid scene index")
            row[key] = None
    if not isinstance(row.get("context"), str) or row["context"].strip().lower() in _UNKNOWN:
        _issue(session, "invalid_row", f"{location}.context: missing or invalid scene context")
        row["context"] = None
    if row.get("context_truncated") is True:
        _issue(session, "truncated_event", f"{location}: application context was truncated")
    interval_id = row.get("interval_frame_id")
    if interval_id is not None and not _uint(interval_id):
        _issue(session, "invalid_row", f"{location}.interval_frame_id: invalid frame identity")
        row["interval_frame_id"] = None
    _metric(session, row, "elapsed_s", location)
    _metric_map(session, row, "timings_ms", location)
    _metric_map(session, row, "cpu_phases_ms", location)
    _metric_map(session, row, "workload", location, counts=True)
    _metric_map(session, row, "effects", location, counts=True)
    for key in ("gpu_timestamps_supported", "fifo_presentation"):
        if key in row and not isinstance(row[key], bool):
            _issue(session, "invalid_row", f"{location}.{key}: expected a boolean")
            row[key] = None
    return True


def _validate_gpu(session: SessionData, row: dict[str, Any], location: str,
                  phase_indices: set[int]) -> bool:
    if not _uint(row.get("frame_id"), positive=True):
        _issue(session, "invalid_row", f"{location}: GPU frame_id must be a positive integer")
        return False
    if not isinstance(row.get("available"), bool):
        _issue(session, "invalid_row", f"{location}.available: expected a boolean")
        row["available"] = False
    _metric(session, row, "frame_ms", location)
    if not row["available"]:
        if row.get("frame_ms") is not None:
            _issue(session, "invalid_metric", f"{location}: unavailable GPU frame has a duration")
        row["frame_ms"] = None
    elif finite_metric(row.get("frame_ms")) is None:
        _issue(session, "invalid_metric", f"{location}: available GPU frame is missing its duration")
    phases = row.get("phases")
    if not isinstance(phases, list):
        _issue(session, "gpu_phase_mismatch", f"{location}.phases: expected an array")
        row["phases"] = []
        return True
    retained: list[dict[str, Any]] = []
    seen: set[int] = set()
    for offset, phase in enumerate(phases):
        phase_location = f"{location}.phases[{offset}]"
        if not isinstance(phase, dict) or not _uint(phase.get("index")):
            _issue(session, "gpu_phase_mismatch", f"{phase_location}: invalid phase index")
            continue
        index = phase["index"]
        if index in seen or index not in phase_indices:
            _issue(session, "gpu_phase_mismatch", f"{phase_location}: duplicate or undeclared phase {index}")
            continue
        seen.add(index)
        for key in ("executed", "available"):
            if not isinstance(phase.get(key), bool):
                _issue(session, "gpu_phase_mismatch", f"{phase_location}.{key}: expected a boolean")
                phase[key] = False
        _metric(session, phase, "ms", phase_location)
        if phase["available"] and not phase["executed"]:
            _issue(session, "gpu_phase_mismatch", f"{phase_location}: an unexecuted phase is marked available")
            phase["available"] = False
        if not phase["available"]:
            if phase.get("ms") is not None:
                _issue(session, "invalid_metric", f"{phase_location}: unavailable phase has a duration")
            phase["ms"] = None
        elif finite_metric(phase.get("ms")) is None:
            _issue(session, "invalid_metric", f"{phase_location}: available phase is missing its duration")
        retained.append(phase)
    if seen != phase_indices:
        _issue(session, "gpu_phase_mismatch", f"{location}: GPU phase set differs from manifest")
    row["phases"] = sorted(retained, key=lambda item: item["index"])
    return True


def _validate_event(session: SessionData, row: dict[str, Any], location: str) -> bool:
    if not _uint(row.get("frame_id")):
        _issue(session, "invalid_row", f"{location}: event frame_id must be a nonnegative integer")
        return False
    _metric(session, row, "elapsed_s", location)
    if row.get("type") == "event":
        if not isinstance(row.get("kind"), str) or not isinstance(row.get("detail"), str):
            _issue(session, "invalid_row", f"{location}: event kind and detail must be text")
            return False
        if not isinstance(row.get("truncated", False), bool):
            _issue(session, "invalid_row", f"{location}.truncated: expected a boolean")
        if row.get("truncated") is True:
            _issue(session, "truncated_event", f"{location}: {row['kind']} event detail was truncated",
                   "error" if row["kind"] == "context" else "warning")
        return True
    if not isinstance(row.get("process_memory_available"), bool):
        _issue(session, "invalid_row", f"{location}.process_memory_available: expected a boolean")
        row["process_memory_available"] = False
    _metric_map(session, row, "bytes", location, counts=True)
    if not row["process_memory_available"]:
        for key in ("processResidentBytes", "processPeakResidentBytes", "processPrivateBytes"):
            if key in row["bytes"]:
                row["bytes"][key] = None
    for key in ("gpu_lifetime_allocations", "gpu_lifetime_frees"):
        if key in row and row[key] is not None and not _uint(row[key]):
            _issue(session, "invalid_metric", f"{location}.{key}: invalid allocation count")
            row[key] = None
    heaps = row.get("gpu_heaps", [])
    if not isinstance(heaps, list):
        _issue(session, "invalid_row", f"{location}.gpu_heaps: expected an array")
        row["gpu_heaps"] = []
    else:
        kept = []
        for heap in heaps:
            if not isinstance(heap, dict):
                _issue(session, "invalid_row", f"{location}.gpu_heaps: invalid heap entry")
                continue
            for key in ("index", "allocation_bytes", "block_bytes", "usage_bytes", "budget_bytes"):
                if key in heap and heap[key] is not None and not _uint(heap[key]):
                    _issue(session, "invalid_metric", f"{location}.gpu_heaps.{key}: invalid heap value")
                    heap[key] = None
            kept.append(heap)
        row["gpu_heaps"] = kept
    return True


def _manifest_metadata(session: SessionData) -> None:
    fields = session.manifest.get("metadata")
    if not isinstance(fields, list):
        _issue(session, "invalid_manifest", "manifest.json: metadata must be an array of key/value objects")
        fields = []
    for item in fields:
        if (not isinstance(item, dict) or not isinstance(item.get("key"), str)
                or not isinstance(item.get("value"), str)):
            _issue(session, "invalid_manifest", "manifest.json: invalid metadata field")
            continue
        key, value = item["key"], item["value"]
        if key in session.metadata:
            _issue(session, "invalid_manifest", f"manifest.json: duplicate metadata key {key!r}")
            continue
        session.metadata[key] = value
    missing = [key for key in REQUIRED_METADATA_FIELDS
               if session.metadata.get(key, "").strip().lower() in _UNKNOWN]
    if missing:
        _issue(session, "missing_metadata", "manifest.json: comparison provenance unavailable: "
               + ", ".join(missing), "warning")


def _manifest_phases(session: SessionData) -> set[int]:
    phases = session.manifest.get("gpu_phases")
    if not isinstance(phases, list) or not phases:
        _issue(session, "invalid_manifest", "manifest.json: GPU phase hierarchy is missing")
        session.manifest["gpu_phases"] = []
        return set()
    declared: dict[int, int] = {}
    names: set[str] = set()
    retained: list[dict[str, Any]] = []
    for phase in phases:
        if (not isinstance(phase, dict) or not _uint(phase.get("index"))
                or not isinstance(phase.get("name"), str) or not phase["name"]
                or not isinstance(phase.get("parent_index"), int)
                or isinstance(phase["parent_index"], bool) or phase["parent_index"] < -1):
            _issue(session, "invalid_manifest", "manifest.json: invalid GPU phase hierarchy entry")
            continue
        index, name = phase["index"], phase["name"]
        if index in declared or name in names:
            _issue(session, "invalid_manifest", "manifest.json: duplicate GPU phase index or name")
            continue
        declared[index] = phase["parent_index"]
        names.add(name)
        retained.append({"index": index, "name": name, "parent_index": phase["parent_index"]})
    for index, parent in declared.items():
        chain = {index}
        while parent != -1:
            if parent not in declared or parent in chain:
                _issue(session, "invalid_manifest", "manifest.json: GPU phase hierarchy has a cycle or missing parent")
                break
            chain.add(parent)
            parent = declared[parent]
    session.manifest["gpu_phases"] = sorted(retained, key=lambda item: item["index"])
    return set(declared)


def _validate_manifest_counts(session: SessionData, observed: dict[str, int]) -> None:
    manifest = session.manifest
    for key in ("start_unix_ms", "queue_capacity_records"):
        if not _uint(manifest.get(key)):
            _issue(session, "invalid_manifest", f"manifest.json: {key} must be a nonnegative integer")
    if not isinstance(manifest.get("error"), str):
        _issue(session, "invalid_manifest", "manifest.json: error must be text")
    if not isinstance(manifest.get("complete"), bool):
        _issue(session, "invalid_manifest", "manifest.json: complete must be a boolean")
    if manifest.get("complete") is not True:
        _issue(session, "incomplete_capture", "manifest.json: capture did not finish completely")
    if not isinstance(manifest.get("write_failed"), bool):
        _issue(session, "invalid_manifest", "manifest.json: write_failed must be a boolean")
    if manifest.get("write_failed") is True or manifest.get("error"):
        _issue(session, "write_failure", "manifest.json: recorder reported a write failure")
    records = manifest.get("records")
    if not isinstance(records, dict):
        _issue(session, "invalid_manifest", "manifest.json: record counts are missing")
        return
    for kind, expected in observed.items():
        counts = records.get(kind)
        if not isinstance(counts, dict) or any(not _uint(counts.get(key))
                                               for key in ("accepted", "written", "dropped", "failed")):
            _issue(session, "invalid_manifest", f"manifest.json: invalid {kind} record counts")
            continue
        if counts["written"] != expected:
            _issue(session, "count_mismatch", f"{kind}: manifest written={counts['written']}, usable rows={expected}")
        if counts["accepted"] != counts["written"] + counts["failed"]:
            _issue(session, "count_mismatch", f"{kind}: accepted count differs from written + failed")
        if counts["dropped"] or counts["failed"]:
            _issue(session, "record_loss", f"{kind}: {counts['dropped']} dropped, {counts['failed']} failed records")
    invalid = manifest.get("invalid_metric_values", 0)
    if not _uint(invalid):
        _issue(session, "invalid_manifest", "manifest.json: invalid invalid_metric_values count")
    elif invalid:
        _issue(session, "invalid_metric", f"manifest.json: recorder replaced {invalid} nonfinite metric values")
    if finite_metric(manifest.get("target_frame_ms")) in (None, 0.0):
        _issue(session, "invalid_manifest", "manifest.json: target_frame_ms must be positive and finite")


def _parse_context(session: SessionData, event: dict[str, Any]) -> dict[str, str]:
    detail = event["detail"]
    matches = list(_CONTEXT_FIELD.finditer(detail))
    if not matches or detail[:matches[0].start()].strip():
        _issue(session, "invalid_row", f"context event at frame {event['frame_id']}: invalid key=value detail")
        return {}
    result: dict[str, str] = {}
    for offset, match in enumerate(matches):
        end = matches[offset + 1].start() if offset + 1 < len(matches) else len(detail)
        key, value = match.group(1), detail[match.end():end].strip()
        if key in result or not value:
            _issue(session, "invalid_row", f"context event at frame {event['frame_id']}: duplicate or empty {key}")
            return {}
        result[key] = value
    if "puzzle" not in result and "overworldScreen" not in result:
        legacy = (result.get("level", ""), result.get("screen", ""))
        if all(re.fullmatch(r"-1|[0-9]+", part) for part in legacy):
            puzzle, overworld_screen = _legacy_scene_ids(*(int(part) for part in legacy))
            result["puzzle"] = str(puzzle)
            result["overworldScreen"] = str(overworld_screen)
    return result


def _context_integer(value: Any) -> int | None:
    if not isinstance(value, str) or not re.fullmatch(r"[0-9]+", value):
        return None
    result = int(value)
    return result if result <= UINT64_MAX else None


def _context_bool(value: Any) -> str | None:
    if not isinstance(value, str):
        return None
    lowered = value.lower()
    if lowered in ("1", "true", "enabled"):
        return "1"
    if lowered in ("0", "false", "disabled"):
        return "0"
    return None


def frame_context(session: SessionData, frame_id: int) -> dict[str, str]:
    """Observed settings epoch at a CPU frame, never inferred from GPU adjacency.

    Returned mappings are shared between adjacent frames; treat them as read-only.
    """
    return session.contexts_by_frame.get(frame_id, {})


def settings_signature(session: SessionData, frame: dict[str, Any]) -> tuple[tuple[str, str], ...] | None:
    """Canonical measured settings for grouping, or None when settings are unknown.

    Scene, workload cohort and global machine/build compatibility are deliberately
    left to the comparison policy. Rebuild counters and ``submitted`` are not
    rendering settings. No missing value is treated as an equal unknown value.
    """
    context = frame_context(session, frame.get("frame_id", -1))
    if (any(not isinstance(frame.get(key), int) or isinstance(frame[key], bool)
            or frame[key] < -1 for key in ("puzzle", "overworldScreen"))
            or not isinstance(frame.get("context"), str)
            or frame["context"].strip().lower() in _UNKNOWN
            or frame.get("context_truncated") is True):
        return None
    workload = frame.get("workload", {})
    if not isinstance(workload, dict):
        return None
    values: dict[str, str] = {}
    for key in REQUIRED_WORKLOAD_SETTINGS:
        value = workload.get(key)
        if not _uint(value, positive=True):
            return None
        values[key] = str(value)
    fifo = frame.get("fifo_presentation")
    if not isinstance(fifo, bool):
        return None
    values["fifo_presentation"] = "1" if fifo else "0"
    mode = context.get("current_present_mode", "").strip()
    if mode.lower() in _UNKNOWN:
        return None
    values["current_present_mode"] = mode
    for key in ("frame_cap", "pacing_activity", "lighting_feature_mask"):
        value = _context_integer(context.get(key))
        if value is None or (key == "pacing_activity" and value > 3):
            return None
        values[key] = str(value)
    for key in ("cpu_instrumentation", "cpu_capture_paused"):
        value = _context_bool(context.get(key))
        if value is None:
            return None
        values[key] = value
    return tuple(sorted(values.items()))


def _build_contexts(session: SessionData) -> None:
    epochs: list[tuple[int, dict[str, str]]] = []
    state: dict[str, str] = {}
    context_events = sorted((event for event in session.events if event["kind"] == "context"),
                            key=lambda event: event["frame_id"])
    for event in context_events:
        parsed = _parse_context(session, event)
        if event.get("truncated") or not parsed:
            # Unknown state invalidates the old epoch: carrying old settings
            # through an unreadable settings change would create false pairs.
            state = {}
        else:
            # Recorder context events are complete snapshots. A newly missing
            # field must stay missing, not inherit a stale value from a prior one.
            state = parsed
        if epochs and epochs[-1][0] == event["frame_id"]:
            if epochs[-1][1] != state:
                _issue(session, "context_mismatch", f"conflicting context events at frame {event['frame_id']}")
            epochs[-1] = (event["frame_id"], state)
        else:
            epochs.append((event["frame_id"], state))
    epoch_ids = [item[0] for item in epochs]
    warned_unknown = False
    warned_settings = False
    warned_submission = False
    for frame in session.frames:
        frame_id = frame["frame_id"]
        offset = bisect_right(epoch_ids, frame_id) - 1
        context = epochs[offset][1] if offset >= 0 else {}
        session.contexts_by_frame[frame_id] = context
        if not context and not warned_unknown:
            _issue(session, "unknown_context", f"frame {frame_id}: no usable context settings epoch", "warning")
            warned_unknown = True
        if settings_signature(session, frame) is None and not warned_settings:
            _issue(session, "missing_settings", f"frame {frame_id}: observed comparison settings are missing or invalid", "warning")
            warned_settings = True
        for key in ("context", "puzzle", "overworldScreen"):
            if key in context and frame.get(key) is not None and context[key] != str(frame[key]):
                _issue(session, "context_mismatch", f"frame {frame_id}: {key} differs between CPU row and context event")
        workload = frame["workload"]
        for key, observed in (("swapchain", ("swapchainWidth", "swapchainHeight")),
                              ("render", ("renderWidth", "renderHeight"))):
            if key in context and all(_uint(workload.get(name)) for name in observed):
                expected = "x".join(str(workload[name]) for name in observed)
                if context[key] != expected:
                    _issue(session, "context_mismatch", f"frame {frame_id}: {key} dimensions differ between CPU row and context event")
        for key, observed in (("render_scale_percent", "renderScalePercent"), ("msaa", "activeSamples")):
            if key in context and workload.get(observed) is not None and context[key] != str(workload[observed]):
                _issue(session, "context_mismatch", f"frame {frame_id}: {key} differs between CPU row and context event")
        mode = context.get("current_present_mode", "")
        if mode and isinstance(frame.get("fifo_presentation"), bool):
            if mode in ("FIFO", "FIFO relaxed", "Mailbox", "Immediate"):
                if frame["fifo_presentation"] != mode.startswith("FIFO"):
                    _issue(session, "context_mismatch", f"frame {frame_id}: presentation mode and FIFO flag disagree")
        submitted = _context_bool(context.get("submitted"))
        if submitted is None and not warned_submission:
            _issue(session, "unknown_context", f"frame {frame_id}: GPU submission state is unavailable", "warning")
            warned_submission = True
        elif submitted == "1" and frame_id not in session.gpu_frames:
            _issue(session, "missing_gpu_frame", f"submitted application frame {frame_id} has no GPU row")
        elif submitted == "0" and frame_id in session.gpu_frames:
            _issue(session, "context_mismatch", f"unsubmitted application frame {frame_id} has a GPU row")


def load_session(path: str | Path) -> SessionData:
    """Load one exact session directory, raising ValueError for unreadable roots.

    Row-level damage is retained as blocking integrity issues, so useful rows
    remain inspectable. Unsupported or unreadable manifests cannot establish an
    interpretation and raise ValueError instead. No file is ever changed.
    """
    directory = Path(path).expanduser().resolve()
    if not directory.is_dir():
        raise ValueError(f"Not a performance session directory: {directory}")
    manifest_path = directory / "manifest.json"
    if not manifest_path.is_file():
        try:
            children = sorted(child.name for child in directory.iterdir()
                              if child.is_dir() and (child / "manifest.json").is_file())
        except OSError as error:
            raise ValueError(f"Cannot inspect session directory {directory}: {error}") from error
        if children:
            raise ValueError(f"Choose one exact session directory inside {directory}; found: "
                             + ", ".join(children[:5]))
        raise ValueError(f"Missing manifest.json in performance session {directory}")
    try:
        manifest = _decode_json(manifest_path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, ValueError, RecursionError) as error:
        raise ValueError(f"Cannot read performance manifest {manifest_path}: {error}") from error
    if (not isinstance(manifest, dict) or manifest.get("schema") != SCHEMA
            or not isinstance(manifest.get("schema_version"), int)
            or isinstance(manifest["schema_version"], bool)
            or manifest["schema_version"] != SCHEMA_VERSION):
        raise ValueError(f"Unsupported performance session schema in {manifest_path}")
    session = SessionData(directory, manifest, {}, [], {}, [], [], [])
    try:
        session.manifest = _scrub_nonfinite(session, manifest, "manifest.json")
    except (RecursionError, UnicodeError) as error:
        raise ValueError(f"Performance manifest has invalid nested data: {manifest_path}") from error
    _manifest_metadata(session)
    phase_indices = _manifest_phases(session)
    previous_frame_id = 0
    frame_ids: set[int] = set()
    for line, row in _read_jsonl(session, "frames.jsonl"):
        location = f"frames.jsonl:{line}"
        if row.get("type") == "frame":
            if not _validate_frame(session, row, location):
                continue
            frame_id = row["frame_id"]
            if frame_id in frame_ids:
                _issue(session, "duplicate_frame_id", f"{location}: duplicate application frame {frame_id}")
                continue
            if frame_id < previous_frame_id:
                _issue(session, "invalid_row", f"{location}: application frame IDs are out of order")
            previous_frame_id = frame_id
            frame_ids.add(frame_id)
            session.frames.append(row)
        elif row.get("type") == "gpu_frame":
            if not _validate_gpu(session, row, location, phase_indices):
                continue
            frame_id = row["frame_id"]
            if frame_id in session.gpu_frames:
                _issue(session, "duplicate_gpu_frame_id", f"{location}: duplicate GPU frame {frame_id}")
                continue
            session.gpu_frames[frame_id] = row
        else:
            _issue(session, "invalid_row", f"{location}: unknown frames record type {row.get('type')!r}")
    session.frames.sort(key=lambda row: row["frame_id"])
    for frame_id in session.gpu_frames.keys() - frame_ids:
        _issue(session, "orphan_gpu_frame", f"GPU frame {frame_id} has no matching application row")
    for frame in session.frames:
        sample = session.gpu_frames.get(frame["frame_id"])
        if frame.get("gpu_timestamps_supported") is False and sample is not None:
            if sample["available"] or any(phase["available"] for phase in sample["phases"]):
                _issue(session, "invalid_row", f"frame {frame['frame_id']}: GPU timestamps are available despite unsupported capability")
    for line, row in _read_jsonl(session, "events.jsonl"):
        location = f"events.jsonl:{line}"
        if row.get("type") not in ("event", "memory"):
            _issue(session, "invalid_row", f"{location}: unknown events record type {row.get('type')!r}")
            continue
        if _validate_event(session, row, location):
            (session.events if row["type"] == "event" else session.memory).append(row)
    session.events.sort(key=lambda row: row["frame_id"])
    session.memory.sort(key=lambda row: row["frame_id"])
    _validate_manifest_counts(session, {
        "frames": len(session.frames), "gpu_frames": len(session.gpu_frames),
        "events": len(session.events), "memory_samples": len(session.memory),
    })
    if not session.frames:
        _issue(session, "empty_capture", "frames.jsonl: no usable application frames")
    _build_contexts(session)
    for event in session.events:
        if event["kind"] == "gpu_drain_failed":
            _issue(session, "record_loss", "events.jsonl: GPU drain failed")
        if event["kind"] == "capture_end":
            match = re.search(r"(?:^|\s)gpu_sample_queue_dropped=([0-9]+)(?:\s|$)", event["detail"])
            if match and int(match.group(1)):
                _issue(session, "record_loss", f"events.jsonl: renderer dropped {match.group(1)} GPU samples")
    return session
