"""Exercise the developer staging gate against small, real directory trees."""

from contextlib import redirect_stdout
from io import StringIO
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import stage_dev_content


class StageDevContentTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.assets = self.root / "source assets"
        self.campaign = self.root / "campaign"
        shaders = self.root / "generated shaders"
        self.output = self.root / "Debug" / "assets"
        for directory in (self.assets, self.campaign, shaders, self.output):
            directory.mkdir(parents=True)

        self.source = self.assets / "hero.png"
        self.staged = self.output / "hero.png"
        self.source.write_bytes(b"hero")
        self.staged.write_bytes(b"hero")
        (self.output / "content.index").write_bytes(
            b"format 1\ngame-version 1\nfile-count 1\ntotal-bytes 4\nfile 4 hero.png\n"
        )
        self.output.with_name("assets.stage-record").write_bytes((
            "sokoban-content-stage-record 1\n"
            f"file 4 0 hero.png <- {self.source.as_posix()}\n"
        ).encode("utf-8"))
        tool = self.root / "content tool.exe"
        tool.write_bytes(b"native tool")
        self.command = [
            str(tool), "--assets", str(self.assets), "--campaign", str(self.campaign),
            "--shaders", str(shaders), "--output", str(self.output), "--version", "1",
            "--incremental",
        ]
        self.success = subprocess.CompletedProcess(self.command, 0)
        native = patch.object(stage_dev_content.subprocess, "run", return_value=self.success)
        self.native = native.start()
        self.addCleanup(native.stop)

    def stage(self):
        with redirect_stdout(StringIO()):
            return stage_dev_content.stage(self.command)

    def establish_hit(self):
        self.assertEqual(self.stage(), 0)
        self.native.assert_called_once()
        self.native.reset_mock()
        self.assertEqual(self.stage(), 0)
        self.native.assert_not_called()

    def replace_bytes_preserving_metadata(self, path):
        before = path.stat()
        path.write_bytes(b"edit")
        os.utime(path, ns=(before.st_atime_ns, before.st_mtime_ns))
        self.assertEqual(path.stat().st_size, before.st_size)
        self.assertEqual(path.stat().st_mtime_ns, before.st_mtime_ns)

    def test_unchanged_package_skips_native(self):
        self.establish_hit()

    def test_added_and_removed_notice_requires_discovery(self):
        self.establish_hit()
        notice = self.assets / "LICENSE.txt"
        notice.write_bytes(b"licence")
        self.assertEqual(self.stage(), 0)
        self.native.assert_called_once()
        self.native.reset_mock()
        notice.unlink()
        self.assertEqual(self.stage(), 0)
        self.native.assert_called_once()

    def test_removed_input_requires_native_validation(self):
        self.establish_hit()
        self.source.unlink()
        self.assertEqual(self.stage(), 0)
        self.native.assert_called_once()

    def assert_change_forces_refresh(self, path):
        self.establish_hit()
        self.replace_bytes_preserving_metadata(path)
        self.assertEqual(self.stage(), 0)
        self.native.assert_called_once_with([*self.command, "--refresh"], check=False)

    def test_source_change_with_preserved_metadata_forces_refresh(self):
        self.assert_change_forces_refresh(self.source)

    def test_staged_change_with_preserved_metadata_forces_refresh(self):
        self.assert_change_forces_refresh(self.staged)

    def test_folded_dependency_key_checks_every_spelling(self):
        variant = self.source.with_name("Hero.png")
        if variant.exists():
            self.skipTest("requires a directory with case-sensitive names")
        variant.write_bytes(b"unused")
        # NTFS directories can opt into distinct names despite Windows path
        # normalization folding both spellings to the same dependency key.
        with patch.object(os.path, "normcase", side_effect=lambda value: str(value).lower()):
            self.assert_change_forces_refresh(self.source)

    def test_recovery_marker_always_reaches_native(self):
        self.establish_hit()
        marker = self.campaign.with_name("campaign.editor-transaction.json")
        marker.write_bytes(b"interrupted transaction")
        for _ in range(2):
            self.assertEqual(self.stage(), 0)
            self.native.assert_called_once()
            self.native.reset_mock()

    def test_failed_validation_is_retried_and_its_exit_code_is_returned(self):
        self.establish_hit()
        self.replace_bytes_preserving_metadata(self.source)
        self.native.return_value = subprocess.CompletedProcess(self.command, 19)
        self.assertEqual(self.stage(), 19)
        self.native.assert_called_once_with([*self.command, "--refresh"], check=False)
        self.native.reset_mock()
        self.native.return_value = self.success
        self.assertEqual(self.stage(), 0)
        self.native.assert_called_once_with([*self.command, "--refresh"], check=False)

    def test_change_during_validation_requires_another_native_check(self):
        self.establish_hit()
        (self.campaign / "puzzle1.scr").write_bytes(b"new puzzle")

        def racing_stage(*args, **kwargs):
            self.replace_bytes_preserving_metadata(self.source)
            return self.success

        self.native.side_effect = racing_stage
        self.assertEqual(self.stage(), 0)
        self.native.assert_called_once()
        self.native.reset_mock()
        self.native.side_effect = None
        self.assertEqual(self.stage(), 0)
        self.native.assert_called_once_with([*self.command, "--refresh"], check=False)


if __name__ == "__main__":
    unittest.main()
