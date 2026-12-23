"""Desert: cactus, adobe and things half lost to the sand."""
import math

from .kit import TAU, UP, V, clamp, polar, rings, spline
from .parts import boughs, door, face, grove_palm, palm, pot, registry, window

MODELS, model = registry()


def spines(k, spots, size=.07):
    """Little stars of pale needles at (place, outward)."""
    items = []
    for p, n in spots:
        x = n.orthogonal().normalized()
        y = n.cross(x)
        turn = k.rng.uniform(0, TAU)
        for i in range(3):
            q = turn + i * TAU / 3
            d = n * .75 + (x * math.cos(q) + y * math.sin(q)) * .8
            items.append((p, d, n, size, size * .16, 'spine', .85, n))
    k.leaves(items, blend=.7, flutter=0)


def thorn(k, p, d, side, size):
    """A short ivory point with its broad end buried in the rib."""
    up = d.cross(side)
    ring = [p + (side * math.cos(t * TAU / 4) + up * math.sin(t * TAU / 4)) * (.065 * size) for t in range(4)]
    k.mesh(ring + [p + d * (size * .22)], [(j, (j + 1) % 4, 4) for j in range(4)],
           'spine', [.05, .35, .65, .95, .5], [.35, .46, .49, .48, .97], shade='flat')


def column(k, path, radius, *, ribs=11, flowers=(), gap=.26, swatch='cactus', compact=False):
    """A ribbed cactus stem with a rounded top."""
    stem = spline(path, (len(path) - 1) * 2 + 2 if compact else max(8, len(path) * 5))
    d = (stem[-1] - stem[-2]).normalized()
    dome = [math.radians(a) for a in (24, 47, 67, 81)] if compact else [math.pi / 2 * i / 6 for i in range(1, 7)]
    whole = stem + [stem[-1] + d * radius * .95 * math.sin(a) for a in dome]
    size = [.90 + .10 * min(1, i / 4) for i in range(len(stem))] + [max(math.cos(a), .02) for a in dome]
    n = len(whole) - 1
    k.limb(whole, radius, swatch, sides=ribs * (3 if compact else 4), steps=n + 1, smooth=False,
           light=(.10, .95), grain='up', caps=(True, compact), turns=ribs // 2,
           cut=swatch if compact else None,
           bump=lambda f, q: size[round(f * n)] * (.90 + .17 * abs(math.cos(q * ribs / 2)) ** 1.6))
    for a, r, c in flowers:
        turn = UP.rotation_difference(d)
        height = radius * .95 * math.sqrt(max(0, 1 - r * r))
        p = stem[-1] + turn @ polar(radius * r, a, height + (-.009 if compact else .01))
        k.flower(p, .14 if compact else .115, c, face=p - stem[-1] + d * radius * .4, petals=7, cup=.75)
    path = stem
    spots = []
    side = None
    for i in range(1, len(path) - 1):
        t = (path[i + 1] - path[i - 1]).normalized()
        side = (t.orthogonal() if side is None else side - t * side.dot(t)).normalized()
        up = t.cross(side)
        if compact and t.z < .90:
            continue
        for j in range(ribs):
            if (i + j) % (3 if compact else 2):
                continue
            q = j * TAU / ribs
            n = side * math.cos(q) + up * math.sin(q)
            if compact:
                thorn(k, path[i] + n * radius * size[i] * .97, n, t, .36)
            else:
                spots.append((path[i] + n * radius * 1.05, n))
    if not compact:
        spines(k, spots)
    return path


@model('saguaro')
def saguaro(k):
    column(k, [(0, 0, -.05), (0, 0, .9), (.02, 0, 1.8), (0, 0, 2.55)], .27, ribs=9, compact=True,
           flowers=((20, .45, 'petal_pink'), (140, .48, 'petal_white'), (255, .44, 'petal_pink')))
    column(k, [(-.20, 0, 1.02), (-.48, -.02, 1.02), (-.65, -.02, 1.2), (-.67, 0, 1.55), (-.66, 0, 2.0)],
           .165, ribs=7, compact=True, flowers=((230, .25, 'petal_pink'),))
    column(k, [(.20, -.02, .82), (.48, -.06, .82), (.68, -.06, .98), (.70, -.05, 1.25), (.69, -.05, 1.62)],
           .16, ribs=7, compact=True, flowers=((0, .2, 'petal_pink'),))
    column(k, [(.10, .18, 1.35), (.16, .39, 1.38), (.22, .52, 1.55), (.22, .52, 1.95)], .13, ribs=6, compact=True)
    k.separate_flat_uvs()


@model('young_saguaro')
def young_saguaro(k):
    column(k, [(0, 0, -.05), (0, 0, .5), (.01, 0, 1.25)], .22, ribs=11, flowers=((30, .5, 'petal_pink'), (200, .5, 'petal_white')))
    column(k, [(.14, 0, .52), (.36, -.02, .52), (.44, -.02, .66), (.44, -.02, .90)], .12, ribs=8)


def pad(k, at, size, *, lean=0, turn=0, roll=0, fruit=0, swatch='cactus'):
    """One flat pad of a prickly pear, growing up from `at`; size (wide, high)."""
    with k.at(at, (0, 0, turn)), k.at(rot=(lean, roll, 0)):
        w, h = size
        ps, us, vs = [], [], []
        n, m = 11, 16
        for i in range(n + 1):
            a = -math.pi / 2 + math.pi * i / n
            for j in range(m):
                q = j * TAU / m
                r = math.cos(a)
                egg = 1 - .22 * math.sin(a)*-1
                x, y = r * math.cos(q) * w / 2 * egg, r * math.sin(q) * (.055 + .03 * h)
                ps.append(V((x, y, h / 2 * (1 + math.sin(a)))))
                us.append(j / m * 2)
                vs.append(clamp(.25 + .5 * i / n + .22 * abs(math.cos(q)) ** 3))
        k.mesh(ps, rings(n + 1, m), swatch, us, vs)
        spots = []
        for i in range(3, 10, 2):
            for s in (-1, 1):
                for x in (-.30, 0, .30):
                    a = -math.pi / 2 + math.pi * i / n
                    dx = x + .14 * (i % 4 == 1)
                    if abs(dx) < math.cos(a) * .52:
                        y = (.055 + .03 * h) * math.sqrt(max(0, math.cos(a) ** 2 - (2 * dx) ** 2 * .9))
                        spots.append((V((dx * w, s * y, h / 2 * (1 + math.sin(a)))), V((0, s, .2))))
        spines(k, spots, .055)
        for i in range(fruit):
            a = math.pi / 2 + (i - (fruit - 1) / 2) * .42
            p = V((math.cos(a) * w / 2 * 1.12, 0, h / 2 * (1 + math.sin(a))))
            d = V((math.cos(a), 0, math.sin(a)))
            k.limb([p - d * .02, p + d * .06, p + d * .13], [.026, .046, .034], 'petal_red', sides=8, steps=6, grain='up', light=(.25, .85))
            if i % 2 == 0:
                k.flower(p + d * .13, .085, 'petal_yellow', face=d, petals=6, cup=.8)
        return k.T.copy()


@model('prickly_pear')
def prickly_pear(k):
    pad(k, (0, 0, -.05), (.62, .80), turn=8, roll=-3)
    pad(k, (-.18, 0, .58), (.52, .66), turn=-20, roll=-26, fruit=4)
    pad(k, (.20, .02, .60), (.50, .64), turn=30, roll=24, fruit=3)
    pad(k, (.02, .03, .70), (.44, .58), turn=65, roll=4, fruit=3)
    pad(k, (.36, -.12, -.05), (.48, .60), turn=-35, roll=20, fruit=0)
    pad(k, (.56, -.22, .42), (.38, .46), turn=-10, roll=22, fruit=3)
    pad(k, (-.44, -.06, -.05), (.46, .56), turn=28, roll=-24, fruit=4)
    pad(k, (-.10, -.30, -.05), (.36, .44), turn=75, lean=0, roll=8, fruit=3)


def barrel(k, at, radius, ribs, flowers):
    """Broad scallops, a few ivory thorns and a low rosette in the crown."""
    with k.at(at):
        profile = ((.38, .04), (.77, .23), (.98, .56), (1.04, .93),
                   (.99, 1.30), (.77, 1.62), (.42, 1.76))
        ps, us, vs = [], [], []
        sides = ribs * 3
        for i, (width, height) in enumerate(profile):
            for j in range(sides):
                crest = j % 3 != 0
                r = width * radius * (1 if crest else .84)
                ps.append(polar(r, 360 * j / sides, radius * height))
                us.append(j / 6 + .02 * i)
                vs.append((.57 if crest else .09) + height * .20)
        faces = rings(len(profile), sides)
        last = len(ps) - sides
        for j in range(sides):
            nxt = (j + 1) % sides
            faces.extend(((nxt, j, len(ps)), (last + j, last + nxt, len(ps) + 1)))
        ps.extend((V((0, 0, -.02 * radius)), V((0, 0, 1.73 * radius))))
        k.mesh(ps, faces, 'cactus_rib', us + [.1, .66], vs + [.16, .55])

        # Set each thorn into a raised rib. Stagger the rows around the barrel.
        for i in range(ribs):
            yaw = (i + .5) * 360 / ribs
            for row in ((2, 4) if i % 2 else (3, 5)):
                r, z = profile[row]
                p = polar(r * .96, yaw, z) * radius
                d = polar(1, yaw, z - .85).normalized()
                side = polar(1, yaw + 90)
                thorn(k, p, d, side, radius)
        for i in range(flowers):
            yaw = 125 * i - 64
            p = polar(.27 if flowers > 1 else 0, yaw, 1.75) * radius
            k.flower(p, radius * (.43 - .05 * i), ('petal_pink', 'petal_yellow', 'petal_red')[i],
                     face=polar(.42, yaw, 1), petals=6, cup=.57)


@model('barrel_cacti')
def barrel_cacti(k):
    barrel(k, (-.18, .10, -.04), .42, 10, 3)
    barrel(k, (.46, .02, -.04), .29, 9, 2)
    barrel(k, (.12, -.42, -.03), .20, 8, 1)
    k.separate_flat_uvs()


@model('barrel_cactus')
def barrel_cactus(k):
    barrel(k, (0, 0, -.04), .36, 10, 3)
    k.separate_flat_uvs()


@model('joshua_tree')
def joshua_tree(k):
    k.sway = k.tree(2.6, .4, .4)
    k.limb([(0, 0, -.05), (.04, 0, .5), (-.02, 0, 1.0)], [.20, .15, .13], 'bark_palm', sides=11, steps=10, bark=.14, bump=lambda f, q: 1 + .4 * max(0, 1 - f * 6) ** 2)
    tips = []
    for a, up in ((10, .8), (130, .75), (245, .95), (320, 1.6)):
        boughs(k, (-.02, 0, .92), polar(.8, a, up), .58, .105, 'bark_palm', 1, split=(2, 2), spread=36, shrink=.70, up=.35, tips=tips, bark=.12, sides=9)
    for p, d in tips:
        rosette(k, p, d, .40, 54)


def rosette(k, p, d, length, count, swatch='leaf_agave', slim=.10):
    """A ball of stiff dagger leaves at the end of a branch."""
    items = []
    for i in range(count):
        n = V((k.rng.gauss(0, 1), k.rng.gauss(0, 1), k.rng.gauss(0, 1))).normalized() + d * .75
        n.normalize()
        old = n.dot(d) < .1
        items.append((p + n * .05, n, n.cross(V((k.rng.gauss(0, 1), k.rng.gauss(0, 1), .1))).normalized(), length * k.rng.uniform(.8, 1.1), length * slim * 1.6, 'straw' if old and i % 2 else swatch, clamp(.35 + .30 * n.z + .3 * n.dot(d) + k.rng.uniform(-.1, .1)), (n + UP * .4).normalized()))
    k.ball(p + d * .03, .11, 'leaf_olive', detail=1, light=(.05, .4))
    k.leaves(items, blend=.5, flutter=.15)


@model('adobe_house')
def adobe_house(k):
    def room(at, size, swatch='adobe'):
        x, y, z = size
        k.block((at[0], at[1], at[2] + z / 2), size, swatch, bevel=.075, wear=.03, light=(.15, .88), cuts=4)
        for sx, sy, lx, ly in ((0, -1, x, .11), (0, 1, x, .11), (-1, 0, .11, y), (1, 0, .11, y)):     # a low wall round the roof
            k.block((at[0] + sx * (x / 2 - .055), at[1] + sy * (y / 2 - .055), at[2] + z + .03), (lx, ly, .16), swatch, bevel=.045, wear=.02, light=(.35, .98), cuts=3)
        k.block((at[0], at[1], at[2] + z + .005), (x - .18, y - .18, .02), swatch, bevel=0, light=(.05, .45))
    room((0, 0, -.03), (1.70, 1.20, 1.05))
    room((-.32, .12, 1.02), (.86, .80, .66), 'adobe_pale')
    room((1.02, .16, -.03), (.62, .82, .66), 'adobe_pale')
    for i in range(6):
        x = -.70 + .28 * i
        k.limb([(x, -.44, .92), (x, -.76, .92)], .045, 'bark', sides=8, cut='endgrain')
    for i in range(3):
        x = -.58 + .26 * i
        k.limb([(x, -.12, 1.58), (x, -.42, 1.58)], .038, 'bark', sides=8, cut='endgrain')
    door(k, (.10, -.605, 0), .36, .68, 'paint_teal', frame='plank_dark')
    window(k, (-.46, -.605, .52), .26, .26, frame='plank_dark', shutters='paint_teal')
    window(k, (-.32, -.285, 1.36), .20, .20, frame='plank_dark')
    window(k, (-.855, .05, .55), .24, .24, rot=-90, frame='plank_dark')
    window(k, (.1, .605, .55), .24, .24, rot=180, frame='plank_dark')
    for s in (-.11, .11):
        k.limb([(.52 + s, -.86, -.02), (.50 + s * .8, -.56, 1.36)], .024, 'bark_grey', sides=6)
    for i in range(6):
        t = (i + .7) / 6.6
        k.limb([(.38 - .0 * t, -.86 + .30 * t, 1.38 * t), (.65, -.86 + .30 * t, 1.38 * t)], .017, 'bark_grey', sides=5)
    pot(k, (-.72, -.76, -.01), [(.07, 0), (.12, .06), (.13, .14), (.085, .23), (.10, .26), (.07, .25)], soil='dark')
    pot(k, (1.06, -.36, -.01), [(.06, 0), (.10, .05), (.105, .12), (.07, .19), (.085, .22), (.06, .21)], 'glaze_teal', soil='dark')
    k.rope([(-.05, -.62, .86), (-.04, -.66, .74), (-.05, -.67, .62)], .012)
    for i in range(7):
        k.ball((-.05 + .02 * (-1) ** i, -.67, .82 - .035 * i), (.018, .018, .035), 'petal_red', detail=1, light=(.3, .8))


@model('striped_tent')
def striped_tent(k):
    n, R, H, Z = 12, .98, .98, .86
    stripe = lambda i: 'cloth_red' if i % 2 else 'cloth_cream'
    for i in range(n):
        a0, a1 = 360 * i / n - 90, 360 * (i + 1) / n - 90
        ps, us, vs = [], [], []
        m = 8
        for r in range(m + 1):      # the roof sags between its ribs
            t = r / m
            rad = R * 1.06 * t ** 1.0 + .02
            z = Z + H * (1 - t) ** 1.28
            for j in range(5):
                f = j / 4
                dip = .05 * math.sin(math.pi * f) * math.sin(math.pi * min(t * .95, 1))
                ps.append(polar(rad * (1 - .035 * math.sin(math.pi * f) * t), a0 + (a1 - a0) * f, z - dip))
                us.append(f * .6 + i * .3)
                vs.append(clamp(.86 - .42 * t + .20 * math.cos(math.pi * 2 * f) * .5))
        faces = [(r * 5 + j, r * 5 + 5 + j, r * 5 + 6 + j, r * 5 + 1 + j) for r in range(m) for j in range(4)]
        k.mesh(ps, faces, stripe(i), us, vs, closed=False)
        k.mesh([p - UP * .012 for p in ps], [f[::-1] for f in faces], stripe(i), us, [v - .4 for v in vs], closed=False)
        # A scalloped edge hangs from the eave.
        edge = [polar(R * 1.085, a0 + (a1 - a0) * j / 6, Z + .012 - (0 if row == 0 else .075 + .085 * math.sin(math.pi * j / 6))) for row in (0, 1) for j in range(7)]
        f = [(j, j + 7, j + 8, j + 1) for j in range(6)]
        k.mesh(edge, f, stripe(i + 1), [j % 7 * .1 for j in range(14)], [.75] * 7 + [.45] * 7, closed=False)
        k.mesh([p * .992 for p in edge], [q[::-1] for q in f], stripe(i + 1), [j % 7 * .1 for j in range(14)], [.35] * 14, closed=False)
        mid = (a0 + a1) / 2 % 360
        if 238 < mid < 302:
            continue
        wall = [polar(R * (.965 - .03 * math.sin(math.pi * j / 6) + .02 * (r == 0)), a0 + (a1 - a0) * j / 6, Z * (1 - r / 3) + (0 if r < 3 else -.02)) for r in range(4) for j in range(7)]
        f = [(r * 7 + j, r * 7 + 7 + j, r * 7 + 8 + j, r * 7 + 1 + j) for r in range(3) for j in range(6)]
        us, vs = [j % 7 * .12 + i for j in range(28)], [.70 - .15 * (j // 7) - .25 * math.sin(math.pi * (j % 7) / 6) for j in range(28)]
        k.mesh(wall, f, stripe(i), us, vs, closed=False)
        k.mesh([V((p.x * .985, p.y * .985, p.z)) for p in wall], [q[::-1] for q in f], stripe(i), us, [v - .35 for v in vs], closed=False)
    for s, a in ((-1, 240), (1, 300)):     # the door's flaps, tied back
        p = polar(R * .98, a)
        k.limb([p + UP * .84, p + V((s * .02, -.02, .45)), p + V((s * .05, -.03, 0))], [.10, .045, .085], 'cloth_red', sides=9, steps=9, grain='up', light=(.3, .9), bump=lambda f, q: 1 + .14 * math.sin(q * 5))
        k.ring(p + V((s * .02, -.02, .44)), .052, .015, 'gold', count=12, sides=5)
    k.limb([(0, 0, Z + H - .05), (0, 0, Z + H + .18)], .028, 'plank_dark', sides=8)
    k.ball((0, 0, Z + H + .22), .065, 'gold')
    for r, c in ((.62, 'cloth_violet'), (.50, 'cloth_yellow'), (.42, 'cloth_violet')):
        w = r / .62
        k.block((0, -.92, .012 + .006 * (1 - w)), (.58 * w, .72 * w, .02), c, bevel=.004, cuts=2)
    for x, y, c in ((-.34, .20, 'cloth_blue'), (.30, .24, 'cloth_orange'), (0, .40, 'cloth_green')):
        k.ball((x, y, .10), (.20, .17, .11), c, rough=.05)
    for a in (205, 335, 25, 155, 90):
        k.rope([polar(R * 1.07, a, Z), polar(R * 1.50, a, .02)], .010)
        k.limb([polar(R * 1.53, a, -.05), polar(R * 1.47, a, .10)], .022, 'plank_dark', sides=6)


@model('stone_face')
def stone_face(k):
    with k.at((0, -.10, -.16), (-30, 5, 0)):
        face(k, (0, 0, 0), (1.10, 1.02, 1.42), 'sandstone', eyes='closed', bands=5, rows=42, sides=50)
        for z, w, d, h in ((1.28, 1.22, 1.00, .17), (1.44, 1.06, .90, .17), (1.59, .86, .74, .15)):
            k.block((0, .06, z), (w, d, h), 'sandstone', bevel=.045, wear=.03, cuts=3, light=(.2, .95))
        for i in range(7):
            k.block(((i - 3) * .155, -.455, 1.285), (.10, .05, .09), 'glaze_teal' if i % 2 else 'gold', bevel=.012)
        for s in (-1, 1):
            k.block((s * .60, .06, .62), (.15, .34, 1.12), 'sandstone', bevel=.05, wear=.03, cuts=4, light=(.1, .85))
            for z in (.30, .52, .74, .96):
                k.block((s * .68, .05, z), (.04, .36, .07), 'sandstone_dark', bevel=.015)
    for x, y, s in ((.82, -.44, .30), (-.80, -.34, .24), (.95, -.06, .20)):
        k.rock((x, y, s * .22), (s, s * .8, s * .7), 'sandstone', detail=2, chunky=.45)


@model('ribcage')
def ribcage(k):
    n = 8
    spine = [V((-1.35 + 2.7 * i / (n - 1) * 1.0, 0, 1.12 + .30 * math.sin(math.pi * (i + .6) / n) - .25 * (i / n) ** 3)) for i in range(n)]
    back = [spine[0] + V((-.28, 0, -.10))] + spine + [spine[-1] + V((.32, 0, -.32)), spine[-1] + V((.62, 0, -.72)), spine[-1] + V((.98, 0, -.95))]
    k.limb(back, [.07, .085, .09, .09, .085, .07, .055, .035, .02], 'bone', sides=9, steps=34, light=(.2, .9), bump=lambda f, q: 1 + .22 * abs(math.sin(f * 40)))
    for i, p in enumerate(spine):
        k.block(p + UP * .13, (.10, .055, .17), 'bone', rot=(0, -12, 0), bevel=.025, wear=.01, light=(.4, .98))
        w = .86 * math.sin(math.pi * (i + 1.3) / (n + 1.7)) ** .55
        for s in (-1, 1):
            broken = (i, s) in ((5, -1), (2, 1))
            rib = [p, p + V((.02, s * w * .55, .08)), p + V((.07, s * w * .98, -.32)), V((p.x + .12, s * w * .96, .40)), V((p.x + .10, s * w * .66, -.05))]
            rib = rib[:3] + [rib[2].lerp(rib[3], .45)] if broken else rib
            k.limb(rib, [.062, .056, .050, .040, .020 if not broken else .044], 'bone', sides=8, steps=18, light=(.22, .98), cut='bone' if broken else None)
    with k.at((-1.86, 0, .30), (0, 24, 0)):         # and the skull it ends in
        k.ball((0, 0, .24), (.36, .27, .25), 'bone', detail=3, rough=.07)
        k.limb([(-.16, 0, .20), (-.42, 0, .12), (-.66, 0, .06)], [.22, .17, .10], 'bone', sides=11, steps=8)
        for s in (-1, 1):
            k.ball((-.14, s * .20, .31), (.10, .07, .09), 'dark')
            k.ball((-.60, s * .055, .13), (.035, .025, .03), 'dark', detail=1)
            for i in range(5):
                k.limb([(-.28 - .08 * i, s * (.155 - .018 * i), .06 - .01 * i), (-.29 - .08 * i, s * (.16 - .018 * i), -.06 - .01 * i)], [.022, .004], 'bone', sides=5)


@model('clay_pots')
def clay_pots(k):
    big = [(.17, 0), (.25, .08), (.33, .26), (.34, .44), (.27, .62), (.15, .74), (.14, .82), (.19, .88), (.18, .91), (.12, .88)]
    pot(k, (0, 0, -.01), big, soil='dark', sides=22, band=((.44, .345, 'terracotta_pale'), (.53, .325, 'terracotta_pale'), (.76, .15, 'terracotta_pale')))
    for i in range(14):         # a painted zigzag
        a = i * 360 / 14
        k.limb([polar(.348, a, .33), polar(.350, a + 13, .40), polar(.348, a + 26, .33)], .013, 'terracotta_pale', sides=5)
    for s in (-1, 1):
        k.limb([(s * .15, 0, .80), (s * .30, 0, .82), (s * .34, 0, .70), (s * .29, 0, .58)], .030, 'terracotta', sides=8)
    pot(k, (.56, -.12, -.01), [(.12, 0), (.19, .07), (.24, .20), (.22, .34), (.14, .43), (.13, .48), (.17, .52), (.10, .50)], 'terracotta_pale', soil='dark', sides=20, band=((.27, .238, 'glaze_teal'), (.32, .23, 'glaze_teal')))
    jar = [(.09, 0), (.15, .06), (.19, .18), (.17, .32), (.09, .42), (.08, .48), (.12, .52), (.07, .50)]
    pot(k, (-.36, -.42, .155), jar, 'glaze_teal', soil='dark', sides=20, band=((.24, .19, 'gold'),), rot=(0, 90, 160))
    for x, y, r in ((.20, -.52, 20), (.32, -.44, 80)):
        k.block((x, y, .02), (.12, .10, .025), 'terracotta', rot=(8, -5, r), bevel=.006)


@model('date_palms')
def date_palms(k):
    grove_palm(k, [(-.05, 0, -.05), (-.14, 0, .8), (-.32, .02, 1.6), (-.58, .04, 2.25)], .125, 1.25, -22, dates=True, fronds=9)
    grove_palm(k, [(.10, .04, -.05), (.24, .02, .6), (.48, -.02, 1.15), (.72, -.04, 1.55)], .115, 1.12, 44, dates=True)
    k.separate_flat_uvs()


@model('date_palm')
def date_palm(k):
    palm(k, [(0, 0, -.05), (.03, 0, .8), (.02, 0, 1.5), (.08, 0, 2.15)], .13, 1.25, fronds=14, fruit='pumpkin')
