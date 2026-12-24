#pragma once

#include "engine/EntityId.hpp"
#include "engine/Rules.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace sokoban {

// What one action changed, entity by entity.
//
// Completing an action used to assign a whole GameState. That is only safe
// while exactly one action is ever in flight: once actions can overlap, the
// last one to finish would overwrite everything the others had done, because
// its `after` is a snapshot of a world that no longer exists. Applying a delta
// touches only the entities the action actually changed, so actions with
// disjoint effects compose.
//
// Entities are keyed by id, never by vector position. Mirror activation
// appends players, so an action that completes first can shift the indices out
// from under a delta computed earlier. States authored without ids (tests,
// editor previews) fall back to `resolvedEntityId`, which derives a stable key
// from the index - see EntityId.hpp, which exists for exactly this reason.
struct StateDelta {
    template <typename Entity>
    struct Change {
        EntityId id = invalidEntityId;
        // An unset `before` is an entity the action created; an unset `after`
        // is one it removed. Both are needed: mirror activation creates
        // players, and undoing it has to take them back out again.
        std::optional<Entity> before;
        std::optional<Entity> after;
        // Restore the entity ahead of the next surviving neighbour on undo.
        EntityId beforeNext = invalidEntityId;
        EntityId afterNext = invalidEntityId;

        bool operator==(const Change&) const = default;
    };

    // Entities that differ between the two states. Unchanged entities are
    // absent, which is the whole point - they are what a concurrent action is
    // free to be touching.
    [[nodiscard]] static StateDelta between(
        const GameState& before,
        const GameState& after);

    // Writes only this delta's entities into `state`, leaving everything else
    // as it is.
    //
    // Applying to the same `before` it was computed from reproduces `after`
    // exactly, including the order of restored entities.
    void applyTo(GameState& state) const;

    // Swaps each change's endpoints, so undo is the same machinery run
    // backwards.
    [[nodiscard]] StateDelta inverted() const;

    [[nodiscard]] bool empty() const;
    // Entities only. Platforms have no entity IDs.
    [[nodiscard]] std::size_t changedEntityCount() const;

    // The entities the delta between these states would hold, for a caller
    // that needs no more than their ids: players, then movables, then enemies.
    [[nodiscard]] static std::vector<EntityId> changedEntityIds(
        const GameState& before, const GameState& after);
    // Whether any of `ids` is among them.
    [[nodiscard]] static bool changesAny(const GameState& before,
        const GameState& after, std::span<const EntityId> ids);

    bool operator==(const StateDelta&) const = default;

    // Every state lists its devices in the puzzle's order, so an index
    // identifies one across states.
    template <typename Device>
    struct DeviceChange {
        std::size_t index = 0;
        Device before;
        Device after;

        bool operator==(const DeviceChange&) const = default;
    };

    struct WardrobeChange {
        GridPosition3 cell {};
        CharacterType before = CharacterType::Lorekeeper;
        CharacterType after = CharacterType::Lorekeeper;

        bool operator==(const WardrobeChange&) const = default;
    };

    std::vector<Change<GameState::Player>> players;
    std::vector<Change<GameState::Movable>> movables;
    std::vector<Change<GameState::Enemy>> enemies;
    std::vector<DeviceChange<GameState::Elevator>> elevators;
    std::vector<DeviceChange<GameState::Minecart>> minecarts;
    std::vector<DeviceChange<GameState::Piston>> pistons;
    std::vector<WardrobeChange> wardrobes;
    // The cells of every button, or lever, that is on. Only one action at a
    // time may change them, so the lists are replaced as a whole.
    struct SignalChange {
        std::vector<GridPosition3> before;
        std::vector<GridPosition3> after;
        bool operator==(const SignalChange&) const = default;
    };
    std::optional<SignalChange> buttons;
    std::optional<SignalChange> levers;
    // Persistent changes are keyed by cell so independent actions compose.
    struct CellChange {
        GridPosition3 cell {};
        bool before = false;
        bool after = false;
        bool operator==(const CellChange&) const = default;
    };
    std::vector<CellChange> gateUnlocks;
    std::vector<CellChange> powerupCollections;
    std::vector<CellChange> crumbledFloors;
};

} // namespace sokoban
