// Headless tests for the step-based gameplay rules engine. No SDL/Vulkan
// dependencies: this file compiles against Level, TileTypes, and Rules only.

#include "TestHarness.hpp"

#include "engine/Level.hpp"
#include "engine/Rules.hpp"
#include "engine/StateDelta.hpp"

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

Level makeLevel(
    const std::vector<std::vector<std::string>>& layers,
    CharacterType character = CharacterType::Rogue)
{
    return Level::loadFromDefinition(
        { .layers = layers, .character = character }, "test level");
}

GridPosition3 cell(int x, int y, int z)
{
    return { x, y, z };
}

GameState forcePushState(const Level& level)
{
    auto state = rules::initialState(level);
    state.players[0].abilityGrants.grant(CharacterAbility::ForcePush);
    state.players[0].facing = MoveDirection::Right;
    return state;
}

void testForcePushPickupAndNearestValidDestination()
{
    TEST("Force Push is collected by walking and Activate sends only the adjacent movable");
    auto layers = Level::LayerRows { { "......." }, { "C R##  " } };
    layers[1][0][1] = tileTypeToChar(TileType::PowerupForcePush);
    const auto level = makeLevel(layers, CharacterType::Engineer);
    const auto before = rules::initialState(level);
    CHECK(before.collectedPowerups.empty());
    const auto pickedUp = rules::step(level, before, MoveDirection::Right);
    CHECK(pickedUp.collectedPowerups == std::vector<GridPosition3> { cell(1, 0, 1) });
    CHECK(pickedUp.players[0].abilities(level.character()).has(CharacterAbility::ForcePush));
    CHECK(pickedUp.players[0].abilities(level.character()).pushPower == 0);
    auto collectedAgain = pickedUp;
    CHECK(!rules::collectPowerups(level, collectedAgain));
    CHECK(rules::step(level, pickedUp, MoveDirection::Right) == pickedUp);
    const auto activated = rules::previewActivation(level, pickedUp);
    CHECK(activated.has_value());
    if (!activated) return;
    CHECK(activated->after.players == pickedUp.players);
    CHECK(activated->after.movables[0].cell == cell(5, 0, 1));
    CHECK(activated->forcePushPlayers == std::vector<EntityId> { pickedUp.players[0].id });
    CHECK(activated->forcePushedMovables == std::vector<EntityId> { pickedUp.movables[0].id });
    CHECK(activated->after.players[0].abilities(level.character()).has(CharacterAbility::ForcePush));
    auto undone = activated->after;
    StateDelta::between(pickedUp, activated->after).inverted().applyTo(undone);
    CHECK(undone == pickedUp);
    StateDelta::between(before, pickedUp).inverted().applyTo(undone);
    CHECK(undone == before);
    CHECK(rules::initialState(level) == before);

    TEST("Force Push stops at the first empty valid cell and requires an adjacent target");
    const auto ordinary = makeLevel({ { "......" }, { "CR #  " } });
    const auto nearby = rules::activate(ordinary, forcePushState(ordinary));
    CHECK(nearby && nearby->movables[0].cell == cell(2, 0, 1));
    const auto distant = makeLevel({ { "......" }, { "C R   " } });
    CHECK(!rules::activate(distant, forcePushState(distant)));
    auto wrongFacing = forcePushState(ordinary);
    wrongFacing.players[0].facing = MoveDirection::Down;
    CHECK(!rules::activate(ordinary, wrongFacing));
}

void testForcePushCascadesAndFailuresAreAtomic()
{
    TEST("Force Push cascades from the first valid cell across separate walls");
    const auto level = makeLevel({ { "......." }, { "CR#R#  " } });
    const auto before = forcePushState(level);
    const auto result = rules::previewActivation(level, before);
    CHECK(result.has_value());
    if (!result) return;
    CHECK(result->after.players == before.players);
    CHECK(result->after.movables[0].cell == cell(3, 0, 1));
    CHECK(result->after.movables[1].cell == cell(5, 0, 1));
    CHECK(result->forcePushedMovables.size() == 2);
    const auto blocked = makeLevel({ { "....." }, { "CR#R#" } });
    CHECK(!rules::activate(blocked, forcePushState(blocked)));
    const auto heroBlocked = makeLevel({ { "...." }, { "CRQ " } });
    CHECK(!rules::activate(heroBlocked, forcePushState(heroBlocked)));
    const auto enemyBlocked = makeLevel({ { "...." }, { "CRN " } });
    CHECK(!rules::activate(enemyBlocked, forcePushState(enemyBlocked)));

    TEST("Force Push skips a locked destination block but cannot launch a locked target");
    const auto locked = Level::loadFromDefinition({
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
    auto layers = Level::LayerRows { { "......" }, { "C     " } };
    layers[1][0][1] = tileTypeToChar(TileType::PowerupForcePush);
    const auto level = makeLevel(layers);
    const auto fast = rules::step(level, rules::initialState(level), MoveDirection::Right,
        { .playerMove = 3 });
    CHECK(fast.players[0].cell == cell(3, 0, 1));
    CHECK(fast.players[0].abilities(level.character()).has(CharacterAbility::ForcePush));
    CHECK(fast.collectedPowerups == std::vector<GridPosition3> { cell(1, 0, 1) });
    const auto occupied = Level::loadFromDefinition({
        .layers = { { "...." }, { "C   " } },
        .plates = { { .cell = cell(0, 0, 1), .tile = TileType::PowerupForcePush } },
    }, "initial powerup occupant");
    const auto initial = rules::initialState(occupied);
    CHECK(initial.players[0].abilities(occupied.character()).has(CharacterAbility::ForcePush));
    CHECK(initial.collectedPowerups == std::vector<GridPosition3> { cell(0, 0, 1) });

    TEST("Activate collects a powerup reached by a linked minecart rider");
    auto cartLayers = Level::LayerRows { { "....." }, { " CM-_" }, { "  R  " }, { "     " } };
    cartLayers[3][0][4] = tileTypeToChar(TileType::PowerupForcePush);
    const auto cart = Level::loadFromDefinition({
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
        const auto level = makeLevel({ { "......" }, { "CR#   " } });
        auto before = forcePushState(level);
        before.movables[0].type = type;
        before.movables[0].quarterTurns = 2;
        const auto result = rules::activate(level, before);
        CHECK(result.has_value());
        if (!result) continue;
        CHECK(result->movables[0].id == before.movables[0].id);
        CHECK(result->movables[0].type == type);
        CHECK(result->movables[0].quarterTurns == 2);
        CHECK(result->movables[0].cell == cell(3, 0, 1));
    }

    TEST("Force Push does not seed blocked ice momentum");
    const auto icy = makeLevel({ { "......" }, { "CR# # " } });
    auto iceBefore = forcePushState(icy);
    iceBefore.movables[0].type = TileType::Ice;
    const auto iceStopped = rules::activate(icy, iceBefore);
    CHECK(iceStopped && iceStopped->movables[0].cell == cell(3, 0, 1));
    CHECK(iceStopped && !iceStopped->movables[0].sliding);
    CHECK(iceStopped && !rules::hasPendingMotion(icy, *iceStopped));

    TEST("Force Push carries a block's riders and resolves its destination fall");
    const auto level = makeLevel({ { "......." }, { ".. #   " }, { "CR#    " }, { "       " } });
    auto before = forcePushState(level);
    before.players.push_back({ .id = 50, .cell = cell(1, 0, 3),
        .character = CharacterType::Rogue, .controller = 50 });
    const auto result = rules::activate(level, before);
    CHECK(result.has_value());
    CHECK(result && result->movables[0].cell == cell(3, 0, 2));
    CHECK(result && result->players[1].cell == cell(3, 0, 3));
    CHECK(result && result->players[0] == before.players[0]);

    const auto fallLevel = makeLevel({ { "......" }, { "..    " }, { "CR#   " } });
    const auto fallen = rules::activate(fallLevel, forcePushState(fallLevel));
    CHECK(fallen && fallen->movables[0].cell == cell(3, 0, 1));
    CHECK(fallen && !fallen->movables[0].dead);
}

void testForcePushComposesWithSwitchesAndMirrors()
{
    TEST("Force Push and occupied buttons share Activate");
    const auto level = Level::loadFromDefinition({
        .layers = { { "......" }, { "CR# G " } },
        .gates = { { .cell = cell(4, 0, 1), .pressurePlates = { cell(0, 0, 1) } } },
        .plates = { { .cell = cell(0, 0, 1), .tile = TileType::Button } },
    }, "Force Push button");
    const auto result = rules::previewActivation(level, forcePushState(level));
    CHECK(result && result->after.movables[0].cell == cell(3, 0, 1));
    CHECK(result && !result->after.activeButtons.empty());
    CHECK(result && rules::isGateOpen(level, result->after, level.gates()[0]));

    TEST("Force Push releases physical plates and marks global signal activity");
    const auto plate = Level::loadFromDefinition({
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
        auto layers = Level::LayerRows {
            { ".......", ".......", ".......", ".......", "......." },
            { "  3    ", "       ", "  C    ", "       ", "  2    " },
        };
        if (invalidMirror) layers[1][0][0] = '#';
        const auto mirrors = makeLevel(layers);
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
    auto layers = Level::LayerRows { { ".....", ".....", "....." },
        { " #   ", " CR  ", "     " } };
    layers[1][2][1] = tileTypeToChar(TileType::Gem);
    const auto level = makeLevel(layers, CharacterType::Engineer);
    auto state = rules::initialState(level);
    state.players[0].facing = MoveDirection::Down;
    CHECK(rules::heroAbilities(level, state, 0).pushPower == 0);
    CHECK(rules::step(level, state, MoveDirection::Up) == state);
    CHECK(rules::step(level, state, MoveDirection::Right) == state);
    const auto walked = rules::step(level, state, MoveDirection::Down);
    CHECK(walked.players[0].cell == cell(1, 2, 1));
    CHECK(rules::movableAt(walked, cell(1, 2, 1)) != nullptr);
    const auto turned = rules::step(level, walked, MoveDirection::Left);
    CHECK(turned.players[0].cell == cell(0, 2, 1));
    CHECK(rules::playerFacing(turned.players[0]) == MoveDirection::Left);
    CHECK(turned.movables == state.movables);

    state.players[0].character = CharacterType::Cleric;
    CHECK(rules::step(level, state, MoveDirection::Down).players[0].cell == state.players[0].cell);
}

void testEngineerCarriesSeveralGemsAndPlacesOnlyInEmptySlots()
{
    TEST("Engineer carries several exact gem identities and places them one at a time");
    auto layers = Level::LayerRows { { "......" }, { "C     " } };
    layers[1][0][1] = tileTypeToChar(TileType::Gem);
    layers[1][0][2] = tileTypeToChar(TileType::Gem);
    layers[1][0][4] = tileTypeToChar(TileType::GemReceiver);
    layers[1][0][5] = tileTypeToChar(TileType::GemReceiver);
    const auto level = makeLevel(layers, CharacterType::Engineer);
    const auto before = rules::initialState(level);
    CHECK(!rules::handleGem(level, before));
    const auto atFirst = rules::step(level, before, MoveDirection::Right);
    CHECK(!rules::activate(level, atFirst));
    const auto first = rules::handleGem(level, atFirst);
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
    const auto atSecond = rules::step(level, *first, MoveDirection::Right);
    const auto second = rules::handleGem(level, atSecond);
    CHECK(second.has_value());
    if (!second) return;
    CHECK((second->players[0].carriedGems == std::vector<EntityId> { firstId, secondId }));
    const auto emptyFloor = rules::step(level, *second, MoveDirection::Right);
    CHECK(!rules::handleGem(level, emptyFloor));
    const auto atSlot = rules::step(level, emptyFloor, MoveDirection::Right);
    const auto placed = rules::handleGem(level, atSlot);
    CHECK(placed.has_value());
    if (!placed) return;
    CHECK(placed->players[0].carriedGems == std::vector<EntityId> { firstId });
    CHECK(placed->movables[0].dead);
    CHECK(!placed->movables[1].dead);
    CHECK(placed->movables[1].id == secondId);
    CHECK(placed->movables[1].cell == cell(4, 0, 1));
    CHECK(rules::isGemReceiverActive(level, *placed, cell(4, 0, 1)));
    const auto atOtherSlot = rules::step(level, *placed, MoveDirection::Right);
    const auto final = rules::handleGem(level, atOtherSlot);
    CHECK(final && final->players[0].carriedGems.empty());
    CHECK(final && rules::gemReceiversFilled(level, *final));
    const auto pickedBackUp = rules::handleGem(level, *placed);
    CHECK(pickedBackUp && pickedBackUp->players[0].carriedGems.size() == 2);
    CHECK(pickedBackUp && !rules::isGemReceiverActive(level, *pickedBackUp, cell(4, 0, 1)));
    restored = *placed;
    StateDelta::between(atSlot, *placed).inverted().applyTo(restored);
    CHECK(restored == atSlot);

    auto blocked = atSlot;
    blocked.movables.push_back({ .id = 100, .type = TileType::Rock, .cell = cell(4, 0, 1) });
    CHECK(!rules::handleGem(level, blocked));
    auto otherHero = atFirst;
    otherHero.players[0].character = CharacterType::Rogue;
    CHECK(!rules::handleGem(level, otherHero));
    CHECK(!rules::handleGem(level, atFirst, 999));
    CHECK(rules::handleGem(level, atFirst, rules::playerControllerId(atFirst, 0)).has_value());
}

void testEngineerPickupWithdrawsGemPoweredTerrainProtection()
{
    TEST("Engineer pickup immediately disables receiver beams and terrain protection");
    auto layers = Level::LayerRows { { "......", "......" }, { "C     ", "   #  " } };
    layers[1][0][1] = tileTypeToChar(TileType::Gem);
    layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterGreenEast);
    const auto level = Level::loadFromDefinition({ .layers = layers,
        .plates = { { .cell = cell(1, 0, 1), .tile = TileType::GemReceiver } },
        .character = CharacterType::Engineer }, "Engineer beam power");
    auto state = rules::initialState(level);
    state.players[0].cell = cell(1, 0, 1);
    state.players.push_back({ .id = 50, .cell = cell(3, 1, 1),
        .character = CharacterType::Rogue, .controller = 50 });
    CHECK(rules::gemReceiversFilled(level, state));
    const auto handled = rules::handleGem(level, state);
    CHECK(handled.has_value());
    CHECK(handled && handled->players[1].dead);
    CHECK(handled && !handled->players[0].dead);
    CHECK(handled && !rules::gemReceiversFilled(level, *handled));
}

Level enemyGateLevel(Level::LayerRows layers, GridPosition3 gate,
    bool startOpen = false, CharacterType character = CharacterType::Rogue)
{
    layers[gate.z][gate.y][gate.x] = tileTypeToChar(TileType::EnemyGate);
    return Level::loadFromDefinition({
        .layers = std::move(layers),
        .gates = { Level::Gate { .cell = gate, .color = enemyGateColor,
            .startOpen = startOpen, .enemyGate = true } },
        .character = character,
    }, "enemy gate test");
}

void testEnemyGatesCountLivingEnemiesAndTurrets()
{
    TEST("enemy gates count living enemies and turrets, including zero enemies");
    for (const bool startOpen : { false, true }) {
        const auto level = enemyGateLevel({ { "......" }, { "C Nn G" } }, cell(5, 0, 1), startOpen);
        auto state = rules::initialState(level);
        const auto open = [&] { return rules::isGateOpen(level, state, level.gates()[0]); };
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
        state.movables.push_back({ .type = TileType::Rock, .cell = level.gates()[0].cell });
        CHECK(open()); // indestructible blockers still hold gates open
    }
}

void testEnemyGatesReactToDeathsAndCrystallizationInTheSameStep()
{
    TEST("enemy gates react to mutual turret kills and preserve undo deltas");
    const auto turrets = enemyGateLevel({ { ".....", "....." },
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
    const auto support = enemyGateLevel({ { ".....", "....." },
        { "e   w", "  G  " }, { "     ", "  C  " } }, cell(2, 1, 1));
    const auto dropped = rules::step(support, rules::initialState(support));
    CHECK(dropped.players[0].cell == cell(2, 1, 1));
    CHECK(!dropped.players[0].dead);

    TEST("inverted enemy gate closing crushes its occupant in the same step");
    const auto inverted = enemyGateLevel({ { ".....", "....." },
        { "e   w", "C G  " } }, cell(2, 1, 1), true);
    auto occupied = rules::initialState(inverted);
    occupied.players[0].cell = cell(2, 1, 1);
    const auto crushed = rules::step(inverted, occupied);
    CHECK(crushed.players[0].dead);

    TEST("enemy gates react to crystallization and restoration");
    for (const bool startOpen : { false, true }) {
        const auto level = enemyGateLevel({ { "....." }, { "CNG  " } },
            cell(2, 0, 1), startOpen, CharacterType::CrystalDruid);
        const auto initial = rules::initialState(level);
        const auto crystal = rules::step(level, initial, MoveDirection::Right);
        CHECK(crystal.enemies.empty());
        CHECK(crystal.movables.size() == 1);
        CHECK(crystal.movables[0].type == TileType::Crystal);
        CHECK(rules::isGateOpen(level, crystal, level.gates()[0]) != startOpen);
        const auto revived = rules::step(level, crystal, MoveDirection::Right);
        CHECK(revived.enemies.size() == 1);
        CHECK(revived.movables.empty());
        CHECK(rules::isGateOpen(level, revived, level.gates()[0]) == startOpen);
    }

    TEST("enemy gates react when the last enemy is pushed into water");
    const auto water = enemyGateLevel({ { "..W.." }, { "CNG  " } }, cell(2, 0, 1), true);
    // Put the water beside the enemy; the inverted gate occupies another cell.
    auto state = rules::initialState(water);
    state.enemies[0].cell = cell(1, 0, 1);
    // The open gate lets the enemy fall into the water beneath it.
    state = rules::step(water, state, MoveDirection::Right);
    CHECK(state.enemies[0].fallen || state.enemies[0].dead);
    CHECK(!rules::isGateOpen(water, state, water.gates()[0]));
}

void testClericCannotPushAndResistsAttacks()
{
    TEST("cleric cannot push blocks or enemies and resists attacks");
    for (const char blocker : std::string("RI1eN")) {
        const Level level = makeLevel({ { "...." },
            { std::string("C") + blocker + "  " } }, CharacterType::Cleric);
        const auto before = rules::initialState(level);
        const auto after = rules::step(level, before, MoveDirection::Right);
        CHECK(after.players[0].cell == before.players[0].cell);
        CHECK(after.movables == before.movables);
        CHECK(after.enemies == before.enemies);
        CHECK(!after.players[0].dead);
    }
    const Level enemy = makeLevel({ { "....", "...." },
        { "C   ", " N  " } }, CharacterType::Cleric);
    const auto attacked = rules::step(enemy, rules::initialState(enemy), MoveDirection::Right);
    CHECK(attacked.players[0].cell == cell(1, 0, 1));
    CHECK(!attacked.players[0].dead);
    CHECK(rules::clericGravityProtection(enemy, attacked)[0]);
}

void testClericWalksOverWaterAndAirOnlyWhileAttacked()
{
    TEST("cleric walks over water and air only while attacked");
    for (const std::string floor : { ".WWWW.", ".    ." }) {
        const Level level = makeLevel({ { "......", floor },
            { " C    ", "e     " } }, CharacterType::Cleric);
        const auto before = rules::initialState(level);
        CHECK(!rules::clericGravityProtection(level, before)[0]);
        const auto entered = rules::stepWithEvents(level, before, MoveDirection::Down);
        CHECK(entered.state.players[0].cell == cell(1, 1, 1));
        CHECK(!entered.state.players[0].dead);
        CHECK(!entered.state.players[0].drowned);
        CHECK(entered.turretShots.size() == 1);
        CHECK(rules::clericGravityProtection(level, entered.state)[0]);
        const auto walking = rules::step(level, entered.state, MoveDirection::Right);
        CHECK(walking.players[0].cell == cell(2, 1, 1));
        CHECK(!walking.players[0].dead);
        const auto exited = rules::step(level, walking, MoveDirection::Up);
        CHECK(exited.players[0].cell == cell(2, 0, 1));
        CHECK(!rules::clericGravityProtection(level, exited)[0]);

        auto noAttack = before;
        noAttack.movables[0].dead = true;
        const auto fell = rules::step(level, noAttack, MoveDirection::Down);
        CHECK(fell.players[0].cell == cell(1, 1, floor[1] == 'W' ? 1 : 0));
        CHECK(fell.players[0].dead);
        CHECK(fell.players[0].drowned == (floor[1] == 'W'));
        CHECK(!rules::clericGravityProtection(level, fell)[0]);
    }
}

void testClericProtectsOnlyCardinalAlliesAndDoesNotRelay()
{
    TEST("cleric protects cardinal allies against enemies and turrets without relaying");
    const Level level = makeLevel({ { ".....", ".....", ".....", "....." },
        { " NN  ", "eQC K", "  UQ ", "     " } }, CharacterType::Cleric);
    auto before = rules::initialState(level);
    // Concrete hero tiles override the legacy Cleric start.
    CHECK(before.players[1].character == CharacterType::Cleric);
    auto protection = rules::clericGravityProtection(level, before);
    CHECK(protection[0]); // west ally
    CHECK(protection[1]); // attacked Cleric
    CHECK(!protection[2]); // two cells east, no relay
    CHECK(protection[3]); // south ally
    CHECK(!protection[4]); // diagonal ally
    auto entering = before;
    entering.players[0].cell = cell(1, 2, 1);
    const auto after = rules::scopedStepWithEvents(level, entering, MoveDirection::Up,
        {}, { .actors = { entering.players[0].id } });
    CHECK(!after.state.players[0].dead); // survives adjacency and a clear shot
    CHECK(!after.state.players[1].dead);

    before.players[0].cell = cell(2, 1, 2);
    CHECK(!rules::clericGravityProtection(level, before)[0]);
    before.enemies[0].dead = true;
    before.enemies[1].dead = true;
    // The west hero no longer occludes the turret; Cleric remains targeted.
    CHECK(rules::clericGravityProtection(level, before)[1]);
    before.movables[0].dead = true;
    CHECK(std::ranges::none_of(rules::clericGravityProtection(level, before),
        [](char value) { return value != 0; }));
}

void testClericLosesGravityImmediatelyWhenSightlineCloses()
{
    TEST("cleric and adjacent ally fall when an out-of-scope attack is blocked");
    for (const bool water : { false, true }) {
        const Level level = makeLevel({
            { "....", water ? "..WW" : "..  ", "...." },
            { " v  ", "e C ", "    " } }, CharacterType::Cleric);
        auto before = rules::initialState(level);
        before.movables.push_back({ .id = 1234, .type = TileType::Rock, .cell = cell(1, 0, 1) });
        before.players.push_back({ .id = 1235, .cell = cell(3, 1, 1),
            .character = CharacterType::Rogue, .controller = 1235 });
        CHECK(rules::clericGravityProtection(level, before)[0]);
        CHECK(rules::clericGravityProtection(level, before)[1]);
        const auto result = rules::scopedStepWithEvents(level, before, std::nullopt,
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
    const Level level = makeLevel({ { ".....", ".WWW.", "....." },
        { "  N  ", "  C  ", " Q   " } }, CharacterType::Cleric);
    const auto before = rules::initialState(level);
    const auto allyId = before.players[1].id;
    const auto after = rules::scopedStep(level, before, MoveDirection::Up,
        {}, { .actors = { allyId } });
    CHECK(after.players[1].cell == cell(1, 1, 1));
    CHECK(!after.players[1].dead);
    CHECK(rules::clericGravityProtection(level, after)[1]);
    const auto leaving = rules::scopedStep(level, after, MoveDirection::Down,
        {}, { .actors = { allyId } });
    CHECK(leaving.players[1].cell == cell(1, 2, 1));
    CHECK(!rules::clericGravityProtection(level, leaving)[1]);
    auto noAttack = before;
    noAttack.enemies[0].dead = true;
    const auto fell = rules::scopedStep(level, noAttack, MoveDirection::Up,
        {}, { .actors = { allyId } });
    CHECK(fell.players[1].cell == cell(1, 1, 1));
    CHECK(fell.players[1].dead);
    CHECK(fell.players[1].drowned);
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
        const auto level = makeLevel(layers, CharacterType::Cleric);
        const auto before = rules::initialState(level);
        const auto knightId = before.players[1].id;
        const rules::StepScope knight { .actors = { knightId } };
        CHECK(!rules::clericAttackProtection(level, before)[1]);
        CHECK(!rules::clericGravityProtection(level, before)[0]);
        CHECK(!rules::clericGravityProtection(level, before)[1]);

        const auto entered = rules::scopedStepWithEvents(level, before,
            MoveDirection::Up, {}, knight);
        CHECK(entered.state.players[1].cell == cell(2, 3, 1));
        CHECK(!entered.state.players[1].dead);
        CHECK(!entered.state.players[1].drowned);
        CHECK(!entered.state.players[0].dead);
        CHECK(entered.turretShots.size() == 1);
        if (!entered.turretShots.empty()) {
            CHECK(entered.turretShots[0].target.id == knightId);
        }
        const auto attacks = rules::clericAttackProtection(level, entered.state);
        const auto gravity = rules::clericGravityProtection(level, entered.state);
        CHECK(attacks[0]);
        CHECK(attacks[1]);
        CHECK(gravity[0]); // Sharing active protection also protects the Cleric.
        CHECK(gravity[1]);

        if (support == '.') {
            const auto outside = rules::scopedStep(level, entered.state,
                MoveDirection::Right, {}, knight);
            CHECK(outside.players[1].cell == cell(3, 3, 1));
            CHECK(outside.players[1].dead);
            CHECK(!outside.players[0].dead);
            auto noCleric = before;
            noCleric.players[0].dead = true;
            CHECK(rules::scopedStep(level, noCleric,
                MoveDirection::Up, {}, knight).players[1].dead);
        } else {
            auto noAttack = before;
            noAttack.movables[0].dead = true;
            const auto fell = rules::scopedStep(level, noAttack,
                MoveDirection::Up, {}, knight);
            CHECK(fell.players[1].cell == cell(2, 3, support == 'W' ? 1 : 0));
            CHECK(fell.players[1].dead);
            CHECK(fell.players[1].drowned == (support == 'W'));
        }
        auto restored = entered.state;
        StateDelta::between(before, entered.state).inverted().applyTo(restored);
        CHECK(restored == before);
    }
}

void testKnightInterceptsTurretShotBesideCleric()
{
    TEST("Knight intercepts a turret shot without losing the Cleric's shared immunity");
    const auto level = makeLevel({ { ".....", "....." },
        { "e  C ", "  K  " } }, CharacterType::Cleric);
    const auto before = rules::initialState(level);
    CHECK(rules::clericGravityProtection(level, before)[0]);
    const auto after = rules::scopedStepWithEvents(level, before, MoveDirection::Up,
        {}, { .actors = { before.players[1].id } });
    CHECK(after.state.players[1].cell == cell(2, 0, 1));
    CHECK(!after.state.players[0].dead);
    CHECK(!after.state.players[1].dead);
    CHECK(after.turretShots.size() == 1);
    if (!after.turretShots.empty()) {
        CHECK(after.turretShots[0].target.id == before.players[1].id);
    }
    CHECK(rules::clericAttackProtection(level, after.state)[1]);
    CHECK(rules::clericGravityProtection(level, after.state)[0]);
    CHECK(rules::clericGravityProtection(level, after.state)[1]);
}

void testIdleClericSharesAttackImmunityWithAllFourNeighbours()
{
    TEST("idle Cleric protects cardinal neighbours without extending or relaying the aura");
    const auto level = makeLevel({ { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "  C  ", "     ", "     " } }, CharacterType::Cleric);
    auto state = rules::initialState(level);
    for (const auto direction : { MoveDirection::Up, MoveDirection::Down,
            MoveDirection::Left, MoveDirection::Right }) {
        state.players.push_back({ .cell = rules::movementTarget(cell(2, 2, 1), direction),
            .character = CharacterType::Knight });
    }
    state.players.push_back({ .cell = cell(3, 3, 1), .character = CharacterType::Knight });
    state.players.push_back({ .cell = cell(2, 0, 1), .character = CharacterType::Knight });
    state.players.push_back({ .cell = cell(2, 2, 2), .character = CharacterType::Knight });
    const auto attacks = rules::clericAttackProtection(level, state);
    for (std::size_t i = 0; i < 5; ++i) CHECK(attacks[i]);
    for (std::size_t i = 5; i < attacks.size(); ++i) CHECK(!attacks[i]);
    CHECK(std::ranges::none_of(rules::clericGravityProtection(level, state),
        [](char value) { return value != 0; }));

    const auto combat = makeLevel({ { ".....", ".....", ".....", "....." },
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
    const auto turret = makeLevel({ { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "  C  ", "e K  ", "     " } }, CharacterType::Cleric);
    const auto before = rules::initialState(turret);
    const auto after = rules::scopedStepWithEvents(turret, before, MoveDirection::Up,
        {}, { .actors = { before.players[0].id } });
    CHECK(after.state.players[0].cell == cell(2, 1, 1));
    CHECK(after.state.players[1].cell == before.players[1].cell);
    CHECK(after.state.players[1].dead);
    CHECK(after.turretShots.size() == 1);

    const auto enemy = makeLevel({ { "....", "....", "....", "...." },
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
        const auto level = makeLevel({ { "...." + gap + "..." },
            { "e KC      " } }, CharacterType::Cleric);
        auto state = rules::initialState(level);
        const rules::StepScope knight { .actors = { state.players[0].id } };
        CHECK(state.players[0].character == CharacterType::Knight);
        CHECK(state.players[1].character == CharacterType::Cleric);
        CHECK(rules::clericGravityProtection(level, state)[0]);
        CHECK(rules::clericGravityProtection(level, state)[1]);
        const auto initial = state;
        for (int step = 1; step <= 5; ++step) {
            const auto after = rules::scopedStepWithEvents(level, state,
                MoveDirection::Right, {}, knight);
            CHECK(after.state.players[0].cell == cell(2 + step, 0, 1));
            CHECK(after.state.players[1].cell == cell(3 + step, 0, 1));
            CHECK(!after.state.players[0].dead);
            CHECK(!after.state.players[1].dead);
            CHECK(!after.state.players[1].drowned);
            CHECK(after.turretShots.size() == 1);
            CHECK(rules::clericGravityProtection(level, after.state)[1]);
            state = after.state;
        }
        auto noAttack = initial;
        noAttack.movables[0].dead = true;
        const auto unprotected = rules::scopedStep(level, noAttack, MoveDirection::Right, {}, knight);
        CHECK(unprotected.players[0].cell == cell(3, 0, 1));
        CHECK(!unprotected.players[0].dead);
        CHECK(unprotected.players[1].cell == cell(4, 0, gap == "WWW" ? 1 : 0));
        CHECK(unprotected.players[1].drowned == (gap == "WWW"));
        CHECK(unprotected.players[1].dead);
        rules::StepRates fast;
        fast.playerMove = 2;
        const auto twice = rules::scopedStep(level, initial, MoveDirection::Right, fast, knight);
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
    const auto level = makeLevel({ { ".....   ..." }, { "e QC       " } },
        CharacterType::Cleric);
    const auto initial = rules::initialState(level);
    auto state = initial;
    const rules::StepScope pusher { .actors = { initial.players[0].id } };
    for (int step = 1; step <= 6; ++step) {
        const auto after = rules::scopedStepWithEvents(level, state, MoveDirection::Right, {}, pusher);
        CHECK(after.playerPushedAlly);
        CHECK(after.state.players[0].cell == cell(2 + step, 0, 1));
        CHECK(after.state.players[1].cell == cell(3 + step, 0, 1));
        CHECK(!rules::anyPlayerDead(after.state));
        CHECK(rules::clericGravityProtection(level, after.state)[0]);
        CHECK(rules::clericGravityProtection(level, after.state)[1]);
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
            const auto level = makeLevel({ { "...." + gap + "..." },
                { attacksCleric ? "  QC    w " : "e QC      " } }, CharacterType::Cleric);
            const auto initial = rules::initialState(level);
            const rules::StepScope pusher { .actors = { initial.players[0].id } };
            const auto after = rules::scopedStepWithEvents(
                level, initial, MoveDirection::Right, {}, pusher);
            CHECK(after.playerPushedAlly);
            CHECK(after.state.players[0].cell == cell(3, 0, 1));
            CHECK(after.state.players[1].cell == cell(4, 0, 1));
            CHECK(!after.state.players[0].dead);
            CHECK(!after.state.players[1].dead);
            CHECK(rules::clericGravityProtection(level, after.state)[1]);
            CHECK(after.turretShots.size() == 1);
            if (!after.turretShots.empty()) {
                const std::size_t target = attacksCleric ? 1 : 0;
                CHECK(after.turretShots.front().target.id == initial.players[target].id);
            }

            auto thief = initial;
            thief.players[0].character = CharacterType::Druid;
            const auto blocked = rules::scopedStepWithEvents(
                level, thief, MoveDirection::Right, {}, pusher);
            CHECK(!blocked.playerPushedAlly);
            CHECK(blocked.state == thief);

            const auto shared = rules::scopedStepWithEvents(level, initial, MoveDirection::Right, {},
                { .actors = { initial.players[0].id, initial.players[1].id } });
            CHECK(shared.state.players[0].cell == after.state.players[0].cell);
            CHECK(shared.state.players[1].cell == cell(4, 0, attacksCleric || gap == "WWW" ? 1 : 0));
            CHECK(shared.state.players[1].dead == !attacksCleric);
            CHECK(!shared.playerPushedAlly);
        }
    }
}

void testClericShoveChecksThreatAtLanding()
{
    TEST("a shove can enter an attack but cannot carry the aura away from one");
    for (const bool entersAttack : { false, true }) {
        const auto level = makeLevel({ { "......", "....W." },
            { entersAttack ? "    N " : "  N   ", "  QC  " } }, CharacterType::Cleric);
        const auto initial = rules::initialState(level);
        CHECK(rules::clericGravityProtection(level, initial)[1] == !entersAttack);
        const auto after = rules::scopedStepWithEvents(level, initial, MoveDirection::Right, {},
            { .actors = { initial.players[0].id } });
        CHECK(after.playerPushedAlly);
        CHECK(after.state.players[1].cell == cell(4, 1, 1));
        CHECK(after.state.players[1].dead == !entersAttack);
        CHECK(after.state.players[1].drowned == !entersAttack);
    }
}

void testPusherCanFallAfterShovingClericToSafety()
{
    TEST("Paladin can lose protection while shoving the Cleric onto solid ground");
    for (const char terrain : { ' ', 'W' }) {
        const auto level = makeLevel({ { "......", std::string("..") + terrain + "..." },
            { " N    ", " QC   " }, { "      ", " R    " } }, CharacterType::Cleric);
        const auto initial = rules::initialState(level);
        CHECK(rules::clericGravityProtection(level, initial)[0]);
        const auto after = rules::scopedStepWithEvents(level, initial, MoveDirection::Right, {},
            { .actors = { initial.players[0].id } });
        CHECK(after.playerPushedAlly);
        CHECK(after.state.players[0].cell == cell(2, 1, terrain == 'W' ? 1 : 0));
        CHECK(after.state.players[0].dead);
        CHECK(after.state.players[0].drowned == (terrain == 'W'));
        CHECK(after.state.players[1].cell == cell(3, 1, 1));
        CHECK(!after.state.players[1].dead);
        CHECK(after.state.movables[0].cell == after.state.players[0].cell);
        CHECK(after.state.movables[0].fallen == (terrain == 'W'));
        CHECK(after.state.movables[0].dead == (terrain == ' '));
    }
}

void testLinkedRockCanRemoveProtectionGainedDuringClericShove()
{
    TEST("a linked rock can remove newly gained gravity protection before the shove settles");
    const Vec3 red { 1, 0, 0 };
    const auto level = Level::loadFromDefinition({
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
    const auto initial = rules::initialState(level);
    CHECK(!rules::clericGravityProtection(level, initial)[1]);
    const auto after = rules::scopedStepWithEvents(level, initial, MoveDirection::Right, {},
        { .actors = { initial.players[0].id, initial.players[2].id } });
    CHECK(after.playerPushedAlly);
    CHECK(after.state.movables[0].cell == cell(4, 2, 1));
    CHECK(after.state.players[0].cell == cell(3, 1, 1));
    CHECK(after.state.players[1].cell == cell(4, 1, 1));
    CHECK(after.state.players[0].dead);
    CHECK(after.state.players[0].drowned);
    CHECK(after.state.players[1].dead);
    CHECK(after.state.players[1].drowned);
    CHECK(!rules::clericGravityProtection(level, after.state)[1]);
}

void testKnightPushesClericBeyondEveryBoardEdge()
{
    TEST("Knight keeps pushing a protected Cleric beyond every board edge");
    for (const auto [direction, turret] : {
             std::pair { MoveDirection::Up, 'n' },
             std::pair { MoveDirection::Down, 's' },
             std::pair { MoveDirection::Left, 'w' },
             std::pair { MoveDirection::Right, 'e' },
         }) {
        Level::LayerRows layers { std::vector<std::string>(5, "....."),
            std::vector<std::string>(5, "     ") };
        const auto knightStart = rules::movementTarget(cell(2, 2, 1), direction);
        const auto clericStart = rules::movementTarget(knightStart, direction);
        layers[1][2][2] = turret;
        layers[1][knightStart.y][knightStart.x] = 'K';
        layers[1][clericStart.y][clericStart.x] = 'C';
        const auto level = makeLevel(layers, CharacterType::Cleric);
        auto state = rules::initialState(level);
        const std::size_t knight = state.players[0].character == CharacterType::Knight ? 0 : 1;
        const std::size_t cleric = 1 - knight;
        const rules::StepScope scope { .actors = { state.players[knight].id } };
        for (int step = 1; step <= 16; ++step) {
            const auto after = rules::scopedStepWithEvents(level, state, direction, {}, scope);
            CHECK(after.playerPushedAlly);
            CHECK(after.state.players[knight].cell == rules::movementTarget(knightStart, direction, step));
            CHECK(after.state.players[cleric].cell == rules::movementTarget(clericStart, direction, step));
            CHECK(!rules::anyPlayerDead(after.state));
            CHECK(after.turretShots.size() == 1);
            CHECK(rules::clericGravityProtection(level, after.state)[knight]);
            CHECK(rules::clericGravityProtection(level, after.state)[cleric]);
            auto restored = after.state;
            StateDelta::between(state, after.state).inverted().applyTo(restored);
            CHECK(restored == state);
            state = after.state;
        }
        CHECK(!level.inBounds(state.players[knight].cell));
        CHECK(!level.inBounds(state.players[cleric].cell));
        // A ray that misses the group must still terminate in the open air.
        const auto leaving = rules::scopedStep(level, state,
            rules::rotateDirection(direction, 1), {}, scope);
        CHECK(leaving.players[knight].dead);
        CHECK(!leaving.players[cleric].dead);
    }
}

void testClericShoveStaysAtomicAndSharingRequiresAnAttack()
{
    TEST("Cleric shoves stay atomic and an idle group cannot float");
    for (const auto& layers : {
             Level::LayerRows { { "....." }, { "e QC#" } },
             Level::LayerRows { { "....." }, { "e QCR" } },
             Level::LayerRows { { "....." }, { "e QC " }, { "  R# " } },
         }) {
        const auto blocked = makeLevel(layers, CharacterType::Cleric);
        const auto initial = rules::initialState(blocked);
        const auto after = rules::scopedStepWithEvents(blocked, initial, MoveDirection::Right,
            {}, { .actors = { initial.players[0].id } });
        CHECK(!after.playerPushedAlly);
        CHECK(after.state == initial);
    }

    const auto level = makeLevel({ { "....    ", "........" },
        { "e KC    ", " ^      " } }, CharacterType::Cleric);
    auto state = rules::initialState(level);
    state.movables.push_back({ .id = 1234, .type = TileType::Rock, .cell = cell(1, 1, 1) });
    for (int step = 0; step < 2; ++step) {
        state = rules::scopedStep(level, state, MoveDirection::Right,
            {}, { .actors = { state.players[0].id } });
    }
    CHECK(state.players[0].cell == cell(4, 0, 1));
    CHECK(state.players[1].cell == cell(5, 0, 1));
    const auto shielded = state;
    state = rules::scopedStep(level, state, std::nullopt, {}, { .actors = { 1234 } });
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
        const auto level = makeLevel({ { "....." }, { std::string("Q") + ally + "   " } });
        const auto initial = rules::initialState(level);
        const auto after = rules::scopedStepWithEvents(level, initial, MoveDirection::Right,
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
        const auto level = makeLevel({ { "....." }, { row } });
        const auto initial = rules::initialState(level);
        const auto blocked = rules::scopedStepWithEvents(level, initial, MoveDirection::Right,
            {}, { .actors = { initial.players[0].id } });
        CHECK(!blocked.playerPushedAlly);
        CHECK(blocked.state == initial);
    }

    // Heroes that walk the same way on one input are not shoving each other.
    const auto pair = makeLevel({ { "....." }, { "QK   " } });
    const auto walked = rules::stepWithEvents(pair, rules::initialState(pair), MoveDirection::Right);
    CHECK(!walked.playerPushedAlly);
    CHECK(walked.state.players[0].cell == cell(1, 0, 1));
    CHECK(walked.state.players[1].cell == cell(2, 0, 1));

    // A shove into water is a valid move, as it is for a hero that walks in.
    const auto bank = makeLevel({ { "..W.." }, { "QK   " } });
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
    for (const auto character : { CharacterType::Cleric, CharacterType::Druid }) {
        const auto level = makeLevel({ { "....." }, { "CK   " } }, character);
        const auto initial = rules::initialState(level);
        CHECK(initial.players[0].abilities(level.character()).pushPower == 0);
        CHECK(initial.players[1].character == CharacterType::Knight);
        const auto blocked = rules::scopedStepWithEvents(level, initial, MoveDirection::Right,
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
        const auto level = makeLevel({ { "......" }, { row } });
        auto initial = rules::initialState(level);
        initial.players[0].abilityGrants.pushPower = 1;
        CHECK(initial.players[0].abilities(level.character()).pushPower == 2);
        const auto after = rules::scopedStepWithEvents(level, initial, MoveDirection::Right,
            {}, { .actors = { initial.players[0].id } });
        CHECK(after.playerPushedAlly);
        CHECK(after.state.players[0].cell == cell(1, 0, 1));
        CHECK(after.state.players[1].cell == cell(row[1] == 'K' ? 2 : 3, 0, 1));
        CHECK(after.state.movables[0].cell == cell(row[1] == 'K' ? 3 : 2, 0, 1));
        auto restored = after.state;
        StateDelta::between(initial, after.state).inverted().applyTo(restored);
        CHECK(restored == initial);
    }
    const auto three = makeLevel({ { "......" }, { "QKRR  " } });
    auto threeInitial = rules::initialState(three);
    threeInitial.players[0].abilityGrants.pushPower = 1;
    CHECK(rules::scopedStep(three, threeInitial, MoveDirection::Right,
        {}, { .actors = { threeInitial.players[0].id } }) == threeInitial);

    // The Knight's line has no limit, and stays all or nothing.
    const auto line = makeLevel({ { "........" }, { "KQRUR   " } });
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

    const auto walled = makeLevel({ { "......" }, { "KQRUR#" } });
    const auto walledInitial = rules::initialState(walled);
    CHECK(rules::scopedStep(walled, walledInitial, MoveDirection::Right,
        {}, { .actors = { walledInitial.players[0].id } }) == walledInitial);
}

void testKnightShovesClericLineAcrossGapUnderOneAura()
{
    TEST("a Knight's line with a Cleric in it floats together while the aura is attacked");
    // The turret fires along the row. The Cleric, the Paladin ahead of it and
    // the Knight behind it share one aura where the shove leaves them.
    const auto level = makeLevel({ { "....   ..." }, { "e KCQ     " } }, CharacterType::Cleric);
    auto state = rules::initialState(level);
    const rules::StepScope knight { .actors = { state.players[0].id } };
    CHECK(state.players[0].character == CharacterType::Knight);
    CHECK(state.players[2].character == CharacterType::Rogue);
    const auto initial = state;
    for (int step = 1; step <= 5; ++step) {
        const auto after = rules::scopedStepWithEvents(level, state, MoveDirection::Right, {}, knight);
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
    const auto unprotected = rules::scopedStep(level, noAttack, MoveDirection::Right, {}, knight);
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
    const Level level = makeLevel({
        { "...." },
        { "CRI " },
    });
    const GameState state = rules::initialState(level);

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

    // Movable cells become Air in the static level.
    CHECK(level.tileAt(1, 0, 1) == TileType::Air);
    CHECK(level.tileAt(2, 0, 1) == TileType::Air);
    CHECK(!rules::hasPendingMotion(level, state));
}

void testPressurePlateActivityTracksIntermediateFastSteps()
{
    TEST("pressurePlateActivityTracksIntermediateFastSteps");
    const Level level = makeLevel({ { "....." }, { "CP   " } });
    const GameState before = rules::initialState(level);
    const auto fast = rules::stepWithEvents(
        level, before, MoveDirection::Right, { .playerMove = 2 });
    CHECK(fast.state.players[0].cell == cell(2, 0, 1));
    CHECK(!rules::isPressurePlateActive(level, before, cell(1, 0, 1)));
    CHECK(!rules::isPressurePlateActive(level, fast.state, cell(1, 0, 1)));
    CHECK(fast.pressurePlateActivityChanged);

    // Ordinary movement past the plate does not acquire a signal claim.
    const auto steady = rules::stepWithEvents(
        level, fast.state, MoveDirection::Right, {});
    CHECK(steady.state.players[0].cell == cell(3, 0, 1));
    CHECK(!steady.pressurePlateActivityChanged);
}

void testButtonPulseLifetimeAndEligibility()
{
    TEST("buttonPulseLifetimeAndEligibility");
    const Level level = Level::loadFromDefinition({
        .layers = { { "........" }, { "Q R N  G" } },
        .gates = { { .cell = cell(7, 0, 1),
                     .pressurePlates = { cell(0, 0, 1) } } },
        .plates = {
            { cell(0, 0, 1), TileType::Button },
            { cell(2, 0, 1), TileType::Button },
            { cell(4, 0, 1), TileType::Button },
        },
    }, "button eligibility");
    const GameState before = rules::initialState(level);
    CHECK(!rules::isPressurePlateActive(level, before, cell(0, 0, 1)));
    CHECK(rules::step(level, before) == before);
    const auto pressed = rules::activate(level, before);
    CHECK(pressed.has_value());
    if (!pressed) { return; }
    CHECK(pressed->activeButtons == std::vector<GridPosition3> { cell(0, 0, 1) });
    CHECK(rules::isGateOpen(level, *pressed, level.gates()[0]));
    CHECK(!rules::isPressurePlateActive(level, *pressed, cell(2, 0, 1)));
    CHECK(!rules::isPressurePlateActive(level, *pressed, cell(4, 0, 1)));
    const GameState expired = rules::step(level, *pressed);
    CHECK(expired.activeButtons.empty());
    CHECK(!rules::isGateOpen(level, expired, level.gates()[0]));
    CHECK(expired.players[0].cell == before.players[0].cell);
    GameState applied = before;
    const StateDelta delta = StateDelta::between(before, *pressed);
    CHECK(!delta.empty());
    delta.applyTo(applied);
    CHECK(applied == *pressed);
    delta.inverted().applyTo(applied);
    CHECK(applied == before);
    applied.players[0].dead = true;
    CHECK(!rules::activate(level, applied));

    // Gates remain usable during the next step, and closing still crushes
    // actors left inside them at that step's completion.
    const Level crossing = Level::loadFromDefinition({
        .layers = { { "....." }, { "QKG  " } },
        .gates = { { .cell = cell(2, 0, 1),
                     .pressurePlates = { cell(0, 0, 1) } } },
        .plates = { { cell(0, 0, 1), TileType::Button } },
    }, "pulse gate crossing");
    const auto open = rules::activate(crossing, rules::initialState(crossing));
    CHECK(open.has_value());
    if (!open) { return; }
    const rules::StepScope knight { .actors = { open->players[1].id } };
    const GameState crossed = rules::scopedStep(
        crossing, *open, MoveDirection::Right, { .playerMove = 2 }, knight);
    CHECK(crossed.players[1].cell == cell(3, 0, 1));
    CHECK(!crossed.players[1].dead);
    CHECK(!rules::isGateOpen(crossing, crossed, crossing.gates()[0]));
    const GameState crushed = rules::scopedStep(
        crossing, *open, MoveDirection::Right, {}, knight);
    CHECK(crushed.players[1].cell == cell(2, 0, 1));
    CHECK(crushed.players[1].dead);
}

void testButtonsTriggerAllLinkedDevicesPerPress()
{
    TEST("buttonsTriggerAllLinkedDevicesPerPress");
    const std::vector<GridPosition3> links {
        cell(0, 0, 1), cell(0, 2, 1), cell(6, 0, 1)
    };
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "....=...", "........", "........" },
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
        .elevators = { { .cell = cell(4, 0, 0), .pressurePlates = links,
                         .levels = { 0, 2 } } },
        .minecarts = { { .cell = cell(2, 1, 1), .pressurePlates = links,
                         .initialDirection = 1 } },
    }, "mixed button and pressure links");
    const GameState before = rules::initialState(level);
    CHECK(rules::step(level, before) == before);
    const auto first = rules::activate(level, before);
    CHECK(first.has_value());
    if (!first) { return; }
    CHECK(first->activeButtons.size() == 2);
    CHECK(first->movables[0].quarterTurns == 1);
    CHECK(first->elevators[0].cell == cell(4, 0, 2));
    CHECK(first->movables[1].cell == cell(4, 0, 3));
    CHECK(first->minecarts[0].cell == cell(4, 1, 1));
    const auto second = rules::activate(level, *first);
    CHECK(second.has_value());
    if (!second) { return; }
    CHECK(second->movables[0].quarterTurns == 2);
    CHECK(second->elevators[0].cell == cell(4, 0, 0));
    CHECK(second->minecarts[0].cell == cell(2, 1, 1));
    const GameState expired = rules::step(level, *second);
    CHECK(expired.activeButtons.empty());
    CHECK(expired.movables[0].quarterTurns == 2);
    CHECK(expired.elevators == second->elevators);
    CHECK(expired.minecarts == second->minecarts);
    GameState incomplete = before;
    incomplete.players[1].cell = cell(1, 2, 1);
    const auto partial = rules::activate(level, incomplete);
    CHECK(partial.has_value());
    CHECK(partial && partial->elevators == before.elevators);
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
        const Level level = Level::loadFromDefinition({
            .layers = { { "....." }, { row } },
            .gates = { { .cell = cell(4, 0, 1),
                         .pressurePlates = { cell(0, 0, 1) } } },
            .plates = { { cell(0, 0, 1), button }, { cell(2, 0, 1), button } },
        }, "directional button eligibility");
        const GameState before = rules::initialState(level);
        CHECK(rules::activatableButtons(level, before) ==
            std::vector<GridPosition3> { cell(0, 0, 1) });
        CHECK(!rules::isPressurePlateActive(level, before, cell(0, 0, 1)));
        CHECK(!rules::isPressurePlateActive(level, before, cell(2, 0, 1)));
        const auto pressed = rules::activate(level, before);
        CHECK(pressed.has_value());
        if (!pressed) continue;
        CHECK(rules::isGateOpen(level, *pressed, level.gates()[0]));
        CHECK(pressed->activeButtons == std::vector<GridPosition3> { cell(0, 0, 1) });
        GameState expired = rules::step(level, *pressed);
        CHECK(expired.activeButtons.empty());
        CHECK(!rules::isGateOpen(level, expired, level.gates()[0]));
        expired.players[0].cell = cell(1, 0, 1);
        CHECK(rules::activatableButtons(level, expired) ==
            std::vector<GridPosition3> { cell(1, 0, 1) });
        const auto direct = rules::activate(level, expired);
        CHECK(direct && direct->activeButtons ==
            std::vector<GridPosition3> { cell(1, 0, 1) });
    }
}

void testLeversLatchAndToggleForEveryPlacement()
{
    TEST("leversLatchAndToggleForEveryPlacement");
    for (const TileType lever : { TileType::LeverNorth, TileType::LeverEast,
             TileType::LeverSouth, TileType::LeverWest }) {
        std::string row = "Q R G";
        row[1] = tileTypeToChar(lever);
        const Level level = Level::loadFromDefinition({
            .layers = { { "....." }, { row } },
            .gates = { { .cell = cell(4, 0, 1),
                         .pressurePlates = { cell(0, 0, 1) } } },
            .plates = { { cell(0, 0, 1), lever }, { cell(2, 0, 1), lever } },
        }, "directional lever activation");
        const GameState before = rules::initialState(level);
        CHECK(before.activeLevers.empty());
        CHECK(rules::step(level, before) == before);
        CHECK(rules::activatableLevers(level, before) ==
            std::vector<GridPosition3> { cell(0, 0, 1) });
        CHECK(!rules::isPressurePlateActive(level, before, cell(2, 0, 1)));
        const auto on = rules::activate(level, before);
        CHECK(on.has_value());
        if (!on) continue;
        CHECK(on->activeButtons.empty());
        CHECK(on->activeLevers == std::vector<GridPosition3> { cell(0, 0, 1) });
        CHECK(rules::isGateOpen(level, *on, level.gates()[0]));
        const GameState away = rules::step(level, *on, MoveDirection::Right);
        CHECK(away.players[0].cell == cell(1, 0, 1));
        CHECK(away.activeLevers == on->activeLevers);
        CHECK(rules::isGateOpen(level, away, level.gates()[0]));
        CHECK(rules::step(level, away) == away);
        const GameState returned = rules::step(level, away, MoveDirection::Left);
        const auto off = rules::activate(level, returned);
        CHECK(off.has_value());
        CHECK(off && off->activeLevers.empty());
        CHECK(off && !rules::isGateOpen(level, *off, level.gates()[0]));
        GameState dead = before;
        dead.players[0].dead = true;
        CHECK(rules::activatableLevers(level, dead).empty());
        CHECK(!rules::activate(level, dead));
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
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "....=...", "........", "........" },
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
        .elevators = { { .cell = cell(4, 0, 0), .pressurePlates = links,
                         .levels = { 0, 2 } } },
        .minecarts = { { .cell = cell(2, 1, 1), .pressurePlates = links,
                         .initialDirection = 1 } },
    }, "mixed lever button pressure links");
    const GameState before = rules::initialState(level);
    const auto first = rules::activate(level, before);
    CHECK(first.has_value());
    if (!first) return;
    CHECK(first->activeLevers.size() == 1);
    CHECK(first->activeButtons.size() == 1);
    CHECK(first->movables[0].quarterTurns == 1);
    CHECK(first->elevators[0].cell == cell(4, 0, 2));
    CHECK(first->minecarts[0].cell == cell(4, 1, 1));
    const auto off = rules::activate(level, *first);
    CHECK(off.has_value());
    if (!off) return;
    CHECK(off->activeLevers.empty());
    CHECK(off->movables == first->movables);
    CHECK(off->elevators == first->elevators);
    CHECK(off->minecarts == first->minecarts);
    const auto onAgain = rules::activate(level, *off);
    CHECK(onAgain.has_value());
    if (!onAgain) return;
    CHECK(onAgain->movables[0].quarterTurns == 2);
    CHECK(onAgain->elevators[0].cell == cell(4, 0, 0));
    CHECK(onAgain->minecarts[0].cell == cell(2, 1, 1));
    const GameState settled = rules::step(level, *onAgain);
    CHECK(settled.activeButtons.empty());
    CHECK(settled.activeLevers == onAgain->activeLevers);
    CHECK(settled.elevators == onAgain->elevators);
    CHECK(settled.minecarts == onAgain->minecarts);
}

void testLeverActivationUsesStartingBoardAndCanonicalOrder()
{
    TEST("leverActivationUsesStartingBoardAndCanonicalOrder");
    Level::LayerRows layers {
        { "...........", "...........", "...........", "...........", "..........." },
        { "  Q     K  ", "           ", "  1     2  ", "           ", "     G     " },
    };
    layers[1][2][0] = tileTypeToChar(TileType::LeverSouth);
    layers[1][2][10] = tileTypeToChar(TileType::LeverWest);
    layers[1][3][5] = tileTypeToChar(TileType::LeverNorth);
    const Level level = Level::loadFromDefinition({
        .layers = layers,
        .gates = { { .cell = cell(5, 4, 1),
                     .pressurePlates = { cell(2, 0, 1), cell(5, 3, 1) } } },
        .plates = {
            { cell(2, 0, 1), TileType::LeverNorth },
            { cell(8, 0, 1), TileType::LeverEast },
        },
    }, "simultaneous lever reflection");
    GameState before = rules::initialState(level);
    before.activeLevers = { cell(8, 0, 1), cell(0, 2, 1), cell(5, 3, 1) };
    const auto preview = rules::previewActivation(level, before);
    CHECK(preview.has_value());
    if (!preview) return;
    CHECK(preview->entities.size() == 2);
    CHECK(preview->after.players[0].cell == cell(0, 2, 1));
    CHECK(preview->after.players[1].cell == cell(10, 2, 1));
    // Both occupied sources flip; unoccupied latches retain their state.
    // Landing on another switch during reflection cannot toggle it yet.
    CHECK(preview->after.activeLevers == (std::vector<GridPosition3> {
        cell(2, 0, 1), cell(0, 2, 1), cell(5, 3, 1) }));
    CHECK(!rules::isPressurePlateActive(level, preview->after, cell(10, 2, 1)));
    CHECK(rules::isGateOpen(level, preview->after, level.gates()[0]));
    std::ranges::reverse(before.players);
    std::ranges::reverse(before.activeLevers);
    const auto reversed = rules::previewActivation(level, before);
    CHECK(reversed && reversed->after.activeLevers == preview->after.activeLevers);

    // Mirror-created copies also wait until the next Activate to flip the
    // destination's lever, whether that destination is currently on or off.
    Level::LayerRows copyLayers {
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "  Q  ", "     ", "  2  " },
    };
    copyLayers[1][0][0] = tileTypeToChar(TileType::LeverEast);
    copyLayers[1][4][4] = tileTypeToChar(TileType::LeverWest);
    const Level copies = Level::loadFromDefinition({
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
    const Level level = Level::loadFromDefinition({
        .layers = {
            { ".....", ".....", ".....", ".....", "....." },
            { "Q   K", "     ", " #3  ", "     ", "  C G" },
        },
        .gates = { { .cell = cell(4, 4, 1),
                     .pressurePlates = { cell(0, 0, 1), cell(4, 0, 1) } } },
        .plates = { { cell(0, 0, 1), TileType::LeverSouth },
                    { cell(4, 0, 1), TileType::ButtonEast } },
    }, "lever invalid reflection fallback");
    const GameState before = rules::initialState(level);
    CHECK(!rules::previewMirrorActivation(level, before));
    const auto on = rules::previewActivation(level, before);
    CHECK(on.has_value());
    if (!on) return;
    CHECK(on->entities.empty());
    CHECK(on->after.players == before.players);
    CHECK(on->after.activeLevers == std::vector<GridPosition3> { cell(0, 0, 1) });
    CHECK(on->after.activeButtons == std::vector<GridPosition3> { cell(4, 0, 1) });
    CHECK(rules::isGateOpen(level, on->after, level.gates()[0]));
    const auto off = rules::previewActivation(level, on->after);
    CHECK(off.has_value());
    CHECK(off && off->entities.empty());
    CHECK(off && off->after.players == before.players);
    CHECK(off && off->after.activeLevers.empty());
    CHECK(off && off->after.activeButtons == on->after.activeButtons);
    CHECK(off && !rules::isGateOpen(level, off->after, level.gates()[0]));
}

void testActivateCombinesMultipleMirrorsAndButtonsFromStartingBoard()
{
    TEST("activateCombinesMultipleMirrorsAndButtonsFromStartingBoard");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "...........", "...........", "...........", "...........", "..........." },
            { "  Q     K  ", "           ", "b 1     2  ", "           ", "     G     " },
        },
        .gates = { { .cell = cell(5, 4, 1),
                     .pressurePlates = { cell(2, 0, 1), cell(8, 0, 1) } } },
        .plates = { { cell(2, 0, 1), TileType::Button },
                    { cell(8, 0, 1), TileType::Button } },
    }, "simultaneous Activate");
    const GameState before = rules::initialState(level);
    const auto preview = rules::previewActivation(level, before);
    CHECK(preview.has_value());
    if (!preview) { return; }
    CHECK(preview->entities.size() == 2);
    CHECK(preview->after.players[0].cell == cell(0, 2, 1));
    CHECK(preview->after.players[1].cell == cell(10, 2, 1));
    CHECK(preview->after.activeButtons ==
        (std::vector<GridPosition3> { cell(2, 0, 1), cell(8, 0, 1) }));
    CHECK(!rules::isPressurePlateActive(level, preview->after, cell(0, 2, 1)));
    CHECK(rules::isGateOpen(level, preview->after, level.gates()[0]));
    GameState reordered = before;
    std::ranges::reverse(reordered.players);
    const auto reversed = rules::previewActivation(level, reordered);
    CHECK(reversed.has_value());
    CHECK(reversed && reversed->after.activeButtons == preview->after.activeButtons);
    CHECK(reversed && reversed->after.players[0].cell == cell(10, 2, 1));
    CHECK(reversed && reversed->after.players[1].cell == cell(0, 2, 1));
}

void testEachAuthoredHeroKeepsItsOwnCharacterAbility()
{
    TEST("eachAuthoredHeroKeepsItsOwnCharacterAbility");
    const Level level = makeLevel({
        { "......", "......" },
        { "QRR   ", "KRR   " },
    });
    const GameState state = rules::initialState(level);
    CHECK(state.players.size() == 2);
    CHECK(state.players[0].character == CharacterType::Rogue);
    CHECK(state.players[1].character == CharacterType::Knight);

    const GameState rogueAttempt = rules::scopedStep(
        level,
        state,
        MoveDirection::Right,
        {},
        { .actors = { state.players[0].id } });
    CHECK(rogueAttempt.players[0].cell == cell(0, 0, 1));

    const GameState knightMove = rules::scopedStep(
        level,
        state,
        MoveDirection::Right,
        {},
        { .actors = { state.players[1].id } });
    CHECK(knightMove.players[1].cell == cell(1, 1, 1));
    CHECK(knightMove.movables[2].cell == cell(2, 1, 1));
    CHECK(knightMove.movables[3].cell == cell(3, 1, 1));
}

void testWardrobeSwapsCharactersAndRemembersThePreviousOne()
{
    TEST("wardrobeSwapsCharactersAndRemembersThePreviousOne");
    const Level level = makeLevel({
        { "..." },
        { "C9 " },
    }, CharacterType::Lorekeeper);
    const GameState initial = rules::initialState(level);
    CHECK(initial.players.size() == 1);
    CHECK(initial.players[0].character == CharacterType::Lorekeeper);
    CHECK(initial.wardrobes == (std::vector<GameState::Wardrobe> {
        { .cell = cell(1, 0, 1), .character = CharacterType::Rogue },
    }));

    const GameState changed = rules::step(level, initial, MoveDirection::Right);
    CHECK(changed.players[0].cell == cell(1, 0, 1));
    CHECK(changed.players[0].character == CharacterType::Rogue);
    CHECK(changed.wardrobes[0].character == CharacterType::Lorekeeper);

    const GameState steppedAway =
        rules::step(level, changed, MoveDirection::Left);
    const GameState restored =
        rules::step(level, steppedAway, MoveDirection::Right);
    CHECK(restored.players[0].character == CharacterType::Lorekeeper);
    CHECK(restored.wardrobes[0].character == CharacterType::Rogue);
}

void testLorekeeperUsesRogueMovementRules()
{
    TEST("lorekeeperUsesRogueMovementRules");
    const Level level = makeLevel({
        { "...." },
        { "CRR " },
    }, CharacterType::Lorekeeper);
    const GameState state = rules::initialState(level);
    CHECK(state.players[0].character == CharacterType::Lorekeeper);
    CHECK(rules::step(level, state, MoveDirection::Right) == state);
}

void testStepMovesPlayer()
{
    TEST("stepMovesPlayer");
    const Level level = makeLevel({
        { "..." },
        { " C#" },
    });
    const GameState state = rules::initialState(level);

    const GameState left = rules::step(level, state, MoveDirection::Left);
    CHECK(left.players[0].cell == cell(0, 0, 1));
    CHECK(!left.players[0].dead);

    // A wall blocks movement; the level edge opens into unsupported air.
    CHECK(rules::step(level, state, MoveDirection::Right) == state);
    const GameState outside = rules::step(level, state, MoveDirection::Up);
    CHECK(outside.players[0].cell == cell(1, -1, 0));
    CHECK(outside.players[0].dead);
    CHECK(!outside.players[0].drowned);

    // No input and nothing pending: nothing happens.
    CHECK(rules::step(level, state) == state);
}

void testDecorativeTileDoesNotBlockMovement()
{
    TEST("decorativeTileDoesNotBlockMovement");
    const Level level = makeLevel({
        { "..." },
        { "CD " },
    });
    const GameState state = rules::initialState(level);

    const GameState moved = rules::step(level, state, MoveDirection::Right);
    CHECK(moved.players[0].cell == cell(1, 0, 1));
    CHECK(level.tileAt(1, 0, 1) == TileType::Decorative);
    CHECK(moved.movables.empty());
}

void testStepIsPure()
{
    TEST("stepIsPure");
    const Level level = makeLevel({
        { "..." },
        { "CR " },
    });
    const GameState state = rules::initialState(level);
    const GameState snapshot = state;

    const GameState moved = rules::step(level, state, MoveDirection::Right);
    CHECK(moved != state);
    CHECK(state == snapshot);
}

void testPushRock()
{
    TEST("pushRock");
    const Level level = makeLevel({
        { "...." },
        { "CR  " },
    });
    const GameState state = rules::initialState(level);

    // Push resolves within one step: player and rock advance together.
    const GameState pushed = rules::step(level, state, MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    CHECK(!pushed.movables[0].fallen);
    // A rock on plain ground has no momentum: the world settles immediately.
    CHECK(!pushed.movables[0].sliding);
    CHECK(!rules::hasPendingMotion(level, pushed));
}

void testPushedBlocksCarryTheirWholeStack()
{
    TEST("pushedBlocksCarryTheirWholeStack");
    for (const auto character : { CharacterType::Rogue, CharacterType::Knight }) {
        const Level level = makeLevel({ { "....." }, { "CR   " },
            { " R   " }, { " C   " } }, character);
        for (const auto type : { TileType::Rock, TileType::RoundRock, TileType::Crystal,
                 TileType::SkippingCrystal, TileType::Ice, TileType::MagicMirrorNorthWest,
                 TileType::TurretNorth }) {
            auto before = rules::initialState(level);
            before.movables[0].type = type;
            before.players[1].facing = MoveDirection::Up;
            const auto after = rules::scopedStep(level, before, MoveDirection::Right, {},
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
    const Level chain = makeLevel({ { "....." }, { "CRR  " }, { " CC  " } },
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

void testPushedBlockRiderObstructionsKeepTheStackStill()
{
    TEST("pushedBlockRiderObstructionsKeepTheStackStill");
    for (const auto character : { CharacterType::Rogue, CharacterType::Knight }) {
        for (const auto& layers : {
                 Level::LayerRows { { "...." }, { "CR  " }, { " R# " }, { " C  " } },
                 Level::LayerRows { { "...." }, { "CR  " }, { " R  " }, { " C# " } },
                 Level::LayerRows { { "...." }, { "CR  " }, { " RR " }, { " C  " } },
             }) {
            const Level level = makeLevel(layers, character);
            const auto before = rules::initialState(level);
            CHECK(rules::scopedStep(level, before, MoveDirection::Right, {},
                { .actors = { before.players[0].id } }) == before);
        }
    }

    // A rider on an enabled lock plate anchors its supporting block too.
    const Level locked = Level::loadFromDefinition({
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
        const Level clear = makeLevel({ { "..WWW" }, { "C\\$  " },
            { " C   " }, { "     " } }, character);
        const auto before = rules::initialState(clear);
        const auto boarded = rules::scopedStep(clear, before, MoveDirection::Right, {},
            { .actors = { before.players[0].id } });
        CHECK(boarded.movables[0].cell == cell(2, 0, 2));
        CHECK(boarded.players[1].cell == cell(2, 0, 3));
        CHECK(!boarded.players[1].dead);

        const Level blocked = makeLevel({ { "..WWW" }, { "C\\$  " },
            { " C   " }, { "  #  " } }, character);
        const auto blockedBefore = rules::initialState(blocked);
        CHECK(rules::scopedStep(blocked, blockedBefore, MoveDirection::Right, {},
            { .actors = { blockedBefore.players[0].id } }) == blockedBefore);
    }
}

void testPushBlocked()
{
    TEST("pushBlocked");
    const Level wallBehind = makeLevel({
        { "..." },
        { "CR#" },
    });
    const GameState wallState = rules::initialState(wallBehind);
    CHECK(rules::step(wallBehind, wallState, MoveDirection::Right) == wallState);

    const Level rockBehind = makeLevel({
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
    const Level level = Level::loadFromDefinition({
        .layers = { { "......" }, { "CR RR " } },
        .objectLinks = {
            { .cell = cell(1, 0, 1), .color = blue },
            { .cell = cell(3, 0, 1), .color = blue },
            { .cell = cell(4, 0, 1), .color = blue },
        },
    }, "linked objects");
    const GameState initial = rules::initialState(level);

    // The two remote followers move tail-first, so adjacent group members can
    // vacate into one another's old cells. A scoped action still pulls linked
    // partners into its causal closure.
    const GameState moved = rules::scopedStep(
        level,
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
    const Level level = Level::loadFromDefinition({
        .layers = { { "......." }, { "CR R#R " } },
        .objectLinks = {
            { .cell = cell(1, 0, 1), .color = blue },
            { .cell = cell(3, 0, 1), .color = blue },
            { .cell = cell(5, 0, 1), .color = orange },
        },
    }, "blocked linked objects");

    const GameState moved = rules::step(
        level, rules::initialState(level), MoveDirection::Right);
    CHECK(moved.movables[0].cell == cell(2, 0, 1));
    CHECK(moved.movables[1].cell == cell(3, 0, 1));
    CHECK(moved.movables[2].cell == cell(5, 0, 1));
}

void testDruidCrystallizesLivingUnitsWithoutPushing()
{
    TEST("druidCrystallizesLivingUnitsWithoutPushing");
    const Level enemies = makeLevel({
        { "....." },
        { "RCNN " },
    }, CharacterType::CrystalDruid);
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

    const Level heroes = makeLevel({
        { "....." },
        { "QC Q " },
    }, CharacterType::CrystalDruid);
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

    const Level transported = makeLevel({
        { ".....", "....." },
        { " C QQ", "     " },
    }, CharacterType::CrystalDruid);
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

    const Level natural = makeLevel({
        { "..." },
        { "CR " },
    }, CharacterType::CrystalDruid);
    auto naturalCrystal = rules::initialState(natural);
    naturalCrystal.movables[0].type = TileType::Crystal;
    CHECK(rules::step(natural, naturalCrystal, MoveDirection::Right) == naturalCrystal);
}

void testRangerUsesSinglePushAndCanGainAbilities()
{
    TEST("rangerUsesSinglePushAndCanGainAbilities");
    const Level level = makeLevel({
        { "......." },
        { "RCR R  " },
    }, CharacterType::Ranger);
    const GameState initial = rules::initialState(level);
    CHECK(initial.players[0].character == CharacterType::Ranger);
    CHECK(initial.players[0].abilities(level.character()) ==
        baseCharacterAbilities(CharacterType::Rogue));

    const GameState pushed = rules::step(level, initial, MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(2, 0, 1));
    CHECK(pushed.movables[1].cell == cell(3, 0, 1));
    CHECK(rules::step(level, pushed, MoveDirection::Right) == pushed);

    GameState boosted = pushed;
    boosted.players[0].abilityGrants.pushPower = 1;
    const GameState chain = rules::step(level, boosted, MoveDirection::Right);
    CHECK(chain.players[0].cell == cell(3, 0, 1));
    CHECK(chain.movables[1].cell == cell(4, 0, 1));
    CHECK(chain.movables[2].cell == cell(5, 0, 1));

    GameState pulling = initial;
    pulling.players[0].abilityGrants.grant(CharacterAbility::Pull);
    const GameState pulled = rules::step(level, pulling, MoveDirection::Right);
    CHECK(pulled.movables[0].cell == cell(1, 0, 1));
    CHECK(pulled.movables[1].cell == cell(3, 0, 1));

    const Level fight = makeLevel({ { "..." }, { "CN " } }, CharacterType::Ranger);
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
    const Level level = makeLevel({
        { "......" },
        { "CRRnN " },
    }, CharacterType::Knight);
    const GameState initial = rules::initialState(level);
    CHECK(initial.players[0].abilities(level.character()).pushPower ==
        std::numeric_limits<int>::max());

    const GameState pushed = rules::step(
        level, initial, MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    CHECK(pushed.movables[1].cell == cell(3, 0, 1));
    CHECK(pushed.movables[2].type == TileType::TurretNorth);
    CHECK(pushed.movables[2].cell == cell(4, 0, 1));
    CHECK(pushed.enemies[0].cell == cell(5, 0, 1));
    CHECK(!pushed.players[0].dead);
}

void testHeroCarryCapacityAndCrushing()
{
    TEST("heroCarryCapacityAndCrushing");
    const Level level = makeLevel({
        { ".....", ".....", "....." },
        { "##C  ", "     ", "     " },
        { "CR  #", "  #  ", "  #  " },
        { "     ", "  R  ", "  C  " },
    }, CharacterType::Knight);
    const GameState initial = rules::initialState(level);
    const rules::StepScope carrier { .actors = { initial.players[0].id } };
    const rules::StepScope lowerPusher { .actors = { initial.players[1].id } };
    const rules::StepScope upperPusher { .actors = { initial.players[2].id } };

    for (const CharacterType character : { CharacterType::Druid, CharacterType::CrystalDruid }) {
        GameState weak = initial;
        weak.players[0].character = character;
        const auto crushed = rules::scopedStep(level, weak, MoveDirection::Right, {}, lowerPusher);
        CHECK(crushed.players[0].dead);
        CHECK(!crushed.players[0].drowned);
        CHECK(crushed.movables[0].cell == cell(2, 0, 1));
    }

    GameState ranger = initial;
    ranger.players[0].character = CharacterType::Ranger;
    const auto oneRock = rules::scopedStep(level, ranger, MoveDirection::Right, {}, lowerPusher);
    CHECK(!oneRock.players[0].dead);
    CHECK(oneRock.movables[0].cell == cell(2, 0, 2));
    const auto carried = rules::scopedStep(level, oneRock, MoveDirection::Right, {}, carrier);
    CHECK(carried.players[0].cell == cell(3, 0, 1));
    CHECK(carried.movables[0].cell == cell(3, 0, 2));
    CHECK(rules::scopedStep(level, carried, MoveDirection::Right, {}, carrier) == carried);

    const auto overloaded = rules::scopedStep(level, oneRock, MoveDirection::Up, {}, upperPusher);
    CHECK(overloaded.players[0].dead);
    CHECK(overloaded.movables[0].cell == cell(2, 0, 1));
    CHECK(overloaded.movables[1].cell == cell(2, 0, 2));

    GameState boosted = oneRock;
    boosted.players[0].abilityGrants.pushPower = 1;
    boosted = rules::scopedStep(level, boosted, MoveDirection::Up, {}, upperPusher);
    CHECK(!boosted.players[0].dead);
    CHECK(boosted.movables[1].cell == cell(2, 0, 3));

    auto knight = rules::scopedStep(level, initial, MoveDirection::Right, {}, lowerPusher);
    knight = rules::scopedStep(level, knight, MoveDirection::Up, {}, upperPusher);
    knight.enemies.push_back({ .cell = cell(2, 0, 4) });
    knight = rules::scopedStep(level, knight, MoveDirection::Right, {}, carrier);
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
        const Level level = makeLevel({
            { "....." }, { "   C " }, { "     " }, { " ##  " }, { ledge },
        }, CharacterType::Knight);

        for (const bool stacked : { false, true }) {
            GameState before = rules::initialState(level);
            if (stacked) {
                before.movables.push_back({ .id = 99, .cell = cell(3, 0, 2) });
            } else {
                before.players[0].character = CharacterType::Ranger;
            }
            const rules::StepScope ledgeHero { .actors = { before.players[1].id } };
            const auto after = rules::scopedStep(level, before, MoveDirection::Right, {}, ledgeHero);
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
        const Level level = makeLevel({
            { ".....", "....." },
            { "e    ", "   C " },
            { "     ", "   R " },
            { "     ", "   R " },
        }, CharacterType::Knight);
        const auto initial = rules::initialState(level);
        const auto result = rules::scopedStepWithEvents(
            level, initial, MoveDirection::Up, {},
            { .actors = { initial.players[0].id } });
        CHECK(result.turretShots.size() == 1);
        CHECK(result.state.players[0].dead);
        CHECK(!result.state.players[0].drowned);
        CHECK(result.state.movables[1].cell == cell(3, 0, 1));
        CHECK(result.state.movables[2].cell == cell(3, 0, 2));
        CHECK(rules::step(level, result.state) == result.state);
    }
    {
        const Level level = makeLevel({
            { "...." },
            { "C N " },
            { "R   " },
        }, CharacterType::Knight);
        const auto state = rules::step(
            level, rules::initialState(level), MoveDirection::Right);
        CHECK(state.players[0].dead);
        CHECK(!state.players[0].drowned);
        CHECK(state.movables[0].cell == cell(1, 0, 1));
    }
    {
        const Level level = makeLevel({
            { ".W." },
            { "C  " },
            { "R  " },
            { "R  " },
        }, CharacterType::Knight);
        auto initial = rules::initialState(level);
        initial.players[0].sliding = MoveDirection::Right;
        const auto state = rules::step(level, initial);
        CHECK(state.players[0].drowned);
        CHECK(state.movables[0].fallen);
        CHECK(state.movables[0].cell == cell(1, 0, 1));
        CHECK(!state.movables[1].fallen);
        CHECK(state.movables[1].cell == cell(1, 0, 2));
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
    const Level level = makeLevel(layers, CharacterType::Knight);
    auto state = rules::initialState(level);
    const rules::StepScope carrier { .actors = { state.players[0].id } };
    int turns = 3;
    for (const auto direction : { MoveDirection::Right, MoveDirection::Up,
             MoveDirection::Left, MoveDirection::Down }) {
        state = rules::scopedStep(level, state, direction, {}, carrier);
        CHECK(rules::playerFacing(state.players[0]) == direction);
        CHECK(rules::playerFacing(state.players[1]) == direction);
        for (const auto& movable : state.movables) CHECK(movable.quarterTurns == turns);
        CHECK(state.enemies[0].quarterTurns == turns);
        CHECK(rules::turretDirection(state.movables[2]) == rules::rotateDirection(MoveDirection::Up, turns));
        turns = (turns + 3) % 4;
    }

    const Level copies = makeLevel({ { "....", "...." },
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
    const Level level = makeLevel({
        { ".....", ".....", "....." },
        { "C    ", "     ", " #C#C" },
        { "     ", "     ", " N9  " },
    }, CharacterType::Knight);
    auto before = rules::initialState(level);
    before.players[1].controller = before.players[0].controller;
    before.players[2].cell = cell(2, 2, 2);
    before.players[2].sliding = MoveDirection::Left;
    const rules::StepScope copies { .actors = { before.players[0].id, before.players[1].id } };

    const auto after = rules::scopedStep(level, before, MoveDirection::Right, {}, copies);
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
    const Level level = makeLevel({
        { ".....", ".....", "....." },
        { "C    ", "     ", "# C# " },
        { "     ", "     ", "N n  " },
    }, CharacterType::Knight);
    auto before = rules::initialState(level);
    before.players[1].controller = before.players[0].controller;

    const auto turned = rules::stepWithEvents(level, before, MoveDirection::Right);
    CHECK(turned.state.players[1].cell == before.players[1].cell);
    CHECK(turned.state.movables[0].cell == before.movables[0].cell);
    CHECK(rules::turretDirection(turned.state.movables[0]) == MoveDirection::Left);
    CHECK(turned.state.enemies[0].dead);
    CHECK(turned.turretShots.size() == 1);

    before.players[1].quarterTurns = 3; // The implicit heading is already right.
    before.movables[0].quarterTurns = 3;
    const auto sameHeading = rules::stepWithEvents(level, before, MoveDirection::Right);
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
    const Level level = Level::loadFromDefinition({
        .layers = { { "....." }, { "PC C " }, { "   R " }, { "   n " } },
        .rotators = { { .cell = cell(3, 0, 1), .pressurePlates = { cell(0, 0, 1) } } },
        .plates = { { .cell = cell(3, 0, 1), .tile = TileType::RotatorClockwise } },
        .character = CharacterType::Knight,
    }, "carried rotator");
    const auto before = rules::initialState(level);
    const rules::StepScope opener { .actors = { before.players[0].id } };
    const auto after = rules::scopedStep(level, before, MoveDirection::Left, {}, opener);
    CHECK(after.players[1].quarterTurns == 1);
    CHECK(after.movables[0].quarterTurns == 1);
    CHECK(rules::turretDirection(after.movables[1]) == MoveDirection::Right);
}

void testOpeningGateDropsRockOntoKnight()
{
    TEST("openingGateDropsRockOntoKnight");
    const Level level = Level::loadFromDefinition({
        .layers = { { "....." }, { "PC C " }, { "     " }, { "   G " }, { "   R " } },
        .gates = { { .cell = cell(3, 0, 3), .pressurePlates = { cell(0, 0, 1) } } },
        .character = CharacterType::Knight,
    }, "gate above knight");
    const auto before = rules::initialState(level);
    const rules::StepScope opener { .actors = { before.players[0].id } };
    const auto after = rules::scopedStep(level, before, MoveDirection::Left, {}, opener);
    CHECK(after.players[1].dead);
    CHECK(after.movables[0].cell == cell(3, 0, 1));
}

void testKnightChainPushIsAtomicWhenItsTailIsBlocked()
{
    TEST("knightChainPushIsAtomicWhenItsTailIsBlocked");
    const Level level = makeLevel({
        { "....." },
        { "CRRN#" },
    }, CharacterType::Knight);
    const GameState initial = rules::initialState(level);

    CHECK(rules::step(level, initial, MoveDirection::Right) == initial);
}

void testKnightCanPushAnEnemyButStillSuffersItsAttack()
{
    TEST("knightCanPushAnEnemyButStillSuffersItsAttack");
    const Level level = makeLevel({
        { "..." },
        { "CN " },
    }, CharacterType::Knight);

    const GameState pushed = rules::step(
        level, rules::initialState(level), MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.enemies[0].cell == cell(2, 0, 1));
    CHECK(pushed.players[0].dead);
}

void testDruidCompulsivelyPullsTrailingMovables()
{
    TEST("druidCompulsivelyPullsTrailingMovables");
    const Level level = makeLevel({
        { "...." },
        { "RU  " },
    });
    const GameState initial = rules::initialState(level);
    CHECK(initial.players[0].character == CharacterType::Druid);

    const GameState pulled = rules::step(
        level, initial, MoveDirection::Right);
    CHECK(pulled.players[0].cell == cell(2, 0, 1));
    CHECK(pulled.movables[0].cell == cell(1, 0, 1));

    rules::StepRates fastRates;
    fastRates.playerMove = 2;
    const GameState pulledTwice = rules::step(
        level, initial, MoveDirection::Right, fastRates);
    CHECK(pulledTwice.players[0].cell == cell(3, 0, 1));
    CHECK(pulledTwice.movables[0].cell == cell(2, 0, 1));

    const Level conveyor = makeLevel({
        { "....." },
        { "C >  " },
    });
    GameState conveyorState = rules::initialState(conveyor);
    conveyorState.players[0].cell = cell(2, 0, 1);
    conveyorState.players[0].character = CharacterType::Druid;
    conveyorState.movables.push_back({
        .id = 99,
        .type = TileType::Rock,
        .cell = cell(1, 0, 1),
    });
    const GameState conveyorPulled = rules::step(conveyor, conveyorState);
    CHECK(conveyorPulled.players[0].cell == cell(3, 0, 1));
    CHECK(conveyorPulled.movables[0].cell == cell(2, 0, 1));

    const Level cannotPush = makeLevel({
        { "..." },
        { "UR " },
    });
    const GameState cannotPushInitial = rules::initialState(cannotPush);
    CHECK(cannotPushInitial.players[0].abilities(cannotPush.character()).pushPower == 0);
    CHECK(rules::step(
        cannotPush,
        cannotPushInitial,
        MoveDirection::Right) == cannotPushInitial);

    const Level blocked = makeLevel({
        { "..." },
        { "RU#" },
    });
    const GameState blockedInitial = rules::initialState(blocked);
    CHECK(rules::step(
        blocked, blockedInitial, MoveDirection::Right) == blockedInitial);

    const Level enemy = makeLevel({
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
    const Level level = makeLevel({
        { ".....", "....." },
        { "H  R ", "     " },
    });
    const GameState initial = rules::initialState(level);
    CHECK(initial.players[0].character == CharacterType::Witch);

    const GameState swapped = rules::step(
        level, initial, MoveDirection::Right);
    CHECK(swapped.players[0].cell == cell(3, 0, 1));
    CHECK(swapped.movables[0].cell == cell(0, 0, 1));
    CHECK(!swapped.players[0].sliding);
    CHECK(!swapped.movables[0].sliding);

    // The spell is one swap even when the configured walking rate is faster.
    rules::StepRates fastRates;
    fastRates.playerMove = 3;
    CHECK(rules::step(level, initial, MoveDirection::Right, fastRates) ==
        swapped);

    // Without a target on the chosen ray, the witch walks normally.
    const GameState walked = rules::step(
        level, initial, MoveDirection::Down);
    CHECK(walked.players[0].cell == cell(0, 1, 1));
}

void testWitchSwapUsesNearestTargetAndRequiresClearSight()
{
    TEST("witchSwapUsesNearestTargetAndRequiresClearSight");
    const Level nearest = makeLevel({
        { "......" },
        { "H R R " },
    });
    const GameState nearestInitial = rules::initialState(nearest);
    const GameState nearestSwap = rules::step(
        nearest, nearestInitial, MoveDirection::Right);
    CHECK(nearestSwap.players[0].cell == cell(2, 0, 1));
    CHECK(nearestSwap.movables[0].cell == cell(0, 0, 1));
    CHECK(nearestSwap.movables[1].cell == cell(4, 0, 1));

    const Level wall = makeLevel({
        { "....." },
        { "H# R " },
    });
    const GameState wallInitial = rules::initialState(wall);
    CHECK(rules::step(wall, wallInitial, MoveDirection::Right) ==
        wallInitial);

    const Level enemy = makeLevel({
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

    const Level hero = makeLevel({
        { "....." },
        { "HQ R " },
    });
    const GameState heroInitial = rules::initialState(hero);
    // The Paladin hides the rock from the spell, so nothing swaps. The Witch
    // walks instead, and its one point of push power shoves the Paladin.
    const GameState heroShoved = rules::scopedStep(
        hero,
        heroInitial,
        MoveDirection::Right,
        {},
        { .actors = { heroInitial.players[0].id } });
    CHECK(heroShoved.players[0].cell == cell(1, 0, 1));
    CHECK(heroShoved.players[1].cell == cell(2, 0, 1));
    CHECK(heroShoved.movables == heroInitial.movables);
}

void testBardMovesNearbyMovableUnitsInItsDirection()
{
    TEST("bardMovesNearbyMovableUnitsInItsDirection");
    const Level level = makeLevel({
        { "......." },
        { "R .. . " },
        { ". BR R " },
        { "N      " },
    });
    const GameState initial = rules::initialState(level);
    CHECK(initial.players[0].character == CharacterType::Bard);

    const GameState moved = rules::scopedStep(
        level,
        initial,
        MoveDirection::Right,
        {},
        { .actors = { initial.players[0].id } });
    CHECK(moved.players[0].cell == cell(3, 0, 2));
    CHECK(moved.movables[0].cell == cell(1, 0, 1));
    CHECK(moved.movables[1].cell == cell(4, 0, 2));
    CHECK(moved.movables[2].cell == cell(5, 0, 2));
    CHECK(moved.enemies[0].cell == cell(1, 0, 3));
}

void testBardAuraMovesAreIndependentAndCanPushOneBlock()
{
    TEST("bardAuraMovesAreIndependentAndCanPushOneBlock");
    const Level pushes = makeLevel({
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

    const Level partial = makeLevel({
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

    const Level blockedBard = makeLevel({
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
    const Level level = makeLevel({
        { "....." },
        { "CI  #" },
    });
    GameState state = rules::initialState(level);

    // Step 1: the push moves the ice one tile and gives it momentum.
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(1, 0, 1));
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].sliding == MoveDirection::Right);
    CHECK(rules::hasPendingMotion(level, state));

    // Step 2: momentum carries it one more tile; the wall is next, so the
    // slide ends here.
    state = rules::step(level, state);
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(!state.movables[0].sliding);
    CHECK(!rules::hasPendingMotion(level, state));
}

void testPlayerMovesWhileIceSlides()
{
    TEST("playerMovesWhileIceSlides");
    const Level level = makeLevel({
        { "......", "......" },
        { "CI   #", "      " },
    });
    GameState state = rules::initialState(level);

    state = rules::step(level, state, MoveDirection::Right); // push
    CHECK(state.players[0].cell == cell(1, 0, 1));
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].sliding == MoveDirection::Right);

    // While the ice keeps sliding, the player walks somewhere else in the
    // very same step.
    state = rules::step(level, state, MoveDirection::Down);
    CHECK(state.players[0].cell == cell(1, 1, 1));
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(state.movables[0].sliding == MoveDirection::Right);

    state = rules::step(level, state);
    CHECK(state.movables[0].cell == cell(4, 0, 1));
    CHECK(!state.movables[0].sliding); // wall ahead ends the slide
    CHECK(!rules::hasPendingMotion(level, state));
}

void testPlayerMovesWhileConveyorCarriesRock()
{
    TEST("playerMovesWhileConveyorCarriesRock");
    const Level level = makeLevel({
        { "....." },
        { "C> R " },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(1, 0, 1); // place the rock on the belt
    CHECK(rules::hasPendingMotion(level, state));

    // One step: the belt carries the rock while the player, on direct input,
    // walks into the cell the rock vacates.
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.players[0].cell == cell(1, 0, 1));
}

void testConveyorMovesRockEachStep()
{
    TEST("conveyorMovesRockEachStep");
    const Level level = makeLevel({
        { "....." },
        { "C>>R " },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(1, 0, 1);

    state = rules::step(level, state);
    CHECK(state.movables[0].cell == cell(2, 0, 1)); // still on a belt
    CHECK(rules::hasPendingMotion(level, state));

    state = rules::step(level, state);
    CHECK(state.movables[0].cell == cell(3, 0, 1)); // carried off the belt
    CHECK(!rules::hasPendingMotion(level, state));
    CHECK(state.players[0].cell == cell(0, 0, 1)); // player never moved
}

void testEnemyUsesConveyorsAndIceMomentum()
{
    TEST("enemyUsesConveyorsAndIceMomentum");
    const Level conveyor = makeLevel({
        { "...." },
        { "C>N " },
    });
    GameState conveyorState = rules::initialState(conveyor);
    conveyorState.enemies[0].cell = cell(1, 0, 1);
    CHECK(rules::hasPendingMotion(conveyor, conveyorState));
    conveyorState = rules::step(conveyor, conveyorState);
    CHECK(conveyorState.enemies[0].cell == cell(2, 0, 1));
    CHECK(!rules::hasPendingMotion(conveyor, conveyorState));

    const Level ice = makeLevel({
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
    const Level level = makeLevel({
        { "...." },
        { ">#RC" },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(0, 0, 1); // on the belt, wall ahead

    CHECK(rules::hasPendingMotion(level, state)); // it keeps trying
    CHECK(rules::step(level, state) == state);    // but nothing changes
}

void testConveyorRockBlockedByPlayer()
{
    TEST("conveyorRockBlockedByPlayer");
    const Level level = makeLevel({
        { "..." },
        { ">CR" },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(0, 0, 1); // on the belt, player ahead

    CHECK(rules::step(level, state) == state);
}

void testConveyorRockIntoWater()
{
    TEST("conveyorRockIntoWater");
    const Level level = makeLevel({
        { "..W." },
        { "C> R" },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(1, 0, 1);

    state = rules::step(level, state);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].fallen);
    CHECK(!state.movables[0].sliding);
    CHECK(!rules::isUnfilledWater(level, state, cell(2, 0, 1)));
}

void testIceIntoWater()
{
    TEST("iceIntoWater");
    const Level level = makeLevel({
        { "..W." },
        { "CI  " },
    });
    GameState state = rules::initialState(level);

    // The push lands the ice on the water cell; it falls in and the fall
    // cancels its momentum.
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].fallen);
    CHECK(!state.movables[0].sliding);
    CHECK(!rules::hasPendingMotion(level, state));
}

void testPlayerSlidesOnFallenIce()
{
    TEST("playerSlidesOnFallenIce");
    const Level level = makeLevel({
        { "...W." },
        { "CI   " },
    });
    GameState state = rules::initialState(level);

    state = rules::step(level, state, MoveDirection::Right); // push; ice slides
    CHECK(state.movables[0].sliding == MoveDirection::Right);
    state = rules::step(level, state); // ice reaches the water and falls in
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(state.movables[0].fallen);

    state = rules::step(level, state, MoveDirection::Right); // player to x=2
    CHECK(state.players[0].cell == cell(2, 0, 1));

    // Stepping onto the ice-filled water gives the player slide momentum.
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 0, 1));
    CHECK(state.players[0].sliding == MoveDirection::Right);
    CHECK(rules::hasPendingMotion(level, state));

    // Momentum carries the player off the ice, then ends on normal ground.
    state = rules::step(level, state);
    CHECK(state.players[0].cell == cell(4, 0, 1));
    CHECK(!state.players[0].sliding);
    CHECK(!state.players[0].dead);
}

void testSlideMomentumOverridesInput()
{
    TEST("slideMomentumOverridesInput");
    const Level level = makeLevel({
        { "...W..", "......" },
        { "CI    ", "      " },
    });
    GameState state = rules::initialState(level);
    state = rules::step(level, state, MoveDirection::Right); // push
    state = rules::step(level, state);                       // ice falls into water
    state = rules::step(level, state, MoveDirection::Right); // player to x=2
    state = rules::step(level, state, MoveDirection::Right); // onto the ice floor
    CHECK(state.players[0].sliding == MoveDirection::Right);

    // Input cannot steer a sliding player: the slide continues instead.
    state = rules::step(level, state, MoveDirection::Down);
    CHECK(state.players[0].cell == cell(4, 0, 1));
    CHECK(state.players[0].cell.y == 0);
}

void testPressurePlatesDoNotLockEnd()
{
    TEST("pressurePlatesDoNotLockEnd");
    const Level level = makeLevel({
        { "..." },
        { "CPE" },
    });
    GameState state = rules::initialState(level);
    CHECK(!rules::isAtUnlockedEnd(level, state));
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(rules::isPressurePlateActive(level, state, cell(1, 0, 1)));
    CHECK(!rules::isAtUnlockedEnd(level, state));
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(!rules::isPressurePlateActive(level, state, cell(1, 0, 1)));
    CHECK(rules::isAtUnlockedEnd(level, state));
}

void testClosedGateIsAFloorAndOpeningDropsTheStackOnIt()
{
    TEST("closedGateIsAFloorAndOpeningDropsTheStackOnIt");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "....." },
            { "PC G " },
            { "   R " },
            { "   R " },
        },
        .gates = { Level::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
    }, "gate bridge");
    const GameState state = rules::initialState(level);
    CHECK(state.movables.size() == 2);
    CHECK(!rules::cellAllowsEntity(level, state, cell(3, 0, 1)));

    const GameState opened = rules::step(level, state, MoveDirection::Left);
    CHECK(opened.players[0].cell == cell(0, 0, 1));
    CHECK(opened.movables[0].cell == cell(3, 0, 1));
    CHECK(opened.movables[1].cell == cell(3, 0, 2));
    CHECK(!opened.movables[0].fallen);

    // Leaving the plate cannot close the gate on the rock now inside it.
    const GameState released = rules::step(level, opened, MoveDirection::Right);
    CHECK(released.players[0].cell == cell(1, 0, 1));
    CHECK(rules::isGateOpen(level, released, level.gates().front()));
    CHECK(released.movables[0].cell == cell(3, 0, 1));
    CHECK(released.movables[1].cell == cell(3, 0, 2));
}

void testHeroWalksOnClosedGateAndFallsThroughOpenOne()
{
    TEST("heroWalksOnClosedGateAndFallsThroughOpenOne");
    const auto makeGateLevel = [](const char* plateRow, bool rockOnPlate) {
        std::vector<Level::Plate> plates;
        if (rockOnPlate) {
            plates.push_back({
                .cell = cell(0, 0, 1),
                .tile = TileType::PressurePlate,
            });
        }
        return Level::loadFromDefinition({
            .layers = {
                { "...." },
                { plateRow },
                { " C  " },
            },
            .gates = { Level::Gate {
                .cell = cell(2, 0, 1),
                .pressurePlates = { cell(0, 0, 1) },
            } },
            .plates = plates,
        }, "gate floor");
    };

    const Level closed = makeGateLevel("P#G#", false);
    GameState state = rules::initialState(closed);
    state = rules::step(closed, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(2, 0, 2));
    state = rules::step(closed, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 0, 2));

    const Level open = makeGateLevel("R#G#", true);
    const GameState start = rules::initialState(open);
    CHECK(rules::isGateOpen(open, start, open.gates().front()));
    const GameState fell = rules::step(open, start, MoveDirection::Right);
    CHECK(fell.players[0].cell == cell(2, 0, 1));
    CHECK(!fell.players[0].dead);
}

void testClosingGateCrushesKillableUnitsButNotBlocks()
{
    TEST("closingGateCrushesKillableUnitsButNotBlocks");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "......" },
            { "G  PQK" },
        },
        .gates = { Level::Gate {
            .cell = cell(0, 0, 1),
            .pressurePlates = { cell(3, 0, 1) },
        } },
    }, "crushing gate");
    const GameState initial = rules::initialState(level);
    CHECK(initial.players.size() == 2);
    // The rogue holds the plate; something stands in the open gate.
    const auto withOccupant = [&](const auto& place) {
        GameState state = initial;
        state.players[0].cell = cell(3, 0, 1);
        place(state);
        CHECK(rules::isGateOpen(level, state, level.gates().front()));
        return rules::scopedStep(
            level,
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
    CHECK(!rules::isGateOpen(level, hero, level.gates().front()));
    CHECK(!rules::cellAllowsEntity(level, hero, cell(0, 0, 1)));

    const GameState enemy = withOccupant([](GameState& state) {
        state.enemies.push_back({ .id = 100, .cell = cell(0, 0, 1) });
    });
    CHECK(enemy.enemies[0].dead);
    CHECK(!rules::isGateOpen(level, enemy, level.gates().front()));

    const GameState turret = withOccupant([](GameState& state) {
        state.movables.push_back({
            .id = 101,
            .type = TileType::TurretNorth,
            .cell = cell(0, 0, 1),
        });
    });
    CHECK(turret.movables[0].dead);
    CHECK(!rules::isGateOpen(level, turret, level.gates().front()));

    // Rocks and ice cannot die, so they hold the gate open instead.
    for (const TileType block : { TileType::Rock, TileType::Ice }) {
        const GameState held = withOccupant([block](GameState& state) {
            state.movables.push_back({
                .id = 102,
                .type = block,
                .cell = cell(0, 0, 1),
            });
        });
        CHECK(held.players[0].cell == cell(4, 0, 1));
        CHECK(!held.movables[0].dead);
        CHECK(held.movables[0].cell == cell(0, 0, 1));
        CHECK(rules::isGateOpen(level, held, level.gates().front()));
    }
}

void testStartOpenGateInvertsAndClosesWhenPressed()
{
    TEST("startOpenGateInvertsAndClosesWhenPressed");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "....." },
            { "PC G " },
        },
        .gates = { Level::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
            .startOpen = true,
        } },
    }, "start-open gate");
    GameState state = rules::initialState(level);
    CHECK(rules::isGateOpen(level, state, level.gates().front()));
    CHECK(rules::cellAllowsEntity(level, state, cell(3, 0, 1)));
    state.enemies.push_back({ .id = 100, .cell = cell(3, 0, 1) });

    const GameState pressed = rules::step(level, state, MoveDirection::Left);
    CHECK(pressed.players[0].cell == cell(0, 0, 1));
    CHECK(!rules::isGateOpen(level, pressed, level.gates().front()));
    CHECK(!rules::cellAllowsEntity(level, pressed, cell(3, 0, 1)));
    CHECK(pressed.enemies[0].dead);

    const GameState released = rules::step(level, pressed, MoveDirection::Right);
    CHECK(released.players[0].cell == cell(1, 0, 1));
    CHECK(rules::isGateOpen(level, released, level.gates().front()));

    // An unlinked start-open gate never closes.
    const Level unlinked = Level::loadFromDefinition({
        .layers = { { "..." }, { "C G" } },
        .gates = { Level::Gate { .cell = cell(2, 0, 1), .startOpen = true } },
    }, "unlinked start-open gate");
    CHECK(rules::isGateOpen(
        unlinked, rules::initialState(unlinked), unlinked.gates().front()));
}

void testStartOpenGateDropsWhatRestsOnItWhenReleased()
{
    TEST("startOpenGateDropsWhatRestsOnItWhenReleased");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "......", "......" },
            { "Q#G#  ", "      " },
            { " K    ", "      " },
        },
        .gates = { Level::Gate {
            .cell = cell(2, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
            .startOpen = true,
        } },
        .plates = { Level::Plate {
            .cell = cell(0, 0, 1),
            .tile = TileType::PressurePlate,
        } },
    }, "start-open trapdoor");
    GameState state = rules::initialState(level);
    CHECK(state.players.size() == 2);
    CHECK(state.players[1].character == CharacterType::Knight);
    // The rogue holds the plate, so the start-open gate is closed.
    CHECK(!rules::isGateOpen(level, state, level.gates().front()));

    // The knight walks out onto the closed gate.
    state = rules::scopedStep(
        level, state, MoveDirection::Right, {},
        { .actors = { state.players[1].id } });
    CHECK(state.players[1].cell == cell(2, 0, 2));

    // The rogue leaves the plate; the gate opens beneath the knight.
    state = rules::scopedStep(
        level, state, MoveDirection::Down, {},
        { .actors = { state.players[0].id } });
    CHECK(state.players[0].cell == cell(0, 1, 1));
    CHECK(rules::isGateOpen(level, state, level.gates().front()));
    CHECK(state.players[1].cell == cell(2, 0, 1));
    CHECK(!state.players[1].dead);
}

void testGateDropJoinsClosureWithoutTakingInput()
{
    TEST("gateDropJoinsClosureWithoutTakingInput");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "....." },
            { "PQ G#" },
            { "   K " },
        },
        .gates = { Level::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
    }, "gate drop scope");
    const GameState state = rules::initialState(level);
    CHECK(state.players.size() == 2);
    CHECK(state.players[1].character == CharacterType::Knight);
    CHECK(state.players[1].cell == cell(3, 0, 2));

    const GameState stepped = rules::scopedStep(
        level,
        state,
        MoveDirection::Left,
        {},
        { .actors = { state.players[0].id } });
    CHECK(stepped.players[0].cell == cell(0, 0, 1));
    // The knight falls into the gate cell but does not walk on with the
    // rogue's input.
    CHECK(stepped.players[1].cell == cell(3, 0, 1));
    CHECK(!stepped.players[1].dead);
    CHECK(rules::isGateOpen(level, stepped, level.gates().front()));
}

void testClosedGateBlocksMovementAndLinkedPlateOpensIt()
{
    TEST("closedGateBlocksMovementAndLinkedPlateOpensIt");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "..." },
            { "PCG" },
        },
        .gates = { Level::Gate {
            .cell = cell(2, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
            .color = { 0.25f, 0.7f, 1.0f },
        } },
    }, "gate movement");
    GameState state = rules::initialState(level);
    CHECK(!rules::isGateOpen(level, state, level.gates().front()));
    CHECK(!rules::cellAllowsEntity(level, state, cell(2, 0, 1)));
    const GameState blocked = rules::step(level, state, MoveDirection::Right);
    CHECK(blocked.players[0].cell == cell(1, 0, 1));

    state.movables.push_back({
        .id = 99,
        .type = TileType::Rock,
        .cell = cell(0, 0, 1),
    });
    CHECK(rules::isGateOpen(level, state, level.gates().front()));
    CHECK(rules::cellAllowsEntity(level, state, cell(2, 0, 1)));
    const GameState passed = rules::step(level, state, MoveDirection::Right);
    CHECK(passed.players[0].cell == cell(2, 0, 1));
}

// Layer 1: plate at x=0, hero at x=2, rotator at x=4. A rock authored at x=5
// is moved onto the rotator in the state.
Level makeRotatorLevel(char rotatorTile, char unitTile = 'R')
{
    std::string row = "P C ";
    row += rotatorTile;
    row += unitTile;
    return Level::loadFromDefinition({
        .layers = {
            { "......." },
            { row },
        },
        .rotators = { Level::Rotator {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
    }, "rotator level");
}

void testRotatorTurnsOccupantOncePerPress()
{
    TEST("rotatorTurnsOccupantOncePerPress");
    const Level level = makeRotatorLevel(')');
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(4, 0, 1);
    CHECK(!rules::isRotatorEngaged(level, state, level.rotators().front()));

    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(1, 0, 1));
    CHECK(state.movables[0].quarterTurns == 0);

    // Stepping onto the linked plate turns the rock a quarter turn.
    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(rules::isRotatorEngaged(level, state, level.rotators().front()));
    CHECK(state.movables[0].quarterTurns == 1);
    CHECK(state.movables[0].cell == cell(4, 0, 1));
    CHECK(!rules::hasPendingMotion(level, state));

    // Staying on the plate does not keep the rotator turning.
    state = rules::step(level, state);
    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(!state.players[0].dead);
    CHECK(state.movables[0].quarterTurns == 1);

    // Stepping off and back on turns it again.
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.movables[0].quarterTurns == 1);
    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.movables[0].quarterTurns == 2);
    for (int press = 0; press < 2; ++press) {
        state = rules::step(level, state, MoveDirection::Right);
        state = rules::step(level, state, MoveDirection::Left);
    }
    CHECK(state.movables[0].quarterTurns == 0);
}

void testCounterClockwiseRotatorAndPressedStart()
{
    TEST("counterClockwiseRotatorAndPressedStart");
    const Level level = makeRotatorLevel('(');
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(4, 0, 1);
    state.players[0].cell = cell(1, 0, 1);
    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.movables[0].quarterTurns == 3);

    // A plate already pressed when a step begins does not fire the rotator.
    GameState pressed = rules::initialState(level);
    pressed.movables[0].cell = cell(4, 0, 1);
    pressed.movables.push_back({
        .id = 99,
        .type = TileType::Rock,
        .cell = cell(0, 0, 1),
    });
    pressed = rules::step(level, pressed, MoveDirection::Left);
    CHECK(pressed.players[0].cell == cell(1, 0, 1));
    CHECK(pressed.movables[0].quarterTurns == 0);

    // An unlinked rotator never turns anything.
    const Level unlinked = Level::loadFromDefinition({
        .layers = { { "....." }, { "PC )R" } },
        .rotators = { Level::Rotator { .cell = cell(3, 0, 1) } },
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
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "........" },
            { "P C )n N" },
        },
        .rotators = { Level::Rotator {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
    }, "turret rotator");
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(4, 0, 1);
    state.players[0].cell = cell(1, 0, 1);
    CHECK(rules::turretDirection(state.movables[0]) == MoveDirection::Up);
    const rules::StepResult result =
        rules::stepWithEvents(level, state, MoveDirection::Left);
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
    const Level westward = Level::loadFromDefinition({
        .layers = {
            { "......" },
            { "P C (n" },
        },
        .rotators = { Level::Rotator {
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
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "......" },
            { "PRC ) " },
        },
        .rotators = { Level::Rotator {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
    }, "hero rotator");
    GameState state = rules::initialState(level);
    GameState::Player bystander;
    bystander.id = 99;
    bystander.controller = 99;
    bystander.character = CharacterType::Rogue;
    bystander.cell = cell(4, 0, 1);
    state.players.push_back(bystander);
    const rules::StepScope scope { .actors = { state.players[0].id } };
    const GameState after = rules::scopedStep(
        level, state, MoveDirection::Left, {}, scope);
    CHECK(after.movables[0].cell == cell(0, 0, 1));
    CHECK(after.players[0].cell == cell(1, 0, 1));
    CHECK(after.players[1].cell == cell(4, 0, 1));
    CHECK(after.players[1].quarterTurns == 1);
    CHECK(after.players[0].quarterTurns == 0);

    GameState enemyState = rules::initialState(level);
    enemyState.enemies.push_back({ .id = 77, .cell = cell(4, 0, 1) });
    const GameState enemyAfter =
        rules::step(level, enemyState, MoveDirection::Left);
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
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "......" },
            { "P C R " },
        },
        .rotators = { Level::Rotator {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
        .plates = { Level::Plate {
            .cell = cell(4, 0, 1),
            .tile = TileType::RotatorClockwise,
        } },
    }, "rock on rotator");
    CHECK(level.tileAt(4, 0, 1) == TileType::RotatorClockwise);
    GameState state = rules::initialState(level);
    CHECK(state.movables[0].cell == cell(4, 0, 1));
    state = rules::step(level, state, MoveDirection::Left);
    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(state.movables[0].quarterTurns == 1);

    // A hero authored on an End has already finished; a rock authored on a
    // pressure plate holds its gate open from the first frame.
    const Level startsDone = Level::loadFromDefinition({
        .layers = {
            { "...." },
            { "Q RG" },
        },
        .gates = { Level::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(2, 0, 1) },
        } },
        .plates = {
            Level::Plate { .cell = cell(0, 0, 1), .tile = TileType::End },
            Level::Plate {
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

void testMirrorsPushAndReflectFromTheirCurrentCell()
{
    TEST("mirrorsPushAndReflectFromTheirCurrentCell");
    for (const TileType type : { TileType::MagicMirrorNorthWest,
             TileType::MagicMirrorNorthEast, TileType::MagicMirrorSouthWest,
             TileType::MagicMirrorSouthEast }) {
        std::string row = "C";
        row += tileTypeToChar(type);
        row += "  #";
        const Level level = Level::loadFromLayers(
            { { "....." }, { row } }, "pushable mirror");
        GameState before = rules::initialState(level);
        CHECK(before.movables.size() == 1);
        before.movables[0].quarterTurns = 1;
        CHECK(level.tileAt(1, 0, 1) == TileType::Air);
        const GameState pushed = rules::step(level, before, MoveDirection::Right);
        CHECK(pushed.players[0].cell == cell(1, 0, 1));
        CHECK(pushed.movables[0].cell == cell(2, 0, 1));
        CHECK(pushed.movables[0].id == before.movables[0].id);
        CHECK(rules::mirrorTileAt(level, pushed, cell(2, 0, 1)) ==
            rules::rotateMirrorTile(type, 1));
        CHECK(!rules::mirrorTileAt(level, pushed, cell(1, 0, 1)));
        const StateDelta delta = StateDelta::between(before, pushed);
        GameState undone = pushed;
        delta.inverted().applyTo(undone);
        CHECK(undone == before);
        const GameState atWall = rules::step(level, pushed, MoveDirection::Right);
        CHECK(rules::step(level, atWall, MoveDirection::Right) == atWall);
    }

    const Level level = Level::loadFromLayers({
        { ".....", ".....", ".....", "....." },
        { "     ", "     ", " C1  ", "     " },
    }, "reflection after mirror push");
    GameState pushed = rules::step(level, rules::initialState(level), MoveDirection::Right);
    CHECK(pushed.movables[0].cell == cell(3, 2, 1));
    pushed.players[0].cell = cell(3, 0, 1);
    const auto reflected = rules::activateMirrors(level, pushed);
    CHECK(reflected && reflected->players[0].cell == cell(1, 2, 1));
    CHECK(reflected && reflected->movables[0] == pushed.movables[0]);
    pushed.movables[0].fallen = true;
    CHECK(!rules::mirrorTileAt(level, pushed, cell(3, 2, 1)));
    CHECK(!rules::activateMirrors(level, pushed));
}

void testPushingMirrorReleasesPressurePlate()
{
    TEST("pushingMirrorReleasesPressurePlate");
    const Level level = Level::loadFromDefinition({
        .layers = { { "....." }, { "C1 G " } },
        .gates = { Level::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(1, 0, 1) },
        } },
        .plates = { Level::Plate {
            .cell = cell(1, 0, 1), .tile = TileType::PressurePlate,
        } },
    }, "push mirror off pressure plate");
    const GameState initial = rules::initialState(level);
    CHECK(rules::isGateOpen(level, initial, level.gates().front()));
    const GameState pushed = rules::step(level, initial, MoveDirection::Right);
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    // The hero presses the plate until they leave it as well.
    CHECK(rules::isGateOpen(level, pushed, level.gates().front()));
    const GameState released = rules::step(level, pushed, MoveDirection::Left);
    CHECK(!rules::isPressurePlateActive(level, released, cell(1, 0, 1)));
    CHECK(!rules::isGateOpen(level, released, level.gates().front()));
}

void testMirrorOnRotatorTurnsAndReflectsDifferently()
{
    TEST("mirrorOnRotatorTurnsAndReflectsDifferently");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { ".....", ".....", ".....", ".....", "....." },
            { "P C  ", "     ", "  1  ", "     ", "     " },
        },
        .rotators = { Level::Rotator {
            .cell = cell(2, 2, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
        .plates = { Level::Plate {
            .cell = cell(2, 2, 1),
            .tile = TileType::RotatorClockwise,
        } },
    }, "mirror on rotator");
    CHECK(level.tileAt(2, 2, 1) == TileType::RotatorClockwise);
    CHECK(level.plateAt(cell(2, 2, 1)) == TileType::RotatorClockwise);
    GameState state = rules::initialState(level);
    CHECK(rules::mirrorTileAt(level, state, cell(2, 2, 1)) ==
        TileType::MagicMirrorNorthWest);
    // As authored, the hero north of the mirror is reflected west.
    const std::optional<GameState> westward = rules::activateMirrors(level, state);
    CHECK(westward && westward->players[0].cell == cell(0, 2, 1));

    state = rules::step(level, state, MoveDirection::Left);
    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(rules::mirrorQuarterTurnsAt(state, cell(2, 2, 1)) == 1);
    CHECK(rules::mirrorTileAt(level, state, cell(2, 2, 1)) ==
        TileType::MagicMirrorNorthEast);
    CHECK(state.movables[0].quarterTurns == 1);

    // Turned clockwise, it now reflects the same hero east.
    GameState north = state;
    north.players[0].cell = cell(2, 0, 1);
    const std::optional<GameState> eastward = rules::activateMirrors(level, north);
    CHECK(eastward && eastward->players[0].cell == cell(4, 2, 1));

    // Four presses bring it back to its authored orientation, and the list
    // of turned mirrors is empty again.
    for (int press = 0; press < 3; ++press) {
        state = rules::step(level, state, MoveDirection::Right);
        state = rules::step(level, state, MoveDirection::Left);
    }
    CHECK(state.turnedMirrors.empty());
    CHECK(rules::rotateMirrorTile(TileType::MagicMirrorSouthWest, 1) ==
        TileType::MagicMirrorNorthWest);
    CHECK(rules::rotateMirrorTile(TileType::MagicMirrorNorthWest, -1) ==
        TileType::MagicMirrorSouthWest);
    CHECK(rules::rotateMirrorTile(TileType::Rock, 1) == TileType::Rock);
}

void testMirrorOnPressurePlateHoldsItPressed()
{
    TEST("mirrorOnPressurePlateHoldsItPressed");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "......" },
            { "C 1G)R" },
        },
        .gates = { Level::Gate {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(2, 0, 1) },
        } },
        .rotators = { Level::Rotator {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(2, 0, 1) },
        } },
        .plates = { Level::Plate {
            .cell = cell(2, 0, 1),
            .tile = TileType::PressurePlate,
        } },
    }, "mirror on pressure plate");
    GameState state = rules::initialState(level);
    CHECK(rules::isPressurePlateActive(level, state, cell(2, 0, 1)));
    CHECK(rules::isGateOpen(level, state, level.gates().front()));
    // Held from the start, so the linked rotator never fires.
    state.movables[1].cell = cell(4, 0, 1);
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.movables[1].quarterTurns == 0);
}

void testStateDeltaCarriesMirrorTurns()
{
    TEST("stateDeltaCarriesMirrorTurns");
    GameState before;
    before.players.push_back({ .id = 1, .cell = cell(0, 0, 1) });
    rules::setMirrorQuarterTurns(before, cell(3, 0, 1), 2);
    GameState after = before;
    after.players[0].cell = cell(1, 0, 1);
    rules::setMirrorQuarterTurns(after, cell(3, 0, 1), 3);
    rules::setMirrorQuarterTurns(after, cell(1, 1, 1), 1);
    rules::setMirrorQuarterTurns(after, cell(0, 1, 1), 2);
    CHECK(after.turnedMirrors.size() == 3);
    // Sorted by layer, then row, then column.
    CHECK(after.turnedMirrors[0].cell == cell(3, 0, 1));
    CHECK(after.turnedMirrors[1].cell == cell(0, 1, 1));
    CHECK(after.turnedMirrors[2].cell == cell(1, 1, 1));

    const StateDelta delta = StateDelta::between(before, after);
    CHECK(delta.mirrors.size() == 3);
    CHECK(delta.changedEntityCount() == 1);
    GameState applied = before;
    delta.applyTo(applied);
    CHECK(applied == after);
    delta.inverted().applyTo(applied);
    CHECK(applied == before);

    GameState reset = after;
    rules::setMirrorQuarterTurns(reset, cell(1, 1, 1), 0);
    CHECK(reset.turnedMirrors.size() == 2);
    CHECK(rules::mirrorQuarterTurnsAt(reset, cell(1, 1, 1)) == 0);
}

// Layer 0 holds the elevator platform at x=4 with a rock riding it at
// (4, 0, 1). The hero walks left from x=2 onto the linked plate at x=0.
Level makeElevatorLevel(
    std::vector<int> levels,
    std::string layerTwo = "      ")
{
    return Level::loadFromDefinition({
        .layers = {
            { "....=." },
            { "P C R " },
            { std::move(layerTwo) },
            { "      " },
        },
        .elevators = { Level::Elevator {
            .cell = cell(4, 0, 0),
            .pressurePlates = { cell(0, 0, 1) },
            .levels = std::move(levels),
        } },
    }, "elevator level");
}

// Steps off the plate and back on, which presses it once more.
GameState repressElevatorPlate(const Level& level, GameState state)
{
    state = rules::step(level, state, MoveDirection::Right);
    return rules::step(level, state, MoveDirection::Left);
}

void testElevatorCycleHelpers()
{
    TEST("elevatorCycleHelpers");
    // [0, 3, 5, 7] travels 0 -> 3 -> 5 -> 7 -> 5 -> 3 -> 0.
    const std::vector<std::size_t> expected { 0, 1, 2, 3, 2, 1, 0, 1 };
    uint8_t phase = 0;
    for (const std::size_t stop : expected) {
        CHECK(rules::elevatorStopIndex(4, phase) == stop);
        phase = rules::elevatorNextPhase(4, phase);
    }
    CHECK(rules::elevatorNextPhase(1, 0) == 0);
    CHECK(rules::elevatorStopIndex(1, 0) == 0);
    CHECK(rules::elevatorNextPhase(2, 1) == 0);

    // A platform authored part-way along starts there, travelling forward.
    const Level::Elevator middle {
        .cell = cell(0, 0, 5),
        .levels = { 0, 3, 5, 7 },
    };
    CHECK(rules::elevatorInitialPhase(middle) == 2);
    const Level::Elevator last {
        .cell = cell(0, 0, 7),
        .levels = { 0, 3, 5, 7 },
    };
    CHECK(rules::elevatorStopIndex(
              4, rules::elevatorNextPhase(4, rules::elevatorInitialPhase(last))) ==
        2);
}

void testElevatorCarriesItsRidersAroundTheCycle()
{
    TEST("elevatorCarriesItsRidersAroundTheCycle");
    const Level level = makeElevatorLevel({ 0, 2, 3 });
    GameState state = rules::initialState(level);
    CHECK(state.elevators.size() == 1);
    CHECK(state.elevators[0].cell == cell(4, 0, 0));
    CHECK(state.elevators[0].phase == 0);
    CHECK(rules::liveTileAt(level, state, cell(4, 0, 0)) == TileType::Elevator);
    CHECK(!rules::cellAllowsEntity(level, state, cell(4, 0, 0)));

    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(1, 0, 1));
    CHECK(state.elevators[0].cell == cell(4, 0, 0));

    // Pressing the plate lifts the platform and its rock to the next stop.
    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(state.elevators[0].cell == cell(4, 0, 2));
    CHECK(state.elevators[0].phase == 1);
    CHECK(state.movables[0].cell == cell(4, 0, 3));
    CHECK(!state.movables[0].fallen);
    CHECK(!rules::hasPendingMotion(level, state));
    // The authored cell is open shaft now, and the platform is solid.
    CHECK(rules::liveTileAt(level, state, cell(4, 0, 0)) == TileType::Air);
    CHECK(rules::cellAllowsEntity(level, state, cell(4, 0, 0)));
    CHECK(rules::liveTileAt(level, state, cell(4, 0, 2)) == TileType::Elevator);
    CHECK(!rules::cellAllowsEntity(level, state, cell(4, 0, 2)));
    CHECK(rules::elevatorPlatformAt(level, state, cell(4, 0, 2)) ==
        std::optional<std::size_t>(0));

    // Staying on the plate does not move it again.
    state = rules::step(level, state);
    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(!state.players[0].dead);
    CHECK(state.elevators[0].cell == cell(4, 0, 2));

    // The top stop puts the rock on the plane above the top layer.
    state = repressElevatorPlate(level, state);
    CHECK(state.elevators[0].cell == cell(4, 0, 3));
    CHECK(state.elevators[0].phase == 2);
    CHECK(state.movables[0].cell == cell(4, 0, 4));

    // Then it turns back: 3 -> 2 -> 0, and on round again.
    state = repressElevatorPlate(level, state);
    CHECK(state.elevators[0].cell == cell(4, 0, 2));
    CHECK(state.elevators[0].phase == 3);
    CHECK(state.movables[0].cell == cell(4, 0, 3));
    state = repressElevatorPlate(level, state);
    CHECK(state.elevators[0].cell == cell(4, 0, 0));
    CHECK(state.elevators[0].phase == 0);
    CHECK(state.movables[0].cell == cell(4, 0, 1));
    state = repressElevatorPlate(level, state);
    CHECK(state.elevators[0].cell == cell(4, 0, 2));
    CHECK(state.elevators[0].phase == 1);
}

void testBlockedElevatorStaysAndKeepsItsPhase()
{
    TEST("blockedElevatorStaysAndKeepsItsPhase");
    // A wall above the rock's destination blocks the climb.
    const Level walled = makeElevatorLevel({ 0, 2 }, "    # ");
    GameState state = rules::initialState(walled);
    state.players[0].cell = cell(1, 0, 1);
    state = rules::step(walled, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(0, 0, 1));
    CHECK(state.elevators[0].cell == cell(4, 0, 0));
    CHECK(state.elevators[0].phase == 0);
    CHECK(state.movables[0].cell == cell(4, 0, 1));

    // A unit standing in the shaft blocks the descent.
    const Level level = makeElevatorLevel({ 0, 2 });
    GameState raised = rules::initialState(level);
    raised.players[0].cell = cell(1, 0, 1);
    raised = rules::step(level, raised, MoveDirection::Left);
    CHECK(raised.elevators[0].cell == cell(4, 0, 2));
    raised.movables.push_back({
        .id = 50,
        .type = TileType::Rock,
        .cell = cell(4, 0, 1),
    });
    const GameState blocked = repressElevatorPlate(level, raised);
    CHECK(blocked.elevators[0].cell == cell(4, 0, 2));
    CHECK(blocked.elevators[0].phase == 1);
    CHECK(blocked.movables[0].cell == cell(4, 0, 3));

    // An elevator with a single stop, or no linked plate, never moves.
    const Level single = makeElevatorLevel({ 0 });
    GameState still = rules::initialState(single);
    still.players[0].cell = cell(1, 0, 1);
    still = rules::step(single, still, MoveDirection::Left);
    CHECK(still.elevators[0] == rules::initialState(single).elevators[0]);
}

void testHeroRidesAnElevatorAndTurretsSeeTheArrival()
{
    TEST("heroRidesAnElevatorAndTurretsSeeTheArrival");
    // The plate sits on the platform itself, so stepping on rides it. The
    // turret at the top stop faces west, across the cell the hero arrives in.
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "....=." },
            { "  C P." },
            { "     ." },
            { "     w" },
        },
        .elevators = { Level::Elevator {
            .cell = cell(4, 0, 0),
            .pressurePlates = { cell(4, 0, 1) },
            .levels = { 0, 2 },
        } },
    }, "elevator turret");
    GameState state = rules::initialState(level);
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(3, 0, 1));
    const rules::StepResult result =
        rules::stepWithEvents(level, state, MoveDirection::Right);
    CHECK(result.state.elevators[0].cell == cell(4, 0, 2));
    CHECK(result.state.players[0].cell == cell(4, 0, 3));
    CHECK(result.state.players[0].dead);
    CHECK(!result.state.players[0].drowned);
    CHECK(result.turretShots.size() == 1);
    CHECK(result.turretShots.front().targetCell == cell(4, 0, 3));

    // Without the turret the hero simply arrives, and the scoped step that
    // moved it carries it too.
    const Level quiet = Level::loadFromDefinition({
        .layers = {
            { "....=." },
            { "  C P." },
            { "     ." },
            { "      " },
        },
        .elevators = { Level::Elevator {
            .cell = cell(4, 0, 0),
            .pressurePlates = { cell(4, 0, 1) },
            .levels = { 0, 2 },
        } },
    }, "elevator ride");
    GameState ride = rules::initialState(quiet);
    ride.players[0].cell = cell(3, 0, 1);
    const GameState arrived = rules::scopedStep(
        quiet,
        ride,
        MoveDirection::Right,
        {},
        { .actors = { ride.players[0].id } });
    CHECK(arrived.elevators[0].cell == cell(4, 0, 2));
    CHECK(arrived.players[0].cell == cell(4, 0, 3));
    CHECK(!arrived.players[0].dead);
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
    after.elevators[1] = { .cell = cell(5, 0, 3), .phase = 2 };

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

Level makeOpenMinecartLevel(bool blockRiderDestination = false)
{
    std::string riders = "     ";
    riders[2] = tileTypeToChar(TileType::Rock);
    if (blockRiderDestination) {
        riders[4] = tileTypeToChar(TileType::Wall);
    }
    return Level::loadFromDefinition({
        .layers = {
            { "....." },
            { "CPM-_" },
            { riders },
        },
        .plates = {
            { .cell = cell(2, 0, 1), .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Level::Minecart {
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
    const Level level = makeOpenMinecartLevel();
    GameState state = rules::initialState(level);
    CHECK(state.minecarts.size() == 1);
    CHECK(state.minecarts[0].cell == cell(2, 0, 1));
    CHECK(level.minecartRoutes()[0].stops ==
        (std::vector<GridPosition3> { cell(2, 0, 1), cell(4, 0, 1) }));

    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.minecarts[0].cell == cell(4, 0, 1));
    CHECK(state.movables[0].cell == cell(4, 0, 2));
    CHECK(rules::liveTileAt(level, state, cell(2, 0, 1)) ==
        TileType::RailStopEastWest);
    CHECK(rules::liveTileAt(level, state, cell(4, 0, 1)) ==
        TileType::Minecart);

    // Staying pressed does not retrigger. Releasing and pressing again moves
    // the open route back toward its starting stop.
    CHECK(rules::step(level, state) == state);
    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.minecarts[0].cell == cell(4, 0, 1));
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.minecarts[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].cell == cell(2, 0, 2));
}

void testMovableCanOccupyAndRideMinecartCell()
{
    TEST("movableCanOccupyAndRideMinecartCell");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "......." },
            { "CRM-_ P" },
        },
        .plates = {
            { .cell = cell(2, 0, 1), .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Level::Minecart {
            .cell = cell(2, 0, 1),
            .pressurePlates = { cell(6, 0, 1) },
            .initialDirection = 1,
        } },
        .character = CharacterType::Rogue,
    }, "occupiable minecart");
    GameState state = rules::initialState(level);

    CHECK(rules::cellAllowsEntity(level, state, cell(2, 0, 1)));
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.minecarts[0].cell == cell(2, 0, 1));

    // Press the remote switch after the rock has boarded. It remains in the
    // cart's rail cell for the whole trip and arrives at the next stop.
    state.players[0].cell = cell(5, 0, 1);
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.minecarts[0].cell == cell(4, 0, 1));
    CHECK(state.movables[0].cell == cell(4, 0, 1));
}

void testBlockedMinecartKeepsItsStopAndPhase()
{
    TEST("blockedMinecartKeepsItsStopAndPhase");
    const Level level = makeOpenMinecartLevel(true);
    const GameState state = rules::initialState(level);
    const GameState pressed = rules::step(level, state, MoveDirection::Right);
    CHECK(pressed.minecarts == state.minecarts);
}

void testMinecartLoopKeepsCirclingInSelectedDirection()
{
    TEST("minecartLoopKeepsCirclingInSelectedDirection");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "....", "....", "...." },
            { "6M7C", "| !P", "5_8." },
        },
        .plates = {
            { .cell = cell(1, 0, 1), .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Level::Minecart {
            .cell = cell(1, 0, 1),
            .pressurePlates = { cell(3, 1, 1) },
            .initialDirection = 1,
        } },
        .character = CharacterType::Rogue,
    }, "minecart loop");
    GameState state = rules::initialState(level);
    const auto press = [&]() {
        state = rules::step(level, state, MoveDirection::Down);
    };
    const auto release = [&]() {
        state = rules::step(level, state, MoveDirection::Up);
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
    // Mirrors the editor setup from level5/screen2: a four-stop loop, two
    // independently controlled heroes, and one linked pressure plate.
    const Level level = Level::loadFromDefinition({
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
        .minecarts = { Level::Minecart {
            .cell = cell(6, 5, 1),
            .pressurePlates = { cell(8, 3, 1) },
            .initialDirection = 1,
        } },
    }, "authored minecart loop");
    GameState state = rules::initialState(level);
    CHECK(level.minecartRoutes()[0].loop);
    CHECK(level.minecartRoutes()[0].stops.size() == 4);

    const auto knight = std::ranges::find(
        state.players, CharacterType::Knight, &GameState::Player::character);
    CHECK(knight != state.players.end());
    const std::size_t knightIndex = static_cast<std::size_t>(
        knight - state.players.begin());
    state.players[knightIndex].cell = cell(7, 3, 1);
    const EntityId knightId = state.players[knightIndex].id;
    state = rules::scopedStep(
        level,
        state,
        MoveDirection::Right,
        {},
        { .actors = { knightId } });

    CHECK(rules::isPressurePlateActive(level, state, cell(8, 3, 1)));
    CHECK(state.minecarts[0].cell == cell(11, 3, 1));
}

void testMinecartGateAdmitsCartsAndCharactersAndRejectsBlocks()
{
    TEST("minecartGateAdmitsCartsAndCharactersAndRejectsBlocks");
    for (bool stopAtGate : { false, true }) {
        Level::Definition definition {
            .layers = { { "....." }, { stopAtGate ? "C Mgg" : "C Mg_" } },
            .plates = {
                { .cell = cell(0, 0, 1), .tile = TileType::Button },
                { .cell = cell(2, 0, 1), .tile = TileType::RailStopEastWest },
                { .cell = cell(3, 0, 1), .tile = TileType::RailStraightEastWest },
            },
            .minecarts = { Level::Minecart {
                .cell = cell(2, 0, 1), .pressurePlates = { cell(0, 0, 1) },
                .initialDirection = 1,
            } },
        };
        if (stopAtGate) {
            definition.plates.push_back({
                .cell = cell(4, 0, 1), .tile = TileType::RailStopEastWest,
            });
        }
        const Level level = Level::loadFromDefinition(definition, "minecart gate");
        const GameState start = rules::initialState(level);
        CHECK(!rules::cellAllowsEntity(level, start, cell(3, 0, 1)));
        const auto emptyTrip = rules::activate(level, start);
        CHECK(emptyTrip.has_value());
        if (emptyTrip) {
            CHECK(emptyTrip->minecarts[0].cell == cell(4, 0, 1));
            if (stopAtGate) {
                CHECK(!rules::cellAllowsEntity(level, *emptyTrip, cell(4, 0, 1)));
            }
        }
        for (int riderHeight : { 0, 1 }) {
            GameState boarded = start;
            auto hero = boarded.players[0];
            hero.id = 2;
            hero.controller = 2;
            hero.cell = cell(2, 0, 1 + riderHeight);
            boarded.players.push_back(hero);
            const auto trip = rules::activate(level, boarded);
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
            const GameState released = rules::step(level, *trip);
            const auto returnTrip = rules::activate(level, released);
            CHECK(returnTrip.has_value());
            if (returnTrip) {
                CHECK(returnTrip->minecarts[0].cell == cell(2, 0, 1));
                CHECK(returnTrip->players[1].cell == cell(2, 0, 1 + riderHeight));
            }
        }
        for (TileType block : { TileType::Rock, TileType::Ice,
                 TileType::TurretEast, TileType::MagicMirrorNorthWest }) {
            for (int height : { 0, 1 }) {
                GameState loaded = start;
                loaded.movables.push_back({
                    .id = 3, .type = block, .cell = cell(2, 0, 1 + height),
                });
                const auto blocked = rules::activate(level, loaded);
                CHECK(blocked.has_value());
                if (blocked) {
                    CHECK(blocked->minecarts == loaded.minecarts);
                    CHECK(blocked->movables[0].cell == loaded.movables[0].cell);
                }
            }
        }
    }

    const Level walking = Level::loadFromDefinition(
        { .layers = { { ".." }, { "Cg" } } }, "walking into cart gate");
    const GameState walker = rules::initialState(walking);
    CHECK(rules::step(walking, walker, MoveDirection::Right).players[0].cell ==
        walker.players[0].cell);
    for (TileType block : { TileType::Rock, TileType::Ice,
             TileType::TurretEast, TileType::MagicMirrorNorthWest }) {
        std::string row = "C g";
        row[1] = tileTypeToChar(block);
        const Level pushing = Level::loadFromDefinition(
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

void testPlayerCanWalkIntoWaterAndDrown()
{
    TEST("playerCanWalkIntoWaterAndDrown");
    const Level level = Level::loadFromLayers(
        {
            { ". " },
            { "C " },
        },
        "water-layer drowning",
        0U);
    const GameState state = rules::initialState(level);
    CHECK(rules::isUnfilledWater(level, state, cell(1, 0, 1)));

    const GameState drowned = rules::step(level, state, MoveDirection::Right);
    CHECK(drowned.players[0].cell == cell(1, 0, 1));
    CHECK(drowned.players[0].dead);
    CHECK(drowned.players[0].drowned);
    CHECK(!drowned.players[0].sliding);
    CHECK(rules::isUnfilledWater(level, drowned, cell(1, 0, 1)));
}

void testPlayerCanSlideIntoWater()
{
    TEST("playerCanSlideIntoWater");
    const Level level = makeLevel({
        { "...WW" },
        { "CI   " },
    });
    GameState state = rules::initialState(level);

    state = rules::step(level, state, MoveDirection::Right); // push the ice
    state = rules::step(level, state); // ice fills the first water tile
    state = rules::step(level, state, MoveDirection::Right);
    state = rules::step(level, state, MoveDirection::Right); // step onto ice
    CHECK(state.players[0].cell == cell(3, 0, 1));
    CHECK(state.players[0].sliding == MoveDirection::Right);

    state = rules::step(level, state); // momentum carries the player into water
    CHECK(state.players[0].cell == cell(4, 0, 1));
    CHECK(state.players[0].dead);
    CHECK(state.players[0].drowned);
    CHECK(!state.players[0].sliding);
}

void testRockFillsWater()
{
    TEST("rockFillsWater");
    const Level level = makeLevel({
        { "..W." },
        { "CR  " },
    });
    GameState state = rules::initialState(level);

    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].fallen);
    CHECK(!rules::isUnfilledWater(level, state, cell(2, 0, 1)));

    // The filled water is now safe to walk over.
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(2, 0, 1));
    CHECK(!state.players[0].dead);
}

void testLadderClimb()
{
    TEST("ladderClimb");
    const Level level = makeLevel({
        { "..." },
        { ".LC" },
    });
    GameState state = rules::initialState(level);

    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(1, 0, 1)); // onto the ladder

    // Moving toward the attached ground climbs on top of it.
    state = rules::step(level, state, MoveDirection::Left);
    CHECK(state.players[0].cell == cell(0, 0, 2));
    CHECK(!state.players[0].dead);
}

void testLadderClimbBlockedByMovable()
{
    TEST("ladderClimbBlockedByMovable");
    // A rock sits on top of the ground block the ladder is attached to.
    const Level level = makeLevel({
        { "..." },
        { ".LC" },
        { "R  " },
    });
    GameState state = rules::initialState(level);
    state = rules::step(level, state, MoveDirection::Left); // onto ladder
    CHECK(state.players[0].cell == cell(1, 0, 1));

    // The climb destination (0, 0, 2) is occupied by the rock, and the flat
    // target is solid ground, so the step changes nothing.
    CHECK(rules::step(level, state, MoveDirection::Left) == state);
}

void testPlayerCanFallIntoVoidInsideTheBoard()
{
    TEST("playerCanFallIntoVoidInsideTheBoard");
    const Level level = makeLevel({
        { ".  " },
        { "C  " },
    });
    const GameState initial = rules::initialState(level);
    const GameState fallen = rules::step(level, initial, MoveDirection::Right);
    CHECK(fallen.players[0].cell == cell(1, 0, 0));
    CHECK(fallen.players[0].dead);
    CHECK(!fallen.players[0].drowned);
    const GameState outside = rules::step(level, initial, MoveDirection::Left);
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
            Level::LayerRows layers { { "...", "...", "..." }, { "   ", " C ", "   " } };
            const auto start = rules::movementTarget(cell(1, 1, 1), direction);
            layers[1][start.y][start.x] = unit;
            const auto level = makeLevel(layers);
            const auto before = rules::initialState(level);
            const auto after = rules::step(level, before, direction);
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
    const Level level = makeLevel({
        { "..." },
        { ".. " },
        { "C  " },
    });
    GameState state = rules::step(level, rules::initialState(level), MoveDirection::Right);
    CHECK(state.players[0].cell == cell(1, 0, 2));
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(2, 0, 1));
    CHECK(!state.players[0].dead);
}

void testPushIntoVoidRespectsCapacity()
{
    TEST("pushIntoVoidRespectsCapacity");
    const Level rock = makeLevel({ { "..  " }, { "CR  " } });
    const GameState shovedRock = rules::step(rock, rules::initialState(rock), MoveDirection::Right);
    CHECK(shovedRock.players[0].cell == cell(1, 0, 1));
    CHECK(shovedRock.movables[0].cell == cell(2, 0, 0));
    CHECK(shovedRock.movables[0].dead);
    CHECK(!shovedRock.movables[0].fallen);

    const Level enemy = makeLevel({ { "..  " }, { "CN  " } });
    const GameState shovedEnemy = rules::step(enemy, rules::initialState(enemy), MoveDirection::Right);
    CHECK(shovedEnemy.players[0].cell == cell(1, 0, 1));
    CHECK(shovedEnemy.enemies[0].cell == cell(2, 0, 0));
    CHECK(shovedEnemy.enemies[0].dead);
    CHECK(!shovedEnemy.enemies[0].fallen);

    for (const auto hero : { CharacterType::Rogue, CharacterType::Knight }) {
        const Level chain = makeLevel({ { "... " }, { "CRR " } }, hero);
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
    const Level level = makeLevel({
        { "...  " },
        { "C>>  " },
    });
    auto before = rules::initialState(level);
    before.movables.push_back({ .id = 30, .type = TileType::Rock, .cell = cell(2, 0, 1) });
    const GameState after = rules::step(level, before);
    CHECK(after.movables[0].cell == cell(3, 0, 0));
    CHECK(after.movables[0].dead);
    CHECK(!after.movables[0].fallen);
}

void testConveyorCarriesPlayer()
{
    TEST("conveyorCarriesPlayer");
    const Level level = makeLevel({
        { "...." },
        { "C>> " },
    });
    GameState state = rules::initialState(level);
    state.players[0].cell = cell(1, 0, 1); // standing on the first belt
    CHECK(rules::hasPendingMotion(level, state));

    // Without input the belt carries the player; direct input overrides it.
    const GameState carried = rules::step(level, state);
    CHECK(carried.players[0].cell == cell(2, 0, 1));

    const GameState steered = rules::step(level, state, MoveDirection::Left);
    CHECK(steered.players[0].cell == cell(0, 0, 1));
}

void testFastConveyorRate()
{
    TEST("fastConveyorRate");
    const Level level = makeLevel({
        { "....." },
        { "C>>R " },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(1, 0, 1);

    // At two tiles per step the belt carries the rock across both belt cells
    // in a single step; it stops once carried onto plain ground.
    rules::StepRates rates;
    rates.conveyor = 2;
    state = rules::step(level, state, std::nullopt, rates);
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(!rules::hasPendingMotion(level, state));
}

void testFastPlayerRate()
{
    TEST("fastPlayerRate");
    const Level level = makeLevel({
        { "....." },
        { "C    " },
    });
    rules::StepRates rates;
    rates.playerMove = 2;
    const GameState moved = rules::step(level, rules::initialState(level), MoveDirection::Right, rates);
    CHECK(moved.players[0].cell == cell(2, 0, 1));

    // A fast player shoves a pushable along, one push per micro-step.
    const Level pushLevel = makeLevel({
        { "....." },
        { "CR   " },
    });
    const GameState pushed = rules::step(pushLevel, rules::initialState(pushLevel), MoveDirection::Right, rates);
    CHECK(pushed.players[0].cell == cell(2, 0, 1));
    CHECK(pushed.movables[0].cell == cell(3, 0, 1));
}

void testFastSlideRate()
{
    TEST("fastSlideRate");
    const Level level = makeLevel({
        { "......" },
        { "CI   #" },
    });
    rules::StepRates rates;
    rates.slide = 2;
    GameState state = rules::initialState(level);

    // The push spends the ice's first tile; its fresh momentum spends the
    // second within the same step (budgets follow the current source).
    state = rules::step(level, state, MoveDirection::Right, rates);
    CHECK(state.movables[0].cell == cell(3, 0, 1));
    CHECK(state.movables[0].sliding == MoveDirection::Right);

    // Two more tiles of slide; the wall is next, so momentum ends.
    state = rules::step(level, state, std::nullopt, rates);
    CHECK(state.movables[0].cell == cell(4, 0, 1));
    CHECK(!state.movables[0].sliding);
    CHECK(!rules::hasPendingMotion(level, state));
}

void testZeroRateFreezesSource()
{
    TEST("zeroRateFreezesSource");
    const Level level = makeLevel({
        { "...." },
        { "C> R " },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(1, 0, 1);

    // Conveyors at zero tiles per step carry nothing.
    rules::StepRates rates;
    rates.conveyor = 0;
    const GameState stepped = rules::step(level, state, std::nullopt, rates);
    CHECK(stepped.movables[0].cell == cell(1, 0, 1));
    CHECK(stepped == state);
}

void testContestedConveyorDestinationBlocksEveryMover()
{
    TEST("contestedConveyorDestinationBlocksEveryMover");
    const Level level = makeLevel({
        { "...", "..." },
        { "> <", "CRR" },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(0, 0, 1);
    state.movables[1].cell = cell(2, 0, 1);

    CHECK(rules::hasPendingMotion(level, state));
    CHECK(rules::step(level, state) == state);

    // Resolution must not depend on movable vector order.
    std::ranges::reverse(state.movables);
    CHECK(rules::step(level, state) == state);
}

void testPlayerAndMovableContestingDestinationBothWait()
{
    TEST("playerAndMovableContestingDestinationBothWait");
    const Level level = makeLevel({
        { "..", "..", ".." },
        { "> ", " ^", "CR" },
    });
    GameState state = rules::initialState(level);
    state.players[0].cell = cell(0, 0, 1);
    state.movables[0].cell = cell(1, 1, 1);

    const GameState stepped = rules::step(level, state);
    CHECK(stepped.players[0].cell == state.players[0].cell);
    CHECK(stepped.movables[0].cell == state.movables[0].cell);
}

void testConveyorChainMovesIntoVacatedCells()
{
    TEST("conveyorChainMovesIntoVacatedCells");
    const Level level = makeLevel({
        { "...", "..." },
        { ">> ", "CRR" },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(0, 0, 1);
    state.movables[1].cell = cell(1, 0, 1);

    const GameState stepped = rules::step(level, state);
    CHECK(stepped.movables[0].cell == cell(1, 0, 1));
    CHECK(stepped.movables[1].cell == cell(2, 0, 1));
}

void testHeadOnSlidesStopWithoutOverlap()
{
    TEST("headOnSlidesStopWithoutOverlap");
    const Level level = makeLevel({
        { "...", "..." },
        { "   ", "CRR" },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(0, 0, 1);
    state.movables[0].sliding = MoveDirection::Right;
    state.movables[1].cell = cell(2, 0, 1);
    state.movables[1].sliding = MoveDirection::Left;

    const GameState stepped = rules::step(level, state);
    CHECK(stepped.movables[0].cell == cell(0, 0, 1));
    CHECK(stepped.movables[1].cell == cell(2, 0, 1));
    CHECK(!stepped.movables[0].sliding);
    CHECK(!stepped.movables[1].sliding);
    CHECK(!rules::hasPendingMotion(level, stepped));
}

void testEveryLinkedPressurePlateMustHaveLiveOccupant()
{
    TEST("everyLinkedPressurePlateMustHaveLiveOccupant");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "....." },
            { "PPC G" },
        },
        .gates = { Level::Gate {
            .cell = cell(4, 0, 1),
            .pressurePlates = { cell(0, 0, 1), cell(1, 0, 1) },
        } },
    }, "multi-plate gate");
    GameState state = rules::initialState(level);
    CHECK(!rules::isGateOpen(level, state, level.gates().front()));

    state.players[0].cell = cell(1, 0, 1);
    state.movables.push_back({
        .id = 99,
        .type = TileType::Rock,
        .cell = cell(0, 0, 1),
    });
    CHECK(rules::isGateOpen(level, state, level.gates().front()));

    state.movables[0].fallen = true;
    CHECK(!rules::isGateOpen(level, state, level.gates().front()));

    state.enemies.push_back({ .id = 100, .cell = cell(0, 0, 1) });
    CHECK(rules::isGateOpen(level, state, level.gates().front()));

    const Level noLinks = Level::loadFromDefinition({
        .layers = {
            { "..." },
            { "C G" },
        },
        .gates = { Level::Gate { .cell = cell(2, 0, 1) } },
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
        const Level level = makeLevel({
            { ".....", ".....", ".....", ".....", "....." },
            mirrorLayer,
        });
        GameState state = rules::initialState(level);
        const GameState original = state;
        const std::optional<GameState> first = rules::activateMirrors(level, state);
        CHECK(first.has_value());
        CHECK(first && first->players[0].cell == test.firstExpected);
        CHECK(state == original);

        state.players[0].cell = test.second;
        const std::optional<GameState> second = rules::activateMirrors(level, state);
        CHECK(second.has_value());
        CHECK(second && second->players[0].cell == test.secondExpected);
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
            const Level level = makeLevel({
                { ".....", ".....", ".....", ".....", "....." },
                mirrorLayer,
            });
            GameState state = rules::initialState(level);
            CHECK(rules::mirrorTileAt(level, state, cell(2, 2, 1)) == plain);
            CHECK(!rules::magicMirrorTileAt(level, state, cell(2, 2, 1)));
            CHECK(!rules::previewMirrorActivation(level, state));
            CHECK(!rules::activateMirrors(level, state));
            CHECK(!rules::activate(level, state));
            const auto invalid = rules::previewInvalidMirrors(level, state);
            CHECK(invalid.entities.empty());
            CHECK(invalid.beamSegments.empty());

            // The other way round.
            state.players[0].cell = test.second;
            for (GameState::Movable& movable : state.movables) {
                if (tileTypeIsCrystal(movable.type)) {
                    movable.cell = test.first;
                }
            }
            CHECK(!rules::previewMirrorActivation(level, state));
            CHECK(!rules::activateMirrors(level, state));
            CHECK(rules::previewInvalidMirrors(level, state).entities.empty());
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
            CHECK(rules::rotateMirrorTile(type, turns) == plainMirrorTileFor(
                rules::rotateMirrorTile(magicMirrorTileFor(type), turns)));
            CHECK(rotateTileType(type, turns) == plainMirrorTileFor(
                rotateTileType(magicMirrorTileFor(type), turns)));
        }
        CHECK(mirrorOrientationQuarterTurns(type) ==
            mirrorOrientationQuarterTurns(magicMirrorTileFor(type)));
        CHECK(tileTypeIsMovableObject(type));
        CHECK(tileTypeOccupiesLevelCell(type));
        CHECK(!tileTypeIsOrganic(type));

        std::string row = "C";
        row += tileTypeToChar(type);
        row += "  #";
        const Level level = Level::loadFromLayers(
            { { "....." }, { row } }, "pushable plain mirror");
        GameState before = rules::initialState(level);
        CHECK(before.movables.size() == 1);
        CHECK(before.movables[0].type == type);
        before.movables[0].quarterTurns = 1;
        const GameState pushed = rules::step(level, before, MoveDirection::Right);
        CHECK(pushed.players[0].cell == cell(1, 0, 1));
        CHECK(pushed.movables[0].cell == cell(2, 0, 1));
        CHECK(rules::mirrorTileAt(level, pushed, cell(2, 0, 1)) ==
            rules::rotateMirrorTile(type, 1));
        CHECK(!rules::magicMirrorTileAt(level, pushed, cell(2, 0, 1)));
        const StateDelta delta = StateDelta::between(before, pushed);
        GameState undone = pushed;
        delta.inverted().applyTo(undone);
        CHECK(undone == before);
    }
    CHECK(rules::rotateMirrorTile(TileType::PlainMirrorSouthWest, 1) ==
        TileType::PlainMirrorNorthWest);
    CHECK(rules::rotateMirrorTile(TileType::PlainMirrorNorthWest, -1) ==
        TileType::PlainMirrorSouthWest);

    // A rotator plate turns a plain mirror as it turns a magic one.
    const Level level = Level::loadFromDefinition({
        .layers = {
            { ".....", ".....", ".....", ".....", "....." },
            { "P C  ", "     ", std::string("  ") +
                tileTypeToChar(TileType::PlainMirrorNorthWest) + "  ",
                "     ", "     " },
        },
        .rotators = { Level::Rotator {
            .cell = cell(2, 2, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
        .plates = { Level::Plate {
            .cell = cell(2, 2, 1),
            .tile = TileType::RotatorClockwise,
        } },
    }, "plain mirror on rotator");
    GameState state = rules::initialState(level);
    state = rules::step(level, state, MoveDirection::Left);
    state = rules::step(level, state, MoveDirection::Left);
    CHECK(rules::mirrorQuarterTurnsAt(state, cell(2, 2, 1)) == 1);
    CHECK(rules::mirrorTileAt(level, state, cell(2, 2, 1)) ==
        TileType::PlainMirrorNorthEast);
}

void testPlainMirrorIsSolidToAMagicMirrorsReflection()
{
    TEST("plainMirrorIsSolidToAMagicMirrorsReflection");
    // The board of the chained reflection: a hero sent east into one magic
    // mirror, down into a second, and on to the far side.
    const std::vector<std::string> ground {
        "................", "................", "................", "................" };
    const Level chained = makeLevel({
        ground,
        { "                ", "C       3       ", "        2       ", "                " },
    });
    CHECK(rules::activateMirrors(chained, rules::initialState(chained)).has_value());

    // With a plain mirror as the second, there is nothing to carry the hero
    // on: it stands where the hero would land, and the activation is void.
    std::string relay = "        2       ";
    relay[8] = tileTypeToChar(TileType::PlainMirrorNorthEast);
    const Level broken = makeLevel({
        ground,
        { "                ", "C       3       ", relay, "                " },
    });
    const GameState state = rules::initialState(broken);
    CHECK(!rules::previewMirrorActivation(broken, state));
    CHECK(!rules::activateMirrors(broken, state));

    // Between a hero and a magic mirror it hides the one from the other,
    // whichever way it faces, and is not itself reflected.
    for (const TileType plain : { TileType::PlainMirrorNorthWest,
             TileType::PlainMirrorNorthEast, TileType::PlainMirrorSouthWest,
             TileType::PlainMirrorSouthEast }) {
        std::string row = "C   3  ";
        row[2] = tileTypeToChar(plain);
        const Level hidden = makeLevel({
            { ".......", ".......", "......." },
            { "       ", row, "       " },
        });
        const GameState before = rules::initialState(hidden);
        CHECK(!rules::previewMirrorActivation(hidden, before));
        CHECK(!rules::activateMirrors(hidden, before));
        CHECK(rules::previewInvalidMirrors(hidden, before).entities.empty());
    }

    // Beyond the reflected cell it changes nothing.
    const Level clear = makeLevel({
        { ".......", ".......", ".......", ".......", ".......", ".......", "......." },
        { "       ", "C   3  ", "       ", "       ", "       ", "       ",
            std::string("    ") + tileTypeToChar(TileType::PlainMirrorNorthWest) + "  " },
    });
    const auto reflected = rules::activateMirrors(clear, rules::initialState(clear));
    CHECK(reflected && reflected->players[0].cell == cell(4, 5, 1));
}

Level makeCrystalMirrorLevel(std::vector<std::vector<std::string>> layers)
{
    for (auto& layer : layers)
        for (auto& row : layer)
            for (char& token : row)
                if (token == 'R') token = tileTypeToChar(TileType::Crystal);
    return makeLevel(layers);
}

void testMirrorsOnlyReflectOrganicMovables()
{
    TEST("mirrorsOnlyReflectOrganicMovables");
    for (const auto& definition : tileTypeDefinitions()) {
        const TileType type = definition.type;
        if (!tileTypeIsMovableObject(type)) {
            continue;
        }
        for (const bool blockedOutput : { false, true }) {
            std::vector<std::vector<std::string>> layers {
                { ".....", ".....", ".....", ".....", "....." },
                { "C    ", "     ", "  3  ", "     ", "     " },
            };
            layers[1][3][2] = tileTypeToChar(type);
            if (blockedOutput) {
                layers[1][2][1] = '#';
            }
            const auto level = makeLevel(layers);
            const auto before = rules::initialState(level);
            const auto preview = rules::previewMirrorActivation(level, before);
            const auto after = rules::activateMirrors(level, before);
            const auto invalid = rules::previewInvalidMirrors(level, before);
            if (tileTypeIsOrganic(type) && !blockedOutput) {
                CHECK(preview && preview->entities.size() == 1);
                CHECK(preview && preview->after.movables[1].cell == cell(1, 2, 1));
                CHECK(preview && after && preview->after == *after);
            } else {
                CHECK(!preview);
                CHECK(!after);
            }
            if (tileTypeIsOrganic(type) && blockedOutput) {
                CHECK(invalid.entities.size() == 1);
                CHECK(!invalid.beamSegments.empty());
            } else {
                CHECK(invalid.entities.empty());
                CHECK(invalid.beamSegments.empty());
            }
            CHECK(rules::invalidMirrorBeamSegments(level, before) == invalid.beamSegments);
        }
    }
}

void testMirrorsReflectEveryHeroCharacter()
{
    TEST("mirrorsReflectEveryHeroCharacter");
    for (const auto character : { CharacterType::Lorekeeper, CharacterType::Rogue,
             CharacterType::Knight, CharacterType::Druid, CharacterType::Witch,
             CharacterType::Bard, CharacterType::Cleric, CharacterType::Ranger,
             CharacterType::CrystalDruid }) {
        std::vector<std::vector<std::string>> layers {
            { ".....", ".....", ".....", ".....", "....." },
            { "     ", "     ", "  3  ", "     ", "     " },
        };
        layers[1][3][2] = tileTypeToChar(character == CharacterType::Lorekeeper
            ? TileType::Player : startTileForCharacter(character));
        const auto level = makeLevel(layers, character);
        const auto before = rules::initialState(level);
        const auto preview = rules::previewMirrorActivation(level, before);
        CHECK(preview && preview->entities.size() == 1);
        CHECK(preview && preview->entities[0].player);
        CHECK(preview && preview->after.players[0].cell == cell(1, 2, 1));
        CHECK(preview && preview->after.players[0].character == character);
        const auto after = rules::activateMirrors(level, before);
        CHECK(preview && after && preview->after == *after);
        CHECK(rules::previewInvalidMirrors(level, before).entities.empty());
        CHECK(rules::invalidMirrorBeamSegments(level, before).empty());
    }
}

void testNonOrganicMovablesStillOccludeMirrorRays()
{
    TEST("nonOrganicMovablesStillOccludeMirrorRays");
    for (const auto& definition : tileTypeDefinitions()) {
        const TileType blocker = definition.type;
        // A magic mirror in the way passes the reflection on. A plain one is
        // as solid to it as a rock.
        if (!tileTypeIsMovableObject(blocker) || tileTypeIsOrganic(blocker) ||
            tileTypeIsMagicMirror(blocker)) {
            continue;
        }
        for (const bool blockOutput : { false, true }) {
            std::vector<std::vector<std::string>> layers {
                { ".....", ".....", ".....", ".....", "....." },
                { "C    ", "     ", "  3  ", "     ", "     " },
            };
            layers[1][4][2] = tileTypeToChar(TileType::Crystal);
            layers[1][blockOutput ? 2 : 3][blockOutput ? 1 : 2] = tileTypeToChar(blocker);
            const auto level = makeLevel(layers);
            const auto before = rules::initialState(level);
            CHECK(!rules::previewMirrorActivation(level, before));
            CHECK(!rules::activateMirrors(level, before));
            CHECK(rules::previewInvalidMirrors(level, before).entities.empty());
            CHECK(rules::invalidMirrorBeamSegments(level, before).empty());
        }
    }
}

void testMirrorReflectsMovablesAndStopsAtNearestEntity()
{
    TEST("mirrorReflectsMovablesAndStopsAtNearestEntity");
    const Level level = makeCrystalMirrorLevel({
        { ".....", ".....", ".....", ".....", "....." },
        { "C    ", "     ", "  3  ", "  R  ", "  I  " },
    });
    const GameState state = rules::initialState(level);
    const std::optional<GameState> after = rules::activateMirrors(level, state);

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
            const Level level = makeCrystalMirrorLevel({
                { ".....", ".....", ".....", ".....", "....." }, units,
            });
            GameState state = rules::initialState(level);
            const auto rock = std::find_if(state.movables.begin(), state.movables.end(),
                [](const auto& movable) { return movable.type == TileType::Crystal; });
            CHECK(rock != state.movables.end());
            if (rock == state.movables.end()) {
                continue;
            }
            const auto rockIndex = static_cast<std::size_t>(rock - state.movables.begin());
            const auto preview = rules::previewMirrorActivation(level, state);
            CHECK(preview && preview->entities.size() == 1);
            CHECK(preview && preview->entities[0].player);
            CHECK(preview && preview->after.players[0].cell == destination);
            CHECK(preview && preview->after.movables[rockIndex].cell == far);
            const auto after = rules::activateMirrors(level, state);
            CHECK(preview && after && preview->after == *after);
            CHECK(rules::invalidMirrorBeamSegments(level, state).empty());

            // Selection depends on distance rather than player priority.
            state.players[0].cell = far;
            rock->cell = near;
            const auto rockPreview = rules::previewMirrorActivation(level, state);
            CHECK(rockPreview && rockPreview->entities.size() == 1);
            CHECK(rockPreview && !rockPreview->entities[0].player);
            CHECK(rockPreview && rockPreview->after.players[0].cell == far);
            CHECK(rockPreview && rockPreview->after.movables[rockIndex].cell == destination);
            CHECK(rules::invalidMirrorBeamSegments(level, state).empty());
        }
    }
}

void testMirrorEquallyCloseUnitsConflict()
{
    TEST("mirrorEquallyCloseUnitsConflict");
    const Level level = makeCrystalMirrorLevel({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "R 3  ", "     ", "  C  " },
    });
    const GameState state = rules::initialState(level);
    const auto preview = rules::previewMirrorActivation(level, state);
    CHECK(!preview);
    CHECK(!rules::activateMirrors(level, state));
    CHECK(!rules::invalidMirrorBeamSegments(level, state).empty());
    const auto invalid = rules::previewInvalidMirrors(level, state);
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
        const Level level = makeLevel(layers);
        const GameState state = rules::initialState(level);
        CHECK(!rules::previewMirrorActivation(level, state));
        CHECK(!rules::activateMirrors(level, state));
        const auto invalid = rules::previewInvalidMirrors(level, state);
        if (&layers == &cases.front()) {
            CHECK(invalid.entities.empty());
            CHECK(invalid.beamSegments.empty());
            continue;
        }
        CHECK(!rules::invalidMirrorBeamSegments(level, state).empty());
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

    const Level clear = makeCrystalMirrorLevel({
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
    const Level level = makeCrystalMirrorLevel({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", " N3  ", "     ", "  C  " },
    });
    GameState state = rules::initialState(level);
    const auto preview = rules::previewMirrorActivation(level, state);
    CHECK(preview && preview->entities.size() == 1);
    CHECK(preview && preview->entities[0].enemy);
    CHECK(preview && preview->after.enemies[0].cell == cell(2, 3, 1));
    CHECK(preview && preview->after.players[0].cell == cell(2, 4, 1));

    for (bool fallen : { false, true }) {
        state.enemies[0].dead = !fallen;
        state.enemies[0].fallen = fallen;
        const auto playerPreview = rules::previewMirrorActivation(level, state);
        CHECK(playerPreview && playerPreview->entities.size() == 1);
        CHECK(playerPreview && playerPreview->entities[0].player);
        CHECK(playerPreview && playerPreview->after.players[0].cell == cell(0, 2, 1));
    }
}

void testMirrorClosestUnitUsesPortalRayDistance()
{
    TEST("mirrorClosestUnitUsesPortalRayDistance");
    const Level level = Level::loadFromDefinition({
        .layers = {
            { ".........", ".........", ".........", ".........", "........." },
            { " C       ", "         ", "         ", " 2o      ", "       q " },
        },
        .portals = {
            { .cell = cell(2, 3, 1), .color = { 1, 0, 0 } },
            { .cell = cell(7, 4, 1), .color = { 1, 0, 0 } },
        },
    }, "closest mirror unit through portal");
    GameState state = rules::initialState(level);
    state.movables.push_back({
        .id = 99, .type = TileType::Crystal, .cell = cell(7, 4, 1),
    });
    const auto preview = rules::previewMirrorActivation(level, state);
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
    const Level level = makeLevel({
        { ".....", ".....", ".....", ".....", "....." },
        { "C    ", "     ", "  3  ", "     ", "  N  " },
    });
    const GameState state = rules::initialState(level);
    const std::optional<rules::MirrorActivationPreview> preview =
        rules::previewMirrorActivation(level, state);

    CHECK(preview.has_value());
    CHECK(preview && preview->after.enemies[0].cell == cell(0, 2, 1));
    CHECK(preview && preview->entities.size() == 1);
    CHECK(preview && preview->entities[0].enemy);
    CHECK(preview && preview->entities[0].enemyIndex == 0);
}

void testMirrorChainsWithoutReusingAMirror()
{
    TEST("mirrorChainsConsumeDistanceAtEachReflector");
    const Level level = makeLevel({
        { "................", "................", "................", "................" },
        { "                ", "C       3       ", "        2       ", "                " },
    });
    const GameState state = rules::initialState(level);
    const auto preview = rules::previewMirrorActivation(level, state);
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
    const auto after = rules::activateMirrors(level, state);
    CHECK(after && after->players[0].cell == cell(15, 2, 1));
    CHECK(preview && after && preview->after == *after);
    if (after) {
        const auto second = rules::previewMirrorActivation(level, *after);
        CHECK(second && second->entities[0].destination == cell(2, 1, 1));
        const auto swapped = rules::activateMirrors(level, *after);
        CHECK(swapped && swapped->players[0].cell == cell(2, 1, 1));
    }

    // A mirror visible from the endpoint, outside the travel path, cannot
    // start a new reflection with a fresh distance budget.
    const Level outsidePath = makeLevel({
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
    CHECK(!rules::activateMirrors(level, blocked));
    const auto invalid = rules::previewInvalidMirrors(level, blocked);
    CHECK(invalid.entities.size() == 1);
    CHECK(!invalid.entities.empty() && invalid.entities[0].destination == cell(15, 2, 1));
}

void testInvalidMirrorOutputRejectsWholeActivation()
{
    TEST("invalidMirrorOutputRejectsWholeActivation");
    const Level level = makeLevel({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", " #3  ", "     ", "  C  " },
    });
    const GameState state = rules::initialState(level);
    CHECK(!rules::activateMirrors(level, state));
    CHECK(state.players[0].cell == cell(2, 4, 1));
}

void testMirrorCanTeleportPlayerIntoWater()
{
    TEST("mirrorCanTeleportPlayerIntoWater");
    const Level level = makeLevel({
        { ".....", ".....", "W....", ".....", "....." },
        { "     ", "     ", "  3  ", "     ", "  C  " },
    });
    const std::optional<GameState> after =
        rules::activateMirrors(level, rules::initialState(level));
    CHECK(after.has_value());
    CHECK(after && after->players[0].cell == cell(0, 2, 1));
    CHECK(after && after->players[0].dead);

    const std::optional<rules::MirrorActivationPreview> preview =
        rules::previewMirrorActivation(level, rules::initialState(level));
    CHECK(preview && preview->entities[0].fallen);
}

void testMirrorNoVisibilityIsNoOp()
{
    TEST("mirrorNoVisibilityIsNoOp");
    const Level level = makeLevel({
        { ".....", ".....", ".....", ".....", "....." },
        { "C    ", "     ", "  3  ", "     ", "     " },
    });
    CHECK(!rules::activateMirrors(level, rules::initialState(level)));
}

void testEquidistantMirrorsDuplicatePlayers()
{
    TEST("equidistantMirrorsDuplicatePlayers");
    const Level level = makeLevel({
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "  C  ", "     ", "  2  " },
    });
    const GameState state = rules::initialState(level);
    const std::optional<rules::MirrorActivationPreview> preview =
        rules::previewMirrorActivation(level, state);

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
    const Level openLevel = makeLevel({
        { ".....", ".....", "....." },
        { "C    ", "     ", "     " },
    });
    GameState state = rules::initialState(openLevel);
    state.players.push_back({ .cell = cell(0, 2, 1) });
    const GameState moved = rules::step(
        openLevel, state, MoveDirection::Right);
    CHECK(moved.players[0].cell == cell(1, 0, 1));
    CHECK(moved.players[1].cell == cell(1, 2, 1));

    const Level mirrorLevel = makeLevel({
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "  C  ", "     ", "  2  " },
    });
    GameState duplicated = rules::initialState(mirrorLevel);
    duplicated.players[0].cell = cell(4, 2, 1);
    duplicated.players.push_back({ .cell = cell(2, 2, 1) });
    const std::optional<GameState> duplicatedAgain =
        rules::activateMirrors(mirrorLevel, duplicated);
    CHECK(duplicatedAgain.has_value());
    CHECK(duplicatedAgain && duplicatedAgain->players.size() == 3);
}

void testMirrorClonesMoveIndependentlyAndMerge()
{
    TEST("mirrorClonesMoveIndependentlyAndMerge");
    const Level level = makeLevel({
        { ".......", ".......", ".......", ".......", "......." },
        { "  3    ", "       ", "  C    ", "       ", "  2  # " },
    });
    const auto initial = rules::initialState(level);
    const auto split = rules::activateMirrors(level, initial);
    CHECK(split && split->players.size() == 2);
    if (!split || split->players.size() != 2) return;
    CHECK(split->players[0].id != split->players[1].id);
    CHECK(split->players[0].controller == split->players[1].controller);
    const auto right = rules::step(level, *split, MoveDirection::Right);
    CHECK(right.players[0].cell == cell(1, 0, 1));
    CHECK(right.players[1].cell == cell(4, 4, 1));
    const auto left = rules::step(level, *split, MoveDirection::Left);
    CHECK(left.players[0].cell == cell(-1, 0, 0));
    CHECK(left.players[0].dead);
    CHECK(left.players[1].cell == cell(3, 4, 1));
    CHECK(!left.players[1].dead);
    const auto merged = rules::previewMirrorActivation(level, *split);
    CHECK(merged && merged->after.players.size() == 1);
    CHECK(merged && merged->after.players[0].cell == cell(2, 2, 1));
    CHECK(merged && merged->after.players[0].id == initial.players[0].id);
    CHECK(merged && merged->after.players[0].controller == initial.players[0].controller);
    CHECK(merged && merged->entities.size() == 2);
    if (merged && merged->entities.size() == 2) {
        CHECK(merged->entities[0].resultPlayerIndex == 0);
        CHECK(merged->entities[1].resultPlayerIndex == 0);
    }
    CHECK(rules::previewInvalidMirrors(level, *split).entities.empty());
    if (merged) {
        const auto splitAgain = rules::activateMirrors(level, merged->after);
        CHECK(splitAgain && splitAgain->players.size() == 2);
    }
    auto unrelated = *split;
    unrelated.players[1].controller = 999;
    CHECK(!rules::activateMirrors(level, unrelated));

    // Compacting the clone vector must retain an unrelated hero's identity.
    auto withBystander = *split;
    withBystander.players.push_back({ .id = 1000, .cell = cell(6, 2, 1),
        .controller = 1000 });
    const auto compacted = rules::previewMirrorActivation(level, withBystander);
    CHECK(compacted && compacted->after.players.size() == 2);
    CHECK(compacted && compacted->after.players[1] == withBystander.players[2]);
}

void testEveryPlayerMustReachAnActiveEnd()
{
    TEST("everyPlayerMustReachAnActiveEnd");
    const Level level = makeLevel({
        { "...." },
        { "CE E" },
    });
    GameState state = rules::initialState(level);
    state.players[0].cell = cell(1, 0, 1);
    state.players.push_back({ .cell = cell(3, 0, 1) });
    CHECK(rules::isAtUnlockedEnd(level, state));

    state.players[0].cell = cell(2, 0, 1);
    CHECK(!rules::isAtUnlockedEnd(level, state));
    state.players[1].cell = cell(3, 0, 1);
    state.players[1].dead = true;
    CHECK(!rules::isAtUnlockedEnd(level, state));
}

void testEveryEndMustHoldAHero()
{
    TEST("everyEndMustHoldAHero");
    const Level level = makeLevel({
        { "....." },
        { "E C E" },
    });
    GameState state = rules::initialState(level);
    state.players[0].cell = cell(0, 0, 1);
    CHECK(!rules::isAtUnlockedEnd(level, state));
    state.players.push_back({ .cell = cell(4, 0, 1) });
    CHECK(rules::isAtUnlockedEnd(level, state));
    // A block on an End does not count as holding it.
    const Level blocked = makeLevel({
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
    const Level level = makeLevel({
        { "...." },
        { "C N " },
    });
    const GameState state = rules::initialState(level);
    CHECK(state.enemies.size() == 1);
    CHECK(state.enemies[0].cell == cell(2, 0, 1));
    CHECK(level.authoredTileAt(2, 0, 1) == TileType::Air);

    const GameState attacked = rules::step(
        level, state, MoveDirection::Right);
    CHECK(attacked.players[0].cell == cell(1, 0, 1));
    CHECK(attacked.players[0].dead);
    CHECK(!attacked.players[0].drowned);
}

void testEnemyDoesNotAttackDiagonallyAndCanBePushed()
{
    TEST("enemyDoesNotAttackDiagonallyAndCanBePushed");
    const Level diagonal = makeLevel({
        { "...", "...", "..." },
        { " N ", "C  ", "   " },
    });
    const GameState diagonalState = rules::step(
        diagonal, rules::initialState(diagonal), MoveDirection::Down);
    CHECK(diagonalState.players[0].cell == cell(0, 2, 1));
    CHECK(!diagonalState.players[0].dead);

    const Level pushable = makeLevel({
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
    const Level level = makeLevel({
        { "....." },
        { "CRN  " },
    });
    const GameState pushed = rules::step(
        level, rules::initialState(level), MoveDirection::Right);
    CHECK(pushed.players[0].cell == cell(1, 0, 1));
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    CHECK(pushed.enemies[0].cell == cell(3, 0, 1));
    CHECK(!pushed.enemies[0].fallen);
    CHECK(!pushed.players[0].dead);
}

void testTurretsSpawnWithCardinalFacingAndCanBePushed()
{
    TEST("turretsSpawnWithCardinalFacingAndCanBePushed");
    const Level directions = makeLevel({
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

    const Level pushable = makeLevel({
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
    const Level level = makeLevel({
        { "...." },
        { "e  C" },
    });
    const GameState initial = rules::initialState(level);

    // Occupancy alone does not trigger a shot.
    CHECK(rules::step(level, initial) == initial);

    const rules::StepResult result = rules::stepWithEvents(
        level, initial, MoveDirection::Left);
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
    const Level rockLevel = makeLevel({
        { "....." },
        { "e R C" },
    });
    const rules::StepResult behindRockResult = rules::stepWithEvents(
        rockLevel,
        rules::initialState(rockLevel),
        MoveDirection::Left);
    const GameState& behindRock = behindRockResult.state;
    CHECK(behindRock.players[0].cell == cell(3, 0, 1));
    CHECK(!behindRock.players[0].dead);
    CHECK(behindRockResult.turretShots.empty());

    const Level wallLevel = makeLevel({
        { "....." },
        { "e # C" },
    });
    const GameState behindWall = rules::step(
        wallLevel,
        rules::initialState(wallLevel),
        MoveDirection::Left);
    CHECK(behindWall.players[0].cell == cell(3, 0, 1));
    CHECK(!behindWall.players[0].dead);
}

void testTurretKillsAnEnemyMovedIntoLineOfSight()
{
    TEST("turretKillsAnEnemyMovedIntoLineOfSight");
    const Level level = makeLevel({
        { ".....", ".....", ".....", "....." },
        { "     ", " CRN ", "     ", "    n" },
    });
    const GameState shot = rules::step(
        level,
        rules::initialState(level),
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
    const Level level = makeLevel({
        { ".....", ".....", "....." },
        { "e    ", "  n  ", "  C  " },
    });
    const GameState initial = rules::initialState(level);
    const rules::StepResult result = rules::stepWithEvents(
        level, initial, MoveDirection::Up);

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
        level, result.state, MoveDirection::Up);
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
        const auto level = makeLevel(layers);
        auto before = rules::initialState(level);
        auto& target = before.movables[1];
        target.sliding = MoveDirection::Up;
        const auto result = rules::scopedStepWithEvents(level, before, std::nullopt,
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
        const auto level = makeLevel(layers);
        const auto before = rules::initialState(level);
        const auto result = rules::stepWithEvents(level, before, MoveDirection::Left);
        CHECK(result.state.players[0].cell == cell(4, 1, 1));
        CHECK(!result.state.players[0].dead);
        CHECK(!result.state.movables[1].dead);
        CHECK(result.turretShots.empty());
    }
}

void testTurretsShootBothCrystalItemsWhenTheyEnterTheSightline()
{
    TEST("turretsShootBothCrystalItemsWhenTheyEnterTheSightline");
    for (const TileType type : { TileType::Crystal, TileType::SkippingCrystal }) {
        std::vector<std::vector<std::string>> layers {
            { "......", "......", "......", "......" },
            { "      ", "e     ", "      ", "C     " },
        };
        layers[1][2][2] = tileTypeToChar(type);
        const auto level = makeLevel(layers);
        auto before = rules::initialState(level);
        before.movables[1].sliding = MoveDirection::Up;
        const auto result = rules::scopedStepWithEvents(level, before, std::nullopt,
            {}, { .actors = { before.movables[1].id } });
        CHECK(result.state.movables[1].cell == cell(2, 1, 1));
        CHECK(result.state.movables[1].dead);
        CHECK(!result.state.movables[0].dead);
        CHECK(result.turretShots.size() == 1);
        if (!result.turretShots.empty()) {
            CHECK(result.turretShots[0].target.kind == EntityKind::Movable);
            CHECK(result.turretShots[0].target.id == before.movables[1].id);
            CHECK(result.turretShots[0].targetCell == cell(2, 1, 1));
        }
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
            const Level level = Level::loadFromDefinition({
                .layers = { { ".....", ".....", "....." },
                            { target == 'C' ? "     " : "C    ",
                              std::string(conveyor ? "e v " : "e I ") + target,
                              "     " } },
            }, "exposed turret targets");
            GameState state = rules::initialState(level);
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
                level, state, std::nullopt, {}, scope);
            CHECK(result.state.movables[iceIndex].cell == cell(2, 2, 1));
            CHECK(result.turretShots.size() == 1);
            if (target == 'C') {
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
                level, state, std::nullopt, {}, scope);
            CHECK(blocked.turretShots.empty());
        }
    }

    const Level unrelated = makeLevel({
        { ".....", "....." }, { " I   ", "e   C" },
    });
    GameState state = rules::initialState(unrelated);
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
    const Level gate = Level::loadFromDefinition({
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

    TEST("emptyElevatorUncoversStationaryTurretTarget");
    const Level elevator = Level::loadFromDefinition({
        .layers = { { ".....", "....." },
                    { "RP   ", "e = C" },
                    { "     ", "     " },
                    { "     ", "     " } },
        .elevators = { { .cell = { 2, 1, 1 },
                         .pressurePlates = { { 1, 0, 1 } },
                         .levels = { 1, 3 } } },
    }, "empty elevator turret reaction");
    state = rules::initialState(elevator);
    state.movables[0].sliding = MoveDirection::Right;
    const auto lifted = rules::scopedStepWithEvents(
        elevator, state, std::nullopt, {},
        rules::StepScope { .actors = { state.movables[0].id } });
    CHECK(lifted.state.elevators[0].cell == cell(2, 1, 3));
    CHECK(lifted.state.players[0].dead);
    CHECK(lifted.turretShots.size() == 1);
}

void testTurretDeathsCanOpenAnotherTurretsSightline()
{
    TEST("turretDeathsCanOpenAnotherTurretsSightline");
    const Level level = makeLevel({
        { ".....", ".....", ".....", "....." },
        { "     ", "e N C", "  I  ", "  n  " },
    });
    GameState state = rules::initialState(level);
    state.movables[1].sliding = MoveDirection::Right;
    const auto result = rules::scopedStepWithEvents(
        level, state, std::nullopt, {},
        rules::StepScope { .actors = { state.movables[1].id } });
    CHECK(result.state.enemies[0].dead);
    CHECK(result.state.players[0].dead);
    CHECK(result.turretShots.size() == 2);
}

void testPortalIceFallExposesStationaryHero()
{
    TEST("portalIceFallExposesStationaryHero");
    const Level level = Level::loadFromDefinition({
        .layers = { { ".......", ".......", ".......", ".......", "......." },
                    { ".......", ".......", ". .....", ".......", "......." },
                    { " O     ", "       ", "   CI o", "       ", " n     " } },
        .portals = { { .cell = { 1, 0, 2 }, .color = { 1, 1, 0 } },
                     { .cell = { 6, 2, 2 }, .color = { 1, 1, 0 } } },
    }, "portal ice fall");
    GameState state = rules::initialState(level);
    state = rules::step(level, state, MoveDirection::Right);
    CHECK(state.players[0].cell == cell(4, 2, 2));
    CHECK(!state.players[0].dead);
    for (int step = 0; step < 3; ++step) {
        state = rules::scopedStep(
            level, state, std::nullopt, {},
            rules::StepScope { .actors = { state.movables[0].id } });
        CHECK(!state.players[0].dead);
    }
    const auto result = rules::scopedStepWithEvents(
        level, state, std::nullopt, {},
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
    const Level level = makeLevel({
        { ".....", "....." },
        { "e   w", "  C  " },
    });
    const GameState initial = rules::initialState(level);
    const std::vector<EntityId> participants =
        rules::mutuallyFacingTurrets(level, initial);
    CHECK(participants.size() == 2);
    CHECK(rules::hasPendingMotion(level, initial));

    const rules::StepResult result = rules::scopedStepWithEvents(
        level,
        initial,
        std::nullopt,
        {},
        rules::StepScope { .actors = participants });
    CHECK(result.state.movables[0].dead);
    CHECK(result.state.movables[1].dead);
    CHECK(result.turretShots.size() == 2);
    CHECK(!rules::hasPendingMotion(level, result.state));

    const Level blocked = makeLevel({
        { ".....", "....." },
        { "e R w", "  C  " },
    });
    CHECK(rules::mutuallyFacingTurrets(
              blocked, rules::initialState(blocked)).empty());
}

// A scope names the entities an action is allowed to move. These pin the two
// halves of that: in-scope entities behave exactly as they always did, and
// out-of-scope entities keep every passive role while never being written.

void testEmptyScopeIsTheWholeWorldStep()
{
    TEST("emptyScopeIsTheWholeWorldStep");
    const Level level = makeLevel({
        { "....." },
        { "C> R " },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(1, 0, 1);

    // Every save in existence is validated by replaying it through the
    // whole-world form, so this equivalence is not a nicety.
    CHECK(rules::scopedStep(
              level, state, MoveDirection::Right, {}, rules::StepScope {}) ==
        rules::step(level, state, MoveDirection::Right));
}

void testScopeLeavesAmbientMotionAlone()
{
    TEST("scopeLeavesAmbientMotionAlone");
    // The rock rides a belt on the row below, well clear of the player, so
    // nothing here is a push.
    const Level level = makeLevel({
        { ".....", "....." },
        { "C   R", " >   " },
    });
    GameState state = rules::initialState(level);
    state.movables[0].cell = cell(1, 1, 1); // onto the belt
    CHECK(rules::hasPendingMotion(level, state));

    // Only the player acts. The belt is running under the rock, but this
    // action is not the one carrying it, so the rock must be untouched - that
    // is what stops a player's plan from re-planning a ride already in flight.
    const rules::StepScope playerOnly { .actors = { state.players[0].id } };
    const GameState after = rules::scopedStep(
        level, state, MoveDirection::Right, {}, playerOnly);

    CHECK(after.players[0].cell == cell(1, 0, 1));
    CHECK(after.movables[0] == state.movables[0]);

    // The whole-world step is what carries it, and still does.
    const GameState whole = rules::step(level, state, MoveDirection::Right);
    CHECK(whole.movables[0].cell == cell(2, 1, 1));
}

void testOutOfScopeEntitiesStillBlock()
{
    TEST("outOfScopeEntitiesStillBlock");
    const Level level = makeLevel({
        { "...." },
        { "CR# " },
    });
    GameState state = rules::initialState(level);

    // Scenery, not absence: the rock cannot be pushed into the wall, so the
    // player does not move either.
    const rules::StepScope playerOnly { .actors = { state.players[0].id } };
    const GameState after = rules::scopedStep(
        level, state, MoveDirection::Right, {}, playerOnly);

    CHECK(after == state);
}

void testPushingBringsTheMovableIntoTheClosure()
{
    TEST("pushingBringsTheMovableIntoTheClosure");
    const Level level = makeLevel({
        { "....." },
        { "CI  #" },
    });
    GameState state = rules::initialState(level);

    // The ice was never named, but pushing it is what makes it part of this
    // action - including the momentum it leaves the step carrying.
    const rules::StepScope playerOnly { .actors = { state.players[0].id } };
    const GameState after = rules::scopedStep(
        level, state, MoveDirection::Right, {}, playerOnly);

    CHECK(after.players[0].cell == cell(1, 0, 1));
    CHECK(after.movables[0].cell == cell(2, 0, 1));
    CHECK(after.movables[0].sliding == MoveDirection::Right);
}

void testScopedSlideDoesNotMoveThePlayer()
{
    TEST("scopedSlideDoesNotMoveThePlayer");
    const Level level = makeLevel({
        { "....." },
        { "CI  #" },
    });
    GameState state = rules::step(level, rules::initialState(level),
        MoveDirection::Right);

    // The slide continues on its own. Input is present but the player is not
    // in scope, so it is not this action's to spend - the responsiveness the
    // whole design is for depends on these being separable.
    const rules::StepScope iceOnly { .actors = { state.movables[0].id } };
    const GameState after = rules::scopedStep(
        level, state, MoveDirection::Right, {}, iceOnly);

    CHECK(after.movables[0].cell == cell(3, 0, 1));
    CHECK(after.players[0] == state.players[0]);
}

void testScopedActionDoesNotKillABystander()
{
    TEST("scopedActionDoesNotKillABystander");
    const Level level = makeLevel({
        { "......" },
        { "C   N " },
    });
    GameState state = rules::initialState(level);
    GameState::Player bystander;
    bystander.id = 99;
    bystander.cell = cell(3, 0, 1); // already standing next to the enemy
    state.players.push_back(bystander);

    // Adjacency is a standing fact about the board, so an unscoped sweep would
    // have any action anywhere kill this player for where they already were.
    const rules::StepScope firstOnly { .actors = { state.players[0].id } };
    const GameState scoped = rules::scopedStep(
        level, state, MoveDirection::Right, {}, firstOnly);
    CHECK(scoped.players[0].cell == cell(1, 0, 1));
    CHECK(!scoped.players[1].dead);

    // The whole-world step still resolves attacks over everyone, unchanged.
    const GameState whole = rules::step(level, state, MoveDirection::Right);
    CHECK(whole.players[1].dead);
}

void testShovingAnEnemyPullsItsVictimIntoTheClosure()
{
    TEST("shovingAnEnemyPullsItsVictimIntoTheClosure");
    const Level level = makeLevel({
        { "......" },
        { "CRN   " },
    });
    GameState state = rules::initialState(level);
    GameState::Player victim;
    victim.id = 99;
    victim.cell = cell(4, 0, 1); // two cells away, so safe until the shove
    state.players.push_back(victim);

    // Seeded with one player, the action ends up writing three entities: it
    // pushed the rock, the rock shoved the enemy, and the enemy killed someone
    // who was never named. That growth is the causal closure.
    const rules::StepScope firstOnly { .actors = { state.players[0].id } };
    const GameState after = rules::scopedStep(
        level, state, MoveDirection::Right, {}, firstOnly);

    CHECK(after.movables[0].cell == cell(2, 0, 1));
    CHECK(after.enemies[0].cell == cell(3, 0, 1));
    CHECK(after.players[1].dead);
}

Level::Definition edgePortalDefinition(
    TileType entrance = TileType::PortalEast,
    TileType exit = TileType::PortalSouth)
{
    Level::Definition definition;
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
            const Level level = Level::loadFromDefinition(
                edgePortalDefinition(types[entry], types[exit]),
                "oriented portals");
            auto state = rules::initialState(level);
            state.players[0].cell = { 2, 2, 1 };
            CHECK(rules::step(level, state) == state);
            const auto crossed =
                rules::stepWithEvents(level, state, directions[entry]);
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
            CHECK(rules::step(level, crossed.state) == crossed.state);
            const auto sideways =
                rules::step(level, state, directions[(entry + 1) % 4]);
            CHECK(
                sideways.players[0].cell ==
                rules::movementTarget(
                    state.players[0].cell, directions[(entry + 1) % 4]));
            state.players[0].cell =
                rules::movementTarget({ 2, 2, 1 }, directions[entry]);
            const auto fromBack = rules::stepWithEvents(
                level, state, directions[(entry + 2) % 4]);
            CHECK(fromBack.state.players[0].cell == cell(2, 2, 1));
            CHECK(fromBack.portalTransits.empty());
            state.players[0].cell = { 2, 2, 1 };
            state.players[0].sliding = directions[entry];
            auto sliding = rules::step(level, state);
            CHECK(sliding.players[0].cell == cell(5, 5, 4));
            CHECK(sliding.players[0].sliding == outgoing);
            const auto fast =
                rules::step(level, state, std::nullopt, { .slide = 3 });
            CHECK(
                fast.players[0].cell ==
                rules::movementTarget({ 5, 5, 4 }, outgoing));
            CHECK(!fast.players[0].sliding);
            const auto walking = rules::step(level, rules::initialState(level));
            CHECK(walking.players[0].cell == cell(0, 0, 1));
            state.players[0].sliding.reset();
            const auto fastWalk = rules::step(
                level, state, directions[entry], { .playerMove = 3 });
            CHECK(
                fastWalk.players[0].cell ==
                rules::movementTarget(
                    rules::movementTarget({ 5, 5, 4 }, outgoing), outgoing));
            state.movables.push_back(
                { .type = TileType::Rock, .cell = { 5, 5, 4 } });
            CHECK(rules::step(level, state, directions[entry]) == state);
            auto rayState = rules::initialState(level);
            rayState.movables.push_back(
                { .type = TileType::TurretNorth,
                  .cell = { 2, 2, 1 },
                  .quarterTurns = static_cast<uint8_t>(entry) });
            rayState.players[0].cell = rules::movementTarget(
                rules::movementTarget({ 5, 5, 4 }, outgoing), outgoing);
            CHECK(
                rules::step(level, rayState, directions[exit]).players[0].dead);
        }
    }

    TEST("pushedIceAndTurretsRotateThroughPortalEdges");
    const auto definition = edgePortalDefinition();
    const Level level = Level::loadFromDefinition(definition, "push portals");
    for (const TileType type :
         { TileType::Rock, TileType::Ice, TileType::TurretEast }) {
        auto state = rules::initialState(level);
        state.players[0].cell = { 1, 2, 1 };
        state.movables.push_back({ .type = type, .cell = { 2, 2, 1 } });
        const auto pushed =
            rules::stepWithEvents(level, state, MoveDirection::Right);
        CHECK(pushed.state.players[0].cell == cell(2, 2, 1));
        CHECK(pushed.state.movables[0].cell == cell(5, 5, 4));
        CHECK(pushed.portalTransits.size() == 1);
        if (type == TileType::Ice) {
            CHECK(pushed.state.movables[0].sliding == MoveDirection::Up);
            CHECK(
                rules::step(level, pushed.state).movables[0].cell ==
                cell(5, 4, 4));
        }
        if (type == TileType::TurretEast) {
            CHECK(
                rules::turretDirection(pushed.state.movables[0]) ==
                MoveDirection::Up);
        }
        state.movables.push_back(
            { .type = TileType::Rock, .cell = { 5, 5, 4 } });
        CHECK(rules::step(level, state, MoveDirection::Right) == state);
    }

    TEST("conveyorMomentumReachesAndCrossesTheEdge");
    auto beltDefinition = definition;
    beltDefinition.layers[1][2][1] = '>';
    const Level belt =
        Level::loadFromDefinition(beltDefinition, "belt portals");
    auto rider = rules::initialState(belt);
    rider.players[0].cell = { 1, 2, 1 };
    rider = rules::step(belt, rider);
    CHECK(rider.players[0].cell == cell(2, 2, 1));
    CHECK(rider.players[0].sliding == MoveDirection::Right);
    rider = rules::step(belt, rider);
    CHECK(rider.players[0].cell == cell(5, 5, 4));
    CHECK(rider.players[0].sliding == MoveDirection::Up);

    TEST("knightChainStopsAtPortalAndDruidFollowerEntersVacatedTile");
    auto knight = rules::initialState(level);
    knight.players[0].cell = { 0, 2, 1 };
    knight.players[0].character = CharacterType::Knight;
    knight.movables.push_back({ .cell = { 1, 2, 1 } });
    knight.movables.push_back({ .cell = { 2, 2, 1 } });
    knight.movables.push_back({ .cell = { 3, 2, 1 } });
    const auto chain = rules::step(level, knight, MoveDirection::Right);
    CHECK(chain.players[0].cell == cell(1, 2, 1));
    CHECK(chain.movables[0].cell == cell(2, 2, 1));
    CHECK(chain.movables[1].cell == cell(5, 5, 4));
    CHECK(chain.movables[2].cell == cell(3, 2, 1));
    auto druid = rules::initialState(level);
    druid.players[0].cell = { 2, 2, 1 };
    druid.players[0].character = CharacterType::Druid;
    druid.movables.push_back({ .cell = { 1, 2, 1 } });
    const auto pulled = rules::step(level, druid, MoveDirection::Right);
    CHECK(pulled.players[0].cell == cell(5, 5, 4));
    CHECK(pulled.movables[0].cell == cell(2, 2, 1));
    auto enemy = rules::initialState(level);
    enemy.players[0].cell = { 1, 2, 1 };
    enemy.enemies.push_back({ .cell = { 2, 2, 1 } });
    CHECK(
        rules::step(level, enemy, MoveDirection::Right).enemies[0].cell ==
        cell(5, 5, 4));

    TEST("turretSightlinesTurnAtFrontEdgesAndRespectOccupants");
    auto exposed = rules::initialState(level);
    exposed.movables.push_back(
        { .type = TileType::TurretEast, .cell = { 0, 2, 1 } });
    exposed.players[0].cell = { 5, 3, 4 };
    const auto shot =
        rules::stepWithEvents(level, exposed, MoveDirection::Down);
    CHECK(shot.state.players[0].dead);
    CHECK(shot.turretShots.size() == 1);
    if (!shot.turretShots.empty()) {
        CHECK(shot.turretShots[0].beamSegments.size() == 2);
        CHECK(shot.turretShots[0].beamSegments[0].toEdge == GridPosition({ 1, 0 }));
        CHECK(shot.turretShots[0].beamSegments[1].fromEdge == GridPosition({ 0, 1 }));
    }
    exposed.movables.push_back({ .cell = { 2, 2, 1 } });
    CHECK(!rules::step(level, exposed, MoveDirection::Down).players[0].dead);
    exposed.movables.back().cell = { 5, 5, 4 };
    CHECK(!rules::step(level, exposed, MoveDirection::Down).players[0].dead);
    exposed.movables.pop_back();
    exposed.movables[0].cell = { 3, 2, 1 };
    exposed.movables[0].type = TileType::TurretWest;
    CHECK(!rules::step(level, exposed, MoveDirection::Down).players[0].dead);
    exposed.players[0].cell = { 1, 1, 1 };
    CHECK(rules::step(level, exposed, MoveDirection::Down).players[0].dead);

    TEST("witchSightlinesTurnThroughFrontEdges");
    auto witch = rules::initialState(level);
    witch.players[0].cell = { 1, 2, 1 };
    witch.players[0].character = CharacterType::Witch;
    witch.movables.push_back({ .cell = { 5, 3, 4 } });
    const auto swapped = rules::step(level, witch, MoveDirection::Right);
    CHECK(swapped.players[0].cell == cell(5, 3, 4));
    CHECK(swapped.movables[0].cell == cell(1, 2, 1));

    TEST("inactiveColorGroupsHaveOrdinaryEdges");
    auto unpaired = definition;
    unpaired.portals[1].scope = 1;
    const Level inactive =
        Level::loadFromDefinition(unpaired, "unpaired portal");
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
    const Level ambiguous =
        Level::loadFromDefinition(unpaired, "ambiguous portal");
    CHECK(!ambiguous.portalExit({ 2, 2, 1 }));

    TEST("mirrorOutputCrossesPortalEdges");
    const Level reflected = Level::loadFromDefinition(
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
    const Level cycle = Level::loadFromDefinition(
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
        const Level level = Level::loadFromDefinition({
            .layers = { { "..." }, { row } },
            .lockPlates = { Level::LockPlate {
                .cell = cell(1, 0, 1), .startEnabled = true } },
            .plates = { { .cell = cell(1, 0, 1), .tile = TileType::LockPlate } },
        }, "locked unit");
        GameState state = rules::initialState(level);
        if (!state.movables.empty()) {
            state.movables[0].sliding = MoveDirection::Right;
        } else {
            state.enemies[0].sliding = MoveDirection::Right;
        }
        CHECK(!rules::hasPendingMotion(level, state));
        const auto after = rules::step(level, state, MoveDirection::Right);
        if (!state.movables.empty()) {
            CHECK(after.movables[0].cell == cell(1, 0, 1));
        } else {
            CHECK(after.enemies[0].cell == cell(1, 0, 1));
        }
        CHECK(after.players[0].cell == cell(0, 0, 1));
    }
    for (const CharacterType character : { CharacterType::Rogue, CharacterType::Knight,
            CharacterType::Druid, CharacterType::Witch, CharacterType::Bard }) {
        const Level level = Level::loadFromDefinition({
            .layers = { { "...." }, { " CR " } },
            .lockPlates = { Level::LockPlate {
                .cell = cell(1, 0, 1), .startEnabled = true } },
            .plates = { { .cell = cell(1, 0, 1), .tile = TileType::LockPlate } },
            .character = character,
        }, "locked hero");
        const auto state = rules::initialState(level);
        CHECK(rules::step(level, state, MoveDirection::Right).players[0].cell ==
            cell(1, 0, 1));
    }
    // Start state is inverted only while ALL linked plates have live occupants.
    for (bool startEnabled : { false, true }) {
        const Level level = Level::loadFromDefinition({
            .layers = { { "......" }, { "CPPR  " } },
            .lockPlates = { Level::LockPlate {
                .cell = cell(3, 0, 1),
                .pressurePlates = { cell(1, 0, 1), cell(2, 0, 1) },
                .startEnabled = startEnabled } },
            .plates = { { .cell = cell(3, 0, 1), .tile = TileType::LockPlate } },
        }, "linked lock");
        auto state = rules::initialState(level);
        CHECK(rules::isUnitLocked(level, state, cell(3, 0, 1)) == startEnabled);
        state.players[0].cell = cell(2, 0, 1);
        CHECK(rules::isUnitLocked(level, state, cell(3, 0, 1)) == startEnabled);
        state.players.push_back({ .id = 99, .cell = cell(1, 0, 1) });
        CHECK(rules::isUnitLocked(level, state, cell(3, 0, 1)) != startEnabled);
        state.movables[0].sliding = MoveDirection::Right;
        const auto after = rules::step(level, state, std::nullopt);
        CHECK(after.movables[0].cell == (startEnabled ? cell(4, 0, 1) : cell(3, 0, 1)));
        state.players.back().dead = true;
        CHECK(rules::isUnitLocked(level, state, cell(3, 0, 1)) == startEnabled);
    }
    // A linked follower stays locked without cancelling the leader's push.
    const Level linked = Level::loadFromDefinition({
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
        auto layers = Level::LayerRows { { ".....", ".....", ".....", "....." },
            { "     ", " C   ", "  2  ", "     " } };
        layers[1][1][1] = occupant;
        if (occupant != 'C') { layers[1][3][4] = 'C'; }
        const Level mirror = Level::loadFromDefinition({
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
    const Level entry = Level::loadFromDefinition({
        .layers = { { "....." }, { "CJ   " } },
        .lockPlates = { Level::LockPlate { .cell = cell(1, 0, 1), .startEnabled = true } },
    }, "entry lock");
    const auto entered = rules::step(entry, rules::initialState(entry), MoveDirection::Right,
        { .playerMove = 3 });
    CHECK(entered.players[0].cell == cell(1, 0, 1));
    CHECK(rules::step(entry, entered, MoveDirection::Left).players[0].cell == cell(1, 0, 1));
    // Knight chains stay atomic, and a druid may walk without pulling a locked follower.
    for (const CharacterType character : { CharacterType::Knight, CharacterType::Druid,
            CharacterType::Witch }) {
        const Level level = Level::loadFromDefinition({
            .layers = { { "......" }, { character == CharacterType::Druid ? " RC   " : " CRR  " } },
            .lockPlates = { Level::LockPlate {
                .cell = cell(character == CharacterType::Druid ? 1 : 3, 0, 1),
                .startEnabled = true } },
            .plates = { { .cell = cell(character == CharacterType::Druid ? 1 : 3, 0, 1),
                .tile = TileType::LockPlate } },
            .character = character,
        }, "forced lock");
        auto state = rules::initialState(level);
        if (character == CharacterType::Witch) { state.movables[0].cell = cell(3, 0, 1); state.movables.pop_back(); }
        const auto after = rules::step(level, state, MoveDirection::Right);
        CHECK(after.movables == state.movables);
        CHECK(after.players[0].cell == (character == CharacterType::Druid ? cell(3, 0, 1) : cell(1, 0, 1)));
    }
}

void testWaterStreamTileDefinitions()
{
    TEST("waterStreamTileDefinitions");
    CHECK(tileTypeIsMovableObject(TileType::LilyPad));
    CHECK(tileTypeOccupiesLevelCell(TileType::LilyPad));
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
        CHECK(waterStreamOrientationQuarterTurns(stream) == i);
        CHECK(rules::waterStreamDirectionForTile(stream) == directions[i]);
        CHECK(rotateTileType(stream, 1) == streams[(i + 1) % streams.size()]);
        CHECK(rotateTileType(stream, -1) == streams[(i + 3) % streams.size()]);
    }
    CHECK(!rules::waterStreamDirectionForTile(TileType::Water));
}

void testLilyPadFloatsAndCarriesStackOnStreams()
{
    TEST("lilyPadFloatsAndCarriesStackOnStreams");
    const Level level = makeLevel({ { ".\"\"WW." }, { " $    " },
        { " R    " }, { " C    " } });
    const auto initial = rules::initialState(level);
    CHECK(initial.movables[0].type == TileType::LilyPad);
    CHECK(level.tileAt(1, 0, 1) == TileType::Air);
    CHECK(rules::conveyorDirectionAt(level, cell(1, 0, 1)) == MoveDirection::Right);
    CHECK(!rules::conveyorDirectionAt(level, cell(1, 0, 2)));
    CHECK(rules::hasPendingMotion(level, initial));
    auto after = rules::scopedStep(level, initial, std::nullopt, {},
        { .actors = { initial.movables[0].id } });
    CHECK(after.movables[0].cell == cell(2, 0, 1));
    CHECK(!after.movables[0].fallen);
    CHECK(after.movables[1].cell == cell(2, 0, 2));
    CHECK(after.players[0].cell == cell(2, 0, 3));
    CHECK(!after.players[0].dead);
    auto restored = after;
    StateDelta::between(initial, after).inverted().applyTo(restored);
    CHECK(restored == initial);
    after = rules::step(level, after);
    CHECK(after.movables[0].cell == cell(3, 0, 1));
    CHECK(!after.movables[0].fallen);
    CHECK(after.players[0].cell == cell(3, 0, 3));
    CHECK(!rules::hasPendingMotion(level, after));
    CHECK(rules::step(level, after) == after);
}

void testWaterStreamsCarryInAllDirectionsAndRespectRate()
{
    TEST("waterStreamsCarryInAllDirectionsAndRespectRate");
    for (const TileType stream : { TileType::StreamUp, TileType::StreamRight,
            TileType::StreamDown, TileType::StreamLeft }) {
        std::vector<std::string> water(5, std::string(5, tileTypeToChar(stream)));
        water[0][0] = '.';
        const Level level = makeLevel({ water,
            { "C    ", "     ", "  $  ", "     ", "     " },
            { "     ", "     ", "  C  ", "     ", "     " } });
        const auto before = rules::initialState(level);
        const auto direction = *rules::waterStreamDirectionForTile(stream);
        const auto after = rules::scopedStep(level, before, std::nullopt, {},
            { .actors = { before.movables[0].id } });
        const auto target = rules::movementTarget(cell(2, 2, 1), direction);
        CHECK(after.movables[0].cell == target);
        CHECK(!after.movables[0].fallen);
        CHECK(after.players[1].cell == cell(target.x, target.y, 2));
        CHECK(!after.players[1].dead);
        CHECK(rules::scopedStep(level, before, std::nullopt, { .conveyor = 0 },
            { .actors = { before.movables[0].id } }) == before);
        const auto fast = rules::scopedStep(level, before, std::nullopt, { .conveyor = 2 },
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
        const Level level = makeLevel({ water,
            { "     ", " $   ", "     ", "     ", "     " },
            { "     ", " R   ", "     ", "     ", "     " },
            { "     ", " C   ", "     ", "     ", "     " } });
        std::array route { cell(1, 1, 1), cell(2, 1, 1), cell(3, 1, 1), cell(3, 2, 1),
            cell(3, 3, 1), cell(2, 3, 1), cell(1, 3, 1), cell(1, 2, 1) };
        if (!clockwise) std::reverse(route.begin() + 1, route.end());
        const auto initial = rules::initialState(level);
        auto state = initial;
        for (std::size_t step = 1; step <= route.size(); ++step) {
            const auto after = rules::step(level, state);
            const auto target = route[step % route.size()];
            CHECK(after.movables[0].cell == target);
            CHECK(after.movables[1].cell == cell(target.x, target.y, 2));
            CHECK(after.players[0].cell == cell(target.x, target.y, 3));
            CHECK(!after.movables[0].fallen);
            CHECK(!after.movables[1].fallen);
            CHECK(!after.players[0].dead);
            auto restored = after;
            StateDelta::between(state, after).inverted().applyTo(restored);
            CHECK(restored == state);
            state = after;
        }
        CHECK(state == initial);
        CHECK(rules::step(level, initial, std::nullopt, { .conveyor = 3 }).movables[0].cell ==
            route[3]);
    }
}

void testLilyPadCanBePushedOntoWaterWithRiders()
{
    TEST("lilyPadCanBePushedOntoWaterWithRiders");
    const Level level = makeLevel({ { "..WWW" }, { "C$   " }, { " C   " } });
    const auto before = rules::initialState(level);
    const auto after = rules::scopedStep(level, before, MoveDirection::Right, {},
        { .actors = { before.players[0].id } });
    CHECK(after.players[0].cell == cell(1, 0, 1));
    CHECK(after.movables[0].cell == cell(2, 0, 1));
    CHECK(!after.movables[0].fallen);
    CHECK(after.players[1].cell == cell(2, 0, 2));
    CHECK(!after.players[1].dead);

    // A hero can step down onto a floating pad and remains above its support.
    const Level board = makeLevel({ { "WWWW" }, { ".$  " }, { "C   " } });
    const auto boarded = rules::step(board, rules::initialState(board), MoveDirection::Right);
    CHECK(boarded.players[0].cell == cell(1, 0, 2));
    CHECK(!boarded.players[0].dead);
}

void testWaterStreamPlatformCollisionsStayAtomic()
{
    TEST("waterStreamPlatformCollisionsStayAtomic");
    const Level overhang = makeLevel({ { "W\"WWW" }, { " $   " }, { " C#  " } });
    const auto blocked = rules::initialState(overhang);
    CHECK(rules::step(overhang, blocked) == blocked);
    const Level occupied = makeLevel({ { "W\"WWW" }, { " $   " }, { " CC  " } });
    const auto occupiedBefore = rules::initialState(occupied);
    CHECK(rules::step(occupied, occupiedBefore) == occupiedBefore);
    const Level follow = makeLevel({ { "W\"\"WW" }, { " $$  " }, { " CC  " } });
    const auto before = rules::initialState(follow);
    const auto after = rules::step(follow, before);
    CHECK(after.movables[0].cell == cell(2, 0, 1));
    CHECK(after.movables[1].cell == cell(3, 0, 1));
    CHECK(after.players[0].cell == cell(2, 0, 2));
    CHECK(after.players[1].cell == cell(3, 0, 2));
    const Level opposing = makeLevel({ { "W\"W`W" }, { " $ $ " }, { " C C " } });
    const auto opposingBefore = rules::initialState(opposing);
    CHECK(rules::step(opposing, opposingBefore) == opposingBefore);
}

void testEveryHeroBoardsFloatingPadsFromShoreAndDismounts()
{
    TEST("everyHeroBoardsFloatingPadsFromShoreAndDismounts");
    for (const auto hero : { CharacterType::Rogue, CharacterType::Knight,
            CharacterType::Druid, CharacterType::Witch, CharacterType::Bard }) {
        Level::Definition definition {
            .layers = { { ".WW." }, { "C$$ " }, { "    " } }, .character = hero };
        if (hero == CharacterType::Bard) {
            // Isolate walking from the Bard's separate ability to move all
            // nearby loose blocks, including the pad supporting them.
            for (int x : { 1, 2 }) {
                definition.lockPlates.push_back({ .cell = cell(x, 0, 1), .startEnabled = true });
                definition.plates.push_back({ .cell = cell(x, 0, 1), .tile = TileType::LockPlate });
            }
        }
        const Level level = Level::loadFromDefinition(definition, "shore boarding");
        const auto initial = rules::initialState(level);
        const auto boarded = rules::scopedStep(level, initial, MoveDirection::Right, {},
            { .actors = { initial.players[0].id } });
        CHECK(boarded.players[0].cell == cell(1, 0, 2));
        CHECK(!boarded.players[0].dead);
        CHECK(boarded.movables == initial.movables);
        const auto crossed = rules::scopedStep(level, boarded, MoveDirection::Right, {},
            { .actors = { initial.players[0].id } });
        CHECK(crossed.players[0].cell == cell(2, 0, 2));
        CHECK(!crossed.players[0].dead);
        CHECK(crossed.movables == initial.movables);
        const auto dismounted = rules::scopedStep(level, crossed, MoveDirection::Right, {},
            { .actors = { initial.players[0].id } });
        CHECK(dismounted.players[0].cell == cell(3, 0, 1));
        CHECK(!dismounted.players[0].dead);
        CHECK(dismounted.movables == initial.movables);
    }
    // A blocked boarding top falls back to a shove. The rider travels with
    // the pad, and the hero who pushed it steps into the water.
    const Level occupied = makeLevel({ { ".WW." }, { "C$  " }, { " C  " } });
    const auto occupiedBefore = rules::initialState(occupied);
    const auto pushed = rules::scopedStep(occupied, occupiedBefore, MoveDirection::Right, {},
        { .actors = { occupiedBefore.players[0].id } });
    CHECK(pushed.movables[0].cell == cell(2, 0, 1));
    CHECK(pushed.players[1].cell == cell(2, 0, 2));
    CHECK(!pushed.players[1].dead);
    CHECK(pushed.players[0].drowned);
    const Level ceiling = makeLevel({ { ".WW." }, { "C$  " }, { " #  " } });
    const auto ceilingBefore = rules::initialState(ceiling);
    const auto under = rules::scopedStep(ceiling, ceilingBefore, MoveDirection::Right, {},
        { .actors = { ceilingBefore.players[0].id } });
    CHECK(under.movables[0].cell == cell(2, 0, 1));
    CHECK(under.players[0].drowned);
}

void testWaterStreamsStopPadsAtBanksButExternalMovementCanBeachThem()
{
    TEST("waterStreamsStopPadsAtBanksButExternalMovementCanBeachThem");
    const Level bank = makeLevel({ { "W\".." }, { " $  " }, { " C  " } });
    const auto initial = rules::initialState(bank);
    CHECK(rules::step(bank, initial) == initial);
    const auto dismounted = rules::scopedStep(bank, initial, MoveDirection::Right, {},
        { .actors = { initial.players[0].id } });
    CHECK(dismounted.movables == initial.movables);
    CHECK(dismounted.players[0].cell == cell(2, 0, 1));
    CHECK(!dismounted.players[0].dead);

    const Level filled = makeLevel({ { "W\"WW" }, { " $  " }, { " C  " } });
    auto filledState = rules::initialState(filled);
    filledState.movables.push_back({ .id = 90, .type = TileType::Rock,
        .cell = cell(2, 0, 1), .fallen = true });
    CHECK(rules::step(filled, filledState) == filledState);

    // A direct push over a filled water cell can beach a pad and its rider.
    const Level pushed = makeLevel({ { ".W.." }, { "C$  " }, { " C  " } });
    auto pushState = rules::initialState(pushed);
    pushState.movables.push_back({ .id = 90, .type = TileType::Rock,
        .cell = cell(1, 0, 1), .fallen = true });
    const auto beached = rules::scopedStep(pushed, pushState, MoveDirection::Right, {},
        { .actors = { pushState.players[0].id } });
    CHECK(beached.movables[0].cell == cell(2, 0, 1));
    CHECK(!beached.movables[0].fallen);
    CHECK(beached.players[1].cell == cell(2, 0, 2));

    auto sliding = initial;
    sliding.movables[0].sliding = MoveDirection::Right;
    const auto slid = rules::scopedStep(bank, sliding, std::nullopt, {},
        { .actors = { sliding.movables[0].id } });
    CHECK(slid.movables[0].cell == cell(1, 0, 1));
    CHECK(!slid.movables[0].sliding);
    CHECK(slid.players[0].cell == cell(1, 0, 2));
}

void testWaterStreamsKeepDrowningAndFilledWaterBehavior()
{
    TEST("waterStreamsKeepDrowningAndFilledWaterBehavior");
    for (const char stream : std::string("'\",`")) {
        std::string floor = "..W.";
        floor[2] = stream;
        for (const char block : std::string("RI")) {
            const Level level = makeLevel({ { floor }, { std::string("C") + block + "  " } });
            const auto after = rules::step(level, rules::initialState(level), MoveDirection::Right);
            CHECK(after.movables[0].cell == cell(2, 0, 1));
            CHECK(after.movables[0].fallen);
            CHECK(!after.players[0].dead);
            CHECK(!rules::isUnfilledWater(level, after, cell(2, 0, 1)));
        }
        const Level bare = makeLevel({ { floor }, { " C  " } });
        const auto initial = rules::initialState(bare);
        CHECK(rules::isUnfilledWater(bare, initial, cell(2, 0, 1)));
        const auto walked = rules::step(bare, initial, MoveDirection::Right);
        CHECK(walked.players[0].cell == cell(2, 0, 1));
        CHECK(walked.players[0].drowned);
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
    const Level level = makeLevel({ { ".....", ".....", "....." },
        { "C    ", "     ", "     " } });
    for (const auto type : { TileType::RobotNorth, TileType::RobotEast,
            TileType::RobotSouth, TileType::RobotWest }) {
        auto state = rules::initialState(level);
        state.movables.push_back({ .id = 20, .type = type, .cell = cell(2, 1, 1) });
        const auto direction = *rules::robotDirection(state.movables[0]);
        const auto after = rules::step(level, state);
        CHECK(after.movables[0].cell == rules::movementTarget(cell(2, 1, 1), direction));
        CHECK(rules::robotDirection(after.movables[0]) == direction);
        CHECK(rules::hasPendingMotion(level, state));
        CHECK(!rules::hasPendingMotion(level, state, false));
        CHECK(rules::step(level, state, std::nullopt, { .robot = 0 }) == state);
    }
    const Level corridor = makeLevel({ { "....." }, { "C } #" } });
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
        const Level level = makeLevel({ { floor }, { "C }  " } });
        const auto before = rules::initialState(level);
        const auto after = rules::step(level, before);
        CHECK(after.movables[0].cell == cell(2, 0, 1));
        CHECK(!after.movables[0].fallen);
        CHECK(rules::robotDirection(after.movables[0]) == MoveDirection::Left);
    }
    const Level drop = makeLevel({ { "....." }, { "...  " }, { "C }  " } });
    const auto after = rules::step(drop, rules::initialState(drop));
    CHECK(after.movables[0].cell == cell(2, 0, 2));
    CHECK(rules::robotDirection(after.movables[0]) == MoveDirection::Left);
    for (const TileType filler : { TileType::Rock, TileType::Ice }) {
        const Level bridge = makeLevel({ { "...W." }, { "C }  " } });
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
        const Level level = makeLevel({ { "......" }, { row } });
        const auto after = rules::step(level, rules::initialState(level));
        CHECK(after.movables[0].cell == cell(3, 0, 1));
        if (victim == 'C') { CHECK(after.players[0].cell == cell(4, 0, 1)); }
        if (victim == 'R') { CHECK(after.movables[1].cell == cell(4, 0, 1)); }
        if (victim == 'N') { CHECK(after.enemies[0].cell == cell(4, 0, 1)); }
    }
    for (const std::string row : { "C }RR ", "C }RC ", "C }RN " }) {
        const Level level = makeLevel({ { "......" }, { row } });
        const auto before = rules::initialState(level);
        const auto after = rules::step(level, before);
        CHECK(after.movables[0].cell == cell(2, 0, 1));
        CHECK(after.movables[1].cell == before.movables[1].cell);
        CHECK(after.players == before.players);
        CHECK(after.enemies == before.enemies);
        CHECK(rules::robotDirection(after.movables[0]) == MoveDirection::Left);
    }
    const Level water = makeLevel({ { "....W." }, { "C }R  " } });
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
    const Level level = makeLevel({ { "......" }, { "  }   " },
        { "  R   " }, { "  C   " } });
    auto state = rules::initialState(level);
    auto after = rules::scopedStep(level, state, std::nullopt, {},
        { .actors = { state.movables[0].id } });
    CHECK(after.movables[0].cell == cell(3, 0, 1));
    CHECK(after.movables[1].cell == cell(3, 0, 2));
    CHECK(after.players[0].cell == cell(3, 0, 3));
    CHECK(!after.players[0].dead);

    // Player input may move a robot perpendicular to its patrol axis; that
    // external shove carries riders and does not change the patrol heading.
    const Level pushed = makeLevel({ { "....", "....", "...." },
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
    const Level level = makeLevel({ { "....." }, { "C }R " }, { "  C# " } });
    const auto before = rules::initialState(level);
    const auto after = rules::step(level, before);
    CHECK(after.movables[0].cell == before.movables[0].cell);
    CHECK(after.movables[1] == before.movables[1]);
    CHECK(after.players == before.players);
    CHECK(rules::robotDirection(after.movables[0]) == MoveDirection::Left);
    const Level pushed = makeLevel({ { "....." }, { "C}   " }, { " C#  " } });
    const auto pushBefore = rules::initialState(pushed);
    CHECK(rules::scopedStep(pushed, pushBefore, MoveDirection::Right, {},
        { .actors = { pushBefore.players[0].id } }) == pushBefore);
    const Level overhang = makeLevel({ { "..." }, { ".. " },
        { "C} " }, { " C#" } });
    const auto beneath = rules::initialState(overhang);
    CHECK(rules::scopedStep(overhang, beneath, MoveDirection::Right, {},
        { .actors = { beneath.players[0].id } }) == beneath);
}

void testRobotScopeLocksAndTurnPersistence()
{
    TEST("robotScopeLocksAndTurnPersistence");
    const Level level = makeLevel({ { "....." }, { "C }  " } });
    const auto state = rules::initialState(level);
    const auto heroOnly = rules::scopedStep(level, state, MoveDirection::Right, {},
        { .actors = { state.players[0].id } });
    CHECK(heroOnly.movables == state.movables);
    CHECK(heroOnly.players[0].cell == cell(1, 0, 1));
    auto turned = state;
    turned.movables[0].quarterTurns = 2;
    CHECK(rules::robotDirection(turned.movables[0]) == MoveDirection::Left);
    CHECK(rules::step(level, turned).movables[0].cell == cell(1, 0, 1));
    const Level locked = Level::loadFromDefinition({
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
    CHECK(tileTypeOccupiesLevelCell(TileType::RoundRock));
    const Level level = makeLevel({ { "......" }, { "C\\    " } });
    const auto before = rules::initialState(level);
    CHECK(before.movables[0].type == TileType::RoundRock);
    auto ordinary = before;
    ordinary.movables[0].type = TileType::Rock;
    for (const auto direction : { MoveDirection::Right, MoveDirection::Left }) {
        auto roundAfter = rules::step(level, before, direction);
        const auto regularAfter = rules::step(level, ordinary, direction);
        roundAfter.movables[0].type = TileType::Rock;
        CHECK(roundAfter == regularAfter);
    }
    // A grounded leaf is an ordinary blocking object, not a water pickup.
    for (const auto hero : { CharacterType::Rogue, CharacterType::Knight }) {
        const Level pads = makeLevel({ { "......" }, { "C\\$   " }, { "      " } }, hero);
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
    const Level level = makeLevel({ { "..WWW.." }, { "C\\     " } });
    const auto initial = rules::initialState(level);
    auto state = rules::scopedStep(level, initial, MoveDirection::Right, {},
        { .actors = { initial.players[0].id } });
    CHECK(state.players[0].cell == cell(1, 0, 1));
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].sliding == MoveDirection::Right);
    CHECK(!state.movables[0].fallen);
    for (int x : { 3, 4, 5 }) {
        const auto before = state;
        state = rules::step(level, state);
        CHECK(state.movables[0].cell == cell(x, 0, 1));
        CHECK(!state.movables[0].fallen);
        auto restored = state;
        StateDelta::between(before, state).inverted().applyTo(restored);
        CHECK(restored == before);
    }
    CHECK(!state.movables[0].sliding);
    CHECK(rules::step(level, state) == state);

    const Level blocked = makeLevel({ { "..WWWWW", "......." },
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
        const Level occupied = makeLevel({ { "..WWWW" },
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
    const Level edge = makeLevel({ { "..WW" }, { "C\\  " } });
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
    const Level level = makeLevel({ { "..WWW.." }, { "C\\ $   " }, { "       " } });
    auto state = rules::step(level, rules::initialState(level), MoveDirection::Right);
    state = rules::step(level, state);
    CHECK(state.movables[0].cell == cell(3, 0, 2));
    CHECK(state.movables[1].cell == cell(3, 0, 1));
    CHECK(!state.movables[0].sliding);
    CHECK(state.movables[1].sliding == MoveDirection::Right);
    CHECK(!state.movables[0].fallen);
    for (int x : { 4, 4 }) {
        state = rules::step(level, state);
        CHECK(state.movables[0].cell == cell(x, 0, 2));
        CHECK(state.movables[1].cell == cell(x, 0, 1));
        CHECK(!state.movables[0].fallen);
    }
    CHECK(!state.movables[1].sliding);
    CHECK(rules::step(level, state) == state);

    const Level enemy = makeLevel({ { "..WWWWW" }, { "C\\ $N  " }, { "       " } });
    state = rules::step(enemy, rules::initialState(enemy), MoveDirection::Right);
    state = rules::step(enemy, state);
    state = rules::step(enemy, state);
    CHECK(state.movables[0].cell == cell(3, 0, 2));
    CHECK(state.movables[1].cell == cell(3, 0, 1));
    CHECK(state.enemies[0].cell == cell(4, 0, 1));
    CHECK(!state.movables[1].sliding);
    CHECK(rules::step(enemy, state) == state);

    // Rider headroom blocks the whole assembly; the stone remains on the leaf.
    const Level ceiling = makeLevel({ { "..WWWWW" }, { "C\\ $   " }, { "    #  " } });
    state = rules::step(ceiling, rules::initialState(ceiling), MoveDirection::Right);
    state = rules::step(ceiling, state);
    state = rules::step(ceiling, state);
    CHECK(state.movables[0].cell == cell(3, 0, 2));
    CHECK(state.movables[1].cell == cell(3, 0, 1));
    CHECK(!state.movables[0].fallen);
    CHECK(!state.movables[1].sliding);

    // Occupied leaves cannot accept another stone, so the skip ends in water.
    const Level occupied = makeLevel({ { "..WWWWW" }, { "C\\ $   " }, { "   R   " } });
    state = rules::step(occupied, rules::initialState(occupied), MoveDirection::Right);
    state = rules::step(occupied, state);
    CHECK(state.movables[0].cell == cell(2, 0, 1));
    CHECK(state.movables[0].fallen);

    // Boarding also works when the first water tile already contains the pad.
    for (const auto hero : { CharacterType::Rogue, CharacterType::Knight }) {
        const Level adjacent = makeLevel({ { "..WWW" }, { "C\\$  " }, { "     " } }, hero);
        state = rules::step(adjacent, rules::initialState(adjacent), MoveDirection::Right);
        CHECK(state.movables[0].cell == cell(2, 0, 2));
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
        const Level level = makeLevel({ water,
            { "C      ", "       ", "       ", "       ",
                "       ", "       ", "       " } });
        auto state = rules::initialState(level);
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
        state = rules::scopedStep(level, state, std::nullopt, {}, { .actors = { 40 } });
        CHECK(state.movables[0].cell == cell(3, 3, 1));
        CHECK(state.movables[1].cell == rules::movementTarget(padA, firstSide));
        CHECK(state.movables[2].cell == rules::movementTarget(padB, secondSide));
        CHECK(state.movables[1].sliding == firstSide);
        CHECK(state.movables[2].sliding == secondSide);
        state = rules::step(level, state);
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
            const Level level = makeLevel({ floor,
                { "C    ", "     ", "  $  ", "     ", "     " },
                { "     ", "     ", "  \\  ", "     ", "     " },
            });
            auto before = rules::initialState(level);
            before.movables[0].sliding = direction;
            if (filled) before.movables.push_back({ .id = 70, .type = TileType::Rock,
                .cell = target, .fallen = true });
            const auto after = rules::scopedStep(level, before, std::nullopt, {},
                { .actors = { before.movables[0].id } });
            CHECK(after.movables[0].cell == cell(2, 2, 1));
            CHECK(after.movables[1].cell == cell(2, 2, 2));
            CHECK(!after.movables[0].sliding);
            CHECK(!after.movables[0].fallen);
            CHECK(!after.movables[1].fallen);
            CHECK(rules::lilyPadDrivenByRock(level, before, after, 0));
            auto restored = after;
            StateDelta::between(before, after).inverted().applyTo(restored);
            CHECK(restored == before);
        }
    }
}

void testKnightRockShovesKeepPadsInWaterAndRemainAtomic()
{
    TEST("knightRockShovesKeepPadsInWaterAndRemainAtomic");
    for (const char rock : { 'R', '\\' }) {
        // An intervening ice block still transmits the rock's shove to the pad.
        const Level blocked = makeLevel({ { "...W.." },
            { std::string("K") + rock + "I$  " } });
        const auto before = rules::initialState(blocked);
        CHECK(rules::step(blocked, before, MoveDirection::Right) == before);
    }
    const Level water = makeLevel({ { "..WW.." }, { "KR$   " } });
    const auto before = rules::initialState(water);
    const auto moved = rules::step(water, before, MoveDirection::Right);
    CHECK(moved.players[0].cell == cell(1, 0, 1));
    CHECK(moved.movables[1].cell == cell(3, 0, 1));
    CHECK(!moved.movables[1].fallen);
    CHECK(rules::lilyPadDrivenByRock(water, before, moved, 1));

    // Without a rock in the chain, ordinary hero pushing can still beach pads.
    const Level normal = makeLevel({ { "..W." }, { "KI$ " } });
    const auto normalBefore = rules::initialState(normal);
    const auto normalAfter = rules::step(normal, normalBefore, MoveDirection::Right);
    CHECK(normalAfter.movables[1].cell == cell(3, 0, 1));
    CHECK(!rules::lilyPadDrivenByRock(normal, normalBefore, normalAfter, 1));
    auto impulse = before;
    impulse.movables[1].sliding = MoveDirection::Right;
    CHECK(!rules::lilyPadDrivenByRock(water, before, impulse, 1));
    CHECK(!rules::lilyPadDrivenByRock(water, before, moved, 20));
}

void testLinkedAndBardRockShovesKeepPadsInWater()
{
    TEST("linkedAndBardRockShovesKeepPadsInWater");
    for (const bool bank : { false, true }) {
        const Level linked = Level::loadFromDefinition({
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

        // The pad is beyond the Bard's aura; the rock physically shoves it.
        const Level bard = makeLevel({ { bank ? "..WW." : "..WWW", "....." },
            { "  R$ ", "B    " } });
        const auto bardBefore = rules::initialState(bard);
        const auto bardAfter = rules::step(bard, bardBefore, MoveDirection::Right);
        CHECK(bardAfter.movables[1].cell == cell(bank ? 3 : 4, 0, 1));
        CHECK(rules::lilyPadDrivenByRock(bard, bardBefore, bardAfter, 1) == !bank);
    }
}

void testRockDrivenPadTimingRecognizesTurningPortalShove()
{
    TEST("rockDrivenPadTimingRecognizesTurningPortalShove");
    auto definition = edgePortalDefinition(TileType::PortalEast, TileType::PortalSouth);
    definition.layers[1][0][0] = ' ';
    definition.layers[1][2][0] = 'K';
    definition.layers[1][2][1] = 'R';
    definition.layers[0][2][2] = 'W';
    definition.layers[3][5][5] = 'W';
    const Level level = Level::loadFromDefinition(definition, "rock shoves pad through turn");
    auto before = rules::initialState(level);
    const std::size_t padIndex = before.movables.size();
    before.movables.push_back({ .id = 90, .type = TileType::LilyPad,
        .cell = cell(2, 2, 1) });
    const auto after = rules::step(level, before, MoveDirection::Right);
    CHECK(after.movables[padIndex].cell == cell(5, 5, 4));
    CHECK(rules::isUnfilledWater(level, after, after.movables[padIndex].cell));
    CHECK(rules::lilyPadDrivenByRock(level, before, after, padIndex));
}

void testEngineerGemOverlapWorksWithLaddersPowersAndPlatforms()
{
    TEST("Engineer passes gems while climbing and with extra push power");
    auto ladderLayers = Level::LayerRows { { "..." }, { ".LC" }, { "   " } };
    ladderLayers[2][0][0] = tileTypeToChar(TileType::Gem);
    const auto ladder = makeLevel(ladderLayers, CharacterType::Engineer);
    auto onLadder = rules::step(ladder, rules::initialState(ladder), MoveDirection::Left);
    const auto climbed = rules::step(ladder, onLadder, MoveDirection::Left);
    CHECK(climbed.players[0].cell == cell(0, 0, 2));
    CHECK(climbed.movables[0].cell == cell(0, 0, 2));
    auto layers = Level::LayerRows { { "...." }, { "C   " } };
    layers[1][0][1] = tileTypeToChar(TileType::Gem);
    const auto powered = makeLevel(layers, CharacterType::Engineer);
    auto strong = rules::initialState(powered);
    strong.players[0].abilityGrants.pushPower = 2;
    const auto walked = rules::step(powered, strong, MoveDirection::Right);
    CHECK(walked.players[0].cell == cell(1, 0, 1));
    CHECK(walked.movables[0].cell == cell(1, 0, 1));

    TEST("Engineer and a gem sharing a cell both ride minecarts");
    const auto cart = makeOpenMinecartLevel();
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
    const auto elevator = makeElevatorLevel({ 0, 2 });
    board = rules::initialState(elevator);
    board.movables[0].type = TileType::Gem;
    board.players[0].cell = cell(1, 0, 1);
    board.players.push_back({ .id = 50, .cell = board.movables[0].cell,
        .character = CharacterType::Engineer, .controller = 50 });
    const auto lifted = rules::scopedStep(elevator, board, MoveDirection::Left, {},
        { .actors = { board.players[0].id } });
    CHECK(lifted.elevators[0].cell == cell(4, 0, 2));
    CHECK(lifted.players[1].cell == cell(4, 0, 3));
    CHECK(lifted.movables[0].cell == cell(4, 0, 3));
}

void testEngineerInventorySurvivesCrystalsAndMirrorMerging()
{
    TEST("Engineer gem inventory survives crystallization and restoration");
    const auto level = makeLevel({ { "....." }, { "QC   " } }, CharacterType::CrystalDruid);
    auto before = rules::initialState(level);
    before.players[0].character = CharacterType::Engineer;
    before.players[0].carriedGems = { 100 };
    before.movables.push_back({ .id = 100, .type = TileType::Gem,
        .cell = cell(4, 0, 1), .dead = true });
    const rules::StepScope scope { .actors = { before.players[1].id } };
    const auto crystal = rules::scopedStep(level, before, MoveDirection::Left, {}, scope);
    CHECK(crystal.players.size() == 1);
    CHECK(crystal.movables.size() == 2);
    CHECK(crystal.movables.back().crystalOrigin.has_value());
    CHECK(crystal.movables.back().crystalOrigin &&
        crystal.movables.back().crystalOrigin->carriedGems == std::vector<EntityId> { 100 });
    const auto restored = rules::scopedStep(level, crystal, MoveDirection::Left, {}, scope);
    CHECK(restored.players.size() == 2);
    CHECK(restored.players.back().carriedGems == std::vector<EntityId> { 100 });
    CHECK(restored.movables[0] == before.movables[0]);

    TEST("Mirror copies retain one physical inventory and merging combines their gems");
    const auto mirrors = makeLevel({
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
    testClericCannotPushAndResistsAttacks();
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
    testPusherCanFallAfterShovingClericToSafety();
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
    testKnightRockShovesKeepPadsInWaterAndRemainAtomic();
    testLinkedAndBardRockShovesKeepPadsInWater();
    testRockDrivenPadTimingRecognizesTurningPortalShove();
    testWaterStreamTileDefinitions();
    testLilyPadFloatsAndCarriesStackOnStreams();
    testWaterStreamsCarryInAllDirectionsAndRespectRate();
    testWaterStreamsCarryStackAroundEveryCorner();
    testLilyPadCanBePushedOntoWaterWithRiders();
    testWaterStreamPlatformCollisionsStayAtomic();
    testEveryHeroBoardsFloatingPadsFromShoreAndDismounts();
    testWaterStreamsStopPadsAtBanksButExternalMovementCanBeachThem();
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
    testPortals();
    testInitialState();
    testEachAuthoredHeroKeepsItsOwnCharacterAbility();
    testWardrobeSwapsCharactersAndRemembersThePreviousOne();
    testLorekeeperUsesRogueMovementRules();
    testStepMovesPlayer();
    testDecorativeTileDoesNotBlockMovement();
    testStepIsPure();
    testPushRock();
    testPushedBlocksCarryTheirWholeStack();
    testPushedBlockRiderObstructionsKeepTheStackStill();
    testRoundRockCarriesRiderOntoPadWithHeadroom();
    testPushBlocked();
    testLinkedObjectsRepeatSuccessfulMovesWhenAble();
    testBlockedAndDifferentlyColoredLinkedObjectsStayPut();
    testDruidCrystallizesLivingUnitsWithoutPushing();
    testRangerUsesSinglePushAndCanGainAbilities();
    testKnightPushesAnUnlimitedMixedChain();
    testHeroCarryCapacityAndCrushing();
    testCarrierDeathDropsRiders();
    testFallingUnitsCrushHeroesThroughTheirLoad();
    testCarriedStackTurnsWithHero();
    testStationaryCarryTurnLeavesRiderOnWardrobe();
    testStationaryCarriedTurretSweepsOnlyOnTurn();
    testRotatorTurnsCarriedStack();
    testOpeningGateDropsRockOntoKnight();
    testKnightChainPushIsAtomicWhenItsTailIsBlocked();
    testKnightCanPushAnEnemyButStillSuffersItsAttack();
    testDruidCompulsivelyPullsTrailingMovables();
    testWitchCompulsivelySwapsWithVisibleMovables();
    testWitchSwapUsesNearestTargetAndRequiresClearSight();
    testBardMovesNearbyMovableUnitsInItsDirection();
    testBardAuraMovesAreIndependentAndCanPushOneBlock();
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
    testClosingGateCrushesKillableUnitsButNotBlocks();
    testStartOpenGateInvertsAndClosesWhenPressed();
    testStartOpenGateDropsWhatRestsOnItWhenReleased();
    testGateDropJoinsClosureWithoutTakingInput();
    testRotatorTurnsOccupantOncePerPress();
    testCounterClockwiseRotatorAndPressedStart();
    testRotatedTurretReaimsAndFires();
    testRotatorTurnsHeroesAndEnemiesOutsideTheScope();
    testRotationHelpers();
    testUnitsAuthoredOnPlatesUseThem();
    testMirrorOnRotatorTurnsAndReflectsDifferently();
    testMirrorsPushAndReflectFromTheirCurrentCell();
    testPushingMirrorReleasesPressurePlate();
    testMirrorOnPressurePlateHoldsItPressed();
    testStateDeltaCarriesMirrorTurns();
    testElevatorCycleHelpers();
    testElevatorCarriesItsRidersAroundTheCycle();
    testBlockedElevatorStaysAndKeepsItsPhase();
    testHeroRidesAnElevatorAndTurretsSeeTheArrival();
    testStateDeltaCarriesElevators();
    testMinecartCarriesRiderAndPingPongsBetweenStops();
    testMovableCanOccupyAndRideMinecartCell();
    testBlockedMinecartKeepsItsStopAndPhase();
    testMinecartLoopKeepsCirclingInSelectedDirection();
    testScopedHeroActivatesAuthoredMinecartLoop();
    testStateDeltaCarriesMinecarts();
    testMinecartGateAdmitsCartsAndCharactersAndRejectsBlocks();
    testPlayerCanWalkIntoWaterAndDrown();
    testPlayerCanSlideIntoWater();
    testRockFillsWater();
    testLadderClimb();
    testLadderClimbBlockedByMovable();
    testPlayerCanFallIntoVoidInsideTheBoard();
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
    testPlainMirrorsReflectNothingOnActivate();
    testPlainMirrorKeepsItsKindThroughPushesAndTurns();
    testPlainMirrorIsSolidToAMagicMirrorsReflection();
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
    testTurretsShootBothCrystalItemsWhenTheyEnterTheSightline();
    testMutuallyFacingTurretsDestroyEachOtherWithoutMovement();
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
