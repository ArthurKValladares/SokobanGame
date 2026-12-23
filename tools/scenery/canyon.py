"""Canyon: red rock, dry wood and what the prospectors left."""
import math

from .kit import TAU, UP, V, clamp, lumps, polar, rings, step
from .parts import boards, boughs, palm, registry, wheel

MODELS, model = registry()
REDS = ('rock_red', 'rock_rust', 'rock_orange')
LAYER = dict(bands=2.2, planes=7, rough=.12)


@model('hoodoo')
def hoodoo(k):
    z = -.10
    for i, (w, h, c) in enumerate(((1.02, .52, 0), (.74, .44, 1), (.58, .40, 2), (.50, .42, 0), (.44, .38, 1), (.52, .24, 2), (.92, .44, 0))):
        k.rock((.05 * math.sin(i * 1.7), .04 * math.sin(i * 2.6), z + h / 2), (w, w * .92, h * 1.26), REDS[c], detail=3, chunky=.52, rot=i * 47, **LAYER)
        z += h
    for x, y, s in ((.60, -.30, .26), (-.54, -.36, .22), (.46, .42, .20)):
        k.rock((x, y, s * .25), (s, s * .85, s * .7), REDS[int(s * 100) % 3], detail=2)


@model('balanced_rock')
def balanced_rock(k):
    k.rock((0, 0, .16), (1.12, 1.0, .56), 'rock_red', detail=3, chunky=.5, **LAYER)
    k.rock((.02, 0, .50), (.68, .62, .46), 'rock_orange', detail=3, chunky=.55, **LAYER)
    k.rock((.0, .01, .74), (.42, .40, .32), 'rock_rust', detail=3, chunky=.6, **LAYER)
    with k.at((.06, 0, 1.36), (3, -8, 0)):
        k.rock((0, 0, 0), (1.62, 1.24, 1.12), 'rock_orange', detail=4, chunky=.60, bands=2.0, planes=11, rough=.14)


@model('rock_arch')
def rock_arch(k):
    # The section goes round the opening; its paint lies level, as strata do.
    n, m, seed, ps, us, vs = 26, 14, 7.0, [], [], []
    for i in range(n + 1):
        t = i / n
        a = math.pi * t
        c = V((-1.32 * math.cos(a), .07 * math.sin(3 * a), 1.42 * math.sin(a) ** .72 - .15))
        c2 = V((-1.32 * math.cos(a + .02), 0, 1.42 * math.sin(min(max(a + .02, 0), math.pi)) ** .72 - .15))
        ahead = V((max(math.sin(a), .02), 0, math.cos(a) * 1.2)).normalized()
        up = V((-ahead.z, 0, ahead.x))
        w = .30 + .30 * abs(2 * t - 1) ** 2.2 + .05 * math.sin(t * 9)
        for j in range(m):
            q = j * TAU / m
            x, y = (math.copysign(abs(v) ** .72, v) for v in (math.cos(q), math.sin(q)))
            r = 1 + .26 * lumps((c.x * 1.1 + math.cos(q), math.sin(q), c.z), seed, 1.5)
            p = c + (V((0, 1, 0)) * x * w * .92 + up * y * w * .82) * r
            ps.append(p)
            us.append(j / m * 4)
            vs.append(clamp(.12 + .75 * abs(((p.z * 2.1 + .25 * lumps(p, seed, .8)) % 1) * 2 - 1) + .14 * y))
    k.mesh(ps, rings(n + 1, m) + [tuple(range(m)), tuple(n * m + j for j in range(m))], 'rock_orange', us, vs, shade='auto')
    for x, y, s, c in ((-1.45, -.55, .42, 0), (-1.86, .05, .36, 1), (1.62, -.50, .46, 1), (1.90, .16, .30, 0), (1.12, -.66, .24, 2), (-1.02, -.60, .22, 2)):
        k.rock((x, y, s * .24), (s, s * .9, s * .8), REDS[c], detail=3, bands=2.5)


@model('mesa_stack')
def mesa_stack(k):
    z = -.12
    for i, (w, h, c) in enumerate(((2.0, .50, 0), (1.66, .36, 2), (1.72, .22, 1), (1.36, .42, 0), (1.42, .20, 2), (1.18, .34, 1), (1.24, .16, 0))):
        k.rock((.05 * math.sin(i * 2.1), .04 * math.sin(i * 1.3), z + h / 2), (w, w * .84, h * 1.24), REDS[c], detail=4 if i < 4 else 3, chunky=.40, rot=i * 31, bands=2.6, planes=9, rough=.13)
        z += h * .97
    items = []
    for x, y, r in ((-.25, .10, .16), (.22, -.12, .11), (.10, .26, .13)):
        for i in range(34):
            a = k.rng.uniform(0, 360)
            items.append((V((x, y, z - .03)) + polar(r * k.rng.random(), a), polar(.5, a, 1), polar(1, a, .5), k.rng.uniform(.13, .24), .030, ('grass_dry', 'leaf_olive')[i % 2], k.rng.uniform(.4, .9), UP))
    k.sway = lambda p: .4
    k.leaves(items)
    k.sway = None
    for x, y, s in ((1.02, -.50, .32), (-.98, -.52, .26), (.70, -.88, .20)):
        k.rock((x, y, s * .22), (s, s * .85, s * .7), REDS[int(s * 50) % 3], detail=2)


@model('red_boulder')
def red_boulder(k):
    k.rock((0, 0, .34), (1.05, .88, .84), 'rock_orange', detail=4, chunky=.6, bands=2.4, planes=11, rough=.14)
    k.rock((.58, -.28, .13), (.42, .36, .34), 'rock_red', detail=3, bands=2.6)
    k.rock((-.50, -.34, .09), (.28, .26, .24), 'rock_rust', detail=2, bands=2.6)


def dead_wood(k):
    k.limb([(0, 0, -.05), (.06, 0, .5), (-.04, 0, 1.02)], [.17, .125, .105], 'bark_dead', sides=11, steps=10, bark=.12, bump=lambda f, q: 1 + .55 * max(0, 1 - f * 6) ** 2)
    tips = []
    for a, up, L in ((12, .75, .66), (150, .95, .72), (262, .60, .58), (80, 1.8, .60)):
        boughs(k, (-.03, 0, .94), polar(.8, a, up), L, .072, 'bark_dead', 2, split=(2, 2), spread=40, shrink=.66, up=.22, tips=tips, sides=9)
    for a in (30, 160, 280):
        k.limb([polar(.08, a, .10), polar(.26, a, .03), polar(.42, a + 14, -.06)], [.085, .06, .02], 'bark_dead', sides=7, bark=.1)
    return tips


@model('dead_tree')
def dead_tree(k):
    dead_wood(k)


@model('dead_tree_and_vulture')
def dead_tree_and_vulture(k):
    dead_wood(k)
    k.limb([(-.03, 0, .98), (-.30, -.18, 1.32), (-.62, -.30, 1.42), (-.86, -.34, 1.40)], [.07, .06, .05, .03], 'bark_dead', sides=8, steps=9, bark=.1)
    with k.at((-.58, -.30, 1.46), (0, 0, 14)):
        for s in (-1, 1):
            k.limb([(s * .045, 0, .0), (s * .05, .01, .12)], .014, 'pumpkin', sides=5)
        k.ball((0, .02, .27), (.135, .155, .19), 'dark', detail=3, light=(.2, 1.0))
        for s in (-1, 1):
            for i in range(7):
                k.leaves([(V((s * (.10 + .012 * i), -.05 + .04 * i, .40 - .012 * i)), V((s * .16, .20, -1)), V((s, -.3, .1)), .34 - .01 * i, .075, 'feather', .45 + .07 * i, V((s, -.3, .5)))], blend=.4)
        k.leaves([(V((.03 * i, .13, .20)), V((.12 * i, .5, -1)), V((0, .6, .5)), .24, .07, 'feather', .5, UP) for i in range(-2, 3)], blend=.4)
        k.leaves([(polar(.055, a, .43), polar(1, a, -.35), UP, .10, .06, 'cloth_cream', .8, UP) for a in range(0, 360, 26)], blend=.4)
        k.limb([(0, -.02, .42), (0, -.12, .52), (0, -.15, .58)], [.05, .036, .034], 'petal_red', sides=8, steps=7, light=(.35, .8))
        k.ball((0, -.165, .60), (.056, .066, .056), 'petal_red', light=(.4, .85))
        k.limb([(0, -.21, .60), (0, -.29, .59), (0, -.31, .54)], [.026, .020, .005], 'pumpkin', sides=6)
        for s in (-1, 1):
            k.ball((s * .045, -.195, .62), .013, 'dark', detail=1)


@model('mine_entrance')
def mine_entrance(k):
    for x, y, z, w, d, h, c in ((-.92, .20, .44, .86, 1.0, 1.10, 0), (.94, .18, .40, .90, .98, 1.02, 1), (0, .55, .62, 1.6, .80, 1.55, 1), (-.10, .22, 1.52, 1.62, 1.02, .78, 2), (.10, .30, 2.06, .92, .74, .56, 0),
                                (-1.30, -.18, .20, .50, .46, .50, 2), (1.36, -.16, .18, .46, .50, .46, 0), (-.62, .30, 1.28, .60, .7, .60, 1), (.70, .26, 1.22, .62, .7, .66, 0)):
        k.rock((x, y, z), (w, d, h), REDS[c], detail=4 if w > .8 else 3, chunky=.52, bands=2.2, planes=10, rough=.14)
    k.block((0, .02, .52), (.80, .30, 1.06), 'dark', bevel=0, light=(0, .3))
    for y in (-.42, -.14):
        for s in (-1, 1):
            k.beam((s * .46, y, -.04), (s * .40, y, 1.05), .13, 'plank', wear=.015)
        k.beam((-.62, y, 1.12), (.62, y, 1.12), .15, 'plank', wear=.015)
        for s in (-1, 1):
            k.beam((s * .42, y, .80), (s * .20, y, 1.06), .075, 'plank_dark')
    for i in range(7):
        x = -.54 + .18 * i
        k.block((x, -.28, 1.215), (.165, .50, .04), 'plank_dark', rot=(0, 0, k.rng.uniform(-3, 3)), grain=1, bevel=.01)
    for i in range(6):
        k.block((k.rng.uniform(-.02, .02), -.30 - .20 * i, .022), (.62, .095, .05), 'plank_dark', rot=(0, 0, k.rng.uniform(-4, 4)), bevel=.012)
    for s in (-1, 1):
        k.block((s * .20, -.74, .075), (.045, 1.40, .06), 'steel', grain=1, bevel=.012, light=(.2, .95))
    k.block((0, -.50, 1.44), (.62, .045, .20), 'plank_pale', rot=(-10, 0, 3), bevel=.014)
    for s in (-1, 1):       # crossed picks for a sign
        k.beam((-s * .15, -.535, 1.37), (s * .14, -.545, 1.50), .022, 'plank_dark', deep=.02, bevel=.004)
        k.limb([(s * .07, -.55, 1.53), (s * .14, -.555, 1.505), (s * .185, -.55, 1.44)], [.006, .015, .006], 'iron', sides=5)
    k.rope([(.62, -.44, 1.08), (.62, -.45, .90)], .010)
    k.block((.62, -.45, .80), (.11, .11, .15), 'glow_lamp', bevel=.02, light=(.4, .95))
    for z in (.72, .89):
        k.block((.62, -.45, z), (.15, .15, .03), 'iron', bevel=.01)


@model('mine_cart')
def mine_cart(k):
    for y in (-.31, .31):
        for x in (-.26, .26):
            with k.at((x, y * 1.02, .15), (90, 0, 0)):
                k.turned([(.03, -.05), (.14, -.05), (.14, .02), (.17, .02), (.17, .05), (.03, .05)], 'iron', sides=18, light=(.2, .9))
    for x in (-.26, .26):
        k.limb([(x, -.34, .15), (x, .34, .15)], .028, 'iron', sides=8)
    k.block((0, 0, .27), (.92, .50, .08), 'plank_dark', bevel=.015)
    for x, turn, L in ((.50, 90, .60), (-.50, -90, .60)):
        with k.at((x * .92, 0, .30), (0, 0, turn)), k.at(rot=(14, 0, 0)):
            for i in range(4):
                k.block((0, 0, .06 + .115 * i), (L * (.92 + .03 * i), .045, .11), 'plank', bevel=.012, wear=.006)
            for s in (-1, 1):
                k.block((s * L * .47, -.01, .23), (.05, .075, .50), 'iron', bevel=.008, grain=2)
    for y in (-1, 1):
        with k.at((0, y * .27, .30), (y * -10, 0, 0)):
            for i in range(4):
                k.block((0, 0, .06 + .115 * i), (.98 + .04 * i, .045, .11), 'plank', bevel=.012, wear=.006)
            for x in (-.30, .30):
                k.block((x, y * .028, .23), (.05, .02, .47), 'iron', bevel=.005, grain=2)
    k.ball((0, 0, .60), (.46, .30, .14), 'rock_rust', rough=.2, light=(.1, .5))
    for i in range(17):
        a, r = i * 137.5, .36 * math.sqrt((i + .5) / 17)
        s = k.rng.uniform(.13, .20)
        k.rock((math.cos(math.radians(a)) * r * 1.15, math.sin(math.radians(a)) * r * .7, .78 - r * .35), (s, s * .9, s * .85), ('gold', 'rock_rust', 'stone_dark', 'gold', 'rock_red')[i % 5], detail=2, chunky=.5)


@model('water_tower')
def water_tower(k):
    T = 1.30
    for a in (45, 135, 225, 315):
        k.beam(polar(.72, a, -.04), polar(.54, a, T), .10, 'plank_grey', wear=.012)
        k.block(polar(.72, a, .02), (.18, .18, .09), 'stone', bevel=.02, wear=.02)
    for a in (45, 135, 225, 315):
        b = a + 90
        k.beam(polar(.69, a, .22), polar(.58, b, .98), .05, 'plank_grey', deep=.04)
        k.beam(polar(.69, b, .22), polar(.58, a, .98), .05, 'plank_grey', deep=.04)
        k.beam(polar(.60, a, .90), polar(.60, b, .90), .06, 'plank_grey')
    for i in range(8):
        k.block((-.63 + .18 * i, 0, T + .04), (.168, 1.36, .07), 'plank', grain=1, bevel=.012, wear=.008)
    n = 22
    for i in range(n):
        a = 360 * i / n
        k.block(polar(.545, a, T + .50), (.055, TAU * .545 / n * .97, .86), ('plank', 'plank_dark', 'plank')[i % 3], rot=(0, 0, a), grain=2, bevel=.012, wear=.006, light=(.2, .88))
    for z in (.18, .50, .82):
        k.ring((0, 0, T + z), .578, .022, 'iron', count=30, sides=6, light=(.3, .95))
    for r in range(6):          # a shingled cone
        t0, t1 = r / 6, min(1, (r + 1.35) / 6)
        m = max(6, round(20 * (1 - t0) + 3))
        for i in range(m):
            a0, a1 = 360 * (i + .5 * (r % 2)) / m + 1, 360 * (i + 1 + .5 * (r % 2)) / m - 1
            R = lambda t: .76 * (1 - t) + .02
            z = lambda t: T + .90 + .58 * t
            lift = .035 + k.rng.uniform(0, .012)
            ps = [polar(R(t0), a0, z(t0)), polar(R(t0), a1, z(t0)), polar(R(t0) + .015, a1, z(t0) + lift), polar(R(t0) + .015, a0, z(t0) + lift), polar(R(t1), a0, z(t1) + .01), polar(R(t1), a1, z(t1) + .01)]
            tone, u = .34 + .4 * t0 + k.rng.uniform(-.14, .14), k.rng.uniform(0, 2)
            k.mesh(ps, [(3, 2, 5, 4), (0, 1, 2, 3), (1, 5, 2), (0, 3, 4)], 'roof_red', [u, u + .1, u + .1, u, u + .05, u + .12], [tone - .2, tone - .2, tone + .15, tone + .1, tone - .1, tone - .05], closed=False, shade='flat')
    k.turned([(.74, T + .88), (.05, T + 1.42)], 'plank_dark', sides=20, light=(0, .3), caps=True)
    k.ball((0, 0, T + 1.52), .06, 'iron')
    k.limb([(.50, -.20, T + .16), (.72, -.30, T + .20), (.92, -.38, T + .02), (.94, -.39, T - .24)], [.055, .055, .055, .062], 'iron', sides=10, steps=12, light=(.25, .9))
    for s in (-.10, .10):
        k.beam((s, -.80, -.02), (s, -.60, T + .95), .035, 'plank_pale')
    for i in range(9):
        t = (i + .6) / 9.4
        k.beam((-.12, -.80 + .20 * t, (T + .95) * t), (.12, -.80 + .20 * t, (T + .95) * t), .03, 'plank_pale')


@model('broken_wagon')
def broken_wagon(k):
    with k.at((0, 0, .02), (0, 7, 0)):
        Z = .50
        for i in range(5):
            k.block((0, -.26 + .13 * i, Z), (1.55, .122, .045), 'plank_grey', bevel=.01, wear=.008)
        for y in (-.36, .36):
            for i in range(3):
                k.block((0 if i < 2 or y > 0 else -.25, y * (1 + .05 * i), Z + .07 + .125 * i), (1.62 if i < 2 or y > 0 else 1.1, .04, .118), 'plank', bevel=.012, wear=.01)
            for x in (-.72, -.24, .24, .72):
                k.beam((x, y * 1.06, Z - .04), (x, y * 1.18, Z + .38), .05, 'plank_dark', deep=.04)
        for x in (-.80, .80):
            for i in range(3 if x < 0 else 2):
                k.block((x, 0, Z + .07 + .125 * i), (.04, .72, .118), 'plank', bevel=.012, wear=.01)
        for x in (-.52, .52):
            k.beam((x, -.50, Z - .12), (x, .50, Z - .12), .07, 'plank_dark')
        hoop = lambda x, r=0: [V((x, .42 * math.cos(math.pi * t) * (1 + r), Z + .34 + (.62 + r * .5) * math.sin(math.pi * t) ** .8)) for t in [i / 10 for i in range(11)]]
        for x in (-.70, -.35, 0, .35, .70):
            k.limb(hoop(x), .018, 'plank_pale', sides=6, steps=16)
        # Canvas is left over the back three hoops.
        n, m, ps, us, vs = 10, 14, [], [], []
        for i in range(n + 1):
            for j in range(m + 1):
                x, t = -.78 + 1.0 * i / n, j / m
                x += .10 * math.sin(j * 1.3) * (i / n) ** 3
                dip = .030 * abs(math.sin((x + .70) / .35 * math.pi))
                a = math.pi * (.04 + .92 * t)
                p = V((x, .445 * math.cos(a) * (1 - dip), Z + .33 + (.655 - dip * 1.6) * max(math.sin(a), 0) ** .8))
                ps.append(p)
                us.append(x * 1.3)
                vs.append(clamp(.45 + .50 * math.sin(a) - dip * 6))
        f = [(i * (m + 1) + j, (i + 1) * (m + 1) + j, (i + 1) * (m + 1) + j + 1, i * (m + 1) + j + 1) for i in range(n) for j in range(m)]
        k.mesh(ps, [q[::-1] for q in f], 'cloth_cream', us, vs, closed=False)
        k.mesh([V((p.x, p.y * .98, p.z - .012)) for p in ps], f, 'cloth_cream', us, [v - .35 for v in vs], closed=False)
        k.beam((.80, 0, Z - .10), (1.55, .06, Z - .34), .06, 'plank_dark')
        for x, y in ((-.52, -.50), (-.52, .50), (.52, .50)):
            wheel(k, (x, y, Z - .12), .36 if x < 0 else .32, spokes=10, wood='plank', rim='plank_dark')
    with k.at((.62, -.86, .045), (0, 0, 20)):
        wheel(k, (0, 0, 0), .32, rot=(4, -3, 0), spokes=10, wood='plank', rim='plank_dark')


@model('wagon_wheel')
def wagon_wheel(k):
    wheel(k, (0, 0, .43), .40, rot=(76, 0, 0), spokes=10, wood='plank', rim='plank_dark')


def agave_leaves(k, reach=.72, count=34):
    for i in range(count):
        t = i / count
        a = i * 137.5
        L = reach * (1.05 - .42 * t) * k.rng.uniform(.92, 1.08)
        k.blade(polar(.10 * (1 - t), a, .02 + .10 * t), a, L, L * .30, 'leaf_agave', up=.45 + 1.7 * t, droop=.45 + .25 * t, rows=5, shape=(.62, .95, .90, .52, .03), thick=.13, cup=.34, light=(.18 + .16 * t, .80 + .16 * t))
    k.leaves([(polar(.04, a, .30), polar(.18, a, 1), polar(1, a), .50, .09, 'leaf_agave', .85, UP) for a in range(0, 360, 60)])


@model('agave')
def agave(k):
    k.sway = lambda p: .15 * step(.2, 2.2, p.z)
    agave_leaves(k)
    k.limb([(0, 0, .2), (.02, 0, 1.0), (0, 0, 2.05)], [.055, .042, .018], 'vine', sides=8, steps=12)
    for i in range(12):
        t = i / 11
        a, z = i * 137.5, 1.02 + 1.0 * t
        L = .36 * (1 - .72 * t)
        tip = V((0, 0, z)) + polar(L, a, L * .45)
        k.limb([(0, 0, z), V((0, 0, z)) + polar(L * .6, a, L * .12), tip], [.018, .010], 'vine', sides=5)
        for _ in range(6):
            k.ball(tip + V((k.rng.gauss(0, .045), k.rng.gauss(0, .045), .03 + k.rng.uniform(-.02, .04))), (.036, .036, .050), 'petal_yellow', detail=1, light=(.35, .95))


@model('agave_low')
def agave_low(k):
    k.sway = lambda p: .12 * step(.2, 1.2, p.z)
    agave_leaves(k, .62, 32)


@model('longhorn_skull')
def longhorn_skull(k):
    with k.at((0, 0, .10), (-32, 0, 0)):
        k.ball((0, .12, .20), (.225, .20, .17), 'bone', detail=3, rough=.06)
        k.limb([(0, .10, .19), (0, -.18, .16), (0, -.46, .11), (0, -.58, .09)], [.19, .135, .085, .075], 'bone', sides=12, steps=11, light=(.15, .95))
        for s in (-1, 1):
            k.ball((s * .155, .02, .245), (.062, .078, .062), 'dark')
            k.ring((s * .165, .02, .25), .072, .020, 'bone', rot=(20, s * 52, 0), count=14, sides=5, light=(.4, .98))
            k.ball((s * .035, -.55, .145), (.022, .045, .022), 'dark', detail=1)
            k.limb([(s * .14, .20, .27), (s * .36, .24, .30), (s * .62, .16, .40), (s * .80, .02, .66), (s * .84, -.02, .86)], [.070, .064, .052, .032, .006], 'horn', sides=10, steps=20, light=(.9, .15), grain='up')
            k.limb([(s * .15, .10, .14), (s * .17, -.10, .10), (s * .09, -.26, .10)], [.035, .034, .02], 'bone', sides=7)
        k.beam((0, .0, .345), (0, -.36, .245), .018, 'bone', deep=.012)


@model('tumbleweed')
def tumbleweed(k):
    k.sway = lambda p: .25
    items = []
    # The curled branches share a root. Let daylight through between
    # them, with a few forked tips breaking out of the round silhouette.
    center = V((0, 0, .35))
    for i in range(9):
        a = 137.5 * i
        outward, side = polar(1, a), polar(1, a + 90)
        width = k.rng.uniform(.29, .38)
        height = k.rng.uniform(.33, .415)
        turn = k.rng.uniform(-.18, .18)
        path = [outward * .035 + UP * .006]
        for j in range(1, 9):
            q = j * .57 + k.rng.uniform(-.09, .09)
            d = outward * (width * math.sin(q)) - UP * (height * math.cos(q))
            drift = turn * math.sin(q * 1.55) + k.rng.uniform(-.035, .035)
            path.append(center + d * k.rng.uniform(.89, 1.08) + side * drift)
        bark = ('bark_dead', 'straw', 'bark_palm', 'bark_dead')[i % 4]
        k.limb(path, [.028, .022, .017, .007], bark, sides=5, smooth=False, light=(.25, .86))
        j = 2 + i % 6
        p, d = path[j], (path[j] - center).normalized()
        fork = p + .10 * side + .048 * d
        k.limb([p, fork, fork + .074 * side - .04 * d], [.015, .012, .004],
               bark, sides=4, smooth=False, caps=(False, True))
        items.append((fork, side + d, d, .093, .034, 'straw', .75, d))
        items.append((path[j - 1], d - side, d, .11, .038, 'straw', .62, d))
    for tilt, angle, bark in ((.16, 185, 'bark_palm'), (.22, 8, 'straw')):
        arc = [center + polar(.340 + .045 * math.sin(j * 2), angle + j * 34, tilt * math.cos(.61 * j))
               for j in range(10)]
        k.limb(arc, [.013, .022, .018, .006], bark, sides=5, smooth=False)
    k.leaves(items, blend=.5)
    k.separate_flat_uvs()
