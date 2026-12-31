// Headless tests for the tile thumbnail bake's scene and crop.
//
// The bake renders a tile through the real frame path and screenshots it, so
// the part worth pinning down here is the part that decides *what* is on
// screen and *where* the crop lands - the rest is the game's own renderer.

#include "TestHarness.hpp"

#include "engine/ControlVisuals.hpp"
#include "engine/FrameArena.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/GateEffect.hpp"
#include "engine/PistonVisuals.hpp"
#include "engine/PhysicalAudio.hpp"
#include "engine/PlayerProfile.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/RenderFrameParts.hpp"
#include "engine/Rules.hpp"
#include "engine/RobotVisuals.hpp"
#include "engine/TileThumbnailBake.hpp"
#include "engine/TileThumbnailPaths.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/RenderAssetRequirements.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace sokoban;

const AssetManifest& testManifest(bool components = false)
{
    static constexpr std::string_view definition = R"json({
      "format": 1,
      "textures": [
        { "name": "ParticleGlow", "path": "glow.png" },
        { "name": "GroundGrass", "path": "grass.png" },
        { "name": "GroundRock", "path": "rock.png" },
        { "name": "GroundRockSide", "path": "rock_side.png" },
        { "name": "GroundSplatMap", "path": "splat.png" }
      ],
      "models": [
        { "name": "Bricks", "path": "bricks.gltf" },
        { "name": "Hero", "path": "h.glb", "geometry": "skinned", "role": "player" },
        { "name": "Lorekeeper", "path": "lorekeeper.glb", "geometry": "skinned" },
        { "name": "Knight", "path": "k.glb", "geometry": "skinned" },
        { "name": "Ladder", "path": "ladder.glb", "preserveSourceScale": true },
        { "name": "PulseButton", "path": "pulse_button.glb", "preserveSourceScale": true },
        { "name": "Piston", "path": "piston.glb", "preserveSourceScale": true },
        { "name": "PistonBase", "path": "piston_base.glb", "preserveSourceScale": true },
        { "name": "PistonRod", "path": "piston_rod.glb", "preserveSourceScale": true },
        { "name": "PistonHead", "path": "piston_head.glb", "preserveSourceScale": true },
        { "name": "PistonUp", "path": "piston_up.glb", "preserveSourceScale": true },
        { "name": "PistonUpBase", "path": "piston_up_base.glb", "preserveSourceScale": true },
        { "name": "PistonUpRod", "path": "piston_up_rod.glb", "preserveSourceScale": true },
        { "name": "PistonUpHead", "path": "piston_up_head.glb", "preserveSourceScale": true },
        { "name": "LeverOff", "path": "lever_off.glb", "preserveSourceScale": true },
        { "name": "LeverOn", "path": "lever_on.glb", "preserveSourceScale": true },
        { "name": "Thief", "path": "d.glb", "geometry": "skinned" },
        { "name": "Witch", "path": "w.glb", "geometry": "skinned" },
        { "name": "Bard", "path": "b.glb", "geometry": "skinned" },
        { "name": "Cleric", "path": "cleric.glb", "geometry": "skinned" },
        { "name": "Druid", "path": "druid.glb", "geometry": "skinned" },
        { "name": "Ranger", "path": "ranger.glb", "geometry": "skinned" },
        { "name": "Engineer", "path": "engineer.glb", "geometry": "skinned" },
        { "name": "PowerupForcePush", "path": "powerup_force_push.glb", "preserveSourceScale": true },
        { "name": "PowerupRotator", "path": "powerup_rotator.glb", "preserveSourceScale": true },
        { "name": "PowerupPrism", "path": "powerup_prism.glb", "preserveSourceScale": true },
        { "name": "Wardrobe", "path": "wardrobe.glb", "preserveSourceScale": true },
        { "name": "Robot", "path": "robot.glb", "geometry": "skinned", "preserveSourceScale": true },
        { "name": "CliffWallIslandA", "path": "cliff_a.glb", "preserveSourceScale": true },
        { "name": "CliffWallIslandB", "path": "cliff_b.glb", "preserveSourceScale": true }
      ],
      "animations": [
        { "name": "Idle", "path": "a.glb", "role": "player-idle" },
        { "name": "Move", "path": "a.glb", "role": "player-move" },
        { "name": "Push", "path": "a.glb", "role": "player-push" },
        { "name": "Death", "path": "a.glb", "role": "player-death" },
        { "name": "DeadIdle", "path": "a.glb", "role": "player-dead-idle" },
        { "name": "RobotDrive", "path": "robot.glb", "clip": 0 }
      ],
      "tiles": [
        { "tile": "Wall", "model": "Bricks" },
        { "tile": "Piston North", "model": "Piston" },
        { "tile": "Piston East", "model": "Piston" },
        { "tile": "Piston South", "model": "Piston" },
        { "tile": "Piston West", "model": "Piston" },
        { "tile": "Piston Up", "model": "PistonUp" },
        { "tile": "Force Push", "model": "PowerupForcePush" },
        { "tile": "Rotator", "model": "PowerupRotator" },
        { "tile": "Prism", "model": "PowerupPrism" },
        { "tile": "Robot North", "model": "Robot" },
        { "tile": "Robot East", "model": "Robot" },
        { "tile": "Robot South", "model": "Robot" },
        { "tile": "Robot West", "model": "Robot" },
        { "tile": "Cliff Wall", "model": "CliffWallIslandA" },
        { "tile": "Cliff Wall 02", "model": "CliffWallIslandB" },
        { "tile": "Ladder", "model": "Ladder" },
        { "tile": "Button North", "model": "PulseButton" },
        { "tile": "Button East", "model": "PulseButton" },
        { "tile": "Button South", "model": "PulseButton" },
        { "tile": "Button West", "model": "PulseButton" },
        { "tile": "Lever North", "model": "LeverOff" },
        { "tile": "Lever East", "model": "LeverOff" },
        { "tile": "Lever South", "model": "LeverOff" },
        { "tile": "Lever West", "model": "LeverOff" },
        { "tile": "Player", "model": "Hero" },
        { "tile": "Wardrobe Lorekeeper", "model": "Wardrobe" },
        { "tile": "Wardrobe Paladin", "model": "Wardrobe" },
        { "tile": "Wardrobe Knight", "model": "Wardrobe" },
        { "tile": "Wardrobe Thief", "model": "Wardrobe" },
        { "tile": "Wardrobe Witch", "model": "Wardrobe" },
        { "tile": "Wardrobe Bard", "model": "Wardrobe" },
        { "tile": "Wardrobe Cleric", "model": "Wardrobe" },
        { "tile": "Wardrobe Druid", "model": "Wardrobe" },
        { "tile": "Wardrobe Ranger", "model": "Wardrobe" },
        { "tile": "Wardrobe Engineer", "model": "Wardrobe" }
      ]
    })json";
    static const AssetManifest manifest = AssetManifest::parse(definition);
    static const AssetManifest componentManifest = [] {
        std::string json(definition);
        constexpr std::string_view modelMarker = "\"models\": [";
        json.insert(json.find(modelMarker) + modelMarker.size(), R"json(
          { "name": "LeverBase", "path": "lever_base.glb", "preserveSourceScale": true },
          { "name": "LeverHandle", "path": "lever_handle.glb", "preserveSourceScale": true },
          { "name": "PulseButtonBase", "path": "button_base.glb", "preserveSourceScale": true },
          { "name": "PulseButtonCap", "path": "button_cap.glb", "preserveSourceScale": true },
          { "name": "PressurePlate", "path": "plate.glb", "preserveSourceScale": true },
          { "name": "PressurePlateBase", "path": "plate_base.glb", "preserveSourceScale": true },
          { "name": "PressurePlatePad", "path": "plate_pad.glb", "preserveSourceScale": true },
        )json");
        constexpr std::string_view tileMarker = "\"tiles\": [";
        json.insert(json.find(tileMarker) + tileMarker.size(),
            R"json({ "tile": "Pressure", "model": "PressurePlate" },)json");
        return AssetManifest::parse(json);
    }();
    return components ? componentManifest : manifest;
}

void testAssetPathsAreUniqueAndTidy()
{
    TEST("assetPathsAreUniqueAndTidy");
    std::set<std::string> paths;
    for (const TileTypeDefinition& definition : tileTypeDefinitions()) {
        if (!tileThumbnails::shouldBake(definition.type)) {
            continue;
        }
        const std::string path = tileThumbnails::assetPathFor(definition.type);
        // Two tiles sharing a path would silently overwrite each other during
        // the bake, and the palette would show one of them twice.
        CHECK(paths.insert(path).second);
        CHECK(path.starts_with("custom/thumbnails/tile_"));
        CHECK(path.ends_with(".png"));
        // Filesystem-safe: no spaces, capitals or punctuation from the display
        // name survive into the file name.
        for (const char character : path) {
            const bool allowed = (character >= 'a' && character <= 'z') ||
                (character >= '0' && character <= '9') ||
                character == '_' || character == '/' || character == '.';
            CHECK(allowed);
        }
    }
    CHECK(paths.size() > 10);

    // Names come from the display name, so multi-word tiles read sensibly.
    CHECK(tileThumbnails::assetPathFor(TileType::ConveyorUp) ==
        "custom/thumbnails/tile_conveyor_up.png");
    // A magic mirror keeps the file a mirror always had; see TileTypes.hpp.
    CHECK(tileThumbnails::assetPathFor(TileType::MagicMirrorNorthWest) ==
        "custom/thumbnails/tile_mirror_north_west.png");
    CHECK(tileThumbnails::assetPathFor(TileType::PlainMirrorNorthWest) ==
        "custom/thumbnails/tile_plain_mirror_north_west.png");
}

void testDrawablePaletteTilesAreBaked()
{
    TEST("drawablePaletteTilesAreBaked");
    CHECK(!tileThumbnails::shouldBake(TileType::Air));
    CHECK(tileThumbnails::shouldBake(TileType::Water));
    CHECK(tileThumbnails::shouldBake(TileType::Wall));
    CHECK(tileThumbnails::shouldBake(TileType::Ground));
    CHECK(tileThumbnails::shouldBake(TileType::Player));
    CHECK(tileThumbnails::shouldBake(TileType::Rogue));
    CHECK(tileThumbnails::shouldBake(TileType::Knight));
    CHECK(tileThumbnails::shouldBake(TileType::Thief));
    CHECK(tileThumbnails::shouldBake(TileType::Witch));
    CHECK(tileThumbnails::shouldBake(TileType::Bard));
    CHECK(tileThumbnails::shouldBake(TileType::Cleric));
    CHECK(tileThumbnails::shouldBake(TileType::PowerupForcePush));
    CHECK(tileThumbnails::shouldBake(TileType::PowerupRotator));
    CHECK(tileThumbnails::shouldBake(TileType::PowerupPrism));
}

// Pass active gameplay effects to check that studio lighting is independent.
[[nodiscard]] const PresentationSettings& testSettings()
{
    static const PresentationSettings settings = [] {
        PresentationSettings value;
        value.applyTileScales(testManifest());
        value.lighting.shadowsEnabled = true;
        value.lighting.shadowOpacity = 0.6f;
        value.lighting.ambientOcclusionEnabled = true;
        value.lighting.ambientOcclusionStrength = 0.5f;
        value.lighting.atmosphereEnabled = true;
        value.lighting.atmosphereDensity = 0.05f;
        value.lighting.atmosphereMaxDistance = 20.0f;
        value.normalize();
        return value;
    }();
    return settings;
}

constexpr std::array edgeControlVariants { TileType::ButtonNorth, TileType::ButtonEast,
    TileType::ButtonSouth, TileType::ButtonWest, TileType::LeverNorth,
    TileType::LeverEast, TileType::LeverSouth, TileType::LeverWest };

void testEdgeControlsRetainAuthoredPlacementAndEnergyMaterials()
{
    TEST("edgeControlsRetainAuthoredPlacementAndEnergyMaterials");
    const auto& manifest = testManifest();
    PresentationSettings settings = testSettings();
    settings.geometry.surfaceEntityWidthDepth = 0.5f;
    settings.geometry.surfaceEntityHeight = 0.08f;
    constexpr GridPosition3 cell { 1, 1, 1 };
    constexpr std::array<Vec2, 4> buttonAnchors {
        Vec2 { 1.5f, 1.19f }, Vec2 { 1.81f, 1.5f },
        Vec2 { 1.5f, 1.81f }, Vec2 { 1.19f, 1.5f },
    };
    constexpr std::array<Vec2, 4> leverAnchors {
        Vec2 { 1.5f, 1.20f }, Vec2 { 1.80f, 1.5f },
        Vec2 { 1.5f, 1.80f }, Vec2 { 1.20f, 1.5f },
    };
    constexpr std::array<Vec2, 4> edgeTangents {
        Vec2 { 1, 0 }, Vec2 { 0, 1 }, Vec2 { -1, 0 }, Vec2 { 0, -1 },
    };
    for (std::size_t index = 0; index < edgeControlVariants.size(); ++index) {
        const TileType variant = edgeControlVariants[index];
        const bool lever = tileTypeIsLever(variant);
        const auto model = manifest.modelIdByName(
            lever ? "LeverOff" : "PulseButton");
        CHECK(!model.isCube());
        CHECK(manifest.model(model).preserveSourceScale);
        const auto button = tileVisual(variant, cell, manifest, settings);
        // Compact dimensions and the pedestal's height live in the model.
        // Scaling it like a pressure plate would move it off its authored edge.
        CHECK(button.model == model);
        CHECK(button.size == Vec2({ 1.0f, 1.0f }));
        CHECK(button.position == Vec2({ 1.0f, 1.0f }));
        CHECK(button.height == 1.0f);
        CHECK(button.modelRotationQuarterTurns == index % 4);
        CHECK(button.modelRotationOffsetRadians == 0.0f);
        // PlateEnergy tints the authored emissive face while retaining the
        // housing's neutral materials, including when its pulse is dimmed.
        CHECK(button.effect == RenderSurfaceEffect::PlateEnergy);
        const auto transform = IsoScenePreparer::modelTransformPoints(button);
        const Vec2 xAxis { transform.xPoint.x - transform.origin.x,
            transform.xPoint.y - transform.origin.y };
        const Vec2 yAxis { transform.yPoint.x - transform.origin.x,
            transform.yPoint.y - transform.origin.y };
        const float anchorY = lever ? 0.20f : 0.19f;
        const Vec2 anchor { transform.origin.x + xAxis.x * 0.5f + yAxis.x * anchorY,
            transform.origin.y + xAxis.y * 0.5f + yAxis.y * anchorY };
        const auto& anchors = lever ? leverAnchors : buttonAnchors;
        CHECK(std::abs(anchor.x - anchors[index % 4].x) < 0.0001f);
        CHECK(std::abs(anchor.y - anchors[index % 4].y) < 0.0001f);
        if (lever) {
            // The long base and handle throw run along local X, parallel to
            // the north/south edge or east/west edge after a cardinal turn.
            CHECK(xAxis == edgeTangents[index % 4]);
        } else {
            // The button's face points along local +Y toward the tile centre.
            CHECK(yAxis.x * (1.5f - anchor.x) + yAxis.y * (1.5f - anchor.y) > 0.3f);
        }
        const auto baked = tileThumbnails::buildBakeFrame(
            variant, manifest, settings).tiles.back();
        CHECK(baked.model == model);
        CHECK(baked.modelRotationQuarterTurns == index % 4);
        CHECK(baked.modelRotationOffsetRadians == 0.0f);
        CHECK(baked.size == button.size);
        CHECK(baked.height == button.height);
        CHECK(baked.effect == button.effect);
    }
    CHECK(tileThumbnails::buildBakeFrame(
        TileType::PressurePlate, manifest, settings).tiles.back().effect ==
        RenderSurfaceEffect::PlateEnergy);
    CHECK(tileThumbnails::buildBakeFrame(
        TileType::End, testManifest(), testSettings()).tiles.back().effect ==
        RenderSurfaceEffect::PlateEnergy);
    const auto lift = tileThumbnails::buildBakeFrame(TileType::Elevator, manifest, settings).tiles.back();
    CHECK(lift.effect == RenderSurfaceEffect::PlateEnergy);
    CHECK(xyz(lift.color) == Puzzle::Elevator {}.color);
    CHECK(tileThumbnails::assetPathFor(TileType::ButtonNorth) ==
        "custom/thumbnails/tile_button.png");
    CHECK(tileThumbnails::assetPathFor(TileType::ButtonEast) ==
        "custom/thumbnails/tile_button_east.png");
    CHECK(tileThumbnails::assetPathFor(TileType::ButtonSouth) ==
        "custom/thumbnails/tile_button_south.png");
    CHECK(tileThumbnails::assetPathFor(TileType::ButtonWest) ==
        "custom/thumbnails/tile_button_west.png");
    CHECK(tileThumbnails::assetPathFor(TileType::LeverNorth) ==
        "custom/thumbnails/tile_lever_north.png");
    CHECK(tileThumbnails::assetPathFor(TileType::LeverEast) ==
        "custom/thumbnails/tile_lever_east.png");
    CHECK(tileThumbnails::assetPathFor(TileType::LeverSouth) ==
        "custom/thumbnails/tile_lever_south.png");
    CHECK(tileThumbnails::assetPathFor(TileType::LeverWest) ==
        "custom/thumbnails/tile_lever_west.png");
}

void testEdgeControlsMatchAcrossGameplayEditorPreviewAndCoveredCells()
{
    TEST("edgeControlsMatchAcrossGameplayEditorPreviewAndCoveredCells");
    const auto& manifest = testManifest();
    const auto& settings = testSettings();
    constexpr GridPosition3 cell { 1, 1, 1 };
    constexpr GridPosition3 previewCell { 2, 1, 1 };
    constexpr Vec3 linkColor { 0.2f, 0.7f, 1.0f };
    const auto buttonAt = [&](const RenderFrameData& frame, GridPosition3 position, RenderModel model,
                              bool preview = false) -> const RenderFrameData::Tile* {
        const auto found = std::ranges::find_if(frame.tiles, [&](const auto& tile) {
            return tile.cell == position && tile.model == model &&
                tile.isEditorPreview == preview;
        });
        CHECK(found != frame.tiles.end());
        return found == frame.tiles.end() ? nullptr : &*found;
    };
    const auto checkGeometry = [&](const RenderFrameData::Tile* tile, TileType variant,
                                   GridPosition3 position) {
        if (tile == nullptr) {
            return;
        }
        const auto expected = tileVisual(variant, position, manifest, settings);
        CHECK(tile->size == expected.size);
        CHECK(tile->position == expected.position);
        CHECK(tile->height == expected.height);
        // Preview models lift slightly to avoid coincident surfaces; their
        // translucency is rendered through the preview flag's dither path.
        const float previewLift = tile->isEditorPreview ? 0.02f : 0.0f;
        CHECK(std::abs(tile->baseElevation - expected.baseElevation - previewLift) < 0.0001f);
        CHECK(tile->modelRotationQuarterTurns == expected.modelRotationQuarterTurns);
        CHECK(tile->modelRotationOffsetRadians == 0.0f);
        if (tileTypeIsLever(variant)) {
            constexpr std::array<Vec2, 4> edgeTangents {
                Vec2 { 1, 0 }, Vec2 { 0, 1 }, Vec2 { -1, 0 }, Vec2 { 0, -1 },
            };
            const auto transform = IsoScenePreparer::modelTransformPoints(*tile);
            CHECK(Vec2({ transform.xPoint.x - transform.origin.x,
                      transform.xPoint.y - transform.origin.y }) ==
                edgeTangents[tileTypeQuarterTurns(variant).value_or(0)]);
        }
        CHECK(tile->effect == RenderSurfaceEffect::PlateEnergy);
    };
    for (const TileType variant : edgeControlVariants) {
        const bool lever = tileTypeIsLever(variant);
        const auto offModel = manifest.modelForTile(variant);
        PuzzleEditor editor;
        editor.newDocument(4, 3, false);
        editor.setActiveLinkColor(linkColor);
        CHECK(editor.setCell(cell, variant));
        CHECK(editor.setCell({ 3, 1, 1 }, TileType::Gate));
        const auto edited = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = settings,
        });
        const auto editorButton = buttonAt(edited, cell, offModel);
        checkGeometry(editorButton, variant, cell);
        if (editorButton != nullptr) {
            CHECK(editorButton->color == Vec4({ linkColor.x, linkColor.y, linkColor.z, 1.0f }));
        }
        const auto preview = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = settings,
            .hoverCell = previewCell, .editorPreviewTile = variant,
        });
        const auto ghost = buttonAt(preview, previewCell, offModel, true);
        checkGeometry(ghost, variant, previewCell);
        if (ghost != nullptr) {
            CHECK(ghost->color == tileColor(variant));
            CHECK(ghost->isEditorPreview && !ghost->pickOnly);
        }
        if (lever) {
            const auto assignedPreview = RenderFrameBuilder::buildEditor({
                .manifest = manifest, .editor = editor, .settings = settings,
                .hoverCell = cell, .editorPreviewTile = variant,
            });
            const auto assignedGhost = buttonAt(assignedPreview, cell, offModel, true);
            checkGeometry(assignedGhost, variant, cell);
            if (assignedGhost != nullptr) {
                CHECK(assignedGhost->color ==
                    Vec4({ linkColor.x, linkColor.y, linkColor.z, 1.0f }));
            }
        }
        for (const bool covered : { false, true }) {
            if (covered) {
                CHECK(editor.setCell(cell, TileType::Rock));
                CHECK(editor.documentPlateAt(cell) == variant);
                const auto coveredEditor = RenderFrameBuilder::buildEditor({
                    .manifest = manifest, .editor = editor, .settings = settings,
                });
                const auto coveredButton = buttonAt(coveredEditor, cell, offModel);
                checkGeometry(coveredButton, variant, cell);
                CHECK(coveredButton != nullptr && !coveredButton->pickable);
            }
            const auto puzzle = editor.documentToPuzzle();
            if (lever) {
                const auto required = renderAssetRequirementsForPuzzle(puzzle, manifest);
                CHECK(required.contains(offModel));
                CHECK(required.contains(manifest.modelIdByName("LeverOn")));
            }
            auto state = rules::initialState(puzzle);
            GameplayPresentation presentation;
            presentation.resetEntities(state);
            for (const bool pulsing : { false, true }) {
                auto& active = lever ? state.activeLevers : state.activeButtons;
                active = pulsing ? std::vector<GridPosition3> { cell }
                                 : std::vector<GridPosition3> {};
                const auto gameplay = RenderFrameBuilder::buildGameplay({
                    .manifest = manifest, .puzzle = puzzle, .state = state,
                    .projectedState = state, .presentation = presentation,
                    .settings = settings,
                });
                const auto expectedModel = lever && pulsing
                    ? manifest.modelIdByName("LeverOn") : offModel;
                const auto gameplayButton = buttonAt(gameplay, cell, expectedModel);
                checkGeometry(gameplayButton, variant, cell);
                if (gameplayButton != nullptr) {
                    const float strength = pulsing ? 1.0f : 0.42f;
                    CHECK(std::abs(gameplayButton->color.x - linkColor.x * strength) < 0.001f);
                    CHECK(std::abs(gameplayButton->color.y - linkColor.y * strength) < 0.001f);
                    CHECK(std::abs(gameplayButton->color.z - linkColor.z * strength) < 0.001f);
                }
            }
        }
    }
}

void testRigidControlComponentsFollowPresentation()
{
    TEST("rigidControlComponentsFollowPresentation");
    const auto& manifest = testManifest(true);
    const auto& settings = testSettings();
    constexpr GridPosition3 cell { 1, 1, 1 };
    constexpr Vec3 linkColor { 0.2f, 0.7f, 1.0f };
    constexpr std::array variants { TileType::ButtonNorth, TileType::ButtonEast,
        TileType::ButtonSouth, TileType::ButtonWest, TileType::LeverNorth,
        TileType::LeverEast, TileType::LeverSouth, TileType::LeverWest,
        TileType::PressurePlate };
    const auto worldPoint = [](const RenderFrameData::Tile& tile, Vec3 source) {
        const auto transform = IsoScenePreparer::modelTransformPoints(tile);
        return add(transform.origin,
            add(add(multiply(subtract(transform.xPoint, transform.origin), source.x),
                    multiply(subtract(transform.yPoint, transform.origin), source.y)),
                multiply(subtract(transform.zPoint, transform.origin), source.z)));
    };
    const auto nearPoint = [](Vec3 actual, Vec3 expected) {
        CHECK(std::abs(actual.x - expected.x) < 0.00002f);
        CHECK(std::abs(actual.y - expected.y) < 0.00002f);
        CHECK(std::abs(actual.z - expected.z) < 0.00002f);
    };
    FrameArena arena("control component tests", renderFrameArenaBytes());
    for (const auto variant : variants) {
        for (const bool covered : { false, true }) {
            PuzzleEditor editor;
            editor.newDocument(3, 3, false);
            editor.setActiveLinkColor(linkColor);
            CHECK(editor.setCell(cell, variant));
            CHECK(editor.setCell({ 2, 1, 1 }, TileType::Gate));
            if (covered) CHECK(editor.setCell(cell, TileType::Rock));
            const auto puzzle = editor.documentToPuzzle();
            CHECK(puzzle.pressurePlateLinkColor(cell) == std::optional(linkColor));
            const std::array<std::string_view, 2> names = tileTypeIsLever(variant)
                ? std::array<std::string_view, 2> { "LeverBase", "LeverHandle" }
                : tileTypeIsButton(variant)
                ? std::array<std::string_view, 2> { "PulseButtonBase", "PulseButtonCap" }
                : std::array<std::string_view, 2> { "PressurePlateBase", "PressurePlatePad" };
            const ControlModelParts parts {
                manifest.modelIdByName(names[0]), manifest.modelIdByName(names[1]),
            };
            const auto required = renderAssetRequirementsForPuzzle(puzzle, manifest);
            CHECK(required.contains(manifest.modelForTile(variant)));
            CHECK(required.contains(parts.base) && required.contains(parts.moving));

            auto state = rules::initialState(puzzle);
            if (tileTypeIsLever(variant)) state.activeLevers = { cell };
            else if (tileTypeIsButton(variant)) state.activeButtons = { cell };
            else if (!covered) state.players.front().cell = cell;
            GameplayPresentation presentation;
            presentation.resetEntities(state);
            GameplaySession::Action action {
                .before = state, .after = state, .durationSeconds = 1.0f,
                .presentation = { .durationSeconds = 1.0f,
                    .controls = { { .cell = cell, .from = 0.0f, .to = 1.0f,
                        .startSeconds = 0.0f, .durationSeconds = 1.0f } } },
            };
            presentation.beginAction(action, state);
            const auto rest = tileVisual(variant, cell, manifest, settings);
            const auto buildFrame = [&] {
                return RenderFrameBuilder::buildGameplay({
                    .manifest = manifest, .puzzle = puzzle, .state = state,
                    .projectedState = state, .presentation = presentation, .settings = settings,
                });
            };
            const auto findPart = [&](const RenderFrameData& frame, RenderModel model) {
                return std::ranges::find_if(frame.tiles, [&](const auto& tile) {
                    return tile.cell == cell && tile.model == model;
                });
            };
            for (const float value : { 0.0f, 0.5f, 1.0f }) {
                presentation.seekAction(action, value);
                const auto frame = buildFrame();
                const auto base = findPart(frame, parts.base);
                const auto moving = findPart(frame, parts.moving);
                CHECK(base != frame.tiles.end() && moving != frame.tiles.end());
                if (base == frame.tiles.end() || moving == frame.tiles.end()) continue;
                CHECK(!base->modelTransform.has_value() && moving->modelTransform.has_value());
                CHECK(base->position == rest.position && base->size == rest.size);
                CHECK(base->height == rest.height && base->baseElevation == rest.baseElevation);
                CHECK(base->modelRotationQuarterTurns == rest.modelRotationQuarterTurns);
                CHECK(base->pickable == rest.pickable && !moving->pickable);
                CHECK(base->affectsCameraFit && !moving->affectsCameraFit);
                CHECK(base->color == moving->color);
                CHECK(base->color == Vec4({ linkColor.x, linkColor.y, linkColor.z, 1.0f }));
                CHECK(base->effect == RenderSurfaceEffect::PlateEnergy &&
                    moving->effect == RenderSurfaceEffect::PlateEnergy);
                CHECK(findPart(frame, manifest.modelForTile(variant)) == frame.tiles.end());

                Vec3 source { 0.5f, 0.5f, 0.73f };
                Vec3 posed = source;
                if (tileTypeIsLever(variant)) {
                    constexpr Vec3 hinge { 0.5f, 0.20f, 0.135f };
                    source = { 0.5f - 0.835f * std::sin(20.0f * halfPi / 90.0f), 0.20f,
                        0.135f + 0.835f * std::cos(20.0f * halfPi / 90.0f) };
                    posed = add(hinge, rotateEulerXyz(subtract(source, hinge),
                        { 0.0f, value * 40.0f * halfPi / 90.0f, 0.0f }));
                    nearPoint(worldPoint(*moving, hinge), worldPoint(rest, hinge));
                } else if (tileTypeIsButton(variant)) {
                    source = { 0.5f, 0.2289914f, 0.60f };
                    posed = add(source, { 0.0f, -0.01697056275f * value,
                        -0.01697056275f * value });
                } else {
                    posed.z -= 0.30f * value;
                }
                nearPoint(worldPoint(*moving, source), worldPoint(rest, posed));

                PreparedRenderScene scene;
                IsoScenePreparer preparer;
                preparer.prepare(frame, { 800.0f, 600.0f }, scene);
                CHECK(std::ranges::find(scene.shadowModelIndices,
                    static_cast<std::size_t>(base - frame.tiles.begin())) != scene.shadowModelIndices.end());
                CHECK(std::ranges::find(scene.shadowModelIndices,
                    static_cast<std::size_t>(moving - frame.tiles.begin())) != scene.shadowModelIndices.end());
                CHECK(scene.renderables[base - frame.tiles.begin()].identity !=
                    scene.renderables[moving - frame.tiles.begin()].identity);
                const auto actualShadow = IsoScenePreparer::projectShadowPoint(
                    scene.shadowLayout, worldPoint(*moving, source));
                const auto expectedShadow = IsoScenePreparer::projectShadowPoint(
                    scene.shadowLayout, worldPoint(rest, posed));
                nearPoint({ actualShadow.x, actualShadow.y, actualShadow.z },
                    { expectedShadow.x, expectedShadow.y, expectedShadow.z });

                arena.reset();
                const auto arenaFrame = RenderFrameBuilder::buildGameplay({
                    .manifest = manifest, .puzzle = puzzle, .state = state,
                    .projectedState = state, .presentation = presentation, .settings = settings,
                }, arena);
                CHECK(frame.tiles.size() == arenaFrame.tiles.size() &&
                    std::equal(frame.tiles.begin(), frame.tiles.end(), arenaFrame.tiles.begin()));
            }
            presentation.finishAction(state);
            const auto settled = buildFrame();
            const auto moving = findPart(settled, parts.moving);
            CHECK(moving != settled.tiles.end());
            if (moving != settled.tiles.end()) {
                // Button pulse lifetime does not hold its cap down; occupied
                // pads and latched levers retain their settled mechanical pose.
                if (tileTypeIsButton(variant)) {
                    nearPoint(worldPoint(*moving, { 0.5f, 0.2289914f, 0.60f }),
                        worldPoint(rest, { 0.5f, 0.2289914f, 0.60f }));
                } else if (variant == TileType::PressurePlate) {
                    nearPoint(worldPoint(*moving, { 0.5f, 0.5f, 0.73f }),
                        worldPoint(rest, { 0.5f, 0.5f, 0.43f }));
                } else {
                    CHECK(std::abs(moving->modelTransform->rotationRadians.y -
                        40.0f * halfPi / 90.0f) < 0.00001f);
                }
            }
        }
    }
}

void testLeversClickOnceInEitherDirectionAndStaySilentWhileLatched()
{
    TEST("leversClickOnceInEitherDirectionAndStaySilentWhileLatched");
    for (const auto variant : { TileType::LeverNorth, TileType::LeverEast,
             TileType::LeverSouth, TileType::LeverWest }) {
        PuzzleEditor editor;
        editor.newDocument(3, 3, false);
        constexpr GridPosition3 cell { 1, 1, 1 };
        CHECK(editor.setCell(cell, variant));
        const auto puzzle = editor.documentToPuzzle();
        const auto off = rules::initialState(puzzle);
        auto on = off;
        on.activeLevers = { cell };
        GameplayPresentation presentation;
        presentation.resetEntities(off);
        const auto soundCues = [&](const GameState& before, const GameState& after,
                                   bool reversed = false) {
            const GameplaySession::Action action {
                .before = before, .after = after, .reversed = reversed,
            };
            return presentation.buildActionSoundCues(
                puzzle, action, actionLegs(&puzzle, action, {}, 0.1f), {});
        };
        for (const auto& [cues, expected] : {
                 std::pair { soundCues(off, on), GameplaySound::LeverOn },
                 std::pair { soundCues(on, off), GameplaySound::LeverOff } }) {
            CHECK(cues.size() == 1);
            if (!cues.empty()) {
                CHECK(cues.front().sound == expected);
                CHECK(cues.front().triggerSeconds == 0.0f);
                CHECK(cues.front().source.position == Vec3({ 1, 1, 1 }));
                CHECK(cues.front().source.material == SoundMaterial::Metal);
                CHECK(!cues.front().source.entity);
            }
        }
        CHECK(soundCues(on, on).empty());
        CHECK(soundCues(off, off).empty());
        CHECK(soundCues(on, off, true).empty());
    }
}

void testBakeFrameContainsOnlyTheSubject()
{
    TEST("bakeFrameContainsOnlyTheSubject");
    for (const TileTypeDefinition& definition : tileTypeDefinitions()) {
        if (!tileThumbnails::shouldBake(definition.type)) {
            continue;
        }
        const RenderFrameData frame = tileThumbnails::buildBakeFrame(
            definition.type, testManifest(), testSettings());
        CHECK(frame.viewMode == RenderViewMode::Isometric3D);

        const bool water = tileTypeIsWater(definition.type);
        const std::size_t expected = water ? 0
            : tileTypeIsGate(definition.type) ? config::gateEnergyTileCount
            : definition.type == TileType::MinecartGate ? 5
            : tileTypeIsWardrobe(definition.type) ? 2 : 1;
        CHECK(frame.tiles.size() == expected);
        CHECK(frame.waterSurfaces.size() == (water ? 1U : 0U));

        for (const RenderFrameData::Tile& tile : frame.tiles) {
            CHECK(!tile.showGrid);
            CHECK(!tile.isEditorPreview);
        }
        if (tileTypeIsPortal(definition.type)) {
            CHECK(std::ranges::count(frame.isoFaces, RenderSurfaceEffect::PortalEnergy,
                &RenderFrameData::IsoFace::effect) == 1);
            CHECK(std::ranges::count(frame.isoFaces, RenderSurfaceEffect::PortalBeam,
                &RenderFrameData::IsoFace::effect) == 12);
            CHECK(frame.isoFaces.size() == 13);
        } else if (definition.type != TileType::MinecartGate) {
            CHECK(frame.isoFaces.empty());
        }

        if (tileTypeIsGate(definition.type)) {
            // A gate is a composite effect, not one model at the cell centre.
            continue;
        }
        if (definition.type == TileType::MinecartGate) {
            CHECK(frame.isoFaces.size() == 36);
            CHECK(std::ranges::count_if(frame.tiles, [](const auto& tile) {
                return !tile.pickOnly && tile.height > 0.0f;
            }) == 4);
            const auto proxy = std::ranges::find_if(frame.tiles, [](const auto& tile) {
                return tile.interactionOutlineOnly;
            });
            CHECK(proxy != frame.tiles.end());
            CHECK(std::ranges::count_if(frame.tiles, [](const auto& tile) {
                return tile.interactionOutlineOnly;
            }) == 1);
            if (proxy != frame.tiles.end()) {
                CHECK(proxy->pickOnly);
                CHECK(!proxy->pickable);
                CHECK(!proxy->affectsCameraFit);
                CHECK(proxy->interactionOutline);
                CHECK(proxy->modelTransform.has_value());
            }
            for (const auto& face : frame.isoFaces) {
                for (Vec3 point : face.vertices) {
                    CHECK(point.z >= 0.0f && point.z < 1.0f);
                }
            }
            continue;
        }
        const auto centre = static_cast<float>(tileThumbnails::subjectCell);
        if (water) {
            CHECK((frame.waterSurfaces.front().position == Vec2 { centre, centre }));
            CHECK(frame.cameraPitchDegrees == 0.0f);
            CHECK(frame.cameraYawDegrees == 0.0f);
            continue;
        }
        // The subject is the last tile and is centred on the centre cell. Its
        // footprint is checked by its midpoint rather than its corner because
        // a manifest tile scale above 1 legitimately overhangs the cell.
        const RenderFrameData::Tile& subject = frame.tiles.back();
        const float midX = subject.position.x + subject.size.x * 0.5f;
        const float midY = subject.position.y + subject.size.y * 0.5f;
        const auto edge = tileTypeIsFence(definition.type)
            ? fenceEdgeOffset(definition.type) : portalEdgeOffset(definition.type);
        CHECK(std::abs(midX - (centre + 0.5f + edge.x * 0.5f)) < 0.001f);
        const float ladderOffset = definition.type == TileType::Ladder ? 0.38f : 0.0f;
        CHECK(std::abs(midY - (centre + 0.5f + edge.y * 0.5f + ladderOffset)) < 0.001f);
        CHECK(std::abs(subject.baseElevation) < 0.001f);
        if (tileTypeIsPlayerStart(definition.type)) {
            const auto hero = characterForStartTile(definition.type, CharacterType::Lorekeeper);
            CHECK(subject.model == testManifest().characterModel(hero));
        }
        if (const auto character = wardrobeCharacterForTile(definition.type)) {
            const auto& marker = frame.tiles.front();
            CHECK(marker.model == testManifest().characterModel(*character));
            CHECK(std::abs(marker.baseElevation - subject.baseElevation - 1.15f) < 0.001f);
            CHECK(std::abs(marker.position.x + marker.size.x * 0.5f - midX) < 0.001f);
            CHECK(std::abs(marker.position.y + marker.size.y * 0.5f - midY) < 0.001f);
        }
    }
}

void testStudioBackdropAndLightingAreNeutral()
{
    TEST("studioBackdropAndLightingAreNeutral");
    for (const auto type : { TileType::Wall, TileType::Ground, TileType::Water,
             TileType::Ice, TileType::PortalEast, TileType::EnemyGate }) {
        const auto frame = tileThumbnails::buildBakeFrame(type, testManifest(), testSettings());
        CHECK((frame.backgroundColor == Vec3 { 0.70f, 0.70f, 0.70f }));
        CHECK((frame.lighting.sun.color == Vec3 { 1.0f, 1.0f, 1.0f }));
        CHECK((frame.lighting.ambient.color == Vec3 { 1.0f, 1.0f, 1.0f }));
        CHECK(frame.lighting.sun.intensity > 0.0f);
        CHECK(frame.lighting.ambient.intensity > 0.0f);
        CHECK(!frame.lighting.shadows.enabled);
        CHECK(!frame.lighting.ambientOcclusion.enabled);
        CHECK(!frame.lighting.atmosphere.enabled);
        CHECK(!frame.lighting.islandMist.enabled);
        CHECK(!frame.lighting.cloudLight.enabled);
        CHECK(!frame.skyCloudsEnabled);
        CHECK(frame.outputTransform.exposureEv == 0.0f);
        CHECK(frame.outputTransform.curve == TonemapCurve::PbrNeutral);
        CHECK(!frame.outputTransform.bloomEnabled);
        CHECK(frame.cameraDistanceMultiplier == tileThumbnails::cameraDistanceMultiplier);
        CHECK(frame.cameraExtent.has_value());
        if (frame.cameraExtent) {
            CHECK(frame.cameraExtent->width == tileThumbnails::studioSize);
            CHECK(frame.cameraExtent->height == tileThumbnails::studioSize);
        }
    }
}

void testGateBakesTheClosedEnergyEffect()
{
    TEST("gateBakesTheClosedEnergyEffect");
    const auto frame = tileThumbnails::buildBakeFrame(
        TileType::Gate, testManifest(), testSettings());
    CHECK(frame.particles.size() == config::gateCornerParticleCount);
    const auto center = static_cast<int>(tileThumbnails::subjectCell);
    RenderFrameData closedGate;
    appendGateEffect(closedGate, Puzzle::Gate { .cell = { center, center, 0 } },
        testManifest(), 1.0f, 0.0f);
    CHECK(frame.tiles.size() == closedGate.tiles.size());
    for (std::size_t index = 0; index < closedGate.tiles.size(); ++index) {
        const auto& part = frame.tiles[index];
        const auto& expected = closedGate.tiles[index];
        CHECK(part.effect == RenderSurfaceEffect::GateEnergy);
        CHECK(!part.pickOnly);
        CHECK(part.height == expected.height);
        CHECK(part.baseElevation == expected.baseElevation);
        CHECK(part.color.w == expected.color.w);
        CHECK(part.color.w > 0.0f);
        CHECK(part.baseElevation >= 0.0f);
        CHECK(part.baseElevation + part.height <= 1.0f);
    }
    for (const auto& particle : frame.particles) {
        CHECK(particle.texture == testManifest().findTextureIdByName(
            config::gateParticleTextureName));
        CHECK(particle.color.w > 0.0f);
        CHECK(particle.position.z > 0.0f && particle.position.z < 1.0f);
    }
    PreparedRenderScene scene;
    IsoScenePreparer {}.prepare(frame, { 800, 600 }, scene);
    CHECK(!scene.particles.empty());
    CHECK(std::ranges::any_of(scene.isoFaces, [](const auto& face) {
        return face.material == PreparedSurfaceMaterial::GateEnergy;
    }));
}

void testEnemyGateBakesDistinctFramedEnergyAndFadesInGameplay()
{
    TEST("enemy gate bakes distinct framed energy and fades in gameplay");
    const auto frame = tileThumbnails::buildBakeFrame(
        TileType::EnemyGate, testManifest(), testSettings());
    CHECK(std::ranges::count_if(frame.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::EnemyGateEnergy;
    }) == 1);
    const auto energy = std::ranges::find_if(frame.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::EnemyGateEnergy;
    });
    CHECK(energy != frame.tiles.end());
    CHECK(energy->color.x == enemyGateColor.x && energy->color.z == enemyGateColor.z);
    CHECK(energy == frame.tiles.begin()); // Effect lights read the shell first.
    CHECK(std::ranges::count_if(frame.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::GateEnergy &&
            tile.color.x == enemyGateColor.x && tile.color.z == enemyGateColor.z &&
            std::min({ tile.size.x, tile.size.y, tile.height }) < 0.05f;
    }) == config::gateOpenFrameTileCount);
    PreparedRenderScene scene;
    IsoScenePreparer {}.prepare(frame, { 800, 600 }, scene);
    // Only the lid of the field carries the skull. The rails and four side
    // faces must leave a clear view of the End inside the gate.
    CHECK(std::ranges::count_if(scene.isoFaces, [](const auto& face) {
        return face.material == PreparedSurfaceMaterial::EnemyGateEnergy && face.normal.z > 0.5f;
    }) == 1);
    CHECK(!scene.translucentFaceIndices.empty());

    const auto definition = Puzzle::parseDefinition({
        "@gate {\"cell\":[2,0,1],\"plates\":[],\"color\":[1,0.025,0.68],\"enemyGate\":true}",
        "@layer 0", "....", "@layer 1", "CNG ",
    }, "enemy gate presentation");
    const auto puzzle = Puzzle::loadFromDefinition(definition, "enemy gate presentation");
    auto state = rules::initialState(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    auto gameplay = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(), .puzzle = puzzle, .state = state,
        .moving = false, .projectedState = state, .presentation = presentation, .settings = {},
    });
    CHECK(std::ranges::any_of(gameplay.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::EnemyGateEnergy;
    }));
    state.enemies[0].dead = true;
    gameplay = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(), .puzzle = puzzle, .state = state,
        .moving = false, .projectedState = state, .presentation = presentation, .settings = {},
    });
    CHECK(std::ranges::none_of(gameplay.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::EnemyGateEnergy;
    }));
}

void testGroundIsBakedThroughTheSplatPath()
{
    TEST("groundIsBakedThroughTheSplatPath");
    // Ground's look comes from the splat shader rather than a model, so the
    // bake has to request that path and supply the textures - otherwise the
    // thumbnail would be a flat untextured square.
    const RenderFrameData ground =
        tileThumbnails::buildBakeFrame(
            TileType::Ground, testManifest(), testSettings());
    CHECK(ground.tiles.back().effect == RenderSurfaceEffect::GroundSplat);
    CHECK(ground.groundSplat.valid());
    CHECK(ground.groundRockSideTexture == testManifest().textureIdByName(groundRockSideTextureName));

    const RenderFrameData wall =
        tileThumbnails::buildBakeFrame(
            TileType::Wall, testManifest(), testSettings());
    CHECK(wall.tiles.back().effect == RenderSurfaceEffect::Standard);
    CHECK(!wall.tiles.back().model.isCube());
    for (const auto type : { TileType::CliffWall, TileType::CliffWall02 }) {
        const auto cliff = tileThumbnails::buildBakeFrame(type, testManifest(), testSettings());
        CHECK(cliff.tiles.back().model == testManifest().modelForTile(type));
        CHECK(cliff.tiles.back().effect == RenderSurfaceEffect::GroundSplat);
        CHECK(cliff.tiles.back().groundTop);
        CHECK(cliff.groundSplat.valid());
        CHECK(cliff.groundRockSideTexture == testManifest().textureIdByName(groundRockSideTextureName));
        CHECK(cliff.tiles.size() == 1);
    }
}

void testVerticalLampsPointUpAndDown()
{
    TEST("verticalLampsPointUpAndDown");
    for (const TileType lamp : { TileType::BeamEmitterGreenUp, TileType::BeamEmitterPinkUp,
             TileType::BeamEmitterGreenDown, TileType::BeamEmitterRedDown }) {
        const auto tile = tileThumbnails::buildBakeFrame(lamp, testManifest(), testSettings()).tiles.back();
        const auto transform = IsoScenePreparer::modelTransformPoints(tile);
        // A lamp that shines down the board, at no turns, shines along local +Y.
        const Vec3 front = transform.yPoint - transform.origin;
        CHECK(std::abs(front.x) < 0.0001f);
        CHECK(std::abs(front.y) < 0.0001f);
        CHECK(front.z * static_cast<float>(beamEmitterVertical(lamp)) > 0.5f);
    }
}

void testLecternsBakeAllCardinalDirections()
{
    TEST("lecternsBakeAllCardinalDirections");
    constexpr std::array variants { TileType::LecternNorth, TileType::LecternEast,
        TileType::LecternSouth, TileType::LecternWest };
    constexpr std::array<uint32_t, 4> turns { 2, 3, 0, 1 };
    for (std::size_t i = 0; i < variants.size(); ++i) {
        const auto frame = tileThumbnails::buildBakeFrame(
            variants[i], testManifest(), testSettings());
        CHECK(frame.tiles.back().modelRotationQuarterTurns == turns[i]);
        CHECK(frame.tiles.back().height > 0.0f);
    }
    CHECK(tileThumbnails::assetPathFor(TileType::LecternSouth) ==
        "custom/thumbnails/tile_lectern.png");
}

void testMirrorsBakeAtTheirOwnOrientation()
{
    TEST("mirrorsBakeAtTheirOwnOrientation");
    // The four mirrors of a kind share one model and differ only by
    // rotation, so baking them all unrotated would produce four identical
    // pictures.
    for (const auto& kind : {
             std::array { TileType::MagicMirrorNorthWest, TileType::MagicMirrorNorthEast,
                 TileType::MagicMirrorSouthWest, TileType::MagicMirrorSouthEast },
             std::array { TileType::PlainMirrorNorthWest, TileType::PlainMirrorNorthEast,
                 TileType::PlainMirrorSouthWest, TileType::PlainMirrorSouthEast } }) {
        std::set<uint32_t> turns;
        for (const TileType mirror : kind) {
            CHECK(tileThumbnails::shouldBake(mirror));
            const RenderFrameData frame =
                tileThumbnails::buildBakeFrame(
                    mirror, testManifest(), testSettings());
            turns.insert(frame.tiles.back().modelRotationQuarterTurns);
            CHECK(frame.tiles.back().modelRotationOffsetRadians != 0.0f);
            // Both kinds are drawn in their own materials, untinted.
            CHECK(frame.tiles.back().color == (Vec4 { 1.0f, 1.0f, 1.0f, 1.0f }));
            // A plain mirror turns as the magic one facing its corner does.
            const RenderFrameData magic = tileThumbnails::buildBakeFrame(
                magicMirrorTileFor(mirror), testManifest(), testSettings());
            CHECK(frame.tiles.back().modelRotationQuarterTurns ==
                magic.tiles.back().modelRotationQuarterTurns);
        }
        CHECK(turns.size() == 4);
    }
}

void testConveyorsBakeRotatedAndAtBeltHeight()
{
    TEST("conveyorsBakeRotatedAndAtBeltHeight");
    // Regression: the bake used to re-derive the tile's height and rotation
    // and handled only mirrors, so all four conveyors baked identically - and
    // flat, because a conveyor is neither a surface entity nor a solid block.
    std::set<uint32_t> turns;
    for (const TileType conveyor : {
             TileType::ConveyorUp, TileType::ConveyorDown,
             TileType::ConveyorLeft, TileType::ConveyorRight }) {
        const RenderFrameData frame = tileThumbnails::buildBakeFrame(
            conveyor, testManifest(), testSettings());
        const RenderFrameData::Tile& subject = frame.tiles.back();
        turns.insert(subject.modelRotationQuarterTurns);
        // A belt, not a floor decal and not a full cube.
        CHECK(subject.height > 0.0f);
        CHECK(subject.height < 1.0f);
    }
    CHECK(turns.size() == 4);
}

void testSubjectMatchesTheTileTheEditorDraws()
{
    TEST("subjectMatchesTheTileTheEditorDraws");
    // The bake and the editor must agree on what a tile looks like, since the
    // palette icon is meant to be a picture of the tile the editor will place.
    // Both go through tileVisual, so this pins the bake to it and would catch
    // the bake growing its own copy of the rules again.
    for (const TileTypeDefinition& definition : tileTypeDefinitions()) {
        if (!tileThumbnails::shouldBake(definition.type)) {
            continue;
        }
        const RenderFrameData frame = tileThumbnails::buildBakeFrame(
            definition.type, testManifest(), testSettings());
        if (tileTypeIsWater(definition.type)) {
            CHECK(frame.waterSurfaces.size() == 1);
            CHECK(frame.waterSurfaces.front().streamDirection ==
                (definition.type == TileType::Water ? 0U :
                    renderFrameParts::waterStreamDirectionForTile(definition.type)));
            continue;
        }
        const RenderFrameData::Tile& subject = frame.tiles.back();
        const RenderFrameData::Tile expected = tileVisual(
            definition.type,
            {
                static_cast<int>(tileThumbnails::subjectCell),
                static_cast<int>(tileThumbnails::subjectCell),
                tileTypeIsGround(definition.type) ? 0 : 1,
            },
            testManifest(),
            testSettings());
        if (tileTypeIsPortal(definition.type)) {
            // Energy is drawn separately from the invisible edge pick hull.
            CHECK(subject.pickOnly);
            CHECK(subject.pickable);
            CHECK(subject.height > 1.0f);
            CHECK(!frame.isoFaces.empty());
            CHECK(!frame.particles.empty());
            CHECK(subject.color == expected.color);
            const GridPosition edge = portalEdgeOffset(definition.type);
            const float edgeX = subject.cell.x + 0.5f + edge.x * 0.5f;
            const float edgeY = subject.cell.y + 0.5f + edge.y * 0.5f;
            for (const auto& particle : frame.particles) {
                CHECK((particle.position.x - edgeX) * edge.x +
                    (particle.position.y - edgeY) * edge.y < 0.0f);
            }
            continue;
        }
        if (tileTypeIsGate(definition.type)) {
            CHECK(subject.effect == RenderSurfaceEffect::GateEnergy);
            continue;
        }
        if (definition.type == TileType::MinecartGate) {
            CHECK(frame.isoFaces.size() == 36);
            CHECK(frame.tiles.size() == 5);
            CHECK(subject.interactionOutlineOnly && subject.interactionOutline);
            CHECK(subject.pickOnly && !subject.pickable);
            CHECK(!subject.affectsCameraFit);
            continue;
        }
        CHECK(subject.height == expected.height);
        CHECK(subject.size.x == expected.size.x);
        CHECK(subject.size.y == expected.size.y);
        CHECK(subject.position.x == expected.position.x);
        CHECK(std::abs(subject.position.y - expected.position.y -
            (definition.type == TileType::Ladder ? 0.38f : 0.0f)) < 0.0001f);
        CHECK(subject.modelRotationQuarterTurns ==
            expected.modelRotationQuarterTurns);
        CHECK(subject.modelRotationOffsetRadians ==
            expected.modelRotationOffsetRadians);
        CHECK(subject.effect == expected.effect);
        CHECK(subject.color.x == expected.color.x);
        CHECK(subject.color.w == expected.color.w);
    }
}

void testPortalsRetainEdgePickingAndFaceEachCardinalDirection()
{
    TEST("portalsRetainEdgePickingAndFaceEachCardinalDirection");
    for (const TileType type : { TileType::PortalNorth, TileType::PortalEast,
             TileType::PortalSouth, TileType::PortalWest }) {
        auto tile = tileVisual(type, { 3, 4, 2 }, testManifest(), testSettings());
        tile.baseElevation = 2.5f;
        tile.color = { 0.2f, 0.7f, 1.0f, 0.8f };
        const auto glow = testManifest().textureIdByName("ParticleGlow");
        RenderFrameData first;
        RenderFrameData later;
        renderFrameParts::appendPortalVisual(first, tile, type, 0.0f, glow);
        renderFrameParts::appendPortalVisual(later, tile, type, 0.2f, glow);

        CHECK(first.tiles.size() == 1);
        CHECK(later.tiles.size() == first.tiles.size());
        const auto& hull = first.tiles.front();
        CHECK(hull.cell == tile.cell);
        CHECK(hull.pickOnly && hull.pickable);
        CHECK(hull.affectsCameraFit);
        CHECK(hull.baseElevation == tile.baseElevation);
        CHECK(hull.height > 1.0f && hull.height < 2.0f);
        const auto edge = portalEdgeOffset(type);
        const Vec3 normal { static_cast<float>(edge.x), static_cast<float>(edge.y), 0.0f };
        const Vec3 tangent { -normal.y, normal.x, 0.0f };
        const Vec3 edgeCentre {
            tile.cell.x + 0.5f + edge.x * 0.5f,
            tile.cell.y + 0.5f + edge.y * 0.5f,
            tile.baseElevation,
        };
        CHECK(std::abs(hull.position.x + hull.size.x * 0.5f - edgeCentre.x) < 0.0001f);
        CHECK(std::abs(hull.position.y + hull.size.y * 0.5f - edgeCentre.y) < 0.0001f);

        std::size_t uprightApertures = 0;
        std::size_t horizontalBeams = 0;
        CHECK(later.isoFaces.size() == first.isoFaces.size());
        for (const auto& face : first.isoFaces) {
            CHECK(face.effect == RenderSurfaceEffect::PortalEnergy ||
                face.effect == RenderSurfaceEffect::PortalBeam);
            CHECK(face.translucent);
            CHECK(!face.castsShadows);
            for (const Vec3 point : face.vertices) {
                // The transparent quad border extends slightly beyond the
                // visible oval, while remaining on the entrance side.
                CHECK(point.z >= tile.baseElevation - 0.07f);
                CHECK(point.z <= tile.baseElevation + hull.height + 0.07f);
                CHECK(dot(point - edgeCentre, normal) <= 0.0001f);
            }
            if (face.effect == RenderSurfaceEffect::PortalEnergy) {
                ++uprightApertures;
                CHECK(std::abs(dot(face.normal, normal)) > 0.999f);
                CHECK(std::abs(face.normal.z) < 0.0001f);
                const Vec3 across = face.vertices[1] - face.vertices[0];
                const Vec3 upright = face.vertices[3] - face.vertices[0];
                CHECK(std::abs(dot(across, tangent)) > 0.8f);
                CHECK(std::abs(across.z) < 0.0001f);
                CHECK(upright.z > length(across) * 1.5f);
                CHECK(std::abs(dot(upright, normal)) < 0.0001f);
                CHECK(std::abs(dot(upright, tangent)) < 0.0001f);
                for (const Vec3 point : face.vertices) {
                    CHECK(std::abs(dot(point - edgeCentre, normal)) < 0.05f);
                }
            } else {
                ++horizontalBeams;
                // Beam UVs run from the upright portal into its owning tile;
                // none of the axial sheets may turn into an upward column.
                const Vec3 axis = face.vertices[3] - face.vertices[0];
                CHECK(dot(axis, normal) < -0.8f);
                CHECK(std::abs(dot(axis, tangent)) < 0.0001f);
                CHECK(std::abs(axis.z) < 0.0001f);
                CHECK(std::abs(dot(face.normal, normal)) < 0.0001f);
                CHECK(std::abs(dot(face.vertices[0] - edgeCentre, normal)) < 0.05f);
                CHECK(std::abs(dot(face.vertices[1] - edgeCentre, normal)) < 0.05f);
            }
        }
        CHECK(uprightApertures == 1);
        CHECK(horizontalBeams == 12);
        CHECK(first.particles.size() == 64);
        CHECK(later.particles.size() == first.particles.size());
        bool sparksMoved = false;
        std::size_t dotsNearAxis = 0;
        for (std::size_t index = 0; index < first.particles.size(); ++index) {
            const auto& spark = first.particles[index];
            CHECK(spark.texture == glow);
            CHECK(spark.size.x > 0.0f && spark.size.y > 0.0f);
            CHECK(spark.size.x <= 0.016f && spark.size.y <= 0.016f);
            CHECK(spark.size.y / spark.size.x < 1.25f);
            CHECK(spark.size.x / spark.size.y < 1.25f);
            CHECK(spark.emissiveStrength > 1.0f && spark.emissiveStrength <= 2.5f);
            CHECK(spark.color.w <= 0.33f);
            CHECK(spark.position.z >= tile.baseElevation);
            CHECK(spark.position.z <= tile.baseElevation + hull.height);
            const Vec3 offset = spark.position - edgeCentre;
            CHECK(dot(offset, normal) < 0.0f);
            CHECK(dot(offset, normal) > -1.2f);
            const float across = dot(offset, tangent) / 0.49f;
            const float vertical = (offset.z - 0.8f) / 0.76f;
            dotsNearAxis += across * across + vertical * vertical < 0.25f ? 1U : 0U;
            sparksMoved |= spark.position != later.particles[index].position;
        }
        CHECK(sparksMoved);
        CHECK(dotsNearAxis > first.particles.size() / 2);

        // The dark opening composites after its beam and other translucent
        // faces, from either side of the board, so sheet intersections cannot
        // paint bright fans across its center.
        auto otherEnergy = first.isoFaces.front();
        otherEnergy.effect = RenderSurfaceEffect::MirrorEnergy;
        otherEnergy.color.w = 0.4f;
        first.isoFaces.push_back(otherEnergy);
        first.viewMode = RenderViewMode::Isometric3D;
        first.boardWidth = first.boardHeight = 8;
        first.cameraPitchDegrees = 55.0f;
        for (const float yaw : { 45.0f, 225.0f }) {
            first.cameraYawDegrees = yaw;
            PreparedRenderScene scene;
            IsoScenePreparer preparer;
            preparer.setFrustumCulling(false);
            preparer.prepare(first, { 1280.0f, 720.0f }, scene);
            bool reachedAperture = false;
            std::size_t preparedBeams = 0;
            std::size_t preparedApertures = 0;
            for (const std::size_t faceIndex : scene.translucentFaceIndices) {
                const auto material = scene.isoFaces[faceIndex].material;
                if (material == PreparedSurfaceMaterial::PortalEnergy) {
                    reachedAperture = true;
                    ++preparedApertures;
                } else {
                    CHECK(!reachedAperture);
                }
                preparedBeams += material == PreparedSurfaceMaterial::PortalBeam ? 1U : 0U;
            }
            CHECK(preparedApertures == 1);
            CHECK(preparedBeams == 12);
            CHECK(scene.shadowFaces.empty());
        }

        // A covered portal contributes its pick hull without shining through
        // the covering object or emitting particles into it.
        tile.pickOnly = true;
        RenderFrameData covered;
        renderFrameParts::appendPortalVisual(covered, tile, type, 0.2f, glow);
        CHECK(covered.tiles.size() == 1);
        CHECK(covered.tiles.front().cell == tile.cell);
        CHECK(covered.isoFaces.empty());
        CHECK(covered.particles.empty());
    }
}

void testPerspectiveIsNoStrongerThanOnARealBoard()
{
    TEST("perspectiveIsNoStrongerThanOnARealBoard");
    // Camera distance follows the size of the framed area. At ordinary lens
    // distance a tile's vertical edges visibly splay within a 3x3 extent.
    // This measures that splay directly rather than asserting the
    // multiplier's value: a vertical world edge is exactly vertical on screen
    // under an orthographic iso view, so any horizontal drift between a
    // corner's base and its top is the perspective divergence.
    constexpr uint32_t width = 1280;
    constexpr uint32_t height = 720;

    const auto leanFraction = [](const RenderFrameData& frame) {
        PreparedRenderScene scene;
        const IsoScenePreparer preparer;
        preparer.prepare(frame,
            { static_cast<float>(width), static_cast<float>(height) }, scene);
        const auto pixelX = [&](Vec3 point) {
            return (IsoScenePreparer::projectIsoPoint(
                        scene.isoLayout, scene.renderExtent, point)
                           .x +
                       1.0f) *
                0.5f * static_cast<float>(width);
        };
        const auto centre = static_cast<float>(tileThumbnails::subjectCell);
        float lean = 0.0f;
        for (const float x : { centre, centre + 1.0f }) {
            for (const float y : { centre, centre + 1.0f }) {
                lean = std::max(lean,
                    std::abs(pixelX({ x, y, 1.0f }) - pixelX({ x, y, 0.0f })));
            }
        }
        const tileThumbnails::CropRect crop =
            tileThumbnails::cropFor(frame, width, height);
        return lean / static_cast<float>(std::max(crop.width, 1u));
    };

    const RenderFrameData frame = tileThumbnails::buildBakeFrame(
        TileType::Wall, testManifest(), testSettings());
    // A 9-wide board - a small board - produces about 1.2%, so this is the
    // loosest bound that still means "no worse than the game".
    CHECK(leanFraction(frame) < 0.012f);

    // The ordinary fitted distance is well past that.
    // Without this the bound above could be met by accident.
    RenderFrameData close = frame;
    close.cameraDistanceMultiplier.reset();
    CHECK(leanFraction(close) > 0.03f);

    // Pulling the camera back must not shrink the subject: the fit rescales to
    // compensate, which is what makes this a lens choice and not a zoom.
    const tileThumbnails::CropRect crop =
        tileThumbnails::cropFor(frame, width, height);
    const tileThumbnails::CropRect closeCrop =
        tileThumbnails::cropFor(close, width, height);
    CHECK(crop.width >= closeCrop.width);
}

void testCropFramesTheSubjectCell()
{
    TEST("cropFramesTheSubjectCell");
    const std::pair<uint32_t, uint32_t> extents[] = {
        { 1280, 720 }, { 720, 1280 }, { 800, 800 }, { 1920, 1080 }, { 64, 64 },
    };
    const RenderFrameData frame = tileThumbnails::buildBakeFrame(
        TileType::Wall, testManifest(), testSettings());
    for (const auto& [width, height] : extents) {
        const tileThumbnails::CropRect crop =
            tileThumbnails::cropFor(frame, width, height);
        CHECK(crop.width > 0);
        CHECK(crop.height > 0);
        // Square, so the saved thumbnail is not stretched by the window's
        // aspect ratio.
        CHECK(crop.width == crop.height);
        // Entirely inside the render extent, or the capture would read
        // outside the image.
        CHECK(crop.x >= 0);
        CHECK(crop.y >= 0);
        CHECK(static_cast<uint32_t>(crop.x) + crop.width <= width);
        CHECK(static_cast<uint32_t>(crop.y) + crop.height <= height);
        // The crop must actually contain the subject cell's projection, which
        // is the point of deriving it rather than guessing a fraction.
        PreparedRenderScene scene;
        const IsoScenePreparer preparer;
        preparer.prepare(
            frame,
            { static_cast<float>(width), static_cast<float>(height) },
            scene);
        const auto centre = static_cast<float>(tileThumbnails::subjectCell);
        const Vec3 clip = IsoScenePreparer::projectIsoPoint(
            scene.isoLayout, scene.renderExtent,
            { centre + 0.5f, centre + 0.5f, 0.0f });
        const float pixelX = (clip.x + 1.0f) * 0.5f * static_cast<float>(width);
        const float pixelY =
            (1.0f - clip.y) * 0.5f * static_cast<float>(height);
        CHECK(pixelX >= static_cast<float>(crop.x));
        CHECK(pixelX <= static_cast<float>(crop.x + static_cast<int32_t>(crop.width)));
        CHECK(pixelY >= static_cast<float>(crop.y));
        CHECK(pixelY <= static_cast<float>(crop.y + static_cast<int32_t>(crop.height)));

        // Crop to the subject instead of the whole studio extent.
        CHECK(crop.width < std::min(width, height) ||
            std::min(width, height) <= 64);
    }

    // The upright oval and horizontal beam extend beyond an ordinary tile.
    // Both materials must survive the crop for every entrance orientation.
    constexpr uint32_t portalWidth = 1280;
    constexpr uint32_t portalHeight = 720;
    for (const TileType type : { TileType::PortalNorth, TileType::PortalEast,
             TileType::PortalSouth, TileType::PortalWest }) {
        const auto portalFrame = tileThumbnails::buildBakeFrame(
            type, testManifest(), testSettings());
        const auto crop = tileThumbnails::cropFor(
            portalFrame, portalWidth, portalHeight);
        PreparedRenderScene scene;
        const IsoScenePreparer preparer;
        preparer.prepare(portalFrame,
            { static_cast<float>(portalWidth), static_cast<float>(portalHeight) },
            scene);
        bool includesTallEnergy = false;
        for (const auto& face : portalFrame.isoFaces) {
            if (face.effect != RenderSurfaceEffect::PortalEnergy &&
                face.effect != RenderSurfaceEffect::PortalBeam) continue;
            for (const Vec3 point : face.vertices) {
                includesTallEnergy |= point.z > 1.0f;
                const Vec3 clip = IsoScenePreparer::projectIsoPoint(
                    scene.isoLayout, scene.renderExtent, point);
                const float pixelX = (clip.x + 1.0f) * 0.5f *
                    static_cast<float>(portalWidth);
                const float pixelY = (1.0f - clip.y) * 0.5f *
                    static_cast<float>(portalHeight);
                CHECK(pixelX >= static_cast<float>(crop.x));
                CHECK(pixelX <= static_cast<float>(crop.x) + static_cast<float>(crop.width));
                CHECK(pixelY >= static_cast<float>(crop.y));
                CHECK(pixelY <= static_cast<float>(crop.y) + static_cast<float>(crop.height));
            }
        }
        CHECK(includesTallEnergy);
    }

    // Degenerate extents must not produce a zero or negative rectangle.
    const tileThumbnails::CropRect tiny = tileThumbnails::cropFor(frame, 1, 1);
    CHECK(tiny.width >= 1);
    CHECK(tiny.height >= 1);
    CHECK(tiny.x == 0);
    CHECK(tiny.y == 0);
}

void testWaterCropFillsTheIcon()
{
    TEST("waterCropFillsTheIcon");
    const auto frame = tileThumbnails::buildBakeFrame(
        TileType::Water, testManifest(), testSettings());
    const auto& water = frame.waterSurfaces.front();
    const std::pair<uint32_t, uint32_t> extents[] = {
        { 1280, 720 }, { 721, 1281 }, { 800, 800 }, { 64, 64 },
    };
    for (const auto& [width, height] : extents) {
        const Vec2 extent { static_cast<float>(width), static_cast<float>(height) };
        PreparedRenderScene scene;
        IsoScenePreparer {}.prepare(frame, extent, scene);
        const auto project = [&](Vec2 point) {
            const Vec3 clip = IsoScenePreparer::projectIsoPoint(
                scene.isoLayout, extent, { point.x, point.y, water.elevation });
            return Vec2 { (1.0f + clip.x) * 0.5f * extent.x,
                (1.0f - clip.y) * 0.5f * extent.y };
        };
        const Vec2 topLeft = project(water.position);
        const Vec2 topRight = project(water.position + Vec2 { water.size.x, 0.0f });
        const Vec2 bottomRight = project(water.position + water.size);
        CHECK(std::abs(topLeft.y - topRight.y) < 0.001f);
        CHECK(std::abs(topRight.x - bottomRight.x) < 0.001f);
        const float surfaceWidth = bottomRight.x - topLeft.x;
        const float surfaceHeight = bottomRight.y - topLeft.y;
        CHECK(std::abs(surfaceWidth - surfaceHeight) < 0.001f);

        const auto crop = tileThumbnails::cropFor(frame, width, height);
        CHECK(crop.width == crop.height);
        CHECK(static_cast<float>(crop.width) >= surfaceWidth - 2.01f);
        const float left = static_cast<float>(crop.x);
        const float top = static_cast<float>(crop.y);
        CHECK(left >= topLeft.x);
        CHECK(top >= topLeft.y);
        CHECK(left + static_cast<float>(crop.width) <= bottomRight.x);
        CHECK(top + static_cast<float>(crop.height) <= bottomRight.y);
    }
}

void testRobotEditorAndThumbnailUseFrozenDrivePose()
{
    TEST("robot editor and thumbnail use frozen drive pose");
    const auto& manifest = testManifest();
    const auto drive = manifest.animationIdByName("RobotDrive");
    const auto model = manifest.modelIdByName("Robot");
    std::set<uint64_t> instances;
    for (const auto tile : { TileType::RobotNorth, TileType::RobotEast,
             TileType::RobotSouth, TileType::RobotWest }) {
        const auto frame = tileThumbnails::buildBakeFrame(tile, manifest, {});
        const auto found = std::ranges::find(frame.tiles, model, &RenderFrameData::Tile::model);
        CHECK(found != frame.tiles.end());
        if (found == frame.tiles.end()) continue;
        CHECK(found->animation == drive);
        CHECK(found->animationInstanceId != 0);
        CHECK(found->animationTimeSeconds == 0.0f);
        CHECK(!found->animationCrossfades);
        CHECK(instances.insert(found->animationInstanceId).second);
        CHECK(renderAssetRequirementsForFrame(frame).contains(drive));
    }
    PuzzleEditor editor;
    editor.newDocument(5, 1, false);
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::RobotEast));
    CHECK(editor.setCell({ 3, 0, 1 }, TileType::RobotWest));
    const auto frame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {},
        .worldAnimationTimeSeconds = 17.5f,
    });
    instances.clear();
    std::size_t robots = 0;
    for (const auto& tile : frame.tiles) {
        if (tile.model != model || tile.pickOnly) continue;
        ++robots;
        CHECK(tile.animation == drive);
        CHECK(tile.animationTimeSeconds == 0.0f);
        CHECK(tile.animationInstanceId != 0);
        CHECK(instances.insert(tile.animationInstanceId).second);
    }
    CHECK(robots == 2);
    CHECK(renderAssetRequirementsForPuzzle(editor.documentToPuzzle(), manifest).contains(drive));
    const Puzzle::Decoration decoration {
        .model = "Robot", .position = { 2.5f, 0.5f, 1.0f },
    };
    const auto decor = renderFrameParts::decorationVisual(decoration, manifest, false);
    CHECK(decor.animation == drive);
    CHECK(decor.animationInstanceId != 0);
    CHECK(decor.animationTimeSeconds == 0.0f);
}

void testPistonsFaceTheirWorkingCellsInThumbnailsAndMaker()
{
    TEST("pistonsFaceTheirWorkingCellsInThumbnailsAndMaker");
    const auto& manifest = testManifest();
    constexpr std::array variants { TileType::PistonNorth, TileType::PistonEast,
        TileType::PistonSouth, TileType::PistonWest, TileType::PistonUp };
    constexpr std::array<uint32_t, 5> rotations { 2, 3, 0, 1, 2 };
    constexpr GridPosition3 cell { 2, 2, 1 };
    constexpr Vec3 linkColor { 0.24f, 0.72f, 0.91f };
    for (std::size_t index = 0; index < variants.size(); ++index) {
        const auto tile = variants[index];
        const auto model = manifest.modelIdByName(tile == TileType::PistonUp ? "PistonUp" : "Piston");
        CHECK(manifest.modelForTile(tile) == model);
        CHECK(manifest.model(model).preserveSourceScale);
        CHECK(tileThumbnails::shouldBake(tile));
        const auto baked = tileThumbnails::buildBakeFrame(tile, manifest, {});
        const auto thumbnail = std::ranges::find(baked.tiles, model,
            &RenderFrameData::Tile::model);
        CHECK(thumbnail != baked.tiles.end());
        if (thumbnail != baked.tiles.end()) {
            CHECK(thumbnail->modelRotationQuarterTurns == rotations[index]);
            CHECK(thumbnail->effect == RenderSurfaceEffect::PlateEnergy);
            CHECK(thumbnail->height == 1.0f);
        }
        PuzzleEditor editor;
        editor.newDocument(5, 5, false);
        editor.setActiveLinkColor(linkColor);
        CHECK(editor.setCell(cell, tile));
        const auto frame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = {},
        });
        const auto visual = std::ranges::find_if(frame.tiles, [&](const auto& candidate) {
            return candidate.cell == cell && candidate.model == model && !candidate.pickOnly;
        });
        CHECK(visual != frame.tiles.end());
        if (visual != frame.tiles.end()) {
            CHECK(visual->modelRotationQuarterTurns == rotations[index]);
            CHECK(visual->effect == RenderSurfaceEffect::PlateEnergy);
            CHECK(visual->color == Vec4({ linkColor.x, linkColor.y, linkColor.z, 1.0f }));
            CHECK(visual->pickable && visual->interactionOutline);
        }
    }
}

void testPistonHeadAndShaftFollowRecordedExtensionAndUndo()
{
    TEST("pistonHeadAndShaftFollowRecordedExtensionAndUndo");
    const auto& manifest = testManifest();
    const auto& settings = testSettings();
    constexpr GridPosition3 cell { 2, 2, 1 };
    constexpr std::array variants { TileType::PistonNorth, TileType::PistonEast,
        TileType::PistonSouth, TileType::PistonWest, TileType::PistonUp };
    constexpr std::array<Vec2, 5> directions {
        Vec2 { 0, -1 }, Vec2 { 1, 0 }, Vec2 { 0, 1 }, Vec2 { -1, 0 }, Vec2 { 0, 0 },
    };
    const auto near = [](float actual, float expected) {
        CHECK(std::abs(actual - expected) < 0.0001f);
    };
    for (std::size_t index = 0; index < variants.size(); ++index) {
        const bool up = variants[index] == TileType::PistonUp;
        const auto parts = *pistonModelParts(manifest, variants[index]);
        PuzzleEditor editor;
        editor.newDocument(5, 5, false);
        CHECK(editor.setCell(cell, variants[index]));
        const auto puzzle = editor.documentToPuzzle();
        const auto required = renderAssetRequirementsForPuzzle(puzzle, manifest);
        CHECK(required.contains(manifest.modelForTile(variants[index])));
        CHECK(required.contains(parts.base));
        CHECK(required.contains(parts.rod));
        CHECK(required.contains(parts.head));
        auto before = rules::initialState(puzzle);
        CHECK(before.pistons.size() == 1);
        if (before.pistons.size() != 1) continue;
        before.pistons[0].extended = false;
        auto after = before;
        after.pistons[0].extended = true;
        GameplayPresentation presentation;
        presentation.resetEntities(before);
        GameplaySession::Action forward {
            .before = before, .after = after, .durationSeconds = 0.4f,
        };
        forward.presentation = presentation.buildActionPresentation(forward, &puzzle);
        const auto control = std::ranges::find(forward.presentation.controls, cell,
            &ActionControlTrack::cell);
        CHECK(control != forward.presentation.controls.end());
        if (control != forward.presentation.controls.end()) {
            CHECK(control->from == 0.0f && control->to == 1.0f);
        }
        const auto checkPose = [&](const GameState& state, float amount) {
            const auto frame = RenderFrameBuilder::buildGameplay({
                .manifest = manifest, .puzzle = puzzle, .state = state,
                .projectedState = state, .presentation = presentation, .settings = settings,
            });
            const auto find = [&](RenderModel model) {
                return std::ranges::find_if(frame.tiles, [&](const auto& tile) {
                    return tile.cell == cell && tile.model == model;
                });
            };
            const auto base = find(parts.base);
            const auto head = find(parts.head);
            const auto rod = find(parts.rod);
            CHECK(base != frame.tiles.end() && head != frame.tiles.end() && rod != frame.tiles.end());
            CHECK(find(manifest.modelForTile(variants[index])) == frame.tiles.end());
            if (base == frame.tiles.end() || head == frame.tiles.end() || rod == frame.tiles.end()) return;
            CHECK(base->position == Vec2({ 2.0f, 2.0f }));
            near(head->position.x, 2.0f + directions[index].x * amount);
            near(head->position.y, 2.0f + directions[index].y * amount);
            near(head->baseElevation, 1.0f + (up ? amount : 0.0f));
            CHECK(head->cell == cell && base->cell == cell);
            CHECK(rod->modelTransform.has_value() && !rod->pickable);
            if (rod->modelTransform) {
                const Vec3 scale = rod->modelTransform->scale;
                near(up ? scale.z : scale.y, 0.30f + amount);
            }
            // The head and rod must cast the same moving silhouettes that
            // the main pass draws, with separate stable renderable identities.
            PreparedRenderScene scene;
            IsoScenePreparer {}.prepare(frame, { 800, 600 }, scene);
            for (const auto part : { base, head, rod }) {
                CHECK(part->effect == RenderSurfaceEffect::PlateEnergy);
                const auto slot = static_cast<std::size_t>(part - frame.tiles.begin());
                CHECK(std::ranges::find(scene.shadowModelIndices, slot) != scene.shadowModelIndices.end());
            }
            CHECK(scene.renderables[head - frame.tiles.begin()].identity !=
                scene.renderables[base - frame.tiles.begin()].identity);
        };
        presentation.beginAction(forward, before);
        for (const float elapsed : { 0.0f, 0.2f, 0.4f }) {
            presentation.seekAction(forward, elapsed);
            checkPose(before, elapsed / 0.4f);
        }
        presentation.finishAction(after);
        checkPose(after, 1.0f);
        auto reverse = forward;
        reverse.before = after;
        reverse.after = before;
        reverse.reversed = true;
        presentation.beginAction(reverse, after);
        for (const float elapsed : { 0.0f, 0.2f, 0.4f }) {
            presentation.seekAction(reverse, elapsed);
            checkPose(after, 1.0f - elapsed / 0.4f);
        }
        presentation.finishAction(before);
        checkPose(before, 0.0f);
    }
}

void testTransientPistonStrokeRendersSoundsAndRoundTripsForUndo()
{
    TEST("transientPistonStrokeRendersSoundsAndRoundTripsForUndo");
    const auto& manifest = testManifest();
    const auto parts = *pistonModelParts(manifest, TileType::PistonEast);
    constexpr GridPosition3 cell { 2, 2, 1 };
    PuzzleEditor editor;
    editor.newDocument(6, 5, false);
    CHECK(editor.setCell(cell, TileType::PistonEast));
    CHECK(editor.setCell({ 3, 2, 1 }, TileType::Rock));
    const auto puzzle = editor.documentToPuzzle();
    auto before = rules::initialState(puzzle);
    auto after = before;
    CHECK(!before.pistons.empty() && !before.movables.empty());
    if (before.pistons.empty() || before.movables.empty()) return;
    before.pistons[0].extended = false;
    after.pistons[0].extended = false;
    after.movables[0].cell = { 4, 2, 1 };
    GameplaySession::Action action {
        .before = before, .after = after, .durationSeconds = 0.4f,
    };
    const std::vector<plans::PlannedAction::PistonCue> changes {
        { { cell, true }, 0 }, { { cell, false }, 0 },
    };
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action,
        std::vector<GameState> { after }, &puzzle, nullptr, 0.4f, {}, changes);
    const auto& controls = action.presentation.controls;
    CHECK(controls.size() == 2);
    if (controls.size() != 2) return;
    CHECK(controls[0].cell == cell && controls[1].cell == cell);
    CHECK(controls[0].from == 0.0f && controls[0].to == 1.0f);
    CHECK(controls[1].from == 1.0f && controls[1].to == 0.0f);
    CHECK(controls[0].startSeconds == 0.0f);
    CHECK(controls[1].startSeconds >= controls[0].startSeconds + controls[0].durationSeconds);
    CHECK(action.presentation.durationSeconds > action.durationSeconds);
    CHECK(!action.presentation.motions.empty());
    if (!action.presentation.motions.empty()) {
        const auto& motion = action.presentation.motions.front();
        CHECK(motion.startSeconds < controls[0].startSeconds + controls[0].durationSeconds);
        CHECK(motion.startSeconds + motion.durationSeconds > controls[0].startSeconds);
    }
    const auto sounds = presentation.buildActionSoundCues(
        puzzle, action, actionLegs(&puzzle, action, {}, action.durationSeconds, 0.4f), {});
    CHECK(std::ranges::count(sounds, GameplaySound::GateClose, &GameplaySoundCue::sound) == 1);
    CHECK(std::ranges::count(sounds, GameplaySound::GateOpen, &GameplaySoundCue::sound) == 1);
    for (const auto& cue : sounds) {
        if (cue.sound == GameplaySound::GateClose) {
            CHECK(cue.triggerSeconds == controls[0].startSeconds);
        } else if (cue.sound == GameplaySound::GateOpen) {
            CHECK(cue.triggerSeconds == controls[1].startSeconds);
        }
    }
    const auto checkRenderedPose = [&](const GameplaySession::Action& sample,
                                       const GameState& state, float elapsed, float expected) {
        presentation.seekAction(sample, elapsed);
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest, .puzzle = puzzle, .state = state,
            .projectedState = state, .presentation = presentation, .settings = {},
        });
        const auto head = std::ranges::find(frame.tiles, parts.head, &RenderFrameData::Tile::model);
        const auto rod = std::ranges::find(frame.tiles, parts.rod, &RenderFrameData::Tile::model);
        CHECK(head != frame.tiles.end() && rod != frame.tiles.end());
        if (head != frame.tiles.end()) CHECK(std::abs(head->position.x - 2.0f - expected) < 0.0001f);
        if (rod != frame.tiles.end() && rod->modelTransform) {
            CHECK(std::abs(rod->modelTransform->scale.y - 0.30f - expected) < 0.0001f);
        }
    };
    const float extensionMiddle = controls[0].startSeconds + controls[0].durationSeconds * 0.5f;
    const float fullyExtended = controls[1].startSeconds;
    const float retractionMiddle = controls[1].startSeconds + controls[1].durationSeconds * 0.5f;
    const float end = action.presentation.durationSeconds;
    const std::array samples {
        std::pair { 0.0f, 0.0f }, std::pair { extensionMiddle, 0.5f },
        std::pair { fullyExtended, 1.0f }, std::pair { retractionMiddle, 0.5f },
        std::pair { end, 0.0f },
    };
    presentation.beginAction(action, before);
    for (const auto& [time, pose] : samples) checkRenderedPose(action, before, time, pose);

    PlayerProfile profile;
    profile.setCurrentPuzzle({ 17 });
    profile.worldContext = PlayerProfile::WorldContext::Puzzle;
    profile.activePuzzle = PlayerProfile::ActivePuzzle {
        .puzzle = { 17 },
        .session = { .state = after, .undoStack = { action },
            .activeHeroController = rules::playerControllerId(after, 0) },
    };
    const auto restored = decodePlayerProfile(profile.serialize());
    CHECK(restored.activePuzzle.has_value());
    if (!restored.activePuzzle || restored.activePuzzle->session.undoStack.empty()) return;
    auto reverse = restored.activePuzzle->session.undoStack.front();
    CHECK(reverse.presentation == action.presentation);
    std::swap(reverse.before, reverse.after);
    reverse.reversed = true;
    presentation.finishAction(after);
    presentation.beginAction(reverse, after);
    for (const auto& [time, pose] : samples) checkRenderedPose(reverse, after, end - time, pose);
    CHECK(presentation.buildActionSoundCues(puzzle, reverse,
        actionLegs(&puzzle, reverse, {}, action.durationSeconds, 0.4f), {}).empty());

    // Without transition cues, preserve the old endpoint-only behavior.
    const auto legacy = presentation.buildActionPresentation(action, &puzzle);
    CHECK(std::ranges::none_of(legacy.controls,
        [cell](const auto& track) { return track.cell == cell; }));
}

void testChainedPistonStrokesShareTheirLegClockWithActorsAndSounds()
{
    TEST("chainedPistonStrokesShareTheirLegClockWithActorsAndSounds");
    constexpr GridPosition3 first { 2, 2, 1 };
    constexpr GridPosition3 second { 4, 3, 1 };
    PuzzleEditor editor;
    editor.newDocument(7, 5, false);
    CHECK(editor.setCell(first, TileType::PistonEast));
    CHECK(editor.setCell(second, TileType::PistonNorth));
    CHECK(editor.setCell({ 3, 2, 1 }, TileType::Rock));
    const auto puzzle = editor.documentToPuzzle();
    auto before = rules::initialState(puzzle);
    auto middle = before;
    auto after = before;
    CHECK(!before.movables.empty());
    if (before.movables.empty()) return;
    middle.movables[0].cell = { 4, 2, 1 };
    after.movables[0].cell = { 5, 2, 1 };
    GameplaySession::Action action {
        .before = before, .after = after, .durationSeconds = 0.4f,
    };
    const std::vector<GameState> legs { middle, after };
    // Interleave two independent devices. Their return strokes finish before
    // the next leg's actors and heads set off together.
    const std::vector<plans::PlannedAction::PistonCue> changes {
        { { first, true }, 0 }, { { second, true }, 0 },
        { { first, false }, 0 }, { { second, false }, 0 },
        { { first, true }, 1 }, { { first, false }, 1 },
    };
    GameplayPresentation presentation;
    const auto timeline = presentation.buildActionPresentation(
        action, legs, &puzzle, nullptr, 0.2f, {}, changes);
    for (const auto cell : { first, second }) {
        float previousEnd = 0.0f;
        float previousPose = 0.0f;
        std::size_t count = 0;
        for (const auto& track : timeline.controls) {
            if (track.cell != cell) continue;
            CHECK(track.startSeconds + 0.00001f >= previousEnd);
            CHECK(track.from == previousPose);
            previousEnd = track.startSeconds + track.durationSeconds;
            previousPose = track.to;
            ++count;
        }
        CHECK(count == (cell == first ? 4U : 2U));
        CHECK(previousPose == 0.0f);
        CHECK(timeline.durationSeconds >= previousEnd);
    }
    CHECK(timeline.durationSeconds > action.durationSeconds);
    const auto durations = plans::legDurations(&puzzle, before, legs, action.durationSeconds);
    CHECK(durations.size() == 2);
    const auto timedLegs = actionLegs(&puzzle, action, legs,
        action.durationSeconds, 0.2f, changes);
    CHECK(timedLegs.size() == 2);
    if (timedLegs.size() != 2 || durations.size() != 2) return;
    const float firstEnd = timedLegs[0].endSeconds;
    CHECK(std::abs(firstEnd - (durations[0] + 0.12f)) < 0.0001f);
    CHECK(std::abs(timedLegs[1].endSeconds - (durations[0] + durations[1] + 0.24f)) < 0.0001f);
    CHECK(std::abs(timeline.durationSeconds - timedLegs[1].endSeconds) < 0.0001f);
    CHECK(std::ranges::any_of(timeline.motions, [&](const auto& motion) {
        return motion.from.x == 4.0f && motion.to.x == 5.0f &&
            std::abs(motion.startSeconds - firstEnd) < 0.0001f;
    }));
    CHECK(std::ranges::any_of(timeline.controls, [&](const auto& track) {
        return track.cell == first && track.to == 1.0f &&
            std::abs(track.startSeconds - firstEnd) < 0.0001f;
    }));
    action.presentation = timeline;
    const auto sounds = presentation.buildActionSoundCues(puzzle, action, timedLegs, {});
    CHECK(std::ranges::count(sounds, GameplaySound::GateClose, &GameplaySoundCue::sound) == 3);
    CHECK(std::ranges::any_of(sounds, [&](const auto& cue) {
        return cue.sound == GameplaySound::GateClose &&
            std::abs(cue.triggerSeconds - firstEnd) < 0.0001f;
    }));
}

void testStationaryLeverActivationAnimatesItsSelfReleasingPistonCargo()
{
    TEST("stationaryLeverActivationAnimatesItsSelfReleasingPistonCargo");
    constexpr GridPosition3 base { 2, 2, 1 };
    constexpr GridPosition3 head { 3, 2, 1 };
    constexpr GridPosition3 lever { 1, 1, 1 };
    constexpr GridPosition3 destination { 4, 2, 1 };
    constexpr float stepSeconds = 0.2f;
    PuzzleEditor editor;
    editor.newDocument(6, 5, false);
    editor.setActiveLinkColor({ 0.9f, 0.3f, 0.1f });
    CHECK(editor.setCell(base, TileType::PistonEast));
    CHECK(editor.setCell(head, TileType::PressurePlate));
    CHECK(editor.setCell(head, TileType::Rock));
    CHECK(editor.setCell(lever, TileType::LeverNorth));
    const auto puzzle = editor.documentToPuzzle();
    CHECK(puzzle.pistons().size() == 1);
    if (puzzle.pistons().size() != 1) return;
    CHECK(puzzle.pistons().front().pressurePlates.size() == 2);
    auto before = rules::initialState(puzzle);
    CHECK(!before.players.empty() && before.movables.size() == 1);
    if (before.players.empty() || before.movables.size() != 1) return;
    before.players.front().cell = lever;
    CHECK(!before.pistons.front().extended);
    const auto preview = rules::previewActivation(puzzle, before);
    CHECK(preview.has_value());
    if (!preview) return;
    CHECK(preview->pistonChanges.size() == 2);
    CHECK(preview->after.movables.front().cell == destination);
    CHECK(!preview->after.pistons.front().extended);
    CHECK(preview->after.players.front().cell == lever);
    CHECK(preview->forcePushPlayers.empty() && !preview->rotatedEmitters);
    auto action = plans::fromMirrorPreview(before, *preview, stepSeconds);
    CHECK(action.durationSeconds == stepSeconds);
    std::vector<plans::PlannedAction::PistonCue> changes;
    for (const auto& change : preview->pistonChanges) changes.push_back({ change, 0 });
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(
        action, std::vector<GameState> {}, &puzzle, nullptr, stepSeconds, {}, changes);
    const auto cargo = std::ranges::find_if(action.presentation.motions, [](const auto& track) {
        return track.target.kind == EntityKind::Movable &&
            track.from == Vec3({ 3.0f, 2.0f, 1.0f }) &&
            track.to == Vec3({ 4.0f, 2.0f, 1.0f });
    });
    CHECK(cargo != action.presentation.motions.end());
    if (cargo == action.presentation.motions.end()) return;
    CHECK(cargo->durationSeconds > 0.0f);
    CHECK(cargo->durationSeconds == stepSeconds);
    std::vector<ActionControlTrack> stroke;
    for (const auto& track : action.presentation.controls) {
        if (track.cell == base) stroke.push_back(track);
    }
    CHECK(stroke.size() == 2);
    if (stroke.size() != 2) return;
    CHECK(stroke[0].from == 0.0f && stroke[0].to == 1.0f);
    CHECK(stroke[1].from == 1.0f && stroke[1].to == 0.0f);
    CHECK(stroke[0].startSeconds == cargo->startSeconds);
    CHECK(stroke[0].durationSeconds == cargo->durationSeconds);
    CHECK(stroke[1].startSeconds >= cargo->startSeconds + cargo->durationSeconds);
    presentation.beginAction(action, before);
    presentation.seekAction(action, stepSeconds * 0.5f);
    CHECK(!presentation.movables().empty());
    if (!presentation.movables().empty()) {
        CHECK(std::abs(presentation.movables().front().renderPosition.x - 3.5f) < 0.0001f);
    }
    const auto frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(), .puzzle = puzzle, .state = before,
        .projectedState = preview->after, .presentation = presentation, .settings = {},
    });
    const auto headModel = testManifest().modelIdByName("PistonHead");
    const auto visual = std::ranges::find(frame.tiles, headModel, &RenderFrameData::Tile::model);
    CHECK(visual != frame.tiles.end());
    if (visual != frame.tiles.end()) CHECK(std::abs(visual->position.x - 2.5f) < 0.0001f);
}

} // namespace

int main()
{
    testPistonsFaceTheirWorkingCellsInThumbnailsAndMaker();
    testPistonHeadAndShaftFollowRecordedExtensionAndUndo();
    testTransientPistonStrokeRendersSoundsAndRoundTripsForUndo();
    testChainedPistonStrokesShareTheirLegClockWithActorsAndSounds();
    testStationaryLeverActivationAnimatesItsSelfReleasingPistonCargo();
    testRobotEditorAndThumbnailUseFrozenDrivePose();
    testAssetPathsAreUniqueAndTidy();
    testDrawablePaletteTilesAreBaked();
    testEdgeControlsRetainAuthoredPlacementAndEnergyMaterials();
    testEdgeControlsMatchAcrossGameplayEditorPreviewAndCoveredCells();
    testRigidControlComponentsFollowPresentation();
    testLeversClickOnceInEitherDirectionAndStaySilentWhileLatched();
    testBakeFrameContainsOnlyTheSubject();
    testStudioBackdropAndLightingAreNeutral();
    testGateBakesTheClosedEnergyEffect();
    testEnemyGateBakesDistinctFramedEnergyAndFadesInGameplay();
    testGroundIsBakedThroughTheSplatPath();
    testMirrorsBakeAtTheirOwnOrientation();
    testVerticalLampsPointUpAndDown();
    testLecternsBakeAllCardinalDirections();
    testConveyorsBakeRotatedAndAtBeltHeight();
    testSubjectMatchesTheTileTheEditorDraws();
    testPortalsRetainEdgePickingAndFaceEachCardinalDirection();
    testPerspectiveIsNoStrongerThanOnARealBoard();
    testCropFramesTheSubjectCell();
    testWaterCropFillsTheIcon();

    if (failures == 0) {
        std::cout << "TileThumbnailBakeTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "TileThumbnailBakeTests: "
              << failures << " of " << checks << " checks failed\n";
    return 1;
}
