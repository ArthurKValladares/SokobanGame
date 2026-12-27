# Stylized rendering

The default look combines a warm peach sun with cool periwinkle ambient fill,
so shadowed surfaces retain color. Softer diffuse shading, reduced normal-map
detail, and broader material highlights make the existing models read more
like painted forms. The same surface treatment applies to model and terrain
materials, including point-light illumination.

Interactive pieces have a thin, cool dark-blue contour: heroes and enemies,
movable rocks/mirrors/ice, controls, platforms and the other functional puzzle
objects. Ground, walls, rails and freely placed decorations
remain unoutlined, even when a decoration reuses an interactive object's model.
Energy volumes, auras and destination ghosts retain their own effects.

Outline color and width are in
[`OutlineConfig.hpp`](../src/engine/render/OutlineConfig.hpp). The default width
is 3.375 display pixels, independent of model size, camera distance and internal
render scale. Static and animated opaque models use depth-tested expanded
backfaces. Transparent ice uses a contour on the visible surface so its interior
stays transparent. Faceted crystals use a depth mask to keep their contours
around the silhouette. Contours draw before output processing and do not cast
shadows or affect picking.

### Hidden pieces

A piece that is at least three quarters hidden shows through what stands in
front of it, as a light line with a faint fill, so that nothing in a level goes
unseen. With less than that hidden, enough of the piece is in sight and it shows
no line. This covers every piece that has a contour, and the hoop of a portal.
Walls, other pieces and the front of a portal hide a piece; the back of a portal
does not. `RenderFrameData::occludedPieces` turns it on. The debug view uses it
to fill pieces with amber, however little of them is hidden. The colors, the
widths and the share are `occludedPieceOutline` and `occludedPieceHighlight` in
the same header. The line fades in between 75% and 80%, so that it does not
flicker while a hero breathes at the limit.

`SceneRecordingSession::drawOccludedPieces` draws each piece flat, at the depth
of its near side, and only where the scene is nearer. This happens in the last
outline pass, on a copy of the scene's depth. The openings of portals are
written into that copy first, because translucent faces leave no depth behind.
Pieces in one cell, or standing on each other, do not hide each other: a rock on
a plate is no reason to outline the plate.

The share is counted by the GPU in the same frame, so it fits every shape and
animation and has no delay. `countHiddenSamples` draws each object twice with
no color under precise occlusion queries, first where something hides it and
then all of it. The GPU copies both counts into draw instances, and the shaders
of the pass that follows read them (`OccludedObject.glsl`) and drop what shows
too much of itself. The pieces of one object, those with the same cell and
`renderableId`, share their counts: a gate is hidden or not as a whole. A device
without precise queries, or a frame with more than 1024 objects, outlines every
hidden part instead.

## Live tuning

Open the **Lighting** panel in a developer build. Start with **Sun Color**,
**Ambient Color**, their intensities, and **Shadow Opacity** to set the color
and contrast of the scene. Sun azimuth and tilt control the direction and
length of cast shadows. Ambient fill remains visible where direct light is
occluded; increasing shadow opacity strengthens the warm/cool separation.

| Control | Effect | Default |
| --- | --- | --- |
| Diffuse Softness | Lifts grazing light on lit surfaces for rounder forms; the terminator remains at zero. | 0.35 |
| Normal Detail | Blends from geometric normals at 0 to full normal-map detail at 1. | 0.65 |
| Roughness Floor | Sets a minimum material roughness, broadening sharp highlights. | 0.38 |

All three sliders range from 0 to 1. Try the lighting colors first, then adjust
surface detail while watching both a character and the ground. Existing
**Specular Strength**, **Model Shadow Receive**, AO, and atmosphere controls
remain available for balancing gloss, self-shadowing, contact depth, and haze.

Lighting defaults are in
[`LightingConfig.hpp`](../src/engine/render/LightingConfig.hpp). The panel
edits the current session; its values are separate from the Tuning tab's
registered **Save to header** controls. Change the constants and rebuild to
retain a new default. Water is tuned independently in
[`WaterConfig.hpp`](../src/engine/render/WaterConfig.hpp), and a board's
`@waterlook` replaces its surface color and clarity; the procedural sky
palette lives in [`sky_clouds.frag.glsl`](../shaders/sky_clouds.frag.glsl).

The sky uses three broken cloud banks above a star field. The distant bank is
muted lavender, the middle bank is darker blue-violet, and the near wisps catch
peach light. Gaps between the banks reveal stars throughout the view. Stars are
fixed to world directions and fade behind denser clouds. Three broad haze strata
blend subdued peach light into deeper blue-violet tones as the camera looks
farther down.
Cloud colors are mildly desaturated to stand apart from the islands. Each bank
is a field of separate cumulus puffs: a smooth union of round domes at jittered
lattice points makes sparse clumps, and two finer dome fields scallop their
outlines. The warped simplex billow field is kept as surface texture. It lights
the puffs and slightly frays their rims, but does not decide where clouds are,
because its warp shears an outline into streaks. A fine, shallow warp bends the
dome arcs and two octaves of fine noise erode the rims, so the outlines are
ragged, and a broad thickness field makes parts of each cloud thinner or denser
than the layer's opacity. Analytic gradients keep the lighting smooth during
motion.
Clouds and the atmosphere's broad color variation are anchored at fixed world
heights, preserving depth during camera movement; each cloud bank drifts
independently. Haze and both shading colors are set per layer in the sky
shader. The shapes are not: each bank's height, scale, drift, coverage and
opacity, and the cloud function itself, live in
[`SkyCloudLayer.glsl`](../shaders/include/SkyCloudLayer.glsl), because the
cloud light is cut from the same clouds. Both files can be adjusted with
shader hot reload; a change to `SkyCloudLayer.glsl` also belongs in its CPU
twin, [`SkyCloudLayer.hpp`](../src/engine/render/SkyCloudLayer.hpp), which
the `sky_cloud_layer` test holds to it.

## Island mist and light shafts

A thin mist hangs below and around the part of the board the camera frames:
the entire puzzle board, the screen in view in the overworld. The
volumetric pass marches it against the sun's shadow map, so the island cuts
a shaft of shadow through it and light pours down past the island's edges and
through its gaps. Sunlit mist takes the sun's warmth and shadowed mist the
cool ambient fill, the same warm/cool split as the surfaces. The mist starts
at the underside of the lowest ground layer and reaches downward only, so it
never covers anything on the board. Its billows drift slowly in world space,
and it looks as thick from a flat camera as from a steep one.

The shafts need **Shadows** on, and they follow the sun: its azimuth turns
them and its tilt sets how far they lean. With the default sun they run down
and to the right of the island on screen, and much of their length falls
below the bottom of a board that fills the view.

Toggle **Island Mist** in the **Lighting** panel. Its values are tunables in
[`IslandMistConfig.hpp`](../src/engine/render/IslandMistConfig.hpp): open
**Tuning > Island mist** in a developer build, and **Save to header** keeps
what you settle on.

| Control | Effect | Default |
| --- | --- | --- |
| Color | Scattering albedo. Warmer values push the lit shafts toward gold. | 1.0, 0.9, 0.82 |
| Density | Thickness at the top of the layer. Raises both the glow and how much it hides the clouds. | 0.06 |
| Scattering Strength | Brightness of the glow without hiding more of the clouds. | 1.8 |
| Ambient Strength | How much ambient fill the mist picks up. Lower values darken the shadowed mist, so shafts stand out. | 0.5 |
| Depth Falloff | How quickly the mist thins downward. Higher values give short, crisp shadows close under the island; lower values give long, soft shafts. | 0.35 |
| Depth | How far down the layer is marched. Keep it near 3 / falloff or deeper. | 10 |
| Reach | Distance outside the board over which the mist fades out. | 10 |
| Shadow Softening | How far the edge of a shadow spreads for each tile it lies under the top of the mist. The island's shadow is crisp against its underside and soft far below; at 0 it is hard all the way down. | 0.15 |
| Sample Count | Steps per ray. Below about 20 the shafts' edges stair-step. | 24 |

The camera looks across the sun's rays rather than along them, so
**Anisotropy** above about 0.3 dims the mist instead of brightening it. The
noise controls match the fog of war's.

## Cloud light

The sun is broken up by the clouds the sky draws. It gets through wherever
the picture shows a way through all three cloud banks, and is dimmed where a
cloud stands behind, on the ground and in the air alike. So the pools of
light on the board and the shafts in the mist have the clouds' own outlines,
start in the gaps you can see between them, and drift exactly as they do:
there is one cloud function, and the light is cut from its result.

The light is laid out along the sun's rays: a shaft in the air comes down on
the pool of light it belongs to, and both lean with the sun's tilt. Where a
ray crosses the height of the board's floor, it takes the sky's answer for
the clouds drawn behind that point. A shaft therefore begins in the gap it
is seen through and streams away from the sun from there, and a cloud's
shadow on the board lies a little down-sun of the cloud, by the board's
height.

That makes the light a thing of the view, like the picture of the clouds it
follows: the clouds lie far below the islands, so when the camera moves, the
clouds behind a tile change, and its light with them. In play the camera
rests, and the light moves only as the clouds drift. During a camera move
the pools slide over the board together with the clouds behind it.

Only the sun is dimmed. Ambient fill, point lights and cast shadows stay as
they are, and nothing on the board is ever brighter than it is under an open
sun. The board takes the clouds at a low strength, because a pool of light
strong enough to notice at a glance could be mistaken for something that
matters to the puzzle. The air takes them at a much higher strength. The fog
of war is lit like the ground under it.

Most of the sky is open, and air that glowed evenly in all of it would hide
the clouds it comes past and show no shaft at all. So the air keeps its full
light only beside a cloud, and a share of it, **Medium Open Sky**, far out
in the open. What shows is a bright shaft along each cloud's edge, streaming
away from it down-sun, with the deeper sky left dark between. The board
takes every gap whole and keeps broad, calm pools.

The shafts show wherever there is air thick enough to show them, which is
the island mist, beside and below the board. With **Island Mist** off only
the pools on the board remain. The atmosphere above the board is a thin
layer seen from overhead and draws no beam over the puzzle: raising
**Atmosphere Density** hazes the board long before one shows. A frame that
draws no sky has no clouds, and an open sun.

Toggle **Cloud Light** in the **Lighting** panel. Its strengths are tunables
in [`CloudLightConfig.hpp`](../src/engine/render/CloudLightConfig.hpp), under
**Tuning > Cloud light**. Its shapes, size and drift are the clouds': tune
those in [`SkyCloudLayer.glsl`](../shaders/include/SkyCloudLayer.glsl), and
the sky and the light change together. The wind that sways the grass and
carries the motes blows the way the nearest cloud bank drifts.

| Control | Effect | Default |
| --- | --- | --- |
| Surface Strength | How much of the sun a cloud takes from the board. Keep it low. | 0.3 |
| Medium Strength | The same for the mist and the atmosphere. This is what separates the shafts. | 0.85 |
| Medium Gain | How much brighter the air glows inside a gap, which gives back part of what the clouds take. | 1.35 |
| Medium Open Sky | The share of a gap's light the air keeps far from any cloud. Lower values make the shafts beside the clouds stand out; 1 lets every gap glow evenly. | 0.4 |

An evidence capture freezes the effect clock, so it shows the clouds where
they start unless `--evidence-animate` is given.

## Ambient motes

Dust and pollen hang in the air over the island. Each mote is a small soft
speck that drifts on the same wind as the cloud light, far more slowly,
wanders a little as it goes and twinkles. Motes show where the sun reaches
them: bright in a pool of light or a shaft, nearly gone under a cloud. They
are ordinary particles, so the board hides the ones behind it and the fog of
war covers the ones over an undiscovered screen.

They are there to make the air look inhabited, never to look like something
to act on, so the defaults keep them tiny, slow and faint. Toggle
**Ambient Motes** in the **Lighting** panel. Their values are tunables in
[`AmbientMotesConfig.hpp`](../src/engine/AmbientMotesConfig.hpp), under
**Tuning > Ambient motes**.

| Control | Effect | Default |
| --- | --- | --- |
| Density | Share of the air's unit cells that hold a mote. | 0.1 |
| Size | Width of a mote's sprite in tiles. The bright disc at its middle is about a third as wide. | 0.14 |
| Color, Opacity, Glow | Colour, opacity and brightness in full sun. A glow above one reaches the bloom. | warm white, 0.7, 1.5 |
| Shade Visibility | How much of a mote is left under a cloud. | 0.2 |
| Drift Speed, Rise Speed | How fast the air carries the motes sideways and upward, in tiles per second. | 0.07, 0.02 |
| Wander Radius, Wander Speed | How far a mote strays from its path, and how quickly. | 0.18, 0.5 |
| Reach, Height, Depth | How far the motes extend beyond the framed board, above the board's tallest layer and below its floor. | 2.5, 1.5, 2 |

## Wind

Grass and foliage sway. Gusts cross the board the way the nearest clouds
drift, one after another, and a blade leans downwind as each passes, a
little more at its tip than along its length and not at all at its root. A
quick flutter across the wind keeps neighbouring blades from moving as one.
Today the grass of the tile decorations sways and the crowns of their moss
give a little, and so do the weeds, sea fans and worms of the underwater
decorations; stones and everything else stand still.

A model takes part by carrying a `_WIND` weight on its vertices, zero where it
is planted and up to one where it moves the most, which the
[tile decoration kit](../assets/custom/source/tile_decorations/README.md)
writes for its foliage. The sway is in the main view's vertex shader only: a
blade's shadow stays where the blade is planted.

The sway is small and slow on purpose, because a board that moves too much is
hard to read. Toggle **Wind** in the **Lighting** panel. Its values are
tunables in [`WindConfig.hpp`](../src/engine/render/WindConfig.hpp), under
**Tuning > Wind**. An evidence capture freezes the effect clock, so it shows
one moment of a gust unless `--evidence-animate` is given.

| Control | Effect | Default |
| --- | --- | --- |
| Sway Amplitude | How far the tip of a tall blade moves in a full gust, in tiles. Zero stills the grass. | 0.06 |
| Gust Length | Distance from one gust to the next, in tiles. Short gusts ripple; long ones move a whole border at once. | 6 |
| Gust Speed | How fast a gust crosses the board, in tiles per second. | 1.8 |
| Flutter | Share of the sway that is a quick sideways tremble. | 0.25 |

## Effect lights

The things that glow light what stands near them. A turret's flame throws a
warm, flickering light along its jet; a portal lights the ground at its
doorway in its link colour; a closed energy gate lights its surroundings in
its own colour, and goes dark as it opens. The light falls on the ground,
the walls and blocks, the heroes and the air, like any point light.

These lights cast no shadows, so a flame's light passes through a wall
beside it. That keeps them cheap: a shadowed point light costs a cube of
shadow maps and takes the ground off its fast path for the frame. A view
draws at most eight point lights. A board's decoration lights come first
and the glowing things share what is left: flames first, then portals, then
gates. A row of gate cells counts as one light, and a long jet of fire as
two.

Toggle **Effect Lights** in the **Lighting** panel. The tunables are in
[`EffectLightConfig.hpp`](../src/engine/EffectLightConfig.hpp), under
**Tuning > Effect lights**.

| Control | Effect | Default |
| --- | --- | --- |
| Limit | The most lights the glowing things may take of a view's eight. Lower it if they cost too much. | 8 |
| Flame Color | The colour of the light a flame throws. The fire keeps its own colours. | warm orange |
| Flame Intensity, Range | How bright the light is one tile from the fire, and where it has faded to nothing. | 2.2, 3.2 |
| Flame Flicker | How far the light dips, as a share, while the fire burns. | 0.18 |
| Portal Intensity, Range | The same for a portal, in its link colour. | 1.3, 2.6 |
| Gate Intensity, Range | The same for a closed gate cell, in its colour. | 0.9, 2.4 |

## Island shadow

The island casts a shadow on the sea of cloud under it: a soft dark patch on
the nearest bank of clouds, down-sun of the board, in the shape of the
ground and the cliffs. A share of it falls on the two banks beneath and on
the air between them, so the patch stays in one piece where the nearest bank
has a gap. Heroes, rocks and decorations do not add to it.

The patch is not where the sun really puts it. The nearest bank is 26 tiles
under the board, and its true shadow lies more than thirty tiles down-sun of
the island, which no camera of the game's ever shows. **Drop** is how far
under the board the shadow is drawn instead: the smaller it is, the closer
the patch keeps to the island. On a board that fills the view only the
patch's edge shows, along the board's down-sun sides; zoomed out, with sky
all round, the whole patch does.

Toggle **Island Shadow** in the **Lighting** panel. The tunables are in
[`IslandShadowConfig.hpp`](../src/engine/render/IslandShadowConfig.hpp),
under **Tuning > Island shadow**.

| Control | Effect | Default |
| --- | --- | --- |
| Strength | How much of its light the nearest bank loses where the shadow is whole. | 0.65 |
| Below | The share of that the banks and the air under it lose. At 0 the shadow shows only where the nearest bank has cloud. | 0.5 |
| Drop | How far under the board the shadow is drawn, in tiles. 26 is the nearest bank's own depth, and out of the picture. | 2.5 |
| Softness | The width of the shadow's soft edge, in tiles. | 1.8 |

## Background islands

Other islands float far below the board: stepped stacks of square stone
columns, a tile wide or two, over a keel of hanging columns, with
broad-leaved trees on their terraces, each tree's roots hanging down the
stone under it in the colour of its trunk, and loose rocks adrift beside
them.
They are scenery. They stand in two layers, 30 to 46 tiles under the board
and 62 to 86, among the sky's cloud banks, so the clouds drift over them
and the depth takes their colour: the nearer ones keep their greens, the
far ones are little more than shapes in the haze.

There are three island models and six trees, and no two islands in the
world look alike. Each island has its own turn, size and height, rises and
falls on its own slow beat, and is wooded by chance: every place a tree can
stand either carries one or does not, of a kind, turn and size of its own.
One island is thinly wooded and the next thickly, and an island's trees
gather toward one side of it. The trees that lean stand on the rims and
lean outward.

Where a puzzle's islands stand is decided when the puzzle is saved, and
kept in its file. The islands hang dozens of tiles under a board that fills
most of the picture, so a place chosen blind is usually behind the board.
The bake ([`BackgroundIslandBake.hpp`](../src/engine/render/BackgroundIslandBake.hpp))
first draws a map of what the level covers of the picture its camera opens
on: a coarse grid, each cell covered or open, from the boxes its tiles
stand in, its water and its authored faces. It then tries a few hundred
places in each layer and keeps those from which at least two fifths of an
island shows past the terrain, most of all toward the picture's edges, and
never one whose island would overlap another's in the picture, beside it
or behind it: at most two nearer islands and three far ones, and fewer the
less sky the picture has. A level whose picture is all
terrain or water gets none, and draws none.

The game draws what the file holds and never works a place out while it
runs. A puzzle saved before the bake existed has no islands until it is
saved again. The Maker bakes on **Save** and on **Test Play**, and shows the
islands a save would keep while you edit; the developer Puzzle Editor bakes
on save; and `sokoban --bake-background-islands` bakes every shipped puzzle
where it lies, which is how the campaign's were made. Each puzzle keeps a
seed with its islands, so baking it again without changing its board
changes nothing, and changing its board moves only what the new terrain
asks for.

The overworld is not baked. Its islands have places on a grid in the
world that no one sees, and which places are taken follows from the
screen's width, height and depth; the camera travels there, and the
islands keep their places as it does. Two islands of a layer cannot touch
there, each keeping to the middle of its cell of the grid by its own
width. One may still pass in front of another as the camera moves: which
islands line up depends on where the camera is, and no fixed places can
prevent it.

Three thin sheets of mist lie between the cloud banks, 17, 40 and 70 tiles
under the board. In open sky a sheet holds nothing. It gathers round each
island, so an island stands in a veil of its own, with mist in front of it
and behind, and that is what sets the layers apart in depth.

An island's loose rocks drift: each rises, falls and sways a little on a
beat of its own, like the debris under the board's ground tiles but far
enough to show from above.

Some islands have a waterfall, about two in five, and it pours from a
pond. The pond is a model of the kit like the trees, and built of squares
like the islands: level water in a stepped outline, a few rectangles pushed
together, inside a kerb of square stone blocks, pale against the kerb and
darker a tile in, with ripples that travel across it toward a gap in the
kerb. It lies on one of a few columns of the island's rim that are two
cells wide, in line with the island's own squares, and fills most of the
top. Through the gap the water runs between two posts of stone to the edge
of the column and over it, and there the fall begins: a
sheet of water that falls past the wall in strands, streaks that slide
down over it, drops thrown clear of it, and a mist the last of it turns
into a little below the wall's foot. It falls slowly, as a large thing far
away does. The falling water has no model and no texture: it is eighty
particles, two triangles each, that
[`background_island_waterfall.vert.glsl`](../shaders/background_island_waterfall.vert.glsl)
places from the effect clock and each particle's own number, so nothing is
kept from frame to frame and the same moment always shows the same water.
The water is lit like its island and seen through the same haze, banks and
mist.
Which islands have one, and where, is each island's own, from the key it
was baked with or its place on the overworld's grid, so nothing about it
is stored in a puzzle and no puzzle needs baking again. Each kind of
island has three or four places a pond may lie, looking different ways,
and a pond empties over a side that looks toward the camera, the squarer
the likelier. An island turned so that none of its places looks that way
has no waterfall, which is why a little under the share have one. No tree
stands on the column a pond is on, or close enough beside it to hang over
the water. An island that has no waterfall still has the wide terraces a
pond could lie on, as open ground.

The islands are lit by the board's sun and ambient fill, the foliage more
softly than the stone. They are part of the background, like the sky: they
cast and take no shadows, the cloud light and the island's shadow pass them
by, and ambient occlusion, outlines, the island mist and the fog never see
them. On a board that fills the view they show at its edges and through
its gaps. A frame that draws no sky has none.

Toggle **Background Islands** in the **Lighting** panel. The tunables are in
[`BackgroundIslandsConfig.hpp`](../src/engine/render/BackgroundIslandsConfig.hpp),
under **Tuning > Background islands**.

| Control | Effect | Default |
| --- | --- | --- |
| Density | The share of the nearer layer's places that hold an island. Overworld only: a puzzle's islands are baked. | 0.6 |
| Far Density | The same for the far layer. | 0.6 |
| Tree Share | The share of an island's tree places that carry a tree, before each island's own leaning toward more or fewer. | 0.34 |
| Rock Drift | How far a loose rock rises and falls, in tiles. | 0.45 |
| Bob | How far an island itself rises and falls, in tiles. | 0.35 |
| Haze | The haze an island takes on for each tile it lies under the board. | 0.010 |
| Haze To Sky | How far the haze's colour follows the sky behind the island instead of plain lavender air. | 0.65 |
| Mist Opacity | How thick a mist sheet is where it forms. At 0 there is no mist. | 0.45 |
| Mist Gather | How strongly a sheet gathers round an island. At 0 only the thinnest wisps form there. | 0.44 |
| Surface Detail | How strongly the grain of each material is drawn over an island's paint. At 0 the islands are plain paint. | 1.0 |
| Waterfall Share | The share of islands that have a waterfall. Raising it gives more islands one and moves none. | 0.4 |
| Waterfall Opacity | How much a waterfall's water hides of what is behind it. At 0 none is drawn. | 1.0 |

What the bake keeps is set in `BackgroundIslandBakeSettings` in
`BackgroundIslandBake.hpp`. It is not under **Tuning**: a change there shows
only once the puzzles are baked again.

The models are painted by the vertex and carry no textures. The grain of
what each surface is made of is drawn over that paint by the islands' own
shader ([`BackgroundIslandSurface.glsl`](../shaders/include/BackgroundIslandSurface.glsl)),
from where a point lies on its model. The walls are beds of rock like worn
ledges, no two as thick, each lighter along its top, over a seam that
bends, deepens, shallows and fades away, with here and there a crooked
crack that starts at a seam and dies out across the bed. A bare top is
slabs of no one size with crooked cracks between them that deepen in
places and fade in others. A grass top lies in lighter and darker
patches, combed into fine streaks and thick with short soft blades that
lean much the same way. The foliage is clumps that are each a shade of
their own with a soft crease between them, and the bark is grooved along
the trunk. Stone is mottled as well, so no bed or slab is one flat shade,
and it is not one colour through: faint bands of it run a little warmer
or a little cooler than its paint, about a bed deep and lying with the
beds on a wall, and in wavering strips one way across a bare top. They
are the only part of the grain that changes a surface's colour and not
just how light it is, and they are kept to a few parts in a hundred.
The stone and the grass are shaded, not inked: a seam, a crack or a blade
is a crease that is deepest along its middle and fades away to either
side with no edge to it, and one bed's or slab's shade passes into the
next's.
Every mark is a few shades from its paint, so an island stays quieter than
the board above it; a line thinner than a pixel fades instead of
flickering, and a material's grain leaves altogether before it is too
small to show, which is why the farthest islands are plain.
**Surface Detail** sets how strongly all of it is drawn.
[`tools/make_background_islands.py`](../tools/make_background_islands.py)
builds the models in Blender, marks each face with its material and writes
the places a tree can stand to `BackgroundIslandCatalog.hpp`; see
[`assets/custom/source/background_islands/README.md`](../assets/custom/source/background_islands/README.md).
An evidence capture freezes the effect clock, so it shows the rocks, the
mist and the waterfalls where they start unless `--evidence-animate` is
given.

## Island biomes

A Floating level says what its background islands look like, under **Level >
Islands** in the Maker: `<` and `>` step through the biomes, and the level
behind the panel shows each one. The choice is part of the level's file
(`@level {"islands":"snow","type":"floating"}`; woodland islands go unsaid),
one undo step, and for each puzzle and each overworld screen its own.

| Biome | What its islands carry | Their ponds |
| --- | --- | --- |
| `woodland` | Bare stone and moss, broadleaf trees. What every island was before there was a choice. | Water, falling |
| `meadow` | Grass full of flowers, blossoming and green trees, bushes. | Water, falling |
| `autumn` | Red, orange and gold trees, fallen leaves, pumpkins. | Water, falling |
| `highland` | Slate, pines, heather, standing stones. | Water, falling |
| `snow` | Snow on every top and on the pines, icicles. | Frozen over, the fall with it |
| `frozen` | Blue ice, crystals, trees white with rime, long icicles. | Frozen over, the fall with it |
| `desert` | Sand on banded sandstone, cacti in flower, dry grass. | A dry basin with old bones |
| `canyon` | Red banded rock, bare trees, hoodoos, cacti. | A dry basin with old bones |
| `volcanic` | Black rock with lava running over its edges, charred trees, volcanic glass, small vents. | Lava, falling |
| `beach` | Pale sand, palms, beach grass, shells. | Turquoise water, falling |
| `jungle` | Moss, great trees hung with creepers, ferns, ruined pillars. | Green water, falling |
| `bog` | Mud, willows, cattails, toadstools. | Murky water, falling |
| `marble` | White stone, cypresses, columns, clipped hedges. | Water, falling |

A biome changes what an island is dressed in and not where it is: every
biome is built on the same columns, so a level keeps its islands' places,
sizes and turns, and needs no new bake. Two of each biome's six plants are
small growth, such as a barrel cactus or a toadstool, which takes about a
quarter of the places a tree would.

Lava gives its own light. It is drawn as bright whatever the level's mood is,
swells slowly, and shows through most of the haze that covers the rock round
it, so a volcanic island is seen by its lava in the thickest air. The other
liquids are lit like the rest.

[`tools/make_background_island_biomes.py`](../tools/make_background_island_biomes.py)
builds the biomes' models, sixteen each, from the woodland kit's script. The
game loads only those of the biomes a level or the overworld shows.

## Weather

A level can have a weather, under **Level > Weather** in the Maker. The arrows
step through the kinds and clear weather, and the level behind the panel shows
each. It is part of the level's file (`@weather`), one undo step for a change,
and every puzzle and overworld screen has its own.

| Weather | What it is made of |
| --- | --- |
| Rain, storm, sun shower | Drops that fall in the world and stop on what is under them, small quiet splashes, wet ground. The storm's lightning is a slow glow in the clouds, not a flash. |
| Snow, blizzard, ash | Flakes with soft shadows. None of them adds anything to the ground: that is what splat painting and decorations are for. |
| Aurora | Curtains of light, and a few faint sparkles. |
| Leaves, petals | Tumbling pieces that land, lie and are picked up again. |
| Gusts | Dust, seeds and small debris carried downwind. There are no drawn lines for wind anywhere, and this is the quietest of all. |
| Sandstorm, heat, fog | Air with a shape: sand flows over walls and thins in their lee, and fog lies low. |
| Fireflies | Small lights that wander over the board and light it. |
| Sun breaks | Shafts and patches of sun. |

| Setting | Range | What it does |
| --- | --- | --- |
| Intensity | 0.05 to 1 | How much of it there is. Near .2 it is only atmosphere; the usual values are near .5. |
| Wind | 0 to 1 | How fast and how slanted everything goes. |
| Wind direction | 0 to 360 degrees | Where it blows to. |
| Keep the board clear | 0 to 1 | How much it thins over the board, for the puzzle to stay easy to read. |

Weather belongs to the world and not to the screen. Its particles have places
in the level and are hidden by what is in front of them, the ground they land
on is measured from above each frame, and its air is marched through a noise
volume, in the sun's shadows. The view from above shows none of it. In the
overworld a screen's weather dies down in the first half of a walk to the next
screen, and the next one's rises in the second.

How each kind looks is a row in `weatherLook` (`WeatherLook.cpp`): its air, its
color, its surfaces and its particles. A new kind also needs its name and usual
values in `BoardWeather.hpp`, at the end of the enum, and a Maker label.

## Level types

A level is **Floating** or **Grounded**, chosen for each puzzle and each
overworld screen under **Level > Level type** in the Maker. It is part of
the level's file (`@level {"type":"grounded"}`; a Floating level with woodland
islands says nothing) and one undo step.

A Floating level is the island in the sky: everything above. A Grounded
level has no sky. Nothing behind its tiles is drawn but one flat colour,
magenta, so that a hole in the scenery is plain to see; the background is
the author's to build from tiles and mesh decorations. The cloud sky, the
background islands and their mist sheets, the island mist and its light
shafts, the cloud light and the island shadow are all the sky's and are
not run for it. The level's lighting mood, its fog and atmosphere on the
tiles, ambient occlusion, outlines and bloom work as before, and the fog
and atmosphere leave the uncovered pixels alone, so the magenta stays the
magenta in every mood. The colour is `config::groundedBackgroundColor` in
`LevelBackground.hpp`, kept under the brightness at which bloom begins.

The overworld follows the screen the player is on, as it does for
lighting: stepping from a Floating screen to a Grounded one changes the
background at that step.

## Bloom

Bloom has two scales. A tight core, a few pixels wide, keeps a highlight
crisp. A wide skirt around it, some twenty pixels wide, is what reads as
glow. Only light brighter than ordinary white blooms, so the board itself
stays as it is and the glow gathers on goal plates, energy, flames and
sunlit cloud.

Bloom has no switch of its own; the game always draws it and thumbnails
never do. Its values are tunables in
[`BloomConfig.hpp`](../src/engine/render/BloomConfig.hpp), under
**Tuning > Bloom**.

| Control | Effect | Default |
| --- | --- | --- |
| Threshold, Soft Knee | How bright a pixel must be to bloom, and how gradually it starts. | 1.0, 0.5 |
| Intensity | Strength of the core. | 0.18 |
| Wide Intensity | Strength of the skirt. Zero turns it off and saves its two passes. | 0.45 |
| Wide Spread | How far the skirt reaches, about seven pixels of width for every unit. Much above three, a bright point starts to break into dots. | 3.0 |

The skirt's width is in pixels, so it looks narrower on a larger display.

## Shader behavior and neutral settings

Set **Diffuse Softness = 0**, **Normal Detail = 1**, and **Roughness Floor = 0**
to recover neutral surface shading. Lighting colors and intensities remain
separate choices. Standalone frames default to these neutral surface values.

The diffuse response is continuous, without cel bands. For a positive
normal/light dot product `ndl`, the shader evaluates:

```glsl
float response = 1.0 - 0.5 * softness;
float diffuse = ndl / (ndl * (1.0 - response) + response);
```

Zero softness returns `ndl`. Back-facing surfaces receive no direct light.
Material metallic values and GGX specular shading remain in use; the
roughness control only raises the minimum roughness.

The surface changes add no render passes and preserve the source assets,
linear HDR lighting, sRGB texture/output handling, tonemapping, and UI
rendering. The mist adds one reduced-resolution pass and one composite. Mesh
silhouettes, proportions, bevels, texture painting, and scene composition
still determine much of the style. Shader tuning can unify color and soften
surface response, while more expressive shapes and authored texture detail
require asset work.
