// Headless tests for beams of light: how the rules trace one, what it does
// to the heroes standing in it, and how an emitter is kept in a screen file.

#include "TestHarness.hpp"

#include "engine/Beams.hpp"
#include "engine/Level.hpp"
#include "engine/Rules.hpp"
#include "engine/Solution.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace sokoban;

using Layers = std::vector<std::vector<std::string>>;

constexpr std::array directions {
    MoveDirection::Up, MoveDirection::Right, MoveDirection::Down, MoveDirection::Left,
};

GridPosition3 cell(int x, int y, int z = 1)
{
    return { x, y, z };
}

// Emitters have no printable symbol, so a test writes its board with a space
// where one goes and puts it there by name.
void place(Layers& layers, GridPosition3 at, TileType tile)
{
    layers[static_cast<std::size_t>(at.z)][static_cast<std::size_t>(at.y)]
        [static_cast<std::size_t>(at.x)] = tileTypeToChar(tile);
}

TileType emitter(MoveDirection direction, BeamColor color = BeamColor::Green)
{
    const auto found = std::ranges::find(directions, direction);
    return beamEmitterTile(color,
        static_cast<uint32_t>(found - directions.begin()));
}

Level makeLevel(const Layers& layers, CharacterType character = CharacterType::Rogue)
{
    return Level::loadFromDefinition(
        { .layers = layers, .character = character }, "beam test");
}

std::vector<GridPosition3> litCells(const rules::BeamTrace& trace)
{
    std::vector<GridPosition3> cells;
    for (const rules::BeamCell& lit : trace.cells) {
        cells.push_back(lit.cell);
    }
    return cells;
}

std::size_t movableAt(const GameState& state, GridPosition3 at)
{
    for (std::size_t index = 0; index < state.movables.size(); ++index) {
        if (state.movables[index].cell == at) return index;
    }
    return state.movables.size();
}

void testEmittersAreDirectionalPushableMachines()
{
    TEST("emittersAreDirectionalPushableMachines");
    for (const BeamColor color : { BeamColor::Green, BeamColor::Orange }) {
        for (std::size_t turns = 0; turns < directions.size(); ++turns) {
            const TileType tile = beamEmitterTile(color, static_cast<uint32_t>(turns));
            CHECK(tileTypeIsBeamEmitter(tile));
            CHECK(beamColorForTile(tile) == color);
            CHECK(beamEmitterOrientationQuarterTurns(tile) == turns);
            CHECK(rules::beamEmitterDirectionForTile(tile) == directions[turns]);
            CHECK(tileTypeIsMovableObject(tile));
            CHECK(tileTypeOccupiesLevelCell(tile));
            CHECK(tileTypeCanStandOnPlate(tile));
            CHECK(!tileTypeIsOrganic(tile));
            CHECK(rotateTileType(tile, 1) ==
                beamEmitterTile(color, static_cast<uint32_t>(turns + 1)));
            // Rotators, carriers and portals turn the unit, and its beam with it.
            for (int turned = 0; turned < 4; ++turned) {
                const GameState::Movable unit {
                    .type = tile, .quarterTurns = static_cast<uint8_t>(turned) };
                CHECK(rules::beamEmitterDirection(unit) ==
                    rules::rotateDirection(directions[turns], turned));
            }
        }
    }
    CHECK(!tileTypeIsBeamEmitter(TileType::TurretNorth));
    CHECK(!rules::beamEmitterDirectionForTile(TileType::TurretNorth));
    CHECK(!rules::beamEmitterDirection({ .type = TileType::Rock }));
    CHECK(beamColorFromName("green") == BeamColor::Green);
    CHECK(beamColorFromName("orange") == BeamColor::Orange);
    CHECK(!beamColorFromName("purple"));
    CHECK(beamColorName(BeamColor::Green) == "green");
    CHECK(beamColorName(BeamColor::Orange) == "orange");
}

void testABeamRunsToTheEdgeOfTheBoard()
{
    TEST("aBeamRunsToTheEdgeOfTheBoard");
    for (const MoveDirection direction : directions) {
        Layers layers {
            { ".....", ".....", ".....", ".....", "....." },
            { "Q    ", "     ", "     ", "     ", "     " },
        };
        place(layers, cell(2, 2), emitter(direction));
        const Level level = makeLevel(layers);
        const GameState state = rules::initialState(level);
        CHECK(rules::hasLiveBeamEmitter(state));
        const rules::BeamTrace trace = rules::traceBeams(level, state);
        CHECK(trace.segments.size() == 1);
        if (trace.segments.size() != 1) continue;
        const rules::BeamSegment& run = trace.segments[0];
        const GridPosition offset = rules::directionOffset(direction);
        CHECK(run.color == BeamColor::Green);
        CHECK(run.emitter == 0);
        CHECK(run.direction == direction);
        CHECK(run.from == cell(2, 2));
        CHECK(run.fromEdge == offset);
        CHECK(run.to == cell(2 + 2 * offset.x, 2 + 2 * offset.y));
        CHECK(run.toEdge == offset);
        CHECK(run.end == rules::BeamEnd::Open);
        CHECK(!run.endMovable);
        CHECK(!run.loops);
        // The emitter's own cell is not lit; the two beyond it are.
        CHECK(trace.cells.size() == 2);
        CHECK(!rules::beamLights(trace, cell(2, 2), BeamColor::Green));
        CHECK(rules::beamLights(trace, cell(2 + offset.x, 2 + offset.y), BeamColor::Green));
        CHECK(rules::beamLights(trace, cell(2 + 2 * offset.x, 2 + 2 * offset.y), BeamColor::Green));
    }

    // A board with no emitter has no beam, and a sunken emitter is dark.
    const Level bare = makeLevel({ { "..." }, { "C R" } });
    CHECK(!rules::hasLiveBeamEmitter(rules::initialState(bare)));
    CHECK(rules::traceBeams(bare, rules::initialState(bare)).empty());
    Layers layers { { "..." }, { "  Q" } };
    place(layers, cell(0, 0), emitter(MoveDirection::Right));
    const Level level = makeLevel(layers);
    GameState state = rules::initialState(level);
    state.movables[0].fallen = true;
    CHECK(!rules::hasLiveBeamEmitter(state));
    CHECK(rules::traceBeams(level, state).empty());
}

void testABeamPassesTerrainAndEverythingOrganic()
{
    TEST("aBeamPassesTerrainAndEverythingOrganic");
    // Emitter, a wall, a hero, a crystal, an enemy, a cliff, ground on the
    // beam's own layer, and the open edge.
    Layers layers { { "........." }, { " #C N    " } };
    place(layers, cell(0, 0), emitter(MoveDirection::Right));
    place(layers, cell(3, 0), TileType::Crystal);
    place(layers, cell(5, 0), TileType::CliffWall);
    place(layers, cell(6, 0), TileType::Ground);
    const Level level = makeLevel(layers);
    const GameState state = rules::initialState(level);
    const rules::BeamTrace trace = rules::traceBeams(level, state);
    CHECK(trace.segments.size() == 1);
    CHECK(trace.segments[0].end == rules::BeamEnd::Open);
    CHECK(trace.segments[0].to == cell(8, 0));
    CHECK(trace.cells.size() == 8);
    for (int x = 1; x <= 8; ++x) {
        CHECK(rules::beamLights(trace, cell(x, 0), BeamColor::Green));
    }
    // Only the solid cells count as terrain a hero could be carried through.
    for (const rules::BeamCell& lit : trace.cells) {
        const bool solid = lit.cell.x == 1 || lit.cell.x == 5 || lit.cell.x == 6;
        CHECK(lit.terrain == solid);
        CHECK(lit.segment == 0);
        CHECK(rules::cellIsBeamTerrain(level, state, lit.cell) == solid);
    }
    // Other layers are untouched.
    CHECK(!rules::beamLights(trace, cell(1, 0, 0), BeamColor::Green));
}

void testABeamStopsAtEverythingElse()
{
    TEST("aBeamStopsAtEverythingElse");
    // Every unit that is neither a mirror nor organic stops a beam at its
    // near face, and nothing behind it is lit.
    for (const TileTypeDefinition& definition : tileTypeDefinitions()) {
        const TileType blocker = definition.type;
        if (!tileTypeIsMovableObject(blocker) || tileTypeIsMirror(blocker) ||
            tileTypeIsOrganic(blocker) || blocker == TileType::LilyPad) {
            continue;
        }
        Layers layers { { "......" }, { "     Q" } };
        place(layers, cell(0, 0), emitter(MoveDirection::Right));
        place(layers, cell(3, 0), blocker);
        const Level level = makeLevel(layers);
        const GameState state = rules::initialState(level);
        const rules::BeamTrace trace = rules::traceBeams(level, state);
        // Another emitter adds a beam of its own; the first is what is asked.
        CHECK(!trace.segments.empty());
        if (trace.segments.empty()) continue;
        const rules::BeamSegment& run = trace.segments[0];
        CHECK(run.end == rules::BeamEnd::Blocked);
        CHECK(run.to == cell(3, 0));
        CHECK(run.toEdge == (GridPosition { -1, 0 }));
        CHECK(run.endMovable == movableAt(state, cell(3, 0)));
        CHECK(rules::beamLights(trace, cell(1, 0), BeamColor::Green));
        CHECK(rules::beamLights(trace, cell(2, 0), BeamColor::Green));
        CHECK(!rules::beamLights(trace, cell(3, 0), BeamColor::Green));
        if (!tileTypeIsBeamEmitter(blocker)) {
            CHECK(!rules::beamLights(trace, cell(4, 0), BeamColor::Green));
        }
    }

    // A gate stops it while closed and lets it by while open; a lectern
    // always stops it. Neither is a unit, so no movable is named.
    Layers gated { { "......" }, { " Q G P" } };
    place(gated, cell(0, 0), emitter(MoveDirection::Right));
    const Level gate = Level::loadFromDefinition({
        .layers = gated,
        .gates = { Level::Gate { .cell = cell(3, 0), .pressurePlates = { cell(5, 0) } } },
        .character = CharacterType::Rogue,
    }, "gated beam");
    GameState state = rules::initialState(gate);
    rules::BeamTrace trace = rules::traceBeams(gate, state);
    CHECK(trace.segments.size() == 1);
    CHECK(trace.segments[0].end == rules::BeamEnd::Blocked);
    CHECK(trace.segments[0].to == cell(3, 0));
    CHECK(!trace.segments[0].endMovable);
    CHECK(trace.cells.size() == 2);
    state.players.push_back({ .id = 99, .cell = cell(5, 0), .controller = 99 });
    CHECK(rules::isGateOpen(gate, state, gate.gates()[0]));
    trace = rules::traceBeams(gate, state);
    CHECK(trace.segments[0].end == rules::BeamEnd::Open);
    CHECK(trace.cells.size() == 5);
    CHECK(!trace.cells[2].terrain);

    Layers furnished { { "....." }, { "   TQ" } };
    place(furnished, cell(0, 0), emitter(MoveDirection::Right));
    const Level lectern = makeLevel(furnished);
    trace = rules::traceBeams(lectern, rules::initialState(lectern));
    CHECK(trace.segments[0].end == rules::BeamEnd::Blocked);
    CHECK(trace.segments[0].to == cell(3, 0));
    CHECK(!trace.segments[0].endMovable);
}

void testMirrorsTurnABeamAtAFaceAndStopItAtTheirBack()
{
    TEST("mirrorsTurnABeamAtAFaceAndStopItAtTheirBack");
    // Both kinds of mirror: light makes no difference between them.
    for (const TileType mirror : { TileType::MagicMirrorNorthWest, TileType::MagicMirrorNorthEast,
             TileType::MagicMirrorSouthWest, TileType::MagicMirrorSouthEast,
             TileType::PlainMirrorNorthWest, TileType::PlainMirrorNorthEast,
             TileType::PlainMirrorSouthWest, TileType::PlainMirrorSouthEast }) {
        const rules::MirrorFaces faces = *rules::mirrorFaces(mirror);
        for (const MoveDirection direction : directions) {
            // The emitter stands two cells from the mirror, facing it.
            const GridPosition travel = rules::directionOffset(direction);
            Layers layers {
                { ".....", ".....", ".....", ".....", "....." },
                { "Q    ", "     ", "     ", "     ", "     " },
            };
            place(layers, cell(2, 2), mirror);
            place(layers, cell(2 - 2 * travel.x, 2 - 2 * travel.y), emitter(direction));
            const Level level = makeLevel(layers);
            const GameState state = rules::initialState(level);
            const rules::BeamTrace trace = rules::traceBeams(level, state);
            const GridPosition arrival { -travel.x, -travel.y };
            const bool turned = arrival == faces.first || arrival == faces.second;
            CHECK(trace.segments.size() == (turned ? 2U : 1U));
            const rules::BeamSegment& first = trace.segments[0];
            CHECK(first.to == cell(2, 2));
            CHECK(first.endMovable == movableAt(state, cell(2, 2)));
            // The cell before the mirror is lit and the mirror's is not.
            CHECK(rules::beamLights(trace, cell(2 - travel.x, 2 - travel.y), BeamColor::Green));
            CHECK(!rules::beamLights(trace, cell(2, 2), BeamColor::Green));
            if (!turned) {
                CHECK(first.end == rules::BeamEnd::Blocked);
                CHECK(first.toEdge == arrival);
                CHECK(trace.cells.size() == 1);
                continue;
            }
            const GridPosition leaves = arrival == faces.first ? faces.second : faces.first;
            CHECK(first.end == rules::BeamEnd::Mirror);
            CHECK(first.toEdge == GridPosition {});
            const rules::BeamSegment& second = trace.segments[1];
            CHECK(second.from == cell(2, 2));
            CHECK(second.fromEdge == GridPosition {});
            CHECK(rules::directionOffset(second.direction) == leaves);
            CHECK(second.end == rules::BeamEnd::Open);
            CHECK(second.to == cell(2 + 2 * leaves.x, 2 + 2 * leaves.y));
            CHECK(second.emitter == first.emitter);
            CHECK(rules::beamLights(trace, cell(2 + leaves.x, 2 + leaves.y), BeamColor::Green));
            CHECK(trace.cells.size() == 3);
            CHECK(trace.cells[0].segment == 0);
            CHECK(trace.cells[1].segment == 1 && trace.cells[2].segment == 1);
        }
    }

    // A mirror a rotator has turned reflects by where it faces now.
    Layers layers { { "....", "....", "...." }, { "Q   ", "    ", "    " } };
    place(layers, cell(0, 1), emitter(MoveDirection::Right));
    place(layers, cell(2, 1), TileType::MagicMirrorNorthWest);
    const Level level = makeLevel(layers);
    GameState state = rules::initialState(level);
    rules::BeamTrace trace = rules::traceBeams(level, state);
    CHECK(trace.segments.size() == 2);
    CHECK(trace.segments[1].direction == MoveDirection::Up);
    state.movables[movableAt(state, cell(2, 1))].quarterTurns = 3; // now south-west
    trace = rules::traceBeams(level, state);
    CHECK(trace.segments.size() == 2);
    CHECK(trace.segments[1].direction == MoveDirection::Down);
    state.movables[movableAt(state, cell(2, 1))].quarterTurns = 1; // north-east: its back
    trace = rules::traceBeams(level, state);
    CHECK(trace.segments.size() == 1);
    CHECK(trace.segments[0].end == rules::BeamEnd::Blocked);
}

void testAPlainMirrorCarriesABeamExactlyAsAMagicOneDoes()
{
    TEST("aPlainMirrorCarriesABeamExactlyAsAMagicOneDoes");
    // The square of four mirrors that leads a beam back to its emitter, and
    // a mirror standing with its back to a second beam: once all magic, once
    // all plain, once mixed. The three traces are the same trace.
    const std::array corners {
        std::pair { cell(1, 3), TileType::MagicMirrorNorthEast },
        std::pair { cell(1, 1), TileType::MagicMirrorSouthEast },
        std::pair { cell(3, 1), TileType::MagicMirrorSouthWest },
        std::pair { cell(3, 3), TileType::MagicMirrorNorthWest },
        std::pair { cell(5, 4), TileType::MagicMirrorNorthEast },
    };
    const auto traced = [&](auto plain) {
        Layers layers {
            { "......", "......", "......", "......", "......" },
            { "Q     ", "      ", "      ", "      ", "      " },
        };
        place(layers, cell(2, 3), emitter(MoveDirection::Left));
        place(layers, cell(0, 4), emitter(MoveDirection::Right));
        for (std::size_t index = 0; index < corners.size(); ++index) {
            place(layers, corners[index].first, plain(index)
                ? plainMirrorTileFor(corners[index].second) : corners[index].second);
        }
        const Level level = makeLevel(layers);
        GameState state = rules::initialState(level);
        // Turned by hand as a rotator would, and back, to show a plain
        // mirror answers by where it faces now.
        const std::size_t first = movableAt(state, cell(1, 3));
        state.movables[first].quarterTurns = 2;
        CHECK(rules::traceBeams(level, state).segments.front().end ==
            rules::BeamEnd::Blocked);
        state.movables[first].quarterTurns = 0;
        return rules::traceBeams(level, state);
    };
    const rules::BeamTrace magic = traced([](std::size_t) { return false; });
    CHECK(magic.segments.size() > 4);
    CHECK(std::ranges::any_of(magic.segments, [](const rules::BeamSegment& segment) {
        return segment.end == rules::BeamEnd::Mirror;
    }));
    CHECK(magic.segments.back().end == rules::BeamEnd::Blocked);
    CHECK(magic.segments.back().to == cell(5, 4));
    CHECK(traced([](std::size_t) { return true; }) == magic);
    CHECK(traced([](std::size_t index) { return index % 2 == 0; }) == magic);
}

void testABeamThatComesBackRoundEndsOnItsOwnEmitter()
{
    TEST("aBeamThatComesBackRoundEndsOnItsOwnEmitter");
    // Four mirrors pass the light round a square, and the emitter stands on
    // the square's own line. Every piece that turns a beam can be run
    // backward, so the only way round to where a beam started is through
    // its emitter, and an emitter is a machine like any other.
    //   row 1:  . 4 . 3 .
    //   row 3:  . 2 E 1 .      E casts west
    Layers layers {
        { ".....", ".....", ".....", ".....", "....." },
        { "Q    ", "     ", "     ", "     ", "     " },
    };
    place(layers, cell(1, 3), TileType::MagicMirrorNorthEast);
    place(layers, cell(1, 1), TileType::MagicMirrorSouthEast);
    place(layers, cell(3, 1), TileType::MagicMirrorSouthWest);
    place(layers, cell(3, 3), TileType::MagicMirrorNorthWest);
    place(layers, cell(2, 3), emitter(MoveDirection::Left));
    const Level level = makeLevel(layers);
    const GameState state = rules::initialState(level);
    const rules::BeamTrace trace = rules::traceBeams(level, state);
    CHECK(trace.segments.size() == 5);
    if (trace.segments.size() != 5) return;
    const std::array expected {
        MoveDirection::Left, MoveDirection::Up, MoveDirection::Right,
        MoveDirection::Down, MoveDirection::Left,
    };
    for (std::size_t index = 0; index < expected.size(); ++index) {
        CHECK(trace.segments[index].direction == expected[index]);
        CHECK(trace.segments[index].emitter == movableAt(state, cell(2, 3)));
        CHECK(!trace.segments[index].loops);
        CHECK(trace.segments[index].end == (index + 1 == expected.size()
            ? rules::BeamEnd::Blocked : rules::BeamEnd::Mirror));
    }
    CHECK(trace.segments.back().to == cell(2, 3));
    CHECK(trace.segments.back().toEdge == (GridPosition { 1, 0 }));
    CHECK(trace.segments.back().endMovable == movableAt(state, cell(2, 3)));
    // The square's three open sides are lit, a cell each.
    CHECK(litCells(trace) == (std::vector<GridPosition3> {
        cell(1, 2), cell(2, 1), cell(3, 2) }));

    // Through a pair of portals it is the same: out of one, in at the other,
    // and into the emitter's back.
    //   q . E . o      E casts east, the portals face outward
    Layers paired { { "....." }, { "qQ  o" } };
    place(paired, cell(2, 0), emitter(MoveDirection::Right));
    const Level portals = Level::loadFromDefinition({
        .layers = paired,
        .portals = { { .cell = cell(0, 0), .color = { 1, 0, 0 } },
            { .cell = cell(4, 0), .color = { 1, 0, 0 } } },
        .character = CharacterType::Rogue,
    }, "portal ring");
    const GameState through = rules::initialState(portals);
    const rules::BeamTrace round = rules::traceBeams(portals, through);
    CHECK(round.segments.size() == 2);
    if (round.segments.size() != 2) return;
    CHECK(round.segments[0].end == rules::BeamEnd::Portal);
    CHECK(round.segments[0].to == cell(4, 0));
    CHECK(round.segments[0].toEdge == (GridPosition { 1, 0 }));
    CHECK(round.segments[1].from == cell(0, 0));
    CHECK(round.segments[1].fromEdge == (GridPosition { -1, 0 }));
    CHECK(round.segments[1].direction == MoveDirection::Right);
    CHECK(round.segments[1].end == rules::BeamEnd::Blocked);
    CHECK(round.segments[1].to == cell(2, 0));
    CHECK(litCells(round) == (std::vector<GridPosition3> {
        cell(3, 0), cell(4, 0), cell(0, 0), cell(1, 0) }));
}

void testABeamFollowsItsEmitter()
{
    TEST("aBeamFollowsItsEmitter");
    // A hero pushes the emitter along a row; its beam goes with it.
    Layers layers { { ".....", "....." }, { "     ", "C    " } };
    place(layers, cell(1, 1), emitter(MoveDirection::Up));
    const Level level = makeLevel(layers);
    const GameState before = rules::initialState(level);
    CHECK(rules::beamLights(rules::traceBeams(level, before), cell(1, 0), BeamColor::Green));
    const rules::StepResult pushed =
        rules::stepWithEvents(level, before, MoveDirection::Right);
    CHECK(pushed.state.players[0].cell == cell(1, 1));
    CHECK(pushed.state.movables[0].cell == cell(2, 1));
    const rules::BeamTrace after = rules::traceBeams(level, pushed.state);
    CHECK(!rules::beamLights(after, cell(1, 0), BeamColor::Green));
    CHECK(rules::beamLights(after, cell(2, 0), BeamColor::Green));
    // Moving a beam is a change the whole board has to hear about.
    CHECK(pushed.pressurePlateActivityChanged);
    CHECK(rules::beamsChanged(level, before, pushed.state));

    // A hero walking through a beam changes nothing about it.
    Layers crossing { { "....." }, { " C   " } };
    place(crossing, cell(0, 0), emitter(MoveDirection::Right));
    const Level open = makeLevel(crossing);
    const GameState start = rules::initialState(open);
    const rules::StepResult walked =
        rules::stepWithEvents(open, start, MoveDirection::Right);
    CHECK(walked.state.players[0].cell == cell(2, 0));
    CHECK(!walked.pressurePlateActivityChanged);
    CHECK(!rules::beamsChanged(open, start, walked.state));
    CHECK(rules::traceBeams(open, start).cells == rules::traceBeams(open, walked.state).cells);
}

void testAHeroInAGreenBeamWalksThroughTerrainItCrosses()
{
    TEST("aHeroInAGreenBeamWalksThroughTerrainItCrosses");
    // Beam along the middle row, through a wall two cells thick.
    //   row 0:  . . # # .
    //   row 1:  E C # # .      E casts east
    //   row 2:  . . # # .
    Layers layers {
        { ".....", ".....", "....." },
        { "  ## ", " C## ", "  ## " },
    };
    place(layers, cell(0, 1), emitter(MoveDirection::Right));
    const Level level = makeLevel(layers);
    GameState state = rules::initialState(level);
    const rules::BeamTrace trace = rules::traceBeams(level, state);
    CHECK(rules::beamAdmitsHero(trace, cell(1, 1), cell(2, 1)));
    CHECK(rules::beamAdmitsHero(level, state, cell(1, 1), cell(2, 1)));
    // Not from outside the beam, and not into terrain it does not cross.
    CHECK(!rules::beamAdmitsHero(trace, cell(1, 0), cell(2, 0)));
    CHECK(!rules::beamAdmitsHero(trace, cell(1, 0), cell(2, 1)));
    CHECK(!rules::beamAdmitsHero(trace, cell(2, 1), cell(2, 0)));
    // Open floor is nobody's to admit: it needs no power.
    CHECK(!rules::beamAdmitsHero(trace, cell(1, 1), cell(1, 0)));

    // In, through and out the far side, one step at a time.
    for (int x = 2; x <= 4; ++x) {
        state = rules::step(level, state, MoveDirection::Right);
        CHECK(state.players[0].cell == cell(x, 1));
        CHECK(!state.players[0].dead);
    }
    // Back in, then try to leave sideways into rock the beam does not light.
    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(3, 1));
    for (const MoveDirection sideways : { MoveDirection::Up, MoveDirection::Down }) {
        const GameState held = rules::step(level, state, sideways);
        CHECK(held.players[0].cell == cell(3, 1));
        CHECK(!held.players[0].dead);
    }

    // The same wall with no beam through it is a wall.
    const Level dark = makeLevel({
        { ".....", ".....", "....." },
        { "  ## ", " C## ", "  ## " },
    });
    const GameState blocked =
        rules::step(dark, rules::initialState(dark), MoveDirection::Right);
    CHECK(blocked.players[0].cell == cell(1, 1));

    // A hero beside the beam walks into the wall like anyone else.
    Layers beside {
        { ".....", ".....", "....." },
        { " C## ", "  ## ", "  ## " },
    };
    place(beside, cell(0, 1), emitter(MoveDirection::Right));
    const Level level2 = makeLevel(beside);
    const GameState stopped =
        rules::step(level2, rules::initialState(level2), MoveDirection::Right);
    CHECK(stopped.players[0].cell == cell(1, 0));

    // Units a hero pushes have no such power: a rock in the beam meets the
    // wall and the push fails.
    Layers pushing { { "....." }, { " CR# " } };
    place(pushing, cell(0, 0), emitter(MoveDirection::Right));
    const Level level3 = makeLevel(pushing);
    const GameState shoved =
        rules::step(level3, rules::initialState(level3), MoveDirection::Right);
    CHECK(shoved.players[0].cell == cell(1, 0));

    // A beam a mirror has turned carries a hero round the corner it turns.
    Layers turned {
        { ".....", ".....", "....." },
        { "  #  ", "  #  ", "   C " },
    };
    place(turned, cell(0, 2), emitter(MoveDirection::Right));
    place(turned, cell(2, 2), TileType::MagicMirrorNorthWest);
    const Level level4 = makeLevel(turned);
    GameState climbing = rules::initialState(level4);
    CHECK(rules::traceBeams(level4, climbing).segments.size() == 2);
    // The hero starts beside the mirror, off the beam, and cannot enter the
    // wall; from the lit cell under it there is no way either, since the
    // mirror fills that cell. Put the hero in the lit wall and walk it out.
    climbing.players[0].cell = cell(2, 1);
    CHECK(rules::heroesLostInTerrain(level4, climbing).empty());
    climbing = rules::step(level4, climbing, MoveDirection::Up);
    CHECK(climbing.players[0].cell == cell(2, 0));
    CHECK(!climbing.players[0].dead);
}

void testThePowerFollowsEveryGreenBeamAndIsTheHerosOwn()
{
    TEST("thePowerFollowsEveryGreenBeamAndIsTheHerosOwn");
    // Two beams cross inside a wall three cells tall.
    //   row 0:  . . S . .      S casts south
    //   row 1:  . . # . .
    //   row 2:  E C # . .      E casts east
    //   row 3:  . . # . .
    Layers layers {
        { ".....", ".....", ".....", "....." },
        { "     ", "  #  ", " C#  ", "  #  " },
    };
    place(layers, cell(2, 0), emitter(MoveDirection::Down));
    place(layers, cell(0, 2), emitter(MoveDirection::Right));
    const Level level = makeLevel(layers);
    GameState state = rules::initialState(level);
    CHECK(rules::traceBeams(level, state).segments.size() == 2);
    // In along one beam, then up and down the other: any green light the
    // hero stands in will do, and any terrain green light is in.
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(2, 2));
    state = rules::step(level, state, MoveDirection::Up);
    CHECK(state.players[0].cell == cell(2, 1));
    state = rules::step(level, state, MoveDirection::Down);
    state = rules::step(level, state, MoveDirection::Down);
    CHECK(state.players[0].cell == cell(2, 3));
    CHECK(!state.players[0].dead);
    // The row's beam does not reach here, and the wall this one lights is
    // behind: sideways is open floor, which needs no power.
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 3));

    // A hero another hero shoves is moved, and does not move itself: the
    // wall its own step would enter stops the shove.
    Layers shoving { { "....." }, { " C # " } };
    place(shoving, cell(0, 0), emitter(MoveDirection::Right));
    const Level level2 = makeLevel(shoving);
    GameState pair = rules::initialState(level2);
    pair.players.push_back({ .id = 50, .cell = cell(2, 0),
        .character = CharacterType::Rogue, .controller = 50 });
    CHECK(rules::beamAdmitsHero(level2, pair, cell(2, 0), cell(3, 0)));
    const GameState held = rules::scopedStep(
        level2, pair, MoveDirection::Right, {}, { .actors = { pair.players[0].id } });
    CHECK(held.players[0].cell == cell(1, 0));
    CHECK(held.players[1].cell == cell(2, 0));
    CHECK(!held.players[0].dead);
    CHECK(!held.players[1].dead);
    // With room behind it the same shove goes through, so it is the wall
    // that stopped this one.
    GameState roomy = pair;
    roomy.players[0].cell = cell(0, 0);
    roomy.players[1].cell = cell(1, 0);
    roomy.movables[movableAt(roomy, cell(0, 0))].fallen = true;
    const GameState moved = rules::scopedStep(
        level2, roomy, MoveDirection::Right, {}, { .actors = { roomy.players[0].id } });
    CHECK(moved.players[0].cell == cell(1, 0));
    CHECK(moved.players[1].cell == cell(2, 0));
    // Taking the step themselves, both walk on, the second into the wall.
    const GameState together = rules::step(level2, pair, MoveDirection::Right);
    CHECK(together.players[0].cell == cell(2, 0));
    CHECK(together.players[1].cell == cell(3, 0));
    CHECK(!together.players[1].dead);
}

void testTerrainClosesOnAHeroWhenItsBeamIsCut()
{
    TEST("terrainClosesOnAHeroWhenItsBeamIsCut");
    //   row 0:  . Q . .        a second hero above a rock
    //   row 1:  . R . .
    //   row 2:  E . # .        the first hero is inside the wall
    Layers layers {
        { "....", "....", "...." },
        { " Q  ", " R  ", "  # " },
    };
    place(layers, cell(0, 2), emitter(MoveDirection::Right));
    const Level level = makeLevel(layers);
    GameState state = rules::initialState(level);
    state.players.push_back({ .id = 50, .cell = cell(2, 2),
        .character = CharacterType::Rogue, .controller = 50 });
    CHECK(rules::heroesLostInTerrain(level, state).empty());
    // A step that leaves the beam alone leaves the hero alone.
    const GameState waited = rules::step(level, state);
    CHECK(!waited.players[1].dead);
    CHECK(waited == state);

    // The other hero pushes the rock down into the beam.
    const rules::StepResult cut = rules::stepWithEvents(level, state, MoveDirection::Down);
    CHECK(cut.state.movables[movableAt(cut.state, cell(1, 2))].type == TileType::Rock);
    CHECK(cut.state.players[0].cell == cell(1, 1));
    CHECK(!rules::beamLights(rules::traceBeams(level, cut.state), cell(2, 2), BeamColor::Green));
    CHECK(cut.state.players[1].dead);
    CHECK(cut.state.players[1].cell == cell(2, 2));
    CHECK(!cut.state.players[0].dead);
    CHECK(cut.pressurePlateActivityChanged);
    CHECK(rules::heroesLostInTerrain(level, cut.state).empty()); // the dead are not asked again

    // The same when only the pusher is in the action's scope: the hero in
    // the wall is scenery to it, and dies of it all the same.
    const rules::StepResult scoped = rules::scopedStepWithEvents(
        level, state, MoveDirection::Down, {}, { .actors = { state.players[0].id } });
    CHECK(scoped.state.players[1].dead);
    CHECK(scoped.state == cut.state);

    // An emitter that sinks, turns away or is pushed aside does the same.
    GameState turned = state;
    turned.movables[movableAt(turned, cell(0, 2))].quarterTurns = 1;
    CHECK(rules::heroesLostInTerrain(level, turned) == std::vector<std::size_t> { 1 });
    CHECK(rules::step(level, turned).players[1].dead);
    GameState sunk = state;
    sunk.movables[movableAt(sunk, cell(0, 2))].fallen = true;
    CHECK(rules::heroesLostInTerrain(level, sunk) == std::vector<std::size_t> { 1 });

    // Heroes on open ground are never the beam's to lose.
    GameState outside = state;
    outside.players[1].cell = cell(3, 2);
    outside.movables[movableAt(outside, cell(0, 2))].fallen = true;
    CHECK(rules::heroesLostInTerrain(level, outside).empty());
}

void testOrangeBeamsMultiplyTheHerosStepDistance()
{
    TEST("orangeBeamsMultiplyTheHerosStepDistance");
    for (int count = 0; count <= 3; ++count) {
        Layers layers {
            { "..............", "..............", "..............", "..............", ".............." },
            { "              ", "              ", "   C          ", "              ", "              " },
        };
        if (count >= 1) place(layers, cell(3, 0), emitter(MoveDirection::Down, BeamColor::Orange));
        if (count >= 2) place(layers, cell(3, 4), emitter(MoveDirection::Up, BeamColor::Orange));
        if (count >= 3) place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Orange));
        const Level level = makeLevel(layers);
        const GameState before = rules::initialState(level);
        CHECK(rules::heroStepDistance(level, before, 0) == (1 << count));
        const GameState after = rules::step(level, before, MoveDirection::Right);
        CHECK(after.players[0].cell == cell(3 + (1 << count), 2));
        CHECK(!after.players[0].dead);
    }

    // Leaving the light changes the next attempt.
    Layers layers { { "......", "......", "......" }, { "      ", "      ", " C    " } };
    place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Level level = makeLevel(layers);
    GameState state = rules::initialState(level);
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 2));
    CHECK(rules::heroStepDistance(level, state, 0) == 1);
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(4, 2));
}

void testStepDistanceIsResampledForEveryMovementAttempt()
{
    TEST("stepDistanceIsResampledForEveryMovementAttempt");
    for (const CharacterType character : { CharacterType::Lorekeeper,
             CharacterType::Rogue, CharacterType::Knight, CharacterType::Druid,
             CharacterType::Witch, CharacterType::Bard, CharacterType::Cleric,
             CharacterType::Ranger, CharacterType::CrystalDruid }) {
        CHECK(baseCharacterAbilities(character).stepDistance == 1);
    }

    for (const bool startsInBeam : { false, true }) {
        Layers layers { { ".......", ".......", "......." }, { "       ", "       ", " C     " } };
        place(layers, cell(startsInBeam ? 1 : 2, 0),
            emitter(MoveDirection::Down, BeamColor::Orange));
        const Level level = makeLevel(layers);
        const GameState before = rules::initialState(level);
        CHECK(rules::heroStepDistance(level, before, 0) == (startsInBeam ? 2 : 1));
        const GameState after = rules::step(level, before, MoveDirection::Right,
            { .playerMove = 2 });
        // Leaving the light gives attempts of 2 then 1; entering it gives
        // attempts of 1 then 2. Neither caches the initial distance.
        CHECK(after.players[0].cell == cell(4, 2));
        CHECK(!after.players[0].dead);
    }
}

void testOrangeStepsOnlyVisitTheirEndpoints()
{
    TEST("orangeStepsOnlyVisitTheirEndpoints");
    // The beam crosses the hero vertically, so an obstacle being skipped
    // cannot cut the light that supplies this step.
    for (const TileType middle : { TileType::Wall, TileType::Rock,
             TileType::PressurePlate, TileType::ConveyorLeft, TileType::Ladder }) {
        Layers layers { { "......", "......", "......" }, { "      ", "      ", " C    " } };
        place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
        place(layers, cell(2, 2), middle);
        if (middle == TileType::Ladder) place(layers, cell(2, 1), TileType::Ground);
        const Level level = makeLevel(layers);
        const GameState before = rules::initialState(level);
        const rules::StepResult after = rules::stepWithEvents(level, before, MoveDirection::Right);
        CHECK(after.state.players[0].cell == cell(3, 2));
        CHECK(!after.state.players[0].dead);
        CHECK(!after.pressurePlateActivityChanged);
        if (middle == TileType::Rock) {
            CHECK(after.state.movables[movableAt(before, cell(2, 2))].cell == cell(2, 2));
        }
    }

    // Unsupported intermediate cells do not drown or drop the hero.
    for (const TileType middleSupport : { TileType::Water, TileType::Air }) {
        Layers layers { { "......", "......", "......" }, { "      ", "      ", " C    " } };
        place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
        place(layers, cell(2, 2, 0), middleSupport);
        const Level level = makeLevel(layers);
        const GameState after = rules::step(level, rules::initialState(level), MoveDirection::Right);
        CHECK(after.players[0].cell == cell(3, 2));
        CHECK(!after.players[0].dead);
    }

    // A portal edge crossed in the middle is not an entrance to this move.
    Layers portalLayers { { ".......", ".......", "......." }, { "       ", "       ", " Co   q" } };
    place(portalLayers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Level portal = Level::loadFromDefinition({
        .layers = portalLayers,
        .portals = { { .cell = cell(2, 2), .color = { 1, 0, 0 } },
            { .cell = cell(6, 2), .color = { 1, 0, 0 } } },
        .character = CharacterType::Rogue,
    }, "orange skips portal");
    const rules::StepResult crossed = rules::stepWithEvents(
        portal, rules::initialState(portal), MoveDirection::Right);
    CHECK(crossed.state.players[0].cell == cell(3, 2));
    CHECK(crossed.portalTransits.empty());

    // Destination rules still apply: orange light does not grant green power.
    for (const TileType destination : { TileType::Wall, TileType::Ground }) {
        Layers layers { { "......", "......", "......" }, { "      ", "      ", " C    " } };
        place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
        place(layers, cell(3, 2), destination);
        const Level level = makeLevel(layers);
        const GameState after = rules::step(level, rules::initialState(level), MoveDirection::Right);
        CHECK(after.players[0].cell == cell(1, 2));
        CHECK(!after.players[0].dead);
    }

    Layers water { { "......", "......", "...W.." }, { "      ", "      ", " C    " } };
    place(water, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Level dangerous = makeLevel(water);
    CHECK(rules::step(dangerous, rules::initialState(dangerous), MoveDirection::Right).players[0].dead);
}

void testOrangeStepsUseOrdinaryDestinationPushRules()
{
    TEST("orangeStepsUseOrdinaryDestinationPushRules");
    for (const CharacterType character : { CharacterType::Rogue, CharacterType::Knight,
             CharacterType::Cleric }) {
        for (int rocks = 1; rocks <= 2; ++rocks) {
            Layers layers { { "........", "........", "........" }, { "        ", "        ", " C R    " } };
            if (rocks == 2) place(layers, cell(4, 2), TileType::Rock);
            place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
            const Level level = makeLevel(layers, character);
            GameState before = rules::initialState(level);
            before.players[0].character = character;
            const GameState after = rules::step(level, before, MoveDirection::Right);
            const bool pushes = character == CharacterType::Knight ||
                (character == CharacterType::Rogue && rocks == 1);
            CHECK(after.players[0].cell == cell(pushes ? 3 : 1, 2));
            CHECK(after.movables[movableAt(before, cell(3, 2))].cell == cell(pushes ? 4 : 3, 2));
            if (rocks == 2) {
                CHECK(after.movables[movableAt(before, cell(4, 2))].cell == cell(pushes ? 5 : 4, 2));
            }
        }
    }

    // A wall behind the destination rock rejects the whole attempt.
    Layers blocked { { ".......", ".......", "......." }, { "       ", "       ", " C R#  " } };
    place(blocked, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Level level = makeLevel(blocked);
    const GameState before = rules::initialState(level);
    const GameState after = rules::step(level, before, MoveDirection::Right);
    CHECK(after.players[0].cell == cell(1, 2));
    CHECK(after.movables == before.movables);

    // Pulling keeps its local source and one-tile displacement.
    Layers pulling { { ".......", ".......", "......." }, { "       ", "       ", " RC    " } };
    place(pulling, cell(2, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Level thief = makeLevel(pulling, CharacterType::Druid);
    GameState pullBefore = rules::initialState(thief);
    pullBefore.players[0].character = CharacterType::Druid;
    const GameState pulled = rules::step(thief, pullBefore, MoveDirection::Right);
    CHECK(pulled.players[0].cell == cell(4, 2));
    CHECK(pulled.movables[movableAt(pullBefore, cell(1, 2))].cell == cell(2, 2));
}

void testGreenAndOrangePowersComposeAtTheDestination()
{
    TEST("greenAndOrangePowersComposeAtTheDestination");
    Layers layers { { "......", "......", "......" }, { "      ", "      ", " C##  " } };
    place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    place(layers, cell(0, 2), emitter(MoveDirection::Right));
    const Level level = makeLevel(layers);
    GameState state = rules::initialState(level);
    CHECK(rules::heroStepDistance(level, state, 0) == 2);
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 2));
    CHECK(!state.players[0].dead);
    CHECK(rules::heroStepDistance(level, state, 0) == 1);
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(4, 2));
    CHECK(!state.players[0].dead);
}

void testOrangeStepDistanceAppliesToSlidesAndConveyors()
{
    TEST("orangeStepDistanceAppliesToSlidesAndConveyors");
    for (const bool slide : { false, true }) {
        Layers layers { { ".......", ".......", "......." }, { "       ", "       ", " C#    " } };
        place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
        if (!slide) {
            place(layers, cell(1, 2), TileType::ConveyorRight);
            place(layers, cell(0, 1), TileType::Player);
        }
        const Level level = makeLevel(layers);
        GameState state = rules::initialState(level);
        if (!slide) state.players[0].cell = cell(1, 2);
        else state.players[0].sliding = MoveDirection::Right;
        const GameState after = rules::step(level, state);
        CHECK(after.players[0].cell == cell(3, 2));
        CHECK(!after.players[0].dead);
    }
}

void testOrangeBeamsFollowTheSamePathsAsGreenBeams()
{
    TEST("orangeBeamsFollowTheSamePathsAsGreenBeams");
    Layers layers {
        { "........", "........", "........", "........" },
        { "     R  ", "        ", "        ", " #C     " },
    };
    place(layers, cell(0, 3), emitter(MoveDirection::Right));
    place(layers, cell(3, 3), TileType::Crystal);
    place(layers, cell(5, 3), TileType::PlainMirrorNorthWest);
    const Level level = makeLevel(layers);
    GameState state = rules::initialState(level);
    rules::BeamTrace expected = rules::traceBeams(level, state);
    CHECK(expected.segments.size() == 2);
    CHECK(expected.segments[0].end == rules::BeamEnd::Mirror);
    CHECK(expected.segments[1].end == rules::BeamEnd::Blocked);
    for (rules::BeamSegment& segment : expected.segments) segment.color = BeamColor::Orange;
    for (rules::BeamCell& lit : expected.cells) lit.color = BeamColor::Orange;
    state.movables[movableAt(state, cell(0, 3))].type = emitter(MoveDirection::Right, BeamColor::Orange);
    CHECK(rules::traceBeams(level, state) == expected);

    Layers paired { { "....." }, { "qQ  o" } };
    place(paired, cell(2, 0), emitter(MoveDirection::Right));
    const Level portal = Level::loadFromDefinition({
        .layers = paired,
        .portals = { { .cell = cell(0, 0), .color = { 1, 0, 0 } },
            { .cell = cell(4, 0), .color = { 1, 0, 0 } } },
        .character = CharacterType::Rogue,
    }, "orange portal beam");
    state = rules::initialState(portal);
    expected = rules::traceBeams(portal, state);
    CHECK(expected.segments.size() == 2);
    CHECK(expected.segments[0].end == rules::BeamEnd::Portal);
    for (rules::BeamSegment& segment : expected.segments) segment.color = BeamColor::Orange;
    for (rules::BeamCell& lit : expected.cells) lit.color = BeamColor::Orange;
    state.movables[movableAt(state, cell(2, 0))].type = emitter(MoveDirection::Right, BeamColor::Orange);
    CHECK(rules::traceBeams(portal, state) == expected);
}

void testOrangeStepsUseLadderAndLilyPadEndpoints()
{
    TEST("orangeStepsUseLadderAndLilyPadEndpoints");
    for (const bool ladder : { false, true }) {
        Layers layers {
            { "......", "......", "......" },
            { "      ", "C     ", "      " },
            { "      ", "      ", "      " },
        };
        place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
        if (ladder) {
            place(layers, cell(1, 2), TileType::Ladder);
            place(layers, cell(1, 1), TileType::Ground);
            place(layers, cell(3, 2), TileType::Ground);
        } else {
            place(layers, cell(3, 2, 0), TileType::Water);
            place(layers, cell(3, 2), TileType::LilyPad);
        }
        const Level level = makeLevel(layers);
        GameState state = rules::initialState(level);
        state.players[0].cell = cell(1, 2);
        const GameState after = rules::step(level, state, MoveDirection::Right);
        CHECK(after.players[0].cell == cell(3, 2, 2));
        CHECK(!after.players[0].dead);
        if (!ladder) CHECK(after.movables[movableAt(state, cell(3, 2))].cell == cell(3, 2));
    }
}

void testOrangeStepsRetainOriginPortalTravel()
{
    TEST("orangeStepsRetainOriginPortalTravel");
    Layers layers { { "........", "........", "........" }, { "        ", " C      ", " o    q " } };
    place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Level level = Level::loadFromDefinition({
        .layers = layers,
        .portals = { { .cell = cell(1, 2), .color = { 1, 0, 0 } },
            { .cell = cell(6, 2), .color = { 1, 0, 0 } } },
        .character = CharacterType::Rogue,
    }, "orange origin portal");
    GameState state = rules::initialState(level);
    state.players[0].cell = cell(1, 2);
    CHECK(rules::heroStepDistance(level, state, 0) == 2);
    const rules::StepResult after = rules::stepWithEvents(level, state, MoveDirection::Right);
    CHECK(after.state.players[0].cell == cell(6, 2));
    CHECK(after.portalTransits.size() == 1);
    CHECK(!after.state.players[0].dead);
}

void testOrangeStepsDoNotIncreasePassiveShoves()
{
    TEST("orangeStepsDoNotIncreasePassiveShoves");
    Layers layers { { "........", "........", "........" }, { "        ", "        ", " C C    " } };
    place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    // The passive target is boosted too; only the pusher's own attempt
    // receives that distance. A shove still displaces its target one tile.
    place(layers, cell(3, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Level level = makeLevel(layers);
    const GameState before = rules::initialState(level);
    const GameState after = rules::scopedStep(level, before, MoveDirection::Right,
        {}, { .actors = { before.players[0].id } });
    CHECK(after.players[0].cell == cell(3, 2));
    CHECK(after.players[1].cell == cell(4, 2));
    CHECK(!after.players[0].dead);
    CHECK(!after.players[1].dead);

    // In a simultaneous input both heroes compute their own distance.
    GameState separated = before;
    separated.players[1].cell = cell(5, 2);
    const GameState together = rules::step(level, separated, MoveDirection::Right);
    CHECK(together.players[0].cell == cell(3, 2));
    CHECK(together.players[1].cell == cell(6, 2));
}

void testOrangeWitchStepsSkipIntermediateUnitsAndTerrain()
{
    TEST("orangeWitchStepsSkipIntermediateUnitsAndTerrain");
    for (const TileType intermediate : { TileType::Rock, TileType::Wall }) {
        for (const bool distantTarget : { false, true }) {
            Layers layers { { "........", "........", "........" }, { "        ", "        ", " C      " } };
            place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
            place(layers, cell(2, 2), intermediate);
            if (distantTarget) place(layers, cell(5, 2), TileType::Rock);
            const Level level = makeLevel(layers, CharacterType::Witch);
            GameState before = rules::initialState(level);
            before.players[0].character = CharacterType::Witch;
            const GameState after = rules::step(level, before, MoveDirection::Right);
            CHECK(after.players[0].cell == cell(distantTarget ? 5 : 3, 2));
            CHECK(!after.players[0].dead);
            if (intermediate == TileType::Rock) {
                CHECK(after.movables[movableAt(before, cell(2, 2))].cell == cell(2, 2));
            }
            if (distantTarget) {
                CHECK(after.movables[movableAt(before, cell(5, 2))].cell == cell(1, 2));
            }
        }
    }
}

void testScreenFilesKeepEmittersAsBeamRecords()
{
    TEST("screenFilesKeepEmittersAsBeamRecords");
    Layers layers { { "....", "...." }, { "  R ", "    " } };
    place(layers, cell(0, 0), emitter(MoveDirection::Right));
    place(layers, cell(3, 1), emitter(MoveDirection::Up, BeamColor::Orange));
    place(layers, cell(1, 1), emitter(MoveDirection::Left, BeamColor::Orange));
    place(layers, cell(1, 0), emitter(MoveDirection::Down));
    const Level::Definition definition { .layers = layers };
    const std::vector<std::string> lines = Level::serializeDefinition(definition);
    // On disk an emitter is a record over the turret that faces its way, so
    // the grid stays printable.
    for (const std::string& line : lines) {
        for (const char character : line) {
            CHECK(static_cast<unsigned char>(character) >= 0x20);
        }
    }
    const auto has = [&](const std::string& line) {
        return std::ranges::find(lines, line) != lines.end();
    };
    CHECK(has(R"(@beam {"cell":[0,0,1],"color":"green"})"));
    CHECK(has(R"(@beam {"cell":[1,0,1],"color":"green"})"));
    CHECK(has(R"(@beam {"cell":[1,1,1],"color":"orange"})"));
    CHECK(has(R"(@beam {"cell":[3,1,1],"color":"orange"})"));
    CHECK(has("esR "));
    CHECK(has(" w n"));
    const Level::Definition loaded = Level::parseDefinition(lines, "round trip");
    CHECK(loaded.layers == layers);
    CHECK(Level::serializeDefinition(loaded) == lines);

    // The emitters are part of what a recorded solution is matched against.
    Layers other = layers;
    place(other, cell(0, 0), emitter(MoveDirection::Down));
    CHECK(solution::levelDigest(definition) !=
        solution::levelDigest(Level::Definition { .layers = other }));

    const auto rejected = [](std::vector<std::string> text) {
        checkThrows([&] { (void)Level::parseDefinition(text, "bad beam"); }, "bad beam record");
    };
    // No turret under the record, a color nobody casts, a cell off the
    // board, the same cell twice, and a record that is not an object.
    rejected({ R"(@beam {"cell":[0,0,1],"color":"green"})", "@layer 0", "..", "@layer 1", "R " });
    rejected({ R"(@beam {"cell":[0,0,1],"color":"mauve"})", "@layer 0", "..", "@layer 1", "e " });
    rejected({ R"(@beam {"cell":[5,0,1],"color":"green"})", "@layer 0", "..", "@layer 1", "e " });
    rejected({ R"(@beam {"cell":[0,0,1],"color":"green"})",
        R"(@beam {"cell":[0,0,1],"color":"green"})", "@layer 0", "..", "@layer 1", "e " });
    rejected({ R"(@beam [0,0,1])", "@layer 0", "..", "@layer 1", "e " });
    rejected({ R"(@beam {"cell":[0,0,1]})", "@layer 0", "..", "@layer 1", "e " });
}

} // namespace

int main()
{
    testEmittersAreDirectionalPushableMachines();
    testABeamRunsToTheEdgeOfTheBoard();
    testABeamPassesTerrainAndEverythingOrganic();
    testABeamStopsAtEverythingElse();
    testMirrorsTurnABeamAtAFaceAndStopItAtTheirBack();
    testAPlainMirrorCarriesABeamExactlyAsAMagicOneDoes();
    testABeamThatComesBackRoundEndsOnItsOwnEmitter();
    testABeamFollowsItsEmitter();
    testAHeroInAGreenBeamWalksThroughTerrainItCrosses();
    testThePowerFollowsEveryGreenBeamAndIsTheHerosOwn();
    testTerrainClosesOnAHeroWhenItsBeamIsCut();
    testOrangeBeamsMultiplyTheHerosStepDistance();
    testStepDistanceIsResampledForEveryMovementAttempt();
    testOrangeStepsOnlyVisitTheirEndpoints();
    testOrangeStepsUseOrdinaryDestinationPushRules();
    testGreenAndOrangePowersComposeAtTheDestination();
    testOrangeStepDistanceAppliesToSlidesAndConveyors();
    testOrangeBeamsFollowTheSamePathsAsGreenBeams();
    testOrangeStepsUseLadderAndLilyPadEndpoints();
    testOrangeStepsRetainOriginPortalTravel();
    testOrangeStepsDoNotIncreasePassiveShoves();
    testOrangeWitchStepsSkipIntermediateUnitsAndTerrain();
    testScreenFilesKeepEmittersAsBeamRecords();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "beams: " << checks << " checks passed\n";
    return 0;
}
