#pragma once

#include "engine/Rules.hpp"
#include "engine/StateUnits.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace sokoban::rules {

// Beams of light.
//
// A beam emitter is a pushable unit that casts one beam along its facing,
// along the layer it stands on, or up and down past a vertical mirror, while the puzzle has a gem receiver and every
// one holds a gem (see beamsPowered). Nothing about a beam is stored: like a
// gate's openness it is a function of the board and the state, traced when
// asked for, so pushing an emitter, turning a mirror or sliding a rock across a
// beam changes it in the same step and undo needs no record of it.
//
// What a beam meets decides what it does:
//   - terrain (ground, intact crumbling floors, walls, cliffs, and grates on the
//     way up or down) and organic units (heroes, enemies, crystals, turrets) do
//     not stop it;
//   - a mirror, plain or magic, turns a beam that enters one of its two
//     faces a quarter turn, out through the other, and stops one that hits
//     its back. One face of a vertical mirror looks up or down;
//   - a portal's front carries it to the paired portal, as it carries a
//     turret's fire;
//   - every other unit (rocks, ice, robots, lily pads, other
//     emitters) and every other solid thing (a closed gate, a minecart or its
//     gate, a lectern) stops it. Elevator plates sit below the ray, and stop one that comes from
//     above or below.
//
// Every organic unit in a beam has that color's power: a hero, an enemy, a
// crystal or a turret, whether it takes the step itself or something moves it.
// Green: it goes into terrain the same beam passes through, and stays inside it
// for as long as a green beam lights that cell (see beamAdmits and
// unitsLostInTerrain).
// Orange: each beam lighting it doubles how far it goes (see unitStepDistance).
// Pink: a move along the light goes to the connected beam's endpoint, following
// every mirror and portal turn. An open end sends the unit into the void.
// These three act on every way of moving: walks, pushes, slides, belts, falls
// and what a lift or a piston raises. A fall is lit by whatever lights the cell
// it is in, whichever way that light goes.
// The other colors act on a direct attempt: a hero's walk, or a push, a pull or
// a pulse that moves the unit. Slides, belts and falls do not use them.
// Blue: each beam lighting it adds one to the units it can push ahead of it.
// Yellow: a rock or crystal that it fails to push breaks.
// Red: an attempt to enter a closed red gate unlocks it in place, and so does
// standing on top of one.

// Which way light goes: a side of the board, or straight up or down.
struct LightDirection {
    GridPosition3 offset { 0, -1, 0 };

    LightDirection() = default;
    LightDirection(MoveDirection direction)
    {
        const GridPosition side = directionOffset(direction);
        offset = { side.x, side.y, 0 };
    }
    explicit LightDirection(GridPosition3 toNextCell)
        : offset(toNextCell)
    {
    }

    [[nodiscard]] bool vertical() const { return offset.z != 0; }
    [[nodiscard]] GridPosition3 back() const { return { -offset.x, -offset.y, -offset.z }; }

    bool operator==(const LightDirection&) const = default;
};

// Where a line that goes `direction` into the mirror in `cell` goes on, or
// nothing when it meets the back of one or there is none. Light, a turret's
// fire and the Witch's sight all turn like this.
[[nodiscard]] std::optional<LightDirection> turnedByMirror(const Puzzle& puzzle,
    const GameState& state, GridPosition3 cell, LightDirection direction);
// The same for a tile, which need not be a mirror.
[[nodiscard]] std::optional<LightDirection> turnedByMirror(
    TileType tile, LightDirection direction);

// What ends one straight run of a beam.
enum class BeamEnd : uint8_t {
    // Left the board with nothing in its way.
    Open,
    // Turned by a mirror. The next segment starts at the mirror's cell.
    Mirror,
    // Entered a portal. The next segment starts at the exit portal's edge.
    Portal,
    // Stopped at the near face of whatever stands in `to`.
    Blocked,
};

// One straight run. Endpoints are as in MirrorBeamSegment, but a run can also end
// on the top or bottom of a cell: a cell and an edge offset, the point being the cell's centre moved half a tile along
// the offset. A run starts on an emitter's front face, at a mirror's centre
// or on a portal's edge.
struct BeamSegment {
    BeamColor color = BeamColor::Green;
    // Index in GameState::movables of the emitter this beam comes from.
    std::size_t emitter = 0;
    LightDirection direction;
    GridPosition3 from {};
    GridPosition3 fromEdge {};
    GridPosition3 to {};
    GridPosition3 toEdge {};
    BeamEnd end = BeamEnd::Open;
    // Index of the mirror that turned the beam or of the unit that stopped
    // it. Empty when the board's own geometry stopped it.
    std::optional<std::size_t> endMovable;
    // The path of an unbroken beam closes on itself through mirrors or
    // portals. The trace stops where it would start to repeat.
    bool loops = false;

    bool operator==(const BeamSegment&) const = default;
};

struct BeamCell {
    GridPosition3 cell {};
    BeamColor color = BeamColor::Green;
    LightDirection direction;
    // Index in BeamTrace::segments of the run that lights this cell.
    std::size_t segment = 0;
    // Solid terrain the beam passes through.
    bool terrain = false;

    bool operator==(const BeamCell&) const = default;
};

struct BeamTrace {
    // In emitter order, each beam's segments in the order light travels.
    std::vector<BeamSegment> segments;
    // Every cell a beam lights, in the same order. Emitter, mirror and
    // blocking cells are not lit; a cell two beams cross is listed twice.
    std::vector<BeamCell> cells;

    [[nodiscard]] bool empty() const { return segments.empty(); }
    bool operator==(const BeamTrace&) const = default;
};

[[nodiscard]] std::optional<MoveDirection> beamEmitterDirectionForTile(TileType tile);
// The direction a live emitter casts: its authored direction turned by the
// quarter turns rotators, carriers and portals have applied. Empty for
// anything that is not an emitter.
// Nothing for a lamp that shines straight up.
[[nodiscard]] std::optional<MoveDirection> beamEmitterDirection(
    const GameState::Movable& movable);
// Whether any live emitter exists. Receiver power is checked by traceBeams;
// a sunken emitter is dark regardless of receiver occupancy.
[[nodiscard]] bool hasLiveBeamEmitter(const GameState& state);
[[nodiscard]] bool hasLiveBeamEmitter(const GameState& state, BeamColor color);

[[nodiscard]] BeamTrace traceBeams(const Puzzle& puzzle, const GameState& state);
// Into a trace the caller keeps, for one that traces every frame.
void traceBeams(const Puzzle& puzzle, const GameState& state, BeamTrace& trace);

[[nodiscard]] bool beamLights(
    const BeamTrace& trace, GridPosition3 cell, BeamColor color);

// Red-tinted regular gates accept Red power. Linked colors can be shaded;
// enemy gates keep their own condition regardless of their authored color.
[[nodiscard]] bool redBeamCanUnlockGate(const Puzzle::Gate& gate);

// The requested direction selects forward or backward on the local run.
// Forward follows this emitter's entire path through mirrors and portals to
// its final lit tile, or to the first off-board tile for an open end. Backward
// follows the path back to its first lit tile. A cyclic forward path blocks.
// Perpendicular movement is not redirected; crossing another beam never
// switches paths. Multiple aligned paths choose the endpoint nearest along
// the recorded light path, rather than by straight-line distance.
//
// A run that leaves the board going up or down through terrain ends at that
// terrain instead of in the open: at the lowest floor, or the highest ceiling,
// that it goes through. A unit arrives standing on it.
[[nodiscard]] std::optional<HeroMovementTarget> beamTeleportTarget(
    const BeamTrace& trace, GridPosition3 from, LightDirection direction);
[[nodiscard]] std::optional<HeroMovementTarget> beamTeleportTarget(
    const Puzzle& puzzle, const GameState& state,
    GridPosition3 from, MoveDirection direction);

// Solid terrain as beams and their powers see it includes intact crumbling
// floors, ground, walls and cliffs. The cell of a grate is open. Moving platforms, gates and furniture
// are separate mechanisms.
[[nodiscard]] bool cellIsBeamTerrain(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);

// The green power. An organic unit at `from` may go into the terrain at `to`
// when a green beam lights both cells.
[[nodiscard]] bool beamAdmits(
    const BeamTrace& trace, GridPosition3 from, GridPosition3 to);
// The same question without a trace in hand: traces only when the board has
// an emitter and `to` is terrain.
[[nodiscard]] bool beamAdmits(
    const Puzzle& puzzle, const GameState& state,
    GridPosition3 from, GridPosition3 to);

// How many layers a unit at `cell` falls at a time, or goes up for each layer
// that something lifts it: one, doubled by each orange beam that lights it.
[[nodiscard]] int orangeStepDistance(const BeamTrace& trace, GridPosition3 cell);
// The live organic units that green light, there and below them, lets fall into
// the terrain they stand on.
[[nodiscard]] std::vector<UnitAt> unitsSinkingInLight(
    const Puzzle& puzzle, const GameState& state);

// What beams act on: every hero and enemy, and the movables that are organic.
[[nodiscard]] bool unitIsOrganic(const GameState& state, UnitAt unit);

// The powers of the beams that light one cell, on top of whatever the unit
// there can do by itself.
struct LightPowers {
    int stepDistance = 1;
    int pushPower = 0;
    bool breaksStones = false;
    bool unlocksRedGates = false;

    bool operator==(const LightPowers&) const = default;
};
[[nodiscard]] LightPowers lightPowersAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);
// The same for a unit, which has none unless it is live and organic.
[[nodiscard]] LightPowers lightPowersOf(
    const Puzzle& puzzle, const GameState& state, UnitAt unit);

// How far a unit goes when something moves it: one tile, or twice as far for
// each orange beam lighting it if it is organic. Sampled at its own cell.
[[nodiscard]] int unitStepDistance(
    const Puzzle& puzzle, const GameState& state, UnitAt unit);
// Where pink light takes a unit that something moves, if it is organic and the
// move runs along the beam.
[[nodiscard]] std::optional<HeroMovementTarget> unitTeleportTarget(
    const Puzzle& puzzle, const GameState& state, UnitAt unit, MoveDirection direction);

// Whether two boards differ in what their beams light. A beam reaches as far
// as a pressure plate's signal does: moving one thing across it changes what
// a unit may go through, and whether one lives, anywhere along its path.
// Actions that change a beam are therefore held exclusive, like actions that
// change a plate (see ActionReservations::pressurePlateActivityChanged).
[[nodiscard]] bool beamsChanged(
    const Puzzle& puzzle, const GameState& before, const GameState& after);

// Organic units alive inside terrain that no green beam lights any more. The
// rules kill them where they stand, as a closing gate kills what is in its
// cell.
[[nodiscard]] std::vector<UnitAt> unitsLostInTerrain(
    const Puzzle& puzzle, const GameState& state);

} // namespace sokoban::rules
