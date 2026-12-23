#include "engine/RenderFrameBuilder.hpp"

#include "engine/AmbientMotes.hpp"
#include "engine/AnimationCatalog.hpp"
#include "engine/Beams.hpp"
#include "engine/GemVisuals.hpp"
#include "engine/CliffWallGeometry.hpp"
#include "engine/ControlVisuals.hpp"
#include "engine/ElevatorVisuals.hpp"
#include "engine/GateEffect.hpp"
#include "engine/GroundGeometry.hpp"
#include "engine/GroundBodyGeometry.hpp"
#include "engine/GroundTileGeometry.hpp"
#include "engine/MinecartGateVisuals.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/PistonVisuals.hpp"
#include "engine/RenderFrameParts.hpp"
#include "engine/RotatorVisuals.hpp"
#include "engine/RobotVisuals.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/MirrorConfig.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/RenderAssetRequirements.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/SelectorRenderConfig.hpp"
#include "engine/render/WaterGeometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

// The gameplay frame.
//
// Everything both builders share - water, ladders, decorations, the selector,
// the camera extent and the small shaping helpers - lives in
// RenderFrameParts.hpp. What is left here is what only gameplay does: the
// static world, actors and their animations, and the mirror preview.

namespace sokoban {

using namespace renderFrameParts;

namespace {

uint32_t movableModelQuarterTurns(const GameState::Movable& movable)
{
    if (const auto direction = rules::robotDirection(movable)) {
        return facingQuarterTurns(*direction);
    }
    if (const auto direction = rules::turretDirection(movable)) {
        return facingQuarterTurns(*direction);
    }
    if (const auto direction = rules::beamEmitterDirection(movable)) {
        return facingQuarterTurns(*direction);
    }
    return (mirrorOrientationQuarterTurns(movable.type).value_or(0) +
        static_cast<uint32_t>(movable.quarterTurns)) % 4;
}

float motionProgress(const GameplayPresentation::EntityVisual& motion)
{
    return motion.moving && motion.animationDuration > 0.0f
        ? std::clamp(motion.animationElapsed / motion.animationDuration, 0.0f, 1.0f)
        : 0.0f;
}

GridPosition3 motionEndpointCell(const GameplayPresentation::EntityVisual& motion,
    bool end)
{
    const Vec3 position = motion.moving
        ? (end ? motion.animationEnd : motion.animationStart) : motion.renderPosition;
    return { static_cast<int>(std::lround(position.x)),
        static_cast<int>(std::lround(position.y)),
        static_cast<int>(std::lround(position.z)) };
}

float lilyPadFloatingAmount(const RenderFrameBuilder::GameplayInput& input,
    std::size_t index)
{
    const auto& pad = input.state.movables[index];
    const auto& visuals = input.presentation.movables();
    const auto fromCell = index < visuals.size()
        ? motionEndpointCell(visuals[index], false) : pad.cell;
    const float before = rules::isUnfilledWater(input.puzzle, input.state, fromCell) ? 1.0f : 0.0f;
    if (index >= visuals.size() || !visuals[index].moving) return before;
    const float after = rules::isUnfilledWater(input.puzzle, input.projectedState,
        motionEndpointCell(visuals[index], true)) ? 1.0f : 0.0f;
    return before + (after - before) * motionProgress(visuals[index]);
}

std::optional<std::size_t> supportingLilyPad(
    const RenderFrameBuilder::GameplayInput& input, GridPosition3 cell, bool end)
{
    const auto& state = input.state;
    const auto& movableVisuals = input.presentation.movables();
    const auto& enemyVisuals = input.presentation.enemies();
    const auto& playerVisuals = input.presentation.players();
    const auto movableCell = [&](std::size_t index) {
        return index < movableVisuals.size()
            ? motionEndpointCell(movableVisuals[index], end) : state.movables[index].cell;
    };
    // A chained action's committed and projected cells can be many hops away
    // from the current motion. Find support at this track's endpoints instead.
    const auto support = lilyPadSupportCellFor(cell, [&](GridPosition3 below) {
        for (std::size_t index = 0; index < state.movables.size(); ++index) {
            const auto& movable = state.movables[index];
            if (!movable.dead && !movable.fallen && movableCell(index) == below)
                return movable.type;
        }
        for (std::size_t index = 0; index < state.enemies.size(); ++index) {
            const auto& enemy = state.enemies[index];
            const auto enemyCell = index < enemyVisuals.size()
                ? motionEndpointCell(enemyVisuals[index].motion, end) : enemy.cell;
            if (!enemy.dead && !enemy.fallen && enemyCell == below) return TileType::Enemy;
        }
        for (std::size_t index = 0; index < state.players.size(); ++index) {
            const auto& player = state.players[index];
            const auto playerCell = index < playerVisuals.size()
                ? motionEndpointCell(playerVisuals[index].motion, end) : player.cell;
            if (!player.dead && !player.drowned && playerCell == below) return TileType::Player;
        }
        return TileType::Air;
    });
    if (!support) return std::nullopt;
    for (std::size_t index = 0; index < state.movables.size(); ++index) {
        if (state.movables[index].type == TileType::LilyPad && movableCell(index) == *support)
            return index;
    }
    return std::nullopt;
}

float riderElevationOffset(const RenderFrameBuilder::GameplayInput& input,
    const GameplayPresentation::EntityVisual& motion)
{
    const auto offsetFor = [&](GridPosition3 supportCell, bool end) {
        // Walking on and off the shallow platform blends the height of its
        // deck. During the ride both motion endpoints share the lift's cell.
        for (const auto& lift : input.presentation.elevators()) {
            if (motionEndpointCell(lift, end) == supportCell) {
                return config::elevatorPlatformHeight;
            }
        }
        float offset = 0.0f;
        while (const auto index = supportingLilyPad(input, supportCell, end)) {
            if (*index >= input.state.movables.size() ||
                *index >= input.presentation.movables().size()) break;
            const Vec3 padPosition = input.presentation.movables()[*index].renderPosition;
            const float floating = lilyPadFloatingAmount(input, *index);
            offset += -1.0f + config::lilyPadRideHeight + floating *
                (-config::waterDepthBelowGround + lilyPadBob({ padPosition.x, padPosition.y },
                    input.presentation.worldAnimationTimeSeconds()));
            supportCell = motionEndpointCell(input.presentation.movables()[*index], end);
        }
        return offset;
    };
    const auto startCell = motionEndpointCell(motion, false);
    const float start = offsetFor(startCell, false);
    const float end = offsetFor(motionEndpointCell(motion, true), true);
    const float progress = motionProgress(motion);
    if (motion.moving && std::abs(end - start) > 0.0001f) {
        // Boarding may step up one logical cell even though the thin leaf is
        // just below the bank. Blend the actual support heights so the grid's
        // horizontal-then-vertical track cannot dip the rider under water.
        const float heightFrom = motion.animationStart.z + start;
        const float heightTo = motion.animationEnd.z + end;
        // Boarding can also be a stone's arced hop. Keep only its authored
        // lift while collapsing the leaf's extra logical layer to its surface.
        const float arcLift = 4.0f * motion.arcHeight * progress * (1.0f - progress);
        return heightFrom + (heightTo - heightFrom) * progress -
            motion.renderPosition.z + arcLift;
    }
    return start + (end - start) * progress;
}

RenderAnimation manifestAnimationForUse(
    const AssetManifest& manifest,
    AnimationUse use)
{
    switch (use) {
    case AnimationUse::PlayerIdle:
    case AnimationUse::EnemyIdle:
        return manifest.playerIdleAnimation();
    case AnimationUse::PlayerMove:
        return manifest.playerMoveAnimation();
    case AnimationUse::PlayerPush:
        return manifest.playerPushAnimation();
    case AnimationUse::PlayerPull:
        return manifest.playerPullAnimation();
    case AnimationUse::PlayerDeath:
        return manifest.playerDeathAnimation();
    case AnimationUse::PlayerDeadIdle:
        return manifest.playerDeadIdleAnimation();
    case AnimationUse::EnemyAttack:
        return manifest.enemyAttackAnimation();
    default:
        return noAnimation;
    }
}

struct StaticRenderCell {
    TileType tile = TileType::Ground;
    bool showGrid = true;
    Vec2 size { 1.0f, 1.0f };
    Vec2 positionOffset {};
    float baseElevation = 0.0f;
    float height = 0.0f;
    uint32_t modelRotationQuarterTurns = 0;
    // Extra yaw on top of the tile's own orientation, e.g. a mirror part-way
    // through a rotator's quarter turn.
    float modelRotationOffsetRadians = 0.0f;
    std::optional<RenderModel> modelOverride;
    std::optional<Vec4> colorOverride;
    float gateOpenness = 0.0f;
    uint64_t renderableId = 0;
    float robotDriveTimeSeconds = 0.0f;
};

void appendControlComponents(
    RenderFrameData& frame, const RenderFrameBuilder::GameplayInput& input)
{
    constexpr float halfPi = 1.57079632679489661923f;
    constexpr float leverSwing = 40.0f * halfPi / 90.0f;
    constexpr float buttonPress = 0.024f * 0.7071067811865475244f;
    const std::size_t originalTileCount = frame.tiles.size();
    for (std::size_t index = 0; index < originalTileCount; ++index) {
        const RenderFrameData::Tile original = frame.tiles[index];
        if (original.pickOnly || original.isEditorPreview || original.modelTransform ||
            original.effect != RenderSurfaceEffect::PlateEnergy) {
            continue;
        }
        const auto control = input.puzzle.plateAt(original.cell);
        if (!control) {
            continue;
        }
        const auto parts = controlModelParts(input.manifest, *control);
        if (!parts) {
            continue;
        }
        const bool lever = tileTypeIsLever(*control);
        const auto leverOn = lever ? input.manifest.findModelIdByName("LeverOn")
                                   : std::nullopt;
        const bool combinedPose = original.model == input.manifest.modelForTile(*control) ||
            (leverOn && original.model == *leverOn);
        if (!combinedPose) {
            continue;
        }
        const float settledActivation = tileTypeIsButton(*control) ? 0.0f
            : rules::isPressurePlateActive(input.puzzle, input.state, original.cell) ? 1.0f : 0.0f;
        const float activation = std::clamp(
            input.presentation.controlActivation(original.cell).value_or(settledActivation),
            0.0f, 1.0f);
        Vec3 pivot {};
        Vec3 movement {};
        if (lever) {
            pivot = { 0.5f, 0.20f, 0.135f };
        } else if (tileTypeIsButton(*control)) {
            movement = { 0.0f, -buttonPress * activation, -buttonPress * activation };
        } else {
            movement.z = -0.30f * activation;
        }
        const ModelTransformPoints transform = IsoScenePreparer::modelTransformPoints(original);
        const Vec3 xAxis = subtract(transform.xPoint, transform.origin);
        const Vec3 yAxis = subtract(transform.yPoint, transform.origin);
        const Vec3 zAxis = subtract(transform.zPoint, transform.origin);
        const Vec3 translatedPivot = add(pivot, movement);
        const Vec3 worldPivot = add(transform.origin,
            add(add(multiply(xAxis, translatedPivot.x), multiply(yAxis, translatedPivot.y)),
                multiply(zAxis, translatedPivot.z)));

        frame.tiles[index].model = parts->base;
        RenderFrameData::Tile moving = original;
        moving.model = parts->moving;
        // The base retains the logical cell's hit box and camera extent.
        // Different component model ids distinguish their retained renderables.
        moving.pickable = false;
        moving.affectsCameraFit = false;
        moving.modelTransform = RenderFrameData::ModelTransform {
            .translation = worldPivot,
            .rotationRadians = { 0.0f, lever ? leverSwing * activation : 0.0f,
                static_cast<float>(original.modelRotationQuarterTurns % 4) * halfPi +
                    original.modelRotationOffsetRadians },
            .scale = { original.size.x, original.size.y, original.height },
            .pivot = pivot,
        };
        frame.tiles.push_back(moving);
    }
}

StaticRenderCell staticRenderCellFor(
    const Puzzle& puzzle,
    uint32_t x,
    uint32_t y,
    uint32_t z,
    std::optional<TileType> fallenTile,
    float surfaceEntityHeight,
    float surfaceEntitySize,
    uint32_t playerFacingQuarterTurns)
{
    const TileType tile = fallenTile.value_or(puzzle.tileAt(x, y, z));
    const bool surfaceEntity = tileTypeIsSurfaceEntity(tile);
    const bool edgeControl = tileTypeIsButton(tile) || tileTypeIsLever(tile);
    const uint32_t edgeControlQuarterTurns = tileTypeIsLever(tile)
        ? leverOrientationQuarterTurns(tile).value_or(0)
        : buttonOrientationQuarterTurns(tile).value_or(0);
    const bool rail = tileTypeIsRail(tile);
    const bool conveyor = tileTypeIsConveyor(tile);
    const bool submergedEntity = fallenTile.has_value();
    const float centeredOffset = (1.0f - surfaceEntitySize) * 0.5f;
    return {
        .tile = tile,
        .showGrid = !tileTypeIsPlayerStart(tile),
        // Edge controls and their pedestals are authored in
        // tile coordinates; a unit transform retains that offset and shape.
        .size = rail || edgeControl
            ? Vec2 { 1.0f, 1.0f }
            : surfaceEntity
            ? Vec2 { surfaceEntitySize, surfaceEntitySize }
            : Vec2 { 1.0f, 1.0f },
        .positionOffset = surfaceEntity && !rail && !edgeControl
            ? Vec2 { centeredOffset, centeredOffset }
            : Vec2 {},
        .baseElevation = static_cast<float>(z) -
            (submergedEntity ? config::sunkenMovableDepthBelowGround : 0.0f),
        .height = edgeControl
            ? 1.0f
            : surfaceEntity
            ? surfaceEntityHeight
            : (conveyor
                    ? config::conveyorTileHeight
                    : (tileTypeIsSolidBlock(tile) ||
                              tileTypeOccupiesBoardCell(tile) ||
                              tileTypeIsMirror(tile) ||
                              tileTypeIsWardrobe(tile)
                            ? 1.0f
                            : 0.0f)),
        .modelRotationQuarterTurns = edgeControl
            ? edgeControlQuarterTurns
            : tileTypeIsPlayerStart(tile)
            ? playerFacingQuarterTurns
            : (rules::conveyorDirectionForTile(tile)
                    ? facingQuarterTurns(*rules::conveyorDirectionForTile(tile))
                    : rules::robotDirectionForTile(tile)
                    ? facingQuarterTurns(*rules::robotDirectionForTile(tile))
                    : rules::beamEmitterDirectionForTile(tile)
                    ? facingQuarterTurns(*rules::beamEmitterDirectionForTile(tile))
                    : (rules::turretDirectionForTile(tile)
                            ? facingQuarterTurns(
                                  *rules::turretDirectionForTile(tile))
                            : railOrientationQuarterTurns(tile).value_or(
                                  mirrorOrientationQuarterTurns(tile).value_or(
                                      lecternOrientationQuarterTurns(tile).value_or(0))))),
    };
}

struct MirrorRenderSegment {
    Vec3 from {};
    Vec3 to {};
    float opacity = 1.0f;
};

Vec3 toRenderPoint(GridPosition3 point, GridPosition edge = {})
{
    return {
        static_cast<float>(point.x) + static_cast<float>(edge.x) * 0.5f,
        static_cast<float>(point.y) + static_cast<float>(edge.y) * 0.5f,
        static_cast<float>(point.z),
    };
}

Vec3 interpolate(Vec3 from, Vec3 to, float amount)
{
    return {
        from.x + (to.x - from.x) * amount,
        from.y + (to.y - from.y) * amount,
        from.z + (to.z - from.z) * amount,
    };
}

void appendMirrorBeamRibbons(
    RenderFrameData& frame,
    const MirrorRenderSegment& segment,
    float width,
    Vec4 color)
{
    const Vec2 from {
        segment.from.x + 0.5f,
        segment.from.y + 0.5f,
    };
    const Vec2 to {
        segment.to.x + 0.5f,
        segment.to.y + 0.5f,
    };
    const Vec2 delta { to.x - from.x, to.y - from.y };
    const float length = std::sqrt(delta.x * delta.x + delta.y * delta.y);
    if (length <= 0.0001f) {
        return;
    }

    const Vec2 perpendicular {
        -delta.y / length * width * 0.5f,
        delta.x / length * width * 0.5f,
    };
    const float fromHeight = segment.from.z + config::mirrorBeamElevation;
    const float toHeight = segment.to.z + config::mirrorBeamElevation;
    auto appendFace = [&](std::array<Vec3, 4> vertices) {
        frame.isoFaces.push_back({
            .vertices = vertices,
            .color = color,
            .effect = RenderSurfaceEffect::MirrorEnergy,
            .translucent = true,
            .castsShadows = false,
        });
    };
    // Crossed, uncapped ribbons leave room for the shader's feathered wisps
    // without the bright end walls of a translucent box. Every ribbon's U
    // axis runs from source to destination and V runs across its full width.
    // Keep each leg as one quad so the flowing pattern has no internal seams.
    appendFace({
        Vec3 { from.x - perpendicular.x, from.y - perpendicular.y, fromHeight },
        Vec3 { to.x - perpendicular.x, to.y - perpendicular.y, toHeight },
        Vec3 { to.x + perpendicular.x, to.y + perpendicular.y, toHeight },
        Vec3 { from.x + perpendicular.x, from.y + perpendicular.y, fromHeight },
    });
    const float halfHeight = width * 0.5f;
    appendFace({
        Vec3 { from.x, from.y, fromHeight - halfHeight },
        Vec3 { to.x, to.y, toHeight - halfHeight },
        Vec3 { to.x, to.y, toHeight + halfHeight },
        Vec3 { from.x, from.y, fromHeight + halfHeight },
    });
}

bool sameUndirectedSegment(
    const MirrorRenderSegment& left,
    const MirrorRenderSegment& right)
{
    auto samePoint = [](Vec3 first, Vec3 second) {
        return std::abs(first.x - second.x) < 0.0001f &&
            std::abs(first.y - second.y) < 0.0001f &&
            std::abs(first.z - second.z) < 0.0001f;
    };
    return (samePoint(left.from, right.from) &&
               samePoint(left.to, right.to)) ||
        (samePoint(left.from, right.to) &&
            samePoint(left.to, right.from));
}

void appendCrumblingFloor(RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input, GridPosition3 position)
{
    const auto age = input.presentation.floorBreakAge(position);
    if (age ? *age >= GameplayPresentation::floorBreakDuration
            : rules::liveTileAt(input.puzzle, input.state, position) != TileType::CrumblingFloor) {
        return;
    }
    auto slab = tileVisual(TileType::CrumblingFloor, position, input.manifest, input.settings);
    if (age && *age > 0.0f) {
        // Only falling slabs need a skin. Both views use the same mesh so
        // the shards separate precisely along the intact tile's cracks.
        const auto shards = input.manifest.findModelIdByName("CrumblingFloorShards");
        if (!shards) return;
        slab.model = *shards;
        slab.animation = input.manifest.animationIdByName("FloorCrumble");
        slab.animationInstanceId = authoredAnimationInstance(TileType::CrumblingFloor, position);
        slab.animationTimeSeconds = *age;
        slab.animationLoops = false;
        slab.animationCrossfades = false;
        slab.pickable = false;
        slab.affectsCameraFit = false;
    }
    frame.tiles.push_back(slab);
}

template <typename CellAt>
void appendStaticTiles(
    RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input,
    CellAt cellAt)
{
    const auto& puzzle = input.puzzle;
    const auto& manifest = input.manifest;
    for (uint32_t z = 0; z < puzzle.depth(); ++z) {
        for (uint32_t y = 0; y < puzzle.height(); ++y) {
            for (uint32_t x = 0; x < puzzle.width(); ++x) {
                const StaticRenderCell cell = cellAt(x, y, z);
                if (cell.tile == TileType::CrumblingFloor) {
                    appendCrumblingFloor(frame, input,
                        { static_cast<int>(x), static_cast<int>(y), static_cast<int>(z) });
                    continue;
                }
                if (cell.tile == TileType::MinecartGate) {
                    const GridPosition3 position {
                        static_cast<int>(x), static_cast<int>(y), static_cast<int>(z),
                    };
                    appendMinecartGateVisual(frame, position,
                        puzzle.plateAt(position).value_or(TileType::Air),
                        cell.gateOpenness, 1.0f, false, puzzle.tileRotationQuarterTurns(position));
                    continue;
                }
                if (cell.tile == TileType::Air ||
                    cell.tile == TileType::Ladder ||
                    tileTypeIsWater(cell.tile) ||
                    tileTypeIsGate(cell.tile) ||
                    tileTypeIsRotator(cell.tile) ||
                    tileTypeIsLockPlate(cell.tile) ||
                    tileTypeIsPiston(cell.tile) ||
                    cell.tile == TileType::GemReceiver ||
                    tileTypeIsPowerup(cell.tile) ||
                    tileTypeIsElevator(cell.tile) ||
                    tileTypeIsMinecart(cell.tile)) {
                    // Gates, rotators and moving platforms are drawn by
                    // their own passes.
                    continue;
                }
                const RenderModel model = cell.modelOverride.value_or(
                    manifest.modelForTile(cell.tile));
                RenderFrameData::Tile renderTile {
                    .cell = {
                        static_cast<int>(x),
                        static_cast<int>(y),
                        static_cast<int>(z),
                    },
                    .position = {
                        static_cast<float>(x) + cell.positionOffset.x,
                        static_cast<float>(y) + cell.positionOffset.y,
                    },
                    .size = cell.size,
                    .color = cell.colorOverride.value_or(
                        tileTypeIsPlayerStart(cell.tile)
                            ? Vec4 { 1.0f, 1.0f, 1.0f, 1.0f }
                            : tileColor(cell.tile)),
                    .baseElevation = cell.baseElevation,
                    .height = cell.height,
                    .showGrid = cell.showGrid,
                    .affectsCameraFit =
                        tileTypeAffectsCameraFit(cell.tile),
                    .interactionOutline = tileTypeHasInteractionOutline(cell.tile),
                    .model = model,
                    .renderableId = cell.renderableId,
                    .modelRotationQuarterTurns = cell.modelRotationQuarterTurns,
                    .modelRotationOffsetRadians =
                        cell.modelRotationOffsetRadians +
                        (tileTypeIsMirror(cell.tile)
                                ? config::mirrorModelRotationOffsetRadians
                                : 0.0f),
                    // Procedural ground tops blend grass/rock through the
                    // splat map; modelled tiles keep their own materials.
                    .effect = tileTypeHasSplatTop(cell.tile)
                        ? RenderSurfaceEffect::GroundSplat
                        : (cell.tile == TileType::PressurePlate ||
                              tileTypeIsButton(cell.tile) || tileTypeIsLever(cell.tile) ||
                              cell.tile == TileType::End)
                        ? RenderSurfaceEffect::PlateEnergy
                        : RenderSurfaceEffect::Standard,
                    .groundRockVariant = groundRockVariantFor(cell.tile),
                    .groundModule = tileTypeIsGround(cell.tile) && !model.isCube() &&
                        authoredGroundTileVariant(manifest.model(model)).has_value(),
                    .cliffWall = tileTypeIsCliffWall(cell.tile),
                    .cliffWallVariant = cliffWallVariantFor(cell.tile),
                    .joinedWall = joinedWallFor(cell.tile),
                    .joinedWallVariant = joinedWallVariantFor(cell.tile),
                    .groundTop = tileTypeHasSplatTop(cell.tile),
                };
                if (tileTypeIsRobot(cell.tile)) {
                    renderTile.animation = robotDriveAnimation(manifest);
                    renderTile.animationInstanceId = cell.renderableId != 0
                        ? cell.renderableId : authoredAnimationInstance(cell.tile, renderTile.cell);
                    renderTile.animationCrossfades = false;
                    renderTile.animationTimeSeconds = cell.robotDriveTimeSeconds;
                }
                applyTileScale(renderTile, input.settings.tileScale(cell.tile));
                if (tileTypeIsPortal(cell.tile)) {
                    appendPortalVisual(
                        frame,
                        renderTile,
                        cell.tile,
                        input.presentation.worldAnimationTimeSeconds(),
                        manifest.findTextureIdByName(
                            config::turretGlowTextureName));
                } else {
                    frame.tiles.push_back(renderTile);
                }
            }
        }
    }
}

// Extracts the yaw from a rotation that is known to be about z only, which
// is what actor facing is. Not valid for a general orientation.
float yawRadians(Quat orientation)
{
    return 2.0f * std::atan2(orientation.z, orientation.w);
}

// How far the in-flight actions have progressed, eased. There is no single
// action clock once actions overlap, so this follows the furthest-along
// moving entity for rotator turns.
float inFlightActionProgress(const RenderFrameBuilder::GameplayInput& input)
{
    float actionProgress = 0.0f;
    const auto includeProgress = [&](const GameplayPresentation::EntityVisual& visual) {
        if (visual.moving && visual.animationDuration > 0.0f) {
            actionProgress = std::max(
                actionProgress,
                std::clamp(
                    visual.animationElapsed / visual.animationDuration,
                    0.0f,
                    1.0f));
        }
    };
    for (const GameplayPresentation::PlayerVisual& player :
         input.presentation.players()) {
        includeProgress(player.motion);
    }
    for (const GameplayPresentation::EntityVisual& movable :
         input.presentation.movables()) {
        includeProgress(movable);
    }
    for (const GameplayPresentation::EnemyVisual& enemy :
         input.presentation.enemies()) {
        includeProgress(enemy.motion);
    }
    return actionProgress * actionProgress * (3.0f - 2.0f * actionProgress);
}

// Signed clockwise quarter turns from `from` to `to`: -1, 0, 1 or 2.
int quarterTurnDelta(uint8_t from, uint8_t to)
{
    const int delta = ((static_cast<int>(to) - static_cast<int>(from)) % 4 + 4) % 4;
    return delta == 3 ? -1 : delta;
}

template <typename Entity>
int quarterTurnDeltaAt(
    const std::vector<Entity>& committed,
    const std::vector<Entity>& projected,
    std::size_t index)
{
    if (index >= committed.size() || index >= projected.size()) {
        return 0;
    }
    return quarterTurnDelta(
        committed[index].quarterTurns, projected[index].quarterTurns);
}

// The quarter turns an in-flight action is applying to whatever will stand on
// `cell` once it commits. Zero when nothing there is being turned.
int quarterTurnsInFlightAt(
    const RenderFrameBuilder::GameplayInput& input,
    GridPosition3 cell)
{
    const GameState& committed = input.state;
    const GameState& projected = input.projectedState;
    for (std::size_t i = 0; i < projected.players.size(); ++i) {
        if (projected.players[i].cell == cell && !projected.players[i].dead) {
            if (const int delta = quarterTurnDeltaAt(
                    committed.players, projected.players, i)) {
                return delta;
            }
        }
    }
    for (std::size_t i = 0; i < projected.movables.size(); ++i) {
        const GameState::Movable& movable = projected.movables[i];
        if (movable.cell == cell && !movable.fallen && !movable.dead) {
            if (const int delta = quarterTurnDeltaAt(
                    committed.movables, projected.movables, i)) {
                return delta;
            }
        }
    }
    for (std::size_t i = 0; i < projected.enemies.size(); ++i) {
        const GameState::Enemy& enemy = projected.enemies[i];
        if (enemy.cell == cell && !enemy.fallen && !enemy.dead) {
            if (const int delta = quarterTurnDeltaAt(
                    committed.enemies, projected.enemies, i)) {
                return delta;
            }
        }
    }
    return quarterTurnDelta(
        rules::mirrorQuarterTurnsAt(committed, cell),
        rules::mirrorQuarterTurnsAt(projected, cell));
}

uint64_t actorAnimationInstance(EntityTarget target)
{
    return target.id;
}

uint64_t mirrorGhostAnimationInstance(std::size_t resultPlayerIndex)
{
    return (uint64_t { 1 } << 62) |
        (static_cast<uint64_t>(resultPlayerIndex) + 1);
}

std::size_t primaryPlayerIndex(
    const RenderFrameBuilder::GameplayInput& input)
{
    if (input.activeHeroController != invalidEntityId) {
        for (std::size_t i = 0; i < input.state.players.size(); ++i) {
            if (rules::playerControllerId(input.state, i) ==
                input.activeHeroController) {
                return i;
            }
        }
    }
    return 0;
}

RenderFrameData initializeGameplayFrame(
    const RenderFrameBuilder::GameplayInput& input,
    FrameArena* arena = nullptr)
{
    const std::size_t primaryIndex = primaryPlayerIndex(input);
    const auto& primaryPlayerVisual =
        input.presentation.players().at(primaryIndex);
    RenderFrameData frame = arena != nullptr
        ? RenderFrameData(*arena)
        : RenderFrameData {};
    frame.viewMode = RenderViewMode::Isometric3D;
    const CameraAngles angles = input.puzzle.cameraAngles().value_or(CameraAngles {});
    frame.cameraPitchDegrees = input.cameraPitchDegrees.value_or(angles.pitchDegrees);
    frame.cameraYawDegrees = input.cameraYawDegrees.value_or(angles.yawDegrees);
    frame.lighting = input.settings.renderLighting(
        input.overworldLighting ? input.overworldLighting : input.puzzle.lighting(), input.moodLibrary);
    applyLevelBackground(
        frame,
        input.overworldLevelType.value_or(input.puzzle.levelType()),
        input.overworldIslandBiome.value_or(input.puzzle.islandBiome()),
        input.worldGridBackgroundIslands
            ? std::nullopt
            : std::optional<std::span<const BackgroundIsland>> { input.puzzle.backgroundIslands() },
        input.manifest);
    frame.gridOverlay = input.settings.renderGridOverlay();
    frame.outputTransform = input.settings.renderOutputTransform();
    frame.waterRendering = input.settings.renderWater(
        input.overworldWaterLook ? input.overworldWaterLook : input.puzzle.waterLook());
    frame.boardWidth = input.puzzle.width();
    frame.boardHeight = input.puzzle.height();
    frame.boardDepth = input.puzzle.depth();
    const std::optional<RenderFrameData::CameraExtent> gameplayExtent =
        gameplayExtentForTiles(
        input.puzzle.width(),
        input.puzzle.height(),
        input.puzzle.depth(),
        [&](uint32_t x, uint32_t y, uint32_t z) {
            return input.puzzle.authoredTileAt(x, y, z);
        });
    std::optional<RenderFrameData::CameraExtent> authoredGameplayExtent =
        gameplayExtent;
    for (const Puzzle::PlayerStart& player : input.puzzle.playerStarts()) {
        includeCameraCell(authoredGameplayExtent, player.position);
    }
    for (const Puzzle::MovableTile& movable : input.puzzle.movableTiles()) {
        includeCameraCell(authoredGameplayExtent, movable.position);
    }
    for (GridPosition3 enemy : input.puzzle.enemyStarts()) {
        includeCameraCell(authoredGameplayExtent, enemy);
    }
    for (const auto& fence : input.puzzle.fences()) {
        includeCameraCell(authoredGameplayExtent, fence.cell);
    }
    for (const auto& elevator : input.puzzle.elevators()) {
        for (int z : elevator.levels) {
            includeCameraCell(authoredGameplayExtent, { elevator.cell.x, elevator.cell.y, z });
        }
    }
    if (input.puzzle.zoom()) {
        authoredGameplayExtent = RenderFrameBuilder::cameraExtent(*input.puzzle.zoom());
    }
    frame.waterGridBounds = waterGridBoundsFor(authoredGameplayExtent);
    frame.cameraExtent = authoredGameplayExtent.value_or(
        RenderFrameData::CameraExtent {});
    if (input.cameraExtent) {
        frame.cameraExtent = input.cameraExtent;
    }
    frame.cameraExtentTransitionTarget =
        input.cameraExtentTransitionTarget;
    frame.cameraExtentTransitionProgress =
        input.cameraExtentTransitionProgress;
    frame.cameraOffset = input.cameraOffset;
    frame.groundSplat = groundSplatTextures(input.manifest,
        input.useNumberedGroundMaps ? input.puzzleId : std::nullopt);
    frame.groundRockSideTexture = input.manifest.findTextureIdByName(groundRockSideTextureName);
    for (const RenderFrameBuilder::GameplayInput::GroundSplatRegion& source :
         input.groundSplatRegions) {
        if (frame.groundSplatRegionCount >=
            RenderFrameData::groundSplatRegionCapacity) {
            break;
        }
        frame.groundSplatRegions[frame.groundSplatRegionCount++] = {
            .origin = source.origin,
            .width = source.width,
            .height = source.height,
            .textures = groundSplatTexturesForOverworldScreen(
                [&input](std::string_view name) {
                    return input.manifest.findTextureIdByName(name);
                },
                source.screenId, input.useNumberedGroundMaps),
        };
    }
    frame.waterAnimationTimeSeconds =
        input.presentation.worldAnimationTimeSeconds();
    frame.effectAnimationTimeSeconds =
        input.presentation.worldAnimationTimeSeconds();
    frame.animationTransitionTimeSeconds =
        input.presentation.animationTransitionTimeSeconds();
    frame.playerPosition = {
        primaryPlayerVisual.motion.renderPosition.x,
        primaryPlayerVisual.motion.renderPosition.y,
    };
    return frame;
}

void appendSelectors(
    RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input)
{
    for (const Puzzle::PuzzleSelector& selector : input.puzzle.selectors()) {
        if (input.visibleCell && !input.visibleCell(selector.cell)) {
            continue;
        }
        appendSelector(
            frame,
            selector,
            input.manifest,
            input.selectorState,
            false,
            false,
            input.selectorInstanceState ? input.selectorInstanceState(selector) : std::nullopt);
    }
}

// Resolve water boundaries against the full board, even for a partial view.
void appendGameplayWaterAndShorelines(
    RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input,
    const GameState& state)
{
    auto boardTileAt = [&](GridPosition3 position) {
        if (!input.puzzle.inBounds(position)) {
            return TileType::Air;
        }
        const auto tile = input.puzzle.tileAt(static_cast<uint32_t>(position.x),
            static_cast<uint32_t>(position.y), static_cast<uint32_t>(position.z));
        // Only spent slabs alter the static shoreline. Keep the authored
        // water and ladder queries independent of moving platform positions.
        return tile == TileType::CrumblingFloor
            ? rules::liveTileAt(input.puzzle, state, position) : tile;
    };
    auto gameplayShorelineAt = [&](GridPosition3 position) {
        if (!input.puzzle.inBounds(position)) {
            return false;
        }
        const TileType tile = boardTileAt(position);
        return tileTypeIsSolidBlock(tile);
    };
    // Filled water still surrounds the sunken object. It blocks gameplay
    // currents, so use still water when resolving visible stream connections.
    auto surfaceTileAt = [&](GridPosition3 position) {
        const TileType tile = boardTileAt(position);
        if (tileTypeIsWaterStream(tile) &&
            !rules::isUnfilledWater(input.puzzle, state,
                { position.x, position.y, position.z + 1 })) {
            return TileType::Water;
        }
        return tile;
    };
    for (uint32_t z = 0; z < input.puzzle.depth(); ++z) {
        for (uint32_t y = 0; y < input.puzzle.height(); ++y) {
            for (uint32_t x = 0; x < input.puzzle.width(); ++x) {
                const GridPosition3 waterCell {
                    static_cast<int>(x),
                    static_cast<int>(y),
                    static_cast<int>(z),
                };
                if ((!input.visibleCell || input.visibleCell(waterCell)) &&
                    tileTypeIsWater(boardTileAt(waterCell))) {
                    appendWaterCellSurface(
                        frame,
                        waterCell,
                        false,
                        shorelineMaskForWaterCell(
                            waterCell,
                            gameplayShorelineAt),
                        true,
                        waterStreamFlowForCell(waterCell, surfaceTileAt),
                        streamBoundaryMaskForWaterCell(waterCell,
                            surfaceTileAt(waterCell), surfaceTileAt));
                }
            }
        }
    }
    for (auto& water : frame.waterSurfaces) {
        appendWaterCellEdges(frame, water, [&](GridPosition3 adjacent) {
            if (!input.puzzle.inBounds(adjacent) &&
                input.puzzle.waterLayer() == static_cast<uint32_t>(adjacent.z)) {
                return TileType::Water;
            }
            return boardTileAt(adjacent);
        });
    }
    if (input.puzzle.waterLayer() && !input.visibleCell) {
        appendUnboundedWaterExterior(
            frame,
            input.puzzle.width(),
            input.puzzle.height(),
            *input.puzzle.waterLayer(),
            false,
            gameplayShorelineAt);
    }
    setWaterOffshoreDistances(frame, gameplayShorelineAt);

    for (uint32_t z = 0; z < input.puzzle.depth(); ++z) {
        for (uint32_t y = 0; y < input.puzzle.height(); ++y) {
            for (uint32_t x = 0; x < input.puzzle.width(); ++x) {
                const GridPosition3 cell {
                    static_cast<int>(x),
                    static_cast<int>(y),
                    static_cast<int>(z),
                };
                if (input.visibleCell && !input.visibleCell(cell)) {
                    continue;
                }
                appendLadderSegmentsForCell(
                    frame,
                    cell,
                    boardTileAt,
                    input.manifest);
            }
        }
    }
}

// Units standing on a plate leave it in the board grid, where the static pass
// draws it. Carts and minecart gates retain their covered rail in metadata,
// so it is drawn here. Rotators draw from their records.
void appendCoveredStaticSurfaces(
    RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input)
{
    for (const Puzzle::Plate& plate : input.puzzle.coveredPlates()) {
        const GridPosition3 cell = plate.cell;
        const bool edgeControl = tileTypeIsButton(plate.tile) || tileTypeIsLever(plate.tile);
        const uint32_t edgeControlQuarterTurns = tileTypeIsLever(plate.tile)
            ? leverOrientationQuarterTurns(plate.tile).value_or(0)
            : buttonOrientationQuarterTurns(plate.tile).value_or(0);
        const float size = tileTypeIsRail(plate.tile) || edgeControl
            ? 1.0f
            : input.settings.geometry.surfaceEntityWidthDepth;
        const float offset = (1.0f - size) * 0.5f;
        const TileType occupant = input.puzzle.tileAt(
            static_cast<uint32_t>(cell.x),
            static_cast<uint32_t>(cell.y),
            static_cast<uint32_t>(cell.z));
        if (tileTypeIsRotator(plate.tile) || tileTypeIsLockPlate(plate.tile) ||
            plate.tile == TileType::GemReceiver ||
            (input.visibleCell && !input.visibleCell(cell)) ||
            (!tileTypeIsMinecart(occupant) && occupant != TileType::MinecartGate)) {
            continue;
        }
        Vec4 color = tileColor(plate.tile);
        if (tileTypeIsSignalSource(plate.tile)) {
            if (const std::optional<Vec3> linkColor =
                    input.puzzle.pressurePlateLinkColor(cell)) {
                // A cart holds pressure plates down, but buttons glow fully
                // only during a pulse, just as they do in the static pass.
                const float strength = rules::isPressurePlateActive(
                    input.puzzle, input.state, cell) ? 1.0f : 0.42f;
                color = { linkColor->x * strength, linkColor->y * strength,
                    linkColor->z * strength, 1.0f };
            }
        }
        RenderFrameData::Tile renderTile {
            .cell = cell,
            .position = {
                static_cast<float>(cell.x) + offset,
                static_cast<float>(cell.y) + offset,
            },
            .size = { size, size },
            .color = color,
            .baseElevation = static_cast<float>(cell.z),
            .height = edgeControl ? 1.0f : input.settings.geometry.surfaceEntityHeight,
            .interactionOutline = tileTypeHasInteractionOutline(plate.tile),
            .model = tileTypeIsLever(plate.tile) &&
                    std::ranges::find(input.state.activeLevers, cell) != input.state.activeLevers.end()
                ? input.manifest.findModelIdByName("LeverOn").value_or(
                      input.manifest.modelForTile(plate.tile))
                : input.manifest.modelForTile(plate.tile),
            .modelRotationQuarterTurns =
                edgeControl ? edgeControlQuarterTurns
                            : railOrientationQuarterTurns(plate.tile).value_or(0),
            .effect = (plate.tile == TileType::PressurePlate || edgeControl ||
                          plate.tile == TileType::End)
                ? RenderSurfaceEffect::PlateEnergy
                : RenderSurfaceEffect::Standard,
        };
        applyTileScale(renderTile, input.settings.tileScale(plate.tile));
        if (tileTypeIsPortal(plate.tile)) {
            if (const auto* portal = input.puzzle.portalAt(cell)) {
                renderTile.color = {
                    portal->color.x, portal->color.y, portal->color.z, 1.0f
                };
            }
            appendPortalVisual(
                frame,
                renderTile,
                plate.tile,
                input.presentation.worldAnimationTimeSeconds(),
                input.manifest.findTextureIdByName(
                    config::turretGlowTextureName));
        } else {
            frame.tiles.push_back(renderTile);
        }
    }
}

void appendElevatorLandingMarks(RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input, const Puzzle::Elevator& elevator,
    float platformHeight)
{
    const GridPosition3 cell = elevator.cell;
    // Mark the empty landing with four open corners. Keep the shaft
    // transparent so a player on the lower stop remains visible.
    for (int z : elevator.levels) {
        const GridPosition3 stop { cell.x, cell.y, z };
        if (std::abs(platformHeight - static_cast<float>(z)) < config::elevatorPlatformHeight ||
            (input.visibleCell && !input.visibleCell(stop))) continue;
        constexpr float length = 0.22f, width = 0.05f;
        for (int corner = 0; corner < 4; ++corner) {
            for (Vec2 size : { Vec2 { length, width }, Vec2 { width, length - width } }) {
                const float insetY = size.x == width ? width : 0.0f;
                RenderFrameData::Tile mark;
                mark.cell = stop;
                mark.position = {
                    static_cast<float>(cell.x) + ((corner & 1) ? 1.0f - size.x : 0.0f),
                    static_cast<float>(cell.y) + ((corner & 2) ? 1.0f - size.y - insetY : insetY),
                };
                mark.size = size;
                mark.color = { elevator.color.x, elevator.color.y, elevator.color.z, 1.0f };
                mark.baseElevation = static_cast<float>(z);
                mark.height = 0.035f;
                mark.showGrid = false;
                mark.pickable = false;
                mark.affectsCameraFit = false;
                frame.tiles.push_back(mark);
            }
        }
    }
}

void appendGameplayWorld(
    RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input)
{
    const GameState& state = input.state;
    const auto& primaryPlayerVisual =
        input.presentation.players().at(primaryPlayerIndex(input));
    const auto& movableVisuals = input.presentation.movables();

    frame.tiles.reserve(
        static_cast<std::size_t>(input.puzzle.width()) *
        input.puzzle.height() *
        input.puzzle.depth());
    auto fallenMovableIsMoving =
        [&state, &movableVisuals](const GameState::Movable* movable) {
            const auto index =
                static_cast<std::size_t>(movable - state.movables.data());
            return index < movableVisuals.size() && movableVisuals[index].moving;
        };
    auto staticCellAt =
        [&](uint32_t x, uint32_t y, uint32_t z) {
            const GridPosition3 position {
                static_cast<int>(x),
                static_cast<int>(y),
                static_cast<int>(z),
            };
            if (input.visibleCell && !input.visibleCell(position)) {
                return StaticRenderCell { .tile = TileType::Air };
            }
            if (const GameState::Movable* fallenMovable =
                    rules::fallenMovableAt(state, position)) {
                if (!fallenMovableIsMoving(fallenMovable)) {
                    return StaticRenderCell {
                        .tile = fallenMovable->type,
                        .showGrid = true,
                        .baseElevation = static_cast<float>(position.z) -
                            config::sunkenMovableDepthBelowGround,
                        .height = 1.0f,
                        .modelRotationQuarterTurns = movableModelQuarterTurns(*fallenMovable),
                        .renderableId = resolvedEntityId(EntityKind::Movable, fallenMovable->id,
                            static_cast<std::size_t>(fallenMovable - state.movables.data())),
                        .robotDriveTimeSeconds = static_cast<std::size_t>(fallenMovable - state.movables.data()) < movableVisuals.size()
                            ? movableVisuals[static_cast<std::size_t>(fallenMovable - state.movables.data())].robotDriveTimeSeconds : 0.0f,
                    };
                }
            }

            StaticRenderCell cell = staticRenderCellFor(
                input.puzzle,
                x,
                y,
                z,
                std::nullopt,
                input.settings.geometry.surfaceEntityHeight,
                input.settings.geometry.surfaceEntityWidthDepth,
                primaryPlayerVisual.facingQuarterTurns);
            if (cell.tile == TileType::End &&
                rules::endSupportMovableIndex(input.puzzle, position)) {
                // Goals authored on a movable's top follow that support in
                // the pass below instead of leaving a copy in the grid.
                return StaticRenderCell { .tile = TileType::Air };
            }
            if (tileTypeIsLever(cell.tile) &&
                std::ranges::find(state.activeLevers, position) != state.activeLevers.end()) {
                cell.modelOverride = input.manifest.findModelIdByName("LeverOn");
            }
            if (cell.tile == TileType::MinecartGate) {
                const auto& visuals = input.presentation.minecarts();
                for (std::size_t index = 0; index < state.minecarts.size(); ++index) {
                    const auto& cart = state.minecarts[index];
                    const Vec3 cartPosition {
                        static_cast<float>(cart.cell.x),
                        static_cast<float>(cart.cell.y),
                        static_cast<float>(cart.cell.z),
                    };
                    const float open = index < visuals.size()
                        ? minecartGateOpenness(position, visuals[index].renderPosition,
                              visuals[index].animationStart, visuals[index].animationEnd,
                              visuals[index].moving)
                        : minecartGateOpenness(position, cartPosition, {}, {}, false);
                    cell.gateOpenness = std::max(cell.gateOpenness, open);
                }
            }
            if (tileTypeIsPortal(cell.tile)) {
                const Puzzle::Portal* portal = input.puzzle.portalAt(position);
                const Vec3 color =
                    portal ? portal->color : Vec3 { 0.64f, 0.30f, 1.0f };
                const float strength =
                    input.puzzle.portalExit(position) ? 1.0f : 0.35f;
                cell.colorOverride = Vec4 { color.x * strength,
                                            color.y * strength,
                                            color.z * strength,
                                            1.0f };
            }
            if (tileTypeIsSignalSource(cell.tile)) {
                if (const std::optional<Vec3> linkColor =
                        input.puzzle.pressurePlateLinkColor(position)) {
                    const float strength = rules::isPressurePlateActive(
                        input.puzzle, state, position) ? 1.0f : 0.42f;
                    cell.colorOverride = Vec4 {
                        linkColor->x * strength,
                        linkColor->y * strength,
                        linkColor->z * strength,
                        1.0f,
                    };
                }
            }
            return cell;
        };
    appendStaticTiles(frame, input, staticCellAt);
    for (const GameState::Wardrobe& wardrobe : state.wardrobes) {
        if (input.visibleCell && !input.visibleCell(wardrobe.cell)) {
            continue;
        }
        appendWardrobeMarker(
            frame,
            wardrobe.cell,
            wardrobe.character,
            input.manifest,
            animationFor(
                input.animations,
                AnimationUse::PlayerIdle,
                input.manifest.playerIdleAnimation()),
            animationTimeFor(
                input.animations,
                AnimationUse::PlayerIdle,
                input.presentation.worldAnimationTimeSeconds()));
    }
    appendCoveredStaticSurfaces(frame, input);
    const auto glow = input.manifest.findTextureIdByName("ParticleGlow");
    const float powerupTime = input.presentation.worldAnimationTimeSeconds();
    for (const auto& powerup : input.puzzle.powerups()) {
        if (std::ranges::find(state.collectedPowerups, powerup.cell) != state.collectedPowerups.end() ||
            (input.visibleCell && !input.visibleCell(powerup.cell))) continue;
        auto item = tileVisual(powerup.type, powerup.cell, input.manifest, input.settings);
        applyAuthoredTileRotation(item, input.puzzle.tileRotationQuarterTurns(powerup.cell));
        item.color = { 1, 1, 1, 1 };
        item.showGrid = false;
        frame.tiles.push_back(item);
        if (glow.isNone()) continue;
        // Small warm embers make the sword pickup readable against the
        // ground without covering its blade or leather backing.
        for (int spark = 0; spark < 10; ++spark) {
            const float seed = static_cast<float>(spark);
            const float age = std::fmod(powerupTime * 0.55f + seed * 0.618034f, 1.0f);
            const float angle = seed * 2.399963f + powerupTime * 0.3f;
            const float radius = 0.22f + seed * 0.018f;
            frame.particles.push_back({
                .position = { static_cast<float>(powerup.cell.x) + 0.5f + std::cos(angle) * radius,
                    static_cast<float>(powerup.cell.y) + 0.5f + std::sin(angle) * radius,
                    static_cast<float>(powerup.cell.z) + 0.07f + age * 0.40f },
                .size = { 0.045f, 0.045f },
                .color = { 1.0f, 0.75f, 0.18f, std::sin(age * pi) * 0.8f },
                .emissiveStrength = 2.5f,
                .texture = glow,
            });
        }
    }
    // Receivers keep their authored open frame and claw heights instead of
    // compressing into a pressure-plate pad. Every receiver is drawn once,
    // including the ones retained underneath a movable in @plate metadata.
    for (const GridPosition3 cell : input.puzzle.gemReceivers()) {
        if (input.visibleCell && !input.visibleCell(cell)) continue;
        auto receiver = tileVisual(TileType::GemReceiver, cell,
            input.manifest, input.settings);
        const float activation = input.presentation.controlActivation(cell).value_or(
            rules::isGemReceiverActive(input.puzzle, state, cell) ? 1.0f : 0.0f);
        receiver.model = gemReceiverModel(input.manifest, activation >= 0.5f);
        frame.tiles.push_back(receiver);
    }
    appendDecorations(
        frame,
        input.puzzle.decorations(),
        input.manifest,
        std::nullopt,
        std::nullopt,
        DecorationPickFilter::None,
        input.visibleCell);
    appendSelectors(frame, input);

    for (const Puzzle::Gate& gate : input.puzzle.gates()) {
        if (input.visibleCell && !input.visibleCell(gate.cell)) {
            continue;
        }
        // The projected state includes deferred slides before they start.
        // Hold the committed pose until the gate's own track takes over.
        const float openness = input.presentation.controlActivation(gate.cell).value_or(
            rules::isGateOpen(input.puzzle, state, gate) ? 1.0f : 0.0f);
        appendGateEffect(
            frame,
            gate,
            input.manifest,
            1.0f - openness,
            input.presentation.worldAnimationTimeSeconds());
    }

    const float smoothProgress = inFlightActionProgress(input);
    for (std::size_t index = 0; index < input.puzzle.pistons().size(); ++index) {
        const auto& piston = input.puzzle.pistons()[index];
        if (input.visibleCell && !input.visibleCell(piston.cell) &&
            !input.visibleCell(rules::pistonHeadCell(input.puzzle, piston))) {
            continue;
        }
        const TileType tile = input.puzzle.tileAt(
            static_cast<uint32_t>(piston.cell.x),
            static_cast<uint32_t>(piston.cell.y),
            static_cast<uint32_t>(piston.cell.z));
        const float extension = input.presentation.controlActivation(piston.cell).value_or(
            index < state.pistons.size() && state.pistons[index].extended ? 1.0f : 0.0f);
        const float brightness = rules::isPistonEngaged(input.puzzle, state, piston)
            ? 1.0f : 0.72f;
        appendPistonVisual(frame, piston.cell, tile,
            { piston.color.x * brightness, piston.color.y * brightness,
              piston.color.z * brightness, 1.0f },
            extension, input.manifest);
    }
    for (const Puzzle::Rotator& rotator : input.puzzle.rotators()) {
        if (input.visibleCell && !input.visibleCell(rotator.cell)) {
            continue;
        }
        const TileType tile = input.puzzle.tileAt(
            static_cast<uint32_t>(rotator.cell.x),
            static_cast<uint32_t>(rotator.cell.y),
            static_cast<uint32_t>(rotator.cell.z));
        const float brightness =
            rules::isRotatorEngaged(input.puzzle, state, rotator)
            ? 1.0f
            : config::rotatorIdleBrightness;
        // The gear spins with whatever the in-flight action is turning on
        // it. Twelve teeth make a quarter turn end on the same silhouette.
        const int turning = quarterTurnsInFlightAt(input, rotator.cell);
        appendRotatorPlate(
            frame,
            rotator.cell,
            tile,
            Vec4 {
                rotator.color.x * brightness,
                rotator.color.y * brightness,
                rotator.color.z * brightness,
                1.0f,
            },
            static_cast<float>(turning) * (pi * 0.5f) * smoothProgress,
            input.manifest);
    }

    for (const auto& plate : input.puzzle.lockPlates()) {
        if (input.visibleCell && !input.visibleCell(plate.cell)) {
            continue;
        }
        const float brightness = rules::isLockPlateEnabled(input.puzzle, state, plate)
            ? 1.0f : 0.45f;
        frame.tiles.push_back(rotatorPlateTile(plate.cell,
            { plate.color.x * brightness, plate.color.y * brightness,
              plate.color.z * brightness, 1.0f },
            input.manifest.modelForTile(TileType::LockPlate)));
    }

    // Platforms draw where the presentation has them, so they travel with
    // their riders. The authored cell in the board grid was skipped above.
    const auto& elevatorVisuals = input.presentation.elevators();
    for (std::size_t index = 0; index < input.puzzle.elevators().size(); ++index) {
        const Puzzle::Elevator& elevator = input.puzzle.elevators()[index];
        const GridPosition3 cell =
            rules::elevatorPlatformCell(input.puzzle, state, index);
        const Vec3 position = index < elevatorVisuals.size()
            ? elevatorVisuals[index].renderPosition
            : Vec3 {
                  static_cast<float>(cell.x),
                  static_cast<float>(cell.y),
                  static_cast<float>(cell.z),
              };
        const GridPosition3 drawnCell {
            cell.x,
            cell.y,
            static_cast<int>(std::lround(position.z)),
        };
        appendElevatorLandingMarks(frame, input, elevator, position.z);
        if (input.visibleCell && !input.visibleCell(drawnCell)) {
            continue;
        }
        const float brightness =
            rules::isElevatorEngaged(input.puzzle, state, elevator)
            ? 1.0f
            : config::elevatorIdleBrightness;
        RenderFrameData::Tile platform = elevatorPlatformTile(
            drawnCell,
            position,
            elevatorPlatformColor(elevator.color, brightness),
            input.manifest.modelForTile(TileType::Elevator));
        platform.renderableId =
            resolvedEntityId(EntityKind::Elevator, invalidEntityId, index);
        applyAuthoredTileRotation(platform, input.puzzle.tileRotationQuarterTurns(elevator.cell));
        // The deck must match the rider offset at every scale.
        frame.tiles.push_back(platform);
    }

    const auto& minecartVisuals = input.presentation.minecarts();
    for (std::size_t index = 0; index < input.puzzle.minecarts().size(); ++index) {
        const Puzzle::Minecart& minecart = input.puzzle.minecarts()[index];
        const GridPosition3 cell =
            rules::minecartPlatformCell(input.puzzle, state, index);
        const Vec3 position = index < minecartVisuals.size()
            ? minecartVisuals[index].renderPosition
            : Vec3 {
                  static_cast<float>(cell.x),
                  static_cast<float>(cell.y),
                  static_cast<float>(cell.z),
              };
        const GridPosition3 drawnCell {
            static_cast<int>(std::lround(position.x)),
            static_cast<int>(std::lround(position.y)),
            cell.z,
        };
        if (input.visibleCell && !input.visibleCell(drawnCell)) {
            continue;
        }
        TileType rail = input.puzzle.tileAt(
            static_cast<uint32_t>(cell.x),
            static_cast<uint32_t>(cell.y),
            static_cast<uint32_t>(cell.z));
        if (tileTypeIsMinecart(rail) || rail == TileType::MinecartGate) {
            rail = input.puzzle.plateAt(cell).value_or(TileType::Air);
        }
        if (index < minecartVisuals.size() && minecartVisuals[index].moving) {
            const Vec3 direction =
                minecartVisuals[index].animationEnd -
                minecartVisuals[index].animationStart;
            rail = std::abs(direction.x) >= std::abs(direction.y)
                ? TileType::RailStraightEastWest
                : TileType::RailStraightNorthSouth;
        }
        const float brightness =
            rules::isMinecartEngaged(input.puzzle, state, minecart)
            ? 1.0f
            : 0.82f;
        RenderFrameData::Tile cartTile {
            .cell = drawnCell,
            .position = { position.x, position.y },
            .size = { 1.0f, 1.0f },
            .color = {
                minecart.color.x * brightness,
                minecart.color.y * brightness,
                minecart.color.z * brightness,
                1.0f,
            },
            .baseElevation = position.z,
            .height = 1.0f,
            .showGrid = false,
            .interactionOutline = true,
            .model = input.manifest.modelForTile(TileType::Minecart),
            .modelRotationQuarterTurns =
                railOrientationQuarterTurns(rail).value_or(0),
        };
        cartTile.renderableId = resolvedEntityId(
            EntityKind::Minecart, invalidEntityId, index);
        applyAuthoredTileRotation(cartTile, input.puzzle.tileRotationQuarterTurns(minecart.cell));
        frame.tiles.push_back(cartTile);
    }

    appendGameplayWaterAndShorelines(frame, input, state);
}

void appendBardAuraFace(
    RenderFrameData& frame,
    Vec2 minimum,
    Vec2 maximum,
    float elevation,
    Vec4 color)
{
    frame.isoFaces.push_back({
        .vertices = {
            Vec3 { minimum.x, minimum.y, elevation },
            Vec3 { maximum.x, minimum.y, elevation },
            Vec3 { maximum.x, maximum.y, elevation },
            Vec3 { minimum.x, maximum.y, elevation },
        },
        .normal = { 0.0f, 0.0f, 1.0f },
        .color = color,
        .translucent = true,
        .castsShadows = false,
    });
}

void appendBardWallRect(
    RenderFrameData& frame,
    Vec3 origin,
    Vec3 tangent,
    Vec3 normal,
    float alongMinimum,
    float alongMaximum,
    float heightMinimum,
    float heightMaximum,
    float outwardOffset,
    Vec4 color)
{
    const auto point = [&](float along, float height) {
        return origin + tangent * along + normal * outwardOffset +
            Vec3 { 0.0f, 0.0f, height };
    };
    frame.isoFaces.push_back({
        .vertices = {
            point(alongMinimum, heightMinimum),
            point(alongMaximum, heightMinimum),
            point(alongMaximum, heightMaximum),
            point(alongMinimum, heightMaximum),
        },
        .normal = normal,
        .color = color,
        .translucent = true,
        .castsShadows = false,
    });
}

void appendBardWallNote(
    RenderFrameData& frame,
    Vec3 origin,
    Vec3 tangent,
    Vec3 normal,
    float along,
    float height,
    Vec4 color)
{
    constexpr float headHalfWidth = 0.09f;
    constexpr float headHalfHeight = 0.065f;
    constexpr float stemHalfWidth = 0.022f;
    constexpr float stemHeight = 0.28f;
    constexpr float flagWidth = 0.14f;
    constexpr float flagHeight = 0.045f;
    constexpr float noteOffset = 0.012f;
    appendBardWallRect(
        frame,
        origin,
        tangent,
        normal,
        along - headHalfWidth,
        along + headHalfWidth,
        height - headHalfHeight,
        height + headHalfHeight,
        noteOffset,
        color);
    appendBardWallRect(
        frame,
        origin,
        tangent,
        normal,
        along + headHalfWidth - stemHalfWidth * 2.0f,
        along + headHalfWidth,
        height,
        height + stemHeight,
        noteOffset,
        color);
    appendBardWallRect(
        frame,
        origin,
        tangent,
        normal,
        along + headHalfWidth - stemHalfWidth * 2.0f,
        along + headHalfWidth + flagWidth,
        height + stemHeight - flagHeight,
        height + stemHeight,
        noteOffset,
        color);
}

void appendBardMusicSheetWall(
    RenderFrameData& frame,
    Vec3 origin,
    Vec3 tangent,
    Vec3 normal,
    float animationTimeSeconds,
    std::size_t wallIndex)
{
    const float pulse = 0.5f + 0.5f * std::sin(animationTimeSeconds * 2.4f);
    appendBardWallRect(
        frame,
        origin,
        tangent,
        normal,
        0.0f,
        5.0f,
        -1.0f,
        1.0f,
        0.0f,
        { 0.68f, 0.22f, 0.92f, 0.035f + pulse * 0.015f });

    constexpr std::array<float, 5> staffHeights {
        -0.60f,
        -0.30f,
        0.0f,
        0.30f,
        0.60f,
    };
    constexpr float staffHalfWidth = 0.012f;
    const Vec4 staffColor {
        0.96f, 0.60f, 1.0f, 0.38f + pulse * 0.12f,
    };
    for (const float height : staffHeights) {
        appendBardWallRect(
            frame,
            origin,
            tangent,
            normal,
            0.0f,
            5.0f,
            height - staffHalfWidth,
            height + staffHalfWidth,
            0.006f,
            staffColor);
    }

    constexpr std::array<float, 2> notePositions {
        1.25f,
        3.75f,
    };
    for (std::size_t noteIndex = 0;
         noteIndex < notePositions.size();
         ++noteIndex) {
        const float phase = static_cast<float>(wallIndex * 2 + noteIndex);
        const float bob = 0.055f * std::sin(
            animationTimeSeconds * 2.8f + phase * 0.9f);
        const float height = (noteIndex == 0 ? -0.30f : 0.30f) + bob;
        appendBardWallNote(
            frame,
            origin,
            tangent,
            normal,
            notePositions[noteIndex],
            height,
            { 1.0f, 0.72f, 1.0f, 0.72f });
    }
}

void appendBardAura(
    RenderFrameData& frame,
    Vec3 bardPosition,
    float animationTimeSeconds)
{
    const float left = bardPosition.x - 2.0f;
    const float top = bardPosition.y - 2.0f;
    const float right = bardPosition.x + 3.0f;
    const float bottom = bardPosition.y + 3.0f;
    const float elevation = bardPosition.z + 0.025f;
    const float pulse = 0.5f + 0.5f * std::sin(animationTimeSeconds * 2.4f);
    appendBardAuraFace(
        frame,
        { left, top },
        { right, bottom },
        elevation,
        { 0.68f, 0.22f, 0.92f, 0.075f + pulse * 0.025f });

    const std::array<Vec3, 4> origins {
        Vec3 { left, top, elevation },
        Vec3 { right, top, elevation },
        Vec3 { right, bottom, elevation },
        Vec3 { left, bottom, elevation },
    };
    const std::array<Vec3, 4> tangents {
        Vec3 { 1.0f, 0.0f, 0.0f },
        Vec3 { 0.0f, 1.0f, 0.0f },
        Vec3 { -1.0f, 0.0f, 0.0f },
        Vec3 { 0.0f, -1.0f, 0.0f },
    };
    const std::array<Vec3, 4> normals {
        Vec3 { 0.0f, -1.0f, 0.0f },
        Vec3 { 1.0f, 0.0f, 0.0f },
        Vec3 { 0.0f, 1.0f, 0.0f },
        Vec3 { -1.0f, 0.0f, 0.0f },
    };
    for (std::size_t wallIndex = 0; wallIndex < origins.size(); ++wallIndex) {
        appendBardMusicSheetWall(
            frame,
            origins[wallIndex],
            tangents[wallIndex],
            normals[wallIndex],
            animationTimeSeconds,
            wallIndex);
    }
}

// Rebuilt from the live protection mask each frame: the aureole and rising
// embers follow interpolation and disappear immediately when protection ends.
void appendClericImmunity(
    RenderFrameData& frame, Vec3 position, RenderTexture glow,
    float time, std::size_t playerIndex)
{
    if (glow.isNone()) {
        return;
    }
    const Vec3 center { position.x + 0.5f, position.y + 0.5f, position.z + 0.06f };
    const float phase = time * 2.1f + static_cast<float>(playerIndex) * 1.7f;
    for (int i = 0; i < 80; ++i) {
        const float angle = static_cast<float>(i) * (2.0f * pi / 80.0f);
        const float radius = 0.43f + 0.018f * std::sin(phase + angle * 5.0f);
        frame.particles.push_back({
            .position = { center.x + std::cos(angle) * radius,
                          center.y + std::sin(angle) * radius, center.z },
            .size = { 0.24f, 0.24f },
            .color = { 1.0f, 0.68f, 0.06f, 0.45f },
            .emissiveStrength = 2.4f,
            .texture = glow,
        });
    }
    for (int i = 0; i < 18; ++i) {
        const float seed = static_cast<float>(i);
        const float age = std::fmod(time * (0.72f + seed * 0.013f) + seed * 0.618034f, 1.0f);
        const float angle = seed * 2.399963f + phase * 0.35f;
        const float radius = 0.30f + 0.16f * std::sin(seed * 1.73f);
        const float opacity = std::sin(age * pi);
        frame.particles.push_back({
            .position = { center.x + std::cos(angle) * radius,
                          center.y + std::sin(angle) * radius,
                          center.z + age * 0.65f },
            .size = { 0.055f, 0.12f },
            .billboardAlignment = { 0.0f, 0.0f, 1.0f },
            .color = { 1.0f, 0.88f, 0.22f, opacity * 0.85f },
            .emissiveStrength = 3.0f,
            .texture = glow,
        });
    }
}

// A payload keeps its height relative to the same hero throughout a carry.
// Walk down through carried heroes to find the root that determines the turn.
std::optional<std::size_t> movingCarrier(
    const RenderFrameBuilder::GameplayInput& input, GridPosition3 from, GridPosition3 to)
{
    auto before = rules::carryingPlayer(input.puzzle, input.state, from);
    auto after = rules::carryingPlayer(input.puzzle, input.projectedState, to);
    if (!before || !after ||
        resolvedEntityId(EntityKind::Player, input.state.players[*before].id, *before) !=
            resolvedEntityId(EntityKind::Player, input.projectedState.players[*after].id, *after) ||
        from.z - input.state.players[*before].cell.z !=
            to.z - input.projectedState.players[*after].cell.z) {
        return std::nullopt;
    }
    while (const auto lower = rules::carryingPlayer(
               input.puzzle, input.projectedState, input.projectedState.players[*after].cell)) {
        after = lower;
    }
    return after;
}

float carrierFacingOffset(
    const RenderFrameBuilder::GameplayInput& input, std::size_t carrier, float turnProgress)
{
    const auto& after = input.projectedState.players[carrier];
    const auto id = resolvedEntityId(EntityKind::Player, after.id, carrier);
    const auto& visuals = input.presentation.players();
    const auto visual = std::ranges::find_if(visuals, [&](const auto& candidate) {
        return candidate.motion.target.id == id;
    });
    if (visual == visuals.end()) return 0.0f;
    const auto before = std::ranges::find_if(input.state.players, [&](const auto& hero) {
        const auto index = static_cast<std::size_t>(&hero - input.state.players.data());
        return resolvedEntityId(EntityKind::Player, hero.id, index) == id;
    });
    const float turn = before == input.state.players.end() ? 0.0f
        : static_cast<float>(quarterTurnDelta(before->quarterTurns, after.quarterTurns));
    const float visibleFacing = static_cast<float>(visual->facingQuarterTurns) - turn * (1.0f - turnProgress);
    const float settledFacing = static_cast<float>(facingQuarterTurns(rules::playerFacing(after)));
    return std::remainder(visibleFacing - settledFacing, 4.0f) * (pi * 0.5f);
}

void appendGameplayEntities(
    RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input,
    FrameArena* arena)
{
    const GameState& state = input.state;
    const auto& playerVisuals = input.presentation.players();
    const auto& movableVisuals = input.presentation.movables();
    const std::size_t primaryIndex = primaryPlayerIndex(input);
    const EntityId activeController =
        rules::playerControllerId(state, primaryIndex);
    // Rotator turns interpolate between the committed and projected states.
    const float turnProgress = inFlightActionProgress(input);
    const float quarterTurnRadians = pi * 0.5f;
    std::unique_ptr<char[]> ownedProtection;
    std::span<char> clericProtection;
    if (std::ranges::any_of(state.players, [&](const auto& player) {
            return !player.dead && player.abilities(input.puzzle.character())
                .has(CharacterAbility::ProtectionAura);
        })) {
        const std::size_t count = state.players.size();
        if (arena == nullptr) {
            ownedProtection = std::make_unique_for_overwrite<char[]>(2 * count);
        }
        char* const storage = arena != nullptr
            ? arena->allocateUninitialized<char>(2 * count) : ownedProtection.get();
        if (storage != nullptr) {
            const std::span buffer(storage, 2 * count);
            clericProtection = buffer.first(count);
            rules::clericGravityProtection(input.puzzle, state,
                clericProtection, buffer.last(count));
        }
    }

    for (std::size_t playerIndex = 0;
         playerIndex < state.players.size() &&
         playerIndex < playerVisuals.size();
         ++playerIndex) {
        const GameState::Player& player = state.players[playerIndex];
        const GameplayPresentation::PlayerVisual& visual = playerVisuals[playerIndex];
        if ((input.visibleCell && !input.visibleCell(player.cell)) ||
            (player.dead && !player.drowned && !visual.motion.moving &&
                visual.motion.renderPosition.z < 0.0f)) {
            continue;
        }
        const auto carrier = playerIndex < input.projectedState.players.size()
            ? movingCarrier(input, state.players[playerIndex].cell,
                input.projectedState.players[playerIndex].cell) : std::nullopt;
        const AnimationUse animationUse = visual.animationUse;
        RenderAnimation animation = animationFor(
            input.animations,
            animationUse,
            manifestAnimationForUse(input.manifest, animationUse));
        const AnimationUse fallbackUse =
            visual.animationFallbackUse.value_or(animationUse);
        const RenderAnimation fallback = visual.animationFallbackUse
            ? animationFor(
                  input.animations,
                  fallbackUse,
                  manifestAnimationForUse(input.manifest, fallbackUse))
            : noAnimation;

        const bool primary = playerIndex == primaryIndex;
        const bool controlled = rules::playerControllerId(state, playerIndex) ==
            activeController;
        if (!clericProtection.empty() && clericProtection[playerIndex]) {
            appendClericImmunity(frame, visual.motion.renderPosition,
                input.manifest.findTextureIdByName("ParticleGlow"),
                input.presentation.worldAnimationTimeSeconds(), playerIndex);
        }
        if (!state.players[playerIndex].dead &&
            state.players[playerIndex].abilities(input.puzzle.character())
                .has(CharacterAbility::MovementAura)) {
            appendBardAura(
                frame,
                visual.motion.renderPosition,
                input.presentation.worldAnimationTimeSeconds());
        }
        // A hero that walked into something leans toward it for a moment,
        // and stands turned to it until it next does something.
        const Vec2 bump = input.presentation.stepBumpOffset(visual.motion.target.id);
        const float bumpTurn =
            input.presentation.shoveFacingOffsetRadians(visual.motion.target.id);
        const auto& cast = visual.motion.activatedTurn;
        RenderFrameData::Tile playerTile {
            .cell = state.players[playerIndex].cell,
            .position = {
                visual.motion.renderPosition.x + bump.x,
                visual.motion.renderPosition.y + bump.y,
            },
            .color = controlled
                ? Vec4 { 1.0f, 1.0f, 1.0f, 1.0f }
                : Vec4 { 0.72f, 0.72f, 0.72f, 1.0f },
            .baseElevation = visual.motion.renderPosition.z,
            .height = 1.0f,
            .showGrid = false,
            .affectsCameraFit = false,
            .interactionOutline = true,
            .isPrimaryPlayer = primary,
            .model = input.manifest.characterModel(
                state.players[playerIndex].character.value_or(
                    input.puzzle.character())),
            .animation = animation,
            .animationFallback = fallback,
            .animationInstanceId = actorAnimationInstance(visual.motion.target),
            .renderableId = visual.motion.target.id,
            .animationLoops = visual.animationLoops,
            .animationCrossfades = visual.animationCrossfades,
            .animationTimeSeconds = animationTimeFor(
                input.animations, animationUse, visual.clipTimeSeconds),
            .animationFallbackTimeSeconds = animationTimeFor(
                input.animations, fallbackUse, visual.clipTimeSeconds),
            // The presentation already faces the hero where a rotator is
            // turning it; unwind that until the action has played out.
            .modelRotationQuarterTurns = visual.facingQuarterTurns,
            .modelRotationOffsetRadians = bumpTurn +
                (cast.quarterTurns ? -static_cast<float>(cast.quarterTurns) *
                    quarterTurnRadians * (1.0f - cast.progress)
                    : carrier ? carrierFacingOffset(input, *carrier, turnProgress)
                    : -static_cast<float>(quarterTurnDeltaAt(
                          state.players, input.projectedState.players, playerIndex)) *
                          quarterTurnRadians * (1.0f - turnProgress)),
        };
        applyTileScale(
            playerTile,
            input.settings.tileScale(TileType::Player));
        playerTile.baseElevation += riderElevationOffset(input, visual.motion);
        frame.tiles.push_back(playerTile);
    }

    const auto& enemyVisuals = input.presentation.enemies();
    for (std::size_t enemyIndex = 0;
         enemyIndex < state.enemies.size() && enemyIndex < enemyVisuals.size();
         ++enemyIndex) {
        const GameState::Enemy& enemy = state.enemies[enemyIndex];
        const GameplayPresentation::EnemyVisual& visual = enemyVisuals[enemyIndex];
        const auto carrier = enemyIndex < input.projectedState.enemies.size()
            ? movingCarrier(input, enemy.cell, input.projectedState.enemies[enemyIndex].cell)
            : std::nullopt;
        float carriedYaw = yawRadians(visual.orientation);
        if (carrier) {
            carriedYaw = static_cast<float>(input.projectedState.enemies[enemyIndex].quarterTurns) *
                quarterTurnRadians + carrierFacingOffset(input, *carrier, turnProgress);
        }
        const bool returningFromVoid = enemy.dead && !enemy.fallen && enemy.cell.z == 0 &&
            input.moving && enemyIndex < input.projectedState.enemies.size() &&
            !input.projectedState.enemies[enemyIndex].dead &&
            !rules::minecartPlatformAt(input.puzzle, state, enemy.cell);
        if ((enemy.dead && !returningFromVoid) || (enemy.fallen && !visual.motion.moving)) {
            continue;
        }
        if (input.visibleCell && !input.visibleCell(enemy.cell)) {
            continue;
        }
        RenderFrameData::Tile enemyTile {
            .cell = enemy.cell,
            .position = {
                visual.motion.renderPosition.x,
                visual.motion.renderPosition.y,
            },
            .color = { 1.0f, 1.0f, 1.0f, 1.0f },
            .baseElevation = visual.motion.renderPosition.z,
            .height = 1.0f,
            .showGrid = false,
            .affectsCameraFit = false,
            .interactionOutline = true,
            .model = input.manifest.enemyModel(),
            .animation = animationFor(
                input.animations,
                visual.animationUse,
                manifestAnimationForUse(input.manifest, visual.animationUse)),
            .animationFallback = visual.animationFallbackUse
                ? animationFor(
                      input.animations,
                      *visual.animationFallbackUse,
                      manifestAnimationForUse(
                          input.manifest,
                          *visual.animationFallbackUse))
                : noAnimation,
            .animationInstanceId = actorAnimationInstance(visual.motion.target),
            .renderableId = visual.motion.target.id,
            .animationLoops = visual.animationLoops,
            .animationCrossfades = visual.animationCrossfades,
            .animationTimeSeconds = animationTimeFor(
                input.animations,
                visual.animationUse,
                visual.clipTimeSeconds),
            .animationFallbackTimeSeconds = animationTimeFor(
                input.animations,
                visual.animationFallbackUse.value_or(visual.animationUse),
                visual.clipTimeSeconds),
            .modelRotationOffsetRadians = carriedYaw,
        };
        applyTileScale(enemyTile, input.settings.tileScale(TileType::Enemy));
        enemyTile.baseElevation += riderElevationOffset(input, visual.motion);
        frame.tiles.push_back(enemyTile);
    }

    for (std::size_t movableIndex = 0;
         movableIndex < state.movables.size() &&
         movableIndex < movableVisuals.size();
         ++movableIndex) {
        const GameState::Movable& movable = state.movables[movableIndex];
        const auto carrier = movableIndex < input.projectedState.movables.size()
            ? movingCarrier(input, movable.cell, input.projectedState.movables[movableIndex].cell)
            : std::nullopt;
        const GameplayPresentation::EntityVisual& visual =
            movableVisuals[movableIndex];
        const bool movingOutOfWater =
            input.moving &&
            movableIndex < input.projectedState.movables.size() &&
            movable.fallen &&
            !input.projectedState.movables[movableIndex].fallen;
        const bool reviving =
            input.moving && movable.dead && movable.type != TileType::Gem &&
            movableIndex < input.projectedState.movables.size() &&
            !input.projectedState.movables[movableIndex].dead;
        if (movable.dead && !reviving) {
            continue;
        }
        if (movable.fallen && !visual.moving && !movingOutOfWater) {
            continue;
        }
        const bool projectedVisible =
            movableIndex < input.projectedState.movables.size() &&
            (!input.visibleCell || input.visibleCell(
                input.projectedState.movables[movableIndex].cell));
        if (input.visibleCell && !input.visibleCell(movable.cell) &&
            !projectedVisible) {
            continue;
        }

        Vec4 color = tileTypeIsTurret(movable.type) || tileTypeIsRobot(movable.type) ||
                tileTypeIsBeamEmitter(movable.type)
            ? Vec4 { 1.0f, 1.0f, 1.0f, 1.0f }
            : tileColor(movable.type);
        if (movable.type == TileType::Ice) {
            color.w = config::iceTintAlpha;
        }
        const Vec2 turretRecoil = tileTypeIsTurret(movable.type)
            ? input.presentation.turretRecoilOffset(visual.target.id)
            : Vec2 {};
        // Only the Rotator powerup and rotator plates turn continuously.
        // Portal turns belong to the instant of crossing, not the whole slide.
        const auto& cast = visual.activatedTurn;
        const bool turnedByRotator = cast.quarterTurns || (!carrier &&
            movableIndex < input.projectedState.movables.size() &&
            tileTypeIsRotator(
                input.puzzle
                    .plateAt(input.projectedState.movables[movableIndex].cell)
                    .value_or(TileType::Air)));
        const int animatedQuarterTurns = cast.quarterTurns ? cast.quarterTurns : turnedByRotator
            ? quarterTurnDeltaAt(
                  state.movables, input.projectedState.movables, movableIndex)
            : 0;
        const GameState::Movable& headingMovable =
            (tileTypeIsRobot(movable.type) || carrier) && input.moving && !turnedByRotator &&
                    movableIndex < input.projectedState.movables.size()
                ? input.projectedState.movables[movableIndex]
                : movable;
        RenderFrameData::Tile movableTile {
            .cell = movable.cell,
            .position = {
                visual.renderPosition.x + turretRecoil.x,
                visual.renderPosition.y + turretRecoil.y,
            },
            .color = color,
            .baseElevation = visual.renderPosition.z,
            .height = 1.0f,
            .blurBehind = movable.type == TileType::Ice || tileTypeIsCrystal(movable.type),
            .affectsCameraFit = false,
            .interactionOutline = tileTypeHasInteractionOutline(movable.type),
            .facetedInteractionOutline = tileTypeIsCrystal(movable.type),
            .model = tileTypeIsBeamEmitter(movable.type)
                ? beamEmitterModel(input.manifest, movable.type,
                      rules::gemReceiversFilled(input.puzzle, state))
                : input.manifest.modelForTile(movable.type),
            .animation = tileTypeIsRobot(movable.type)
                ? robotDriveAnimation(input.manifest) : noAnimation,
            .animationInstanceId = tileTypeIsRobot(movable.type)
                ? actorAnimationInstance(visual.target) : uint64_t { 0 },
            .renderableId = visual.target.id,
            .animationCrossfades = !tileTypeIsRobot(movable.type),
            .animationTimeSeconds = tileTypeIsRobot(movable.type)
                ? visual.robotDriveTimeSeconds : 0.0f,
            // Robots' leading lamps follow their current patrol direction.
            // Turrets likewise face their live firing direction.
            .modelRotationQuarterTurns = movableModelQuarterTurns(headingMovable),
            .modelRotationOffsetRadians =
                (tileTypeIsMirror(movable.type)
                        ? config::mirrorModelRotationOffsetRadians : 0.0f) +
                (carrier && !cast.quarterTurns ? carrierFacingOffset(input, *carrier, turnProgress) : 0.0f) +
                static_cast<float>(animatedQuarterTurns) *
                quarterTurnRadians * (cast.quarterTurns ? cast.progress : turnProgress),
        };
        applyTileScale(
            movableTile,
            input.settings.tileScale(movable.type));
        if (movable.type == TileType::LilyPad) {
            applyLilyPadVisual(movableTile, input.presentation.worldAnimationTimeSeconds(),
                lilyPadFloatingAmount(input, movableIndex));
        }
        movableTile.baseElevation += riderElevationOffset(input, visual);
        if (const std::optional<Vec3> linkColor =
                input.puzzle.movableLinkColor(movableIndex)) {
            appendLinkedObjectAura(frame, movableTile, *linkColor);
        }
        frame.tiles.push_back(movableTile);
    }
}

void appendAttachedEnds(
    RenderFrameData& frame, const RenderFrameBuilder::GameplayInput& input)
{
    for (const auto authoredEnd : input.puzzle.ends()) {
        const auto support = rules::endSupportMovableIndex(input.puzzle, authoredEnd);
        if (!support || *support >= input.state.movables.size()) continue;
        auto cell = rules::endCell(input.puzzle, input.state, authoredEnd);
        if (!cell && input.moving) {
            // Undo can restore a destroyed support before it commits.
            cell = rules::endCell(input.puzzle, input.projectedState, authoredEnd);
        }
        if (!cell) continue;
        const auto id = resolvedEntityId(EntityKind::Movable,
            input.state.movables[*support].id, *support);
        const auto carrier = std::ranges::find_if(frame.tiles, [&](const auto& tile) {
            return tile.renderableId == id && !tile.pickOnly;
        });
        if (carrier == frame.tiles.end()) continue;
        auto goal = tileVisual(TileType::End, *cell, input.manifest, input.settings);
        // Follow the actual drawn deck, including interpolation, falling,
        // shallow supports and undo, rather than the action's endpoint cell.
        goal.position = carrier->position + (carrier->size - goal.size) * 0.5f;
        const float deckHeight = input.state.movables[*support].type == TileType::LilyPad
            ? config::lilyPadRideHeight * carrier->height : carrier->height;
        goal.baseElevation = carrier->baseElevation + deckHeight;
        applyAuthoredTileRotation(goal, input.puzzle.tileRotationQuarterTurns(authoredEnd));
        frame.tiles.push_back(goal);
    }
}

// Shared state for building one previewed mirror entity's beam segments and
// destination ghost.
struct MirrorEntityPreviewContext {
    const rules::MirrorEntityPreview& entity;
    const rules::MirrorEntityPreview* matchingEndEntity = nullptr;
    const GameplayPresentation::PlayerVisual* previewPlayer = nullptr;
    const GameplayPresentation::EnemyVisual* previewEnemy = nullptr;
    const GameplayPresentation::EntityVisual* visual = nullptr;
    float progress = 0.0f;
    bool animatePreview = false;
    float previewOpacity = 1.0f;
};

// The beam segments this entity contributes, in the order the renderer wants
// them.
void appendMirrorEntitySegments(
    const MirrorEntityPreviewContext& preview,
    FrameArray<MirrorRenderSegment>& entitySegments,
    FrameArray<MirrorRenderSegment>& beamSegments)
{
    const rules::MirrorEntityPreview& entity = preview.entity;
    const rules::MirrorEntityPreview* matchingEndEntity =
        preview.matchingEndEntity;
    const GameplayPresentation::EntityVisual* visual = preview.visual;
    const float progress = preview.progress;
    const bool animatePreview = preview.animatePreview;
    const float previewOpacity = preview.previewOpacity;
    for (std::size_t segmentIndex = 0;
         segmentIndex < entity.beamSegments.size();
         ++segmentIndex) {
        MirrorRenderSegment segment {
            .from = toRenderPoint(
                entity.beamSegments[segmentIndex].from,
                entity.beamSegments[segmentIndex].fromEdge),
            .to = toRenderPoint(
                entity.beamSegments[segmentIndex].to,
                entity.beamSegments[segmentIndex].toEdge),
            .opacity = previewOpacity,
        };
        if (animatePreview) {
            segment.from = interpolate(
                segment.from,
                toRenderPoint(
                    matchingEndEntity->beamSegments[segmentIndex].from,
                    matchingEndEntity->beamSegments[segmentIndex].fromEdge),
                progress);
            segment.to = interpolate(
                segment.to,
                toRenderPoint(
                    matchingEndEntity->beamSegments[segmentIndex].to,
                    matchingEndEntity->beamSegments[segmentIndex].toEdge),
                progress);
        }
        entitySegments.push_back(segment);
    }
    if (animatePreview && !entitySegments.empty()) {
        entitySegments.front().from = visual->renderPosition;
    }
    for (const MirrorRenderSegment& segment : entitySegments) {
        const auto existing = std::ranges::find_if(
            beamSegments,
            [&](const MirrorRenderSegment& candidate) {
                return sameUndirectedSegment(
                    candidate, segment);
            });
        if (existing == beamSegments.end()) {
            beamSegments.push_back(segment);
        } else {
            existing->opacity = std::max(
                existing->opacity, segment.opacity);
        }
    }
}

// The translucent ghost tile showing where the entity ends up.
void appendMirrorGhostTile(
    RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input,
    const GameState& state,
    const GameState& resultState,
    const GameState* endResultState,
    const MirrorEntityPreviewContext& preview,
    Vec4 ghostColor = config::mirrorGhostColor)
{
    const rules::MirrorEntityPreview& entity = preview.entity;
    const rules::MirrorEntityPreview* matchingEndEntity =
        preview.matchingEndEntity;
    const GameplayPresentation::PlayerVisual* previewPlayer =
        preview.previewPlayer;
    const GameplayPresentation::EnemyVisual* previewEnemy =
        preview.previewEnemy;
    const float progress = preview.progress;
    const bool animatePreview = preview.animatePreview;
    const float previewOpacity = preview.previewOpacity;
    auto ghostRenderPosition =
        [](const rules::MirrorEntityPreview& ghost) {
            Vec3 result = toRenderPoint(ghost.destination);
            if (ghost.fallen) {
                result.z -= ghost.player
                    ? config::drownedPlayerDepthBelowGround
                    : config::sunkenMovableDepthBelowGround;
            }
            return result;
        };
    Vec3 ghostPosition = ghostRenderPosition(entity);
    bool ghostFallen = entity.fallen;
    GridPosition3 ghostCell = entity.destination;
    if (animatePreview) {
        ghostPosition = interpolate(
            ghostPosition,
            ghostRenderPosition(*matchingEndEntity),
            progress);
        if (progress >= 0.5f) {
            ghostFallen = matchingEndEntity->fallen;
            ghostCell = matchingEndEntity->destination;
        }
    }
    RenderFrameData::Tile ghost {
        .cell = ghostCell,
        .position = {
            ghostPosition.x,
            ghostPosition.y,
        },
        .color = {
            ghostColor.x,
            ghostColor.y,
            ghostColor.z,
            ghostColor.w * previewOpacity,
        },
        .baseElevation = ghostPosition.z,
        .height = 1.0f,
        .showGrid = false,
        .affectsCameraFit = false,
        .interactionOutline = false,
        .model = entity.player
            ? input.manifest.characterModel(
                  state.players[entity.playerIndex].character.value_or(
                      input.puzzle.character()))
            : (entity.enemy
                    ? input.manifest.enemyModel()
                    : input.manifest.modelForTile(
                          state.movables[entity.movableIndex].type)),
        .animation = entity.player
            ? (ghostFallen
                    ? animationFor(
                          input.animations,
                          AnimationUse::MirrorPreviewPlayerDeadIdle,
                          input.manifest.playerDeadIdleAnimation())
                    : animationFor(
                          input.animations,
                          AnimationUse::MirrorPreviewPlayerIdle,
                          input.manifest.playerIdleAnimation()))
            : (entity.enemy
                    ? animationFor(
                          input.animations,
                          AnimationUse::EnemyIdle,
                          input.manifest.playerIdleAnimation())
                    : noAnimation),
        .animationInstanceId = entity.player
            ? mirrorGhostAnimationInstance(
                  entity.resultPlayerIndex)
            : (entity.enemy
                    ? mirrorGhostAnimationInstance(
                          state.players.size() + entity.enemyIndex)
                    : uint64_t { 0 }),
        .animationLoops = true,
        .animationTimeSeconds = previewPlayer
            ? animationTimeFor(
                  input.animations,
                  ghostFallen
                      ? AnimationUse::MirrorPreviewPlayerDeadIdle
                      : AnimationUse::MirrorPreviewPlayerIdle,
                  previewPlayer->clipTimeSeconds)
            : (previewEnemy
                    ? animationTimeFor(
                          input.animations,
                          AnimationUse::EnemyIdle,
                          previewEnemy->clipTimeSeconds)
                    : 0.0f),
        .modelRotationQuarterTurns = entity.player
            ? (previewPlayer
                    ? previewPlayer->facingQuarterTurns
                    : 0U)
            : entity.enemy ? 0U
            : movableModelQuarterTurns(state.movables[entity.movableIndex]),
        .modelRotationOffsetRadians = previewEnemy
            ? yawRadians(previewEnemy->orientation)
            : 0.0f,
        .effect = RenderSurfaceEffect::MirrorEnergy,
    };
    if (!entity.player && !entity.enemy &&
        tileTypeIsRobot(state.movables[entity.movableIndex].type)) {
        ghost.animation = robotDriveAnimation(input.manifest);
        ghost.animationInstanceId = mirrorGhostAnimationInstance(
            state.players.size() + state.enemies.size() + entity.movableIndex);
        ghost.animationCrossfades = false;
        ghost.animationTimeSeconds = preview.visual ? preview.visual->robotDriveTimeSeconds : 0.0f;
    }
    applyTileScale(
        ghost,
        input.settings.tileScale(
            entity.player
                ? TileType::Player
                : (entity.enemy
                        ? TileType::Enemy
                        : state.movables[entity.movableIndex].type)));
    const TileType ghostType = entity.player ? TileType::Player : entity.enemy
        ? TileType::Enemy : state.movables[entity.movableIndex].type;
    const auto supportPose = [&](const GameState& result, GridPosition3 destination) {
        auto pose = ghost;
        pose.cell = destination;
        pose.position = { static_cast<float>(destination.x), static_cast<float>(destination.y) };
        pose.baseElevation = 0.0f;
        const auto tileAt = [&](GridPosition3 cell) {
            if (const auto* movable = rules::movableAt(result, cell)) return movable->type;
            if (rules::enemyAt(result, cell)) return TileType::Enemy;
            if (std::ranges::any_of(result.players, [&](const auto& player) {
                    return !player.dead && !player.drowned && player.cell == cell;
                })) return TileType::Player;
            if (!input.puzzle.inBounds(cell)) return TileType::Air;
            const TileType tile = input.puzzle.tileAt(static_cast<uint32_t>(cell.x),
                static_cast<uint32_t>(cell.y), static_cast<uint32_t>(cell.z));
            // A filled water cell presents a dry support surface.
            return tileTypeIsWater(tile) && !rules::isUnfilledWater(input.puzzle, result,
                { cell.x, cell.y, cell.z + 1 }) ? TileType::Ground : tile;
        };
        applyEditorLilyPadSupport(pose, ghostType, tileAt,
            input.presentation.worldAnimationTimeSeconds());
        return pose;
    };
    const auto fromPose = supportPose(resultState, entity.destination);
    const auto toPose = animatePreview && endResultState
        ? supportPose(*endResultState, matchingEndEntity->destination) : fromPose;
    ghost.baseElevation += fromPose.baseElevation +
        (toPose.baseElevation - fromPose.baseElevation) * progress;
    ghost.modelRotationOffsetRadians = fromPose.modelRotationOffsetRadians +
        (toPose.modelRotationOffsetRadians - fromPose.modelRotationOffsetRadians) * progress;
    ghost.pickHeight = fromPose.pickHeight;
    frame.tiles.push_back(ghost);
}

void appendInvalidMirrorPreview(
    RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input,
    const rules::MirrorActivationPreview* validPreview,
    FrameArena* arena)
{
    std::optional<rules::InvalidMirrorPreview> owned;
    std::span<const rules::MirrorBeamSegment> beams = input.invalidMirrorBeams;
    std::span<const rules::MirrorEntityPreview> entities = input.invalidMirrorEntities;
    if (!input.cachedActivationPreviews) {
        owned.emplace(rules::previewInvalidMirrors(input.puzzle, input.state));
        beams = owned->beamSegments;
        entities = owned->entities;
    }
    if (beams.empty() && entities.empty()) {
        return;
    }
    std::optional<rules::InvalidMirrorPreview> ownedEnd;
    std::span<const rules::MirrorBeamSegment> endBeams;
    std::span<const rules::MirrorEntityPreview> endEntities;
    if (input.cachedActivationPreviews) {
        endBeams = input.projectedInvalidMirrorBeams;
        endEntities = input.projectedInvalidMirrorEntities;
    } else if (input.moving && !rules::anyPlayerDead(input.projectedState)) {
        ownedEnd.emplace(rules::previewInvalidMirrors(input.puzzle, input.projectedState));
        endBeams = ownedEnd->beamSegments;
        endEntities = ownedEnd->entities;
    }
    float progress = 0.0f;
    if (input.moving) {
        for (const auto& player : input.presentation.players()) {
            progress = std::max(progress, motionProgress(player.motion));
        }
        for (const auto& movable : input.presentation.movables()) {
            progress = std::max(progress, motionProgress(movable));
        }
        for (const auto& enemy : input.presentation.enemies()) {
            progress = std::max(progress, motionProgress(enemy.motion));
        }
    }
    const float fadeProgress = std::clamp(progress /
        std::max(config::mirrorPreviewExitFadeProgress, 0.0001f), 0.0f, 1.0f);
    const float exitOpacity = 1.0f - fadeProgress * fadeProgress * (3.0f - 2.0f * fadeProgress);
    FrameArray<MirrorRenderSegment> segments = arena
        ? FrameArray<MirrorRenderSegment>(*arena, beams.size())
        : FrameArray<MirrorRenderSegment>();
    for (const auto& beam : beams) {
        MirrorRenderSegment segment {
            .from = toRenderPoint(beam.from, beam.fromEdge),
            .to = toRenderPoint(beam.to, beam.toEdge),
        };
        // A blocked alternative can share the beginning of an executable
        // chain. Preserve blue on that shared, valid portion of the path.
        if (validPreview && std::ranges::any_of(validPreview->entities, [&](const auto& entity) {
                return std::ranges::any_of(entity.beamSegments, [&](const auto& valid) {
                    return sameUndirectedSegment(segment, {
                        .from = toRenderPoint(valid.from, valid.fromEdge),
                        .to = toRenderPoint(valid.to, valid.toEdge),
                    });
                });
            })) {
            continue;
        }
        if (input.moving && std::ranges::none_of(endBeams, [&](const auto& end) {
                return sameUndirectedSegment(segment, {
                    .from = toRenderPoint(end.from, end.fromEdge),
                    .to = toRenderPoint(end.to, end.toEdge),
                });
            })) {
            segment.opacity = exitOpacity;
        }
        if (segment.opacity <= 0.001f ||
            std::ranges::any_of(segments, [&](const auto& existing) {
                return sameUndirectedSegment(existing, segment);
            })) {
            continue;
        }
        segments.push_back(segment);
    }
    for (const auto& segment : segments) {
        Vec4 halo = config::mirrorInvalidBeamHaloColor;
        Vec4 core = config::mirrorInvalidBeamCoreColor;
        halo.w *= segment.opacity;
        core.w *= segment.opacity;
        appendMirrorBeamRibbons(frame, segment, config::mirrorBeamHaloWidth, halo);
        appendMirrorBeamRibbons(frame, segment, config::mirrorBeamCoreWidth, core);
    }
    for (const auto& entity : entities) {
        const auto match = std::ranges::find_if(endEntities, [&](const auto& candidate) {
            return candidate.player == entity.player && candidate.enemy == entity.enemy &&
                candidate.reflectionIndex == entity.reflectionIndex &&
                (entity.player ? candidate.playerIndex == entity.playerIndex
                    : entity.enemy ? candidate.enemyIndex == entity.enemyIndex
                                   : candidate.movableIndex == entity.movableIndex);
        });
        const auto* endEntity = match != endEntities.end() ? &*match : nullptr;
        // Only called once both entities are known to have the same number
        // of segments.
        const auto segmentsFollowSamePath = [&] {
            for (std::size_t i = 0; i < entity.beamSegments.size(); ++i) {
                const auto& from = entity.beamSegments[i];
                const auto& to = endEntity->beamSegments[i];
                if ((i > 0 && from.from != to.from) ||
                    (i + 1 < entity.beamSegments.size() && from.to != to.to) ||
                    from.fromEdge != to.fromEdge || from.toEdge != to.toEdge) {
                    return false;
                }
            }
            return true;
        };
        const bool samePath = endEntity &&
            endEntity->beamSegments.size() == entity.beamSegments.size() &&
            !entity.beamSegments.empty() &&
            segmentsFollowSamePath();
        const auto* player = entity.player &&
                entity.playerIndex < input.presentation.players().size()
            ? &input.presentation.players()[entity.playerIndex] : nullptr;
        const auto* enemy = entity.enemy &&
                entity.enemyIndex < input.presentation.enemies().size()
            ? &input.presentation.enemies()[entity.enemyIndex] : nullptr;
        const auto* visual = entity.player ? (player ? &player->motion : nullptr)
            : entity.enemy ? (enemy ? &enemy->motion : nullptr)
            : entity.movableIndex < input.presentation.movables().size()
                ? &input.presentation.movables()[entity.movableIndex] : nullptr;
        const float opacity = input.moving && !samePath ? exitOpacity : 1.0f;
        if (opacity <= 0.001f) {
            continue;
        }
        const MirrorEntityPreviewContext preview {
            entity, endEntity, player, enemy, visual,
            visual ? motionProgress(*visual) : progress,
            samePath, opacity,
        };
        appendMirrorGhostTile(frame, input, input.state, input.state, nullptr,
            preview, config::mirrorInvalidGhostColor);
    }
}

void appendMirrorPreview(
    RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input,
    FrameArena* arena = nullptr)
{
    const GameState& state = input.state;
    const auto& playerVisuals = input.presentation.players();
    const auto& movableVisuals = input.presentation.movables();
    const auto& enemyVisuals = input.presentation.enemies();

    if (!rules::anyPlayerDead(state)) {
        std::optional<rules::MirrorActivationPreview> ownedPreview;
        std::optional<rules::MirrorActivationPreview> ownedEndPreview;
        if (!input.cachedActivationPreviews) {
            ownedPreview = rules::previewActivation(input.puzzle, state);
        }
        const rules::MirrorActivationPreview* mirrorPreview = input.cachedActivationPreviews
            ? input.activationPreview : (ownedPreview ? &*ownedPreview : nullptr);
        const rules::MirrorActivationPreview* actionEndPreview = nullptr;
        if (input.moving &&
            !rules::anyPlayerDead(input.projectedState)) {
            if (input.cachedActivationPreviews) {
                actionEndPreview = input.projectedActivationPreview;
            } else {
                ownedEndPreview = rules::previewActivation(input.puzzle, input.projectedState);
                actionEndPreview = ownedEndPreview ? &*ownedEndPreview : nullptr;
            }
        }
        if (mirrorPreview) {
            std::size_t beamCount = 0;
            for (const auto& entity : mirrorPreview->entities) {
                beamCount += entity.beamSegments.size();
            }
            FrameArray<MirrorRenderSegment> beamSegments = arena
                ? FrameArray<MirrorRenderSegment>(*arena, beamCount)
                : FrameArray<MirrorRenderSegment>();
            for (const rules::MirrorEntityPreview& entity :
                 mirrorPreview->entities) {
                const rules::MirrorEntityPreview* matchingEndEntity = nullptr;
                if (actionEndPreview) {
                    const auto match = std::ranges::find_if(
                        actionEndPreview->entities,
                        [&](const rules::MirrorEntityPreview& candidate) {
                            return candidate.player == entity.player &&
                                candidate.enemy == entity.enemy &&
                                (entity.player
                                    ? candidate.playerIndex ==
                                            entity.playerIndex &&
                                        candidate.reflectionIndex ==
                                            entity.reflectionIndex
                                    : (entity.enemy
                                            ? candidate.enemyIndex ==
                                                  entity.enemyIndex
                                            : candidate.movableIndex ==
                                                  entity.movableIndex));
                        });
                    if (match != actionEndPreview->entities.end()) {
                        matchingEndEntity = &*match;
                    }
                }
                const bool hasMatchingEndEntity =
                    matchingEndEntity != nullptr;

                const GameplayPresentation::PlayerVisual* previewPlayer =
                    entity.player && entity.playerIndex < playerVisuals.size()
                    ? &playerVisuals[entity.playerIndex]
                    : nullptr;
                const GameplayPresentation::EnemyVisual* previewEnemy =
                    entity.enemy && entity.enemyIndex < enemyVisuals.size()
                    ? &enemyVisuals[entity.enemyIndex]
                    : nullptr;
                const GameplayPresentation::EntityVisual* visual =
                    entity.player
                    ? (previewPlayer ? &previewPlayer->motion : nullptr)
                    : (entity.enemy
                            ? (previewEnemy ? &previewEnemy->motion : nullptr)
                            : (entity.movableIndex < movableVisuals.size()
                                    ? &movableVisuals[entity.movableIndex]
                                    : nullptr));
                const float progress =
                    visual && visual->animationDuration > 0.0001f
                    ? std::clamp(
                          visual->animationElapsed /
                              visual->animationDuration,
                          0.0f,
                          1.0f)
                    : 0.0f;

                FrameArray<MirrorRenderSegment> entitySegments = arena
                    ? FrameArray<MirrorRenderSegment>(*arena, entity.beamSegments.size())
                    : FrameArray<MirrorRenderSegment>();
                entitySegments.reserve(entity.beamSegments.size());
                const bool sameMirrorPath =
                    hasMatchingEndEntity &&
                    matchingEndEntity->beamSegments.size() ==
                        entity.beamSegments.size() &&
                    [&] {
                        for (std::size_t segmentIndex = 0;
                             segmentIndex < entity.beamSegments.size();
                             segmentIndex += 2) {
                            if (!(entity.beamSegments[segmentIndex].to ==
                                    matchingEndEntity
                                        ->beamSegments[segmentIndex].to)) {
                                return false;
                            }
                        }
                        return true;
                    }();
                const bool visualOnIncomingSightline =
                    visual && !entity.beamSegments.empty() &&
                    [&] {
                        const GridPosition3 start =
                            entity.beamSegments.front().from;
                        const GridPosition3 mirror =
                            entity.beamSegments.front().to;
                        const Vec3 position = visual->renderPosition;
                        if (std::abs(
                                position.z -
                                static_cast<float>(start.z)) > 0.0001f) {
                            return false;
                        }
                        if (start.x == mirror.x) {
                            const float mirrorToStart =
                                static_cast<float>(start.y - mirror.y);
                            const float mirrorToPosition =
                                position.y - static_cast<float>(mirror.y);
                            return std::abs(
                                       position.x -
                                       static_cast<float>(start.x)) <
                                    0.0001f &&
                                mirrorToStart * mirrorToPosition >= 0.0f;
                        }
                        const float mirrorToStart =
                            static_cast<float>(start.x - mirror.x);
                        const float mirrorToPosition =
                            position.x - static_cast<float>(mirror.x);
                        return std::abs(
                                   position.y -
                                   static_cast<float>(start.y)) <
                                0.0001f &&
                            mirrorToStart * mirrorToPosition >= 0.0f;
                    }();
                const bool animatePreview =
                    sameMirrorPath && visualOnIncomingSightline;
                float previewOpacity = 1.0f;
                if (input.moving && !animatePreview) {
                    const float fadeProgress = std::clamp(
                        progress /
                            std::max(
                                config::mirrorPreviewExitFadeProgress,
                                0.0001f),
                        0.0f,
                        1.0f);
                    const float smoothFade =
                        fadeProgress * fadeProgress *
                        (3.0f - 2.0f * fadeProgress);
                    previewOpacity = 1.0f - smoothFade;
                }
                if (previewOpacity <= 0.001f) {
                    continue;
                }
                const MirrorEntityPreviewContext preview {
                    entity,
                    matchingEndEntity,
                    previewPlayer,
                    previewEnemy,
                    visual,
                    progress,
                    animatePreview,
                    previewOpacity,
                };
                appendMirrorEntitySegments(
                    preview, entitySegments, beamSegments);
                // Several incoming beams may reunite at one surviving clone.
                // Draw its ghost once while retaining every reflection beam.
                const bool ghostAlreadyDrawn = entity.player &&
                    std::ranges::any_of(frame.tiles, [&](const auto& tile) {
                        return tile.effect == RenderSurfaceEffect::MirrorEnergy &&
                            tile.animationInstanceId ==
                                mirrorGhostAnimationInstance(entity.resultPlayerIndex);
                    });
                if (!ghostAlreadyDrawn) {
                    appendMirrorGhostTile(frame, input, state, mirrorPreview->after,
                        actionEndPreview ? &actionEndPreview->after : nullptr, preview);
                }
            }

            for (const MirrorRenderSegment& segment : beamSegments) {
                Vec4 haloColor = config::mirrorBeamHaloColor;
                haloColor.w *= segment.opacity;
                appendMirrorBeamRibbons(
                    frame,
                    segment,
                    config::mirrorBeamHaloWidth,
                    haloColor);
                Vec4 coreColor = config::mirrorBeamCoreColor;
                coreColor.w *= segment.opacity;
                appendMirrorBeamRibbons(
                    frame,
                    segment,
                    config::mirrorBeamCoreWidth,
                    coreColor);
            }
        }
        appendInvalidMirrorPreview(frame, input, mirrorPreview, arena);
    }
}

void applyScrollingMaterials(
    RenderFrameData& frame,
    const RenderFrameBuilder::GameplayInput& input)
{
    for (RenderFrameData::Tile& tile : frame.tiles) {
        if (tile.groundModule && tile.cell.z > 0) {
            const GridPosition3 below { tile.cell.x, tile.cell.y, tile.cell.z - 1 };
            if (input.puzzle.inBounds(below)) {
                // Visibility never changes whether native rock may extend
                // into the lower cell. Thin surfaces and water leave it free.
                const TileType support = input.puzzle.tileAt(
                    static_cast<uint32_t>(below.x), static_cast<uint32_t>(below.y), static_cast<uint32_t>(below.z));
                // Ice belongs to live movable state, never its authored cell.
                tile.groundModuleSupported = support != TileType::Ice && groundTileBottomSupport(support);
                if (const auto* movable = rules::movableAt(input.state, below)) {
                    tile.groundModuleSupported = tile.groundModuleSupported || movable->type == TileType::Ice;
                }
            }
        }
        if (tile.effect == RenderSurfaceEffect::GroundSplat) {
            bool composed = false;
            for (const auto& region : input.groundSplatRegions) {
                if (tile.cell.x >= region.origin.x && tile.cell.y >= region.origin.y &&
                    tile.cell.x < region.origin.x + static_cast<int>(region.width) &&
                    tile.cell.y < region.origin.y + static_cast<int>(region.height)) {
                    if (region.definition) {
                        applyGroundSplat(frame, tile, input.manifest,
                            region.definition->groundSplats, region.definition->groundPaint, region.origin);
                    }
                    composed = true;
                    break;
                }
            }
            if (!composed) {
                applyGroundSplat(frame, tile, input.manifest, input.puzzle.groundSplats(), input.puzzle.groundPaint());
            }
        }
        if (!tile.model.isCube() &&
            input.manifest.model(tile.model).hasScrollingMaterial()) {
            tile.beltScrollOffset = input.conveyorBeltScrollOffset;
        }
    }
}

void applyGameplayAuthoredRotations(RenderFrameData& frame, const Puzzle& puzzle)
{
    for (auto& tile : frame.tiles) {
        // Actors carry their authored orientation in GameState, so it follows
        // them when they move. Decorations have their own complete transform.
        if (tile.renderableId != 0 || tile.modelTransform || !puzzle.inBounds(tile.cell)) continue;
        const uint32_t turns = puzzle.tileRotationQuarterTurns(tile.cell);
        if (turns == 0) continue;
        const TileType authored = puzzle.authoredTileAt(
            static_cast<uint32_t>(tile.cell.x), static_cast<uint32_t>(tile.cell.y),
            static_cast<uint32_t>(tile.cell.z));
        // The static grid retains a covered plate where a unit was authored.
        // A rotation at that cell belongs to the unit, even after it moves.
        if (tileTypeIsPlate(authored) &&
            (std::ranges::find(puzzle.movableTiles(), tile.cell, &Puzzle::MovableTile::position) != puzzle.movableTiles().end() ||
                std::ranges::find(puzzle.playerStarts(), tile.cell, &Puzzle::PlayerStart::position) != puzzle.playerStarts().end() ||
                std::ranges::find(puzzle.enemyStarts(), tile.cell) != puzzle.enemyStarts().end() ||
                std::ranges::find(puzzle.minecarts(), tile.cell, &Puzzle::Minecart::cell) != puzzle.minecarts().end())) continue;
        if (tileTypeIsMovableObject(authored) || tileTypeIsPlayerStart(authored) ||
            authored == TileType::Enemy || tileTypeIsMinecart(authored) ||
            authored == TileType::MinecartGate) continue;
        applyAuthoredTileRotation(tile, turns);
    }
}

RenderFrameData buildGameplayFrame(const RenderFrameBuilder::GameplayInput& input, FrameArena* arena)
{
    RenderFrameData frame = initializeGameplayFrame(input, arena);
    appendGameplayWorld(frame, input);
    applyGameplayAuthoredRotations(frame, input.puzzle);
    // An edge has its own direction, independent of a rotated tile in the cell.
    for (const auto& fence : input.puzzle.fences()) {
        if (input.visibleCell && !input.visibleCell(fence.cell)) continue;
        frame.tiles.push_back(tileVisual(fence.tile, fence.cell, input.manifest, input.settings));
    }
    appendGameplayEntities(frame, input, arena);
    appendAttachedEnds(frame, input);
    input.presentation.appendWaterRippleRenderData(frame);
    input.presentation.appendRockScratchRenderData(frame);
    appendMirrorPreview(frame, input, arena);
    appendControlComponents(frame, input);
    applyScrollingMaterials(frame, input);
    if (input.ambientLife) {
        appendAmbientLife(frame, input.manifest, input.settings);
    }
    const std::span tiles(frame.tiles.data(), frame.tiles.size());
    processGroundBodyGeometry(tiles, arena);
    processCliffWallGeometry(tiles, input.manifest, arena);
    processJoinedWallGeometry(tiles, input.manifest, arena);
    processGroundTileGeometry(tiles, input.manifest, arena);
    if (input.settings.geometry.processGroundGeometry) {
        processGroundGeometry(tiles, input.manifest, arena, input.groundGeometryCache);
        if (input.settings.geometry.smoothGroundRim) {
            frame.requestedGroundRimWidth = input.settings.geometry.groundRimWidth;
            frame.requestedGroundRimDepth = input.settings.geometry.groundRimDepth;
            for (auto& tile : frame.tiles) if (tile.groundGeometryEligible) {
                tile.groundRimWidth = frame.requestedGroundRimWidth;
                tile.groundRimDepth = frame.requestedGroundRimDepth;
            }
        }
    }
    return frame;
}

} // namespace

void applyLevelBackground(
    RenderFrameData& frame,
    LevelType type,
    IslandBiome biome,
    std::optional<std::span<const BackgroundIsland>> bakedIslands,
    const AssetManifest& manifest)
{
    frame.backgroundIslandCount = 0;
    if (type == LevelType::Grounded) {
        // No sky, so nothing that draws it, floats in it, hangs under the
        // board in it or is cut out of its clouds.
        frame.skyCloudsEnabled = false;
        frame.backgroundColor = config::groundedBackgroundColor;
        frame.flatBackground = true;
        frame.lighting.backgroundIslands.enabled = false;
        frame.lighting.islandMist.enabled = false;
        frame.lighting.cloudLight.enabled = false;
        frame.lighting.islandShadow.enabled = false;
        return;
    }
    if (bakedIslands) {
        frame.backgroundIslandSource = RenderFrameData::BackgroundIslandSource::Baked;
        frame.backgroundIslandCount = static_cast<uint32_t>(
            std::min(bakedIslands->size(), frame.backgroundIslands.size()));
        std::copy_n(bakedIslands->begin(), frame.backgroundIslandCount, frame.backgroundIslands.begin());
    } else {
        frame.backgroundIslandSource = RenderFrameData::BackgroundIslandSource::WorldGrid;
    }
    frame.lighting.backgroundIslands.placement.biome = biome;
    if (frame.lighting.backgroundIslands.enabled &&
        (!bakedIslands || frame.backgroundIslandCount != 0)) {
        frame.backgroundIslandModels = resolveBackgroundIslandModels(manifest, biome);
    }
}

RenderFrameData::CameraExtent RenderFrameBuilder::cameraExtent(const BoardZoom& zoom)
{
    return {
        .originX = zoom.cell.x,
        .originY = zoom.cell.y,
        .originZ = zoom.cell.z,
        .width = zoom.width,
        .height = zoom.height,
        .depth = zoom.depth,
        .scale = zoom.scale,
    };
}

RenderFrameData RenderFrameBuilder::buildGameplay(const GameplayInput& input)
{
    return buildGameplayFrame(input, nullptr);
}

RenderFrameData RenderFrameBuilder::buildGameplay(
    const GameplayInput& input,
    FrameArena& arena)
{
    return buildGameplayFrame(input, &arena);
}

} // namespace sokoban
