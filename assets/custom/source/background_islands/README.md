# Background islands

Islands that float below the puzzle board as scenery. The game draws them
behind every board that shows the sky: see **Background islands** in
`docs/stylized-rendering.md` and `src/engine/render/BackgroundIslands.hpp`.
The fifteen models are in `assets/manifest.json` and are drawn only by
`shaders/background_island.*.glsl`, never as tiles.

`tools/make_background_islands.py` builds everything here from code. Run it in
Blender 5's scripting workspace, or with `blender --background --python`. It
creates the scene `BackgroundIslands` and refuses to run if that scene exists.
`../background_islands.blend` is that scene as the script built it in Blender
5.3, with no hand edits yet. The script does not read the `.blend`: once
anything is edited by hand there, the `.blend` is the source for it, and
re-running the whole script would build a second, unedited kit over the
exported files. Two modes work on the open scene instead:

| Environment variable | What the script does |
| --- | --- |
| `BACKGROUND_ISLANDS_ONLY_EXPORT=1` | Exports the scene's meshes as they stand, hand edits included. Use this after editing. |
| `BACKGROUND_ISLANDS_ONLY_TREES=1` | Rebuilds the six trees and the far copies from the script and exports those, leaving the islands and rocks as they are. |
| `BACKGROUND_ISLANDS_SKIP_PREVIEWS=1` | Skips the three Cycles preview renders of a full build. |

The look follows the mockups in `Claude outputs/background-islands/`: stepped
peaks built from uneven stone columns, a keel of hanging columns, pale roots
over the rim, loose rocks off the rim and broadleaf trees with low, clumped
canopies. One unit is one tile. An island's origin is the middle of its rim
level; a tree's origin is the foot of its trunk.

| File in `../../models/background_islands/` | Holds |
| --- | --- |
| `BackgroundIsland01.glb` to `03.glb` | The island body with its roots. Each column and root is its own mesh island: use Select Linked in Edit Mode. |
| `BackgroundIsland0N_rocks.glb` | That island's loose rocks, positioned around it. Every rock carries its own `_GROUND_DEBRIS` seed, the attribute the ground tiles' floating debris uses, and the game drifts each rock by it. |
| `BackgroundIsland0N_far.glb` | Body, rocks and the trees of `background_islands.json` in one mesh, its corners joined and then reduced to 35% of its triangles. The game draws the far layer of islands with these, one draw to an island. |
| `BackgroundTree01.glb` to `06.glb` | The tree kit. 01 to 04 are green (round, broad, tall, leaning over a rim toward its own +X); 05 and 06 are gold. |

The game does not use the script's own tree placements for the nearer
islands. It decides for itself which of an island's tree places carry a tree,
so that no two islands are wooded alike. The places are the `anchors` in
`background_islands.json` (x, y, the column's top, 1 on the rim, 1 where the
moss is gold), and the script writes the same list to
`src/engine/render/BackgroundIslandCatalog.hpp`, which is what the game
compiles in. A full build writes both; the two modes above write neither, so
an island whose columns are moved by hand needs its anchors moved in both
files by hand as well. `background_islands.json` also lists the placements
the far copies and the Blender scene's linked copies under
`Presentation | do not export` use, and the triangle counts.

Everything is painted with vertex colours in the float colour attribute `Col`
(exported as `COLOR_0`, linear), with no textures. The game's mesh loader has
no vertex colours, so `export()` also writes the paint into two UV maps,
which is where the game reads it: `PaintRG` (`TEXCOORD_0`) holds red and
green, and `PaintB` (`TEXCOORD_1`) holds blue and the corner attribute
`Leaf`, 1 on foliage, which the game lights more softly than stone and bark.
Paint in `Col` and set `Leaf` in Blender; the UV maps are overwritten at
every export. The one material, `BackgroundIslandPaint`, is matte and
non-metallic.

The constants at the top of the script set the look: `ISLANDS` (radius, column
width, peak height, keel depth and seed of each island), `JITTER` (how uneven
the columns are), `ROOT_SHARE`, `ROCK_SHARE`, `TREE_SHARE` and `FAR_RATIO`. `TREES` describes
each tree: the size of its foliage clumps, the trunk's height, how far its
boughs reach and climb, and its triangle budget.
