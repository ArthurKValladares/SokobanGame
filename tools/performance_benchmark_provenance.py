"""Read-only byte inventories for a fixed Sokoban benchmark build.

The game loads ``assets`` beside its executable, not from the working directory.
Full hashing warms the filesystem cache. This inventory is a mutation check,
not a cold-cache policy or a fingerprint of every OS/driver dependency.
"""
from __future__ import annotations

import hashlib
import os
from pathlib import Path
import stat


ENVIRONMENT_FIELDS = (
    "PATH", "LD_LIBRARY_PATH", "LD_PRELOAD", "DYLD_LIBRARY_PATH",
    "DYLD_FRAMEWORK_PATH", "DYLD_INSERT_LIBRARIES",
    "VULKAN_SDK", "VK_ICD_FILENAMES", "VK_DRIVER_FILES", "VK_LAYER_PATH",
    "VK_INSTANCE_LAYERS", "VK_LOADER_DRIVERS_SELECT", "VK_LOADER_DRIVERS_DISABLE",
    "SDL_VIDEODRIVER", "SDL_VIDEO_DRIVER", "SDL_AUDIODRIVER", "SDL_RENDER_DRIVER",
)


def _identity(value: os.stat_result) -> tuple:
    return value.st_dev, value.st_ino, value.st_size, value.st_mtime_ns


def _ordinary(path: Path) -> os.stat_result:
    value = path.lstat()
    if stat.S_ISLNK(value.st_mode) or (getattr(value, "st_file_attributes", 0)
                                     & getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0)):
        raise ValueError(f"Linked/reparse runtime paths are unsupported: {path}")
    if not stat.S_ISREG(value.st_mode) and not stat.S_ISDIR(value.st_mode):
        raise ValueError(f"Runtime path is not an ordinary file/directory: {path}")
    return value


def fingerprint_file(path: Path | str) -> dict:
    """Hash exact file bytes, rejecting changes/replacement during the read."""
    try:
        resolved = Path(path).resolve(strict=True)
        initial = resolved.stat()
        if not stat.S_ISREG(initial.st_mode):
            raise ValueError(f"Not a regular input file: {resolved}")
        digest = hashlib.sha256()
        size = 0
        with resolved.open("rb") as source:
            if _identity(os.fstat(source.fileno())) != _identity(initial):
                raise ValueError(f"Input changed before hashing: {resolved}")
            while data := source.read(1024 * 1024):
                digest.update(data)
                size += len(data)
            final = os.fstat(source.fileno())
        if _identity(initial) != _identity(final) or _identity(final) != _identity(resolved.stat()) or size != initial.st_size:
            raise ValueError(f"Input changed while hashing: {resolved}")
        return {"path": str(resolved), "sha256": digest.hexdigest(), "size": size}
    except OSError as error:
        raise ValueError(f"Cannot fingerprint {path}: {error}") from error


def _tree(root: Path) -> dict[str, tuple]:
    if not stat.S_ISDIR(_ordinary(root).st_mode):
        raise ValueError(f"Runtime assets are not a directory: {root}")
    files = {}
    pending = [root]
    while pending:
        for path in sorted(pending.pop().iterdir()):
            value = _ordinary(path)
            if stat.S_ISDIR(value.st_mode):
                pending.append(path)
            else:
                files[path.relative_to(root).as_posix()] = _identity(value)
    return files


def _asset_inventory(root: Path) -> dict:
    try:
        initial = _tree(root)
        for required in ("content.index", "manifest.json"):
            if required not in initial:
                raise ValueError(f"Runtime assets are missing required {required}: {root}")
        files = []
        digest = hashlib.sha256()
        for relative in sorted(initial):
            value = fingerprint_file(root / relative)
            row = {"path": relative, "sha256": value["sha256"], "size": value["size"]}
            files.append(row)
            digest.update(relative.encode("utf-8") + b"\0" + str(row["size"]).encode("ascii")
                          + b"\0" + row["sha256"].encode("ascii") + b"\n")
        if initial != _tree(root):
            raise ValueError(f"Runtime assets changed while taking their inventory: {root}")
        return {"root": str(root), "sha256": digest.hexdigest(), "file_count": len(files),
                "total_bytes": sum(row["size"] for row in files), "files": files}
    except OSError as error:
        raise ValueError(f"Cannot inventory runtime assets {root}: {error}") from error


def inventory_runtime(executable: Path | str, cwd: Path | str | None = None) -> dict:
    """Snapshot a build without launching it or writing to its files.

    Missing assets fail rather than falling back to cwd or another build. Local
    shared libraries are also bound; system/driver libraries remain untracked.
    """
    try:
        directory = Path.cwd().resolve() if cwd is None else Path(cwd).resolve(strict=True)
        if not directory.is_dir():
            raise ValueError(f"Benchmark working directory is not a directory: {directory}")
        executable_info = fingerprint_file(executable)
        binary = Path(executable_info["path"])
        assets = _asset_inventory(binary.parent / "assets")
        libraries = []
        for path in sorted(binary.parent.iterdir()):
            name = path.name.lower()
            if path != binary and (name.endswith((".dll", ".dylib", ".so")) or ".so." in name):
                if not stat.S_ISREG(_ordinary(path).st_mode):
                    raise ValueError(f"Runtime library is not an ordinary file: {path}")
                libraries.append(fingerprint_file(path))
        return {"schema": "sokoban.performance.runtime_inventory", "schema_version": 1,
                "executable": executable_info, "cwd": str(directory), "assets": assets,
                "runtime_libraries": libraries,
                "environment": {key: os.environ.get(key) for key in ENVIRONMENT_FIELDS},
                "verification": "full_sha256_at_each_boundary",
                "cache_note": "Hashing reads every runtime asset and warms filesystem caches; no cold-cache claim."}
    except OSError as error:
        raise ValueError(f"Cannot inspect benchmark runtime: {error}") from error


def verify_inventory(inventory: dict) -> list[str]:
    """Return explicit mutations; full hashes detect even same-size changes."""
    try:
        current = inventory_runtime(inventory["executable"]["path"], inventory["cwd"])
    except (KeyError, TypeError, ValueError) as error:
        return [f"Runtime inventory could not be verified: {error}"]
    changes = []
    if current["executable"] != inventory.get("executable"):
        changes.append("Benchmark executable bytes or identity changed")
    if current["assets"] != inventory.get("assets"):
        previous = {row["path"]: row for row in inventory.get("assets", {}).get("files", [])}
        observed = {row["path"]: row for row in current["assets"]["files"]}
        affected = sorted(key for key in previous.keys() | observed.keys() if previous.get(key) != observed.get(key))
        changes.append("Runtime assets inventory changed" + (": " + ", ".join(affected[:8]) if affected else ""))
    if current["runtime_libraries"] != inventory.get("runtime_libraries", []):
        changes.append("Adjacent runtime shared-library bytes or identity changed")
    for key in ENVIRONMENT_FIELDS:
        if current["environment"].get(key) != inventory.get("environment", {}).get(key):
            changes.append(f"Runtime environment changed: {key}")
    return changes
