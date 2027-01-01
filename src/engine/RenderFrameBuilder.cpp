#include "engine/RenderFrameBuilder.hpp"

#include "engine/ActionFeedbackConfig.hpp"
#include "engine/AmbientMotes.hpp"
#include "engine/AnimationCatalog.hpp"
#include "engine/Beams.hpp"
#include "engine/Lookup.hpp"
#include "engine/ControlVisuals.hpp"
#include "engine/ElevatorVisuals.hpp"
#include "engine/GateEffect.hpp"
#include "engine/GemVisuals.hpp"
#include "engine/GroundTileGeometry.hpp"
#include "engine/MinecartGateVisuals.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/PistonVisuals.hpp"
#include "engine/RenderFrameParts.hpp"
#include "engine/RobotVisuals.hpp"
#include "engine/RotatorVisuals.hpp"
#include "engine/Rules.hpp"
#include "engine/StateUnits.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/CameraConfig.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/MirrorConfig.hpp"
#include "engine/render/RenderAssetRequirements.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/SongAreaConfig.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

// The gameplay frame.
//
// Everything both builders share - water, ladders, decorations, the selector,
// the camera extent and the small shaping helpers - lives in
// RenderFrameParts.hpp. What is left here is what only gameplay does: the
// static world, actors and their animations, and the mirror preview.

namespace sokoban {

using namespace renderFrameParts;

namespace {

using Input = RenderFrameBuilder::GameplayInput;
using EntityVisual = GameplayPresentation::EntityVisual;
using ActorVisual = GameplayPresentation::AnimatedActorVisual;
using RenderTile = RenderFrameData::Tile;

constexpr float quarterTurnRadians = pi * 0.5f;
constexpr Vec4 white { 1.0f, 1.0f, 1.0f, 1.0f };

bool cellVisible(const Input& input, GridPosition3 cell)
{
    return !input.visibleCell || input.visibleCell(cell);
}

// A device's link colour, dimmer while nothing engages it.
Vec4 deviceColor(Vec3 color, bool engaged, float restingBrightness)
{
    return toVec4(color * (engaged ? 1.0f : restingBrightness), 1.0f);
}

const EntityVisual& motionOf(const EntityVisual& visual) { return visual; }
const EntityVisual& motionOf(const ActorVisual& visual) { return visual.motion; }

// The presentation keeps one visual for each entry of the state's lists, but
// lags behind while an action adds or removes some.
template <typename Entry>
const Entry* entryAt(const std::vector<Entry>& entries, std::size_t index)
{
    return index < entries.size() ? &entries[index] : nullptr;
}

template <typename Visitor>
void forEachUnitMotion(const GameplayPresentation& presentation, Visitor visit)
{
    for (const auto& player : presentation.players()) visit(player.motion);
    for (const auto& movable : presentation.movables()) visit(movable);
    for (const auto& enemy : presentation.enemies()) visit(enemy.motion);
}

// The first hero the player steers.
std::size_t primaryPlayerIndex(const Input& input)
{
    for (std::size_t i = 0; input.activeHeroController != invalidEntityId &&
         i < input.state.players.size(); ++i) {
        if (rules::playerControllerId(input.state, i) == input.activeHeroController) return i;
    }
    return 0;
}

float motionProgress(const EntityVisual& motion)
{
    return motion.moving && motion.animationDuration > 0.0f
        ? std::clamp(motion.animationElapsed / motion.animationDuration, 0.0f, 1.0f)
        : 0.0f;
}

// How far the furthest of the motions under way has come. There is no single
// action clock once actions overlap.
float furthestMotionProgress(const GameplayPresentation& presentation)
{
    float progress = 0.0f;
    forEachUnitMotion(presentation, [&](const EntityVisual& motion) {
        progress = std::max(progress, motionProgress(motion));
    });
    return progress;
}

GridPosition3 motionEndpointCell(const EntityVisual& motion, bool end)
{
    return nearestCell(motion.moving
        ? (end ? motion.animationEnd : motion.animationStart) : motion.renderPosition);
}

uint32_t movableModelQuarterTurns(const GameState::Movable& movable)
{
    for (const auto direction : { rules::robotDirection(movable),
             rules::turretDirection(movable), rules::beamEmitterDirection(movable) }) {
        if (direction) return rules::facingQuarterTurns(*direction);
    }
    const uint32_t mirrorTurns =
        tileTypeIsMirror(movable.type) ? *tileTypeQuarterTurns(movable.type) : 0;
    return (mirrorTurns + movable.quarterTurns) % 4;
}

// ------------------------------------------------------- Riding on platforms

// The lily pad in `cell` at the start or the end of the motions under way, or below
// it with nothing between them but more units. A chained action's committed and
// projected cells can be many hops away from the current motion, so each unit
// counts where its own motion starts or ends.
std::optional<std::size_t> supportingLilyPad(const Input& input, GridPosition3 cell, bool end)
{
    const auto unitIn = [&](const auto& units, const auto& visuals, bool pads = false) {
        for (std::size_t index = 0; index < units.size(); ++index) {
            const auto* visual = entryAt(visuals, index);
            if (rules::isLive(units[index]) && rules::isThinFloor(units[index]) == pads &&
                (visual ? motionEndpointCell(motionOf(*visual), end) : units[index].cell) == cell) {
                return std::optional { index };
            }
        }
        return std::optional<std::size_t> {};
    };
    for (;;) {
        if (const auto pad = unitIn(input.state.movables, input.presentation.movables(), true)) return pad;
        if (--cell.z < 0 || (!unitIn(input.state.movables, input.presentation.movables()) &&
                !unitIn(input.state.enemies, input.presentation.enemies()) &&
                !unitIn(input.state.players, input.presentation.players()))) {
            return std::nullopt;
        }
    }
}

// One on water, zero on land, and in between while the pad moves between them.
float lilyPadFloatingAmount(const Input& input, std::size_t index)
{
    const auto floats = [&](const GameState& state, GridPosition3 cell) {
        return rules::isOpenWater(input.puzzle, state, cell) ? 1.0f : 0.0f;
    };
    const auto* visual = entryAt(input.presentation.movables(), index);
    if (!visual) return floats(input.state, input.state.movables[index].cell);
    const float before = floats(input.state, motionEndpointCell(*visual, false));
    if (!visual->moving) return before;
    return lerp(before, floats(input.projectedState, motionEndpointCell(*visual, true)),
        motionProgress(*visual));
}

// How far what a unit stands on lifts it above its cell.
float riderElevationOffset(const Input& input, const EntityVisual& motion)
{
    const auto offsetFor = [&](bool end) {
        const GridPosition3 cell = motionEndpointCell(motion, end);
        // Walking on and off the shallow platform blends the height of its
        // deck. During the ride both motion endpoints share the lift's cell.
        for (const auto& lift : input.presentation.elevators()) {
            if (motionEndpointCell(lift, end) == cell) return config::elevatorPlatformHeight;
        }
        const auto index = supportingLilyPad(input, cell, end);
        const auto* pad = index ? entryAt(input.presentation.movables(), *index) : nullptr;
        return pad ? lilyPadRideOffset(xy(pad->renderPosition), lilyPadFloatingAmount(input, *index),
            input.presentation.worldAnimationTimeSeconds()) : 0.0f;
    };
    const float start = offsetFor(false);
    const float end = offsetFor(true);
    const float progress = motionProgress(motion);
    if (!motion.moving || std::abs(end - start) <= 0.0001f) {
        return lerp(start, end, progress);
    }
    // The thin leaf lies just below the bank, and boarding it can be the arced hop
    // of a stone. Blend the heights of what holds it, with the lift of that arc.
    const float arcLift = 4.0f * motion.arcHeight * progress * (1.0f - progress);
    return lerp(motion.animationStart.z + start, motion.animationEnd.z + end, progress) -
        motion.renderPosition.z + arcLift;
}

// ----------------------------------------------------------- The static world

// Buttons, levers and pressure plates are drawn as a fixed housing and the
// part that moves in it.
void appendControlComponents(RenderFrameData& frame, const Input& input)
{
    constexpr float leverSwing = 40.0f * quarterTurnRadians / 90.0f;
    constexpr float buttonPress = 0.024f * 0.7071067811865475244f;
    const std::size_t originalTileCount = frame.tiles.size();
    for (std::size_t index = 0; index < originalTileCount; ++index) {
        const RenderTile original = frame.tiles[index];
        if (original.pickOnly || original.isEditorPreview || original.modelTransform ||
            original.effect != RenderSurfaceEffect::PlateEnergy) {
            continue;
        }
        const auto control = input.puzzle.plateAt(original.cell);
        const auto parts = control ? controlModelParts(input.manifest, *control) : std::nullopt;
        if (!parts) {
            continue;
        }
        const bool lever = tileTypeIsLever(*control);
        const bool combinedPose = original.model == input.manifest.modelForTile(*control) ||
            (lever && original.model == input.manifest.findModelIdByName("LeverOn"));
        if (!combinedPose) {
            continue;
        }
        const float settledActivation = !tileTypeIsButton(*control) &&
            rules::isPressurePlateActive(input.puzzle, input.state, original.cell) ? 1.0f : 0.0f;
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
        const ModelTransformPoints points = IsoScenePreparer::modelTransformPoints(original);
        const Vec3 at = pivot + movement;

        frame.tiles[index].model = parts->base;
        RenderTile moving = original;
        moving.model = parts->moving;
        // The base retains the logical cell's hit box and camera extent.
        // Different component model ids distinguish their retained renderables.
        moving.pickable = false;
        moving.affectsCameraFit = false;
        moving.modelTransform = RenderFrameData::ModelTransform {
            .translation = points.origin + ((points.xPoint - points.origin) * at.x +
                (points.yPoint - points.origin) * at.y + (points.zPoint - points.origin) * at.z),
            .rotationRadians = { 0.0f, lever ? leverSwing * activation : 0.0f,
                static_cast<float>(original.modelRotationQuarterTurns % 4) * quarterTurnRadians +
                    original.modelRotationOffsetRadians },
            .scale = { original.size.x, original.size.y, original.height },
            .pivot = pivot,
        };
        frame.tiles.push_back(moving);
    }
}

void appendCrumblingFloor(RenderFrameData& frame, const Input& input, GridPosition3 cell)
{
    const auto age = input.presentation.floorBreakAge(cell);
    if (age ? *age >= GameplayPresentation::floorBreakDuration
            : rules::liveTileAt(input.puzzle, input.state, cell) != TileType::CrumblingFloor) {
        return;
    }
    auto slab = tileVisual(TileType::CrumblingFloor, cell, input.manifest, input.settings);
    if (age && *age > 0.0f) {
        // Only falling slabs need a skin. Both views use the same mesh so
        // the shards separate precisely along the intact tile's cracks.
        const auto shards = input.manifest.findModelIdByName("CrumblingFloorShards");
        if (!shards) return;
        slab.model = *shards;
        slab.animation = input.manifest.animationIdByName("FloorCrumble");
        slab.animationInstanceId = authoredAnimationInstance(TileType::CrumblingFloor, cell);
        slab.animationTimeSeconds = *age;
        slab.animationLoops = false;
        slab.animationCrossfades = false;
        slab.pickable = false;
        slab.affectsCameraFit = false;
    }
    frame.tiles.push_back(slab);
}

void appendMinecartGate(RenderFrameData& frame, const Input& input, GridPosition3 cell)
{
    float openness = 0.0f;
    for (std::size_t index = 0; index < input.state.minecarts.size(); ++index) {
        const auto* cart = entryAt(input.presentation.minecarts(), index);
        openness = std::max(openness, cart
            ? minecartGateOpenness(cell, cart->renderPosition,
                  cart->animationStart, cart->animationEnd, cart->moving)
            : minecartGateOpenness(cell, toVec3(input.state.minecarts[index].cell), {}, {}, false));
    }
    appendMinecartGateVisual(frame, cell, input.puzzle.plateAt(cell).value_or(TileType::Air),
        openness, 1.0f, false, input.puzzle.tileRotationQuarterTurns(cell));
}

// A sunken movable has become part of the ground.
RenderTile sunkenMovableTile(const Input& input, std::size_t index)
{
    const GameState::Movable& movable = input.state.movables[index];
    auto tile = tileVisual(movable.type, movable.cell, input.manifest, input.settings);
    tile.baseElevation -= config::sunkenMovableDepthBelowGround;
    tile.blurBehind = false;
    tile.facetedInteractionOutline = false;
    tile.renderableId = rules::idAt(input.state.movables, index);
    tile.modelRotationQuarterTurns = movableModelQuarterTurns(movable);
    if (tileTypeIsRobot(movable.type)) {
        const auto* visual = entryAt(input.presentation.movables(), index);
        tile.animationInstanceId = tile.renderableId;
        tile.animationTimeSeconds = visual ? visual->robotDriveTimeSeconds : 0.0f;
    }
    aimEmitterVertically(tile, movable.type);
    return tile;
}

// Devices with moving parts, water and ladders have passes of their own.
bool drawnByStaticPass(TileType tile)
{
    return tile != TileType::Air && tile != TileType::Ladder &&
        tile != TileType::GemReceiver && !tileTypeIsWater(tile) &&
        !tileTypeIsGate(tile) && !tileTypeIsRotator(tile) && !tileTypeIsLockPlate(tile) &&
        !tileTypeIsPiston(tile) && !tileTypeIsPowerup(tile) &&
        !tileTypeIsElevator(tile) && !tileTypeIsMinecart(tile);
}

// A tile of the grid, or a plate, as the board's signals color it.
RenderTile plateOrTileVisual(const Input& input, TileType type, GridPosition3 cell)
{
    RenderTile tile = tileVisual(type, cell, input.manifest, input.settings);
    if (tileTypeIsLever(type) && contains(input.state.activeLevers, cell)) {
        tile.model = input.manifest.findModelIdByName("LeverOn").value_or(tile.model);
    }
    if (tileTypeIsSignalSource(type)) {
        if (const auto linkColor = input.puzzle.pressurePlateLinkColor(cell)) {
            tile.color = deviceColor(*linkColor,
                rules::isPressurePlateActive(input.puzzle, input.state, cell), 0.42f);
        }
    }
    return tile;
}

void appendStaticCell(RenderFrameData& frame, const Input& input, GridPosition3 cell)
{
    const GameState& state = input.state;
    if (const auto* sunken = rules::fallenMovableAt(state, cell)) {
        const auto index = static_cast<std::size_t>(sunken - state.movables.data());
        const auto* visual = entryAt(input.presentation.movables(), index);
        if (!visual || !visual->moving) {
            frame.tiles.push_back(sunkenMovableTile(input, index));
            return;
        }
    }
    const TileType type = input.puzzle.tileAt(cell);
    if (!drawnByStaticPass(type)) {
        return;
    }
    if (type == TileType::CrumblingFloor) {
        appendCrumblingFloor(frame, input, cell);
        return;
    }
    if (type == TileType::MinecartGate) {
        appendMinecartGate(frame, input, cell);
        return;
    }
    if (type == TileType::End && rules::endSupportMovableIndex(input.puzzle, cell)) {
        // Goals authored on a movable's top follow that support in a later
        // pass instead of leaving a copy in the grid.
        return;
    }
    RenderTile tile = plateOrTileVisual(input, type, cell);
    if (tileTypeIsPortal(type)) {
        const Puzzle::Portal* portal = input.puzzle.portalAt(cell);
        tile.color = deviceColor(portal ? portal->color : Vec3 { 0.64f, 0.30f, 1.0f },
            input.puzzle.portalExit(cell).has_value(), 0.35f);
        appendPortalVisual(frame, tile, type, input.presentation.worldAnimationTimeSeconds(),
            input.manifest.findTextureIdByName(config::turretGlowTextureName));
        return;
    }
    frame.tiles.push_back(tile);
}

// Units standing on a plate leave it in the board grid, where the static pass
// draws it. Carts, gates and water stay in the grid and keep what they cover in
// metadata, so it is drawn here.
void appendCoveredPlates(RenderFrameData& frame, const Input& input)
{
    for (const Puzzle::Plate& plate : input.puzzle.coveredPlates()) {
        const TileType occupant = input.puzzle.authoredTileAt(plate.cell);
        const bool water = tileTypeIsWater(occupant);
        if ((water || tileTypeIsMinecart(occupant) || tileTypeIsGate(occupant) ||
                occupant == TileType::MinecartGate) &&
            cellVisible(input, plate.cell)) {
            RenderTile tile = plateOrTileVisual(input, plate.tile, plate.cell);
            if (water) tile.baseElevation += config::plateHeightAboveWaterBed;
            frame.tiles.push_back(tile);
        }
    }
}

void appendWardrobes(RenderFrameData& frame, const Input& input)
{
    for (const GameState::Wardrobe& wardrobe : input.state.wardrobes) {
        if (cellVisible(input, wardrobe.cell)) {
            appendWardrobeMarker(frame, wardrobe.cell, wardrobe.character, input.manifest,
                input.animations, AnimationUse::PlayerIdle,
                input.presentation.worldAnimationTimeSeconds());
        }
    }
}

void appendPowerups(RenderFrameData& frame, const Input& input)
{
    const auto glow = input.manifest.findTextureIdByName("ParticleGlow");
    const float time = input.presentation.worldAnimationTimeSeconds();
    for (const auto& powerup : input.puzzle.powerups()) {
        if (contains(input.state.collectedPowerups, powerup.cell) ||
            !cellVisible(input, powerup.cell)) {
            continue;
        }
        auto item = tileVisual(powerup.type, powerup.cell, input.manifest, input.settings);
        applyAuthoredTileRotation(item, input.puzzle.tileRotationQuarterTurns(powerup.cell));
        item.color = white;
        item.showGrid = false;
        frame.tiles.push_back(item);
        if (glow.isNone()) continue;
        // Small warm embers make the sword pickup readable against the
        // ground without covering its blade or leather backing.
        for (int spark = 0; spark < 10; ++spark) {
            const float seed = static_cast<float>(spark);
            const float age = std::fmod(time * 0.55f + seed * 0.618034f, 1.0f);
            const float angle = seed * 2.399963f + time * 0.3f;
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
}

// Receivers keep their authored open frame and claw heights instead of
// compressing into a pressure-plate pad. Every receiver is drawn once,
// including the ones retained underneath a movable in @plate metadata.
void appendGemReceivers(RenderFrameData& frame, const Input& input)
{
    for (const GridPosition3 cell : input.puzzle.gemReceivers()) {
        if (!cellVisible(input, cell)) continue;
        auto receiver = tileVisual(TileType::GemReceiver, cell, input.manifest, input.settings);
        const float activation = input.presentation.controlActivation(cell).value_or(
            rules::isGemReceiverActive(input.puzzle, input.state, cell) ? 1.0f : 0.0f);
        receiver.model = gemReceiverModel(input.manifest, activation >= 0.5f);
        frame.tiles.push_back(receiver);
    }
}

void appendSelectors(RenderFrameData& frame, const Input& input)
{
    for (const Puzzle::PuzzleSelector& selector : input.puzzle.selectors()) {
        if (!cellVisible(input, selector.cell)) continue;
        appendSelector(frame, selector, input.manifest, input.selectorState, false, false,
            input.selectorInstanceState ? input.selectorInstanceState(selector) : std::nullopt);
    }
}

// How far a gate has opened, from 0 to 1. The projected state includes deferred
// slides before they start. Hold the committed pose until the gate's own track
// takes over.
float gateOpenness(const Input& input, const Puzzle::Gate& gate)
{
    return input.presentation.controlActivation(gate.cell).value_or(
        rules::isGateOpen(input.puzzle, input.state, gate) ? 1.0f : 0.0f);
}

// How far what a gate is taking up has come out of its cell, so that the gate
// stays right under it: the lowest unit on its way up, or down in an undo.
std::optional<float> liftedOutOfGate(const Input& input, const Puzzle::Gate& gate)
{
    std::optional<float> lifted;
    const Vec3 bottom = toVec3(gate.cell);
    const auto look = [&](const EntityVisual& unit) {
        const Vec3 at = unit.renderPosition;
        if (!unit.moving || unit.animationEnd.z <= unit.animationStart.z || at.z < bottom.z ||
            at.z > bottom.z + 1.0f || distance(xy(at), xy(bottom)) > 0.01f) {
            return;
        }
        lifted = std::min(lifted.value_or(1.0f), at.z - bottom.z);
    };
    for (const auto& unit : input.presentation.players()) look(unit.motion);
    for (const auto& unit : input.presentation.enemies()) look(unit.motion);
    for (const auto& unit : input.presentation.movables()) look(unit);
    return lifted;
}

void appendGates(RenderFrameData& frame, const Input& input)
{
    for (const Puzzle::Gate& gate : input.puzzle.gates()) {
        if (!cellVisible(input, gate.cell)) continue;
        const float time = input.presentation.worldAnimationTimeSeconds();
        const float closed = 1.0f - gateOpenness(input, gate);
        const float openFrame = rules::isGateGoneForGood(input.puzzle, input.state, gate)
            ? 0.0f : config::gateOpenFrameOpacity;
        if (const float risen = gate.lifts ? liftedOutOfGate(input, gate).value_or(closed) : closed;
            gate.lifts && risen > 0.001f && risen < 0.999f) {
            appendRisingGate(frame, gate, input.manifest, risen, time, openFrame);
            continue;
        }
        appendGateEffect(frame, gate, input.manifest, closed, time, std::nullopt, openFrame);
    }
}

void appendPistons(RenderFrameData& frame, const Input& input)
{
    for (std::size_t index = 0; index < input.puzzle.pistons().size(); ++index) {
        const auto& piston = input.puzzle.pistons()[index];
        if (!cellVisible(input, piston.cell) &&
            !cellVisible(input, rules::pistonHeadCell(input.puzzle, piston))) {
            continue;
        }
        const auto* settled = entryAt(input.state.pistons, index);
        const float extension = input.presentation.controlActivation(piston.cell).value_or(
            settled && settled->extended ? 1.0f : 0.0f);
        appendPistonVisual(frame, piston.cell, input.puzzle.tileAt(piston.cell),
            deviceColor(piston.color, rules::isPistonEngaged(input.puzzle, input.state, piston), 0.72f),
            extension, input.manifest);
    }
}

// Signed clockwise quarter turns from `from` to `to`: -1, 0, 1 or 2.
int quarterTurnDelta(uint8_t from, uint8_t to)
{
    const int delta = ((static_cast<int>(to) - static_cast<int>(from)) % 4 + 4) % 4;
    return delta == 3 ? -1 : delta;
}

template <typename Unit>
int quarterTurnDeltaAt(const std::vector<Unit>& committed,
    const std::vector<Unit>& projected, std::size_t index)
{
    return index < committed.size() && index < projected.size()
        ? quarterTurnDelta(committed[index].quarterTurns, projected[index].quarterTurns) : 0;
}

// The quarter turns an in-flight action is applying to whatever will stand on
// `cell` once it commits. Zero when nothing there is being turned.
int quarterTurnsInFlightAt(const Input& input, GridPosition3 cell)
{
    const GameState& committed = input.state;
    const GameState& projected = input.projectedState;
    int turns = 0;
    const auto turnUnits = [&](const auto& before, const auto& after) {
        for (std::size_t i = 0; i < after.size() && turns == 0; ++i) {
            if (after[i].cell == cell && rules::isLive(after[i])) {
                turns = quarterTurnDeltaAt(before, after, i);
            }
        }
    };
    turnUnits(committed.players, projected.players);
    turnUnits(committed.movables, projected.movables);
    turnUnits(committed.enemies, projected.enemies);
    return turns != 0 ? turns
        : quarterTurnDelta(rules::mirrorQuarterTurnsAt(committed, cell),
              rules::mirrorQuarterTurnsAt(projected, cell));
}

void appendRotatorsAndLockPlates(RenderFrameData& frame, const Input& input)
{
    const float turnProgress = smoothstep(furthestMotionProgress(input.presentation));
    for (const Puzzle::Rotator& rotator : input.puzzle.rotators()) {
        if (!cellVisible(input, rotator.cell)) continue;
        // The gear spins with whatever the in-flight action is turning on
        // it. Twelve teeth make a quarter turn end on the same silhouette.
        const int turning = quarterTurnsInFlightAt(input, rotator.cell);
        appendRotatorPlate(frame, rotator.cell, input.puzzle.tileAt(rotator.cell),
            deviceColor(rotator.color, rules::isRotatorEngaged(input.puzzle, input.state, rotator),
                config::rotatorIdleBrightness),
            static_cast<float>(turning) * quarterTurnRadians * turnProgress, input.manifest);
    }
    for (const auto& plate : input.puzzle.lockPlates()) {
        if (!cellVisible(input, plate.cell)) continue;
        frame.tiles.push_back(rotatorPlateTile(plate.cell,
            deviceColor(plate.color, rules::isLockPlateEnabled(input.puzzle, input.state, plate), 0.45f),
            input.manifest.modelForTile(TileType::LockPlate)));
    }
}

// Marks the empty landings of an elevator with four open corners. The shaft
// stays transparent so that a player on the lower stop remains visible.
void appendElevatorLandingMarks(RenderFrameData& frame, const Input& input,
    const Puzzle::Elevator& elevator, float platformHeight)
{
    constexpr float length = 0.22f;
    constexpr float width = 0.05f;
    for (const int z : elevator.levels) {
        const GridPosition3 stop { elevator.cell.x, elevator.cell.y, z };
        if (std::abs(platformHeight - static_cast<float>(z)) < config::elevatorPlatformHeight ||
            !cellVisible(input, stop)) {
            continue;
        }
        for (int corner = 0; corner < 4; ++corner) {
            for (const Vec2 size : { Vec2 { length, width }, Vec2 { width, length - width } }) {
                const float insetY = size.x == width ? width : 0.0f;
                frame.tiles.push_back({
                    .cell = stop,
                    .position = {
                        static_cast<float>(stop.x) + ((corner & 1) ? 1.0f - size.x : 0.0f),
                        static_cast<float>(stop.y) + ((corner & 2) ? 1.0f - size.y - insetY : insetY),
                    },
                    .size = size,
                    .color = toVec4(elevator.color, 1.0f),
                    .baseElevation = static_cast<float>(z),
                    .height = 0.035f,
                    .pickable = false,
                    .showGrid = false,
                    .affectsCameraFit = false,
                });
            }
        }
    }
}

// Platforms draw where the presentation has them, so they travel with their
// riders. The static pass leaves out the cells they were authored in.
void appendElevators(RenderFrameData& frame, const Input& input)
{
    for (std::size_t index = 0; index < input.puzzle.elevators().size(); ++index) {
        const Puzzle::Elevator& elevator = input.puzzle.elevators()[index];
        const GridPosition3 cell = rules::elevatorPlatformCell(input.puzzle, input.state, index);
        const auto* visual = entryAt(input.presentation.elevators(), index);
        const Vec3 position = visual ? visual->renderPosition : toVec3(cell);
        const GridPosition3 drawnCell { cell.x, cell.y, static_cast<int>(std::lround(position.z)) };
        appendElevatorLandingMarks(frame, input, elevator, position.z);
        if (!cellVisible(input, drawnCell)) continue;
        const float brightness = rules::isElevatorEngaged(input.puzzle, input.state, elevator)
            ? 1.0f : config::elevatorIdleBrightness;
        // Never scaled: the deck must match the rider offset at every scale.
        RenderTile platform = elevatorPlatformTile(drawnCell, position,
            elevatorPlatformColor(elevator.color, brightness),
            input.manifest.modelForTile(TileType::Elevator));
        platform.renderableId = resolvedEntityId(EntityKind::Elevator, invalidEntityId, index);
        applyAuthoredTileRotation(platform, input.puzzle.tileRotationQuarterTurns(elevator.cell));
        frame.tiles.push_back(platform);
    }
}

void appendMinecarts(RenderFrameData& frame, const Input& input)
{
    for (std::size_t index = 0; index < input.puzzle.minecarts().size(); ++index) {
        const Puzzle::Minecart& minecart = input.puzzle.minecarts()[index];
        const GridPosition3 cell = rules::minecartPlatformCell(input.puzzle, input.state, index);
        const auto* visual = entryAt(input.presentation.minecarts(), index);
        const Vec3 position = visual ? visual->renderPosition : toVec3(cell);
        const GridPosition3 drawnCell {
            static_cast<int>(std::lround(position.x)),
            static_cast<int>(std::lround(position.y)),
            cell.z,
        };
        if (!cellVisible(input, drawnCell)) continue;
        // The cart lies along its rail, or along its way while it moves.
        TileType rail = input.puzzle.tileAt(cell);
        if (visual && visual->moving) {
            const Vec3 way = visual->animationEnd - visual->animationStart;
            rail = std::abs(way.x) >= std::abs(way.y)
                ? TileType::RailStraightEastWest : TileType::RailStraightNorthSouth;
        } else if (tileTypeIsMinecart(rail) || rail == TileType::MinecartGate) {
            rail = input.puzzle.plateAt(cell).value_or(TileType::Air);
        }
        RenderTile cart {
            .cell = drawnCell,
            .position = xy(position),
            .color = deviceColor(minecart.color,
                rules::isMinecartEngaged(input.puzzle, input.state, minecart), 0.82f),
            .baseElevation = position.z,
            .height = 1.0f,
            .showGrid = false,
            .interactionOutline = true,
            .model = input.manifest.modelForTile(TileType::Minecart),
            .renderableId = resolvedEntityId(EntityKind::Minecart, invalidEntityId, index),
            .modelRotationQuarterTurns = tileTypeQuarterTurns(rail).value_or(0),
            // The center lamp carries the link color. Keep the deck and fittings untinted.
            .effect = RenderSurfaceEffect::PlateEnergy,
        };
        applyAuthoredTileRotation(cart, input.puzzle.tileRotationQuarterTurns(minecart.cell));
        frame.tiles.push_back(cart);
    }
}

// Water and ladders depend on their neighbours, which count even where only a
// part of the board is visible.
void appendWaterAndLadders(RenderFrameData& frame, const Input& input)
{
    const Puzzle& puzzle = input.puzzle;
    const auto boardTileAt = [&](GridPosition3 cell) {
        // Only spent slabs alter the static shoreline. Keep the authored
        // water and ladder queries independent of moving platform positions.
        const TileType tile = puzzle.tileAt(cell);
        if (tileTypeIsGate(tile) && puzzle.gateHoldsWater(cell)) {
            return gateOpenness(input, *puzzle.gateAt(cell)) >= 1.0f ? TileType::Water : tile;
        }
        return tile == TileType::CrumblingFloor
            ? rules::liveTileAt(puzzle, input.state, cell) : tile;
    };
    const auto shorelineAt = [&](GridPosition3 cell) {
        // Most neighbours of the outer rings are open sea.
        if (static_cast<uint32_t>(cell.x) >= puzzle.width() ||
            static_cast<uint32_t>(cell.y) >= puzzle.height()) return false;
        return tileTypeBanksWater(boardTileAt(cell));
    };
    // Filled water still surrounds the sunken object. It blocks gameplay
    // currents, so use still water when resolving visible stream connections.
    const auto surfaceTileAt = [&](GridPosition3 cell) {
        const TileType tile = boardTileAt(cell);
        return tileTypeIsWaterStream(tile) &&
                !rules::isOpenWater(puzzle, input.state, { cell.x, cell.y, cell.z + 1 })
            ? TileType::Water : tile;
    };
    puzzle.forEachCell([&](GridPosition3 cell) {
        const TileType tile = boardTileAt(cell);
        if (tileTypeIsWater(tile) && cellVisible(input, cell)) {
            appendWaterCell(frame, cell, shorelineAt, surfaceTileAt);
        } else if (tileTypeIsGate(tile) && puzzle.gateHoldsWater(cell) && cellVisible(input, cell)) {
            // The water rises in a gate as it opens. Until it is level with
            // the water around it, that has sides here as at any open edge.
            const float openness = gateOpenness(input, *puzzle.gateAt(cell));
            if (openness <= 0.0f) return;
            if (auto* const water = appendWaterCell(frame, cell, shorelineAt, surfaceTileAt)) {
                water->elevation = lerp(static_cast<float>(cell.z), water->elevation, openness);
            }
        } else if (tile == TileType::Ladder && cellVisible(input, cell)) {
            appendLadderSegmentsForCell(frame, cell, boardTileAt, input.manifest);
        }
    });
    for (auto& water : frame.waterSurfaces) {
        appendWaterCellEdges(frame, water, [&](GridPosition3 adjacent) {
            return !puzzle.inBounds(adjacent) &&
                    puzzle.waterLayer() == static_cast<uint32_t>(adjacent.z)
                ? TileType::Water : boardTileAt(adjacent);
        });
    }
    if (puzzle.waterLayer() && !input.visibleCell) {
        appendUnboundedWaterExterior(
            frame, puzzle.width(), puzzle.height(), *puzzle.waterLayer(), shorelineAt);
    }
    setWaterOffshoreDistances(frame, shorelineAt);
}

// The roots of every tree that has no ground under it, around whatever is there.
void appendTreeRoots(RenderFrameData& frame, const Input& input)
{
    const auto model = input.manifest.findModelIdByName(treeRootsModelName);
    if (!model) return;
    for (const GameState::Movable& tree : input.state.movables) {
        if (tree.type != TileType::Tree || tree.dead || tree.fallen) continue;
        const int depth = rules::treeRootDepth(input.puzzle, input.state, tree.cell);
        for (int layer = 1; layer <= depth; ++layer) {
            const GridPosition3 cell { tree.cell.x, tree.cell.y, tree.cell.z - layer };
            if (!cellVisible(input, cell)) continue;
            // Whoever stands inside is what gets picked.
            frame.tiles.push_back({
                .cell = cell,
                .position = toVec2(cell),
                .color = tileColor(TileType::Tree),
                .baseElevation = static_cast<float>(cell.z),
                .height = 1.0f,
                .pickable = false,
                .showGrid = false,
                .affectsCameraFit = false,
                .model = *model,
            });
        }
    }
}

void appendWorld(RenderFrameData& frame, const Input& input)
{
    frame.tiles.reserve(static_cast<std::size_t>(input.puzzle.width()) *
        input.puzzle.height() * input.puzzle.depth());
    input.puzzle.forEachCell([&](GridPosition3 cell) {
        if (cellVisible(input, cell)) appendStaticCell(frame, input, cell);
    });
    appendWardrobes(frame, input);
    appendCoveredPlates(frame, input);
    appendPowerups(frame, input);
    appendGemReceivers(frame, input);
    appendDecorations(frame, input.puzzle.decorations(), input.manifest,
        { .visibleCell = &input.visibleCell });
    appendSelectors(frame, input);
    appendGates(frame, input);
    appendPistons(frame, input);
    appendRotatorsAndLockPlates(frame, input);
    appendElevators(frame, input);
    appendMinecarts(frame, input);
    appendWaterAndLadders(frame, input);
    appendTreeRoots(frame, input);
}

// ------------------------------------------------------------ Hero auras

// The cells that a bard leads: a carpet of light with rounded corners, and a
// sheet of music along its border. The shader moves both.
void appendBardAura(RenderFrameData& frame, Vec3 bardPosition, float strength)
{
    const Vec4 color { 0.95f, 0.30f, 0.80f, strength };
    constexpr float half = config::songAreaSize * 0.5f;
    constexpr float straight = half - config::songCornerRadius;
    const Vec3 center = bardPosition + Vec3 { 0.5f, 0.5f, 0.025f };
    const auto append = [&](std::array<Vec3, 4> vertices, Vec3 normal, RenderSurfaceEffect effect, Vec2 path) {
        frame.isoFaces.push_back({
            .vertices = vertices,
            .normal = normal,
            .color = color,
            .effect = effect,
            .translucent = true,
            .castsShadows = false,
            .songPath = path,
        });
    };
    append({ center + Vec3 { -half, -half, 0.0f }, center + Vec3 { half, -half, 0.0f },
               center + Vec3 { half, half, 0.0f }, center + Vec3 { -half, half, 0.0f } },
        { 0.0f, 0.0f, 1.0f }, RenderSurfaceEffect::SongCarpet, {});

    const float yaw = degreesToRadians(frame.cameraYawDegrees.value_or(config::cameraYawDegrees));
    const Vec2 towardCamera { std::sin(yaw), std::cos(yaw) };
    struct BorderPoint {
        Vec3 ground {};
        // From the ground to the top of the sheet.
        Vec3 rise {};
    };
    const auto borderPoint = [&](Vec2 cornerCenter, Vec2 outward) {
        const float near = dot(outward, towardCamera);
        const float lean = config::songLeanSideways * (1.0f - near * near) +
            (near > 0.0f ? config::songLeanNear : config::songLeanAway) * near * near;
        const Vec2 at = cornerCenter + outward * config::songCornerRadius;
        return BorderPoint {
            .ground = center + Vec3 { at.x, at.y, 0.0f },
            .rise = Vec3 { outward.x * lean, outward.y * lean, 1.0f } * config::songSheetHeight,
        };
    };
    float path = 0.0f;
    const auto appendBorder = [&](const BorderPoint& from, const BorderPoint& to, float length) {
        constexpr Vec3 down { 0.0f, 0.0f, -config::songVeilDepth };
        const Vec3 along = to.ground - from.ground;
        const Vec3 normal = normalize(Vec3 { along.y, -along.x, 0.0f });
        const Vec2 piece { path, path + length };
        append({ from.ground, to.ground, to.ground + to.rise, from.ground + from.rise },
            normal, RenderSurfaceEffect::SongSheet, piece);
        append({ from.ground + down, to.ground + down, to.ground, from.ground },
            normal, RenderSurfaceEffect::SongVeil, piece);
        path = piece.y;
    };
    for (std::size_t side = 0; side < sideOffsets.size(); ++side) {
        // Out from the bard through this side, and along it to the next one.
        const Vec2 out = toVec2(sideOffsets[side]);
        const Vec2 along = toVec2(sideOffsets[(side + 1) % sideOffsets.size()]);
        const Vec2 corner = (out + along) * straight;
        const auto bend = [&](int step) {
            const float angle = std::numbers::pi_v<float> / 2.0f * static_cast<float>(step) /
                static_cast<float>(config::songCornerSegments);
            return borderPoint(corner, out * std::cos(angle) + along * std::sin(angle));
        };
        appendBorder(borderPoint((out - along) * straight, out), bend(0),
            config::songSideLength);
        for (int step = 0; step < config::songCornerSegments; ++step) {
            appendBorder(bend(step), bend(step + 1),
                config::songCornerLength / static_cast<float>(config::songCornerSegments));
        }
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
    const auto aroundCenter = [&](float angle, float radius, float height) {
        return Vec3 { center.x + std::cos(angle) * radius,
            center.y + std::sin(angle) * radius, center.z + height };
    };
    const float phase = time * 2.1f + static_cast<float>(playerIndex) * 1.7f;
    for (int i = 0; i < 80; ++i) {
        const float angle = static_cast<float>(i) * (2.0f * pi / 80.0f);
        frame.particles.push_back({
            .position = aroundCenter(angle, 0.43f + 0.018f * std::sin(phase + angle * 5.0f), 0.0f),
            .size = { 0.24f, 0.24f },
            .color = { 1.0f, 0.68f, 0.06f, 0.45f },
            .emissiveStrength = 2.4f,
            .texture = glow,
        });
    }
    for (int i = 0; i < 18; ++i) {
        const float seed = static_cast<float>(i);
        const float age = std::fmod(time * (0.72f + seed * 0.013f) + seed * 0.618034f, 1.0f);
        frame.particles.push_back({
            .position = aroundCenter(seed * 2.399963f + phase * 0.35f,
                0.30f + 0.16f * std::sin(seed * 1.73f), age * 0.65f),
            .size = { 0.055f, 0.12f },
            .billboardAlignment = { 0.0f, 0.0f, 1.0f },
            .color = { 1.0f, 0.88f, 0.22f, std::sin(age * pi) * 0.85f },
            .emissiveStrength = 3.0f,
            .texture = glow,
        });
    }
}

// A mark for every hero a Cleric keeps from being attacked right now. Empty
// when there is no Cleric.
FrameArray<char> clericProtection(const Input& input, FrameArena* arena)
{
    FrameArray<char> marks;
    const auto& heroes = input.state.players;
    if (std::ranges::any_of(heroes, [&](const GameState::Player& hero) {
            return !hero.dead &&
                hero.abilities(input.puzzle.character()).has(CharacterAbility::ProtectionAura);
        })) {
        const std::size_t count = heroes.size();
        marks = FrameArray<char>(arena, 2 * count);
        while (marks.size() < 2 * count && marks.push_back(0)) { }
        if (marks.size() == 2 * count) {
            const std::span buffer(marks.data(), marks.size());
            rules::clericGravityProtection(
                input.puzzle, input.state, buffer.first(count), buffer.last(count));
        }
    }
    return marks;
}

// ------------------------------------------------------------ Moving units

// Whether most of a unit is inside ground or a wall, as green light allows.
// The share of it that is follows it from cell to cell, so one that sinks into
// the floor counts from the moment it is all but gone.
bool insideTerrain(const Puzzle& puzzle, Vec3 position)
{
    constexpr float mostOfIt = 0.75f;
    const auto low = [](float value) { return static_cast<int>(std::floor(value)); };
    const GridPosition3 first { low(position.x), low(position.y), low(position.z) };
    float inside = 0.0f;
    for (int corner = 0; corner < 8; ++corner) {
        const GridPosition3 cell { first.x + (corner & 1), first.y + ((corner >> 1) & 1), first.z + (corner >> 2) };
        if (!puzzle.inBounds(cell)) continue;
        const TileType tile = puzzle.tileAt(cell);
        if (!tileTypeIsGround(tile) && !tileTypeIsWall(tile)) continue;
        const auto shared = [](float at, int side) {
            return std::max(0.0f, 1.0f - std::abs(at - static_cast<float>(side)));
        };
        inside += shared(position.x, cell.x) * shared(position.y, cell.y) * shared(position.z, cell.z);
    }
    return inside >= mostOfIt;
}

// Extracts the yaw from a rotation that is known to be about z only, which
// is what actor facing is. Not valid for a general orientation.
float yawRadians(Quat orientation)
{
    return 2.0f * std::atan2(orientation.z, orientation.w);
}

// A payload keeps its height relative to the same hero throughout a carry.
// Walk down through carried heroes to find the root that determines the turn.
std::optional<std::size_t> movingCarrier(const Input& input, GridPosition3 from, GridPosition3 to)
{
    const auto& heroes = input.state.players;
    const auto& projectedHeroes = input.projectedState.players;
    const auto before = rules::carryingPlayer(input.puzzle, input.state, from);
    auto after = rules::carryingPlayer(input.puzzle, input.projectedState, to);
    if (!before || !after ||
        rules::idAt(heroes, *before) != rules::idAt(projectedHeroes, *after) ||
        from.z - heroes[*before].cell.z != to.z - projectedHeroes[*after].cell.z) {
        return std::nullopt;
    }
    while (const auto lower = rules::carryingPlayer(
               input.puzzle, input.projectedState, projectedHeroes[*after].cell)) {
        after = lower;
    }
    return after;
}

// How far the hero under a carried unit is still turned from where it will
// face. No value for a unit that nobody carries.
template <typename Unit>
std::optional<float> carriedTurnOffset(const Input& input, GridPosition3 cell,
    const Unit* projected, float turnProgress)
{
    const auto carrier = projected ? movingCarrier(input, cell, projected->cell) : std::nullopt;
    if (!carrier) return std::nullopt;
    const auto& after = input.projectedState.players[*carrier];
    const EntityId id = rules::idAt(input.projectedState.players, *carrier);
    const auto& visuals = input.presentation.players();
    const auto visual = std::ranges::find_if(visuals, [&](const auto& candidate) {
        return candidate.motion.target.id == id;
    });
    if (visual == visuals.end()) return 0.0f;
    const auto* before = rules::findUnit(input.state.players, id, *carrier);
    const float turn = before
        ? static_cast<float>(quarterTurnDelta(before->quarterTurns, after.quarterTurns)) : 0.0f;
    const float visibleFacing = static_cast<float>(visual->facingQuarterTurns) - turn * (1.0f - turnProgress);
    const float settledFacing = static_cast<float>(rules::facingQuarterTurns(rules::playerFacing(after)));
    return std::remainder(visibleFacing - settledFacing, 4.0f) * quarterTurnRadians;
}

// ------------------------------------------------------- Moved by the song

// How much of its song a hero sings, from 0 to 1. Nothing if it is no bard, or
// if the player has another hero.
float songOf(const Input& input, std::size_t heroIndex, EntityId played)
{
    const GameState::Player& hero = input.state.players[heroIndex];
    return !hero.dead && hero.abilities(input.puzzle.character()).has(CharacterAbility::MovementAura)
        ? input.presentation.songStrength(rules::playerControllerId(input.state, heroIndex), played) : 0.0f;
}

// How much of a song is heard where a unit is drawn. Between the last cell of
// the area and the next one it dies away, so that nothing starts with a jerk.
float songAt(const Input& input, Vec3 at)
{
    constexpr float reach = (config::songAreaSize - 1.0f) * 0.5f;
    const auto& visuals = input.presentation.players();
    const EntityId played = rules::playerControllerId(input.state, primaryPlayerIndex(input));
    float heard = 0.0f;
    for (std::size_t index = 0; index < std::min(input.state.players.size(), visuals.size()); ++index) {
        const float song = songOf(input, index, played);
        if (song <= heard) continue;
        const Vec3 apart = at - visuals[index].motion.renderPosition;
        const float away = std::max({ std::abs(apart.x), std::abs(apart.y), std::abs(apart.z) });
        heard = std::max(heard, song * (1.0f - smoothstep(std::clamp((away - reach) * 2.0f, 0.0f, 1.0f))));
    }
    return heard;
}

// Who hears the song dances, all on the same beat. What a unit does besides
// walking and standing about, it still does.
void danceToSong(RenderTile& tile, const Input& input, const ActorVisual& visual)
{
    const AnimationUse use = visual.animationUse;
    const bool enemy = use == AnimationUse::EnemyIdle;
    if ((use != AnimationUse::PlayerIdle && use != AnimationUse::PlayerMove && !enemy) ||
        songAt(input, visual.motion.renderPosition) < 0.5f) {
        return;
    }
    // Enemies have no clip of their own for going somewhere.
    const Vec3 travel = visual.motion.animationEnd - visual.motion.animationStart;
    const bool carried = enemy && visual.motion.moving && xy(travel) != Vec2 {} && travel.z > -0.5f;
    const AnimationUse dance = use == AnimationUse::PlayerMove || carried
        ? AnimationUse::SongDanceMove : AnimationUse::SongDance;
    if (animationFor(input.animations, input.manifest, dance).isNone()) return;
    playAnimation(tile, input.animations, input.manifest, dance,
        static_cast<float>(input.presentation.worldAnimationTimeSeconds()));
}

struct SongBop {
    // How far the base of an object is lifted, in tiles.
    float rise = 0.0f;
    // How much taller it is, or shorter.
    float stretch = 0.0f;
};

struct BopBelow {
    float rise = 0.0f;
    // How much of the unit stands on objects.
    float covered = 0.0f;
};

SongBop bopOf(const Input& input, std::size_t movableIndex);

// What a unit drawn here is lifted by the objects under it. One that is halfway
// from one to the next has half of each.
BopBelow bopUnder(const Input& input, Vec3 at)
{
    BopBelow below;
    const auto& movables = input.state.movables;
    const auto& visuals = input.presentation.movables();
    const auto overlap = [](float apart) { return std::max(1.0f - std::abs(apart), 0.0f); };
    for (std::size_t index = 0; index < std::min(movables.size(), visuals.size()); ++index) {
        if (!rules::isLive(movables[index])) continue;
        // Units are on a leaf in its own cell, and on anything else in the one above.
        const bool leaf = rules::isThinFloor(movables[index]);
        const Vec3 apart = at - visuals[index].renderPosition;
        if (!leaf && apart.z <= 0.0f) continue;
        const float share = overlap(apart.x) * overlap(apart.y) * overlap(apart.z - (leaf ? 0.0f : 1.0f));
        if (share <= 0.0f) continue;
        const SongBop bop = bopOf(input, index);
        below.rise += share * (bop.rise + (leaf ? 0.0f : bop.stretch));
        below.covered += share;
    }
    return below;
}

// Objects that the song moves bob on its beat: squashed while they go down, and
// stretched while they come up. A stack goes up and down as one.
SongBop bopOf(const Input& input, std::size_t movableIndex)
{
    const GameState::Movable& movable = input.state.movables[movableIndex];
    const Vec3 at = input.presentation.movables()[movableIndex].renderPosition;
    const BopBelow below = rules::isThinFloor(movable) ? BopBelow {} : bopUnder(input, at);
    const float song = !rules::isLive(movable) || !tileTypeFollowsSong(movable.type) ? 0.0f : songAt(input, at);
    if (song <= 0.0f || rules::isUnitLocked(input.puzzle, input.state, movable.cell)) {
        return { .rise = below.rise };
    }
    const float turns = static_cast<float>(std::fmod(
        input.presentation.worldAnimationTimeSeconds() * config::songBeatsPerSecond, 1.0));
    const float phase = turns * 2.0f * std::numbers::pi_v<float>;
    const float lifted = 0.5f - 0.5f * std::cos(phase);
    return {
        .rise = below.rise +
            std::max(1.0f - below.covered, 0.0f) * song * config::songBopRise * lifted,
        .stretch = song * config::songBopStretch * std::sin(phase - std::numbers::pi_v<float> / 4.0f),
    };
}

// A hero or an enemy, with the clip it plays.
RenderTile actorTile(const Input& input, GridPosition3 cell, const ActorVisual& visual, RenderModel model)
{
    const EntityVisual& motion = visual.motion;
    const AnimationUse fallback = visual.animationFallbackUse.value_or(visual.animationUse);
    RenderTile tile {
        .cell = cell,
        .position = xy(motion.renderPosition),
        .color = white,
        .baseElevation = motion.renderPosition.z,
        .height = 1.0f,
        .showGrid = false,
        .affectsCameraFit = false,
        .interactionOutline = true,
        .insideTerrain = insideTerrain(input.puzzle, motion.renderPosition),
        .model = model,
        .animationFallback = visual.animationFallbackUse
            ? animationFor(input.animations, input.manifest, fallback) : noAnimation,
        .animationInstanceId = motion.target.id,
        .renderableId = motion.target.id,
        .animationLoops = visual.animationLoops,
        .animationCrossfades = visual.animationCrossfades,
        .animationFallbackTimeSeconds =
            animationTimeFor(input.animations, fallback, visual.clipTimeSeconds),
    };
    playAnimation(tile, input.animations, input.manifest, visual.animationUse, visual.clipTimeSeconds);
    danceToSong(tile, input, visual);
    return tile;
}

// The turn from standing upright, with this heading, to the image of that in the
// mirrors. An image has its left and right exchanged, which no turn does, so
// this has the heading and the head of the image and leaves its sides.
Quat overturnedBy(const rules::ReflectedAxes& axes, float yaw)
{
    const auto image = [&](Vec3 v) {
        return toVec3(axes[0]) * v.x + toVec3(axes[1]) * v.y + toVec3(axes[2]) * v.z;
    };
    const Vec3 heading { -std::sin(yaw), std::cos(yaw), 0.0f };
    const Vec3 ahead = image(heading);
    const Vec3 up = toVec3(axes[2]);
    return quatFromAxes(cross(ahead, up), ahead, up) *
        conjugate(quatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, yaw));
}

float drawnYaw(const RenderTile& tile)
{
    return static_cast<float>(tile.modelRotationQuarterTurns) * quarterTurnRadians +
        tile.modelRotationOffsetRadians;
}

// Turns a finished tile about the middle of its cell.
void turnTile(RenderTile& tile, Quat turn)
{
    const Vec3 middle { tile.position.x + tile.size.x * 0.5f, tile.position.y + tile.size.y * 0.5f,
        tile.baseElevation + 0.5f };
    const Vec3 base { middle.x, middle.y, tile.baseElevation };
    const Quat yaw = quatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, drawnYaw(tile));
    // A lamp that shines up has a transform of its own already.
    const Quat own = tile.modelTransform ? quatFromEulerXyz(tile.modelTransform->rotationRadians) : yaw;
    const Vec3 pivot = tile.modelTransform ? tile.modelTransform->pivot : Vec3 { 0.5f, 0.5f, 0.0f };
    const Vec3 at = tile.modelTransform ? tile.modelTransform->translation : base;
    tile.modelTransform = RenderFrameData::ModelTransform {
        .translation = middle + rotate(turn, at - middle),
        .rotationRadians = eulerXyzFromQuat(turn * own),
        .scale = { tile.size.x, tile.size.y, tile.height },
        .pivot = pivot,
    };
}

// Lays down what a mirror has put on its side, as far as it has not got up yet.
void layDown(RenderTile& tile, const EntityVisual& motion, bool turnsWithImage)
{
    if (!motion.overturned) return;
    const auto& axes = motion.overturned->axes;
    float yaw = drawnYaw(tile);
    if (turnsWithImage) {
        // A unit faces the way of its image, unless that is up or down. These
        // axes only swap and flip, so the way back is the transpose.
        const Vec3 now { -std::sin(yaw), std::cos(yaw), 0.0f };
        const Vec3 before { dot(toVec3(axes[0]), now), dot(toVec3(axes[1]), now), dot(toVec3(axes[2]), now) };
        if (std::abs(before.z) < 0.01f) yaw = std::atan2(-before.x, before.y);
    }
    const Quat lying = overturnedBy(axes, yaw) *
        quatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, yaw - drawnYaw(tile));
    turnTile(tile, slerp(lying, quatIdentity, motion.overturned->risen()));
}

// Scales a unit's tile and stands it on what carries it.
void placeUnit(RenderTile& tile, const Input& input, TileType type, const EntityVisual& motion)
{
    applyTileScale(tile, input.settings.tileScale(type));
    tile.baseElevation += riderElevationOffset(input, motion) + bopUnder(input, motion.renderPosition).rise;
}

// Whatever a swap is carrying off is drawn as light.
void setEther(RenderTile& tile, const EntityVisual& motion)
{
    if (motion.ether <= 0.0f || tile.effect != RenderSurfaceEffect::Standard) return;
    tile.ether = smoothstep(motion.ether);
    tile.overlayColor = config::witchSwapColor;
}

// A red ghost of the hero where orange light could not take it. It is drawn
// over what stands there, which would otherwise hide it from view.
void appendRefusedGhost(RenderFrameData& frame, const Input& input, const EntityVisual& motion,
    RenderTile ghost, const GameplayPresentation::StepRefusal& refusal)
{
    const Vec3 red = config::actionFeedbackTeleportBlockedColor;
    const Vec3 moved = toVec3(refusal.cell) - motion.renderPosition;
    ghost.position += xy(moved) - input.presentation.stepBumpOffset(motion.target.id);
    ghost.baseElevation += moved.z;
    ghost.color = { red.x, red.y, red.z, config::actionFeedbackRefusedGhostOpacity * refusal.flash() };
    ghost.effect = RenderSurfaceEffect::MirrorEnergy;
    ghost.seenThroughWalls = true;
    ghost.overlayTint = 0.0f;
    ghost.interactionOutline = false;
    ghost.insideTerrain = false;
    ghost.pickable = false;
    ghost.isPrimaryPlayer = false;
    ghost.animationInstanceId = (uint64_t { 1 } << 60) | motion.target.id;
    ghost.renderableId = ghost.animationInstanceId;
    frame.tiles.push_back(ghost);
}

void appendHeroes(RenderFrameData& frame, const Input& input, float turnProgress, FrameArena* arena)
{
    const auto& heroes = input.state.players;
    const auto& visuals = input.presentation.players();
    const float time = input.presentation.worldAnimationTimeSeconds();
    const std::size_t primaryIndex = primaryPlayerIndex(input);
    const EntityId activeController = rules::playerControllerId(input.state, primaryIndex);
    const FrameArray<char> clericProtected = clericProtection(input, arena);

    for (std::size_t index = 0; index < std::min(heroes.size(), visuals.size()); ++index) {
        const GameState::Player& hero = heroes[index];
        const GameplayPresentation::PlayerVisual& visual = visuals[index];
        const EntityVisual& motion = visual.motion;
        const bool fellOutOfTheWorld = hero.dead && !hero.drowned && !motion.moving &&
            motion.renderPosition.z < 0.0f;
        if (fellOutOfTheWorld || !cellVisible(input, hero.cell)) {
            continue;
        }
        if (!clericProtected.empty() && clericProtected[index]) {
            appendClericImmunity(frame, motion.renderPosition,
                input.manifest.findTextureIdByName("ParticleGlow"), time, index);
        }
        if (const float song = songOf(input, index, activeController); song > 0.0f) {
            appendBardAura(frame, motion.renderPosition, song);
        }

        RenderTile tile = actorTile(input, hero.cell, visual,
            input.manifest.characterModel(hero.character.value_or(input.puzzle.character())));
        if (rules::playerControllerId(input.state, index) != activeController) {
            tile.color = { 0.72f, 0.72f, 0.72f, 1.0f };
        }
        tile.isPrimaryPlayer = index == primaryIndex;
        tile.modelRotationQuarterTurns = visual.facingQuarterTurns;
        // The presentation already faces the hero where a rotator is turning
        // it; unwind that until the action has played out.
        const auto carried = carriedTurnOffset(
            input, hero.cell, entryAt(input.projectedState.players, index), turnProgress);
        const auto& cast = motion.activatedTurn;
        const float unfinishedTurn = cast.quarterTurns
            ? -static_cast<float>(cast.quarterTurns) * quarterTurnRadians * (1.0f - cast.progress)
            : carried ? *carried
            : -static_cast<float>(quarterTurnDeltaAt(heroes, input.projectedState.players, index)) *
                quarterTurnRadians * (1.0f - turnProgress);
        // A hero that walked into something leans toward it for a moment,
        // and stands turned to it until it next does something.
        tile.position += input.presentation.stepBumpOffset(motion.target.id);
        tile.modelRotationOffsetRadians =
            input.presentation.shoveFacingOffsetRadians(motion.target.id) + unfinishedTurn;
        placeUnit(tile, input, TileType::Player, motion);
        layDown(tile, motion, true);
        setEther(tile, motion);
        const auto* refusal = hero.dead ? nullptr : input.presentation.stepRefusal(motion.target.id);
        if (refusal && tile.ether <= 0.0f) {
            tile.overlayColor = config::actionFeedbackTeleportBlockedColor;
            tile.overlayTint = config::actionFeedbackRefusedTint * refusal->flash();
        }
        frame.tiles.push_back(tile);
        if (refusal) appendRefusedGhost(frame, input, motion, tile, *refusal);
    }
}

void appendEnemies(RenderFrameData& frame, const Input& input, float turnProgress)
{
    const auto& enemies = input.state.enemies;
    const auto& visuals = input.presentation.enemies();
    for (std::size_t index = 0; index < std::min(enemies.size(), visuals.size()); ++index) {
        const GameState::Enemy& enemy = enemies[index];
        const GameState::Enemy* const projected = entryAt(input.projectedState.enemies, index);
        const GameplayPresentation::EnemyVisual& visual = visuals[index];
        const bool returningFromVoid = enemy.dead && !enemy.fallen && enemy.cell.z == 0 &&
            input.moving && projected && !projected->dead &&
            !rules::minecartPlatformAt(input.puzzle, input.state, enemy.cell);
        if ((enemy.dead && !returningFromVoid) || (enemy.fallen && !visual.motion.moving) ||
            !cellVisible(input, enemy.cell)) {
            continue;
        }
        RenderTile tile = actorTile(input, enemy.cell, visual, input.manifest.enemyModel());
        const auto carried = carriedTurnOffset(input, enemy.cell, projected, turnProgress);
        tile.modelRotationOffsetRadians = carried
            ? static_cast<float>(projected->quarterTurns) * quarterTurnRadians + *carried
            : yawRadians(visual.orientation);
        placeUnit(tile, input, TileType::Enemy, visual.motion);
        layDown(tile, visual.motion, false);
        setEther(tile, visual.motion);
        frame.tiles.push_back(tile);
    }
}

void appendMovables(RenderFrameData& frame, const Input& input, float turnProgress)
{
    const auto& movables = input.state.movables;
    const auto& visuals = input.presentation.movables();
    for (std::size_t index = 0; index < std::min(movables.size(), visuals.size()); ++index) {
        const GameState::Movable& movable = movables[index];
        const GameState::Movable* const projected = entryAt(input.projectedState.movables, index);
        const EntityVisual& visual = visuals[index];
        const bool leavingWater = input.moving && projected && movable.fallen && !projected->fallen;
        const bool reviving = input.moving && projected && movable.dead && !projected->dead &&
            movable.type != TileType::Gem;
        if ((movable.dead && !reviving) || (movable.fallen && !visual.moving && !leavingWater) ||
            (!cellVisible(input, movable.cell) &&
                !(projected && cellVisible(input, projected->cell)))) {
            continue;
        }

        const bool robot = tileTypeIsRobot(movable.type);
        const bool turret = tileTypeIsTurret(movable.type);
        const bool emitter = tileTypeIsBeamEmitter(movable.type);
        const bool crystal = tileTypeIsCrystal(movable.type);
        const bool ice = movable.type == TileType::Ice;
        RenderTile tile {
            .cell = movable.cell,
            .position = xy(visual.renderPosition),
            .color = turret || robot || emitter || ice ? white : tileColor(movable.type),
            .baseElevation = visual.renderPosition.z,
            .height = 1.0f,
            .blurBehind = ice || (crystal && !emitter),
            .affectsCameraFit = false,
            .interactionOutline = tileTypeHasInteractionOutline(movable.type),
            .insideTerrain = insideTerrain(input.puzzle, visual.renderPosition),
            .facetedInteractionOutline = crystal,
            .model = emitter
                ? beamEmitterModel(input.manifest, movable.type,
                      rules::beamsPowered(input.puzzle, input.state))
                : input.manifest.modelForTile(movable.type),
            .renderableId = visual.target.id,
        };
        if (ice) {
            tile.color.w = config::iceTintAlpha;
        }
        if (turret) {
            tile.position += input.presentation.turretRecoilOffset(visual.target.id);
        }
        if (robot) {
            tile.animation = robotDriveAnimation(input.manifest);
            tile.animationInstanceId = visual.target.id;
            tile.animationCrossfades = false;
            tile.animationTimeSeconds = visual.robotDriveTimeSeconds;
        }

        // Only the Rotator powerup and rotator plates turn continuously.
        // Portal turns belong to the instant of crossing, not the whole slide.
        const auto carried = carriedTurnOffset(input, movable.cell, projected, turnProgress);
        const auto& cast = visual.activatedTurn;
        const bool onRotator = !carried && projected && tileTypeIsRotator(
            input.puzzle.plateAt(projected->cell).value_or(TileType::Air));
        const bool turning = cast.quarterTurns || onRotator;
        const int turns = cast.quarterTurns ? cast.quarterTurns
            : onRotator ? quarterTurnDeltaAt(movables, input.projectedState.movables, index) : 0;
        // Robots' leading lamps follow their current patrol direction.
        // Turrets likewise face their live firing direction.
        tile.modelRotationQuarterTurns = movableModelQuarterTurns(
            (robot || carried) && input.moving && !turning && projected ? *projected : movable);
        tile.modelRotationOffsetRadians =
            config::mirrorModelRotationOffset(movable.type) +
            (cast.quarterTurns ? 0.0f : carried.value_or(0.0f)) +
            static_cast<float>(turns) * quarterTurnRadians *
                (cast.quarterTurns ? cast.progress : turnProgress);

        applyTileScale(tile, input.settings.tileScale(movable.type));
        if (movable.type == TileType::LilyPad) {
            applyLilyPadVisual(tile, input.presentation.worldAnimationTimeSeconds(),
                lilyPadFloatingAmount(input, index));
        }
        aimEmitterVertically(tile, movable.type);
        if (movable.type != TileType::LilyPad) tile.baseElevation += riderElevationOffset(input, visual);
        const SongBop bop = bopOf(input, index);
        tile.baseElevation += bop.rise;
        stretchTile(tile, bop.stretch);
        layDown(tile, visual, true);
        setEther(tile, visual);
        if (const std::optional<Vec3> linkColor = input.puzzle.movableLinkColor(index)) {
            appendLinkedObjectAura(frame, tile, *linkColor);
        }
        frame.tiles.push_back(tile);
    }
}

void appendUnits(RenderFrameData& frame, const Input& input, FrameArena* arena)
{
    // Rotator turns interpolate between the committed and projected states.
    const float turnProgress = smoothstep(furthestMotionProgress(input.presentation));
    appendHeroes(frame, input, turnProgress, arena);
    appendEnemies(frame, input, turnProgress);
    appendMovables(frame, input, turnProgress);
}

// Goals authored on top of a movable ride on it.
void appendAttachedEnds(RenderFrameData& frame, const Input& input)
{
    for (const GridPosition3 authoredEnd : input.puzzle.ends()) {
        const auto support = rules::endSupportMovableIndex(input.puzzle, authoredEnd);
        if (!support || *support >= input.state.movables.size()) continue;
        auto cell = rules::endCell(input.puzzle, input.state, authoredEnd);
        if (!cell && input.moving) {
            // Undo can restore a destroyed support before it commits.
            cell = rules::endCell(input.puzzle, input.projectedState, authoredEnd);
        }
        if (!cell) continue;
        const EntityId id = rules::idAt(input.state.movables, *support);
        const auto carrier = std::ranges::find_if(frame.tiles, [&](const RenderTile& tile) {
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

// -------------------------------------------------------- The mirror preview
//
// Where the magic mirrors would take everything they reflect, as beams and
// ghosts. While an action runs, a reflection that survives it slides along
// with its unit, and one that does not fades away.

using MirrorEntity = rules::MirrorEntityPreview;

struct MirrorBeam {
    Vec3 from {};
    Vec3 to {};
    float opacity = 1.0f;
};

Vec3 toRenderPoint(GridPosition3 point, GridPosition edge)
{
    const Vec2 onEdge = toVec2(point) + toVec2(edge) * 0.5f;
    return { onEdge.x, onEdge.y, static_cast<float>(point.z) };
}

MirrorBeam toRenderBeam(const rules::MirrorBeamSegment& segment)
{
    return { toRenderPoint(segment.from, segment.fromEdge), toRenderPoint(segment.to, segment.toEdge) };
}

// The same stretch in either direction.
bool samePath(const MirrorBeam& left, const MirrorBeam& right)
{
    const auto samePoint = [](Vec3 a, Vec3 b) {
        return std::abs(a.x - b.x) < 0.0001f && std::abs(a.y - b.y) < 0.0001f &&
            std::abs(a.z - b.z) < 0.0001f;
    };
    return (samePoint(left.from, right.from) && samePoint(left.to, right.to)) ||
        (samePoint(left.from, right.to) && samePoint(left.to, right.from));
}

bool anyFollows(std::span<const rules::MirrorBeamSegment> segments, const MirrorBeam& beam)
{
    return std::ranges::any_of(segments, [&](const auto& segment) {
        return samePath(beam, toRenderBeam(segment));
    });
}

// Keeps each stretch once, at its strongest.
void addBeam(FrameArray<MirrorBeam>& beams, const MirrorBeam& beam)
{
    const auto known = std::ranges::find_if(
        beams, [&](const MirrorBeam& other) { return samePath(other, beam); });
    if (known == beams.end()) {
        beams.push_back(beam);
    } else {
        known->opacity = std::max(known->opacity, beam.opacity);
    }
}

void appendMirrorBeamRibbons(RenderFrameData& frame, const MirrorBeam& beam, float width, Vec4 color)
{
    const Vec2 center { 0.5f, 0.5f };
    const Vec2 from = xy(beam.from) + center;
    const Vec2 to = xy(beam.to) + center;
    const Vec2 delta = to - from;
    const float length = std::sqrt(delta.x * delta.x + delta.y * delta.y);
    const bool upright = length <= 0.0001f;
    if (upright && std::abs(beam.to.z - beam.from.z) <= 0.0001f) {
        return;
    }
    color.w *= beam.opacity;
    const Vec2 side = upright ? Vec2 { width * 0.5f, 0.0f }
        : Vec2 { -delta.y / length * width * 0.5f, delta.x / length * width * 0.5f };
    const float fromHeight = beam.from.z + config::mirrorBeamElevation;
    const float toHeight = beam.to.z + config::mirrorBeamElevation;
    const float halfHeight = width * 0.5f;
    const auto appendFace = [&](std::array<Vec3, 4> vertices) {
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
        Vec3 { from.x - side.x, from.y - side.y, fromHeight },
        Vec3 { to.x - side.x, to.y - side.y, toHeight },
        Vec3 { to.x + side.x, to.y + side.y, toHeight },
        Vec3 { from.x + side.x, from.y + side.y, fromHeight },
    });
    if (upright) {
        appendFace({
            Vec3 { from.x, from.y - halfHeight, fromHeight },
            Vec3 { to.x, to.y - halfHeight, toHeight },
            Vec3 { to.x, to.y + halfHeight, toHeight },
            Vec3 { from.x, from.y + halfHeight, fromHeight },
        });
        return;
    }
    appendFace({
        Vec3 { from.x, from.y, fromHeight - halfHeight },
        Vec3 { to.x, to.y, toHeight - halfHeight },
        Vec3 { to.x, to.y, toHeight + halfHeight },
        Vec3 { from.x, from.y, fromHeight + halfHeight },
    });
}

// What goes from mirror to mirror under water is drawn on its surface, as the water
// would hide it.
Vec3 onWater(const Puzzle& puzzle, Vec3 point)
{
    const auto near = [](float value) { return static_cast<int>(std::lround(value)); };
    const GridPosition3 cell { near(point.x), near(point.y), near(point.z) };
    if (!puzzle.inBounds(cell) || !tileTypeIsWater(puzzle.tileAt(cell))) return point;
    constexpr float overTheSurface = 0.05f;
    point.z = static_cast<float>(cell.z) + 1.0f - config::waterDepthBelowGround + overTheSurface -
        config::mirrorBeamElevation;
    return point;
}

void appendMirrorBeams(RenderFrameData& frame, const Puzzle& puzzle, const FrameArray<MirrorBeam>& beams,
    Vec4 halo, Vec4 core)
{
    for (MirrorBeam beam : beams) {
        beam.from = onWater(puzzle, beam.from);
        beam.to = onWater(puzzle, beam.to);
        appendMirrorBeamRibbons(frame, beam, config::mirrorBeamHaloWidth, halo);
        appendMirrorBeamRibbons(frame, beam, config::mirrorBeamCoreWidth, core);
    }
}

// The opacity of a reflection the action under way takes apart.
float fadingOpacity(float progress)
{
    return 1.0f - smoothstep(std::clamp(
        progress / std::max(config::mirrorPreviewExitFadeProgress, 0.0001f), 0.0f, 1.0f));
}

uint64_t mirrorGhostAnimationInstance(std::size_t ghost)
{
    return (uint64_t { 1 } << 62) | (static_cast<uint64_t>(ghost) + 1);
}

// One reflection with what is on screen of the unit it reflects.
struct MirrorPreview {
    const MirrorEntity& entity;
    // The same reflection once the action under way has finished.
    const MirrorEntity* after = nullptr;
    const GameplayPresentation::PlayerVisual* player = nullptr;
    const GameplayPresentation::EnemyVisual* enemy = nullptr;
    const EntityVisual* motion = nullptr;
    float progress = 0.0f;
    float opacity = 1.0f;
    // Slides from `entity` to `after`.
    bool follows = false;
};

MirrorPreview previewOf(const Input& input, const MirrorEntity& entity, std::span<const MirrorEntity> afterAction)
{
    MirrorPreview preview { .entity = entity };
    const auto after = std::ranges::find_if(afterAction, [&](const MirrorEntity& candidate) {
        return candidate.player == entity.player && candidate.enemy == entity.enemy &&
            candidate.reflectionIndex == entity.reflectionIndex &&
            (entity.player ? candidate.playerIndex == entity.playerIndex
                : entity.enemy ? candidate.enemyIndex == entity.enemyIndex
                               : candidate.movableIndex == entity.movableIndex);
    });
    if (after != afterAction.end()) preview.after = &*after;
    if (entity.player) {
        preview.player = entryAt(input.presentation.players(), entity.playerIndex);
        if (preview.player) preview.motion = &preview.player->motion;
    } else if (entity.enemy) {
        preview.enemy = entryAt(input.presentation.enemies(), entity.enemyIndex);
        if (preview.enemy) preview.motion = &preview.enemy->motion;
    } else {
        preview.motion = entryAt(input.presentation.movables(), entity.movableIndex);
    }
    return preview;
}

// The translucent ghost where a reflection comes out of the mirrors, before
// any fall from there. `result` is the board around the ghost, and
// `resultAfter` the one it slides to.
void appendMirrorGhost(RenderFrameData& frame, const Input& input, const MirrorPreview& preview,
    const GameState& result, const GameState* resultAfter, Vec4 color)
{
    const GameState& state = input.state;
    const MirrorEntity& entity = preview.entity;
    const TileType type = entity.player ? TileType::Player
        : entity.enemy ? TileType::Enemy : state.movables[entity.movableIndex].type;
    const auto positionOf = [](const MirrorEntity& ghost) {
        Vec3 position = toVec3(ghost.destination);
        if (ghost.fallen) {
            position.z -= ghost.player
                ? config::drownedPlayerDepthBelowGround : config::sunkenMovableDepthBelowGround;
        }
        return position;
    };
    const Vec3 position = preview.follows
        ? lerp(positionOf(entity), positionOf(*preview.after), preview.progress) : positionOf(entity);
    const MirrorEntity& nearest =
        preview.follows && preview.progress >= 0.5f ? *preview.after : entity;
    color.w *= preview.opacity;
    RenderTile ghost {
        .cell = nearest.destination,
        .position = xy(position),
        .color = color,
        .baseElevation = position.z,
        .height = 1.0f,
        .showGrid = false,
        .affectsCameraFit = false,
        .effect = RenderSurfaceEffect::MirrorEnergy,
    };
    if (entity.player) {
        ghost.model = input.manifest.characterModel(
            state.players[entity.playerIndex].character.value_or(input.puzzle.character()));
        ghost.animationInstanceId = mirrorGhostAnimationInstance(entity.resultIndex);
        ghost.modelRotationQuarterTurns = preview.player ? preview.player->facingQuarterTurns : 0U;
        playAnimation(ghost, input.animations, input.manifest,
            nearest.fallen ? AnimationUse::MirrorPreviewPlayerDeadIdle : AnimationUse::MirrorPreviewPlayerIdle,
            preview.player ? preview.player->clipTimeSeconds : 0.0f);
    } else if (entity.enemy) {
        ghost.model = input.manifest.enemyModel();
        ghost.animationInstanceId = mirrorGhostAnimationInstance(state.players.size() + entity.enemyIndex);
        ghost.modelRotationOffsetRadians = preview.enemy ? yawRadians(preview.enemy->orientation) : 0.0f;
        playAnimation(ghost, input.animations, input.manifest, AnimationUse::EnemyIdle,
            preview.enemy ? preview.enemy->clipTimeSeconds : 0.0f);
    } else {
        ghost.model = input.manifest.modelForTile(type);
        // It faces the way of its image. A refused one never got that far.
        const auto* image = &result != &state ? entryAt(result.movables, entity.resultIndex) : nullptr;
        ghost.modelRotationQuarterTurns = movableModelQuarterTurns(
            image && image->type == type ? *image : state.movables[entity.movableIndex]);
        ghost.modelRotationOffsetRadians = config::mirrorModelRotationOffset(type);
        if (tileTypeIsRobot(type)) {
            ghost.animation = robotDriveAnimation(input.manifest);
            ghost.animationInstanceId = mirrorGhostAnimationInstance(
                state.players.size() + state.enemies.size() + entity.movableIndex);
            ghost.animationCrossfades = false;
            ghost.animationTimeSeconds = preview.motion ? preview.motion->robotDriveTimeSeconds : 0.0f;
        }
    }
    applyTileScale(ghost, input.settings.tileScale(type));

    // A ghost over a lily pad floats with it.
    const auto liftedBy = [&](const GameState& board, GridPosition3 cell) {
        while (!rules::lilyPadAt(board, cell)) {
            if (--cell.z < 0 || !rules::liveUnitAt(board, cell)) return 0.0f;
        }
        return lilyPadRideOffset(toVec2(cell), 1.0f, input.presentation.worldAnimationTimeSeconds());
    };
    const float from = liftedBy(result, entity.destination);
    ghost.baseElevation += lerp(from, preview.follows && resultAfter
        ? liftedBy(*resultAfter, preview.after->destination) : from, preview.progress);
    if (nearest.overturned()) turnTile(ghost, overturnedBy(nearest.axes, drawnYaw(ghost)));
    frame.tiles.push_back(ghost);
}

// The mirrors an entity meets, which are where every other segment ends, stay
// the same through the action.
bool meetsSameMirrors(const MirrorPreview& preview)
{
    if (!preview.after) return false;
    const auto& from = preview.entity.beamSegments;
    const auto& to = preview.after->beamSegments;
    if (from.size() != to.size()) return false;
    for (std::size_t i = 0; i < from.size(); i += 2) {
        if (from[i].to != to[i].to) return false;
    }
    return true;
}

// Whether the unit still stands between where it set out and the first mirror
// it looks into.
bool onIncomingSightline(const MirrorPreview& preview)
{
    constexpr float tolerance = 0.0001f;
    if (!preview.motion || preview.entity.beamSegments.empty()) return false;
    const auto& sight = preview.entity.beamSegments.front();
    const Vec3 position = preview.motion->renderPosition;
    if (std::abs(position.z - static_cast<float>(sight.from.z)) > tolerance) return false;
    // Whatever moves over or under a mirror leaves its sight.
    if (sight.from.z != sight.to.z) return xy(position) == toVec2(sight.from);
    const Vec2 start = toVec2(sight.from);
    const Vec2 mirror = toVec2(sight.to);
    return sight.from.x == sight.to.x
        ? std::abs(position.x - start.x) < tolerance &&
            (start.y - mirror.y) * (position.y - mirror.y) >= 0.0f
        : std::abs(position.y - start.y) < tolerance &&
            (start.x - mirror.x) * (position.x - mirror.x) >= 0.0f;
}

// What Activate would do now.
void appendValidMirrorPreview(RenderFrameData& frame, const Input& input,
    const rules::MirrorActivationPreview& activation,
    const rules::MirrorActivationPreview* activationAfter, FrameArena* arena)
{
    std::size_t beamCount = 0;
    for (const MirrorEntity& entity : activation.entities) {
        beamCount += entity.beamSegments.size();
    }
    FrameArray<MirrorBeam> beams(arena, beamCount);
    for (const MirrorEntity& entity : activation.entities) {
        MirrorPreview preview = previewOf(input, entity,
            activationAfter ? std::span<const MirrorEntity>(activationAfter->entities)
                            : std::span<const MirrorEntity>());
        const EntityVisual* const motion = preview.motion;
        preview.progress = motion && motion->animationDuration > 0.0001f
            ? std::clamp(motion->animationElapsed / motion->animationDuration, 0.0f, 1.0f) : 0.0f;
        preview.follows = meetsSameMirrors(preview) && onIncomingSightline(preview);
        preview.opacity = input.moving && !preview.follows ? fadingOpacity(preview.progress) : 1.0f;
        if (preview.opacity <= 0.001f) {
            continue;
        }
        for (std::size_t index = 0; index < entity.beamSegments.size(); ++index) {
            MirrorBeam beam = toRenderBeam(entity.beamSegments[index]);
            beam.opacity = preview.opacity;
            if (preview.follows) {
                const MirrorBeam after = toRenderBeam(preview.after->beamSegments[index]);
                beam.from = index == 0 ? motion->renderPosition
                                       : lerp(beam.from, after.from, preview.progress);
                beam.to = lerp(beam.to, after.to, preview.progress);
            }
            addBeam(beams, beam);
        }
        // Several incoming beams may reunite at one surviving clone.
        // Draw its ghost once while retaining every reflection beam.
        const bool drawn = entity.player &&
            std::ranges::any_of(frame.tiles, [&](const RenderTile& tile) {
                return tile.effect == RenderSurfaceEffect::MirrorEnergy &&
                    tile.animationInstanceId == mirrorGhostAnimationInstance(entity.resultIndex);
            });
        if (!drawn) {
            appendMirrorGhost(frame, input, preview, activation.after,
                activationAfter ? &activationAfter->after : nullptr, config::mirrorGhostColor);
        }
    }
    appendMirrorBeams(frame, input.puzzle, beams, config::mirrorBeamHaloColor, config::mirrorBeamCoreColor);
}

// The route of a refused reflection only moves at its two ends.
bool keepsRoute(const MirrorPreview& preview)
{
    if (!preview.after) return false;
    const auto& from = preview.entity.beamSegments;
    const auto& to = preview.after->beamSegments;
    if (from.empty() || from.size() != to.size()) return false;
    for (std::size_t i = 0; i < from.size(); ++i) {
        if ((i > 0 && from[i].from != to[i].from) ||
            (i + 1 < from.size() && from[i].to != to[i].to) ||
            from[i].fromEdge != to[i].fromEdge || from[i].toEdge != to[i].toEdge) {
            return false;
        }
    }
    return true;
}

struct InvalidMirrors {
    std::span<const rules::MirrorBeamSegment> beams;
    std::span<const MirrorEntity> entities;
};

// The reflections a mirror refuses, in warning colours.
void appendInvalidMirrorPreview(RenderFrameData& frame, const Input& input,
    const InvalidMirrors& refused, const InvalidMirrors& refusedAfter,
    const rules::MirrorActivationPreview* activation, FrameArena* arena)
{
    if (refused.beams.empty() && refused.entities.empty()) {
        return;
    }
    const float progress = input.moving ? furthestMotionProgress(input.presentation) : 0.0f;
    const float exitOpacity = fadingOpacity(progress);
    FrameArray<MirrorBeam> beams(arena, refused.beams.size());
    for (const auto& segment : refused.beams) {
        MirrorBeam beam = toRenderBeam(segment);
        // A blocked alternative can share the beginning of an executable
        // chain. Preserve blue on that shared, valid portion of the path.
        if (activation && std::ranges::any_of(activation->entities, [&](const MirrorEntity& entity) {
                return anyFollows(entity.beamSegments, beam);
            })) {
            continue;
        }
        if (input.moving && !anyFollows(refusedAfter.beams, beam)) {
            beam.opacity = exitOpacity;
        }
        if (beam.opacity > 0.001f) {
            addBeam(beams, beam);
        }
    }
    appendMirrorBeams(frame, input.puzzle, beams, config::mirrorInvalidBeamHaloColor, config::mirrorInvalidBeamCoreColor);
    for (const MirrorEntity& entity : refused.entities) {
        MirrorPreview preview = previewOf(input, entity, refusedAfter.entities);
        preview.progress = preview.motion ? motionProgress(*preview.motion) : progress;
        preview.follows = keepsRoute(preview);
        preview.opacity = input.moving && !preview.follows ? exitOpacity : 1.0f;
        if (preview.opacity > 0.001f) {
            appendMirrorGhost(frame, input, preview, input.state, nullptr, config::mirrorInvalidGhostColor);
        }
    }
}

void appendMirrorPreview(RenderFrameData& frame, const Input& input, FrameArena* arena)
{
    if (rules::allPlayersDead(input.state)) {
        return;
    }
    const bool hasAfter = input.moving && !rules::allPlayersDead(input.projectedState);
    const auto append = [&](const rules::MirrorActivationPreview* activation,
                            const rules::MirrorActivationPreview* activationAfter,
                            const InvalidMirrors& refused, const InvalidMirrors& refusedAfter) {
        if (activation) {
            appendValidMirrorPreview(
                frame, input, *activation, hasAfter ? activationAfter : nullptr, arena);
        }
        appendInvalidMirrorPreview(frame, input, refused, refusedAfter, activation, arena);
    };
    if (input.cachedActivationPreviews) {
        append(input.activationPreview, input.projectedActivationPreview,
            { input.invalidMirrorBeams, input.invalidMirrorEntities },
            { input.projectedInvalidMirrorBeams, input.projectedInvalidMirrorEntities });
        return;
    }
    const auto activation = rules::previewActivation(input.puzzle, input.state);
    const auto refused = rules::previewInvalidMirrors(input.puzzle, input.state);
    std::optional<rules::MirrorActivationPreview> activationAfter;
    rules::InvalidMirrorPreview refusedAfter;
    if (hasAfter) {
        activationAfter = rules::previewActivation(input.puzzle, input.projectedState);
        refusedAfter = rules::previewInvalidMirrors(input.puzzle, input.projectedState);
    }
    append(activation ? &*activation : nullptr, activationAfter ? &*activationAfter : nullptr,
        { refused.beamSegments, refused.entities },
        { refusedAfter.beamSegments, refusedAfter.entities });
}

// ------------------------------------------------------- Finishing the frame

void paintGround(RenderFrameData& frame, const Input& input)
{
    GroundPainter painter(frame, input.manifest);
    for (RenderTile& tile : frame.tiles) {
        if (tile.effect != RenderSurfaceEffect::GroundSplat) continue;
        const auto region = std::ranges::find_if(input.groundSplatRegions,
            [&](const auto& candidate) { return candidate.contains(tile.cell); });
        if (region == input.groundSplatRegions.end()) {
            painter.paint(tile, { input.puzzle.groundSplats(), input.puzzle.groundPaint() });
        } else if (region->definition) {
            painter.paint(tile,
                { region->definition->groundSplats, region->definition->groundPaint, region->origin });
        }
    }
}

// Whether a unit, a cart or a gate was authored in `cell`, wherever it is now.
bool authoredOnTop(const Puzzle& puzzle, GridPosition3 cell)
{
    const TileType authored = puzzle.authoredTileAt(cell);
    // The static grid retains a covered plate where a unit was authored.
    return tileTypeIsPlate(authored)
        ? contains(puzzle.movableTiles(), cell, &Puzzle::MovableTile::position) ||
            contains(puzzle.playerStarts(), cell, &Puzzle::PlayerStart::position) ||
            contains(puzzle.enemyStarts(), cell) ||
            contains(puzzle.minecarts(), cell, &Puzzle::Minecart::cell)
        : tileTypeIsMovableObject(authored) || tileTypeIsPlayerStart(authored) ||
            authored == TileType::Enemy || tileTypeIsMinecart(authored) ||
            authored == TileType::MinecartGate;
}

void applyAuthoredRotations(RenderFrameData& frame, const Puzzle& puzzle)
{
    for (RenderTile& tile : frame.tiles) {
        // Actors carry their authored orientation in GameState, so it follows
        // them when they move. Decorations have their own complete transform.
        if (tile.renderableId != 0 || tile.modelTransform || !puzzle.inBounds(tile.cell)) continue;
        const uint32_t turns = puzzle.tileRotationQuarterTurns(tile.cell);
        // A rotation belongs to what was authored on top, even after it moves.
        if (turns != 0 && !authoredOnTop(puzzle, tile.cell)) {
            applyAuthoredTileRotation(tile, turns);
        }
    }
}

RenderFrameData initializeFrame(const Input& input, FrameArena* arena)
{
    const Puzzle& puzzle = input.puzzle;
    const float time = input.presentation.worldAnimationTimeSeconds();
    RenderFrameData frame = arena ? RenderFrameData(*arena) : RenderFrameData {};
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.occludedPieces = RenderFrameData::OccludedPieces::Outlined;
    const CameraAngles angles = puzzle.cameraAngles().value_or(CameraAngles {});
    frame.cameraPitchDegrees = input.cameraPitchDegrees.value_or(angles.pitchDegrees);
    frame.cameraYawDegrees = input.cameraYawDegrees.value_or(angles.yawDegrees);
    frame.lighting = input.settings.renderLighting(
        input.overworldLighting ? input.overworldLighting : puzzle.lighting(), input.moodLibrary);
    // The composed world has no weather of its own, and its screens may not.
    frame.lighting.weather = input.worldGridBackgroundIslands
        ? input.settings.renderWeather(input.overworldWeather)
        : input.settings.renderWeather(puzzle.weather());
    if (input.worldGridBackgroundIslands) {
        frame.lighting.weather.strength = input.overworldWeatherStrength;
        frame.lighting.weather.roaming = true;
    }
    applyLevelBackground(frame,
        input.overworldLevelType.value_or(puzzle.levelType()),
        input.overworldIslandBiome.value_or(puzzle.islandBiome()),
        input.worldGridBackgroundIslands
            ? std::nullopt
            : std::optional<std::span<const BackgroundIsland>> { puzzle.backgroundIslands() },
        input.manifest);
    frame.gridOverlay = input.settings.renderGridOverlay();
    frame.outputTransform = input.settings.renderOutputTransform();
    frame.waterRendering = input.settings.renderWater(
        input.overworldWaterLook ? input.overworldWaterLook : puzzle.waterLook());
    frame.boardWidth = puzzle.width();
    frame.boardHeight = puzzle.height();
    frame.boardDepth = puzzle.depth();

    const auto extent = RenderFrameBuilder::cameraExtent(puzzle.framedBox());
    frame.waterGridBounds = waterGridBoundsFor(extent);
    frame.cameraExtent = input.cameraExtent.value_or(extent);
    frame.cameraExtentTransitionTarget = input.cameraExtentTransitionTarget;
    frame.cameraExtentTransitionProgress = input.cameraExtentTransitionProgress;
    frame.cameraOffset = input.cameraOffset;

    frame.groundSplat = groundSplatTextures(input.manifest,
        input.useNumberedGroundMaps ? input.puzzleId : std::nullopt);
    frame.groundRockSideTexture = input.manifest.findTextureIdByName(groundRockSideTextureName);
    for (const auto& region : input.groundSplatRegions.first(std::min<std::size_t>(
             input.groundSplatRegions.size(), RenderFrameData::groundSplatRegionCapacity))) {
        frame.groundSplatRegions[frame.groundSplatRegionCount++] = {
            .origin = region.origin,
            .width = region.width,
            .height = region.height,
            .textures = overworldGroundSplatTextures(
                input.manifest, region.screenId, input.useNumberedGroundMaps),
        };
    }

    frame.waterAnimationTimeSeconds = time;
    frame.effectAnimationTimeSeconds = time;
    frame.animationTransitionTimeSeconds = input.presentation.animationTransitionTimeSeconds();
    frame.playerPosition =
        xy(input.presentation.players().at(primaryPlayerIndex(input)).motion.renderPosition);
    return frame;
}

RenderFrameData buildGameplayFrame(const Input& input, FrameArena* arena)
{
    const Puzzle& puzzle = input.puzzle;
    RenderFrameData frame = initializeFrame(input, arena);
    appendWorld(frame, input);
    applyAuthoredRotations(frame, puzzle);
    // An edge has its own direction, independent of a rotated tile in the cell.
    for (const auto& fence : puzzle.fences()) {
        if (cellVisible(input, fence.cell)) {
            frame.tiles.push_back(tileVisual(fence.tile, fence.cell, input.manifest, input.settings));
        }
    }
    appendUnits(frame, input, arena);
    appendAttachedEnds(frame, input);
    input.presentation.appendWaterRippleRenderData(frame);
    input.presentation.appendRockScratchRenderData(frame);
    appendMirrorPreview(frame, input, arena);
    appendControlComponents(frame, input);
    markSupportedGround(frame, lowestTerrainLayer(puzzle), [&](GridPosition3 cell) {
        if (!puzzle.inBounds(cell)) return false;
        // Thin surfaces and water leave the lower cell free. Ice belongs to
        // live movable state, never its authored cell.
        const TileType support = puzzle.tileAt(cell);
        const auto* movable = rules::movableAt(input.state, cell);
        return (support != TileType::Ice && groundTileBottomSupport(support)) ||
            (movable && movable->type == TileType::Ice);
    });
    paintGround(frame, input);
    scrollBelts(frame, input.manifest, input.conveyorBeltScrollOffset);
    if (input.ambientLife) {
        appendAmbientLife(frame, input.manifest, input.settings);
    }
    processFrameGround(frame, input.manifest, input.settings, arena, input.groundGeometryCache);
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
