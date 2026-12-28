#pragma once

#include "engine/ActionPlan.hpp"

#include <span>
#include <vector>

// How the world steps of an action are laid out in time.
//
// An action has one state per world step it passes through, its legs, or none
// when it is a single step. The units of a leg walk for the leg's share of the
// action's mechanical duration. Platforms set off when the units have stopped,
// because where units end up decides what is pressed, and a piston that
// strokes more than once can need longer still. So a leg can run past its
// share, and every later one starts once it is over.
namespace sokoban {

[[nodiscard]] inline std::size_t legCount(std::span<const GameState> legs)
{
    return legs.empty() ? 1 : legs.size();
}

[[nodiscard]] inline const GameState& stateBeforeLeg(
    const ActionPlan& action, std::span<const GameState> legs, std::size_t leg)
{
    return leg == 0 ? action.before : legs[leg - 1];
}

[[nodiscard]] inline const GameState& stateAfterLeg(
    const ActionPlan& action, std::span<const GameState> legs, std::size_t leg)
{
    return leg < legs.size() ? legs[leg] : action.after;
}

// A moving platform that changed stops during one leg.
struct PlatformMove {
    EntityTarget target;
    GridPosition3 from {};
    GridPosition3 to {};
    // When it sets off, and how long it travels, within the leg.
    float startSeconds = 0.0f;
    float durationSeconds = 0.0f;
    // Minecarts follow every rail cell between stops. Elevators leave this
    // empty and go straight up or down.
    std::vector<GridPosition3> path;
};

// Without a puzzle minecarts go straight to their next stop. An activation has
// no walking time, but its platforms still travel at the speed of a world step
// of `activationStepSeconds`.
[[nodiscard]] std::vector<PlatformMove> platformMoves(
    const GameState& before,
    const GameState& after,
    float stepSeconds,
    const Puzzle* puzzle,
    float activationStepSeconds = config::stepDurationSeconds);

// The platform that carried a unit from `before` to `after`, if one did: the
// unit is in the platform's column, either on a minecart in the same cell or
// in the stack above where it arrived. Riders always move with their platform.
[[nodiscard]] const PlatformMove* rideOf(
    std::span<const PlatformMove> moves, GridPosition3 before, GridPosition3 after);

// Where a rider boarded: its final cell, before the platform carried it.
[[nodiscard]] inline GridPosition3 boardingCell(const PlatformMove& ride, GridPosition3 after)
{
    return after - (ride.to - ride.from);
}

// The move with which light took a unit on from an elevator, if one did.
[[nodiscard]] const rules::LightMove* liftOf(
    std::span<const rules::LightMove> moves, EntityTarget target);

// The state between walking onto a platform and riding it. Both control motion
// and sound edges need this occupancy, which endpoints alone lose when a rider
// presses and leaves a plate within one leg.
[[nodiscard]] GameState boardingState(
    const GameState& before, const GameState& after, std::span<const PlatformMove> moves,
    std::span<const rules::LightMove> lightMoves = {});

// One world step of an action. It refers to the states it was made from.
struct ActionLeg {
    const GameState& before;
    const GameState& after;
    std::vector<rules::PistonChange> pistonChanges;
    std::vector<rules::LightMove> lightMoves;
    std::vector<PlatformMove> platforms;
    // Within the shown action. `stepSeconds` is how long units walk,
    // `platformSeconds` how long platforms then keep the leg going, and
    // `pistonSeconds` how long pistons do after that.
    float startSeconds = 0.0f;
    float stepSeconds = 0.0f;
    float platformSeconds = 0.0f;
    float pistonSeconds = 0.0f;
    float endSeconds = 0.0f;
};

[[nodiscard]] std::vector<ActionLeg> actionLegs(
    const Puzzle* puzzle,
    const ActionPlan& action,
    std::span<const GameState> legs,
    float mechanicalDurationSeconds,
    float activationStepSeconds = config::stepDurationSeconds,
    std::span<const plans::PlannedAction::PistonCue> pistonChanges = {},
    std::span<const plans::PlannedAction::LightCue> lightMoves = {});

// One full stroke of a piston.
inline constexpr float pistonTravelSeconds = 0.12f;

} // namespace sokoban
