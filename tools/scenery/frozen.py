"""Frozen: blue ice, rime and things the cold has caught."""
import math

from .kit import TAU, UP, V, clamp, lumps, polar, rings, step
from .parts import Hull, boughs, icicles, registry

MODELS, model = registry()
ICES = ('ice', 'ice_deep', 'ice_pale')


def shards(k, spots):
    for x, y, high, radius, tilt, yaw, swatch in spots:
        k.crystal((x, y, 0), high, radius, swatch, tilt=tilt, yaw=yaw)


@model('ice_spire')
def ice_spire(k):
    k.crystal((0, 0, 0), 2.75, .40, 'ice', tilt=2, yaw=40, sides=6, tip=.30)
    shards(k, [(.36, -.14, 1.70, .23, 11, -20, 'ice_deep'), (-.36, -.06, 1.42, .22, 13, 190, 'ice_pale'), (.05, -.40, 1.05, .19, 16, -80, 'ice'), (.12, .36, 1.95, .23, 9, 75, 'ice_deep'),
               (-.24, .32, 1.10, .17, 20, 130, 'ice'), (.56, .16, .82, .15, 26, 15, 'ice_pale'), (-.52, -.30, .62, .13, 30, 212, 'ice_deep'), (.40, -.46, .55, .12, 28, -50, 'ice_pale'), (-.10, -.58, .42, .10, 30, -100, 'ice_pale')])


@model('crystal_cluster')
def crystal_cluster(k):
    k.crystal((0, 0, 0), 1.25, .22, 'ice_deep', tilt=3, yaw=60)
    for i in range(13):
        a = i * 137.5 + 20
        t = (i + 1) / 13
        k.crystal(polar(.12 + .20 * t, a), 1.12 - .62 * t + k.rng.uniform(-.1, .1), .17 - .07 * t, ICES[i % 3], tilt=14 + 46 * t, yaw=a)


@model('ice_shard')
def ice_shard(k):
    shards(k, [(0, 0, 1.05, .20, 10, 30, 'ice'), (.20, -.10, .60, .13, 24, -30, 'ice_pale'), (-.18, -.02, .48, .11, 30, 190, 'ice_deep')])


@model('ice_arch')
def ice_arch(k):
    # Cut by the wind into broad facets, thicker at its feet.
    path = [V((1.45 * math.cos(math.pi * t) * -1, .10 * math.sin(t * 5), 1.75 * math.sin(math.pi * t) ** .82 - .12)) for t in [i / 12 for i in range(13)]]
    chips = [[k.rng.uniform(-.10, .10) for _ in range(7)] for _ in range(14)]
    n = len(path)

    def facet(f, q):
        i, j = f * 12.999, q / TAU * 7
        return 1 + chips[int(i)][int(j) % 7] + .42 * (2 * f - 1) ** 4
    ps, us, vs, faces, side = [], [], [], [], V((0, 1, 0))
    ring = []
    for i, c in enumerate(path):
        t = (path[min(i + 1, n - 1)] - path[max(i - 1, 0)]).normalized()
        up = t.cross(side).normalized()
        ring.append([c + (side * math.cos(q) * 1.1 + up * math.sin(q)) * .27 * facet(i / (n - 1), q) for q in [(j + .1) * TAU / 7 for j in range(7)]])
    for i in range(n - 1):
        for j in range(7):
            quad = [ring[i][j], ring[i][(j + 1) % 7], ring[i + 1][(j + 1) % 7], ring[i + 1][j]]
            b = len(ps)
            tone = k.rng.uniform(-.14, .14)
            ps += quad
            us += [j * .35, j * .35 + .3, j * .35 + .3, j * .35]
            vs += [clamp(.12 + .42 * p.z + tone) for p in quad]
            faces.append((b, b + 1, b + 2, b + 3))
    mid = V((0, 0, 0))
    a, b, c = ps[0], ps[1], ps[2]
    if (b - a).cross(c - a).dot((a + b + c) / 3 - (path[0] + path[1]) / 2) < 0:
        faces = [f[::-1] for f in faces]
    k.mesh(ps, faces, 'ice', us, vs, closed=False, shade='flat')
    k.limb([p + UP * .22 for p in path[4:9]], [.03, .17, .20, .16, .03], 'snow', sides=10, steps=14, light=(.45, .98), bump=lambda f, q: .8 + .3 * math.sin(f * 14 + q))
    for i in (4, 5, 6, 7):
        icicles(k, path[i] - UP * .22, path[i + 1] - UP * .22, 4, .34)
    shards(k, [(-1.50, -.34, .62, .14, 18, 220, 'ice_pale'), (-1.68, .10, .80, .15, 14, 170, 'ice_deep'), (1.52, -.32, .74, .15, 16, -50, 'ice_deep'), (1.72, .12, .55, .12, 22, 10, 'ice_pale')])


@model('rime_tree')
def rime_tree(k):
    k.sway = k.tree(2.8, .35, .3)
    k.limb([(0, 0, -.05), (.05, 0, .45), (-.02, 0, .95)], [.17, .12, .10], 'ice_pale', sides=10, bark=.10, light=(.15, .8), bump=lambda f, q: 1 + .5 * max(0, 1 - f * 5) ** 2)
    tips = []
    for i in range(4):
        a = i * 96 + 20
        boughs(k, (-.02, 0, .88), polar(.62, a, .85), .62, .068, 'ice_pale', 2, split=(2, 3), spread=36, up=.30, light=(.25, .95), tips=tips, bark=.06)
    items = []
    for p, d in tips:       # hoar frost grows outward from every twig
        r = k.rng.uniform(.12, .19)
        k.ball(p, (r, r, r * .8), 'snow', detail=2, rough=.22, light=(.35, .95))
        for _ in range(16):
            n = V((k.rng.gauss(0, 1), k.rng.gauss(0, 1), k.rng.gauss(.3, 1))).normalized()
            items.append((p + n * r * .75, n, n.orthogonal(), .11, .035, 'ice_pale', k.rng.uniform(.6, .98), n))
    k.leaves(items, blend=.6)


@model('wave')
def frozen_wave(k):
    # The section of a breaking wave, (depth, height); its lip curls to -Y.
    line = [(.62, 0), (.50, .42), (.34, .84), (.12, 1.20), (-.18, 1.42), (-.52, 1.45), (-.80, 1.28), (-.92, 1.02), (-.86, .84)]
    back = [(-.70, .92), (-.62, 1.08), (-.42, 1.16), (-.20, 1.08), (-.04, .84), (.02, .50), (-.06, .20), (-.22, 0)]
    sec, nx, W = line + back, 13, 1.75
    seed, ps, us, vs, faces = 5.0, [], [], [], []
    grid = []
    for i in range(nx):
        x = -1 + 2 * i / (nx - 1)
        size = (1.0 - .40 * abs(x) ** 2.2) * (1 + .10 * math.sin(i * 2.1))
        grid.append([V((x * W / 2 + .05 * lumps((i, j * .6, 0), seed), y * size + .16 * math.sin(x * 2.2) + .035 * lumps((i * .9, j, 2), seed), z * size - .03 + (.035 * lumps((i, j, 5), seed) if z > 0 else 0))) for j, (y, z) in enumerate(sec)])
    m = len(sec)
    for i in range(nx - 1):
        for j in range(m - 1):
            b = len(ps)
            quad = [grid[i][j], grid[i + 1][j], grid[i + 1][j + 1], grid[i][j + 1]]
            tone = k.rng.uniform(-.10, .10)
            ps += quad
            us += [i * .3, i * .3 + .28, i * .3 + .28, i * .3]
            vs += [clamp(.18 + .46 * p.z + tone + (-.12 if j >= 9 else 0)) for p in quad]
            faces.append((b, b + 1, b + 2, b + 3))
    n = (ps[1] - ps[0]).cross(ps[2] - ps[0])
    if n.y < 0:
        faces = [f[::-1] for f in faces]
    k.mesh(ps, faces, 'ice', us, vs, closed=False, shade='flat')
    for i, turn in ((0, 1), (nx - 1, -1)):      # its two ends
        ring = grid[i]
        for j in range(m // 2):
            quad = [ring[j], ring[j + 1], ring[m - 2 - j], ring[m - 1 - j]]
            quad = quad if turn < 0 else quad[::-1]
            if (quad[1] - quad[0]).cross(quad[2] - quad[0]).x * turn > 0:
                quad = quad[::-1]
            k.mesh(quad, [(0, 1, 2, 3)], 'ice_deep', [.1, .1, .5, .5], [clamp(.3 + .45 * p.z) for p in quad], closed=False, shade='flat')
    for i in range(nx - 1):         # foam caught along the crest, and drips off the lip
        a, b = grid[i][5].lerp(grid[i][4], .5), grid[i + 1][5].lerp(grid[i + 1][4], .5)
        k.ball(a.lerp(b, .5) + UP * .015, (.17, .20 + .07 * math.sin(i * 2), .085), 'snow', rough=.30, light=(.4, .98), hint=UP)
        icicles(k, grid[i][8], grid[i + 1][8], 2, .40, thick=.034)


@model('glacier_slabs')
def glacier_slabs(k):
    for x, y, z, w, d, h, rx, ry, rz, c in ((0, 0, .16, 1.65, 1.25, .40, 3, -7, 8, 'ice_deep'), (.10, .06, .50, 1.38, 1.02, .34, -5, 9, -14, 'ice'), (-.10, .04, .84, 1.04, .84, .30, 6, -11, 24, 'ice_deep'), (.06, .02, 1.14, .66, .56, .26, -4, 8, 50, 'ice')):
        with k.at((x, y, z), (rx, ry, rz)):
            k.rock((0, 0, 0), (w, d, h), c, detail=3, chunky=.36, rough=.13, planes=9, top='snow', thick=.055, start=.55, light=(.05, .95))
    shards(k, [(.92, -.42, .50, .13, 20, -40, 'ice_pale'), (-.84, -.46, .40, .11, 24, 220, 'ice')])


@model('icebound_ship')
def icebound_ship(k):
    with k.at((0, .02, .10), (13, -9, 0)):
        h = Hull(2.7, 1.05, .74, stern=.62, rise=.35, sheer=.42)
        hole = lambda s, t, side: not (side < 0 and .02 < s < .32 and .38 < t < .85)
        h.build(k, ('plank_dark', 'plank_grey', 'plank_dark'), strakes=7, keep=hole, rail='plank_grey', keel='plank_dark', ns=22)
        k.block((-.02, 0, .50), (2.0, .72, .04), 'plank_grey', bevel=.01, wear=.01)
        for i in range(5):       # the stern board
            z = .28 + .13 * i
            w = .62 * (.55 + .12 * i)
            k.block((-1.24 - .012 * i, 0, z), (.05, w * 1.02, .125), 'plank_dark', bevel=.01)
        k.limb([(.12, 0, .45), (.10, .02, 1.2), (.14, .0, 1.86)], [.07, .06, .055], 'bark_grey', sides=10, cut='endgrain')
        k.limb([(.16, -.70, 1.36), (.14, 0, 1.52), (.12, .72, 1.70)], [.03, .04, .03], 'bark_grey', sides=7)
        k.limb([(.55, -.28, .52), (.72, .28, .60), (.60, .74, .86)], [.05, .045, .04], 'bark_grey', sides=8, cut='endgrain')
        k.limb([(1.15, 0, .82), (1.55, 0, 1.02), (1.82, 0, 1.12)], [.055, .042, .022], 'bark_grey', sides=7)
        # What the wind has left of the sail.
        n, m, ps, us, vs = 8, 7, [], [], []
        for i in range(n + 1):
            for j in range(m + 1):
                y, t = -.62 + 1.22 * i / n, j / m
                L = .82 * (1 - .45 * abs(math.sin(i * 1.9 + .6)))
                ps.append(V((.18 + .20 * math.sin(t * 2.4) + .04 * math.sin(i * 1.7), y, 1.36 + .25 * (y + .62) / 1.0 - L * t)))
                us.append(y * 1.2)
                vs.append(.80 - .4 * t + .1 * math.sin(i * 1.7))
        f = [(i * (m + 1) + j, (i + 1) * (m + 1) + j, (i + 1) * (m + 1) + j + 1, i * (m + 1) + j + 1) for i in range(n) for j in range(m)]
        k.mesh(ps, f, 'cloth_cream', us, vs, closed=False)
        k.mesh([p - V((.008, 0, 0)) for p in ps], [q[::-1] for q in f], 'cloth_cream', us, [v - .2 for v in vs], closed=False)
        k.pillow((-.62, .02, .52), (.98, .62), .13, 'snow')
        k.pillow((.56, .04, .52), (.66, .54), .10, 'snow')
        for s in (-1, 1):
            icicles(k, h.at(-.8, 1, s, .05), h.at(.1, 1, s, .05), 9, .26)
            icicles(k, h.at(.1, 1, s, .05), h.at(.85, 1, s, .05), 7, .26)
    for x, y, high, r, tilt, yaw, c in ((1.10, -.42, .85, .20, 24, -50, 'ice'), (.52, -.66, .58, .17, 30, -80, 'ice_pale'), (-.12, -.68, .74, .19, 26, -100, 'ice_deep'), (-.80, -.60, .60, .17, 28, 230, 'ice'), (-1.32, -.20, .74, .18, 26, 190, 'ice_pale'),
                                         (-1.10, .52, .85, .20, 24, 130, 'ice_deep'), (-.30, .66, .62, .17, 28, 95, 'ice'), (.52, .62, .80, .19, 24, 70, 'ice_pale'), (1.22, .34, .70, .18, 26, 30, 'ice_deep'), (1.50, -.05, .50, .15, 34, 0, 'ice')):
        k.crystal((x, y, 0), high * 1.05, r * 1.35, c, tilt=tilt * .8, yaw=yaw)
    for a in range(9):
        k.rock(V((1.14 * math.cos(a * .7), .48 * math.sin(a * .7), .12)), (.86, .66, .52), ICES[a % 3], detail=2, chunky=.5, top='snow', thick=.04, start=.6)


@model('mammoth_skull')
def mammoth_skull(k):
    with k.at((0, .10, -.18), (-14, 0, 0)):
        k.ball((0, .16, .90), (.46, .44, .46), 'bone', detail=3, rough=.08, light=(.1, .95))
        k.ball((0, .02, .66), (.40, .36, .34), 'bone', detail=3, rough=.08, light=(.1, .9))
        for s in (-1, 1):
            k.limb([(s * .17, -.12, .66), (s * .20, -.34, .42), (s * .20, -.46, .22)], [.20, .165, .13], 'bone', sides=11, steps=9, light=(.15, .9))
            k.ball((s * .275, -.18, .72), (.115, .10, .125), 'dark', detail=2)
            k.ring((s * .285, -.20, .72), .125, .035, 'bone', rot=(78, 0, s * 38), count=16, sides=6, light=(.3, .95))
            k.limb([(s * .40, .02, .62), (s * .52, -.05, .52), (s * .42, .18, .42)], [.06, .075, .05], 'bone', sides=8)
            tusk = [(s * .20, -.40, .30), (s * .36, -.78, .10), (s * .74, -1.10, .16), (s * .98, -1.12, .52), (s * .86, -.98, .88)]
            k.limb(tusk, [.105, .10, .088, .062, .012], 'bone', sides=12, steps=26, light=(.12, .98), bump=lambda f, q: 1 + .025 * math.sin(f * 70))
        k.ball((0, -.265, .60), (.12, .07, .15), 'dark', detail=2)
        for i in range(5):
            k.ball(((i - 2) * .06, -.44 + .02 * abs(i - 2), .20), (.035, .04, .05), 'bone', detail=1)
    k.ball((0, .28, 1.135), (.33, .28, .10), 'snow', rough=.14, light=(.45, .98), hint=UP)
    icicles(k, (-.30, -.26, .40), (.30, -.26, .40), 6, .20)


@model('icicle_curtain')
def icicle_curtain(k):
    """Hangs below its own origin: set it on the brink of a tile."""
    k.rock((0, -.02, -.02), (2.05, .40, .26), 'ice', detail=4, chunky=.32, rough=.14, planes=8, light=(.05, .95))
    k.pillow((0, -.02, .06), (2.02, .40), .13, 'snow')
    for y, n, long, c in ((-.13, 15, .92, 'ice_pale'), (0, 14, 1.18, 'ice'), (.10, 11, .80, 'ice_deep')):
        for i in range(n):
            x = -.94 + 1.88 * (i + k.rng.uniform(.2, .8)) / n
            L = long * (.45 + .55 * abs(math.sin(x * 2.3 + 1.0))) * k.rng.uniform(.6, 1.1)
            w = .030 + .045 * L
            p = V((x, y + k.rng.uniform(-.03, .03), -.06))
            k.limb([p, p - UP * L * .35, p - UP * L * .72, p - UP * L], [w * 1.25, w * .85, w * .42, .003], c, sides=7, steps=8, light=(.98, .25), grain='up', caps=(True, False), bump=lambda f, q: 1 + .10 * math.sin(f * 22 + q))


@model('shard_ring')
def shard_ring(k):
    """Hovers: nothing of it touches the ground."""
    def gem(at, high, radius, swatch, rot):
        with k.at(at, rot):
            n = 6
            wide = [k.rng.uniform(.85, 1.12) for _ in range(n)]
            rim = [V((math.cos(j * TAU / n) * radius * w, math.sin(j * TAU / n) * radius * w, high * k.rng.uniform(-.06, .10))) for j, w in enumerate(wide)]
            ps, us, vs, faces = [], [], [], []
            for tip, tone in ((UP * high * .62, 1.0), (UP * high * -.62, .02)):
                for j in range(n):
                    b, facet = len(ps), k.rng.uniform(-.12, .12)
                    ps += [rim[j], rim[(j + 1) % n], tip]
                    us += [j * .4, j * .4 + .35, j * .4 + .17]
                    vs += [clamp(.5 + facet), clamp(.5 + facet), clamp(tone + facet)]
                    faces.append((b, b + 1, b + 2) if tone > .5 else (b + 1, b, b + 2))
            k.mesh(ps, faces, swatch, us, vs, shade='flat')
    gem((0, 0, 1.0), 1.25, .27, 'ice', (4, 5, 0))
    for i in range(9):
        a = i * 40 + 8
        gem(polar(.82 + .07 * math.sin(i * 2), a, .86 + .20 * math.sin(i * 1.7)), .40 + .12 * math.sin(i * 2.7), .105, ICES[i % 3], (k.rng.uniform(-22, 22), 18, a))
    for i in range(7):
        gem(polar(.52, i * 51 + 30, 1.05 + .30 * math.sin(i * 2.2)), .17, .05, 'ice_pale', (k.rng.uniform(-40, 40), k.rng.uniform(-40, 40), 0))
