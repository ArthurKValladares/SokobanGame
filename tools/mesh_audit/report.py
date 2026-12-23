"""Join measured evidence, placement counts and art judgments into an offline review."""
import csv
import json
import re
import sys
from collections import Counter, defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from audit_mesh_geometry import DOC, OUT, records, write_rows
import make_energy_plate_models as plates

EXAMPLES = [
    "SceneryHighlandHeather", "SceneryHighlandBothy",
    "SceneryBogWeepingWillow", "SceneryJungleBambooClump",
]
BIOMES = r"Scenery(Meadow|Autumn|Anywhere|Highland|Snow|Frozen|Desert|Canyon|Volcanic|Beach|Jungle|Bog|Marble)"
CATEGORIES = {
    "joined wall": "Walls", "stone wall": "Walls", "classic cliff": "Cliffs",
    "classic ground": "Ground", "land": "Tile details", "fence": "Fences",
    "underwater": "Underwater", "scenery": "Scenery", "baked near": "Background",
    "baked far": "Background", "procedural": "Background", "prop": "Props",
    "gameplay": "Gameplay", "attachment": "Attachment",
}


def rows(file):
    with file.open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f))


def lookup(file, key="model"):
    data = rows(file)
    index = {r[key]: r for r in data}
    assert len(index) == len(data), file
    return index


def classify(n, method, kind, rules):
    group = CATEGORIES[method]
    if group == "Scenery":
        return group, re.match(BIOMES, n)[1]
    if group == "Walls":
        return group, "WallStone" if n.startswith("WallStone") else n.split("Wall")[0] + "Wall"
    if group == "Cliffs":
        return group, "CliffWall"
    if group == "Ground":
        return group, "GroundRockBottom" if n.startswith("GroundRockBottom") else "GroundRock"
    if group == "Background":
        if n.endswith("_rocks"):
            return group, "Island rocks"
        if n.endswith("_far"):
            return group, "Distant assembly"
        if "BackgroundTree" in n:
            return group, "Island tree"
        return group, "Island pond" if n.endswith("Pond") else "Island body"
    if group in ("Tile details", "Underwater", "Fences"):
        family = re.sub(r"(Edge|End|Corner|Strip)?\d+$", "", n.removeprefix("TileDecoration"))
        if group == "Fences" and family not in rules:
            family = "Fence parts"
        return group, family
    if n.startswith("Decoration_Rig"):
        return "References", "Rig reference"
    if n.startswith("Decoration_"):
        return "Props", "Prop"
    if kind == "skinned" and n != "CrumblingFloorShards":
        return "Characters", "Robot" if n == "Robot" else "Hero"
    if kind == "attachment":
        return group, "Accessory"
    for prefix, family in [("Lever", "Lever"), ("PulseButton", "Pulse button"),
                           ("PressurePlate", "Pressure plate")]:
        if n.startswith(prefix):
            return group, family
    return group, n if n in rules else "Puzzle piece"


def assessment(n, category, family, cost, rules, scenery):
    if category == "Scenery":
        note = scenery[n]
        reduce, inspect = 8000, 5000
    else:
        note = rules[family]
        reduce, inspect = (int(note[k] or 0) for k in ("reduce_from", "inspect_from"))
    visual = note["visual"]
    # A single sparse edge and the dense three-sided version warrant different calls.
    if family in {"Ferns", "Tufts", "Pine"} and "Edge" in n:
        visual = "Review"
    if family in {"SeaFan", "Pondweed"} and n.endswith("04"):
        visual = "Review"
    if family == "Tufts" and "End" not in n:
        visual = "Review"
    if family in {"Reeds", "Flowers", "DryStone"} and "Edge" in n:
        visual = "Keep"
    if family == "RibbonWeed" and n.endswith("04"):
        visual = "Keep"
    if family == "StackedSlateWall" and "Interior" in n:
        visual = "Keep"
    technical = ("Reduce" if reduce and cost >= reduce else
                 "Inspect" if inspect and cost >= inspect else "Keep")
    return dict(visual=visual, geometry=technical, reason=note["reason"], action=note["action"])


def check_plate_options(data):
    """Call only in-memory generator functions, never the asset exporter."""
    options = []
    original = plates.SEGMENTS
    try:
        for segments in (original, 48, 32, 24):
            plates.SEGMENTS = segments
            for name, parts in [
                ("EndPlate", plates.end_geometry()), ("PulseButton", plates.pulse_button_geometry()),
                ("PressurePlate", plates.pressure_geometry()), ("LeverOff", plates.lever_geometry()),
                *zip(("PulseButtonBase", "PulseButtonCap"), plates.pulse_button_components()),
                *zip(("PressurePlateBase", "PressurePlatePad"), plates.pressure_components()),
                *zip(("LeverBase", "LeverHandle"), plates.lever_components()),
            ]:
                plates.validate_geometry(parts)
                current = int(data[name]["triangles"])
                count = sum(len(p.positions) // 3 for p in parts.values())
                if segments == original:
                    assert count == current, (name, count, current)
                options.append(dict(model=name, radial_segments=segments, triangles=count,
                                    saved_per_copy=current-count,
                                    reduction_pct=round(100*(current-count)/current, 1)))
    finally:
        plates.SEGMENTS = original
    write_rows(DOC / "plate-trials.csv", options)


def aggregates(models):
    sets = defaultdict(list)
    for r in models:
        sets[(r["category"], r["family"])].append(r)
    result = []
    for (category, family), group in sets.items():
        ts = sorted(int(r["triangles"]) for r in group)
        assigned = [x for x in group if x["placements"] != ""]
        def total(k):
            return sum(int(r[k]) for r in assigned) if assigned else ""
        result.append(dict(category=category, family=family, entries=len(ts),
                           simplify=sum(x["visual"] == "Simplify" for x in group),
                           review=sum(x["visual"] == "Review" for x in group),
                           reduce=sum(x["geometry"] == "Reduce" for x in group),
                           inspect=sum(x["geometry"] == "Inspect" for x in group),
                           min_triangles=ts[0], max_triangles=ts[-1], catalog_triangles=sum(ts),
                           placements=total("placements"), weighted_triangles=total("weighted_triangles"),
                           unassigned=len(ts)-len(assigned),
                           largest=max(group, key=lambda r: int(r["triangles"]))["model"]))
    return sorted(result, key=lambda x: (-int(x["weighted_triangles"] or 0), -x["catalog_triangles"]))


def main():
    metrics = lookup(OUT / "metrics.csv")
    usage = lookup(DOC / "usage.csv")
    visuals = lookup(OUT / "visuals/visible.csv")
    library = lookup(DOC / "library.csv", "path")
    rules = lookup(DOC / "family-review.csv", "family")
    scenery = lookup(DOC / "scenery-review.csv")
    surfaces = defaultdict(list)
    for s in rows(DOC / "scenery-surfaces.csv"):
        surfaces[s["model"]].append(s)
    entries = records()
    assert set(metrics) == set(visuals) == {r["model"] for r in entries}
    assert set(usage) == {r["model"] for r in entries if r["kind"] != "attachment"}
    assert set(surfaces) == set(scenery) == {n for n in metrics if n.startswith("Scenery")}
    models = []
    for entry in entries:
        n = entry["model"]
        raw = metrics[n]
        assert all(raw[k] == v for k, v in entry.items())
        cost = int(raw["triangles"])
        img = visuals[n]
        assert (OUT / "visuals" / (n + ".png")).stat().st_size > 0
        assert cost == int(img["triangles"]) == int(library[raw["path"]]["triangles"])
        use = usage.get(n, {})
        if use:
            assert cost == int(use["triangles"])
        method = use.get("method", "attachment")
        category, family = classify(n, method, raw["kind"], rules)
        note = assessment(n, category, family, cost, rules, scenery)
        flags = []
        if int(raw["zero_area"]):
            flags.append("zero area")
        if int(raw["coincident_extra"]):
            flags.append("coincident")
        layers = surfaces.get(n, [])
        if layers:
            assert sum(int(s["triangles"]) for s in layers) == cost
        top = " / ".join(f"{s['surface']} {int(s['triangles']):,}" for s in layers[:3])
        models.append(dict(model=n, category=category, family=family,
                           example=EXAMPLES.index(n)+1 if n in EXAMPLES else "",
                           visual=note["visual"], geometry=note["geometry"], triangles=cost,
                           placements=use.get("placements", ""), weighted_triangles=use.get("weighted_triangles", ""),
                           peak=use.get("peak", ""), peak_board=use.get("peak_board", ""),
                           reason=note["reason"], action=note["action"], main_surfaces=top, flags=", ".join(flags),
                           **{k: v for k, v in raw.items() if k not in ("model", "triangles", "path", "source")},
                           sampled_triangles=img["visible_sampled_triangles"],
                           sampled_tiny=img["visible_under_one_pixel"], method=method,
                           path=raw["path"], source=raw["source"]))
    assert set(rules) <= {r["family"] for r in models}
    check_plate_options(metrics)
    models.sort(key=lambda r: (r["example"] or 5, r["visual"] != "Simplify",
                              r["geometry"] != "Reduce", -r["triangles"], r["model"]))
    write_rows(DOC / "models.csv", models)
    write_rows(DOC / "families.csv", aggregates(models))
    print(Counter((x["visual"], x["geometry"]) for x in models))
    print("Flags", Counter(x["flags"] for x in models))
    write_gallery(models)


def write_gallery(models):
    # Preserve the audit measurements. Only the gallery joins them to completed edits.
    history = DOC / "completed.csv"
    completed = lookup(history) if history.exists() else {}
    for model in models:
        entry = completed.get(model["model"])
        model["completed_triangles"] = ""
        model["comparison"] = ""
        if not entry or entry["path"] != model["path"]:
            continue
        if int(model["triangles"]) not in (int(entry["before"]), int(entry["after"])):
            continue
        model["completed_triangles"] = int(entry["after"])
        for folder in ("mesh-pass-289", "mesh-pass-60", "mesh-pass-49", "mesh-pass-53"):
            comparison = Path("..") / folder / "comparisons" / (model["model"] + ".png")
            if (OUT / comparison).is_file():
                model["comparison"] = comparison.as_posix()
                break
    template = Path(__file__).with_name("index.html")
    payload = json.dumps(models, ensure_ascii=True, separators=(",", ":")).replace("<", "\\u003c")
    html = template.read_text(encoding="utf8").replace("/* DATA */[]", payload)
    (OUT / "index.html").write_text(html, encoding="utf8")


if __name__ == "__main__":
    main()
