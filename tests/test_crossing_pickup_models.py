"""Check the repeating section, edge footprint and symbols in the shipped props."""
from pathlib import Path
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from pbr_gltf import ASSETS, Document


def parts(name):
    doc = Document(ASSETS / "custom/pbr/models" / f"{name}.glb")
    result = {}
    for primitive in doc.data["meshes"][0]["primitives"]:
        material = doc.data["materials"][primitive["material"]]
        attrs = primitive["attributes"]
        # Convert glTF to the board's east, south, up coordinates.
        def board(key):
            return doc.accessor(attrs[key])[:, [0, 2, 1]] * [1, -1, 1]

        result[material["name"]] = (board("POSITION"), board("NORMAL"),
                                    doc.accessor(attrs["TEXCOORD_0"]), material)
    return result


class CrossingAndPickupTests(unittest.TestCase):
    def test_ladder_grain_and_spacing_repeat_at_the_join(self):
        ladder = parts("Ladder")
        p, n, uv, _ = ladder["fittings"]

        def section(z):
            # Exclude the sawn end faces concealed by the next section.
            side = (p[:, 2] == z) & (abs(n[:, 2]) < .001)
            return set(map(tuple, np.column_stack((p[side, :2], n[side], uv[side]))))

        self.assertTrue(section(0))
        self.assertEqual(section(0), section(1))
        h = ladder["Birch"][0][:, 2]
        centers = []
        for i in range(3):
            rung = h[(h > i/3) & (h < (i+1)/3)]
            centers.append((rung.min()+rung.max())/2)
        np.testing.assert_allclose(centers, (1/6, 1/2, 5/6))

    def test_five_iron_tips_and_one_unit_edge_volume(self):
        fence = parts("EdgeFence")
        p = np.concatenate([part[0] for part in fence.values()])
        np.testing.assert_allclose(p.min(axis=0), (0, 0, 0))
        np.testing.assert_allclose(p.max(axis=0), (1, 1, 1))
        tips = p[(p[:, 2] > .98) & (p[:, 0] > .1) & (p[:, 0] < .9), 0]
        clusters = np.split(np.sort(tips), np.flatnonzero(np.diff(np.sort(tips)) > .05)+1)
        self.assertEqual(len(clusters), 5)

    def test_force_push_has_a_single_point_and_straight_shaft(self):
        pack = parts("PowerupForcePush")
        self.assertLess(pack["Gem"][0][:, 0].max(), .25)
        arrow = pack["Arrow"][0]
        self.assertGreater(np.ptp(arrow[:, 0]), .70)

        # Undo the pack's yaw to check the outline in the plane of the lid.
        angle = np.deg2rad(18)
        c, s = np.cos(angle), np.sin(angle)
        x, y = ((arrow[:, :2] - .5) @ [[c, s], [-s, c]]).T
        tail = np.isclose(x, x.min())
        tip = np.isclose(x, x.max())
        shoulders = ~(tail | tip)
        np.testing.assert_allclose(y[tip], [0], atol=1e-6)
        self.assertLess(np.ptp(x[shoulders]), 1e-6)
        self.assertGreater(np.ptp(y[shoulders]), 2.5 * np.ptp(y[tail]))
        np.testing.assert_allclose(np.sort(y[shoulders])[1:-1], np.sort(y[tail]), atol=1e-6)

    def test_pickup_symbols_remain_legible_from_above(self):
        arrow = parts("PowerupRotator")["Arrow"][0]
        # The outside corner of a clockwise head is north of centre.
        self.assertLess(arrow[arrow[:, 0].argmax(), 1], .5)

        prism = parts("PowerupPrism")
        self.assertLess(prism["RayWhite"][0][:, 0].max(), .5)
        previous = 0
        for color in ("Red", "Green", "Yellow", "Orange"):
            p, _, _, material = prism["Ray"+color]
            self.assertTrue(any(material["emissiveFactor"]))
            self.assertGreater(p[:, 0].min(), .5)
            self.assertGreater(p[:, 1].mean(), previous)
            previous = p[:, 1].mean()


if __name__ == "__main__":
    unittest.main()
