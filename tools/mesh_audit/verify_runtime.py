"""Check built game folders against the current mesh catalog and completed art pass."""
import argparse
import csv
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from pbr_gltf import ASSETS, ROOT, Document


def catalog(assets):
    manifest = assets / "manifest.json"
    entries = json.loads(manifest.read_bytes())["models"]
    models = {entry["name"]: entry for entry in entries}
    if len(models) != len(entries):
        raise ValueError(f"Duplicate model ID in {manifest}")
    return models


def check_edits(models):
    with (ROOT / "docs/mesh-audit/completed.csv").open(encoding="utf-8-sig", newline="") as f:
        edits = list(csv.DictReader(f))
    if not edits or len({row["model"] for row in edits}) != len(edits):
        raise ValueError("Empty or duplicate entries in completed.csv")
    for row in edits:
        name = row["model"]
        if models.get(name, {}).get("path") != row["path"]:
            raise ValueError(f"{name} should resolve to {row['path']}")
        data = Document(ASSETS / row["path"]).data
        triangles = 0
        for mesh in data["meshes"]:
            for prim in mesh["primitives"]:
                if prim.get("mode", 4) != 4 or "indices" not in prim:
                    raise ValueError(f"{name} should use indexed triangles")
                count = data["accessors"][prim["indices"]]["count"]
                if count % 3:
                    raise ValueError(f"Incomplete triangle in {name}")
                triangles += count // 3
        if triangles != int(row["after"]):
            raise ValueError(f"{name} has {triangles} triangles, expected {row['after']}")
    print(f"Verified {len(edits)} edited model paths and triangle counts.")


def check_game(folder, models):
    assets = folder / "assets"
    staged = catalog(assets)
    if staged != models:
        changed = sorted(k for k in models.keys() | staged.keys() if models.get(k) != staged.get(k))
        raise ValueError(f"{len(changed)} model registrations differ, starting with {changed[0]}")
    for name, model in models.items():
        path = model["path"]
        if (assets / path).read_bytes() != (ASSETS / path).read_bytes():
            raise ValueError(f"{name} differs from the source export at {path}")
    print(f"{folder} matches all {len(models)} registered models.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", type=Path, nargs="+", help="Folders containing the game executable")
    args = parser.parse_args()
    try:
        models = catalog(ASSETS)
        check_edits(models)
    except (OSError, ValueError, KeyError) as error:
        parser.error(f"Source asset verification failed. {error}")
    failures = 0
    for folder in args.folders:
        try:
            check_game(folder, models)
        except (OSError, ValueError, KeyError) as error:
            print(f"{folder} failed verification. {error}", file=sys.stderr)
            failures += 1
    return int(failures != 0)


if __name__ == "__main__":
    sys.exit(main())
