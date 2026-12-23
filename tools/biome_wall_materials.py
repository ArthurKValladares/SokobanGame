"""Procedural surfaces for the six additional joined wall kits.

The terrain layers are material inputs. All charts are evaluated in their own
unit square, independently encoded with the terrain profiles and extruded
into a BC7-aligned gutter. Ramps run from the crown down to the earth.
"""
from functools import lru_cache

import numpy as np
from PIL import Image

from biome_mesh import MAPS
from make_terrain_layers import blur, encode, save_image
from pbr_gltf import ASSETS, Document


SIZE = 384
PAD = 32
FACE = SIZE - 2 * PAD
PANELS = {"adobe": 4, "hedge": 4, "ice": 3, "ruin": 3, "slate": 3, "palisade": 3}


@lru_cache(None)
def terrain(layer):
    with Image.open(ASSETS / f"custom/textures/ground_{layer}.png") as image:
        return np.asarray(image.convert("RGB"))


def sample(layer, u, v):
    """Bilinear sample of a repeating material in sRGB units."""
    tex = terrain(layer)
    x, y = u * tex.shape[1], v * tex.shape[0]
    i, j = np.floor(x).astype(int), np.floor(y).astype(int)

    def row(n):
        a = tex[n % len(tex), i % tex.shape[1]]
        b = tex[n % len(tex), (i + 1) % tex.shape[1]]
        return mix(a, b, x - i)

    return mix(row(j), row(j + 1), y - j)


def mix(a, b, amount):
    t = np.asarray(amount)[..., None]
    return a * (1. - t) + b * t


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def ruin_moss(u, v, dab):
    """Recover the broad cushions from the original, less overgrown third variant."""
    source = Document(ASSETS / "custom/models/ruin_walls/ruin_wall_03.glb")
    atlas = np.asarray(source.image(0), dtype=float)
    assert atlas.shape == (512, 1024, 3)
    # The source atlas has 1.15 tiles of wall on the left and 1.2 tiles
    # of cap on the right. Use the centre tile, excluding the mortar strip.
    def patches(region, x, y):
        pixels = region[(y * region.shape[0]).astype(int), (x * region.shape[1]).astype(int)]
        # Green excess separates olive moss from pale stone even in shadow.
        mask = 2*pixels[..., 1] - pixels[..., 0] - pixels[..., 2]
        field = blur(np.pad(mask, 12, "reflect"), 3.)[12:-12, 12:-12]
        return smooth(32, 70, field + 3*dab)

    sides = patches(atlas[:, :448], (u + .075)/1.15, v)
    top = patches(atlas[:, 512:], (u + .1)/1.2, (v + .1)/1.2)
    return sides, top


def panels(kind, u, v):
    # Brush variation at the scale of a single block, with the same
    # diagonal dabs and broken silhouettes found on the ground.
    moss = sample("grass_forest_moss", u * .42 + .2, v * .42 + .25)
    dab = (moss[..., 1] - 106) / 4
    edge = np.minimum(u, 1 - u)
    tip = np.minimum(v, 1 - v)
    rim = np.minimum(edge, tip)
    if kind == "adobe":
        # Trowelled lime plaster over a warmer earthen foundation. The
        # cut-end rings and the beam grain have their own wood charts.
        crack = sample("soil_cracked_clay", .33*u + .1, .34*v + .34)
        sun = sample("sand_desert_dunes", .45*u, .45*v)
        clay = mix(crack, sun, .35)
        plain = mix((238, 177, 110), (180, 97, 63), smooth(.45, 1., v))
        wear = smooth(.82, .91, v + .06*dab + .055*np.sin(15*u + 5*v))
        plaster = plain + (clay - [212, 161, 107]) * .8
        plaster -= wear[..., None] * [14, 16, 10]
        yield mix(plain, plaster, smooth(.10, .23, edge)), "soil"
        cap = mix((241, 183, 119), clay + [29, 22, 12], smooth(.10, .23, rim))
        yield cap, "soil"
        yield bark(u, v, dab) * .82, "soil"
        rad = np.hypot(u - .42, v - .55) + .008*dab
        rings = smooth(.48, .85, np.sin(45 * rad))
        yield mix((205, 155, 100), (164, 100, 59), rings*.66 + .3*smooth(.38, .48, rad)), "soil"
    elif kind == "palisade":
        yield bark(u, v, dab), "soil"
        # Pale axe cuts, with shafts carrying a warmer amber edge.
        cut = smooth(-.35, .3, np.sin(11*np.pi*u + 1.2*v + .18*dab))
        yield mix((228, 176, 116), (176, 111, 67), .22*cut + v*.65), "soil"
        # Both ends of a lashing return to the same cross section.
        helical = np.cos(2*np.pi*(3*u + 27*v))
        rope = mix((223, 184, 119), (165, 109, 62), smooth(.15, .95, helical))
        yield mix((206, 160, 101), rope, smooth(.10, .20, rim)), "soil"
    elif kind == "hedge":
        # The clipped canopy, the dark body beneath it, and lime tips.
        for crown, root in [((99, 133, 52), (39, 65, 30)), ((115, 143, 58), (45, 74, 29)),
                            ((68, 98, 43), (33, 52, 29)), ((149, 166, 73), (52, 79, 34))]:
            base = mix(crown, root, smooth(.05, .97, v))
            variation = (moss - [86, 106, 46]) * smooth(.10, .21, rim)[..., None]
            yield base + variation, "grass"
    elif kind == "ice":
        # Fresh fractures and suspended chalky inclusions in blue ice.
        # Frost at the joints is rougher and more diffuse than the faces.
        ice = sample("ice_frozen_pond", .58*u + .02, .58*v + .26)
        frost = sample("snow_soft", .44*u + .2, .44*v)
        depth = mix((150, 207, 232), (85, 154, 190), v)
        exposed = smooth(.83, .97, (3*v + .032*dab) % 1.)
        yield mix(depth + (ice - [187, 218, 230])*1.35, frost, .32*exposed), "ice"
        yield mix(ice + [-19, -3, 5], frost, .66*smooth(.42, 1.22, dab)), "ice"
        yield frost, "snow"
    elif kind == "slate":
        # Cold blue-grey cleavage and occasional warm oxidised seams.
        slate = sample("rock_blue_slate", .40*u + .22, .43*v + .12)
        bands = sample("rock_blue_slate", .29*u, 1.37*v)
        wash = mix((138, 150, 164), (91, 101, 121), v)
        lamina = np.sin(25*v + .2*dab) + .3*np.sin(42*v - 1.5*u)
        yield wash + (bands - [131, 139, 147])*.65 + (8*lamina)[..., None], "rock"
        yield slate + [9, 11, 13], "rock"
        yield mix((63, 70, 88), (43, 47, 62), v), "rock"
    elif kind == "ruin":
        # Soft olive patches over the slabs, with darker moss in the cracks.
        lime = sample("rock_mossy_limestone", .55*u + .01, .58*v + .13)
        sides, top = ruin_moss(u, v, dab)
        olive = moss + [61, 57, 56]
        growth = (lime[..., 1] - lime[..., 2] - 24) / 44
        cover = smooth(.38, .66, .5*growth + .21*dab + .5*v + .13*np.sin(9*u))
        weather = mix((10, 8, 8), (47, 31, 26), v)
        face = mix(lime, olive, .90*sides) - weather
        cap = mix(lime, olive, .90*top)
        yield mix(face, moss, cover*.87), "rock"
        yield mix(cap, moss + [21, 23, 8], smooth(.16, .57, growth + .19*dab)*.82), "rock"
        yield mix((107, 102, 84), (78, 70, 61), v) + dab[..., None], "rock"
    else:
        raise KeyError(kind)


def bark(u, v, dab):
    # Two repeats around the circumference let the source retain the
    # hand-placed angular offsets on individual logs.
    phase = 4*np.pi*u
    swirl = np.sin(3*phase + v*6)*.38 + .5*np.sin(phase + v*11)
    grain = np.cos(6*phase + swirl) + .39*np.cos(11*phase - swirl)
    split = smooth(.84, 1.32, grain)
    glint = smooth(-.62, -1.22, grain)
    base = mix((153, 97, 56), (87, 55, 39), v)
    return base + (glint*16 - split*24 + 1.2*dab)[..., None]


def prepare():
    MAPS.mkdir(exist_ok=True, parents=True)
    v, u = (np.indices((FACE, FACE)) + .5) / FACE
    for kind, count in PANELS.items():
        charts = []
        for color, profile in panels(kind, u, v):
            rgb = np.clip(np.rint(color), 0, 255).astype(np.uint8)
            # glTF +V and the terrain encoder's height axis are opposite.
            reflected = np.pad(rgb[::-1], ((64, 64), (64, 64), (0, 0)), "symmetric")
            normal, orm = [m[64:-64, 64:-64][::-1] for m in encode(reflected, profile)]
            charts.append((rgb, normal, orm))
        assert len(charts) == count
        for channel, blocks in zip(("albedo", "normal", "orm"), zip(*charts)):
            atlas = np.hstack([np.pad(a, ((PAD, PAD), (PAD, PAD), (0, 0)), "edge") for a in blocks])
            save_image(MAPS / f"wall_{kind}_{channel}.png", atlas)
    terrain.cache_clear()
