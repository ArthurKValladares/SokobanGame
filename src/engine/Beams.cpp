#include "engine/Beams.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <limits>
#include <span>

namespace sokoban::rules {
namespace {

std::optional<MoveDirection> directionForOffset(GridPosition offset)
{
    for (const MoveDirection direction : { MoveDirection::Up, MoveDirection::Right,
             MoveDirection::Down, MoveDirection::Left }) {
        if (directionOffset(direction) == offset) {
            return direction;
        }
    }
    return std::nullopt;
}

enum class Meeting : uint8_t { Lit, LitTerrain, Turned, Stopped };

bool isBeamTerrain(TileType tile)
{
    return tileTypeIsGround(tile) || tileTypeIsWall(tile) || tile == TileType::CrumblingFloor;
}

struct MeetingResult {
    Meeting meeting = Meeting::Lit;
    std::optional<std::size_t> movable;
    MoveDirection turned = MoveDirection::Up;
};

MeetingResult meet(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell,
    MoveDirection direction)
{
    const GameState::Movable* unit = movableAt(state, cell);
    const std::optional<std::size_t> index = unit != nullptr
        ? std::optional(static_cast<std::size_t>(unit - state.movables.data()))
        : std::nullopt;
    // A mirror is asked for through the rules, which also know the turns of
    // mirrors that older puzzles kept in the static grid.
    if (const std::optional<TileType> mirror = mirrorTileAt(puzzle, state, cell)) {
        const MirrorFaces faces = *mirrorFaces(*mirror);
        const GridPosition travel = directionOffset(direction);
        const GridPosition arrival { -travel.x, -travel.y };
        if (arrival == faces.first || arrival == faces.second) {
            return { Meeting::Turned, index, *directionForOffset(
                arrival == faces.first ? faces.second : faces.first) };
        }
        return { Meeting::Stopped, index };
    }
    if (unit != nullptr && !tileTypeIsOrganic(unit->type)) {
        return { Meeting::Stopped, index };
    }
    if (!puzzle.inBounds(cell)) {
        // The open plane above the highest layer.
        return {};
    }
    const TileType tile = liveTileAt(puzzle, state, cell);
    if (isBeamTerrain(tile)) {
        return { Meeting::LitTerrain };
    }
    if (tileTypeIsGate(tile)) {
        const Puzzle::Gate* gate = puzzle.gateAt(cell);
        return { gate != nullptr && isGateOpen(puzzle, state, *gate)
                ? Meeting::Lit : Meeting::Stopped };
    }
    if (tile == TileType::Minecart ||
        tile == TileType::MinecartGate || tileTypeIsLectern(tile) ||
        tileTypeIsPiston(tile)) {
        return { Meeting::Stopped };
    }
    return {};
}

void traceEmitter(
    const Puzzle& puzzle, const GameState& state, std::size_t emitter,
    BeamColor color, MoveDirection direction, BeamTrace& trace)
{
    GridPosition3 cell = state.movables[emitter].cell;
    BeamSegment segment {
        .color = color,
        .emitter = emitter,
        .direction = direction,
        .from = cell,
        .fromEdge = directionOffset(direction),
    };
    // Only a mirror or a portal can bring a beam back onto its own path, so
    // where each run after the first started is enough to find a loop.
    const std::size_t firstRun = trace.segments.size();
    const auto finish = [&](GridPosition3 to, GridPosition toEdge, BeamEnd end,
                            std::optional<std::size_t> movable = std::nullopt) {
        segment.to = to;
        segment.toEdge = toEdge;
        segment.end = end;
        segment.endMovable = movable;
        trace.segments.push_back(segment);
    };
    // Starts the next run. False when the beam has been here, going this way.
    const auto begin = [&](GridPosition3 from, GridPosition fromEdge) {
        const std::span runs = std::span(trace.segments).subspan(firstRun + 1);
        if (std::ranges::any_of(runs, [&](const BeamSegment& run) {
                return run.from == from && run.direction == direction;
            })) {
            trace.segments.back().loops = true;
            return false;
        }
        segment.direction = direction;
        segment.from = from;
        segment.fromEdge = fromEdge;
        return true;
    };
    while (true) {
        const GridPosition travel = directionOffset(direction);
        if (const auto crossing = puzzle.portalCrossing(cell, travel)) {
            finish(cell, travel, BeamEnd::Portal);
            cell = crossing->exit;
            direction = rotateDirection(direction, crossing->quarterTurns);
            if (!begin(cell, { -crossing->direction.x, -crossing->direction.y })) {
                return;
            }
        } else {
            const GridPosition3 next = movementTarget(cell, direction);
            if (!puzzle.inStandingBounds(next)) {
                finish(cell, travel, BeamEnd::Open);
                return;
            }
            cell = next;
        }
        const MeetingResult result = meet(puzzle, state, cell, direction);
        switch (result.meeting) {
        case Meeting::Lit:
        case Meeting::LitTerrain:
            trace.cells.push_back({
                .cell = cell,
                .color = color,
                .direction = direction,
                // The run still being followed is the next one finished.
                .segment = trace.segments.size(),
                .terrain = result.meeting == Meeting::LitTerrain,
            });
            break;
        case Meeting::Turned:
            finish(cell, {}, BeamEnd::Mirror, result.movable);
            direction = result.turned;
            if (!begin(cell, {})) {
                return;
            }
            break;
        case Meeting::Stopped: {
            const GridPosition arrival = directionOffset(direction);
            finish(cell, { -arrival.x, -arrival.y }, BeamEnd::Blocked, result.movable);
            return;
        }
        }
    }
}

} // namespace

std::optional<MoveDirection> beamEmitterDirectionForTile(TileType tile)
{
    return tileTypeIsBeamEmitter(tile) ? tileDirection(tile) : std::nullopt;
}

std::optional<MoveDirection> beamEmitterDirection(const GameState::Movable& movable)
{
    const std::optional<MoveDirection> authored =
        beamEmitterDirectionForTile(movable.type);
    return authored ? std::optional(rotateDirection(*authored, movable.quarterTurns))
                    : std::nullopt;
}

bool hasLiveBeamEmitter(const GameState& state)
{
    return std::ranges::any_of(state.movables, [](const GameState::Movable& movable) {
        return tileTypeIsBeamEmitter(movable.type) && !movable.dead && !movable.fallen;
    });
}

BeamTrace traceBeams(const Puzzle& puzzle, const GameState& state)
{
    BeamTrace trace;
    traceBeams(puzzle, state, trace);
    return trace;
}

void traceBeams(const Puzzle& puzzle, const GameState& state, BeamTrace& trace)
{
    trace.segments.clear();
    trace.cells.clear();
    if (!beamsPowered(puzzle, state)) return;
    for (std::size_t index = 0; index < state.movables.size(); ++index) {
        const GameState::Movable& movable = state.movables[index];
        const std::optional<MoveDirection> direction = beamEmitterDirection(movable);
        if (!direction || movable.dead || movable.fallen) {
            continue;
        }
        traceEmitter(puzzle, state, index, *beamColorForTile(movable.type),
            *direction, trace);
    }
}

bool beamLights(const BeamTrace& trace, GridPosition3 cell, BeamColor color)
{
    return std::ranges::any_of(trace.cells, [&](const BeamCell& lit) {
        return lit.color == color && lit.cell == cell;
    });
}

bool redBeamCanUnlockGate(const Puzzle::Gate& gate)
{
    return !gate.enemyGate && gate.color.x > 0.0f &&
        gate.color.x >= 2.0f * gate.color.y &&
        gate.color.x >= 2.0f * gate.color.z;
}

namespace {

// What one orange beam makes of a step.
int doubledStep(int distance)
{
    constexpr int maximum = std::numeric_limits<int>::max();
    return distance > maximum / 2 ? maximum : distance * 2;
}

} // namespace

bool unitIsOrganic(const GameState& state, UnitAt unit)
{
    return unit.kind != EntityKind::Movable ||
        tileTypeIsOrganic(state.movables[unit.index].type);
}

LightPowers lightPowersAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    LightPowers powers;
    if (!std::ranges::any_of(state.movables, [](const auto& unit) {
            if (unit.dead || unit.fallen) return false;
            const auto color = beamColorForTile(unit.type);
            return color == BeamColor::Orange || color == BeamColor::Blue ||
                color == BeamColor::Yellow || color == BeamColor::Red;
        })) {
        return powers;
    }
    for (const BeamCell& lit : traceBeams(puzzle, state).cells) {
        if (lit.cell != cell) continue;
        if (lit.color == BeamColor::Orange) powers.stepDistance = doubledStep(powers.stepDistance);
        else if (lit.color == BeamColor::Blue) ++powers.pushPower;
        else if (lit.color == BeamColor::Yellow) powers.breaksStones = true;
        else if (lit.color == BeamColor::Red) powers.unlocksRedGates = true;
    }
    return powers;
}

LightPowers lightPowersOf(
    const Puzzle& puzzle, const GameState& state, UnitAt unit)
{
    return isLive(state, unit) && unitIsOrganic(state, unit)
        ? lightPowersAt(puzzle, state, unitCell(state, unit)) : LightPowers {};
}

CharacterAbilities heroAbilities(
    const Puzzle& puzzle, const GameState& state, std::size_t playerIndex)
{
    const auto& player = state.players[playerIndex];
    auto abilities = player.abilities(puzzle.character());
    if (player.dead) return abilities;
    const LightPowers light = lightPowersAt(puzzle, state, player.cell);
    if (light.stepDistance > 1) {
        abilities.stepDistance =
            abilities.stepDistance > std::numeric_limits<int>::max() / light.stepDistance
            ? std::numeric_limits<int>::max() : abilities.stepDistance * light.stepDistance;
    }
    if (light.pushPower > 0) {
        if (abilities.pushPower != CharacterAbilities::unlimitedPush) {
            abilities.pushPower += light.pushPower;
        }
        abilities.grant(CharacterAbility::PushEnemy);
    }
    abilities.breaksStones = abilities.breaksStones || light.breaksStones;
    abilities.unlocksRedGates = abilities.unlocksRedGates || light.unlocksRedGates;
    return abilities;
}

int heroStepDistance(
    const Puzzle& puzzle, const GameState& state, std::size_t playerIndex)
{
    return heroAbilities(puzzle, state, playerIndex).stepDistance;
}

int unitStepDistance(
    const Puzzle& puzzle, const GameState& state, UnitAt unit)
{
    return lightPowersOf(puzzle, state, unit).stepDistance;
}

std::optional<HeroMovementTarget> unitTeleportTarget(
    const Puzzle& puzzle, const GameState& state, UnitAt unit, MoveDirection direction)
{
    return isLive(state, unit) && unitIsOrganic(state, unit)
        ? beamTeleportTarget(puzzle, state, unitCell(state, unit), direction) : std::nullopt;
}

std::optional<HeroMovementTarget> beamTeleportTarget(
    const BeamTrace& trace, GridPosition3 from, MoveDirection direction)
{
    const GridPosition travel = directionOffset(direction);
    std::optional<HeroMovementTarget> selected;
    std::size_t selectedDistance = std::numeric_limits<std::size_t>::max();
    for (std::size_t index = 0; index < trace.cells.size(); ++index) {
        const BeamCell& lit = trace.cells[index];
        if (lit.color != BeamColor::Pink || lit.cell != from) continue;
        const GridPosition along = directionOffset(lit.direction);
        const bool forward = along == travel;
        if (!forward && (along.x != -travel.x || along.y != -travel.y)) continue;

        // A mirror or portal ends a straight run, not the connected beam.
        // Runs from one emitter are contiguous and ordered along its path.
        const auto emitter = trace.segments[lit.segment].emitter;
        std::size_t firstRun = lit.segment;
        std::size_t lastRun = lit.segment;
        while (firstRun > 0 && trace.segments[firstRun - 1].emitter == emitter) --firstRun;
        while (lastRun + 1 < trace.segments.size() &&
            trace.segments[lastRun + 1].emitter == emitter) ++lastRun;
        std::size_t firstCell = index;
        std::size_t lastCell = index;
        for (std::size_t endpoint = 0; endpoint < trace.cells.size(); ++endpoint) {
            if (trace.cells[endpoint].segment >= firstRun &&
                trace.cells[endpoint].segment <= lastRun) {
                firstCell = std::min(firstCell, endpoint);
                lastCell = std::max(lastCell, endpoint);
            }
        }

        const BeamSegment& terminal = trace.segments[lastRun];
        HeroMovementTarget candidate { .cell = from, .teleportBeam = BeamColor::Pink };
        std::size_t distance = forward ? lastCell - index : index - firstCell;
        if (forward && terminal.loops) {
            // A cyclic continuation has no endpoint to arrive at.
            distance = std::numeric_limits<std::size_t>::max();
        } else if (forward && terminal.end == BeamEnd::Open) {
            candidate.cell = movementTarget(terminal.to, terminal.direction);
            candidate.lethal = true;
            ++distance;
        } else {
            candidate.cell = trace.cells[forward ? lastCell : firstCell].cell;
        }
        if (!selected || distance < selectedDistance) {
            selected = candidate;
            selectedDistance = distance;
        }
    }
    return selected;
}

std::optional<HeroMovementTarget> beamTeleportTarget(
    const Puzzle& puzzle, const GameState& state,
    GridPosition3 from, MoveDirection direction)
{
    if (!std::ranges::any_of(state.movables, [](const auto& unit) {
            return !unit.dead && !unit.fallen &&
                beamColorForTile(unit.type) == BeamColor::Pink;
        })) {
        return std::nullopt;
    }
    return beamTeleportTarget(traceBeams(puzzle, state), from, direction);
}

HeroMovementTarget heroMovementTarget(
    const Puzzle& puzzle, const GameState& state, std::size_t playerIndex,
    MoveDirection direction)
{
    const auto from = state.players[playerIndex].cell;
    if (const auto endpoint = beamTeleportTarget(puzzle, state, from, direction)) {
        return *endpoint;
    }
    if (const auto portal = puzzle.portalCrossing(from, directionOffset(direction))) {
        return { .cell = portal->exit };
    }
    return { .cell = movementTarget(from, direction,
        heroStepDistance(puzzle, state, playerIndex)) };
}

bool cellIsBeamTerrain(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    if (!puzzle.inBounds(cell)) {
        return false;
    }
    return isBeamTerrain(liveTileAt(puzzle, state, cell));
}

bool beamAdmits(const BeamTrace& trace, GridPosition3 from, GridPosition3 to)
{
    return beamLights(trace, from, BeamColor::Green) &&
        std::ranges::any_of(trace.cells, [&](const BeamCell& lit) {
            return lit.color == BeamColor::Green && lit.terrain && lit.cell == to;
        });
}

bool beamAdmits(
    const Puzzle& puzzle, const GameState& state,
    GridPosition3 from, GridPosition3 to)
{
    return hasLiveBeamEmitter(state) && cellIsBeamTerrain(puzzle, state, to) &&
        beamAdmits(traceBeams(puzzle, state), from, to);
}

bool beamsChanged(
    const Puzzle& puzzle, const GameState& before, const GameState& after)
{
    if (!hasLiveBeamEmitter(before) && !hasLiveBeamEmitter(after)) {
        return false;
    }
    return traceBeams(puzzle, before).cells != traceBeams(puzzle, after).cells;
}

std::vector<UnitAt> unitsLostInTerrain(const Puzzle& puzzle, const GameState& state)
{
    std::vector<UnitAt> lost;
    std::optional<BeamTrace> trace;
    const auto check = [&](EntityKind kind, const auto& units) {
        for (std::size_t index = 0; index < units.size(); ++index) {
            const UnitAt unit { kind, index };
            if (!isLive(units[index]) || !unitIsOrganic(state, unit) ||
                !cellIsBeamTerrain(puzzle, state, units[index].cell)) {
                continue;
            }
            if (!trace) {
                trace = traceBeams(puzzle, state);
            }
            if (!beamLights(*trace, units[index].cell, BeamColor::Green)) {
                lost.push_back(unit);
            }
        }
    };
    check(EntityKind::Player, state.players);
    check(EntityKind::Movable, state.movables);
    check(EntityKind::Enemy, state.enemies);
    return lost;
}

} // namespace sokoban::rules
