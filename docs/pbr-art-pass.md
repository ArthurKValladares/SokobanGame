# Model and terrain PBR art pass

The format-2 ownership inventory in `tools/pbr_art_pass.json` covers every model
in the current manifest: the generated PBR variants and the retained models owned
by other authoring workflows, whose numbers `tools/check_pbr_art_pass.py` prints. The barbarian's held axe is
one additional generated attachment. A retained entry records its exact active
manifest path and the reason this tool must preserve it.

The October 6, 2026 pass covered an earlier 64-model inventory, with 61 generated
variants and three neutral animation reference rigs. Those historical counts and
render captures do not describe today's model ownership. Native terrain,
artist-authored models and newer mechanics have since expanded the inventory.
Original vendor meshes, procedural inputs and editable Blender sources remain
separate from generated PBR outputs.

Keep canonical `.blend` sources tracked. Blender's numbered save backups are
local recovery files and are ignored; committed revisions remain in Git history.

## Ownership and current coverage

| Model family | Registered models | Authoring owner |
| --- | ---: | --- |
| Generated PBR variants outside the biome kits | 71 | Canonical sources and surface rules in `tools/pbr_art_pass.json` and `tools/make_pbr_art_pass.py` |
| Turret, conveyor, handcar, three rails and movable ice | 7 | [Painted machinery and movable ice](#painted-machinery-and-movable-ice) |
| Elevator platform, lock plate, pistons and rotators with their moving parts | 15 | [Painted machinery and movable ice](#painted-machinery-and-movable-ice) |
| Biome walls, fences and land decorations | 560 | The `biome` rule in `tools/make_pbr_art_pass.py` calls `tools/biome_art.py` for 256 walls, 48 fences and 256 decorations |
| Free-standing scenery | 168 | `tools/make_scenery_models.py` and `tools/paint_scenery_atlas.py`. The canyon hoodoo and basalt steps use the sandstone and basalt wall maps. |
| Native modular ground | 240 | `assets/custom/source/ground_modules.blend`; normal export through `tools/sculpt_ground_shoulders.py` |
| Native cliff walls | 12 | `assets/custom/source/cliff_walls.blend`; Blender export and `tools/finalize_cliff_gltf.py` |
| Underwater decorations | 72 | `tools/make_underwater_decorations.py` (saves `assets/custom/source/underwater_decorations.blend`); shared maps from `tools/paint_underwater_atlas.py` in `assets/custom/pbr/underwater_decorations/` |
| Quarry-marble stone walls | 8 | `assets/custom/source/stone_walls.blend`; `tools/make_wall_marble_pbr.py` and `tools/finalize_wall_marble_gltf.py` |
| Energy plates and activation components | 11 | [Energy plates and controls](#energy-plates-and-controls) in the generated PBR group |
| Wardrobe, lectern, ladder and gameplay edge fence | 4 | [Painted props and characters](#painted-props-and-characters) |
| Stone | 1 | Artist-painted `assets/custom/source/chunky_boulder.blend` |
| Round Rock | 1 | Artist-painted `assets/custom/models/round_rock.glb` |
| Lorekeeper, Paladin, Thief, Druid, Ranger, Cleric and Engineer | 7 | Vendor rigs with painted finishes from `tools/paint_cast.py` |
| Force Push, Rotator and Prism pickups | 3 | Geometry and materials from `tools/make_powerup_models.py` |
| Puzzle selectors | 6 | `tools/make_puzzle_selector_models.py` |
| Beam emitters, plain and in crystal, and unpowered variants | 24 | `tools/make_beam_emitter_model.py` |
| Gem and receiver variants | 3 | `tools/make_gem_models.py` |
| Mirrors | 3 | `tools/make_mirror_models.py` |
| Crystal and Skipping Crystal | 2 | `tools/make_crystals.py` |
| Tree and its roots | 2 | `tools/make_tree_model.py` |
| Lily Pad | 1 | `tools/make_lily_pad_model.py` |
| Robot | 1 | `tools/make_robot_model.py` |
| Background islands | 208 | `tools/make_background_islands.py` (16) and `tools/make_background_island_biomes.py` (192); painted by the vertex, no PBR maps |
| Animation reference rigs | 3 | Vendor animation libraries; neutral preview materials |

The generated group includes BricksA, Knight, Witch, Bard, Barbarian,
furniture and props. Their active paths are
`custom/pbr/models/<name>.glb`. The generated axe belongs explicitly to
`Barbarian` attachment slot 0; publication preserves its node and transform.

GroundRock01 through GroundRock10 retain the native paths
`custom/models/ground_modules/ground_island_01.glb` through
`ground_island_10.glb`. They share ownership with the other 230 native ground
bodies. These names and paths participate in the renderer's native-ground
contract and must not be redirected to legacy PBR copies. The native models keep
their own geometry, UV basis, materials and texture bindings.

See the authoring instructions for [native ground](../assets/custom/source/ground_modules/README.md),
[cliff walls](../assets/custom/source/cliff_walls/README.md),
[tile decorations](../assets/custom/source/tile_decorations/README.md), and
[stone walls](../assets/custom/source/README.md). Follow those workflows when
editing retained families; the PBR atlas generator does not own their exports.

The ten earlier GroundRock generation specifications are preserved in
`legacy_models` as LegacyGroundRock01 through LegacyGroundRock10. Normal authoring
excludes them. Explicit legacy generation creates distinctly named, unregistered
`custom/pbr/models/LegacyGroundRockNN.glb` outputs; it cannot replace the active
native entries. Existing `custom/pbr/models/GroundRockNN.glb` reference artifacts
remain separate because native-ground migration audits use them as inputs.

## Painted props and characters

Run these from the repository root to rebuild the live models.

```powershell
python tools/make_wardrobe_model.py
python tools/make_lectern_model.py
python tools/make_puzzle_selector_models.py
python tools/make_ladder_model.py
python tools/make_edge_fence.py
python tools/make_powerup_models.py
```

`tools/painted_props.py` uses `custom/pbr/machinery/props_albedo.png` on UV0
and the corresponding surface normal and packed maps on UV1. The swatches
share their tangent frame. The wardrobe and lectern use the same chestnut
as the wooden machines in `fittings_*`. On the wardrobe each arch carries
one continuous grain along the bend. Its bevels share the adjoining normals
so the highlights come from the scene lighting.
The wardrobe's brass mount is centered over the carpet at 1.15 tile units.
`appendWardrobeMarker` draws the current destination rig on top in gameplay,
the editor and the thumbnail studio. The old JavaScript generator builds the
archived unpainted booth only. The A series of selector models goes directly
to the three active `PuzzleSelectorA*Detail.glb` files. The B series remains
in reserve and still goes through the general PBR generator.

The general generator runs `tools/paint_cast.py` for the skinned cast. It
preserves skeletons and UV1 surface details and fits the paint on UV0 in
the bind pose. The Paladin, Knight, Barbarian and the Barbarian's axe use
`cast_albedo.png`. The enemy and attachment share the same albedo override.
The Thief, Cleric, Druid, Witch, Bard, Ranger, Engineer and Lorekeeper use
`adventurers_albedo.png`. The Paladin and Cleric keep their original tabard
emblems. The transparent glass slots keep their own materials. See
`painted_props.json`, `cast.json` and `adventurers.json` in
`assets/custom/source/biome/` for the paint prompts.

The original 64 leaf, grass, moss and pebble meshes come from
`tools/make_tile_decorations.py` and `tools/update_tile_decorations.py`.
The eight retaining fence parts come from `tools/make_fence_models.py`.
After a geometry export run `python tools/make_pbr_art_pass.py --biomes-only`
to fit the land and timber charts, including the original sway weights.

## Energy plates and controls

Run `python tools/make_energy_plate_models.py` to rebuild the source meshes,
then `python tools/make_pbr_art_pass.py` to publish the playable models.
The pressure plate, pulse button and lever share the conveyor's painted
wood, iron and brass in `machinery/fittings_albedo.png`. Rebuild that atlas
with `python tools/machinery.py` if its swatches change. The goal lens has
its own palette.

Keep UV0 in tile coordinates on the glowing surfaces for `PlateEnergy`.
Paint the lever shaft in its local frame so the grain turns with the grip.
The Maker uses complete models. Gameplay uses a separate base and moving
part. Keep the button's iron frame inside the sloping wooden face. The
rectangular cap and its darker sides travel together by 0.024 tiles along
the face normal. Check the fit with `python tests/test_painted_devices.py`.

## Painted machinery and movable ice

The following models under `assets/custom/pbr/models` are retained by the
general PBR pass. Rebuild them from the repository root with Python, NumPy
and Pillow.

```powershell
python tools/machinery.py
python tools/make_turret_model.py
python tools/make_conveyor_model.py
python tools/make_minecart_models.py
python tools/make_movable_ice.py
python tools/make_beam_emitter_model.py
python tools/make_elevator_model.py
python tools/make_piston_models.py
python tools/make_rotator_models.py
python tools/make_lock_plate_model.py
cmake --build --preset dev-all
```

The shared atlas uses the 4 × 4 paint sheet in `assets/custom/source/biome/machinery.png`.
Keep its swatches in row order when repainting. The indices in `machinery.py`
and the tread and ice generators refer to those swatches. The wood grain
follows the length of each board. The wood profile in `make_terrain_layers.py`
controls the shallow relief for the fittings and emitter panels. The encoder
normalizes the height of each swatch separately, so reducing paint contrast
alone leaves the same bumps. The crosswise slats and
ivory arrow are on a repeating tread with its own height-derived normals.
Keep the manifest's fixed `Machinery` material first and scrolling
`ConveyorTread` second. The handcar carries the plate color on the center
lamp. Align its wheels with the rail centers at 0.32 and 0.68 of a tile.

Beam emitters share a chestnut housing. The wide back tapers toward a
convex lens on the south face. Keep the inset top free of symbols. Only
the raised rim and bezel change from brass to cut amber. The lens and
three smaller windows use the same color chart, which stops emitting light
when the board loses power. The lens pole sits 0.39 tiles forward and 0.44
above the floor, matching `BeamConfig.hpp`. Check all six colors and both
power states when changing the chart.

Use `PlateEnergy` for the linked devices in gameplay and in the Maker.
It tints the emissive materials while leaving painted timber and metal
unchanged. Only the outer gear turns on the rotator. Its twelve bare teeth
line up after each quarter turn. The wooden hub and arrow stay together.
The piston's base and contact head are rigid. Stretch only the octagonal
rod. Keep the four elevator corner inlays aligned with the empty landing.
The lock plate keeps a closed lock in both states.

Gates use `appendGateEffect` and `mirror_energy.frag.glsl`. Keep the goal
disc visible through the regular gate and the skull confined to the enemy
gate's lid. Use `ctest --preset dev -R enemy_gates_gpu` for a rendered check.

The turret has one nozzle and a transverse gas tank. The front rim and tank
straps set its depth bounds. Keep the center of the nozzle at (0.5, 1, 0.71)
in normalized game coordinates. If it moves, update the socket in
`TurretParticleEffect.cpp` and the fallback offsets in `ParticleConfig.hpp`.

Movable ice uses the `Glass` model with about 59% opacity through clear ice
and denser frost at the corners. The shader blends in a Gaussian blur of
the opaque scene. The following test renders the block over a stripe and
checks both the transmitted signal and the spread of the edge. The optional
output directory keeps the three captures for comparison.

```powershell
.\out\dev\sokoban_preview_rendering_tests.exe --ice-translucency out/art-pass/ice
```

To bake selected thumbnails, pass their tile names after the output
directory. For the existing 825-pixel icons, put `--large` before the
tile names. The default studio crop is 330 pixels. Inspect the PNGs and copy them to
`assets/custom/thumbnails` before the next staging build.

```powershell
.\out\dev\sokoban_preview_rendering_tests.exe --thumbnail-studio out/art-pass/tiles "Turret South" "Conveyor Up" "Ice" "Minecart" "Rail Corner North-East"
.\out\dev\sokoban_preview_rendering_tests.exe --thumbnail-studio out/art-pass/tiles --large "Green Crystal Beam Emitter South" "Piston Up"
```

## Map conventions

The runtime maps under `assets/custom/pbr` include the following files.

| Image | Encoding and use |
| --- | --- |
| `surface_normal.png` | Linear tangent-space normals, including flat glass/display cells |
| `surface_orm.png` | Linear R = conservative micro-cavity AO, G = roughness, B = metallic |
| `surface_emissive.png` | sRGB display color; black in all other cells |
| `machinery/{fittings,tread,ice}_{albedo,normal,orm}.png` | sRGB paint, linear tangent normals and packed linear occlusion, roughness and metallic. Ice albedo carries opacity. |
| `ground_grass_normal.png`, `ground_grass_orm.png` | Repeating linear data, aligned with grass albedo; roughness around .94 |
| `ground_rock_normal.png`, `ground_rock_orm.png` | Repeating linear data, aligned with stone slabs; roughness around .86 |
| `ground_rock_side_normal.png`, `ground_rock_side_orm.png` | Repeating linear data, aligned with sandstone walls; roughness around .88 |
| `ground_<layer>_normal.png`, `ground_<layer>_orm.png` | The twenty land and sixteen `bed_` splat layers from `tools/make_terrain_layers.py`; height estimated from the albedo; roughness .45 (ice) to .94 (grass) |

The [biome art pass](biome-art-pass/README.md) uses dedicated painted maps under
`assets/custom/pbr/biome/`. A single UV0 layout drives albedo, tangent normals
and packed ORM. The bake fits connected wall edges, expands the original
palette coordinates into paintable surfaces and regenerates tangent frames.
Use `python -B tools/make_pbr_art_pass.py --biomes-only` to update these kits.

The general atlas contains 16 surface profiles with 24-texel dilated padding per cell.
For that atlas UV0 keeps original colors and projected UV1 stays inside one material cell per
triangle. Explicit tangents match the normal map's UV basis. Vertices split at
projection and material seams. Skinning attributes, skeletons, transforms,
animation curves and triangle geometry are preserved. The conveyor's scrolling
material uses separate UV0 maps so its animation never crosses atlas cells.
LegacyGroundRock diagnostics use dedicated wall maps on UV0, with matching
tangents, and keep their UV1 atlas for diagnostics. This legacy layout is not a
requirement for retained native ground.

Stone is matte, wood has restrained grain, fabric has a woven response, leather
has soft pores, and exposed metal reflects light. Colored plastic and paint stay
dielectric. The monitor and handheld screen have masked emission; ordinary props
and clothing do not emit light.

BricksA omits the vendor color image and keeps a white base factor so its gameplay
tint remains authoritative. Stone uses the artist-authored
`custom/models/chunky_boulder.glb`, with packed terracotta-and-slate albedo and a
matte dielectric material. The embedded 1024-square PNG preserves the pixels in
`custom/source/chunky_boulder/boulder_albedo.png`; roughness is uniformly 0.92,
with metallic factor 0 and no normal, ORM, occlusion or emissive maps. Its white
draw tint, preserved aspect ratio and 0.93
tile scale keep the painted boulder inside one cell. The PBR generator retains
this asset and its editable Blender source.

Continue boulder art edits from that Blender source. `tools/make_chunky_boulder.py`
creates the initial reference shape and replaces its source and export when run.
Run it as a file inside Blender when intentionally recreating the asset; its
output paths resolve from the script's checkout, independently of the working
directory.

Cavity AO is deliberately weak and applies only to wood, leather and stone. It
is derived surface detail, not a geometry AO bake, and affects ambient lighting.
Large-scale contact uses renderer SSAO. No displacement, height rendering,
clearcoat or transmission maps are added because the model shader does not
consume them.

The terrain splat shader blends all three normal and ORM channels using the same
weights and world UVs as color, and shares Cook-Torrance GGX with the model shader.
Natural terrain is nonmetallic and matte. Ground retains its cheaper one-tap
point-shadow policy; sharing GGX does not change shadow sampling counts.

## Authoring

Python 3.11 or newer, Pillow and NumPy are required by the Python validation
workflow. Install its pinned dependencies with
`python -m pip install -r tools/requirements-python-tests.txt`. Native-family authoring
also needs the Blender workflows linked above. The game has no new runtime
dependency. Start with the read-only checks from the repository root:

```powershell
python tools/make_pbr_art_pass.py --check-only
python tools/check_pbr_art_pass.py
python tools/run_python_tests.py
python tools/validate_current_ground.py
```

`--check-only` validates complete ownership and the publication plan without
writing maps, models, inventory or manifest. The checker audits the generated
models and one generated attachment against their sources, plus the ownership,
exact manifest paths and readability of every retained model. Retained families
keep their native layouts; their own validators provide detailed geometry and
material checks. The regression suite covers ownership conflicts, dry-run safety,
generated publication and retained-asset preservation in temporary directories.
The shared runner discovers both `*Tests.py` and `test_*.py` suites, including
the ground geometry regressions. Required CI runs it and the current asset
audits on Ubuntu and Windows; `bash tools/check_ci.sh python` runs the same
Python checks locally. The current ground audit uses tracked evidence and
does not need Blender or ignored migration snapshots.

When intentionally regenerating the authored PBR outputs:

```powershell
python tools/make_terrain_pbr.py
python tools/make_pbr_art_pass.py --update-manifest
python tools/check_pbr_art_pass.py
cmake --build --preset dev-fast
.\out\dev-fast\RelWithDebInfo\sokoban.exe --bake-tile-thumbnails --save-directory out/art-pass/thumbnail-profile
```

The generator validates complete ownership before writing outputs.
`--update-manifest` publishes generated models and the explicitly owned attachment,
while retaining other manifest paths. Edit `tools/pbr_art_pass.json` to tune surface
responses, palette regions and material assignments. Canonical source paths are
independent of the generated manifest paths. Regenerate a custom source model
first, then run the PBR tool. New manifest models require an explicit ownership
entry. Generated sources that gain artist-authored PBR maps cause the tool to
stop for review rather than replace their UV basis. Restart the game after
model edits.

To opt into the unregistered legacy diagnostics:

```powershell
python tools/make_pbr_art_pass.py --check-only --include-legacy
python tools/make_pbr_art_pass.py --include-legacy
```

The second command performs normal generation and additionally writes the ten
LegacyGroundRock outputs. It does not publish those diagnostics into the manifest
or overwrite the earlier GroundRock reference files.

The atlas height source was generated with built-in ImageGen, using the complete
prompt in `tools/pbr_texture_prompt.json`, and saved as
`assets/custom/pbr/surface_height_source.png`. The generator mathematically encodes
normal vectors and ORM channels from that source. Generated files are committed
art assets; unchanged generation preserves their bytes and timestamps.

Terrain height sources were edited from the three existing albedos using built-in
ImageGen. Their complete prompts are in `tools/terrain_pbr_prompts.json`, and the
sources are `assets/custom/pbr/ground_*_height_source.png`. The terrain tool uses a
periodic-plus-smooth decomposition and wrapped derivatives to encode seamless
maps, without changing albedo or editor-painted splat weights. Height images are
authoring inputs, not displacement textures consumed by the engine.

Optional terrain maps use manifest companion names: `FooNormal` and `FooOrm`
belong to the albedo named `Foo`. Default screens, overworld regions, custom
`@groundsplat` assignments, residency planning and thumbnails use the same
resolver. Missing companion maps fall back to a neutral normal and matte
dielectric.

## Validation and visual review

`check_pbr_art_pass.py` checks generated geometry against canonical sources.
It checks triangle counts, original UV0 or the fitted biome projections, wind
and bone weights, animation data, nondegenerate detail UVs, unit orthogonal
tangents, material factors and display masks.
Sub-float-precision coincident seam slivers in the imported barbarian head are
excluded only from the UV-area check. Terrain checks cover the six linear repeat
maps and matte/nonmetallic data, and board decoration references must resolve to
registered models. The checker prints current ownership totals rather than
assuming a fixed historical model count.

`assets/custom/pbr/inventory.json` records the most recent generation report,
including source paths, retained decisions and generated triangle counts. The
config and current manifest determine current coverage; an older committed
report is not a substitute for ownership validation.

The original art pass built the optimized editor with warnings-as-errors and ran
content validation, GPU loading, six gallery captures, a matched gameplay view,
and 57 tile thumbnail bakes. Its 96-suite CTest result is historical evidence,
not a claim about the current test suite. Rerun the current checks after asset or
pipeline changes.

Local historical review outputs are under `out/art-pass/`: `before/`, `after/`,
`gallery-0/` through `gallery-5/`, and `review-model-order.json`. These outputs are
ignored by Git. Temporary gallery puzzles live in an isolated review content tree.
Terrain evidence is under `out/terrain-pass/`: a matched `overworld/` view, three
`gallery-<0..2>/` views, the eight-light `point-lights/` stress view, `preview.png`,
and `ctest-passed.log`. Those captures reported no dropped draws, poses, residency
evictions or capacity blocks; the six terrain maps added about 8 MiB of observed
GPU texture residency in that run.

## Remaining gaps and deliberate exclusions

Complete ownership does not mean every model uses the shared atlas. Retained
models keep their native maps, embedded palettes or uniform materials; the three
animation reference rigs remain neutral. Emission in the generated atlas is
limited to displays. Newly imported vendor
meshes need an explicit ownership review before joining the registered inventory.

Fallback cubes, portal aperture frames and minecart barriers still
offer opportunities for more specific material appearances. Pressure plates,
buttons, End markers and their activation components now have their own native
model workflow. Water, mirror energy, gate energy, beams, particles and UI have
dedicated procedural or unlit rendering, so model material maps would not be
consumed by those paths.

The renderer still lacks environment probes/IBL, clearcoat and transmission.
Current metals use direct lighting and approximate ambient fill; glass retains
its existing blur/refraction effect. Extra map files cannot supply those features.
