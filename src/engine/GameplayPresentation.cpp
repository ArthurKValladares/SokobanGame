#include "engine/GameplayPresentation.hpp"

#include "engine/ActionFeedbackConfig.hpp"
#include "engine/BeamConfig.hpp"
#include "engine/CombatAudio.hpp"
#include "engine/HeroAudio.hpp"
#include "engine/MechanismAudio.hpp"
#include "engine/ElevatorVisuals.hpp"
#include "engine/PresentationTransactionBuilder.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/PhysicalAudio.hpp"
#include "engine/RockScratchConfig.hpp"
#include "engine/RobotVisuals.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/AnimationConfig.hpp"
#include "engine/render/CameraConfig.hpp"
#include "engine/render/WaterGeometry.hpp"
#include "engine/render/WaterConfig.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <ranges>
#include <utility>

namespace sokoban {
namespace {

constexpr float pistonTravelSeconds = 0.12f;

template <EntityKind kind, typename Entity>
std::optional<std::size_t> matchingIndex(
    const std::vector<Entity>& before, std::size_t index,
    const std::vector<Entity>& after)
{
    const EntityId id = resolvedEntityId(kind, before[index].id, index);
    if (index < after.size() && resolvedEntityId(kind, after[index].id, index) == id) {
        return index;
    }
    for (std::size_t i = 0; i < after.size(); ++i) {
        if (resolvedEntityId(kind, after[i].id, i) == id) return i;
    }
    return std::nullopt;
}

// Only the group that took input pushes. A hero that another control group's
// hero stepped in behind, taking the cell it left, was shoved along: it moves,
// but the push is not its own.
bool shovedByAnotherHero(
    const GameState& before, const GameState& after,
    std::size_t index, std::size_t afterIndex, const Puzzle* puzzle)
{
    const GridPosition3 from = before.players[index].cell;
    const GridPosition3 to = after.players[afterIndex].cell;
    const int stepX = to.x - from.x;
    const int stepY = to.y - from.y;
    if (std::abs(stepX) + std::abs(stepY) != 1) {
        return false;
    }
    const MoveDirection direction = stepX < 0 ? MoveDirection::Left
        : stepX > 0 ? MoveDirection::Right
        : stepY < 0 ? MoveDirection::Up : MoveDirection::Down;
    for (std::size_t other = 0; other < before.players.size(); ++other) {
        const GameState::Player& pusher = before.players[other];
        const GridPosition3 pushTarget = puzzle
            ? rules::heroMovementTarget(*puzzle, before, other, direction).cell
            : rules::movementTarget(pusher.cell, direction);
        if (pusher.dead || pushTarget != from ||
            rules::playerControllerId(before, other) ==
                rules::playerControllerId(before, index)) {
            continue;
        }
        const auto pusherAfter = matchingIndex<EntityKind::Player>(
            before.players, other, after.players);
        return pusherAfter && after.players[*pusherAfter].cell.x == from.x &&
            after.players[*pusherAfter].cell.y == from.y;
    }
    return false;
}

Vec3 toVec3(GridPosition3 position)
{
    return {
        static_cast<float>(position.x),
        static_cast<float>(position.y),
        static_cast<float>(position.z),
    };
}

constexpr float voidFallDepthBelowBoard = 1.0f;

bool diedInVoid(const GameState& state, GridPosition3 cell, bool dead)
{
    // An unsupported death keeps its lowest in-bounds cell for replay and
    // undo. A minecart can still hold a dead actor at that layer.
    return dead && cell.z == 0 &&
        std::ranges::find(state.minecarts, cell, &GameState::Minecart::cell) ==
            state.minecarts.end();
}

Vec3 movableRenderTarget(GridPosition3 position, bool fallen, bool voidDeath)
{
    Vec3 target = toVec3(position);
    if (fallen) {
        target.z -= config::sunkenMovableDepthBelowGround;
    } else if (voidDeath) {
        target.z -= voidFallDepthBelowBoard;
    }
    return target;
}

Vec3 playerRenderTarget(GridPosition3 position, bool drowned, bool voidDeath)
{
    Vec3 target = toVec3(position);
    if (drowned) {
        target.z -= config::drownedPlayerDepthBelowGround;
    } else if (voidDeath) {
        target.z -= voidFallDepthBelowBoard;
    }
    return target;
}

EntityTarget playerTarget(const GameState::Player& player, std::size_t index)
{
    return {
        EntityKind::Player,
        resolvedEntityId(EntityKind::Player, player.id, index),
    };
}

EntityTarget movableTarget(const GameState::Movable& movable, std::size_t index)
{
    return {
        EntityKind::Movable,
        resolvedEntityId(EntityKind::Movable, movable.id, index),
    };
}

EntityTarget enemyTarget(const GameState::Enemy& enemy, std::size_t index)
{
    return {
        EntityKind::Enemy,
        resolvedEntityId(EntityKind::Enemy, enemy.id, index),
    };
}

EntityTarget elevatorTarget(std::size_t index)
{
    return {
        EntityKind::Elevator,
        resolvedEntityId(EntityKind::Elevator, invalidEntityId, index),
    };
}

EntityTarget minecartTarget(std::size_t index)
{
    return {
        EntityKind::Minecart,
        resolvedEntityId(EntityKind::Minecart, invalidEntityId, index),
    };
}

// A moving platform that changed stops during one action leg.
struct ElevatorMove {
    EntityKind kind = EntityKind::Elevator;
    std::size_t index = 0;
    GridPosition3 from {};
    GridPosition3 to {};
    // When it sets off, and how long it travels, within the leg.
    float startSeconds = 0.0f;
    float durationSeconds = 0.0f;
    // Minecarts follow every rail cell between stops. Elevators leave this
    // empty and use their ordinary straight vertical interpolation.
    std::vector<GridPosition3> path;
};

std::vector<GridPosition3> minecartPath(
    const Puzzle& puzzle,
    std::size_t index,
    const GameState::Minecart& before,
    const GameState::Minecart& after)
{
    if (index >= puzzle.minecartRoutes().size()) {
        return { before.cell, after.cell };
    }
    const Puzzle::MinecartRoute& route = puzzle.minecartRoutes()[index];
    const std::size_t fromStop = rules::minecartStopIndex(route, before.phase);
    const std::size_t toStop = rules::minecartStopIndex(route, after.phase);
    if (fromStop >= route.stopCellIndices.size() ||
        toStop >= route.stopCellIndices.size() || route.cells.empty() ||
        route.stops[fromStop] != before.cell ||
        route.stops[toStop] != after.cell) {
        return { before.cell, after.cell };
    }

    std::vector<GridPosition3> path { before.cell };
    const std::size_t from = route.stopCellIndices[fromStop];
    const std::size_t to = route.stopCellIndices[toStop];
    if (to > from) {
        path.insert(
            path.end(),
            route.cells.begin() + static_cast<std::ptrdiff_t>(from + 1),
            route.cells.begin() + static_cast<std::ptrdiff_t>(to + 1));
    } else if (route.loop && fromStop + 1 == route.stops.size() &&
               toStop == 0) {
        path.insert(
            path.end(),
            route.cells.begin() + static_cast<std::ptrdiff_t>(from + 1),
            route.cells.end());
        path.push_back(route.cells.front());
    } else {
        for (std::size_t cell = from; cell > to; --cell) {
            path.push_back(route.cells[cell - 1]);
        }
    }
    return path.back() == after.cell
        ? path
        : std::vector<GridPosition3> { before.cell, after.cell };
}

// Platforms move once the leg's own movement has settled (the rules decide
// activation from where units end up), so their travel follows the leg's
// walking time, `stepSeconds`, instead of being squeezed into it.
std::vector<ElevatorMove> platformMoves(
    const GameState& before,
    const GameState& after,
    float stepSeconds,
    const Puzzle* puzzle,
    float activationStepSeconds = config::stepDurationSeconds)
{
    // Activate has no walking phase, but its platforms still travel at the
    // configured world-step speed. Keep that scale separate from departure.
    const float travelStepSeconds = stepSeconds > 0.0f
        ? stepSeconds : std::max(activationStepSeconds, 0.0f);
    std::vector<ElevatorMove> moves;
    const std::size_t count =
        std::min(before.elevators.size(), after.elevators.size());
    for (std::size_t index = 0; index < count; ++index) {
        const GridPosition3 from = before.elevators[index].cell;
        const GridPosition3 to = after.elevators[index].cell;
        if (from == to) {
            continue;
        }
        moves.push_back({
            .kind = EntityKind::Elevator,
            .index = index,
            .from = from,
            .to = to,
            .startSeconds = stepSeconds,
            .durationSeconds = travelStepSeconds *
                config::elevatorSecondsPerLayerPerStep *
                static_cast<float>(std::abs(to.z - from.z)),
        });
    }
    const std::size_t minecartCount =
        std::min(before.minecarts.size(), after.minecarts.size());
    for (std::size_t index = 0; index < minecartCount; ++index) {
        const GridPosition3 from = before.minecarts[index].cell;
        const GridPosition3 to = after.minecarts[index].cell;
        if (from == to) {
            continue;
        }
        std::vector<GridPosition3> path = puzzle != nullptr
            ? minecartPath(
                  *puzzle, index, before.minecarts[index], after.minecarts[index])
            : std::vector<GridPosition3> { from, to };
        std::size_t distance = 0;
        for (std::size_t cell = 1; cell < path.size(); ++cell) {
            distance += static_cast<std::size_t>(
                std::abs(path[cell].x - path[cell - 1].x) +
                std::abs(path[cell].y - path[cell - 1].y) +
                std::abs(path[cell].z - path[cell - 1].z));
        }
        moves.push_back({
            .kind = EntityKind::Minecart,
            .index = index,
            .from = from,
            .to = to,
            .startSeconds = stepSeconds,
            .durationSeconds = travelStepSeconds *
                config::elevatorSecondsPerLayerPerStep *
                static_cast<float>(distance),
            .path = std::move(path),
        });
    }
    return moves;
}

void addPlatformPathMotion(
    PresentationTransactionBuilder& builder,
    EntityTarget target,
    const ElevatorMove& move,
    Vec3 from,
    Vec3 to)
{
    if (move.path.size() < 2) {
        builder.addMotion({
            .target = target,
            .from = from,
            .to = to,
            .startSeconds = move.startSeconds,
            .durationSeconds = move.durationSeconds,
        });
        return;
    }

    const Vec3 offset {
        from.x - static_cast<float>(move.from.x),
        from.y - static_cast<float>(move.from.y),
        from.z - static_cast<float>(move.from.z),
    };
    const float segmentSeconds = move.durationSeconds /
        static_cast<float>(move.path.size() - 1);
    for (std::size_t segment = 1; segment < move.path.size(); ++segment) {
        Vec3 segmentFrom = toVec3(move.path[segment - 1]);
        Vec3 segmentTo = toVec3(move.path[segment]);
        segmentFrom = segmentFrom + offset;
        segmentTo = segmentTo + offset;
        if (segment + 1 == move.path.size()) {
            segmentTo = to;
        }
        builder.addMotion({
            .target = target,
            .from = segmentFrom,
            .to = segmentTo,
            .startSeconds = move.startSeconds +
                segmentSeconds * static_cast<float>(segment - 1),
            .durationSeconds = segmentSeconds,
        });
    }
}

// How much longer than its walking time a leg runs while platforms travel.
float platformExtraSeconds(const std::vector<ElevatorMove>& moves)
{
    float extra = 0.0f;
    for (const ElevatorMove& move : moves) {
        extra = std::max(extra, move.durationSeconds);
    }
    return extra;
}

// The platform that carried a unit ending the leg in `after`, if one did: the
// unit is in the platform's column, either on a minecart in the same cell or
// in the stack above where it arrived, and its cell changed. Riders always
// move with their platform.
const ElevatorMove* rideOf(
    const std::vector<ElevatorMove>& moves,
    GridPosition3 before,
    GridPosition3 after)
{
    if (before == after) {
        return nullptr;
    }
    for (const ElevatorMove& move : moves) {
        const GridPosition3 delta {
            move.to.x - move.from.x,
            move.to.y - move.from.y,
            move.to.z - move.from.z,
        };
        const GridPosition3 boarded {
            after.x - delta.x,
            after.y - delta.y,
            after.z - delta.z,
        };
        if (boarded.x == move.from.x && boarded.y == move.from.y &&
            boarded.z >= move.from.z) {
            return &move;
        }
    }
    return nullptr;
}

// Where a rider boarded: its final cell, before the platform carried it.
GridPosition3 boardingCell(const ElevatorMove& move, GridPosition3 after)
{
    return {
        after.x - (move.to.x - move.from.x),
        after.y - (move.to.y - move.from.y),
        after.z - (move.to.z - move.from.z),
    };
}

// Recover the pose between walking onto a platform and riding it. Both control
// motion and sound edges need this intermediate occupancy, which endpoints
// alone lose when a rider presses and leaves a plate within one leg.
GameState boardingState(
    const GameState& before,
    const GameState& after,
    const std::vector<ElevatorMove>& moves)
{
    GameState settled = after;
    const auto boardingPositions = [&](auto& entities, const auto& starts) {
        for (std::size_t index = 0; index < std::min(entities.size(), starts.size()); ++index) {
            if (const auto* ride = rideOf(moves, starts[index].cell, entities[index].cell)) {
                entities[index].cell = boardingCell(*ride, entities[index].cell);
            }
        }
    };
    boardingPositions(settled.players, before.players);
    boardingPositions(settled.movables, before.movables);
    boardingPositions(settled.enemies, before.enemies);
    return settled;
}

void appendControlTracks(
    ActionPresentationTimeline& timeline,
    const GameplaySession::Action& action,
    const Puzzle& puzzle,
    const std::vector<ElevatorMove>& moves,
    bool buttonPulse,
    std::span<const rules::PistonChange> pistonChanges,
    std::span<const GridPosition3> pulsedButtons)
{
    constexpr float pressureTravelSeconds = 0.12f;
    constexpr float leverTravelSeconds = 0.22f;
    constexpr float buttonPressSeconds = 0.07f;
    constexpr float buttonReleaseStartSeconds = 0.10f;
    constexpr float buttonReleaseSeconds = 0.12f;
    const float motionSeconds = std::max(action.durationSeconds, 0.0f);
    const float platformSeconds = platformExtraSeconds(moves);
    const GameState settled = boardingState(action.before, action.after, moves);
    const auto add = [&](GridPosition3 cell, float from, float to, float start, float duration) {
        timeline.controls.push_back({ cell, from, to, start, duration });
        timeline.durationSeconds = std::max(timeline.durationSeconds, start + duration);
    };
    const auto pressureEdge = [&](GridPosition3 cell, bool wasActive, bool active,
                                  float start, float duration, bool inverted = false) {
        if (wasActive == active) return;
        const float travel = duration > 0.0f
            ? std::min(pressureTravelSeconds, duration)
            : pressureTravelSeconds;
        // A departing foot releases early; an arriving foot presses near the
        // end of its movement. An inverted gate closes on the same press.
        const bool pressed = active != inverted;
        float edgeStart = start + (pressed ? std::max(duration - travel, 0.0f) : 0.0f);
        // Reflection has no mechanical travel time. Give its pressure edges
        // visible travel too, and keep an instantaneous boarding press/release
        // in order instead of putting both at time zero.
        for (const ActionControlTrack& previous : timeline.controls) {
            if (previous.cell == cell) {
                edgeStart = std::max(edgeStart, previous.startSeconds + previous.durationSeconds);
            }
        }
        add(cell, wasActive ? 1.0f : 0.0f, active ? 1.0f : 0.0f,
            edgeStart, travel);
    };
    auto pressureCells = puzzle.pressurePlates();
    pressureCells.insert(pressureCells.end(), puzzle.gemReceivers().begin(),
        puzzle.gemReceivers().end());
    for (const GridPosition3 cell : pressureCells) {
        const TileType tile = puzzle.plateAt(cell).value_or(TileType::Air);
        if (tileTypeIsButton(tile)) {
            // Each Activate is a fresh physical cycle, including consecutive
            // pulses whose logical before/after states are identical.
            if (buttonPulse && std::ranges::find(pulsedButtons, cell) != pulsedButtons.end()) {
                add(cell, 0.0f, 1.0f, 0.0f, buttonPressSeconds);
                add(cell, 1.0f, 0.0f, buttonReleaseStartSeconds, buttonReleaseSeconds);
            }
        } else if (tileTypeIsLever(tile)) {
            const bool wasOn = rules::isPressurePlateActive(puzzle, action.before, cell);
            const bool on = rules::isPressurePlateActive(puzzle, action.after, cell);
            if (wasOn != on) {
                add(cell, wasOn ? 1.0f : 0.0f, on ? 1.0f : 0.0f,
                    0.0f, leverTravelSeconds);
            }
        } else {
            const bool pressedAtBoarding = rules::isPressurePlateActive(puzzle, settled, cell);
            pressureEdge(cell, rules::isPressurePlateActive(puzzle, action.before, cell),
                pressedAtBoarding, 0.0f, motionSeconds);
            pressureEdge(cell, pressedAtBoarding,
                rules::isPressurePlateActive(puzzle, action.after, cell), motionSeconds, platformSeconds);
        }
    }
    // Record effective openness on the leg that changes it. A slide can
    // cross a plate and leave it again before the action commits.
    for (const auto& gate : puzzle.gates()) {
        const auto gateEdge = [&](const GameState& from, const GameState& to,
                                  float start, float duration) {
            const bool wasOpen = rules::isGateOpen(puzzle, from, gate);
            const bool open = rules::isGateOpen(puzzle, to, gate);
            if (wasOpen == open) return;
            const bool pressureChanged = std::ranges::any_of(gate.pressurePlates,
                [&](GridPosition3 cell) {
                    return puzzle.plateAt(cell) == TileType::PressurePlate &&
                        rules::isPressurePlateActive(puzzle, from, cell) !=
                        rules::isPressurePlateActive(puzzle, to, cell);
                });
            if (pressureChanged) {
                pressureEdge(gate.cell, wasOpen, open, start, duration, gate.startOpen);
            } else {
                // Other transitions, including stationary red unlocks, use the whole step.
                add(gate.cell, wasOpen ? 1.0f : 0.0f, open ? 1.0f : 0.0f, start, duration);
            }
        };
        if (buttonPulse && !pulsedButtons.empty()) {
            GameState powered = settled;
            powered.activeButtons.assign(pulsedButtons.begin(), pulsedButtons.end());
            gateEdge(action.before, powered, 0.0f, buttonPressSeconds);
            gateEdge(powered, action.after,
                std::max(motionSeconds + platformSeconds, buttonReleaseStartSeconds), buttonReleaseSeconds);
        } else {
            gateEdge(action.before, settled, 0.0f, motionSeconds);
            if (!moves.empty()) {
                gateEdge(settled, action.after, motionSeconds, platformSeconds);
            }
        }
    }
    // Recorded physical transitions include a successful shove that releases
    // its own source and retracts before the rule step ends. Endpoint states
    // alone cannot show that stroke. A jammed head has no transition to draw.
    // Keep the endpoint path for older recordings and callers without cues.
    const auto pistonCount = std::min({ puzzle.pistons().size(),
        action.before.pistons.size(), action.after.pistons.size() });
    for (std::size_t index = 0; index < pistonCount; ++index) {
        const bool wasExtended = action.before.pistons[index].extended;
        const bool extended = action.after.pistons[index].extended;
        const GridPosition3 cell = puzzle.pistons()[index].cell;
        bool pose = wasExtended;
        bool recorded = false;
        float start = 0.0f;
        for (const auto& change : pistonChanges) {
            if (change.cell != cell) continue;
            recorded = true;
            if (change.extended == pose) continue;
            // The working stroke overlaps the unit's mechanical travel;
            // another transition of this head follows with visible travel.
            const float travel = start == 0.0f
                ? std::max(motionSeconds, pistonTravelSeconds)
                : pistonTravelSeconds;
            add(cell, pose ? 1.0f : 0.0f, change.extended ? 1.0f : 0.0f,
                start, travel);
            start += travel;
            pose = change.extended;
        }
        if (!recorded && wasExtended != extended) {
            add(cell,
                wasExtended ? 1.0f : 0.0f, extended ? 1.0f : 0.0f,
                0.0f, std::max(motionSeconds, pistonTravelSeconds));
        }
    }
}

AnimationUse playerRestAnimation(const GameState::Player& player)
{
    return player.dead ? AnimationUse::PlayerDeadIdle : AnimationUse::PlayerIdle;
}

float gridDistance(Vec3 from, Vec3 to)
{
    return std::abs(to.x - from.x) +
        std::abs(to.y - from.y) +
        std::abs(to.z - from.z);
}

Vec3 interpolateGridMotion(
    Vec3 from,
    Vec3 to,
    float elapsedSeconds,
    float secondsPerTile)
{
    const float distance = gridDistance(from, to);
    if (distance <= 0.0001f || secondsPerTile <= 0.0f) {
        return to;
    }

    float remaining = std::min(elapsedSeconds / secondsPerTile, distance);
    Vec3 result = from;
    auto travelAxis = [&](float target, float& value) {
        const float delta = target - value;
        const float step = std::min(std::abs(delta), remaining);
        if (step > 0.0f) {
            value += std::copysign(step, delta);
            remaining -= step;
        }
    };

    if (to.z > from.z) {
        travelAxis(to.z, result.z);
    }
    travelAxis(to.x, result.x);
    travelAxis(to.y, result.y);
    if (to.z <= from.z) {
        travelAxis(to.z, result.z);
    }
    return result;
}

float robotSignedTravel(
    const GameplaySession::Action& action, EntityTarget target, float sourceTime)
{
    // Undo retains the original forward timeline but swaps the state endpoints.
    const GameState& source = action.reversed ? action.after : action.before;
    const auto movable = std::ranges::find_if(source.movables,
        [&](const auto& unit) {
            return movableTarget(unit, static_cast<std::size_t>(&unit - source.movables.data())) == target;
        });
    if (movable == source.movables.end()) return 0.0f;
    const auto direction = rules::robotDirection(*movable);
    if (!direction) return 0.0f;
    const auto axis = rules::directionOffset(*direction);
    Vec2 heading { static_cast<float>(axis.x), static_cast<float>(axis.y) };
    // Its tracks in the order they start, and in their own order where two
    // start together. This is sampled every frame of the action and a robot
    // has few, so each is looked for rather than all of them sorted.
    const auto& motions = action.presentation.motions;
    const auto trackAfter = [&](const ActionMotionTrack* last) {
        const ActionMotionTrack* next = nullptr;
        for (const auto& track : motions) {
            if (track.target != target || track.teleport) continue;
            if (last && (track.startSeconds < last->startSeconds ||
                    (track.startSeconds == last->startSeconds && &track <= last))) continue;
            if (!next || track.startSeconds < next->startSeconds) next = &track;
        }
        return next;
    };
    std::optional<Vec3> previousEnd;
    float previousSign = 1.0f;
    float travel = 0.0f;
    for (const auto* track = trackAfter(nullptr); track; track = trackAfter(track)) {
        const Vec3 delta = track->to - track->from;
        const float horizontal = std::abs(delta.x) + std::abs(delta.y);
        if (horizontal > 0.0001f && track->durationSeconds > 0.0f) {
            // Portal segments omit the jump between their mouths. Rotate the
            // local drive axis with the outgoing segment, retaining whether
            // the robot entered forwards or was shoved backwards.
            if (previousEnd && length(track->from - *previousEnd) > 0.001f) {
                heading = { delta.x / horizontal * previousSign,
                    delta.y / horizontal * previousSign };
            }
            const float alignment = delta.x * heading.x + delta.y * heading.y;
            const float sign = alignment < -0.0001f ? -1.0f : 1.0f;
            const float distance = gridDistance(track->from, track->to);
            const Vec3 sample = interpolateGridMotion(track->from, track->to,
                std::clamp(sourceTime - track->startSeconds, 0.0f, track->durationSeconds),
                track->durationSeconds / distance);
            travel += sign * (std::abs(sample.x - track->from.x) +
                std::abs(sample.y - track->from.y));
            previousSign = sign;
        }
        previousEnd = track->to;
    }
    return travel * config::robotDriveClipSecondsPerTile;
}

uint32_t facingQuarterTurns(MoveDirection direction)
{
    switch (direction) {
    case MoveDirection::Down:
        return 0;
    case MoveDirection::Left:
        return 1;
    case MoveDirection::Up:
        return 2;
    case MoveDirection::Right:
        return 3;
    }
    return 0;
}

template <typename Visual>
void setRestAnimation(Visual& visual, AnimationUse use)
{
    visual.setClipTimeFor(visual.animationUse, visual.clipTimeSeconds);
    if (visual.animationUse != use) {
        visual.animationUse = use;
        visual.clipTimeSeconds = visual.clipTimeFor(use);
    }
    visual.animationFallbackUse.reset();
    visual.clipPlaybackRate = 1.0f;
    visual.animationLoops = true;
    visual.animationCrossfades = true;
}

void selectAnimationSample(
    GameplayPresentation::AnimatedActorVisual& visual,
    AnimationUse use,
    float timeSeconds)
{
    visual.setClipTimeFor(visual.animationUse, visual.clipTimeSeconds);
    visual.animationUse = use;
    visual.clipTimeSeconds = timeSeconds;
    visual.setClipTimeFor(use, timeSeconds);
}

} // namespace

GameplayPresentation::GameplayPresentation()
    : cameraPitchDegrees_(config::cameraPitchDegrees)
    , cameraPitchStartDegrees_(config::cameraPitchDegrees)
    , cameraPitchTargetDegrees_(config::cameraPitchDegrees)
    , cameraYawDegrees_(config::cameraYawDegrees)
    , cameraYawStartDegrees_(config::cameraYawDegrees)
    , cameraYawTargetDegrees_(config::cameraYawDegrees)
{
}

void GameplayPresentation::resetEntities(const GameState& state)
{
    reverseSourceStartSeconds_ = 0.0f;
    players_.clear();
    movables_.clear();
    enemies_.clear();
    elevators_.clear();
    minecarts_.clear();
    controls_.clear();
    turretRecoils_.clear();
    stepBumps_.clear();
    stepBumpArmed_.clear();
    pendingBlockedSteps_.clear();
    floorBreaks_.clear();
    clearWaterRipples();
    clearRockScratches();
    syncToGameState(state);
}

void GameplayPresentation::advanceClocks(float dt, bool reversed)
{
    worldAnimationTimeSeconds_ += static_cast<double>(reversed ? -dt : dt);
    animationTransitionTimeSeconds_ += static_cast<double>(std::max(dt, 0.0f));
    for (PlayerVisual& player : players_) {
        player.clipTimeSeconds += dt * player.clipPlaybackRate;
        player.setClipTimeFor(player.animationUse, player.clipTimeSeconds);
    }
    for (EnemyVisual& enemy : enemies_) {
        enemy.clipTimeSeconds += dt * enemy.clipPlaybackRate;
        enemy.setClipTimeFor(enemy.animationUse, enemy.clipTimeSeconds);
    }
    const float recoilStep = std::max(dt, 0.0f);
    for (TurretRecoil& recoil : turretRecoils_) {
        recoil.ageSeconds += recoilStep;
    }
    std::erase_if(turretRecoils_, [](const TurretRecoil& recoil) {
        return recoil.ageSeconds >= config::turretRecoilDurationSeconds;
    });
    for (StepBump& bump : stepBumps_) {
        bump.ageSeconds += recoilStep;
    }
    // A shove that has run its time has just been stood down, and is over.
    applyStepBumpAnimations();
    std::erase_if(stepBumps_, [](const StepBump& bump) {
        return bump.ageSeconds >= config::actionFeedbackBumpSeconds;
    });
}

void GameplayPresentation::triggerTurretShot(
    EntityId turretId,
    MoveDirection direction,
    float delaySeconds)
{
    if (turretId == invalidEntityId) {
        return;
    }
    turretRecoils_.push_back({
        .turretId = turretId,
        .direction = direction,
        .ageSeconds = -std::max(delaySeconds, 0.0f),
    });
}

float pistonStrokeExtraSeconds(
    float motionSeconds,
    float platformSeconds,
    std::span<const rules::PistonChange> changes)
{
    float longestStroke = 0.0f;
    for (std::size_t index = 0; index < changes.size(); ++index) {
        const auto previous = changes.first(index);
        if (std::ranges::find(previous, changes[index].cell, &rules::PistonChange::cell) !=
            previous.end()) continue;
        const auto edges = std::ranges::count(changes, changes[index].cell,
            &rules::PistonChange::cell);
        longestStroke = std::max(longestStroke,
            std::max(motionSeconds, pistonTravelSeconds) +
                static_cast<float>(edges - 1) * pistonTravelSeconds);
    }
    return std::max(0.0f, longestStroke -
        (std::max(motionSeconds, 0.0f) + std::max(platformSeconds, 0.0f)));
}

std::vector<float> physicalActionLegEnds(
    const Puzzle& puzzle,
    const ActionPlan& action,
    const std::vector<GameState>& legs,
    float mechanicalDurationSeconds,
    float activationStepSeconds,
    std::span<const plans::PlannedAction::PistonCue> pistonChanges)
{
    const std::size_t legCount = std::max<std::size_t>(legs.size(), 1);
    const auto durations = plans::legDurations(
        &puzzle, action.before, legs, mechanicalDurationSeconds);
    std::vector<float> ends;
    ends.reserve(legCount);
    float legStart = 0.0f;
    for (std::size_t leg = 0; leg < legCount; ++leg) {
        const GameState& before = leg == 0 ? action.before : legs[leg - 1];
        const GameState& after = legs.empty() ? action.after : legs[leg];
        const float stepSeconds = durations[leg];
        const float platformSeconds = platformExtraSeconds(
            platformMoves(before, after, stepSeconds, &puzzle, activationStepSeconds));
        std::vector<rules::PistonChange> changes;
        for (const auto& cue : pistonChanges) {
            if (cue.legIndex == leg) changes.push_back(cue.change);
        }
        legStart += stepSeconds + platformSeconds +
            pistonStrokeExtraSeconds(stepSeconds, platformSeconds, changes);
        ends.push_back(legStart);
    }
    return ends;
}

void GameplayPresentation::scheduleWaterEntries(
    const Puzzle& puzzle,
    const GameplaySession::Action& action,
    const std::vector<GameState>& legs,
    float mechanicalDurationSeconds,
    float elapsedSeconds,
    float activationStepSeconds,
    std::span<const plans::PlannedAction::PistonCue> pistonChanges)
{
    if (action.reversed) {
        clearWaterRipples();
        return;
    }
    for (const auto& contact : waterEntryContacts(
             puzzle, action, legs, mechanicalDurationSeconds, activationStepSeconds, pistonChanges)) {
        if (waterRippleCount_ == waterRipples_.size()) {
            // Preserve the visual budget by retiring the oldest admission.
            std::move(waterRipples_.begin() + 1, waterRipples_.end(),
                waterRipples_.begin());
            --waterRippleCount_;
        }
        waterRipples_[waterRippleCount_++] = {
            .position = contact.position,
            .ageSeconds = elapsedSeconds - contact.triggerSeconds,
        };
    }
}

void GameplayPresentation::scheduleRoundRockSkips(
    const Puzzle& puzzle, const GameplaySession::Action& action,
    float elapsedSeconds)
{
    if (action.reversed) {
        clearWaterRipples();
        return;
    }
    for (const auto& contact : waterSkipContacts(puzzle, action)) {
        const float age = elapsedSeconds - contact.triggerSeconds;
        if (age >= config::waterImpactRippleLifetimeSeconds) continue;
        constexpr std::size_t pendingCapacity = 4096;
        if (roundRockRipples_.size() == pendingCapacity)
            roundRockRipples_.erase(roundRockRipples_.begin());
        roundRockRipples_.push_back({
            .position = contact.position,
            .ageSeconds = age,
            .radiusScale = 0.35f,
            .intensity = 0.75f,
        });
    }
}

void GameplayPresentation::advanceWaterRipples(float dt)
{
    std::size_t retained = 0;
    for (std::size_t index = 0; index < waterRippleCount_; ++index) {
        auto ripple = waterRipples_[index];
        ripple.ageSeconds += std::max(dt, 0.0f);
        if (ripple.ageSeconds < config::waterImpactRippleLifetimeSeconds) {
            waterRipples_[retained++] = ripple;
        }
    }
    waterRippleCount_ = retained;
    for (auto& ripple : roundRockRipples_) ripple.ageSeconds += std::max(dt, 0.0f);
    std::erase_if(roundRockRipples_, [](const auto& ripple) {
        return ripple.ageSeconds >= config::waterImpactRippleLifetimeSeconds;
    });
}

void GameplayPresentation::clearWaterRipples()
{
    waterRippleCount_ = 0;
    roundRockRipples_.clear();
}

void GameplayPresentation::appendWaterRippleRenderData(RenderFrameData& frame) const
{
    for (std::size_t index = 0; index < waterRippleCount_; ++index) {
        const auto& ripple = waterRipples_[index];
        if (ripple.ageSeconds >= 0.0f &&
            ripple.ageSeconds < config::waterImpactRippleLifetimeSeconds &&
            frame.waterRippleCount < frame.waterRipples.size()) {
            frame.waterRipples[frame.waterRippleCount++] = ripple;
        }
    }
    // Prefer recent visible contacts if a crowded surface fills the live
    // budget; pending contacts consume no shader slots.
    for (const auto& ripple : roundRockRipples_) {
        if (ripple.ageSeconds < 0.0f ||
            ripple.ageSeconds >= config::waterImpactRippleLifetimeSeconds) continue;
        if (frame.waterRippleCount == frame.waterRipples.size()) {
            std::move(frame.waterRipples.begin() + 1, frame.waterRipples.end(), frame.waterRipples.begin());
            --frame.waterRippleCount;
        }
        frame.waterRipples[frame.waterRippleCount++] = ripple;
    }
}

void GameplayPresentation::scheduleRockScratches(
    const Puzzle& puzzle,
    const GameplaySession::Action& action,
    float elapsedSeconds)
{
    if (action.reversed) {
        clearRockScratches();
        return;
    }
    if (!action.playerPushing && !action.playerPulling) {
        return;
    }
    constexpr float epsilon = 0.0001f;
    const auto retain = [&](RenderFrameData::RockScratch scratch) {
        if (scratch.ageSeconds >=
            config::rockScratchLifetimeSeconds + scratch.durationSeconds) {
            return;
        }
        // Ages share the current presentation time. Sort by actual deposition
        // start rather than admission order: a deferred action may have been
        // admitted before a push that is already running.
        if (rockScratchCount_ == rockScratches_.size()) {
            if (scratch.ageSeconds > rockScratches_[0].ageSeconds) {
                return;
            }
            std::move(rockScratches_.begin() + 1, rockScratches_.end(),
                rockScratches_.begin());
            --rockScratchCount_;
        }
        std::size_t position = rockScratchCount_;
        while (position > 0 &&
            rockScratches_[position - 1].ageSeconds < scratch.ageSeconds) {
            rockScratches_[position] = rockScratches_[position - 1];
            --position;
        }
        rockScratches_[position] = scratch;
        ++rockScratchCount_;
    };
    for (const ActionMotionTrack& track : action.presentation.motions) {
        if (track.target.kind != EntityKind::Movable ||
            track.teleport || track.durationSeconds <= epsilon) {
            continue;
        }
        const GameState::Movable* rock = nullptr;
        for (std::size_t index = 0; index < action.before.movables.size(); ++index) {
            if (movableTarget(action.before.movables[index], index) == track.target) {
                rock = &action.before.movables[index];
                break;
            }
        }
        if (rock == nullptr ||
            (rock->type != TileType::Rock && !tileTypeIsSkippingStone(rock->type)) ||
            rock->fallen || rock->dead) {
            continue;
        }
        const Vec3 motionDelta = track.to - track.from;
        const bool alongX = std::abs(motionDelta.x) > epsilon;
        const bool alongY = std::abs(motionDelta.y) > epsilon;
        if (alongX == alongY || motionDelta.z > epsilon ||
            std::abs(track.from.z - std::round(track.from.z)) > epsilon) {
            continue;
        }
        // Grid motion travels horizontally before dropping. Preserve only the
        // ground contact portion when a rock is dragged off a ledge or into
        // water; it stops depositing when it leaves supporting ground.
        const Vec3 delta { motionDelta.x, motionDelta.y, 0.0f };
        const float horizontalDistance = std::abs(delta.x) + std::abs(delta.y);
        const float duration = track.durationSeconds * horizontalDistance /
            (horizontalDistance + std::abs(motionDelta.z));
        // Motion tracks already split at portals, so no segment is ever drawn
        // between the entrance and exit. World coordinates use tile centres.
        const Vec3 start = track.from + Vec3 { 0.5f, 0.5f, 0.0f };
        const Vec3 end = start + delta;
        const float fromAxis = alongX ? start.x : start.y;
        const float toAxis = alongX ? end.x : end.y;
        std::vector<float> boundaries { 0.0f, 1.0f };
        const float minimum = std::min(fromAxis, toAxis);
        const float maximum = std::max(fromAxis, toAxis);
        // Every whole-cell boundary strictly between the two ends. Counted
        // in cells, so the boundary is computed rather than accumulated.
        const float firstBoundary = std::floor(minimum) + 1.0f;
        for (int cell = 0; firstBoundary + static_cast<float>(cell) < maximum - epsilon; ++cell) {
            const float boundary = firstBoundary + static_cast<float>(cell);
            boundaries.push_back((boundary - fromAxis) / (toAxis - fromAxis));
        }
        std::ranges::sort(boundaries);
        // Keep the same pattern across all ground segments of this drag.
        const auto pattern = nextRockScratchPattern_++;
        for (std::size_t index = 1; index < boundaries.size(); ++index) {
            const float from = boundaries[index - 1];
            const float to = boundaries[index];
            const Vec3 middle = start + delta * ((from + to) * 0.5f);
            const GridPosition3 cell {
                static_cast<int>(std::floor(middle.x)),
                static_cast<int>(std::floor(middle.y)),
                static_cast<int>(std::lround(middle.z)),
            };
            const auto support = puzzle.supportingTileAt(cell);
            if (!support || !tileTypeIsGround(*support)) {
                continue;
            }
            retain({
                .start = start + delta * from,
                .end = start + delta * to,
                .ageSeconds = elapsedSeconds - track.startSeconds -
                    duration * from,
                .durationSeconds = duration * (to - from),
                .pattern = pattern,
            });
        }
    }
}

void GameplayPresentation::advanceRockScratches(float dt)
{
    std::size_t retained = 0;
    for (std::size_t index = 0; index < rockScratchCount_; ++index) {
        auto scratch = rockScratches_[index];
        scratch.ageSeconds += std::max(dt, 0.0f);
        if (scratch.ageSeconds <
            config::rockScratchLifetimeSeconds + scratch.durationSeconds) {
            rockScratches_[retained++] = scratch;
        }
    }
    rockScratchCount_ = retained;
}

void GameplayPresentation::clearRockScratches()
{
    rockScratchCount_ = 0;
    nextRockScratchPattern_ = 0;
}

void GameplayPresentation::appendRockScratchRenderData(RenderFrameData& frame) const
{
    for (std::size_t index = 0; index < rockScratchCount_; ++index) {
        const auto& scratch = rockScratches_[index];
        if (scratch.ageSeconds >= 0.0f &&
            scratch.ageSeconds <
                config::rockScratchLifetimeSeconds + scratch.durationSeconds &&
            frame.rockScratchCount < frame.rockScratches.size()) {
            frame.rockScratches[frame.rockScratchCount++] = scratch;
        }
    }
}

Vec2 GameplayPresentation::turretRecoilOffset(EntityId turretId) const
{
    Vec2 offset {};
    for (const TurretRecoil& recoil : turretRecoils_) {
        if (recoil.turretId != turretId || recoil.ageSeconds < 0.0f) {
            continue;
        }
        const float progress = std::clamp(
            recoil.ageSeconds / config::turretRecoilDurationSeconds,
            0.0f,
            1.0f);
        constexpr float kickEnd = 0.18f;
        const float phase = progress < kickEnd
            ? progress / kickEnd
            : (progress - kickEnd) / (1.0f - kickEnd);
        const float smooth = phase * phase * (3.0f - 2.0f * phase);
        const float amount = progress < kickEnd ? smooth : 1.0f - smooth;
        const GridPosition direction = rules::directionOffset(recoil.direction);
        offset.x -= static_cast<float>(direction.x) *
            config::turretRecoilDistance * amount;
        offset.y -= static_cast<float>(direction.y) *
            config::turretRecoilDistance * amount;
    }
    return offset;
}

void GameplayPresentation::noteBlockedStep(
    const GameState& state,
    EntityId controller,
    MoveDirection direction,
    bool pressed,
    EntityId player,
    std::optional<GridPosition3> teleportDestination)
{
    if (!config::actionFeedbackEnabled) {
        return;
    }
    // A direction held against a wall comes through here every frame, so the
    // heroes are visited where they are.
    const auto anyHero = [&](const auto& matches) {
        for (std::size_t index = 0; index < state.players.size(); ++index) {
            if (state.players[index].dead ||
                rules::playerControllerId(state, index) != controller) {
                continue;
            }
            const EntityId id =
                resolvedEntityId(EntityKind::Player, state.players[index].id, index);
            if ((player == invalidEntityId || id == player) && matches(id)) return true;
        }
        return false;
    };
    const bool armed = anyHero([&](EntityId id) {
        return std::ranges::find(stepBumpArmed_, id) != stepBumpArmed_.end();
    });
    if (!armed && (!pressed || !anyHero([](EntityId) { return true; }))) {
        return;
    }
    std::erase_if(stepBumpArmed_, [&](EntityId armedId) {
        return anyHero([&](EntityId id) { return id == armedId; });
    });
    const BlockedStepReport report { controller, direction, player, teleportDestination };
    const auto pending = std::ranges::find_if(pendingBlockedSteps_, [&](const auto& candidate) {
        return candidate.controller == controller && candidate.direction == direction &&
            candidate.player == player;
    });
    if (pending == pendingBlockedSteps_.end()) pendingBlockedSteps_.push_back(report);
    else *pending = report;
}

std::vector<GameplayFeedbackCue> GameplayPresentation::startDueStepBumps(
    const Puzzle& puzzle, const GameState& state,
    std::span<const ActionScheduler::InFlight> actions)
{
    std::vector<GameplayFeedbackCue> cues;
    if (pendingBlockedSteps_.empty()) return cues;
    const auto reports = std::exchange(pendingBlockedSteps_, {});
    for (const auto& report : reports) {
        std::vector<std::size_t> heroes;
        bool busy = false;
        for (std::size_t index = 0;
             index < state.players.size() && index < players_.size(); ++index) {
            const auto target = players_[index].motion.target;
            if (state.players[index].dead ||
                rules::playerControllerId(state, index) != report.controller ||
                (report.player != invalidEntityId && target.id != report.player)) continue;
            // Teleport visuals deliberately never report moving. Wait for
            // their transaction to commit before showing a later rejection.
            busy |= players_[index].motion.moving || std::ranges::any_of(actions,
                [&](const auto& action) {
                    return std::ranges::any_of(action.plan.presentation.motions,
                        [&](const auto& motion) { return motion.target == target; });
                });
            heroes.push_back(index);
        }
        if (busy) {
            pendingBlockedSteps_.push_back(report);
            continue;
        }
        const GridPosition offset = rules::directionOffset(report.direction);
        const Vec2 heading { static_cast<float>(offset.x), static_cast<float>(offset.y) };
        for (const std::size_t index : heroes) {
            const EntityId id = players_[index].motion.target.id;
            endStepBump(id);
            const auto attempted = rules::heroMovementTarget(puzzle, state, index, report.direction);
            const bool teleport = report.teleportDestination.has_value() ||
                (report.player == invalidEntityId && attempted.teleportBeam == BeamColor::Pink);
            const GridPosition3 cell = state.players[index].cell;
            const GridPosition3 ahead = report.teleportDestination.value_or(attempted.cell);
            const auto support = puzzle.supportingTileAt(cell);
            const bool met = !teleport && ahead != cell && puzzle.inBounds(ahead) &&
                (!rules::cellAllowsEntity(puzzle, state, ahead) ||
                    rules::movableAt(state, ahead) != nullptr ||
                    rules::enemyAt(state, ahead) != nullptr ||
                    std::ranges::any_of(state.players, [&](const auto& other) {
                        return !other.dead && other.cell == ahead;
                    }));
            stepBumps_.push_back({
                .playerId = id,
                .direction = report.direction,
                .pushes = met,
                .pushClipStartSeconds = players_[index].clipTimeFor(AnimationUse::PlayerPush),
            });
            if ((met || teleport) &&
                state.players[index].character.value_or(puzzle.character()) !=
                    CharacterType::Engineer) {
                players_[index].shovedToward = report.direction;
            }
            if (teleport) {
                cues.push_back({
                    .kind = GameplayFeedback::TeleportBlocked,
                    .position = toVec3(ahead) + Vec3 { 0.5f, 0.5f, 0.0f },
                    .direction = heading,
                    .entity = players_[index].motion.target,
                    .color = config::actionFeedbackTeleportBlockedColor,
                });
            } else if (support && tileTypeIsGround(*support) && met) {
                const Vec3 at = players_[index].motion.renderPosition;
                cues.push_back({
                    .kind = GameplayFeedback::Bump,
                    .position = { static_cast<float>(ahead.x) + 0.5f - heading.x * 0.5f,
                        static_cast<float>(ahead.y) + 0.5f - heading.y * 0.5f, at.z },
                    .direction = heading,
                    .entity = players_[index].motion.target,
                });
            }
        }
    }
    applyStepBumpAnimations();
    return cues;
}

void GameplayPresentation::applyStepBumpAnimations()
{
    for (const StepBump& bump : stepBumps_) {
        if (!bump.pushes) {
            continue;
        }
        const auto visual = std::ranges::find_if(players_, [&](const PlayerVisual& player) {
            return player.motion.target.id == bump.playerId;
        });
        if (visual == players_.end()) {
            continue;
        }
        if (bump.ageSeconds < config::actionFeedbackBumpSeconds) {
            // Set from the bump's own age on every frame, not left to run:
            // anything that settles the board in the meantime puts every
            // hero back at rest, this one included.
            selectAnimationSample(*visual, AnimationUse::PlayerPush,
                bump.pushClipStartSeconds + bump.ageSeconds);
            visual->animationFallbackUse.reset();
            visual->clipPlaybackRate = 1.0f;
            visual->animationLoops = true;
            visual->animationCrossfades = true;
        } else if (visual->animationUse == AnimationUse::PlayerPush) {
            setRestAnimation(*visual, AnimationUse::PlayerIdle);
        }
    }
}

void GameplayPresentation::endStepBump(EntityId playerId)
{
    const auto bump = std::ranges::find(stepBumps_, playerId, &StepBump::playerId);
    if (bump == stepBumps_.end()) {
        return;
    }
    const auto visual = std::ranges::find_if(players_, [&](const PlayerVisual& player) {
        return player.motion.target.id == playerId;
    });
    // Whatever ends the shove early finds the hero standing, not pushing: an
    // action that animates the hero says so itself, and one that only moves
    // it would otherwise leave it pushing at nothing.
    if (bump->pushes && visual != players_.end() &&
        visual->animationUse == AnimationUse::PlayerPush) {
        setRestAnimation(*visual, AnimationUse::PlayerIdle);
    }
    stepBumps_.erase(bump);
}

float GameplayPresentation::shoveFacingOffsetRadians(EntityId playerId) const
{
    const auto visual = std::ranges::find_if(players_, [&](const PlayerVisual& player) {
        return player.motion.target.id == playerId;
    });
    if (visual == players_.end() || !visual->shovedToward) {
        return 0.0f;
    }
    // Round to the obstacle at once, as a hero turns to walk. The turn is
    // the short way round, and a half turn goes the same way every time.
    const int turns = (static_cast<int>(facingQuarterTurns(*visual->shovedToward)) -
        static_cast<int>(visual->facingQuarterTurns % 4U) + 5) % 4 - 1;
    return static_cast<float>(turns) * (std::numbers::pi_v<float> * 0.5f);
}

Vec2 GameplayPresentation::stepBumpOffset(EntityId playerId) const
{
    Vec2 offset {};
    for (const StepBump& bump : stepBumps_) {
        if (bump.playerId != playerId) {
            continue;
        }
        const float progress = std::clamp(
            bump.ageSeconds / std::max(config::actionFeedbackBumpSeconds, 0.001f),
            0.0f,
            1.0f);
        // Out fast and back slower: a lunge that is stopped, not a sway.
        constexpr float reachEnd = 0.3f;
        const float phase = progress < reachEnd
            ? progress / reachEnd
            : (progress - reachEnd) / (1.0f - reachEnd);
        const float smooth = phase * phase * (3.0f - 2.0f * phase);
        const float amount = progress < reachEnd ? smooth : 1.0f - smooth;
        const GridPosition direction = rules::directionOffset(bump.direction);
        offset.x += static_cast<float>(direction.x) *
            config::actionFeedbackBumpDistance * amount;
        offset.y += static_cast<float>(direction.y) *
            config::actionFeedbackBumpDistance * amount;
    }
    return offset;
}

void GameplayPresentation::updateCameraPitch(
    float targetDegrees,
    float dt,
    float transitionSeconds)
{
    targetDegrees = std::clamp(
        targetDegrees, 0.0f, CameraAngles::maximumPitchDegrees);
    dt = std::max(dt, 0.0f);
    transitionSeconds = std::max(transitionSeconds, 0.0f);

    if (std::abs(targetDegrees - cameraPitchTargetDegrees_) > 0.0001f) {
        cameraPitchStartDegrees_ = cameraPitchDegrees_;
        cameraPitchTargetDegrees_ = targetDegrees;
        cameraPitchTransitionElapsed_ = 0.0f;
    }
    if (transitionSeconds <= 0.0f) {
        cameraPitchDegrees_ = cameraPitchTargetDegrees_;
        cameraPitchTransitionElapsed_ = 0.0f;
        return;
    }

    cameraPitchTransitionElapsed_ = std::min(
        cameraPitchTransitionElapsed_ + dt,
        transitionSeconds);
    const float progress = cameraPitchTransitionElapsed_ / transitionSeconds;
    const float eased = progress * progress * (3.0f - 2.0f * progress);
    cameraPitchDegrees_ = cameraPitchStartDegrees_ +
        (cameraPitchTargetDegrees_ - cameraPitchStartDegrees_) * eased;
}

void GameplayPresentation::updateCameraYaw(
    float targetDegrees,
    float dt,
    float transitionSeconds)
{
    targetDegrees = std::remainder(targetDegrees, 360.0f);
    dt = std::max(dt, 0.0f);
    transitionSeconds = std::max(transitionSeconds, 0.0f);
    if (std::abs(std::remainder(
            targetDegrees - cameraYawTargetDegrees_, 360.0f)) > 0.0001f) {
        cameraYawStartDegrees_ = cameraYawDegrees_;
        cameraYawTargetDegrees_ = targetDegrees;
        cameraYawTransitionElapsed_ = 0.0f;
    }
    if (transitionSeconds <= 0.0f) {
        cameraYawDegrees_ = cameraYawTargetDegrees_;
        cameraYawTransitionElapsed_ = 0.0f;
        return;
    }
    cameraYawTransitionElapsed_ = std::min(
        cameraYawTransitionElapsed_ + dt, transitionSeconds);
    const float progress = cameraYawTransitionElapsed_ / transitionSeconds;
    const float eased = progress * progress * (3.0f - 2.0f * progress);
    const float turn = std::remainder(
        cameraYawTargetDegrees_ - cameraYawStartDegrees_, 360.0f);
    cameraYawDegrees_ = std::remainder(
        cameraYawStartDegrees_ + turn * eased, 360.0f);
}

void GameplayPresentation::advanceAnimations(float dt, const GameState& state)
{
    for (std::size_t enemyIndex = 0;
         enemyIndex < enemies_.size() && enemyIndex < state.enemies.size();
         ++enemyIndex) {
        if (state.enemies[enemyIndex].fallen ||
            state.enemies[enemyIndex].dead) {
            continue;
        }
        const PlayerVisual* closest = nullptr;
        float closestDistance = 0.0f;
        for (std::size_t playerIndex = 0;
             playerIndex < players_.size() && playerIndex < state.players.size();
             ++playerIndex) {
            if (state.players[playerIndex].dead) {
                continue;
            }
            const float dx = players_[playerIndex].motion.renderPosition.x -
                enemies_[enemyIndex].motion.renderPosition.x;
            const float dy = players_[playerIndex].motion.renderPosition.y -
                enemies_[enemyIndex].motion.renderPosition.y;
            const float distance = dx * dx + dy * dy;
            if (closest == nullptr || distance < closestDistance) {
                closest = &players_[playerIndex];
                closestDistance = distance;
            }
        }
        if (closest == nullptr) {
            continue;
        }
        const float dx = closest->motion.renderPosition.x -
            enemies_[enemyIndex].motion.renderPosition.x;
        const float dy = closest->motion.renderPosition.y -
            enemies_[enemyIndex].motion.renderPosition.y;
        if (std::abs(dx) + std::abs(dy) <= 0.0001f) {
            continue;
        }
        // A rotator plate's turn holds until the next action begins (see
        // beginAction); otherwise the enemy faces the hero squarely.
        const Quat target = quatFromAxisAngle(
            { 0.0f, 0.0f, 1.0f },
            std::atan2(-dx, dy) +
                enemies_[enemyIndex].rotatorYawOffsetRadians);
        const float blend = config::enemyFacingSlerpSeconds <= 0.0f
            ? 1.0f
            : 1.0f - std::exp(
                  -4.0f * std::max(dt, 0.0f) /
                  config::enemyFacingSlerpSeconds);
        // The shared slerp does not clamp - that is the mathematical
        // operation, and the local copy this replaced clamped while the glTF
        // one did not. `blend` is 1 - exp(-k*dt), so it cannot leave [0, 1)
        // for a non-negative dt; the clamp is kept anyway to preserve exactly
        // what this call site used to guarantee for itself.
        enemies_[enemyIndex].orientation = slerp(
            enemies_[enemyIndex].orientation,
            target,
            std::clamp(blend, 0.0f, 1.0f));
    }
}

ActionPresentationTimeline GameplayPresentation::buildActionPresentation(
    const GameplaySession::Action& action,
    const std::vector<GameState>& legs,
    const Puzzle* puzzle,
    const std::vector<plans::PlannedAction::PortalCue>* cues,
    float activationStepSeconds,
    std::span<const rules::CrystalChange> crystalChanges,
    std::span<const plans::PlannedAction::PistonCue> pistonChanges,
    std::span<const GridPosition3> pulsedButtons) const
{
    const auto legTransits = [&](std::size_t leg) {
        std::vector<rules::PortalTransit> events;
        if (cues) {
            for (const auto& cue : *cues) {
                if (cue.legIndex == leg) events.push_back(cue.transit);
            }
        }
        return events;
    };
    const auto legPistonChanges = [&](std::size_t leg) {
        std::vector<rules::PistonChange> events;
        for (const auto& cue : pistonChanges) {
            if (cue.legIndex == leg) events.push_back(cue.change);
        }
        return events;
    };
    if (legs.size() <= 1) {
        const auto events = legTransits(0);
        const auto pistonEvents = legPistonChanges(0);
        return buildActionPresentationLeg(
            action, puzzle, cues ? &events : nullptr, legs.empty(), activationStepSeconds,
            crystalChanges, pistonEvents, pulsedButtons);
    }

    // A chained slide is one action spanning several world steps. Interpolating
    // once from start to finish would be right for a single block travelling in
    // a straight line, but wrong the moment a chain is involved: a block that
    // only starts moving on the fourth step would set off immediately.
    const auto durations = plans::legDurations(
        puzzle, action.before, legs, action.durationSeconds);

    // Each leg is resolved as its own transaction and the results are laid end
    // to end. Motion alone used to be enough here, on the reasoning that only
    // the first leg is player-driven and only it can produce an animated event.
    // That is not true: a player crushed or drowned part-way through a slide
    // dies on leg four, and running the builder over leg one only gave it
    // correct motion and no clip at all.
    //
    // Push/pull effort is deliberately confined to the first leg. Later legs
    // are momentum spending itself out; carrying either flag through would
    // play an effort animation for the whole length of a slide.
    //
    // Platforms and piston return strokes extend their mechanical leg. Every
    // later actor and device starts after that visible travel has finished.
    ActionPresentationTimeline timeline;
    float legStart = 0.0f;
    float extraSeconds = 0.0f;
    struct PreviousHop {
        EntityTarget target;
        Vec3 end;
        float mechanicalEnd = 0.0f;
        float visibleEnd = 0.0f;
    };
    std::vector<PreviousHop> previousHops;
    for (std::size_t leg = 0; leg < legs.size(); ++leg) {
        GameplaySession::Action legAction = action;
        legAction.before = leg == 0 ? action.before : legs[leg - 1];
        legAction.after = legs[leg];
        const float stepDuration = durations[leg];
        legAction.durationSeconds = stepDuration;
        legAction.playerPushing = leg == 0 && action.playerPushing;
        legAction.playerPulling = leg == 0 && action.playerPulling;

        const auto events = legTransits(leg);
        const auto pistonEvents = legPistonChanges(leg);
        auto legTimeline = buildActionPresentationLeg(
            legAction, puzzle, cues ? &events : nullptr, false, activationStepSeconds,
            leg == 0 ? crystalChanges : std::span<const rules::CrystalChange> {},
            pistonEvents);
        // A shared leg can carry a slow leaf and an independent skipping
        // stone. Keep their visible clocks independent while the immutable
        // rule plan and its conservative path claims retain the shared step.
        const float skipScale = 0.5f / plans::stepDurationWeight(
            puzzle, legAction.before, legAction.after);
        for (auto& motion : legTimeline.motions) {
            const auto previous = std::ranges::find(previousHops, motion.target, &PreviousHop::target);
            if (motion.arcHeight <= 0.0f || legAction.playerPushing || legAction.playerPulling) {
                if (previous != previousHops.end()) previousHops.erase(previous);
                continue;
            }
            const float mechanicalStart = legStart + motion.startSeconds;
            const float mechanicalEnd = mechanicalStart + motion.durationSeconds;
            float visibleStart = mechanicalStart;
            if (previous != previousHops.end() &&
                std::abs(previous->mechanicalEnd - mechanicalStart) < 0.0001f &&
                length(previous->end - motion.from) < 0.0001f) {
                visibleStart = previous->visibleEnd;
            }
            motion.startSeconds = visibleStart - legStart;
            motion.durationSeconds *= skipScale;
            const PreviousHop hop { motion.target, motion.to, mechanicalEnd,
                visibleStart + motion.durationSeconds };
            if (previous == previousHops.end()) previousHops.push_back(hop);
            else *previous = hop;
        }
        timeline = concatenateTimelines(
            std::move(timeline),
            legTimeline,
            legStart);
        const float platformExtra = platformExtraSeconds(
            platformMoves(
                legAction.before, legAction.after, stepDuration, puzzle, activationStepSeconds));
        const float extra = platformExtra +
            pistonStrokeExtraSeconds(stepDuration, platformExtra, pistonEvents);
        extraSeconds += extra;
        legStart += stepDuration + extra;
    }
    // Mechanical leg boundaries still determine travel and platform offsets.
    // A late attack or its dependent death can outlast that travel: retain
    // the resolved animation ends so the action reaches their contact cues
    // and finishes the poses it already scheduled.
    timeline.durationSeconds = std::max(
        timeline.durationSeconds, action.durationSeconds + extraSeconds);
    return timeline;
}

ActionPresentationTimeline GameplayPresentation::buildActionPresentation(
    const GameplaySession::Action& action,
    const Puzzle* puzzle,
    const std::vector<rules::PortalTransit>* transits,
    float activationStepSeconds, std::span<const GridPosition3> pulsedButtons) const
{
    // The simple overload also accepts older callers' explicit powered
    // endpoint. Live session actions supply the sampled pulse list instead.
    if (pulsedButtons.empty()) pulsedButtons = action.after.activeButtons;
    return buildActionPresentationLeg(action, puzzle, transits, true, activationStepSeconds,
        {}, {}, pulsedButtons);
}

ActionPresentationTimeline GameplayPresentation::buildActionPresentationLeg(
    const GameplaySession::Action& action,
    const Puzzle* puzzle,
    const std::vector<rules::PortalTransit>* transits,
    bool buttonPulse,
    float activationStepSeconds,
    std::span<const rules::CrystalChange> crystalChanges,
    std::span<const rules::PistonChange> pistonChanges,
    std::span<const GridPosition3> pulsedButtons) const
{
    PresentationTransactionBuilder builder(animationCatalog_);
    const float motionDuration = std::max(action.durationSeconds, 0.0f);
    // Walking pushes carry a heading. Stationary Force Push is part of
    // Activate; recover its exact participants from the same pure preview.
    const auto forceActivation = puzzle && action.playerPushing && !action.facingDirection
        ? rules::previewActivation(*puzzle, action.before)
        : std::nullopt;
    const std::vector<ElevatorMove> elevators =
        platformMoves(action.before, action.after, motionDuration, puzzle, activationStepSeconds);
    const auto walkedCell = [&](std::size_t index) {
        const auto afterIndex = matchingIndex<EntityKind::Player>(
            action.before.players, index, action.after.players);
        if (!afterIndex) return action.before.players[index].cell;
        const auto& before = action.before.players[index];
        const auto& after = action.after.players[*afterIndex];
        const auto* ride = rideOf(elevators, before.cell, after.cell);
        return ride ? boardingCell(*ride, after.cell) : after.cell;
    };
    std::vector<std::optional<BeamColor>> teleportPlayers(action.before.players.size());
    if (puzzle) {
        for (std::size_t index = 0; index < action.before.players.size(); ++index) {
            const auto& before = action.before.players[index];
            const auto to = walkedCell(index);
            const auto direction = before.sliding ? before.sliding : action.facingDirection;
            const auto crossing = direction
                ? puzzle->portalCrossing(before.cell, rules::directionOffset(*direction))
                : std::nullopt;
            const bool portal = transits
                ? std::ranges::any_of(*transits, [&](const auto& transit) {
                    return transit.target == playerTarget(before, index);
                })
                : crossing && crossing->exit.x == to.x && crossing->exit.y == to.y;
            const int displacement =
                std::abs(to.x - before.cell.x) + std::abs(to.y - before.cell.y);
            if (before.dead || (displacement == 0 && to.z == before.cell.z)) continue;
            const auto attempted = direction && !before.sliding
                ? std::optional(rules::heroMovementTarget(*puzzle, action.before, index, *direction))
                : std::nullopt;
            const auto afterIndex = matchingIndex<EntityKind::Player>(
                action.before.players, index, action.after.players);
            if (attempted && attempted->teleportBeam &&
                attempted->cell.x == to.x && attempted->cell.y == to.y &&
                afterIndex && !shovedByAnotherHero(
                    action.before, action.after, index, *afterIndex, puzzle)) {
                teleportPlayers[index] = attempted->teleportBeam;
            } else if (!portal && displacement > 1 &&
                rules::heroStepDistance(*puzzle, action.before, index) > 1) {
                teleportPlayers[index] = BeamColor::Orange;
            }
        }
    }
    const auto forceCarrierJump = [&](GridPosition3 before, GridPosition3 after)
        -> std::optional<BeamColor> {
        if (!forceActivation || std::abs(after.x - before.x) + std::abs(after.y - before.y) <= 1)
            return std::nullopt;
        for (std::size_t index = 0; index < action.before.movables.size(); ++index) {
            const auto& carrier = action.before.movables[index];
            if (carrier.dead || carrier.fallen || carrier.cell.x != before.x ||
                carrier.cell.y != before.y || carrier.cell.z >= before.z ||
                std::ranges::find(forceActivation->forcePushedMovables,
                    movableTarget(carrier, index).id) == forceActivation->forcePushedMovables.end()) continue;
            const auto afterIndex = matchingIndex<EntityKind::Movable>(
                action.before.movables, index, action.after.movables);
            if (!afterIndex) continue;
            const auto destination = action.after.movables[*afterIndex].cell;
            if (destination.x - carrier.cell.x == after.x - before.x &&
                destination.y - carrier.cell.y == after.y - before.y &&
                destination.z - carrier.cell.z == after.z - before.z) return BeamColor::Blue;
        }
        return std::nullopt;
    };
    for (std::size_t index = 0; index < teleportPlayers.size(); ++index) {
        if (const auto jump = forceCarrierJump(action.before.players[index].cell, walkedCell(index)))
            teleportPlayers[index] = jump;
    }
    const auto teleportsWithCarrier = [&](GridPosition3 before, GridPosition3 after)
        -> std::optional<BeamColor> {
        if (!puzzle) return std::nullopt;
        const auto carrier = rules::carryingPlayer(*puzzle, action.before, before);
        if (!carrier || !teleportPlayers[*carrier]) return std::nullopt;
        const auto origin = action.before.players[*carrier].cell;
        const auto destination = walkedCell(*carrier);
        if (after.x - before.x == destination.x - origin.x &&
            after.y - before.y == destination.y - origin.y) return teleportPlayers[*carrier];
        return std::nullopt;
    };
    // A stack follows its carrier through the same discontinuity, including
    // heroes with ordinary step distance riding above the boosted hero.
    for (std::size_t pass = 0; pass < teleportPlayers.size(); ++pass) {
        bool changed = false;
        for (std::size_t index = 0; index < teleportPlayers.size(); ++index) {
            if (!teleportPlayers[index]) {
                if (const auto color = teleportsWithCarrier(
                        action.before.players[index].cell, walkedCell(index))) {
                    teleportPlayers[index] = color;
                    changed = true;
                }
            }
        }
        if (!changed) break;
    }
    // Carries `target` from its boarding cell to `after` once its platform
    // sets off; returns the cell the ordinary motion should end at.
    const auto addRide = [&](EntityTarget target,
                             GridPosition3 before,
                             GridPosition3 after,
                             bool fallen,
                             bool voidDeath) {
        const ElevatorMove* ride = rideOf(elevators, before, after);
        if (ride == nullptr) {
            return after;
        }
        const GridPosition3 boarded = boardingCell(*ride, after);
        addPlatformPathMotion(
            builder,
            target,
            *ride,
            movableRenderTarget(boarded, fallen, voidDeath),
            movableRenderTarget(after, fallen, voidDeath));
        return boarded;
    };

    const auto addUnitMotion = [&](EntityTarget target,
                                   GridPosition3 before,
                                   GridPosition3 after,
                                   Vec3 from,
                                   Vec3 to,
                                   float arcHeight = 0.0f,
                                   std::optional<BeamColor> teleport = std::nullopt) {
        const auto addSegment = [&](Vec3 start, Vec3 end, float startSeconds, float duration) {
            builder.addMotion({ .target = target,
                                .from = start,
                                .to = end,
                                .startSeconds = startSeconds,
                                .durationSeconds = duration,
                                .arcHeight = arcHeight });
            // The sampler moves horizontally before descending. Return
            // the moment this segment leaves the level of the ledge.
            const float drop = std::max(start.z - end.z, 0.0f);
            const float distance = gridDistance(start, end);
            return startSeconds + duration * (1.0f - drop / std::max(distance, 0.001f));
        };
        if (teleport) {
            const bool falls = to.z < from.z - 0.0001f;
            const Vec3 entry { to.x, to.y, std::max(from.z, to.z) };
            const float jumpDuration = falls ? motionDuration * 0.5f : motionDuration;
            builder.addMotion({ .target = target, .from = from, .to = entry,
                .durationSeconds = jumpDuration, .teleport = true, .teleportBeam = teleport });
            if (falls) {
                return addSegment(entry, to, jumpDuration, motionDuration - jumpDuration);
            }
            return jumpDuration;
        }
        if (puzzle && transits) {
            std::vector<std::pair<Vec3, Vec3>> physicalLegs;
            Vec3 current = from;
            for (const auto& transit : *transits) {
                if (transit.target != target) continue;
                const GridPosition entry =
                    rules::directionOffset(transit.entryDirection);
                const GridPosition exit =
                    portalEdgeOffset(*puzzle->plateAt(transit.exit));
                physicalLegs.push_back(
                    { current,
                      toVec3(transit.entrance) +
                          Vec3 { static_cast<float>(entry.x) * 0.5f, static_cast<float>(entry.y) * 0.5f, 0 } });
                current = toVec3(transit.exit) +
                    Vec3 { static_cast<float>(exit.x) * 0.5f, static_cast<float>(exit.y) * 0.5f, 0 };
            }
            if (!physicalLegs.empty()) {
                physicalLegs.push_back({ current, to });
                float distance = 0.0f;
                for (const auto& [start, end] : physicalLegs)
                    distance += length(end - start);
                float startSeconds = 0.0f;
                float fallStartSeconds = 0.0f;
                for (const auto& [start, end] : physicalLegs) {
                    const float duration = motionDuration *
                        length(end - start) / std::max(distance, 0.001f);
                    fallStartSeconds = addSegment(start, end, startSeconds, duration);
                    startSeconds += duration;
                }
                return fallStartSeconds;
            }
        }
        if (puzzle && !transits) {
            const auto exit = puzzle->portalExit(before);
            if (exit && exit->x == after.x && exit->y == after.y &&
                after.z <= exit->z) {
                const GridPosition entryEdge =
                    portalEdgeOffset(*puzzle->plateAt(before));
                const GridPosition exitEdge =
                    portalEdgeOffset(*puzzle->plateAt(*exit));
                const Vec3 mouth = toVec3(before) +
                    Vec3 { static_cast<float>(entryEdge.x) * 0.5f, static_cast<float>(entryEdge.y) * 0.5f, 0 };
                const Vec3 emerged = toVec3(*exit) +
                    Vec3 { static_cast<float>(exitEdge.x) * 0.5f, static_cast<float>(exitEdge.y) * 0.5f, 0 };
                addSegment(from, mouth, 0.0f, motionDuration * 0.5f);
                return addSegment(emerged, to, motionDuration * 0.5f, motionDuration * 0.5f);
            }
        }
        // A follower can drop through a slab as its previous occupant
        // leaves. Keep the follower level past the break cue even when
        // a deep pit would otherwise spend most of the motion falling.
        const auto support = gridOrder({ after.x, after.y, before.z - 1 });
        if (to.z < from.z && (from.x != to.x || from.y != to.y) &&
            std::ranges::binary_search(action.after.crumbledFloors, support, {}, gridOrder) &&
            !std::ranges::binary_search(action.before.crumbledFloors, support, {}, gridOrder)) {
            const Vec3 edge { to.x, to.y, from.z };
            const float approach = motionDuration * 0.75f;
            addSegment(from, edge, 0.0f, approach);
            return addSegment(edge, to, approach, motionDuration - approach);
        }
        return addSegment(from, to, 0.0f, motionDuration);
    };

    const std::size_t playerCount = action.before.players.size();
    for (std::size_t index = 0; index < playerCount; ++index) {
        const GameState::Player& before = action.before.players[index];
        const auto afterIndex = matchingIndex<EntityKind::Player>(
            action.before.players, index, action.after.players);
        if (!afterIndex) continue;
        const GameState::Player& after = action.after.players[*afterIndex];
        const EntityTarget target = playerTarget(before, index);
        float initialClipTime = 0.0f;
        float movementClipTime = 0.0f;
        const auto visual = std::ranges::find_if(
            players_,
            [&](const PlayerVisual& candidate) {
                return candidate.motion.target == target;
            });
        if (visual != players_.end()) {
            initialClipTime = visual->clipTimeFor(
                playerRestAnimation(before));
        }
        builder.setInitialAnimation(
            target,
            playerRestAnimation(before),
            initialClipTime);
        // A hero a platform carries walks (if it did) to where it boarded,
        // then rides standing still.
        const ElevatorMove* ride = rideOf(elevators, before.cell, after.cell);
        const GridPosition3 walkedTo =
            ride != nullptr ? boardingCell(*ride, after.cell) : after.cell;
        const bool voidDeath = !after.drowned && diedInVoid(action.after, after.cell, after.dead);
        const Vec3 from = playerRenderTarget(before.cell, before.drowned,
            diedInVoid(action.before, before.cell, before.dead));
        const Vec3 to = playerRenderTarget(walkedTo, after.drowned, voidDeath);
        if (ride != nullptr) {
            addPlatformPathMotion(
                builder,
                target,
                *ride,
                to,
                playerRenderTarget(after.cell, after.drowned, voidDeath));
        }
        const bool moved = gridDistance(from, to) > 0.0001f;
        const bool transformed = std::ranges::find(
            crystalChanges, target.id, &rules::CrystalChange::actor) != crystalChanges.end();
        const bool breakingStone = puzzle &&
            plans::stoneBrokenByPlayer(*puzzle, action, index).has_value();
        const bool unlockingRedGate = puzzle &&
            plans::redGateUnlockedByPlayer(*puzzle, action, index).has_value();
        const bool forcePushing = forceActivation && std::ranges::find(
            forceActivation->forcePushPlayers, target.id) != forceActivation->forcePushPlayers.end();
        if (moved || transformed || breakingStone || unlockingRedGate || forcePushing) {
            const auto abilities = puzzle
                ? rules::heroAbilities(*puzzle, action.before, index)
                : before.abilities(CharacterType::Rogue);
            const auto teleport = teleportPlayers[index];
            const AnimationUse movementUse = teleport ? playerRestAnimation(before)
                : transformed || breakingStone || unlockingRedGate || forcePushing ? AnimationUse::PlayerPush
                : action.playerPulling
                ? AnimationUse::PlayerPull
                : action.playerPushing && abilities.pushPower != 0 &&
                        !shovedByAnotherHero(action.before, action.after, index, *afterIndex, puzzle)
                    ? AnimationUse::PlayerPush
                    : AnimationUse::PlayerMove;
            if (visual != players_.end()) {
                movementClipTime = visual->clipTimeFor(movementUse);
            }
            const float fallStart = moved
                ? addUnitMotion(target, before.cell, walkedTo, from, to, 0.0f, teleport) : 0.0f;
            static_cast<void>(builder.addAnimation({
                .target = target,
                .use = movementUse,
                .completionUse = AnimationUse::PlayerIdle,
                .clipStartSeconds = movementClipTime,
                .durationSeconds = motionDuration,
                .loops = true,
            }));
            if (voidDeath && !before.dead) {
                static_cast<void>(builder.addAnimation({
                    .target = target,
                    .use = AnimationUse::PlayerDeath,
                    .completionUse = AnimationUse::PlayerDeadIdle,
                    .fallbackUse = AnimationUse::PlayerDeadIdle,
                    .earliestStartSeconds = fallStart,
                    .durationSeconds = motionDuration - fallStart,
                }));
            }
        }
    }

    const std::size_t movableCount = action.before.movables.size();
    for (std::size_t index = 0; index < movableCount; ++index) {
        const GameState::Movable& before = action.before.movables[index];
        const auto afterIndex = matchingIndex<EntityKind::Movable>(
            action.before.movables, index, action.after.movables);
        if (!afterIndex) continue;
        const GameState::Movable& after = action.after.movables[*afterIndex];
        // Inventory gems keep their indexed entity while off the board. A
        // placement appears at the receiver, without travelling from the
        // cell where the gem was originally picked up.
        if (before.type == TileType::Gem && (before.dead || after.dead)) continue;
        const bool voidDeath = diedInVoid(action.after, after.cell, after.dead);
        const GridPosition3 walkedTo = addRide(
            movableTarget(before, index), before.cell, after.cell, after.fallen, voidDeath);
        const Vec3 from = movableRenderTarget(before.cell, before.fallen,
            diedInVoid(action.before, before.cell, before.dead));
        const Vec3 to = movableRenderTarget(walkedTo, after.fallen, voidDeath);
        if (gridDistance(from, to) > 0.0001f) {
            const bool onPad = std::ranges::any_of(action.before.movables,
                [&](const auto& pad) {
                    return pad.type == TileType::LilyPad && !pad.dead && !pad.fallen &&
                        pad.cell.x == before.cell.x && pad.cell.y == before.cell.y &&
                        pad.cell.z + 1 == before.cell.z;
                });
            const bool skips = puzzle && tileTypeIsSkippingStone(before.type) &&
                !before.fallen && !after.fallen && !voidDeath && !onPad &&
                (before.cell.x != walkedTo.x || before.cell.y != walkedTo.y) &&
                (tileTypeIsWater(puzzle->supportingTileAt(before.cell).value_or(TileType::Air)) ||
                 tileTypeIsWater(puzzle->supportingTileAt(walkedTo).value_or(TileType::Air)));
            const auto forced = forceActivation && std::ranges::find(
                forceActivation->forcePushedMovables, movableTarget(before, index).id) !=
                    forceActivation->forcePushedMovables.end();
            const auto forceJump = forced &&
                    std::abs(before.cell.x - walkedTo.x) + std::abs(before.cell.y - walkedTo.y) > 1
                ? std::optional(BeamColor::Blue) : std::nullopt;
            addUnitMotion(
                movableTarget(before, index), before.cell, walkedTo, from, to,
                skips ? 0.16f : 0.0f,
                forceJump ? forceJump : teleportsWithCarrier(before.cell, walkedTo));
        }
    }

    for (const ElevatorMove& move : elevators) {
        addPlatformPathMotion(
            builder,
            move.kind == EntityKind::Minecart
                ? minecartTarget(move.index)
                : elevatorTarget(move.index),
            move,
            toVec3(move.from),
            toVec3(move.to));
    }

    using IntentId = PresentationTransactionBuilder::AnimationIntentId;
    const std::size_t enemyCount = action.before.enemies.size();
    std::vector<std::vector<std::size_t>> attackedPlayers(enemyCount);
    std::vector<std::optional<IntentId>> attackIntents(enemyCount);
    const auto clericProtection = puzzle
        ? rules::clericAttackProtection(*puzzle, action.after)
        : std::vector<char>(action.after.players.size(), 0);
    for (std::size_t enemyIndex = 0; enemyIndex < enemyCount; ++enemyIndex) {
        const GameState::Enemy& before = action.before.enemies[enemyIndex];
        const auto afterIndex = matchingIndex<EntityKind::Enemy>(
            action.before.enemies, enemyIndex, action.after.enemies);
        if (!afterIndex) continue;
        const GameState::Enemy& after = action.after.enemies[*afterIndex];
        const EntityTarget target = enemyTarget(before, enemyIndex);
        float initialClipTime = 0.0f;
        const auto visual = std::ranges::find_if(
            enemies_,
            [&](const EnemyVisual& candidate) {
                return candidate.motion.target == target;
            });
        if (visual != enemies_.end()) {
            initialClipTime = visual->clipTimeFor(AnimationUse::EnemyIdle);
        }
        builder.setInitialAnimation(
            target,
            AnimationUse::EnemyIdle,
            initialClipTime);
        const bool voidDeath = diedInVoid(action.after, after.cell, after.dead);
        const GridPosition3 walkedTo =
            addRide(target, before.cell, after.cell, after.fallen, voidDeath);
        const Vec3 from = movableRenderTarget(before.cell, before.fallen,
            diedInVoid(action.before, before.cell, before.dead));
        const Vec3 to = movableRenderTarget(walkedTo, after.fallen, voidDeath);
        if (gridDistance(from, to) > 0.0001f) {
            const auto forceJump = forceCarrierJump(before.cell, walkedTo);
            addUnitMotion(target, before.cell, walkedTo, from, to, 0.0f,
                forceJump ? forceJump : teleportsWithCarrier(before.cell, walkedTo));
        }

        for (std::size_t playerIndex = 0;
             playerIndex < playerCount;
             ++playerIndex) {
            const GameState::Player& playerBefore = action.before.players[playerIndex];
            const auto afterPlayerIndex = matchingIndex<EntityKind::Player>(
                action.before.players, playerIndex, action.after.players);
            if (!afterPlayerIndex) continue;
            const GameState::Player& playerAfter = action.after.players[*afterPlayerIndex];
            const bool protectedSurvivor = !playerAfter.dead &&
                (clericProtection[*afterPlayerIndex] ||
                    playerAfter.abilities(puzzle ? puzzle->character() : CharacterType::Rogue)
                        .has(CharacterAbility::AttackImmunity)) &&
                (playerBefore.cell != playerAfter.cell || before.cell != after.cell);
            if (playerBefore.dead || (!playerAfter.dead && !protectedSurvivor) || playerAfter.drowned ||
                diedInVoid(action.after, playerAfter.cell, playerAfter.dead) ||
                after.fallen || after.dead ||
                playerAfter.cell.z != after.cell.z) {
                continue;
            }
            const int distance =
                std::abs(playerAfter.cell.x - after.cell.x) +
                std::abs(playerAfter.cell.y - after.cell.y);
            if (distance == 1) {
                attackedPlayers[enemyIndex].push_back(playerIndex);
            }
        }
        if (!attackedPlayers[enemyIndex].empty()) {
            attackIntents[enemyIndex] = builder.addAnimation({
                .target = target,
                .use = AnimationUse::EnemyAttack,
                .completionUse = AnimationUse::EnemyIdle,
                .fallbackUse = AnimationUse::EnemyIdle,
            });
        }
    }

    for (std::size_t playerIndex = 0;
         playerIndex < playerCount;
         ++playerIndex) {
        const GameState::Player& before = action.before.players[playerIndex];
        const auto afterIndex = matchingIndex<EntityKind::Player>(
            action.before.players, playerIndex, action.after.players);
        if (!afterIndex) continue;
        const GameState::Player& after = action.after.players[*afterIndex];
        if (before.dead || !after.dead ||
            (!after.drowned && diedInVoid(action.after, after.cell, after.dead))) {
            continue;
        }
        const IntentId deathIntent = builder.addAnimation({
            .target = playerTarget(before, playerIndex),
            .use = AnimationUse::PlayerDeath,
            .completionUse = AnimationUse::PlayerDeadIdle,
            .fallbackUse = AnimationUse::PlayerDeadIdle,
        });
        if (after.drowned) {
            continue;
        }
        for (std::size_t enemyIndex = 0;
             enemyIndex < attackedPlayers.size();
             ++enemyIndex) {
            if (!attackIntents[enemyIndex] ||
                std::ranges::find(attackedPlayers[enemyIndex], playerIndex) ==
                    attackedPlayers[enemyIndex].end()) {
                continue;
            }
            if (builder.startAfterCatalogEvent(
                    deathIntent,
                    *attackIntents[enemyIndex])) {
                break;
            }
        }
    }

    ActionPresentationTimeline timeline = builder.build();
    // A cast without translation still needs a clock, also retained for undo.
    if (action.rotatedEmitters) {
        timeline.durationSeconds = std::max(timeline.durationSeconds, motionDuration);
    }
    if (puzzle) {
        appendControlTracks(timeline, action, *puzzle, elevators, buttonPulse, pistonChanges, pulsedButtons);
    }
    return timeline;
}

float GameplayPresentation::reverseDuration(
    const GameplaySession::Action& action) const
{
    return action.presentation.empty()
        ? std::max(action.durationSeconds, 0.0f)
        : action.presentation.durationSeconds;
}

void GameplayPresentation::scheduleFloorBreaks(
    const GameplaySession::Action& action, float elapsedSeconds)
{
    const auto& before = action.before.crumbledFloors;
    const auto& after = action.after.crumbledFloors;
    if (before == after) return;

    // Follow the departing unit's motion, including intermediate cells of
    // a long stride. A teleport touches only its starting and ending cells.
    const auto departureTime = [&](GridPosition3 cell) {
        const Vec3 feet = toVec3(cell) + Vec3 { 0, 0, 1 };
        // At normal push speed, the shards need a head start to visibly
        // separate before a follower falls through the vacated cell.
        const auto& motions = action.presentation.motions;
        const auto drop = std::ranges::find_if(motions, [&](const auto& track) {
            return track.from == feet && track.to.x == feet.x && track.to.y == feet.y &&
                track.to.z < feet.z;
        });
        for (const auto& track : motions) {
            if (track.target.kind == EntityKind::Elevator || track.target.kind == EntityKind::Minecart ||
                (track.teleport && track.from != feet)) continue;
            if (track.to.x == feet.x && track.to.y == feet.y && track.to.z <= feet.z) continue;
            const float distance = gridDistance(track.from, track.to);
            const float walked = gridDistance(track.from, feet);
            if (walked >= distance ||
                interpolateGridMotion(track.from, track.to, walked, 1.0f) != feet) continue;
            const float fraction = track.teleport ? 0.5f
                : std::min(1.0f, (walked + 0.55f) / distance);
            const float departure = track.startSeconds + track.durationSeconds * fraction;
            constexpr float shardSeparationSeconds = 0.15f;
            return drop == motions.end() ? departure :
                std::clamp(drop->startSeconds - shardSeparationSeconds, track.startSeconds, departure);
        }
        return action.durationSeconds * 0.5f;
    };
    const bool restoring = after.size() < before.size();
    const auto& broken = restoring ? before : after;
    const auto& previous = restoring ? after : before;
    for (GridPosition3 cell : broken) {
        if (std::ranges::binary_search(previous, gridOrder(cell), {}, gridOrder)) continue;
        // Undo may catch the same shards still falling. Bring them back
        // from their current pose before the returning unit reaches them.
        const float age = std::clamp(
            floorBreakAge(cell).value_or(floorBreakDuration), 0.0f, floorBreakDuration);
        std::erase_if(floorBreaks_, [cell](const auto& b) { return b.cell == cell; });
        if (restoring && !action.reversed) continue; // Restart restores at commit.
        const float departure = departureTime(cell);
        const float rate = restoring
            ? -age / std::max(0.001f, action.durationSeconds - departure)
            : 1.0f;
        floorBreaks_.push_back({
            .cell = cell,
            .age = restoring ? age + elapsedSeconds * rate : elapsedSeconds - departure,
            .untilCommit = action.durationSeconds - elapsedSeconds,
            .playbackRate = rate,
        });
    }
}

void GameplayPresentation::advanceWorldEffects(float dt)
{
    advanceWaterRipples(dt);
    advanceRockScratches(dt);
    for (auto& effect : floorBreaks_) {
        effect.age += effect.playbackRate * dt;
        effect.untilCommit -= dt;
    }
    // A long action still owns its pre-move world. Keep hiding a spent
    // tile until the broken cell has made it into the committed state.
    std::erase_if(floorBreaks_, [](const FloorBreak& effect) {
        return effect.untilCommit <= 0.00001f &&
            (effect.playbackRate <= 0.0f || effect.age >= floorBreakDuration);
    });
}

std::optional<float> GameplayPresentation::floorBreakAge(GridPosition3 cell) const
{
    const auto found = std::ranges::find(floorBreaks_, cell, &FloorBreak::cell);
    if (found == floorBreaks_.end()) return std::nullopt;
    return found->age;
}

void GameplayPresentation::beginAction(
    const GameplaySession::Action& action, const GameState& worldState,
    float elapsedSeconds)
{
    scheduleFloorBreaks(action, elapsedSeconds);
    // Structural sync - creating visuals for players a mirror just made, and
    // dropping ones undo removed - comes from the world, not from this action's
    // snapshot of it. The two are the same value today, because state does not
    // advance until an action completes; they stop being the same the moment a
    // second action is in flight, and then rebuilding from one action's `before`
    // would snap the other action's entities back to where they started.
    syncToGameState(worldState);
    reverseSourceStartSeconds_ = action.reversed
        ? action.presentation.durationSeconds
        : 0.0f;
    if (action.reversed) {
        // Rewinding takes back whatever the hero was about to show, and the
        // way it turned to shove with it.
        while (!stepBumps_.empty()) {
            endStepBump(stepBumps_.back().playerId);
        }
        for (PlayerVisual& player : players_) {
            player.shovedToward.reset();
        }
        stepBumpArmed_.clear();
        pendingBlockedSteps_.clear();
    } else {
        for (std::size_t index = 0; index < action.before.players.size(); ++index) {
            const EntityTarget target = playerTarget(action.before.players[index], index);
            const bool moves = std::ranges::any_of(action.presentation.motions,
                [&](const auto& track) { return track.target == target; });
            const auto animation = std::ranges::find(
                action.presentation.animations, target, &ActionAnimationTrack::target);
            const bool animates = animation != action.presentation.animations.end();
            // The action has the hero now, and its own animation with it.
            if (moves || animates) {
                endStepBump(target.id);
            }
            // And its facing: a hero the action moves, changes in any way
            // or gives something to do no longer stands turned to what it
            // last shoved at. One that only stands by goes on looking at
            // it, and an action keeps every hero standing with a track of
            // its own, so that is not what tells them apart.
            const bool acts = animates &&
                std::ranges::any_of(animation->segments, [](const auto& segment) {
                    return segment.use != AnimationUse::PlayerIdle &&
                        segment.use != AnimationUse::PlayerDeadIdle;
                });
            const auto afterIndex = matchingIndex<EntityKind::Player>(
                action.before.players, index, action.after.players);
            if (moves || acts || !afterIndex ||
                !(action.after.players[*afterIndex] == action.before.players[index])) {
                const auto visual = std::ranges::find_if(players_,
                    [&](const PlayerVisual& candidate) {
                        return candidate.motion.target == target;
                    });
                if (visual != players_.end()) {
                    visual->shovedToward.reset();
                }
            }
            if (!moves) {
                continue;
            }
            // A hero that goes somewhere may bump into what stops it next,
            // and is no longer about to bump into what stopped it last.
            if (std::ranges::find(stepBumpArmed_, target.id) == stepBumpArmed_.end()) {
                stepBumpArmed_.push_back(target.id);
            }
            std::erase_if(pendingBlockedSteps_, [&](const auto& report) {
                return report.player != invalidEntityId ? report.player == target.id
                    : report.controller == rules::playerControllerId(action.before, index);
            });
        }
    }
    for (std::size_t index = 0; index < movables_.size(); ++index) {
        if (!tileTypeIsRobot(worldState.movables[index].type)) continue;
        EntityVisual& visual = movables_[index];
        if (std::ranges::none_of(action.presentation.motions,
                [&](const auto& track) { return track.target == visual.target; })) continue;
        const auto* key = action.presentation.motions.data();
        // An allocator may reuse storage from an already completed action.
        std::erase_if(visual.robotDriveSamples,
            [&](const auto& sample) { return sample.timeline == key; });
        visual.robotDriveSamples.push_back({ key,
            robotSignedTravel(action, visual.target, reverseSourceStartSeconds_), false });
    }
    // Face only the control groups participating in this action. Authored
    // heroes have distinct controller ids, while mirror copies inherit their
    // source's id. That keeps a blocked mirror copy visually tied to the copy
    // that moved without rotating unrelated, inactive heroes.
    if (action.facingDirection) {
        std::vector<EntityId> movingControllers;
        const std::size_t playerCount = action.before.players.size();
        for (std::size_t index = 0; index < playerCount; ++index) {
            // A hero only carried by a platform did not walk anywhere.
            const GridPosition3 before = action.before.players[index].cell;
            const auto afterIndex = matchingIndex<EntityKind::Player>(
                action.before.players, index, action.after.players);
            if (!afterIndex) continue;
            const GridPosition3 after = action.after.players[*afterIndex].cell;
            const auto target = playerTarget(action.before.players[index], index);
            const auto track = std::ranges::find(
                action.presentation.animations, target, &ActionAnimationTrack::target);
            const bool stationaryPush = before == after &&
                track != action.presentation.animations.end() &&
                std::ranges::any_of(track->segments, [](const auto& segment) {
                    return segment.use == AnimationUse::PlayerPush;
                });
            if (!stationaryPush && (before == after ||
                rideOf(
                    platformMoves(action.before, action.after, 0.0f, nullptr),
                    before,
                    after) != nullptr)) {
                continue;
            }
            const EntityId controller =
                rules::playerControllerId(action.before, index);
            if (std::ranges::find(movingControllers, controller) ==
                movingControllers.end()) {
                movingControllers.push_back(controller);
            }
        }

        for (std::size_t index = 0;
             index < action.before.players.size();
             ++index) {
            if (std::ranges::find(
                    movingControllers,
                    rules::playerControllerId(action.before, index)) ==
                movingControllers.end()) {
                continue;
            }
            const EntityTarget target = playerTarget(
                action.before.players[index], index);
            const auto& before = action.before.players[index];
            const auto afterIndex = matchingIndex<EntityKind::Player>(
                action.before.players, index, action.after.players);
            if (before.character == CharacterType::Engineer &&
                (!afterIndex || before.cell == action.after.players[*afterIndex].cell)) {
                continue;
            }
            const auto visual = std::ranges::find_if(
                players_,
                [&](const PlayerVisual& candidate) {
                    return candidate.motion.target == target;
                });
            if (visual != players_.end()) {
                // Every hero of a controller that acts faces the way it
                // acts, the ones that stay where they are too.
                visual->facingQuarterTurns =
                    facingQuarterTurns(*action.facingDirection);
                visual->shovedToward.reset();
            }
        }
    }

    // Enemies are turned by rotators only until the board next changes: any
    // new action releases every held turn, so they go back to facing the
    // nearest hero. A forward action that turns an enemy then holds its new
    // turn. Undo never adds one; it just lets the enemy face the hero again.
    for (EnemyVisual& enemy : enemies_) {
        enemy.rotatorYawOffsetRadians = 0.0f;
    }
    if (!action.reversed) {
        const std::size_t turnedEnemyCount = action.before.enemies.size();
        for (std::size_t index = 0; index < turnedEnemyCount; ++index) {
            const auto afterIndex = matchingIndex<EntityKind::Enemy>(
                action.before.enemies, index, action.after.enemies);
            if (!afterIndex) continue;
            const int turns =
                ((static_cast<int>(action.after.enemies[*afterIndex].quarterTurns) -
                     static_cast<int>(
                         action.before.enemies[index].quarterTurns)) %
                        4 +
                    4) %
                4;
            if (turns == 0) {
                continue;
            }
            const EntityTarget target =
                enemyTarget(action.before.enemies[index], index);
            const auto visual = std::ranges::find_if(
                enemies_,
                [&](const EnemyVisual& candidate) {
                    return candidate.motion.target == target;
                });
            if (visual != enemies_.end()) {
                // 3 clockwise quarter turns read as one counter-clockwise.
                visual->rotatorYawOffsetRadians =
                    static_cast<float>(turns == 3 ? -1 : turns) * (pi * 0.5f);
            }
        }
    }

    // Heroes a rotator turns face their new direction from the start of the
    // action; the frame builder unwinds the turn until the action completes,
    // so the hero is seen turning rather than snapping.
    const std::size_t turnedPlayerCount = action.before.players.size();
    for (std::size_t index = 0; index < turnedPlayerCount; ++index) {
        const auto afterIndex = matchingIndex<EntityKind::Player>(
            action.before.players, index, action.after.players);
        if (!afterIndex) continue;
        const int delta =
            static_cast<int>(action.after.players[*afterIndex].quarterTurns) -
            static_cast<int>(action.before.players[index].quarterTurns);
        if (delta == 0) {
            continue;
        }
        const EntityTarget target = playerTarget(
            action.before.players[index], index);
        const auto visual = std::ranges::find_if(
            players_,
            [&](const PlayerVisual& candidate) {
                return candidate.motion.target == target;
            });
        if (visual != players_.end()) {
            visual->facingQuarterTurns = static_cast<uint32_t>(
                ((static_cast<int>(visual->facingQuarterTurns) + delta) % 4 +
                    4) % 4);
        }
    }
    for (std::size_t index = 0; index < action.before.players.size(); ++index) {
        const auto afterIndex = matchingIndex<EntityKind::Player>(
            action.before.players, index, action.after.players);
        if (!afterIndex) continue;
        const auto& after = action.after.players[*afterIndex];
        const auto& before = action.before.players[index];
        if ((!after.facing && !before.facing) || after == before) continue;
        const auto target = playerTarget(action.before.players[index], index);
        const auto visual = std::ranges::find_if(players_, [&](const auto& candidate) {
            return candidate.motion.target == target;
        });
        if (visual != players_.end()) {
            visual->facingQuarterTurns = facingQuarterTurns(rules::playerFacing(after));
        }
    }
}

void GameplayPresentation::seekAction(
    const GameplaySession::Action& action,
    float elapsedSeconds)
{
    if (action.presentation.empty()) {
        return;
    }
    const ActionPresentationTimeline& timeline = action.presentation;
    const float elapsed = std::max(elapsedSeconds, 0.0f);
    const float sourceTime = std::clamp(
        action.reversed
            ? reverseSourceStartSeconds_ - elapsed
            : elapsed,
        0.0f,
        timeline.durationSeconds);
    if (action.rotatedEmitters && timeline.durationSeconds > 0.0f) {
        const float t = std::clamp(elapsed / timeline.durationSeconds, 0.0f, 1.0f);
        const float progress = t * t * (3.0f - 2.0f * t);
        const auto sampleTurns = [&]<EntityKind kind>(const auto& before, const auto& after) {
            for (std::size_t index = 0; index < before.size(); ++index) {
                const auto next = matchingIndex<kind>(before, index, after);
                if (!next || before[index].quarterTurns == after[*next].quarterTurns) continue;
                const EntityTarget target { kind, resolvedEntityId(kind, before[index].id, index) };
                if (auto* visual = findMotionVisual(target)) {
                    const int delta = (after[*next].quarterTurns - before[index].quarterTurns + 4) % 4;
                    // A half turn must retrace the same arc on undo.
                    const int turns = delta == 3 ? -1 : delta == 2 && action.reversed ? -2 : delta;
                    visual->activatedTurn = { turns, progress };
                }
            }
        };
        sampleTurns.operator()<EntityKind::Movable>(action.before.movables, action.after.movables);
        sampleTurns.operator()<EntityKind::Player>(action.before.players, action.after.players);
    }
    for (EntityVisual& visual : movables_) {
        const auto sample = std::ranges::find(visual.robotDriveSamples,
            timeline.motions.data(), &EntityVisual::RobotDriveSample::timeline);
        if (sample == visual.robotDriveSamples.end()) continue;
        const float travel = robotSignedTravel(action, visual.target, sourceTime);
        visual.robotDriveTimeSeconds += travel - sample->signedTravel;
        sample->signedTravel = travel;
        sample->complete = elapsed >= timeline.durationSeconds;
    }
    for (std::size_t index = 0; index < timeline.controls.size(); ++index) {
        const ActionControlTrack& track = timeline.controls[index];
        std::size_t chosen = index;
        for (std::size_t other = 0; other < timeline.controls.size(); ++other) {
            const ActionControlTrack& candidate = timeline.controls[other];
            if (candidate.cell != track.cell) continue;
            const float current = timeline.controls[chosen].startSeconds;
            const bool candidateBegun = candidate.startSeconds <= sourceTime;
            const bool currentBegun = current <= sourceTime;
            if ((candidateBegun && (!currentBegun || candidate.startSeconds > current)) ||
                (!candidateBegun && !currentBegun && candidate.startSeconds < current)) {
                chosen = other;
            }
        }
        if (chosen != index) continue;
        const float progress = track.durationSeconds > 0.0f
            ? std::clamp((sourceTime - track.startSeconds) / track.durationSeconds, 0.0f, 1.0f)
            : (sourceTime >= track.startSeconds ? 1.0f : 0.0f);
        const float smooth = progress * progress * (3.0f - 2.0f * progress);
        const float activation = std::lerp(track.from, track.to, smooth);
        const auto visual = std::ranges::find(controls_, track.cell, &ControlVisual::cell);
        if (visual == controls_.end()) {
            controls_.push_back({ track.cell, activation });
        } else {
            visual->activation = activation;
        }
    }
    // Only the entities this action drives. Clearing every visual would be
    // fine while one action exists, but with two in flight whichever seeks last
    // would stop the other's entities dead every frame.
    //
    // Entities this action does not touch are not its business: either nothing
    // is moving them, or another action is, and that action clears and sets
    // them itself.
    for (const ActionMotionTrack& track : timeline.motions) {
        if (EntityVisual* visual = findMotionVisual(track.target)) {
            visual->moving = false;
        }
    }

    // One entity can own several motion tracks - a chained slide has one per
    // leg - and only the leg it is currently on may be applied.
    //
    // Applying all of them let the last one win, and a track whose leg has not
    // begun sets the entity to *that* leg's starting cell. So a block one tile
    // into a five-tile slide was drawn at the start of the final leg, which is
    // to say at its destination, for the entire slide. It then snapped back the
    // moment anything else re-synchronised it.
    const auto chosenTrackFor = [&](EntityTarget target) {
        std::size_t chosen = timeline.motions.size();
        for (std::size_t i = 0; i < timeline.motions.size(); ++i) {
            if (!(timeline.motions[i].target == target)) {
                continue;
            }
            if (chosen == timeline.motions.size()) {
                chosen = i;
                continue;
            }
            const float candidate = timeline.motions[i].startSeconds;
            const float current = timeline.motions[chosen].startSeconds;
            const bool candidateBegun = candidate <= sourceTime;
            const bool currentBegun = current <= sourceTime;
            // The latest leg that has begun; before any has, the earliest,
            // which is what holds the entity at the action's start pose.
            const bool isLatestBegun =
                candidateBegun && (!currentBegun || candidate > current);
            const bool isEarliestPending =
                !candidateBegun && !currentBegun && candidate < current;
            if (isLatestBegun || isEarliestPending) {
                chosen = i;
            }
        }
        return chosen;
    };

    for (std::size_t index = 0; index < timeline.motions.size(); ++index) {
        const ActionMotionTrack& track = timeline.motions[index];
        EntityVisual* visual = findMotionVisual(track.target);
        if (visual == nullptr) {
            continue;
        }
        if (chosenTrackFor(track.target) != index) {
            continue;
        }
        // Face along the physical leg on either side of a portal jump.
        // Ordinary continuous paths retain their control-group facing.
        if (track.target.kind == EntityKind::Player) {
            std::optional<Vec3> previousEnd;
            bool jumped = false;
            for (const auto& candidate : timeline.motions) {
                if (candidate.target != track.target) continue;
                jumped = jumped ||
                    (previousEnd &&
                     length(candidate.from - *previousEnd) > 0.001f);
                previousEnd = candidate.to;
            }
            if (jumped) {
                const auto player =
                    std::ranges::find_if(players_, [&](const auto& candidate) {
                        return candidate.motion.target == track.target;
                    });
                const Vec3 delta = track.to - track.from;
                if (player != players_.end() && std::abs(delta.x) > 0.001f) {
                    player->facingQuarterTurns = facingQuarterTurns(
                        delta.x > 0 ? MoveDirection::Right
                                    : MoveDirection::Left);
                } else if (
                    player != players_.end() && std::abs(delta.y) > 0.001f) {
                    player->facingQuarterTurns = facingQuarterTurns(
                        delta.y > 0 ? MoveDirection::Down : MoveDirection::Up);
                }
            }
        }
        const float end = track.startSeconds + track.durationSeconds;
        if (track.teleport) {
            const float jump = track.startSeconds + track.durationSeconds * 0.5f;
            setImmediatePosition(*visual, sourceTime < jump ? track.from : track.to);
            continue;
        }
        if (sourceTime < track.startSeconds ||
            (action.reversed && sourceTime <= track.startSeconds) ||
            track.durationSeconds <= 0.0f) {
            setImmediatePosition(*visual, track.from);
            continue;
        }
        if (sourceTime >= end) {
            setImmediatePosition(*visual, track.to);
            continue;
        }
        const float motionElapsed = sourceTime - track.startSeconds;
        const float distance = gridDistance(track.from, track.to);
        visual->animationStart = track.from;
        visual->animationEnd = track.to;
        visual->animationElapsed = motionElapsed;
        visual->animationDuration = track.durationSeconds;
        visual->arcHeight = track.arcHeight;
        visual->animationSecondsPerTile = distance > 0.0001f
            ? track.durationSeconds / distance
            : 0.0f;
        visual->renderPosition = interpolateGridMotion(
            track.from,
            track.to,
            motionElapsed,
            visual->animationSecondsPerTile);
        if (track.arcHeight > 0.0f && track.durationSeconds > 0.0f) {
            const float progress = std::clamp(motionElapsed / track.durationSeconds, 0.0f, 1.0f);
            visual->renderPosition = track.from + (track.to - track.from) * progress;
            visual->renderPosition.z += 4.0f * track.arcHeight * progress * (1.0f - progress);
        }
        visual->moving = distance > 0.0001f;
    }

    for (const ActionAnimationTrack& track : timeline.animations) {
        AnimatedActorVisual* visual = findAnimatedVisual(track.target);
        if (visual == nullptr) {
            continue;
        }
        selectAnimationSample(
            *visual,
            track.initialUse,
            track.initialClipTimeSeconds + sourceTime);
        visual->animationFallbackUse.reset();
        visual->animationLoops = true;
        visual->animationCrossfades = !action.reversed;
        visual->clipPlaybackRate = action.reversed ? -1.0f : 1.0f;

        for (const ActionAnimationSegment& segment : track.segments) {
            if (sourceTime < segment.startSeconds) {
                break;
            }
            const float end = segment.startSeconds + segment.durationSeconds;
            if (sourceTime < end) {
                selectAnimationSample(
                    *visual,
                    segment.use,
                    segment.clipStartSeconds +
                        sourceTime - segment.startSeconds);
                visual->animationFallbackUse = segment.fallbackUse;
                visual->animationLoops = segment.loops;
                continue;
            }
            // Commit the sampled phase even though the completion pose uses a
            // different clip. The next action can then continue this loop
            // instead of borrowing the idle clock and restarting at zero.
            visual->setClipTimeFor(
                segment.use,
                segment.clipStartSeconds + segment.durationSeconds);
            selectAnimationSample(
                *visual,
                segment.completionUse,
                sourceTime - end);
            visual->animationFallbackUse.reset();
            visual->animationLoops = true;
        }
    }
}

void GameplayPresentation::finishAction(const GameState& state)
{
    for (auto& visual : movables_) {
        std::erase_if(visual.robotDriveSamples,
            [](const auto& sample) { return sample.complete; });
    }
    syncToGameState(state);
    controls_.clear();
    reverseSourceStartSeconds_ = 0.0f;
}

std::optional<float> GameplayPresentation::controlActivation(GridPosition3 cell) const
{
    const auto visual = std::ranges::find(controls_, cell, &ControlVisual::cell);
    return visual == controls_.end() ? std::nullopt
                                    : std::optional<float>(visual->activation);
}

void GameplayPresentation::syncToGameState(const GameState& state)
{
    std::vector<PlayerVisual> oldPlayers = std::move(players_);
    players_.clear();
    players_.reserve(state.players.size());
    for (std::size_t index = 0; index < state.players.size(); ++index) {
        const GameState::Player& player = state.players[index];
        const EntityTarget target = playerTarget(player, index);
        auto existing = std::ranges::find_if(
            oldPlayers,
            [&](const PlayerVisual& candidate) {
                return candidate.motion.target == target;
            });
        PlayerVisual visual;
        if (existing != oldPlayers.end()) {
            visual = *existing;
        } else {
            visual.facingQuarterTurns = player.facing ? facingQuarterTurns(*player.facing)
                : oldPlayers.empty() || players_.empty()
                ? (facingQuarterTurns(MoveDirection::Down) + player.quarterTurns) % 4
                : players_.front().facingQuarterTurns;
        }
        visual.motion.target = target;
        visual.motion.activatedTurn = {};
        setImmediatePosition(
            visual.motion,
            playerRenderTarget(player.cell, player.drowned, diedInVoid(state, player.cell, player.dead)));
        setRestAnimation(visual, playerRestAnimation(player));
        players_.push_back(visual);
    }

    std::vector<EntityVisual> oldMovables = std::move(movables_);
    movables_.clear();
    movables_.reserve(state.movables.size());
    for (std::size_t index = 0; index < state.movables.size(); ++index) {
        const GameState::Movable& movable = state.movables[index];
        const EntityTarget target = movableTarget(movable, index);
        auto existing = std::ranges::find(
            oldMovables,
            target,
            &EntityVisual::target);
        EntityVisual visual;
        if (existing != oldMovables.end()) {
            visual = *existing;
        }
        visual.target = target;
        visual.activatedTurn = {};
        setImmediatePosition(
            visual,
            movableRenderTarget(movable.cell, movable.fallen, diedInVoid(state, movable.cell, movable.dead)));
        movables_.push_back(visual);
    }

    std::vector<EnemyVisual> oldEnemies = std::move(enemies_);
    enemies_.clear();
    enemies_.reserve(state.enemies.size());
    for (std::size_t index = 0; index < state.enemies.size(); ++index) {
        const GameState::Enemy& enemy = state.enemies[index];
        const EntityTarget target = enemyTarget(enemy, index);
        auto existing = std::ranges::find_if(
            oldEnemies,
            [&](const EnemyVisual& candidate) {
                return candidate.motion.target == target;
            });
        EnemyVisual visual;
        if (existing != oldEnemies.end()) {
            visual = *existing;
        } else {
            visual.rotatorYawOffsetRadians = static_cast<float>(enemy.quarterTurns) *
                1.57079632679489661923f;
        }
        visual.motion.target = target;
        setImmediatePosition(
            visual.motion,
            movableRenderTarget(enemy.cell, enemy.fallen, diedInVoid(state, enemy.cell, enemy.dead)));
        setRestAnimation(visual, AnimationUse::EnemyIdle);
        enemies_.push_back(visual);
    }

    elevators_.resize(state.elevators.size());
    for (std::size_t index = 0; index < state.elevators.size(); ++index) {
        elevators_[index].target = elevatorTarget(index);
        setImmediatePosition(
            elevators_[index], toVec3(state.elevators[index].cell));
    }
    minecarts_.resize(state.minecarts.size());
    for (std::size_t index = 0; index < state.minecarts.size(); ++index) {
        minecarts_[index].target = minecartTarget(index);
        setImmediatePosition(
            minecarts_[index], toVec3(state.minecarts[index].cell));
    }
    // Every hero was just put at rest. One in the middle of a shove is not.
    applyStepBumpAnimations();
}

std::vector<GameplaySoundCue> GameplayPresentation::buildActionSoundCues(
    const Puzzle& puzzle,
    const GameplaySession::Action& action,
    const std::vector<GameState>& legs,
    const std::vector<plans::PlannedAction::PortalCue>& portals,
    float mechanicalDurationSeconds,
    float activationStepSeconds,
    std::span<const plans::TurretShotCue> shots,
    std::span<const plans::PlannedAction::PistonCue> pistonChanges,
    std::span<const GridPosition3> pulsedButtons) const
{
    std::vector<GameplaySoundCue> cues;
    if (action.reversed) {
        return cues;
    }
    // Gate sounds start with the corresponding fade, including a press and
    // release in different phases of the same step.
    for (const auto& track : action.presentation.controls) {
        if (!puzzle.gateAt(track.cell)) continue;
        cues.push_back({
            .sound = track.to > track.from ? GameplaySound::GateOpen : GameplaySound::GateClose,
            .triggerSeconds = track.startSeconds,
            .source = { .position = toVec3(track.cell), .material = SoundMaterial::Metal },
        });
    }
    const std::size_t legCount = std::max<std::size_t>(legs.size(), 1);
    const auto durations = plans::legDurations(
        &puzzle, action.before, legs, mechanicalDurationSeconds);
    const auto legEnds = physicalActionLegEnds(
        puzzle, action, legs, mechanicalDurationSeconds, activationStepSeconds, pistonChanges);
    float legStart = 0.0f;
    for (std::size_t leg = 0; leg < legCount; ++leg) {
        const GameState& before = leg == 0 ? action.before : legs[leg - 1];
        const GameState& after = legs.empty() ? action.after : legs[leg];
        const float stepSeconds = durations[leg];
        const auto moves = platformMoves(before, after, stepSeconds, &puzzle, activationStepSeconds);
        const float legEnd = legEnds[leg];
        // Rules resolve boarding and platform travel together. Recover the
        // boarding pose so a plate can press, start its elevator, and release
        // when the rider leaves it, all within the same world-step leg.
        const GameState settled = boardingState(before, after, moves);
        auto pressureCells = puzzle.pressurePlates();
        pressureCells.insert(pressureCells.end(), puzzle.gemReceivers().begin(),
            puzzle.gemReceivers().end());
        const auto plateEdges = [&](const GameState& from, const GameState& to, float time) {
            for (const auto plate : pressureCells) {
                const TileType tile = puzzle.plateAt(plate).value_or(TileType::Air);
                if (tileTypeIsButton(tile) || tileTypeIsLever(tile)) {
                    continue;
                }
                const bool wasPressed = rules::isPressurePlateActive(puzzle, from, plate);
                const bool pressed = rules::isPressurePlateActive(puzzle, to, plate);
                if (wasPressed != pressed) {
                    cues.push_back({
                        .sound = pressed ? GameplaySound::PressurePlatePress
                                         : GameplaySound::PressurePlateRelease,
                        .triggerSeconds = time,
                        .source = { .position = toVec3(plate), .material = SoundMaterial::Metal },
                    });
                }
            }
        };
        plateEdges(before, settled, legStart + stepSeconds);
        plateEdges(settled, after, legStart + stepSeconds + platformExtraSeconds(moves));
        // Activation plans have no legs. Each pulse is a fresh press, even
        // when consecutive Activate actions leave activeButtons identical.
        const bool pulse = legs.empty() && !pulsedButtons.empty();
        GameState engagementBefore = before;
        GameState energized = settled;
        if (pulse) {
            engagementBefore.activeButtons.clear();
            energized.activeButtons.assign(pulsedButtons.begin(), pulsedButtons.end());
            for (const auto button : pulsedButtons) {
                cues.push_back({
                    .sound = GameplaySound::ButtonPress,
                    .triggerSeconds = legStart,
                    .source = { .position = toVec3(button),
                        .material = SoundMaterial::Metal },
                });
            }
        }
        for (const auto& rotator : puzzle.rotators()) {
            if (!rules::isRotatorEngaged(puzzle, engagementBefore, rotator) &&
                rules::isRotatorEngaged(puzzle, energized, rotator) &&
                rules::isPressurePlateActive(puzzle, energized, rotator.cell)) {
                cues.push_back({
                    .sound = GameplaySound::RotatorTurn,
                    .triggerSeconds = legStart + stepSeconds,
                    .source = { .position = toVec3(rotator.cell), .material = SoundMaterial::Metal },
                });
            }
        }
        legStart = legEnd;
    }

    const auto& motions = action.presentation.motions;
    for (std::size_t index = 0; index < motions.size(); ++index) {
        const auto& motion = motions[index];
        if (motion.target.kind == EntityKind::Minecart) {
            const GridPosition3 destination {
                static_cast<int>(std::lround(motion.to.x)),
                static_cast<int>(std::lround(motion.to.y)),
                static_cast<int>(std::lround(motion.to.z)),
            };
            if (puzzle.tileAt(destination.x, destination.y, destination.z) == TileType::MinecartGate &&
                length(motion.to - motion.from) > 0.001f) {
                // Match MinecartGateVisuals: opening begins when the cart
                // reaches 0.95 tiles from the barrier on its incoming segment.
                cues.push_back({
                    .sound = GameplaySound::MinecartGateOpen,
                    .triggerSeconds = motion.startSeconds + motion.durationSeconds * 0.05f,
                    .source = { .position = toVec3(destination), .entity = motion.target,
                        .material = SoundMaterial::Metal },
                });
            }
        }
        if (portals.empty()) {
            continue;
        }
        const ActionMotionTrack* previous = nullptr;
        for (std::size_t prior = 0; prior < index; ++prior) {
            if (motions[prior].target == motion.target) {
                previous = &motions[prior];
            }
        }
        if (previous == nullptr) {
            continue;
        }
        for (const auto& portal : portals) {
            if (portal.transit.target != motion.target) {
                continue;
            }
            const auto entry = rules::directionOffset(portal.transit.entryDirection);
            const auto exit = portalEdgeOffset(*puzzle.plateAt(portal.transit.exit));
            const auto mouth = toVec3(portal.transit.entrance) +
                Vec3 { static_cast<float>(entry.x) * 0.5f,
                       static_cast<float>(entry.y) * 0.5f, 0.0f };
            const auto emerged = toVec3(portal.transit.exit) +
                Vec3 { static_cast<float>(exit.x) * 0.5f,
                       static_cast<float>(exit.y) * 0.5f, 0.0f };
            if (length(previous->to - mouth) < 0.001f &&
                length(motion.from - emerged) < 0.001f) {
                cues.push_back({
                    .sound = GameplaySound::PortalTravel,
                    .triggerSeconds = motion.startSeconds,
                    .source = { .position = toVec3(portal.transit.exit),
                        .entity = portal.transit.target, .material = SoundMaterial::Unknown },
                });
                break;
            }
        }
    }
    appendPhysicalSoundCues(cues, puzzle, action, legs,
        mechanicalDurationSeconds, activationStepSeconds, pistonChanges);
    appendCombatSoundCues(cues, puzzle, action, animationCatalog_, shots, legEnds, legs);
    appendHeroSoundCues(cues, puzzle, action, legs);
    appendMechanismSoundCues(cues, puzzle, action, legs,
        mechanicalDurationSeconds, activationStepSeconds, pistonChanges);
    std::ranges::stable_sort(cues, {}, &GameplaySoundCue::triggerSeconds);
    return cues;
}

std::vector<GameplayFeedbackCue> GameplayPresentation::buildActionFeedbackCues(
    const Puzzle& puzzle,
    const GameplaySession::Action& action) const
{
    if (!config::actionFeedbackEnabled || action.reversed) return {};
    auto cues = physicalFeedbackCues(puzzle, action);
    for (const auto cell : action.after.collectedPowerups) {
        if (std::ranges::find(action.before.collectedPowerups, cell) !=
            action.before.collectedPowerups.end()) continue;
        cues.push_back({ .kind = GameplayFeedback::Teleport,
            .position = toVec3(cell) + Vec3 { 0.5f, 0.5f, 0.10f },
            .triggerSeconds = action.durationSeconds,
            .color = { 1.0f, 0.75f, 0.16f } });
    }
    for (std::size_t index = 0; index < action.before.players.size(); ++index) {
        if (const auto broken = plans::stoneBrokenByPlayer(puzzle, action, index)) {
            const auto& stone = action.before.movables[*broken];
            const EntityTarget target { EntityKind::Movable,
                resolvedEntityId(EntityKind::Movable, stone.id, *broken) };
            if (std::ranges::any_of(cues, [&](const auto& cue) {
                    return cue.kind == GameplayFeedback::StoneBreak && cue.entity == target;
                })) continue;
            cues.push_back({ .kind = GameplayFeedback::StoneBreak,
                .position = toVec3(stone.cell) + Vec3 { 0.5f, 0.5f, 0.0f },
                .triggerSeconds = plans::stoneBreakContactSeconds(action, index, stone.cell),
                .entity = target,
                .color = config::beamLightColor(BeamColor::Yellow) });
        }
    }
    for (const auto& motion : action.presentation.motions) {
        if (!motion.teleport) continue;
        const float jump = motion.startSeconds + motion.durationSeconds * 0.5f;
        for (const Vec3 endpoint : { motion.from, motion.to }) {
            cues.push_back({ .kind = GameplayFeedback::Teleport,
                .position = endpoint + Vec3 { 0.5f, 0.5f, 0.0f },
                .triggerSeconds = jump,
                .entity = motion.target,
                .color = config::beamLightColor(motion.teleportBeam.value_or(BeamColor::Orange)) });
        }
    }
    std::ranges::stable_sort(cues, {}, &GameplayFeedbackCue::triggerSeconds);
    return cues;
}

float GameplayPresentation::conveyorBeltScrollOffset(
    float stepDurationSeconds) const
{
    if (stepDurationSeconds <= 0.0f) {
        return 0.0f;
    }
    // Taken from the unwrapped clock, so the belt neither loses precision in a
    // long session nor jumps when the float clock wraps.
    return static_cast<float>(std::fmod(
        worldAnimationTimeSeconds_ / static_cast<double>(stepDurationSeconds),
        1.0));
}

float GameplayPresentation::wrappedClockSeconds(double clockSeconds)
{
    return static_cast<float>(std::fmod(clockSeconds, clockWrapSeconds));
}

void GameplayPresentation::setImmediatePosition(
    EntityVisual& visual,
    Vec3 target)
{
    visual.renderPosition = target;
    visual.animationStart = target;
    visual.animationEnd = target;
    visual.animationElapsed = 0.0f;
    visual.animationDuration = 0.0f;
    visual.animationSecondsPerTile = 0.0f;
    visual.arcHeight = 0.0f;
    visual.moving = false;
}

GameplayPresentation::EntityVisual* GameplayPresentation::findMotionVisual(
    EntityTarget target)
{
    if (target.kind == EntityKind::Player) {
        const auto found = std::ranges::find_if(
            players_,
            [&](const PlayerVisual& candidate) {
                return candidate.motion.target == target;
            });
        return found == players_.end() ? nullptr : &found->motion;
    }
    if (target.kind == EntityKind::Movable) {
        const auto found = std::ranges::find(
            movables_, target, &EntityVisual::target);
        return found == movables_.end() ? nullptr : &*found;
    }
    if (target.kind == EntityKind::Elevator) {
        const auto found = std::ranges::find(
            elevators_, target, &EntityVisual::target);
        return found == elevators_.end() ? nullptr : &*found;
    }
    if (target.kind == EntityKind::Minecart) {
        const auto found = std::ranges::find(
            minecarts_, target, &EntityVisual::target);
        return found == minecarts_.end() ? nullptr : &*found;
    }
    const auto found = std::ranges::find_if(
        enemies_,
        [&](const EnemyVisual& candidate) {
            return candidate.motion.target == target;
        });
    return found == enemies_.end() ? nullptr : &found->motion;
}

GameplayPresentation::AnimatedActorVisual*
GameplayPresentation::findAnimatedVisual(EntityTarget target)
{
    if (target.kind == EntityKind::Player) {
        const auto found = std::ranges::find_if(
            players_,
            [&](const PlayerVisual& candidate) {
                return candidate.motion.target == target;
            });
        return found == players_.end() ? nullptr : &*found;
    }
    if (target.kind == EntityKind::Enemy) {
        const auto found = std::ranges::find_if(
            enemies_,
            [&](const EnemyVisual& candidate) {
                return candidate.motion.target == target;
            });
        return found == enemies_.end() ? nullptr : &*found;
    }
    return nullptr;
}

} // namespace sokoban
