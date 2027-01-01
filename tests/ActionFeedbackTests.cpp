#include "TestAssetRoot.hpp"
#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/ActionFeedbackConfig.hpp"
#include "engine/ActionFeedbackEffects.hpp"
#include "engine/AnimationCatalog.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/BeamConfig.hpp"
#include "engine/Footfalls.hpp"
#include "engine/FrameArena.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/PhysicalAudio.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/AnimationConfig.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace sokoban;

Puzzle makePuzzle(const std::vector<std::vector<std::string>>& layers,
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
    return Puzzle::loadFromLines(lines, "action feedback test");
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

// One board, its session and its presentation, stepped the way the game steps
// them.
struct Board {
    explicit Board(Puzzle loaded, const AnimationCatalog* catalog = nullptr)
        : puzzle(std::move(loaded))
    {
        session.reset(puzzle);
        session.setStepDurationSeconds(0.25f);
        presentation.setAnimationCatalog(catalog);
        presentation.resetEntities(session.state());
    }

    std::vector<GameplayFeedbackCue> update(GameplayLoop::InputFrame input, float dt)
    {
        presentation.advanceClocks(dt, false);
        return GameplayLoop::update(puzzle, session, presentation, input, dt, true).feedback;
    }

    [[nodiscard]] Vec2 bumpOffset() const
    {
        return presentation.stepBumpOffset(presentation.players()[0].motion.target.id);
    }

    [[nodiscard]] float shoveTurn() const
    {
        return presentation.shoveFacingOffsetRadians(
            presentation.players()[0].motion.target.id);
    }

    [[nodiscard]] AnimationUse animation() const
    {
        return presentation.players()[0].animationUse;
    }

    Puzzle puzzle;
    GameplaySession session;
    GameplayPresentation presentation;
};

constexpr GameplayLoop::InputFrame pressRight { .right = { .pressed = true, .down = true } };
constexpr GameplayLoop::InputFrame holdRight { .right = { .down = true } };
constexpr GameplayLoop::InputFrame pressDown { .down = { .pressed = true, .down = true } };
constexpr float frameSeconds = 1.0f / 60.0f;
constexpr float quarterTurn = std::numbers::pi_v<float> * 0.5f;

void testEngineerKeepsFacingWhenBlocked()
{
    TEST("engineerKeepsFacingWhenBlocked");
    for (const char obstacle : { '#', 'R' }) {
        std::string row = "C  ";
        row[1] = obstacle;
        Board board(makePuzzle({ { "...", "..." }, { row, "   " } }, "engineer"));
        const auto facing = board.presentation.players()[0].facingQuarterTurns;
        (void)board.update(pressRight, frameSeconds);
        CHECK(board.shoveTurn() == 0.0f);
        CHECK(board.presentation.players()[0].facingQuarterTurns == facing);
        CHECK(rules::playerFacing(board.session.state().players[0]) == MoveDirection::Down);
        (void)board.update({}, 0.3f);
        (void)board.update(pressDown, 0.3f);
        CHECK(board.session.state().players[0].cell == GridPosition3({ 0, 1, 1 }));
        CHECK(board.shoveTurn() == 0.0f);
    }
}

std::size_t count(const std::vector<GameplayFeedbackCue>& cues, GameplayFeedback kind)
{
    return static_cast<std::size_t>(std::ranges::count(cues, kind, &GameplayFeedbackCue::kind));
}

void testPushedStoneRaisesDustWhereItSetsOff()
{
    TEST("pushedStoneRaisesDustWhereItSetsOff");
    Board board(makePuzzle({ { "......" }, { "CR    " } }));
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

// The shipped manifest, catalog and heroes, read once for the tests that walk.
struct ShippedHeroes {
    explicit ShippedHeroes(const std::filesystem::path& root)
        : manifest(AssetManifest::loadFromFile(root / "manifest.json"))
        , catalog(AnimationCatalog::loadFromFile(root / "animation_catalog.json", manifest))
        , skeletons(loadHeroSkeletons(heroSkeletonSources(manifest, root)))
    {
    }

    AssetManifest manifest;
    AnimationCatalog catalog;
    HeroSkeletons skeletons;
};

// A board whose footsteps are found the way the game finds them: each frame
// stepped, its tiles built, and the tiles read.
struct Walk {
    Walk(const ShippedHeroes& shipped, Puzzle puzzle)
        : heroes(shipped)
        , board(std::move(puzzle), &shipped.catalog)
    {
        tracker.setSkeletons(shipped.skeletons);
    }

    std::vector<GameplayFeedbackCue> frame(GameplayLoop::InputFrame input)
    {
        (void)board.update(input, frameSeconds);
        const GameState projected = board.session.projectedState();
        const RenderFrameData drawn = RenderFrameBuilder::buildGameplay({
            .manifest = heroes.manifest, .puzzle = board.puzzle, .state = board.session.state(),
            .moving = board.session.moving(), .projectedState = projected,
            .presentation = board.presentation, .settings = settings,
            .animations = &heroes.catalog,
        });
        const auto tile = std::ranges::find_if(drawn.tiles, [](const auto& candidate) {
            return candidate.isPrimaryPlayer;
        });
        CHECK(tile != drawn.tiles.end());
        hero = tile != drawn.tiles.end() ? *tile : RenderFrameData::Tile {};
        heroesOnGround(board.puzzle, board.presentation, onGround);
        const std::array walking {
            heroes.catalog.animation(AnimationUse::PlayerMove),
            heroes.catalog.animation(AnimationUse::PlayerPush),
            heroes.catalog.animation(AnimationUse::PlayerPull),
        };
        arena.reset();
        const auto landed = tracker.update(drawn, onGround, walking, arena);
        return { landed.begin(), landed.end() };
    }

    // The hero's height above the floor of the board, as drawn.
    [[nodiscard]] float height() const
    {
        return board.presentation.players()[0].motion.renderPosition.z;
    }

    const ShippedHeroes& heroes;
    Board board;
    PresentationSettings settings;
    FootfallTracker tracker;
    FrameArena arena { "action feedback tests", 256 * 1024 };
    std::vector<uint64_t> onGround;
    // The hero's tile in the last frame drawn.
    RenderFrameData::Tile hero;
};

void testAWalkingHeroRaisesDustWhereItsFeetAreDrawn(const ShippedHeroes& shipped)
{
    TEST("aWalkingHeroRaisesDustWhereItsFeetAreDrawn");
    Walk walk(shipped, makePuzzle({ { "........." }, { "C        " } }, "knight"));
    const auto knight = std::ranges::find(shipped.skeletons.heroes,
        shipped.manifest.characterModel(CharacterType::Knight), &HeroSkeletons::Hero::model);
    const auto run = std::ranges::find(shipped.skeletons.clips,
        shipped.catalog.animation(AnimationUse::PlayerMove), &HeroSkeletons::Clip::animation);
    CHECK(knight != shipped.skeletons.heroes.end());
    CHECK(run != shipped.skeletons.clips.end());
    if (knight == shipped.skeletons.heroes.end() || run == shipped.skeletons.clips.end()) {
        return;
    }

    // The hero stands a moment, as a hero does before it is moved, then goes
    // five tiles east at four a second, and then nothing is held.
    struct Step {
        int frame = 0;
        GameplayFeedbackCue cue;
        RenderFrameData::Tile hero;
    };
    std::vector<Step> steps;
    const int walkFrames = 75;
    for (int frame = -10; frame < 150; ++frame) {
        const GameplayLoop::InputFrame input = frame == 0 ? pressRight
            : frame > 0 && frame < walkFrames - 1 ? holdRight : GameplayLoop::InputFrame {};
        for (const GameplayFeedbackCue& cue : walk.frame(input)) {
            steps.push_back({ frame, cue, walk.hero });
        }
    }
    CHECK(walk.board.session.state().players[0].cell == GridPosition3({ 5, 0, 1 }));
    // First the foot that pushes the hero off, as the run fades in from
    // standing. Then the run puts a foot down every 0.4 seconds: three while
    // it lasts. It ends in mid-stride with both feet off the ground, and the
    // hero sets them down one after the other as the run fades into
    // standing. Then none: a hero standing still has its feet on the ground.
    CHECK(steps.size() == 6);
    if (steps.size() != 6) {
        return;
    }
    const int fadeFrames =
        static_cast<int>(std::ceil(config::playerAnimationFadeSeconds * 60.0f));
    CHECK(steps[0].frame > 0);
    CHECK(steps[0].frame <= fadeFrames);
    CHECK(steps[1].frame > 6);
    CHECK(steps[1].frame < 14);
    CHECK(steps[2].frame - steps[1].frame == 24);
    CHECK(steps[3].frame - steps[2].frame == 24);
    for (const std::size_t index : { std::size_t { 4 }, std::size_t { 5 } }) {
        CHECK(steps[index].frame >= walkFrames);
        CHECK(steps[index].frame <= walkFrames + fadeFrames);
        // Where the hero came to rest.
        checkNear(steps[index].hero.position.x, 5.0f, "standing");
    }
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const GameplayFeedbackCue& cue = steps[index].cue;
        const RenderFrameData::Tile& hero = steps[index].hero;
        CHECK(cue.kind == GameplayFeedback::Footstep);
        // On the ground the hero walks on, under the hero as it is drawn in
        // that frame, and headed its way.
        checkNear(cue.position.z, 1.0f, "footstep z");
        CHECK(std::abs(cue.position.x - (hero.position.x + hero.size.x * 0.5f)) < 0.25f);
        CHECK(std::abs(cue.position.y - 0.5f) < 0.2f);
        checkNear(cue.direction.x, 1.0f, "headed east");
        checkNear(cue.direction.y, 0.0f, "headed east");
        // Each on its own side of the hero's path, with its dust leaving
        // that way.
        const float side = cue.position.y > 0.5f ? 1.0f : -1.0f;
        CHECK(std::abs(cue.position.y - 0.5f) > 0.02f);
        checkNear(cue.outward.x, 0.0f, "its own side");
        checkNear(cue.outward.y, side, "its own side");
        // The right pushes off, and then left, right, left as it runs:
        // heading east the left is south. And one of each as it stops.
        if (index < 4) {
            CHECK(side == (index % 2 == 0 ? -1.0f : 1.0f));
        }
    }
    CHECK(steps[4].cue.outward.y == -steps[5].cue.outward.y);
    // The second and third landings are the run and nothing else, no fade
    // in either, so the bone can be found again from the clip: the dust is
    // where the renderer puts that bone, to within a hair.
    for (const std::size_t index : { std::size_t { 2 }, std::size_t { 3 } }) {
        const RenderFrameData::Tile& hero = steps[index].hero;
        CHECK(hero.modelRotationQuarterTurns == 3);
        const SkinnedPoseMatrices pose = sampleGltfSkinPose(
            knight->skeleton, run->clip, hero.animationTimeSeconds);
        const Vec3 place = transformPoint(knight->modelFromSource, transformPoint(
            pose.nodeMatrices[index % 2 == 1 ? knight->leftFoot : knight->rightFoot],
            Vec3 {}));
        // Facing east: ahead in the model is east, and its low x is south.
        checkNear(steps[index].cue.position.x,
            hero.position.x + hero.size.x * (0.5f + (place.y - 0.5f)), "the bone's x", 1.0e-4f);
        checkNear(steps[index].cue.position.y,
            hero.position.y + hero.size.y * (0.5f - (place.x - 0.5f)), "the bone's y", 1.0e-4f);
        // All but touching.
        CHECK(place.z <= knight->standingHeight * 1.25f);
    }
}

void testFeetInTheAirOrWalkedBackwardRaiseNoDust(const ShippedHeroes& shipped)
{
    TEST("feetInTheAirOrWalkedBackwardRaiseNoDust");
    // A ledge two tiles along: the hero walks off it and drops a floor.
    Walk walk(shipped, makePuzzle(
        { { "......." }, { "..     " }, { "C      " } }, "knight"));
    const uint64_t hero = walk.board.presentation.players()[0].motion.target.id;
    (void)walk.frame({});
    CHECK(walk.onGround == std::vector<uint64_t>({ hero }));

    std::size_t walking = 0;
    std::size_t falling = 0;
    std::size_t onUpperFloor = 0;
    std::size_t onLowerFloor = 0;
    for (int frame = 0; frame < 110; ++frame) {
        const GameplayLoop::InputFrame input = frame == 0 ? pressRight
            : frame < 89 ? holdRight : GameplayLoop::InputFrame {};
        const auto landed = walk.frame(input);
        const float height = walk.height();
        const bool between = std::abs(height - std::round(height)) > 0.001f;
        falling += between ? 1 : 0;
        // In the air the hero is not named, and its feet raise nothing.
        if (between) {
            CHECK(walk.onGround.empty());
            CHECK(landed.empty());
        }
        for (const GameplayFeedbackCue& cue : landed) {
            ++walking;
            // Each on the floor its hero was on.
            checkNear(cue.position.z, height, "the floor under the hero");
            onUpperFloor += cue.position.z > 1.5f ? 1 : 0;
            onLowerFloor += cue.position.z < 1.5f ? 1 : 0;
        }
    }
    CHECK(walk.board.session.state().players[0].cell.z == 1);
    CHECK(falling > 3);
    CHECK(onUpperFloor >= 1);
    CHECK(onLowerFloor >= 2);
    CHECK(walking == onUpperFloor + onLowerFloor);

    // Undo walks the hero backward. Its feet come down where they went up,
    // and that is no step.
    std::size_t undone = 0;
    bool wentBack = false;
    for (int frame = 0; frame < 120; ++frame) {
        undone += walk.frame({ .undoPressed = frame % 30 == 0 }).size();
        if (walk.board.session.moving()) {
            wentBack = true;
            CHECK(walk.onGround.empty());
        }
    }
    CHECK(wentBack);
    CHECK(undone == 0);
}

void testStoneAndHeroLandWithDustFromADrop()
{
    TEST("stoneAndHeroLandWithDustFromADrop");
    // A ledge two cells long, one layer above the rest of the floor.
    Board board(makePuzzle({ { "......" }, { "..    " }, { "CR    " } }));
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
    Board walker(makePuzzle({ { "......" }, { "..    " }, { " C    " } }));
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
    Board board(makePuzzle({ { "..W..." }, { "CR    " } }));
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
    const Puzzle puzzle = makePuzzle({ { "....." }, { ".  L." }, { "C    " } });
    GameplayPresentation presentation;
    GameplaySession::Action action;
    action.before = rules::initialState(puzzle);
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
    auto cues = presentation.buildActionFeedbackCues(puzzle, action);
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
    CHECK(presentation.buildActionFeedbackCues(puzzle, action).empty());

    // Down onto a ladder is a climb.
    ActionMotionTrack climb = drop;
    climb.from = { 4.0f, 0.0f, 2.0f };
    climb.to = { 3.0f, 0.0f, 1.0f };
    action.presentation.motions = { climb };
    CHECK(presentation.buildActionFeedbackCues(puzzle, action).empty());

    // Below the board, or half sunk, is no ground to raise dust from.
    ActionMotionTrack sunk = drop;
    sunk.to.z = 0.4f;
    action.presentation.motions = { sunk };
    CHECK(presentation.buildActionFeedbackCues(puzzle, action).empty());

    // And an action running backward has no moments of its own.
    action.presentation.motions = { drop };
    action.reversed = true;
    CHECK(presentation.buildActionFeedbackCues(puzzle, action).empty());
}

void testWalkingIntoAWallBumpsOncePerPress()
{
    TEST("walkingIntoAWallBumpsOncePerPress");
    Board board(makePuzzle({ { "...." }, { "C#  " } }));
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
    Board board(makePuzzle({ { "....", "...." }, { "C#  ", "    " } }));
    const GameState before = board.session.state();
    const uint32_t facing = board.presentation.players()[0].facingQuarterTurns;
    CHECK(board.animation() == AnimationUse::PlayerIdle);
    CHECK(board.shoveTurn() == 0.0f);

    // The hero stands facing the camera. The wall is to its right as the
    // board lies, a quarter turn anticlockwise from where it faces.
    (void)board.update(pressRight, frameSeconds);
    CHECK(board.animation() == AnimationUse::PlayerPush);
    checkNear(board.shoveTurn(), -quarterTurn, "turned to the wall at once");
    const float clipStart = board.presentation.players()[0].clipTimeSeconds;

    // It pushes for as long as the bump lasts, the clip running, and anything
    // that settles the board in the meantime leaves it pushing.
    const int bumpFrames = static_cast<int>(config::actionFeedbackBumpSeconds * 60.0f);
    for (int frame = 1; frame < bumpFrames; ++frame) {
        (void)board.update(holdRight, frameSeconds);
        CHECK(board.animation() == AnimationUse::PlayerPush);
        checkNear(board.shoveTurn(), -quarterTurn, "turned for the whole shove");
        if (frame == 4) {
            board.presentation.finishAction(board.session.state());
            CHECK(board.animation() == AnimationUse::PlayerPush);
        }
    }
    CHECK(board.presentation.players()[0].clipTimeSeconds > clipStart + 0.1f);
    CHECK(board.presentation.players()[0].animationLoops);
    CHECK(board.presentation.players()[0].animationCrossfades);

    // Then it stands again, and goes on facing the wall it shoved at: with
    // the direction still held, with it let go, and when the board is put
    // at rest.
    (void)board.update(holdRight, 2.0f * frameSeconds);
    CHECK(board.animation() == AnimationUse::PlayerIdle);
    CHECK(board.bumpOffset() == Vec2());
    for (int frame = 0; frame < 120; ++frame) {
        (void)board.update(frame < 30 ? holdRight : GameplayLoop::InputFrame {}, frameSeconds);
        checkNear(board.shoveTurn(), -quarterTurn, "still turned to the wall");
        CHECK(board.animation() == AnimationUse::PlayerIdle);
    }
    board.presentation.finishAction(board.session.state());
    checkNear(board.shoveTurn(), -quarterTurn, "turned to the wall at rest");

    // None of it was a turn as far as the rules or the hero's own facing go:
    // what a hero carries turns with those.
    CHECK(board.session.state() == before);
    CHECK(board.presentation.players()[0].facingQuarterTurns == facing);

    // A step that can be taken takes the hero out of a shove at once, and
    // gives it the facing of the step.
    (void)board.update(pressRight, frameSeconds);
    (void)board.update(holdRight, frameSeconds);
    CHECK(board.animation() == AnimationUse::PlayerPush);
    (void)board.update(pressDown, frameSeconds);
    CHECK(board.session.moving());
    CHECK(board.animation() == AnimationUse::PlayerMove);
    CHECK(board.shoveTurn() == 0.0f);
    CHECK(board.bumpOffset() == Vec2());
    for (int frame = 0; frame < 40; ++frame) {
        (void)board.update({}, frameSeconds);
        CHECK(board.shoveTurn() == 0.0f);
    }
    CHECK(board.animation() == AnimationUse::PlayerIdle);
    CHECK(board.session.state().players[0].cell == GridPosition3({ 0, 1, 1 }));

    // A shove the other way is half a turn from where the last one left the
    // hero looking, and a restart takes the turn with everything else.
    Board turning(makePuzzle({ { "....." }, { "#C#  " } }));
    const GameplayLoop::InputFrame pressLeft { .left = { .pressed = true, .down = true } };
    (void)turning.update(pressRight, frameSeconds);
    checkNear(turning.shoveTurn(), -quarterTurn, "turned to the wall on the right");
    for (int frame = 0; frame < 40; ++frame) {
        (void)turning.update({}, frameSeconds);
    }
    (void)turning.update(pressLeft, frameSeconds);
    CHECK(turning.animation() == AnimationUse::PlayerPush);
    checkNear(turning.shoveTurn(), quarterTurn, "turned to the wall on the left");
    for (int frame = 0; frame < 40; ++frame) {
        (void)turning.update({}, frameSeconds);
    }
    checkNear(turning.shoveTurn(), quarterTurn, "and left that way");
    turning.presentation.resetEntities(turning.session.state());
    CHECK(turning.shoveTurn() == 0.0f);

    // And so does going back: the wall above is shoved at, and undo, which
    // moves the hero, ends it.
    Board rewound(makePuzzle({ { "....", "...." }, { " #  ", "C   " } }));
    (void)rewound.update(pressRight, frameSeconds);
    for (int frame = 0; frame < 40; ++frame) {
        (void)rewound.update({}, frameSeconds);
    }
    const GameplayLoop::InputFrame pressUp { .up = { .pressed = true, .down = true } };
    (void)rewound.update(pressUp, frameSeconds);
    CHECK(rewound.animation() == AnimationUse::PlayerPush);
    (void)rewound.update({ .undoPressed = true }, frameSeconds);
    CHECK(rewound.session.moving());
    CHECK(rewound.shoveTurn() == 0.0f);
    CHECK(rewound.bumpOffset() == Vec2());
    for (int frame = 0; frame < 40; ++frame) {
        (void)rewound.update({}, frameSeconds);
    }
    CHECK(rewound.animation() == AnimationUse::PlayerIdle);
}

RenderFrameData drawn(const Board& board, const AssetManifest& manifest)
{
    const auto action = board.session.moving() ? std::optional(board.session.activeAction()) : std::nullopt;
    const GameState& state = board.session.state();
    return RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = board.puzzle, .state = action ? action->before : state,
        .moving = action.has_value(), .projectedState = action ? action->after : state,
        .presentation = board.presentation, .settings = {},
    });
}

// A long step that has no room to arrive turns the hero red, and shows where
// it would have gone in a red copy of it, both at once and only for a moment.
void testRefusedLongStepFlashesTheHeroAndItsGhost()
{
    TEST("refusedLongStepFlashesTheHeroAndItsGhost");
    const AssetManifest manifest = tinyManifest();
    for (const bool blocked : { false, true }) {
        std::vector<std::vector<std::string>> layers {
            { ".....", "....." }, { "     ", blocked ? "C #  " : "C    " },
        };
        layers[1][0][0] = tileTypeToChar(TileType::BeamEmitterOrangeSouth);
        Board board(loadWithBeamPower({ .layers = layers }, "refused long step"));
        if (!blocked) {
            // With room there is nothing to refuse.
            (void)board.update(pressRight, frameSeconds);
            CHECK(board.session.moving());
            CHECK(board.presentation.stepRefusal(board.session.state().players[0].id) == nullptr);
            continue;
        }
        const EntityId hero = board.session.state().players[0].id;
        const auto parts = [&] {
            struct { RenderFrameData::Tile hero {}; std::optional<RenderFrameData::Tile> ghost; } found;
            const auto frame = drawn(board, manifest);
            for (const auto& tile : frame.tiles) {
                if (tile.seenThroughWalls) found.ghost = tile;
                else if (tile.isPrimaryPlayer) found.hero = tile;
            }
            return found;
        };
        const auto standing = parts();
        CHECK(!standing.ghost);
        CHECK(standing.hero.overlayTint == 0.0f);

        const auto feedback = board.update(pressRight, frameSeconds);
        CHECK(!board.session.moving());
        CHECK(count(feedback, GameplayFeedback::Bump) == 0);
        CHECK(count(feedback, GameplayFeedback::TeleportBlocked) == 1);
        CHECK(board.animation() == AnimationUse::PlayerIdle);
        const auto cue = std::ranges::find(feedback, GameplayFeedback::TeleportBlocked,
            &GameplayFeedbackCue::kind);
        if (cue != feedback.end()) {
            checkNear(cue->position.x, 2.5f, "refused step x");
            checkNear(cue->position.y, 1.5f, "refused step y");
        }
        const auto* refusal = board.presentation.stepRefusal(hero);
        CHECK(refusal && refusal->cell == GridPosition3({ 2, 1, 1 }));

        (void)board.update(holdRight, 4.0f * frameSeconds);
        const auto flashing = parts();
        CHECK(flashing.ghost.has_value());
        if (flashing.ghost) {
            checkNear(flashing.ghost->position.x - standing.hero.position.x, 2.0f, "ghost two cells on");
            checkNear(flashing.ghost->position.y, standing.hero.position.y, "ghost in the same row");
            CHECK(flashing.ghost->color.x > flashing.ghost->color.y * 4.0f);
            CHECK(flashing.ghost->color.w > 0.5f);
            CHECK(!flashing.ghost->pickable);
            CHECK(flashing.ghost->renderableId != flashing.hero.renderableId);
        }
        // Tinted, and not painted over.
        CHECK(flashing.hero.overlayTint > 0.3f);
        CHECK(flashing.hero.overlayTint < 0.8f);
        CHECK(flashing.hero.overlayColor.x > flashing.hero.overlayColor.y * 4.0f);

        for (int frame = 0; frame < 60; ++frame) (void)board.update({}, frameSeconds);
        const auto after = parts();
        CHECK(!after.ghost);
        CHECK(after.hero.overlayTint == 0.0f);
        CHECK(board.presentation.stepRefusal(hero) == nullptr);

        // Undoing and restarting take it away at once.
        (void)board.update(pressRight, frameSeconds);
        CHECK(board.presentation.stepRefusal(hero) != nullptr);
        board.presentation.resetEntities(board.session.state());
        CHECK(board.presentation.stepRefusal(hero) == nullptr);
    }
    // An ordinary step against a wall is a bump, as it was.
    Board wall(makePuzzle({ { "..." }, { "C# " } }));
    CHECK(count(wall.update(pressRight, frameSeconds), GameplayFeedback::Bump) == 1);
    CHECK(wall.presentation.stepRefusal(wall.session.state().players[0].id) == nullptr);
}

// Both units of a swap turn to light while they travel, leave a trail each,
// and are themselves again a moment after they arrive. Undo does the same.
void testWitchSwapTurnsBothUnitsToLight(const AssetManifest& manifest)
{
    TEST("witchSwapTurnsBothUnitsToLight");
    Board board(makePuzzle({ { "....." }, { "C  R " } }, "witch"));
    const auto ethereal = [&] {
        const auto frame = drawn(board, manifest);
        return std::ranges::count_if(frame.tiles, [](const auto& tile) { return tile.ether > 0.5f; });
    };
    CHECK(ethereal() == 0);
    std::vector<GameplayFeedbackCue> cues;
    const auto play = [&](GameplayLoop::InputFrame input) {
        std::ptrdiff_t most = 0;
        for (int frame = 0; frame < 120; ++frame) {
            const auto fresh = board.update(frame == 0 ? input : GameplayLoop::InputFrame {}, frameSeconds);
            cues.insert(cues.end(), fresh.begin(), fresh.end());
            most = std::max(most, ethereal());
        }
        CHECK(!board.session.moving());
        CHECK(ethereal() == 0);
        return most;
    };
    CHECK(play(pressRight) == 2);
    CHECK(board.session.state().players[0].cell == GridPosition3({ 3, 0, 1 }));
    CHECK(board.session.state().movables[0].cell == GridPosition3({ 0, 0, 1 }));
    CHECK(count(cues, GameplayFeedback::SwapLeave) == 2);
    CHECK(count(cues, GameplayFeedback::SwapArrive) == 2);
    CHECK(count(cues, GameplayFeedback::SwapTrail) >= 20);
    cues.clear();
    CHECK(play({ .undoPressed = true }) == 2);
    CHECK(board.session.state().players[0].cell == GridPosition3({ 0, 0, 1 }));
    CHECK(count(cues, GameplayFeedback::SwapTrail) == 0);

    // A Witch who only walks stays as she is.
    Board walking(makePuzzle({ { "....." }, { "C    " } }, "witch"));
    (void)walking.update(pressRight, frameSeconds);
    (void)walking.update({}, 4.0f * frameSeconds);
    CHECK(walking.session.moving());
    CHECK(std::ranges::none_of(drawn(walking, manifest).tiles,
        [](const auto& tile) { return tile.ether > 0.0f; }));
}

// A gate that lifts comes up out of its floor, and what it lifts rides on it.
void testLiftingGateRisesFromItsFloor()
{
    TEST("liftingGateRisesFromItsFloor");
    const AssetManifest manifest = tinyManifest();
    constexpr GridPosition3 gateCell { 2, 0, 1 };
    for (const bool rock : { false, true }) {
        Board board(loadWithBeamPower({
            .layers = { { "....", "...." }, { rock ? "CRG " : "C G ", " P  " } },
            .gates = { { .cell = gateCell, .pressurePlates = { { 1, 1, 1 } },
                .color = { 0, 1, 1 }, .startOpen = true, .lifts = true } },
        }, "lifting gate"));
        // The height of the block of light, and the bottom of the rock.
        const auto block = [&] {
            const auto frame = drawn(board, manifest);
            const auto energy = std::ranges::find_if(frame.tiles, [&](const auto& tile) {
                return tile.cell == gateCell && tile.effect == RenderSurfaceEffect::GateEnergy &&
                    tile.size.x > 0.9f && tile.size.y > 0.9f;
            });
            return energy == frame.tiles.end() ? 0.0f : energy->height;
        };
        (void)board.update(pressRight, frameSeconds);
        for (int frame = 0; frame < 30; ++frame) (void)board.update({}, frameSeconds);
        CHECK(!board.session.moving());
        CHECK(block() == 0.0f);
        (void)board.update(pressDown, frameSeconds);
        CHECK(board.session.moving());
        float last = block();
        int grew = 0;
        for (int frame = 0; frame < 60; ++frame) {
            (void)board.update({}, frameSeconds);
            const float height = block();
            CHECK(height >= last - 1.0e-4f);
            grew += height > last + 1.0e-3f ? 1 : 0;
            last = height;
            if (rock && board.session.moving() && height > 0.05f) {
                const float bottom = board.presentation.movables()[0].renderPosition.z;
                CHECK(std::abs(bottom - (1.0f + height)) < 0.08f);
            }
        }
        // In many small steps, and up to a shut gate like any other.
        CHECK(grew >= 6);
        CHECK(last > 0.9f);
        CHECK(!board.session.moving());
        if (rock) CHECK(board.session.state().movables[0].cell == GridPosition3({ 2, 0, 2 }));
    }
}

// The cues of a swap turn into particles that burn out.
void testSwapCuesBurnOut(const AssetManifest& manifest)
{
    TEST("swapCuesBurnOut");
    for (const auto kind : { GameplayFeedback::SwapLeave, GameplayFeedback::SwapTrail,
             GameplayFeedback::SwapArrive }) {
        ParticleSystem particles(7U);
        const GameplayFeedbackCue cue { .kind = kind, .position = { 2.5f, 1.5f, 1.0f },
            .direction = { 1.0f, 0.0f }, .color = { 0.5f, 0.2f, 1.0f } };
        ActionFeedbackEffects(manifest).emit(particles, cue);
        CHECK(particles.activeParticleCount() + particles.activeRibbonCount() > 0);
        for (int frame = 0; frame < 150; ++frame) particles.update(frameSeconds);
        CHECK(particles.activeParticleCount() + particles.activeRibbonCount() == 0);
        ActionFeedbackEffects().emit(particles, cue);
        CHECK(particles.activeParticleCount() + particles.activeRibbonCount() == 0);
    }
    // A ribbon that fades gets thinner light as it ages.
    ParticleSystem particles(7U);
    particles.emitRibbon({ 0, 0, 1 }, { 1, 0, 1 }, {
        .texture = manifest.findTextureIdByName(config::beamGlowTextureName), .color = { 1, 1, 1, 0.8f },
        .lifetimeSeconds = 1.0f, .fullLength = true, .fades = true });
    particles.update(0.5f);
    RenderFrameData frame;
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 1);
    if (!frame.particles.empty()) checkNear(frame.particles[0].color.w, 0.4f, "half faded");
}

void testBlockedPinkTeleportLeansBackAndMarksItsDestination(const AssetManifest& manifest)
{
    TEST("blockedPinkTeleportLeansBackAndMarksItsDestination");
    for (const bool wall : { false, true }) {
        std::vector<std::vector<std::string>> layers {
            { "........", "........" }, { "        ", wall ? " K   #R " : " K   QR " },
        };
        layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
        Board board(loadWithBeamPower({ .layers = layers }, "pink blocked feedback"));
        const GameState before = board.session.state();
        CHECK(before.players[0].abilities(board.puzzle.character()).pushPower ==
            CharacterAbilities::unlimitedPush);
        const auto pressed = board.update(pressRight, frameSeconds);
        CHECK(count(pressed, GameplayFeedback::TeleportBlocked) == 1);
        CHECK(count(pressed, GameplayFeedback::Teleport) == 0);
        CHECK(count(pressed, GameplayFeedback::Bump) == 0);
        const auto rejected = std::ranges::find(pressed, GameplayFeedback::TeleportBlocked,
            &GameplayFeedbackCue::kind);
        if (rejected != pressed.end()) {
            CHECK(rejected->position == (Vec3 { 5.5f, 1.5f, 1.0f }));
            CHECK(rejected->direction == (Vec2 { 1.0f, 0.0f }));
            CHECK(rejected->color == config::actionFeedbackTeleportBlockedColor);
            CHECK(rejected->entity == std::optional(EntityTarget {
                EntityKind::Player, before.players[0].id }));
        }
        CHECK(board.animation() == AnimationUse::PlayerIdle);
        CHECK(board.session.state() == before);
        CHECK(board.session.playerMoveCount() == 0);
        CHECK(!board.session.moving());
        // The same ghost and tint as a refused long step, where the beam ends.
        const auto* refusal = board.presentation.stepRefusal(before.players[0].id);
        CHECK(refusal && refusal->cell == GridPosition3({ 5, 1, 1 }));
        float furthest = 0.0f;
        std::size_t repeats = 0;
        for (int frame = 0; frame < 60; ++frame) {
            repeats += count(board.update(holdRight, frameSeconds), GameplayFeedback::TeleportBlocked);
            const auto offset = board.bumpOffset();
            CHECK(offset.x >= 0.0f && offset.y == 0.0f);
            CHECK(board.animation() == AnimationUse::PlayerIdle);
            furthest = std::max(furthest, offset.x);
            if (frame != 4) continue;
            const auto flashing = drawn(board, manifest);
            CHECK(std::ranges::count_if(flashing.tiles,
                [](const auto& tile) { return tile.seenThroughWalls; }) == 1);
            CHECK(std::ranges::any_of(flashing.tiles, [](const auto& tile) {
                return tile.isPrimaryPlayer && !tile.seenThroughWalls && tile.overlayTint > 0.3f;
            }));
        }
        CHECK(furthest > config::actionFeedbackBumpDistance * 0.8f);
        CHECK(furthest <= config::actionFeedbackBumpDistance + 0.0001f);
        CHECK(board.bumpOffset() == Vec2());
        CHECK(repeats == 0);
        CHECK(board.presentation.stepRefusal(before.players[0].id) == nullptr);
        CHECK(board.session.state() == before);
        CHECK(board.session.playerMoveCount() == 0);
        CHECK(board.update({}, frameSeconds).empty());
        CHECK(count(board.update(pressRight, frameSeconds), GameplayFeedback::TeleportBlocked) == 1);
        (void)board.update(holdRight, frameSeconds);
        CHECK(board.bumpOffset().x > 0.0f);
        board.presentation.resetEntities(board.session.state());
        CHECK(board.bumpOffset() == Vec2());
    }
}

void testShoveIsDrawnOnTheHeroAlone()
{
    TEST("shoveIsDrawnOnTheHeroAlone");
    const AssetManifest manifest = tinyManifest();
    Board board(makePuzzle({ { "....", "...." }, { "C#  ", "    " } }));
    PresentationSettings settings;
    const auto heroTile = [&] {
        const GameState& state = board.session.state();
        const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest, .puzzle = board.puzzle, .state = state,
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

    // When the shove is over the hero is back on its cell, and still drawn
    // facing the wall, on top of a facing that has not changed.
    for (int frame = 0; frame < 60; ++frame) {
        (void)board.update({}, frameSeconds);
    }
    const RenderFrameData::Tile left = heroTile();
    CHECK(left.modelRotationQuarterTurns == standing.modelRotationQuarterTurns);
    checkNear(left.modelRotationOffsetRadians, -quarterTurn, "left facing the wall");
    checkNear(left.position.x, standing.position.x, "back on its cell");
    checkNear(left.position.y, standing.position.y, "back on its cell");
}

void testAHeroLeftAloneGoesOnFacingWhatItShoved()
{
    TEST("aHeroLeftAloneGoesOnFacingWhatItShoved");
    // Two heroes, each under its own control. The first shoves at the wall
    // beside it; then the other one walks.
    Board board(makePuzzle({ { ".....", "....." }, { "C#   ", "  C  " } }));
    CHECK(board.session.state().players.size() == 2);
    (void)board.update(pressRight, frameSeconds);
    CHECK(board.animation() == AnimationUse::PlayerPush);
    checkNear(board.shoveTurn(), -quarterTurn, "turned to the wall");
    for (int frame = 0; frame < 40; ++frame) {
        (void)board.update({}, frameSeconds);
    }
    const GridPosition3 walkerStart = board.session.state().players[1].cell;
    (void)board.update({ .cycleHeroPressed = true }, frameSeconds);
    (void)board.update(pressRight, frameSeconds);
    CHECK(board.session.moving());
    for (int frame = 0; frame < 40; ++frame) {
        (void)board.update({}, frameSeconds);
        // An action that has nothing to do with the first hero leaves it
        // looking at its wall.
        checkNear(board.shoveTurn(), -quarterTurn, "still turned to the wall");
    }
    CHECK(board.session.state().players[1].cell != walkerStart);
    CHECK(board.session.state().players[0].cell == GridPosition3({ 0, 0, 1 }));

    // Taking that action back takes the turn back too: rewinding puts the
    // board as it was, and the hero as the rules have it.
    (void)board.update({ .undoPressed = true }, frameSeconds);
    CHECK(board.shoveTurn() == 0.0f);
}

void testHeldDirectionBumpsWhenTheWalkEndsAtAWall()
{
    TEST("heldDirectionBumpsWhenTheWalkEndsAtAWall");
    Board board(makePuzzle({ { "....." }, { "C  # " } }));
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

    // It walked up to the wall, so it shoves at it without turning, and is
    // left facing the way it already faced.
    Board walker(makePuzzle({ { "....." }, { "C  # " } }));
    (void)walker.update(pressRight, frameSeconds);
    bool shoved = false;
    for (int frame = 0; frame < 60; ++frame) {
        (void)walker.update(holdRight, frameSeconds);
        CHECK(walker.shoveTurn() == 0.0f);
        shoved = shoved || (!walker.session.moving() &&
            walker.animation() == AnimationUse::PlayerPush);
    }
    CHECK(shoved);
    CHECK(walker.animation() == AnimationUse::PlayerIdle);
}

void testTurningAwayBeforeTheWallCancelsItsBump()
{
    TEST("turningAwayBeforeTheWallCancelsItsBump");
    // Turn away from the eastern wall, then stop at a different wall to the
    // south. The authored board edge is open air, so it cannot stop the walk.
    Board board(makePuzzle({ { ".....", ".....", "....." },
        { "C #  ", "     ", " #   " } }));
    (void)board.update(pressRight, 1.0f / 60.0f);
    std::size_t bumps = 0;
    // Held until the step toward the wall is under way, then down instead.
    for (int frame = 0; frame < 10; ++frame) {
        bumps += board.update(holdRight, 1.0f / 60.0f).size();
    }
    CHECK(board.session.moving());
    for (int frame = 0; frame < 90; ++frame) {
        const auto cues = board.update(
            { .down = { .pressed = frame == 0, .down = true } }, frameSeconds);
        for (const auto& cue : cues) {
            CHECK(cue.kind == GameplayFeedback::Bump);
            CHECK(cue.direction == Vec2({ 0.0f, 1.0f }));
            checkNear(cue.position.x, 1.5f, "bump belongs to the southern wall");
            checkNear(cue.position.y, 2.0f, "bump belongs to the southern wall");
            ++bumps;
        }
    }
    CHECK(bumps == 1);
    CHECK(board.session.state().players[0].cell == GridPosition3({ 1, 1, 1 }));
    CHECK(!board.session.state().players[0].dead);
}

void testAHeroOnlyLeansAtTheEdgeOfTheBoard()
{
    TEST("aHeroOnlyLeansAtTheEdgeOfTheBoard");
    // A hero does not walk to a fall that would kill it. It leans that way
    // once, and there is no obstacle to shove at or to raise dust from.
    Board board(makePuzzle({ { ".." }, { "C " } }));
    const GameState before = board.session.state();
    const GameplayLoop::InputFrame pressLeft { .left = { .pressed = true, .down = true } };
    CHECK(board.update(pressLeft, frameSeconds).empty());
    bool leaned = board.bumpOffset().x < 0.0f;
    for (int frame = 0; frame < 60; ++frame) {
        CHECK(!board.session.moving());
        CHECK(board.update({ .left = { .down = true } }, frameSeconds).empty());
        leaned = leaned || board.bumpOffset().x < 0.0f;
        CHECK(board.shoveTurn() == 0.0f);
        CHECK(board.animation() != AnimationUse::PlayerPush);
    }
    CHECK(leaned);
    CHECK(board.bumpOffset() == Vec2());
    CHECK(board.session.state() == before);
    CHECK(board.session.playerMoveCount() == 0);
}

void testSessionReportsBlockedStepsWithoutKeepingThem()
{
    TEST("sessionReportsBlockedStepsWithoutKeepingThem");
    const Puzzle puzzle = makePuzzle({ { "...." }, { "C#  " } });
    GameplaySession session;
    session.reset(puzzle);
    CHECK(session.takeBlockedSteps().empty());

    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));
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
        CHECK(!session.tryStartNextAction(puzzle, held));
    }
    blocked = session.takeBlockedSteps();
    CHECK(blocked.size() == 1);
    if (blocked.size() == 1) {
        CHECK(!blocked[0].pressed);
    }

    // A step that can be taken is not reported, and a reset forgets.
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(puzzle, {}));
    session.reset(puzzle);
    CHECK(session.takeBlockedSteps().empty());
    const Puzzle open = makePuzzle({ { "...." }, { "C   " } });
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

void testYellowBreakFeedbackTargetsOnlyTheDestroyedStone()
{
    TEST("yellowBreakFeedbackTargetsOnlyTheDestroyedStone");
    for (const bool longStep : { false, true }) {
        std::vector<std::vector<std::string>> layers {
            { "......", "......", "......" },
            { "      ", longStep ? " C R# " : " CR#  ", "      " },
        };
        layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterYellowSouth);
        if (longStep) layers[1][2][1] = tileTypeToChar(TileType::BeamEmitterOrangeNorth);
        const auto puzzle = loadWithBeamPower({ .layers = layers }, "yellow break feedback");
        const auto before = rules::initialState(puzzle);
        auto plan = plans::planPlayerStep(puzzle, before, MoveDirection::Right, {}, 0.25f);
        CHECK(plan.has_value());
        if (!plan) continue;
        GameplayPresentation presentation;
        presentation.resetEntities(before);
        auto& action = plan->action;
        action.presentation = presentation.buildActionPresentation(action, &puzzle);
        const auto cues = presentation.buildActionFeedbackCues(puzzle, action);
        CHECK(count(cues, GameplayFeedback::StoneBreak) == 1);
        CHECK(count(cues, GameplayFeedback::PushOff) == 0);
        CHECK(count(cues, GameplayFeedback::Teleport) == 0);
        CHECK(action.after.players[0].cell == action.before.players[0].cell);
        CHECK(action.presentation.motions.empty());
        const auto shatter = std::ranges::find(cues, GameplayFeedback::StoneBreak,
            &GameplayFeedbackCue::kind);
        CHECK(shatter != cues.end());
        if (shatter != cues.end()) {
            CHECK(shatter->position == Vec3({ longStep ? 3.5f : 2.5f, 1.5f, 1.0f }));
            CHECK(shatter->color == config::beamLightColor(BeamColor::Yellow));
            checkNear(shatter->triggerSeconds, 0.25f,
                "stone breaks at the end of the stationary effort");
            CHECK(shatter->entity.has_value());
        }
        action.reversed = true;
        CHECK(presentation.buildActionFeedbackCues(puzzle, action).empty());
        action.reversed = false;
        // An ambient ranged kill with no walking input must not produce a
        // Yellow shatter cue merely because a hero is standing in Yellow.
        action.facingDirection.reset();
        CHECK(count(presentation.buildActionFeedbackCues(puzzle, action),
            GameplayFeedback::StoneBreak) == 0);
    }
}

void testYellowBreakRaisesDustAndShortLivedFragments(const AssetManifest& manifest)
{
    TEST("yellowBreakRaisesDustAndShortLivedFragments");
    ParticleSystem particles(7U);
    const Vec3 at { 2.5f, 1.5f, 1.0f };
    const Vec3 yellow = config::beamLightColor(BeamColor::Yellow);
    ActionFeedbackEffects(manifest).emit(particles, {
        .kind = GameplayFeedback::StoneBreak, .position = at, .color = yellow });
    RenderFrameData frame;
    particles.appendRenderData(frame);
    CHECK(particles.activeParticleCount() > 14);
    CHECK(particles.activeRibbonCount() == 0);
    bool dust = false;
    bool fragment = false;
    for (const auto& particle : frame.particles) {
        CHECK(!particle.texture.isNone());
        CHECK(!particle.drawOnTop);
        CHECK(particle.position.z > at.z);
        dust |= particle.texture != manifest.textureIdByName("BeamSparkle");
        fragment |= particle.texture == manifest.textureIdByName("BeamSparkle") &&
            particle.color.x == yellow.x && particle.color.y == yellow.y &&
            particle.color.z == yellow.z;
    }
    CHECK(dust);
    CHECK(fragment);
    particles.update(0.5f);
    CHECK(particles.activeParticleCount() == 0);
    ActionFeedbackEffects().emit(particles, {
        .kind = GameplayFeedback::StoneBreak, .position = at, .color = yellow });
    CHECK(particles.activeParticleCount() == 0);
}

void testTeleportRaisesAShortElectricPoof(const AssetManifest& manifest)
{
    TEST("teleportRaisesAShortElectricPoof");
    const ActionFeedbackEffects effects(manifest);
    const Vec3 at { 4.5f, 2.5f, 1.0f };
    const Vec3 orange = config::beamLightColor(BeamColor::Orange);
    ParticleSystem particles(7U);
    effects.emit(particles, {
        .kind = GameplayFeedback::Teleport, .position = at, .color = orange });
    RenderFrameData early;
    particles.appendRenderData(early);
    CHECK(particles.activeRibbonCount() > 1);
    CHECK(particles.activeParticleCount() > 1);
    bool hasPoof = false;
    bool hasSpark = false;
    bool hasElectricBranch = false;
    for (const auto& particle : early.particles) {
        CHECK(!particle.texture.isNone());
        CHECK(!particle.drawOnTop);
        CHECK(particle.position.z > at.z);
        CHECK(std::abs(particle.position.x - at.x) < 0.7f);
        CHECK(std::abs(particle.position.y - at.y) < 0.7f);
        CHECK(particle.color.x == orange.x);
        CHECK(particle.color.y == orange.y);
        CHECK(particle.color.z == orange.z);
        CHECK(particle.emissiveStrength > 1.0f);
        hasElectricBranch |= particle.billboardAlignmentUsesY;
        hasPoof |= particle.color.w < 0.7f && particle.size.x >= 0.35f;
        hasSpark |= !particle.billboardAlignmentUsesY &&
            length(particle.billboardAlignment) > 0.5f;
    }
    CHECK(hasPoof && hasSpark && hasElectricBranch);

    particles.update(0.05f);
    RenderFrameData fading;
    particles.appendRenderData(fading);
    CHECK(!fading.particles.empty());
    CHECK(!early.particles.empty() &&
        fading.particles.front().color.w < early.particles.front().color.w);
    particles.update(config::actionFeedbackTeleportSeconds + 0.1f);
    CHECK(particles.activeParticleCount() == 0);
    CHECK(particles.activeRibbonCount() == 0);

    // The cue carries the color; this is the same effect in another light.
    const Vec3 blue { 0.10f, 0.40f, 1.0f };
    effects.emit(particles, {
        .kind = GameplayFeedback::Teleport, .position = at, .color = blue });
    RenderFrameData recolored;
    particles.appendRenderData(recolored);
    CHECK(!recolored.particles.empty());
    for (const auto& particle : recolored.particles) {
        CHECK(particle.color.x == blue.x && particle.color.y == blue.y &&
            particle.color.z == blue.z);
    }

    // Missing sprites do not create untextured quads in older manifests.
    ParticleSystem missing(7U);
    ActionFeedbackEffects().emit(missing, {
        .kind = GameplayFeedback::Teleport, .position = at, .color = orange });
    CHECK(missing.activeParticleCount() == 0);
    CHECK(missing.activeRibbonCount() == 0);
}

void testBlockedTeleportFlashesRedAtTheRejectedCell(const AssetManifest& manifest)
{
    TEST("blockedTeleportFlashesRedAtTheRejectedCell");
    ParticleSystem particles(7U);
    const Vec3 at { 5.5f, 1.5f, 1.0f };
    ActionFeedbackEffects(manifest).emit(particles, {
        .kind = GameplayFeedback::TeleportBlocked,
        .position = at,
        // A rejected destination is red even though its beam is pink.
        .color = config::beamLightColor(BeamColor::Pink),
    });
    RenderFrameData early;
    particles.appendRenderData(early);
    CHECK(particles.activeParticleCount() > 0);
    CHECK(particles.activeRibbonCount() > 0);
    CHECK(!early.particles.empty());
    for (const auto& particle : early.particles) {
        CHECK(!particle.texture.isNone());
        CHECK(particle.drawOnTop);
        CHECK(particle.position.z > at.z);
        CHECK(std::abs(particle.position.x - at.x) < 0.7f);
        CHECK(std::abs(particle.position.y - at.y) < 0.7f);
        CHECK(particle.color.x == config::actionFeedbackTeleportBlockedColor.x);
        CHECK(particle.color.y == config::actionFeedbackTeleportBlockedColor.y);
        CHECK(particle.color.z == config::actionFeedbackTeleportBlockedColor.z);
        CHECK(particle.color.x > particle.color.y * 4.0f);
        CHECK(particle.color.x > particle.color.z * 4.0f);
    }
    particles.update(0.05f);
    RenderFrameData fading;
    particles.appendRenderData(fading);
    CHECK(!fading.particles.empty());
    CHECK(!early.particles.empty() && !fading.particles.empty() &&
        fading.particles.front().color.w < early.particles.front().color.w);
    particles.update(config::actionFeedbackTeleportBlockedSeconds + 0.1f);
    CHECK(particles.activeParticleCount() == 0);
    CHECK(particles.activeRibbonCount() == 0);
    ActionFeedbackEffects().emit(particles, {
        .kind = GameplayFeedback::TeleportBlocked, .position = at });
    CHECK(particles.activeParticleCount() == 0);
    CHECK(particles.activeRibbonCount() == 0);
}

void testTeleportDoesNotImitateAPhysicalLanding()
{
    TEST("teleportDoesNotImitateAPhysicalLanding");
    const Puzzle puzzle = makePuzzle({ { "...." }, { "C   " }, { "    " }, { "    " } });
    ActionPlan action;
    action.before = rules::initialState(puzzle);
    action.after = action.before;
    const EntityTarget hero { EntityKind::Player, action.before.players[0].id };
    action.presentation.motions.push_back({
        .target = hero,
        .from = { 0, 0, 3 }, .to = { 2, 0, 1 },
        .durationSeconds = 0.2f,
        .teleport = true,
    });
    CHECK(physicalFeedbackCues(puzzle, action).empty());

    // A real descent is still a physical landing after the teleport.
    action.presentation.motions.push_back({
        .target = hero,
        .from = { 2, 0, 3 }, .to = { 2, 0, 1 },
        .startSeconds = 0.2f,
        .durationSeconds = 0.1f,
    });
    const auto landed = physicalFeedbackCues(puzzle, action);
    CHECK(landed.size() == 1);
    if (landed.size() == 1) {
        CHECK(landed[0].kind == GameplayFeedback::Landing);
        CHECK(landed[0].position == (Vec3 { 2.5f, 0.5f, 1.0f }));
        checkNear(landed[0].triggerSeconds, 0.3f, "teleport fall landing time");
    }
    action.reversed = true;
    CHECK(physicalFeedbackCues(puzzle, action).empty());
}

} // namespace

int main()
try {
    testEngineerKeepsFacingWhenBlocked();
    testYellowBreakFeedbackTargetsOnlyTheDestroyedStone();
    testYellowBreakRaisesDustAndShortLivedFragments(
        AssetManifest::loadFromFile(testAssetRoot() / "manifest.json"));
    testBlockedPinkTeleportLeansBackAndMarksItsDestination(
        AssetManifest::loadFromFile(testAssetRoot() / "manifest.json"));
    testRefusedLongStepFlashesTheHeroAndItsGhost();
    testWitchSwapTurnsBothUnitsToLight(AssetManifest::loadFromFile(testAssetRoot() / "manifest.json"));
    testLiftingGateRisesFromItsFloor();
    testSwapCuesBurnOut(AssetManifest::loadFromFile(testAssetRoot() / "manifest.json"));
    testPushedStoneRaisesDustWhereItSetsOff();
    testStoneAndHeroLandWithDustFromADrop();
    testStoneSinkingInWaterRaisesNoLandingDust();
    testCarriedAndClimbingUnitsDoNotLand();
    testWalkingIntoAWallBumpsOncePerPress();
    testBlockedHeroShovesAtWhatStopsIt();
    testShoveIsDrawnOnTheHeroAlone();
    testAHeroLeftAloneGoesOnFacingWhatItShoved();
    testHeldDirectionBumpsWhenTheWalkEndsAtAWall();
    testTurningAwayBeforeTheWallCancelsItsBump();
    testAHeroOnlyLeansAtTheEdgeOfTheBoard();
    testSessionReportsBlockedStepsWithoutKeepingThem();
    testCuesBecomeDust(AssetManifest::loadFromFile(testAssetRoot() / "manifest.json"));
    const ShippedHeroes shipped(testAssetRoot());
    testAWalkingHeroRaisesDustWhereItsFeetAreDrawn(shipped);
    testFeetInTheAirOrWalkedBackwardRaiseNoDust(shipped);
    testDustUsesTheSpritesAManifestDeclares();
    testTeleportRaisesAShortElectricPoof(
        AssetManifest::loadFromFile(testAssetRoot() / "manifest.json"));
    testBlockedTeleportFlashesRedAtTheRejectedCell(
        AssetManifest::loadFromFile(testAssetRoot() / "manifest.json"));
    testTeleportDoesNotImitateAPhysicalLanding();

    if (failures == 0) {
        std::cout << "ActionFeedbackTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "ActionFeedbackTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
} catch (const std::exception& error) {
    // Else the process waits at a dialog.
    std::cerr << "ActionFeedbackTests: " << error.what() << '\n';
    return 1;
}
