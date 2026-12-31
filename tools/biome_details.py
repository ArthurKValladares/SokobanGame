"""Compile painted material swatches and authored colour ramps for tile props.

The source palettes encode height or tip colour as V and material as U.
Keep those values while giving each detail a 2D brush field and express all
three maps in the same chart. The ground encoder supplies matching relief.
"""
import numpy as np
from PIL import Image

from biome_mesh import MAPS
from make_terrain_layers import encode, save_image
from pbr_gltf import ASSETS, Document

PAINT = ASSETS / "custom/source/biome/details.png"
# Each entry selects a square per original Blender ramp. The first 16 are
# in details.png, followed by the 16 painted cells from props.png.
# Rows follow the rendered material only, so petals, litter, caps, stems and
# shells can keep their colours even on a multi-material single primitive.
RAMPS = {
    "DryStone": (13, 13, 12, 13, 13, 13, 8, 12),
    "Ferns": (17, 8, 17, 31, 0, 29, 31, 1),
    "Flowers": (9, 17, 9, 16, 10, 16, 16, 10),
    "Hedge": (8, 19, 8, 17, 8, 8, 19, 9),
    "Pine": (10, 9, 10, 11, 0, 1, 10, 9),
    "Reeds": (11, 9, 11, 0, 10, 14, 11, 9),
    "Scree": (12, 12, 12, 13, 12, 12, 12, 12),
    "Shore": (15, 15, 21, 21, 21, 21, 31, 21),
    "Tufts": (10, 10, 10, 11, 0, 15, 10, 10),
}

# Original tube charts in Blender V order, followed by end grain along U.
# Each boundary is an exclusive upper bound. See make_ground_fences.py.
FENCES = {
    "LogRail": ((.38, 0), (.76, 1)),
    "Rope": ((.4, 0), (.7, 3)),
    "Wattle": ((.3, 0), (.55, 4), (.8, 9)),
    "IronRailing": ((.4, 6), (.8, 7)),
    "SnowFence": ((.3, 5), (.5, 8), (.6, 6), (.85, 10)),
}
TIP = {"LogRail": (2, 2), "Rope": (2,), "Wattle": (2,),
       "IronRailing": (6,), "SnowFence": (2, 11)}
FENCE_GRID = (4, 3)
LAND_GRID = (8, len(RAMPS))
INSET = 1/8

# Reuse existing paint cells in land_* for the four original Blender kits.
# Each source ramp chooses (paint family, column) in the shared atlas above.
# Keep the fallen leaves in straw and ochre, distinct from upright grass.
RUIN_RAMPS = {
    "Pebbles": (("DryStone", 4), ("DryStone", 0), ("DryStone", 7), ("DryStone", 1)),
    "Moss": (("Reeds", 2), ("DryStone", 6), ("Hedge", 3), ("DryStone", 6)),
    "Grass": (("Tufts", 3), ("Reeds", 2), ("Tufts", 3)),
    "Leaves": (("Reeds", 4), ("Reeds", 5), ("Tufts", 3)),
}


def field(sheet, index, size):
    """Sample the interior of a painted panel, clear of adjacent swatches."""
    row, col = divmod(index, 4)
    x, y = sheet.width / 4, sheet.height / 4
    box = (col*x + 6, row*y + 6, (col+1)*x - 6, (row+1)*y - 6)
    return np.asarray(sheet.resize((size, size), Image.Resampling.LANCZOS, box=box), dtype=float)


def encode_chart(rgb, profile):
    # +V is up in the tangent frame. Mirror each chart before taking
    # derivatives to keep adjacent atlas colours out of the surface maps.
    padded = np.pad(rgb[::-1], ((64, 64), (64, 64), (0, 0)), "symmetric")
    return [a[64:-64, 64:-64][::-1].copy() for a in encode(padded, profile)]


def publish(stem, charts, grid, cell, directory=MAPS):
    columns, rows = grid
    margin = int(INSET * cell)
    output = np.empty((3, rows*cell, columns*cell, 3), dtype=np.uint8)
    count = 0
    for i, (paint, profile, roughness, metal) in enumerate(charts):
        count += 1
        rgb = np.rint(np.clip(paint, 0, 255)).astype(np.uint8)
        normal, orm = encode_chart(rgb, profile)
        if roughness is not None:
            grain = orm[..., 1].astype(float)
            orm[..., 1] = np.clip(np.rint(grain - grain.mean() + roughness*255), 0, 255)
        orm[..., 2] = round(metal*255)
        row, col = divmod(i, columns)
        output[:, row*cell:(row+1)*cell, col*cell:(col+1)*cell] = np.pad(
            np.stack([rgb, normal, orm]), ((0, 0), (margin, margin), (margin, margin), (0, 0)), mode="edge")
    assert count == columns * rows
    for suffix, a in zip(("albedo", "normal", "orm"), output):
        save_image(directory / f"{stem}_{suffix}.png", a)


def fence_swatches(sheet, size):
    # Brush, response, roughness, metalness. Iron is partly painted.
    slots = [(0, "soil", .83, 0), (1, "soil", .82, 0), (2, "soil", .88, 0),
             (3, "grass", .89, 0), (4, "grass", .88, 0), (5, "soil", .76, 0),
             (6, "ice", .50, .46), (7, "ice", .61, .27), (15, "soil", .86, 0),
             (4, "grass", .88, 0), (None, "snow", None, 0), (15, "soil", .82, 0)]
    for i, (brush, profile, rough, metal) in enumerate(slots):
        if brush is None:
            snow = Image.open(MAPS / "snow_albedo.png").convert("RGB")
            paint = np.array(snow.resize((size, size), Image.Resampling.LANCZOS,
                                         box=(snow.height+12, 12, snow.width-12, snow.height-12)), float)
        else:
            paint = field(sheet, brush, size)
        if i == 9:  # Second bundle of willow, weathered on the outside.
            paint = .65 * paint[:, ::-1] + .35 * field(sheet, 15, size)
        if i == 3:  # Rope is stretched over 1.3 tiles but only 0.056 wide.
            paint = np.tile(paint[:, ::4], (1, 4, 1))
        if i not in (2, 10, 11):
            # Sides wrap around rods. Ease the two banks of the cylinder
            # cut to their common colour to avoid a longitudinal stripe.
            d = np.minimum(np.arange(size), np.arange(size)[::-1])
            weight = np.clip(d / (size * .12), 0, 1)[:, None, None]
            paint = paint*weight + (paint[0] + paint[-1])*.5*(1-weight)
        yield paint, profile, rough, metal


def land_swatches(sheet, size):
    props = Image.open(PAINT.with_name("props.png")).convert("RGB")
    for family, slots in RAMPS.items():
        path = ASSETS / f"custom/models/tile_decorations/tile_{family.lower()}_edge_01.glb"
        palette = np.asarray(Document(path).image(0))
        assert palette.shape == (16, 128, 3)
        for col, slot in enumerate(slots):
            ramp = palette[:, 8+col*16].astype(float)
            shades = np.stack([np.interp(np.linspace(0, 15, size), np.arange(16), c)
                               for c in ramp.T], axis=-1)[:, None, :]
            paint = field(sheet if slot < 16 else props, slot % 16, size)
            if col % 2:
                paint = paint[:, ::-1]
            stone = family in ("DryStone", "Scree")
            shell = family == "Shore" and col >= 2
            petal = family in ("Ferns", "Flowers") and col >= 3
            # Preserve flower and shell hues. Cooler slate, warm limestone,
            # willow and grasses draw more of their hue from the painting.
            weight = .055 if petal or shell else .40 if stone or family == "Hedge" else .23
            mean = paint.mean((0, 1))
            relief = (paint-mean) @ [.2126, .7152, .0722]
            rgb = shades * (1-weight) + paint * weight + relief[..., None] * (.49-weight*.4)
            profile = "rock" if stone else "sand" if shell else "grass"
            yield rgb, profile, .72 if shell else .83 if petal else None, 0


def prepare_maps():
    sheet = Image.open(PAINT).convert("RGB")
    publish("fence", fence_swatches(sheet, 192), FENCE_GRID, 256)
    publish("land", land_swatches(sheet, 120), LAND_GRID, 160)
    # Drifts get an uninterrupted field, with broad ripples the length
    # of a tile and soft shading towards the base.
    sand = field(sheet, 14, 384)
    sand += np.linspace(9, -24, 384)[:, None, None]
    publish("sand", [(sand, "sand", None, 0)], (1, 1), 512)


def place(uv, cell, grid):
    col = np.stack((cell % grid[0], cell // grid[0]), axis=-1)
    return (col[:, None, :] + INSET + (1-2*INSET)*uv) / grid


def fence_uv(family, uv):
    """Take each original rail, post, wire, cap or slat to its new cell."""
    v = 1 - uv[:, :, 1]
    centre = v.mean(1)
    slots = np.full(len(uv), -1)
    result = uv.astype(float)
    low = 0
    for high, cell in FENCES[family]:
        mask = (centre >= low) & (centre < high)
        slots[mask] = cell
        result[mask, :, 1] = (high - v[mask]) / (high-low)
        low = high
    for index, cell in enumerate(TIP[family]):
        mask = (centre >= low) & ((uv[:, :, 0].mean(1) // .24) == index)
        slots[mask] = cell
        result[mask, :, 0] = (uv[mask, :, 0] - .24*index)/.24
        result[mask, :, 1] = (1 - v[mask]) / (1-low)
    assert slots.min() >= 0 and result.min() > -.001 and result.max() < 1.001, family
    return place(result, slots, FENCE_GRID)


def retaining_uv(key, pos, ids, uv):
    """Keep the carpenter's grain direction, including the broken slats."""
    x, h, z = pos[ids].transpose(2, 0, 1)
    post = key.startswith("FencePost")
    if post and (uv[..., 0] == 0).any():
        # Only the iron primitive contains nails with uncharted (0, 0)
        # corners. Project both collars and nail heads onto hammered iron.
        u = .5 + 7.1*x + 1.9*z
        v = .5 + .54*(h - .47) - 3.3*z + .48*x
        return place(np.stack((u, v), axis=-1), np.full(len(ids), 6), FENCE_GRID)

    # Undo make_fence_models.swatch_uv. The last band holds every cut end.
    strip = (1 - uv[..., 1])*8
    band = strip.mean(1).astype(int)
    along = (uv[..., 0] - .035)/.93
    across = (strip - band[:, None] - .16)/.68
    # Shift and mirror the knot along successive boards, putting the warm
    # streak just under the top bevel. Tilt V across the narrow top face
    # where the source assigned the same v to both edges of the plank.
    u = np.where((band % 2)[:, None], 1-along, along)
    u = .81*u + .04 + .015*band[:, None]
    v = .87 - .76*across + (0 if post else 2.2*z)
    cut = band == 7
    if post:
        u[cut] = .5 + 10*x[cut]
        v[cut] = .5 + 10*z[cut]
    else:
        # Keep the cut, including splintered ends, in one patch of end
        # grain per rail. Rail spacings come from make_fence_models.
        center = .1775 + .195*np.rint((h[cut] - .1775)/.195)
        u[cut] = .5 + 13*z[cut]
        v[cut] = .5 - 4.5*(h[cut] - center)
    return place(np.stack((u, v), axis=-1), np.where(cut, 2, 1), FENCE_GRID)


def island_u(pos, ids):
    """Use the full width of a paint cell per blade, pebble or leaf."""
    # The sculpted parts are disconnected. Give each a full brush field,
    # even a tiny leaf, without depending on the Blender vertex ordering.
    root = np.arange(len(pos))
    while True:
        near = root.copy()
        np.minimum.at(near, ids, root[ids].min(1)[:, None])
        if np.array_equal(near, root):
            break
        root = near[near]
    x, h, z = pos.T
    projection = x - .33*z + .09*h
    lo, hi = projection.copy(), projection.copy()
    np.minimum.at(lo, root, projection)
    np.maximum.at(hi, root, projection)
    return .08 + .84*(projection - lo[root])/(hi[root] - lo[root])


def ruin_uv(family, pos, ids, uv):
    x, h, z = pos[ids].transpose(2, 0, 1)
    if family == "Moss":
        # Let the brush span neighboring cushions. Too much of the height
        # ramp here picks out every little dome as a separate bead.
        u = .5 + .64*x + .29*z + .08*h
        v = .47 + .24*uv[..., 1] + .16*z - .29*x
    else:
        # Preserve the height ramp and the leaf's lighter raised midrib.
        # The small oblique term gives flat undersides a real tangent frame.
        u = island_u(pos, ids)[ids]
        v = uv[..., 1] + .037*z + .016*x
        if family == "Pebbles":
            v = .16 + .82*v
    cells = np.array([tuple(RAMPS).index(row)*LAND_GRID[0] + col
                      for row, col in RUIN_RAMPS[family]])
    col = (uv[..., 0]*8).astype(int)
    assert (col == col[:, :1]).all()
    return place(np.stack((u, v), axis=-1), cells[col[:, 0]], LAND_GRID)


def prepare(name, pos, normals, ids, original):
    key = name.removeprefix("TileDecoration")
    uv = original[ids].astype(float)
    if key.startswith(("FencePost", "FenceSlats")):
        return retaining_uv(key, pos, ids, uv)
    for family in RUIN_RAMPS:
        if key.startswith(family):
            return ruin_uv(family, pos, ids, uv)
    for family in FENCES:
        if key.startswith(family):
            if family == "Wattle" and "Section" in key:
                # The long stakes and weaves hit the original U clamp.
                # Map each by its long axis, leaving the cut ends alone.
                centre = uv[..., 1].mean(1)
                shaft = centre > .7
                weave = (centre > .2) & ~shaft
                uv[shaft, :, 0] = .05 + .9*pos[ids[shaft], 1]
                uv[weave, :, 0] = .5 + .93*pos[ids[weave], 0]
            return fence_uv(family, uv)
    x, h, z = pos[ids].transpose(2, 0, 1)
    if key.startswith(("SnowDrift", "SnowCap", "SandDrift")):
        # A continuous oblique projection avoids stretching a single edge
        # over all four sides of corners and the tile-wide snow caps.
        u = .5 + .848*x + .099*z
        v = .51 + .587*z - .485*h - .134*x
        if key.startswith("Sand"):
            return place(np.stack((u, v), axis=-1), np.zeros(len(ids)), (1, 1))
        cap = float(key.startswith("SnowCap"))
        return np.stack(((cap + u)*.5, v), axis=-1)
    row = next(i for i, family in enumerate(RAMPS) if key.startswith(family))
    col = (uv[:, :, 0] * 8).astype(int)
    assert (col == col[:, :1]).all()
    # Open the formerly one-dimensional palette. The slight oblique terms
    # give the tops, edges and constant-colour petals an invertible basis.
    u = .50 + .715*x - .209*z + .045*h
    v = .76*uv[:, :, 1] + .24*(.61 - .27*h + .389*z + .137*x)
    return place(np.stack((u, v), axis=-1), row*8 + col[:, 0], LAND_GRID)
