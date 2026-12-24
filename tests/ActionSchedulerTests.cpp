// Headless tests for concurrent action execution.
//
// The scheduler exists to let the player keep moving while a pushed block is
// still travelling. These tests cover the two halves of that bargain: actions
// that cannot disturb each other run together, and ones that could are refused;
// and whatever runs concurrently commits without treading on anything else.

#include "TestHarness.hpp"

#include "engine/ActionScheduler.hpp"

#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace sokoban;

[[nodiscard]] GridPosition3 cell(int x, int y, int z = 1)
{
    return { x, y, z };
}

[[nodiscard]] bool started(
    const std::variant<ActionScheduler::Started, ActionScheduler::Rejection>& r)
{
    return std::holds_alternative<ActionScheduler::Started>(r);
}

// A state with two entities far apart, so plans over them are independent.
[[nodiscard]] GameState twoRocks()
{
    GameState state;
    state.players.push_back({ .id = 1, .cell = cell(0, 0) });
    state.movables.push_back({
        .id = 2, .type = TileType::Rock, .cell = cell(5, 0) });
    state.movables.push_back({
        .id = 3, .type = TileType::Rock, .cell = cell(5, 9) });
    return state;
}

// Moves one movable to a new cell over `duration`, claiming only those cells.
[[nodiscard]] std::pair<ActionPlan, ActionReservations> movePlan(
    const GameState& before,
    std::size_t movableIndex,
    GridPosition3 to,
    float duration)
{
    ActionPlan plan;
    plan.before = before;
    plan.after = before;
    plan.after.movables[movableIndex].cell = to;
    plan.durationSeconds = duration;

    ActionReservations claims;
    claims.cells.push_back({
        .cell = before.movables[movableIndex].cell,
        .firstStep = 0,
        .lastStep = 0,
    });
    claims.cells.push_back({
        .cell = to, .firstStep = 0, .lastStep = std::nullopt });
    return { plan, claims };
}

void testIndependentActionsRunTogether()
{
    TEST("independentActionsRunTogether");
    ActionScheduler scheduler;
    scheduler.reset(twoRocks(), 0.1f);

    const auto [first, firstClaims] =
        movePlan(scheduler.state(), 0, cell(6, 0), 0.5f);
    const auto [second, secondClaims] =
        movePlan(scheduler.state(), 1, cell(6, 9), 0.2f);

    CHECK(!firstClaims.pressurePlateActivityChanged);
    CHECK(!secondClaims.pressurePlateActivityChanged);
    CHECK(started(scheduler.tryStart({ .plan = first, .reservations = firstClaims })));
    // Nowhere near the first, so it starts while that one is still running.
    CHECK(started(scheduler.tryStart({ .plan = second, .reservations = secondClaims })));
    CHECK(scheduler.inFlight().size() == 2);
    CHECK(!scheduler.idle());

    // The shorter one finishes first and commits alone.
    std::vector<ActionScheduler::InFlight> done = scheduler.advance(0.25f);
    CHECK(done.size() == 1);
    CHECK(scheduler.state().movables[1].cell == cell(6, 9));
    CHECK(scheduler.state().movables[0].cell == cell(5, 0));
    CHECK(scheduler.inFlight().size() == 1);

    done = scheduler.advance(0.3f);
    CHECK(done.size() == 1);
    CHECK(scheduler.state().movables[0].cell == cell(6, 0));
    // Both landed: neither commit erased the other.
    CHECK(scheduler.state().movables[1].cell == cell(6, 9));
    CHECK(scheduler.idle());
}

void testButtonPulseLifetimeCannotOverlapOtherWorldSteps()
{
    TEST("buttonPulseLifetimeCannotOverlapOtherWorldSteps");
    ActionScheduler scheduler;
    const GameState before = twoRocks();
    scheduler.reset(before, 0.1f);
    ActionPlan pulse { .before = before, .after = before, .durationSeconds = 0.1f };
    pulse.after.activeButtons = { cell(0, 0) };
    const auto [move, claims] = movePlan(before, 0, cell(6, 0), 0.5f);
    CHECK(started(scheduler.tryStart({ .plan = move, .reservations = claims })));
    CHECK(!started(scheduler.tryStart({ .plan = pulse })));
    (void)scheduler.advance(0.5f);
    CHECK(started(scheduler.tryStart({ .plan = pulse })));
    CHECK(!started(scheduler.tryStart({ .plan = move, .reservations = claims })));
    (void)scheduler.advance(0.1f);
    CHECK(scheduler.state().activeButtons == pulse.after.activeButtons);
    const GameState pressed = scheduler.state();
    auto [first, firstClaims] = movePlan(pressed, 0, cell(7, 0), 0.5f);
    first.after.activeButtons.clear();
    auto [second, secondClaims] = movePlan(pressed, 1, cell(6, 9), 0.2f);
    second.after.activeButtons.clear();
    CHECK(started(scheduler.tryStart({ .plan = first, .reservations = firstClaims })));
    CHECK(!started(scheduler.tryStart({ .plan = second, .reservations = secondClaims })));
    (void)scheduler.advance(0.5f);
    CHECK(scheduler.state().activeButtons.empty());
}

void testLeverTransitionsSerializeButSteadySignalsAllowConcurrentMovement()
{
    TEST("leverTransitionsSerializeButSteadySignalsAllowConcurrentMovement");
    ActionScheduler scheduler;
    const GameState before = twoRocks();
    scheduler.reset(before, 0.1f);
    ActionPlan toggle { .before = before, .after = before, .durationSeconds = 0.1f };
    toggle.after.activeLevers = { cell(0, 0) };
    const auto [move, claims] = movePlan(before, 0, cell(6, 0), 0.5f);
    CHECK(started(scheduler.tryStart({ .plan = move, .reservations = claims })));
    CHECK(!started(scheduler.tryStart({ .plan = toggle })));
    (void)scheduler.advance(0.5f);
    CHECK(started(scheduler.tryStart({ .plan = toggle })));
    CHECK(!started(scheduler.tryStart({ .plan = move, .reservations = claims })));
    (void)scheduler.advance(0.1f);
    CHECK(scheduler.state().activeLevers == toggle.after.activeLevers);
    const GameState on = scheduler.state();
    const auto [first, firstClaims] = movePlan(on, 0, cell(7, 0), 0.5f);
    const auto [second, secondClaims] = movePlan(on, 1, cell(6, 9), 0.2f);
    CHECK(started(scheduler.tryStart({ .plan = first, .reservations = firstClaims })));
    CHECK(started(scheduler.tryStart({ .plan = second, .reservations = secondClaims })));
    (void)scheduler.advance(0.5f);
    CHECK(scheduler.state().activeLevers == toggle.after.activeLevers);
}

void testFloorCollapseExcludesStalePlans()
{
    TEST("floorCollapseExcludesStalePlans");
    const auto before = twoRocks();
    ActionPlan leave { .before = before, .after = before, .durationSeconds = 0.1f };
    leave.after.players[0].cell = cell(1, 0);
    leave.after.crumbledFloors.push_back(cell(0, 0, 0));
    const auto [move, claims] = movePlan(before, 0, cell(6, 0), 0.5f);
    ActionScheduler scheduler;
    scheduler.reset(before, 0.1f);
    CHECK(started(scheduler.tryStart({ .plan = move, .reservations = claims })));
    CHECK(!started(scheduler.tryStart({ .plan = leave })));
    scheduler.reset(before, 0.1f);
    CHECK(started(scheduler.tryStart({ .plan = leave })));
    CHECK(!started(scheduler.tryStart({ .plan = move, .reservations = claims })));
    (void)scheduler.advance(0.1f);
    CHECK(scheduler.state() == leave.after);
}

void testPressurePlateTransitionsSerializeBothAdmissionOrders()
{
    TEST("pressurePlateTransitionsSerializeBothAdmissionOrders");
    for (bool transitionFirst : { false, true }) {
        ActionScheduler scheduler;
        scheduler.reset(twoRocks(), 0.1f);
        auto [first, firstClaims] =
            movePlan(scheduler.state(), 0, cell(6, 0), 0.2f);
        auto [second, secondClaims] =
            movePlan(scheduler.state(), 1, cell(6, 9), 0.2f);
        firstClaims.pressurePlateActivityChanged = transitionFirst;
        secondClaims.pressurePlateActivityChanged = !transitionFirst;

        CHECK(started(scheduler.tryStart({ .plan = first, .reservations = firstClaims })));
        const auto refused = scheduler.tryStart({ .plan = second, .reservations = secondClaims });
        CHECK(!started(refused));
        if (const auto* rejection =
                std::get_if<ActionScheduler::Rejection>(&refused)) {
            CHECK(rejection->blockedBy == scheduler.inFlight().front().id);
        }
        CHECK(scheduler.inFlight().size() == 1);
        CHECK(scheduler.admissionStats().refusedByReservation == 1);
        CHECK(scheduler.admissionStats().refusedByOwnership == 0);

        (void)scheduler.advance(0.2f);
        CHECK(scheduler.idle());
        auto [retry, retryClaims] =
            movePlan(scheduler.state(), 1, cell(6, 9), 0.2f);
        retryClaims.pressurePlateActivityChanged = !transitionFirst;
        CHECK(started(scheduler.tryStart({ .plan = retry, .reservations = retryClaims })));
        (void)scheduler.advance(0.2f);
        CHECK(scheduler.state().movables[0].cell == cell(6, 0));
        CHECK(scheduler.state().movables[1].cell == cell(6, 9));
    }
}

void testPressurePlateTransitionExemptsItsOwnCausalGroup()
{
    TEST("pressurePlateTransitionExemptsItsOwnCausalGroup");
    ActionScheduler scheduler;
    scheduler.reset(twoRocks(), 0.1f);
    auto [first, firstClaims] =
        movePlan(scheduler.state(), 0, cell(6, 0), 0.2f);
    auto [second, secondClaims] =
        movePlan(scheduler.state(), 1, cell(6, 9), 0.2f);
    firstClaims.pressurePlateActivityChanged = true;
    CHECK(started(scheduler.tryStart({ .plan = first, .reservations = firstClaims }, 17)));
    CHECK(started(scheduler.tryStart({ .plan = second, .reservations = secondClaims }, 17)));
    CHECK(scheduler.inFlight().size() == 2);

    ActionPlan unrelated {
        .before = scheduler.state(),
        .after = scheduler.state(),
        .durationSeconds = 0.1f,
    };
    CHECK(!started(scheduler.tryStart({ .plan = unrelated }, 18)));
    (void)scheduler.advance(0.2f);
    CHECK(scheduler.idle());
    CHECK(started(scheduler.tryStart({ .plan = unrelated }, 18)));

    scheduler.reset(twoRocks(), 0.1f);
    CHECK(!scheduler.tryStartAll({
        { .plan = first, .reservations = firstClaims },
        { .plan = second, .reservations = secondClaims },
    }, 17));
    CHECK(scheduler.inFlight().size() == 2);
    (void)scheduler.advance(0.2f);
    CHECK(scheduler.state().movables[0].cell == cell(6, 0));
    CHECK(scheduler.state().movables[1].cell == cell(6, 9));
}

void testPressurePlateTransitionRejectsAnEntireBatch()
{
    TEST("pressurePlateTransitionRejectsAnEntireBatch");
    ActionScheduler scheduler;
    scheduler.reset(twoRocks(), 0.1f);
    const auto [running, runningClaims] =
        movePlan(scheduler.state(), 0, cell(6, 0), 0.2f);
    const auto [independent, independentClaims] =
        movePlan(scheduler.state(), 1, cell(6, 9), 0.2f);
    CHECK(started(scheduler.tryStart({ .plan = running, .reservations = runningClaims })));
    ActionPlan transition {
        .before = scheduler.state(),
        .after = scheduler.state(),
        .durationSeconds = 0.2f,
    };
    ActionReservations transitionClaims;
    transitionClaims.pressurePlateActivityChanged = true;
    CHECK(scheduler.tryStartAll({
        { .plan = independent, .reservations = independentClaims },
        { .plan = transition, .reservations = transitionClaims },
    }, 19).has_value());
    CHECK(scheduler.inFlight().size() == 1);
    CHECK(scheduler.admissionStats().admitted == 1);

    // The acceptable prefix was not admitted and left no claims or IDs behind.
    const auto admitted = scheduler.tryStart({ .plan = independent, .reservations = independentClaims });
    CHECK(started(admitted));
    if (const auto* action = std::get_if<ActionScheduler::Started>(&admitted)) {
        CHECK(action->id == 2);
    }
    CHECK(scheduler.inFlight().size() == 2);
    (void)scheduler.advance(0.2f);
    CHECK(scheduler.state().movables[0].cell == cell(6, 0));
    CHECK(scheduler.state().movables[1].cell == cell(6, 9));
}

void testConflictingActionIsRefused()
{
    TEST("conflictingActionIsRefused");
    ActionScheduler scheduler;
    scheduler.reset(twoRocks(), 0.1f);

    const auto [first, firstClaims] =
        movePlan(scheduler.state(), 0, cell(6, 0), 0.5f);
    CHECK(started(scheduler.tryStart({ .plan = first, .reservations = firstClaims })));

    // Wants the cell the first action is about to come to rest on.
    ActionPlan intruder;
    intruder.before = scheduler.state();
    intruder.after = intruder.before;
    intruder.after.players[0].cell = cell(6, 0);
    intruder.durationSeconds = 0.1f;
    ActionReservations intruderClaims;
    intruderClaims.cells.push_back({
        .cell = cell(6, 0), .firstStep = 0, .lastStep = std::nullopt });

    const auto result = scheduler.tryStart({ .plan = intruder, .reservations = intruderClaims });
    CHECK(!started(result));
    if (const auto* rejection =
            std::get_if<ActionScheduler::Rejection>(&result)) {
        CHECK(rejection->cell == cell(6, 0));
        // Points at what is holding it, which is what a rejection would need
        // in order to explain itself.
        CHECK(rejection->blockedBy != 0);
    }
    CHECK(scheduler.inFlight().size() == 1);

    // Once the holder finishes, the cell frees up.
    static_cast<void>(scheduler.advance(0.6f));
    CHECK(scheduler.idle());
    // Re-planned against the new state, since the rock now sits there; this
    // stands in for the session re-planning a queued command.
    ActionReservations elsewhere;
    elsewhere.cells.push_back({
        .cell = cell(7, 0), .firstStep = 0, .lastStep = std::nullopt });
    CHECK(started(scheduler.tryStart({ .plan = intruder, .reservations = elsewhere })));
}

void testCommitsAreDeltasNotWholeStates()
{
    TEST("commitsAreDeltasNotWholeStates");
    // Both plans captured `before` at the same moment, so each one's `after`
    // still shows the other entity where it started. Assigning either wholesale
    // would revert the other; committing deltas does not.
    ActionScheduler scheduler;
    scheduler.reset(twoRocks(), 0.1f);

    const auto [first, firstClaims] =
        movePlan(scheduler.state(), 0, cell(6, 0), 0.1f);
    const auto [second, secondClaims] =
        movePlan(scheduler.state(), 1, cell(6, 9), 0.1f);
    CHECK(first.after.movables[1].cell == cell(5, 9));   // stale by design
    CHECK(second.after.movables[0].cell == cell(5, 0));

    CHECK(started(scheduler.tryStart({ .plan = first, .reservations = firstClaims })));
    CHECK(started(scheduler.tryStart({ .plan = second, .reservations = secondClaims })));

    const std::vector<ActionScheduler::InFlight> done = scheduler.advance(0.15f);
    CHECK(done.size() == 2);
    CHECK(scheduler.state().movables[0].cell == cell(6, 0));
    CHECK(scheduler.state().movables[1].cell == cell(6, 9));
}

void testCompletionOrderIsDeterministic()
{
    TEST("completionOrderIsDeterministic");
    // Two actions ending in the same tick must commit in a reproducible order,
    // or a bug involving both would not reproduce.
    const auto run = [] {
        ActionScheduler scheduler;
        scheduler.reset(twoRocks(), 0.1f);
        const auto [a, aClaims] =
            movePlan(scheduler.state(), 0, cell(6, 0), 0.2f);
        const auto [b, bClaims] =
            movePlan(scheduler.state(), 1, cell(6, 9), 0.1f);
        static_cast<void>(scheduler.tryStart({ .plan = a, .reservations = aClaims }));
        static_cast<void>(scheduler.tryStart({ .plan = b, .reservations = bClaims }));
        return scheduler.advance(0.5f);
    };
    const std::vector<ActionScheduler::InFlight> first = run();
    CHECK(first.size() == 2);
    CHECK(run() == first);
    // The one that ran out earliest commits first: b (0.1s) before a (0.2s).
    if (first.size() == 2) {
        CHECK(first[0].id == 2);
        CHECK(first[1].id == 1);
    }
}

void testSharedClockPlacesClaims()
{
    TEST("sharedClockPlacesClaims");
    ActionScheduler scheduler;
    scheduler.reset(twoRocks(), 0.1f);
    CHECK(scheduler.currentStep() == 0);

    // A long-running action claims a cell only from its fourth step onward.
    // Hand-built: `reservationsFor` no longer produces a claim that starts after
    // the action does, but the table's job of placing relative steps on the
    // shared clock is what is under test here, not the claim shape.
    ActionPlan slow;
    slow.before = scheduler.state();
    slow.after = slow.before;
    slow.after.movables[0].cell = cell(9, 0);
    slow.durationSeconds = 1.0f;
    ActionReservations late;
    late.cells.push_back({
        .cell = cell(9, 0), .firstStep = 4, .lastStep = std::nullopt });
    CHECK(started(scheduler.tryStart({ .plan = slow, .reservations = late })));

    // Probed with a plan that moves nothing, so that only the claims are under
    // test. Reusing `slow` here would now be refused before the table is ever
    // consulted - it moves a rock `slow` is already moving, and an entity in
    // flight is spoken for.
    ActionPlan probe;
    probe.before = scheduler.state();
    probe.after = probe.before;
    probe.durationSeconds = 1.0f;

    // Something wanting that cell right now is fine - the block is nowhere
    // near it yet and will be gone from where it is.
    ActionReservations nowAndGone;
    nowAndGone.cells.push_back({
        .cell = cell(9, 0), .firstStep = 0, .lastStep = 1 });
    CHECK(started(scheduler.tryStart({ .plan = probe, .reservations = nowAndGone })));

    // But three steps in, the same claim lands on top of it.
    static_cast<void>(scheduler.advance(0.3f));
    CHECK(scheduler.currentStep() == 3);
    CHECK(!started(scheduler.tryStart({ .plan = probe, .reservations = nowAndGone })));
}

void testProgressStateAdvancesAtLegBoundaries()
{
    TEST("progressStateAdvancesAtLegBoundaries");
    ActionScheduler scheduler;
    scheduler.reset(twoRocks(), 0.1f);

    ActionPlan slide;
    slide.before = scheduler.state();
    slide.after = slide.before;
    slide.after.movables[0].cell = cell(8, 0);
    slide.durationSeconds = 0.3f;

    std::vector<GameState> legs;
    for (int x = 6; x <= 8; ++x) {
        GameState leg = legs.empty() ? slide.before : legs.back();
        leg.movables[0].cell = cell(x, 0);
        legs.push_back(std::move(leg));
    }

    CHECK(started(scheduler.tryStart({ .plan = slide, .legs = legs })));
    CHECK(scheduler.stateAtCurrentProgress().movables[0].cell == cell(5, 0));

    scheduler.advanceClock(0.09f);
    CHECK(scheduler.stateAtCurrentProgress().movables[0].cell == cell(5, 0));
    scheduler.advanceClock(0.01f);
    CHECK(scheduler.stateAtCurrentProgress().movables[0].cell == cell(6, 0));
    // The authoritative state still waits for the whole action to commit.
    CHECK(scheduler.state().movables[0].cell == cell(5, 0));

    scheduler.advanceClock(0.1f);
    CHECK(scheduler.stateAtCurrentProgress().movables[0].cell == cell(7, 0));
    scheduler.advanceClock(0.1f);
    CHECK(scheduler.stateAtCurrentProgress().movables[0].cell == cell(8, 0));
}

void testResetClearsEverything()
{
    TEST("resetClearsEverything");
    ActionScheduler scheduler;
    scheduler.reset(twoRocks(), 0.1f);
    const auto [plan, claims] =
        movePlan(scheduler.state(), 0, cell(6, 0), 0.5f);
    CHECK(started(scheduler.tryStart({ .plan = plan, .reservations = claims })));
    static_cast<void>(scheduler.advance(0.2f));
    CHECK(!scheduler.idle());

    scheduler.reset(twoRocks(), 0.1f);
    CHECK(scheduler.idle());
    CHECK(scheduler.currentStep() == 0);
    CHECK(scheduler.state().movables[0].cell == cell(5, 0));
    // The old action's claims went with it.
    CHECK(started(scheduler.tryStart({ .plan = plan, .reservations = claims })));
}

void testVariableLegDurationsDriveProgressAndCues()
{
    TEST("variableLegDurationsDriveProgressAndCues");
    const GameState initial = twoRocks();
    ActionPlan slide { .before = initial, .after = initial,
        .durationSeconds = .625f };
    std::vector<GameState> legs;
    for (int x = 6; x <= 8; ++x) {
        GameState leg = legs.empty() ? initial : legs.back();
        leg.movables[0].cell = cell(x, 0);
        legs.push_back(leg);
    }
    slide.after = legs.back();
    ActionScheduler scheduler;
    scheduler.reset(initial, .25f);
    CHECK(!scheduler.tryStartAll({ {
        .plan = slide,
        .legs = legs,
        .legDurationsSeconds = { .125f, .25f, .25f },
        .deferral = { .steps = 1, .seconds = .25f },
    } }, 17));
    const auto& action = scheduler.inFlight().front();
    CHECK(action.legBoundarySeconds(0) == 0.0f);
    CHECK(action.legBoundarySeconds(1) == .125f);
    CHECK(action.legBoundarySeconds(2) == .375f);
    CHECK(action.legBoundarySeconds(3) == .625f);
    scheduler.advanceClock(.25f);
    CHECK(action.stateAtCurrentProgress() == initial);
    scheduler.advanceClock(.125f);
    CHECK(action.stateAtCurrentProgress() == legs[0]);
    scheduler.advanceClock(.125f);
    CHECK(action.stateAtCurrentProgress() == legs[0]);
    scheduler.advanceClock(.125f);
    CHECK(action.stateAtCurrentProgress() == legs[1]);
    // A longer reaction animation does not stretch mechanical boundaries.
    scheduler.find(action.id)->plan.durationSeconds = 1.0f;
    scheduler.advanceClock(.25f);
    CHECK(action.stateAtCurrentProgress() == legs[2]);
    CHECK(!scheduler.idle());
}

void testZeroDurationActionCompletesImmediately()
{
    TEST("zeroDurationActionCompletesImmediately");
    // Mirror activation is instant until its presentation timeline is
    // installed, so a zero-length action has to commit rather than hang.
    ActionScheduler scheduler;
    scheduler.reset(twoRocks(), 0.1f);
    const auto [plan, claims] =
        movePlan(scheduler.state(), 0, cell(6, 0), 0.0f);
    CHECK(started(scheduler.tryStart({ .plan = plan, .reservations = claims })));
    const std::vector<ActionScheduler::InFlight> done = scheduler.advance(0.0f);
    CHECK(done.size() == 1);
    CHECK(scheduler.idle());
    CHECK(scheduler.state().movables[0].cell == cell(6, 0));
}

} // namespace

int main()
{
    testPressurePlateTransitionsSerializeBothAdmissionOrders();
    testFloorCollapseExcludesStalePlans();
    testPressurePlateTransitionExemptsItsOwnCausalGroup();
    testPressurePlateTransitionRejectsAnEntireBatch();
    testLeverTransitionsSerializeButSteadySignalsAllowConcurrentMovement();
    testButtonPulseLifetimeCannotOverlapOtherWorldSteps();
    testIndependentActionsRunTogether();
    testConflictingActionIsRefused();
    testCommitsAreDeltasNotWholeStates();
    testCompletionOrderIsDeterministic();
    testSharedClockPlacesClaims();
    testProgressStateAdvancesAtLegBoundaries();
    testVariableLegDurationsDriveProgressAndCues();
    testResetClearsEverything();
    testZeroDurationActionCompletesImmediately();

    if (failures == 0) {
        std::cout << "ActionSchedulerTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "ActionSchedulerTests: "
              << failures << " of " << checks << " checks failed\n";
    return 1;
}
