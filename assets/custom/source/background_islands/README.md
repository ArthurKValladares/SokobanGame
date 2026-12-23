# Background islands

Islands that float below the puzzle board as scenery. The game draws them
behind every board that shows the sky: see **Background islands** in
`docs/stylized-rendering.md` and `src/engine/render/BackgroundIslands.hpp`.
The sixteen models, and sixteen more for each biome, are in
`assets/manifest.json` and are drawn only by
`shaders/background_island.*.glsl`, never as tiles.

`tools/make_background_islands.py` builds everything here from code. Run it in
Blender 5's scripting workspace, or with `blender --background --python`. It
creates the scene `BackgroundIslands` and refuses to run if that scene exists.
`../background_islands.blend` is that scene as the script built it, with no
hand edits yet; the present one, and the exported models, were built headless
with Blender 5.1's `bpy` module and open in 5.3. The script does not read the
`.blend`: once anything is edited by hand there, the `.blend` is the source
for it, and re-running the whole script would build a second, unedited kit
over the exported files. Two modes work on the open scene instead:

| Environment variable | What the script does |
| --- | --- |
| `BACKGROUND_ISLANDS_ONLY_EXPORT=1` | Exports the scene's meshes as they stand, hand edits included. Use this after editing. |
| `BACKGROUND_ISLANDS_ONLY_TREES=1` | Rebuilds the six trees and the far copies from the script and exports those, leaving the islands and rocks as they are. |
| `BACKGROUND_ISLANDS_SKIP_PREVIEWS=1` | Skips the three Cycles preview renders of a full build. |

## Runtime geometry

`tools/optimize_background_islands.py` reduces dense meshes during export.
The Blender scene and its previews retain the editable geometry. The JSON
reports count the triangles in the game GLBs. The exporter keeps the stone
columns, planting coordinates, tree roots, pond seats and drifting rock
seeds. It uses the two packed paint channels and the original surface
IDs when reducing the surrounding foliage, snow and other details.

The pass starts at 8,000 triangles for a body, 3,200 for a tree and 4,000
for a distant assembly. These are review thresholds. An assembly can
retain more triangles to keep small foliage clumps and open leaf edges.

## Biomes

The kit above is the woodland one. `tools/make_background_island_biomes.py`
builds it again as twelve other places, each into a folder of its own under
`../../models/background_islands/`, with the same sixteen file names:

```
blender --background --factory-startup -t 4 --python tools/make_background_island_biomes.py -- snow
```

One run builds one biome, in ten to thirty seconds; without a name it lists
them. It writes how many triangles each model has to `biomes/<biome>.json` and
a picture of one island to `previews/biomes/<biome>.jpg`. There is no `.blend`
of them: change the script and build the biome again, and all twelve after a
change to the woodland kit's columns. The islands' columns, tree places and
pond places have to be the woodland kit's, because the game has one catalogue
for all: the script stops if one differs.

Each biome is a function near the end of the script, which sets the kit's
colours, names a plant for each of the six tree slots and says what is laid
over an island's body. The notes at the top of the script say what the game
expects of a plant. The far copies are thinned to 14,000 triangles at most.

## The kit

The look follows the mockups in `Claude outputs/background-islands/`, with the
columns made square since: stepped peaks built from square stone columns, one
tile wide or two, on a grid; a keel of hanging columns; loose rocks off the
rim; and broadleaf trees with low, clumped canopies that are smooth, with no
facet showing, and roots in the colour of their trunks that hang down the
island under them. One unit is one tile. An island's origin is the middle of
its rim level; a tree's origin is the foot of its trunk.

The roots are the trees' own, and an island's body has none: a root can
only be where a tree is. Each tree's roots leave its trunk toward its own +X,
cross the ground to an edge `ROOT_REACH` (0.36 at scale one) from the foot
of the trunk, turn over it and hang down, with two short ones spreading the
other ways and going into the ground. For those roots to lie on the stone,
every tree is stood that far from an edge of its column, facing it squarely:
`stand_tree()` in the script for the far copies, `addTrees()` in
`src/engine/render/BackgroundIslands.cpp` for the nearer islands. Both take
an edge the ground falls away along by at least `OPEN_DROP` if the column has
one, the further the fall the likelier, and otherwise any edge, where the
roots run into the stone next door. A tree moved or turned by hand takes its
roots with it and they will no longer follow the stone.

| File in `../../models/background_islands/` | Holds |
| --- | --- |
| `BackgroundIsland01.glb` to `03.glb` | The island body. Each column is its own mesh island: use Select Linked in Edit Mode. |
| `BackgroundIsland0N_rocks.glb` | That island's loose rocks, positioned around it. Every rock carries its own `_GROUND_DEBRIS` seed, the attribute the ground tiles' floating debris uses, and the game drifts each rock by it. |
| `BackgroundIsland0N_far.glb` | Body, rocks and trees combined in Blender at 35% of their original triangle count before the export pass. The game draws the far layer with one draw per island. Its foliage uses smooth surface normals. |
| `BackgroundTree01.glb` to `06.glb` | The tree kit, each with its roots. Trees 01 to 04 are green (round, broad, tall and leaning over a rim toward +X). Trees 05 and 06 are gold. Trunk, boughs and canopy use smooth shading and the roots have flat facets. |
| `BackgroundPond.glb` | The pond a waterfall pours from, built of squares like the islands: level water in a stepped outline inside a kerb of square stone blocks, with the gap the water leaves by toward +X. See below. |

The game does not use the script's own tree placements for the nearer
islands. It decides for itself which of an island's tree places carry a tree,
so that no two islands are wooded alike. The places are the `anchors` in
`background_islands.json`, one for each column a tree may stand on: x, y and
the height of the middle of its top; half its width; how its top leans, as
the rise for one tile along X and along Y; how far the ground falls away
along its +X, +Y, -X and -Y sides; 1 on the rim; 1 where the moss is gold;
and the column's number. The game draws each column's tree by that number,
not by the column's place in the list, and the number outlasts changes to
the island: a column that was there before the islands had places for ponds
kept the one it had, and the far copies keep the trees of the columns that
are still there (`column_numbers()` and `far_trees()` in the script). So a
change to an island's columns moves no tree anywhere else.
The script writes the same list, with `ROOT_REACH` and `OPEN_DROP`, to
`src/engine/render/BackgroundIslandCatalog.hpp`, which is what the game
compiles in. A full build writes both; the two modes above write neither, so
an island whose columns are moved by hand needs its anchors moved in both
files by hand as well. `background_islands.json` also lists the placements
the far copies and the Blender scene's linked copies under
`Presentation | do not export` use, and the triangle counts.

An island that has a waterfall has a pond, and the fall pours from it.
`BackgroundPond.glb` is the one pond model, and it is built of squares like
the islands. `POND_PLAN` in the script is its water seen from above, a
character for each tile of a grid `POND_TILE` wide (a sixth of an island's
tile): `#` is water, `o` a stone that stands in it, and +X, the side the
water leaves by, is on the right. The plan is a few rectangles pushed
together, offset from each other by two tiles or more, so the pond is
plainly made of squares without being one; change the plan to change the
pond. The water is pale in the tiles against the kerb and darker a tile in.
The kerb is every dry tile that touches the water: square stone blocks one
to three tiles long, each of its own height and shade, a little taller
where the kerb turns. The plan's middle rows run on through the kerb toward
+X between two posts, to the edge of the top and a little over it. The
model is made for the top
of a column two tiles wide, the square from -1 to 1 with the origin in the
middle at the top's height, and the game scales it by half the width of the
column it lays it on and turns its +X to the side the water falls from. Its
water stands `POND_WATER` above the origin so that it is level however the
top leans, and its blocks are sunk below the origin for the same
reason. `POND_SPILL` is half the width of those middle rows, and with
`POND_LIP` and `POND_LIP_DROP` it says how wide the gap is
and where the water ends past the edge; the script writes all four to the
header, because the waterfall's particles begin there
(`shaders/background_island_waterfall.vert.glsl`; the falling water has no
model). The water's faces are marked as water (`Surface` 5) and the game
draws the ripples.

A pond needs a column two cells wide on the rim with open air and a high
wall along the whole of one side. `build_columns()` gives each island one
such place looking each way where its rim allows: it takes a wide column
that is already there, or joins four single cells into one, which changes
those four cells and nothing else. A place on a corner is open on two sides
and its pond may empty over either. They are the `ponds` of
`background_islands.json` and of the header: the number of an anchor and a
side, 0 to 3 for +X, +Y, -X and -Y. No tree may hang over a pond's water.
A near island's trees are placed by the game, which knows which place its
pond is on: it leaves the tree off that column and any tree whose foot is
within `POND_CLEAR` of it. A far copy's trees are part of its mesh and one
copy serves every island of its kind, so they keep off every place, and
`POND_CLEAR_FAR` from each: less far than the game keeps, because further
would leave the smallest island nearly bare. `far_trees()` plants a tree on
a free column for each one that costs, so a far copy has as many trees as
it had. In the Blender scene each island has a linked copy of the pond on
its first place, for the previews.

Everything is painted with vertex colours in the float colour attribute `Col`
(exported as `COLOR_0`, linear), with no textures; the one material,
`BackgroundIslandPaint`, is matte and non-metallic. The game's mesh loader
has no vertex colours, so `export()` also writes the paint into two UV maps,
which is where the game reads it: `PaintRG` (`TEXCOORD_0`) holds red and
green, and `PaintB` (`TEXCOORD_1`) holds blue and the corner attribute
`Surface`. Paint in `Col` and set `Surface` in Blender; the UV maps are
overwritten at every export.

`Surface` says what a face is made of, as a number over eight that is the
same at every corner of the face: 0 rock (walls, undersides and the loose
rocks), 1 a bare stone top, 2 a grass top, 3 bark, 4 a root, 5 the pond's
water, 6 powder, 7 glow, 8 foliage. Only the biomes have the last two before
foliage: powder is snow, sand and ice, nearly without grain, and glow is lava,
which gives its own light. The
game lights foliage more softly than the rest, and it draws the grain of
each material over the paint in its shader
(`shaders/include/BackgroundIslandSurface.glsl`): uneven beds, soft seams
that fade away and crooked cracks in the rock, soft cracks between the
slabs of a bare top, faint warmer and cooler bands through both, patches,
streaks and soft blades in the grass, clumps in the foliage, grooves in
the bark. None of that grain is in
these models, so Blender and the previews here show the paint alone. A face
left at 0 is drawn as rock, and a face whose corners disagree is drawn with
a blend of their numbers, which is some other material: keep a face's
corners alike. The script does that for a far copy after thinning it, by
setting each face to the commonest material of its corners. The numbers are
`KIND_*` at the top of the script and `backgroundIsland*` in the shader's
file; the `background_islands` test fails if the two lists differ.

Stone, roots and rocks are flat facets. The rest of a tree is smooth, and two
things keep its triangles from showing. It is painted by the vertex: every corner at a
vertex has the same colour, so paint a tree with a brush, not by filling
faces. And its foliage has custom normals that lean 65% of the way
(`MASS_SHADING`) from the surface's own toward the direction out of the middle
of the canopy, so the whole canopy is lit as one rounded mass and a bunch of
leaves is not a ball with a lit side and a dark side of its own. Blender keeps
custom normals through sculpting and moving vertices, but new geometry added
by hand has none of its own; `BACKGROUND_ISLANDS_ONLY_TREES=1` builds them
again.

The constants at the top of the script set the look: `ISLANDS` (radius, column
width, peak height, keel depth and seed of each island), `BLOCK_SHARE` (how
many columns are two cells wide: 0 makes every column one cell), `TILT` (how
far a column's top leans), `BEVEL` and `CHAMFER` (the worn edge round each
top), `ROOT_REACH`, `OPEN_DROP`, `ROCK_SHARE`, `TREE_SHARE`, `MASS_SHADING`,
`FAR_RATIO` and the `POND_` constants (`POND_WALL` is the least wall a
pond's side needs under it). `TREES` describes each tree: the size of its foliage clumps,
the trunk's height, how far its boughs reach and climb, its canopy's
triangles, how many bunches of leaves are set into it, and its `roots`: for
each one that hangs, how far, and where along the edge it crosses. The game's bake reads an island's
radius, peak and keel from `BackgroundIslandCatalog.hpp`: after changing
those in `ISLANDS`, run `sokoban --bake-background-islands`.
