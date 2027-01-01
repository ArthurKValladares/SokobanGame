#pragma once

#include "engine/ActionPresentation.hpp"
#include "engine/GameplayConfig.hpp"
#include "engine/Puzzle.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"

#include <optional>
#include <span>
#include <vector>

namespace sokoban {

// Everything one action will do, decided in full before it starts.
//
// Deciding and executing are separate on purpose. A plan is produced by a pure
// function of the world at the instant the action begins, so its outcome cannot
// drift afterwards; `GameplaySession` owns timing, history and bookkeeping, and
// does not decide outcomes. That split lets the concurrent scheduler ask
// "what would this do?" without doing it.
//
// `before` and `after` are whole states because `GameplayPresentation` animates
// by pairing entities between them. What completion actually commits is the
// `StateDelta` between the two; it is deliberately not stored here, because
// this type is persisted inside `GameplaySession::Snapshot` in save files and
// a per-action delta would bloat every save for no gain.
struct ActionPlan {
    GameState before;
    GameState after;
    float durationSeconds = config::stepDurationSeconds;
    bool playerPushing = false;
    bool playerPulling = false;
    // The hero ran, so its feet go faster as well.
    bool playerRunning = false;
    // Animate the Rotator cast and its undo separately from portal turns.
    bool rotatedEmitters = false;
    bool reversed = false;
    int playerMoveCountBefore = 0;
    int playerMoveCountAfter = 0;
    std::optional<MoveDirection> facingDirection;
    ActionPresentationTimeline presentation;

    bool operator==(const ActionPlan&) const = default;
};

// Pure planning. Nothing here reads or writes session state; every function is
// a deterministic function of its arguments, in the same spirit as `rules::`.
//
// Move counts are left at zero: only the session knows the running total, so it
// fills those in. Everything else about the action is settled here.
namespace plans {

// Derive Yellow's successful stationary break from the two boards, by the
// light on the hero or on a unit it pushed in vain. This keeps presentation
// and sound independent of persisted action metadata.
// `direction` is the step's input. An undone action breaks nothing.
[[nodiscard]] std::optional<std::size_t> stoneBrokenByPlayer(
    const Puzzle& puzzle, const GameState& before, const GameState& after,
    std::optional<MoveDirection> direction, std::size_t playerIndex);
[[nodiscard]] std::optional<std::size_t> stoneBrokenByPlayer(
    const Puzzle& puzzle, const ActionPlan& action, std::size_t playerIndex);
[[nodiscard]] float stoneBreakContactSeconds(
    const ActionPlan& action, std::size_t playerIndex, GridPosition3 stoneCell);
// Red's gate unlock is a stationary input action, independent of plate
// changes that happen to open other gates during the same action.
[[nodiscard]] std::optional<GridPosition3> redGateUnlockedByPlayer(
    const Puzzle& puzzle, const GameState& before, const GameState& after,
    std::optional<MoveDirection> direction, std::size_t playerIndex);
[[nodiscard]] std::optional<GridPosition3> redGateUnlockedByPlayer(
    const Puzzle& puzzle, const ActionPlan& action, std::size_t playerIndex);

// Whether this step skips a stone over water, at either end of it.
[[nodiscard]] bool stoneSkipsWater(const Puzzle& puzzle,
    const GameState::Movable& before, const GameState::Movable& after);

// Relative time for one resolved leg. Rock-driven lily pads take twice the
// normal tile time; free water skips take half. Ordinary pushes keep their pace.
[[nodiscard]] float stepDurationWeight(
    const Puzzle* puzzle, const GameState& before, const GameState& after);

// Recover variable leg times from the plan's authoritative mechanical total.
[[nodiscard]] std::vector<float> legDurations(
    const Puzzle* puzzle, const GameState& before,
    std::span<const GameState> legs, float totalSeconds);

// A plan together with the intermediate states it passes through.
//
// The legs exist so the presentation can animate a chain tile by tile instead
// of interpolating once from start to finish. They are a planning artifact and
// are deliberately not part of `ActionPlan`: actions are persisted inside save
// files, and a restored action already carries the built timeline, so it has no
// use for them.
struct TurretShotCue {
    rules::TurretShot shot;
    // Zero-based world-step leg that caused the shot.
    std::size_t legIndex = 0;
    // Presentation-only delivery state. A movement-triggered shot is held
    // until its leg has visibly landed; an ambient volley can fire as soon as
    // its action starts. Cues are transient and never enter save history.
    bool emitted = false;

    bool operator==(const TurretShotCue&) const = default;
};

struct PlannedAction {
    ActionPlan action;
    // One state per world step. `legs.back()` is always `action.after`, and the
    // state before `legs[i]` is `legs[i - 1]`, or `action.before` when i is 0.
    std::vector<GameState> legs;
    // The first leg is a lift that comes to the hero who called it. The hero
    // waits for it and walks in the next one, so it takes no part of a step.
    bool liftComesFirst = false;
    // Transient presentation cues, just like legs: undo and save replay must
    // never fire a weapon merely because an old action is being reconstructed.
    std::vector<TurretShotCue> turretShots;
    struct PortalCue {
        rules::PortalTransit transit;
        std::size_t legIndex = 0;
        bool operator==(const PortalCue&) const = default;
    };
    std::vector<PortalCue> portalTransits;
    std::vector<rules::CrystalChange> crystalChanges;
    struct PistonCue {
        rules::PistonChange change;
        std::size_t legIndex = 0;
        bool operator==(const PistonCue&) const = default;
    };
    // Every actual device edge, including cycles absent from endpoint states.
    // The resolved control tracks, rather than these planning cues, are saved.
    std::vector<PistonCue> pistonChanges;
    struct LightCue {
        rules::LightMove move;
        std::size_t legIndex = 0;
        bool operator==(const LightCue&) const = default;
    };
    std::vector<LightCue> lightMoves;
    // Buttons an activation pulsed. They are off again by the time it ends.
    std::vector<GridPosition3> pulsedButtons;
    // Latched across all rule steps, including intermediate press/release
    // activity that is absent from the action's endpoints.
    bool pressurePlateActivityChanged = false;

    bool operator==(const PlannedAction&) const = default;
};

// Whether a skipping stone or a leaf it drives sets the pace of any leg. A
// slower companion may determine a leg's shared clock while a free stone still
// moves ahead at skipping speed, so the leg's own duration cannot tell.
[[nodiscard]] bool movesOnWater(const Puzzle& puzzle, const PlannedAction& planned);

// How many world steps a single action may chain through before planning gives
// up. Slides travel in straight lines and are bounded by the board, so this is
// a guard against an unforeseen cycle rather than an expected limit.
inline constexpr int maxChainedSteps = 512;

// What any of these plans sends over an edge stays in the air: `planFalls` takes
// it down from there.
//
// Every living player controlled by `controller` takes one input-driven step,
// together with everything that step drags in: a block they push, an enemy
// that block shoves, or a player the enemy kills. Authored heroes have distinct
// controller ids; mirror copies inherit their source controller and move as a
// group.
//
// One step, deliberately. The slide a push sets off is planned separately, so
// that the player is released after their own tile instead of being held for
// the length of the slide. The slide is still settled at the moment of the
// push - both plans are made from the same instant - which is what the
// guarantee actually requires. There is no separate `planPush`: whether a move
// turns out to be a push is for the rules to decide, not the caller.
[[nodiscard]] std::optional<PlannedAction> planPlayerStep(
    const Puzzle& puzzle,
    const GameState& state,
    MoveDirection input,
    const rules::StepRates& rates,
    float stepDurationSeconds,
    EntityId controller = invalidEntityId);

// Everything that has nothing under it, one layer further down, except the units
// in `staying`: those are still on their way somewhere. A fall is planned a layer
// at a time so that heroes can act while something comes down.
[[nodiscard]] std::optional<PlannedAction> planFalls(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> staying,
    float secondsPerLayer);

// The selected entities' slides, resolved to their ends as one action, plus
// whatever they run into on the way. Nothing that happens while they travel can
// change where they stop. `stepDurationSeconds` is per world step, so the total
// duration is that times the number of legs. No plan when nothing would change.
//
// They must be planned together rather than one plan each. Two entities sliding
// from the same instant are outside each other's scope, so each treats the
// other as scenery standing where it started - and both plans then agree that a
// cell neither will be occupying is blocked, while a third cell both cross at
// the same step looks free to each of them. Planning them in one scope hands
// the arbitration back to `MicroStepResolver`, which is the only thing that
// knows how to resolve simultaneous intents.
//
// Here and below, `singer` is the hero being played: only its bards move things
// with their song. See `rules::StepScope::singer`.
[[nodiscard]] std::optional<PlannedAction> planSlides(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> sliders,
    const rules::StepRates& rates,
    float stepDurationSeconds,
    std::optional<EntityId> singer = std::nullopt);

// The selected belt riders and floating stream platforms, one step, as one action.
//
// Never chained: belt motion is ambient and does not terminate, so a chained
// ride would be an action that never ends. Re-planning each step also keeps a
// rider's claims one cell and one interval long, without which the area around
// any belt would be permanently unusable and two riders could not follow each
// other down the same belt.
//
// Together for the same reason slides are, and for one more: riders following
// each other down the same belt only work if they move in one scope. Planned
// separately, the follower sees the leader as scenery in the cell it is about
// to leave and refuses to move, and a queue on a belt would never advance.
[[nodiscard]] std::optional<PlannedAction> planConveyorRides(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> riders,
    const rules::StepRates& rates,
    float stepDurationSeconds,
    std::optional<EntityId> singer = std::nullopt);

// Resolves one fight between `units` (see rules::unitsAtStandoff), none of
// which moves. This is an ambient action so it gets ordinary presentation,
// history, save replay, and undo behavior.
[[nodiscard]] std::optional<PlannedAction> planStandoff(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> units,
    const rules::StepRates& rates,
    float stepDurationSeconds);

// One motor step for the selected robots, including pushed units and riders.
// A patrol never settles, so release its claims after every tile or reversal.
// Its travel duration is independent of the hero's world-step duration.
[[nodiscard]] std::optional<PlannedAction> planRobotPatrols(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> robots,
    const rules::StepRates& rates,
    float secondsPerTile,
    std::optional<EntityId> singer = std::nullopt);

[[nodiscard]] std::vector<EntityId> patrollingRobots(const GameState& state);

[[nodiscard]] constexpr bool isPatrollingRobot(const GameState::Movable& movable)
{
    return tileTypeIsRobot(movable.type) && !movable.fallen && !movable.dead && !movable.sliding;
}

// Whether any of them satisfies `accepts`, without collecting them.
template <class Accepts>
[[nodiscard]] bool anyPatrollingRobot(const GameState& state, Accepts accepts)
{
    for (std::size_t i = 0; i < state.movables.size(); ++i) {
        const auto& movable = state.movables[i];
        if (isPatrollingRobot(movable) &&
            accepts(resolvedEntityId(EntityKind::Movable, movable.id, i))) {
            return true;
        }
    }
    return false;
}

// Entities carrying slide momentum, and entities standing on a belt. What the
// session needs in order to know which motion actions to plan; the split
// between them matters because only the first may be chained.
[[nodiscard]] std::vector<EntityId> slidingEntities(const GameState& state);
[[nodiscard]] std::vector<EntityId> conveyorRiders(
    const Puzzle& puzzle, const GameState& state);
// The stream-driven subset, excluding entities driven by a belt at their cell.
[[nodiscard]] std::vector<EntityId> waterStreamRiders(
    const Puzzle& puzzle, const GameState& state);

// Whether any entity is still carrying slide momentum, which is what decides
// whether a chain keeps going. Distinct from `rules::hasPendingMotion`, which
// also reports conveyor riders.
[[nodiscard]] bool anySlideMomentum(const GameState& state);

// Activate, including any simultaneous powerups. The caller also uses the
// validated preview for its per-entity reflection destinations.
[[nodiscard]] ActionPlan fromMirrorPreview(
    const GameState& before,
    const rules::MirrorActivationPreview& preview,
    float stepDurationSeconds = config::stepDurationSeconds);

// Back to the puzzle's opening state. No plan when a player is dead, or when
// the state is already the initial one.
[[nodiscard]] std::optional<ActionPlan> restart(
    const Puzzle& puzzle,
    const GameState& state,
    float durationSeconds);

// The same action run backwards. Undo is the ordinary execution path applied to
// an inverted plan rather than a special case.
[[nodiscard]] ActionPlan inverted(const ActionPlan& plan);

// Whether any player changed cell, including players added or removed by a
// mirror activation.
[[nodiscard]] bool anyPlayerMoved(
    const GameState& before, const GameState& after);

// The direction the first player that moved travelled in. Used to face the
// character during steps the player did not directly drive.
[[nodiscard]] std::optional<MoveDirection> firstPlayerMovementDirection(
    const GameState& before, const GameState& after);

} // namespace plans

} // namespace sokoban
