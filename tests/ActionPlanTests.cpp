// Headless tests for action planning.
//
// Planning is separated from execution so that an action's outcome is settled
// by a pure function of the world at the instant it begins. These tests pin
// that separation: the planners decide everything except the running move
// total, and re-planning the same inputs gives the same answer.

#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/ActionPlan.hpp"
#include "engine/Reservation.hpp"
#include "engine/StateDelta.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <ranges>

#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace sokoban;

[[nodiscard]] GridPosition3 cell(int x, int y, int z)
{
    return { x, y, z };
}

[[nodiscard]] Puzzle makePuzzle(
    const std::vector<std::vector<std::string>>& layers,
    CharacterType character = CharacterType::Rogue)
{
    return loadWithBeamPower(
        { .layers = layers, .character = character }, "test puzzle");
}

// Ground along the bottom layer, with the player at (1,0) and a rock at (2,0)
// on the layer above, so the player can push it right or walk left freely.
[[nodiscard]] Puzzle roomWithRock()
{
    return makePuzzle({
        { "....." },
        { " CR  " },
    });
}

void testPlayerStepPlansAPush()
{
    TEST("playerStepPlansAPush");
    const Puzzle puzzle = roomWithRock();
    const GameState state = rules::initialState(puzzle);

    const std::optional<plans::PlannedAction> planned = plans::planPlayerStep(
        puzzle, state, MoveDirection::Right, {}, 0.25f);
    CHECK(planned.has_value());
    if (!planned) {
        return;
    }
    CHECK(planned->action.before == state);
    CHECK(planned->action.after.players[0].cell == cell(2, 0, 1));
    CHECK(planned->action.after.movables[0].cell == cell(3, 0, 1));
    CHECK(planned->action.playerPushing);
    CHECK(planned->action.facingDirection == MoveDirection::Right);
    CHECK(planned->action.durationSeconds == 0.25f);
    CHECK(!planned->action.reversed);
    // The session owns the running total, so the planner leaves it alone.
    CHECK(planned->action.playerMoveCountBefore == 0);
    CHECK(planned->action.playerMoveCountAfter == 0);
}

void testLongStepPushUsesOnlyItsEndpoints()
{
    TEST("longStepPushUsesOnlyItsEndpoints");
    std::vector<std::vector<std::string>> layers {
        { ".....", "....." }, { "     ", "CRR  " },
    };
    layers[1][0][0] = tileTypeToChar(TileType::BeamEmitterOrangeSouth);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const auto planned = plans::planPlayerStep(
        puzzle, before, MoveDirection::Right, {}, 0.25f);
    CHECK(planned.has_value());
    if (!planned) return;
    CHECK(planned->action.playerPushing);
    CHECK(planned->action.after.players[0].cell == cell(2, 1, 1));
    CHECK(rules::movableAt(planned->action.after, cell(1, 1, 1)) != nullptr);
    CHECK(rules::movableAt(planned->action.after, cell(3, 1, 1)) != nullptr);
    CHECK(planned->legs.size() == 1);
    CHECK(planned->action.durationSeconds == 0.25f);
    const auto claims = plans::reservationsFor(*planned);
    CHECK(std::ranges::none_of(claims.cells, [&](const Reservation& claim) {
        return claim.cell == cell(1, 1, 1);
    }));
}

void testBluePoweredPushUsesPushMetadataForANonPushingHero()
{
    TEST("bluePoweredPushUsesPushMetadataForANonPushingHero");
    std::vector<std::vector<std::string>> layers {
        { ".....", ".....", "....." },
        { "     ", " CRR ", "     " },
    };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterBlueSouth);
    layers[1][2][1] = tileTypeToChar(TileType::BeamEmitterBlueNorth);
    const Puzzle puzzle = makePuzzle(layers, CharacterType::Cleric);
    const GameState before = rules::initialState(puzzle);
    CHECK(before.players[0].abilities(puzzle.character()).pushPower == 0);
    const auto planned = plans::planPlayerStep(
        puzzle, before, MoveDirection::Right, {}, 0.25f);
    CHECK(planned.has_value());
    if (!planned) return;
    CHECK(planned->action.playerPushing);
    CHECK(!planned->action.playerPulling);
    CHECK(planned->action.after.players[0].cell == cell(2, 1, 1));
    CHECK(rules::movableAt(planned->action.after, cell(3, 1, 1)) != nullptr);
    CHECK(rules::movableAt(planned->action.after, cell(4, 1, 1)) != nullptr);
}

void testPinkEndpointPlanReservesOnlyTheTeleportEndpoints()
{
    TEST("pinkEndpointPlanReservesOnlyTheTeleportEndpoints");
    std::vector<std::vector<std::string>> layers {
        { "......." }, { " C    R" },
    };
    layers[1][0][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
    layers[1][0][3] = tileTypeToChar(TileType::Crystal);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState before = rules::initialState(puzzle);
    const auto planned = plans::planPlayerStep(
        puzzle, before, MoveDirection::Right, {}, 0.25f);
    CHECK(planned.has_value());
    if (!planned) return;
    CHECK(planned->action.after.players[0].cell == cell(5, 0, 1));
    CHECK(!planned->action.playerPushing);
    CHECK(planned->action.after.movables == before.movables);
    CHECK(planned->legs.size() == 1);
    CHECK(planned->action.durationSeconds == 0.25f);
    const auto claims = plans::reservationsFor(*planned);
    for (int x = 2; x < 5; ++x) {
        CHECK(std::ranges::none_of(claims.cells, [&](const Reservation& claim) {
            return claim.cell == cell(x, 0, 1);
        }));
    }
}

void testYellowBreakPlanDoesNotReportAPush()
{
    TEST("yellowBreakPlanDoesNotReportAPush");
    std::vector<std::vector<std::string>> layers {
        { ".....", "....." }, { "     ", " CR# " },
    };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterYellowSouth);
    const auto puzzle = makePuzzle(layers);
    const auto before = rules::initialState(puzzle);
    const auto planned = plans::planPlayerStep(
        puzzle, before, MoveDirection::Right, {}, 0.25f);
    CHECK(planned.has_value());
    if (!planned) return;
    CHECK(!planned->action.playerPushing);
    CHECK(!planned->action.playerPulling);
    CHECK(planned->action.after.players[0].cell == before.players[0].cell);
    const auto broken = plans::stoneBrokenByPlayer(puzzle, planned->action, 0);
    CHECK(broken.has_value());
    if (broken) {
        CHECK(before.movables[*broken].type == TileType::Rock);
        CHECK(planned->action.after.movables[*broken].dead);
    }
    CHECK(!plans::stoneBrokenByPlayer(puzzle, plans::inverted(planned->action), 0));
    // An ambient kill with no walking input is not a Yellow break.
    auto rangedDeath = planned->action;
    rangedDeath.facingDirection.reset();
    CHECK(!plans::stoneBrokenByPlayer(puzzle, rangedDeath, 0));
    // Entering the newly cleared tile takes a later movement attempt.
    const auto next = plans::planPlayerStep(puzzle, planned->action.after,
        MoveDirection::Right, {}, 0.25f);
    CHECK(next.has_value());
    if (next) {
        CHECK(next->action.after.players[0].cell == cell(2, 1, 1));
        CHECK(!plans::stoneBrokenByPlayer(puzzle, next->action, 0));
    }
}

void testRedUnlockPlansAnInPlaceActionBeforeWalkingThroughTheGate()
{
    TEST("redUnlockPlansAnInPlaceActionBeforeWalkingThroughTheGate");
    for (const bool longStep : { false, true }) {
        std::vector<std::vector<std::string>> layers {
            { "......", "......", "......" },
            { "      ", longStep ? " C G  " : " CG   ", "      " },
        };
        const GridPosition3 gateCell { longStep ? 3 : 2, 1, 1 };
        layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterRedSouth);
        if (longStep) layers[1][2][1] = tileTypeToChar(TileType::BeamEmitterOrangeNorth);
        const auto puzzle = loadWithBeamPower({
            .layers = layers,
            .gates = { { .cell = gateCell, .color = { 1, 0, 0 } } },
        }, "red gate unlock plan");
        const auto before = rules::initialState(puzzle);
        const auto planned = plans::planPlayerStep(
            puzzle, before, MoveDirection::Right, {}, 0.25f);
        CHECK(planned.has_value());
        if (!planned) continue;
        CHECK(planned->action.after.players[0].cell == before.players[0].cell);
        CHECK(!planned->action.playerPushing);
        CHECK(!planned->action.playerPulling);
        CHECK(planned->pressurePlateActivityChanged);
        CHECK(plans::redGateUnlockedByPlayer(puzzle, planned->action, 0) == gateCell);
        CHECK(!plans::redGateUnlockedByPlayer(puzzle, plans::inverted(planned->action), 0));
        auto ambient = planned->action;
        ambient.facingDirection.reset();
        CHECK(!plans::redGateUnlockedByPlayer(puzzle, ambient, 0));
        auto moved = planned->action;
        moved.after.players[0].cell = gateCell;
        CHECK(!plans::redGateUnlockedByPlayer(puzzle, moved, 0));

        const auto entered = plans::planPlayerStep(
            puzzle, planned->action.after, MoveDirection::Right, {}, 0.25f);
        CHECK(entered.has_value());
        if (entered) {
            CHECK(entered->action.after.players[0].cell == gateCell);
            CHECK(!plans::redGateUnlockedByPlayer(puzzle, entered->action, 0));
        }
    }
}

void testLightOnAPushedUnitPlansTheSameInPlaceActions()
{
    TEST("lightOnAPushedUnitPlansTheSameInPlaceActions");
    // The crystal is lit and the hero is not. A second one between them, or a
    // step that orange light on it lengthens, puts the target further away.
    for (const bool red : { false, true }) {
        for (const bool far : { false, true }) {
            std::vector<std::vector<std::string>> layers {
                { "........", "........", "........" }, { "        ", " C      ", "        " },
            };
            const GridPosition3 target { far ? 5 : 3, 1, 1 };
            const int lit = far ? 3 : 2;
            layers[1][1][2] = tileTypeToChar(TileType::Crystal);
            layers[1][1][static_cast<std::size_t>(lit)] = tileTypeToChar(TileType::Crystal);
            layers[1][1][static_cast<std::size_t>(target.x)] =
                tileTypeToChar(red ? TileType::Gate : TileType::Rock);
            layers[1][1][static_cast<std::size_t>(target.x) + 1] = tileTypeToChar(TileType::Wall);
            layers[1][0][static_cast<std::size_t>(lit)] =
                tileTypeToChar(red ? TileType::BeamEmitterRedSouth : TileType::BeamEmitterYellowSouth);
            if (far) {
                layers[1][2][static_cast<std::size_t>(lit)] =
                    tileTypeToChar(TileType::BeamEmitterOrangeNorth);
            }
            Puzzle::Definition definition { .layers = layers, .character = CharacterType::Knight };
            if (red) definition.gates = { { .cell = target, .color = { 1, 0, 0 } } };
            const auto puzzle = loadWithBeamPower(definition, "light on a pushed unit");
            auto before = rules::initialState(puzzle);
            before.players[0].character = CharacterType::Knight;
            const auto planned = plans::planPlayerStep(
                puzzle, before, MoveDirection::Right, {}, 0.25f);
            CHECK(planned.has_value());
            if (!planned) continue;
            CHECK(planned->action.after.players[0].cell == before.players[0].cell);
            CHECK(!planned->action.playerPushing);
            const auto stone = plans::stoneBrokenByPlayer(puzzle, planned->action, 0);
            const auto gate = plans::redGateUnlockedByPlayer(puzzle, planned->action, 0);
            CHECK(stone.has_value() == !red);
            CHECK(gate == (red ? std::optional(target) : std::nullopt));
            if (stone) CHECK(before.movables[*stone].cell == target);
            CHECK(!plans::stoneBrokenByPlayer(puzzle, plans::inverted(planned->action), 0));
        }
    }
}

void testOccupiedPinkEndpointDoesNotProduceAPushPlan()
{
    TEST("occupiedPinkEndpointDoesNotProduceAPushPlan");
    std::vector<std::vector<std::string>> layers {
        { "........." }, { "  C  CR  " },
    };
    layers[1][0][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
    const Puzzle puzzle = makePuzzle(layers);
    GameState before = rules::initialState(puzzle);
    before.players[0].character = CharacterType::Knight;
    CHECK(before.players[0].abilities(puzzle.character()).pushPower ==
        CharacterAbilities::unlimitedPush);
    CHECK(!plans::planPlayerStep(puzzle, before, MoveDirection::Right, {}, 0.25f));
}

void testPinkTeleportDoesNotBorrowBardMovementAsPushOrPullEffort()
{
    TEST("pinkTeleportDoesNotBorrowBardMovementAsPushOrPullEffort");
    for (const bool pulling : { false, true }) {
        std::vector<std::vector<std::string>> layers {
            { "..........", "..........", ".........." },
            { pulling ? "   C      " : "      C   ", "          ",
                pulling ? "  RC      " : "  C   R   " },
        };
        // Only the hero is in the light: the rock beside the Bard ends it.
        layers[1][2][pulling ? 7 : 0] = tileTypeToChar(
            pulling ? TileType::BeamEmitterPinkWest : TileType::BeamEmitterPinkEast);
        const Puzzle puzzle = makePuzzle(layers);
        GameState before = rules::initialState(puzzle);
        before.players[0].character = CharacterType::Bard;
        before.players[1].character = pulling ? CharacterType::Thief : CharacterType::Knight;
        // One player plan drives a control group, so both heroes must share
        // input for the Bard and the teleporter to act simultaneously.
        before.players[1].controller = before.players[0].controller;
        const auto planned = plans::planPlayerStep(
            puzzle, before, MoveDirection::Right, {}, 0.25f);
        CHECK(planned.has_value());
        if (!planned) continue;
        CHECK(!planned->action.playerPushing);
        CHECK(!planned->action.playerPulling);
        CHECK(planned->action.after.players[1].cell == cell(pulling ? 6 : 5, 2, 1));
        const auto rock = std::ranges::find(before.movables, TileType::Rock,
            &GameState::Movable::type);
        CHECK(rock != before.movables.end());
        if (rock != before.movables.end()) {
            const auto index = static_cast<std::size_t>(rock - before.movables.begin());
            CHECK(planned->action.after.movables[index].cell == cell(pulling ? 3 : 7, 2, 1));
        }
    }
}

void testRockPushPlansAndReservesTheWholeStack()
{
    TEST("rockPushPlansAndReservesTheWholeStack");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "CR   " },
        { " R   " },
        { " C   " },
    });
    const GameState before = rules::initialState(puzzle);
    const auto planned = plans::planPlayerStep(
        puzzle, before, MoveDirection::Right, {}, 0.25f,
        rules::playerControllerId(before, 0));
    CHECK(planned.has_value());
    if (!planned) {
        return;
    }
    const GameState& after = planned->action.after;
    CHECK(planned->legs.size() == 1);
    CHECK(planned->action.playerPushing);
    CHECK(after.players[0].cell == cell(1, 0, 1));
    CHECK(after.movables[0].cell == cell(2, 0, 1));
    CHECK(after.movables[1].cell == cell(2, 0, 2));
    CHECK(after.players[1].cell == cell(2, 0, 3));
    auto expectedRider = before.players[1];
    expectedRider.cell = cell(2, 0, 3);
    CHECK(after.players[1] == expectedRider);
    CHECK(!rules::anyPlayerDead(after));

    const StateDelta delta = StateDelta::between(before, after);
    CHECK(delta.changedEntityCount() == 4);
    CHECK(delta.players.size() == 2);
    CHECK(delta.movables.size() == 2);
    const auto changedIds = StateDelta::changedEntityIds(before, after);
    for (const EntityId id : { before.players[0].id, before.players[1].id,
             before.movables[0].id, before.movables[1].id }) {
        CHECK(std::ranges::find(changedIds, id) != changedIds.end());
    }

    const auto claims = plans::reservationsFor(*planned);
    for (int z = 1; z <= 3; ++z) {
        for (int x = 1; x <= 2; ++x) {
            CHECK(std::ranges::any_of(claims.cells, [&](const Reservation& claim) {
                return claim.cell == cell(x, 0, z) && claim.firstStep == 0 &&
                    (x == 1 || !claim.lastStep.has_value());
            }));
        }
    }

    const ActionPlan reverse = plans::inverted(planned->action);
    CHECK(reverse.before == after);
    CHECK(reverse.after == before);
    GameState restored = after;
    StateDelta::between(reverse.before, reverse.after).applyTo(restored);
    CHECK(restored == before);
}

void testPlayerStepWithoutMovementHasNoPlan()
{
    TEST("playerStepWithoutMovementHasNoPlan");
    const Puzzle puzzle = makePuzzle({ { "...", "..." }, { " # ", " C " } });
    const GameState state = rules::initialState(puzzle);
    // Into the wall above.
    CHECK(!plans::planPlayerStep(puzzle, state, MoveDirection::Up, {}, 0.25f));
}

void testPlanningIsPureAndRepeatable()
{
    TEST("planningIsPureAndRepeatable");
    // The whole point of planning up front: the same world gives the same
    // answer, every time, with nothing carried between calls.
    const Puzzle puzzle = roomWithRock();
    const GameState state = rules::initialState(puzzle);

    const std::optional<plans::PlannedAction> first =
        plans::planPlayerStep(puzzle, state, MoveDirection::Right, {}, 0.25f);
    const std::optional<plans::PlannedAction> second =
        plans::planPlayerStep(puzzle, state, MoveDirection::Right, {}, 0.25f);
    CHECK(first == second);

    // Planning must not have touched the state it was given.
    CHECK(state == rules::initialState(puzzle));
}

void testWalkingWithoutPushing()
{
    TEST("walkingWithoutPushing");
    const Puzzle puzzle = roomWithRock();
    const GameState state = rules::initialState(puzzle);
    const std::optional<plans::PlannedAction> planned = plans::planPlayerStep(
        puzzle, state, MoveDirection::Left, {}, 0.25f);
    CHECK(planned.has_value());
    if (planned) {
        CHECK(planned->action.after.players[0].cell == cell(0, 0, 1));
        // Nothing was in the way, so this is a walk rather than a push.
        CHECK(!planned->action.playerPushing);
        CHECK(planned->action.after.movables[0].cell == cell(2, 0, 1));
    }
}

void testKnightEnemyPushUsesThePushPresentation()
{
    TEST("knightEnemyPushUsesThePushPresentation");
    const Puzzle puzzle = makePuzzle({
        { "..." },
        { "CN " },
    }, CharacterType::Knight);
    const std::optional<plans::PlannedAction> planned = plans::planPlayerStep(
        puzzle,
        rules::initialState(puzzle),
        MoveDirection::Right,
        {},
        0.25f);
    CHECK(planned.has_value());
    if (planned) {
        CHECK(planned->action.playerPushing);
        CHECK(planned->action.after.enemies[0].cell == cell(2, 0, 1));
    }
}

void testThiefPullIsPlannedAsPulling()
{
    TEST("thiefPullIsPlannedAsPulling");
    const Puzzle puzzle = makePuzzle({
        { "...." },
        { "RU  " },
    });
    const std::optional<plans::PlannedAction> planned = plans::planPlayerStep(
        puzzle,
        rules::initialState(puzzle),
        MoveDirection::Right,
        {},
        0.25f);
    CHECK(planned.has_value());
    if (planned) {
        CHECK(planned->action.playerPulling);
        CHECK(!planned->action.playerPushing);
        CHECK(planned->action.after.players[0].cell == cell(2, 0, 1));
        CHECK(planned->action.after.movables[0].cell == cell(1, 0, 1));
    }

    const Puzzle enemyPuzzle = makePuzzle({
        { "...." },
        { "NU  " },
    });
    const std::optional<plans::PlannedAction> enemyPlanned =
        plans::planPlayerStep(
            enemyPuzzle,
            rules::initialState(enemyPuzzle),
            MoveDirection::Right,
            {},
            0.25f);
    CHECK(enemyPlanned.has_value());
    if (enemyPlanned) {
        CHECK(enemyPlanned->action.playerPulling);
        CHECK(enemyPlanned->action.after.enemies[0].cell == cell(1, 0, 1));
    }
}

void testWitchSwapDoesNotUseThePushPresentation()
{
    TEST("witchSwapDoesNotUseThePushPresentation");
    const Puzzle puzzle = makePuzzle({
        { ".." },
        { "HR" },
    });
    const std::optional<plans::PlannedAction> planned =
        plans::planPlayerStep(
            puzzle,
            rules::initialState(puzzle),
            MoveDirection::Right,
            {},
            0.25f);
    CHECK(planned.has_value());
    if (planned) {
        CHECK(!planned->action.playerPushing);
        CHECK(planned->action.after.players[0].cell == cell(1, 0, 1));
        CHECK(planned->action.after.movables[0].cell == cell(0, 0, 1));
    }


    const Puzzle enemyPuzzle = makePuzzle({
        { "...." },
        { "H N " },
    });
    const std::optional<plans::PlannedAction> enemyPlanned =
        plans::planPlayerStep(
            enemyPuzzle,
            rules::initialState(enemyPuzzle),
            MoveDirection::Right,
            {},
            0.25f);
    CHECK(enemyPlanned.has_value());
    if (enemyPlanned) {
        CHECK(!enemyPlanned->action.playerPushing);
        CHECK(enemyPlanned->action.after.players[0].cell == cell(2, 0, 1));
        CHECK(enemyPlanned->action.after.enemies[0].cell == cell(0, 0, 1));
    }
}

void testRestartPlan()
{
    TEST("restartPlan");
    const Puzzle puzzle = roomWithRock();
    const GameState initial = rules::initialState(puzzle);

    // Already at the opening state, so there is nothing to restart to.
    CHECK(!plans::restart(puzzle, initial, 0.25f));

    const std::optional<plans::PlannedAction> moved =
        plans::planPlayerStep(puzzle, initial, MoveDirection::Right, {}, 0.25f);
    CHECK(moved.has_value());
    if (!moved) {
        return;
    }
    const std::optional<ActionPlan> plan =
        plans::restart(puzzle, moved->action.after, 0.25f);
    CHECK(plan.has_value());
    if (plan) {
        CHECK(plan->before == moved->action.after);
        CHECK(plan->after == initial);
    }

    // A dead player has to stay dead until undone; restart must not rescue it.
    GameState dead = initial;
    dead.players[0].dead = true;
    CHECK(!plans::restart(puzzle, dead, 0.25f));
}

void testInvertedSwapsEndpointsAndCounts()
{
    TEST("invertedSwapsEndpointsAndCounts");
    const Puzzle puzzle = roomWithRock();
    const GameState state = rules::initialState(puzzle);
    std::optional<plans::PlannedAction> forward =
        plans::planPlayerStep(puzzle, state, MoveDirection::Right, {}, 0.25f);
    CHECK(forward.has_value());
    if (!forward) {
        return;
    }
    forward->action.playerMoveCountBefore = 4;
    forward->action.playerMoveCountAfter = 5;

    const ActionPlan back = plans::inverted(forward->action);
    CHECK(back.before == forward->action.after);
    CHECK(back.after == forward->action.before);
    CHECK(back.reversed);
    CHECK(back.playerMoveCountBefore == 5);
    CHECK(back.playerMoveCountAfter == 4);
    // Carried through so a reversed effort animation keeps its type.
    CHECK(back.playerPushing == forward->action.playerPushing);
    CHECK(back.playerPulling == forward->action.playerPulling);

    // Inverting twice returns the original, aside from the reversed flag that
    // marks which direction history is being walked in.
    ActionPlan again = plans::inverted(back);
    CHECK(again.before == forward->action.before);
    CHECK(again.after == forward->action.after);
    CHECK(again.playerMoveCountAfter == forward->action.playerMoveCountAfter);
}

void testPlayerMovementHelpers()
{
    TEST("playerMovementHelpers");
    const Puzzle puzzle = roomWithRock();
    const GameState state = rules::initialState(puzzle);
    const std::optional<plans::PlannedAction> planned = plans::planPlayerStep(
        puzzle, state, MoveDirection::Right, {}, 0.25f);
    CHECK(planned.has_value());
    if (!planned) {
        return;
    }
    CHECK(plans::anyPlayerMoved(planned->action.before, planned->action.after));
    CHECK(!plans::anyPlayerMoved(planned->action.before, planned->action.before));
    CHECK(plans::firstPlayerMovementDirection(planned->action.before, planned->action.after) ==
        MoveDirection::Right);
    // Backwards, which is how undo derives the facing it animates with.
    CHECK(plans::firstPlayerMovementDirection(planned->action.after, planned->action.before) ==
        MoveDirection::Left);
    CHECK(!plans::firstPlayerMovementDirection(planned->action.before, planned->action.before));

    // A player appearing or vanishing counts as movement, because mirror
    // activation adds reflections and undo removes them again.
    GameState grown = planned->action.before;
    grown.players.push_back({ .id = 99, .cell = cell(4, 0, 1) });
    CHECK(plans::anyPlayerMoved(planned->action.before, grown));
}

// An ice block the player can push, with a long run of floor ahead of it and a
// wall to stop it. Ice is a movable that keeps its momentum, not a floor.
// A puzzle together with a state whose entities have been placed by hand.
struct Fixture {
    Puzzle puzzle;
    GameState state;
};

// Moves authored movables onto the cells a test needs them on.
//
// Why this is necessary at all: a movable's start tile ('R', 'I') resolves to
// Air, so "a rock standing on a conveyor" cannot be authored - the cell is
// either the rock or the belt, never both. Every belt scenario would otherwise
// have to be reached by pushing something on, which makes the setup longer than
// the test and drags the push's own mechanics into a test about belts.
//
// The result is the state that push would have produced, without the push. It
// is deliberately not validated: these are reachable configurations, and a test
// that wants an unreachable one is welcome to it.
void placeMovables(GameState& state, const std::vector<GridPosition3>& cells)
{
    for (std::size_t i = 0; i < cells.size() && i < state.movables.size(); ++i) {
        state.movables[i].cell = cells[i];
    }
}

// A belt running right along row 0 with two movables queued on its leftmost
// cells, and the player parked on row 1 clear of it.
//
// `movables[0]` is the follower at x=0; `movables[1]` is the leader at x=1.
[[nodiscard]] Fixture beltWithTwoRiders()
{
    Puzzle puzzle = makePuzzle({
        { "........", "........" },
        { ">>>>>>>#", "CRR     " },
    });
    GameState state = rules::initialState(puzzle);
    placeMovables(state, { cell(0, 0, 1), cell(1, 0, 1) });
    return { std::move(puzzle), std::move(state) };
}

[[nodiscard]] Puzzle iceRink()
{
    return makePuzzle({
        { "........" },
        { "CI     #" },
    });
}

void testSlideResolvesAsOneAction()
{
    TEST("slideResolvesAsOneAction");
    const Puzzle puzzle = iceRink();
    const GameState state = rules::initialState(puzzle);
    const std::optional<plans::PlannedAction> pushed = plans::planPlayerStep(
        puzzle, state, MoveDirection::Right, {}, 0.2f);
    CHECK(pushed.has_value());
    if (!pushed) {
        return;
    }
    const std::optional<plans::PlannedAction> planned = plans::planSlides(
        puzzle,
        pushed->action.after,
        plans::slidingEntities(pushed->action.after),
        {},
        0.2f);
    CHECK(planned.has_value());
    if (!planned) {
        return;
    }

    // The rock's whole journey is settled here, not one tile at a time. It runs
    // out of ice or hits the wall; either way the destination is decided before
    // anything has moved.
    CHECK(planned->legs.size() > 1);
    CHECK(!plans::anySlideMomentum(planned->action.after));
    CHECK(planned->legs.back() == planned->action.after);
    // Duration covers every leg, so the animation has time to play them.
    const float expected =
        0.2f * static_cast<float>(planned->legs.size());
    CHECK(std::abs(planned->action.durationSeconds - expected) < 0.0001f);
    // The separate slide does not take another player step or effort.
    CHECK(planned->action.after.players == pushed->action.after.players);
    CHECK(!planned->action.playerPushing);
    CHECK(!planned->action.playerPulling);
    CHECK(planned->action.playerMoveCountBefore == 0);
    CHECK(planned->action.playerMoveCountAfter == 0);
    CHECK(planned == plans::planSlides(
        puzzle,
        pushed->action.after,
        plans::slidingEntities(pushed->action.after),
        {},
        0.2f));

    // Every leg differs from the one before it: no wasted frames.
    for (std::size_t i = 1; i < planned->legs.size(); ++i) {
        CHECK(!(planned->legs[i] == planned->legs[i - 1]));
    }
}

void testSlideOutcomeIgnoresLaterInterference()
{
    TEST("slideOutcomeIgnoresLaterInterference");
    // The slide's destination is fixed before its first tile of travel, so
    // nothing that happens during the slide can be consulted afterwards.
    const Puzzle puzzle = iceRink();
    const std::optional<plans::PlannedAction> pushed = plans::planPlayerStep(
        puzzle, rules::initialState(puzzle), MoveDirection::Right, {}, 0.2f);
    CHECK(pushed.has_value());
    if (!pushed) {
        return;
    }
    const std::optional<plans::PlannedAction> planned = plans::planSlides(
        puzzle,
        pushed->action.after,
        plans::slidingEntities(pushed->action.after),
        {},
        0.2f);
    CHECK(planned.has_value());
    if (!planned) {
        return;
    }
    const GridPosition3 destination = planned->action.after.movables[0].cell;

    // Re-plan from a mid-slide leg with the world otherwise untouched: the rock
    // still ends up in the same place, which is what "already decided" means.
    const std::optional<plans::PlannedAction> resumed = plans::planSlides(
        puzzle,
        planned->legs.front(),
        plans::slidingEntities(planned->legs.front()),
        {},
        0.2f);
    CHECK(resumed.has_value());
    if (resumed) {
        CHECK(resumed->action.after.movables[0].cell == destination);
    }
}

void testChainStopsAtConveyors()
{
    TEST("chainStopsAtConveyors");
    // Belt motion is ambient and never ends, so chaining it would produce an
    // action that never finishes. A rider gets one step per action.
    const Puzzle puzzle = makePuzzle({
        { "...", "..." },
        { ">> ", "C  " },
    });
    GameState state = rules::initialState(puzzle);
    state.players[0].cell = cell(0, 0, 1);  // step onto the belt
    const std::optional<plans::PlannedAction> planned = plans::planConveyorRides(
        puzzle, state, plans::conveyorRiders(puzzle, state), {}, 0.2f);
    CHECK(planned.has_value());
    if (planned) {
        CHECK(planned->legs.size() == 1);
        // The belt has more to give, but this action is over.
        CHECK(rules::hasPendingMotion(puzzle, planned->action.after));
        CHECK(!plans::anySlideMomentum(planned->action.after));
    }
}

void testSlideMomentumDetection()
{
    TEST("slideMomentumDetection");
    GameState state;
    CHECK(!plans::anySlideMomentum(state));
    state.movables.push_back({ .id = 1, .type = TileType::Rock });
    CHECK(!plans::anySlideMomentum(state));
    state.movables[0].sliding = MoveDirection::Right;
    CHECK(plans::anySlideMomentum(state));
    state.movables[0].sliding.reset();
    state.players.push_back({ .id = 2 });
    state.players[0].sliding = MoveDirection::Left;
    CHECK(plans::anySlideMomentum(state));
    state.players[0].sliding.reset();
    state.enemies.push_back({
        .id = 3,
        .sliding = MoveDirection::Right,
    });
    CHECK(plans::anySlideMomentum(state));
}

// Plans leave unrelated motion alone so actions can run concurrently.

void testPlayerStepIsOneStepAndLeavesTheSlideBehind()
{
    TEST("playerStepIsOneStepAndLeavesTheSlideBehind");
    const Puzzle puzzle = iceRink();
    const GameState state = rules::initialState(puzzle);

    const std::optional<plans::PlannedAction> planned = plans::planPlayerStep(
        puzzle, state, MoveDirection::Right, {}, 0.2f);
    CHECK(planned.has_value());
    if (!planned) {
        return;
    }

    // One tile, one leg. The player is released after their own step instead of
    // being held for however far the block they pushed travels.
    CHECK(planned->legs.size() == 1);
    CHECK(planned->action.after.players[0].cell == cell(1, 0, 1));
    CHECK(planned->action.playerPushing);
    // The block is left mid-slide, for a separate plan to carry.
    CHECK(planned->action.after.movables[0].cell == cell(2, 0, 1));
    CHECK(planned->action.after.movables[0].sliding == MoveDirection::Right);
}

void testSlidePlanSettlesTheDestination()
{
    TEST("slidePlanSettlesTheDestination");
    const Puzzle puzzle = iceRink();
    const GameState pushed = plans::planPlayerStep(
        puzzle, rules::initialState(puzzle), MoveDirection::Right, {}, 0.2f)
                                ->action.after;

    const std::vector<EntityId> sliding = plans::slidingEntities(pushed);
    CHECK(sliding.size() == 1);
    if (sliding.empty()) {
        return;
    }

    const std::optional<plans::PlannedAction> slide =
        plans::planSlides(puzzle, pushed, sliding, {}, 0.2f);
    CHECK(slide.has_value());
    if (!slide) {
        return;
    }

    // The whole journey, decided now. Nothing that happens while it travels can
    // move where it stops.
    CHECK(slide->legs.size() > 1);
    CHECK(!plans::anySlideMomentum(slide->action.after));
    CHECK(slide->action.after.movables[0].cell == cell(6, 0, 1));
    // The player is not this action's to move, so it must be untouched.
    CHECK(slide->action.after.players[0] == pushed.players[0]);
}

void testSlidePlanLeavesUnrelatedMomentumAlone()
{
    TEST("slidePlanLeavesUnrelatedMomentumAlone");
    const Puzzle puzzle = makePuzzle({
        { "........", "........" },
        { "CI  #   ", " I     #" },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].sliding = MoveDirection::Right;
    state.movables[1].sliding = MoveDirection::Right;

    const std::optional<plans::PlannedAction> slide = plans::planSlides(
        puzzle, state, { state.movables[0].id }, {}, 0.2f);
    CHECK(slide.has_value());
    if (slide) {
        CHECK(slide->action.after.movables[0].cell == cell(3, 0, 1));
        CHECK(!slide->action.after.movables[0].sliding);
        CHECK(slide->action.after.movables[1] == state.movables[1]);
        CHECK(slide->action.after.players == state.players);
        CHECK(plans::anySlideMomentum(slide->action.after));
        // The unrelated slider cannot keep this action looping after its own
        // rock has stopped. Every recorded leg belongs to the selected rock.
        CHECK(slide->legs.size() <
            static_cast<std::size_t>(plans::maxChainedSteps));
        for (const GameState& leg : slide->legs) {
            CHECK(leg.movables[1] == state.movables[1]);
        }
    }
}

void testPlayerStepLeavesAmbientRidersAlone()
{
    TEST("playerStepLeavesAmbientRidersAlone");
    const Puzzle puzzle = makePuzzle({
        { ".....", "....." },
        { "C   R", " >   " },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(1, 1, 1); // onto the belt

    const std::optional<plans::PlannedAction> planned = plans::planPlayerStep(
        puzzle, state, MoveDirection::Right, {}, 0.2f);
    CHECK(planned.has_value());
    if (planned) {
        CHECK(planned->action.after.players[0].cell == cell(1, 0, 1));
        CHECK(planned->action.after.movables[0] == state.movables[0]);
    }
}

void testConveyorRideIsOneStepPerAction()
{
    TEST("conveyorRideIsOneStepPerAction");
    const Puzzle puzzle = makePuzzle({
        { ".....", "....." },
        { "C   R", " >>  " },
    });
    GameState state = rules::initialState(puzzle);
    state.movables[0].cell = cell(1, 1, 1);

    const std::vector<EntityId> riders = plans::conveyorRiders(puzzle, state);
    CHECK(riders.size() == 1);
    if (riders.empty()) {
        return;
    }

    const std::optional<plans::PlannedAction> ride =
        plans::planConveyorRides(puzzle, state, riders, {}, 0.2f);
    CHECK(ride.has_value());
    if (ride) {
        // The belt has more to give, but this action is over: ambient motion
        // never terminates, so a chained ride would never end, and one-step
        // claims are what keep the area around a belt usable.
        CHECK(ride->legs.size() == 1);
        CHECK(ride->action.after.movables[0].cell == cell(2, 1, 1));
        CHECK(ride->action.after.players[0] == state.players[0]);
    }

    GameState enemyState = rules::initialState(puzzle);
    enemyState.enemies.push_back({
        .id = 99,
        .cell = cell(1, 1, 1),
    });
    const std::vector<EntityId> enemyRiders =
        plans::conveyorRiders(puzzle, enemyState);
    CHECK(enemyRiders.size() == 1);
    const std::optional<plans::PlannedAction> enemyRide =
        enemyRiders.empty()
        ? std::nullopt
        : plans::planConveyorRides(
              puzzle, enemyState, enemyRiders, {}, 0.2f);
    CHECK(enemyRide.has_value());
    if (enemyRide) {
        CHECK(enemyRide->action.after.enemies[0].cell == cell(2, 1, 1));
    }
}

void testScopedPlannersRefuseEntitiesWithNothingToDo()
{
    TEST("scopedPlannersRefuseEntitiesWithNothingToDo");
    const Puzzle puzzle = iceRink();
    const GameState state = rules::initialState(puzzle);

    // No momentum and no belt: nothing to plan, and saying so is how the
    // session's admit loop terminates.
    CHECK(plans::slidingEntities(state).empty());
    CHECK(plans::conveyorRiders(puzzle, state).empty());
    CHECK(!plans::planSlides(puzzle, state, { state.movables[0].id }, {}, 0.2f));
    CHECK(!plans::planConveyorRides(
        puzzle, state, { state.movables[0].id }, {}, 0.2f));
    // Empty and invalid-only batches must never select the whole world.
    GameState moving = state;
    moving.movables[0].sliding = MoveDirection::Right;
    CHECK(plans::planSlides(
        puzzle, moving, plans::slidingEntities(moving), {}, 0.2f).has_value());
    CHECK(!plans::planSlides(puzzle, moving, {}, {}, 0.2f));
    CHECK(!plans::planSlides(puzzle, moving, { invalidEntityId }, {}, 0.2f));

    const Fixture belt = beltWithTwoRiders();
    CHECK(plans::planConveyorRides(
        belt.puzzle,
        belt.state,
        plans::conveyorRiders(belt.puzzle, belt.state),
        {},
        0.2f).has_value());
    CHECK(!plans::planConveyorRides(belt.puzzle, belt.state, {}, {}, 0.2f));
    CHECK(!plans::planConveyorRides(
        belt.puzzle, belt.state, { invalidEntityId }, {}, 0.2f));
}

} // namespace

void testOutcomeSurvivesAnyChangeOutsideItsClaims()
{
    TEST("outcomeSurvivesAnyChangeOutsideItsClaims");
    // The guarantee, stated as an executable property.
    //
    // A plan's outcome is a pure function of the state at the instant it was
    // made, and its claims are what the reservation table will protect. So
    // mutating any cell the plan does not claim must leave its outcome
    // bit-for-bit identical - and if it does not, either the claim set is
    // understated or the planner is consulting something no claim covers.
    // Either way the table would then be admitting concurrency that can change
    // a committed outcome, which is the one thing this design exists to make
    // impossible.
    //
    // This is the property that let the read set go. The cell that stopped the
    // slide used to be declared as a read; under the claim rule the block claims
    // its whole path from the start, so the only cells left unclaimed are ones
    // it never touches - and those are exactly the ones this loop mutates.
    //
    // Note the asymmetry being tested: this says nothing about whether the claim
    // set is *tight*. An overstated one only refuses concurrency that would have
    // been safe, which costs responsiveness and never correctness.
    const Puzzle puzzle = makePuzzle({
        { "........", "........" },
        { "CI     #", "        " },
    });
    const GameState pushed = plans::planPlayerStep(
        puzzle, rules::initialState(puzzle), MoveDirection::Right, {}, 0.2f)
                                ->action.after;

    const std::vector<EntityId> sliding = plans::slidingEntities(pushed);
    CHECK(sliding.size() == 1);
    if (sliding.empty()) {
        return;
    }
    const std::optional<plans::PlannedAction> slide =
        plans::planSlides(puzzle, pushed, sliding, {}, 0.2f);
    CHECK(slide.has_value());
    if (!slide) {
        return;
    }
    const ActionReservations claims = plans::reservationsFor(*slide);

    const auto claimed = [&](GridPosition3 at) {
        return std::ranges::any_of(
            claims.cells,
            [&](const Reservation& reservation) {
                return reservation.cell.x == at.x &&
                    reservation.cell.y == at.y &&
                    reservation.cell.z == at.z;
            });
    };

    // Every free cell on the board the slide does not claim.
    // Putting the player on each in turn is the strongest mutation available
    // here, since a player is exactly the kind of thing that could block it.
    int tested = 0;
    for (int y = 0; y <= 1; ++y) {
        for (int x = 0; x < 8; ++x) {
            const GridPosition3 at = cell(x, y, 1);
            if (claimed(at) || !rules::staticCellAllowsEntity(puzzle, at)) {
                continue;
            }

            GameState mutated = pushed;
            mutated.players[0].cell = at;
            const std::optional<plans::PlannedAction> replanned =
                plans::planSlides(puzzle, mutated, sliding, {}, 0.2f);
            CHECK(replanned.has_value());
            if (!replanned) {
                continue;
            }
            ++tested;
            // The block lands in exactly the same place, having taken exactly
            // the same route to get there.
            CHECK(replanned->action.after.movables[0] ==
                slide->action.after.movables[0]);
            CHECK(replanned->legs.size() == slide->legs.size());
        }
    }
    // Guards against the property passing vacuously because nothing qualified.
    CHECK(tested > 0);
}

void testBeltRidersFollowEachOtherDownOneBelt()
{
    TEST("beltRidersFollowEachOtherDownOneBelt");
    const Fixture belt = beltWithTwoRiders();
    const std::vector<EntityId> riders =
        plans::conveyorRiders(belt.puzzle, belt.state);
    CHECK(riders.size() == 2);
    if (riders.size() != 2) {
        return;
    }

    const std::optional<plans::PlannedAction> ride = plans::planConveyorRides(
        belt.puzzle, belt.state, riders, {}, 0.2f);
    CHECK(ride.has_value());
    if (!ride) {
        return;
    }
    // Both advance. The follower moves into the cell the leader vacates during
    // the same step, which is the whole reason riders are planned as a set.
    CHECK(ride->action.after.movables[0].cell == cell(1, 0, 1));
    CHECK(ride->action.after.movables[1].cell == cell(2, 0, 1));
    // One step, never chained: belt motion does not terminate, so a chained
    // ride would be an action that never ends.
    CHECK(ride->legs.size() == 1);

    // And the bug the set exists to avoid. Planned one at a time, the follower
    // is outside its own plan's scope-mate, so it sees the leader as scenery
    // standing in the cell it is about to leave, and refuses to move. A queue
    // on a belt would never advance.
    const std::optional<plans::PlannedAction> followerAlone =
        plans::planConveyorRides(belt.puzzle, belt.state, { riders[0] }, {}, 0.2f);
    CHECK(!followerAlone.has_value());
    // The leader alone is fine - nothing is in front of it.
    const std::optional<plans::PlannedAction> leaderAlone =
        plans::planConveyorRides(belt.puzzle, belt.state, { riders[1] }, {}, 0.2f);
    CHECK(leaderAlone.has_value());
}

void testChainPlanningStopsAtTheCap()
{
    TEST("chainPlanningStopsAtTheCap");
    // `maxChainedSteps` guards against a cycle nobody has thought of rather
    // than an expected limit - with the mechanics as they stand a slide travels
    // in a straight line and is bounded by the board, and no arrangement of
    // ice, belts and falls has been found that loops. So the cap is reached
    // here the only way it can be: a corridor longer than the cap.
    //
    // What matters is that planning stops rather than running away, and that
    // stopping is safe. It is, because a capped plan leaves the block still
    // carrying momentum, and momentum is what ambient motion schedules on - so
    // the remainder is planned as a second action instead of being lost.
    const int width = plans::maxChainedSteps + 8;
    const std::string floor(static_cast<std::size_t>(width), '.');
    const std::string row =
        "CI" + std::string(static_cast<std::size_t>(width - 3), ' ') + "#";
    const Puzzle puzzle = makePuzzle({ { floor }, { row } });

    const std::optional<plans::PlannedAction> pushed = plans::planPlayerStep(
        puzzle, rules::initialState(puzzle), MoveDirection::Right, {}, 0.2f);
    CHECK(pushed.has_value());
    if (!pushed) {
        return;
    }
    const std::optional<plans::PlannedAction> planned = plans::planSlides(
        puzzle,
        pushed->action.after,
        plans::slidingEntities(pushed->action.after),
        {},
        0.2f);
    CHECK(planned.has_value());
    if (!planned) {
        return;
    }

    // Cut short exactly at the cap, not one leg over.
    CHECK(static_cast<int>(planned->legs.size()) == plans::maxChainedSteps);
    // And cut short rather than finished: the block is still travelling, so
    // this is genuinely the cap engaging and not a slide that happened to end.
    CHECK(plans::anySlideMomentum(planned->action.after));
    CHECK(planned->action.after.movables[0].cell.x < width - 2);

    // The remainder is still schedulable, which is what makes the cap safe to
    // hit. Ambient motion sees the momentum and plans the rest.
    const std::vector<EntityId> sliding =
        plans::slidingEntities(planned->action.after);
    CHECK(sliding.size() == 1);
    const std::optional<plans::PlannedAction> rest = plans::planSlides(
        puzzle, planned->action.after, sliding, {}, 0.2f);
    CHECK(rest.has_value());
    if (rest) {
        // Which finishes the journey at the wall.
        CHECK(rest->action.after.movables[0].cell == cell(width - 2, 0, 1));
        CHECK(!plans::anySlideMomentum(rest->action.after));
    }
}

void testWaterStreamPlansCarryPlatformsAndReserveTheirRiders()
{
    TEST("waterStreamPlansCarryPlatformsAndReserveTheirRiders");
    const Puzzle puzzle = makePuzzle({ { ".\"\"WW" }, { " $   " },
        { " R   " }, { " C   " } });
    const auto before = rules::initialState(puzzle);
    const auto riders = plans::conveyorRiders(puzzle, before);
    CHECK(riders == std::vector<EntityId> { before.movables[0].id });
    CHECK(plans::waterStreamRiders(puzzle, before) == riders);
    const auto ride = plans::planConveyorRides(puzzle, before, riders, {}, 0.2f);
    CHECK(ride.has_value());
    if (!ride) return;
    CHECK(ride->legs.size() == 1);
    CHECK(ride->action.after.movables[0].cell == cell(2, 0, 1));
    CHECK(ride->action.after.movables[1].cell == cell(2, 0, 2));
    CHECK(ride->action.after.players[0].cell == cell(2, 0, 3));
    CHECK(!ride->action.after.movables[0].fallen);
    CHECK(!ride->action.after.players[0].dead);
    CHECK(plans::planConveyorRides(puzzle, before, riders, {}, 0.2f) == ride);
    CHECK(!plans::planConveyorRides(puzzle, before, riders, { .conveyor = 0 }, 0.2f));
    const auto reverse = plans::inverted(ride->action);
    CHECK(reverse.before == ride->action.after);
    CHECK(reverse.after == before);
    const auto claims = plans::reservationsFor(*ride);
    for (int z = 1; z <= 3; ++z) {
        for (int x = 1; x <= 2; ++x) {
            CHECK(std::ranges::any_of(claims.cells, [&](const Reservation& claim) {
                return claim.cell == cell(x, 0, z);
            }));
        }
    }
    CHECK(plans::conveyorRiders(puzzle, ride->action.after) == riders);

    const Puzzle blocked = makePuzzle({ { "W\"WWW" }, { " $   " }, { " C#  " } });
    const auto blockedState = rules::initialState(blocked);
    CHECK(!plans::planConveyorRides(blocked, blockedState,
        plans::conveyorRiders(blocked, blockedState), {}, 0.2f));
}

void testWaterStreamRidersExcludeBeltsAboveStreams()
{
    TEST("waterStreamRidersExcludeBeltsAboveStreams");
    const Puzzle puzzle = makePuzzle({ { "W\"WWW", "W\"WWW" },
        { " $   ", "C>   " } });
    auto state = rules::initialState(puzzle);
    state.players[0].cell = cell(1, 1, 1);
    CHECK(plans::conveyorRiders(puzzle, state).size() == 2);
    CHECK(plans::waterStreamRiders(puzzle, state) ==
        std::vector<EntityId> { state.movables[0].id });
}

void testPushedPadStopsAtStreamBeforeCurrentRide()
{
    TEST("pushedPadStopsAtStreamBeforeCurrentRide");
    const Puzzle puzzle = makePuzzle({ { "...,WW", "WWW,WW", "WWWWWW" },
        { " C$   ", "      ", "      " },
        { "  R   ", "      ", "      " } });
    const auto initial = rules::initialState(puzzle);
    const auto shove = plans::planPlayerStep(puzzle, initial,
        MoveDirection::Right, { .playerMove = 3, .conveyor = 3 }, .2f);
    CHECK(shove.has_value());
    if (!shove) return;
    const auto& atStream = shove->action.after;
    CHECK(shove->action.durationSeconds == .2f);
    CHECK(atStream.players[0].cell == cell(2, 0, 1));
    CHECK(atStream.movables[0].cell == cell(3, 0, 1));
    CHECK(atStream.movables[1].cell == cell(3, 0, 2));
    CHECK(plans::slidingEntities(atStream).empty());

    const auto riders = plans::waterStreamRiders(puzzle, atStream);
    CHECK(riders == std::vector<EntityId> { atStream.movables[0].id });
    const auto ride = plans::planConveyorRides(puzzle, atStream, riders,
        { .conveyor = 3 }, .4f);
    CHECK(ride.has_value());
    if (!ride) return;
    CHECK(ride->action.after.movables[0].cell == cell(3, 2, 1));
    CHECK(ride->action.after.movables[1].cell == cell(3, 2, 2));
}

void testRoundRockBoardsPadWithoutOverridingItsCurrent()
{
    TEST("roundRockBoardsPadWithoutOverridingItsCurrent");
    const Puzzle puzzle = makePuzzle({ { "..WW,WW.", "WWWWWWWW" },
        { "C\\  $   ", "        " } });
    const auto initial = rules::initialState(puzzle);
    const auto shove = plans::planPlayerStep(puzzle, initial,
        MoveDirection::Right, {}, .2f);
    CHECK(shove.has_value());
    if (!shove) return;
    const auto& pushed = shove->action.after;
    const auto skip = plans::planSlides(puzzle, pushed,
        plans::slidingEntities(pushed), { .slide = 3, .conveyor = 3 }, .2f);
    CHECK(skip.has_value());
    if (!skip) return;
    const auto& boarded = skip->action.after;
    CHECK(boarded.movables[0].cell == cell(4, 0, 2));
    CHECK(boarded.movables[1].cell == cell(4, 0, 1));
    CHECK(plans::slidingEntities(boarded).empty());

    auto legacy = boarded;
    legacy.movables[1].sliding = MoveDirection::Right;
    const auto brake = plans::planSlides(puzzle, legacy,
        plans::slidingEntities(legacy), {}, .2f);
    CHECK(brake.has_value());
    if (brake) CHECK(brake->action.after == boarded);

    const auto ride = plans::planConveyorRides(puzzle, boarded,
        plans::waterStreamRiders(puzzle, boarded), {}, .4f);
    CHECK(ride.has_value());
    if (!ride) return;
    CHECK(ride->action.after.movables[0].cell == cell(4, 1, 2));
    CHECK(ride->action.after.movables[1].cell == cell(4, 1, 1));
}

void testLinkedRockCannotPushPadThroughCurrentDuringSkip()
{
    TEST("linkedRockCannotPushPadThroughCurrentDuringSkip");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "..WWWWW.", "WW,WWWWW", "WWWWWWWW" },
            { "C\\      ", " $      ", "        " } },
        .objectLinks = { { .cell = cell(1, 0, 1), .color = { .2f, .4f, .8f } },
            { .cell = cell(1, 1, 1), .color = { .2f, .4f, .8f } } },
    }, "linked lily pad");
    const auto initial = rules::initialState(puzzle);
    const auto shove = plans::planPlayerStep(puzzle, initial,
        MoveDirection::Right, {}, .2f);
    CHECK(shove.has_value());
    if (!shove) return;
    const auto& pushed = shove->action.after;
    CHECK(pushed.movables[1].cell == cell(2, 1, 1));
    const auto skip = plans::planSlides(puzzle, pushed,
        plans::slidingEntities(pushed), {}, .2f);
    CHECK(skip.has_value());
    if (!skip) return;
    CHECK(skip->action.after.movables[0].cell == cell(7, 0, 1));
    CHECK(skip->action.after.movables[1] == pushed.movables[1]);
}

void testWaterStreamPlansReevaluateCornersAndReserveTheirStack()
{
    TEST("waterStreamPlansReevaluateCornersAndReserveTheirStack");
    const Puzzle puzzle = makePuzzle({ { "WWWW", "W\",W", "W'`W", "WWWW" },
        { "    ", " $  ", "    ", "    " },
        { "    ", " R  ", "    ", "    " },
        { "    ", " C  ", "    ", "    " } });
    auto state = rules::initialState(puzzle);
    const auto riders = plans::conveyorRiders(puzzle, state);
    for (const auto target : { cell(2, 1, 1), cell(2, 2, 1), cell(1, 2, 1), cell(1, 1, 1) }) {
        const auto ride = plans::planConveyorRides(puzzle, state, riders, {}, 0.2f);
        CHECK(ride.has_value());
        if (!ride) return;
        CHECK(ride->legs.size() == 1);
        CHECK(ride->action.before == state);
        CHECK(ride->action.after.movables[0].cell == target);
        CHECK(ride->action.after.movables[1].cell == cell(target.x, target.y, 2));
        CHECK(ride->action.after.players[0].cell == cell(target.x, target.y, 3));
        const auto claims = plans::reservationsFor(*ride);
        ReservationTable reservations;
        reservations.admit(1, claims, 0);
        for (int z = 1; z <= 3; ++z) {
            const ActionReservations incoming { .cells = {
                Reservation { .cell = cell(target.x, target.y, z) } } };
            CHECK(reservations.conflict(incoming, 0).has_value());
        }
        CHECK(!reservations.conflict({ .cells = { Reservation { .cell = cell(0, 0, 1) } } }, 0));
        CHECK(plans::conveyorRiders(puzzle, ride->action.after) == riders);
        state = ride->action.after;
    }
}

void testRobotPatrolPlansOneBeatAndLeavesUnrelatedActorsAlone()
{
    TEST("robotPatrolPlansOneBeatAndLeavesUnrelatedActorsAlone");
    const Puzzle puzzle = makePuzzle({ { ".......", "......." }, { " }   } ", " C     " } });
    const GameState initial = rules::initialState(puzzle);
    const auto robots = plans::patrollingRobots(initial);
    CHECK(robots.size() == 2);
    CHECK(!plans::planRobotPatrols(puzzle, initial, {}, {}, 0.2f));
    CHECK(!plans::planRobotPatrols(puzzle, initial, robots, { .robot = 0 }, 0.2f));
    const auto patrol = plans::planRobotPatrols(puzzle, initial, { robots[0] }, {}, 0.2f);
    CHECK(patrol.has_value());
    if (!patrol) return;
    CHECK(patrol->legs.size() == 1);
    CHECK(patrol->action.durationSeconds == 0.2f);
    CHECK(patrol->action.after.movables[0].cell == cell(2, 0, 1));
    CHECK(patrol->action.after.movables[1] == initial.movables[1]);
    CHECK(patrol->action.after.players == initial.players);
    CHECK(!patrol->action.playerPushing);
    CHECK(!patrol->action.facingDirection);
    CHECK(plans::planRobotPatrols(puzzle, initial, { robots[0] }, {}, 0.2f) == patrol);
}

void testRoundRockPlansSkipThenRideAtQuarterSkippingSpeed()
{
    TEST("roundRockPlansSkipThenRideAtQuarterSkippingSpeed");
    const Puzzle puzzle = makePuzzle({ { "..WWWW.." }, { "C\\  $   " }, { "        " } });
    const auto initial = rules::initialState(puzzle);
    const auto push = plans::planPlayerStep(puzzle, initial, MoveDirection::Right, {}, 0.2f);
    CHECK(push.has_value());
    if (!push) return;
    CHECK(push->legs.size() == 1);
    CHECK(push->action.durationSeconds == 0.2f);
    CHECK(push->action.playerPushing);
    const auto moving = plans::slidingEntities(push->action.after);
    const auto skip = plans::planSlides(puzzle, push->action.after, moving, {}, 0.2f);
    CHECK(skip.has_value());
    if (!skip) return;
    CHECK(skip->legs.size() == 4);
    CHECK(skip->legs[0].movables[0].cell == cell(3, 0, 1));
    CHECK(skip->legs[1].movables[0].cell == cell(4, 0, 2));
    CHECK(skip->action.after.movables[0].cell == cell(5, 0, 2));
    CHECK(skip->action.after.movables[1].cell == cell(5, 0, 1));
    CHECK(!plans::anySlideMomentum(skip->action.after));
    CHECK(skip->action.after.players == push->action.after.players);
    CHECK(std::abs(skip->action.durationSeconds - 1.0f) < 0.0001f);
    const auto durations = plans::legDurations(&puzzle, skip->action.before,
        skip->legs, skip->action.durationSeconds);
    CHECK(durations.size() == 4);
    CHECK(std::abs(durations[0] - 0.1f) < 0.0001f);
    CHECK(std::abs(durations[1] - 0.1f) < 0.0001f);
    CHECK(std::abs(durations[2] - 0.4f) < 0.0001f);
    CHECK(std::abs(durations[3] - 0.4f) < 0.0001f);
    CHECK(skip->legs[2].movables[1].cell == skip->legs[3].movables[1].cell);
    CHECK(skip->legs[2].movables[1].sliding.has_value());
    CHECK(!skip->legs[3].movables[1].sliding);
    CHECK(skip == plans::planSlides(puzzle, push->action.after, moving, {}, 0.2f));
    const auto claims = plans::reservationsFor(*skip);
    for (int x : { 4, 5 }) {
        for (int z : { 1, 2 }) {
            CHECK(std::ranges::any_of(claims.cells, [&](const Reservation& claim) {
                return claim.cell == cell(x, 0, z);
            }));
        }
    }
}

void testRoundRockWakeJoinsPlanClosureAndReservations()
{
    TEST("roundRockWakeJoinsPlanClosureAndReservations");
    const Puzzle puzzle = makePuzzle({
        { ".......", "WWWWWWW", "WWWWWWW", "..WWWW.", "WWWWWWW", "WWWWWWW", "......." },
        { "       ", "       ", "   $   ", "C\\     ", "   $   ", "       ", "       " },
    });
    const auto initial = rules::initialState(puzzle);
    const auto push = plans::planPlayerStep(puzzle, initial, MoveDirection::Right, {}, 0.2f);
    CHECK(push.has_value());
    if (!push) return;
    const auto skip = plans::planSlides(puzzle, push->action.after,
        plans::slidingEntities(push->action.after), {}, 0.2f);
    CHECK(skip.has_value());
    if (!skip) return;
    CHECK(!plans::anySlideMomentum(skip->action.after));
    const auto& state = skip->action.after;
    CHECK(state.movables[0].cell == cell(3, 1, 1));
    CHECK(state.movables[2].cell == cell(3, 5, 1));
    CHECK(state.movables[1].cell == cell(6, 3, 1));
    const auto durations = plans::legDurations(&puzzle, skip->action.before,
        skip->legs, skip->action.durationSeconds);
    const GameState* previous = &skip->action.before;
    bool sawPadMovement = false;
    for (std::size_t leg = 0; leg < skip->legs.size(); ++leg) {
        for (std::size_t index : { std::size_t(0), std::size_t(2) }) {
            if (rules::lilyPadDrivenByRock(puzzle, *previous, skip->legs[leg], index)) {
                CHECK(std::abs(durations[leg] - .4f) < .0001f);
                sawPadMovement = sawPadMovement ||
                    previous->movables[index].cell != skip->legs[leg].movables[index].cell;
            }
        }
        previous = &skip->legs[leg];
    }
    CHECK(sawPadMovement);
    const auto claims = plans::reservationsFor(*skip);
    for (const auto endpoint : { cell(3, 1, 1), cell(3, 5, 1), cell(6, 3, 1) }) {
        CHECK(std::ranges::any_of(claims.cells, [&](const Reservation& claim) {
            return claim.cell == endpoint && !claim.lastStep;
        }));
    }
}

void testCoastingPadWithoutRockUsesSlowerClockAndStopsInWater()
{
    TEST("coastingPadWithoutRockUsesSlowerClockAndStopsInWater");
    for (bool withHeroRider : { false, true }) {
        const Puzzle puzzle = makePuzzle({
            { "WWWWW..", "......." }, { " $     ", "C      " },
            { withHeroRider ? " C     " : "       ", "       " },
        });
        auto state = rules::initialState(puzzle);
        state.movables[0].sliding = MoveDirection::Right;
        const auto coast = plans::planSlides(puzzle, state,
            plans::slidingEntities(state), {}, .2f);
        CHECK(coast.has_value());
        if (!coast) continue;
        CHECK(coast->legs.size() == 4);
        CHECK(coast->action.after.movables[0].cell == cell(4, 0, 1));
        CHECK(!coast->action.after.movables[0].sliding);
        CHECK(std::abs(coast->action.durationSeconds - 1.6f) < .0001f);
        const auto durations = plans::legDurations(&puzzle, state,
            coast->legs, coast->action.durationSeconds);
        for (float duration : durations) CHECK(std::abs(duration - .4f) < .0001f);
        CHECK(coast->legs[2].movables[0].cell == coast->legs[3].movables[0].cell);
        CHECK(coast->legs[2].movables[0].sliding.has_value());
        if (withHeroRider) {
            CHECK(std::ranges::any_of(coast->action.after.players, [](const auto& player) {
                return player.cell == cell(4, 0, 2) && !player.dead;
            }));
        }
    }
    // Direct hero pushes retain the ordinary one-step clock.
    const Puzzle pushPuzzle = makePuzzle({ { "..WWW" }, { "C$   " }, { " C   " } });
    const auto initial = rules::initialState(pushPuzzle);
    const auto push = plans::planPlayerStep(pushPuzzle, initial,
        MoveDirection::Right, {}, .2f, initial.players[0].controller);
    CHECK(push.has_value());
    if (push) {
        CHECK(push->action.durationSeconds == .2f);
        CHECK(push->action.after.movables[0].cell == cell(2, 0, 1));
        CHECK(!push->action.after.movables[0].sliding);
    }
    // A Knight's regular-rock chain shove also uses the slower pad clock,
    // including when the pad travels just one cell without coasting momentum.
    const Puzzle chainPuzzle = makePuzzle({ { "..WW.." }, { "KR$   " } });
    const auto chainInitial = rules::initialState(chainPuzzle);
    const auto chainPush = plans::planPlayerStep(chainPuzzle, chainInitial,
        MoveDirection::Right, {}, .2f, chainInitial.players[0].controller);
    CHECK(chainPush.has_value());
    if (chainPush) {
        CHECK(std::abs(chainPush->action.durationSeconds - .4f) < .0001f);
        CHECK(chainPush->action.after.movables[1].cell == cell(3, 0, 1));
        CHECK(!chainPush->action.after.movables[1].sliding);
        CHECK(rules::lilyPadDrivenByRock(chainPuzzle, chainInitial,
            chainPush->action.after, 1));
    }
}

int main()
{
    testRedUnlockPlansAnInPlaceActionBeforeWalkingThroughTheGate();
    testYellowBreakPlanDoesNotReportAPush();
    testBluePoweredPushUsesPushMetadataForANonPushingHero();
    testPinkEndpointPlanReservesOnlyTheTeleportEndpoints();
    testLightOnAPushedUnitPlansTheSameInPlaceActions();
    testOccupiedPinkEndpointDoesNotProduceAPushPlan();
    testPinkTeleportDoesNotBorrowBardMovementAsPushOrPullEffort();
    testLongStepPushUsesOnlyItsEndpoints();
    testLinkedRockCannotPushPadThroughCurrentDuringSkip();
    testRoundRockBoardsPadWithoutOverridingItsCurrent();
    testPushedPadStopsAtStreamBeforeCurrentRide();
    testRoundRockPlansSkipThenRideAtQuarterSkippingSpeed();
    testCoastingPadWithoutRockUsesSlowerClockAndStopsInWater();
    testRoundRockWakeJoinsPlanClosureAndReservations();
    testWaterStreamPlansCarryPlatformsAndReserveTheirRiders();
    testWaterStreamRidersExcludeBeltsAboveStreams();
    testWaterStreamPlansReevaluateCornersAndReserveTheirStack();
    testRobotPatrolPlansOneBeatAndLeavesUnrelatedActorsAlone();
    testChainPlanningStopsAtTheCap();
    testBeltRidersFollowEachOtherDownOneBelt();
    testOutcomeSurvivesAnyChangeOutsideItsClaims();
    testPlayerStepPlansAPush();
    testRockPushPlansAndReservesTheWholeStack();
    testPlayerStepWithoutMovementHasNoPlan();
    testPlanningIsPureAndRepeatable();
    testWalkingWithoutPushing();
    testKnightEnemyPushUsesThePushPresentation();
    testThiefPullIsPlannedAsPulling();
    testWitchSwapDoesNotUseThePushPresentation();
    testRestartPlan();
    testInvertedSwapsEndpointsAndCounts();
    testPlayerMovementHelpers();
    testSlideResolvesAsOneAction();
    testSlideOutcomeIgnoresLaterInterference();
    testChainStopsAtConveyors();
    testSlideMomentumDetection();
    testPlayerStepIsOneStepAndLeavesTheSlideBehind();
    testSlidePlanSettlesTheDestination();
    testSlidePlanLeavesUnrelatedMomentumAlone();
    testPlayerStepLeavesAmbientRidersAlone();
    testConveyorRideIsOneStepPerAction();
    testScopedPlannersRefuseEntitiesWithNothingToDo();

    if (failures == 0) {
        std::cout << "ActionPlanTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "ActionPlanTests: "
              << failures << " of " << checks << " checks failed\n";
    return 1;
}
