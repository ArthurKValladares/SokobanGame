#pragma once

#include "engine/Rules.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace sokoban::rules {

// Beams of light.
//
// A beam emitter is a pushable unit that casts one beam along its facing,
// along the layer it stands on while every gem receiver holds a gem. Puzzles
// without receivers keep their beams on. Nothing about a beam is stored: like a gate's
// openness it is a function of the board and the state, traced when asked
// for, so pushing an emitter, turning a mirror or sliding a rock across a
// beam changes it in the same step and undo needs no record of it.
//
// What a beam meets decides what it does:
//   - terrain (ground, intact crumbling floors, walls, cliffs) and organic
//     units (heroes, enemies, crystals, turrets) do not stop it;
//   - a mirror, plain or magic, turns a beam that enters one of its two
//     faces a quarter turn, out through the other, and stops one that hits
//     its back;
//   - a portal's front carries it to the paired portal, as it carries a
//     turret's fire;
//   - every other unit (rocks, ice, robots, lily pads, other
//     emitters) and every other solid thing (a closed gate, a minecart or its
//     gate, a lectern) stops it. Elevator plates sit below the ray.
//
// A hero standing in a beam has that color's power. Green: the hero may walk
// into terrain the same beam passes through, and stand inside it for as long
// as a green beam lights that cell (see beamAdmitsHero and heroesLostInTerrain).
// Orange: each beam lighting the hero doubles its ordinary step distance.
// Blue: each beam lighting the hero adds one to its pushing power.
// Yellow: failed ordinary pushes break the directly targeted rock or crystal.
// Red: attempting to walk into a closed red gate unlocks it in place.
// Pink: walking along the light attempts the connected beam's endpoint,
// following every mirror and portal turn. An open end sends the hero into the void.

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

// One straight run. Endpoints use MirrorBeamSegment's convention: a cell and
// an edge offset, the point being the cell's centre moved half a tile along
// the offset. A run starts on an emitter's front face, at a mirror's centre
// or on a portal's edge.
struct BeamSegment {
    BeamColor color = BeamColor::Green;
    // Index in GameState::movables of the emitter this beam comes from.
    std::size_t emitter = 0;
    MoveDirection direction = MoveDirection::Up;
    GridPosition3 from {};
    GridPosition fromEdge {};
    GridPosition3 to {};
    GridPosition toEdge {};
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
    MoveDirection direction = MoveDirection::Up;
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
[[nodiscard]] std::optional<MoveDirection> beamEmitterDirection(
    const GameState::Movable& movable);
// Whether any live emitter exists. Receiver power is checked by traceBeams;
// a sunken emitter is dark regardless of receiver occupancy.
[[nodiscard]] bool hasLiveBeamEmitter(const GameState& state);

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
[[nodiscard]] std::optional<HeroMovementTarget> beamTeleportTarget(
    const BeamTrace& trace, GridPosition3 from, MoveDirection direction);
[[nodiscard]] std::optional<HeroMovementTarget> beamTeleportTarget(
    const Puzzle& puzzle, const GameState& state,
    GridPosition3 from, MoveDirection direction);

// Solid terrain as beams and their powers see it includes intact crumbling
// floors, ground, walls and cliffs. Moving platforms, gates and furniture
// are separate mechanisms.
[[nodiscard]] bool cellIsBeamTerrain(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);

// The green power. A hero standing at `from` may step into the terrain at
// `to` when a green beam lights both cells.
[[nodiscard]] bool beamAdmitsHero(
    const BeamTrace& trace, GridPosition3 from, GridPosition3 to);
// The same question without a trace in hand: traces only when the board has
// an emitter and `to` is terrain.
[[nodiscard]] bool beamAdmitsHero(
    const Puzzle& puzzle, const GameState& state,
    GridPosition3 from, GridPosition3 to);

// Whether two boards differ in what their beams light. A beam reaches as far
// as a pressure plate's signal does: moving one thing across it changes what
// a hero may walk through, and whether one lives, anywhere along its path.
// Actions that change a beam are therefore held exclusive, like actions that
// change a plate (see ActionReservations::pressurePlateActivityChanged).
[[nodiscard]] bool beamsChanged(
    const Puzzle& puzzle, const GameState& before, const GameState& after);

// Players alive inside terrain that no green beam lights any more. The rules
// kill them where they stand, as a closing gate kills what is in its cell.
[[nodiscard]] std::vector<std::size_t> heroesLostInTerrain(
    const Puzzle& puzzle, const GameState& state);

} // namespace sokoban::rules
