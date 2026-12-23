# Biome asset inventory

The December 17–22, 2026 additions brought **936 new model IDs** to the game, each with its own runtime GLB. The largest materials risk is the shared normal atlas. Its stone cell alone serves 184 of those new IDs, spanning four wall kits and three tile decoration styles. A change there would also reach 22 earlier models.

| File | How to use it |
| --- | --- |
| [Models](models.csv) | Filter `change` to `Added` for the 936 new assets. Search by family, model ID or puzzle. Each row includes mesh size, active maps, swatches, source and runtime paths. |
| [Terrain](terrain.csv) | Find the albedo, normal, ORM and any height map for a surface. Includes the changed paint masks, their dimensions and the boards using them. |
| [Shared swatches](swatches.csv) | Find the exact atlas row and column, how many models sample it, and which families an edit could affect. Filter the model list by the same swatch and atlas to get the individual IDs. |

## What's on the board

| New models | IDs | Campaign placements | Construction |
| --- | ---: | ---: | --- |
| Joined walls | 256 | 219 | Nine families with four variants each. The game picks the module for the exposed sides. |
| Land tile decorations | 192 | 468 | Twelve styles × four layouts × four variants. |
| Ground fences | 40 | 940 | Five styles × four sections and four matching posts. |
| Underwater tile decorations | 72 | 414 | Eighteen whole-tile styles × four variants. |
| Free-standing scenery | 168 | 0 | Twelve biome collections and a general collection, all in Maker. |
| Background islands and parts | 208 | — | Thirteen kits × sixteen components. Island placement is procedural or saved separately. |

**Fences account for 940 of the 1,822 new decoration placements.** Log rail leads with 305, followed by rope with 220, iron railing with 183, wattle with 158 and snow fence with 74. All 40 new fence models appear in the campaign. For land details the leading styles are scree (88), tufts (67) and snow drift (61). Hedge and snow cap have no direct placements yet. The other seven are flowers, reeds, dry stone, sand drift, ferns, shore and pine. Land layouts cover edge, corner, strip and end.

### Walls

| Family | GLBs | Cells | Puzzles | Albedo size | Detail profile |
| --- | ---: | ---: | --- | --- | --- |
| Adobe | 24 | 58 | 8, 30 | 1024 × 512 | paper |
| Log palisade | 24 | 31 | 6, 16 | 1024 × 512 | wood |
| Stacked slate | 24 | 26 | 39, 60 | 1024 × 512 | stone |
| Sandstone | 24 | 23 | 2, 4 | 512 × 256 | stone |
| Packed snow | 24 | 22 | 7, 12, 15 | 1024 × 512 | paper |
| Mossy ruin | 24 | 20 | 23, 24 | 1024 × 512 | stone |
| Basalt | 64 | 15 | 10, 22, 40 | 256 × 128 | stone |
| Hedge | 24 | 14 | 11, 31 | 128 × 16 | foliage |
| Ice block | 24 | 10 | 7, 12 | 1024 × 512 | glass |

The 36 new wall brush entries expand to these 256 modules. Eight kits rotate six canonical shapes (island, end, strip, corner, edge and interior). Basalt keeps its column lattice aligned by exporting all 16 masks. The number before the underscore adds the exposed sides with N = 1, E = 2, S = 4 and W = 8. Compare a standalone piece with an end and a strip before changing seams. The older Decorative Block tile registration was removed.

### Underwater and free-standing pieces

Underwater styles span plants and debris (kelp, ribbon weed, pondweed, sunken log, drowned roots, mossy boulders), reef life (branch coral, brain coral, sea fan, starfish, giant clam), objects (treasure chest, sunken jars, fallen column) and formations (ice shards, mineral terrace, lava vent, tube worms). All 18 styles have campaign placements. Ribbon weed is the most common at 93. Test lava vent emission and the 20 underwater meshes with wind attributes in motion.

| Scenery collection | IDs | Representative pieces |
| --- | ---: | --- |
| Anywhere | 11 | Anchors, rope bridge, floating lanterns, balloons |
| Autumn | 15 | Barn, maples, pumpkins, leaf piles |
| Beach | 17 | Palms, lighthouse, shipwreck ribs, jetty |
| Bog | 12 | Mangrove, glowing mushrooms, crooked lantern, witch hut |
| Canyon | 16 | Hoodoo, mesa stack, mine entrance, broken wagon |
| Desert | 13 | Adobe house, saguaro, stone face, striped tent |
| Frozen | 11 | Glacier slabs, mammoth skull, ice arch, icebound ship |
| Highland | 11 | Cairn, standing stone, bothy, wind-bent pine |
| Jungle | 11 | Bamboo, step pyramid, stone head, temple gate |
| Marble | 16 | Columns, topiary, tiered fountain, triumphal arch |
| Meadow | 12 | Oak, cottage, sunflowers, windmill |
| Snow | 11 | Igloo, snowman, firs, log cabin |
| Volcanic | 12 | Basalt columns, lava fall, steam chimneys, forge |

The free-standing set includes 45 meshes with wind attributes and 30 with emissive textures. The largest is `SceneryJungleStepPyramid` at 31,456 triangles. None of the 168 have explicit campaign placements at this snapshot, so preview them alongside a puzzle piece to judge scale.

The background set uses the same twelve named biomes plus the original island kit. Each includes three bodies, three loose rock sets, three reduced far views, six tree slots and a pond. Across 29 saved `@islands` records there are 51 placed island instances. These records do not enumerate individual component IDs.

## Ground and texture changes

The game kept all **240 modular ground meshes**. Their regular, square, bottom and bottom-square sets each have six shapes × ten variants. The 12 native cliff modules and eight quarry-marble walls also predate the expansion. New ground variety comes from surface layers, masks and the four [shader-driven bodies](../../../src/engine/GroundBody.hpp).

| Texture additions | Manifest IDs | Coverage |
| --- | ---: | --- |
| 20 land surfaces | 60 | Six grass or moss, two sands, four soil or gravel, snow, ice and six stone layers |
| 16 underwater beds | 48 | Sand, reef, vegetation, silt, gravel, clay, mineral, lava, masonry and slate |
| 4 body sets | 16 | Ledges, crags, boulders and earth. Each has a neutral albedo, normal, ORM and packed height map for continuous sides. |
| Autumn companions | 4 | Normal and ORM for the earlier grass and rock albedos |
| Paint masks | 24 | 14 land and 10 bed masks for puzzles |

All **152 new texture IDs** are accounted for. The slate wall albedo, normal and ORM changed at their original paths, as did 11 existing land masks. A mask controls blending and has no surface maps. Every new land, bed and body set appears in at least one explicit campaign ground assignment. The body maps span four tiles and two layers. Their height images encode relief, edge breakup and a stone mask, so a silhouette change must preserve all three channels.

### Where the materials diverge

The following measurements describe the original materials, before lighting. Use the differences to choose what to test. A wall still needs a distinct value and silhouette so that it reads as an obstacle.

| Sample | Mean sRGB | Luma span | Roughness | Ground reference | Mean sRGB | Luma span | Roughness |
| --- | --- | ---: | ---: | --- | --- | ---: | ---: |
| SandstoneWall01 | `#E4CAB3` | 56.7 | 0.919 | Red sandstone | `#CD764E` | 14.4 | 0.865 |
| TileDecorationSandDriftEdge01 | `#D7B780` | 29.5 | 0.940 | Desert sand | `#DCBA81` | 7.7 | 0.923 |
| PackedSnowWall01 | `#CDDCF0` | 27.0 | 0.700 | Soft snow | `#DCE6F0` | 16.3 | 0.805 |
| TileDecorationSnowDriftEdge03 | `#D3DCEF` | 40.9 | 0.600 | Soft snow | `#DCE6F0` | 16.3 | 0.805 |
| BasaltWall15_01 | `#3A3D41` | 22.1 | 0.800 | Dark basalt | `#535052` | 10.3 | 0.865 |
| SceneryVolcanicBasaltColumns | `#4A4143` | 59.9 | 0.872 | Dark basalt | `#535052` | 10.3 | 0.865 |

- **Desert** — The sand drift already has the local hue. Soften its darkest bands first. Give the pale sandstone more of the ground's red ochre, retaining lighter strata and a readable cap.
- **Snow** — Both the wall and drift are smoother than the snow field. Raise roughness and reserve strong blue accents for contact edges. Keep ice glossier to distinguish it from packed snow.
- **Basalt** — The wall is darker and cooler than the ground. Lift the top planes and warm their gray. The free-standing columns already have comparable roughness, so check the strength of the baked light-to-dark ramp before changing their gloss.

## Material ownership

- **488 generated models** comprise the new walls, land details and fences. Color uses embedded UV0 maps, including 128 × 16 palettes for all land details and 1024 × 1024 atlases for fences. UV1 carries `surface_detail_orm.png` and, on 464, `surface_normal.png`. The 24 ice block models intentionally omit the normal binding for smooth glass. The paper profile serves 101 new IDs including adobe, packed snow, snow caps and both drift types. Edit the authoring GLB or its Blender generator before regenerating through [the PBR pipeline](../../../tools/make_pbr_art_pass.py).
- **240 retained models** share two separate UV0 atlases. [Scenery](../../../tools/paint_scenery_atlas.py) uses 120 of 124 named swatches on an 8 × 16 grid. [Underwater](../../../tools/paint_underwater_atlas.py) uses all 64 on an 8 × 8 grid. Keep the root-to-crown ramps and the order of swatches intact. The scenery snow swatch touches 17 models across Snow and Frozen, while the basalt swatch touches seven Volcanic pieces.
- **208 retained background models** carry linear red and green in UV0, blue and material type in UV1. The [island shader](../../../shaders/background_island.frag.glsl) adds surface detail. These models have no bitmap material set to repaint.

Together, 704 new models bind both a normal and an ORM texture. The other 24 textured models bind ORM alone. The renderer reads linear occlusion, roughness and metallic from R, G and B. Only 480 new meshes explicitly bind occlusion. The detail atlas stores a neutral metallic multiplier of one, so check the material's metallic factor before interpreting B. A normal derived from an albedo needs a matching UV basis and tangents.

### Authoring files and previews

The [source folder](../../../assets/custom/source) gained twelve Blender files for the nine wall sets, ground fences, underwater decorations and background islands. The existing tile decoration scene was updated. Free-standing meshes come from [the scenery scripts](../../../tools/scenery). There are also 36 source terrain paintings, 13 new tile palettes, 15 island preview images and 36 new wall thumbnails. The Decorative Block thumbnail was removed.

The 256 land decoration GLBs match the RGB pixels of their 16 named source palettes. One extra file, `tile_decorations/sandstone_palette.png`, has no corresponding land decoration binding. The sandstone walls use their own embedded side and top art. Changing the spare palette would have no effect on those walls.

## Scope and measurements

Compared [manifest](../../../assets/manifest.json) IDs at `cd42a57f` (December 16, before the first island commit) and `5d5c7f3c` (December 22). The total rose from 434 to 1,370. Of 434 prior IDs, 302 retained their registrations and 132 switched paths (`Rebound`), including 64 old land details, eight fence pieces and 60 other models. The 936 additions resolve to distinct files. Across the full manifest, two older crumbling floor entries share one GLB. The complete model list keeps earlier IDs for checking shared-map impact.

The audit matched all 1,370 IDs against [PBR ownership](../../../tools/pbr_art_pass.json), checked paths, read runtime primitives and material bindings, and compared source and runtime triangle counts for all 488 new generated models. The 1,555 changed GLBs comprise 936 new runtime files, 488 separate authoring exports and 131 runtime files for earlier IDs. Swatch membership comes from indexed triangle UVs. No triangle in the three audited atlas layouts crosses a cell boundary.

- Paths in `runtime`, `source` and the terrain file start at `assets/`. A blank source reuses the runtime file. Short map names in the model list omit `custom/pbr/` or `custom/textures/`. Blank map fields mean no active texture binding. Flag columns indicate presence on at least one primitive. Triangle counts sum mesh primitives once, independent of instancing.
- Placement counts use the 39 tracked campaign boards. Decorations use exact `@decoration` IDs. New wall cells are assigned to shape variants from same-family neighbors on the same layer within each file, following [the join rules](../../../src/engine/CliffWallGeometry.hpp). These counts estimate static usage before runtime filtering. Blank placements mean outside this count. Terrain board lists use explicit `@groundsplat` references.
- Atlas rows and columns start at one, from the upper left. Model swatches are space-separated. The surface atlas covers both the standard and detail ORM variants. Their material factors vary, so its swatch rows omit roughness and metallic. The other two atlases list authored parameters.
- Material measurements cover all 728 new textured GLBs and the 47 terrain surfaces. Terrain means weight every pixel equally. Mesh estimates use three bilinear samples per triangle, weighted by local surface area, including hidden faces. `mean_rgb` averages sRGB channel values. `luma_span` is the 90th minus 10th percentile of 0.2126R + 0.7152G + 0.0722B on a 0–255 scale. It includes painted shading and different materials on a single object. `mean_roughness` includes the glTF roughness factor before renderer clamping. These are material estimates without lighting, board tint or camera occlusion.
