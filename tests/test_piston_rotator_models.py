"""Compare the complete Maker models to the moving parts used in play."""
from collections import Counter
from pathlib import Path
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from pbr_gltf import ASSETS, Document

GRID = 10000  # position comparison units per tile


def triangles(name, *, retract_axis=None):
    """Return engine-space triangles grouped by whether PlateEnergy tints them."""
    doc = Document(ASSETS / "custom/pbr/models" / f"{name}.glb")
    faces = Counter()
    for primitive in doc.data["meshes"][0]["primitives"]:
        material = doc.data["materials"][primitive["material"]]
        tinted = any(material.get("emissiveFactor", ()))
        positions = doc.accessor(primitive["attributes"]["POSITION"])
        points = positions[:, [0, 2, 1]] * [1, -1, 1]
        if retract_axis is not None:
            # PistonVisuals.hpp anchors the unit rod in the housing.
            points[:, retract_axis] *= .30
            points[:, retract_axis] += .50 if retract_axis == 2 else .56
        indices = doc.accessor(primitive["indices"]).reshape(-1, 3)
        # Ignore primitive order and small float differences from applying
        # the transform to an already exported rod.
        vertices = np.rint(points * GRID).astype(int)
        faces.update((tinted, tuple(sorted(map(tuple, tri)))) for tri in vertices[indices])
    return faces


class PistonRotatorModelTests(unittest.TestCase):
    def test_retracted_pistons_match_all_three_parts(self):
        for name, axis in (("Piston", 1), ("PistonUp", 2)):
            with self.subTest(name=name):
                base = triangles(name + "Base")
                head = triangles(name + "Head")
                rod = triangles(name + "Rod", retract_axis=axis)
                self.assertEqual({lit for lit, _ in rod}, {False})
                self.assertEqual({lit for lit, _ in head}, {False, True})
                self.assertEqual(any(lit for lit, _ in base), name == "Piston")
                self.assertEqual(triangles(name), base + rod + head)

    def test_only_the_stationary_hub_carries_the_direction_signal(self):
        gear = triangles("RotatorGear")
        self.assertEqual({lit for lit, _ in gear}, {False})
        for direction in ("Clockwise", "CounterClockwise"):
            with self.subTest(direction=direction):
                hub = triangles("RotatorIcon" + direction)
                self.assertEqual({lit for lit, _ in hub}, {False, True})
                self.assertEqual(triangles("Rotator" + direction), gear + hub)
                # Both arrows end at the right. Clockwise approaches from
                # the north, so the outer arrowhead corner is above centre.
                corner = max(p for lit, face in hub if lit for p in face)
                self.assertEqual(corner[1] < GRID / 2, direction == "Clockwise")

    def test_gear_settles_without_a_jump_after_each_quarter_turn(self):
        gear = triangles("RotatorGear")
        rotated = Counter()
        for (lit, face), count in gear.items():
            turned = tuple(sorted((GRID-y, x, z) for x, y, z in face))
            rotated[lit, turned] += count
        self.assertEqual(rotated, gear)


if __name__ == "__main__":
    unittest.main()
