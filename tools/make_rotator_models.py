#!/usr/bin/env python3
"""Build stationary arrow hubs and a separate spinning gear in custom/pbr/models.

The Maker models combine the same two parts. All use source scale in the unit
tile with height scaled by rotatorPlateHeight. Primitive and the helpers it
uses are also imported by the game's other standard-library generators.
"""

from __future__ import annotations

import math

# ---------------------------------------------------------------- CONSTANTS
TOOTH_COUNT = 12              # multiple of 4, so a quarter turn is seamless

ICON_BASE = 1.0               # icon bottom (plate top)
ICON_TOP = 1.45               # icon top
ICON_INNER_RADIUS = 0.150
ICON_OUTER_RADIUS = 0.255
ICON_ARC_START_DEGREES = 60.0   # ring starts here (0 = east, 90 = south)
ICON_ARC_END_DEGREES = 318.0    # arrowhead base
ICON_HEAD_TIP_DEGREES = 356.0   # arrowhead point
ICON_HEAD_INNER_RADIUS = 0.095
ICON_HEAD_OUTER_RADIUS = 0.310
ICON_ARC_SEGMENTS = 40

CENTER = (0.5, 0.5)


# ------------------------------------------------------------------ GEOMETRY
def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _cross(a, b):
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _normalized(v):
    length = math.sqrt(_dot(v, v))
    return (v[0] / length, v[1] / length, v[2] / length)


class Primitive:
    """Flat-shaded triangles in engine coordinates (x east, y south, z up)."""

    def __init__(self) -> None:
        self.positions: list[tuple[float, float, float]] = []
        self.normals: list[tuple[float, float, float]] = []

    def triangle(self, a, b, c, outward) -> None:
        normal = _cross(_sub(b, a), _sub(c, a))
        if _dot(normal, outward) < 0.0:
            b, c = c, b
            normal = (-normal[0], -normal[1], -normal[2])
        if _dot(normal, normal) < 1e-18:
            return
        normal = _normalized(normal)
        for vertex in (a, b, c):
            self.positions.append(vertex)
            self.normals.append(normal)

    def quad(self, a, b, c, d, outward) -> None:
        self.triangle(a, b, c, outward)
        self.triangle(a, c, d, outward)

    def prism_walls(self, outline, z0, z1) -> None:
        """Side walls of an outline given counter-clockwise (math sense)."""
        count = len(outline)
        for index in range(count):
            p = outline[index]
            q = outline[(index + 1) % count]
            outward = (q[1] - p[1], -(q[0] - p[0]), 0.0)
            self.quad(
                (p[0], p[1], z0), (q[0], q[1], z0),
                (q[0], q[1], z1), (p[0], p[1], z1),
                outward,
            )

    def fan(self, center, outline, z, up: bool) -> None:
        count = len(outline)
        outward = (0.0, 0.0, 1.0 if up else -1.0)
        c = (center[0], center[1], z)
        for index in range(count):
            p = outline[index]
            q = outline[(index + 1) % count]
            self.triangle(c, (p[0], p[1], z), (q[0], q[1], z), outward)


def _polar(radius: float, angle: float):
    return (CENTER[0] + radius * math.cos(angle), CENTER[1] + radius * math.sin(angle))


def circle_outline(radius: float, segments: int):
    return [
        _polar(radius, 2.0 * math.pi * index / segments)
        for index in range(segments)
    ]


def add_icon(primitive: Primitive, direction: int) -> None:
    """`direction` is +1 for clockwise in game and -1 for counter-clockwise."""

    def angle(degrees: float) -> float:
        return direction * math.radians(degrees)

    z0, z1 = ICON_BASE, ICON_TOP
    up = (0.0, 0.0, 1.0)
    down = (0.0, 0.0, -1.0)
    start = ICON_ARC_START_DEGREES
    end = ICON_ARC_END_DEGREES
    angles = [
        angle(start + (end - start) * index / ICON_ARC_SEGMENTS)
        for index in range(ICON_ARC_SEGMENTS + 1)
    ]

    def point(radius, theta, z):
        x, y = _polar(radius, theta)
        return (x, y, z)

    for a, b in zip(angles, angles[1:]):
        inner_a0, inner_b0 = point(ICON_INNER_RADIUS, a, z0), point(ICON_INNER_RADIUS, b, z0)
        outer_a0, outer_b0 = point(ICON_OUTER_RADIUS, a, z0), point(ICON_OUTER_RADIUS, b, z0)
        inner_a1, inner_b1 = point(ICON_INNER_RADIUS, a, z1), point(ICON_INNER_RADIUS, b, z1)
        outer_a1, outer_b1 = point(ICON_OUTER_RADIUS, a, z1), point(ICON_OUTER_RADIUS, b, z1)
        middle = (a + b) * 0.5
        radial = (math.cos(middle), math.sin(middle), 0.0)
        inward = (-radial[0], -radial[1], 0.0)
        primitive.quad(inner_a1, outer_a1, outer_b1, inner_b1, up)
        primitive.quad(inner_a0, outer_a0, outer_b0, inner_b0, down)
        primitive.quad(outer_a0, outer_b0, outer_b1, outer_a1, radial)
        primitive.quad(inner_a0, inner_b0, inner_b1, inner_a1, inward)

    # Tail cap of the ring, facing back along the arc.
    tail = angles[0]
    backwards = (
        direction * math.sin(tail), -direction * math.cos(tail), 0.0,
    )
    primitive.quad(
        point(ICON_INNER_RADIUS, tail, z0), point(ICON_OUTER_RADIUS, tail, z0),
        point(ICON_OUTER_RADIUS, tail, z1), point(ICON_INNER_RADIUS, tail, z1),
        backwards,
    )

    # Arrowhead: a triangle whose base spans the ring at the arc's end and
    # whose point continues along the direction of travel.
    base = angles[-1]
    tip_radius = (ICON_INNER_RADIUS + ICON_OUTER_RADIUS) * 0.5
    head = [
        _polar(ICON_HEAD_INNER_RADIUS, base),
        _polar(ICON_HEAD_OUTER_RADIUS, base),
        _polar(tip_radius, angle(ICON_HEAD_TIP_DEGREES)),
    ]
    centroid = (
        sum(p[0] for p in head) / 3.0,
        sum(p[1] for p in head) / 3.0,
    )
    primitive.triangle(*[(p[0], p[1], z1) for p in head], up)
    primitive.triangle(*[(p[0], p[1], z0) for p in head], down)
    for index in range(3):
        p = head[index]
        q = head[(index + 1) % 3]
        middle = ((p[0] + q[0]) * 0.5, (p[1] + q[1]) * 0.5)
        outward = (middle[0] - centroid[0], middle[1] - centroid[1], 0.0)
        primitive.quad(
            (p[0], p[1], z0), (q[0], q[1], z0),
            (q[0], q[1], z1), (p[0], p[1], z1),
            outward,
        )


# -------------------------------------------------------- PAINTED ROTATOR
def _to_gltf(vector):
    # Engine (x, y, z) -> glTF (X, Y, Z) = (x, z, -y); a proper rotation, so
    # triangle winding is preserved.
    return (vector[0], vector[2], -vector[1])


def brass_gear(model):
    """Twelve identical teeth with a rolled highlight around the whole outline."""
    # (radius and angle at the wall, radius and angle above the bevel).
    profile = [(.397, -11, .387, -10), (.408, -9.2, .402, -8),
               (.489, -7.6, .483, -6.5), (.50, -6.1, .49, -5),
               (.50, 6.1, .49, 5), (.489, 7.6, .483, 6.5),
               (.408, 9.2, .402, 8), (.397, 11, .387, 10)]
    pitch = math.tau / TOOTH_COUNT

    def point(radius, degrees, height, tooth):
        x, y = _polar(radius, pitch * tooth + math.radians(degrees))
        return x, height, -y

    for tooth in range(TOOTH_COUNT):
        for i, sample in enumerate(profile):
            j = (i + 1) % len(profile)
            next_tooth = tooth + (j == 0)
            a, b = sample, profile[j]
            p = point(*a[:2], .675, tooth)
            q = point(*b[:2], .675, next_tooth)
            r = point(*a[2:], .79, tooth)
            s = point(*b[2:], .79, next_tooth)
            lower_p, lower_q = (p[0], 0, p[2]), (q[0], 0, q[2])
            model.face('brass_dark', [(.5, 0, -.5), lower_q, lower_p])
            model.face('brass', [lower_p, lower_q, q, p])
            model.face('stud', [p, q, s, r],
                       [(.15, .4), (.67, .4), (.67, .3), (.15, .3)])
            # Repeat the brush strokes every quarter turn so the settling
            # gear returns to the exact same texture as well as silhouette.
            sector = tooth % (TOOTH_COUNT // 4)
            uv = [CENTER, _polar(a[2], sector*pitch + math.radians(a[3])),
                  _polar(b[2], (sector + (j == 0))*pitch + math.radians(b[3]))]
            model.face('brass', [(.5, .79, -.5), r, s], uv)


def hub(model, direction):
    from make_turret_model import lathe

    # The hub is stationary, including its grained inset and four iron rivets.
    lathe(model, (.5, 0, -.5), 'up', [
        (.785, .343, None), (.926, .343, 'iron_dark'),
        (.99, .336, 'iron_light'), (.99, .304, 'iron'),
        (.943, .294, 'iron_light'), (.89, .294, 'iron_dark'),
    ], 48, cap='wood')
    for y in (.4, .6):
        model.face('wood_dark', [(.22, .894, -y), (.78, .894, -y),
                                 (.78, .894, -y-.006), (.22, .894, -y-.006)])
    for x, y in circle_outline(.313, 4):
        lathe(model, (x, 0, -y), 'up', [
            (.905, .035, None), (1.057, .035, 'iron_dark'),
            (1.092, .026, 'iron'), (1.159, .017, 'iron_light')
        ], 8, cap='iron_light')

    # The icon shares its outline with the powerup. Fit it just inside the
    # iron lip. Only its luminous face receives the live device colour.
    arrow = Primitive()
    add_icon(arrow, direction)
    for i in range(0, len(arrow.positions), 3):
        tri = arrow.positions[i:i+3]
        top = arrow.normals[i][2] > .99
        points = [(.5 + (x-.5)*.91, .89 + (z-ICON_BASE)*.74,
                   -.5 - (y-.5)*.91) for x, y, z in tri]
        model.face('link' if top else 'iron_dark', points,
                   [(x,y) for x,y,z in tri] if top else None)


def main():
    # Other, untextured generators use Primitive without the PBR dependencies.
    from machinery import Model

    gear = Model()
    brass_gear(gear)
    gear.write('RotatorGear')
    for suffix, direction in (('Clockwise', 1), ('CounterClockwise', -1)):
        model = Model()
        hub(model, direction)
        model.write('RotatorIcon'+suffix)
        brass_gear(model)
        model.write('Rotator'+suffix)


if __name__ == '__main__':
    main()
