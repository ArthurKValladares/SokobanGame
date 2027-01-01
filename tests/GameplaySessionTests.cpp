// Headless tests for gameplay orchestration between input commands and the
// pure Rules module. No SDL, Vulkan, rendering, or animation dependencies.

#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/GameplayConfig.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/PlayerProfile.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace sokoban;

Puzzle makePuzzle(const std::vector<std::vector<std::string>>& layers)
{
    std::vector<std::string> lines;
    for (std::size_t layer = 0; layer < layers.size(); ++layer) {
        lines.push_back("@layer " + std::to_string(layer));
        lines.insert(lines.end(), layers[layer].begin(), layers[layer].end());
        lines.emplace_back();
    }
    return Puzzle::loadFromLines(lines, "test puzzle");
}

GridPosition3 cell(int x, int y, int z)
{
    return { x, y, z };
}

void finishAction(GameplaySession& session)
{
    session.advanceActiveAction(session.activeActionDuration());
    CHECK(session.activeActionComplete());
    session.completeActiveAction();
}

// Lets everything that hangs in the air come all the way down.
void finishFalls(GameplaySession& session, const Puzzle& puzzle)
{
    while (rules::anythingFalls(puzzle, session.state()) && session.tryStartNextAction(puzzle, {})) {
        finishAction(session);
    }
    CHECK(!rules::anythingFalls(puzzle, session.state()));
}

// Runs the world until nothing is left in flight, admitting whatever becomes
// admissible on the way.
//
// Advances in whole completion boundaries rather than fixed slices, which is
// what `GameplayLoop` does and for the same reason: stepping over a completion
// commits an action late and plans whatever follows from a state that never
// existed.
void runUntilIdle(GameplaySession& session, const Puzzle& puzzle, int maxSteps = 256)
{
    for (int guard = 0; guard < maxSteps; ++guard) {
        // Admit first, then advance - the same order `GameplayLoop` uses.
        // Testing `moving()` before admitting would stop dead on a world that
        // is idle but has ambient motion still owed to it, which is exactly the
        // state a belt is in between one rider's step and the next.
        while (session.tryStartNextAction(puzzle, {})) {
        }
        if (!session.moving()) {
            return;
        }
        session.advanceActiveAction(
            std::max(session.timeToNextCompletion(), 0.0001f));
        if (session.anyActionComplete()) {
            session.completeActiveAction();
        }
    }
}

void testMoveCommitsAfterAnimation()
{
    TEST("moveCommitsAfterAnimation");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { " C  " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.2f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.moving());
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(session.activeAction().after.players[0].cell == cell(2, 0, 1));
    CHECK(session.activeAction().facingDirection == MoveDirection::Right);

    session.advanceActiveAction(0.1f);
    CHECK(!session.activeActionComplete());
    CHECK(session.state().players[0].cell == cell(1, 0, 1));

    session.advanceActiveAction(0.1f);
    CHECK(session.activeActionComplete());
    session.completeActiveAction();
    CHECK(!session.moving());
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    CHECK(session.completedActionCount() == 1);
}

void testEngineerGemInventoryCommitsRestoresUndoesAndRestarts()
{
    TEST("engineerGemInventoryCommitsRestoresUndoesAndRestarts");
    const Puzzle puzzle = Puzzle::loadFromLines({
        "@character engineer",
        "@gem {\"cell\":[1,0,1]}",
        "@gem {\"cell\":[2,0,1]}",
        "@gemreceiver {\"cell\":[3,0,1]}",
        "@gemreceiver {\"cell\":[4,0,1]}",
        "@layer 0", ".......", "@layer 1", "CRRPP  ",
    }, "engineer inventory session");
    GameplaySession session;
    session.reset(puzzle);
    const auto initial = session.state();
    const auto moveRight = [&] {
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(puzzle, {}));
        finishAction(session);
    };
    const auto handleGem = [&] {
        const auto before = session.state();
        session.queueHandleGem();
        CHECK(session.tryStartNextAction(puzzle, {}));
        CHECK(session.state() == before);
        finishAction(session);
        CHECK(session.inputLog().back() == PlayerInput::HandleGem);
    };
    moveRight();
    handleGem();
    moveRight();
    handleGem();
    CHECK(session.state().players[0].carriedGems.size() == 2);
    CHECK(session.playerMoveCount() == 2);
    const auto inventory = session.state().players[0].carriedGems;
    const auto held = session.snapshot();
    GameplaySession restored;
    CHECK(restored.restore(puzzle, held));
    CHECK(restored.snapshot() == held);

    moveRight();
    handleGem();
    CHECK(session.state().players[0].carriedGems == std::vector<EntityId> { inventory.front() });
    CHECK(rules::isGemReceiverActive(puzzle, session.state(), { 3, 0, 1 }));
    CHECK(session.playerMoveCount() == 3);
    const auto placed = session.snapshot();
    CHECK(restored.restore(puzzle, placed));
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state().players[0].carriedGems == inventory);
    CHECK(!rules::isGemReceiverActive(puzzle, restored.state(), { 3, 0, 1 }));

    moveRight();
    handleGem();
    CHECK(session.state().players[0].carriedGems.empty());
    CHECK(rules::beamsPowered(puzzle, session.state()));
    session.queueRestart();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == initial);
    CHECK(session.playerMoveCount() == 0);
}

void testCrumblingFloorCommitRestoreUndoAndRestart()
{
    TEST("crumblingFloorCommitRestoreUndoAndRestart");
    Puzzle::Definition definition { .layers = { { "....." }, { "C    " } } };
    definition.layers[0][0][1] = tileTypeToChar(TileType::CrumblingFloor);
    definition.layers[0][0][3] = tileTypeToChar(TileType::CrumblingFloor);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "crumbling floor session");
    GameplaySession session;
    session.reset(puzzle);
    const auto initial = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    const auto onFloor = session.state();
    CHECK(onFloor.crumbledFloors.empty());

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.state() == onFloor);
    const auto projected = session.projectedState();
    CHECK(projected.crumbledFloors == std::vector<GridPosition3> { cell(1, 0, 0) });
    finishAction(session);
    CHECK(session.state() == projected);
    const auto checkpoint = session.snapshot();
    GameplaySession restored;
    CHECK(restored.restore(puzzle, checkpoint));
    CHECK(restored.snapshot() == checkpoint);
    for (const auto& cells : std::vector<std::vector<GridPosition3>> {
             {}, { cell(1, 0, 0), cell(1, 0, 0) }, { cell(3, 0, 0), cell(1, 0, 0) },
             { cell(0, 0, 0) }, { cell(99, 0, 0) }, { cell(1, 0, 0), cell(3, 0, 0) } }) {
        auto invalid = checkpoint;
        invalid.state.crumbledFloors = cells;
        invalid.undoStack.back().after.crumbledFloors = cells;
        CHECK(!restored.restore(puzzle, invalid));
        CHECK(restored.snapshot() == checkpoint);
    }

    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == onFloor);
    CHECK(rules::playerHasSupport(puzzle, restored.state(), 0));
    session.queueRestart();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == initial);
}

void testUndoRockLeavingCrumblingFloor()
{
    TEST("undo restores the slab and the rock together");
    Puzzle::Definition definition { .layers = { { "......" }, { "B R   " } } };
    definition.layers[0][0][2] = tileTypeToChar(TileType::CrumblingFloor);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "sing a rock off a crumbling floor");
    GameplaySession session;
    session.reset(puzzle);
    const auto onSlab = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(3, 0, 1));
    CHECK(session.state().crumbledFloors == std::vector<GridPosition3> { cell(2, 0, 0) });

    // Nobody walks into the hole it left.
    const auto beforeHole = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.state() == beforeHole);

    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == onSlab);
}

void testForcePushPickupActivationRestoreUndoAndScreenReset()
{
    TEST("forcePushPickupActivationRestoreUndoAndScreenReset");
    Puzzle::Definition definition {
        .layers = { { "......", "......" }, { "C R#  ", "      " } },
        .character = CharacterType::Engineer,
    };
    definition.layers[1][0][1] = tileTypeToChar(TileType::PowerupForcePush);
    definition.layers[1][0][4] = tileTypeToChar(TileType::PowerupForcePush);
    const Puzzle puzzle = Puzzle::loadFromDefinition(definition, "force push session");
    GameplaySession session;
    session.reset(puzzle);
    const auto initial = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].abilities(puzzle.character()).has(CharacterAbility::ForcePush));
    CHECK(session.state().collectedPowerups == std::vector<GridPosition3> { cell(1, 0, 1) });
    const auto collected = session.snapshot();
    GameplaySession restored;
    CHECK(restored.restore(puzzle, collected));
    CHECK(restored.snapshot() == collected);

    for (const auto& cells : std::vector<std::vector<GridPosition3>> {
             { cell(1, 0, 1), cell(1, 0, 1) },
             { cell(4, 0, 1), cell(1, 0, 1) },
             { cell(0, 1, 1) }, { cell(99, 99, 1) },
             { cell(1, 0, 1), cell(4, 0, 1) } }) {
        auto invalid = collected;
        invalid.state.collectedPowerups = cells;
        invalid.undoStack.back().after.collectedPowerups = cells;
        GameplaySession target;
        target.reset(puzzle);
        const auto untouched = target.snapshot();
        CHECK(!target.restore(puzzle, invalid));
        CHECK(target.snapshot() == untouched);
    }
    auto invalidGrant = collected;
    invalidGrant.state.players[0].abilityGrants.flags = 0;
    invalidGrant.undoStack.back().after.players[0].abilityGrants.flags = 0;
    CHECK(!restored.restore(puzzle, invalidGrant));
    CHECK(restored.snapshot() == collected);

    session.queueActivate();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(session.state().movables[0].cell == cell(4, 0, 1));
    CHECK(session.state().collectedPowerups == collected.state.collectedPowerups);
    const auto pushed = session.snapshot();
    CHECK(restored.restore(puzzle, pushed));
    CHECK(restored.snapshot() == pushed);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == collected.state);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);

    session.queueRestart();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == initial);
    const Puzzle nextScreen = Puzzle::loadFromDefinition({
        .layers = { { "..." }, { "C  " } }, .character = CharacterType::Engineer,
    }, "screen without powerup");
    restored.reset(nextScreen);
    CHECK(restored.state().collectedPowerups.empty());
    CHECK(!restored.state().players[0].abilities(nextScreen.character()).has(CharacterAbility::ForcePush));
}

void testCombinedPowerupsUseOneActivationAndUndo()
{
    TEST("combinedPowerupsUseOneActivationAndUndo");
    for (const bool blocked : { false, true }) {
        Puzzle::Definition definition {
            .layers = { { "....." }, { blocked ? "C   #" : "C    " }, { "   R " } },
            .character = CharacterType::Engineer,
        };
        definition.layers[1][0][1] = tileTypeToChar(TileType::PowerupRotator);
        definition.layers[1][0][2] = tileTypeToChar(TileType::PowerupForcePush);
        definition.layers[1][0][3] = tileTypeToChar(TileType::BeamEmitterGreenWest);
        const auto puzzle = loadWithBeamPower(definition, "rotating launch");
        GameplaySession session;
        session.reset(puzzle);
        session.setStepDurationSeconds(0.25f);
        const auto initial = session.state();
        for (int i = 0; i < 2; ++i) {
            session.queueMove(MoveDirection::Right);
            CHECK(session.tryStartNextAction(puzzle, {}));
            finishAction(session);
        }
        const auto ready = session.state();
        const auto abilities = ready.players[0].abilities(puzzle.character());
        CHECK(abilities.has(CharacterAbility::Rotator));
        CHECK(abilities.has(CharacterAbility::ForcePush));
        CHECK(ready.collectedPowerups.size() == 2);
        session.queueActivate();
        CHECK(session.tryStartNextAction(puzzle, {}));
        CHECK(session.activeAction().rotatedEmitters);
        CHECK(session.activeAction().playerPushing == !blocked);
        CHECK(session.activeActionDuration() == 0.25f);
        CHECK(session.state() == ready);
        finishAction(session);
        CHECK(session.playerMoveCount() == 2);
        CHECK(session.inputLog().back() == PlayerInput::Interact);
        CHECK(session.state().players == ready.players);
        for (const auto& unit : session.state().movables) {
            if (unit.type == TileType::Gem) continue;
            // The rock turns with the emitter, unless that is taken from under it.
            // Then it falls in the next action.
            const bool launched = !blocked && unit.type != TileType::Rock;
            CHECK(unit.cell == cell(launched ? 4 : 3, 0, unit.type == TileType::Rock ? 2 : 1));
            CHECK(unit.quarterTurns == (launched || blocked ? 2 : 0));
        }
        CHECK(!rules::previewActivation(puzzle, session.state()));

        GameplaySession restored;
        CHECK(restored.restore(puzzle, session.snapshot()));
        restored.queueUndo();
        CHECK(restored.tryStartNextAction(puzzle, {}));
        CHECK(restored.activeAction().rotatedEmitters);
        finishAction(restored);
        CHECK(restored.state() == ready);
        restored.queueRestart();
        CHECK(restored.tryStartNextAction(puzzle, {}));
        finishAction(restored);
        CHECK(restored.state() == initial);
    }
}

void testStationaryYellowBreakCompletesBeforeTheNextMoveAndRestores()
{
    TEST("stationaryYellowBreakCompletesBeforeTheNextMoveAndRestores");
    std::vector<std::vector<std::string>> layers {
        { ".....", "....." }, { "     ", "C R# " },
    };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterYellowSouth);
    layers[1][1][2] = tileTypeToChar(TileType::Crystal);
    const Puzzle puzzle = loadWithBeamPower({ .layers = layers }, "yellow break");
    GameplaySession session;
    session.reset(puzzle);
    // Arrive in Yellow already facing the crystal: the breaking action
    // itself must hold the hero even without a facing or position change.
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    const GameState beforeBreak = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().after.players == beforeBreak.players);
    CHECK(session.takeBlockedSteps().empty());
    CHECK(session.activeAction().after.movables[1].dead);
    session.queueMove(MoveDirection::Left);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state() == beforeBreak);
    finishAction(session);
    CHECK(session.state().players == beforeBreak.players);
    CHECK(session.state().movables[1].dead);

    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == beforeBreak);

    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(0, 1, 1));
}

void testRedGateUnlockSurvivesLeavingLightRestoreUndoAndRestart()
{
    TEST("redGateUnlockSurvivesLeavingLightRestoreUndoAndRestart");
    Puzzle::Definition definition {
        .layers = { { ".......", ".......", "......." },
            { "       ", " QG GE ", " G     " } },
        .gates = {
            { .cell = cell(2, 1, 1), .color = { 1, 0, 0 } },
            { .cell = cell(4, 1, 1), .color = { 1, 0, 0 } },
            { .cell = cell(1, 2, 1), .color = { 0, 0, 1 } },
        },
    };
    definition.layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterRedSouth);
    definition.layers[1][2][5] = tileTypeToChar(TileType::EnemyGate);
    definition.gates.push_back({ .cell = cell(5, 2, 1), .color = { 1, 0, 0 },
        .enemyGate = true });
    const Puzzle puzzle = loadWithBeamPower(definition, "red gate checkpoint");
    GameplaySession session;
    session.reset(puzzle);
    const auto before = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.takeBlockedSteps().empty());
    CHECK(session.activeAction().after.players[0].cell == before.players[0].cell);
    CHECK(session.activeAction().after.unlockedGates ==
        std::vector<GridPosition3> { cell(2, 1, 1) });
    CHECK(session.state() == before);
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    finishAction(session);
    CHECK(session.state().players[0].cell == before.players[0].cell);
    CHECK(rules::isGateOpen(puzzle, session.state(), *puzzle.gateAt(cell(2, 1, 1))));
    const auto checkpoint = session.snapshot();
    GameplaySession restored;
    CHECK(restored.restore(puzzle, checkpoint));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == before);

    for (const auto& cells : std::vector<std::vector<GridPosition3>> {
             { cell(2, 1, 1), cell(2, 1, 1) },
             { cell(4, 1, 1), cell(2, 1, 1) },
             { cell(1, 2, 1) }, { cell(5, 2, 1) }, { cell(99, 99, 1) },
             { cell(2, 1, 1), cell(4, 1, 1) } }) {
        auto invalid = checkpoint;
        invalid.state.unlockedGates = cells;
        invalid.undoStack.back().after.unlockedGates = cells;
        GameplaySession target;
        target.reset(puzzle);
        const auto untouched = target.snapshot();
        CHECK(!target.restore(puzzle, invalid));
        CHECK(target.snapshot() == untouched);
    }
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 1, 1));
    CHECK(session.state().unlockedGates == checkpoint.state.unlockedGates);
    CHECK(rules::isGateOpen(puzzle, session.state(), *puzzle.gateAt(cell(2, 1, 1))));
    session.queueRestart();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == before);
}

void testFencedLecternRequiresAnOpenApproach()
{
    TEST("a fence stops a lectern bump only from the closed side");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "..", ".." }, { "CT", "  " } },
        .fences = { { cell(0, 0, 1), TileType::FenceEast } },
    }, "fenced lectern");
    GameplaySession session;
    session.reset(puzzle);
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(!session.readingLectern());
    CHECK(session.playerMoveCount() == 0);
    for (const auto direction : { MoveDirection::Down, MoveDirection::Right }) {
        session.queueMove(direction);
        CHECK(session.tryStartNextAction(puzzle, {}));
        finishAction(session);
    }
    session.queueMove(MoveDirection::Up);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.readingLectern() == cell(1, 0, 1));
}

void testLongStepLecternInteractionUsesTheDestination()
{
    TEST("longStepLecternInteractionUsesTheDestination");
    for (const bool destinationBook : { false, true }) {
        std::vector<std::vector<std::string>> layers {
            { ".....", ".....", ".....", ".....", "....." },
            { "     ", "     ", " C   ", "     ", "     " },
        };
        layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterOrangeSouth);
        layers[1][2][destinationBook ? 3 : 2] = tileTypeToChar(TileType::Lectern);
        const Puzzle puzzle = loadWithBeamPower(
            { .layers = layers }, "long step lectern");
        GameplaySession session;
        session.reset(puzzle);
        const GameState before = session.state();
        session.queueMove(MoveDirection::Right);
        if (destinationBook) {
            CHECK(!session.tryStartNextAction(puzzle, {}));
            CHECK(session.readingLectern() == cell(3, 2, 1));
            CHECK(session.state() == before);
            CHECK(session.playerMoveCount() == 0);
            session.queueMove(MoveDirection::Down);
            CHECK(session.tryStartNextAction(puzzle, {}));
            CHECK(!session.readingLectern());
            finishAction(session);
            CHECK(session.state().players[0].cell == cell(1, 4, 1));
        } else {
            CHECK(session.tryStartNextAction(puzzle, {}));
            CHECK(!session.readingLectern());
            finishAction(session);
            CHECK(session.state().players[0].cell == cell(3, 2, 1));
        }
    }
}

void testPinkEndpointDoesNotReadTheLecternBeyondIt()
{
    TEST("pinkEndpointDoesNotReadTheLecternBeyondIt");
    for (const int bookX : { 2, 5 }) {
        std::vector<std::vector<std::string>> layers {
            { ".......", ".......", "......." },
            { "       ", "       ", " C     " },
        };
        layers[1][2][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
        layers[1][2][bookX] = tileTypeToChar(TileType::Lectern);
        const Puzzle puzzle = loadWithBeamPower({ .layers = layers }, "pink lectern endpoint");
        GameplaySession session;
        session.reset(puzzle);
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(puzzle, {}) == (bookX == 5));
        CHECK(!session.readingLectern());
        if (bookX == 5) finishAction(session);
        const auto endpoint = session.state();
        CHECK(endpoint.players[0].cell == cell(bookX - 1, 2, 1));
        session.queueMove(MoveDirection::Right);
        CHECK(!session.tryStartNextAction(puzzle, {}));
        CHECK(!session.readingLectern());
        CHECK(session.state() == endpoint);
        // Leaving the beam through its side remains an ordinary local step.
        session.queueMove(MoveDirection::Up);
        CHECK(session.tryStartNextAction(puzzle, {}));
        finishAction(session);
        CHECK(session.state().players[0].cell == cell(bookX - 1, 1, 1));
    }
}

void testOrangeBlockedReportsNameTheLongStepsDestination()
{
    TEST("orangeBlockedReportsNameTheLongStepsDestination");
    for (const bool sharedCopyMoves : { false, true }) {
        std::vector<std::vector<std::string>> layers {
            { ".......", ".......", ".......", "......." },
            { "       ", " C #   ", "       ", "       " },
        };
        layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterOrangeSouth);
        // Out of the light, so that it only takes one step.
        if (sharedCopyMoves) layers[1][3][4] = tileTypeToChar(TileType::Player);
        const Puzzle puzzle = loadWithBeamPower({ .layers = layers }, "orange blocked reports");
        GameState initial = rules::initialState(puzzle);
        const EntityId controller = initial.players[0].controller;
        if (sharedCopyMoves) initial.players.back().controller = controller;
        GameplaySession session;
        session.resetToState(initial, controller);
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(puzzle, {}) == sharedCopyMoves);
        const auto blocked = session.takeBlockedSteps();
        CHECK(blocked.size() == 1);
        if (blocked.size() == 1) {
            CHECK(blocked[0].player == initial.players[0].id);
            CHECK(!blocked[0].teleportDestination);
            CHECK(blocked[0].strideDestination == cell(3, 1, 1));
        }
    }
}

void testPinkBlockedReportsIdentifyTheHeroAndAttemptedEndpoint()
{
    TEST("pinkBlockedReportsIdentifyTheHeroAndAttemptedEndpoint");
    for (const bool sharedCopyMoves : { false, true }) {
        std::vector<std::vector<std::string>> layers {
            { ".........", ".........", ".........", ".........", "........." },
            { "         ", "  C   CR ", "         ", "         ", "         " },
        };
        layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
        if (sharedCopyMoves) layers[1][3][2] = tileTypeToChar(TileType::Player);
        const Puzzle puzzle = loadWithBeamPower({ .layers = layers }, "pink blocked reports");
        GameState initial = rules::initialState(puzzle);
        initial.players[0].character = CharacterType::Knight;
        const EntityId controller = initial.players[0].controller;
        if (sharedCopyMoves) initial.players.back().controller = controller;
        GameplaySession session;
        session.resetToState(initial, controller);
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(puzzle, {}) == sharedCopyMoves);
        const auto blocked = session.takeBlockedSteps();
        CHECK(blocked.size() == 1);
        if (blocked.size() == 1) {
            CHECK(blocked[0].controller == controller);
            CHECK(blocked[0].player == initial.players[0].id);
            CHECK(blocked[0].direction == MoveDirection::Right);
            CHECK(blocked[0].pressed);
            CHECK(blocked[0].teleportDestination == cell(6, 1, 1));
        }
        CHECK(session.takeBlockedSteps().empty());
        if (sharedCopyMoves) {
            CHECK(session.activeAction().after.players[0].cell == cell(2, 1, 1));
            CHECK(session.activeAction().after.players.back().cell == cell(3, 3, 1));
            finishAction(session);
            CHECK(session.state().players[0].cell == cell(2, 1, 1));
            CHECK(session.state().players.back().cell == cell(3, 3, 1));
            CHECK(session.playerMoveCount() == 1);
        } else {
            CHECK(session.state() == initial);
            CHECK(session.playerMoveCount() == 0);
            const GameplaySession::Controls held { .horizontalMove = MoveDirection::Right };
            for (int repeat = 0; repeat < 8; ++repeat) {
                CHECK(!session.tryStartNextAction(puzzle, held));
            }
            const auto repeated = session.takeBlockedSteps();
            CHECK(repeated.size() == 1);
            if (repeated.size() == 1) {
                CHECK(repeated[0].player == initial.players[0].id);
                CHECK(!repeated[0].pressed);
                CHECK(repeated[0].teleportDestination == cell(6, 1, 1));
            }
        }
    }
}

void testActivateButtonsAndMirrorsIsOneUndoableRestorableAction()
{
    TEST("activateButtonsAndMirrorsIsOneUndoableRestorableAction");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "...........", "...........", "...........", "...........", "..........." },
            { "  Q     K  ", "           ", "  1     2  ", "           ", "     G     " },
        },
        .gates = { { .cell = cell(5, 4, 1),
                     .pressurePlates = { cell(2, 0, 1), cell(8, 0, 1) } } },
        .plates = { { cell(2, 0, 1), TileType::Button },
                    { cell(8, 0, 1), TileType::Button } },
    }, "session simultaneous Activate");
    GameplaySession session;
    session.reset(puzzle);
    const GameState before = session.state();
    session.queueActivate();
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    CHECK(session.activeAction().after.activeButtons.empty());
    CHECK(session.inFlight().front().pulsedButtons.size() == 2);
    CHECK(session.activeAction().after.players[0].cell == cell(0, 2, 1));
    CHECK(session.activeAction().after.players[1].cell == cell(10, 2, 1));
    finishAction(session);
    const GameState pressed = session.state();
    CHECK(session.undoCount() == 1);
    CHECK(session.mirrorActivationSequence() == 1);
    CHECK(session.playerMoveCount() == 0);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == pressed);
    session.queueMove(MoveDirection::Down);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().activeButtons.empty());
    CHECK(!rules::isGateOpen(puzzle, session.state(), puzzle.gates()[0]));
    CHECK(restored.restore(puzzle, session.snapshot()));
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == pressed);
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == before);

    // A button-only activation still creates a saveable action without
    // emitting mirror-specific particles or sounds.
    const Puzzle buttonOnly = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "Q  G" } },
        .gates = { { .cell = cell(3, 0, 1),
                     .pressurePlates = { cell(0, 0, 1) } } },
        .plates = { { cell(0, 0, 1), TileType::Button } },
    }, "button only Activate");
    session.reset(buttonOnly);
    session.queueActivate();
    CHECK(session.tryStartNextAction(buttonOnly, {}));
    finishAction(session);
    CHECK(session.mirrorActivationSequence() == 0);
    CHECK(session.state().activeButtons.empty());
    CHECK(restored.restore(buttonOnly, session.snapshot()));
    session.queueActivate();
    CHECK(session.tryStartNextAction(buttonOnly, {}));
    finishAction(session);
    CHECK(session.undoCount() == 2);
    CHECK(restored.restore(buttonOnly, session.snapshot()));
}

void testLeverStateCommitsRestoresUndoesAndRestarts()
{
    TEST("leverStateCommitsRestoresUndoesAndRestarts");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "Q  G" } },
        .gates = { { .cell = cell(3, 0, 1),
                     .pressurePlates = { cell(0, 0, 1) } } },
        .plates = { { cell(0, 0, 1), TileType::LeverEast } },
    }, "lever session");
    GameplaySession session;
    session.reset(puzzle);
    const GameState before = session.state();
    session.queueActivate();
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.state() == before);
    CHECK(session.activeAction().after.activeLevers.size() == 1);
    finishAction(session);
    const GameState on = session.state();
    CHECK(rules::isGateOpen(puzzle, on, puzzle.gates()[0]));
    CHECK(session.mirrorActivationSequence() == 0);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == on);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().activeLevers == on.activeLevers);
    CHECK(restored.restore(puzzle, session.snapshot()));
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == on);
    session.queueActivate();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().activeLevers.empty());
    CHECK(restored.restore(puzzle, session.snapshot()));
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == on);
    session.queueRestart();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == before);
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == on);
    CHECK(restored.restore(puzzle, session.snapshot()));
}

void testAuthoredHeroesMoveIndependentlyAndCycleInPlacementOrder()
{
    TEST("authoredHeroesMoveIndependentlyAndCycleInPlacementOrder");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", "....." },
        { "Q    ", "K    ", "Q    " },
    });
    GameplaySession session;
    session.reset(puzzle);

    CHECK(session.state().players.size() == 3);
    CHECK(session.activeHeroController() ==
        session.state().players[0].controller);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(session.state().players[1].cell == cell(0, 1, 1));
    CHECK(session.state().players[2].cell == cell(0, 2, 1));

    session.cycleActiveHero();
    CHECK(session.activeHeroController() ==
        session.state().players[1].controller);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(session.state().players[1].cell == cell(1, 1, 1));
    CHECK(session.state().players[2].cell == cell(0, 2, 1));

    session.cycleActiveHero();
    CHECK(session.activeHeroController() ==
        session.state().players[2].controller);
    session.cycleActiveHero();
    CHECK(session.activeHeroController() ==
        session.state().players[0].controller);
}

void testBardSingsOnlyWhileSheIsPlayed()
{
    TEST("bardSingsOnlyWhileSheIsPlayed");
    const Puzzle puzzle = makePuzzle({ { "......", "......", "......" }, { ">>>>  ", "B     ", " R   K" } });
    const auto ride = [&](bool playBard) {
        GameplaySession session;
        session.reset(puzzle);
        // She steps onto the belt, and the rock comes along.
        session.queueMove(MoveDirection::Up);
        CHECK(session.tryStartNextAction(puzzle, {}));
        finishAction(session);
        CHECK(session.state().players[0].cell == cell(0, 0, 1));
        CHECK(session.state().movables[0].cell == cell(1, 1, 1));
        if (!playBard) session.cycleActiveHero();
        CHECK(session.activeHeroCharacter() == (playBard ? CharacterType::Bard : CharacterType::Knight));
        CHECK(session.tryStartNextAction(puzzle, {}));
        finishAction(session);
        CHECK(session.state().players[0].cell == cell(1, 0, 1));
        CHECK(session.state().movables[0].cell == cell(playBard ? 2 : 1, 1, 1));
        // A save with that ride in its history is a valid one either way.
        GameplaySession restored;
        CHECK(restored.restore(puzzle, session.snapshot()));
        return session;
    };
    (void)ride(true);
    // Once she is played again, the next ride takes the rock along.
    GameplaySession session = ride(false);
    session.cycleActiveHero();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    CHECK(session.state().movables[0].cell == cell(2, 1, 1));
}

void testActiveHeroCharacterFollowsSelectionAndCopies()
{
    TEST("activeHeroCharacterFollowsSelectionAndCopies");
    const Puzzle puzzle = makePuzzle({ { "....." }, { "QB K " } });
    GameplaySession session;
    session.reset(puzzle);
    CHECK(session.activeHeroCharacter() == CharacterType::Rogue);
    session.cycleActiveHero();
    CHECK(session.activeHeroCharacter() == CharacterType::Bard);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.activeHeroCharacter() == CharacterType::Bard);
    session.cycleActiveHero();
    CHECK(session.activeHeroCharacter() == CharacterType::Knight);
    session.cycleActiveHero();
    CHECK(session.activeHeroCharacter() == CharacterType::Rogue);

    auto state = session.state();
    const auto controller = state.players[1].controller;
    auto copy = state.players[1];
    copy.id = 10000;
    copy.cell = cell(4, 0, 1);
    state.players[1].dead = true;
    state.players.push_back(copy);
    session.resetToState(state, controller);
    CHECK(session.activeHeroCharacter() == CharacterType::Bard);
    state.players.back().dead = true;
    session.resetToState(state, controller);
    CHECK(!session.activeHeroCharacter());
}

void testKnightInterceptsTurretWithClericProtectionThroughUndoAndRestore()
{
    TEST("Knight intercepts a turret beside Cleric through planning, undo and checkpoint restore");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { ".....", "....." }, { "e  C ", "  K  " } },
        .character = CharacterType::Cleric,
    }, "Cleric intercept session");
    GameplaySession session;
    session.reset(puzzle);
    session.cycleActiveHero();
    CHECK(session.activeHeroCharacter() == CharacterType::Knight);
    const auto before = session.state();
    session.queueMove(MoveDirection::Up);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(!session.projectedState().players[1].dead);
    session.advanceActiveAction(session.activeActionDuration());
    const auto shots = session.takeReadyTurretShots();
    CHECK(shots.size() == 1);
    if (!shots.empty()) CHECK(shots[0].shot.target.id == before.players[1].id);
    session.completeActiveAction();
    CHECK(session.state().players[1].cell == cell(2, 0, 1));
    CHECK(!session.state().players[1].dead);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == before);
}

void testKnightPushesProtectedClericOverGapWithUndoAndRestore()
{
    TEST("Knight pushes a protected Cleric past the board with correct history and checkpoint restore");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "....   ..." }, { "e KC      " } },
        .character = CharacterType::Cleric,
    }, "Cleric shared gravity shove");
    GameplaySession session;
    session.reset(puzzle);
    const auto before = session.state();
    CHECK(session.activeHeroCharacter() == CharacterType::Knight);
    constexpr int pushes = 12;
    for (int step = 1; step <= pushes; ++step) {
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(puzzle, {}));
        CHECK(session.activeAction().playerPushing);
        CHECK(session.projectedState().players[1].cell == cell(3 + step, 0, 1));
        CHECK(!session.projectedState().players[1].dead);
        finishAction(session);
    }
    CHECK(session.state().players[0].cell == cell(2 + pushes, 0, 1));
    CHECK(session.state().players[1].cell == cell(3 + pushes, 0, 1));
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    for (int step = 0; step < pushes; ++step) {
        session.queueUndo();
        CHECK(session.tryStartNextAction(puzzle, {}));
        finishAction(session);
    }
    CHECK(session.state() == before);
}

void testPaladinPushesFloatingClericOverWater()
{
    TEST("Paladin pushes a directly threatened Cleric over water through planning and undo");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "....W....." }, { "  QC     w" } },
        .character = CharacterType::Cleric,
    }, "Cleric water shove session");
    GameplaySession session;
    session.reset(puzzle);
    CHECK(session.activeHeroCharacter() == CharacterType::Rogue);
    const auto before = session.state();
    CHECK(rules::clericGravityProtection(puzzle, before)[1]);

    session.queueMove(MoveDirection::Right);
    const bool started = session.tryStartNextAction(puzzle, {});
    CHECK(started);
    if (!started) return;
    const auto& action = session.activeAction();
    CHECK(action.playerPushing);
    CHECK(action.after.players[0].cell == cell(3, 0, 1));
    CHECK(action.after.players[1].cell == cell(4, 0, 1));
    CHECK(!action.after.players[1].dead);
    CHECK(!action.after.players[1].drowned);
    CHECK(rules::clericGravityProtection(puzzle, action.after)[1]);
    finishAction(session);

    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    const bool undoStarted = restored.tryStartNextAction(puzzle, {});
    CHECK(undoStarted);
    if (!undoStarted) return;
    finishAction(restored);
    CHECK(restored.state() == before);
}

void testPushMetadata()
{
    TEST("pushMetadata");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { " CR  " },
    });
    GameplaySession session;
    session.reset(puzzle);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().playerPushing);
    CHECK(session.activeAction().after.players[0].cell == cell(2, 0, 1));
    CHECK(session.activeAction().after.movables[0].cell == cell(3, 0, 1));
}

void testPushedRockCarriesStackThroughCommitRestoreAndUndo()
{
    TEST("pushedRockCarriesStackThroughCommitRestoreAndUndo");
    const Puzzle puzzle = makePuzzle({ { "....." }, { "CR   " },
        { " R   " }, { " C   " } });
    GameplaySession session;
    session.reset(puzzle);
    const GameState initial = session.state();

    for (int x = 2; x <= 3; ++x) {
        session.queueMove(MoveDirection::Right);
        const bool started = session.tryStartNextAction(puzzle, {});
        CHECK(started);
        if (!started) return;
        CHECK(session.inFlight().size() == 1);
        CHECK(session.activeAction().playerPushing);
        CHECK(session.activeAction().after.players[0].cell == cell(x - 1, 0, 1));
        CHECK(session.activeAction().after.movables[0].cell == cell(x, 0, 1));
        CHECK(session.activeAction().after.movables[1].cell == cell(x, 0, 2));
        CHECK(session.activeAction().after.players[1].cell == cell(x, 0, 3));
        CHECK(session.state().movables[0].cell == cell(x - 1, 0, 1));
        CHECK(session.state().players[1].cell == cell(x - 1, 0, 3));
        finishAction(session);
        CHECK(session.state().movables[0].cell == cell(x, 0, 1));
        CHECK(session.state().movables[1].cell == cell(x, 0, 2));
        CHECK(session.state().players[1].cell == cell(x, 0, 3));
        CHECK(!rules::anyPlayerDead(session.state()));
    }
    CHECK(session.playerMoveCount() == 2);
    CHECK(session.undoCount() == 2);

    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    for (int x = 2; x >= 1; --x) {
        restored.queueUndo();
        const bool started = restored.tryStartNextAction(puzzle, {});
        CHECK(started);
        if (!started) return;
        CHECK(restored.activeAction().reversed);
        finishAction(restored);
        CHECK(restored.state().movables[0].cell == cell(x, 0, 1));
        CHECK(restored.state().movables[1].cell == cell(x, 0, 2));
        CHECK(restored.state().players[1].cell == cell(x, 0, 3));
    }
    CHECK(restored.state() == initial);
    CHECK(restored.playerMoveCount() == 0);
}

void testPaladinCanShoveClericFromBankToBank()
{
    TEST("Paladin can shove a protected Cleric from solid ground across a gap");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { ".....   .." }, { "e QC      " } },
        .character = CharacterType::Cleric,
    }, "Cleric bank to bank");
    GameplaySession session;
    session.reset(puzzle);
    const auto before = session.state();
    CHECK(session.activeHeroCharacter() == CharacterType::Rogue);

    for (int step = 1; step <= 6; ++step) {
        session.queueMove(MoveDirection::Right);
        const bool started = session.tryStartNextAction(puzzle, {});
        CHECK(started);
        if (!started) return;
        CHECK(session.activeAction().playerPushing);
        finishAction(session);
        CHECK(session.state().players[0].cell == cell(2 + step, 0, 1));
        CHECK(session.state().players[1].cell == cell(3 + step, 0, 1));
        CHECK(!rules::anyPlayerDead(session.state()));
    }

    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    for (int step = 0; step < 6; ++step) {
        restored.queueUndo();
        const bool started = restored.tryStartNextAction(puzzle, {});
        CHECK(started);
        if (!started) return;
        finishAction(restored);
    }
    CHECK(restored.state() == before);
}

void testPaladinShovesKnightThroughPlanningAndUndo()
{
    TEST("Paladin shoves a Knight it does not control, through planning, undo and restore");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "QK   #" } },
    }, "Paladin shoves Knight");
    GameplaySession session;
    session.reset(puzzle);
    const auto before = session.state();
    CHECK(session.activeHeroCharacter() == CharacterType::Rogue);
    CHECK(before.players[1].character == CharacterType::Knight);

    for (int step = 1; step <= 3; ++step) {
        session.queueMove(MoveDirection::Right);
        const bool started = session.tryStartNextAction(puzzle, {});
        CHECK(started);
        if (!started) return;
        CHECK(session.activeAction().playerPushing);
        finishAction(session);
        CHECK(session.state().players[0].cell == cell(step, 0, 1));
        CHECK(session.state().players[1].cell == cell(1 + step, 0, 1));
    }
    // The Knight is against the wall now: one hero and nowhere for it to go.
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.state().players[0].cell == cell(3, 0, 1));

    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    for (int step = 0; step < 3; ++step) {
        restored.queueUndo();
        const bool started = restored.tryStartNextAction(puzzle, {});
        CHECK(started);
        if (!started) return;
        finishAction(restored);
    }
    CHECK(restored.state() == before);
}

void testUndoRoundTrip()
{
    TEST("undoRoundTrip");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { " C  " },
    });
    GameplaySession session;
    session.reset(puzzle);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.setActiveActionPresentation({
        .durationSeconds = 0.4f,
        .animations = {
            {
                .target = {
                    EntityKind::Player,
                    session.activeAction().before.players[0].id,
                },
                .initialUse = AnimationUse::PlayerIdle,
                .segments = {},
            },
        },
    });
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));

    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().reversed);
    CHECK(session.activeAction().facingDirection == MoveDirection::Right);
    CHECK(session.activeAction().presentation.animations.size() == 1);
    CHECK(session.activeActionDuration() == 0.4f);
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(session.completedActionCount() == 2);
}

void testElevatorRideCommitsUndoesAndRestores()
{
    TEST("elevatorRideCommitsUndoesAndRestores");
    // Activate on the lift at layer 1 carries the hero to layer 3.
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "......" },
            { "  C =." },
            { "     ." },
            { "      " },
        },
        .elevators = { Puzzle::Elevator {
            .cell = { 4, 0, 1 },
            .levels = { 1, 3 },
        } },
    }, "elevator session");
    GameplaySession session;
    session.reset(puzzle);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(4, 0, 1));
    CHECK(session.state().elevators[0].cell == cell(4, 0, 1));
    CHECK(!session.tryStartNextAction(puzzle, {})); // It waits for the key.
    session.queueActivate();
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().after.elevators[0].cell == cell(4, 0, 3));
    finishAction(session);
    CHECK(session.state().elevators[0].cell == cell(4, 0, 3));
    CHECK(session.state().elevators[0].phase == 1);
    CHECK(session.state().players[0].cell == cell(4, 0, 3));

    // A checkpoint of the ride replays and restores.
    const GameplaySession::Snapshot snapshot = session.snapshot();
    GameplaySession restored;
    CHECK(restored.restore(puzzle, snapshot));
    CHECK(restored.state() == session.state());

    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().elevators[0].cell == cell(4, 0, 1));
    CHECK(session.state().elevators[0].phase == 0);
    CHECK(session.state().players[0].cell == cell(4, 0, 1));
}

void testCompletedActionTelemetryTracksLongUndoLoop()
{
    TEST("completedActionTelemetryTracksLongUndoLoop");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { " C  " },
    });
    const GameState initialState = rules::initialState(puzzle);
    GameplaySession session;
    session.reset(puzzle);

    constexpr std::size_t pairCount = 1000;
    for (std::size_t pair = 0; pair < pairCount; ++pair) {
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(puzzle, {}));
        finishAction(session);

        session.queueUndo();
        CHECK(session.tryStartNextAction(puzzle, {}));
        finishAction(session);
    }

    CHECK(session.completedActionCount() == pairCount * 2);
    CHECK(session.undoCount() == 0);
    CHECK(session.playerMoveCount() == 0);
    CHECK(session.state() == initialState);

    session.reset(puzzle);
    CHECK(session.completedActionCount() == 0);
}

void testContiguousUndoWalksOriginalHistory()
{
    TEST("contiguousUndoWalksOriginalHistory");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { " C   " },
    });
    GameplaySession session;
    session.reset(puzzle);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(3, 0, 1));

    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));

    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));

    session.queueUndo();
    CHECK(!session.tryStartNextAction(puzzle, {}));
}

void testRestart()
{
    TEST("restart");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { " C  " },
    });
    GameplaySession session;
    session.reset(puzzle);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);

    session.queueRestart();
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().after == rules::initialState(puzzle));
    finishAction(session);
    CHECK(session.state() == rules::initialState(puzzle));
}

void testUndoPausesAutomaticMotion()
{
    TEST("undoPausesAutomaticMotion");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { " C>  " },
    });
    GameplaySession session;
    session.reset(puzzle);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));

    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(3, 0, 1));

    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    CHECK(!session.tryStartNextAction(puzzle, {}));
}

void testActionTimingClampsAndIgnoresNegativeDelta()
{
    TEST("actionTimingClampsAndIgnoresNegativeDelta");
    const Puzzle puzzle = makePuzzle({
        { "..." },
        { "C  " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.25f);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));

    CHECK(session.activeActionRemainingSeconds() == 0.25f);
    session.advanceActiveAction(-1.0f);
    CHECK(session.activeActionRemainingSeconds() == 0.25f);
    session.advanceActiveAction(10.0f);
    CHECK(session.activeActionRemainingSeconds() == 0.0f);
    CHECK(session.activeActionComplete());
    session.completeActiveAction();
    const std::size_t completedActionCount = session.completedActionCount();
    session.completeActiveAction();
    CHECK(session.completedActionCount() == completedActionCount);
}

void testQueuedCommandsWaitForActiveAction()
{
    TEST("queuedCommandsWaitForActiveAction");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "C   " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));

    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
}

void testBlockedQueuedCommandDoesNotStarveNextCommand()
{
    TEST("blockedQueuedCommandDoesNotStarveNextCommand");
    const Puzzle puzzle = makePuzzle({
        { "...", "..." },
        { "#  ", "C  " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.queueMove(MoveDirection::Up);
    session.queueMove(MoveDirection::Right);

    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().after.players[0].cell == cell(1, 1, 1));
}

void testDeadPlayerDiscardsCommandsUntilUndo()
{
    TEST("deadPlayerDiscardsCommandsUntilUndo");
    const Puzzle puzzle = makePuzzle({
        { "..W" },
        { "C> " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(!session.state().players[0].dead);

    // The conveyor carries the player into water as a separate action.
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    finishFalls(session, puzzle);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    CHECK(session.state().players[0].dead);

    session.queueRestart();
    session.queueMove(MoveDirection::Left);
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().reversed);
    finishAction(session);
    CHECK(!session.state().players[0].dead);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
}

void testHeroesDoNotWalkToTheirDeathAndUndoOneThatWasCarried()
{
    TEST("a walk into water or the void is no move, and a hero carried there comes back");
    for (const bool water : { false, true }) {
        const auto open = makePuzzle({ { water ? ".W." : ". ." }, { "C  " } });
        GameplaySession session;
        session.reset(open);
        const auto start = session.state();
        session.queueMove(MoveDirection::Right);
        CHECK(!session.tryStartNextAction(open, {}));
        CHECK(session.state() == start);
        CHECK(session.playerMoveCount() == 0 && session.undoCount() == 0);

        const auto belt = makePuzzle({ { water ? "..W." : ".. ." }, { "C>  " } });
        session.reset(belt);
        const auto before = session.state();
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(belt, {}));
        finishAction(session);
        CHECK(session.tryStartNextAction(belt, {}));
        finishAction(session);
        finishFalls(session, belt);
        CHECK(session.playerMoveCount() == 1);
        CHECK(session.state().players[0].dead);
        CHECK(session.state().players[0].drowned == water);

        GameplaySession restored;
        CHECK(restored.restore(belt, session.snapshot()));
        CHECK(restored.state() == session.state());
        while (restored.undoCount() > 0) {
            restored.queueUndo();
            CHECK(restored.tryStartNextAction(belt, {}));
            if (!restored.moving()) return;
            finishAction(restored);
        }
        CHECK(restored.state() == before);
        CHECK(restored.playerMoveCount() == 0);
    }
}

void testReflectedPinkEndpointPersistsAndUndoes()
{
    TEST("reflectedPinkEndpointPersistsAndUndoes");
    for (const bool open : { false, true }) {
        std::vector<std::vector<std::string>> layers(
            2, std::vector<std::string>(7, std::string(9, ' ')));
        layers[0] = std::vector<std::string>(7, std::string(9, '.'));
        layers[1][1][2] = tileTypeToChar(TileType::Player);
        layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
        layers[1][1][6] = tileTypeToChar(TileType::PlainMirrorSouthWest);
        layers[1][5][6] = tileTypeToChar(TileType::PlainMirrorNorthWest);
        layers[1][5][3] = tileTypeToChar(TileType::PlainMirrorNorthEast);
        if (!open) layers[1][2][3] = tileTypeToChar(TileType::Rock);
        const Puzzle puzzle = loadWithBeamPower({ .layers = layers }, "reflected pink save");
        GameplaySession session;
        session.reset(puzzle);
        const GameState before = session.state();
        session.queueMove(MoveDirection::Right);
        const bool started = session.tryStartNextAction(puzzle, {});
        CHECK(started);
        if (!started) continue;
        finishAction(session);
        // Where nothing stops the light it carries the hero off the board.
        CHECK(session.state().players[0].cell == cell(3, open ? -1 : 3, open ? 0 : 1));
        CHECK(session.state().players[0].dead == open);
        CHECK(session.playerMoveCount() == 1);
        PlayerProfile profile;
        profile.overworldCheckpoint = PlayerProfile::OverworldCheckpoint {
            .activeScreen = 1, .session = session.snapshot(),
        };
        const auto decoded = decodePlayerProfile(profile.serialize(ProfileSections::ProgressOnly));
        CHECK(decoded.overworldCheckpoint.has_value());
        if (!decoded.overworldCheckpoint) continue;
        GameplaySession restored;
        CHECK(restored.restore(puzzle, decoded.overworldCheckpoint->session));
        CHECK(restored.state() == session.state());
        restored.queueUndo();
        const bool undoStarted = restored.tryStartNextAction(puzzle, {});
        CHECK(undoStarted);
        if (!undoStarted) continue;
        finishAction(restored);
        CHECK(restored.state() == before);
        CHECK(restored.playerMoveCount() == 0);
    }
}

void testReflectedPinkRejectionReportsTheFinalEndpoint()
{
    TEST("reflectedPinkRejectionReportsTheFinalEndpoint");
    for (const bool occupied : { false, true }) {
        std::vector<std::vector<std::string>> layers(
            2, std::vector<std::string>(7, std::string(9, ' ')));
        layers[0] = std::vector<std::string>(7, std::string(9, '.'));
        layers[1][1][2] = tileTypeToChar(TileType::Player);
        layers[1][3][3] = tileTypeToChar(occupied ? TileType::Player : TileType::Wall);
        layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
        layers[1][1][6] = tileTypeToChar(TileType::PlainMirrorSouthWest);
        layers[1][5][6] = tileTypeToChar(TileType::PlainMirrorNorthWest);
        layers[1][5][3] = tileTypeToChar(TileType::PlainMirrorNorthEast);
        layers[1][2][3] = tileTypeToChar(TileType::Rock);
        const Puzzle puzzle = loadWithBeamPower({ .layers = layers }, "reflected pink blocked report");
        GameplaySession session;
        session.reset(puzzle);
        const GameState before = session.state();
        session.queueMove(MoveDirection::Right);
        CHECK(!session.tryStartNextAction(puzzle, {}));
        CHECK(session.state() == before);
        CHECK(session.playerMoveCount() == 0);
        const auto blocked = session.takeBlockedSteps();
        CHECK(blocked.size() == 1);
        if (blocked.size() != 1) continue;
        CHECK(blocked.front().player == before.players[0].id);
        CHECK(blocked.front().direction == MoveDirection::Right);
        CHECK(blocked.front().teleportDestination == cell(3, 3, 1));
    }
}

void testPinkOpenEndpointDeathPersistsAndUndoesOutsideTheScreen()
{
    TEST("pinkOpenEndpointDeathPersistsAndUndoesOutsideTheScreen");
    for (const bool left : { false, true }) {
        std::vector<std::vector<std::string>> layers { { "......." }, { "  C    " } };
        layers[1][0][left ? 6 : 0] = tileTypeToChar(
            left ? TileType::BeamEmitterPinkWest : TileType::BeamEmitterPinkEast);
        const Puzzle puzzle = loadWithBeamPower({ .layers = layers }, "pink open endpoint save");
        GameplaySession session;
        session.reset(puzzle);
        const GameState before = session.state();
        session.queueMove(left ? MoveDirection::Left : MoveDirection::Right);
        const bool started = session.tryStartNextAction(puzzle, {});
        CHECK(started);
        if (!started) continue;
        finishAction(session);
        CHECK(session.playerMoveCount() == 1);
        CHECK(session.state().players[0].cell == cell(left ? -1 : 7, 0, 0));
        CHECK(session.state().players[0].dead);
        CHECK(!session.state().players[0].drowned);
        PlayerProfile profile;
        profile.overworldCheckpoint = PlayerProfile::OverworldCheckpoint {
            .activeScreen = 1,
            .session = session.snapshot(),
        };
        const auto decoded = decodePlayerProfile(profile.serialize(ProfileSections::ProgressOnly));
        CHECK(decoded.overworldCheckpoint.has_value());
        if (!decoded.overworldCheckpoint) continue;
        GameplaySession restored;
        CHECK(restored.restore(puzzle, decoded.overworldCheckpoint->session));
        CHECK(restored.state() == session.state());
        restored.queueUndo();
        const bool undoStarted = restored.tryStartNextAction(puzzle, {});
        CHECK(undoStarted);
        if (!undoStarted) continue;
        finishAction(restored);
        CHECK(restored.state() == before);
        CHECK(restored.playerMoveCount() == 0);
    }
}

void testRestartCanBeUndone()
{
    TEST("restartCanBeUndone");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "C   " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    const GameState moved = session.state();

    session.queueRestart();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == rules::initialState(puzzle));

    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == moved);
}

void testNewMoveAfterUndoCreatesCleanHistoryBranch()
{
    TEST("newMoveAfterUndoCreatesCleanHistoryBranch");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { " C   " },
    });
    GameplaySession session;
    session.reset(puzzle);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(3, 0, 1));

    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));

    session.queueMove(MoveDirection::Left);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));

    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    session.queueUndo();
    CHECK(!session.tryStartNextAction(puzzle, {}));
}

void testPlayerMoveCountTracksUndoAndRestart()
{
    TEST("playerMoveCountTracksUndoAndRestart");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { " C   " },
    });
    GameplaySession session;
    session.reset(puzzle);
    CHECK(session.playerMoveCount() == 0);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.playerMoveCount() == 1);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.playerMoveCount() == 2);

    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.playerMoveCount() == 1);

    session.queueRestart();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.playerMoveCount() == 0);

    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.playerMoveCount() == 1);
}

void testSnapshotRestoresExactStateAndUndoStack()
{
    TEST("snapshotRestoresExactStateAndUndoStack");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { " C   " },
    });
    GameplaySession original;
    original.reset(puzzle);
    original.queueMove(MoveDirection::Right);
    CHECK(original.tryStartNextAction(puzzle, {}));
    finishAction(original);
    original.queueMove(MoveDirection::Right);
    CHECK(original.tryStartNextAction(puzzle, {}));
    finishAction(original);

    const GameplaySession::Snapshot saved = original.snapshot();
    CHECK(saved.undoStack.size() == 2);
    CHECK(saved.state.players[0].cell == cell(3, 0, 1));
    CHECK(saved.playerMoveCount == 2);

    GameplaySession restored;
    CHECK(restored.restore(puzzle, saved));
    CHECK(restored.snapshot() == saved);
    CHECK(restored.undoCount() == 2);
    CHECK(restored.completedActionCount() == 0);

    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state().players[0].cell == cell(2, 0, 1));
    CHECK(restored.playerMoveCount() == 1);
    CHECK(restored.undoCount() == 1);
    CHECK(restored.completedActionCount() == 1);
}

void testCheckpointKeepsAUsableHeroAfterCrystallization()
{
    TEST("checkpointKeepsAUsableHeroAfterCrystallization");
    const Puzzle puzzle = Puzzle::loadFromLines({
        "@ranger {\"cell\":[0,0,1]}",
        "@druid {\"cell\":[1,0,1]}",
        "@layer 0", "...",
        "@layer 1", "CC ",
    }, "crystallized hero selection");
    GameplaySession original;
    original.reset(puzzle);
    const EntityId ranger = original.activeHeroController();
    original.cycleActiveHero();
    const EntityId druid = original.activeHeroController();
    original.queueMove(MoveDirection::Left);
    original.cycleActiveHero();
    CHECK(original.activeHeroController() == ranger);
    CHECK(original.tryStartNextAction(puzzle, {}));
    finishAction(original);
    const auto saved = original.snapshot();
    CHECK(saved.state.players.size() == 1);
    CHECK(original.activeHeroCharacter() == CharacterType::Druid);
    CHECK(saved.activeHeroController == druid);

    // Animation can expose the returning Ranger before the restoring action
    // commits. Saving at that boundary still captures the crystallized board.
    original.queueMove(MoveDirection::Left);
    CHECK(original.tryStartNextAction(puzzle, {}));
    original.advanceActiveAction(original.activeActionDuration());
    original.cycleActiveHero();
    CHECK(original.activeHeroController() == ranger);
    CHECK(original.snapshot() == saved);
    original.completeActiveAction();
    CHECK(original.activeHeroCharacter() == CharacterType::Ranger);

    GameplaySession restored;
    CHECK(restored.restore(puzzle, saved));
    CHECK(restored.snapshot() == saved);
    auto invalid = saved;
    invalid.activeHeroController = ranger;
    CHECK(!restored.restore(puzzle, invalid));
    invalid.activeHeroController = invalidEntityId;
    CHECK(!restored.restore(puzzle, invalid));
    CHECK(restored.snapshot() == saved);
}

void testCheckpointPreservesHeroAndCrystalFacing()
{
    TEST("checkpointPreservesHeroAndCrystalFacing");
    const Puzzle puzzle = Puzzle::loadFromLines({
        "@ranger {\"cell\":[0,0,1]}",
        "@druid {\"cell\":[2,0,1]}",
        "@layer 0", ".....",
        "@layer 1", "C C  ",
    }, "crystal facing checkpoint");
    GameplaySession original;
    original.reset(puzzle);
    original.queueMove(MoveDirection::Right);
    CHECK(original.tryStartNextAction(puzzle, {}));
    finishAction(original);
    original.cycleActiveHero();
    for (int i = 0; i < 2; ++i) {
        original.queueMove(MoveDirection::Left);
        CHECK(original.tryStartNextAction(puzzle, {}));
        finishAction(original);
    }

    const auto saved = original.snapshot();
    CHECK(saved.undoStack.size() == 3);
    if (saved.undoStack.size() != 3) return;
    const auto& crystals = saved.undoStack[1].after.movables;
    CHECK(crystals.size() == 1 && crystals.front().crystalOrigin.has_value());
    if (crystals.size() != 1 || !crystals.front().crystalOrigin) return;
    CHECK(crystals.front().crystalOrigin->facing == MoveDirection::Right);

    PlayerProfile profile;
    profile.overworldCheckpoint = PlayerProfile::OverworldCheckpoint {
        .activeScreen = 1,
        .session = saved,
    };
    const auto encoded = profile.serialize(ProfileSections::ProgressOnly);
    CHECK(encoded.find("\"facing\"") != std::string::npos);
    const auto decoded = decodePlayerProfile(encoded);
    CHECK(decoded.overworldCheckpoint.has_value());
    if (!decoded.overworldCheckpoint) return;

    GameplaySession restored;
    CHECK(restored.restore(puzzle, decoded.overworldCheckpoint->session));
    CHECK(restored.snapshot() == saved);

    auto corrupted = saved;
    corrupted.undoStack[0].after.players.front().facing = MoveDirection::Left;
    CHECK(!restored.restore(puzzle, corrupted));
    corrupted = saved;
    corrupted.undoStack[1].after.movables.front().crystalOrigin->facing = MoveDirection::Up;
    CHECK(!restored.restore(puzzle, corrupted));
    corrupted = saved;
    corrupted.undoStack[1].after.movables.front().quarterTurns = 1;
    CHECK(!restored.restore(puzzle, corrupted));
    CHECK(restored.snapshot() == saved);

    for (auto action = saved.undoStack.rbegin(); action != saved.undoStack.rend(); ++action) {
        restored.queueUndo();
        CHECK(restored.tryStartNextAction(puzzle, {}));
        finishAction(restored);
        CHECK(restored.state() == action->before);
        CHECK(restored.playerMoveCount() == action->playerMoveCountBefore);
    }
}

void testResetClearsUndoStackForNewScreen()
{
    TEST("resetClearsUndoStackForNewScreen");
    const Puzzle firstScreen = makePuzzle({
        { "...." },
        { " C  " },
    });
    const Puzzle nextScreen = makePuzzle({
        { "..." },
        { "C  " },
    });
    GameplaySession session;
    session.reset(firstScreen);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(firstScreen, {}));
    finishAction(session);
    CHECK(session.undoCount() == 1);

    session.reset(nextScreen);
    CHECK(session.undoCount() == 0);
    CHECK(session.snapshot().undoStack.empty());
    CHECK(session.state() == rules::initialState(nextScreen));
    session.queueUndo();
    CHECK(!session.tryStartNextAction(nextScreen, {}));
}

void testSnapshotRestoreAcceptsRestartHistory()
{
    TEST("snapshotRestoreAcceptsRestartHistory");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { " C  " },
    });
    GameplaySession original;
    original.reset(puzzle);
    original.queueMove(MoveDirection::Right);
    CHECK(original.tryStartNextAction(puzzle, {}));
    finishAction(original);
    const GameState moved = original.state();

    original.queueRestart();
    CHECK(original.tryStartNextAction(puzzle, {}));
    finishAction(original);
    CHECK(original.state() == rules::initialState(puzzle));

    GameplaySession restored;
    CHECK(restored.restore(puzzle, original.snapshot()));
    CHECK(restored.undoCount() == 2);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == moved);
    CHECK(restored.playerMoveCount() == 1);
}

void testInvalidSnapshotIsRejectedWithoutMutation()
{
    TEST("invalidSnapshotIsRejectedWithoutMutation");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { " C  " },
    });
    GameplaySession source;
    source.reset(puzzle);
    source.queueMove(MoveDirection::Right);
    CHECK(source.tryStartNextAction(puzzle, {}));
    finishAction(source);

    GameplaySession::Snapshot corrupted = source.snapshot();
    corrupted.undoStack.front().before.players[0].cell.x += 1;

    GameplaySession target;
    target.reset(puzzle);
    const GameplaySession::Snapshot beforeRestore = target.snapshot();
    CHECK(!target.restore(puzzle, corrupted));
    CHECK(target.snapshot() == beforeRestore);

    corrupted = source.snapshot();
    corrupted.undoStack.front().after.players[0].cell.x += 10;
    corrupted.state = corrupted.undoStack.front().after;
    CHECK(!target.restore(puzzle, corrupted));
    CHECK(target.snapshot() == beforeRestore);
}

void testCyclicSlideSnapshotRestoresReachableEndpointAndRejectsUnreachableEndpoint()
{
    TEST("cyclicSlideSnapshotRestoresReachableEndpointAndRejectsUnreachableEndpoint");
    Puzzle::Definition definition {
        .layers = { { ".....", "....." }, { "     ", "     " } },
        .portals = {
            { cell(0, 0, 1), { 1, 0, 0 } },
            { cell(4, 0, 1), { 1, 0, 0 } },
        },
    };
    definition.layers[1][0][0] = tileTypeToChar(TileType::PortalWest);
    definition.layers[1][0][4] = tileTypeToChar(TileType::PortalEast);
    definition.layers[1][0][1] = tileTypeToChar(TileType::Ice);
    definition.layers[1][1][0] = tileTypeToChar(TileType::Bard);
    const Puzzle puzzle = Puzzle::loadFromDefinition(definition, "cyclic slide checkpoint");
    const GameState initial = rules::initialState(puzzle);
    const GameState first = rules::step(puzzle, initial, MoveDirection::Right);
    const GameState reachable = rules::step(puzzle, first, std::nullopt);
    CHECK(first != initial);
    CHECK(reachable != first);
    CHECK(reachable.movables[0].sliding.has_value());
    CHECK(!reachable.movables[0].fallen);

    // Establish the fixture's cycle without asking gameplay planning or restore
    // to settle an endless slide. The endpoint is beyond the input's first step.
    GameState cycled = reachable;
    bool repeated = false;
    for (int step = 0; step < 16; ++step) {
        cycled = rules::step(puzzle, cycled, std::nullopt);
        if (cycled == reachable) {
            repeated = true;
            break;
        }
    }
    CHECK(repeated);

    GameplaySession::Action action;
    action.before = initial;
    action.after = reachable;
    action.playerMoveCountAfter = 1;
    GameplaySession::Snapshot saved {
        .state = reachable,
        .undoStack = { action },
        .playerMoveCount = 1,
        .activeHeroController = rules::playerControllerId(reachable, 0),
    };
    GameplaySession target;
    target.reset(puzzle);
    CHECK(target.restore(puzzle, saved));
    CHECK(target.snapshot() == saved);
    CHECK(!target.moving());

    target.queueUndo();
    const GameplaySession::Snapshot beforeRestore = target.snapshot();
    const auto completedBefore = target.completedActionCount();
    const auto inputLogBefore = target.inputLog();
    GameplaySession::Snapshot unreachable = saved;
    // The same chain/count remains structurally valid, but no step of this
    // supported portal loop can produce a fallen block.
    unreachable.state.movables[0].fallen = true;
    unreachable.undoStack[0].after = unreachable.state;
    CHECK(!target.restore(puzzle, unreachable));
    CHECK(target.snapshot() == beforeRestore);
    CHECK(target.completedActionCount() == completedBefore);
    CHECK(target.inputLog() == inputLogBefore);
    CHECK(!target.moving());

    // Rejection must also preserve pending commands, which Snapshot omits.
    CHECK(target.tryStartNextAction(puzzle, {}));
    CHECK(target.activeAction().reversed);
    finishAction(target);
    CHECK(target.state() == initial);
    CHECK(target.undoCount() == 0);
    CHECK(target.playerMoveCount() == 0);
}

void testLongFiniteSlideSnapshotRestoresAcrossPlannerContinuations()
{
    TEST("longFiniteSlideSnapshotRestoresAcrossPlannerContinuations");
    constexpr int width = plans::maxChainedSteps * 2 + 17;
    std::string objects(width, ' ');
    objects[0] = tileTypeToChar(TileType::Player);
    objects[1] = tileTypeToChar(TileType::Ice);
    objects.back() = tileTypeToChar(TileType::Wall);
    const Puzzle puzzle = makePuzzle({ { std::string(width, '.') }, { objects } });
    GameplaySession original;
    original.reset(puzzle);
    const GameState initial = original.state();
    original.queueMove(MoveDirection::Right);
    CHECK(original.tryStartNextAction(puzzle, {}));
    runUntilIdle(original, puzzle, 16);
    CHECK(!original.moving());
    CHECK(!rules::hasPendingMotion(puzzle, original.state()));
    CHECK(original.state().movables[0].cell == cell(width - 2, 0, 1));
    CHECK(!original.state().movables[0].fallen);
    CHECK(!original.state().movables[0].sliding.has_value());
    CHECK(original.completedActionCount() >= 3);
    CHECK(original.playerMoveCount() == 1);
    CHECK(original.undoCount() == 1);

    // The scheduler splits planning at 512 legs, but continuation commits fold
    // into the original push's single saved undo entry.
    const GameplaySession::Snapshot saved = original.snapshot();
    CHECK(saved.undoStack.size() == 1);
    CHECK(saved.undoStack[0].before == initial);
    CHECK(saved.undoStack[0].after == saved.state);
    CHECK(saved.state.movables[0].cell.x - initial.movables[0].cell.x >
        plans::maxChainedSteps);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, saved));
    CHECK(restored.snapshot() == saved);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);
    CHECK(restored.playerMoveCount() == 0);
    CHECK(restored.undoCount() == 0);
}

void testSnapshotReplayStepBudgetAcceptsExactLimitAndRejectsNextStep()
{
    TEST("snapshotReplayStepBudgetAcceptsExactLimitAndRejectsNextStep");
    constexpr std::size_t limit = GameplaySession::maxCheckpointReplaySteps;
    constexpr int width = static_cast<int>(limit) + 6;
    std::string objects(width, ' ');
    objects[0] = tileTypeToChar(TileType::Player);
    objects[1] = tileTypeToChar(TileType::Ice);
    objects.back() = tileTypeToChar(TileType::Wall);
    const Puzzle puzzle = makePuzzle({ { std::string(width, '.') }, { objects } });
    const GameState initial = rules::initialState(puzzle);
    // The input-driven first step consumes one unit of the replay budget.
    GameState atLimit = rules::step(puzzle, initial, MoveDirection::Right);
    for (std::size_t step = 1; step < limit; ++step) {
        atLimit = rules::step(puzzle, atLimit, std::nullopt);
    }
    CHECK(atLimit.movables[0].cell == cell(static_cast<int>(limit) + 1, 0, 1));
    CHECK(atLimit.movables[0].sliding.has_value());
    CHECK(!atLimit.movables[0].fallen);

    GameplaySession::Action action;
    action.before = initial;
    action.after = atLimit;
    action.playerMoveCountAfter = 1;
    const GameplaySession::Snapshot saved {
        .state = atLimit,
        .undoStack = { action },
        .playerMoveCount = 1,
        .activeHeroController = rules::playerControllerId(atLimit, 0),
    };
    GameplaySession target;
    target.reset(puzzle);
    CHECK(target.restore(puzzle, saved));
    CHECK(target.snapshot() == saved);

    GameplaySession::Snapshot beyondLimit = saved;
    beyondLimit.state = rules::step(puzzle, atLimit, std::nullopt);
    beyondLimit.undoStack[0].after = beyondLimit.state;
    CHECK(beyondLimit.state.movables[0].cell ==
        cell(static_cast<int>(limit) + 2, 0, 1));
    CHECK(beyondLimit.state.movables[0].sliding.has_value());
    CHECK(beyondLimit.state != atLimit);
    target.queueUndo();
    const GameplaySession::Snapshot beforeRestore = target.snapshot();
    const auto completedBefore = target.completedActionCount();
    const auto inputLogBefore = target.inputLog();
    CHECK(!target.restore(puzzle, beyondLimit));
    CHECK(target.snapshot() == beforeRestore);
    CHECK(target.completedActionCount() == completedBefore);
    CHECK(target.inputLog() == inputLogBefore);
    CHECK(!target.moving());
    CHECK(target.tryStartNextAction(puzzle, {}));
    CHECK(target.activeAction().reversed);
    finishAction(target);
    CHECK(target.state() == initial);
    CHECK(target.playerMoveCount() == 0);
    CHECK(target.undoCount() == 0);
}

void testMirrorActionIsInstantUndoableAndRestorable()
{
    TEST("mirrorActionIsInstantUndoableAndRestorable");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "  3  ", "     ", "  C  " },
    });
    GameplaySession session;
    session.reset(puzzle);
    const GameState initial = session.state();

    session.queueMirror();
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeActionDuration() == 0.0f);
    CHECK(session.activeAction().after.players[0].cell == cell(0, 2, 1));
    finishAction(session);
    CHECK(session.playerMoveCount() == 0);
    CHECK(session.undoCount() == 1);

    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);
}

void testMirrorDuplicationIsInstantUndoableAndRestorable()
{
    TEST("mirrorDuplicationIsInstantUndoableAndRestorable");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "  C  ", "     ", "  2  " },
    });
    GameplaySession session;
    session.reset(puzzle);
    const GameState initial = session.state();

    session.queueMirror();
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().after.players.size() == 2);
    finishAction(session);
    CHECK(session.state().players.size() == 2);
    CHECK(session.playerMoveCount() == 0);

    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state().players.size() == 2);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);
}

void testMirrorCloneMovementAndMergeRestoreUndo()
{
    TEST("mirrorCloneMovementAndMergeRestoreUndo");
    const Puzzle puzzle = makePuzzle({
        { ".......", ".......", ".......", ".......", "......." },
        { "  3    ", "       ", "  C    ", "       ", "  2  # " },
    });
    GameplaySession session;
    session.reset(puzzle);
    const auto initial = session.state();
    session.queueMirror();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players.size() == 2);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(session.state().players[1].cell == cell(4, 4, 1));
    CHECK(session.playerMoveCount() == 1);
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    const auto split = session.state();
    session.queueMirror();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players.size() == 1);
    CHECK(session.state().players[0].id == initial.players[0].id);
    CHECK(session.state().players[0].cell == initial.players[0].cell);
    CHECK(rules::playerFacing(session.state().players[0]) == rules::playerFacing(initial.players[0]));
    CHECK(session.playerMoveCount() == 0);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == split);
    restored.queueMove(MoveDirection::Right);
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state().players[0].cell == cell(1, 0, 1));
    CHECK(restored.state().players[1].cell == cell(4, 4, 1));
}

} // namespace

void testBeltCarriesARiderOneActionPerStep()
{
    TEST("beltCarriesARiderOneActionPerStep");
    // Belt motion is ambient and never terminates, so a ride is planned one
    // step at a time and re-planned, rather than committed as a chain the way a
    // slide is. That keeps a rider's claims one cell and one interval long -
    // without which the area around any belt would be permanently unusable.
    //
    // Reached by pushing, because a movable's start tile resolves to Air and a
    // rock standing on a conveyor cannot be authored directly.
    const Puzzle puzzle = makePuzzle({
        { "........" },
        { "CR>>>>>#" },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    // The push alone. A belt gives no momentum, so there is no consequence
    // slide to plan alongside it.
    CHECK(session.inFlight().size() == 1);
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    CHECK(rules::hasPendingMotion(puzzle, session.state()));

    // From here the belt carries it, one action per step, until the wall.
    runUntilIdle(session, puzzle);
    CHECK(session.state().movables[0].cell == cell(6, 0, 1));
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    // It comes to rest pinned against the wall while still standing on the
    // belt, so `hasPendingMotion` goes on saying yes forever - it reports that
    // an entity is on a conveyor, not that the conveyor can move it. What stops
    // the scheduling loop is the planner: a ride that changes nothing is no
    // plan at all, so nothing is admitted and the world stays idle.
    CHECK(rules::hasPendingMotion(puzzle, session.state()));
    CHECK(!session.moving());
    CHECK(!session.tryStartNextAction(puzzle, {}));

    // One entry for the push and one per belt step, rather than a single
    // chained ride: four cells travelled, four actions.
    CHECK(session.undoCount() == 5);
    // The ride is not the player's doing, so it never counts as a move.
    CHECK(session.playerMoveCount() == 1);
}

[[nodiscard]] GameplaySession::Snapshot runScript(
    const Puzzle& puzzle, const std::vector<MoveDirection>& script)
{
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);
    for (const MoveDirection input : script) {
        session.queueMove(input);
        runUntilIdle(session, puzzle);
    }
    return session.snapshot();
}

void testGoldenTraceIsReproducible()
{
    TEST("goldenTraceIsReproducible");
    // The same inputs must produce the same actions - not merely the same
    // final position, but the same sequence of plans reaching it.
    //
    // Compared against a second run rather than against literals baked into
    // the test. A hard-coded expectation would pin the ordering of a hundred
    // fields nobody reads and break on every unrelated change; what actually
    // needs guarding is that nothing in the scheduler has become dependent on
    // anything other than the puzzle, the state and the input. Concurrency is
    // exactly where that kind of dependence creeps in - commit order, clock
    // rounding, iteration over a table - and none of it shows up in the final
    // state alone.
    const Puzzle puzzle = makePuzzle({
        { "........", "........" },
        { "CI     #", "        " },
    });
    const std::vector<MoveDirection> script {
        MoveDirection::Right,
        MoveDirection::Down,
        MoveDirection::Right,
        MoveDirection::Up,
        MoveDirection::Left,
    };

    const auto first = runScript(puzzle, script);
    const auto second = runScript(puzzle, script);

    CHECK(first == second);

    // Guards against the comparison passing because nothing happened.
    CHECK(first.undoStack.size() > 1);
    CHECK(first.playerMoveCount > 1);
    // The push really did set a slide off, so the trace covers the interesting
    // path rather than five plain steps.
    CHECK(first.state.movables[0].cell == cell(6, 0, 1));

    // A trace is only worth recording if it is also a valid history.
    GameplaySession restored;
    CHECK(restored.restore(puzzle, first));
}

void testQueuedCommandsGoAheadOfAmbientMotion()
{
    TEST("queuedCommandsGoAheadOfAmbientMotion");
    // The starvation rule. A belt rider releases its reservation at the end of
    // every step and immediately takes another, so a queued player action
    // waiting on a cell in the belt's path could be shut out for as long as the
    // belt runs. What prevents it is ordering: at every scheduling point the
    // command queue is drained before any new ambient action is started.
    const Puzzle puzzle = makePuzzle({
        { "........", "........" },
        { "CR>>>>>#", "        " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    // Idle, with a rider on the belt owed a step.
    CHECK(!session.moving());
    CHECK(rules::hasPendingMotion(puzzle, session.state()));

    session.queueMove(MoveDirection::Down);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    // The player's step, not the belt's - the queue was drained first. Had the
    // belt gone first this would be the rider's action instead, and on a long
    // enough belt the player would never get a turn.
    const GameplaySession::Action& started = session.inFlight().front().plan;
    CHECK(started.after.players[0].cell == cell(1, 1, 1));
    CHECK(started.after.movables[0].cell == cell(2, 0, 1));
}

void testAnEntityInFlightCannotBeTakenBySomethingElse()
{
    TEST("anEntityInFlightCannotBeTakenBySomethingElse");
    // The guarantee, enforced where it belongs. A block's destination is
    // settled at the moment it is pushed, so the block is spoken for until it
    // gets there, and nothing else may plan to move it.
    //
    // Planning follows the block's current leg, but while it still occupies a
    // cell a second push must not take it away from the slide that owns it.
    // Ownership is the rule cell timing alone cannot express.
    const Puzzle puzzle = makePuzzle({
        { "........" },
        { "CI     #" },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    // The push has landed; the slide is still travelling and owns the block.
    CHECK(session.moving());
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));

    // Walking back into it would plan a second move for the same block.
    // Refused, and refused for that reason rather than on a cell.
    const auto before = session.admissionStats();
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    const auto after = session.admissionStats();
    CHECK(after.refusedByOwnership == before.refusedByOwnership + 1);
    CHECK(after.admitted == before.admitted);

    // Queued, not dropped: it runs once the slide has left this cell, and the
    // block still ends exactly where the push said it would.
    runUntilIdle(session, puzzle);
    CHECK(session.state().movables[0].cell == cell(6, 0, 1));
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
}

void testSnapshotMidFlightRestoresFromTheCommittedState()
{
    TEST("snapshotMidFlightRestoresFromTheCommittedState");
    // What lets checkpointing stop waiting for the world to go idle. A snapshot
    // holds the committed state and the stack chained to it, and an action in
    // flight has contributed to neither - so it is a valid save, and what it
    // loses is the action, not the consistency.
    const Puzzle puzzle = makePuzzle({
        { "........" },
        { "CI     #" },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    // The push has committed; the slide it set off has not.
    CHECK(session.moving());

    const GameplaySession::Snapshot snapshot = session.snapshot();
    CHECK(snapshot.state.movables[0].cell == cell(2, 0, 1));

    GameplaySession restored;
    CHECK(restored.restore(puzzle, snapshot));
    CHECK(!restored.moving());
    CHECK(restored.state() == snapshot.state);

    // The momentum survived in committed state, so the slide is simply planned
    // again and still runs to the wall.
    while (restored.tryStartNextAction(puzzle, {})) {
    }
    runUntilIdle(restored, puzzle);
    CHECK(restored.state().movables[0].cell == cell(6, 0, 1));
}

void testIceSlideIsSettledAtTheMomentOfThePush()
{
    TEST("iceSlideIsSettledAtTheMomentOfThePush");
    const Puzzle puzzle = makePuzzle({
        { "........" },
        { "CI     #" },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));

    // Two actions, one instant. The push is a single step so the player is
    // released after their own tile; the slide is a second plan that starts a
    // step later. Both were made from the same state, which is the whole of
    // what the guarantee asks for.
    CHECK(session.inFlight().size() == 2);
    const ActionScheduler::InFlight& push = session.inFlight()[0];
    const ActionScheduler::InFlight& slide = session.inFlight()[1];
    CHECK(push.causalGroup != 0);
    CHECK(slide.causalGroup == push.causalGroup);

    // The destination is settled before a single tile of travel has played:
    // the ice runs to the wall and the plan already says so.
    CHECK(slide.plan.after.movables[0].cell == cell(6, 0, 1));
    // Committed as one chain rather than re-decided every step.
    CHECK(slide.legs.size() > 1);
    CHECK(slide.legs.back() == slide.plan.after);
    // Admitted now, but not yet running - it is waiting out the push.
    CHECK(slide.elapsedSeconds < 0.0f);
    CHECK(push.elapsedSeconds == 0.0f);

    runUntilIdle(session, puzzle);
    CHECK(session.state().movables[0].cell == cell(6, 0, 1));
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    // Nothing is left moving: the slide was spent inside its own action.
    CHECK(!rules::hasPendingMotion(puzzle, session.state()));

    // Two actions to the scheduler, one to the player. Undo is the player's
    // idea of what happened, so the slide folded into the entry its push
    // opened.
    CHECK(session.undoCount() == 1);
    CHECK(session.playerMoveCount() == 1);
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state() == rules::initialState(puzzle));
    CHECK(session.playerMoveCount() == 0);
}

void testPlayerMovesAlongsideASlideItCannotDisturb()
{
    TEST("playerMovesAlongsideASlideItCannotDisturb");
    // The point of the whole reservation system: the player is released after
    // their own tile instead of being locked out for the length of the slide.
    const Puzzle puzzle = makePuzzle({
        { "........", "........" },
        { "CI     #", "        " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 2);

    // Finish only the push. The slide is still travelling.
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    CHECK(session.moving());

    // Stepping aside touches none of the cells the slide has left to cross, so
    // it is admitted rather than queued behind it.
    session.queueMove(MoveDirection::Down);
    CHECK(session.tryStartNextAction(puzzle, {}));
    // Two now in flight at once: the slide, and a player step that started
    // while it was running.
    CHECK(session.inFlight().size() == 2);

    runUntilIdle(session, puzzle);
    CHECK(session.state().players[0].cell == cell(1, 1, 1));
    CHECK(session.state().movables[0].cell == cell(6, 0, 1));
    // Counted on commit, not on admission.
    CHECK(session.playerMoveCount() == 2);
}

void testPlayerFollowsIntoACellTheSlideHasPassed()
{
    TEST("playerFollowsIntoACellTheSlideHasPassed");
    // The second of the two kinds of concurrency the design wants, and the only
    // reason a claim carries a last step rather than being held for the whole
    // action. The block claims each cell from the moment the slide starts until
    // the instant it leaves; behind it the cell is free, so the player may walk
    // in after it while it is still travelling.
    //
    // If this ever has to go, the claim rule collapses to "an action locks the
    // cells it touches for as long as it runs" and the time dimension can be
    // dropped entirely. That would be a gameplay decision, so it is pinned here
    // rather than left to be inferred from the table tests.
    // A long corridor, and a second row for the player to walk down. The player
    // cannot simply follow the block - it moves a tile per step, exactly as fast
    // as the player - so reaching a cell it has passed means going around.
    const Puzzle puzzle = makePuzzle({
        { ".............", "............." },
        { "CI          #", "             " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 2);
    // Finish the push; the slide runs on.
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    CHECK(session.state().players[0].cell == cell(1, 0, 1));

    // Down into the second row and along it, one step at a time, while the
    // block travels. None of these touch the corridor, so they are case 1.
    for (const MoveDirection step :
         { MoveDirection::Down, MoveDirection::Right, MoveDirection::Right }) {
        session.queueMove(step);
        CHECK(session.tryStartNextAction(puzzle, {}));
        session.advanceActiveAction(session.timeToNextCompletion());
        session.completeActiveAction();
    }
    CHECK(session.state().players[0].cell == cell(3, 1, 1));
    CHECK(session.moving());

    // And back up into the corridor at (3,0). The block was standing there at
    // instant 2 and left it; four steps have passed, so the claim has expired
    // and the step is admitted alongside the slide.
    session.queueMove(MoveDirection::Up);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 2);
    // What freed the cell is the claim expiring, not the block arriving
    // anywhere: the slide has not committed, so authoritative state still shows
    // the block where the push left it.
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));

    runUntilIdle(session, puzzle);
    CHECK(session.state().players[0].cell == cell(3, 0, 1));
    CHECK(session.state().movables[0].cell == cell(11, 0, 1));
    CHECK(session.playerMoveCount() == 5);
}

void testPlayerDirectlyFollowsBehindASlide()
{
    TEST("playerDirectlyFollowsBehindASlide");
    const Puzzle puzzle = makePuzzle({
        { "............." },
        { "CI          #" },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    CHECK(session.moving());
    CHECK(session.state().players[0].cell == cell(1, 0, 1));

    // The block has only just begun its slide and still occupies (2,0), so a
    // second push is correctly refused and retained in the command queue.
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));

    // Once the first slide leg completes, (2,0) is free. Planning must use the
    // block's current leg at (3,0), not the committed state that still records
    // it at (2,0), or this retry looks like another push and ownership rejects
    // it for the entire slide.
    session.advanceActiveAction(0.1f);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 2);
    const GameplaySession::Action& follow = session.inFlight().back().plan;
    CHECK(!follow.playerPushing);
    CHECK(follow.before.movables[0].cell == cell(3, 0, 1));
    CHECK(follow.after.movables[0].cell == cell(3, 0, 1));
    CHECK(follow.after.players[0].cell == cell(2, 0, 1));

    // The follower finishes before the slide. A checkpoint taken now must
    // materialize the completed slide legs into its history copy; otherwise
    // committed state contains both entities at (2,0) and cannot be restored.
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    CHECK(session.moving());
    const GameplaySession::Snapshot followed = session.snapshot();
    CHECK(followed.state.players[0].cell == cell(2, 0, 1));
    CHECK(followed.state.movables[0].cell == cell(4, 0, 1));

    GameplaySession restored;
    restored.setStepDurationSeconds(0.1f);
    CHECK(restored.restore(puzzle, followed));
    CHECK(restored.tryStartNextAction(puzzle, {}));

    // A restored slide is an automatic continuation. It must recover the
    // original push's causal group so another direct follower still produces
    // a replayable checkpoint and undo chain.
    restored.advanceActiveAction(0.1f);
    restored.queueMove(MoveDirection::Right);
    CHECK(restored.tryStartNextAction(puzzle, {}));
    restored.advanceActiveAction(restored.timeToNextCompletion());
    restored.completeActiveAction();
    const GameplaySession::Snapshot followedAgain = restored.snapshot();
    GameplaySession restoredAgain;
    restoredAgain.setStepDurationSeconds(0.1f);
    CHECK(restoredAgain.restore(puzzle, followedAgain));

    runUntilIdle(restoredAgain, puzzle);
    CHECK(restoredAgain.state().players[0].cell == cell(3, 0, 1));
    CHECK(restoredAgain.state().movables[0].cell == cell(11, 0, 1));
    const GameplaySession::Snapshot finished = restoredAgain.snapshot();
    GameplaySession finalRestore;
    finalRestore.setStepDurationSeconds(0.1f);
    CHECK(finalRestore.restore(puzzle, finished));
}

void testCommandRefusedByAClaimIsRequeuedNotLost()
{
    TEST("commandRefusedByAClaimIsRequeuedNotLost");
    // Queued, not rejected. A command the table refuses has to go back on the
    // queue and be retried, or a conflicting input would simply vanish.
    const Puzzle puzzle = makePuzzle({
        { "........" },
        { "CI     #" },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();

    // Straight into the sliding block's path, so it cannot be admitted now.
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.state().players[0].cell == cell(1, 0, 1));

    // Not consumed by the refusal: once the slide is done it runs.
    runUntilIdle(session, puzzle);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    CHECK(session.playerMoveCount() == 2);
}

void testConcurrentPlayHistoryRoundTrips()
{
    TEST("concurrentPlayHistoryRoundTrips");
    // An undo entry records what its action changed, replayed onto the running
    // chain. Actions committing out of the order they were planned in must
    // still leave a stack that restores.
    const Puzzle puzzle = makePuzzle({
        { "........", "........" },
        { "CI     #", "        " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    // Committed while the slide it set off is still in flight, so this entry
    // lands in the stack between the push and the slide that folds into it.
    session.queueMove(MoveDirection::Down);
    CHECK(session.tryStartNextAction(puzzle, {}));
    runUntilIdle(session, puzzle);

    // Two entries, not three: the slide folded into the push that caused it
    // even though an unrelated step committed in between. That entry is what
    // the parallel group vector exists for, and folding into it moved an
    // endpoint the later entry was chained to - so the later one was rebased.
    CHECK(session.undoCount() == 2);
    CHECK(session.playerMoveCount() == 2);

    const GameplaySession::Snapshot snapshot = session.snapshot();
    // Every entry begins where the previous one ended, whatever order the
    // actions actually committed in. `restore` rejects any stack where that
    // fails to hold, so this is the invariant under test.
    GameState chained = rules::initialState(puzzle);
    for (const GameplaySession::Action& entry : snapshot.undoStack) {
        CHECK(entry.before == chained);
        chained = entry.after;
    }
    CHECK(chained == session.state());

    GameplaySession restored;
    CHECK(restored.restore(puzzle, snapshot));
    CHECK(restored.state() == session.state());
    CHECK(restored.playerMoveCount() == session.playerMoveCount());
    CHECK(restored.undoCount() == session.undoCount());

    // And the restored stack still unwinds to the opening state.
    for (std::size_t undos = restored.undoCount(); undos > 0; --undos) {
        restored.queueUndo();
        CHECK(restored.tryStartNextAction(puzzle, {}));
        finishAction(restored);
    }
    CHECK(restored.state() == rules::initialState(puzzle));
    CHECK(restored.playerMoveCount() == 0);
}

void testQueueIsBounded()
{
    TEST("queueIsBounded");
    // Buffered input is a courtesy, not a recording. Mashing during a long
    // action must not spool out as a burst of moves once it ends.
    const Puzzle puzzle = makePuzzle({
        { "......" },
        { "C     " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);

    for (int i = 0; i < 5; ++i) {
        session.queueMove(MoveDirection::Right);
    }

    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    // Only the last two survived, so the player ends two cells along and not
    // five.
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    CHECK(!session.tryStartNextAction(puzzle, {}));
}

void testStaleCommandsAreDropped()
{
    TEST("staleCommandsAreDropped");
    // Staleness is what stops a refused command retrying forever. A second
    // hero tries to enter a distant part of a long slide's future path; unlike
    // the trail behind the block, that cell must stay reserved until the block
    // has passed it.
    const Puzzle puzzle = makePuzzle({
        { ".............", "............." },
        { "CI          #", "     Q       " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.3f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();

    session.cycleActiveHero();
    // Up into (5,0), which is still ahead of the sliding block.
    session.queueMove(MoveDirection::Up);
    CHECK(!session.tryStartNextAction(puzzle, {}));

    runUntilIdle(session, puzzle);

    // Dropped rather than played back, so the second hero stays where it was.
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.state().players[1].cell == cell(5, 1, 1));

    // A command entered afterwards is honoured normally: staleness is measured
    // from when it was entered, not from some global age.
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[1].cell == cell(6, 1, 1));
}

void testMirrorPushCommitsRestoresAndUndoes()
{
    TEST("mirrorPushCommitsRestoresAndUndoes");
    const Puzzle puzzle = makePuzzle({ { "....." }, { "C2   " } });
    GameplaySession session;
    session.reset(puzzle);
    const GameState initial = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.state() == initial);
    CHECK(session.projectedState().movables[0].cell == cell(2, 0, 1));
    finishAction(session);
    const auto saved = session.snapshot();
    GameplaySession restored;
    CHECK(restored.restore(puzzle, saved));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);
}

void testPlanningCachesRefreshAfterWorldAndPolicyChanges()
{
    TEST("planningCachesRefreshAfterWorldAndPolicyChanges");
    const Puzzle puzzle = makePuzzle({ { "....." }, { "#RC  " } });
    GameplaySession session;
    session.reset(puzzle);
    const GameplaySession::Controls left { .horizontalMove = MoveDirection::Left };
    CHECK(!session.tryStartNextAction(puzzle, left));
    CHECK(!session.tryStartNextAction(puzzle, left));
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.projectedStateView().players.front().cell == cell(3, 0, 1));
    finishAction(session);
    CHECK(session.tryStartNextAction(puzzle, left));
    finishAction(session);
    CHECK(session.state().players.front().cell == cell(2, 0, 1));
    CHECK(session.projectedStateView() == session.state());

    session.setActionAdmissionPolicy([](const GameState&) { return false; });
    const GameplaySession::Controls right { .horizontalMove = MoveDirection::Right };
    CHECK(!session.tryStartNextAction(puzzle, right));
    CHECK(!session.tryStartNextAction(puzzle, right));
    session.clearActionAdmissionPolicy();
    CHECK(session.tryStartNextAction(puzzle, right));
    finishAction(session);
    CHECK(session.state().players.front().cell == cell(3, 0, 1));
    session.reset(puzzle);
    CHECK(session.tryStartNextAction(puzzle, right));
    finishAction(session);
    CHECK(session.state().players.front().cell == cell(3, 0, 1));
}

void testPressurePlateChangesSerializeDistantGateMoves()
{
    TEST("pressurePlateChangesSerializeDistantGateMoves");
    for (bool press : { false, true }) {
        for (bool plateFirst : { false, true }) {
            const Puzzle puzzle = Puzzle::loadFromDefinition({
                .layers = {
                    { "........", "........", "........" },
                    { press ? "CP      " : " C      ",
                      "        ", "     CG " },
                },
                .gates = { { .cell = cell(6, 2, 1),
                    .pressurePlates = { cell(1, 0, 1) },
                    .startOpen = press } },
                .plates = press ? std::vector<Puzzle::Plate> {}
                    : std::vector<Puzzle::Plate> {
                        { cell(1, 0, 1), TileType::PressurePlate } },
            }, "distant pressure plate and gate concurrency");
            GameplaySession session;
            session.reset(puzzle);
            const GameState initial = session.state();
            CHECK(rules::isGateOpen(puzzle, initial, puzzle.gates()[0]));
            if (!plateFirst) {
                session.cycleActiveHero();
            }
            session.queueMove(MoveDirection::Right);
            CHECK(session.tryStartNextAction(puzzle, {}));
            session.cycleActiveHero();
            session.queueMove(MoveDirection::Right);
            const auto admissions = session.admissionStats();
            CHECK(!session.tryStartNextAction(puzzle, {}));
            CHECK(session.inFlight().size() == 1);
            CHECK(session.admissionStats().refusedByReservation ==
                admissions.refusedByReservation + 1);

            GameplaySession restored;
            CHECK(restored.restore(puzzle, session.snapshot()));
            CHECK(restored.state() == initial);
            finishAction(session);
            CHECK(!session.moving());
            const GameState firstCommitted = session.state();
            CHECK(restored.restore(puzzle, session.snapshot()));
            CHECK(restored.state() == firstCommitted);

            if (plateFirst) {
                CHECK(session.state().players[0].cell ==
                    cell(press ? 1 : 2, 0, 1));
                CHECK(!rules::isGateOpen(puzzle, session.state(), puzzle.gates()[0]));
                // The buffered gate move is replanned after commit. Its
                // formerly open destination is now solid, so it cannot run.
                CHECK(!session.tryStartNextAction(puzzle, {}));
                CHECK(session.state().players[1].cell == cell(5, 2, 1));
                CHECK(!session.state().players[1].dead);
            } else {
                CHECK(session.state().players[1].cell == cell(6, 2, 1));
                CHECK(!session.state().players[1].dead);
                CHECK(rules::isGateOpen(puzzle, session.state(), puzzle.gates()[0]));
                // No new input: the refused plate move survives and is
                // replanned with the other hero now inside the gate.
                CHECK(session.tryStartNextAction(puzzle, {}));
                CHECK(session.inFlight().size() == 1);
                finishAction(session);
                CHECK(!rules::isGateOpen(puzzle, session.state(), puzzle.gates()[0]));
                CHECK(session.state().players[1].dead);
                CHECK(restored.restore(puzzle, session.snapshot()));
                CHECK(restored.state() == session.state());
                const auto valid = restored.snapshot();
                auto survivingVictim = session.snapshot();
                survivingVictim.state.players[1].dead = false;
                survivingVictim.undoStack.back().after.players[1].dead = false;
                CHECK(!restored.restore(puzzle, survivingVictim));
                CHECK(restored.snapshot() == valid);
                auto extraMove = session.snapshot();
                ++extraMove.playerMoveCount;
                ++extraMove.undoStack.back().playerMoveCountAfter;
                CHECK(!restored.restore(puzzle, extraMove));
                CHECK(restored.snapshot() == valid);
                restored.queueUndo();
                CHECK(restored.tryStartNextAction(puzzle, {}));
                finishAction(restored);
                CHECK(restored.state() == firstCommitted);
                CHECK(!restored.state().players[1].dead);
            }

            restored.queueUndo();
            CHECK(restored.tryStartNextAction(puzzle, {}));
            finishAction(restored);
            CHECK(restored.state() == initial);
            CHECK(restored.undoCount() == 0);
            CHECK(restored.playerMoveCount() == 0);
        }
    }
}

void testFastPressurePlateCrossingSerializesAndRetriesDistantMovement()
{
    TEST("fastPressurePlateCrossingSerializesAndRetriesDistantMovement");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "........", "........", "........" },
            { "CP      ", "        ", "     CG " },
        },
        .gates = { { .cell = cell(6, 2, 1),
            .pressurePlates = { cell(1, 0, 1) }, .startOpen = true } },
    }, "fast transient pressure plate concurrency");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepRates({ .playerMove = 2 });
    const GameState initial = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().before.players[0].cell == cell(0, 0, 1));
    CHECK(session.activeAction().after.players[0].cell == cell(2, 0, 1));
    CHECK(rules::isGateOpen(puzzle, session.activeAction().before, puzzle.gates()[0]));
    CHECK(rules::isGateOpen(puzzle, session.activeAction().after, puzzle.gates()[0]));
    session.cycleActiveHero();
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    finishAction(session);
    const GameState crossedPlate = session.state();
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().players[1].cell == cell(7, 2, 1));
    CHECK(!session.state().players[1].dead);
    CHECK(session.playerMoveCount() == 2);

    GameplaySession restored;
    restored.setStepRates(session.stepRates());
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == crossedPlate);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);
}

void testRobotPatrolRepeatsWithoutInputAndRestoresAndUndoes()
{
    TEST("robotPatrolRepeatsWithoutInputAndRestoresAndUndoes");
    const Puzzle puzzle = makePuzzle({ { ".....", "....." }, { " } # ", " C   " } });
    GameplaySession session;
    session.reset(puzzle);
    const GameState initial = session.state();
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().after.movables[0].cell == cell(2, 0, 1));
    CHECK(session.activeActionDuration() == config::robotPatrolSecondsPerTile);
    finishAction(session);
    const GameState beforeReversal = session.state();
    CHECK(!session.moving());
    CHECK(session.timeToNextRobotPatrol() == config::robotPatrolPauseSeconds);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(config::robotPatrolPauseSeconds * 0.5f);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(*session.timeToNextRobotPatrol());
    CHECK(!session.timeToNextRobotPatrol());
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().after.movables[0].cell == cell(2, 0, 1));
    CHECK(rules::robotDirection(session.activeAction().after.movables[0]) == MoveDirection::Left);
    finishAction(session);
    CHECK(session.playerMoveCount() == 0);
    CHECK(session.undoCount() == 2);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    CHECK(!restored.timeToNextRobotPatrol());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == beforeReversal);
    CHECK(!restored.tryStartNextAction(puzzle, {}));
    CHECK(restored.automaticMotionPaused());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);
    restored.queueRestart();
    // Restarting an unchanged opening state is harmless and leaves no action.
    CHECK(!restored.tryStartNextAction(puzzle, {}));
}

void testRobotPatrolAndUnrelatedPlayerMoveRunConcurrently()
{
    TEST("robotPatrolAndUnrelatedPlayerMoveRunConcurrently");
    const Puzzle puzzle = makePuzzle({ { ".......", ".......", "......." },
        { " }     ", "       ", " C     " } });
    GameplaySession session;
    session.reset(puzzle);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 2);
    session.advanceActiveAction(session.stepDurationSeconds());
    session.completeActiveAction();
    CHECK(session.state().movables[0].cell == cell(1, 0, 1));
    CHECK(session.moving());
    session.advanceActiveAction(session.activeActionRemainingSeconds());
    session.completeActiveAction();
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    CHECK(session.state().players[0].cell == cell(2, 2, 1));
    CHECK(session.playerMoveCount() == 1);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
}

void testRobotDwellReleasesRiderAndWaitsForBoardingAndUnboarding()
{
    TEST("robotDwellReleasesRiderAndWaitsForBoardingAndUnboarding");
    const Puzzle puzzle = makePuzzle({ { "......", "......" },
        { " }    ", "......" }, { "      ", "  C   " } });
    GameplaySession session;
    session.reset(puzzle);
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    CHECK(session.timeToNextRobotPatrol().has_value());
    // Start boarding near the end of the stop, so its final 0.20 seconds
    // expire before the ordinary 0.25-second hero step finishes.
    session.advanceActiveAction(config::robotPatrolPauseSeconds - 0.20f);
    const float boardingPause = *session.timeToNextRobotPatrol();
    session.queueMove(MoveDirection::Up);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeActionDuration() == session.stepDurationSeconds());
    session.advanceActiveAction(boardingPause);
    CHECK(!session.timeToNextRobotPatrol());
    // The motor cannot abandon a hero who is still arriving from the ledge.
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    session.advanceActiveAction(session.activeActionRemainingSeconds());
    session.completeActiveAction();
    CHECK(session.state().players[0].cell == cell(2, 0, 2));
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().after.players[0].cell == cell(3, 0, 2));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(3, 0, 1));
    session.advanceActiveAction(config::robotPatrolPauseSeconds - 0.20f);
    const float unboardingPause = *session.timeToNextRobotPatrol();
    session.queueMove(MoveDirection::Down);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().after.players[0].cell == cell(3, 1, 2));
    session.advanceActiveAction(unboardingPause);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(session.activeActionRemainingSeconds());
    session.completeActiveAction();
    CHECK(session.state().players[0].cell == cell(3, 1, 2));
    CHECK(session.state().movables[0].cell == cell(3, 0, 1));
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().after.players[0].cell == cell(3, 1, 2));
    session.reset(puzzle);
    CHECK(!session.timeToNextRobotPatrol());
}

void testRobotDwellsAreIndependentAndForcedPushKeepsNormalTiming()
{
    TEST("robotDwellsAreIndependentAndForcedPushKeepsNormalTiming");
    const Puzzle puzzle = makePuzzle({ { ".......", ".......", "......." },
        { " }     ", "       ", " C}    " } });
    GameplaySession session;
    session.reset(puzzle);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeActionDuration() == session.stepDurationSeconds());
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 2);
    session.advanceActiveAction(session.stepDurationSeconds());
    session.completeActiveAction();
    CHECK(!session.timeToNextRobotPatrol());
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 2);
    session.advanceActiveAction(session.stepDurationSeconds());
    session.completeActiveAction();
    CHECK(session.timeToNextRobotPatrol() == config::robotPatrolPauseSeconds);
    // The second robot finishes later and gets its own complete stop.
    session.advanceActiveAction(session.activeActionRemainingSeconds());
    session.completeActiveAction();
    CHECK(session.timeToNextRobotPatrol().has_value());
    CHECK(*session.timeToNextRobotPatrol() < config::robotPatrolPauseSeconds);
    session.advanceActiveAction(*session.timeToNextRobotPatrol());
    CHECK(session.timeToNextRobotPatrol().has_value());
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    CHECK(session.activeAction().after.movables[0].cell == cell(3, 0, 1));
    CHECK(session.activeAction().after.movables[1].cell == session.state().movables[1].cell);
}

void testRobotTimingUsesLiveTuningWithoutRetimingAnAdmittedMove()
{
#if SOKOBAN_ENABLE_DEBUG_UI
    TEST("robotTimingUsesLiveTuningWithoutRetimingAnAdmittedMove");
    struct RestoreRobotTiming {
        float travel = config::robotPatrolSecondsPerTile;
        float pause = config::robotPatrolPauseSeconds;
        ~RestoreRobotTiming()
        {
            config::robotPatrolSecondsPerTile = travel;
            config::robotPatrolPauseSeconds = pause;
        }
    } restore;
    const Puzzle puzzle = makePuzzle({ { "........" }, { "C}      " } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.10f);
    config::robotPatrolSecondsPerTile = 0.80f;
    config::robotPatrolPauseSeconds = 0.35f;
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeActionDuration() == 0.80f);
    // Values edited in Tuning apply to this already-created session. The
    // admitted tile retains its duration; the next tile uses the new value.
    config::robotPatrolSecondsPerTile = 0.30f;
    config::robotPatrolPauseSeconds = 0.60f;
    CHECK(session.activeActionDuration() == 0.80f);
    finishAction(session);
    CHECK(session.timeToNextRobotPatrol() == 0.60f);
    session.advanceActiveAction(*session.timeToNextRobotPatrol());
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeActionDuration() == 0.30f);
    CHECK(session.stepDurationSeconds() == 0.10f);
    config::robotPatrolPauseSeconds = 0.0f;
    finishAction(session);
    CHECK(!session.timeToNextRobotPatrol());
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeActionDuration() == 0.30f);
#endif
}

void testBoardingCannotUseTheOldTopOfAnAlreadyMovingRobot()
{
    TEST("boardingCannotUseTheOldTopOfAnAlreadyMovingRobot");
    const Puzzle puzzle = makePuzzle({ { "......", "......" },
        { " }    ", "......" }, { "      ", " C    " } });
    GameplaySession session;
    session.reset(puzzle);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(session.stepDurationSeconds());
    session.queueMove(MoveDirection::Up);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state().players[0].cell == cell(1, 1, 2));
    session.advanceActiveAction(session.activeActionRemainingSeconds());
    session.completeActiveAction();
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    // The queued step is re-planned after the robot settles. Its old column
    // now leads down to the floor, rather than leaving the hero suspended.
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeAction().after.players[0].cell == cell(1, 0, 2));
    finishAction(session);
    finishFalls(session, puzzle);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
}

void testBoardingCannotUseTheOldTopOfAMovingRock()
{
    TEST("boardingCannotUseTheOldTopOfAMovingRock");
    const Puzzle puzzle = makePuzzle({ { "......", "......" },
        { "CR>   ", "......" }, { "      ", "  C   " } });
    GameplaySession session;
    session.reset(puzzle);
    // Put the rock on the conveyor, which occupies the same cell as its rider.
    session.queueMove(MoveDirection::Right);
    const bool pushed = session.tryStartNextAction(puzzle, {});
    CHECK(pushed);
    if (!pushed) return;
    finishAction(session);
    session.cycleActiveHero();
    const bool riding = session.tryStartNextAction(puzzle, {});
    CHECK(riding);
    if (!riding) return;
    session.advanceActiveAction(session.stepDurationSeconds() * 0.25f);
    session.queueMove(MoveDirection::Up);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state().players[1].cell == cell(2, 1, 2));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(3, 0, 1));
    const bool boarded = session.tryStartNextAction(puzzle, {});
    CHECK(boarded);
    if (!boarded) return;
    CHECK(session.activeAction().after.players[1].cell == cell(2, 0, 2));
    finishAction(session);
    finishFalls(session, puzzle);
    CHECK(session.state().players[1].cell == cell(2, 0, 1));
}

void testStreamCarriesPadAndRiderThroughRestoreAndUndo()
{
    TEST("streamCarriesPadAndRiderThroughRestoreAndUndo");
    const Puzzle puzzle = makePuzzle({ { "W\"\"WW" }, { " $   " }, { " C   " } });
    GameplaySession session;
    session.reset(puzzle);
    const auto initial = session.state();
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.activeActionDuration() == session.stepDurationSeconds() * config::lilyPadMovementDurationMultiplier);
    CHECK(session.activeAction().after.movables[0].cell == cell(2, 0, 1));
    CHECK(session.activeAction().after.players[0].cell == cell(2, 0, 1));
    CHECK(session.state() == initial);
    session.advanceActiveAction(session.stepDurationSeconds());
    CHECK(!session.activeActionComplete());
    CHECK(session.state() == initial);
    finishAction(session);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    CHECK(restored.tryStartNextAction(puzzle, {}));
    CHECK(restored.activeActionDuration() == restored.stepDurationSeconds() * config::lilyPadMovementDurationMultiplier);
    finishAction(restored);
    CHECK(restored.state().movables[0].cell == cell(3, 0, 1));
    CHECK(restored.state().players[0].cell == cell(3, 0, 1));
    CHECK(!restored.state().movables[0].fallen);
    CHECK(!restored.state().players[0].dead);
    CHECK(!restored.tryStartNextAction(puzzle, {}));
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(puzzle, {}));
    finishAction(restored);
    CHECK(restored.state().movables[0].cell == cell(2, 0, 1));
    CHECK(restored.state().players[0].cell == cell(2, 0, 1));
    CHECK(!restored.tryStartNextAction(puzzle, {}));
}

void testFollowingStreamPadsShareTheSlowerMovementClock()
{
    TEST("followingStreamPadsShareTheSlowerMovementClock");
    const Puzzle puzzle = makePuzzle({ { "W\"\"\"WW" }, { " $$   " }, { " C    " } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.10f);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(std::abs(session.activeActionDuration() - 0.32f) < 0.0001f);
    CHECK(session.activeAction().after.movables[0].cell == cell(2, 0, 1));
    CHECK(session.activeAction().after.movables[1].cell == cell(3, 0, 1));
    CHECK(session.activeAction().after.players[0].cell == cell(2, 0, 1));
    CHECK(session.inFlight().size() == 1);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    CHECK(session.state().movables[1].cell == cell(3, 0, 1));
}

void testRockWakeHandsPadToTheStreamClock()
{
    TEST("rockWakeHandsPadToTheStreamClock");
    const Puzzle puzzle = makePuzzle({
        { "WWWWWWWW", "WWW\"WWWW", "WWWWWWWW", "..WWWWW." },
        { "        ", "        ", "   $    ", "C\\      " },
        { "        ", "        ", "   R    ", "        " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(.25f);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 2);
    if (session.inFlight().size() != 2) return;
    // The stone gives the pad a push as it goes past, at its own speed.
    CHECK(session.inFlight().back().legs.size() == 1);
    CHECK(session.inFlight().back().plan.durationSeconds == .125f);
    CHECK(session.inFlight().back().plan.after.movables[0].cell == cell(3, 2, 1));
    CHECK(session.inFlight().back().plan.after.movables[0].sliding == MoveDirection::Up);
    // Then the pad drifts one tile on its own clock, .8 seconds.
    float padSeconds = 0.0f;
    while (session.state().movables[0].cell == cell(3, 2, 1) && padSeconds < 2.0f) {
        while (session.tryStartNextAction(puzzle, {})) {}
        session.advanceActiveAction(.125f);
        while (session.activeActionComplete()) session.completeActiveAction();
        padSeconds += .125f;
    }
    CHECK(padSeconds == 1.25f);
    CHECK(!session.state().movables[0].sliding);
    CHECK(session.state().movables[1].cell == cell(7, 3, 1));
    CHECK(session.state().movables[2].cell == cell(3, 1, 1));
    CHECK(session.state().movables[0].cell == cell(3, 1, 1));
    CHECK(session.playerMoveCount() == 1);
    CHECK(session.undoCount() == 1);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(std::abs(session.activeActionDuration() - .8f) < .0001f);
    CHECK(session.activeAction().after.movables[0].cell == cell(4, 1, 1));
    CHECK(session.activeAction().after.movables[2].cell == cell(4, 1, 1));
    finishAction(session);
    CHECK(session.playerMoveCount() == 1);
}

void testBoardingCannotUseTheOldTopOfAMovingLilyPad()
{
    TEST("boardingCannotUseTheOldTopOfAMovingLilyPad");
    const Puzzle puzzle = makePuzzle({ { "W\"WWWW", "......" },
        { " $    ", "......" }, { "      ", " C    " } });
    GameplaySession session;
    session.reset(puzzle);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(session.stepDurationSeconds() * 0.25f);
    session.queueMove(MoveDirection::Up);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    CHECK(session.state().players[0].cell == cell(1, 1, 2));
}

void testChainedSlideCannotLandOnAMovingPadsOldTop()
{
    TEST("chainedSlideCannotLandOnAMovingPadsOldTop");
    const Puzzle puzzle = makePuzzle({ { "...\"WW" }, { ".WW$  " }, { "CII   " } });
    GameplaySession session;
    auto initial = rules::initialState(puzzle);
    for (auto& movable : initial.movables) {
        if (movable.type == TileType::Ice) movable.fallen = true;
    }
    session.resetToState(initial, initial.players[0].controller);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(session.stepDurationSeconds() * 0.25f);
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state().players[0].cell == cell(0, 0, 2));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(4, 0, 1));
}

void testRoundRockMixedSkipAndPadRideUseActualLegTimes()
{
    TEST("roundRockMixedSkipAndPadRideUseActualLegTimes");
    const Puzzle puzzle = makePuzzle({ { "..WWW.." }, { "C\\ $   " }, { "       " } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(.25f);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 2);
    session.advanceActiveAction(.25f);
    session.completeActiveAction();
    CHECK(session.inFlight().size() == 1);
    CHECK(session.inFlight().front().legDurationsSeconds == std::vector<float>({ .125f }));
    session.advanceActiveAction(.125f);
    session.completeActiveAction();
    CHECK(session.state().movables[0].cell == cell(3, 0, 1));
    CHECK(session.state().movables[1].cell == cell(3, 0, 1));
    // The pad takes the stone on, one tile at a time.
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(std::abs(session.activeActionDuration() - .8f) < .0001f);
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(4, 0, 1));
    CHECK(session.state().movables[1].sliding.has_value());
    CHECK(session.tryStartNextAction(puzzle, {}));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(4, 0, 1));
    CHECK(session.state().movables[1].cell == cell(4, 0, 1));
    CHECK(!session.state().movables[1].sliding);
    CHECK(session.undoCount() == 1);
}

void testKeysPressedOnADriftingPadCountFromTheNextTile()
{
    TEST("keysPressedOnADriftingPadCountFromTheNextTile");
    // The hero rides along the shore. A key pressed on the way steps off beside the
    // next tile, and one that waits on the shore boards the pad when it comes by.
    const Puzzle riding = makePuzzle({ { "WWWWWW", "......" }, { "$     ", "      " }, { "C     ", "      " } });
    const Puzzle waiting = makePuzzle({ { "WWWWWW", "......" }, { "$     ", "  C   " } });
    for (const bool boards : { false, true }) {
        const Puzzle& puzzle = boards ? waiting : riding;
        GameState initial = rules::initialState(puzzle);
        initial.movables[0].sliding = MoveDirection::Right;
        GameplaySession session;
        session.resetToState(initial, initial.players[0].controller);
        session.setStepDurationSeconds(.25f);
        CHECK(session.tryStartNextAction(puzzle, {}));
        finishAction(session);
        CHECK(session.tryStartNextAction(puzzle, {}));
        session.advanceActiveAction(.25f);
        session.queueMove(boards ? MoveDirection::Up : MoveDirection::Down);
        CHECK(!session.tryStartNextAction(puzzle, {}));
        finishAction(session);
        CHECK(session.state().movables[0].cell == cell(2, 0, 1));
        CHECK(session.tryStartNextAction(puzzle, {}));
        CHECK(session.activeAction().after.players[0].cell == cell(2, boards ? 0 : 1, 1));
        finishAction(session);
        CHECK(!session.state().players[0].dead);
        CHECK(session.playerMoveCount() == 1);
        for (int tick = 0; tick < 40; ++tick) {
            while (session.tryStartNextAction(puzzle, {})) {}
            session.advanceActiveAction(.125f);
            while (session.activeActionComplete()) session.completeActiveAction();
        }
        CHECK(!session.moving());
        CHECK(session.state().movables[0].cell == cell(5, 0, 1));
        CHECK(session.state().players[0].cell == (boards ? cell(5, 0, 1) : cell(2, 1, 1)));
    }
}

void testRoundRockTurretReactionFiresAtFastLegBoundary()
{
    TEST("roundRockTurretReactionFiresAtFastLegBoundary");
    const Puzzle puzzle = makePuzzle({
        { ".......", "WWWWW..", "......." },
        { "  s    ", "  \\ $  ", "  C    " },
        { "       ", "       ", "       " },
    });
    GameState initial = rules::initialState(puzzle);
    const auto rock = std::ranges::find(initial.movables, TileType::RoundRock,
        &GameState::Movable::type);
    CHECK(rock != initial.movables.end());
    rock->sliding = MoveDirection::Right;
    GameplaySession session;
    session.resetToState(initial, initial.players[0].controller);
    session.setStepDurationSeconds(.25f);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    const auto& travel = session.inFlight().front();
    CHECK(travel.legs.size() == 2);
    CHECK(travel.turretShots.size() == 1);
    CHECK(session.takeReadyTurretShots().empty());
    session.advanceActiveAction(.124f);
    CHECK(session.takeReadyTurretShots().empty());
    session.advanceActiveAction(.001f);
    const auto fired = session.takeReadyTurretShots();
    CHECK(fired.size() == 1);
    if (!fired.empty()) {
        CHECK(fired.front().shot.target.kind == EntityKind::Player);
        CHECK(fired.front().impactDelaySeconds == 0.0f);
    }
    CHECK(session.takeReadyTurretShots().empty());
}

void testFreeRoundRockReservesPathAlongsideSlowerPadRider()
{
    TEST("freeRoundRockReservesPathAlongsideSlowerPadRider");
    const Puzzle puzzle = makePuzzle({
        { "WWWWWWWWWW..", "............", "............", "WWWWWWWWWW.." },
        { " \\          ", " R          ", " C          ", " $          " },
        { "            ", "            ", "            ", " \\          " },
    });
    auto initial = rules::initialState(puzzle);
    for (auto& movable : initial.movables) {
        if ((movable.type == TileType::RoundRock && movable.cell.z == 1) ||
            movable.type == TileType::LilyPad) {
            movable.sliding = MoveDirection::Right;
        }
    }
    GameplaySession session;
    session.resetToState(initial, initial.players[0].controller);
    session.setStepDurationSeconds(.25f);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    const auto& travel = session.inFlight().front();
    CHECK(travel.legs.size() > 3);
    CHECK(plans::stepDurationWeight(&puzzle, travel.plan.before, travel.legs.front()) == .5f);
    CHECK(travel.legDurationsSeconds.size() == travel.legs.size());
    session.advanceActiveAction(.75f);
    // The source cell's normal step claim would have expired by now. The
    // skipping route stays reserved while the slower rider is still moving.
    const auto refusals = session.admissionStats().refusedByReservation;
    session.queueMove(MoveDirection::Up);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    CHECK(session.admissionStats().refusedByReservation > refusals);
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state().players[0].cell == cell(1, 2, 1));
}

void testPadCoastAndOrdinarySlideGoAtTheirOwnSpeed()
{
    TEST("padCoastAndOrdinarySlideGoAtTheirOwnSpeed");
    const Puzzle puzzle = makePuzzle({
        { "WWW.....", "........", "........" },
        { " $      ", " I     #", "C       " },
    });
    auto initial = rules::initialState(puzzle);
    for (auto& movable : initial.movables) movable.sliding = MoveDirection::Right;
    GameplaySession session;
    session.resetToState(initial, initial.players[0].controller);
    session.setStepDurationSeconds(.25f);
    // The ice takes .25 seconds for a tile and the pad .8, and neither waits.
    const auto playFor = [&](int quarters) {
        for (int quarter = 0; quarter < quarters; ++quarter) {
            while (session.tryStartNextAction(puzzle, {})) {}
            session.advanceActiveAction(.25f);
            while (session.anyActionComplete()) session.completeActiveAction();
        }
    };
    playFor(1);
    CHECK(session.state().movables[1].cell == cell(2, 1, 1));
    CHECK(session.state().movables[0].cell == cell(1, 0, 1));
    playFor(1);
    CHECK(session.state().movables[1].cell == cell(3, 1, 1));
    CHECK(session.state().movables[0].cell == cell(1, 0, 1));
    playFor(2);
    CHECK(session.state().movables[1].cell == cell(5, 1, 1));
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    playFor(4);
    CHECK(!session.state().movables[0].sliding);
}

// Plays one push to the right and one Activate some time after the push has begun,
// a hundredth of a second at a time.
GameplaySession activateAfterPush(const Puzzle& puzzle, float pressedAt)
{
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(.25f);
    session.queueMove(MoveDirection::Right);
    float time = 0.0f;
    bool pressed = false;
    for (int frame = 0; frame < 400; ++frame) {
        while (session.anyActionComplete()) session.completeActiveAction();
        if (!pressed && time >= pressedAt) {
            session.queueActivate();
            pressed = true;
        }
        while (session.tryStartNextAction(puzzle, {})) {}
        const float dt = session.moving() ? std::min(.01f, session.timeToNextCompletion()) : .01f;
        session.advanceActiveAction(dt);
        time += dt;
    }
    CHECK(!session.moving());
    return session;
}

void testMagicMirrorTakesAStoneOutOfItsSkip()
{
    TEST("magicMirrorTakesAStoneOutOfItsSkip");
    const std::string mirror(1, tileTypeToChar(TileType::MagicMirrorNorthEast));
    const std::string stone(1, tileTypeToChar(TileType::SkippingCrystal));
    const Puzzle puzzle = makePuzzle({
        { "..........", "..WWWWWWW.", "......W...", "......W..." },
        { "          ", "C" + stone + "        ", "          ", "    " + mirror + "     " },
    });
    // It is over the tile in front of the mirror from 0.375 s to 0.5 s, on its way there.
    for (const auto& [pressedAt, end] : { std::pair { .30f, cell(9, 1, 1) }, { .40f, cell(6, 0, 1) },
             { .48f, cell(6, 0, 1) }, { .55f, cell(9, 1, 1) } }) {
        GameplaySession session = activateAfterPush(puzzle, pressedAt);
        CHECK(session.state().movables[0].cell == end);
        CHECK(!session.state().movables[0].sliding);
        CHECK(!session.state().movables[0].fallen);
        GameplaySession restored;
        CHECK(restored.restore(puzzle, session.snapshot()));
        while (session.undoCount() > 0) {
            session.queueUndo();
            runUntilIdle(session, puzzle);
        }
        CHECK(session.state() == rules::initialState(puzzle));
    }
}

void testMagicMirrorTakesAStoneOnTheTileItIsPushedTo()
{
    TEST("magicMirrorTakesAStoneOnTheTileItIsPushedTo");
    const std::string mirror(1, tileTypeToChar(TileType::MagicMirrorNorthEast));
    const std::string stone(1, tileTypeToChar(TileType::SkippingCrystal));
    const Puzzle puzzle = makePuzzle({
        { "..........", "..WWWWWWW.", "....W.....", "....W....." },
        { "          ", "C" + stone + "        ", "          ", "  " + mirror + "       " },
    });
    // The skip that the push has planned does not begin.
    GameplaySession session = activateAfterPush(puzzle, .15f);
    CHECK(session.state().movables[0].cell == cell(4, 0, 1));
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    while (session.undoCount() > 0) {
        session.queueUndo();
        runUntilIdle(session, puzzle);
    }
    CHECK(session.state() == rules::initialState(puzzle));
}

void testMagicMirrorPutsSomethingInTheWayOfASkip()
{
    TEST("magicMirrorPutsSomethingInTheWayOfASkip");
    const std::string mirror(1, tileTypeToChar(TileType::MagicMirrorNorthEast));
    const std::string stone(1, tileTypeToChar(TileType::SkippingCrystal));
    const std::string crystal(1, tileTypeToChar(TileType::Crystal));
    const Puzzle puzzle = makePuzzle({
        { "..........", "..WWWW....", "..........", ".........." },
        { "          ", "C" + stone + "        ", "          ", "      " + mirror + " " + crystal + " " },
    });
    GameplaySession session = activateAfterPush(puzzle, .30f);
    const auto at = [&](TileType type) {
        return *std::ranges::find(session.state().movables, type, &GameState::Movable::type);
    };
    CHECK(at(TileType::Crystal).cell == cell(6, 1, 1));
    CHECK(xy(at(TileType::SkippingCrystal).cell) == xy(cell(5, 1, 1)));
    CHECK(at(TileType::SkippingCrystal).fallen);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    while (session.undoCount() > 0) {
        session.queueUndo();
        runUntilIdle(session, puzzle);
    }
    CHECK(session.state() == rules::initialState(puzzle));
}

int main()
{
    testMagicMirrorTakesAStoneOutOfItsSkip();
    testMagicMirrorTakesAStoneOnTheTileItIsPushedTo();
    testMagicMirrorPutsSomethingInTheWayOfASkip();
    testEngineerGemInventoryCommitsRestoresUndoesAndRestarts();
    testCrumblingFloorCommitRestoreUndoAndRestart();
    testUndoRockLeavingCrumblingFloor();
    testForcePushPickupActivationRestoreUndoAndScreenReset();
    testCombinedPowerupsUseOneActivationAndUndo();
    testRedGateUnlockSurvivesLeavingLightRestoreUndoAndRestart();
    testStationaryYellowBreakCompletesBeforeTheNextMoveAndRestores();
    testOrangeBlockedReportsNameTheLongStepsDestination();
    testPinkBlockedReportsIdentifyTheHeroAndAttemptedEndpoint();
    testPinkOpenEndpointDeathPersistsAndUndoesOutsideTheScreen();
    testReflectedPinkEndpointPersistsAndUndoes();
    testReflectedPinkRejectionReportsTheFinalEndpoint();
    testPinkEndpointDoesNotReadTheLecternBeyondIt();
    testFencedLecternRequiresAnOpenApproach();
    testLongStepLecternInteractionUsesTheDestination();
    testKnightInterceptsTurretWithClericProtectionThroughUndoAndRestore();
    testKnightPushesProtectedClericOverGapWithUndoAndRestore();
    testPaladinPushesFloatingClericOverWater();
    testPaladinCanShoveClericFromBankToBank();
    testPaladinShovesKnightThroughPlanningAndUndo();
    testPadCoastAndOrdinarySlideGoAtTheirOwnSpeed();
    testFreeRoundRockReservesPathAlongsideSlowerPadRider();
    testRoundRockMixedSkipAndPadRideUseActualLegTimes();
    testKeysPressedOnADriftingPadCountFromTheNextTile();
    testRoundRockTurretReactionFiresAtFastLegBoundary();
    testChainedSlideCannotLandOnAMovingPadsOldTop();
    testRockWakeHandsPadToTheStreamClock();
    testStreamCarriesPadAndRiderThroughRestoreAndUndo();
    testFollowingStreamPadsShareTheSlowerMovementClock();
    testBoardingCannotUseTheOldTopOfAMovingLilyPad();
    testRobotPatrolRepeatsWithoutInputAndRestoresAndUndoes();
    testRobotPatrolAndUnrelatedPlayerMoveRunConcurrently();
    testRobotDwellReleasesRiderAndWaitsForBoardingAndUnboarding();
    testRobotDwellsAreIndependentAndForcedPushKeepsNormalTiming();
    testRobotTimingUsesLiveTuningWithoutRetimingAnAdmittedMove();
    testBoardingCannotUseTheOldTopOfAnAlreadyMovingRobot();
    testBoardingCannotUseTheOldTopOfAMovingRock();
    testCyclicSlideSnapshotRestoresReachableEndpointAndRejectsUnreachableEndpoint();
    testLongFiniteSlideSnapshotRestoresAcrossPlannerContinuations();
    testSnapshotReplayStepBudgetAcceptsExactLimitAndRejectsNextStep();
    testPressurePlateChangesSerializeDistantGateMoves();
    testFastPressurePlateCrossingSerializesAndRetriesDistantMovement();
    testLeverStateCommitsRestoresUndoesAndRestarts();
    testActivateButtonsAndMirrorsIsOneUndoableRestorableAction();
    testElevatorRideCommitsUndoesAndRestores();
    testQueueIsBounded();
    testPlanningCachesRefreshAfterWorldAndPolicyChanges();
    testStaleCommandsAreDropped();
    testIceSlideIsSettledAtTheMomentOfThePush();
    testAnEntityInFlightCannotBeTakenBySomethingElse();
    testSnapshotMidFlightRestoresFromTheCommittedState();
    testBeltCarriesARiderOneActionPerStep();
    testQueuedCommandsGoAheadOfAmbientMotion();
    testGoldenTraceIsReproducible();
    testPlayerMovesAlongsideASlideItCannotDisturb();
    testPlayerFollowsIntoACellTheSlideHasPassed();
    testPlayerDirectlyFollowsBehindASlide();
    testCommandRefusedByAClaimIsRequeuedNotLost();
    testConcurrentPlayHistoryRoundTrips();
    testMoveCommitsAfterAnimation();
    testAuthoredHeroesMoveIndependentlyAndCycleInPlacementOrder();
    testBardSingsOnlyWhileSheIsPlayed();
    testActiveHeroCharacterFollowsSelectionAndCopies();
    testPushMetadata();
    testPushedRockCarriesStackThroughCommitRestoreAndUndo();
    testUndoRoundTrip();
    testCompletedActionTelemetryTracksLongUndoLoop();
    testContiguousUndoWalksOriginalHistory();
    testRestart();
    testUndoPausesAutomaticMotion();
    testActionTimingClampsAndIgnoresNegativeDelta();
    testQueuedCommandsWaitForActiveAction();
    testBlockedQueuedCommandDoesNotStarveNextCommand();
    testDeadPlayerDiscardsCommandsUntilUndo();
    testHeroesDoNotWalkToTheirDeathAndUndoOneThatWasCarried();
    testRestartCanBeUndone();
    testNewMoveAfterUndoCreatesCleanHistoryBranch();
    testPlayerMoveCountTracksUndoAndRestart();
    testSnapshotRestoresExactStateAndUndoStack();
    testCheckpointKeepsAUsableHeroAfterCrystallization();
    testCheckpointPreservesHeroAndCrystalFacing();
    testResetClearsUndoStackForNewScreen();
    testSnapshotRestoreAcceptsRestartHistory();
    testInvalidSnapshotIsRejectedWithoutMutation();
    testMirrorActionIsInstantUndoableAndRestorable();
    testMirrorDuplicationIsInstantUndoableAndRestorable();
    testMirrorCloneMovementAndMergeRestoreUndo();
    testMirrorPushCommitsRestoresAndUndoes();

    if (failures == 0) {
        std::cout << "GameplaySessionTests: " << checks << " checks passed\n";
        return 0;
    }

    std::cerr << "GameplaySessionTests: " << failures << " of " << checks << " checks failed\n";
    return 1;
}
