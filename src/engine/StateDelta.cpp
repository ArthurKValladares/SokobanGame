#include "engine/StateDelta.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace sokoban {
namespace {

constexpr std::size_t notFound = static_cast<std::size_t>(-1);

// Vector position is not identity, so every lookup goes through the entity's
// resolved id. States that carry real ids match on those; hand-authored states
// without them fall back to the index, which degenerates to positional
// matching - correct as long as such a state is not also reordered.
template <EntityKind kind, typename Entity>
[[nodiscard]] std::size_t indexOf(
    const std::vector<Entity>& entities, EntityId id)
{
    for (std::size_t index = 0; index < entities.size(); ++index) {
        if (resolvedEntityId(kind, entities[index].id, index) == id) {
            return index;
        }
    }
    return notFound;
}

template <EntityKind kind, typename Entity>
[[nodiscard]] EntityId nextSurvivor(
    const std::vector<Entity>& source, std::size_t index,
    const std::vector<Entity>& other)
{
    for (++index; index < source.size(); ++index) {
        const auto id = resolvedEntityId(kind, source[index].id, index);
        if (indexOf<kind>(other, id) != notFound) {
            return id;
        }
    }
    return invalidEntityId;
}

template <EntityKind kind, typename Entity>
void collect(
    const std::vector<Entity>& before,
    const std::vector<Entity>& after,
    std::vector<StateDelta::Change<Entity>>& changes)
{
    // `after` is walked first so that entities the action created are recorded
    // in the order it created them. Applying then appends them in that same
    // order, which is what makes the result compare equal to `after` rather
    // than merely hold the same entities.
    for (std::size_t index = 0; index < after.size(); ++index) {
        const EntityId id =
            resolvedEntityId(kind, after[index].id, index);
        const std::size_t previous = indexOf<kind>(before, id);
        if (previous == notFound) {
            changes.push_back({
                .id = id,
                .before = std::nullopt,
                .after = after[index],
                .afterNext = nextSurvivor<kind>(after, index, before),
            });
        } else if (!(before[previous] == after[index])) {
            changes.push_back({
                .id = id,
                .before = before[previous],
                .after = after[index],
            });
        }
    }

    for (std::size_t index = 0; index < before.size(); ++index) {
        const EntityId id =
            resolvedEntityId(kind, before[index].id, index);
        if (indexOf<kind>(after, id) == notFound) {
            changes.push_back({
                .id = id,
                .before = before[index],
                .after = std::nullopt,
                .beforeNext = nextSurvivor<kind>(before, index, after),
            });
        }
    }
}

template <EntityKind kind, typename Entity>
void apply(
    const std::vector<StateDelta::Change<Entity>>& changes,
    std::vector<Entity>& entities)
{
    for (const StateDelta::Change<Entity>& change : changes) {
        const std::size_t found = indexOf<kind>(entities, change.id);
        if (change.after.has_value()) {
            if (found == notFound) {
                const auto next = indexOf<kind>(entities, change.afterNext);
                entities.insert(next == notFound ? entities.end()
                    : entities.begin() + static_cast<std::ptrdiff_t>(next),
                    *change.after);
            } else {
                entities[found] = *change.after;
            }
        } else if (found != notFound) {
            entities.erase(
                entities.begin() + static_cast<std::ptrdiff_t>(found));
        }
    }
}

template <typename Entity>
[[nodiscard]] std::vector<StateDelta::Change<Entity>> invert(
    const std::vector<StateDelta::Change<Entity>>& changes)
{
    std::vector<StateDelta::Change<Entity>> result;
    result.reserve(changes.size());
    for (const StateDelta::Change<Entity>& change : changes) {
        result.push_back({
            .id = change.id,
            .before = change.after,
            .after = change.before,
            .beforeNext = change.afterNext,
            .afterNext = change.beforeNext,
        });
    }
    return result;
}

template <typename Entity>
void appendIds(
    const std::vector<StateDelta::Change<Entity>>& changes,
    std::vector<EntityId>& destination)
{
    for (const StateDelta::Change<Entity>& change : changes) {
        destination.push_back(change.id);
    }
}

template <typename Entity>
[[nodiscard]] bool changesAny(
    const std::vector<StateDelta::Change<Entity>>& changes,
    std::span<const EntityId> ids)
{
    return std::ranges::any_of(changes, [ids](const auto& change) {
        return std::ranges::find(ids, change.id) != ids.end();
    });
}

void collectElevators(
    const GameState& before,
    const GameState& after,
    std::vector<StateDelta::ElevatorChange>& changes)
{
    const std::size_t count =
        std::min(before.elevators.size(), after.elevators.size());
    for (std::size_t index = 0; index < count; ++index) {
        if (!(before.elevators[index] == after.elevators[index])) {
            changes.push_back({
                .index = index,
                .before = before.elevators[index],
                .after = after.elevators[index],
            });
        }
    }
}

void collectMinecarts(
    const GameState& before,
    const GameState& after,
    std::vector<StateDelta::MinecartChange>& changes)
{
    const std::size_t count =
        std::min(before.minecarts.size(), after.minecarts.size());
    for (std::size_t index = 0; index < count; ++index) {
        if (!(before.minecarts[index] == after.minecarts[index])) {
            changes.push_back({
                .index = index,
                .before = before.minecarts[index],
                .after = after.minecarts[index],
            });
        }
    }
}

void collectWardrobes(
    const GameState& before,
    const GameState& after,
    std::vector<StateDelta::WardrobeChange>& changes)
{
    for (const GameState::Wardrobe& current : after.wardrobes) {
        const auto previous = std::ranges::find(
            before.wardrobes, current.cell, &GameState::Wardrobe::cell);
        if (previous != before.wardrobes.end() &&
            previous->character != current.character) {
            changes.push_back({
                .cell = current.cell,
                .before = previous->character,
                .after = current.character,
            });
        }
    }
}

// Both cell lists are sorted in board order. A long path of already broken
// tiles should only cost a single pass when computing a new movement delta.
void collectCells(
    const std::vector<GridPosition3>& before,
    const std::vector<GridPosition3>& after,
    std::vector<StateDelta::CellChange>& changes)
{
    auto from = before.begin();
    auto to = after.begin();
    while (from != before.end() || to != after.end()) {
        if (to == after.end() ||
            (from != before.end() && gridOrder(*from) < gridOrder(*to))) {
            changes.push_back({ .cell = *from++, .before = true });
        } else if (from == before.end() || gridOrder(*to) < gridOrder(*from)) {
            changes.push_back({ .cell = *to++, .after = true });
        } else {
            ++from;
            ++to;
        }
    }
}

void applyCells(const std::vector<StateDelta::CellChange>& changes,
    std::vector<GridPosition3>& cells)
{
    for (const auto& change : changes) {
        const auto found = std::ranges::lower_bound(cells, gridOrder(change.cell), {}, gridOrder);
        const bool present = found != cells.end() && *found == change.cell;
        if (change.after && !present) {
            cells.insert(found, change.cell);
        } else if (!change.after && present) {
            cells.erase(found);
        }
    }
}

std::vector<StateDelta::CellChange> invertCells(std::vector<StateDelta::CellChange> changes)
{
    for (auto& change : changes) {
        std::swap(change.before, change.after);
    }
    return changes;
}

} // namespace

StateDelta StateDelta::between(
    const GameState& before, const GameState& after)
{
    StateDelta delta;
    collect<EntityKind::Player>(before.players, after.players, delta.players);
    collect<EntityKind::Movable>(
        before.movables, after.movables, delta.movables);
    collect<EntityKind::Enemy>(before.enemies, after.enemies, delta.enemies);
    collectElevators(before, after, delta.elevators);
    collectMinecarts(before, after, delta.minecarts);
    for (std::size_t i = 0; i < std::min(before.pistons.size(), after.pistons.size()); ++i) {
        if (before.pistons[i] != after.pistons[i]) {
            delta.pistons.push_back({ i, before.pistons[i], after.pistons[i] });
        }
    }
    collectWardrobes(before, after, delta.wardrobes);
    if (before.activeButtons != after.activeButtons) {
        delta.buttons = ButtonChange { before.activeButtons, after.activeButtons };
    }
    if (before.activeLevers != after.activeLevers) {
        delta.levers = LeverChange { before.activeLevers, after.activeLevers };
    }
    collectCells(before.unlockedGates, after.unlockedGates, delta.gateUnlocks);
    collectCells(before.collectedPowerups, after.collectedPowerups, delta.powerupCollections);
    collectCells(before.crumbledFloors, after.crumbledFloors, delta.crumbledFloors);
    return delta;
}

void StateDelta::applyTo(GameState& state) const
{
    apply<EntityKind::Player>(players, state.players);
    apply<EntityKind::Movable>(movables, state.movables);
    apply<EntityKind::Enemy>(enemies, state.enemies);
    if (buttons) {
        state.activeButtons = buttons->after;
    }
    if (levers) {
        state.activeLevers = levers->after;
    }
    applyCells(gateUnlocks, state.unlockedGates);
    applyCells(powerupCollections, state.collectedPowerups);
    applyCells(crumbledFloors, state.crumbledFloors);
    for (const ElevatorChange& change : elevators) {
        if (change.index < state.elevators.size()) {
            state.elevators[change.index] = change.after;
        }
    }
    for (const MinecartChange& change : minecarts) {
        if (change.index < state.minecarts.size()) {
            state.minecarts[change.index] = change.after;
        }
    }
    for (const PistonChange& change : pistons) {
        if (change.index < state.pistons.size()) {
            state.pistons[change.index] = change.after;
        }
    }
    for (const WardrobeChange& change : wardrobes) {
        const auto found = std::ranges::find(
            state.wardrobes, change.cell, &GameState::Wardrobe::cell);
        if (found != state.wardrobes.end()) {
            found->character = change.after;
        }
    }
}

StateDelta StateDelta::inverted() const
{
    std::vector<PistonChange> invertedPistons;
    invertedPistons.reserve(pistons.size());
    for (const PistonChange& change : pistons) {
        invertedPistons.push_back({ change.index, change.after, change.before });
    }
    std::vector<ElevatorChange> invertedElevators;
    invertedElevators.reserve(elevators.size());
    for (const ElevatorChange& change : elevators) {
        invertedElevators.push_back({
            .index = change.index,
            .before = change.after,
            .after = change.before,
        });
    }
    std::vector<MinecartChange> invertedMinecarts;
    invertedMinecarts.reserve(minecarts.size());
    for (const MinecartChange& change : minecarts) {
        invertedMinecarts.push_back({
            .index = change.index,
            .before = change.after,
            .after = change.before,
        });
    }
    std::vector<WardrobeChange> invertedWardrobes;
    invertedWardrobes.reserve(wardrobes.size());
    for (const WardrobeChange& change : wardrobes) {
        invertedWardrobes.push_back({
            .cell = change.cell,
            .before = change.after,
            .after = change.before,
        });
    }
    return {
        .players = invert(players),
        .movables = invert(movables),
        .enemies = invert(enemies),
        .elevators = std::move(invertedElevators),
        .minecarts = std::move(invertedMinecarts),
        .pistons = std::move(invertedPistons),
        .wardrobes = std::move(invertedWardrobes),
        .buttons = buttons
            ? std::optional<ButtonChange> { { buttons->after, buttons->before } }
            : std::nullopt,
        .levers = levers
            ? std::optional<LeverChange> { { levers->after, levers->before } }
            : std::nullopt,
        .gateUnlocks = invertCells(gateUnlocks),
        .powerupCollections = invertCells(powerupCollections),
        .crumbledFloors = invertCells(crumbledFloors),
    };
}

bool StateDelta::empty() const
{
    return players.empty() && movables.empty() && enemies.empty() &&
        elevators.empty() && minecarts.empty() && pistons.empty() &&
        wardrobes.empty() && !buttons && !levers && gateUnlocks.empty() &&
        powerupCollections.empty() && crumbledFloors.empty();
}

std::size_t StateDelta::changedEntityCount() const
{
    return players.size() + movables.size() + enemies.size();
}

void StateDelta::appendChangedEntityIds(
    std::vector<EntityId>& destination) const
{
    destination.reserve(destination.size() + changedEntityCount());
    appendIds(players, destination);
    appendIds(movables, destination);
    appendIds(enemies, destination);
}

std::vector<EntityId> StateDelta::changedEntityIds() const
{
    std::vector<EntityId> ids;
    appendChangedEntityIds(ids);
    return ids;
}

bool StateDelta::changesAny(std::span<const EntityId> ids) const
{
    return ::sokoban::changesAny(players, ids) ||
        ::sokoban::changesAny(movables, ids) ||
        ::sokoban::changesAny(enemies, ids);
}

} // namespace sokoban
