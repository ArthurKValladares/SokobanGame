#include "TestAssetRoot.hpp"
#include "TestHarness.hpp"

#include "engine/ActionFeedbackConfig.hpp"
#include "engine/ActionFeedbackEffects.hpp"
#include "engine/AnimationCatalog.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/Footfalls.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/render/AnimationConfig.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace sokoban;

Level makeLevel(const std::vector<std::vector<std::string>>& layers,
    std::string_view character = {})
{
    std::vector<std::string> lines;
    if (!character.empty()) {
        lines.push_back("@character " + std::string(character));
    }
    for (std::size_t layer = 0; layer < layers.size(); ++layer) {
        lines.push_back("@layer " + std::to_string(layer));
        lines.insert(lines.end(), layers[layer].begin(), layers[layer].end());
        lines.emplace_back();
    }
    return Level::loadFromLines(lines, "action feedback test");
}

// The least a manifest may hold, around the textures given.
AssetManifest tinyManifest(std::string_view declaredTextures = {})
{
    return AssetManifest::parse(R"json({
      "format": 1,
      "textures": [)json" + std::string(declaredTextures) + R"json(],
      "models": [
        { "name": "Hero", "path": "hero.glb", "geometry": "skinned", "role": "player" },
        { "name": "Enemy", "path": "enemy.glb", "geometry": "skinned", "role": "enemy" }
      ],
      "animations": [
        { "name": "Idle", "path": "a.glb", "role": "player-idle" },
        { "name": "Move", "path": "a.glb", "role": "player-move" },
        { "name": "Push", "path": "a.glb", "role": "player-push" },
        { "name": "Pull", "path": "a.glb", "role": "player-pull" },
        { "name": "Death", "path": "a.glb", "role": "player-death" },
        { "name": "DeadIdle", "path": "a.glb", "role": "player-dead-idle" },
        { "name": "EnemyAttack", "path": "a.glb", "role": "enemy-attack" }
      ],
      "tiles": [
        { "tile": "Player", "model": "Hero" },
        { "tile": "Enemy", "model": "Enemy" }
      ]
    })json");
}

// A catalog whose walk is 0.8 seconds long and whose push is a second.
AnimationCatalog walkingCatalog(const AssetManifest& manifest)
{
    return AnimationCatalog::parse(R"json({
      "format": 2,
      "clips": [
        { "animation": "Idle", "speed": 1.0, "duration": 2.0 },
        { "animation": "Move", "speed": 1.0, "duration": 0.8 },
        { "animation": "Push", "speed": 1.0, "duration": 1.0 },
        { "animation": "Pull", "speed": 1.0, "duration": 1.0 },
        { "animation": "Death", "speed": 1.0, "duration": 1.0 },
        { "animation": "DeadIdle", "speed": 1.0, "duration": 0.0 },
        { "animation": "EnemyAttack", "speed": 1.0, "duration": 1.0 }
      ],
      "uses": [
        { "id": "player.idle", "animation": "Idle", "speed": 1.0 },
        { "id": "player.move", "animation": "Move", "speed": 1.0 },
        { "id": "player.push", "animation": "Push", "speed": 1.0 },
        { "id": "player.pull", "animation": "Pull", "speed": 1.0 },
        { "id": "player.death", "animation": "Death", "speed": 1.0 },
        { "id": "player.dead-idle", "animation": "DeadIdle", "speed": 1.0 },
        { "id": "enemy.idle", "animation": "Idle", "speed": 1.0 },
        { "id": "enemy.attack", "animation": "EnemyAttack", "speed": 1.0 },
        { "id": "mirror-preview.player-idle", "animation": "Idle", "speed": 1.0 },
        { "id": "mirror-preview.player-dead-idle", "animation": "DeadIdle", "speed": 1.0 },
        { "id": "editor.player-idle", "animation": "Idle", "speed": 1.0 },
        { "id": "editor.enemy-idle", "animation": "Idle", "speed": 1.0 },
        { "id": "thumbnail.player-idle", "animation": "Idle", "speed": 1.0 },
        { "id": "thumbnail.enemy-idle", "animation": "Idle", "speed": 1.0 }
      ]
    })json", manifest);
}

// Where a foot of these tests' heroes comes down: to its own side of the
// middle of the hero, and ahead of it.
constexpr float footAside = 0.08f;
constexpr float footAhead = 0.11f;

// Every hero walks alike: the left foot down a fifth of the way through the
// walk, which is 0.16 seconds into the catalog's clip, and the right at 0.56;
// in the push, a tenth and six tenths of the way. Nobody's pull lifts a foot.
HeroFootfalls walkingFootfalls()
{
    HeroFootfalls footfalls;
    for (const CharacterType character : { CharacterType::Lorekeeper,
             CharacterType::Rogue, CharacterType::Knight, CharacterType::Druid,
             CharacterType::Witch, CharacterType::Bard, CharacterType::Cleric,
             CharacterType::Ranger, CharacterType::CrystalDruid }) {
        footfalls.set(character, AnimationUse::PlayerMove, {
            { .left = true, .normalizedTime = 0.2f, .offset = { -footAside, footAhead } },
            { .left = false, .normalizedTime = 0.7f, .offset = { footAside, footAhead } },
        });
        footfalls.set(character, AnimationUse::PlayerPush, {
            { .left = true, .normalizedTime = 0.1f, .offset = { -footAside, footAhead } },
            { .left = false, .normalizedTime = 0.6f, .offset = { footAside, footAhead } },
        });
    }
    return footfalls;
}

// One board, its session and its presentation, stepped the way the game steps
// them. Without footfalls a walk raises nothing, which is how the tests of
// everything else keep their cues to themselves.
struct Board {
    explicit Board(Level loaded, const AnimationCatalog* catalog = nullptr,
        const HeroFootfalls* footfalls = nullptr)
        : level(std::move(loaded))
    {
        session.reset(level);
        session.setStepDurationSeconds(0.25f);
        presentation.setAnimationCatalog(catalog);
        presentation.setHeroFootfalls(footfalls);
        presentation.resetEntities(session.state());
    }

    std::vector<GameplayFeedbackCue> update(GameplayLoop::InputFrame input, float dt)
    {
        presentation.advanceClocks(dt, false);
        return GameplayLoop::update(level, session, presentation, input, dt, true).feedback;
    }

    [[nodiscard]] Vec2 bumpOffset() const
    {
        return presentation.stepBumpOffset(presentation.players()[0].motion.target.id);
    }

    [[nodiscard]] float bumpTurn() const
    {
        return presentation.stepBumpFacingOffsetRadians(
            presentation.players()[0].motion.target.id);
    }

    [[nodiscard]] AnimationUse animation() const
    {
        return presentation.players()[0].animationUse;
    }

    Level level;
    GameplaySession session;
    GameplayPresentation presentation;
};

constexpr GameplayLoop::InputFrame pressRight { .right = { .pressed = true, .down = true } };
constexpr GameplayLoop::InputFrame holdRight { .right = { .down = true } };
constexpr GameplayLoop::InputFrame pressDown { .down = { .pressed = true, .down = true } };
constexpr float frameSeconds = 1.0f / 60.0f;
constexpr float quarterTurn = std::numbers::pi_v<float> * 0.5f;

std::size_t count(const std::vector<GameplayFeedbackCue>& cues, GameplayFeedback kind)
{
    return static_cast<std::size_t>(std::ranges::count(cues, kind, &GameplayFeedbackCue::kind));
}

void testPushedStoneRaisesDustWhereItSetsOff()
{
    TEST("pushedStoneRaisesDustWhereItSetsOff");
    Board board(makeLevel({ { "......" }, { "CR    " } }));
    const auto pushed = board.update({ .right = { .pressed = true } }, 0.05f);
    CHECK(pushed.size() == 1);
    if (pushed.size() == 1) {
        CHECK(pushed[0].kind == GameplayFeedback::PushOff);
        // Under the stone, on the surface it stood on, heading its way.
        checkNear(pushed[0].position.x, 1.5f, "push dust x");
        checkNear(pushed[0].position.y, 0.5f, "push dust y");
        checkNear(pushed[0].position.z, 1.0f, "push dust z");
        CHECK(pushed[0].direction == Vec2({ 1.0f, 0.0f }));
    }
    // Once, however many frames the push takes, and nothing where it stops.
    CHECK(board.update({}, 0.1f).empty());
    CHECK(board.update({}, 0.3f).empty());
    CHECK(!board.session.moving());
    CHECK(board.session.state().movables[0].cell == GridPosition3({ 2, 0, 1 }));

    // Undo is the world running backward, and raises nothing.
    CHECK(board.update({ .undoPressed = true }, 0.05f).empty());
    CHECK(board.update({}, 0.5f).empty());
    CHECK(board.session.state().movables[0].cell == GridPosition3({ 1, 0, 1 }));

    // A long frame that swallows the whole push still delivers its dust.
    CHECK(count(board.update({ .right = { .pressed = true } }, 0.6f),
        GameplayFeedback::PushOff) == 1);
}

void testWalkingWithoutFootfallsRaisesNothing()
{
    TEST("walkingWithoutFootfallsRaisesNothing");
    // Nothing to say where a foot comes down, and so no dust for it.
    Board board(makeLevel({ { "......" }, { "C     " } }));
    CHECK(board.update({ .right = { .pressed = true } }, 0.05f).empty());
    CHECK(board.update({}, 0.3f).empty());
    CHECK(board.session.state().players[0].cell == GridPosition3({ 1, 0, 1 }));

    // The footfalls have not been read yet, as in the game's first second;
    // or they have, and there is no catalog to say how fast the clip plays;
    // or this hero's walk has none.
    const AssetManifest manifest = tinyManifest();
    const AnimationCatalog catalog = walkingCatalog(manifest);
    const HeroFootfalls unread;
    HeroFootfalls footless = walkingFootfalls();
    footless.set(CharacterType::Rogue, AnimationUse::PlayerMove, {});
    const HeroFootfalls read = walkingFootfalls();
    CHECK(unread.empty() && !footless.empty());
    const auto walksInSilence = [](const AnimationCatalog* animations,
                                    const HeroFootfalls* footfalls) {
        Board silent(makeLevel({ { "......" }, { "C     " } }), animations, footfalls);
        return silent.update({ .right = { .pressed = true } }, 0.05f).empty() &&
            silent.update({}, 0.3f).empty() &&
            silent.session.state().players[0].cell == GridPosition3({ 1, 0, 1 });
    };
    CHECK(walksInSilence(&catalog, &unread));
    CHECK(walksInSilence(nullptr, &read));
    CHECK(walksInSilence(&catalog, &footless));
    // With all three it does not, which is what the rest of these tests are
    // about.
    CHECK(!walksInSilence(&catalog, &read));
}

void testWalkingRaisesDustUnderEachFootfall()
{
    TEST("walkingRaisesDustUnderEachFootfall");
    const AssetManifest manifest = tinyManifest();
    const AnimationCatalog catalog = walkingCatalog(manifest);
    const HeroFootfalls footfalls = walkingFootfalls();
    Board board(makeLevel({ { "........." }, { "C        " } }), &catalog, &footfalls);

    // 1.6 seconds of walking at four tiles a second. The walk loops every
    // 0.8, whatever the length of a step, and its clock runs on from step to
    // step: the left foot lands at 0.16 and 0.96, the right at 0.56 and 1.36.
    struct Heard {
        int frame = 0;
        GameplayFeedbackCue cue;
    };
    std::vector<Heard> heard;
    for (int frame = 1; frame <= 96; ++frame) {
        for (const GameplayFeedbackCue& cue :
            board.update(frame == 1 ? pressRight : holdRight, frameSeconds)) {
            heard.push_back({ frame, cue });
        }
    }
    CHECK(heard.size() == 4);
    const float expectedSeconds[] { 0.16f, 0.56f, 0.96f, 1.36f };
    for (std::size_t index = 0; index < heard.size() && index < 4; ++index) {
        const GameplayFeedbackCue& cue = heard[index].cue;
        const float seconds = expectedSeconds[index];
        CHECK(cue.kind == GameplayFeedback::Footstep);
        // On the frame the clip reaches the footfall, not the one after.
        CHECK(heard[index].frame == static_cast<int>(std::ceil(seconds * 60.0f)));
        // Where the foot is on that frame, which is the one the dust is
        // first drawn on: ahead of where the hero has got to by then, not
        // of where it was when the clip said so, and to the foot's own
        // side. A hero is authored facing south with its right foot to the
        // east, so heading east its right foot is the northern one.
        const float drawnSeconds = static_cast<float>(heard[index].frame) * frameSeconds;
        CHECK(drawnSeconds > seconds + 0.002f);
        checkNear(cue.position.x,
            drawnSeconds * 4.0f + 0.5f + footAhead, "footstep x", 1.0e-4f);
        checkNear(cue.position.y,
            0.5f + (index % 2 == 0 ? 1.0f : -1.0f) * footAside, "footstep y");
        checkNear(cue.position.z, 1.0f, "footstep z");
        CHECK(cue.direction == Vec2({ 1.0f, 0.0f }));
        // Its dust leaves on the side the other foot is not.
        CHECK(cue.outward == Vec2({ 0.0f, index % 2 == 0 ? 1.0f : -1.0f }));
    }

    // Undoing a step walks it backward and raises nothing.
    std::size_t undone = 0;
    for (int frame = 0; frame < 40; ++frame) {
        undone += board.update({ .undoPressed = frame == 0 }, frameSeconds).size();
    }
    CHECK(undone == 0);
}

void testFootstepsFollowTheClipAndTheGround()
{
    TEST("footstepsFollowTheClipAndTheGround");
    const AssetManifest manifest = tinyManifest();
    AnimationCatalog catalog = walkingCatalog(manifest);
    const HeroFootfalls footfalls = walkingFootfalls();
    // Ground under columns 0 to 3 and 6 to 7, and a gap between them.
    const Level level = makeLevel({ { "....  .." }, { "C       " } });
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(&catalog);
    presentation.setHeroFootfalls(&footfalls);
    const EntityTarget hero { EntityKind::Player, 7 };
    const auto walk = [&](Vec3 from, Vec3 to, float seconds, float clipStart,
                          AnimationUse use = AnimationUse::PlayerMove) {
        GameplaySession::Action action;
        action.presentation.motions = { {
            .target = hero, .from = from, .to = to, .durationSeconds = seconds } };
        action.presentation.animations = { {
            .target = hero,
            .segments = { {
                .use = use,
                .durationSeconds = seconds,
                .clipStartSeconds = clipStart,
                .loops = true,
            } },
        } };
        action.presentation.durationSeconds = seconds;
        return action;
    };
    const auto steps = [&](const GameplaySession::Action& action) {
        std::vector<GameplayFeedbackCue> cues = presentation.buildActionFeedbackCues(level, action);
        std::erase_if(cues, [](const GameplayFeedbackCue& cue) {
            return cue.kind != GameplayFeedback::Footstep;
        });
        std::ranges::sort(cues, {}, &GameplayFeedbackCue::triggerSeconds);
        return cues;
    };

    // Three tiles in three quarters of a second, from the start of the clip.
    const GameplaySession::Action stroll =
        walk({ 0.0f, 0.0f, 1.0f }, { 3.0f, 0.0f, 1.0f }, 0.75f, 0.0f);
    auto cues = steps(stroll);
    CHECK(cues.size() == 2);
    if (cues.size() == 2) {
        checkNear(cues[0].triggerSeconds, 0.16f, "left foot");
        checkNear(cues[1].triggerSeconds, 0.56f, "right foot");
        // Ahead of the middle of the hero at that moment, where the foot is.
        checkNear(cues[1].position.x,
            0.56f * 4.0f + 0.5f + footAhead, "the right foot's place");
        // And travelling with the hero, for whoever hands the cue over late.
        for (const GameplayFeedbackCue& cue : cues) {
            checkNear(cue.velocity.x, 4.0f, "a walker's speed");
            checkNear(cue.velocity.y, 0.0f, "along its heading only");
        }
    }

    // The clip was half a second in when the walk began: the right foot is
    // the next down, and the left follows a loop after its last landing.
    cues = steps(walk({ 0.0f, 0.0f, 1.0f }, { 3.0f, 0.0f, 1.0f }, 0.75f, 0.5f));
    CHECK(cues.size() == 2);
    if (cues.size() == 2) {
        checkNear(cues[0].triggerSeconds, 0.06f, "right foot, mid-clip");
        checkNear(cues[1].triggerSeconds, 0.46f, "left foot, next loop");
        CHECK(cues[0].position.y < 0.5f && cues[1].position.y > 0.5f);
    }
    // A clock that has run backward past zero is still a place in the loop.
    cues = steps(walk({ 0.0f, 0.0f, 1.0f }, { 3.0f, 0.0f, 1.0f }, 0.75f, -0.3f));
    CHECK(cues.size() == 2);
    if (cues.size() == 2) {
        checkNear(cues[0].triggerSeconds, 0.06f, "right foot, before zero");
        checkNear(cues[1].triggerSeconds, 0.46f, "left foot, before zero");
    }

    // Played twice as fast, the clip puts feet down twice as often.
    catalog.setUseSpeed(AnimationUse::PlayerMove, 2.0f);
    cues = steps(stroll);
    CHECK(cues.size() == 4);
    if (cues.size() == 4) {
        checkNear(cues[0].triggerSeconds, 0.08f, "left foot at double speed");
        checkNear(cues[3].triggerSeconds, 0.68f, "right foot, second loop");
    }
    catalog.setUseSpeed(AnimationUse::PlayerMove, 1.0f);

    // A push walks to its own clip, and a pull that names no footfalls is
    // silent.
    cues = steps(walk({ 0.0f, 0.0f, 1.0f }, { 3.0f, 0.0f, 1.0f }, 0.75f, 0.0f,
        AnimationUse::PlayerPush));
    CHECK(cues.size() == 2);
    if (cues.size() == 2) {
        checkNear(cues[0].triggerSeconds, 0.1f, "left foot of the push");
        checkNear(cues[1].triggerSeconds, 0.6f, "right foot of the push");
    }
    CHECK(steps(walk({ 0.0f, 0.0f, 1.0f }, { 3.0f, 0.0f, 1.0f }, 0.75f, 0.0f,
        AnimationUse::PlayerPull)).empty());
    CHECK(steps(walk({ 0.0f, 0.0f, 1.0f }, { 3.0f, 0.0f, 1.0f }, 0.75f, 0.0f,
        AnimationUse::PlayerIdle)).empty());

    // Across the gap a foot comes down on nothing twice, and then on ground.
    cues = steps(walk({ 3.0f, 0.0f, 1.0f }, { 7.0f, 0.0f, 1.0f }, 1.0f, 0.0f));
    CHECK(cues.size() == 1);
    if (cues.size() == 1) {
        checkNear(cues[0].triggerSeconds, 0.96f, "the first foot back on ground");
    }

    // Off a ledge: the foot that lands before the edge raises dust up there,
    // the one that comes down in mid-air raises none.
    const Level ledge = makeLevel({ { "...." }, { "..  " }, { " C  " } });
    GameplaySession::Action drop = walk({ 1.0f, 0.0f, 2.0f }, { 2.0f, 0.0f, 1.0f }, 0.5f, 0.1f);
    cues = presentation.buildActionFeedbackCues(ledge, drop);
    CHECK(count(cues, GameplayFeedback::Footstep) == 1);
    for (const GameplayFeedbackCue& cue : cues) {
        if (cue.kind == GameplayFeedback::Footstep) {
            checkNear(cue.triggerSeconds, 0.06f, "the last step on the ledge");
            checkNear(cue.position.z, 2.0f, "on the ledge");
        }
    }

    // Thrown in an arc, carried, played once through, or running backward, a
    // hero is not walking.
    GameplaySession::Action thrown = stroll;
    thrown.presentation.motions[0].arcHeight = 0.5f;
    CHECK(steps(thrown).empty());
    GameplaySession::Action carried = stroll;
    carried.presentation.motions.push_back({
        .target = { EntityKind::Minecart, 3 },
        .from = { 0.0f, 0.0f, 1.0f },
        .to = { 3.0f, 0.0f, 1.0f },
        .durationSeconds = 0.75f,
    });
    CHECK(steps(carried).empty());
    GameplaySession::Action once = stroll;
    once.presentation.animations[0].segments[0].loops = false;
    CHECK(steps(once).empty());
    GameplaySession::Action backward = stroll;
    backward.reversed = true;
    CHECK(steps(backward).empty());

    // Only heroes have footfalls.
    GameplaySession::Action enemy = stroll;
    enemy.presentation.motions[0].target.kind = EntityKind::Enemy;
    enemy.presentation.animations[0].target.kind = EntityKind::Enemy;
    CHECK(steps(enemy).empty());

    // A foot lands ahead of the hero as it is drawn facing, not as it
    // travels. This hero faces the camera and is taken east by something
    // else: its feet come down to the south of its path, the right one on
    // the east side, and each raises its dust on its own side.
    Board board(makeLevel({ { "....  .." }, { "C       " } }), &catalog, &footfalls);
    GameplaySession::Action shoved = stroll;
    const EntityTarget standing = board.presentation.players()[0].motion.target;
    shoved.presentation.motions[0].target = standing;
    shoved.presentation.animations[0].target = standing;
    std::vector<GameplayFeedbackCue> sideways =
        board.presentation.buildActionFeedbackCues(board.level, shoved);
    std::ranges::sort(sideways, {}, &GameplayFeedbackCue::triggerSeconds);
    CHECK(sideways.size() == 2);
    if (sideways.size() == 2) {
        checkNear(sideways[0].position.x,
            0.16f * 4.0f + 0.5f - footAside, "left foot, facing south");
        checkNear(sideways[1].position.x,
            0.56f * 4.0f + 0.5f + footAside, "right foot, facing south");
        CHECK(sideways[0].outward == Vec2({ -1.0f, 0.0f }));
        CHECK(sideways[1].outward == Vec2({ 1.0f, 0.0f }));
        for (const GameplayFeedbackCue& cue : sideways) {
            checkNear(cue.position.y, 0.5f + footAhead, "ahead as it faces");
            CHECK(cue.direction == Vec2({ 1.0f, 0.0f }));
            checkNear(cue.velocity.x, 4.0f, "carried east all the same");
        }
    }
}

void testEachHeroWalksOnItsOwnFeet()
{
    TEST("eachHeroWalksOnItsOwnFeet");
    const AssetManifest manifest = tinyManifest();
    const AnimationCatalog catalog = walkingCatalog(manifest);
    // A knight's model stands further back in its tile than the others', and
    // this one's stride is its own as well.
    HeroFootfalls footfalls = walkingFootfalls();
    footfalls.set(CharacterType::Knight, AnimationUse::PlayerMove, {
        { .left = true, .normalizedTime = 0.5f, .offset = { -0.05f, 0.02f } },
    });
    const auto firstStep = [&](std::string_view character) {
        Board board(makeLevel({ { "........." }, { "C        " } }, character),
            &catalog, &footfalls);
        for (int frame = 1; frame <= 60; ++frame) {
            for (const GameplayFeedbackCue& cue :
                board.update(frame == 1 ? pressRight : holdRight, frameSeconds)) {
                return std::pair(frame, cue);
            }
        }
        return std::pair(0, GameplayFeedbackCue {});
    };
    const auto [paladinFrame, paladin] = firstStep("paladin");
    const auto [knightFrame, knight] = firstStep("knight");
    CHECK(paladinFrame == 10);
    CHECK(knightFrame == 24);
    CHECK(paladin.kind == GameplayFeedback::Footstep && knight.kind == GameplayFeedback::Footstep);
    checkNear(paladin.position.x, 10.0f * frameSeconds * 4.0f + 0.5f + footAhead,
        "a paladin's foot", 1.0e-4f);
    checkNear(knight.position.x, 24.0f * frameSeconds * 4.0f + 0.5f + 0.02f,
        "a knight's foot", 1.0e-4f);
    checkNear(paladin.position.y, 0.5f + footAside, "a paladin's left foot");
    checkNear(knight.position.y, 0.5f + 0.05f, "a knight's left foot");
}

void testStoneAndHeroLandWithDustFromADrop()
{
    TEST("stoneAndHeroLandWithDustFromADrop");
    // A ledge two cells long, one layer above the rest of the floor.
    Board board(makeLevel({ { "......" }, { "..    " }, { "CR    " } }));
    const auto started = board.update({ .right = { .pressed = true } }, 0.05f);
    CHECK(count(started, GameplayFeedback::PushOff) == 1);
    CHECK(count(started, GameplayFeedback::Landing) == 0);
    std::vector<GameplayFeedbackCue> landed;
    for (int frame = 0; frame < 40 && board.session.moving(); ++frame) {
        const auto cues = board.update({}, 1.0f / 60.0f);
        landed.insert(landed.end(), cues.begin(), cues.end());
    }
    CHECK(board.session.state().movables[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(landed.size() == 1);
    float stoneStrength = 0.0f;
    if (landed.size() == 1) {
        CHECK(landed[0].kind == GameplayFeedback::Landing);
        checkNear(landed[0].position.x, 2.5f, "landing x");
        checkNear(landed[0].position.y, 0.5f, "landing y");
        checkNear(landed[0].position.z, 1.0f, "landing z");
        stoneStrength = landed[0].strength;
        CHECK(stoneStrength > 0.5f && stoneStrength <= 1.0f);
    }

    // A hero is lighter than a stone and comes down softer.
    Board walker(makeLevel({ { "......" }, { "..    " }, { " C    " } }));
    std::vector<GameplayFeedbackCue> stepped = walker.update({ .right = { .pressed = true } }, 0.05f);
    for (int frame = 0; frame < 40 && walker.session.moving(); ++frame) {
        const auto cues = walker.update({}, 1.0f / 60.0f);
        stepped.insert(stepped.end(), cues.begin(), cues.end());
    }
    CHECK(walker.session.state().players[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(stepped.size() == 1);
    if (stepped.size() == 1) {
        CHECK(stepped[0].kind == GameplayFeedback::Landing);
        CHECK(stepped[0].strength > 0.0f && stepped[0].strength < stoneStrength);
    }
}

void testStoneSinkingInWaterRaisesNoLandingDust()
{
    TEST("stoneSinkingInWaterRaisesNoLandingDust");
    Board board(makeLevel({ { "..W..." }, { "CR    " } }));
    std::vector<GameplayFeedbackCue> cues = board.update({ .right = { .pressed = true } }, 0.05f);
    for (int frame = 0; frame < 40 && board.session.moving(); ++frame) {
        const auto more = board.update({}, 1.0f / 60.0f);
        cues.insert(cues.end(), more.begin(), more.end());
    }
    CHECK(board.session.state().movables[0].fallen);
    // It ground the earth it left, and then met water: the ripples' business.
    CHECK(count(cues, GameplayFeedback::PushOff) == 1);
    CHECK(count(cues, GameplayFeedback::Landing) == 0);
}

void testCarriedAndClimbingUnitsDoNotLand()
{
    TEST("carriedAndClimbingUnitsDoNotLand");
    const Level level = makeLevel({ { "....." }, { ".  L." }, { "C    " } });
    GameplayPresentation presentation;
    GameplaySession::Action action;
    action.before = rules::initialState(level);
    action.after = action.before;
    const EntityTarget hero { EntityKind::Player,
        resolvedEntityId(EntityKind::Player, action.before.players[0].id, 0) };
    const ActionMotionTrack drop {
        .target = hero,
        .from = { 0.0f, 0.0f, 2.0f },
        .to = { 1.0f, 0.0f, 1.0f },
        .startSeconds = 0.0f,
        .durationSeconds = 0.25f,
    };
    action.presentation.motions = { drop };
    action.presentation.durationSeconds = 0.25f;
    auto cues = presentation.buildActionFeedbackCues(level, action);
    CHECK(cues.size() == 1);
    if (cues.size() == 1) {
        CHECK(cues[0].kind == GameplayFeedback::Landing);
        checkNear(cues[0].triggerSeconds, 0.25f, "a landing is due as the drop ends");
        CHECK(cues[0].direction == Vec2({ 1.0f, 0.0f }));
    }

    // The same travel at the same times as a minecart: the hero rode it down.
    action.presentation.motions.push_back({
        .target = { EntityKind::Minecart, resolvedEntityId(EntityKind::Minecart, invalidEntityId, 0) },
        .from = { 0.0f, 0.0f, 2.0f },
        .to = { 1.0f, 0.0f, 1.0f },
        .startSeconds = 0.0f,
        .durationSeconds = 0.25f,
    });
    CHECK(presentation.buildActionFeedbackCues(level, action).empty());

    // Down onto a ladder is a climb.
    ActionMotionTrack climb = drop;
    climb.from = { 4.0f, 0.0f, 2.0f };
    climb.to = { 3.0f, 0.0f, 1.0f };
    action.presentation.motions = { climb };
    CHECK(presentation.buildActionFeedbackCues(level, action).empty());

    // Below the board, or half sunk, is no ground to raise dust from.
    ActionMotionTrack sunk = drop;
    sunk.to.z = 0.4f;
    action.presentation.motions = { sunk };
    CHECK(presentation.buildActionFeedbackCues(level, action).empty());

    // And an action running backward has no moments of its own.
    action.presentation.motions = { drop };
    action.reversed = true;
    CHECK(presentation.buildActionFeedbackCues(level, action).empty());
}

void testWalkingIntoAWallBumpsOncePerPress()
{
    TEST("walkingIntoAWallBumpsOncePerPress");
    Board board(makeLevel({ { "...." }, { "C#  " } }));
    const GameState before = board.session.state();

    const auto pressed = board.update(pressRight, 1.0f / 60.0f);
    CHECK(pressed.size() == 1);
    if (pressed.size() == 1) {
        CHECK(pressed[0].kind == GameplayFeedback::Bump);
        // Where hero and wall meet, at the hero's feet.
        checkNear(pressed[0].position.x, 1.0f, "bump x");
        checkNear(pressed[0].position.y, 0.5f, "bump y");
        checkNear(pressed[0].position.z, 1.0f, "bump z");
        CHECK(pressed[0].direction == Vec2({ 1.0f, 0.0f }));
    }

    // The hero leans toward the wall and comes back; holding the direction
    // down neither repeats the bump nor keeps it leaning.
    float furthest = 0.0f;
    std::size_t extra = 0;
    for (int frame = 0; frame < 60; ++frame) {
        extra += board.update(holdRight, 1.0f / 60.0f).size();
        const Vec2 offset = board.bumpOffset();
        CHECK(offset.x >= 0.0f && offset.y == 0.0f);
        furthest = std::max(furthest, offset.x);
    }
    CHECK(extra == 0);
    CHECK(furthest > config::actionFeedbackBumpDistance * 0.8f);
    CHECK(furthest <= config::actionFeedbackBumpDistance + 0.0001f);
    CHECK(board.bumpOffset() == Vec2());

    // Nothing happened as far as the rules can tell.
    CHECK(board.session.state() == before);
    CHECK(board.session.playerMoveCount() == 0);
    CHECK(!board.session.moving());
    checkNear(board.presentation.players()[0].motion.renderPosition.x, 0.0f,
        "a bump leaves the hero's own position alone");

    // Letting go and pressing again is a new attempt.
    CHECK(board.update({}, 1.0f / 60.0f).empty());
    CHECK(count(board.update(pressRight, 1.0f / 60.0f), GameplayFeedback::Bump) == 1);

    // Restarting takes a bump in flight with it.
    CHECK(board.bumpOffset().x >= 0.0f);
    board.presentation.resetEntities(board.session.state());
    CHECK(board.bumpOffset() == Vec2());
}

void testBlockedHeroShovesAtWhatStopsIt()
{
    TEST("blockedHeroShovesAtWhatStopsIt");
    Board board(makeLevel({ { "....", "...." }, { "C#  ", "    " } }));
    const GameState before = board.session.state();
    const uint32_t facing = board.presentation.players()[0].facingQuarterTurns;
    CHECK(board.animation() == AnimationUse::PlayerIdle);
    CHECK(board.bumpTurn() == 0.0f);

    // The hero stands facing the camera. The wall is to its right as the
    // board lies, a quarter turn anticlockwise from where it faces.
    (void)board.update(pressRight, frameSeconds);
    CHECK(board.animation() == AnimationUse::PlayerPush);
    checkNear(board.bumpTurn(), -quarterTurn, "turned to the wall at once");
    const float clipStart = board.presentation.players()[0].clipTimeSeconds;

    // It pushes for as long as the bump lasts, the clip running, and anything
    // that settles the board in the meantime leaves it pushing.
    const int bumpFrames = static_cast<int>(config::actionFeedbackBumpSeconds * 60.0f);
    for (int frame = 1; frame < bumpFrames; ++frame) {
        (void)board.update(holdRight, frameSeconds);
        CHECK(board.animation() == AnimationUse::PlayerPush);
        checkNear(board.bumpTurn(), -quarterTurn, "turned for the whole shove");
        if (frame == 4) {
            board.presentation.finishAction(board.session.state());
            CHECK(board.animation() == AnimationUse::PlayerPush);
        }
    }
    CHECK(board.presentation.players()[0].clipTimeSeconds > clipStart + 0.1f);
    CHECK(board.presentation.players()[0].animationLoops);
    CHECK(board.presentation.players()[0].animationCrossfades);

    // Then it stands again, and turns back while the push fades out of it.
    (void)board.update(holdRight, 2.0f * frameSeconds);
    CHECK(board.animation() == AnimationUse::PlayerIdle);
    CHECK(board.bumpOffset() == Vec2());
    float last = board.bumpTurn();
    CHECK(last < 0.0f && last > -quarterTurn);
    for (int frame = 0; frame < 12; ++frame) {
        (void)board.update(holdRight, frameSeconds);
        CHECK(board.bumpTurn() >= last);
        last = board.bumpTurn();
    }
    CHECK(board.bumpTurn() == 0.0f);
    CHECK(board.animation() == AnimationUse::PlayerIdle);

    // None of it was a turn as far as the rules or the hero's own facing go:
    // what a hero carries turns with those.
    CHECK(board.session.state() == before);
    CHECK(board.presentation.players()[0].facingQuarterTurns == facing);

    // A step that can be taken takes the hero out of a shove at once.
    (void)board.update(pressRight, frameSeconds);
    (void)board.update(holdRight, frameSeconds);
    CHECK(board.animation() == AnimationUse::PlayerPush);
    (void)board.update(pressDown, frameSeconds);
    CHECK(board.session.moving());
    CHECK(board.animation() == AnimationUse::PlayerMove);
    CHECK(board.bumpTurn() == 0.0f);
    CHECK(board.bumpOffset() == Vec2());
    for (int frame = 0; frame < 40; ++frame) {
        (void)board.update({}, frameSeconds);
    }
    CHECK(board.animation() == AnimationUse::PlayerIdle);
    CHECK(board.session.state().players[0].cell == GridPosition3({ 0, 1, 1 }));

    // And so does going back: the wall above is shoved at, and undo, which
    // moves the hero, ends it.
    Board rewound(makeLevel({ { "....", "...." }, { " #  ", "C   " } }));
    (void)rewound.update(pressRight, frameSeconds);
    for (int frame = 0; frame < 40; ++frame) {
        (void)rewound.update({}, frameSeconds);
    }
    const GameplayLoop::InputFrame pressUp { .up = { .pressed = true, .down = true } };
    (void)rewound.update(pressUp, frameSeconds);
    CHECK(rewound.animation() == AnimationUse::PlayerPush);
    (void)rewound.update({ .undoPressed = true }, frameSeconds);
    CHECK(rewound.session.moving());
    CHECK(rewound.bumpTurn() == 0.0f);
    CHECK(rewound.bumpOffset() == Vec2());
    for (int frame = 0; frame < 40; ++frame) {
        (void)rewound.update({}, frameSeconds);
    }
    CHECK(rewound.animation() == AnimationUse::PlayerIdle);
}

void testShoveIsDrawnOnTheHeroAlone()
{
    TEST("shoveIsDrawnOnTheHeroAlone");
    const AssetManifest manifest = tinyManifest();
    Board board(makeLevel({ { "....", "...." }, { "C#  ", "    " } }));
    PresentationSettings settings;
    const auto heroTile = [&] {
        const GameState& state = board.session.state();
        const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest, .level = board.level, .state = state,
            .projectedState = state, .presentation = board.presentation,
            .settings = settings,
        });
        const auto tile = std::ranges::find_if(frame.tiles, [](const auto& candidate) {
            return candidate.isPrimaryPlayer;
        });
        CHECK(tile != frame.tiles.end());
        return tile != frame.tiles.end() ? *tile : RenderFrameData::Tile {};
    };
    const RenderFrameData::Tile standing = heroTile();
    checkNear(standing.modelRotationOffsetRadians, 0.0f, "standing square");

    (void)board.update(pressRight, frameSeconds);
    (void)board.update(holdRight, 3.0f * frameSeconds);
    const RenderFrameData::Tile shoving = heroTile();
    // The same facing as far as anything else can tell, turned on top of it,
    // and leaning toward the wall.
    CHECK(shoving.modelRotationQuarterTurns == standing.modelRotationQuarterTurns);
    checkNear(shoving.modelRotationOffsetRadians, -quarterTurn, "drawn turned to the wall");
    CHECK(shoving.position.x > standing.position.x + 0.02f);
    checkNear(shoving.position.y, standing.position.y, "leaning straight at it");
}

void testHeldDirectionBumpsWhenTheWalkEndsAtAWall()
{
    TEST("heldDirectionBumpsWhenTheWalkEndsAtAWall");
    Board board(makeLevel({ { "....." }, { "C  # " } }));
    (void)board.update(pressRight, 1.0f / 60.0f);
    std::size_t bumps = 0;
    for (int frame = 0; frame < 150; ++frame) {
        const auto cues = board.update(holdRight, 1.0f / 60.0f);
        for (const GameplayFeedbackCue& cue : cues) {
            CHECK(cue.kind == GameplayFeedback::Bump);
            ++bumps;
            // Not before the hero has arrived in front of the wall.
            CHECK(board.session.state().players[0].cell == GridPosition3({ 2, 0, 1 }));
            CHECK(!board.presentation.players()[0].motion.moving);
            checkNear(cue.position.x, 3.0f, "the bump is against the wall");
        }
    }
    // Two and a half seconds against the wall, and one bump.
    CHECK(bumps == 1);
    CHECK(board.session.state().players[0].cell == GridPosition3({ 2, 0, 1 }));

    // It walked up to the wall, so it shoves at it without turning.
    Board walker(makeLevel({ { "....." }, { "C  # " } }));
    (void)walker.update(pressRight, frameSeconds);
    bool shoved = false;
    for (int frame = 0; frame < 60; ++frame) {
        (void)walker.update(holdRight, frameSeconds);
        CHECK(walker.bumpTurn() == 0.0f);
        shoved = shoved || (!walker.session.moving() &&
            walker.animation() == AnimationUse::PlayerPush);
    }
    CHECK(shoved);
    CHECK(walker.animation() == AnimationUse::PlayerIdle);
}

void testTurningAwayBeforeTheWallCancelsItsBump()
{
    TEST("turningAwayBeforeTheWallCancelsItsBump");
    // The wall is two steps ahead; the hero is told to turn before reaching it.
    Board board(makeLevel({ { ".....", "....." }, { "C #  ", "     " } }));
    (void)board.update(pressRight, 1.0f / 60.0f);
    std::size_t bumps = 0;
    // Held until the step toward the wall is under way, then down instead.
    for (int frame = 0; frame < 10; ++frame) {
        bumps += board.update(holdRight, 1.0f / 60.0f).size();
    }
    CHECK(board.session.moving());
    for (int frame = 0; frame < 90; ++frame) {
        bumps += board.update({ .down = { .pressed = frame == 0, .down = true } },
            1.0f / 60.0f).size();
    }
    CHECK(bumps <= 1);
    // Whatever it bumped, it was not the wall it turned away from.
    CHECK(board.session.state().players[0].cell.y == 1);
}

void testLeaningOffTheBoardRaisesNoDust()
{
    TEST("leaningOffTheBoardRaisesNoDust");
    // The board ends at the hero's left. The step cannot be taken, the hero
    // leans all the same, and there is nothing there to raise dust against.
    Board board(makeLevel({ { ".." }, { "C " } }));
    const GameState before = board.session.state();
    const GameplayLoop::InputFrame pressLeft { .left = { .pressed = true, .down = true } };
    CHECK(board.update(pressLeft, 1.0f / 60.0f).empty());
    CHECK(board.session.state() == before);
    CHECK(!board.session.moving());
    (void)board.update({ .left = { .down = true } }, 2.0f / 60.0f);
    CHECK(board.bumpOffset().x < 0.0f);
    // And nothing to shove at or turn to.
    CHECK(board.animation() == AnimationUse::PlayerIdle);
    CHECK(board.bumpTurn() == 0.0f);
}

void testSessionReportsBlockedStepsWithoutKeepingThem()
{
    TEST("sessionReportsBlockedStepsWithoutKeepingThem");
    const Level level = makeLevel({ { "...." }, { "C#  " } });
    GameplaySession session;
    session.reset(level);
    CHECK(session.takeBlockedSteps().empty());

    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(level, {}));
    auto blocked = session.takeBlockedSteps();
    CHECK(blocked.size() == 1);
    if (blocked.size() == 1) {
        CHECK(blocked[0].direction == MoveDirection::Right);
        CHECK(blocked[0].pressed);
        CHECK(blocked[0].controller == session.activeHeroController());
    }
    CHECK(session.takeBlockedSteps().empty());

    // Held, it is reported on every attempt, and a session nobody asks does
    // not pile the reports up.
    const GameplaySession::Controls held { .horizontalMove = MoveDirection::Right };
    for (int attempt = 0; attempt < 500; ++attempt) {
        CHECK(!session.tryStartNextAction(level, held));
    }
    blocked = session.takeBlockedSteps();
    CHECK(blocked.size() == 1);
    if (blocked.size() == 1) {
        CHECK(!blocked[0].pressed);
    }

    // A step that can be taken is not reported, and a reset forgets.
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(level, {}));
    session.reset(level);
    CHECK(session.takeBlockedSteps().empty());
    const Level open = makeLevel({ { "...." }, { "C   " } });
    session.reset(open);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(open, {}));
    CHECK(session.takeBlockedSteps().empty());
}

void testCuesBecomeDust(const AssetManifest& manifest)
{
    TEST("cuesBecomeDust");
    const ActionFeedbackEffects effects(manifest);
    const auto emitted = [&](GameplayFeedbackCue cue) {
        ParticleSystem particles(7U);
        effects.emit(particles, cue);
        particles.update(0.05f);
        RenderFrameData frame;
        particles.appendRenderData(frame);
        return frame;
    };
    const Vec3 at { 4.5f, 2.5f, 1.0f };
    for (const GameplayFeedback kind : { GameplayFeedback::PushOff,
             GameplayFeedback::Landing, GameplayFeedback::Bump }) {
        const RenderFrameData frame = emitted({
            .kind = kind, .position = at, .direction = { 1.0f, 0.0f } });
        CHECK(frame.particles.size() >= 4);
        for (const auto& particle : frame.particles) {
            // Dust: textured, above the ground it rose from, near its cause,
            // dimmer than white and hidden by whatever stands in front of it.
            CHECK(!particle.texture.isNone());
            CHECK(particle.position.z > at.z);
            CHECK(std::abs(particle.position.x - at.x) < 1.0f);
            CHECK(std::abs(particle.position.y - at.y) < 1.0f);
            CHECK(particle.size.x > 0.0f && particle.size.x < 1.0f);
            CHECK(particle.color.w > 0.0f && particle.color.w <= config::actionFeedbackDustOpacity);
            CHECK(!particle.drawOnTop);
            CHECK(particle.emissiveStrength <= 1.0f);
        }
    }

    // A pushed stone throws its dust back, never ahead of itself.
    {
        ParticleSystem particles(7U);
        effects.emit(particles, { .kind = GameplayFeedback::PushOff,
            .position = at, .direction = { 0.0f, -1.0f } });
        RenderFrameData early;
        particles.update(0.01f);
        particles.appendRenderData(early);
        RenderFrameData late;
        particles.update(0.3f);
        particles.appendRenderData(late);
        CHECK(early.particles.size() == late.particles.size());
        for (std::size_t index = 0;
             index < std::min(early.particles.size(), late.particles.size()); ++index) {
            CHECK(late.particles[index].position.y > early.particles[index].position.y);
            CHECK(late.particles[index].position.z > early.particles[index].position.z);
        }
    }

    // A footstep is one small puff, and none at all when it is turned off.
    {
        const RenderFrameData step = emitted({ .kind = GameplayFeedback::Footstep,
            .position = at, .direction = { 1.0f, 0.0f } });
        CHECK(step.particles.size() == 1);
        const RenderFrameData landing = emitted({ .kind = GameplayFeedback::Landing,
            .position = at, .direction = { 1.0f, 0.0f } });
        if (step.particles.size() == 1 && !landing.particles.empty()) {
            const auto& puff = step.particles.front();
            CHECK(!puff.texture.isNone() && !puff.drawOnTop);
            CHECK(puff.size.x < landing.particles.front().size.x);
            CHECK(puff.color.w > 0.0f && puff.color.w <= config::actionFeedbackDustOpacity);
            // Paler than the rest of the dust, to show at its size.
            CHECK(puff.color.x > landing.particles.front().color.x);
            CHECK(std::abs(puff.position.x - at.x) < 0.05f);
            CHECK(std::abs(puff.position.y - at.y) < 0.05f);
        }
        // It rises beside the shoe, on the side the cue names, and not in
        // the middle of it where the shoe would hide it.
        const RenderFrameData north = emitted({ .kind = GameplayFeedback::Footstep,
            .position = at, .direction = { 1.0f, 0.0f }, .outward = { 0.0f, -1.0f } });
        const RenderFrameData south = emitted({ .kind = GameplayFeedback::Footstep,
            .position = at, .direction = { 1.0f, 0.0f }, .outward = { 0.0f, 1.0f } });
        CHECK(north.particles.size() == 1);
        CHECK(south.particles.size() == 1);
        if (north.particles.size() == 1 && south.particles.size() == 1) {
            CHECK(north.particles.front().position.y < at.y - 0.025f);
            CHECK(north.particles.front().position.y > at.y - 0.08f);
            CHECK(south.particles.front().position.y > at.y + 0.025f);
            CHECK(south.particles.front().position.y < at.y + 0.08f);
        }
    }

    // A harder landing raises more.
    const std::size_t soft = emitted({ .kind = GameplayFeedback::Landing,
        .position = at, .strength = 0.3f }).particles.size();
    const std::size_t hard = emitted({ .kind = GameplayFeedback::Landing,
        .position = at, .strength = 1.0f }).particles.size();
    CHECK(hard > soft);

    // Without its textures it draws nothing rather than white squares.
    ParticleSystem particles(7U);
    ActionFeedbackEffects().emit(particles, { .kind = GameplayFeedback::Landing, .position = at });
    CHECK(particles.activeParticleCount() == 0);
}

void testDustUsesTheSpritesAManifestDeclares()
{
    TEST("dustUsesTheSpritesAManifestDeclares");
    const GameplayFeedbackCue landing {
        .kind = GameplayFeedback::Landing, .position = { 1.5f, 1.5f, 1.0f } };
    const auto textures = [&](const AssetManifest& manifest) {
        ParticleSystem particles(7U);
        ActionFeedbackEffects(manifest).emit(particles, landing);
        particles.update(0.05f);
        RenderFrameData frame;
        particles.appendRenderData(frame);
        std::vector<RenderTexture> used;
        for (const auto& particle : frame.particles) {
            if (std::ranges::find(used, particle.texture) == used.end()) {
                used.push_back(particle.texture);
            }
        }
        return used;
    };

    // A test fixture, or a manifest older than the dust, declares none of
    // its sprites, and that is no error.
    const AssetManifest bare = tinyManifest(
        R"json({ "name": "Smoke01", "path": "smoke01.png" })json");
    CHECK(textures(bare).empty());

    const AssetManifest partial = tinyManifest(R"json(
        { "name": "Smoke01", "path": "smoke01.png" },
        { "name": "DustPuff03", "path": "puff.png" })json");
    const std::vector<RenderTexture> used = textures(partial);
    CHECK(used.size() == 1);
    CHECK(!used.empty() && used.front() == partial.textureIdByName("DustPuff03"));
}

} // namespace

int main()
{
    testPushedStoneRaisesDustWhereItSetsOff();
    testWalkingWithoutFootfallsRaisesNothing();
    testWalkingRaisesDustUnderEachFootfall();
    testFootstepsFollowTheClipAndTheGround();
    testEachHeroWalksOnItsOwnFeet();
    testStoneAndHeroLandWithDustFromADrop();
    testStoneSinkingInWaterRaisesNoLandingDust();
    testCarriedAndClimbingUnitsDoNotLand();
    testWalkingIntoAWallBumpsOncePerPress();
    testBlockedHeroShovesAtWhatStopsIt();
    testShoveIsDrawnOnTheHeroAlone();
    testHeldDirectionBumpsWhenTheWalkEndsAtAWall();
    testTurningAwayBeforeTheWallCancelsItsBump();
    testLeaningOffTheBoardRaisesNoDust();
    testSessionReportsBlockedStepsWithoutKeepingThem();
    testCuesBecomeDust(AssetManifest::loadFromFile(testAssetRoot() / "manifest.json"));
    testDustUsesTheSpritesAManifestDeclares();

    if (failures == 0) {
        std::cout << "ActionFeedbackTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "ActionFeedbackTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
