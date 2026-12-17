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
    // Entity ids use players, movables, enemies order, matching the delta's
    // application order. Appending preserves that order and intentionally
    // does not deduplicate ids.
    void appendChangedEntityIds(std::vector<EntityId>& destination) const;
    [[nodiscard]] std::vector<EntityId> changedEntityIds() const;
    [[nodiscard]] bool changesAny(std::span<const EntityId> ids) const;

    bool operator==(const StateDelta&) const = default;

    // Every elevator is present in Puzzle::elevators() order, so its index
    // identifies a platform across states.
    struct ElevatorChange {
        std::size_t index = 0;
        GameState::Elevator before;
        GameState::Elevator after;

        bool operator==(const ElevatorChange&) const = default;
    };

    struct MinecartChange {
        std::size_t index = 0;
        GameState::Minecart before;
        GameState::Minecart after;

        bool operator==(const MinecartChange&) const = default;
    };

    struct WardrobeChange {
        GridPosition3 cell {};
        CharacterType before = CharacterType::Lorekeeper;
        CharacterType after = CharacterType::Lorekeeper;

        bool operator==(const WardrobeChange&) const = default;
    };

    struct PistonChange {
        std::size_t index = 0;
        GameState::Piston before;
        GameState::Piston after;

        bool operator==(const PistonChange&) const = default;
    };

    std::vector<Change<GameState::Player>> players;
    std::vector<Change<GameState::Movable>> movables;
    std::vector<Change<GameState::Enemy>> enemies;
    std::vector<ElevatorChange> elevators;
    std::vector<MinecartChange> minecarts;
    std::vector<PistonChange> pistons;
    std::vector<WardrobeChange> wardrobes;
    struct ButtonChange {
        std::vector<GridPosition3> before;
        std::vector<GridPosition3> after;
        bool operator==(const ButtonChange&) const = default;
    };
    std::optional<ButtonChange> buttons;
    struct LeverChange {
        std::vector<GridPosition3> before;
        std::vector<GridPosition3> after;
        bool operator==(const LeverChange&) const = default;
    };
    std::optional<LeverChange> levers;
    // Persistent changes are keyed by cell so independent actions compose.
    struct CellChange {
        GridPosition3 cell {};
        bool before = false;
        bool after = false;
        bool operator==(const CellChange&) const = default;
    };
    using GateUnlockChange = CellChange;
    using PowerupCollectionChange = CellChange;
    std::vector<GateUnlockChange> gateUnlocks;
    std::vector<PowerupCollectionChange> powerupCollections;
    std::vector<CellChange> crumbledFloors;
};

} // namespace sokoban
