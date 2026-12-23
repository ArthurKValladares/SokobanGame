"""Check the packed paint used by the background island shader, including far copies."""
import json
from pathlib import Path
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from pbr_gltf import ASSETS, Document


class IslandPaintTests(unittest.TestCase):
    def test_island_kits(self):
        models = json.loads((ASSETS / 'manifest.json').read_text(encoding='utf-8'))['models']
        kits = {}
        for model in models:
            if model['path'].startswith('custom/models/background_islands/'):
                path = ASSETS / model['path']
                kits.setdefault(path.parent, set()).add(path.name)
        woodland = ASSETS / 'custom/models/background_islands'
        biomes = ASSETS / 'custom/source/background_islands/biomes'
        expected = {woodland} | {woodland / path.stem for path in biomes.glob('*.json')}
        self.assertEqual(set(kits), expected)
        self.assertEqual(len(kits[woodland]), 16)
        for root, names in kits.items():
            self.assertEqual(names, kits[woodland])
            for name in sorted(names):
                path = root / name
                with self.subTest(path=path.relative_to(ASSETS)):
                    self.check_paint(path)

    def check_paint(self, path):
        doc = Document(path)
        self.assertFalse(doc.data.get('textures'))
        mesh, = doc.data['meshes']
        primitive, = mesh['primitives']
        attrs = primitive['attributes']
        packed = np.column_stack([doc.accessor(attrs[key]) for key in ('TEXCOORD_0', 'TEXCOORD_1')])
        self.assertTrue(((packed >= 0) & (packed <= 1)).all())
        self.assertGreater(np.ptp(packed[:, :3], axis=0).max(), 0)
        if 'COLOR_0' in attrs:
            # Blender may write normalized uint16 colours in addition to the float UVs.
            np.testing.assert_allclose(doc.accessor(attrs['COLOR_0'])[:, :3], packed[:, :3], atol=8e-6)
        # The fragment shader rounds the interpolated value to a material ID.
        # Mixed corners would introduce accidental stripes of other materials.
        kind = packed[:, 3] * 8
        np.testing.assert_array_equal(kind, np.rint(kind))
        triangles = doc.accessor(primitive['indices']).reshape(-1, 3)
        self.assertFalse(np.ptp(kind[triangles], axis=1).any())
        if path.stem.endswith('_rocks'):
            self.assertTrue((doc.accessor(attrs['_GROUND_DEBRIS']) > 0).all())


if __name__ == '__main__':
    unittest.main()
