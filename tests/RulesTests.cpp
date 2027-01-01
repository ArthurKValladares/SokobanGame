// Headless tests for the step-based gameplay rules engine. No SDL/Vulkan
// dependencies: this file compiles against Puzzle, TileTypes, and Rules only.

#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/Beams.hpp"
#include "engine/BoardSketch.hpp"
#include "engine/Puzzle.hpp"
#include "engine/Rules.hpp"
#include "engine/StateDelta.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace sokoban;

Puzzle makePuzzle(
    const std::vector<std::vector<std::string>>& layers,
    CharacterType character = CharacterType::Rogue)
{
    return Puzzle::loadFromDefinition(
        { .layers = layers, .character = character }, "test puzzle");
}

GridPosition3 cell(int x, int y, int z)
{
    return { x, y, z };
}

// The start with everybody alive, also who stands in the line of a turret and
// would be dead there.
GameState startUnharmed(const Puzzle& puzzle)
{
    auto state = rules::initialState(puzzle);
    for (auto& hero : state.players) hero.dead = false;
    for (auto& enemy : state.enemies) enemy.dead = false;
    for (auto& movable : state.movables) movable.dead = false;
    return state;
}

GameState forcePushState(const Puzzle& puzzle)
{
    auto state = rules::initialState(puzzle);
    state.players[0].abilityGrants.grant(CharacterAbility::ForcePush);
    state.players[0].facing = MoveDirection::Right;
    return state;
}

void testForcePushPickupAndNearestValidDestination()
{
    TEST("Force Push is collected by walking and Activate sends only the adjacent movable");
    auto layers = Puzzle::LayerRows { { "......." }, { "C R##  " } };
    layers[1][0][1] = tileTypeToChar(TileType::PowerupForcePush);
    const auto puzzle = makePuzzle(layers, CharacterType::Engineer);
    const auto before = rules::initialState(puzzle);
    CHECK(before.collectedPowerups.empty());
    const auto pickedUp = rules::step(puzzle, before, MoveDirection::Right);
    CHECK(pickedUp.collectedPowerups == std::vector<GridPosition3> { cell(1, 0, 1) });
    CHECK(pickedUp.players[0].abilities(puzzle.character()).has(CharacterAbility::ForcePush));
    CHECK(pickedUp.players[0].abilities(puzzle.character()).pushPower == 0);
    auto collectedAgain = pickedUp;
    CHECK(!rules::collectPowerups(puzzle, collectedAgain));
    CHECK(rules::step(puzzle, pickedUp, MoveDirection::Right) == pickedUp);
    const auto activated = rules::previewActivation(puzzle, pickedUp);
    CHECK(activated.has_value());
    if (!activated) return;
    CHECK(activated->after.players == pickedUp.players);
    CHECK(activated->after.movables[0].cell == cell(5, 0, 1));
    CHECK(activated->forcePushPlayers == std::vector<EntityId> { pickedUp.players[0].id });
    CHECK(activated->forcePushedUnits == std::vector<EntityId> { pickedUp.movables[0].id });
    CHECK(activated->after.players[0].abilities(puzzle.character()).has(CharacterAbility::ForcePush));
    auto undone = activated->after;
    StateDelta::between(pickedUp, activated->after).inverted().applyTo(undone);
    CHECK(undone == pickedUp);
    StateDelta::between(before, pickedUp).inverted().applyTo(undone);
    CHECK(undone == before);
    CHECK(rules::initialState(puzzle) == before);

    TEST("Force Push stops at the first empty valid cell and requires an adjacent target");
    const auto ordinary = makePuzzle({ { "......" }, { "CR #  " } });
    const auto nearby = rules::activate(ordinary, forcePushState(ordinary));
    CHECK(nearby && nearby->movables[0].cell == cell(2, 0, 1));
    const auto distant = makePuzzle({ { "......" }, { "C R   " } });
    CHECK(!rules::activate(distant, forcePushState(distant)));
    auto wrongFacing = forcePushState(ordinary);
    wrongFacing.players[0].facing = MoveDirection::Down;
    CHECK(!rules::activate(ordinary, wrongFacing));
}

void testForcePushCascadesAndFailuresAreAtomic()
{
    TEST("Force Push cascades from the first valid cell across separate walls");
    const auto puzzle = makePuzzle({ { "......." }, { "CR#R#  " } });
    const auto before = forcePushState(puzzle);
    const auto result = rules::previewActivation(puzzle, before);
    CHECK(result.has_value());
    if (!result) return;
    CHECK(result->after.players == before.players);
    CHECK(result->after.movables[0].cell == cell(3, 0, 1));
    CHECK(result->after.movables[1].cell == cell(5, 0, 1));
    CHECK(result->forcePushedUnits.size() == 2);
    const auto blocked = makePuzzle({ { "....." }, { "CR#R#" } });
    CHECK(!rules::activate(blocked, forcePushState(blocked)));
    // A hero goes along like anything else, and keeps looking the same way.
    const auto hero = makePuzzle({ { "...." }, { "CRQ " } });
    const auto heroBefore = forcePushState(hero);
    const auto launched = rules::previewActivation(hero, heroBefore);
    CHECK(launched && launched->after.movables[0].cell == cell(2, 0, 1));
    CHECK(launched && launched->after.players[1].cell == cell(3, 0, 1));
    CHECK(launched && rules::playerFacing(launched->after.players[1]) == rules::playerFacing(heroBefore.players[1]));
    CHECK(launched && contains(launched->forcePushedUnits, heroBefore.players[1].id));
    const auto heroFirst = makePuzzle({ { ".....", }, { "CQ#  " } });
    const auto overWall = rules::activate(heroFirst, forcePushState(heroFirst));
    CHECK(overWall && overWall->players[1].cell == cell(3, 0, 1));
    const auto heroBlocked = makePuzzle({ { "...." }, { "CRQ#" } });
    CHECK(!rules::activate(heroBlocked, forcePushState(heroBlocked)));
    const auto enemyBlocked = makePuzzle({ { "...." }, { "CRN " } });
    CHECK(!rules::activate(enemyBlocked, forcePushState(enemyBlocked)));

    TEST("Force Push skips a locked destination block but cannot launch a locked target");
    const auto locked = Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "CR R  " } },
        .lockPlates = { { .cell = cell(3, 0, 1), .startEnabled = true } },
        .plates = { { .cell = cell(3, 0, 1), .tile = TileType::LockPlate } },
    }, "Force Push locked destination");
    auto launch = forcePushState(locked);
    launch.movables[0].cell = cell(2, 0, 1);
    launch.players[0].cell = cell(1, 0, 1);
    const auto overLocked = rules::activate(locked, launch);
    CHECK(overLocked && overLocked->movables[0].cell == cell(4, 0, 1));
    CHECK(overLocked && overLocked->movables[1] == launch.movables[1]);
    launch.players[0].cell = cell(2, 0, 1);
    launch.movables[0].cell = cell(0, 0, 1);
    CHECK(!rules::activate(locked, launch));
}

void testPowerupCollectionIncludesFastTravelAndInitialOccupants()
{
    TEST("Powerup pickup records intermediate fast walking cells and initial occupants");
    auto layers = Puzzle::LayerRows { { "......" }, { "C     " } };
    layers[1][0][1] = tileTypeToChar(TileType::PowerupForcePush);
    const auto puzzle = makePuzzle(layers);
    const auto fast = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right,
        { .playerMove = 3 });
    CHECK(fast.players[0].cell == cell(3, 0, 1));
    CHECK(fast.players[0].abilities(puzzle.character()).has(CharacterAbility::ForcePush));
    CHECK(fast.collectedPowerups == std::vector<GridPosition3> { cell(1, 0, 1) });
    const auto occupied = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C   " } },
        .plates = { { .cell = cell(0, 0, 1), .tile = TileType::PowerupForcePush } },
    }, "initial powerup occupant");
    const auto initial = rules::initialState(occupied);
    CHECK(initial.players[0].abilities(occupied.character()).has(CharacterAbility::ForcePush));
    CHECK(initial.collectedPowerups == std::vector<GridPosition3> { cell(0, 0, 1) });

    TEST("Activate collects a powerup reached by a linked minecart rider");
    auto cartLayers = Puzzle::LayerRows { { "....." }, { " CM-_" }, { "  R  " }, { "     " } };
    cartLayers[3][0][4] = tileTypeToChar(TileType::PowerupForcePush);
    const auto cart = Puzzle::loadFromDefinition({
        .layers = cartLayers,
        .plates = { { .cell = cell(1, 0, 1), .tile = TileType::Button },
            { .cell = cell(2, 0, 1), .tile = TileType::RailStopEastWest } },
        .minecarts = { { .cell = cell(2, 0, 1),
            .pressurePlates = { cell(1, 0, 1) }, .initialDirection = 1 } },
    }, "powerup on cart arrival");
    auto board = rules::initialState(cart);
    board.players.push_back({ .id = 50, .cell = cell(2, 0, 3),
        .character = CharacterType::Rogue, .controller = 50 });
    const auto arrival = rules::activate(cart, board);
    CHECK(arrival.has_value());
    CHECK(arrival && arrival->players[1].cell == cell(4, 0, 3));
    CHECK(arrival && arrival->players[1].abilities(cart.character()).has(CharacterAbility::ForcePush));
    CHECK(arrival && arrival->collectedPowerups == std::vector<GridPosition3> { cell(4, 0, 3) });
}

void testForcePushSupportsMovableKindsGravityAndRiders()
{
    TEST("Force Push accepts every movable kind without changing its identity or facing");
    for (const auto type : { TileType::Rock, TileType::RoundRock, TileType::Ice,
             TileType::Gem, TileType::Crystal, TileType::SkippingCrystal,
             TileType::TurretNorth, TileType::MagicMirrorNorthWest,
             TileType::BeamEmitterGreenEast, TileType::RobotEast }) {
        const auto puzzle = makePuzzle({ { "......" }, { "CR#   " } });
        auto before = forcePushState(puzzle);
        before.movables[0].type = type;
        before.movables[0].quarterTurns = 2;
        const auto result = rules::activate(puzzle, before);
        CHECK(result.has_value());
        if (!result) continue;
        CHECK(result->movables[0].id == before.movables[0].id);
        CHECK(result->movables[0].type == type);
        CHECK(result->movables[0].quarterTurns == 2);
        CHECK(result->movables[0].cell == cell(3, 0, 1));
    }

    TEST("Force Push does not seed blocked ice momentum");
    const auto icy = makePuzzle({ { "......" }, { "CR# # " } });
    auto iceBefore = forcePushState(icy);
    iceBefore.movables[0].type = TileType::Ice;
    const auto iceStopped = rules::activate(icy, iceBefore);
    CHECK(iceStopped && iceStopped->movables[0].cell == cell(3, 0, 1));
    CHECK(iceStopped && !iceStopped->movables[0].sliding);
    CHECK(iceStopped && !rules::hasPendingMotion(icy, *iceStopped));

    TEST("Force Push takes a block from under its riders and resolves its destination fall");
    const auto puzzle = makePuzzle({ { "......." }, { ".. #   " }, { "CR#    " }, { "       " } });
    auto before = forcePushState(puzzle);
    before.players.push_back({ .id = 50, .cell = cell(1, 0, 3),
        .character = CharacterType::Rogue, .controller = 50 });
    const auto result = rules::activate(puzzle, before);
    CHECK(result.has_value());
    CHECK(result && result->movables[0].cell == cell(3, 0, 2));
    CHECK(result && result->players[1].cell == cell(1, 0, 2));
    CHECK(result && result->players[0] == before.players[0]);

    const auto fallPuzzle = makePuzzle({ { "......" }, { "..    " }, { "CR#   " } });
    const auto fallen = rules::activate(fallPuzzle, forcePushState(fallPuzzle));
    CHECK(fallen && fallen->movables[0].cell == cell(3, 0, 1));
    CHECK(fallen && !fallen->movables[0].dead);
}

void testForcePushComposesWithSwitchesAndMirrors()
{
    TEST("Force Push and occupied buttons share Activate");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "CR# G " } },
        .gates = { { .cell = cell(4, 0, 1), .pressurePlates = { cell(0, 0, 1) } } },
        .plates = { { .cell = cell(0, 0, 1), .tile = TileType::Button } },
    }, "Force Push button");
    const auto result = rules::previewActivation(puzzle, forcePushState(puzzle));
    CHECK(result && result->after.movables[0].cell == cell(3, 0, 1));
    CHECK(result && result->pulsedButtons ==
        std::vector<GridPosition3> { cell(0, 0, 1) });
    CHECK(result && result->after.activeButtons.empty());
    CHECK(result && !rules::isGateOpen(puzzle, result->after, puzzle.gates()[0]));

    TEST("Force Push releases physical plates and marks global signal activity");
    const auto plate = Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "CR# G " } },
        .gates = { { .cell = cell(4, 0, 1), .pressurePlates = { cell(1, 0, 1) } } },
        .plates = { { .cell = cell(1, 0, 1), .tile = TileType::PressurePlate } },
    }, "Force Push plate release");
    const auto plateBefore = forcePushState(plate);
    CHECK(rules::isGateOpen(plate, plateBefore, plate.gates()[0]));
    const auto released = rules::previewActivation(plate, plateBefore);
    CHECK(released && released->pressurePlateActivityChanged);
    CHECK(released && !rules::isGateOpen(plate, released->after, plate.gates()[0]));

    TEST("Force Push succeeds independently of a valid or invalid mirror transaction");
    for (const bool invalidMirror : { false, true }) {
        auto layers = Puzzle::LayerRows {
            { ".......", ".......", ".......", ".......", "......." },
            { "  3    ", "       ", "  C    ", "       ", "  2    " },
        };
        if (invalidMirror) layers[1][0][0] = '#';
        const auto mirrors = makePuzzle(layers);
        auto state = rules::initialState(mirrors);
        state.players.push_back({ .id = 50, .cell = cell(0, 3, 1),
            .character = CharacterType::Engineer, .controller = 50, .facing = MoveDirection::Right });
        state.players[1].abilityGrants.grant(CharacterAbility::ForcePush);
        state.movables.push_back({ .id = 100, .type = TileType::Rock, .cell = cell(1, 3, 1) });
        const auto activated = rules::previewActivation(mirrors, state);
        CHECK(activated.has_value());
        if (!activated) continue;
        CHECK(activated->after.movables.back().cell == cell(2, 3, 1));
        CHECK(activated->after.players.size() == (invalidMirror ? 2U : 3U));
        CHECK(activated->forcePushPlayers == std::vector<EntityId> { 50 });
        CHECK(activated->entities.empty() == invalidMirror);
    }
}

void testEngineerWalksThroughGemsAndTurnsOnlyByMoving()
{
    TEST("Engineer walks through gems, cannot push, and keeps its heading when blocked");
    auto layers = Puzzle::LayerRows { { ".....", ".....", "....." },
        { " #   ", " CR  ", "     " } };
    layers[1][2][1] = tileTypeToChar(TileType::Gem);
    const auto puzzle = makePuzzle(layers, CharacterType::Engineer);
    auto state = rules::initialState(puzzle);
    state.players[0].facing = MoveDirection::Down;
    CHECK(rules::heroAbilities(puzzle, state, 0).pushPower == 0);
    CHECK(rules::step(puzzle, state, MoveDirection::Up) == state);
    CHECK(rules::step(puzzle, state, MoveDirection::Right) == state);
    const auto walked = rules::step(puzzle, state, MoveDirection::Down);
    CHECK(walked.players[0].cell == cell(1, 2, 1));
    CHECK(rules::movableAt(walked, cell(1, 2, 1)) != nullptr);
    const auto turned = rules::step(puzzle, walked, MoveDirection::Left);
    CHECK(turned.players[0].cell == cell(0, 2, 1));
    CHECK(rules::playerFacing(turned.players[0]) == MoveDirection::Left);
    CHECK(turned.movables == state.movables);

    state.players[0].character = CharacterType::Cleric;
    CHECK(rules::step(puzzle, state, MoveDirection::Down).players[0].cell == state.players[0].cell);
}

void testEngineerCarriesSeveralGemsAndPlacesOnlyInEmptySlots()
{
    TEST("Engineer carries several exact gem identities and places them one at a time");
    auto layers = Puzzle::LayerRows { { "......" }, { "C     " } };
    layers[1][0][1] = tileTypeToChar(TileType::Gem);
    layers[1][0][2] = tileTypeToChar(TileType::Gem);
    layers[1][0][4] = tileTypeToChar(TileType::GemReceiver);
    layers[1][0][5] = tileTypeToChar(TileType::GemReceiver);
    const auto puzzle = makePuzzle(layers, CharacterType::Engineer);
    const auto before = rules::initialState(puzzle);
    CHECK(!rules::handleGem(puzzle, before));
    const auto atFirst = rules::step(puzzle, before, MoveDirection::Right);
    CHECK(!rules::activate(puzzle, atFirst));
    const auto first = rules::handleGem(puzzle, atFirst);
    CHECK(first.has_value());
    if (!first) return;
    const auto firstId = before.movables[0].id;
    const auto secondId = before.movables[1].id;
    CHECK(first->players[0].carriedGems == std::vector<EntityId> { firstId });
    CHECK(first->movables.size() == before.movables.size());
    CHECK(first->movables[0].dead);
    auto restored = *first;
    StateDelta::between(atFirst, *first).inverted().applyTo(restored);
    CHECK(restored == atFirst);
    const auto atSecond = rules::step(puzzle, *first, MoveDirection::Right);
    const auto second = rules::handleGem(puzzle, atSecond);
    CHECK(second.has_value());
    if (!second) return;
    CHECK((second->players[0].carriedGems == std::vector<EntityId> { firstId, secondId }));
    const auto emptyFloor = rules::step(puzzle, *second, MoveDirection::Right);
    CHECK(!rules::handleGem(puzzle, emptyFloor));
    const auto atSlot = rules::step(puzzle, emptyFloor, MoveDirection::Right);
    const auto placed = rules::handleGem(puzzle, atSlot);
    CHECK(placed.has_value());
    if (!placed) return;
    CHECK(placed->players[0].carriedGems == std::vector<EntityId> { firstId });
    CHECK(placed->movables[0].dead);
    CHECK(!placed->movables[1].dead);
    CHECK(placed->movables[1].id == secondId);
    CHECK(placed->movables[1].cell == cell(4, 0, 1));
    CHECK(rules::isGemReceiverActive(puzzle, *placed, cell(4, 0, 1)));
    const auto atOtherSlot = rules::step(puzzle, *placed, MoveDirection::Right);
    const auto final = rules::handleGem(puzzle, atOtherSlot);
    CHECK(final && final->players[0].carriedGems.empty());
    CHECK(final && rules::beamsPowered(puzzle, *final));
    const auto pickedBackUp = rules::handleGem(puzzle, *placed);
    CHECK(pickedBackUp && pickedBackUp->players[0].carriedGems.size() == 2);
    CHECK(pickedBackUp && !rules::isGemReceiverActive(puzzle, *pickedBackUp, cell(4, 0, 1)));
    restored = *placed;
    StateDelta::between(atSlot, *placed).inverted().applyTo(restored);
    CHECK(restored == atSlot);

    auto blocked = atSlot;
    blocked.movables.push_back({ .id = 100, .type = TileType::Rock, .cell = cell(4, 0, 1) });
    CHECK(!rules::handleGem(puzzle, blocked));
    auto otherHero = atFirst;
    otherHero.players[0].character = CharacterType::Rogue;
    CHECK(!rules::handleGem(puzzle, otherHero));
    CHECK(!rules::handleGem(puzzle, atFirst, 999));
    CHECK(rules::handleGem(puzzle, atFirst, rules::playerControllerId(atFirst, 0)).has_value());
}

void testEngineerPickupWithdrawsGemPoweredTerrainProtection()
{
    TEST("Engineer pickup immediately disables receiver beams, and who is in rock waits there");
    auto layers = Puzzle::LayerRows { { "......", "......" }, { "C     ", "   #  " } };
    layers[1][0][1] = tileTypeToChar(TileType::Gem);
    layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterGreenEast);
    const auto puzzle = Puzzle::loadFromDefinition({ .layers = layers,
        .plates = { { .cell = cell(1, 0, 1), .tile = TileType::GemReceiver } },
        .character = CharacterType::Engineer }, "Engineer beam power");
    auto state = rules::initialState(puzzle);
    state.players[0].cell = cell(1, 0, 1);
    state.players.push_back({ .id = 50, .cell = cell(3, 1, 1),
        .character = CharacterType::Rogue, .controller = 50 });
    CHECK(rules::beamsPowered(puzzle, state));
    const auto handled = rules::handleGem(puzzle, state);
    CHECK(handled.has_value());
    CHECK(handled && !rules::anyPlayerDead(*handled));
    CHECK(handled && handled->players[1].cell == cell(3, 1, 1));
    CHECK(handled && rules::isUnitLocked(puzzle, *handled, cell(3, 1, 1)));
    CHECK(handled && !rules::beamsPowered(puzzle, *handled));
}

Puzzle enemyGatePuzzle(Puzzle::LayerRows layers, GridPosition3 gate,
    bool startOpen = false, CharacterType character = CharacterType::Rogue)
{
    layers[gate.z][gate.y][gate.x] = tileTypeToChar(TileType::EnemyGate);
    return Puzzle::loadFromDefinition({
        .layers = std::move(layers),
        .gates = { Puzzle::Gate { .cell = gate, .color = enemyGateColor,
            .startOpen = startOpen, .enemyGate = true } },
        .character = character,
    }, "enemy gate test");
}

void testEnemyGatesCountLivingEnemiesAndTurrets()
{
    TEST("enemy gates count living enemies and turrets, including zero enemies");
    for (const bool startOpen : { false, true }) {
        const auto puzzle = enemyGatePuzzle({ { "......" }, { "C Nn G" } }, cell(5, 0, 1), startOpen);
        auto state = rules::initialState(puzzle);
        const auto open = [&] { return rules::isGateOpen(puzzle, state, puzzle.gates()[0]); };
        CHECK(open() == startOpen);
        state.enemies[0].dead = true;
        CHECK(open() == startOpen); // the turret is still alive
        state.movables[0].fallen = true;
        CHECK(open() != startOpen);
        state.enemies[0].dead = false;
        state.enemies[0].fallen = true;
        CHECK(open() != startOpen); // water deaths count too
        state.movables[0].fallen = false;
        state.movables[0].dead = true;
        CHECK(open() != startOpen);
        state.enemies[0].fallen = false;
        CHECK(open() == startOpen); // a restored enemy reactivates the gate
        state.enemies.clear();
        state.movables.clear();
        CHECK(open() != startOpen);
        state.movables.push_back({ .type = TileType::Rock, .cell = puzzle.gates()[0].cell });
        CHECK(open() != startOpen); // nothing in its cell holds a gate open
    }
}

void testEnemyGatesReactToDeathsAndCrystallizationInTheSameStep()
{
    TEST("enemy gates react to mutual turret kills and preserve undo deltas");
    const auto turrets = enemyGatePuzzle({ { ".....", "....." },
        { "e   w", "C G  " } }, cell(2, 1, 1));
    const auto before = rules::initialState(turrets);
    const auto after = rules::step(turrets, before);
    CHECK(after.movables[0].dead && after.movables[1].dead);
    CHECK(rules::isGateOpen(turrets, after, turrets.gates()[0]));
    CHECK(!rules::isGateOpen(turrets, before, turrets.gates()[0]));
    const auto delta = StateDelta::between(before, after);
    auto restored = after;
    delta.inverted().applyTo(restored);
    CHECK(restored == before);

    TEST("enemy gate opening drops its riders in the same step");
    const auto support = enemyGatePuzzle({ { ".....", "....." },
        { "e   w", "  G  " }, { "     ", "  C  " } }, cell(2, 1, 1));
    const auto dropped = rules::step(support, rules::initialState(support));
    CHECK(dropped.players[0].cell == cell(2, 1, 1));
    CHECK(!dropped.players[0].dead);

    TEST("inverted enemy gate closing crushes its occupant in the same step");
    const auto inverted = enemyGatePuzzle({ { ".....", "....." },
        { "e   w", "C G  " } }, cell(2, 1, 1), true);
    auto occupied = rules::initialState(inverted);
    occupied.players[0].cell = cell(2, 1, 1);
    const auto crushed = rules::step(inverted, occupied);
    CHECK(crushed.players[0].dead);

    TEST("enemy gates react to crystallization and restoration");
    for (const bool startOpen : { false, true }) {
        const auto puzzle = enemyGatePuzzle({ { "....." }, { "CNG  " } },
            cell(2, 0, 1), startOpen, CharacterType::Druid);
        const auto initial = rules::initialState(puzzle);
        const auto crystal = rules::step(puzzle, initial, MoveDirection::Right);
        CHECK(crystal.enemies.empty());
        CHECK(crystal.movables.size() == 1);
        CHECK(crystal.movables[0].type == TileType::Crystal);
        CHECK(rules::isGateOpen(puzzle, crystal, puzzle.gates()[0]) != startOpen);
        const auto revived = rules::step(puzzle, crystal, MoveDirection::Right);
        CHECK(revived.enemies.size() == 1);
        CHECK(revived.movables.empty());
        CHECK(rules::isGateOpen(puzzle, revived, puzzle.gates()[0]) == startOpen);
    }

    TEST("enemy gates react when the last enemy is pushed into water");
    const auto water = enemyGatePuzzle({ { "..W.." }, { "CNG  " } }, cell(2, 0, 1), true);
    // Put the water beside the enemy; the inverted gate occupies another cell.
    auto state = rules::initialState(water);
    state.enemies[0].cell = cell(1, 0, 1);
    // The open gate lets the enemy fall into the water beneath it.
    state = rules::step(water, state, MoveDirection::Right);
    CHECK(state.enemies[0].fallen || state.enemies[0].dead);
    CHECK(!rules::isGateOpen(water, state, water.gates()[0]));
}

void testOpenGatesBesideWaterFillWithIt()
{
    // Two gates in a row between the hero's bank and the water, over a bed.
    const auto gated = [](std::string channel, bool startOpen) {
        return Puzzle::loadFromDefinition({
            .layers = { { "......", "......" }, { channel, "......" }, { "CR    ", std::string("     ") + tileTypeToChar(TileType::PressurePlate) } },
            .gates = { { .cell = cell(2, 0, 1), .pressurePlates = { cell(5, 1, 2) }, .startOpen = startOpen },
                { .cell = cell(3, 0, 1), .pressurePlates = { cell(5, 1, 2) }, .startOpen = startOpen } },
        }, "gates in water");
    };
    const GridPosition3 near = cell(2, 0, 1);

    TEST("an open gate is water when water reaches it, also through another gate");
    const auto puzzle = gated("..GGW.", true);
    auto state = rules::initialState(puzzle);
    CHECK(puzzle.gateHoldsWater(near) && puzzle.gateHoldsWater(cell(3, 0, 1)));
    CHECK(rules::liveTileAt(puzzle, state, near) == TileType::Water);
    CHECK(rules::isUnfilledWater(puzzle, state, cell(2, 0, 2)));

    TEST("a hero does not walk into an open gate that holds water");
    auto wading = state;
    wading.movables.clear();
    wading = rules::step(puzzle, wading, MoveDirection::Right);
    CHECK(wading.players[0].cell == cell(1, 0, 2));
    CHECK(rules::step(puzzle, wading, MoveDirection::Right) == wading);

    TEST("a rock fills it and makes a way across until the gate closes on it");
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.movables[0].fallen && state.movables[0].cell == cell(2, 0, 2));
    CHECK(!rules::isUnfilledWater(puzzle, state, cell(2, 0, 2)));
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(!state.players[0].dead && !state.players[0].drowned && state.players[0].cell == cell(2, 0, 2));
    state.players.push_back({ .id = 50, .cell = cell(5, 1, 2), .controller = 50 });
    CHECK(!rules::isGateOpen(puzzle, state, puzzle.gates()[0]));
    CHECK(!rules::isGateOpen(puzzle, state, puzzle.gates()[1]));
    state = rules::step(puzzle, state);
    CHECK(state.movables[0].dead);
    CHECK(!state.players[0].dead && state.players[0].cell == cell(2, 0, 2)); // stands on the gate
    state.players.pop_back();
    CHECK(rules::isUnfilledWater(puzzle, state, cell(2, 0, 2)));
    state = rules::step(puzzle, state);
    CHECK(!rules::fallenMovableAt(state, cell(2, 0, 2)));

    TEST("a closed gate in water is solid, and an open one on dry land is empty");
    const auto closed = gated("..GGW.", false);
    CHECK(tileTypeIsGate(rules::liveTileAt(closed, rules::initialState(closed), near)));
    CHECK(!rules::isUnfilledWater(closed, rules::initialState(closed), cell(2, 0, 2)));
    const auto dry = gated("..GG.W", true);
    state = rules::step(dry, rules::initialState(dry), MoveDirection::Right);
    CHECK(!dry.gateHoldsWater(near));
    CHECK(!state.movables[0].fallen && state.movables[0].cell == near);
}

void testClericCannotPushAndResistsAttacks()
{
    TEST("cleric cannot push blocks or enemies and resists attacks");
    for (const char blocker : std::string("RI1eN")) {
        const Puzzle puzzle = makePuzzle({ { "...." },
            { std::string("C") + blocker + "  " } }, CharacterType::Cleric);
        const auto before = rules::initialState(puzzle);
        const auto after = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(after.players[0].cell == before.players[0].cell);
        CHECK(after.movables == before.movables);
        CHECK(after.enemies == before.enemies);
        CHECK(!after.players[0].dead);
    }
    const Puzzle enemy = makePuzzle({ { "....", "...." },
        { "C   ", " N  " } }, CharacterType::Cleric);
    const auto attacked = rules::step(enemy, rules::initialState(enemy), MoveDirection::Right);
    CHECK(attacked.players[0].cell == cell(1, 0, 1));
    CHECK(!attacked.players[0].dead);
    CHECK(rules::clericGravityProtection(enemy, attacked)[0]);
}

void testLinkedClericsKeepEachOtherUp()
{
    TEST("an attack on one linked Cleric holds up the others and who stands beside them");
    const Puzzle puzzle = makePuzzle({ { "......", ".    .", "......" },
        { "C C   ", "     Q", "e     " } }, CharacterType::Cleric);
    auto state = rules::initialState(puzzle);
    state.players[0].cell = cell(0, 1, 1);
    state.players[1].cell = cell(3, 1, 1);
    state.players[2].cell = cell(4, 1, 1);
    CHECK(!rules::clericGravityProtection(puzzle, state)[1]);
    state.players[0].cell = cell(1, 2, 1);
    CHECK(rules::clericGravityProtection(puzzle, state)[0]);
    CHECK(!rules::clericGravityProtection(puzzle, state)[1]);
    state.players[1].controller = state.players[0].controller;
    const auto linked = rules::clericGravityProtection(puzzle, state);
    CHECK(linked[0] && linked[1]);
    CHECK(linked[2]);
}

void testClericWalksOverWaterAndAirOnlyWhileAttacked()
{
    TEST("cleric walks over water and air only while attacked");
    for (const std::string floor : { ".WWWW.", ".    ." }) {
        const Puzzle puzzle = makePuzzle({ { "......", floor },
            { " C    ", "e     " } }, CharacterType::Cleric);
        const auto before = rules::initialState(puzzle);
        CHECK(!rules::clericGravityProtection(puzzle, before)[0]);
        const auto entered = rules::stepWithEvents(puzzle, before, MoveDirection::Down);
        CHECK(entered.state.players[0].cell == cell(1, 1, 1));
        CHECK(!entered.state.players[0].dead);
        CHECK(!entered.state.players[0].drowned);
        CHECK(entered.turretShots.size() == 1);
        CHECK(rules::clericGravityProtection(puzzle, entered.state)[0]);
        const auto walking = rules::step(puzzle, entered.state, MoveDirection::Right);
        CHECK(walking.players[0].cell == cell(2, 1, 1));
        CHECK(!walking.players[0].dead);
        const auto exited = rules::step(puzzle, walking, MoveDirection::Up);
        CHECK(exited.players[0].cell == cell(2, 0, 1));
        CHECK(!rules::clericGravityProtection(puzzle, exited)[0]);

        auto noAttack = before;
        noAttack.movables[0].dead = true;
        CHECK(rules::step(puzzle, noAttack, MoveDirection::Down) == noAttack);
        CHECK(!rules::clericGravityProtection(puzzle, noAttack)[0]);
    }
}

void testClericProtectsOnlyCardinalAlliesAndDoesNotRelay()
{
    TEST("cleric protects cardinal allies against enemies and turrets without relaying");
    const Puzzle puzzle = makePuzzle({ { ".....", ".....", ".....", "....." },
        { " NN  ", "eQC K", "  UQ ", "     " } }, CharacterType::Cleric);
    auto before = rules::initialState(puzzle);
    // Concrete hero tiles override the legacy Cleric start.
    CHECK(before.players[1].character == CharacterType::Cleric);
    auto protection = rules::clericGravityProtection(puzzle, before);
    CHECK(protection[0]); // west ally
    CHECK(protection[1]); // attacked Cleric
    CHECK(!protection[2]); // two cells east, no relay
    CHECK(protection[3]); // south ally
    CHECK(!protection[4]); // diagonal ally
    auto entering = before;
    entering.players[0].cell = cell(1, 2, 1);
    const auto after = rules::scopedStepWithEvents(puzzle, entering, MoveDirection::Up,
        {}, { .actors = { entering.players[0].id } });
    CHECK(!after.state.players[0].dead); // survives adjacency and a clear shot
    CHECK(!after.state.players[1].dead);

    before.players[0].cell = cell(2, 1, 2);
    CHECK(!rules::clericGravityProtection(puzzle, before)[0]);
    before.enemies[0].dead = true;
    before.enemies[1].dead = true;
    // The west hero no longer occludes the turret; Cleric remains targeted.
    CHECK(rules::clericGravityProtection(puzzle, before)[1]);
    before.movables[0].dead = true;
    CHECK(std::ranges::none_of(rules::clericGravityProtection(puzzle, before),
        [](char value) { return value != 0; }));
}

void testClericLosesGravityImmediatelyWhenSightlineCloses()
{
    TEST("cleric and adjacent ally fall when an out-of-scope attack is blocked");
    for (const bool water : { false, true }) {
        const Puzzle puzzle = makePuzzle({
            { "....", water ? "..WW" : "..  ", "...." },
            { " v  ", "e C ", "    " } }, CharacterType::Cleric);
        auto before = rules::initialState(puzzle);
        before.movables.push_back({ .id = 1234, .type = TileType::Rock, .cell = cell(1, 0, 1) });
        before.players.push_back({ .id = 1235, .cell = cell(3, 1, 1),
            .character = CharacterType::Rogue, .controller = 1235 });
        CHECK(rules::clericGravityProtection(puzzle, before)[0]);
        CHECK(rules::clericGravityProtection(puzzle, before)[1]);
        const auto result = rules::scopedStepWithEvents(puzzle, before, std::nullopt,
            rules::StepRates {}, rules::StepScope { .actors = { 1234 } });
        CHECK(result.state.movables.back().cell == cell(1, 1, 1));
        CHECK(result.state.players[0].dead);
        CHECK(result.state.players[1].dead);
        CHECK(result.state.players[0].drowned == water);
        CHECK(result.state.players[1].drowned == water);
        const auto delta = StateDelta::between(before, result.state);
        auto restored = result.state;
        delta.inverted().applyTo(restored);
        CHECK(restored == before);
    }
}

void testClericAlliesCrossWaterAndLoseProtectionWhenLeaving()
{
    TEST("adjacent allies walk on water and lose protection when leaving");
    const Puzzle puzzle = makePuzzle({ { ".....", ".WWW.", "....." },
        { "  N  ", "  C  ", " Q   " } }, CharacterType::Cleric);
    const auto before = rules::initialState(puzzle);
    const auto allyId = before.players[1].id;
    const auto after = rules::scopedStep(puzzle, before, MoveDirection::Up,
        {}, { .actors = { allyId } });
    CHECK(after.players[1].cell == cell(1, 1, 1));
    CHECK(!after.players[1].dead);
    CHECK(rules::clericGravityProtection(puzzle, after)[1]);
    const auto leaving = rules::scopedStep(puzzle, after, MoveDirection::Down,
        {}, { .actors = { allyId } });
    CHECK(leaving.players[1].cell == cell(1, 2, 1));
    CHECK(!rules::clericGravityProtection(puzzle, leaving)[1]);
    auto noAttack = before;
    noAttack.enemies[0].dead = true;
    CHECK(rules::scopedStep(puzzle, noAttack, MoveDirection::Up,
        {}, { .actors = { allyId } }).players[1] == noAttack.players[1]);
}

void testIdleClericProtectsKnightWhoEntersTurretFire()
{
    TEST("idle Cleric protects adjacent Knight when only the Knight is targeted");
    for (const char support : std::string(".W ")) {
        std::vector<std::vector<std::string>> layers {
            { ".....", ".....", ".....", ".....", ".....", "....." },
            { "     ", "     ", "  C  ", "e    ", "  K  ", "     " },
        };
        layers[0][3][2] = support;
        const auto puzzle = makePuzzle(layers, CharacterType::Cleric);
        const auto before = rules::initialState(puzzle);
        const auto knightId = before.players[1].id;
        const rules::StepScope knight { .actors = { knightId } };
        CHECK(!rules::clericAttackProtection(puzzle, before)[1]);
        CHECK(!rules::clericGravityProtection(puzzle, before)[0]);
        CHECK(!rules::clericGravityProtection(puzzle, before)[1]);

        const auto entered = rules::scopedStepWithEvents(puzzle, before,
            MoveDirection::Up, {}, knight);
        CHECK(entered.state.players[1].cell == cell(2, 3, 1));
        CHECK(!entered.state.players[1].dead);
        CHECK(!entered.state.players[1].drowned);
        CHECK(!entered.state.players[0].dead);
        CHECK(entered.turretShots.size() == 1);
        if (!entered.turretShots.empty()) {
            CHECK(entered.turretShots[0].target.id == knightId);
        }
        const auto attacks = rules::clericAttackProtection(puzzle, entered.state);
        const auto gravity = rules::clericGravityProtection(puzzle, entered.state);
        CHECK(attacks[0]);
        CHECK(attacks[1]);
        CHECK(gravity[0]); // Sharing active protection also protects the Cleric.
        CHECK(gravity[1]);

        if (support == '.') {
            const auto outside = rules::scopedStep(puzzle, entered.state,
                MoveDirection::Right, {}, knight);
            CHECK(outside.players[1].cell == cell(3, 3, 1));
            CHECK(outside.players[1].dead);
            CHECK(!outside.players[0].dead);
            auto noCleric = before;
            noCleric.players[0].dead = true;
            CHECK(rules::scopedStep(puzzle, noCleric,
                MoveDirection::Up, {}, knight).players[1].dead);
        } else {
            auto noAttack = before;
            noAttack.movables[0].dead = true;
            CHECK(rules::scopedStep(puzzle, noAttack,
                MoveDirection::Up, {}, knight) == noAttack);
        }
        auto restored = entered.state;
        StateDelta::between(before, entered.state).inverted().applyTo(restored);
        CHECK(restored == before);
    }
}

void testKnightInterceptsTurretShotBesideCleric()
{
    TEST("Knight intercepts a turret shot without losing the Cleric's shared immunity");
    const auto puzzle = makePuzzle({ { ".....", "....." },
        { "e  C ", "  K  " } }, CharacterType::Cleric);
    const auto before = rules::initialState(puzzle);
    CHECK(rules::clericGravityProtection(puzzle, before)[0]);
    const auto after = rules::scopedStepWithEvents(puzzle, before, MoveDirection::Up,
        {}, { .actors = { before.players[1].id } });
    CHECK(after.state.players[1].cell == cell(2, 0, 1));
    CHECK(!after.state.players[0].dead);
    CHECK(!after.state.players[1].dead);
    CHECK(after.turretShots.size() == 1);
    if (!after.turretShots.empty()) {
        CHECK(after.turretShots[0].target.id == before.players[1].id);
    }
    CHECK(rules::clericAttackProtection(puzzle, after.state)[1]);
    CHECK(rules::clericGravityProtection(puzzle, after.state)[0]);
    CHECK(rules::clericGravityProtection(puzzle, after.state)[1]);
}

void testIdleClericSharesAttackImmunityWithAllFourNeighbours()
{
    TEST("idle Cleric protects cardinal neighbours without extending or relaying the aura");
    const auto puzzle = makePuzzle({ { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "  C  ", "     ", "     " } }, CharacterType::Cleric);
    auto state = rules::initialState(puzzle);
    for (const auto direction : { MoveDirection::Up, MoveDirection::Down,
            MoveDirection::Left, MoveDirection::Right }) {
        state.players.push_back({ .cell = rules::movementTarget(cell(2, 2, 1), direction),
            .character = CharacterType::Knight });
    }
    state.players.push_back({ .cell = cell(3, 3, 1), .character = CharacterType::Knight });
    state.players.push_back({ .cell = cell(2, 0, 1), .character = CharacterType::Knight });
    state.players.push_back({ .cell = cell(2, 2, 2), .character = CharacterType::Knight });
    const auto attacks = rules::clericAttackProtection(puzzle, state);
    for (std::size_t i = 0; i < 5; ++i) CHECK(attacks[i]);
    for (std::size_t i = 5; i < attacks.size(); ++i) CHECK(!attacks[i]);
    CHECK(std::ranges::none_of(rules::clericGravityProtection(puzzle, state),
        [](char value) { return value != 0; }));

    const auto combat = makePuzzle({ { ".....", ".....", ".....", "....." },
        { "     ", " C   ", "  N  ", " K   " } }, CharacterType::Cleric);
    const auto before = rules::initialState(combat);
    const auto after = rules::scopedStep(combat, before, MoveDirection::Up,
        {}, { .actors = { before.players[1].id } });
    CHECK(after.players[1].cell == cell(1, 2, 1));
    CHECK(!after.players[1].dead);
    CHECK(rules::clericGravityProtection(combat, after)[0]);
    CHECK(rules::clericGravityProtection(combat, after)[1]);
}

void testMovingClericExposesStationaryAllyToAttacks()
{
    TEST("moving Cleric exposes a stationary ally to turret and enemy attacks");
    const auto turret = makePuzzle({ { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "  C  ", "e K  ", "     " } }, CharacterType::Cleric);
    const auto before = rules::initialState(turret);
    const auto after = rules::scopedStepWithEvents(turret, before, MoveDirection::Up,
        {}, { .actors = { before.players[0].id } });
    CHECK(after.state.players[0].cell == cell(2, 1, 1));
    CHECK(after.state.players[1].cell == before.players[1].cell);
    CHECK(after.state.players[1].dead);
    CHECK(after.turretShots.size() == 1);

    const auto enemy = makePuzzle({ { "....", "....", "....", "...." },
        { "    ", " C  ", " KN ", "    " } }, CharacterType::Cleric);
    const auto enemyBefore = rules::initialState(enemy);
    const auto exposed = rules::scopedStep(enemy, enemyBefore, MoveDirection::Up,
        {}, { .actors = { enemyBefore.players[0].id } });
    CHECK(exposed.players[1].cell == enemyBefore.players[1].cell);
    CHECK(exposed.players[1].dead);
}

void testKnightPushesSharingClericAcrossAirAndWater()
{
    TEST("Knight pushes a sharing Cleric across air and water while both stay protected");
    for (const auto& gap : { std::string("   "), std::string("WWW") }) {
        const auto puzzle = makePuzzle({ { "...." + gap + "..." },
            { "e KC      " } }, CharacterType::Cleric);
        auto state = rules::initialState(puzzle);
        const rules::StepScope knight { .actors = { state.players[0].id } };
        CHECK(state.players[0].character == CharacterType::Knight);
        CHECK(state.players[1].character == CharacterType::Cleric);
        CHECK(rules::clericGravityProtection(puzzle, state)[0]);
        CHECK(rules::clericGravityProtection(puzzle, state)[1]);
        const auto initial = state;
        for (int step = 1; step <= 5; ++step) {
            const auto after = rules::scopedStepWithEvents(puzzle, state,
                MoveDirection::Right, {}, knight);
            CHECK(after.state.players[0].cell == cell(2 + step, 0, 1));
            CHECK(after.state.players[1].cell == cell(3 + step, 0, 1));
            CHECK(!after.state.players[0].dead);
            CHECK(!after.state.players[1].dead);
            CHECK(!after.state.players[1].drowned);
            CHECK(after.turretShots.size() == 1);
            CHECK(rules::clericGravityProtection(puzzle, after.state)[1]);
            state = after.state;
        }
        auto noAttack = initial;
        noAttack.movables[0].dead = true;
        const auto unprotected = rules::scopedStep(puzzle, noAttack, MoveDirection::Right, {}, knight);
        CHECK(unprotected.players[0].cell == cell(3, 0, 1));
        CHECK(!unprotected.players[0].dead);
        CHECK(unprotected.players[1].cell == cell(4, 0, gap == "WWW" ? 1 : 0));
        CHECK(unprotected.players[1].drowned == (gap == "WWW"));
        CHECK(unprotected.players[1].dead);
        rules::StepRates fast;
        fast.playerMove = 2;
        const auto twice = rules::scopedStep(puzzle, initial, MoveDirection::Right, fast, knight);
        CHECK(twice.players[0].cell == cell(4, 0, 1));
        CHECK(twice.players[1].cell == cell(5, 0, 1));
        CHECK(!twice.players[1].dead);
        auto restored = twice;
        StateDelta::between(initial, twice).inverted().applyTo(restored);
        CHECK(restored == initial);
    }
}

void testPaladinShovesClericFromBankToBank()
{
    TEST("Paladin shoves the Cleric from solid ground across a void to the far bank");
    const auto puzzle = makePuzzle({ { ".....   ..." }, { "e QC       " } },
        CharacterType::Cleric);
    const auto initial = rules::initialState(puzzle);
    auto state = initial;
    const rules::StepScope pusher { .actors = { initial.players[0].id } };
    for (int step = 1; step <= 6; ++step) {
        const auto after = rules::scopedStepWithEvents(puzzle, state, MoveDirection::Right, {}, pusher);
        CHECK(after.playerPushedAlly);
        CHECK(after.state.players[0].cell == cell(2 + step, 0, 1));
        CHECK(after.state.players[1].cell == cell(3 + step, 0, 1));
        CHECK(!rules::anyPlayerDead(after.state));
        CHECK(rules::clericGravityProtection(puzzle, after.state)[0]);
        CHECK(rules::clericGravityProtection(puzzle, after.state)[1]);
        CHECK(after.turretShots.size() == 1);
        state = after.state;
    }
    StateDelta::between(initial, state).inverted().applyTo(state);
    CHECK(state == initial);
}

void testPushPowerCanShoveProtectedClericAcrossLethalTerrain()
{
    TEST("ordinary push power shoves a protected Cleric across water and air");
    for (const std::string gap : { "WWW", "   " }) {
        for (const bool attacksCleric : { false, true }) {
            const auto puzzle = makePuzzle({ { "...." + gap + "..." },
                { attacksCleric ? "  QC    w " : "e QC      " } }, CharacterType::Cleric);
            const auto initial = rules::initialState(puzzle);
            const rules::StepScope pusher { .actors = { initial.players[0].id } };
            const auto after = rules::scopedStepWithEvents(
                puzzle, initial, MoveDirection::Right, {}, pusher);
            CHECK(after.playerPushedAlly);
            CHECK(after.state.players[0].cell == cell(3, 0, 1));
            CHECK(after.state.players[1].cell == cell(4, 0, 1));
            CHECK(!after.state.players[0].dead);
            CHECK(!after.state.players[1].dead);
            CHECK(rules::clericGravityProtection(puzzle, after.state)[1]);
            CHECK(after.turretShots.size() == 1);
            if (!after.turretShots.empty()) {
                const std::size_t target = attacksCleric ? 1 : 0;
                CHECK(after.turretShots.front().target.id == initial.players[target].id);
            }

            auto thief = initial;
            thief.players[0].character = CharacterType::Thief;
            const auto blocked = rules::scopedStepWithEvents(
                puzzle, thief, MoveDirection::Right, {}, pusher);
            CHECK(!blocked.playerPushedAlly);
            CHECK(blocked.state == thief);

            const auto shared = rules::scopedStepWithEvents(puzzle, initial, MoveDirection::Right, {},
                { .actors = { initial.players[0].id, initial.players[1].id } });
            CHECK(shared.state.players[0].cell == after.state.players[0].cell);
            CHECK(shared.state.players[1].cell == cell(4, 0, 1));
            CHECK(!shared.state.players[1].dead);
            CHECK(!shared.playerPushedAlly);
        }
    }
}

void testClericShoveChecksThreatAtLanding()
{
    TEST("a shove can enter an attack but cannot carry the aura away from one");
    for (const bool entersAttack : { false, true }) {
        const auto puzzle = makePuzzle({ { "......", "....W." },
            { entersAttack ? "    N " : "  N   ", "  QC  " } }, CharacterType::Cleric);
        const auto initial = rules::initialState(puzzle);
        CHECK(rules::clericGravityProtection(puzzle, initial)[1] == !entersAttack);
        const auto after = rules::scopedStepWithEvents(puzzle, initial, MoveDirection::Right, {},
            { .actors = { initial.players[0].id } });
        CHECK(after.playerPushedAlly);
        CHECK(after.state.players[1].cell == cell(4, 1, 1));
        CHECK(after.state.players[1].dead == !entersAttack);
        CHECK(after.state.players[1].drowned == !entersAttack);
    }
}

void testPusherWillNotFallAfterShovingClericToSafety()
{
    TEST("a Paladin does not shove the Cleric when it would lose its own protection");
    for (const char terrain : { ' ', 'W' }) {
        const auto puzzle = makePuzzle({ { "......", std::string("..") + terrain + "..." },
            { " N    ", " QC   " }, { "      ", " R    " } }, CharacterType::Cleric);
        const auto initial = rules::initialState(puzzle);
        CHECK(rules::clericGravityProtection(puzzle, initial)[0]);
        const auto after = rules::scopedStepWithEvents(puzzle, initial, MoveDirection::Right, {},
            { .actors = { initial.players[0].id } });
        CHECK(!after.playerPushedAlly);
        CHECK(after.state == initial);
    }
}

void testLinkedRockCanRemoveProtectionGainedDuringClericShove()
{
    TEST("a linked rock that would remove newly gained gravity protection stops the shove");
    const Vec3 red { 1, 0, 0 };
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { ".......", "...WW..", ".......", ".......", "......." },
            { "       ", "  QC   ", "   R   ", "    n  ", " QR    " },
        },
        .objectLinks = {
            { .cell = cell(3, 2, 1), .color = red },
            { .cell = cell(2, 4, 1), .color = red },
        },
        .character = CharacterType::Cleric,
    }, "linked rock cuts off shove protection");
    const auto initial = rules::initialState(puzzle);
    CHECK(!rules::clericGravityProtection(puzzle, initial)[1]);
    const auto after = rules::scopedStepWithEvents(puzzle, initial, MoveDirection::Right, {},
        { .actors = { initial.players[0].id, initial.players[2].id } });
    // The shove would have drowned the Paladin as well, so it stays behind. The
    // Cleric hangs over the water from the start.
    CHECK(!after.playerPushedAlly);
    CHECK(after.state.movables[0].cell == cell(4, 2, 1));
    CHECK(after.state.players[0] == initial.players[0]);
    CHECK(after.state.players[1].cell == initial.players[1].cell);
    CHECK(after.state.players[1].drowned);
    CHECK(!rules::clericGravityProtection(puzzle, after.state)[1]);
}

void testKnightPushesClericBeyondEveryBoardEdge()
{
    TEST("Knight keeps pushing a protected Cleric beyond every board edge");
    for (const auto& [direction, turret] : {
             std::pair { MoveDirection::Up, 'n' },
             std::pair { MoveDirection::Down, 's' },
             std::pair { MoveDirection::Left, 'w' },
             std::pair { MoveDirection::Right, 'e' },
         }) {
        Puzzle::LayerRows layers { std::vector<std::string>(5, "....."),
            std::vector<std::string>(5, "     ") };
        const auto knightStart = rules::movementTarget(cell(2, 2, 1), direction);
        const auto clericStart = rules::movementTarget(knightStart, direction);
        layers[1][2][2] = turret;
        layers[1][knightStart.y][knightStart.x] = 'K';
        layers[1][clericStart.y][clericStart.x] = 'C';
        const auto puzzle = makePuzzle(layers, CharacterType::Cleric);
        auto state = rules::initialState(puzzle);
        const std::size_t knight = state.players[0].character == CharacterType::Knight ? 0 : 1;
        const std::size_t cleric = 1 - knight;
        const rules::StepScope scope { .actors = { state.players[knight].id } };
        for (int step = 1; step <= 16; ++step) {
            const auto after = rules::scopedStepWithEvents(puzzle, state, direction, {}, scope);
            CHECK(after.playerPushedAlly);
            CHECK(after.state.players[knight].cell == rules::movementTarget(knightStart, direction, step));
            CHECK(after.state.players[cleric].cell == rules::movementTarget(clericStart, direction, step));
            CHECK(!rules::anyPlayerDead(after.state));
            CHECK(after.turretShots.size() == 1);
            CHECK(rules::clericGravityProtection(puzzle, after.state)[knight]);
            CHECK(rules::clericGravityProtection(puzzle, after.state)[cleric]);
            auto restored = after.state;
            StateDelta::between(state, after.state).inverted().applyTo(restored);
            CHECK(restored == state);
            state = after.state;
        }
        CHECK(!puzzle.inBounds(state.players[knight].cell));
        CHECK(!puzzle.inBounds(state.players[cleric].cell));
        // A ray that misses the group must still terminate in the open air.
        const auto leaving = rules::scopedStep(puzzle, state,
            rules::rotateDirection(direction, 1), {}, scope);
        // The Knight does not step out of the protection that holds it up.
        CHECK(leaving == state);
    }
}

void testClericShoveStaysAtomicAndSharingRequiresAnAttack()
{
    TEST("Cleric shoves stay atomic and an idle group cannot float");
    for (const auto& layers : {
             Puzzle::LayerRows { { "....." }, { "e QC#" } },
             Puzzle::LayerRows { { "....." }, { "e QCR" } },
         }) {
        const auto blocked = makePuzzle(layers, CharacterType::Cleric);
        const auto initial = rules::initialState(blocked);
        const auto after = rules::scopedStepWithEvents(blocked, initial, MoveDirection::Right,
            {}, { .actors = { initial.players[0].id } });
        CHECK(!after.playerPushedAlly);
        CHECK(after.state == initial);
    }

    const auto puzzle = makePuzzle({ { "....    ", "........" },
        { "e KC    ", " ^      " } }, CharacterType::Cleric);
    auto state = rules::initialState(puzzle);
    state.movables.push_back({ .id = 1234, .type = TileType::Rock, .cell = cell(1, 1, 1) });
    for (int step = 0; step < 2; ++step) {
        state = rules::scopedStep(puzzle, state, MoveDirection::Right,
            {}, { .actors = { state.players[0].id } });
    }
    CHECK(state.players[0].cell == cell(4, 0, 1));
    CHECK(state.players[1].cell == cell(5, 0, 1));
    const auto shielded = state;
    state = rules::scopedStep(puzzle, state, std::nullopt, {}, { .actors = { 1234 } });
    CHECK(state.movables.back().cell == cell(1, 0, 1));
    CHECK(state.players[0].dead);
    CHECK(state.players[1].dead);
    auto restored = state;
    StateDelta::between(shielded, state).inverted().applyTo(restored);
    CHECK(restored == shielded);
}

void testOnePointOfPushPowerShovesOneHero()
{
    TEST("one point of push power shoves any one hero, and a second unit is too many");
    // Knight, Paladin, Thief, Witch and Bard are all one unit to a Paladin.
    for (const char ally : std::string("KQUHB")) {
        const auto puzzle = makePuzzle({ { "....." }, { std::string("Q") + ally + "   " } });
        const auto initial = rules::initialState(puzzle);
        const auto after = rules::scopedStepWithEvents(puzzle, initial, MoveDirection::Right,
            {}, { .actors = { initial.players[0].id } });
        CHECK(after.playerPushedAlly);
        CHECK(after.state.players[0].cell == cell(1, 0, 1));
        CHECK(after.state.players[1].cell == cell(2, 0, 1));
        CHECK(!rules::anyPlayerDead(after.state));
        auto restored = after.state;
        StateDelta::between(initial, after.state).inverted().applyTo(restored);
        CHECK(restored == initial);
    }

    // The hero is one unit, so anything else in the line is one too many,
    // whichever side of the hero it stands on.
    for (const std::string row : { "QKR  ", "QRK  ", "QKK  ", "QK#  " }) {
        const auto puzzle = makePuzzle({ { "....." }, { row } });
        const auto initial = rules::initialState(puzzle);
        const auto blocked = rules::scopedStepWithEvents(puzzle, initial, MoveDirection::Right,
            {}, { .actors = { initial.players[0].id } });
        CHECK(!blocked.playerPushedAlly);
        CHECK(blocked.state == initial);
    }

    // Heroes that walk the same way on one input are not shoving each other.
    const auto pair = makePuzzle({ { "....." }, { "QK   " } });
    const auto walked = rules::stepWithEvents(pair, rules::initialState(pair), MoveDirection::Right);
    CHECK(!walked.playerPushedAlly);
    CHECK(walked.state.players[0].cell == cell(1, 0, 1));
    CHECK(walked.state.players[1].cell == cell(2, 0, 1));

    // A shove into water is a valid move, as it is for a hero that walks in.
    const auto bank = makePuzzle({ { "..W.." }, { "QK   " } });
    const auto bankInitial = rules::initialState(bank);
    const auto drowned = rules::scopedStep(bank, bankInitial, MoveDirection::Right,
        {}, { .actors = { bankInitial.players[0].id } });
    CHECK(drowned.players[0].cell == cell(1, 0, 1));
    CHECK(!drowned.players[0].dead);
    CHECK(drowned.players[1].cell == cell(2, 0, 1));
    CHECK(drowned.players[1].dead);
    CHECK(drowned.players[1].drowned);
}

void testHeroesWithoutPushPowerShoveNobody()
{
    TEST("a Cleric or a Thief still cannot shove a hero");
    for (const auto character : { CharacterType::Cleric, CharacterType::Thief }) {
        const auto puzzle = makePuzzle({ { "....." }, { "CK   " } }, character);
        const auto initial = rules::initialState(puzzle);
        CHECK(initial.players[0].abilities(puzzle.character()).pushPower == 0);
        CHECK(initial.players[1].character == CharacterType::Knight);
        const auto blocked = rules::scopedStepWithEvents(puzzle, initial, MoveDirection::Right,
            {}, { .actors = { initial.players[0].id } });
        CHECK(!blocked.playerPushedAlly);
        CHECK(blocked.state == initial);
    }
}

void testPushLimitCountsHeroesInTheLine()
{
    TEST("the push limit counts heroes in a line like any other unit");
    // Two points of push power: a hero and a rock, in either order.
    for (const std::string row : { "QKR   ", "QRK   " }) {
        const auto puzzle = makePuzzle({ { "......" }, { row } });
        auto initial = rules::initialState(puzzle);
        initial.players[0].abilityGrants.pushPower = 1;
        CHECK(initial.players[0].abilities(puzzle.character()).pushPower == 2);
        const auto after = rules::scopedStepWithEvents(puzzle, initial, MoveDirection::Right,
            {}, { .actors = { initial.players[0].id } });
        CHECK(after.playerPushedAlly);
        CHECK(after.state.players[0].cell == cell(1, 0, 1));
        CHECK(after.state.players[1].cell == cell(row[1] == 'K' ? 2 : 3, 0, 1));
        CHECK(after.state.movables[0].cell == cell(row[1] == 'K' ? 3 : 2, 0, 1));
        auto restored = after.state;
        StateDelta::between(initial, after.state).inverted().applyTo(restored);
        CHECK(restored == initial);
    }
    const auto three = makePuzzle({ { "......" }, { "QKRR  " } });
    auto threeInitial = rules::initialState(three);
    threeInitial.players[0].abilityGrants.pushPower = 1;
    CHECK(rules::scopedStep(three, threeInitial, MoveDirection::Right,
        {}, { .actors = { threeInitial.players[0].id } }) == threeInitial);

    // The Knight's line has no limit, and stays all or nothing.
    const auto line = makePuzzle({ { "........" }, { "KQRUR   " } });
    const auto lineInitial = rules::initialState(line);
    const rules::StepScope knight { .actors = { lineInitial.players[0].id } };
    const auto pushed = rules::scopedStepWithEvents(line, lineInitial, MoveDirection::Right, {}, knight);
    CHECK(pushed.playerPushedAlly);
    CHECK(pushed.state.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.state.players[1].cell == cell(2, 0, 1));
    CHECK(pushed.state.movables[0].cell == cell(3, 0, 1));
    CHECK(pushed.state.players[2].cell == cell(4, 0, 1));
    CHECK(pushed.state.movables[1].cell == cell(5, 0, 1));
    CHECK(!rules::anyPlayerDead(pushed.state));
    auto restored = pushed.state;
    StateDelta::between(lineInitial, pushed.state).inverted().applyTo(restored);
    CHECK(restored == lineInitial);

    const auto walled = makePuzzle({ { "......" }, { "KQRUR#" } });
    const auto walledInitial = rules::initialState(walled);
    CHECK(rules::scopedStep(walled, walledInitial, MoveDirection::Right,
        {}, { .actors = { walledInitial.players[0].id } }) == walledInitial);
}

void testKnightShovesClericLineAcrossGapUnderOneAura()
{
    TEST("a Knight's line with a Cleric in it floats together while the aura is attacked");
    // The turret fires along the row. The Cleric, the Paladin ahead of it and
    // the Knight behind it share one aura where the shove leaves them.
    const auto puzzle = makePuzzle({ { "....   ..." }, { "e KCQ     " } }, CharacterType::Cleric);
    auto state = rules::initialState(puzzle);
    const rules::StepScope knight { .actors = { state.players[0].id } };
    CHECK(state.players[0].character == CharacterType::Knight);
    CHECK(state.players[2].character == CharacterType::Rogue);
    const auto initial = state;
    for (int step = 1; step <= 5; ++step) {
        const auto after = rules::scopedStepWithEvents(puzzle, state, MoveDirection::Right, {}, knight);
        CHECK(after.playerPushedAlly);
        CHECK(after.state.players[0].cell == cell(2 + step, 0, 1));
        CHECK(after.state.players[1].cell == cell(3 + step, 0, 1));
        CHECK(after.state.players[2].cell == cell(4 + step, 0, 1));
        CHECK(!rules::anyPlayerDead(after.state));
        state = after.state;
    }
    auto restored = state;
    StateDelta::between(initial, state).inverted().applyTo(restored);
    CHECK(restored == initial);

    // Without the attack nothing holds the Paladin up at the head of the line.
    auto noAttack = initial;
    noAttack.movables[0].dead = true;
    const auto unprotected = rules::scopedStep(puzzle, noAttack, MoveDirection::Right, {}, knight);
    CHECK(unprotected.players[0].cell == cell(3, 0, 1));
    CHECK(unprotected.players[1].cell == cell(4, 0, 0));
    CHECK(unprotected.players[1].dead);
    CHECK(unprotected.players[2].cell == cell(5, 0, 0));
    CHECK(unprotected.players[2].dead);
    CHECK(!unprotected.players[0].dead);
}

void testInitialState()
{
    TEST("initialState");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "CRI " },
    });
    const GameState state = rules::initialState(puzzle);

    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(!state.players[0].dead);
    CHECK(!state.players[0].sliding);
    CHECK(state.movables.size() == 2);
    CHECK(state.movables[0].type == TileType::Rock);
    CHECK(state.movables[0].cell == cell(1, 0, 1));
    CHECK(!state.movables[0].fallen);
    CHECK(!state.movables[0].sliding);
    CHECK(state.movables[1].type == TileType::Ice);
    CHECK(state.movables[1].cell == cell(2, 0, 1));

    // Movable cells become Air in the static puzzle.
    CHECK(puzzle.tileAt({ 1, 0, 1 }) == TileType::Air);
    CHECK(puzzle.tileAt({ 2, 0, 1 }) == TileType::Air);
    CHECK(!rules::hasPendingMotion(puzzle, state));
}

void testPressurePlateActivityTracksIntermediateFastSteps()
{
    TEST("pressurePlateActivityTracksIntermediateFastSteps");
    const Puzzle puzzle = makePuzzle({ { "....." }, { "CP   " } });
    const GameState before = rules::initialState(puzzle);
    const auto fast = rules::stepWithEvents(
        puzzle, before, MoveDirection::Right, { .playerMove = 2 });
    CHECK(fast.state.players[0].cell == cell(2, 0, 1));
    CHECK(!rules::isPressurePlateActive(puzzle, before, cell(1, 0, 1)));
    CHECK(!rules::isPressurePlateActive(puzzle, fast.state, cell(1, 0, 1)));
    CHECK(fast.pressurePlateActivityChanged);

    // Ordinary movement past the plate does not acquire a signal claim.
    const auto steady = rules::stepWithEvents(
        puzzle, fast.state, MoveDirection::Right, {});
    CHECK(steady.state.players[0].cell == cell(3, 0, 1));
    CHECK(!steady.pressurePlateActivityChanged);
}

void testButtonPulseLifetimeAndEligibility()
{
    TEST("buttonPulseLifetimeAndEligibility");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "........" }, { "Q R N  G" } },
        .gates = { { .cell = cell(7, 0, 1),
                     .pressurePlates = { cell(0, 0, 1) } } },
        .plates = {
            { cell(0, 0, 1), TileType::Button },
            { cell(2, 0, 1), TileType::Button },
            { cell(4, 0, 1), TileType::Button },
        },
    }, "button eligibility");
    const GameState before = rules::initialState(puzzle);
    CHECK(!rules::isPressurePlateActive(puzzle, before, cell(0, 0, 1)));
    CHECK(rules::step(puzzle, before) == before);
    const auto preview = rules::previewActivation(puzzle, before);
    CHECK(preview && preview->pulsedButtons ==
        std::vector<GridPosition3> { cell(0, 0, 1) });
    CHECK(preview && preview->pressurePlateActivityChanged);
    const auto pressed = rules::activate(puzzle, before);
    CHECK(pressed.has_value());
    if (!pressed) { return; }
    CHECK(preview && *pressed == preview->after);
    CHECK(pressed->activeButtons.empty());
    CHECK(!rules::isGateOpen(puzzle, *pressed, puzzle.gates()[0]));
    CHECK(!rules::isPressurePlateActive(puzzle, *pressed, cell(2, 0, 1)));
    CHECK(!rules::isPressurePlateActive(puzzle, *pressed, cell(4, 0, 1)));
    const GameState expired = rules::step(puzzle, *pressed);
    CHECK(expired.activeButtons.empty());
    CHECK(!rules::isGateOpen(puzzle, expired, puzzle.gates()[0]));
    CHECK(expired.players[0].cell == before.players[0].cell);
    GameState applied = before;
    const StateDelta delta = StateDelta::between(before, *pressed);
    delta.applyTo(applied);
    CHECK(applied == *pressed);
    delta.inverted().applyTo(applied);
    CHECK(applied == before);
    applied.players[0].dead = true;
    CHECK(!rules::activate(puzzle, applied));

    // A button's pulse has already finished before the next command, so
    // unrelated movement cannot use its gate during a later world step.
    const Puzzle crossing = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "QKG  " } },
        .gates = { { .cell = cell(2, 0, 1),
                     .pressurePlates = { cell(0, 0, 1) } } },
        .plates = { { cell(0, 0, 1), TileType::Button } },
    }, "pulse gate crossing");
    const auto open = rules::activate(crossing, rules::initialState(crossing));
    CHECK(open.has_value());
    if (!open) { return; }
    const rules::StepScope knight { .actors = { open->players[1].id } };
    const GameState fastAttempt = rules::scopedStep(
        crossing, *open, MoveDirection::Right, { .playerMove = 2 }, knight);
    CHECK(fastAttempt.players[1].cell == cell(1, 0, 1));
    CHECK(!fastAttempt.players[1].dead);
    CHECK(!rules::isGateOpen(crossing, fastAttempt, crossing.gates()[0]));
    const GameState attempt = rules::scopedStep(
        crossing, *open, MoveDirection::Right, {}, knight);
    CHECK(attempt.players[1].cell == cell(1, 0, 1));
    CHECK(!attempt.players[1].dead);
}

void testButtonsTriggerAllLinkedDevicesPerPress()
{
    TEST("buttonsTriggerAllLinkedDevicesPerPress");
    const std::vector<GridPosition3> links {
        cell(0, 0, 1), cell(0, 2, 1), cell(6, 0, 1)
    };
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "........", "........", "........" },
            { "Q R R R ", "  M-_   ", "K       " },
            { "        ", "        ", "        " },
            { "        ", "        ", "        " },
        },
        .rotators = { { .cell = cell(2, 0, 1), .pressurePlates = links } },
        .plates = {
            { cell(0, 0, 1), TileType::Button },
            { cell(0, 2, 1), TileType::Button },
            { cell(2, 0, 1), TileType::RotatorClockwise },
            { cell(6, 0, 1), TileType::PressurePlate },
            { cell(2, 1, 1), TileType::RailStopEastWest },
        },
        .minecarts = { { .cell = cell(2, 1, 1), .pressurePlates = links,
                         .initialDirection = 1 } },
    }, "mixed button and pressure links");
    const GameState before = rules::initialState(puzzle);
    CHECK(rules::step(puzzle, before) == before);
    const auto first = rules::activate(puzzle, before);
    CHECK(first.has_value());
    if (!first) { return; }
    CHECK(first->activeButtons.empty());
    CHECK(first->movables[0].quarterTurns == 1);
    CHECK(first->movables[1].cell == cell(4, 0, 1));
    CHECK(first->minecarts[0].cell == cell(4, 1, 1));
    const auto second = rules::activate(puzzle, *first);
    CHECK(second.has_value());
    if (!second) { return; }
    CHECK(second->movables[0].quarterTurns == 2);
    CHECK(second->minecarts[0].cell == cell(2, 1, 1));
    const GameState expired = rules::step(puzzle, *second);
    CHECK(expired.activeButtons.empty());
    CHECK(expired.movables[0].quarterTurns == 2);
    CHECK(expired.minecarts == second->minecarts);
    GameState incomplete = before;
    incomplete.players[1].cell = cell(1, 2, 1);
    const auto partial = rules::activate(puzzle, incomplete);
    CHECK(partial.has_value());
    CHECK(partial && partial->minecarts == before.minecarts);
    CHECK(partial && partial->movables[0].quarterTurns == 0);
}

void testButtonPlacementsShareActivationRules()
{
    TEST("buttonPlacementsShareActivationRules");
    for (const TileType button : { TileType::ButtonNorth, TileType::ButtonEast,
             TileType::ButtonSouth, TileType::ButtonWest }) {
        std::string row = "Q R G";
        row[1] = tileTypeToChar(button);
        const Puzzle puzzle = Puzzle::loadFromDefinition({
            .layers = { { "....." }, { row } },
            .gates = { { .cell = cell(4, 0, 1),
                         .pressurePlates = { cell(0, 0, 1) } } },
            .plates = { { cell(0, 0, 1), button }, { cell(2, 0, 1), button } },
        }, "directional button eligibility");
        const GameState before = rules::initialState(puzzle);
        CHECK(rules::activatableButtons(puzzle, before) ==
            std::vector<GridPosition3> { cell(0, 0, 1) });
        CHECK(!rules::isPressurePlateActive(puzzle, before, cell(0, 0, 1)));
        CHECK(!rules::isPressurePlateActive(puzzle, before, cell(2, 0, 1)));
        const auto pressed = rules::previewActivation(puzzle, before);
        CHECK(pressed.has_value());
        if (!pressed) continue;
        CHECK(!rules::isGateOpen(puzzle, pressed->after, puzzle.gates()[0]));
        CHECK(pressed->pulsedButtons == std::vector<GridPosition3> { cell(0, 0, 1) });
        CHECK(pressed->after.activeButtons.empty());
        GameState expired = rules::step(puzzle, pressed->after);
        CHECK(expired.activeButtons.empty());
        CHECK(!rules::isGateOpen(puzzle, expired, puzzle.gates()[0]));
        expired.players[0].cell = cell(1, 0, 1);
        CHECK(rules::activatableButtons(puzzle, expired) ==
            std::vector<GridPosition3> { cell(1, 0, 1) });
        const auto direct = rules::previewActivation(puzzle, expired);
        CHECK(direct && direct->pulsedButtons ==
            std::vector<GridPosition3> { cell(1, 0, 1) });
        CHECK(direct && direct->after.activeButtons.empty());
    }
}

void testLeversLatchAndToggleForEveryPlacement()
{
    TEST("leversLatchAndToggleForEveryPlacement");
    for (const TileType lever : { TileType::LeverNorth, TileType::LeverEast,
             TileType::LeverSouth, TileType::LeverWest }) {
        std::string row = "Q R G";
        row[1] = tileTypeToChar(lever);
        const Puzzle puzzle = Puzzle::loadFromDefinition({
            .layers = { { "....." }, { row } },
            .gates = { { .cell = cell(4, 0, 1),
                         .pressurePlates = { cell(0, 0, 1) } } },
            .plates = { { cell(0, 0, 1), lever }, { cell(2, 0, 1), lever } },
        }, "directional lever activation");
        const GameState before = rules::initialState(puzzle);
        CHECK(before.activeLevers.empty());
        CHECK(rules::step(puzzle, before) == before);
        CHECK(rules::activatableLevers(puzzle, before) ==
            std::vector<GridPosition3> { cell(0, 0, 1) });
        CHECK(!rules::isPressurePlateActive(puzzle, before, cell(2, 0, 1)));
        const auto on = rules::activate(puzzle, before);
        CHECK(on.has_value());
        if (!on) continue;
        CHECK(on->activeButtons.empty());
        CHECK(on->activeLevers == std::vector<GridPosition3> { cell(0, 0, 1) });
        CHECK(rules::isGateOpen(puzzle, *on, puzzle.gates()[0]));
        const GameState away = rules::step(puzzle, *on, MoveDirection::Right);
        CHECK(away.players[0].cell == cell(1, 0, 1));
        CHECK(away.activeLevers == on->activeLevers);
        CHECK(rules::isGateOpen(puzzle, away, puzzle.gates()[0]));
        CHECK(rules::step(puzzle, away) == away);
        const GameState returned = rules::step(puzzle, away, MoveDirection::Left);
        const auto off = rules::activate(puzzle, returned);
        CHECK(off.has_value());
        CHECK(off && off->activeLevers.empty());
        CHECK(off && !rules::isGateOpen(puzzle, *off, puzzle.gates()[0]));
        GameState dead = before;
        dead.players[0].dead = true;
        CHECK(rules::activatableLevers(puzzle, dead).empty());
        CHECK(!rules::activate(puzzle, dead));
        GameState applied = before;
        const auto delta = StateDelta::between(before, *on);
        CHECK(!delta.empty());
        delta.applyTo(applied);
        CHECK(applied == *on);
        delta.inverted().applyTo(applied);
        CHECK(applied == before);
    }
}

void testLeversAndButtonsDriveLinkedDevicesOnRisingEdges()
{
    TEST("leversAndButtonsDriveLinkedDevicesOnRisingEdges");
    const std::vector<GridPosition3> links {
        cell(0, 0, 1), cell(0, 2, 1), cell(6, 0, 1)
    };
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "........", "........", "........" },
            { "Q R R R ", "  M-_   ", "K       " },
            { "        ", "        ", "        " },
            { "        ", "        ", "        " },
        },
        .rotators = { { .cell = cell(2, 0, 1), .pressurePlates = links } },
        .plates = {
            { cell(0, 0, 1), TileType::LeverNorth },
            { cell(0, 2, 1), TileType::ButtonWest },
            { cell(2, 0, 1), TileType::RotatorClockwise },
            { cell(6, 0, 1), TileType::PressurePlate },
            { cell(2, 1, 1), TileType::RailStopEastWest },
        },
        .minecarts = { { .cell = cell(2, 1, 1), .pressurePlates = links,
                         .initialDirection = 1 } },
    }, "mixed lever button pressure links");
    const GameState before = rules::initialState(puzzle);
    const auto first = rules::activate(puzzle, before);
    CHECK(first.has_value());
    if (!first) return;
    CHECK(first->activeLevers.size() == 1);
    CHECK(first->activeButtons.empty());
    CHECK(first->movables[0].quarterTurns == 1);
    CHECK(first->minecarts[0].cell == cell(4, 1, 1));
    const auto off = rules::activate(puzzle, *first);
    CHECK(off.has_value());
    if (!off) return;
    CHECK(off->activeLevers.empty());
    CHECK(off->movables == first->movables);
    CHECK(off->minecarts == first->minecarts);
    const auto onAgain = rules::activate(puzzle, *off);
    CHECK(onAgain.has_value());
    if (!onAgain) return;
    CHECK(onAgain->movables[0].quarterTurns == 2);
    CHECK(onAgain->minecarts[0].cell == cell(2, 1, 1));
    const GameState settled = rules::step(puzzle, *onAgain);
    CHECK(settled.activeButtons.empty());
    CHECK(settled.activeLevers == onAgain->activeLevers);
    CHECK(settled.minecarts == onAgain->minecarts);
}

void testLeverActivationUsesStartingBoardAndCanonicalOrder()
{
    TEST("leverActivationUsesStartingBoardAndCanonicalOrder");
    Puzzle::LayerRows layers {
        { "...........", "...........", "...........", "...........", "..........." },
        { "  Q     K  ", "           ", "  1     2  ", "           ", "     G     " },
    };
    layers[1][2][0] = tileTypeToChar(TileType::LeverSouth);
    layers[1][2][10] = tileTypeToChar(TileType::LeverWest);
    layers[1][3][5] = tileTypeToChar(TileType::LeverNorth);
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = layers,
        .gates = { { .cell = cell(5, 4, 1),
                     .pressurePlates = { cell(2, 0, 1), cell(5, 3, 1) } } },
        .plates = {
            { cell(2, 0, 1), TileType::LeverNorth },
            { cell(8, 0, 1), TileType::LeverEast },
        },
    }, "simultaneous lever reflection");
    GameState before = rules::initialState(puzzle);
    before.activeLevers = { cell(8, 0, 1), cell(0, 2, 1), cell(5, 3, 1) };
    const auto preview = rules::previewActivation(puzzle, before);
    CHECK(preview.has_value());
    if (!preview) return;
    CHECK(preview->entities.size() == 2);
    CHECK(preview->after.players[0].cell == cell(0, 2, 1));
    CHECK(preview->after.players[1].cell == cell(10, 2, 1));
    // Both occupied sources flip; unoccupied latches retain their state.
    // Landing on another switch during reflection cannot toggle it yet.
    CHECK(preview->after.activeLevers == (std::vector<GridPosition3> {
        cell(2, 0, 1), cell(0, 2, 1), cell(5, 3, 1) }));
    CHECK(!rules::isPressurePlateActive(puzzle, preview->after, cell(10, 2, 1)));
    CHECK(rules::isGateOpen(puzzle, preview->after, puzzle.gates()[0]));
    std::ranges::reverse(before.players);
    std::ranges::reverse(before.activeLevers);
    const auto reversed = rules::previewActivation(puzzle, before);
    CHECK(reversed && reversed->after.activeLevers == preview->after.activeLevers);

    // Mirror-created copies also wait until the next Activate to flip the
    // destination's lever, whether that destination is currently on or off.
    Puzzle::LayerRows copyLayers {
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "  Q  ", "     ", "  2  " },
    };
    copyLayers[1][0][0] = tileTypeToChar(TileType::LeverEast);
    copyLayers[1][4][4] = tileTypeToChar(TileType::LeverWest);
    const Puzzle copies = Puzzle::loadFromDefinition({
        .layers = copyLayers,
        .plates = { { cell(2, 2, 1), TileType::LeverNorth } },
    }, "lever reflection copies");
    GameState original = rules::initialState(copies);
    original.activeLevers = { cell(4, 4, 1) };
    const auto duplicated = rules::previewActivation(copies, original);
    CHECK(duplicated.has_value());
    CHECK(duplicated && duplicated->after.players.size() == 2);
    CHECK(duplicated && duplicated->after.activeLevers ==
        (std::vector<GridPosition3> { cell(2, 2, 1), cell(4, 4, 1) }));
}

void testInvalidReflectionPreservesIndependentLeverAndButtonActivation()
{
    TEST("invalidReflectionPreservesIndependentLeverAndButtonActivation");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { ".....", ".....", ".....", ".....", "....." },
            { "Q   K", "     ", " #3  ", "     ", "  C G" },
        },
        .gates = { { .cell = cell(4, 4, 1),
                     .pressurePlates = { cell(0, 0, 1), cell(4, 0, 1) } } },
        .plates = { { cell(0, 0, 1), TileType::LeverSouth },
                    { cell(4, 0, 1), TileType::ButtonEast } },
    }, "lever invalid reflection fallback");
    const GameState before = rules::initialState(puzzle);
    CHECK(!rules::previewMirrorActivation(puzzle, before));
    const auto on = rules::previewActivation(puzzle, before);
    CHECK(on.has_value());
    if (!on) return;
    CHECK(on->entities.empty());
    CHECK(on->after.players == before.players);
    CHECK(on->after.activeLevers == std::vector<GridPosition3> { cell(0, 0, 1) });
    CHECK(on->pulsedButtons == std::vector<GridPosition3> { cell(4, 0, 1) });
    CHECK(on->after.activeButtons.empty());
    CHECK(!rules::isGateOpen(puzzle, on->after, puzzle.gates()[0]));
    const auto off = rules::previewActivation(puzzle, on->after);
    CHECK(off.has_value());
    CHECK(off && off->entities.empty());
    CHECK(off && off->after.players == before.players);
    CHECK(off && off->after.activeLevers.empty());
    CHECK(off && off->after.activeButtons == on->after.activeButtons);
    CHECK(off && off->pulsedButtons == on->pulsedButtons);
    CHECK(off && !rules::isGateOpen(puzzle, off->after, puzzle.gates()[0]));
}

void testActivateCombinesMultipleMirrorsAndButtonsFromStartingBoard()
{
    TEST("activateCombinesMultipleMirrorsAndButtonsFromStartingBoard");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "...........", "...........", "...........", "...........", "..........." },
            { "  Q     K  ", "           ", "b 1     2  ", "           ", "     G     " },
        },
        .gates = { { .cell = cell(5, 4, 1),
                     .pressurePlates = { cell(2, 0, 1), cell(8, 0, 1) } } },
        .plates = { { cell(2, 0, 1), TileType::Button },
                    { cell(8, 0, 1), TileType::Button } },
    }, "simultaneous Activate");
    const GameState before = rules::initialState(puzzle);
    const auto preview = rules::previewActivation(puzzle, before);
    CHECK(preview.has_value());
    if (!preview) { return; }
    CHECK(preview->entities.size() == 2);
    CHECK(preview->after.players[0].cell == cell(0, 2, 1));
    CHECK(preview->after.players[1].cell == cell(10, 2, 1));
    CHECK(preview->pulsedButtons ==
        (std::vector<GridPosition3> { cell(2, 0, 1), cell(8, 0, 1) }));
    CHECK(preview->after.activeButtons.empty());
    CHECK(!rules::isPressurePlateActive(puzzle, preview->after, cell(0, 2, 1)));
    CHECK(!rules::isGateOpen(puzzle, preview->after, puzzle.gates()[0]));
    GameState reordered = before;
    std::ranges::reverse(reordered.players);
    const auto reversed = rules::previewActivation(puzzle, reordered);
    CHECK(reversed.has_value());
    CHECK(reversed && reversed->after.activeButtons == preview->after.activeButtons);
    CHECK(reversed && reversed->pulsedButtons == preview->pulsedButtons);
    CHECK(reversed && reversed->after.players[0].cell == cell(10, 2, 1));
    CHECK(reversed && reversed->after.players[1].cell == cell(0, 2, 1));
}

void testEachAuthoredHeroKeepsItsOwnCharacterAbility()
{
    TEST("eachAuthoredHeroKeepsItsOwnCharacterAbility");
    const Puzzle puzzle = makePuzzle({
        { "......", "......" },
        { "QRR   ", "KRR   " },
    });
    const GameState state = rules::initialState(puzzle);
    CHECK(state.players.size() == 2);
    CHECK(state.players[0].character == CharacterType::Rogue);
    CHECK(state.players[1].character == CharacterType::Knight);

    const GameState rogueAttempt = rules::scopedStep(
        puzzle,
        state,
        MoveDirection::Right,
        {},
        { .actors = { state.players[0].id } });
    CHECK(rogueAttempt.players[0].cell == cell(0, 0, 1));

    const GameState knightMove = rules::scopedStep(
        puzzle,
        state,
        MoveDirection::Right,
        {},
        { .actors = { state.players[1].id } });
    CHECK(knightMove.players[1].cell == cell(1, 1, 1));
    CHECK(knightMove.movables[2].cell == cell(2, 1, 1));
    CHECK(knightMove.movables[3].cell == cell(3, 1, 1));
}

GameState walk(const Puzzle& puzzle, GameState state, std::initializer_list<MoveDirection> way)
{
    for (const MoveDirection direction : way) state = rules::step(puzzle, state, direction);
    return state;
}

void testWardrobeSwapsCharactersAndRemembersThePreviousOne()
{
    using enum MoveDirection;
    TEST("wardrobeSwapsCharactersAndRemembersThePreviousOne");
    const Puzzle puzzle = makePuzzle({
        { "...", "...", "..." },
        { "   ", "C9 ", "   " },
    }, CharacterType::Lorekeeper);
    const GameState initial = rules::initialState(puzzle);
    CHECK(initial.players.size() == 1);
    CHECK(initial.players[0].character == CharacterType::Lorekeeper);
    CHECK(initial.wardrobes == (std::vector<GameState::Wardrobe> {
        { .cell = cell(1, 1, 1), .character = CharacterType::Rogue },
    }));

    const GameState inside = walk(puzzle, initial, { Right });
    CHECK(inside.players[0].cell == cell(1, 1, 1));
    CHECK(inside.players[0].character == CharacterType::Lorekeeper);
    CHECK(inside.players[0].enteredWardrobe == Right);
    CHECK(inside.wardrobes == initial.wardrobes);
    const GameState changed = walk(puzzle, inside, { Right });
    CHECK(changed.players[0].cell == cell(2, 1, 1));
    CHECK(changed.players[0].character == CharacterType::Rogue);
    CHECK(!changed.players[0].enteredWardrobe);
    CHECK(changed.wardrobes[0].character == CharacterType::Lorekeeper);
    auto undone = changed;
    StateDelta::between(inside, changed).inverted().applyTo(undone);
    CHECK(undone == inside);

    const GameState restored = walk(puzzle, changed, { Left, Left });
    CHECK(restored.players[0].cell == initial.players[0].cell);
    CHECK(restored.players[0].character == CharacterType::Lorekeeper);
    CHECK(restored.wardrobes == initial.wardrobes);
}

void testWardrobeOnlyChangesAHeroThatGoesTheWholeWayThrough()
{
    using enum MoveDirection;
    // Which way each turn of the tile leads.
    for (uint8_t turns = 0; turns < 4; ++turns) {
        TEST("a wardrobe only changes a hero that goes the whole way through");
        Puzzle::Definition definition {
            .layers = { { "...", "...", "..." }, { "   ", "C9 ", "   " } },
            .character = CharacterType::Lorekeeper,
        };
        if (turns != 0) definition.tileRotations = { { cell(1, 1, 1), turns } };
        const Puzzle puzzle = Puzzle::loadFromDefinition(definition, "turned wardrobe");
        const bool vertical = turns % 2 != 0;
        CHECK(rules::leadsThroughWardrobe(puzzle, cell(1, 1, 1), Right) == !vertical);
        CHECK(rules::leadsThroughWardrobe(puzzle, cell(1, 1, 1), Up) == vertical);
        const GameState initial = rules::initialState(puzzle);
        const auto changes = [&](std::initializer_list<MoveDirection> way) {
            const GameState after = walk(puzzle, initial, way);
            CHECK(after.players[0].cell != cell(1, 1, 1));
            CHECK(!after.players[0].enteredWardrobe);
            const bool changed = after.players[0].character == CharacterType::Rogue;
            CHECK((after.wardrobes != initial.wardrobes) == changed);
            return changed;
        };
        CHECK(changes({ Right, Right }) == !vertical);
        CHECK(changes({ Up, Right, Down, Down }) == vertical);
        CHECK(changes({ Down, Right, Up, Up }) == vertical);
        // Back out where it came in, which only undoes the step in.
        CHECK(!changes(vertical ? std::initializer_list { Up, Right, Down, Up }
                                : std::initializer_list { Right, Left }));
        CHECK(changes({ Right, Left, Right, Right }) == !vertical);

        TEST("the sides of a wardrobe are closed to a hero on the way in and out");
        for (const MoveDirection way : { Up, Right, Down, Left }) {
            const bool open = (way == Up || way == Down) == vertical;
            GameState beside = initial;
            beside.players[0].cell = rules::movementTarget(cell(1, 1, 1), rules::rotateDirection(way, 2));
            CHECK((rules::step(puzzle, beside, way).players[0].cell == cell(1, 1, 1)) == open);
            GameState within = initial;
            within.players[0].cell = cell(1, 1, 1);
            CHECK((rules::step(puzzle, within, way).players[0].cell != cell(1, 1, 1)) == open);
        }
    }

    TEST("nothing takes a hero through the side of a wardrobe");
    const auto turned = [](std::vector<std::vector<std::string>> layers, GridPosition3 wardrobe,
                            CharacterType character = CharacterType::Rogue) {
        return Puzzle::loadFromDefinition({ .layers = std::move(layers), .character = character,
            .tileRotations = { { wardrobe, 1 } } }, "wardrobe side");
    };
    // Another hero, and an object that carries it.
    const Puzzle shoved = turned({ { "...." }, { "CK9 " } }, cell(2, 0, 1));
    CHECK(walk(shoved, rules::initialState(shoved), { Right }).players[1].cell == cell(1, 0, 1));
    const Puzzle ridden = turned({ { "...." }, { "CR  " }, { " C9 " }, { "    " } }, cell(2, 0, 2));
    const GameState unmoved = rules::initialState(ridden);
    CHECK(rules::scopedStep(ridden, unmoved, Right, {}, { .actors = { unmoved.players[0].id } }) == unmoved);
    // Its own slide.
    const Puzzle slippery = turned({ { "...." }, { "##I#" }, { "C  9" } }, cell(3, 0, 2));
    const GameState slid = walk(slippery, rules::initialState(slippery), { Right, Right });
    CHECK(slid.players[0].cell == cell(2, 0, 2));
    CHECK(!slid.players[0].sliding);

    TEST("objects and enemies go through the side of a wardrobe");
    for (const auto& row : { "CR9 ", "KN9 " }) {
        const Puzzle side = turned({ { "...." }, { row } }, cell(2, 0, 1));
        const GameState pushed = walk(side, rules::initialState(side), { Right });
        CHECK(pushed.players[0].cell == cell(1, 0, 1));
        CHECK((pushed.movables.empty() ? pushed.enemies[0].cell : pushed.movables[0].cell) == cell(2, 0, 1));
        // The hero cannot follow, so it goes no further.
        CHECK(walk(side, pushed, { Right }) == pushed);
    }

    TEST("a hero that waits in a wardrobe can still go on through it");
    const Puzzle narrow = makePuzzle({ { "....", "...." }, { "####", "C9R#" } }, CharacterType::Lorekeeper);
    const GameState waiting = walk(narrow, rules::initialState(narrow), { Right, Right, Up });
    CHECK(waiting.players[0].cell == cell(1, 1, 1));
    CHECK(waiting.players[0].enteredWardrobe == Right);
    CHECK(waiting.players[0].character == CharacterType::Lorekeeper);

    TEST("a hero that is carried through a wardrobe changes too");
    const Puzzle high = makePuzzle({ { "......" }, { "K     " }, { "Q9    " } });
    const GameState before = rules::initialState(high);
    const rules::StepScope knight { .actors = { before.players[0].id } };
    const auto once = rules::scopedStep(high, before, Right, {}, knight);
    CHECK(once.players[1].cell == cell(1, 0, 2));
    CHECK(once.players[1].enteredWardrobe == Right);
    CHECK(once.players[1].character == before.players[1].character);
    const auto twice = rules::scopedStep(high, once, Right, {}, knight);
    CHECK(twice.players[1].cell == cell(2, 0, 2));
    CHECK(twice.players[1].character == before.wardrobes[0].character);
    CHECK(twice.wardrobes[0].character == before.players[1].character);
}

void testLorekeeperUsesRogueMovementRules()
{
    TEST("lorekeeperUsesRogueMovementRules");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "CRR " },
    }, CharacterType::Lorekeeper);
    const GameState state = rules::initialState(puzzle);
    CHECK(state.players[0].character == CharacterType::Lorekeeper);
    CHECK(rules::step(puzzle, state, MoveDirection::Right) == state);
}

void testStepMovesPlayer()
{
    TEST("stepMovesPlayer");
    const Puzzle puzzle = makePuzzle({
        { "..." },
        { " C#" },
    });
    const GameState state = rules::initialState(puzzle);

    const GameState left = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(left.players[0].cell == cell(0, 0, 1));
    CHECK(!left.players[0].dead);

    // A wall blocks movement; beyond the puzzle edge is unsupported air, and a
    // hero does not walk to its death.
    CHECK(rules::step(puzzle, state, MoveDirection::Right) == state);
    CHECK(rules::step(puzzle, state, MoveDirection::Up) == state);

    // No input and nothing pending: nothing happens.
    CHECK(rules::step(puzzle, state) == state);
}

void testStepIsPure()
{
    TEST("stepIsPure");
    const Puzzle puzzle = makePuzzle({
        { "..." },
        { "CR " },
    });
    const GameState state = rules::initialState(puzzle);
    const GameState snapshot = state;

    const GameState moved = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(moved != state);
    CHECK(state == snapshot);
}

void testPushRock()
{
    TEST("pushRock");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "CR  " },
    });
    const GameState state = rules::initialState(puzzle);

    // Push resolves within one step: player and rock advance together.
    const GameState pushed = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    CHECK(!pushed.movables[0].fallen);
    // A rock on plain ground has no momentum: the world settles immediately.
    CHECK(!pushed.movables[0].sliding);
    CHECK(!rules::hasPendingMotion(puzzle, pushed));
}

void testPushedBlocksCarryTheirWholeStack()
{
    TEST("pushedBlocksCarryTheirWholeStack");
    for (const auto character : { CharacterType::Rogue, CharacterType::Knight }) {
        const Puzzle puzzle = makePuzzle({ { "....." }, { "CR   " },
            { " R   " }, { " C   " } }, character);
        for (const auto type : { TileType::Rock, TileType::RoundRock, TileType::Crystal,
                 TileType::SkippingCrystal, TileType::Ice, TileType::MagicMirrorNorthWest,
                 TileType::TurretNorth }) {
            auto before = rules::initialState(puzzle);
            before.movables[0].type = type;
            before.players[1].facing = MoveDirection::Up;
            const auto after = rules::scopedStep(puzzle, before, MoveDirection::Right, {},
                { .actors = { before.players[0].id } });
            CHECK(after.players[0].cell == cell(1, 0, 1));
            CHECK(after.movables[0].cell == cell(2, 0, 1));
            CHECK(after.movables[1].cell == cell(2, 0, 2));
            CHECK(after.players[1].cell == cell(2, 0, 3));
            CHECK(after.players[1].facing == MoveDirection::Up);
            CHECK(!after.players[1].dead);
            CHECK(!after.movables[0].fallen);
            CHECK(!after.movables[1].fallen);
        }
    }

    // A Knight moves adjacent stacks farthest first, making room for every rider.
    const Puzzle chain = makePuzzle({ { "....." }, { "CRR  " }, { " CC  " } },
        CharacterType::Knight);
    const auto before = rules::initialState(chain);
    const auto after = rules::scopedStep(chain, before, MoveDirection::Right, {},
        { .actors = { before.players[0].id } });
    CHECK(after.players[0].cell == cell(1, 0, 1));
    CHECK(after.movables[0].cell == cell(2, 0, 1));
    CHECK(after.movables[1].cell == cell(3, 0, 1));
    CHECK(after.players[1].cell == cell(2, 0, 2));
    CHECK(after.players[2].cell == cell(3, 0, 2));
    CHECK(!rules::anyPlayerDead(after));
}

void testWhatHasNoRoomOnAPushedBlockStaysBehind()
{
    TEST("whatHasNoRoomOnAPushedBlockStaysBehind");
    for (const auto character : { CharacterType::Rogue, CharacterType::Knight }) {
        // The low arch is over the first tile, so all of the stack stays, and
        // comes to stand on the hero that walks in under it.
        const auto push = [&](const Puzzle::LayerRows& layers) {
            const Puzzle puzzle = makePuzzle(layers, character);
            const auto before = rules::initialState(puzzle);
            return rules::scopedStep(puzzle, before, MoveDirection::Right, {},
                { .actors = { before.players[0].id } });
        };
        const auto low = push({ { "...." }, { "CR  " }, { " R# " }, { " I  " } });
        CHECK(low.players[0].cell == cell(1, 0, 1));
        CHECK(low.movables[0].cell == cell(2, 0, 1));
        // Two are too heavy for a Rogue.
        const bool crushed = character == CharacterType::Rogue;
        CHECK(low.players[0].dead == crushed);
        CHECK(low.movables[1].cell == cell(1, 0, crushed ? 1 : 2));
        CHECK(low.movables[2].cell == cell(1, 0, crushed ? 2 : 3));
        // Here only the top one has no room. It falls on the hero.
        const auto high = push({ { "...." }, { "CR  " }, { " R  " }, { " I# " } });
        CHECK(high.movables[1].cell == cell(2, 0, 2));
        CHECK(high.players[0].dead);
        CHECK(high.movables[2].cell == cell(1, 0, 1));
        const auto behindTree = push({ { "...." }, { "CR# " },
            { " R" + std::string(1, tileTypeToChar(TileType::Tree)) + " " } });
        CHECK(behindTree.players[0].cell == cell(0, 0, 1));
    }

    // What a hero carries stays behind the same way when they walk on, and falls.
    {
        const Puzzle puzzle = makePuzzle({ { "...." }, { "C   " }, { "R#  " } }, CharacterType::Knight);
        const auto after = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right);
        CHECK(after.players[0].cell == cell(1, 0, 1));
        CHECK(after.movables[0].cell == cell(0, 0, 1));
    }

    // A rider on an enabled lock plate anchors its supporting block too.
    const Puzzle locked = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "CR  " }, { " C  " } },
        .lockPlates = { { .cell = cell(1, 0, 2), .startEnabled = true } },
        .plates = { { .cell = cell(1, 0, 2), .tile = TileType::LockPlate } },
    }, "locked rock rider");
    const auto before = rules::initialState(locked);
    CHECK(rules::scopedStep(locked, before, MoveDirection::Right, {},
        { .actors = { before.players[0].id } }) == before);
}

void testRoundRockCarriesRiderOntoPadWithHeadroom()
{
    TEST("roundRockCarriesRiderOntoPadWithHeadroom");
    for (const auto character : { CharacterType::Rogue, CharacterType::Knight }) {
        const Puzzle clear = makePuzzle({ { "..WWW" }, { "C\\$  " },
            { " C   " }, { "     " } }, character);
        const auto before = rules::initialState(clear);
        const auto boarded = rules::scopedStep(clear, before, MoveDirection::Right, {},
            { .actors = { before.players[0].id } });
        CHECK(boarded.movables[0].cell == cell(2, 0, 1));
        CHECK(boarded.players[1].cell == cell(2, 0, 2));
        CHECK(!boarded.players[1].dead);

        const Puzzle low = makePuzzle({ { "..WWW" }, { "C\\$  " },
            { " C#  " } }, character);
        const auto lowBefore = rules::initialState(low);
        const auto stayed = rules::scopedStep(low, lowBefore, MoveDirection::Right, {},
            { .actors = { lowBefore.players[0].id } });
        CHECK(stayed.movables[0].cell == cell(2, 0, 1));
        CHECK(stayed.players[1].cell == cell(1, 0, 2));
    }
}

void testPushBlocked()
{
    TEST("pushBlocked");
    const Puzzle wallBehind = makePuzzle({
        { "..." },
        { "CR#" },
    });
    const GameState wallState = rules::initialState(wallBehind);
    CHECK(rules::step(wallBehind, wallState, MoveDirection::Right) == wallState);

    const Puzzle rockBehind = makePuzzle({
        { "...." },
        { "CRR " },
    });
    const GameState rockState = rules::initialState(rockBehind);
    CHECK(rules::step(rockBehind, rockState, MoveDirection::Right) == rockState);
}

void testLinkedObjectsRepeatSuccessfulMovesWhenAble()
{
    TEST("linkedObjectsRepeatSuccessfulMovesWhenAble");
    const Vec3 blue { 0.2f, 0.4f, 1.0f };
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "CR RR " } },
        .objectLinks = {
            { .cell = cell(1, 0, 1), .color = blue },
            { .cell = cell(3, 0, 1), .color = blue },
            { .cell = cell(4, 0, 1), .color = blue },
        },
    }, "linked objects");
    const GameState initial = rules::initialState(puzzle);

    // The two remote followers move tail-first, so adjacent group members can
    // vacate into one another's old cells. A scoped action still pulls linked
    // partners into its causal closure.
    const GameState moved = rules::scopedStep(
        puzzle,
        initial,
        MoveDirection::Right,
        {},
        { .actors = { initial.players[0].id } });
    CHECK(moved.players[0].cell == cell(1, 0, 1));
    CHECK(moved.movables[0].cell == cell(2, 0, 1));
    CHECK(moved.movables[1].cell == cell(4, 0, 1));
    CHECK(moved.movables[2].cell == cell(5, 0, 1));
}

void testBlockedAndDifferentlyColoredLinkedObjectsStayPut()
{
    TEST("blockedAndDifferentlyColoredLinkedObjectsStayPut");
    const Vec3 blue { 0.2f, 0.4f, 1.0f };
    const Vec3 orange { 1.0f, 0.72f, 0.12f };
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "......." }, { "CR R#R " } },
        .objectLinks = {
            { .cell = cell(1, 0, 1), .color = blue },
            { .cell = cell(3, 0, 1), .color = blue },
            { .cell = cell(5, 0, 1), .color = orange },
        },
    }, "blocked linked objects");

    const GameState moved = rules::step(
        puzzle, rules::initialState(puzzle), MoveDirection::Right);
    CHECK(moved.movables[0].cell == cell(2, 0, 1));
    CHECK(moved.movables[1].cell == cell(3, 0, 1));
    CHECK(moved.movables[2].cell == cell(5, 0, 1));
}

void testDruidCrystallizesLivingUnitsWithoutPushing()
{
    TEST("druidCrystallizesLivingUnitsWithoutPushing");
    const Puzzle enemies = makePuzzle({
        { "....." },
        { "RCN N" },
    }, CharacterType::Druid);
    const auto initial = rules::initialState(enemies);
    CHECK(initial.players[0].abilities(enemies.character()).pushPower == 0);
    CHECK(rules::step(enemies, initial, MoveDirection::Left) == initial);
    const auto transformed = rules::step(enemies, initial, MoveDirection::Right);
    auto facingRight = initial.players;
    facingRight[0].facing = MoveDirection::Right;
    CHECK(transformed.players == facingRight);
    CHECK(transformed.enemies.size() == 1);
    CHECK(transformed.enemies[0].id == initial.enemies[1].id);
    CHECK(transformed.movables.size() == 2);
    CHECK(transformed.movables[1].id == initial.enemies[0].id);
    CHECK(transformed.movables[1].type == TileType::Crystal);
    CHECK(transformed.movables[1].cell == cell(2, 0, 1));
    const auto revivedEnemy = rules::step(enemies, transformed, MoveDirection::Right);
    CHECK(revivedEnemy.players == facingRight);
    CHECK(revivedEnemy.movables == initial.movables);
    CHECK(revivedEnemy.enemies.size() == 2);
    CHECK(revivedEnemy.enemies.back() == initial.enemies[0]);

    const Puzzle heroes = makePuzzle({
        { "....." },
        { "QC Q " },
    }, CharacterType::Druid);
    auto heroesBefore = rules::initialState(heroes);
    const rules::StepScope scope { .actors = { heroesBefore.players[1].id } };
    const auto ordinary = rules::scopedStep(heroes, heroesBefore, MoveDirection::Left, {}, scope);
    CHECK(ordinary.players.size() == 2);
    CHECK(ordinary.movables[0].type == TileType::Crystal);
    heroesBefore.players[0].character = CharacterType::Ranger;
    const auto ranger = rules::scopedStep(heroes, heroesBefore, MoveDirection::Left, {}, scope);
    CHECK(ranger.players.size() == 2);
    auto facingLeft = heroesBefore.players[1];
    facingLeft.facing = MoveDirection::Left;
    CHECK(ranger.players[0] == facingLeft);
    CHECK(ranger.movables[0].type == TileType::SkippingCrystal);
    CHECK(ranger.movables[0].cell == cell(0, 0, 1));
    const auto revivedRanger = rules::scopedStep(heroes, ranger, MoveDirection::Left, {}, scope);
    CHECK(revivedRanger.movables.empty());
    CHECK(revivedRanger.players.back() == heroesBefore.players[0]);

    const Puzzle transported = makePuzzle({
        { ".....", "....." },
        { " C QQ", "     " },
    }, CharacterType::Druid);
    auto transportState = rules::initialState(transported);
    transportState.players[1].character = CharacterType::Ranger;
    transportState.players[1].quarterTurns = 3;
    transportState.players[1].abilityGrants.grant(CharacterAbility::Pull);
    const auto original = transportState.players[1];
    const rules::StepScope druid { .actors = { transportState.players[0].id } };
    const rules::StepScope paladin { .actors = { transportState.players[2].id } };
    transportState = rules::scopedStep(transported, transportState, MoveDirection::Right, {}, druid);
    auto round = rules::scopedStep(transported, transportState, MoveDirection::Right, {}, druid);
    CHECK(round.movables.size() == 1);
    round = rules::scopedStep(transported, round, MoveDirection::Down, {}, druid);
    round = rules::scopedStep(transported, round, MoveDirection::Left, {}, paladin);
    CHECK(round.movables[0].cell == cell(2, 0, 1));
    const auto movedRanger = rules::scopedStep(transported, round, MoveDirection::Up, {}, druid);
    auto expected = original;
    expected.cell = cell(2, 0, 1);
    CHECK(movedRanger.movables.empty());
    CHECK(movedRanger.players.back() == expected);

    const Puzzle natural = makePuzzle({
        { "..." },
        { "CR " },
    }, CharacterType::Druid);
    auto naturalCrystal = rules::initialState(natural);
    naturalCrystal.movables[0].type = TileType::Crystal;
    // A crystal that was always one becomes a tree, and a tree a crystal.
    const auto grown = rules::step(natural, naturalCrystal, MoveDirection::Right);
    CHECK(grown.players[0].cell == naturalCrystal.players[0].cell);
    CHECK(grown.movables[0].type == TileType::Tree);
    CHECK(grown.movables[0].cell == naturalCrystal.movables[0].cell);
    CHECK(rules::step(natural, grown, MoveDirection::Right).movables[0].type == TileType::Crystal);
}

void testRangerUsesSinglePushAndCanGainAbilities()
{
    TEST("rangerUsesSinglePushAndCanGainAbilities");
    const Puzzle puzzle = makePuzzle({
        { "......." },
        { "RCR R  " },
    }, CharacterType::Ranger);
    const GameState initial = rules::initialState(puzzle);
    CHECK(initial.players[0].character == CharacterType::Ranger);
    CHECK(initial.players[0].abilities(puzzle.character()) ==
        baseCharacterAbilities(CharacterType::Rogue));

    const GameState pushed = rules::step(puzzle, initial, MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(2, 0, 1));
    CHECK(pushed.movables[1].cell == cell(3, 0, 1));
    CHECK(rules::step(puzzle, pushed, MoveDirection::Right) == pushed);

    GameState boosted = pushed;
    boosted.players[0].abilityGrants.pushPower = 1;
    const GameState chain = rules::step(puzzle, boosted, MoveDirection::Right);
    CHECK(chain.players[0].cell == cell(3, 0, 1));
    CHECK(chain.movables[1].cell == cell(4, 0, 1));
    CHECK(chain.movables[2].cell == cell(5, 0, 1));

    GameState pulling = initial;
    pulling.players[0].abilityGrants.grant(CharacterAbility::Pull);
    const GameState pulled = rules::step(puzzle, pulling, MoveDirection::Right);
    CHECK(pulled.movables[0].cell == cell(1, 0, 1));
    CHECK(pulled.movables[1].cell == cell(3, 0, 1));

    const Puzzle fight = makePuzzle({ { "..." }, { "CN " } }, CharacterType::Ranger);
    GameState fighter = rules::initialState(fight);
    const auto attacked = rules::step(fight, fighter, MoveDirection::Right);
    CHECK(attacked.enemies[0].cell == cell(2, 0, 1));
    CHECK(attacked.players[0].dead);
    fighter.players[0].abilityGrants.grant(CharacterAbility::AttackImmunity);
    const auto immune = rules::step(fight, fighter, MoveDirection::Right);
    CHECK(immune.enemies[0].cell == cell(2, 0, 1));
    CHECK(!immune.players[0].dead);
}

void testKnightPushesAnUnlimitedMixedChain()
{
    TEST("knightPushesAnUnlimitedMixedChain");
    const Puzzle puzzle = makePuzzle({
        { "......" },
        { "CRnRN " },
    }, CharacterType::Knight);
    const GameState initial = rules::initialState(puzzle);
    CHECK(initial.players[0].abilities(puzzle.character()).pushPower ==
        std::numeric_limits<int>::max());

    const GameState pushed = rules::step(
        puzzle, initial, MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    CHECK(pushed.movables[1].cell == cell(3, 0, 1));
    CHECK(pushed.movables[1].type == TileType::TurretNorth);
    CHECK(pushed.movables[2].cell == cell(4, 0, 1));
    CHECK(pushed.enemies[0].cell == cell(5, 0, 1));
    CHECK(!pushed.players[0].dead);
}

void testHeroCarryCapacityAndCrushing()
{
    TEST("heroCarryCapacityAndCrushing");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", "....." },
        { "##C  ", "     ", "     " },
        { "CR  #", "  #  ", "  #  " },
        { "     ", "  R  ", "  C  " },
    }, CharacterType::Knight);
    const GameState initial = rules::initialState(puzzle);
    const rules::StepScope carrier { .actors = { initial.players[0].id } };
    const rules::StepScope lowerPusher { .actors = { initial.players[1].id } };
    const rules::StepScope upperPusher { .actors = { initial.players[2].id } };

    for (const CharacterType character : { CharacterType::Thief, CharacterType::Druid }) {
        GameState weak = initial;
        weak.players[0].character = character;
        const auto crushed = rules::scopedStep(puzzle, weak, MoveDirection::Right, {}, lowerPusher);
        CHECK(crushed.players[0].dead);
        CHECK(!crushed.players[0].drowned);
        CHECK(crushed.movables[0].cell == cell(2, 0, 1));
    }

    GameState ranger = initial;
    ranger.players[0].character = CharacterType::Ranger;
    const auto oneRock = rules::scopedStep(puzzle, ranger, MoveDirection::Right, {}, lowerPusher);
    CHECK(!oneRock.players[0].dead);
    CHECK(oneRock.movables[0].cell == cell(2, 0, 2));
    const auto carried = rules::scopedStep(puzzle, oneRock, MoveDirection::Right, {}, carrier);
    CHECK(carried.players[0].cell == cell(3, 0, 1));
    CHECK(carried.movables[0].cell == cell(3, 0, 2));
    const auto under = rules::scopedStep(puzzle, carried, MoveDirection::Right, {}, carrier);
    CHECK(under.players[0].cell == cell(4, 0, 1));
    CHECK(under.movables[0].cell == cell(3, 0, 1));

    const auto overloaded = rules::scopedStep(puzzle, oneRock, MoveDirection::Up, {}, upperPusher);
    CHECK(overloaded.players[0].dead);
    CHECK(overloaded.movables[0].cell == cell(2, 0, 1));
    CHECK(overloaded.movables[1].cell == cell(2, 0, 2));

    GameState boosted = oneRock;
    boosted.players[0].abilityGrants.pushPower = 1;
    boosted = rules::scopedStep(puzzle, boosted, MoveDirection::Up, {}, upperPusher);
    CHECK(!boosted.players[0].dead);
    CHECK(boosted.movables[1].cell == cell(2, 0, 3));

    auto knight = rules::scopedStep(puzzle, initial, MoveDirection::Right, {}, lowerPusher);
    knight = rules::scopedStep(puzzle, knight, MoveDirection::Up, {}, upperPusher);
    knight.enemies.push_back({ .cell = cell(2, 0, 4) });
    knight = rules::scopedStep(puzzle, knight, MoveDirection::Right, {}, carrier);
    CHECK(!knight.players[0].dead);
    CHECK(knight.players[0].cell == cell(3, 0, 1));
    CHECK(knight.movables[0].cell == cell(3, 0, 2));
    CHECK(knight.movables[1].cell == cell(3, 0, 3));
    CHECK(knight.enemies[0].cell == cell(3, 0, 4));
}

void testFallingUnitsCrushHeroesThroughTheirLoad()
{
    TEST("fallingUnitsCrushHeroesThroughTheirLoad");
    for (const char falling : std::string("RNC")) {
        const std::string ledge = falling == 'C' ? "  C  " : std::string(" C") + falling + "  ";
        const Puzzle puzzle = makePuzzle({
            { "....." }, { "   C " }, { "     " }, { " ##  " }, { ledge },
        }, CharacterType::Knight);

        for (const bool stacked : { false, true }) {
            GameState before = rules::initialState(puzzle);
            if (stacked) {
                before.movables.push_back({ .id = 99, .cell = cell(3, 0, 2) });
            } else {
                before.players[0].character = CharacterType::Ranger;
            }
            const rules::StepScope ledgeHero { .actors = { before.players[1].id } };
            const auto after = rules::scopedStep(puzzle, before, MoveDirection::Right, {}, ledgeHero);
            CHECK(after.players[0].dead);
            CHECK(!after.players[0].drowned);
            CHECK(!after.players[1].dead);
            const auto landed = cell(3, 0, stacked ? 2 : 1);
            if (falling == 'R') {
                CHECK(after.movables[0].cell == landed);
            } else if (falling == 'N') {
                CHECK(after.enemies[0].cell == landed);
            } else {
                CHECK(after.players[1].cell == landed);
            }
            if (stacked) {
                CHECK(after.movables.back().cell == cell(3, 0, 1));
            }
        }
    }
}

void testCarrierDeathDropsRiders()
{
    TEST("carrierDeathDropsRiders");
    {
        const Puzzle puzzle = makePuzzle({
            { ".....", "....." },
            { "e    ", "   C " },
            { "     ", "   R " },
            { "     ", "   R " },
        }, CharacterType::Knight);
        const auto initial = rules::initialState(puzzle);
        const auto result = rules::scopedStepWithEvents(
            puzzle, initial, MoveDirection::Up, {},
            { .actors = { initial.players[0].id } });
        CHECK(result.turretShots.size() == 1);
        CHECK(result.state.players[0].dead);
        CHECK(!result.state.players[0].drowned);
        CHECK(result.state.movables[1].cell == cell(3, 0, 1));
        CHECK(result.state.movables[2].cell == cell(3, 0, 2));
        CHECK(rules::step(puzzle, result.state) == result.state);
    }
    {
        const Puzzle puzzle = makePuzzle({
            { "...." },
            { "C N " },
            { "R   " },
        }, CharacterType::Knight);
        const auto state = rules::step(
            puzzle, rules::initialState(puzzle), MoveDirection::Right);
        CHECK(state.players[0].dead);
        CHECK(!state.players[0].drowned);
        CHECK(state.movables[0].cell == cell(1, 0, 1));
    }
    {
        const Puzzle puzzle = makePuzzle({
            { ".W." },
            { "C  " },
            { "R  " },
            { "R  " },
        }, CharacterType::Knight);
        auto initial = rules::initialState(puzzle);
        initial.players[0].sliding = MoveDirection::Right;
        const auto state = rules::step(puzzle, initial);
        CHECK(state.players[0].drowned);
        CHECK(state.movables[0].fallen);
        CHECK(state.movables[0].cell == cell(1, 0, 1));
        CHECK(!state.movables[1].fallen);
        CHECK(state.movables[1].cell == cell(1, 0, 1));
    }
}

void testUnitsFallOntoWhatSank()
{
    TEST("unitsFallOntoWhatSank");
    using enum MoveDirection;
    {
        // What a rock carries comes down onto it, a hero included, and on to
        // what fell before it.
        const Puzzle puzzle = makePuzzle({ { "..WW." }, { "CR   " }, { " R   " }, { " C   " } },
            CharacterType::Knight);
        const auto state = rules::step(puzzle, rules::initialState(puzzle), Right);
        CHECK(state.movables[0].fallen && state.movables[0].cell == cell(2, 0, 1));
        CHECK(!state.movables[1].fallen && state.movables[1].cell == cell(2, 0, 1));
        CHECK(!state.players[1].dead && state.players[1].cell == cell(2, 0, 2));
        // It lies on a floor there, and goes on into the next water.
        const auto next = rules::step(puzzle, state, Right);
        CHECK(next.movables[1].fallen && next.movables[1].cell == cell(3, 0, 1));
    }
    {
        // The same from a ledge: the second rock and the hero come down as far
        // as they would onto any other floor.
        const Puzzle puzzle = makePuzzle({ { "....W." }, { "....  " }, { "C RR  " } }, CharacterType::Knight);
        auto state = rules::initialState(puzzle);
        for (int step = 0; step < 2; ++step) state = rules::step(puzzle, state, Right);
        CHECK(state.movables[1].fallen && state.movables[1].cell == cell(4, 0, 1));
        CHECK(state.movables[0].cell == cell(3, 0, 2));
        state = rules::step(puzzle, state, Right);
        CHECK(!state.movables[0].fallen && state.movables[0].cell == cell(4, 0, 1));
        auto alone = state;
        alone.movables[0].dead = true;
        CHECK(rules::step(puzzle, alone, Right).players[0].cell == cell(4, 0, 1));
    }
    {
        // Force Push takes the lower rock from under the ice.
        const auto wet = makePuzzle({ { "..W.." }, { "CR   " }, { " I   " } });
        const auto sunk = rules::activate(wet, forcePushState(wet));
        CHECK(sunk && sunk->movables[0].fallen && sunk->movables[0].cell == cell(2, 0, 1));
        CHECK(sunk && !sunk->movables[1].fallen && sunk->movables[1].cell == cell(1, 0, 1));
    }
    {
        // A skipping stone sinks where it is stopped.
        const std::string stone(1, tileTypeToChar(TileType::SkippingCrystal));
        const Puzzle puzzle = makePuzzle({ { "..WWW" }, { "C" + stone + "  #" }, { " R   " } });
        auto state = rules::step(puzzle, rules::initialState(puzzle), Right);
        for (int step = 0; step < 6; ++step) state = rules::step(puzzle, state);
        const auto& skipped = state.movables[0].type == TileType::SkippingCrystal
            ? state.movables[0] : state.movables[1];
        const auto& rock = &skipped == &state.movables[0] ? state.movables[1] : state.movables[0];
        CHECK(skipped.fallen && skipped.cell == cell(3, 0, 1));
        CHECK(!rock.fallen && rock.cell == skipped.cell);
    }
}

void testUnitsFallWhenTheirSupportLeaves()
{
    TEST("unitsFallWhenTheirSupportLeaves");
    {
        // A magic mirror takes the crystals away from under a rock and a hero.
        const std::string mirror(1, tileTypeToChar(TileType::MagicMirrorSouthEast));
        const std::string crystal(1, tileTypeToChar(TileType::Crystal));
        const Puzzle puzzle = makePuzzle({
            { "....", "....", "...." },
            { mirror + "   ", "    ", crystal + "   " },
            { "    ", "    ", "R   " },
            { "    ", "    ", "C   " },
        }, CharacterType::Knight);
        const auto preview = rules::previewActivation(puzzle, rules::initialState(puzzle));
        CHECK(preview.has_value());
        if (preview) {
            const auto& after = preview->after;
            const auto unit = [&](TileType type) {
                return std::ranges::find(after.movables, type, &GameState::Movable::type);
            };
            CHECK(unit(TileType::Crystal)->cell == cell(2, 0, 1));
            CHECK(unit(TileType::Rock)->cell == cell(0, 2, 1));
            CHECK(after.players[0].cell == cell(0, 2, 2) && !after.players[0].dead);
        }
        // The floor that the crystal broke does not hold them either.
        const std::string crumbling(1, tileTypeToChar(TileType::CrumblingFloor));
        const Puzzle broken = makePuzzle({
            { "....", "....", crumbling + "..." },
            { mirror + "   ", "    ", crystal + "  C" },
            { "    ", "    ", "R   " },
        }, CharacterType::Knight);
        const auto fallen = rules::activate(broken, rules::initialState(broken));
        CHECK(fallen && std::ranges::count(fallen->movables, true, &GameState::Movable::dead) == 1);
    }
    {
        // An enemy that is pushed away carries nothing along.
        const Puzzle puzzle = makePuzzle({ { "...." }, { "CN  " }, { " R  " } }, CharacterType::Knight);
        const auto state = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right);
        CHECK(state.enemies[0].cell == cell(2, 0, 1));
        // The Knight took its place, and died of the attack.
        CHECK(state.players[0].dead && state.movables[0].cell == cell(1, 0, 1));
    }
    {
        // A Cleric keeps the Knight in the air over a gap. The crystal that a
        // Druid makes of the Knight falls, and the load of the Knight with it.
        const Puzzle puzzle = makePuzzle({ { "....", "...." }, { "....", ". .." },
            { "    ", "e C " }, { "    ", " R  " } }, CharacterType::Druid);
        auto before = startUnharmed(puzzle);
        before.players.push_back({ .id = 50, .cell = cell(1, 1, 2),
            .character = CharacterType::Knight, .controller = 50 });
        before.players.push_back({ .id = 51, .cell = cell(1, 0, 2),
            .character = CharacterType::Cleric, .controller = 51 });
        CHECK(rules::clericGravityProtection(puzzle, before)[1]);
        const auto after = rules::scopedStep(puzzle, before, MoveDirection::Left, {},
            { .actors = { before.players[0].id } });
        const auto at = [&](TileType type) {
            const auto unit = std::ranges::find(after.movables, type, &GameState::Movable::type);
            return unit == after.movables.end() ? cell(-1, -1, -1) : unit->cell;
        };
        CHECK(at(TileType::Crystal) == cell(1, 1, 1));
        CHECK(at(TileType::Rock) == cell(1, 1, 2));
    }
}

void testCarriedStackTurnsWithHero()
{
    TEST("carriedStackTurnsWithHero");
    std::vector<std::vector<std::string>> layers(7, std::vector<std::string>(5, "     "));
    layers[0] = std::vector<std::string>(5, ".....");
    layers[1][2] = "  C  ";
    layers[2][2] = "  R  ";
    layers[3][2] = "  1  ";
    layers[4][2] = "  n  ";
    layers[5][2] = "  N  ";
    layers[6][2] = "  C  ";
    const Puzzle puzzle = makePuzzle(layers, CharacterType::Knight);
    auto state = rules::initialState(puzzle);
    // The enemy strikes whoever stands on it.
    state.players[1].abilityGrants.grant(CharacterAbility::AttackImmunity);
    const rules::StepScope carrier { .actors = { state.players[0].id } };
    int turns = 3;
    for (const auto direction : { MoveDirection::Right, MoveDirection::Up,
             MoveDirection::Left, MoveDirection::Down }) {
        state = rules::scopedStep(puzzle, state, direction, {}, carrier);
        CHECK(rules::playerFacing(state.players[0]) == direction);
        CHECK(rules::playerFacing(state.players[1]) == direction);
        for (const auto& movable : state.movables) CHECK(movable.quarterTurns == turns);
        CHECK(state.enemies[0].quarterTurns == turns);
        CHECK(rules::turretDirection(state.movables[2]) == rules::rotateDirection(MoveDirection::Up, turns));
        turns = (turns + 3) % 4;
    }

    const Puzzle copies = makePuzzle({ { "....", "...." },
        { "C   ", "C#  " }, { "    ", "R   " } }, CharacterType::Knight);
    auto mirrored = rules::initialState(copies);
    mirrored.players[1].controller = mirrored.players[0].controller;
    const auto turned = rules::step(copies, mirrored, MoveDirection::Right);
    CHECK(turned.players[1].cell == mirrored.players[1].cell);
    CHECK(rules::playerFacing(turned.players[1]) == MoveDirection::Right);
    CHECK(turned.movables[0].quarterTurns == 3);
}

void testStationaryCarryTurnLeavesRiderOnWardrobe()
{
    TEST("stationaryCarryTurnLeavesRiderOnWardrobe");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", "....." },
        { "C    ", "     ", " #C#C" },
        { "     ", "     ", " N9  " },
    }, CharacterType::Knight);
    auto before = rules::initialState(puzzle);
    before.players[1].controller = before.players[0].controller;
    before.players[2].cell = cell(2, 2, 2);
    before.players[2].sliding = MoveDirection::Left;
    const rules::StepScope copies { .actors = { before.players[0].id, before.players[1].id } };

    const auto after = rules::scopedStep(puzzle, before, MoveDirection::Right, {}, copies);
    CHECK(after.players[0].cell == cell(1, 0, 1));
    CHECK(after.players[1].cell == before.players[1].cell);
    auto expectedRider = before.players[2];
    expectedRider.quarterTurns = 3;
    CHECK(after.players[2] == expectedRider);
    CHECK(after.wardrobes == before.wardrobes);
}

void testStationaryCarriedTurretSweepsOnlyOnTurn()
{
    TEST("stationaryCarriedTurretSweepsOnlyOnTurn");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", "....." },
        { "C    ", "     ", "# C# " },
        { "     ", "     ", "N n  " },
    }, CharacterType::Knight);
    auto before = rules::initialState(puzzle);
    before.players[1].controller = before.players[0].controller;

    const auto turned = rules::stepWithEvents(puzzle, before, MoveDirection::Right);
    CHECK(turned.state.players[1].cell == before.players[1].cell);
    CHECK(turned.state.movables[0].cell == before.movables[0].cell);
    CHECK(rules::turretDirection(turned.state.movables[0]) == MoveDirection::Left);
    CHECK(turned.state.enemies[0].dead);
    CHECK(turned.turretShots.size() == 1);

    before.players[1].quarterTurns = 3; // The implicit heading is already right.
    before.movables[0].quarterTurns = 3;
    const auto sameHeading = rules::stepWithEvents(puzzle, before, MoveDirection::Right);
    CHECK(sameHeading.state.players[0].cell == cell(1, 0, 1));
    auto expectedCarrier = before.players[1];
    expectedCarrier.facing = MoveDirection::Right;
    CHECK(sameHeading.state.players[1] == expectedCarrier);
    CHECK(sameHeading.state.movables[0] == before.movables[0]);
    CHECK(!sameHeading.state.enemies[0].dead);
    CHECK(sameHeading.turretShots.empty());
}

void testRotatorTurnsCarriedStack()
{
    TEST("rotatorTurnsCarriedStack");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "PC C " }, { "   R " }, { "   n " } },
        .rotators = { { .cell = cell(3, 0, 1), .pressurePlates = { cell(0, 0, 1) } } },
        .plates = { { .cell = cell(3, 0, 1), .tile = TileType::RotatorClockwise } },
        .character = CharacterType::Knight,
    }, "carried rotator");
    const auto before = rules::initialState(puzzle);
    const rules::StepScope opener { .actors = { before.players[0].id } };
    const auto after = rules::scopedStep(puzzle, before, MoveDirection::Left, {}, opener);
    CHECK(after.players[1].quarterTurns == 1);
    CHECK(after.movables[0].quarterTurns == 1);
    CHECK(rules::turretDirection(after.movables[1]) == MoveDirection::Right);
}

void testOpeningGateDropsRockOntoKnight()
{
    TEST("openingGateDropsRockOntoKnight");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "PC C " }, { "     " }, { "   G " }, { "   R " } },
        .gates = { { .cell = cell(3, 0, 3), .pressurePlates = { cell(0, 0, 1) } } },
        .character = CharacterType::Knight,
    }, "gate above knight");
    const auto before = rules::initialState(puzzle);
    const rules::StepScope opener { .actors = { before.players[0].id } };
    const auto after = rules::scopedStep(puzzle, before, MoveDirection::Left, {}, opener);
    CHECK(after.players[1].dead);
    CHECK(after.movables[0].cell == cell(3, 0, 1));
}

void testKnightChainPushIsAtomicWhenItsTailIsBlocked()
{
    TEST("knightChainPushIsAtomicWhenItsTailIsBlocked");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "CRRN#" },
    }, CharacterType::Knight);
    const GameState initial = rules::initialState(puzzle);

    CHECK(rules::step(puzzle, initial, MoveDirection::Right) == initial);
}

void testKnightCanPushAnEnemyButStillSuffersItsAttack()
{
    TEST("knightCanPushAnEnemyButStillSuffersItsAttack");
    const Puzzle puzzle = makePuzzle({
        { "..." },
        { "CN " },
    }, CharacterType::Knight);

    const GameState pushed = rules::step(
        puzzle, rules::initialState(puzzle), MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.enemies[0].cell == cell(2, 0, 1));
    CHECK(pushed.players[0].dead);
}

void testThiefCompulsivelyPullsTrailingMovables()
{
    TEST("thiefCompulsivelyPullsTrailingMovables");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "RU  " },
    });
    const GameState initial = rules::initialState(puzzle);
    CHECK(initial.players[0].character == CharacterType::Thief);

    const GameState pulled = rules::step(
        puzzle, initial, MoveDirection::Right);
    CHECK(pulled.players[0].cell == cell(2, 0, 1));
    CHECK(pulled.movables[0].cell == cell(1, 0, 1));

    rules::StepRates fastRates;
    fastRates.playerMove = 2;
    const GameState pulledTwice = rules::step(
        puzzle, initial, MoveDirection::Right, fastRates);
    CHECK(pulledTwice.players[0].cell == cell(3, 0, 1));
    CHECK(pulledTwice.movables[0].cell == cell(2, 0, 1));

    const Puzzle conveyor = makePuzzle({
        { "....." },
        { "C >  " },
    });
    GameState conveyorState = rules::initialState(conveyor);
    conveyorState.players[0].cell = cell(2, 0, 1);
    conveyorState.players[0].character = CharacterType::Thief;
    conveyorState.movables.push_back({
        .id = 99,
        .type = TileType::Rock,
        .cell = cell(1, 0, 1),
    });
    const GameState conveyorPulled = rules::step(conveyor, conveyorState);
    CHECK(conveyorPulled.players[0].cell == cell(3, 0, 1));
    CHECK(conveyorPulled.movables[0].cell == cell(2, 0, 1));

    const Puzzle cannotPush = makePuzzle({
        { "..." },
        { "UR " },
    });
    const GameState cannotPushInitial = rules::initialState(cannotPush);
    CHECK(cannotPushInitial.players[0].abilities(cannotPush.character()).pushPower == 0);
    CHECK(rules::step(
        cannotPush,
        cannotPushInitial,
        MoveDirection::Right) == cannotPushInitial);

    const Puzzle blocked = makePuzzle({
        { "..." },
        { "RU#" },
    });
    const GameState blockedInitial = rules::initialState(blocked);
    CHECK(rules::step(
        blocked, blockedInitial, MoveDirection::Right) == blockedInitial);

    const Puzzle enemy = makePuzzle({
        { "...." },
        { "NU  " },
    });
    const GameState enemyPulled = rules::step(
        enemy, rules::initialState(enemy), MoveDirection::Right);
    CHECK(enemyPulled.players[0].cell == cell(2, 0, 1));
    CHECK(enemyPulled.enemies[0].cell == cell(1, 0, 1));
    CHECK(enemyPulled.players[0].dead);
}

void testWitchCompulsivelySwapsWithVisibleMovables()
{
    TEST("witchCompulsivelySwapsWithVisibleMovables");
    const Puzzle puzzle = makePuzzle({
        { ".....", "....." },
        { "H  R ", "     " },
    });
    const GameState initial = rules::initialState(puzzle);
    CHECK(initial.players[0].character == CharacterType::Witch);

    const GameState swapped = rules::step(
        puzzle, initial, MoveDirection::Right);
    CHECK(swapped.players[0].cell == cell(3, 0, 1));
    CHECK(swapped.movables[0].cell == cell(0, 0, 1));
    CHECK(!swapped.players[0].sliding);
    CHECK(!swapped.movables[0].sliding);

    // The spell is one swap even when the configured walking rate is faster.
    rules::StepRates fastRates;
    fastRates.playerMove = 3;
    CHECK(rules::step(puzzle, initial, MoveDirection::Right, fastRates) ==
        swapped);

    // Without a target on the chosen ray, the witch walks normally.
    const GameState walked = rules::step(
        puzzle, initial, MoveDirection::Down);
    CHECK(walked.players[0].cell == cell(0, 1, 1));
}

void testWitchSwapUsesNearestTargetAndRequiresClearSight()
{
    TEST("witchSwapUsesNearestTargetAndRequiresClearSight");
    const Puzzle nearest = makePuzzle({
        { "......" },
        { "H R R " },
    });
    const GameState nearestInitial = rules::initialState(nearest);
    const GameState nearestSwap = rules::step(
        nearest, nearestInitial, MoveDirection::Right);
    CHECK(nearestSwap.players[0].cell == cell(2, 0, 1));
    CHECK(nearestSwap.movables[0].cell == cell(0, 0, 1));
    CHECK(nearestSwap.movables[1].cell == cell(4, 0, 1));

    const Puzzle wall = makePuzzle({
        { "....." },
        { "H# R " },
    });
    const GameState wallInitial = rules::initialState(wall);
    CHECK(rules::step(wall, wallInitial, MoveDirection::Right) ==
        wallInitial);

    const Puzzle enemy = makePuzzle({
        { "......" },
        { "H N R " },
    });
    const GameState enemyInitial = rules::initialState(enemy);
    const GameState enemySwap = rules::step(
        enemy, enemyInitial, MoveDirection::Right);
    CHECK(enemySwap.players[0].cell == cell(2, 0, 1));
    CHECK(enemySwap.enemies[0].cell == cell(0, 0, 1));
    CHECK(enemySwap.movables[0].cell == cell(4, 0, 1));
    CHECK(!enemySwap.players[0].dead);

    const Puzzle hero = makePuzzle({
        { "....." },
        { "HQ R " },
    });
    const GameState heroInitial = rules::initialState(hero);
    // The Paladin is the nearest unit, so it is the one that changes places.
    const GameState heroSwap = rules::scopedStep(
        hero,
        heroInitial,
        MoveDirection::Right,
        {},
        { .actors = { heroInitial.players[0].id } });
    CHECK(heroSwap.players[0].cell == cell(1, 0, 1));
    CHECK(heroSwap.players[1].cell == cell(0, 0, 1));
    CHECK(heroSwap.movables == heroInitial.movables);
}

void testBardMovesNearbyMovableUnitsInItsDirection()
{
    TEST("bardMovesNearbyMovableUnitsInItsDirection");
    const Puzzle puzzle = makePuzzle({
        { "......." },
        { "R .. . " },
        { ". BR R " },
        { "N      " },
    });
    const GameState initial = rules::initialState(puzzle);
    CHECK(initial.players[0].character == CharacterType::Bard);

    const GameState moved = rules::scopedStep(
        puzzle,
        initial,
        MoveDirection::Right,
        {},
        { .actors = { initial.players[0].id } });
    CHECK(moved.players[0].cell == cell(3, 0, 2));
    CHECK(moved.movables[0].cell == cell(1, 0, 1));
    CHECK(moved.movables[1].cell == cell(4, 0, 1)); // Off the edge, and down.
    CHECK(moved.movables[2].cell == cell(5, 0, 2)); // Three cells away.
    CHECK(moved.enemies[0].cell == cell(1, 0, 2)); // Down onto the first rock.
}

void testOnlyThePlayedBardSings()
{
    TEST("onlyThePlayedBardSings");
    // The bard rides the belt to the right, past a rock.
    const Puzzle belt = makePuzzle({ { ".....", "....." }, { "B   K", "R    " }, { "     ", "     " } });
    auto riding = rules::initialState(belt);
    riding.players[0].sliding = MoveDirection::Right;
    const auto bard = riding.players[0].controller;
    const auto knight = riding.players[1].controller;
    const auto slide = [&](std::optional<EntityId> singer) {
        return rules::scopedStep(belt, riding, std::nullopt, {}, {
            .actors = { riding.players[0].id }, .singer = singer });
    };
    for (const std::optional<EntityId> singer : { std::optional<EntityId> {}, std::optional { bard } }) {
        CHECK(slide(singer).players[0].cell == cell(1, 0, 1));
        CHECK(slide(singer).movables[0].cell == cell(1, 1, 1));
    }
    for (const EntityId singer : { knight, invalidEntityId }) {
        CHECK(slide(singer).players[0].cell == cell(1, 0, 1));
        CHECK(slide(singer).movables[0].cell == cell(0, 1, 1));
    }
}

void testBardAuraMovesAreIndependentAndPushNothing()
{
    TEST("bardAuraMovesAreIndependentAndPushNothing");
    const Puzzle pushes = makePuzzle({
        { "...." },
        { "BRR " },
    });
    const GameState pushInitial = rules::initialState(pushes);
    const GameState pushed = rules::scopedStep(
        pushes,
        pushInitial,
        MoveDirection::Right,
        {},
        { .actors = { pushInitial.players[0].id } });
    CHECK(pushed.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    CHECK(pushed.movables[1].cell == cell(3, 0, 1));

    // The third rock is out of reach, and the other two do not push it.
    const Puzzle row = makePuzzle({ { "....." }, { "BRRR " } });
    CHECK(rules::step(row, rules::initialState(row), MoveDirection::Right) == rules::initialState(row));

    const Puzzle partial = makePuzzle({
        { "....", "....", "...." },
        { " R# ", " B  ", " R  " },
    });
    const GameState partialInitial = rules::initialState(partial);
    const GameState partialMove = rules::scopedStep(
        partial,
        partialInitial,
        MoveDirection::Right,
        {},
        { .actors = { partialInitial.players[0].id } });
    CHECK(partialMove.players[0].cell == cell(2, 1, 1));
    CHECK(partialMove.movables[0].cell == cell(1, 0, 1));
    CHECK(partialMove.movables[1].cell == cell(2, 2, 1));

    const Puzzle blockedBard = makePuzzle({
        { "...", "..." },
        { " R ", " B#" },
    });
    const GameState blockedInitial = rules::initialState(blockedBard);
    CHECK(rules::scopedStep(
        blockedBard,
        blockedInitial,
        MoveDirection::Right,
        {},
        { .actors = { blockedInitial.players[0].id } }) == blockedInitial);
}

void testIceSlidesOneTilePerStep()
{
    TEST("iceSlidesOneTilePerStep");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "CI  #" },
    });
    GameState state = rules::initialState(puzzle);

    // Step 1: the push moves the ice one tile and gives it momentum.
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(1, 0, 1));
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].sliding == MoveDirection::Right);
    CHECK(rules::hasPendingMotion(puzzle, state));

    // Step 2: momentum carries it one more tile; the wall is next, so the
    // slide ends here.
    state = rules::step(puzzle, state);
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(!state.movables[0].sliding);
    CHECK(!rules::hasPendingMotion(puzzle, state));
}

void testPlayerMovesWhileIceSlides()
{
    TEST("playerMovesWhileIceSlides");
    const Puzzle puzzle = makePuzzle({
        { "......", "......" },
        { "CI   #", "      " },
    });
    GameState state = rules::initialState(puzzle);

    state = rules::step(puzzle, state, MoveDirection::Right); // push
    CHECK(state.players[0].cell == cell(1, 0, 1));
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].sliding == MoveDirection::Right);

    // While the ice keeps sliding, the player walks somewhere else in the
    // very same step.
    state = rules::step(puzzle, state, MoveDirection::Down);
    CHECK(state.players[0].cell == cell(1, 1, 1));
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(state.movables[0].sliding == MoveDirection::Right);

    state = rules::step(puzzle, state);
    CHECK(state.movables[0].cell == cell(4, 0, 1));
    CHECK(!state.movables[0].sliding); // wall ahead ends the slide
    CHECK(!rules::hasPendingMotion(puzzle, state));
}

void testPlayerMovesWhileConveyorCarriesRock()
{
    TEST("playerMovesWhileConveyorCarriesRock");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "C> R " },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(1, 0, 1); // place the rock on the belt
    CHECK(rules::hasPendingMotion(puzzle, state));

    // One step: the belt carries the rock while the player, on direct input,
    // walks into the cell the rock vacates.
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.players[0].cell == cell(1, 0, 1));
}

void testConveyorMovesRockEachStep()
{
    TEST("conveyorMovesRockEachStep");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "C>>R " },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(1, 0, 1);

    state = rules::step(puzzle, state);
    CHECK(state.movables[0].cell == cell(2, 0, 1)); // still on a belt
    CHECK(rules::hasPendingMotion(puzzle, state));

    state = rules::step(puzzle, state);
    CHECK(state.movables[0].cell == cell(3, 0, 1)); // carried off the belt
    CHECK(!rules::hasPendingMotion(puzzle, state));
    CHECK(state.players[0].cell == cell(0, 0, 1)); // player never moved
}

void testEnemyUsesConveyorsAndIceMomentum()
{
    TEST("enemyUsesConveyorsAndIceMomentum");
    const Puzzle conveyor = makePuzzle({
        { "...." },
        { "C>N " },
    });
    GameState conveyorState = rules::initialState(conveyor);
    conveyorState.enemies[0].cell = cell(1, 0, 1);
    CHECK(rules::hasPendingMotion(conveyor, conveyorState));
    conveyorState = rules::step(conveyor, conveyorState);
    CHECK(conveyorState.enemies[0].cell == cell(2, 0, 1));
    CHECK(!rules::hasPendingMotion(conveyor, conveyorState));

    const Puzzle ice = makePuzzle({
        { "...." },
        { "CN #" },
    });
    GameState iceState = rules::initialState(ice);
    iceState.enemies[0].sliding = MoveDirection::Right;
    CHECK(rules::hasPendingMotion(ice, iceState));
    iceState = rules::step(ice, iceState);
    CHECK(iceState.enemies[0].cell == cell(2, 0, 1));
    CHECK(!iceState.enemies[0].sliding);
    CHECK(!rules::hasPendingMotion(ice, iceState));
}

void testConveyorBlocked()
{
    TEST("conveyorBlocked");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { ">#RC" },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(0, 0, 1); // on the belt, wall ahead

    CHECK(rules::hasPendingMotion(puzzle, state)); // it keeps trying
    CHECK(rules::step(puzzle, state) == state);    // but nothing changes
}

void testConveyorRockBlockedByPlayer()
{
    TEST("conveyorRockBlockedByPlayer");
    const Puzzle puzzle = makePuzzle({
        { "..." },
        { ">CR" },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(0, 0, 1); // on the belt, player ahead

    CHECK(rules::step(puzzle, state) == state);
}

void testConveyorRockIntoWater()
{
    TEST("conveyorRockIntoWater");
    const Puzzle puzzle = makePuzzle({
        { "..W." },
        { "C> R" },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(1, 0, 1);

    state = rules::step(puzzle, state);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].fallen);
    CHECK(!state.movables[0].sliding);
    CHECK(!rules::isUnfilledWater(puzzle, state, cell(2, 0, 1)));
}

void testIceIntoWater()
{
    TEST("iceIntoWater");
    const Puzzle puzzle = makePuzzle({
        { "..W." },
        { "CI  " },
    });
    GameState state = rules::initialState(puzzle);

    // The push lands the ice on the water cell; it falls in and the fall
    // cancels its momentum.
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].fallen);
    CHECK(!state.movables[0].sliding);
    CHECK(!rules::hasPendingMotion(puzzle, state));
}

void testPlayerSlidesOnFallenIce()
{
    TEST("playerSlidesOnFallenIce");
    const Puzzle puzzle = makePuzzle({
        { "...W." },
        { "CI   " },
    });
    GameState state = rules::initialState(puzzle);

    state = rules::step(puzzle, state, MoveDirection::Right); // push; ice slides
    CHECK(state.movables[0].sliding == MoveDirection::Right);
    state = rules::step(puzzle, state); // ice reaches the water and falls in
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(state.movables[0].fallen);

    state = rules::step(puzzle, state, MoveDirection::Right); // player to x=2
    CHECK(state.players[0].cell == cell(2, 0, 1));

    // Stepping onto the ice-filled water gives the player slide momentum.
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 0, 1));
    CHECK(state.players[0].sliding == MoveDirection::Right);
    CHECK(rules::hasPendingMotion(puzzle, state));

    // Momentum carries the player off the ice, then ends on normal ground.
    state = rules::step(puzzle, state);
    CHECK(state.players[0].cell == cell(4, 0, 1));
    CHECK(!state.players[0].sliding);
    CHECK(!state.players[0].dead);
}

void testSlideMomentumOverridesInput()
{
    TEST("slideMomentumOverridesInput");
    const Puzzle puzzle = makePuzzle({
        { "...W..", "......" },
        { "CI    ", "      " },
    });
    GameState state = rules::initialState(puzzle);
    state = rules::step(puzzle, state, MoveDirection::Right); // push
    state = rules::step(puzzle, state);                       // ice falls into water
    state = rules::step(puzzle, state, MoveDirection::Right); // player to x=2
    state = rules::step(puzzle, state, MoveDirection::Right); // onto the ice floor
    CHECK(state.players[0].sliding == MoveDirection::Right);

    // Input cannot steer a sliding player: the slide continues instead.
    state = rules::step(puzzle, state, MoveDirection::Down);
    CHECK(state.players[0].cell == cell(4, 0, 1));
    CHECK(state.players[0].cell.y == 0);
}

void testPressurePlatesDoNotLockEnd()
{
    TEST("pressurePlatesDoNotLockEnd");
    const Puzzle puzzle = makePuzzle({
        { "..." },
        { "CPE" },
    });
    GameState state = rules::initialState(puzzle);
    CHECK(!rules::isAtUnlockedEnd(puzzle, state));
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(rules::isPressurePlateActive(puzzle, state, cell(1, 0, 1)));
    CHECK(!rules::isAtUnlockedEnd(puzzle, state));
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(!rules::isPressurePlateActive(puzzle, state, cell(1, 0, 1)));
    CHECK(rules::isAtUnlockedEnd(puzzle, state));
}

void testClosedGateIsAFloorAndOpeningDropsTheStackOnIt()
{
    TEST("closedGateIsAFloorAndOpeningDropsTheStackOnIt");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "....." },
            { "PC G " },
            { "   R " },
            { "   R " },
        },
        .gates = { Puzzle::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
    }, "gate bridge");
    const GameState state = rules::initialState(puzzle);
    CHECK(state.movables.size() == 2);
    CHECK(!rules::cellAllowsEntity(puzzle, state, cell(3, 0, 1)));

    const GameState opened = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(opened.players[0].cell == cell(0, 0, 1));
    CHECK(opened.movables[0].cell == cell(3, 0, 1));
    CHECK(opened.movables[1].cell == cell(3, 0, 2));
    CHECK(!opened.movables[0].fallen);

    // Leaving the plate closes the gate, which destroys the rock now inside
    // it. The rock above is left standing on the gate.
    const GameState released = rules::step(puzzle, opened, MoveDirection::Right);
    CHECK(released.players[0].cell == cell(1, 0, 1));
    CHECK(!rules::isGateOpen(puzzle, released, puzzle.gates().front()));
    CHECK(released.movables[0].dead);
    CHECK(released.movables[1].cell == cell(3, 0, 2));
    CHECK(!released.movables[1].dead);
}

void testHeroWalksOnClosedGateAndFallsThroughOpenOne()
{
    TEST("heroWalksOnClosedGateAndFallsThroughOpenOne");
    const auto makeGatePuzzle = [](const char* plateRow, bool rockOnPlate) {
        std::vector<Puzzle::Plate> plates;
        if (rockOnPlate) {
            plates.push_back({
                .cell = cell(0, 0, 1),
                .tile = TileType::PressurePlate,
            });
        }
        return Puzzle::loadFromDefinition({
            .layers = {
                { "...." },
                { plateRow },
                { " C  " },
            },
            .gates = { Puzzle::Gate {
                .cell = cell(2, 0, 1),
                .pressurePlates = { cell(0, 0, 1) },
            } },
            .plates = plates,
        }, "gate floor");
    };

    const Puzzle closed = makeGatePuzzle("P#G#", false);
    GameState state = rules::initialState(closed);
    state = rules::step(closed, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(2, 0, 2));
    state = rules::step(closed, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 0, 2));

    const Puzzle open = makeGatePuzzle("R#G#", true);
    const GameState start = rules::initialState(open);
    CHECK(rules::isGateOpen(open, start, open.gates().front()));
    const GameState fell = rules::step(open, start, MoveDirection::Right);
    CHECK(fell.players[0].cell == cell(2, 0, 1));
    CHECK(!fell.players[0].dead);
}

void testClosingGateDestroysWhateverIsInside()
{
    TEST("closingGateDestroysWhateverIsInside");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "......" },
            { "G  PQK" },
        },
        .gates = { Puzzle::Gate {
            .cell = cell(0, 0, 1),
            .pressurePlates = { cell(3, 0, 1) },
        } },
    }, "crushing gate");
    const GameState initial = rules::initialState(puzzle);
    CHECK(initial.players.size() == 2);
    // The rogue holds the plate; something stands in the open gate.
    const auto withOccupant = [&](const auto& place) {
        GameState state = initial;
        state.players[0].cell = cell(3, 0, 1);
        place(state);
        CHECK(rules::isGateOpen(puzzle, state, puzzle.gates().front()));
        return rules::scopedStep(
            puzzle,
            state,
            MoveDirection::Right,
            {},
            { .actors = { state.players[0].id } });
    };

    const GameState hero = withOccupant([](GameState& state) {
        state.players[1].cell = cell(0, 0, 1);
    });
    CHECK(hero.players[0].cell == cell(4, 0, 1));
    CHECK(hero.players[1].dead);
    CHECK(!hero.players[1].drowned);
    CHECK(hero.players[1].cell == cell(0, 0, 1));
    CHECK(!rules::isGateOpen(puzzle, hero, puzzle.gates().front()));
    CHECK(!rules::cellAllowsEntity(puzzle, hero, cell(0, 0, 1)));

    const GameState enemy = withOccupant([](GameState& state) {
        state.enemies.push_back({ .id = 100, .cell = cell(0, 0, 1) });
    });
    CHECK(enemy.enemies[0].dead);
    CHECK(!rules::isGateOpen(puzzle, enemy, puzzle.gates().front()));

    // No object can hold the gate open, however solid it is.
    for (const auto& definition : tileTypeDefinitions()) {
        const TileType type = definition.type;
        if (!tileTypeIsMovableObject(type)) continue;
        const GameState after = withOccupant([type](GameState& state) {
            state.movables.push_back({
                .id = 102,
                .type = type,
                .cell = cell(0, 0, 1),
            });
        });
        CHECK(after.players[0].cell == cell(4, 0, 1));
        CHECK(after.movables[0].dead);
        CHECK(after.movables[0].cell == cell(0, 0, 1));
        CHECK(!rules::isGateOpen(puzzle, after, puzzle.gates().front()));
    }
}

void testStartOpenGateInvertsAndClosesWhenPressed()
{
    TEST("startOpenGateInvertsAndClosesWhenPressed");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "....." },
            { "PC G " },
        },
        .gates = { Puzzle::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
            .startOpen = true,
        } },
    }, "start-open gate");
    GameState state = rules::initialState(puzzle);
    CHECK(rules::isGateOpen(puzzle, state, puzzle.gates().front()));
    CHECK(rules::cellAllowsEntity(puzzle, state, cell(3, 0, 1)));
    state.enemies.push_back({ .id = 100, .cell = cell(3, 0, 1) });

    const GameState pressed = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(pressed.players[0].cell == cell(0, 0, 1));
    CHECK(!rules::isGateOpen(puzzle, pressed, puzzle.gates().front()));
    CHECK(!rules::cellAllowsEntity(puzzle, pressed, cell(3, 0, 1)));
    CHECK(pressed.enemies[0].dead);

    const GameState released = rules::step(puzzle, pressed, MoveDirection::Right);
    CHECK(released.players[0].cell == cell(1, 0, 1));
    CHECK(rules::isGateOpen(puzzle, released, puzzle.gates().front()));

    // An unlinked start-open gate never closes.
    const Puzzle unlinked = Puzzle::loadFromDefinition({
        .layers = { { "..." }, { "C G" } },
        .gates = { Puzzle::Gate { .cell = cell(2, 0, 1), .startOpen = true } },
    }, "unlinked start-open gate");
    CHECK(rules::isGateOpen(
        unlinked, rules::initialState(unlinked), unlinked.gates().front()));
}

void testStartOpenGateDropsWhatRestsOnItWhenReleased()
{
    TEST("startOpenGateDropsWhatRestsOnItWhenReleased");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "......", "......" },
            { "Q#G#  ", "      " },
            { " K    ", "      " },
        },
        .gates = { Puzzle::Gate {
            .cell = cell(2, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
            .startOpen = true,
        } },
        .plates = { Puzzle::Plate {
            .cell = cell(0, 0, 1),
            .tile = TileType::PressurePlate,
        } },
    }, "start-open trapdoor");
    GameState state = rules::initialState(puzzle);
    CHECK(state.players.size() == 2);
    CHECK(state.players[1].character == CharacterType::Knight);
    // The rogue holds the plate, so the start-open gate is closed.
    CHECK(!rules::isGateOpen(puzzle, state, puzzle.gates().front()));

    // The knight walks out onto the closed gate.
    state = rules::scopedStep(
        puzzle, state, MoveDirection::Right, {},
        { .actors = { state.players[1].id } });
    CHECK(state.players[1].cell == cell(2, 0, 2));

    // The rogue leaves the plate; the gate opens beneath the knight.
    state = rules::scopedStep(
        puzzle, state, MoveDirection::Down, {},
        { .actors = { state.players[0].id } });
    CHECK(state.players[0].cell == cell(0, 1, 1));
    CHECK(rules::isGateOpen(puzzle, state, puzzle.gates().front()));
    CHECK(state.players[1].cell == cell(2, 0, 1));
    CHECK(!state.players[1].dead);
}

void testGateDropJoinsClosureWithoutTakingInput()
{
    TEST("gateDropJoinsClosureWithoutTakingInput");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "....." },
            { "PQ G#" },
            { "   K " },
        },
        .gates = { Puzzle::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
    }, "gate drop scope");
    const GameState state = rules::initialState(puzzle);
    CHECK(state.players.size() == 2);
    CHECK(state.players[1].character == CharacterType::Knight);
    CHECK(state.players[1].cell == cell(3, 0, 2));

    const GameState stepped = rules::scopedStep(
        puzzle,
        state,
        MoveDirection::Left,
        {},
        { .actors = { state.players[0].id } });
    CHECK(stepped.players[0].cell == cell(0, 0, 1));
    // The knight falls into the gate cell but does not walk on with the
    // rogue's input.
    CHECK(stepped.players[1].cell == cell(3, 0, 1));
    CHECK(!stepped.players[1].dead);
    CHECK(rules::isGateOpen(puzzle, stepped, puzzle.gates().front()));
}

void testClosedGateBlocksMovementAndLinkedPlateOpensIt()
{
    TEST("closedGateBlocksMovementAndLinkedPlateOpensIt");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "..." },
            { "PCG" },
        },
        .gates = { Puzzle::Gate {
            .cell = cell(2, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
            .color = { 0.25f, 0.7f, 1.0f },
        } },
    }, "gate movement");
    GameState state = rules::initialState(puzzle);
    CHECK(!rules::isGateOpen(puzzle, state, puzzle.gates().front()));
    CHECK(!rules::cellAllowsEntity(puzzle, state, cell(2, 0, 1)));
    const GameState blocked = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(blocked.players[0].cell == cell(1, 0, 1));

    state.movables.push_back({
        .id = 99,
        .type = TileType::Rock,
        .cell = cell(0, 0, 1),
    });
    CHECK(rules::isGateOpen(puzzle, state, puzzle.gates().front()));
    CHECK(rules::cellAllowsEntity(puzzle, state, cell(2, 0, 1)));
    const GameState passed = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(passed.players[0].cell == cell(2, 0, 1));
}

// Layer 1: plate at x=0, hero at x=2, rotator at x=4. A rock authored at x=5
// is moved onto the rotator in the state.
Puzzle makeRotatorPuzzle(char rotatorTile, char unitTile = 'R')
{
    std::string row = "P C ";
    row += rotatorTile;
    row += unitTile;
    return Puzzle::loadFromDefinition({
        .layers = {
            { "......." },
            { row },
        },
        .rotators = { Puzzle::Rotator {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
    }, "rotator puzzle");
}

void testRotatorTurnsOccupantOncePerPress()
{
    TEST("rotatorTurnsOccupantOncePerPress");
    const Puzzle puzzle = makeRotatorPuzzle(')');
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(4, 0, 1);
    CHECK(!rules::isRotatorEngaged(puzzle, state, puzzle.rotators().front()));

    state = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(1, 0, 1));
    CHECK(state.movables[0].quarterTurns == 0);

    // Stepping onto the linked plate turns the rock a quarter turn.
    state = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(rules::isRotatorEngaged(puzzle, state, puzzle.rotators().front()));
    CHECK(state.movables[0].quarterTurns == 1);
    CHECK(state.movables[0].cell == cell(4, 0, 1));
    CHECK(!rules::hasPendingMotion(puzzle, state));

    // Staying on the plate does not keep the rotator turning.
    state = rules::step(puzzle, state);
    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(!state.players[0].dead);
    CHECK(state.movables[0].quarterTurns == 1);

    // Stepping off and back on turns it again.
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.movables[0].quarterTurns == 1);
    state = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(state.movables[0].quarterTurns == 2);
    for (int press = 0; press < 2; ++press) {
        state = rules::step(puzzle, state, MoveDirection::Right);
        state = rules::step(puzzle, state, MoveDirection::Left);
    }
    CHECK(state.movables[0].quarterTurns == 0);
}

void testCounterClockwiseRotatorAndPressedStart()
{
    TEST("counterClockwiseRotatorAndPressedStart");
    const Puzzle puzzle = makeRotatorPuzzle('(');
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(4, 0, 1);
    state.players[0].cell = cell(1, 0, 1);
    state = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(state.movables[0].quarterTurns == 3);

    // A plate already pressed when a step begins does not fire the rotator.
    GameState pressed = rules::initialState(puzzle);
    pressed.movables[0].cell = cell(4, 0, 1);
    pressed.movables.push_back({
        .id = 99,
        .type = TileType::Rock,
        .cell = cell(0, 0, 1),
    });
    pressed = rules::step(puzzle, pressed, MoveDirection::Left);
    CHECK(pressed.players[0].cell == cell(1, 0, 1));
    CHECK(pressed.movables[0].quarterTurns == 0);

    // An unlinked rotator never turns anything.
    const Puzzle unlinked = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "PC )R" } },
        .rotators = { Puzzle::Rotator { .cell = cell(3, 0, 1) } },
    }, "unlinked rotator");
    GameState idle = rules::initialState(unlinked);
    idle.movables[0].cell = cell(3, 0, 1);
    idle = rules::step(unlinked, idle, MoveDirection::Left);
    CHECK(idle.players[0].cell == cell(0, 0, 1));
    CHECK(idle.movables[0].quarterTurns == 0);
}

void testRotatedTurretReaimsAndFires()
{
    TEST("rotatedTurretReaimsAndFires");
    // Clockwise: a north-facing turret turns east and shoots the enemy that
    // was already standing in that line.
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "........" },
            { "P C )n N" },
        },
        .rotators = { Puzzle::Rotator {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
    }, "turret rotator");
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(4, 0, 1);
    state.players[0].cell = cell(1, 0, 1);
    CHECK(rules::turretDirection(state.movables[0]) == MoveDirection::Up);
    const rules::StepResult result =
        rules::stepWithEvents(puzzle, state, MoveDirection::Left);
    CHECK(result.state.movables[0].quarterTurns == 1);
    CHECK(rules::turretDirection(result.state.movables[0]) ==
        MoveDirection::Right);
    CHECK(result.state.enemies[0].dead);
    CHECK(!result.state.players[0].dead);
    CHECK(result.turretShots.size() == 1);
    CHECK(result.turretShots.front().direction == MoveDirection::Right);
    CHECK(result.turretShots.front().targetCell == cell(7, 0, 1));

    // Counter-clockwise: the turret turns west, towards the hero who just
    // pressed the plate.
    const Puzzle westward = Puzzle::loadFromDefinition({
        .layers = {
            { "......" },
            { "P C (n" },
        },
        .rotators = { Puzzle::Rotator {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
    }, "turret rotator west");
    GameState west = rules::initialState(westward);
    west.movables[0].cell = cell(4, 0, 1);
    west.players[0].cell = cell(1, 0, 1);
    west = rules::step(westward, west, MoveDirection::Left);
    CHECK(rules::turretDirection(west.movables[0]) == MoveDirection::Left);
    CHECK(west.players[0].dead);
}

void testRotatorTurnsHeroesAndEnemiesOutsideTheScope()
{
    TEST("rotatorTurnsHeroesAndEnemiesOutsideTheScope");
    // The hero pushes a rock onto the plate; a second hero standing on the
    // rotator is outside the step's scope but is still turned, because the
    // action writes it.
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "......" },
            { "PRC ) " },
        },
        .rotators = { Puzzle::Rotator {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
    }, "hero rotator");
    GameState state = rules::initialState(puzzle);
    GameState::Player bystander;
    bystander.id = 99;
    bystander.controller = 99;
    bystander.character = CharacterType::Rogue;
    bystander.cell = cell(4, 0, 1);
    state.players.push_back(bystander);
    const rules::StepScope scope { .actors = { state.players[0].id } };
    const GameState after = rules::scopedStep(
        puzzle, state, MoveDirection::Left, {}, scope);
    CHECK(after.movables[0].cell == cell(0, 0, 1));
    CHECK(after.players[0].cell == cell(1, 0, 1));
    CHECK(after.players[1].cell == cell(4, 0, 1));
    CHECK(after.players[1].quarterTurns == 1);
    CHECK(after.players[0].quarterTurns == 0);

    GameState enemyState = rules::initialState(puzzle);
    enemyState.enemies.push_back({ .id = 77, .cell = cell(4, 0, 1) });
    const GameState enemyAfter =
        rules::step(puzzle, enemyState, MoveDirection::Left);
    CHECK(enemyAfter.enemies[0].quarterTurns == 1);
    CHECK(!enemyAfter.enemies[0].dead);
}

void testRotationHelpers()
{
    TEST("rotationHelpers");
    CHECK(rules::rotateDirection(MoveDirection::Up, 1) == MoveDirection::Right);
    CHECK(rules::rotateDirection(MoveDirection::Right, 1) == MoveDirection::Down);
    CHECK(rules::rotateDirection(MoveDirection::Down, 1) == MoveDirection::Left);
    CHECK(rules::rotateDirection(MoveDirection::Left, 1) == MoveDirection::Up);
    CHECK(rules::rotateDirection(MoveDirection::Up, -1) == MoveDirection::Left);
    CHECK(rules::rotateDirection(MoveDirection::Up, 6) == MoveDirection::Down);
    CHECK(rules::addQuarterTurns(0, -1) == 3);
    CHECK(rules::addQuarterTurns(3, 1) == 0);
    CHECK(rules::addQuarterTurns(1, 6) == 3);
    GameState::Movable rock { .type = TileType::Rock, .quarterTurns = 2 };
    CHECK(!rules::turretDirection(rock));
    GameState::Movable turret { .type = TileType::TurretWest, .quarterTurns = 3 };
    CHECK(rules::turretDirection(turret) == MoveDirection::Down);
}

void testUnitsAuthoredOnPlatesUseThem()
{
    TEST("unitsAuthoredOnPlatesUseThem");
    // A rock authored standing on a rotator is turned as soon as the linked
    // plate is pressed.
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "......" },
            { "P C R " },
        },
        .rotators = { Puzzle::Rotator {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
        .plates = { Puzzle::Plate {
            .cell = cell(4, 0, 1),
            .tile = TileType::RotatorClockwise,
        } },
    }, "rock on rotator");
    CHECK(puzzle.tileAt({ 4, 0, 1 }) == TileType::RotatorClockwise);
    GameState state = rules::initialState(puzzle);
    CHECK(state.movables[0].cell == cell(4, 0, 1));
    state = rules::step(puzzle, state, MoveDirection::Left);
    state = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(state.movables[0].quarterTurns == 1);

    // A hero authored on an End has already finished; a rock authored on a
    // pressure plate holds its gate open from the first frame.
    const Puzzle startsDone = Puzzle::loadFromDefinition({
        .layers = {
            { "...." },
            { "Q RG" },
        },
        .gates = { Puzzle::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(2, 0, 1) },
        } },
        .plates = {
            Puzzle::Plate { .cell = cell(0, 0, 1), .tile = TileType::End },
            Puzzle::Plate {
                .cell = cell(2, 0, 1),
                .tile = TileType::PressurePlate,
            },
        },
    }, "units on end and plate");
    CHECK(startsDone.ends().size() == 1);
    CHECK(startsDone.pressurePlates().size() == 1);
    const GameState opening = rules::initialState(startsDone);
    CHECK(rules::isAtUnlockedEnd(startsDone, opening));
    CHECK(rules::isGateOpen(startsDone, opening, startsDone.gates().front()));
}

void testEndsTravelOnTheirAuthoredMovableSupports()
{
    TEST("an End above a pushed rock travels with it while an End underneath stays fixed");
    constexpr GridPosition3 floorEnd { 1, 0, 1 }, carriedEnd { 1, 0, 2 };
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "CR   " }, { " C   " } },
        .plates = { { floorEnd, TileType::End }, { carriedEnd, TileType::End } },
    }, "Ends on and under a rock");
    const auto before = rules::initialState(puzzle);
    CHECK(!rules::endSupportMovableIndex(puzzle, floorEnd));
    CHECK(rules::endSupportMovableIndex(puzzle, carriedEnd) == 0);
    CHECK(rules::endCell(puzzle, before, carriedEnd) == carriedEnd);
    CHECK(!rules::endCell(puzzle, before, cell(0, 0, 1)));
    CHECK(!rules::isAtUnlockedEnd(puzzle, before));
    const auto pushed = rules::scopedStep(puzzle, before, MoveDirection::Right, {},
        { .actors = { before.players[0].id } });
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    CHECK(pushed.players[0].cell == floorEnd);
    CHECK(pushed.players[1].cell == cell(2, 0, 2));
    CHECK(rules::endCell(puzzle, pushed, floorEnd) == floorEnd);
    CHECK(rules::endCell(puzzle, pushed, carriedEnd) == cell(2, 0, 2));
    CHECK(puzzle.isEnd(carriedEnd) && !puzzle.isEnd(cell(2, 0, 2)));
    CHECK(rules::isAtUnlockedEnd(puzzle, pushed));
    const auto delta = StateDelta::between(before, pushed);
    auto restored = pushed;
    delta.inverted().applyTo(restored);
    CHECK(restored == before);
    CHECK(rules::endCell(puzzle, restored, carriedEnd) == carriedEnd);
    CHECK(!rules::isAtUnlockedEnd(puzzle, restored));
    delta.applyTo(restored);
    CHECK(rules::isAtUnlockedEnd(puzzle, restored));

    TEST("a missing or destroyed End support cannot remove a completion requirement");
    for (const bool missing : { false, true }) {
        auto lost = pushed;
        if (missing) lost.movables.clear();
        else lost.movables[0].dead = true;
        CHECK(!rules::endCell(puzzle, lost, carriedEnd));
        CHECK(!rules::isAtUnlockedEnd(puzzle, lost));
        // Neither the old authored position nor the last carried position
        // can satisfy an End whose original support no longer exists.
        lost.players[1].cell = carriedEnd;
        CHECK(!rules::isAtUnlockedEnd(puzzle, lost));
    }

    TEST("an End on a rock that sinks is where a hero stands on that rock");
    const auto shore = makePuzzle({ { "..W." }, { "CR  " }, { " E  " } });
    CHECK(rules::endSupportMovableIndex(shore, carriedEnd) == 0);
    auto sunk = rules::step(shore, rules::initialState(shore), MoveDirection::Right);
    CHECK(sunk.movables[0].fallen);
    CHECK(rules::endCell(shore, sunk, carriedEnd) == cell(2, 0, 1));
    sunk = rules::step(shore, sunk, MoveDirection::Right);
    CHECK(rules::isAtUnlockedEnd(shore, sunk));

    TEST("an End never attaches to a rock that moves underneath it later");
    const auto fixed = makePuzzle({ { "......" }, { "CR    " }, { "   E  " } });
    auto moved = rules::initialState(fixed);
    for (int step = 0; step < 3; ++step) {
        moved = rules::step(fixed, moved, MoveDirection::Right);
        CHECK(rules::endCell(fixed, moved, cell(3, 0, 2)) == cell(3, 0, 2));
    }
    CHECK(moved.movables[0].cell == cell(4, 0, 1));
    CHECK(!rules::endSupportMovableIndex(fixed, cell(3, 0, 2)));

    TEST("the carried End follows a rock down to its pushed landing height");
    const auto drop = makePuzzle({ { "....." }, { "..   " },
        { "CR   " }, { " E   " } });
    const auto landed = rules::step(drop, rules::initialState(drop), MoveDirection::Right);
    CHECK(landed.movables[0].cell == cell(2, 0, 1));
    CHECK(rules::endCell(drop, landed, cell(1, 0, 3)) == cell(2, 0, 2));
}

void testPistonCarriesAnEndOnItsPushedRock()
{
    TEST("a piston moves a rock's attached End without adding independent state");
    Puzzle::Definition definition;
    definition.layers = { std::vector<std::string>(3, "......."),
        std::vector<std::string>(3, "       "),
        std::vector<std::string>(3, "       ") };
    definition.layers[1][0][0] = 'C';
    definition.layers[1][1][0] = 'P';
    definition.layers[1][1][2] = tileTypeToChar(TileType::PistonEast);
    definition.layers[1][1][3] = 'R';
    definition.layers[2][1][3] = 'E';
    definition.pistons.push_back({ .cell = cell(2, 1, 1),
        .pressurePlates = { cell(0, 1, 1) } });
    const auto puzzle = Puzzle::loadFromDefinition(definition, "piston carries End");
    const auto before = rules::initialState(puzzle);
    const auto pushed = rules::step(puzzle, before, MoveDirection::Down);
    CHECK(pushed.pistons[0].extended);
    CHECK(pushed.movables[0].cell == cell(4, 1, 1));
    CHECK(rules::endCell(puzzle, pushed, cell(3, 1, 2)) == cell(4, 1, 2));
    auto restored = pushed;
    StateDelta::between(before, pushed).inverted().applyTo(restored);
    CHECK(restored == before);
    CHECK(rules::endCell(puzzle, restored, cell(3, 1, 2)) == cell(3, 1, 2));
}

void testMirrorsPushAndReflectFromTheirCurrentCell()
{
    TEST("mirrorsPushAndReflectFromTheirCurrentCell");
    for (const TileType type : { TileType::MagicMirrorNorthWest,
             TileType::MagicMirrorNorthEast, TileType::MagicMirrorSouthWest,
             TileType::MagicMirrorSouthEast }) {
        std::string row = "C";
        row += tileTypeToChar(type);
        row += "  #";
        const Puzzle puzzle = Puzzle::loadFromLayers(
            { { "....." }, { row } }, "pushable mirror");
        GameState before = rules::initialState(puzzle);
        CHECK(before.movables.size() == 1);
        before.movables[0].quarterTurns = 1;
        CHECK(puzzle.tileAt({ 1, 0, 1 }) == TileType::Air);
        const GameState pushed = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(pushed.players[0].cell == cell(1, 0, 1));
        CHECK(pushed.movables[0].cell == cell(2, 0, 1));
        CHECK(pushed.movables[0].id == before.movables[0].id);
        CHECK(rules::mirrorTileAt(puzzle, pushed, cell(2, 0, 1)) ==
            rotateTileType(type, 1));
        CHECK(!rules::mirrorTileAt(puzzle, pushed, cell(1, 0, 1)));
        const StateDelta delta = StateDelta::between(before, pushed);
        GameState undone = pushed;
        delta.inverted().applyTo(undone);
        CHECK(undone == before);
        const GameState atWall = rules::step(puzzle, pushed, MoveDirection::Right);
        CHECK(rules::step(puzzle, atWall, MoveDirection::Right) == atWall);
    }

    const Puzzle puzzle = Puzzle::loadFromLayers({
        { ".....", ".....", ".....", "....." },
        { "     ", "     ", " C1  ", "     " },
    }, "reflection after mirror push");
    GameState pushed = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right);
    CHECK(pushed.movables[0].cell == cell(3, 2, 1));
    pushed.players[0].cell = cell(3, 0, 1);
    const auto reflected = rules::activateMirrors(puzzle, pushed);
    CHECK(reflected && reflected->players[0].cell == cell(1, 2, 1));
    CHECK(reflected && reflected->movables[0] == pushed.movables[0]);
    pushed.movables[0].fallen = true;
    CHECK(!rules::mirrorTileAt(puzzle, pushed, cell(3, 2, 1)));
    CHECK(!rules::activateMirrors(puzzle, pushed));
}

void testPushingMirrorReleasesPressurePlate()
{
    TEST("pushingMirrorReleasesPressurePlate");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "C1 G " } },
        .gates = { Puzzle::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(1, 0, 1) },
        } },
        .plates = { Puzzle::Plate {
            .cell = cell(1, 0, 1), .tile = TileType::PressurePlate,
        } },
    }, "push mirror off pressure plate");
    const GameState initial = rules::initialState(puzzle);
    CHECK(rules::isGateOpen(puzzle, initial, puzzle.gates().front()));
    const GameState pushed = rules::step(puzzle, initial, MoveDirection::Right);
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    // The hero presses the plate until they leave it as well.
    CHECK(rules::isGateOpen(puzzle, pushed, puzzle.gates().front()));
    const GameState released = rules::step(puzzle, pushed, MoveDirection::Left);
    CHECK(!rules::isPressurePlateActive(puzzle, released, cell(1, 0, 1)));
    CHECK(!rules::isGateOpen(puzzle, released, puzzle.gates().front()));
}

void testVerticalMirrorsReflectThroughGrates()
{
    TEST("verticalMirrorsReflectThroughGrates");
    // A mirror in the middle of a row, `over` right above the floor it is on
    // or under it, and the hero at `hero`.
    const auto boardWith = [](TileType mirror, GridPosition3 at, TileType middle, GridPosition3 hero) {
        std::vector<std::vector<std::string>> layers(4, { "     ", "     ", "     " });
        layers[0] = { ".....", ".....", "....." };
        layers[2] = { ".....", ".... ", "....." };
        layers[2][1][2] = tileTypeToChar(middle);
        layers[static_cast<std::size_t>(at.z)][1][2] = tileTypeToChar(mirror);
        layers[static_cast<std::size_t>(hero.z)][static_cast<std::size_t>(hero.y)]
            [static_cast<std::size_t>(hero.x)] = 'C';
        return makePuzzle(layers);
    };
    const auto landing = [](const Puzzle& puzzle) -> std::optional<GridPosition3> {
        const auto after = rules::activateMirrors(puzzle, rules::initialState(puzzle));
        if (!after) return std::nullopt;
        return after->players.front().cell;
    };
    const auto below = cell(2, 1, 1), above = cell(2, 1, 3);
    const auto up = TileType::MagicMirrorUpWest, down = TileType::MagicMirrorDownWest;
    const auto grate = TileType::GrateFloor;
    // Both ways through a grate, up from the floor and down from the storey.
    CHECK(landing(boardWith(up, below, grate, cell(0, 1, 1))) == above);
    CHECK(landing(boardWith(up, below, grate, above)) == cell(0, 1, 1));
    CHECK(landing(boardWith(down, above, grate, cell(0, 1, 3))) == below);
    CHECK(landing(boardWith(down, above, grate, below)) == cell(0, 1, 3));
    // Ground lets nothing through, in either direction.
    for (const auto hero : { cell(0, 1, 1), above })
        CHECK(!landing(boardWith(up, below, TileType::Ground, hero)));
    for (const auto hero : { cell(0, 1, 3), below })
        CHECK(!landing(boardWith(down, above, TileType::Ground, hero)));
    // Right under the bars there is room too.
    CHECK(landing(boardWith(up, below, grate, cell(1, 1, 1))) == cell(2, 1, 2));
    // With no floor there, the hero comes down onto the mirror.
    CHECK(landing(boardWith(up, below, TileType::Air, cell(0, 1, 1))) == cell(2, 1, 2));
    // The other sides are its back, and a plain mirror reflects light only.
    CHECK(!landing(boardWith(TileType::MagicMirrorUpEast, below, grate, cell(0, 1, 1))));
    CHECK(!landing(boardWith(TileType::PlainMirrorUpWest, below, grate, cell(0, 1, 1))));
    // Past the top of the board, and back from there.
    const auto low = makePuzzle({ { "....." }, { std::string("C ") +
        tileTypeToChar(TileType::MagicMirrorUpWest) + "  " } });
    CHECK(landing(low) == cell(2, 0, 2));
    // A grate carries a unit as ground does, and lets a level reflection by.
    const auto walk = makePuzzle({ { std::string(".") + tileTypeToChar(grate) + "." }, { "C  " } });
    CHECK(rules::step(walk, rules::initialState(walk), MoveDirection::Right).players[0].cell == cell(1, 0, 1));
}

void testVerticalMirrorTiles()
{
    TEST("verticalMirrorTiles");
    for (const TileType tile : { TileType::MagicMirrorUpNorth, TileType::MagicMirrorDownWest,
             TileType::PlainMirrorUpEast, TileType::PlainMirrorDownSouth }) {
        CHECK(tileTypeIsMirror(tile) && tileTypeIsVerticalMirror(tile));
        CHECK(magicMirrorTileFor(plainMirrorTileFor(tile)) == magicMirrorTileFor(tile));
        CHECK(plainMirrorTileFor(magicMirrorTileFor(tile)) == plainMirrorTileFor(tile));
        const auto faces = *rules::mirrorFaces(tile);
        const auto turned = *rules::mirrorFaces(rotateTileType(tile, 1));
        CHECK(faces.second == turned.second);
        CHECK(turned.first == (GridPosition3 { -faces.first.y, faces.first.x, 0 }));
    }
    CHECK(mirrorVerticalFace(TileType::PlainMirrorUpWest) == 1);
    CHECK(mirrorVerticalFace(TileType::MagicMirrorDownNorth) == -1);
    CHECK(mirrorVerticalFace(TileType::MagicMirrorNorthWest) == 0);
    CHECK(rules::mirrorFaces(TileType::PlainMirrorUpWest)->first == (GridPosition3 { -1, 0, 0 }));
}

void testMirrorOnRotatorTurnsAndReflectsDifferently()
{
    TEST("mirrorOnRotatorTurnsAndReflectsDifferently");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { ".....", ".....", ".....", ".....", "....." },
            { "P C  ", "     ", "  1  ", "     ", "     " },
        },
        .rotators = { Puzzle::Rotator {
            .cell = cell(2, 2, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
        .plates = { Puzzle::Plate {
            .cell = cell(2, 2, 1),
            .tile = TileType::RotatorClockwise,
        } },
    }, "mirror on rotator");
    CHECK(puzzle.tileAt({ 2, 2, 1 }) == TileType::RotatorClockwise);
    CHECK(puzzle.plateAt(cell(2, 2, 1)) == TileType::RotatorClockwise);
    GameState state = rules::initialState(puzzle);
    CHECK(rules::mirrorTileAt(puzzle, state, cell(2, 2, 1)) ==
        TileType::MagicMirrorNorthWest);
    // As authored, the hero north of the mirror is reflected west.
    const std::optional<GameState> westward = rules::activateMirrors(puzzle, state);
    CHECK(westward && westward->players[0].cell == cell(0, 2, 1));

    state = rules::step(puzzle, state, MoveDirection::Left);
    state = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(rules::mirrorQuarterTurnsAt(state, cell(2, 2, 1)) == 1);
    CHECK(rules::mirrorTileAt(puzzle, state, cell(2, 2, 1)) ==
        TileType::MagicMirrorNorthEast);
    CHECK(state.movables[0].quarterTurns == 1);

    // Turned clockwise, it now reflects the same hero east.
    GameState north = state;
    north.players[0].cell = cell(2, 0, 1);
    const std::optional<GameState> eastward = rules::activateMirrors(puzzle, north);
    CHECK(eastward && eastward->players[0].cell == cell(4, 2, 1));

    // Four presses restore the authored orientation.
    for (int press = 0; press < 3; ++press) {
        state = rules::step(puzzle, state, MoveDirection::Right);
        state = rules::step(puzzle, state, MoveDirection::Left);
    }
    CHECK(rules::mirrorQuarterTurnsAt(state, cell(2, 2, 1)) == 0);
    CHECK(rotateTileType(TileType::MagicMirrorSouthWest, 1) ==
        TileType::MagicMirrorNorthWest);
    CHECK(rotateTileType(TileType::MagicMirrorNorthWest, -1) ==
        TileType::MagicMirrorSouthWest);
    CHECK(rotateTileType(TileType::Rock, 1) == TileType::Rock);
}

void testMirrorOnPressurePlateHoldsItPressed()
{
    TEST("mirrorOnPressurePlateHoldsItPressed");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "......" },
            { "C 1G)R" },
        },
        .gates = { Puzzle::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(2, 0, 1) },
        } },
        .rotators = { Puzzle::Rotator {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(2, 0, 1) },
        } },
        .plates = { Puzzle::Plate {
            .cell = cell(2, 0, 1),
            .tile = TileType::PressurePlate,
        } },
    }, "mirror on pressure plate");
    GameState state = rules::initialState(puzzle);
    CHECK(rules::isPressurePlateActive(puzzle, state, cell(2, 0, 1)));
    CHECK(rules::isGateOpen(puzzle, state, puzzle.gates().front()));
    // Held from the start, so the linked rotator never fires.
    state.movables[1].cell = cell(4, 0, 1);
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.movables[1].quarterTurns == 0);
}

void testStateDeltaCarriesMirrorTurns()
{
    TEST("stateDeltaCarriesMirrorTurns");
    GameState before;
    before.movables.push_back({ .id = 1, .type = TileType::MagicMirrorNorthEast,
        .cell = cell(3, 0, 1), .quarterTurns = 2 });
    GameState after = before;
    after.movables.front().quarterTurns = 3;

    const StateDelta delta = StateDelta::between(before, after);
    CHECK(delta.movables.size() == 1);
    GameState applied = before;
    delta.applyTo(applied);
    CHECK(applied == after);
    delta.inverted().applyTo(applied);
    CHECK(applied == before);
}

Puzzle::Definition elevatorBoard(bool startsHigh = false)
{
    Puzzle::Definition definition {
        .layers = { { ".... ." }, { " C    " }, { "   . ." }, { "      " }, { "      " } },
        .elevators = { { .cell = cell(4, 0, startsHigh ? 3 : 1), .levels = { 1, 3 } } },
    };
    definition.layers[startsHigh ? 3 : 1][0][4] = '=';
    return definition;
}

void testVerticalMirrorsStopAtElevatorPlatforms()
{
    TEST("a platform closes the way straight up or down through the floor it lies on");
    const auto puzzle = Puzzle::loadFromDefinition(elevatorBoard(true), "automatic elevator");
    const auto state = rules::initialState(puzzle);
    // The platform is at the bottom of this cell.
    const auto deck = cell(4, 0, 3), under = cell(4, 0, 2);
    CHECK(state.elevators[0].cell == deck);
    CHECK(rules::platformClosesWay(puzzle, state, under, { 0, 0, 1 }));
    CHECK(rules::platformClosesWay(puzzle, state, deck, { 0, 0, -1 }));
    CHECK(!rules::platformClosesWay(puzzle, state, deck, { 0, 0, 1 }));
    CHECK(!rules::platformClosesWay(puzzle, state, under, { 0, 0, -1 }));
    CHECK(!rules::platformClosesWay(puzzle, state, cell(3, 0, 3), { 1, 0, 0 }));
}

void testElevatorCallsAndBoarding()
{
    TEST("walking into the empty stop calls the lift, and Activate rides it");
    const auto puzzle = Puzzle::loadFromDefinition(elevatorBoard(true), "elevator");
    const auto& lift = puzzle.elevators().front();
    const auto initial = rules::initialState(puzzle);
    auto state = initial;
    CHECK(state.elevators[0].phase == 1);
    CHECK(state.elevators[0].cell == cell(4, 0, 3));
    CHECK(rules::elevatorInitialPhase(lift) == 1);
    CHECK(rules::elevatorNextPhase(2, 1) == 0);
    CHECK(rules::elevatorStopIndex(2, 0) == 0);
    CHECK(!rules::isElevatorEngaged(puzzle, state, lift));
    CHECK(rules::step(puzzle, state) == state);
    CHECK(!rules::activate(puzzle, state));

    state = rules::step(puzzle, state, MoveDirection::Right);
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 0, 1));
    CHECK(state.elevators == initial.elevators); // Standing beside the stop calls nothing.
    CHECK(rules::step(puzzle, state) == state);
    CHECK(!rules::activate(puzzle, state));

    const auto waiting = state;
    state = rules::scopedStep(puzzle, state, MoveDirection::Right, {},
        { .actors = { state.players[0].id } });
    CHECK(state.elevators[0].cell == cell(4, 0, 1));
    CHECK(state.elevators[0].phase == 0);
    CHECK(state.players[0].cell == state.elevators[0].cell);
    CHECK(rules::liveTileAt(puzzle, state, cell(4, 0, 3)) == TileType::Air);
    CHECK(rules::liveTileAt(puzzle, state, cell(4, 0, 1)) == TileType::Elevator);
    CHECK(rules::isElevatorEngaged(puzzle, state, lift));
    CHECK(!state.players[0].dead && rules::playerHasSupport(puzzle, state, 0));
    CHECK(rules::step(puzzle, state) == state); // It waits for the key.
    CHECK(!rules::hasPendingMotion(puzzle, state));
    auto undone = state;
    StateDelta::between(waiting, state).inverted().applyTo(undone);
    CHECK(undone == waiting);

    const auto raised = rules::activate(puzzle, state);
    CHECK(raised.has_value());
    if (!raised) return;
    CHECK(raised->elevators[0].cell == cell(4, 0, 3));
    CHECK(raised->elevators[0].phase == 1);
    CHECK(raised->players[0].cell == raised->elevators[0].cell);
    CHECK(rules::playerHasSupport(puzzle, *raised, 0));
    undone = *raised;
    StateDelta::between(state, *raised).inverted().applyTo(undone);
    CHECK(undone == state);

    state = rules::step(puzzle, *raised, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(3, 0, 3));
    CHECK(state.elevators == raised->elevators);
    state = rules::step(puzzle, state, MoveDirection::Right); // Stepping on does not ride.
    CHECK(state.players[0].cell == cell(4, 0, 3));
    CHECK(state.elevators == raised->elevators);
    const auto lowered = rules::activate(puzzle, state);
    CHECK(lowered && lowered->players[0].cell == cell(4, 0, 1));
    CHECK(lowered && lowered->elevators[0].cell == cell(4, 0, 1));

    TEST("a fast step stops on the lift it calls");
    const auto fast = rules::step(puzzle, waiting, MoveDirection::Right, { .playerMove = 2 });
    CHECK(fast.players[0].cell == cell(4, 0, 1));
    CHECK(fast.elevators[0].cell == cell(4, 0, 1));
}

void testElevatorCallsOnlyFromTheEmptyStop()
{
    TEST("only a hero that walks into the empty stop calls an elevator");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { ".....", ".....", "....." },
            { " C   ", "     ", "     " },
            { "     ", "     ", "     " },
            { "     ", "   = ", "     " },
        },
        .elevators = { { .cell = cell(3, 1, 3), .levels = { 1, 3 } } },
    }, "elevator approach");
    const auto initial = rules::initialState(puzzle);
    const auto passing = rules::step(puzzle, initial, MoveDirection::Right, { .playerMove = 3 });
    CHECK(passing.players[0].cell == cell(4, 0, 1));
    CHECK(passing.elevators == initial.elevators);
    const auto north = rules::step(puzzle, initial, MoveDirection::Right, { .playerMove = 2 });
    CHECK(north.players[0].cell == cell(3, 0, 1));
    CHECK(north.elevators == initial.elevators);
    const auto called = rules::step(puzzle, north, MoveDirection::Down);
    CHECK(called.players[0].cell == cell(3, 1, 1));
    CHECK(called.elevators[0].cell == cell(3, 1, 1));
    // The middle of the shaft is no stop.
    auto otherLayer = initial;
    otherLayer.players[0].cell = cell(2, 1, 2);
    otherLayer.movables.push_back({ .id = 90, .type = TileType::Rock, .cell = cell(2, 1, 1) });
    const auto above = rules::step(puzzle, otherLayer, MoveDirection::Right);
    CHECK(above.elevators == initial.elevators);
    CHECK(above.players[0].cell == cell(3, 1, 1)); // It fell to the floor.
}

void testCrumblingFloor()
{
    TEST("crumbling floor holds until a successful departure, then becomes air");
    auto layers = Puzzle::LayerRows { { "...", "..." }, { "C  ", " # " } };
    layers[0][0][1] = tileTypeToChar(TileType::CrumblingFloor);
    const auto puzzle = makePuzzle(layers);
    const auto floor = cell(1, 0, 0);
    const auto initial = rules::initialState(puzzle);
    const auto entered = rules::step(puzzle, initial, MoveDirection::Right);
    CHECK(entered.players[0].cell == cell(1, 0, 1));
    CHECK(entered.crumbledFloors.empty());
    CHECK(rules::playerHasSupport(puzzle, entered, 0));
    CHECK(rules::liveTileAt(puzzle, entered, floor) == TileType::CrumblingFloor);
    CHECK(!rules::cellAllowsEntity(puzzle, entered, floor));
    CHECK(rules::cellIsBeamTerrain(puzzle, entered, floor));
    CHECK(rules::step(puzzle, entered) == entered);
    const auto blocked = rules::step(puzzle, entered, MoveDirection::Down);
    CHECK(blocked.players[0].cell == entered.players[0].cell);
    CHECK(blocked.crumbledFloors.empty());

    const auto left = rules::stepWithEvents(puzzle, blocked, MoveDirection::Right);
    CHECK(left.state.players[0].cell == cell(2, 0, 1));
    CHECK(left.state.crumbledFloors == std::vector<GridPosition3> { floor });
    CHECK(left.pressurePlateActivityChanged);
    CHECK(rules::liveTileAt(puzzle, left.state, floor) == TileType::Air);
    CHECK(rules::cellAllowsEntity(puzzle, left.state, floor));
    CHECK(!rules::cellIsBeamTerrain(puzzle, left.state, floor));
    CHECK(rules::step(puzzle, left.state, MoveDirection::Left) == left.state);
    CHECK(rules::initialState(puzzle) == initial);

    TEST("fast walking breaks every departed floor in board order and undo restores them");
    auto bridge = Puzzle::LayerRows { { "...." }, { "...." }, { "   C" } };
    for (std::size_t x = 1; x <= 3; ++x) bridge[1][0][x] = tileTypeToChar(TileType::CrumblingFloor);
    const auto raised = makePuzzle(bridge);
    const auto before = rules::initialState(raised);
    auto crossed = rules::step(raised, before, MoveDirection::Left, { .playerMove = 3 });
    CHECK(crossed.players[0].cell == cell(0, 0, 2));
    CHECK((crossed.crumbledFloors == std::vector<GridPosition3> {
        cell(1, 0, 1), cell(2, 0, 1), cell(3, 0, 1) }));
    const auto dropped = rules::step(raised, crossed, MoveDirection::Right);
    CHECK(dropped.players[0].cell == cell(1, 0, 1));
    CHECK(!dropped.players[0].dead);
    StateDelta::between(before, crossed).inverted().applyTo(crossed);
    CHECK(crossed == before);
}

void testCrumblingFloorInteractions()
{
    TEST("a rock can rest on the slab, and a hero does not follow it over the gap");
    auto layers = Puzzle::LayerRows { { "...." }, { "CR  " } };
    layers[0][0][2] = tileTypeToChar(TileType::CrumblingFloor);
    const auto pushed = makePuzzle(layers);
    const auto onTile = rules::step(pushed, rules::initialState(pushed), MoveDirection::Right);
    CHECK(onTile.movables[0].cell == cell(2, 0, 1));
    CHECK(onTile.crumbledFloors.empty());
    CHECK(rules::step(pushed, onTile) == onTile);
    const auto away = rules::scopedStep(pushed, onTile, MoveDirection::Right, {},
        { .actors = { onTile.players[0].id } });
    CHECK(away == onTile);

    TEST("a blocked push leaves the rock and its support in place");
    layers[1][0] = " CR#";
    const auto blocked = makePuzzle(layers);
    const auto stuck = rules::step(blocked, rules::initialState(blocked), MoveDirection::Right);
    CHECK(stuck.movables[0].cell == cell(2, 0, 1));
    CHECK(stuck.crumbledFloors.empty());

    TEST("a Force Push cascade drops the trailing rock onto the lower floor");
    layers[0][0][1] = tileTypeToChar(TileType::CrumblingFloor);
    const auto cascade = makePuzzle({ { "...." }, layers[0], { "CRR " } });
    const auto cast = rules::activate(cascade, forcePushState(cascade));
    CHECK(cast && cast->players[0].cell == cell(0, 0, 2));
    CHECK(cast && cast->movables[1].cell == cell(3, 0, 2));
    CHECK(cast && cast->movables[0].cell == cell(2, 0, 1) && !cast->movables[0].dead);
    CHECK((cast && cast->crumbledFloors == std::vector<GridPosition3> {
        cell(1, 0, 1), cell(2, 0, 1) }));

    TEST("a patrolling robot breaks each slab it leaves without player input");
    const auto patrol = makePuzzle({ layers[0], { "C}  " } });
    const auto crossed = rules::step(patrol, rules::initialState(patrol), std::nullopt, { .robot = 2 });
    CHECK(crossed.movables[0].cell == cell(3, 0, 1));
    CHECK((crossed.crumbledFloors == std::vector<GridPosition3> {
        cell(1, 0, 0), cell(2, 0, 0) }));

    TEST("a rock pulled into a departing hero's cell falls in the same action");
    layers[1][0] = "RU  ";
    const auto pull = makePuzzle(layers);
    const auto start = rules::initialState(pull);
    const auto pulled = rules::scopedStep(pull, start, MoveDirection::Right, {},
        { .actors = { start.players[0].id } });
    CHECK(pulled.players[0].cell == cell(2, 0, 1));
    CHECK(pulled.movables[0].cell == cell(1, 0, 0));
    CHECK(pulled.movables[0].dead);

    TEST("mirror departure breaks the floor and a return to empty space is invalid");
    auto reflected = Puzzle::LayerRows { { "..", ".." }, { " C", " 1" } };
    reflected[0][0][1] = tileTypeToChar(TileType::CrumblingFloor);
    const auto mirror = makePuzzle(reflected);
    const auto activation = rules::previewActivation(mirror, rules::initialState(mirror));
    CHECK(activation && activation->after.players[0].cell == cell(0, 1, 1));
    CHECK(activation && activation->after.crumbledFloors == std::vector<GridPosition3> { cell(1, 0, 0) });
    CHECK(activation && !rules::activate(mirror, activation->after));

    TEST("a reflected enemy breaks the floor it left");
    reflected[1][0] = "CN";
    const auto enemy = makePuzzle(reflected);
    const auto reflectedEnemy = rules::activate(enemy, rules::initialState(enemy));
    CHECK(reflectedEnemy && reflectedEnemy->enemies[0].cell == cell(0, 1, 1));
    CHECK(reflectedEnemy && reflectedEnemy->crumbledFloors == std::vector<GridPosition3> { cell(1, 0, 0) });

    TEST("an elevator carries its own passenger above a crumbling floor");
    const auto lift = Puzzle::loadFromDefinition({
        .layers = { layers[0], { " C  " }, { "    " } },
        .plates = { { cell(1, 0, 1), TileType::Elevator } },
        .elevators = { { .cell = cell(1, 0, 1), .levels = { 1, 2 } } },
    }, "elevator over a crumbling floor");
    const auto offLift = rules::step(lift, rules::initialState(lift), MoveDirection::Left);
    CHECK(offLift.players[0].cell == cell(0, 0, 1));
    CHECK(offLift.crumbledFloors.empty());
}

void testElevatorSupportAndStacking()
{
    TEST("an occupied plate supports a hero above a current without moving while idle");
    const auto covered = Puzzle::loadFromDefinition({
        .layers = { { ".\"." }, { " C " }, { "   " } },
        .plates = { { cell(1, 0, 1), TileType::Elevator } },
        .elevators = { { .cell = cell(1, 0, 1), .levels = { 1, 2 } } },
    }, "elevator over water");
    const auto passenger = rules::initialState(covered);
    CHECK(rules::playerHasSupport(covered, passenger, 0));
    CHECK(!rules::isUnfilledWater(covered, passenger, cell(1, 0, 1)));
    CHECK(!rules::hasPendingMotion(covered, passenger));
    CHECK(rules::step(covered, passenger) == passenger);
    const auto left = rules::step(covered, passenger, MoveDirection::Left);
    const auto right = rules::step(covered, left, MoveDirection::Right);
    CHECK(right.players[0].cell == cell(1, 0, 1));
    CHECK(!right.players[0].dead);
    const auto up = rules::activate(covered, right);
    CHECK(up && up->players[0].cell == cell(1, 0, 2));
    CHECK(up && rules::isUnfilledWater(covered, *up, cell(1, 0, 1)));

    TEST("a rock dropped onto an elevator lands in its cell and stays there");
    const auto drop = Puzzle::loadFromDefinition({
        .layers = { { "..W." }, { "..= " }, { "CR  " }, { "    " } },
        .elevators = { { .cell = cell(2, 0, 1), .levels = { 1, 3 } } },
    }, "catch falling rock");
    const auto landed = rules::step(drop, rules::initialState(drop), MoveDirection::Right);
    CHECK(landed.movables[0].cell == cell(2, 0, 1));
    CHECK(!landed.movables[0].fallen && !landed.movables[0].dead);
    CHECK(landed.elevators[0].cell == landed.movables[0].cell);

    TEST("the lowest stop catches a falling hero even at layer zero");
    const auto bottom = Puzzle::loadFromDefinition({
        .layers = { { ".=" }, { "C " }, { "  " } },
        .elevators = { { .cell = cell(1, 0, 0), .levels = { 0, 2 } } },
    }, "bottom stop");
    const auto caught = rules::step(bottom, rules::initialState(bottom), MoveDirection::Right);
    CHECK(!caught.players[0].dead);
    CHECK(caught.players[0].cell == cell(1, 0, 0));
    CHECK(caught.elevators[0].cell == caught.players[0].cell);

    TEST("the elevator supports its load independently of a hero directly underneath");
    const auto overhead = Puzzle::loadFromDefinition({
        .layers = { { "..." }, { " C " }, { " R " }, { " R " }, { "   " } },
        .plates = { { cell(1, 0, 2), TileType::Elevator } },
        .elevators = { { .cell = cell(1, 0, 2), .levels = { 2, 4 } } },
    }, "occupied elevator overhead");
    const auto beneath = rules::initialState(overhead);
    CHECK(rules::step(overhead, beneath) == beneath);
    const auto walked = rules::step(overhead, beneath, MoveDirection::Right);
    CHECK(!walked.players[0].dead && walked.players[0].cell == cell(2, 0, 1));
    CHECK(walked.elevators == beneath.elevators);
    CHECK(walked.movables == beneath.movables);
}

void testBlockedElevatorStaysAndKeepsItsPhase()
{
    TEST("a shaft obstruction blocks the ride and a call without dropping the hero");
    for (const bool startsHigh : { false, true }) {
        auto definition = elevatorBoard(startsHigh);
        definition.layers[2][0][4] = '#';
        const auto puzzle = Puzzle::loadFromDefinition(definition, "blocked shaft");
        auto state = rules::initialState(puzzle);
        state.players[0].cell = cell(3, 0, 1);
        const auto attempt = rules::step(puzzle, state, MoveDirection::Right);
        CHECK(attempt.elevators == state.elevators);
        CHECK(!attempt.players[0].dead);
        CHECK(attempt.players[0].cell == cell(startsHigh ? 3 : 4, 0, 1));
        CHECK(rules::step(puzzle, attempt) == attempt);
        CHECK(!rules::activate(puzzle, attempt));
    }

    TEST("the entire rider stack needs headroom before the elevator moves");
    for (const bool blocked : { false, true }) {
        auto definition = elevatorBoard();
        definition.layers[1][0] = "   C= ";
        definition.layers[2][0] = "   R  ";
        if (blocked) definition.layers[4][0][4] = '#';
        const auto puzzle = Puzzle::loadFromDefinition(definition, "carried rock");
        const auto boarded = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right);
        CHECK(boarded.elevators[0].cell == cell(4, 0, 1));
        CHECK(boarded.players[0].cell == cell(4, 0, 1));
        CHECK(boarded.movables[0].cell == cell(4, 0, 2));
        const auto ride = rules::activate(puzzle, boarded);
        CHECK(ride.has_value() == !blocked);
        if (!ride) continue;
        CHECK(ride->elevators[0].cell == cell(4, 0, 3));
        CHECK(ride->players[0].cell == cell(4, 0, 3));
        CHECK(ride->movables[0].cell == cell(4, 0, 4));
    }
}

void testHeroRidesAnElevatorAndTurretsSeeTheArrival()
{
    TEST("a turret sees a hero arrive on an elevator");
    auto definition = elevatorBoard();
    definition.layers[3][0][5] = 'w';
    const auto puzzle = loadWithBeamPower(definition, "elevator turret");
    auto state = rules::initialState(puzzle);
    state.players[0].cell = cell(3, 0, 1);
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(!state.players[0].dead);
    const auto ride = rules::previewActivation(puzzle, state);
    CHECK(ride.has_value());
    if (ride) {
        CHECK(ride->after.elevators[0].cell == cell(4, 0, 3));
        CHECK(ride->after.players[0].cell == cell(4, 0, 3));
        CHECK(ride->after.players[0].dead && !ride->after.players[0].drowned);
        CHECK(ride->turretShots.size() == 1);
        if (!ride->turretShots.empty()) {
            CHECK(ride->turretShots.front().targetCell == cell(4, 0, 3));
        }
    }

    TEST("a mirror can land a hero on a suspended elevator");
    const auto mirror = loadWithBeamPower({
        .layers = { { ".. ", "..." }, { "  =", " C1" }, { "   ", "   " } },
        .elevators = { { .cell = cell(2, 0, 1), .levels = { 1, 2 } } },
    }, "reflected rider");
    const auto reflected = rules::activateMirrors(mirror, rules::initialState(mirror));
    CHECK(reflected && reflected->players[0].cell == cell(2, 0, 1));
    CHECK(reflected && !reflected->players[0].dead);
    CHECK(reflected && reflected->elevators[0].cell == cell(2, 0, 1));

    TEST("an empty elevator plate lets light through");
    definition = elevatorBoard();
    definition.layers[1][0][2] = tileTypeToChar(TileType::BeamEmitterGreenEast);
    const auto beam = loadWithBeamPower(definition, "light above elevator");
    const auto trace = rules::traceBeams(beam, rules::initialState(beam));
    CHECK(rules::beamLights(trace, cell(4, 0, 1), BeamColor::Green));
    CHECK(rules::beamLights(trace, cell(5, 0, 1), BeamColor::Green));
}

void testStateDeltaCarriesElevators()
{
    TEST("stateDeltaCarriesElevators");
    GameState before;
    before.players.push_back({ .id = 1, .cell = cell(0, 0, 1) });
    before.elevators.push_back({ .cell = cell(4, 0, 0), .phase = 0 });
    before.elevators.push_back({ .cell = cell(5, 0, 1), .phase = 1 });
    GameState after = before;
    after.players[0].cell = cell(1, 0, 1);
    after.elevators[1] = { .cell = cell(5, 0, 3), .phase = 0 };

    const StateDelta delta = StateDelta::between(before, after);
    CHECK(delta.elevators.size() == 1);
    CHECK(delta.elevators[0].index == 1);
    CHECK(delta.changedEntityCount() == 1);
    CHECK(!delta.empty());
    GameState applied = before;
    delta.applyTo(applied);
    CHECK(applied == after);
    delta.inverted().applyTo(applied);
    CHECK(applied == before);

    GameState onlyElevator = before;
    onlyElevator.elevators[0].phase = 1;
    CHECK(!StateDelta::between(before, onlyElevator).empty());
}

Puzzle makeOpenMinecartPuzzle(bool blockRiderDestination = false)
{
    std::string riders = "     ";
    riders[2] = tileTypeToChar(TileType::Rock);
    if (blockRiderDestination) {
        riders[4] = tileTypeToChar(TileType::Wall);
    }
    return Puzzle::loadFromDefinition({
        .layers = {
            { "....." },
            { "CPM-_" },
            { riders },
        },
        .plates = {
            { .cell = cell(2, 0, 1), .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Puzzle::Minecart {
            .cell = cell(2, 0, 1),
            .pressurePlates = { cell(1, 0, 1) },
            .initialDirection = 1,
        } },
        .character = CharacterType::Rogue,
    }, "open minecart");
}

void testMinecartCarriesRiderAndPingPongsBetweenStops()
{
    TEST("minecartCarriesRiderAndPingPongsBetweenStops");
    const Puzzle puzzle = makeOpenMinecartPuzzle();
    GameState state = rules::initialState(puzzle);
    CHECK(state.minecarts.size() == 1);
    CHECK(state.minecarts[0].cell == cell(2, 0, 1));
    CHECK(puzzle.minecartRoutes()[0].stops ==
        (std::vector<GridPosition3> { cell(2, 0, 1), cell(4, 0, 1) }));

    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.minecarts[0].cell == cell(4, 0, 1));
    CHECK(state.movables[0].cell == cell(4, 0, 2));
    CHECK(rules::liveTileAt(puzzle, state, cell(2, 0, 1)) ==
        TileType::RailStopEastWest);
    CHECK(rules::liveTileAt(puzzle, state, cell(4, 0, 1)) ==
        TileType::Minecart);

    // Staying pressed does not retrigger. Releasing and pressing again moves
    // the open route back toward its starting stop.
    CHECK(rules::step(puzzle, state) == state);
    state = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(state.minecarts[0].cell == cell(4, 0, 1));
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.minecarts[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].cell == cell(2, 0, 2));
}

void testMovableCanOccupyAndRideMinecartCell()
{
    TEST("movableCanOccupyAndRideMinecartCell");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "......." },
            { "CRM-_ P" },
        },
        .plates = {
            { .cell = cell(2, 0, 1), .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Puzzle::Minecart {
            .cell = cell(2, 0, 1),
            .pressurePlates = { cell(6, 0, 1) },
            .initialDirection = 1,
        } },
        .character = CharacterType::Rogue,
    }, "occupiable minecart");
    GameState state = rules::initialState(puzzle);

    CHECK(rules::cellAllowsEntity(puzzle, state, cell(2, 0, 1)));
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.minecarts[0].cell == cell(2, 0, 1));

    // Press the remote switch after the rock has boarded. It remains in the
    // cart's rail cell for the whole trip and arrives at the next stop.
    state.players[0].cell = cell(5, 0, 1);
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.minecarts[0].cell == cell(4, 0, 1));
    CHECK(state.movables[0].cell == cell(4, 0, 1));
}

void testBlockedMinecartKeepsItsStopAndPhase()
{
    TEST("blockedMinecartKeepsItsStopAndPhase");
    const Puzzle puzzle = makeOpenMinecartPuzzle(true);
    const GameState state = rules::initialState(puzzle);
    const GameState pressed = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(pressed.minecarts == state.minecarts);
}

void testMinecartLoopKeepsCirclingInSelectedDirection()
{
    TEST("minecartLoopKeepsCirclingInSelectedDirection");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "....", "....", "...." },
            { "6M7C", "| !P", "5_8." },
        },
        .plates = {
            { .cell = cell(1, 0, 1), .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Puzzle::Minecart {
            .cell = cell(1, 0, 1),
            .pressurePlates = { cell(3, 1, 1) },
            .initialDirection = 1,
        } },
        .character = CharacterType::Rogue,
    }, "minecart loop");
    GameState state = rules::initialState(puzzle);
    const auto press = [&]() {
        state = rules::step(puzzle, state, MoveDirection::Down);
    };
    const auto release = [&]() {
        state = rules::step(puzzle, state, MoveDirection::Up);
    };

    press();
    CHECK(state.minecarts[0].cell == cell(2, 1, 1));
    release();
    press();
    CHECK(state.minecarts[0].cell == cell(1, 2, 1));
    release();
    press();
    // A ping-pong route would return to (2,1); the loop continues around to
    // its start and will head to (2,1) again on the next activation.
    CHECK(state.minecarts[0].cell == cell(1, 0, 1));
}

void testScopedHeroActivatesAuthoredMinecartLoop()
{
    TEST("scopedHeroActivatesAuthoredMinecartLoop");
    // Mirrors the editor setup from puzzle 30: a four-stop loop, two
    // independently controlled heroes, and one linked pressure plate.
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            {
                ".............",
                ".............",
                ".............",
                ".............",
                ".............",
                ".............",
                ".............",
            },
            {
                "             ",
                " 6----_----7 ",
                " |         | ",
                " !   KQ P  ! ",
                " |         | ",
                " 5----M----8 ",
                "             ",
            },
        },
        .plates = {
            { .cell = cell(6, 5, 1), .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Puzzle::Minecart {
            .cell = cell(6, 5, 1),
            .pressurePlates = { cell(8, 3, 1) },
            .initialDirection = 1,
        } },
    }, "authored minecart loop");
    GameState state = rules::initialState(puzzle);
    CHECK(puzzle.minecartRoutes()[0].loop);
    CHECK(puzzle.minecartRoutes()[0].stops.size() == 4);

    const auto knight = std::ranges::find(
        state.players, CharacterType::Knight, &GameState::Player::character);
    CHECK(knight != state.players.end());
    const std::size_t knightIndex = static_cast<std::size_t>(
        knight - state.players.begin());
    state.players[knightIndex].cell = cell(7, 3, 1);
    const EntityId knightId = state.players[knightIndex].id;
    state = rules::scopedStep(
        puzzle,
        state,
        MoveDirection::Right,
        {},
        { .actors = { knightId } });

    CHECK(rules::isPressurePlateActive(puzzle, state, cell(8, 3, 1)));
    CHECK(state.minecarts[0].cell == cell(11, 3, 1));
}

void testMinecartGateAdmitsCartsWithAnyLoad()
{
    TEST("minecartGateAdmitsCartsWithAnyLoad");
    for (bool stopAtGate : { false, true }) {
        Puzzle::Definition definition {
            .layers = { { "....." }, { stopAtGate ? "C Mgg" : "C Mg_" } },
            .plates = {
                { .cell = cell(0, 0, 1), .tile = TileType::Button },
                { .cell = cell(2, 0, 1), .tile = TileType::RailStopEastWest },
                { .cell = cell(3, 0, 1), .tile = TileType::RailStraightEastWest },
            },
            .minecarts = { Puzzle::Minecart {
                .cell = cell(2, 0, 1), .pressurePlates = { cell(0, 0, 1) },
                .initialDirection = 1,
            } },
        };
        if (stopAtGate) {
            definition.plates.push_back({
                .cell = cell(4, 0, 1), .tile = TileType::RailStopEastWest,
            });
        }
        const Puzzle puzzle = Puzzle::loadFromDefinition(definition, "minecart gate");
        const GameState start = rules::initialState(puzzle);
        CHECK(!rules::cellAllowsEntity(puzzle, start, cell(3, 0, 1)));
        const auto emptyTrip = rules::activate(puzzle, start);
        CHECK(emptyTrip.has_value());
        if (emptyTrip) {
            CHECK(emptyTrip->minecarts[0].cell == cell(4, 0, 1));
            if (stopAtGate) {
                CHECK(!rules::cellAllowsEntity(puzzle, *emptyTrip, cell(4, 0, 1)));
            }
        }
        for (int riderHeight : { 0, 1 }) {
            GameState boarded = start;
            auto hero = boarded.players[0];
            hero.id = 2;
            hero.controller = 2;
            hero.cell = cell(2, 0, 1 + riderHeight);
            boarded.players.push_back(hero);
            const auto trip = rules::activate(puzzle, boarded);
            CHECK(trip.has_value());
            if (!trip) {
                continue;
            }
            CHECK(trip->minecarts[0].cell == cell(4, 0, 1));
            CHECK(trip->players[1].cell == cell(4, 0, 1 + riderHeight));
            CHECK(!trip->players[1].dead);
            GameState restored = *trip;
            StateDelta::between(boarded, *trip).inverted().applyTo(restored);
            CHECK(restored == boarded);
            const GameState released = rules::step(puzzle, *trip);
            const auto returnTrip = rules::activate(puzzle, released);
            CHECK(returnTrip.has_value());
            if (returnTrip) {
                CHECK(returnTrip->minecarts[0].cell == cell(2, 0, 1));
                CHECK(returnTrip->players[1].cell == cell(2, 0, 1 + riderHeight));
            }
        }
        for (const auto& type : tileTypeDefinitions()) {
            if (!tileTypeIsMovableObject(type.type)) continue;
            // The turret facing the button would shoot the hero on it, and a
            // tree holds what it stands on.
            // A pad is never away from the water.
            if (type.type == TileType::TurretWest || type.type == TileType::Tree ||
                type.type == TileType::LilyPad) continue;
            for (int height : { 0, 1 }) {
                GameState loaded = start;
                loaded.movables.push_back({
                    .id = 3, .type = type.type, .cell = cell(2, 0, 1 + height),
                });
                const auto sent = rules::activate(puzzle, loaded);
                CHECK(sent.has_value());
                if (!sent) continue;
                CHECK(sent->minecarts[0].cell == cell(4, 0, 1));
                CHECK(sent->movables[0].cell == cell(4, 0, 1 + height));
                CHECK(!sent->movables[0].dead);
            }
        }
    }

    const Puzzle walking = Puzzle::loadFromDefinition(
        { .layers = { { ".." }, { "Cg" } } }, "walking into cart gate");
    const GameState walker = rules::initialState(walking);
    CHECK(rules::step(walking, walker, MoveDirection::Right).players[0].cell ==
        walker.players[0].cell);
    for (TileType block : { TileType::Rock, TileType::Ice, TileType::Crystal,
             TileType::TurretEast, TileType::MagicMirrorNorthWest }) {
        std::string row = "C g";
        row[1] = tileTypeToChar(block);
        const Puzzle pushing = Puzzle::loadFromDefinition(
            { .layers = { { "..." }, { row } } }, "pushing into cart gate");
        const GameState before = rules::initialState(pushing);
        const GameState after = rules::step(pushing, before, MoveDirection::Right);
        CHECK(after.movables[0].cell == before.movables[0].cell);
        CHECK(after.players[0].cell == before.players[0].cell);
    }
}

void testStateDeltaCarriesMinecarts()
{
    TEST("stateDeltaCarriesMinecarts");
    GameState before;
    before.players.push_back({ .id = 1, .cell = cell(0, 0, 1) });
    before.minecarts.push_back({ .cell = cell(2, 0, 1), .phase = 0 });
    GameState after = before;
    after.minecarts[0] = { .cell = cell(4, 0, 1), .phase = 1 };

    const StateDelta delta = StateDelta::between(before, after);
    CHECK(delta.minecarts.size() == 1);
    CHECK(delta.minecarts[0].index == 0);
    GameState applied = before;
    delta.applyTo(applied);
    CHECK(applied == after);
    delta.inverted().applyTo(applied);
    CHECK(applied == before);
}

void testPlayerRefusesToWalkIntoWater()
{
    TEST("playerRefusesToWalkIntoWater");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { ". " },
            { "C " },
        },
        .waterLayer = 0U,
    }, "water-layer drowning");
    const GameState state = rules::initialState(puzzle);
    CHECK(rules::isUnfilledWater(puzzle, state, cell(1, 0, 1)));

    CHECK(rules::step(puzzle, state, MoveDirection::Right) == state);

    // One that something else carries there drowns.
    GameState slipping = state;
    slipping.players[0].sliding = MoveDirection::Right;
    const GameState drowned = rules::step(puzzle, slipping);
    CHECK(drowned.players[0].cell == cell(1, 0, 1));
    CHECK(drowned.players[0].dead);
    CHECK(drowned.players[0].drowned);
    CHECK(!drowned.players[0].sliding);
    CHECK(rules::isUnfilledWater(puzzle, drowned, cell(1, 0, 1)));
}

void testPlayerCanSlideIntoWater()
{
    TEST("playerCanSlideIntoWater");
    const Puzzle puzzle = makePuzzle({
        { "...WW" },
        { "CI   " },
    });
    GameState state = rules::initialState(puzzle);

    state = rules::step(puzzle, state, MoveDirection::Right); // push the ice
    state = rules::step(puzzle, state); // ice fills the first water tile
    state = rules::step(puzzle, state, MoveDirection::Right);
    state = rules::step(puzzle, state, MoveDirection::Right); // step onto ice
    CHECK(state.players[0].cell == cell(3, 0, 1));
    CHECK(state.players[0].sliding == MoveDirection::Right);

    state = rules::step(puzzle, state); // momentum carries the player into water
    CHECK(state.players[0].cell == cell(4, 0, 1));
    CHECK(state.players[0].dead);
    CHECK(state.players[0].drowned);
    CHECK(!state.players[0].sliding);
}

void testRockFillsWater()
{
    TEST("rockFillsWater");
    const Puzzle puzzle = makePuzzle({
        { "..W." },
        { "CR  " },
    });
    GameState state = rules::initialState(puzzle);

    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].fallen);
    CHECK(!rules::isUnfilledWater(puzzle, state, cell(2, 0, 1)));

    // The filled water is now safe to walk over.
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(2, 0, 1));
    CHECK(!state.players[0].dead);
}

void testLadderClimb()
{
    TEST("ladderClimb");
    const Puzzle puzzle = makePuzzle({
        { "..." },
        { ".LC" },
    });
    GameState state = rules::initialState(puzzle);

    state = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(1, 0, 1)); // onto the ladder

    // Moving toward the attached ground climbs on top of it.
    state = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(0, 0, 2));
    CHECK(!state.players[0].dead);
}

void testLadderClimbBlockedByMovable()
{
    TEST("ladderClimbBlockedByMovable");
    // A rock sits on top of the ground block the ladder is attached to.
    const Puzzle puzzle = makePuzzle({
        { "..." },
        { ".LC" },
        { "R  " },
    });
    GameState state = rules::initialState(puzzle);
    state = rules::step(puzzle, state, MoveDirection::Left); // onto ladder
    CHECK(state.players[0].cell == cell(1, 0, 1));

    // The climb destination (0, 0, 2) is occupied by the rock, and the flat
    // target is solid ground, so the step changes nothing.
    CHECK(rules::step(puzzle, state, MoveDirection::Left) == state);
}

void testPlayerRefusesToWalkIntoTheVoid()
{
    TEST("playerRefusesToWalkIntoTheVoid");
    const Puzzle puzzle = makePuzzle({
        { ".  " },
        { "C  " },
    });
    const GameState initial = rules::initialState(puzzle);
    CHECK(rules::step(puzzle, initial, MoveDirection::Right) == initial);
    CHECK(rules::step(puzzle, initial, MoveDirection::Left) == initial);

    GameState slipping = initial;
    slipping.players[0].sliding = MoveDirection::Right;
    const GameState fallen = rules::step(puzzle, slipping);
    CHECK(fallen.players[0].cell == cell(1, 0, 0));
    CHECK(fallen.players[0].dead);
    CHECK(!fallen.players[0].drowned);
    slipping.players[0].sliding = MoveDirection::Left;
    const GameState outside = rules::step(puzzle, slipping);
    CHECK(outside.players[0].cell == cell(-1, 0, 0));
    CHECK(outside.players[0].dead);
    CHECK(!outside.players[0].drowned);
}

void testPushBeyondEveryBoardEdgeFallsIntoAir()
{
    TEST("pushing blocks and enemies beyond every board edge drops them into air");
    for (const auto direction : { MoveDirection::Up, MoveDirection::Down,
             MoveDirection::Left, MoveDirection::Right }) {
        for (const char unit : { 'R', 'N' }) {
            Puzzle::LayerRows layers { { "...", "...", "..." }, { "   ", " C ", "   " } };
            const auto start = rules::movementTarget(cell(1, 1, 1), direction);
            layers[1][start.y][start.x] = unit;
            const auto puzzle = makePuzzle(layers);
            const auto before = rules::initialState(puzzle);
            const auto after = rules::step(puzzle, before, direction);
            auto destination = rules::movementTarget(start, direction);
            destination.z = 0;
            CHECK(after.players[0].cell == start);
            CHECK(!after.players[0].dead);
            if (unit == 'R') {
                CHECK(after.movables[0].cell == destination);
                CHECK(after.movables[0].dead);
                CHECK(!after.movables[0].fallen);
            } else {
                CHECK(after.enemies[0].cell == destination);
                CHECK(after.enemies[0].dead);
                CHECK(!after.enemies[0].fallen);
            }
            auto restored = after;
            StateDelta::between(before, after).inverted().applyTo(restored);
            CHECK(restored == before);
        }
    }
}

void testSupportedDropIsStillAllowed()
{
    TEST("supportedDropIsStillAllowed");
    // Stepping off a raised platform is fine when the landing column has
    // real support further down.
    const Puzzle puzzle = makePuzzle({
        { "..." },
        { ".. " },
        { "C  " },
    });
    GameState state = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right);
    CHECK(state.players[0].cell == cell(1, 0, 2));
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(2, 0, 1));
    CHECK(!state.players[0].dead);
}

void testPushIntoVoidRespectsCapacity()
{
    TEST("pushIntoVoidRespectsCapacity");
    const Puzzle rock = makePuzzle({ { "..  " }, { "CR  " } });
    const GameState shovedRock = rules::step(rock, rules::initialState(rock), MoveDirection::Right);
    CHECK(shovedRock.players[0].cell == cell(1, 0, 1));
    CHECK(shovedRock.movables[0].cell == cell(2, 0, 0));
    CHECK(shovedRock.movables[0].dead);
    CHECK(!shovedRock.movables[0].fallen);

    const Puzzle enemy = makePuzzle({ { "..  " }, { "CN  " } });
    const GameState shovedEnemy = rules::step(enemy, rules::initialState(enemy), MoveDirection::Right);
    CHECK(shovedEnemy.players[0].cell == cell(1, 0, 1));
    CHECK(shovedEnemy.enemies[0].cell == cell(2, 0, 0));
    CHECK(shovedEnemy.enemies[0].dead);
    CHECK(!shovedEnemy.enemies[0].fallen);

    for (const auto hero : { CharacterType::Rogue, CharacterType::Knight }) {
        const Puzzle chain = makePuzzle({ { "... " }, { "CRR " } }, hero);
        const GameState before = rules::initialState(chain);
        const GameState after = rules::step(chain, before, MoveDirection::Right);
        if (hero == CharacterType::Rogue) {
            CHECK(after == before);
        } else {
            CHECK(after.players[0].cell == cell(1, 0, 1));
            CHECK(after.movables[0].cell == cell(2, 0, 1));
            CHECK(after.movables[1].cell == cell(3, 0, 0));
            CHECK(after.movables[1].dead);
        }
    }
}

void testConveyorCanCarryRiderIntoVoid()
{
    TEST("conveyorCanCarryRiderIntoVoid");
    const Puzzle puzzle = makePuzzle({
        { "...  " },
        { "C>>  " },
    });
    auto before = rules::initialState(puzzle);
    before.movables.push_back({ .id = 30, .type = TileType::Rock, .cell = cell(2, 0, 1) });
    const GameState after = rules::step(puzzle, before);
    CHECK(after.movables[0].cell == cell(3, 0, 0));
    CHECK(after.movables[0].dead);
    CHECK(!after.movables[0].fallen);
}

void testConveyorCarriesPlayer()
{
    TEST("conveyorCarriesPlayer");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "C>> " },
    });
    GameState state = rules::initialState(puzzle);
    state.players[0].cell = cell(1, 0, 1); // standing on the first belt
    CHECK(rules::hasPendingMotion(puzzle, state));

    // Without input the belt carries the player; direct input overrides it.
    const GameState carried = rules::step(puzzle, state);
    CHECK(carried.players[0].cell == cell(2, 0, 1));

    const GameState steered = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(steered.players[0].cell == cell(0, 0, 1));
}

void testFastConveyorRate()
{
    TEST("fastConveyorRate");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "C>>R " },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(1, 0, 1);

    // At two tiles per step the belt carries the rock across both belt cells
    // in a single step; it stops once carried onto plain ground.
    rules::StepRates rates;
    rates.conveyor = 2;
    state = rules::step(puzzle, state, std::nullopt, rates);
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(!rules::hasPendingMotion(puzzle, state));
}

void testFastPlayerRate()
{
    TEST("fastPlayerRate");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "C    " },
    });
    rules::StepRates rates;
    rates.playerMove = 2;
    const GameState moved = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right, rates);
    CHECK(moved.players[0].cell == cell(2, 0, 1));

    // A fast player shoves a pushable along, one push per micro-step.
    const Puzzle pushPuzzle = makePuzzle({
        { "....." },
        { "CR   " },
    });
    const GameState pushed = rules::step(pushPuzzle, rules::initialState(pushPuzzle), MoveDirection::Right, rates);
    CHECK(pushed.players[0].cell == cell(2, 0, 1));
    CHECK(pushed.movables[0].cell == cell(3, 0, 1));
}

void testFastSlideRate()
{
    TEST("fastSlideRate");
    const Puzzle puzzle = makePuzzle({
        { "......" },
        { "CI   #" },
    });
    rules::StepRates rates;
    rates.slide = 2;
    GameState state = rules::initialState(puzzle);

    // The push spends the ice's first tile; its fresh momentum spends the
    // second within the same step (budgets follow the current source).
    state = rules::step(puzzle, state, MoveDirection::Right, rates);
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(state.movables[0].sliding == MoveDirection::Right);

    // Two more tiles of slide; the wall is next, so momentum ends.
    state = rules::step(puzzle, state, std::nullopt, rates);
    CHECK(state.movables[0].cell == cell(4, 0, 1));
    CHECK(!state.movables[0].sliding);
    CHECK(!rules::hasPendingMotion(puzzle, state));
}

void testZeroRateFreezesSource()
{
    TEST("zeroRateFreezesSource");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "C> R " },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(1, 0, 1);

    // Conveyors at zero tiles per step carry nothing.
    rules::StepRates rates;
    rates.conveyor = 0;
    const GameState stepped = rules::step(puzzle, state, std::nullopt, rates);
    CHECK(stepped.movables[0].cell == cell(1, 0, 1));
    CHECK(stepped == state);
}

void testContestedConveyorDestinationBlocksEveryMover()
{
    TEST("contestedConveyorDestinationBlocksEveryMover");
    const Puzzle puzzle = makePuzzle({
        { "...", "..." },
        { "> <", "CRR" },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(0, 0, 1);
    state.movables[1].cell = cell(2, 0, 1);

    CHECK(rules::hasPendingMotion(puzzle, state));
    CHECK(rules::step(puzzle, state) == state);

    // Resolution must not depend on movable vector order.
    std::ranges::reverse(state.movables);
    CHECK(rules::step(puzzle, state) == state);
}

void testPlayerAndMovableContestingDestinationBothWait()
{
    TEST("playerAndMovableContestingDestinationBothWait");
    const Puzzle puzzle = makePuzzle({
        { "..", "..", ".." },
        { "> ", " ^", "CR" },
    });
    GameState state = rules::initialState(puzzle);
    state.players[0].cell = cell(0, 0, 1);
    state.movables[0].cell = cell(1, 1, 1);

    const GameState stepped = rules::step(puzzle, state);
    CHECK(stepped.players[0].cell == state.players[0].cell);
    CHECK(stepped.movables[0].cell == state.movables[0].cell);
}

void testConveyorChainMovesIntoVacatedCells()
{
    TEST("conveyorChainMovesIntoVacatedCells");
    const Puzzle puzzle = makePuzzle({
        { "...", "..." },
        { ">> ", "CRR" },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(0, 0, 1);
    state.movables[1].cell = cell(1, 0, 1);

    const GameState stepped = rules::step(puzzle, state);
    CHECK(stepped.movables[0].cell == cell(1, 0, 1));
    CHECK(stepped.movables[1].cell == cell(2, 0, 1));
}

void testHeadOnSlidesStopWithoutOverlap()
{
    TEST("headOnSlidesStopWithoutOverlap");
    const Puzzle puzzle = makePuzzle({
        { "...", "..." },
        { "   ", "CRR" },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(0, 0, 1);
    state.movables[0].sliding = MoveDirection::Right;
    state.movables[1].cell = cell(2, 0, 1);
    state.movables[1].sliding = MoveDirection::Left;

    const GameState stepped = rules::step(puzzle, state);
    CHECK(stepped.movables[0].cell == cell(0, 0, 1));
    CHECK(stepped.movables[1].cell == cell(2, 0, 1));
    CHECK(!stepped.movables[0].sliding);
    CHECK(!stepped.movables[1].sliding);
    CHECK(!rules::hasPendingMotion(puzzle, stepped));
}

void testEveryLinkedPressurePlateMustHaveLiveOccupant()
{
    TEST("everyLinkedPressurePlateMustHaveLiveOccupant");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "....." },
            { "PPC G" },
        },
        .gates = { Puzzle::Gate {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(0, 0, 1), cell(1, 0, 1) },
        } },
    }, "multi-plate gate");
    GameState state = rules::initialState(puzzle);
    CHECK(!rules::isGateOpen(puzzle, state, puzzle.gates().front()));

    state.players[0].cell = cell(1, 0, 1);
    state.movables.push_back({
        .id = 99,
        .type = TileType::Rock,
        .cell = cell(0, 0, 1),
    });
    CHECK(rules::isGateOpen(puzzle, state, puzzle.gates().front()));

    state.movables[0].fallen = true;
    CHECK(!rules::isGateOpen(puzzle, state, puzzle.gates().front()));

    state.enemies.push_back({ .id = 100, .cell = cell(0, 0, 1) });
    CHECK(rules::isGateOpen(puzzle, state, puzzle.gates().front()));

    const Puzzle noLinks = Puzzle::loadFromDefinition({
        .layers = {
            { "..." },
            { "C G" },
        },
        .gates = { Puzzle::Gate { .cell = cell(2, 0, 1) } },
    }, "unlinked gate");
    CHECK(!rules::isGateOpen(
        noLinks, rules::initialState(noLinks), noLinks.gates().front()));
}

void testEveryMirrorOrientationReflectsBothWays()
{
    TEST("everyMirrorOrientationReflectsBothWays");
    struct Case {
        char mirror;
        GridPosition3 first;
        GridPosition3 firstExpected;
        GridPosition3 second;
        GridPosition3 secondExpected;
    };
    const std::vector<Case> cases {
        { '1', cell(2, 0, 1), cell(0, 2, 1), cell(0, 2, 1), cell(2, 0, 1) },
        { '2', cell(2, 0, 1), cell(4, 2, 1), cell(4, 2, 1), cell(2, 0, 1) },
        { '3', cell(2, 4, 1), cell(0, 2, 1), cell(0, 2, 1), cell(2, 4, 1) },
        { '4', cell(2, 4, 1), cell(4, 2, 1), cell(4, 2, 1), cell(2, 4, 1) },
    };

    for (const Case& test : cases) {
        std::vector<std::string> mirrorLayer(5, "     ");
        mirrorLayer[2][2] = test.mirror;
        mirrorLayer[static_cast<std::size_t>(test.first.y)]
            [static_cast<std::size_t>(test.first.x)] = 'C';
        const Puzzle puzzle = makePuzzle({
            { ".....", ".....", ".....", ".....", "....." },
            mirrorLayer,
        });
        GameState state = rules::initialState(puzzle);
        const GameState original = state;
        const std::optional<GameState> first = rules::activateMirrors(puzzle, state);
        CHECK(first.has_value());
        CHECK(first && first->players[0].cell == test.firstExpected);
        CHECK(state == original);

        state.players[0].cell = test.second;
        const std::optional<GameState> second = rules::activateMirrors(puzzle, state);
        CHECK(second.has_value());
        CHECK(second && second->players[0].cell == test.secondExpected);
    }
}

void testASwapNeedsItsGatesOpenBefore()
{
    TEST("aSwapNeedsItsGatesOpenBefore");
    // Where a swap leaves everyone, or nothing if it is refused.
    const auto swapped = [](const Puzzle& puzzle, const GameState& state)
        -> std::optional<std::vector<GridPosition3>> {
        const auto after = rules::activateMirrors(puzzle, state);
        const auto preview = rules::previewActivation(puzzle, state);
        const auto refused = rules::previewInvalidMirrors(puzzle, state);
        // What is shown is what happens.
        CHECK(after.has_value() == (preview && !preview->entities.empty()));
        CHECK(!after || (preview->after == *after && refused.entities.empty()));
        if (!after) return std::nullopt;
        CHECK(!rules::anyPlayerDead(*after));
        std::vector<GridPosition3> cells { after->players[0].cell };
        for (const auto& movable : after->movables) {
            if (tileTypeIsCrystal(movable.type)) cells.push_back(movable.cell);
        }
        return cells;
    };
    const auto at = [](const Puzzle& puzzle, GridPosition3 hero, std::vector<GridPosition3> crystals) {
        GameState state = rules::initialState(puzzle);
        state.players[0].cell = hero;
        std::size_t next = 0;
        for (auto& movable : state.movables) {
            if (tileTypeIsCrystal(movable.type)) movable.cell = crystals.at(next++);
        }
        return state;
    };
    using Cells = std::vector<GridPosition3>;

    {
        // Three crystals land on the three plates while the hero would land
        // behind the gate that they open: too late for the hero, so nobody goes.
        const Puzzle puzzle = Puzzle::loadFromDefinition(boardSketch::parse(
            "key c  crystal\n"
            "key a  magic mirror north-west\nkey b  magic mirror north-east\n"
            "key d  magic mirror south-west\nkey e  magic mirror south-east\n"
            "board\n"
            "###..C#####\n"
            "....c......\n"
            "...........\n"
            "~~~....~~~~\n"
            "~~~....~~~~\n"
            "P~~.ab.~~GE\n"
            "P~~.de.~~P~\n"
            "~~~....~~~~\n"
            "...........\n"
            "...........\n"
            "....cc.....\n"), "opened by the swap");
        const GameState start = rules::initialState(puzzle);
        CHECK(!rules::isGateOpen(puzzle, start, puzzle.gates().front()));
        CHECK(!swapped(puzzle, start));
    }

    const std::string keys = "key c  crystal\n"
        "key m  magic mirror north-west\nkey M  magic mirror north-east\nboard\n";
    const std::string above = "....C....\n.........\n......c..\n.........\n";
    const auto board = [&](const char* row) {
        return Puzzle::loadFromDefinition(boardSketch::parse(keys + above + row), row);
    };
    {
        const Puzzle puzzle = board("E.G.m.M.P\n");
        const GameState start = rules::initialState(puzzle);
        const int z = start.players[0].cell.z;
        const GridPosition3 heroNear { 4, 0, z }, heroFar { 0, 4, z };
        const GridPosition3 crystalNear { 6, 2, z }, crystalFar { 8, 4, z };
        CHECK(!swapped(puzzle, start));
        // The gate is open before and closed after, which is enough.
        CHECK(swapped(puzzle, at(puzzle, heroFar, { crystalFar })) == Cells({ heroNear, crystalNear }));
        CHECK(swapped(puzzle, at(puzzle, heroNear, { crystalFar })) == Cells({ heroFar, crystalNear }));
        // No mirror sees the hero behind the closed gate, so only the crystal
        // goes, though it opens the gate.
        CHECK(swapped(puzzle, at(puzzle, heroFar, { crystalNear })) == Cells({ heroFar, crystalFar }));

        // Nothing opens the gate, so the hero is held back and the swap with it.
        const GameState alone = at(puzzle, heroNear, { { 5, 1, z } });
        CHECK(!swapped(puzzle, alone));
        const auto refused = rules::previewInvalidMirrors(puzzle, alone);
        CHECK(refused.entities.size() == 1 && refused.entities[0].player &&
            refused.entities[0].destination == heroFar && !refused.beamSegments.empty());
        // Behind the closed gate no mirror sees the hero.
        CHECK(!swapped(puzzle, at(puzzle, heroFar, { { 5, 1, z } })));
        CHECK(rules::previewInvalidMirrors(puzzle, at(puzzle, heroFar, { { 5, 1, z } })).entities.empty());
    }
    {
        // Both plates are needed, and one is where the hero would land.
        const Puzzle puzzle = board("P.G.m.M.P\nE........\n");
        const GameState start = rules::initialState(puzzle);
        const int z = start.players[0].cell.z;
        CHECK(!swapped(puzzle, start));
        CHECK(swapped(puzzle, at(puzzle, { 0, 4, z }, { { 6, 2, z } })) ==
            Cells({ { 0, 4, z }, { 8, 4, z } }));
    }
    {
        // Into the gate itself.
        const Puzzle puzzle = board("G...m.M.P\nE........\n");
        const GameState start = rules::initialState(puzzle);
        const int z = start.players[0].cell.z;
        CHECK(!swapped(puzzle, start));
        CHECK(!swapped(puzzle, at(puzzle, { 4, 0, z }, { { 5, 1, z } })));
    }
    {
        // A wall behind the gate is still a wall.
        const Puzzle puzzle = board("E#G.m.M.P\n");
        CHECK(!swapped(puzzle, rules::initialState(puzzle)));
    }
}

void testPlainMirrorsReflectNothingOnActivate()
{
    TEST("plainMirrorsReflectNothingOnActivate");
    // The two cells each magic mirror reflects a hero between, as in the
    // test above. A plain mirror facing the same corner leaves the hero in
    // both, and has no reflection to warn about either.
    struct Case {
        TileType mirror;
        GridPosition3 first;
        GridPosition3 second;
    };
    const std::vector<Case> cases {
        { TileType::MagicMirrorNorthWest, cell(2, 0, 1), cell(0, 2, 1) },
        { TileType::MagicMirrorNorthEast, cell(2, 0, 1), cell(4, 2, 1) },
        { TileType::MagicMirrorSouthWest, cell(2, 4, 1), cell(0, 2, 1) },
        { TileType::MagicMirrorSouthEast, cell(2, 4, 1), cell(4, 2, 1) },
    };
    for (const Case& test : cases) {
        const TileType plain = plainMirrorTileFor(test.mirror);
        CHECK(tileTypeIsPlainMirror(plain));
        CHECK(!tileTypeIsMagicMirror(plain));
        CHECK(tileTypeIsMirror(plain));
        CHECK(magicMirrorTileFor(plain) == test.mirror);
        for (const bool crystal : { false, true }) {
            std::vector<std::string> mirrorLayer(5, "     ");
            mirrorLayer[2][2] = tileTypeToChar(plain);
            mirrorLayer[static_cast<std::size_t>(test.first.y)]
                [static_cast<std::size_t>(test.first.x)] = 'C';
            if (crystal) {
                mirrorLayer[static_cast<std::size_t>(test.second.y)]
                    [static_cast<std::size_t>(test.second.x)] =
                        tileTypeToChar(TileType::Crystal);
            }
            const Puzzle puzzle = makePuzzle({
                { ".....", ".....", ".....", ".....", "....." },
                mirrorLayer,
            });
            GameState state = rules::initialState(puzzle);
            CHECK(rules::mirrorTileAt(puzzle, state, cell(2, 2, 1)) == plain);
            CHECK(!rules::magicMirrorTileAt(puzzle, state, cell(2, 2, 1)));
            CHECK(!rules::previewMirrorActivation(puzzle, state));
            CHECK(!rules::activateMirrors(puzzle, state));
            CHECK(!rules::activate(puzzle, state));
            const auto invalid = rules::previewInvalidMirrors(puzzle, state);
            CHECK(invalid.entities.empty());
            CHECK(invalid.beamSegments.empty());

            // The other way round.
            state.players[0].cell = test.second;
            for (GameState::Movable& movable : state.movables) {
                if (tileTypeIsCrystal(movable.type)) {
                    movable.cell = test.first;
                }
            }
            CHECK(!rules::previewMirrorActivation(puzzle, state));
            CHECK(!rules::activateMirrors(puzzle, state));
            CHECK(rules::previewInvalidMirrors(puzzle, state).entities.empty());
        }
        // The magic mirror the plain one was made from still answers both.
        CHECK(rules::mirrorFaces(plain).has_value());
        const auto plainFaces = rules::mirrorFaces(plain);
        const auto magicFaces = rules::mirrorFaces(test.mirror);
        CHECK(plainFaces && magicFaces &&
            plainFaces->first == magicFaces->first &&
            plainFaces->second == magicFaces->second);
    }
}

void testPlainMirrorKeepsItsKindThroughPushesAndTurns()
{
    TEST("plainMirrorKeepsItsKindThroughPushesAndTurns");
    for (const TileType type : { TileType::PlainMirrorNorthWest,
             TileType::PlainMirrorNorthEast, TileType::PlainMirrorSouthWest,
             TileType::PlainMirrorSouthEast }) {
        // Turning is the magic mirror's turning, kind for kind.
        for (int turns = -4; turns <= 4; ++turns) {
            CHECK(rotateTileType(type, turns) == plainMirrorTileFor(
                rotateTileType(magicMirrorTileFor(type), turns)));
            CHECK(rotateTileType(type, turns) == plainMirrorTileFor(
                rotateTileType(magicMirrorTileFor(type), turns)));
        }
        CHECK(tileTypeQuarterTurns(type) ==
            tileTypeQuarterTurns(magicMirrorTileFor(type)));
        CHECK(tileTypeIsMovableObject(type));
        CHECK(tileTypeOccupiesBoardCell(type));
        CHECK(!tileTypeIsOrganic(type));

        std::string row = "C";
        row += tileTypeToChar(type);
        row += "  #";
        const Puzzle puzzle = Puzzle::loadFromLayers(
            { { "....." }, { row } }, "pushable plain mirror");
        GameState before = rules::initialState(puzzle);
        CHECK(before.movables.size() == 1);
        CHECK(before.movables[0].type == type);
        before.movables[0].quarterTurns = 1;
        const GameState pushed = rules::step(puzzle, before, MoveDirection::Right);
        CHECK(pushed.players[0].cell == cell(1, 0, 1));
        CHECK(pushed.movables[0].cell == cell(2, 0, 1));
        CHECK(rules::mirrorTileAt(puzzle, pushed, cell(2, 0, 1)) ==
            rotateTileType(type, 1));
        CHECK(!rules::magicMirrorTileAt(puzzle, pushed, cell(2, 0, 1)));
        const StateDelta delta = StateDelta::between(before, pushed);
        GameState undone = pushed;
        delta.inverted().applyTo(undone);
        CHECK(undone == before);
    }
    CHECK(rotateTileType(TileType::PlainMirrorSouthWest, 1) ==
        TileType::PlainMirrorNorthWest);
    CHECK(rotateTileType(TileType::PlainMirrorNorthWest, -1) ==
        TileType::PlainMirrorSouthWest);

    // A rotator plate turns a plain mirror as it turns a magic one.
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { ".....", ".....", ".....", ".....", "....." },
            { "P C  ", "     ", std::string("  ") +
                tileTypeToChar(TileType::PlainMirrorNorthWest) + "  ",
                "     ", "     " },
        },
        .rotators = { Puzzle::Rotator {
            .cell = cell(2, 2, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
        .plates = { Puzzle::Plate {
            .cell = cell(2, 2, 1),
            .tile = TileType::RotatorClockwise,
        } },
    }, "plain mirror on rotator");
    GameState state = rules::initialState(puzzle);
    state = rules::step(puzzle, state, MoveDirection::Left);
    state = rules::step(puzzle, state, MoveDirection::Left);
    CHECK(rules::mirrorQuarterTurnsAt(state, cell(2, 2, 1)) == 1);
    CHECK(rules::mirrorTileAt(puzzle, state, cell(2, 2, 1)) ==
        TileType::PlainMirrorNorthEast);
}

void testPlainMirrorTurnsAMagicMirrorsReflection()
{
    TEST("plainMirrorTurnsAMagicMirrorsReflection");
    // The board of the chained reflection: a hero sent east into one magic
    // mirror, down into a second, and on to the far side.
    const std::vector<std::string> ground {
        "................", "................", "................", "................" };
    const Puzzle chained = makePuzzle({
        ground,
        { "                ", "C       3       ", "        2       ", "                " },
    });
    CHECK(rules::activateMirrors(chained, rules::initialState(chained)).has_value());

    // A plain mirror as the second turns the reflection, as it does light.
    std::string relay = "        2       ";
    relay[8] = tileTypeToChar(TileType::PlainMirrorNorthEast);
    const Puzzle turned = makePuzzle({
        ground,
        { "                ", "C       3       ", relay, "                " },
    });
    const auto sent = rules::activateMirrors(turned, rules::initialState(turned));
    CHECK(sent && sent->players.size() == 1);
    CHECK(sent && sent->players[0].cell == cell(15, 2, 1));

    // Between a hero and a magic mirror it hides the one from the other,
    // whichever way it faces, and is not itself reflected.
    for (const TileType plain : { TileType::PlainMirrorNorthWest,
             TileType::PlainMirrorNorthEast, TileType::PlainMirrorSouthWest,
             TileType::PlainMirrorSouthEast }) {
        std::string row = "C   3  ";
        row[2] = tileTypeToChar(plain);
        const Puzzle hidden = makePuzzle({
            { ".......", ".......", "......." },
            { "       ", row, "       " },
        });
        const GameState before = rules::initialState(hidden);
        CHECK(!rules::previewMirrorActivation(hidden, before));
        CHECK(!rules::activateMirrors(hidden, before));
        CHECK(rules::previewInvalidMirrors(hidden, before).entities.empty());
    }

    // Beyond the reflected cell it changes nothing.
    const Puzzle clear = makePuzzle({
        { ".......", ".......", ".......", ".......", ".......", ".......", "......." },
        { "       ", "C   3  ", "       ", "       ", "       ", "       ",
            std::string("    ") + tileTypeToChar(TileType::PlainMirrorNorthWest) + "  " },
    });
    const auto reflected = rules::activateMirrors(clear, rules::initialState(clear));
    CHECK(reflected && reflected->players[0].cell == cell(4, 5, 1));
}

Puzzle makeCrystalMirrorPuzzle(std::vector<std::vector<std::string>> layers)
{
    for (auto& layer : layers)
        for (auto& row : layer)
            for (char& token : row)
                if (token == 'R') token = tileTypeToChar(TileType::Crystal);
    return makePuzzle(layers);
}

void testMirrorsOnlyReflectOrganicMovables()
{
    TEST("mirrorsOnlyReflectOrganicMovables");
    for (const auto& definition : tileTypeDefinitions()) {
        const TileType type = definition.type;
        if (!tileTypeIsMovableObject(type)) {
            continue;
        }
        // One in crystal is seen from behind only, and this mirror looks at its top.
        const bool seen = tileTypeIsOrganic(type) && type != TileType::CrystalMagicMirrorNorthWest &&
            type != TileType::CrystalMagicMirrorNorthEast;
        for (const bool blockedOutput : { false, true }) {
            std::vector<std::vector<std::string>> layers {
                { ".....", ".....", ".....", ".....", "....." },
                { "C    ", "     ", "  3  ", "     ", "     " },
            };
            layers[1][3][2] = tileTypeToChar(type);
            if (blockedOutput) {
                layers[1][2][1] = '#';
            }
            const auto puzzle = makePuzzle(layers);
            const auto before = rules::initialState(puzzle);
            const auto preview = rules::previewMirrorActivation(puzzle, before);
            const auto after = rules::activateMirrors(puzzle, before);
            const auto invalid = rules::previewInvalidMirrors(puzzle, before);
            if (seen && !blockedOutput) {
                CHECK(preview && preview->entities.size() == 1);
                CHECK(preview && preview->after.movables[1].cell == cell(1, 2, 1));
                CHECK(preview && after && preview->after == *after);
            } else {
                CHECK(!preview);
                CHECK(!after);
            }
            if (seen && blockedOutput) {
                CHECK(invalid.entities.size() == 1);
                CHECK(!invalid.beamSegments.empty());
            } else {
                CHECK(invalid.entities.empty());
                CHECK(invalid.beamSegments.empty());
            }
            CHECK(rules::invalidMirrorBeamSegments(puzzle, before) == invalid.beamSegments);
        }
    }
}

void testMirrorsReflectEveryHeroCharacter()
{
    TEST("mirrorsReflectEveryHeroCharacter");
    for (const auto character : { CharacterType::Lorekeeper, CharacterType::Rogue,
             CharacterType::Knight, CharacterType::Thief, CharacterType::Witch,
             CharacterType::Bard, CharacterType::Cleric, CharacterType::Ranger,
             CharacterType::Druid }) {
        std::vector<std::vector<std::string>> layers {
            { ".....", ".....", ".....", ".....", "....." },
            { "     ", "     ", "  3  ", "     ", "     " },
        };
        layers[1][3][2] = tileTypeToChar(character == CharacterType::Lorekeeper
            ? TileType::Player : startTileForCharacter(character));
        const auto puzzle = makePuzzle(layers, character);
        const auto before = rules::initialState(puzzle);
        const auto preview = rules::previewMirrorActivation(puzzle, before);
        CHECK(preview && preview->entities.size() == 1);
        CHECK(preview && preview->entities[0].player);
        CHECK(preview && preview->after.players[0].cell == cell(1, 2, 1));
        CHECK(preview && preview->after.players[0].character == character);
        const auto after = rules::activateMirrors(puzzle, before);
        CHECK(preview && after && preview->after == *after);
        CHECK(rules::previewInvalidMirrors(puzzle, before).entities.empty());
        CHECK(rules::invalidMirrorBeamSegments(puzzle, before).empty());
    }
}

void testNonOrganicMovablesStillOccludeMirrorRays()
{
    TEST("nonOrganicMovablesStillOccludeMirrorRays");
    for (const auto& definition : tileTypeDefinitions()) {
        const TileType blocker = definition.type;
        // A magic mirror in the way passes the reflection on, a plain one turns it,
        // and a pad lies under it.
        if (!tileTypeIsMovableObject(blocker) || blocker == TileType::LilyPad || tileTypeIsOrganic(blocker) ||
            tileTypeIsMagicMirror(blocker) || tileTypeIsPlainMirror(blocker)) {
            continue;
        }
        for (const bool blockOutput : { false, true }) {
            std::vector<std::vector<std::string>> layers {
                { ".....", ".....", ".....", ".....", "....." },
                { "C    ", "     ", "  3  ", "     ", "     " },
            };
            layers[1][4][2] = tileTypeToChar(TileType::Crystal);
            layers[1][blockOutput ? 2 : 3][blockOutput ? 1 : 2] = tileTypeToChar(blocker);
            const auto puzzle = makePuzzle(layers);
            const auto before = rules::initialState(puzzle);
            CHECK(!rules::previewMirrorActivation(puzzle, before));
            CHECK(!rules::activateMirrors(puzzle, before));
            CHECK(rules::previewInvalidMirrors(puzzle, before).entities.empty());
            CHECK(rules::invalidMirrorBeamSegments(puzzle, before).empty());
        }
    }
}

void testMirrorReflectsMovablesAndStopsAtNearestEntity()
{
    TEST("mirrorReflectsMovablesAndStopsAtNearestEntity");
    const Puzzle puzzle = makeCrystalMirrorPuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "C    ", "     ", "  3  ", "  R  ", "  I  " },
    });
    const GameState state = rules::initialState(puzzle);
    const std::optional<GameState> after = rules::activateMirrors(puzzle, state);

    CHECK(after.has_value());
    CHECK(after && after->players[0].cell == state.players[0].cell);
    CHECK(after && after->movables[1].type == TileType::Crystal);
    CHECK(after && after->movables[1].cell == cell(1, 2, 1));
    // The nearer rock occludes the ice on the same input ray.
    CHECK(after && after->movables[2].cell == cell(2, 4, 1));
}

void testMirrorOnlyReflectsClosestUnitAcrossBothRays()
{
    TEST("mirrorOnlyReflectsClosestUnitAcrossBothRays");
    struct Case {
        char mirror;
        GridPosition first;
        GridPosition second;
    };
    const std::array cases {
        Case { '1', { 0, -1 }, { -1, 0 } },
        Case { '2', { 0, -1 }, { 1, 0 } },
        Case { '3', { 0, 1 }, { -1, 0 } },
        Case { '4', { 0, 1 }, { 1, 0 } },
    };
    for (const Case& test : cases) {
        for (bool reverse : { false, true }) {
            const GridPosition input = reverse ? test.second : test.first;
            const GridPosition output = reverse ? test.first : test.second;
            const GridPosition3 near = cell(2 + input.x, 2 + input.y, 1);
            const GridPosition3 far = cell(2 + output.x * 2, 2 + output.y * 2, 1);
            const GridPosition3 destination = cell(2 + output.x, 2 + output.y, 1);
            std::vector<std::string> units(5, "     ");
            units[2][2] = test.mirror;
            units[static_cast<std::size_t>(near.y)]
                [static_cast<std::size_t>(near.x)] = 'C';
            units[static_cast<std::size_t>(far.y)]
                [static_cast<std::size_t>(far.x)] = 'R';
            const Puzzle puzzle = makeCrystalMirrorPuzzle({
                { ".....", ".....", ".....", ".....", "....." }, units,
            });
            GameState state = rules::initialState(puzzle);
            const auto rock = std::find_if(state.movables.begin(), state.movables.end(),
                [](const auto& movable) { return movable.type == TileType::Crystal; });
            CHECK(rock != state.movables.end());
            if (rock == state.movables.end()) {
                continue;
            }
            const auto rockIndex = static_cast<std::size_t>(rock - state.movables.begin());
            const auto preview = rules::previewMirrorActivation(puzzle, state);
            CHECK(preview && preview->entities.size() == 1);
            CHECK(preview && preview->entities[0].player);
            CHECK(preview && preview->after.players[0].cell == destination);
            CHECK(preview && preview->after.movables[rockIndex].cell == far);
            const auto after = rules::activateMirrors(puzzle, state);
            CHECK(preview && after && preview->after == *after);
            CHECK(rules::invalidMirrorBeamSegments(puzzle, state).empty());

            // Selection depends on distance rather than player priority.
            state.players[0].cell = far;
            rock->cell = near;
            const auto rockPreview = rules::previewMirrorActivation(puzzle, state);
            CHECK(rockPreview && rockPreview->entities.size() == 1);
            CHECK(rockPreview && !rockPreview->entities[0].player);
            CHECK(rockPreview && rockPreview->after.players[0].cell == far);
            CHECK(rockPreview && rockPreview->after.movables[rockIndex].cell == destination);
            CHECK(rules::invalidMirrorBeamSegments(puzzle, state).empty());
        }
    }
}

void testMirrorEquallyCloseUnitsConflict()
{
    TEST("mirrorEquallyCloseUnitsConflict");
    const Puzzle puzzle = makeCrystalMirrorPuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "R 3  ", "     ", "  C  " },
    });
    const GameState state = rules::initialState(puzzle);
    const auto preview = rules::previewMirrorActivation(puzzle, state);
    CHECK(!preview);
    CHECK(!rules::activateMirrors(puzzle, state));
    CHECK(!rules::invalidMirrorBeamSegments(puzzle, state).empty());
    const auto invalid = rules::previewInvalidMirrors(puzzle, state);
    CHECK(invalid.entities.size() == 2);
    CHECK(!invalid.beamSegments.empty());
    CHECK(std::ranges::any_of(invalid.entities, [](const auto& entity) {
        return entity.player && entity.playerIndex == 0 &&
            entity.start == cell(2, 4, 1) && entity.destination == cell(0, 2, 1);
    }));
    CHECK(std::ranges::any_of(invalid.entities, [](const auto& entity) {
        return !entity.player && !entity.enemy && entity.movableIndex == 0 &&
            entity.start == cell(0, 2, 1) && entity.destination == cell(2, 4, 1);
    }));
    CHECK(state.players[0].cell == cell(2, 4, 1));
    CHECK(state.movables[0].cell == cell(0, 2, 1));
}

void testInvalidMirrorBeamPreviewsCoverSightlinesAndDestinations()
{
    TEST("invalidMirrorBeamPreviewsCoverSightlinesAndDestinations");
    const std::vector<std::vector<std::vector<std::string>>> cases {
        // A wall blocks the incoming sightline from the hero to the mirror.
        { { ".....", ".....", ".....", ".....", "....." },
            { "     ", "     ", "  3  ", "  #  ", "  C  " } },
        // A wall blocks the reflected path rather than hiding the source.
        { { ".....", ".....", ".....", ".....", "....." },
            { "     ", "     ", " #3  ", "     ", "  C  " } },
        // The path is clear, but the reflected destination has no support.
        { { ".....", ".....", " ....", ".....", "....." },
            { "     ", "     ", "  3  ", "     ", "  C  " } },
    };
    for (const auto& layers : cases) {
        const Puzzle puzzle = makePuzzle(layers);
        const GameState state = rules::initialState(puzzle);
        CHECK(!rules::previewMirrorActivation(puzzle, state));
        CHECK(!rules::activateMirrors(puzzle, state));
        const auto invalid = rules::previewInvalidMirrors(puzzle, state);
        if (&layers == &cases.front()) {
            CHECK(invalid.entities.empty());
            CHECK(invalid.beamSegments.empty());
            continue;
        }
        CHECK(!rules::invalidMirrorBeamSegments(puzzle, state).empty());
        CHECK(invalid.entities.size() == 1);
        CHECK(!invalid.beamSegments.empty());
        if (invalid.entities.size() == 1) {
            CHECK(invalid.entities[0].player);
            CHECK(invalid.entities[0].playerIndex == 0);
            CHECK(invalid.entities[0].start == cell(2, 4, 1));
            CHECK(invalid.entities[0].destination == cell(0, 2, 1));
            CHECK(!invalid.entities[0].beamSegments.empty());
            CHECK(!invalid.entities[0].fallen);
        }
        CHECK(state.players[0].cell == cell(2, 4, 1));
    }

    const Puzzle clear = makeCrystalMirrorPuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "  3  ", "     ", "  C  " },
    });
    const GameState state = rules::initialState(clear);
    CHECK(rules::previewMirrorActivation(clear, state).has_value());
    CHECK(rules::invalidMirrorBeamSegments(clear, state).empty());
    const auto validDiagnostics = rules::previewInvalidMirrors(clear, state);
    CHECK(validDiagnostics.beamSegments.empty());
    CHECK(validDiagnostics.entities.empty());
}

void testMirrorClosestEnemyAndInactiveUnits()
{
    TEST("mirrorClosestEnemyAndInactiveUnits");
    const Puzzle puzzle = makeCrystalMirrorPuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", " N3  ", "     ", "  C  " },
    });
    GameState state = rules::initialState(puzzle);
    const auto preview = rules::previewMirrorActivation(puzzle, state);
    CHECK(preview && preview->entities.size() == 1);
    CHECK(preview && preview->entities[0].enemy);
    CHECK(preview && preview->after.enemies[0].cell == cell(2, 3, 1));
    CHECK(preview && preview->after.players[0].cell == cell(2, 4, 1));

    for (bool fallen : { false, true }) {
        state.enemies[0].dead = !fallen;
        state.enemies[0].fallen = fallen;
        const auto playerPreview = rules::previewMirrorActivation(puzzle, state);
        CHECK(playerPreview && playerPreview->entities.size() == 1);
        CHECK(playerPreview && playerPreview->entities[0].player);
        CHECK(playerPreview && playerPreview->after.players[0].cell == cell(0, 2, 1));
    }
}

void testMirrorClosestUnitUsesPortalRayDistance()
{
    TEST("mirrorClosestUnitUsesPortalRayDistance");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { ".........", ".........", ".........", ".........", "........." },
            { " C       ", "         ", "         ", " 2o      ", "       q " },
        },
        .portals = {
            { .cell = cell(2, 3, 1), .color = { 1, 0, 0 } },
            { .cell = cell(7, 4, 1), .color = { 1, 0, 0 } },
        },
    }, "closest mirror unit through portal");
    GameState state = rules::initialState(puzzle);
    state.movables.push_back({
        .id = 99, .type = TileType::Crystal, .cell = cell(7, 4, 1),
    });
    const auto preview = rules::previewMirrorActivation(puzzle, state);
    // The distant portal exit is two ray steps away; the hero is three.
    CHECK(preview && preview->entities.size() == 1);
    CHECK(preview && !preview->entities[0].player);
    CHECK(preview && preview->entities[0].movableIndex == state.movables.size() - 1);
    CHECK(preview && preview->after.movables.back().cell == cell(1, 1, 1));
    CHECK(preview && preview->after.players[0].cell == state.players[0].cell);
}

void testMirrorReflectsEnemiesAsMovableEntities()
{
    TEST("mirrorReflectsEnemiesAsMovableEntities");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "C    ", "     ", "  3  ", "     ", "  N  " },
    });
    const GameState state = rules::initialState(puzzle);
    const std::optional<rules::MirrorActivationPreview> preview =
        rules::previewMirrorActivation(puzzle, state);

    CHECK(preview.has_value());
    CHECK(preview && preview->after.enemies[0].cell == cell(0, 2, 1));
    CHECK(preview && preview->entities.size() == 1);
    CHECK(preview && preview->entities[0].enemy);
    CHECK(preview && preview->entities[0].enemyIndex == 0);
}

void testMirrorChainsWithoutReusingAMirror()
{
    TEST("mirrorChainsConsumeDistanceAtEachReflector");
    const Puzzle puzzle = makePuzzle({
        { "................", "................", "................", "................" },
        { "                ", "C       3       ", "        2       ", "                " },
    });
    const GameState state = rules::initialState(puzzle);
    const auto preview = rules::previewMirrorActivation(puzzle, state);
    CHECK(preview && preview->entities.size() == 1);
    CHECK(preview && preview->entities[0].destination == cell(15, 2, 1));
    CHECK(preview && preview->entities[0].beamSegments.size() == 3);
    if (preview && preview->entities[0].beamSegments.size() == 3) {
        CHECK(preview->entities[0].beamSegments[0] ==
            (rules::MirrorBeamSegment { cell(0, 1, 1), cell(8, 1, 1) }));
        CHECK(preview->entities[0].beamSegments[1] ==
            (rules::MirrorBeamSegment { cell(8, 1, 1), cell(8, 2, 1) }));
        CHECK(preview->entities[0].beamSegments[2] ==
            (rules::MirrorBeamSegment { cell(8, 2, 1), cell(15, 2, 1) }));
    }
    const auto after = rules::activateMirrors(puzzle, state);
    CHECK(after && after->players[0].cell == cell(15, 2, 1));
    CHECK(preview && after && preview->after == *after);
    if (after) {
        const auto second = rules::previewMirrorActivation(puzzle, *after);
        CHECK(second && second->entities[0].destination == cell(2, 1, 1));
        const auto swapped = rules::activateMirrors(puzzle, *after);
        CHECK(swapped && swapped->players[0].cell == cell(2, 1, 1));
    }

    // A mirror visible from the endpoint, outside the travel path, cannot
    // start a new reflection with a fresh distance budget.
    const Puzzle outsidePath = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "    3", "     ", "    C" },
    });
    const auto endpoint = rules::previewMirrorActivation(
        outsidePath, rules::initialState(outsidePath));
    CHECK(endpoint && endpoint->entities[0].destination == cell(2, 2, 1));

    // An obstacle on a later leg keeps the geometric ghost and rejects execution.
    GameState blocked = state;
    blocked.movables.push_back({ .id = 99, .type = TileType::Rock,
        .cell = cell(12, 2, 1) });
    CHECK(!rules::activateMirrors(puzzle, blocked));
    const auto invalid = rules::previewInvalidMirrors(puzzle, blocked);
    CHECK(invalid.entities.size() == 1);
    CHECK(!invalid.entities.empty() && invalid.entities[0].destination == cell(15, 2, 1));
}

void testInvalidMirrorOutputRejectsWholeActivation()
{
    TEST("invalidMirrorOutputRejectsWholeActivation");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", " #3  ", "     ", "  C  " },
    });
    const GameState state = rules::initialState(puzzle);
    CHECK(!rules::activateMirrors(puzzle, state));
    CHECK(state.players[0].cell == cell(2, 4, 1));
}

void testMirrorCanTeleportPlayerIntoWater()
{
    TEST("mirrorCanTeleportPlayerIntoWater");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", "W....", ".....", "....." },
        { "     ", "     ", "  3  ", "     ", "  C  " },
    });
    const std::optional<GameState> after =
        rules::activateMirrors(puzzle, rules::initialState(puzzle));
    CHECK(after.has_value());
    CHECK(after && after->players[0].cell == cell(0, 2, 1));
    CHECK(after && after->players[0].dead);

    const std::optional<rules::MirrorActivationPreview> preview =
        rules::previewMirrorActivation(puzzle, rules::initialState(puzzle));
    CHECK(preview && preview->entities[0].fallen);
}

void testMirrorNoVisibilityIsNoOp()
{
    TEST("mirrorNoVisibilityIsNoOp");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "C    ", "     ", "  3  ", "     ", "     " },
    });
    CHECK(!rules::activateMirrors(puzzle, rules::initialState(puzzle)));
}

void testEquidistantMirrorsDuplicatePlayers()
{
    TEST("equidistantMirrorsDuplicatePlayers");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "  C  ", "     ", "  2  " },
    });
    const GameState state = rules::initialState(puzzle);
    const std::optional<rules::MirrorActivationPreview> preview =
        rules::previewMirrorActivation(puzzle, state);

    CHECK(preview.has_value());
    CHECK(preview && preview->after.players.size() == 2);
    CHECK(preview && preview->after.players[0].cell == cell(0, 0, 1));
    CHECK(preview && preview->after.players.size() == 2);
    CHECK(preview && preview->after.players[1].cell == cell(4, 4, 1));
    CHECK(preview && preview->after.players[1].controller ==
        preview->after.players[0].controller);
    CHECK(preview && preview->after.players[1].character ==
        preview->after.players[0].character);
    CHECK(preview && preview->entities.size() == 2);
    CHECK(preview && preview->entities[0].player);
    CHECK(preview && preview->entities[0].playerIndex == 0);
    CHECK(preview && preview->entities[0].reflectionIndex == 0);
    CHECK(preview && preview->entities[1].reflectionIndex == 1);
}

void testPlayerCopiesShareMovementAndCanDuplicateAgain()
{
    TEST("playerCopiesShareMovementAndCanDuplicateAgain");
    const Puzzle openPuzzle = makePuzzle({
        { ".....", ".....", "....." },
        { "C    ", "     ", "     " },
    });
    GameState state = rules::initialState(openPuzzle);
    state.players.push_back({ .cell = cell(0, 2, 1) });
    const GameState moved = rules::step(
        openPuzzle, state, MoveDirection::Right);
    CHECK(moved.players[0].cell == cell(1, 0, 1));
    CHECK(moved.players[1].cell == cell(1, 2, 1));

    const Puzzle mirrorPuzzle = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "  C  ", "     ", "  2  " },
    });
    GameState duplicated = rules::initialState(mirrorPuzzle);
    duplicated.players[0].cell = cell(4, 2, 1);
    duplicated.players.push_back({ .cell = cell(2, 2, 1) });
    const std::optional<GameState> duplicatedAgain =
        rules::activateMirrors(mirrorPuzzle, duplicated);
    CHECK(duplicatedAgain.has_value());
    CHECK(duplicatedAgain && duplicatedAgain->players.size() == 3);
}

void testMirrorClonesMoveIndependentlyAndMerge()
{
    TEST("mirrorClonesMoveIndependentlyAndMerge");
    const Puzzle puzzle = makePuzzle({
        { ".......", ".......", ".......", ".......", "......." },
        { "  3    ", "       ", "  C    ", "       ", "  2  # " },
    });
    const auto initial = rules::initialState(puzzle);
    const auto split = rules::activateMirrors(puzzle, initial);
    CHECK(split && split->players.size() == 2);
    if (!split || split->players.size() != 2) return;
    CHECK(split->players[0].id != split->players[1].id);
    CHECK(split->players[0].controller == split->players[1].controller);
    const auto right = rules::step(puzzle, *split, MoveDirection::Right);
    CHECK(right.players[0].cell == cell(1, 0, 1));
    CHECK(right.players[1].cell == cell(4, 4, 1));
    const auto left = rules::step(puzzle, *split, MoveDirection::Left);
    CHECK(left.players[0].cell == cell(0, 0, 1)); // It does not walk off the board.
    CHECK(!left.players[0].dead);
    CHECK(left.players[1].cell == cell(3, 4, 1));
    CHECK(!left.players[1].dead);
    const auto merged = rules::previewMirrorActivation(puzzle, *split);
    CHECK(merged && merged->after.players.size() == 1);
    CHECK(merged && merged->after.players[0].cell == cell(2, 2, 1));
    CHECK(merged && merged->after.players[0].id == initial.players[0].id);
    CHECK(merged && merged->after.players[0].controller == initial.players[0].controller);
    CHECK(merged && merged->entities.size() == 2);
    if (merged && merged->entities.size() == 2) {
        CHECK(merged->entities[0].resultIndex == 0);
        CHECK(merged->entities[1].resultIndex == 0);
    }
    CHECK(rules::previewInvalidMirrors(puzzle, *split).entities.empty());
    if (merged) {
        const auto splitAgain = rules::activateMirrors(puzzle, merged->after);
        CHECK(splitAgain && splitAgain->players.size() == 2);
    }
    auto unrelated = *split;
    unrelated.players[1].controller = 999;
    CHECK(!rules::activateMirrors(puzzle, unrelated));

    // Compacting the clone vector must retain an unrelated hero's identity.
    auto withBystander = *split;
    withBystander.players.push_back({ .id = 1000, .cell = cell(6, 2, 1),
        .controller = 1000 });
    const auto compacted = rules::previewMirrorActivation(puzzle, withBystander);
    CHECK(compacted && compacted->after.players.size() == 2);
    CHECK(compacted && compacted->after.players[1] == withBystander.players[2]);
}

void testEveryPlayerMustReachAnActiveEnd()
{
    TEST("everyPlayerMustReachAnActiveEnd");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "CE E" },
    });
    GameState state = rules::initialState(puzzle);
    state.players[0].cell = cell(1, 0, 1);
    state.players.push_back({ .cell = cell(3, 0, 1) });
    CHECK(rules::isAtUnlockedEnd(puzzle, state));

    state.players[0].cell = cell(2, 0, 1);
    CHECK(!rules::isAtUnlockedEnd(puzzle, state));
    state.players[1].cell = cell(3, 0, 1);
    state.players[1].dead = true;
    CHECK(!rules::isAtUnlockedEnd(puzzle, state));
}

void testEveryEndMustHoldAHero()
{
    TEST("everyEndMustHoldAHero");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "E C E" },
    });
    GameState state = rules::initialState(puzzle);
    state.players[0].cell = cell(0, 0, 1);
    CHECK(!rules::isAtUnlockedEnd(puzzle, state));
    state.players.push_back({ .cell = cell(4, 0, 1) });
    CHECK(rules::isAtUnlockedEnd(puzzle, state));
    // A block on an End does not count as holding it.
    const Puzzle blocked = makePuzzle({
        { "...." },
        { "ECRE" },
    });
    GameState pushed = rules::step(
        blocked, rules::initialState(blocked), MoveDirection::Right);
    CHECK(pushed.movables[0].cell == cell(3, 0, 1));
    pushed.players[0].cell = cell(0, 0, 1);
    CHECK(!rules::isAtUnlockedEnd(blocked, pushed));
}

void testEnemySpawnsOutsideStaticGridAndKillsAdjacentPlayer()
{
    TEST("enemySpawnsOutsideStaticGridAndKillsAdjacentPlayer");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "C N " },
    });
    const GameState state = rules::initialState(puzzle);
    CHECK(state.enemies.size() == 1);
    CHECK(state.enemies[0].cell == cell(2, 0, 1));
    CHECK(puzzle.authoredTileAt({ 2, 0, 1 }) == TileType::Air);

    const GameState attacked = rules::step(
        puzzle, state, MoveDirection::Right);
    CHECK(attacked.players[0].cell == cell(1, 0, 1));
    CHECK(attacked.players[0].dead);
    CHECK(!attacked.players[0].drowned);
}

void testEnemyDoesNotAttackDiagonallyAndCanBePushed()
{
    TEST("enemyDoesNotAttackDiagonallyAndCanBePushed");
    const Puzzle diagonal = makePuzzle({
        { "...", "...", "..." },
        { " N ", "C  ", "   " },
    });
    const GameState diagonalState = rules::step(
        diagonal, rules::initialState(diagonal), MoveDirection::Down);
    CHECK(diagonalState.players[0].cell == cell(0, 2, 1));
    CHECK(!diagonalState.players[0].dead);

    const Puzzle pushable = makePuzzle({
        { "..." },
        { "CN " },
    });
    const GameState pushed = rules::step(
        pushable, rules::initialState(pushable), MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.enemies[0].cell == cell(2, 0, 1));
    CHECK(pushed.players[0].dead);
}

void testMovingBlockPushesEnemy()
{
    TEST("movingBlockPushesEnemy");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "CRN  " },
    });
    const GameState pushed = rules::step(
        puzzle, rules::initialState(puzzle), MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    CHECK(pushed.enemies[0].cell == cell(3, 0, 1));
    CHECK(!pushed.enemies[0].fallen);
    CHECK(!pushed.players[0].dead);
}

void testTurretsSpawnWithCardinalFacingAndCanBePushed()
{
    TEST("turretsSpawnWithCardinalFacingAndCanBePushed");
    const Puzzle directions = makePuzzle({
        { "....." },
        { "Cnesw" },
    });
    const GameState directionalState = rules::initialState(directions);
    CHECK(directionalState.movables.size() == 4);
    CHECK(directionalState.movables[0].type == TileType::TurretNorth);
    CHECK(directionalState.movables[1].type == TileType::TurretEast);
    CHECK(directionalState.movables[2].type == TileType::TurretSouth);
    CHECK(directionalState.movables[3].type == TileType::TurretWest);
    CHECK(rules::turretDirectionForTile(TileType::TurretNorth) ==
        MoveDirection::Up);
    CHECK(rules::turretDirectionForTile(TileType::TurretEast) ==
        MoveDirection::Right);
    CHECK(rules::turretDirectionForTile(TileType::TurretSouth) ==
        MoveDirection::Down);
    CHECK(rules::turretDirectionForTile(TileType::TurretWest) ==
        MoveDirection::Left);
    CHECK(!rules::turretDirectionForTile(TileType::Rock));

    const Puzzle pushable = makePuzzle({
        { "..." },
        { "Ce " },
    });
    const GameState pushed = rules::step(
        pushable,
        rules::initialState(pushable),
        MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    CHECK(pushed.movables[0].type == TileType::TurretEast);
    CHECK(!pushed.players[0].dead);
}

void testTurretKillsAPlayerWhoMovesIntoLineOfSight()
{
    TEST("turretKillsAPlayerWhoMovesIntoLineOfSight");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "e  C" },
    });
    const GameState initial = startUnharmed(puzzle);

    // Occupancy alone does not trigger a shot.
    CHECK(rules::step(puzzle, initial) == initial);

    const rules::StepResult result = rules::stepWithEvents(
        puzzle, initial, MoveDirection::Left);
    const GameState& shot = result.state;
    CHECK(shot.players[0].cell == cell(2, 0, 1));
    CHECK(shot.players[0].dead);
    CHECK(!shot.players[0].drowned);
    CHECK(result.turretShots.size() == 1);
    if (!result.turretShots.empty()) {
        CHECK(result.turretShots[0].turret.id == initial.movables[0].id);
        CHECK(result.turretShots[0].target.id == initial.players[0].id);
        CHECK(result.turretShots[0].target.kind == EntityKind::Player);
        CHECK(result.turretShots[0].turretCell == cell(0, 0, 1));
        CHECK(result.turretShots[0].targetCell == cell(2, 0, 1));
        CHECK(result.turretShots[0].direction == MoveDirection::Right);
    }
}

void testRockAndWallBlockTurretLineOfSight()
{
    TEST("rockAndWallBlockTurretLineOfSight");
    const Puzzle rockPuzzle = makePuzzle({
        { "....." },
        { "e R C" },
    });
    const rules::StepResult behindRockResult = rules::stepWithEvents(
        rockPuzzle,
        rules::initialState(rockPuzzle),
        MoveDirection::Left);
    const GameState& behindRock = behindRockResult.state;
    CHECK(behindRock.players[0].cell == cell(3, 0, 1));
    CHECK(!behindRock.players[0].dead);
    CHECK(behindRockResult.turretShots.empty());

    const Puzzle wallPuzzle = makePuzzle({
        { "....." },
        { "e # C" },
    });
    const GameState behindWall = rules::step(
        wallPuzzle,
        rules::initialState(wallPuzzle),
        MoveDirection::Left);
    CHECK(behindWall.players[0].cell == cell(3, 0, 1));
    CHECK(!behindWall.players[0].dead);
}

void testTurretKillsAnEnemyMovedIntoLineOfSight()
{
    TEST("turretKillsAnEnemyMovedIntoLineOfSight");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", ".....", "....." },
        { "     ", " CRN ", "     ", "    n" },
    });
    const GameState shot = rules::step(
        puzzle,
        rules::initialState(puzzle),
        MoveDirection::Right);

    CHECK(shot.players[0].cell == cell(2, 1, 1));
    CHECK(shot.movables[0].cell == cell(3, 1, 1));
    CHECK(shot.enemies[0].cell == cell(4, 1, 1));
    CHECK(shot.enemies[0].dead);
    CHECK(!shot.enemies[0].fallen);
    CHECK(!shot.players[0].dead);
    CHECK(rules::enemyAt(shot, cell(4, 1, 1)) == nullptr);
}

void testTurretKillsAnotherTurretMovedIntoLineOfSight()
{
    TEST("turretKillsAnotherTurretMovedIntoLineOfSight");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", "....." },
        { "e    ", "  n  ", "  C  " },
    });
    const GameState initial = rules::initialState(puzzle);
    const rules::StepResult result = rules::stepWithEvents(
        puzzle, initial, MoveDirection::Up);

    CHECK(result.state.players[0].cell == cell(2, 1, 1));
    CHECK(!result.state.movables[0].dead);
    CHECK(result.state.movables[1].cell == cell(2, 0, 1));
    CHECK(result.state.movables[1].dead);
    CHECK(!result.state.movables[1].sliding);
    CHECK(result.turretShots.size() == 1);
    if (!result.turretShots.empty()) {
        CHECK(result.turretShots[0].target.kind == EntityKind::Movable);
        CHECK(result.turretShots[0].target.id == initial.movables[1].id);
    }
    CHECK(rules::movableAt(result.state, cell(2, 0, 1)) == nullptr);

    // A destroyed turret has fully left the board rather than remaining an
    // invisible collision object.
    const GameState entered = rules::step(
        puzzle, result.state, MoveDirection::Up);
    CHECK(entered.players[0].cell == cell(2, 0, 1));
}

void testTurretsIgnoreMovingBeamEmittersAndOtherNonOrganicItems()
{
    TEST("turretsIgnoreMovingBeamEmittersAndOtherNonOrganicItems");
    std::vector<TileType> targets {
        TileType::Rock, TileType::RoundRock, TileType::Ice,
        TileType::MagicMirrorNorthWest, TileType::PlainMirrorNorthWest,
    };
    for (const BeamColor color : { BeamColor::Green, BeamColor::Orange,
             BeamColor::Pink, BeamColor::Blue, BeamColor::Yellow, BeamColor::Red }) {
        for (uint32_t turn = 0; turn < 4; ++turn) {
            targets.push_back(beamEmitterTile(color, turn));
        }
    }
    for (const TileType type : targets) {
        std::vector<std::vector<std::string>> layers {
            { "......", "......", "......", "......" },
            { "      ", "e     ", "      ", "C     " },
        };
        layers[1][2][2] = tileTypeToChar(type);
        const auto puzzle = makePuzzle(layers);
        auto before = rules::initialState(puzzle);
        auto& target = before.movables[1];
        target.sliding = MoveDirection::Up;
        const auto result = rules::scopedStepWithEvents(puzzle, before, std::nullopt,
            {}, { .actors = { target.id } });
        CHECK(result.state.movables[1].cell == cell(2, 1, 1));
        CHECK(!result.state.movables[1].dead);
        CHECK(!result.state.movables[0].dead);
        CHECK(result.turretShots.empty());
    }
}

void testIgnoredBeamEmittersStillShieldOrganicTargetsFromTurrets()
{
    TEST("ignoredBeamEmittersStillShieldOrganicTargetsFromTurrets");
    for (const BeamColor color : { BeamColor::Green, BeamColor::Orange,
             BeamColor::Pink, BeamColor::Blue, BeamColor::Yellow, BeamColor::Red }) {
        std::vector<std::vector<std::string>> layers {
            { "......", "......" }, { "      ", "e    C" },
        };
        layers[1][1][2] = tileTypeToChar(beamEmitterTile(color, 0));
        const auto puzzle = makePuzzle(layers);
        const auto before = rules::initialState(puzzle);
        const auto result = rules::stepWithEvents(puzzle, before, MoveDirection::Left);
        CHECK(result.state.players[0].cell == cell(4, 1, 1));
        CHECK(!result.state.players[0].dead);
        CHECK(!result.state.movables[1].dead);
        CHECK(result.turretShots.empty());
    }
}

void testTurretsSpareCrystals()
{
    TEST("turretsSpareCrystals");
    for (const TileType type : { TileType::Crystal, TileType::SkippingCrystal }) {
        std::vector<std::vector<std::string>> layers {
            { "......", "......", "......", "......" },
            { "      ", "e     ", "      ", "C     " },
        };
        layers[1][2][2] = tileTypeToChar(type);
        const auto puzzle = makePuzzle(layers);
        auto before = rules::initialState(puzzle);
        before.movables[1].sliding = MoveDirection::Up;
        const auto result = rules::scopedStepWithEvents(puzzle, before, std::nullopt,
            {}, { .actors = { before.movables[1].id } });
        CHECK(result.state.movables[1].cell == cell(2, 1, 1));
        CHECK(!result.state.movables[1].dead);
        CHECK(result.turretShots.empty());
        GameState undone = result.state;
        StateDelta::between(before, result.state).inverted().applyTo(undone);
        CHECK(undone == before);
    }
}
void testTurretsReactWhenBlockersLeaveTheirSightlines()
{
    TEST("turretsReactWhenBlockersLeaveTheirSightlines");
    for (const char target : { 'C', 'N', 'n', tileTypeToChar(TileType::Crystal),
             tileTypeToChar(TileType::SkippingCrystal) }) {
        for (const bool conveyor : { false, true }) {
            const Puzzle puzzle = Puzzle::loadFromDefinition({
                .layers = { { ".....", ".....", "....." },
                            { target == 'C' ? "     " : "C    ",
                              std::string(conveyor ? "e v " : "e I ") + target,
                              "     " } },
            }, "exposed turret targets");
            GameState state = startUnharmed(puzzle);
            if (conveyor) {
                state.movables.push_back({
                    .id = 99, .type = TileType::Ice, .cell = { 2, 1, 1 },
                });
            }
            const auto ice = std::ranges::find(
                state.movables, TileType::Ice, &GameState::Movable::type);
            const std::size_t iceIndex = ice - state.movables.begin();
            ice->sliding = conveyor
                ? std::nullopt : std::optional { MoveDirection::Down };
            const rules::StepScope scope { .actors = { ice->id } };
            const auto result = rules::scopedStepWithEvents(
                puzzle, state, std::nullopt, {}, scope);
            CHECK(result.state.movables[iceIndex].cell == cell(2, 2, 1));
            const bool crystal = target != 'C' && target != 'N' && target != 'n';
            CHECK(result.turretShots.size() == (crystal ? 0 : 1));
            if (crystal) {
                CHECK(rules::movableAt(result.state, cell(4, 1, 1)) != nullptr);
            } else if (target == 'C') {
                CHECK(result.state.players[0].dead);
                CHECK(result.state.players[0].cell == state.players[0].cell);
            } else if (target == 'N') {
                CHECK(result.state.enemies[0].dead);
            } else {
                CHECK(rules::movableAt(result.state, cell(4, 1, 1)) == nullptr);
            }

            // A second obstruction still shields the stationary target.
            state.movables.push_back({ .id = 100, .cell = { 3, 1, 1 } });
            const auto blocked = rules::scopedStepWithEvents(
                puzzle, state, std::nullopt, {}, scope);
            CHECK(blocked.turretShots.empty());
        }
    }

    const Puzzle unrelated = makePuzzle({
        { ".....", "....." }, { " I   ", "e   C" },
    });
    GameState state = startUnharmed(unrelated);
    state.movables[0].sliding = MoveDirection::Right;
    const auto result = rules::scopedStepWithEvents(
        unrelated, state, std::nullopt, {},
        rules::StepScope { .actors = { state.movables[0].id } });
    CHECK(!result.state.players[0].dead);
    CHECK(result.turretShots.empty());
}

void testDeviceChangesExposeStationaryTurretTargets()
{
    TEST("gateOpeningExposesStationaryTurretTarget");
    const Puzzle gate = Puzzle::loadFromDefinition({
        .layers = { { ".....", "....." }, { "RP   ", "e G C" } },
        .gates = { { .cell = { 2, 1, 1 },
                     .pressurePlates = { { 1, 0, 1 } } } },
    }, "gate turret reaction");
    GameState state = rules::initialState(gate);
    state.movables[0].sliding = MoveDirection::Right;
    const auto opened = rules::scopedStepWithEvents(
        gate, state, std::nullopt, {},
        rules::StepScope { .actors = { state.movables[0].id } });
    CHECK(rules::isGateOpen(gate, opened.state, gate.gates().front()));
    CHECK(opened.state.players[0].dead);
    CHECK(opened.turretShots.size() == 1);

    TEST("an empty elevator plate leaves turret sightlines open");
    const Puzzle elevator = Puzzle::loadFromDefinition({
        .layers = { { ".....", "....." },
                    { "    C", "e =  " },
                    { "     ", "     " },
                    { "     ", "     " } },
        .elevators = { { .cell = { 2, 1, 1 }, .levels = { 1, 3 } } },
    }, "empty elevator turret reaction");
    state = rules::initialState(elevator);
    const auto entered = rules::stepWithEvents(elevator, state, MoveDirection::Down);
    CHECK(entered.state.elevators == state.elevators);
    CHECK(entered.state.players[0].dead);
    CHECK(entered.turretShots.size() == 1);
}

void testTurretDeathsCanOpenAnotherTurretsSightline()
{
    TEST("turretDeathsCanOpenAnotherTurretsSightline");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", ".....", "....." },
        { "     ", "e N C", "  I  ", "  n  " },
    });
    GameState state = startUnharmed(puzzle);
    state.movables[1].sliding = MoveDirection::Right;
    const auto result = rules::scopedStepWithEvents(
        puzzle, state, std::nullopt, {},
        rules::StepScope { .actors = { state.movables[1].id } });
    CHECK(result.state.enemies[0].dead);
    CHECK(result.state.players[0].dead);
    CHECK(result.turretShots.size() == 2);
}

void testPortalIceFallExposesStationaryHero()
{
    TEST("portalIceFallExposesStationaryHero");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { ".......", ".......", ".......", ".......", "......." },
                    { ".......", ".......", ". .....", ".......", "......." },
                    { " O     ", "       ", "   CI o", "       ", " n     " } },
        .portals = { { .cell = { 1, 0, 2 }, .color = { 1, 1, 0 } },
                     { .cell = { 6, 2, 2 }, .color = { 1, 1, 0 } } },
    }, "portal ice fall");
    GameState state = rules::initialState(puzzle);
    state = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(4, 2, 2));
    CHECK(!state.players[0].dead);
    for (int step = 0; step < 3; ++step) {
        state = rules::scopedStep(
            puzzle, state, std::nullopt, {},
            rules::StepScope { .actors = { state.movables[0].id } });
        CHECK(!state.players[0].dead);
    }
    const auto result = rules::scopedStepWithEvents(
        puzzle, state, std::nullopt, {},
        rules::StepScope { .actors = { state.movables[0].id } });
    CHECK(result.state.movables[0].cell == cell(1, 2, 1));
    CHECK(!result.state.movables[0].sliding);
    CHECK(result.state.players[0].cell == cell(4, 2, 2));
    CHECK(result.state.players[0].dead);
    CHECK(result.turretShots.size() == 1);
    if (!result.turretShots.empty()) {
        CHECK(result.turretShots[0].beamSegments.size() == 2);
        CHECK(result.turretShots[0].target.id == state.players[0].id);
    }
}

void testMutuallyFacingTurretsDestroyEachOtherWithoutMovement()
{
    TEST("mutuallyFacingTurretsDestroyEachOtherWithoutMovement");
    const Puzzle puzzle = makePuzzle({
        { ".....", "....." },
        { "e   w", "  C  " },
    });
    const GameState initial = rules::initialState(puzzle);
    const std::vector<EntityId> participants =
        rules::unitsAtStandoff(puzzle, initial);
    CHECK(participants.size() == 2);
    CHECK(rules::hasPendingMotion(puzzle, initial));

    const rules::StepResult result = rules::scopedStepWithEvents(
        puzzle,
        initial,
        std::nullopt,
        {},
        rules::StepScope { .actors = participants });
    CHECK(result.state.movables[0].dead);
    CHECK(result.state.movables[1].dead);
    CHECK(result.turretShots.size() == 2);
    CHECK(!rules::hasPendingMotion(puzzle, result.state));

    const Puzzle blocked = makePuzzle({
        { ".....", "....." },
        { "e R w", "  C  " },
    });
    CHECK(rules::unitsAtStandoff(
              blocked, rules::initialState(blocked)).empty());
}

// An enemy kills whatever enemy or turret stands beside it. Only a turret that
// points at the enemy takes it along.
void testEnemiesFightEnemiesAndTurretsBesideThem()
{
    struct Fight {
        const char* name;
        const char* row;
        bool enemyDies;
        std::size_t shots;
    };
    for (const Fight& fight : {
             Fight { "enemies side by side kill each other", "C  NN", true, 0 },
             Fight { "an enemy kills a turret that looks away", "C  Ne", false, 0 },
             Fight { "an enemy kills a turret that looks past it", "C  Nn", false, 0 },
             Fight { "an enemy and a turret that looks at it kill each other", "C  Nw", true, 1 } }) {
        TEST(fight.name);
        const Puzzle puzzle = makePuzzle({ { "....." }, { fight.row } });
        const GameState initial = rules::initialState(puzzle);
        const auto fighters = rules::unitsAtStandoff(puzzle, initial);
        CHECK(fighters.size() == 2);
        CHECK(rules::hasPendingMotion(puzzle, initial));
        const auto result = rules::scopedStepWithEvents(
            puzzle, initial, std::nullopt, {}, { .actors = fighters });
        CHECK(result.state.enemies[0].dead == fight.enemyDies);
        CHECK(result.turretShots.size() == fight.shots);
        if (result.state.enemies.size() == 2) CHECK(result.state.enemies[1].dead);
        for (const auto& turret : result.state.movables) CHECK(turret.dead);
        CHECK(!rules::hasPendingMotion(puzzle, result.state));
        CHECK(rules::unitsAtStandoff(puzzle, result.state).empty());
        // One that does not belong to the action leaves it to the next.
        const auto elsewhere = rules::scopedStep(
            puzzle, initial, MoveDirection::Right, {}, { .actors = { initial.players[0].id } });
        CHECK(elsewhere.enemies == initial.enemies && elsewhere.movables == initial.movables);
    }

    TEST("enemies fight only beside each other, on one layer");
    const Puzzle apart = makePuzzle({ { "....", "...." }, { "CN N", "  N " } });
    CHECK(rules::unitsAtStandoff(apart, rules::initialState(apart)).empty());
    const Puzzle stacked = makePuzzle({ { "...." }, { "C #N" }, { "  N " } });
    CHECK(rules::unitsAtStandoff(stacked, rules::initialState(stacked)).empty());
}

void testPushedEnemiesFightAsTheyArrive()
{
    TEST("a pushed enemy and the one it reaches die in the same step");
    const Puzzle pair = makePuzzle({ { "......" }, { "CN N  " } }, CharacterType::Knight);
    auto state = rules::initialState(pair);
    auto after = rules::scopedStep(
        pair, state, MoveDirection::Right, {}, { .actors = { state.players[0].id } });
    CHECK(after.enemies[0].dead && after.enemies[1].dead);
    // The blows land at once, on a hero beside them as well.
    CHECK(after.players[0].dead);

    TEST("three enemies in a corner all die");
    const Puzzle corner = makePuzzle({ { "......", "......" }, { "CN N  ", "  N   " } }, CharacterType::Knight);
    state = rules::initialState(corner);
    after = rules::scopedStep(
        corner, state, MoveDirection::Right, {}, { .actors = { state.players[0].id } });
    CHECK(std::ranges::all_of(after.enemies, &GameState::Enemy::dead));

    TEST("the shot at an enemy that comes from afar lands with the blows");
    const Puzzle covered = makePuzzle({ { "......", "......", "......" },
        { "C     ", " N N  ", "  n   " } }, CharacterType::Knight);
    state = rules::initialState(covered);
    // The enemy steps in front of the barrel, and beside the other enemy.
    state.enemies[0].sliding = MoveDirection::Right;
    const auto shot = rules::scopedStepWithEvents(
        covered, state, std::nullopt, {}, { .actors = { state.enemies[0].id } });
    CHECK(shot.turretShots.size() == 1);
    CHECK(shot.state.enemies[0].dead);
    CHECK(shot.state.enemies[1].dead);
    // It was shot from the next cell, so it took the turret with it.
    CHECK(shot.state.movables[0].dead);

    TEST("a turret that shoots from further away lives");
    const Puzzle far = makePuzzle({ { "......", "......", "......", "......" },
        { "C     ", " N N  ", "      ", "  n   " } }, CharacterType::Knight);
    state = rules::initialState(far);
    state.enemies[0].sliding = MoveDirection::Right;
    after = rules::scopedStep(far, state, std::nullopt, {}, { .actors = { state.enemies[0].id } });
    CHECK(after.enemies[0].dead);
    CHECK(after.enemies[1].dead);
    CHECK(!after.movables[0].dead);

    TEST("a turret pushed against an enemy dies, and kills it when it points there");
    for (const char turret : { 'e', 'w' }) {
        const Puzzle puzzle = makePuzzle({ { "......" },
            { std::string("C") + turret + " N  " } }, CharacterType::Knight);
        state = startUnharmed(puzzle);
        // Turned the other way it would shoot at once.
        if (turret == 'e') state.enemies[0].cell = cell(3, 0, 1);
        after = rules::scopedStep(
            puzzle, state, MoveDirection::Right, {}, { .actors = { state.players[0].id } });
        CHECK(after.movables[0].dead);
        CHECK(after.enemies[0].dead == (turret == 'e'));
    }

    TEST("an enemy that a mirror puts beside another or a turret fights in the swap");
    for (const char other : { 'N', 's', 'n' }) {
        const Puzzle puzzle = makePuzzle({ { ".....", ".....", "....." },
            { "  N  ", std::string(1, other) + "   C", "  1  " } });
        const auto swapped = rules::activate(puzzle, rules::initialState(puzzle));
        CHECK(swapped.has_value());
        if (!swapped) continue;
        CHECK(swapped->enemies[0].cell == cell(0, 2, 1));
        CHECK(swapped->enemies[0].dead == (other != 'n'));
        CHECK(other == 'N' ? swapped->enemies[1].dead : swapped->movables[0].dead);
    }
}

// A scope names the entities an action is allowed to move. These pin the two
// halves of that: in-scope entities behave exactly as they always did, and
// out-of-scope entities keep every passive role while never being written.

void testEmptyScopeIsTheWholeWorldStep()
{
    TEST("emptyScopeIsTheWholeWorldStep");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "C> R " },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(1, 0, 1);

    // Every save in existence is validated by replaying it through the
    // whole-world form, so this equivalence is not a nicety.
    CHECK(rules::scopedStep(
              puzzle, state, MoveDirection::Right, {}, rules::StepScope {}) ==
        rules::step(puzzle, state, MoveDirection::Right));
}

void testScopeLeavesAmbientMotionAlone()
{
    TEST("scopeLeavesAmbientMotionAlone");
    // The rock rides a belt on the row below, well clear of the player, so
    // nothing here is a push.
    const Puzzle puzzle = makePuzzle({
        { ".....", "....." },
        { "C   R", " >   " },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(1, 1, 1); // onto the belt
    CHECK(rules::hasPendingMotion(puzzle, state));

    // Only the player acts. The belt is running under the rock, but this
    // action is not the one carrying it, so the rock must be untouched - that
    // is what stops a player's plan from re-planning a ride already in flight.
    const rules::StepScope playerOnly { .actors = { state.players[0].id } };
    const GameState after = rules::scopedStep(
        puzzle, state, MoveDirection::Right, {}, playerOnly);

    CHECK(after.players[0].cell == cell(1, 0, 1));
    CHECK(after.movables[0] == state.movables[0]);

    // The whole-world step is what carries it, and still does.
    const GameState whole = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(whole.movables[0].cell == cell(2, 1, 1));
}

void testOutOfScopeEntitiesStillBlock()
{
    TEST("outOfScopeEntitiesStillBlock");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "CR# " },
    });
    GameState state = rules::initialState(puzzle);

    // Scenery, not absence: the rock cannot be pushed into the wall, so the
    // player does not move either.
    const rules::StepScope playerOnly { .actors = { state.players[0].id } };
    const GameState after = rules::scopedStep(
        puzzle, state, MoveDirection::Right, {}, playerOnly);

    CHECK(after == state);
}

void testPushingBringsTheMovableIntoTheClosure()
{
    TEST("pushingBringsTheMovableIntoTheClosure");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "CI  #" },
    });
    GameState state = rules::initialState(puzzle);

    // The ice was never named, but pushing it is what makes it part of this
    // action - including the momentum it leaves the step carrying.
    const rules::StepScope playerOnly { .actors = { state.players[0].id } };
    const GameState after = rules::scopedStep(
        puzzle, state, MoveDirection::Right, {}, playerOnly);

    CHECK(after.players[0].cell == cell(1, 0, 1));
    CHECK(after.movables[0].cell == cell(2, 0, 1));
    CHECK(after.movables[0].sliding == MoveDirection::Right);
}

void testScopedSlideDoesNotMoveThePlayer()
{
    TEST("scopedSlideDoesNotMoveThePlayer");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "CI  #" },
    });
    GameState state = rules::step(puzzle, rules::initialState(puzzle),
        MoveDirection::Right);

    // The slide continues on its own. Input is present but the player is not
    // in scope, so it is not this action's to spend - the responsiveness the
    // whole design is for depends on these being separable.
    const rules::StepScope iceOnly { .actors = { state.movables[0].id } };
    const GameState after = rules::scopedStep(
        puzzle, state, MoveDirection::Right, {}, iceOnly);

    CHECK(after.movables[0].cell == cell(3, 0, 1));
    CHECK(after.players[0] == state.players[0]);
}

void testScopedActionDoesNotKillABystander()
{
    TEST("scopedActionDoesNotKillABystander");
    const Puzzle puzzle = makePuzzle({
        { "......" },
        { "C   N " },
    });
    GameState state = rules::initialState(puzzle);
    GameState::Player bystander;
    bystander.id = 99;
    bystander.cell = cell(3, 0, 1); // already standing next to the enemy
    state.players.push_back(bystander);

    // Adjacency is a standing fact about the board, so an unscoped sweep would
    // have any action anywhere kill this player for where they already were.
    const rules::StepScope firstOnly { .actors = { state.players[0].id } };
    const GameState scoped = rules::scopedStep(
        puzzle, state, MoveDirection::Right, {}, firstOnly);
    CHECK(scoped.players[0].cell == cell(1, 0, 1));
    CHECK(!scoped.players[1].dead);

    // The whole-world step still resolves attacks over everyone, unchanged.
    const GameState whole = rules::step(puzzle, state, MoveDirection::Right);
    CHECK(whole.players[1].dead);
}

void testShovingAnEnemyPullsItsVictimIntoTheClosure()
{
    TEST("shovingAnEnemyPullsItsVictimIntoTheClosure");
    const Puzzle puzzle = makePuzzle({
        { "......" },
        { "CRN   " },
    });
    GameState state = rules::initialState(puzzle);
    GameState::Player victim;
    victim.id = 99;
    victim.cell = cell(4, 0, 1); // two cells away, so safe until the shove
    state.players.push_back(victim);

    // Seeded with one player, the action ends up writing three entities: it
    // pushed the rock, the rock shoved the enemy, and the enemy killed someone
    // who was never named. That growth is the causal closure.
    const rules::StepScope firstOnly { .actors = { state.players[0].id } };
    const GameState after = rules::scopedStep(
        puzzle, state, MoveDirection::Right, {}, firstOnly);

    CHECK(after.movables[0].cell == cell(2, 0, 1));
    CHECK(after.enemies[0].cell == cell(3, 0, 1));
    CHECK(after.players[1].dead);
}

Puzzle::Definition edgePortalDefinition(
    TileType entrance = TileType::PortalEast,
    TileType exit = TileType::PortalSouth)
{
    Puzzle::Definition definition;
    definition.layers = {
        std::vector<std::string>(8, "........"),
        std::vector<std::string>(8, "        "),
        std::vector<std::string>(8, "        "),
        std::vector<std::string>(8, "........"),
        std::vector<std::string>(8, "        "),
    };
    definition.layers[1][0][0] = 'C';
    definition.layers[1][2][2] = tileTypeToChar(entrance);
    definition.layers[4][5][5] = tileTypeToChar(exit);
    definition.portals = {
        { .cell = { 2, 2, 1 }, .color = { 0.2f, 0.4f, 1.0f } },
        { .cell = { 5, 5, 4 }, .color = { 0.2001f, 0.4f, 1.0f } },
    };
    return definition;
}

void testFenceEdges()
{
    TEST("each fence blocks both directions and leaves every other side of the plate open");
    constexpr std::array sides { TileType::FenceNorth, TileType::FenceEast,
        TileType::FenceSouth, TileType::FenceWest };
    constexpr std::array directions { MoveDirection::Up, MoveDirection::Right,
        MoveDirection::Down, MoveDirection::Left };
    const auto center = cell(1, 1, 1);
    for (std::size_t side = 0; side < sides.size(); ++side) {
        const auto puzzle = Puzzle::loadFromDefinition({
            .layers = { { "...", "...", "..." }, { "   ", " C ", "   " } },
            .plates = { { center, TileType::PressurePlate } },
            .fences = { { center, sides[side] } },
        }, "fenced plate");
        const auto start = rules::initialState(puzzle);
        CHECK(rules::isPressurePlateActive(puzzle, start, center));
        for (std::size_t i = 0; i < directions.size(); ++i) {
            const auto next = rules::movementTarget(center, directions[i]);
            const auto outward = rules::step(puzzle, start, directions[i]);
            CHECK(outward.players[0].cell == (i == side ? center : next));
            auto outside = start;
            outside.players[0].cell = next;
            const auto inward = rules::step(puzzle, outside, directions[(i + 2) % 4]);
            CHECK(inward.players[0].cell == (i == side ? next : center));
            CHECK(rules::isPressurePlateActive(puzzle, inward, center) == (i != side));
        }
    }

    TEST("a fenced board edge prevents a fall while two open sides remain usable");
    const auto corner = Puzzle::loadFromDefinition({
        .layers = { { "..", ".." }, { "C ", "  " } },
        .fences = { { cell(0, 0, 1), TileType::FenceNorth },
            { cell(0, 0, 1), TileType::FenceWest } },
    }, "corner fences");
    const auto start = rules::initialState(corner);
    CHECK(rules::step(corner, start, MoveDirection::Up) == start);
    CHECK(rules::step(corner, start, MoveDirection::Left) == start);
    CHECK(rules::step(corner, start, MoveDirection::Right).players[0].cell == cell(1, 0, 1));
    CHECK(rules::step(corner, start, MoveDirection::Down).players[0].cell == cell(0, 1, 1));
}

void testFenceMovement()
{
    TEST("fast steps, conveyor belts and slides stop at a fence");
    const auto belt = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C>  " } },
        .fences = { { cell(2, 0, 1), TileType::FenceWest } },
    }, "fenced conveyor");
    auto stopped = rules::step(belt, rules::initialState(belt), MoveDirection::Right,
        { .playerMove = 3 });
    CHECK(stopped.players[0].cell == cell(1, 0, 1));
    CHECK(rules::step(belt, stopped) == stopped);
    stopped.players[0].sliding = MoveDirection::Right;
    const auto settled = rules::step(belt, stopped);
    CHECK(settled.players[0].cell == cell(1, 0, 1));
    CHECK(!settled.players[0].sliding);

    TEST("a fenced-off mover cannot contest another unit entering the same tile");
    const auto contest = Puzzle::loadFromDefinition({
        .layers = { { "...", "...", "..." }, { " C ", "  R", "   " } },
        .fences = { { cell(1, 1, 1), TileType::FenceEast } },
    }, "fenced approach");
    auto approach = rules::initialState(contest);
    approach.movables[0].sliding = MoveDirection::Left;
    const auto entered = rules::step(contest, approach, MoveDirection::Down);
    CHECK(entered.players[0].cell == cell(1, 1, 1));
    CHECK(entered.movables[0].cell == cell(2, 1, 1));
    CHECK(!entered.movables[0].sliding);

    TEST("a fence blocks a shove before any part of the chain moves");
    for (const auto& row : { "CR  ", "KRR ", "KRN " }) {
        const auto puzzle = Puzzle::loadFromDefinition({
            .layers = { { "...." }, { row } },
            .fences = { { cell(1, 0, 1), TileType::FenceEast } },
        }, "fenced push");
        const auto before = rules::initialState(puzzle);
        CHECK(rules::step(puzzle, before, MoveDirection::Right) == before);
    }

    TEST("a robot cannot push a hero through a fence");
    const auto robot = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { " }C " } },
        .fences = { { cell(2, 0, 1), TileType::FenceEast } },
    }, "fenced robot push");
    const auto reversed = rules::step(robot, rules::initialState(robot));
    CHECK(reversed.players[0].cell == cell(2, 0, 1));
    CHECK(reversed.movables[0].cell == cell(1, 0, 1));
    CHECK(rules::robotDirection(reversed.movables[0]) == MoveDirection::Left);

    TEST("a thief can leave an object behind a fence");
    const auto thief = Puzzle::loadFromDefinition({
        .layers = { { "..." }, { "RU " } },
        .fences = { { cell(1, 0, 1), TileType::FenceWest } },
    }, "fenced pull");
    const auto leftBehind = rules::step(thief, rules::initialState(thief), MoveDirection::Right);
    CHECK(leftBehind.players[0].cell == cell(2, 0, 1));
    CHECK(leftBehind.movables[0].cell == cell(0, 0, 1));
}

void testFenceHeights()
{
    TEST("a fence on a ledge blocks climbing or falling across its edge");
    const auto ladder = Puzzle::loadFromDefinition({
        .layers = { { "..." }, { ".LC" }, { "   " } },
        .fences = { { cell(0, 0, 2), TileType::FenceEast } },
    }, "fenced ladder");
    auto climber = rules::step(ladder, rules::initialState(ladder), MoveDirection::Left);
    CHECK(climber.players[0].cell == cell(1, 0, 1));
    CHECK(rules::step(ladder, climber, MoveDirection::Left) == climber);
    climber.players[0].cell = cell(0, 0, 2);
    CHECK(rules::step(ladder, climber, MoveDirection::Right) == climber);

    TEST("a fence at rider height blocks a moving platform and its passenger");
    const auto ride = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "CR  " }, { " C  " } },
        .fences = { { cell(1, 0, 2), TileType::FenceEast } },
    }, "fenced rider");
    const auto before = rules::initialState(ride);
    CHECK(rules::scopedStep(ride, before, MoveDirection::Right, {},
        { .actors = { before.players[0].id } }) == before);

    TEST("minecart checks every edge between stops");
    const auto cart = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "CPM-_" } },
        .plates = { { cell(2, 0, 1), TileType::RailStopEastWest } },
        .minecarts = { { .cell = cell(2, 0, 1),
            .pressurePlates = { cell(1, 0, 1) }, .initialDirection = 1 } },
        .fences = { { cell(3, 0, 1), TileType::FenceEast } },
    }, "fenced rail");
    const auto parked = rules::initialState(cart);
    const auto triggered = rules::step(cart, parked, MoveDirection::Right);
    CHECK(triggered.players[0].cell == cell(1, 0, 1));
    CHECK(triggered.minecarts == parked.minecarts);
}

void testPortals()
{
    TEST("edgePortalsOnlyActivateFromTheFrontInEveryOrientation");
    const std::array types { TileType::PortalNorth,
                             TileType::PortalEast,
                             TileType::PortalSouth,
                             TileType::PortalWest };
    const std::array directions { MoveDirection::Up,
                                  MoveDirection::Right,
                                  MoveDirection::Down,
                                  MoveDirection::Left };
    for (std::size_t entry = 0; entry < types.size(); ++entry) {
        for (std::size_t exit = 0; exit < types.size(); ++exit) {
            const Puzzle puzzle = Puzzle::loadFromDefinition(
                edgePortalDefinition(types[entry], types[exit]),
                "oriented portals");
            auto state = rules::initialState(puzzle);
            state.players[0].cell = { 2, 2, 1 };
            CHECK(rules::step(puzzle, state) == state);
            const auto crossed =
                rules::stepWithEvents(puzzle, state, directions[entry]);
            CHECK(crossed.state.players[0].cell == cell(5, 5, 4));
            CHECK(!crossed.state.players[0].sliding);
            CHECK(crossed.portalTransits.size() == 1);
            const MoveDirection outgoing = directions[(exit + 2) % 4];
            if (!crossed.portalTransits.empty()) {
                CHECK(crossed.portalTransits[0].entrance == cell(2, 2, 1));
                CHECK(crossed.portalTransits[0].exit == cell(5, 5, 4));
                CHECK(
                    crossed.portalTransits[0].entryDirection ==
                    directions[entry]);
                CHECK(crossed.portalTransits[0].direction == outgoing);
            }
            CHECK(rules::step(puzzle, crossed.state) == crossed.state);
            const auto sideways =
                rules::step(puzzle, state, directions[(entry + 1) % 4]);
            CHECK(
                sideways.players[0].cell ==
                rules::movementTarget(
                    state.players[0].cell, directions[(entry + 1) % 4]));
            state.players[0].cell =
                rules::movementTarget({ 2, 2, 1 }, directions[entry]);
            const auto fromBack = rules::stepWithEvents(
                puzzle, state, directions[(entry + 2) % 4]);
            CHECK(fromBack.state.players[0].cell == cell(2, 2, 1));
            CHECK(fromBack.portalTransits.empty());
            state.players[0].cell = { 2, 2, 1 };
            state.players[0].sliding = directions[entry];
            auto sliding = rules::step(puzzle, state);
            CHECK(sliding.players[0].cell == cell(5, 5, 4));
            CHECK(sliding.players[0].sliding == outgoing);
            const auto fast =
                rules::step(puzzle, state, std::nullopt, { .slide = 3 });
            CHECK(
                fast.players[0].cell ==
                rules::movementTarget({ 5, 5, 4 }, outgoing));
            CHECK(!fast.players[0].sliding);
            const auto walking = rules::step(puzzle, rules::initialState(puzzle));
            CHECK(walking.players[0].cell == cell(0, 0, 1));
            state.players[0].sliding.reset();
            const auto fastWalk = rules::step(
                puzzle, state, directions[entry], { .playerMove = 3 });
            CHECK(
                fastWalk.players[0].cell ==
                rules::movementTarget(
                    rules::movementTarget({ 5, 5, 4 }, outgoing), outgoing));
            state.movables.push_back(
                { .type = TileType::Rock, .cell = { 5, 5, 4 } });
            CHECK(rules::step(puzzle, state, directions[entry]) == state);
            auto rayState = rules::initialState(puzzle);
            rayState.movables.push_back(
                { .type = TileType::TurretNorth,
                  .cell = { 2, 2, 1 },
                  .quarterTurns = static_cast<uint8_t>(entry) });
            rayState.players[0].cell = rules::movementTarget(
                rules::movementTarget({ 5, 5, 4 }, outgoing), outgoing);
            CHECK(
                rules::step(puzzle, rayState, directions[exit]).players[0].dead);
        }
    }

    TEST("pushedIceAndTurretsRotateThroughPortalEdges");
    const auto definition = edgePortalDefinition();
    const Puzzle puzzle = Puzzle::loadFromDefinition(definition, "push portals");
    for (const TileType type :
         { TileType::Rock, TileType::Ice, TileType::TurretEast }) {
        auto state = rules::initialState(puzzle);
        state.players[0].cell = { 1, 2, 1 };
        state.movables.push_back({ .type = type, .cell = { 2, 2, 1 } });
        const auto pushed =
            rules::stepWithEvents(puzzle, state, MoveDirection::Right);
        CHECK(pushed.state.players[0].cell == cell(2, 2, 1));
        CHECK(pushed.state.movables[0].cell == cell(5, 5, 4));
        CHECK(pushed.portalTransits.size() == 1);
        if (type == TileType::Ice) {
            CHECK(pushed.state.movables[0].sliding == MoveDirection::Up);
            CHECK(
                rules::step(puzzle, pushed.state).movables[0].cell ==
                cell(5, 4, 4));
        }
        if (type == TileType::TurretEast) {
            CHECK(
                rules::turretDirection(pushed.state.movables[0]) ==
                MoveDirection::Up);
        }
        state.movables.push_back(
            { .type = TileType::Rock, .cell = { 5, 5, 4 } });
        CHECK(rules::step(puzzle, state, MoveDirection::Right) == state);
    }

    TEST("conveyorMomentumReachesAndCrossesTheEdge");
    auto beltDefinition = definition;
    beltDefinition.layers[1][2][1] = '>';
    const Puzzle belt =
        Puzzle::loadFromDefinition(beltDefinition, "belt portals");
    auto rider = rules::initialState(belt);
    rider.players[0].cell = { 1, 2, 1 };
    rider = rules::step(belt, rider);
    CHECK(rider.players[0].cell == cell(2, 2, 1));
    CHECK(rider.players[0].sliding == MoveDirection::Right);
    rider = rules::step(belt, rider);
    CHECK(rider.players[0].cell == cell(5, 5, 4));
    CHECK(rider.players[0].sliding == MoveDirection::Up);

    TEST("knightChainStopsAtPortalAndThiefFollowerEntersVacatedTile");
    auto knight = rules::initialState(puzzle);
    knight.players[0].cell = { 0, 2, 1 };
    knight.players[0].character = CharacterType::Knight;
    knight.movables.push_back({ .cell = { 1, 2, 1 } });
    knight.movables.push_back({ .cell = { 2, 2, 1 } });
    knight.movables.push_back({ .cell = { 3, 2, 1 } });
    const auto chain = rules::step(puzzle, knight, MoveDirection::Right);
    CHECK(chain.players[0].cell == cell(1, 2, 1));
    CHECK(chain.movables[0].cell == cell(2, 2, 1));
    CHECK(chain.movables[1].cell == cell(5, 5, 4));
    CHECK(chain.movables[2].cell == cell(3, 2, 1));
    auto thief = rules::initialState(puzzle);
    thief.players[0].cell = { 2, 2, 1 };
    thief.players[0].character = CharacterType::Thief;
    thief.movables.push_back({ .cell = { 1, 2, 1 } });
    const auto pulled = rules::step(puzzle, thief, MoveDirection::Right);
    CHECK(pulled.players[0].cell == cell(5, 5, 4));
    CHECK(pulled.movables[0].cell == cell(2, 2, 1));
    auto enemy = rules::initialState(puzzle);
    enemy.players[0].cell = { 1, 2, 1 };
    enemy.enemies.push_back({ .cell = { 2, 2, 1 } });
    CHECK(
        rules::step(puzzle, enemy, MoveDirection::Right).enemies[0].cell ==
        cell(5, 5, 4));

    TEST("turretSightlinesTurnAtFrontEdgesAndRespectOccupants");
    auto exposed = rules::initialState(puzzle);
    exposed.movables.push_back(
        { .type = TileType::TurretEast, .cell = { 0, 2, 1 } });
    exposed.players[0].cell = { 5, 3, 4 };
    const auto shot =
        rules::stepWithEvents(puzzle, exposed, MoveDirection::Down);
    CHECK(shot.state.players[0].dead);
    CHECK(shot.turretShots.size() == 1);
    if (!shot.turretShots.empty()) {
        CHECK(shot.turretShots[0].beamSegments.size() == 2);
        CHECK((shot.turretShots[0].beamSegments[0].toEdge == GridPosition3 { 1, 0, 0 }));
        CHECK((shot.turretShots[0].beamSegments[1].fromEdge == GridPosition3 { 0, 1, 0 }));
    }
    exposed.movables.push_back({ .cell = { 2, 2, 1 } });
    CHECK(!rules::step(puzzle, exposed, MoveDirection::Down).players[0].dead);
    exposed.movables.back().cell = { 5, 5, 4 };
    CHECK(!rules::step(puzzle, exposed, MoveDirection::Down).players[0].dead);
    exposed.movables.pop_back();
    exposed.movables[0].cell = { 3, 2, 1 };
    exposed.movables[0].type = TileType::TurretWest;
    CHECK(!rules::step(puzzle, exposed, MoveDirection::Down).players[0].dead);
    exposed.players[0].cell = { 1, 1, 1 };
    CHECK(rules::step(puzzle, exposed, MoveDirection::Down).players[0].dead);

    TEST("witchSightlinesTurnThroughFrontEdges");
    auto witch = rules::initialState(puzzle);
    witch.players[0].cell = { 1, 2, 1 };
    witch.players[0].character = CharacterType::Witch;
    witch.movables.push_back({ .cell = { 5, 3, 4 } });
    const auto swapped = rules::step(puzzle, witch, MoveDirection::Right);
    CHECK(swapped.players[0].cell == cell(5, 3, 4));
    CHECK(swapped.movables[0].cell == cell(1, 2, 1));

    TEST("inactiveColorGroupsHaveOrdinaryEdges");
    auto unpaired = definition;
    unpaired.portals[1].scope = 1;
    const Puzzle inactive =
        Puzzle::loadFromDefinition(unpaired, "unpaired portal");
    auto state = rules::initialState(inactive);
    state.players[0].cell = { 2, 2, 1 };
    CHECK(!inactive.portalExit({ 2, 2, 1 }));
    CHECK(
        rules::step(inactive, state, MoveDirection::Right).players[0].cell ==
        cell(3, 2, 1));
    unpaired.portals[1].scope = 0;
    unpaired.layers[1][4][4] = 'q';
    unpaired.portals.push_back(
        { .cell = { 4, 4, 1 }, .color = { 0.2f, 0.4f, 1.0f } });
    const Puzzle ambiguous =
        Puzzle::loadFromDefinition(unpaired, "ambiguous portal");
    CHECK(!ambiguous.portalExit({ 2, 2, 1 }));

    TEST("mirrorOutputCrossesPortalEdges");
    const Puzzle reflected = Puzzle::loadFromDefinition(
        {
            .layers = { { "......", "......", "......", "......" },
                        { " C    ", "      ", " 2o   ", "    q " } },
            .portals = { { .cell = { 2, 2, 1 }, .color = { 1, 0, 0 } },
                         { .cell = { 4, 3, 1 }, .color = { 1, 0, 0 } } },
        },
        "mirror edge portals");
    const auto preview = rules::previewMirrorActivation(
        reflected, rules::initialState(reflected));
    CHECK(preview.has_value());
    if (preview) {
        CHECK(preview->after.players[0].cell == cell(4, 3, 1));
        CHECK(preview->entities[0].beamSegments.size() == 3);
    }

    TEST("oneWayPortalRayCyclesTerminate");
    const Puzzle cycle = Puzzle::loadFromDefinition(
        {
            .layers = { { "......" }, { "q o  H" } },
            .portals = { { .cell = { 0, 0, 1 }, .color = { 1, 0, 0 } },
                         { .cell = { 2, 0, 1 }, .color = { 1, 0, 0 } } },
        },
        "portal cycle");
    auto cycleState = rules::initialState(cycle);
    cycleState.players[0].cell = { 1, 0, 1 };
    const auto loop =
        rules::stepWithEvents(cycle, cycleState, MoveDirection::Right);
    CHECK(loop.state.players[0].cell == cell(2, 0, 1));
    CHECK(loop.portalTransits.empty());
}


void testLockPlatesHoldAndReleaseUnits()
{
    TEST("lockPlatesHoldAndReleaseUnits");
    // Every unit family can start on a lock and resists pushes and momentum.
    for (const char unit : std::string("RI1nN")) {
        std::string row = "C  ";
        row[1] = unit;
        const Puzzle puzzle = Puzzle::loadFromDefinition({
            .layers = { { "..." }, { row } },
            .lockPlates = { Puzzle::LockPlate {
                .cell = cell(1, 0, 1), .startEnabled = true } },
            .plates = { { .cell = cell(1, 0, 1), .tile = TileType::LockPlate } },
        }, "locked unit");
        GameState state = rules::initialState(puzzle);
        if (!state.movables.empty()) {
            state.movables[0].sliding = MoveDirection::Right;
        } else {
            state.enemies[0].sliding = MoveDirection::Right;
        }
        CHECK(!rules::hasPendingMotion(puzzle, state));
        const auto after = rules::step(puzzle, state, MoveDirection::Right);
        if (!state.movables.empty()) {
            CHECK(after.movables[0].cell == cell(1, 0, 1));
        } else {
            CHECK(after.enemies[0].cell == cell(1, 0, 1));
        }
        CHECK(after.players[0].cell == cell(0, 0, 1));
    }
    for (const CharacterType character : { CharacterType::Rogue, CharacterType::Knight,
            CharacterType::Thief, CharacterType::Witch, CharacterType::Bard }) {
        const Puzzle puzzle = Puzzle::loadFromDefinition({
            .layers = { { "...." }, { " CR " } },
            .lockPlates = { Puzzle::LockPlate {
                .cell = cell(1, 0, 1), .startEnabled = true } },
            .plates = { { .cell = cell(1, 0, 1), .tile = TileType::LockPlate } },
            .character = character,
        }, "locked hero");
        const auto state = rules::initialState(puzzle);
        CHECK(rules::step(puzzle, state, MoveDirection::Right).players[0].cell ==
            cell(1, 0, 1));
    }
    // Start state is inverted only while ALL linked plates have live occupants.
    for (bool startEnabled : { false, true }) {
        const Puzzle puzzle = Puzzle::loadFromDefinition({
            .layers = { { "......" }, { "CPPR  " } },
            .lockPlates = { Puzzle::LockPlate {
                .cell = cell(3, 0, 1),
                .pressurePlates = { cell(1, 0, 1), cell(2, 0, 1) },
                .startEnabled = startEnabled } },
            .plates = { { .cell = cell(3, 0, 1), .tile = TileType::LockPlate } },
        }, "linked lock");
        auto state = rules::initialState(puzzle);
        CHECK(rules::isUnitLocked(puzzle, state, cell(3, 0, 1)) == startEnabled);
        state.players[0].cell = cell(2, 0, 1);
        CHECK(rules::isUnitLocked(puzzle, state, cell(3, 0, 1)) == startEnabled);
        state.players.push_back({ .id = 99, .cell = cell(1, 0, 1) });
        CHECK(rules::isUnitLocked(puzzle, state, cell(3, 0, 1)) != startEnabled);
        state.movables[0].sliding = MoveDirection::Right;
        const auto after = rules::step(puzzle, state, std::nullopt);
        CHECK(after.movables[0].cell == (startEnabled ? cell(4, 0, 1) : cell(3, 0, 1)));
        state.players.back().dead = true;
        CHECK(rules::isUnitLocked(puzzle, state, cell(3, 0, 1)) == startEnabled);
    }
    // A linked follower stays locked without cancelling the leader's push.
    const Puzzle linked = Puzzle::loadFromDefinition({
        .layers = { { ".....", "....." }, { "CR   ", " R   " } },
        .lockPlates = { { .cell = cell(1, 1, 1), .startEnabled = true } },
        .plates = { { .cell = cell(1, 1, 1), .tile = TileType::LockPlate } },
        .objectLinks = { { .cell = cell(1, 0, 1), .color = { 1, 0, 0 } },
            { .cell = cell(1, 1, 1), .color = { 1, 0, 0 } } },
    }, "locked linked follower");
    const auto linkedAfter = rules::step(linked, rules::initialState(linked), MoveDirection::Right);
    CHECK(linkedAfter.movables[0].cell == cell(2, 0, 1));
    CHECK(linkedAfter.movables[1].cell == cell(1, 1, 1));
    // Mirror activation cannot transport a locked hero, rock or enemy.
    for (char occupant : std::string("CRN")) {
        auto layers = Puzzle::LayerRows { { ".....", ".....", ".....", "....." },
            { "     ", " C   ", "  2  ", "     " } };
        layers[1][1][1] = occupant;
        if (occupant != 'C') { layers[1][3][4] = 'C'; }
        const Puzzle mirror = Puzzle::loadFromDefinition({
            .layers = layers,
            .lockPlates = { { .cell = cell(1, 1, 1), .startEnabled = true } },
            .plates = { { .cell = cell(1, 1, 1), .tile = TileType::LockPlate } },
        }, "locked mirror target");
        const auto before = rules::initialState(mirror);
        const auto after = rules::activateMirrors(mirror, before);
        CHECK(!after || (after->players == before.players && after->movables == before.movables &&
            after->enemies == before.enemies));
    }
    // Entry is allowed, but a fast walk stops on the enabled plate.
    const Puzzle entry = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "CJ   " } },
        .lockPlates = { Puzzle::LockPlate { .cell = cell(1, 0, 1), .startEnabled = true } },
    }, "entry lock");
    const auto entered = rules::step(entry, rules::initialState(entry), MoveDirection::Right,
        { .playerMove = 3 });
    CHECK(entered.players[0].cell == cell(1, 0, 1));
    CHECK(rules::step(entry, entered, MoveDirection::Left).players[0].cell == cell(1, 0, 1));
    // Knight chains stay atomic, and a thief may walk without pulling a locked follower.
    for (const CharacterType character : { CharacterType::Knight, CharacterType::Thief,
            CharacterType::Witch }) {
        const Puzzle puzzle = Puzzle::loadFromDefinition({
            .layers = { { "......" }, { character == CharacterType::Thief ? " RC   " : " CRR  " } },
            .lockPlates = { Puzzle::LockPlate {
                .cell = cell(character == CharacterType::Thief ? 1 : 3, 0, 1),
                .startEnabled = true } },
            .plates = { { .cell = cell(character == CharacterType::Thief ? 1 : 3, 0, 1),
                .tile = TileType::LockPlate } },
            .character = character,
        }, "forced lock");
        auto state = rules::initialState(puzzle);
        if (character == CharacterType::Witch) { state.movables[0].cell = cell(3, 0, 1); state.movables.pop_back(); }
        const auto after = rules::step(puzzle, state, MoveDirection::Right);
        CHECK(after.movables == state.movables);
        CHECK(after.players[0].cell == (character == CharacterType::Thief ? cell(3, 0, 1) : cell(1, 0, 1)));
    }
}

void testWaterStreamTileDefinitions()
{
    TEST("waterStreamTileDefinitions");
    CHECK(tileTypeIsMovableObject(TileType::LilyPad));
    CHECK(tileTypeOccupiesBoardCell(TileType::LilyPad));
    CHECK(tileTypeCanStandOnPlate(TileType::LilyPad));
    CHECK(tileTypeFromName("LilyPad") == TileType::LilyPad);
    CHECK(tileTypeIsWater(TileType::Water));
    CHECK(!tileTypeIsWaterStream(TileType::Water));
    const std::array streams { TileType::StreamUp, TileType::StreamRight,
        TileType::StreamDown, TileType::StreamLeft };
    const std::array directions { MoveDirection::Up, MoveDirection::Right,
        MoveDirection::Down, MoveDirection::Left };
    for (std::size_t i = 0; i < streams.size(); ++i) {
        const TileType stream = streams[i];
        CHECK(charToTileType(tileTypeToChar(stream)) == stream);
        CHECK(tileTypeFromName(tileTypeName(stream)) == stream);
        CHECK(tileTypeIsWater(stream));
        CHECK(tileTypeIsWaterStream(stream));
        CHECK(tileTypeSupportsEntity(stream));
        CHECK(!tileTypeAllowsEntity(stream));
        CHECK(!tileTypeAffectsCameraFit(stream));
        CHECK(tileTypeQuarterTurns(stream) == i);
        CHECK(rules::waterStreamDirectionForTile(stream) == directions[i]);
        CHECK(rotateTileType(stream, 1) == streams[(i + 1) % streams.size()]);
        CHECK(rotateTileType(stream, -1) == streams[(i + 3) % streams.size()]);
    }
    CHECK(!rules::waterStreamDirectionForTile(TileType::Water));
}

void testLilyPadFloatsAndCarriesStackOnStreams()
{
    TEST("lilyPadFloatsAndCarriesStackOnStreams");
    const Puzzle puzzle = makePuzzle({ { ".\"\"WW." }, { " $    " },
        { " R    " }, { " C    " } });
    const auto initial = rules::initialState(puzzle);
    CHECK(initial.movables[0].type == TileType::LilyPad);
    // The file has the stack over the pad, and it stands in the pad's own cell.
    CHECK(initial.movables[1].cell == cell(1, 0, 1));
    CHECK(initial.players[0].cell == cell(1, 0, 2));
    CHECK(puzzle.tileAt({ 1, 0, 1 }) == TileType::Air);
    CHECK(rules::conveyorDirectionAt(puzzle, cell(1, 0, 1)) == MoveDirection::Right);
    CHECK(!rules::conveyorDirectionAt(puzzle, cell(1, 0, 2)));
    CHECK(rules::hasPendingMotion(puzzle, initial));
    auto after = rules::scopedStep(puzzle, initial, std::nullopt, {},
        { .actors = { initial.movables[0].id } });
    CHECK(after.movables[0].cell == cell(2, 0, 1));
    CHECK(!after.movables[0].fallen);
    CHECK(after.movables[1].cell == cell(2, 0, 1));
    CHECK(after.players[0].cell == cell(2, 0, 2));
    CHECK(!after.players[0].dead);
    auto restored = after;
    StateDelta::between(initial, after).inverted().applyTo(restored);
    CHECK(restored == initial);
    after = rules::step(puzzle, after);
    CHECK(after.movables[0].cell == cell(3, 0, 1));
    CHECK(!after.movables[0].fallen);
    CHECK(after.players[0].cell == cell(3, 0, 2));
    CHECK(!rules::hasPendingMotion(puzzle, after));
    CHECK(rules::step(puzzle, after) == after);
}

void testWaterStreamsCarryInAllDirectionsAndRespectRate()
{
    TEST("waterStreamsCarryInAllDirectionsAndRespectRate");
    for (const TileType stream : { TileType::StreamUp, TileType::StreamRight,
            TileType::StreamDown, TileType::StreamLeft }) {
        std::vector<std::string> water(5, std::string(5, tileTypeToChar(stream)));
        water[0][0] = '.';
        const Puzzle puzzle = makePuzzle({ water,
            { "C    ", "     ", "  $  ", "     ", "     " },
            { "     ", "     ", "  C  ", "     ", "     " } });
        const auto before = rules::initialState(puzzle);
        const auto direction = *rules::waterStreamDirectionForTile(stream);
        const auto after = rules::scopedStep(puzzle, before, std::nullopt, {},
            { .actors = { before.movables[0].id } });
        const auto target = rules::movementTarget(cell(2, 2, 1), direction);
        CHECK(after.movables[0].cell == target);
        CHECK(!after.movables[0].fallen);
        CHECK(after.players[1].cell == target);
        CHECK(!after.players[1].dead);
        CHECK(rules::scopedStep(puzzle, before, std::nullopt, { .conveyor = 0 },
            { .actors = { before.movables[0].id } }) == before);
        const auto fast = rules::scopedStep(puzzle, before, std::nullopt, { .conveyor = 2 },
            { .actors = { before.movables[0].id } });
        CHECK(fast.movables[0].cell == rules::movementTarget(target, direction));
    }
}

void testWaterStreamsCarryStackAroundEveryCorner()
{
    TEST("waterStreamsCarryStackAroundEveryCorner");
    // Both loop directions cover every directed 90-degree turn. The current
    // must be sampled again after each step, including within a fast beat.
    for (const bool clockwise : { true, false }) {
        const std::vector<std::string> water = clockwise
            ? std::vector<std::string> { "WWWWW", "W\"\",W", "W'W,W", "W'``W", "WWWWW" }
            : std::vector<std::string> { "WWWWW", "W,``W", "W,W'W", "W\"\"'W", "WWWWW" };
        const Puzzle puzzle = makePuzzle({ water,
            { "     ", " $   ", "     ", "     ", "     " },
            { "     ", " R   ", "     ", "     ", "     " },
            { "     ", " C   ", "     ", "     ", "     " } });
        std::array route { cell(1, 1, 1), cell(2, 1, 1), cell(3, 1, 1), cell(3, 2, 1),
            cell(3, 3, 1), cell(2, 3, 1), cell(1, 3, 1), cell(1, 2, 1) };
        if (!clockwise) std::reverse(route.begin() + 1, route.end());
        const auto initial = rules::initialState(puzzle);
        auto state = initial;
        for (std::size_t step = 1; step <= route.size(); ++step) {
            const auto after = rules::step(puzzle, state);
            const auto target = route[step % route.size()];
            CHECK(after.movables[0].cell == target);
            CHECK(after.movables[1].cell == target);
            CHECK(after.players[0].cell == cell(target.x, target.y, 2));
            CHECK(!after.movables[0].fallen);
            CHECK(!after.movables[1].fallen);
            CHECK(!after.players[0].dead);
            auto restored = after;
            StateDelta::between(state, after).inverted().applyTo(restored);
            CHECK(restored == state);
            state = after;
        }
        CHECK(state == initial);
        CHECK(rules::step(puzzle, initial, std::nullopt, { .conveyor = 3 }).movables[0].cell ==
            route[3]);
    }
}

void testHeroesStepOntoPadsAndPushWhatStandsOnThem()
{
    TEST("heroesStepOntoPadsAndPushWhatStandsOnThem");
    // The pad is level with the shore, so a hero steps onto it and does not push it.
    const Puzzle puzzle = makePuzzle({ { "..WWW" }, { " C$  " } });
    const auto before = rules::initialState(puzzle);
    const auto after = rules::step(puzzle, before, MoveDirection::Right);
    CHECK(after.players[0].cell == cell(2, 0, 1));
    CHECK(!after.players[0].dead);
    CHECK(after.movables == before.movables);

    // A rock goes onto it, across it to a second one, and off it to the shore.
    const Puzzle crossing = makePuzzle({ { "..WW.." }, { "CR$$  " } });
    auto state = rules::initialState(crossing);
    const auto pads = state.movables;
    for (int x = 2; x <= 5; ++x) {
        state = rules::step(crossing, state, MoveDirection::Right);
        CHECK(state.players[0].cell == cell(x - 1, 0, 1));
        CHECK(!state.players[0].dead);
        CHECK(state.movables[0].cell == cell(x, 0, 1));
        CHECK(!state.movables[0].fallen);
        CHECK(state.movables[1] == pads[1]);
        CHECK(state.movables[2] == pads[2]);
    }

    // Off the pad into open water it sinks beside it.
    const Puzzle sinking = makePuzzle({ { "..WWW" }, { "CR$  " } });
    state = rules::step(sinking, rules::initialState(sinking), MoveDirection::Right);
    state = rules::step(sinking, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(2, 0, 1));
    CHECK(!state.players[0].dead);
    CHECK(state.movables[0].fallen);
    CHECK(state.movables[0].cell == cell(3, 0, 1));

    // From a higher ledge a hero comes down onto the pad.
    const Puzzle board = makePuzzle({ { "WWWW" }, { ".$  " }, { "C   " } });
    const auto boarded = rules::step(board, rules::initialState(board), MoveDirection::Right);
    CHECK(boarded.players[0].cell == cell(1, 0, 1));
    CHECK(!boarded.players[0].dead);
}

void testWaterStreamPlatformCollisionsStayAtomic()
{
    TEST("waterStreamPlatformCollisionsStayAtomic");
    const Puzzle overhang = makePuzzle({ { "W\"WWW" }, { " $#  " }, { " C   " } });
    const auto blocked = rules::initialState(overhang);
    CHECK(rules::step(overhang, blocked) == blocked);
    // A tree stands in the air by itself.
    const Puzzle occupied = makePuzzle({ { "W\"WWW" }, { " $" + std::string(1, tileTypeToChar(TileType::Tree)) + "  " },
        { " C   " } });
    const auto occupiedBefore = rules::initialState(occupied);
    CHECK(rules::step(occupied, occupiedBefore) == occupiedBefore);
    const Puzzle follow = makePuzzle({ { "W\"\"WW" }, { " $$  " }, { " CC  " } });
    const auto before = rules::initialState(follow);
    const auto after = rules::step(follow, before);
    CHECK(after.movables[0].cell == cell(2, 0, 1));
    CHECK(after.movables[1].cell == cell(3, 0, 1));
    CHECK(after.players[0].cell == cell(2, 0, 1));
    CHECK(after.players[1].cell == cell(3, 0, 1));
    const Puzzle opposing = makePuzzle({ { "W\"W`W" }, { " $ $ " }, { " C C " } });
    const auto opposingBefore = rules::initialState(opposing);
    CHECK(rules::step(opposing, opposingBefore) == opposingBefore);
}

void testEveryHeroBoardsFloatingPadsFromShoreAndDismounts()
{
    TEST("everyHeroBoardsFloatingPadsFromShoreAndDismounts");
    for (const auto hero : { CharacterType::Rogue, CharacterType::Knight,
            CharacterType::Thief, CharacterType::Witch, CharacterType::Bard }) {
        const Puzzle puzzle = makePuzzle({ { ".WW." }, { "C$$ " }, { "    " } }, hero);
        const auto initial = rules::initialState(puzzle);
        const auto boarded = rules::scopedStep(puzzle, initial, MoveDirection::Right, {},
            { .actors = { initial.players[0].id } });
        CHECK(boarded.players[0].cell == cell(1, 0, 1));
        CHECK(!boarded.players[0].dead);
        CHECK(boarded.movables == initial.movables);
        const auto crossed = rules::scopedStep(puzzle, boarded, MoveDirection::Right, {},
            { .actors = { initial.players[0].id } });
        CHECK(crossed.players[0].cell == cell(2, 0, 1));
        CHECK(!crossed.players[0].dead);
        CHECK(crossed.movables == initial.movables);
        const auto dismounted = rules::scopedStep(puzzle, crossed, MoveDirection::Right, {},
            { .actors = { initial.players[0].id } });
        CHECK(dismounted.players[0].cell == cell(3, 0, 1));
        CHECK(!dismounted.players[0].dead);
        CHECK(dismounted.movables == initial.movables);
    }
    // Whoever stands on it is in the way as on the ground.
    const Puzzle occupied = makePuzzle({ { ".WW." }, { "C$# " }, { " C  " } });
    const auto occupiedBefore = rules::initialState(occupied);
    CHECK(rules::scopedStep(occupied, occupiedBefore, MoveDirection::Right, {},
        { .actors = { occupiedBefore.players[0].id } }) == occupiedBefore);
}

void testWaterStreamsStopPadsAtBanksAndNothingBeachesThem()
{
    TEST("waterStreamsStopPadsAtBanksAndNothingBeachesThem");
    const Puzzle bank = makePuzzle({ { "W\".." }, { " $  " }, { " C  " } });
    const auto initial = rules::initialState(bank);
    CHECK(rules::step(bank, initial) == initial);
    const auto dismounted = rules::scopedStep(bank, initial, MoveDirection::Right, {},
        { .actors = { initial.players[0].id } });
    CHECK(dismounted.movables == initial.movables);
    CHECK(dismounted.players[0].cell == cell(2, 0, 1));
    CHECK(!dismounted.players[0].dead);

    const Puzzle filled = makePuzzle({ { "W\"WW" }, { " $  " }, { " C  " } });
    auto filledState = rules::initialState(filled);
    filledState.movables.push_back({ .id = 90, .type = TileType::Rock,
        .cell = cell(2, 0, 1), .fallen = true });
    CHECK(rules::step(filled, filledState) == filledState);

    // A hero who pushes the rider ashore leaves the pad where it is.
    const Puzzle pushed = makePuzzle({ { ".W.." }, { "C$  " }, { " R  " } });
    const auto pushState = rules::initialState(pushed);
    const auto ashore = rules::step(pushed, pushState, MoveDirection::Right);
    CHECK(ashore.movables[0] == pushState.movables[0]);
    CHECK(ashore.movables[1].cell == cell(2, 0, 1));
    CHECK(ashore.players[0].cell == cell(1, 0, 1));

    auto sliding = initial;
    sliding.movables[0].sliding = MoveDirection::Right;
    const auto slid = rules::scopedStep(bank, sliding, std::nullopt, {},
        { .actors = { sliding.movables[0].id } });
    CHECK(slid.movables[0].cell == cell(1, 0, 1));
    CHECK(!slid.movables[0].sliding);
    CHECK(slid.players[0].cell == cell(1, 0, 1));
}

void testWaterStreamsKeepDrowningAndFilledWaterBehavior()
{
    TEST("waterStreamsKeepDrowningAndFilledWaterBehavior");
    for (const char stream : std::string("'\",`")) {
        std::string floor = "..W.";
        floor[2] = stream;
        for (const char block : std::string("RI")) {
            const Puzzle puzzle = makePuzzle({ { floor }, { std::string("C") + block + "  " } });
            const auto after = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right);
            CHECK(after.movables[0].cell == cell(2, 0, 1));
            CHECK(after.movables[0].fallen);
            CHECK(!after.players[0].dead);
            CHECK(!rules::isUnfilledWater(puzzle, after, cell(2, 0, 1)));
        }
        const Puzzle bare = makePuzzle({ { floor }, { " C  " } });
        const auto initial = rules::initialState(bare);
        CHECK(rules::isUnfilledWater(bare, initial, cell(2, 0, 1)));
        CHECK(rules::step(bare, initial, MoveDirection::Right) == initial);
        auto sliding = initial;
        sliding.players[0].sliding = MoveDirection::Right;
        const auto drowned = rules::step(bare, sliding);
        CHECK(drowned.players[0].dead);
        CHECK(drowned.players[0].drowned);
        auto filled = initial;
        filled.movables.push_back({ .id = 90, .type = TileType::Rock,
            .cell = cell(2, 0, 1), .fallen = true });
        const auto bridged = rules::step(bare, filled, MoveDirection::Right);
        CHECK(bridged.players[0].cell == cell(2, 0, 1));
        CHECK(!bridged.players[0].dead);
        CHECK(!rules::conveyorDirectionAt(bare, bridged, cell(2, 0, 1)));
        CHECK(!rules::hasPendingMotion(bare, bridged));
        CHECK(rules::step(bare, bridged) == bridged);
    }
}

void testRobotPatrolAndReversal()
{
    TEST("robotPatrolAndReversal");
    const Puzzle puzzle = makePuzzle({ { ".....", ".....", "....." },
        { "C    ", "     ", "     " } });
    for (const auto type : { TileType::RobotNorth, TileType::RobotEast,
            TileType::RobotSouth, TileType::RobotWest }) {
        auto state = rules::initialState(puzzle);
        state.movables.push_back({ .id = 20, .type = type, .cell = cell(2, 1, 1) });
        const auto direction = *rules::robotDirection(state.movables[0]);
        const auto after = rules::step(puzzle, state);
        CHECK(after.movables[0].cell == rules::movementTarget(cell(2, 1, 1), direction));
        CHECK(rules::robotDirection(after.movables[0]) == direction);
        CHECK(rules::hasPendingMotion(puzzle, state));
        CHECK(!rules::hasPendingMotion(puzzle, state, false));
        CHECK(rules::step(puzzle, state, std::nullopt, { .robot = 0 }) == state);
    }
    const Puzzle corridor = makePuzzle({ { "....." }, { "C } #" } });
    auto state = rules::initialState(corridor);
    state = rules::step(corridor, state);
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    const auto reversed = rules::step(corridor, state);
    CHECK(reversed.movables[0].cell == state.movables[0].cell);
    CHECK(rules::robotDirection(reversed.movables[0]) == MoveDirection::Left);
    CHECK(rules::step(corridor, reversed).movables[0].cell == cell(2, 0, 1));
}

void testRobotAvoidsWaterAndDrops()
{
    TEST("robotAvoidsWaterAndDrops");
    for (const char hazard : std::string("W ")) {
        std::string floor = ".....";
        floor[3] = hazard;
        const Puzzle puzzle = makePuzzle({ { floor }, { "C }  " } });
        const auto before = rules::initialState(puzzle);
        const auto after = rules::step(puzzle, before);
        CHECK(after.movables[0].cell == cell(2, 0, 1));
        CHECK(!after.movables[0].fallen);
        CHECK(rules::robotDirection(after.movables[0]) == MoveDirection::Left);
    }
    const Puzzle drop = makePuzzle({ { "....." }, { "...  " }, { "C }  " } });
    const auto after = rules::step(drop, rules::initialState(drop));
    CHECK(after.movables[0].cell == cell(2, 0, 2));
    CHECK(rules::robotDirection(after.movables[0]) == MoveDirection::Left);
    for (const TileType filler : { TileType::Rock, TileType::Ice }) {
        const Puzzle bridge = makePuzzle({ { "...W." }, { "C }  " } });
        auto filled = rules::initialState(bridge);
        filled.movables.push_back({ .id = 90, .type = filler,
            .cell = cell(3, 0, 1), .fallen = true });
        const auto bridged = rules::step(bridge, filled);
        CHECK(bridged.movables[0].cell == cell(3, 0, 1));
        CHECK(!bridged.movables[0].fallen);
    }
}

void testRobotPushesOneUnitIncludingHero()
{
    TEST("robotPushesOneUnitIncludingHero");
    for (const char victim : std::string("RCN")) {
        std::string row = "C }   ";
        row[3] = victim;
        if (victim == 'C') { row[0] = ' '; }
        const Puzzle puzzle = makePuzzle({ { "......" }, { row } });
        const auto after = rules::step(puzzle, rules::initialState(puzzle));
        CHECK(after.movables[0].cell == cell(3, 0, 1));
        if (victim == 'C') { CHECK(after.players[0].cell == cell(4, 0, 1)); }
        if (victim == 'R') { CHECK(after.movables[1].cell == cell(4, 0, 1)); }
        if (victim == 'N') { CHECK(after.enemies[0].cell == cell(4, 0, 1)); }
    }
    for (const std::string row : { "C }RR ", "C }RC ", "C }RN " }) {
        const Puzzle puzzle = makePuzzle({ { "......" }, { row } });
        const auto before = rules::initialState(puzzle);
        const auto after = rules::step(puzzle, before);
        CHECK(after.movables[0].cell == cell(2, 0, 1));
        CHECK(after.movables[1].cell == before.movables[1].cell);
        CHECK(after.players == before.players);
        CHECK(after.enemies == before.enemies);
        CHECK(rules::robotDirection(after.movables[0]) == MoveDirection::Left);
    }
    const Puzzle water = makePuzzle({ { "....W." }, { "C }R  " } });
    const auto after = rules::step(water, rules::initialState(water));
    CHECK(after.movables[0].cell == cell(3, 0, 1));
    CHECK(after.movables[1].cell == cell(4, 0, 1));
    CHECK(after.movables[1].fallen);
    auto bridged = rules::initialState(water);
    bridged.movables.push_back({ .id = 90, .type = TileType::Rock,
        .cell = cell(4, 0, 1), .fallen = true });
    const auto bridgePush = rules::step(water, bridged);
    CHECK(bridgePush.movables[0].cell == cell(3, 0, 1));
    CHECK(bridgePush.movables[1].cell == cell(4, 0, 1));
    CHECK(!bridgePush.movables[1].fallen);
}

void testRobotCarriesStackAndHeroAndCanBePushed()
{
    TEST("robotCarriesStackAndHeroAndCanBePushed");
    const Puzzle puzzle = makePuzzle({ { "......" }, { "  }   " },
        { "  R   " }, { "  C   " } });
    auto state = rules::initialState(puzzle);
    auto after = rules::scopedStep(puzzle, state, std::nullopt, {},
        { .actors = { state.movables[0].id } });
    CHECK(after.movables[0].cell == cell(3, 0, 1));
    CHECK(after.movables[1].cell == cell(3, 0, 2));
    CHECK(after.players[0].cell == cell(3, 0, 3));
    CHECK(!after.players[0].dead);

    // Player input may move a robot perpendicular to its patrol axis; that
    // external shove carries riders and does not change the patrol heading.
    const Puzzle pushed = makePuzzle({ { "....", "....", "...." },
        { " C  ", " }  ", "    " }, { "    ", " C  ", "    " } });
    const auto beforePush = rules::initialState(pushed);
    after = rules::scopedStep(pushed, beforePush, MoveDirection::Down, {},
        { .actors = { beforePush.players[0].id } });
    CHECK(after.players[0].cell == cell(1, 1, 1));
    CHECK(after.movables[0].cell == cell(1, 2, 1));
    CHECK(after.players[1].cell == cell(1, 2, 2));
    CHECK(rules::robotDirection(after.movables[0]) == MoveDirection::Right);
}

void testRobotRiderHeadroomIsAtomic()
{
    TEST("robotRiderHeadroomIsAtomic");
    const Puzzle puzzle = makePuzzle({ { "....." }, { "C }R " }, { "  C# " } });
    const auto before = rules::initialState(puzzle);
    const auto after = rules::step(puzzle, before);
    CHECK(after.movables[0].cell == before.movables[0].cell);
    CHECK(after.movables[1] == before.movables[1]);
    CHECK(after.players == before.players);
    CHECK(rules::robotDirection(after.movables[0]) == MoveDirection::Left);
    const Puzzle pushed = makePuzzle({ { "....." }, { "C}   " }, { " C#  " } });
    const auto pushBefore = rules::initialState(pushed);
    // A hero's push takes the robot from under what has no room.
    const auto shoved = rules::scopedStep(pushed, pushBefore, MoveDirection::Right, {},
        { .actors = { pushBefore.players[0].id } });
    CHECK(shoved.movables[0].cell == cell(2, 0, 1));
    CHECK(shoved.players[1].cell == cell(1, 0, 2));
    const Puzzle overhang = makePuzzle({ { "..." }, { ".. " },
        { "C} " }, { " C#" } });
    const auto beneath = rules::initialState(overhang);
    const auto off = rules::scopedStep(overhang, beneath, MoveDirection::Right, {},
        { .actors = { beneath.players[0].id } });
    CHECK(off.movables[0].cell.x == 2);
    CHECK(off.players[1].cell == cell(1, 0, 3));
}

void testRobotScopeLocksAndTurnPersistence()
{
    TEST("robotScopeLocksAndTurnPersistence");
    const Puzzle puzzle = makePuzzle({ { "....." }, { "C }  " } });
    const auto state = rules::initialState(puzzle);
    const auto heroOnly = rules::scopedStep(puzzle, state, MoveDirection::Right, {},
        { .actors = { state.players[0].id } });
    CHECK(heroOnly.movables == state.movables);
    CHECK(heroOnly.players[0].cell == cell(1, 0, 1));
    auto turned = state;
    turned.movables[0].quarterTurns = 2;
    CHECK(rules::robotDirection(turned.movables[0]) == MoveDirection::Left);
    CHECK(rules::step(puzzle, turned).movables[0].cell == cell(1, 0, 1));
    const Puzzle locked = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "C }  " } },
        .lockPlates = { { .cell = cell(2, 0, 1), .startEnabled = true } },
        .plates = { { .cell = cell(2, 0, 1), .tile = TileType::LockPlate } },
    }, "locked robot");
    const auto lockBefore = rules::initialState(locked);
    CHECK(!rules::hasPendingMotion(locked, lockBefore));
    CHECK(rules::step(locked, lockBefore) == lockBefore);
}

void testRoundRockDefinitionsAndGroundBehavior()
{
    TEST("roundRockDefinitionsAndGroundBehavior");
    CHECK(charToTileType('\\') == TileType::RoundRock);
    CHECK(tileTypeToChar(TileType::RoundRock) == '\\');
    CHECK(tileTypeFromName("Round Rock") == TileType::RoundRock);
    CHECK(tileTypeIsMovableObject(TileType::RoundRock));
    CHECK(tileTypeOccupiesBoardCell(TileType::RoundRock));
    const Puzzle puzzle = makePuzzle({ { "......" }, { "C\\    " } });
    const auto before = rules::initialState(puzzle);
    CHECK(before.movables[0].type == TileType::RoundRock);
    auto ordinary = before;
    ordinary.movables[0].type = TileType::Rock;
    for (const auto direction : { MoveDirection::Right, MoveDirection::Left }) {
        auto roundAfter = rules::step(puzzle, before, direction);
        const auto regularAfter = rules::step(puzzle, ordinary, direction);
        roundAfter.movables[0].type = TileType::Rock;
        CHECK(roundAfter == regularAfter);
    }
    // A grounded leaf is an ordinary blocking object, not a water pickup.
    for (const auto hero : { CharacterType::Rogue, CharacterType::Knight }) {
        const Puzzle pads = makePuzzle({ { "......" }, { "C\\$   " }, { "      " } }, hero);
        const auto roundBefore = rules::initialState(pads);
        auto regularBefore = roundBefore;
        regularBefore.movables[0].type = TileType::Rock;
        auto roundAfter = rules::step(pads, roundBefore, MoveDirection::Right);
        const auto regularAfter = rules::step(pads, regularBefore, MoveDirection::Right);
        roundAfter.movables[0].type = TileType::Rock;
        CHECK(roundAfter == regularAfter);
    }
}

void testRoundRockSkipsToShoreAndSinksAtBlockers()
{
    TEST("roundRockSkipsToShoreAndSinksAtBlockers");
    const Puzzle puzzle = makePuzzle({ { "..WWW.." }, { "C\\     " } });
    const auto initial = rules::initialState(puzzle);
    auto state = rules::scopedStep(puzzle, initial, MoveDirection::Right, {},
        { .actors = { initial.players[0].id } });
    CHECK(state.players[0].cell == cell(1, 0, 1));
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].sliding == MoveDirection::Right);
    CHECK(!state.movables[0].fallen);
    for (int x : { 3, 4, 5 }) {
        const auto before = state;
        state = rules::step(puzzle, state);
        CHECK(state.movables[0].cell == cell(x, 0, 1));
        CHECK(!state.movables[0].fallen);
        auto restored = state;
        StateDelta::between(before, state).inverted().applyTo(restored);
        CHECK(restored == before);
    }
    CHECK(!state.movables[0].sliding);
    CHECK(rules::step(puzzle, state) == state);

    const Puzzle blocked = makePuzzle({ { "..WWWWW", "......." },
        { "C\\   # ", "       " } });
    state = rules::step(blocked, rules::initialState(blocked), MoveDirection::Right);
    for (int i = 0; i < 3; ++i) state = rules::step(blocked, state);
    CHECK(state.movables[0].cell == cell(4, 0, 1));
    CHECK(state.movables[0].fallen);
    CHECK(!state.movables[0].sliding);
    CHECK(!rules::isUnfilledWater(blocked, state, cell(4, 0, 1)));
    state.players[0].cell = cell(4, 1, 1);
    state = rules::step(blocked, state, MoveDirection::Up);
    CHECK(state.players[0].cell == cell(4, 0, 1));
    CHECK(!state.players[0].dead);

    for (const char blocker : { 'R', 'N', 'C' }) {
        const Puzzle occupied = makePuzzle({ { "..WW.W" },
            { std::string("C\\  ") + blocker + " " } });
        const auto occupiedBefore = rules::initialState(occupied);
        auto hit = rules::scopedStep(occupied, occupiedBefore, MoveDirection::Right, {},
            { .actors = { occupiedBefore.players[0].id } });
        hit = rules::step(occupied, hit);
        hit = rules::step(occupied, hit);
        CHECK(hit.movables[0].cell == cell(3, 0, 1));
        CHECK(hit.movables[0].fallen);
        CHECK(!hit.movables[0].sliding);
        if (blocker == 'R') CHECK(hit.movables[1].cell == cell(4, 0, 1));
        if (blocker == 'N') CHECK(hit.enemies[0].cell == cell(4, 0, 1));
        if (blocker == 'C') CHECK(hit.players[1].cell == cell(4, 0, 1));
    }
    const Puzzle edge = makePuzzle({ { "..WW" }, { "C\\  " } });
    auto edgeState = rules::step(edge, rules::initialState(edge), MoveDirection::Right);
    edgeState = rules::step(edge, edgeState);
    edgeState = rules::step(edge, edgeState);
    CHECK(edgeState.movables[0].cell == cell(4, 0, 0));
    CHECK(edgeState.movables[0].dead);
    CHECK(!edgeState.movables[0].fallen);
    CHECK(!edgeState.movables[0].sliding);
}

void testRoundRockRidesLilyPadToShoreOrObstacle()
{
    TEST("roundRockRidesLilyPadToShoreOrObstacle");
    const Puzzle puzzle = makePuzzle({ { "..WWW.." }, { "C\\ $   " }, { "       " } });
    auto state = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right);
    state = rules::step(puzzle, state);
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(state.movables[1].cell == cell(3, 0, 1));
    CHECK(!state.movables[0].sliding);
    CHECK(state.movables[1].sliding == MoveDirection::Right);
    CHECK(!state.movables[0].fallen);
    for (int x : { 4, 4 }) {
        state = rules::step(puzzle, state);
        CHECK(state.movables[0].cell == cell(x, 0, 1));
        CHECK(state.movables[1].cell == cell(x, 0, 1));
        CHECK(!state.movables[0].fallen);
    }
    CHECK(!state.movables[1].sliding);
    CHECK(rules::step(puzzle, state) == state);

    const Puzzle enemy = makePuzzle({ { "..WW.WW" }, { "C\\ $N  " }, { "       " } });
    state = rules::step(enemy, rules::initialState(enemy), MoveDirection::Right);
    state = rules::step(enemy, state);
    state = rules::step(enemy, state);
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(state.movables[1].cell == cell(3, 0, 1));
    CHECK(state.enemies[0].cell == cell(4, 0, 1));
    CHECK(!state.movables[1].sliding);
    CHECK(rules::step(enemy, state) == state);

    // A wall in the way stops both of them.
    const Puzzle ceiling = makePuzzle({ { "..WWWWW" }, { "C\\ $#  " } });
    state = rules::step(ceiling, rules::initialState(ceiling), MoveDirection::Right);
    state = rules::step(ceiling, state);
    state = rules::step(ceiling, state);
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(state.movables[1].cell == cell(3, 0, 1));
    CHECK(!state.movables[0].fallen);
    CHECK(!state.movables[1].sliding);

    // Occupied leaves cannot accept another stone, so the skip ends in water.
    const Puzzle occupied = makePuzzle({ { "..WWWWW" }, { "C\\ $   " }, { "   R   " } });
    state = rules::step(occupied, rules::initialState(occupied), MoveDirection::Right);
    state = rules::step(occupied, state);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].fallen);

    // Boarding also works when the first water tile already contains the pad.
    for (const auto hero : { CharacterType::Rogue, CharacterType::Knight }) {
        const Puzzle adjacent = makePuzzle({ { "..WWW" }, { "C\\$  " }, { "     " } }, hero);
        state = rules::step(adjacent, rules::initialState(adjacent), MoveDirection::Right);
        CHECK(state.movables[0].cell == cell(2, 0, 1));
        CHECK(state.movables[1].sliding == MoveDirection::Right);
    }
}

void testRoundRockWakeMovesSidePadsPerpendicularInEveryDirection()
{
    TEST("roundRockWakeMovesSidePadsPerpendicularInEveryDirection");
    for (const auto direction : { MoveDirection::Up, MoveDirection::Down,
            MoveDirection::Left, MoveDirection::Right }) {
        std::vector<std::string> water(7, "WWWWWWW");
        water[0] = ".......";
        water[6] = ".......";
        for (auto& row : water) { row.front() = '.'; row.back() = '.'; }
        const Puzzle puzzle = makePuzzle({ water,
            { "C      ", "       ", "       ", "       ",
                "       ", "       ", "       " } });
        auto state = rules::initialState(puzzle);
        const auto start = rules::movementTarget(cell(3, 3, 1),
            rules::rotateDirection(direction, 2));
        const auto firstSide = rules::rotateDirection(direction, 1);
        const auto secondSide = rules::rotateDirection(direction, -1);
        const auto padA = rules::movementTarget(cell(3, 3, 1), firstSide);
        const auto padB = rules::movementTarget(cell(3, 3, 1), secondSide);
        state.movables = {
            { .id = 40, .type = TileType::RoundRock, .cell = start, .sliding = direction },
            { .id = 41, .type = TileType::LilyPad, .cell = padA },
            { .id = 42, .type = TileType::LilyPad, .cell = padB },
        };
        const auto initial = state;
        state = rules::scopedStep(puzzle, state, std::nullopt, {}, { .actors = { 40 } });
        CHECK(state.movables[0].cell == cell(3, 3, 1));
        // The stone goes on, and the pads drift off after it on their own clock.
        CHECK(state.movables[1].cell == padA);
        CHECK(state.movables[2].cell == padB);
        CHECK(state.movables[1].sliding == firstSide);
        CHECK(state.movables[2].sliding == secondSide);
        state = rules::step(puzzle, state);
        CHECK(state.movables[1].cell == rules::movementTarget(padA, firstSide));
        CHECK(state.movables[2].cell == rules::movementTarget(padB, secondSide));
        state = rules::step(puzzle, state);
        CHECK(!state.movables[1].sliding);
        CHECK(!state.movables[2].sliding);
        CHECK(state.movables[1].cell == rules::movementTarget(padA, firstSide));
        CHECK(state.movables[2].cell == rules::movementTarget(padB, secondSide));
        CHECK(!state.movables[1].fallen);
        CHECK(!state.movables[2].fallen);
        auto restored = state;
        StateDelta::between(initial, state).inverted().applyTo(restored);
        CHECK(restored == initial);
    }
}

void testRockDrivenPadStopsBeforeBanksAndFilledWaterInEveryDirection()
{
    TEST("rockDrivenPadStopsBeforeBanksAndFilledWaterInEveryDirection");
    for (const auto direction : { MoveDirection::Up, MoveDirection::Down,
            MoveDirection::Left, MoveDirection::Right }) {
        const auto target = rules::movementTarget(cell(2, 2, 1), direction);
        for (const bool filled : { false, true }) {
            std::vector<std::string> floor(5, "WWWWW");
            floor[0][0] = '.';
            if (!filled) floor[static_cast<std::size_t>(target.y)][static_cast<std::size_t>(target.x)] = '.';
            const Puzzle puzzle = makePuzzle({ floor,
                { "C    ", "     ", "  $  ", "     ", "     " },
                { "     ", "     ", "  \\  ", "     ", "     " },
            });
            auto before = rules::initialState(puzzle);
            before.movables[0].sliding = direction;
            if (filled) before.movables.push_back({ .id = 70, .type = TileType::Rock,
                .cell = target, .fallen = true });
            const auto after = rules::scopedStep(puzzle, before, std::nullopt, {},
                { .actors = { before.movables[0].id } });
            CHECK(after.movables[0].cell == cell(2, 2, 1));
            CHECK(after.movables[1].cell == cell(2, 2, 1));
            CHECK(!after.movables[0].sliding);
            CHECK(!after.movables[0].fallen);
            CHECK(!after.movables[1].fallen);
            CHECK(rules::lilyPadDrivenByRock(puzzle, before, after, 0));
            auto restored = after;
            StateDelta::between(before, after).inverted().applyTo(restored);
            CHECK(restored == before);
        }
    }
}

void testKnightShovesGoOntoPads()
{
    TEST("knightShovesGoOntoPads");
    for (const char rock : { 'R', '\\' }) {
        const Puzzle row = makePuzzle({ { "...W.." }, { std::string("K") + rock + "I$  " } });
        const auto before = rules::initialState(row);
        const auto after = rules::step(row, before, MoveDirection::Right);
        CHECK(after.players[0].cell == cell(1, 0, 1));
        CHECK(after.movables[0].cell == cell(2, 0, 1));
        CHECK(after.movables[1].cell == cell(3, 0, 1));
        CHECK(!after.movables[1].fallen);
        CHECK(after.movables[2].cell == cell(3, 0, 1));
    }
    const Puzzle water = makePuzzle({ { "..WW.." }, { "KR$   " } });
    const auto before = rules::initialState(water);
    const auto moved = rules::step(water, before, MoveDirection::Right);
    CHECK(moved.players[0].cell == cell(1, 0, 1));
    CHECK(moved.movables[0].cell == cell(2, 0, 1));
    CHECK(moved.movables[1] == before.movables[1]);
    CHECK(!rules::lilyPadDrivenByRock(water, before, moved, 1));
    auto impulse = before;
    impulse.movables[1].sliding = MoveDirection::Right;
    CHECK(!rules::lilyPadDrivenByRock(water, before, impulse, 1));
    CHECK(rules::lilyPadDrivenByRock(water, impulse, rules::step(water, impulse), 1));
    CHECK(!rules::lilyPadDrivenByRock(water, before, moved, 20));
}

void testLinkedPadsDriftAndSpellsPutRocksOnPads()
{
    TEST("linkedPadsDriftAndSpellsPutRocksOnPads");
    for (const bool bank : { false, true }) {
        const Puzzle linked = Puzzle::loadFromDefinition({
            .layers = { { ".....", bank ? "WWWW." : "WWWWW" },
                { "CR   ", "   $ " } },
            .objectLinks = {
                { .cell = cell(1, 0, 1), .color = { 0.2f, 0.4f, 1.0f } },
                { .cell = cell(3, 1, 1), .color = { 0.2f, 0.4f, 1.0f } },
            },
        }, "linked rock and leaf");
        const auto before = rules::initialState(linked);
        const auto after = rules::step(linked, before, MoveDirection::Right);
        CHECK(after.movables[0].cell == cell(2, 0, 1));
        CHECK(after.movables[1].cell == cell(bank ? 3 : 4, 1, 1));
        CHECK(rules::lilyPadDrivenByRock(linked, before, after, 1) == !bank);

        // The rock goes onto the pad, which is beyond the Bard's reach.
        const Puzzle bard = makePuzzle({ { bank ? "...W." : "...WW", "....." },
            { "  R$ ", "B    " } });
        const auto bardBefore = rules::initialState(bard);
        const auto bardAfter = rules::step(bard, bardBefore, MoveDirection::Right);
        CHECK(bardAfter.movables[0].cell == cell(3, 0, 1));
        CHECK(!bardAfter.movables[0].fallen);
        CHECK(bardAfter.movables[1] == bardBefore.movables[1]);
        CHECK(!rules::lilyPadDrivenByRock(bard, bardBefore, bardAfter, 1));
    }
}

void testEngineerGemOverlapWorksWithLaddersPowersAndPlatforms()
{
    TEST("Engineer passes gems while climbing and with extra push power");
    auto ladderLayers = Puzzle::LayerRows { { "..." }, { ".LC" }, { "   " } };
    ladderLayers[2][0][0] = tileTypeToChar(TileType::Gem);
    const auto ladder = makePuzzle(ladderLayers, CharacterType::Engineer);
    auto onLadder = rules::step(ladder, rules::initialState(ladder), MoveDirection::Left);
    const auto climbed = rules::step(ladder, onLadder, MoveDirection::Left);
    CHECK(climbed.players[0].cell == cell(0, 0, 2));
    CHECK(climbed.movables[0].cell == cell(0, 0, 2));
    auto layers = Puzzle::LayerRows { { "...." }, { "C   " } };
    layers[1][0][1] = tileTypeToChar(TileType::Gem);
    const auto powered = makePuzzle(layers, CharacterType::Engineer);
    auto strong = rules::initialState(powered);
    strong.players[0].abilityGrants.pushPower = 2;
    const auto walked = rules::step(powered, strong, MoveDirection::Right);
    CHECK(walked.players[0].cell == cell(1, 0, 1));
    CHECK(walked.movables[0].cell == cell(1, 0, 1));

    TEST("Engineer and a gem sharing a cell both ride minecarts");
    const auto cart = makeOpenMinecartPuzzle();
    auto board = rules::initialState(cart);
    board.movables[0].type = TileType::Gem;
    board.players.push_back({ .id = 50, .cell = board.movables[0].cell,
        .character = CharacterType::Engineer, .controller = 50 });
    const auto rode = rules::scopedStep(cart, board, MoveDirection::Right, {},
        { .actors = { board.players[0].id } });
    CHECK(rode.minecarts[0].cell == cell(4, 0, 1));
    CHECK(rode.players[1].cell == cell(4, 0, 2));
    CHECK(rode.movables[0].cell == cell(4, 0, 2));
    CHECK(!rode.players[1].dead && !rode.movables[0].dead);

    TEST("Engineer and a gem sharing a cell both ride elevators");
    const auto elevator = Puzzle::loadFromDefinition({
        .layers = { { "..." }, { " CR" }, { "   " } },
        .plates = { { cell(2, 0, 1), TileType::Elevator } },
        .elevators = { { .cell = cell(2, 0, 1), .levels = { 1, 2 } } },
    }, "engineer and gem elevator");
    board = rules::initialState(elevator);
    board.movables[0].type = TileType::Gem;
    board.players[0].character = CharacterType::Engineer;
    board = rules::scopedStep(elevator, board, MoveDirection::Right, {},
        { .actors = { board.players[0].id } });
    const auto lifted = rules::activate(elevator, board);
    CHECK(lifted && lifted->elevators[0].cell == cell(2, 0, 2));
    CHECK(lifted && lifted->players[0].cell == cell(2, 0, 2));
    CHECK(lifted && lifted->movables[0].cell == cell(2, 0, 2));
}

void testEngineerInventorySurvivesCrystalsAndMirrorMerging()
{
    TEST("Engineer gem inventory survives crystallization and restoration");
    const auto puzzle = makePuzzle({ { "....." }, { "QC   " } }, CharacterType::Druid);
    auto before = rules::initialState(puzzle);
    before.players[0].character = CharacterType::Engineer;
    before.players[0].carriedGems = { 100 };
    before.movables.push_back({ .id = 100, .type = TileType::Gem,
        .cell = cell(4, 0, 1), .dead = true });
    const rules::StepScope scope { .actors = { before.players[1].id } };
    const auto crystal = rules::scopedStep(puzzle, before, MoveDirection::Left, {}, scope);
    CHECK(crystal.players.size() == 1);
    CHECK(crystal.movables.size() == 2);
    CHECK(crystal.movables.back().crystalOrigin.has_value());
    CHECK(crystal.movables.back().crystalOrigin &&
        crystal.movables.back().crystalOrigin->carriedGems == std::vector<EntityId> { 100 });
    const auto restored = rules::scopedStep(puzzle, crystal, MoveDirection::Left, {}, scope);
    CHECK(restored.players.size() == 2);
    CHECK(restored.players.back().carriedGems == std::vector<EntityId> { 100 });
    CHECK(restored.movables[0] == before.movables[0]);

    TEST("Mirror copies retain one physical inventory and merging combines their gems");
    const auto mirrors = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "  C  ", "     ", "  2  " },
    }, CharacterType::Engineer);
    before = rules::initialState(mirrors);
    before.players[0].carriedGems = { 100 };
    before.movables.push_back({ .id = 100, .type = TileType::Gem, .dead = true });
    before.movables.push_back({ .id = 101, .type = TileType::Gem, .dead = true });
    auto split = rules::activateMirrors(mirrors, before);
    CHECK(split && split->players.size() == 2);
    if (!split || split->players.size() != 2) return;
    CHECK(split->players[0].carriedGems == std::vector<EntityId> { 100 });
    CHECK(split->players[1].carriedGems.empty());
    split->players[1].carriedGems = { 101 };
    const auto merged = rules::activateMirrors(mirrors, *split);
    CHECK(merged && merged->players.size() == 1);
    CHECK((merged && merged->players[0].carriedGems == std::vector<EntityId> { 100, 101 }));
}

} // namespace

int main()
{
    testForcePushPickupAndNearestValidDestination();
    testForcePushCascadesAndFailuresAreAtomic();
    testPowerupCollectionIncludesFastTravelAndInitialOccupants();
    testForcePushSupportsMovableKindsGravityAndRiders();
    testForcePushComposesWithSwitchesAndMirrors();
    testEngineerWalksThroughGemsAndTurnsOnlyByMoving();
    testEngineerCarriesSeveralGemsAndPlacesOnlyInEmptySlots();
    testEngineerPickupWithdrawsGemPoweredTerrainProtection();
    testEngineerGemOverlapWorksWithLaddersPowersAndPlatforms();
    testEngineerInventorySurvivesCrystalsAndMirrorMerging();
    testEnemyGatesCountLivingEnemiesAndTurrets();
    testEnemyGatesReactToDeathsAndCrystallizationInTheSameStep();
    testOpenGatesBesideWaterFillWithIt();
    testClericCannotPushAndResistsAttacks();
    testLinkedClericsKeepEachOtherUp();
    testClericWalksOverWaterAndAirOnlyWhileAttacked();
    testClericProtectsOnlyCardinalAlliesAndDoesNotRelay();
    testClericLosesGravityImmediatelyWhenSightlineCloses();
    testClericAlliesCrossWaterAndLoseProtectionWhenLeaving();
    testIdleClericProtectsKnightWhoEntersTurretFire();
    testKnightInterceptsTurretShotBesideCleric();
    testIdleClericSharesAttackImmunityWithAllFourNeighbours();
    testMovingClericExposesStationaryAllyToAttacks();
    testKnightPushesSharingClericAcrossAirAndWater();
    testPaladinShovesClericFromBankToBank();
    testPushPowerCanShoveProtectedClericAcrossLethalTerrain();
    testClericShoveChecksThreatAtLanding();
    testPusherWillNotFallAfterShovingClericToSafety();
    testLinkedRockCanRemoveProtectionGainedDuringClericShove();
    testKnightPushesClericBeyondEveryBoardEdge();
    testClericShoveStaysAtomicAndSharingRequiresAnAttack();
    testOnePointOfPushPowerShovesOneHero();
    testHeroesWithoutPushPowerShoveNobody();
    testPushLimitCountsHeroesInTheLine();
    testKnightShovesClericLineAcrossGapUnderOneAura();
    testRoundRockDefinitionsAndGroundBehavior();
    testRoundRockSkipsToShoreAndSinksAtBlockers();
    testRoundRockRidesLilyPadToShoreOrObstacle();
    testRoundRockWakeMovesSidePadsPerpendicularInEveryDirection();
    testRockDrivenPadStopsBeforeBanksAndFilledWaterInEveryDirection();
    testKnightShovesGoOntoPads();
    testLinkedPadsDriftAndSpellsPutRocksOnPads();
    testWaterStreamTileDefinitions();
    testLilyPadFloatsAndCarriesStackOnStreams();
    testWaterStreamsCarryInAllDirectionsAndRespectRate();
    testWaterStreamsCarryStackAroundEveryCorner();
    testHeroesStepOntoPadsAndPushWhatStandsOnThem();
    testWaterStreamPlatformCollisionsStayAtomic();
    testEveryHeroBoardsFloatingPadsFromShoreAndDismounts();
    testWaterStreamsStopPadsAtBanksAndNothingBeachesThem();
    testWaterStreamsKeepDrowningAndFilledWaterBehavior();
    testRobotPatrolAndReversal();
    testRobotAvoidsWaterAndDrops();
    testRobotPushesOneUnitIncludingHero();
    testRobotCarriesStackAndHeroAndCanBePushed();
    testRobotRiderHeadroomIsAtomic();
    testRobotScopeLocksAndTurnPersistence();
    testPressurePlateActivityTracksIntermediateFastSteps();
    testLeverActivationUsesStartingBoardAndCanonicalOrder();
    testInvalidReflectionPreservesIndependentLeverAndButtonActivation();
    testLeversLatchAndToggleForEveryPlacement();
    testLeversAndButtonsDriveLinkedDevicesOnRisingEdges();
    testButtonPulseLifetimeAndEligibility();
    testButtonPlacementsShareActivationRules();
    testButtonsTriggerAllLinkedDevicesPerPress();
    testActivateCombinesMultipleMirrorsAndButtonsFromStartingBoard();
    testLockPlatesHoldAndReleaseUnits();
    testTurretsReactWhenBlockersLeaveTheirSightlines();
    testDeviceChangesExposeStationaryTurretTargets();
    testTurretDeathsCanOpenAnotherTurretsSightline();
    testPortalIceFallExposesStationaryHero();
    testFenceEdges();
    testFenceMovement();
    testFenceHeights();
    testPortals();
    testInitialState();
    testEachAuthoredHeroKeepsItsOwnCharacterAbility();
    testWardrobeSwapsCharactersAndRemembersThePreviousOne();
    testWardrobeOnlyChangesAHeroThatGoesTheWholeWayThrough();
    testLorekeeperUsesRogueMovementRules();
    testStepMovesPlayer();
    testStepIsPure();
    testPushRock();
    testPushedBlocksCarryTheirWholeStack();
    testWhatHasNoRoomOnAPushedBlockStaysBehind();
    testRoundRockCarriesRiderOntoPadWithHeadroom();
    testPushBlocked();
    testLinkedObjectsRepeatSuccessfulMovesWhenAble();
    testBlockedAndDifferentlyColoredLinkedObjectsStayPut();
    testDruidCrystallizesLivingUnitsWithoutPushing();
    testRangerUsesSinglePushAndCanGainAbilities();
    testKnightPushesAnUnlimitedMixedChain();
    testHeroCarryCapacityAndCrushing();
    testCarrierDeathDropsRiders();
    testUnitsFallOntoWhatSank();
    testUnitsFallWhenTheirSupportLeaves();
    testFallingUnitsCrushHeroesThroughTheirLoad();
    testCarriedStackTurnsWithHero();
    testStationaryCarryTurnLeavesRiderOnWardrobe();
    testStationaryCarriedTurretSweepsOnlyOnTurn();
    testRotatorTurnsCarriedStack();
    testOpeningGateDropsRockOntoKnight();
    testKnightChainPushIsAtomicWhenItsTailIsBlocked();
    testKnightCanPushAnEnemyButStillSuffersItsAttack();
    testThiefCompulsivelyPullsTrailingMovables();
    testWitchCompulsivelySwapsWithVisibleMovables();
    testWitchSwapUsesNearestTargetAndRequiresClearSight();
    testBardMovesNearbyMovableUnitsInItsDirection();
    testOnlyThePlayedBardSings();
    testBardAuraMovesAreIndependentAndPushNothing();
    testIceSlidesOneTilePerStep();
    testPlayerMovesWhileIceSlides();
    testPlayerMovesWhileConveyorCarriesRock();
    testConveyorMovesRockEachStep();
    testEnemyUsesConveyorsAndIceMomentum();
    testConveyorBlocked();
    testConveyorRockBlockedByPlayer();
    testConveyorRockIntoWater();
    testIceIntoWater();
    testPlayerSlidesOnFallenIce();
    testSlideMomentumOverridesInput();
    testPressurePlatesDoNotLockEnd();
    testClosedGateBlocksMovementAndLinkedPlateOpensIt();
    testClosedGateIsAFloorAndOpeningDropsTheStackOnIt();
    testHeroWalksOnClosedGateAndFallsThroughOpenOne();
    testClosingGateDestroysWhateverIsInside();
    testStartOpenGateInvertsAndClosesWhenPressed();
    testStartOpenGateDropsWhatRestsOnItWhenReleased();
    testGateDropJoinsClosureWithoutTakingInput();
    testRotatorTurnsOccupantOncePerPress();
    testCounterClockwiseRotatorAndPressedStart();
    testRotatedTurretReaimsAndFires();
    testRotatorTurnsHeroesAndEnemiesOutsideTheScope();
    testRotationHelpers();
    testUnitsAuthoredOnPlatesUseThem();
    testVerticalMirrorsReflectThroughGrates();
    testVerticalMirrorsStopAtElevatorPlatforms();
    testVerticalMirrorTiles();
    testMirrorOnRotatorTurnsAndReflectsDifferently();
    testEndsTravelOnTheirAuthoredMovableSupports();
    testPistonCarriesAnEndOnItsPushedRock();
    testMirrorsPushAndReflectFromTheirCurrentCell();
    testPushingMirrorReleasesPressurePlate();
    testMirrorOnPressurePlateHoldsItPressed();
    testStateDeltaCarriesMirrorTurns();
    testElevatorCallsAndBoarding();
    testElevatorCallsOnlyFromTheEmptyStop();
    testCrumblingFloor();
    testCrumblingFloorInteractions();
    testElevatorSupportAndStacking();
    testBlockedElevatorStaysAndKeepsItsPhase();
    testHeroRidesAnElevatorAndTurretsSeeTheArrival();
    testStateDeltaCarriesElevators();
    testMinecartCarriesRiderAndPingPongsBetweenStops();
    testMovableCanOccupyAndRideMinecartCell();
    testBlockedMinecartKeepsItsStopAndPhase();
    testMinecartLoopKeepsCirclingInSelectedDirection();
    testScopedHeroActivatesAuthoredMinecartLoop();
    testStateDeltaCarriesMinecarts();
    testMinecartGateAdmitsCartsWithAnyLoad();
    testPlayerRefusesToWalkIntoWater();
    testPlayerCanSlideIntoWater();
    testRockFillsWater();
    testLadderClimb();
    testLadderClimbBlockedByMovable();
    testPlayerRefusesToWalkIntoTheVoid();
    testPushBeyondEveryBoardEdgeFallsIntoAir();
    testSupportedDropIsStillAllowed();
    testPushIntoVoidRespectsCapacity();
    testConveyorCanCarryRiderIntoVoid();
    testConveyorCarriesPlayer();
    testFastConveyorRate();
    testFastPlayerRate();
    testFastSlideRate();
    testZeroRateFreezesSource();
    testContestedConveyorDestinationBlocksEveryMover();
    testPlayerAndMovableContestingDestinationBothWait();
    testConveyorChainMovesIntoVacatedCells();
    testHeadOnSlidesStopWithoutOverlap();
    testEveryLinkedPressurePlateMustHaveLiveOccupant();
    testEveryMirrorOrientationReflectsBothWays();
    testASwapNeedsItsGatesOpenBefore();
    testPlainMirrorsReflectNothingOnActivate();
    testPlainMirrorKeepsItsKindThroughPushesAndTurns();
    testPlainMirrorTurnsAMagicMirrorsReflection();
    testMirrorsOnlyReflectOrganicMovables();
    testMirrorsReflectEveryHeroCharacter();
    testNonOrganicMovablesStillOccludeMirrorRays();
    testMirrorReflectsMovablesAndStopsAtNearestEntity();
    testMirrorOnlyReflectsClosestUnitAcrossBothRays();
    testMirrorEquallyCloseUnitsConflict();
    testInvalidMirrorBeamPreviewsCoverSightlinesAndDestinations();
    testMirrorClosestEnemyAndInactiveUnits();
    testMirrorClosestUnitUsesPortalRayDistance();
    testMirrorReflectsEnemiesAsMovableEntities();
    testMirrorChainsWithoutReusingAMirror();
    testInvalidMirrorOutputRejectsWholeActivation();
    testMirrorCanTeleportPlayerIntoWater();
    testMirrorNoVisibilityIsNoOp();
    testEquidistantMirrorsDuplicatePlayers();
    testPlayerCopiesShareMovementAndCanDuplicateAgain();
    testMirrorClonesMoveIndependentlyAndMerge();
    testEveryPlayerMustReachAnActiveEnd();
    testEveryEndMustHoldAHero();
    testEnemySpawnsOutsideStaticGridAndKillsAdjacentPlayer();
    testEnemyDoesNotAttackDiagonallyAndCanBePushed();
    testMovingBlockPushesEnemy();
    testTurretsSpawnWithCardinalFacingAndCanBePushed();
    testTurretKillsAPlayerWhoMovesIntoLineOfSight();
    testRockAndWallBlockTurretLineOfSight();
    testTurretKillsAnEnemyMovedIntoLineOfSight();
    testTurretKillsAnotherTurretMovedIntoLineOfSight();
    testTurretsIgnoreMovingBeamEmittersAndOtherNonOrganicItems();
    testIgnoredBeamEmittersStillShieldOrganicTargetsFromTurrets();
    testTurretsSpareCrystals();
    testMutuallyFacingTurretsDestroyEachOtherWithoutMovement();
    testEnemiesFightEnemiesAndTurretsBesideThem();
    testPushedEnemiesFightAsTheyArrive();
    testEmptyScopeIsTheWholeWorldStep();
    testScopeLeavesAmbientMotionAlone();
    testOutOfScopeEntitiesStillBlock();
    testPushingBringsTheMovableIntoTheClosure();
    testScopedSlideDoesNotMoveThePlayer();
    testScopedActionDoesNotKillABystander();
    testShovingAnEnemyPullsItsVictimIntoTheClosure();

    if (failures == 0) {
        std::cout << "All " << checks << " checks passed.\n";
        return 0;
    }

    std::cerr << failures << " of " << checks << " checks failed.\n";
    return 1;
}
