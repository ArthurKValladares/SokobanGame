#pragma warning(disable:4996) // EXPERIMENT
#include "engine/Beams.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <limits>
#include <span>

namespace sokoban::rules {
namespace {

enum class Meeting : uint8_t { Lit, LitTerrain, Turned, Stopped };

bool isBeamTerrain(TileType tile)
{
    return tileTypeIsGround(tile) || tileTypeIsWall(tile) || tile == TileType::CrumblingFloor;
}

struct MeetingResult {
    Meeting meeting = Meeting::Lit;
    std::optional<std::size_t> movable;
    LightDirection turned {};
};

MeetingResult meet(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell,
    LightDirection direction)
{
    const GameState::Movable* unit = movableAt(state, cell);
    // A mirror that sank still turns the light that shines through the water.
    if (unit == nullptr && puzzle.inBounds(cell) && tileTypeIsWater(puzzle.tileAt(cell))) {
        const GameState::Movable* sunk = fallenMovableAt(state, { cell.x, cell.y, cell.z + 1 });
        if (sunk != nullptr && tileTypeIsMirror(sunk->type)) unit = sunk;
    }
    const std::optional<std::size_t> index = unit != nullptr
        ? std::optional(static_cast<std::size_t>(unit - state.movables.data()))
        : std::nullopt;
    if (unit != nullptr && tileTypeIsMirror(unit->type)) {
        const auto turned = turnedByMirror(rotateTileType(unit->type, unit->quarterTurns), direction);
        return turned ? MeetingResult { Meeting::Turned, index, *turned }
                      : MeetingResult { Meeting::Stopped, index };
    }
    if (unit != nullptr && !tileTypeIsOrganic(unit->type)) {
        return { Meeting::Stopped, index };
    }
    if (!puzzle.inBounds(cell)) {
        // The open plane above the highest layer.
        return {};
    }
    const TileType tile = liveTileAt(puzzle, state, cell);
    if (isBeamTerrain(tile) || (direction.vertical() && puzzle.hasGrate(cell))) {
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
    BeamColor color, LightDirection direction, BeamTrace& trace)
{
    GridPosition3 cell = state.movables[emitter].cell;
    BeamSegment segment {
        .color = color,
        .emitter = emitter,
        .direction = direction,
        .from = cell,
        .fromEdge = direction.offset,
    };
    // Only a mirror or a portal can bring a beam back onto its own path, so
    // where each run after the first started is enough to find a loop.
    const std::size_t firstRun = trace.segments.size();
    const auto finish = [&](GridPosition3 to, GridPosition3 toEdge, BeamEnd end,
                            std::optional<std::size_t> movable = std::nullopt) {
        segment.to = to;
        segment.toEdge = toEdge;
        segment.end = end;
        segment.endMovable = movable;
        trace.segments.push_back(segment);
    };
    // Starts the next run. False when the beam has been here, going this way.
    const auto begin = [&](GridPosition3 from, GridPosition3 fromEdge) {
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
        const GridPosition3 travel = direction.offset;
        // Portals stand on the sides of a cell.
        if (const auto crossing = direction.vertical()
                ? std::nullopt : puzzle.portalCrossing(cell, xy(travel))) {
            finish(cell, travel, BeamEnd::Portal);
            cell = crossing->exit;
            direction = LightDirection({ crossing->direction.x, crossing->direction.y, 0 });
            if (!begin(cell, direction.back())) {
                return;
            }
        } else {
            const GridPosition3 next = cell + travel;
            if (!puzzle.inStandingBounds(next)) {
                finish(cell, travel, BeamEnd::Open);
                return;
            }
            if (platformClosesWay(puzzle, state, cell, travel)) {
                finish(cell, travel, BeamEnd::Blocked);
                return;
            }
            cell = next;
        }
        // No emitter is in its own light, also not one that light goes through.
        const MeetingResult result = cell == state.movables[emitter].cell
            ? MeetingResult { Meeting::Stopped, emitter } : meet(puzzle, state, cell, direction);
        // A mirror in crystal is in the light that ends at its back, not in the light it turns.
        const bool litMirror = result.meeting == Meeting::Stopped && result.movable &&
            crystalMagicMirrorTiles.contains(state.movables[*result.movable].type);
        if (litMirror || result.meeting == Meeting::Lit || result.meeting == Meeting::LitTerrain) {
            trace.cells.push_back({
                .cell = cell,
                .color = color,
                .direction = direction,
                // The run still being followed is the next one finished.
                .segment = trace.segments.size(),
                .terrain = result.meeting == Meeting::LitTerrain ||
                    (litMirror && cellIsBeamTerrain(puzzle, state, cell)),
            });
        }
        switch (result.meeting) {
        case Meeting::Lit:
        case Meeting::LitTerrain:
            break;
        case Meeting::Turned:
            finish(cell, {}, BeamEnd::Mirror, result.movable);
            direction = result.turned;
            if (!begin(cell, {})) {
                return;
            }
            break;
        case Meeting::Stopped:
            finish(cell, direction.back(), BeamEnd::Blocked, result.movable);
            return;
        }
    }
}

} // namespace

std::optional<LightDirection> turnedByMirror(const Puzzle& puzzle, const GameState& state,
    GridPosition3 cell, LightDirection direction)
{
    // A mirror is asked for through the rules, which also know the turns of
    // mirrors that older puzzles kept in the static grid.
    return turnedByMirror(
        mirrorTileAt(puzzle, state, cell).value_or(TileType::Air), direction);
}

std::optional<LightDirection> turnedByMirror(TileType tile, LightDirection direction)
{
    const auto faces = mirrorFaces(tile);
    if (!faces) return std::nullopt;
    const GridPosition3 arrival = direction.back();
    if (arrival == faces->first) return LightDirection(faces->second);
    if (arrival == faces->second) return LightDirection(faces->first);
    return std::nullopt;
}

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

bool hasLiveBeamEmitter(const GameState& state, BeamColor color)
{
    return std::ranges::any_of(state.movables, [&](const GameState::Movable& movable) {
        return beamColorForTile(movable.type) == color && isLive(movable);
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
        const auto color = beamColorForTile(movable.type);
        if (!color || movable.dead || movable.fallen) {
            continue;
        }
        const auto direction = beamEmitterDirection(movable);
        traceEmitter(puzzle, state, index, *color,
            direction ? LightDirection(*direction) : LightDirection(GridPosition3 { 0, 0, beamEmitterVertical(movable.type) }), trace);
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

namespace {

// Where a fall down a run that leaves the board ends when the run goes through
// terrain on the way: the lit cell on top of the last terrain. Terrain
// without one, such as the shelf under a mirror that looks down, is no end.
std::optional<std::size_t> lastFloorOf(
    const BeamTrace& trace, std::size_t run, std::size_t lastCell)
{
    const BeamSegment& terminal = trace.segments[run];
    if (terminal.direction.offset.z >= 0 || terminal.end != BeamEnd::Open) return std::nullopt;
    const auto inRun = [&](std::size_t cell) {
        return cell < trace.cells.size() && trace.cells[cell].segment == run;
    };
    std::size_t last = lastCell;
    while (inRun(last) && !trace.cells[last].terrain) --last;
    if (!inRun(last)) return std::nullopt;
    std::size_t top = last;
    while (inRun(top) && trace.cells[top].terrain) --top;
    return inRun(top) ? std::optional(top) : std::nullopt;
}

} // namespace

std::optional<HeroMovementTarget> beamTeleportTarget(
    const BeamTrace& trace, GridPosition3 from, LightDirection direction)
{
    std::optional<HeroMovementTarget> selected;
    std::size_t selectedDistance = std::numeric_limits<std::size_t>::max();
    for (std::size_t index = 0; index < trace.cells.size(); ++index) {
        const BeamCell& lit = trace.cells[index];
        if (lit.color != BeamColor::Pink || lit.cell != from) continue;
        const bool forward = lit.direction == direction;
        if (!forward && lit.direction.offset != direction.back()) continue;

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
        // The back of a mirror in crystal is lit, but nobody else arrives there.
        if (terminal.end == BeamEnd::Blocked && terminal.endMovable && index < lastCell &&
            trace.cells[lastCell].cell == terminal.to) --lastCell;
        HeroMovementTarget candidate { .cell = from, .teleportBeam = BeamColor::Pink };
        std::size_t distance = forward ? lastCell - index : index - firstCell;
        if (forward && terminal.loops) {
            // A cyclic continuation has no endpoint to arrive at.
            distance = std::numeric_limits<std::size_t>::max();
        } else if (const auto end = forward && !std::getenv("SOK_X1") && direction.offset.z < 0
                ? lastFloorOf(trace, lastRun, lastCell) : std::nullopt) {
            candidate.cell = trace.cells[*end].cell;
            distance = *end > index ? *end - index : 0;
        } else if (forward && terminal.end == BeamEnd::Open) {
            candidate.cell = terminal.to + terminal.direction.offset;
            candidate.lethal = true;
            ++distance;
        } else {
            candidate.cell = trace.cells[forward ? lastCell : firstCell].cell;
            // The way back ends beside the emitter, also when a mirror stands there
            // and is in the way.
            for (std::size_t run = firstRun; !forward && run < trace.cells[firstCell].segment; ++run) {
                if (trace.segments[run].end != BeamEnd::Mirror) continue;
                candidate.cell = trace.segments[run].to;
                ++distance;
                break;
            }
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
    if (!hasLiveBeamEmitter(state, BeamColor::Pink)) return std::nullopt;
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
            if (lit.color != BeamColor::Green) return false;
            // What stops the light, a mirror in crystal, takes the light along.
            const BeamSegment& run = trace.segments[lit.segment];
            const bool ahead = lit.cell == from && run.end == BeamEnd::Blocked &&
                run.endMovable && run.to == from && from + lit.direction.offset == to;
            return ahead || (lit.terrain && lit.cell == to);
        });
}

bool beamAdmits(
    const Puzzle& puzzle, const GameState& state,
    GridPosition3 from, GridPosition3 to)
{
    return hasLiveBeamEmitter(state) && cellIsBeamTerrain(puzzle, state, to) &&
        beamAdmits(traceBeams(puzzle, state), from, to);
}

int orangeStepDistance(const BeamTrace& trace, GridPosition3 cell)
{
    int distance = 1;
    for (const BeamCell& lit : trace.cells) {
        if (lit.color == BeamColor::Orange && lit.cell == cell) distance = doubledStep(distance);
    }
    return distance;
}

std::vector<UnitAt> unitsSinkingInLight(const Puzzle& puzzle, const GameState& state)
{
    std::vector<UnitAt> sinking;
    if (!hasLiveBeamEmitter(state, BeamColor::Green)) return sinking;
    const BeamTrace trace = traceBeams(puzzle, state);
    const auto check = [&](EntityKind kind, const auto& units) {
        for (std::size_t index = 0; index < units.size(); ++index) {
            const UnitAt unit { kind, index };
            const GridPosition3 cell = units[index].cell;
            const GridPosition3 below { cell.x, cell.y, cell.z - 1 };
            // The lowest floor holds: there is nothing under it to fall to.
            if (isLive(units[index]) && unitIsOrganic(state, unit) && below.z > 0 &&
                !liveUnitAt(state, below) && beamAdmits(trace, cell, below)) {
                sinking.push_back(unit);
            }
        }
    };
    check(EntityKind::Player, state.players);
    check(EntityKind::Movable, state.movables);
    check(EntityKind::Enemy, state.enemies);
    return sinking;
}

bool beamsChanged(
    const Puzzle& puzzle, const GameState& before, const GameState& after)
{
    if (!hasLiveBeamEmitter(before) && !hasLiveBeamEmitter(after)) {
        return false;
    }
    return traceBeams(puzzle, before).cells != traceBeams(puzzle, after).cells;
}

std::vector<UnitAt> unitsStuckInTerrain(const Puzzle& puzzle, const GameState& state)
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
