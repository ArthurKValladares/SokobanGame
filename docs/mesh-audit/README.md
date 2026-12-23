# Mesh cleanup audit

## Verify a game build

The game loads the `assets` folder beside its executable. After building, pass one or more game folders to the verifier. It checks the paths and triangle counts in [completed.csv](completed.csv), then compares each build’s model registrations and GLB files with the source exports byte for byte.

```powershell
python -B tools/mesh_audit/verify_runtime.py out/dev/Debug out/dev-fast/RelWithDebInfo out/release/Release
```

Rebuild any stale folder with its matching CMake preset. When approving another geometry edit, update the corresponding count in the completion table.

## Cleanup progress

**All 289 optimization-only candidates now use fewer triangles.** Counting each exported model once, the group went from 2,012,659 to 933,514 triangles, down 53.6%. Of these, 270 are below their original family threshold. The other 19 are distant island assemblies where reducing the canopy further made individual clusters look spiky.

[Compare the 289 optimized models](../../out/mesh-pass-289/index.html) · [Per-model counts and thresholds](../../out/mesh-pass-289/counts.csv) · [Verified counts for all 406 edits](completed.csv)

| Category | Models | Before | After | Reduction |
| --- | ---: | ---: | ---: | ---: |
| Walls | 91 | 436,156 | 168,756 | 61.3% |
| Background | 82 | 804,145 | 415,905 | 48.3% |
| Tile details | 58 | 338,280 | 136,798 | 59.6% |
| Underwater | 26 | 164,356 | 80,316 | 51.1% |
| Scenery | 21 | 214,446 | 107,903 | 49.7% |
| Fences | 6 | 30,298 | 13,582 | 55.2% |
| Gameplay | 5 | 24,978 | 10,254 | 58.9% |

The comparisons use matched Blender views of the exported game assets. The end plate uses the game's height scaling. Its lens and the pulse button use a blue preview tint. The geometry pass keeps the original textures, including normal and ORM maps. The wall checks covered 6,216 joined edge segments across the adobe, sandstone, hedge and palisade kits. The rock checks covered the original extents, resting footprints and closed surfaces. The background export step keeps the editable source at full resolution.

**All 49 models flagged for both simpler shapes and fewer triangles have been updated.** Four were the reference models and 45 were part of the 53-model follow-up. Together they went from 485,724 to 137,765 triangles, a 71.6% reduction. All 49 are below their family’s reduction threshold. The eight other shape candidates also received the art pass.

**The 60 models flagged for visual review and triangle reduction are also complete.** We simplified 43 crowded silhouettes and optimized 17 models while retaining their main shapes. The group went from 424,857 to 158,425 triangles, down 62.7%. Each model is below its family’s reduction threshold.

[Compare the 60 reviewed models](../../out/mesh-pass-60/index.html) · [Compare the 49 flagged for both changes](../../out/mesh-pass-49/index.html)

All 398 original reduction candidates have received a pass. Including the eight other shape edits, the 406 models went from 2,960,772 to 1,240,268 triangles, down 58.1%. The gallery retains the original recommendations for reference. The completion table records the new counts and assessments.

[Open the local gallery](../../out/mesh-audit/index.html) · [All models](models.csv) · [Family totals](families.csv) · [Campaign findings](usage.md) · [GLB and glTF inventory](library.csv)

![Twelve isolated mesh previews grouped by art direction and triangle cost](shortlist.png)

## Original findings at `ff2a6c60`

The scan covers **1,370 registered model IDs and one axe attachment**. The tables, recommendations and isolated previews below describe the original assets. The completion table above records the later edits separately.

| Visual recommendation | Reduce triangles | Inspect geometry | Keep geometry | Total |
| --- | ---: | ---: | ---: | ---: |
| Simplify | **49** | 4 | 4 | **57** |
| Review in context | 60 | 51 | 13 | 124 |
| Keep the look | 289 | 172 | 729 | 1,190 |
| **Total** | **398** | **227** | **746** | **1,371** |

**Shape** asks whether the main forms, spaces between them and important landmarks read clearly. **Geometry** asks whether the same result could use less work. The 398 reduction candidates include 150 IDs with attributed campaign placements. Those 150 account for 3,728,854 of the campaign’s 6,683,359 placement-weighted source triangles. This measures where a change would reach players. Actual savings depend on the cut, visibility, animation and rendering passes.

The differences matter. A barrel cactus has only 2,564 triangles, yet its many pale spines obscure its outline. The step pyramid is the largest model at 31,456 triangles, with a very clear outline. Keep the pyramid’s stepped silhouette and simplify the masonry under it.

## The four references

The [scenery surface table](scenery-surfaces.csv) attributes every triangle to the texture or atlas swatch sampled by its corners. A swatch can span several parts. The following counts combine those measurements with the original generation recipes.

| Model | Triangles | Where the detail goes | First edit to try |
| --- | ---: | --- | --- |
| [Highland heather](../../tools/scenery/highland.py#L76) | 10,935 | 8,288 on the purple heather swatch. The four underlying mounds are almost lost. | Model a violet cap over each mound and a few tufted tips. Keep green below the flowers, the mossy rock and the sway. |
| [Highland bothy](../../tools/scenery/highland.py#L94) | 20,259 | Grass uses 6,824 triangles. Four stone swatches use another 10,656. | Let the turf skin carry the roof with sparse tufts along the eaves. Expose the three ropes. Keep the chimney and lit window. Reduce concealed masonry separately. |
| [Bog weeping willow](../../tools/scenery/bog.py#L11) | 22,764 | 16,916 leaf and 4,440 vine triangles. The recipe adds 185 dangling strands to a 900-leaf crown. | Build a solid crown and six to nine tapered hanging groups with uneven lengths and open views of the trunk. Keep pendulous motion. |
| [Jungle bamboo clump](../../tools/scenery/jungle.py#L287) | 17,692 | The bamboo surface alone uses 12,306 triangles. The recipe builds 16 canes and five shoots. | Try six to eight staggered canes with simplified joints and a few wide leaf fans. Keep visible gaps at the base and in the crown. |

These four total **71,650 triangles** once each. None of the 168 scenery models has an explicit placement in the scanned campaign files. They remain important to the editor and future levels.

### Other models with the same visual problem

[First 36 candidates](../../out/mesh-audit/visuals/sheets/simplify1.png) · [Remaining 21](../../out/mesh-audit/visuals/sheets/simplify2.png) · [All scenery notes](scenery-review.csv)

- **23 scenery models.** Next try Meadow Cottage (20,460) with broad thatch courses and uneven eaves, Snow Young Firs (20,088) with separated snow tiers, and Jungle Strangler Fig (16,060) with grouped roots. Use the Autumn Leaf Pile (2,800) as a low-cost test of grouping colors into a few broad patches.
- **28 land decorations.** Twelve fern variants, twelve pine-litter variants and four tuft ends. Keep a few notches on broad fern blades, group grasses into fans, and put most fallen needles on the ground band. Leave mushrooms, cones and projecting tips as accents.
- **Six underwater models.** Pondweed 01–03 and Sea Fan 01–03. Open the space between clusters and simplify small repeated branch tips. These six alone contribute 267,428 source triangles across 36 placements. Check both water distortion and wind.

For a quick review, select **Both** in the gallery and enable **Placed only**. The 12 resulting entries cover the underwater group, two tuft ends and four fern variants. The gallery begins with the four user references and sorts the remaining candidates by recommendation and source cost. Selecting a card shows its proposed edit, sources and measurements.

## Geometry priorities

[Highest weighted reduction candidates](../../out/mesh-audit/visuals/sheets/placed-cost1.png) · [Board counts by model](usage.csv) · [Plate generator trials](plate-trials.csv)

| First test | Evidence | Trial and acceptance check |
| --- | --- | --- |
| [Wattle sections](../../tools/make_ground_fences.py#L472) on puzzle30 | 72 copies over four boards, 437,778 weighted triangles. 24 on this board. | Keep the weave and try four steps per gap with six sides instead of seven steps and eight sides. For an intact 11-row section, the tube formula predicts 6,348 → 2,828 including the unchanged stakes. Check alternation, broken ends and post contacts. |
| [Ribbon weed](../../tools/make_underwater_decorations.py#L384) on puzzle60 | 93 copies, 360,256 weighted triangles. 38 on this board. | The closed four-sided blade uses 52 triangles at six rows. Three rows predict 28, or 166,272 fewer across those files at identical blade counts. Check curvature, tip sway and the waterline. |
| [End plate](../../tools/make_energy_plate_models.py#L211) on puzzle28 | 45 across all 30 puzzles. Four on this board. | **Tested in memory.** Changing the shared radial sampling from 96 to 32 reduced 6,976 → 3,904 per plate (44%). That gives 12,288 fewer source triangles on this board. Check the lens, lit arcs, UV animation and outline in game. |
| [Adobe](../../tools/make_adobe_walls.py#L43) on puzzle8 and [sandstone](../../tools/make_sandstone_walls.py#L49) on puzzle4 | 47 adobe pieces on puzzle8. Sandstone uses a 22 × 44 grid on each exposed side. | Coarsen flat regions while pinning shared edge vertices and UV phase. Check all neighbor masks, rotations, corners, wall caps, material transitions and shadow joins. |
| [Stone](../../tools/make_chunky_boulder.py#L162) on puzzle8 | 38 copies. Even at a 192-pixel fit, 85.1% of triangles project below one square pixel in all four test views. | Try a single bevel segment on small cuts. Keep the crown scar, painted planes, push footprint and outline shading. |

The first two rows are estimates from the source recipes. Only the plate and control trial counts were generated and validated in memory. All sampled variants passed the generator’s winding, normal, bounds and degeneracy checks. Tests at 48, 32 and 24 segments also cover complete previews and their moving parts. For instance, the 32-segment pulse button base and cap total 4,036 versus 6,212 originally. Evaluate the separate parts in gameplay and the complete button in the editor. No trial has been visually approved in game or timed on the GPU.

### Large assets and systems

- [Jungle Step Pyramid](../../tools/scenery/jungle.py#L144) spends 29,224 triangles on its two ruin stone swatches. Merge flush and buried terrace surfaces, coarsen interior cuts and protect the steps, rim and shrine. Marble Topiary Set has 19,414 triangles and 3,928 tiny disconnected parts. Keep the pot shapes and try continuous topiary volumes before deciding on a full redesign.
- **Snow caps** cost 8,096 triangles in every one of the 16 variants. They have no attributed placements here. Try a coarser mound with detail at the crests and shared boundary samples.
- **Islands** include a 20,804-triangle Jungle body and a 16,909-triangle distant default assembly. Compare the distant assembly to the complete near island including its trees and debris. Preserve vertex paint, sockets, ground debris attributes, skyline and transition stability.
- **Ground and cliffs** have clear primary forms. Leave the 240 classic ground pieces and 12 classic cliff pieces visually intact. Earth, Boulders, Crags and Ledges can also use [generated surfaces](usage.md#terrain-generated-at-draw-time). At 1,152 triangles per displaced grid, puzzle21 can request 853,632 grid triangles before visibility filtering. Profile this separately from the GLBs. Test seams, tint boundaries, undersides and silhouettes before lowering grid resolution.
- **Characters and references** deserve separate handling. Lorekeeper (10,738) and Robot (9,354) warrant inspection. Keep joints, hands, face detail and moving treads until animation testing shows where a reduction is safe. The three registered rig previews are low priority.

### Topology findings

Seven tree meshes contain **96 exact zero-area triangles**. Check `BackgroundTree04`, Meadow and Autumn `BackgroundTree03` and `04`, and Jungle and Bog `BackgroundTree04`. Correct the common generator where possible and verify silhouette, foliage and shadows.

There are **236 extra coincident faces across 27 entries** including 80 on EdgeFence. All have opposite winding. They may deliberately allow both sides to render. Preserve them until material culling and back-face appearance have been checked. Six models have both flags, giving 28 distinct entries to inspect.

## How to interpret and reproduce this audit

The [model table](models.csv) joins the manifest, [authoring sources](../../tools/pbr_art_pass.json), decoded primitive data, isolated renders and source placements. Each ID counts once. The catalog totals 4,494,402 triangles, or 4,493,670 by distinct file because CrumblingFloor and CrumblingFloorShards share a 732-triangle GLB. The median entry has 1,956 triangles. The 71 entries at or above 10,000 account for 994,877 triangles. Alternate states, attachments and variants do not all draw together.

- **Scope.** The [container inventory](library.csv) also checks all 2,177 GLBs and 2,577 glTF files under `assets`. It distinguishes 1,369 registered files, one attachment, 662 additional authoring sources, three animation inputs, 22 other custom files and 2,697 other pack files. Visual ratings apply to the game inventory. Separate FBX, OBJ and Blender working files are excluded from the drawable totals.
- **Art calls.** Scenery is reviewed individually. Repeated kits use representative renders per shape, family judgments and variant exceptions for density. There is a generated preview for every ID. See the [renderer limits](../../tools/mesh_audit/RENDERING.md). These are isolated references with fixed lighting and authored poses. They omit game-only effects and do not establish how a model looks from every camera.
- **Cost calls.** [Family thresholds](family-review.csv) are suggested triage levels for this pass, with empty fields disabling that tier. Scenery uses 8,000 for Reduce and 5,000 for Inspect. A smaller repeated fence can merit work earlier than a hero. Keep means low priority. Review and Inspect indicate a decision needs more context. No threshold is an engine limit or a required final budget.
- **Measurements.** Triangles are indexed triangle-list counts. Vertices include attribute splits. Connected parts share exact positions after accounting for rigid node translations. A tiny part spans at most 1/24 of the longest model extent. Subpixel shares measure faces under one square pixel in every orthographic fit at 45° elevation and four azimuths 90° apart, starting at 22.5°. They ignore occlusion. Sampled triangle counts come from a separate 256-pixel preview with four samples per pixel. Neither measure establishes which faces can be removed.
- **Campaign estimates.** [Usage methodology](usage.md) separates positive placements, zero matches and unassigned runtime choices. The attachment has no independent count. The render pipeline already supports [vertex reuse and cache reordering](../../src/engine/render/IndexedMeshOptimization.cpp). The recommendations target geometry and visual density.

Run from the repository root with Python 3.10+, NumPy, Pillow and a C++17 compiler. The final two optional commands create Windows contact sheets. The Markdown findings and art judgments are a snapshot. Revisit them when model generators change.

```powershell
python tools/audit_mesh_geometry.py
python tools/audit_mesh_usage.py
python tools/mesh_audit/scenery_cost.py
python tools/mesh_audit/render.py
python tools/mesh_audit/report.py
.\tools\mesh_audit\sheets.ps1
.\tools\mesh_audit\shortlist.ps1
```

The local gallery and previews are generated under `out/mesh-audit`. Keep the HTML file beside its `visuals` directory. The CSV files and overview image can be read independently.
