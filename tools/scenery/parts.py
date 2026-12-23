"""Things that several scenery models share: doors, windows, roofs, walls."""
import math

from .kit import TAU, UP, V, clamp, fold, lerp, lumps, polar, rings, step


def registry():
    """MODELS and the decorator that fills it, for a biome's file."""
    models = {}

    def model(name):
        def keep(author):
            models[name] = author
            return author
        return keep
    return models, model


def trunk(k, points, radii, swatch='bark', *, roots=5, spread=1.9, sides=12, bark=.10, light=(.12, .92), scale=.8, compact=False):
    """A tree's stem on a few gripping roots."""
    base, r = V(points[0]), radii[0]
    path = k.limb(points, radii, swatch, sides=sides, steps=len(points) * 2 if compact else max(9, len(points) * 4), bark=bark, light=light, scale=scale,
                  bump=lambda f, q: 1 + .55 * max(0, 1 - f * 7) ** 2)
    turn = k.rng.uniform(0, 360)
    for i in range(roots):
        a = turn + i * 360 / roots + k.rng.uniform(-16, 16)
        far = r * spread * k.rng.uniform(.85, 1.25)
        bend = k.rng.uniform(-25, 25)
        k.limb([base + polar(r * .5, a, r * 1.5), base + polar(r * 1.15, a + bend * .3, r * .55), base + polar(far, a + bend, r * .05), base + polar(far * 1.3, a + bend * 1.5, -r * .35)],
               [r * .52, r * .42, r * .26, r * .10], swatch, sides=6 if compact else 7, steps=5 if compact else 8, bark=bark * .8, light=(light[0], light[1] * .85), scale=scale)
    return path


def bough(k, at, radii, swatch, *, tips=None, flowers=False, lean=0, light=(.12, .92), sides=14):
    """One solid bough with a scalloped lower lip and a few sprays at the rim."""
    x, y, h = radii
    c = V(at)
    turn = k.rng.uniform(0, TAU)
    ps, us, vs = [], [], []
    rows = ((.43, -.83), (.83, -.57), (1, -.18), (.89, .39), (.55, .83))
    for row, (radius, z) in enumerate(rows):
        for i in range(sides):
            a = turn + TAU * i / sides
            q = a + .12 * z
            wave = math.sin(3 * q + turn) + .54 * math.sin(5 * a)
            lip = (i % 2) * (1 - abs(z))
            r = radius * (1 + .075 * wave - .085 * lip + k.rng.uniform(-.035, .035))
            dz = z + .16 * math.sin(2 * q) * radius + .19 * lip - .06 * wave
            ps.append(c + V((x * (r * math.cos(q) + lean * z), y * r * math.sin(q), h * dz)))
            us.append(turn + math.cos(q) + .21 * math.sin(q) + .1 * z)
            vs.append(light[0] + (light[1] - light[0]) * (.5 + .50 * z + .06 * wave + .08 * lip))
    # Fan caps give a high point to the crown and keep the atlas gradient continuous.
    end = len(ps)
    ps.extend((c - UP * h, c + UP * h + V((x * lean, 0, 0))))
    us.extend((turn, turn + .18))
    vs.extend(light)
    faces = rings(len(rows), sides)
    for i in range(sides):
        j = (i + 1) % sides
        faces.extend(((i, end, j), (end - sides + i, end - sides + j, end + 1)))
    k.mesh(ps, faces, swatch, us, vs)

    items = []
    for i in range(0, sides, 3):
        row = 2 + (i // 3) % 3
        p = ps[row * sides + i]
        out = V((p.x - c.x, p.y - c.y, 0)).normalized()
        side = UP.cross(out)
        n = (out + UP * (.20, .85, 1.8)[row - 2]).normalized()
        size = min(x, y) * k.rng.uniform(.32, .49)
        if flowers and row > 2:
            k.flower(p, size * .67, 'petal_white' if row == 4 else 'petal_pink', face=n, cup=.47)
        elif tips:
            # The sprays follow the surface instead of sticking straight out.
            for j in (-1, 0, 1):
                slant = .83 * j + .46 * math.cos(turn + i)
                fall = (.63, .48, -.08)[row - 2] + k.rng.uniform(-.22, .22)
                d = side * slant + out * (.48 + .19 * (row - 2)) - UP * fall
                tone = min(.90, vs[row * sides + i] + .16 - .05 * j)
                items.append((p - n * size * .12, d, n, size * (1 - .26 * abs(j)), size * .55,
                              tips if j >= 0 else swatch, tone, n))
    k.leaves(items, blend=.55)


def canopy(k, at, radii, swatches, *, count=6, flowers=False, sides=14):
    """Lower overlapping boughs framing one higher, sunlit crown."""
    x, y, h = radii
    c, turn = V(at), k.rng.uniform(0, TAU)
    for i in range(count):
        a = turn + i * TAU / count
        rise = .14 * math.sin(a * 2 + .4) + k.rng.uniform(-.08, .08)
        reach = .48 + .025 * (7 - count) + k.rng.uniform(-.055, .055)
        p = c + V((.53 * x * math.cos(a), .53 * y * math.sin(a), h * (rise - .25)))
        bough(k, p, (x * reach, y * reach, h * (.63 + rise * .25)), swatches[i % (len(swatches) - 1)],
              tips=swatches[-1], flowers=flowers, sides=sides, light=(.08, .81))
    bough(k, c + UP * h * .35, (x * .68, y * .68, h * .66), swatches[-1], tips=swatches[-1],
          flowers=flowers, light=(.19, .98), sides=sides + 2)


def door(k, at, wide, high, swatch='plank', *, rot=0, frame='plank_dark', arch=True, knob='gold', stone=None):
    """A plank door in its frame, facing -Y."""
    with k.at(at, (0, 0, rot)):
        n = max(3, round(wide / .11))
        top = lambda x: high - (wide * .5 * (1 - math.sqrt(max(0, 1 - (2 * x / wide) ** 2)))) * (.75 if arch else 0)
        for i in range(n):
            x = wide * ((i + .5) / n - .5)
            h = top(x)
            k.block((x, -.015, h / 2), (wide / n * .94, .05, h), swatch, grain=2, bevel=.012, light=(.25, .85))
        k.block((0, .012, high * .45), (wide * .9, .03, high * .88), 'dark', bevel=0)
        for z in (.22, .70):
            k.block((0, -.048, high * z), (wide * .92, .022, .05), 'iron', bevel=.008)
        k.ball((wide * .30, -.07, high * .46), .028, knob, detail=1)
        rim = stone or frame
        if arch:
            pts = [(-wide / 2 - .03, high * .02)] + [(-wide / 2 - .03, high * .4)] + [((wide / 2 + .03) * -math.cos(math.pi * i / 8), high - wide * .375 + (wide * .375 + .03) * math.sin(math.pi * i / 8)) for i in range(9)] + [(wide / 2 + .03, high * .4), (wide / 2 + .03, high * .02)]
            for (x, z), (u, w) in zip(pts, pts[1:]):
                a, b = V((x, -.03, z)), V((u, -.03, w))
                if (b - a).length > .01:
                    k.beam(a - (b - a) * .06, b + (b - a) * .06, .11, rim, deep=.075, bevel=.015)
        else:
            for x in (-1, 1):
                k.block((x * (wide / 2 + .035), -.03, high / 2), (.075, .11, high), rim, grain=2, bevel=.014)
            k.block((0, -.035, high + .035), (wide + .22, .13, .085), rim, bevel=.016)


def window(k, at, wide, high=None, *, rot=0, frame='plank_pale', lit='glow_lamp', shutters=None, box=None, round_=False, snow=None):
    """A lit window, facing -Y."""
    high = high or wide
    with k.at(at, (0, 0, rot)):
        if round_:
            with k.at(rot=(90, 0, 0)):
                k.disc((0, 0, .02), UP, [polar(wide / 2, i * 24, .02) for i in range(15)], lit, light=(.25, .8))
                k.ring((0, 0, .025), wide / 2 + .02, .032, frame, count=16, sides=5)
        else:
            k.block((0, 0, 0), (wide, .03, high), lit, bevel=0, cuts=0, light=(.25, .8), tone=0)
            for x in (-1, 1):
                k.block((x * (wide / 2 + .015), -.02, 0), (.05, .075, high + .02), frame, grain=2, bevel=.01)
            k.block((0, -.022, high / 2 + .02), (wide + .12, .085, .055), frame, bevel=.012)
            k.block((0, -.035, -high / 2 - .025), (wide + .16, .12, .055), frame, bevel=.012, top=snow, thick=.05)
        k.block((0, -.024, 0), (.024, .04, high * .98), frame, grain=2, bevel=.005)
        k.block((0, -.022, 0), (wide * .98, .036, .024), frame, bevel=.005)
        if shutters:
            for x in (-1, 1):
                k.block((x * (wide * .77 + .05), -.022, 0), (wide * .5, .035, high + .02), shutters, grain=2, bevel=.012)
                for z in (-.3, .3):
                    k.block((x * (wide * .77 + .05), -.045, high * z), (wide * .44, .018, .035), shutters, bevel=.006, light=(.35, .95))
        if box:
            k.block((0, -.10, -high / 2 - .10), (wide + .12, .14, .11), 'plank', bevel=.014)
            for i in range(9):
                x = (i / 8 - .5) * (wide + .06)
                k.leaves([(V((x, -.10, -high / 2 - .05)), polar(1, k.rng.uniform(0, 360), .9), UP, .10, .07, 'leaf_green', .55, UP) for _ in range(3)])
                k.flower((x, -.10 + k.rng.uniform(-.05, .04), -high / 2 + k.rng.uniform(.0, .05)), .055, box[i % len(box)], face=(k.rng.uniform(-.4, .4), -.6, 1))


def gable(k, at, size, swatch, *, boards=0, light=(.35, .95)):
    """The walls under a pitched roof whose ridge runs along X; size is (x, y, rise)."""
    x, y, h = size[0] / 2, size[1] / 2, size[2]
    with k.at(at):
        for s in (-1, 1):
            if boards:
                n = max(4, round(size[1] / boards))
                for i in range(n):
                    c = size[1] * ((i + .5) / n - .5)
                    up = h * (1 - abs(c) / y)
                    k.block((s * (x - .03), c, up / 2 - .03), (.05, size[1] / n * .95, up + .05), swatch, grain=2, bevel=.010, light=light)
            else:
                rows = [(-y + 2 * y * j / 8, (h * (1 - abs(-1 + 2 * j / 8)))) for j in range(9)]
                ps = [(s * x, c, z * t) for c, z in rows for t in (0, .5, 1)]
                faces = [(j * 3 + i, j * 3 + 3 + i, j * 3 + 4 + i, j * 3 + 1 + i)[::s] for j in range(8) for i in range(2)]
                k.mesh(ps, faces, swatch, [p[1] for p in ps], [light[0] + (light[1] - light[0]) * (.35 + .5 * p[2] / h + .3 * lumps(p, 3, 2)) for p in ps], closed=False, shade='flat')


def roof(k, at, size, kind='shingle', swatch='roof_red', *, over=.18, thick=.06, sag=0.0, rows=None, ridge=None, wide=.17, deck='plank_dark', ends=.16):
    """A pitched roof with its ridge along X; size is (x, y, rise) of the walls
    it covers. kind: shingle, shake, thatch, plank, turf, snow or tile."""
    rng = k.rng
    X, Y, H = size[0] / 2 + ends, size[1] / 2, size[2]
    drop = over * H / Y
    slope = math.hypot(Y + over, H + drop)
    with k.at(at):
        for s in (-1, 1):
            n = V((0, s * (H + drop), Y + over)).normalized()
            down = V((0, s * (Y + over), -(H + drop))).normalized()

            def P(x, t, up=0.0):
                """x along the ridge, t from the eave (0) to the ridge (1)."""
                dip = sag * math.cos(x / X * math.pi / 2) * (.35 + .65 * t)
                return V((x, s * (Y + over) * (1 - t), -drop + (H + drop) * t - dip)) + n * up
            nx = 9
            deep = {'thatch': min(.15, slope * .17), 'turf': .10, 'snow': .06}.get(kind, .05)
            skin = {'thatch': swatch, 'turf': 'moss', 'snow': deck}.get(kind, deck)
            ps, us, vs = [], [], []
            for i in range(nx):
                x = -X + 2 * X * i / (nx - 1)
                for t, up, v in ((1, 0, .1), (.5, 0, .1), (0, 0, .12), (0 - .02, deep * .5, .30), (0, deep, .45), (.33, deep, .55), (.66, deep, .65), (1, deep, .8)):
                    ps.append(P(x, t, up))
                    us.append(x * 1.1 + s + (.32 * t if kind == 'turf' else 0))
                    vs.append(v + .1 * lumps(ps[-1], 5, 2))
            m = 8
            faces = [(i * m + j, i * m + j + 1, i * m + m + j + 1, i * m + m + j) for i in range(nx - 1) for j in range(m - 1)]
            if kind in ('thatch', 'shake') or (k.lighter and kind == 'plank'):
                # Join the top to the underside without a fan along the straight slope.
                cap = ((0, 1, 6), (0, 6, 7), (1, 2, 5), (1, 5, 6), (2, 3, 4), (2, 4, 5))
                faces += [f[::-1] for f in cap]
                faces += [tuple((nx - 1) * m + j for j in f) for f in cap]
            else:
                faces += [tuple(range(m)), tuple((nx - 1) * m + j for j in range(m))]
            faces += [(i * m + m - 1, i * m, i * m + m, i * m + 2 * m - 1) for i in range(nx - 1)]
            k.mesh(ps, faces, skin, us, vs, shade='auto')
            if kind in ('shingle', 'tile', 'plank', 'shake'):
                count = rows or max(4, round(slope / .15))
                for r in range(count):
                    t0, t1 = r / count, min(1, (r + 1.35) / count)
                    x = -X - rng.uniform(0, wide * .5)
                    while x < X - .02:
                        w = wide * (rng.uniform(.75, 1.25) if kind in ('shingle', 'shake') else 1)
                        a, b = max(x, -X), min(x + w * .95, X)
                        x += w
                        if b - a < .03:
                            continue
                        hang, up = rng.uniform(-.012, .02), deep + thick * rng.uniform(.85, 1.2)
                        foot = deep - .020 if kind == 'shake' else deep
                        q = [P(a, t0 - hang, foot), P(b, t0 - hang, foot), P(b, t0 - hang, up), P(a, t0 - hang, up), P(a, t1, deep + .006), P(b, t1, deep + .006)]
                        tone = .30 + .38 * r / count + rng.uniform(-.14, .16)
                        shift = rng.uniform(0, 2)
                        if kind == 'tile':    # rounded, like half a pipe
                            mid = [P((a + b) / 2, t0 - hang, up + .035), P((a + b) / 2, t1, deep + .035)]
                            ps = [q[0], q[1], q[2] - n * .02, q[3] - n * .02, q[4], q[5], mid[0], mid[1]]
                            fs = [(3, 6, 7, 4), (6, 2, 5, 7), (0, 1, 2, 6, 3), (1, 5, 2), (0, 3, 4)]
                            us, vs = [0, .3, .3, 0, .1, .3, .15, .2], [tone - .2, tone - .2, tone, tone, tone + .05, tone + .05, tone + .22, tone + .18]
                        else:
                            ps, fs = q, [(3, 2, 5, 4), (0, 1, 2, 3), (1, 5, 2), (0, 3, 4)]
                            L = 1.6 if kind == 'plank' else .5
                            us, vs = [0, L * w, L * w, 0, .05, L * w + .05], [tone - .25, tone - .25, tone + .16, tone + .10, tone - .12, tone - .06]
                        c, d, e = ps[fs[0][0]], ps[fs[0][1]], ps[fs[0][2]]
                        if (d - c).cross(e - c).dot(n) < 0:
                            fs = [f[::-1] for f in fs]
                        k.mesh(ps, fs, swatch, [u + shift for u in us], vs, closed=False, shade='flat')
            elif kind == 'thatch':
                # Courses of bundled straw, with a dipped seam under each roll.
                count = 3 if slope > 1 else 2
                across = 14 if X > .5 else 6
                for r in range(count):
                    ps, us, vs = [], [], []
                    for i in range(across + 1):
                        x = X * (2 * i / across - 1)
                        start = (r + rng.uniform(-.10, .03)) / count
                        tone = .53 + .11 * r + rng.uniform(-.07, .07)
                        for t, up, value in ((start, .85, .27), (start - .02, 1.26, tone - .05),
                                             (start + .16 / count, 1.41, tone + .16),
                                             ((r + 1) / count + .04, 1.03, tone - .12)):
                            ps.append(P(x, t, deep * up))
                            us.append(x + .12 * t)
                            vs.append(value)
                    faces = [(i * 4 + j, i * 4 + j + 1, i * 4 + j + 5, i * 4 + j + 4)[::s]
                             for i in range(across) for j in range(3)]
                    for i in (0, across * 4):
                        faces.append(tuple(i + j for j in range(4))[::s if i else -s])
                    k.mesh(ps, faces, swatch, us, vs, closed=False)
                items = []
                for place in ((-.91, -.69, -.22, .08, .53, .84) if X > .5 else (-.70, .55)):
                    for j in (-1, 0, 1):
                        root = P(X * place + j * .032, .045, deep * 1.24)
                        d = down + n * .23 + V((.34 * j, 0, 0))
                        items.append((root, d, n, deep * rng.uniform(1.12, 1.56), deep * .58, swatch, rng.uniform(.52, .75), n))
                k.leaves(items, blend=.65, flutter=0)
            elif kind == 'turf':
                # The turf itself carries the roof. Break the eaves with
                # small groups of bent tips, leaving the central slope open.
                items = []
                for x, t in ((-.91, .08), (-.78, .12), (-.29, .04), (.13, .14), (.30, .07),
                             (.75, .03), (.88, .10), (-.48, .67), (.20, .83), (.94, .55)):
                    for j in (-1, 0, 1):
                        root = P(X * x + j * .025, t, deep - .008)
                        d = down * (.82 if t < .20 else -.65) + n * .50 + V((j * .65, 0, 0))
                        items.append((root, d, n, rng.uniform(.105, .165), .062, swatch, .55 + .27 * t, n))
                k.leaves(items, blend=.65, flutter=0)
            if kind == 'snow' or ridge == 'snow':
                snowfield(k, P, n, X, deep + (0 if kind == 'snow' else thick), slope)
                snowfield(k, P, n, X, deep + (0 if kind == 'snow' else thick), slope)
        if kind == 'thatch':
            # A single straw roll fills the ridge, bound with two dark spars.
            xs = [X * (i / 3 - 1) for i in range(7)]
            ridge_z = lambda x: H - sag * math.cos(x / X * math.pi / 2)
            k.limb([(x, 0, ridge_z(x) + .58 * deep) for x in xs], 1.12 * deep, swatch, sides=9, steps=7, light=(.4, .95))
            for s in (-1, 1):
                p = [P(x, 1 - deep * .84 / slope, deep * 1.12) for x in xs]
                k.limb([(q.x, s * abs(q.y), q.z) for q in p], .14 * deep, 'plank', sides=5, steps=7)
        elif kind == 'shake':
            # Cap the broad wooden shakes with a bowed ridge.
            xs = [X * (i / 4 - 1) for i in range(9)]
            k.limb([(x, 0, H - sag * math.cos(x / X * math.pi / 2) + .064) for x in xs],
                   .097, swatch, sides=8, smooth=False, light=(.38, .94))
        elif kind == 'snow':
            k.limb([V((x, 0, H - sag * math.cos(x / X * math.pi / 2) + .08)) for x in [X * 1.02 * (-1 + i / 4) for i in range(9)]], [.05] + [.14] * 7 + [.05], 'snow', sides=10, steps=22, light=(.45, .98), bump=lambda f, q: 1 + .22 * math.sin(f * 17) * math.sin(q + f * 5))
        elif kind in ('shingle', 'tile', 'plank'):
            pts = [V((x, 0, H - sag * math.cos(x / X * math.pi / 2) + deep + thick * .9)) for x in [-X - .02 + (2 * X + .04) * i / 7 for i in range(8)]]
            for a, b in zip(pts, pts[1:]):
                for s in (-1, 1):
                    with k.at((a + b) / 2, (s * -math.degrees(math.atan2(H, Y)) * .92, 0, 0)):
                        k.block((0, s * .055, 0), ((b - a).length * .97, .15, .035), swatch if ridge in (None, 'snow') else ridge, bevel=.01, light=(.45, .98), cuts=0)


def snowfield(k, P, n, X, base, slope, *, thick=.17):
    """Snow lying on one slope of a roof, thick at the eave, with a soft edge."""
    seed = k.rng.uniform(0, 90)
    nx, nt = max(10, int(X * 14)), 9
    ps, us, vs = [], [], []
    for i in range(nx + 1):
        x = X * 1.03 * (-1 + 2 * i / nx)
        for j in range(nt + 1):
            t = j / nt
            edge = min(1, (1 - abs(x) / (X * 1.03)) * X / .10, (t + .02) * slope / .09)
            hang = -.045 - .07 * (.5 + lumps((x * 3, 0, 0), seed, 1)) if j == 0 else 0
            lift = base - .02 + (thick * (.85 + .55 * lumps((x, t * 2, 0), seed, 2.2))) * math.sqrt(max(edge, 0))
            ps.append(P(x, t + hang, lift if j else base * .55))
            us.append(x + t * .6 + seed)
            vs.append(clamp(.45 + .35 * t + .35 * lumps((x * 2, t * 3, 1), seed, 1.2) - .25 * (j == 0)))
    m = nt + 1
    faces = [(i * m + j, i * m + m + j, i * m + m + j + 1, i * m + j + 1) for i in range(nx) for j in range(nt)]
    a, b, c = (ps[q] for q in faces[len(faces) // 2][:3])
    if (b - a).cross(c - a).dot(n) < 0:
        faces = [f[::-1] for f in faces]
    k.mesh(ps, faces, 'snow', us, vs, closed=False, hints=UP, blend=.3)


def masonry(k, length, high, deep, swatches, *, stone=(.34, .22), gaps=(), top=None, moss=None, rough=.10, keep=None, detail=2):
    """A rubble wall along X from the origin, its courses broken. gaps are
    (x0, x1, z1) openings; keep(x, z) may leave stones out."""
    rng, z = k.rng, 0.0
    while z < high - .04:
        h = min(stone[1] * rng.uniform(.8, 1.2), high - z)
        x = -rng.uniform(0, stone[0] * .5)
        while x < length:
            w = stone[0] * rng.uniform(.7, 1.35)
            a, b = max(x, 0), min(x + w, length)
            x += w
            if b - a < .06:
                continue
            c = (a + b) / 2
            if any(g0 < c < g1 and z + h * .4 < g2 for g0, g1, g2 in gaps) or (keep and not keep(c, z)):
                continue
            k.rock((c, rng.uniform(-.015, .015), z + h / 2), ((b - a) * 1.09, deep * rng.uniform(.95, 1.12), h * 1.12), rng.choice(swatches), detail=detail, rough=rough, chunky=.42,
                   planes=5, light=(.16, .92), top=moss if moss and rng.random() < .5 and z > high * .4 else top if z + h > high - .06 else None, thick=.025)
        z += h * .97


def round_wall(k, radius, high, swatches, *, per=11, course=.26, deep=.30, keep=None, moss=None, rough=.10, detail=2, taper=0.0):
    z, r = 0.0, 0
    while z < high - .02:
        h = min(course * k.rng.uniform(.88, 1.12), high - z + .02)
        rad = radius * (1 - taper * z / high)
        for i in range(per):
            a = 360 * (i + .5 * (r % 2) + k.rng.uniform(-.08, .08)) / per
            if keep and not keep(a % 360, z):
                continue
            p = polar(rad, a, z + h / 2)
            k.rock(p, (deep, TAU * rad / per * 1.10, h * 1.12), k.rng.choice(swatches), rot=a, detail=detail, rough=rough, chunky=.42, planes=5,
                   light=(.16, .92), top=moss if moss and k.rng.random() < .4 else None, thick=.025)
        z += h * .97
        r += 1


def wheel(k, at, radius, *, rot=(90, 0, 0), spokes=8, thick=.045, wood='plank', rim='plank_dark', tyre=True):
    with k.at(at, rot):
        n = 20
        for i in range(n):
            a, b = i * 360 / n, (i + 1) * 360 / n
            k.beam(polar(radius, a - 1), polar(radius, b + 1), thick * 1.5, rim, deep=thick * 1.5, bevel=.01)
        if tyre:
            k.turned([(radius + thick * .8, -thick * .55), (radius + thick * 1.05, -thick * .5), (radius + thick * 1.05, thick * .5), (radius + thick * .8, thick * .55), (radius + thick * .8, -thick * .55)], 'iron', sides=24, light=(.3, .8), caps=False)
        for i in range(spokes):
            k.beam(polar(.04, i * 360 / spokes), polar(radius - thick * .4, i * 360 / spokes), thick * .8, wood, deep=thick * .75, bevel=.008)
        with k.at((0, 0, -thick * 1.6)):
            k.turned([(.055, 0), (.095, .02), (.105, thick * 1.6), (.095, thick * 3.0), (.055, thick * 3.2)], wood, sides=10)
        k.ball((0, 0, thick * 1.7), .035, 'iron', detail=1)


def pot(k, at, profile, swatch='terracotta', *, soil='earth', sides=16, band=None, size=1.0, rot=(0, 0, 0)):
    """profile goes from the foot up the outside and over the lip."""
    with k.at(at, rot, size):
        k.turned(profile, swatch, sides=sides, climb=.7, light=(.15, .95))
        lip = max(profile, key=lambda p: p[1])
        if soil:
            k.pool((0, 0, profile[-1][1] + .004), profile[-1][0], soil, light=(.05, .5), sides=sides)
        if band:
            for z, r, c in band:
                k.ring((0, 0, z), r, .022, c, count=sides, sides=5)


def rock_pile(k, spots, swatches, **looks):
    for x, y, s in spots:
        k.rock((x, y, s * .3), (s, s * k.rng.uniform(.75, .95), s * k.rng.uniform(.65, .8)), k.rng.choice(swatches), **looks)


def ivy(k, path, *, swatch=('leaf_ivy', 'leaf_deep'), out=(0, -1, 0), size=.13, per=22, stem=.014, spread=.09):
    """A creeper along a path, its leaves facing `out`."""
    if stem:
        k.limb(path, [stem, stem * .5], 'vine', sides=5)
    total = sum((V(b) - V(a)).length for a, b in zip(path, path[1:]))
    from .kit import spline
    pts, items = spline(path, max(4, int(total * 12))), []
    n = V(out).normalized()
    for i in range(int(total * per)):
        p = pts[k.rng.randrange(len(pts))] + V((k.rng.gauss(0, spread), k.rng.gauss(0, spread) * (1 - abs(n.y)), k.rng.gauss(0, spread) * (1 - abs(n.z)))) + n * k.rng.uniform(.01, .05)
        d = V((k.rng.gauss(0, .7), k.rng.gauss(0, .5), -.6)) + n * .35
        items.append((p, d, (n + UP * .3).normalized(), size * k.rng.uniform(.7, 1.2), size * .8, k.rng.choice(swatch), k.rng.uniform(.35, .8), (n + UP * .4).normalized()))
    k.leaves(items, blend=.5)


def moss_tuft(k, at, radius, swatch='moss', *, high=.05):
    k.ball((at[0], at[1], at[2]), (radius, radius * .8, high), swatch, detail=2, rough=.25, light=(.3, .95), hint=UP)


def knots(k, path, every=.5):
    return [i for i in range(0, len(path), max(1, int(len(path) * every)))]


def boards(k, length, high, swatch, *, wide=.16, thick=.05, across=False, keep=None, light=(.25, .88), top=None):
    """A wall of planks along X from the origin, facing -Y: upright, or lying
    `across`. top(x) is how high an upright board reaches."""
    n = max(1, round((high if across else length) / wide))
    for i in range(n):
        if across:
            z = high * (i + .5) / n
            k.block((length / 2, k.rng.uniform(-.006, .006), z), (length, thick, high / n * .96), swatch, bevel=.012, wear=.008, light=light)
        else:
            x = length * (i + .5) / n
            h = top(x) if top else high
            if keep and not keep(x):
                continue
            k.block((x, k.rng.uniform(-.006, .006), h / 2), (length / n * .96, thick, h), swatch, grain=2, bevel=.012, wear=.006, light=light)


def conifer(k, at, height, width, swatches=('pine_green',), *, bark='bark_pine', tiers=8, snow=0.0, lean=(0, 0), boughs=11, foot=.14):
    """A fir built up of drooping boughs, tier on tier. snow is how much of it is white."""
    rng, base = k.rng, V(at)
    axis = lambda t: base + V((lean[0], lean[1], 0)) * t ** 1.5 + UP * height * t
    k.limb([axis(0) - UP * .05, axis(.5), axis(.95)], [height * .042 + .02, height * .026 + .01, .01], bark, sides=9, steps=8, bark=.08, bump=lambda f, q: 1 + .5 * max(0, 1 - f * 9) ** 2)
    for i in range(tiers):
        t = i / tiers
        c = axis(foot + (.93 - foot) * t)
        R = width / 2 * (1 - t) ** .82 + .05
        n = max(6, round(boughs * (1 - .4 * t)))
        turn = rng.uniform(0, 360)
        # A dark heart, so that no light comes through between the boughs.
        with k.at(c):
            k.turned([(R * .62, -R * .10), (R * .30, R * .30), (.015, R * .62 + .06)], swatches[0], sides=9, light=(0, .22), caps=False)
        for j in range(n):
            a = turn + 360 * j / n + rng.uniform(-9, 9)
            L = R * rng.uniform(.90, 1.10)
            up = .26 + .16 * t
            droop = .60 - .1 * t
            root = c + polar(L * .06, a, R * .16)
            k.frond(root, a, L, L * .62 + .05, swatches[(i + j) % len(swatches)], up=up, droop=droop, pairs=7 if L > .35 else 5, slim=.17 + .02 / max(L, .1), sweep=.9, sag=.30, light=(.14 + .16 * t, .82 + .14 * t), thick=.010, taper=(.55, 1, .95, .70, .30), rib=bark)
            if snow and rng.random() < snow:
                s = rng.uniform(.62, .84)
                k.blade(root + polar(L * .12, a, .045 + .03 * L), a + rng.uniform(-4, 4), L * s, L * .50 * rng.uniform(.8, 1.15), 'snow', up=up, droop=droop * s, rows=4, shape=(.45, .95, 1, .80, .30), thick=.10, cup=-.30, light=(.50, .98), extra=0, both=False)
    tip = axis(1)
    for j in range(5):
        k.frond(axis(.90), j * 72, .13 * width, .10, swatches[-1], up=1.5, droop=.7, pairs=4, slim=.3, light=(.5, 1))
    k.limb([axis(.9), tip], [.016, .004], swatches[-1], sides=5)
    if snow:
        with k.at(axis(.90)):
            k.turned([(.085 * width, -.01), (.075 * width, .03), (.035 * width, height * .06), (.004, height * .095)], 'snow', sides=9, wobble=.12, light=(.5, .98), caps=False)


def icicles(k, a, b, count, long=.22, swatch='ice_pale', thick=.028, light=(.95, .35)):
    """A row of icicles hanging from the line a to b."""
    a, b = V(a), V(b)
    for i in range(count):
        p = a.lerp(b, (i + k.rng.uniform(.2, .8)) / count)
        L = long * k.rng.uniform(.35, 1.15)
        w = thick * (.6 + .6 * L / long)
        k.limb([p + UP * .03, p - UP * L * .5, p - UP * L], [w, w * .62, .003], swatch, sides=6, steps=4, light=light, grain='up', caps=(True, False))


def boughs(k, at, way, length, radius, swatch, depth, *, split=(2, 3), spread=42, shrink=.70, wander=.22, up=.25, light=(.12, .92), bark=.09, sides=9, tips=None):
    """A bare branch that forks `depth` times. Gives back its twigs' ends as
    (place, direction)."""
    tips = [] if tips is None else tips
    rng, at, way = k.rng, V(at), V(way).normalized()
    end = radius * (.62 if depth else .12)
    side = V((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, .5)))
    side = (side - way * side.dot(way)).normalized() * length * wander
    tip = at + way * length + UP * length * up * .3
    k.limb([at, at + way * length * .5 + side, tip], [radius, radius * .80, end], swatch, sides=max(5, sides), steps=7, bark=bark, light=light)
    ahead = (tip - (at + way * length * .5 + side)).normalized()
    if not depth:
        tips.append((tip, ahead))
        return tips
    n = rng.randint(*split)
    turn = rng.uniform(0, 360)
    across = ahead.orthogonal().normalized()
    for i in range(n):
        a = math.radians(turn + 360 * i / n + rng.uniform(-24, 24))
        out = across * math.cos(a) + ahead.cross(across) * math.sin(a)
        s = math.radians(spread * rng.uniform(.75, 1.2))
        d = ahead * math.cos(s) + out * math.sin(s) + UP * up
        boughs(k, tip - ahead * end * .5, d, length * shrink * rng.uniform(.85, 1.15), end * .88, swatch, depth - 1, split=split, spread=spread, shrink=shrink, wander=wander, up=up, light=light, bark=bark, sides=sides - 2, tips=tips)
    return tips


def palm(k, path, radius, reach, *, fronds=11, swatch='leaf_palm', bark='bark_palm', fruit=None, start=.25, dead=2):
    """A palm: a ringed stem along `path` and a crown of long drooping fronds."""
    top = V(path[-1])
    k.sway = lambda p, z=top.z: .8 * step(z * start, z, p.z)
    n = max(8, int(sum((V(b) - V(a)).length for a, b in zip(path, path[1:])) / .11))
    k.limb(path, [radius * 1.25, radius, radius * .82, radius * .86], bark, sides=11, steps=n * 2, light=(.18, .9), scale=.7,
           bump=lambda f, q: (1.10 if int(f * (n * 2 - 1) + .5) % 2 else .94) + .35 * max(0, 1 - f * 8) ** 2)
    k.ball(top + UP * radius * .3, (radius * 1.25, radius * 1.25, radius * 1.2), bark, rough=.1, light=(.1, .6))
    turn = k.rng.uniform(0, 360)
    for i in range(fronds):
        a = turn + i * 137.5
        t = (i + .5) / fronds
        L = reach * k.rng.uniform(.9, 1.08) * (1 - .18 * (1 - t))
        k.frond(top + UP * radius * .8 + polar(radius * .4, a), a, L, L * .46, swatch, up=1.05 - .85 * t, droop=.95 + .30 * t, pairs=15, slim=.085, sweep=.75, sag=.45 + .2 * t, rib='vine',
                light=(.18 + .1 * (1 - t), .78 + .2 * (1 - t)), taper=(.35, .85, 1, .85, .45), thick=.022, side=k.rng.uniform(-.12, .12))
    for i in range(dead):
        a = turn + 60 + i * 150
        k.frond(top + polar(radius * .6, a, -.02), a, reach * .52, reach * .24, 'straw', up=-.55, droop=.9, pairs=9, slim=.10, sweep=.8, sag=.5, rib='bark_palm', light=(.1, .6))
    if fruit == 'coconut':
        for a in (20, 140, 255):
            k.ball(top + polar(radius * 1.25, turn + a, -radius * .55), radius * .72, 'bark_dark', detail=2, rough=.05, light=(.15, .85))
    elif fruit:
        for a in (0, 125, 235):
            p = top + polar(radius * 1.1, turn + a, 0)
            q = p + polar(radius * 1.2, turn + a, -radius * 2.4)
            k.limb([p, p.lerp(q, .5) + UP * radius * .5, q], [.016, .010], 'pumpkin', sides=5)
            for _ in range(22):
                k.ball(q + V((k.rng.gauss(0, .035), k.rng.gauss(0, .035), k.rng.uniform(-.10, .09))), (.022, .022, .032), fruit, detail=1, light=(.3, .95))


def grove_palm(k, path, radius, reach, turn, *, dates=False, fronds=8):
    """Grouped palms read as separate umbrellas of folded, split leaves."""
    top = V(path[-1])
    k.sway = lambda p: .8 * step(top.z * .25, top.z, p.z)
    bands = round(top.z * 3) + 2
    k.limb(path, [radius * 1.32, radius, radius * .84, radius], 'bark_palm',
           sides=8, steps=bands * 2 + 1, scale=.7, caps=(True, False),
           bump=lambda f, q: .95 + .15 * (round(f * bands * 2) % 2) + .26 * max(0, 1 - f * 7))
    k.ball(top, (radius * 1.28, radius * 1.28, radius), 'bark_palm', detail=1)
    for a in (turn, turn + 125, turn + 240):
        p = top + polar(radius * 1.17, a, -radius * .48)
        if dates:
            for i in range(4):
                q = p + polar(radius * .58, a + i * 103, -i * radius * .90)
                k.ball(q, (radius * .71, radius * .71, radius * 1.14), 'pumpkin', detail=1)
        else:
            k.ball(p, radius * .83, 'bark_dark', detail=1, light=(.17, .85))

    # Sweep the blade along its midrib. A pair of cuts in each margin
    # suggests the leaflets without filling the entire edge with teeth.
    outline = ((0, .12, .12), (.21, .83, .78), (.35, 1, .95), (.38, .40, .99),
               (.45, .93, 1), (.49, .96, .35), (.54, .95, .89), (.65, .88, .81),
               (.68, .30, .79), (.73, .72, .74), (.76, .66, .24), (.81, .55, .54), (1, .025, .025))
    for i in range(fronds):
        tier, angle = i / (fronds - 1), turn + i * 137.5
        along, side = polar(1, angle), polar(1, angle + 90)
        length = reach * (.86 + tier * .16) * k.rng.uniform(.95, 1.06)
        rise, sag = 1.10 - tier * .77, .95 + tier * .24
        root = top + UP * radius * .54
        ps, us, vs, wind = [], [], [], []
        for t, left, right in outline:
            tone = .38 + .42 * t - tier * .20
            for offset, height, shade in ((-left, -.15, 0), (0, .12, .22), (right, -.15, .04), (0, -.19, -.11)):
                # Swept edges leave oblique slits instead of square steps.
                f = t + .085 * abs(offset)
                c = root + length * (along * (.90 * f) + UP * (rise * f - sag * f * f))
                n = (.90 * UP - along * (rise - 2 * sag * f)).normalized()
                ps.append(c + length * .205 * (side * offset + n * height * min(1, 8 * (1.02 - t))))
                us.append(.50 + .46 * offset)
                vs.append(tone + shade)
                wind.append(.14 * t)
        end = len(ps) - 4
        faces = rings(len(outline), 4) + [(3, 2, 1, 0), tuple(range(end, end + 4))]
        k.mesh(ps, faces, 'leaf_palm', us, vs, shade='auto', extra=wind)


class Hull:
    """A clinker-built boat along X, its bow toward +X. Its planks are laid
    from the keel up; at(s, t, side) finds a place on it: s -1 (stern) to 1
    (bow), t 0 (keel) to 1 (rail), side -1 or 1."""

    def __init__(self, length, beam, deep, *, stern=.0, rise=.30, sheer=.28, full=2.6):
        self.L, self.B, self.D, self.stern, self.rise, self.sheer, self.full = length, beam, deep, stern, rise, sheer, full

    def at(self, s, t, side, out=0.0):
        b = max(0, 1 - abs(s) ** self.full) ** .62
        if s < 0:
            b = max(b, self.stern * (1 if s > -1.01 else 0))
        z0 = self.D * self.rise * abs(s) ** 3.2 * (1 if s > 0 else .45)
        z1 = self.D * (1 + self.sheer * (s * s if s > 0 else .6 * s * s))
        y = self.B / 2 * b * (t ** .58) * (1 + .08 * t)
        x = self.L / 2 * s * (.90 + .10 * t)
        return V((x, side * (y + out * (.35 + .65 * t)), z0 + (z1 - z0) * t ** 1.35 - out * (1 - t)))

    def build(self, k, swatches, *, strakes=6, thick=.035, keep=None, ns=18, light=(.15, .9), rail=None, keel=None, bow=True, span=(-1, 1)):
        n = ns
        for side in (-1, 1):
            for i in range(strakes):
                t0, t1 = i / strakes, (i + 1.12) / strakes
                shift = k.rng.uniform(0, 2)
                runs, run = [], []
                for j in range(n + 1):
                    s = span[0] + (span[1] - span[0]) * j / n
                    if keep and not keep(s, (t0 + t1) / 2, side):
                        runs, run = runs + [run], []
                    else:
                        run.append(s)
                for run in runs + [run]:
                    if len(run) < 2:
                        continue
                    ps, us, vs = [], [], []
                    for s in run:
                        for t, o, v in ((t0, thick * 1.5, .62), (t1, thick * .8, .80), (t1, -thick * .1, .5), (t0, 0, .12)):
                            ps.append(self.at(s, min(t, 1.01), side, o))
                            us.append(self.L * .55 * s + shift)
                            vs.append(light[0] + (light[1] - light[0]) * clamp(v * (.75 + .35 * t) + .12 * lumps((s * 3, i, side), 4)))
                    faces = rings(len(run), 4) + [(0, 1, 2, 3), tuple((len(run) - 1) * 4 + j for j in range(4))]
                    k.mesh(ps, faces, swatches[i % len(swatches)], us, vs, shade='flat')
        if keel:
            k.limb([self.at(span[0] + (span[1] - span[0]) * j / 12, 0, 1) - UP * .02 for j in range(13)] + ([self.at(1, t, 1) + V((.03, 0, 0)) for t in (.35, .7, 1.1)] if bow else []), .042, keel, sides=6, steps=26)
        if rail:
            for side in (-1, 1):
                pts = [self.at(span[0] + (span[1] - span[0]) * j / 16, 1.0, side, thick * .8) + UP * .015 for j in range(17)]
                k.limb(pts, .034, rail, sides=6, steps=24, light=(.3, .95))
        return self


def face(k, at, size, swatch, *, eyes='closed', lit='obsidian', light=(.10, .92), jaw=.72, nose=1.0, stern=1.0, rows=46, sides=60, rough=.03, bands=0):
    """A great carved head facing -Y; size is its full (x, y, z), `at` its chin's
    foot. eyes: closed, open or hollow."""
    seed = k.rng.uniform(0, 90)
    g = lambda d, w: math.exp(-(d / w) ** 2)
    ps, us, vs = [], [], []
    for i in range(rows + 1):
        z = -1 + 2 * i / rows
        r = max(0, 1 - abs(z) ** 4.5) ** .42 * (jaw + (1 - jaw) * step(-1, -.1, z))
        for j in range(sides):
            u = -1 + 2 * j / sides
            q = math.pi * math.copysign(abs(u) ** 1.55, u)     # more points toward the front
            x, y = math.sin(q), -math.cos(q)
            m = (abs(x) ** 3.2 + abs(y) ** 3.2) ** (-1 / 3.2)
            x, y = x * m * r, y * m * r
            f = step(-.1, -.55, y)      # how much this belongs to the face
            a = abs(x)
            d = .10 * g(z - .34, .10) * step(.85, .55, a)                              # brow
            d -= .20 * stern * g(a - .40, .20) * g(z - .16, .13)                       # eye sockets
            fall = (.36 - z) / .54
            if 0 < fall < 1.12:
                d += nose * g(a, .11 + .05 * fall) * (.10 + .26 * fall) * (1 if fall < 1 else 1 - (fall - 1) / .12)
            d += nose * .10 * g(a - .16, .07) * g(z + .13, .06)                        # nostrils
            d += .13 * g(z + .37, .050) * step(.46, .28, a) + .13 * g(z + .53, .060) * step(.40, .20, a)   # lips
            d -= .10 * g(z + .45, .030) * step(.50, .36, a)
            d += .12 * g(a, .32) * g(z + .80, .13) + .06 * g(a - .56, .20) * g(z + .12, .20)               # chin, cheeks
            if eyes != 'hollow':
                e = max(0, 1 - ((a - .40) / .19) ** 2 - ((z - .15) / .10) ** 2)
                d += .15 * math.sqrt(e)
                if eyes == 'closed':
                    d -= .05 * g(z - .10 - .10 * ((a - .40) / .19) ** 2 * .4, .018) * (abs(a - .40) < .19)
            d *= f
            p = V((x * size[0] / 2, (y - d) * size[1] / 2, (z + 1) * size[2] / 2))
            n = V((x, y, z))
            p += n * rough * lumps(n, seed, 2.2) * min(size)
            ps.append(V(at) + p)
            us.append(q / TAU * 4 + .3 * z)
            tone = .42 + 1.5 * d + .16 * z + .22 * lumps(n, seed + 5, 2.4)
            if bands:
                tone += .16 * (fold(z * bands) - .5)
            vs.append(light[0] + (light[1] - light[0]) * clamp(tone))
    faces = rings(rows + 1, sides) + [tuple(range(sides)), tuple(rows * sides + j for j in range(sides))]
    k.mesh(ps, faces, swatch, us, vs, shade='auto')
    if eyes in ('open', 'hollow'):
        for s in (-1, 1):
            c = V(at) + V((s * .40 * size[0] / 2, -(.86 if eyes == 'open' else .80) * size[1] / 2, 1.15 * size[2] / 2))
            k.ball(c, (.17 * size[0] / 2, .16 * size[1] / 2, .10 * size[2] / 2), lit, detail=2, light=(.2, .95))
