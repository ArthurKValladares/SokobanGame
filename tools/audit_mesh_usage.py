"""Static mesh references in the campaign. Run with Python 3.10+ from the repo."""

import csv
import json
from collections import Counter, defaultdict
from pathlib import Path
import re
import struct


ROOT = Path(__file__).resolve().parents[1]
ENGINE = ROOT / "src/engine"
OUTPUT = ROOT / "docs/mesh-audit"
SIDES = ((0, -1), (1, 0), (0, 1), (-1, 0))
RING = SIDES + ((-1, -1), (1, -1), (1, 1), (-1, 1))
SPLIT = {
    "PressurePlate": ("PressurePlateBase", "PressurePlatePad"),
    "PulseButton": ("PulseButtonBase", "PulseButtonCap"),
    "LeverOff": ("LeverBase", "LeverHandle"),
    "Piston": ("PistonBase", "PistonRod", "PistonHead"),
    "PistonUp": ("PistonUpBase", "PistonUpRod", "PistonUpHead"),
    "RotatorClockwise": ("RotatorGear", "RotatorIconClockwise"),
    "RotatorCounterClockwise": ("RotatorGear", "RotatorIconCounterClockwise"),
}


def glb_triangles(path):
    # Count declared source triangles once per mesh primitive. No geometry decode.
    with path.open("rb") as stream:
        magic, version, _, size, tag = struct.unpack("<4sIII4s", stream.read(20))
        assert (magic, version, tag) == (b"glTF", 2, b"JSON"), path
        doc = json.loads(stream.read(size))
    total = 0
    for mesh in doc["meshes"]:
        for part in mesh["primitives"]:
            assert part.get("mode", 4) == 4, path
            ref = part.get("indices", part["attributes"]["POSITION"])
            n = doc["accessors"][ref]["count"]
            assert n % 3 == 0, path
            total += n // 3
    return total


def tile_registry():
    text = (ENGINE / "TileTypes.hpp").read_text(encoding="utf-8")
    pattern = r"""TileTypeDefinition \{ TileType::\w+, '((?:\\.|[^'])+)', "([^"]+)", """

    def code(escaped):
        return ord(escaped.encode().decode("unicode_escape"))

    labels = {code(s): name for s, name in re.findall(pattern, text)}
    hero = r"""(heroStart|wardrobe)Definition\(CharacterType::(\w+), '((?:\\.|[^'])+)'"""
    for kind, name, symbol in re.findall(hero, text):
        name = "Paladin" if name == "Rogue" else name
        labels[code(symbol)] = ("Wardrobe " if kind == "wardrobe" else "Hero ") + name
    # Joined wall family glyphs from TileTypes.hpp, excluding the older CliffWall.
    joined = {labels[c] for c in range(0x99, 0xbd)}
    return labels, joined


def read_board(path, labels):
    # High-byte wall glyphs are individual bytes. Never split on 0x85 or strip spaces.
    cells = {}
    records = defaultdict(list)
    z = None
    for line in path.read_bytes().split(b"\n"):
        row = line.rstrip(b"\r")
        if row.startswith(b"@"):
            key, _, data = row.partition(b" ")
            z = None
            if key == b"@layer":
                z, y = int(data), 0
            elif data.startswith(b"{"):
                records[key[1:].decode()].append(json.loads(data))
            elif key == b"@character":
                records["character"].append(data.decode().title())
        elif row and z is not None:
            for x, symbol in enumerate(row):
                if symbol != 32:
                    cells[x, y, z] = labels[symbol]
            y += 1
    # The on-disk format reuses glyphs and disambiguates them via directives.
    for item in records["crystal"]:
        cells[tuple(item["cell"])] = "Skipping Crystal" if item["skipping"] else "Crystal"
    for name in ("cleric", "ranger", "druid", "engineer"):
        for item in records[name]:
            prefix = "Wardrobe " if item["wardrobe"] else "Hero "
            cells[tuple(item["cell"])] = prefix + name.title()
    return cells, records


def shape(mask):
    # TileModuleGeometry.hpp. Authored turns only affect orientation.
    return ("Interior", "Edge", "Strip" if mask in (5, 10) else "Corner", "End", "")[mask.bit_count()]


def wall_piece(base, mask):
    if base.startswith("BasaltWall"):
        return f"BasaltWall{mask:02d}_{base[-2:]}"
    return base[:-2] + shape(mask) + base[-2:]


def square_cells(ground):
    # GroundTileGeometry.cpp propagates square caps across connected cohorts.
    todo = set(ground)
    square = set()
    while todo:
        group = [todo.pop()]
        for x, y, z in group:
            for dx, dy in SIDES:
                other = x + dx, y + dy, z
                if other in todo:
                    todo.remove(other)
                    group.append(other)
        if any((x + dx, y + dy, z + 1) in ground
               for x, y, z in group for dx, dy in RING + ((0, 0),)):
            square.update(group)
    return square


def neighborhoods(boards):
    # OverworldMap::visibleNeighborhood. Count a cell once, with its own
    # screen active. Other visible screens affect its edge and cap choices.
    layout = json.loads((ROOT / "campaign/overworld/layout.json").read_bytes())
    width, height = layout["screenSize"]
    slots = {Path(s["file"]).stem: s["slot"] for s in layout["screens"]}
    targets = {f"puzzle{s['target']['puzzle']}" for name in slots for s in boards[name][1]["selector"]}
    assert targets == boards.keys() - slots.keys(), "Check campaign selector coverage"
    for name in boards:
        neighbors = [(name, 0, 0)]
        if name in slots:
            x, y = slots[name]
            for other, (u, v) in slots.items():
                if name != other and max(abs(u - x), abs(v - y)) <= 1:
                    neighbors.append((other, width * (u - x), height * (v - y)))
        yield name, neighbors


def terrain(boards, neighbors):
    cells = {}
    bodies = {}
    for name, dx, dy in neighbors:
        grid, records = boards[name]
        splats = {s["name"]: s.get("body", "classic") for s in records["groundsplat"]}
        default = next(iter(splats.values()), "classic")
        paint = {}
        for item in records["groundpaint"]:
            assert set(item) == {"cell", "splat"}, "Check for per-cell ground overrides"
            paint[tuple(item["cell"])] = splats[item["splat"]]
        for (x, y, z), tile in grid.items():
            cell = x + dx, y + dy, z
            assert cell not in cells
            cells[cell] = tile
            bodies[cell] = paint.get((x, y, z), default)
    return cells, bodies


def scan_board(board, boards, neighbors, tiles, joined, placements, bodies):
    owned, records = boards[board]
    cells, rock = terrain(boards, neighbors)

    def place(name):
        placements[name][board] += 1

    def gameplay(name):
        for piece in SPLIT.get(name, (name,)):
            place(piece)

    for item in records["decoration"]:
        place(item["model"])
    for item in records["plate"]:
        gameplay(tiles[item["tile"]])
    level = next(iter(records["level"]), {})
    biome = level.get("islands", "woodland").title()
    prefix = "" if biome == "Woodland" else biome
    for bake in records["islands"]:
        assert level.get("type") != "grounded"
        for item in bake["placed"]:
            name = f"{prefix}BackgroundIsland{item['kind'] + 1:02d}"
            if item.get("far"):
                place(name + "_far")
            else:
                place(name)
                place(name + "_rocks")

    ground = {}
    groups = {}
    supports = set()
    for cell, tile in cells.items():
        model = tiles.get(tile)
        if tile.startswith("Hero "):
            name = tile[5:]
            if name == "Lorekeeper":
                name = next(iter(records["character"]), "Paladin")
            if cell in owned:
                place(name)
        elif tile in joined:
            groups[cell] = ("wall", model[:-2])
            supports.add(cell)
        elif model and model.startswith(("GroundRock", "CliffWall")):
            kind = "ground" if model.startswith("GroundRock") else "cliff"
            body = rock[cell]
            groups[cell] = (kind, body)
            if kind == "ground" and body == "classic":
                ground[cell] = model
            supports.add(cell)
        elif model:
            if model == "Glass" or model.startswith("WallStone"):
                supports.add(cell)
            if cell in owned:
                gameplay(model)

    square = square_cells(ground)
    for cell, (kind, family) in groups.items():
        if cell not in owned:
            continue
        x, y, z = cell
        missing = [groups.get((x + dx, y + dy, z)) != (kind, family) for dx, dy in RING]
        mask = sum(1 << i for i in range(4) if missing[i])
        model = tiles[cells[cell]]
        bottom = kind == "ground" and (x, y, z - 1) not in supports
        if kind == "wall":
            place(wall_piece(model, mask))
        elif family != "classic":
            # GroundBodyGeometry.cpp and IsoScenePreparer.cpp. A surrounded
            # top is flat. Every missing cardinal side adds a wall grid and
            # each unsupported ground side also has a lower fringe grid.
            count = bodies[family][board]
            count[kind] += 1
            count["top"] += int(any(missing))
            count["side"] += mask.bit_count()
            count["fringe"] += mask.bit_count() if bottom else 0
        elif kind == "cliff":
            place("CliffWall" + (shape(mask) or "Island") + model[-1])
        else:
            name = "GroundRock" + ("Bottom" if bottom else "") + ("Square" if cell in square else "")
            place(name + shape(mask) + model[-2:])
    return len(records["selector"]), len(records["decoration"])


def method(name, path, walls):
    if name.startswith("TileDecoration"):
        if "underwater_decorations" in path:
            return "underwater"
        if re.match("TileDecoration(Fence|LogRail|Rope|Wattle|IronRailing|SnowFence)", name):
            return "fence"
        return "land"
    if name.startswith("Scenery"):
        return "scenery"
    if name.startswith("Decoration_"):
        return "prop"
    if name in walls:
        return "joined wall"
    if name.startswith("WallStone"):
        return "stone wall"
    if name.startswith("GroundRock"):
        return "classic ground"
    if name.startswith("CliffWall"):
        return "classic cliff"
    if "background_islands" in path:
        if "BackgroundIsland" in name:
            return "baked far" if name.endswith("_far") else "baked near"
        return "procedural"
    return "gameplay"


def main():
    manifest = json.loads((ROOT / "assets/manifest.json").read_bytes())
    models = {m["name"]: m["path"] for m in manifest["models"]}
    tiles = {t["tile"]: t["model"] for t in manifest["tiles"]}
    labels, joined = tile_registry()
    walls = {wall_piece(tiles[tile], mask) for tile in joined for mask in range(16)}
    assert walls <= models.keys()
    files = sorted((ROOT / "campaign").rglob("*.scr"),
                   key=lambda f: (f.parent.name, int(re.search(r"\d+$", f.stem)[0])))
    assert len({f.stem for f in files}) == len(files)
    placements = defaultdict(Counter)
    bodies = defaultdict(lambda: defaultdict(Counter))
    boards = {f.stem: read_board(f, labels) for f in files}
    stats = [scan_board(name, boards, neighbors, tiles, joined, placements, bodies)
             for name, neighbors in neighborhoods(boards)]
    assert placements.keys() <= models.keys(), placements.keys() - models.keys()
    decorations = sum(y for _, y in stats)
    assert decorations == sum(v.total() for k, v in placements.items()
                              if k.startswith(("TileDecoration", "Scenery", "Decoration_")))
    rows = []
    for name, path in sorted(models.items()):
        source = method(name, path, walls)
        tri = glb_triangles(ROOT / "assets" / path)
        board = placements[name]
        known = bool(board) or source not in ("procedural", "gameplay")
        peak = max(board.values(), default=0)
        rows.append(dict(
            model=name, method=source, placements=board.total() if known else "",
            boards=len(board) if known else "", peak=peak if known else "",
            peak_board=next((k for k, n in board.items() if n == peak), ""),
            board_counts=" ".join(f"{k}={n}" for k, n in board.items()),
            triangles=tri, weighted_triangles=tri * board.total() if known else ""))
    OUTPUT.mkdir(parents=True, exist_ok=True)
    with (OUTPUT / "usage.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    print(len(files), "boards,", sum(x for x, _ in stats), "selectors,", decorations, "decorations")
    print("Method | IDs | IDs with placements | placements | weighted triangles")
    for source in sorted({r["method"] for r in rows}):
        group = [r for r in rows if r["method"] == source]
        known = [r for r in group if r["placements"] != ""]
        print(source, len(group), sum(bool(r["placements"]) for r in known),
              sum(r["placements"] for r in known) if known else "-",
              sum(r["weighted_triangles"] for r in known) if known else "-", sep=" | ")
    grid = int(re.search(r"groundBodyGrid\s*=\s*(\d+)", (ENGINE / "GroundBody.hpp").read_text())[1])
    shader = (ROOT / "shaders/include/GroundBody.glsl").read_text()
    assert grid == int(re.search(r"GROUND_BODY_GRID\s*=\s*(\d+)", shader)[1])
    print("Body | boards | counts | grid triangles | peak grids | peak board")
    for body, by_board in sorted(bodies.items()):
        total = sum(by_board.values(), Counter())
        faces = Counter({b: c["top"] + c["side"] + c["fringe"] for b, c in by_board.items()})
        peak_board, peak = faces.most_common(1)[0]
        print(body, len(by_board), dict(total), faces.total() * grid * grid * 2, peak, peak_board, sep=" | ")


if __name__ == "__main__":
    main()
