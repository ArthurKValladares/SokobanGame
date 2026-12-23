# Mesh audit previews

Run these commands from the repository root. The renderer uses Python 3.10+, NumPy, Pillow and a C++17 compiler. On Windows, use a 64-bit Python and Visual Studio's C++ x64 tools. A normal PowerShell session works when the Visual Studio installer provides `vswhere.exe`. An x64 Developer Command Prompt also works. On Unix, set `CXX` to a compiler executable or use the default `c++`.

```powershell
python -m pip install -r tools/requirements-python-tests.txt
python tools/mesh_audit/render.py
```

The script compiles `zbuffer.cpp` in `out/mesh-audit/renderer/` and renders the model and attachment inventory from `tools/audit_mesh_geometry.py`. A full run writes transparent **256 × 256** images to `out/mesh-audit/visuals/<model>.png` and refreshes `visible.csv` there. It reads the game's GLBs without modifying them.

To check a few IDs, pass their exact names. Partial runs leave the CSV untouched.

```powershell
python tools/mesh_audit/render.py SceneryHighlandBothy SceneryJungleBambooClump
```

After a full run and the [report build](../../docs/mesh-audit/README.md), optionally create review sheets on Windows.

```powershell
.\tools\mesh_audit\sheets.ps1
.\tools\mesh_audit\shortlist.ps1
```

The sheets live under `out/mesh-audit/visuals/sheets/`. They include every scenery and miscellaneous model. Other groups show the highest-triangle variant per named shape. Family sheets combine shape suffixes for a shorter overview. Labels omit `Scenery` and `TileDecoration`. The adjacent `visuals/sheets.json` index lists full IDs in display order. With a model table, the sheets also show the visual simplification list and the 36 highest placement-weighted reduction candidates. The shortlist script writes the 12-model overview to `docs/mesh-audit/shortlist.png`.

## Reading the images and CSV

Each isolated model fills the same fraction of an orthographic frame. The view uses authored normals, base colors, GLB textures and background island vertex paint, with simple directional lighting and screen-space occlusion. Characters use bind poses. All triangles render as opaque and two-sided. Live tints, procedural caps, material effects, wind and particles are absent. The renderer assumes the current asset conventions for indexed triangles, UVs and translation-only rigid node transforms.

The depth buffer samples four positions per output pixel. An occupied sample belongs to the closest triangle at that position.

| Column | Meaning |
| --- | --- |
| `model` | Manifest or attachment ID |
| `triangles` | Submitted triangles across mesh nodes |
| `visible_sampled_triangles` | Triangles that won one or more samples |
| `visible_under_one_pixel` | Triangles that won one to three samples in total |
| `silhouette_pixels` | Occupied sample count divided by four |

These counts describe one automatically framed view. Tiny sample counts can come from partially occluded surfaces or a grazing angle. They cannot establish which faces are safe to delete or how much GPU time a change would save.
