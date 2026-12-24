#include "engine/StateDelta.hpp"

#include "engine/Lookup.hpp"
#include "engine/StateUnits.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace sokoban {
namespace {

using rules::findUnit;
using rules::idAt;
using rules::indexOfUnit;

// Calls `visit(id, before, after)` for each unit that differs between the two
// lists, with null where the unit does not exist, until a visit returns true.
//
// `after` is walked first so that units the action created come in the order
// it created them. Applying then appends them in that same order, which is
// what makes the result compare equal to `after` rather than merely hold the
// same units.
template <typename Unit, typename Visitor>
bool visitChanges(
    const std::vector<Unit>& before, const std::vector<Unit>& after, Visitor visit)
{
    for (std::size_t index = 0; index < after.size(); ++index) {
        const EntityId id = idAt(after, index);
        const Unit* previous = findUnit(before, id, index);
        if ((!previous || *previous != after[index]) && visit(id, previous, &after[index])) {
            return true;
        }
    }
    for (std::size_t index = 0; index < before.size(); ++index) {
        const EntityId id = idAt(before, index);
        if (!findUnit(after, id, index) &&
            visit(id, &before[index], static_cast<const Unit*>(nullptr))) {
            return true;
        }
    }
    return false;
}

template <typename Visitor>
bool visitChangedIds(const GameState& before, const GameState& after, Visitor visit)
{
    const auto visitId = [&](EntityId id, const auto*, const auto*) { return visit(id); };
    return visitChanges(before.players, after.players, visitId) ||
        visitChanges(before.movables, after.movables, visitId) ||
        visitChanges(before.enemies, after.enemies, visitId);
}

// The first unit after `unit` in its list that `other` holds as well.
template <typename Unit>
EntityId nextSurvivor(
    const std::vector<Unit>& source, const Unit* unit, const std::vector<Unit>& other)
{
    for (auto index = static_cast<std::size_t>(unit - source.data()) + 1;
         index < source.size(); ++index) {
        const EntityId id = idAt(source, index);
        if (findUnit(other, id, index)) {
            return id;
        }
    }
    return invalidEntityId;
}

template <typename Unit>
std::vector<StateDelta::Change<Unit>> unitChanges(
    const std::vector<Unit>& before, const std::vector<Unit>& after)
{
    std::vector<StateDelta::Change<Unit>> changes;
    visitChanges(before, after, [&](EntityId id, const Unit* from, const Unit* to) {
        changes.push_back({
            .id = id,
            .before = from ? std::optional { *from } : std::nullopt,
            .after = to ? std::optional { *to } : std::nullopt,
            .beforeNext = to ? invalidEntityId : nextSurvivor(before, from, after),
            .afterNext = from ? invalidEntityId : nextSurvivor(after, to, before),
        });
        return false;
    });
    return changes;
}

template <typename Unit>
void apply(const std::vector<StateDelta::Change<Unit>>& changes, std::vector<Unit>& units)
{
    const auto at = [&](std::size_t index) {
        return units.begin() + static_cast<std::ptrdiff_t>(index);
    };
    for (const auto& change : changes) {
        const auto found = indexOfUnit(units, change.id);
        if (change.after && found) {
            units[*found] = *change.after;
        } else if (change.after) {
            units.insert(at(indexOfUnit(units, change.afterNext).value_or(units.size())),
                *change.after);
        } else if (found) {
            units.erase(at(*found));
        }
    }
}

template <typename Device>
std::vector<StateDelta::DeviceChange<Device>> deviceChanges(
    const std::vector<Device>& before, const std::vector<Device>& after)
{
    std::vector<StateDelta::DeviceChange<Device>> changes;
    for (std::size_t index = 0; index < std::min(before.size(), after.size()); ++index) {
        if (before[index] != after[index]) {
            changes.push_back({ index, before[index], after[index] });
        }
    }
    return changes;
}

template <typename Device>
void apply(
    const std::vector<StateDelta::DeviceChange<Device>>& changes, std::vector<Device>& devices)
{
    for (const auto& change : changes) {
        if (change.index < devices.size()) {
            devices[change.index] = change.after;
        }
    }
}

std::vector<StateDelta::WardrobeChange> wardrobeChanges(
    const std::vector<GameState::Wardrobe>& before,
    const std::vector<GameState::Wardrobe>& after)
{
    std::vector<StateDelta::WardrobeChange> changes;
    for (const GameState::Wardrobe& current : after) {
        const auto previous =
            std::ranges::find(before, current.cell, &GameState::Wardrobe::cell);
        if (previous != before.end() && previous->character != current.character) {
            changes.push_back({ current.cell, previous->character, current.character });
        }
    }
    return changes;
}

std::optional<StateDelta::SignalChange> signalChange(
    const std::vector<GridPosition3>& before, const std::vector<GridPosition3>& after)
{
    return before == after
        ? std::nullopt : std::optional<StateDelta::SignalChange> { { before, after } };
}

// Both cell lists are sorted in board order. A long path of already broken
// tiles should only cost a single pass when computing a new movement delta.
std::vector<StateDelta::CellChange> cellChanges(
    const std::vector<GridPosition3>& before, const std::vector<GridPosition3>& after)
{
    std::vector<StateDelta::CellChange> changes;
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
    return changes;
}

void apply(
    const std::vector<StateDelta::CellChange>& changes, std::vector<GridPosition3>& cells)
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

template <typename Change>
void invert(std::vector<Change>& changes)
{
    for (Change& change : changes) {
        std::swap(change.before, change.after);
        if constexpr (requires { change.beforeNext; }) {
            std::swap(change.beforeNext, change.afterNext);
        }
    }
}

void invert(std::optional<StateDelta::SignalChange>& change)
{
    if (change) {
        std::swap(change->before, change->after);
    }
}

} // namespace

StateDelta StateDelta::between(const GameState& before, const GameState& after)
{
    return {
        .players = unitChanges(before.players, after.players),
        .movables = unitChanges(before.movables, after.movables),
        .enemies = unitChanges(before.enemies, after.enemies),
        .elevators = deviceChanges(before.elevators, after.elevators),
        .minecarts = deviceChanges(before.minecarts, after.minecarts),
        .pistons = deviceChanges(before.pistons, after.pistons),
        .wardrobes = wardrobeChanges(before.wardrobes, after.wardrobes),
        .buttons = signalChange(before.activeButtons, after.activeButtons),
        .levers = signalChange(before.activeLevers, after.activeLevers),
        .gateUnlocks = cellChanges(before.unlockedGates, after.unlockedGates),
        .powerupCollections = cellChanges(before.collectedPowerups, after.collectedPowerups),
        .crumbledFloors = cellChanges(before.crumbledFloors, after.crumbledFloors),
    };
}

void StateDelta::applyTo(GameState& state) const
{
    apply(players, state.players);
    apply(movables, state.movables);
    apply(enemies, state.enemies);
    apply(elevators, state.elevators);
    apply(minecarts, state.minecarts);
    apply(pistons, state.pistons);
    for (const WardrobeChange& change : wardrobes) {
        const auto found = std::ranges::find(
            state.wardrobes, change.cell, &GameState::Wardrobe::cell);
        if (found != state.wardrobes.end()) {
            found->character = change.after;
        }
    }
    if (buttons) {
        state.activeButtons = buttons->after;
    }
    if (levers) {
        state.activeLevers = levers->after;
    }
    apply(gateUnlocks, state.unlockedGates);
    apply(powerupCollections, state.collectedPowerups);
    apply(crumbledFloors, state.crumbledFloors);
}

StateDelta StateDelta::inverted() const
{
    StateDelta result = *this;
    invert(result.players);
    invert(result.movables);
    invert(result.enemies);
    invert(result.elevators);
    invert(result.minecarts);
    invert(result.pistons);
    invert(result.wardrobes);
    invert(result.buttons);
    invert(result.levers);
    invert(result.gateUnlocks);
    invert(result.powerupCollections);
    invert(result.crumbledFloors);
    return result;
}

bool StateDelta::empty() const
{
    return *this == StateDelta {};
}

std::size_t StateDelta::changedEntityCount() const
{
    return players.size() + movables.size() + enemies.size();
}

std::vector<EntityId> StateDelta::changedEntityIds(
    const GameState& before, const GameState& after)
{
    std::vector<EntityId> ids;
    visitChangedIds(before, after, [&](EntityId id) {
        ids.push_back(id);
        return false;
    });
    return ids;
}

bool StateDelta::changesAny(
    const GameState& before, const GameState& after, std::span<const EntityId> ids)
{
    return visitChangedIds(before, after, [&](EntityId id) {
        return contains(ids, id);
    });
}

} // namespace sokoban
