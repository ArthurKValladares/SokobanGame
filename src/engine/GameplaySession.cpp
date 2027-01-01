#include "engine/GameplaySession.hpp"
#include "engine/ActionLegs.hpp"
#include "engine/Lookup.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/TileTypes.hpp"

#include "engine/Beams.hpp"
#include "engine/PresentationTransactionBuilder.hpp"
#include "engine/Reservation.hpp"
#include "engine/StateDelta.hpp"
#include "engine/StateUnits.hpp"

#include <variant>

#include <algorithm>
#include <array>
#include <ranges>
#include <utility>

namespace sokoban {
namespace {

// What an action with endpoints but no rule events of its own, an undo or a
// restart, changes beyond the cells its units cross: the plates it presses
// or releases and the beams it moves, cuts or frees.
bool worldSignalsChanged(
    const Puzzle& puzzle, const GameState& before, const GameState& after)
{
    return before.pistons != after.pistons ||
        rules::pressurePlateActivityChanged(puzzle, before, after) ||
        rules::beamsChanged(puzzle, before, after);
}

// Every piston moving on the action's one leg.
std::vector<plans::PlannedAction::PistonCue> firstLegPistonCues(
    const std::vector<rules::PistonChange>& changes)
{
    std::vector<plans::PlannedAction::PistonCue> cues;
    cues.reserve(changes.size());
    for (const auto& change : changes) cues.push_back({ .change = change, .legIndex = 0 });
    return cues;
}

std::vector<plans::PlannedAction::LightCue> firstLegLightCues(
    const std::vector<rules::LightMove>& moves)
{
    std::vector<plans::PlannedAction::LightCue> cues;
    cues.reserve(moves.size());
    for (const auto& move : moves) cues.push_back({ .move = move, .legIndex = 0 });
    return cues;
}

std::vector<plans::TurretShotCue> firstLegShotCues(std::vector<rules::TurretShot> shots)
{
    std::vector<plans::TurretShotCue> cues;
    cues.reserve(shots.size());
    for (auto& shot : shots) cues.push_back({ .shot = std::move(shot), .legIndex = 0 });
    return cues;
}

EntityId checkpointController(const GameState& state, EntityId selected)
{
    if (state.players.empty()) return invalidEntityId;
    EntityId fallback = rules::playerControllerId(state, 0);
    bool foundLiving = false;
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        const EntityId controller = rules::playerControllerId(state, i);
        if (controller == selected) return selected;
        if (!foundLiving && !state.players[i].dead) {
            fallback = controller;
            foundLiving = true;
        }
    }
    return fallback;
}

// Whether `cells` are all among the puzzle's records, in the puzzle's order.
template <typename Record, typename Allowed>
bool inAuthoredOrder(const std::vector<GridPosition3>& cells,
    const std::vector<Record>& records, Allowed allowed)
{
    auto next = records.begin();
    for (const GridPosition3 cell : cells) {
        next = std::find_if(next, records.end(),
            [&](const Record& record) { return record.cell == cell; });
        if (next == records.end() || !allowed(*next)) return false;
        ++next;
    }
    return true;
}

bool validPersistentCells(const Puzzle& puzzle, const GameState& state)
{
    if (state.pistons.size() != puzzle.pistons().size()) return false;
    GridPosition3 previous { 0, 0, -1 };
    for (const GridPosition3 cell : state.crumbledFloors) {
        if (!puzzle.inBounds(cell) || gridOrder(cell) <= gridOrder(previous) ||
            puzzle.authoredTileAt(cell) != TileType::CrumblingFloor) {
            return false;
        }
        previous = cell;
    }
    return inAuthoredOrder(state.unlockedGates, puzzle.gates(), rules::redBeamCanUnlockGate) &&
        inAuthoredOrder(state.collectedPowerups, puzzle.powerups(),
            [](const Puzzle::Powerup&) { return true; });
}

bool countsAsPlayerMove(const GameState& before, const GameState& after)
{
    return plans::anyPlayerMoved(before, after) ||
        before.enemies.size() != after.enemies.size();
}

bool anyEntityChangedCell(const GameState& before, const GameState& after)
{
    const auto sameCells = [](const auto& was, const auto& is) {
        return std::ranges::equal(was, is, {},
            [](const auto& unit) { return unit.cell; },
            [](const auto& unit) { return unit.cell; });
    };
    return !sameCells(before.players, after.players) ||
        !sameCells(before.movables, after.movables) ||
        !sameCells(before.enemies, after.enemies);
}

const GameState::Movable* liveMovable(const GameState& state, EntityId id)
{
    const auto* movable = rules::findUnit(state.movables, id);
    return movable && rules::isLive(*movable) ? movable : nullptr;
}

// Whether an action changes a unit stacked on this robot in `source`, one of
// the action's own endpoints.
bool actionMovesUnitOn(
    const GameplaySession::Action& action, const GameState& source, EntityId robot)
{
    const auto* platform = rules::findUnit(source.movables, robot);
    if (!platform) return false;
    std::vector<EntityId> riders;
    GridPosition3 cell = platform->cell;
    for (++cell.z; const auto rider = rules::liveUnitAt(source, cell); ++cell.z) {
        riders.push_back(rules::unitId(source, *rider));
    }
    return !riders.empty() && StateDelta::changesAny(action.before, action.after, riders);
}

bool actionMovesPlatformRider(const GameplaySession::Action& action, EntityId robot)
{
    return actionMovesUnitOn(action, action.before, robot) ||
        actionMovesUnitOn(action, action.after, robot);
}

// Re-derives history entries from `index` onward so each begins where the
// previous one ended, the first at `base`. See `rebaseUndoFrom`.
void rebaseHistoryFrom(std::vector<GameplaySession::Action>& history,
    std::size_t index, const GameState& base)
{
    for (std::size_t i = index; i < history.size(); ++i) {
        GameplaySession::Action& entry = history[i];
        const GameState& start = i == 0 ? base : history[i - 1].after;
        if (entry.before != start) {
            const StateDelta delta = StateDelta::between(entry.before, entry.after);
            entry.before = start;
            entry.after = start;
            delta.applyTo(entry.after);
        }
        const int moved = entry.playerMoveCountAfter - entry.playerMoveCountBefore;
        entry.playerMoveCountBefore = i == 0 ? 0 : history[i - 1].playerMoveCountAfter;
        entry.playerMoveCountAfter = entry.playerMoveCountBefore + moved;
    }
}

float turretPresentationBoundarySeconds(
    const ActionScheduler::InFlight& action, std::size_t completedLegs)
{
    if (completedLegs == 0) return 0.0f;
    return completedLegs <= action.presentationLegEnds.size()
        ? action.presentationLegEnds[completedLegs - 1]
        : action.legBoundarySeconds(completedLegs);
}

float turretShotTriggerSeconds(
    const ActionScheduler::InFlight& action,
    const plans::TurretShotCue& cue)
{
    if (cue.legIndex >= legCount(action.legs)) return 0.0f;
    const GameState& beforeLeg = stateBeforeLeg(action.plan, action.legs, cue.legIndex);
    const GameState& afterLeg = stateAfterLeg(action.plan, action.legs, cue.legIndex);
    if (!anyEntityChangedCell(beforeLeg, afterLeg)) {
        // A stationary mutual volley is the action, rather than a reaction to
        // its movement, so it begins at the start of this leg.
        return turretPresentationBoundarySeconds(action, cue.legIndex);
    }

    // Rule resolution observes the destination state, but presentation must
    // not reveal that reaction while the entity is still travelling there.
    return turretPresentationBoundarySeconds(action, cue.legIndex + 1);
}

// Whether `target` is `from`, or `from` once what hangs in the air has come some
// or all of the way down.
bool reachedByFalling(const Puzzle& puzzle, GameState from, const GameState& target)
{
    // Two pink beams can pass a unit back and forth for ever.
    for (std::size_t left = GameplaySession::maxCheckpointReplaySteps; left > 0; --left) {
        if (from == target) return true;
        if (!rules::anythingFalls(puzzle, from)) return false;
        GameState next = rules::fallWithEvents(puzzle, from).state;
        if (next == from) return false;
        from = std::move(next);
    }
    return false;
}

// The same for what an activation leaves travelling as well: a stone that a mirror
// took out of its skip goes on in the same entry.
bool reachedByTravelling(const Puzzle& puzzle, GameState from, const GameState& target,
    const rules::StepRates& rates, std::optional<EntityId> singer)
{
    for (std::size_t left = GameplaySession::maxCheckpointReplaySteps; left > 0; --left) {
        if (from == target) return true;
        GameState next = from;
        if (rules::anythingFalls(puzzle, from)) {
            next = rules::fallWithEvents(puzzle, from).state;
        } else if (plans::anySlideMomentum(from)) {
            next = rules::scopedStep(puzzle, from, std::nullopt, rates,
                { .actors = plans::slidingEntities(from), .singer = singer });
        }
        if (next == from) return false;
        from = std::move(next);
    }
    return false;
}

// Replays the entry forward under `scope` and reports whether it lands exactly
// where it claims to, for some input the player could have given.
bool replayMatches(
    const Puzzle& puzzle,
    const GameplaySession::Action& action,
    const rules::StepRates& rates,
    const rules::StepScope& scope)
{
    constexpr std::array<std::optional<MoveDirection>, 5> inputs {
        std::nullopt,
        MoveDirection::Up,
        MoveDirection::Down,
        MoveDirection::Left,
        MoveDirection::Right,
    };
    return std::ranges::any_of(inputs, [&](std::optional<MoveDirection> input) {
        // The live game brings what is in the air down between the other steps.
        const auto falls = [&](const GameState& from) {
            return scope.leavesFalling && rules::anythingFalls(puzzle, from);
        };
        auto firstStep = !input && falls(action.before)
            ? rules::fallWithEvents(puzzle, action.before)
            : rules::scopedStepWithEvents(puzzle, action.before, input, rates, scope);
        GameState current = std::move(firstStep.state);
        if (current == action.before && firstStep.pistonChanges.empty()) {
            return false;
        }
        // A move counts once, judged on the input-driven first step, however
        // many steps the slide it started runs for.
        const int expectedMoveCount = action.playerMoveCountBefore +
            (input && countsAsPlayerMove(action.before, current) ? 1 : 0);
        if (action.playerMoveCountAfter != expectedMoveCount) {
            return false;
        }
        // A scheduled step may settle immediately or carry slide momentum
        // into the rest of the action.
        if (action.after == current) {
            return true;
        }
        if (!plans::anySlideMomentum(current) && !falls(current)) {
            return false;
        }

        // With fixed input, scope and rates, repeating the complete mechanical
        // state proves the endpoint is unreachable. Brent's cycle detector
        // keeps one checkpoint instead of retaining every replayed state.
        GameState checkpoint = current;
        std::size_t power = 1;
        std::size_t distance = 0;
        rules::StepScope sliding = scope;
        // The input-driven first step already consumed one unit. Bound work
        // even when a long joint cycle has not repeated within this budget.
        for (std::size_t steps = 1;
             steps < GameplaySession::maxCheckpointReplaySteps &&
                 (plans::anySlideMomentum(current) || falls(current));
             ++steps) {
            // What was caught out of the slide stays where that was, for the
            // next entry, while the rest goes on.
            if (sliding.actors.size() > 1) {
                std::erase_if(sliding.actors, [&](EntityId id) {
                    const auto* caught = rules::findUnit(action.after.movables, id);
                    const auto* now = rules::findUnit(current.movables, id);
                    return caught && now && caught->sliding && *caught == *now;
                });
                if (sliding.actors.empty()) return false;
            }
            GameState next = falls(current)
                ? rules::fallWithEvents(puzzle, current).state
                : rules::scopedStep(puzzle, current, std::nullopt, rates, sliding);
            if (action.after == next) {
                return true;
            }
            if (next == current || next == checkpoint) {
                return false;
            }
            current = std::move(next);
            if (++distance == power) {
                checkpoint = current;
                power *= 2;
                distance = 0;
            }
        }
        return false;
    });
}

// The same for an entry in which nothing fell, or everything that did came all
// the way down, and for one that ended with something in the air.
bool replayMatchesWithFalls(
    const Puzzle& puzzle,
    const GameplaySession::Action& action,
    const rules::StepRates& rates,
    rules::StepScope scope)
{
    if (replayMatches(puzzle, action, rates, scope)) return true;
    scope.leavesFalling = true;
    return replayMatches(puzzle, action, rates, scope);
}

// Who may have been singing when an entry was made, which it does not say: each
// hero who is a bard, or nobody.
std::vector<EntityId> possibleSingers(const Puzzle& puzzle, const GameState& state)
{
    std::vector<EntityId> singers { invalidEntityId };
    for (std::size_t index = 0; index < state.players.size(); ++index) {
        const EntityId controller = rules::playerControllerId(state, index);
        if (!state.players[index].dead && !contains(singers, controller) &&
            state.players[index].abilities(puzzle.character()).has(CharacterAbility::MovementAura)) {
            singers.push_back(controller);
        }
    }
    return singers;
}

bool matchesForwardTransition(
    const Puzzle& puzzle, const GameState& initial,
    const GameplaySession::Action& action, const rules::StepRates& rates)
{
    if (!(action.before == initial) &&
        action.after == initial && action.playerMoveCountAfter == 0) {
        return true;
    }

    const std::vector<EntityId> singers = possibleSingers(puzzle, action.before);
    if (const std::optional<GameState> reflected =
            rules::activate(puzzle, action.before)) {
        if (action.playerMoveCountAfter == action.playerMoveCountBefore &&
            (action.after == *reflected || std::ranges::any_of(singers, [&](EntityId singer) {
                return reachedByTravelling(puzzle,
                    rules::previewActivation(puzzle, action.before, true)->after, action.after, rates, singer);
            }))) {
            return true;
        }
    }

    // Input belongs to one controller group. A gate closing can also change
    // another hero by killing it; replaying every changed hero as an input
    // actor would instead let the victim walk out of the gate. Try the actual
    // controller scopes, still requiring the entire state and count to match.
    std::vector<EntityId> triedControllers;
    for (std::size_t i = 0; i < action.before.players.size(); ++i) {
        if (action.before.players[i].dead) {
            continue;
        }
        const EntityId controller = rules::playerControllerId(action.before, i);
        if (contains(triedControllers, controller)) {
            continue;
        }
        triedControllers.push_back(controller);
        if (action.playerMoveCountAfter == action.playerMoveCountBefore) {
            const auto handled = rules::handleGem(puzzle, action.before, controller);
            if (handled && (action.after == *handled || reachedByFalling(puzzle,
                    *rules::handleGem(puzzle, action.before, controller, nullptr, nullptr, true),
                    action.after))) {
                return true;
            }
        }
        rules::StepScope scope { .singer = controller };
        for (std::size_t j = 0; j < action.before.players.size(); ++j) {
            const auto& player = action.before.players[j];
            if (!player.dead &&
                rules::playerControllerId(action.before, j) == controller) {
                scope.actors.push_back(rules::idAt(action.before.players, j));
            }
        }
        if (replayMatchesWithFalls(puzzle, action, rates, scope)) {
            return true;
        }
    }

    // A concurrent action commits just the entities it changed. Replay that
    // set so independent actors do not advance a second time.
    std::vector<EntityId> changed =
        StateDelta::changedEntityIds(action.before, action.after);
    if (changed.empty()) {
        return false;
    }
    rules::StepScope scope { .actors = std::move(changed) };
    const auto matchesWithAnySinger = [&] {
        return std::ranges::any_of(singers, [&](EntityId singer) {
            scope.singer = singer;
            return replayMatchesWithFalls(puzzle, action, rates, scope);
        });
    };
    if (matchesWithAnySinger()) {
        return true;
    }
    // A rock can continue skipping after its wake hands a pad off to the
    // stream. The slide planner leaves that current motion to a later action.
    if (!std::ranges::any_of(action.before.movables, [](const auto& movable) {
            return movable.type == TileType::LilyPad && !movable.fallen &&
                !movable.dead;
        })) {
        return false;
    }
    scope.deferLilyPadStreamRides = true;
    return matchesWithAnySinger();
}

// How an action moves what hangs in the air sideways.
enum class MidAirMove : uint8_t { None, ChangesPlaces, CarriesOn };

MidAirMove midAirMove(const Puzzle& puzzle, const ActionPlan& action)
{
    if (!rules::anythingFalls(puzzle, action.before)) return MidAirMove::None;
    const auto cellAfter = [&](EntityId wanted) {
        std::optional<GridPosition3> cell;
        rules::forEachUnit(action.after, [&](EntityId id, const auto& unit) {
            if (id == wanted) cell = unit.cell;
        });
        return cell;
    };
    MidAirMove result = MidAirMove::None;
    rules::forEachUnit(action.before, [&](EntityId id, const auto& unit) {
        if (result == MidAirMove::CarriesOn) return;
        const auto to = cellAfter(id);
        if (!to || xy(*to) == xy(unit.cell) || !rules::isFalling(puzzle, action.before, id)) return;
        bool changesPlaces = false;
        rules::forEachUnit(action.before, [&](EntityId other, const auto& neighbor) {
            changesPlaces |= other != id && neighbor.cell == *to && cellAfter(other) == unit.cell;
        });
        result = changesPlaces ? MidAirMove::ChangesPlaces : MidAirMove::CarriesOn;
    });
    return result;
}

// Both cells of every swap a hero made during the action.
std::vector<GridPosition3> witchSwapDestinations(
    const Puzzle& puzzle, const ActionPlan& action)
{
    std::vector<GridPosition3> destinations;
    const GameState& before = action.before;
    const GameState& after = action.after;
    for (std::size_t index = 0;
         index < std::min(before.players.size(), after.players.size());
         ++index) {
        const GridPosition3 from = before.players[index].cell;
        const GridPosition3 to = after.players[index].cell;
        if (from == to || !before.players[index].abilities(puzzle.character())
                               .has(CharacterAbility::Swap)) {
            continue;
        }
        const auto anyTookPlace = [&](const auto& was, const auto& is) {
            for (std::size_t i = 0; i < std::min(was.size(), is.size()); ++i) {
                if (was[i].cell == to && is[i].cell == from) return true;
            }
            return false;
        };
        if (!anyTookPlace(before.movables, after.movables) &&
            !anyTookPlace(before.enemies, after.enemies)) {
            continue;
        }
        for (const GridPosition3 endpoint : { from, to }) {
            if (!contains(destinations, endpoint)) {
                destinations.push_back(endpoint);
            }
        }
    }
    return destinations;
}

} // namespace

void GameplaySession::clearTransientState()
{
    robotPatrolPauses_.clear();
    robotPatrolActions_.clear();
    failedAmbientAttempt_.valid = false;
    failedFallAttempt_.valid = false;
    activationWait_.valid = false;
    refusedEnd_.reset();
    midAirSwap_.reset();
    caughtSlide_.reset();
    caughtSlides_.clear();
    fallenLayer_.clear();
    pendingCommands_.clear();
    blockedSteps_.clear();
    readingLectern_.reset();
    readingHero_ = invalidEntityId;
    waitingForMoveRelease_ = false;
    deadHeroController_ = invalidEntityId;
    keysOfDeadHero_ = {};
    undoHistory_.clear();
    undoGroups_.clear();
    completedActionCount_ = 0;
    playerMoveCount_ = 0;
    mirrorActivationSequence_ = 0;
    lastMirrorSwapDestinations_.clear();
    witchSwapSequence_ = 0;
    lastWitchSwapDestinations_.clear();
    autoMotionPaused_ = false;
    inputLog_.clear();
}

void GameplaySession::reset(const Puzzle& puzzle)
{
    const GameState initial = rules::initialState(puzzle);
    resetToState(initial, initial.players.empty()
        ? invalidEntityId : rules::playerControllerId(initial, 0));
}

void GameplaySession::resetToState(
    const GameState& state, EntityId activeHeroController)
{
    clearTransientState();
    undoBaseState_ = state;
    scheduler_.reset(undoBaseState_, stepDurationSeconds_);
    nextCausalGroup_ = 1;
    activeHeroController_ = activeHeroController;
}

void GameplaySession::setStepDurationSeconds(float durationSeconds)
{
    if (stepDurationSeconds_ != durationSeconds) {
        ++planningPolicyRevision_;
    }
    stepDurationSeconds_ = durationSeconds;
    scheduler_.setStepDurationSeconds(durationSeconds);
}

const GameplaySession::Action& GameplaySession::activeAction() const
{
    static const Action idle {};
    const ActionScheduler::InFlight* action = scheduler_.oldest();
    return action == nullptr ? idle : action->plan;
}

float GameplaySession::activeActionDuration() const
{
    return activeAction().durationSeconds;
}

float GameplaySession::activeActionElapsedSeconds() const
{
    const ActionScheduler::InFlight* action = scheduler_.oldest();
    if (action == nullptr) {
        return 0.0f;
    }
    // The scheduler lets elapsed run past the duration so that it can order
    // commits by how far each overshot, and lets it sit below zero while an
    // action is deferred. A sampling time is neither.
    return std::clamp(
        action->elapsedSeconds,
        0.0f,
        std::max(action->plan.durationSeconds, 0.0f));
}

const GameState& GameplaySession::planningState() const
{
    return scheduler_.stateAtCurrentProgressView();
}

const std::optional<rules::MirrorActivationPreview>&
GameplaySession::activationPreview(const Puzzle& puzzle, bool projected) const
{
    if (previewPuzzleBoard_ != &puzzle) {
        previewPuzzleBoard_ = &puzzle;
        previewRevisions_ = {};
    }
    const std::size_t index = projected ? 1 : 0;
    if (previewRevisions_[index] != scheduler_.stateRevision()) {
        const GameState& source = projected ? projectedStateView() : state();
        activationPreviews_[index] = rules::allPlayersDead(source)
            ? std::nullopt : rules::previewActivation(puzzle, source);
        invalidMirrorPreviews_[index] = rules::allPlayersDead(source)
            ? rules::InvalidMirrorPreview {}
            : rules::previewInvalidMirrors(puzzle, source);
        previewRevisions_[index] = scheduler_.stateRevision();
    }
    return activationPreviews_[index];
}

const std::vector<rules::MirrorBeamSegment>&
GameplaySession::invalidMirrorBeams(const Puzzle& puzzle, bool projected) const
{
    return invalidMirrorPreview(puzzle, projected).beamSegments;
}

const rules::InvalidMirrorPreview&
GameplaySession::invalidMirrorPreview(const Puzzle& puzzle, bool projected) const
{
    (void)activationPreview(puzzle, projected);
    return invalidMirrorPreviews_[projected ? 1 : 0];
}

std::size_t GameplaySession::continuationCausalGroup(
    const Action& action) const
{
    const std::vector<EntityId> continued =
        StateDelta::changedEntityIds(action.before, action.after);
    for (std::size_t i = undoHistory_.size(); i-- > 0;) {
        if (StateDelta::changesAny(
                undoHistory_[i].before, undoHistory_[i].after, continued)) {
            return undoGroups_[i];
        }
    }
    return 0;
}

const ActionScheduler::InFlight* GameplaySession::findInFlight(
    std::size_t actionId) const
{
    const auto found = std::ranges::find(
        scheduler_.inFlight(), actionId, &ActionScheduler::InFlight::id);
    return found == scheduler_.inFlight().end() ? nullptr : &*found;
}

float GameplaySession::timeToNextCompletion() const
{
    bool any = false;
    float soonest = 0.0f;
    for (const ActionScheduler::InFlight& action : scheduler_.inFlight()) {
        const float remaining = std::max(
            action.plan.durationSeconds - action.elapsedSeconds, 0.0f);
        soonest = any ? std::min(soonest, remaining) : remaining;
        any = true;
    }
    return soonest;
}

std::optional<float> GameplaySession::timeToNextRobotPatrol() const
{
    if (autoMotionPaused_ || readingLectern_ || stepRates_.robot <= 0 ||
        rules::allPlayersDead(state())) return std::nullopt;
    std::optional<float> soonest;
    for (const auto& pause : robotPatrolPauses_) {
        if (pause.remainingSeconds <= 0.0f || !liveMovable(state(), pause.robot)) continue;
        soonest = soonest ? std::min(*soonest, pause.remainingSeconds) : pause.remainingSeconds;
    }
    return soonest;
}

bool GameplaySession::anyActionComplete() const
{
    return std::ranges::any_of(scheduler_.inFlight(), &ActionScheduler::InFlight::finished);
}

bool GameplaySession::readyForPuzzleSelection(const Puzzle& puzzle) const
{
    // A patrol elsewhere in the overworld can run indefinitely. The return
    // checkpoint can keep its last committed position, but the party must
    // finish any action that moves it, including riding a patrol robot.
    const bool blockingAction = std::ranges::any_of(
        scheduler_.inFlight(), [&](const ActionScheduler::InFlight& action) {
            return action.plan.before.players != action.plan.after.players ||
                !contains(robotPatrolActions_, action.id,
                    &RobotPatrolAction::actionId);
        });
    return !blockingAction &&
        !rules::hasPendingMotion(puzzle, state(), /*includeRobots=*/false);
}

GameplaySession::Snapshot GameplaySession::snapshot() const
{
    Snapshot result {
        .state = state(),
        .undoStack = undoHistory_,
        .playerMoveCount = playerMoveCount_,
        .automaticMotionPaused = autoMotionPaused_,
    };

    // A completed action may have been planned against the current leg of an
    // older action that is still in flight. A direct follower behind a slide
    // is the important case: committed state still has the block at the start
    // of its slide while the follower has entered that released cell. Preserve
    // enough completed slide progress in the checkpoint copy to keep its
    // history linear and replayable. Live state and history remain untouched;
    // an in-flight action with no later completed entry is still dropped.
    bool incorporatedProgress = false;
    for (const ActionScheduler::InFlight& action : scheduler_.inFlight()) {
        if (action.causalGroup == 0) {
            continue;
        }
        const auto group = std::ranges::find(
            undoGroups_, action.causalGroup);
        if (group == undoGroups_.end()) {
            continue;
        }
        const std::size_t index = static_cast<std::size_t>(
            std::distance(undoGroups_.begin(), group));
        if (index + 1 >= result.undoStack.size()) {
            continue;
        }
        const StateDelta progress = StateDelta::between(
            action.plan.before,
            action.stateAtCurrentProgress());
        if (progress.empty()) {
            continue;
        }
        progress.applyTo(result.undoStack[index].after);
        rebaseHistoryFrom(result.undoStack, index + 1, undoBaseState_);
        incorporatedProgress = true;
    }
    if (incorporatedProgress) {
        result.state = result.undoStack.back().after;
    }

    // A restored crystal can become selectable during an animation before
    // its action commits. Save a controller present on the captured board.
    result.activeHeroController = checkpointController(result.state, activeHeroController_);
    for (Action& action : result.undoStack) {
        action.durationSeconds = config::stepDurationSeconds;
        action.reversed = false;
        action.facingDirection.reset();
    }
    return result;
}

namespace {

bool moveBetweenOverworldSelectors(
    const Puzzle& puzzle, GameState& state, const Puzzle::PuzzleSelector& from,
    const Puzzle::PuzzleSelector& to)
{
    if (!from.target || !to.target || from.cell.z != to.cell.z ||
        gridDistance(from.cell, to.cell) != 1 ||
        state.players.empty() ||
        std::ranges::any_of(state.players, [&](const GameState::Player& player) {
            return player.dead || player.cell != from.cell;
        })) {
        return false;
    }
    if (!rules::cellAllowsEntity(puzzle, state, to.cell) ||
        rules::movableAt(state, to.cell) || rules::enemyAt(state, to.cell)) {
        return false;
    }
    // A selector moves the whole party together. Evaluate support on the
    // resulting board so the check includes any shared Cleric protection.
    for (GameState::Player& player : state.players) {
        player.cell = to.cell;
    }
    return std::ranges::all_of(
        std::views::iota(std::size_t { 0 }, state.players.size()),
        [&](std::size_t index) {
            return rules::playerHasSupport(puzzle, state, index);
        });
}

// A slide can stop at what a mirror is still putting down, and be over before the
// mirror is. Then the mirror comes after it in the history, though it was first.
bool matchesAfterLaterMirror(
    const Puzzle& puzzle, const GameState& initial,
    GameplaySession::Action slide, const GameplaySession::Action& later, const rules::StepRates& rates)
{
    if (!rules::activate(puzzle, later.before) ||
        later.playerMoveCountBefore != later.playerMoveCountAfter) {
        return false;
    }
    const StateDelta mirrored = StateDelta::between(later.before, later.after);
    mirrored.applyTo(slide.before);
    mirrored.applyTo(slide.after);
    return matchesForwardTransition(puzzle, initial, slide, rates);
}

// Older checkpoints may contain a zero-move party step between adjacent flags.
bool matchesLegacyOverworldReturn(const Puzzle& puzzle, const ActionPlan& action)
{
    if (action.playerMoveCountBefore != action.playerMoveCountAfter ||
        action.before.players.empty() || action.after.players.empty()) {
        return false;
    }
    const auto* from = puzzle.selectorAt(action.before.players.front().cell);
    const auto* to = puzzle.selectorAt(action.after.players.front().cell);
    if (!from || !to) {
        return false;
    }
    if (!from->target || !to->target) return false;
    const auto [fromGroup, fromIndex] = legacyPuzzleAddress(*from->target);
    const auto [toGroup, toIndex] = legacyPuzzleAddress(*to->target);
    if (fromGroup != toGroup || toIndex != fromIndex + 1) return false;
    GameState expected = action.before;
    return moveBetweenOverworldSelectors(puzzle, expected, *from, *to) &&
        action.after == expected;
}

} // namespace

bool GameplaySession::restore(
    const Puzzle& puzzle, const Snapshot& snapshot, bool allowOverworldReturns)
{
    if (snapshot.playerMoveCount < 0) {
        return false;
    }

    if (!validPersistentCells(puzzle, snapshot.state)) return false;

    GameState initial = rules::initialState(puzzle);
    if (checkpointController(snapshot.state, snapshot.activeHeroController) !=
        snapshot.activeHeroController) return false;
    const GameState* expectedState = &initial;
    int expectedMoveCount = 0;
    for (std::size_t index = 0; index < snapshot.undoStack.size(); ++index) {
        const Action& action = snapshot.undoStack[index];
        if (action.reversed ||
            !validPersistentCells(puzzle, action.before) ||
            !validPersistentCells(puzzle, action.after) ||
            action.playerMoveCountBefore < 0 ||
            action.playerMoveCountAfter < 0 ||
            action.before != *expectedState ||
            action.playerMoveCountBefore != expectedMoveCount ||
            (!(allowOverworldReturns && matchesLegacyOverworldReturn(puzzle, action)) &&
             !matchesForwardTransition(puzzle, initial, action, stepRates_) &&
             !(index + 1 < snapshot.undoStack.size() && matchesAfterLaterMirror(
                 puzzle, initial, action, snapshot.undoStack[index + 1], stepRates_)))) {
            return false;
        }
        expectedState = &action.after;
        expectedMoveCount = action.playerMoveCountAfter;
    }
    if (snapshot.state != *expectedState ||
        snapshot.playerMoveCount != expectedMoveCount) {
        return false;
    }

    clearTransientState();
    scheduler_.reset(snapshot.state, stepDurationSeconds_);
    undoBaseState_ = std::move(initial);
    undoHistory_ = snapshot.undoStack;
    // Nothing is in flight after a restore, so every group is closed and no
    // later action can fold into one of these. Distinct ids say exactly that.
    undoGroups_.reserve(undoHistory_.size());
    for (std::size_t i = 0; i < undoHistory_.size(); ++i) {
        undoGroups_.push_back(nextCausalGroup_++);
    }
    playerMoveCount_ = snapshot.playerMoveCount;
    activeHeroController_ = snapshot.activeHeroController;
    autoMotionPaused_ = snapshot.automaticMotionPaused;
    return true;
}

void GameplaySession::enqueue(Command command)
{
    if ((readingLectern_ && command.type != CommandType::Move) || waitingForMoveRelease_) return;
    command.queuedAtSeconds = scheduler_.clockSeconds();
    // Full queue drops the oldest rather than refusing the newest: the most
    // recent input is the one the player still means.
    while (pendingCommands_.size() >= maxQueuedCommands) {
        pendingCommands_.pop_front();
    }
    pendingCommands_.push_back(command);
}

void GameplaySession::queueMove(MoveDirection direction)
{
    enqueue({
        .type = CommandType::Move,
        .direction = direction,
        .controller = activeHeroController_,
    });
}

void GameplaySession::queueActivate()
{
    enqueue({ .type = CommandType::Activate });
}

void GameplaySession::queueHandleGem()
{
    enqueue({ .type = CommandType::HandleGem, .controller = activeHeroController_ });
}

void GameplaySession::queueUndo()
{
    enqueue({ .type = CommandType::Undo });
}

void GameplaySession::queueRestart()
{
    enqueue({ .type = CommandType::Restart });
}

std::optional<CharacterType> GameplaySession::activeHeroCharacter() const
{
    for (std::size_t index = 0; index < state().players.size(); ++index) {
        const auto& player = state().players[index];
        if (!player.dead && rules::playerControllerId(state(), index) == activeHeroController_) {
            return player.character;
        }
    }
    return std::nullopt;
}

namespace {

// One of the heroes that this controller moves and that still live.
std::optional<std::size_t> livingHeroOf(const GameState& state, EntityId controller)
{
    for (std::size_t index = 0; index < state.players.size(); ++index) {
        if (!state.players[index].dead && rules::playerControllerId(state, index) == controller) {
            return index;
        }
    }
    return std::nullopt;
}

// The hero after those of `controller`, in the order of the board. Copies count
// where the first of them stands in that order, and the dead are passed over.
std::optional<std::size_t> livingHeroAfter(const GameState& state, EntityId controller)
{
    const std::size_t count = state.players.size();
    const auto leader = [&](EntityId wanted) {
        std::size_t index = 0;
        while (index < count && rules::playerControllerId(state, index) != wanted) ++index;
        return index;
    };
    const std::size_t current = leader(controller);
    const std::size_t first = current == count ? 0 : current + 1;
    for (std::size_t step = 0; step < count; ++step) {
        const std::size_t index = (first + step) % count;
        const EntityId candidate = rules::playerControllerId(state, index);
        if (candidate == controller || leader(candidate) != index) continue;
        if (const auto living = livingHeroOf(state, candidate)) return living;
    }
    return std::nullopt;
}

} // namespace

EntityId GameplaySession::nextHero() const
{
    if (readingLectern_) return invalidEntityId;
    const GameState& progress = planningState();
    const auto next = livingHeroAfter(progress, activeHeroController_);
    return next ? rules::idAt(progress.players, *next) : invalidEntityId;
}

void GameplaySession::cycleActiveHero()
{
    const GameState& progress = planningState();
    if (readingLectern_ || progress.players.empty()) return;
    if (const auto next = livingHeroAfter(progress, activeHeroController_)) {
        activeHeroController_ = rules::playerControllerId(progress, *next);
        deadHeroController_ = invalidEntityId;
    }
    inputLog_.push_back(PlayerInput::CycleHero);
}

void GameplaySession::leaveDeadHero(const Controls& controls)
{
    if (readingLectern_) return;
    const GameState& progress = planningState();
    if (deadHeroController_ != invalidEntityId && livingHeroOf(progress, deadHeroController_)) {
        activeHeroController_ = std::exchange(deadHeroController_, invalidEntityId);
        return;
    }
    // One that has turned into a crystal is gone rather than dead, and
    // `completeActiveAction` hands over then.
    bool died = false;
    for (std::size_t index = 0; index < progress.players.size(); ++index) {
        if (rules::playerControllerId(progress, index) != activeHeroController_) continue;
        if (!progress.players[index].dead) return;
        died = true;
    }
    const auto next = died ? livingHeroAfter(progress, activeHeroController_) : std::nullopt;
    if (!next) return;
    deadHeroController_ = activeHeroController_;
    activeHeroController_ = rules::playerControllerId(progress, *next);
    keysOfDeadHero_ = controls;
}

GameplaySession::Controls GameplaySession::withoutKeysOfDeadHero(Controls controls)
{
    const auto drop = [](std::optional<MoveDirection>& held, std::optional<MoveDirection>& old) {
        if (held != old) old.reset();
        else held.reset();
    };
    drop(controls.verticalMove, keysOfDeadHero_.verticalMove);
    drop(controls.horizontalMove, keysOfDeadHero_.horizontalMove);
    return controls;
}

bool GameplaySession::offersActivate(const Puzzle& puzzle) const
{
    return !readingLectern_ && activeHeroCharacter() && activationPreview(puzzle) &&
        (!moving() || activationPreview(puzzle, true));
}

GameplaySession::StartOutcome GameplaySession::runCommand(
    const Puzzle& puzzle, const Command& command, const Controls& controls)
{
    // With nobody left to play with, only what takes a death back counts. The
    // rest is dropped rather than held, since the world cannot move before that.
    if (command.type != CommandType::Undo && command.type != CommandType::Restart &&
        rules::allPlayersDead(planningState())) {
        return StartOutcome::Impossible;
    }

    switch (command.type) {
    case CommandType::Undo:
        return tryStartUndoMove(puzzle);
    case CommandType::Restart:
        return tryStartRestart(puzzle);
    case CommandType::Activate:
        return tryStartActivationAction(puzzle);
    case CommandType::HandleGem:
        return tryStartGemAction(puzzle, command.controller);
    case CommandType::Move:
        break;
    }

    const std::optional<MoveDirection> perpendicular =
        command.direction == MoveDirection::Up ||
            command.direction == MoveDirection::Down
        ? controls.horizontalMove
        : controls.verticalMove;
    tryingPressedKey_ = true;
    const StartOutcome outcome = tryStartHeldDirection(
        puzzle, command.direction, perpendicular, command.controller);
    tryingPressedKey_ = false;
    return outcome;
}

bool GameplaySession::waitsToCatch(const Puzzle& puzzle, MoveDirection input, EntityId controller)
{
    const GameState& current = planningState();
    std::vector<EntityId> pullers;
    for (std::size_t index = 0; index < current.players.size(); ++index) {
        const auto& hero = current.players[index];
        if (!hero.dead && rules::playerControllerId(current, index) == controller &&
            hero.abilities(puzzle.character()).has(CharacterAbility::Pull)) {
            pullers.push_back(rules::idAt(current.players, index));
        }
    }
    // One that is still walking is not yet where it would pull from.
    if (withoutEntitiesInFlight(std::move(pullers)).empty()) return false;
    for (const ActionScheduler::InFlight& action : scheduler_.inFlight()) {
        const std::size_t done = action.completedLegs();
        if (action.elapsedSeconds < 0.0f || action.plan.reversed || done >= action.legs.size()) continue;
        const GameState& from = stateBeforeLeg(action.plan, action.legs, done);
        const GameState& to = action.legs[done];
        const auto arrives = [&](const auto& unit) {
            const auto* before = rules::findUnit(from.movables, unit.id);
            return before && before->sliding && rules::isLive(unit) && before->cell != unit.cell;
        };
        if (std::ranges::none_of(to.movables, arrives)) continue;
        GameState arrived = current;
        StateDelta::between(from, to).applyTo(arrived);
        const auto step = plans::planPlayerStep(
            puzzle, arrived, input, stepRates_, stepDurationSeconds_, controller);
        if (!step || !step->action.playerPulling) continue;
        const bool catches = std::ranges::any_of(to.movables, [&](const auto& unit) {
            if (!arrives(unit)) return false;
            const auto* dragged = rules::findUnit(step->action.after.movables, unit.id);
            return dragged && dragged->cell != unit.cell;
        });
        if (!catches) continue;
        catchAfterLeg(action, done);
        return true;
    }
    return false;
}

void GameplaySession::catchAfterLeg(const ActionScheduler::InFlight& action, std::size_t leg)
{
    if (leg + 1 >= action.legs.size()) {
        // A push, and the slide that it starts has still to begin.
        const std::size_t push = action.id;
        for (Action& slide : scheduler_.dropConsequences(push)) {
            caughtSlide_ = push;
            caughtSlides_.push_back({ .planned = std::move(slide), .endSeconds = -1.0f });
        }
        return;
    }
    CaughtSlide caught { .planned = action.plan };
    caughtSlide_ = action.id;
    caught.endSeconds = scheduler_.endAfterLegs(action.id, leg + 1);
    caughtSlides_.push_back(std::move(caught));
}

bool GameplaySession::waitsToActivate(const Puzzle& puzzle)
{
    const GameState& current = planningState();
    for (const ActionScheduler::InFlight& action : scheduler_.inFlight()) {
        const std::size_t done = action.completedLegs();
        if (action.elapsedSeconds < 0.0f || action.plan.reversed || done >= action.legs.size()) continue;
        const GameState& from = stateBeforeLeg(action.plan, action.legs, done);
        const GameState& to = action.legs[done];
        const auto arrives = [&](const auto& unit) {
            const auto* before = rules::findUnit(from.movables, unit.id);
            // From its first tile on, on which the push has put it.
            return before && (before->sliding || unit.sliding || rules::lilyPadAt(from, before->cell)) &&
                rules::isLive(unit) && before->cell != unit.cell;
        };
        if (std::ranges::none_of(to.movables, arrives)) continue;
        GameState arrived = current;
        StateDelta::between(from, to).applyTo(arrived);
        const auto activation = rules::previewActivation(puzzle, arrived, /*leavesFalling=*/true);
        if (!activation) continue;
        // It takes the unit itself, or puts something down on it or in its way.
        const auto passes = [&](EntityId id, GridPosition3 cell) {
            return std::ranges::any_of(scheduler_.inFlight(), [&](const ActionScheduler::InFlight& each) {
                const auto still = std::span(each.legs).subspan(std::min(each.completedLegs(), each.legs.size()));
                return std::ranges::any_of(still, [&](const GameState& leg) {
                    const auto* later = rules::findUnit(leg.movables, id);
                    return later && xy(later->cell) == xy(cell) && std::abs(later->cell.z - cell.z) <= 1;
                });
            });
        };
        const bool catches = std::ranges::any_of(to.movables, [&](const auto& unit) {
            if (!arrives(unit)) return false;
            const auto* taken = rules::findUnit(activation->after.movables, unit.id);
            if (!taken || taken->cell != unit.cell || taken->type != unit.type) return true;
            return std::ranges::any_of(activation->entities, [&](const auto& image) {
                return passes(unit.id, image.destination);
            });
        });
        const auto takesRider = [&](const auto& units) {
            return std::ranges::any_of(units, [&](const auto& unit) {
                const auto carried = rules::lilyPadAt(to, unit.cell);
                return carried && rules::isLive(unit) && from.movables[*carried].cell != unit.cell &&
                    contains(activation->entities, unit.cell, &rules::MirrorEntityPreview::start);
            });
        };
        if (!catches && !takesRider(to.players) && !takesRider(to.enemies)) continue;
        catchAfterLeg(action, done);
        return true;
    }
    return false;
}

bool GameplaySession::waitsForPad(const Puzzle& puzzle, MoveDirection input, EntityId controller) const
{
    const GameState& current = planningState();
    return std::ranges::any_of(scheduler_.inFlight(), [&](const ActionScheduler::InFlight& action) {
        const std::size_t done = action.completedLegs();
        if (action.elapsedSeconds < 0.0f || action.plan.reversed || done >= action.legs.size()) return false;
        const GameState& from = stateBeforeLeg(action.plan, action.legs, done);
        const GameState& to = action.legs[done];
        for (std::size_t i = 0; i < std::min(from.movables.size(), to.movables.size()); ++i) {
            const auto& pad = from.movables[i];
            const auto& there = to.movables[i];
            if (pad.type != TileType::LilyPad || !rules::isLive(pad) || pad.cell == there.cell) continue;
            for (std::size_t hero = 0; hero < current.players.size(); ++hero) {
                const auto& player = current.players[hero];
                if (player.dead || rules::playerControllerId(current, hero) != controller) continue;
                if (player.cell == pad.cell && hero < to.players.size() &&
                    to.players[hero].cell == there.cell) return true;
                if (rules::heroMovementTarget(puzzle, current, hero, input).cell == there.cell) return true;
            }
        }
        return false;
    });
}

bool GameplaySession::resumeCaughtSlide(const Puzzle& puzzle)
{
    if (!caughtSlide_ || findInFlight(*caughtSlide_)) return false;
    caughtSlide_.reset();
    auto slide = plans::planSlides(puzzle, planningState(),
        withoutEntitiesInFlight(plans::slidingEntities(planningState())), stepRates_, stepDurationSeconds_,
        activeHeroController_);
    if (!slide) return false;
    const std::size_t group = continuationCausalGroup(slide->action);
    return beginUncountedAction(puzzle, std::move(*slide), group) == StartOutcome::Started;
}

bool GameplaySession::tryStartDuringFall(const Puzzle& puzzle, const Controls& controls)
{
    if (pendingCommands_.empty() || waitingForMoveRelease_ || isStale(pendingCommands_.front()) ||
        !rules::anythingFalls(puzzle, planningState())) {
        return false;
    }
    // Over the edge it has no layer behind it yet, and nobody uses it up there.
    bool hangs = false;
    rules::forEachUnit(planningState(), [&](EntityId id, const auto&) {
        hangs |= std::ranges::find(fallenLayer_, id) == fallenLayer_.end() &&
            rules::isFalling(puzzle, planningState(), id);
    });
    if (hangs) return false;
    const Command command = pendingCommands_.front();
    pendingCommands_.pop_front();
    if (runCommand(puzzle, command, controls) == StartOutcome::Started) return true;
    // It gets its answer below, with everything else that waits.
    pendingCommands_.push_front(command);
    return false;
}

bool GameplaySession::tryStartNextAction(const Puzzle& puzzle, const Controls& held)
{
    leaveDeadHero(held);
    const Controls controls = withoutKeysOfDeadHero(held);
    if (readingLectern_ && moving()) return false;
    // After the first layer of a fall a key that was pressed goes first, so it can act
    // on what passes by. A direction that is only held waits, and so does all that
    // would carry on what hangs in the air: a hero who keeps pushing finds the crate
    // in the hole and not above it. An undo or a restart does not wait for the fall
    // to end.
    const bool rewrites = controls.undoHeld || std::ranges::any_of(pendingCommands_,
        [](const Command& command) {
            return command.type == CommandType::Undo || command.type == CommandType::Restart;
        });
    if (!rewrites && !readingLectern_ && !autoMotionPaused_ &&
        (tryStartDuringFall(puzzle, controls) || tryStartFalls(puzzle) == StartOutcome::Started)) {
        return true;
    }
    if (waitingForMoveRelease_) {
        if (controls.verticalMove || controls.horizontalMove) return false;
        waitingForMoveRelease_ = false;
    }
    // Concurrent admission is decided per action from entity ownership, cell
    // paths and world signal transitions.
    //
    // Undo and restart keep their own `moving()` checks. Those are not about
    // cells - they rewrite the whole world, so they cannot share it with an
    // action that planned against the old one.

    // Queued commands first, and before ambient motion below. That ordering is
    // what keeps a belt from starving a player: a rider releases its
    // reservation at the end of every step and immediately takes another, so a
    // queued action waiting on a cell in the belt's path would otherwise be
    // shut out for as long as the belt runs.
    while (!pendingCommands_.empty()) {
        const Command command = pendingCommands_.front();
        pendingCommands_.pop_front();
        if (isStale(command)) {
            continue;
        }

        const auto readingBeforeCommand = readingLectern_;
        const std::size_t blockedBefore = blockedSteps_.size();
        const StartOutcome outcome = runCommand(puzzle, command, controls);
        // What a spell needs may still be on its way down to here, or just going over
        // the edge. Each layer asks again, and only when nothing falls any more is the
        // hero blocked.
        if (outcome == StartOutcome::Impossible && command.type == CommandType::Move &&
            !autoMotionPaused_ && rules::anythingFalls(puzzle, projectedStateView())) {
            blockedSteps_.resize(std::min(blockedBefore, blockedSteps_.size()));
            pendingCommands_.push_front(command);
            return false;
        }
        if ((outcome == StartOutcome::Impossible || outcome == StartOutcome::Started) &&
            command.type == CommandType::Move) {
            // Whatever this command found blocked, it found for a press.
            for (BlockedStep& blocked : blockedSteps_) {
                blocked.pressed |= blocked.controller == command.controller &&
                    blocked.direction == command.direction;
            }
        }
        switch (outcome) {
        case StartOutcome::Started:
            return true;
        case StartOutcome::Impossible:
            if (readingLectern_ && readingLectern_ != readingBeforeCommand) return false;
            continue;
        case StartOutcome::Refused:
            // Back where it came from, ahead of anything queued behind it, and
            // stop draining - the commands behind it are the player's later
            // intentions and must not overtake it.
            pendingCommands_.push_front(command);
            return resumeCaughtSlide(puzzle);
        }
    }

    const GameState& current = planningState();
    if (rules::allPlayersDead(current)) {
        return !readingLectern_ && controls.undoHeld &&
            tryStartUndoMove(puzzle) == StartOutcome::Started;
    }

    if (tryStartHeldMove(puzzle, controls) == StartOutcome::Started) {
        return true;
    }

    // What falls was asked above, once for each state. Asking for it here would do so
    // in every frame, and following a fall takes from the heap.
    return !readingLectern_ && !autoMotionPaused_ &&
        rules::hasPendingMotionBesidesFalls(puzzle, current) &&
        tryStartAmbientMotion(puzzle) == StartOutcome::Started;
}

void GameplaySession::advanceActiveAction(float dt)
{
    scheduler_.advanceClock(dt);
    for (auto& pause : robotPatrolPauses_) {
        pause.remainingSeconds = std::max(0.0f, pause.remainingSeconds - std::max(dt, 0.0f));
    }
    if (std::erase_if(robotPatrolPauses_, [](const auto& pause) {
            return pause.remainingSeconds <= 0.0f;
        }) != 0) {
        // The board may be unchanged throughout a dwell, but its motor can
        // now act again; do not reuse the cached failed ambient admission.
        failedAmbientAttempt_.valid = false;
    }
}

void GameplaySession::completeActiveAction(std::vector<GridPosition3>* crystalPuffs)
{
    // The scheduler applies each finished action's delta - only what that
    // action changed, rather than its `after` wholesale. With one action in
    // flight the two are identical; once actions overlap, assigning a whole
    // state would erase whatever the others had already committed, because
    // `after` is a snapshot of the world as it stood when this action started.
    // Undo goes through the same path: an inverted action's endpoints are
    // swapped, so its delta is the inverse delta.
    //
    // What stays here is the bookkeeping only the session knows about.
    for (ActionScheduler::InFlight& finished : scheduler_.commitFinished()) {
        if (crystalPuffs) {
            for (const auto& change : finished.crystalChanges) {
                crystalPuffs->push_back(change.cell);
            }
        }
        const bool lostHero =
            finished.plan.before.players.size() > finished.plan.after.players.size();
        recordCompletion(std::move(finished.plan), finished.causalGroup);
        const auto patrol = std::ranges::find(robotPatrolActions_, finished.id,
            &RobotPatrolAction::actionId);
        if (patrol != robotPatrolActions_.end()) {
            for (const EntityId id : patrol->robots) {
                if (!liveMovable(state(), id)) continue;
                std::erase_if(robotPatrolPauses_, [id](const auto& pause) { return pause.robot == id; });
                robotPatrolPauses_.push_back({ id, config::robotPatrolPauseSeconds });
            }
            robotPatrolActions_.erase(patrol);
            failedAmbientAttempt_.valid = false;
        }
        if (lostHero && !activeHeroCharacter()) {
            cycleActiveHero();
        }
    }
}

std::vector<GameplaySession::TurretShotEvent>
GameplaySession::takeReadyTurretShots()
{
    std::vector<TurretShotEvent> ready;
    for (ActionScheduler::InFlight& action : scheduler_.mutableInFlight()) {
        if (action.plan.reversed || action.silentReset || action.elapsedSeconds < 0.0f) {
            continue;
        }
        for (plans::TurretShotCue& cue : action.turretShots) {
            if (cue.emitted) {
                continue;
            }
            if (action.elapsedSeconds < turretShotTriggerSeconds(action, cue)) {
                continue;
            }
            cue.emitted = true;
            // Stationary volleys retain the old wind-up to the end of their
            // leg. A reaction released at a movement boundary begins now.
            const float legEndSeconds =
                turretPresentationBoundarySeconds(action, cue.legIndex + 1);
            ready.push_back({
                .shot = cue.shot,
                .impactDelaySeconds =
                    std::max(legEndSeconds - action.elapsedSeconds, 0.0f),
            });
        }
    }
    return ready;
}

void GameplaySession::setActionSoundCues(
    std::size_t actionId, std::vector<GameplaySoundCue> cues)
{
    if (auto* action = scheduler_.find(actionId)) {
        action->soundCues = std::move(cues);
    }
}

namespace {

// Marks a sound or feedback cue emitted once its action has reached it.
//
// Contact times, landings and action ends sum the same legs in different
// orders. A cue half a millisecond early is seen or heard; one a rounding
// late would be lost with the action.
template <typename Cue>
bool emitWhenDue(Cue& cue, float elapsedSeconds)
{
    if (cue.emitted || elapsedSeconds + 0.0005f < cue.triggerSeconds) return false;
    cue.emitted = true;
    return true;
}

} // namespace

std::vector<GameplaySoundEvent> GameplaySession::takeReadySounds()
{
    std::vector<GameplaySoundEvent> ready;
    for (ActionScheduler::InFlight& action : scheduler_.mutableInFlight()) {
        if (action.plan.reversed || action.silentReset || action.elapsedSeconds < 0.0f) {
            continue;
        }
        for (GameplaySoundCue& cue : action.soundCues) {
            if (emitWhenDue(cue, action.elapsedSeconds)) {
                ready.push_back({ cue.sound, cue.source });
            }
        }
    }
    return ready;
}

void GameplaySession::setActionFeedbackCues(
    std::size_t actionId, std::vector<GameplayFeedbackCue> cues)
{
    if (auto* action = scheduler_.find(actionId)) {
        action->feedbackCues = std::move(cues);
    }
}

void GameplaySession::appendReadyFeedback(std::vector<GameplayFeedbackCue>& ready)
{
    for (ActionScheduler::InFlight& action : scheduler_.mutableInFlight()) {
        if (action.plan.reversed || action.elapsedSeconds < 0.0f) {
            continue;
        }
        for (GameplayFeedbackCue& cue : action.feedbackCues) {
            if (emitWhenDue(cue, action.elapsedSeconds)) {
                ready.push_back(cue);
            }
        }
    }
}

void GameplaySession::noteBlockedStep(
    const Puzzle& puzzle, EntityId controller, MoveDirection direction)
{
    const auto& current = planningState();
    for (std::size_t index = 0; index < current.players.size(); ++index) {
        const auto& hero = current.players[index];
        if (hero.dead || rules::playerControllerId(current, index) != controller) continue;
        std::optional<GridPosition3> destination;
        std::optional<GridPosition3> stride;
        if (!hero.sliding) {
            const auto attempted = rules::heroMovementTarget(puzzle, current, index, direction);
            if (attempted.teleportBeam == BeamColor::Pink) destination = attempted.cell;
            stride = rules::heroStrideTarget(puzzle, current, index, direction);
        }
        noteBlockedStep({ controller, direction, false,
            rules::idAt(current.players, index), destination, stride });
    }
}

void GameplaySession::noteBlockedStep(BlockedStep blocked)
{
    const auto noted = std::ranges::find_if(blockedSteps_, [&](const BlockedStep& existing) {
        return existing.player == blocked.player && existing.direction == blocked.direction;
    });
    if (noted == blockedSteps_.end()) blockedSteps_.push_back(blocked);
    else {
        noted->pressed |= blocked.pressed;
        noted->teleportDestination = blocked.teleportDestination;
        noted->strideDestination = blocked.strideDestination;
    }
}

std::vector<GameplaySession::BlockedStep> GameplaySession::takeBlockedSteps()
{
    return std::exchange(blockedSteps_, {});
}

void GameplaySession::rebaseUndoFrom(std::size_t index)
{
    rebaseHistoryFrom(undoHistory_, index, undoBaseState_);
}

void GameplaySession::recordCompletion(Action action, std::size_t causalGroup)
{
    ++completedActionCount_;
    // The running total moves by what this action did, not to what it predicted
    // the total would be. A plan captures the total when it is made, and under
    // concurrency an ambient action planned alongside a player's step would
    // carry the count from before that step and drag it back down on commit.
    const int moved = action.playerMoveCountAfter - action.playerMoveCountBefore;
    playerMoveCount_ += moved;

    if (action.reversed) {
        if (!undoHistory_.empty()) {
            undoHistory_.pop_back();
            undoGroups_.pop_back();
        }
        return;
    }

    // A consequence folds into the entry its cause opened. Undo is a player's
    // idea, not the scheduler's: one input happened, so one undo puts back
    // everything that followed from it.
    const auto existing = causalGroup == 0
        ? undoGroups_.end()
        : std::ranges::find(undoGroups_, causalGroup);
    if (existing == undoGroups_.end()) {
        undoHistory_.push_back(std::move(action));
        undoGroups_.push_back(
            causalGroup == 0 ? nextCausalGroup_++ : causalGroup);
        // Another action may have committed since this one was planned.
        rebaseUndoFrom(undoHistory_.size() - 1);
        return;
    }

    // The changes compose: the consequence was planned from the state its cause
    // produced, so replaying its delta onto the cause's endpoint gives the
    // transition the player actually asked for.
    const std::size_t index =
        static_cast<std::size_t>(std::distance(undoGroups_.begin(), existing));
    Action& folded = undoHistory_[index];
    folded.presentation = concatenateTimelines(
        std::move(folded.presentation),
        action.presentation,
        folded.durationSeconds);
    folded.durationSeconds += action.durationSeconds;
    StateDelta::between(action.before, action.after).applyTo(folded.after);
    folded.playerMoveCountAfter += moved;
    folded.playerPushing = folded.playerPushing || action.playerPushing;
    folded.playerPulling = folded.playerPulling || action.playerPulling;
    // Anything that committed between the cause and this consequence sits after
    // it in the stack and was chained to the endpoint that just moved.
    rebaseUndoFrom(index + 1);
}

float GameplaySession::activeActionRemainingSeconds() const
{
    return std::max(
        activeActionDuration() - activeActionElapsedSeconds(), 0.0f);
}

bool GameplaySession::activeActionComplete() const
{
    const ActionScheduler::InFlight* action = scheduler_.oldest();
    return action != nullptr && action->finished();
}

GameplaySession::StartOutcome GameplaySession::tryStartHeldMove(
    const Puzzle& puzzle, const Controls& controls)
{
    if (controls.undoHeld && !readingLectern_) {
        return tryStartUndoMove(puzzle);
    }

    // Only an impossible move falls through to the other axis. A refusal is
    // about timing rather than geometry, and letting a sideways step in
    // because the intended one is momentarily blocked would move the player
    // somewhere they did not ask to go.
    if (controls.verticalMove) {
        const auto readingBeforeMove = readingLectern_;
        const StartOutcome outcome = tryStartHeldDirection(
            puzzle,
            *controls.verticalMove,
            controls.horizontalMove,
            activeHeroController_);
        if (outcome != StartOutcome::Impossible || readingLectern_ != readingBeforeMove) {
            return outcome;
        }
    }
    if (controls.horizontalMove) {
        return tryStartHeldDirection(
            puzzle,
            *controls.horizontalMove,
            controls.verticalMove,
            activeHeroController_);
    }

    return StartOutcome::Impossible;
}

GameplaySession::StartOutcome GameplaySession::tryStartPlayerStep(
    const Puzzle& puzzle, MoveDirection input, EntityId controller)
{
    if (!puzzle.lecterns().empty()) {
        const GameState& current = planningState();
        for (std::size_t i = 0; i < current.players.size(); ++i) {
            const auto& player = current.players[i];
            if (player.dead || rules::playerControllerId(current, i) != controller ||
                rules::isUnitLocked(puzzle, current, player.cell)) continue;
            const GridPosition3 destination =
                rules::heroMovementTarget(puzzle, current, i, input).cell;
            if (puzzle.lecternAt(destination) &&
                !puzzle.hasFenceBetween(player.cell, destination)) {
                // Buffered bumps wait until every animation has committed,
                // so the reading box opens over a settled world.
                if (moving() || rules::anythingFalls(puzzle, current)) {
                    return StartOutcome::Refused;
                }
                readingLectern_ = destination;
                readingHero_ = player.id;
                pendingCommands_.clear();
                return StartOutcome::Impossible;
            }
        }
    }
    if (tryingPressedKey_ && moving() &&
        (waitsForPad(puzzle, input, controller) || waitsToCatch(puzzle, input, controller))) {
        return StartOutcome::Refused;
    }
    const PlanningStamp stamp = planningStamp(puzzle);
    auto& failed = failedPlayerAttempts_[static_cast<std::size_t>(input)];
    if (failed.valid && failed.stamp == stamp && failed.controller == controller) {
        // A remembered answer is still an answer: the hero is as blocked on
        // the second press as on the first.
        if (failed.outcome == StartOutcome::Impossible) {
            noteBlockedStep(puzzle, controller, input);
        }
        return failed.outcome;
    }
    const StartOutcome outcome = planPlayerStep(puzzle, input, controller);
    failed = { stamp, controller, outcome, outcome != StartOutcome::Started };
    if (outcome == StartOutcome::Impossible) {
        noteBlockedStep(puzzle, controller, input);
    }
    return outcome;
}

void GameplaySession::dismissLectern()
{
    if (!readingLectern_) return;
    readingLectern_.reset();
    readingHero_ = invalidEntityId;
    pendingCommands_.clear();
    // A held direction must be released before it can reopen the book.
    waitingForMoveRelease_ = true;
}

GameplaySession::PlanningStamp GameplaySession::planningStamp(const Puzzle& puzzle) const
{
    // Refresh progress at mechanical leg boundaries before reading its generation.
    (void)planningState();
    return { &puzzle, scheduler_.stateRevision(), scheduler_.progressGeneration(),
        planningPolicyRevision_, activeHeroController_, scheduler_.currentStep(),
        config::robotPatrolSecondsPerTile };
}

GameplaySession::StartOutcome GameplaySession::planPlayerStep(
    const Puzzle& puzzle, MoveDirection input, EntityId controller)
{
    const GameState& current = planningState();
    std::optional<plans::PlannedAction> step = plans::planPlayerStep(
        puzzle,
        current,
        input,
        stepRates_,
        running_ ? stepDurationSeconds_ / config::runSpeedMultiplier : stepDurationSeconds_,
        controller);
    if (!step) {
        // A hero in the air walks on once it has landed. After an undo it hangs
        // there until somebody acts, and this is somebody acting.
        for (std::size_t index = 0; index < current.players.size(); ++index) {
            if (rules::playerControllerId(current, index) == controller &&
                rules::isFalling(puzzle, current, rules::idAt(current.players, index))) {
                autoMotionPaused_ = false;
                return StartOutcome::Refused;
            }
        }
        return StartOutcome::Impossible;
    }
    if (actionUsesMovingPlatformSupport(step->action)) {
        return StartOutcome::Refused;
    }
    // Nobody walks on in the air or shoves something over a gap before it has
    // fallen. To change places with it, or to change it, is not to carry it on.
    const MidAirMove midAir = midAirMove(puzzle, step->action);
    if (midAir == MidAirMove::CarriesOn) {
        autoMotionPaused_ = false;
        return StartOutcome::Refused;
    }

    step->action.playerRunning = running_;
    // The plan settles the outcome; the session only knows the running move
    // total, so it fills that in. One step, so one move - the slide it starts
    // is a separate action and adds nothing to the count.
    step->action.playerMoveCountBefore = playerMoveCount_;
    step->action.playerMoveCountAfter = playerMoveCount_ +
        (countsAsPlayerMove(step->action.before, step->action.after) ? 1 : 0);

    // Whatever the step leaves travelling, planned from the state the step
    // produces and starting one step behind it. Every slider goes into one
    // action: two planned separately would each treat the other as scenery
    // standing still, and could be routed through the same cell at the same
    // instant.
    auto sliders = withoutEntitiesInFlight(plans::slidingEntities(step->action.after));
    if (caughtSlide_) {
        // The rest of a slide that was caught does not wait for this step.
        const auto changed = StateDelta::changedEntityIds(step->action.before, step->action.after);
        std::erase_if(sliders, [&](EntityId id) { return !contains(changed, id); });
    }
    std::optional<plans::PlannedAction> slide = plans::planSlides(
        puzzle,
        step->action.after,
        std::move(sliders),
        stepRates_,
        stepDurationSeconds_,
        controller);
    const ActionDeferral afterStep {
        .steps = static_cast<int>(step->legs.size()) - (step->liftComesFirst ? 1 : 0),
        .seconds = step->action.durationSeconds,
    };

    std::vector<ActionScheduler::Pending> batch;
    batch.push_back(makePending(puzzle, std::move(*step)));
    if (slide) {
        slide->action.playerMoveCountBefore = batch.front().plan.playerMoveCountAfter;
        slide->action.playerMoveCountAfter = batch.front().plan.playerMoveCountAfter;
        batch.push_back(makePending(puzzle, std::move(*slide), afterStep));
    }

    if (!actionAdmissionAllows(batch)) {
        return StartOutcome::Impossible;
    }
    if (std::ranges::any_of(batch, [this](const auto& pending) {
            return actionUsesMovingPlatformSupport(pending.plan);
        })) {
        return StartOutcome::Refused;
    }

    // Allocated up front so the consequence carries the same group as its
    // cause and folds into its undo entry rather than opening one of its own.
    const std::size_t stepIndex = scheduler_.inFlight().size();
    if (scheduler_.tryStartAll(std::move(batch), nextCausalGroup_++)) {
        return StartOutcome::Refused;
    }
    autoMotionPaused_ = false;
    const Action& started = scheduler_.inFlight()[stepIndex].plan;
    if (midAir == MidAirMove::ChangesPlaces) midAirSwap_ = scheduler_.inFlight()[stepIndex].id;
    noteBlockedTeleports(puzzle, started, input, controller);
    if (readingLectern_ && !canReachLectern(puzzle)) {
        // Close as the admitted move starts, without suppressing held
        // movement. A blocked move or a distant mirror copy cannot close it.
        readingLectern_.reset();
        readingHero_ = invalidEntityId;
    }
    if (auto swapped = witchSwapDestinations(puzzle, started); !swapped.empty()) {
        lastWitchSwapDestinations_ = std::move(swapped);
        ++witchSwapSequence_;
    }
    inputLog_.push_back(
        input == MoveDirection::Up ? PlayerInput::Up
        : input == MoveDirection::Down ? PlayerInput::Down
        : input == MoveDirection::Left ? PlayerInput::Left
                                       : PlayerInput::Right);
    return StartOutcome::Started;
}

void GameplaySession::noteBlockedTeleports(const Puzzle& puzzle,
    const Action& step, MoveDirection input, EntityId controller)
{
    const auto& heroes = step.before.players;
    const auto othersWalked = [&](std::size_t self) {
        for (std::size_t other = 0; other < heroes.size(); ++other) {
            if (other == self || rules::playerControllerId(step.before, other) != controller) continue;
            const auto* after = rules::findUnit(step.after.players, rules::idAt(heroes, other), other);
            if (after && after->cell != heroes[other].cell) return true;
        }
        return false;
    };
    for (std::size_t index = 0; index < heroes.size(); ++index) {
        const auto& hero = heroes[index];
        if (hero.dead || hero.sliding ||
            rules::playerControllerId(step.before, index) != controller) continue;
        const auto attempted = rules::heroMovementTarget(puzzle, step.before, index, input);
        const bool teleports = attempted.teleportBeam == BeamColor::Pink;
        // Only a hero that another one left behind was refused this step. One
        // on its own did something else with it, such as opening a gate.
        const auto stride = othersWalked(index) && step.before.unlockedGates == step.after.unlockedGates
            ? rules::heroStrideTarget(puzzle, step.before, index, input) : std::nullopt;
        if (!teleports && !stride) continue;
        const EntityId id = rules::idAt(heroes, index);
        const auto* after = rules::findUnit(step.after.players, id, index);
        // A Druid does not go there, but reaches that far.
        bool changed = std::ranges::any_of(step.after.movables, [&](const auto& movable) {
            const auto* was = rules::findUnit(step.before.movables, movable.id);
            return movable.cell == attempted.cell && !movable.dead &&
                (was == nullptr || was->dead || was->type != movable.type);
        });
        // Nor was a hero refused that broke or moved what stood there.
        const auto answered = [&](const auto& before, const auto& after) {
            return std::ranges::any_of(before, [&](const auto& unit) {
                const auto* is = rules::findUnit(after, unit.id);
                return unit.cell == attempted.cell && rules::isLive(unit) &&
                    (is == nullptr || !rules::isLive(*is) || is->cell != unit.cell);
            });
        };
        changed = changed || (stride && (answered(step.before.movables, step.after.movables) ||
            answered(step.before.enemies, step.after.enemies)));
        if (after && after->cell == hero.cell && !changed) {
            noteBlockedStep({ controller, input, true, id,
                teleports ? std::optional(attempted.cell) : std::nullopt, stride });
        }
    }
}

bool GameplaySession::canReachLectern(const Puzzle& puzzle) const
{
    const auto& destination = scheduler_.projectedStateView();
    const auto hero =
        std::ranges::find(destination.players, readingHero_, &GameState::Player::id);
    if (hero == destination.players.end() || hero->dead) return false;
    const auto index = static_cast<std::size_t>(hero - destination.players.begin());
    return std::ranges::any_of(
        std::array { MoveDirection::Up, MoveDirection::Right,
            MoveDirection::Down, MoveDirection::Left },
        [&](MoveDirection direction) {
            const auto target =
                rules::heroMovementTarget(puzzle, destination, index, direction).cell;
            return target == *readingLectern_ && !puzzle.hasFenceBetween(hero->cell, target);
        });
}

std::vector<EntityId> GameplaySession::withoutEntitiesInFlight(
    std::vector<EntityId> candidates) const
{
    for (const ActionScheduler::InFlight& action : scheduler_.inFlight()) {
        if (candidates.empty()) break;
        const auto moving =
            StateDelta::changedEntityIds(action.plan.before, action.plan.after);
        std::erase_if(candidates, [&](EntityId id) {
            return contains(moving, id);
        });
    }
    return candidates;
}

GameplaySession::StartOutcome GameplaySession::tryStartAmbientMotion(
    const Puzzle& puzzle)
{
    const PlanningStamp stamp = planningStamp(puzzle);
    if (failedAmbientAttempt_.valid && failedAmbientAttempt_.stamp == stamp) {
        return failedAmbientAttempt_.outcome;
    }
    const StartOutcome outcome = planAmbientMotion(puzzle);
    failedAmbientAttempt_ = { stamp, invalidEntityId, outcome,
        outcome != StartOutcome::Started };
    return outcome;
}

GameplaySession::StartOutcome GameplaySession::tryStartFalls(const Puzzle& puzzle)
{
    const PlanningStamp stamp = planningStamp(puzzle);
    if (failedFallAttempt_.valid && failedFallAttempt_.stamp == stamp) {
        return failedFallAttempt_.outcome;
    }
    const auto attempt = [&] {
        const GameState& current = planningState();
        if (!rules::anythingFalls(puzzle, current)) {
            fallenLayer_.clear();
            return StartOutcome::Impossible;
        }
        // What falls together stays level, so all of it waits for a swap in the air.
        if (midAirSwap_ && std::ranges::any_of(scheduler_.inFlight(),
                [this](const auto& action) { return action.id == *midAirSwap_; })) {
            return StartOutcome::Impossible;
        }
        std::vector<EntityId> onTheirWay;
        for (const ActionScheduler::InFlight& action : scheduler_.inFlight()) {
            const auto moving =
                StateDelta::changedEntityIds(action.plan.before, action.plan.after);
            onTheirWay.insert(onTheirWay.end(), moving.begin(), moving.end());
        }
        auto falls = plans::planFalls(
            puzzle, current, std::move(onTheirWay), config::fallSecondsPerLayer);
        if (!falls) return StartOutcome::Impossible;
        const auto fallers =
            StateDelta::changedEntityIds(falls->action.before, falls->action.after);
        falls->action.playerMoveCountBefore = playerMoveCount_;
        falls->action.playerMoveCountAfter = playerMoveCount_;
        ActionScheduler::Pending pending = makePending(puzzle, std::move(*falls));
        pending.independent = true;
        if (!actionAdmissionAllows({ &pending, 1 })) return StartOutcome::Impossible;
        const std::size_t group = !undoGroups_.empty() ? undoGroups_.back()
            : scheduler_.inFlight().empty()            ? 0
                                            : scheduler_.inFlight().front().causalGroup;
        if (!std::holds_alternative<ActionScheduler::Started>(
                scheduler_.tryStart(std::move(pending), group))) {
            return StartOutcome::Refused;
        }
        fallenLayer_.insert(fallenLayer_.end(), fallers.begin(), fallers.end());
        return StartOutcome::Started;
    };
    const StartOutcome outcome = attempt();
    failedFallAttempt_ = { stamp, invalidEntityId, outcome, outcome != StartOutcome::Started };
    return outcome;
}

bool GameplaySession::robotHasRiderInFlight(EntityId robot) const
{
    for (const auto& action : scheduler_.inFlight()) {
        // Include the destination stack: a boarding hero still travels
        // from the ledge when the dwell expires and must retain support.
        if (actionMovesPlatformRider(action.plan, robot)) return true;
    }
    return false;
}

bool GameplaySession::actionUsesMovingPlatformSupport(const Action& action) const
{
    for (const auto& moving : scheduler_.inFlight()) {
        const auto count = std::min(moving.plan.before.movables.size(),
            moving.plan.after.movables.size());
        for (std::size_t index = 0; index < count; ++index) {
            const auto& before = moving.plan.before.movables[index];
            const auto& after = moving.plan.after.movables[index];
            if (!tileTypeIsMovableObject(before.type) ||
                xy(before.cell) == xy(after.cell)) continue;
            const EntityId robot = rules::idAt(moving.plan.before.movables, index);
            // A new plan must not board the old top of a platform already on
            // its way elsewhere. Its base and the hero's top-level path use
            // different cells, so ordinary path reservations cannot catch it.
            if (actionMovesPlatformRider(action, robot)) return true;
        }
    }
    return false;
}

GameplaySession::StartOutcome GameplaySession::planAmbientMotion(const Puzzle& puzzle)
{
    const GameState& current = planningState();
    // Whatever is in the air comes down first.
    if (const StartOutcome falling = tryStartFalls(puzzle); falling == StartOutcome::Started) {
        return falling;
    }
    if (std::optional<plans::PlannedAction> standoff = plans::planStandoff(
            puzzle,
            current,
            withoutEntitiesInFlight(
                rules::unitsAtStandoff(puzzle, current)),
            stepRates_,
            stepDurationSeconds_)) {
        return beginUncountedAction(puzzle, std::move(*standoff));
    }

    // Momentum before belts, matching the order the rules resolve intents in:
    // a slide overrides the belt under it, and an entity only becomes a rider
    // once it has stopped.
    if (std::optional<plans::PlannedAction> slide = plans::planSlides(
            puzzle,
            current,
            withoutEntitiesInFlight(plans::slidingEntities(current)),
            stepRates_,
            stepDurationSeconds_,
            activeHeroController_)) {
        const std::size_t group = continuationCausalGroup(slide->action);
        return beginUncountedAction(puzzle, std::move(*slide), group);
    }

    auto conveyorActors = withoutEntitiesInFlight(plans::conveyorRiders(puzzle, current));
    std::erase_if(conveyorActors, [&](EntityId id) { return robotHasRiderInFlight(id); });
    // Belts and currents run on separate clocks. Keep each surface's riders
    // together so a following platform can enter the cell its leader vacates.
    const auto streamActors = plans::waterStreamRiders(puzzle, current);
    const auto firstStreamActor = std::stable_partition(
        conveyorActors.begin(), conveyorActors.end(), [&](EntityId id) {
            return !contains(streamActors, id);
        });
    if (std::optional<plans::PlannedAction> ride = plans::planConveyorRides(
            puzzle,
            current,
            { conveyorActors.begin(), firstStreamActor },
            stepRates_,
            stepDurationSeconds_,
            activeHeroController_)) {
        return beginUncountedAction(puzzle, std::move(*ride));
    }
    if (std::optional<plans::PlannedAction> ride = plans::planConveyorRides(
            puzzle,
            current,
            { firstStreamActor, conveyorActors.end() },
            stepRates_,
            stepDurationSeconds_ * config::lilyPadMovementDurationMultiplier,
            activeHeroController_)) {
        return beginUncountedAction(puzzle, std::move(*ride));
    }

    const auto waits = [&](EntityId id) {
        return robotHasRiderInFlight(id) || std::ranges::any_of(robotPatrolPauses_, [id](const auto& pause) {
            return pause.robot == id && pause.remainingSeconds > 0.0f;
        });
    };
    // Asked again whenever anything moves, mostly while every robot waits.
    if (!plans::anyPatrollingRobot(current, [&](EntityId id) { return !waits(id); })) {
        return StartOutcome::Impossible;
    }
    auto robotActors = withoutEntitiesInFlight(plans::patrollingRobots(current));
    std::erase_if(robotActors, waits);
    if (std::optional<plans::PlannedAction> patrol = plans::planRobotPatrols(
            puzzle,
            current,
            robotActors,
            stepRates_,
            config::robotPatrolSecondsPerTile,
            activeHeroController_)) {
        const auto changed = StateDelta::changedEntityIds(
            patrol->action.before, patrol->action.after);
        std::erase_if(robotActors, [&](EntityId id) {
            return !contains(changed, id);
        });
        const StartOutcome outcome = beginUncountedAction(puzzle, std::move(*patrol));
        if (outcome == StartOutcome::Started) {
            robotPatrolActions_.push_back(
                { scheduler_.inFlight().back().id, std::move(robotActors) });
        }
        return outcome;
    }

    return StartOutcome::Impossible;
}

GameplaySession::StartOutcome GameplaySession::tryStartActivationAction(
    const Puzzle& puzzle)
{
    PlanningStamp stamp = planningStamp(puzzle);
    if (moving()) {
        // Asked in every frame while the key waits, and it follows every mirror.
        if (!activationWait_.valid || !(activationWait_.stamp == stamp)) {
            const bool waits = waitsToActivate(puzzle);
            stamp = planningStamp(puzzle);
            activationWait_ = { stamp, waits, true };
        }
        if (activationWait_.waits) return StartOutcome::Refused;
    }
    if (failedActivationAttempt_.valid && failedActivationAttempt_.stamp == stamp) {
        return failedActivationAttempt_.outcome;
    }
    const StartOutcome outcome = planActivationAction(puzzle);
    failedActivationAttempt_ = { stamp, invalidEntityId, outcome,
        outcome != StartOutcome::Started };
    return outcome;
}

GameplaySession::StartOutcome GameplaySession::planActivationAction(const Puzzle& puzzle)
{
    const GameState& current = planningState();
    std::optional<rules::MirrorActivationPreview> activation =
        rules::previewActivation(puzzle, current, /*leavesFalling=*/true);
    if (!activation) {
        return StartOutcome::Impossible;
    }

    const StartOutcome outcome = beginUncountedAction(puzzle, {
        .action = plans::fromMirrorPreview(current, *activation, stepDurationSeconds_),
        .turretShots = firstLegShotCues(std::move(activation->turretShots)),
        .pistonChanges = firstLegPistonCues(activation->pistonChanges),
        .lightMoves = firstLegLightCues(activation->lightMoves),
        .pulsedButtons = std::move(activation->pulsedButtons),
        .pressurePlateActivityChanged = activation->pressurePlateActivityChanged,
    });
    if (outcome != StartOutcome::Started) {
        return outcome;
    }
    autoMotionPaused_ = false;
    lastMirrorSwapDestinations_.clear();
    for (const rules::MirrorEntityPreview& entity : activation->entities) {
        lastMirrorSwapDestinations_.push_back(entity.destination);
    }
    if (!activation->entities.empty()) {
        ++mirrorActivationSequence_;
    }
    inputLog_.push_back(PlayerInput::Interact);
    return StartOutcome::Started;
}

GameplaySession::StartOutcome GameplaySession::tryStartGemAction(
    const Puzzle& puzzle, EntityId controller)
{
    const GameState& current = planningState();
    std::vector<rules::PistonChange> pistonChanges;
    std::vector<rules::LightMove> lightMoves;
    auto handled = rules::handleGem(puzzle, current, controller, &pistonChanges, &lightMoves,
        /*leavesFalling=*/true);
    if (!handled) return StartOutcome::Impossible;
    const bool signalsChanged =
        !pistonChanges.empty() || worldSignalsChanged(puzzle, current, *handled);
    const StartOutcome outcome = beginUncountedAction(puzzle, {
        .action = {
            .before = current,
            .after = std::move(*handled),
            .durationSeconds = stepDurationSeconds_,
        },
        .pistonChanges = firstLegPistonCues(pistonChanges),
        .lightMoves = firstLegLightCues(lightMoves),
        .pressurePlateActivityChanged = signalsChanged,
    });
    if (outcome == StartOutcome::Started) {
        autoMotionPaused_ = false;
        inputLog_.push_back(PlayerInput::HandleGem);
    }
    return outcome;
}

GameplaySession::StartOutcome GameplaySession::tryStartUndoMove(const Puzzle& puzzle)
{
    if (undoHistory_.empty()) {
        return StartOutcome::Impossible;
    }
    // Undo is only permitted when nothing is in flight. That keeps the undo
    // stack a linear sequence of invertible whole-world transitions, rather
    // than the DAG that overlapping actions would make of it.
    //
    // Refused rather than impossible: the history is there and the player is
    // entitled to it, just not this instant. A queued undo waits for the world
    // to go quiet, and goes stale if it never does.
    if (moving()) {
        return StartOutcome::Refused;
    }

    Action action = plans::inverted(undoHistory_.back());
    action.durationSeconds = action.presentation.empty()
        ? stepDurationSeconds_
        : action.presentation.durationSeconds;
    action.facingDirection = plans::firstPlayerMovementDirection(
        action.after, action.before);
    const StartOutcome outcome = beginWorldRewrite(puzzle, std::move(action));
    if (outcome != StartOutcome::Started) {
        return outcome;
    }
    autoMotionPaused_ = true;
    robotPatrolPauses_.clear();
    robotPatrolActions_.clear();
    inputLog_.push_back(PlayerInput::Undo);
    return StartOutcome::Started;
}

GameplaySession::StartOutcome GameplaySession::tryStartRestart(
    const Puzzle& puzzle)
{
    // Same reasoning as undo: a restart rewrites the whole world, so it cannot
    // share it with an action that planned against the old one.
    if (moving()) {
        return StartOutcome::Refused;
    }

    std::optional<Action> action =
        plans::restart(puzzle, state(), stepDurationSeconds_);
    if (!action) {
        return StartOutcome::Impossible;
    }

    action->playerMoveCountBefore = playerMoveCount_;
    action->playerMoveCountAfter = 0;
    const StartOutcome outcome = beginWorldRewrite(puzzle, std::move(*action));
    if (outcome != StartOutcome::Started) {
        return outcome;
    }
    autoMotionPaused_ = false;
    // A restart begins a fresh attempt; the log describes that attempt only.
    scheduler_.mutableInFlight().back().silentReset = true;
    robotPatrolPauses_.clear();
    robotPatrolActions_.clear();
    inputLog_.clear();
    return StartOutcome::Started;
}

GameplaySession::StartOutcome GameplaySession::tryStartHeldDirection(
    const Puzzle& puzzle,
    MoveDirection direction,
    std::optional<MoveDirection> queuedDirection,
    EntityId controller)
{
    const StartOutcome outcome = tryStartPlayerStep(
        puzzle, direction, controller);
    if (outcome != StartOutcome::Started) {
        return outcome;
    }

    if (queuedDirection && !hasPendingMove(*queuedDirection, controller)) {
        enqueue({
            .type = CommandType::Move,
            .direction = *queuedDirection,
            .controller = controller,
        });
    }

    return StartOutcome::Started;
}

bool GameplaySession::isStale(const Command& command) const
{
    // The scheduler's clock runs only while something is in flight, so a
    // command entered into an idle world never ages out from under the player.
    return scheduler_.clockSeconds() - command.queuedAtSeconds >
        commandStalenessSeconds;
}

bool GameplaySession::hasPendingMove(
    MoveDirection direction, EntityId controller) const
{
    return std::ranges::any_of(pendingCommands_, [=](const Command& command) {
        return command.type == CommandType::Move &&
            command.direction == direction && command.controller == controller;
    });
}

void GameplaySession::setActiveActionPresentation(
    ActionPresentationTimeline presentation)
{
    if (const ActionScheduler::InFlight* action = scheduler_.oldest()) {
        setActionPresentation(action->id, std::move(presentation));
    }
}

void GameplaySession::setActionPresentation(
    std::size_t actionId, ActionPresentationTimeline presentation)
{
    ActionScheduler::InFlight* action = scheduler_.find(actionId);
    if (action == nullptr) {
        return;
    }
    const auto pistonBoundary = [&](const ActionPresentationTimeline& timeline) {
        float boundary = action->mechanicalDurationSeconds;
        for (const auto& track : timeline.controls) {
            if (std::ranges::any_of(action->pistonChanges, [&](const auto& cue) {
                    return cue.change.cell == track.cell;
                })) {
                boundary = std::max(boundary, track.startSeconds + track.durationSeconds);
            }
        }
        return boundary;
    };
    // A slide is admitted with the step that caused it. If its piston still
    // has return travel, keep that consequence deferred until the recorded
    // stroke finishes rather than letting two actions drive the same head.
    const float pistonDelay = std::max(
        pistonBoundary(presentation) - pistonBoundary(action->plan.presentation), 0.0f);
    // The plan knows how mirrors put things down, and the timeline when.
    presentation.overturned = std::move(action->plan.presentation.overturned);
    for (ActionOverturnTrack& track : presentation.overturned) {
        track.startSeconds = std::min(track.startSeconds, presentation.durationSeconds);
    }
    action->plan.presentation = std::move(presentation);
    // Initial/rest animation tracks can make a timeline structurally non-empty
    // without giving it any playback time. Keep the mechanic's planned duration
    // in that case; otherwise state-only actions (such as a turret volley) would
    // commit immediately and their delayed effects would outlive the action.
    if (action->plan.presentation.durationSeconds > 0.0f) {
        action->plan.durationSeconds =
            action->plan.presentation.durationSeconds;
        action->elapsedSeconds =
            std::min(action->elapsedSeconds, action->plan.durationSeconds);
    }
    if (pistonDelay > 0.0f) scheduler_.delayDeferredConsequences(actionId, pistonDelay);
}

void GameplaySession::setActionPresentationLegEnds(
    std::size_t actionId, std::vector<float> legEnds)
{
    if (auto* action = scheduler_.find(actionId)) {
        action->presentationLegEnds = std::move(legEnds);
    }
}

void GameplaySession::setActionDuration(
    std::size_t actionId, float durationSeconds)
{
    ActionScheduler::InFlight* action = scheduler_.find(actionId);
    if (action == nullptr) {
        return;
    }
    action->plan.durationSeconds = std::max(durationSeconds, 0.0f);
    action->elapsedSeconds =
        std::min(action->elapsedSeconds, action->plan.durationSeconds);
}

GameplaySession::StartOutcome GameplaySession::beginAction(
    const Puzzle& puzzle, plans::PlannedAction planned, std::size_t causalGroup)
{
    const bool usesMovingPlatform = actionUsesMovingPlatformSupport(planned.action);
    ActionScheduler::Pending pending = makePending(puzzle, std::move(planned));
    if (!actionAdmissionAllows({ &pending, 1 })) {
        return StartOutcome::Impossible;
    }
    return !usesMovingPlatform &&
            std::holds_alternative<ActionScheduler::Started>(
                scheduler_.tryStart(std::move(pending), causalGroup))
        ? StartOutcome::Started : StartOutcome::Refused;
}

GameplaySession::StartOutcome GameplaySession::beginUncountedAction(
    const Puzzle& puzzle, plans::PlannedAction planned, std::size_t causalGroup)
{
    planned.action.playerMoveCountBefore = playerMoveCount_;
    planned.action.playerMoveCountAfter = playerMoveCount_;
    return beginAction(puzzle, std::move(planned), causalGroup);
}

GameplaySession::StartOutcome GameplaySession::beginWorldRewrite(
    const Puzzle& puzzle, Action action)
{
    const bool signalsChanged = worldSignalsChanged(puzzle, action.before, action.after);
    return beginAction(puzzle, {
        .action = std::move(action),
        .pressurePlateActivityChanged = signalsChanged,
    });
}

bool GameplaySession::actionAdmissionAllows(
    std::span<const ActionScheduler::Pending> actions) const
{
    if (!actionAdmissionPolicy_) {
        return true;
    }

    GameState projected = projectedStateView();
    for (const ActionScheduler::Pending& pending : actions) {
        StateDelta::between(pending.plan.before, pending.plan.after)
            .applyTo(projected);
    }
    return actionAdmissionPolicy_(projected);
}

ActionScheduler::Pending GameplaySession::makePending(
    const Puzzle& puzzle, plans::PlannedAction planned, ActionDeferral deferral)
{
    const GameState& before = planned.action.before;
    planned.pressurePlateActivityChanged |= !planned.pulsedButtons.empty();
    ActionReservations reservations = plans::reservationsFor(planned);
    // An already-facing hero can break a stone or unlock a gate without
    // changing any of its own state. Hold its cell until that effort finishes,
    // just as a walk holds its actor, so another input cannot move it.
    for (std::size_t index = 0; index < before.players.size(); ++index) {
        if (plans::stoneBrokenByPlayer(puzzle, planned.action, index) ||
            plans::redGateUnlockedByPlayer(puzzle, planned.action, index)) {
            reservations.cells.push_back({ .cell = before.players[index].cell });
        }
    }
    std::vector<float> legDurationsSeconds;
    if (planned.liftComesFirst || plans::movesOnWater(puzzle, planned)) {
        // Reservation steps use the normal world clock. Skipping stones can
        // arrive before a claim begins; coasting leaves can leave after it
        // expires, and so can a hero who waits for a lift. Keep their paths
        // reserved until the whole action commits.
        for (Reservation& reservation : reservations.cells) {
            reservation.firstStep = 0;
            reservation.lastStep.reset();
        }
        legDurationsSeconds = plans::legDurations(
            &puzzle, before, planned.legs, planned.action.durationSeconds);
    }
    for (const auto& change : planned.crystalChanges) {
        if (const auto* actor = rules::findUnit(before.players, change.actor)) {
            reservations.cells.push_back({ .cell = actor->cell, .firstStep = 0, .lastStep = 1 });
        }
    }
    return {
        .plan = std::move(planned.action),
        .reservations = std::move(reservations),
        // As the planner left them, so an activation still has none. The
        // presentation animates legs tile by tile, pairing entities by position
        // between them, and cannot cope with an action that adds a player.
        .legs = std::move(planned.legs),
        .legDurationsSeconds = std::move(legDurationsSeconds),
        .turretShots = std::move(planned.turretShots),
        .portalTransits = std::move(planned.portalTransits),
        .crystalChanges = std::move(planned.crystalChanges),
        .pistonChanges = std::move(planned.pistonChanges),
        .lightMoves = std::move(planned.lightMoves),
        .pulsedButtons = std::move(planned.pulsedButtons),
        .deferral = deferral,
    };
}

} // namespace sokoban
