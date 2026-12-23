"""Anywhere: things that suit every biome, on the ground, over it or hung from its edge."""
import math

from .kit import TAU, UP, V, clamp, polar, rings, spline, step
from .parts import registry

MODELS, model = registry()


@model('rock_spire')
def rock_spire(k):
    z = -.15
    for i, (w, h) in enumerate(((1.35, .95), (1.14, .85), (.98, .85), (.80, .80), (.62, .62))):
        k.rock((.06 * math.sin(i * 1.9), .05 * math.sin(i * 2.7 + 1), z + h / 2), (w, w * .86, h * 1.42), ('stone', 'stone_dark', 'stone', 'stone_dark', 'stone')[i], detail=4, chunky=.42, planes=11, rough=.13, rot=i * 24, top='moss' if i in (1, 4) else None, thick=.05, start=.62)
        z += h * .92
    k.rock((.74, -.34, .52), (.66, .58, 1.40), 'stone_dark', detail=4, chunky=.45, planes=10, rough=.13, top='moss', thick=.05, start=.55)
    k.rock((-.66, -.32, .26), (.56, .50, .78), 'stone', detail=3, chunky=.48, planes=9, rough=.13, top='moss', thick=.04, start=.6)
    k.rock((.30, -.72, .10), (.34, .30, .30), 'stone', detail=2)


@model('hanging_vines')
def hanging_vines(k):
    """Hangs below its own origin: set it on the brink of a tile."""
    k.sway = lambda p: .55 * step(-.1, -1.1, p.z)
    items = []
    front = V((0, -1, .25))
    greens = ('leaf_ivy', 'leaf_jungle', 'leaf_deep')
    # A low scalloped lip and alternating long and short, continuous runners.
    blooms = {0: 6, 2: 4, 3: 7, 5: 6, 7: 4}
    for i, length in enumerate((.91, .53, 1.15, .72, .42, 1.02, .62, .87)):
        x = (i - 3.5) * .26
        y = -.23 - .083 * (i % 3)
        k.ball((x, -.005, .03), (.22, .33, .105), greens[i % 3], detail=1, rough=.08)
        for j in range(6):
            a = 60 * j + i * 37
            items.append((V((x, -.03, .106)), polar(1, a, -.12), UP, .285, .19,
                          greens[(i + j) % 3], k.rng.uniform(.47, .78), UP))
        count = round(length / .135)
        path = [(x, -.08, .055), (x, y + .035, .02)]
        for j in range(count + 1):
            path.append((x + .048 * math.sin(1.1 * j + i * 2), y, -.045 - length * j / count))
        stem = k.limb(path, [.024, .019, .011], 'vine', sides=5, smooth=False, caps=(False, True))
        for j, p in enumerate(stem[2:]):
            side = 1 if (i + j) % 2 else -1
            size = .27 - .095 * j / count
            reach = k.rng.uniform(.46, .96)
            items.append((p, V((side * reach, -.43, -.85)), front, size, size * .70,
                          greens[(i + j // 2) % 3], k.rng.uniform(.43, .76), front))
        if i in blooms:
            tint = ('petal_pink', 'petal_white', 'petal_violet')[i % 3]
            p = stem[blooms[i]]
            bud = p + V((0, -.055, 0))
            k.limb([p, bud], .012, 'vine', sides=4, caps=(False, True))
            k.flower(bud, .108, tint, face=front)
    k.leaves(items, blend=.55, flutter=.055)
    k.separate_flat_uvs()


@model('dangling_roots')
def dangling_roots(k):
    """Hangs below its own origin: set it on the brink of a tile."""
    for i in range(9):          # they come over the edge out of the soil
        x = -.86 + .215 * i + k.rng.uniform(-.05, .05)
        w = k.rng.uniform(.045, .085)
        L = k.rng.uniform(.75, 1.35)
        s = k.rng.uniform(-.22, .22)
        y = k.rng.uniform(-.24, -.16)
        path = [(x - s * .4, .22, .015), (x - s * .15, .02, .045), (x, y, -.02), (x + s * .4, y - .06, -L * .35), (x + s * .1, y - .02, -L * .70), (x + s, y - .06 * math.sin(i), -L)]
        k.limb(path, [w * .55, w * .95, w, w * .72, w * .42, .005], ('bark', 'bark_dark')[i % 3 == 1], sides=8, steps=20, bark=.14, light=(.12, .95))
        for j in range(3):
            t = .30 + .2 * j
            p = V(path[3]).lerp(V(path[4]), j / 2)
            d = V((k.rng.choice((-1, 1)) * k.rng.uniform(.12, .28), k.rng.uniform(-.12, .05), -k.rng.uniform(.22, .48)))
            k.limb([p, p + V((d.x * .7, d.y, d.z * .3)), p + d], [w * .34, w * .24, .003], ('bark', 'bark_dark')[i % 3 == 1], sides=5, steps=8, bark=.12, light=(.15, .9))
    k.limb([(-1.0, .10, .01), (-.5, -.02, .04), (0, .06, .03), (.5, -.03, .045), (1.0, .08, .01)], [.03, .055, .06, .055, .02], 'bark', sides=8, steps=22, bark=.14)
    for x, y, r in ((-.62, -.06, .20), (.05, .02, .24), (.66, -.04, .18)):
        k.ball((x, y, .045), (r, r * .6, .055), 'moss', rough=.35, light=(.1, .8), hint=UP)


@model('rope_bridge')
def rope_bridge(k):
    L = 2.0         # half its length
    deck = lambda x: .50 - .34 * (1 - (x / L) ** 2)
    rail = lambda x: 1.02 - .44 * (1 - (x / L) ** 2)
    for x in (-L, L):
        for y in (-.42, .42):
            k.limb([(x, y, -.05), (x + .02, y, 1.22)], [.080, .068], 'bark_dark', sides=9, steps=4, bark=.06, cut='endgrain')
            for z in (.985, 1.02, 1.055, .50, .53):
                k.ring((x + .015, y, z), .082, .017, 'rope', count=9, sides=4)
        k.beam((x, -.50, .42), (x, .50, .42), .09, 'plank_dark', wear=.01)
    n = 24
    for i in range(n):
        x = -L + .10 + (2 * L - .20) * (i + .5) / n
        if i == 15:
            continue
        slope = math.degrees(math.atan(.68 * x / L ** 2))
        k.block((x, k.rng.uniform(-.02, .02), deck(x)), (.128, .80 + k.rng.uniform(-.04, .04), .04),
                ('plank', 'plank_pale', 'plank_grey')[i % 3], rot=(k.rng.uniform(-2.5, 2.5), -slope, k.rng.uniform(-4, 4)),
                grain=1, bevel=.010, wear=.008, cuts=0)
    # Sample the rails at every suspension tie. The same stations put the
    # ends of each tie on both cables without extra rope subdivisions.
    xs = [-L + 2 * L * i / 12 for i in range(13)]
    for y in (-.42, .42):
        upper = [(x, y, rail(x)) for x in xs]
        lower = [(x, y * .80, deck(x) - .027) for x in xs]
        for path, radius in ((upper, .022), (lower, .020)):
            k.limb(path, radius, 'rope', sides=6, smooth=False, caps=(False, False), scale=.35)
        for a, b in zip(upper[1:-1], lower[1:-1]):
            k.limb([a, (a[0], y * .97, (a[2] + b[2]) / 2), b], .010, 'rope',
                   sides=4, smooth=False, caps=(False, False), scale=.35)
    k.separate_flat_uvs()


def balloon(k, colors=('cloth_red', 'cloth_cream', 'cloth_yellow', 'cloth_cream')):
    Z, R = 2.22, .98
    n, m = 16, 15
    prof = []
    for i in range(m + 1):      # from the crown down to the mouth
        t = i / m
        a = math.pi * .5 - t * math.pi * .5 * 1.0
        if t < .55:
            q = t / .55 * math.pi / 2
            prof.append((R * math.sin(q), Z + R * 1.0 * math.cos(q)))
        else:
            s = (t - .55) / .45
            prof.append((R * (1 - .80 * s ** 1.35), Z - 1.12 * s))
    for g in range(n):
        a0, a1 = 360 * g / n, 360 * (g + 1) / n
        ps, us, vs = [], [], []
        for i, (r, z) in enumerate(prof):
            for j in range(5):
                f = j / 4
                puff = 1 + .045 * math.sin(math.pi * f) * min(1, i / 3)
                ps.append(polar(max(r, .004) * puff, a0 + (a1 - a0) * f, z))
                us.append(f * .5 + g * .3)
                vs.append(clamp(.96 - .60 * i / m + .16 * math.sin(math.pi * f)))
        f = [(i * 5 + j, i * 5 + 5 + j, i * 5 + 6 + j, i * 5 + 1 + j) for i in range(m) for j in range(4)]
        k.mesh(ps, f, colors[g % len(colors)], us, vs, closed=False)
    k.turned([(prof[-1][0] * 1.0, prof[-1][1] + .01), (prof[-1][0] * .97, prof[-1][1] + .16)], 'dark', sides=18, caps=False, light=(.1, .4))
    k.pool((0, 0, prof[-1][1] + .10), prof[-1][0] * .97, 'glow_fire', sides=18, light=(.3, .8))
    k.ring((0, 0, prof[-1][1]), prof[-1][0], .020, 'rope', count=24, sides=6)
    k.ring((0, 0, Z - .02), R * 1.045, .022, 'gold', count=48, sides=6)
    k.ball((0, 0, Z + R), (.13, .13, .035), 'gold', detail=2)
    for i in range(16):         # bunting under the belt
        a = i * 22.5 + 11
        k.limb([polar(R * 1.05, a - 11, Z - .03), polar(R * 1.045, a, Z - .13), polar(R * 1.05, a + 11, Z - .03)], .020, 'cloth_red', sides=6, steps=8, light=(.3, .95))
    basket(k)
    for i in range(8):
        a = i * 45 + 22.5
        c = polar(.31, a, .47)
        k.rope([c, polar(prof[-1][0], a, prof[-1][1])], .011)
    k.turned([(.05, .62), (.07, .66), (.07, .78), (.03, .80)], 'steel', sides=10, light=(.3, .95))
    k.limb([(-.29, 0, .60), (.29, 0, .60)], .014, 'iron', sides=6)


def basket(k):
    n = 9
    for r in range(n):          # woven bands
        z = .03 + .046 * r
        w = .52 + .012 * r
        for i in range(4):
            with k.at((0, 0, z), (0, 0, i * 90)):
                k.block((0, -w / 2, 0), (w + .02, .035, .052), ('bark_palm', 'plank_pale')[(r + i) % 2], bevel=.012, light=(.2, .9))
    for i in range(4):
        with k.at(rot=(0, 0, i * 90)):
            for x in (-.16, 0, .16):
                k.block((x, -.285, .21), (.035, .03, .40), 'bark_palm', grain=2, bevel=.008, light=(.3, .95))
            k.limb([(-.33, -.33, .45), (.33, -.33, .45)], .036, 'cloth_red', sides=8, light=(.3, .95))
            k.limb([(.06, -.32, .43), (.06, -.355, .34)], .008, 'rope', sides=4)
            k.ball((.06, -.365, .26), (.055, .050, .085), 'cloth_cream', detail=2, light=(.15, .85))
    k.block((0, 0, .05), (.50, .50, .04), 'plank_dark', bevel=0)


@model('hot_air_balloon')
def hot_air_balloon(k):
    balloon(k)


@model('hot_air_balloon_blue')
def hot_air_balloon_blue(k):
    balloon(k, ('cloth_blue', 'cloth_cream', 'cloth_violet', 'cloth_cream'))


def sky_lantern(k, at, size=1.0, tilt=(0, 0), swatch='glow_lamp'):
    with k.at(at, (tilt[0], tilt[1], k.rng.uniform(0, 60)), size):
        soft = lambda i, q: 1 + .035 * math.cos(q * 6)
        k.turned([(.155, .0), (.185, .10), (.205, .24), (.195, .36), (.14, .44), (.06, .475), (.002, .48)], swatch, sides=18, light=(.98, .38), climb=.95, bump=soft, caps=False)
        k.ring((0, 0, .0), .156, .013, 'plank', count=18, sides=5)
        for i in range(2):
            k.limb([polar(.15, i * 90, 0), polar(.15, i * 90 + 180, 0)], .006, 'iron', sides=4)
        k.ball((0, 0, .02), (.035, .035, .03), 'glow_fire', detail=1, light=(.5, 1))


@model('floating_lanterns')
def floating_lanterns(k):
    """Hovers: nothing of it touches the ground."""
    for x, y, z, s, a, b, c in ((-.50, .10, 1.28, 1.05, 4, -6, 'glow_lamp'), (.12, .34, 1.72, .84, -5, 4, 'glow_lamp'), (.58, -.02, 1.12, .92, 6, 5, 'glow_fire'), (.02, -.34, .66, 1.12, -4, 3, 'glow_lamp'), (-.68, -.36, .58, .70, 5, 6, 'glow_fire'), (.74, .40, 1.86, .62, 3, -5, 'glow_lamp')):
        sky_lantern(k, (x, y, z), s, (a, b), c)


@model('floating_lantern')
def floating_lantern(k):
    """Hovers: nothing of it touches the ground."""
    sky_lantern(k, (0, 0, .70), 1.0, (3, -3))


def links(k, a, b, size=.115, thick=.022):
    """A chain from a to b, each link turned against the last."""
    a, b = V(a), V(b)
    d = b - a
    n = max(2, round(d.length / (size * 1.42)))
    q = [math.degrees(e) for e in d.to_track_quat('Z', 'X').to_euler()]
    for i in range(n):
        with k.at(a.lerp(b, (i + .5) / n), q):
            with k.at(rot=(0, 0, 90 * (i % 2))):
                h, w = size * .98, size * .58
                pts = [V((w * math.cos(t), 0, h * math.sin(t) * (1 - .10 * abs(math.cos(t))))) for t in [j * TAU / 12 for j in range(13)]]
                k.limb(pts, thick, 'iron', sides=6, steps=13, smooth=False, caps=(False, False), light=(.15, .95))


def anchor_shape(k):
    """The anchor itself, its ring at the origin and its arms below."""
    k.ring((0, 0, -.02), .10, .026, 'iron', rot=(90, 0, 0), count=18, sides=7)
    k.limb([(0, 0, -.12), (0, 0, -.60), (0, 0, -1.10)], [.050, .058, .075], 'iron', sides=9, steps=6, light=(.15, .95))
    k.limb([(-.36, 0, -.24), (0, 0, -.235), (.36, 0, -.24)], [.040, .056, .040], 'plank', sides=9, steps=7)
    for s in (-1, 1):
        k.ring((s * .33, 0, -.24), .046, .012, 'iron', rot=(0, 90, 0), count=12, sides=5)
        k.limb([(0, 0, -1.10), (s * .24, 0, -1.07), (s * .45, 0, -.90), (s * .56, 0, -.66)], [.078, .070, .054, .022], 'iron', sides=9, steps=12, light=(.15, .95))
        c = V((s * .50, 0, -.80))
        d, w = V((s * .38, 0, .92)).normalized(), V((0, 1, 0))
        n = d.cross(w).normalized()
        pts = [c + d * .24, c + w * .115 - d * .05, c - d * .10, c - w * .115 - d * .05]
        up, down = [p + n * .018 for p in pts], [p - n * .018 for p in pts]
        k.mesh(up + down, [(0, 1, 2, 3), (4, 5, 6, 7)] + [(i, (i + 1) % 4, 4 + (i + 1) % 4, 4 + i) for i in range(4)], 'iron', [0, .3, .5, .3] * 2, [.95, .7, .5, .7, .6, .4, .3, .4], shade='flat')


@model('anchor')
def anchor(k):
    """Leaning where it was dropped, its chain in a heap beside it."""
    with k.at((-.10, .22, .98), (-31, 9, 8)):
        anchor_shape(k)
    links(k, (-.10, .20, .95), (.12, .02, .62))
    links(k, (.12, .02, .62), (.36, -.22, .06))
    path = spline([V((.36, -.22, .05)), V((.66, -.36, .04)), V((.80, -.12, .04)), V((.56, .06, .05)), V((.40, -.14, .08)), V((.64, -.26, .11)), V((.98, -.34, .04)), V((1.20, -.10, .04))], 13)
    for a, b in zip(path, path[1:]):
        links(k, a, b, .105)


@model('hanging_anchor')
def hanging_anchor(k):
    """Hangs below its own origin: set it on the brink of a tile."""
    k.limb([(0, .16, -.06), (0, .16, .16)], [.075, .065], 'iron', sides=10)
    k.ball((0, .16, .17), (.095, .095, .045), 'iron')
    k.ring((0, .16, .05), .095, .020, 'iron', count=16, sides=6)
    links(k, (0, .10, .055), (0, -.16, .045))
    links(k, (0, -.19, .03), (0, -.20, -1.02))
    with k.at((0, -.20, -1.06), (0, 5, 24)):
        anchor_shape(k)


@model('chain')
def chain(k):
    """A straight length of chain, hung from its origin, to stretch or repeat."""
    links(k, (0, 0, 0), (0, 0, -1.6))
