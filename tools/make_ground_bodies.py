"""Bake the four ground body sets: Ledges, Crags, Boulders and Earth.

A set is the rock on the exposed sides of ground and cliff cells. It has no
mesh of its own: the game wraps these maps around the board's outline
(shaders/ground_body.vert.glsl moves the surface, ground_splat.frag's body
variant shades it), so a set is

  <Set>        locally varied albedo with a neutral mean, multiplied by rock colour
  <Set>Normal  tangent-space normal, +U along the wall and +V up it
  <Set>Orm     ambient occlusion, roughness, zero metal
  <Set>Height  R: how far the rock stands out (1 = the cell's face, 0 =
               INSET tiles behind it), G: the ragged noise that cuts the
               edge of the paint and the underside, B: embedded stones,
               which take a paler version of the rock colour

A map covers 4 tiles of wall by 2 layers and wraps on both axes. The image's
top row is the top of the upper layer.

The panels of custom/source/biome/ground_body_gouache.png supply the brush
strokes in SETS order. Their value and local colour changes follow each stone.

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
# stone mask 0..1, light worn edge 0..1 and a stable ID per piece. Keep
# paint randomness separate from the layout so rebaking keeps every join.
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
    # The chipped profile shapes the silhouette, but its noise would
    # interrupt the narrow joint. Follow the actual bed and block edges.
    gap = np.minimum(above, below)
    crack = np.maximum(1 - ss(.004, .015, gap), (1 - ss(.003, .014, joint)) * .90)
    light = ss(.035, .016, above) * ss(.007, .015, above) * ss(.008, .025, joint)
    shade = (r[2][ident] - .5) * .55 + (depth - .5) * -.75
    band = (above + .006 * lines[bed, column]) / (above + below)
    shade += .22 * ss(.36, .32, band) - .20 * ss(.70, .75, band)
    return inset, shade, crack, np.zeros_like(U), light, ident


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
    crack = 1 - ss(.003, .014, edge)
    # A narrow broken bevel on the split, and broad cut planes on either side.
    light = ss(.033, .016, edge) * ss(.006, .015, edge) * (.45 + .55 * ss(.06, -.1, ou))
    shade = (r[1][ident] - .5) * 1.1 + (rng.random(65)[split] - .5) * .55 * ss(0, .03, se)
    plane = ou + ov * (r[2][ident] - .5) * .38 + .008 * chip
    shade += (.30 * ss(-.04, -.08, plane) - .22 * ss(.05, .075, plane)) * ss(.008, .04, e)
    return inset, shade, crack, np.zeros_like(U), light, ident


def boulders(rng):
    """Chunky rounded stones fitted into each other."""
    warp = (fbm(rng, .45, .45, 3) * .030, fbm(rng, .45, .45, 3) * .030)
    ident, edge, ou, ov = cells(rng, 9, 5, .72, warp, round_=.022)
    r = rng.random((3, 45))
    e = np.maximum(edge + fbm(rng, .14, .14, 3) * .003, 0)
    dome = 1 - np.sqrt(np.clip(1 - (1 - np.clip(e / .17, 0, 1)) ** 2, 0, 1))
    inset = .006 + r[0][ident] * .036 + dome * .095 + facets(rng, ident, ou, ov, 45, .16, .16) * .35 * ss(0, .12, e) \
        + fbm(rng, .2, .2, 4) * .0045
    crack = 1 - ss(.004, .018, edge)
    # Worn crescents follow the upper edges of the individual stones.
    crown = ov - .55 * ou
    light = ss(.014, .037, e) * ss(.075, .045, e) * ss(.035, .17, crown)
    shade = (r[1][ident] - .5) * 1.05 + .32 * ss(-.015, .035, crown) - .28 * dome
    return inset, shade, crack, np.zeros_like(U), light, ident


def earth(rng):
    """Packed soil in faint layers with stones bedded in it."""
    soft = fbm(rng, .75, .5, 4)
    band = np.mod((V + soft * .045) * 3.5, 1)
    line = np.exp(-((band - .5) / .10) ** 2)
    inset = .092 + soft * .012 + line * .009 + fbm(rng, .09, .07, 3) * .0035
    # Each soft bank turns from pale to dark through its thickness.
    shade = soft * .19 + .32 * np.sin(2 * np.pi * (band - .5)) - .18 * line
    mask, crack, light = np.zeros_like(U), line * .08, np.zeros_like(U)
    pieces = np.zeros_like(U, dtype=np.int32)  # Soil is piece zero.
    start = 1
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
        ring = 1 - ss(.002, .018, -e)
        crack = np.maximum(crack, ring * .92) * (1 - s)
        shade = shade * (1 - s) + s * (r[1][ident] - .5) * .9
        light = np.maximum(light * (1 - s), s * ss(0, size * .8, ov) * .8)
        mask = np.maximum(mask, s)
        pieces = np.where(s > .5, start + ident, pieces)
        start += n
    return inset, shade, crack, mask, light, pieces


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


def painted_marks(name, u, v):
    """Read the swatch as two wrapping fields, brush value and warm/cool pigment."""
    row, col = divmod(SETS.index(name), 2)
    with Image.open(ASSETS / 'custom/source/biome/ground_body_gouache.png') as sheet:
        w, h = sheet.width // 2, sheet.height // 2
        panel = sheet.crop((col*w + 8, row*h + 8, (col+1)*w - 8, (row+1)*h - 8))
        rgb = np.asarray(panel.convert('RGB'), dtype=np.float32)

    def sample(channel, underpaint=False):
        paint = overlap_ends(overlap_ends(channel).T).T
        if underpaint:
            # A faint second application of the same pigment breaks up the
            # large planes. Offset it on the wrapped swatch so each piece
            # keeps the same brush direction right across a repeat.
            offset = (paint.shape[0] // 7, paint.shape[1] // 5)
            paint = .80 * paint + .20 * np.roll(paint, offset, axis=(0, 1))
        x, y = u * paint.shape[1], v * paint.shape[0]
        i, j = np.floor(x).astype(int), np.floor(y).astype(int)
        dx, dy = x - i, y - j

        def scan(line):
            k = line % paint.shape[0]
            return paint[k, i % paint.shape[1]] * (1 - dx) + paint[k, (i + 1) % paint.shape[1]] * dx

        return scan(j) * (1 - dy) + scan(j + 1) * dy

    red, green, blue = np.moveaxis(rgb, -1, 0)
    marks = sample(.2126 * red + .7152 * green + .0722 * blue, underpaint=True)
    # Keep the visible dabs and suppress hairline grain. Joint shading is
    # applied separately, so this filter never softens the cracks.
    marks = blur(marks, .002) - blur(marks, .16)
    brush = np.clip(marks / max(marks.std(), 1.), -2.1, 2.8)
    pigment = sample(red - blue)
    pigment = np.clip((pigment - pigment.mean()) / max(pigment.std(), 1.), -2., 2.)
    return brush, pigment


def brush_field(name, pieces, patch):
    """Sample a different part of the painting on each wrapping stone."""
    rng = np.random.default_rng(2350 + SETS.index(name))
    phase_u, phase_v, value, warmth, rose = rng.random((5, pieces.max() + 1), dtype=np.float32)
    # Integer repeats ensure a piece cut by a texture edge keeps its stroke
    # direction and phase on the other side.
    nx, ny = {'ledges': (5, 3), 'crags': (4, 2), 'boulders': (5, 3), 'earth': (3, 2)}[name]
    u = U * (nx / 4) + phase_u[pieces] + .018 * patch
    v = -V * (ny / 2) + phase_v[pieces] + .014 * patch
    brush, pigment = painted_marks(name, u, v)
    if name == 'earth':
        # Keep the warm horizontal deposits on the bank. Give its embedded
        # stones their own smaller, angled limestone marks.
        value[0] = warmth[0] = rose[0] = .5
        mineral, flecks = painted_marks('boulders', np.where(pieces % 2, -2 * u, 2 * u), 2 * v)
        brush = np.where(pieces, mineral, .82 * brush)
        pigment = np.where(pieces, flecks, pigment)
    temperature = (warmth[pieces] - .5) * 2 + .32 * pigment
    return brush, value[pieces] - .5, temperature, rose[pieces] - .5


def tintable_colour(tone, warmth, rose):
    """Vary local hues without imposing the painting's palette on a board."""
    # Remove broad colour casts with a wrapping filter. Correcting individual
    # tiles independently would create a straight line across a continuous bed.
    warmth = warmth - blur(warmth, .28)
    rose = rose - blur(rose, .28)
    gain = np.stack((.158 * warmth + .11 * rose, -.16 * rose,
                     -.195 * warmth + .10 * rose), -1)
    colour = tone[..., None] * (1 + gain)
    colour *= MEAN / colour.mean(axis=(0, 1))
    return np.clip(colour, 0, 1)


def bake(name):
    rng = np.random.default_rng(7100 + SETS.index(name))
    inset, shade, crack, stones, light, pieces = globals()[name](rng)
    inset = np.clip(inset, 0, INSET)
    grain, patch = fbm(rng, .05, .04, 3), fbm(rng, .8, .6, 3)
    wash = fbm(rng, .6, .5, 2)
    ragged = np.clip(.5 + fbm(rng, .26, .30, 4, .55) * .23, 0, 1)

    # A grid step is 1/24 tile. Round the relief over about half a step
    # before the vertex shader samples it. The overhanging foot samples
    # G at v=.71, away from the band used for the painted lip (v=.13–.35).
    relief = blur(inset, .020)
    foot = ss(.12, .04, abs(V / 2 - (1 - .71)))
    ragged = blur(ragged, .031) * (1 - foot) + blur(ragged, .068) * foot

    brush, value, warmth, rose = brush_field(name, pieces, patch)
    brush *= 1 - .65 * crack
    glint = light * (.60 + .40 * ss(-.45, .65, blur(grain, .025) + .75 * brush))
    # Model a small bevel in the normal map at the very same joint as
    # the pigment and occlusion. Keep the interiors and the grid quiet.
    out = -.80 * blur(inset, .016) - .006 * blur(crack, .003)
    out += .00043 * blur(brush, .006) + .0015 * blur(glint, .003)
    # Row 0 is the top, so up the wall is minus the row.
    du = (np.roll(out, -1, 1) - np.roll(out, 1, 1)) * TILE / 2
    dv = (np.roll(out, 1, 0) - np.roll(out, -1, 0)) * TILE / 2
    limit = .80
    slope = np.sqrt(du * du + dv * dv)
    soft = np.tanh(slope / limit) * limit / np.maximum(slope, 1e-6)
    normal = np.stack((-du * soft, -dv * soft, np.ones_like(du)), -1)
    normal /= np.linalg.norm(normal, axis=-1, keepdims=True)
    hollow = np.clip((blur(out, .07) - out) / .035, 0, 1)
    ao = np.clip(1 - hollow * .28 - crack * .29 + .010 * np.minimum(brush, 0), .25, 1)
    tone = 1 + shade * .39 + value * (.43 if name == 'earth' else .24)
    tone += wash * .018 + brush * .125 + glint * .31
    tone *= (1 - .62 * crack) * (1 - .09 * hollow)
    colour = tintable_colour(np.clip(tone, .15, 1.52), warmth, rose)
    rough = np.clip((.92 if name == 'earth' else .86) - stones * .075
                    - brush * .020 - glint * .065 + crack * .08, .6, 1)
    byte = lambda x: np.round(np.clip(x, 0, 1) * 255).astype(np.uint8)
    return {
        '': byte(srgb(colour)),
        '_normal': byte(normal * .5 + .5),
        '_orm': byte(np.stack((ao, rough, np.zeros_like(ao)), -1)),
        '_height': byte(np.stack((1 - relief / INSET, ragged, stones), -1)),
    }


def thumbnail(maps):
    """One tile of the wall, cut out ragged at the foot, for the Maker's menu.

    The menu multiplies the balanced rock colours by the selected tint.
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
