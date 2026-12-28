#include "engine/ActionLegs.hpp"

#include "engine/ElevatorVisuals.hpp"
#include "engine/Lookup.hpp"
#include "engine/StateUnits.hpp"

#include <algorithm>
#include <utility>

namespace sokoban {
namespace {

// Every rail cell a minecart passes from one stop to the next, with both.
std::vector<GridPosition3> minecartPath(
    const Puzzle& puzzle,
    std::size_t index,
    const GameState::Minecart& before,
    const GameState::Minecart& after)
{
    std::vector<GridPosition3> straight { before.cell, after.cell };
    if (index >= puzzle.minecartRoutes().size()) return straight;
    const Puzzle::MinecartRoute& route = puzzle.minecartRoutes()[index];
    const std::size_t fromStop = rules::minecartStopIndex(route, before.phase);
    const std::size_t toStop = rules::minecartStopIndex(route, after.phase);
    if (fromStop >= route.stopCellIndices.size() ||
        toStop >= route.stopCellIndices.size() || route.cells.empty() ||
        route.stops[fromStop] != before.cell || route.stops[toStop] != after.cell) {
        return straight;
    }

    std::vector<GridPosition3> path { before.cell };
    const std::size_t from = route.stopCellIndices[fromStop];
    const std::size_t to = route.stopCellIndices[toStop];
    const bool closesLoop = route.loop && toStop == 0 && fromStop + 1 == route.stops.size();
    if (to > from) {
        for (std::size_t cell = from + 1; cell <= to; ++cell) path.push_back(route.cells[cell]);
    } else if (closesLoop) {
        for (std::size_t cell = from + 1; cell < route.cells.size(); ++cell) path.push_back(route.cells[cell]);
        path.push_back(route.cells.front());
    } else {
        for (std::size_t cell = from; cell > to; --cell) path.push_back(route.cells[cell - 1]);
    }
    return path.back() == after.cell ? path : straight;
}

// How much longer a leg runs than its units and platforms for a piston that
// strokes several times. The first stroke overlaps the units' travel.
float pistonStrokeExtraSeconds(
    float stepSeconds, float platformSeconds, std::span<const rules::PistonChange> changes)
{
    float longest = 0.0f;
    for (const rules::PistonChange& change : changes) {
        const auto strokes = std::ranges::count(changes, change.cell, &rules::PistonChange::cell);
        longest = std::max(longest, std::max(stepSeconds, pistonTravelSeconds) +
            static_cast<float>(strokes - 1) * pistonTravelSeconds);
    }
    return std::max(0.0f, longest - (std::max(stepSeconds, 0.0f) + platformSeconds));
}

} // namespace

std::vector<PlatformMove> platformMoves(
    const GameState& before,
    const GameState& after,
    float stepSeconds,
    const Puzzle* puzzle,
    float activationStepSeconds)
{
    const float travelStepSeconds =
        stepSeconds > 0.0f ? stepSeconds : std::max(activationStepSeconds, 0.0f);
    std::vector<PlatformMove> moves;
    const auto add = [&](EntityKind kind, std::size_t index, GridPosition3 from, GridPosition3 to,
                         std::vector<GridPosition3> path) {
        int distance = 0;
        GridPosition3 previous = from;
        for (const GridPosition3 cell : path) distance += gridDistance(std::exchange(previous, cell), cell);
        distance += gridDistance(previous, to);
        moves.push_back({
            .target = { kind, resolvedEntityId(kind, invalidEntityId, index) },
            .from = from,
            .to = to,
            .startSeconds = stepSeconds,
            .durationSeconds = travelStepSeconds *
                config::elevatorSecondsPerLayerPerStep * static_cast<float>(distance),
            .path = std::move(path),
        });
    };
    for (std::size_t index = 0; index < std::min(before.elevators.size(), after.elevators.size()); ++index) {
        const GridPosition3 from = before.elevators[index].cell;
        const GridPosition3 to = after.elevators[index].cell;
        if (from != to) add(EntityKind::Elevator, index, from, to, {});
    }
    for (std::size_t index = 0; index < std::min(before.minecarts.size(), after.minecarts.size()); ++index) {
        const auto& from = before.minecarts[index];
        const auto& to = after.minecarts[index];
        if (from.cell == to.cell) continue;
        add(EntityKind::Minecart, index, from.cell, to.cell, puzzle
            ? minecartPath(*puzzle, index, from, to)
            : std::vector<GridPosition3> { from.cell, to.cell });
    }
    return moves;
}

const PlatformMove* rideOf(
    std::span<const PlatformMove> moves, GridPosition3 before, GridPosition3 after)
{
    if (before == after) return nullptr;
    const auto ride = std::ranges::find_if(moves, [&](const PlatformMove& move) {
        const GridPosition3 boarded = boardingCell(move, after);
        return xy(boarded) == xy(move.from) && boarded.z >= move.from.z;
    });
    return ride == moves.end() ? nullptr : &*ride;
}

const rules::LightMove* liftOf(std::span<const rules::LightMove> moves, EntityTarget target)
{
    const auto lift = std::ranges::find_if(moves, [&](const rules::LightMove& move) {
        return move.onElevator && move.target == target;
    });
    return lift == moves.end() ? nullptr : &*lift;
}

GameState boardingState(
    const GameState& before, const GameState& after, std::span<const PlatformMove> moves,
    std::span<const rules::LightMove> lightMoves)
{
    GameState boarded = after;
    const auto stepBack = [&](auto& units, const auto& starts) {
        for (std::size_t index = 0; index < std::min(units.size(), starts.size()); ++index) {
            const auto* lift = liftOf(lightMoves, rules::targetAt(starts, index));
            if (lift) {
                units[index].cell = lift->from;
            } else if (const auto* ride = rideOf(moves, starts[index].cell, units[index].cell)) {
                units[index].cell = boardingCell(*ride, units[index].cell);
            }
        }
    };
    stepBack(boarded.players, before.players);
    stepBack(boarded.movables, before.movables);
    stepBack(boarded.enemies, before.enemies);
    return boarded;
}

std::vector<ActionLeg> actionLegs(
    const Puzzle* puzzle,
    const ActionPlan& action,
    std::span<const GameState> legs,
    float mechanicalDurationSeconds,
    float activationStepSeconds,
    std::span<const plans::PlannedAction::PistonCue> pistonChanges,
    std::span<const plans::PlannedAction::LightCue> lightMoves)
{
    const auto durations = plans::legDurations(puzzle, action.before, legs, mechanicalDurationSeconds);
    std::vector<ActionLeg> result;
    result.reserve(durations.size());
    float start = 0.0f;
    for (std::size_t index = 0; index < durations.size(); ++index) {
        ActionLeg leg {
            .before = stateBeforeLeg(action, legs, index),
            .after = stateAfterLeg(action, legs, index),
            .startSeconds = start,
            .stepSeconds = durations[index],
        };
        for (const auto& cue : pistonChanges) {
            if (cue.legIndex == index) leg.pistonChanges.push_back(cue.change);
        }
        for (const auto& cue : lightMoves) {
            if (cue.legIndex == index) leg.lightMoves.push_back(cue.move);
        }
        leg.platforms = platformMoves(
            leg.before, leg.after, leg.stepSeconds, puzzle, activationStepSeconds);
        for (const PlatformMove& move : leg.platforms) {
            leg.platformSeconds = std::max(leg.platformSeconds, move.durationSeconds);
        }
        leg.pistonSeconds =
            pistonStrokeExtraSeconds(leg.stepSeconds, leg.platformSeconds, leg.pistonChanges);
        start += leg.stepSeconds + leg.platformSeconds + leg.pistonSeconds;
        leg.endSeconds = start;
        result.push_back(std::move(leg));
    }
    return result;
}

} // namespace sokoban
