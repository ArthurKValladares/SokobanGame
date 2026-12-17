#include "engine/ActionPlan.hpp"

#include "engine/Beams.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace sokoban::plans {
namespace {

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

[[nodiscard]] MoveDirection oppositeDirection(MoveDirection direction)
{
    switch (direction) {
    case MoveDirection::Up:
        return MoveDirection::Down;
    case MoveDirection::Down:
        return MoveDirection::Up;
    case MoveDirection::Left:
        return MoveDirection::Right;
    case MoveDirection::Right:
        return MoveDirection::Left;
    }
    return MoveDirection::Up;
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
    for (std::size_t playerIndex = 0; playerIndex < before.players.size(); ++playerIndex) {
        const GameState::Player& player = before.players[playerIndex];
        const auto abilities = rules::heroAbilities(puzzle, before, playerIndex);
        if (abilities.pushPower == 0) {
            continue;
        }
        const auto attempted =
            rules::heroMovementTarget(puzzle, before, playerIndex, playerInput);
        if (attempted.teleportBeam) continue;
        const GridPosition3 pushCell = attempted.cell;
        const std::size_t count =
            std::min(before.movables.size(), after.movables.size());
        for (std::size_t i = 0; i < count; ++i) {
            if (before.movables[i].cell == pushCell &&
                !(abilities.has(CharacterAbility::Swap) &&
                    after.movables[i].cell == player.cell) &&
                !(after.movables[i].cell == pushCell)) {
                return true;
            }
        }
        const std::size_t enemyCount =
            std::min(before.enemies.size(), after.enemies.size());
        for (std::size_t i = 0; i < enemyCount; ++i) {
            if (before.enemies[i].cell == pushCell &&
                !(abilities.has(CharacterAbility::Swap) &&
                    after.enemies[i].cell == player.cell) &&
                !(after.enemies[i].cell == pushCell)) {
                return true;
            }
        }
    }
    return false;
}

// A pull is a movable unit that began directly behind a moving player and
// ended in the column of the cell that player vacated. The z coordinate may
// differ when the pulled unit falls or sinks after entering the vacated cell.
[[nodiscard]] bool derivePlayerPulling(
    const Puzzle& puzzle,
    const GameState& before,
    const GameState& after,
    std::optional<MoveDirection> playerInput)
{
    const std::size_t playerCount =
        std::min(before.players.size(), after.players.size());
    const std::size_t movableCount =
        std::min(before.movables.size(), after.movables.size());
    const std::size_t enemyCount =
        std::min(before.enemies.size(), after.enemies.size());
    for (std::size_t playerIndex = 0;
         playerIndex < playerCount;
         ++playerIndex) {
        if (!before.players[playerIndex].abilities(puzzle.character())
                 .has(CharacterAbility::Pull)) {
            continue;
        }
        if (playerInput && !before.players[playerIndex].sliding &&
            rules::heroMovementTarget(puzzle, before, playerIndex, *playerInput).teleportBeam) {
            continue;
        }
        const std::optional<MoveDirection> direction = movementDirection(
            before.players[playerIndex].cell,
            after.players[playerIndex].cell,
            &puzzle);
        if (!direction) {
            continue;
        }
        const GridPosition3 source = rules::movementTarget(
            before.players[playerIndex].cell,
            oppositeDirection(*direction));
        for (std::size_t movableIndex = 0;
             movableIndex < movableCount;
             ++movableIndex) {
            const GridPosition3& movableBefore =
                before.movables[movableIndex].cell;
            const GridPosition3& movableAfter =
                after.movables[movableIndex].cell;
            if (movableBefore == source && !(movableAfter == source) &&
                movableAfter.x == before.players[playerIndex].cell.x &&
                movableAfter.y == before.players[playerIndex].cell.y) {
                return true;
            }
        }
        for (std::size_t enemyIndex = 0;
             enemyIndex < enemyCount;
             ++enemyIndex) {
            const GridPosition3& enemyBefore =
                before.enemies[enemyIndex].cell;
            const GridPosition3& enemyAfter =
                after.enemies[enemyIndex].cell;
            if (enemyBefore == source && !(enemyAfter == source) &&
                enemyAfter.x == before.players[playerIndex].cell.x &&
                enemyAfter.y == before.players[playerIndex].cell.y) {
                return true;
            }
        }
    }
    return false;
}

// Appends every entity whose value changed, which is what this leg wrote.
//
// Index-wise comparison is sound here because a step never adds or removes an
// entity - only mirror activation does that, and it does not come through this
// path.
template <EntityKind kind, typename Entity>
void addChanged(
    const std::vector<Entity>& before,
    const std::vector<Entity>& after,
    std::vector<EntityId>& into)
{
    const std::size_t count = std::min(before.size(), after.size());
    for (std::size_t i = 0; i < count; ++i) {
        if (before[i] == after[i]) {
            continue;
        }
        const EntityId id = resolvedEntityId(kind, before[i].id, i);
        if (std::ranges::find(into, id) == into.end()) {
            into.push_back(id);
        }
    }
}

void addChanged(
    const GameState& before, const GameState& after, std::vector<EntityId>& into)
{
    addChanged<EntityKind::Player>(before.players, after.players, into);
    addChanged<EntityKind::Movable>(before.movables, after.movables, into);
    addChanged<EntityKind::Enemy>(before.enemies, after.enemies, into);
}

// Momentum among the entities this plan owns.
//
// Judging it over the whole board would let a block sliding under some *other*
// action keep this chain looping, producing legs in which nothing of this
// action's own moves.
[[nodiscard]] bool anySlideMomentumWithin(
    const GameState& state, const std::vector<EntityId>& closure)
{
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        if (state.players[i].sliding &&
            std::ranges::find(
                closure,
                resolvedEntityId(EntityKind::Player, state.players[i].id, i)) !=
                closure.end()) {
            return true;
        }
    }
    for (std::size_t i = 0; i < state.movables.size(); ++i) {
        if (!state.movables[i].dead && state.movables[i].sliding &&
            std::ranges::find(
                closure,
                resolvedEntityId(EntityKind::Movable, state.movables[i].id, i)) !=
                closure.end()) {
            return true;
        }
    }
    for (std::size_t i = 0; i < state.enemies.size(); ++i) {
        if (!state.enemies[i].dead && state.enemies[i].sliding &&
            std::ranges::find(
                closure,
                resolvedEntityId(EntityKind::Enemy, state.enemies[i].id, i)) !=
                closure.end()) {
            return true;
        }
    }
    return false;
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
    bool chainSlides)
{
    rules::StepResult firstStep = rules::scopedStepWithEvents(
        puzzle, state, playerInput, rates, scope);
    GameState current = std::move(firstStep.state);
    if (current == state && firstStep.pistonChanges.empty()) {
        return std::nullopt;
    }

    plans::PlannedAction planned;
    planned.crystalChanges = std::move(firstStep.crystalChanges);
    planned.pressurePlateActivityChanged = firstStep.pressurePlateActivityChanged;
    for (const auto& transit : firstStep.portalTransits) {
        planned.portalTransits.push_back({ .transit = transit, .legIndex = 0 });
    }
    for (const auto& change : firstStep.pistonChanges) {
        planned.pistonChanges.push_back({ .change = change, .legIndex = 0 });
    }
    planned.legs.push_back(current);
    for (rules::TurretShot& shot : firstStep.turretShots) {
        planned.turretShots.push_back({
            .shot = std::move(shot),
            .legIndex = 0,
        });
    }

    if (chainSlides) {
        // The scope grows as planning discovers the closure: a block that gets
        // pushed onto ice has to keep sliding under this same action, and it
        // was not named when the action began.
        rules::StepScope chainScope = scope;
        std::vector<EntityId> closure = scope.actors;
        addChanged(state, current, closure);
        chainScope.actors = closure;

        while (static_cast<int>(planned.legs.size()) < plans::maxChainedSteps &&
            anySlideMomentumWithin(current, closure)) {
            rules::StepResult step = rules::scopedStepWithEvents(
                puzzle, current, std::nullopt, rates, chainScope);
            planned.pressurePlateActivityChanged =
                planned.pressurePlateActivityChanged ||
                step.pressurePlateActivityChanged;
            GameState next = std::move(step.state);
            if (next == current && step.pistonChanges.empty()) {
                // Momentum that cannot be spent - nothing would change by
                // asking again, so stop rather than spin.
                break;
            }
            addChanged(current, next, closure);
            chainScope.actors = closure;
            current = std::move(next);
            planned.legs.push_back(current);
            const std::size_t legIndex = planned.legs.size() - 1;
            for (const auto& change : step.pistonChanges) {
                planned.pistonChanges.push_back({ .change = change, .legIndex = legIndex });
            }
            for (const auto& transit : step.portalTransits) {
                planned.portalTransits.push_back(
                    { .transit = transit, .legIndex = legIndex });
            }
            for (rules::TurretShot& shot : step.turretShots) {
                planned.turretShots.push_back({
                    .shot = std::move(shot),
                    .legIndex = legIndex,
                });
            }
        }
    }

    ActionPlan& plan = planned.action;
    plan.before = state;
    plan.after = current;
    float durationWeight = 0.0f;
    const GameState* previous = &state;
    for (const auto& leg : planned.legs) {
        durationWeight += plans::stepDurationWeight(&puzzle, *previous, leg);
        previous = &leg;
    }
    plan.durationSeconds = stepDurationSeconds * durationWeight;
    plan.facingDirection = playerInput;

    if (playerInput && plans::anyPlayerMoved(plan.before, planned.legs.front())) {
        // Only the first leg is input-driven, so a push is judged there.
        plan.playerPushing = firstStep.playerPushedAlly ||
            derivePlayerPushing(
                puzzle, plan.before, planned.legs.front(), *playerInput);
    }
    if (plans::anyPlayerMoved(plan.before, planned.legs.front())) {
        plan.playerPulling =
            derivePlayerPulling(puzzle, plan.before, planned.legs.front(), playerInput);
    }
    if (!playerInput) {
        // Nothing was driving a facing, so take it from whoever moved - a
        // conveyor rider or a sliding player still turns to face their travel.
        plan.facingDirection =
            plans::firstPlayerMovementDirection(plan.before, planned.legs.front());
    }
    if (!playerInput) {
        for (const auto& cue : planned.portalTransits) {
            if (cue.legIndex == 0 &&
                cue.transit.target.kind == EntityKind::Player) {
                plan.facingDirection = cue.transit.direction;
                break;
            }
        }
    }
    return planned;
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
            ids.push_back(
                resolvedEntityId(EntityKind::Player, state.players[i].id, i));
        }
    }
    return ids;
}

} // namespace

std::optional<std::size_t> stoneBrokenByPlayer(
    const Puzzle& puzzle, const ActionPlan& action, std::size_t playerIndex)
{
    if (action.reversed || !action.facingDirection ||
        playerIndex >= action.before.players.size()) return std::nullopt;
    const auto& player = action.before.players[playerIndex];
    if (player.dead || player.sliding ||
        !rules::heroAbilities(puzzle, action.before, playerIndex).breaksStones) {
        return std::nullopt;
    }
    const auto attempted = rules::heroMovementTarget(
        puzzle, action.before, playerIndex, *action.facingDirection);
    if (attempted.teleportBeam) return std::nullopt;
    const EntityId playerId = resolvedEntityId(EntityKind::Player, player.id, playerIndex);
    const auto afterPlayer = std::ranges::find_if(action.after.players, [&](const auto& after) {
        const auto index = static_cast<std::size_t>(&after - action.after.players.data());
        return resolvedEntityId(EntityKind::Player, after.id, index) == playerId;
    });
    if (afterPlayer == action.after.players.end() ||
        afterPlayer->cell.x != player.cell.x || afterPlayer->cell.y != player.cell.y ||
        rules::playerFacing(*afterPlayer) != *action.facingDirection) {
        return std::nullopt;
    }
    for (std::size_t index = 0; index < action.before.movables.size(); ++index) {
        const auto& before = action.before.movables[index];
        if (before.dead || before.fallen || !tileTypeIsStone(before.type) ||
            before.cell != attempted.cell) continue;
        const EntityId id = resolvedEntityId(EntityKind::Movable, before.id, index);
        for (std::size_t afterIndex = 0; afterIndex < action.after.movables.size(); ++afterIndex) {
            const auto& after = action.after.movables[afterIndex];
            if (resolvedEntityId(EntityKind::Movable, after.id, afterIndex) == id &&
                after.dead && !after.fallen && after.cell == before.cell) return index;
        }
    }
    return std::nullopt;
}

std::optional<GridPosition3> redGateUnlockedByPlayer(
    const Puzzle& puzzle, const ActionPlan& action, std::size_t playerIndex)
{
    if (action.reversed || !action.facingDirection ||
        playerIndex >= action.before.players.size()) return std::nullopt;
    const auto& player = action.before.players[playerIndex];
    if (player.dead || player.sliding ||
        !rules::heroAbilities(puzzle, action.before, playerIndex).unlocksRedGates) {
        return std::nullopt;
    }
    const auto attempted = rules::heroMovementTarget(
        puzzle, action.before, playerIndex, *action.facingDirection);
    if (attempted.teleportBeam) return std::nullopt;
    const auto* gate = puzzle.gateAt(attempted.cell);
    if (!gate || !rules::redBeamCanUnlockGate(*gate) ||
        rules::isGateOpen(puzzle, action.before, *gate) ||
        std::ranges::find(action.before.unlockedGates, gate->cell) !=
            action.before.unlockedGates.end() ||
        std::ranges::find(action.after.unlockedGates, gate->cell) ==
            action.after.unlockedGates.end()) return std::nullopt;
    const EntityId playerId = resolvedEntityId(EntityKind::Player, player.id, playerIndex);
    for (std::size_t index = 0; index < action.after.players.size(); ++index) {
        const auto& after = action.after.players[index];
        if (resolvedEntityId(EntityKind::Player, after.id, index) == playerId &&
            after.cell.x == player.cell.x && after.cell.y == player.cell.y &&
            rules::playerFacing(after) == *action.facingDirection) return gate->cell;
    }
    return std::nullopt;
}

float stoneBreakContactSeconds(
    const ActionPlan& action, std::size_t playerIndex, GridPosition3 stoneCell)
{
    const auto& player = action.before.players[playerIndex];
    const EntityTarget target { EntityKind::Player,
        resolvedEntityId(EntityKind::Player, player.id, playerIndex) };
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

float stepDurationWeight(
    const Puzzle* puzzle, const GameState& before, const GameState& after)
{
    if (puzzle == nullptr) return 1.0f;
    for (std::size_t index = 0; index < before.movables.size(); ++index) {
        if (rules::lilyPadDrivenByRock(*puzzle, before, after, index)) {
            return config::rockDrivenLilyPadMovementDurationMultiplier;
        }
    }
    if (anyPlayerMoved(before, after)) return 1.0f;
    bool skipping = false;
    const std::size_t count = std::min(before.movables.size(), after.movables.size());
    for (std::size_t index = 0; index < count; ++index) {
        const auto& from = before.movables[index];
        const auto& to = after.movables[index];
        if (!tileTypeIsSkippingStone(from.type) || from.fallen || from.dead ||
            from == to) continue;
        // A mounted rock occupies the cell above the moving leaf. The pickup
        // leg itself remains a skip; the following legs travel with the leaf.
        const bool riding = std::ranges::any_of(before.movables, [&](const auto& pad) {
            return pad.type == TileType::LilyPad && !pad.fallen && !pad.dead &&
                pad.cell.x == from.cell.x && pad.cell.y == from.cell.y &&
                pad.cell.z + 1 == from.cell.z;
        });
        if (riding) return 1.0f;
        const bool water = tileTypeIsWater(
            puzzle->supportingTileAt(from.cell).value_or(TileType::Air)) ||
            tileTypeIsWater(puzzle->supportingTileAt(to.cell).value_or(TileType::Air));
        skipping = skipping || (water && (from.sliding || to.sliding));
    }
    return skipping ? 0.5f : 1.0f;
}

std::vector<float> legDurations(
    const Puzzle* puzzle, const GameState& before,
    const std::vector<GameState>& legs, float totalSeconds)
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
    for (const GameState::Player& player : state.players) {
        if (player.sliding.has_value()) {
            return true;
        }
    }
    for (const GameState::Movable& movable : state.movables) {
        if (!movable.dead && movable.sliding.has_value()) {
            return true;
        }
    }
    for (const GameState::Enemy& enemy : state.enemies) {
        if (!enemy.dead && enemy.sliding.has_value()) {
            return true;
        }
    }
    return false;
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
        rules::StepScope { .actors = std::move(players) },
        false);
}

std::optional<PlannedAction> planSlides(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> sliders,
    const rules::StepRates& rates,
    float stepDurationSeconds)
{
    std::erase(sliders, invalidEntityId);
    if (sliders.empty()) {
        // An empty scope is the whole world, which is emphatically not what an
        // empty set of sliders means.
        return std::nullopt;
    }
    return planScoped(
        puzzle,
        state,
        std::nullopt,
        rates,
        stepDurationSeconds,
        rules::StepScope {
            .actors = std::move(sliders),
            .deferLilyPadStreamRides = true,
        },
        true);
}

std::optional<PlannedAction> planConveyorRides(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> riders,
    const rules::StepRates& rates,
    float stepDurationSeconds)
{
    std::erase(riders, invalidEntityId);
    if (riders.empty()) {
        return std::nullopt;
    }
    return planScoped(
        puzzle,
        state,
        std::nullopt,
        rates,
        stepDurationSeconds,
        rules::StepScope { .actors = std::move(riders) },
        false);
}

std::optional<PlannedAction> planTurretVolley(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> turrets,
    const rules::StepRates& rates,
    float stepDurationSeconds)
{
    std::erase(turrets, invalidEntityId);
    if (turrets.empty()) {
        return std::nullopt;
    }
    return planScoped(
        puzzle,
        state,
        std::nullopt,
        rates,
        stepDurationSeconds,
        rules::StepScope { .actors = std::move(turrets) },
        false);
}

std::optional<PlannedAction> planRobotPatrols(
    const Puzzle& puzzle,
    const GameState& state,
    std::vector<EntityId> robots,
    const rules::StepRates& rates,
    float secondsPerTile)
{
    std::erase(robots, invalidEntityId);
    if (robots.empty() || rates.robot <= 0) {
        return std::nullopt;
    }
    return planScoped(
        puzzle, state, std::nullopt, rates,
        secondsPerTile,
        rules::StepScope { .actors = std::move(robots) }, false);
}

std::vector<EntityId> patrollingRobots(const GameState& state)
{
    std::vector<EntityId> ids;
    for (std::size_t i = 0; i < state.movables.size(); ++i) {
        const auto& movable = state.movables[i];
        if (tileTypeIsRobot(movable.type) && !movable.fallen &&
            !movable.dead && !movable.sliding) {
            ids.push_back(resolvedEntityId(EntityKind::Movable, movable.id, i));
        }
    }
    return ids;
}

std::vector<EntityId> slidingEntities(const GameState& state)
{
    std::vector<EntityId> ids;
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        if (!state.players[i].dead && state.players[i].sliding) {
            ids.push_back(
                resolvedEntityId(EntityKind::Player, state.players[i].id, i));
        }
    }
    for (std::size_t i = 0; i < state.movables.size(); ++i) {
        if (!state.movables[i].fallen && !state.movables[i].dead &&
            state.movables[i].sliding) {
            ids.push_back(
                resolvedEntityId(EntityKind::Movable, state.movables[i].id, i));
        }
    }
    for (std::size_t i = 0; i < state.enemies.size(); ++i) {
        if (!state.enemies[i].fallen && !state.enemies[i].dead &&
            state.enemies[i].sliding) {
            ids.push_back(
                resolvedEntityId(EntityKind::Enemy, state.enemies[i].id, i));
        }
    }
    return ids;
}

namespace {

std::vector<EntityId> surfaceRiders(
    const Puzzle& puzzle, const GameState& state, bool streamsOnly)
{
    std::vector<EntityId> ids;
    const auto driven = [&](GridPosition3 cell) {
        if (streamsOnly && (!rules::waterStreamDirectionAt(puzzle, cell) ||
                rules::conveyorDirectionForTile(puzzle.tileAt(
                    static_cast<uint32_t>(cell.x), static_cast<uint32_t>(cell.y),
                    static_cast<uint32_t>(cell.z))))) {
            return false;
        }
        return rules::conveyorDirectionAt(puzzle, state, cell).has_value();
    };
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        const GameState::Player& player = state.players[i];
        // Momentum overrides the belt, so a sliding rider is not a rider yet.
        if (!player.dead && !player.sliding &&
            driven(player.cell)) {
            ids.push_back(
                resolvedEntityId(EntityKind::Player, player.id, i));
        }
    }
    for (std::size_t i = 0; i < state.movables.size(); ++i) {
        const GameState::Movable& movable = state.movables[i];
        if (!movable.fallen && !movable.dead && !movable.sliding &&
            driven(movable.cell)) {
            ids.push_back(
                resolvedEntityId(EntityKind::Movable, movable.id, i));
        }
    }
    for (std::size_t i = 0; i < state.enemies.size(); ++i) {
        const GameState::Enemy& enemy = state.enemies[i];
        if (!enemy.fallen && !enemy.dead && !enemy.sliding &&
            driven(enemy.cell)) {
            ids.push_back(
                resolvedEntityId(EntityKind::Enemy, enemy.id, i));
        }
    }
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
    return {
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
    return {
        .before = plan.after,
        .after = plan.before,
        .playerPushing = plan.playerPushing,
        .playerPulling = plan.playerPulling,
        .rotatedEmitters = plan.rotatedEmitters,
        .reversed = true,
        .playerMoveCountBefore = plan.playerMoveCountAfter,
        .playerMoveCountAfter = plan.playerMoveCountBefore,
        .presentation = plan.presentation,
    };
}

} // namespace sokoban::plans
