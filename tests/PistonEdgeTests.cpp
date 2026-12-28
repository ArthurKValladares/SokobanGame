#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/ActionPlan.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace {
using namespace sokoban;
constexpr GridPosition3 source { 0, 1, 1 };
constexpr GridPosition3 base { 3, 3, 1 };
constexpr GridPosition3 head { 4, 3, 1 };
constexpr GridPosition3 destination { 5, 3, 1 };

Puzzle::Definition edgeFixture()
{
    Puzzle::Definition definition;
    definition.layers = { std::vector<std::string>(7, "........"),
        std::vector<std::string>(7, "        ") };
    definition.layers[1][0][0] = 'C';
    definition.layers[1][0][7] = 'E';
    definition.layers[1][1][0] = 'P';
    definition.layers[1][3][3] = tileTypeToChar(TileType::PistonEast);
    definition.pistons.push_back({ .cell = base, .pressurePlates = { source } });
    return definition;
}

void paint(Puzzle::Definition& definition, GridPosition3 cell, TileType tile)
{
    definition.layers[static_cast<std::size_t>(cell.z)]
        [static_cast<std::size_t>(cell.y)][static_cast<std::size_t>(cell.x)] = tileTypeToChar(tile);
}

GameState power(const Puzzle& puzzle)
{
    const auto initial = rules::initialState(puzzle);
    return rules::scopedStep(puzzle, initial, MoveDirection::Down, {},
        { .actors = { initial.players.front().id } });
}

void testPistonReleasesItsOwnSource()
{
    TEST("A piston that shoves its own source off retracts without repeating its stroke");
    auto definition = edgeFixture();
    paint(definition, head, TileType::Rock);
    definition.plates.push_back({ .cell = head, .tile = TileType::PressurePlate });
    definition.pistons.front().pressurePlates = { head };
    const auto puzzle = Puzzle::loadFromDefinition(definition, "piston feedback");
    const auto initial = rules::initialState(puzzle);
    CHECK(initial.movables.front().cell == destination);
    CHECK(!initial.pistons.front().extended);
    CHECK(!rules::isPistonEngaged(puzzle, initial, puzzle.pistons().front()));
    CHECK(rules::step(puzzle, initial) == initial);

    auto replaced = initial;
    replaced.movables.front().cell = head;
    const auto result = rules::stepWithEvents(puzzle, replaced);
    CHECK(result.state.movables.front().cell == destination);
    CHECK(!result.state.pistons.front().extended);
    CHECK(result.pressurePlateActivityChanged);
    CHECK(rules::cellAllowsEntity(puzzle, result.state, head));
    const std::vector<rules::PistonChange> stroke { { base, true }, { base, false } };
    CHECK(result.pistonChanges == stroke);
    CHECK(result.state == rules::step(puzzle, replaced));
}

void testPistonTransitionEvents()
{
    TEST("Piston transition events record commits, omit held poses, and omit jams");
    auto definition = edgeFixture();
    paint(definition, head, TileType::Rock);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "piston pose events");
    const auto initial = rules::initialState(puzzle);
    const auto pressed = rules::stepWithEvents(puzzle, initial, MoveDirection::Down);
    const std::vector<rules::PistonChange> extension { { base, true } };
    const std::vector<rules::PistonChange> retraction { { base, false } };
    CHECK(pressed.pistonChanges == extension);
    CHECK(pressed.state == rules::step(puzzle, initial, MoveDirection::Down));
    const auto held = rules::stepWithEvents(puzzle, pressed.state);
    CHECK(held.pistonChanges.empty());
    CHECK(held.state == pressed.state);
    const auto released = rules::stepWithEvents(puzzle, held.state, MoveDirection::Up);
    CHECK(released.pistonChanges == retraction);
    CHECK(released.state == rules::step(puzzle, held.state, MoveDirection::Up));

    paint(definition, destination, TileType::Wall);
    const auto jammed = Puzzle::loadFromDefinition(definition, "jammed piston pose events");
    const auto blocked = rules::stepWithEvents(jammed, rules::initialState(jammed), MoveDirection::Down);
    CHECK(blocked.pistonChanges.empty());
    CHECK(!blocked.state.pistons.front().extended);
}

void testActivationRetainsTransientPistonEvents()
{
    TEST("Activate retains extension and retraction caused by one Force Push");
    auto definition = edgeFixture();
    paint(definition, { 0, 0, 1 }, TileType::Air);
    paint(definition, { 4, 1, 1 }, TileType::Rogue);
    paint(definition, { 4, 2, 1 }, TileType::Rock);
    paint(definition, head, TileType::PressurePlate);
    definition.pistons.front().pressurePlates = { head };
    const auto puzzle = Puzzle::loadFromDefinition(definition, "activation piston feedback events");
    auto state = rules::initialState(puzzle);
    state.players.front().abilityGrants.grant(CharacterAbility::ForcePush);
    state.players.front().facing = MoveDirection::Down;
    const auto preview = rules::previewActivation(puzzle, state);
    CHECK(preview.has_value());
    if (!preview) return;
    const std::vector<rules::PistonChange> stroke { { base, true }, { base, false } };
    CHECK(preview->pistonChanges == stroke);
    CHECK(!preview->after.pistons.front().extended);
    CHECK(preview->after.movables.front().cell == destination);
    const auto applied = rules::activate(puzzle, state);
    CHECK(applied.has_value());
    if (applied) CHECK(*applied == preview->after);
}

void testButtonPulseFinishesWhileItsHeroStaysPut()
{
    TEST("Every button orientation completes a piston stroke inside one Activate");
    for (const auto button : { TileType::ButtonNorth, TileType::ButtonEast,
             TileType::ButtonSouth, TileType::ButtonWest }) {
        auto definition = edgeFixture();
        paint(definition, source, button);
        paint(definition, head, TileType::Rock);
        const auto puzzle = Puzzle::loadFromDefinition(definition, "same-action button piston pulse");
        const auto before = power(puzzle);
        CHECK(before.players.front().cell == source);
        CHECK(before.activeButtons.empty());
        CHECK(!before.pistons.front().extended);
        const auto preview = rules::previewActivation(puzzle, before);
        CHECK(preview.has_value());
        if (!preview) continue;
        const std::vector<rules::PistonChange> stroke { { base, true }, { base, false } };
        CHECK(preview->pistonChanges == stroke);
        CHECK(preview->pulsedButtons == std::vector<GridPosition3> { source });
        CHECK(preview->pressurePlateActivityChanged);
        CHECK(preview->after.activeButtons.empty());
        CHECK(preview->after.players.front().cell == source);
        CHECK(preview->after.movables.front().cell == destination);
        CHECK(!preview->after.pistons.front().extended);
        CHECK(rules::cellAllowsEntity(puzzle, preview->after, head));
        CHECK(rules::step(puzzle, preview->after) == preview->after);
        const auto repeated = rules::previewActivation(puzzle, preview->after);
        CHECK(repeated.has_value());
        if (repeated) {
            CHECK(repeated->pulsedButtons == preview->pulsedButtons);
            CHECK(repeated->pistonChanges == stroke);
            CHECK(repeated->after == preview->after);
        }

        paint(definition, destination, TileType::Wall);
        const auto jammed = Puzzle::loadFromDefinition(definition, "jammed button piston pulse");
        const auto jammedBefore = power(jammed);
        const auto blocked = rules::previewActivation(jammed, jammedBefore);
        CHECK(blocked.has_value());
        if (blocked) {
            CHECK(blocked->pulsedButtons == std::vector<GridPosition3> { source });
            CHECK(blocked->pistonChanges.empty());
            CHECK(blocked->after == jammedBefore);
        }
    }
}

// The piston of the fixture, pointing up, with room above it.
Puzzle::Definition upFixture(int layers = 7)
{
    auto definition = edgeFixture();
    paint(definition, base, TileType::PistonUp);
    while (static_cast<int>(definition.layers.size()) < layers) {
        definition.layers.push_back(std::vector<std::string>(7, "        "));
    }
    return definition;
}
constexpr GridPosition3 above(int layers) { return { base.x, base.y, base.z + layers }; }

void testUpwardPistonRaisesAndReleases()
{
    TEST("A piston that points up raises the stack on it and lets it down again");
    auto definition = upFixture();
    paint(definition, above(1), TileType::Rock);
    paint(definition, above(2), TileType::RoundRock);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "upward piston");
    const auto before = rules::initialState(puzzle);
    CHECK(rules::pistonHeadCell(puzzle, puzzle.pistons().front()) == above(1));
    CHECK(rules::step(puzzle, before) == before);
    const auto raised = rules::stepWithEvents(puzzle, before, MoveDirection::Down);
    CHECK(raised.state.pistons.front().extended);
    CHECK(raised.state.movables[0].cell == above(2));
    CHECK(raised.state.movables[1].cell == above(3));
    CHECK(raised.lightMoves.size() == 2);
    CHECK(!raised.lightMoves.front().color && !raised.lightMoves.front().onElevator);
    CHECK(!rules::cellAllowsEntity(puzzle, raised.state, above(1)));
    CHECK(rules::step(puzzle, raised.state) == raised.state);
    const auto released = rules::step(puzzle, raised.state, MoveDirection::Up);
    CHECK(!released.pistons.front().extended);
    CHECK(released.movables[0].cell == above(1));
    CHECK(released.movables[1].cell == above(2));

    // A ceiling, or a gate that is closed, holds the head back.
    for (const TileType ceiling : { TileType::Ground, TileType::Wall }) {
        paint(definition, above(3), ceiling);
        const auto jammed = Puzzle::loadFromDefinition(definition, "jammed upward piston");
        const auto stuck = rules::stepWithEvents(jammed, rules::initialState(jammed), MoveDirection::Down);
        CHECK(!stuck.state.pistons.front().extended);
        CHECK(stuck.pistonChanges.empty() && stuck.lightMoves.empty());
        CHECK(stuck.state.movables[0].cell == above(1));
    }
    // With nothing on it, it goes out alone.
    paint(definition, above(1), TileType::Air);
    paint(definition, above(2), TileType::Air);
    const auto empty = Puzzle::loadFromDefinition(definition, "empty upward piston");
    CHECK(power(empty).pistons.front().extended);
}

void testUpwardPistonInLight()
{
    TEST("Light acts on what a piston raises as on what a lift does");
    const auto raise = [](BeamColor color, std::vector<int> ceilings, TileType unit, bool level = false) {
        auto definition = upFixture(8);
        const GridPosition3 mirror = level ? above(1) : above(6);
        const auto shelf = [&](GridPosition3 cell, TileType tile) {
            paint(definition, cell, tile);
            paint(definition, { cell.x, cell.y, cell.z - 1 }, TileType::Ground);
        };
        shelf({ 0, 3, mirror.z }, beamEmitterTile(color, 1));
        if (!level) shelf(mirror, TileType::PlainMirrorDownWest);
        paint(definition, above(1), unit);
        for (const int layer : ceilings) paint(definition, above(layer), TileType::Ground);
        const auto puzzle = loadWithBeamPower(definition, "upward piston in light");
        const auto before = rules::initialState(puzzle);
        const auto index = static_cast<std::size_t>(std::ranges::find(
            before.movables, above(1), &GameState::Movable::cell) - before.movables.begin());
        const auto result = rules::stepWithEvents(puzzle, before, MoveDirection::Down);
        return std::pair { result.state.movables[index].cell, result.state.pistons.front().extended };
    };
    using Raised = std::pair<GridPosition3, bool>;
    for (const bool level : { false, true }) {
        // Two layers up, over the ceiling, or back down onto the head.
        CHECK((raise(BeamColor::Orange, { 2 }, TileType::Crystal, level) == Raised { above(3), true }));
        CHECK((raise(BeamColor::Orange, {}, TileType::Crystal, level) == Raised { above(2), true }));
        CHECK((raise(BeamColor::Orange, { 2, 3 }, TileType::Crystal, level) == Raised { above(1), false }));
        CHECK((raise(BeamColor::Orange, { 2 }, TileType::Rock, level) == Raised { above(1), false }));
        CHECK((raise(BeamColor::Blue, {}, TileType::Crystal, level) == Raised { above(2), true }));
    }
    CHECK((raise(BeamColor::Green, { 2 }, TileType::Crystal) == Raised { above(2), true }));
    CHECK((raise(BeamColor::Green, { 2 }, TileType::Rock) == Raised { above(1), false }));
    // Against the light, to where the beam starts, and down from there.
    CHECK((raise(BeamColor::Pink, { 3 }, TileType::Crystal) == Raised { { 1, 3, 1 }, true }));
}

void testUpwardPistonPulses()
{
    TEST("A button raises and drops what stands on an upward piston in one Activate");
    auto definition = upFixture();
    paint(definition, source, TileType::ButtonNorth);
    paint(definition, above(1), TileType::Rock);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "upward piston pulse");
    const auto before = power(puzzle);
    const auto preview = rules::previewActivation(puzzle, before);
    CHECK(preview.has_value());
    if (!preview) return;
    CHECK((preview->pistonChanges == std::vector<rules::PistonChange> { { base, true }, { base, false } }));
    CHECK(preview->after == before);
    CHECK(preview->lightMoves.size() == 1);
}

void testUpwardPistonRecord()
{
    TEST("An upward piston is written to its board file and read back");
    auto definition = upFixture();
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::fileText(lines).find("\"direction\":\"up\"") != std::string::npos);
    CHECK(Puzzle::parseDefinition(lines, "upward piston").layers[1][3][3] == tileTypeToChar(TileType::PistonUp));
    CHECK(rotateTileType(TileType::PistonUp, 1) == TileType::PistonUp);
}

void testButtonOffPhaseSettlesGateCrushingWithoutPistons()
{
    TEST("Button release closes its gate and settles falling actors in the same Activate");
    auto definition = edgeFixture();
    definition.pistons.clear();
    paint(definition, base, TileType::Air);
    paint(definition, source, TileType::ButtonNorth);
    paint(definition, head, TileType::Gate);
    definition.layers.emplace_back(std::vector<std::string>(7, "        "));
    paint(definition, { head.x, head.y, 2 }, TileType::Player);
    definition.gates.push_back({ .cell = head, .pressurePlates = { source } });
    const auto puzzle = Puzzle::loadFromDefinition(definition, "same-action button gate release");
    const auto before = power(puzzle);
    CHECK(before.players.size() == 2);
    if (before.players.size() != 2) return;
    CHECK(!before.players.back().dead);
    CHECK(before.players.back().cell == (GridPosition3 { head.x, head.y, 2 }));
    const auto preview = rules::previewActivation(puzzle, before);
    CHECK(preview.has_value());
    if (!preview) return;
    CHECK(preview->pulsedButtons == std::vector<GridPosition3> { source });
    CHECK(preview->after.activeButtons.empty());
    CHECK(!rules::isGateOpen(puzzle, preview->after, puzzle.gates().front()));
    CHECK(preview->after.players.back().cell == head);
    CHECK(preview->after.players.back().dead);
}

void testButtonOffPhaseDoesNotTurnRotatorsTwice()
{
    TEST("Button pulses turn a linked rotator once and rearm it without a movement step");
    auto definition = edgeFixture();
    definition.pistons.clear();
    paint(definition, base, TileType::Air);
    paint(definition, source, TileType::ButtonNorth);
    paint(definition, head, TileType::Rock);
    definition.plates.push_back({ head, TileType::RotatorClockwise });
    definition.rotators.push_back({ .cell = head, .pressurePlates = { source } });
    const auto puzzle = Puzzle::loadFromDefinition(definition, "same-action button rotator pulse");
    const auto first = rules::activate(puzzle, power(puzzle));
    CHECK(first.has_value());
    if (!first) return;
    CHECK(first->activeButtons.empty());
    CHECK(first->movables.front().quarterTurns == 1);
    const auto second = rules::activate(puzzle, *first);
    CHECK(second.has_value());
    if (second) {
        CHECK(second->activeButtons.empty());
        CHECK(second->movables.front().quarterTurns == 2);
        CHECK(second->players.front().cell == source);
    }
}

void testGemHandlingReportsPistonEvents()
{
    TEST("Engineer gem handling reports ordered piston transitions without changing wrapper physics");
    auto definition = edgeFixture();
    definition.character = CharacterType::Engineer;
    paint(definition, { 0, 2, 1 }, TileType::Gem);
    paint(definition, head, TileType::Rock);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "gem piston events");
    auto state = power(puzzle);
    CHECK(state.pistons.front().extended);
    state = rules::step(puzzle, state, MoveDirection::Down);
    CHECK(!rules::isPistonEngaged(puzzle, state, puzzle.pistons().front()));
    // Supply an intermediate board with a released ordinary pressure source
    // and its actuator still waiting for the device pass. Gem pickup must
    // forward that committed retraction through the optional event sink.
    state.pistons.front().extended = true;
    std::vector<rules::PistonChange> events;
    const auto pickedUp = rules::handleGem(puzzle, state, state.players.front().controller, &events);
    CHECK(pickedUp.has_value());
    if (!pickedUp) return;
    const std::vector<rules::PistonChange> retraction { { base, false } };
    CHECK(events == retraction);
    CHECK(!pickedUp->pistons.front().extended);
    CHECK(rules::handleGem(puzzle, state) == pickedUp);
    CHECK(!rules::handleGem(puzzle, *pickedUp, pickedUp->players.front().controller, &events));
    CHECK(events == retraction);
}

void testPistonMovesLinkedFollowers()
{
    TEST("A piston stroke moves remote linked objects in the same action");
    auto definition = edgeFixture();
    const GridPosition3 follower { 2, 5, 1 };
    paint(definition, head, TileType::Rock);
    paint(definition, follower, TileType::Rock);
    constexpr Vec3 blue { 0.2f, 0.4f, 1.0f };
    definition.objectLinks = { { .cell = head, .color = blue },
        { .cell = follower, .color = blue } };
    const auto puzzle = Puzzle::loadFromDefinition(definition, "piston linked motion");
    const auto state = power(puzzle);
    CHECK(state.pistons.front().extended);
    CHECK(state.movables[0].cell == destination);
    CHECK(state.movables[1].cell == (GridPosition3 { 3, 5, 1 }));
    CHECK(rules::step(puzzle, state) == state);
}

void testPistonCrumblingFloorAndRiders()
{
    TEST("Piston departures crumble supports, carry riders, and retract over the spent hole");
    auto definition = edgeFixture();
    definition.layers.push_back(std::vector<std::string>(7, "        "));
    const GridPosition3 floor { head.x, head.y, 0 };
    paint(definition, floor, TileType::CrumblingFloor);
    paint(definition, head, TileType::Rock);
    paint(definition, { head.x, head.y, 2 }, TileType::Rock);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "piston crumbling support");
    auto state = power(puzzle);
    CHECK(state.pistons.front().extended);
    CHECK(state.movables[0].cell == destination);
    CHECK(state.movables[1].cell == (GridPosition3 { destination.x, destination.y, 2 }));
    CHECK(state.crumbledFloors == std::vector<GridPosition3> { floor });
    CHECK(rules::liveTileAt(puzzle, state, floor) == TileType::Air);

    state.movables.push_back({ .id = 999, .type = TileType::Rock,
        .cell = { head.x, head.y, 2 } });
    const auto supported = rules::step(puzzle, state);
    CHECK(supported.movables.back().cell == (GridPosition3 { head.x, head.y, 2 }));
    CHECK(!supported.movables.back().dead);
    const auto released = rules::step(puzzle, supported, MoveDirection::Up);
    CHECK(!released.pistons.front().extended);
    CHECK(released.movables.back().cell == floor);
    CHECK(released.movables.back().dead);
}

void testOpposingPistons()
{
    TEST("Opposing pistons sharing one head cell cannot overlap or oscillate");
    auto definition = edgeFixture();
    paint(definition, destination, TileType::PistonWest);
    definition.pistons.push_back({ .cell = destination, .pressurePlates = { source } });
    const auto puzzle = Puzzle::loadFromDefinition(definition, "opposing pistons");
    const auto state = power(puzzle);
    CHECK(state.pistons[0].extended);
    CHECK(!state.pistons[1].extended);
    CHECK(rules::step(puzzle, state) == state);
    const auto released = rules::step(puzzle, state, MoveDirection::Up);
    CHECK(!released.pistons[0].extended);
    CHECK(!released.pistons[1].extended);
}

void testPistonHoldsClosingGate()
{
    TEST("An extended piston head holds a closing gate open until it retracts");
    auto definition = edgeFixture();
    const GridPosition3 gateSource { 1, 1, 1 };
    paint(definition, gateSource, TileType::PressurePlate);
    paint(definition, head, TileType::Gate);
    definition.gates.push_back({ .cell = head, .pressurePlates = { gateSource }, .startOpen = true });
    const auto puzzle = Puzzle::loadFromDefinition(definition, "piston holds gate");
    auto state = power(puzzle);
    CHECK(state.pistons.front().extended);
    state.movables.push_back({ .id = 999, .type = TileType::Rock, .cell = gateSource });
    state = rules::step(puzzle, state);
    CHECK(rules::isGateOpen(puzzle, state, puzzle.gates().front()));
    CHECK(!rules::cellAllowsEntity(puzzle, state, head));
    const auto released = rules::step(puzzle, state, MoveDirection::Up);
    CHECK(!released.pistons.front().extended);
    CHECK(!rules::isGateOpen(puzzle, released, puzzle.gates().front()));
}

void testPistonShovesInactiveHero()
{
    TEST("Pistons shove inactive heroes through the ordinary water-death rules");
    for (const bool water : { false, true }) {
        auto definition = edgeFixture();
        paint(definition, head, TileType::Rogue);
        if (water) paint(definition, { destination.x, destination.y, 0 }, TileType::Water);
        const auto puzzle = Puzzle::loadFromDefinition(definition, "piston passive hero");
        const auto initial = rules::initialState(puzzle);
        const auto result = rules::scopedStepWithEvents(puzzle, initial, MoveDirection::Down, {},
            { .actors = { initial.players.front().id } });
        const auto& state = result.state;
        CHECK(!result.playerPushedAlly);
        CHECK(state.pistons.front().extended);
        CHECK(state.players[1].cell == destination);
        CHECK(state.players[1].dead == water);
        CHECK(state.players[1].drowned == water);
        CHECK(!state.players.front().dead);
        const auto planned = plans::planPlayerStep(puzzle, initial, MoveDirection::Down,
            {}, 0.25f, initial.players.front().controller);
        CHECK(planned.has_value());
        if (planned) {
            CHECK(!planned->action.playerPushing);
            CHECK(planned->action.after.players[1].cell == destination);
        }
    }
}
} // namespace

void runPistonEdgeTests()
{
    testPistonReleasesItsOwnSource();
    testPistonTransitionEvents();
    testActivationRetainsTransientPistonEvents();
    testButtonPulseFinishesWhileItsHeroStaysPut();
    testUpwardPistonRaisesAndReleases();
    testUpwardPistonInLight();
    testUpwardPistonPulses();
    testUpwardPistonRecord();
    testButtonOffPhaseSettlesGateCrushingWithoutPistons();
    testButtonOffPhaseDoesNotTurnRotatorsTwice();
    testGemHandlingReportsPistonEvents();
    testPistonMovesLinkedFollowers();
    testPistonCrumblingFloorAndRiders();
    testOpposingPistons();
    testPistonHoldsClosingGate();
    testPistonShovesInactiveHero();
}
