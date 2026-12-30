#pragma once

#include "engine/Character.hpp"
#include "engine/JsonFields.hpp"
#include "engine/Lookup.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <vector>

// How a GameState is kept, in saved games and in recorded solutions. The two
// styles differ in how a cell and a direction are written, and a save leaves
// out most of what is empty. A new part of GameState is described here once.
namespace sokoban {

struct SaveJson {
    static constexpr bool omitsEmpty = true;
    static constexpr bool checksWriting = true;
    static constexpr bool sortsNames = false;
};

struct SolutionJson {
    static constexpr bool omitsEmpty = false;
    // Every state has a digest.
    static constexpr bool checksWriting = false;
    static constexpr bool sortsNames = true;
};

template <class Style>
struct JsonForm<Style, CharacterType> {
    static std::string_view to(CharacterType type) { return characterTypeName(type); }
    static auto from(std::string_view name) { return characterTypeFromName(name); }
};

template <class Style>
struct JsonForm<Style, TileType> {
    static std::string_view to(TileType type) { return tileTypeName(type); }
    static auto from(std::string_view name) { return tileTypeFromName(name); }
};

template <class Style>
struct JsonForm<Style, CharacterAbilityGrants> {
    static uint32_t to(CharacterAbilityGrants grants) { return grants.packed(); }
    static std::optional<CharacterAbilityGrants> from(uint32_t packed)
    {
        if (packed > CharacterAbilityGrants::maxPacked) return std::nullopt;
        return CharacterAbilityGrants::unpack(packed);
    }
};

template <>
struct JsonForm<SolutionJson, MoveDirection> {
    static uint8_t to(MoveDirection direction) { return static_cast<uint8_t>(direction); }
    static std::optional<MoveDirection> from(uint8_t number)
    {
        if (number > to(MoveDirection::Right)) return std::nullopt;
        return static_cast<MoveDirection>(number);
    }
};

template <>
struct JsonForm<SaveJson, MoveDirection> {
    static constexpr std::array<std::string_view, 4> names { "up", "down", "left", "right" };
    static std::string_view to(MoveDirection direction) { return names[static_cast<std::size_t>(direction)]; }
    static std::optional<MoveDirection> from(std::string_view name)
    {
        const auto found = std::ranges::find(names, name);
        if (found == names.end()) return std::nullopt;
        return static_cast<MoveDirection>(found - names.begin());
    }
};

template <>
struct JsonForm<SolutionJson, GridPosition3> {
    static std::array<int, 3> to(GridPosition3 cell) { return { cell.x, cell.y, cell.z }; }
    static std::optional<GridPosition3> from(const std::array<int, 3>& cell)
    {
        return GridPosition3 { cell[0], cell[1], cell[2] };
    }
};

template <class Archive>
void fields(Archive& json, Field<Archive, GridPosition3>& cell)
{
    json("x", cell.x);
    json("y", cell.y);
    json("z", cell.z);
}

[[nodiscard]] constexpr bool isTurn(uint8_t quarterTurns) { return quarterTurns < 4; }

[[nodiscard]] constexpr bool areGrants(CharacterAbilityGrants grants)
{
    return grants.packed() <= CharacterAbilityGrants::maxPacked;
}

[[nodiscard]] inline bool allDifferent(const auto& list)
{
    for (auto item = list.begin(); item != list.end(); ++item) {
        if (std::find(list.begin(), item, *item) != item) return false;
    }
    return true;
}

[[nodiscard]] inline bool areGemIds(const std::vector<EntityId>& ids)
{
    return allDifferent(ids) && !contains(ids, invalidEntityId);
}

template <class Archive>
void fields(Archive& json, Field<Archive, GameState::Player>& player)
{
    json("id", player.id);
    json("cell", player.cell);
    json("character", player.character);
    json("controller", player.controller);
    json("dead", player.dead);
    json("drowned", player.drowned);
    json("sliding", player.sliding);
    json.sparse("quarterTurns", player.quarterTurns);
    json.optional("tumbling", player.tumbling);
    json.optional("abilityGrants", player.abilityGrants);
    json.optional("facing", player.facing);
    json.optional("enteredWardrobe", player.enteredWardrobe);
    json.optional("carriedGems", player.carriedGems);
    json.check(isTurn(player.quarterTurns), "'quarterTurns' has to be from 0 to 3");
    json.check(areGrants(player.abilityGrants), "'abilityGrants' has an unknown ability");
    json.check(areGemIds(player.carriedGems), "'carriedGems' has to name different gems");
}

template <class Archive>
void fields(Archive& json, Field<Archive, GameState::CrystalOrigin>& origin)
{
    json("character", origin.character);
    json("controller", origin.controller);
    json("abilityGrants", origin.abilityGrants);
    json("quarterTurns", origin.quarterTurns);
    json.optional("turret", origin.turret);
    // A number in both styles.
    using Number = JsonForm<SolutionJson, MoveDirection>;
    std::optional<uint8_t> facing;
    if (origin.facing) facing = Number::to(*origin.facing);
    json.optional("facing", facing);
    if constexpr (Archive::reading) {
        if (facing) origin.facing = Number::from(*facing);
        json.check(origin.facing.has_value() == facing.has_value(), "'facing' has to be from 0 to 3");
    }
    json.optional("carriedGems", origin.carriedGems);
    json.check(isTurn(origin.quarterTurns), "'quarterTurns' has to be from 0 to 3");
    json.check(areGrants(origin.abilityGrants), "'abilityGrants' has an unknown ability");
    json.check(areGemIds(origin.carriedGems), "'carriedGems' has to name different gems");
    json.check(origin.character || (origin.controller == invalidEntityId &&
                   origin.abilityGrants == CharacterAbilityGrants {} && !origin.facing &&
                   origin.carriedGems.empty()),
        "only a hero has a controller, abilities, a heading or gems");
}

template <class Archive>
void fields(Archive& json, Field<Archive, GameState::Movable>& movable)
{
    json("id", movable.id);
    json("type", movable.type);
    json("cell", movable.cell);
    json("fallen", movable.fallen);
    json("dead", movable.dead);
    json("sliding", movable.sliding);
    json.sparse("quarterTurns", movable.quarterTurns);
    json.optional("tumbling", movable.tumbling);
    json.optional("crystalOrigin", movable.crystalOrigin);
    json.check(isTurn(movable.quarterTurns), "'quarterTurns' has to be from 0 to 3");
    if (!movable.crystalOrigin) return;
    json.check(movable.type == TileType::Tree || (tileTypeIsCrystal(movable.type) &&
                   (movable.type == TileType::SkippingCrystal) ==
                       (movable.crystalOrigin->character == CharacterType::Ranger)),
        "'crystalOrigin' does not match its rock");
}

template <class Archive>
void fields(Archive& json, Field<Archive, GameState::Enemy>& enemy)
{
    json("id", enemy.id);
    json("cell", enemy.cell);
    json("fallen", enemy.fallen);
    json("dead", enemy.dead);
    json("sliding", enemy.sliding);
    json.sparse("quarterTurns", enemy.quarterTurns);
    json.optional("tumbling", enemy.tumbling);
    json.check(isTurn(enemy.quarterTurns), "'quarterTurns' has to be from 0 to 3");
}

template <class Archive>
void fields(Archive& json, Field<Archive, GameState::Elevator>& elevator)
{
    json("cell", elevator.cell);
    json("phase", elevator.phase);
}

template <class Archive>
void fields(Archive& json, Field<Archive, GameState::Minecart>& minecart)
{
    json("cell", minecart.cell);
    json("phase", minecart.phase);
}

template <class Archive>
void fields(Archive& json, Field<Archive, GameState::Piston>& piston)
{
    json("extended", piston.extended);
}

template <class Archive>
void fields(Archive& json, Field<Archive, GameState::Wardrobe>& wardrobe)
{
    json("cell", wardrobe.cell);
    json("character", wardrobe.character);
}

template <class Archive>
void fields(Archive& json, Field<Archive, GameState>& state)
{
    json("players", state.players);
    json("movables", state.movables);
    json("enemies", state.enemies);
    // One entry for each on the board, in its order. Restoring a saved game
    // checks the values by playing it again.
    json.sparse("elevators", state.elevators);
    json.sparse("minecarts", state.minecarts);
    json.optional("pistons", state.pistons);
    json.sparse("wardrobes", state.wardrobes);
    json.sparse("activeButtons", state.activeButtons);
    json.sparse("activeLevers", state.activeLevers);
    // Empty ones stay out of solutions too, so that older ones and their
    // digests remain valid.
    json.optional("unlockedGates", state.unlockedGates);
    json.optional("collectedPowerups", state.collectedPowerups);
    json.optional("crumbledFloors", state.crumbledFloors);
    json.check(allDifferent(state.activeButtons), "'activeButtons' names a cell twice");
    json.check(allDifferent(state.activeLevers), "'activeLevers' names a cell twice");
    for (const auto* cells : { &state.unlockedGates, &state.collectedPowerups, &state.crumbledFloors }) {
        const bool inOrder =
            std::ranges::adjacent_find(*cells, std::ranges::greater_equal {}, gridOrder) == cells->end();
        json.check(inOrder && std::ranges::none_of(*cells, [](GridPosition3 cell) {
            return std::min({ cell.x, cell.y, cell.z }) < 0;
        }), "gates, powerups and crumbled floors have to be in z/y/x order, each once and on the board");
    }
}

} // namespace sokoban
