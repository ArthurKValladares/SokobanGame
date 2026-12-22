#!/usr/bin/env python3
"""Paint the lake, river and sea bed ground layers.

    python tools/make_underwater_layers.py [bed_name ...] [--sheet FILE]

Writes the albedo sources `bed_*.png` to assets/custom/source/terrain_layers/.
tools/make_terrain_layers.py then makes them game-ready and registers them,
like the ChatGPT albedos beside them.

The brushwork is not generated: every bed is built from the hand-painted
ground textures already in assets/custom/textures (turned, warped, recolored
stone by stone and laid over each other), so the beds match the land they lie
beside. Code adds only what those do not have: sand ripples, currents combed
through weed, sunken leaves, shells and the mosaic, which is the one bed that
is meant to look geometric.

Contrast is stronger than on land because the water hides much of it. All of
it wraps at the image edge. Requires numpy, scipy, scikit-image and Pillow.
"""
from __future__ import annotations

import argparse
import math
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage as ndi
from skimage.feature import peak_local_max
from skimage.segmentation import watershed

ROOT = Path(__file__).resolve().parents[1]
TEXTURES = ROOT / "assets/custom/textures"
OUT = ROOT / "assets/custom/source/terrain_layers"
S = 1024
Y, X = np.mgrid[0:S, 0:S].astype(np.float32)


# ------------------------------------------------------------- fields ---
def blur(a, sigma):
    if a.ndim == 3:
        return np.stack([blur(a[..., c], sigma) for c in range(a.shape[2])], -1)
    return ndi.gaussian_filter(a, sigma, mode="wrap")


def noise(seed, sigma, stretch=(1.0, 1.0)):
    """Smooth periodic noise, mean 0 and deviation 1."""
    w = np.random.default_rng(seed).standard_normal((S, S)).astype(np.float32)
    n = ndi.gaussian_filter(w, (sigma * stretch[1], sigma * stretch[0]), mode="wrap")
    return (n - n.mean()) / n.std()


def fbm(seed, sigma, octaves=4, gain=.55):
    n = sum(gain ** o * noise(seed + 31 * o, max(sigma / 2 ** o, 1)) for o in range(octaves))
    return n / n.std()


def step(lo, hi, x):
    t = np.clip((x - lo) / (hi - lo), 0, 1)
    return t * t * (3 - 2 * t)


def unit(a, lo=1, hi=99):
    p, q = np.percentile(a, (lo, hi))
    return np.clip((a - p) / (q - p), 0, 1)


def sample(a, dx, dy):
    at = np.stack(((Y + dy) % S, (X + dx) % S))
    if a.ndim == 2:
        return ndi.map_coordinates(a, at, order=1, mode="grid-wrap")
    return np.stack([ndi.map_coordinates(a[..., c], at, order=1, mode="grid-wrap")
                     for c in range(a.shape[2])], -1)


def wobble(a, seed, sigma, amount):
    return sample(a, noise(seed, sigma) * amount, noise(seed + 1, sigma) * amount)


# ------------------------------------------------------------- colour ---
def rgb(code):
    return np.array([int(code[i:i + 2], 16) for i in (1, 3, 5)], np.float32) / 255


def ramp(t, *colors):
    cs = np.stack([rgb(c) for c in colors])
    f = np.clip(t, 0, 1) * (len(cs) - 1)
    i = np.minimum(f.astype(int), len(cs) - 2)
    f = (f - i)[..., None]
    return cs[i] * (1 - f) + cs[i + 1] * f


def mix(a, b, alpha):
    b = rgb(b) if isinstance(b, str) else b
    return a + (b - a) * np.clip(alpha, 0, 1)[..., None]


def light(a, amount):
    return a * np.clip(1 + amount, 0, 3)[..., None]


def luminance(a):
    return a @ np.array([.2126, .7152, .0722], np.float32)


# ------------------------------------------------------ painted source ---
def periodic_resize(a, across, across_to, down, down_to, pad=16):
    """Scale by across_to/across and down_to/down. A margin that scales to
    whole pixels wraps the filter around the edge."""
    mx, my = pad * across, pad * down
    a = np.take(np.take(a, np.arange(-my, a.shape[0] + my), 0, mode="wrap"),
                np.arange(-mx, a.shape[1] + mx), 1, mode="wrap")
    size = (a.shape[1] * across_to // across, a.shape[0] * down_to // down)
    a = np.asarray(Image.fromarray(a).resize(size, Image.Resampling.LANCZOS))
    return a[pad * down_to:a.shape[0] - pad * down_to, pad * across_to:a.shape[1] - pad * across_to]


def painted(name, turns=0, flip=False, roll=(0, 0), repeat=(1, 1)):
    """A painted ground texture, turned and tiled; `repeat` is (across, down)."""
    a = np.asarray(Image.open(TEXTURES / f"ground_{name}.png").convert("RGB"))
    a = periodic_resize(a, a.shape[1], S, a.shape[0], S, 1) if a.shape[0] != S else a
    if repeat != (1, 1):
        a = periodic_resize(np.tile(a, (repeat[1], repeat[0], 1)), repeat[0], 1, repeat[1], 1)
    a = a.astype(np.float32) / 255
    a = np.rot90(a, turns)
    if flip:
        a = a[:, ::-1]
    return np.ascontiguousarray(np.roll(a, roll, (0, 1)))


def brush(name, sigma=40, **turned):
    """Only the brushwork of a painted texture: its light around zero."""
    l = luminance(painted(name, **turned))
    return l / blur(l, sigma) - 1


def whole(ids, far):
    """Join watershed regions that meet across the middle of one stone, where
    the border is nearly as far from any gap as the stones' own middles."""
    count = ids.max() + 1
    peak = ndi.maximum(far, ids, np.arange(count))
    pairs = []
    for axis in (0, 1):
        a, b = (ids[:-1], ids[1:]) if axis == 0 else (ids[:, :-1], ids[:, 1:])
        f, g = (far[:-1], far[1:]) if axis == 0 else (far[:, :-1], far[:, 1:])
        at = a != b
        pairs.append(np.stack((np.minimum(a, b)[at], np.maximum(a, b)[at], np.minimum(f, g)[at])))
    lo, hi, saddle = np.concatenate(pairs, 1)
    key, index = np.unique(lo.astype(np.int64) * count + hi.astype(np.int64), return_inverse=True)
    depth = np.zeros(len(key))
    np.maximum.at(depth, index, saddle)
    root = np.arange(count)

    def find(i):
        while root[i] != i:
            i = root[i]
        return i

    for k in np.argsort(-depth):
        i, j = divmod(int(key[k]), count)
        if depth[k] > .72 * min(peak[i], peak[j]):
            root[find(i)] = find(j)
    names = np.array([find(i) for i in range(count)])
    return np.unique(names[ids], return_inverse=True)[1].reshape(ids.shape) + 1


def stones(a, size):
    """Find the painted stones: (id-steady noise per stone, inside 0..1).

    The search runs on a tiled half-size copy so that a stone cut by the
    image edge is one stone. A stone's value is smooth noise read at its
    middle, so its two halves agree."""
    l = luminance(a)
    level = blur(l, .8) / blur(l, size * .7)
    small = np.tile(level[::2, ::2], (3, 3))
    body = ndi.gaussian_filter((small > .955).astype(np.float32), 1.2) > .5
    far = ndi.gaussian_filter(ndi.distance_transform_edt(body), 1.5)
    peaks = peak_local_max(far, min_distance=max(int(size * .16), 3), labels=body.astype(int))
    seeds = np.zeros(small.shape, int)
    seeds[tuple(peaks.T)] = np.arange(1, len(peaks) + 1)
    ids = whole(watershed(-far, seeds), far)
    middle = np.array(ndi.center_of_mass(np.ones_like(small), ids, np.arange(1, ids.max() + 1)))
    m = S // 2
    ids = ids[m:2 * m, m:2 * m]
    at = (np.rint(middle * 2).astype(int) % S)

    def value(seed):
        field = unit(noise(seed, size * .22), 3, 97)
        v = np.concatenate(([0], field[at[:, 0], at[:, 1]]))[ids]
        return np.kron(v, np.ones((2, 2), np.float32)).astype(np.float32)

    inside = ndi.zoom(np.pad(far[m:2 * m, m:2 * m], 1, mode="wrap"), 2, order=1)[2:-2, 2:-2]
    inside = inside[:S, :S] if inside.shape[0] >= S else np.pad(
        inside, ((0, S - inside.shape[0]), (0, S - inside.shape[1])), mode="edge")
    return value, np.clip(inside * 2 / (size * .4), 0, 1).astype(np.float32)


def recolor(a, value, *colors, soft=1.6, keep=1.0):
    """Paint each stone its own colour and keep the painted light on it."""
    tones = blur(ramp(value, *colors), soft)
    l = luminance(a)
    return np.clip(tones * (1 + (l / np.median(l) - 1) * keep)[..., None], 0, 1)


# -------------------------------------------------------- what is new ---
def ripples(seed, count, angle, spread=.42, rounds=14):
    """Sand ripples as water leaves them: long crests that wander, fork and
    die out. Noise is filtered to one wavelength and direction over and over,
    which is how the real pattern settles. Result about -1..1."""
    f = np.fft.fftfreq(S) * S
    fy, fx = f[:, None], f[None, :]
    r = np.hypot(fx, fy)
    d = np.abs((np.arctan2(fy, fx) - math.radians(angle) + math.pi / 2) % math.pi - math.pi / 2)
    k = np.exp(-((r - count) / (count * .20)) ** 2) * np.exp(-(d / spread) ** 2)
    a = noise(seed, 2)
    for _ in range(rounds):
        a = np.fft.ifft2(np.fft.fft2(a) * k).real
        a = np.tanh(a / a.std() * 1.15)
    return a.astype(np.float32)


def combed(seed, angle, length=54, grain=1.3, swirl=.55, field=None):
    """Noise drawn out along a wandering current, like weed lying in it."""
    theta = math.radians(angle) + noise(seed, 95) * swirl + noise(seed + 1, 38) * swirl * .35
    u, v = np.cos(theta), np.sin(theta)
    a = noise(seed + 2, grain) if field is None else field
    total = a.copy()
    for direction in (1, -1):
        px, py = np.zeros_like(X), np.zeros_like(X)
        for _ in range(length // 2):
            at = np.stack(((Y + py) % S, (X + px) % S))
            du = ndi.map_coordinates(u, at, order=0, mode="grid-wrap")
            dv = ndi.map_coordinates(v, at, order=0, mode="grid-wrap")
            px += du * 2 * direction
            py += dv * 2 * direction
            total += sample(a, px, py)
    return (total - total.mean()) / total.std(), theta


class Paint:
    """Shapes drawn twice as large, each also across the edges it crosses."""
    Q = 2

    def __init__(self):
        n = S * self.Q
        self.image = Image.new("RGBA", (n, n), (0, 0, 0, 0))
        self.draw = ImageDraw.Draw(self.image)

    def shape(self, points, color, alpha=255):
        p = np.asarray(points, np.float32) * self.Q
        fill = tuple(int(round(c * 255)) for c in color) + (alpha,)
        n = S * self.Q
        lo, hi = p.min(0), p.max(0)
        for ox in (-n, 0, n):
            for oy in (-n, 0, n):
                if hi[0] + ox < 0 or lo[0] + ox > n or hi[1] + oy < 0 or lo[1] + oy > n:
                    continue
                self.draw.polygon([(x + ox, y + oy) for x, y in p], fill=fill)

    def over(self, a, shadow=.35, offset=(3, 4), soft=3.0, edge=.5):
        layer = np.asarray(self.image.resize((S, S), Image.Resampling.BOX), np.float32) / 255
        alpha = layer[..., 3]
        color = layer[..., :3] / np.maximum(alpha, 1e-3)[..., None] * (alpha > 0)[..., None]
        dark = blur(np.roll(alpha, offset[::-1], (0, 1)), soft)
        a = light(a, -shadow * dark * (1 - alpha))
        return mix(a, color, blur(alpha, edge) * (alpha > .02))


def stroke(points, width, tip=.12):
    """A tapered brush stroke along points."""
    p = np.asarray(points, np.float32)
    t = np.linspace(0, 1, len(p))
    d = np.gradient(p, axis=0)
    d /= np.maximum(np.linalg.norm(d, axis=1, keepdims=True), 1e-6)
    side = np.stack((-d[:, 1], d[:, 0]), 1)
    w = (width * .5 * (tip + (1 - tip) * np.sin(np.pi * np.clip(t * .9 + .08, 0, 1)) ** .8))[:, None]
    return np.concatenate((p + side * w, (p - side * w)[::-1]))


def leaf_outline(kind, rng, n=36):
    """Half widths along a leaf from stalk to tip, as painted, not ruled."""
    t = np.linspace(0, 1, n)
    if kind == "oak":
        w = .30 * np.sin(np.pi * t ** .85) * (1 + .38 * np.sin(t * 5.5 * 2 * np.pi + rng.uniform(-.6, .6)))
    elif kind == "willow":
        w = .11 * np.sin(np.pi * t ** .8) ** .8
    else:
        w = .30 * np.sin(np.pi * t ** .62) ** .85 * (1 + .04 * np.sin(t * 60))
    return t, np.maximum(w * (1 + rng.normal(0, .05, n)), 0)


def leaves(paint, rng, count, colors, size, kinds=("beech", "oak", "willow"), where=None):
    for _ in range(count):
        for _ in range(40):
            c = rng.uniform(0, S, 2)
            if where is None or where[int(c[1]), int(c[0])] > rng.uniform():
                break
        angle, length = rng.uniform(0, 2 * np.pi), rng.uniform(*size)
        t, w = leaf_outline(rng.choice(kinds), rng)
        bend = rng.uniform(-.28, .28)
        mid = np.stack((t - .5, bend * (t - .5) ** 2 * 2), 1)
        turn = np.array([[np.cos(angle), np.sin(angle)], [-np.sin(angle), np.cos(angle)]])
        place = lambda p: (p * length) @ turn + c
        tone = rgb(rng.choice(colors)) * rng.uniform(.86, 1.12)
        up, down = mid + np.stack((0 * w, w), 1), mid - np.stack((0 * w, w), 1)
        fold = rng.uniform(.80, .94)
        paint.shape(place(np.concatenate((up, mid[::-1]))), np.clip(tone, 0, 1))
        paint.shape(place(np.concatenate((down, mid[::-1]))), np.clip(tone * fold, 0, 1))
        for f in np.linspace(.22, .8, 5):
            i = int(f * (len(t) - 1))
            for s in (1, -1):
                rib = [mid[i], mid[i] + [.10, s * w[i] * .8]]
                paint.shape(place(stroke(np.linspace(*rib, 5), .012)), np.clip(tone * 1.18, 0, 1), 130)
        paint.shape(place(stroke(np.concatenate(([[-.62, bend * .5]], mid)), .022)), np.clip(tone * 1.25, 0, 1))


def shell_fan(paint, c, r, angle, tone):
    """A scallop: soft scalloped rim, ribs of alternating light."""
    a = np.linspace(-1.15, 1.15, 45)
    rim = 1 + .035 * np.cos(a * 17)
    turn = np.array([[np.cos(angle), np.sin(angle)], [-np.sin(angle), np.cos(angle)]])
    place = lambda p: (np.asarray(p) * r) @ turn + c
    arc = np.stack((np.sin(a) * rim, -np.cos(a) * rim * .95), 1)
    paint.shape(place(np.concatenate((arc, [[.16, .16], [-.16, .16]]))), tone * .80)
    paint.shape(place(np.concatenate((arc * .93, [[0, .08]]))), tone)
    for i in np.linspace(-1.0, 1.0, 8):
        tip = np.array([np.sin(i), -np.cos(i) * .95])
        paint.shape(place(stroke(np.linspace([0, .06], tip * .9, 6), .10)), np.clip(tone * 1.12, 0, 1))


def pebbles(a, seed, amount, *colors, repeat=(2, 2), turns=0):
    """Painted gravel showing where `amount` (a field, 0..1) is high, whole
    stones at a time so that none is cut."""
    g = painted("soil_river_gravel", turns=turns, repeat=repeat)
    size = 74 / repeat[0]
    value, inside = stones(g, size)
    # The field is read once per stone through the stone's own light noise.
    keep = blur((amount + (value(seed) - .5) * .5 > .55).astype(np.float32), 1.0)
    body = step(.02, .16, inside) * keep
    a = light(a, -.42 * blur(np.roll(body, (3, 2), (0, 1)), 2.4) * (1 - body))
    return mix(a, recolor(g, value(seed + 1), *colors), body)


# --------------------------------------------------------------- beds ---
def rippled_sea_sand():
    a = ramp(unit(fbm(1, 90) + brush("sand_desert_dunes", turns=1) * 7), "#c39a5c", "#d9b878", "#ecd6a0", "#f2e2b8")
    w = wobble(ripples(2, 25, 97), 3, 40, 7)
    calm = step(-1.5, .3, fbm(5, 120, 3))
    shade = blur(w, 1.5) - .55 * blur(np.roll(w, -9, 0), 4)
    a = light(a, (.17 * shade * calm) + brush("rock_side", 60) * .55)
    a = mix(a, "#fbf0cc", step(.62, 1.0, w) * .42 * calm)
    a = mix(a, "#a87b45", step(.55, 1.0, -w) * .34 * calm)
    a = pebbles(a, 7, step(1.3, 2.4, fbm(9, 46)) * .9, "#fff6e4", "#c9a483", "#8d7a68", repeat=(3, 3))
    return a


def coral_rubble():
    sand = ramp(unit(fbm(11, 80) + brush("rock_side", 60, turns=2) * 6), "#dcbba0", "#efd9c0", "#f8ead6")
    a = pebbles(sand, 13, .55 + .32 * fbm(12, 60), "#fff7ee", "#f2a08c", "#e06f6a", "#fbe3d2", "#c79ad0",
                "#fff1e2", "#f0b48e", repeat=(2, 2), turns=1)
    a = pebbles(a, 17, .20 + .25 * fbm(15, 40), "#fffaf4", "#e98b80", "#f6cdb8", "#b88cc6", repeat=(4, 4))
    rng, p = np.random.default_rng(18), Paint()
    for _ in range(26):
        tone = rgb(rng.choice(["#fff3e4", "#f3a58f", "#cba3d8", "#f1c27d", "#e8837c"]))
        shell_fan(p, rng.uniform(0, S, 2), rng.uniform(17, 34), rng.uniform(0, 6.3), tone)
    for _ in range(46):   # broken coral twigs
        c, q = rng.uniform(0, S, 2), rng.uniform(0, 6.3)
        tone = rgb(rng.choice(["#e4605c", "#fbf1e6", "#f2917a"]))
        size, d = rng.uniform(16, 34), np.array([np.cos(q), np.sin(q)])
        n = np.array([-d[1], d[0]])
        t = np.linspace(-.5, .5, 7)[:, None]
        line = c + d * t * size + n * (t ** 2) * size * rng.uniform(-.7, .7)
        p.shape(stroke(line, 7.5, .6), tone * .86)
        p.shape(stroke(line - [1, 1.4], 4.4, .5), np.clip(tone * 1.1, 0, 1))
        p.shape(stroke(np.linspace(line[3], line[3] + (n * .8 + d * .5) * size * .4, 5), 5.5, .6), tone)
    return p.over(a, .42)


def weed(seed, angle, bare, *colors, length=70, swirl=.5):
    """Weed combed by a current, in beds with worn edges."""
    fine, _ = combed(seed, angle, length, 1.5, swirl)
    broad, _ = combed(seed, angle, length, 5.0, swirl)
    clump = fbm(seed + 9, 70)
    t = unit(broad * .75 + fine * .55 + clump * .9)
    a = ramp(t, *colors)
    a = light(a, .20 * np.clip(fine, -2, 2) * (.4 + .6 * t))
    cover = step(-.35, .30, clump + broad * .42 + fine * .18 + 1.0)
    shade = blur(np.roll(cover, (5, 3), (0, 1)), 5)
    return mix(light(bare, -.35 * shade), a, cover), cover, broad


def seagrass_meadow():
    bare = ramp(unit(fbm(21, 70) + brush("sand_desert_dunes", turns=1) * 6), "#a58f5a", "#c6b078", "#dcc992")
    a, cover, _ = weed(22, 62, bare, "#0f4a40", "#1f6b52", "#3a9464", "#6cbc78", "#a8dc92", length=84)
    rng, p = np.random.default_rng(23), Paint()
    _, theta = combed(22, 62, 2, 1.5, .5)
    for i in range(620):   # the blades that catch the light
        c = rng.uniform(0, S, 2)
        if cover[int(c[1]), int(c[0])] < .6:
            continue
        line, at = [c], c.copy()
        bend = rng.normal(0, .012)
        q = theta[int(c[1]), int(c[0])]
        for _ in range(11):
            q += bend
            at = at + 7.5 * np.array([np.cos(q), np.sin(q)])
            line.append(at.copy())
        tone = rgb(rng.choice(["#2c7f5c", "#4ea86c", "#86cc82", "#c0ea9c", "#1c5c4a"]))
        p.shape(stroke(line, rng.uniform(4.5, 8)), tone, 235)
    return p.over(a, .38, (3, 5), 3)


def river_stones():
    s = wobble(painted("rock_rounded_cobbles", turns=1, flip=True), 31, 60, 10)
    value, inside = stones(s, 130)
    a = recolor(s, value(32), "#efe6d2", "#c9b594", "#7f9bb0", "#d9cbb0", "#a8623f", "#f6f0e2", "#8b8f78", "#5f7d96", "#cfa877", keep=1.15)
    speck = brush("rock_side", 30) * .8
    a = light(a, speck + .14 * (inside - .5))
    silt = ramp(unit(fbm(35, 40)), "#5a4a33", "#7c6847", "#93805a")
    a = mix(a, silt, (1 - step(.02, .15, inside)) * .75)
    drift = step(.9, 1.9, fbm(36, 80) - inside * .8)
    a = mix(a, light(silt, .35 + speck), drift * .85)
    return pebbles(a, 37, (1 - step(.10, .45, inside)) * .60 + .06 * fbm(39, 40), "#f4ead6", "#9fb1bd", "#c08a5c", "#8a7a5e", repeat=(3, 3))


def pondweed():
    base = painted("grass_forest_moss", turns=1)
    a = ramp(unit(luminance(base) * 6 + fbm(41, 90) * .25), "#16350f", "#254f17", "#386d20", "#4e8a2a")
    fine, theta = combed(42, 20, 30, 2.2, 1.2)
    a = light(a, .16 * np.clip(fine, -2, 2))
    rng, clump = np.random.default_rng(43), fbm(44, 60)
    for layer, (count, size, colors) in enumerate((
            (520, (13, 22), ["#2a5d1a", "#356f20", "#2f6a26"]),
            (430, (12, 21), ["#4a8c2a", "#5b9c30", "#3f8436"]),
            (260, (10, 18), ["#7fbf3e", "#95cd4a", "#6fb648"]))):
        p = Paint()
        for _ in range(count):
            c = rng.uniform(0, S, 2)
            if clump[int(c[1]), int(c[0])] < rng.uniform(-1.6, .5) + layer * .18:
                continue
            n, r, q = rng.integers(5, 8), rng.uniform(*size), rng.uniform(0, 6.3)
            tone = rgb(rng.choice(colors))
            for k in range(n):   # a whorl of round-tipped leaves, seen from above
                w = q + k * 2 * np.pi / n + rng.normal(0, .16)
                l = r * rng.uniform(.75, 1.15)
                t = np.linspace(0, 1, 9)
                curl = rng.normal(0, .35)
                line = np.stack((np.cos(w + curl * t) * t * l, np.sin(w + curl * t) * t * l), 1) + c
                body = tone * (1 + .16 * np.cos(w + 2.2)) * rng.uniform(.93, 1.07)
                p.shape(stroke(line, l * .46, .30), np.clip(body, 0, 1))
                p.shape(stroke(line[1:-1], l * .10, .4), np.clip(body * 1.22, 0, 1), 170)
        a = p.over(a, .50, (2, 4), 3.2)
    return a


def leafy_silt():
    mud = painted("soil_packed_dirt", turns=2)
    a = ramp(unit(blur(luminance(mud), 2) * 8 + fbm(51, 100) * .5), "#4a3420", "#634a2c", "#7d6139", "#947646")
    a = light(a, brush("grass", 50, turns=1) * .6 + .05 * wobble(ripples(52, 13, 70, .7), 53, 50, 9))
    rng, where = np.random.default_rng(54), step(-1.0, 1.3, fbm(55, 75))
    drowned = Paint()
    leaves(drowned, rng, 130, ["#5e3d20", "#6d4a24", "#75562a", "#553522"], (44, 82), where=where)
    a = mix(a, drowned.over(a, .2), .68 * np.ones((S, S)))
    veil = step(-.4, 1.2, fbm(56, 45))
    a = mix(a, ramp(unit(fbm(57, 60)), "#6a5030", "#80643c"), veil * .38)
    fresh = Paint()
    leaves(fresh, rng, 92, ["#c9772a", "#dd9a38", "#a8501f", "#b9862f", "#8f9a3a", "#e3b451"], (42, 78), where=where)
    a = fresh.over(a, .55, (3, 6), 4)
    twigs = Paint()
    for _ in range(26):
        c, q = rng.uniform(0, S, 2), rng.uniform(0, 6.3)
        t = np.linspace(-1, 1, 9)[:, None]
        d = np.array([np.cos(q), np.sin(q)])
        n = np.array([-d[1], d[0]])
        line = c + d * t * rng.uniform(24, 48) + n * t ** 2 * rng.uniform(-14, 14)
        twigs.shape(stroke(line, 5, .5), rgb("#352415"))
        twigs.shape(stroke(line[4:] + 0, 3, .4), rgb("#6b4c2c"))
        twigs.shape(stroke(np.linspace(line[5], line[5] + (d + n) * 14, 5), 3.4, .4), rgb("#40301b"))
    return twigs.over(a, .5, (2, 4), 3)


def algae_stones():
    s = wobble(painted("rock_rounded_cobbles", turns=2, roll=(260, 130)), 61, 70, 14)
    value, inside = stones(s, 130)
    a = recolor(s, value(62), "#7d8672", "#9ba58c", "#6b7868", "#b3b89e", "#87927a", keep=1.2)
    a = light(a, brush("rock_side", 30, turns=1) * .8 + .12 * (inside - .5))
    a = mix(a, "#1a2a12", (1 - step(.0, .13, inside)) * .75)
    fine, _ = combed(63, 28, 46, 1.6, .7)
    broad, _ = combed(63, 28, 46, 6, .7)
    moss = ramp(unit(fine * .5 + broad * .7 + fbm(64, 30) * .6), "#234d12", "#3c7a1a", "#62a326", "#9bce45")
    slick = step(-.2, .75, fbm(65, 75) + broad * .30 + fine * .16 - (inside - .5) * .5)
    a = light(a, -.34 * blur(np.roll(slick, (5, 3), (0, 1)), 5) * (1 - slick))
    a = mix(a, "#5c7a34", step(-1.2, .6, fbm(65, 75)) * .30)
    return mix(a, moss, slick * .94)


def glacial_silt():
    snow = painted("snow_soft", turns=1)
    flow, theta = combed(71, 12, 90, 9, .8)
    swept = blur(luminance(snow), 1.5)
    t = unit(swept * 9 + flow * .22 + fbm(72, 130) * .3)
    a = ramp(t, "#6f9cb8", "#93bace", "#b4d2de", "#d6e8ec", "#eef6f4")
    a = light(a, brush("ice_frozen_pond", 40) * 1.0 + .025 * np.clip(flow, -2, 2))
    w = wobble(ripples(73, 15, 96, .6), 74, 60, 14)
    soft = step(-.6, 1.0, fbm(75, 90))
    a = mix(a, "#f4faf8", step(.3, 1.0, blur(w, 3)) * .32 * soft)
    a = mix(a, "#6b9ab5", step(.3, 1.0, -blur(w, 3)) * .26 * soft)
    return pebbles(a, 76, step(1.1, 2.1, fbm(77, 40)) * .95, "#6e8492", "#a9bcc6", "#e9f1f2", "#54697a", repeat=(2, 2), turns=1)


def icebound_gravel():
    g = painted("soil_river_gravel", turns=1, flip=True)
    value, inside = stones(g, 74)
    a = recolor(g, value(81), "#5d7a92", "#8ba6b8", "#46617a", "#b9cdd8", "#6d8798", "#9db0bb", keep=1.25)
    a = mix(a, "#22384c", (1 - step(0, .12, inside)) * .6)
    a = light(a, brush("rock_side", 30) * .6)
    glaze = painted("ice_frozen_pond", turns=1)
    ice = ramp(unit(luminance(glaze) * 7 + fbm(82, 60) * .3), "#8fc3da", "#b7dfec", "#dff4f8", "#ffffff")
    sheet = fbm(83, 85, 5, .5) + brush("snow_soft", 60) * 3 - inside * .22
    cover = step(.42, .56, sheet)
    rim = np.exp(-((sheet - .50) / .07) ** 2)
    a = light(a, -.34 * blur(np.roll(cover, (6, 4), (0, 1)), 6) * (1 - cover))
    a = mix(a, ice, cover * (.62 + .26 * step(.5, 1.5, sheet)))
    a = mix(a, "#fbffff", rim * .75 + step(.04, .14, brush("ice_frozen_pond", 14, turns=1)) * cover * .9)
    # frost settles on the tops of the stones that are still bare
    return mix(a, "#d7e9f1", step(.35, 1.0, inside) * step(-.3, 1.2, fbm(84, 40)) * .26)


def oasis_clay():
    clay = wobble(painted("soil_cracked_clay", turns=1), 91, 70, 26)
    l = luminance(clay)
    a = ramp(unit(blur(l, 3) * 8 + fbm(92, 110) * .55), "#8f4524", "#b25c30", "#cc7a42", "#e09a5c", "#eab77c")
    a = light(a, (l / blur(l, 20) - 1) * 1.5 + brush("sand_desert_dunes", turns=0) * .8)
    w = wobble(ripples(93, 11, 75, .75), 94, 60, 20)
    a = light(a, .09 * blur(w, 4) - .05 * blur(np.roll(w, -14, 0), 8))
    stain = step(.7, 1.9, fbm(95, 95) + brush("rock_side", 50) * 4)
    a = mix(a, light(np.broadcast_to(rgb("#3fa598"), a.shape), brush("rock_side", 40) * 1.4 + .06 * w), stain * .72)
    a = mix(a, "#f0d3a2", stain * (1 - stain) * 1.7)
    return pebbles(a, 96, step(.9, 2.0, fbm(97, 45)) * .92, "#f1d7b0", "#8a4a2e", "#d98f5a", "#5aa79c", "#a35f3c", repeat=(3, 3))


def mineral_crust():
    s = wobble(painted("rock", turns=1, flip=True), 101, 80, 18)
    value, inside = stones(s, 170)
    hot = blur(value(102), 1.4)
    depth = inside + .07 * fbm(103, 22) + brush("rock_side", 40) * .8
    crust = ramp(unit(blur(luminance(s), 1) * 8 + fbm(104, 90) * .3), "#cda676", "#e6cc9e", "#f5e8c8", "#fffaea")
    a = light(crust, brush("rock", 30, turns=1, flip=True) * .4)
    # each basin deepens from a pale lip through ochre to blue-green water rock
    pool = step(.50, .66, hot)
    basin = ramp(np.clip(depth * 1.12, 0, 1), "#fff6dc", "#f0b45c", "#dd7f34", "#7fbf9a", "#2fa3a0", "#1b7f92")
    a = mix(a, light(basin, brush("rock_side", 30) * .9), pool * step(.03, .18, depth))
    warm = step(.30, .44, hot) * (1 - pool)
    a = mix(a, ramp(np.clip(depth, 0, 1), "#fff4d8", "#eec178", "#dc9548"), warm * step(.05, .4, depth) * .8)
    lip = np.exp(-((depth - .07) / .055) ** 2)
    a = mix(a, "#fffdf2", lip * .75)
    return light(a, -.30 * np.exp(-((inside - .0) / .03) ** 2))


def black_sand():
    a = ramp(unit(fbm(111, 100) + brush("sand_desert_dunes", turns=1, flip=True) * 8), "#1d1a22", "#2c2833", "#3e3946", "#524b58")
    w = wobble(ripples(112, 17, 78, .5), 113, 50, 13)
    calm = step(-1.4, .5, fbm(114, 110))
    a = light(a, .34 * (blur(w, 2) - .5 * blur(np.roll(w, -12, 0), 5)) * calm + brush("rock_side", 40) * 1.4)
    a = mix(a, "#857a88", step(.6, 1.0, w) * .42 * calm)
    a = mix(a, "#5d6b3d", step(.5, 2.0, fbm(115, 60)) * step(.0, .8, -w) * .30)   # olivine in the troughs
    return pebbles(a, 116, step(.95, 2.0, fbm(117, 42)) * .92, "#16131a", "#8c4a34", "#5b5462", "#c06a42", "#36303c", repeat=(3, 3))


def pillow_lava():
    s = wobble(painted("rock_rounded_cobbles", flip=True, roll=(90, 400)), 121, 85, 24)
    value, inside = stones(s, 130)
    a = recolor(s, value(122), "#2e2932", "#433c47", "#38323c", "#524955", "#2a262e", keep=1.5)
    skin, _ = combed(123, 60, 40, 3, 1.3)       # ropes in the cooled skin
    a = light(a, .10 * np.clip(skin, -2, 2) * step(.2, .7, inside) + brush("rock_dark_basalt", 40) * 1.2 + .22 * (inside - .45))
    a = mix(a, "#7a6f7c", step(.55, 1.0, inside) * step(0, 1.6, fbm(124, 40)) * .38)
    heat = step(-.35, 1.1, fbm(125, 95))
    crack = np.exp(-(inside / .10) ** 2)
    glow = np.exp(-(inside / .26) ** 2)
    a = mix(a, "#141016", crack * .85)
    a = mix(a, "#a52c12", glow * heat * .55)
    ember = np.clip(crack * heat * (1 + .35 * fbm(126, 14)), 0, 1)
    return mix(a, ramp(ember, "#7e1d0e", "#d8461a", "#ff8a2c", "#ffd267"), step(.12, .6, ember))


def sunken_mosaic():
    """The laid one: square stones on a ruled pattern, worn and part buried."""
    n, px = 32, S // 32
    rng = np.random.default_rng(131)
    gx, gy = X / px, Y / px
    jx, jy = noise(132, 26) * .05, noise(133, 26) * .05
    cx, cy = np.floor(gx + jx).astype(int) % n, np.floor(gy + jy).astype(int) % n
    fx, fy = (gx + jx) % 1, (gy + jy) % 1
    i, j = np.mgrid[0:n, 0:n]
    u, v = np.abs(j % 16 - 7.5), np.abs(i % 16 - 7.5)
    d = u + v
    plan = np.full((n, n, 3), rgb("#efe5cd"), np.float32)
    for mask, tone in (((d >= 7) & (d < 9), "#2c7f9a"), (d < 6, "#f4ead2"), (d < 5, "#c4502f"),
                       (d < 3, "#e2ae3e"), (d < 1.5, "#c4502f"), (d >= 13, "#49a8a0"), (d >= 15, "#2c7f9a")):
        plan[mask] = rgb(tone)
    plan *= (1 + rng.normal(0, .075, (n, n)))[..., None]
    a = plan[cy, cx]
    edge = np.minimum(np.minimum(fx, 1 - fx), np.minimum(fy, 1 - fy))
    chip = edge + .045 * noise(134, 3)
    a = light(a, brush("rock_side", 30) * 1.0 + .10 * (.5 - fy))
    a = mix(a, "#6f6a58", 1 - step(.05, .10, chip))
    silt = ramp(unit(fbm(135, 50) + brush("rock_side", 50) * 5), "#9c8a5e", "#b8a676", "#cdbd90")
    lost = step(.75, 1.25, fbm(136, 75) + .30 * fbm(137, 14))
    a = light(a, -.25 * blur(lost, 5) * (1 - lost))
    a = mix(a, silt, lost * .92)
    fine, _ = combed(138, 40, 30, 2, 1.0)
    return mix(a, ramp(unit(fine), "#3a6a2c", "#6b9a42"), step(.9, 1.7, fbm(139, 45) + .25 * fine) * .75)


def drowned_paving():
    s = painted("autumn_rock", turns=1, flip=True)
    value, inside = stones(s, 220)
    a = recolor(s, value(141), "#c4cbc0", "#e3e4d6", "#aebbb4", "#d5d6c4", "#98a9a4", keep=1.5)
    l = luminance(s)
    a = light(a, brush("rock_white_marble", 40) * .7 + brush("rock_side", 30) * .5)
    gap = step(.03, .12, 1 - blur(l, 1) / blur(l, 26))
    joint = np.clip(blur(gap, 1.5) * 1.3, 0, 1)
    fine, _ = combed(142, 35, 34, 2, .9)
    moss = ramp(unit(fine + fbm(143, 25)), "#24421c", "#3f6c2a", "#6a9a40", "#93bb5a")
    a = mix(a, "#2d3b2c", joint * .72)
    grown = step(.35, 1.2, blur(joint, 7) * 3.2 + fbm(144, 80) * .55 + .16 * fine)
    a = light(a, -.22 * blur(np.roll(grown, (4, 3), (0, 1)), 4) * (1 - grown))
    a = mix(a, moss, grown * .9)
    silt = step(.9, 1.9, fbm(145, 85) + brush("rock_side", 60) * 3)
    return mix(a, light(np.broadcast_to(rgb("#b7a97c"), a.shape), brush("rock_side", 40) * 1.2), silt * .70)


def slate_shingle():
    g = wobble(painted("soil_river_gravel", repeat=(1, 2)), 151, 90, 26)
    value, inside = stones(g, 52)
    a = recolor(g, value(152), "#45566a", "#6f8499", "#38475a", "#8fa2b2", "#566a80", "#9a6b4c", "#a9b8c2", "#4c5f75", keep=1.35)
    a = light(a, brush("rock_blue_slate", 30) * 1.0 + brush("rock_side", 24) * .5 + .12 * (inside - .4))
    a = mix(a, "#18222e", (1 - step(0, .16, inside)) * .66)
    a = light(a, .10 * np.clip(fbm(153, 110), -1.5, 1.5))
    return mix(a, "#c5d3da", step(.5, 1.0, inside) * step(.2, 1.6, fbm(154, 34)) * .30)


BEDS = {f.__name__: f for f in (
    rippled_sea_sand, coral_rubble, seagrass_meadow, river_stones, pondweed, leafy_silt, algae_stones,
    glacial_silt, icebound_gravel, oasis_clay, mineral_crust, black_sand, pillow_lava, sunken_mosaic,
    drowned_paving, slate_shingle)}


def make(name):
    a = np.rint(np.clip(BEDS[name](), 0, 1) * 255).astype(np.uint8)
    path = OUT / f"bed_{name}.png"
    if not path.exists() or not np.array_equal(np.asarray(Image.open(path)), a):
        Image.fromarray(a).save(path)
    return name


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("names", nargs="*", help="beds to paint; all of them without any")
    parser.add_argument("--sheet", type=Path, help="also write a contact sheet of the painted beds")
    args = parser.parse_args()
    names = [n.removeprefix("bed_") for n in args.names] or list(BEDS)
    if unknown := set(names) - set(BEDS):
        parser.error(f"unknown beds: {', '.join(sorted(unknown))}")
    from concurrent.futures import ProcessPoolExecutor
    with ProcessPoolExecutor(min(6, len(names))) as pool:
        for name in pool.map(make, names):
            print("painted", name, flush=True)
    if args.sheet:
        c, k = 480, 4
        sheet = Image.new("RGB", (k * c, -(-len(names) // k) * c))
        for i, name in enumerate(names):
            tile = Image.open(OUT / f"bed_{name}.png").resize((c - 6, c - 6), Image.Resampling.LANCZOS)
            sheet.paste(tile, (i % k * c, i // k * c))
        sheet.save(args.sheet)


if __name__ == "__main__":
    main()
