#pragma once

#include "engine/EntityId.hpp"
#include "engine/Rules.hpp"

#include <cassert>
#include <concepts>
#include <cstddef>
#include <optional>
#include <vector>

// The heroes, movables and enemies of a GameState as one kind of thing: a
// unit. The state keeps them in three lists, and every walk over all of them
// goes heroes first, then movables, then enemies.
namespace sokoban::rules {

template <typename T>
concept Unit = std::same_as<T, GameState::Player> ||
    std::same_as<T, GameState::Movable> || std::same_as<T, GameState::Enemy>;

template <Unit T>
inline constexpr EntityKind unitKind = std::same_as<T, GameState::Player>
    ? EntityKind::Player
    : std::same_as<T, GameState::Movable> ? EntityKind::Movable : EntityKind::Enemy;

// The identity of one unit of a state's list.
template <Unit T>
[[nodiscard]] EntityId idAt(const std::vector<T>& units, std::size_t index)
{
    return resolvedEntityId(unitKind<T>, units[index].id, index);
}

template <Unit T>
[[nodiscard]] EntityTarget targetAt(const std::vector<T>& units, std::size_t index)
{
    return { unitKind<T>, idAt(units, index) };
}

// Where the unit with this identity is in its list. Vector position is not
// identity, but a unit rarely moves in its list, so `expected` is asked first.
template <Unit T>
[[nodiscard]] std::optional<std::size_t> indexOfUnit(
    const std::vector<T>& units, EntityId id, std::size_t expected = 0)
{
    if (expected < units.size() && idAt(units, expected) == id) {
        return expected;
    }
    for (std::size_t index = 0; index < units.size(); ++index) {
        if (idAt(units, index) == id) {
            return index;
        }
    }
    return std::nullopt;
}

template <Unit T>
[[nodiscard]] const T* findUnit(
    const std::vector<T>& units, EntityId id, std::size_t expected = 0)
{
    const auto index = indexOfUnit(units, id, expected);
    return index ? &units[*index] : nullptr;
}

// On the board. A sunken unit only fills its water, and a dead one keeps
// nothing but its place in the state. A hero that sinks is dead as well.
template <Unit T>
[[nodiscard]] bool isLive(const T& unit)
{
    if constexpr (requires { unit.fallen; }) {
        return !unit.dead && !unit.fallen;
    } else {
        return !unit.dead;
    }
}

// A lily pad is a thin floor on the water. It shares its cell with what stands on it,
// and is in nobody's way.
template <Unit T>
[[nodiscard]] constexpr bool isThinFloor(const T& unit)
{
    if constexpr (requires { unit.type; }) return unit.type == TileType::LilyPad;
    else return false;
}

// The first live unit of one kind that fills `cell`.
template <Unit T>
[[nodiscard]] std::optional<std::size_t> liveIndexAt(
    const std::vector<T>& units, GridPosition3 cell,
    std::optional<std::size_t> ignored = std::nullopt)
{
    for (std::size_t i = 0; i < units.size(); ++i) {
        if (i != ignored && units[i].cell == cell && isLive(units[i]) && !isThinFloor(units[i])) {
            return i;
        }
    }
    return std::nullopt;
}

// What takes a unit along from below: a belt, or for a pad the current it floats on.
template <Unit T>
[[nodiscard]] std::optional<MoveDirection> beltUnder(
    const Puzzle& puzzle, const GameState& state, const T& unit)
{
    if (isThinFloor(unit) && isOpenWater(puzzle, state, unit.cell) &&
        !conveyorDirectionForTile(puzzle.tileAt(unit.cell))) {
        return waterStreamDirectionAt(puzzle, unit.cell);
    }
    return conveyorDirectionAt(puzzle, state, unit.cell);
}

// A unit by its place in the state.
struct UnitAt {
    EntityKind kind = EntityKind::Player;
    std::size_t index = 0;

    bool operator==(const UnitAt&) const = default;
};

// Calls `visit` with the stored hero, movable or enemy.
template <typename State, typename Visitor>
decltype(auto) visitUnit(State& state, UnitAt unit, Visitor visit)
{
    assert(unit.kind == EntityKind::Player || unit.kind == EntityKind::Movable ||
        unit.kind == EntityKind::Enemy);
    switch (unit.kind) {
    case EntityKind::Player: return visit(state.players[unit.index]);
    case EntityKind::Enemy: return visit(state.enemies[unit.index]);
    default: return visit(state.movables[unit.index]);
    }
}

[[nodiscard]] inline bool isLive(const GameState& state, UnitAt unit)
{
    return visitUnit(state, unit, [](const auto& stored) { return isLive(stored); });
}

[[nodiscard]] inline GridPosition3 unitCell(const GameState& state, UnitAt unit)
{
    return visitUnit(state, unit, [](const auto& stored) { return stored.cell; });
}

[[nodiscard]] inline EntityId unitId(const GameState& state, UnitAt unit)
{
    return visitUnit(state, unit, [&](const auto& stored) {
        return resolvedEntityId(unit.kind, stored.id, unit.index);
    });
}

[[nodiscard]] inline std::optional<UnitAt> unitWithId(
    const GameState& state, EntityKind kind, EntityId id)
{
    const auto among = [&](const auto& units) -> std::optional<UnitAt> {
        for (std::size_t index = 0; index < units.size(); ++index) {
            if (idAt(units, index) == id) return UnitAt { kind, index };
        }
        return std::nullopt;
    };
    return kind == EntityKind::Player ? among(state.players)
        : kind == EntityKind::Enemy   ? among(state.enemies)
                                      : among(state.movables);
}

// Calls `visit(id, stored)` for every unit.
template <typename Visitor>
void forEachUnit(const GameState& state, Visitor visit)
{
    const auto visitAll = [&](const auto& units) {
        for (std::size_t i = 0; i < units.size(); ++i) {
            visit(idAt(units, i), units[i]);
        }
    };
    visitAll(state.players);
    visitAll(state.movables);
    visitAll(state.enemies);
}

// Calls `visit(index, before, after)` for every unit that is in both states.
template <Unit T, typename Visitor>
void forEachPair(const std::vector<T>& before, const std::vector<T>& after, Visitor visit)
{
    for (std::size_t index = 0; index < before.size(); ++index) {
        if (const T* next = findUnit(after, idAt(before, index), index)) {
            visit(index, before[index], *next);
        }
    }
}

// One live unit standing in `cell`. Units never share a cell, except for an
// Engineer and the gem underfoot, where the hero answers.
[[nodiscard]] inline std::optional<UnitAt> liveUnitAt(
    const GameState& state, GridPosition3 cell)
{
    if (const auto player = liveIndexAt(state.players, cell)) {
        return UnitAt { EntityKind::Player, *player };
    }
    if (const auto movable = liveIndexAt(state.movables, cell)) {
        return UnitAt { EntityKind::Movable, *movable };
    }
    if (const auto enemy = liveIndexAt(state.enemies, cell)) {
        return UnitAt { EntityKind::Enemy, *enemy };
    }
    return std::nullopt;
}

} // namespace sokoban::rules
