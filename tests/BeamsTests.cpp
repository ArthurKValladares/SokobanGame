// Headless tests for beams of light: how the rules trace one, what it does
// to the heroes standing in it, and how an emitter is kept in a puzzle file.

#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/Beams.hpp"
#include "engine/BoardSketch.hpp"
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
    return loadWithBeamPower(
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
        CHECK(!rules::beamsPowered(puzzle, before));
        CHECK(rules::traceBeams(puzzle, before).empty());
        CHECK(rules::heroAbilities(puzzle, before, 0) == before.players[0].abilities(puzzle.character()));

        GameState filled = before;
        filled.movables.push_back({ .id = 1000, .type = TileType::Gem, .cell = second });
        CHECK(rules::beamsPowered(puzzle, filled));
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
            CHECK(!rules::beamsPowered(puzzle, absent));
        }
        GameState occupied = before;
        occupied.players[0].cell = second;
        CHECK(!rules::isPressurePlateActive(puzzle, occupied, second));
        occupied.enemies.push_back({ .cell = second });
        CHECK(!rules::isPressurePlateActive(puzzle, occupied, second));
    }
}

void testBeamsStayOffWithoutAReceiver()
{
    TEST("beamsStayOffWithoutAReceiver");
    for (const auto color : { BeamColor::Green, BeamColor::Orange, BeamColor::Pink,
             BeamColor::Blue, BeamColor::Yellow, BeamColor::Red }) {
        Layers layers { { "......", "......" }, { "  C   ", "      " } };
        place(layers, cell(0, 0), emitter(MoveDirection::Right, color));
        // A gem on plain floor powers nothing either.
        place(layers, cell(4, 1), TileType::Gem);
        const Puzzle puzzle = Puzzle::loadFromDefinition(
            { .layers = layers, .character = CharacterType::Rogue }, "no receiver");
        const GameState state = rules::initialState(puzzle);
        CHECK(puzzle.gemReceivers().empty());
        CHECK(!rules::beamsPowered(puzzle, state));
        CHECK(rules::traceBeams(puzzle, state).empty());
        CHECK(rules::heroAbilities(puzzle, state, 0) == state.players[0].abilities(puzzle.character()));

        const Puzzle powered = loadWithBeamPower(
            { .layers = layers, .character = CharacterType::Rogue }, "one receiver");
        const GameState lit = rules::initialState(powered);
        CHECK(rules::beamsPowered(powered, lit));
        CHECK(rules::beamLights(rules::traceBeams(powered, lit), cell(2, 0), color));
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
    CHECK(rules::beamsPowered(puzzle, restored));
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
    CHECK(rules::unitsStuckInTerrain(puzzle, before).empty());
    const auto off = rules::scopedStepWithEvents(puzzle, before, MoveDirection::Right,
        {}, { .actors = { before.players[0].id } });
    CHECK(!rules::beamsPowered(puzzle, off.state));
    CHECK(!rules::anyPlayerDead(off.state));
    CHECK(off.state.players[1].cell == cell(3, 3));
    CHECK(rules::unitsStuckInTerrain(puzzle, off.state).size() == 1);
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
            CHECK(tileTypeQuarterTurns(tile) == turns);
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
        CHECK(run.fromEdge == run.direction.offset);
        CHECK(run.to == cell(2 + 2 * offset.x, 2 + 2 * offset.y));
        CHECK(run.toEdge == run.direction.offset);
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
        CHECK(run.toEdge == (GridPosition3 { -1, 0, 0 }));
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
    const Puzzle gate = loadWithBeamPower({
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
    const auto puzzle = loadWithBeamPower({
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
        const auto jump = loadWithBeamPower({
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
    const auto puzzle = loadWithBeamPower({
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

    TEST("the side of a wardrobe opens only where the light crosses it");
    layers[1][1][2] = tileTypeToChar(TileType::WardrobeThief);
    const auto wardrobe = loadWithBeamPower({ .layers = layers, .tileRotations = { { cell(2, 1), 1 } } }, "green wardrobe");
    const auto beside = rules::initialState(wardrobe);
    const auto within = rules::step(wardrobe, beside, MoveDirection::Right);
    CHECK(within.players[0].cell == cell(2, 1));
    CHECK(rules::step(wardrobe, within, MoveDirection::Right).players[0].cell == cell(3, 1));
    auto dark = beside;
    dark.movables.front().type = emitter(MoveDirection::Right, BeamColor::Blue);
    CHECK(rules::step(wardrobe, dark, MoveDirection::Right).players[0].cell == cell(1, 1));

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

    TEST("a hero shoves another green-lit hero through a fence");
    auto pair = start;
    pair.players[0].cell = cell(2, 1);
    pair.players.push_back({ .id = 50, .cell = cell(3, 1),
        .character = CharacterType::Rogue, .controller = 50 });
    const auto shove = rules::scopedStep(puzzle, pair, MoveDirection::Left, {}, { .actors = { 50 } });
    CHECK(shove.players[0].cell == cell(1, 1));
    CHECK(shove.players[1].cell == cell(2, 1));
    const auto together = rules::step(puzzle, pair, MoveDirection::Left);
    CHECK(together.players[0].cell == cell(1, 1));
    CHECK(together.players[1].cell == cell(2, 1));

    TEST("green light lets a sliding hero keep momentum across a fence");
    Layers ice { { "...W." }, { " CI  " } };
    place(ice, cell(0, 0), emitter(MoveDirection::Right));
    const auto rink = loadWithBeamPower({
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
            const GridPosition3 arrival { -travel.x, -travel.y, 0 };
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
            const GridPosition3 leaves = arrival == faces.first ? faces.second : faces.first;
            CHECK(first.end == rules::BeamEnd::Mirror);
            CHECK(first.toEdge == GridPosition3 {});
            const rules::BeamSegment& second = trace.segments[1];
            CHECK(second.from == cell(2, 2));
            CHECK(second.fromEdge == GridPosition3 {});
            CHECK(second.direction.offset == leaves);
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
    CHECK(trace.segments.back().toEdge == (GridPosition3 { 1, 0, 0 }));
    CHECK(trace.segments.back().endMovable == movableAt(state, cell(2, 3)));
    // The square's three open sides are lit, a cell each.
    CHECK(litCells(trace) == (std::vector<GridPosition3> {
        cell(1, 2), cell(2, 1), cell(3, 2) }));

    // Through a pair of portals it is the same: out of one, in at the other,
    // and into the emitter's back.
    //   q . E . o      E casts east, the portals face outward
    Layers paired { { "....." }, { "qQ  o" } };
    place(paired, cell(2, 0), emitter(MoveDirection::Right));
    const Puzzle portals = loadWithBeamPower({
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
    CHECK(round.segments[0].toEdge == (GridPosition3 { 1, 0, 0 }));
    CHECK(round.segments[1].from == cell(0, 0));
    CHECK(round.segments[1].fromEdge == (GridPosition3 { -1, 0, 0 }));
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
    CHECK(rules::beamAdmits(trace, cell(1, 1), cell(2, 1)));
    CHECK(rules::beamAdmits(puzzle, state, cell(1, 1), cell(2, 1)));
    // Not from outside the beam, and not into terrain it does not cross.
    CHECK(!rules::beamAdmits(trace, cell(1, 0), cell(2, 0)));
    CHECK(!rules::beamAdmits(trace, cell(1, 0), cell(2, 1)));
    CHECK(!rules::beamAdmits(trace, cell(2, 1), cell(2, 0)));
    // Open floor is nobody's to admit: it needs no power.
    CHECK(!rules::beamAdmits(trace, cell(1, 1), cell(1, 0)));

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

    // What is not organic has no such power: a rock in the beam meets the wall
    // and the push fails.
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
    CHECK(rules::unitsStuckInTerrain(puzzle4, climbing).empty());
    climbing = rules::step(puzzle4, climbing, MoveDirection::Up);
    CHECK(climbing.players[0].cell == cell(2, 0));
    CHECK(!climbing.players[0].dead);
}

void testThePowerFollowsEveryGreenBeamAndEveryHero()
{
    TEST("thePowerFollowsEveryGreenBeamAndEveryHero");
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

    // A hero another hero shoves has the power too, and goes into the wall.
    Layers shoving { { "....." }, { " C # " } };
    place(shoving, cell(0, 0), emitter(MoveDirection::Right));
    const Puzzle puzzle2 = makePuzzle(shoving);
    GameState pair = rules::initialState(puzzle2);
    pair.players.push_back({ .id = 50, .cell = cell(2, 0),
        .character = CharacterType::Rogue, .controller = 50 });
    CHECK(rules::beamAdmits(puzzle2, pair, cell(2, 0), cell(3, 0)));
    const auto shove = [&](const GameState& state) {
        return rules::scopedStep(puzzle2, state, MoveDirection::Right, {},
            { .actors = { state.players[0].id } });
    };
    const GameState shoved = shove(pair);
    CHECK(shoved.players[0].cell == cell(2, 0));
    CHECK(shoved.players[1].cell == cell(3, 0));
    CHECK(!shoved.players[0].dead);
    CHECK(!shoved.players[1].dead);
    // Without the light the wall stops the same shove.
    GameState dark = pair;
    dark.movables[movableAt(dark, cell(0, 0))].fallen = true;
    CHECK(shove(dark).players[0].cell == cell(1, 0));
    CHECK(shove(dark).players[1].cell == cell(2, 0));
    // Taking the step themselves, both walk on, the second into the wall.
    const GameState together = rules::step(puzzle2, pair, MoveDirection::Right);
    CHECK(together.players[0].cell == cell(2, 0));
    CHECK(together.players[1].cell == cell(3, 0));
    CHECK(!together.players[1].dead);
}

void testTerrainHoldsAHeroWhenItsBeamIsCut()
{
    TEST("terrainHoldsAHeroWhenItsBeamIsCut");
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
    CHECK(rules::unitsStuckInTerrain(puzzle, state).empty());
    // A step that leaves the beam alone leaves the hero alone.
    const GameState waited = rules::step(puzzle, state);
    CHECK(!waited.players[1].dead);
    CHECK(waited == state);

    // The other hero pushes the rock down into the beam.
    const rules::StepResult cut = rules::stepWithEvents(puzzle, state, MoveDirection::Down);
    CHECK(cut.state.movables[movableAt(cut.state, cell(1, 2))].type == TileType::Rock);
    CHECK(cut.state.players[0].cell == cell(1, 1));
    CHECK(!rules::beamLights(rules::traceBeams(puzzle, cut.state), cell(2, 2), BeamColor::Green));
    CHECK(!rules::anyPlayerDead(cut.state));
    CHECK(cut.state.players[1].cell == cell(2, 2));
    CHECK(cut.pressurePlateActivityChanged);
    CHECK((rules::unitsStuckInTerrain(puzzle, cut.state) ==
        std::vector<rules::UnitAt> { { EntityKind::Player, 1 } }));
    // They cannot leave by themselves, not into the open either, and with the
    // light back they can.
    const rules::StepScope inTheWall { .actors = { state.players[1].id } };
    CHECK(rules::scopedStep(puzzle, cut.state, MoveDirection::Right, {}, inTheWall).players[1].cell == cell(2, 2));
    GameState litAgain = cut.state;
    litAgain.movables[movableAt(litAgain, cell(1, 2))].dead = true;
    CHECK(rules::scopedStep(puzzle, litAgain, MoveDirection::Right, {}, inTheWall).players[1].cell == cell(3, 2));

    // The same when only the pusher is in the action's scope: the hero in
    // the wall is scenery to it, and waits there all the same.
    const rules::StepResult scoped = rules::scopedStepWithEvents(
        puzzle, state, MoveDirection::Down, {}, { .actors = { state.players[0].id } });
    CHECK(scoped.state == cut.state);

    // An emitter that sinks, turns away or is pushed aside does the same.
    GameState turned = state;
    turned.movables[movableAt(turned, cell(0, 2))].quarterTurns = 1;
    CHECK((rules::unitsStuckInTerrain(puzzle, turned) ==
        std::vector<rules::UnitAt> { { EntityKind::Player, 1 } }));
    CHECK(!rules::step(puzzle, turned).players[1].dead);
    GameState sunk = state;
    sunk.movables[movableAt(sunk, cell(0, 2))].fallen = true;
    CHECK((rules::unitsStuckInTerrain(puzzle, sunk) ==
        std::vector<rules::UnitAt> { { EntityKind::Player, 1 } }));

    // Heroes on open ground are never the beam's to lose.
    GameState outside = state;
    outside.players[1].cell = cell(3, 2);
    outside.movables[movableAt(outside, cell(0, 2))].fallen = true;
    CHECK(rules::unitsStuckInTerrain(puzzle, outside).empty());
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
    return loadWithBeamPower(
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
    const auto longStep = loadWithBeamPower(definition, "red long step");
    const auto before = rules::initialState(longStep);
    const auto unlocked = rules::step(longStep, before, MoveDirection::Right);
    CHECK(unlocked.players[0].cell == before.players[0].cell);
    CHECK(unlocked.unlockedGates == std::vector<GridPosition3> { cell(3, 2) });
    CHECK(rules::step(longStep, unlocked, MoveDirection::Right).players[0].cell == cell(3, 2));

    definition = redGateDefinition();
    definition.layers.resize(3, std::vector<std::string>(5, std::string(9, ' ')));
    place(definition.layers, cell(2, 2, 2), TileType::Rock);
    const auto support = loadWithBeamPower(definition, "red gate support");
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
    const auto conveyor = loadWithBeamPower(definition, "red passive gate attempt");
    auto rider = rules::initialState(conveyor);
    rider.players[0].cell = cell(1, 2);
    const auto carried = rules::step(conveyor, rider);
    CHECK(carried.players[0].cell == rider.players[0].cell);
    CHECK(carried.unlockedGates.empty());
    definition = redGateDefinition();
    place(definition.layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
    const auto pink = loadWithBeamPower(definition, "red and pink gate attempt");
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
    const auto puzzle = loadWithBeamPower(definition, "red inverted gate");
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
        const Puzzle puzzle = loadWithBeamPower({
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
    const Puzzle portal = loadWithBeamPower({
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
    CHECK(rules::step(dangerous, rules::initialState(dangerous), MoveDirection::Right) ==
        rules::initialState(dangerous));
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

// An open floor with one orange beam running down column `lit`.
Layers litColumnLayers(int lit, std::string row)
{
    const std::size_t width = row.size();
    Layers layers { std::vector<std::string>(3, std::string(width, '.')),
        { std::string(width, ' '), std::string(width, ' '), std::move(row) } };
    place(layers, cell(lit, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    return layers;
}

void testOrangeBeamsMultiplyACrystalsStepDistance()
{
    TEST("orangeBeamsMultiplyACrystalsStepDistance");
    for (const TileType type : { TileType::Crystal, TileType::SkippingCrystal,
             TileType::Rock, TileType::RoundRock, TileType::Ice }) {
        for (int count = 0; count <= 2; ++count) {
            Layers layers(2, std::vector<std::string>(5, std::string(12, ' ')));
            layers[0] = std::vector<std::string>(5, std::string(12, '.'));
            place(layers, cell(2, 2), TileType::Player);
            place(layers, cell(3, 2), type);
            // The hero beside it stays out of the light and walks one tile.
            if (count >= 1) place(layers, cell(3, 0), emitter(MoveDirection::Down, BeamColor::Orange));
            if (count >= 2) place(layers, cell(3, 4), emitter(MoveDirection::Up, BeamColor::Orange));
            const Puzzle puzzle = makePuzzle(layers);
            const GameState before = rules::initialState(puzzle);
            const std::size_t stone = movableAt(before, cell(3, 2));
            const int step = tileTypeIsCrystal(type) ? 1 << count : 1;
            CHECK(rules::unitStepDistance(puzzle, before, { EntityKind::Movable, stone }) == step);
            CHECK(rules::heroStepDistance(puzzle, before, 0) == 1);
            const GameState after = rules::step(puzzle, before, MoveDirection::Right);
            CHECK(after.players[0].cell == cell(3, 2));
            CHECK(after.movables[stone].cell == cell(3 + step, 2));
            CHECK(after.movables[stone].type == type);
            GameState undone = after;
            StateDelta::between(before, after).inverted().applyTo(undone);
            CHECK(undone == before);
        }
    }

    // Other colors leave a crystal's step alone, and so does a dark emitter.
    for (const BeamColor color : { BeamColor::Green, BeamColor::Pink, BeamColor::Blue,
             BeamColor::Yellow, BeamColor::Red }) {
        Layers layers = litColumnLayers(3, "  CQ    ");
        place(layers, cell(3, 0), emitter(MoveDirection::Down, color));
        place(layers, cell(3, 2), TileType::Crystal);
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = rules::initialState(puzzle);
        CHECK(rules::unitStepDistance(puzzle, before, { EntityKind::Movable, movableAt(before, cell(3, 2)) }) == 1);
    }
    Layers dark = litColumnLayers(3, "  C     ");
    place(dark, cell(3, 2), TileType::Crystal);
    const Puzzle unpowered = Puzzle::loadFromDefinition({ .layers = dark }, "dark emitter");
    const GameState before = rules::initialState(unpowered);
    const GameState after = rules::step(unpowered, before, MoveDirection::Right);
    CHECK(after.movables[movableAt(before, cell(3, 2))].cell == cell(4, 2));
}

void testOrangeLightCarriesACrystalTwoTilesOnEveryPush()
{
    TEST("orangeLightCarriesACrystalTwoTilesOnEveryPush");
    // Hero and crystal in one beam along their row: every push is a leap for
    // both, and they stay as far apart as they began.
    for (const TileType type : { TileType::Crystal, TileType::SkippingCrystal }) {
        Layers layers { { "..........." }, { "C          " } };
        place(layers, cell(2, 0), type);
        place(layers, cell(10, 0), emitter(MoveDirection::Left, BeamColor::Orange));
        const Puzzle puzzle = makePuzzle(layers);
        GameState state = rules::initialState(puzzle);
        const std::size_t crystal = movableAt(state, cell(2, 0));
        for (const int push : { 1, 2, 3 }) {
            state = rules::step(puzzle, state, MoveDirection::Right);
            CHECK(state.players[0].cell == cell(2 * push, 0));
            CHECK(state.movables[crystal].cell == cell(2 + 2 * push, 0));
        }
        // One tile is left before the emitter. There is no shorter fallback.
        const GameState blocked = rules::step(puzzle, state, MoveDirection::Right);
        CHECK(blocked.players[0].cell == cell(6, 0));
        CHECK(blocked.movables == state.movables);
    }

    // Out of the light it is an ordinary block, even for a leaping hero.
    Layers layers = litColumnLayers(1, " C       ");
    place(layers, cell(3, 2), TileType::Crystal);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const GameState after = rules::step(puzzle, before, MoveDirection::Right);
    CHECK(after.players[0].cell == cell(3, 2));
    CHECK(after.movables[movableAt(before, cell(3, 2))].cell == cell(4, 2));
}

void testLitCrystalsOnlyVisitTheirEndpoints()
{
    TEST("litCrystalsOnlyVisitTheirEndpoints");
    for (const TileType type : { TileType::Crystal, TileType::SkippingCrystal }) {
        for (const TileType middle : { TileType::Wall, TileType::Rock,
                 TileType::PressurePlate, TileType::ConveyorLeft }) {
            Layers layers = litColumnLayers(2, " C     ");
            place(layers, cell(2, 2), type);
            place(layers, cell(3, 2), middle);
            const Puzzle puzzle = makePuzzle(layers);
            const GameState before = rules::initialState(puzzle);
            const auto after = rules::stepWithEvents(puzzle, before, MoveDirection::Right);
            CHECK(after.state.players[0].cell == cell(2, 2));
            CHECK(after.state.movables[movableAt(before, cell(2, 2))].cell == cell(4, 2));
            CHECK(!after.pressurePlateActivityChanged);
            if (middle == TileType::Rock) {
                CHECK(after.state.movables[movableAt(before, cell(3, 2))].cell == cell(3, 2));
            }
        }
        for (const TileType support : { TileType::Water, TileType::Air }) {
            Layers layers = litColumnLayers(2, " C     ");
            place(layers, cell(2, 2), type);
            place(layers, cell(3, 2, 0), support);
            const Puzzle puzzle = makePuzzle(layers);
            const GameState before = rules::initialState(puzzle);
            const GameState after = rules::step(puzzle, before, MoveDirection::Right);
            const auto& crystal = after.movables[movableAt(before, cell(2, 2))];
            CHECK(crystal.cell == cell(4, 2));
            CHECK(!crystal.dead && !crystal.fallen && !crystal.sliding);
        }
        // What stands at the far end still decides, whatever is nearer.
        for (const TileType end : { TileType::Wall, TileType::Rock }) {
            Layers layers = litColumnLayers(2, " C     ");
            place(layers, cell(2, 2), type);
            place(layers, cell(4, 2), end);
            const Puzzle puzzle = makePuzzle(layers);
            const GameState before = rules::initialState(puzzle);
            const GameState after = rules::step(puzzle, before, MoveDirection::Right);
            CHECK(after.players[0].cell == cell(1, 2));
            CHECK(after.movables == before.movables);
        }
    }

    // A fence between is leapt; one beside an unlit crystal is not.
    for (const bool lit : { false, true }) {
        Layers layers = litColumnLayers(lit ? 2 : 6, " C     ");
        place(layers, cell(2, 2), TileType::Crystal);
        const Puzzle puzzle = loadWithBeamPower({ .layers = layers,
            .fences = { { cell(2, 2), TileType::FenceEast } } }, "crystal over a fence");
        const GameState before = rules::initialState(puzzle);
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.movables[movableAt(before, cell(2, 2))].cell == cell(lit ? 4 : 2, 2));
    }

    // A plain crystal that lands in water sinks there.
    Layers layers = litColumnLayers(2, " C     ");
    place(layers, cell(2, 2), TileType::Crystal);
    place(layers, cell(4, 2, 0), TileType::Water);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const GameState after = rules::step(puzzle, before, MoveDirection::Right);
    const auto& sunk = after.movables[movableAt(before, cell(2, 2))];
    CHECK(sunk.cell == cell(4, 2));
    CHECK(sunk.fallen);
}

void testLitCrystalsLeapWhateverMovesThem()
{
    TEST("litCrystalsLeapWhateverMovesThem");
    // Momentum and belts.
    for (const bool slide : { false, true }) {
        Layers layers = litColumnLayers(2, "   #  C");
        place(layers, cell(0, 1), TileType::Crystal);
        if (!slide) place(layers, cell(2, 2), TileType::ConveyorRight);
        const Puzzle puzzle = makePuzzle(layers);
        GameState before = rules::initialState(puzzle);
        const std::size_t crystal = movableAt(before, cell(0, 1));
        before.movables[crystal].cell = cell(2, 2);
        if (slide) before.movables[crystal].sliding = MoveDirection::Right;
        const GameState after = rules::step(puzzle, before);
        CHECK(after.movables[crystal].cell == cell(4, 2));
    }

    // Force Push.
    {
        Layers layers = litColumnLayers(2, " C       ");
        place(layers, cell(2, 2), TileType::Crystal);
        const Puzzle puzzle = makePuzzle(layers);
        GameState before = rules::initialState(puzzle);
        before.players[0].abilityGrants.grant(CharacterAbility::ForcePush);
        before.players[0].facing = MoveDirection::Right;
        const auto after = rules::activate(puzzle, before);
        CHECK(after.has_value());
        if (after) CHECK(after->movables[movableAt(before, cell(2, 2))].cell == cell(4, 2));
    }

    // A linked partner repeats the move by its own light.
    {
        const Vec3 blue { 0.2f, 0.4f, 1.0f };
        Layers layers = litColumnLayers(5, " CR      ");
        place(layers, cell(5, 2), TileType::Crystal);
        const Puzzle puzzle = loadWithBeamPower({ .layers = layers, .objectLinks = {
            { .cell = cell(2, 2), .color = blue }, { .cell = cell(5, 2), .color = blue } } },
            "linked crystal");
        const GameState before = rules::initialState(puzzle);
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.movables[movableAt(before, cell(2, 2))].cell == cell(3, 2));
        CHECK(after.movables[movableAt(before, cell(5, 2))].cell == cell(7, 2));
    }

    // A hero a Druid turned to crystal is one, and stays what it was.
    {
        Layers layers = litColumnLayers(2, " C      ");
        place(layers, cell(2, 2), TileType::Crystal);
        const Puzzle puzzle = makePuzzle(layers);
        GameState before = rules::initialState(puzzle);
        const std::size_t crystal = movableAt(before, cell(2, 2));
        before.movables[crystal].crystalOrigin = GameState::CrystalOrigin {
            .character = CharacterType::Ranger, .controller = 63 };
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.movables[crystal].cell == cell(4, 2));
        CHECK(after.movables[crystal].crystalOrigin == before.movables[crystal].crystalOrigin);
    }
}

void testAThiefPullsALitCrystalOnlyWithAStepAsLong()
{
    TEST("aThiefPullsALitCrystalOnlyWithAStepAsLong");
    for (const bool heroLit : { false, true }) {
        Layers layers = litColumnLayers(1, " QC      ");
        place(layers, cell(1, 2), TileType::Crystal);
        if (heroLit) place(layers, cell(2, 0), emitter(MoveDirection::Down, BeamColor::Orange));
        const Puzzle puzzle = makePuzzle(layers, CharacterType::Thief);
        GameState before = rules::initialState(puzzle);
        before.players[0].character = CharacterType::Thief;
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.players[0].cell == cell(heroLit ? 4 : 3, 2));
        CHECK(after.movables[movableAt(before, cell(1, 2))].cell == cell(heroLit ? 3 : 1, 2));
    }
}

void testPushChainsFollowALeapingCrystal()
{
    TEST("pushChainsFollowALeapingCrystal");
    for (const bool blocked : { false, true }) {
        // The first rock is leapt. The one where the crystal lands is pushed.
        Layers layers = litColumnLayers(2, " C RR    ");
        place(layers, cell(2, 2), TileType::Crystal);
        if (blocked) place(layers, cell(5, 2), TileType::Wall);
        const Puzzle puzzle = makePuzzle(layers, CharacterType::Knight);
        GameState before = rules::initialState(puzzle);
        before.players[0].character = CharacterType::Knight;
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.players[0].cell == cell(blocked ? 1 : 2, 2));
        CHECK(after.movables[movableAt(before, cell(2, 2))].cell == cell(blocked ? 2 : 4, 2));
        CHECK(after.movables[movableAt(before, cell(3, 2))].cell == cell(3, 2));
        CHECK(after.movables[movableAt(before, cell(4, 2))].cell == cell(blocked ? 4 : 5, 2));
    }
}

void testLitSkippingCrystalsHopTwoTilesOverWater()
{
    TEST("litSkippingCrystalsHopTwoTilesOverWater");
    for (const bool lit : { false, true }) {
        // Shore at 0 to 2, water at 3 to 9, the emitter beyond it.
        Layers layers { { "...WWWWWWW." }, { " C         " } };
        place(layers, cell(2, 0), TileType::SkippingCrystal);
        place(layers, cell(10, 0), lit ? emitter(MoveDirection::Left, BeamColor::Orange) : TileType::Rock);
        const Puzzle puzzle = makePuzzle(layers);
        GameState state = rules::initialState(puzzle);
        const std::size_t crystal = movableAt(state, cell(2, 0));
        // The light reaches the hero through the crystal; keep it to one tile.
        if (lit) state.players[0].cell = cell(0, 0);
        state = rules::step(puzzle, state, MoveDirection::Right);
        std::vector<int> stops { state.movables[crystal].cell.x };
        for (int hop = 0; hop < 12 && state.movables[crystal].sliding; ++hop) {
            state = rules::step(puzzle, state);
            if (state.movables[crystal].cell.x != stops.back()) stops.push_back(state.movables[crystal].cell.x);
        }
        // At the end of the way orange light still holds it up over the water.
        CHECK(state.movables[crystal].fallen == !lit);
        CHECK(stops == (lit ? std::vector { 4, 6, 8 } : std::vector { 3, 4, 5, 6, 7, 8, 9 }));
    }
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
    const Puzzle portal = loadWithBeamPower({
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

void testOrangeLightHoldsUpOverWater()
{
    TEST("orange light holds heroes up over water while it is on them");
    Layers layers { { "..WWWW." }, { "C      " } };
    place(layers, cell(6, 0), emitter(MoveDirection::Left, BeamColor::Orange));
    const Puzzle puzzle = makePuzzle(layers);
    GameState state = rules::initialState(puzzle);
    for (const int x : { 2, 4 }) {
        state = rules::step(puzzle, state, MoveDirection::Right);
        CHECK(state.players[0].cell == cell(x, 0));
        CHECK(!state.players[0].dead);
        CHECK(!rules::hasPendingMotion(puzzle, state));
    }
    CHECK(rules::step(puzzle, state, MoveDirection::Left).players[0].cell == cell(2, 0));
    // Without the light it is water like any other.
    state.movables[movableAt(state, cell(6, 0))].dead = true;
    const GameState dark = rules::step(puzzle, state);
    CHECK(dark.players[0].drowned);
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
        CHECK(after.players[0].cell == cell(3, 2, ladder ? 2 : 1));
        CHECK(!after.players[0].dead);
        if (!ladder) CHECK(after.movables[movableAt(state, cell(3, 2))].cell == cell(3, 2));
    }
}

void testOrangeStepsRetainOriginPortalTravel()
{
    TEST("orangeStepsRetainOriginPortalTravel");
    Layers layers { { "........", "........", "........" }, { "        ", " C      ", " o    q " } };
    place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Puzzle puzzle = loadWithBeamPower({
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

void testAShovedHeroGoesByItsOwnOrangeLight()
{
    TEST("aShovedHeroGoesByItsOwnOrangeLight");
    Layers layers { { "........", "........", "........" }, { "        ", "        ", " C C    " } };
    place(layers, cell(1, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    // Each goes by the light it stands in itself: the pusher two tiles to
    // reach the other, and that one two more.
    place(layers, cell(3, 0), emitter(MoveDirection::Down, BeamColor::Orange));
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const GameState after = rules::scopedStep(puzzle, before, MoveDirection::Right,
        {}, { .actors = { before.players[0].id } });
    CHECK(after.players[0].cell == cell(3, 2));
    CHECK(after.players[1].cell == cell(5, 2));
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

void testWitchInLitTerrainLeavesObjectsStuckInIt()
{
    TEST("witchInLitTerrainLeavesObjectsStuckInIt");
    for (const auto& definition : tileTypeDefinitions()) {
        const TileType type = definition.type;
        if (!tileTypeIsMovableObject(type) || tileTypeIsBeamEmitter(type)) continue;
        // A pad is never away from the water.
        if (type == TileType::LilyPad) continue;
        // Nothing moves a tree, and the front of a mirror sends her look elsewhere.
        if (type == TileType::Tree || (tileTypeIsMirror(type) && definition.name.ends_with("West"))) continue;
        for (const TileType stand : { TileType::Wall, TileType::Air }) {
            Layers layers { { ".......", ".......", "......." }, { "       ", "       ", "C      " } };
            place(layers, cell(2, 0), emitter(MoveDirection::Down, BeamColor::Green));
            place(layers, cell(2, 2), stand);
            place(layers, cell(5, 2), type);
            const Puzzle puzzle = makePuzzle(layers, CharacterType::Witch);
            GameState before = rules::initialState(puzzle);
            before.players[0].character = CharacterType::Witch;
            before.players[0].cell = cell(2, 2);
            // It would be in the line of a turret that faces west.
            before.players[0].dead = false;
            const auto subject = movableAt(before, cell(5, 2));
            const auto witch = before.players[0].id;
            const GameState after = rules::scopedStep(puzzle, before, MoveDirection::Right, {},
                { .actors = { witch } });
            CHECK(after.players[0].cell == cell(5, 2));
            CHECK(after.movables[subject].cell == cell(2, 2));
            // This turret ends up facing the witch.
            CHECK(after.players[0].dead == (type == TileType::TurretEast));
            CHECK(!after.movables[subject].dead);

            // Light that a mirror turns has no power on it.
            const bool stuck = stand == TileType::Wall &&
                (!tileTypeIsOrganic(type) || type == TileType::CrystalMagicMirrorNorthEast);
            CHECK(rules::isUnitLocked(puzzle, after, cell(2, 2)) == stuck);
            if (!stuck) continue;
            // Heroes that move units, each trying to take it to the left, where
            // the cell is free. The knight pushes it, and the thief walks away
            // from it.
            for (const auto& [mover, from] : { std::pair { CharacterType::Knight, 3 },
                     std::pair { CharacterType::Thief, 1 }, std::pair { CharacterType::Bard, 1 } }) {
                GameState state = after;
                state.players[0].character = mover;
                state.players[0].cell = cell(from, 2);
                const GameState pressed = rules::step(puzzle, state, MoveDirection::Left);
                CHECK(pressed.players[0].cell == cell(from == 1 ? 0 : 3, 2));
                CHECK(pressed.movables[subject].cell == cell(2, 2));
                CHECK(!pressed.movables[subject].dead);
            }
            // It drives, slides and falls no more than it is pushed.
            CHECK(!rules::hasPendingMotion(puzzle, after, true));
            GameState forced = after;
            forced.players[0].cell = cell(3, 2);
            forced.players[0].facing = MoveDirection::Left;
            forced.players[0].abilityGrants.grant(CharacterAbility::ForcePush);
            const auto launched = rules::activate(puzzle, forced);
            CHECK(!launched || launched->movables[subject].cell == cell(2, 2));
            // Without the light it stays where it is, unlike an organic unit.
            GameState dark = after;
            dark.movables[movableAt(dark, cell(2, 0))].dead = true;
            dark = rules::step(puzzle, dark);
            CHECK(dark.movables[subject].cell == cell(2, 2) && !dark.movables[subject].dead);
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

void testPinkTeleportCannotDisplaceAnEndpointOccupant()
{
    TEST("pinkTeleportCannotDisplaceAnEndpointOccupant");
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
            CHECK(!after.playerPushedAlly);
            if (character != CharacterType::Druid) {
                CHECK(after.state == before);
                CHECK(after.crystalChanges.empty());
                continue;
            }
            // The Druid reaches as far as the light would take them, and stays.
            CHECK(after.state.players[0].cell == before.players[0].cell);
            const auto changed = std::ranges::find_if(after.state.movables,
                [&](const auto& movable) { return movable.cell == cell(6, 2) && !movable.dead; });
            CHECK(changed != after.state.movables.end() &&
                changed->type == (kind == 2 ? TileType::Tree : TileType::Crystal));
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

void testPinkOpenEndsKillAtTheScreenEdge()
{
    TEST("pinkOpenEndsKillAtTheScreenEdge");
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

void testPinkActsOnSlidesAndBeltsAsOnWalks()
{
    TEST("pinkActsOnSlidesAndBeltsAsOnWalks");
    for (const bool sliding : { false, true }) {
        Layers layers { { "........", "........", "........" },
            { "        ", " C      ", "       R" } };
        place(layers, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
        if (!sliding) place(layers, cell(2, 2), TileType::ConveyorRight);
        const Puzzle puzzle = makePuzzle(layers);
        GameState before = rules::initialState(puzzle);
        before.players[0].cell = cell(2, 2);
        if (sliding) before.players[0].sliding = MoveDirection::Right;
        const GameState after = rules::step(puzzle, before);
        CHECK(after.players[0].cell == cell(6, 2));
        // At the end of the beam there is nowhere left to go.
        CHECK(!after.players[0].sliding);
        CHECK(rules::step(puzzle, after) == after);
        // Across the beam it slides as ever.
        if (sliding) {
            before.players[0].sliding = MoveDirection::Up;
            CHECK(rules::step(puzzle, before).players[0].cell == cell(2, 1));
        }
        // A slide that is there already ends.
        before = after;
        before.players[0].sliding = MoveDirection::Right;
        CHECK(rules::step(puzzle, before) == after);
    }
    // A slide into the open end is lost, as a walk is.
    {
        Layers open { { "........", "........", "........" },
            { "        ", " C      ", "        " } };
        place(open, cell(0, 2), emitter(MoveDirection::Right, BeamColor::Pink));
        const Puzzle puzzle = makePuzzle(open);
        GameState before = rules::initialState(puzzle);
        before.players[0].cell = cell(2, 2);
        before.players[0].sliding = MoveDirection::Right;
        CHECK(rules::step(puzzle, before).players[0].dead);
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
    CHECK(after.players[1].cell == cell(5, 2)); // A shove is as direct as a walk.
}

// What beams act on, and what they do not.
struct Subject {
    std::string_view name;
    EntityKind kind = EntityKind::Movable;
    TileType tile = TileType::Crystal;
};
constexpr std::array organicSubjects {
    Subject { "hero", EntityKind::Player, TileType::Player },
    Subject { "enemy", EntityKind::Enemy, TileType::Enemy },
    Subject { "crystal", EntityKind::Movable, TileType::Crystal },
    Subject { "skipping crystal", EntityKind::Movable, TileType::SkippingCrystal },
    Subject { "turret", EntityKind::Movable, TileType::TurretNorth },
};
constexpr std::array inertSubjects {
    Subject { "rock", EntityKind::Movable, TileType::Rock },
    Subject { "round rock", EntityKind::Movable, TileType::RoundRock },
    Subject { "ice", EntityKind::Movable, TileType::Ice },
};

// A hero at (1, 2) that pushes anything, and the subject beside it. The beams
// come down their columns, so each lights one cell of the row.
struct Lane {
    Layers layers { std::vector<std::string>(5, std::string(12, '.')),
        std::vector<std::string>(5, std::string(12, ' ')) };
    Puzzle::Definition definition {};

    explicit Lane(const Subject& subject, bool pusher = true)
    {
        if (pusher) put(1, TileType::Player);
        put(2, subject.tile);
    }
    Lane& put(int x, TileType tile)
    {
        place(layers, cell(x, 2), tile);
        return *this;
    }
    Lane& light(int x, BeamColor color)
    {
        const bool taken = layers[1][0][static_cast<std::size_t>(x)] != ' ';
        place(layers, cell(x, taken ? 4 : 0),
            emitter(taken ? MoveDirection::Up : MoveDirection::Down, color));
        return *this;
    }
    [[nodiscard]] Puzzle load()
    {
        definition.layers = layers;
        return loadWithBeamPower(definition, "organic lane");
    }
};

GameState laneState(const Puzzle& puzzle, CharacterType pusher = CharacterType::Knight)
{
    GameState state = rules::initialState(puzzle);
    if (!state.players.empty()) state.players[0].character = pusher;
    // Enemies beside a hero attack it, which is not what these tests are about.
    for (auto& player : state.players) {
        player.abilityGrants.grant(CharacterAbility::PushEnemy);
        player.abilityGrants.grant(CharacterAbility::AttackImmunity);
    }
    return state;
}

// The subject's record, found where the lane put it.
struct Found {
    GridPosition3 cell {};
    bool dead = false;
};
Found find(const GameState& before, const GameState& after, const Subject& subject,
    GridPosition3 start = { 2, 2, 1 })
{
    const auto read = [&](const auto& units, const auto& now) {
        for (std::size_t index = 0; index < units.size(); ++index) {
            if (units[index].cell == start) {
                return Found { now[index].cell, now[index].dead };
            }
        }
        return Found {};
    };
    return subject.kind == EntityKind::Player ? read(before.players, after.players)
        : subject.kind == EntityKind::Enemy   ? read(before.enemies, after.enemies)
                                              : read(before.movables, after.movables);
}

GameState pushRight(const Puzzle& puzzle, const GameState& before)
{
    const auto after = rules::scopedStep(puzzle, before, MoveDirection::Right, {},
        { .actors = { before.players[0].id } });
    GameState undone = after;
    StateDelta::between(before, after).inverted().applyTo(undone);
    CHECK(undone == before);
    return after;
}

void testUnitsKnowWhetherTheyAreOrganic()
{
    TEST("unitsKnowWhetherTheyAreOrganic");
    const auto organic = [](const Subject& subject) {
        const Puzzle puzzle = Lane(subject).light(2, BeamColor::Orange).load();
        const GameState state = laneState(puzzle);
        const auto unit = rules::liveUnitAt(state, cell(2, 2));
        CHECK(unit.has_value());
        const bool is = unit && rules::unitIsOrganic(state, *unit);
        CHECK(!unit || rules::unitStepDistance(puzzle, state, *unit) == (is ? 2 : 1));
        return is;
    };
    for (const Subject& subject : organicSubjects) CHECK(organic(subject));
    for (const Subject& subject : inertSubjects) CHECK(!organic(subject));
    for (const TileType tile : { TileType::Gem, TileType::RobotNorth,
             TileType::PlainMirrorNorthWest, TileType::BeamEmitterBlueNorth }) {
        CHECK(!organic({ "", EntityKind::Movable, tile }));
    }
}

void testGreenLetsEveryPushedOrganicUnitIntoTerrain()
{
    TEST("greenLetsEveryPushedOrganicUnitIntoTerrain");
    const auto pushed = [](const Subject& subject, bool from, bool into) {
        Lane lane(subject);
        lane.put(3, TileType::Wall);
        if (from) lane.light(2, BeamColor::Green);
        if (into) lane.light(3, BeamColor::Green);
        const Puzzle puzzle = lane.load();
        const GameState before = laneState(puzzle);
        const GameState after = pushRight(puzzle, before);
        const Found unit = find(before, after, subject);
        CHECK(!unit.dead);
        CHECK(after.players[0].cell == cell(unit.cell == cell(3, 2) ? 2 : 1, 2));
        return unit.cell;
    };
    for (const Subject& subject : organicSubjects) {
        CHECK(pushed(subject, true, true) == cell(3, 2));
        CHECK(pushed(subject, false, true) == cell(2, 2));
        CHECK(pushed(subject, true, false) == cell(2, 2));
    }
    for (const Subject& subject : inertSubjects) {
        CHECK(pushed(subject, true, true) == cell(2, 2));
    }

    // Across a fence as well, which needs no terrain on either side.
    for (const Subject& subject : organicSubjects) {
        for (const bool lit : { false, true }) {
            Lane lane(subject);
            lane.definition.fences = { { cell(2, 2), TileType::FenceEast } };
            if (lit) lane.light(2, BeamColor::Green).light(3, BeamColor::Green);
            const Puzzle puzzle = lane.load();
            const GameState before = laneState(puzzle);
            CHECK(find(before, pushRight(puzzle, before), subject).cell == cell(lit ? 3 : 2, 2));
        }
    }
}

void testTerrainHoldsEveryOrganicUnitWhenTheLightGoes()
{
    TEST("terrainHoldsEveryOrganicUnitWhenTheLightGoes");
    for (const Subject& subject : organicSubjects) {
        const Puzzle puzzle = Lane(subject).put(3, TileType::Wall)
            .light(2, BeamColor::Green).light(3, BeamColor::Green).load();
        const GameState before = laneState(puzzle);
        const GameState inside = pushRight(puzzle, before);
        CHECK(rules::unitsStuckInTerrain(puzzle, inside).empty());
        CHECK(!find(before, rules::step(puzzle, inside), subject).dead);
        GameState dark = inside;
        dark.movables[movableAt(dark, cell(3, 0))].quarterTurns = 1;
        CHECK(rules::unitsStuckInTerrain(puzzle, dark).size() == 1);
        const Found lost = find(before, rules::step(puzzle, dark), subject);
        CHECK(!lost.dead);
        CHECK(lost.cell == cell(3, 2));
    }
}

void testOrangeLengthensEveryMoveOfEveryOrganicUnit()
{
    TEST("orangeLengthensEveryMoveOfEveryOrganicUnit");
    for (int beams = 0; beams <= 2; ++beams) {
        const auto lit = [&](const Subject& subject, bool pusher = true) {
            Lane lane(subject, pusher);
            for (int beam = 0; beam < beams; ++beam) lane.light(2, BeamColor::Orange);
            return lane;
        };
        for (const Subject& subject : organicSubjects) {
            const int far = 2 + (1 << beams);
            {
                const Puzzle puzzle = lit(subject).load();
                const GameState before = laneState(puzzle);
                const GameState after = pushRight(puzzle, before);
                CHECK(find(before, after, subject).cell == cell(far, 2));
                CHECK(after.players[0].cell == cell(2, 2));
            }
            // Over what is between, and not at all when the far end is taken.
            if (beams == 1) {
                const Puzzle over = lit(subject).put(3, TileType::Wall).load();
                const GameState before = laneState(over);
                CHECK(find(before, pushRight(over, before), subject).cell == cell(4, 2));
                const Puzzle blocked = lit(subject).put(4, TileType::Wall).load();
                const GameState start = laneState(blocked);
                const GameState held = pushRight(blocked, start);
                CHECK(find(start, held, subject).cell == cell(2, 2));
                CHECK(held.players[0].cell == cell(1, 2));
            }
            // Its own momentum, and a belt under it.
            for (const bool belt : { false, true }) {
                Lane lane = lit(subject, false);
                place(lane.layers, cell(11, 4), TileType::Player);
                // A belt fills its cell, so its rider is written beside it.
                const GridPosition3 written = belt ? cell(0, 1) : cell(2, 2);
                if (belt) {
                    lane.put(2, TileType::ConveyorRight);
                    place(lane.layers, written, subject.tile);
                }
                const Puzzle puzzle = lane.load();
                GameState before = rules::initialState(puzzle);
                const auto unit = rules::liveUnitAt(before, written);
                CHECK(unit.has_value());
                if (!unit) continue;
                const auto start = [&](auto& units) {
                    units[unit->index].cell = cell(2, 2);
                    if (!belt) units[unit->index].sliding = MoveDirection::Right;
                };
                if (subject.kind == EntityKind::Player) start(before.players);
                else if (subject.kind == EntityKind::Enemy) start(before.enemies);
                else start(before.movables);
                CHECK(find(before, rules::step(puzzle, before), subject).cell == cell(far, 2));
            }
        }
        for (const Subject& subject : inertSubjects) {
            const Puzzle puzzle = lit(subject).load();
            const GameState before = laneState(puzzle);
            CHECK(find(before, pushRight(puzzle, before), subject).cell == cell(3, 2));
        }
    }
}

void testPinkTakesEveryPushedOrganicUnitToTheEndpoint()
{
    TEST("pinkTakesEveryPushedOrganicUnitToTheEndpoint");
    enum class End { Emitter, Wall, Rock, Void };
    const auto pushed = [](const Subject& subject, End end) {
        // The hero pushes a rock that keeps the light off it, and the rock
        // pushes the subject at (3, 2). Toward the emitter the endpoint is the
        // first lit cell. Away from it, it is the last one, or the void.
        Layers layers { std::vector<std::string>(3, std::string(9, '.')),
            std::vector<std::string>(3, std::string(9, ' ')) };
        place(layers, cell(1, 2), TileType::Player);
        place(layers, cell(3, 2), subject.tile);
        if (end == End::Emitter) {
            place(layers, cell(2, 2), TileType::Rock);
            place(layers, cell(8, 2), emitter(MoveDirection::Left, BeamColor::Pink));
        } else {
            place(layers, cell(2, 2), emitter(MoveDirection::Right, BeamColor::Pink));
            if (end != End::Void) place(layers, cell(7, 2), TileType::Rock);
            if (end == End::Wall) place(layers, cell(6, 2), TileType::Wall);
        }
        place(layers, cell(5, 2), TileType::Enemy); // Passed over.
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = laneState(puzzle);
        const GameState after = pushRight(puzzle, before);
        CHECK(after.enemies.size() == before.enemies.size());
        const Found unit = find(before, after, subject, cell(3, 2));
        CHECK(after.players[0].cell == cell(unit.cell == cell(3, 2) ? 1 : 2, 2));
        CHECK(after.movables[movableAt(before, cell(2, 2))].cell ==
            cell(unit.cell == cell(3, 2) ? 2 : 3, 2));
        return unit;
    };
    for (const Subject& subject : organicSubjects) {
        CHECK(pushed(subject, End::Emitter).cell == cell(7, 2));
        CHECK(pushed(subject, End::Rock).cell == cell(6, 2));
        // The last lit cell is inside the wall, and pink alone does not admit.
        CHECK(pushed(subject, End::Wall).cell == cell(3, 2));
        CHECK(pushed(subject, End::Void).dead);
    }
    for (const Subject& subject : inertSubjects) {
        CHECK(pushed(subject, End::Emitter).cell == cell(4, 2));
        CHECK(pushed(subject, End::Void).cell == cell(4, 2));
    }

    // A taken endpoint stops the push, and what it carries goes along.
    for (const bool taken : { false, true }) {
        Layers layers { { "........." }, { " CR      " }, { "         " } };
        place(layers, cell(3, 0), TileType::Crystal);
        place(layers, cell(3, 0, 2), TileType::Rock);
        place(layers, cell(8, 0), emitter(MoveDirection::Left, BeamColor::Pink));
        if (taken) place(layers, cell(7, 0), TileType::Crystal);
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = laneState(puzzle);
        const GameState after = pushRight(puzzle, before);
        CHECK(after.players[0].cell == cell(taken ? 1 : 2, 0));
        CHECK(after.movables[movableAt(before, cell(3, 0))].cell == cell(taken ? 3 : 7, 0));
        CHECK(after.movables[movableAt(before, cell(3, 0, 2))].cell == cell(taken ? 3 : 7, 0, 2));
    }
}

void testBlueOnAPushedUnitCarriesThePushFurther()
{
    TEST("blueOnAPushedUnitCarriesThePushFurther");
    const auto pushed = [](const Subject& subject, int beams, int rocks) {
        Lane lane(subject);
        for (int beam = 0; beam < beams; ++beam) lane.light(2, BeamColor::Blue);
        for (int rock = 0; rock < rocks; ++rock) lane.put(3 + rock, TileType::Rock);
        const Puzzle puzzle = lane.load();
        const GameState before = laneState(puzzle, CharacterType::Rogue);
        const GameState after = pushRight(puzzle, before);
        const bool moved = find(before, after, subject).cell == cell(3, 2);
        CHECK(after.players[0].cell == cell(moved ? 2 : 1, 2));
        for (int rock = 0; rock < rocks; ++rock) {
            CHECK(after.movables[movableAt(before, cell(3 + rock, 2))].cell ==
                cell(3 + rock + (moved ? 1 : 0), 2));
        }
        return moved;
    };
    for (int beams = 0; beams <= 2; ++beams) {
        for (int rocks = 0; rocks <= 3; ++rocks) {
            for (const Subject& subject : organicSubjects) {
                CHECK(pushed(subject, beams, rocks) == (rocks <= beams));
            }
            for (const Subject& subject : inertSubjects) {
                CHECK(pushed(subject, beams, rocks) == (rocks == 0));
            }
        }
    }
    // It adds to a push that arrives, and starts none: a hero without any
    // power still moves nothing.
    Lane lane({ "", EntityKind::Movable, TileType::Crystal });
    const Puzzle puzzle = lane.light(2, BeamColor::Blue).load();
    const GameState before = laneState(puzzle, CharacterType::Cleric);
    CHECK(pushRight(puzzle, before).movables == before.movables);
}

void testYellowOnAPushedUnitBreaksTheStoneThatStopsIt()
{
    TEST("yellowOnAPushedUnitBreaksTheStoneThatStopsIt");
    for (const TileType stone : { TileType::Rock, TileType::RoundRock,
             TileType::Crystal, TileType::SkippingCrystal }) {
        for (const CharacterType pusher : { CharacterType::Rogue, CharacterType::Knight }) {
            const auto broken = [&](const Subject& subject) {
                const Puzzle puzzle = Lane(subject).put(3, stone).put(4, TileType::Wall)
                    .light(2, BeamColor::Yellow).load();
                const GameState before = laneState(puzzle, pusher);
                const GameState after = pushRight(puzzle, before);
                // Everything else stays put for this step.
                CHECK(after.players[0].cell == cell(1, 2));
                CHECK(find(before, after, subject).cell == cell(2, 2));
                CHECK(!find(before, after, subject).dead);
                const bool gone = after.movables[movableAt(before, cell(3, 2))].dead;
                if (gone) {
                    CHECK(find(before, pushRight(puzzle, after), subject).cell == cell(3, 2));
                }
                return gone;
            };
            for (const Subject& subject : organicSubjects) CHECK(broken(subject));
            for (const Subject& subject : inertSubjects) CHECK(!broken(subject));
        }
    }
    // Pushing still comes first, and a wall is no stone.
    for (const bool wall : { false, true }) {
        Lane lane({ "", EntityKind::Movable, TileType::Crystal });
        lane.put(3, wall ? TileType::Wall : TileType::Rock).light(2, BeamColor::Yellow);
        const Puzzle puzzle = lane.load();
        const GameState before = laneState(puzzle);
        const GameState after = pushRight(puzzle, before);
        CHECK(after.players[0].cell == cell(wall ? 1 : 2, 2));
        CHECK(std::ranges::none_of(after.movables, &GameState::Movable::dead));
    }
    // The hero's own light breaks the stone next to it, but only once the
    // light further along the line has found nothing to break.
    for (const bool stone : { false, true }) {
        Lane lane({ "", EntityKind::Movable, TileType::Crystal });
        lane.put(3, stone ? TileType::Rock : TileType::Wall).put(4, TileType::Wall)
            .light(1, BeamColor::Yellow).light(2, BeamColor::Yellow);
        const Puzzle puzzle = lane.load();
        const GameState before = laneState(puzzle);
        const GameState after = pushRight(puzzle, before);
        CHECK(after.movables[movableAt(before, cell(2, 2))].dead == !stone);
        if (stone) CHECK(after.movables[movableAt(before, cell(3, 2))].dead);
    }
}

void testRedOnAPushedUnitUnlocksTheGateAheadOfIt()
{
    TEST("redOnAPushedUnitUnlocksTheGateAheadOfIt");
    const auto unlocked = [](const Subject& subject, Vec3 color) {
        Lane lane(subject);
        lane.put(3, TileType::Gate).light(2, BeamColor::Red);
        lane.definition.gates = { { .cell = cell(3, 2), .color = color } };
        const Puzzle puzzle = lane.load();
        const GameState before = laneState(puzzle);
        const GameState after = pushRight(puzzle, before);
        CHECK(after.players[0].cell == cell(1, 2));
        CHECK(find(before, after, subject).cell == cell(2, 2));
        const bool open = rules::isGateOpen(puzzle, after, puzzle.gates()[0]);
        CHECK(after.unlockedGates.size() == (open ? 1 : 0));
        if (open) CHECK(find(before, pushRight(puzzle, after), subject).cell == cell(3, 2));
        return open;
    };
    for (const Subject& subject : organicSubjects) {
        CHECK(unlocked(subject, { 1, 0, 0 }));
        CHECK(!unlocked(subject, { 0, 1, 0 }));
    }
    for (const Subject& subject : inertSubjects) CHECK(!unlocked(subject, { 1, 0, 0 }));
}

// Each color through each thing other than a hero's own push that moves a unit.
void testLightActsOnOrganicUnitsWhateverMovesThem()
{
    TEST("lightActsOnOrganicUnitsWhateverMovesThem");
    enum class Mover { Robot, Piston, Bard, Linked, ForcePush };
    enum class Light { Dark, Green, Orange, Pink, Yellow, Red };
    for (const Mover mover : { Mover::Robot, Mover::Piston, Mover::Bard,
             Mover::Linked, Mover::ForcePush }) {
        for (const Subject& subject : organicSubjects) {
            // Bards move no other hero. Links and Force Push are for objects.
            if (subject.kind == EntityKind::Player && mover == Mover::Bard) continue;
            if (subject.kind != EntityKind::Movable && mover >= Mover::Linked) continue;
            for (const Light light : { Light::Dark, Light::Green, Light::Orange,
                     Light::Pink, Light::Yellow, Light::Red }) {
                // Force Push looks for the next free cell and stops at nothing.
                if (mover == Mover::ForcePush && light >= Light::Yellow) continue;
                Lane lane(subject, false);
                const bool wall = light == Light::Green;
                if (wall) {
                    lane.put(3, TileType::Wall).light(2, BeamColor::Green).light(3, BeamColor::Green);
                } else if (light == Light::Orange) {
                    lane.light(2, BeamColor::Orange);
                } else if (light == Light::Pink) {
                    lane.put(9, emitter(MoveDirection::Left, BeamColor::Pink));
                } else if (light == Light::Yellow) {
                    lane.put(3, TileType::Rock).put(4, TileType::Wall).light(2, BeamColor::Yellow);
                } else if (light == Light::Red) {
                    lane.put(3, TileType::Gate).light(2, BeamColor::Red);
                    lane.definition.gates = { { .cell = cell(3, 2), .color = { 1, 0, 0 } } };
                }
                GridPosition3 hero = cell(10, 1);
                std::optional<MoveDirection> input;
                CharacterType character = CharacterType::Rogue;
                if (mover == Mover::Robot) {
                    lane.put(1, TileType::RobotEast);
                } else if (mover == Mover::Piston) {
                    lane.put(1, TileType::PistonEast);
                    // The head enters the cell the subject stands in.
                    place(lane.layers, cell(11, 1), TileType::PressurePlate);
                    lane.definition.pistons = {
                        { .cell = cell(1, 2), .pressurePlates = { cell(11, 1) } } };
                    input = MoveDirection::Right;
                } else if (mover == Mover::Bard) {
                    hero = cell(1, 3);
                    character = CharacterType::Bard;
                    input = MoveDirection::Right;
                } else if (mover == Mover::Linked) {
                    const Vec3 blue { 0.2f, 0.4f, 1.0f };
                    hero = cell(8, 1);
                    place(lane.layers, cell(9, 1), TileType::Rock);
                    lane.definition.objectLinks = {
                        { .cell = cell(9, 1), .color = blue }, { .cell = cell(2, 2), .color = blue } };
                    input = MoveDirection::Right;
                } else {
                    hero = cell(1, 2);
                }
                place(lane.layers, hero, TileType::Player);
                const Puzzle puzzle = lane.load();
                GameState before = laneState(puzzle);
                const auto mine = std::ranges::find(before.players, hero, &GameState::Player::cell);
                CHECK(mine != before.players.end());
                if (mine == before.players.end()) continue;
                mine->character = character;
                GameState after;
                if (mover == Mover::ForcePush) {
                    mine->abilityGrants.grant(CharacterAbility::ForcePush);
                    mine->facing = MoveDirection::Right;
                    const auto pushed = rules::activate(puzzle, before);
                    CHECK(pushed.has_value());
                    if (!pushed) continue;
                    after = *pushed;
                } else if (mover == Mover::Robot) {
                    after = rules::step(puzzle, before);
                } else {
                    after = rules::scopedStep(puzzle, before, input, {}, { .actors = { mine->id } });
                }
                const Found unit = find(before, after, subject);
                // A piston stays powered, so it pushes again once the way is
                // clear. Anything else has spent its move.
                const int expected = light == Light::Orange ? 4
                    : light == Light::Pink ? 8
                    : light >= Light::Yellow && mover != Mover::Piston ? 2 : 3;
                CHECK(unit.cell == cell(expected, 2));
                CHECK(!unit.dead);
                if (unit.cell != cell(expected, 2) || unit.dead) {
                    std::cerr << "  " << subject.name << ", mover " << static_cast<int>(mover)
                              << ", light " << static_cast<int>(light) << ": x " << unit.cell.x
                              << (unit.dead ? " dead\n" : "\n");
                }
                if (light == Light::Yellow) {
                    CHECK(after.movables[movableAt(before, cell(3, 2))].dead);
                }
                if (light == Light::Red) CHECK(after.unlockedGates.size() == 1);
            }
        }
    }
}

void testAThiefPullsALitUnitIntoTerrain()
{
    TEST("aThiefPullsALitUnitIntoTerrain");
    for (const Subject& subject : organicSubjects) {
        if (subject.kind == EntityKind::Player) continue; // Nobody pulls a hero.
        Layers layers { { "......" }, { "   #C " } };
        place(layers, cell(2, 0), subject.tile);
        place(layers, cell(0, 0), emitter(MoveDirection::Right));
        const Puzzle puzzle = makePuzzle(layers, CharacterType::Thief);
        GameState before = laneState(puzzle, CharacterType::Thief);
        before.players[0].cell = cell(3, 0);
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.players[0].cell == cell(4, 0));
        const Found unit = find(before, after, subject, cell(2, 0));
        CHECK(unit.cell == cell(3, 0));
        CHECK(!unit.dead);
    }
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

    TEST("Turning a green beam away leaves who is in rock there");
    layers[1][1][3] = '#';
    const auto wall = makePuzzle(layers);
    before.players.push_back({ .id = 52, .cell = cell(3, 1), .controller = 52 });
    CHECK(rules::unitsStuckInTerrain(wall, before).empty());
    const auto cast = rules::activate(wall, before);
    CHECK(cast && !rules::anyPlayerDead(*cast));
    CHECK(cast && rules::unitsStuckInTerrain(wall, *cast).size() == 1);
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
    const Puzzle portal = loadWithBeamPower({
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

void testPinkBackwardEndpointIsBesideTheEmitterEvenWhereAMirrorStands()
{
    TEST("pinkBackwardEndpointIsBesideTheEmitterEvenWhereAMirrorStands");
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
    // The mirror is in the way, so the hero does not get there.
    CHECK(rules::heroMovementTarget(puzzle, before, 0, MoveDirection::Left).cell == cell(1, 3));
    CHECK(rules::step(puzzle, before, MoveDirection::Left).players[0].cell == cell(3, 1));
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
        const Puzzle puzzle = loadWithBeamPower({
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
    // The light takes whoever walks along it into the hole at its end.
    CHECK(rules::step(hole, rules::initialState(hole), MoveDirection::Right).players[0].dead);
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

// A board of five by three with `mirror` in the middle of layer `z`, and an
// emitter two cells before it that shines right.
Layers verticalBoard(TileType mirror, int z, std::size_t depth)
{
    Layers layers(depth, { "     ", "     ", "     " });
    layers[0] = { ".....", ".....", "....." };
    layers[1][0][0] = 'Q';
    if (z > 1) layers[static_cast<std::size_t>(z - 1)][1] = ".... ";
    place(layers, cell(2, 1, z), mirror);
    place(layers, cell(0, 1, z), emitter(MoveDirection::Right));
    return layers;
}

void testVerticalMirrorsTurnLightUpAndDown()
{
    TEST("verticalMirrorsTurnLightUpAndDown");
    for (const TileType mirror : { TileType::PlainMirrorUpWest, TileType::MagicMirrorUpWest }) {
        auto layers = verticalBoard(mirror, 1, 4);
        // Light goes through every floor on its way, a grate among them.
        place(layers, cell(2, 1, 2), TileType::GrateFloor);
        const Puzzle puzzle = makePuzzle(layers);
        const auto trace = rules::traceBeams(puzzle, rules::initialState(puzzle));
        CHECK(trace.segments.size() == 2);
        CHECK(trace.segments[0].end == rules::BeamEnd::Mirror);
        CHECK(trace.segments[1].direction == rules::LightDirection(GridPosition3 { 0, 0, 1 }));
        CHECK(trace.segments[1].end == rules::BeamEnd::Open);
        // Up to where a unit on the top layer stands.
        const int top = static_cast<int>(puzzle.depth());
        CHECK(trace.segments[1].to == cell(2, 1, top));
        std::vector lit { cell(1, 1) };
        for (int z = 2; z <= top; ++z) lit.push_back(cell(2, 1, z));
        CHECK(litCells(trace) == lit);
    }
    for (const TileType mirror : { TileType::PlainMirrorDownWest, TileType::MagicMirrorDownWest }) {
        const Puzzle puzzle = makePuzzle(verticalBoard(mirror, 3, 4));
        const auto trace = rules::traceBeams(puzzle, rules::initialState(puzzle));
        CHECK(trace.segments.size() == 2);
        CHECK(trace.segments[1].direction == rules::LightDirection(GridPosition3 { 0, 0, -1 }));
        CHECK((litCells(trace) ==
            std::vector { cell(1, 1, 3), cell(2, 1, 2), cell(2, 1, 1), cell(2, 1, 0) }));
    }
    // The other three sides are its back.
    for (const TileType mirror : { TileType::PlainMirrorUpNorth, TileType::MagicMirrorUpEast,
             TileType::PlainMirrorDownSouth }) {
        const Puzzle puzzle = makePuzzle(verticalBoard(mirror, 1, 3));
        const auto trace = rules::traceBeams(puzzle, rules::initialState(puzzle));
        CHECK(trace.segments.size() == 1 && trace.segments[0].end == rules::BeamEnd::Blocked);
    }
    // Up at one mirror and level again at the next, which is above it.
    auto layers = verticalBoard(TileType::PlainMirrorUpWest, 1, 4);
    place(layers, cell(2, 1, 2), TileType::GrateFloor);
    place(layers, cell(2, 1, 3), TileType::PlainMirrorDownEast);
    const Puzzle puzzle = makePuzzle(layers);
    const auto trace = rules::traceBeams(puzzle, rules::initialState(puzzle));
    CHECK(trace.segments.size() == 3);
    CHECK(trace.segments.back().direction == MoveDirection::Right);
    CHECK(trace.segments.back().to == cell(4, 1, 3));
    // A rock on the way stops it from below.
    place(layers, cell(2, 1, 3), TileType::Rock);
    const Puzzle blocked = makePuzzle(layers);
    const auto stopped = rules::traceBeams(blocked, rules::initialState(blocked));
    CHECK(stopped.segments.back().end == rules::BeamEnd::Blocked);
    CHECK(stopped.segments.back().toEdge == (GridPosition3 { 0, 0, -1 }));
}

// Light of `color` that comes down the middle column, from a mirror on a shelf
// at the top, over a lowest floor. Tests put what is between.
Layers litShaft(BeamColor color)
{
    Layers layers = verticalBoard(TileType::PlainMirrorDownWest, 8, 9);
    layers[1][0][0] = ' ';
    place(layers, cell(0, 1, 8), emitter(MoveDirection::Right, color));
    return layers;
}

GridPosition3 heroAfter(const Layers& layers, std::optional<MoveDirection> input = MoveDirection::Left)
{
    const Puzzle puzzle = makePuzzle(layers);
    const GameState after = rules::step(puzzle, rules::initialState(puzzle), input);
    CHECK(!after.players[0].dead);
    return after.players[0].cell;
}

void testVerticalGreenLetsOrganicUnitsFallThroughFloors()
{
    TEST("verticalGreenLetsOrganicUnitsFallThroughFloors");
    Layers layers = litShaft(BeamColor::Green);
    layers[2][1] = " ... ";
    place(layers, cell(3, 1, 3), TileType::Player);
    // Through the floor and onto the lowest one, which has nothing under it.
    CHECK(heroAfter(layers) == cell(2, 1, 1));
    // A thicker floor too, and it stays inside one that reaches the bottom.
    place(layers, cell(2, 1, 1), TileType::Ground);
    CHECK(heroAfter(layers) == cell(2, 1, 1));
    // Other light leaves the floor as it is. Pink has its own test.
    for (const BeamColor color : { BeamColor::Orange, BeamColor::Blue, BeamColor::Yellow, BeamColor::Red }) {
        Layers other = layers;
        place(other, cell(0, 1, 8), emitter(MoveDirection::Right, color));
        CHECK(heroAfter(other) == cell(2, 1, 3));
    }
    // Something under the floor still holds what comes through.
    place(layers, cell(2, 1, 1), TileType::Rock);
    CHECK(heroAfter(layers) == cell(2, 1, 2));

    // A hero that stands there when the light comes falls as well.
    layers = litShaft(BeamColor::Green);
    layers[2][1] = " ... ";
    place(layers, cell(2, 1, 3), TileType::Player);
    CHECK(heroAfter(layers, std::nullopt) == cell(2, 1, 1));

    // Beams act on organic units only.
    for (const auto& [pushed, landing] : { std::pair { TileType::Crystal, 1 },
             std::pair { TileType::TurretNorth, 1 }, std::pair { TileType::Rock, 3 },
             std::pair { TileType::Ice, 3 } }) {
        layers = litShaft(BeamColor::Green);
        layers[2][1] = " ....";
        place(layers, cell(4, 1, 3), TileType::Player);
        place(layers, cell(3, 1, 3), pushed);
        place(layers, cell(1, 1, 3), TileType::Rock);
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = rules::initialState(puzzle);
        const std::size_t index = movableAt(before, cell(3, 1, 3));
        const GameState after = rules::step(puzzle, before, MoveDirection::Left);
        CHECK(after.movables[index].cell == cell(2, 1, landing));
        CHECK(after.players[0].cell == cell(3, 1, 3));
    }
}

void testOrangeMakesFallsJump()
{
    TEST("orangeMakesFallsJump");
    const auto fallOver = [](BeamColor color, std::vector<int> floors, int from = 5) {
        Layers layers = litShaft(color);
        place(layers, cell(3, 1, from - 1), TileType::Ground);
        place(layers, cell(3, 1, from), TileType::Player);
        for (const int z : floors) place(layers, cell(2, 1, z), TileType::Ground);
        return heroAfter(layers);
    };
    // Two layers at a time: from five to three, and then over the floor.
    CHECK(fallOver(BeamColor::Orange, { 2 }) == cell(2, 1, 1));
    CHECK(fallOver(BeamColor::Green, {}) == cell(2, 1, 1));
    CHECK(fallOver(BeamColor::Blue, { 2 }) == cell(2, 1, 3));
    // Where it would come to is taken, so it lands on that.
    CHECK(fallOver(BeamColor::Orange, { 3 }) == cell(2, 1, 4));
    CHECK(fallOver(BeamColor::Orange, { 1, 2 }) == cell(2, 1, 3));
    // Standing is not falling.
    CHECK(fallOver(BeamColor::Orange, { 4 }) == cell(2, 1, 5));
    CHECK(fallOver(BeamColor::Orange, { 2 }, 3) == cell(2, 1, 3));
    // Six, four, two, and then the lowest floor is in the way.
    CHECK(fallOver(BeamColor::Orange, { 3 }, 6) == cell(2, 1, 1));

    // Light that lies level acts in the one tile where a fall crosses it.
    const auto fallAcross = [](std::vector<int> beams, std::vector<int> floors) {
        Layers layers = litShaft(BeamColor::Blue);
        for (const int z : beams) {
            place(layers, cell(0, 1, z), emitter(MoveDirection::Right, BeamColor::Orange));
            place(layers, cell(0, 1, z - 1), TileType::Ground);
        }
        place(layers, cell(3, 1, 5), TileType::Ground);
        place(layers, cell(3, 1, 6), TileType::Player);
        for (const int z : floors) place(layers, cell(2, 1, z), TileType::Ground);
        return heroAfter(layers);
    };
    CHECK(fallAcross({ 3 }, { 2 }) == cell(2, 1, 1));
    // Over the floor at four, and one tile at a time again after that.
    CHECK(fallAcross({ 5 }, { 4 }) == cell(2, 1, 1));
    CHECK(fallAcross({ 5 }, { 4, 2 }) == cell(2, 1, 3));
    CHECK(fallAcross({ 5 }, { 1 }) == cell(2, 1, 2));
    // Each beam that it comes to acts, and one that it jumps over does not.
    CHECK(fallAcross({ 5, 3 }, { 4, 2 }) == cell(2, 1, 1));
    CHECK(fallAcross({ 5, 4 }, { 2 }) == cell(2, 1, 3));
    CHECK(fallAcross({}, { 2 }) == cell(2, 1, 3));
}

void testLevelGreenAndPinkActOnFalls()
{
    TEST("levelGreenAndPinkActOnFalls");
    // Green has to light the unit and the floor that it falls into.
    for (const bool floorLit : { false, true }) {
        Layers layers = litShaft(BeamColor::Blue);
        place(layers, cell(0, 1, 3), emitter(MoveDirection::Right));
        place(layers, cell(0, 1, 2), floorLit ? emitter(MoveDirection::Right) : TileType::Ground);
        place(layers, cell(0, 1, 1), TileType::Ground);
        place(layers, cell(3, 1, 4), TileType::Ground);
        place(layers, cell(3, 1, 5), TileType::Player);
        place(layers, cell(2, 1, 2), TileType::Ground);
        CHECK(heroAfter(layers) == cell(2, 1, floorLit ? 1 : 3));
    }

    const auto fallInPink = [](Layers layers, int from, std::vector<int> floors) {
        place(layers, cell(3, 1, from - 1), TileType::Ground);
        place(layers, cell(3, 1, from), TileType::Player);
        for (const int z : floors) place(layers, cell(2, 1, z), TileType::Ground);
        const Puzzle puzzle = makePuzzle(layers);
        return rules::stepWithEvents(puzzle, rules::initialState(puzzle), MoveDirection::Left);
    };
    // With the light, past the floor on the way, to what ends it.
    Layers shaft = litShaft(BeamColor::Pink);
    place(shaft, cell(2, 1), TileType::Rock);
    const auto down = fallInPink(shaft, 6, { 3 });
    CHECK(down.state.players[0].cell == cell(2, 1, 2));
    CHECK(down.lightMoves.size() == 1);
    CHECK(down.lightMoves.front().color == BeamColor::Pink);
    CHECK(down.lightMoves.front().from == cell(2, 1, 6));
    CHECK(down.lightMoves.front().to == cell(2, 1, 2));
    // From terrain that the light goes through, too.
    CHECK(fallInPink(shaft, 4, { 3 }).state.players[0].cell == cell(2, 1, 2));
    // When nothing ends it, the light takes a fall out of the board, through the
    // lowest floor as well, and whoever steps onto a floor in it too.
    const Layers open = litShaft(BeamColor::Pink);
    for (const auto& floors : { std::vector<int> {}, std::vector<int> { 3 } }) {
        const auto lost = fallInPink(open, 6, floors);
        CHECK(lost.state.players[0].dead);
        CHECK(!lost.state.players[0].drowned);
    }
    CHECK(fallInPink(open, 4, { 3 }).state.players[0].dead);
    CHECK(fallInPink(open, 1, {}).state.players[0].dead);
    // Something stands where the light ends, so there is no way to go.
    Layers full = shaft;
    place(full, cell(2, 1, 2), TileType::Crystal);
    CHECK(fallInPink(full, 5, { 4 }).state.players[0].cell == cell(2, 1, 5));
    // Bars hold nobody in the light either.
    Layers bars = shaft;
    place(bars, cell(2, 1, 4), TileType::GrateFloor);
    CHECK(fallInPink(bars, 5, {}).state.players[0].cell == cell(2, 1, 2));
    // Against light that goes up, to where the beam starts.
    Layers up = verticalBoard(TileType::PlainMirrorUpWest, 1, 9);
    up[1][0][0] = ' ';
    place(up, cell(0, 1), emitter(MoveDirection::Right, BeamColor::Pink));
    CHECK(fallInPink(up, 6, { 3 }).state.players[0].cell == cell(1, 1));
    // A unit is there, so the way along the light is blocked and it stops in
    // mid-air.
    place(up, cell(1, 1), TileType::Crystal);
    CHECK(fallInPink(up, 6, { 3 }).state.players[0].cell == cell(2, 1, 6));
    // What it carries goes along, and a level beam across the fall does nothing.
    Layers carrying = shaft;
    place(carrying, cell(3, 1, 6), TileType::Crystal);
    const auto stack = fallInPink(carrying, 5, { 4 });
    CHECK(stack.state.players[0].cell == cell(2, 1, 2));
    CHECK(std::ranges::any_of(stack.state.movables, [](const auto& unit) {
        return unit.type == TileType::Crystal && unit.cell == cell(2, 1, 3);
    }));
    Layers level = litShaft(BeamColor::Blue);
    place(level, cell(0, 1, 5), emitter(MoveDirection::Right, BeamColor::Pink));
    place(level, cell(0, 1, 4), TileType::Ground);
    CHECK(fallInPink(level, 6, { 3 }).state.players[0].cell == cell(2, 1, 4));
}

void testAFallStopsInPinkLightWhoseEndIsTaken()
{
    TEST("aFallStopsInPinkLightWhoseEndIsTaken");
    // The light goes up from (2, 1), so a fall in it goes to (1, 1). The second
    // hero stands there, or beside the emitter to push it away.
    const auto board = [](bool crystal) {
        Layers layers = verticalBoard(TileType::PlainMirrorUpWest, 1, 9);
        layers[1][0][0] = ' ';
        place(layers, cell(0, 1), emitter(MoveDirection::Right, BeamColor::Pink));
        place(layers, cell(3, 1, 5), TileType::Ground);
        place(layers, cell(3, 1, 6), TileType::Rogue);
        place(layers, cell(2, 1, 3), TileType::Ground);
        if (crystal) place(layers, cell(1, 1), TileType::Crystal);
        place(layers, crystal ? cell(0, 2) : cell(1, 1), TileType::Knight);
        return makePuzzle(layers);
    };
    const auto step = [](const Puzzle& puzzle, const GameState& state, GridPosition3 hero,
                          MoveDirection direction) {
        const auto actor = std::ranges::find(state.players, hero, &GameState::Player::cell);
        CHECK(actor != state.players.end());
        return rules::scopedStep(puzzle, state, direction, {}, { .actors = { actor->id } });
    };
    const auto isAt = [](const GameState& state, GridPosition3 where) {
        return contains(state.players, where, &GameState::Player::cell);
    };
    const GridPosition3 air = cell(2, 1, 6);
    for (const bool crystal : { false, true }) {
        const Puzzle puzzle = board(crystal);
        const GameState held = step(puzzle, rules::initialState(puzzle), cell(3, 1, 6), MoveDirection::Left);
        CHECK(isAt(held, air));
        CHECK(std::ranges::none_of(held.players, [](const auto& hero) { return hero.dead; }));
        // It stays there, and can leave the light sideways.
        CHECK(rules::step(puzzle, held) == held);
        CHECK(isAt(step(puzzle, held, air, MoveDirection::Right), cell(3, 1, 6)));
        CHECK(isAt(step(puzzle, held, air, MoveDirection::Up), cell(2, 0)));
        // Out of the way, or without the light, it goes on at once.
        const GameState freed = step(
            puzzle, held, crystal ? cell(0, 2) : cell(1, 1), MoveDirection::Up);
        CHECK(isAt(freed, crystal ? cell(2, 1, 4) : cell(1, 1)));
    }

    // A slide over the gap ends in the light too.
    const Puzzle puzzle = board(true);
    GameState sliding = rules::initialState(puzzle);
    const auto hero = std::ranges::find(sliding.players, cell(3, 1, 6), &GameState::Player::cell);
    hero->sliding = MoveDirection::Left;
    const GameState stopped = rules::step(puzzle, sliding);
    CHECK(isAt(stopped, air));
    CHECK(rules::step(puzzle, stopped) == stopped);

    // A stack that loses its floor goes to the end of the beam together.
    Layers layers = litShaft(BeamColor::Pink);
    place(layers, cell(2, 1), TileType::Rock);
    place(layers, cell(0, 1, 5), emitter(MoveDirection::Right, BeamColor::Red));
    place(layers, cell(0, 1, 4), TileType::Ground);
    place(layers, cell(2, 1, 4), TileType::Gate);
    place(layers, cell(2, 1, 5), TileType::Player);
    place(layers, cell(2, 1, 6), TileType::Crystal);
    const Puzzle gate = loadWithBeamPower({
        .layers = layers,
        .gates = { { .cell = cell(2, 1, 4), .color = { 1, 0, 0 } } },
        .character = CharacterType::Rogue,
    }, "stack in pink light");
    const GameState fallen = rules::step(gate, rules::initialState(gate));
    CHECK(fallen.players[0].cell == cell(2, 1, 2));
    CHECK(fallen.movables[movableAt(fallen, cell(2, 1, 3))].type == TileType::Crystal);

    // Upward it is the same: a lift stays under a unit that cannot go.
    layers = litShaft(BeamColor::Pink);
    layers[1][1][2] = '=';
    layers[1][1][3] = 'C';
    for (const bool taken : { false, true }) {
        place(layers, cell(1, 1, 8), taken ? TileType::Crystal : TileType::Air);
        const Puzzle lift = loadWithBeamPower({
            .layers = layers,
            .elevators = { { .cell = cell(2, 1), .levels = { 1, 3 } } },
            .character = CharacterType::Rogue,
        }, "lift under a taken end");
        const GameState aboard = rules::step(lift, rules::initialState(lift), MoveDirection::Left);
        CHECK(aboard.players[0].cell == cell(2, 1));
        const GameState after = rules::activate(lift, aboard).value_or(aboard);
        CHECK(after.players[0].cell == (taken ? cell(2, 1) : cell(1, 1, 8)));
        CHECK(after.elevators[0].cell.z == (taken ? 1 : 3));
    }
}

void testRedUnlocksTheGateUnderfoot()
{
    TEST("redUnlocksTheGateUnderfoot");
    struct Case {
        TileType unit = TileType::Player;
        bool level = false;
        Vec3 color { 1, 0, 0 };
        BeamColor light = BeamColor::Red;
        bool unlocks = true;
    };
    for (const Case& test : { Case {}, Case { .level = true }, Case { .unit = TileType::Crystal },
             Case { .unit = TileType::Enemy, .level = true }, Case { .unit = TileType::Rock, .unlocks = false },
             Case { .color = { 0, 0, 1 }, .unlocks = false },
             Case { .light = BeamColor::Yellow, .unlocks = false } }) {
        Layers layers = litShaft(test.level ? BeamColor::Blue : test.light);
        if (test.level) {
            place(layers, cell(0, 1, 4), emitter(MoveDirection::Right, test.light));
            place(layers, cell(0, 1, 3), TileType::Ground);
        }
        place(layers, cell(2, 1, 3), TileType::Gate);
        place(layers, cell(2, 1, 4), test.unit);
        if (test.unit != TileType::Player) place(layers, cell(4, 0), TileType::Player);
        const Puzzle puzzle = loadWithBeamPower({
            .layers = layers,
            .gates = { { .cell = cell(2, 1, 3), .color = test.color } },
            .character = CharacterType::Rogue,
        }, "gate underfoot");
        const auto after = rules::stepWithEvents(puzzle, rules::initialState(puzzle));
        CHECK(after.state.unlockedGates.empty() == !test.unlocks);
        CHECK(rules::isGateOpen(puzzle, after.state, puzzle.gates()[0]) == test.unlocks);
        const GridPosition3 expected = cell(2, 1, test.unlocks ? 1 : 4);
        const bool there = test.unit == TileType::Player ? after.state.players[0].cell == expected
            : test.unit == TileType::Enemy ? after.state.enemies[0].cell == expected
            : after.state.movables[movableAt(after.state, expected)].type == test.unit;
        CHECK(there);
    }
    // Walking onto it is enough.
    Layers layers = litShaft(BeamColor::Red);
    place(layers, cell(2, 1, 3), TileType::Gate);
    place(layers, cell(3, 1, 3), TileType::Ground);
    place(layers, cell(3, 1, 4), TileType::Player);
    const Puzzle puzzle = loadWithBeamPower({
        .layers = layers,
        .gates = { { .cell = cell(2, 1, 3), .color = { 1, 0, 0 } } },
        .character = CharacterType::Rogue,
    }, "walking onto a gate");
    const GameState after = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Left);
    CHECK(after.unlockedGates.size() == 1);
    CHECK(after.players[0].cell == cell(2, 1, 1));
}

struct LiftRide {
    GridPosition3 hero {};
    GridPosition3 platform {};
    std::vector<rules::LightMove> lifts;
};

// The hero steps onto a lift under the light, and rides it from layer 1 to 3.
LiftRide rideInto(BeamColor color, std::vector<GridPosition3> terrain, TileType carried = TileType::Air)
{
    Layers layers = litShaft(color);
    layers[1][1][2] = '=';
    layers[1][1][3] = 'C';
    if (carried != TileType::Air) place(layers, cell(3, 1, 2), carried);
    for (const GridPosition3 at : terrain) place(layers, at, TileType::Ground);
    const Puzzle puzzle = loadWithBeamPower({
        .layers = layers,
        .elevators = { { .cell = cell(2, 1), .levels = { 1, 3 } } },
        .character = CharacterType::Rogue,
    }, "lift in a beam");
    const GameState aboard = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Left);
    CHECK(aboard.players[0].cell == cell(2, 1) && aboard.elevators[0].cell == cell(2, 1));
    const auto ride = rules::previewActivation(puzzle, aboard);
    GameState after = ride ? ride->after : aboard;
    std::vector<rules::LightMove> lifts = ride ? ride->lightMoves : std::vector<rules::LightMove> {};
    // What light threw up comes down in its own time.
    while (rules::anythingFalls(puzzle, after)) {
        rules::StepResult fall = rules::fallWithEvents(puzzle, after);
        lifts.insert(lifts.end(), fall.lightMoves.begin(), fall.lightMoves.end());
        after = std::move(fall.state);
    }
    CHECK(!after.players[0].dead);
    if (carried != TileType::Air) {
        CHECK(std::ranges::any_of(after.movables, [&](const auto& unit) {
            return unit.type == carried && unit.cell == after.players[0].cell + GridPosition3 { 0, 0, 1 };
        }));
    }
    return { after.players[0].cell, after.elevators[0].cell, std::move(lifts) };
}

void testVerticalLightActsOnWhatALiftRaises()
{
    TEST("verticalLightActsOnWhatALiftRaises");
    const GridPosition3 up = cell(2, 1, 3);
    // Twice as far as the lift, over the ceiling, and down onto it.
    const auto over = rideInto(BeamColor::Orange, { cell(2, 1, 4) });
    CHECK(over.platform == up);
    CHECK(over.hero == cell(2, 1, 5));
    CHECK(over.lifts.size() == 1);
    CHECK(over.lifts.front().from == cell(2, 1));
    CHECK(over.lifts.front().to == cell(2, 1, 5));
    CHECK(over.lifts.front().color == BeamColor::Orange);
    // With no ceiling it comes down on the platform again.
    const auto open = rideInto(BeamColor::Orange, {});
    CHECK(open.platform == up && open.hero == up);
    // Up in one jump, and back in another, as that is a fall in the light.
    CHECK(open.lifts.size() == 2 && open.lifts.front().onElevator && !open.lifts.back().onElevator);
    // No room to come to: it goes with the lift.
    const auto closed = rideInto(BeamColor::Orange, { cell(2, 1, 4), cell(2, 1, 5) });
    CHECK(closed.platform == up && closed.hero == up && closed.lifts.empty());
    for (const BeamColor color : { BeamColor::Green, BeamColor::Blue, BeamColor::Yellow, BeamColor::Red }) {
        const auto ridden = rideInto(color, {});
        CHECK(ridden.platform == up && ridden.hero == up && ridden.lifts.empty());
    }
    // Up is against this light, so pink takes the hero to where the beam starts.
    const auto pink = rideInto(BeamColor::Pink, { cell(2, 1, 4) });
    CHECK(pink.platform == up);
    CHECK(pink.hero == cell(1, 1, 8));
    CHECK(pink.lifts.size() == 1 && pink.lifts.front().color == BeamColor::Pink);
    // What the hero carries goes with it.
    // A rock on its head keeps the light off it, and here the lift too.
    CHECK(rideInto(BeamColor::Orange, { cell(2, 1, 4) }, TileType::Rock).hero == cell(2, 1));
    CHECK(rideInto(BeamColor::Orange, {}, TileType::Rock).hero == up);
    CHECK(rideInto(BeamColor::Orange, { cell(2, 1, 4) }, TileType::Crystal).hero == cell(2, 1, 5));
    // Green light lets the top of a stack up into the ceiling, but no rock,
    // which holds the lift.
    CHECK(rideInto(BeamColor::Green, { cell(2, 1, 4) }, TileType::Crystal).platform == up);
    CHECK(rideInto(BeamColor::Green, { cell(2, 1, 4) }, TileType::Rock).platform == cell(2, 1));
}

void testALiftComesDownOnNothingAndLightMovesWholeStacks()
{
    TEST("aLiftComesDownOnNothingAndLightMovesWholeStacks");
    // A crystal under the raised lift keeps it up, in any light or none.
    for (const bool lit : { false, true }) {
        Layers layers = litShaft(BeamColor::Orange);
        if (!lit) place(layers, cell(2, 1, 8), TileType::Air);
        layers[3][1][2] = '=';
        place(layers, cell(2, 1), TileType::Crystal);
        place(layers, cell(3, 1, 2), TileType::Ground);
        place(layers, cell(3, 1, 3), TileType::Player);
        const Puzzle puzzle = loadWithBeamPower({
            .layers = layers,
            .elevators = { { .cell = cell(2, 1, 3), .levels = { 1, 3 } } },
            .character = CharacterType::Rogue,
        }, "blocked lift");
        const GameState after = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Left);
        CHECK(after.elevators[0].cell == cell(2, 1, 3));
        CHECK(after.players[0].cell == cell(2, 1, 3));
    }
    // One layer up, so two in the light: where the second crystal was.
    Layers layers = litShaft(BeamColor::Orange);
    layers[1][1][2] = '=';
    place(layers, cell(3, 1), TileType::Player);
    const Puzzle puzzle = loadWithBeamPower({
        .layers = layers,
        .elevators = { { .cell = cell(2, 1), .levels = { 1, 2 } } },
        .character = CharacterType::Knight,
    }, "stack on a lift in the light");
    GameState before = rules::initialState(puzzle);
    before.players[0].cell = cell(2, 1);
    for (int z = 2; z <= 4; ++z) {
        before.movables.push_back({ .id = static_cast<EntityId>(1000 + z),
            .type = TileType::Crystal, .cell = cell(2, 1, z) });
    }
    const auto ride = rules::previewActivation(puzzle, before);
    CHECK(ride.has_value());
    if (!ride) return;
    CHECK(ride->after.elevators[0].cell == cell(2, 1, 2));
    CHECK(ride->lightMoves.size() == 4);
    const GameState after = rules::settled(puzzle, ride->after);
    CHECK(after.players[0].cell == cell(2, 1, 2));
    for (std::size_t index = 0; index < after.movables.size(); ++index) {
        if (after.movables[index].type != TileType::Crystal) continue;
        const GridPosition3 from = before.movables[index].cell;
        CHECK(after.movables[index].cell == cell(from.x, from.y, from.z + 1));
    }
}

void testPinkLightTakesAHeroIntoAGap()
{
    TEST("pinkLightTakesAHeroIntoAGap");
    // The light ends on a rock, over nothing, over ground or over water.
    const auto after = [](const std::string& row) {
        const auto puzzle = Puzzle::loadFromDefinition(boardSketch::parse("hero paladin\n"
            "key g  gem on gem receiver\nkey p  pink beam emitter east\nboard\n" + row + "\n......g\n"), "gap");
        return rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right);
    };
    const GameState gap = after("p.C._R.");
    CHECK(gap.players[0].dead);
    CHECK(gap.players[0].cell.x == 4);
    CHECK(!gap.players[0].drowned);
    CHECK(after("p.C..R.").players[0].cell.x == 4);
    CHECK(!after("p.C..R.").players[0].dead);
    // Nobody walks into a gap without the light, and light does not drown a hero.
    CHECK(after("..C_.R.").players[0].cell.x == 2);
    CHECK(after("p.C.=R.").players[0].cell.x == 2);
}

void testPinkOpenEndsKillUpAndDownAsWell()
{
    TEST("pinkOpenEndsKillUpAndDownAsWell");
    const auto walksOff = [](const Layers& layers) {
        const Puzzle puzzle = makePuzzle(layers);
        const GameState before = rules::initialState(puzzle);
        CHECK(rules::heroMovementTarget(puzzle, before, 0, MoveDirection::Right).lethal);
        const GameState after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.players[0].dead);
        CHECK(!after.players[0].drowned);
    };
    // Down, through the floors.
    Layers down = litShaft(BeamColor::Pink);
    place(down, cell(1, 1, 8), TileType::Player);
    walksOff(down);
    place(down, cell(2, 1, 4), TileType::Ground);
    walksOff(down);
    // On a rock the light ends.
    place(down, cell(2, 1, 5), TileType::Rock);
    CHECK(heroAfter(down, MoveDirection::Right) == cell(2, 1, 6));

    // Up, into the sky, and through a ceiling into the sky.
    Layers up = verticalBoard(TileType::PlainMirrorUpWest, 1, 6);
    up[1][0][0] = ' ';
    place(up, cell(0, 1), emitter(MoveDirection::Right, BeamColor::Pink));
    place(up, cell(1, 1), TileType::Player);
    walksOff(up);
    place(up, cell(2, 1, 3), TileType::Ground);
    walksOff(up);
    // Something over it ends the light.
    place(up, cell(2, 1, 3), TileType::Air);
    place(up, cell(2, 1, 4), TileType::Rock);
    const Puzzle puzzle = makePuzzle(up);
    const auto target = rules::heroMovementTarget(puzzle, rules::initialState(puzzle), 0, MoveDirection::Right);
    CHECK(!target.lethal && target.cell.z <= 3);
}

} // namespace

int main()
{
    testRotatorTargetsTheSourceOfEveryLiveBeam();
    testRotatorTurnsCrossingBeamsAndTheirWholeStacks();
    testRotatorSamplesEachHerosFacingBeforeTurningStacks();
    testAllReceiversPowerEveryBeamColorAndOnlyAcceptGems();
    testBeamsStayOffWithoutAReceiver();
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
    testVerticalMirrorsTurnLightUpAndDown();
    testAPlainMirrorCarriesABeamExactlyAsAMagicOneDoes();
    testABeamThatComesBackRoundEndsOnItsOwnEmitter();
    testABeamFollowsItsEmitter();
    testAHeroInAGreenBeamWalksThroughTerrainItCrosses();
    testThePowerFollowsEveryGreenBeamAndEveryHero();
    testTerrainHoldsAHeroWhenItsBeamIsCut();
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
    testOrangeBeamsMultiplyACrystalsStepDistance();
    testOrangeLightCarriesACrystalTwoTilesOnEveryPush();
    testLitCrystalsOnlyVisitTheirEndpoints();
    testLitCrystalsLeapWhateverMovesThem();
    testAThiefPullsALitCrystalOnlyWithAStepAsLong();
    testPushChainsFollowALeapingCrystal();
    testLitSkippingCrystalsHopTwoTilesOverWater();
    testGreenAndOrangePowersComposeAtTheDestination();
    testOrangeStepDistanceAppliesToSlidesAndConveyors();
    testOrangeBeamsFollowTheSamePathsAsGreenBeams();
    testOrangeLightHoldsUpOverWater();
    testOrangeStepsUseLadderAndLilyPadEndpoints();
    testOrangeStepsRetainOriginPortalTravel();
    testAShovedHeroGoesByItsOwnOrangeLight();
    testOrangeWitchStepsSkipIntermediateUnitsAndTerrain();
    testWitchInLitTerrainLeavesObjectsStuckInIt();
    testPinkWalkingChoosesBothEndsOfAnUnbentBeam();
    testPinkEndpointValidationHasNoShorterFallback();
    testPinkTeleportIgnoresTheMiddleAndOverridesOtherWalkTargets();
    testHeroAlreadyAtPinkEndpointBlocksAnotherTeleport();
    testPinkTeleportCannotDisplaceAnEndpointOccupant();
    testOccupiedPinkEndpointStillBlocksWhenItsHeroVacates();
    testPinkTeleportLeavesTheThiefsAdjacentRockBehind();
    testPinkOpenEndsKillAtTheScreenEdge();
    testPinkActsOnSlidesAndBeltsAsOnWalks();
    testUnitsKnowWhetherTheyAreOrganic();
    testGreenLetsEveryPushedOrganicUnitIntoTerrain();
    testTerrainHoldsEveryOrganicUnitWhenTheLightGoes();
    testOrangeLengthensEveryMoveOfEveryOrganicUnit();
    testPinkTakesEveryPushedOrganicUnitToTheEndpoint();
    testBlueOnAPushedUnitCarriesThePushFurther();
    testYellowOnAPushedUnitBreaksTheStoneThatStopsIt();
    testRedOnAPushedUnitUnlocksTheGateAheadOfIt();
    testLightActsOnOrganicUnitsWhateverMovesThem();
    testAThiefPullsALitUnitIntoTerrain();
    testPinkFollowsEveryMirrorToTheTrueEndpoints();
    testPinkValidatesTheDistantTerminalInsteadOfAnIntermediateLeg();
    testPinkOpenTerminalUsesTheFinalMirrorsDirection();
    testPinkBackwardEndpointIsBesideTheEmitterEvenWhereAMirrorStands();
    testPinkFollowsTheSameEmitterAtGeometricCrossings();
    testPinkContinuesThroughPortalsInsteadOfStoppingAtTheirMouths();
    testPinkDoesNotInventATerminalForALoopedTrace();
    testPinkEndpointFollowsTheLiveEmitterAndVoidSupport();
    testScreenFilesKeepEmittersAsBeamRecords();
    testVerticalGreenLetsOrganicUnitsFallThroughFloors();
    testOrangeMakesFallsJump();
    testLevelGreenAndPinkActOnFalls();
    testAFallStopsInPinkLightWhoseEndIsTaken();
    testRedUnlocksTheGateUnderfoot();
    testVerticalLightActsOnWhatALiftRaises();
    testALiftComesDownOnNothingAndLightMovesWholeStacks();
    testPinkLightTakesAHeroIntoAGap();
    testPinkOpenEndsKillUpAndDownAsWell();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "beams: " << checks << " checks passed\n";
    return 0;
}
