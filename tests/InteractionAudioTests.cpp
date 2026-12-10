#include "TestHarness.hpp"

#include "engine/GameplayLoop.hpp"

#include <algorithm>
#include <iostream>

namespace {

using namespace sokoban;

bool onlySound(const GameplayLoop::UpdateResult& result, GameplaySound sound)
{
    return result.sounds.size() == 1 && result.sounds.front().sound == sound;
}

std::size_t count(const GameplayLoop::UpdateResult& result, GameplaySound sound)
{
    return static_cast<std::size_t>(std::ranges::count(result.sounds, sound, &GameplaySoundEvent::sound));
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

void testBlockedBumpSpeaksOnceForAHoldAndAgainForANewPress()
{
    TEST("blockedBumpSpeaksOnceForAHoldAndAgainForANewPress");
    Board board(Puzzle::loadFromLayers({ { "..." }, { "C# " } }, "blocked bump audio"));
    const auto press = board.update({ .right = { .pressed = true, .down = true } }, 0.01f);
    CHECK(onlySound(press, GameplaySound::BlockedBump));
    CHECK(board.session.state().players[0].cell == GridPosition3({ 0, 0, 1 }));
    if (!press.sounds.empty()) CHECK(press.sounds.front().source.position == Vec3({ 0.5f, 0, 1 }));
    for (int frame = 0; frame < 50; ++frame) {
        CHECK(count(board.update({ .right = { .down = true } }, 0.01f), GameplaySound::BlockedBump) == 0);
    }
    (void)board.update({}, 0.1f);
    CHECK(onlySound(board.update({ .right = { .pressed = true } }, 0.01f), GameplaySound::BlockedBump));
    // Leaning over the board's edge meets no physical obstacle.
    CHECK(count(board.update({ .left = { .pressed = true } }), GameplaySound::BlockedBump) == 0);
}

void testHeldWalkBumpsOnlyAfterArrivingAtTheWall()
{
    TEST("heldWalkBumpsOnlyAfterArrivingAtTheWall");
    Board board(Puzzle::loadFromLayers({ { "...." }, { "C # " } }, "deferred bump audio"));
    auto result = board.update({ .right = { .pressed = true, .down = true } }, 0.01f);
    CHECK(count(result, GameplaySound::BlockedBump) == 0);
    std::size_t bumps = 0;
    for (int frame = 0; frame < 80; ++frame) {
        result = board.update({ .right = { .down = true } }, 0.01f);
        const auto contacts = count(result, GameplaySound::BlockedBump);
        bumps += contacts;
        if (contacts != 0) {
            CHECK(board.session.state().players[0].cell == GridPosition3({ 1, 0, 1 }));
            CHECK(!board.presentation.players()[0].motion.moving);
        }
    }
    CHECK(bumps == 1);
}

void testHeroSelectionAcknowledgesOnlyAChangedController()
{
    TEST("heroSelectionAcknowledgesOnlyAChangedController");
    Board single(Puzzle::loadFromLayers({ { "..." }, { "C  " } }, "single hero select audio"));
    CHECK(single.update({ .cycleHeroPressed = true }).sounds.empty());
    Board multiple(Puzzle::loadFromLayers({ { "...." }, { "C K " } }, "hero select audio"));
    const auto initial = multiple.session.activeHeroController();
    const auto changed = multiple.update({ .cycleHeroPressed = true });
    CHECK(changed.activeHeroChanged);
    CHECK(onlySound(changed, GameplaySound::HeroSelect));
    CHECK(multiple.session.activeHeroController() != initial);
    CHECK(multiple.update().sounds.empty());
    const auto back = multiple.update({ .cycleHeroPressed = true });
    CHECK(onlySound(back, GameplaySound::HeroSelect));
    CHECK(multiple.session.activeHeroController() == initial);
}

void testUndoAndRestartAcknowledgeAcceptedActionsWithoutWorldOutcomes()
{
    TEST("undoAndRestartAcknowledgeAcceptedActionsWithoutWorldOutcomes");
    Board board(Puzzle::loadFromLayers({ { "...." }, { "C   " } }, "undo restart audio"));
    const auto initial = board.session.state();
    CHECK(board.update({ .undoPressed = true }).sounds.empty());
    CHECK(board.update({ .restartPressed = true }).sounds.empty());
    (void)board.update({ .right = { .pressed = true } });
    CHECK(board.session.state() != initial);
    const auto undo = board.update({ .undoPressed = true }, 0.01f);
    CHECK(onlySound(undo, GameplaySound::Undo));
    CHECK(board.update({}, 0.3f).sounds.empty());
    CHECK(board.session.state() == initial);
    CHECK(board.update({ .restartPressed = true }).sounds.empty());
    (void)board.update({ .right = { .pressed = true } });
    const auto restart = board.update({ .restartPressed = true }, 0.01f);
    CHECK(onlySound(restart, GameplaySound::Restart));
    CHECK(board.update({}, 0.3f).sounds.empty());
    CHECK(board.session.state() == initial);
}

void testBufferedUndoWaitsForAdmissionAndHeldUndoCoalescesPerFrame()
{
    TEST("bufferedUndoWaitsForAdmissionAndHeldUndoCoalescesPerFrame");
    Board buffered(Puzzle::loadFromLayers({ { "....." }, { "C    " } }, "buffered undo audio"));
    (void)buffered.update({ .right = { .pressed = true } });
    (void)buffered.update({ .right = { .pressed = true } }, 0.01f);
    CHECK(buffered.session.moving());
    CHECK(buffered.update({ .undoPressed = true }, 0.01f).sounds.empty());
    const auto accepted = buffered.update({}, 0.25f);
    CHECK(onlySound(accepted, GameplaySound::Undo));
    CHECK(buffered.session.state().players[0].cell == GridPosition3({ 1, 0, 1 }));

    Board held(Puzzle::loadFromLayers({ { "....." }, { "C    " } }, "held undo audio"));
    (void)held.update({ .right = { .pressed = true } });
    (void)held.update({ .right = { .pressed = true } });
    CHECK(held.session.undoCount() == 2);
    CHECK(onlySound(held.update({ .undoDown = true }, 0.5f), GameplaySound::Undo));
    CHECK(held.session.undoCount() == 0);
    CHECK(held.session.state().players[0].cell == GridPosition3({ 0, 0, 1 }));
    CHECK(held.update({ .undoDown = true }, 0.5f).sounds.empty());
}

void testBookEdgesRequireAnActualOpenOrCloseAndHeldInputCannotReopen()
{
    TEST("bookEdgesRequireAnActualOpenOrCloseAndHeldInputCannotReopen");
    Board board(Puzzle::loadFromDefinition({
        .layers = { { "....", "...." }, { "CT K", "    " } },
        .lecterns = { { .cell = { 1, 0, 1 }, .text = "Read this." } },
    }, "book edge audio"));
    CHECK(board.update({ .dismissPressed = true }).sounds.empty());
    const auto opened = board.update({ .right = { .pressed = true } }, 0.01f);
    CHECK(onlySound(opened, GameplaySound::BookOpen));
    CHECK(board.session.readingLectern() == GridPosition3({ 1, 0, 1 }));
    if (!opened.sounds.empty()) {
        CHECK(opened.sounds.front().source.position == Vec3({ 1, 0, 1 }));
        CHECK(opened.sounds.front().source.material == SoundMaterial::Wood);
    }
    const auto controller = board.session.activeHeroController();
    CHECK(board.update({ .undoPressed = true, .restartPressed = true, .cycleHeroPressed = true }).sounds.empty());
    CHECK(board.session.activeHeroController() == controller);
    const auto closed = board.update({ .right = { .down = true }, .dismissPressed = true });
    CHECK(onlySound(closed, GameplaySound::BookClose));
    CHECK(!board.session.readingLectern());
    CHECK(board.update({ .right = { .down = true } }, 0.3f).sounds.empty());
    CHECK(!board.session.readingLectern());
    (void)board.update();
    CHECK(onlySound(board.update({ .right = { .pressed = true } }), GameplaySound::BookOpen));
    const auto walkedAway = board.update({ .down = { .pressed = true } });
    CHECK(onlySound(walkedAway, GameplaySound::BookClose));
    CHECK(!board.session.readingLectern());
    CHECK(board.session.state().players[0].cell == GridPosition3({ 0, 1, 1 }));
    CHECK(board.update({ .dismissPressed = true }).sounds.empty());
}

void testBufferedBookOpeningDoesNotSoundWhileTheHeroIsStillWalking()
{
    TEST("bufferedBookOpeningDoesNotSoundWhileTheHeroIsStillWalking");
    Board board(Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C T " } },
        .lecterns = { { .cell = { 2, 0, 1 }, .text = "Wait until arrival." } },
    }, "buffered book audio"));
    CHECK(board.update({ .right = { .pressed = true } }, 0.01f).sounds.empty());
    CHECK(board.update({ .right = { .pressed = true } }, 0.01f).sounds.empty());
    CHECK(!board.session.readingLectern());
    const auto opened = board.update({}, 0.2f);
    CHECK(onlySound(opened, GameplaySound::BookOpen));
    CHECK(board.session.readingLectern() == GridPosition3({ 2, 0, 1 }));
    CHECK(board.session.state().players[0].cell == GridPosition3({ 1, 0, 1 }));
    CHECK(board.update({}, 0.3f).sounds.empty());
}

} // namespace

int main()
{
    try {
        testBlockedBumpSpeaksOnceForAHoldAndAgainForANewPress();
        testHeldWalkBumpsOnlyAfterArrivingAtTheWall();
        testHeroSelectionAcknowledgesOnlyAChangedController();
        testUndoAndRestartAcknowledgeAcceptedActionsWithoutWorldOutcomes();
        testBufferedUndoWaitsForAdmissionAndHeldUndoCoalescesPerFrame();
        testBookEdgesRequireAnActualOpenOrCloseAndHeldInputCannotReopen();
        testBufferedBookOpeningDoesNotSoundWhileTheHeroIsStillWalking();
    } catch (const std::exception& error) {
        std::cerr << "FAIL [" << currentTest << "]: " << error.what() << '\n';
        return 1;
    }
    std::cout << "Interaction audio: " << checks << " checks, " << failures << " failed\n";
    return failures == 0 ? 0 : 1;
}
