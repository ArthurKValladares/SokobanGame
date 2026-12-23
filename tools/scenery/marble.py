"""Marble: a formal garden, some of it fallen."""
import math

from .kit import TAU, UP, V, clamp, polar, rings, step
from .parts import ivy, registry

MODELS, model = registry()


@model('cypress')
def cypress(k):
    k.sway = k.tree(3.2, .6, .1)
    k.limb([(0, 0, -.05), (0, 0, .45)], [.095, .07], 'bark', sides=9, bark=.08)
    cypress_crown(k, 3.15, .82)


def cypress_crown(k, high, wide):
    """Leaves in upright flames about a tall spindle."""
    r = lambda t: wide / 2 * (max(0, math.sin(math.pi * min(1, (t * .93 + .07)) ** .72)) ** .8 * .95 + .03)
    z0 = .16
    n = 14
    k.turned([(r(i / n) * .86, z0 + (high - z0) * i / n) for i in range(n + 1)], 'leaf_cypress', sides=16, light=(.05, .42), wobble=.12, caps=True, climb=.8)
    items = []
    for i in range(1250):
        t = (i + .5) / 1250
        t = t ** .92
        a = i * 137.5 + k.rng.uniform(-15, 15)
        d = polar(1, a)
        lump = .90 + .14 * math.sin(t * 34 + 2 * math.sin(math.radians(a) * 3))
        p = d * r(t) * lump + UP * (z0 + (high - z0) * t * .985)
        n2 = (d + UP * (.25 + .5 * t)).normalized()
        items.append((p - UP * .05, UP + d * k.rng.uniform(.15, .55), n2, k.rng.uniform(.15, .24), .075, ('leaf_cypress', 'leaf_deep', 'leaf_cypress')[i % 3], clamp(.28 + .42 * lump * t + .30 * (lump - .76) * 2 + k.rng.uniform(-.09, .09)), n2))
    k.leaves(items, blend=.65)


def shaft(k, r0, r1, z0, z1, *, flutes=16, broken=0.0, swatch='marble', light=(.30, .98), rows=5):
    """A fluted shaft; `broken` leaves its top jagged by that much."""
    per = 4
    sides, ps, us, vs = flutes * per, [], [], []
    seed = k.rng.uniform(0, 9)
    for i in range(rows + 1):
        t = i / rows
        r = r0 + (r1 - r0) * t + .012 * math.sin(math.pi * t)
        for j in range(sides):
            q = j * TAU / sides
            g = (0, .075, .10, .075)[j % per]
            z = z0 + (z1 - z0) * t
            if broken and i == rows:
                z += broken * (.55 * math.sin(q + seed) + .30 * math.sin(q * 3 + seed) + .22 * math.sin(q * 7))
            ps.append(V((math.cos(q) * r * (1 - g), math.sin(q) * r * (1 - g), z)))
            us.append(j / sides * 6)
            vs.append(light[0] + (light[1] - light[0]) * clamp(.82 - g * 7.5 + .12 * t))
    k.mesh(ps, rings(rows + 1, sides), swatch, us, vs, closed=False, shade='auto')
    top = [ps[rows * sides + j] for j in range(sides)]
    if not broken:
        k.mesh(top + [UP * z1], [(j, (j + 1) % sides, sides) for j in range(sides)], swatch, [p.x * 2 for p in top] + [0], [.75] * sides + [.6], closed=False, shade='flat')
        return
    # The break: a rough face of knocked-out steps, not a cut.
    n = 13
    ring = [top[j * sides // n] for j in range(n)]
    c = sum(top, V((0, 0, 0))) / sides
    lip = [top[j] for j in range(sides)]
    inner = [c + (p - c) * k.rng.uniform(.52, .72) + UP * k.rng.uniform(-.34, .10) * broken for p in ring]
    ps = lip + inner + [c + V((k.rng.uniform(-.3, .3) * r1, k.rng.uniform(-.3, .3) * r1, -broken * .15))]
    faces = []
    for a in range(n):
        s, e = a * sides // n, (a + 1) * sides // n
        faces += [(j, (j + 1) % sides, sides + a) for j in range(s, e)]
        faces += [(e % sides, sides + (a + 1) % n, sides + a), (sides + a, sides + (a + 1) % n, sides + n)]
    k.mesh(ps, faces, 'marble_shade', [p.x * 2 for p in ps], [k.rng.uniform(.72, .98) for _ in ps], closed=False, shade='flat')


def foot(k, r, z=0.0, swatch='marble'):
    k.block((0, 0, z + .04), (r * 2.75, r * 2.75, .10), swatch, bevel=.014, wear=.004)
    k.turned([(r * 1.28, z + .09), (r * 1.36, z + .115), (r * 1.28, z + .145), (r * 1.10, z + .16), (r * 1.20, z + .185), (r * 1.12, z + .215), (r * 1.0, z + .23)], swatch, sides=28, light=(.35, .95), crisp=70, caps=False)


def capital(k, r, z, swatch='marble'):
    """Scrolls at each corner beneath a square slab."""
    k.turned([(r * .98, z), (r * 1.10, z + .02), (r * 1.02, z + .04), (r * 1.05, z + .08), (r * 1.32, z + .15)], swatch, sides=28, light=(.3, .95), crisp=70, caps=False)
    for s in (-1, 1):
        for y in (-1, 1):
            c = V((s * r * 1.16, y * r * .98, z + .105))
            pts = [c + V((math.cos(q) * s, 0, math.sin(q))) * (.078 * (1 - q / 11)) for q in [i * .62 for i in range(15)]]
            k.limb(pts, [.024, .022, .016, .014], swatch, sides=6, steps=22, light=(.45, .98), smooth=True)
            k.ball(c, (.02, .03, .02), swatch, detail=1, light=(.6, .98))
        k.limb([V((s * r * 1.16, -r * .98, z + .105)), V((s * r * 1.16, r * .98, z + .105))], .045, swatch, sides=10, light=(.35, .95))
    k.block((0, 0, z + .185), (r * 2.95, r * 2.6, .065), swatch, bevel=.012, wear=.003, light=(.4, .98))


@model('column')
def column(k):
    foot(k, .24)
    shaft(k, .24, .20, .22, 2.12)
    capital(k, .20, 2.11)


@model('column_stump')
def column_stump(k):
    foot(k, .24)
    shaft(k, .24, .225, .22, .86, broken=.16)
    ivy(k, [(-.26, -.24, .0), (-.17, -.20, .30), (-.20, -.16, .60), (-.10, -.19, .84)], per=62, size=.10)


def fallen_drum(k, at, turn, r, high, broken=.0, roll=0):
    with k.at(at, (0, 90, turn)), k.at((0, 0, -high / 2), (0, 0, roll)):
        shaft(k, r, r * .97, 0, high, broken=broken, rows=3)
        k.turned([(.01, .002), (r * .93, .0), (r * .90, .0)], 'marble_shade', sides=20, light=(.5, .9), caps=False)
        k.pool((0, 0, .001), .01, 'marble_shade', sides=6)
        with k.at((0, 0, .003), (180, 0, 0)):
            k.pool((0, 0, 0), r * .90, 'marble_shade', sides=24, light=(.4, .95))


@model('column_drum')
def column_drum(k):
    fallen_drum(k, (0, 0, .215), 14, .225, .56, broken=.05)


@model('broken_column')
def broken_column(k):
    with k.at((-.62, .16, 0)):
        foot(k, .24)
        shaft(k, .24, .225, .22, .98, broken=.18)
        ivy(k, [(-.24, -.26, .0), (-.15, -.21, .34), (-.20, -.16, .66), (-.06, -.20, .92)], per=62, size=.10)
    fallen_drum(k, (.12, -.18, .21), -14, .222, .60, broken=.07)
    fallen_drum(k, (.80, -.04, .205), 22, .215, .54, broken=.09, roll=40)
    with k.at((.62, -.62, .10), (28, 12, 30)):
        k.block((0, 0, 0), (.52, .46, .07), 'marble', bevel=.012, wear=.01)
        k.turned([(.20, -.16), (.21, -.06), (.27, -.03)], 'marble', sides=22, light=(.3, .95))
    for x, y, s in ((-.12, -.60, .16), (.28, -.72, .12), (1.14, -.40, .15), (-.98, -.30, .14)):
        k.rock((x, y, s * .28), (s, s * .8, s * .7), 'marble', detail=2, chunky=.4)


@model('round_temple')
def round_temple(k):
    for i, (r, z) in enumerate(((1.32, 0), (1.20, .10), (1.08, .20))):
        k.turned([(r, z - (.05 if i == 0 else .01)), (r, z + .085), (r - .015, z + .10), (.01, z + .10)], ('marble', 'marble_warm', 'marble')[i], sides=40, light=(.35, .95), caps=False)
    for i in range(8):
        a = i * 45 + 22.5
        with k.at(polar(.88, a, .30), (0, 0, a)):
            k.turned([(.135, 0), (.140, .025), (.115, .05), (.125, .075), (.10, .095)], 'marble', sides=16, light=(.35, .95), crisp=70, caps=False)
            shaft(k, .098, .084, .09, 1.30, flutes=10, rows=3)
            k.turned([(.085, 1.29), (.10, 1.31), (.088, 1.33), (.135, 1.40)], 'marble', sides=16, light=(.35, .95), crisp=70, caps=False)
            k.block((0, 0, 1.42), (.29, .29, .05), 'marble', bevel=.01)
    T = 1.745
    k.turned([(.74, T), (1.03, T), (1.03, T + .10), (1.06, T + .11), (1.06, T + .20), (1.15, T + .23), (1.16, T + .28), (1.0, T + .30), (.98, T + .30)], 'marble', sides=44, light=(.3, .98), caps=False)
    k.turned([(.74, T + .30), (.74, T)], 'marble_shade', sides=30, light=(.2, .5), caps=False)
    for i in range(28):
        k.block(polar(1.105, i * 360 / 28, T + .20), (.07, .075, .05), 'marble', rot=(0, 0, i * 360 / 28), bevel=.006)
    ribs = lambda i, q: 1 + .030 * max(0, math.cos(q * 12)) ** 6
    n = 10
    k.turned([(.985 * math.cos(math.pi / 2 * i / n) + .015, T + .30 + .74 * math.sin(math.pi / 2 * i / n)) for i in range(n + 1)], 'verdigris', sides=72, light=(.15, .95), climb=.7, bump=ribs, caps=False)
    k.turned([(.13, T + 1.02), (.15, T + 1.05), (.09, T + 1.10), (.05, T + 1.14)], 'marble', sides=16, light=(.4, .95), caps=False)
    k.ball((0, 0, T + 1.20), .085, 'gold')
    k.limb([(0, 0, T + 1.27), (0, 0, T + 1.40)], [.022, .004], 'gold', sides=6)
    k.turned([(.26, .29), (.26, .34), (.17, .38), (.15, .62), (.20, .68), (.30, .72), (.30, .75), (.01, .75)], 'marble_warm', sides=20, light=(.3, .95), caps=False)
    k.ball((0, 0, .86), .12, 'gold')


@model('tiered_fountain')
def tiered_fountain(k):
    k.turned([(1.08, -.05), (1.08, .06), (1.00, .09), (.98, .26), (1.05, .30), (1.08, .345), (1.05, .385), (.95, .39), (.92, .35), (.90, .12)], 'marble', sides=40, light=(.25, .98), crisp=55, caps=False)
    for i in range(12):
        k.block(polar(1.0, i * 30, .175), (.05, .20, .13), 'marble_warm', rot=(0, 0, i * 30), bevel=.012)
    water(k, .29, .91, 34)
    k.turned([(.26, .10), (.24, .34), (.15, .42), (.12, .60), (.16, .70), (.13, .74)], 'marble', sides=22, light=(.3, .95), crisp=60, caps=False)
    bowl(k, .55, .80)
    water(k, .885, .47, 24)
    k.turned([(.14, .84), (.10, .94), (.075, 1.10), (.10, 1.18), (.08, 1.21)], 'marble', sides=18, light=(.3, .95), crisp=60, caps=False)
    bowl(k, .30, 1.24, .8)
    water(k, 1.305, .25, 18)
    k.turned([(.05, 1.28), (.045, 1.42), (.075, 1.48), (.06, 1.56), (.02, 1.64)], 'marble', sides=12, light=(.35, .95), caps=False)
    for i in range(6):          # what spouts from the tip
        fall(k, [polar(.01, i * 60, 1.62), polar(.05, i * 60, 1.74), polar(.13, i * 60, 1.66), polar(.19, i * 60, 1.32)], .016)
    for i in range(8):
        a = i * 45 + 10
        fall(k, [polar(.27, a, 1.31), polar(.34, a, 1.31), polar(.385, a, 1.16), polar(.40, a, .89)], .021)
    for i in range(12):
        a = i * 30 + 5
        fall(k, [polar(.51, a, .89), polar(.60, a, .885), polar(.665, a, .68), polar(.69, a, .29)], .028)
        k.ring(polar(.69, a, .295), .055, .012, 'foam', count=12, sides=4, light=(.5, .98))


def bowl(k, r, z, deep=1.0):
    k.turned([(r * .24, z - .10 * deep), (r * .60, z - .06 * deep), (r * .92, z + .02), (r * 1.03, z + .085), (r * 1.05, z + .115), (r * .98, z + .125), (r * .92, z + .09), (r * .80, z + .03)], 'marble', sides=32, light=(.2, .98), crisp=60, caps=False,
             bump=lambda i, q: 1 + (.025 * math.cos(q * 16) if i < 5 else 0))


def water(k, z, r, sides):
    n, ps, us, vs = 4, [V((0, 0, z))], [.5], [.7]
    for i in range(1, n + 1):
        for j in range(sides):
            q = j * TAU / sides
            ps.append(V((math.cos(q) * r * i / n, math.sin(q) * r * i / n, z + .006 * math.sin(i * 2.4 + q * 3))))
            us.append(.5 + .5 * math.cos(q) * i / n)
            vs.append(clamp(.45 + .30 * math.sin(i * 1.9 + q * 2) + .1 * i / n))
    faces = [(0, 1 + j, 1 + (j + 1) % sides) for j in range(sides)] + [(1 + (i - 1) * sides + j, 1 + i * sides + j, 1 + i * sides + (j + 1) % sides, 1 + (i - 1) * sides + (j + 1) % sides) for i in range(1, n) for j in range(sides)]
    k.mesh(ps, faces, 'water', us, vs, closed=False)


def fall(k, pts, thick):
    k.limb(pts, [thick * .6, thick, thick * .9, thick * 1.15], 'foam', sides=6, steps=11, light=(.45, .98), bump=lambda f, q: 1 + .2 * math.sin(f * 24 + q))


def planter(k, r=.24, h=.30):
    k.turned([(r * .70, -.01), (r * .94, h * .78), (r * 1.12, h * .80), (r * 1.14, h), (r * .98, h), (r * .92, h * .88)], 'terracotta', sides=22, light=(.15, .95), crisp=50, caps=False)
    k.pool((0, 0, h * .90), r * .95, 'earth', sides=18, light=(.05, .4))


def clipped(k, at, size, n=None, leaf=.046):
    """A tightly clipped form of box leaves."""
    c, d = V(at), V(size)
    n = n or int(2300 * (d.x * d.y + d.x * d.z + d.y * d.z) * .8)
    k.ball(c, (d.x * .98, d.y * .98, d.z * .98), 'leaf_green', detail=2, light=(.05, .55))
    items = []
    for i in range(n):
        z = 1 - 2 * (i + .5) / n
        a, r = i * 137.5, math.sqrt(1 - z * z)
        m = V((math.cos(math.radians(a)) * r, math.sin(math.radians(a)) * r, z))
        p = c + V((m.x * d.x, m.y * d.y, m.z * d.z))
        g = V((k.rng.gauss(0, 1), k.rng.gauss(0, 1), k.rng.gauss(0, 1)))
        items.append((p - m * .012, (g - m * g.dot(m)).normalized() + m * .28, m, leaf * k.rng.uniform(.8, 1.3), leaf * .66, ('leaf_green', 'leaf_deep', 'leaf_green')[i % 3], clamp(.42 + .34 * m.z + k.rng.uniform(-.12, .14)), (m + UP * .1).normalized()))
    k.leaves(items, blend=.7, flutter=.2)


def box_leaves(k, p, normal, size):
    """A few paired tips along a clipped edge."""
    across = normal.cross(UP)
    across = across.normalized() if across.length > .05 else V((1, 0, 0))
    down = across.cross(normal)
    k.leaves([(p - normal * size * .11, across * j + down * .64 + normal * .5, normal,
               size * (1 if j == 1 else .82), size * .64, 'leaf_green', .68 + .13 * normal.z, normal)
              for j in (-1, 1)], blend=.56)


def trimmed(k, at, size, n=None):
    """In the three-pot group keep the small forms as clean rounded volumes."""
    c = V(at)
    ps, _ = k.ball(c, size, 'leaf_green', detail=2, rough=.05, light=(.08, .86))
    if n is not None or min(size) < .12:
        return
    for p in ps[::5]:
        normal = (p - c).normalized()
        if normal.z > -.42 and normal.y > -.72:
            box_leaves(k, p, normal, min(size) * .35)


def topiary_ball(k, foliage=clipped):
    planter(k)
    k.limb([(0, 0, .25), (.01, 0, .72)], [.034, .028], 'bark', sides=7, bark=.08)
    foliage(k, (0, 0, .88), (.27, .27, .26))
    foliage(k, (0, 0, .33), (.17, .17, .09))


def topiary_spiral(k):
    planter(k)
    k.limb([(0, 0, .25), (0, 0, 1.23)], [.034, .018], 'bark', sides=7, steps=4, bark=.06)
    k.limb([(0, 0, .32), polar(.18, 8, .47)], [.024, .015], 'bark', sides=6)
    # A single continuous coil, rounded at each end and narrower near the tip.
    segments, sides = 48, 10
    ps, us, vs = [], [], []
    for i in range(segments + 1):
        t = i / segments
        a = -25 + 930 * t
        out = polar(1, a)
        r = .207 - .181 * t
        c = out * r + UP * (.44 + .995 * t)
        tangent = (polar(r * math.radians(930), a + 90, .995) - out * .164).normalized()
        side = tangent.cross(out).normalized()
        edge = side.cross(tangent)
        w = (.116 - .067 * t) * min(1, .32 + .4 * i, .15 + .43 * (segments - i))
        for j in range(sides):
            q = TAU * j / sides
            n = edge * math.cos(q) + side * math.sin(q)
            p = c + n * w * (1 + .045 * math.sin(i * 1.4 + 3 * q))
            ps.append(p)
            us.append(t * 6 + math.cos(q) * .42)
            vs.append(.45 + .37 * n.z + .08 * t + .06 * math.sin(i + q))
            if i % 3 == 1 and j == (9 if i % 2 else 0):
                box_leaves(k, p, n, .081 - .035 * t)
    faces = rings(segments + 1, sides)
    faces.extend((tuple(reversed(range(sides))), tuple(range(segments * sides, len(ps)))))
    k.mesh(ps, faces, 'leaf_green', us, vs)
    k.separate_flat_uvs()


def topiary_rabbit(k, *, compact=False):
    foliage = trimmed if compact else clipped
    planter(k)
    foliage(k, (0, .02, .52), (.235, .22, .25))
    foliage(k, (0, -.06, .86), (.165, .165, .150))
    for s in (-1, 1):
        with k.at((s * .075, -.03, 1.00), (6, s * 9, 0)):
            foliage(k, (0, 0, .13), (.058 if compact else .050, .040, .185), n=110)
        foliage(k, (s * .12, -.18, .36), (.085, .11, .070), n=90)
        foliage(k, (s * .10, -.19, .58), (.055, .06, .085), n=60)
        k.ball((s * .068, -.205, .90), .025 if compact else .017, 'dark', detail=1)
    foliage(k, (0, .245, .42), (.085, .075, .08), n=70)
    k.ball((0, -.235, .850), .029 if compact else .018, 'petal_pink', detail=1)


@model('topiary_set')
def topiary_set(k):
    with k.at((-.70, .10, 0)):
        topiary_ball(k, trimmed)
    topiary_spiral(k)
    with k.at((.70, .06, 0)):
        topiary_rabbit(k, compact=True)
    k.separate_flat_uvs()


MODELS['topiary_ball'], MODELS['topiary_spiral'], MODELS['topiary_rabbit'] = topiary_ball, topiary_spiral, topiary_rabbit


@model('flower_urn')
def flower_urn(k):
    k.block((0, 0, .04), (.66, .66, .12), 'marble', bevel=.02)
    k.block((0, 0, .25), (.54, .54, .32), 'marble_warm', bevel=.016)
    for i in range(4):
        with k.at(rot=(0, 0, i * 90)):
            k.block((0, -.275, .25), (.36, .02, .20), 'marble', bevel=.008)
    k.block((0, 0, .435), (.64, .64, .07), 'marble', bevel=.018)
    k.turned([(.20, .46), (.21, .49), (.10, .54), (.075, .60), (.12, .64), (.27, .72),
              (.34, .86), (.33, .95), (.42, 1.01), (.39, 1.05), (.31, 1.02)],
             'marble', sides=18, light=(.25, .98), crisp=60, caps=False)
    for s in (-1, 1):
        k.limb([(s * .31, 0, .80), (s * .46, 0, .84), (s * .47, 0, .95), (s * .35, 0, .98)],
               .029, 'marble', sides=6, steps=7, caps=(False, False))

    # Layer a central bloom and two whorls over a single mound of greenery.
    k.sway = lambda p: .5 * step(1.0, 1.5, p.z)
    k.ball((0, 0, 1.16), (.49, .49, .35), 'leaf_green', rough=.06)
    items = []
    for i in range(9):
        a = 40 * i + 6
        k.ball(polar(.34, a, 1.17), (.22, .22, .17), ('leaf_deep', 'leaf_green')[i % 2], detail=1)
        for j in (-1, 1):
            items.append((polar(.32, a, 1.26), polar(1, a + 16 * j, -.28 + .30 * j),
                          UP, .31, .215, 'leaf_green', k.rng.uniform(.40, .75), UP))
    def blossom(p, size, tint, normal):
        k.limb([p - normal.normalized() * .16, p], [.028, .018], 'vine', sides=5, caps=(False, True))
        k.flower(p, size, tint, face=normal, petals=6)

    blossom(V((0, 0, 1.53)), .19, 'petal_pink', UP)
    for count, offset, radius, z, rise, size in ((5, 18, .295, 1.44, 1.25, .165), (8, 44, .492, 1.285, .57, .14)):
        for i in range(count):
            a = offset + i * 360 / count
            tint = ('petal_white', 'petal_pink', 'petal_violet', 'petal_pink')[i % 4]
            blossom(polar(radius, a, z), size, tint, polar(1, a, rise))
    k.leaves(items, blend=.5)
    k.sway = None
    stem = k.limb([(.20, -.28, 1.15), (.31, -.36, .93), (.26, -.37, .69),
                   (.30, -.36, .45), (.24, -.35, .20)], [.018, .010], 'vine', sides=5, steps=9)
    front = V((.36, -1, .20))
    k.leaves([(p, V((.95 * (-1) ** i, -.36, -.76)), front, .18, .14,
               ('leaf_green', 'leaf_ivy')[i % 2], .65, front) for i, p in enumerate(stem)], blend=.5)
    k.separate_flat_uvs()


@model('garden_statue')
def garden_statue(k):
    k.block((0, 0, .05), (.86, .86, .15), 'marble', bevel=.02)
    k.block((0, 0, .32), (.68, .68, .42), 'marble_warm', bevel=.016)
    for i in range(4):
        with k.at(rot=(0, 0, i * 90)):
            k.block((0, -.345, .32), (.46, .025, .26), 'marble', bevel=.01)
    k.block((0, 0, .56), (.80, .80, .08), 'marble', bevel=.02)
    M = 'marble'
    with k.at((0, 0, .60)):
        # A robed figure lifting the sun. Deep folds fall from the belt.
        deep = lambda i, q: 1 + (.085 * math.sin(q * 11 + .5 * math.sin(i)) * (1 - i / 7) + .04 * math.sin(q * 5 + 1)) * (i < 6)
        k.turned([(.285, 0), (.27, .05), (.235, .25), (.205, .45), (.185, .60), (.150, .72), (.150, .755)], M, sides=66, light=(.15, .92), bump=deep, caps=True)
        k.ring((0, 0, .745), .150, .022, 'gold', count=24, sides=6)
        k.turned([(.150, .74), (.172, .84), (.185, .94), (.178, 1.02), (.125, 1.085), (.062, 1.12), (.055, 1.18)], M, sides=44, light=(.25, .95), bump=lambda i, q: (1 + .045 * math.sin(q * 9 + i) * (i < 4)) * (1 - .16 * abs(math.sin(q)) ** 2), caps=True)
        k.limb([(-.15, -.05, 1.08), (-.02, -.17, .98), (.12, -.15, .84), (.17, -.02, .74)], [.05, .055, .05, .035], M, sides=9, steps=14, light=(.3, .98), bump=lambda f, q: 1 + .14 * math.sin(q * 4))     # sash
        k.ball((0, -.005, 1.265), (.088, .098, .115), M, detail=3, light=(.35, .95))
        k.limb([(0, -.095, 1.275), (0, -.118, 1.245)], [.010, .017], M, sides=5, light=(.5, .98))
        k.ball((0, .025, 1.305), (.104, .108, .102), 'marble_shade', detail=3, rough=.12, light=(.35, .95))
        k.ball((0, .135, 1.33), (.055, .058, .055), 'marble_shade', rough=.12, light=(.35, .95))
        k.ring((0, .0, 1.335), .101, .014, 'gold', rot=(-14, 0, 0), count=20, sides=5)
        k.limb([(.155, 0, 1.035), (.27, -.02, 1.12), (.33, -.05, 1.24), (.315, -.07, 1.40), (.30, -.08, 1.50)], [.064, .054, .047, .038, .030], M, sides=10, steps=14, light=(.35, .98))
        k.limb([(.150, 0, 1.05), (.24, .02, 1.02), (.27, .03, .86), (.26, .03, .72)], [.07, .075, .055, .02], M, sides=9, steps=11, light=(.3, .95), bump=lambda f, q: 1 + .12 * math.sin(q * 4))
        k.ball((.30, -.08, 1.535), (.042, .045, .035), M, detail=2, light=(.4, .98))
        k.ball((.30, -.08, 1.645), .098, 'gold', detail=3)
        for i in range(12):
            a = i * 30
            k.limb([V((.30, -.08, 1.645)) + V((math.cos(math.radians(a)), 0, math.sin(math.radians(a)))) * .09, V((.30, -.08, 1.645)) + V((math.cos(math.radians(a)), 0, math.sin(math.radians(a)))) * (.175 if i % 2 else .145)], [.022, .003], 'gold', sides=5)
        k.limb([(-.155, 0, 1.035), (-.25, -.01, .90), (-.26, -.07, .76), (-.17, -.17, .70)], [.064, .055, .046, .034], M, sides=10, steps=14, light=(.3, .95))
        k.ball((-.150, -.185, .695), (.042, .035, .030), M, detail=2, light=(.4, .98))
        for s in (-1, 1):
            k.ball((s * .08, -.26, .02), (.045, .08, .032), M, detail=2, light=(.35, .95))


@model('triumphal_arch')
def triumphal_arch(k):
    W, D, R, S = 2.70, .84, .56, 1.22       # wide, deep, the opening's half width, where it springs
    H = S + R + .22
    for s in (-1, 1):
        x = s * (W / 2 + R) / 2
        w = W / 2 - R
        k.block((x, 0, .10), (w + .16, D + .16, .28), 'marble', bevel=.025, wear=.004)
        k.block((x, 0, S / 2 + .16), (w, D, S - .10), 'marble_warm', bevel=.018, wear=.004, cuts=2)
        k.block((x, 0, S + .035), (w + .10, D + .10, .09), 'marble', bevel=.018)
        for y in (-1, 1):       # half columns before each pier
            with k.at((x + s * .06, y * (D / 2 + .04), .24)):
                k.turned([(.17, 0), (.175, .03), (.145, .06), (.155, .085), (.125, .11)], 'marble', sides=18, light=(.35, .95), crisp=70, caps=False)
                shaft(k, .122, .104, .10, H - .46, flutes=12, rows=3)
                k.turned([(.105, H - .47), (.125, H - .45), (.11, H - .43), (.165, H - .35)], 'marble', sides=18, light=(.35, .95), crisp=70, caps=False)
                k.block((0, 0, H - .325), (.35, .35, .06), 'marble', bevel=.01)
    n = 16                      # the wall over the arch
    for y, turn in ((-D / 2, 1), (D / 2, -1)):
        ps = []
        for i in range(n + 1):
            a = math.pi * i / n
            c = V((-R * math.cos(a), y, S + .08 + R * math.sin(a)))
            ps += [c, V((c.x if 0 < i < n else c.x, y, H))]
        f = [(2 * i, 2 * i + 2, 2 * i + 3, 2 * i + 1)[::turn] for i in range(n)]
        k.mesh(ps, f, 'marble_warm', [p.x for p in ps], [.45 + .25 * (p.z - S) for p in ps], closed=False, shade='flat')
        for s in (-1, 1):
            x0, x1 = sorted((s * R, s * W / 2))
            k.mesh([(x0, y, S + .06), (x1, y, S + .06), (x1, y, H), (x0, y, H)], [(0, 1, 2, 3)[::turn]], 'marble_warm', [x0, x1, x1, x0], [.55, .55, .8, .8], closed=False, shade='flat')
    for s in (-1, 1):
        q = [(s * W / 2, -D / 2, S + .06), (s * W / 2, D / 2, S + .06), (s * W / 2, D / 2, H), (s * W / 2, -D / 2, H)]
        k.mesh(q, [(0, 1, 2, 3)[::s]], 'marble_warm', [0, .8, .8, 0], [.5, .5, .8, .8], closed=False, shade='flat')
    ps = [V((-R * math.cos(math.pi * i / n), y, S + .08 + R * math.sin(math.pi * i / n))) for i in range(n + 1) for y in (-D / 2, 0, D / 2)]
    k.mesh(ps, [(3 * i + j, 3 * i + j + 1, 3 * i + j + 4, 3 * i + j + 3) for i in range(n) for j in range(2)], 'marble_shade', [.12 * (i // 3) for i in range(len(ps))], [.35 + .2 * math.sin(i // 3) * .5 for i in range(len(ps))], closed=False)
    m = 13
    for y in (-1, 1):
        for i in range(m):
            a = 180 * (i + .5) / m
            c = V((math.cos(math.radians(a)) * (R + .09), y * (D / 2 + .015), S + .08 + math.sin(math.radians(a)) * (R + .09)))
            key = i == m // 2
            k.block(c, (.25 if key else .19, .11 if key else .07, math.pi * (R + .09) / m * .96), 'marble', rot=(0, -a, 0), bevel=.010)
        with k.at((0, y * (D / 2 + .09), S + R + .22), (0, 0, 0 if y < 0 else 180)):
            k.block((0, 0, 0), (.17, .07, .24), 'gold', bevel=.02)
    for z, w, d, h, c in ((H + .04, W + .10, D + .10, .12, 'marble'), (H + .15, W + .02, D + .02, .14, 'marble_warm'), (H + .26, W + .26, D + .26, .10, 'marble'), (H + .53, W - .10, D - .10, .46, 'marble_warm'), (H + .79, W + .06, D + .06, .09, 'marble')):
        k.block((0, 0, z), (w, d, h), c, bevel=.018, wear=.004, cuts=4)
    for x in (-1.06, -.80, .80, 1.06):
        k.block((x, -(D / 2 - .04), H + .53), (.16, .06, .34), 'marble', bevel=.012)
    k.block((0, -(D / 2 - .045), H + .53), (1.20, .05, .32), 'marble', bevel=.012)
    for i in range(3):
        k.block((0, -(D / 2 - .015), H + .62 - .09 * i), ((.94, .80, .90)[i], .02, .030), 'marble_shade', bevel=.004, light=(.1, .6))
    for i in range(27):
        k.block((-1.35 + .1038 * i, -(D / 2 + .075), H + .20), (.055, .05, .05), 'marble', bevel=.005)


def baluster(k, x, z0=.15, z1=.60):
    with k.at((x, 0, z0)):
        h = z1 - z0
        k.block((0, 0, .018), (.115, .115, .04), 'marble', bevel=.008)
        k.turned([(.036, .035), (.048, .06), (.036, .085), (.056, h * .34), (.062, h * .44), (.044, h * .62), (.026, h * .78), (.040, h * .84), (.030, h * .89), (.046, h)], 'marble', sides=12, light=(.3, .95), caps=False)


@model('balustrade')
def balustrade(k):
    for x in (-.93, .93):
        k.block((x, 0, .05), (.30, .30, .14), 'marble', bevel=.015)
        k.block((x, 0, .38), (.23, .23, .56), 'marble_warm', bevel=.014)
        k.block((x, -.118, .38), (.14, .02, .38), 'marble', bevel=.006)
        k.block((x, 0, .69), (.31, .31, .08), 'marble', bevel=.018)
        with k.at((x, 0, 0)):
            k.turned([(.07, .72), (.05, .755), (.10, .80), (.13, .88), (.11, .96), (.05, 1.01), (.003, 1.02)], 'marble', sides=18, light=(.35, .98), caps=False)
    k.block((0, 0, .09), (1.66, .20, .13), 'marble', bevel=.014, cuts=4)
    k.block((0, 0, .635), (1.66, .22, .09), 'marble', bevel=.022, cuts=4)
    for i in range(9):
        baluster(k, -.68 + .17 * i)


@model('bench')
def bench(k):
    for x in (-.42, .42):
        k.block((x, 0, .03), (.20, .40, .08), 'marble', bevel=.014)
        k.block((x, 0, .19), (.13, .28, .28), 'marble_warm', bevel=.02)
        for y in (-1, 1):
            pts = [V((x, y * .15, .19)) + V((0, y * math.cos(q), math.sin(q))) * .065 * (1 - q / 12) for q in [i * .6 - 1.2 for i in range(14)]]
            k.limb(pts, [.020, .018, .012], 'marble', sides=6, steps=18, light=(.4, .98))
    k.block((0, 0, .365), (1.24, .46, .085), 'marble', bevel=.025, cuts=4, light=(.35, .98))
