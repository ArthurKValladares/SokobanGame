// Headless tests for beams of light: how the rules trace one, what it does
// to the heroes standing in it, and how an emitter is kept in a puzzle file.

#include "TestHarness.hpp"

#include "engine/Beams.hpp"
#include "engine/Puzzle.hpp"
#include "engine/Rules.hpp"
#include "engine/Solution.hpp"
#include "engine/StateDelta.hpp"
#include "engine/TileTypes.hpp"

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

Puzzle makePuzzle(const Layers& layers, CharacterType character = CharacterType::Rogue)
{
    return Puzzle::loadFromDefinition(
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

void testAllReceiversPowerEveryBeamColorAndOnlyAcceptGems()
{
    TEST("allReceiversPowerEveryBeamColorAndOnlyAcceptGems");
    const auto first = cell(4, 3), second = cell(5, 3);
    for (const auto color : { BeamColor::Green, BeamColor::Orange, BeamColor::Pink,
             BeamColor::Blue, BeamColor::Yellow, BeamColor::Red }) {
        Layers layers { { ".......", ".......", ".......", "......." },
            { "       ", " C     ", "       ", "       " } };
        place(layers, cell(0, 1), emitter(MoveDirection::Right, color));
        place(layers, first, TileType::Gem);
        place(layers, second, TileType::GemReceiver);
        const Puzzle puzzle = Puzzle::loadFromDefinition({
            .layers = layers,
            .plates = { { .cell = first, .tile = TileType::GemReceiver } },
            .character = CharacterType::Rogue,
        }, "gem power");
        const GameState before = rules::initialState(puzzle);
        CHECK(puzzle.gemReceivers().size() == 2);
        CHECK(rules::isGemReceiverActive(puzzle, before, first));
        CHECK(!rules::isGemReceiverActive(puzzle, before, second));
        CHECK(!rules::gemReceiversFilled(puzzle, before));
        CHECK(rules::traceBeams(puzzle, before).empty());
        CHECK(rules::heroAbilities(puzzle, before, 0) == before.players[0].abilities(puzzle.character()));

        GameState filled = before;
        filled.movables.push_back({ .id = 1000, .type = TileType::Gem, .cell = second });
        CHECK(rules::gemReceiversFilled(puzzle, filled));
        CHECK(rules::isPressurePlateActive(puzzle, filled, second));
        CHECK(rules::beamLights(rules::traceBeams(puzzle, filled), cell(1, 1), color));
        CHECK(rules::beamsChanged(puzzle, before, filled));
        CHECK(rules::pressurePlateActivityChanged(puzzle, before, filled));
        for (const auto wrong : { TileType::Rock, TileType::RoundRock, TileType::Crystal,
                 TileType::SkippingCrystal, TileType::Ice, TileType::TurretNorth }) {
            GameState other = filled;
            other.movables.back().type = wrong;
            CHECK(!rules::isGemReceiverActive(puzzle, other, second));
            CHECK(!rules::isPressurePlateActive(puzzle, other, second));
            CHECK(rules::traceBeams(puzzle, other).empty());
        }
        for (int condition = 0; condition < 3; ++condition) {
            GameState absent = filled;
            if (condition == 0) absent.movables.back().dead = true;
            if (condition == 1) absent.movables.back().fallen = true;
            if (condition == 2) ++absent.movables.back().cell.z;
            CHECK(!rules::gemReceiversFilled(puzzle, absent));
        }
        GameState occupied = before;
        occupied.players[0].cell = second;
        CHECK(!rules::isPressurePlateActive(puzzle, occupied, second));
        occupied.enemies.push_back({ .cell = second });
        CHECK(!rules::isPressurePlateActive(puzzle, occupied, second));
    }
}

void testPushingGemsSwitchesBeamsAndUndoRestoresTheirPower()
{
    TEST("pushingGemsSwitchesBeamsAndUndoRestoresTheirPower");
    Layers layers { { "......", "......", "......" },
        { "      ", "C     ", "      " } };
    place(layers, cell(0, 0), emitter(MoveDirection::Right));
    place(layers, cell(1, 1), TileType::Gem);
    place(layers, cell(2, 1), TileType::GemReceiver);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const auto on = rules::stepWithEvents(puzzle, before, MoveDirection::Right);
    CHECK(on.state.players[0].cell == cell(1, 1));
    CHECK(rules::isGemReceiverActive(puzzle, on.state, cell(2, 1)));
    CHECK(!rules::traceBeams(puzzle, on.state).empty());
    CHECK(on.pressurePlateActivityChanged);
    const auto off = rules::stepWithEvents(puzzle, on.state, MoveDirection::Right);
    CHECK(off.state.players[0].cell == cell(2, 1));
    const auto* gem = rules::movableAt(off.state, cell(3, 1));
    CHECK(gem != nullptr);
    if (gem) CHECK(gem->type == TileType::Gem);
    CHECK(rules::traceBeams(puzzle, off.state).empty());
    CHECK(off.pressurePlateActivityChanged);
    GameState restored = off.state;
    StateDelta::between(on.state, off.state).inverted().applyTo(restored);
    CHECK(restored == on.state);
    CHECK(rules::gemReceiversFilled(puzzle, restored));
    StateDelta::between(before, on.state).inverted().applyTo(restored);
    CHECK(restored == before);
    CHECK(rules::traceBeams(puzzle, restored).empty());
}

void testRemovingAGemWithdrawsGreenSupportAcrossThePuzzle()
{
    TEST("removingAGemWithdrawsGreenSupportAcrossThePuzzle");
    Layers layers { { "......", "......", "......", "......" },
        { "      ", " C    ", "      ", "   #  " } };
    place(layers, cell(0, 3), emitter(MoveDirection::Right));
    place(layers, cell(2, 1), TileType::Gem);
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = layers,
        .plates = { { .cell = cell(2, 1), .tile = TileType::GemReceiver } },
        .character = CharacterType::Rogue,
    }, "gem green support");
    GameState before = rules::initialState(puzzle);
    before.players.push_back({ .id = 50, .cell = cell(3, 3),
        .character = CharacterType::Rogue, .controller = 50 });
    CHECK(rules::heroesLostInTerrain(puzzle, before).empty());
    const auto off = rules::scopedStepWithEvents(puzzle, before, MoveDirection::Right,
        {}, { .actors = { before.players[0].id } });
    CHECK(!rules::gemReceiversFilled(puzzle, off.state));
    CHECK(off.state.players[1].dead);
    CHECK(off.state.players[1].cell == cell(3, 3));
    CHECK(!off.state.players[0].dead);
    CHECK(off.pressurePlateActivityChanged);
}

void testEmittersAreDirectionalPushableMachines()
{
    TEST("emittersAreDirectionalPushableMachines");
    for (const BeamColor color : { BeamColor::Green, BeamColor::Orange,
             BeamColor::Pink, BeamColor::Blue, BeamColor::Yellow, BeamColor::Red }) {
        for (std::size_t turns = 0; turns < directions.size(); ++turns) {
            const TileType tile = beamEmitterTile(color, static_cast<uint32_t>(turns));
            CHECK(tileTypeIsBeamEmitter(tile));
            CHECK(beamColorForTile(tile) == color);
            CHECK(beamEmitterOrientationQuarterTurns(tile) == turns);
            CHECK(rules::beamEmitterDirectionForTile(tile) == directions[turns]);
            CHECK(tileTypeIsMovableObject(tile));
            CHECK(tileTypeOccupiesBoardCell(tile));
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
    CHECK(beamColorFromName("pink") == BeamColor::Pink);
    CHECK(beamColorFromName("blue") == BeamColor::Blue);
    CHECK(beamColorFromName("yellow") == BeamColor::Yellow);
    CHECK(beamColorFromName("red") == BeamColor::Red);
    CHECK(!beamColorFromName("mauve"));
    CHECK(beamColorName(BeamColor::Green) == "green");
    CHECK(beamColorName(BeamColor::Orange) == "orange");
    CHECK(beamColorName(BeamColor::Pink) == "pink");
    CHECK(beamColorName(BeamColor::Blue) == "blue");
    CHECK(beamColorName(BeamColor::Yellow) == "yellow");
    CHECK(beamColorName(BeamColor::Red) == "red");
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
        const Puzzle puzzle = makePuzzle(layers);
        const GameState state = rules::initialState(puzzle);
        CHECK(rules::hasLiveBeamEmitter(state));
        const rules::BeamTrace trace = rules::traceBeams(puzzle, state);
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
    const Puzzle bare = makePuzzle({ { "..." }, { "C R" } });
    CHECK(!rules::hasLiveBeamEmitter(rules::initialState(bare)));
    CHECK(rules::traceBeams(bare, rules::initialState(bare)).empty());
    Layers layers { { "..." }, { "  Q" } };
    place(layers, cell(0, 0), emitter(MoveDirection::Right));
    const Puzzle puzzle = makePuzzle(layers);
    GameState state = rules::initialState(puzzle);
    state.movables[0].fallen = true;
    CHECK(!rules::hasLiveBeamEmitter(state));
    CHECK(rules::traceBeams(puzzle, state).empty());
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
    const Puzzle puzzle = makePuzzle(layers);
    const GameState state = rules::initialState(puzzle);
    const rules::BeamTrace trace = rules::traceBeams(puzzle, state);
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
        CHECK(rules::cellIsBeamTerrain(puzzle, state, lit.cell) == solid);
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
        const Puzzle puzzle = makePuzzle(layers);
        const GameState state = rules::initialState(puzzle);
        const rules::BeamTrace trace = rules::traceBeams(puzzle, state);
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
    const Puzzle gate = Puzzle::loadFromDefinition({
        .layers = gated,
        .gates = { Puzzle::Gate { .cell = cell(3, 0), .pressurePlates = { cell(5, 0) } } },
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
    const Puzzle lectern = makePuzzle(furnished);
    trace = rules::traceBeams(lectern, rules::initialState(lectern));
    CHECK(trace.segments[0].end == rules::BeamEnd::Blocked);
    CHECK(trace.segments[0].to == cell(3, 0));
    CHECK(!trace.segments[0].endMovable);
}

void testEveryBeamColorPassesThroughEveryTurretOrientation()
{
    TEST("everyBeamColorPassesThroughEveryTurretOrientation");
    for (const BeamColor color : { BeamColor::Green, BeamColor::Orange,
             BeamColor::Pink, BeamColor::Blue, BeamColor::Yellow, BeamColor::Red }) {
        for (const TileType turret : { TileType::TurretNorth, TileType::TurretEast,
                 TileType::TurretSouth, TileType::TurretWest }) {
            Layers layers { { "........", "........" }, { "        ", "Q       " } };
            place(layers, cell(0, 0), emitter(MoveDirection::Right, color));
            place(layers, cell(3, 0), turret);
            place(layers, cell(6, 0), TileType::Rock);
            const Puzzle puzzle = makePuzzle(layers);
            const GameState state = rules::initialState(puzzle);
            const auto trace = rules::traceBeams(puzzle, state);
            CHECK(trace.segments.size() == 1);
            if (trace.segments.size() != 1) continue;
            CHECK(trace.segments[0].end == rules::BeamEnd::Blocked);
            CHECK(trace.segments[0].to == cell(6, 0));
            CHECK(trace.segments[0].endMovable == movableAt(state, cell(6, 0)));
            CHECK(rules::beamLights(trace, cell(3, 0), color));
            CHECK(rules::beamLights(trace, cell(4, 0), color));
            CHECK(!rules::beamLights(trace, cell(6, 0), color));
        }
    }
}

void testFencesPassLightAndMirrorReflections()
{
    TEST("beams and magic mirror reflections cross fences on both legs");
    Layers layers { { "....", "....", "...." }, { "    ", "    ", " C 1" } };
    place(layers, cell(0, 2), emitter(MoveDirection::Right));
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = layers,
        .fences = { { cell(2, 2), TileType::FenceWest },
            { cell(3, 1), TileType::FenceNorth } },
    }, "fenced mirror");
    const auto state = rules::initialState(puzzle);
    const auto trace = rules::traceBeams(puzzle, state);
    CHECK(rules::beamLights(trace, cell(2, 2), BeamColor::Green));
    CHECK(rules::beamLights(trace, cell(3, 0), BeamColor::Green));
    const auto across = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(across.players[0].cell == cell(2, 2));
    CHECK(rules::step(puzzle, across, MoveDirection::Left).players[0].cell == cell(1, 2));
    const auto reflected = rules::activateMirrors(puzzle, state);
    CHECK(reflected && reflected->players[0].cell == cell(3, 0));
    if (reflected) {
        const auto down = rules::step(puzzle, *reflected, MoveDirection::Down);
        CHECK(down.players[0].cell == cell(3, 1));
        CHECK(rules::step(puzzle, down, MoveDirection::Up).players[0].cell == cell(3, 0));
    }

    TEST("beam teleports skip the fenced edge");
    for (const auto color : { BeamColor::Orange, BeamColor::Pink }) {
        Layers row { { "....." }, { " C  R" } };
        place(row, cell(0, 0), emitter(MoveDirection::Right, color));
        const auto jump = Puzzle::loadFromDefinition({
            .layers = row,
            .fences = { { cell(1, 0), TileType::FenceEast } },
        }, "jump over fence");
        const auto landed = rules::step(jump, rules::initialState(jump), MoveDirection::Right);
        CHECK(landed.players[0].cell == cell(3, 0));
    }
}

void testGreenFenceCrossingRequiresLightOnBothSides()
{
    TEST("only the green-lit edge of a fenced corner opens for the hero");
    Layers layers { { "....", "...." }, { "    ", " C  " } };
    place(layers, cell(0, 1), emitter(MoveDirection::Right));
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = layers,
        .fences = { { cell(2, 1), TileType::FenceWest },
            { cell(2, 1), TileType::FenceNorth } },
    }, "green fence");
    const auto start = rules::initialState(puzzle);
    auto inside = rules::step(puzzle, start, MoveDirection::Right);
    CHECK(inside.players[0].cell == cell(2, 1));
    CHECK(rules::step(puzzle, inside, MoveDirection::Up).players[0].cell == cell(2, 1));
    auto outside = start;
    outside.players[0].cell = cell(2, 0);
    CHECK(rules::step(puzzle, outside, MoveDirection::Down).players[0].cell == cell(2, 0));

    TEST("turning the beam away closes the edge without trapping the hero in terrain");
    inside.movables.front().quarterTurns = 1;
    const auto held = rules::step(puzzle, inside, MoveDirection::Left);
    CHECK(!held.players[0].dead && held.players[0].cell == cell(2, 1));
    CHECK(rules::step(puzzle, held, MoveDirection::Right).players[0].cell == cell(3, 1));
    for (const auto color : { BeamColor::Blue, BeamColor::Yellow, BeamColor::Red }) {
        auto other = start;
        other.movables.front().type = emitter(MoveDirection::Right, color);
        CHECK(rules::step(puzzle, other, MoveDirection::Right).players[0].cell == cell(1, 1));
    }

    TEST("a hero cannot shove another green-lit hero through a fence");
    auto pair = start;
    pair.players[0].cell = cell(2, 1);
    pair.players.push_back({ .id = 50, .cell = cell(3, 1),
        .character = CharacterType::Rogue, .controller = 50 });
    const auto shove = rules::scopedStep(puzzle, pair, MoveDirection::Left, {}, { .actors = { 50 } });
    CHECK(shove.players[0].cell == cell(2, 1));
    CHECK(shove.players[1].cell == cell(3, 1));
    const auto together = rules::step(puzzle, pair, MoveDirection::Left);
    CHECK(together.players[0].cell == cell(1, 1));
    CHECK(together.players[1].cell == cell(2, 1));

    TEST("green light lets a sliding hero keep momentum across a fence");
    Layers ice { { "...W." }, { " CI  " } };
    place(ice, cell(0, 0), emitter(MoveDirection::Right));
    const auto rink = Puzzle::loadFromDefinition({
        .layers = ice,
        .fences = { { cell(3, 0), TileType::FenceEast } },
    }, "green ice");
    const auto filled = rules::step(rink, rules::initialState(rink), MoveDirection::Right);
    const auto onIce = rules::step(rink, filled, MoveDirection::Right);
    CHECK(onIce.players[0].sliding == MoveDirection::Right);
    CHECK(rules::step(rink, onIce).players[0].cell == cell(4, 0));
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
            const Puzzle puzzle = makePuzzle(layers);
            const GameState state = rules::initialState(puzzle);
            const rules::BeamTrace trace = rules::traceBeams(puzzle, state);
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
    const Puzzle puzzle = makePuzzle(layers);
    GameState state = rules::initialState(puzzle);
    rules::BeamTrace trace = rules::traceBeams(puzzle, state);
    CHECK(trace.segments.size() == 2);
    CHECK(trace.segments[1].direction == MoveDirection::Up);
    state.movables[movableAt(state, cell(2, 1))].quarterTurns = 3; // now south-west
    trace = rules::traceBeams(puzzle, state);
    CHECK(trace.segments.size() == 2);
    CHECK(trace.segments[1].direction == MoveDirection::Down);
    state.movables[movableAt(state, cell(2, 1))].quarterTurns = 1; // north-east: its back
    trace = rules::traceBeams(puzzle, state);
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
        const Puzzle puzzle = makePuzzle(layers);
        GameState state = rules::initialState(puzzle);
        // Turned by hand as a rotator would, and back, to show a plain
        // mirror answers by where it faces now.
        const std::size_t first = movableAt(state, cell(1, 3));
        state.movables[first].quarterTurns = 2;
        CHECK(rules::traceBeams(puzzle, state).segments.front().end ==
            rules::BeamEnd::Blocked);
        state.movables[first].quarterTurns = 0;
        return rules::traceBeams(puzzle, state);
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
    const Puzzle puzzle = makePuzzle(layers);
    const GameState state = rules::initialState(puzzle);
    const rules::BeamTrace trace = rules::traceBeams(puzzle, state);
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
    const Puzzle portals = Puzzle::loadFromDefinition({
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
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    CHECK(rules::beamLights(rules::traceBeams(puzzle, before), cell(1, 0), BeamColor::Green));
    const rules::StepResult pushed =
        rules::stepWithEvents(puzzle, before, MoveDirection::Right);
    CHECK(pushed.state.players[0].cell == cell(1, 1));
    CHECK(pushed.state.movables[0].cell == cell(2, 1));
    const rules::BeamTrace after = rules::traceBeams(puzzle, pushed.state);
    CHECK(!rules::beamLights(after, cell(1, 0), BeamColor::Green));
    CHECK(rules::beamLights(after, cell(2, 0), BeamColor::Green));
    // Moving a beam is a change the whole board has to hear about.
    CHECK(pushed.pressurePlateActivityChanged);
    CHECK(rules::beamsChanged(puzzle, before, pushed.state));

    // A hero walking through a beam changes nothing about it.
    Layers crossing { { "....." }, { " C   " } };
    place(crossing, cell(0, 0), emitter(MoveDirection::Right));
    const Puzzle open = makePuzzle(crossing);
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
    const Puzzle puzzle = makePuzzle(layers);
    GameState state = rules::initialState(puzzle);
    const rules::BeamTrace trace = rules::traceBeams(puzzle, state);
    CHECK(rules::beamAdmitsHero(trace, cell(1, 1), cell(2, 1)));
    CHECK(rules::beamAdmitsHero(puzzle, state, cell(1, 1), cell(2, 1)));
    // Not from outside the beam, and not into terrain it does not cross.
    CHECK(!rules::beamAdmitsHero(trace, cell(1, 0), cell(2, 0)));
    CHECK(!rules::beamAdmitsHero(trace, cell(1, 0), cell(2, 1)));
    CHECK(!rules::beamAdmitsHero(trace, cell(2, 1), cell(2, 0)));
    // Open floor is nobody's to admit: it needs no power.
    CHECK(!rules::beamAdmitsHero(trace, cell(1, 1), cell(1, 0)));

    // In, through and out the far side, one step at a time.
    for (int x = 2; x <= 4; ++x) {
        state = rules::step(puzzle, state, MoveDirection::Right);
        CHECK(state.players[0].cell == cell(x, 1));
        CHECK(!state.players[0].dead);
    }
    // Back in, then try to leave sideways into rock the beam does not light.
    state = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(3, 1));
    for (const MoveDirection sideways : { MoveDirection::Up, MoveDirection::Down }) {
        const GameState held = rules::step(puzzle, state, sideways);
        CHECK(held.players[0].cell == cell(3, 1));
        CHECK(!held.players[0].dead);
    }

    // The same wall with no beam through it is a wall.
    const Puzzle dark = makePuzzle({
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
    const Puzzle puzzle2 = makePuzzle(beside);
    const GameState stopped =
        rules::step(puzzle2, rules::initialState(puzzle2), MoveDirection::Right);
    CHECK(stopped.players[0].cell == cell(1, 0));

    // Units a hero pushes have no such power: a rock in the beam meets the
    // wall and the push fails.
    Layers pushing { { "....." }, { " CR# " } };
    place(pushing, cell(0, 0), emitter(MoveDirection::Right));
    const Puzzle puzzle3 = makePuzzle(pushing);
    const GameState shoved =
        rules::step(puzzle3, rules::initialState(puzzle3), MoveDirection::Right);
    CHECK(shoved.players[0].cell == cell(1, 0));

    // A beam a mirror has turned carries a hero round the corner it turns.
    Layers turned {
        { ".....", ".....", "....." },
        { "  #  ", "  #  ", "   C " },
    };
    place(turned, cell(0, 2), emitter(MoveDirection::Right));
    place(turned, cell(2, 2), TileType::MagicMirrorNorthWest);
    const Puzzle puzzle4 = makePuzzle(turned);
    GameState climbing = rules::initialState(puzzle4);
    CHECK(rules::traceBeams(puzzle4, climbing).segments.size() == 2);
    // The hero starts beside the mirror, off the beam, and cannot enter the
    // wall; from the lit cell under it there is no way either, since the
    // mirror fills that cell. Put the hero in the lit wall and walk it out.
    climbing.players[0].cell = cell(2, 1);
    CHECK(rules::heroesLostInTerrain(puzzle4, climbing).empty());
    climbing = rules::step(puzzle4, climbing, MoveDirection::Up);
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
    const Puzzle puzzle = makePuzzle(layers);
    GameState state = rules::initialState(puzzle);
    CHECK(rules::traceBeams(puzzle, state).segments.size() == 2);
    // In along one beam, then up and down the other: any green light the
    // hero stands in will do, and any terrain green light is in.
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(2, 2));
    state = rules::step(puzzle, state, MoveDirection::Up);
    CHECK(state.players[0].cell == cell(2, 1));
    state = rules::step(puzzle, state, MoveDirection::Down);
    state = rules::step(puzzle, state, MoveDirection::Down);
    CHECK(state.players[0].cell == cell(2, 3));
    CHECK(!state.players[0].dead);
    // The row's beam does not reach here, and the wall this one lights is
    // behind: sideways is open floor, which needs no power.
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 3));

    // A hero another hero shoves is moved, and does not move itself: the
    // wall its own step would enter stops the shove.
    Layers shoving { { "....." }, { " C # " } };
    place(shoving, cell(0, 0), emitter(MoveDirection::Right));
    const Puzzle puzzle2 = makePuzzle(shoving);
    GameState pair = rules::initialState(puzzle2);
    pair.players.push_back({ .id = 50, .cell = cell(2, 0),
        .character = CharacterType::Rogue, .controller = 50 });
    CHECK(rules::beamAdmitsHero(puzzle2, pair, cell(2, 0), cell(3, 0)));
    const GameState held = rules::scopedStep(
        puzzle2, pair, MoveDirection::Right, {}, { .actors = { pair.players[0].id } });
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
        puzzle2, roomy, MoveDirection::Right, {}, { .actors = { roomy.players[0].id } });
    CHECK(moved.players[0].cell == cell(1, 0));
    CHECK(moved.players[1].cell == cell(2, 0));
    // Taking the step themselves, both walk on, the second into the wall.
    const GameState together = rules::step(puzzle2, pair, MoveDirection::Right);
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
    //   row 3:  . . # .        blocks that hero's shared downward input
    Layers layers {
        { "....", "....", "....", "...." },
        { " Q  ", " R  ", "  # ", "  # " },
    };
    place(layers, cell(0, 2), emitter(MoveDirection::Right));
    const Puzzle puzzle = makePuzzle(layers);
    GameState state = rules::initialState(puzzle);
    state.players.push_back({ .id = 50, .cell = cell(2, 2),
        .character = CharacterType::Rogue, .controller = 50 });
    CHECK(rules::heroesLostInTerrain(puzzle, state).empty());
    // A step that leaves the beam alone leaves the hero alone.
    const GameState waited = rules::step(puzzle, state);
    CHECK(!waited.players[1].dead);
    CHECK(waited == state);

    // The other hero pushes the rock down into the beam.
    const rules::StepResult cut = rules::stepWithEvents(puzzle, state, MoveDirection::Down);
    CHECK(cut.state.movables[movableAt(cut.state, cell(1, 2))].type == TileType::Rock);
    CHECK(cut.state.players[0].cell == cell(1, 1));
    CHECK(!rules::beamLights(rules::traceBeams(puzzle, cut.state), cell(2, 2), BeamColor::Green));
    CHECK(cut.state.players[1].dead);
    CHECK(cut.state.players[1].cell == cell(2, 2));
    CHECK(!cut.state.players[0].dead);
    CHECK(cut.pressurePlateActivityChanged);
    CHECK(rules::heroesLostInTerrain(puzzle, cut.state).empty()); // the dead are not asked again

    // The same when only the pusher is in the action's scope: the hero in
    // the wall is scenery to it, and dies of it all the same.
    const rules::StepResult scoped = rules::scopedStepWithEvents(
        puzzle, state, MoveDirection::Down, {}, { .actors = { state.players[0].id } });
    CHECK(scoped.state.players[1].dead);
    CHECK(scoped.state == cut.state);

    // An emitter that sinks, turns away or is pushed aside does the same.
    GameState turned = state;
    turned.movables[movableAt(turned, cell(0, 2))].quarterTurns = 1;
    CHECK(rules::heroesLostInTerrain(puzzle, turned) == std::vector<std::size_t> { 1 });
    CHECK(rules::step(puzzle, turned).players[1].dead);
    GameState sunk = state;
    sunk.movables[movableAt(sunk, cell(0, 2))].fallen = true;
    CHECK(rules::heroesLostInTerrain(puzzle, sunk) == std::vector<std::size_t> { 1 });

    // Heroes on open ground are never the beam's to lose.
    GameState outside = state;
    outside.players[1].cell = cell(3, 2);
    outside.movables[movableAt(outside, cell(0, 2))].fallen = true;
    CHECK(rules::heroesLostInTerrain(puzzle, outside).empty());
}

Layers bluePushLayers(int count, int rocks = 0)
{
    Layers layers(2, std::vector<std::string>(5, std::string(9, ' ')));
    layers[0] = std::vector<std::string>(5, std::string(9, '.'));
    place(layers, cell(1, 2), TileType::Player);
    if (count >= 1) place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Blue));
    if (count >= 2) place(layers, cell(1, 4), emitter(MoveDirection::Up, BeamColor::Blue));
    if (count >= 3) place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Blue));
    for (int rock = 0; rock < rocks; ++rock) place(layers, cell(2 + rock, 2), TileType::Rock);
    return layers;
}

void testBlueBeamsAddToEachHerosExistingPushPower()
{
    TEST("blueBeamsAddToEachHerosExistingPushPower");
    for (const CharacterType character : { CharacterType::Lorekeeper,
             CharacterType::Rogue, CharacterType::Knight, CharacterType::Thief,
             CharacterType::Witch, CharacterType::Bard, CharacterType::Cleric,
             CharacterType::Ranger, CharacterType::Druid }) {
        for (int count = 0; count <= 3; ++count) {
            const Puzzle puzzle = makePuzzle(bluePushLayers(count), character);
            GameState before = rules::initialState(puzzle);
            before.players[0].character = character;
            for (const uint8_t grants : { uint8_t { 0 }, uint8_t { 2 },
                     CharacterAbilityGrants::unlimitedPush }) {
                before.players[0].abilityGrants.pushPower = grants;
                const auto ordinary = before.players[0].abilities(puzzle.character());
                const auto effective = rules::heroAbilities(puzzle, before, 0);
                CHECK(effective.pushPower ==
                    (ordinary.pushPower == CharacterAbilities::unlimitedPush
                        ? CharacterAbilities::unlimitedPush : ordinary.pushPower + count));
                CHECK(effective.stepDistance == 1);
                CHECK((effective.flags & ordinary.flags) == ordinary.flags);
                if (count != 0) CHECK(effective.has(CharacterAbility::PushEnemy));
                // The light is computed from the live board, never saved as a grant.
                CHECK(before.players[0].abilityGrants.pushPower == grants);
                CHECK(before.players[0].abilities(puzzle.character()) == ordinary);
            }
        }
    }
}

void testBluePowerRaisesTheActualPushLimitAndExpiresOutsideTheLight()
{
    TEST("bluePowerRaisesTheActualPushLimitAndExpiresOutsideTheLight");
    for (const CharacterType character : { CharacterType::Rogue,
             CharacterType::Cleric, CharacterType::Knight }) {
        for (int count = 0; count <= 3; ++count) {
            for (int rocks = 1; rocks <= 5; ++rocks) {
                const Puzzle puzzle = makePuzzle(bluePushLayers(count, rocks), character);
                GameState before = rules::initialState(puzzle);
                before.players[0].character = character;
                const int capacity = rules::heroAbilities(puzzle, before, 0).pushPower;
                const bool pushes = rocks <= capacity;
                const GameState after = rules::step(puzzle, before, MoveDirection::Right);
                CHECK(after.players[0].cell == cell(pushes ? 2 : 1, 2));
                CHECK(!after.players[0].dead);
                for (int rock = 0; rock < rocks; ++rock) {
                    CHECK(after.movables[movableAt(before, cell(2 + rock, 2))].cell ==
                        cell(2 + rock + (pushes ? 1 : 0), 2));
                }
            }
        }
    }

    const Puzzle puzzle = makePuzzle(bluePushLayers(1, 2));
    const GameState before = rules::initialState(puzzle);
    const GameState pushed = rules::step(puzzle, before, MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(2, 2));
    CHECK(rules::heroAbilities(puzzle, pushed, 0).pushPower == 1);
    const GameState blocked = rules::step(puzzle, pushed, MoveDirection::Right);
    CHECK(blocked.players[0].cell == pushed.players[0].cell);
    CHECK(blocked.movables == pushed.movables);
    CHECK(blocked.players[0].abilityGrants == before.players[0].abilityGrants);

    // An intervening rock, a rotated emitter, or a sunken/destroyed emitter
    // withdraws the power immediately, without changing any saved ability.
    for (int interruption = 0; interruption < 4; ++interruption) {
        GameState dark = before;
        const std::size_t source = movableAt(dark, cell(1, 0));
        if (interruption == 0) dark.movables.push_back({ .type = TileType::Rock, .cell = cell(1, 1) });
        if (interruption == 1) dark.movables[source].quarterTurns = 1;
        if (interruption == 2) dark.movables[source].fallen = true;
        if (interruption == 3) dark.movables[source].dead = true;
        CHECK(rules::beamsChanged(puzzle, before, dark));
        CHECK(rules::heroAbilities(puzzle, dark, 0).pushPower == 1);
        CHECK(rules::step(puzzle, dark, MoveDirection::Right).players[0].cell == cell(1, 2));
    }
}

void testBluePowerCanPushAnEnemyOrAnIndependentlyControlledHero()
{
    TEST("bluePowerCanPushAnEnemyOrAnIndependentlyControlledHero");
    for (const bool enemy : { false, true }) {
        Layers layers = bluePushLayers(1);
        place(layers, cell(2, 2), enemy ? TileType::Enemy : TileType::Knight);
        const Puzzle puzzle = makePuzzle(layers, CharacterType::Cleric);
        GameState before = rules::initialState(puzzle);
        before.players[0].character = CharacterType::Cleric;
        const auto after = rules::scopedStepWithEvents(puzzle, before, MoveDirection::Right,
            {}, { .actors = { before.players[0].id } });
        CHECK(after.state.players[0].cell == cell(2, 2));
        CHECK(!after.state.players[0].dead);
        if (enemy) {
            CHECK(after.state.enemies[0].cell == cell(3, 2));
        } else {
            CHECK(after.state.players[1].cell == cell(3, 2));
            CHECK(after.playerPushedAlly);
        }
    }
}

void testBlueAndOrangePowerComposeWithoutChangingPinkOccupancyRules()
{
    TEST("blueAndOrangePowerComposeWithoutChangingPinkOccupancyRules");
    Layers layers = bluePushLayers(1);
    place(layers, cell(1, 4), emitter(MoveDirection::Up, BeamColor::Orange));
    place(layers, cell(3, 2), TileType::Rock);
    place(layers, cell(4, 2), TileType::Rock);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const auto abilities = rules::heroAbilities(puzzle, before, 0);
    CHECK(abilities.pushPower == 2);
    CHECK(abilities.stepDistance == 2);
    const GameState after = rules::step(puzzle, before, MoveDirection::Right);
    CHECK(after.players[0].cell == cell(3, 2));
    CHECK(after.movables[movableAt(before, cell(3, 2))].cell == cell(4, 2));
    CHECK(after.movables[movableAt(before, cell(4, 2))].cell == cell(5, 2));

    // Even an arbitrarily strong blue boost cannot turn a pink teleport
    // into a shove of the organic hero occupying its terminal tile.
    Layers pink = bluePushLayers(2);
    place(pink, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
    place(pink, cell(7, 2), TileType::Knight);
    place(pink, cell(8, 2), TileType::Rock);
    const Puzzle pinkPuzzle = makePuzzle(pink);
    const GameState pinkBefore = rules::initialState(pinkPuzzle);
    const auto blocked = rules::scopedStepWithEvents(pinkPuzzle, pinkBefore,
        MoveDirection::Right, {}, { .actors = { pinkBefore.players[0].id } });
    CHECK(blocked.state.players == pinkBefore.players);
    CHECK(blocked.state.movables == pinkBefore.movables);
    CHECK(!blocked.playerPushedAlly);
}

void testBlueBeamsGrantCarryCapacityOnlyWhileTheyLightTheCarrier()
{
    TEST("blueBeamsGrantCarryCapacityOnlyWhileTheyLightTheCarrier");
    Layers layers = bluePushLayers(1);
    layers.resize(4, std::vector<std::string>(5, std::string(9, ' ')));
    place(layers, cell(1, 2, 2), TileType::Rock);
    place(layers, cell(1, 2, 3), TileType::Rock);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const GameState carried = rules::step(puzzle, before, MoveDirection::Down);
    CHECK(carried.players[0].cell == cell(1, 3));
    CHECK(!carried.players[0].dead);
    CHECK(carried.movables[movableAt(before, cell(1, 2, 2))].cell == cell(1, 3, 2));
    CHECK(carried.movables[movableAt(before, cell(1, 2, 3))].cell == cell(1, 3, 3));

    const GameState outside = rules::step(puzzle, carried, MoveDirection::Right);
    CHECK(outside.players[0].cell == cell(2, 3));
    CHECK(outside.players[0].dead);
}

Puzzle::Definition redGateDefinition(Vec3 color = { 1, 0, 0 }, bool lit = true,
    bool startOpen = false, bool enemyGate = false,
    CharacterType character = CharacterType::Rogue)
{
    Puzzle::Definition definition;
    definition.layers = Layers(2, std::vector<std::string>(5, std::string(9, ' ')));
    definition.layers[0] = std::vector<std::string>(5, std::string(9, '.'));
    place(definition.layers, cell(1, 2), TileType::Player);
    place(definition.layers, cell(2, 2), enemyGate ? TileType::EnemyGate : TileType::Gate);
    if (lit) place(definition.layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Red));
    if (enemyGate) place(definition.layers, cell(8, 4), TileType::Enemy);
    definition.gates = { { .cell = cell(2, 2), .color = color,
        .startOpen = startOpen, .enemyGate = enemyGate } };
    definition.character = character;
    return definition;
}

Puzzle redGateRoom(Vec3 color = { 1, 0, 0 }, bool lit = true,
    bool startOpen = false, bool enemyGate = false,
    CharacterType character = CharacterType::Rogue)
{
    return Puzzle::loadFromDefinition(
        redGateDefinition(color, lit, startOpen, enemyGate, character), "red gate room");
}

void testRedUnlocksOneGateWithoutMovingAndRequiresAnotherAttemptToEnter()
{
    TEST("redUnlocksOneGateWithoutMovingAndRequiresAnotherAttemptToEnter");
    for (const auto character : { CharacterType::Rogue, CharacterType::Knight,
             CharacterType::Thief, CharacterType::Druid, CharacterType::Witch,
             CharacterType::Cleric, CharacterType::Bard, CharacterType::Ranger }) {
        const Puzzle puzzle = redGateRoom({ 1, 0, 0 }, true, false, false, character);
        const auto before = rules::initialState(puzzle);
        CHECK(!rules::isGateOpen(puzzle, before, puzzle.gates()[0]));
        CHECK(rules::heroAbilities(puzzle, before, 0).unlocksRedGates);
        const auto opened = rules::stepWithEvents(puzzle, before, MoveDirection::Right,
            { .playerMove = 3 });
        CHECK(opened.state.players[0].cell == before.players[0].cell);
        CHECK(opened.state.players[0].facing == MoveDirection::Right);
        CHECK(opened.state.unlockedGates == std::vector<GridPosition3> { cell(2, 2) });
        CHECK(rules::isGateOpen(puzzle, opened.state, puzzle.gates()[0]));
        CHECK(opened.pressurePlateActivityChanged);
        CHECK(rules::cellAllowsEntity(puzzle, opened.state, cell(2, 2)));
        const auto entered = rules::step(puzzle, opened.state, MoveDirection::Right);
        CHECK(entered.players[0].cell == cell(2, 2));
        CHECK(rules::isGateOpen(puzzle, entered, puzzle.gates()[0]));
        // Withdrawing the light cannot undo the unlocked gate. A moving
        // Bard can carry the emitter along, so turn the source off explicitly.
        auto dark = entered;
        dark.movables[0].dead = true;
        CHECK(!rules::heroAbilities(puzzle, dark, 0).unlocksRedGates);
        CHECK(rules::isGateOpen(puzzle, dark, puzzle.gates()[0]));
        auto undone = opened.state;
        StateDelta::between(before, opened.state).inverted().applyTo(undone);
        CHECK(undone == before);
    }
}

void testRedSelectsRedRegularGatesAndLeavesOpenGatesAsOrdinarySteps()
{
    TEST("redSelectsRedRegularGatesAndLeavesOpenGatesAsOrdinarySteps");
    for (const Vec3 color : { Vec3 { 1, 0, 0 }, Vec3 { .4f, .05f, .03f },
             Vec3 { 1, .72f, .12f }, Vec3 { 1, .04f, .8f }, Vec3 { 0, 1, 0 },
             Vec3 { 0, 0, 1 }, Vec3 { 1, 1, 1 }, Vec3 {} }) {
        const Puzzle puzzle = redGateRoom(color);
        const auto before = rules::initialState(puzzle);
        const auto after = rules::step(puzzle, before, MoveDirection::Right);
        const bool red = color.x > 0 && color.y < .1f && color.z < .1f;
        CHECK(rules::redBeamCanUnlockGate(puzzle.gates()[0]) == red);
        CHECK(after.unlockedGates.size() == (red ? 1 : 0));
        CHECK(after.players[0].cell == before.players[0].cell);
        CHECK(rules::isGateOpen(puzzle, after, puzzle.gates()[0]) == red);
    }
    for (const bool enemyGate : { false, true }) {
        const Puzzle puzzle = redGateRoom({ 1, 0, 0 }, false, false, enemyGate);
        const auto before = rules::initialState(puzzle);
        CHECK(rules::step(puzzle, before, MoveDirection::Right).unlockedGates.empty());
    }
    const Puzzle enemy = redGateRoom({ 1, 0, 0 }, true, false, true);
    CHECK(rules::step(enemy, rules::initialState(enemy), MoveDirection::Right).unlockedGates.empty());
    const Puzzle open = redGateRoom({ 1, 0, 0 }, true, true);
    const auto entered = rules::step(open, rules::initialState(open), MoveDirection::Right);
    CHECK(entered.players[0].cell == cell(2, 2));
    CHECK(entered.unlockedGates.empty());
}

void testRedNeedsLivePowerAndDirectInput()
{
    TEST("redNeedsLivePowerAndDirectInput");
    const Puzzle puzzle = redGateRoom();
    const auto before = rules::initialState(puzzle);
    for (const bool slide : { false, true }) {
        auto state = before;
        if (slide) state.players[0].sliding = MoveDirection::Right;
        else state.movables[0].quarterTurns = 1;
        const auto after = rules::step(puzzle, state, slide ? std::nullopt
            : std::optional(MoveDirection::Right));
        CHECK(after.unlockedGates.empty());
        CHECK(after.players[0].cell == before.players[0].cell);
    }
    auto frozenDefinition = redGateDefinition();
    frozenDefinition.lockPlates = { { .cell = cell(1, 2), .startEnabled = true } };
    frozenDefinition.plates = { { .cell = cell(1, 2), .tile = TileType::LockPlate } };
    const auto frozen = Puzzle::loadFromDefinition(frozenDefinition, "red locked hero");
    CHECK(rules::step(frozen, rules::initialState(frozen), MoveDirection::Right).unlockedGates.empty());
}

void testRedUsesTheOrangeDestinationAndDropsGateRidersNormally()
{
    TEST("redUsesTheOrangeDestinationAndDropsGateRidersNormally");
    auto definition = redGateDefinition();
    place(definition.layers, cell(2, 2), TileType::Wall);
    place(definition.layers, cell(3, 2), TileType::Gate);
    definition.gates[0].cell = cell(3, 2);
    place(definition.layers, cell(1, 4), emitter(MoveDirection::Up, BeamColor::Orange));
    const auto longStep = Puzzle::loadFromDefinition(definition, "red long step");
    const auto before = rules::initialState(longStep);
    const auto unlocked = rules::step(longStep, before, MoveDirection::Right);
    CHECK(unlocked.players[0].cell == before.players[0].cell);
    CHECK(unlocked.unlockedGates == std::vector<GridPosition3> { cell(3, 2) });
    CHECK(rules::step(longStep, unlocked, MoveDirection::Right).players[0].cell == cell(3, 2));

    definition = redGateDefinition();
    definition.layers.resize(3, std::vector<std::string>(5, std::string(9, ' ')));
    place(definition.layers, cell(2, 2, 2), TileType::Rock);
    const auto support = Puzzle::loadFromDefinition(definition, "red gate support");
    const auto supported = rules::initialState(support);
    const auto dropped = rules::step(support, supported, MoveDirection::Right);
    CHECK(dropped.players[0].cell == supported.players[0].cell);
    CHECK(dropped.movables[movableAt(supported, cell(2, 2, 2))].cell == cell(2, 2));
    CHECK(rules::isGateOpen(support, dropped, support.gates()[0]));
}

void testRedCannotUnlockDuringAConveyorRideOrPinkTeleport()
{
    TEST("redCannotUnlockDuringAConveyorRideOrPinkTeleport");
    auto definition = redGateDefinition();
    place(definition.layers, cell(1, 2), TileType::ConveyorRight);
    place(definition.layers, cell(1, 3), TileType::Player);
    const auto conveyor = Puzzle::loadFromDefinition(definition, "red passive gate attempt");
    auto rider = rules::initialState(conveyor);
    rider.players[0].cell = cell(1, 2);
    const auto carried = rules::step(conveyor, rider);
    CHECK(carried.players[0].cell == rider.players[0].cell);
    CHECK(carried.unlockedGates.empty());
    definition = redGateDefinition();
    place(definition.layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
    const auto pink = Puzzle::loadFromDefinition(definition, "red and pink gate attempt");
    const auto before = rules::initialState(pink);
    const auto blocked = rules::step(pink, before, MoveDirection::Right);
    CHECK(blocked.players == before.players);
    CHECK(blocked.unlockedGates.empty());
}

void testRedUnlockOverridesAnInvertedGatesLinkedSignal()
{
    TEST("redUnlockOverridesAnInvertedGatesLinkedSignal");
    auto definition = redGateDefinition({ 1, 0, 0 }, true, true);
    place(definition.layers, cell(8, 0), TileType::Rock);
    definition.plates = { { .cell = cell(8, 0), .tile = TileType::PressurePlate } };
    definition.gates[0].pressurePlates = { cell(8, 0) };
    const auto puzzle = Puzzle::loadFromDefinition(definition, "red inverted gate");
    const auto before = rules::initialState(puzzle);
    CHECK(!rules::isGateOpen(puzzle, before, puzzle.gates()[0]));
    const auto after = rules::step(puzzle, before, MoveDirection::Right);
    CHECK(after.players[0].cell == before.players[0].cell);
    CHECK(after.unlockedGates.size() == 1);
    CHECK(rules::isGateOpen(puzzle, after, puzzle.gates()[0]));
}

Layers yellowBreakLayers(TileType stone = TileType::Rock, bool blocked = true)
{
    Layers layers(2, std::vector<std::string>(5, std::string(9, ' ')));
    layers[0] = std::vector<std::string>(5, std::string(9, '.'));
    place(layers, cell(1, 2), TileType::Player);
    place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Yellow));
    place(layers, cell(2, 2), stone);
    if (blocked) place(layers, cell(3, 2), TileType::Wall);
    return layers;
}

void testYellowPushesBeforeBreakingAllFourStoneTypes()
{
    TEST("yellowPushesBeforeBreakingAllFourStoneTypes");
    for (const TileType type : { TileType::Rock, TileType::RoundRock,
             TileType::Crystal, TileType::SkippingCrystal }) {
        for (const bool blocked : { false, true }) {
            const Puzzle puzzle = makePuzzle(yellowBreakLayers(type, blocked));
            const GameState before = rules::initialState(puzzle);
            const std::size_t stone = movableAt(before, cell(2, 2));
            CHECK(rules::heroAbilities(puzzle, before, 0).breaksStones);
            CHECK(!before.players[0].abilities(puzzle.character()).breaksStones);
            const GameState after = rules::step(puzzle, before, MoveDirection::Right);
            CHECK(after.players[0].cell == cell(blocked ? 1 : 2, 2));
            CHECK(!after.players[0].dead);
            CHECK(after.movables[stone].dead == blocked);
            CHECK(after.movables[stone].cell == cell(blocked ? 2 : 3, 2));
            CHECK(after.movables[stone].type == type);
            CHECK(after.players[0].abilityGrants == before.players[0].abilityGrants);
            GameState undone = after;
            StateDelta::between(before, after).inverted().applyTo(undone);
            CHECK(undone == before);
        }
    }
}

void testYellowBreaksForHeroesWithoutPushPowerAndOnlyTheNearestStone()
{
    TEST("yellowBreaksForHeroesWithoutPushPowerAndOnlyTheNearestStone");
    for (const CharacterType character : { CharacterType::Cleric,
             CharacterType::Thief, CharacterType::Druid }) {
        const Puzzle puzzle = makePuzzle(yellowBreakLayers(), character);
        GameState before = rules::initialState(puzzle);
        before.players[0].character = character;
        CHECK(rules::heroAbilities(puzzle, before, 0).pushPower == 0);
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.players[0].cell == before.players[0].cell);
        CHECK(!after.players[0].dead);
        CHECK(after.movables[movableAt(before, cell(2, 2))].dead);
    }
    for (const bool strong : { false, true }) {
        Layers layers = yellowBreakLayers();
        place(layers, cell(3, 2), TileType::Crystal);
        if (strong) place(layers, cell(4, 2), TileType::Wall);
        const Puzzle puzzle = makePuzzle(layers,
            strong ? CharacterType::Knight : CharacterType::Rogue);
        const GameState before = rules::initialState(puzzle);
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.players[0].cell == before.players[0].cell);
        CHECK(after.movables[movableAt(before, cell(2, 2))].dead);
        const auto& farther = after.movables[movableAt(before, cell(3, 2))];
        CHECK(!farther.dead);
        CHECK(farther.cell == cell(3, 2));
    }
}

void testYellowBreakingFinishesTheWalkingAttemptWithoutEnteringTheClearedTile()
{
    TEST("yellowBreakingFinishesTheWalkingAttemptWithoutEnteringTheClearedTile");
    const Puzzle puzzle = makePuzzle(yellowBreakLayers());
    const GameState before = rules::initialState(puzzle);
    const GameState broken = rules::step(puzzle, before, MoveDirection::Right,
        { .playerMove = 3 });
    CHECK(broken.players[0].cell == before.players[0].cell);
    CHECK(!broken.players[0].dead);
    CHECK(broken.players[0].facing == MoveDirection::Right);
    CHECK(broken.movables[movableAt(before, cell(2, 2))].dead);
    // Entering the newly empty tile requires a separate movement attempt.
    const GameState entered = rules::step(puzzle, broken, MoveDirection::Right);
    CHECK(entered.players[0].cell == cell(2, 2));
    CHECK(!entered.players[0].dead);
}

void testYellowPowerIsLiveAndDoesNotBreakNonStoneUnits()
{
    TEST("yellowPowerIsLiveAndDoesNotBreakNonStoneUnits");
    const Puzzle puzzle = makePuzzle(yellowBreakLayers());
    const GameState before = rules::initialState(puzzle);
    for (int interruption = 0; interruption < 4; ++interruption) {
        GameState dark = before;
        const std::size_t source = movableAt(dark, cell(1, 0));
        if (interruption == 0) dark.movables.push_back({ .type = TileType::Rock, .cell = cell(1, 1) });
        if (interruption == 1) dark.movables[source].quarterTurns = 1;
        if (interruption == 2) dark.movables[source].fallen = true;
        if (interruption == 3) dark.movables[source].dead = true;
        CHECK(!rules::heroAbilities(puzzle, dark, 0).breaksStones);
        CHECK(rules::step(puzzle, dark, MoveDirection::Right).players[0].cell == cell(1, 2));
        CHECK(!rules::step(puzzle, dark, MoveDirection::Right).movables[
            movableAt(before, cell(2, 2))].dead);
    }
    Layers leave = yellowBreakLayers();
    place(leave, cell(2, 2), TileType::Air);
    place(leave, cell(3, 2), TileType::Rock);
    place(leave, cell(4, 2), TileType::Wall);
    const Puzzle leaving = makePuzzle(leave);
    const GameState outside = rules::step(leaving, rules::initialState(leaving), MoveDirection::Right);
    CHECK(outside.players[0].cell == cell(2, 2));
    CHECK(!rules::heroAbilities(leaving, outside, 0).breaksStones);
    CHECK(rules::step(leaving, outside, MoveDirection::Right).movables == outside.movables);
    for (const TileType type : { TileType::Gem, TileType::Ice, TileType::RobotNorth,
             TileType::PlainMirrorNorthWest, TileType::TurretNorth,
             TileType::BeamEmitterBlueNorth }) {
        const Puzzle nonStone = makePuzzle(yellowBreakLayers(type), CharacterType::Cleric);
        GameState state = rules::initialState(nonStone);
        state.players[0].character = CharacterType::Cleric;
        const GameState after = rules::scopedStep(nonStone, state, MoveDirection::Right,
            {}, { .actors = { state.players[0].id } });
        CHECK(after.players[0].cell == cell(1, 2));
        CHECK(!after.movables[movableAt(state, cell(2, 2))].dead);
    }
}

void testYellowOnlyBreaksOnInputDrivenWalking()
{
    TEST("yellowOnlyBreaksOnInputDrivenWalking");
    for (const bool conveyor : { false, true }) {
        Layers layers = yellowBreakLayers();
        if (conveyor) {
            place(layers, cell(0, 1), TileType::Player);
            place(layers, cell(1, 2), TileType::ConveyorRight);
        }
        const Puzzle puzzle = makePuzzle(layers);
        GameState state = rules::initialState(puzzle);
        state.players[0].cell = cell(1, 2);
        if (!conveyor) state.players[0].sliding = MoveDirection::Right;
        const GameState after = rules::step(puzzle, state);
        CHECK(after.players[0].cell == cell(1, 2));
        CHECK(!after.movables[movableAt(state, cell(2, 2))].dead);
    }
}

void testYellowRespectsLockedHeroesAndBreaksLockedStones()
{
    TEST("yellowRespectsLockedHeroesAndBreaksLockedStones");
    for (const bool lockHero : { false, true }) {
        const GridPosition3 locked = cell(lockHero ? 1 : 2, 2);
        const Puzzle puzzle = Puzzle::loadFromDefinition({
            .layers = yellowBreakLayers(TileType::Rock, false),
            .lockPlates = { { .cell = locked, .startEnabled = true } },
            .plates = { { .cell = locked, .tile = TileType::LockPlate } },
        }, "yellow locked unit");
        const GameState before = rules::initialState(puzzle);
        CHECK(rules::isUnitLocked(puzzle, before, locked));
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.players[0].cell == before.players[0].cell);
        CHECK(after.movables[movableAt(before, cell(2, 2))].dead == !lockHero);
    }
}

void testYellowBreakDoesNotRequireCarryingItsStackIntoTheTarget()
{
    TEST("yellowBreakDoesNotRequireCarryingItsStackIntoTheTarget");
    Layers layers = yellowBreakLayers();
    layers.resize(3, std::vector<std::string>(5, std::string(9, ' ')));
    place(layers, cell(1, 2, 2), TileType::Rock);
    place(layers, cell(2, 2, 2), TileType::Rock);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const GameState after = rules::step(puzzle, before, MoveDirection::Right);
    CHECK(after.players[0].cell == before.players[0].cell);
    CHECK(!after.players[0].dead);
    CHECK(after.movables[movableAt(before, cell(2, 2))].dead);
    CHECK(after.movables[movableAt(before, cell(1, 2, 2))].cell == cell(1, 2, 2));
    const auto& targetRider = after.movables[movableAt(before, cell(2, 2, 2))];
    CHECK(!targetRider.dead);
    CHECK(targetRider.cell == cell(2, 2));
}

void testYellowBreakDoesNotPullBehindTheStationaryThief()
{
    TEST("yellowBreakDoesNotPullBehindTheStationaryThief");
    Layers layers = yellowBreakLayers();
    place(layers, cell(0, 2), TileType::Rock);
    const Puzzle puzzle = makePuzzle(layers, CharacterType::Thief);
    GameState before = rules::initialState(puzzle);
    before.players[0].character = CharacterType::Thief;
    const GameState after = rules::step(puzzle, before, MoveDirection::Right);
    CHECK(after.players[0].cell == before.players[0].cell);
    CHECK(after.movables[movableAt(before, cell(2, 2))].dead);
    const auto& pulled = after.movables[movableAt(before, cell(0, 2))];
    CHECK(!pulled.dead);
    CHECK(pulled.cell == cell(0, 2));
}

void testYellowRemovalDropsRidersInTheStonesColumn()
{
    TEST("yellowRemovalDropsRidersInTheStonesColumn");
    for (const bool withPushPower : { false, true }) {
        Layers layers = yellowBreakLayers();
        layers.resize(3, std::vector<std::string>(5, std::string(9, ' ')));
        place(layers, cell(2, 2, 2), TileType::Rock);
        const Puzzle puzzle = makePuzzle(layers,
            withPushPower ? CharacterType::Rogue : CharacterType::Cleric);
        const GameState before = rules::initialState(puzzle);
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.movables[movableAt(before, cell(2, 2))].dead);
        CHECK(after.players[0].cell == before.players[0].cell);
        CHECK(!after.players[0].dead);
        const auto& rider = after.movables[movableAt(before, cell(2, 2, 2))];
        CHECK(!rider.dead);
        CHECK(!rider.fallen);
        CHECK(rider.cell == cell(2, 2));
        GameState undone = after;
        StateDelta::between(before, after).inverted().applyTo(undone);
        CHECK(undone == before);
    }
}

void testYellowBreaksCrystallizedUnitsWithoutRestoringThem()
{
    TEST("yellowBreaksCrystallizedUnitsWithoutRestoringThem");
    for (const TileType type : { TileType::Crystal, TileType::SkippingCrystal }) {
        const Puzzle puzzle = makePuzzle(yellowBreakLayers(type));
        GameState before = rules::initialState(puzzle);
        const std::size_t stone = movableAt(before, cell(2, 2));
        before.movables[stone].crystalOrigin = GameState::CrystalOrigin {
            .character = CharacterType::Ranger, .controller = 63,
            .abilityGrants = { .pushPower = 2 }, .quarterTurns = 1,
            .facing = MoveDirection::Left,
        };
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.players[0].cell == before.players[0].cell);
        CHECK(after.players.size() == before.players.size());
        CHECK(after.enemies == before.enemies);
        CHECK(after.movables[stone].dead);
        CHECK(after.movables[stone].crystalOrigin == before.movables[stone].crystalOrigin);
        GameState undone = after;
        StateDelta::between(before, after).inverted().applyTo(undone);
        CHECK(undone == before);
    }
}

void testYellowComposesWithLongStepsAndPushPowerButNotPinkTeleportation()
{
    TEST("yellowComposesWithLongStepsAndPushPowerButNotPinkTeleportation");
    Layers orange = yellowBreakLayers();
    place(orange, cell(1, 4), emitter(MoveDirection::Up, BeamColor::Orange));
    place(orange, cell(3, 2), TileType::Crystal);
    place(orange, cell(4, 2), TileType::Wall);
    const Puzzle longStep = makePuzzle(orange);
    const GameState longBefore = rules::initialState(longStep);
    const GameState jumped = rules::step(longStep, longBefore, MoveDirection::Right);
    CHECK(jumped.players[0].cell == longBefore.players[0].cell);
    CHECK(jumped.movables[movableAt(longBefore, cell(3, 2))].dead);
    CHECK(!jumped.movables[movableAt(longBefore, cell(2, 2))].dead);
    CHECK(jumped.movables[movableAt(longBefore, cell(2, 2))].cell == cell(2, 2));

    Layers blue = yellowBreakLayers();
    place(blue, cell(1, 4), emitter(MoveDirection::Up, BeamColor::Blue));
    place(blue, cell(3, 2), TileType::Crystal);
    const Puzzle boosted = makePuzzle(blue);
    const GameState blueBefore = rules::initialState(boosted);
    const GameState pushed = rules::step(boosted, blueBefore, MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(2, 2));
    CHECK(pushed.movables[movableAt(blueBefore, cell(2, 2))].cell == cell(3, 2));
    CHECK(pushed.movables[movableAt(blueBefore, cell(3, 2))].cell == cell(4, 2));
    CHECK(!pushed.movables[movableAt(blueBefore, cell(2, 2))].dead);
    CHECK(!pushed.movables[movableAt(blueBefore, cell(3, 2))].dead);

    Layers pink = yellowBreakLayers();
    place(pink, cell(2, 2), TileType::Air);
    place(pink, cell(3, 2), TileType::Air);
    place(pink, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
    place(pink, cell(6, 2), TileType::Crystal);
    place(pink, cell(7, 2), TileType::Rock);
    const Puzzle endpoint = makePuzzle(pink);
    const GameState pinkBefore = rules::initialState(endpoint);
    const GameState blocked = rules::step(endpoint, pinkBefore, MoveDirection::Right);
    CHECK(blocked.players == pinkBefore.players);
    CHECK(blocked.movables == pinkBefore.movables);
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
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = rules::initialState(puzzle);
        CHECK(rules::heroStepDistance(puzzle, before, 0) == (1 << count));
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.players[0].cell == cell(3 + (1 << count), 2));
        CHECK(!after.players[0].dead);
    }

    // Leaving the light changes the next attempt.
    Layers layers { { "......", "......", "......" }, { "      ", "      ", " C    " } };
    place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Puzzle puzzle = makePuzzle(layers);
    GameState state = rules::initialState(puzzle);
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 2));
    CHECK(rules::heroStepDistance(puzzle, state, 0) == 1);
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(4, 2));
}

void testStepDistanceIsResampledForEveryMovementAttempt()
{
    TEST("stepDistanceIsResampledForEveryMovementAttempt");
    for (const CharacterType character : { CharacterType::Lorekeeper,
             CharacterType::Rogue, CharacterType::Knight, CharacterType::Thief,
             CharacterType::Witch, CharacterType::Bard, CharacterType::Cleric,
             CharacterType::Ranger, CharacterType::Druid }) {
        CHECK(baseCharacterAbilities(character).stepDistance == 1);
    }

    for (const bool startsInBeam : { false, true }) {
        Layers layers { { ".......", ".......", "......." }, { "       ", "       ", " C     " } };
        place(layers, cell(startsInBeam ? 1 : 2, 0),
            emitter(MoveDirection::Down, BeamColor::Orange));
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = rules::initialState(puzzle);
        CHECK(rules::heroStepDistance(puzzle, before, 0) == (startsInBeam ? 2 : 1));
        const GameState after = rules::step(puzzle, before, MoveDirection::Right,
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
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = rules::initialState(puzzle);
        const rules::StepResult after = rules::stepWithEvents(puzzle, before, MoveDirection::Right);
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
        const Puzzle puzzle = makePuzzle(layers);
        const GameState after = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right);
        CHECK(after.players[0].cell == cell(3, 2));
        CHECK(!after.players[0].dead);
    }

    // A portal edge crossed in the middle is not an entrance to this move.
    Layers portalLayers { { ".......", ".......", "......." }, { "       ", "       ", " Co   q" } };
    place(portalLayers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Puzzle portal = Puzzle::loadFromDefinition({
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
        const Puzzle puzzle = makePuzzle(layers);
        const GameState after = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right);
        CHECK(after.players[0].cell == cell(1, 2));
        CHECK(!after.players[0].dead);
    }

    Layers water { { "......", "......", "...W.." }, { "      ", "      ", " C    " } };
    place(water, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Puzzle dangerous = makePuzzle(water);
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
            const Puzzle puzzle = makePuzzle(layers, character);
            GameState before = rules::initialState(puzzle);
            before.players[0].character = character;
            const GameState after = rules::step(puzzle, before, MoveDirection::Right);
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
    const Puzzle puzzle = makePuzzle(blocked);
    const GameState before = rules::initialState(puzzle);
    const GameState after = rules::step(puzzle, before, MoveDirection::Right);
    CHECK(after.players[0].cell == cell(1, 2));
    CHECK(after.movables == before.movables);

    // Pulling keeps its local source and one-tile displacement.
    Layers pulling { { ".......", ".......", "......." }, { "       ", "       ", " RC    " } };
    place(pulling, cell(2, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Puzzle thief = makePuzzle(pulling, CharacterType::Thief);
    GameState pullBefore = rules::initialState(thief);
    pullBefore.players[0].character = CharacterType::Thief;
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
    const Puzzle puzzle = makePuzzle(layers);
    GameState state = rules::initialState(puzzle);
    CHECK(rules::heroStepDistance(puzzle, state, 0) == 2);
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 2));
    CHECK(!state.players[0].dead);
    CHECK(rules::heroStepDistance(puzzle, state, 0) == 1);
    state = rules::step(puzzle, state, MoveDirection::Right);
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
        const Puzzle puzzle = makePuzzle(layers);
        GameState state = rules::initialState(puzzle);
        if (!slide) state.players[0].cell = cell(1, 2);
        else state.players[0].sliding = MoveDirection::Right;
        const GameState after = rules::step(puzzle, state);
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
    const Puzzle puzzle = makePuzzle(layers);
    GameState state = rules::initialState(puzzle);
    rules::BeamTrace expected = rules::traceBeams(puzzle, state);
    CHECK(expected.segments.size() == 2);
    CHECK(expected.segments[0].end == rules::BeamEnd::Mirror);
    CHECK(expected.segments[1].end == rules::BeamEnd::Blocked);
    for (rules::BeamSegment& segment : expected.segments) segment.color = BeamColor::Orange;
    for (rules::BeamCell& lit : expected.cells) lit.color = BeamColor::Orange;
    state.movables[movableAt(state, cell(0, 3))].type = emitter(MoveDirection::Right, BeamColor::Orange);
    CHECK(rules::traceBeams(puzzle, state) == expected);

    Layers paired { { "....." }, { "qQ  o" } };
    place(paired, cell(2, 0), emitter(MoveDirection::Right));
    const Puzzle portal = Puzzle::loadFromDefinition({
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
        const Puzzle puzzle = makePuzzle(layers);
        GameState state = rules::initialState(puzzle);
        state.players[0].cell = cell(1, 2);
        const GameState after = rules::step(puzzle, state, MoveDirection::Right);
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
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = layers,
        .portals = { { .cell = cell(1, 2), .color = { 1, 0, 0 } },
            { .cell = cell(6, 2), .color = { 1, 0, 0 } } },
        .character = CharacterType::Rogue,
    }, "orange origin portal");
    GameState state = rules::initialState(puzzle);
    state.players[0].cell = cell(1, 2);
    CHECK(rules::heroStepDistance(puzzle, state, 0) == 2);
    const rules::StepResult after = rules::stepWithEvents(puzzle, state, MoveDirection::Right);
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
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const GameState after = rules::scopedStep(puzzle, before, MoveDirection::Right,
        {}, { .actors = { before.players[0].id } });
    CHECK(after.players[0].cell == cell(3, 2));
    CHECK(after.players[1].cell == cell(4, 2));
    CHECK(!after.players[0].dead);
    CHECK(!after.players[1].dead);

    // In a simultaneous input both heroes compute their own distance.
    GameState separated = before;
    separated.players[1].cell = cell(5, 2);
    const GameState together = rules::step(puzzle, separated, MoveDirection::Right);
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
            const Puzzle puzzle = makePuzzle(layers, CharacterType::Witch);
            GameState before = rules::initialState(puzzle);
            before.players[0].character = CharacterType::Witch;
            const GameState after = rules::step(puzzle, before, MoveDirection::Right);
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

void testPinkWalkingChoosesBothEndsOfAnUnbentBeam()
{
    TEST("pinkWalkingChoosesBothEndsOfAnUnbentBeam");
    for (const MoveDirection direction : directions) {
        Layers layers(2, std::vector<std::string>(7, std::string(7, ' ')));
        layers[0] = std::vector<std::string>(7, std::string(7, '.'));
        layers[1][3][3] = 'C';
        const GridPosition3 origin = cell(3, 3);
        const MoveDirection reverse = rules::rotateDirection(direction, 2);
        place(layers, rules::movementTarget(origin, reverse, 3), emitter(direction, BeamColor::Pink));
        place(layers, rules::movementTarget(origin, direction, 3), TileType::Rock);
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = rules::initialState(puzzle);
        for (const MoveDirection travel : { direction, reverse }) {
            const GameState after = rules::step(puzzle, before, travel);
            CHECK(after.players[0].cell == rules::movementTarget(origin, travel, 2));
            CHECK(!after.players[0].dead);
            CHECK(after.movables == before.movables);
        }
        GameState atEnd = before;
        atEnd.players[0].cell = rules::movementTarget(origin, direction, 2);
        CHECK(rules::step(puzzle, atEnd, direction).players[0].cell == atEnd.players[0].cell);
        // A direction with no matching pink run remains an ordinary exit.
        const MoveDirection sideways = rules::rotateDirection(direction, 1);
        CHECK(rules::step(puzzle, before, sideways).players[0].cell ==
            rules::movementTarget(origin, sideways));
    }
}

void testPinkEndpointValidationHasNoShorterFallback()
{
    TEST("pinkEndpointValidationHasNoShorterFallback");
    for (const TileType terrain : { TileType::Wall, TileType::Ground }) {
        for (const bool green : { false, true }) {
            Layers layers { { ".......", ".......", "......." },
                { "       ", "       ", "  C   R" } };
            place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
            place(layers, cell(5, 2), terrain);
            if (green) {
                place(layers, cell(2, 0), emitter(MoveDirection::Down));
                place(layers, cell(5, 0), emitter(MoveDirection::Down));
            }
            const Puzzle puzzle = makePuzzle(layers);
            const GameState before = rules::initialState(puzzle);
            const GameState after = rules::step(puzzle, before, MoveDirection::Right);
            CHECK(after.players[0].cell == cell(green ? 5 : 2, 2));
            CHECK(!after.players[0].dead);
            CHECK(after.movables == before.movables);
        }
    }

    // Crystals are organic, so they can occupy a lit endpoint. Teleporting
    // cannot push them, even with the Knight's unlimited push capacity.
    for (const CharacterType character : { CharacterType::Rogue, CharacterType::Knight,
             CharacterType::Cleric }) {
        Layers layers { { ".........", ".........", "........." },
            { "         ", "         ", "  C   R  " } };
        place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
        place(layers, cell(5, 2), TileType::Crystal);
        const Puzzle puzzle = makePuzzle(layers, character);
        GameState before = rules::initialState(puzzle);
        before.players[0].character = character;
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after == before);
    }
}

void testPinkTeleportIgnoresTheMiddleAndOverridesOtherWalkTargets()
{
    TEST("pinkTeleportIgnoresTheMiddleAndOverridesOtherWalkTargets");
    for (const TileType middle : { TileType::Wall, TileType::PressurePlate,
             TileType::ConveyorLeft, TileType::Crystal }) {
        Layers layers { { "........", "........", "........" },
            { "        ", "        ", " C     R" } };
        place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
        place(layers, cell(3, 2), middle);
        place(layers, cell(4, 2, 0), TileType::Water);
        place(layers, cell(5, 2, 0), TileType::Air);
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = rules::initialState(puzzle);
        const auto after = rules::stepWithEvents(puzzle, before, MoveDirection::Right);
        CHECK(after.state.players[0].cell == cell(6, 2));
        CHECK(!after.state.players[0].dead);
        CHECK(!after.pressurePlateActivityChanged);
        CHECK(after.state.movables == before.movables);
    }
    for (const CharacterType character : { CharacterType::Rogue, CharacterType::Witch }) {
        Layers layers { { "..........", "..........", ".........." },
            { "          ", "          ", "  C     R " } };
        place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
        place(layers, cell(2, 0), emitter(MoveDirection::Down, BeamColor::Orange));
        place(layers, cell(4, 2), TileType::Crystal);
        const Puzzle puzzle = makePuzzle(layers, character);
        GameState before = rules::initialState(puzzle);
        before.players[0].character = character;
        CHECK(rules::heroStepDistance(puzzle, before, 0) == 2);
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.players[0].cell == cell(7, 2));
        CHECK(after.movables == before.movables);
    }
}

void testHeroAlreadyAtPinkEndpointBlocksAnotherTeleport()
{
    TEST("heroAlreadyAtPinkEndpointBlocksAnotherTeleport");
    Layers layers { { ".........", ".........", "........." },
        { "         ", "         ", "  C  CR  " } };
    place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
    const Puzzle puzzle = makePuzzle(layers);
    GameState before = rules::initialState(puzzle);
    before.players[0].character = CharacterType::Knight;
    before.players[1].character = CharacterType::Rogue;
    CHECK(before.players[0].abilities(puzzle.character()).pushPower ==
        CharacterAbilities::unlimitedPush);
    CHECK(rules::heroMovementTarget(puzzle, before, 0, MoveDirection::Right).cell == cell(5, 2));
    CHECK(rules::heroMovementTarget(puzzle, before, 1, MoveDirection::Right).cell == cell(5, 2));

    // Both heroes receive Right. Neither has a valid teleport, and the
    // Knight's push capacity cannot turn teleport arrival into a shove.
    const auto after = rules::stepWithEvents(puzzle, before, MoveDirection::Right);
    CHECK(after.state == before);
    CHECK(!after.playerPushedAlly);
}

void testPinkTeleportCannotDisplaceOrTransformAnEndpointOccupant()
{
    TEST("pinkTeleportCannotDisplaceOrTransformAnEndpointOccupant");
    for (const CharacterType character : { CharacterType::Knight,
             CharacterType::Witch, CharacterType::Druid }) {
        for (int kind = 0; kind < 3; ++kind) {
            Layers layers { { "..........", "..........", ".........." },
                { "          ", "          ", "  C    R  " } };
            place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
            if (kind == 2) place(layers, cell(6, 2), TileType::Crystal);
            const Puzzle puzzle = makePuzzle(layers, character);
            GameState before = rules::initialState(puzzle);
            before.players[0].character = character;
            if (kind == 0) {
                before.players.push_back({ .id = 99, .cell = cell(6, 2),
                    .character = CharacterType::Rogue, .controller = 99 });
            } else if (kind == 1) {
                before.enemies.push_back({ .id = 99, .cell = cell(6, 2) });
            }
            CHECK(rules::heroMovementTarget(puzzle, before, 0, MoveDirection::Right).cell == cell(6, 2));
            const auto after = rules::scopedStepWithEvents(puzzle, before, MoveDirection::Right,
                {}, { .actors = { before.players[0].id } });
            CHECK(after.state == before);
            CHECK(!after.playerPushedAlly);
            CHECK(after.crystalChanges.empty());
        }
    }
}

void testOccupiedPinkEndpointStillBlocksWhenItsHeroVacates()
{
    TEST("occupiedPinkEndpointStillBlocksWhenItsHeroVacates");
    Layers layers { { "..........", "..........", ".........." },
        { "          ", "          ", "  C   CR  " } };
    place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
    const Puzzle puzzle = makePuzzle(layers);
    GameState before = rules::initialState(puzzle);
    // Resolve the vacating hero first to prove this is based on occupancy
    // when the teleport is attempted, not on entity iteration order.
    std::swap(before.players[0], before.players[1]);
    before.players[0].sliding = MoveDirection::Up;
    before.players[1].character = CharacterType::Knight;
    const GameState after = rules::step(puzzle, before, MoveDirection::Right);
    CHECK(after.players[0].cell == cell(6, 1));
    CHECK(after.players[1].cell == cell(2, 2));
    CHECK(after.movables == before.movables);
}

void testPinkTeleportLeavesTheThiefsAdjacentRockBehind()
{
    TEST("pinkTeleportLeavesTheThiefsAdjacentRockBehind");
    Layers layers { { "........", "........", "........" },
        { "        ", "        ", "  CR    " } };
    place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
    const Puzzle puzzle = makePuzzle(layers, CharacterType::Thief);
    GameState before = rules::initialState(puzzle);
    before.players[0].character = CharacterType::Thief;
    // The rock is behind the thief when heading back toward the emitter;
    // an ordinary leftward step would pull it into the vacated origin.
    const GameState after = rules::step(puzzle, before, MoveDirection::Left);
    CHECK(after.players[0].cell == cell(1, 2));
    CHECK(after.movables == before.movables);
}

void testPinkOpenEndsKillInsteadOfBlockingAtTheScreenEdge()
{
    TEST("pinkOpenEndsKillInsteadOfBlockingAtTheScreenEdge");
    for (const MoveDirection direction : directions) {
        Layers layers(2, std::vector<std::string>(7, std::string(7, ' ')));
        layers[0] = std::vector<std::string>(7, std::string(7, '.'));
        layers[1][3][3] = 'C';
        place(layers, rules::movementTarget(cell(3, 3), rules::rotateDirection(direction, 2), 3),
            emitter(direction, BeamColor::Pink));
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = rules::initialState(puzzle);
        const auto target = rules::heroMovementTarget(puzzle, before, 0, direction);
        CHECK(target.lethal);
        CHECK(!puzzle.inBounds(target.cell));
        const GameState after = rules::step(puzzle, before, direction);
        CHECK(after.players[0].dead);
        CHECK(!after.players[0].drowned);
        CHECK(after.movables == before.movables);
    }

    // An attacked Cleric's gravity immunity cannot make the outside-screen
    // endpoint safe. Nor can a carried unit turn this death into a blocked move.
    Layers layers { { ".......", ".......", "......." },
        { "       ", "       ", "  C    " }, { "       ", "       ", "  R    " } };
    place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
    const Puzzle puzzle = makePuzzle(layers, CharacterType::Cleric);
    GameState before = rules::initialState(puzzle);
    before.players[0].character = CharacterType::Cleric;
    before.enemies.push_back({ .id = 99, .cell = cell(2, 1) });
    CHECK(rules::clericGravityProtection(puzzle, before)[0]);
    const GameState after = rules::scopedStep(puzzle, before, MoveDirection::Right,
        {}, { .actors = { before.players[0].id } });
    CHECK(after.players[0].dead);
    CHECK(!after.players[0].drowned);
}

void testPinkOnlyChangesInputDrivenWalking()
{
    TEST("pinkOnlyChangesInputDrivenWalking");
    for (const bool sliding : { false, true }) {
        Layers layers { { "........", "........", "........" },
            { "        ", " C      ", "       R" } };
        place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
        if (!sliding) place(layers, cell(2, 2), TileType::ConveyorRight);
        const Puzzle puzzle = makePuzzle(layers);
        GameState before = rules::initialState(puzzle);
        before.players[0].cell = cell(2, 2);
        if (sliding) before.players[0].sliding = MoveDirection::Right;
        CHECK(rules::step(puzzle, before).players[0].cell == cell(3, 2));
    }

    Layers layers { { ".......", ".......", "......." },
        { "       ", "       ", " C C  R" } };
    place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    place(layers, cell(2, 2), emitter(MoveDirection::Right, BeamColor::Pink));
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const GameState after = rules::scopedStep(puzzle, before, MoveDirection::Right,
        {}, { .actors = { before.players[0].id } });
    CHECK(after.players[0].cell == cell(3, 2));
    CHECK(after.players[1].cell == cell(4, 2));
}

Layers foldedPinkLayers(bool plain = false)
{
    Layers layers(2, std::vector<std::string>(9, std::string(11, ' ')));
    layers[0] = std::vector<std::string>(9, std::string(11, '.'));
    place(layers, cell(4, 4), TileType::Player);
    place(layers, cell(0, 4), emitter(MoveDirection::Right, BeamColor::Pink));
    for (const auto& [at, mirror] : {
             std::pair { cell(7, 4), TileType::MagicMirrorNorthWest },
             std::pair { cell(7, 1), TileType::MagicMirrorSouthWest },
             std::pair { cell(3, 1), TileType::MagicMirrorSouthEast },
             std::pair { cell(3, 7), TileType::MagicMirrorNorthEast } }) {
        place(layers, at, plain ? plainMirrorTileFor(mirror) : mirror);
    }
    place(layers, cell(9, 7), TileType::Rock);
    return layers;
}

void testRotatorTargetsTheSourceOfEveryLiveBeam()
{
    TEST("Rotator turns the source once even where a reflected beam crosses itself");
    for (const int y : { 4, 5 }) {
        auto layers = foldedPinkLayers(true);
        place(layers, cell(4, 4), TileType::Air);
        place(layers, cell(3, y), TileType::Player);
        const auto puzzle = makePuzzle(layers);
        auto before = rules::initialState(puzzle);
        CHECK(!rules::activate(puzzle, before));
        before.players[0].abilityGrants.grant(CharacterAbility::Rotator);
        CHECK(!rules::activateMirrors(puzzle, before));
        const auto source = movableAt(before, cell(0, 4));
        // At y=5 the local segment already goes south. Its source faces east.
        before.movables.push_back({ .id = 80, .type = TileType::Rock, .cell = cell(0, 4, 2) });
        const auto cast = rules::previewActivation(puzzle, before);
        CHECK(cast && cast->rotatedEmitters && cast->pressurePlateActivityChanged);
        if (!cast) continue;
        auto expected = before;
        expected.movables[source].quarterTurns = 1;
        expected.movables.back().quarterTurns = 1;
        CHECK(cast->after == expected);
        CHECK(!rules::activate(puzzle, cast->after));
    }

    TEST("Rotator ignores dark, blocked and already aligned beams");
    Layers layers { { ".....", "....." }, { "  C  ", "     " } };
    place(layers, cell(0, 0), emitter(MoveDirection::Right));
    place(layers, cell(4, 1), TileType::GemReceiver);
    const auto board = makePuzzle(layers);
    auto state = rules::initialState(board);
    state.players[0].abilityGrants.grant(CharacterAbility::Rotator);
    CHECK(!rules::activate(board, state));
    state.movables.push_back({ .id = 50, .type = TileType::Gem, .cell = cell(4, 1) });
    CHECK(rules::activate(board, state).has_value());
    state.players[0].facing = MoveDirection::Right;
    CHECK(!rules::activate(board, state));
    state.players[0].facing = MoveDirection::Up;
    state.movables.push_back({ .id = 51, .type = TileType::Rock, .cell = cell(1, 0) });
    CHECK(!rules::activate(board, state));
}

void testRotatorTurnsCrossingBeamsAndTheirWholeStacks()
{
    TEST("Rotator uses live emitter headings and turns stacked units by the same angle");
    Layers layers { { ".....", ".....", "....." }, { "     ", "  C  ", "     " } };
    place(layers, cell(2, 0), emitter(MoveDirection::Up, BeamColor::Red));
    place(layers, cell(0, 1), emitter(MoveDirection::Right));
    place(layers, cell(4, 2), emitter(MoveDirection::Left, BeamColor::Blue));
    const auto board = makePuzzle(layers);
    auto before = rules::initialState(board);
    before.players[0].abilityGrants.grant(CharacterAbility::Rotator);
    before.players[0].facing = MoveDirection::Up;
    const auto top = movableAt(before, cell(2, 0));
    const auto left = movableAt(before, cell(0, 1));
    before.movables[top].quarterTurns = 2;
    before.movables.push_back({ .id = 50, .type = TileType::Rock,
        .cell = cell(0, 1, 2), .quarterTurns = 2 });
    before.players.push_back({ .id = 51, .cell = cell(0, 1, 3),
        .character = CharacterType::Knight, .controller = 51, .facing = MoveDirection::Left });
    auto expected = before;
    expected.movables[top].quarterTurns = 0;
    expected.movables[left].quarterTurns = 3;
    expected.movables.back().quarterTurns = 1;
    expected.players.back().quarterTurns = 3;
    expected.players.back().facing = MoveDirection::Down;
    CHECK(rules::activate(board, before) == expected);

    TEST("Turning a green beam away immediately removes its protection");
    layers[1][1][3] = '#';
    const auto wall = makePuzzle(layers);
    before.players.push_back({ .id = 52, .cell = cell(3, 1), .controller = 52 });
    CHECK(rules::heroesLostInTerrain(wall, before).empty());
    const auto cast = rules::activate(wall, before);
    CHECK(cast && cast->players.back().dead && !cast->players.front().dead);
}

void testRotatorSamplesEachHerosFacingBeforeTurningStacks()
{
    TEST("A targeted upper emitter finishes at its own requested heading");
    Layers layers { { "...." }, { " CR " }, { "  K " } };
    place(layers, cell(0, 0), emitter(MoveDirection::Right));
    place(layers, cell(0, 0, 2), emitter(MoveDirection::Right, BeamColor::Red));
    const auto puzzle = makePuzzle(layers);
    auto before = rules::initialState(puzzle);
    const auto lower = movableAt(before, cell(0, 0));
    const auto upper = movableAt(before, cell(0, 0, 2));
    for (auto& player : before.players) {
        player.abilityGrants.grant(CharacterAbility::Rotator);
        player.facing = player.cell.z == 1 ? MoveDirection::Up : MoveDirection::Down;
    }
    // The upper emitter is targeted first, then turned by its carrier.
    std::ranges::reverse(before.players);
    auto cast = rules::activate(puzzle, before);
    CHECK(cast && rules::beamEmitterDirection(cast->movables[lower]) == MoveDirection::Up);
    CHECK(cast && rules::beamEmitterDirection(cast->movables[upper]) == MoveDirection::Down);

    TEST("The first equipped hero in player order claims a shared emitter");
    before.players.front().cell = cell(1, 0);
    before.players.back().cell = cell(2, 0);
    before.movables[movableAt(before, cell(2, 0))].cell = cell(3, 0);
    cast = rules::activate(puzzle, before);
    CHECK(cast && rules::beamEmitterDirection(cast->movables[lower]) == MoveDirection::Down);
    CHECK(cast && rules::beamEmitterDirection(cast->movables[upper]) == MoveDirection::Down);
}

void testBlueCountsReflectedBeamInstancesAndContinuesThroughPortals()
{
    TEST("blueCountsReflectedBeamInstancesAndContinuesThroughPortals");
    for (const bool plain : { false, true }) {
        Layers layers = foldedPinkLayers(plain);
        place(layers, cell(4, 4), TileType::Air);
        place(layers, cell(3, 4), TileType::Player);
        place(layers, cell(0, 4), emitter(MoveDirection::Right, BeamColor::Blue));
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = rules::initialState(puzzle);
        const auto trace = rules::traceBeams(puzzle, before);
        CHECK(trace.segments.size() == 5);
        CHECK(std::ranges::count_if(trace.cells, [](const auto& lit) {
            return lit.cell == cell(3, 4) && lit.color == BeamColor::Blue;
        }) == 2);
        // Crossing another run of the same emitter is two instances of light.
        CHECK(rules::heroAbilities(puzzle, before, 0).pushPower == 3);
        GameState elsewhere = before;
        elsewhere.players[0].cell = cell(5, 4);
        CHECK(rules::heroAbilities(puzzle, elsewhere, 0).pushPower == 2);
        elsewhere.players[0].cell = cell(5, 5);
        CHECK(rules::heroAbilities(puzzle, elsewhere, 0).pushPower == 1);
    }

    Layers layers(2, std::vector<std::string>(4, std::string(9, ' ')));
    layers[0] = std::vector<std::string>(4, std::string(9, '.'));
    place(layers, cell(6, 1), TileType::Player);
    place(layers, cell(0, 3), emitter(MoveDirection::Right, BeamColor::Blue));
    place(layers, cell(4, 3), TileType::PortalEast);
    place(layers, cell(6, 0), TileType::PortalNorth);
    const Puzzle portal = Puzzle::loadFromDefinition({
        .layers = layers,
        .portals = { { .cell = cell(4, 3), .color = { 1, 0, 0 } },
            { .cell = cell(6, 0), .color = { 1, 0, 0 } } },
    }, "blue portal path");
    const GameState before = rules::initialState(portal);
    CHECK(rules::traceBeams(portal, before).segments.size() == 2);
    CHECK(rules::heroAbilities(portal, before, 0).pushPower == 2);
}

void testPinkFollowsEveryMirrorToTheTrueEndpoints()
{
    TEST("pinkFollowsEveryMirrorToTheTrueEndpoints");
    // East, north, west, south, then east: the endpoint lies below and to
    // the right of the first leg, rather than next to its first mirror.
    for (const bool plain : { false, true }) {
        for (const bool mirrorBack : { false, true }) {
            Layers layers = foldedPinkLayers(plain);
            if (mirrorBack) place(layers, cell(9, 7), TileType::PlainMirrorNorthEast);
            const Puzzle puzzle = makePuzzle(layers);
            const GameState initial = rules::initialState(puzzle);
            const auto trace = rules::traceBeams(puzzle, initial);
            CHECK(trace.segments.size() == 5);
            if (trace.segments.size() != 5) continue;
            CHECK(trace.segments.back().end == rules::BeamEnd::Blocked);
            CHECK(trace.segments.back().to == cell(9, 7));
            for (const auto& [origin, along] : {
                     std::pair { cell(4, 4), MoveDirection::Right },
                     std::pair { cell(7, 2), MoveDirection::Up },
                     std::pair { cell(5, 1), MoveDirection::Left },
                     std::pair { cell(3, 5), MoveDirection::Down },
                     std::pair { cell(6, 7), MoveDirection::Right } }) {
                GameState before = initial;
                before.players[0].cell = origin;
                for (const bool forward : { false, true }) {
                    const MoveDirection travel = forward ? along : rules::rotateDirection(along, 2);
                    const auto target = rules::heroMovementTarget(puzzle, before, 0, travel);
                    CHECK(target.cell == (forward ? cell(8, 7) : cell(1, 4)));
                    CHECK(target.teleportBeam == BeamColor::Pink);
                    CHECK(!target.lethal);
                    const GameState after = rules::step(puzzle, before, travel);
                    CHECK(after.players[0].cell == target.cell);
                    CHECK(!after.players[0].dead);
                    CHECK(after.movables == before.movables);
                }
            }
            CHECK(rules::step(puzzle, initial, MoveDirection::Down).players[0].cell == cell(4, 5));
            GameState atEnd = initial;
            atEnd.players[0].cell = cell(8, 7);
            CHECK(rules::step(puzzle, atEnd, MoveDirection::Right) == atEnd);
            atEnd.players[0].cell = cell(1, 4);
            CHECK(rules::step(puzzle, atEnd, MoveDirection::Left) == atEnd);
        }
    }
}

void testPinkValidatesTheDistantTerminalInsteadOfAnIntermediateLeg()
{
    TEST("pinkValidatesTheDistantTerminalInsteadOfAnIntermediateLeg");
    for (const TileType terrain : { TileType::Wall, TileType::Ground }) {
        Layers layers = foldedPinkLayers();
        place(layers, cell(8, 7), terrain);
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = rules::initialState(puzzle);
        CHECK(rules::heroMovementTarget(puzzle, before, 0, MoveDirection::Right).cell == cell(8, 7));
        CHECK(rules::step(puzzle, before, MoveDirection::Right) == before);
    }
    for (const bool hero : { false, true }) {
        Layers layers = foldedPinkLayers();
        if (!hero) place(layers, cell(8, 7), TileType::Crystal);
        const Puzzle puzzle = makePuzzle(layers);
        GameState before = rules::initialState(puzzle);
        before.players[0].character = CharacterType::Knight;
        if (hero) before.players.push_back({ .id = 99, .cell = cell(8, 7),
            .character = CharacterType::Rogue, .controller = 99 });
        CHECK(rules::heroMovementTarget(puzzle, before, 0, MoveDirection::Right).cell == cell(8, 7));
        CHECK(rules::scopedStep(puzzle, before, MoveDirection::Right,
            {}, { .actors = { before.players[0].id } }) == before);
    }
}

void testPinkOpenTerminalUsesTheFinalMirrorsDirection()
{
    TEST("pinkOpenTerminalUsesTheFinalMirrorsDirection");
    Layers layers = foldedPinkLayers();
    // Remove the last turn: the terminal ray goes south, although the hero
    // starts on an eastbound ray and presses Right.
    place(layers, cell(3, 7), TileType::Air);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const auto target = rules::heroMovementTarget(puzzle, before, 0, MoveDirection::Right);
    CHECK(target.cell == cell(3, 9));
    CHECK(target.lethal);
    const GameState after = rules::step(puzzle, before, MoveDirection::Right);
    CHECK((after.players[0].cell == GridPosition3 { 3, 9, 0 }));
    CHECK(after.players[0].dead && !after.players[0].drowned);
    CHECK(after.movables == before.movables);
}

void testPinkBackwardEndpointCanFollowAnEmptyInitialMirrorSegment()
{
    TEST("pinkBackwardEndpointCanFollowAnEmptyInitialMirrorSegment");
    Layers layers { { ".......", ".......", ".......", ".......", "......." },
        { "       ", "   C  R", "       ", "       ", "       " } };
    place(layers, cell(0, 3), emitter(MoveDirection::Right, BeamColor::Pink));
    place(layers, cell(1, 3), TileType::PlainMirrorNorthWest);
    place(layers, cell(1, 1), TileType::MagicMirrorSouthEast);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const auto trace = rules::traceBeams(puzzle, before);
    CHECK(trace.segments.size() == 3);
    CHECK(!trace.cells.empty());
    if (!trace.cells.empty()) CHECK(trace.cells.front().segment == 1);
    CHECK(rules::heroMovementTarget(puzzle, before, 0, MoveDirection::Left).cell == cell(1, 2));
    CHECK(rules::step(puzzle, before, MoveDirection::Left).players[0].cell == cell(1, 2));
}

void testPinkFollowsTheSameEmitterAtGeometricCrossings()
{
    TEST("pinkFollowsTheSameEmitterAtGeometricCrossings");
    Layers layers = foldedPinkLayers();
    place(layers, cell(4, 0), emitter(MoveDirection::Down, BeamColor::Pink));
    place(layers, cell(4, 8), TileType::Rock);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    for (const auto& [direction, destination] : {
             std::pair { MoveDirection::Right, cell(8, 7) },
             std::pair { MoveDirection::Left, cell(1, 4) },
             std::pair { MoveDirection::Down, cell(4, 7) },
             std::pair { MoveDirection::Up, cell(4, 1) } }) {
        CHECK(rules::heroMovementTarget(puzzle, before, 0, direction).cell == destination);
        CHECK(rules::step(puzzle, before, direction).players[0].cell == destination);
    }
}

void testPinkContinuesThroughPortalsInsteadOfStoppingAtTheirMouths()
{
    TEST("pinkContinuesThroughPortalsInsteadOfStoppingAtTheirMouths");
    for (const int blockerY : { 1, 2 }) {
        Layers layers(2, std::vector<std::string>(4, std::string(9, ' ')));
        layers[0] = std::vector<std::string>(4, std::string(9, '.'));
        place(layers, cell(2, 3), TileType::Player);
        place(layers, cell(0, 3), emitter(MoveDirection::Right, BeamColor::Pink));
        place(layers, cell(4, 3), TileType::PortalEast);
        place(layers, cell(6, 0), TileType::PortalNorth);
        place(layers, cell(6, blockerY), TileType::Rock);
        const Puzzle puzzle = Puzzle::loadFromDefinition({
            .layers = layers,
            .portals = { { .cell = cell(4, 3), .color = { 1, 0, 0 } },
                { .cell = cell(6, 0), .color = { 1, 0, 0 } } },
        }, "pink portal path");
        const GameState before = rules::initialState(puzzle);
        const auto arrived = rules::stepWithEvents(puzzle, before, MoveDirection::Right);
        CHECK(arrived.state.players[0].cell == cell(6, blockerY - 1));
        CHECK(arrived.portalTransits.empty());
        CHECK(!arrived.state.players[0].dead);
        GameState atExit = before;
        atExit.players[0].cell = cell(6, blockerY - 1);
        const auto returned = rules::stepWithEvents(puzzle, atExit, MoveDirection::Up);
        CHECK(returned.state.players[0].cell == cell(1, 3));
        CHECK(returned.portalTransits.empty());
    }
}

void testPinkDoesNotInventATerminalForALoopedTrace()
{
    TEST("pinkDoesNotInventATerminalForALoopedTrace");
    const Puzzle puzzle = makePuzzle(foldedPinkLayers());
    const GameState state = rules::initialState(puzzle);
    auto trace = rules::traceBeams(puzzle, state);
    CHECK(!trace.segments.empty());
    if (trace.segments.empty()) return;
    // The trace's loop marker means there is no forward terminal. It must
    // not turn the final visited mirror into a destination or a void death.
    trace.segments.back().end = rules::BeamEnd::Mirror;
    trace.segments.back().loops = true;
    const auto forward = rules::beamTeleportTarget(trace, cell(4, 4), MoveDirection::Right);
    CHECK(forward.has_value());
    if (forward) {
        CHECK(forward->cell == cell(4, 4));
        CHECK(forward->teleportBeam == BeamColor::Pink);
        CHECK(!forward->lethal);
    }
    const auto backward = rules::beamTeleportTarget(trace, cell(4, 4), MoveDirection::Left);
    CHECK(backward.has_value());
    if (backward) CHECK(backward->cell == cell(1, 4));
}

void testPinkEndpointFollowsTheLiveEmitterAndVoidSupport()
{
    TEST("pinkEndpointFollowsTheLiveEmitterAndVoidSupport");
    Layers layers { { ".......", ".......", "......." },
        { "       ", "       ", "  C   R" } };
    place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    CHECK(rules::step(puzzle, before, MoveDirection::Right).players[0].cell == cell(5, 2));
    GameState turned = before;
    turned.movables[movableAt(before, cell(0, 2))].quarterTurns = 1;
    CHECK(rules::beamsChanged(puzzle, before, turned));
    CHECK(rules::step(puzzle, turned, MoveDirection::Right).players[0].cell == cell(3, 2));

    place(layers, cell(5, 2, 0), TileType::Air);
    const Puzzle hole = makePuzzle(layers);
    const GameState falling = rules::step(hole, rules::initialState(hole), MoveDirection::Right);
    CHECK(falling.players[0].dead);
    CHECK(!falling.players[0].drowned);
}

void testScreenFilesKeepEmittersAsBeamRecords()
{
    TEST("screenFilesKeepEmittersAsBeamRecords");
    Layers layers { { "....", "...." }, { "  R ", "    " } };
    place(layers, cell(0, 0), emitter(MoveDirection::Right));
    place(layers, cell(3, 1), emitter(MoveDirection::Up, BeamColor::Orange));
    place(layers, cell(1, 1), emitter(MoveDirection::Left, BeamColor::Orange));
    place(layers, cell(2, 1), emitter(MoveDirection::Right, BeamColor::Pink));
    place(layers, cell(1, 0), emitter(MoveDirection::Down));
    place(layers, cell(3, 0), emitter(MoveDirection::Left, BeamColor::Blue));
    place(layers, cell(0, 1), emitter(MoveDirection::Down, BeamColor::Yellow));
    place(layers, cell(2, 0), emitter(MoveDirection::Down, BeamColor::Red));
    const Puzzle::Definition definition { .layers = layers };
    const std::vector<std::string> lines = Puzzle::serializeDefinition(definition);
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
    CHECK(has(R"(@beam {"cell":[2,1,1],"color":"pink"})"));
    CHECK(has(R"(@beam {"cell":[3,0,1],"color":"blue"})"));
    CHECK(has(R"(@beam {"cell":[0,1,1],"color":"yellow"})"));
    CHECK(has(R"(@beam {"cell":[2,0,1],"color":"red"})"));
    CHECK(has("essw"));
    CHECK(has("swen"));
    const Puzzle::Definition loaded = Puzzle::parseDefinition(lines, "round trip");
    CHECK(loaded.layers == layers);
    CHECK(Puzzle::serializeDefinition(loaded) == lines);

    // The emitters are part of what a recorded solution is matched against.
    Layers other = layers;
    place(other, cell(0, 0), emitter(MoveDirection::Down));
    CHECK(solution::puzzleDigest(definition) !=
        solution::puzzleDigest(Puzzle::Definition { .layers = other }));

    const auto rejected = [](std::vector<std::string> text) {
        checkThrows([&] { (void)Puzzle::parseDefinition(text, "bad beam"); }, "bad beam record");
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
    testRotatorTargetsTheSourceOfEveryLiveBeam();
    testRotatorTurnsCrossingBeamsAndTheirWholeStacks();
    testRotatorSamplesEachHerosFacingBeforeTurningStacks();
    testAllReceiversPowerEveryBeamColorAndOnlyAcceptGems();
    testPushingGemsSwitchesBeamsAndUndoRestoresTheirPower();
    testRemovingAGemWithdrawsGreenSupportAcrossThePuzzle();
    testRedUnlocksOneGateWithoutMovingAndRequiresAnotherAttemptToEnter();
    testRedSelectsRedRegularGatesAndLeavesOpenGatesAsOrdinarySteps();
    testRedNeedsLivePowerAndDirectInput();
    testRedUsesTheOrangeDestinationAndDropsGateRidersNormally();
    testRedCannotUnlockDuringAConveyorRideOrPinkTeleport();
    testRedUnlockOverridesAnInvertedGatesLinkedSignal();
    testEmittersAreDirectionalPushableMachines();
    testABeamRunsToTheEdgeOfTheBoard();
    testABeamPassesTerrainAndEverythingOrganic();
    testABeamStopsAtEverythingElse();
    testEveryBeamColorPassesThroughEveryTurretOrientation();
    testFencesPassLightAndMirrorReflections();
    testGreenFenceCrossingRequiresLightOnBothSides();
    testMirrorsTurnABeamAtAFaceAndStopItAtTheirBack();
    testAPlainMirrorCarriesABeamExactlyAsAMagicOneDoes();
    testABeamThatComesBackRoundEndsOnItsOwnEmitter();
    testABeamFollowsItsEmitter();
    testAHeroInAGreenBeamWalksThroughTerrainItCrosses();
    testThePowerFollowsEveryGreenBeamAndIsTheHerosOwn();
    testTerrainClosesOnAHeroWhenItsBeamIsCut();
    testBlueBeamsAddToEachHerosExistingPushPower();
    testBluePowerRaisesTheActualPushLimitAndExpiresOutsideTheLight();
    testBluePowerCanPushAnEnemyOrAnIndependentlyControlledHero();
    testBlueAndOrangePowerComposeWithoutChangingPinkOccupancyRules();
    testBlueBeamsGrantCarryCapacityOnlyWhileTheyLightTheCarrier();
    testBlueCountsReflectedBeamInstancesAndContinuesThroughPortals();
    testYellowPushesBeforeBreakingAllFourStoneTypes();
    testYellowBreaksForHeroesWithoutPushPowerAndOnlyTheNearestStone();
    testYellowBreakingFinishesTheWalkingAttemptWithoutEnteringTheClearedTile();
    testYellowPowerIsLiveAndDoesNotBreakNonStoneUnits();
    testYellowOnlyBreaksOnInputDrivenWalking();
    testYellowRespectsLockedHeroesAndBreaksLockedStones();
    testYellowBreakDoesNotRequireCarryingItsStackIntoTheTarget();
    testYellowBreakDoesNotPullBehindTheStationaryThief();
    testYellowRemovalDropsRidersInTheStonesColumn();
    testYellowBreaksCrystallizedUnitsWithoutRestoringThem();
    testYellowComposesWithLongStepsAndPushPowerButNotPinkTeleportation();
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
    testPinkWalkingChoosesBothEndsOfAnUnbentBeam();
    testPinkEndpointValidationHasNoShorterFallback();
    testPinkTeleportIgnoresTheMiddleAndOverridesOtherWalkTargets();
    testHeroAlreadyAtPinkEndpointBlocksAnotherTeleport();
    testPinkTeleportCannotDisplaceOrTransformAnEndpointOccupant();
    testOccupiedPinkEndpointStillBlocksWhenItsHeroVacates();
    testPinkTeleportLeavesTheThiefsAdjacentRockBehind();
    testPinkOpenEndsKillInsteadOfBlockingAtTheScreenEdge();
    testPinkOnlyChangesInputDrivenWalking();
    testPinkFollowsEveryMirrorToTheTrueEndpoints();
    testPinkValidatesTheDistantTerminalInsteadOfAnIntermediateLeg();
    testPinkOpenTerminalUsesTheFinalMirrorsDirection();
    testPinkBackwardEndpointCanFollowAnEmptyInitialMirrorSegment();
    testPinkFollowsTheSameEmitterAtGeometricCrossings();
    testPinkContinuesThroughPortalsInsteadOfStoppingAtTheirMouths();
    testPinkDoesNotInventATerminalForALoopedTrace();
    testPinkEndpointFollowsTheLiveEmitterAndVoidSupport();
    testScreenFilesKeepEmittersAsBeamRecords();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "beams: " << checks << " checks passed\n";
    return 0;
}
