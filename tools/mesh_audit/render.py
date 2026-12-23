"""Render isolated geometry previews from the same inventory as audit_mesh_geometry."""

import argparse
import csv
import ctypes as ct
from functools import lru_cache
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
from urllib.parse import unquote

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from audit_mesh_geometry import OUT, records, mesh_offsets
from pbr_gltf import ASSETS, Document

SOURCE = Path(__file__).resolve().parent
OUTPUT = OUT / "visuals"


def build_rasterizer():
    """Compile the tiny depth buffer locally, independent of the game build."""
    build = OUT / "renderer"
    build.mkdir(parents=True, exist_ok=True)
    cpp = SOURCE / "zbuffer.cpp"
    if os.name == "nt":
        target = build / "zbuffer.dll"
        command = ["cl.exe", "/nologo", "/O2", "/EHsc", "/LD", "/std:c++17", str(cpp)]
        if not shutil.which("cl.exe"):
            # A regular PowerShell session may not have Developer Prompt variables.
            finder = (
                Path(os.environ["ProgramFiles(x86)"])
                / "Microsoft Visual Studio/Installer/vswhere.exe"
            )
            if not finder.exists():
                raise RuntimeError(
                    "Run in an x64 Developer Command Prompt with MSVC installed."
                )
            installation = subprocess.check_output(
                [
                    str(finder),
                    "-latest",
                    "-products",
                    "*",
                    "-requires",
                    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                    "-property",
                    "installationPath",
                    "-utf8",
                ],
                encoding="utf-8",
            ).strip()
            if not installation:
                raise RuntimeError("Install the MSVC x64 build tools.")
            vcvars = Path(installation) / "VC/Auxiliary/Build/vcvars64.bat"
            command = ["cmd.exe", "/d", "/c", "call", str(vcvars), "&&", *command]
    else:
        target = build / "zbuffer.so"
        command = [
            os.getenv("CXX", "c++"),
            "-O2",
            "-std=c++17",
            "-fPIC",
            "-shared",
            "-o",
            str(target),
            str(cpp),
        ]
    subprocess.run(command, cwd=build, check=True)
    raster = ct.CDLL(str(target))
    raster.reset.argtypes = []
    raster.draw.argtypes = [
        ct.c_void_p,
        ct.c_int,
        ct.c_void_p,
        ct.c_void_p,
        ct.c_int,
        ct.c_int,
        ct.c_int,
    ]
    raster.finish.argtypes = [ct.c_void_p, ct.c_void_p]
    for f in (raster.reset, raster.draw, raster.finish):
        f.restype = None
    return raster


def unit(v):
    return v / np.maximum(1e-8, np.linalg.norm(v, axis=-1, keepdims=True))


@lru_cache(12)
def bitmap(path):
    with Image.open(path) as im:
        return np.ascontiguousarray(im.convert("RGB"))


def albedo(doc, p):
    m = doc.data["materials"][p["material"]]
    pbr = m.get("pbrMetallicRoughness", {})
    color = np.array(pbr.get("baseColorFactor", [1.0, 1.0, 1.0, 1.0])[:3]) ** (1 / 2.2)
    if "baseColorTexture" in pbr:
        ix = pbr["baseColorTexture"]["index"]
        entry = doc.data["textures"][ix]
        img = doc.data["images"][entry["source"]]
        samp = (
            doc.data.get("samplers", [{}])[entry["sampler"]]
            if "sampler" in entry
            else {}
        )
        clamp = int(samp.get("wrapS", 10497) == 33071)
        if img.get("uri") and not img["uri"].startswith("data:"):
            return color, bitmap(doc.path.parent / unquote(img["uri"])), clamp
        return color, np.ascontiguousarray(doc.image(ix)), clamp
    return color, None, 0


def render(item, raster):
    doc = Document(ASSETS / item["path"])
    name = item["model"]
    pitch = np.deg2rad(21 if "skins" in doc.data or name.startswith("Scenery") else 29)
    yaw = np.deg2rad(17 if name.startswith("Scenery") else 24)
    z = np.array(
        [np.sin(yaw) * np.cos(pitch), np.sin(pitch), np.cos(yaw) * np.cos(pitch)]
    )
    x = unit(np.cross([0, 1, 0], z))
    down = np.cross(x, z)
    proj = np.stack([x, down, z], axis=1)
    chunks = []
    light = unit(np.array([-0.38, 0.84, 0.56]))
    tris = 0
    nodes = doc.data["nodes"]
    translations = mesh_offsets(doc)
    for node in nodes:
        if "mesh" not in node:
            continue
        offset = translations[node["mesh"]]
        for p in doc.data["meshes"][node["mesh"]]["primitives"]:
            if p.get("mode", 4) != 4:
                raise ValueError("Only triangle primitives are supported")
            a = p["attributes"]
            pos = doc.accessor(a["POSITION"]) + offset
            assert np.isfinite(pos).all()
            xyz = pos @ proj
            normal = unit(doc.accessor(a["NORMAL"]))
            if name.startswith("Scenery"):
                xyz = (pos * [-1, 1, -1]) @ proj
                normal = normal * [-1, 1, -1]
            uv = doc.accessor(a["TEXCOORD_0"])
            indices = np.ascontiguousarray(
                doc.accessor(p["indices"]), dtype=np.int32
            ).ravel()
            if len(indices) % 3 or indices.min() < 0 or indices.max() >= len(xyz):
                raise ValueError("Invalid mesh indices")
            tris += len(indices) // 3
            base, tex, clamp = albedo(doc, p)
            if tex is not None and (
                tex.dtype != np.uint8 or tex.ndim != 3 or tex.shape[-1] != 3
            ):
                raise ValueError("Expected RGB texture")
            if "background_islands" in item["path"]:
                rgb = np.column_stack((uv, doc.accessor(a["TEXCOORD_1"])[:, 0])) ** (
                    1 / 2.2
                )
            else:
                rgb = np.broadcast_to(base, pos.shape)
            illumination = (
                0.64
                + 0.44 * np.clip(normal @ light, 0, 1)
                + 0.08 * normal[:, 1]
                + 0.07 * np.maximum(0, normal @ z)
            )
            verts = np.ascontiguousarray(
                np.column_stack((xyz, rgb, uv, illumination)), dtype=np.float32
            )
            if verts.shape != (len(pos), 9):
                raise ValueError("Invalid vertex layout")
            chunks.append((verts, indices, tex, clamp))
    coords = np.vstack([v[:, :3] for v, _, _, _ in chunks])
    low, high = coords.min(0), coords.max(0)
    # Fit to 89% of the frame, reserving a margin for the occlusion samples.
    scale = 458 / max((high - low)[:2])
    center = (low + high) / 2
    raster.reset()
    for v, i, tex, clamp in chunks:
        v[:, :3] = (v[:, :3] - center) * scale + [256, 256, 0]
        assert np.isfinite(v).all() and v[:, :2].min() > 12 and v[:, :2].max() < 500
        w, h = (tex.shape[1], tex.shape[0]) if tex is not None else (0, 0)
        raster.draw(
            v.ctypes.data,
            len(i) // 3,
            i.ctypes.data,
            tex.ctypes.data if tex is not None else None,
            w,
            h,
            clamp,
        )
    pixels = np.zeros((256, 256, 4), dtype=np.uint8)
    counts = np.zeros(tris, dtype=np.int32)
    raster.finish(pixels.ctypes.data, counts.ctypes.data)
    if not counts.any():
        raise ValueError("No visible surface samples")
    Image.fromarray(pixels).save(OUTPUT / f"{name}.png", compress_level=2)
    return dict(
        model=name,
        triangles=tris,
        visible_sampled_triangles=np.count_nonzero(counts),
        visible_under_one_pixel=np.count_nonzero((counts > 0) & (counts < 4)),
        silhouette_pixels=counts.sum() / 4,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "models",
        nargs="*",
        help="Optional model IDs. A partial run leaves visible.csv unchanged.",
    )
    args = parser.parse_args()
    entries = records()
    selected = set(args.models)
    unknown = selected - {entry["model"] for entry in entries}
    if unknown:
        parser.error("Unknown model IDs: " + ", ".join(sorted(unknown)))
    OUTPUT.mkdir(parents=True, exist_ok=True)
    start = time.perf_counter()
    raster = build_rasterizer()
    rows = []
    for entry in entries:
        if selected and entry["model"] not in selected:
            continue
        try:
            rows.append(render(entry, raster))
        except Exception as e:
            raise RuntimeError(
                f"Failed to render {entry['model']} ({entry['path']})"
            ) from e
        if len(rows) % 100 == 0:
            print(f"Rendered {len(rows)}...", flush=True)
    if not selected:
        with (OUTPUT / "visible.csv").open("w", newline="", encoding="utf-8") as f:
            out = csv.DictWriter(f, fieldnames=rows[0])
            out.writeheader()
            out.writerows(rows)
    print(
        f"Rendered {len(rows)} previews in {time.perf_counter() - start:.1f}s to {OUTPUT}"
    )


if __name__ == "__main__":
    main()
