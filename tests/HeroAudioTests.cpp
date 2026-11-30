#include "TestHarness.hpp"

#include "engine/GameplayLoop.hpp"
#include "engine/HeroAudio.hpp"

#include <algorithm>
#include <iostream>

namespace {

using namespace sokoban;

std::size_t count(const GameplayLoop::UpdateResult& result, GameplaySound sound)
{
    return static_cast<std::size_t>(
        std::ranges::count(result.sounds, sound, &GameplaySoundEvent::sound));
}

bool onlySound(const GameplayLoop::UpdateResult& result, GameplaySound sound)
{
    return result.sounds.size() == 1 && result.sounds.front().sound == sound;
}

struct Play {
    GameplaySession session;
    GameplayPresentation presentation;
    explicit Play(const Level& level)
    {
        session.reset(level);
        session.setStepDurationSeconds(0.1f);
        presentation.resetEntities(session.state());
    }
    GameplayLoop::UpdateResult update(
        const Level& level,
        GameplayLoop::InputFrame input = { },
        float dt = 0.2f,
        bool draft = true)
    {
        return GameplayLoop::update(
            level, session, presentation, input, dt, draft);
    }
};

void testWitchExchangeIsOnceAndUndoIsSilent()
{
    TEST("witchExchangeIsOnceAndUndoIsSilent");
    const auto level =
        Level::loadFromLayers({ { "....." }, { "H  N " } }, "witch audio");
    Play play(level);
    const auto swap =
        play.update(level, { .right = { .pressed = true } }, 0.01f);
    CHECK(count(swap, GameplaySound::WitchSwap) == 1);
    CHECK(swap.witchSwapped);
    CHECK(count(play.update(level), GameplaySound::WitchSwap) == 0);
    CHECK(onlySound(play.update(level, { .undoPressed = true }, 1.0f), GameplaySound::Undo));
}

void testCrystalFormationAndReleaseFollowThePuff()
{
    TEST("crystalFormationAndReleaseFollowThePuff");
    const auto level = Level::loadFromDefinition(
        Level::parseDefinition(
            {
                "@druid {\"cell\":[0,0,1]}",
                "@layer 0",
                "...",
                "@layer 1",
                "CN ",
            },
            "crystal audio"),
        "crystal audio");
    Play play(level);
    auto first = play.update(level, { .right = { .pressed = true } }, 0.01f);
    CHECK(count(first, GameplaySound::CrystalForm) == 0);
    const auto formed = play.update(level);
    CHECK(count(formed, GameplaySound::CrystalForm) == 1);
    CHECK(formed.crystalPuffs.size() == 1);
    CHECK(count(formed, GameplaySound::HeroDeath) == 0);
    CHECK(count(formed, GameplaySound::UnitDestroyed) == 0);
    CHECK(count(play.update(level), GameplaySound::CrystalForm) == 0);
    first = play.update(level, { .right = { .pressed = true } }, 0.01f);
    CHECK(count(first, GameplaySound::CrystalRelease) == 0);
    const auto released = play.update(level, { }, 2.0f);
    CHECK(count(released, GameplaySound::CrystalRelease) == 1);
    CHECK(released.crystalPuffs.size() == 1);
}

void testWardrobeArrivalAndRestartAreDistinct()
{
    TEST("wardrobeArrivalAndRestartAreDistinct");
    const auto level =
        Level::loadFromLayers({ { "...." }, { "C+  " } }, "wardrobe audio");
    Play play(level);
    CHECK(
        count(
            play.update(level, { .right = { .pressed = true } }, 0.02f),
            GameplaySound::WardrobeChange) == 0);
    const auto changed = play.update(level);
    CHECK(count(changed, GameplaySound::WardrobeChange) == 1);
    CHECK(play.session.state().players[0].character == CharacterType::Knight);
    CHECK(onlySound(play.update(level, { .restartPressed = true }, 1.0f), GameplaySound::Restart));
    CHECK(play.session.state().players[0].character != CharacterType::Knight);
}

void testProtectionEdgesCoalesceAlliesAndStaySilentWhenUnchanged()
{
    TEST("protectionEdgesCoalesceAlliesAndStaySilentWhenUnchanged");
    const auto level = Level::loadFromLayers(
        {
            { ".....", ".....", "....." },
            { "     ", " C   ", "     " },
        },
        "protection audio");
    ActionPlan action;
    action.durationSeconds = 0.1f;
    action.before.players = {
        { .id = 1, .cell = { 1, 1, 1 }, .character = CharacterType::Cleric },
        { .id = 2, .cell = { 2, 1, 1 }, .character = CharacterType::Knight },
    };
    action.before.enemies = { { .id = 3, .cell = { 4, 1, 1 } } };
    action.after = action.before;
    action.after.enemies[0].cell = { 3, 1, 1 };
    std::vector<GameplaySoundCue> cues;
    appendHeroSoundCues(cues, level, action, { });
    CHECK(
        std::ranges::count(
            cues, GameplaySound::ProtectionOn, &GameplaySoundCue::sound) == 1);
    CHECK(
        std::ranges::count(
            cues, GameplaySound::ProtectionOff, &GameplaySoundCue::sound) == 0);
    action.before = action.after;
    cues.clear();
    appendHeroSoundCues(cues, level, action, { });
    CHECK(cues.empty());
    action.after.enemies[0].cell = { 4, 1, 1 };
    cues.clear();
    appendHeroSoundCues(cues, level, action, { });
    CHECK(
        std::ranges::count(
            cues, GameplaySound::ProtectionOff, &GameplaySoundCue::sound) == 1);
    action.reversed = true;
    cues.clear();
    appendHeroSoundCues(cues, level, action, { });
    CHECK(cues.empty());
}

void testCompletionRewardsOnlyNewForwardSolves()
{
    TEST("completionRewardsOnlyNewForwardSolves");
    const auto level =
        Level::loadFromLayers({ { ".." }, { "CE" } }, "completion audio");
    Play play(level);
    const auto solved = play.update(level, { .right = { .pressed = true } });
    CHECK(solved.draftSolved);
    CHECK(count(solved, GameplaySound::PuzzleComplete) == 1);
    const auto reward = std::ranges::find(
        solved.sounds,
        GameplaySound::PuzzleComplete,
        &GameplaySoundEvent::sound);
    CHECK(reward != solved.sounds.end() && reward->source.survivesWorldChange);
    CHECK(play.update(level).sounds.empty());
    CHECK(onlySound(play.update(level, { .undoPressed = true }, 1.0f), GameplaySound::Undo));
    CHECK(
        count(
            play.update(level, { .right = { .pressed = true } }),
            GameplaySound::PuzzleComplete) == 1);

    // A restored solved checkpoint reports completion without replaying reward.
    const auto restored = play.update(level, { }, 0.2f, false);
    CHECK(restored.screenSolved);
    CHECK(restored.sounds.empty());
}

void testTurretFireUsesTheAuthoritativeShotEvents()
{
    TEST("turretFireUsesTheAuthoritativeShotEvents");
    const auto level = Level::loadFromLayers(
        { { ".....", "....." }, { "e    ", "  C  " } }, "turret fire audio");
    Play play(level);
    const auto result = play.update(level, { .up = { .pressed = true } }, 1.0f);
    CHECK(!result.turretShots.empty());
    CHECK(
        count(result, GameplaySound::TurretFire) == result.turretShots.size());
    CHECK(count(result, GameplaySound::HeroDeath) == 1);
    CHECK(count(play.update(level), GameplaySound::TurretFire) == 0);
    CHECK(onlySound(play.update(level, { .undoPressed = true }, 1.0f), GameplaySound::Undo));
}

void testVisibleCharacterChangesWaitForLongAnimationCompletion()
{
    TEST("visibleCharacterChangesWaitForLongAnimationCompletion");
    const auto level = Level::loadFromLayers(
        { { "...." }, { "C+  " } }, "late wardrobe audio");
    ActionPlan action;
    action.durationSeconds = 0.1f;
    action.presentation.durationSeconds = 1.5f;
    action.before = rules::initialState(level);
    action.after = rules::step(level, action.before, MoveDirection::Right);
    std::vector<GameplaySoundCue> cues;
    appendHeroSoundCues(cues, level, action, { });
    const auto changed = std::ranges::find(
        cues, GameplaySound::WardrobeChange, &GameplaySoundCue::sound);
    CHECK(changed != cues.end());
    if (changed != cues.end())
        checkNear(
            changed->triggerSeconds,
            1.5f,
            "model change sound follows committed visual");
}

} // namespace

int main()
{
    try {
        testWitchExchangeIsOnceAndUndoIsSilent();
        testCrystalFormationAndReleaseFollowThePuff();
        testWardrobeArrivalAndRestartAreDistinct();
        testProtectionEdgesCoalesceAlliesAndStaySilentWhenUnchanged();
        testCompletionRewardsOnlyNewForwardSolves();
        testVisibleCharacterChangesWaitForLongAnimationCompletion();
        testTurretFireUsesTheAuthoritativeShotEvents();
    } catch (const std::exception& error) {
        std::cerr << "FAIL [" << currentTest << "]: " << error.what() << '\n';
        return 1;
    }
    std::cout << "HeroAudioTests: " << checks << " checks, " << failures
              << " failed\n";
    return failures == 0 ? 0 : 1;
}
