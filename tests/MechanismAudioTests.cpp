#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/GameplayAudioMotion.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/MechanismAudio.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace sokoban;

std::size_t count(const std::vector<GameplaySoundEvent>& sounds, GameplaySound sound)
{
    return static_cast<std::size_t>(std::ranges::count(sounds, sound, &GameplaySoundEvent::sound));
}

std::size_t count(const std::vector<GameplaySoundCue>& sounds, GameplaySound sound)
{
    return static_cast<std::size_t>(std::ranges::count(sounds, sound, &GameplaySoundCue::sound));
}

struct Board {
    Puzzle puzzle;
    GameplaySession session;
    GameplayPresentation presentation;

    explicit Board(Puzzle loaded) : puzzle(std::move(loaded))
    {
        session.reset(puzzle);
        session.setStepDurationSeconds(0.1f);
        presentation.resetEntities(session.state());
    }

    GameplayLoop::UpdateResult update(GameplayLoop::InputFrame input = {}, float dt = 0.15f)
    {
        return GameplayLoop::update(puzzle, session, presentation, input, dt, true);
    }
};

void testButtonPulseSoundsIncludeBothGateEdgesAndRotatorTurns()
{
    TEST("buttonPulseSoundsIncludeBothGateEdgesAndRotatorTurns");
    constexpr GridPosition3 button { 0, 0, 1 }, rotator { 2, 0, 1 }, gate { 5, 0, 1 };
    for (const bool startOpen : { false, true }) {
        Board board(Puzzle::loadFromDefinition({
            .layers = { { "........" }, { "C R  G  " } },
            .gates = { { .cell = gate, .pressurePlates = { button }, .startOpen = startOpen } },
            .rotators = { { .cell = rotator, .pressurePlates = { button } } },
            .plates = { { .cell = button, .tile = TileType::Button },
                { .cell = rotator, .tile = TileType::RotatorClockwise } },
        }, "button pulse mechanism audio"));
        for (int pulse = 0; pulse < 2; ++pulse) {
            const auto result = board.update({ .interactPressed = true }, 0.5f);
            CHECK(count(result.sounds, GameplaySound::ButtonPress) == 1);
            CHECK(count(result.sounds, GameplaySound::GateOpen) == 1);
            CHECK(count(result.sounds, GameplaySound::GateClose) == 1);
            CHECK(count(result.sounds, GameplaySound::RotatorTurn) == 1);
            CHECK(board.session.state().activeButtons.empty());
            CHECK(rules::isGateOpen(board.puzzle, board.session.state(), board.puzzle.gates().front()) == startOpen);
            CHECK(board.session.state().movables.front().quarterTurns == pulse + 1);
            CHECK(board.update({}, 0.5f).sounds.empty());
        }
        const auto undo = board.update({ .undoPressed = true }, 0.5f);
        CHECK(count(undo.sounds, GameplaySound::ButtonPress) == 0);
        CHECK(count(undo.sounds, GameplaySound::GateOpen) == 0);
        CHECK(count(undo.sounds, GameplaySound::GateClose) == 0);
        CHECK(count(undo.sounds, GameplaySound::RotatorTurn) == 0);
    }
}

void testGemHandlingOnAButtonDoesNotInventAPulse()
{
    TEST("gemHandlingOnAButtonDoesNotInventAPulse");
    constexpr GridPosition3 button { 1, 0, 1 };
    Puzzle::Definition definition {
        .layers = { { "...." }, { "C   " } },
        .plates = { { .cell = button, .tile = TileType::Button } },
        .character = CharacterType::Engineer,
    };
    definition.layers[1][0][1] = tileTypeToChar(TileType::Gem);
    Board board(Puzzle::loadFromDefinition(definition, "gem over button audio"));
    const auto walked = board.update({ .right = { .pressed = true } }, 0.5f);
    CHECK(count(walked.sounds, GameplaySound::ButtonPress) == 0);
    CHECK(board.session.state().players.front().cell == button);
    const auto pickedUp = board.update({ .handleGemPressed = true }, 0.5f);
    CHECK(count(pickedUp.sounds, GameplaySound::ButtonPress) == 0);
    CHECK(board.session.state().players.front().carriedGems.size() == 1);
    CHECK(board.session.state().activeButtons.empty());
    CHECK(!board.presentation.controlActivation(button));
}

void testLeversAndLocksHaveDirectionalEdgesWithoutLatchedRepetition()
{
    TEST("leversAndLocksHaveDirectionalEdgesWithoutLatchedRepetition");
    Board board(Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C  J" } },
        .lockPlates = { { .cell = { 3, 0, 1 }, .pressurePlates = { { 0, 0, 1 } } } },
        .plates = { { .cell = { 0, 0, 1 }, .tile = TileType::LeverNorth } },
    }, "lever lock audio"));
    const auto on = board.update({ .interactPressed = true }, 0.3f);
    CHECK(count(on.sounds, GameplaySound::LeverOn) == 1);
    CHECK(count(on.sounds, GameplaySound::LockEngage) == 1);
    CHECK(count(on.sounds, GameplaySound::ButtonPress) == 0);
    const auto quiet = board.update({}, 0.5f);
    CHECK(count(quiet.sounds, GameplaySound::LeverOn) == 0);
    CHECK(count(quiet.sounds, GameplaySound::LockEngage) == 0);
    const auto off = board.update({ .interactPressed = true }, 0.3f);
    CHECK(count(off.sounds, GameplaySound::LeverOff) == 1);
    CHECK(count(off.sounds, GameplaySound::LockRelease) == 1);
    const auto release = std::ranges::find(off.sounds, GameplaySound::LockRelease, &GameplaySoundEvent::sound);
    if (release != off.sounds.end()) {
        CHECK(release->source.position == Vec3({ 3, 0, 1 }));
        CHECK(release->source.material == SoundMaterial::Metal);
    }
    const auto undo = board.update({ .undoPressed = true }, 0.5f);
    CHECK(count(undo.sounds, GameplaySound::LeverOn) == 0);
    CHECK(count(undo.sounds, GameplaySound::LockEngage) == 0);
}

void testGoalsSpeakOnOccupancyEdgesAndCoalesceMultipleHeroes()
{
    TEST("goalsSpeakOnOccupancyEdgesAndCoalesceMultipleHeroes");
    Board board(Puzzle::loadFromLayers({ { "....." }, { "CE   " } }, "goal audio"));
    const auto entered = board.update({ .right = { .pressed = true } });
    CHECK(count(entered.sounds, GameplaySound::GoalEnter) == 1);
    CHECK(count(board.update({}, 0.5f).sounds, GameplaySound::GoalEnter) == 0);
    CHECK(count(board.update({ .right = { .pressed = true } }).sounds, GameplaySound::GoalLeave) == 1);

    const auto puzzle = Puzzle::loadFromLayers(
        { { "...", "..." }, { "CE ", "KE " } }, "coalesced goal audio");
    ActionPlan action;
    action.before = rules::initialState(puzzle);
    action.after = action.before;
    for (auto& player : action.after.players) ++player.cell.x;
    std::vector<GameplaySoundCue> cues;
    appendMechanismSoundCues(cues, puzzle, action, actionLegs(&puzzle, action, {}, 0.1f));
    CHECK(count(cues, GameplaySound::GoalEnter) == 1);
    action.before = action.after;
    cues.clear();
    appendMechanismSoundCues(cues, puzzle, action, actionLegs(&puzzle, action, {}, 0.1f));
    CHECK(cues.empty());
}

void testGoalsRideTheirRockWithoutSpuriousOccupancySounds()
{
    TEST("goalsRideTheirRockWithoutSpuriousOccupancySounds");
    const auto puzzle = Puzzle::loadFromLayers({
        { "....." }, { "CR   " }, { " E   " },
    }, "moving goal audio");
    ActionPlan action;
    action.before = rules::initialState(puzzle);
    action.before.players.front().cell = { 1, 0, 2 };
    action.after = action.before;
    ++action.after.movables.front().cell.x;
    ++action.after.players.front().cell.x;
    std::vector<GameplaySoundCue> cues;
    appendMechanismSoundCues(cues, puzzle, action, actionLegs(&puzzle, action, {}, 0.1f));
    CHECK(count(cues, GameplaySound::GoalEnter) == 0);
    CHECK(count(cues, GameplaySound::GoalLeave) == 0);

    action.before = action.after;
    ++action.after.players.front().cell.x;
    cues.clear();
    appendMechanismSoundCues(cues, puzzle, action, actionLegs(&puzzle, action, {}, 0.1f));
    CHECK(count(cues, GameplaySound::GoalLeave) == 1);
    const auto leave = std::ranges::find(cues, GameplaySound::GoalLeave, &GameplaySoundCue::sound);
    if (leave != cues.end()) CHECK(leave->source.position == Vec3({ 2, 0, 2 }));

    std::swap(action.before, action.after);
    cues.clear();
    appendMechanismSoundCues(cues, puzzle, action, actionLegs(&puzzle, action, {}, 0.1f));
    CHECK(count(cues, GameplaySound::GoalEnter) == 1);
    const auto enter = std::ranges::find(cues, GameplaySound::GoalEnter, &GameplaySoundCue::sound);
    if (enter != cues.end()) CHECK(enter->source.position == Vec3({ 2, 0, 2 }));
}

void testRedUnlockHasOneGateOpenSoundWithoutMovementOrBlockedFeedback()
{
    TEST("redUnlockHasOneGateOpenSoundWithoutMovementOrBlockedFeedback");
    std::vector<std::vector<std::string>> layers {
        { ".....", "....." }, { "     ", " CG  " },
    };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterRedSouth);
    Board board(loadWithBeamPower({
        .layers = layers,
        .gates = { { .cell = { 2, 1, 1 }, .color = { 1, 0, 0 } } },
    }, "red gate opening audio"));
    auto first = board.update({ .right = { .pressed = true } }, 0.01f);
    std::vector<GameplaySoundEvent> sounds = first.sounds;
    CHECK(count(sounds, GameplaySound::GateOpen) == 1);
    CHECK(first.feedback.empty());
    CHECK(board.session.projectedState().players[0].cell == GridPosition3({ 1, 1, 1 }));
    for (int frame = 0; frame < 100 && board.session.moving(); ++frame) {
        auto step = board.update({}, 0.01f);
        sounds.insert(sounds.end(), step.sounds.begin(), step.sounds.end());
        CHECK(step.feedback.empty());
    }
    CHECK(board.session.state().players[0].cell == GridPosition3({ 1, 1, 1 }));
    CHECK(count(sounds, GameplaySound::GateOpen) == 1);
    CHECK(count(sounds, GameplaySound::BlockedBump) == 0);
    CHECK(count(board.update({}, 0.3f).sounds, GameplaySound::GateOpen) == 0);
    const auto entered = board.update({ .right = { .pressed = true } }, 0.3f);
    CHECK(board.session.state().players[0].cell == GridPosition3({ 2, 1, 1 }));
    CHECK(count(entered.sounds, GameplaySound::GateOpen) == 0);
    const auto back = board.update({ .undoPressed = true }, 0.3f);
    CHECK(count(back.sounds, GameplaySound::GateClose) == 0);
    const auto locked = board.update({ .undoPressed = true }, 0.3f);
    CHECK(count(locked.sounds, GameplaySound::GateClose) == 0);
    CHECK(!rules::isGateOpen(board.puzzle, board.session.state(), board.puzzle.gates()[0]));
}

void testCartTripHasOneDepartureArrivalAndRearClearGateClose()
{
    TEST("cartTripHasOneDepartureArrivalAndRearClearGateClose");
    Board board(Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "Q M-g_" } },
        .plates = { { { 0, 0, 1 }, TileType::Button },
            { { 2, 0, 1 }, TileType::RailStopEastWest },
            { { 4, 0, 1 }, TileType::RailStraightEastWest } },
        .minecarts = { { .cell = { 2, 0, 1 },
            .pressurePlates = { { 0, 0, 1 } }, .initialDirection = 1 } },
    }, "cart travel audio"));
    auto first = board.update({ .interactPressed = true }, 0.01f);
    std::vector<GameplaySoundEvent> sounds = first.sounds;
    CHECK(count(sounds, GameplaySound::MinecartDepart) == 1);
    CHECK(count(sounds, GameplaySound::MinecartArrive) == 0);
    CHECK(board.session.inFlight().size() == 1);
    if (!board.session.inFlight().empty()) {
        const auto& action = board.session.inFlight().front();
        const auto close = std::ranges::find(
            action.soundCues, GameplaySound::MinecartGateClose, &GameplaySoundCue::sound);
        CHECK(close != action.soundCues.end());
        for (const auto& motion : action.plan.presentation.motions) {
            if (motion.target.kind == EntityKind::Minecart && motion.from == Vec3({ 4, 0, 1 }) &&
                close != action.soundCues.end()) {
                checkNear(close->triggerSeconds, motion.startSeconds + motion.durationSeconds * 0.5f,
                    "barrier lowers after the cart rear clears");
                CHECK(close->source.entity == motion.target);
            }
        }
    }
    for (int frame = 0; frame < 100 && board.session.moving(); ++frame) {
        const auto result = board.update({}, 0.01f);
        sounds.insert(sounds.end(), result.sounds.begin(), result.sounds.end());
    }
    CHECK(count(sounds, GameplaySound::MinecartDepart) == 1);
    CHECK(count(sounds, GameplaySound::MinecartArrive) == 1);
    CHECK(count(sounds, GameplaySound::MinecartGateOpen) == 1);
    CHECK(count(sounds, GameplaySound::MinecartGateClose) == 1);
    CHECK(board.session.state().minecarts[0].cell == GridPosition3({ 5, 0, 1 }));
    const auto quiet = board.update({}, 0.5f);
    CHECK(count(quiet.sounds, GameplaySound::MinecartArrive) == 0);
    const auto undo = board.update({ .undoPressed = true }, 0.8f);
    CHECK(count(undo.sounds, GameplaySound::MinecartDepart) == 0);
    CHECK(count(undo.sounds, GameplaySound::MinecartGateClose) == 0);
}

void testElevatorDepartureAndArrivalFollowItsActualPlatformTrack()
{
    TEST("elevatorDepartureAndArrivalFollowItsActualPlatformTrack");
    Board board(Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "   Q= " }, { "      " }, { "      " } },
        .elevators = { { .cell = { 4, 0, 1 }, .levels = { 1, 3 } } },
    }, "elevator travel audio"));
    auto sounds = board.update({ .right = { .pressed = true } }, 0.6f).sounds;
    CHECK(count(sounds, GameplaySound::ElevatorDepart) == 0);
    const auto ride = board.update({ .interactPressed = true }, 0.01f);
    sounds.insert(sounds.end(), ride.sounds.begin(), ride.sounds.end());
    for (int frame = 0; frame < 100 && board.session.moving(); ++frame) {
        const auto result = board.update({}, 0.01f);
        sounds.insert(sounds.end(), result.sounds.begin(), result.sounds.end());
    }
    CHECK(count(sounds, GameplaySound::ElevatorDepart) == 1);
    CHECK(count(sounds, GameplaySound::ElevatorArrive) == 1);
    const auto arrival = std::ranges::find(sounds, GameplaySound::ElevatorArrive, &GameplaySoundEvent::sound);
    if (arrival != sounds.end()) {
        CHECK(arrival->source.position == Vec3({ 4, 0, 3 }));
        CHECK(arrival->source.entity && arrival->source.entity->kind == EntityKind::Elevator);
    }
}

void testRobotReversalAndBardPulseRequireActualRuleOutcomes()
{
    TEST("robotReversalAndBardPulseRequireActualRuleOutcomes");
    auto layers = Puzzle::LayerRows { { "...." }, { "C   " }, { " }  " } };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterBlueWest);
    const auto board = loadWithBeamPower({ .layers = layers }, "rotator audio");
    auto before = rules::initialState(board);
    before.players[0].facing = MoveDirection::Right;
    before.players[0].abilityGrants.grant(CharacterAbility::Rotator);
    const auto preview = rules::previewActivation(board, before);
    CHECK(preview.has_value());
    if (preview) {
        std::vector<GameplaySoundCue> cues;
        const ActionPlan action = plans::fromMirrorPreview(before, *preview);
        appendMechanismSoundCues(cues, board, action, actionLegs(&board, action, {}, 0.1f));
        CHECK(count(cues, GameplaySound::RotatorTurn) == 1);
        CHECK(count(cues, GameplaySound::RobotReverse) == 0);
    }

    Board robot(Puzzle::loadFromLayers({ { "...." }, { "C }#" } }, "robot reversal audio"));
    const auto reverse = robot.update({}, 0.01f);
    CHECK(count(reverse.sounds, GameplaySound::RobotReverse) == 1);
    CHECK(count(robot.update({}, 0.1f).sounds, GameplaySound::RobotReverse) == 0);

    Board bard(Puzzle::loadFromLayers(
        { { ".....", "....." }, { " B   ", " R   " } }, "bard pulse audio"));
    CHECK(count(bard.update({ .right = { .pressed = true } }, 0.1f).sounds, GameplaySound::BardMove) == 1);
    CHECK(bard.session.state().movables[0].cell == GridPosition3({ 2, 1, 1 }));
    CHECK(count(bard.update({}, 0.3f).sounds, GameplaySound::BardMove) == 0);
    CHECK(count(bard.update({ .right = { .pressed = true } }, 0.1f).sounds, GameplaySound::BardMove) == 1);

    Board blocked(Puzzle::loadFromLayers(
        { { "....", "...." }, { " R# ", " B  " } }, "blocked bard aura audio"));
    CHECK(count(blocked.update({ .right = { .pressed = true } }).sounds, GameplaySound::BardMove) == 0);
    CHECK(blocked.session.state().players[0].cell == GridPosition3({ 2, 1, 1 }));
}

std::vector<GameplaySoundCue> mechanismCuesForPlan(const Puzzle& puzzle, plans::PlannedAction plan)
{
    GameplayPresentation presentation;
    presentation.resetEntities(plan.action.before);
    plan.action.presentation = presentation.buildActionPresentation(
        plan.action, plan.legs, &puzzle, &plan.portalTransits, 0.1f);
    std::vector<GameplaySoundCue> cues;
    appendMechanismSoundCues(cues, puzzle, plan.action,
        actionLegs(&puzzle, plan.action, plan.legs, plan.action.durationSeconds, 0.1f));
    return cues;
}

void testBardPriorityOverridesBeltAndSlideForActualMovingUnits()
{
    TEST("bardPriorityOverridesBeltAndSlideForActualMovingUnits");
    for (const char token : { 'R', 'I', 'N' }) {
        std::string units = "     ";
        units[1] = token;
        if (token != 'I') units[2] = '>';
        const auto puzzle = Puzzle::loadFromLayers({
            { ".....", ".....", ".....", "....." },
            { units, "     ", " B   ", "     " },
        }, "bard motion priority audio");
        const auto initial = rules::initialState(puzzle);
        // The first real aura pulse puts a rock/enemy onto its belt, or gives
        // an ice block normal slide momentum. The second pulse overrides it.
        const auto primed = plans::planPlayerStep(puzzle, initial, MoveDirection::Right, {}, 0.1f);
        CHECK(primed.has_value());
        if (!primed) continue;
        if (token == 'I') {
            CHECK(primed->action.after.movables[0].sliding == MoveDirection::Right);
        } else {
            const auto cell = token == 'N' ? primed->action.after.enemies[0].cell
                                          : primed->action.after.movables[0].cell;
            CHECK(rules::conveyorDirectionAt(puzzle, primed->action.after, cell) == MoveDirection::Right);
        }
        const auto moved = plans::planPlayerStep(
            puzzle, primed->action.after, MoveDirection::Down, {}, 0.1f);
        CHECK(moved.has_value());
        if (!moved) continue;
        const auto cell = token == 'N' ? moved->action.after.enemies[0].cell
                                      : moved->action.after.movables[0].cell;
        CHECK(cell == GridPosition3({ 2, 1, 1 }));
        CHECK(count(mechanismCuesForPlan(puzzle, *moved), GameplaySound::BardMove) == 1);
    }
}

void testConflictingBardsDoNotClaimAUnitsFallbackSlide()
{
    TEST("conflictingBardsDoNotClaimAUnitsFallbackSlide");
    const auto puzzle = Puzzle::loadFromLayers({
        { ".....", ".....", ".....", "....." },
        { "  I  ", " B   ", "   B ", "     " },
    }, "conflicting bard priority audio");
    auto before = rules::initialState(puzzle);
    before.players[0].sliding = MoveDirection::Right;
    before.players[1].sliding = MoveDirection::Left;
    before.movables[0].sliding = MoveDirection::Right;
    const auto after = rules::step(puzzle, before);
    CHECK(after.players[0].cell == GridPosition3({ 2, 1, 1 }));
    CHECK(after.players[1].cell == GridPosition3({ 2, 2, 1 }));
    CHECK(after.movables[0].cell == GridPosition3({ 3, 0, 1 }));
    plans::PlannedAction plan;
    plan.action = { .before = before, .after = after, .durationSeconds = 0.1f };
    plan.legs = { after };
    CHECK(count(mechanismCuesForPlan(puzzle, plan), GameplaySound::BardMove) == 0);
}

void testRobotReverseSurvivesASimultaneousLinkedQuarterTurn()
{
    TEST("robotReverseSurvivesASimultaneousLinkedQuarterTurn");
    for (const auto tile : { TileType::RotatorClockwise, TileType::RotatorCounterClockwise }) {
        const auto puzzle = Puzzle::loadFromDefinition({
            .layers = { { "....." }, { "CP}# " } },
            .rotators = { { .cell = { 2, 0, 1 }, .pressurePlates = { { 1, 0, 1 } } } },
            .plates = { { .cell = { 2, 0, 1 }, .tile = tile } },
        }, "robot reverse and rotator audio");
        const auto before = rules::initialState(puzzle);
        for (const int patrolRate : { 1, 0 }) {
            const auto after = rules::step(puzzle, before, MoveDirection::Right, { .robot = patrolRate });
            CHECK(after.movables[0].cell == before.movables[0].cell);
            GameplayPresentation presentation;
            presentation.resetEntities(before);
            ActionPlan action { .before = before, .after = after, .durationSeconds = 0.1f };
            action.presentation = presentation.buildActionPresentation(action, &puzzle);
            const auto cues = presentation.buildActionSoundCues(
                puzzle, action, actionLegs(&puzzle, action, {}, 0.1f), {});
            CHECK(count(cues, GameplaySound::RobotReverse) == static_cast<std::size_t>(patrolRate));
            CHECK(count(cues, GameplaySound::RotatorTurn) == 1);
        }
    }
}

void testLadderContactsFollowVerticalTravelAndDoNotRepeatAgainstAWall()
{
    TEST("ladderContactsFollowVerticalTravelAndDoNotRepeatAgainstAWall");
    // A wall blocks further leftward steps at the ladder's top. The board
    // edge is open air, so it cannot hold the hero in place for this check.
    Board board(Puzzle::loadFromLayers(
        { { "...." }, { "..LC" }, { "#   " } }, "ladder audio"));
    CHECK(count(board.update({ .left = { .pressed = true } }).sounds, GameplaySound::LadderStep) == 0);
    const auto climb = board.update({ .left = { .pressed = true, .down = true } }, 0.6f);
    CHECK(count(climb.sounds, GameplaySound::LadderStep) == 2);
    CHECK(board.session.state().players[0].cell == GridPosition3({ 1, 0, 2 }));
    CHECK(count(board.update({ .left = { .down = true } }, 0.5f).sounds, GameplaySound::LadderStep) == 0);
    CHECK(board.session.state().players[0].cell == GridPosition3({ 1, 0, 2 }));
    CHECK(!board.session.state().players[0].dead);
    const auto down = board.update({ .right = { .pressed = true } }, 0.6f);
    CHECK(count(down.sounds, GameplaySound::LadderStep) == 2);
    CHECK(board.session.state().players[0].cell == GridPosition3({ 2, 0, 1 }));
}

struct MovingObject {
    GameplayPresentation presentation;
    std::array<ActionScheduler::InFlight, 1> actions;

    explicit MovingObject(TileType type)
    {
        auto& action = actions[0];
        action.plan.before.movables = { { .id = 8, .type = type, .cell = { 1, 0, 1 } } };
        action.plan.after = action.plan.before;
        action.plan.after.movables[0].cell.x = 2;
        action.plan.durationSeconds = 1;
        action.plan.presentation.durationSeconds = 1;
        action.plan.presentation.motions = { {
            .target = { EntityKind::Movable, 8 }, .from = { 1, 0, 1 }, .to = { 2, 0, 1 },
            .durationSeconds = 1,
        } };
    }

    void sample(float time = 0.25f)
    {
        auto& action = actions[0];
        action.elapsedSeconds = time;
        presentation.resetEntities(action.plan.before);
        presentation.beginAction(action.plan, action.plan.before);
        presentation.seekAction(action.plan, std::max(time, 0.0f));
    }
};

void testMovementBedsRequireForwardPhysicalMotionAndTheRightSurface()
{
    TEST("movementBedsRequireForwardPhysicalMotionAndTheRightSurface");
    const auto ground = Puzzle::loadFromLayers({ { "....." }, { "C    " } }, "movement bed ground");
    const auto water = Puzzle::loadFromLayers({ { ".WWWW" }, { "C    " } }, "movement bed water");
    for (const auto type : { TileType::RobotEast, TileType::Ice, TileType::LilyPad, TileType::Rock }) {
        MovingObject object(type);
        object.sample();
        const auto state = movementLoopState(type == TileType::LilyPad ? water : ground,
            object.presentation, object.actions);
        CHECK(state.robotTravel == tileTypeIsRobot(type));
        CHECK(state.iceSlide == (type == TileType::Ice));
        CHECK(state.lilyDrift == (type == TileType::LilyPad));
        object.actions[0].silentReset = true;
        CHECK(!movementLoopState(water, object.presentation, object.actions).robotTravel);
        CHECK(!movementLoopState(water, object.presentation, object.actions).iceSlide);
        CHECK(!movementLoopState(water, object.presentation, object.actions).lilyDrift);
        object.actions[0].silentReset = false;
        object.actions[0].plan.reversed = true;
        object.sample();
        const auto reverse = movementLoopState(water, object.presentation, object.actions);
        CHECK(!reverse.robotTravel && !reverse.iceSlide && !reverse.lilyDrift);
        object.actions[0].plan.reversed = false;
        object.sample(-0.1f);
        const auto pending = movementLoopState(water, object.presentation, object.actions);
        CHECK(!pending.robotTravel && !pending.iceSlide && !pending.lilyDrift);
        object.sample(1.0f);
        const auto idle = movementLoopState(water, object.presentation, object.actions);
        CHECK(!idle.robotTravel && !idle.iceSlide && !idle.lilyDrift);
    }
    MovingObject pad(TileType::LilyPad);
    pad.sample();
    CHECK(!movementLoopState(ground, pad.presentation, pad.actions).lilyDrift);
    MovingObject carriedRobot(TileType::RobotEast);
    carriedRobot.actions[0].plan.presentation.motions.push_back({
        .target = { EntityKind::Elevator, 99 }, .from = { 1, 0, 0 }, .to = { 2, 0, 0 },
        .durationSeconds = 1,
    });
    carriedRobot.sample();
    CHECK(!movementLoopState(ground, carriedRobot.presentation, carriedRobot.actions).robotTravel);
}

} // namespace

int main()
{
    testRedUnlockHasOneGateOpenSoundWithoutMovementOrBlockedFeedback();
    testButtonPulseSoundsIncludeBothGateEdgesAndRotatorTurns();
    testGemHandlingOnAButtonDoesNotInventAPulse();
    testLeversAndLocksHaveDirectionalEdgesWithoutLatchedRepetition();
    testGoalsSpeakOnOccupancyEdgesAndCoalesceMultipleHeroes();
    testGoalsRideTheirRockWithoutSpuriousOccupancySounds();
    testCartTripHasOneDepartureArrivalAndRearClearGateClose();
    testElevatorDepartureAndArrivalFollowItsActualPlatformTrack();
    testRobotReversalAndBardPulseRequireActualRuleOutcomes();
    testBardPriorityOverridesBeltAndSlideForActualMovingUnits();
    testConflictingBardsDoNotClaimAUnitsFallbackSlide();
    testRobotReverseSurvivesASimultaneousLinkedQuarterTurn();
    testLadderContactsFollowVerticalTravelAndDoNotRepeatAgainstAWall();
    testMovementBedsRequireForwardPhysicalMotionAndTheRightSurface();
    if (failures != 0) {
        std::cerr << failures << " mechanism audio checks failed\n";
        return 1;
    }
    std::cout << "Mechanism audio: " << checks << " checks passed\n";
    return 0;
}
