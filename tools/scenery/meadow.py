"""Meadow: a green and flowering farmland."""
import math

from .kit import TAU, UP, V, polar, step
from .parts import canopy, door, gable, ivy, pot, registry, roof, round_wall, trunk, window

MODELS, model = registry()
GREENS = ('leaf_deep', 'leaf_green', 'leaf_green', 'leaf_lime')
BLOOMS = ('petal_pink', 'petal_white', 'petal_violet', 'petal_yellow')
STONES = ('stone', 'stone_warm', 'stone_dark')


@model('oak')
def oak(k):
    k.sway = k.tree(3.4)
    trunk(k, [(0, 0, 0), (.06, 0, .75), (-.05, .05, 1.8)], [.30, .21, .15], roots=5, sides=9, compact=True)
    for a, z, r in ((10, .95, .8), (130, 1.15, .75), (250, 1.25, .7)):
        k.limb([(0, 0, z), polar(r * .5, a, z + .35), polar(r, a, z + .85)], [.12, .09, .05], 'bark', bark=.1, sides=7, steps=5)
    canopy(k, (0, 0, 2.75), (1.94, 1.86, 1.15), GREENS, count=7, sides=16)
    k.separate_flat_uvs()


@model('blossom_tree')
def blossom_tree(k):
    k.sway = k.tree(2.9)
    trunk(k, [(0, 0, 0), (.24, 0, .65), (.18, .08, 1.25), (.75, .1, 2.0)], [.21, .16, .13, .08], 'bark_dark', roots=4, sides=9, compact=True)
    k.limb([(.20, .05, 1.15), (-.1, .15, 1.5), (-.38, .22, 1.85)], [.09, .07, .05], 'bark_dark', bark=.1, sides=7, steps=5)
    pinks = ('leaf_pink', 'leaf_pink', 'leaf_blush')
    canopy(k, (1.01, .10, 2.43), (1.14, 1.19, .80), pinks, count=5, flowers=True)
    canopy(k, (-.47, .24, 2.06), (.75, .74, .59), pinks, count=4, flowers=True, sides=12)
    k.separate_flat_uvs()


def cottage_wall(k, length, high):
    """Plaster between dark timbers, along X at Y = 0."""
    k.block((0, 0, high / 2), (length, .10, high), 'plaster', bevel=0, wear=.008, light=(.25, .85), cuts=(2, 0, 1), tone=0)


def cottage_window(k, at, w, h, *, rot=0, shutters=False, flowers=False):
    """A crossbar over four glowing panes, with a few oversized flowers."""
    with k.at(at, (0, 0, rot)):
        k.block((0, 0, 0), (w, .03, h), 'glow_lamp', bevel=0, cuts=0, light=(.25, .8), tone=0)
        for s in (-1, 1):
            k.block((s * (w / 2 + .018), -.025, 0), (.045, .073, h), 'plank_pale', grain=2, bevel=0, cuts=0)
            k.block((0, -.03, s * (h / 2 + .024)), (w + .14, .09, .054), 'plank_pale', bevel=0, cuts=0)
            if shutters:
                k.block((s * (w * .73 + .047), -.022, 0), (w * .46, .043, h + .02), 'paint_teal', grain=2, bevel=.009, cuts=0)
        k.block((0, -.026, 0), (.026, .04, h), 'plank_pale', grain=2, bevel=0, cuts=0)
        k.block((0, -.022, 0), (w, .036, .026), 'plank_pale', bevel=0, cuts=0)
        if flowers:
            k.block((0, -.10, -h / 2 - .10), (w + .13, .16, .11), 'plank', bevel=.014, cuts=0)
            k.ball((0, -.11, -h / 2 - .036), (w * .82, .092, .10), 'leaf_green', detail=1)
            for i in range(3):
                k.flower(((i - 1) * w * .42, -.145, -h / 2 + (.024 if i == 1 else -.006)),
                         .077, BLOOMS[i], face=(.35 * (i - 1), -.75, 1))


@model('cottage')
def cottage(k):
    L, W, H = 1.95, 1.40, 1.22
    for y, turn in ((-W / 2, 0), (W / 2, 180)):
        with k.at((0, y, 0), (0, 0, turn)):
            # Leave the threshold clear across the full width of the arch.
            edges = (-L / 2, -.64, -.31, .04, .50, .74, L / 2)
            for i, (left, right) in enumerate(zip(edges, edges[1:])):
                if y < 0 and i == 3:
                    continue
                k.block(((left + right) / 2, -.05, .09), (right - left, .21, .255), STONES[i % 3],
                        bevel=.038, wear=.018, cuts=0)
            cottage_wall(k, L, H + .1)
            for x in (-L / 2 + .02, L / 2 - .02, -.02):
                k.beam((x, -.05, .18), (x, -.05, H + .06), .10, 'plank', bevel=0, deep=.07)
            k.beam((-L / 2 - .04, -.06, H + .03), (L / 2 + .04, -.06, H + .03), .11, 'plank', bevel=0, deep=.08)
            k.beam((-L / 2 + .06, -.05, .30), (-L / 2 + .42, -.05, H - .02), .075, 'plank', bevel=0, deep=.055)
            k.beam((L / 2 - .06, -.05, .30), (L / 2 - .36, -.05, H - .02), .075, 'plank', bevel=0, deep=.055)
    for x, turn in ((L / 2, 90), (-L / 2, -90)):
        with k.at((x, 0, 0), (0, 0, turn)):
            for i in range(4):
                k.block(((i - 1.5) * W / 4, -.05, .09), (W / 4, .20, .255), STONES[i % 3],
                        bevel=.038, wear=.018, cuts=0)
            cottage_wall(k, W, H + .1)
            k.beam((-W / 2, -.055, H + .03), (W / 2, -.055, H + .03), .11, 'plank', bevel=0, deep=.08)
            k.beam((0, -.055, H + .03), (0, -.055, H + .78), .09, 'plank', bevel=0, deep=.06)
            for s in (-1, 1):
                k.beam((s * .42, -.055, H + .05), (0, -.055, H + .52), .07, 'plank', bevel=0, deep=.055)
    gable(k, (0, 0, H + .04), (L + .08, W, .95), 'plaster')
    door(k, (.27, -W / 2 - .05, .0), .36, .76, 'paint_teal')
    cottage_window(k, (-.52, -W / 2 - .06, .70), .30, .32, shutters=True, flowers=True)
    cottage_window(k, (L / 2 + .052, .02, .72), .32, .34, rot=90, shutters=True, flowers=True)
    cottage_window(k, (.40, W / 2 + .06, .72), .30, .32, rot=180, shutters=True)
    cottage_window(k, (-L / 2 - .052, 0, .72), .28, .30, rot=-90)
    roof(k, (0, 0, H + .02), (L, W, .92), 'thatch', 'straw', over=.17, sag=.07, ends=.20)
    # A dormer looking out of the thatch.
    with k.at((-.50, -W / 2 + .10, H + .10)):
        k.block((0, .22, .20), (.46, .56, .46), 'plaster', bevel=.01, light=(.4, .95))
        cottage_window(k, (0, -.08, .20), .26, .26, flowers=True)
        with k.at((0, .28, .42), (0, 0, 90)):
            roof(k, (0, 0, 0), (.66, .46, .26), 'thatch', 'straw', over=.10, ends=.08)
    with k.at((-.62, .30, 1.35)):
        for i in range(4):
            k.block((0, 0, .12 + .21 * i), (.39, .39, .23), STONES[i % 2], bevel=.028, wear=.016, cuts=0)
        k.block((0, 0, .90), (.50, .50, .09), 'stone_dark', wear=.01)
        for x, y in ((-.09, .06), (.09, -.05)):
            with k.at((x, y, .94)):
                k.turned([(.07, 0), (.06, .16), (.075, .19), (.05, .19), (.045, .05)], 'terracotta', sides=8)
    # Anchor the creeper to the corner post and give each pair of leaves a common stem.
    path = k.limb([(.82, -.734, .14), (.92, -.786, .60), (.68, -.775, 1.1)],
                  [.021, .012], 'vine', sides=5, steps=10)
    out = V((0, -1, .35))
    for i, p in enumerate(path[1:]):
        k.leaves([(p, V((s, -.50, k.rng.uniform(-1.3, .2))), out, .17, .13,
                   'leaf_ivy' if s == 1 else 'leaf_deep', .35 + .05 * i, out) for s in (-1, 1)])
    k.block((.378, -.796, .35), (.064, .034, .077), 'iron', bevel=0, cuts=0)
    for y, z in ((-.31, 0), (-.05, 0), (.21, 0), (-.18, .175), (.08, .175)):
        x = -L / 2 - .30 + k.rng.uniform(-.03, .03)
        k.limb([(x + .19, y, .13 + z), (x - .19, y, .13 + z)], .126, 'bark', sides=8, steps=2, cut='endgrain')
    k.separate_flat_uvs()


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
    # Two broad turns identify each roll from the front. Keep loose straw
    # along the exposed edges, away from the contacts between rolls.
    rolls = [((-.52, 0, .5), 3, 127), ((.50, .04, .5), -5, 29), ((-.02, .02, 1.34), 2, 78)]
    for at, yaw, exposed in rolls:
        with k.at(at, (90, 0, yaw)):
            k.turned([(.438, -.40), (.493, -.34), (.506, 0), (.493, .34), (.438, .40)],
                     'straw', sides=18, turns=3, wobble=.025, light=(.3, .85), crisp=80)
            for s in (-1, 1):
                path = [polar(.038 + .39 * i / 32, i * 28 + exposed, s * .407) for i in range(33)]
                k.limb(path, [.021, .035, .040, .023], 'straw', sides=4, smooth=False,
                       light=(.38, .97), scale=.55)
            for z in (-.19, .19):
                k.ring((0, 0, z), .505, .021, 'rope', count=18, sides=4)
            items = []
            for offset in (-52, -16, 10, 48):
                a = exposed + offset
                for j in range(3):
                    z = -.27 + j * .26 + k.rng.uniform(-.04, .04)
                    n = polar(1, a)
                    d = polar(1, a + 78, k.rng.uniform(-.28, .28))
                    items.append((polar(.48, a, z), d, n, k.rng.uniform(.155, .22), .060,
                                  'straw', k.rng.uniform(.55, .85), n))
            k.leaves(items, blend=.5)
    k.separate_flat_uvs()


def cart_wheel(k, y):
    """A continuous wooden rim under a narrow iron band."""
    with k.at((-.15, y, .38), (90, 0, 0)):
        k.turned([(.31, -.025), (.32, -.034), (.376, -.034), (.376, .034),
                  (.32, .034), (.31, .025), (.31, -.025)], 'plank_dark', sides=20, caps=False)
        k.turned([(.369, -.026), (.389, -.026), (.389, .026), (.369, .026)],
                 'iron', sides=20, caps=False, light=(.25, .85))
        for i in range(8):
            k.beam(polar(.06, i * 45), polar(.324, i * 45), .036, 'plank', deep=.034, bevel=.004)
        k.turned([(.069, -.075), (.102, -.052), (.102, .052), (.069, .075)], 'plank', sides=10)
        k.ball((0, 0, -.075 if y > 0 else .075), .035, 'iron', detail=1)


@model('flower_cart')
def flower_cart(k):
    k.block((0, 0, .52), (1.24, .74, .045), 'plank', bevel=.01, wear=.006)
    for y in (-.38, .38):
        for z in (.62, .74):
            k.block((0, y, z), (1.26, .035, .105), 'plank_pale', bevel=.01, wear=.006, cuts=0)
        for x in (-.56, 0, .56):
            k.block((x, y * 1.06, .66), (.055, .035, .32), 'plank_dark', grain=2, bevel=.008, cuts=0)
    for x in (-.61, .61):
        for z in (.62, .74):
            k.block((x, 0, z), (.035, .74, .105), 'plank_pale', grain=1, bevel=.01, wear=.006, cuts=0)
    k.limb([(-.15, -.56, .38), (-.15, .56, .38)], .035, 'iron', sides=8)
    for y in (-.50, .50):
        cart_wheel(k, y)
    k.block((-.15, 0, .455), (.12, .8, .09), 'plank_dark', grain=1)
    for y in (-.27, .27):
        k.limb([(.45, y, .49), (.95, y, .46), (1.35, y * .95, .55)], [.036, .034, .028], 'plank', sides=8)
        k.beam((.52, y, .47), (.56, y, .0), .055, 'plank_dark')
    k.sway = lambda p: .55 * step(.72, 1.1, p.z)
    k.block((0, 0, .65), (1.18, .70, .24), 'earth', bevel=.02, cuts=0)
    items = []
    # A high central bouquet and two smaller ones spilling over the ends.
    for i, x in enumerate((-.425, 0, .425)):
        c = V((x, .03 * (i - 1), .877 if i == 1 else .823))
        k.ball(c, (.325, .421, .218), GREENS[i], rough=.08)
        for j in range(9):
            a = i * 96 + j * 40
            leaf = polar(1, a, -.25 + .22 * (j % 3))
            p = c + V((.217 * leaf.x, .312 * leaf.y, .065))
            items.append((p, leaf, UP, .232, .152, GREENS[(j + i) % 4], .66, UP))
        for j in range(5):
            a = 72 * j + 17 * i
            n = polar(1, a, 1)
            p = c + V((.199 * n.x, .27 * n.y, .164))
            k.limb([p - n * .085, p], .018, 'vine', sides=4, caps=(False, True))
            k.flower(p, .119 + .009 * (j % 3), BLOOMS[(i + j) % 4], face=n)
        k.flower(c + UP * .212, .138, BLOOMS[(i + 2) % 4], face=UP)
    k.leaves(items, blend=.55, flutter=.07)
    k.separate_flat_uvs()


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
    for i in range(11):
        t = .15 + (total - .30) * i / 10
        k.block(way(t, 0), (.039, .45, .039), 'paint_white', grain=1, cuts=0, bevel=.005)

    # Leave gaps between the garlands for glimpses of the white trellis.
    k.sway = lambda p: .35 * step(.1, 1.8, p.z)
    items = []
    for i in range(15):
        t = .17 + (total - .34) * i / 14
        center = way(t, 0)
        angle = max(0, min(math.pi, (t - H) / R))
        outward = V((-math.cos(angle), 0, math.sin(angle)))
        tangent = V((math.sin(angle), 0, math.cos(angle)))
        radius = (.21, .163, .19, .15, .20)[i % 5]
        depth = .266 + .055 * math.sin(i * 2.65)
        with k.at(center, (0, math.degrees(angle), 0)):
            k.ball((0, 0, 0), (radius, depth, .26), GREENS[(i + 1) % 3], rough=.09)
        for sign in (-1, 1):
            face = V((0, sign, 0))
            for j in (-1, 1):
                n = (face + outward * j * .70).normalized()
                p = center + face * (depth * .61) + outward * (radius * .48 * j)
                turn = tangent * (.64 if i % 2 else -.64)
                d = n * .39 + outward * j * .72 + turn - UP * .47
                items.append((p, d, n, .206, .147, ('leaf_ivy', 'leaf_green', 'leaf_deep')[i % 3],
                              .53 + .13 * math.sin(t * 3), n))
            if i in (1, 3, 4, 6, 7, 8, 10, 11, 13):
                offset = (.25, -.37, .48)[i % 3]
                n = (face + outward * offset + UP * .33).normalized()
                p = center + face * depth * .95 + outward * offset * radius
                k.limb([p - n * .12, p], .023, 'vine', sides=4, caps=(False, True))
                rose(k, p, n, .164 if i in (3, 7, 11) else .129,
                     'petal_red' if i in (3, 7, 11) else 'petal_pink')
        if i in (2, 5, 9, 12):
            p = center + outward * radius
            k.limb([center + outward * .08, p], .02, 'vine', sides=4, caps=(False, True))
            rose(k, p, outward + UP * .24, .135, 'petal_pink')
    k.leaves(items, blend=.52, flutter=.072)
    k.separate_flat_uvs()


def rose(k, at, face, size, swatch):
    """Three rounds of cupped petals around a tight heart."""
    for ring, (n, r, cup) in enumerate(((5, 1.0, .5), (4, .78, 1.0), (3, .52, 2.0))):
        k.flower(V(at) + V(face) * size * .12 * ring, size * r, swatch, face=face, petals=n, eye=None, cup=cup, tone=.42 + .16 * ring)
