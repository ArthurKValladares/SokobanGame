#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/BoardSketch.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/RockScratchConfig.hpp"
#include "engine/TileTypes.hpp"
#include "engine/Time.hpp"
#include "engine/render/WaterGeometry.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {

using namespace sokoban;

bool onlySound(const GameplayLoop::UpdateResult& result, GameplaySound sound)
{
    return result.sounds.size() == 1 && result.sounds.front().sound == sound;
}

Puzzle makePuzzle(const std::vector<std::vector<std::string>>& layers)
{
    std::vector<std::string> lines;
    for (std::size_t layer = 0; layer < layers.size(); ++layer) {
        lines.push_back("@layer " + std::to_string(layer));
        lines.insert(lines.end(), layers[layer].begin(), layers[layer].end());
        lines.emplace_back();
    }
    return Puzzle::loadFromLines(lines, "gameplay loop test");
}

void testEngineerGemInputIsSeparateFromActivate()
{
    TEST("engineerGemInputIsSeparateFromActivate");
    const Puzzle puzzle = Puzzle::loadFromLines({
        "@character engineer", "@gem {\"cell\":[1,0,1]}",
        "@gemreceiver {\"cell\":[2,0,1]}",
        "@layer 0", "....", "@layer 1", "CRP ",
    }, "engineer input loop");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto update = [&](GameplayLoop::InputFrame input) {
        return GameplayLoop::update(puzzle, session, presentation, input, 0.5f, true);
    };
    (void)update({ .right = { .pressed = true } });
    const auto onGem = session.state();
    (void)update({ .interactPressed = true });
    CHECK(session.state() == onGem);
    (void)update({ .handleGemPressed = true });
    CHECK(session.state().players[0].carriedGems.size() == 1);
    CHECK(session.state().movables[0].dead);
    (void)update({ .right = { .pressed = true } });
    (void)update({ .interactPressed = true });
    CHECK(!rules::beamsPowered(puzzle, session.state()));
    (void)update({ .handleGemPressed = true });
    CHECK(session.state().players[0].carriedGems.empty());
    CHECK(rules::beamsPowered(puzzle, session.state()));
}

void testHeldPinkTeleportRejectsOnlyAfterTheSuccessfulJumpCommits()
{
    TEST("heldPinkTeleportRejectsOnlyAfterTheSuccessfulJumpCommits");
    std::vector<std::vector<std::string>> layers {
        { ".......", "......." }, { "       ", " C    R" },
    };
    layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
    const Puzzle puzzle = loadWithBeamPower({ .layers = layers }, "pink held teleport feedback");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.2f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    std::size_t rejected = 0;
    bool sawActiveTeleport = false;
    for (int frame = 0; frame < 50; ++frame) {
        const auto update = GameplayLoop::update(puzzle, session, presentation,
            { .right = { .pressed = frame == 0, .down = true } }, 1.0f / 60.0f, false);
        sawActiveTeleport |= session.moving() && !presentation.players()[0].motion.moving;
        for (const auto& cue : update.feedback) {
            if (cue.kind != GameplayFeedback::TeleportBlocked) continue;
            ++rejected;
            CHECK(!session.moving());
            CHECK(session.state().players[0].cell == GridPosition3({ 5, 1, 1 }));
            CHECK(cue.entity == presentation.players()[0].motion.target);
            checkNear(cue.position.x, 5.5f, "held pink rejection endpoint x");
            checkNear(cue.position.y, 1.5f, "held pink rejection endpoint y");
        }
    }
    CHECK(sawActiveTeleport);
    CHECK(rejected == 1);
    CHECK(session.playerMoveCount() == 1);
    CHECK(session.state().players[0].cell == GridPosition3({ 5, 1, 1 }));
}

void testRobotCarriesHeroWithSmoothMotionAndFrameCatchUp()
{
    TEST("robotCarriesHeroWithSmoothMotionAndFrameCatchUp");
    const Puzzle puzzle = makePuzzle({ { "......" }, { " }    " }, { " C    " } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.2f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.1f, true);
    CHECK(session.state().movables[0].cell == GridPosition3({ 1, 0, 1 }));
    CHECK(presentation.movables()[0].renderPosition.x > 1.0f);
    CHECK(presentation.movables()[0].renderPosition.x < 2.0f);
    CHECK(std::abs(presentation.movables()[0].robotDriveTimeSeconds - 0.20f) < 0.0001f);
    CHECK(std::abs(presentation.players()[0].motion.renderPosition.x -
        presentation.movables()[0].renderPosition.x) < 0.0001f);
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 1.5f, true);
    CHECK(session.state().movables[0].cell == GridPosition3({ 3, 0, 1 }));
    CHECK(session.state().players[0].cell == GridPosition3({ 3, 0, 2 }));
    CHECK(session.playerMoveCount() == 0);
    CHECK(std::abs(presentation.movables()[0].robotDriveTimeSeconds - 2.0f) < 0.0001f);
    CHECK(presentation.movables()[0].robotDriveSamples.size() <= 1);
}

void testRobotHalfSpeedAndFreeDwellFollowSimulationTime()
{
    TEST("robotHalfSpeedAndFreeDwellFollowSimulationTime");
    const Puzzle puzzle = makePuzzle({ { "........" }, { "C}      " } });
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.25f, true);
    CHECK(std::abs(presentation.movables()[0].renderPosition.x - 1.5f) < 0.0001f);
    CHECK(std::abs(presentation.movables()[0].robotDriveTimeSeconds - 0.5f) < 0.0001f);
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.25f, true);
    CHECK(session.state().movables[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(!session.moving());
    CHECK(session.timeToNextRobotPatrol() == config::robotPatrolPauseSeconds);
    CHECK(presentation.movables()[0].robotDriveSamples.empty());
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.25f, true);
    CHECK(!session.moving());
    CHECK(std::abs(presentation.movables()[0].robotDriveTimeSeconds - 1.0f) < 0.0001f);
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.25f, true);
    CHECK(!session.timeToNextRobotPatrol());
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.25f, true);
    CHECK(std::abs(presentation.movables()[0].renderPosition.x - 2.5f) < 0.0001f);
    CHECK(std::abs(presentation.movables()[0].robotDriveTimeSeconds - 1.5f) < 0.0001f);
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 1.5f, true);
    CHECK(session.state().movables[0].cell == GridPosition3({ 4, 0, 1 }));
    CHECK(std::abs(presentation.movables()[0].robotDriveTimeSeconds - 3.0f) < 0.0001f);
    CHECK(presentation.movables()[0].robotDriveSamples.size() <= 1);
}

void testWaterStreamCarriesPadAndRiderWhileBeltsKeepTheirSpeed()
{
    TEST("waterStreamCarriesPadAndRiderWhileBeltsKeepTheirSpeed");
    const Puzzle puzzle = makePuzzle({
        { "W\"WWW", "....." },
        { " $   ", "R>   " },
        { " C   ", "     " },
    });
    auto initial = rules::initialState(puzzle);
    // A rock cannot be authored in the belt's own cell. Start it there as
    // though an earlier player push had just finished.
    initial.movables[1].cell = { 1, 1, 1 };
    GameplaySession session;
    session.resetToState(initial, initial.players[0].controller);
    session.setStepDurationSeconds(0.125f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.125f, true);
    CHECK(session.state().movables[0].cell == GridPosition3({ 1, 0, 1 }));
    CHECK(session.state().players[0].cell == GridPosition3({ 1, 0, 1 }));
    CHECK(std::abs(presentation.movables()[0].renderPosition.x - 1.3125f) < 0.0001f);
    CHECK(std::abs(presentation.players()[0].motion.renderPosition.x - 1.3125f) < 0.0001f);
    CHECK(session.state().movables[1].cell == GridPosition3({ 2, 1, 1 }));
    CHECK(std::abs(presentation.movables()[1].renderPosition.x - 2.0f) < 0.0001f);
    CHECK(session.inFlight().size() == 1);

    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.3f, true);
    CHECK(session.state().movables[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(session.state().players[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(std::abs(presentation.movables()[0].renderPosition.x - 2.0f) < 0.0001f);
    CHECK(std::abs(presentation.players()[0].motion.renderPosition.x - 2.0f) < 0.0001f);
    CHECK(!session.moving());
    CHECK(session.playerMoveCount() == 0);
}

void testWaterStreamCornersKeepTheirSpeedThroughLongFrameCatchUp()
{
    TEST("waterStreamCornersKeepTheirSpeedThroughLongFrameCatchUp");
    const Puzzle puzzle = makePuzzle({
        { "W\",WW", "WW,WW", "WWWWW" },
        { " $   ", "     ", "     " },
        { " C   ", "     ", "     " },
    });
    GameplaySession split;
    split.reset(puzzle);
    split.setStepDurationSeconds(0.125f);
    GameplayPresentation splitPresentation;
    splitPresentation.resetEntities(split.state());
    GameplaySession catchUp;
    catchUp.reset(puzzle);
    catchUp.setStepDurationSeconds(0.125f);
    GameplayPresentation catchUpPresentation;
    catchUpPresentation.resetEntities(catchUp.state());

    for (int frame = 0; frame < 5; ++frame) {
        (void)GameplayLoop::update(puzzle, split, splitPresentation, {}, 0.2f, true);
    }
    (void)GameplayLoop::update(puzzle, catchUp, catchUpPresentation, {}, 1.0f, true);
    // Two stream tiles have committed, and the third is halfway through.
    // A current changes direction on the corner without adding a pause.
    CHECK(split.state().movables[0].cell == GridPosition3({ 2, 1, 1 }));
    CHECK(split.state().players[0].cell == GridPosition3({ 2, 1, 1 }));
    CHECK(std::abs(splitPresentation.movables()[0].renderPosition.x - 2.0f) < 0.0001f);
    CHECK(std::abs(splitPresentation.movables()[0].renderPosition.y - 1.5f) < 0.0001f);
    CHECK(std::abs(splitPresentation.players()[0].motion.renderPosition.y - 1.5f) < 0.0001f);
    CHECK(catchUp.state() == split.state());
    CHECK(std::abs(catchUpPresentation.movables()[0].renderPosition.x -
        splitPresentation.movables()[0].renderPosition.x) < 0.0001f);
    CHECK(std::abs(catchUpPresentation.movables()[0].renderPosition.y -
        splitPresentation.movables()[0].renderPosition.y) < 0.0001f);
    CHECK(std::abs(catchUpPresentation.players()[0].motion.renderPosition.y -
        splitPresentation.players()[0].motion.renderPosition.y) < 0.0001f);

    (void)GameplayLoop::update(puzzle, split, splitPresentation, {}, 0.21f, true);
    (void)GameplayLoop::update(puzzle, catchUp, catchUpPresentation, {}, 0.21f, true);
    CHECK(split.state().movables[0].cell == GridPosition3({ 2, 2, 1 }));
    CHECK(split.state().players[0].cell == GridPosition3({ 2, 2, 1 }));
    CHECK(catchUp.state() == split.state());
    CHECK(!split.moving());
    CHECK(!catchUp.moving());
}

void testOpposingDirectionsAreNeutral()
{
    TEST("opposingDirectionsAreNeutral");
    GameplayLoop::InputFrame input {
        .up = { .pressed = true, .down = true },
        .down = { .pressed = true, .down = true },
        .left = { .pressed = true, .down = true },
        .right = { .pressed = true, .down = true },
    };
    CHECK(!GameplayLoop::pressedVertical(input).has_value());
    CHECK(!GameplayLoop::pressedHorizontal(input).has_value());
    CHECK(!GameplayLoop::heldVertical(input).has_value());
    CHECK(!GameplayLoop::heldHorizontal(input).has_value());
}

void testSimulationTimingClampsLongFrames()
{
    TEST("simulationTimingClampsLongFrames");
    SimulationTiming timing;

    CHECK(timing.frameDelta(1.0f / 60.0f) == 1.0f / 60.0f);
    CHECK(timing.frameDelta(5.0f) ==
        SimulationTiming::maximumDeltaSeconds);
    CHECK(timing.frameDelta(-1.0f) == 0.0f);
    CHECK(timing.frameDelta(
        std::numeric_limits<float>::infinity()) == 0.0f);
}

void testSimulationTimingScalesOneSharedDelta()
{
    TEST("simulationTimingScalesOneSharedDelta");

    CHECK(std::abs(
        SimulationTiming::scaledDelta(0.05f, 0.1f) - 0.005f) < 0.000001f);
    CHECK(std::abs(
        SimulationTiming::scaledDelta(0.05f, 0.5f) - 0.025f) < 0.000001f);
    CHECK(std::abs(
        SimulationTiming::scaledDelta(0.025f, 2.0f) - 0.05f) < 0.000001f);
    CHECK(std::abs(
        SimulationTiming::scaledDelta(0.08f, 4.0f) - 0.32f) < 0.000001f);
    CHECK(std::abs(
        SimulationTiming::scaledDelta(0.016f, 10.0f) - 0.16f) < 0.000001f);
    CHECK(SimulationTiming::scaledDelta(-1.0f, 0.5f) == 0.0f);
    CHECK(SimulationTiming::scaledDelta(0.05f, 0.0f) == 0.0f);
}

void testSimulationTimingResetsAcrossMinimize()
{
    TEST("simulationTimingResetsAcrossMinimize");
    SimulationTiming timing;

    timing.setSuspended(SimulationSuspension::Minimized, true);
    CHECK(timing.suspended());
    CHECK(timing.frameDelta(30.0f) == 0.0f);
    CHECK(timing.frameDelta(1.0f / 60.0f) == 0.0f);

    timing.setSuspended(SimulationSuspension::Minimized, false);
    CHECK(!timing.suspended());
    CHECK(timing.frameDelta(30.0f) == 0.0f);
    CHECK(timing.frameDelta(1.0f / 60.0f) == 1.0f / 60.0f);
}

void testSimulationTimingTracksOverlappingSuspensions()
{
    TEST("simulationTimingTracksOverlappingSuspensions");
    SimulationTiming timing;

    timing.setSuspended(SimulationSuspension::Backgrounded, true);
    timing.setSuspended(SimulationSuspension::Minimized, true);
    CHECK(timing.suspended());
    CHECK(timing.frameDelta(60.0f) == 0.0f);

    timing.setSuspended(SimulationSuspension::Backgrounded, false);
    CHECK(timing.suspended());
    CHECK(timing.frameDelta(60.0f) == 0.0f);

    timing.setSuspended(SimulationSuspension::Minimized, false);
    CHECK(!timing.suspended());
    CHECK(timing.frameDelta(60.0f) == 0.0f);
    CHECK(timing.frameDelta(0.02f) == 0.02f);
}

void testSimulationTimingObservesTransientSuspendCycle()
{
    TEST("simulationTimingObservesTransientSuspendCycle");
    SimulationTiming timing;

    timing.setSuspended(SimulationSuspension::Minimized, true);
    timing.setSuspended(SimulationSuspension::Minimized, false);
    CHECK(!timing.suspended());
    CHECK(timing.frameDelta(30.0f) == 0.0f);
    CHECK(timing.frameDelta(30.0f) ==
        SimulationTiming::maximumDeltaSeconds);
}

void testRenderedPlayerNeverGoesBackwards()
{
    TEST("renderedPlayerNeverGoesBackwards");
    // A frame in which the player is drawn behind where the previous frame drew
    // them reads as a flicker, and it is invisible to every other test here -
    // the committed state is right, the action sequence is right, and only the
    // sampled position between them is wrong.
    //
    // The dt is deliberately not a divisor of the step duration, so frames land
    // part-way through actions and across completion boundaries rather than
    // neatly on them. That is where the presentation gets resynchronised, and
    // where a whole-world sync can stamp on an action still in flight.
    // Keep every turn on supported ground so falling does not enter this
    // check of ordinary walking across animation boundaries.
    std::vector<std::vector<std::string>> layers {
        std::vector<std::string>(10, ".........."),
        std::vector<std::string>(10, "          "),
    };
    layers[1][0][0] = 'C';
    const Puzzle puzzle = makePuzzle(layers);
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.15f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    const GameplayLoop::InputFrame holdRight {
        .right = { .pressed = true, .down = true },
    };
    const GameplayLoop::InputFrame holdDown {
        .down = { .pressed = true, .down = true },
    };

    // A frame can only carry the player dt/stepDuration of a tile, so anything
    // approaching a whole tile in one frame is a snap rather than motion.
    const float perFrame = (1.0f / 60.0f) / 0.15f;
    const float tolerance = perFrame * 3.0f;

    Vec3 previous = presentation.players().front().motion.renderPosition;
    float worst = 0.0f;
    int jumps = 0;
    float travelled = 0.0f;
    for (int frame = 0; frame < 90; ++frame) {
        // Turning corners, which is where the video flickers: a direction
        // change ends one action and starts another on the same frame.
        const bool goRight = (frame / 10) % 2 == 0;
        // Discarded on purpose: these three cases drive frames to watch
        // `presentation` move, and say nothing about what the step returned.
        // The rest of this file captures the result, because it checks it.
        static_cast<void>(GameplayLoop::update(
            puzzle,
            session,
            presentation,
            goRight ? holdRight : holdDown,
            1.0f / 60.0f,
            false));

        const Vec3 at = presentation.players().front().motion.renderPosition;
        const float moved = std::abs(at.x - previous.x) +
            std::abs(at.y - previous.y) + std::abs(at.z - previous.z);
        travelled += moved;
        if (moved > tolerance) {
            ++jumps;
            worst = std::max(worst, moved);
        }
        previous = at;
    }
    if (jumps != 0) {
        std::cerr << "          rendered position jumped on " << jumps
                  << " frame(s), worst " << worst << " tiles (tolerance "
                  << tolerance << ")\n";
    }
    CHECK(jumps == 0);
    // Guards against passing because the player never moved at all.
    CHECK(travelled > 3.0f);
}

void testChainedSlideIsDrawnTileByTile()
{
    TEST("chainedSlideIsDrawnTileByTile");
    // A chained slide owns one motion track per leg, and `seekAction` used to
    // apply all of them. The last one won, and a track whose leg had not begun
    // set the entity to *that* leg's starting cell - so a block one tile into a
    // five-tile slide was drawn at the start of the final leg, which is to say
    // at its destination, for the whole slide. Nothing caught it, because the
    // committed state and the plan were both correct; only the sampled position
    // between them was wrong.
    const Puzzle puzzle = makePuzzle({
        { "..........", ".........." },
        { "CI      # ", "          " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.15f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    const GameplayLoop::InputFrame push {
        .right = { .pressed = true, .down = true },
    };
    const GameplayLoop::InputFrame idle {};

    static_cast<void>(GameplayLoop::update(
        puzzle, session, presentation, push, 1.0f / 60.0f, false));
    float previous = presentation.movables().front().renderPosition.x;
    float worst = 0.0f;
    int jumps = 0;
    // Only the push is driven; the rest is the slide playing out on its own.
    for (int frame = 0; frame < 20; ++frame) {
        static_cast<void>(GameplayLoop::update(
            puzzle, session, presentation, idle, 1.0f / 60.0f, false));
        const float x = presentation.movables().front().renderPosition.x;
        const float moved = std::abs(x - previous);
        // A frame carries dt/stepDuration of a tile; a whole tile is a snap.
        if (moved > 0.4f) {
            ++jumps;
            worst = std::max(worst, moved);
        }
        previous = x;
    }
    if (jumps != 0) {
        std::cerr << "          block position jumped on " << jumps
                  << " frame(s), worst " << worst << " tiles\n";
    }
    CHECK(jumps == 0);
    // Travelling, but nowhere near the far wall yet - if it had teleported to
    // its destination this would already be 7.
    CHECK(previous > 2.0f);
    CHECK(previous < 5.0f);
}

void testHeldMoveFollowsDirectlyBehindSlide()
{
    TEST("heldMoveFollowsDirectlyBehindSlide");
    const Puzzle puzzle = makePuzzle({
        { "............." },
        { "CI          #" },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    static_cast<void>(GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .right = { .pressed = true, .down = true } },
        0.01f,
        false));
    for (int frame = 1; frame < 35; ++frame) {
        static_cast<void>(GameplayLoop::update(
            puzzle,
            session,
            presentation,
            { .right = { .down = true } },
            0.01f,
            false));
    }

    // The long slide has not committed yet, but held input has already walked
    // the player onto its released trail instead of waiting at the push cell.
    CHECK(session.moving());
    CHECK(session.state().movables[0].cell == (GridPosition3 { 2, 0, 1 }));
    CHECK(session.state().players[0].cell == (GridPosition3 { 2, 0, 1 }));
    CHECK(presentation.players()[0].motion.renderPosition.x > 2.0f);
}

void testCompletingActionPreservesConcurrentPresentation()
{
    TEST("completingActionPreservesConcurrentPresentation");
    const Puzzle puzzle = makePuzzle({
        { "..........", ".........." },
        { "CI      # ", "          " },
    });

    const auto makeSession = [&] {
        GameplaySession session;
        session.reset(puzzle);
        session.setStepDurationSeconds(0.125f);
        return session;
    };
    const GameplayLoop::InputFrame push {
        .right = { .pressed = true, .down = true },
    };
    const GameplayLoop::InputFrame moveDown {
        .down = { .pressed = true, .down = true },
    };

    GameplaySession session = makeSession();
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto update = [&](GameplayLoop::InputFrame input, float dt) {
        static_cast<void>(GameplayLoop::update(
            puzzle, session, presentation, input, dt, false));
    };

    update(push, 0.0625f);
    update({}, 0.0625f);
    update({}, 0.0625f);
    update({}, 0.0625f);
    update(moveDown, 0.0625f);
    CHECK(session.inFlight().size() == 2);
    CHECK(std::abs(
        presentation.movables().front().renderPosition.x - 3.5f) < 0.0001f);

    // The player completes exactly at the frame boundary while the block's
    // longer slide survives. Its visual must remain sampled at that boundary.
    update({}, 0.0625f);
    CHECK(session.state().players.front().cell == (GridPosition3 { 1, 1, 1 }));
    CHECK(session.state().movables.front().cell == (GridPosition3 { 2, 0, 1 }));
    CHECK(session.inFlight().size() == 1);
    CHECK(std::abs(
        presentation.movables().front().renderPosition.x - 4.0f) < 0.0001f);
    CHECK(presentation.movables().front().moving);

    update({}, 0.015625f);
    CHECK(std::abs(
        presentation.movables().front().renderPosition.x - 4.125f) < 0.0001f);
    CHECK(presentation.movables().front().moving);

    for (int frame = 0; frame < 100 && session.moving(); ++frame) {
        update({}, 0.0625f);
    }
    CHECK(!session.moving());
    CHECK(presentation.movables().front().renderPosition.x ==
        static_cast<float>(session.state().movables.front().cell.x));
    CHECK(!presentation.movables().front().moving);

    // With time left in the frame, the loop must produce the same survivor
    // sample after crossing the player's completion boundary.
    session = makeSession();
    presentation.resetEntities(session.state());
    update(push, 0.0625f);
    update({}, 0.0625f);
    update({}, 0.0625f);
    update({}, 0.0625f);
    update(moveDown, 0.0625f);
    update({}, 0.078125f);
    CHECK(session.inFlight().size() == 1);
    CHECK(std::abs(
        presentation.movables().front().renderPosition.x - 4.125f) < 0.0001f);
    CHECK(presentation.movables().front().moving);
}

void testPressurePlateSlidePreservesQueuedMovementAndPresentation()
{
    TEST("pressurePlateSlidePreservesQueuedMovementAndPresentation");
    const Puzzle puzzle = makePuzzle({
        { "..........", ".........." },
        { "CI  P   # ", "          " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.125f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto update = [&](GameplayLoop::InputFrame input, float dt) {
        static_cast<void>(GameplayLoop::update(
            puzzle, session, presentation, input, dt, false));
    };

    update({ .right = { .pressed = true, .down = true } }, 0.0625f);
    update({}, 0.0625f);
    update({}, 0.0625f);
    update({}, 0.0625f);
    update({ .down = { .pressed = true, .down = true } }, 0.0625f);

    // The slide crosses a plate, so its signal changes hold the queued player
    // step off until the whole slide commits. Its presentation still advances.
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state().players.front().cell == (GridPosition3 { 1, 0, 1 }));
    CHECK(std::abs(
        presentation.movables().front().renderPosition.x - 3.5f) < 0.0001f);
    CHECK(presentation.controlActivation({ 4, 0, 1 }).value_or(0.0f) > 0.0f);
    CHECK(presentation.controlActivation({ 4, 0, 1 }).value_or(1.0f) < 1.0f);

    update({}, 0.0625f);
    CHECK(session.inFlight().size() == 1);
    CHECK(session.state().players.front().cell == (GridPosition3 { 1, 0, 1 }));
    CHECK(std::abs(
        presentation.movables().front().renderPosition.x - 4.0f) < 0.0001f);
    CHECK(presentation.movables().front().moving);
    CHECK(std::abs(
        presentation.controlActivation({ 4, 0, 1 }).value_or(-1.0f) - 1.0f) <
        0.0001f);

    // No further input: the original queued step must survive refusal and
    // start after the slide, including when completion lands on a frame edge.
    for (int frame = 0; frame < 30; ++frame) {
        update({}, 0.0625f);
    }
    CHECK(!session.moving());
    CHECK(session.state().players.front().cell == (GridPosition3 { 1, 1, 1 }));
    CHECK(session.state().movables.front().cell == (GridPosition3 { 7, 0, 1 }));
    CHECK(session.playerMoveCount() == 2);
    CHECK(!rules::isPressurePlateActive(puzzle, session.state(), { 4, 0, 1 }));
    CHECK(presentation.movables().front().renderPosition.x == 7.0f);
    CHECK(!presentation.movables().front().moving);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    CHECK(restored.state() == session.state());
}

void testMoveAdvancesSessionAndPresentation()
{
    TEST("moveAdvancesSessionAndPresentation");
    const Puzzle puzzle = makePuzzle({ { "..." }, { "C  " } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    const GameplayLoop::UpdateResult result = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .right = { .pressed = true, .down = true } },
        0.1f,
        false);
    CHECK(result.stateCommitted);
    CHECK(!result.puzzleSolved);
    CHECK(!result.mirrorActivated);
    CHECK(session.state().players[0].cell == (GridPosition3 { 1, 0, 1 }));
    CHECK(session.playerMoveCount() == 1);
}

void testMirrorInputCommitsAnInstantAction()
{
    TEST("mirrorInputCommitsAnInstantAction");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "  3  ", "     ", "  C  " },
    });
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    const GameplayLoop::UpdateResult result = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .interactPressed = true },
        0.01f,
        false);
    CHECK(result.stateCommitted);
    CHECK(result.mirrorActivated);
    const std::vector<GridPosition3> expectedDestinations {
        GridPosition3 { 0, 2, 1 },
    };
    CHECK(result.mirrorSwapDestinations == expectedDestinations);
    CHECK(session.state().players[0].cell == (GridPosition3 { 0, 2, 1 }));
    CHECK(session.playerMoveCount() == 0);
    CHECK(session.undoCount() == 1);
}

void testInstantMirrorActivationAnimatesPressureEdges()
{
    TEST("instantMirrorActivationAnimatesPressureEdges");
    const GridPosition3 source { 2, 4, 1 };
    const GridPosition3 destination { 0, 2, 1 };
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = {
            { ".....", ".....", ".....", ".....", "....." },
            { "     ", "     ", "P 3  ", "     ", "  C  " },
        },
        .plates = { { source, TileType::PressurePlate } },
    }, "instant pressure reflection");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto update = [&](GameplayLoop::InputFrame input, float dt) {
        return GameplayLoop::update(puzzle, session, presentation, input, dt, false);
    };
    const auto activation = update({ .interactPressed = true }, 0.06f);
    CHECK(activation.mirrorActivated);
    CHECK(session.moving());
    CHECK(session.state().players[0].cell == source);
    CHECK(std::abs(presentation.controlActivation(source).value_or(-1.0f) - 0.5f) < 0.0001f);
    CHECK(std::abs(presentation.controlActivation(destination).value_or(-1.0f) - 0.5f) < 0.0001f);
    update({}, 0.07f);
    CHECK(!session.moving());
    CHECK(session.state().players[0].cell == destination);
    CHECK(!presentation.controlActivation(source));
    CHECK(!presentation.controlActivation(destination));
    update({ .undoPressed = true }, 0.06f);
    CHECK(std::abs(presentation.controlActivation(source).value_or(-1.0f) - 0.5f) < 0.0001f);
    CHECK(std::abs(presentation.controlActivation(destination).value_or(-1.0f) - 0.5f) < 0.0001f);
    update({}, 0.07f);
    CHECK(session.state().players[0].cell == source);
}

void testRejectedMirrorInputDoesNotEmitActivation()
{
    TEST("rejectedMirrorInputDoesNotEmitActivation");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "C    ", "     ", "  3  ", "     ", "     " },
    });
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    const GameplayLoop::UpdateResult result = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .interactPressed = true },
        0.01f,
        false);

    CHECK(!result.mirrorActivated);
    CHECK(result.mirrorSwapDestinations.empty());
    CHECK(!result.stateCommitted);
    CHECK(session.state().players[0].cell == (GridPosition3 { 0, 0, 1 }));
    CHECK(session.undoCount() == 0);
}

void testDruidPushAnimationAndSmokeOnCrystalChanges()
{
    TEST("druidPushAnimationAndSmokeOnCrystalChanges");
    const auto definition = Puzzle::parseDefinition({
        "@druid {\"cell\":[0,0,1]}", "@layer 0", "...", "@layer 1", "CN ",
    }, "druid effects");
    const auto puzzle = Puzzle::loadFromDefinition(definition, "druid effects");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const std::vector<GridPosition3> expected { { 1, 0, 1 } };
    for (int i = 0; i < 2; ++i) {
        const auto started = GameplayLoop::update(puzzle, session, presentation,
            { .right = { .pressed = true, .down = true } }, 0.01f, false);
        CHECK(started.crystalPuffs.empty());
        CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerPush);
        const auto committed = GameplayLoop::update(
            puzzle, session, presentation, {}, 1.0f, false);
        CHECK(committed.crystalPuffs == expected);
        CHECK(session.state().players[0].cell == (GridPosition3 { 0, 0, 1 }));
        CHECK(GameplayLoop::update(puzzle, session, presentation, {}, 0.01f, false)
            .crystalPuffs.empty());
    }
    CHECK(session.state().enemies.size() == 1);
}

void testWitchSwapEmitsBothParticleEndpointsOnce()
{
    TEST("witchSwapEmitsBothParticleEndpointsOnce");
    const Puzzle puzzle = makePuzzle({
        { "....." },
        { "H  N " },
    });
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    const GameplayLoop::UpdateResult swapped = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .right = { .pressed = true, .down = true } },
        0.01f,
        false);
    CHECK(swapped.witchSwapped);
    const std::vector<GridPosition3> expected {
        GridPosition3 { 0, 0, 1 },
        GridPosition3 { 3, 0, 1 },
    };
    CHECK(swapped.witchSwapDestinations == expected);

    const GameplayLoop::UpdateResult continued = GameplayLoop::update(
        puzzle, session, presentation, {}, 0.01f, false);
    CHECK(!continued.witchSwapped);
    CHECK(continued.witchSwapDestinations.empty());
}

void testSolvedScreenAndDraftOutcomesDiffer()
{
    TEST("solvedScreenAndDraftOutcomesDiffer");
    const Puzzle puzzle = makePuzzle({ { ".." }, { "CE" } });

    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    GameplayLoop::UpdateResult result = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .right = { .pressed = true, .down = true } },
        0.1f,
        false);
    CHECK(result.puzzleSolved);
    CHECK(!result.draftSolved);
    CHECK(!result.stateCommitted);

    session.reset(puzzle);
    presentation.resetEntities(session.state());
    result = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .right = { .pressed = true, .down = true } },
        0.1f,
        true);
    CHECK(!result.puzzleSolved);
    CHECK(result.draftSolved);
}

void testRestoredKnightOnEndWithCarriedRocksCompletesScreen()
{
    TEST("restoredKnightOnEndWithCarriedRocksCompletesScreen");
    const Puzzle oldPuzzle = makePuzzle({ { "...." }, { "KE E" }, { "R   " }, { "R   " } });
    const Puzzle puzzle = makePuzzle({ { "...." }, { "KE  " }, { "R   " }, { "R   " } });
    GameplaySession session;
    session.reset(oldPuzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    const auto incomplete = GameplayLoop::update(
        oldPuzzle, session, presentation, { .right = { .pressed = true } }, 1.0f, false);
    CHECK(!incomplete.puzzleSolved);
    CHECK(!session.moving());
    CHECK(session.state().players.at(0).cell == (GridPosition3 { 1, 0, 1 }));
    CHECK(session.state().movables.at(0).cell == (GridPosition3 { 1, 0, 2 }));
    CHECK(session.state().movables.at(1).cell == (GridPosition3 { 1, 0, 3 }));

    GameplaySession restored;
    CHECK(restored.restore(puzzle, session.snapshot()));
    presentation.resetEntities(restored.state());
    const auto complete = GameplayLoop::update(puzzle, restored, presentation, {}, 0.01f, false);
    CHECK(complete.puzzleSolved);
}

void testMirrorDuplicationRequiresEveryPlayerOnAnEnd()
{
    TEST("mirrorDuplicationRequiresEveryPlayerOnAnEnd");
    auto activate = [](const Puzzle& puzzle) {
        GameplaySession session;
        session.reset(puzzle);
        GameplayPresentation presentation;
        presentation.resetEntities(session.state());
        return GameplayLoop::update(
            puzzle,
            session,
            presentation,
            { .interactPressed = true },
            0.01f,
            false);
    };

    const Puzzle oneEnd = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "E 3  ", "     ", "  C  ", "     ", "  2  " },
    });
    const GameplayLoop::UpdateResult incomplete = activate(oneEnd);
    CHECK(incomplete.mirrorActivated);
    CHECK(incomplete.mirrorSwapDestinations.size() == 2);
    CHECK(!incomplete.puzzleSolved);
    CHECK(incomplete.stateCommitted);

    const Puzzle twoEnds = makePuzzle({
        { ".....", ".....", ".....", ".....", "....." },
        { "E 3  ", "     ", "  C  ", "     ", "  2 E" },
    });
    const GameplayLoop::UpdateResult complete = activate(twoEnds);
    CHECK(complete.mirrorActivated);
    CHECK(complete.mirrorSwapDestinations.size() == 2);
    CHECK(complete.puzzleSolved);
    CHECK(!complete.stateCommitted);
}

void testTurretShotCueWaitsForMovementToFinish()
{
    TEST("turretShotCueWaitsForMovementToFinish");
    const Puzzle puzzle = makePuzzle({
        { "....", "...." },
        { "e   ", "  C " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.25f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    const GameplayLoop::UpdateResult moving = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .up = { .pressed = true, .down = true } },
        0.01f,
        false);
    CHECK(moving.turretShots.empty());
    CHECK(session.moving());

    const GameplayLoop::UpdateResult landed = GameplayLoop::update(
        puzzle, session, presentation, {}, 0.24f, false);

    CHECK(landed.turretShots.size() == 1);
    if (!landed.turretShots.empty()) {
        const GridPosition3 expectedTarget { 2, 0, 1 };
        CHECK(landed.turretShots[0].shot.target.kind == EntityKind::Player);
        CHECK(landed.turretShots[0].shot.targetCell == expectedTarget);
        CHECK(landed.turretShots[0].impactDelaySeconds == 0.0f);
    }
}

void testPushedTurretWaitsUntilItLandsBeforeVolleyStarts()
{
    TEST("pushedTurretWaitsUntilItLandsBeforeVolleyStarts");
    const Puzzle puzzle = makePuzzle({
        { ".....", ".....", "....." },
        { "e    ", "  n  ", "  C  " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.25f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    const GameplayLoop::UpdateResult moving = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .up = { .pressed = true, .down = true } },
        0.01f,
        false);
    const GridPosition3 start { 2, 1, 1 };
    CHECK(moving.turretShots.empty());
    CHECK(session.state().movables[1].cell == start);
    CHECK(!session.state().movables[1].dead);

    const GameplayLoop::UpdateResult landed = GameplayLoop::update(
        puzzle, session, presentation, {}, 0.24f, false);
    const GridPosition3 destination { 2, 0, 1 };
    CHECK(landed.turretShots.size() == 1);
    CHECK(session.state().movables[1].cell == destination);
    CHECK(session.state().movables[1].dead);
}

void testFacingTurretsStartAnAmbientMutualVolley()
{
    TEST("facingTurretsStartAnAmbientMutualVolley");
    const Puzzle puzzle = makePuzzle({
        { ".....", "....." },
        { "e   w", "  C  " },
    });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.25f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());

    const GameplayLoop::UpdateResult fired = GameplayLoop::update(
        puzzle, session, presentation, {}, 0.01f, false);
    CHECK(session.moving());
    CHECK(!session.state().movables[0].dead);
    CHECK(!session.state().movables[1].dead);
    CHECK(fired.turretShots.size() == 2);
    for (const auto& shot : fired.turretShots) {
        CHECK(shot.shot.target.kind == EntityKind::Movable);
        CHECK(shot.impactDelaySeconds > 0.0f);
    }

    static_cast<void>(GameplayLoop::update(
        puzzle, session, presentation, {}, 0.24f, false));
    CHECK(!session.moving());
    CHECK(session.state().movables[0].dead);
    CHECK(session.state().movables[1].dead);
}

void testPortalIceFallFiresAtStationaryHeroAndUndoesTogether()
{
    TEST("portalIceFallFiresAtStationaryHeroAndUndoesTogether");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { ".......", ".......", ".......", ".......", "......." },
                    { ".......", ".......", ". .....", ".......", "......." },
                    { " O     ", "       ", "   CI o", "       ", " n     " } },
        .portals = { { .cell = { 1, 0, 2 }, .color = { 1, 1, 0 } },
                     { .cell = { 6, 2, 2 }, .color = { 1, 1, 0 } } },
    }, "live portal ice fall");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.25f);
    const GameState initial = session.state();
    GameplayPresentation presentation;
    presentation.resetEntities(initial);
    const auto started = GameplayLoop::update(
        puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.01f, false);
    CHECK(started.turretShots.empty());
    CHECK(session.inFlight().size() == 2);
    if (session.inFlight().size() == 2) {
        const auto& slide = session.inFlight()[1];
        // The ice block opens the turret's line when it falls, after the slide.
        CHECK(!slide.plan.after.players[0].dead);
        CHECK(slide.turretShots.empty());
        CHECK(slide.portalTransits.size() == 1);
        CHECK(slide.causalGroup == session.inFlight()[0].causalGroup);
    }

    std::size_t shots = 0;
    std::size_t portalSounds = 0;
    bool fired = false;
    for (int frame = 0; frame < 150; ++frame) {
        const auto result = GameplayLoop::update(
            puzzle, session, presentation, {}, 0.01f, false);
        shots += result.turretShots.size();
        portalSounds += static_cast<std::size_t>(std::ranges::count(
            result.sounds, GameplaySound::PortalTravel, &GameplaySoundEvent::sound));
        if (!result.turretShots.empty()) {
            fired = true;
            CHECK(session.state().movables[0].cell == GridPosition3({ 1, 2, 1 }));
            CHECK(result.turretShots.front().shot.beamSegments.size() == 2);
            CHECK(result.turretShots.front().impactDelaySeconds == 0.0f);
        }
        if (!fired) {
            CHECK(!session.state().players[0].dead);
        }
    }
    CHECK(shots == 1);
    CHECK(portalSounds == 1);
    CHECK(session.state().players[0].cell == GridPosition3({ 4, 2, 2 }));
    CHECK(session.state().players[0].dead);
    CHECK(!session.moving());
    CHECK(session.undoCount() == 1);
    const auto rewind = GameplayLoop::update(
        puzzle, session, presentation, { .undoPressed = true }, 0.01f, false);
    CHECK(onlySound(rewind, GameplaySound::Undo));
    for (int frame = 0; frame < 150; ++frame) {
        const auto result = GameplayLoop::update(
            puzzle, session, presentation, {}, 0.01f, false);
        CHECK(result.turretShots.empty());
        CHECK(result.sounds.empty());
    }
    CHECK(session.state() == initial);
    CHECK(session.undoCount() == 0);
}

void testPortalCrossingsReachTheLivePresentation()
{
    TEST("portalCrossingsReachTheLivePresentation");
    const Puzzle puzzle = Puzzle::loadFromDefinition(
        {
            .layers = { { "......", "......", "......" },
                        { "  C   ", "      ", "   p  " } },
            .plates = { { .cell = { 2, 0, 1 }, .tile = TileType::PortalEast } },
            .portals = { { .cell = { 2, 0, 1 }, .color = { 1, 0, 1 } },
                         { .cell = { 3, 2, 1 }, .color = { 1, 0, 1 } } },
        },
        "live edge portals");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepRates({ .playerMove = 3 });
    session.setStepDurationSeconds(1.0f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    static_cast<void>(GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .right = { .pressed = true } },
        0.016f,
        false));
    const auto* action =
        session.inFlight().empty() ? nullptr : &session.inFlight().front();
    CHECK(action != nullptr);
    if (action) {
        CHECK(action->portalTransits.size() == 1);
        CHECK(action->plan.after.players[0].cell == GridPosition3({ 3, 0, 1 }));
        CHECK(action->plan.presentation.motions.size() == 2);
        if (action->plan.presentation.motions.size() == 2) {
            CHECK(
                action->plan.presentation.motions[0].to ==
                Vec3({ 2.5f, 0, 1 }));
            CHECK(
                action->plan.presentation.motions[1].from ==
                Vec3({ 3, 2.5f, 1 }));
            CHECK(action->plan.presentation.motions[1].to == Vec3({ 3, 0, 1 }));
        }
        const auto portal = std::ranges::find(
            action->soundCues, GameplaySound::PortalTravel, &GameplaySoundCue::sound);
        CHECK(portal != action->soundCues.end());
        if (portal != action->soundCues.end()) {
            CHECK(portal->source.position == Vec3({ 3, 2, 1 }));
            CHECK(portal->source.entity == EntityTarget({
                EntityKind::Player, session.state().players[0].id }));
            CHECK(portal->source.material == SoundMaterial::Unknown);
        }
    }
    const auto arrived = GameplayLoop::update(
        puzzle, session, presentation, {}, 2.0f, false);
    const auto travel = std::ranges::find(
        arrived.sounds, GameplaySound::PortalTravel, &GameplaySoundEvent::sound);
    CHECK(travel != arrived.sounds.end());
    if (travel != arrived.sounds.end()) {
        // The arrival sound stays at the portal even after the hero has
        // walked farther along the same scheduled action.
        CHECK(travel->source.position == Vec3({ 3, 2, 1 }));
        CHECK(travel->source.entity == EntityTarget({
            EntityKind::Player, session.state().players[0].id }));
    }
}

void testButtonCyclesRepeatWithoutHoldingTheCapDown()
{
    TEST("buttonCyclesRepeatWithoutHoldingTheCapDown");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C   " } },
        .plates = { { { 0, 0, 1 }, TileType::ButtonEast } },
    }, "button motion");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto update = [&](GameplayLoop::InputFrame input, float dt) {
        (void)GameplayLoop::update(puzzle, session, presentation, input, dt, false);
    };
    for (int pulse = 0; pulse < 2; ++pulse) {
        update({ .interactPressed = true }, 0.035f);
        CHECK(session.moving());
        CHECK(std::abs(presentation.controlActivation({ 0, 0, 1 }).value_or(-1.0f) - 0.5f) < 0.0001f);
        if (pulse == 1) {
            CHECK(session.activeAction().before.activeButtons == session.activeAction().after.activeButtons);
        }
        update({}, 0.05f);
        CHECK(std::abs(presentation.controlActivation({ 0, 0, 1 }).value_or(-1.0f) - 1.0f) < 0.0001f);
        update({}, 0.075f);
        CHECK(std::abs(presentation.controlActivation({ 0, 0, 1 }).value_or(-1.0f) - 0.5f) < 0.0001f);
        update({}, 0.061f);
        CHECK(!session.moving());
        CHECK(session.state().activeButtons.empty());
        CHECK(!presentation.controlActivation({ 0, 0, 1 }));
    }
    update({ .right = { .pressed = true } }, 0.03f);
    CHECK(!presentation.controlActivation({ 0, 0, 1 }));
    update({}, 0.5f);
    CHECK(session.state().activeButtons.empty());
    CHECK(!presentation.controlActivation({ 0, 0, 1 }));
}

void testLeverMotionPersistsAndReversesThroughUndoAndRestart()
{
    TEST("leverMotionPersistsAndReversesThroughUndoAndRestart");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C   " } },
        .plates = { { { 0, 0, 1 }, TileType::LeverWest } },
    }, "lever motion");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto update = [&](GameplayLoop::InputFrame input, float dt) {
        (void)GameplayLoop::update(puzzle, session, presentation, input, dt, false);
    };
    update({ .interactPressed = true }, 0.11f);
    CHECK(session.moving());
    CHECK(session.state().activeLevers.empty());
    CHECK(std::abs(presentation.controlActivation({ 0, 0, 1 }).value_or(-1.0f) - 0.5f) < 0.0001f);
    update({}, 0.12f);
    CHECK(!session.state().activeLevers.empty());
    CHECK(!presentation.controlActivation({ 0, 0, 1 }));

    // Restored history retains the immutable surface timeline used by undo.
    const auto saved = session.snapshot();
    CHECK(session.restore(puzzle, saved));
    presentation.resetEntities(session.state());
    update({ .undoPressed = true }, 0.055f);
    CHECK(std::abs(presentation.controlActivation({ 0, 0, 1 }).value_or(-1.0f) - 0.84375f) < 0.0001f);
    update({}, 0.2f);
    CHECK(session.state().activeLevers.empty());
    CHECK(!presentation.controlActivation({ 0, 0, 1 }));

    update({ .interactPressed = true }, 0.3f);
    CHECK(!session.state().activeLevers.empty());
    update({ .restartPressed = true }, 0.11f);
    CHECK(std::abs(presentation.controlActivation({ 0, 0, 1 }).value_or(-1.0f) - 0.5f) < 0.0001f);
    update({}, 0.2f);
    CHECK(session.state().activeLevers.empty());
    CHECK(!presentation.controlActivation({ 0, 0, 1 }));
}

void testPressurePlateSoundsAreEdgesAndUndoIsSilent()
{
    TEST("pressurePlateSoundsAreEdgesAndUndoIsSilent");
    const auto puzzle = makePuzzle({ { "....." }, { "CP  E" } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto pressed = GameplayLoop::update(puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.15f, false);
    CHECK(std::ranges::count(pressed.sounds,
        GameplaySound::PressurePlatePress, &GameplaySoundEvent::sound) == 1);
    if (!pressed.sounds.empty()) {
        CHECK(pressed.sounds.front().source.position == Vec3({ 1, 0, 1 }));
        CHECK(!pressed.sounds.front().source.entity);
        CHECK(pressed.sounds.front().source.material == SoundMaterial::Metal);
        CHECK(pressed.sounds.front().source.intensity == 1.0f);
    }
    CHECK(GameplayLoop::update(puzzle, session, presentation, {}, 0.2f, false).sounds.empty());
    const auto released = GameplayLoop::update(puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.15f, false);
    CHECK(std::ranges::count(released.sounds,
        GameplaySound::PressurePlateRelease, &GameplaySoundEvent::sound) == 1);
    if (!released.sounds.empty()) {
        CHECK(released.sounds.front().source.position == Vec3({ 1, 0, 1 }));
    }
    const auto undone = GameplayLoop::update(puzzle, session, presentation,
        { .undoPressed = true }, 0.4f, false);
    CHECK(onlySound(undone, GameplaySound::Undo));
    CHECK(session.state().players[0].cell == GridPosition3({ 1, 0, 1 }));
}

void testScheduledSoundRetainsItsSourceAndUndoIsSilent()
{
    TEST("scheduledSoundRetainsItsSourceAndUndoIsSilent");
    const auto puzzle = makePuzzle({ { "...." }, { "C   " } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.2f);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(session.inFlight().size() == 1);
    if (session.inFlight().empty()) return;

    const SoundSource source {
        .position = Vec3 { 2.5f, 1.25f, 3.0f },
        .entity = EntityTarget { EntityKind::Player, session.state().players[0].id },
        .material = SoundMaterial::Crystal,
        .intensity = 0.37f,
    };
    const auto installCue = [&] {
        session.setActionSoundCues(session.inFlight().front().id, {
            { .sound = GameplaySound::PortalTravel,
                .triggerSeconds = 0.05f, .source = source },
        });
    };
    installCue();
    CHECK(session.takeReadySounds().empty());
    session.advanceActiveAction(0.05f);
    const auto ready = session.takeReadySounds();
    CHECK(ready.size() == 1);
    if (!ready.empty()) {
        CHECK(ready.front().sound == GameplaySound::PortalTravel);
        CHECK(ready.front().source == source);
    }
    CHECK(session.takeReadySounds().empty());
    session.advanceActiveAction(0.2f);
    session.completeActiveAction();
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    CHECK(!session.inFlight().empty());
    if (session.inFlight().empty()) return;
    CHECK(session.inFlight().front().plan.reversed);
    installCue();
    session.advanceActiveAction(0.1f);
    CHECK(session.takeReadySounds().empty());
}

void testEveryButtonPulseHasOneSound()
{
    TEST("everyButtonPulseHasOneSound");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C  G" } },
        .gates = { { .cell = { 3, 0, 1 }, .pressurePlates = { { 0, 0, 1 } } } },
        .plates = { { { 0, 0, 1 }, TileType::Button } },
    }, "button audio");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    for (int pulse = 0; pulse < 2; ++pulse) {
        const auto result = GameplayLoop::update(puzzle, session, presentation,
            { .interactPressed = true }, 0.15f, false);
        CHECK(std::ranges::count(result.sounds,
            GameplaySound::ButtonPress, &GameplaySoundEvent::sound) == 1);
        CHECK(std::ranges::count(result.sounds,
            GameplaySound::GateOpen, &GameplaySoundEvent::sound) == 1);
        CHECK(std::ranges::count(result.sounds,
            GameplaySound::GateClose, &GameplaySoundEvent::sound) == 1);
        const auto button = std::ranges::find(
            result.sounds, GameplaySound::ButtonPress, &GameplaySoundEvent::sound);
        if (button != result.sounds.end()) {
            CHECK(button->source.position == Vec3({ 0, 0, 1 }));
            CHECK(button->source.material == SoundMaterial::Metal);
            CHECK(!button->source.entity);
        }
        CHECK(!result.mirrorActivated);
        CHECK(GameplayLoop::update(puzzle, session, presentation, {}, 0.1f, false).sounds.empty());
    }
    const auto expired = GameplayLoop::update(puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.15f, false);
    CHECK(std::ranges::count(expired.sounds,
        GameplaySound::GateClose, &GameplaySoundEvent::sound) == 0);
    CHECK(std::ranges::count(expired.sounds,
        GameplaySound::GateOpen, &GameplaySoundEvent::sound) == 0);
}

void testGateSoundsFollowOpenState()
{
    TEST("gateSoundsFollowOpenState");
    for (const bool startOpen : { false, true }) {
        const auto puzzle = Puzzle::loadFromDefinition({
            .layers = { { "....." }, { "CP G " } },
            .gates = { { .cell = { 3, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } }, .startOpen = startOpen } },
        }, "gate audio");
        GameplaySession session;
        session.reset(puzzle);
        session.setStepDurationSeconds(0.1f);
        GameplayPresentation presentation;
        presentation.resetEntities(session.state());
        const auto pressed = GameplayLoop::update(puzzle, session, presentation,
            { .right = { .pressed = true } }, 0.01f, false);
        const auto onPress = startOpen ? GameplaySound::GateClose : GameplaySound::GateOpen;
        const auto onRelease = startOpen ? GameplaySound::GateOpen : GameplaySound::GateClose;
        CHECK(std::ranges::count(pressed.sounds, onPress, &GameplaySoundEvent::sound) == 1);
        CHECK(std::ranges::count(pressed.sounds, onRelease, &GameplaySoundEvent::sound) == 0);
        const auto gate = std::ranges::find(pressed.sounds, onPress, &GameplaySoundEvent::sound);
        if (gate != pressed.sounds.end()) {
            CHECK(gate->source.position == Vec3({ 3, 0, 1 }));
            CHECK(gate->source.material == SoundMaterial::Metal);
            CHECK(!gate->source.entity);
        }
        const auto landed = GameplayLoop::update(puzzle, session, presentation, {}, 0.2f, false);
        CHECK(std::ranges::count(landed.sounds, onPress, &GameplaySoundEvent::sound) == 0);
        CHECK(rules::isGateOpen(puzzle, session.state(), puzzle.gates()[0]) != startOpen);
        const auto released = GameplayLoop::update(puzzle, session, presentation,
            { .left = { .pressed = true } }, 0.15f, false);
        CHECK(std::ranges::count(released.sounds, onRelease, &GameplaySoundEvent::sound) == 1);
        CHECK(std::ranges::count(released.sounds, onPress, &GameplaySoundEvent::sound) == 0);
        CHECK(rules::isGateOpen(puzzle, session.state(), puzzle.gates()[0]) == startOpen);
        CHECK(GameplayLoop::update(puzzle, session, presentation, {}, 0.2f, false).sounds.empty());
        const auto undone = GameplayLoop::update(puzzle, session, presentation,
            { .undoPressed = true }, 0.4f, false);
        CHECK(onlySound(undone, GameplaySound::Undo));
        CHECK(rules::isGateOpen(puzzle, session.state(), puzzle.gates()[0]) != startOpen);
    }
}

void testGateClosesAudiblyOnARock()
{
    TEST("gateClosesAudiblyOnARock");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "PC G " }, { "   R " } },
        .gates = { { .cell = { 3, 0, 1 }, .pressurePlates = { { 0, 0, 1 } } } },
    }, "occupied gate audio");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto opened = GameplayLoop::update(puzzle, session, presentation,
        { .left = { .pressed = true } }, 0.15f, false);
    CHECK(std::ranges::count(opened.sounds,
        GameplaySound::GateOpen, &GameplaySoundEvent::sound) == 1);
    // The rock drops into the open gate once the step is over.
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.05f, false);
    CHECK(!session.moving());
    CHECK(session.state().movables[0].cell == GridPosition3({ 3, 0, 1 }));
    const auto released = GameplayLoop::update(puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.15f, false);
    CHECK(std::ranges::count(released.sounds,
        GameplaySound::PressurePlateRelease, &GameplaySoundEvent::sound) == 1);
    CHECK(std::ranges::count(released.sounds,
        GameplaySound::GateClose, &GameplaySoundEvent::sound) == 1);
    CHECK(std::ranges::count(released.sounds,
        GameplaySound::UnitDestroyed, &GameplaySoundEvent::sound) == 1);
    CHECK(std::ranges::count(released.sounds,
        GameplaySound::GateOpen, &GameplaySoundEvent::sound) == 0);
    CHECK(session.state().movables[0].dead);
    CHECK(!rules::isGateOpen(puzzle, session.state(), puzzle.gates()[0]));
}

void testRotatorSoundRequiresAnActualTurn()
{
    TEST("rotatorSoundRequiresAnActualTurn");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "PC 1R" } },
        .rotators = { { .cell = { 3, 0, 1 }, .pressurePlates = { { 0, 0, 1 } } } },
        .plates = { { { 3, 0, 1 }, TileType::RotatorClockwise } },
    }, "rotator audio");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto result = GameplayLoop::update(puzzle, session, presentation,
        { .left = { .pressed = true } }, 0.15f, false);
    CHECK(std::ranges::count(result.sounds,
        GameplaySound::RotatorTurn, &GameplaySoundEvent::sound) == 1);
    const auto rotator = std::ranges::find(
        result.sounds, GameplaySound::RotatorTurn, &GameplaySoundEvent::sound);
    if (rotator != result.sounds.end()) {
        CHECK(rotator->source.position == Vec3({ 3, 0, 1 }));
        CHECK(rotator->source.material == SoundMaterial::Metal);
    }
    CHECK(GameplayLoop::update(puzzle, session, presentation, {}, 0.2f, false).sounds.empty());
}

void testMinecartGateSoundFollowsTheMovingCart()
{
    TEST("minecartGateSoundFollowsTheMovingCart");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "CPMg_" } },
        .plates = { { { 2, 0, 1 }, TileType::RailStopEastWest },
                    { { 3, 0, 1 }, TileType::RailStraightEastWest } },
        .minecarts = { { .cell = { 2, 0, 1 },
            .pressurePlates = { { 1, 0, 1 } }, .initialDirection = 1 } },
    }, "cart audio");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto started = GameplayLoop::update(puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.01f, false);
    CHECK(std::ranges::count(started.sounds,
        GameplaySound::MinecartGateOpen, &GameplaySoundEvent::sound) == 0);
    CHECK(!presentation.minecarts()[0].moving);
    std::size_t gateSounds = 0;
    bool observedTravel = false;
    for (int frame = 0; frame < 100; ++frame) {
        const auto result = GameplayLoop::update(puzzle, session, presentation, {}, 0.01f, false);
        gateSounds += static_cast<std::size_t>(std::ranges::count(
            result.sounds, GameplaySound::MinecartGateOpen, &GameplaySoundEvent::sound));
        for (const auto& sound : result.sounds) {
            if (sound.sound != GameplaySound::MinecartGateOpen) continue;
            CHECK(sound.source.position == Vec3({ 3, 0, 1 }));
            CHECK(sound.source.entity == presentation.minecarts()[0].target);
            CHECK(sound.source.material == SoundMaterial::Metal);
        }
        observedTravel |= presentation.minecarts()[0].moving;
    }
    CHECK(gateSounds == 1);
    CHECK(observedTravel);
    CHECK(!presentation.minecarts()[0].moving);
    CHECK(session.state().minecarts[0].cell == GridPosition3({ 4, 0, 1 }));
}

void testButtonMinecartAnimatesRiderRepeatedPulsesAndUndo()
{
    TEST("buttonMinecartAnimatesRiderRepeatedPulsesAndUndo");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "Q M-g_" }, { "  K   " } },
        .plates = { { { 0, 0, 1 }, TileType::Button },
                    { { 2, 0, 1 }, TileType::RailStopEastWest },
                    { { 4, 0, 1 }, TileType::RailStraightEastWest } },
        .minecarts = { { .cell = { 2, 0, 1 },
            .pressurePlates = { { 0, 0, 1 } }, .initialDirection = 1 } },
    }, "button cart and rider");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.2f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto update = [&](GameplayLoop::InputFrame input, float dt) {
        return GameplayLoop::update(puzzle, session, presentation, input, dt, false);
    };
    const auto checkRider = [&] {
        checkNear(presentation.players()[1].motion.renderPosition.x,
            presentation.minecarts()[0].renderPosition.x, "rider follows cart");
        checkNear(presentation.players()[1].motion.renderPosition.z,
            2.0f, "rider keeps elevation");
    };

    const auto started = update({ .interactPressed = true }, 0.01f);
    CHECK(std::ranges::count(started.sounds,
        GameplaySound::ButtonPress, &GameplaySoundEvent::sound) == 1);
    CHECK(std::ranges::count(started.sounds,
        GameplaySound::MinecartGateOpen, &GameplaySoundEvent::sound) == 0);
    CHECK(presentation.minecarts()[0].moving);
    CHECK(presentation.minecarts()[0].renderPosition.x > 2.0f);
    CHECK(presentation.minecarts()[0].renderPosition.x < 3.0f);
    checkRider();
    const auto beforeGate = update({}, 0.11f);
    CHECK(std::ranges::count(beforeGate.sounds,
        GameplaySound::MinecartGateOpen, &GameplaySoundEvent::sound) == 0);
    checkNear(presentation.minecarts()[0].renderPosition.x, 3.0f,
        "cart reaches intermediate rail cell");
    const auto atGate = update({}, 0.01f);
    CHECK(std::ranges::count(atGate.sounds,
        GameplaySound::MinecartGateOpen, &GameplaySoundEvent::sound) == 1);
    CHECK(presentation.minecarts()[0].moving);
    checkRider();
    const auto finished = update({}, 0.25f);
    CHECK(std::ranges::count(finished.sounds,
        GameplaySound::MinecartGateOpen, &GameplaySoundEvent::sound) == 0);
    CHECK(!presentation.minecarts()[0].moving);
    CHECK(session.state().minecarts[0].cell == GridPosition3({ 5, 0, 1 }));
    CHECK(session.state().players[1].cell == GridPosition3({ 5, 0, 2 }));

    // The same occupied button can pulse again and send the cart back.
    const auto repeated = update({ .interactPressed = true }, 0.01f);
    CHECK(std::ranges::count(repeated.sounds,
        GameplaySound::ButtonPress, &GameplaySoundEvent::sound) == 1);
    CHECK(std::ranges::count(repeated.sounds,
        GameplaySound::MinecartGateOpen, &GameplaySoundEvent::sound) == 1);
    CHECK(presentation.minecarts()[0].moving);
    CHECK(presentation.minecarts()[0].renderPosition.x < 5.0f);
    CHECK(presentation.minecarts()[0].renderPosition.x > 4.0f);
    checkRider();
    (void)update({}, 0.4f);
    CHECK(session.state().minecarts[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(session.playerMoveCount() == 0);

    const auto undone = update({ .undoPressed = true }, 0.06f);
    CHECK(onlySound(undone, GameplaySound::Undo));
    CHECK(presentation.minecarts()[0].moving);
    CHECK(presentation.minecarts()[0].renderPosition.x > 2.0f);
    CHECK(presentation.minecarts()[0].renderPosition.x < 3.0f);
    checkRider();
    CHECK(update({}, 0.4f).sounds.empty());
    CHECK(!session.moving());
    CHECK(session.state().minecarts[0].cell == GridPosition3({ 5, 0, 1 }));
    CHECK(session.state().players[1].cell == GridPosition3({ 5, 0, 2 }));
}

void testSwitchMinecartTravelUsesConfiguredStepDuration()
{
    TEST("switchMinecartTravelUsesConfiguredStepDuration");
    for (const TileType source : { TileType::Button, TileType::LeverEast }) {
        const Puzzle puzzle = Puzzle::loadFromDefinition({
            .layers = { { "......" }, { "Q M--_" } },
            .plates = { { { 0, 0, 1 }, source },
                        { { 2, 0, 1 }, TileType::RailStopEastWest } },
            .minecarts = { { .cell = { 2, 0, 1 },
                .pressurePlates = { { 0, 0, 1 } }, .initialDirection = 1 } },
        }, "switch cart speed");
        float durations[2] {};
        for (int speed = 0; speed < 2; ++speed) {
            GameplaySession session;
            session.reset(puzzle);
            session.setStepDurationSeconds(speed == 0 ? 0.2f : 0.4f);
            GameplayPresentation presentation;
            presentation.resetEntities(session.state());
            (void)GameplayLoop::update(puzzle, session, presentation,
                { .interactPressed = true }, 0.01f, false);
            CHECK(presentation.minecarts()[0].moving);
            CHECK(session.moving());
            if (!session.moving()) { continue; }
            durations[speed] = session.activeAction().durationSeconds;
            (void)GameplayLoop::update(puzzle, session, presentation, {},
                durations[speed] * 0.5f - 0.01f, false);
            CHECK(presentation.minecarts()[0].moving);
            checkNear(presentation.minecarts()[0].renderPosition.x, 3.5f,
                "switch cart halfway between stops");
            (void)GameplayLoop::update(puzzle, session, presentation, {},
                durations[speed] * 0.5f + 0.01f, false);
            CHECK(!session.moving());
            CHECK(session.state().minecarts[0].cell == GridPosition3({ 5, 0, 1 }));
        }
        checkNear(durations[1], durations[0] * 2.0f,
            "cart travel duration scales with configured step duration");
    }
}

void testWalkingIntoAStopCallsTheElevatorAndItsRider()
{
    TEST("walkingIntoAStopCallsTheElevatorAndItsRider");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "  Q   " }, { "      " }, { "    R " } },
        .plates = { { { 4, 0, 3 }, TileType::Elevator } },
        .elevators = { { .cell = { 4, 0, 3 }, .levels = { 1, 3 } } },
    }, "call elevator and rider");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.4f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    // Beside the shaft nothing happens yet.
    (void)GameplayLoop::update(puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.45f, false);
    CHECK(!session.moving());
    CHECK(session.state().elevators[0].cell == GridPosition3({ 4, 0, 3 }));
    const auto started = GameplayLoop::update(puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.2f, false);
    CHECK(std::ranges::count(started.sounds,
        GameplaySound::ButtonPress, &GameplaySoundEvent::sound) == 0);
    CHECK(presentation.elevators()[0].moving);
    CHECK(presentation.elevators()[0].renderPosition.z > 1.0f);
    CHECK(presentation.elevators()[0].renderPosition.z < 3.0f);
    checkNear(presentation.movables()[0].renderPosition.z,
        presentation.elevators()[0].renderPosition.z,
        "called elevator carries rider throughout travel");
    // The hero waits for it, and then pushes the rock off it.
    checkNear(presentation.players()[0].motion.renderPosition.x, 3.0f, "hero waits for the elevator");
    checkNear(presentation.players()[0].motion.renderPosition.z, 1.0f, "hero stays on the ground");
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 1.0f, false);
    CHECK(!session.moving());
    CHECK(!presentation.elevators()[0].moving);
    CHECK(session.state().elevators[0].cell == GridPosition3({ 4, 0, 1 }));
    CHECK(session.state().players[0].cell == GridPosition3({ 4, 0, 1 }));
    CHECK(session.state().movables[0].cell == GridPosition3({ 5, 0, 1 }));
}

void testElevatorLoopUsesPlatformMotionOnly()
{
    TEST("elevatorLoopUsesPlatformMotionOnly");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "  C =." }, { "     ." }, { "      " } },
        .elevators = { { .cell = { 4, 0, 1 }, .levels = { 1, 3 } } },
    }, "elevator audio");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    static_cast<void>(GameplayLoop::update(puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.15f, false));
    CHECK(!presentation.elevators()[0].moving);
    static_cast<void>(GameplayLoop::update(puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.15f, false));
    CHECK(!presentation.elevators()[0].moving);
    static_cast<void>(GameplayLoop::update(puzzle, session, presentation,
        { .interactPressed = true }, 0.01f, false));
    bool observedTravel = false;
    std::size_t platePresses = 0;
    std::size_t plateReleases = 0;
    for (int frame = 0; frame < 100; ++frame) {
        const auto result = GameplayLoop::update(puzzle, session, presentation, {}, 0.01f, false);
        platePresses += static_cast<std::size_t>(std::ranges::count(
            result.sounds, GameplaySound::PressurePlatePress, &GameplaySoundEvent::sound));
        plateReleases += static_cast<std::size_t>(std::ranges::count(
            result.sounds, GameplaySound::PressurePlateRelease, &GameplaySoundEvent::sound));
        observedTravel |= presentation.elevators()[0].moving;
    }
    CHECK(platePresses == 0);
    CHECK(plateReleases == 0);
    CHECK(observedTravel);
    CHECK(!presentation.elevators()[0].moving);
    CHECK(session.state().elevators[0].cell == GridPosition3({ 4, 0, 3 }));
}

void testLecternClosesWhenReaderWalksAway()
{
    TEST("lecternClosesWhenReaderWalksAway");
    const Puzzle puzzle = makePuzzle({
        { ".......", ".......", "......." },
        { "   #   ", "   CT  ", "       " },
    });
    GameplaySession session;
    session.setStepDurationSeconds(0.2f);
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto update = [&](GameplayLoop::InputFrame input, float dt = 0.01f) {
        return GameplayLoop::update(puzzle, session, presentation, input, dt, false);
    };

    (void)update({ .right = { true, true } });
    CHECK(session.readingLectern() == GridPosition3({ 4, 1, 1 }));
    CHECK(session.playerMoveCount() == 0);
    const auto before = session.snapshot();
    // Walking into the stand or a wall keeps the reading box open.
    (void)update({ .right = { false, true } }, 0.3f);
    (void)update({ .up = { true, true } }, 0.3f);
    (void)update({}, 0.3f);
    CHECK(session.readingLectern().has_value());
    CHECK(session.snapshot() == before);

    (void)update({ .left = { true, true } });
    CHECK(!session.readingLectern());
    CHECK(session.moving());
    (void)update({}, 0.3f);
    CHECK(session.state().players[0].cell == GridPosition3({ 2, 1, 1 }));
    CHECK(session.playerMoveCount() == 1);
    CHECK(session.undoCount() == 1);
    CHECK(session.inputLog() == std::vector<PlayerInput> { PlayerInput::Left });
    (void)update({ .undoPressed = true }, 0.3f);
    CHECK(session.state().players[0].cell == GridPosition3({ 3, 1, 1 }));
    CHECK(!session.readingLectern());
    CHECK(session.playerMoveCount() == 0);

    (void)update({ .right = { true, true } });
    CHECK(session.readingLectern().has_value());
    (void)update({ .left = { true, true } });
    (void)update({ .left = { false, true } }, 0.21f);
    (void)update({}, 0.3f);
    CHECK(!session.readingLectern());
    CHECK(session.state().players[0].cell == GridPosition3({ 1, 1, 1 }));
    CHECK(session.playerMoveCount() == 2);
}

void testMovingMirrorCopyDoesNotCloseReadersLectern()
{
    TEST("movingMirrorCopyDoesNotCloseReadersLectern");
    const Puzzle puzzle = makePuzzle({
        { ".......", ".......", "......." },
        { "   #   ", "   CT  ", "       " },
    });
    auto state = rules::initialState(puzzle);
    auto copy = state.players[0];
    copy.id += 1000;
    copy.cell = { 1, 1, 1 };
    state.players.push_back(copy);
    GameplaySession session;
    session.resetToState(state, state.players[0].controller);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    (void)GameplayLoop::update(puzzle, session, presentation,
        { .right = { true, true } }, 0.01f, false);
    (void)GameplayLoop::update(puzzle, session, presentation,
        { .up = { true, true } }, 0.01f, false);
    CHECK(session.readingLectern().has_value());
    CHECK(session.moving());
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.3f, false);
    CHECK(!session.moving());
    CHECK(session.readingLectern().has_value());
    CHECK(session.state().players[0].cell == GridPosition3({ 3, 1, 1 }));
    CHECK(session.state().players[1].cell == GridPosition3({ 1, 0, 1 }));
    (void)GameplayLoop::update(puzzle, session, presentation,
        { .left = { true, true } }, 0.01f, false);
    CHECK(!session.readingLectern());
}

} // namespace

void testWaterRippleStartsAtContactAndPersistsAfterCommit()
{
    TEST("waterRippleStartsAtContactAndPersistsAfterCommit");
    const Puzzle puzzle = makePuzzle({ { "..W." }, { "CR  " } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.25f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto update = [&](GameplayLoop::InputFrame input, float dt) {
        (void)GameplayLoop::update(puzzle, session, presentation, input, dt, false);
    };
    const auto ripples = [&] {
        RenderFrameData frame;
        presentation.appendWaterRippleRenderData(frame);
        return frame;
    };
    // The rock goes out over the water, and then down through its surface.
    const float entrySeconds = 0.25f + config::fallSecondsPerLayer * config::waterDepthBelowGround;
    update({ .right = { .pressed = true } }, 0.24f);
    CHECK(ripples().waterRippleCount == 0);
    update({}, 0.03f);
    CHECK(ripples().waterRippleCount == 1);
    CHECK(!session.state().movables[0].fallen);
    CHECK(rules::isUnfilledWater(puzzle, session.state(), { 2, 0, 1 }));
    update({}, 0.06f);
    CHECK(session.state().movables[0].fallen);
    const auto contact = ripples();
    CHECK(contact.waterRippleCount == 1);
    if (contact.waterRippleCount == 1) {
        CHECK(std::abs(contact.waterRipples[0].position.x - 2.5f) < 0.0001f);
        CHECK(std::abs(contact.waterRipples[0].position.y - 0.5f) < 0.0001f);
        CHECK(std::abs(contact.waterRipples[0].position.z - 0.82f) < 0.0001f);
        CHECK(std::abs(contact.waterRipples[0].ageSeconds -
            (0.33f - entrySeconds)) < 0.0001f);
    }
    update({}, 0.2f);
    CHECK(ripples().waterRippleCount == 1);
    CHECK(std::abs(ripples().waterRipples[0].ageSeconds -
        (0.53f - entrySeconds)) < 0.0001f);
    // Undo removes the entry effect and reversing the recorded motion cannot
    // emit another one. A later forward push still produces a fresh ripple.
    update({ .undoPressed = true }, 0.01f);
    CHECK(ripples().waterRippleCount == 0);
    update({}, 0.4f);
    CHECK(!session.state().movables[0].fallen);
    CHECK(ripples().waterRippleCount == 0);
    update({ .right = { .pressed = true } }, 0.35f);
    CHECK(ripples().waterRippleCount == 1);
    update({ .restartPressed = true }, 0.01f);
    CHECK(ripples().waterRippleCount == 0);
}

void testDeferredWaterEntryMatchesLongFrameCatchUp()
{
    TEST("deferredWaterEntryMatchesLongFrameCatchUp");
    const Puzzle puzzle = makePuzzle({ { "....W." }, { "CI    " } });
    const auto run = [&](bool split) {
        GameplaySession session;
        session.reset(puzzle);
        session.setStepDurationSeconds(0.25f);
        GameplayPresentation presentation;
        presentation.resetEntities(session.state());
        (void)GameplayLoop::update(puzzle, session, presentation,
            { .right = { .pressed = true } }, split ? 0.75f : 0.9f, false);
        if (split) {
            RenderFrameData pending;
            presentation.appendWaterRippleRenderData(pending);
            CHECK(pending.waterRippleCount == 0);
            (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.15f, false);
        }
        CHECK(session.state().movables[0].fallen);
        RenderFrameData frame;
        presentation.appendWaterRippleRenderData(frame);
        return frame;
    };
    const auto split = run(true);
    const auto catchUp = run(false);
    CHECK(split.waterRippleCount == 1);
    CHECK(catchUp.waterRippleCount == 1);
    const float entrySeconds = 0.75f + config::fallSecondsPerLayer * config::waterDepthBelowGround;
    CHECK(std::abs(split.waterRipples[0].ageSeconds -
        (0.9f - entrySeconds)) < 0.0001f);
    CHECK(std::abs(split.waterRipples[0].ageSeconds -
        catchUp.waterRipples[0].ageSeconds) < 0.0001f);
}

void testSunkenRockPoseStaysLowWhileHeroesWalkOverIt()
{
    TEST("sunkenRockPoseStaysLowWhileHeroesWalkOverIt");
    for (const char rock : { 'R', '\\' }) {
        const Puzzle puzzle = makePuzzle({ { "..W." },
            { std::string("C") + rock + " #" } });
        GameplaySession session;
        session.reset(puzzle);
        session.setStepDurationSeconds(0.25f);
        GameplayPresentation presentation;
        presentation.resetEntities(session.state());
        (void)GameplayLoop::update(puzzle, session, presentation,
            { .right = { .pressed = true } }, 1.0f, true);
        CHECK(!session.moving());
        CHECK(session.state().movables[0].fallen);
        CHECK(session.state().movables[0].cell == GridPosition3({ 2, 0, 1 }));
        CHECK(std::abs(presentation.movables()[0].renderPosition.z) < 0.0001f);
        (void)GameplayLoop::update(puzzle, session, presentation,
            { .right = { .pressed = true } }, 0.3f, true);
        CHECK(session.state().players[0].cell == GridPosition3({ 2, 0, 1 }));
        CHECK(!session.state().players[0].dead && !session.state().players[0].drowned);
        CHECK(std::abs(presentation.players()[0].motion.renderPosition.z - 1.0f) < 0.0001f);
        CHECK(std::abs(presentation.movables()[0].renderPosition.z) < 0.0001f);
    }
}

void testRoundRockDrivenPadsCoastSlowlyAndStayBeforeShore()
{
    TEST("roundRockDrivenPadsCoastSlowlyAndStayBeforeShore");
    // No rider, a mounted round rock, and a hero riding a wake-driven pad.
    for (const int rider : { 0, 1, 2 }) {
        auto layers = std::vector<std::vector<std::string>> {
            { ".WWWW." }, { "Q$    " },
        };
        if (rider == 1) layers.push_back({ " \\    " });
        if (rider == 2) layers.push_back({ " Q    " });
        const Puzzle puzzle = makePuzzle(layers);
        auto initial = rules::initialState(puzzle);
        // Rock pickup and a passing rock's wake both leave this same saved
        // momentum on the pad. Exercise it with and without a rock rider.
        initial.movables[0].sliding = MoveDirection::Right;
        GameplaySession session;
        session.resetToState(initial, initial.players[0].controller);
        session.setStepDurationSeconds(0.25f);
        GameplayPresentation presentation;
        presentation.resetEntities(session.state());
        (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.4f, true);
        CHECK(std::abs(presentation.movables()[0].renderPosition.x - 1.5f) < 0.0001f);
        if (rider == 1) {
            CHECK(std::abs(presentation.movables()[1].renderPosition.x - 1.5f) < 0.0001f);
        }
        if (rider == 2) {
            CHECK(std::abs(presentation.players()[1].motion.renderPosition.x - 1.5f) < 0.0001f);
        }
        (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.4f, true);
        CHECK(std::abs(presentation.movables()[0].renderPosition.x - 2.0f) < 0.0001f);
        (void)GameplayLoop::update(puzzle, session, presentation, {}, 3.0f, true);
        CHECK(!session.moving());
        CHECK(session.state().movables[0].cell == GridPosition3({ 4, 0, 1 }));
        CHECK(!session.state().movables[0].sliding);
        CHECK(!session.state().movables[0].fallen);
        if (rider == 1) {
            CHECK(session.state().movables[1].cell == GridPosition3({ 4, 0, 1 }));
            CHECK(!session.state().movables[1].fallen);
        }
        if (rider == 2) {
            CHECK(session.state().players[1].cell == GridPosition3({ 4, 0, 1 }));
            CHECK(!session.state().players[1].dead);
        }
    }
}

void testRoundRockSkipRingsMatchCatchUpAndClearOnUndoRestart()
{
    TEST("roundRockSkipRingsMatchCatchUpAndClearOnUndoRestart");
    const Puzzle puzzle = makePuzzle({ { "..WWWW.." }, { "C\\      " } });
    GameplaySession split;
    GameplaySession catchUp;
    split.reset(puzzle);
    catchUp.reset(puzzle);
    split.setStepDurationSeconds(0.25f);
    catchUp.setStepDurationSeconds(0.25f);
    GameplayPresentation splitPresentation;
    GameplayPresentation catchUpPresentation;
    splitPresentation.resetEntities(split.state());
    catchUpPresentation.resetEntities(catchUp.state());
    const auto ripples = [](const GameplayPresentation& presentation) {
        RenderFrameData frame;
        presentation.appendWaterRippleRenderData(frame);
        return frame;
    };
    (void)GameplayLoop::update(puzzle, split, splitPresentation,
        { .right = { .pressed = true } }, 0.15f, false);
    CHECK(ripples(splitPresentation).waterRippleCount == 0);
    (void)GameplayLoop::update(puzzle, split, splitPresentation, {}, 0.25f, false);
    (void)GameplayLoop::update(puzzle, catchUp, catchUpPresentation,
        { .right = { .pressed = true } }, 0.4f, false);
    const auto splitRings = ripples(splitPresentation);
    const auto catchUpRings = ripples(catchUpPresentation);
    CHECK(splitRings.waterRippleCount > 0);
    CHECK(splitRings.waterRippleCount == catchUpRings.waterRippleCount);
    for (std::size_t index = 0;
         index < std::min(splitRings.waterRippleCount, catchUpRings.waterRippleCount);
         ++index) {
        CHECK(std::abs(splitRings.waterRipples[index].position.x -
            catchUpRings.waterRipples[index].position.x) < 0.0001f);
        CHECK(std::abs(splitRings.waterRipples[index].ageSeconds -
            catchUpRings.waterRipples[index].ageSeconds) < 0.0001f);
    }
    CHECK(std::abs(splitPresentation.movables()[0].renderPosition.x -
        catchUpPresentation.movables()[0].renderPosition.x) < 0.0001f);
    CHECK(std::abs(splitPresentation.movables()[0].renderPosition.z -
        catchUpPresentation.movables()[0].renderPosition.z) < 0.0001f);

    (void)GameplayLoop::update(puzzle, split, splitPresentation, {}, 0.6f, false);
    CHECK(!split.moving());
    CHECK(split.state().movables[0].cell == GridPosition3({ 6, 0, 1 }));
    CHECK(!split.state().movables[0].fallen);
    CHECK(split.playerMoveCount() == 1);
    CHECK(ripples(splitPresentation).waterRippleCount > 0);
    (void)GameplayLoop::update(puzzle, split, splitPresentation,
        { .undoPressed = true }, 0.01f, false);
    CHECK(ripples(splitPresentation).waterRippleCount == 0);
    (void)GameplayLoop::update(puzzle, split, splitPresentation, {}, 1.0f, false);
    CHECK(split.state().movables[0].cell == GridPosition3({ 1, 0, 1 }));
    CHECK(ripples(splitPresentation).waterRippleCount == 0);
    (void)GameplayLoop::update(puzzle, split, splitPresentation,
        { .right = { .pressed = true } }, 1.0f, false);
    CHECK(ripples(splitPresentation).waterRippleCount > 0);
    (void)GameplayLoop::update(puzzle, split, splitPresentation,
        { .restartPressed = true }, 0.01f, false);
    CHECK(ripples(splitPresentation).waterRippleCount == 0);
}

void testRockScratchesGrowFadeAndClearWithGameplay()
{
    TEST("rockScratchesGrowFadeAndClearWithGameplay");
    const Puzzle puzzle = makePuzzle({ { "......" }, { "CR    " } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.25f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto update = [&](GameplayLoop::InputFrame input, float dt) {
        (void)GameplayLoop::update(puzzle, session, presentation, input, dt, false);
    };
    const auto scratches = [&] {
        RenderFrameData frame;
        presentation.appendRockScratchRenderData(frame);
        return frame;
    };
    update({ .right = { .pressed = true } }, 0.05f);
    auto frame = scratches();
    CHECK(frame.rockScratchCount == 1);
    if (frame.rockScratchCount == 1) {
        CHECK(std::abs(frame.rockScratches[0].start.x - 1.5f) < 0.0001f);
        CHECK(std::abs(frame.rockScratches[0].end.x - 2.0f) < 0.0001f);
        CHECK(std::abs(frame.rockScratches[0].ageSeconds - 0.05f) < 0.0001f);
        CHECK(std::abs(frame.rockScratches[0].durationSeconds - 0.125f) < 0.0001f);
    }
    update({}, 0.25f);
    CHECK(!session.moving());
    CHECK(scratches().rockScratchCount == 2);
    update({ .right = { .pressed = true } }, 0.3f);
    frame = scratches();
    CHECK(frame.rockScratchCount == 4);
    if (frame.rockScratchCount == 4) {
        CHECK(frame.rockScratches[0].ageSeconds > frame.rockScratches[1].ageSeconds);
        CHECK(frame.rockScratches[1].ageSeconds > frame.rockScratches[2].ageSeconds);
        CHECK(frame.rockScratches[2].ageSeconds > frame.rockScratches[3].ageSeconds);
        CHECK(frame.rockScratches[0].pattern == frame.rockScratches[1].pattern);
        CHECK(frame.rockScratches[2].pattern == frame.rockScratches[3].pattern);
        CHECK(frame.rockScratches[0].pattern != frame.rockScratches[2].pattern);
    }
    update({}, config::rockScratchLifetimeSeconds - 0.4f);
    frame = scratches();
    CHECK(frame.rockScratchCount == 3);
    if (frame.rockScratchCount == 3) {
        CHECK(std::abs(frame.rockScratches[0].start.x - 2.0f) < 0.0001f);
    }
    update({ .undoPressed = true }, 0.01f);
    CHECK(scratches().rockScratchCount == 0);
    update({}, 0.3f);
    CHECK(scratches().rockScratchCount == 0);
    update({ .right = { .pressed = true } }, 0.3f);
    CHECK(scratches().rockScratchCount == 2);
    update({ .restartPressed = true }, 0.01f);
    CHECK(scratches().rockScratchCount == 0);
    update({}, 0.3f);
    update({ .right = { .pressed = true } }, 0.3f);
    CHECK(scratches().rockScratchCount == 2);
    presentation.resetEntities(session.state());
    CHECK(scratches().rockScratchCount == 0);
}

void testRockScratchTimingMatchesLongFrameCatchUp()
{
    TEST("rockScratchTimingMatchesLongFrameCatchUp");
    const Puzzle puzzle = makePuzzle({ { "....." }, { "CR   " } });
    const auto run = [&](bool split) {
        GameplaySession session;
        session.reset(puzzle);
        session.setStepDurationSeconds(0.25f);
        GameplayPresentation presentation;
        presentation.resetEntities(session.state());
        (void)GameplayLoop::update(puzzle, session, presentation,
            { .right = { .pressed = true } }, split ? 0.1f : 0.4f, false);
        if (split) {
            (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.3f, false);
        }
        RenderFrameData frame;
        presentation.appendRockScratchRenderData(frame);
        return frame;
    };
    const auto split = run(true);
    const auto catchUp = run(false);
    CHECK(split.rockScratchCount == 2);
    CHECK(catchUp.rockScratchCount == split.rockScratchCount);
    for (std::size_t index = 0;
         index < std::min(split.rockScratchCount, catchUp.rockScratchCount); ++index) {
        CHECK(std::abs(split.rockScratches[index].ageSeconds -
            catchUp.rockScratches[index].ageSeconds) < 0.0001f);
    }
}

void testPulledRockLeavesScratchesInMovementOrder()
{
    TEST("pulledRockLeavesScratchesInMovementOrder");
    // Thief is the hero with the existing compulsory trailing-unit pull.
    const Puzzle puzzle = makePuzzle({ { "....." }, { "RU   " } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.25f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto update = [&](GameplayLoop::InputFrame input, float dt) {
        (void)GameplayLoop::update(puzzle, session, presentation, input, dt, false);
    };
    const auto scratches = [&] {
        RenderFrameData frame;
        presentation.appendRockScratchRenderData(frame);
        return frame;
    };
    CHECK(session.state().players[0].character == CharacterType::Thief);
    update({ .right = { .pressed = true } }, 0.05f);
    CHECK(session.activeAction().playerPulling);
    CHECK(!session.activeAction().playerPushing);
    auto frame = scratches();
    CHECK(frame.rockScratchCount == 1);
    if (frame.rockScratchCount == 1) {
        CHECK(std::abs(frame.rockScratches[0].start.x - 0.5f) < 0.0001f);
        CHECK(std::abs(frame.rockScratches[0].end.x - 1.0f) < 0.0001f);
        CHECK(std::abs(frame.rockScratches[0].ageSeconds - 0.05f) < 0.0001f);
    }
    update({}, 0.25f);
    CHECK(session.state().movables[0].cell == GridPosition3({ 1, 0, 1 }));
    CHECK(scratches().rockScratchCount == 2);
    update({ .right = { .pressed = true } }, 0.3f);
    frame = scratches();
    CHECK(session.state().movables[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(frame.rockScratchCount == 4);
    if (frame.rockScratchCount == 4) {
        CHECK(frame.rockScratches[0].ageSeconds > frame.rockScratches[1].ageSeconds);
        CHECK(frame.rockScratches[1].ageSeconds > frame.rockScratches[2].ageSeconds);
        CHECK(frame.rockScratches[2].ageSeconds > frame.rockScratches[3].ageSeconds);
    }
    update({}, config::rockScratchLifetimeSeconds - 0.4f);
    frame = scratches();
    CHECK(frame.rockScratchCount == 3);
    if (frame.rockScratchCount == 3) {
        CHECK(std::abs(frame.rockScratches[0].start.x - 1.0f) < 0.0001f);
    }
    update({ .undoPressed = true }, 0.01f);
    CHECK(scratches().rockScratchCount == 0);
    update({}, 0.3f);
    CHECK(session.state().movables[0].cell == GridPosition3({ 1, 0, 1 }));
    CHECK(scratches().rockScratchCount == 0);
}

// Whether two steps to the right win, the first after `wait` frames, and whether a hero
// has died some seconds later.
struct WalkOntoEnd {
    bool won = false;
    bool died = false;
};

WalkOntoEnd walkOntoEnd(const std::string& drawing, int wait, bool draft)
{
    const Puzzle puzzle = Puzzle::loadFromDefinition(boardSketch::parse(drawing), "walk onto the goal");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    WalkOntoEnd result;
    int presses = 2;
    for (int frame = 0; frame < 600 && !result.won; ++frame) {
        GameplayLoop::InputFrame input;
        if (frame >= wait && !session.moving() && presses > 0) {
            input.right = { true, true };
            --presses;
        } else if (frame >= wait && presses > 0 && (frame - wait) % 20 == 0) {
            input.right = { true, true };
            --presses;
        }
        const auto update = GameplayLoop::update(puzzle, session, presentation, input, 1.0f / 60.0f, draft);
        result.won = update.puzzleSolved || update.draftSolved;
        result.died = result.died || rules::anyPlayerDead(session.state());
    }
    // Nobody who has won is lost when the board plays on.
    for (int frame = 0; frame < 600 && result.won; ++frame) {
        (void)GameplayLoop::update(puzzle, session, presentation, {}, 1.0f / 60.0f, true);
        result.died = result.died || rules::anyPlayerDead(session.state());
    }
    return result;
}

void testAGateThatShutsOnTheHeroIsNoWin()
{
    TEST("a hero that a gate on the goal shuts on has not won");
    for (const bool draft : { false, true }) {
        // Off the plate and into its gate with one step.
        const auto step = walkOntoEnd("key X  gate on goal\nboard\nCPX\n", 0, draft);
        CHECK(!step.won && step.died);

        // A robot rolls over the plate, so that the gate shuts a moment after the hero is in it.
        const std::string robot = "key o  robot east\nkey X  gate on goal\nboard\n#o.P...#\n########\n#C.X####\n";
        bool lost = false;
        for (int wait = 0; wait < 300; wait += 6) {
            const auto walked = walkOntoEnd(robot, wait, draft);
            CHECK(!walked.won);
            lost = lost || walked.died;
        }
        CHECK(lost);

        // One that patrols and does no harm is no reason to wait.
        const auto safe = walkOntoEnd("key o  robot east\nboard\n#o.....#\n########\n#C.E####\n", 0, draft);
        CHECK(safe.won && !safe.died);
        const auto held = walkOntoEnd("key X  gate on goal\nboard\nRP..\nC.X.\n", 0, draft);
        CHECK(!held.won && !held.died);
    }
}

// A board played frame by frame, with keys that can be held.
struct DeathBoard {
    explicit DeathBoard(const std::string& drawing)
        : puzzle(Puzzle::loadFromDefinition(boardSketch::parse(drawing), "deaths"))
    {
        session.reset(puzzle);
        presentation.resetEntities(session.state());
    }

    GameplayLoop::UpdateResult update(const GameplayLoop::InputFrame& input)
    {
        return GameplayLoop::update(puzzle, session, presentation, input, 1.0f / 60.0f, true);
    }
    // The key goes down in the first frame and stays down for all of them.
    void hold(GameplayLoop::ButtonState GameplayLoop::InputFrame::* key, int frames)
    {
        for (int frame = 0; frame < frames; ++frame) {
            GameplayLoop::InputFrame input;
            input.*key = { frame == 0, true };
            const auto result = update(input);
            swapped += result.activeHeroChanged;
        }
    }
    void press(bool GameplayLoop::InputFrame::* key)
    {
        GameplayLoop::InputFrame input;
        input.*key = true;
        swapped += update(input).activeHeroChanged;
        rest();
    }
    void rest(int frames = 240)
    {
        for (int frame = 0; frame < frames; ++frame) swapped += update({}).activeHeroChanged;
    }
    [[nodiscard]] std::size_t active() const
    {
        for (std::size_t index = 0; index < session.state().players.size(); ++index) {
            if (rules::playerControllerId(session.state(), index) == session.activeHeroController()) return index;
        }
        return session.state().players.size();
    }
    [[nodiscard]] const GameState::Player& hero(std::size_t index) const { return session.state().players[index]; }

    Puzzle puzzle;
    GameplaySession session;
    GameplayPresentation presentation;
    int swapped = 0;
};

// The first hero dies two steps to the right, beside the enemy.
const std::string besideAnEnemy = "hero thief\nkey d  druid\nkey b  bard\nboard\n"
    "########\n#C..N..#\n#......#\n#......#\n#d.....#\n#......#\n#b.....#\n########\n";

void testAnotherHeroTakesOverFromADeadOne()
{
    TEST("another hero takes over from a dead one at once, and undo gives it back");
    using Input = GameplayLoop::InputFrame;
    DeathBoard board(besideAnEnemy);
    CHECK(board.session.state().players.size() == 3);
    CHECK(board.session.nextHero() == board.hero(1).id);
    // The key is still down when the druid takes over, who must not walk with it.
    board.hold(&Input::right, 240);
    CHECK(board.hero(0).dead);
    CHECK(board.active() == 1 && board.swapped == 1);
    CHECK(board.session.nextHero() == board.hero(2).id);
    CHECK(board.hero(1).cell.x == 1);
    board.rest(1);
    board.hold(&Input::right, 5);
    board.rest();
    CHECK(board.hero(1).cell.x == 2);

    // The dead are passed over.
    board.press(&Input::cycleHeroPressed);
    CHECK(board.active() == 2 && board.session.nextHero() == board.hero(1).id);
    board.press(&Input::cycleHeroPressed);
    CHECK(board.active() == 1);

    // Whoever plays on can be saved and loaded.
    GameplaySession restored;
    CHECK(restored.restore(board.puzzle, board.session.snapshot()));
    CHECK(restored.state() == board.session.state());

    // The player has chosen the druid, and undo leaves that alone.
    board.press(&Input::undoPressed);
    board.press(&Input::undoPressed);
    CHECK(!board.hero(0).dead && board.active() == 1);

    DeathBoard undone(besideAnEnemy);
    undone.hold(&Input::right, 240);
    undone.rest(1);
    undone.press(&Input::undoPressed);
    CHECK(!undone.hero(0).dead && undone.active() == 0);
}

void testALevelRestartsWithDeadHeroes()
{
    TEST("a level restarts with one hero dead and with all of them");
    using Input = GameplayLoop::InputFrame;
    DeathBoard some(besideAnEnemy);
    const GameState start = some.session.state();
    some.hold(&Input::right, 240);
    CHECK(some.hero(0).dead);
    some.press(&Input::restartPressed);
    CHECK(some.session.state() == start && some.active() == 0);
    // The restart can be undone, and all of it is a history that loads.
    GameplaySession restored;
    CHECK(restored.restore(some.puzzle, some.session.snapshot()));
    some.press(&Input::undoPressed);
    CHECK(some.hero(0).dead && some.active() == 1);

    DeathBoard all("hero thief\nboard\n######\n#C..N#\n######\n");
    all.hold(&Input::right, 240);
    CHECK(rules::allPlayersDead(all.session.state()));
    CHECK(all.session.nextHero() == invalidEntityId && all.swapped == 0);
    const GameState dead = all.session.state();
    all.hold(&Input::left, 60);
    CHECK(all.session.state() == dead);
    all.press(&Input::restartPressed);
    CHECK(!all.hero(0).dead && all.hero(0).cell.x == 1);
}

void testActivateIsOfferedWhileItWouldDoSomething()
{
    TEST("Activate is offered while it would do something");
    using Input = GameplayLoop::InputFrame;
    // The hero is in line with the glass from its second cell on.
    DeathBoard board("hero thief\nkey m  magic mirror north-west\nboard\n"
        "########\n#......#\n#.C....#\n#......#\n#....m.#\n#......#\n########\n");
    CHECK(!board.session.offersActivate(board.puzzle));
    int steps = 0;
    for (; steps < 2; ++steps) {
        board.hold(&Input::down, 5);
        board.rest();
    }
    CHECK(board.hero(0).cell.y == 4);
    CHECK(board.session.offersActivate(board.puzzle));
    // On its way out of the line it is not.
    board.hold(&Input::up, 2);
    CHECK(board.session.moving() && !board.session.offersActivate(board.puzzle));
    board.rest();
    CHECK(!board.session.offersActivate(board.puzzle));
}

int main()
{
    testAnotherHeroTakesOverFromADeadOne();
    testALevelRestartsWithDeadHeroes();
    testActivateIsOfferedWhileItWouldDoSomething();
    testAGateThatShutsOnTheHeroIsNoWin();
    testEngineerGemInputIsSeparateFromActivate();
    testHeldPinkTeleportRejectsOnlyAfterTheSuccessfulJumpCommits();
    TEST("lecternReadingPausesWithoutSpendingAMove");
    const Puzzle bookPuzzle = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "CT R" } },
        .lecterns = { { .cell = { 1, 0, 1 }, .text = "Welcome!" } },
    }, "book");
    GameplaySession reader;
    reader.reset(bookPuzzle);
    GameplayPresentation readerPresentation;
    readerPresentation.resetEntities(reader.state());
    const GameState beforeReading = reader.state();
    (void)GameplayLoop::update(bookPuzzle, reader, readerPresentation,
        { .right = { true, true } }, .01f, false);
    CHECK(reader.readingLectern() == GridPosition3({ 1, 0, 1 }));
    CHECK(reader.state() == beforeReading);
    CHECK(reader.playerMoveCount() == 0);
    CHECK(reader.undoCount() == 0);
    CHECK(reader.inputLog().empty());
    (void)GameplayLoop::update(bookPuzzle, reader, readerPresentation,
        { .right = { true, true }, .restartPressed = true }, 1.0f, false);
    CHECK(reader.readingLectern().has_value());
    CHECK(reader.state() == beforeReading);
    (void)GameplayLoop::update(bookPuzzle, reader, readerPresentation,
        { .right = { false, true }, .dismissPressed = true }, .01f, false);
    CHECK(!reader.readingLectern());
    (void)GameplayLoop::update(bookPuzzle, reader, readerPresentation,
        { .right = { false, true } }, .01f, false);
    CHECK(!reader.readingLectern());
    (void)GameplayLoop::update(bookPuzzle, reader, readerPresentation, {}, .01f, false);
    (void)GameplayLoop::update(bookPuzzle, reader, readerPresentation,
        { .right = { true, true } }, .01f, true);
    CHECK(reader.readingLectern().has_value());
    reader.reset(bookPuzzle);
    CHECK(!reader.readingLectern());
    TEST("bufferedLecternBumpWaitsForMovement");
    const Puzzle bufferedBook = Puzzle::loadFromLayers({ { "...." }, { "C T " } }, "buffered book");
    reader.reset(bufferedBook);
    readerPresentation.resetEntities(reader.state());
    (void)GameplayLoop::update(bufferedBook, reader, readerPresentation,
        { .right = { true, true } }, .01f, false);
    CHECK(reader.moving());
    (void)GameplayLoop::update(bufferedBook, reader, readerPresentation,
        { .right = { true, false } }, .01f, false);
    CHECK(!reader.readingLectern());
    for (int i = 0; i < 50 && !reader.readingLectern(); ++i) {
        (void)GameplayLoop::update(bufferedBook, reader, readerPresentation, {}, .01f, false);
    }
    CHECK(reader.readingLectern() == GridPosition3({ 2, 0, 1 }));
    CHECK(reader.state().players[0].cell == GridPosition3({ 1, 0, 1 }));
    CHECK(reader.playerMoveCount() == 1);
    testLecternClosesWhenReaderWalksAway();
    testMovingMirrorCopyDoesNotCloseReadersLectern();
    testPressurePlateSoundsAreEdgesAndUndoIsSilent();
    testScheduledSoundRetainsItsSourceAndUndoIsSilent();
    testEveryButtonPulseHasOneSound();
    testButtonCyclesRepeatWithoutHoldingTheCapDown();
    testLeverMotionPersistsAndReversesThroughUndoAndRestart();
    testGateSoundsFollowOpenState();
    testGateClosesAudiblyOnARock();
    testRotatorSoundRequiresAnActualTurn();
    testMinecartGateSoundFollowsTheMovingCart();
    testButtonMinecartAnimatesRiderRepeatedPulsesAndUndo();
    testSwitchMinecartTravelUsesConfiguredStepDuration();
    testWalkingIntoAStopCallsTheElevatorAndItsRider();
    testElevatorLoopUsesPlatformMotionOnly();
    testPortalIceFallFiresAtStationaryHeroAndUndoesTogether();
    testPortalCrossingsReachTheLivePresentation();
    testRobotCarriesHeroWithSmoothMotionAndFrameCatchUp();
    testRobotHalfSpeedAndFreeDwellFollowSimulationTime();
    testWaterStreamCarriesPadAndRiderWhileBeltsKeepTheirSpeed();
    testWaterStreamCornersKeepTheirSpeedThroughLongFrameCatchUp();
    testOpposingDirectionsAreNeutral();
    testSimulationTimingClampsLongFrames();
    testSimulationTimingScalesOneSharedDelta();
    testSimulationTimingResetsAcrossMinimize();
    testSimulationTimingTracksOverlappingSuspensions();
    testSimulationTimingObservesTransientSuspendCycle();
    testRenderedPlayerNeverGoesBackwards();
    testChainedSlideIsDrawnTileByTile();
    testHeldMoveFollowsDirectlyBehindSlide();
    testCompletingActionPreservesConcurrentPresentation();
    testPressurePlateSlidePreservesQueuedMovementAndPresentation();
    testMoveAdvancesSessionAndPresentation();
    testMirrorInputCommitsAnInstantAction();
    testInstantMirrorActivationAnimatesPressureEdges();
    testRejectedMirrorInputDoesNotEmitActivation();
    testDruidPushAnimationAndSmokeOnCrystalChanges();
    testWitchSwapEmitsBothParticleEndpointsOnce();
    testSolvedScreenAndDraftOutcomesDiffer();
    testRestoredKnightOnEndWithCarriedRocksCompletesScreen();
    testMirrorDuplicationRequiresEveryPlayerOnAnEnd();
    testTurretShotCueWaitsForMovementToFinish();
    testPushedTurretWaitsUntilItLandsBeforeVolleyStarts();
    testFacingTurretsStartAnAmbientMutualVolley();
    testWaterRippleStartsAtContactAndPersistsAfterCommit();
    testDeferredWaterEntryMatchesLongFrameCatchUp();
    testRoundRockSkipRingsMatchCatchUpAndClearOnUndoRestart();
    testRoundRockDrivenPadsCoastSlowlyAndStayBeforeShore();
    testSunkenRockPoseStaysLowWhileHeroesWalkOverIt();
    testRockScratchesGrowFadeAndClearWithGameplay();
    testRockScratchTimingMatchesLongFrameCatchUp();
    testPulledRockLeavesScratchesInMovementOrder();

    if (failures == 0) {
        std::cout << "GameplayLoopTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "GameplayLoopTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
