"""Meadow: a green and flowering farmland."""
import math

from .kit import TAU, UP, V, polar, step
from .parts import door, gable, ivy, masonry, pot, registry, roof, round_wall, trunk, wheel, window

MODELS, model = registry()
GREENS = ('leaf_deep', 'leaf_green', 'leaf_green', 'leaf_lime')
BLOOMS = ('petal_pink', 'petal_white', 'petal_violet', 'petal_yellow')
STONES = ('stone', 'stone_warm', 'stone_dark')


@model('oak')
def oak(k):
    k.sway = k.tree(3.4)
    trunk(k, [(0, 0, 0), (.06, 0, .75), (-.05, .05, 1.8)], [.30, .21, .15], roots=6)
    for a, z, r in ((10, .95, .8), (130, 1.15, .75), (250, 1.25, .7)):
        k.limb([(0, 0, z), polar(r * .5, a, z + .35), polar(r, a, z + .85)], [.12, .09, .05], 'bark', bark=.1)
    k.crown((0, 0, 2.55), (3.1, 2.9, 1.9), GREENS, bunches=20, leaves=2500, leaf=.18, bunch=.44)


@model('blossom_tree')
def blossom_tree(k):
    k.sway = k.tree(2.9)
    trunk(k, [(0, 0, 0), (.24, 0, .65), (.18, .08, 1.25), (.75, .1, 2.0)], [.21, .16, .13, .08], 'bark_dark', roots=5)
    k.limb([(.20, .05, 1.15), (-.1, .15, 1.5), (-.38, .22, 1.85)], [.09, .07, .05], 'bark_dark', bark=.1)
    pinks = ('leaf_pink', 'leaf_pink', 'leaf_blush', 'leaf_blush')
    k.crown((.95, .1, 2.25), (2.0, 1.85, 1.25), pinks, bunches=10, leaves=1900, leaf=.115, slim=.55, core='leaf_pink', light=(.30, 1), shade=(.35, .8))
    k.crown((-.45, .25, 1.98), (1.25, 1.15, .9), pinks, bunches=7, leaves=850, leaf=.115, slim=.55, core='leaf_pink', light=(.30, 1), shade=(.35, .8))


def cottage_wall(k, length, high):
    """Plaster between dark timbers, along X at Y = 0."""
    k.block((0, 0, high / 2), (length, .10, high), 'plaster', bevel=.01, wear=.012, light=(.25, .85), cuts=(6, 0, 3), tone=0)


@model('cottage')
def cottage(k):
    L, W, H = 1.95, 1.40, 1.22
    for y, turn in ((-W / 2, 0), (W / 2, 180)):
        with k.at((0, y, 0), (0, 0, turn)):
            with k.at((-L / 2 - .02, -.04, -.03)):
                masonry(k, L + .04, .24, .22, STONES, stone=(.27, .13), gaps=((1.05, 1.45, .3),) if y < 0 else ())
            cottage_wall(k, L, H + .1)
            for x in (-L / 2 + .02, L / 2 - .02, -.02):
                k.beam((x, -.05, .18), (x, -.05, H + .06), .10, 'plank', deep=.07)
            k.beam((-L / 2 - .04, -.06, H + .03), (L / 2 + .04, -.06, H + .03), .11, 'plank', deep=.08)
            k.beam((-L / 2 + .06, -.05, .30), (-L / 2 + .42, -.05, H - .02), .075, 'plank', deep=.055)
            k.beam((L / 2 - .06, -.05, .30), (L / 2 - .36, -.05, H - .02), .075, 'plank', deep=.055)
    for x, turn in ((L / 2, 90), (-L / 2, -90)):
        with k.at((x, 0, 0), (0, 0, turn)):
            with k.at((-W / 2, -.04, -.03)):
                masonry(k, W, .24, .22, STONES, stone=(.27, .13))
            cottage_wall(k, W, H + .1)
            k.beam((-W / 2, -.055, H + .03), (W / 2, -.055, H + .03), .11, 'plank', deep=.08)
            k.beam((0, -.055, H + .03), (0, -.055, H + .78), .09, 'plank', deep=.06)
            for s in (-1, 1):
                k.beam((s * .42, -.055, H + .05), (0, -.055, H + .52), .07, 'plank', deep=.055)
    gable(k, (0, 0, H + .04), (L + .08, W, .95), 'plaster')
    door(k, (.27, -W / 2 - .05, .0), .36, .76, 'paint_teal')
    window(k, (-.52, -W / 2 - .06, .70), .30, .32, shutters='paint_teal', box=BLOOMS)
    window(k, (L / 2 + .07, .02, .72), .32, .34, rot=90, shutters='paint_teal', box=BLOOMS)
    window(k, (.40, W / 2 + .06, .72), .30, .32, rot=180, shutters='paint_teal')
    window(k, (-L / 2 - .07, 0, .72), .28, .30, rot=-90)
    roof(k, (0, 0, H + .02), (L, W, .92), 'thatch', 'straw', over=.17, sag=.07, ends=.20)
    # A dormer looking out of the thatch.
    with k.at((-.50, -W / 2 + .10, H + .10)):
        k.block((0, .22, .20), (.46, .56, .46), 'plaster', bevel=.01, light=(.4, .95))
        window(k, (0, -.08, .20), .26, .26, frame='plank', box=BLOOMS)
        with k.at((0, .28, .42), (0, 0, 90)):
            roof(k, (0, 0, 0), (.66, .46, .26), 'thatch', 'straw', over=.10, ends=.08)
    with k.at((-.62, .30, 1.35)):
        for i in range(4):
            for x in (-1, 1):
                for y in (-1, 1):
                    k.rock((x * .10, y * .10, .12 + .21 * i), (.24, .24, .23), k.rng.choice(STONES), detail=2, chunky=.42, planes=5)
        k.block((0, 0, .90), (.50, .50, .09), 'stone_dark', wear=.01)
        for x, y in ((-.09, .06), (.09, -.05)):
            with k.at((x, y, .94)):
                k.turned([(.07, 0), (.06, .16), (.075, .19), (.05, .19), (.045, .05)], 'terracotta', sides=10)
    ivy(k, [(L / 2 - .15, -W / 2 - .06, .05), (L / 2 - .10, -W / 2 - .07, .6), (L / 2 - .30, -W / 2 - .07, 1.1)], per=60)
    for i, (y, z) in enumerate(((-.36, 0), (-.16, 0), (.04, 0), (.24, 0), (-.26, .16), (-.06, .16), (.14, .16), (-.16, .32), (.04, .32))):
        x = -L / 2 - .30 + k.rng.uniform(-.03, .03)
        k.limb([(x + .19, y, .10 + z), (x - .19, y, .10 + z)], .092, 'bark', sides=9, bark=.08, cut='endgrain')


def sails(k, reach=1.35):
    with k.at(rot=(90, 0, 24)):
        k.limb([(0, 0, -.35), (0, 0, .12)], [.07, .09], 'plank_dark', sides=10, cut='endgrain')
        for i in range(4):
            with k.at(rot=(0, 0, 90 * i)):
                k.beam((0, 0, .05), (reach, 0, .05), .07, 'plank_dark', deep=.055)
                for j in range(8):
                    x = reach * (.24 + .108 * j)
                    k.beam((x, -.02, .06), (x, .32, .06), .03, 'plank', deep=.025, bevel=.006)
                k.beam((reach * .22, .31, .06), (reach, .31, .06), .032, 'plank', deep=.028, bevel=.006)
                n, ps = 8, []
                for a in range(n + 1):
                    for b in range(4):
                        t, u = a / n, b / 3
                        ps.append(V((reach * (.25 + .74 * t), .03 + .27 * u, .088 + .035 * math.sin(math.pi * u) * (.6 + .4 * math.sin(t * 9)))))
                faces = [(a * 4 + b, a * 4 + 4 + b, a * 4 + 5 + b, a * 4 + 1 + b) for a in range(n) for b in range(3)]
                us, vs = [p.x * 1.2 for p in ps], [.55 + .35 * (p.y / .3) for p in ps]
                k.mesh(ps, faces, 'cloth_cream', us, vs, closed=False)
                k.mesh([p - V((0, 0, .008)) for p in ps], [f[::-1] for f in faces], 'cloth_cream', us, [v - .3 for v in vs], closed=False)


@model('windmill')
def windmill(k):
    round_wall(k, .70, .42, STONES, per=13, course=.21, deep=.26)
    k.turned([(.68, .30), (.655, .5), (.60, 1.0), (.54, 1.5), (.49, 1.95), (.47, 2.0)], 'plaster', sides=20, wobble=.03, light=(.25, .92))
    for i in range(6):
        k.beam(polar(.665, i * 60 + 20, .42), polar(.505, i * 60 + 20, 1.98), .075, 'plank', deep=.05)
    k.ring((0, 0, 1.98), .50, .055, 'plank_dark', count=20)
    k.ring((0, 0, .42), .69, .045, 'plank_dark', count=20)
    # A cap of shingles, round after round.
    k.turned([(.60, 1.96), (.44, 2.28), (.20, 2.62), (.02, 2.76)], 'plank_dark', sides=18)
    for r in range(7):
        t = r / 7
        rad, z = .66 * (1 - t) ** .9 + .03, 1.93 + .82 * t ** .92
        n = max(6, round(TAU * rad / .17))
        rad2, z2 = .66 * max(0, 1 - t - .19) ** .9 + .02, 1.93 + .82 * min(1, t + .19) ** .92
        for i in range(n):
            a, half = 360 * (i + .5 * (r % 2)) / n, 360 / n * .47
            lift, tone = .035 * k.rng.uniform(.8, 1.3), .36 + .30 * t + k.rng.uniform(-.14, .14)
            p = [polar(rad, a - half, z), polar(rad, a + half, z), polar(rad + lift, a + half, z + lift), polar(rad + lift, a - half, z + lift), polar(rad2, a - half, z2 + .01), polar(rad2, a + half, z2 + .01)]
            shift = k.rng.uniform(0, 2)
            k.mesh(p, [(3, 2, 5, 4), (0, 1, 2, 3), (1, 5, 2), (0, 3, 4)], 'roof_red', [shift + u for u in (0, .1, .1, 0, 0, .1)], [tone - .25, tone - .25, tone + .16, tone + .12, tone - .1, tone - .06], closed=False, shade='flat')
    k.ball((0, 0, 2.80), .06, 'gold')
    door(k, (0, -.70, 0), .34, .70, 'paint_blue', stone='stone_warm')
    window(k, (0, -.575, 1.30), .22, .26, frame='plank')
    window(k, (.60, .06, 1.02), .20, .24, rot=84, frame='plank')
    window(k, (-.60, .06, 1.02), .20, .24, rot=-84, frame='plank')
    with k.at((0, -.62, 2.12)):
        sails(k)


def hive(k, at, size):
    with k.at(at, size=size):
        n = 7
        for i in range(n):
            r = .29 * math.sqrt(max(.03, 1 - ((i - .6) / 6.6) ** 2))
            k.ring((0, 0, .05 + .088 * i), r, .060, 'straw', count=18, sides=7, light=(.25 + .03 * i, .92), bump=lambda f, q, i=i: 1 + .07 * math.sin(f * TAU * 15 + i))
        k.ball((0, 0, .32), (.26, .26, .33), 'straw', light=(.1, .4))
        k.ball((0, 0, .66), .055, 'straw')
        k.ball((0, -.285, .13), (.075, .05, .055), 'dark', detail=1)
        k.ring((0, -.325, .13), .07, .02, 'plank', rot=(90, 0, 0), count=12, sides=5)


@model('beehives')
def beehives(k):
    for y in (-.19, 0, .19):
        k.block((0, y, .42), (1.5, .175, .06), 'plank', bevel=.014, wear=.008)
    for x in (-.58, .58):
        k.block((x, 0, .36), (.09, .56, .08), 'plank_dark', grain=1)
        for y in (-.2, .2):
            k.beam((x * 1.05, y * 1.15, -.02), (x, y, .36), .085, 'plank_dark')
    k.beam((-.55, 0, .16), (.55, 0, .16), .06, 'plank_dark')
    hive(k, (-.37, 0, .45), 1.05)
    hive(k, (.36, .01, .45), .9)
    for x, y, z in ((-.12, -.42, .82), (.12, -.36, 1.02), (-.62, -.38, 1.0), (.55, -.40, .78)):
        with k.at((x, y, z), (0, 0, k.rng.uniform(0, 360))):
            k.ball((0, 0, 0), (.036, .024, .024), 'petal_yellow', detail=1)
            k.ball((-.012, 0, 0), (.011, .026, .026), 'dark', detail=1)
            k.leaves([(V((0, 0, .02)), V((-.2, s, .5)), UP, .05, .034, 'petal_white', .9, UP) for s in (-1, 1)])


@model('well')
def well(k):
    round_wall(k, .52, .62, STONES, per=10, course=.21, deep=.24, moss='moss')
    for i in range(10):
        k.rock(polar(.52, i * 36 + 9, .665), (.32, .37, .11), k.rng.choice(STONES), rot=i * 36 + 9, detail=2, chunky=.42, planes=4)
    k.pool((0, 0, .40), .45, 'water', light=(.2, .75))
    for x in (-.52, .52):
        k.beam((x, 0, .55), (x, 0, 1.52), .10, 'plank')
        k.beam((x, -.36, 1.50), (x, .36, 1.50), .08, 'plank')
        k.beam((x, 0, 1.20), (x, -.28, 1.48), .06, 'plank_dark')
        k.beam((x, 0, 1.20), (x, .28, 1.48), .06, 'plank_dark')
    k.limb([(-.66, 0, 1.18), (.66, 0, 1.18)], .055, 'plank_pale', sides=9, cut='endgrain')
    for i in range(6):
        k.ring((-.11 + .044 * i, 0, 1.18), .066, .023, 'rope', rot=(0, 90, 0), count=10, sides=5)
    k.limb([(.66, 0, 1.18), (.74, 0, 1.18), (.76, -.16, 1.10), (.86, -.17, 1.10)], .018, 'iron', sides=6, smooth=False)
    k.rope([(.0, -.06, 1.16), (.0, -.06, .86)], .016)
    with k.at((0, -.06, .56)):
        k.turned([(.10, 0), (.135, .22), (.115, .22), (.09, .06)], 'plank', sides=12)
        for z, r in ((.05, .113), (.17, .131)):
            k.ring((0, 0, z), r, .011, 'iron', count=14, sides=4)
        k.ring((0, 0, .20), .12, .010, 'iron', rot=(90, 0, 0), arc=(0, 180), count=10, sides=4)
    roof(k, (0, 0, 1.54), (1.16, .66, .44), 'shingle', 'roof_red', over=.16, ends=.10, wide=.14, thick=.035)
    ivy(k, [(.45, -.50, .02), (.38, -.56, .35), (.22, -.62, .60)], per=55, out=(.3, -1, .1))


def bale(k, at=(0, 0, 0), rot=(0, 0, 0)):
    with k.at(at, rot):
        with k.at((0, 0, .5), (90, 0, 0)):
            k.turned([(.44, -.40), (.495, -.34), (.50, 0), (.495, .34), (.44, .40)], 'straw', sides=26, turns=3, wobble=.03, light=(.3, .8), crisp=80)
            for s in (-1, 1):
                pts = [polar(.03 + .42 * i / 44, i * 33, s * (.402 + .014 * (i % 2))) for i in range(45)]
                k.limb(pts, .030, 'straw', sides=5, steps=60, light=(.35, .95), scale=.5)
            for z in (-.19, .19):
                k.ring((0, 0, z), .505, .016, 'rope', count=26, sides=5)
            items = []
            for i in range(420):
                a, z = k.rng.uniform(0, 360), k.rng.uniform(-.38, .38)
                n = polar(1, a)
                items.append((polar(.495, a, z), V((-n.y, n.x, 0)) * k.rng.choice((-1, 1)) + UP * k.rng.gauss(0, .35) + n * k.rng.uniform(.05, .3), n, k.rng.uniform(.12, .22), .028, 'straw', k.rng.uniform(.4, .95), n))
            for i in range(130):
                a, r, s = k.rng.uniform(0, 360), .42 * math.sqrt(k.rng.random()), k.rng.choice((-1, 1))
                items.append((polar(r, a, s * .42), polar(1, a + 90, s * k.rng.uniform(.1, .5)), UP * s, k.rng.uniform(.08, .16), .026, 'straw', k.rng.uniform(.45, .95), UP * s))
            k.leaves(items, blend=.5)


@model('hay_bale')
def hay_bale(k):
    bale(k)


@model('hay_stack')
def hay_stack(k):
    bale(k, (-.52, 0, 0), (0, 0, 3))
    bale(k, (.50, .04, 0), (0, 0, -5))
    bale(k, (-.02, .02, .84), (0, 0, 2))


@model('flower_cart')
def flower_cart(k):
    for i in range(5):
        k.block((0, -.30 + .15 * i, .52), (1.24, .142, .045), 'plank', bevel=.01, wear=.006)
    for y in (-.38, .38):
        for z in (.62, .74):
            k.block((0, y, z), (1.26, .035, .105), 'plank_pale', bevel=.01, wear=.006)
        for x in (-.56, 0, .56):
            k.block((x, y * 1.06, .66), (.055, .035, .32), 'plank_dark', grain=2, bevel=.008)
    for x in (-.61, .61):
        for z in (.62, .74):
            k.block((x, 0, z), (.035, .74, .105), 'plank_pale', grain=1, bevel=.01, wear=.006)
    k.limb([(-.15, -.56, .38), (-.15, .56, .38)], .035, 'iron', sides=8)
    for y in (-.50, .50):
        wheel(k, (-.15, y, .38), .345, rot=(90, 0, 0))
    k.block((-.15, 0, .455), (.12, .8, .09), 'plank_dark', grain=1)
    for y in (-.27, .27):
        k.limb([(.45, y, .49), (.95, y, .46), (1.35, y * .95, .55)], [.036, .034, .028], 'plank', sides=8)
        k.beam((.52, y, .47), (.56, y, .0), .055, 'plank_dark')
    k.sway = lambda p: .55 * step(.72, 1.1, p.z)
    k.block((0, 0, .70), (1.16, .68, .12), 'earth', bevel=.03, wear=.03)
    k.crown((0, 0, .80), (1.22, .76, .42), ('leaf_deep', 'leaf_green', 'leaf_lime'), bunches=12, leaves=420, leaf=.13, bunch=.55, detail=1)
    for i in range(46):
        x, y = k.rng.uniform(-.54, .54), k.rng.uniform(-.32, .32)
        z = .98 + .10 * (1 - (x / .6) ** 2 - (y / .4) ** 2) + k.rng.uniform(-.03, .06)
        k.flower((x, y, z), k.rng.uniform(.06, .085), BLOOMS[i % 4], face=(x * .9 + k.rng.uniform(-.3, .3), y - .35, 1), petals=5 + i % 2)


def sunflower(k, at, high, turn, lean=.05):
    k.sway = k.tree(high, .9, 0)
    x, y = at
    top = V((x + lean, y - .10, high))
    k.limb([(x, y, -.03), (x + lean * .5, y + .02, high * .55), top + V((0, .03, .02))], [.042, .036, .028], 'vine', sides=7)
    for i in range(5):
        k.blade((x + lean * .1 * i, y, high * (.18 + .14 * i)), turn + 130 * i + 30, .42 - .03 * i, .27, 'leaf_green', up=.75, droop=.95, rows=5, shape=(.25, 1, .95, .6, .05))
    with k.at(top, (52, 0, turn)):
        items = []
        for ring, (n, size, up) in enumerate(((16, .23, .12), (15, .19, .42))):
            for i in range(n):
                d = polar(1, (i + .5 * ring) * 360 / n + k.rng.uniform(-4, 4), up)
                items.append((polar(.12, (i + .5 * ring) * 360 / n, .01 + .015 * ring), d, UP, size * k.rng.uniform(.9, 1.1), .088, 'petal_yellow', .45 + .2 * ring + k.rng.uniform(-.1, .1), (UP + d * .3).normalized()))
        k.leaves(items, blend=.5)
        k.ball((0, 0, .01), (.165, .165, .062), 'seeds', detail=3, rough=.06, light=(.1, .75))
        k.ring((0, 0, .035), .125, .022, 'seeds', count=18, sides=5, light=(.5, .95))
        k.turned([(.03, -.11), (.10, -.07), (.17, -.015), (.12, .0)], 'leaf_green', sides=14)


@model('sunflowers')
def sunflowers(k):
    sunflower(k, (0, 0), 2.0, -12)
    sunflower(k, (.46, .20), 1.5, 16)
    sunflower(k, (-.42, .15), 1.68, -28, -.04)


@model('sunflower')
def one_sunflower(k):
    sunflower(k, (0, 0), 1.75, 5)


@model('rose_arch')
def rose_arch(k):
    R, H = .72, 1.15
    way = lambda t, y: V((-R, y, t)) if t < H else V((R, y, 2 * H + math.pi * R - t)) if t > H + math.pi * R else V((-R * math.cos((t - H) / R), y, H + R * math.sin((t - H) / R)))
    total = 2 * H + math.pi * R
    for y in (-.22, .22):
        for x in (-R, R):
            k.beam((x, y, -.02), (x, y, H), .06, 'paint_white')
        k.limb([way(H + math.pi * R * i / 14, y) for i in range(15)], .034, 'paint_white', sides=6, steps=15)
    for i in range(17):
        t = .15 + (total - .3) * i / 16
        k.beam(way(t, -.22), way(t, .22), .035, 'paint_white', bevel=.008)
    k.sway = lambda p: .35 * step(.1, 1.8, p.z)
    out = lambda t: V((-1, 0, .1)) if t < H else V((1, 0, .1)) if t > H + math.pi * R else V((-math.cos((t - H) / R), 0, math.sin((t - H) / R)))
    items = []
    for i in range(1700):
        t = total * k.rng.random()
        n = (out(t) * k.rng.uniform(-.9, 1) + V((0, k.rng.choice((-1, 1)) * k.rng.uniform(0, 1), 0))).normalized()
        thick = .13 + .07 * math.sin(t * 5.2) + .05 * math.sin(t * 11)
        p = way(t, 0) + V((n.x * thick, n.y * (thick + .13), n.z * thick))
        d = V((k.rng.gauss(0, .6), k.rng.gauss(0, .6), -.6)) + n * .5
        items.append((p, d, n, k.rng.uniform(.10, .16), .095, k.rng.choice(('leaf_green', 'leaf_deep', 'leaf_ivy')), .30 + .25 * max(n.z, 0) + .12 * t / total + k.rng.uniform(-.1, .15), (n + UP * .3).normalized()))
    k.leaves(items, blend=.6)
    for i in range(24):
        t = total * i / 23
        k.ball(way(t, 0), (.09, .19, .11), 'leaf_deep', detail=1, rough=.2, light=(.05, .4))
    for i in range(40):
        t = total * (i + .5) / 40
        n = (out(t) * k.rng.uniform(.3, 1) + V((0, (-1) ** i * k.rng.uniform(.5, 1), 0))).normalized()
        thick = .10 + .07 * math.sin(t * 5.2) + .05 * math.sin(t * 11)
        p = way(t, 0) + V((n.x * thick, n.y * (thick + .13), n.z * thick))
        rose(k, p + n * .03, n, k.rng.uniform(.085, .12), ('petal_red', 'petal_pink', 'petal_pink')[i % 3])


def rose(k, at, face, size, swatch):
    """Three rounds of cupped petals around a tight heart."""
    for ring, (n, r, cup) in enumerate(((5, 1.0, .5), (4, .78, 1.0), (3, .52, 2.0))):
        k.flower(V(at) + V(face) * size * .12 * ring, size * r, swatch, face=face, petals=n, eye=None, cup=cup, tone=.42 + .16 * ring)
