# Where geometry repeats in the campaign

**Start with wattle sections on puzzle30, ribbon weed on puzzle60 and the end plate on puzzle28.** These test three different problems. Wattle repeats a dense weave in a small area. Underwater foliage repeats thin silhouettes that can become noisy together. The end plate has a modest peak of four copies but appears in every puzzle.

The [model table](usage.csv) covers the 1,370 IDs in the [asset manifest](../../assets/manifest.json). All 30 puzzle files are targeted by the 30 selectors on the nine [overworld screens](../../campaign/overworld/layout.json). Each file contributes once. **Weighted triangles** multiply an ID's source triangle count by its placements across these files. This estimates how often a geometry change would matter. A frame can show only a subset, submit additional passes, and use different geometry for moving, animated, streamed or procedural objects. No frame timing is inferred.

## Families to measure first

The test column gives the board with the highest weighted count for that family, including the number of copies there. A tie lists one example. The decoration names omit the common `TileDecoration` prefix and combine numbered variants. Walls combine joined shapes and variants. Wattle sections exclude the separate posts.

| Family | Copies | Files | Weighted triangles | Test | Triangles there |
| --- | ---: | ---: | ---: | --- | ---: |
| WattleSection | 72 | 4 | 437,778 | 24 on [puzzle30](../../campaign/puzzles/puzzle30.scr) | 144,414 |
| RibbonWeed | 93 | 7 | 360,256 | 38 on [puzzle60](../../campaign/puzzles/puzzle60.scr) | 147,888 |
| EndPlate | 45 | 30 | 313,920 | 4 on [puzzle28](../../campaign/puzzles/puzzle28.scr) | 27,904 |
| AdobeWall | 58 | 2 | 264,738 | 47 on [puzzle8](../../campaign/puzzles/puzzle8.scr) | 208,338 |
| MossyBoulders | 54 | 7 | 200,954 | 18 on puzzle60 | 70,786 |
| Pondweed | 25 | 3 | 165,260 | 12 on [puzzle11](../../campaign/puzzles/puzzle11.scr) | 81,800 |
| LogPalisadeWall | 31 | 2 | 162,895 | 22 on [puzzle6](../../campaign/puzzles/puzzle6.scr) | 112,630 |
| Paladin | 30 | 26 | 154,560 | 2 starts on puzzle28 | 10,304 |
| FallenColumn | 42 | 2 | 148,142 | 41 on [puzzle17](../../campaign/puzzles/puzzle17.scr) | 144,706 |
| Stone | 38 | 19 | 144,324 | 6 on puzzle8 | 22,788 |
| SandstoneWall | 23 | 2 | 138,424 | 12 on [puzzle4](../../campaign/puzzles/puzzle4.scr) | 81,312 |
| TuftsEdge | 55 | 7 | 137,370 | 17 on puzzle60 | 41,826 |
| FernsEdge | 41 | 6 | 131,650 | 10 on [puzzle16](../../campaign/puzzles/puzzle16.scr) | 34,064 |
| ShoreEdge | 41 | 2 | 120,666 | 28 on [puzzle21](../../campaign/puzzles/puzzle21.scr) | 82,890 |

For a combined stress test, puzzle21 has the largest estimated mesh total at **494,562 triangles**, including 352,452 underwater. Underwater assets account for 20.4% of the 2,027 tile-decoration placements but 43.5% of their weighted triangles. Compare these at the normal camera distance with water and wind enabled. For walls, compare adjoining modules as well as isolated pieces. Keep the boundary vertices, shading and UVs aligned as segments change.

## Coverage

| Counted source | IDs with placements | Placements | Weighted triangles |
| --- | ---: | ---: | ---: |
| Underwater decorations | 63 | 414 | 1,665,698 |
| Land decorations | 95 | 652 | 1,271,146 |
| Fence sections and posts | 46 | 961 | 889,929 |
| Gameplay pieces and starts | 35 | 274 | 872,273 |
| Joined biome walls | 92 | 219 | 856,485 |
| Classic ground | 96 | 1,092 | 511,655 |
| Baked distant islands | 16 | 23 | 285,805 |
| Baked near island bodies and rocks | 36 | 56 | 211,800 |
| Classic cliffs | 9 | 42 | 113,140 |
| Stone walls | 1 | 3 | 4,812 |
| Other placed props | 1 | 1 | 616 |
| Scenery | 0 | 0 | 0 |
| **Total** | **490** | **3,737** | **6,683,359** |

The CSV has **745 zeroes** where the method found no matching placement, including all 168 scenery models. Those assets still matter in the editor and future levels. **135 blanks** leave 91 runtime island tree or pond choices and 44 other gameplay or state-dependent IDs unassigned. A zero or blank is insufficient evidence for deleting an asset.

## Terrain generated at draw time

Twenty-five puzzle files select nonclassic bodies. These replace the classic rock mesh in the [frame builder](../../src/engine/RenderFrameBuilder.cpp). Each displaced face uses a [24 × 24 grid](../../src/engine/GroundBody.hpp) shared with the [shader](../../shaders/include/GroundBody.glsl), or **1,152 triangles per grid**. The table counts grid faces before visibility filtering. It excludes flat tops, shadows and other passes. The campaign uses these body sets on ground cells. All 42 cliff placements resolve to classic GLBs.

| Body | Puzzles | Cells | Gridded tops | Open sides | Lower fringes | Grid triangles | Peak grids |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Earth | 6 | 1,561 | 721 | 790 | 783 | 2,642,688 | 741 on puzzle21 |
| Boulders | 7 | 1,800 | 750 | 818 | 718 | 2,633,472 | 674 on puzzle60 |
| Crags | 6 | 1,148 | 539 | 606 | 547 | 1,949,184 | 581 on puzzle17 |
| Ledges | 6 | 582 | 310 | 378 | 317 | 1,157,760 | 431 on [puzzle0](../../campaign/puzzles/puzzle0.scr) |
| **Total** | **25** | **5,091** | **2,320** | **2,592** | **2,365** | **8,383,104** | |

The [neighbor pass](../../src/engine/GroundBodyGeometry.cpp) joins like bodies of the same kind and height. The [scene preparer](../../src/engine/render/IsoScenePreparer.cpp) requests a gridded top unless all eight neighbors match, a side per missing cardinal neighbor, and a lower fringe per exposed side on unsupported ground. For an isolated performance experiment, a uniform 16 × 16 grid would take puzzle21 from 853,632 to 379,392 triangles for these 741 dense faces before culling. Verify the displacement silhouette, corner joins, tint transitions, waterline and undersides across all four sets before deciding. Both constants must agree. No runtime settings were changed.

## Attribution and repeatability

Run `python -B tools/audit_mesh_usage.py` from the repository root with Python 3.10 or newer to refresh the CSV and print category and grid totals. This page records the audit snapshot. The CSV uses `model` as the key. `peak` counts occurrences on a single file, `peak_board` gives one file at that peak and `board_counts` gives the complete distribution.

- The script reads raw layer bytes against [TileTypes.hpp](../../src/engine/TileTypes.hpp) and counts every explicit decoration. It applies named hero, crystal and overlay plate records and splits controls into gameplay parts. Hero counts represent authored starts. Selector availability, effects, temporary spawns, transitions, player choices and the final rendered frame are outside this count.
- [Joined walls](../../src/engine/CliffWallGeometry.cpp) use N/E/S/W exposure within each family. Basalt has a model per mask. Other families rotate canonical shapes. [Classic ground](../../src/engine/GroundTileGeometry.cpp) also uses the support below and connected square-cap cohorts. The overworld counts each screen's own cells with its [visible neighborhood](../../src/engine/OverworldMap.cpp) present. Map overview, nearby screens during scrolling and ice movement can change the selected variants.
- Of 29 baked island records, 19 have placements. The [island renderer](../../src/engine/render/BackgroundIslands.cpp) selects a combined far model or a near body plus rocks. This yields 23 far and 28 near placements before camera culling. Far vegetation is built in. Separate tree choices, ponds, waterfalls and the overworld's procedural grid depend on runtime inputs.
- Triangle counts are read from the current manifest GLB primitive accessors. Counts agree with [the library inventory](library.csv) for all 1,370 model IDs. The totals exclude additional cap geometry, draw batching, material cost, visibility, overdraw and alternate render passes.
