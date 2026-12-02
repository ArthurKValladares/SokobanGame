"""Benchmark inventories bind actual runtime bytes without launching a GPU app."""
from __future__ import annotations

import hashlib
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import performance_benchmark_provenance as provenance


class RuntimeProvenanceTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="sokoban-provenance-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.binary = self.root / "build" / "game.exe"
        self.binary.parent.mkdir()
        self.binary.write_bytes(b"executable-one")
        self.assets = self.binary.parent / "assets"
        (self.assets / "shaders").mkdir(parents=True)
        (self.assets / "textures").mkdir()
        (self.assets / "manifest.json").write_bytes(b'{"fixture":true}')
        (self.assets / "content.index").write_bytes(b"fixture index bytes\n")
        (self.assets / "shaders" / "scene.spv").write_bytes(b"aaaa")
        (self.assets / "textures" / "color.bin").write_bytes(b"texture")
        self.cwd = self.root / "unrelated-cwd"
        self.cwd.mkdir()

    def test_exact_sorted_runtime_inventory_uses_executable_assets_not_cwd(self):
        (self.cwd / "assets").mkdir()
        (self.cwd / "assets" / "manifest.json").write_bytes(b"wrong assets")
        result = provenance.inventory_runtime(self.binary, self.cwd)
        self.assertEqual(result["executable"], {
            "path": str(self.binary.resolve()), "size": len(b"executable-one"),
            "sha256": hashlib.sha256(b"executable-one").hexdigest(),
        })
        self.assertEqual(result["cwd"], str(self.cwd.resolve()))
        self.assertEqual(result["assets"]["root"], str(self.assets.resolve()))
        paths = [row["path"] for row in result["assets"]["files"]]
        self.assertEqual(paths, ["content.index", "manifest.json", "shaders/scene.spv", "textures/color.bin"])
        self.assertEqual(result["assets"]["file_count"], 4)
        self.assertEqual(result["assets"]["total_bytes"], sum(path.stat().st_size for path in self.assets.rglob("*") if path.is_file()))
        self.assertEqual(provenance.verify_inventory(result), [])

    def test_missing_runtime_assets_never_fall_back_to_working_directory(self):
        elsewhere = self.root / "no-package" / "game.exe"
        elsewhere.parent.mkdir()
        elsewhere.write_bytes(b"other executable")
        with self.assertRaisesRegex(ValueError, "assets"):
            provenance.inventory_runtime(elsewhere, self.binary.parent)

    def test_both_runtime_index_and_manifest_are_required(self):
        for name in ("content.index", "manifest.json"):
            with self.subTest(name=name):
                path = self.assets / name
                original = path.read_bytes()
                path.unlink()
                with self.assertRaisesRegex(ValueError, name.replace(".", r"\.")):
                    provenance.inventory_runtime(self.binary, self.cwd)
                path.write_bytes(original)

    def test_same_size_asset_edit_is_detected_even_with_restored_mtime(self):
        inventory = provenance.inventory_runtime(self.binary, self.cwd)
        path = self.assets / "shaders" / "scene.spv"
        previous = path.stat()
        path.write_bytes(b"bbbb")
        os.utime(path, ns=(previous.st_atime_ns, previous.st_mtime_ns))
        changes = provenance.verify_inventory(inventory)
        self.assertTrue(any("assets" in change and "shaders/scene.spv" in change for change in changes))

    def test_executable_and_adjacent_library_bytes_are_bound(self):
        library = self.binary.parent / "SDL3.dll"
        library.write_bytes(b"library-one")
        inventory = provenance.inventory_runtime(self.binary, self.cwd)
        self.assertEqual(len(inventory["runtime_libraries"]), 1)
        self.binary.write_bytes(b"executable-two")
        library.write_bytes(b"library-two")
        changes = provenance.verify_inventory(inventory)
        self.assertTrue(any("executable" in change for change in changes))
        self.assertTrue(any("shared-library" in change for change in changes))

    def test_library_suffixes_exclude_unrelated_source_and_solution_files(self):
        expected = ("library.dll", "library.dylib", "library.so", "library.so.1")
        for name in (*expected, "unrelated.source", "unrelated.solution"):
            (self.binary.parent / name).write_bytes(b"fixture")
        inventory = provenance.inventory_runtime(self.binary, self.cwd)
        self.assertEqual([Path(row["path"]).name for row in inventory["runtime_libraries"]], list(expected))

    def test_assets_added_or_removed_after_snapshot_are_detected(self):
        inventory = provenance.inventory_runtime(self.binary, self.cwd)
        extra = self.assets / "new.bin"
        extra.write_bytes(b"new")
        self.assertTrue(any("new.bin" in change for change in provenance.verify_inventory(inventory)))
        extra.unlink()
        (self.assets / "textures" / "color.bin").unlink()
        self.assertTrue(any("textures/color.bin" in change for change in provenance.verify_inventory(inventory)))

    def test_mutation_during_inventory_cannot_publish_mixed_asset_versions(self):
        original = provenance.fingerprint_file
        changed = False

        def replace_shader(path):
            nonlocal changed
            result = original(path)
            if Path(path).name == "manifest.json" and not changed:
                changed = True
                (self.assets / "shaders" / "scene.spv").write_bytes(b"new shader version")
            return result

        with mock.patch.object(provenance, "fingerprint_file", side_effect=replace_shader):
            with self.assertRaisesRegex(ValueError, "changed"):
                provenance.inventory_runtime(self.binary, self.cwd)

    def test_linked_asset_file_or_directory_is_rejected(self):
        outside = self.root / "external"
        outside.mkdir()
        (outside / "outside.bin").write_bytes(b"external asset")
        for name, target, directory in (("linked.bin", outside / "outside.bin", False),
                                         ("linked-directory", outside, True)):
            link = self.assets / name
            with self.subTest(name=name):
                try:
                    link.symlink_to(target, target_is_directory=directory)
                except (OSError, NotImplementedError):
                    self.skipTest("This machine does not permit creating test symlinks")
                try:
                    with self.assertRaisesRegex(ValueError, "Linked|reparse"):
                        provenance.inventory_runtime(self.binary, self.cwd)
                finally:
                    link.unlink()

    def test_relevant_environment_changes_are_explicit(self):
        with mock.patch.dict(os.environ, {"VK_INSTANCE_LAYERS": "fixture-layer"}):
            inventory = provenance.inventory_runtime(self.binary, self.cwd)
            self.assertEqual(inventory["environment"]["VK_INSTANCE_LAYERS"], "fixture-layer")
            with mock.patch.dict(os.environ, {"VK_INSTANCE_LAYERS": "other-layer"}):
                self.assertIn("Runtime environment changed: VK_INSTANCE_LAYERS", provenance.verify_inventory(inventory))


if __name__ == "__main__":
    unittest.main()
