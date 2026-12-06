// Headless tests for gameplay orchestration between input commands and the
// pure Rules module. No SDL, Vulkan, rendering, or animation dependencies.

#include "TestHarness.hpp"

#include "engine/GameplaySession.hpp"
#include "engine/PlayerProfile.hpp"

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace sokoban;

Level makeLevel(const std::vector<std::vector<std::string>>& layers)
{
    std::vector<std::string> lines;
    for (std::size_t layer = 0; layer < layers.size(); ++layer) {
        lines.push_back("@layer " + std::to_string(layer));
        lines.insert(lines.end(), layers[layer].begin(), layers[layer].end());
        lines.emplace_back();
    }
    return Level::loadFromLines(lines, "test level");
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

// Runs the world until nothing is left in flight, admitting whatever becomes
// admissible on the way.
//
// Advances in whole completion boundaries rather than fixed slices, which is
// what `GameplayLoop` does and for the same reason: stepping over a completion
// commits an action late and plans whatever follows from a state that never
// existed.
void runUntilIdle(GameplaySession& session, const Level& level, int maxSteps = 256)
{
    for (int guard = 0; guard < maxSteps; ++guard) {
        // Admit first, then advance - the same order `GameplayLoop` uses.
        // Testing `moving()` before admitting would stop dead on a world that
        // is idle but has ambient motion still owed to it, which is exactly the
        // state a belt is in between one rider's step and the next.
        while (session.tryStartNextAction(level, {})) {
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
    const Level level = makeLevel({
        { "...." },
        { " C  " },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.2f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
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
    const Level level = Level::loadFromLines({
        "@character engineer",
        "@gem {\"cell\":[1,0,1]}",
        "@gem {\"cell\":[2,0,1]}",
        "@gemreceiver {\"cell\":[3,0,1]}",
        "@gemreceiver {\"cell\":[4,0,1]}",
        "@layer 0", ".......", "@layer 1", "CRRPP  ",
    }, "engineer inventory session");
    GameplaySession session;
    session.reset(level);
    const auto initial = session.state();
    const auto moveRight = [&] {
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(level, {}));
        finishAction(session);
    };
    const auto handleGem = [&] {
        const auto before = session.state();
        session.queueHandleGem();
        CHECK(session.tryStartNextAction(level, {}));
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
    CHECK(restored.restore(level, held));
    CHECK(restored.snapshot() == held);

    moveRight();
    handleGem();
    CHECK(session.state().players[0].carriedGems == std::vector<EntityId> { inventory.front() });
    CHECK(rules::isGemReceiverActive(level, session.state(), { 3, 0, 1 }));
    CHECK(session.playerMoveCount() == 3);
    const auto placed = session.snapshot();
    CHECK(restored.restore(level, placed));
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state().players[0].carriedGems == inventory);
    CHECK(!rules::isGemReceiverActive(level, restored.state(), { 3, 0, 1 }));

    moveRight();
    handleGem();
    CHECK(session.state().players[0].carriedGems.empty());
    CHECK(rules::gemReceiversFilled(level, session.state()));
    session.queueRestart();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == initial);
    CHECK(session.playerMoveCount() == 0);
}

void testForcePushPickupActivationRestoreUndoAndScreenReset()
{
    TEST("forcePushPickupActivationRestoreUndoAndScreenReset");
    Level::Definition definition {
        .layers = { { "......", "......" }, { "C R#  ", "      " } },
        .character = CharacterType::Engineer,
    };
    definition.layers[1][0][1] = tileTypeToChar(TileType::PowerupForcePush);
    definition.layers[1][0][4] = tileTypeToChar(TileType::PowerupForcePush);
    const Level level = Level::loadFromDefinition(definition, "force push session");
    GameplaySession session;
    session.reset(level);
    const auto initial = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].abilities(level.character()).has(CharacterAbility::ForcePush));
    CHECK(session.state().collectedPowerups == std::vector<GridPosition3> { cell(1, 0, 1) });
    const auto collected = session.snapshot();
    GameplaySession restored;
    CHECK(restored.restore(level, collected));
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
        target.reset(level);
        const auto untouched = target.snapshot();
        CHECK(!target.restore(level, invalid));
        CHECK(target.snapshot() == untouched);
    }
    auto invalidGrant = collected;
    invalidGrant.state.players[0].abilityGrants.flags = 0;
    invalidGrant.undoStack.back().after.players[0].abilityGrants.flags = 0;
    CHECK(!restored.restore(level, invalidGrant));
    CHECK(restored.snapshot() == collected);

    session.queueActivate();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(session.state().movables[0].cell == cell(4, 0, 1));
    CHECK(session.state().collectedPowerups == collected.state.collectedPowerups);
    const auto pushed = session.snapshot();
    CHECK(restored.restore(level, pushed));
    CHECK(restored.snapshot() == pushed);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == collected.state);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);

    session.queueRestart();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == initial);
    const Level nextScreen = Level::loadFromDefinition({
        .layers = { { "..." }, { "C  " } }, .character = CharacterType::Engineer,
    }, "screen without powerup");
    restored.reset(nextScreen);
    CHECK(restored.state().collectedPowerups.empty());
    CHECK(!restored.state().players[0].abilities(nextScreen.character()).has(CharacterAbility::ForcePush));
}

void testStationaryYellowBreakCompletesBeforeTheNextMoveAndRestores()
{
    TEST("stationaryYellowBreakCompletesBeforeTheNextMoveAndRestores");
    std::vector<std::vector<std::string>> layers {
        { ".....", "....." }, { "     ", "C R# " },
    };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterYellowSouth);
    layers[1][1][2] = tileTypeToChar(TileType::Crystal);
    const Level level = makeLevel(layers);
    GameplaySession session;
    session.reset(level);
    // Arrive in Yellow already facing the crystal: the breaking action
    // itself must hold the hero even without a facing or position change.
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    const GameState beforeBreak = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().after.players == beforeBreak.players);
    CHECK(session.takeBlockedSteps().empty());
    CHECK(session.activeAction().after.movables[1].dead);
    session.queueMove(MoveDirection::Left);
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state() == beforeBreak);
    finishAction(session);
    CHECK(session.state().players == beforeBreak.players);
    CHECK(session.state().movables[1].dead);

    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == beforeBreak);

    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(0, 1, 1));
}

void testRedGateUnlockSurvivesLeavingLightRestoreUndoAndRestart()
{
    TEST("redGateUnlockSurvivesLeavingLightRestoreUndoAndRestart");
    Level::Definition definition {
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
    const Level level = Level::loadFromDefinition(definition, "red gate checkpoint");
    GameplaySession session;
    session.reset(level);
    const auto before = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.takeBlockedSteps().empty());
    CHECK(session.activeAction().after.players[0].cell == before.players[0].cell);
    CHECK(session.activeAction().after.unlockedGates ==
        std::vector<GridPosition3> { cell(2, 1, 1) });
    CHECK(session.state() == before);
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    finishAction(session);
    CHECK(session.state().players[0].cell == before.players[0].cell);
    CHECK(rules::isGateOpen(level, session.state(), *level.gateAt(cell(2, 1, 1))));
    const auto checkpoint = session.snapshot();
    GameplaySession restored;
    CHECK(restored.restore(level, checkpoint));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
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
        target.reset(level);
        const auto untouched = target.snapshot();
        CHECK(!target.restore(level, invalid));
        CHECK(target.snapshot() == untouched);
    }
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 1, 1));
    CHECK(session.state().unlockedGates == checkpoint.state.unlockedGates);
    CHECK(rules::isGateOpen(level, session.state(), *level.gateAt(cell(2, 1, 1))));
    session.queueRestart();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == before);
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
        const Level level = Level::loadFromDefinition(
            { .layers = layers }, "long step lectern");
        GameplaySession session;
        session.reset(level);
        const GameState before = session.state();
        session.queueMove(MoveDirection::Right);
        if (destinationBook) {
            CHECK(!session.tryStartNextAction(level, {}));
            CHECK(session.readingLectern() == cell(3, 2, 1));
            CHECK(session.state() == before);
            CHECK(session.playerMoveCount() == 0);
            session.queueMove(MoveDirection::Down);
            CHECK(session.tryStartNextAction(level, {}));
            CHECK(!session.readingLectern());
            finishAction(session);
            CHECK(session.state().players[0].cell == cell(1, 4, 1));
        } else {
            CHECK(session.tryStartNextAction(level, {}));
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
        const Level level = Level::loadFromDefinition({ .layers = layers }, "pink lectern endpoint");
        GameplaySession session;
        session.reset(level);
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(level, {}) == (bookX == 5));
        CHECK(!session.readingLectern());
        if (bookX == 5) finishAction(session);
        const auto endpoint = session.state();
        CHECK(endpoint.players[0].cell == cell(bookX - 1, 2, 1));
        session.queueMove(MoveDirection::Right);
        CHECK(!session.tryStartNextAction(level, {}));
        CHECK(!session.readingLectern());
        CHECK(session.state() == endpoint);
        // Leaving the beam through its side remains an ordinary local step.
        session.queueMove(MoveDirection::Up);
        CHECK(session.tryStartNextAction(level, {}));
        finishAction(session);
        CHECK(session.state().players[0].cell == cell(bookX - 1, 1, 1));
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
        const Level level = Level::loadFromDefinition({ .layers = layers }, "pink blocked reports");
        GameState initial = rules::initialState(level);
        initial.players[0].character = CharacterType::Knight;
        const EntityId controller = initial.players[0].controller;
        if (sharedCopyMoves) initial.players.back().controller = controller;
        GameplaySession session;
        session.resetToState(initial, controller);
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(level, {}) == sharedCopyMoves);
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
                CHECK(!session.tryStartNextAction(level, held));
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
    const Level level = Level::loadFromDefinition({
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
    session.reset(level);
    const GameState before = session.state();
    session.queueActivate();
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    CHECK(session.activeAction().after.activeButtons.size() == 2);
    CHECK(session.activeAction().after.players[0].cell == cell(0, 2, 1));
    CHECK(session.activeAction().after.players[1].cell == cell(10, 2, 1));
    finishAction(session);
    const GameState pressed = session.state();
    CHECK(session.undoCount() == 1);
    CHECK(session.mirrorActivationSequence() == 1);
    CHECK(session.playerMoveCount() == 0);
    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == pressed);
    session.queueMove(MoveDirection::Down);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().activeButtons.empty());
    CHECK(!rules::isGateOpen(level, session.state(), level.gates()[0]));
    CHECK(restored.restore(level, session.snapshot()));
    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == pressed);
    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == before);

    // A button-only activation still creates a saveable action without
    // emitting mirror-specific particles or sounds.
    const Level buttonOnly = Level::loadFromDefinition({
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
    CHECK(session.state().activeButtons.size() == 1);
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
    const Level level = Level::loadFromDefinition({
        .layers = { { "...." }, { "Q  G" } },
        .gates = { { .cell = cell(3, 0, 1),
                     .pressurePlates = { cell(0, 0, 1) } } },
        .plates = { { cell(0, 0, 1), TileType::LeverEast } },
    }, "lever session");
    GameplaySession session;
    session.reset(level);
    const GameState before = session.state();
    session.queueActivate();
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.state() == before);
    CHECK(session.activeAction().after.activeLevers.size() == 1);
    finishAction(session);
    const GameState on = session.state();
    CHECK(rules::isGateOpen(level, on, level.gates()[0]));
    CHECK(session.mirrorActivationSequence() == 0);
    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == on);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().activeLevers == on.activeLevers);
    CHECK(restored.restore(level, session.snapshot()));
    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == on);
    session.queueActivate();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().activeLevers.empty());
    CHECK(restored.restore(level, session.snapshot()));
    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == on);
    session.queueRestart();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == before);
    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == on);
    CHECK(restored.restore(level, session.snapshot()));
}

void testAuthoredHeroesMoveIndependentlyAndCycleInPlacementOrder()
{
    TEST("authoredHeroesMoveIndependentlyAndCycleInPlacementOrder");
    const Level level = makeLevel({
        { ".....", ".....", "....." },
        { "Q    ", "K    ", "Q    " },
    });
    GameplaySession session;
    session.reset(level);

    CHECK(session.state().players.size() == 3);
    CHECK(session.activeHeroController() ==
        session.state().players[0].controller);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(session.state().players[1].cell == cell(0, 1, 1));
    CHECK(session.state().players[2].cell == cell(0, 2, 1));

    session.cycleActiveHero();
    CHECK(session.activeHeroController() ==
        session.state().players[1].controller);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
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

void testActiveHeroCharacterFollowsSelectionAndCopies()
{
    TEST("activeHeroCharacterFollowsSelectionAndCopies");
    const Level level = makeLevel({ { "....." }, { "QB K " } });
    GameplaySession session;
    session.reset(level);
    CHECK(session.activeHeroCharacter() == CharacterType::Rogue);
    session.cycleActiveHero();
    CHECK(session.activeHeroCharacter() == CharacterType::Bard);
    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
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
    const auto level = Level::loadFromDefinition({
        .layers = { { ".....", "....." }, { "e  C ", "  K  " } },
        .character = CharacterType::Cleric,
    }, "Cleric intercept session");
    GameplaySession session;
    session.reset(level);
    session.cycleActiveHero();
    CHECK(session.activeHeroCharacter() == CharacterType::Knight);
    const auto before = session.state();
    session.queueMove(MoveDirection::Up);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(!session.projectedState().players[1].dead);
    session.advanceActiveAction(session.activeActionDuration());
    const auto shots = session.takeReadyTurretShots();
    CHECK(shots.size() == 1);
    if (!shots.empty()) CHECK(shots[0].shot.target.id == before.players[1].id);
    session.completeActiveAction();
    CHECK(session.state().players[1].cell == cell(2, 0, 1));
    CHECK(!session.state().players[1].dead);
    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == before);
}

void testKnightPushesProtectedClericOverGapWithUndoAndRestore()
{
    TEST("Knight pushes a protected Cleric past the board with correct history and checkpoint restore");
    const auto level = Level::loadFromDefinition({
        .layers = { { "....   ..." }, { "e KC      " } },
        .character = CharacterType::Cleric,
    }, "Cleric shared gravity shove");
    GameplaySession session;
    session.reset(level);
    const auto before = session.state();
    CHECK(session.activeHeroCharacter() == CharacterType::Knight);
    constexpr int pushes = 12;
    for (int step = 1; step <= pushes; ++step) {
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(level, {}));
        CHECK(session.activeAction().playerPushing);
        CHECK(session.projectedState().players[1].cell == cell(3 + step, 0, 1));
        CHECK(!session.projectedState().players[1].dead);
        finishAction(session);
    }
    CHECK(session.state().players[0].cell == cell(2 + pushes, 0, 1));
    CHECK(session.state().players[1].cell == cell(3 + pushes, 0, 1));
    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    for (int step = 0; step < pushes; ++step) {
        session.queueUndo();
        CHECK(session.tryStartNextAction(level, {}));
        finishAction(session);
    }
    CHECK(session.state() == before);
}

void testPaladinPushesFloatingClericOverWater()
{
    TEST("Paladin pushes a directly threatened Cleric over water through planning and undo");
    const auto level = Level::loadFromDefinition({
        .layers = { { "....W....." }, { "  QC     w" } },
        .character = CharacterType::Cleric,
    }, "Cleric water shove session");
    GameplaySession session;
    session.reset(level);
    CHECK(session.activeHeroCharacter() == CharacterType::Rogue);
    const auto before = session.state();
    CHECK(rules::clericGravityProtection(level, before)[1]);

    session.queueMove(MoveDirection::Right);
    const bool started = session.tryStartNextAction(level, {});
    CHECK(started);
    if (!started) return;
    const auto& action = session.activeAction();
    CHECK(action.playerPushing);
    CHECK(action.after.players[0].cell == cell(3, 0, 1));
    CHECK(action.after.players[1].cell == cell(4, 0, 1));
    CHECK(!action.after.players[1].dead);
    CHECK(!action.after.players[1].drowned);
    CHECK(rules::clericGravityProtection(level, action.after)[1]);
    finishAction(session);

    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    const bool undoStarted = restored.tryStartNextAction(level, {});
    CHECK(undoStarted);
    if (!undoStarted) return;
    finishAction(restored);
    CHECK(restored.state() == before);
}

void testPushMetadata()
{
    TEST("pushMetadata");
    const Level level = makeLevel({
        { "....." },
        { " CR  " },
    });
    GameplaySession session;
    session.reset(level);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().playerPushing);
    CHECK(session.activeAction().after.players[0].cell == cell(2, 0, 1));
    CHECK(session.activeAction().after.movables[0].cell == cell(3, 0, 1));
}

void testPushedRockCarriesStackThroughCommitRestoreAndUndo()
{
    TEST("pushedRockCarriesStackThroughCommitRestoreAndUndo");
    const Level level = makeLevel({ { "....." }, { "CR   " },
        { " R   " }, { " C   " } });
    GameplaySession session;
    session.reset(level);
    const GameState initial = session.state();

    for (int x = 2; x <= 3; ++x) {
        session.queueMove(MoveDirection::Right);
        const bool started = session.tryStartNextAction(level, {});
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
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    for (int x = 2; x >= 1; --x) {
        restored.queueUndo();
        const bool started = restored.tryStartNextAction(level, {});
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
    const auto level = Level::loadFromDefinition({
        .layers = { { ".....   .." }, { "e QC      " } },
        .character = CharacterType::Cleric,
    }, "Cleric bank to bank");
    GameplaySession session;
    session.reset(level);
    const auto before = session.state();
    CHECK(session.activeHeroCharacter() == CharacterType::Rogue);

    for (int step = 1; step <= 6; ++step) {
        session.queueMove(MoveDirection::Right);
        const bool started = session.tryStartNextAction(level, {});
        CHECK(started);
        if (!started) return;
        CHECK(session.activeAction().playerPushing);
        finishAction(session);
        CHECK(session.state().players[0].cell == cell(2 + step, 0, 1));
        CHECK(session.state().players[1].cell == cell(3 + step, 0, 1));
        CHECK(!rules::anyPlayerDead(session.state()));
    }

    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    for (int step = 0; step < 6; ++step) {
        restored.queueUndo();
        const bool started = restored.tryStartNextAction(level, {});
        CHECK(started);
        if (!started) return;
        finishAction(restored);
    }
    CHECK(restored.state() == before);
}

void testPaladinShovesKnightThroughPlanningAndUndo()
{
    TEST("Paladin shoves a Knight it does not control, through planning, undo and restore");
    const auto level = Level::loadFromDefinition({
        .layers = { { "......" }, { "QK   #" } },
    }, "Paladin shoves Knight");
    GameplaySession session;
    session.reset(level);
    const auto before = session.state();
    CHECK(session.activeHeroCharacter() == CharacterType::Rogue);
    CHECK(before.players[1].character == CharacterType::Knight);

    for (int step = 1; step <= 3; ++step) {
        session.queueMove(MoveDirection::Right);
        const bool started = session.tryStartNextAction(level, {});
        CHECK(started);
        if (!started) return;
        CHECK(session.activeAction().playerPushing);
        finishAction(session);
        CHECK(session.state().players[0].cell == cell(step, 0, 1));
        CHECK(session.state().players[1].cell == cell(1 + step, 0, 1));
    }
    // The Knight is against the wall now: one hero and nowhere for it to go.
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.state().players[0].cell == cell(3, 0, 1));

    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    for (int step = 0; step < 3; ++step) {
        restored.queueUndo();
        const bool started = restored.tryStartNextAction(level, {});
        CHECK(started);
        if (!started) return;
        finishAction(restored);
    }
    CHECK(restored.state() == before);
}

void testUndoRoundTrip()
{
    TEST("undoRoundTrip");
    const Level level = makeLevel({
        { "...." },
        { " C  " },
    });
    GameplaySession session;
    session.reset(level);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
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
    CHECK(session.tryStartNextAction(level, {}));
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
    // The plate is on the platform: stepping onto it rides it up to layer 2.
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "....=." },
            { "  C P." },
            { "     ." },
            { "      " },
        },
        .elevators = { Level::Elevator {
            .cell = { 4, 0, 0 },
            .pressurePlates = { { 4, 0, 1 } },
            .levels = { 0, 2 },
        } },
    }, "elevator session");
    GameplaySession session;
    session.reset(level);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().after.elevators[0].cell == cell(4, 0, 2));
    finishAction(session);
    CHECK(session.state().elevators[0].cell == cell(4, 0, 2));
    CHECK(session.state().elevators[0].phase == 1);
    CHECK(session.state().players[0].cell == cell(4, 0, 3));

    // A checkpoint of the ride replays and restores.
    const GameplaySession::Snapshot snapshot = session.snapshot();
    GameplaySession restored;
    CHECK(restored.restore(level, snapshot));
    CHECK(restored.state() == session.state());

    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().elevators[0].cell == cell(4, 0, 0));
    CHECK(session.state().elevators[0].phase == 0);
    CHECK(session.state().players[0].cell == cell(3, 0, 1));
}

void testCompletedActionTelemetryTracksLongUndoLoop()
{
    TEST("completedActionTelemetryTracksLongUndoLoop");
    const Level level = makeLevel({
        { "...." },
        { " C  " },
    });
    const GameState initialState = rules::initialState(level);
    GameplaySession session;
    session.reset(level);

    constexpr std::size_t pairCount = 1000;
    for (std::size_t pair = 0; pair < pairCount; ++pair) {
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(level, {}));
        finishAction(session);

        session.queueUndo();
        CHECK(session.tryStartNextAction(level, {}));
        finishAction(session);
    }

    CHECK(session.completedActionCount() == pairCount * 2);
    CHECK(session.undoCount() == 0);
    CHECK(session.playerMoveCount() == 0);
    CHECK(session.state() == initialState);

    session.reset(level);
    CHECK(session.completedActionCount() == 0);
}

void testContiguousUndoWalksOriginalHistory()
{
    TEST("contiguousUndoWalksOriginalHistory");
    const Level level = makeLevel({
        { "....." },
        { " C   " },
    });
    GameplaySession session;
    session.reset(level);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(3, 0, 1));

    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));

    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));

    session.queueUndo();
    CHECK(!session.tryStartNextAction(level, {}));
}

void testRestart()
{
    TEST("restart");
    const Level level = makeLevel({
        { "...." },
        { " C  " },
    });
    GameplaySession session;
    session.reset(level);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);

    session.queueRestart();
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().after == rules::initialState(level));
    finishAction(session);
    CHECK(session.state() == rules::initialState(level));
}

void testUndoPausesAutomaticMotion()
{
    TEST("undoPausesAutomaticMotion");
    const Level level = makeLevel({
        { "....." },
        { " C>  " },
    });
    GameplaySession session;
    session.reset(level);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));

    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(3, 0, 1));

    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    CHECK(!session.tryStartNextAction(level, {}));
}

void testActionTimingClampsAndIgnoresNegativeDelta()
{
    TEST("actionTimingClampsAndIgnoresNegativeDelta");
    const Level level = makeLevel({
        { "..." },
        { "C  " },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.25f);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));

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
    const Level level = makeLevel({
        { "...." },
        { "C   " },
    });
    GameplaySession session;
    session.reset(level);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));

    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
}

void testBlockedQueuedCommandDoesNotStarveNextCommand()
{
    TEST("blockedQueuedCommandDoesNotStarveNextCommand");
    const Level level = makeLevel({
        { "...", "..." },
        { "#  ", "C  " },
    });
    GameplaySession session;
    session.reset(level);
    session.queueMove(MoveDirection::Up);
    session.queueMove(MoveDirection::Right);

    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().after.players[0].cell == cell(1, 1, 1));
}

void testDeadPlayerDiscardsCommandsUntilUndo()
{
    TEST("deadPlayerDiscardsCommandsUntilUndo");
    const Level level = makeLevel({
        { "..W" },
        { "C> " },
    });
    GameplaySession session;
    session.reset(level);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(!session.state().players[0].dead);

    // The conveyor carries the player into water as a separate action.
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    CHECK(session.state().players[0].dead);

    session.queueRestart();
    session.queueMove(MoveDirection::Left);
    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().reversed);
    finishAction(session);
    CHECK(!session.state().players[0].dead);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
}

void testLethalWalkCountsAndCanBeUndoneAfterRestore()
{
    TEST("walking into water or the void commits an undoable move");
    for (const bool water : { false, true }) {
        const auto level = makeLevel({ { water ? ".W." : ". ." }, { "C  " } });
        GameplaySession session;
        session.reset(level);
        const auto before = session.state();
        session.queueMove(MoveDirection::Right);
        const bool started = session.tryStartNextAction(level, {});
        CHECK(started);
        if (!started) return;
        finishAction(session);
        CHECK(session.playerMoveCount() == 1);
        CHECK(session.state().players[0].cell == cell(1, 0, water ? 1 : 0));
        CHECK(session.state().players[0].dead);
        CHECK(session.state().players[0].drowned == water);

        GameplaySession restored;
        CHECK(restored.restore(level, session.snapshot()));
        CHECK(restored.state() == session.state());
        restored.queueUndo();
        const bool undoStarted = restored.tryStartNextAction(level, {});
        CHECK(undoStarted);
        if (!undoStarted) return;
        finishAction(restored);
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
        const Level level = Level::loadFromDefinition({ .layers = layers }, "reflected pink save");
        GameplaySession session;
        session.reset(level);
        const GameState before = session.state();
        session.queueMove(MoveDirection::Right);
        const bool started = session.tryStartNextAction(level, {});
        CHECK(started);
        if (!started) continue;
        finishAction(session);
        CHECK(session.state().players[0].cell == cell(3, open ? -1 : 3, open ? 0 : 1));
        CHECK(session.state().players[0].dead == open);
        CHECK(session.playerMoveCount() == 1);
        PlayerProfile profile;
        profile.overworldCheckpoint = PlayerProfile::OverworldCheckpoint {
            .activeScreen = 1, .session = session.snapshot(),
        };
        const auto decoded = decodePlayerProfile(profile.serialize(ProfileSections::ProgressOnly));
        CHECK(decoded.profile.overworldCheckpoint.has_value());
        if (!decoded.profile.overworldCheckpoint) continue;
        GameplaySession restored;
        CHECK(restored.restore(level, decoded.profile.overworldCheckpoint->session));
        CHECK(restored.state() == session.state());
        restored.queueUndo();
        const bool undoStarted = restored.tryStartNextAction(level, {});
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
        const Level level = Level::loadFromDefinition({ .layers = layers }, "reflected pink blocked report");
        GameplaySession session;
        session.reset(level);
        const GameState before = session.state();
        session.queueMove(MoveDirection::Right);
        CHECK(!session.tryStartNextAction(level, {}));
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
        const Level level = Level::loadFromDefinition({ .layers = layers }, "pink open endpoint save");
        GameplaySession session;
        session.reset(level);
        const GameState before = session.state();
        session.queueMove(left ? MoveDirection::Left : MoveDirection::Right);
        const bool started = session.tryStartNextAction(level, {});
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
        CHECK(decoded.profile.overworldCheckpoint.has_value());
        if (!decoded.profile.overworldCheckpoint) continue;
        GameplaySession restored;
        CHECK(restored.restore(level, decoded.profile.overworldCheckpoint->session));
        CHECK(restored.state() == session.state());
        restored.queueUndo();
        const bool undoStarted = restored.tryStartNextAction(level, {});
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
    const Level level = makeLevel({
        { "...." },
        { "C   " },
    });
    GameplaySession session;
    session.reset(level);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    const GameState moved = session.state();

    session.queueRestart();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == rules::initialState(level));

    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == moved);
}

void testNewMoveAfterUndoCreatesCleanHistoryBranch()
{
    TEST("newMoveAfterUndoCreatesCleanHistoryBranch");
    const Level level = makeLevel({
        { "....." },
        { " C   " },
    });
    GameplaySession session;
    session.reset(level);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(3, 0, 1));

    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));

    session.queueMove(MoveDirection::Left);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));

    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    session.queueUndo();
    CHECK(!session.tryStartNextAction(level, {}));
}

void testPlayerMoveCountTracksUndoAndRestart()
{
    TEST("playerMoveCountTracksUndoAndRestart");
    const Level level = makeLevel({
        { "....." },
        { " C   " },
    });
    GameplaySession session;
    session.reset(level);
    CHECK(session.playerMoveCount() == 0);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.playerMoveCount() == 1);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.playerMoveCount() == 2);

    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.playerMoveCount() == 1);

    session.queueRestart();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.playerMoveCount() == 0);

    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.playerMoveCount() == 1);
}

void testSnapshotRestoresExactStateAndUndoStack()
{
    TEST("snapshotRestoresExactStateAndUndoStack");
    const Level level = makeLevel({
        { "....." },
        { " C   " },
    });
    GameplaySession original;
    original.reset(level);
    original.queueMove(MoveDirection::Right);
    CHECK(original.tryStartNextAction(level, {}));
    finishAction(original);
    original.queueMove(MoveDirection::Right);
    CHECK(original.tryStartNextAction(level, {}));
    finishAction(original);

    const GameplaySession::Snapshot saved = original.snapshot();
    CHECK(saved.undoStack.size() == 2);
    CHECK(saved.state.players[0].cell == cell(3, 0, 1));
    CHECK(saved.playerMoveCount == 2);

    GameplaySession restored;
    CHECK(restored.restore(level, saved));
    CHECK(restored.snapshot() == saved);
    CHECK(restored.undoCount() == 2);
    CHECK(restored.completedActionCount() == 0);

    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state().players[0].cell == cell(2, 0, 1));
    CHECK(restored.playerMoveCount() == 1);
    CHECK(restored.undoCount() == 1);
    CHECK(restored.completedActionCount() == 1);
}

void testPreFacingCheckpointRecoversHeroAndCrystalHistory()
{
    TEST("preFacingCheckpointRecoversHeroAndCrystalHistory");
    const Level level = Level::loadFromLines({
        "@ranger {\"cell\":[0,0,1]}",
        "@druid {\"cell\":[2,0,1]}",
        "@layer 0", ".....",
        "@layer 1", "C C  ",
    }, "pre-facing checkpoint");
    GameplaySession original;
    original.reset(level);
    original.queueMove(MoveDirection::Right);
    CHECK(original.tryStartNextAction(level, {}));
    finishAction(original);
    original.cycleActiveHero();
    for (int i = 0; i < 2; ++i) {
        original.queueMove(MoveDirection::Left);
        CHECK(original.tryStartNextAction(level, {}));
        finishAction(original);
    }

    const auto saved = original.snapshot();
    CHECK(saved.undoStack.size() == 3);
    if (saved.undoStack.size() != 3) return;
    const auto& crystals = saved.undoStack[1].after.movables;
    CHECK(crystals.size() == 1 && crystals.front().crystalOrigin.has_value());
    if (crystals.size() != 1 || !crystals.front().crystalOrigin) return;
    CHECK(crystals.front().crystalOrigin->facing == MoveDirection::Right);

    const auto omitFacing = [](GameState& state) {
        for (auto& player : state.players) {
            player.facing.reset();
        }
        for (auto& movable : state.movables) {
            if (movable.crystalOrigin) {
                movable.crystalOrigin->facing.reset();
            }
        }
    };
    auto legacy = saved;
    omitFacing(legacy.state);
    for (auto& action : legacy.undoStack) {
        omitFacing(action.before);
        omitFacing(action.after);
    }
    PlayerProfile profile;
    profile.overworldCheckpoint = PlayerProfile::OverworldCheckpoint {
        .activeScreen = 1,
        .session = legacy,
    };
    const auto encoded = profile.serialize(ProfileSections::ProgressOnly);
    CHECK(encoded.find("\"facing\"") == std::string::npos);
    const auto decoded = decodePlayerProfile(encoded);
    CHECK(decoded.profile.overworldCheckpoint.has_value());
    if (!decoded.profile.overworldCheckpoint) return;

    GameplaySession restored;
    CHECK(restored.restore(level, decoded.profile.overworldCheckpoint->session));
    CHECK(restored.snapshot() == saved);

    auto corrupted = legacy;
    corrupted.undoStack[0].after.players.front().facing = MoveDirection::Left;
    CHECK(!restored.restore(level, corrupted));
    corrupted = legacy;
    corrupted.undoStack[1].after.movables.front().crystalOrigin->facing = MoveDirection::Up;
    CHECK(!restored.restore(level, corrupted));
    corrupted = legacy;
    corrupted.undoStack[1].after.movables.front().quarterTurns = 1;
    CHECK(!restored.restore(level, corrupted));
    CHECK(restored.snapshot() == saved);

    for (auto action = saved.undoStack.rbegin(); action != saved.undoStack.rend(); ++action) {
        restored.queueUndo();
        CHECK(restored.tryStartNextAction(level, {}));
        finishAction(restored);
        CHECK(restored.state() == action->before);
        CHECK(restored.playerMoveCount() == action->playerMoveCountBefore);
    }
}

void testResetClearsUndoStackForNewScreen()
{
    TEST("resetClearsUndoStackForNewScreen");
    const Level firstScreen = makeLevel({
        { "...." },
        { " C  " },
    });
    const Level nextScreen = makeLevel({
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
    const Level level = makeLevel({
        { "...." },
        { " C  " },
    });
    GameplaySession original;
    original.reset(level);
    original.queueMove(MoveDirection::Right);
    CHECK(original.tryStartNextAction(level, {}));
    finishAction(original);
    const GameState moved = original.state();

    original.queueRestart();
    CHECK(original.tryStartNextAction(level, {}));
    finishAction(original);
    CHECK(original.state() == rules::initialState(level));

    GameplaySession restored;
    CHECK(restored.restore(level, original.snapshot()));
    CHECK(restored.undoCount() == 2);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == moved);
    CHECK(restored.playerMoveCount() == 1);
}

void testInvalidSnapshotIsRejectedWithoutMutation()
{
    TEST("invalidSnapshotIsRejectedWithoutMutation");
    const Level level = makeLevel({
        { "...." },
        { " C  " },
    });
    GameplaySession source;
    source.reset(level);
    source.queueMove(MoveDirection::Right);
    CHECK(source.tryStartNextAction(level, {}));
    finishAction(source);

    GameplaySession::Snapshot corrupted = source.snapshot();
    corrupted.undoStack.front().before.players[0].cell.x += 1;

    GameplaySession target;
    target.reset(level);
    const GameplaySession::Snapshot beforeRestore = target.snapshot();
    CHECK(!target.restore(level, corrupted));
    CHECK(target.snapshot() == beforeRestore);

    corrupted = source.snapshot();
    corrupted.undoStack.front().after.players[0].cell.x += 10;
    corrupted.state = corrupted.undoStack.front().after;
    CHECK(!target.restore(level, corrupted));
    CHECK(target.snapshot() == beforeRestore);
}

void testCyclicSlideSnapshotRestoresReachableEndpointAndRejectsUnreachableEndpoint()
{
    TEST("cyclicSlideSnapshotRestoresReachableEndpointAndRejectsUnreachableEndpoint");
    Level::Definition definition {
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
    const Level level = Level::loadFromDefinition(definition, "cyclic slide checkpoint");
    const GameState initial = rules::initialState(level);
    const GameState first = rules::step(level, initial, MoveDirection::Right);
    const GameState reachable = rules::step(level, first, std::nullopt);
    CHECK(first != initial);
    CHECK(reachable != first);
    CHECK(reachable.movables[0].sliding.has_value());
    CHECK(!reachable.movables[0].fallen);

    // Establish the fixture's cycle without asking gameplay planning or restore
    // to settle an endless slide. The endpoint is beyond the input's first step.
    GameState cycled = reachable;
    bool repeated = false;
    for (int step = 0; step < 16; ++step) {
        cycled = rules::step(level, cycled, std::nullopt);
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
    target.reset(level);
    CHECK(target.restore(level, saved));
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
    CHECK(!target.restore(level, unreachable));
    CHECK(target.snapshot() == beforeRestore);
    CHECK(target.completedActionCount() == completedBefore);
    CHECK(target.inputLog() == inputLogBefore);
    CHECK(!target.moving());

    // Rejection must also preserve pending commands, which Snapshot omits.
    CHECK(target.tryStartNextAction(level, {}));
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
    const Level level = makeLevel({ { std::string(width, '.') }, { objects } });
    GameplaySession original;
    original.reset(level);
    const GameState initial = original.state();
    original.queueMove(MoveDirection::Right);
    CHECK(original.tryStartNextAction(level, {}));
    runUntilIdle(original, level, 16);
    CHECK(!original.moving());
    CHECK(!rules::hasPendingMotion(level, original.state()));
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
    CHECK(restored.restore(level, saved));
    CHECK(restored.snapshot() == saved);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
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
    const Level level = makeLevel({ { std::string(width, '.') }, { objects } });
    const GameState initial = rules::initialState(level);
    // The input-driven first step consumes one unit of the replay budget.
    GameState atLimit = rules::step(level, initial, MoveDirection::Right);
    for (std::size_t step = 1; step < limit; ++step) {
        atLimit = rules::step(level, atLimit, std::nullopt);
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
    target.reset(level);
    CHECK(target.restore(level, saved));
    CHECK(target.snapshot() == saved);

    GameplaySession::Snapshot beyondLimit = saved;
    beyondLimit.state = rules::step(level, atLimit, std::nullopt);
    beyondLimit.undoStack[0].after = beyondLimit.state;
    CHECK(beyondLimit.state.movables[0].cell ==
        cell(static_cast<int>(limit) + 2, 0, 1));
    CHECK(beyondLimit.state.movables[0].sliding.has_value());
    CHECK(beyondLimit.state != atLimit);
    target.queueUndo();
    const GameplaySession::Snapshot beforeRestore = target.snapshot();
    const auto completedBefore = target.completedActionCount();
    const auto inputLogBefore = target.inputLog();
    CHECK(!target.restore(level, beyondLimit));
    CHECK(target.snapshot() == beforeRestore);
    CHECK(target.completedActionCount() == completedBefore);
    CHECK(target.inputLog() == inputLogBefore);
    CHECK(!target.moving());
    CHECK(target.tryStartNextAction(level, {}));
    CHECK(target.activeAction().reversed);
    finishAction(target);
    CHECK(target.state() == initial);
    CHECK(target.playerMoveCount() == 0);
    CHECK(target.undoCount() == 0);
}

void testMirrorActionIsInstantUndoableAndRestorable()
{
    TEST("mirrorActionIsInstantUndoableAndRestorable");
    const Level level = makeLevel({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "  3  ", "     ", "  C  " },
    });
    GameplaySession session;
    session.reset(level);
    const GameState initial = session.state();

    session.queueMirror();
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeActionDuration() == 0.0f);
    CHECK(session.activeAction().after.players[0].cell == cell(0, 2, 1));
    finishAction(session);
    CHECK(session.playerMoveCount() == 0);
    CHECK(session.undoCount() == 1);

    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);
}

void testMirrorDuplicationIsInstantUndoableAndRestorable()
{
    TEST("mirrorDuplicationIsInstantUndoableAndRestorable");
    const Level level = makeLevel({
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "  C  ", "     ", "  2  " },
    });
    GameplaySession session;
    session.reset(level);
    const GameState initial = session.state();

    session.queueMirror();
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().after.players.size() == 2);
    finishAction(session);
    CHECK(session.state().players.size() == 2);
    CHECK(session.playerMoveCount() == 0);

    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state().players.size() == 2);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);
}

void testMirrorCloneMovementAndMergeRestoreUndo()
{
    TEST("mirrorCloneMovementAndMergeRestoreUndo");
    const Level level = makeLevel({
        { ".......", ".......", ".......", ".......", "......." },
        { "  3    ", "       ", "  C    ", "       ", "  2  # " },
    });
    GameplaySession session;
    session.reset(level);
    const auto initial = session.state();
    session.queueMirror();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players.size() == 2);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    CHECK(session.state().players[1].cell == cell(4, 4, 1));
    CHECK(session.playerMoveCount() == 1);
    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    const auto split = session.state();
    session.queueMirror();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players.size() == 1);
    CHECK(session.state().players[0] == initial.players[0]);
    CHECK(session.playerMoveCount() == 0);
    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == split);
    restored.queueMove(MoveDirection::Right);
    CHECK(restored.tryStartNextAction(level, {}));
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
    const Level level = makeLevel({
        { "........" },
        { "CR>>>>>#" },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    // The push alone. A belt gives no momentum, so there is no consequence
    // slide to plan alongside it.
    CHECK(session.inFlight().size() == 1);
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    CHECK(rules::hasPendingMotion(level, session.state()));

    // From here the belt carries it, one action per step, until the wall.
    runUntilIdle(session, level);
    CHECK(session.state().movables[0].cell == cell(6, 0, 1));
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    // It comes to rest pinned against the wall while still standing on the
    // belt, so `hasPendingMotion` goes on saying yes forever - it reports that
    // an entity is on a conveyor, not that the conveyor can move it. What stops
    // the scheduling loop is the planner: a ride that changes nothing is no
    // plan at all, so nothing is admitted and the world stays idle.
    CHECK(rules::hasPendingMotion(level, session.state()));
    CHECK(!session.moving());
    CHECK(!session.tryStartNextAction(level, {}));

    // One entry for the push and one per belt step, rather than a single
    // chained ride: four cells travelled, four actions.
    CHECK(session.undoCount() == 5);
    // The ride is not the player's doing, so it never counts as a move.
    CHECK(session.playerMoveCount() == 1);
}

// Plays a fixed input script to completion and returns everything a trace
// should be judged on.
struct ScriptedRun {
    GameState finalState;
    std::vector<GameplaySession::Action> committed;
    int playerMoveCount = 0;
};

[[nodiscard]] ScriptedRun runScript(
    const Level& level, const std::vector<MoveDirection>& script)
{
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);
    for (const MoveDirection input : script) {
        session.queueMove(input);
        runUntilIdle(session, level);
    }
    const GameplaySession::Snapshot snapshot = session.snapshot();
    return {
        snapshot.state,
        snapshot.undoStack,
        snapshot.playerMoveCount,
    };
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
    // anything other than the level, the state and the input. Concurrency is
    // exactly where that kind of dependence creeps in - commit order, clock
    // rounding, iteration over a table - and none of it shows up in the final
    // state alone.
    const Level level = makeLevel({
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

    const ScriptedRun first = runScript(level, script);
    const ScriptedRun second = runScript(level, script);

    // The whole plan sequence, compared exactly. `ActionPlan` has a defaulted
    // `operator==`, so this covers endpoints, move counts, push flags and
    // presentation together.
    CHECK(first.committed == second.committed);
    CHECK(first.finalState == second.finalState);
    CHECK(first.playerMoveCount == second.playerMoveCount);

    // Guards against the comparison passing because nothing happened.
    CHECK(first.committed.size() > 1);
    CHECK(first.playerMoveCount > 1);
    // The push really did set a slide off, so the trace covers the interesting
    // path rather than five plain steps.
    CHECK(first.finalState.movables[0].cell == cell(6, 0, 1));

    // A trace is only worth recording if it is also a valid history.
    GameplaySession restored;
    CHECK(restored.restore(
        level,
        GameplaySession::Snapshot {
            .state = first.finalState,
            .undoStack = first.committed,
            .playerMoveCount = first.playerMoveCount,
            .automaticMotionPaused = false,
        }));
}

void testQueuedCommandsGoAheadOfAmbientMotion()
{
    TEST("queuedCommandsGoAheadOfAmbientMotion");
    // The starvation rule. A belt rider releases its reservation at the end of
    // every step and immediately takes another, so a queued player action
    // waiting on a cell in the belt's path could be shut out for as long as the
    // belt runs. What prevents it is ordering: at every scheduling point the
    // command queue is drained before any new ambient action is started.
    const Level level = makeLevel({
        { "........", "........" },
        { "CR>>>>>#", "        " },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    // Idle, with a rider on the belt owed a step.
    CHECK(!session.moving());
    CHECK(rules::hasPendingMotion(level, session.state()));

    session.queueMove(MoveDirection::Down);
    CHECK(session.tryStartNextAction(level, {}));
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
    const Level level = makeLevel({
        { "........" },
        { "CI     #" },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    // The push has landed; the slide is still travelling and owns the block.
    CHECK(session.moving());
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));

    // Walking back into it would plan a second move for the same block.
    // Refused, and refused for that reason rather than on a cell.
    const auto before = session.admissionStats();
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(level, {}));
    const auto after = session.admissionStats();
    CHECK(after.refusedByOwnership == before.refusedByOwnership + 1);
    CHECK(after.admitted == before.admitted);

    // Queued, not dropped: it runs once the slide has left this cell, and the
    // block still ends exactly where the push said it would.
    runUntilIdle(session, level);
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
    const Level level = makeLevel({
        { "........" },
        { "CI     #" },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    // The push has committed; the slide it set off has not.
    CHECK(session.moving());

    const GameplaySession::Snapshot snapshot = session.snapshot();
    CHECK(snapshot.state.movables[0].cell == cell(2, 0, 1));

    GameplaySession restored;
    CHECK(restored.restore(level, snapshot));
    CHECK(!restored.moving());
    CHECK(restored.state() == snapshot.state);

    // The momentum survived in committed state, so the slide is simply planned
    // again and still runs to the wall.
    while (restored.tryStartNextAction(level, {})) {
    }
    runUntilIdle(restored, level);
    CHECK(restored.state().movables[0].cell == cell(6, 0, 1));
}

void testIceSlideIsSettledAtTheMomentOfThePush()
{
    TEST("iceSlideIsSettledAtTheMomentOfThePush");
    const Level level = makeLevel({
        { "........" },
        { "CI     #" },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));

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

    runUntilIdle(session, level);
    CHECK(session.state().movables[0].cell == cell(6, 0, 1));
    CHECK(session.state().players[0].cell == cell(1, 0, 1));
    // Nothing is left moving: the slide was spent inside its own action.
    CHECK(!rules::hasPendingMotion(level, session.state()));

    // Two actions to the scheduler, one to the player. Undo is the player's
    // idea of what happened, so the slide folded into the entry its push
    // opened.
    CHECK(session.undoCount() == 1);
    CHECK(session.playerMoveCount() == 1);
    session.queueUndo();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state() == rules::initialState(level));
    CHECK(session.playerMoveCount() == 0);
}

void testPlayerMovesAlongsideASlideItCannotDisturb()
{
    TEST("playerMovesAlongsideASlideItCannotDisturb");
    // The point of the whole reservation system: the player is released after
    // their own tile instead of being locked out for the length of the slide.
    const Level level = makeLevel({
        { "........", "........" },
        { "CI     #", "        " },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 2);

    // Finish only the push. The slide is still travelling.
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    CHECK(session.moving());

    // Stepping aside touches none of the cells the slide has left to cross, so
    // it is admitted rather than queued behind it.
    session.queueMove(MoveDirection::Down);
    CHECK(session.tryStartNextAction(level, {}));
    // Two now in flight at once: the slide, and a player step that started
    // while it was running.
    CHECK(session.inFlight().size() == 2);

    runUntilIdle(session, level);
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
    const Level level = makeLevel({
        { ".............", "............." },
        { "CI          #", "             " },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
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
        CHECK(session.tryStartNextAction(level, {}));
        session.advanceActiveAction(session.timeToNextCompletion());
        session.completeActiveAction();
    }
    CHECK(session.state().players[0].cell == cell(3, 1, 1));
    CHECK(session.moving());

    // And back up into the corridor at (3,0). The block was standing there at
    // instant 2 and left it; four steps have passed, so the claim has expired
    // and the step is admitted alongside the slide.
    session.queueMove(MoveDirection::Up);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 2);
    // What freed the cell is the claim expiring, not the block arriving
    // anywhere: the slide has not committed, so authoritative state still shows
    // the block where the push left it.
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));

    runUntilIdle(session, level);
    CHECK(session.state().players[0].cell == cell(3, 0, 1));
    CHECK(session.state().movables[0].cell == cell(11, 0, 1));
    CHECK(session.playerMoveCount() == 5);
}

void testPlayerDirectlyFollowsBehindASlide()
{
    TEST("playerDirectlyFollowsBehindASlide");
    const Level level = makeLevel({
        { "............." },
        { "CI          #" },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    CHECK(session.moving());
    CHECK(session.state().players[0].cell == cell(1, 0, 1));

    // The block has only just begun its slide and still occupies (2,0), so a
    // second push is correctly refused and retained in the command queue.
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(level, {}));

    // Once the first slide leg completes, (2,0) is free. Planning must use the
    // block's current leg at (3,0), not the committed state that still records
    // it at (2,0), or this retry looks like another push and ownership rejects
    // it for the entire slide.
    session.advanceActiveAction(0.1f);
    CHECK(session.tryStartNextAction(level, {}));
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
    CHECK(restored.restore(level, followed));
    CHECK(restored.tryStartNextAction(level, {}));

    // A restored slide is an automatic continuation. It must recover the
    // original push's causal group so another direct follower still produces
    // a replayable checkpoint and undo chain.
    restored.advanceActiveAction(0.1f);
    restored.queueMove(MoveDirection::Right);
    CHECK(restored.tryStartNextAction(level, {}));
    restored.advanceActiveAction(restored.timeToNextCompletion());
    restored.completeActiveAction();
    const GameplaySession::Snapshot followedAgain = restored.snapshot();
    GameplaySession restoredAgain;
    restoredAgain.setStepDurationSeconds(0.1f);
    CHECK(restoredAgain.restore(level, followedAgain));

    runUntilIdle(restoredAgain, level);
    CHECK(restoredAgain.state().players[0].cell == cell(3, 0, 1));
    CHECK(restoredAgain.state().movables[0].cell == cell(11, 0, 1));
    const GameplaySession::Snapshot finished = restoredAgain.snapshot();
    GameplaySession finalRestore;
    finalRestore.setStepDurationSeconds(0.1f);
    CHECK(finalRestore.restore(level, finished));
}

void testCommandRefusedByAClaimIsRequeuedNotLost()
{
    TEST("commandRefusedByAClaimIsRequeuedNotLost");
    // Queued, not rejected. A command the table refuses has to go back on the
    // queue and be retried, or a conflicting input would simply vanish.
    const Level level = makeLevel({
        { "........" },
        { "CI     #" },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();

    // Straight into the sliding block's path, so it cannot be admitted now.
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.state().players[0].cell == cell(1, 0, 1));

    // Not consumed by the refusal: once the slide is done it runs.
    runUntilIdle(session, level);
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    CHECK(session.playerMoveCount() == 2);
}

void testConcurrentPlayHistoryRoundTrips()
{
    TEST("concurrentPlayHistoryRoundTrips");
    // An undo entry records what its action changed, replayed onto the running
    // chain. Actions committing out of the order they were planned in must
    // still leave a stack that restores.
    const Level level = makeLevel({
        { "........", "........" },
        { "CI     #", "        " },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();
    // Committed while the slide it set off is still in flight, so this entry
    // lands in the stack between the push and the slide that folds into it.
    session.queueMove(MoveDirection::Down);
    CHECK(session.tryStartNextAction(level, {}));
    runUntilIdle(session, level);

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
    GameState chained = rules::initialState(level);
    for (const GameplaySession::Action& entry : snapshot.undoStack) {
        CHECK(entry.before == chained);
        chained = entry.after;
    }
    CHECK(chained == session.state());

    GameplaySession restored;
    CHECK(restored.restore(level, snapshot));
    CHECK(restored.state() == session.state());
    CHECK(restored.playerMoveCount() == session.playerMoveCount());
    CHECK(restored.undoCount() == session.undoCount());

    // And the restored stack still unwinds to the opening state.
    for (std::size_t undos = restored.undoCount(); undos > 0; --undos) {
        restored.queueUndo();
        CHECK(restored.tryStartNextAction(level, {}));
        finishAction(restored);
    }
    CHECK(restored.state() == rules::initialState(level));
    CHECK(restored.playerMoveCount() == 0);
}

void testQueueIsBounded()
{
    TEST("queueIsBounded");
    // Buffered input is a courtesy, not a recording. Mashing during a long
    // action must not spool out as a burst of moves once it ends.
    const Level level = makeLevel({
        { "......" },
        { "C     " },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.1f);

    for (int i = 0; i < 5; ++i) {
        session.queueMove(MoveDirection::Right);
    }

    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    // Only the last two survived, so the player ends two cells along and not
    // five.
    CHECK(session.state().players[0].cell == cell(2, 0, 1));
    CHECK(!session.tryStartNextAction(level, {}));
}

void testStaleCommandsAreDropped()
{
    TEST("staleCommandsAreDropped");
    // Staleness is what stops a refused command retrying forever. A second
    // hero tries to enter a distant part of a long slide's future path; unlike
    // the trail behind the block, that cell must stay reserved until the block
    // has passed it.
    const Level level = makeLevel({
        { ".............", "............." },
        { "CI          #", "     Q       " },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.3f);

    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    session.advanceActiveAction(session.timeToNextCompletion());
    session.completeActiveAction();

    session.cycleActiveHero();
    // Up into (5,0), which is still ahead of the sliding block.
    session.queueMove(MoveDirection::Up);
    CHECK(!session.tryStartNextAction(level, {}));

    runUntilIdle(session, level);

    // Dropped rather than played back, so the second hero stays where it was.
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.state().players[1].cell == cell(5, 1, 1));

    // A command entered afterwards is honoured normally: staleness is measured
    // from when it was entered, not from some global age.
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[1].cell == cell(6, 1, 1));
}

void testMirrorPushCommitsRestoresAndUndoes()
{
    TEST("mirrorPushCommitsRestoresAndUndoes");
    const Level level = makeLevel({ { "....." }, { "C2   " } });
    GameplaySession session;
    session.reset(level);
    const GameState initial = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.state() == initial);
    CHECK(session.projectedState().movables[0].cell == cell(2, 0, 1));
    finishAction(session);
    const auto saved = session.snapshot();
    GameplaySession restored;
    CHECK(restored.restore(level, saved));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);
}

void testLegacyStaticMirrorsUpgradeOnRestore()
{
    TEST("legacyStaticMirrorsUpgradeOnRestore");
    const Level level = makeLevel({ { "......" }, { "C1R N " } });
    GameplaySession session;
    session.reset(level);
    auto legacy = session.snapshot();
    legacy.state.movables.erase(legacy.state.movables.begin());
    legacy.state.movables[0].id = 2;
    legacy.state.enemies[0].id = 3;
    CHECK(session.restore(level, legacy));
    CHECK(session.state() == rules::initialState(level));

    const Level rotatedLevel = Level::loadFromDefinition({
        .layers = { { "....." }, { "PC 1R" } },
        .rotators = { Level::Rotator {
            .cell = cell(3, 0, 1),
            .pressurePlates = { cell(0, 0, 1) },
        } },
        .plates = { Level::Plate {
            .cell = cell(3, 0, 1), .tile = TileType::RotatorClockwise,
        } },
    }, "legacy rotated mirror history");
    session.reset(rotatedLevel);
    session.queueMove(MoveDirection::Left);
    CHECK(session.tryStartNextAction(rotatedLevel, {}));
    finishAction(session);
    const GameState turned = session.state();
    legacy = session.snapshot();
    const auto downgrade = [](GameState& state) {
        const uint8_t turns = state.movables[0].quarterTurns;
        state.movables.erase(state.movables.begin());
        state.movables[0].id = 2;
        rules::setMirrorQuarterTurns(state, cell(3, 0, 1), turns);
    };
    downgrade(legacy.state);
    for (auto& action : legacy.undoStack) {
        downgrade(action.before);
        downgrade(action.after);
    }
    CHECK(session.restore(rotatedLevel, legacy));
    CHECK(session.state() == turned);
    session.queueUndo();
    CHECK(session.tryStartNextAction(rotatedLevel, {}));
    finishAction(session);
    CHECK(session.state() == rules::initialState(rotatedLevel));
}

void testPlanningCachesRefreshAfterWorldAndPolicyChanges()
{
    TEST("planningCachesRefreshAfterWorldAndPolicyChanges");
    const Level level = makeLevel({ { "....." }, { "#RC  " } });
    GameplaySession session;
    session.reset(level);
    const GameplaySession::Controls left { .horizontalMove = MoveDirection::Left };
    CHECK(!session.tryStartNextAction(level, left));
    CHECK(!session.tryStartNextAction(level, left));
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.projectedStateView().players.front().cell == cell(3, 0, 1));
    finishAction(session);
    CHECK(session.tryStartNextAction(level, left));
    finishAction(session);
    CHECK(session.state().players.front().cell == cell(2, 0, 1));
    CHECK(session.projectedStateView() == session.state());

    session.setActionAdmissionPolicy([](const GameState&) { return false; });
    const GameplaySession::Controls right { .horizontalMove = MoveDirection::Right };
    CHECK(!session.tryStartNextAction(level, right));
    CHECK(!session.tryStartNextAction(level, right));
    session.clearActionAdmissionPolicy();
    CHECK(session.tryStartNextAction(level, right));
    finishAction(session);
    CHECK(session.state().players.front().cell == cell(3, 0, 1));
    session.reset(level);
    CHECK(session.tryStartNextAction(level, right));
    finishAction(session);
    CHECK(session.state().players.front().cell == cell(3, 0, 1));
}

void testPressurePlateChangesSerializeDistantGateMoves()
{
    TEST("pressurePlateChangesSerializeDistantGateMoves");
    for (bool press : { false, true }) {
        for (bool plateFirst : { false, true }) {
            const Level level = Level::loadFromDefinition({
                .layers = {
                    { "........", "........", "........" },
                    { press ? "CP      " : " C      ",
                      "        ", "     CG " },
                },
                .gates = { { .cell = cell(6, 2, 1),
                    .pressurePlates = { cell(1, 0, 1) },
                    .startOpen = press } },
                .plates = press ? std::vector<Level::Plate> {}
                    : std::vector<Level::Plate> {
                        { cell(1, 0, 1), TileType::PressurePlate } },
            }, "distant pressure plate and gate concurrency");
            GameplaySession session;
            session.reset(level);
            const GameState initial = session.state();
            CHECK(rules::isGateOpen(level, initial, level.gates()[0]));
            if (!plateFirst) {
                session.cycleActiveHero();
            }
            session.queueMove(MoveDirection::Right);
            CHECK(session.tryStartNextAction(level, {}));
            session.cycleActiveHero();
            session.queueMove(MoveDirection::Right);
            const auto admissions = session.admissionStats();
            CHECK(!session.tryStartNextAction(level, {}));
            CHECK(session.inFlight().size() == 1);
            CHECK(session.admissionStats().refusedByReservation ==
                admissions.refusedByReservation + 1);

            GameplaySession restored;
            CHECK(restored.restore(level, session.snapshot()));
            CHECK(restored.state() == initial);
            finishAction(session);
            CHECK(!session.moving());
            const GameState firstCommitted = session.state();
            CHECK(restored.restore(level, session.snapshot()));
            CHECK(restored.state() == firstCommitted);

            if (plateFirst) {
                CHECK(session.state().players[0].cell ==
                    cell(press ? 1 : 2, 0, 1));
                CHECK(!rules::isGateOpen(level, session.state(), level.gates()[0]));
                // The buffered gate move is replanned after commit. Its
                // formerly open destination is now solid, so it cannot run.
                CHECK(!session.tryStartNextAction(level, {}));
                CHECK(session.state().players[1].cell == cell(5, 2, 1));
                CHECK(!session.state().players[1].dead);
            } else {
                CHECK(session.state().players[1].cell == cell(6, 2, 1));
                CHECK(!session.state().players[1].dead);
                CHECK(rules::isGateOpen(level, session.state(), level.gates()[0]));
                // No new input: the refused plate move survives and is
                // replanned with the other hero now inside the gate.
                CHECK(session.tryStartNextAction(level, {}));
                CHECK(session.inFlight().size() == 1);
                finishAction(session);
                CHECK(!rules::isGateOpen(level, session.state(), level.gates()[0]));
                CHECK(session.state().players[1].dead);
                CHECK(restored.restore(level, session.snapshot()));
                CHECK(restored.state() == session.state());
                const auto valid = restored.snapshot();
                auto survivingVictim = session.snapshot();
                survivingVictim.state.players[1].dead = false;
                survivingVictim.undoStack.back().after.players[1].dead = false;
                CHECK(!restored.restore(level, survivingVictim));
                CHECK(restored.snapshot() == valid);
                auto extraMove = session.snapshot();
                ++extraMove.playerMoveCount;
                ++extraMove.undoStack.back().playerMoveCountAfter;
                CHECK(!restored.restore(level, extraMove));
                CHECK(restored.snapshot() == valid);
                restored.queueUndo();
                CHECK(restored.tryStartNextAction(level, {}));
                finishAction(restored);
                CHECK(restored.state() == firstCommitted);
                CHECK(!restored.state().players[1].dead);
            }

            restored.queueUndo();
            CHECK(restored.tryStartNextAction(level, {}));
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
    const Level level = Level::loadFromDefinition({
        .layers = {
            { "........", "........", "........" },
            { "CP      ", "        ", "     CG " },
        },
        .gates = { { .cell = cell(6, 2, 1),
            .pressurePlates = { cell(1, 0, 1) }, .startOpen = true } },
    }, "fast transient pressure plate concurrency");
    GameplaySession session;
    session.reset(level);
    session.setStepRates({ .playerMove = 2 });
    const GameState initial = session.state();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().before.players[0].cell == cell(0, 0, 1));
    CHECK(session.activeAction().after.players[0].cell == cell(2, 0, 1));
    CHECK(rules::isGateOpen(level, session.activeAction().before, level.gates()[0]));
    CHECK(rules::isGateOpen(level, session.activeAction().after, level.gates()[0]));
    session.cycleActiveHero();
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    finishAction(session);
    const GameState crossedPlate = session.state();
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().players[1].cell == cell(7, 2, 1));
    CHECK(!session.state().players[1].dead);
    CHECK(session.playerMoveCount() == 2);

    GameplaySession restored;
    restored.setStepRates(session.stepRates());
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == crossedPlate);
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);
}

void testRobotPatrolRepeatsWithoutInputAndRestoresAndUndoes()
{
    TEST("robotPatrolRepeatsWithoutInputAndRestoresAndUndoes");
    const Level level = makeLevel({ { ".....", "....." }, { " } # ", " C   " } });
    GameplaySession session;
    session.reset(level);
    const GameState initial = session.state();
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().after.movables[0].cell == cell(2, 0, 1));
    CHECK(session.activeActionDuration() == config::robotPatrolSecondsPerTile);
    finishAction(session);
    const GameState beforeReversal = session.state();
    CHECK(!session.moving());
    CHECK(session.timeToNextRobotPatrol() == config::robotPatrolPauseSeconds);
    CHECK(!session.tryStartNextAction(level, {}));
    session.advanceActiveAction(config::robotPatrolPauseSeconds * 0.5f);
    CHECK(!session.tryStartNextAction(level, {}));
    session.advanceActiveAction(*session.timeToNextRobotPatrol());
    CHECK(!session.timeToNextRobotPatrol());
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().after.movables[0].cell == cell(2, 0, 1));
    CHECK(rules::robotDirection(session.activeAction().after.movables[0]) == MoveDirection::Left);
    finishAction(session);
    CHECK(session.playerMoveCount() == 0);
    CHECK(session.undoCount() == 2);
    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    CHECK(!restored.timeToNextRobotPatrol());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == beforeReversal);
    CHECK(!restored.tryStartNextAction(level, {}));
    CHECK(restored.automaticMotionPaused());
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state() == initial);
    restored.queueRestart();
    // Restarting an unchanged opening state is harmless and leaves no action.
    CHECK(!restored.tryStartNextAction(level, {}));
}

void testRobotPatrolAndUnrelatedPlayerMoveRunConcurrently()
{
    TEST("robotPatrolAndUnrelatedPlayerMoveRunConcurrently");
    const Level level = makeLevel({ { ".......", ".......", "......." },
        { " }     ", "       ", " C     " } });
    GameplaySession session;
    session.reset(level);
    CHECK(session.tryStartNextAction(level, {}));
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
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
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
}

void testRobotDwellReleasesRiderAndWaitsForBoardingAndUnboarding()
{
    TEST("robotDwellReleasesRiderAndWaitsForBoardingAndUnboarding");
    const Level level = makeLevel({ { "......", "......" },
        { " }    ", "......" }, { "      ", "  C   " } });
    GameplaySession session;
    session.reset(level);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    CHECK(session.timeToNextRobotPatrol().has_value());
    // Start boarding near the end of the stop, so its final 0.20 seconds
    // expire before the ordinary 0.25-second hero step finishes.
    session.advanceActiveAction(config::robotPatrolPauseSeconds - 0.20f);
    const float boardingPause = *session.timeToNextRobotPatrol();
    session.queueMove(MoveDirection::Up);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeActionDuration() == session.stepDurationSeconds());
    session.advanceActiveAction(boardingPause);
    CHECK(!session.timeToNextRobotPatrol());
    // The motor cannot abandon a hero who is still arriving from the ledge.
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    session.advanceActiveAction(session.activeActionRemainingSeconds());
    session.completeActiveAction();
    CHECK(session.state().players[0].cell == cell(2, 0, 2));
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().after.players[0].cell == cell(3, 0, 2));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(3, 0, 1));
    session.advanceActiveAction(config::robotPatrolPauseSeconds - 0.20f);
    const float unboardingPause = *session.timeToNextRobotPatrol();
    session.queueMove(MoveDirection::Down);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().after.players[0].cell == cell(3, 1, 2));
    session.advanceActiveAction(unboardingPause);
    CHECK(!session.tryStartNextAction(level, {}));
    session.advanceActiveAction(session.activeActionRemainingSeconds());
    session.completeActiveAction();
    CHECK(session.state().players[0].cell == cell(3, 1, 2));
    CHECK(session.state().movables[0].cell == cell(3, 0, 1));
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().after.players[0].cell == cell(3, 1, 2));
    session.reset(level);
    CHECK(!session.timeToNextRobotPatrol());
}

void testRobotDwellsAreIndependentAndForcedPushKeepsNormalTiming()
{
    TEST("robotDwellsAreIndependentAndForcedPushKeepsNormalTiming");
    const Level level = makeLevel({ { ".......", ".......", "......." },
        { " }     ", "       ", " C}    " } });
    GameplaySession session;
    session.reset(level);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeActionDuration() == session.stepDurationSeconds());
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 2);
    session.advanceActiveAction(session.stepDurationSeconds());
    session.completeActiveAction();
    CHECK(!session.timeToNextRobotPatrol());
    CHECK(session.tryStartNextAction(level, {}));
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
    CHECK(session.tryStartNextAction(level, {}));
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
    const Level level = makeLevel({ { "........" }, { "C}      " } });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.10f);
    config::robotPatrolSecondsPerTile = 0.80f;
    config::robotPatrolPauseSeconds = 0.35f;
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeActionDuration() == 0.80f);
    // Values edited in Tuning apply to this already-created session. The
    // admitted tile retains its duration; the next tile uses the new value.
    config::robotPatrolSecondsPerTile = 0.30f;
    config::robotPatrolPauseSeconds = 0.60f;
    CHECK(session.activeActionDuration() == 0.80f);
    finishAction(session);
    CHECK(session.timeToNextRobotPatrol() == 0.60f);
    session.advanceActiveAction(*session.timeToNextRobotPatrol());
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeActionDuration() == 0.30f);
    CHECK(session.stepDurationSeconds() == 0.10f);
    config::robotPatrolPauseSeconds = 0.0f;
    finishAction(session);
    CHECK(!session.timeToNextRobotPatrol());
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeActionDuration() == 0.30f);
#endif
}

void testBoardingCannotUseTheOldTopOfAnAlreadyMovingRobot()
{
    TEST("boardingCannotUseTheOldTopOfAnAlreadyMovingRobot");
    const Level level = makeLevel({ { "......", "......" },
        { " }    ", "......" }, { "      ", " C    " } });
    GameplaySession session;
    session.reset(level);
    CHECK(session.tryStartNextAction(level, {}));
    session.advanceActiveAction(session.stepDurationSeconds());
    session.queueMove(MoveDirection::Up);
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state().players[0].cell == cell(1, 1, 2));
    session.advanceActiveAction(session.activeActionRemainingSeconds());
    session.completeActiveAction();
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    // The queued step is re-planned after the robot settles. Its old column
    // now leads down to the floor, rather than leaving the hero suspended.
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeAction().after.players[0].cell == cell(1, 0, 1));
}

void testBoardingCannotUseTheOldTopOfAMovingRock()
{
    TEST("boardingCannotUseTheOldTopOfAMovingRock");
    const Level level = makeLevel({ { "......", "......" },
        { "CR>   ", "......" }, { "      ", "  C   " } });
    GameplaySession session;
    session.reset(level);
    // Put the rock on the conveyor, which occupies the same cell as its rider.
    session.queueMove(MoveDirection::Right);
    const bool pushed = session.tryStartNextAction(level, {});
    CHECK(pushed);
    if (!pushed) return;
    finishAction(session);
    session.cycleActiveHero();
    const bool riding = session.tryStartNextAction(level, {});
    CHECK(riding);
    if (!riding) return;
    session.advanceActiveAction(session.stepDurationSeconds() * 0.25f);
    session.queueMove(MoveDirection::Up);
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state().players[1].cell == cell(2, 1, 2));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(3, 0, 1));
    const bool boarded = session.tryStartNextAction(level, {});
    CHECK(boarded);
    if (!boarded) return;
    CHECK(session.activeAction().after.players[1].cell == cell(2, 0, 1));
}

void testStreamCarriesPadAndRiderThroughRestoreAndUndo()
{
    TEST("streamCarriesPadAndRiderThroughRestoreAndUndo");
    const Level level = makeLevel({ { "W\"\"WW" }, { " $   " }, { " C   " } });
    GameplaySession session;
    session.reset(level);
    const auto initial = session.state();
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeActionDuration() == session.stepDurationSeconds() * 2.0f);
    CHECK(session.activeAction().after.movables[0].cell == cell(2, 0, 1));
    CHECK(session.activeAction().after.players[0].cell == cell(2, 0, 2));
    CHECK(session.state() == initial);
    session.advanceActiveAction(session.stepDurationSeconds());
    CHECK(!session.activeActionComplete());
    CHECK(session.state() == initial);
    finishAction(session);
    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    CHECK(restored.tryStartNextAction(level, {}));
    CHECK(restored.activeActionDuration() == restored.stepDurationSeconds() * 2.0f);
    finishAction(restored);
    CHECK(restored.state().movables[0].cell == cell(3, 0, 1));
    CHECK(restored.state().players[0].cell == cell(3, 0, 2));
    CHECK(!restored.state().movables[0].fallen);
    CHECK(!restored.state().players[0].dead);
    CHECK(!restored.tryStartNextAction(level, {}));
    restored.queueUndo();
    CHECK(restored.tryStartNextAction(level, {}));
    finishAction(restored);
    CHECK(restored.state().movables[0].cell == cell(2, 0, 1));
    CHECK(restored.state().players[0].cell == cell(2, 0, 2));
    CHECK(!restored.tryStartNextAction(level, {}));
}

void testFollowingStreamPadsShareTheSlowerMovementClock()
{
    TEST("followingStreamPadsShareTheSlowerMovementClock");
    const Level level = makeLevel({ { "W\"\"\"WW" }, { " $$   " }, { " C    " } });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(0.10f);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeActionDuration() == 0.20f);
    CHECK(session.activeAction().after.movables[0].cell == cell(2, 0, 1));
    CHECK(session.activeAction().after.movables[1].cell == cell(3, 0, 1));
    CHECK(session.activeAction().after.players[0].cell == cell(2, 0, 2));
    CHECK(session.inFlight().size() == 1);
    CHECK(!session.tryStartNextAction(level, {}));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    CHECK(session.state().movables[1].cell == cell(3, 0, 1));
}

void testRockWakeHandsPadToTheStreamClock()
{
    TEST("rockWakeHandsPadToTheStreamClock");
    const Level level = makeLevel({
        { "WWWWWWWW", "WWW\"WWWW", "WWWWWWWW", "..WWWWW." },
        { "        ", "        ", "   $    ", "C\\      " },
        { "        ", "        ", "   R    ", "        " },
    });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(.25f);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 2);
    if (session.inFlight().size() != 2) return;
    const auto& travel = session.inFlight().back();
    CHECK(travel.legs.size() > 1);
    if (travel.legs.size() < 2) return;
    CHECK(travel.legs.front().movables[0].cell == cell(3, 1, 1));
    CHECK(!travel.legs.front().movables[0].sliding);
    CHECK(travel.legDurationsSeconds.front() == .5f);
    CHECK(travel.plan.after.movables[0].cell == cell(3, 1, 1));
    CHECK(travel.plan.after.movables[1].cell == cell(7, 3, 1));
    CHECK(travel.plan.after.movables[2].cell == cell(3, 1, 2));

    finishAction(session);
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(3, 1, 1));
    CHECK(session.playerMoveCount() == 1);
    CHECK(session.undoCount() == 1);
    GameplaySession restored;
    CHECK(restored.restore(level, session.snapshot()));
    CHECK(restored.state() == session.state());
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.activeActionDuration() == .5f);
    CHECK(session.activeAction().after.movables[0].cell == cell(4, 1, 1));
    CHECK(session.activeAction().after.movables[2].cell == cell(4, 1, 2));
    finishAction(session);
    CHECK(session.playerMoveCount() == 1);
}

void testBoardingCannotUseTheOldTopOfAMovingLilyPad()
{
    TEST("boardingCannotUseTheOldTopOfAMovingLilyPad");
    const Level level = makeLevel({ { "W\"WWWW", "......" },
        { " $    ", "......" }, { "      ", " C    " } });
    GameplaySession session;
    session.reset(level);
    CHECK(session.tryStartNextAction(level, {}));
    session.advanceActiveAction(session.stepDurationSeconds() * 0.25f);
    session.queueMove(MoveDirection::Up);
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(2, 0, 1));
    CHECK(session.state().players[0].cell == cell(1, 1, 2));
}

void testChainedSlideCannotLandOnAMovingPadsOldTop()
{
    TEST("chainedSlideCannotLandOnAMovingPadsOldTop");
    const Level level = makeLevel({ { "...\"WW" }, { ".WW$  " }, { "CII   " } });
    GameplaySession session;
    auto initial = rules::initialState(level);
    for (auto& movable : initial.movables) {
        if (movable.type == TileType::Ice) movable.fallen = true;
    }
    session.resetToState(initial, initial.players[0].controller);
    CHECK(session.tryStartNextAction(level, {}));
    session.advanceActiveAction(session.stepDurationSeconds() * 0.25f);
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state().players[0].cell == cell(0, 0, 2));
    finishAction(session);
    CHECK(session.state().movables[0].cell == cell(4, 0, 1));
}

void testRoundRockMixedSkipAndPadRideUseActualLegTimes()
{
    TEST("roundRockMixedSkipAndPadRideUseActualLegTimes");
    const Level level = makeLevel({ { "..WWW.." }, { "C\\ $   " }, { "       " } });
    GameplaySession session;
    session.reset(level);
    session.setStepDurationSeconds(.25f);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 2);
    session.advanceActiveAction(.25f);
    session.completeActiveAction();
    CHECK(session.inFlight().size() == 1);
    const auto& travel = session.inFlight().front();
    CHECK(travel.legs.size() == 3);
    CHECK(travel.legDurationsSeconds == std::vector<float>({ .125f, .5f, .5f }));
    CHECK(travel.mechanicalDurationSeconds == 1.125f);
    CHECK(travel.stateAtCurrentProgress().movables[0].cell == cell(2, 0, 1));
    session.advanceActiveAction(.125f);
    CHECK(travel.stateAtCurrentProgress().movables[0].cell == cell(3, 0, 2));
    CHECK(travel.stateAtCurrentProgress().movables[1].cell == cell(3, 0, 1));
    session.advanceActiveAction(.25f);
    CHECK(travel.stateAtCurrentProgress().movables[0].cell == cell(3, 0, 2));
    session.advanceActiveAction(.25f);
    CHECK(travel.stateAtCurrentProgress().movables[0].cell == cell(4, 0, 2));
    CHECK(travel.stateAtCurrentProgress().movables[1].sliding.has_value());
    session.advanceActiveAction(.5f);
    session.completeActiveAction();
    CHECK(session.state().movables[0].cell == cell(4, 0, 2));
    CHECK(session.state().movables[1].cell == cell(4, 0, 1));
    CHECK(!session.state().movables[1].sliding);
    CHECK(session.undoCount() == 1);
}

void testRoundRockTurretReactionFiresAtFastLegBoundary()
{
    TEST("roundRockTurretReactionFiresAtFastLegBoundary");
    const Level level = makeLevel({
        { ".......", "WWWWW..", "......." },
        { "  s    ", "  \\ $  ", "  C    " },
        { "       ", "       ", "       " },
    });
    GameState initial = rules::initialState(level);
    const auto rock = std::ranges::find(initial.movables, TileType::RoundRock,
        &GameState::Movable::type);
    CHECK(rock != initial.movables.end());
    rock->sliding = MoveDirection::Right;
    GameplaySession session;
    session.resetToState(initial, initial.players[0].controller);
    session.setStepDurationSeconds(.25f);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    const auto& travel = session.inFlight().front();
    CHECK(travel.legs.size() == 3);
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
    const Level level = makeLevel({
        { "WWWWWWWWWW..", "............", "............", "WWWWWWWWWW.." },
        { " \\          ", " R          ", " C          ", " $          " },
        { "            ", "            ", "            ", " \\          " },
    });
    auto initial = rules::initialState(level);
    for (auto& movable : initial.movables) {
        if ((movable.type == TileType::RoundRock && movable.cell.z == 1) ||
            movable.type == TileType::LilyPad) {
            movable.sliding = MoveDirection::Right;
        }
    }
    GameplaySession session;
    session.resetToState(initial, initial.players[0].controller);
    session.setStepDurationSeconds(.25f);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    const auto& travel = session.inFlight().front();
    CHECK(travel.legs.size() > 3);
    CHECK(plans::stepDurationWeight(&level, travel.plan.before, travel.legs.front()) == 2.0f);
    CHECK(travel.legDurationsSeconds.size() == travel.legs.size());
    session.advanceActiveAction(.75f);
    // The source cell's normal step claim would have expired by now. The
    // skipping route stays reserved while the slower rider is still moving.
    const auto refusals = session.admissionStats().refusedByReservation;
    session.queueMove(MoveDirection::Up);
    CHECK(!session.tryStartNextAction(level, {}));
    CHECK(session.admissionStats().refusedByReservation > refusals);
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state().players[0].cell == cell(1, 2, 1));
}

void testPadCoastAndOrdinarySlideKeepTheirLegClocksWithoutRoundRock()
{
    TEST("padCoastAndOrdinarySlideKeepTheirLegClocksWithoutRoundRock");
    const Level level = makeLevel({
        { "WWW.....", "........", "........" },
        { " $      ", " I     #", "C       " },
    });
    auto initial = rules::initialState(level);
    for (auto& movable : initial.movables) movable.sliding = MoveDirection::Right;
    GameplaySession session;
    session.resetToState(initial, initial.players[0].controller);
    session.setStepDurationSeconds(.25f);
    CHECK(session.tryStartNextAction(level, {}));
    CHECK(session.inFlight().size() == 1);
    const auto& travel = session.inFlight().front();
    CHECK(travel.legs.size() == 5);
    CHECK(travel.legDurationsSeconds ==
        std::vector<float>({ .5f, .5f, .25f, .25f, .25f }));
    CHECK(travel.mechanicalDurationSeconds == 1.75f);
    session.advanceActiveAction(.25f);
    CHECK(travel.stateAtCurrentProgress().movables[0].cell == cell(1, 0, 1));
    session.advanceActiveAction(.25f);
    CHECK(travel.stateAtCurrentProgress().movables[0].cell == cell(2, 0, 1));
    CHECK(travel.stateAtCurrentProgress().movables[0].sliding.has_value());
    session.advanceActiveAction(.5f);
    CHECK(!travel.stateAtCurrentProgress().movables[0].sliding);
    CHECK(travel.stateAtCurrentProgress().movables[1].cell == cell(3, 1, 1));
    session.advanceActiveAction(.25f);
    CHECK(travel.stateAtCurrentProgress().movables[1].cell == cell(4, 1, 1));
}

int main()
{
    testEngineerGemInventoryCommitsRestoresUndoesAndRestarts();
    testForcePushPickupActivationRestoreUndoAndScreenReset();
    testRedGateUnlockSurvivesLeavingLightRestoreUndoAndRestart();
    testStationaryYellowBreakCompletesBeforeTheNextMoveAndRestores();
    testPinkBlockedReportsIdentifyTheHeroAndAttemptedEndpoint();
    testPinkOpenEndpointDeathPersistsAndUndoesOutsideTheScreen();
    testReflectedPinkEndpointPersistsAndUndoes();
    testReflectedPinkRejectionReportsTheFinalEndpoint();
    testPinkEndpointDoesNotReadTheLecternBeyondIt();
    testLongStepLecternInteractionUsesTheDestination();
    testKnightInterceptsTurretWithClericProtectionThroughUndoAndRestore();
    testKnightPushesProtectedClericOverGapWithUndoAndRestore();
    testPaladinPushesFloatingClericOverWater();
    testPaladinCanShoveClericFromBankToBank();
    testPaladinShovesKnightThroughPlanningAndUndo();
    testPadCoastAndOrdinarySlideKeepTheirLegClocksWithoutRoundRock();
    testFreeRoundRockReservesPathAlongsideSlowerPadRider();
    testRoundRockMixedSkipAndPadRideUseActualLegTimes();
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
    testLethalWalkCountsAndCanBeUndoneAfterRestore();
    testRestartCanBeUndone();
    testNewMoveAfterUndoCreatesCleanHistoryBranch();
    testPlayerMoveCountTracksUndoAndRestart();
    testSnapshotRestoresExactStateAndUndoStack();
    testPreFacingCheckpointRecoversHeroAndCrystalHistory();
    testResetClearsUndoStackForNewScreen();
    testSnapshotRestoreAcceptsRestartHistory();
    testInvalidSnapshotIsRejectedWithoutMutation();
    testMirrorActionIsInstantUndoableAndRestorable();
    testMirrorDuplicationIsInstantUndoableAndRestorable();
    testMirrorCloneMovementAndMergeRestoreUndo();
    testMirrorPushCommitsRestoresAndUndoes();
    testLegacyStaticMirrorsUpgradeOnRestore();

    if (failures == 0) {
        std::cout << "GameplaySessionTests: " << checks << " checks passed\n";
        return 0;
    }

    std::cerr << "GameplaySessionTests: " << failures << " of " << checks << " checks failed\n";
    return 1;
}
