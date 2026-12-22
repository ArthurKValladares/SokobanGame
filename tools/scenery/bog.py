"""Bog: willow, mushrooms and crooked wood."""
import math

from .kit import TAU, UP, V, clamp, polar, rings, spline, step
from .parts import boards, door, gable, registry, roof, trunk, window

MODELS, model = registry()


@model('weeping_willow')
def weeping_willow(k):
    k.sway = k.tree(2.9, .9, .05)
    trunk(k, [(0, 0, 0), (.08, 0, .7), (-.05, 0, 1.45)], [.30, .21, .17], 'bark', roots=6)
    for a, r, z in ((20, .60, 2.2), (140, .62, 2.3), (255, .56, 2.15), (320, .40, 2.45)):
        k.limb([(-.03, 0, 1.2), polar(r * .5, a, 1.75), polar(r, a, z)], [.12, .09, .05], 'bark', bark=.1)
    shape = V((1.75, 1.65, 1.05))
    k.crown((0, 0, 2.35), shape, ('leaf_olive', 'leaf_lime', 'leaf_lime'), bunches=14, leaves=900, leaf=.20, slim=.42, low=-.1, core='leaf_lime', bunch=.55, hang=1.4, shade=(.05, .34))
    # The curtains: long strings of leaves, longest at the rim.
    items = []
    for i in range(185):
        a = i * 137.5
        t = .30 + .70 * math.sqrt((i + .5) / 185)
        root = V((math.cos(math.radians(a)) * t * shape.x * .60, math.sin(math.radians(a)) * t * shape.y * .60, 2.35 + .64 * math.sqrt(max(0, 1 - t * t * .96))))
        L = min((.55 + 1.75 * t ** 2) * k.rng.uniform(.72, 1.05), root.z - .10)
        out = polar(.10 + .20 * t, a)
        way = lambda s: root + out * math.sin(min(s * 2.2, 1.57)) + V((.03 * math.sin(s * 5 + i), .03 * math.cos(s * 4 + i), 0)) * s - UP * L * s
        n = V(polar(1, a, .25)).normalized()
        k.limb([way(s / 4) for s in range(5)], [.010, .005], 'vine', sides=3, steps=5, caps=(False, False), light=(.3, .8))
        m = int(L / .085)
        for j in range(m):
            s = (j + .5) / m
            side = polar(1, a + 90 * (1 if j % 2 else -1))
            items.append((way(s), side * .75 + n * .30 - UP * 1.0, n, .180 * k.rng.uniform(.8, 1.15), .062, ('leaf_lime', 'leaf_olive')[j % 3 == 0], clamp(.80 - .42 * s + k.rng.uniform(-.1, .12)), (n + UP * .4).normalized()))
    k.leaves(items, blend=.7)


def mushroom(k, at, high, wide, swatch, *, lean=(0, 0), spots='petal_white', gills='shell_cream', skirt=False, sides=22, dome=.40, stalk='stalk', thick=.20):
    top = V(at) + V((lean[0], lean[1], high))
    base = V(at)
    k.limb([base - UP * .04, base.lerp(top, .35) - V((lean[0], lean[1], 0)) * .12, base.lerp(top, .75), top], [wide * thick * 1.45, wide * thick * .92, wide * thick * .78, wide * thick * .90], stalk, sides=14, steps=12, grain='up', light=(.18, .88), bump=lambda f, q: 1 + .03 * math.sin(q * 7))
    with k.at(top - UP * wide * .05, (-lean[1] * 26 / max(high, .1), lean[0] * 26 / max(high, .1), 0)):
        R = wide / 2
        prof = [(R * .97, -.02 * wide), (R * 1.0, .02 * wide), (R * .97, .08 * wide), (R * .84, dome * .56 * wide), (R * .62, dome * .80 * wide), (R * .34, dome * .95 * wide), (R * .02, dome * wide)]
        k.turned(prof, swatch, sides=sides, light=(.18, .95), crisp=70, climb=.7, wobble=.03, caps=False)
        # Gills underneath, fanning out from the stalk.
        m = sides * 2
        ps = [polar(r, j * 360 / m, z + (.028 * wide if j % 2 else 0) * (r > R * .3)) for r, z in ((R * .16, .045 * wide), (R * .62, .025 * wide), (R * .985, -.02 * wide)) for j in range(m)]
        k.mesh(ps, [f[::-1] for f in rings(3, m)], gills, [j * .5 for _ in range(3) for j in range(m)], [(.15, .45, .7)[r] + (.12 if j % 2 else -.1) for r in range(3) for j in range(m)], closed=False, shade='auto')
        if spots:
            for i in range(int(9 + wide * 6)):
                a, t = i * 137.5 + 20, math.sqrt((i + .4) / (9 + wide * 6))
                r = R * .90 * t
                rim = [(x, z) for x, z in prof[1:]][::-1]
                z = 0
                for (x0, z0), (x1, z1) in zip(rim, rim[1:]):
                    if x0 <= r <= x1:
                        z = z0 + (z1 - z0) * (r - x0) / (x1 - x0)
                        break
                s = wide * .060 * k.rng.uniform(.6, 1.3) * (1.15 - .4 * t)
                n = V((math.cos(math.radians(a)) * t, math.sin(math.radians(a)) * t, 1.05 - t * .7)).normalized()
                with k.at(polar(r, a, z), [math.degrees(e) for e in n.to_track_quat('Z', 'X').to_euler()]):
                    k.ball((0, 0, 0), (s, s, s * .42), spots, detail=2 if wide > .8 else 1, rough=.15, light=(.45, .98))
    if skirt:
        c = base.lerp(top, .70)
        with k.at(c):
            k.turned([(wide * thick * .78, .05), (wide * thick * 1.25, -.04), (wide * thick * 1.45, -.12), (wide * thick * 1.35, -.10), (wide * thick * .80, .02)], 'shell_cream', sides=24, light=(.3, .95), caps=False, bump=lambda i, q: 1 + (.09 * math.sin(q * 8) if 0 < i < 4 else 0))


@model('giant_toadstool')
def giant_toadstool(k):
    mushroom(k, (0, 0, 0), 1.35, 1.75, 'cap_red', lean=(.08, -.05), skirt=True, sides=34, dome=.38, thick=.13)
    mushroom(k, (.58, -.40, 0), .56, .62, 'cap_red', lean=(.08, -.06), sides=20, thick=.15)
    mushroom(k, (-.50, -.34, 0), .34, .42, 'cap_red', lean=(-.05, -.03), sides=16, thick=.16)


@model('toadstools')
def toadstools(k):
    mushroom(k, (0, 0, 0), .62, .70, 'cap_red', lean=(.03, 0), skirt=True, sides=20, thick=.14)
    mushroom(k, (.40, -.18, 0), .36, .44, 'cap_red', lean=(.06, -.03), sides=16, thick=.16)
    mushroom(k, (-.32, -.20, 0), .26, .34, 'cap_red', lean=(-.05, -.03), sides=14, thick=.17)
    mushroom(k, (.10, -.42, 0), .16, .22, 'cap_red', sides=12, thick=.18)


@model('glowing_mushrooms')
def glowing_mushrooms(k):
    for i, (x, y, h, w, lx, ly) in enumerate(((0, .05, 1.05, .66, .04, 0), (.36, -.05, .74, .50, .10, -.02), (-.34, .0, .82, .52, -.10, 0), (.16, -.36, .48, .38, .04, -.06), (-.20, -.36, .38, .32, -.05, -.05), (.54, -.34, .28, .26, .06, -.04), (-.56, -.26, .30, .26, -.07, -.03), (.30, .34, .60, .40, .06, .06), (-.24, .36, .52, .36, -.05, .06))):
        mushroom(k, (x, y, 0), h, w, ('glow_cap_teal', 'glow_cap_blue')[i % 2], lean=(lx, ly), spots='ice_pale', gills=('glow_cap_blue', 'glow_cap_teal')[i % 2], sides=18, dome=.50, thick=.11)


@model('glowing_mushroom')
def glowing_mushroom(k):
    mushroom(k, (0, 0, 0), .66, .56, 'glow_cap_teal', lean=(.05, -.03), spots='ice_pale', gills='glow_cap_blue', sides=20, dome=.50, thick=.11)
    mushroom(k, (.24, -.16, 0), .30, .28, 'glow_cap_blue', lean=(.05, -.03), spots='ice_pale', gills='glow_cap_teal', sides=14, dome=.50, thick=.12)


@model('witch_hut')
def witch_hut(k):
    F = .78
    for x, y in ((-.52, -.42), (.52, -.42), (-.50, .42), (.50, .42)):
        k.limb([(x * 1.32, y * 1.30, -.05), (x * 1.05, y * 1.22, .34), (x * 1.02, y, F)], [.085, .062, .075], 'bark_dark', sides=9, steps=9, bark=.13)
        for a in (0, 120, 240):
            k.limb([V((x * 1.32, y * 1.30, .06)), V((x * 1.32, y * 1.30, .0)) + polar(.17, a + x * 90, -.03)], [.05, .015], 'bark_dark', sides=6)
    k.beam((-.62, -.44, .40), (.60, -.50, .50), .055, 'plank_dark')
    k.beam((-.60, .46, .52), (.62, .46, .40), .055, 'plank_dark')
    with k.at((0, 0, F), (0, 3.5, 0)):
        X, Y, H = .64, .54, .84
        for i in range(8):
            y = -Y - .24 + (2 * Y + .30) * (i + .5) / 8
            k.block((0, y, 0), (2 * X + .20, (2 * Y + .30) / 8 * .94, .055), 'plank_grey', rot=(0, 0, k.rng.uniform(-1.5, 1.5)), bevel=.012, wear=.01)
        for (x, y, turn, L) in ((-X, -Y, 0, 2 * X), (X, Y, 180, 2 * X), (X, -Y, 90, 2 * Y), (-X, Y, -90, 2 * Y)):
            with k.at((x, y, .02), (0, 0, turn)):
                boards(k, L, H, ('plank_grey', 'plank_dark')[turn in (90, 180)], wide=.145, light=(.15, .85))
        for x in (-X, X):
            for y in (-Y, Y):
                k.beam((x, y, 0), (x * .98, y * .98, H + .05), .095, 'bark_dark', wear=.012)
        gable(k, (0, 0, H), (2 * X + .04, 2 * Y + .02, .98), 'plank_dark', boards=.145, light=(.15, .8))
        roof(k, (0, 0, H), (2 * X, 2 * Y, 1.02), 'shingle', 'roof_mossy', over=.22, ends=.17, sag=.16, wide=.16)
        for x, t, s, r in ((-.45, .3, 1, .17), (.30, .62, 1, .14), (.52, .22, -1, .18), (-.2, .15, -1, .20), (.05, .2, -1, .12), (-.62, .7, -1, .12)):
            k.ball((x, s * (Y + .22) * (1 - t), H - .33 + 1.36 * t + .06), (r, r * .8, .075), 'moss', rough=.3, light=(.15, .85), hint=UP)
        door(k, (.22, -Y - .035, .03), .34, .62, 'plank_dark', frame='bark_dark')
        window(k, (-.30, -Y - .035, .44), .25, .25, frame='bark_dark', round_=True)
        window(k, (X + .035, 0, .46), .24, .26, rot=90, frame='bark_dark')
        window(k, (-X - .035, 0, .46), .24, .26, rot=-90, frame='bark_dark')
        k.limb([(-.40, .22, H + .30), (-.42, .22, H + .82), (-.36, .22, H + 1.05), (-.24, .22, H + 1.32)], [.105, .095, .092, .088], 'iron', sides=10, steps=12)
        with k.at((-.20, .22, H + 1.40), (0, 24, 0)):
            k.turned([(.16, 0), (.15, .02), (.02, .13)], 'iron', sides=12)
        k.rope([(.60, -Y - .22, H + .02), (.60, -Y - .22, H - .16)], .010)
        from .snow import lamp
        lamp(k, (.60, -Y - .22, H - .44), .68)
        for i in range(4):      # drying herbs and a charm under the eave
            x = -.56 + .13 * i
            k.leaves([(V((x + k.rng.uniform(-.02, .02), -Y - .12, H - .06)), V((k.rng.uniform(-.3, .3), -.2, -1)), V((0, -1, .2)), k.rng.uniform(.16, .26), .05, ('leaf_olive', 'heather', 'straw', 'leaf_deep')[i], k.rng.uniform(.4, .85), UP) for _ in range(9)], blend=.3)
    for s in (-.14, .14):
        k.limb([(.24 + s, -1.36, -.03), (.24 + s * .9, -.80, F)], .028, 'bark_dark', sides=6)
    for i in range(6):
        t = (i + .6) / 6.4
        k.limb([(.07, -1.36 + .56 * t, F * t), (.41, -1.36 + .56 * t, F * t + k.rng.uniform(-.02, .02))], .021, 'bark_grey', sides=6)


@model('mangrove')
def mangrove(k):
    k.sway = k.tree(2.7, .8, .4)
    k.limb([(0, 0, .72), (.05, 0, 1.15), (-.04, .02, 1.60)], [.20, .165, .13], 'bark_grey', sides=12, steps=9, bark=.12)
    for i in range(11):
        a = i * 360 / 11 + k.rng.uniform(-9, 9)
        far = k.rng.uniform(.62, 1.0)
        z0 = k.rng.uniform(.74, 1.05)
        k.limb([polar(.05, a, z0), polar(far * .42, a, z0 - .06), polar(far * .80, a + 5, z0 * .56), polar(far, a + 9, .14), polar(far * 1.05, a + 9, -.06)], [.10, .075, .058, .046, .036], 'bark_grey', sides=8, steps=13, bark=.12, light=(.10, .9))
        if i % 2:
            k.limb([polar(far * .66, a + 4, z0 * .70), polar(far * .74, a + 24, z0 * .36), polar(far * .80, a + 32, -.06)], [.046, .036, .026], 'bark_grey', sides=7, steps=8, bark=.1)
    for a, r, z in ((25, .55, 2.05), (150, .55, 2.0), (270, .45, 2.15)):
        k.limb([(-.02, 0, 1.45), polar(r * .5, a, 1.75), polar(r, a, z)], [.095, .07, .035], 'bark_grey', bark=.1)
    k.crown((0, 0, 2.12), (1.95, 1.75, .95), ('leaf_deep', 'leaf_jungle', 'leaf_green'), bunches=15, leaves=1500, leaf=.18, slim=.50, low=-.25, core='leaf_deep', bunch=.50)


@model('cattails')
def cattails(k):
    k.sway = lambda p: .9 * step(.05, 1.3, p.z)
    for i in range(48):
        a, r = i * 137.5, .30 * math.sqrt((i + .5) / 48)
        L = k.rng.uniform(.75, 1.30)
        root = V((math.cos(math.radians(a)) * r * 1.25, math.sin(math.radians(a)) * r, -.03))
        out = a + k.rng.uniform(-40, 40)
        k.blade(root, out, L * .45, .055, ('grass_bog', 'leaf_olive')[i % 3 == 0], up=2.4 * k.rng.uniform(.85, 1.15), droop=.9 * k.rng.uniform(.3, 1.2), rows=5, shape=(.8, 1, .85, .6, .05), cup=.4, light=(.15, .9), both=True, thick=.1)
    for i in range(9):
        a, r = i * 137.5 + 60, .26 * math.sqrt((i + .5) / 9)
        h = k.rng.uniform(1.05, 1.45)
        b = polar(r, a, -.02)
        t = b + polar(.10, a, h)
        d = (t - b).normalized()
        k.limb([b, b.lerp(t, .5) - polar(.02, a), t], [.014, .010], 'vine', sides=5)
        k.limb([t - d * .02, t + d * .02, t + d * .20, t + d * .24], [.020, .038, .038, .018], 'cap_brown', sides=9, steps=8, light=(.15, .8), grain='up')
        k.limb([t + d * .24, t + d * .36], [.010, .003], 'straw', sides=5)


@model('crooked_lantern')
def crooked_lantern(k):
    k.limb([(0, 0, -.05), (.06, 0, .45), (-.04, 0, .95), (.05, 0, 1.45), (.28, 0, 1.76), (.52, 0, 1.72), (.60, 0, 1.58)], [.105, .080, .070, .062, .050, .034, .018], 'bark_dark', sides=10, steps=26, bark=.16)
    for a in (30, 150, 265):
        k.limb([polar(.05, a, .14), polar(.20, a, .03), polar(.34, a + 20, -.05)], [.06, .04, .012], 'bark_dark', sides=6, steps=7, bark=.1)
    k.limb([(-.03, 0, 1.02), (-.18, -.05, 1.20), (-.24, -.04, 1.38)], [.034, .024, .006], 'bark_dark', sides=6)
    k.limb([(.03, .02, .60), (.16, .08, .74), (.18, .10, .88)], [.03, .02, .005], 'bark_dark', sides=6)
    k.rope([(.56, 0, 1.64), (.56, 0, 1.44)], .010)
    from .snow import lamp
    with k.at((.56, 0, 1.06), (0, -5, 12)):
        lamp(k, (0, 0, 0), .92, 'glow_brew')
    for z, a, s in ((.32, 250, .10), (.44, 292, .08), (.22, 200, .09)):
        from .autumn import bracket
        bracket(k, polar(.065, a, z) + V((.04, 0, 0)), a, s)
    for x, z, r in ((-.02, .98, .085), (.10, 1.53, .075)):
        k.ball((x, 0, z), (r, r, .06), 'moss', rough=.3, light=(.15, .85), hint=UP)


@model('rickety_boardwalk')
def rickety_boardwalk(k):
    from .beach import span
    span(k, planks='plank_grey', posts='bark_dark', crooked=1.0, high=.46, missing=(9,))
    k.block((.42, -.60, .02), (.14, .74, .05), 'plank_grey', rot=(0, 12, 34), grain=1, bevel=.012, wear=.01)
    k.rope([(-1.0, .50, .64), (-.62, .50, .76), (-.25, .52, .60), (.15, .52, .56), (.62, .50, .74), (1.0, .50, .64)], .018)
    for x, y, r in ((-.62, -.50, .09), (.62, .50, .085)):
        k.ball((x, y, .86), (r, r, .05), 'moss', rough=.3, light=(.15, .85), hint=UP)
    for x, y, r in ((-.80, .28, .13), (.12, -.36, .10), (.86, .10, .11)):
        k.ball((x, y, .50), (r, r * .8, .035), 'moss', rough=.3, light=(.15, .85), hint=UP)


@model('cauldron')
def cauldron(k):
    k.turned([(.10, .18), (.28, .22), (.42, .36), (.475, .54), (.44, .72), (.37, .80), (.37, .84), (.44, .87), (.45, .91), (.42, .93), (.365, .92), (.35, .84), (.36, .74)], 'iron', sides=26, light=(.05, .95), crisp=55, climb=.6, caps=False)
    k.pool((0, 0, .80), .37, 'glow_brew', light=(.35, .85), sides=20)
    for i in range(11):
        a, r = i * 137.5, .29 * math.sqrt((i + .4) / 11)
        s = k.rng.uniform(.035, .085)
        k.ball(polar(r, a, .80 + s * .2), (s, s, s * .85), 'glow_brew', detail=2 if s > .05 else 1, light=(.5, 1))
    for i in range(3):
        a = 90 + i * 120
        k.limb([polar(.34, a, .34), polar(.42, a, .16), polar(.44, a, -.03)], [.055, .045, .055], 'iron', sides=8)
    for s in (-1, 1):
        k.ring((s * .47, 0, .70), .085, .020, 'iron', rot=(90, 0, 90), count=16, sides=6)
    for i in range(6):
        a = i * 60 + 12
        k.limb([polar(.10, a, .10), polar(.48, a, .05)], [.050, .056], 'bark_dark', sides=8, bark=.08, cut='endgrain')
    from .volcanic import flame
    for i in range(9):
        a = i * 40 + 5
        flame(k, polar(.23, a, .06), .24 + .06 * math.sin(i * 2.2), .062, polar(.09, a)[:2], ('glow_fire', 'glow_lava')[i % 2])
    k.limb([(.10, -.06, .80), (.30, -.20, 1.10), (.44, -.30, 1.32)], [.022, .020, .026], 'plank_pale', sides=7)
    for a, r in ((205, .74), (330, .72), (262, .80), (20, .70), (140, .72), (85, .72)):
        k.rock(polar(r, a, .06), (.24, .20, .19), ('stone_moss', 'stone_dark')[a % 2], detail=2)


@model('pitcher_plants')
def pitcher_plants(k):
    k.sway = lambda p: .45 * step(.05, 1.1, p.z)
    for i, (a, r, h, w) in enumerate(((0, .02, .98, .135), (60, .20, .78, .115), (175, .22, .70, .110), (285, .20, .58, .10), (235, .30, .44, .085), (330, .34, .40, .08), (120, .26, .56, .095))):
        b = polar(r, a, -.02)
        top = b + polar(.10 + .05 * (i % 2), a, h)
        path = spline([b, b.lerp(top, .4) + polar(.05, a, 0), b.lerp(top, .8) + polar(.02, a), top], 14)
        prof = lambda f: w * (.16 + .84 * step(.15, .72, f)) * (1 - .16 * step(.80, .95, f))
        k.limb(path, 1.0, 'pitcher', sides=16, steps=14, smooth=False, caps=(False, False), light=(.05, .85), grain='up', bump=lambda f, q: prof(f) * (1 + .05 * math.sin(q * 8)))
        d = (path[-1] - path[-2]).normalized()
        with k.at(top, [math.degrees(e) for e in d.to_track_quat('Z', 'X').to_euler()]):
            R = prof(1)
            k.ring((0, 0, .0), R * 1.05, R * .20, 'petal_red', count=20, sides=7, light=(.35, .95), bump=lambda f, q: 1 + .10 * math.sin(f * TAU * 18))
            k.pool((0, 0, -.045), R * .95, 'dark', sides=14, light=(.1, .6))
        # The hood stands behind the mouth and leans over it.
        k.blade(top + polar(prof(1) * .95, a + 180, 0), a, w * 2.9, w * 2.3, 'pitcher', up=1.45, droop=1.05, rows=6, shape=(.30, .85, 1, .85, .45, .05), cup=.22, light=(.35, .98), thick=.07)
    for i in range(16):
        a = i * 137.5
        k.blade(polar(.10, a, .0), a, k.rng.uniform(.34, .56), .085, 'grass_bog', up=k.rng.uniform(.5, 1.2), droop=.8, rows=4, light=(.15, .85), cup=.3)
