"""Highland: old stones, pines and heather on a windy hill."""
import math

from .kit import TAU, UP, V, clamp, polar, step
from .parts import conifer, door, gable, ivy, masonry, registry, roof, round_wall, trunk, window

MODELS, model = registry()
STONES = ('stone', 'stone', 'stone_dark', 'stone_blue')
PINES = ('pine_green', 'pine_blue')


@model('tall_pine')
def tall_pine(k):
    k.sway = k.tree(3.7, .8, .2)
    conifer(k, (0, 0, 0), 3.7, 1.75, PINES, tiers=10)


@model('young_pine')
def young_pine(k):
    k.sway = k.tree(2.0, .8, .2)
    conifer(k, (0, 0, 0), 2.0, 1.15, PINES, tiers=7, boughs=9)


@model('wind_bent_pine')
def wind_bent_pine(k):
    k.sway = k.tree(2.6, .9, .3)
    path = trunk(k, [(0, 0, 0), (.06, 0, .55), (.38, .03, 1.15), (.95, 0, 1.65), (1.35, 0, 1.85)], [.20, .16, .12, .08, .04], 'bark_pine', roots=5)
    pads = ((.05, .05, 1.28, .85), (.62, -.12, 1.80, 1.05), (1.30, .08, 2.0, 1.05), (.40, .18, 2.12, .72), (.98, .0, 2.32, .85))
    for i, (x, y, z, s) in enumerate(pads):
        root = min(path, key=lambda p: (p - V((x - .25, y, z - .3))).length)
        k.limb([root, root.lerp(V((x, y, z)), .55) - V((0, 0, .06)), (x, y, z)], [.06, .045, .02], 'bark_pine', sides=7, bark=.08)
        k.crown((x + .10, y, z + .04), (1.15 * s, .92 * s, .34 * s), PINES, bunches=9, leaves=int(620 * s), leaf=.15, slim=.30, bunch=.62, low=-.2, core='pine_green', hang=.15, light=(.15, .98), detail=1, squash=.62)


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
    for x, y, s, h in ((-.18, -.05, .90, .42), (.30, .22, .70, .36), (-.55, -.18, .50, .26), (.22, -.34, .46, .24)):
        k.crown((x, y, .06), (s, s * .85, h), ('leaf_olive', 'leaf_deep', 'heather'), bunches=8, leaves=int(260 * s), leaf=.10, slim=.4, low=0, bunch=.7, core='leaf_olive', detail=1)
        items = []
        for i in range(int(230 * s)):
            a, r = k.rng.uniform(0, TAU), math.sqrt(k.rng.random())
            z = .06 + h * .62 * math.sqrt(max(0, 1 - r * r * .85))
            p = V((x + math.cos(a) * r * s * .50, y + math.sin(a) * r * s * .43, z))
            d = V((math.cos(a) * r * .8 + k.rng.gauss(0, .2), math.sin(a) * r * .8 + k.rng.gauss(0, .2), 1))
            for j in range(3):
                items.append((p + d * .035 * j, d + polar(.7, j * 120 + i * 40), polar(1, j * 120 + i * 40, .6), .075, .045, 'heather', .42 + .16 * j + k.rng.uniform(-.1, .2), (d + UP).normalized()))
        k.leaves(items, blend=.6, flutter=.3)


@model('bothy')
def bothy(k):
    L, W, H = 1.80, 1.15, .84
    k.block((0, 0, H / 2), (L - .16, W - .16, H), 'stone_dark', bevel=0, light=(0, .3))
    for y, turn, gaps in ((-W / 2, 0, ((.78, 1.16, .74),)), (W / 2, 180, ())):
        with k.at((0, y, -.02), (0, 0, turn)), k.at((-L / 2, 0, 0)):
            masonry(k, L, H, .24, STONES, stone=(.30, .19), gaps=gaps, moss='moss')
    for x, turn in ((L / 2, 90), (-L / 2, -90)):
        with k.at((x, 0, -.02), (0, 0, turn)), k.at((-W / 2, 0, 0)):
            masonry(k, W, H + .60, .24, STONES, stone=(.28, .19), moss='moss', keep=lambda c, z: z < H - .1 + .60 * (1 - abs(c - W / 2) / (W / 2)) - .12)
    door(k, (.07, -W / 2 - .02, 0), .34, .72, 'plank_grey', arch=False, frame='stone_warm')
    window(k, (-.48, -W / 2 - .12, .50), .22, .20, frame='plank_grey')
    roof(k, (0, 0, H - .02), (L, W, .58), 'turf', 'grass', over=.14, ends=.10, sag=.05)
    for x in (-.55, -.05, .45):     # stones on ropes keep the turf on
        for s in (-1, 1):
            k.rope([(x, 0, H + .74), (x, s * .36, H + .36), (x, s * (W / 2 + .15), H - .02)], .016)
            k.rock((x, s * (W / 2 + .17), H - .12), (.15, .13, .17), 'stone_dark', detail=2)
    with k.at((.66, .02, H + .30)):
        for i in range(3):
            for x, y in ((-.09, -.09), (.09, -.09), (.09, .09), (-.09, .09)):
                k.rock((x, y, .10 + .19 * i), (.22, .22, .21), k.rng.choice(STONES), detail=2, chunky=.42, planes=5)
        k.pool((0, 0, .62), .09, 'dark', sides=8)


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
