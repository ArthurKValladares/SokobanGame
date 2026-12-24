#pragma once

#include "engine/AnimationCatalog.hpp"
#include "engine/Lookup.hpp"
#include "engine/StateUnits.hpp"
#include "engine/render/WaterGeometry.hpp"


// Where the units of a settled state are drawn, and what they are seen doing.
// Shared by the parts of GameplayPresentation.
namespace sokoban {

// An unsupported death keeps its lowest in-bounds cell for replay and undo. A
// minecart can still hold a dead actor at that layer.
template <rules::Unit T>
[[nodiscard]] bool lostToVoid(const GameState& state, const T& unit)
{
    if constexpr (requires { unit.drowned; }) {
        if (unit.drowned) return false;
    }
    return unit.dead && unit.cell.z == 0 &&
        !contains(state.minecarts, unit.cell, &GameState::Minecart::cell);
}

// Where a unit of `state` rests: in its cell, or below it once it sank into
// water or fell off the board. `cell` stands in for the cell it is in.
template <rules::Unit T>
[[nodiscard]] Vec3 restPosition(const GameState& state, const T& unit, GridPosition3 cell)
{
    constexpr float voidFallDepthBelowBoard = 1.0f;
    float depth = lostToVoid(state, unit) ? voidFallDepthBelowBoard : 0.0f;
    if constexpr (requires { unit.drowned; }) {
        if (unit.drowned) depth = config::drownedPlayerDepthBelowGround;
    } else {
        if (unit.fallen) depth = config::sunkenMovableDepthBelowGround;
    }
    Vec3 position = toVec3(cell);
    position.z -= depth;
    return position;
}

template <rules::Unit T>
[[nodiscard]] Vec3 restPosition(const GameState& state, const T& unit)
{
    return restPosition(state, unit, unit.cell);
}

[[nodiscard]] inline AnimationUse restAnimation(const GameState::Player& player)
{
    return player.dead ? AnimationUse::PlayerDeadIdle : AnimationUse::PlayerIdle;
}

} // namespace sokoban
