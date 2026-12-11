"""Skip repeated developer content checks for a previously validated filesystem state."""

import argparse
import hashlib
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
from typing import NamedTuple


class StageState(NamedTuple):
    record: str
    metadata: str
    contents: str


def add(digest, value):
    digest.update(len(value).to_bytes(8, "little"))
    digest.update(value)


def file_hash(path):
    with open(path, "rb") as stream:
        return hashlib.file_digest(stream, "sha256").digest()


def inspect_tree(root, inputs, digest, contents, *, all_files=False, source=True):
    """Include membership for discovery, but read bytes only for actual dependencies."""
    def visit(directory):
        with os.scandir(directory) as iterator:
            entries = sorted(iterator, key=lambda entry: entry.name)
        for entry in entries:
            # Let the native resolver handle links and containment. A target
            # outside a scanned tree can change without changing the link.
            if entry.is_symlink() or (os.name == "nt" and
                    entry.stat(follow_symlinks=False).st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT):
                raise ValueError("linked tree")
            if entry.is_dir(follow_symlinks=False):
                add(digest, b"d" + os.fsencode(entry.path))
                visit(entry.path)
            elif entry.is_file(follow_symlinks=False):
                add(digest, b"f" + os.fsencode(entry.path))
                path_key = os.path.normcase(entry.path)
                if all_files or path_key in inputs:
                    # Keep matching after the first spelling: a Windows
                    # directory can contain distinct case-sensitive names.
                    inputs[path_key] = True
                    if source:
                        add(digest, str(entry.stat().st_mtime_ns).encode())
                    add(contents, os.fsencode(entry.path))
                    add(contents, file_hash(entry.path))
            else:
                raise ValueError("non-regular file")

    if root.resolve(strict=True) != root:
        raise ValueError("linked root")
    visit(root)


def snapshot(args, command):
    output = args.output.absolute()
    campaign = args.campaign.absolute()
    try:
        if campaign.with_name(campaign.name + ".editor-transaction.json").exists():
            return None  # The native tool recovers interrupted editor publications.
        record = output.with_name(output.name + ".stage-record").read_bytes()
        if not record.startswith(b"sokoban-content-stage-record 1\n"):
            return None
        inputs = {}
        for line in record.decode("utf-8").splitlines():
            if line.startswith("file "):
                _, source = line.split(" <- ")
                inputs[os.path.normcase(os.path.normpath(source))] = False
        if not inputs:
            return None

        digest = hashlib.sha256()
        contents = hashlib.sha256()
        for arg in command:
            add(digest, os.fsencode(arg))
        add(digest, file_hash(__file__))
        add(digest, file_hash(command[0]))
        add(digest, str(os.stat(command[0]).st_mtime_ns).encode())
        # Directory membership catches new optional files and licence notices.
        # Campaign metadata can be read for validation even if it is not staged.
        # Hashing the actual bytes also catches size/mtime-preserving edits.
        inspect_tree(args.assets.absolute(), inputs, digest, contents)
        inspect_tree(campaign, inputs, digest, contents, all_files=True)
        inspect_tree(args.shaders.absolute(), inputs, digest, contents)
        if not all(inputs.values()):
            return None  # A recorded source disappeared or could not be resolved.
        inspect_tree(output, inputs, digest, contents, all_files=True, source=False)
        return StageState(hashlib.sha256(record).hexdigest(), digest.hexdigest(), contents.hexdigest())
    except (OSError, ValueError, RecursionError):
        return None


def stage(command):
    parser = argparse.ArgumentParser(add_help=False)
    for key in ("assets", "campaign", "shaders", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    args, _ = parser.parse_known_args(command[1:])
    cache = args.output.with_name(args.output.name + ".verified")
    before = snapshot(args, command)
    try:
        saved = StageState(*cache.read_text(encoding="ascii").splitlines())
    except (OSError, UnicodeError, TypeError):
        saved = None
    if before is not None and before == saved:
        print(f"Content up to date: {args.output}")
        return 0

    # When bytes changed, a size/mtime-only input or package index can still
    # match. Ask for a clean publication, retaining the compressed texture cache.
    force = before is not None and (saved is None or before.contents != saved.contents)
    result = subprocess.run([*command, "--refresh"] if force else command, check=False)
    if result.returncode:
        return result.returncode
    # The tool can reissue its stage record after a relink. All actual inputs
    # and packaged bytes must stay stable across the successful validation.
    # A fresh/repaired package earns its cache on the next check.
    try:
        after = snapshot(args, command) if before is not None else None
        if after is not None and (after == saved or (
                after.metadata == before.metadata and after.contents == before.contents)):
            temp = tempfile.NamedTemporaryFile(dir=cache.parent, delete=False)
            try:
                with temp:
                    temp.write("\n".join(after).encode("ascii"))
                os.replace(temp.name, cache)
            finally:
                Path(temp.name).unlink(missing_ok=True)
        else:
            cache.unlink(missing_ok=True)
    except OSError:
        pass  # A disposable cache must never make a verified build fail.
    return 0


if __name__ == "__main__":
    sys.exit(stage(sys.argv[1:]))
