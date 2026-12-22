"""Beach: palms, painted boards and what the tide brings in."""
import math

from .kit import TAU, UP, V, clamp, fold, lumps, polar, rings, spline, step
from .parts import Hull, boards, door, palm, registry, roof, window

MODELS, model = registry()


@model('curved_palm')
def curved_palm(k):
    palm(k, [(0, 0, -.05), (.10, 0, .7), (.46, 0, 1.45), (1.05, 0, 2.05)], .12, 1.35, fronds=13, fruit='coconut')


@model('palm_thicket')
def palm_thicket(k):
    palm(k, [(0, 0, -.05), (-.02, .04, .9), (.06, .08, 1.7), (.02, .12, 2.45)], .12, 1.22, fronds=13, fruit='coconut')
    palm(k, [(-.16, -.02, -.05), (-.34, -.06, .5), (-.66, -.10, .95), (-1.0, -.14, 1.30)], .10, 1.0, fronds=11, fruit='coconut', dead=1)
    palm(k, [(.16, -.04, -.05), (.30, -.12, .45), (.58, -.22, .85), (.90, -.32, 1.10)], .10, .95, fronds=11, dead=1)


@model('young_palm')
def young_palm(k):
    palm(k, [(0, 0, -.05), (.02, 0, .35), (.06, 0, .75)], .105, 1.0, fronds=12, dead=0)


@model('hut')
def beach_hut(k):
    F = .34     # the floor, on stilts
    X, Y, H, R = .62, .58, .98, .74      # half width, half depth, wall, roof rise; its gable faces front
    for x in (-X, 0, X):
        for y in (-Y - .34, -Y + .10, Y - .04):
            k.limb([(x, y, -.05), (x, y, F)], .052, 'bark_grey', sides=8, bark=.05)
    for i in range(12):
        y = -Y - .40 + (2 * Y + .46) * (i + .5) / 12
        k.block((0, y, F), (2 * X + .22, (2 * Y + .46) / 12 * .94, .05), 'plank_pale', bevel=.01, wear=.006)
    paint = lambda i: ('paint_teal', 'paint_white')[i % 2]
    wall = lambda length, top: [k.block((length * ((i + .5) / n - .5), 0, top(length * ((i + .5) / n - .5)) / 2), (length / n * .97, .05, top(length * ((i + .5) / n - .5))), paint(i), grain=2, bevel=.012, wear=.004, light=(.25, .95)) for n in [round(length / .155)] for i in range(n)]
    peak = lambda x: H + R * (1 - abs(x) / X) - .03
    for y, turn in ((-Y, 0), (Y, 180)):
        with k.at((0, y, F), (0, 0, turn)):
            wall(2 * X, peak)
    for x, turn in ((X, 90), (-X, -90)):
        with k.at((x, 0, F), (0, 0, turn)):
            wall(2 * Y, lambda x: H)
        window(k, (x * 1.05, .02, F + .56), .28, .28, rot=turn, frame='paint_white', shutters='paint_yellow')
    with k.at((0, .02, F + H), (0, 0, 90)):
        roof(k, (0, 0, 0), (2 * Y, 2 * X, R), 'plank', 'paint_red', over=.16, ends=.15, wide=.15)
    door(k, (0, -Y - .035, F + .02), .34, .70, 'paint_yellow', arch=False, frame='paint_white')
    with k.at((0, -Y - .055, F + H + .22), (90, 0, 0)):     # a lifebelt over the door
        for i in range(8):
            k.ring((0, 0, 0), .115, .034, ('paint_red', 'paint_white')[i % 2], arc=(i * 45, i * 45 + 45.5), count=5, sides=8, light=(.3, .95))
    for i in range(3):
        k.block((0, -Y - .50 - .14 * i, F - .08 - .11 * i), (.48, .15, .04), 'plank', bevel=.01)
    for x in (-.22, .22):
        k.beam((x, -Y - .38, F - .04), (x, -Y - .86, -.02), .05, 'plank')
    for x in (-X - .06, X + .06):
        k.beam((x, -Y - .36, F), (x, -Y - .36, F + .42), .05, 'paint_white')
        k.beam((x, -Y - .38, F + .42), (x, -Y + .02, F + .42), .045, 'paint_white')
        k.beam((x, -Y - .38, F + .22), (x, -Y + .02, F + .22), .035, 'paint_white')
    with k.at((.46, -Y - .12, F + .02), (-9, 0, 4)):        # a surfboard leans by the door
        surfboard(k, .92)


def surfboard(k, high, swatch='paint_yellow', stripe='paint_red'):
    n, ps, us, vs = 14, [], [], []
    for i in range(n + 1):
        t = i / n
        w = .135 * max(0, math.sin(math.pi * (.04 + .93 * t))) ** .55
        for a, b, v in ((-1, 0, .45), (-.5, -.022, .8), (.5, -.022, .8), (1, 0, .45), (.5, .018, .2), (-.5, .018, .2)):
            ps.append(V((a * w, b - .04 * (2 * t - 1) ** 4, high * t)))
            us.append(t * 1.5)
            vs.append(v)
    k.mesh(ps, rings(n + 1, 6) + [tuple(range(6)), tuple(n * 6 + j for j in range(6))], swatch, us, vs, shade='auto')
    k.limb([(0, -.018 - .04 * (2 * t - 1) ** 4, high * t) for t in (.06, .25, .5, .75, .94)], .012, stripe, sides=5, light=(.4, .9))


@model('surfboards')
def surfboards(k):
    for x, h, c, s, r in ((-.32, 1.45, 'paint_yellow', 'paint_red', -5), (0, 1.6, 'paint_teal', 'paint_white', 1), (.32, 1.38, 'paint_white', 'paint_blue', 6)):
        with k.at((x, .0, -.04), (-7, r, 0)):
            surfboard(k, h, c, s)
    for x in (-.52, .52):
        k.beam((x, .11, -.05), (x, .13, .86), .06, 'plank_pale')
    k.beam((-.60, .10, .76), (.60, .10, .76), .05, 'plank_pale')
    k.beam((-.60, .09, .34), (.60, .09, .34), .05, 'plank_pale')


def oar(k, a, b):
    a, b = V(a), V(b)
    k.limb([a, b], [.017, .020], 'plank_pale', sides=7)
    d = (b - a).normalized()
    side = d.cross(UP).normalized()
    ps = [b - d * .03 + side * .03, b + d * .10 + side * .065, b + d * .34 + side * .060, b + d * .38, b + d * .34 - side * .060, b + d * .10 - side * .065, b - d * .03 - side * .03]
    n = side.cross(d).normalized() * .012
    m = len(ps)
    k.mesh([p + n for p in ps] + [p - n for p in ps], [tuple(range(m)), tuple(range(m, 2 * m))] + [(i, (i + 1) % m, m + (i + 1) % m, m + i) for i in range(m)], 'plank_pale', [.1 * i for i in range(m)] * 2, [.75] * m + [.35] * m, shade='flat')


@model('rowing_boat')
def rowing_boat(k):
    with k.at((0, 0, .03), (5, 0, 0)):
        h = Hull(1.95, .82, .42, stern=.70, rise=.42, sheer=.34)
        h.build(k, ('paint_white', 'paint_white', 'paint_white', 'paint_white', 'paint_red'), strakes=5, rail='paint_red', keel='plank_dark', ns=18)
        for i in range(4):      # the stern board
            z = .16 + .10 * i
            k.block((-.915 - .010 * i, 0, z), (.045, .56 * (.60 + .13 * i), .098), 'paint_white', bevel=.01)
        k.block((-.93, 0, .53), (.055, .62, .04), 'paint_red', bevel=.012)
        for i in range(5):
            k.block((-.06, -.16 + .08 * i, .11), (1.35, .074, .025), 'plank', bevel=.006)
        for x, w in ((-.62, .66), (-.05, .78), (.48, .60)):
            k.block((x, 0, .32), (.19, w, .04), 'plank_pale', bevel=.012)
        oar(k, (.62, -.10, .38), (-.55, -.20, .38))
        oar(k, (.58, .14, .38), (-.62, .10, .38))
        k.rope([(.96, 0, .52), (1.06, -.10, .30), (1.02, -.22, .04), (.86, -.36, -.0), (1.04, -.46, .0)], .015)


@model('lighthouse')
def lighthouse(k):
    k.turned([(.66, -.05), (.64, .16), (.58, .22)], 'stone', sides=26, light=(.1, .9))
    for i in range(12):
        a = i * 30
        k.rock(polar(.62, a, .10), (.26, .36, .30), ('stone', 'stone_dark', 'stone_blue')[i % 3], rot=a, detail=2, chunky=.42, planes=5)
    r = lambda z: .52 - .20 * (z / 2.2) ** .85
    bands = [.18, .58, .98, 1.38, 1.78, 2.12]
    for i, (a, b) in enumerate(zip(bands, bands[1:])):
        m = 4
        k.turned([(r(a + (b - a) * j / m), a + (b - a) * j / m) for j in range(m + 1)], ('paint_red', 'paint_white')[i % 2], sides=28, light=(.25, .9), climb=.3, caps=False, wobble=.012)
        k.ring((0, 0, a + .01), r(a) + .004, .014, ('paint_red', 'paint_white')[i % 2], count=28, sides=5)
    T = 2.12
    k.turned([(.32, T - .05), (.36, T), (.47, T + .06), (.47, T + .10), (.28, T + .10)], 'plank_dark', sides=24, light=(.1, .8))
    for i in range(12):
        k.beam(polar(.44, i * 30, T + .08), polar(.44, i * 30, T + .30), .022, 'iron', bevel=.003)
    for z in (.20, .31):
        k.ring((0, 0, T + z), .44, .013, 'iron', count=28, sides=5)
    k.turned([(.22, T + .10), (.22, T + .46)], 'glow_lamp', sides=16, light=(.55, .95), caps=False)
    for i in range(8):
        k.beam(polar(.232, i * 45, T + .09), polar(.232, i * 45, T + .47), .026, 'paint_white', bevel=.003)
    k.ring((0, 0, T + .28), .232, .012, 'paint_white', count=20, sides=5)
    k.turned([(.32, T + .45), (.31, T + .49), (.24, T + .60), (.13, T + .72), (.05, T + .78), (.03, T + .90)], 'paint_red', sides=20, light=(.2, .95), crisp=60)
    k.ball((0, 0, T + .93), .042, 'gold')
    door(k, (0, -.555, .16), .28, .54, 'plank_dark', frame='stone_warm')
    k.block((0, -.72, .06), (.46, .28, .14), 'stone', bevel=.025, wear=.02)
    for a, z in ((270, 1.18), (0, .92), (180, 1.02), (90, 1.4), (315, 1.72)):
        window(k, polar(r(z) + .005, a, z), .13, .17, rot=a + 90, frame='stone_warm')


@model('giant_conch')
def giant_conch(k):
    # The body lies along X, its spire to +X. Each whorl steps out from the last.
    line = [(-.80, .035), (-.74, .06), (-.60, .10), (-.42, .19), (-.22, .30), (-.02, .385), (.12, .43), (.20, .455), (.25, .40), (.29, .30), (.36, .315), (.42, .30), (.45, .215), (.51, .225), (.56, .205), (.585, .135), (.635, .145), (.67, .125), (.69, .075), (.74, .078), (.80, .012)]
    knobs = {6: (.10, 9), 7: (.24, 9), 8: (.10, 9), 10: (.10, 10), 11: (.12, 10), 13: (.10, 10), 14: (.10, 10)}
    m, ps, us, vs = 54, [], [], []
    drop = .43
    for i, (x, r) in enumerate(line):
        for j in range(m):
            q = j * TAU / m
            deep, n = knobs.get(i, (0, 1))
            s = 1 + deep * max(0, math.cos(q * n + i * .35)) ** 2.5 + .012 * math.sin(q * 17 + i)
            ps.append(V((x + .035 * math.sin(q + 1) * (r / .4), math.cos(q) * r * s, drop + math.sin(q) * r * s)))
            us.append(x * 1.6 + q / TAU * 2)
            vs.append(clamp(.34 + .30 * math.sin(q) + .22 * math.sin(q * 3 + x * 9) + 3.6 * deep * (s - 1)))
    k.mesh(ps, rings(len(line), m) + [tuple(range(m))], 'shell', us, vs)
    # The lip opens toward the front: pink within, cream outside.
    n, w = 22, 9
    top, us, vs = [], [], []
    for i in range(n + 1):
        u = i / n
        x = -.74 + .98 * u
        for (x0, r0), (x1, r1) in zip(line, line[1:]):
            if x0 <= x <= x1:
                r = r0 + (r1 - r0) * (x - x0) / (x1 - x0)
                break
        flare = .50 * math.sin(math.pi * min(1, .10 + .86 * u)) ** .75 + .04
        a = math.radians(158)
        root = V((x, math.cos(a) * r * .96, drop + math.sin(a) * r * .96))
        for j in range(w + 1):
            t = j / w
            edge = 1 + (.07 * math.sin(u * 24) * t)
            top.append(root + V((.10 * t * (u - .35), -flare * edge * t, -.17 * math.sin(t * 2.2) * (r / .4) + .30 * flare * t ** 2.4)))
            us.append(u * 3 + .1 * t)
            vs.append(clamp(.12 + .95 * t ** .7))
    c = w + 1
    f = [(i * c + j, (i + 1) * c + j, (i + 1) * c + j + 1, i * c + j + 1) for i in range(n) for j in range(w)]
    a, b, d = (top[q] for q in f[n * w // 2][:3])
    if (b - a).cross(d - a).z < 0:
        f = [q[::-1] for q in f]
    k.mesh(top, f, 'petal_pink', us, vs, closed=False)
    under = [p - UP * (.035 + .02 * math.sin(q % c)) for q, p in enumerate(top)]
    k.mesh(under, [q[::-1] for q in f], 'shell_cream', us, [.55 * v + .1 for v in vs], closed=False)
    rim = [top[i * c + w] - UP * .014 for i in range(n + 1)]
    k.limb([top[0]] + rim + [top[n * c]], [.02] + [.030] * 6 + [.02], 'shell_cream', sides=7, steps=44, light=(.4, .98))


def gull(k, at, turn=0, size=1.0):
    with k.at(at, (0, 0, turn), size):
        for s in (-1, 1):
            k.limb([(s * .025, .01, 0), (s * .025, 0, .07)], .008, 'pumpkin', sides=5)
        k.limb([(0, .17, .12), (0, .06, .13), (0, -.06, .15), (0, -.10, .22), (0, -.13, .245)], [.018, .070, .072, .042, .036], 'petal_white', sides=10, steps=12, light=(.35, .98))
        for s in (-1, 1):
            k.leaves([(V((s * .055, -.04 + .03 * i, .175 - .008 * i)), V((s * .05, 1, -.10 - .05 * i)), V((s, 0, .8)), .20, .07, 'stone_blue', .75 - .06 * i, V((s, 0, 1))) for i in range(3)], blend=.4)
            k.ball((s * .026, -.145, .255), .007, 'dark', detail=1)
        k.limb([(0, -.155, .245), (0, -.215, .235)], [.014, .004], 'petal_yellow', sides=6)


@model('gull')
def one_gull(k):
    gull(k, (0, 0, 0), 20, 1.5)


@model('sea_stack')
def sea_stack(k):
    for x, y, z, w, d, h, c in ((0, 0, .40, 1.12, .98, 1.26, 'stone_warm'), (.05, .03, .98, .98, .88, 1.10, 'stone'), (-.03, 0, 1.50, .86, .76, .98, 'stone_warm'), (.06, .02, 1.92, .74, .66, .76, 'stone'),
                                (-.68, -.16, .28, .52, .48, .84, 'stone'), (.60, -.34, .16, .46, .42, .50, 'stone_warm'), (-.36, -.52, .10, .36, .32, .32, 'stone')):
        k.rock((x, y, z), (w, d, h), c, detail=4 if w > .7 else 3, chunky=.36, planes=9, rough=.15, bands=2.4)
    k.pillow((.06, .02, 2.21), (.56, .50), .10, 'grass')
    items = []
    for i in range(150):
        a, r = k.rng.uniform(0, 360), .26 * math.sqrt(k.rng.random())
        items.append((V((.06, .02, 2.26)) + polar(r, a), polar(.5, a, 1), polar(1, a, .5), k.rng.uniform(.10, .20), .028, 'grass', k.rng.uniform(.4, .9), UP))
    k.sway = lambda p: .35
    k.leaves(items)
    k.sway = None
    gull(k, (.12, -.06, 2.30), -30, 1.15)
    gull(k, (-.68, -.18, .68), 50, 1.0)


def span(k, *, planks='plank_pale', posts='bark_grey', crooked=0.0, high=.52, missing=()):
    """A walkway two tiles long; set end to end the pieces join."""
    n = 14
    for i in range(n):
        if i in missing:
            continue
        x = -1 + 2 * (i + .5) / n
        k.block((x, k.rng.uniform(-1, 1) * (.012 + .05 * crooked), high + k.rng.uniform(-1, 1) * .02 * crooked), (2 / n * .90, .92 + k.rng.uniform(-.03, .03), .055), planks if i % 3 or not crooked else 'plank_dark', rot=(k.rng.uniform(-1, 1) * 3 * crooked, k.rng.uniform(-1, 1) * 4 * crooked, k.rng.uniform(-1, 1) * (1 + 5 * crooked)), grain=1, bevel=.012, wear=.008)
    for y in (-.34, .34):
        k.beam((-1, y, high - .075), (1, y, high - .075), .085, 'plank_dark', wear=.006)
    for x in (-.62, .62):
        k.beam((x, -.52, high - .15), (x, .52, high - .15), .08, 'plank_dark', wear=.006)
        for y in (-.50, .50):
            lean = k.rng.uniform(-1, 1) * .10 * crooked
            top = high + .40 + k.rng.uniform(-1, 1) * .14 * crooked
            k.limb([(x - lean, y, -.05), (x + lean, y, top)], [.075, .066], posts, sides=10, steps=5, bark=.05, cut='endgrain')


@model('jetty')
def jetty(k):
    span(k)
    for y in (-.50, .50):
        for z, dip in ((.80, .10),):
            k.rope([(-1.0, y, z - .05), (-.80, y, z - .015), (-.62, y, z), (-.3, y, z - dip), (0, y, z - dip * 1.3), (.3, y, z - dip), (.62, y, z), (.80, y, z - .015), (1.0, y, z - .05)], .022)
        for x in (-.62, .62):
            for z in (.775, .80, .825):
                k.ring((x, y, z), .078, .017, 'rope', count=14, sides=5)


@model('jetty_end')
def jetty_end(k):
    span(k)
    for y in (-.36, -.10):
        k.beam((1.06, y, -.04), (1.03, y, .74), .045, 'plank')
    for i in range(4):
        k.beam((1.06, -.38, .10 + .15 * i), (1.06, -.08, .10 + .15 * i), .035, 'plank')
    from .snow import lamp
    k.beam((.62, .50, .86), (.62, .50, 1.40), .06, 'plank_dark')
    k.beam((.62, .54, 1.36), (.62, .20, 1.36), .05, 'plank_dark')
    lamp(k, (.62, .26, .97), .85)
    for i in range(3):      # a coil of rope
        k.ring((-.55, .22, .57 + .035 * i), .13 - .012 * i, .024, 'rope', count=20, sides=6)


def parasol(k, at, *, tilt=(0, 0), colors=('cloth_red', 'cloth_cream')):
    with k.at(at, (tilt[0], tilt[1], 0)):
        H, R, n = 1.42, .92, 10
        k.limb([(0, 0, -.08), (0, 0, H + .04)], .026, 'plank_pale', sides=8)
        for i in range(n):
            a0, a1, m = 360 * i / n, 360 * (i + 1) / n, 5
            ps, us, vs = [], [], []
            for r in range(m + 1):
                t = r / m
                for j in range(5):
                    f = j / 4
                    dip = .05 * math.sin(math.pi * f) * t
                    ps.append(polar(R * math.sin(t * 1.25) / math.sin(1.25) * (1 - .04 * math.sin(math.pi * f) * t), a0 + (a1 - a0) * f, H - .42 * (1 - math.cos(t * 1.25)) / (1 - math.cos(1.25)) - dip))
                    us.append(f * .5 + i * .3)
                    vs.append(clamp(.92 - .34 * t - .22 * math.sin(math.pi * f) * t))
            f = [(r * 5 + j, r * 5 + 5 + j, r * 5 + 6 + j, r * 5 + 1 + j) for r in range(m) for j in range(4)]
            k.mesh(ps, f, colors[i % 2], us, vs, closed=False)
            k.mesh([p - UP * .010 for p in ps], [q[::-1] for q in f], colors[i % 2], us, [v - .45 for v in vs], closed=False)
            edge = [polar(R * 1.004, a0 + (a1 - a0) * j / 4, H - .42 - .05 * math.sin(math.pi * j / 4) - (.0 if row == 0 else .055 + .045 * math.sin(math.pi * j / 4))) for row in (0, 1) for j in range(5)]
            f = [(j, j + 5, j + 6, j + 1) for j in range(4)]
            k.mesh(edge, f, colors[(i + 1) % 2], [j % 5 * .1 for j in range(10)], [.75] * 5 + [.5] * 5, closed=False)
            k.mesh([V((p.x * .99, p.y * .99, p.z)) for p in edge], [q[::-1] for q in f], colors[(i + 1) % 2], [j % 5 * .1 for j in range(10)], [.35] * 10, closed=False)
            k.beam((0, 0, H - .30), polar(R * .62, a0, H - .20), .010, 'iron', bevel=0)
        k.ball((0, 0, H + .05), .045, 'paint_white')


def towel(k, at, rot=0, colors=('cloth_blue', 'cloth_cream')):
    with k.at(at, (0, 0, rot)):
        n = 9
        for i in range(n):
            y0, y1 = -.62 + 1.24 * i / n, -.62 + 1.24 * (i + 1) / n
            z = lambda x, y: .016 + .014 * math.sin(x * 9 + y * 5) + .05 * max(0, y - .42) * 2
            m = 6
            ps = [V((-.29 + .58 * j / m, y, z(-.29 + .58 * j / m, y) - s)) for s in (0, .02) for y in (y0, y1) for j in range(m + 1)]
            w = m + 1
            f = [(j, j + 1, w + j + 1, w + j) for j in range(m)]
            f += [(0, w, 3 * w, 2 * w), (m, 2 * w + m, 3 * w + m, w + m)] + ([(j, 2 * w + j, 2 * w + j + 1, j + 1) for j in range(m)] if i == 0 else []) + ([(w + j, w + j + 1, 3 * w + j + 1, 3 * w + j) for j in range(m)] if i == n - 1 else [])
            k.mesh(ps, f, colors[i % 2], [p.x * 1.6 for p in ps], [clamp(.70 + 6 * (p.z - .02)) if q < 2 * w else .3 for q, p in enumerate(ps)], closed=False, shade='auto')


def beach_ball(k, at, r=.17):
    with k.at(V(at) + UP * r, (24, 16, 0)):
        cs = ('paint_red', 'paint_white', 'paint_yellow', 'paint_white', 'paint_blue', 'paint_white')
        n, m = 8, 24
        ps = [V((math.sin(math.pi * i / n) * math.cos(TAU * j / m) * r, math.sin(math.pi * i / n) * math.sin(TAU * j / m) * r, -math.cos(math.pi * i / n) * r)) for i in range(n + 1) for j in range(m)]
        faces = rings(n + 1, m)
        k.mesh(ps, faces, [cs[j // 4] for i in range(n) for j in range(m)], [j / m * 2 for i in range(n + 1) for j in range(m)], [.45 + .35 * i / n for i in range(n + 1) for j in range(m)])


@model('parasol_and_towel')
def parasol_and_towel(k):
    parasol(k, (-.10, .22, 0), tilt=(9, -7))
    towel(k, (.42, -.46, 0), 14)
    beach_ball(k, (-.52, -.52, -.01))


@model('parasol')
def one_parasol(k):
    parasol(k, (0, 0, 0), tilt=(6, 5), colors=('cloth_blue', 'cloth_cream'))


@model('towel')
def one_towel(k):
    towel(k, (0, 0, 0), 0, ('cloth_orange', 'cloth_cream'))


@model('ball')
def one_ball(k):
    beach_ball(k, (0, 0, -.01), .20)


@model('shipwreck_ribs')
def shipwreck_ribs(k):
    with k.at((0, 0, -.06), (9, 3, 0)):
        h = Hull(2.7, 1.25, .82, stern=.30, rise=.30, sheer=.35)
        keep = lambda s, t, side: (side > 0 and t < .62 and not (.05 < s < .22 and t > .35)) or (side < 0 and t < .30) or (side > 0 and s > .62 and t < .85)
        h.build(k, ('plank_dark', 'plank_grey'), strakes=6, keep=keep, ns=20)
        k.limb([h.at(-1 + 2 * i / 12, 0, 1) - UP * .02 for i in range(13)] + [h.at(1, t, 1) + V((.05, 0, 0)) for t in (.35, .7, 1.05, 1.35)], [.075] * 5 + [.06], 'bark_grey', sides=8, steps=30, bark=.06, cut='endgrain')
        for i in range(9):
            s = -.86 + .205 * i
            for side in (-1, 1):
                end = (1.16, .92, 1.10, .62, 1.18, .98, 1.12, .74, 1.10)[i] if side > 0 else (.60, 1.08, .84, 1.12, .50, 1.05, .70, 1.10, .88)[i]
                pts = [h.at(s, max(.0, end * j / 6), side, -.045) for j in range(7)]
                if end > 1:
                    pts[-1] = h.at(s, 1, side, -.045) + V((0, side * .02, (end - 1) * 1.6))
                k.limb(pts, [.055, .052, .046, .038], 'bark_grey', sides=7, steps=12, bark=.08, cut='endgrain', light=(.15, .92))
        k.beam((-.30, -.52, .42), (.28, .56, .52), .07, 'plank_grey', wear=.01)
