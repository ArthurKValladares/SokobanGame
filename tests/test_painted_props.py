"""Contracts for the in-game selector gems and open wooden props."""
import json
from pathlib import Path
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from pbr_gltf import ASSETS, Document


def geometry(name):
    model = next(m for m in json.loads((ASSETS / 'manifest.json').read_text(
        encoding='utf-8'))['models'] if m['name'] == name)
    assert model['preserveSourceScale']
    doc = Document(ASSETS / model['path'])
    for prim in doc.data['meshes'][0]['primitives']:
        mat = doc.data['materials'][prim['material']]
        attrs = {k: doc.accessor(v) for k, v in prim['attributes'].items()}
        faces = doc.accessor(prim['indices']).reshape(-1, 3)
        yield mat, attrs, faces


class PaintedPropsTests(unittest.TestCase):
    def test_wardrobe_arch_shading_is_continuous(self):
        # The studio light used to jump at every segment of the bend. A UV
        # seam can split vertices, but the normal at each join must agree.
        joins = {}
        for _, attrs, _ in geometry('Wardrobe'):
            for p, n in zip(attrs['POSITION'], attrs['NORMAL']):
                # Above the brass cuffs, clear of the central marker mount.
                if p[1] > .65 and abs(p[2] + .5) > .15:
                    joins.setdefault(tuple(p), []).append(n)
        self.assertTrue(joins)
        for normals in joins.values():
            self.assertLess(np.ptp(normals, axis=0).max(), 1e-5)

    def test_live_marker_has_support_at_center_of_open_ridge(self):
        points = np.vstack([a['POSITION'] for _, a, _ in geometry('Wardrobe')])
        top = points[np.isclose(points[:, 1], 1.15)]
        self.assertGreater(len(top), 6)
        np.testing.assert_allclose((top.min(0)+top.max(0))/2, [.5,1.15,-.5], atol=.0001)
        self.assertLessEqual(points[:, 1].max(), 1.1501)
        # Central 40% clear up to .90. The arch curves down on both sides.
        self.assertFalse(np.any((np.abs(points[:, 2]+.5) < .20) &
                                (points[:, 1] > .055) & (points[:, 1] < .90)))

    def test_eight_rays_and_shared_pick_bounds(self):
        for status in ('Playable', 'Unavailable', 'Solved'):
            p = np.vstack([a['POSITION'] for _, a, _ in geometry('PuzzleSelectorA'+status)])
            np.testing.assert_allclose(p.min(0), [.15,.012,-.85], atol=.0001)
            np.testing.assert_allclose(p.max(0), [.85,.079,-.15], atol=.0001)
            outer = p[:, (0,2)] - [.5,-.5]
            tips = outer[np.isclose(np.linalg.norm(outer, axis=1), .35)]
            self.assertEqual(len(np.unique(tips.round(5), axis=0)), 8)

    def test_painted_surface_frames_and_mip_margins(self):
        for name in ('Wardrobe','Lectern','PuzzleSelectorAPlayable',
                     'PuzzleSelectorAUnavailable','PuzzleSelectorASolved'):
            for mat, attrs, faces in geometry(name):
                n = attrs['NORMAL']
                t = attrs['TANGENT']
                np.testing.assert_allclose((n*t[:, :3]).sum(1), 0, atol=.0001)
                self.assertTrue(np.all(abs(t[:, 3]) == 1))
                index = mat['normalTexture'].get('texCoord', 0)
                self.assertEqual(index, mat['occlusionTexture'].get('texCoord', 0))
                self.assertEqual(index, mat['pbrMetallicRoughness']['metallicRoughnessTexture'].get('texCoord', 0))
                for key in ('TEXCOORD_0', 'TEXCOORD_'+str(index)):
                    uv = attrs[key][faces] * 4
                    self.assertTrue(np.all(np.ptp(np.floor(uv), axis=1) == 0), name)
                    self.assertGreaterEqual(np.abs(uv-np.rint(uv)).min(), .09)
                    self.assertTrue(np.all(np.abs(np.linalg.det(uv[:,1:]-uv[:,:1])) > 1e-10))


if __name__ == '__main__':
    unittest.main()
