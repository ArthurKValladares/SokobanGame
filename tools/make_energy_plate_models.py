#!/usr/bin/env python3
"""Deterministically author the energy plates, pedestal button and lever.

Coordinates use the engine's unit tile convention: x east, y south, z up.
The asset manifest must load these with preserveSourceScale. At the default
surface scale (.72, .72, .08), the end's spherical lens rises to .216 units;
the pressure plate remains a low, recessed pad. Positive-emissive materials
are white so the plate shader can apply its link/activation color without
tinting the frame. The luminous parts keep local x/y for the energy animation.
The fixed frames and lever shaft use the same paint sheet as the conveyor.

The pulse button uses unit scale on every axis. Its raised pedestal sits near
the north tile edge, with a rectangular plunger tilted 45 degrees toward the
tile center (+y). Quarter turns around (.5, .5) supply the other three edges.
The lever has shallow arched timber cheeks around an open floor slot.
Its wooden shaft throws along the tile edge (+/-x for north), about a low
transverse y-axis hinge, with a short link-colored grip and off/on poses.
Complete models remain available for editor previews. Separate base and moving
assembly models share their original coordinates for rigid gameplay animation.

The control export uses the machinery module (NumPy and Pillow). The shared
geometry and GLB helpers remain usable with only the standard library.
"""
from __future__ import annotations

import json
import math
import struct
from pathlib import Path

from make_rotator_models import Primitive, _cross, _dot, _normalized, _sub, _to_gltf

OUTPUT_DIRECTORY = Path(__file__).resolve().parent.parent / "assets/custom/models"
CENTER = (.5, .5)
SEGMENTS = 96
END_SEGMENTS = 40


def material(name, color, metallic=.0, roughness=.5, emission=.0):
    result = {
        "name": name,
        "pbrMetallicRoughness": {
            "baseColorFactor": [*color, 1.0],
            "metallicFactor": metallic,
            "roughnessFactor": roughness,
        },
    }
    if emission:
        result["emissiveFactor"] = [1.0, 1.0, 1.0]
        result["extensions"] = {
            "KHR_materials_emissive_strength": {"emissiveStrength": emission}}
    return result


MATERIALS = {
    "Housing": material("Housing", (.255, .278, .310), .55, .46),
    "BeveledSteel": material("BeveledSteel", (.425, .448, .480), .62, .40),
    "Recess": material("Recess", (.055, .063, .078), .30, .58),
    "Engraving": material("Engraving", (.170, .192, .225), .40, .50),
    "EnergyPanel": material("EnergyPanel", (.65, .65, .65), .05, .52, 2.5),
    "EnergyLens": material("EnergyLens", (.70, .70, .70), .10, .33, 3.0),
    "EnergyInlay": material("EnergyInlay", (.82, .82, .82), .15, .40, 5.0),
    "Oak": material("Oak", (1, 1, 1), .0, .84),
    "Oak bevel": material("Oak bevel", (1, 1, 1), .0, .78),
    "Brass": material("Brass", (1, 1, 1), .23, .64),
    "Forged iron": material("Forged iron", (1, 1, 1), .22, .68),
    "Iron pins": material("Iron pins", (1, 1, 1), .28, .56),
    "LeverWood": material("LeverWood", (1, .74, .57), .0, .77),
    "LeverGrip": material("LeverGrip", (.76, .76, .76), .05, .59, .18),
}


class SmoothPrimitive(Primitive):
    def smooth_triangle(self, vertices, normals):
        a, b, c = vertices
        face = _cross(_sub(b, a), _sub(c, a))
        if _dot(face, face) < 1e-18:
            return
        if _dot(face, tuple(sum(n[i] for n in normals) for i in range(3))) < 0:
            vertices = (vertices[0], vertices[2], vertices[1])
            normals = (normals[0], normals[2], normals[1])
        self.positions.extend(vertices)
        self.normals.extend(_normalized(n) for n in normals)


def rounded_rect(center, half_width, half_depth, radius, steps=7):
    """Straight timbers with matching concentric curves at the joints."""
    x, y = center
    return [(x + sx*(half_width-radius) + radius*math.cos(angle),
             y + sy*(half_depth-radius) + radius*math.sin(angle))
            for q, (sx, sy) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1)))
            for i in range(steps+1)
            for angle in [(q + i/steps) * math.pi/2]]


def circle_outline(radius, segments=SEGMENTS):
    return [(.5 + radius * math.cos(2 * math.pi * i / segments),
             .5 + radius * math.sin(2 * math.pi * i / segments))
            for i in range(segments)]


def band(mesh, outer, inner, outer_height, inner_height, up=True):
    """Connect equal-sample closed outlines, including sloping bevels."""
    for i in range(len(outer)):
        j = (i + 1) % len(outer)
        mesh.quad((*outer[i], outer_height), (*outer[j], outer_height),
                  (*inner[j], inner_height), (*inner[i], inner_height), (0, 0, 1 if up else -1))


def plate_outline(radius):
    return rounded_rect(CENTER, radius, radius, max(radius - .32, .04))


def corner_shoes(mesh, center, dx, dy, outer, inner, length, bottom, top, bevel,
                 *, z_scale=1, rear_only=False):
    """Cast corner wraps. The inner and outer arcs share the timber's center."""
    for sx, sy in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
        if rear_only and sy > 0:
            continue
        cx, cy = center[0]+sx*dx, center[1]+sy*dy

        def section(radius, z, inset=0):
            arc = [(radius, -length+inset)]
            for i in range(9):
                a = i*math.pi/16
                arc.append((radius*math.cos(a), radius*math.sin(a)))
            arc.append((-length+inset, radius))
            return [(cx+sx*x, cy+sy*y, z) for x, y in arc]

        rise = bevel/z_scale
        rings = [section(outer, bottom), section(outer, top-rise),
                 section(outer-bevel, top, bevel), section(inner+bevel, top, bevel),
                 section(inner, top-rise), section(inner, bottom)]
        # Low metal skirt, both bevels and the broad face between them.
        for k, (a, b) in enumerate(zip(rings, rings[1:] + rings[:1])):
            for i in range(len(a)-1):
                x, y, _ = a[i]
                outward = ((x-cx, y-cy, 0) if k == 0 else
                           (cx-x, cy-y, 0) if k == 4 else (0, 0, -1 if k == 5 else 1))
                mesh.quad(a[i], a[i+1], b[i+1], b[i], outward)
        for i, normal in ((0, (0, -sy, 0)), (-1, (-sx, 0, 0))):
            a, b, c, d, e, f = (ring[i] for ring in rings)
            mesh.quad(a, b, e, f, normal)
            mesh.quad(b, c, d, e, normal)
        offset = (outer+inner)*math.sqrt(.125)
        pin(mesh, (cx+sx*offset, cy+sy*offset, top), (0, 0, 1),
            (outer-inner)*.216, rise)


def pin(mesh, center, axis, radius, height):
    axial_profile(mesh, center, axis, [(-.001, radius), (.35*height, radius),
                  (.8*height, .76*radius), (height, .45*radius)], segments=12)


def ribbon(mesh, path, width, z):
    """Flat ornamental strokes, with continuous miters at each path corner."""
    pairs = []
    for index, p in enumerate(path):
        previous = path[max(0, index - 1)]
        following = path[min(len(path) - 1, index + 1)]
        dx, dy = following[0] - previous[0], following[1] - previous[1]
        length = math.hypot(dx, dy)
        ox, oy = -dy / length * width * .5, dx / length * width * .5
        pairs.append(((p[0] + ox, p[1] + oy, z),
                      (p[0] - ox, p[1] - oy, z)))
    for a, b in zip(pairs, pairs[1:]):
        mesh.quad(a[0], a[1], b[1], b[0], (0, 0, 1))


def rotated(point, angle):
    x, y = point[0] - .5, point[1] - .5
    c, s = math.cos(angle), math.sin(angle)
    return (.5 + x * c - y * s, .5 + x * s + y * c)


def prism(mesh, outline, z0, z1):
    center = tuple(sum(p[i] for p in outline) / len(outline) for i in range(2))
    mesh.fan(center, outline, z0, False)
    mesh.fan(center, outline, z1, True)
    mesh.prism_walls(outline, z0, z1)


def arc_strip(mesh, inner_radius, outer_radius, start, end, z0, z1, segments=16):
    outline = []
    for radius, indices in ((outer_radius, range(segments + 1)),
                            (inner_radius, range(segments, -1, -1))):
        for i in indices:
            theta = start + (end - start) * i / segments
            outline.append((.5 + radius * math.cos(theta), .5 + radius * math.sin(theta)))
    # Arc strips are concave: make top and bottom explicitly rather than fanning.
    for i in range(segments):
        j = 2 * segments + 1 - i
        p, q, r, s = outline[i], outline[i + 1], outline[j - 1], outline[j]
        mesh.quad((*p, z1), (*q, z1), (*r, z1), (*s, z1), (0, 0, 1))
        mesh.quad((*p, z0), (*q, z0), (*r, z0), (*s, z0), (0, 0, -1))
    mesh.prism_walls(outline, z0, z1)


def pressure_geometry():
    meshes = {name: Primitive() for name in
              ("Oak", "Oak bevel", "Brass", "Recess", "EnergyPanel", "Engraving",
               "EnergyInlay", "Iron pins")}
    base, shoulder, lip, inner = map(plate_outline, (.480, .465, .408, .388))
    meshes["Oak"].fan(CENTER, base, 0, False)
    meshes["Oak"].prism_walls(base, 0, .70)
    band(meshes["Oak bevel"], base, shoulder, .70, .88)
    band(meshes["Oak"], shoulder, lip, .88, .88)
    band(meshes["Recess"], lip, inner, .88, .73)
    # Plate height is scaled to .08 in game. The rivets clear the pad at
    # both ends of its movement, even on the curved part of the surround.
    corner_shoes(meshes["Brass"], CENTER, .32, .32, .167, .074,
                 .052, .06, 1.035, .012, z_scale=.08)
    pad = plate_outline(.362)
    band(meshes["EnergyPanel"], plate_outline(.382), pad, .73, .96)
    meshes["EnergyPanel"].fan(CENTER, pad, .96, True)
    band(meshes["EnergyInlay"], plate_outline(.358), plate_outline(.352), .967, .967)
    band(meshes["Engraving"], plate_outline(.306), plate_outline(.298), .975, .975)
    for quarter in range(4):
        angle = quarter * math.pi * .5
        # Four stepped corner ornaments repeat the silhouette at a smaller scale.
        corner = [(.711, .754), (.754, .754), (.754, .711)]
        ribbon(meshes["Engraving"], [rotated(p, angle) for p in corner], .013, .982)
        # Subtle cardinal diamonds connect the pattern to the perimeter line.
        diamond = [(.490, .184), (.5, .172), (.510, .184), (.5, .196)]
        diamond = [rotated(p, angle) for p in diamond]
        meshes["Engraving"].fan(rotated((.5, .184), angle), diamond, .982, True)
        # The four tabs sit on the bevel and move down into the well.
        tab = [(.804, .835), (.835, .804), (.855, .824), (.824, .855)]
        prism(meshes["Iron pins"], [rotated(p, angle) for p in tab], .84, 1.008)
    return meshes


def inward_walls(mesh, outline, z0, z1):
    """A cavity's walls face its interior, unlike an outside prism surface."""
    for i, p in enumerate(outline):
        q = outline[(i + 1) % len(outline)]
        mesh.quad((*p, z0), (*q, z0), (*q, z1), (*p, z1),
                  (p[1] - q[1], q[0] - p[0], 0))


def pressure_components():
    """The fixed rim and pad, with .30 units of downward source-Z travel."""
    meshes = pressure_geometry()
    moving = ("EnergyPanel", "Engraving", "EnergyInlay", "Iron pins")
    base = {name: mesh for name, mesh in meshes.items() if name not in moving}
    pad = {name: mesh for name, mesh in meshes.items() if name in moving}

    # Continue the existing recess below the resting pad. The skirt tapers
    # inward so its faces never coincide with the fixed cavity walls. At full
    # press the pad occupies z=.32..682, clear of the floor at z=.30.
    well, opening, skirt = map(plate_outline, (.388, .382, .380))
    inward_walls(base["Recess"], well, .30, .73)
    base["Recess"].fan(CENTER, well, .30, True)
    band(pad["EnergyPanel"], opening, skirt, .73, .62, up=False)
    pad["EnergyPanel"].fan(CENTER, skirt, .62, False)
    return base, pad


def spherical_lens(mesh, radius=.315, base=.40, rise=2.30, rings=10):
    """Smooth spherical-cap profile after the default tile height/width scaling."""
    max_phi = math.radians(75)
    radial_scale = radius / math.sin(max_phi)
    vertical_scale = rise / (1 - math.cos(max_phi))

    def vertex(ring, segment):
        phi, angle = max_phi * ring / rings, 2 * math.pi * segment / END_SEGMENTS
        s, c = math.sin(phi), math.cos(phi)
        position = (.5 + radial_scale * s * math.cos(angle),
                    .5 + radial_scale * s * math.sin(angle),
                    base + vertical_scale * (c - math.cos(max_phi)))
        normal = (s * math.cos(angle) / radial_scale,
                  s * math.sin(angle) / radial_scale, c / vertical_scale)
        return position, normal

    for ring in range(rings):
        for segment in range(END_SEGMENTS):
            a, an = vertex(ring, segment)
            b, bn = vertex(ring + 1, segment)
            c, cn = vertex(ring + 1, segment + 1)
            d, dn = vertex(ring, segment + 1)
            mesh.smooth_triangle((a, b, c), (an, bn, cn))
            if ring:
                mesh.smooth_triangle((a, c, d), (an, cn, dn))
    mesh.fan(CENTER, circle_outline(radius, END_SEGMENTS), base, False)


def end_geometry():
    meshes = {name: SmoothPrimitive() for name in
              ("Housing", "BeveledSteel", "Recess", "EnergyLens", "EnergyInlay")}
    housing = meshes["Housing"]
    outer = circle_outline(.451, END_SEGMENTS)
    # Closed underside slopes into the lens seat, with downward-facing normals.
    band(housing, outer, circle_outline(.315, END_SEGMENTS), .18, .40, up=False)
    housing.prism_walls(outer, .18, .48)
    band(meshes["BeveledSteel"], circle_outline(.451, END_SEGMENTS), circle_outline(.435, END_SEGMENTS), .48, 1.12)
    band(housing, circle_outline(.435, END_SEGMENTS), circle_outline(.348, END_SEGMENTS), 1.12, 1.12)
    band(meshes["BeveledSteel"], circle_outline(.348, END_SEGMENTS), circle_outline(.327, END_SEGMENTS), 1.12, .70)
    band(meshes["Recess"], circle_outline(.327, END_SEGMENTS), circle_outline(.315, END_SEGMENTS), .70, .40)
    spherical_lens(meshes["EnergyLens"])
    # Eight interrupted inlays form a bright circular energy track in the 3D ring.
    for segment in range(8):
        start, end = math.radians(segment * 45 + 6), math.radians(segment * 45 + 39)
        arc_strip(meshes["Recess"], .382, .408, start, end, 1.119, 1.122, segments=6)
        arc_strip(meshes["EnergyInlay"], .387, .402, start, end, 1.124, 1.147, segments=6)
    for quarter in range(4):
        angle = quarter * math.pi * .5
        clamp = [(.904, .458), (.972, .458), (.988, .478), (.988, .522),
                 (.972, .542), (.904, .542)]
        clamp = [rotated(p, angle) for p in clamp]
        prism(housing, clamp, .18, 1.32)
        top = [(.915, .470), (.961, .470), (.974, .484), (.974, .516),
               (.961, .530), (.915, .530)]
        top = [rotated(p, angle) for p in top]
        prism(meshes["BeveledSteel"], top, 1.32, 1.40)
        light = [(.935, .484), (.955, .484), (.955, .516), (.935, .516)]
        prism(meshes["EnergyInlay"], [rotated(p, angle) for p in light], 1.401, 1.425)
    return meshes


def control_pedestal_geometry():
    """A tapered chestnut block, with four shoes on its wider foot."""
    meshes = {name: Primitive() for name in ("Oak", "Oak bevel", "Brass")}
    foot = (.5, .19)
    base = rounded_rect(foot, .224, .166, .075)
    shoulder = rounded_rect(foot, .211, .153, .062)
    timber = meshes["Oak"]
    timber.fan(foot, base, 0, False)
    timber.prism_walls(base, 0, .064)
    band(meshes["Oak bevel"], base, shoulder, .064, .086)
    timber.fan(foot, shoulder, .086, True)
    corner_shoes(meshes["Brass"], foot, .149, .091, .081, .020, .016, .005, .098, .008)

    # The mounting plane just overlaps the back of the iron casing. The
    # recessed switch and its entire stroke are in front of the wood.
    low = rounded_rect((.5, .177), .165, .12, .037)
    high = rounded_rect((.5, .161), .171, .122, .045)

    def height(y):
        return .711 - y

    for i, p in enumerate(low):
        j = (i+1) % len(low)
        q, a, b = low[j], high[i], high[j]
        timber.quad((*p, .085), (*q, .085), (*b, height(b[1])), (*a, height(a[1])),
                    (q[1]-p[1], p[0]-q[0], 0))
        meshes["Oak bevel"].triangle((.5, .161, height(.161)),
            (*a, height(a[1])), (*b, height(b[1])), (0, 1, 1))
    # Fit two small castings to the sloping shoulders behind the bezel.
    shoulders = Primitive()
    corner_shoes(shoulders, (.5, .161), .126, .077, .052, .009, .019,
                 -.048, .012, .005, rear_only=True)
    brass = meshes["Brass"]
    brass.positions.extend((x, y, height(y) + z) for x, y, z in shoulders.positions)
    brass.normals.extend(_normalized((nx, ny+nz, nz)) for nx, ny, nz in shoulders.normals)
    return meshes


def pulse_button_components():
    """A riveted iron socket and a rectangular plunger with a .024 stroke."""
    base = control_pedestal_geometry()
    cap = {}
    iron, brass, recess = Primitive(), Primitive(), Primitive()
    enamel, skirt, grooves = Primitive(), Primitive(), Primitive()

    # The sloping timber face measures .342 by .345. Keep a strip of wood
    # visible on all four sides, even around the two rear castings.
    outer = rounded_rect(CENTER, .136, .100, .025)
    rim = rounded_rect(CENTER, .130, .094, .019)
    lip = rounded_rect(CENTER, .116, .080, .021)
    well = rounded_rect(CENTER, .111, .075, .018)
    # Set the frame deeper in the timber. The cap now stands .049 above
    # the rim while its contact point and press travel stay unchanged.
    rim_z = -.008
    iron.fan(CENTER, outer, -.046, False)
    iron.prism_walls(outer, -.046, rim_z - .008)
    band(iron, outer, rim, rim_z - .008, rim_z)
    band(iron, rim, lip, rim_z, rim_z)
    band(recess, lip, well, rim_z, rim_z - .007)
    inward_walls(recess, well, -.035, rim_z - .007)
    recess.fan(CENTER, well, -.035, True)
    for x in (.382, .618):
        for y in (.418, .582):
            pin(brass, (x, y, rim_z), (0, 0, 1), .008, .005)

    # Taper the taller skirt into the enamel. Leave a little more of the
    # shaded front edge visible from above and .002 clearance at full press.
    edge = rounded_rect(CENTER, .107, .071, .016)
    shoulder = rounded_rect((.5, .494), .098, .062, .014)
    top = rounded_rect((.5, .493), .088, .052, .011)
    skirt.fan(CENTER, edge, -.009, False)
    skirt.prism_walls(edge, -.009, .006)
    band(skirt, edge, shoulder, .006, .029)
    band(enamel, shoulder, top, .029, .041)
    enamel.fan(CENTER, top, .041, True)
    # Three short, rounded grip marks travel with the face.
    for y in (.471, .493, .515):
        outline = rounded_rect((.5, y), .041, .0045, .004, steps=3)
        grooves.fan((.5, y), outline, .0425, True)

    # Tilt both parts around the same face center used by the press animation.
    tilt = math.sqrt(.5)
    origin_z = .60 - .041 * tilt
    for parts, name, local in ((base, "Forged iron", iron), (base, "Brass", brass),
                               (base, "Recess", recess), (cap, "EnergyPanel", enamel),
                               (cap, "EnergyInlay", skirt), (cap, "Engraving", grooves)):
        mesh = parts.setdefault(name, Primitive())
        mesh.positions.extend((x, .20 + (y - .5 + z) * tilt,
                               origin_z + (z - y + .5) * tilt)
                              for x, y, z in local.positions)
        mesh.normals.extend((x, (y + z) * tilt, (z - y) * tilt)
                            for x, y, z in local.normals)
    return base, cap


def pulse_button_geometry():
    """Show the same unpressed assembly in the Maker."""
    base, cap = pulse_button_components()
    return {**base, **cap}


def axial_profile(mesh, origin, axis, profile, segments=32, radial_axis=None):
    """Closed metal shafts and rounded grips, swept about an arbitrary axis."""
    axis = _normalized(axis)
    reference = (0, 0, 1) if abs(axis[2]) < .9 else (0, 1, 0)
    u = _normalized(radial_axis if radial_axis is not None else _cross(axis, reference))
    v = _cross(axis, u)

    def ring_point(distance, radius, segment):
        angle = 2 * math.pi * segment / segments
        return tuple(origin[i] + axis[i] * distance +
                     radius * (u[i] * math.cos(angle) + v[i] * math.sin(angle))
                     for i in range(3))

    for (a, ra), (b, rb) in zip(profile, profile[1:]):
        for segment in range(segments):
            angle = 2 * math.pi * (segment + .5) / segments
            outward = tuple(u[i] * math.cos(angle) + v[i] * math.sin(angle) for i in range(3))
            mesh.quad(ring_point(a, ra, segment), ring_point(a, ra, segment + 1),
                      ring_point(b, rb, segment + 1), ring_point(b, rb, segment), outward)
    for (distance, radius), sign in ((profile[0], -1), (profile[-1], 1)):
        center = tuple(origin[i] + axis[i] * distance for i in range(3))
        for segment in range(segments):
            mesh.triangle(center, ring_point(distance, radius, segment),
                          ring_point(distance, radius, segment + 1),
                          tuple(component * sign for component in axis))


def lever_geometry(active=False):
    """A wooden floor lever between the symmetric top quarters of a circle.

    The north housing runs east/west, parallel to its tile edge. Only the
    handle rotates: off leans west, on leans east around the y-axis hinge.
    """
    names = ("Oak", "Oak bevel", "Brass", "Recess", "LeverWood", "LeverGrip")
    meshes = {name: Primitive() for name in names}
    housing, bevel = meshes["Oak"], meshes["Oak bevel"]

    outer = rounded_rect((.5, .20), .277, .147, .055)
    shoulder = rounded_rect((.5, .20), .264, .134, .042)
    housing.fan((.5, .20), outer, 0, False)
    housing.prism_walls(outer, 0, .048)
    band(bevel, outer, shoulder, .048, .063)

    # Rounded ends on the slot leave room for the timber walls.
    channel = rounded_rect((.5, .20), .221, .050, .012)
    band(housing, shoulder, channel, .063, .063)
    meshes["Recess"].fan((.5, .20), channel, .012, True)
    for i, p in enumerate(channel):
        q = channel[(i + 1) % len(channel)]
        meshes["Recess"].quad((*p, .012), (*q, .012), (*q, .063), (*p, .063),
                              (p[1] - q[1], q[0] - p[0], 0))

    # Keep only the upper quarter of a complete circle's height. A symmetric
    # 30..150-degree arc closes with a horizontal chord directly on the foot.
    # The circle itself is centered below the foot; only this shallow cap exists.
    arch = []
    for step in range(49):
        angle = math.pi / 6 + math.pi * 2 / 3 * step / 48
        height = .063 if step in (0, 48) else -.067 + .26 * math.sin(angle)
        arch.append((.5 + .26 * math.cos(angle), height))
    inset = [(.5 + (x - .5) * .96, .11 + (z - .11) * .96) for x, z in arch]

    def arch_cheek(y0, y1, rear_material, front_material):
        center = tuple(sum(p[i] for p in inset) / len(inset) for i in range(2))
        for i, p in enumerate(arch):
            j = (i + 1) % len(arch)
            q, ip, iq = arch[j], inset[i], inset[j]
            outward = (q[1] - p[1], 0, p[0] - q[0])
            housing.quad((p[0], y0 + .006, p[1]),
                         (q[0], y0 + .006, q[1]),
                         (q[0], y1 - .006, q[1]),
                         (p[0], y1 - .006, p[1]), outward)
            for y, rim_y, sign, material_name in (
                    (y0, y0 + .006, -1, rear_material),
                    (y1, y1 - .006, 1, front_material)):
                normal = (0, sign, 0)
                bevel.quad((ip[0], y, ip[1]), (iq[0], y, iq[1]),
                           (q[0], rim_y, q[1]), (p[0], rim_y, p[1]), normal)
                meshes[material_name].triangle((center[0], y, center[1]),
                                               (ip[0], y, ip[1]), (iq[0], y, iq[1]), normal)

    arch_cheek(.085, .150, "Oak", "Recess")
    arch_cheek(.250, .315, "Recess", "Oak")

    # The cast feet wrap around both ends, leaving the entire channel open.
    brass = meshes["Brass"]
    for side in (-1, 1):
        x = .5 + side*.237
        foot = rounded_rect((x, .20), .044, .154, .025)
        top = rounded_rect((x, .20), .032, .142, .013)
        brass.fan((x, .20), foot, .004, False)
        brass.prism_walls(foot, .004, .084)
        band(brass, foot, top, .084, .099)
        brass.fan((x, .20), top, .099, True)
        for y, sign in ((.046, -1), (.354, 1)):
            pin(brass, (x, y, .047), (0, sign, 0), .021, .011)

    # The wood passes directly between the caps with no cross-slot metal tube.
    pivot = (.5, .20, .135)

    angle = math.radians(20)
    direction = ((1 if active else -1) * math.sin(angle), 0, math.cos(angle))
    # The mostly wooden shaft continues through the hinge and into the slit,
    # below its floor. The upper grip overlaps the wood so no join floats.
    axial_profile(meshes["LeverWood"], pivot, direction,
                  [(-.135, .020), (-.110, .032), (.645, .032), (.675, .030)],
                  radial_axis=(0, 1, 0))
    axial_profile(meshes["LeverGrip"], pivot, direction,
                  [(.650, .043), (.665, .064), (.810, .064), (.825, .047), (.835, 0)],
                  radial_axis=(0, 1, 0))
    return meshes


def lever_components():
    """The fixed housing and original off handle, hinged at (.5,.20,.135).

    Rotating the handle +40 degrees around engine Y reaches the on pose.
    The wood and colored grip move as one solid assembly.
    """
    meshes = lever_geometry(False)
    moving = ("LeverWood", "LeverGrip")
    return ({name: mesh for name, mesh in meshes.items() if name not in moving},
            {name: mesh for name, mesh in meshes.items() if name in moving})


def validate_geometry(meshes):
    """Reject degeneracy, non-unit normals, invalid winding and tile overhangs."""
    for name, mesh in meshes.items():
        assert mesh.positions and len(mesh.positions) == len(mesh.normals), name
        for position, normal in zip(mesh.positions, mesh.normals):
            assert all(math.isfinite(value) for value in (*position, *normal)), name
            assert 0 <= position[0] <= 1 and 0 <= position[1] <= 1 and position[2] >= 0, (name, position)
            assert abs(_dot(normal, normal) - 1) < 1e-6, (name, normal)
        for i in range(0, len(mesh.positions), 3):
            a, b, c = mesh.positions[i:i + 3]
            face = _cross(_sub(b, a), _sub(c, a))
            assert _dot(face, face) > 1e-18, (name, i)
            normals = mesh.normals[i:i + 3]
            assert _dot(face, tuple(sum(n[j] for n in normals) for j in range(3))) > 0, (name, i)


def write_glb(path, meshes, materials=MATERIALS, generator="tools/make_energy_plate_models.py",
              *, paint_uv=None):
    validate_geometry(meshes)
    binary = bytearray()
    views, accessors, primitives = [], [], []

    def accessor(data, count, kind, low=None, high=None, component=5126, target=34962):
        binary.extend(b"\0" * (-len(binary) % 4))
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data), "target": target})
        binary.extend(data)
        record = {"bufferView": len(views) - 1, "componentType": component, "count": count, "type": kind}
        if low is not None:
            record.update(min=low, max=high)
        accessors.append(record)
        return len(accessors) - 1

    for material_index, (name, mesh) in enumerate(meshes.items()):
        positions = [_to_gltf(p) for p in mesh.positions]
        normals = [_to_gltf(n) for n in mesh.normals]
        count = len(positions)
        low = [min(p[i] for p in positions) for i in range(3)]
        high = [max(p[i] for p in positions) for i in range(3)]
        pack = lambda vectors: b"".join(struct.pack("<3f", *v) for v in vectors)
        position = accessor(pack(positions), count, "VEC3", low, high)
        normal = accessor(pack(normals), count, "VEC3")
        coords = paint_uv[name] if paint_uv and name in paint_uv else (p[:2] for p in mesh.positions)
        uv = accessor(b"".join(struct.pack("<2f", *p) for p in coords), count, "VEC2")
        indices = accessor(struct.pack(f"<{count}I", *range(count)), count, "SCALAR", component=5125, target=34963)
        primitives.append({"attributes": {"POSITION": position, "NORMAL": normal, "TEXCOORD_0": uv},
                           "indices": indices, "material": material_index, "mode": 4})
    document = {
        "asset": {"version": "2.0", "generator": generator},
        "extensionsUsed": ["KHR_materials_emissive_strength"],
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": path.stem}],
        "meshes": [{"name": path.stem, "primitives": primitives}],
        "materials": [materials[name] for name in meshes],
        "buffers": [{"byteLength": len(binary)}], "bufferViews": views, "accessors": accessors,
    }
    if paint_uv:
        document["images"] = [{"uri": "../pbr/machinery/fittings_albedo.png"}]
        document["textures"] = [{"source": 0}]
    payload = json.dumps(document, sort_keys=True, separators=(",", ":")).encode("utf-8")
    payload += b" " * (-len(payload) % 4)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(struct.pack("<III", 0x46546C67, 2, 28 + len(payload) + len(binary)) +
                    struct.pack("<II", len(payload), 0x4E4F534A) + payload +
                    struct.pack("<II", len(binary), 0x004E4942) + binary)
    positions = [p for mesh in meshes.values() for p in mesh.positions]
    low = [round(min(p[i] for p in positions), 5) for i in range(3)]
    high = [round(max(p[i] for p in positions), 5) for i in range(3)]
    triangles = len(positions) // 3
    print(f"{path.name}: {triangles} triangles, engine bounds {low} .. {high}, {len(meshes)} materials")


def control_uv(stem, name, mesh, cell):
    """Put the same brush strokes on the combined models and their moving parts."""
    from machinery import GRID, INSET

    row, col = divmod(cell, GRID[0])
    plate = stem.startswith("pressure_plate")
    lever = stem.startswith("lever")
    angle = math.radians(20 if stem == "lever_on" else -20)
    for (x, y, z), (nx, ny, nz) in zip(mesh.positions, mesh.normals):
        if name == "LeverWood":
            # Measure along the shaft in its own frame, not in world space.
            u = .19 + (x-.5)*math.sin(angle) + (z-.135)*math.cos(angle)
            v = .5 + 4*(y-.20)
        elif plate:
            # Turn the grain along the two side rails. The corner castings
            # cover the mitres. Use one planar chart for the brass itself.
            u, v = x, y
            if name != "Brass" and abs(x-.5) > abs(y-.5):
                u, v = y, x
            v = .08 + v*.84 - .06*z
        else:
            # Project the front elevation across the arch or sloping block.
            # On the cheeks and foot carry the grain along the depth instead.
            u = .5 + (x-.5)*(1.6 if lever else 2.1)
            if abs(nx) > .8:
                u = .5 + (y-.19)*2.4
            v = .68 + (y-.19)*1.45 - z*(2.1 if lever else .82)
        yield tuple((offset + INSET + (1-2*INSET)*max(0, min(1, value))) / size
                    for value, offset, size in zip((u, v), (col, row), GRID))


def write_control(stem, meshes):
    from machinery import FINISH

    paint = {"Oak": "wood", "Oak bevel": "wood_light", "Brass": "brass",
             "Forged iron": "iron", "Iron pins": "iron_light", "LeverWood": "wood_light"}
    # The goal lens uses the original energy palette. Keep its glow out of
    # the interactive controls, whose link color must read even when idle.
    materials = dict(MATERIALS)
    materials["EnergyPanel"] = material("EnergyPanel", (.44,)*3, .03, .65, 1.28)
    if stem.startswith("pulse_button"):
        materials["EnergyInlay"] = material("EnergyInlay", (.22,)*3, .09, .55, .32)
    else:
        materials["EnergyInlay"] = material("EnergyInlay", (.62,)*3, .09, .55, 3.15)
    materials["Engraving"] = material("Engraving", (.115, .075, .055), .12, .7)
    charts = {}
    for name, mesh in meshes.items():
        if name not in paint:
            continue
        cell = list(FINISH).index(paint[name])
        charts[name] = control_uv(stem, name, mesh, cell)
        pbr = dict(materials[name]["pbrMetallicRoughness"], baseColorTexture={"index": 0})
        materials[name] = dict(materials[name], pbrMetallicRoughness=pbr)
    write_glb(OUTPUT_DIRECTORY / f"{stem}.glb", meshes, materials, paint_uv=charts)


def main():
    write_control("pressure_plate", pressure_geometry())
    write_glb(OUTPUT_DIRECTORY / "end_plate.glb", end_geometry())
    write_control("pulse_button", pulse_button_geometry())
    write_control("lever_off", lever_geometry(False))
    write_control("lever_on", lever_geometry(True))
    for prefix, moving_name, components in (
            ("pressure_plate", "pad", pressure_components()),
            ("pulse_button", "cap", pulse_button_components()),
            ("lever", "handle", lever_components())):
        base, moving = components
        write_control(f"{prefix}_base", base)
        write_control(f"{prefix}_{moving_name}", moving)


if __name__ == "__main__":
    main()
