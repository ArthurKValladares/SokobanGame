#include "engine/RenderFrameBuilder.hpp"

#include "engine/Beams.hpp"
#include "engine/ElevatorVisuals.hpp"
#include "engine/PistonVisuals.hpp"
#include "engine/RenderFrameParts.hpp"
#include "engine/RobotVisuals.hpp"
#include "engine/RotatorVisuals.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/MirrorConfig.hpp"
#include "engine/render/SceneConfig.hpp"

namespace sokoban {

using namespace renderFrameParts;

namespace {

using RenderTile = RenderFrameData::Tile;

// The slab hangs from the walking plane at the top of its support cell.
RenderTile crumblingFloorVisual(TileType tile, GridPosition3 cell, const AssetManifest& manifest)
{
    constexpr float thickness = 0.14f;
    return {
        .cell = cell,
        .position = toVec2(cell),
        .color = tileColor(tile),
        .baseElevation = static_cast<float>(cell.z + 1) - thickness,
        .height = thickness,
        .showGrid = false,
        .model = manifest.modelForTile(tile),
    };
}

// Its bars are at the top of the cell, which is open below them.
RenderTile grateFloorVisual(TileType tile, GridPosition3 cell, const AssetManifest& manifest)
{
    return {
        .cell = cell,
        .position = toVec2(cell),
        .color = tileColor(tile),
        .baseElevation = static_cast<float>(cell.z),
        .height = 1.0f,
        .showGrid = false,
        .model = manifest.modelForTile(tile),
    };
}

// The model and pick volume straddle only the shared edge. Neither the scale
// nor the authored rotation of the underlying tile applies.
RenderTile fenceVisual(TileType tile, GridPosition3 cell, const AssetManifest& manifest)
{
    const Vec2 edge = toVec2(fenceEdgeOffset(tile));
    const Vec2 size = edge.x == 0.0f ? Vec2 { 1.0f, 0.10f } : Vec2 { 0.10f, 1.0f };
    return {
        .cell = cell,
        .position = {
            static_cast<float>(cell.x) + (1.0f + edge.x - size.x) * 0.5f,
            static_cast<float>(cell.y) + (1.0f + edge.y - size.y) * 0.5f,
        },
        .size = size,
        .color = tileColor(tile),
        .baseElevation = static_cast<float>(cell.z),
        .height = 0.84f,
        .showGrid = false,
        .model = manifest.modelForTile(tile),
        .modelRotationQuarterTurns = *tileTypeQuarterTurns(tile),
    };
}

struct Volume {
    float width = 1.0f;
    float height = 0.0f;
};

Volume volumeOf(TileType tile, const PresentationSettings& settings)
{
    // These models have their compact footprint and their edge placement
    // inside a unit cell.
    if (tileTypeIsButton(tile) || tileTypeIsLever(tile) ||
        tile == TileType::GemReceiver || tileTypeIsPowerup(tile)) {
        return { 1.0f, 1.0f };
    }
    if (tileTypeIsRotator(tile) || tileTypeIsLockPlate(tile)) {
        return { config::rotatorPlateWidthDepth, config::rotatorPlateHeight };
    }
    if (tileTypeIsElevator(tile)) {
        return { 1.0f, config::elevatorPlatformHeight };
    }
    if (tileTypeIsSurfaceEntity(tile)) {
        return { tileTypeIsRail(tile) ? 1.0f : settings.geometry.surfaceEntityWidthDepth,
            settings.geometry.surfaceEntityHeight };
    }
    if (tileTypeIsConveyor(tile)) {
        return { 1.0f, config::conveyorTileHeight };
    }
    const bool standsUp = tile == TileType::Ladder || tileTypeIsSolidBlock(tile) ||
        tileTypeOccupiesBoardCell(tile) || tileTypeIsMirror(tile) || tileTypeIsWardrobe(tile);
    return { 1.0f, standsUp ? 1.0f : 0.0f };
}

Vec4 colorOf(TileType tile)
{
    if (tileTypeIsElevator(tile)) {
        return elevatorPlatformColor(Puzzle::Elevator {}.color, 1.0f);
    }
    if (tileTypeIsPiston(tile)) return { 0.08f, 0.85f, 0.83f, 1.0f };
    // Their textures hold the color.
    if (tileTypeIsPlayerStart(tile) || tile == TileType::Enemy || tileTypeIsTurret(tile) ||
        tileTypeIsRobot(tile) || tile == TileType::Ladder || tile == TileType::LilyPad ||
        tileTypeIsBeamEmitter(tile) || tileTypeIsConveyor(tile)) {
        return { 1.0f, 1.0f, 1.0f, 1.0f };
    }
    if (tile == TileType::Ice) return { 1.0f, 1.0f, 1.0f, config::iceTintAlpha };
    return tileColor(tile);
}

// Many families carry an orientation in their tile type. Each rotates one
// shared model.
uint32_t modelQuarterTurns(TileType tile)
{
    if (tileTypeIsPiston(tile)) return pistonModelQuarterTurns(tile);
    for (const auto directionOf : { rules::conveyorDirectionForTile, rules::robotDirectionForTile,
             rules::beamEmitterDirectionForTile, rules::turretDirectionForTile }) {
        if (const auto direction = directionOf(tile)) return rules::facingQuarterTurns(*direction);
    }
    // The models of the others face the way that their first direction does.
    const bool turns = tileTypeIsButton(tile) || tileTypeIsLever(tile) || tileTypeIsRail(tile) ||
        tileTypeIsMirror(tile) || tileTypeIsLectern(tile);
    return turns ? *tileTypeQuarterTurns(tile) : 0;
}

std::optional<float> pickHeightOf(TileType tile)
{
    if (tileTypeIsPowerup(tile)) return 0.34f;
    if (tile == TileType::GemReceiver) return 0.14f;
    return std::nullopt;
}

RenderSurfaceEffect surfaceEffectOf(TileType tile)
{
    if (tileTypeHasSplatTop(tile)) return RenderSurfaceEffect::GroundSplat;
    return tileTypeIsPiston(tile) || tileTypeIsRotator(tile) || tileTypeIsLockPlate(tile) ||
        tile == TileType::PressurePlate || tileTypeIsButton(tile) ||
        tileTypeIsLever(tile) || tile == TileType::End || tileTypeIsMinecart(tile) ||
        tileTypeIsElevator(tile)
        ? RenderSurfaceEffect::PlateEnergy : RenderSurfaceEffect::Standard;
}

} // namespace

RenderTile tileVisual(
    TileType tile,
    GridPosition3 cell,
    const AssetManifest& manifest,
    const PresentationSettings& settings)
{
    if (tileTypeIsGround(tile)) return groundTileVisual(tile, cell, manifest, settings.tileScale(tile));
    if (tile == TileType::CrumblingFloor) return crumblingFloorVisual(tile, cell, manifest);
    if (tile == TileType::GrateFloor) return grateFloorVisual(tile, cell, manifest);
    if (tileTypeIsFence(tile)) return fenceVisual(tile, cell, manifest);

    const bool player = tileTypeIsPlayerStart(tile);
    const bool person = player || tile == TileType::Enemy;
    const bool robot = tileTypeIsRobot(tile);
    const auto [width, height] = volumeOf(tile, settings);
    const float inset = (1.0f - width) * 0.5f;
    RenderTile visual {
        .cell = cell,
        .position = toVec2(cell) + Vec2 { inset, inset },
        .size = { width, width },
        .color = colorOf(tile),
        .baseElevation = static_cast<float>(cell.z),
        .height = height,
        .pickHeight = pickHeightOf(tile),
        .blurBehind = tile == TileType::Ice || (tileTypeIsCrystal(tile) && !tileTypeIsBeamEmitter(tile)),
        .showGrid = !player && tile != TileType::LilyPad,
        .affectsCameraFit = tileTypeAffectsCameraFit(tile),
        .interactionOutline = tileTypeHasInteractionOutline(tile),
        .facetedInteractionOutline = tileTypeIsCrystal(tile),
        .model = player
            ? manifest.characterModel(characterForStartTile(tile)) : manifest.modelForTile(tile),
        .animation = person ? manifest.playerIdleAnimation()
            : robot ? robotDriveAnimation(manifest) : noAnimation,
        .animationInstanceId = person || robot ? authoredAnimationInstance(tile, cell) : uint64_t { 0 },
        .animationCrossfades = !robot,
        .modelRotationQuarterTurns = modelQuarterTurns(tile),
        .modelRotationOffsetRadians = config::mirrorModelRotationOffset(tile),
        .effect = surfaceEffectOf(tile),
        .terrain = tileTypeIsWall(tile),
        .cliffWall = tileTypeIsCliffWall(tile),
        .cliffWallVariant = cliffWallVariantFor(tile),
        .joinedWall = joinedWallFor(tile),
        .joinedWallVariant = joinedWallVariantFor(tile),
        .groundTop = tileTypeHasSplatTop(tile),
    };
    // Ladders must retain their one-unit repeat interval and wall offset.
    if (!tileTypeIsElevator(tile) && tile != TileType::Ladder) {
        applyTileScale(visual, settings.tileScale(player ? TileType::Player : tile));
    }
    if (tile == TileType::LilyPad) {
        visual.pickHeight = config::lilyPadPickHeight * visual.height;
    }
    return visual;
}

} // namespace sokoban
