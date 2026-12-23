"""Snow: a village deep in winter."""
import math

from .kit import TAU, UP, V, polar, rings, step
from .parts import conifer, door, gable, icicles, registry, roof, wheel, window

MODELS, model = registry()
PINES = ('pine_blue', 'pine_green')


@model('tall_fir')
def snowy_fir(k):
    k.sway = k.tree(3.4, .6, .3)
    k.limb([(0, 0, -.03), (0, 0, .46), (0, 0, 2.8)], [.20, .135, .06],
           'bark_pine', sides=9, smooth=False, bark=.08)
    for i in range(5):
        t = i / 4
        fir_skirt(k, .26 + 2.25 * t, 1.055 - .68 * t, 1.26 - .37 * t, PINES[i % 2],
                  sides=24 - 2 * i, flutter=.10)
    k.separate_flat_uvs()


@model('young_firs')
def young_firs(k):
    k.sway = k.tree(1.8, .6, .3)
    for x, y, h in ((0, 0, 1.7), (.73, .22, 1.15), (-.62, .30, 1.3), (.16, -.60, .85)):
        with k.at((x, y, 0), size=h):
            k.limb([(0, 0, -.04), (0, 0, .24), (0, 0, .73)], [.066, .043, .02], 'bark_pine', sides=7, steps=4)
            tiers = 4 if h > 1.5 else 3
            for i in range(tiers):
                t = i / (tiers - 1)
                low = .10 + .57 * t
                radius = .36 - .20 * t
                fir_skirt(k, low, radius, .33 + (.42 - .10 * t) / tiers * (1 - t), PINES[i % 2])
    k.separate_flat_uvs()


def fir_skirt(k, base, radius, high, needles, *, sides=None, flutter=0):
    """A cone of packed snow with an uneven fringe of green underneath."""
    sides = sides or (16 if radius > .2 else 12)
    turn = k.rng.uniform(0, TAU)
    rows = ((.38, .01, .10), (1, -.06, .47), (.92, .08, .82), (.68, .26, .40),
            (.79, .23, .42), (.72, .37, .82), (.34, .65, .91), (.13, .91, .97))
    ps, us, vs = [], [], []
    for row, (r, z, v) in enumerate(rows):
        for i in range(sides):
            a = turn + i * TAU / sides
            notch = .39 * (i % 2) + .30 * math.sin(3 * a) + .16 * math.sin(5 * a + turn)
            curl = notch * (.31 if row in (1, 2) else .09 * (1 - z))
            p = V((math.cos(a) * radius * r * (1 - curl), math.sin(a) * radius * r * (1 - curl),
                   base + high * (z + .41 * curl)))
            ps.append(p)
            us.append(turn + .76 * math.sin(a) + .3 * z)
            vs.append(v - .09 * notch)
    end = len(ps)
    ps.extend((V((0, 0, base)), V((0, 0, base + high))))
    us.extend((turn, turn + .3))
    vs.extend((.05, 1.0))
    faces = rings(len(rows), sides)
    cells = [needles if i < 3 * sides else 'snow' for i in range(len(faces))]
    for i in range(sides):
        j = (i + 1) % sides
        faces.extend(((i, end, j), (end - sides + i, end - sides + j, end + 1)))
        cells.extend((needles, 'snow'))
    k.mesh(ps, faces, cells, us, vs, extra=[flutter if sides <= i < 3 * sides or i == end + 1 else 0 for i in range(len(ps))])


@model('young_fir')
def young_fir(k):
    k.sway = k.tree(1.7, .6, .3)
    conifer(k, (0, 0, 0), 1.6, 1.05, PINES, tiers=6, snow=.8, boughs=10, foot=.10)


@model('log_cabin')
def log_cabin(k):
    X, Y, H, r = 1.02, .74, 1.12, .098
    for i in range(6):
        z = .09 + .186 * i
        for y in (-Y, Y):
            log = lambda a, b: k.limb([(a, y, z), (b, y, z)], r, ('bark', 'bark_dark')[i % 2], sides=11, steps=4, bark=.05, light=(.12, .9), cut='endgrain')
            if y < 0 and 0 < i < 4:     # room for the window
                log(-X - .15, -.60), log(-.24, X + .15) if i > 3 else log(-.24, .13)
                if i < 4:
                    log(.53, X + .15)
            elif y < 0 and i in (0,):
                log(-X - .15, .13), log(.53, X + .15)
            else:
                log(-X - .15, X + .15)
        for x in (-X, X):
            z2 = z + .093
            over = .15 if i < 4 else .15 - .07 * (i - 3)     # under the roof's slope
            k.limb([(x, -Y - over, z2), (x, Y + over, z2)], r, ('bark_dark', 'bark')[i % 2], sides=11, steps=4, bark=.05, light=(.12, .9), cut='endgrain')
    k.block((0, 0, H / 2), (2 * X - .10, 2 * Y - .10, H), 'plank_dark', bevel=0, light=(0, .4))
    gable(k, (0, 0, H - .02), (2 * X + .10, 2 * Y + .1, .74), 'plank', boards=.16)
    door(k, (.33, -Y - .06, 0), .36, .74, 'paint_red', arch=False, frame='plank_pale')
    window(k, (-.42, -Y - .06, .56), .32, .34, frame='plank_pale', snow='snow')
    window(k, (X + .10, 0, .66), .32, .32, rot=90, frame='plank_pale', snow='snow')
    window(k, (-X - .10, 0, .66), .32, .32, rot=-90, frame='plank_pale', snow='snow')
    window(k, (0, Y + .11, .62), .32, .32, rot=180, frame='plank_pale', snow='snow')
    roof(k, (0, 0, H), (2 * X, 2 * Y, .84), 'snow', 'snow', over=.20, ends=.22, sag=.03)
    for s in (-1, 1):
        icicles(k, (-X - .18, s * (Y + .245), H - .25), (X + .18, s * (Y + .245), H - .25), 17)
    with k.at((-.55, .34, H + .34)):
        for i in range(4):
            for x, y in ((-.09, -.09), (.09, -.09), (.09, .09), (-.09, .09)):
                k.rock((x, y, .10 + .20 * i), (.23, .23, .22), k.rng.choice(('stone', 'stone_dark', 'stone_blue')), detail=2, chunky=.42, planes=5)
        k.pillow((0, 0, .84), (.46, .46), .10, 'snow')
    wreath(k, (.33, -Y - .13, .50), .085)
    k.block((.33, -Y - .24, .03), (.56, .30, .08), 'plank', bevel=.015, top='snow', thick=.03)


def wreath(k, at, radius):
    k.leaves([(V(at) + V((math.cos(a) * radius, 0, math.sin(a) * radius)), V((-math.sin(a), -.5 + k.rng.uniform(-.3, .3), math.cos(a))) + V((math.cos(a), 0, math.sin(a))) * k.rng.uniform(-.6, .6), V((0, -1, .3)), .07, .025, 'pine_green', k.rng.uniform(.4, .9), V((0, -1, .6))) for a in [k.rng.uniform(0, TAU) for _ in range(70)]], blend=.4)
    for a in (.4, 1.9, 3.3, 5.0):
        k.ball(V(at) + V((math.cos(a) * radius, -.03, math.sin(a) * radius)), .016, 'cap_red', detail=1)


@model('snowman')
def snowman(k):
    k.ball((0, 0, .36), (.45, .44, .41), 'snow', detail=3, rough=.035)
    k.ball((0, 0, .95), (.325, .315, .30), 'snow', detail=3, rough=.03)
    k.ball((0, 0, 1.40), (.235, .23, .225), 'snow', detail=3, rough=.025)
    k.limb([(0, -.20, 1.40), (.01, -.36, 1.385), (.03, -.52, 1.36)], [.052, .036, .006], 'pumpkin', sides=9, steps=8, grain='along', bump=lambda f, q: 1 + .08 * math.sin(f * 26))
    for x in (-.085, .085):
        k.rock((x, -.205, 1.475), (.065, .05, .065), 'iron', detail=1)
    for i in range(6):
        a = -.75 + 1.5 * i / 5
        k.rock((.125 * math.sin(a), -.212 + .02 * abs(a), 1.355 - .055 * math.cos(a)), (.036, .03, .036), 'iron', detail=1)
    for z, y in ((1.04, -.305), (.93, -.33), (.82, -.305)):
        k.rock((0, y, z), (.07, .05, .07), 'iron', detail=1)
    k.ring((0, 0, 1.205), .205, .062, 'cloth_red', count=26, sides=9, bump=lambda f, q: 1 + .09 * math.sin(f * TAU * 9 + q))
    for x, L, r in ((.13, .40, 8), (.20, .32, 16)):
        with k.at((x, -.245, 1.17), (-9, r * -1, 0)):
            k.block((0, -.02, -L / 2), (.115, .045, L), 'cloth_red', bevel=.014, wear=.01, grain=0, light=(.3, .95))
            k.block((0, -.024, -L * .72), (.120, .048, .06), 'cloth_cream', bevel=.012)
            k.leaves([(V((-.045 + .03 * i, -.02, -L)), V((k.rng.uniform(-.1, .1), 0, -1)), V((0, -1, 0)), .07, .026, 'cloth_red', .7, V((0, -1, .3))) for i in range(4)])
    with k.at((.01, .02, 1.57), (6, 7, 0)):
        k.turned([(.32, .0), (.335, .018), (.32, .036), (.205, .045), (.190, .10), (.205, .37), (.190, .39)], 'iron', sides=22, light=(.1, .85), wobble=.02)
        k.turned([(.200, .055), (.202, .12)], 'cloth_red', sides=22, light=(.4, .9), caps=False)
        k.ball((0, 0, .385), (.17, .17, .055), 'snow', rough=.12, light=(.4, .98), hint=UP)
    for s, z in ((-1, 1.02), (1, .98)):
        k.limb([(s * .26, 0, z), (s * .50, -.03, z + .14), (s * .74, -.02, z + .36)], [.026, .021, .014], 'bark_dark', sides=6, bark=.08)
        for t, dx, dz in ((.60, .15, .02), (.62, .02, .17)):
            p = V((s * (.26 + .48 * t), -.02, z + .23 * t))
            k.limb([p, p + V((s * dx, -.02, dz + .06))], [.014, .007], 'bark_dark', sides=5)


@model('igloo')
def igloo(k):
    R = .98
    k.turned([(R * .95, -.02), (R * .93, .2), (R * .80, .5), (R * .52, .78), (R * .2, .915), (.01, .93)], 'snow_shade', sides=28, light=(.0, .45), caps=False)
    rows = 6
    for r in range(rows):
        e0, e1 = math.radians(r * 15.2), math.radians((r + 1) * 15.2)
        n = (15, 14, 13, 11, 8, 5)[r]
        for i in range(n):
            a0 = 360 * (i + .5 * (r % 2)) / n
            mid = (a0 + 180 / n) % 360
            if r < 2 and 252 < mid < 288:
                continue
            block_on_dome(k, R, e0, e1, a0, a0 + 360 / n)
    k.ball((0, 0, R * .955), (.17, .17, .07), 'snow')
    # The way in: a short arched tunnel of its own blocks.
    for y0, y1, r in ((-.66, -.90, .37), (-.90, -1.13, .38), (-1.13, -1.36, .395)):
        for i in range(7):
            a0, a1 = 180 * i / 7, 180 * (i + 1) / 7
            ps = []
            for rad in (r - .10, r + .06 + k.rng.uniform(-.012, .012)):
                for a in (a0 + 1.6, (a0 + a1) / 2, a1 - 1.6):
                    for y in (y0 - .008, y1 + .008):
                        ps.append(V((rad * math.cos(math.radians(a)), y, max(rad * math.sin(math.radians(a)), -.02))))
            fs = [(0, 1, 3, 2), (2, 3, 5, 4), (6, 8, 9, 7), (8, 10, 11, 9), (0, 2, 8, 6), (2, 4, 10, 8), (1, 7, 9, 3), (3, 9, 11, 5), (0, 6, 7, 1), (4, 5, 11, 10)]
            tone = k.rng.uniform(.5, .75)
            k.mesh(ps, fs, 'snow', [p.x + p.y + i * .3 for p in ps], [tone + .25 * (j > 5) + .1 * p.z for j, p in enumerate(ps)], shade='flat')
    k.ball((0, -.92, .10), (.29, .10, .27), 'dark', detail=2, light=(0, .4))


def block_on_dome(k, R, e0, e1, a0, a1):
    """One cut block of packed snow, bulging a little."""
    gap_e, gap_a = .011, .62 / max(math.cos(e0), .3)
    def at(r, e, a):
        a = math.radians(a)
        return V((r * math.cos(e) * math.cos(a), r * math.cos(e) * math.sin(a), r * math.sin(e) - .02))
    out = R * k.rng.uniform(.995, 1.03)
    es, As = (e0 + gap_e, (e0 + e1) / 2, e1 - gap_e), (a0 + gap_a, (a0 + a1) / 2, a1 - gap_a)
    ps = [at(R * .90, e, a) for e in es for a in As]
    inset = .024
    for i, e in enumerate(es):
        for j, a in enumerate(As):
            e2, a2 = e + (1 - i) * inset, a + (1 - j) * math.degrees(inset) / max(math.cos(e), .3)
            ps.append(at(out * (1.012 if i == j == 1 else 1), e2, a2))
    for e, a in ((es[0], As[0]), (es[0], As[2]), (es[2], As[2]), (es[2], As[0])):
        ps.append(at(out * .985, e, a))
    q = lambda i, j: 9 + i * 3 + j
    fs = [(q(i, j), q(i, j + 1), q(i + 1, j + 1), q(i + 1, j)) for i in (0, 1) for j in (0, 1)]
    A, B, C, D = 18, 19, 20, 21
    fs += [(A, B, q(0, 2), q(0, 1), q(0, 0)), (B, C, q(2, 2), q(1, 2), q(0, 2)), (C, D, q(2, 0), q(2, 1), q(2, 2)), (D, A, q(0, 0), q(1, 0), q(2, 0))]
    fs += [(0, 2, B, A), (2, 8, C, B), (8, 6, D, C), (6, 0, A, D), (0, 6, 8, 2)]
    tone, shift = k.rng.uniform(-.10, .12), k.rng.uniform(0, 2)
    vs = [.12] * 9 + [.62 + tone + .22 * math.sin(e0) + .06 * i for i in range(3) for _ in range(3)] + [.42 + tone, .42 + tone, .60 + tone, .60 + tone]
    k.mesh(ps, fs, 'snow', [p.x * 1.2 + p.y * .8 + shift for p in ps], vs, shade='auto')


def parcel(k, at, size, wrap, ribbon, rot=0):
    with k.at(at, (0, 0, rot)):
        x, y, z = size
        k.block((0, 0, z / 2), size, wrap, bevel=.014, light=(.25, .92))
        k.block((0, 0, z / 2), (.055, y + .014, z + .014), ribbon, bevel=.004, light=(.4, .95))
        k.block((0, 0, z / 2), (x + .014, .055, z + .014), ribbon, bevel=.004, light=(.4, .95))
        for a in (35, 145, 215, 325):
            k.blade((0, 0, z), a, .13, .06, ribbon, up=1.3, droop=1.2, rows=4, shape=(.4, 1, 1, .7, .2), light=(.4, .95))


@model('sled')
def sled(k):
    for y in (-.29, .29):
        k.limb([(-.80, y, .035), (.35, y, .035), (.72, y, .10), (.88, y, .28), (.80, y, .46), (.66, y, .47)], [.034, .036, .036, .034, .032, .030], 'paint_red', sides=8, steps=18, light=(.3, .95))
        for x in (-.60, -.05, .45):
            k.beam((x, y, .06), (x, y * .94, .29), .055, 'plank')
    for x in (-.60, -.05, .45):
        k.beam((x, -.32, .27), (x, .32, .27), .06, 'plank')
    for i in range(5):
        k.block((-.08, -.27 + .135 * i, .325), (1.36, .122, .038), 'plank_pale', bevel=.01, wear=.005)
    k.beam((.80, -.32, .45), (.80, .32, .45), .05, 'plank')
    parcel(k, (-.38, .02, .345), (.48, .44, .34), 'cloth_blue', 'cloth_yellow', 4)
    parcel(k, (.14, .08, .345), (.36, .34, .24), 'cloth_red', 'cloth_cream', -12)
    parcel(k, (-.34, .0, .69), (.28, .26, .19), 'cloth_green', 'cloth_red', 26)
    k.rope([(.80, -.26, .45), (1.05, -.18, .20), (1.24, .0, .03), (1.06, .16, .18), (.80, .26, .45)], .016)
    k.rope([(-.62, -.30, .36), (-.40, -.24, .60), (-.12, -.20, .60), (.16, -.12, .50), (.38, -.30, .36)], .012)


@model('boulder')
def snowy_boulder(k):
    k.rock((0, 0, .44), (1.35, 1.08, 1.05), 'stone_blue', detail=4, planes=13, chunky=.60, rough=.13, top='snow', thick=.12, start=.42)
    k.rock((.78, -.34, .17), (.58, .48, .46), 'stone_dark', detail=3, planes=9, top='snow', thick=.08, start=.42)
    k.rock((-.62, -.46, .10), (.36, .30, .28), 'stone_blue', detail=2, top='snow', thick=.05, start=.42)


@model('lantern_post')
def lantern_post(k):
    k.beam((0, 0, -.05), (0, 0, 1.95), .125, 'plank_dark', wear=.012)
    k.beam((-.10, 0, 1.76), (.56, 0, 1.76), .09, 'plank_dark', wear=.008)
    k.beam((.03, 0, 1.40), (.32, 0, 1.73), .065, 'plank')
    for a in range(4):
        k.beam(polar(.26, a * 90 + 45, -.01), polar(.05, a * 90 + 45, .34), .06, 'plank')
    k.limb([(.45, 0, 1.73), (.45, 0, 1.62)], .012, 'iron', sides=6)
    lamp(k, (.45, 0, 1.26))
    k.pillow((0, 0, 1.945), (.21, .21), .11, 'snow')
    k.pillow((.30, 0, 1.80), (.46, .14), .07, 'snow')
    k.pillow((.45, 0, 1.585), (.26, .26), .10, 'snow')


def lamp(k, at, size=1.0, lit='glow_lamp'):
    with k.at(at, size=size):
        k.block((0, 0, .015), (.25, .25, .04), 'iron', bevel=.012)
        k.block((0, 0, .15), (.165, .165, .24), lit, bevel=.01, cuts=0, light=(.35, .95))
        for x in (-.098, .098):
            for y in (-.098, .098):
                k.block((x, y, .15), (.026, .026, .27), 'iron', bevel=.004, grain=2)
        for x, y, w, d in ((0, -.098, .19, .016), (0, .098, .19, .016), (-.098, 0, .016, .19), (.098, 0, .016, .19)):
            k.block((x, y, .16), (w, d, .018), 'iron', bevel=.002)
        k.block((0, 0, .285), (.27, .27, .035), 'iron', bevel=.01)
        with k.at(rot=(0, 0, 45)):
            k.turned([(.165, .30), (.06, .37), (.02, .38)], 'iron', sides=4, light=(.3, .9))
        k.ring((0, 0, .395), .024, .008, 'iron', rot=(90, 0, 0), count=10, sides=5)


@model('drift')
def snow_drift(k):
    n, m, seed, ps = 34, 14, 4.2, []
    from .kit import lumps
    for i in range(n + 1):
        for j in range(m + 1):
            u, v = -1 + 2 * i / n, -1 + 2 * j / m
            edge = max(0, 1 - u * u) ** 1.7 * max(0, 1 - v * v) ** 1.25
            crest = .5 + .5 * math.tanh((v + .15 + .25 * math.sin(u * 2.4)) * 3.2)     # soft windward, steep lee
            z = .80 * edge * (.45 + .75 * crest) * (.80 + .28 * math.sin(u * 3.1 + 1.1) + .25 * lumps((u * 1.6, v, 0), seed))
            ps.append(V((u * 1.35 + .06 * lumps((u * 2, v * 2, 3), seed), v * .56 * (1 + .25 * math.sin(u * 2 + .6)), z - .012)))
    faces = [(i * (m + 1) + j, (i + 1) * (m + 1) + j, (i + 1) * (m + 1) + j + 1, i * (m + 1) + j + 1) for i in range(n) for j in range(m)]
    k.mesh(ps, faces, 'snow', [p.x * .9 + p.y * .6 for p in ps], [.35 + .8 * p.z + .25 * lumps(p, 9, 2.2) for p in ps], closed=False)
    for x, r, h in ((-.72, -7, .78), (.10, 5, .92), (.86, -4, .74)):
        k.beam((x, .22, -.05), (x + r * .012, .25, h), .085, 'plank_grey', wear=.01)
        k.pillow((x + r * .012, .25, h), (.13, .13), .07, 'snow')
    k.beam((-.86, .20, .56), (.26, .22, .70), .075, 'plank_grey', deep=.05, wear=.01)
    k.beam((.0, .20, .74), (1.02, .22, .55), .075, 'plank_grey', deep=.05, wear=.01)
    k.pillow((-.30, .21, .665), (.90, .09), .05, 'snow')


@model('waterwheel')
def waterwheel(k):
    with k.at((0, 0, .80), (90, 0, 0)):
        n, R = 10, .88
        for z in (-.23, .23):
            for i in range(n):
                a, b = i * 360 / n, (i + 1) * 360 / n
                k.beam(polar(R, a - 1.5, z), polar(R, b + 1.5, z), .13, 'plank', deep=.05, roll=90)
                k.beam(polar(.06, a, z), polar(R - .04, a, z), .055, 'plank_dark', deep=.045)
        for i in range(n):
            a = i * 360 / n + 18
            with k.at(rot=(0, 0, a)):
                k.block((R + .03, 0, 0), (.25, .045, .50), 'plank_pale', grain=2, bevel=.01, wear=.01, rot=(0, 0, 18))
        k.limb([(0, 0, -.62), (0, 0, .62)], .085, 'bark_dark', sides=12, cut='endgrain')
        for z in (-.30, .30):
            k.ring((0, 0, z), .095, .022, 'iron', count=16, sides=5)
    for y in (-.50, .50):
        for s in (-1, 1):
            k.beam((s * .34, y, -.04), (s * .03, y, .78), .10, 'plank_dark', wear=.01)
        k.beam((-.22, y, .28), (.22, y, .28), .07, 'plank_dark')
        k.pillow((0, y, .86), (.22, .16), .08, 'snow')
    for i in range(28):
        a = math.radians(k.rng.uniform(185, 355))
        x, z, y = .92 * math.cos(a), .80 + .92 * math.sin(a), k.rng.choice((-.24, .24, 0, -.12, .12))
        L = min(max(.12, z + .02), k.rng.uniform(.18, .46))
        k.limb([(x, y, z + .06), (x, y, z - L * .5), (x, y, z - L)], [.032, .022, .004], k.rng.choice(('ice', 'ice_pale')), sides=6, steps=4, light=(.95, .3), grain='up', caps=(True, False))
    for a in (36, 72, 108, 144):       # heaped on the rim between the paddles
        k.ball((.93 * math.cos(math.radians(a)), 0, .82 + .93 * math.sin(math.radians(a))), (.27, .30, .075), 'snow', rough=.12, hint=UP)
