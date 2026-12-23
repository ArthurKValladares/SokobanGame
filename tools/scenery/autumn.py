"""Autumn: a harvest wood in red and gold."""
import math

from .kit import TAU, UP, V, clamp, fold, polar, rings, step
from .parts import boards, canopy, door, masonry, registry, trunk, window

MODELS, model = registry()
REDS = ('leaf_red', 'leaf_red', 'leaf_orange', 'leaf_orange')
AMBER = ('leaf_red', 'leaf_orange', 'leaf_orange', 'leaf_gold')
GOLDS = ('leaf_orange', 'leaf_gold', 'leaf_gold', 'leaf_gold')


@model('maple')
def maple(k):
    k.sway = k.tree(3.6)
    trunk(k, [(0, 0, 0), (-.06, 0, .8), (.04, 0, 1.6)], [.28, .20, .15], 'bark_dark', roots=5, sides=9, compact=True)
    for a, r, z in ((8, .75, 2.1), (155, .72, 2.2), (268, .5, 2.6)):
        k.limb([(0, 0, 1.0), polar(r * .5, a, 1.5), polar(r, a, z)], [.13, .09, .05], 'bark_dark', bark=.1, sides=7, steps=5)
    canopy(k, (.72, .14, 2.40), (1.06, 1.02, .81), AMBER, count=5, sides=12)
    canopy(k, (-.67, .25, 2.54), (1.07, 1.0, .81), REDS, count=5, sides=12)
    canopy(k, (.06, -.32, 3.04), (1.03, .98, .76), GOLDS, count=5, sides=12)
    k.separate_flat_uvs()


def birch_tree(k, x, y, high, lean, seed=0, *, cluster=False):
    k.sway = k.tree(high + .5)
    path = k.limb([(x, y, -.05), (x + lean * .3, y, high * .5), (x + lean, y, high)], [.105, .085, .045], 'bark_birch', sides=8 if cluster else 11, steps=8 if cluster else 14, bark=.03, light=(.30, .98), scale=.55, bump=lambda f, q: 1 + .55 * max(0, 1 - f * 9) ** 2)
    for i, a in enumerate((20, 150, 265)):
        p = path[4 + i if cluster else 7 + i * 2]
        k.limb([p, p + polar(.18, a + seed, .16), p + polar(.32, a + seed, .42)], [.035, .026, .014], 'bark_birch', sides=6, steps=4 if cluster else None, light=(.3, .95))
    if cluster:
        canopy(k, (x + lean, y, high + .04), (.71, .70, .83), GOLDS, count=4, sides=12)
        return
    k.crown((x + lean, y, high + .02), (1.05, 1.05, 1.45), GOLDS, bunches=11, leaves=900, leaf=.125, slim=.75, core='leaf_gold', bunch=.52, light=(.15, .95))


@model('birch_trio')
def birch_trio(k):
    birch_tree(k, 0, 0, 2.6, .12, cluster=True)
    birch_tree(k, .52, .36, 1.98, .36, 40, cluster=True)
    birch_tree(k, -.46, .30, 2.29, -.32, 80, cluster=True)
    k.separate_flat_uvs()


@model('birch')
def birch(k):
    birch_tree(k, 0, 0, 2.4, .10)


def pumpkin(k, at, radius, swatch='pumpkin', *, ribs=10, tall=.86, stem=True, rot=(0, 0, 0)):
    """at is where it sits on the ground."""
    with k.at(at, rot):
        sides, rows, seed = ribs * 6, 12, k.rng.uniform(0, 9)
        if k.lighter:
            sides, rows = ribs * 4, 9
        ps, us, vs = [], [], []
        for i in range(rows + 1):
            a = math.pi * i / rows
            for j in range(sides):
                q = j * TAU / sides
                groove = 1 - abs(math.sin(q * ribs / 2)) ** .55
                r = math.sin(a) ** .82 * (1 - .20 * groove)
                z = -math.cos(a)
                dent = .34 * max(0, 1 - r / .55) ** 1.5 * (1 if z > 0 else -.5)
                ps.append(V((math.cos(q) * r * radius, math.sin(q) * r * radius, radius * tall * (1 + z - dent))))
                us.append(q / TAU * ribs + seed)
                vs.append(clamp(.30 + .36 * (z * .5 + .5) + .30 * (1 - groove) ** 2 - .32 * groove))
        faces = [(i * sides + j, i * sides + (j + 1) % sides, (i + 1) * sides + (j + 1) % sides, (i + 1) * sides + j) for i in range(rows) for j in range(sides)]
        k.mesh(ps, faces, swatch, us, vs)
        if stem:
            top = radius * tall * 1.62
            a = k.rng.uniform(0, 360)
            k.limb([(0, 0, top - radius * .06), (0, 0, top + radius * .22), polar(radius * .16, a, top + radius * .44), polar(radius * .34, a, top + radius * .50)],
                   [radius * .20, radius * .11, radius * .09, radius * .10], 'vine', sides=10, steps=9, light=(.2, .9), bump=lambda f, q: 1 + .16 * math.sin(q * 5 + f * 3))


def pumpkin_leaf(k, at, yaw, size):
    k.limb([V(at), V(at) + polar(size * .2, yaw, size * .4)], [.014, .010], 'vine', sides=5)
    k.blade(V(at) + polar(size * .1, yaw, size * .36), yaw, size, size * .95, 'leaf_deep', up=.35, droop=.65, rows=5, shape=(.45, 1, .92, .70, .10), jag=.12, cup=.12, light=(.25, .9))


@model('pumpkin_house')
def pumpkin_house(k):
    pumpkin(k, (0, 0, -.06), .92, ribs=11, tall=.72)
    for a in (28, 155):
        k.blade((polar(.10, a, 1.20)), a, .62, .52, 'leaf_deep', up=.45, droop=.85, rows=6, shape=(.4, 1, .92, .66, .06), jag=.12, light=(.3, .95))
    k.limb([(.05, 0, 1.22), (.35, -.35, 1.30), (.62, -.45, 1.0), (.70, -.72, .72)], [.03, .025, .02, .012], 'vine', sides=6)
    with k.at((0, -.84, 0)):
        k.block((0, .10, .30), (.50, .34, .66), 'pumpkin', bevel=.05, light=(.1, .5))
        door(k, (0, -.08, 0), .36, .64, 'plank', frame='plank_pale')
    k.block((0, -1.03, .025), (.52, .22, .07), 'stone_warm', bevel=.02, wear=.02)
    for s in (-1, 1):
        with k.at((s * .50, -.735, .78), (-6, 0, s * 34)):
            k.block((0, .08, 0), (.24, .16, .24), 'pumpkin', bevel=.02, light=(.1, .5))
            window(k, (0, -.01, 0), .22, .22, frame='plank_pale')
    with k.at((-.42, .30, 1.06), (0, -8, 0)):
        k.turned([(.09, 0), (.08, .42), (.11, .44), (.11, .50), (.07, .50), (.06, .3)], 'stone_warm', sides=10, wobble=.05)
    window(k, (0, .885, .72), .26, .26, rot=180, frame='plank_pale', round_=True)


@model('pumpkin_patch')
def pumpkin_patch(k):
    pumpkin(k, (0, 0, -.02), .34)
    pumpkin(k, (.62, .14, -.02), .23, rot=(0, 8, 30))
    pumpkin(k, (-.52, .30, -.02), .27, rot=(-6, 0, 80))
    pumpkin(k, (.26, -.46, 0), .17)
    pumpkin(k, (-.38, -.40, 0), .15, 'pumpkin_pale')
    k.limb([(-.78, .02, .03), (-.35, .10, .05), (-.02, .42, .04), (.36, .42, .05), (.80, .44, .02)], [.022, .026, .026, .022, .010], 'vine', sides=6)
    for x, y, a, s in ((-.62, .02, 215, .34), (-.20, .36, 110, .36), (.32, .42, 70, .38), (.62, .46, 20, .30), (-.10, .24, 190, .26), (.46, -.22, 330, .30)):
        pumpkin_leaf(k, (x, y, .03), a, s)


@model('pumpkin')
def one_pumpkin(k):
    pumpkin(k, (0, 0, -.02), .36)
    pumpkin_leaf(k, (.16, .22, .02), 40, .30)


@model('pumpkin_pale')
def pale_pumpkin(k):
    pumpkin(k, (0, 0, -.02), .30, 'pumpkin_pale', ribs=12, tall=.62)


@model('scarecrow')
def scarecrow(k):
    k.beam((0, .03, -.05), (0, .03, 1.45), .085, 'plank')
    k.limb([(-.68, .02, 1.13), (.68, .02, 1.16)], .034, 'bark', sides=8, bark=.06, cut='endgrain')
    fold_ = lambda i, q: 1 + .07 * math.sin(q * 7 + i) + .04 * math.sin(q * 3)
    k.turned([(.345, .52), (.30, .70), (.235, .94), (.245, 1.08), (.20, 1.22), (.10, 1.28)], 'cloth_blue', sides=24, bump=fold_, light=(.1, .95))
    k.ring((0, 0, .93), .245, .030, 'rope', count=20, sides=6)
    for s in (-1, 1):
        k.limb([(s * .12, 0, 1.17), (s * .36, -.01, 1.14), (s * .56, 0, 1.13)], [.125, .115, .135], 'cloth_blue', sides=11, steps=8, grain='up', light=(.25, .95), bump=lambda f, q: 1 + .06 * math.sin(f * 16 + q))
        k.ring((s * .55, 0, 1.13), .108, .02, 'rope', rot=(0, 90, 0), count=14, sides=5)
        k.leaves([(V((s * .54, 0, 1.13)) + V((0, k.rng.uniform(-.06, .06), k.rng.uniform(-.06, .06))), V((s, k.rng.uniform(-.55, .55), k.rng.uniform(-.75, .45))), UP, k.rng.uniform(.18, .28), .035, 'straw', k.rng.uniform(.5, .95), UP) for _ in range(26)], blend=.4)
    for i in range(34):
        a = k.rng.uniform(0, 360)
        k.leaves([(polar(.29, a, .56), polar(.35, a, -1), polar(1, a), k.rng.uniform(.12, .22), .035, 'straw', k.rng.uniform(.4, .9), polar(1, a))], blend=.4)
    for x, z, c, r in ((-.09, .78, 'cloth_red', 12), (.12, 1.02, 'cloth_yellow', -8), (.05, .64, 'cloth_green', 5)):
        k.block((x, -.262 - .10 * (1.0 - z), z), (.14, .02, .14), c, rot=(-14, 0, r), bevel=.006, light=(.4, .95))
    with k.at((0, -.01, 1.46)):
        k.ball((0, 0, 0), (.205, .20, .215), 'cloth_cream', detail=3, rough=.05, light=(.2, .85))
        for x in (-.075, .075):
            k.ball((x, -.188, .03), (.032, .018, .036), 'dark', detail=1)
        k.limb([(-.10, -.180, -.065), (0, -.205, -.095), (.10, -.180, -.065)], .010, 'dark', sides=5)
        for x in (-.07, 0, .07):
            k.beam((x, -.198, -.055), (x, -.198, -.115), .010, 'dark', bevel=0)
        k.limb([(0, -.19, -.01), (.01, -.30, -.03)], [.030, .008], 'pumpkin', sides=7)
        k.ring((0, 0, -.19), .13, .032, 'rope', count=16, sides=6)
        k.leaves([(polar(.15, a, .06), polar(1, a, -.7), polar(1, a), k.rng.uniform(.14, .22), .035, 'straw', k.rng.uniform(.45, .9), polar(1, a)) for a in range(0, 360, 14) if not 235 < a < 305], blend=.4)
        with k.at((0, .02, .09), (8, 6, 0)):
            wave_ = lambda i, q: 1 + (.06 * math.sin(q * 3 + 1) if i < 3 else .02)
            k.turned([(.40, -.02), (.42, .01), (.40, .03), (.21, .06), (.19, .12), (.13, .30), (.05, .44), (.01, .47)], 'cloth_orange', sides=22, bump=wave_, light=(.05, .62), climb=.6)
            k.ring((0, 0, .085), .20, .026, 'cloth_red', count=18, sides=6)


def toadstool(k, at, high, wide, swatch='cap_red', *, spots=True, lean=(0, 0)):
    top = V(at) + V((lean[0], lean[1], high))
    k.limb([V(at), V(at).lerp(top, .5) + V((lean[0] * -.1, 0, 0)), top], [wide * .22, wide * .16, wide * .17], 'stalk', sides=9, steps=7, grain='up', light=(.3, .9))
    with k.at(top - UP * wide * .10, (lean[1] * -40, lean[0] * 40, 0)):
        k.turned([(wide * .10, .0), (wide * .48, -wide * .03), (wide * .52, wide * .03), (wide * .47, wide * .17), (wide * .30, wide * .31), (wide * .08, wide * .37)], swatch, sides=16, light=(.2, .95), crisp=70)
        if spots:
            for a, r, z in ((0, .30, .30), (75, .42, .20), (150, .28, .31), (215, .43, .20), (290, .36, .26), (30, .05, .37)):
                k.ball(polar(wide * r, a + 20, wide * z), (wide * .075, wide * .075, wide * .035), 'petal_white', detail=1, light=(.5, .95))


def bracket(k, at, yaw, size, swatch='cap_brown'):
    """A shelf fungus growing out along yaw."""
    with k.at(at, (0, 0, yaw)):
        ps, us, vs, n = [], [], [], 12
        for s, z, v in ((.15, -.10, .15), (.94, -.02, .35), (1.0, .05, .95), (.80, .15, .75), (.40, .22, .45), (.05, .24, .35)):
            for j in range(n):
                a = -1.75 + 3.5 * j / (n - 1)
                r = size * s * (1 + .07 * math.sin(j * 1.9))
                ps.append(V((math.cos(a) * r * .95, math.sin(a) * r, z * size)))
                us.append(j / (n - 1) * 2)
                vs.append(v)
        faces = [(i * n + j, i * n + j + 1, (i + 1) * n + j + 1, (i + 1) * n + j) for i in range(5) for j in range(n - 1)]
        faces += [tuple(i * n for i in range(6)), tuple(i * n + n - 1 for i in range(6))]
        k.mesh(ps, faces, swatch, us, vs)


@model('hollow_stump')
def hollow_stump(k):
    seed = 3.1
    ridge = lambda i, q: 1 + (.09 * math.sin(q * 5 + 1) + .05 * math.sin(q * 11 + 2) + .05 * math.sin(q * 3)) * (1 if i < 6 else .6)
    k.turned([(.80, -.03), (.64, .10), (.545, .30), (.51, .55), (.52, .76), (.50, .80), (.42, .795), (.385, .70), (.36, .35), (.34, .20)], 'bark', sides=30, bump=ridge, light=(.08, .90), grain='up', caps=False, crisp=60)
    k.turned([(.495, .803), (.425, .800)], 'endgrain', sides=30, bump=lambda i, q: ridge(6, q) * .995, light=(.5, .8), caps=False)
    k.pool((0, 0, .34), .40, 'earth', light=(.0, .35))
    for i in range(7):
        a = i * 51 + 14
        far = .95 + .22 * math.sin(i * 2.3)
        k.limb([polar(.42, a, .34), polar(.66, a + 5, .15), polar(far, a + 12, .03), polar(far * 1.22, a + 22, -.07)], [.17, .13, .08, .03], 'bark', sides=8, steps=9, bark=.12, light=(.12, .8))
    for a, z, s in ((236, .30, .20), (262, .50, .16), (222, .60, .13), (285, .26, .14), (100, .45, .17), (120, .62, .12)):
        bracket(k, polar(.50, a, z), a, s)
    toadstool(k, (.12, .04, .33), .62, .36, lean=(.04, -.05))
    toadstool(k, (-.14, .10, .33), .42, .25, lean=(-.05, 0))
    toadstool(k, (-.02, -.16, .33), .34, .17, lean=(0, -.05))
    for a, z, r in ((20, .80, .16), (150, .79, .20), (185, .79, .13)):
        k.ball(polar(.455, a, z), (r, r * .8, .045), 'moss', rough=.3, light=(.3, .95), hint=UP)
    k.leaves([(polar(k.rng.uniform(.40, .52), a, .81), polar(1, a * 7, .3), UP, .12, .10, ('leaf_red', 'leaf_gold')[a % 2], .65, UP) for a in (75, 230, 341)], blend=.4)


@model('hollow_log')
def hollow_log(k):
    with k.at((0, 0, .39), (0, 90, 7)):
        ridge = lambda i, q: 1 + .06 * math.sin(q * 5) + .035 * math.sin(q * 11 + i) + .03 * math.sin(i * 2.2 + q)
        k.turned([(.40, -1.08), (.385, -.7), (.37, -.25), (.38, .25), (.39, .7), (.42, 1.10)], 'bark', sides=26, bump=ridge, light=(.10, .92), grain='up', caps=False)
        k.turned([(.30, 1.02), (.30, .5), (.30, -.5), (.30, -1.02)], 'bark_dark', sides=20, light=(.0, .35), grain='up', caps=False)
        for z, i, s in ((1.10, 5, 1), (-1.08, 0, -1)):
            rim = [(.42 if s > 0 else .40, z), (.36, z + s * .02), (.30, z - s * .06)]
            k.turned(rim if s > 0 else rim[::-1], 'endgrain', sides=26, bump=lambda j, q: ridge(5, q), light=(.45, .85), caps=False)
    k.limb([(-.15, .25, .52), (-.24, .52, .66), (-.22, .74, .82)], [.14, .10, .07], 'bark', sides=9, bark=.1, cut='endgrain')
    hits = [(-.55, .0, .46, .26), (-.20, -.06, .60, .24), (.18, .05, .42, .22), (.62, .02, .34, .20), (-.86, .04, .22, .22)]
    for x, y, a, b in hits:
        k.ball((x, y, .745 - .015 * x), (a, b, .075), 'moss', detail=3, rough=.28, light=(.25, .95), hint=UP)
    for x, z, s in ((.34, .50, .14), (.52, .36, .17), (.70, .54, .12), (-.70, .40, .12)):
        bracket(k, (x, -.36, z), -90, s)
    toadstool(k, (-.42, -.02, .76), .22, .17)
    toadstool(k, (-.30, .06, .76), .15, .12)
    k.leaves([(V((x, y, .80)), polar(1, x * 700, .25), UP, .13, .11, c, .65, UP) for x, y, c in ((.05, -.06, 'leaf_red'), (.45, .05, 'leaf_gold'), (.84, -.04, 'leaf_orange'))], blend=.4)


def log_round(k, a, b, r, bark='bark'):
    k.limb([a, b], r, bark, sides=12, steps=4, bark=.05, light=(.12, .85), cut='endgrain')


@model('wood_pile')
def wood_pile(k):
    rows = 4
    for row in range(rows):
        for i in range(6 - row):
            x = -.72 + .145 * row + .29 * i + k.rng.uniform(-.01, .01)
            y = k.rng.uniform(-.05, .05)
            log_round(k, (x, -.36 + y, .13 + .245 * row), (x, .36 + y, .13 + .245 * row), .138 * k.rng.uniform(.93, 1.04), ('bark', 'bark', 'bark_dark')[(i + row) % 3])
    for x in (-.94, .94):
        for y in (-.24, .24):
            k.beam((x, y, -.03), (x * 1.03, y, .74), .075, 'plank_dark')
        k.beam((x * 1.0, -.30, .30), (x * 1.0, .30, .30), .06, 'plank_dark')


@model('chopping_block')
def chopping_block(k):
    k.turned([(.27, -.02), (.245, .08), (.24, .36), (.25, .40)], 'bark', sides=18, bump=lambda i, q: 1 + .05 * math.sin(q * 5) + .03 * math.sin(q * 9 + i), light=(.12, .85), grain='up', caps=False)
    k.pool((0, 0, .40), .247, 'endgrain', light=(0, 1), sides=18)
    with k.at((.02, 0, .40), (0, 32, 10)):
        k.limb([(0, 0, .02), (.02, 0, .35), (0, 0, .62)], [.026, .022, .028], 'plank_pale', sides=8)
        k.block((-.03, 0, .03), (.12, .05, .09), 'iron', bevel=.012)
        ps = [(-.08, .025, .075), (-.08, -.025, .075), (-.08, .025, -.02), (-.08, -.025, -.02), (-.20, .0, .11), (-.20, 0, -.08)]
        k.mesh(ps, [(0, 1, 4), (2, 5, 3), (0, 4, 5, 2), (1, 3, 5, 4), (0, 2, 3, 1)], 'steel', [0, .1, .2, .3, .5, .7], [.5, .5, .4, .4, .95, .9], shade='flat')
    for x, y, r in ((.42, -.16, 20), (-.38, -.22, -35), (.36, .26, 70)):
        with k.at((x, y, .07), (0, 0, r)):
            k.block((0, 0, 0), (.36, .13, .12), 'bark', bevel=.03, wear=.02)
            k.block((0, 0, .035), (.35, .11, .07), 'plank_pale', bevel=.02, wear=.01, light=(.5, 1))


@model('leaf_pile')
def leaf_pile(k):
    leaf_heap(k)
    k.separate_flat_uvs()


def leaf_heap(k):
    """One broad mound with a patchwork of russet, orange and lighter gold."""
    sides = 24
    rows = ((.58, -.11), (.98, .015), (.94, .115), (.76, .24), (.49, .36), (.24, .42))
    ps, us, vs, items = [], [], [], []
    for row, (r, high) in enumerate(rows):
        for i in range(sides):
            a = i * TAU / sides + .12 * row
            wave = math.cos(a * 3) - .5 * math.cos(a * 6)
            radius = r * (1 + .045 * wave + k.rng.uniform(-.034, .034))
            p = V((.74 * radius * math.cos(a), .59 * radius * math.sin(a),
                   high + .027 * wave + k.rng.uniform(-.023, .023)))
            ps.append(p)
            us.append(.65 * math.cos(a) + .12 * row + .08 * wave)
            vs.append(.15 + .115 * row + .07 * wave + k.rng.uniform(-.11, .11))
            if row < 2 or (i + row) % (2 if row < 5 else 3):
                continue
            # Paired tips and fans break the rim. Leave space by the rake head.
            out = V((math.cos(a), math.sin(a), 0))
            if p.y < -.43 and p.x > .14:
                continue
            n = (UP + out * (.5 * (5 - row))).normalized()
            for j in (-1, 0, 1):
                d = out * .78 + UP.cross(out) * (j * .88 + k.rng.uniform(-.50, .50)) - UP * (.24 * (4 - row))
                size = k.rng.uniform(.17, .245) * (1 - abs(j) * .19)
                items.append((p, d, n, size, size * .86, k.rng.choice(AMBER), .31 + .08 * row, n))
    faces = rings(len(rows), sides)
    cells = []
    for row in range(len(rows) - 1):
        for i in range(sides):
            region = (i + row) // 4 % 3
            cells.append(('leaf_red', 'leaf_orange', 'leaf_gold')[min(2, max(0, (row + region - 1) // 2))])
    end = len(ps)
    ps.extend((V((0, 0, -.13)), V((0, 0, .46))))
    us.extend((.38, .71))
    vs.extend((.10, .86))
    for i in range(sides):
        j = (i + 1) % sides
        faces.extend(((i, end, j), (end - sides + i, end - sides + j, end + 1)))
        cells.extend(('leaf_brown', 'leaf_orange'))
    k.mesh(ps, faces, cells, us, vs)
    k.leaves(items, blend=.45)


@model('leaf_pile_and_rake')
def leaf_pile_and_rake(k):
    leaf_heap(k)
    k.limb([(.395, -.57, .05), (.45, .01, .72), (.51, .59, 1.42)], [.029, .027, .024], 'plank_pale', sides=7, steps=3)
    k.block((.395, -.59, .05), (.56, .072, .065), 'plank', bevel=.009, cuts=0)
    for i in range(6):
        x = .165 + .092 * i
        k.limb([(x, -.60, .05), (x, -.67, .02), (x, -.70, -.05)], [.017, .014, .010], 'plank', sides=5, steps=3)
    k.separate_flat_uvs()


@model('barn')
def barn(k):
    W, D, H = 1.8, 2.15, 1.30       # across, deep, to the eaves; the gambrel ends face front and back
    line = [(-W / 2, 0), (-W * .345, .56), (0, .86), (W * .345, .56), (W / 2, 0)]

    def top(x):
        x -= W / 2
        for (a, z), (b, y) in zip(line, line[1:]):
            if a <= x <= b:
                return H + z + (y - z) * (x - a) / (b - a) - .02
        return H
    for y, turn in ((-D / 2, 0), (D / 2, 180)):
        with k.at((0, y, 0), (0, 0, turn)), k.at((-W / 2, 0, 0)):
            boards(k, W, H, 'paint_red', wide=.15, top=top)
            k.block((W / 2, .06, .06), (W, .12, .16), 'stone', bevel=.03, wear=.02)
    for x, turn in ((W / 2, 90), (-W / 2, -90)):
        with k.at((x, 0, 0), (0, 0, turn)), k.at((-D / 2, 0, 0)):
            boards(k, D, H, 'paint_red', wide=.15)
        window(k, (x * 1.03, -.40, .74), .30, .32, rot=turn, frame='paint_white')
        window(k, (x * 1.03, .45, .74), .30, .32, rot=turn, frame='paint_white')
        for y in (-D / 2, D / 2):
            k.beam((x * 1.01, y * 1.01, 0), (x * 1.01, y * 1.01, H), .10, 'paint_white')
    for s in (-1, 1):       # white boards under the roof's edge
        y = s * (D / 2 + .045)
        for (a, z), (b, w) in zip(line, line[1:]):
            k.beam((a * 1.02, y, H + z - .03), (b * 1.02, y, H + w - .03), .045, 'paint_white', deep=.10)
    # Four slopes of shingles.
    deck = [(a * 1.10, z + .02 - (.09 if abs(a) > .8 else 0)) for a, z in line]
    L = D + .34
    for (a, z), (b, w) in zip(deck, deck[1:]):
        p, q = V((a, 0, H + z)), V((b, 0, H + w))
        if a >= 0:
            p, q = q, p
        run = q - p     # from the eave up
        n = V((-run.z, 0, run.x)).normalized()
        n = -n if n.z < 0 else n
        k.beam(p, q, L, 'plank_dark', deep=.05, bevel=.01)
        count = max(3, round(run.length / .15))
        for r in range(count):
            y, shift = -L / 2 - k.rng.uniform(0, .08), 0
            while y < L / 2 - .02:
                w2 = .17 * k.rng.uniform(.8, 1.25)
                c0, c1 = max(y, -L / 2), min(y + w2 * .95, L / 2)
                y += w2
                if c1 - c0 < .03:
                    continue
                t0, t1 = r / count - k.rng.uniform(-.01, .02), min(1, (r + 1.35) / count)
                up = .025 + .045 * k.rng.uniform(.85, 1.2)
                P = lambda c, t, u: p + run * t + n * u + V((0, c, 0))
                pts = [P(c0, t0, .02), P(c1, t0, .02), P(c1, t0, up), P(c0, t0, up), P(c0, t1, .03), P(c1, t1, .03)]
                fs = [(3, 2, 5, 4), (0, 1, 2, 3), (1, 5, 2), (0, 3, 4)]
                if (pts[2] - pts[3]).cross(pts[5] - pts[3]).dot(n) < 0:
                    fs = [f[::-1] for f in fs]
                tone, u = .34 + .30 * r / count + k.rng.uniform(-.14, .15), k.rng.uniform(0, 2)
                k.mesh(pts, fs, 'roof_slate', [u, u + .1, u + .1, u, u + .05, u + .15], [tone - .2, tone - .2, tone + .15, tone + .1, tone - .1, tone - .05], closed=False, shade='flat')
    k.beam((0, -L / 2 - .02, H + .93), (0, L / 2 + .02, H + .93), .13, 'roof_slate', deep=.05, light=(.5, .95))
    # Doors, hay door and a lantern.
    y = -D / 2 - .05
    for s in (-1, 1):
        x = s * .275
        for i in range(3):
            k.block((x + (i - 1) * .165, y, .48), (.158, .04, .94), 'paint_red', grain=2, bevel=.01, light=(.15, .75))
        for dx in (-.24, .24):
            k.block((x + dx, y - .03, .48), (.06, .035, .96), 'paint_white', grain=2, bevel=.008)
        for z in (.03, .48, .93):
            k.block((x, y - .03, z), (.50, .035, .06), 'paint_white', bevel=.008)
        for z in (.08, .53):
            k.beam((x - s * .20, y - .028, z), (x + s * .20, y - .028, z + .36), .05, 'paint_white', deep=.03, bevel=.006)
        k.ball((s * .06, y - .06, .52), .022, 'iron', detail=1)
    k.block((0, y - .02, 1.05), (1.20, .08, .05), 'iron', bevel=.01)
    k.block((0, y, 1.60), (.40, .04, .40), 'dark', bevel=0)
    for a, b in (((-.23, 1.38), (.23, 1.38)), ((-.23, 1.82), (.23, 1.82)), ((-.22, 1.38), (-.22, 1.82)), ((.22, 1.38), (.22, 1.82))):
        k.beam((a[0], y - .03, a[1]), (b[0], y - .03, b[1]), .055, 'paint_white', deep=.05, bevel=.008)
    k.leaves([(V((k.rng.uniform(-.17, .17), y - .02, 1.42)), V((k.rng.gauss(0, .4), -.6, k.rng.uniform(-.8, .5))), V((0, -1, .5)), .2, .04, 'straw', k.rng.uniform(.5, .95), UP) for _ in range(34)], blend=.3)
    k.beam((0, y + .1, 2.10), (0, y - .30, 2.10), .06, 'plank_dark')
    k.rope([(0, y - .24, 2.08), (0, y - .24, 1.78)], .014)
