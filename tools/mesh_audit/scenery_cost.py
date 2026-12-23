"""Count triangles by surface for each Scenery model in the asset manifest.

Run python tools/mesh_audit/scenery_cost.py from the project root with NumPy.
Each row names a UV swatch or a directly mapped texture relative to custom/pbr.
Shared swatches can cover several parts of a model.
"""
import csv
import json
from collections import Counter
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from paint_scenery_atlas import COLUMNS, ROWS, SWATCHES
from pbr_gltf import ASSETS, ROOT, Document


def surfaces(doc):
    counts = Counter()
    names = tuple(SWATCHES)
    for mesh in doc.data["meshes"]:
        for prim in mesh["primitives"]:
            if prim.get("mode", 4) != 4:
                raise ValueError(f"Expected triangle list in {doc.path}")
            mat = doc.data["materials"][prim["material"]]
            binding = mat["pbrMetallicRoughness"]["baseColorTexture"]
            texture = doc.data["textures"][binding["index"]]
            uri = doc.data["images"][texture["source"]]["uri"]
            path = (doc.path.parent / uri).resolve().relative_to(ASSETS / "custom/pbr")
            attrs = prim["attributes"]
            uv = doc.accessor(attrs[f"TEXCOORD_{binding.get('texCoord', 0)}"])
            indices = doc.accessor(prim["indices"]) if "indices" in prim else np.arange(len(uv))
            triangles = indices.reshape(-1, 3)
            # The hoodoo and basalt steps use their wall textures directly.
            if path.as_posix() != "scenery/albedo.png":
                counts[path.as_posix()] += len(triangles)
                continue

            cells = np.floor(uv[triangles] * [COLUMNS, ROWS]).astype(int)
            if np.any(cells < 0) or np.any(cells >= [COLUMNS, ROWS]):
                raise ValueError(f"UV outside scenery atlas in {doc.path}")
            if np.any(cells != cells[:, :1]):
                raise ValueError(f"Triangle spans multiple swatches in {doc.path}")
            ids = cells[:, 0, 0] + COLUMNS * cells[:, 0, 1]
            for index, count in enumerate(np.bincount(ids)):
                if count:
                    if index >= len(names):
                        raise ValueError(f"Unassigned swatch {index} in {doc.path}")
                    counts[names[index]] += int(count)
    return counts


def main():
    models = json.loads((ASSETS / "manifest.json").read_text(encoding="utf-8"))["models"]
    rows = []
    for model in sorted(models, key=lambda m: m["name"]):
        if model["name"].startswith("Scenery"):
            counts = surfaces(Document(ASSETS / model["path"]))
            total = sum(counts.values())
            for surface, n in counts.most_common():
                rows.append((model["name"], surface, n, total, f"{100*n/total:.2f}"))

    output = ROOT / "docs/mesh-audit/scenery-surfaces.csv"
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("model", "surface", "triangles", "model_triangles", "percent"))
        writer.writerows(rows)
    print(f"Wrote {len(rows)} surfaces for {len(set(r[0] for r in rows))} models to {output}")


if __name__ == "__main__":
    main()
