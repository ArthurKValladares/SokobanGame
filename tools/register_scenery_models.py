#!/usr/bin/env python3
"""Lists the scenery models for the game and for the art checks.

Every GLB that make_scenery_models.py has written gets an entry in
assets/manifest.json (its name in the Maker's Browse Meshes list, such as
SceneryMeadowOak) and in tools/pbr_art_pass.json. Entries of models that are
gone are dropped. Both files keep their hand-made layout.

  python tools/register_scenery_models.py [--check]
"""

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MODELS = ROOT / "assets/custom/models/scenery"
MANIFEST = ROOT / "assets/manifest.json"
ART_PASS = ROOT / "tools/pbr_art_pass.json"
SKIP = "own painted albedo, normal, and ORM atlas (tools/make_scenery_models.py)"


def model_name(stem):
    return "Scenery" + "".join(part.capitalize() for part in stem.split("_"))


def dump(entry, indent):
    lines = json.dumps(entry, indent=2).split("\n")
    return "\n".join(indent + line for line in lines)


def rewrite(text, entries, after):
    """Replaces every Scenery entry of a list of flat objects with `entries`,
    placed behind the last entry whose name starts with `after`."""
    text = re.sub(r'\n( *)\{\n *"name": "Scenery[^{}]*\},?', "", text)
    last = None
    for last in re.finditer(r'\n( *)\{\n *"name": "' + after + r'[^{}]*\}(,?)', text):
        pass
    if not last:
        raise SystemExit(f"No {after} entry to follow")
    block = ",\n".join(dump(entry, last[1]) for entry in entries)
    if last[2]:
        return text[: last.end()] + "\n" + block + "," + text[last.end():]
    return text[: last.end()] + ",\n" + block + text[last.end():]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="only say whether the lists are up to date")
    args = parser.parse_args()
    paths = [f"custom/models/scenery/{glb.name}" for glb in sorted(MODELS.glob("*.glb"))]
    names = {path: model_name(Path(path).stem) for path in paths}
    wanted = {
        MANIFEST: [{"name": names[p], "path": p, "preserveSourceScale": True} for p in paths],
        ART_PASS: [{"name": names[p], "ownership": "retained", "source": p, "skip": SKIP} for p in paths],
    }
    stale = False
    for file, entries in wanted.items():
        old = file.read_bytes().decode("utf-8")
        new = rewrite(old.replace("\r\n", "\n"), entries, "TileDecoration")
        json.loads(new)
        new = new.replace("\n", "\r\n") if "\r\n" in old else new
        if new == old:
            continue
        stale = True
        if not args.check:
            file.write_bytes(new.encode("utf-8"))
        print(("out of date: " if args.check else "wrote ") + str(file.relative_to(ROOT)))
    print(f"{len(paths)} scenery models")
    return int(stale and args.check)


if __name__ == "__main__":
    sys.exit(main())
