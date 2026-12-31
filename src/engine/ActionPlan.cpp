#include "engine/ActionPlan.hpp"

#include "engine/Beams.hpp"
#include "engine/EntityPose.hpp"
#include "engine/Lookup.hpp"
#include "engine/StateDelta.hpp"
#include "engine/StateUnits.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace sokoban::plans {
namespace {

using rules::idAt;
using rules::isLive;

std::optional<MoveDirection> movementDirection(
    GridPosition3 from,
    GridPosition3 to,
    const Puzzle* puzzle = nullptr)
{
    if (puzzle) {
        for (const auto direction : { MoveDirection::Up,
                                      MoveDirection::Right,
                                      MoveDirection::Down,
                                      MoveDirection::Left }) {
            const auto exit =
                puzzle->portalCrossing(from, rules::directionOffset(direction));
            if (exit && exit->exit.x == to.x && exit->exit.y == to.y &&
                to.z <= exit->exit.z) {
                return direction;
            }
        }
    }
    const int deltaX = to.x - from.x;
    const int deltaY = to.y - from.y;
    if (deltaX < 0) {
        return MoveDirection::Left;
    }
    if (deltaX > 0) {
        return MoveDirection::Right;
    }
    if (deltaY < 0) {
        return MoveDirection::Up;
    }
    if (deltaY > 0) {
        return MoveDirection::Down;
    }
    return std::nullopt;
}

// Whether a movable or enemy that stood in `from` left it for a cell that
// `accepts` allows.
template <typename Accepts>
[[nodiscard]] bool anyUnitLeft(
    const GameState& before, const GameState& after, GridPosition3 from, Accepts accepts)
{
    const auto anyLeft = [&](const auto& was, const auto& is) {
        for (std::size_t i = 0; i < std::min(was.size(), is.size()); ++i) {
            if (was[i].cell == from && is[i].cell != from && accepts(is[i].cell)) {
                return true;
            }
        }
        return false;
    };
    return anyLeft(before.movables, after.movables) || anyLeft(before.enemies, after.enemies);
}

// A push is a movable or enemy that was in the cell the player stepped into
// and is no longer there. Only direct input pushes, so this is not derived for
// automatic steps.
[[nodiscard]] bool derivePlayerPushing(
    const Puzzle& puzzle,
    const GameState& before,
    const GameState& after,
    MoveDirection playerInput)
{
    for (std::size_t index = 0; index < before.players.size(); ++index) {
        const auto abilities = rules::heroAbilities(puzzle, before, index);
        if (abilities.pushPower == 0) {
            continue;
        }
        const auto attempted = rules::heroMovementTarget(puzzle, before, index, playerInput);
        if (attempted.teleportBeam) continue;
        const bool swaps = abilities.has(CharacterAbility::Swap);
        if (anyUnitLeft(before, after, attempted.cell, [&](GridPosition3 cell) {
                return !swaps || cell != before.players[index].cell;
            })) {
            return true;
        }
    }
    return false;
}

// A pull is a movable unit that began directly behind a moving player and
// ended in the column of the cell that player vacated, or past it when orange
// light lengthened its step. The z coordinate may differ when the
// pulled unit falls or sinks after entering that cell.
[[nodiscard]] bool derivePlayerPulling(
    const Puzzle& puzzle,
    const GameState& before,
    const GameState& after,
    std::optional<MoveDirection> playerInput)
{
    const std::size_t count = std::min(before.players.size(), after.players.size());
    for (std::size_t index = 0; index < count; ++index) {
        const GameState::Player& player = before.players[index];
        if (!player.abilities(puzzle.character()).has(CharacterAbility::Pull)) {
            continue;
        }
        if (playerInput && !player.sliding &&
            rules::heroMovementTarget(puzzle, before, index, *playerInput).teleportBeam) {
            continue;
        }
        const std::optional<MoveDirection> direction =
            movementDirection(player.cell, after.players[index].cell, &puzzle);
        if (!direction) {
            continue;
        }
        const GridPosition3 behind =
            rules::movementTarget(player.cell, rules::rotateDirection(*direction, 2));
        if (anyUnitLeft(before, after, behind, [&](GridPosition3 cell) {
                return xy(cell) == xy(player.cell) ||
                    (movementDirection(behind, cell) == direction &&
                        (cell.x == behind.x || cell.y == behind.y));
            })) {
            return true;
        }
    }
    return false;
}

// Appends every entity whose value changed, which is what this leg wrote.
void addChanged(
    const GameState& before, const GameState& after, std::vector<EntityId>& into)
{
    for (const EntityId id : StateDelta::changedEntityIds(before, after)) {
        if (!contains(into, id)) {
            into.push_back(id);
        }
    }
}

// Momentum among the entities this plan owns.
//
// Judging it over the whole board would let a block sliding under some *other*
// action keep this chain looping, producing legs in which nothing of this
// action's own moves.
[[nodiscard]] bool anySlideMomentumWithin(
    const GameState& state, const std::vector<EntityId>& closure)
{
    bool found = false;
    rules::forEachUnit(state, [&](EntityId id, const auto& unit) {
        found = found || (isLive(unit) && unit.sliding &&
            contains(closure, id));
    });
    return found;
}

// What slides at its own speed: stones that skip, then everything on the ground, then
// pads that coast, with what rides on them.
enum class SlideClock : uint8_t { Skip, Ground, Pad };

template <class Unit>
[[nodiscard]] SlideClock slideClockOf(const GameState& state, const Unit& unit)
{
    if (rules::lilyPadAt(state, unit.cell)) return SlideClock::Pad;
    if constexpr (requires { unit.type; }) {
        if (tileTypeIsSkippingStone(unit.type)) return SlideClock::Skip;
    }
    return SlideClock::Ground;
}

template <class Visit>
void forEachSlider(const GameState& state, const std::vector<EntityId>& among, Visit&& visit)
{
    rules::forEachUnit(state, [&](EntityId id, const auto& unit) {
        if (isLive(unit) && unit.sliding && contains(among, id)) visit(id, slideClockOf(state, unit));
    });
}

[[nodiscard]] bool slidesOnSeveralClocks(
    const GameState& state, const std::vector<EntityId>& among)
{
    std::optional<SlideClock> first;
    bool several = false;
    forEachSlider(state, among, [&](EntityId, SlideClock clock) {
        several = several || first.value_or(clock) != clock;
        first = clock;
    });
    return several;
}

[[nodiscard]] bool anyPadDriftsWithin(const GameState& state, const std::vector<EntityId>& among)
{
    bool drifts = false;
    forEachSlider(state, among, [&](EntityId, SlideClock clock) { drifts |= clock == SlideClock::Pad; });
    return drifts;
}

[[nodiscard]] bool anyFallsWithin(const Puzzle& puzzle, const GameState& state,
    const std::vector<EntityId>& closure)
{
    return rules::anythingFalls(puzzle, state) && std::ranges::any_of(closure,
        [&](EntityId id) { return rules::isFalling(puzzle, state, id); });
}

// The one planning core. Every planner is this with a different scope and a
// different answer to whether it chains, which keeps them from drifting apart.
[[nodiscard]] std::optional<plans::PlannedAction> planScoped(
    const Puzzle& puzzle,
    const GameState& state,
    std::optional<MoveDirection> playerInput,
    const rules::StepRates& rates,
    float stepDurationSeconds,
    const rules::StepScope& scope,
    bool chainSlides,
    int maxLegs = plans::maxChainedSteps)
{
    rules::StepResult first = rules::scopedStepWithEvents(
        puzzle, state, playerInput, rates, scope);
    if (first.state == state && first.pistonChanges.empty()) {
        return std::nullopt;
    }

    plans::PlannedAction planned;
    planned.crystalChanges = std::move(first.crystalChanges);
    const auto addLeg = [&](rules::StepResult step) {
        if (step.calledLift && planned.legs.empty() && plans::anyPlayerMoved(*step.calledLift, step.state) &&
            plans::stepDurationWeight(&puzzle, state, *step.calledLift) == 0.0f) {
            planned.legs.push_back(std::move(*step.calledLift));
            planned.liftComesFirst = true;
        }
        const std::size_t legIndex = planned.legs.size();
        planned.legs.push_back(std::move(step.state));
        planned.pressurePlateActivityChanged |= step.pressurePlateActivityChanged;
        for (const auto& change : step.pistonChanges) {
            planned.pistonChanges.push_back({ change, legIndex });
        }
        for (const auto& move : step.lightMoves) {
            planned.lightMoves.push_back({ move, move.onElevator && planned.liftComesFirst ? 0 : legIndex });
        }
        for (const auto& transit : step.portalTransits) {
            planned.portalTransits.push_back({ transit, legIndex });
        }
        for (rules::TurretShot& shot : step.turretShots) {
            planned.turretShots.push_back({ std::move(shot), legIndex });
        }
    };
    const bool pushedAlly = first.playerPushedAlly;
    addLeg(std::move(first));

    if (chainSlides) {
        // The scope grows as planning discovers the closure: a block that gets
        // pushed onto ice has to keep sliding under this same action, and it
        // was not named when the action began.
        rules::StepScope chainScope = scope;
        addChanged(state, planned.legs.back(), chainScope.actors);

        // What slides over an edge ends the chain: it comes down on its own
        // clock, and whatever still slides goes on beside it.
        // So does whatever starts to slide on another clock, as a pad does that a
        // stone has skipped past. A pad that a stone lands on goes tile by tile too.
        while (static_cast<int>(planned.legs.size()) < maxLegs &&
            anySlideMomentumWithin(planned.legs.back(), chainScope.actors) &&
            !slidesOnSeveralClocks(planned.legs.back(), chainScope.actors) &&
            !anyPadDriftsWithin(planned.legs.back(), chainScope.actors) &&
            !anyFallsWithin(puzzle, planned.legs.back(), chainScope.actors)) {
            const GameState& current = planned.legs.back();
            rules::StepResult step = rules::scopedStepWithEvents(
                puzzle, current, std::nullopt, rates, chainScope);
            if (step.state == current && step.pistonChanges.empty()) {
                // Momentum that cannot be spent - nothing would change by
                // asking again, so stop rather than spin.
                planned.pressurePlateActivityChanged |= step.pressurePlateActivityChanged;
                break;
            }
            addChanged(current, step.state, chainScope.actors);
            addLeg(std::move(step));
        }
    }

    ActionPlan& plan = planned.action;
    plan.before = state;
    plan.after = planned.legs.back();
    float durationWeight = 0.0f;
    const GameState* previous = &state;
    for (const auto& leg : planned.legs) {
        durationWeight += plans::stepDurationWeight(&puzzle, *previous, leg);
        previous = &leg;
    }
    plan.durationSeconds = stepDurationSeconds * (durationWeight > 0.0f ? durationWeight : 1.0f);

    // Only the leg that the hero walks first is input-driven, so a push or pull
    // is judged there.
    const std::size_t walk = planned.liftComesFirst ? 1 : 0;
    const GameState& start = walk ? planned.legs.front() : state;
    const GameState& firstLeg = planned.legs[walk];
    if (plans::anyPlayerMoved(start, firstLeg)) {
        plan.playerPushing = playerInput &&
            (pushedAlly || derivePlayerPushing(puzzle, start, firstLeg, *playerInput));
        plan.playerPulling = derivePlayerPulling(puzzle, start, firstLeg, playerInput);
    }
    plan.facingDirection = playerInput;
    if (!playerInput) {
        // Nothing was driving a facing, so take it from whoever moved - a
        // conveyor rider or a sliding player still turns to face their travel.
        const auto transit = std::ranges::find_if(planned.portalTransits, [&](const auto& cue) {
            return cue.legIndex == walk && cue.transit.target.kind == EntityKind::Player;
        });
        plan.facingDirection = transit != planned.portalTransits.end()
            ? transit->transit.direction
            : plans::firstPlayerMovementDirection(start, firstLeg);
    }
    return planned;
}

// The motion of exactly these entities, which nobody's input drives.
[[nodiscard]] std::optional<plans::PlannedAction> planMotionOf(
    std::vector<EntityId> actors,
    const Puzzle& puzzle,
    const GameState& state,
    const rules::StepRates& rates,
    float stepDurationSeconds,
    bool chainSlides = false,
    int maxLegs = plans::maxChainedSteps)
{
    std::erase(actors, invalidEntityId);
    if (actors.empty()) {
        // An empty scope is the whole world, which is emphatically not what an
        // empty set of actors means.
        return std::nullopt;
    }
    return planScoped(puzzle, state, std::nullopt, rates, stepDurationSeconds,
        { .actors = std::move(actors), .deferLilyPadStreamRides = chainSlides,
            .leavesFalling = true }, chainSlides, maxLegs);
}

// The slide of what goes at one speed. Beside something that slides at another, only a
// stone is planned to its end, as long as it meets none of that on its way: the rest
// goes on tile by tile, so that each sees where the others are by then. A pad always
// does: a hero on it can step off or use a mirror at every tile.
[[nodiscard]] std::optional<plans::PlannedAction> planSlidesOnOneClock(
    const Puzzle& puzzle,
    const GameState& state,
    const std::vector<EntityId>& sliders,
    const rules::StepRates& rates,
    float stepDurationSeconds)
{
    if (sliders.empty()) return std::nullopt;
    const std::vector<EntityId> all = plans::slidingEntities(state);
    std::optional<SlideClock> clock;
    forEachSlider(state, sliders, [&](EntityId, SlideClock its) { clock = its; });
    if (clock != SlideClock::Pad && !slidesOnSeveralClocks(state, all)) {
        return planMotionOf(sliders, puzzle, state, rates, stepDurationSeconds, true);
    }
    if (clock == SlideClock::Skip) {
        auto whole = planMotionOf(sliders, puzzle, state, rates, stepDurationSeconds, true);
        if (!whole) return whole;
        const auto changed = StateDelta::changedEntityIds(whole->action.before, whole->action.after);
        if (std::ranges::none_of(all, [&](EntityId id) {
                return !contains(sliders, id) && contains(changed, id);
            })) return whole;
    }
    return planMotionOf(sliders, puzzle, state, rates, stepDurationSeconds, true, 1);
}

// Everyone still alive in one authored hero's control group. A missing
// controller selects the first group for callers predating independent heroes.
[[nodiscard]] std::vector<EntityId> controlledLivingPlayers(
    const GameState& state, EntityId controller)
{
    std::vector<EntityId> ids;
    if (state.players.empty()) {
        return ids;
    }
    if (controller == invalidEntityId) {
        controller = rules::playerControllerId(state, 0);
    }
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        if (!state.players[i].dead &&
            rules::playerControllerId(state, i) == controller) {
            ids.push_back(idAt(state.players, i));
        }
    }
    return ids;
}

// The cell a hero's step reached for when the hero spent it there without
// leaving its own column.
[[nodiscard]] std::optional<GridPosition3> stationaryEffortCell(
    const Puzzle& puzzle, const GameState& before, const GameState& after,
    std::optional<MoveDirection> direction, std::size_t playerIndex)
{
    if (!direction || playerIndex >= before.players.size()) return std::nullopt;
    const auto& player = before.players[playerIndex];
    if (player.dead || player.sliding) return std::nullopt;
    const auto* moved =
        rules::findUnit(after.players, idAt(before.players, playerIndex), playerIndex);
    if (!moved || xy(moved->cell) != xy(player.cell) || rules::playerFacing(*moved) != *direction) {
        return std::nullopt;
    }
    const auto attempted = rules::heroMovementTarget(puzzle, before, playerIndex, *direction);
    return attempted.teleportBeam ? std::nullopt : std::optional { attempted.cell };
}

// Calls `uses(light, cell)` for the hero whose effort reached for `cell`, and
// then for each unit in line ahead of it, which a push that fails leaves to
// use its own light on the cell that it would have gone to. Stops at the first
// that answers.
template <typename Uses>
[[nodiscard]] auto firstUseInLine(const Puzzle& puzzle, const GameState& before,
    MoveDirection direction, std::size_t playerIndex, GridPosition3 cell, Uses uses)
    -> decltype(uses(rules::LightPowers {}, cell))
{
    if (auto used = uses(rules::lightPowersAt(puzzle, before, before.players[playerIndex].cell), cell)) {
        return used;
    }
    const std::size_t units = before.players.size() + before.movables.size() + before.enemies.size();
    for (std::size_t link = 0; link < units; ++link) {
        const auto unit = rules::liveUnitAt(before, cell);
        if (!unit || puzzle.portalCrossing(cell, rules::directionOffset(direction)) ||
            rules::unitTeleportTarget(puzzle, before, *unit, direction)) {
            break;
        }
        const auto light = rules::lightPowersOf(puzzle, before, *unit);
        cell = rules::movementTarget(cell, direction, light.stepDistance);
        if (auto used = uses(light, cell)) {
            return used;
        }
    }
    return std::nullopt;
}

} // namespace

std::optional<std::size_t> stoneBrokenByPlayer(
    const Puzzle& puzzle, const GameState& before, const GameState& after,
    std::optional<MoveDirection> direction, std::size_t playerIndex)
{
    const auto target = stationaryEffortCell(puzzle, before, after, direction, playerIndex);
    if (!target) {
        return std::nullopt;
    }
    return firstUseInLine(puzzle, before, *direction, playerIndex, *target,
        [&](const rules::LightPowers& light, GridPosition3 cell) -> std::optional<std::size_t> {
            if (!light.breaksStones) return std::nullopt;
            for (std::size_t index = 0; index < before.movables.size(); ++index) {
                const auto& stone = before.movables[index];
                if (!isLive(stone) || !tileTypeIsStone(stone.type) || stone.cell != cell) continue;
                const auto* remains =
                    rules::findUnit(after.movables, idAt(before.movables, index), index);
                if (remains && remains->dead && !remains->fallen && remains->cell == stone.cell) {
                    return index;
                }
            }
            return std::nullopt;
        });
}

std::optional<std::size_t> stoneBrokenByPlayer(
    const Puzzle& puzzle, const ActionPlan& action, std::size_t playerIndex)
{
    return action.reversed ? std::nullopt
        : stoneBrokenByPlayer(puzzle, action.before, action.after, action.facingDirection, playerIndex);
}

std::optional<GridPosition3> redGateUnlockedByPlayer(
    const Puzzle& puzzle, const GameState& before, const GameState& after,
    std::optional<MoveDirection> direction, std::size_t playerIndex)
{
    const auto target = stationaryEffortCell(puzzle, before, after, direction, playerIndex);
    if (!target) {
        return std::nullopt;
    }
    return firstUseInLine(puzzle, before, *direction, playerIndex, *target,
        [&](const rules::LightPowers& light, GridPosition3 cell) -> std::optional<GridPosition3> {
            const auto* gate = light.unlocksRedGates ? puzzle.gateAt(cell) : nullptr;
            const bool unlocked = gate && rules::redBeamCanUnlockGate(*gate) &&
                !contains(before.unlockedGates, cell) && contains(after.unlockedGates, cell) &&
                !rules::isGateOpen(puzzle, before, *gate);
            return unlocked ? std::optional(cell) : std::nullopt;
        });
}

std::optional<GridPosition3> redGateUnlockedByPlayer(
    const Puzzle& puzzle, const ActionPlan& action, std::size_t playerIndex)
{
    return action.reversed ? std::nullopt
        : redGateUnlockedByPlayer(puzzle, action.before, action.after, action.facingDirection, playerIndex);
}

float stoneBreakContactSeconds(
    const ActionPlan& action, std::size_t playerIndex, GridPosition3 stoneCell)
{
    const EntityTarget target = rules::targetAt(action.before.players, playerIndex);
    float contact = std::max(action.durationSeconds, 0.0f);
    for (const auto& motion : action.presentation.motions) {
        if (motion.target != target ||
            std::abs(motion.to.x - static_cast<float>(stoneCell.x)) > 0.001f ||
            std::abs(motion.to.y - static_cast<float>(stoneCell.y)) > 0.001f ||
            (std::abs(motion.to.x - motion.from.x) < 0.001f &&
                std::abs(motion.to.y - motion.from.y) < 0.001f)) continue;
        contact = std::min(contact, motion.startSeconds + motion.durationSeconds *
            (motion.teleport ? 0.5f : 1.0f));
    }
    return contact;
}

bool stoneSkipsWater(const Puzzle& puzzle, const GameState& state,
    const GameState::Movable& before, const GameState::Movable& after)
{
    const auto overWater = [&](GridPosition3 cell) {
        return tileTypeIsWater(rules::supportingTileAt(puzzle, state, cell).value_or(TileType::Air)) &&
            !rules::lilyPadAt(state, cell);
    };
    return tileTypeIsSkippingStone(before.type) && isLive(before) &&
        (before.sliding || after.sliding) &&
        (overWater(before.cell) || overWater(after.cell));
}

bool movesOnWater(const Puzzle& puzzle, const PlannedAction& planned)
{
    const auto anyOnWater = [&](const GameState& before, const GameState& after) {
        for (std::size_t index = 0;
             index < std::min(before.movables.size(), after.movables.size());
             ++index) {
            if (rules::lilyPadDrivenByRock(puzzle, before, after, index) ||
                stoneSkipsWater(puzzle, before, before.movables[index], after.movables[index])) {
                return true;
            }
        }
        return false;
    };
    if (planned.legs.empty()) return anyOnWater(planned.action.before, planned.action.after);
    const GameState* previous = &planned.action.before;
    return std::ranges::any_of(planned.legs, [&](const GameState& leg) {
        return anyOnWater(*std::exchange(previous, &leg), leg);
    });
}

namespace {

// Whether all that happened is that lifts went up or down with what is on them.
bool onlyLiftsMoved(const GameState& before, const GameState& after)
{
    const auto stayed = [](const auto& from, const auto& to) {
        return std::ranges::equal(from, to, [](const auto& a, const auto& b) { return xy(a.cell) == xy(b.cell); });
    };
    return before.elevators != after.elevators && before.minecarts == after.minecarts &&
        stayed(before.players, after.players) && stayed(before.movables, after.movables) &&
        stayed(before.enemies, after.enemies);
}

} // namespace

float stepDurationWeight(
    const Puzzle* puzzle, const GameState& before, const GameState& after)
{
    if (puzzle == nullptr) return 1.0f;
    if (onlyLiftsMoved(before, after)) return 0.0f;
    for (std::size_t index = 0; index < before.movables.size(); ++index) {
        if (rules::lilyPadDrivenByRock(*puzzle, before, after, index)) {
            return config::lilyPadMovementDurationMultiplier;
        }
    }
    if (anyPlayerMoved(before, after)) return 1.0f;
    bool skipping = false;
    const std::size_t count = std::min(before.movables.size(), after.movables.size());
    for (std::size_t index = 0; index < count; ++index) {
        const auto& from = before.movables[index];
        const auto& to = after.movables[index];
        if (!tileTypeIsSkippingStone(from.type) || !isLive(from) || from == to) continue;
        // The leg onto a pad is still a skip, and the ones after it go with the pad.
        if (rules::lilyPadAt(before, from.cell)) return 1.0f;
        skipping = skipping || stoneSkipsWater(*puzzle, before, from, to);
    }
    return skipping ? 0.5f : 1.0f;
}

std::vector<float> legDurations(
    const Puzzle* puzzle, const GameState& before,
    std::span<const GameState> legs, float totalSeconds)
{
    if (legs.empty()) return { std::max(totalSeconds, 0.0f) };
    std::vector<float> durations;
    float weight = 0.0f;
    const GameState* previous = &before;
    for (const auto& leg : legs) {
        const float next = stepDurationWeight(puzzle, *previous, leg);
        durations.push_back(next);
        weight += next;
        previous = &leg;
    }
    if (weight <= 0.0f) {
        // A lift that came to a hero who then could not walk onto it.
        std::ranges::fill(durations, 1.0f);
        weight = static_cast<float>(durations.size());
    }
    for (auto& duration : durations) duration *= std::max(totalSeconds, 0.0f) / weight;
    return durations;
}

bool anyPlayerMoved(const GameState& before, const GameState& after)
{
    const std::size_t count = std::min(
        before.players.size(), after.players.size());
    for (std::size_t i = 0; i < count; ++i) {
        if (!(before.players[i].cell == after.players[i].cell)) {
            return true;
        }
    }
    return before.players.size() != after.players.size();
}

std::optional<MoveDirection> firstPlayerMovementDirection(
    const GameState& before,
    const GameState& after)
{
    const std::size_t count = std::min(
        before.players.size(), after.players.size());
    for (std::size_t i = 0; i < count; ++i) {
        const std::optional<MoveDirection> direction = movementDirection(
            before.players[i].cell,
            after.players[i].cell);
        if (direction) {
            return direction;
        }
    }
    return std::nullopt;
}

bool anySlideMomentum(const GameState& state)
{
    bool found = false;
    rules::forEachUnit(state, [&](EntityId, const auto& unit) {
        found = found || (isLive(unit) && unit.sliding);
    });
    return found;
}

std::optional<PlannedAction> planPlayerStep(
    const Puzzle& puzzle,
    const GameState& state,
    MoveDirection input,
    const rules::StepRates& rates,
    float stepDurationSeconds,
    EntityId controller)
{
    std::vector<EntityId> players = controlledLivingPlayers(state, controller);
    if (players.empty()) {
        return std::nullopt;
    }
    return planScoped(
        puzzle,
        state,
        input,
        rates,
        stepDurationSeconds,
        rules::StepScope { .actors = std::move(players), .leavesFalling = true },
        false);
}

std::optional<PlannedAction> planFalls(const Puzzle& puzzle, const GameState& state,
    std::vector<EntityId> staying, float secondsPerLayer)
{
    if (!rules::anythingFalls(puzzle, state)) return std::nullopt;
    auto planned = planScoped(puzzle, state, std::nullopt, {}, secondsPerLayer,
        { .leavesFalling = true, .onlyFalls = true, .staying = std::move(staying) }, false);
    if (!planned) return std::nullopt;
    planned->action.durationSeconds = secondsPerLayer;
    // What a mirror put on a floor is seen there before light takes it along.
    const auto takenFromFloor = [&](const PlannedAction::LightCue& cue) {
        if (cue.move.color != BeamColor::Pink) return false;
        bool overturned = false;
        GameState upright = state;
        const auto standUp = [&](auto& units) {
            for (auto& unit : units) {
                if (unit.id != cue.move.target.id || unit.cell != cue.move.from) continue;
                overturned = std::exchange(unit.tumbling, false);
            }
        };
        standUp(upright.players);
        standUp(upright.movables);
        standUp(upright.enemies);
        // A hero does not stay on a mirror, but is seen there all the same.
        const GridPosition3 below { cue.move.from.x, cue.move.from.y, cue.move.from.z - 1 };
        const bool overMirror = std::ranges::any_of(state.movables, [&](const auto& mirror) {
            return mirror.cell == below && !mirror.dead && !mirror.fallen && tileTypeIsMirror(mirror.type);
        });
        return overturned && (overMirror || !rules::isFalling(puzzle, upright, cue.move.target.id));
    };
    if (std::ranges::any_of(planned->lightMoves, takenFromFloor)) {
        planned->action.durationSeconds =
            std::max(secondsPerLayer, 2.0f * config::overturnedInLightSeconds);
    }
    return planned;
}

std::optional<PlannedAction> planSlides(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> sliders,
    const rules::StepRates& rates,
    float stepDurationSeconds)
{
    if (!slidesOnSeveralClocks(state, sliders)) {
        // Something else may still slide beside it on another clock.
        return planSlidesOnOneClock(puzzle, state, sliders, rates, stepDurationSeconds);
    }
    for (const SlideClock clock : { SlideClock::Skip, SlideClock::Ground, SlideClock::Pad }) {
        std::vector<EntityId> together;
        forEachSlider(state, sliders, [&](EntityId id, SlideClock its) {
            if (its == clock) together.push_back(id);
        });
        if (auto planned = planSlidesOnOneClock(puzzle, state, together, rates, stepDurationSeconds)) return planned;
    }
    return std::nullopt;
}

std::optional<PlannedAction> planConveyorRides(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> riders,
    const rules::StepRates& rates,
    float stepDurationSeconds)
{
    return planMotionOf(std::move(riders), puzzle, state, rates, stepDurationSeconds);
}

std::optional<PlannedAction> planStandoff(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> units,
    const rules::StepRates& rates,
    float stepDurationSeconds)
{
    return planMotionOf(std::move(units), puzzle, state, rates, stepDurationSeconds);
}

std::optional<PlannedAction> planRobotPatrols(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> robots,
    const rules::StepRates& rates,
    float secondsPerTile)
{
    if (rates.robot <= 0) {
        return std::nullopt;
    }
    return planMotionOf(std::move(robots), puzzle, state, rates, secondsPerTile);
}

std::vector<EntityId> patrollingRobots(const GameState& state)
{
    std::vector<EntityId> ids;
    for (std::size_t i = 0; i < state.movables.size(); ++i) {
        if (isPatrollingRobot(state.movables[i])) {
            ids.push_back(idAt(state.movables, i));
        }
    }
    return ids;
}

std::vector<EntityId> slidingEntities(const GameState& state)
{
    std::vector<EntityId> ids;
    rules::forEachUnit(state, [&](EntityId id, const auto& unit) {
        if (isLive(unit) && unit.sliding) ids.push_back(id);
    });
    return ids;
}

namespace {

std::vector<EntityId> surfaceRiders(
    const Puzzle& puzzle, const GameState& state, bool streamsOnly)
{
    const auto driven = [&](const auto& unit) {
        if (streamsOnly && (!rules::waterStreamDirectionAt(puzzle, unit.cell) ||
                rules::conveyorDirectionForTile(puzzle.tileAt(unit.cell)))) {
            return false;
        }
        return rules::beltUnder(puzzle, state, unit).has_value();
    };
    std::vector<EntityId> ids;
    rules::forEachUnit(state, [&](EntityId id, const auto& unit) {
        // Momentum overrides the belt, so a sliding rider is not a rider yet.
        if (isLive(unit) && !unit.sliding && driven(unit)) ids.push_back(id);
    });
    return ids;
}

} // namespace

std::vector<EntityId> conveyorRiders(const Puzzle& puzzle, const GameState& state)
{
    return surfaceRiders(puzzle, state, false);
}

std::vector<EntityId> waterStreamRiders(const Puzzle& puzzle, const GameState& state)
{
    return surfaceRiders(puzzle, state, true);
}

ActionPlan fromMirrorPreview(
    const GameState& before,
    const rules::MirrorActivationPreview& preview,
    float stepDurationSeconds)
{
    ActionPlan plan {
        .before = before,
        .after = preview.after,
        // Physical device shoves and powerups have travel; mirror-only
        // reflections retain their instantaneous mechanical clock.
        .durationSeconds = preview.rotatedEmitters || !preview.forcePushPlayers.empty() ||
                !preview.pistonChanges.empty()
            ? stepDurationSeconds : 0.0f,
        .playerPushing = !preview.forcePushPlayers.empty(),
        .rotatedEmitters = preview.rotatedEmitters,
    };
    const GameState& after = preview.after;
    for (const rules::MirrorEntityPreview& entity : preview.entities) {
        if (!entity.overturned()) continue;
        plan.presentation.overturned.push_back({
            .target = entity.player ? rules::targetAt(after.players, entity.resultIndex)
                : entity.enemy ? rules::targetAt(after.enemies, entity.resultIndex)
                               : rules::targetAt(after.movables, entity.resultIndex),
            .axes = entity.axes,
            .startSeconds = plan.durationSeconds,
        });
    }
    return plan;
}

std::optional<ActionPlan> restart(
    const Puzzle& puzzle,
    const GameState& state,
    float durationSeconds)
{
    if (rules::anyPlayerDead(state)) {
        return std::nullopt;
    }
    GameState restarted = rules::initialState(puzzle);
    if (state == restarted) {
        return std::nullopt;
    }
    return ActionPlan {
        .before = state,
        .after = std::move(restarted),
        .durationSeconds = durationSeconds,
    };
}

ActionPlan inverted(const ActionPlan& plan)
{
    ActionPlan undo {
        .before = plan.after,
        .after = plan.before,
        .playerPushing = plan.playerPushing,
        .playerPulling = plan.playerPulling,
        .playerRunning = plan.playerRunning,
        .rotatedEmitters = plan.rotatedEmitters,
        .reversed = true,
        .playerMoveCountBefore = plan.playerMoveCountAfter,
        .playerMoveCountAfter = plan.playerMoveCountBefore,
        .presentation = plan.presentation,
    };
    // Forward, a unit gets up in its own time, and the action can be over at
    // once. To see it lie down again takes some.
    for (const ActionOverturnTrack& track : undo.presentation.overturned) {
        undo.presentation.durationSeconds = std::max(
            undo.presentation.durationSeconds, track.startSeconds + config::overturnedRiseSeconds);
    }
    return undo;
}

} // namespace sokoban::plans
