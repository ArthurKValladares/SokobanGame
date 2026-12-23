"""Bake the four ground body sets: Ledges, Crags, Boulders and Earth.

A set is the rock on the exposed sides of ground and cliff cells. It has no
mesh of its own: the game wraps these maps around the board's outline
(shaders/ground_body.vert.glsl moves the surface, ground_splat.frag's body
variant shades it), so a set is

  <Set>        neutral albedo; the board's rock colour multiplies it
  <Set>Normal  tangent-space normal, +U along the wall and +V up it
  <Set>Orm     ambient occlusion, roughness, zero metal
  <Set>Height  R: how far the rock stands out (1 = the cell's face, 0 =
               INSET tiles behind it), G: the ragged noise that cuts the
               edge of the paint and the underside, B: embedded stones,
               which take a paler version of the rock colour

A map covers 4 tiles of wall by 2 layers and wraps on both axes. The image's
top row is the top of the upper layer.

The four panels in custom/source/biome/ground_bodies.png supply the brush
strokes in SETS order. Only their luminance goes into the tintable rock.

python tools/make_ground_bodies.py [--only ledges] [--check]
"""
from pathlib import Path
import argparse

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / 'assets'
TILE = 512                      # pixels to a tile
W, H = 4 * TILE, 2 * TILE       # four tiles along, two layers up
INSET = .16                     # must match groundBodyInset in GroundBody.glsl
MEAN = .60                      # linear mean of every albedo, likewise
SETS = ('ledges', 'crags', 'boulders', 'earth')

U, V = np.meshgrid((np.arange(W) + .5) / TILE, 2 - (np.arange(H) + .5) / TILE)
U, V = U.astype(np.float32), V.astype(np.float32)


def ss(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def fbm(rng, along, up=None, octaves=4, gain=.5):
    """Noise of unit deviation that wraps; features `along` by `up` tiles."""
    up = up or along
    fy = np.fft.fftfreq(H, 1 / H)[:, None] / 2
    fx = np.fft.rfftfreq(W, 1 / W)[None, :] / 4
    total = 0
    for o in range(octaves):
        white = np.fft.rfft2(rng.standard_normal((H, W)))
        s = 2 ** o
        keep = np.exp(-((fx * along / s) ** 2 + (fy * up / s) ** 2) * 4.9)
        layer = np.fft.irfft2(white * keep, (H, W))
        total = total + layer / layer.std() * gain ** o
    return (total / total.std()).astype(np.float32)


def cells(rng, nu, nv, jitter=.8, warp=None, mz=1.0, round_=0):
    """Wrapping Voronoi cells: id, distance to the border in tiles, offset
    from the cell's seed. mz below one draws the cells out upwards; round_
    is the radius, in tiles, that softens the borders' corners."""
    u, v = (U, V) if warp is None else (U + warp[0], V + warp[1])
    su, sv = 4 / nu, 2 / nv
    seeds = .5 + (rng.random((nv, nu, 2)) - .5) * jitter
    iu, iv = np.floor(u / su).astype(int), np.floor(v / sv).astype(int)
    first = np.full(u.shape, 1e9, np.float32)
    ident = np.zeros(u.shape, int)
    bu, bv = np.zeros_like(u), np.zeros_like(v)
    around = [(a, b) for a in (-2, -1, 0, 1, 2) for b in (-2, -1, 0, 1, 2)]

    def seed(a, b):
        cu, cv = iu + a, iv + b
        s = seeds[cv % nv, cu % nu]
        return (cu + s[..., 0]) * su, (cv + s[..., 1]) * sv, (cv % nv) * nu + cu % nu
    for a, b in around:
        pu, pv, k = seed(a, b)
        d = (pu - u) ** 2 + ((pv - v) * mz) ** 2
        m = d < first
        first = np.where(m, d, first)
        ident = np.where(m, k, ident)
        bu, bv = np.where(m, pu, bu), np.where(m, pv, bv)
    edge = np.full(u.shape, 9, np.float32)
    near = np.zeros(u.shape, np.float32)
    for a, b in around:
        pu, pv, _ = seed(a, b)
        lu, lv = pu - bu, (pv - bv) * mz
        length = np.sqrt(lu * lu + lv * lv)
        d = (pu - u) ** 2 + ((pv - v) * mz) ** 2
        line = np.where(length > 1e-4, (d - first) / np.maximum(2 * length, 1e-4), 9)
        edge = np.minimum(edge, line)
        if round_:
            near += np.exp(-line / round_)
    if round_:
        edge = np.maximum(-np.log(np.maximum(near, 1e-30)) * round_, 0)
    return ident, edge.astype(np.float32), u - bu, v - bv


# Each set returns inset in tiles, block shade -1..1, crack depth 0..1,
# stone mask 0..1 and a light worn edge 0..1.
def ledges(rng):
    """Uneven beds that swell, thin and break back as they run along the wall."""
    tops = np.array([0, .13, .40, .55, .90, 1.07, 1.38, 1.52, 1.80])
    n = len(tops)
    # A line of noise for each bed: how its floor rises and falls, and how
    # far its front has broken back.
    lines = fbm(rng, .75, .5, 4)[rng.choice(H, n, replace=False)]
    fronts = fbm(rng, .34, .5, 4)[rng.choice(H, n, replace=False)]
    floor = tops[:, None] + lines * np.minimum(.034, .20 * np.diff(tops, append=2).min())
    floor = np.concatenate((floor, floor[:1] + 2))
    ragged = fbm(rng, .22, .12, 4) * .010
    z = floor[0] + np.mod(V + ragged - floor[0], 2)
    bed = np.clip(sum((z >= floor[i]).astype(int) for i in range(n)) - 1, 0, n - 1)
    column = np.broadcast_to(np.arange(W), U.shape)
    below, above = z - floor[bed, column], floor[bed + 1, column] - z
    lean = fbm(rng, .4, .25, 4) * .035
    joint = np.full(U.shape, 9, np.float32)
    ident = np.zeros(U.shape, int)
    off = np.zeros_like(U)
    k0 = 0
    for b in range(n):
        count = int(rng.integers(2, 4))
        ends = np.sort((np.arange(count) + rng.uniform(-.38, .38, count)) * 4 / count)
        m = bed == b
        x = np.mod(U[m] + lean[m] + below[m] * rng.uniform(-.5, .5), 4)
        ring = np.concatenate((ends - 4, ends, ends + 4))
        i = np.searchsorted(ring, x) - 1
        joint[m] = np.minimum(x - ring[i], ring[i + 1] - x)
        off[m] = x - (ring[i] + ring[i + 1]) / 2
        ident[m] = k0 + i % count
        k0 += count
    r = rng.random((3, k0))
    depth = rng.permutation(np.linspace(0, 1, n))[bed]
    chip = fbm(rng, .15, .10, 4) * .009
    bedding = np.minimum(above, below * 1.4) + chip
    split = joint + chip + .004
    worn = (1 - ss(0, .058, bedding)) ** 1.5
    broken = np.maximum(fronts[bed, column], -.8)
    # Fine partings inside the thick beds, fading in and out.
    parting = np.abs(np.mod(z * 9 + fbm(rng, .9, .3, 3) * .7, 1) - .5) * 2
    parting = (1 - ss(0, .30, parting)) * ss(-.1, .9, fbm(rng, .5, .25, 2))
    inset = .022 + depth * .046 + broken * .015 + off * (r[1][ident] - .5) * .022 + r[0][ident] * .012 \
        + (above / .3) * .012 + worn * .050 + (1 - ss(0, .035, split)) ** 1.5 * .026 \
        + fbm(rng, .30, .12, 4) * .0065 + parting * .007
    crack = np.maximum(1 - ss(0, .024, bedding), (1 - ss(0, .016, split)) * .6)
    crack = np.maximum(crack, parting * .22)
    # A broken pale lip, thin deposits across the bed and a darker foot.
    light = ss(.066, .024, above) * ss(.004, .022, bedding)
    shade = (r[2][ident] - .5) * .55 + (depth - .5) * -.75
    band = (above + .006 * lines[bed, column]) / (above + below)
    shade += .26 * ss(.38, .28, band) - .24 * ss(.70, .76, band) - .19 * parting
    return inset, shade, crack, np.zeros_like(U), light


def facets(rng, ident, ou, ov, n, su, sv, planes=3):
    r = rng.random((planes, 3, n)) - .5
    return np.max([ou * r[p, 0][ident] * su + ov * r[p, 1][ident] * sv + r[p, 2][ident] * .03
                   for p in range(planes)], axis=0)


def crags(rng):
    """Upright slabs that run through several layers."""
    warp = (fbm(rng, .7, 1.4, 3) * .030, fbm(rng, .6, .8, 2) * .03)
    ident, edge, ou, ov = cells(rng, 10, 2, .85, warp, .30)
    n = 20
    r = rng.random((4, n))
    chip = fbm(rng, .12, .20, 3)
    e = edge + chip * .005
    split, se, _, _ = cells(rng, 13, 5, .9, (warp[0] * 1.6, warp[1]), .5)
    inset = .010 + r[0][ident] * .062 + .022 + facets(rng, ident, ou, ov, n, .62, .13) \
        + (1 - ss(0, .05, e)) ** 1.5 * .055 \
        + (rng.random(65)[split] - .5) * .015 * ss(0, .03, se) \
        + fbm(rng, .13, .55, 4) * .0055
    crack = 1 - ss(0, .024, e)
    # A narrow broken bevel on the split, and broad cut planes on either side.
    light = ss(.046, .019, e) * ss(.004, .02, e) * (.45 + .55 * ss(.06, -.1, ou))
    shade = (r[1][ident] - .5) * 1.1 + (rng.random(65)[split] - .5) * .55 * ss(0, .03, se)
    plane = ou + ov * (r[2][ident] - .5) * .38 + .008 * chip
    shade += (.30 * ss(-.04, -.08, plane) - .22 * ss(.05, .075, plane)) * ss(.008, .04, e)
    return inset, shade, crack, np.zeros_like(U), light


def boulders(rng):
    """Chunky rounded stones fitted into each other."""
    warp = (fbm(rng, .45, .45, 3) * .030, fbm(rng, .45, .45, 3) * .030)
    ident, edge, ou, ov = cells(rng, 9, 5, .72, warp, round_=.022)
    r = rng.random((3, 45))
    e = np.maximum(edge + fbm(rng, .14, .14, 3) * .003, 0)
    dome = 1 - np.sqrt(np.clip(1 - (1 - np.clip(e / .17, 0, 1)) ** 2, 0, 1))
    inset = .006 + r[0][ident] * .036 + dome * .095 + facets(rng, ident, ou, ov, 45, .16, .16) * .35 * ss(0, .12, e) \
        + fbm(rng, .2, .2, 4) * .0045
    crack = 1 - ss(.0, .030, e)
    # Worn crescents follow the upper edges of the individual stones.
    crown = ov - .55 * ou
    light = ss(.014, .037, e) * ss(.075, .045, e) * ss(.035, .17, crown)
    shade = (r[1][ident] - .5) * 1.05 + .32 * ss(-.015, .035, crown) - .28 * dome
    return inset, shade, crack, np.zeros_like(U), light


def earth(rng):
    """Packed soil in faint layers with stones bedded in it."""
    soft = fbm(rng, .75, .5, 4)
    band = np.mod((V + soft * .045) * 3.5, 1)
    line = np.exp(-((band - .5) / .10) ** 2)
    inset = .092 + soft * .012 + line * .009 + fbm(rng, .09, .07, 3) * .0035
    # Each soft bank turns from pale to dark through its thickness.
    shade = soft * .19 + .32 * np.sin(2 * np.pi * (band - .5)) - .18 * line
    mask, crack, light = np.zeros_like(U), line * .18, np.zeros_like(U)
    for nu, nv, share, size, out in ((8, 4, .34, .150, .088), (17, 9, .24, .075, .045)):
        warp = (fbm(rng, .3, .3, 2) * .012, fbm(rng, .3, .3, 2) * .012)
        ident, edge, ou, ov = cells(rng, nu, nv, .7, warp, round_=.016)
        n = nu * nv
        r = rng.random((4, n))
        # The small ones stay clear of the large ones already laid.
        taken = np.zeros(n)
        np.maximum.at(taken, ident.ravel(), mask.ravel())
        keep = ((r[0] < share) & (taken < .01))[ident]
        # A stone is its cell drawn in from the borders, so no two touch.
        e = np.where(keep, edge - .022 + facets(rng, ident, ou, ov, n, .2, .2, 2) * -.10, -1)
        dome = np.sqrt(np.clip(1 - (1 - np.clip(e / (size * .62), 0, 1)) ** 2, 0, 1))
        s = ss(0, .007, e)
        inset = np.where(s > 0, inset * (1 - s) + s * (.090 - out * (.45 + .55 * dome) + fbm(rng, .12, .12, 3) * .002), inset)
        ring = np.exp(-(np.clip(-e, 0, 1) / .016) ** 2) * (e > -.5)
        crack = np.maximum(crack * (1 - s), ring * (1 - s) * .75)
        shade = shade * (1 - s) + s * (r[1][ident] - .5) * .9
        light = np.maximum(light * (1 - s), s * ss(0, size * .8, ov) * .8)
        mask = np.maximum(mask, s)
    return inset, shade, crack, mask, light


def srgb(x):
    x = np.clip(x, 0, 1)
    return np.where(x <= .0031308, x * 12.92, 1.055 * x ** (1 / 2.4) - .055)


def blur(x, tiles):
    fy = np.fft.fftfreq(H, 1 / TILE)[:, None]
    fx = np.fft.rfftfreq(W, 1 / TILE)[None, :]
    return np.fft.irfft2(np.fft.rfft2(x) * np.exp(-(fx ** 2 + fy ** 2) * (tiles * np.pi) ** 2 * 2), (H, W))


def overlap_ends(a):
    """Join opposite strips inside the painting with a smooth crossfade."""
    n = len(a) // 5
    w = ss(0, 1, np.linspace(0, 1, n, dtype=np.float32))[:, None]
    return np.concatenate((a[-n:] * (1 - w) + a[:n] * w, a[n:-n]))


def brush_field(name, shade, patch):
    """Wrap the painted panel and offset the strokes from rock to rock."""
    row, col = divmod(SETS.index(name), 2)
    with Image.open(ASSETS / 'custom/source/biome/ground_bodies.png') as sheet:
        w, h = sheet.width // 2, sheet.height // 2
        panel = sheet.crop((col*w + 8, row*h + 8, (col+1)*w - 8, (row+1)*h - 8))
        paint = np.asarray(panel.convert('L'), dtype=np.float32)
    paint = overlap_ends(overlap_ends(paint).T).T
    # Integer repeat counts over the full 4 x 2 surface. The offsets come
    # from the wrapping relief fields and are continuous across its borders.
    repeats = {'ledges': (2, 2), 'crags': (3, 1), 'boulders': (3, 2), 'earth': (2, 2)}
    nx, ny = repeats[name]
    u = (U * (nx / 4) + .22 * shade + .020 * patch) * paint.shape[1]
    v = (-V * (ny / 2) - .13 * shade + .012 * patch) * paint.shape[0]
    x, y = np.floor(u).astype(int), np.floor(v).astype(int)
    du, dv = u - x, v - y

    def scan(i):
        r = i % paint.shape[0]
        return paint[r, x % paint.shape[1]] * (1 - du) + paint[r, (x + 1) % paint.shape[1]] * du

    value = scan(y) * (1 - dv) + scan(y + 1) * dv
    marks = value - blur(value, .16)
    return np.clip(marks / max(marks.std(), 1.), -2.2, 3.2)


def bake(name):
    rng = np.random.default_rng(7100 + SETS.index(name))
    inset, shade, crack, stones, light = globals()[name](rng)
    inset = np.clip(inset, 0, INSET)
    # Keep the relief RNG sequence stable through the packed edge mask.
    grain, patch = fbm(rng, .05, .04, 3), fbm(rng, .8, .6, 3)
    wash = fbm(rng, .6, .5, 2)
    ragged = np.clip(.5 + fbm(rng, .26, .30, 4, .55) * .23, 0, 1)
    brush = brush_field(name, shade, patch) * (1 - .60 * crack)
    # Broad, quiet planes with raised chips. Leave displacement, the ragged
    # lip and the Earth pebble mask at their authored positions.
    glint = light * (.50 + .50 * ss(-.65, .45, grain + .6 * brush))
    out = -blur(inset, .009) + .00058 * blur(brush, .003) + .0017 * glint
    # Row 0 is the top, so up the wall is minus the row.
    du = (np.roll(out, -1, 1) - np.roll(out, 1, 1)) * TILE / 2
    dv = (np.roll(out, 1, 0) - np.roll(out, -1, 0)) * TILE / 2
    limit = .86
    slope = np.sqrt(du * du + dv * dv)
    soft = np.tanh(slope / limit) * limit / np.maximum(slope, 1e-6)
    normal = np.stack((-du * soft, -dv * soft, np.ones_like(du)), -1)
    normal /= np.linalg.norm(normal, axis=-1, keepdims=True)
    hollow = np.clip((blur(out, .07) - out) / .035, 0, 1)
    ao = np.clip(1 - hollow * .32 - crack * .20 + .015 * np.minimum(brush, 0), .25, 1)
    tone = 1 + shade * .37 + wash * .025 + brush * .105 + glint * .31
    tone *= (1 - .43 * crack) * (1 - .12 * hollow)
    # Keep every texel achromatic. Normalise in linear light before sRGB
    # encoding so all sets respond equally to the same board colour.
    tone = np.clip(tone, .20, 1.50)
    colour = np.repeat((tone * (MEAN / tone.mean()))[..., None], 3, axis=2)
    rough = np.clip((.91 if name == 'earth' else .86) - brush * .020
                    - glint * .06 + crack * .065, .6, 1)
    byte = lambda x: np.round(np.clip(x, 0, 1) * 255).astype(np.uint8)
    return {
        '': byte(srgb(colour)),
        '_normal': byte(normal * .5 + .5),
        '_orm': byte(np.stack((ao, rough, np.zeros_like(ao)), -1)),
        '_height': byte(np.stack((1 - inset / INSET, ragged, stones), -1)),
    }


def thumbnail(maps):
    """One tile of the wall, cut out ragged at the foot, for the Maker's menu.

    Neutral like the wall itself: the menu multiplies it by a tint.
    """
    size = 160
    part = lambda kind: np.asarray(Image.fromarray(maps[kind][H // 2 - TILE:H // 2, :TILE]).resize(
        (size, size), Image.LANCZOS), dtype=np.float32) / 255
    colour, normal, orm, height = (part(kind) for kind in ('', '_normal', '_orm', '_height'))
    normal = normal * 2 - 1
    sun = np.array([-.55, .62, .56], dtype=np.float32)
    lit = .42 + .95 * np.clip((normal * sun).sum(-1), 0, 1)
    shade = colour * (lit * orm[..., 0] ** 1.5)[..., None]
    shade = np.clip(shade / np.percentile(shade, 97), 0, 1) ** .62
    v, u = np.mgrid[0:size, 0:size] / (size - 1)
    # The corners and the foot follow the relief, as the block's outline does.
    relief = (1 - height[..., 0]) * .05
    side = np.minimum(u, 1 - u) - .02 - relief
    foot = .985 - v - (1 - height[..., 1]) * .22 - relief
    edge = np.minimum(np.minimum(side, foot), v - .012)
    alpha = np.clip(edge * size + .5, 0, 1)
    byte = lambda x: np.round(np.clip(x, 0, 1) * 255).astype(np.uint8)
    return np.dstack((byte(shade), byte(alpha)))


def target(name, kind):
    if kind == '_thumbnail':
        return ASSETS / f'custom/thumbnails/rock_{name}.png'
    folder = 'custom/pbr' if kind else 'custom/textures'
    return ASSETS / folder / f'ground_body_{name}{kind}.png'


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--only', choices=SETS)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    stale = False
    for name in [args.only] if args.only else SETS:
        maps = bake(name)
        for kind, pixels in {**maps, '_thumbnail': thumbnail(maps)}.items():
            path = target(name, kind)
            if path.exists() and np.array_equal(np.asarray(Image.open(path)), pixels):
                continue
            stale = True
            print(('stale ' if args.check else 'wrote ') + path.relative_to(ROOT).as_posix())
            if not args.check:
                Image.fromarray(pixels).save(path, optimize=True)
    return int(stale and args.check)


if __name__ == '__main__':
    raise SystemExit(main())
