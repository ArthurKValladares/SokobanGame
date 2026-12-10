#!/usr/bin/env python3
"""Generate missing ground splat maps and preserve authored material textures.

Produces PNGs in `assets/custom/textures/`:

- `ground_grass.png` — the base ground layer. Tiles seamlessly.
- `ground_rock.png`  — the detail layer blended on top. Tiles seamlessly.
- `ground_splat.png` — the shared blend weight map, used by any board without
  one of its own.
- `GroundSplatMapPuzzle<ID>.png` — one blend map per puzzle, so every
  puzzle gets its own grass/rock layout.
- `ground_splat_overworld_<ID>.png` — one blend map per stable overworld screen
  ID declared by `campaign/overworld/layout.json`.

The material layers tile; the splat maps deliberately do not. Each splat
map covers exactly one board at SPLAT_TEXELS_PER_TILE texels per tile,
which is what makes it paintable in the Maker: a repeating map would
echo every brush stroke across the board.

The board maps are discovered from `campaign/puzzles/puzzle<ID>.scr` and the
overworld layout, not hard-coded: after adding or removing a puzzle or overworld screen, re-run
this script and update the matching manifest entry. A board with no map of
its own falls back to the shared `ground_splat.png`, so a missing file degrades
to the old look rather than to untextured ground.

The material layers must tile seamlessly, because the world-grid UVs used by
`shaders/ground_splat.frag.glsl` wrap across tile boundaries: any seam would
appear as a hard grid line across the board.

The committed grass and rock layers are authored painterly textures; their
ImageGen prompts are saved in tools/ground_texture_prompts.json. Existing
material layers are preserved. Missing layers can be filled with the legacy
value-noise materials, or --regenerate-materials explicitly replaces them
with those procedural fallbacks. The generated maps and fallback materials
use fixed seeds, so regeneration reproduces the same bytes (no diff churn).
Only the standard library is used — PNGs are encoded by hand with `zlib` — so
this runs on a bare Python install without Pillow/numpy.

Tweakable knobs live in the CONSTANTS block below:
- TEXTURE_SIZE / SPLAT_SIZE: resolution of the layers and the blend map.
- *_COLOR_*: the two endpoint colors each layer interpolates between.
- *_OCTAVES / *_BASE_FREQUENCY: noise detail. More octaves = finer grain.
- SPLAT_*: control the blend map's patch scale and how hard the transition is
  (SPLAT_CONTRAST 1.0 = smooth gradient, higher = crisper rock patches).

Run from the repository root:  python tools/make_ground_textures.py

Existing splat maps are never overwritten: once a map exists it may have been
painted in the Maker, and generated and painted bytes are
indistinguishable. Pass --force to regenerate them anyway (destroying painted
work), and --prune to delete maps whose board no longer exists.
Outputs are committed assets; re-run only when a knob changes or a board is
added, then rebuild so the content pipeline re-stages them.
"""

from __future__ import annotations

import argparse
import json
import math
import pathlib
import random
import re
import struct
import sys
import zlib

# --- Tweakable constants ----------------------------------------------------

TEXTURE_SIZE = 256
# Size of the shared fallback map, which belongs to no board.
SPLAT_SIZE = 256
# Board-specific maps are exactly this many texels per board tile. The shader
# recovers the board size by dividing the map's own dimensions by this, so
# GROUND_SPLAT_TEXELS_PER_TILE in shaders/ground_splat.frag.glsl must match.
# Raising it gives finer brush detail at 4x the bytes per doubling.
SPLAT_TEXELS_PER_TILE = 32

# Grass: dark base to lighter blade highlights.
GRASS_COLOR_LOW = (46, 82, 38)
GRASS_COLOR_HIGH = (104, 148, 66)
GRASS_OCTAVES = 5
GRASS_BASE_FREQUENCY = 8
GRASS_SPECKLE = 0.10

# Rock: cool grey with brighter chipped highlights.
ROCK_COLOR_LOW = (78, 76, 74)
ROCK_COLOR_HIGH = (150, 148, 145)
ROCK_OCTAVES = 6
ROCK_BASE_FREQUENCY = 6
ROCK_SPECKLE = 0.14

# Splat map: large soft patches of rock over grass.
SPLAT_BASE_FREQUENCY = 3
SPLAT_OCTAVES = 4
SPLAT_CONTRAST = 1.9
SPLAT_BIAS = -0.04

# Each independent puzzle gets a reproducible seed from its stable ID.
OVERWORLD_SEED_OFFSET = 10_000_000

SEED = 20240607
SPLAT_SEED = SEED + 2027

OUTPUT_DIRECTORY = pathlib.Path("assets/custom/textures")
CAMPAIGN_DIRECTORY = pathlib.Path("campaign")
MANIFEST_PATH = pathlib.Path("assets/manifest.json")


# --- Tiling value noise -----------------------------------------------------


def _lattice(frequency: int, seed: int) -> list[list[float]]:
    """Random values on a frequency x frequency torus (wraps by construction)."""
    generator = random.Random(seed)
    return [
        [generator.random() for _ in range(frequency)]
        for _ in range(frequency)
    ]


def _smoothstep(t: float) -> float:
    return t * t * (3.0 - 2.0 * t)


def _sample_lattice(grid: list[list[float]], u: float, v: float) -> float:
    """Bilinear sample with smoothstep easing; wraps at the lattice edges."""
    size = len(grid)
    x = u * size
    y = v * size
    x0 = int(math.floor(x)) % size
    y0 = int(math.floor(y)) % size
    x1 = (x0 + 1) % size
    y1 = (y0 + 1) % size
    fx = _smoothstep(x - math.floor(x))
    fy = _smoothstep(y - math.floor(y))
    top = grid[y0][x0] * (1.0 - fx) + grid[y0][x1] * fx
    bottom = grid[y1][x0] * (1.0 - fx) + grid[y1][x1] * fx
    return top * (1.0 - fy) + bottom * fy


def tiling_fbm(
    size: int,
    octaves: int,
    base_frequency: int,
    seed: int,
) -> list[list[float]]:
    """Fractal value noise on a torus, normalized to 0..1."""
    grids = [
        _lattice(base_frequency * (2**octave), seed + octave * 7919)
        for octave in range(octaves)
    ]
    field = [[0.0] * size for _ in range(size)]
    total_amplitude = 0.0
    amplitude = 1.0
    for octave in range(octaves):
        grid = grids[octave]
        for y in range(size):
            v = y / size
            row = field[y]
            for x in range(size):
                row[x] += amplitude * _sample_lattice(grid, x / size, v)
        total_amplitude += amplitude
        amplitude *= 0.5

    lowest = min(min(row) for row in field)
    highest = max(max(row) for row in field)
    span = max(highest - lowest, 1e-6)
    return [[(value - lowest) / span for value in row] for row in field]


def _mix(low: tuple[int, int, int], high: tuple[int, int, int], t: float):
    t = min(max(t, 0.0), 1.0)
    return tuple(
        int(round(low[channel] + (high[channel] - low[channel]) * t))
        for channel in range(3)
    )


# --- PNG encoding (stdlib only) ---------------------------------------------


def write_png(
    path: pathlib.Path,
    rows: list[bytes],
    width: int,
    height: int,
    grayscale: bool = False,
    rgba: bool = False,
) -> None:
    """Writes an 8-bit PNG. `rows` holds `height` rows of `channels*width` bytes.

    Splat maps use RGBA weights (texture0..3), matching the in-game painter.
    Existing grayscale maps remain readable as a legacy grass/rock blend.
    """
    raw = bytearray()
    for row in rows:
        raw.append(0)  # filter type 0 (None) keeps the encoder trivial
        raw.extend(row)

    def chunk(tag: bytes, payload: bytes) -> bytes:
        return (
            struct.pack(">I", len(payload))
            + tag
            + payload
            + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
        )

    # Colour type 0 = greyscale, 2 = RGB, 6 = RGBA.
    header = struct.pack(
        ">IIBBBBB", width, height, 8, 6 if rgba else 0 if grayscale else 2, 0, 0, 0)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + chunk(b"IEND", b"")
    )


# --- Layer generation -------------------------------------------------------


def generate_material(
    size: int,
    octaves: int,
    base_frequency: int,
    color_low: tuple[int, int, int],
    color_high: tuple[int, int, int],
    speckle: float,
    seed: int,
) -> list[bytes]:
    field = tiling_fbm(size, octaves, base_frequency, seed)
    generator = random.Random(seed ^ 0x5EED)
    rows: list[bytes] = []
    for y in range(size):
        row = bytearray()
        for x in range(size):
            value = field[y][x]
            # Per-texel speckle adds grain without breaking tiling (it is
            # independent of position continuity across the seam).
            value += (generator.random() - 0.5) * speckle
            row.extend(_mix(color_low, color_high, value))
        rows.append(bytes(row))
    return rows


def generate_splat(width: int, height: int, seed: int) -> list[bytes]:
    # Splat maps no longer tile - each one covers its board exactly - but the
    # noise lattice is still generated on a square torus and sampled into the
    # board's aspect, which keeps patch size uniform on non-square boards.
    lattice = max(width, height)
    field = tiling_fbm(lattice, SPLAT_OCTAVES, SPLAT_BASE_FREQUENCY, seed)
    rows: list[bytes] = []
    for y in range(height):
        row = bytearray()
        source_y = y * lattice // max(height, 1)
        for x in range(width):
            source_x = x * lattice // max(width, 1)
            # Center, apply contrast, recenter: pushes the mix toward clean
            # grass or clean rock while keeping soft transition bands.
            centered = (
                field[source_y][source_x] + SPLAT_BIAS - 0.5
            ) * SPLAT_CONTRAST + 0.5
            # Keep the original grass/rock layout, reserving blue and alpha
            # for additional painted materials. Alpha is a weight, not opacity.
            rock = int(round(min(max(centered, 0.0), 1.0) * 255))
            row.extend((255 - rock, rock, 0, 0))
        rows.append(bytes(row))
    return rows


def discover_puzzles(root: pathlib.Path) -> list[int]:
    ids = []
    for path in (root / "puzzles").glob("puzzle*.scr"):
        match = re.fullmatch(r"puzzle(0|[1-9][0-9]*)\.scr", path.name)
        if path.is_file() and match:
            ids.append(int(match[1]))
    return sorted(ids)


def discover_overworld_screens(
    root: pathlib.Path,
) -> list[tuple[int, pathlib.Path]]:
    """Stable `(id, component path)` pairs from the composed layout."""
    layout_path = root / "overworld" / "layout.json"
    if not layout_path.is_file():
        return []
    layout = json.loads(layout_path.read_text(encoding="utf-8"))
    result: list[tuple[int, pathlib.Path]] = []
    for screen in layout.get("screens", []):
        screen_id = screen.get("id")
        file = screen.get("file")
        if not isinstance(screen_id, int) or screen_id <= 0 or not isinstance(file, str):
            raise ValueError(f"{layout_path}: invalid overworld screen entry")
        component = layout_path.parent / file
        if not component.is_file():
            raise ValueError(f"{layout_path}: missing component {file}")
        result.append((screen_id, component))
    return sorted(result)


def board_size(path: pathlib.Path) -> tuple[int, int]:
    """`(width, height)` of a `.scr` board, in tiles.

    Mirrors `Puzzle::parseDefinition`: metadata/directive lines and empty lines
    are skipped, every other line is a row, and the board is as wide as its
    longest row and as tall as its tallest layer. Rows of spaces are real rows
    - only truly empty lines separate layers.
    """
    width = 0
    height = 0
    rows_in_layer = 0
    for raw in path.read_text(encoding="utf-8").splitlines():
        if raw.startswith("@"):
            if raw.startswith("@layer"):
                height = max(height, rows_in_layer)
                rows_in_layer = 0
            continue
        if not raw:
            continue
        rows_in_layer += 1
        width = max(width, len(raw))
    height = max(height, rows_in_layer)
    if width == 0 or height == 0:
        raise ValueError(f"{path}: could not determine board size")
    return width, height


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Generate the ground splatting textures.")
    parser.add_argument(
        "--regenerate-materials",
        action="store_true",
        help="Replace the authored grass and rock textures with legacy "
             "procedural noise materials. Off by default to preserve artwork.",
    )
    parser.add_argument(
        "--force",
        action="store_true",
        help="Regenerate splat maps that already exist. WITHOUT this flag "
             "existing maps are left alone, because they may have been "
             "painted in the Maker and regenerating destroys that work.",
    )
    parser.add_argument(
        "--prune",
        action="store_true",
        help="Delete maps whose board no longer exists. Off by default: a "
             "board removed by accident would otherwise take its painted map "
             "with it.",
    )
    arguments = parser.parse_args(argv)

    materials = [
        ("ground_grass.png", GRASS_OCTAVES, GRASS_BASE_FREQUENCY,
         GRASS_COLOR_LOW, GRASS_COLOR_HIGH, GRASS_SPECKLE, SEED),
        ("ground_rock.png", ROCK_OCTAVES, ROCK_BASE_FREQUENCY,
         ROCK_COLOR_LOW, ROCK_COLOR_HIGH, ROCK_SPECKLE, SEED + 1013),
    ]
    for name, octaves, frequency, low, high, speckle, seed in materials:
        destination = OUTPUT_DIRECTORY / name
        if destination.is_file() and not arguments.regenerate_materials:
            print(f"kept authored material {name}")
            continue
        material = generate_material(
            TEXTURE_SIZE, octaves, frequency, low, high, speckle, seed)
        write_png(destination, material, TEXTURE_SIZE, TEXTURE_SIZE)

    written = ["ground_grass.png", "ground_rock.png"]
    kept = 0

    # The shared map is the fallback for any board without one of its own, and
    # the only map the Maker previews when the document has no saved board.
    # It has no board, so it uses the default square size; the shader derives
    # coverage from the map's dimensions either way.
    shared = OUTPUT_DIRECTORY / "ground_splat.png"
    if arguments.force or not shared.is_file():
        splat = generate_splat(SPLAT_SIZE, SPLAT_SIZE, SPLAT_SEED)
        write_png(shared, splat, SPLAT_SIZE, SPLAT_SIZE, rgba=True)
    else:
        kept += 1
    written.append("ground_splat.png")

    puzzles = discover_puzzles(CAMPAIGN_DIRECTORY)
    if not puzzles:
        print(
            f"warning: no puzzle files under {CAMPAIGN_DIRECTORY}; "
            "only the shared splat map was written",
            file=sys.stderr,
        )
    for puzzle in puzzles:
        name = f"GroundSplatMapPuzzle{puzzle}.png"
        written.append(name)
        destination = OUTPUT_DIRECTORY / name

        # Existing maps are left alone. Once a map exists it may have been
        # painted in the Maker, and there is no way to tell painted
        # bytes from generated ones - so the safe default is to never
        # regenerate, and to make destroying that work an explicit --force.
        if destination.is_file() and not arguments.force:
            kept += 1
            continue

        source = CAMPAIGN_DIRECTORY / "puzzles" / f"puzzle{puzzle}.scr"
        tiles_wide, tiles_high = board_size(source)
        # The shader divides the map's own dimensions by this constant to
        # recover the board size, so the two must agree exactly.
        width = tiles_wide * SPLAT_TEXELS_PER_TILE
        height = tiles_high * SPLAT_TEXELS_PER_TILE
        screen_splat = generate_splat(
            width,
            height,
            SPLAT_SEED + puzzle + 1,
        )
        write_png(destination, screen_splat, width, height, rgba=True)
        print(f"  wrote {name}: {tiles_wide}x{tiles_high} tiles -> {width}x{height}px")

    overworld_screens = discover_overworld_screens(CAMPAIGN_DIRECTORY)
    for screen_id, source in overworld_screens:
        name = f"ground_splat_overworld_{screen_id}.png"
        written.append(name)
        destination = OUTPUT_DIRECTORY / name
        if destination.is_file() and not arguments.force:
            kept += 1
            continue
        tiles_wide, tiles_high = board_size(source)
        width = tiles_wide * SPLAT_TEXELS_PER_TILE
        height = tiles_high * SPLAT_TEXELS_PER_TILE
        screen_splat = generate_splat(
            width,
            height,
            SPLAT_SEED + OVERWORLD_SEED_OFFSET + screen_id,
        )
        write_png(destination, screen_splat, width, height, rgba=True)
        print(f"  wrote {name}: {tiles_wide}x{tiles_high} tiles -> {width}x{height}px")

    if kept:
        print(f"kept {kept} existing splat map(s); pass --force to regenerate "
              "(this discards anything painted in the Maker)")

    # A map whose board is gone is orphaned, but deleting
    # it by default would throw away painted work the moment a board is
    # removed by accident, so say so and let --prune do it.
    stale = sorted(
        path for path in OUTPUT_DIRECTORY.glob("GroundSplatMapPuzzle*.png")
        if re.fullmatch(r"GroundSplatMapPuzzle[0-9]+\.png", path.name) and path.name not in written)
    stale.extend(sorted(
        path for path in OUTPUT_DIRECTORY.glob("ground_splat_overworld_*.png")
        if path.name not in written))
    for path in stale:
        if arguments.prune:
            path.unlink()
            print(f"pruned {path} (no such board)")
        else:
            print(f"note: {path} has no matching board; pass --prune to delete",
                  file=sys.stderr)

    for name in written:
        path = OUTPUT_DIRECTORY / name
        print(f"{path}: {path.stat().st_size} bytes")

    return check_manifest(puzzles, overworld_screens) | check_texel_density()


def check_texel_density() -> int:
    """Fails if the shader or the canvas disagree about texels per tile.

    Three places encode this number and all three must match: the shader
    divides a map's dimensions by it to recover the board size, the canvas
    converts world tiles to texels with it, and this script sizes the files
    with it. A mismatch is silent and disastrous - every brush stroke lands
    offset and rescaled - so it is checked here, where the maps are written.
    """
    sources = {
        "shaders/ground_splat.frag.glsl":
            r"GROUND_SPLAT_TEXELS_PER_TILE\s*=\s*([0-9]+)",
        "src/engine/SplatCanvas.hpp":
            r"texelsPerTile\s*=\s*([0-9]+)",
    }
    failed = 0
    for path, pattern in sources.items():
        file = pathlib.Path(path)
        if not file.is_file():
            print(f"warning: {path} not found; skipped density check",
                  file=sys.stderr)
            continue
        match = re.search(pattern, file.read_text(encoding="utf-8"))
        if not match:
            print(f"warning: could not read texels-per-tile from {path}",
                  file=sys.stderr)
            failed = 1
            continue
        if int(match.group(1)) != SPLAT_TEXELS_PER_TILE:
            print(
                f"error: {path} uses {match.group(1)} texels per tile but this "
                f"script uses {SPLAT_TEXELS_PER_TILE}; strokes would land "
                "offset. Make them agree and re-run.",
                file=sys.stderr,
            )
            failed = 1
    return failed


def check_manifest(
    puzzles: list[int],
    overworld_screens: list[tuple[int, pathlib.Path]],
) -> int:
    """Report boards whose manifest entry is missing, and stale entries.

    Writing the PNG is only half the job: without a `GroundSplatMapPuzzle<ID>`
    texture in the manifest the board silently falls back to the shared map,
    which still renders and so is easy to miss. A stale entry is louder (the
    content pipeline fails on the missing path) but is worth reporting here
    too, where the fix is obvious.
    """
    if not MANIFEST_PATH.is_file():
        print(f"warning: {MANIFEST_PATH} not found; skipped manifest check",
              file=sys.stderr)
        return 0

    manifest = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    declared = {
        texture["name"]
        for texture in manifest.get("textures", [])
        if re.fullmatch(r"GroundSplatMapPuzzle\d+", texture["name"])
    }
    expected = {f"GroundSplatMapPuzzle{puzzle}" for puzzle in puzzles}
    declared_overworld = {
        texture["name"]
        for texture in manifest.get("textures", [])
        if re.fullmatch(r"GroundSplatMapOverworld\d+", texture["name"])
    }
    expected_overworld = {
        f"GroundSplatMapOverworld{screen_id}"
        for screen_id, _ in overworld_screens
    }

    missing = sorted(
        (expected - declared) | (expected_overworld - declared_overworld))
    stale = sorted(
        (declared - expected) | (declared_overworld - expected_overworld))
    for name in missing:
        print(f"warning: {MANIFEST_PATH} has no texture named {name}; "
              "that board will fall back to the shared splat map",
              file=sys.stderr)
    for name in stale:
        print(f"warning: {MANIFEST_PATH} declares {name}, but no such board "
              "exists; remove it or the content pipeline will fail",
              file=sys.stderr)
    if missing or stale:
        return 1
    print(
        f"manifest: {len(expected)} puzzle and "
        f"{len(expected_overworld)} overworld splat maps declared")
    return 0


if __name__ == "__main__":
    sys.exit(main())
