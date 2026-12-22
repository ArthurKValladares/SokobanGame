"""Volcanic: basalt, obsidian and fire."""
import math

from .kit import TAU, UP, V, clamp, lumps, polar, rings, step
from .parts import boughs, masonry, registry

MODELS, model = registry()
BASALT = ('basalt', 'basalt_warm')


@model('little_volcano')
def little_volcano(k):
    n, m, seed = 48, 15, 3.0
    ridge = lambda q: .5 + .5 * math.sin(q * 6 + 1.4 * math.sin(q * 2))
    line = [(1.24, -.05), (1.10, .10), (.96, .24), (.84, .38), (.73, .54), (.63, .72), (.54, .92), (.47, 1.12), (.42, 1.27), (.37, 1.31), (.31, 1.26), (.27, 1.16), (.25, 1.05)]
    ps, us, vs = [], [], []
    for i, (r, z) in enumerate(line):
        t = i / (len(line) - 1)
        for j in range(n):
            q = j * TAU / n
            d = V((math.cos(q), math.sin(q), z))
            s = 1 + (.17 * (ridge(q) - .5) * (1 - t) ** .6 + .10 * lumps(d * 1.5, seed) + .05 * lumps(d * 4, seed)) * (1 if i < 8 else .5)
            ps.append(V((math.cos(q) * r * s, math.sin(q) * r * s, z + (.06 * math.sin(q * 3 + 1) + .05 * lumps(d * 2, seed) if i > 5 else 0))))
            us.append(z * 1.1 + q / TAU * 3 % 2)
            vs.append(clamp(.12 + .38 * ridge(q) + .35 * lumps(d * 2.5, seed + 2) + .22 * t - (.35 if i > 10 else 0)))
    faces = rings(len(line), n)
    k.mesh(ps, faces, 'basalt', us, vs, closed=False, shade='auto')
    k.pool((0, 0, 1.13), .29, 'glow_lava', light=(.75, 1), sides=16)
    hit = k.on(ps, faces)
    for a, far, w in ((262, 1.02, .085), (305, .62, .06), (200, .74, .065), (20, .90, .07), (120, .80, .07)):
        path = [polar(.26, a, 1.15), polar(.36, a, 1.29)]
        for i in range(11):
            t = i / 10
            b = a + 9 * math.sin(t * 5 + a) * t
            p, _ = hit(polar(.46 + far * .72 * t, b, 3), (0, 0, -1), .004)
            if p:
                path.append(p)
        k.limb(path, [w * .8, w, w * .9, w * .8, w * 1.2], 'glow_lava', sides=7, steps=22, light=(.35, .95), bump=lambda f, q: 1 + .15 * math.sin(f * 23))
    for a, r, s in ((235, 1.22, .22), (330, 1.18, .26), (165, 1.24, .20), (70, 1.2, .24)):
        k.rock(polar(r, a, s * .2), (s, s * .9, s * .75), 'basalt_warm', detail=2)


def column(k, x, y, high, r, swatch, *, lean=(0, 0), tone=0):
    n, turn = 6, .26 + k.rng.uniform(-.06, .06)
    ps, us, vs, faces = [], [], [], []
    wide = [k.rng.uniform(.94, 1.05) for _ in range(n)]
    cut = k.rng.uniform(-.05, .05), k.rng.uniform(-.05, .05)
    P = lambda j, z, s=1: V((x + lean[0] * z + math.cos(turn + j * TAU / n) * r * wide[j % n] * s, y + lean[1] * z + math.sin(turn + j * TAU / n) * r * wide[j % n] * s, z))
    cracks = sorted(k.rng.uniform(.15, .9) for _ in range(max(1, int(high / .45))))
    levels = [-.05] + [high * c for c in cracks] + [high - .03]
    for j in range(n):
        facet = k.rng.uniform(-.10, .10) + tone
        for z0, z1 in zip(levels, levels[1:]):
            b = len(ps)
            ps += [P(j, z0 - .004), P(j + 1, z0 - .004), P(j + 1, z1, .97), P(j, z1, .97)]
            us += [z0 * .9, z0 * .9, z1 * .9, z1 * .9]
            vs += [clamp(.16 + .34 * z0 / 2 + facet), clamp(.22 + .34 * z0 / 2 + facet), clamp(.34 + .34 * z1 / 2 + facet), clamp(.28 + .34 * z1 / 2 + facet)]
            faces.append((b, b + 1, b + 2, b + 3))
    b = len(ps)
    rim = [P(j, high - .03, .97) for j in range(n)]
    top = [P(j, high + cut[0] * math.cos(j) + cut[1] * math.sin(j), .86) for j in range(n)]
    ps += rim + top
    us += [j * .3 for j in range(n)] * 2
    vs += [.55 + tone] * n + [.86 + tone] * n
    faces += [(b + j, b + (j + 1) % n, b + n + (j + 1) % n, b + n + j) for j in range(n)] + [tuple(b + n + j for j in range(n))]
    k.mesh(ps, faces, swatch, us, vs, closed=False, shade='flat')


@model('basalt_columns')
def basalt_columns(k):
    r = .185
    for i in range(-3, 4):
        for j in range(-2, 4):
            x, y = r * 1.74 * (i + .5 * (j % 2)), r * 1.51 * j
            d = math.hypot(x * .9, (y - .30) * 1.05)
            if d > .98:
                continue
            high = max(.16, 1.95 - 1.45 * d + .18 * math.sin(i * 2.3 + j * 1.7) + (.16 if y > .2 else -.18))
            column(k, x, y - .1, high, r, BASALT[(i * 3 + j) % 2 if (i + j) % 3 else 0], tone=k.rng.uniform(-.05, .06))


@model('basalt_steps')
def basalt_steps(k):
    r = .185
    for i, (x, y, h) in enumerate(((0, 0, .72), (1, 0, .48), (-1, 0, .55), (.5, 1, .95), (-.5, 1, .82), (.5, -1, .34), (-.5, -1, .26), (1.5, 1, .40))):
        column(k, x * r * 1.74, y * r * 1.51, h, r, BASALT[i % 2], tone=k.rng.uniform(-.05, .06))


def cracks(k, at, spots, thick=.02):
    for path in spots:
        k.limb([V(at) + V(p) for p in path], [thick * .4, thick, thick * .8, thick * .3], 'glow_fire', sides=5, steps=11, light=(.4, .9), bump=lambda f, q: 1 + .35 * math.sin(f * 21))


@model('charred_tree')
def charred_tree(k):
    ps = k.limb([(0, 0, -.05), (.04, 0, .5), (-.02, 0, 1.0)], [.21, .15, .125], 'bark_char', sides=13, steps=12, bark=.13, light=(.10, .85), bump=lambda f, q: 1 + .5 * max(0, 1 - f * 6) ** 2)
    for a, up, L in ((15, .85, .64), (140, .8, .68), (255, .7, .60), (60, 2.0, .60)):
        boughs(k, (-.02, 0, .93), polar(.8, a, up), L, .080, 'bark_char', 2, split=(2, 2), spread=38, shrink=.62, up=.25, light=(.10, .85), sides=9)
    for a in (40, 165, 285):
        k.limb([polar(.10, a, .12), polar(.30, a, .04), polar(.48, a + 14, -.07)], [.10, .07, .02], 'bark_char', sides=7, bark=.1, light=(.10, .8))
    # Still alight inside: the splits glow.
    r = lambda z: .165 + .08 * max(0, 1 - z * 3) ** 2 - .045 * min(z, 1)
    for a, z0, z1 in ((262, .06, .82), (285, .30, .98), (236, .22, .62), (300, .05, .34), (80, .15, .8), (170, .3, .9)):
        k.limb([polar(r(z0 + (z1 - z0) * i / 6) * .98, a + 11 * math.sin(i * 1.9 + a), z0 + (z1 - z0) * i / 6) + V((.03 * (z0 + (z1 - z0) * i / 6), 0, 0)) for i in range(7)], [.010, .030, .034, .024, .006], 'glow_fire', sides=5, steps=15, light=(.45, .95), bump=lambda f, q: 1 + .35 * math.sin(f * 21))


@model('obsidian_shards')
def obsidian_shards(k):
    k.crystal((0, 0, 0), 1.75, .27, 'obsidian', tilt=4, yaw=30, sides=5, tip=.42, light=(.05, 1))
    for i in range(12):
        a, t = i * 137.5 + 40, (i + 1) / 12
        k.crystal(polar(.16 + .30 * t, a), 1.45 - 1.02 * t + k.rng.uniform(-.1, .12), .20 - .09 * t, 'obsidian', tilt=9 + 32 * t, yaw=a, tip=.45, light=(.05, 1))


@model('lava_fall')
def lava_fall(k):
    for x, y, z, w, d, h, c in ((-.62, .20, .62, .86, .92, 1.50, 0), (.62, .22, .66, .88, .94, 1.56, 0), (0, .34, .56, .96, .80, 1.42, 1), (-.92, -.14, .26, .56, .56, .72, 1), (.96, -.10, .24, .54, .58, .66, 0),
                                (-.34, .55, 1.12, .80, .56, .60, 1), (.40, .58, 1.14, .84, .56, .58, 0), (0, .02, .30, .80, .40, .80, 0)):
        k.rock((x, y, z), (w, d, h), BASALT[c], detail=4 if h > 1 else 3, chunky=.50, planes=11, rough=.15)
    # The lava comes over the lip and falls in thick folds.
    line = [V((0, .62, 1.33)), V((0, .30, 1.34)), V((0, .02, 1.33)), V((0, -.20, 1.24)), V((0, -.31, 1.02)), V((0, -.35, .70)), V((0, -.38, .36)), V((0, -.46, .10)), V((0, -.62, .035)), V((0, -.82, .02))]
    from .kit import spline
    path = spline(line, 26)
    m, ps, us, vs = 12, [], [], []
    for i, c in enumerate(path):
        t = i / 25
        half = .25 + .05 * math.sin(t * 7) + .15 * step(.80, .97, t)
        ahead = (path[min(i + 1, 25)] - path[max(i - 1, 0)]).normalized()
        n = V((1, 0, 0)).cross(ahead)
        n = -n if n.y > 0 or n.z < -.01 else n
        for j in range(m + 1):
            x = -1 + 2 * j / m
            bulge = .10 * math.sqrt(max(0, 1 - x ** 4)) * (1 + .30 * math.sin(x * 9 + 1.5 * math.sin(t * 6))) - .03
            end = 1 - .55 * step(.86, 1, t) * x * x
            ps.append(V((x * half, 0, 0)) + (c if t < .8 else V((0, path[20].y + (c.y - path[20].y) * end, c.z))) + n * bulge)
            us.append(t * 2.6 + .1 * x)
            vs.append(clamp(.52 + .40 * math.cos(x * 9 + 1.5 * math.sin(t * 6)) - .25 * x ** 6))
    f = [(i * (m + 1) + j, i * (m + 1) + j + 1, (i + 1) * (m + 1) + j + 1, (i + 1) * (m + 1) + j) for i in range(25) for j in range(m)]
    a, b, c = ps[f[150][0]], ps[f[150][1]], ps[f[150][2]]
    if (b - a).cross(c - a).y > 0:
        f = [q[::-1] for q in f]
    k.mesh(ps, f, 'glow_lava', us, vs, closed=False)
    for x, y, s in ((-.62, -.66, .30), (.60, -.70, .26), (-.36, -.94, .20), (.30, -.98, .18), (0, -1.02, .16)):
        k.rock((x, y, s * .2), (s, s * .85, s * .7), 'basalt', detail=2)


@model('dragon_skull')
def dragon_skull(k):
    with k.at((0, .10, .02), (-3, 0, 0)):
        k.ball((0, .34, .52), (.42, .40, .34), 'bone', detail=3, rough=.07)
        k.limb([(0, .30, .56), (0, -.10, .50), (0, -.55, .36), (0, -.92, .28)], [.35, .27, .185, .15], 'bone', sides=16, steps=16, light=(.15, .95), bump=lambda f, q: (1 + .06 * math.sin(f * 30)) * (1 - .12 * abs(math.sin(q))))
        k.limb([(0, .22, .16), (0, -.30, .10), (0, -.82, .07)], [.22, .13, .085], 'bone', sides=12, steps=10, light=(.05, .7))
        for s in (-1, 1):
            k.ball((s * .285, .10, .62), (.115, .15, .115), 'dark')
            k.ball((s * .315, .085, .635), (.055, .065, .055), 'glow_fire', light=(.6, 1))
            k.limb([(s * .14, -.16, .74), (s * .30, .02, .80), (s * .42, .26, .72)], [.035, .065, .04], 'bone', sides=8, steps=8)        # brow
            k.ball((s * .075, -.95, .37), (.040, .070, .035), 'dark', detail=1)
            k.limb([(s * .24, .52, .74), (s * .40, .80, .96), (s * .58, .98, 1.28), (s * .62, .96, 1.60)], [.115, .092, .062, .008], 'horn', sides=11, steps=18, light=(.12, .95), grain='up', bump=lambda f, q: 1 + .07 * math.sin(f * 60))
            k.limb([(s * .38, .42, .56), (s * .60, .62, .64), (s * .80, .66, .84)], [.075, .055, .006], 'horn', sides=9, steps=12, light=(.12, .95), grain='up', bump=lambda f, q: 1 + .07 * math.sin(f * 40))
            k.limb([(s * .34, .22, .34), (s * .46, .44, .30), (s * .60, .54, .34)], [.06, .05, .006], 'horn', sides=8, steps=9, light=(.12, .95), grain='up')
            for i in range(8):
                y = -.90 + .125 * i
                L = (.20, .13, .11, .16, .11, .10, .09, .07)[i]
                x = s * (.115 + .020 * i)
                k.limb([(x, y, .27 + .012 * i), (x * 1.06, y - .012, .27 + .012 * i - L * .6), (x * 1.0, y + .012, .27 + .012 * i - L)], [.032, .022, .003], 'bone', sides=6, steps=5, light=(.5, .98))
                if i % 2:
                    k.limb([(x * .82, y - .05, .12), (x * .84, y - .06, .22)], [.024, .003], 'bone', sides=5, light=(.4, .95))
        for i in range(5):
            y = -.35 + .17 * i
            k.limb([(0, y, .62 + .05 * i), (0, y + .06, .74 + .055 * i)], [.05, .006], 'horn', sides=6, light=(.2, .9))


def flame(k, at, high, radius, lean=(0, 0), swatch='glow_fire'):
    at = V(at)
    q0 = k.rng.uniform(0, TAU)
    tip = at + V((lean[0], lean[1], high))
    mid = at.lerp(tip, .45) + V((math.cos(q0), math.sin(q0), 0)) * radius * .35
    k.limb([at, at.lerp(mid, .5), mid, at.lerp(tip, .75) - V((math.cos(q0), math.sin(q0), 0)) * radius * .2, tip], [radius * .45, radius, radius * .82, radius * .36, .003], swatch, sides=8, steps=12, grain='up', light=(.98, .22), caps=(True, False))


def fire(k, at, size=1.0):
    with k.at(at, size=size):
        flame(k, (0, 0, 0), .62, .14, (.03, 0))
        for i in range(5):
            a = i * 72 + 12
            flame(k, polar(.12, a), .40 + .10 * math.sin(i * 2.4), .095, polar(.05, a + 40)[:2], ('glow_fire', 'glow_lava')[i % 2])


@model('stone_forge')
def stone_forge(k):
    mouth = lambda c, z: not (.24 < c < .76 and z < .42)
    with k.at((-.62, -.50, 0)):
        masonry(k, 1.0, .74, .26, ('stone_dark', 'basalt', 'basalt_warm'), stone=(.26, .19), keep=mouth)
    with k.at((-.62, .30, 0)):
        masonry(k, 1.0, .74, .26, ('stone_dark', 'basalt', 'basalt_warm'), stone=(.28, .19))
    for x in (-.60, .36):
        with k.at((x, -.52, 0), (0, 0, 90)):
            masonry(k, .84, .74, .24, ('stone_dark', 'basalt', 'basalt_warm'), stone=(.27, .19))
    k.block((-.12, -.10, .22), (.86, .72, .44), 'basalt', bevel=0, light=(0, .25))
    k.block((-.12, -.52, .20), (.48, .10, .38), 'glow_fire', bevel=0, light=(.15, .75), cuts=2)
    for i in range(7):      # an arch of cut stones over the mouth
        a = 180 * (i + .5) / 7
        with k.at((-.12 + .32 * math.cos(math.radians(a)), -.60, .30 + .26 * math.sin(math.radians(a))), (0, 90 - a, 0)):
            k.rock((0, 0, 0), (.15, .20, .19), 'stone', detail=2, chunky=.42, planes=4, rough=.08)
    k.block((-.12, -.10, .78), (1.20, 1.02, .12), 'stone_dark', bevel=.035, wear=.03, cuts=3)
    k.block((-.12, -.24, .845), (.62, .50, .03), 'dark', bevel=0)
    for i in range(20):
        a, r = i * 137.5, .30 * math.sqrt((i + .5) / 20)
        s = k.rng.uniform(.09, .14)
        k.rock((-.12 + math.cos(math.radians(a)) * r, -.24 + math.sin(math.radians(a)) * r * .8, .87), (s, s, s * .8), ('glow_fire', 'basalt', 'glow_lava')[i % 3], detail=1)
    fire(k, (-.12, -.22, .88), .62)
    for r in range(8):          # the chimney narrows as it climbs
        z, w = .86 + .19 * r, .62 - .035 * r
        for i in range(4):
            a = 45 + 90 * i + 22 * (r % 2)
            k.rock(V((-.12, .26, z + .06)) + polar(w * .42, a), (w * .62, w * .56, .22), ('stone_dark', 'basalt', 'basalt_warm', 'stone')[(i + r) % 4], detail=2, chunky=.42, planes=5, rough=.09, rot=a)
    k.pool((-.12, .26, 2.40), .13, 'glow_fire', sides=9, light=(.3, .7))
    anvil(k, (.86, -.46, 0))
    with k.at((.66, .22, 0)):       # a trough for quenching
        k.block((0, .02, .15), (.36, .62, .30), 'plank_dark', bevel=.02, cuts=3)
        k.block((0, .02, .295), (.27, .52, .03), 'water', bevel=0, light=(.2, .7))


def anvil(k, at):
    with k.at(at, (0, 0, -16)):
        k.turned([(.20, -.02), (.18, .06), (.178, .28), (.19, .32)], 'bark', sides=14, grain='up', caps=False, bump=lambda i, q: 1 + .05 * math.sin(q * 5))
        k.pool((0, 0, .32), .188, 'endgrain', light=(0, 1), sides=14)
        k.block((0, 0, .35), (.26, .18, .07), 'iron', bevel=.018)
        k.block((0, 0, .42), (.14, .11, .10), 'iron', bevel=.018)
        k.block((.02, 0, .51), (.40, .15, .10), 'steel', bevel=.016, light=(.15, .95))
        k.limb([(-.16, 0, .515), (-.28, 0, .525), (-.42, 0, .55)], [.055, .045, .006], 'steel', sides=9, steps=7)
        k.limb([(.02, -.20, .60), (.10, .10, .60)], .018, 'plank_pale', sides=7)
        k.block((.115, .13, .60), (.16, .07, .075), 'iron', rot=(0, 0, 75), bevel=.012)


@model('anvil')
def one_anvil(k):
    anvil(k, (0, 0, 0))


@model('lava_bomb')
def lava_bomb(k):
    R = .60
    k.ball((0, 0, R * .84), (R * .90,) * 3, 'glow_lava', detail=3, rough=.05, light=(.35, .95))
    n = 26
    for i in range(n):
        z = 1 - 2 * (i + .5) / n
        a, r = i * 137.5, math.sqrt(1 - z * z)
        d = V((math.cos(math.radians(a)) * r, math.sin(math.radians(a)) * r, z))
        s = k.rng.uniform(.88, 1.12)
        with k.at(V((0, 0, R * .84)) + d * R * .90, [math.degrees(e) for e in d.to_track_quat('Z', 'X').to_euler()]):
            k.rock((0, 0, 0), (.40 * s, .36 * s, .20), BASALT[i % 2], detail=3 if z > -.3 else 2, chunky=.55, planes=7, rough=.16, rot=k.rng.uniform(0, 90))
    for x, y, s in ((.70, -.36, .22), (-.66, -.40, .18), (.40, -.72, .15)):
        k.rock((x, y, s * .22), (s, s * .85, s * .7), 'basalt', detail=2)


@model('steam_chimneys')
def steam_chimneys(k):
    for x, y, h, r, lit in ((0, .08, 1.30, .30, 1), (.48, -.06, .88, .24, 1), (-.44, .02, .72, .22, 0), (.14, -.42, .50, .19, 1), (-.26, -.40, .32, .15, 0)):
        seed = k.rng.uniform(0, 9)
        rows, prof = 10, []
        for i in range(rows + 1):
            t = i / rows
            prof.append((r * (1.35 - .55 * t + .10 * math.sin(t * 13 + seed)), h * t - .04))
        prof += [(r * .86, h - .01), (r * .62, h - .02), (r * .50, h - .10), (r * .46, h - .22)]
        with k.at((x, y, 0), (k.rng.uniform(-4, 4), k.rng.uniform(-4, 4), 0)):
            k.turned(prof, 'sulfur', sides=18, climb=.75, light=(.02, 1), crisp=70, caps=False, bump=lambda i, q, s=seed: 1 + .07 * math.sin(q * 4 + i * .8 + s) + .05 * math.sin(q * 9 - i + s))
            k.pool((0, 0, h - .15), r * .52, 'glow_fire' if lit else 'dark', sides=12, light=(.35, .9))
    for x, y, s in ((.72, -.36, .20), (-.70, -.22, .22), (.42, -.62, .15)):
        k.rock((x, y, s * .22), (s, s * .85, s * .7), 'basalt_warm', detail=2)


@model('fire_brazier')
def fire_brazier(k):
    for i in range(3):
        a = i * 120 + 90
        k.limb([polar(.40, a, -.03), polar(.30, a, .22), polar(.10, a, .52), polar(.24, a, .80), polar(.40, a, .92)], [.036, .030, .030, .028, .022], 'iron', sides=7, steps=15)
        k.ball(polar(.42, a, .015), (.055, .055, .035), 'iron', detail=1)
        k.ball(polar(.42, a, .945), .042, 'iron', detail=1)
    k.ring((0, 0, .52), .115, .022, 'iron', count=16, sides=5)
    k.turned([(.04, .58), (.18, .60), (.32, .70), (.385, .84), (.41, .86), (.40, .90), (.355, .89), (.30, .76), (.15, .68)], 'iron', sides=20, light=(.05, .95), crisp=60)
    k.ring((0, 0, .80), .372, .018, 'gold', count=22, sides=5)
    k.pool((0, 0, .80), .33, 'glow_fire', sides=16, light=(.1, .6))
    for i in range(16):
        a, r = i * 137.5, .28 * math.sqrt((i + .5) / 16)
        s = k.rng.uniform(.10, .15)
        k.rock(polar(r, a, .84), (s, s, s * .8), ('basalt', 'glow_lava', 'basalt')[i % 3], detail=1)
    fire(k, (0, 0, .82), 1.0)
