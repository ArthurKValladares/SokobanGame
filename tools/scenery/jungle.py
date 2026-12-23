"""Jungle: a drowned city under giant trees."""
import math

from .kit import TAU, UP, V, clamp, polar, rings, step
from .parts import canopy, face, ivy, registry, trunk

MODELS, model = registry()
RUIN = ('stone_ruin', 'stone_ruin', 'stone_ruin_dark')
GREENS = ('leaf_deep', 'leaf_jungle', 'leaf_jungle', 'leaf_green')


def liana(k, top, length, *, leaf=.12, every=.10, swatch=('leaf_jungle', 'leaf_deep'), sway=.05):
    """A vine hanging free, with leaves on both sides."""
    top, turn = V(top), k.rng.uniform(0, TAU)
    way = lambda s: top + V((sway * math.sin(s * 5 + turn), sway * math.cos(s * 4 + turn), -length * s))
    k.limb([way(i / 6) for i in range(7)], [.014, .008], 'vine', sides=4, steps=8, caps=(False, False), light=(.2, .7))
    items = []
    for i in range(int(length / every)):
        s = (i + .5) / int(length / every)
        d = polar(1, math.degrees(turn) + i * 137.5)
        items.append((way(s), d * .8 - UP * .75, (d + UP * .5).normalized(), leaf * k.rng.uniform(.8, 1.2), leaf * .62, swatch[i % len(swatch)], clamp(.75 - .4 * s + k.rng.uniform(-.1, .1)), (d + UP * .6).normalized()))
    k.leaves(items, blend=.6)


@model('kapok')
def kapok(k):
    k.sway = k.tree(4.0, .7, .3)
    trunk(k, [(0, 0, 0), (.03, 0, 1.2), (-.03, 0, 2.3), (0, 0, 2.9)], [.27, .22, .19, .17], 'bark_grey', roots=0, sides=10, compact=True, light=(.2, .98))
    # Buttresses: thin walls of root that brace the stem.
    for i in range(5):
        a = i * 360 / 5 + k.rng.uniform(-8, 8)
        far, high, bend = k.rng.uniform(.72, 1.0), k.rng.uniform(.85, 1.35), k.rng.uniform(-14, 14)
        n, ps, us, vs = 6, [], [], []
        for j in range(n + 1):
            t = j / n
            r = .12 + far * t
            z = high * (1 - t) ** 2.1
            b = a + bend * t * t
            w = .075 * (1 - .45 * t)
            for s, zz, v in ((-1.5, -.06, .15), (-.55, z * .6, .50), (0, z + .02, .92), (.55, z * .6, .50), (1.5, -.06, .15)):
                ps.append(polar(r, b, zz) + polar(w * s, b + 90))
                us.append(t * 1.2 + zz * .3)
                vs.append(v * (.9 - .2 * t))
        cap = (2, 3, 4, 0, 1)
        k.mesh(ps, rings(n + 1, 5) + [cap[::-1], tuple(n * 5 + j for j in cap)], 'bark_grey', us, vs, shade='auto')
    for a, r, z in ((10, .85, 3.25), (100, .75, 3.3), (190, .85, 3.2), (280, .75, 3.35)):
        k.limb([(0, 0, 2.4), polar(r * .5, a, 2.95), polar(r, a, z)], [.12, .09, .05], 'bark_grey', bark=.1, sides=7, steps=5, light=(.2, .98))
    canopy(k, (0, 0, 3.69), (1.91, 1.79, .80), GREENS, count=7, sides=16)
    for a, r, length in ((32, .96, 1.4), (115, 1.12, 1.75), (182, 1.21, 1.28),
                         (209, .95, 1.67), (291, 1.01, 1.75), (309, 1.18, 1.36)):
        liana(k, polar(r, a, 3.44), length, leaf=.18, every=.18)
    k.separate_flat_uvs()


def drum(k, at, r, h, *, rot=(0, 0, 0), carved=True, swatch='stone_ruin', broken=False):
    """A round block of a ruined pillar, standing on `at`."""
    with k.at(at, rot):
        chip = lambda i, q: 1 + .025 * math.sin(q * 5 + i) - .10 * max(0, math.sin(q * 2 + 1.1 * i + r * 40)) ** 9 + (.10 * math.sin(q * 3) if broken and i > 3 else 0)
        k.turned([(r * .94, 0), (r, .03), (r, h - .03), (r * .94, h), (.01, h)], swatch, sides=20, light=(.12, .92), bump=chip, caps=False)
        k.pool((0, 0, .001), r * .93, 'stone_ruin_dark', sides=20)
        if carved:
            for i in range(8):
                a = i * 45
                k.block(polar(r * 1.0, a, h * .5), (.045, TAU * r / 8 * .62, h * .46), 'stone_ruin_dark', rot=(0, 0, a), bevel=.015, light=(.25, .9))
                k.block(polar(r * 1.03, a, h * .5), (.03, TAU * r / 8 * .28, h * .20), swatch, rot=(0, 0, a), bevel=.010, light=(.4, .98))


@model('strangler_fig')
def strangler_fig(k):
    k.sway = k.tree(3.3, .7, .5)
    k.block((0, 0, .09), (.86, .86, .24), 'stone_ruin', bevel=.04, wear=.03, cuts=0)
    # Keep the column legible through the roots with a single band of carved squares.
    for i in range(5):
        with k.at((0, 0, .20 + .40 * i)):
            k.turned([(.27, 0), (.31, .04), (.31, .37), (.27, .40)], 'stone_ruin', sides=12, caps=False)
            if i == 3:
                for a in range(0, 360, 60):
                    k.block(polar(.306, a, .20), (.035, .16, .16), 'stone_ruin_dark', rot=(45, 0, a), bevel=0)
                    k.block(polar(.325, a, .20), (.02, .085, .085), 'stone_ruin', rot=(45, 0, a), bevel=0)
    k.block((0, 0, 2.27), (.78, .78, .16), 'stone_ruin', bevel=.035, wear=.03, cuts=0)
    for i, twist in enumerate((38, -41, 57, 72, -48, 33)):
        a = i * 60 + k.rng.uniform(-9, 9)
        w = k.rng.uniform(.060, .086)
        far = k.rng.uniform(.69, .92)
        k.limb([polar(.14, a - twist, 2.55), polar(.42, a - twist * .8, 2.38), polar(.355, a - twist * .5, 1.75), polar(.345, a - twist * .15, 1.0), polar(.40, a, .42), polar(.52, a + 5, .16), polar(far, a + 12, -.05)],
               [w * 1.2, w * 1.3, w, w * .95, w * 1.05, w, w * .4], 'bark_grey', sides=7, steps=13, bark=.14, light=(.12, .95))
    for a, r in ((20, .5), (140, .5), (260, .45)):
        k.limb([polar(.05, a, 2.30), polar(r * .5, a, 2.60), polar(r, a, 2.85)], [.13, .09, .04], 'bark_grey', bark=.1, sides=7, steps=5, light=(.12, .95))
    canopy(k, (0, 0, 3.11), (1.27, 1.21, .70), GREENS, count=6)
    for a, length in ((57, 1.22), (183, .96), (227, 1.25), (316, 1.02)):
        liana(k, polar(.77, a, 2.92), length, leaf=.145, every=.16)
    k.separate_flat_uvs()


@model('banana_plant')
def banana_plant(k):
    k.sway = k.tree(2.2, .9, .2)
    for x, y, h, r, reach, n in ((0, 0, 1.15, .13, 1.15, 10), (.34, -.20, .52, .080, .78, 7), (-.30, -.10, .34, .065, .62, 6)):
        k.limb([(x, y, -.05), (x * 1.05, y, h * .5), (x * 1.1, y, h)], [r * 1.15, r, r * .72], 'vine', sides=11, steps=8, light=(.18, .88), bump=lambda f, q: 1 + .06 * math.sin(q * 3 + f * 9))
        turn = k.rng.uniform(0, 360)
        for i in range(n):
            t = (i + .5) / n
            a = turn + i * 137.5
            L = reach * k.rng.uniform(.88, 1.05)
            k.limb([(x * 1.1, y, h * .92), V((x * 1.1, y, h + .08)) + polar(.07, a)], [r * .5, .025], 'vine', sides=6)
            k.blade(V((x * 1.1, y, h + .05)) + polar(.05, a), a, L, L * .34, 'leaf_banana', up=1.35 - .95 * t, droop=1.05 + .15 * t, rows=11, shape=(.20, .82, .98, 1, .96, .82, .50, .05), jag=.13, cup=.26, light=(.22 + .12 * (1 - t), .80 + .16 * (1 - t)), thick=.05)
    p = V((.02, -.10, 1.12))
    k.limb([p, p + V((0, -.24, .04)), p + V((0, -.36, -.16)), p + V((0, -.38, -.46))], [.034, .030, .026, .020], 'vine', sides=7, steps=10)
    for row in range(4):
        for i in range(9):
            a = i * 40 + row * 18
            c = p + V((0, -.365, -.14 - .075 * row))
            d = polar(1, a)
            k.limb([c + d * .02, c + d * .085 + UP * .01, c + d * .115 + UP * .075], [.014, .022, .009], 'petal_yellow', sides=6, steps=5, light=(.35, .92))
    k.ball(p + V((0, -.385, -.52)), (.055, .055, .10), 'petal_violet', light=(.2, .7))


@model('stone_head')
def stone_head(k):
    with k.at((0, -.06, -.12), (-22, -4, 0)):
        face(k, (0, 0, 0), (1.22, 1.08, 1.50), 'stone_ruin', eyes='open', lit='stone_ruin_dark', jaw=.86, nose=1.15, stern=1.1, rows=42, sides=50)
        k.block((0, .06, 1.38), (1.38, 1.12, .24), 'stone_ruin', bevel=.05, wear=.04, cuts=4, light=(.2, .95))
        k.block((0, .08, 1.58), (1.16, .96, .20), 'stone_ruin_dark', bevel=.05, wear=.04, cuts=4, light=(.2, .95), top='moss', thick=.05)
        for i in range(7):
            k.block(((i - 3) * .185, -.515, 1.38), (.12, .05, .13), 'stone_ruin_dark', bevel=.018)
        for s in (-1, 1):       # long ears with plugs
            k.block((s * .64, .05, .78), (.14, .30, .62), 'stone_ruin', bevel=.05, wear=.03, cuts=3)
            with k.at((s * .70, -.06, .55), (0, 90, 0)):
                k.turned([(.12, -.05), (.12, .05), (.07, .06), (.07, .02), (.01, .02)], 'stone_ruin_dark', sides=14, caps=False) if s > 0 else k.turned([(.01, -.02), (.07, -.02), (.07, -.06), (.12, -.05), (.12, .05)], 'stone_ruin_dark', sides=14, caps=False)
        for x, y, z, r in ((.40, -.40, 1.50, .16), (-.46, -.30, 1.50, .20), (.10, -.20, 1.70, .30)):
            k.ball((x, y, z), (r, r * .8, .06), 'moss', rough=.3, light=(.1, .75), hint=UP)
        ivy(k, [(.52, -.42, 1.50), (.58, -.50, 1.15), (.55, -.47, .85), (.54, -.40, .55)], per=58, size=.14, swatch=('leaf_jungle', 'leaf_deep'))
        ivy(k, [(-.60, -.36, 1.45), (-.66, -.34, 1.10), (-.62, -.36, .85)], per=44, size=.13, swatch=('leaf_jungle', 'leaf_deep'))
    for x, y, s in ((.92, -.46, .30), (-.86, -.42, .26), (.66, -.78, .20)):
        k.rock((x, y, s * .24), (s, s * .85, s * .75), 'stone_ruin', detail=2, chunky=.42, top='moss', thick=.03, start=.6)
    k.sway = lambda p: .5
    grass_tuft(k, (-.62, -.62, 0), 26, .34)
    grass_tuft(k, (.40, -.72, 0), 18, .28)


def grass_tuft(k, at, count, high, swatch='grass', spread=.10):
    items = []
    for i in range(count):
        a, r = k.rng.uniform(0, 360), spread * math.sqrt(k.rng.random())
        items.append((V(at) + polar(r, a, -.02), polar(.55, a, 1), polar(1, a, .5), high * k.rng.uniform(.6, 1.1), .035, swatch, k.rng.uniform(.4, .9), UP))
    k.leaves(items)


@model('step_pyramid')
def step_pyramid(k):
    z = -.05
    tiers = ((2.70, .50), (2.10, .46), (1.52, .42), (.98, .36))
    for t, (w, h) in enumerate(tiers):
        k.block((0, 0, z + h / 2), (w - .14, w - .14, h - .02), 'stone_ruin_dark', bevel=0, light=(.05, .6))
        n = max(3, round(w / .40))
        for side in range(4):
            with k.at((0, 0, z), (0, 0, side * 90)):
                for i in range(n):
                    if k.rng.random() < .05 and t < 3:
                        continue
                    L = w / n
                    x = -w / 2 + L * (i + .5)
                    k.block((x, -w / 2 + .11 + k.rng.uniform(-.012, .012), h * .42), (L * .965, .26, h * .82), k.rng.choice(RUIN), rot=(0, 0, k.rng.uniform(-1.2, 1.2)), bevel=.028, wear=.022, cuts=2, light=(.15, .9))
                m = max(3, round(w / .55))
                for i in range(m):      # the ledge above
                    L = (w + .08) / m
                    k.block((-w / 2 - .04 + L * (i + .5), -w / 2 + .12, h * .92), (L * .97, .34, h * .20), 'stone_ruin', rot=(0, 0, k.rng.uniform(-1, 1)), bevel=.024, wear=.018, cuts=2, light=(.3, .98))
        k.block((0, 0, z + h - .015), (w - .30, w - .30, .04), 'stone_ruin', bevel=0, light=(.3, .75), cuts=3)
        z += h
    top = z
    steps = 13
    y0, y1 = -1.35 - .42, -.49 + .03
    for i in range(steps):
        t = (i + .5) / steps
        k.block((k.rng.uniform(-.008, .008), y0 + (y1 - y0) * t + .10, (top + .02) * (i + 1) / steps - .10), (.52, .24, .20), ('stone_ruin', 'stone_ruin_dark')[i % 4 == 2], bevel=.018, wear=.012, light=(.25, .98))
    for s in (-1, 1):
        k.beam((s * .345, y0 + .02, .02), (s * .345, y1 + .10, top + .06), .16, 'stone_ruin', deep=.24, bevel=.03, wear=.02)
        k.rock((s * .345, y0 - .02, .20), (.26, .30, .42), 'stone_ruin', detail=3, chunky=.42)
    # The shrine on top.
    with k.at((0, .06, top - .01)):
        for s in (-1, 1):
            k.block((s * .26, 0, .20), (.20, .58, .42), 'stone_ruin', bevel=.03, wear=.02, cuts=2)
        k.block((0, .20, .20), (.40, .18, .42), 'stone_ruin_dark', bevel=.02)
        k.block((0, .04, .17), (.34, .20, .34), 'dark', bevel=0)
        k.block((0, 0, .46), (.86, .72, .13), 'stone_ruin', bevel=.03, wear=.02, cuts=3)
        k.block((0, .04, .59), (.62, .50, .15), 'stone_ruin_dark', bevel=.03, wear=.02, cuts=3, top='moss', thick=.03)
        mask(k, (0, -.375, .47), .11)
    for x, y, z, r in ((-.95, -.98, .46, .24), (.78, -.86, .92, .20), (1.10, .5, .46, .26), (-.62, -.58, 1.36, .16), (.98, -1.12, .46, .18), (-.90, .60, .92, .22), (.40, .52, 1.36, .15)):
        k.ball((x, y, z), (r * 1.2, r * .75, .06), 'moss', rough=.35, light=(.1, .78), hint=UP)
    ivy(k, [(-1.0, -1.10, .52), (-1.04, -1.37, .42), (-1.02, -1.38, .02)], per=70, size=.13, swatch=('leaf_jungle', 'leaf_deep'))
    ivy(k, [(.72, -.80, .98), (.74, -1.07, .88), (.76, -1.08, .50)], per=70, size=.12, swatch=('leaf_jungle', 'leaf_deep'))
    ivy(k, [(.92, -1.10, .52), (.96, -1.37, .40), (.94, -1.38, .10)], per=60, size=.13, swatch=('leaf_jungle', 'leaf_deep'))


def mask(k, at, size):
    """A round golden mask with a stern look."""
    with k.at(at, (90, 0, 0), size):
        k.turned([(1.0, -.25), (1.0, .10), (.85, .30), (.55, .42), (.01, .46)], 'gold', sides=18, light=(.2, .9), caps=False)
        for i in range(9):
            a = -10 + i * 25
            k.block(polar(1.12, a, 0), (.42, .22, .18), 'gold', rot=(0, 0, a), bevel=.05, light=(.3, .95))
        for s in (-1, 1):
            k.ball((s * .36, .16, .36), (.17, .12, .12), 'dark', detail=1)
        k.limb([(0, .28, .44), (0, -.12, .60)], [.07, .13], 'gold', sides=6)
        k.block((0, -.45, .36), (.56, .13, .16), 'dark', bevel=.02)


@model('temple_gate')
def temple_gate(k):
    for s in (-1, 1):
        z = -.05
        for i, (w, h) in enumerate(((.66, .28), (.54, .36), (.56, .34), (.52, .38), (.60, .24))):
            k.block((s * .86 + k.rng.uniform(-.02, .02), k.rng.uniform(-.02, .02), z + h / 2), (w, w * .92, h * .985), RUIN[(i + (s > 0)) % 3], rot=(0, 0, k.rng.uniform(-3, 3)), bevel=.035, wear=.03, cuts=3, light=(.15, .92))
            z += h
        for i in range(3):      # a carved square spiral on each post
            k.block((s * .86, -.275, .42 + .36 * i), (.26, .05, .20), 'stone_ruin_dark', bevel=.012)
            k.block((s * .86, -.295, .42 + .36 * i), (.12, .04, .09), 'stone_ruin', bevel=.010)
    k.block((-.02, 0, 1.70), (2.56, .64, .30), 'stone_ruin', rot=(0, 1.2, 0), bevel=.045, wear=.035, cuts=6, light=(.2, .95))
    k.block((.04, .02, 1.95), (1.86, .52, .22), 'stone_ruin_dark', rot=(0, -1, 0), bevel=.04, wear=.03, cuts=5, light=(.2, .95), top='moss', thick=.045)
    for x in (-1.02, -.68, .68, 1.02):
        k.block((x, -.335, 1.70), (.20, .05, .16), 'stone_ruin_dark', bevel=.014)
    mask(k, (0, -.36, 1.74), .20)
    for x, r in ((-1.0, .24), (1.02, .22), (.5, .14)):
        k.ball((x, -.06, 1.87), (r, .26, .06), 'moss', rough=.3, light=(.1, .78), hint=UP)
    for x, L in ((-.52, .82), (-.34, .52), (.30, .66), (.50, 1.02), (-.44, 1.05), (.40, .45)):
        liana(k, (x, -.20 + .1 * math.sin(x * 30), 1.58), L, leaf=.125, every=.075)
    ivy(k, [(1.12, -.30, 0), (1.05, -.33, .5), (1.12, -.33, 1.0), (1.02, -.36, 1.45), (1.08, -.38, 1.80)], per=52, size=.14, swatch=('leaf_jungle', 'leaf_deep'))
    for x, y, s in ((-1.32, -.42, .26), (1.36, .20, .28), (-1.20, .46, .22)):
        k.rock((x, y, s * .25), (s, s * .85, s * .75), 'stone_ruin', detail=2, chunky=.42)


@model('toppled_idol')
def toppled_idol(k):
    k.block((-.95, .12, .07), (.76, .76, .22), 'stone_ruin', bevel=.04, wear=.03, cuts=3)
    drum(k, (-.95, .12, .17), .29, .40, rot=(0, 0, 12))
    drum(k, (-.93, .11, .57), .28, .30, rot=(3, -4, 50), carved=False, broken=True)
    k.ball((-.93, .11, .88), (.27, .26, .06), 'moss', rough=.3, light=(.1, .78), hint=UP)
    for x, y, a, r, c in ((-.34, -.12, 8, .285, True), (.10, -.16, -4, .28, False), (.52, -.10, 12, .275, True)):     # fallen in a row
        drum(k, (x, y, r * .97), r, .37, rot=(0, 90, a), carved=c)
    with k.at((1.20, -.14, .26), (-66, 12, -76)):        # its face, on its side
        face(k, (0, 0, -.30), (.62, .58, .72), 'stone_ruin', eyes='open', lit='stone_ruin_dark', jaw=.88, rows=34, sides=44, nose=1.1)
        k.block((0, .02, .44), (.68, .62, .15), 'stone_ruin_dark', bevel=.03, wear=.02, cuts=3)
    for x, y, r in ((-.16, -.14, .16), (.32, -.12, .13), (.70, -.10, .14)):
        k.ball((x, y, .555), (r, .15, .05), 'moss', rough=.3, light=(.1, .78), hint=UP)
    for x, y, s in ((-.40, -.60, .18), (.34, -.62, .22), (.80, .36, .20), (-.36, .40, .24)):
        k.rock((x, y, s * .24), (s, s * .85, s * .75), 'stone_ruin', detail=2, chunky=.42)
    ivy(k, [(-1.20, -.10, .02), (-1.12, -.16, .35), (-1.02, -.20, .62), (-1.08, -.16, .84)], per=60, size=.12, swatch=('leaf_jungle', 'leaf_deep'))
    k.sway = lambda p: .5
    for x, y in ((-.55, .34), (.12, -.52), (.88, -.62), (1.44, .12)):
        grass_tuft(k, (x, y, 0), 16, .30)


@model('giant_fern')
def giant_fern(k):
    k.sway = k.tree(1.3, .8, .05)
    k.ball((0, 0, .04), (.16, .16, .13), 'bark_palm', rough=.2, light=(.1, .6))
    for i in range(17):
        t = (i + .5) / 17
        a, L = i * 137.5, 1.12 * (1.08 - .35 * (1 - t)) * k.rng.uniform(.9, 1.08)
        k.frond(polar(.06, a, .08), a, L, L * .46, ('leaf_jungle', 'leaf_deep', 'leaf_green')[i % 3], up=1.65 - 1.05 * t, droop=1.05, pairs=15, slim=.085, sweep=.40, sag=.22, light=(.22 + .16 * (1 - t), .78 + .2 * (1 - t)), taper=(.45, .95, 1, .80, .50, .18), thick=.016, side=k.rng.uniform(-.12, .12))
    for i in range(4):          # young ones, still curled
        a = i * 90 + 30
        h = k.rng.uniform(.50, .74)
        c = polar(.12, a, h)
        curl = [c + (polar(1, a) * math.cos(q) + UP * math.sin(q)) * .085 * (1 - q / 9.5) + polar(.085, a) for q in [math.pi - j * .62 for j in range(12)]]
        k.limb([polar(.03, a, .05), polar(.06, a, h * .6)] + curl, [.022, .020, .017, .014, .010], 'leaf_lime', sides=6, steps=30, light=(.25, .95))


def cane(k, x, y, high, r, lean, turn):
    n = max(3, round(high / .30))
    way = lambda t: V((x, y, 0)) + polar(lean * t ** 2.2, turn, high * t - .04)
    for i in range(n):
        t0, t1 = i / n, (i + 1) / n
        a, b = way(t0), way(t1)
        s = 1 - .45 * t0
        k.limb([a, a.lerp(b, .06), a.lerp(b, .12), a.lerp(b, .9), a.lerp(b, .95), b], [r * s * 1.02, r * s * 1.18, r * s, r * s * .96, r * s * 1.10, r * s], 'bamboo', sides=9, steps=6, smooth=False, grain='up', light=(.12, .95), caps=(False, i == n - 1))
    items = []
    for i in range(max(1, int(n * .45)), n + 1):
        for j in range(2 if i < n else 4):
            a = k.rng.uniform(0, 360)
            root = way(i / n)
            L = k.rng.uniform(.22, .42) * (1.1 - .4 * i / n)
            tip = root + polar(L, a, L * .55)
            k.limb([root, tip], [.010, .005], 'bamboo', sides=4, caps=(False, False))
            for m in range(6):
                p = root.lerp(tip, .45 + .55 * m / 5)
                d = polar(1, a + (38 if m % 2 else -38), -.55)
                items.append((p, d, UP, k.rng.uniform(.18, .27), .046, ('leaf_lime', 'leaf_green')[m % 2], k.rng.uniform(.4, .95), UP))
    k.leaves(items, blend=.6)


@model('bamboo_clump')
def bamboo_clump(k):
    k.sway = k.tree(2.8, .9, .05)

    def leaf(root, yaw, length, rise, swatch):
        # Two folded cross sections between the pointed ends of a curved blade.
        across = polar(length * .24, yaw + 90, k.rng.uniform(-.04, .04))
        path = polar(length, yaw, length * rise)
        ps = []
        for t, s in ((.30, 1), (.64, .69)):
            p = root + path * t - UP * (.72 * length * t * t)
            ridge = UP * (s * length * .070)
            ps += [p - across * s, p + ridge, p + across * s, p - ridge * .36]
        ps += [root, root + path - UP * (.72 * length)]
        faces = rings(2, 4)
        faces += [(8, (i + 1) % 4, i) for i in range(4)]
        faces += [(9, 4 + i, 4 + (i + 1) % 4) for i in range(4)]
        k.mesh(ps, faces, swatch, [.04, .5, .96, .5] * 2 + [.5, .5],
               [.43, .68, .53, .26, .57, .77, .65, .37, .22, .72],
               hints=UP, blend=.30, extra=[.04] * 4 + [.08] * 4 + [0, .13])

    def spray(root, yaw, size):
        # A short twig with two staggered pairs and one long, pointed tip.
        # Keep outward fans short at the sides of the original clump.
        if abs(root.x) > .30 and root.x * math.cos(math.radians(yaw)) > .15:
            size *= .80
        end = root + polar(.19 * size, yaw, .12 * size)
        k.limb([root, end], [.018, .010], 'bamboo', sides=4, caps=(False, False))
        for t, offset, length, rise in ((.32, -69, .33, .07), (.44, 71, .34, .20),
                                        (.81, -31, .40, .39), (.90, 33, .39, .24), (1, 0, .45, .58)):
            leaf(root.lerp(end, t), yaw + offset, length * size,
                 rise + k.rng.uniform(-.08, .08), 'leaf_green' if t < .8 else 'leaf_lime')

    # Hand-space the stems at the base and fan them out towards the light.
    # Each twig attaches to a joint, counted down from the crown.
    for x, y, high, radius, lean, turn, sprays in (
        (.39, -.18, 1.67, .064, .22, -19, [(0, 56), (0, -40), (1, -101)]),
        (.34, .15, 2.28, .060, .25, 45, [(0, 32), (0, -87), (1, 160), (2, 74)]),
        (.08, -.31, 1.91, .062, .20, -114, [(0, -154), (0, -35), (1, -69)]),
        (.00, .02, 2.66, .073, .10, 63, [(0, 16), (0, 150), (0, -61), (1, -127)]),
        (-.07, .34, 1.89, .065, .22, 118, [(0, 110), (0, 1), (1, 34)]),
        (-.34, -.17, 1.53, .060, .24, -123, [(0, -55), (0, -148), (1, -189)]),
        (-.41, .15, 2.38, .065, .20, 161, [(0, 120), (0, -125), (1, 165), (2, -39)]),
    ):
        count = round(high / .43)

        def axis(t):
            return V((x, y, -.04)) + polar(lean * t * t, turn, high * t)

        # Continuous tube. Each raised node has a bright lip and a dark seam.
        sides = 6
        ps, us, vs = [], [], []
        for i in range(count + 1):
            profile = ((0, 1, .22),) if i == 0 else ((-.040, 1, .67), (-.018, 1.20, .95), (0, 1, .13))
            for dz, width, tone in profile:
                t = i / count + dz / high
                c = axis(t)
                for j in range(sides):
                    ps.append(c + polar(radius * (1 - .34 * t) * width, 360 * j / sides))
                    us.append(j * 2 / sides)
                    vs.append(tone * (.75 + .25 * t))
        k.mesh(ps, rings(1 + count * 3, sides), 'bamboo', us, vs, shade='auto', closed=False)
        k.disc(axis(0), -UP, ps[:sides], 'bamboo', light=(.1, .3))
        k.disc(axis(1), UP, ps[-sides:], 'bamboo', light=(.2, .5))
        leaf(axis(1), turn, .26, .98, 'leaf_lime')
        for below, yaw in sprays:
            spray(axis(1 - below / count), yaw, k.rng.uniform(.91, 1.08) if below == 0 else .92)

    for a, h in ((21, .34), (125, .42), (217, .28), (291, .38)):
        k.limb([polar(.48, a, -.03), polar(.50, a, h * .55), polar(.53, a, h)],
               [.060, .047, .004], 'leaf_brown', sides=6, smooth=False, grain='up', cut='leaf_brown')


@model('bamboo')
def bamboo(k):
    k.sway = k.tree(2.3, .9, .05)
    for i, (x, y) in enumerate(((0, 0), (.13, .06), (-.10, .09), (.04, -.12))):
        cane(k, x, y, (2.3, 1.8, 2.05, 1.35)[i], .042, .12 + .06 * i, i * 100)


@model('giant_blossom')
def giant_blossom(k):
    k.sway = lambda p: .22 * step(.1, .8, p.z)
    for i in range(8):
        a = i * 45 + 12
        k.blade(polar(.12, a, .03), a, .92 * k.rng.uniform(.9, 1.1), .46, 'leaf_jungle', up=.42, droop=.52, rows=6, shape=(.40, .92, 1, .80, .45, .04), cup=.22, light=(.2, .85), thick=.05)
    for ring, (n, L, up, tone, c) in enumerate(((7, .78, .62, .0, 'petal_red'), (7, .66, 1.05, .06, 'petal_pink'), (6, .48, 1.75, .10, 'petal_pink'))):
        for i in range(n):
            a = i * 360 / n + ring * 26
            k.blade(polar(.09 - .02 * ring, a, .16 + .03 * ring), a, L * k.rng.uniform(.95, 1.05), L * .62, c, up=up, droop=.72, rows=6, shape=(.34, .80, 1, .95, .66, .10), cup=.34, light=(.18 + tone, .86 + tone), thick=.045)
    k.turned([(.16, .12), (.20, .26), (.17, .36), (.10, .40), (.01, .38)], 'petal_yellow', sides=16, light=(.25, .95), caps=False)
    for i in range(16):
        a, r = i * 137.5, .13 * math.sqrt((i + .5) / 16)
        p = polar(r, a, .36)
        q = polar(r * 2.1, a, .56 + .05 * math.sin(i * 2))
        k.limb([p, q], [.009, .006], 'petal_white', sides=4)
        k.ball(q, .022, 'pumpkin', detail=1, light=(.4, .95))
