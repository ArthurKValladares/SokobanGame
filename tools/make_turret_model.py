"""Build the single-nozzle flame turret with the shared machinery finish.

Run with python tools/make_turret_model.py. The glTF points along +Z. With
the half turn and height normalization in the manifest the center of the
muzzle rim is (0.5, 1, 0.71) in TurretParticleEffect.cpp.
"""

import math

import numpy as np

from machinery import Model


def plank(model, paint, outline, back, front, bevel, *, across=False):
    """Chamfer a convex timber section, with the grain along its length."""
    xy = np.array(outline)
    edges = np.roll(xy, -1, axis=0) - xy
    inward = np.column_stack((-edges[:, 1], edges[:, 0]))
    inward /= np.linalg.norm(inward, axis=1, keepdims=True)
    prev = np.roll(inward, 1, axis=0)
    inset = xy + bevel * (prev + inward) / (1 + (prev * inward).sum(axis=1, keepdims=True))

    def ring(section, z):
        if across:
            return [(z, y, -x) for x, y in section]
        return [(x, y, z) for x, y in section]

    start, end = ring(inset, back), ring(inset, front)
    model.face(paint, start[::-1])
    model.face(paint, end)
    rings = [start, ring(xy, back + bevel), ring(xy, front - bevel), end]
    for layer, (a, b) in enumerate(zip(rings, rings[1:])):
        for i in range(len(a)):
            # Side faces run from the back to the front, including on the
            # sloping shoulders. Let the narrow end facets pick their own UVs.
            uv = None
            if layer == 1:
                span = min(1, np.linalg.norm(edges[i-1]) / (front-back))
                v = .5*(1-span)
                uv = [(0, v), (0, v+span), (1, v+span), (1, v)]
            model.face(paint, [a[i-1], a[i], b[i], b[i-1]], uv=uv)


def lathe(model, center, axis, profile, segments, *, cap=None, smooth=False):
    """Turn a profile of (distance along axis, radius, finish up to here).

    Reverse the profile into the bore for a hollow barrel with a real lip.
    Keep the steps sharp unless the whole profile is rounded.
    """
    def turn(x, y, z):
        if axis == 'up':
            return x, z, -y
        if axis == 'left':
            return -z, y, x
        if axis == 'right':
            return z, y, -x
        return x, y, z

    circle = [(math.cos(a * math.tau / segments), math.sin(a * math.tau / segments))
              for a in range(segments)]
    # Unroll once along the entire contour including the return into a bore.
    lengths = np.linalg.norm(np.diff([(z, r) for z, r, _ in profile], axis=0), axis=1)
    v = np.concatenate(([0.], np.cumsum(lengths))) / lengths.sum()

    def normals(a, b):
        z0, r0, _ = profile[a]
        z1, r1, _ = profile[b]
        length = lengths[a] if b == a+1 else math.hypot(z1-z0, r1-r0)
        radial, axial = (z1-z0)/length, (r0-r1)/length
        return [turn(x*radial, y*radial, axial) for x, y in circle]

    for j, (z, r, paint) in enumerate(profile):
        ring = [tuple(a + b for a, b in zip(center, turn(x*r, y*r, z))) for x, y in circle]
        if j:
            if smooth:
                start = normals(max(j-2, 0), j)
                end = normals(j-1, min(j+1, len(profile)-1))
            else:
                start = end = normals(j-1, j)
            for i in range(segments):
                u0, u1 = i / segments, (i + 1) / segments
                v0, v1 = v[j-1], v[j]
                model.face(paint, [last[i-1], last[i], ring[i], ring[i-1]],
                           uv=[(v0, u0), (v0, u1), (v1, u1), (v1, u0)],
                           normals=[start[i-1], start[i], end[i], end[i-1]])
        elif paint:
            model.face(paint, ring[::-1])
        last = ring
    model.face(cap or paint, last, [(.5+.5*x, .5-.5*y) for x, y in circle])


def carriage(model):
    model.box('wood_dark', (0, .157, -.133), (.54, .137, .645), .019)
    model.box('iron_dark', (0, .265, -.149), (.704, .105, .593), .024)
    model.box('wood_dark', (0, .343, -.20), (.573, .113, .462), .018)
    for side in (-1, 1):
        for z in (-.391, .153):
            model.box('iron', (side*.273, .051, z), (.184, .102, .201), .019)
        model.box('wood_light', (side*.263, .162, -.114), (.152, .147, .687), .016)
        # Raked cheeks leave room behind the breech for the tank.
        x = side*.371
        plank(model, 'wood_light',
              [(-.227, .289), (.152, .289), (.194, .348), (.194, .765),
               (.146, .810), (-.052, .810), (-.269, .346)],
              x-.055, x+.055, .016, across=True)
        lathe(model, (0, .558, .005), 'left' if side < 0 else 'right', [
            (.419, .132, None), (.433, .132, 'brass_dark'), (.444, .124, 'brass_dark'),
            (.476, .124, 'brass'), (.488, .113, 'brass'), (.488, .084, 'brass_dark'),
            (.499, .076, 'brass')
        ], 16, cap='stud')


def housing(model):
    # Sawn boards wrap around a dark backing at the root of the barrel.
    plank(model, 'wood_dark',
          [(-.23, .355), (.23, .355), (.320, .467), (.320, .780),
           (.201, .902), (-.201, .902), (-.320, .780), (-.320, .467)],
          -.170, .098, .016)
    shoulder = [(.184, .868), (.290, .778), (.348, .778), (.315, .843),
                (.218, .932), (.184, .932)]
    flank = [(.292, .483), (.319, .462), (.348, .527), (.348, .776), (.292, .776)]
    for side in (-1, 1):
        x = side*.091
        plank(model, 'wood',
              [(x-.088, .871), (x+.088, .871), (x+.088, .934), (x-.088, .934)],
              -.174, .123, .012)
        plank(model, 'wood', [(side*x, y) for x, y in shoulder[::side]], -.172, .120, .011)
        plank(model, 'wood', [(side*x, y) for x, y in flank[::side]], -.169, .118, .010)

    # The brass hoop follows the curve over the corners and carries two studs.
    plank(model, 'brass',
          [(-.360, .689), (.360, .689), (.360, .793), (.333, .865),
           (.248, .952), (.196, .974), (-.196, .974), (-.248, .952),
           (-.333, .865), (-.360, .793)], -.084, .022, .012)
    for side in (-1, 1):
        lathe(model, (side*.141, 0, -.031), 'up', [
            (.970, .038, None), (.983, .038, 'brass_dark'),
            (.996, .033, 'brass'), (1, .027, 'brass')
        ], 12, cap='stud')


def reservoir(model):
    # Transverse red enamel bottle. The two straps sit in the same saddles
    # as the cylinder and put the back edge of the assembly at Z = -.5.
    y, z = .736, -.332
    lathe(model, (0, y, z), 'right', [
        (-.372, .055, 'tank'), (-.359, .101, 'tank'), (-.328, .133, 'tank'),
        (-.286, .152, 'tank'), (-.253, .155, 'tank'), (.253, .155, 'tank'),
        (.286, .152, 'tank'), (.328, .133, 'tank'), (.359, .101, 'tank'),
        (.372, .055, 'tank')
    ], 20, smooth=True)
    for side in (-1, 1):
        x = side*.213
        model.box('iron_dark', (x, .496, -.291), (.103, .249, .243), .024)
        lathe(model, (x, y, z), 'right', [
            (-.036, .151, None), (-.036, .161, 'brass_dark'), (-.027, .168, 'brass'),
            (.027, .168, 'brass'), (.036, .161, 'brass'), (.036, .151, 'brass_dark')
        ], 20)
    # A capped valve above the tank feeds a short return pipe into the stock.
    lathe(model, (0, 0, z), 'up', [
        (.871, .072, None), (.902, .072, 'brass_dark'), (.91, .051, 'brass'),
        (.951, .051, 'brass'), (.954, .064, 'iron_dark'), (.978, .064, 'iron'),
        (.986, .056, 'iron_light')
    ], 8, cap='iron')
    lathe(model, (0, .922, z), 'front', [
        (.025, .028, None), (.102, .028, 'brass'), (.108, .042, 'brass_dark'),
        (.132, .042, 'brass'), (.138, .029, 'brass_dark'), (.207, .029, 'brass')
    ], 10)


def main():
    model = Model()
    carriage(model)
    housing(model)
    reservoir(model)
    # One deep bore on the beam axis. Turn the lip back into the barrel.
    lathe(model, (0, .710, 0), 'front', [
        (.083, .202, None), (.139, .202, 'iron_dark'), (.153, .193, 'brass_dark'),
        (.183, .193, 'brass'), (.194, .172, 'brass_dark'), (.338, .165, 'iron'),
        (.350, .180, 'iron_dark'), (.478, .180, 'iron'), (.500, .164, 'iron_light'),
        (.500, .127, 'iron'), (.481, .115, 'iron_dark'), (.348, .115, 'black')
    ], 24)
    model.write('Turret')


if __name__ == '__main__':
    main()
