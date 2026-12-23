"""Highland: old stones, pines and heather on a windy hill."""
import math

from .kit import TAU, UP, V, clamp, polar, rings, step
from .parts import bough, conifer, door, gable, ivy, registry, roof, round_wall, trunk, window

MODELS, model = registry()
STONES = ('stone', 'stone', 'stone_dark', 'stone_blue')
PINES = ('pine_green', 'pine_blue')


@model('tall_pine')
def tall_pine(k):
    k.sway = k.tree(3.7, .8, .2)
    k.limb([(0, 0, -.03), (0, 0, .40), (.02, 0, 2.7), (0, 0, 3.39)],
           [.217, .126, .077, .025], 'bark_pine', sides=9, smooth=False, bark=.08)
    # Each skirt is a single volume. Split the ends of the boughs, leaving
    # increasingly large openings between the topmost tiers.
    for i in range(6):
        t = i / 5
        low = .28 + 2.67 * t
        pine_skirt(k, low, .99 - .68 * t, 1.15 - .40 * t, 10 - i, i)
    k.separate_flat_uvs()


def pine_skirt(k, low, radius, high, branches, tier):
    turn = k.rng.uniform(0, TAU)
    sides = branches * 4
    rows = ((.45, .01, .12), (1, -.09, .39), (.90, .04, .72),
            (.60, .28, .64), (.25, .68, .38), (.09, .91, .63))
    ps, us, vs, flutter = [], [], [], []
    for row, (r, z, tone) in enumerate(rows):
        for i in range(sides):
            a = turn + i * TAU / sides
            cleft = (.0, .16, .05, .32)[i % 4] + .055 * math.cos(3 * a) + .05 * math.sin(5 * a)
            shape = cleft * (.30, 1, .85, .52, .26, .12)[row]
            p = V((math.cos(a), math.sin(a), 0)) * (radius * r * (1 - shape))
            ps.append(p + UP * (low + high * (z + .75 * shape)))
            us.append(.63 * math.sin(2 * a + z) + turn)
            vs.append(tone + .15 * math.sin(a * 4) - .35 * shape + .05 * tier / 5)
            flutter.append(.11 * (1 - shape) if row in (1, 2) else .0)
    end = len(ps)
    ps.extend((UP * low, UP * (low + high)))
    us.extend((turn, turn + .12))
    vs.extend((.04, .88))
    flutter.extend((0, .11))
    faces = rings(len(rows), sides)
    colors = [PINES[(i + 1) // 4 % 3 == tier % 3] for i in range(sides)]
    cells = colors * (len(rows) - 1)
    for i in range(sides):
        j = (i + 1) % sides
        faces.extend(((i, end, j), (end - sides + i, end - sides + j, end + 1)))
        cells.extend((colors[i], colors[i]))
    k.mesh(ps, faces, cells, us, vs, extra=flutter)


@model('young_pine')
def young_pine(k):
    k.sway = k.tree(2.0, .8, .2)
    conifer(k, (0, 0, 0), 2.0, 1.15, PINES, tiers=7, boughs=9)


@model('wind_bent_pine')
def wind_bent_pine(k):
    k.sway = k.tree(2.6, .9, .3)
    path = trunk(k, [(0, 0, 0), (.06, 0, .55), (.38, .03, 1.15), (.95, 0, 1.65), (1.35, 0, 1.85)], [.20, .16, .12, .08, .04], 'bark_pine', roots=4, sides=9, compact=True)
    pads = ((.04, .04, 1.32, .76), (.82, -.04, 1.90, 1.25), (.87, .05, 2.34, .89))
    for i, (x, y, z, s) in enumerate(pads):
        root = min(path, key=lambda p: (p - V((x - .25, y, z - .3))).length)
        k.limb([root, root.lerp(V((x, y, z)), .55) - V((0, 0, .06)), (x, y, z)], [.06, .045, .02], 'bark_pine', sides=7, steps=5, bark=.08)
        # The pads stretch into the wind, with long tufted tips on the lee side.
        for dx, dy, dz, r in ((-.36, .02, .04, .49), (.06, -.20, 0, .64), (.56, .07, .04, .50), (.06, .14, .12, .56)):
            bough(k, (x + dx * s, y + dy * s, z + dz * s), (r * s, r * s * .76, r * s * .42),
                  PINES[i % 2], tips='pine_blue', lean=.30, sides=12)
    k.separate_flat_uvs()


@model('standing_stone')
def standing_stone(k):
    with k.at(rot=(3, 5, 0)):
        ps, fs = k.rock((0, 0, .88), (.66, .44, 2.15), 'stone', detail=4, planes=14, chunky=.55, rough=.10, top='moss', thick=.035, start=.62)
        hit = k.on(ps, fs)
        carve(k, hit, [[(.17 * (1 - i / 30) * math.cos(i * .55), 1.18 + .17 * (1 - i / 30) * math.sin(i * .55)) for i in range(29)]], 'stone_dark', .014, light=(.0, .25))
        for x, z, r in ((-.16, .62, .10), (.14, .42, .13), (-.05, .24, .16)):
            p, n = hit((x, -2, z), (0, 1, 0))
            k.ball(p, (r, .035, r * .8), 'moss', rough=.3, light=(.2, .9), hint=UP)


def carve(k, hit, strokes, swatch, thick, light=(.3, .9)):
    """Lines drawn on the front of a stone, as (x, z) points."""
    for line in strokes:
        pts = []
        for x, z in line:
            p, n = hit((x, -3, z), (0, 1, 0))
            if p is not None:
                pts.append(p + n * thick * .15)
        k.limb(pts, thick, swatch, sides=6, steps=len(pts), light=light, smooth=False)


@model('trilithon')
def trilithon(k):
    k.rock((-.62, 0, .86), (.52, .52, 1.98), 'stone', detail=4, planes=12, chunky=.45, rough=.09)
    k.rock((.62, .03, .86), (.56, .48, 1.98), 'stone_blue', detail=4, planes=12, chunky=.45, rough=.09)
    k.rock((0, .01, 1.97), (2.0, .62, .44), 'stone', detail=4, planes=12, chunky=.42, rough=.09, top='moss', thick=.05, start=.55)
    ivy(k, [(.78, -.24, .0), (.70, -.27, .7), (.80, -.27, 1.3), (.62, -.32, 1.85)], per=50)


@model('cairn')
def cairn(k):
    z = -.03
    for i, (w, h) in enumerate(((1.0, .36), (.80, .29), (.64, .28), (.47, .21), (.36, .20), (.22, .15))):
        k.rock((k.rng.uniform(-.05, .05), k.rng.uniform(-.05, .05), z + h / 2), (w, w * .86, h * 1.12), STONES[(i * 3) % 4], detail=3, chunky=.70, rough=.12, planes=5, rot=i * 50, top='moss' if i == 0 else None, start=.7, thick=.03)
        z += h * .96
    for x, y, s in ((.56, -.28, .24), (-.50, -.36, .19), (-.58, .16, .22)):
        k.rock((x, y, s * .28), (s, s * .85, s * .7), 'stone_dark', detail=2)


@model('heather')
def heather(k):
    k.sway = lambda p: .45 * step(.05, .5, p.z)
    k.rock((.62, -.26, .13), (.52, .42, .40), 'stone', detail=3, top='moss', thick=.03, start=.6)
    k.rock((-.50, .34, .10), (.36, .32, .30), 'stone_dark', detail=2)
    # Each hummock carries a single rosette of upright, folded bells.
    for x, y, s, h in ((-.18, -.05, .94, .43), (.30, .23, .76, .36), (-.56, -.18, .56, .30), (.23, -.36, .54, .28)):
        k.ball((x, y, .04), (.52 * s, .45 * s, .52 * h), 'leaf_olive', rough=.24, light=(.10, .68))
        leaves = []
        phase = k.rng.uniform(0, 360)
        for i in range(9):
            angle = phase + i * 40 + k.rng.uniform(-9, 9)
            root = V((x, y, h * .28)) + polar(.34 * s, angle)
            for tilt in (-22, 14):
                direction = polar(.84, angle + tilt, k.rng.uniform(.25, 1.0))
                leaves.append((root, direction, UP, .24 * s + .04, .145 * s + .02, 'leaf_deep',
                               k.rng.uniform(.42, .70), polar(1, angle, .65)))
        k.leaves(leaves, blend=.62, flutter=.035)

        # Stagger the flower spikes from the centre to the edge. The large
        # cupped petals share one violet bud, with the pale tips above them.
        count = round(17 * s)
        for j in range(count):
            angle = j * 137.5 + phase
            r = math.sqrt(j / count)
            root = V((x, y, h * (.49 - .23 * r * r))) + polar(.39 * s * r, angle)
            axis = polar(r * .62, angle, 1).normalized()
            size = h * k.rng.uniform(.48, .68)
            tone = k.rng.uniform(-.16, .03)
            k.limb([root, root + axis * size * .62, root + axis * size],
                   [.035, .056, .012], 'heather', sides=5, grain='up', light=(.26 + tone, .98 + tone),
                   smooth=False, cut='heather')
            k.flower(root + axis * size * .14, size * .65, 'heather', face=axis, petals=5, eye=None,
                     cup=1.05, tone=.53 + tone)
    k.separate_flat_uvs()


@model('bothy')
def bothy(k):
    L, W, H = 1.80, 1.15, .84
    k.block((0, 0, H / 2), (L, W, H), 'stone_dark', bevel=0, cuts=0, grain=2)
    gable(k, (0, 0, H - .04), (L, W, .59), 'stone_dark')

    # Three broken courses of dressed fieldstone. Stop the front course
    # against each jamb and tuck the side returns between the corner stones.
    def course(left, right, bottom, height, count):
        width = (right - left) / count
        a = left
        for i in range(count):
            b = right if i == count - 1 else left + width * (i + k.rng.uniform(.74, 1.22))
            k.block(((a + b) * .5, k.rng.uniform(-.012, .012), bottom + height * .5),
                    (b - a + .012, .245, height + .008), k.rng.choice(STONES),
                    rot=(0, k.rng.uniform(-3, 3), k.rng.uniform(-3, 3)),
                    wear=.026, bevel=.055, cuts=0)
            a = b

    for row in range(3):
        z = -.015 + row * .275
        with k.at((0, -W / 2, 0)):
            course(-1, -.14, z, .275, 2 + row % 2)
            course(.28, 1, z, .275, 2)
        with k.at((0, W / 2, 0)):
            course(-1, 1, z, .275, 5 - row % 2)
        for side in (-1, 1):
            with k.at((side * L / 2, 0, 0), (0, 0, 90)):
                course(-.47, .47, z, .275, 2 + row % 2)
    for side in (-1, 1):
        with k.at((side * L / 2, 0, 0), (0, 0, 90)):
            course(-.43, .43, .81, .24, 2)
            course(-.22, .22, 1.05, .21, 1)

    door(k, (.07, -W / 2 - .035, 0), .34, .72, 'plank_grey', arch=False, frame='stone_warm')
    window(k, (-.48, -W / 2 - .15, .46), .22, .20, frame='plank_grey')
    roof(k, (0, 0, H - .02), (L, W, .58), 'turf', 'grass', over=.14, ends=.10, sag=.05)
    # Round off the join between the two sides with a roll of turf.
    ridge = [(x, 0, 1.435 - .05 * math.cos(x * math.pi / 2)) for x in (-.99, -.65, -.32, 0, .32, .65, .99)]
    k.limb(ridge, .092, 'moss', sides=8, smooth=False, cut='moss', light=(.34, .90))
    # Carry the rope over the ridge in one piece and hook it around the turf lip.
    for x in (-.65, -.09, .425):
        dip = .05 * math.cos(x * math.pi / 2)
        half = [(.07, 1.51 - dip), (.44, 1.115 - dip * .65), (.765, .783 - dip * .35),
                (.803, .71), (.80, .64)]
        path = [(x, -y, z) for y, z in reversed(half)] + [(x, 0, 1.55 - dip)] + [(x, y, z) for y, z in half]
        k.limb(path, .019, 'rope', sides=5, smooth=False, scale=.35, caps=(False, False))
        for s in (-1, 1):
            k.rock((x, s * .80, .65), (.145, .13, .17), 'stone_dark', detail=1, chunky=.55)

    with k.at((.68, .02, H + .30)):
        k.block((0, 0, .22), (.33, .34, .46), 'stone_dark', bevel=.04, wear=.018, cuts=0)
        k.block((0, 0, .465), (.26, .26, .07), 'dark', cuts=0)
        for side in (-1, 1):
            k.block((0, side * .15, .52), (.40, .115, .17), k.rng.choice(STONES), bevel=.025, wear=.018, cuts=0)
            k.block((side * .15, 0, .52), (.12, .20, .175), 'stone', bevel=.025, wear=.014, cuts=0)


@model('ruined_watchtower')
def ruined_watchtower(k):
    broken = lambda a: 1.25 + .95 * math.sin(math.radians(a) + .9) + .22 * math.sin(math.radians(a * 4))
    gate = lambda a: 246 < a < 294
    round_wall(k, .82, 2.5, STONES, per=13, course=.25, deep=.32, moss='moss', keep=lambda a, z: z < broken(a) and not (gate(a) and z < .72))
    k.turned([(.70, -.02), (.70, 1.0)], 'stone_dark', sides=26, light=(0, .25), caps=False, bump=None)
    k.pool((0, 0, .03), .70, 'earth', light=(.05, .4))
    k.rock((0, -.82, .84), (.72, .36, .24), 'stone_warm', detail=3, chunky=.4, planes=6, top='moss', thick=.03)
    for a in (238, 302):
        for z in (.18, .50):
            k.rock(polar(.83, a, z), (.34, .22, .36), 'stone_warm', rot=a, detail=2, chunky=.4, planes=5)
    for i in range(5):
        a = 60 + i * 26
        k.block(polar(.58, a, .20 + i * .22), (.34, .28, .10), 'stone', rot=(0, 0, a), bevel=.02, wear=.02)
    ivy(k, [polar(.99, 318, 0), polar(1.0, 324, .5), polar(.99, 316, .95), polar(.98, 330, 1.35)], out=polar(1, 320), per=65)
    ivy(k, [polar(1.0, 206, .1), polar(1.0, 212, .6), polar(1.0, 204, 1.0)], out=polar(1, 208), per=55)
    for x, y, s in ((1.20, -.42, .34), (.62, -1.14, .28), (1.02, -.86, .22), (-.86, -.94, .26)):
        k.rock((x, y, s * .30), (s, s * .85, s * .75), k.rng.choice(STONES), detail=2, chunky=.5, top='moss' if s > .3 else None, thick=.03)


RUNES = ([(-.27, .30), (-.27, .82), (-.10, .66)], [(-.27, .58), (-.12, .46)], [(.02, .28), (.02, .84)], [(.02, .66), (.17, .80)], [(.02, .50), (.17, .64)], [(.30, .30), (.30, .62), (.20, .46)])


def rune_stone(k, lit):
    ps, fs = k.rock((0, 0, .56), (1.35, 1.05, 1.30), 'stone_dark', detail=4, planes=13, chunky=.62, rough=.13, top='moss', thick=.055, start=.62)
    hit = k.on(ps, fs)
    fine = [[V(a).lerp(V(b), i / 4) for a, b in zip(line, line[1:]) for i in range(5)] for line in RUNES]
    carve(k, hit, fine, 'glow_rune' if lit else 'dark', .024, light=(.45, .85))


@model('rune_boulder')
def rune_boulder(k):
    rune_stone(k, True)


@model('flag_poles')
def flag_poles(k):
    poles = [V((-1.35, .22, 0)), V((0, -.12, 0)), V((1.35, .26, 0))]
    for p in poles:
        k.limb([p - UP * .05, p + V((.02, 0, 1.0)), p + V((0, 0, 1.95))], [.055, .048, .038], 'bark_grey', sides=9, bark=.06)
        k.ball(p + UP * 1.98, .062, 'gold')
        for a in range(5):
            s = k.rng.uniform(.20, .28)
            k.rock(p + polar(.17, a * 72 + 20, s * .28), (s, s * .85, s * .7), k.rng.choice(STONES), detail=2)
    colors = ('cloth_blue', 'cloth_cream', 'cloth_red', 'cloth_green', 'cloth_yellow')
    for a, b in zip(poles, poles[1:]):
        line = lambda t: a.lerp(b, t) + UP * (1.88 - .42 * math.sin(math.pi * t))
        k.sway = None
        k.rope([line(i / 10) for i in range(11)], .013)
        for i in range(8):
            t0, t1 = (i + .55) / 8.6, (i + 1.30) / 8.6
            n, m, ps = 4, 4, []
            blow = k.rng.uniform(.03, .10)
            for r in range(m + 1):
                for c in range(n + 1):
                    p = line(t0 + (t1 - t0) * c / n)
                    s = r / m
                    ps.append(p + V((0, -blow * s * s * 2 + .022 * math.sin(c * 1.9 + s * 4 + i), -.24 * s)))
            faces = [(r * (n + 1) + c, r * (n + 1) + c + 1, r * (n + 1) + n + 2 + c, r * (n + 1) + n + 1 + c)[::-1] for r in range(m) for c in range(n)]
            us, vs = [.12 * (q % (n + 1)) + i * .3 for q in range(len(ps))], [.88 - .10 * (q // (n + 1)) + .06 * math.sin(q * 1.9) for q in range(len(ps))]
            k.sway = lambda p, i=i: clamp((1.95 - p.z - .1) * 1.1, 0, .8)
            k.mesh(ps, faces, colors[i % 5], us, vs, closed=False)
            k.mesh([p + V((0, .006, 0)) for p in ps], [f[::-1] for f in faces], colors[i % 5], us, [v - .25 for v in vs], closed=False)
