"""Check the SVG subset and the input prompt catalog used by the UI build."""

from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import compile_ui_icons as compiler


class CompileUiIconsTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.assets = Path(temporary.name)
        self.icon = self.assets / "ui/icons/menu-arrow.svg"
        self.icon.parent.mkdir(parents=True)

    def test_contours_relative_curves_and_baseline(self):
        self.icon.write_text(
            '<svg viewBox="10 20 40 20"><g fill="currentColor">'
            '<path d="m10 20 40 0v20h-40z m5 5 q0 5 10 5 5 0 5-5 c0-1 0-2-1-2"/>'
            '</g></svg>')
        advance, layers = compiler.read_icon(self.icon)
        self.assertEqual(advance, 2.0)
        self.assertEqual(len(layers), 1)
        path, color = layers[0]
        self.assertEqual(color, (1, 1, 1))
        self.assertEqual([op for op, points in path], [
            "Move", "Line", "Line", "Line", "Close",
            "Move", "Quadratic", "Quadratic", "Cubic", "Close"])
        self.assertEqual(path[0][1], ((0, 0.85),))
        self.assertEqual(path[1][1], ((2, 0.85),))
        self.assertEqual(path[3][1][0][0], 0)
        self.assertEqual(path[5][1], ((0.25, 0.6),))
        self.assertEqual(path[6][1], ((0.25, 0.35), (0.75, 0.35)))
        self.assertEqual(path[8][1][-1], (0.95, 0.7))

    def test_fill_order_and_implicit_closure(self):
        self.icon.write_text(
            '<svg width="32px" height="32"><path fill="white" d="M0 0 H32 V32 M5 5L7 8 6 8"/>'
            '<path fill="#8000ff" d="M1 1 C1 2 3 4 5 6 Z"/></svg>')
        _, layers = compiler.read_icon(self.icon)
        self.assertEqual([op for op, _ in layers[0][0]].count("Close"), 2)
        self.assertEqual(layers[0][1], (1, 1, 1))
        self.assertEqual(layers[1][0][1][0], "Cubic")
        self.assertAlmostEqual(layers[1][1][0], 0.2158605)
        self.assertEqual(layers[1][1][1:], (0, 1))

    def test_unsupported_art_reports_source_and_feature(self):
        for art, why in [
            ('<rect width="8"/>', "rect"),
            ('<path stroke="red"/>', "stroke"),
            ('<path style="fill:red"/>', "style"),
            ('<g transform="scale(2)"/>', "transform"),
            ('<path fill-rule="evenodd"/>', "fill-rule"),
            ('<path d="M0 0 A1 2 3 4 5 6 7"/>', "command"),
            ('<path d="M0 0 Q1 2"/>', "incomplete"),
        ]:
            with self.subTest(art=art):
                self.icon.write_text(f'<svg width="8" height="8">{art}</svg>')
                with self.assertRaisesRegex(ValueError, f"menu-arrow.svg.*{why}"):
                    compiler.read_icon(self.icon)

    def test_rosters_extra_icons_and_deterministic_output(self):
        art = '<svg width="8" height="8"><path d="M0 0L8 0 8 8" fill="#fff"/></svg>'
        self.icon.write_text(art)
        for i, theme in enumerate(compiler.THEMES):
            folder = self.assets / "kenney_input-prompts_1.5" / theme
            sheet = folder / (theme.lower().replace(" ", "-") + "_sheet_default.xml")
            vector = folder / "Vector" / f"prompt_{i}.svg"
            vector.parent.mkdir(parents=True)
            vector.write_text(art)
            sheet.write_text(f'<TextureAtlas><SubTexture name="{vector.stem}"/></TextureAtlas>')
        data = compiler.generate(self.assets)
        self.assertEqual(compiler.generate(self.assets), data)
        self.assertIn('{ "menu-arrow", {layers + 0, 1}, 1.0f }', data)
        self.assertIn('{ "prompt_0", {layers + 1, 1}, 1.0f }', data)
        self.assertIn('IconPathCommand::Kind::Move, {{0.0f, 0.85f}}', data)
        duplicate = self.icon.with_name(vector.name)
        duplicate.write_text(art)
        with self.assertRaisesRegex(ValueError, "duplicate icon ID"):
            compiler.generate(self.assets)
        vector.unlink()
        with self.assertRaisesRegex(ValueError, f"missing Vector/{vector.name}"):
            compiler.generate(self.assets)

    def test_real_prompt_pack_preserves_direction_layers(self):
        paths = {p.stem: p for p in compiler.sources(ROOT / "assets")}
        for theme in ("xbox", "switch", "playstation", "gamecube", "steamdeck"):
            for direction in ("up", "down", "left", "right"):
                _, layers = compiler.read_icon(paths[f"{theme}_dpad_{direction}"])
                self.assertEqual(len({color for _, color in layers}), 2)
        self.assertIn("keyboard_w", paths)
        self.assertIn("generic_button", paths)


if __name__ == "__main__":
    unittest.main()
