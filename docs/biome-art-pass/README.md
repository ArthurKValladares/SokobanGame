# Biome art pass

## In the game

[Compare 16 campaign levels](../../out/biome-production/review/index.html) · [Inspect the scenery and underwater props](../../out/biome-production/review/props/index.html) · [Wall measurements](../../out/biome-production/review/joins.txt)

The production assets cover all 936 additions in the [original audit](inventory/models.csv). The campaign, ground layer paintings, placement masks and ground height data stay unchanged. The game uses its existing model IDs and paths. The galleries use local files under `out/` and are available on the machine that made the captures.

| Models | Production treatment |
| ---: | --- |
| 256 walls | Nine wall kits with painted tops and faces. Sandstone shoulders meet at turns. Adobe, hedge and palisade joins share profiles across rotations. The masonry retains its individual joints. |
| 40 fences and 192 land decorations | Timber, willow, rope, metal, stone, foliage, sand and snow use the [biome materials](../../assets/custom/pbr/biome/). Cut ends, tip colors and wind weights follow the original models. |
| 168 scenery props and 72 underwater pieces | The hoodoo and basalt steps share all three maps with their matching walls. The other 238 props use two painted atlases with matching normals, ORM and emissive maps. |
| 208 island parts | Blender samples the terrain palette into vertex colors for the close and far models. Their shader uses no texture slots. |

Built-in ImageGen supplied the [land and fence sheet](../../assets/custom/source/biome/details.png) ([prompt and references](../../assets/custom/source/biome/details.json)) and [prop sheet](../../assets/custom/source/biome/props.png) ([prompt and references](../../assets/custom/source/biome/props.json)). The three approved wall albedos live alongside their companion maps in the production biome folder. The [initial wall prompts](trials/prompts.json) and [sandstone edge layout](trials/pack-sandstone.ps1) document their origin.

### Ground and cliff walls

[Compare the current pass in the game](../../out/ground-gouache/review/index.html) · [Tint grid](../../out/ground-gouache/review/tints.png) · [Material checks](../../out/ground-gouache/review/materials.txt) · [Third pass](../../out/ground-clarity/review/index.html) · [Second pass](../../out/ground-refine/review/index.html) · [GPU seam checks](../../out/ground-refine/review/geometry.txt) · [First pass](../../out/ground-art-pass/review/index.html)

Ground and cliff cells share the same four sets. Ledges follows horizontal beds, Crags picks out vertical facets, Boulders highlights the worn upper edges of individual stones, and Earth mixes soft soil bands with lighter embedded pebbles. The Classic meshes and the paintings on top of each board have separate materials.

The [bake](../../tools/make_ground_bodies.py) reads brightness and warm and cool accents from the [gouache sheet made with ImageGen](../../assets/custom/source/biome/ground_body_gouache.png) ([prompt and references](../../assets/custom/source/biome/ground_body_gouache.json)). Each rock has a stable paint offset, brightness and color. The stones in Earth borrow angled limestone strokes from Boulders while the soil retains its horizontal grain. A wrapping filter removes broad color casts before the bake balances the three channel means at 0.60 in linear light. This keeps the board tint consistent without introducing abrupt changes at tile boundaries.

The fourth pass layers a faint offset copy of each painted swatch into the main strokes and filters out fine grain. The paint affects color, normal relief and roughness. Separate masks keep the narrow joints crisp. All four height maps match the third pass. Use **Compare with** to put either the simplified third pass or the more detailed second pass on the left of the viewer.

The third pass keeps the second pass’s displacement maps. The bake traces narrow cracks along the bed and stone boundaries and uses the same lines for dark pigment, normal bevels and ambient occlusion. Ledges uses five repeats of the painted panel across four tiles to keep the accents short. The comparison opens on Frost Ledges. Select **Paint sheet** to compare individual swatches or the puzzle number to see a campaign level.

The height maps shape the 24 × 24 grid. Red controls displacement, green shapes the paint edge and underside, and blue identifies embedded stones. The second pass smooths red over about half a grid step and rounds the hanging underside more than the upper edge. The stone mask and grid resolution stay unchanged. Normals retain a slightly sharper bevel than the geometry. The same strokes drive normal relief and packed ORM with occlusion in red, roughness in green and zero metal in blue.

Each set repeats every four tiles along the wall and two layers vertically. The [shader](../../shaders/include/GroundBody.glsl) samples the sum of the board coordinates so both faces of a corner agree. A cliff tapers to the exact displacement of the layer below. Where ground and cliff of the same material stack, the darker cliff shading blends at the join. Each cell keeps its own tint.

For just these sets, run `python -B tools/make_ground_bodies.py` to bake the textures and Maker thumbnails. Use `--only ledges` to work on one set or `--check` to compare a fresh bake against the shipped assets. Run `python -B tests/test_ground_bodies.py` to check wrapping, color, normals and ORM. Rebuild the game to stage the new textures and shaders.

### Rebuild and check

Run from the project root with NumPy and Pillow. The scoped bake rebuilds the 488 wall, fence and decoration GLBs. A regular PBR bake also applies these rules. Rebuild the game after editing the inputs to refresh its staged files.

```powershell
python -B tools/make_pbr_art_pass.py --biomes-only
python -B tools/paint_scenery_atlas.py
python -B tools/paint_underwater_atlas.py
python -B tools/make_ground_bodies.py
python -B tools/check_pbr_art_pass.py
python -B tools/check_biome_walls.py
python -B docs/biome-art-pass/trials/verify_joins.py assets/custom/pbr/models
cmake --build out/dev --target sokoban
```

When re-exporting meshes in Blender, [the scenery exporter](../../tools/make_scenery_models.py) applies the two special wall projections after export. The [woodland generator](../../tools/make_background_islands.py) and [biome generator](../../tools/make_background_island_biomes.py) bake the island colors at export time. Run the latter once per biome, for example `blender --background --factory-startup --python tools/make_background_island_biomes.py -- snow`.

## Original study

**Start with [the comparison sheet](comparison.png)** to see each painted ground reference alongside the original and trial models. The [audit](inventory/README.md) covers the full expansion. The [visual catalogue](catalog/README.md) shows 225 original assets, including every new free-standing scenery prop.

**In-game follow-up** · [Open the local screenshot comparison](../../out/biome-playtest/review/index.html) or [rebuild the Vulkan playtest](#in-game-playtest). The gallery covers seven campaign puzzles and four additional close-ups. Generated screenshots live under the ignored `out/` directory.

![Three painted ground references alongside the original and revised sandstone, snow and basalt models](comparison.png)

## What changed

Each pair uses two copies of the same scene with the same lighting, camera, scale and ground. The originals come from the game manifest at `5d5c7f3c`. The trials use six separate GLBs in [trials](trials/). The ground, cacti, firs and charred tree stay unchanged so you can judge how the new materials sit alongside existing art.

| Study | Full-size views | Revised assets | Ground reference |
| --- | --- | --- | --- |
| Desert and canyon | [Before](renders/sandstone_before.png) · [After](renders/sandstone_after.png) | [Sandstone wall](trials/SandstoneWall01.glb) · [Canyon hoodoo](trials/SceneryCanyonHoodoo.glb) | [Red sandstone](../../assets/custom/textures/ground_rock_red_sandstone.png) on a [desert sand](../../assets/custom/textures/ground_sand_desert_dunes.png) floor |
| Snow | [Before](renders/snow_before.png) · [After](renders/snow_after.png) | [Packed snow wall](trials/PackedSnowWall01.glb) · [Snow drift](trials/TileDecorationSnowDriftEdge01.glb) | [Soft snow](../../assets/custom/textures/ground_snow_soft.png) |
| Volcanic | [Before](renders/basalt_before.png) · [After](renders/basalt_after.png) | [Basalt wall](trials/BasaltWall15_01.glb) · [Basalt steps](trials/SceneryVolcanicBasaltSteps.glb) | [Dark basalt](../../assets/custom/textures/ground_rock_dark_basalt.png) |

**Sandstone is the strongest candidate to carry forward.** The old wall has fine, pale bands and a grainy cap. The hoodoo has dark rings around each rock. Broad ochre layers now run through both pieces, and only the crown of the hoodoo takes the lighter cap texture. A few hairline cracks and a lodged chip connect the wall to the floor art. The in-game version also fits the edges together at turns.

**Snow needed a change in finish.** The original wall and drift both use the shared paper profile. Their roughness now follows the snow field, with fresh white tops and powder-blue faces. The drift uses a continuous projection across its slope. The lower courses read most clearly on puzzle 7. The gate light still washes out some of the blue on puzzle 12.

**Basalt needed clearer steps.** The wall was nearly black beside the field, while the separate steps had tan tops. The two models now share violet charcoal faces, small iron-colored inclusions and a lighter cut surface. Each column samples a different part of the painted crown. The higher value on those top planes helps separate the steps at a distance.

## Material measurements

These estimates weight samples by triangle area, including hidden surfaces. See the [inventory method](inventory/README.md#scope-and-measurements). Color values are sRGB before lighting. Roughness ranges from 0 to 1.

| Asset | Original mean | Trial mean | Original roughness | Trial roughness | Reference roughness |
| --- | --- | --- | ---: | ---: | ---: |
| Sandstone wall | `#E4CAB3` | `#DB865B` | 0.919 | 0.864 | 0.865 |
| Canyon hoodoo | `#BC613C` | `#D98459` | 0.927 | 0.864 | 0.865 |
| Packed snow wall | `#CDDCF0` | `#D0E0F6` | 0.700 | 0.803 | 0.805 |
| Snow drift | `#CAD6EC` | `#CADDF6` | 0.600 | 0.802 | 0.805 |
| Basalt wall | `#3A3D41` | `#4F4952` | 0.800 | 0.866 | 0.865 |
| Basalt steps | `#483E3F` | `#4F4A53` | 0.872 | 0.866 | 0.865 |

## Priorities from the original audit

The [model list](inventory/models.csv) tracks 936 additions, 132 earlier IDs with new paths and 302 with unchanged registrations. The [terrain list](inventory/terrain.csv) separates surfaces from paint masks. The [swatch list](inventory/swatches.csv) identifies models that would inherit a shared texture change.

1. **Keep the wall materials separate during production export.** Preserve the exposed-side masks and repeat the join checks below after exporting. A single roughness or normal edit to the common stone cell would affect 206 models.
2. **Prioritize fences and common land details.** The five new fence sets account for 940 campaign placements, including 305 log rails. Reduce wood grain at gameplay scale and keep pale cut ends. For scree, tufts and drifts, keep the existing silhouettes and the wind weights on vegetation. Give the rockier pieces a broad painted surface where the current narrow palette cannot carry a brush stroke.
3. **Review scenery and underwater props by shared swatch.** Start with rock, snow and bark. Preview in groups before changing whole atlases. Keep emissive surfaces and the color ramp from root to tip intact. Test water-bed pieces through water.
4. **Treat distant islands separately.** They use vertex paint and shader detail. Judge their color grouping and silhouettes at gameplay distance. The four new ground bodies use packed height information and board tint. Their neutral albedos need evaluation with those effects active.

## Trial files and verification

Keep the PNGs beside the GLBs. Each pair shares one material with two equal square regions for faces and tops. The resulting atlases are 1774 × 887. Built-in ImageGen repainted the extracted wall colors against the ground references. The [prompt set](trials/prompts.json) includes the second pass that lightened the basalt tops.

| Material | sRGB color | Linear tangent normal | Linear packed ORM |
| --- | --- | --- | --- |
| Sandstone | [Albedo](trials/sandstone_albedo.png) | [Normal](trials/sandstone_normal.png) | [ORM](trials/sandstone_orm.png) |
| Snow | [Albedo](trials/snow_albedo.png) | [Normal](trials/snow_normal.png) | [ORM](trials/snow_orm.png) |
| Basalt | [Albedo](trials/basalt_albedo.png) | [Normal](trials/basalt_normal.png) | [ORM](trials/basalt_orm.png) |

[The bake](trials/bake.py) uses the game's [terrain encoder](../../tools/make_terrain_layers.py) on each half independently, with reflected margins and the model tangent convention. Relief comes from local luminance variation in the new paint. ORM packs ambient occlusion in red, roughness in green and metallic in blue. All three materials are nonmetallic. One UV set now drives color and both detail maps. The bake rebuilds tangents, checks the decoded normal lengths and verifies that all 18,976 triangles retain their original positions and vertex normals.

[The render script](trials/render.py) uses Blender 5.3 Cycles. Ground samples repeat once per four tiles on a simple presentation base.

The following two sections document the historical comparison. They require the original assets from `5d5c7f3c` for the before frames. Use the production commands above for current assets. These study commands regenerate only the six sample models, companion maps and individual renders.

```powershell
python docs/biome-art-pass/trials/bake.py
blender --background --factory-startup --python-exit-code 1 -P docs/biome-art-pass/trials/render.py
```

## In-game playtest

[The playtest](trials/playtest.py) uses the existing Debug executable, shader binaries and game content tool. It stages 24 sandstone walls, 24 packed snow walls, 64 basalt walls, four snow drift edges, the hoodoo and the basalt steps, with three complete sets of albedo, normal and packed ORM maps. The trial leaves the source assets, campaign and normal saves alone.

| Campaign | What to inspect |
| --- | --- |
| [4 · Desert Noon](../../out/biome-playtest/review/desert.png) | Follow the strata across the middle of each two-tile wall. |
| [12 · Snowy Overcast](../../out/biome-playtest/review/snow.png) | Compare the snow blocks and drifts on the right with the unchanged blue ice on the left. |
| [10 · Ashfall](../../out/biome-playtest/review/basalt.png) | Look for uninterrupted groups of columns and lighter top faces. |
| [2 · Sea Mist](../../out/biome-playtest/review/junctions.png) | Inspect the gaps above the player at the two original sandstone T-junctions. |
| [7, 15, 40 · Other lighting](../../out/biome-playtest/review/lighting.png) | Compare the materials at night, in the morning and at dusk. |

Each full view uses the authored puzzle. The four detail pairs use matching copies with a closer camera. The hoodoo and basalt steps have no campaign placements, so both detail copies of puzzle 4 include the hoodoo and both detail copies of puzzle 10 include the steps. All 22 frames were captured at 1280 × 720 with 4× MSAA. The renderer loaded all requested mip levels and dropped no draws. Both builds logged the same missing Epic overlay JSON and unused shader outputs.

[The wall pass](trials/joined.py) brings the inset sandstone shoulders to the same grid at each connection and rotates the top markings by variant. [The atlas packer](trials/pack-sandstone.ps1) matches the side layers at both ends and gives the two charts separate margins. The bake regenerates sandstone normals and ORM from that atlas. The [join report](../../out/biome-playtest/review/joins.txt) compares 4,608 top and 1,600 side pairings. The compressed base color matches at levels 0–5 and differs by at most 4/255 at level 6. The initial trial in that report is the Blender material before edge fitting. The intentional 0.018-tile snow joints and 1,824 whole basalt columns are preserved.

Run from the repository root on Windows with a current `out/dev` Debug build and stage record, the project's Python environment with NumPy and Pillow, Windows PowerShell, and Vulkan validation layers. Running all variants stages about 5 GB of temporary assets in `out/biome-playtest`. The comparison page works offline alongside its PNGs.

```powershell
python -B docs/biome-art-pass/trials/playtest.py all --capture
powershell.exe -NoProfile -File docs/biome-art-pass/trials/sheets.ps1
python -B docs/biome-art-pass/trials/verify_joins.py | Out-File -Encoding utf8 out/biome-playtest/review/joins.txt
```

To play a trial puzzle with a separate save folder, change the number in this command.

```powershell
.\out\biome-playtest\after\sokoban.exe --puzzle 4 --save-directory .\out\biome-playtest\play-save
```
