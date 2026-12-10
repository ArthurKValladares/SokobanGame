#include "TestAssetRoot.hpp"
#include "TestHarness.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/Footfalls.hpp"
#include "engine/FrameArena.hpp"
#include "engine/render/AnimationConfig.hpp"
#include "engine/render/GltfMesh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace sokoban;

constexpr RenderModel heroModel { 1 };
constexpr RenderAnimation standingClip { 1 };
constexpr RenderAnimation walkClip { 2 };
constexpr RenderAnimation danceClip { 3 };
constexpr float frameSeconds = 1.0f / 60.0f;
constexpr float standingHeight = 0.01f;

// A skeleton that is two feet and nothing else, in source units with y up.
SkinnedMeshData makeFeet(std::string_view left = "toes.l", std::string_view right = "toes.r")
{
    SkinnedMeshData feet;
    feet.nodes = { SkeletonNode { .name = "root" },
        SkeletonNode { .name = std::string(left), .parent = 0 },
        SkeletonNode { .name = std::string(right), .parent = 0 } };
    feet.jointNodeIndices = { 0 };
    feet.inverseBindMatrices = { mat4Identity };
    feet.preserveSourceScale = true;
    return feet;
}

// One foot's height through a clip, keyed at even intervals from its start
// to its end. The last key is the first again: the clip loops. The foot
// stays where it is along the ground, at `across` and `back` in the file's
// own axes, where a model faces down its z.
AnimationChannel heights(std::string_view node, float seconds, std::vector<float> keys,
    float across, float back = -0.6f)
{
    AnimationChannel channel { .targetNodeName = std::string(node),
        .path = AnimationChannelPath::Translation };
    for (std::size_t index = 0; index < keys.size(); ++index) {
        channel.keyframes.times.push_back(
            seconds * static_cast<float>(index) / static_cast<float>(keys.size() - 1));
        channel.keyframes.values.push_back({ across, keys[index], back, 0.0f });
    }
    return channel;
}

// Where these tests' feet are in the model's tile: the left to the low side
// of the middle, the right to the high side, both a tenth ahead of it.
constexpr float leftAcross = 0.42f;
constexpr float rightAcross = 0.58f;
constexpr float ahead = 0.6f;

GltfAnimationClip standing()
{
    return { .durationSeconds = 2.0f, .channels = {
        heights("toes.l", 2.0f, { standingHeight, standingHeight }, leftAcross),
        heights("toes.r", 2.0f, { standingHeight, standingHeight }, rightAcross),
    } };
}

// Two seconds. The left foot is up at the start, down from a quarter of the
// way through to three quarters, and up again; the right foot does the same
// half a loop later.
GltfAnimationClip walk()
{
    return { .durationSeconds = 2.0f, .channels = {
        heights("toes.l", 2.0f, { 0.1f, 0.0f, 0.0f, 0.0f, 0.1f }, leftAcross),
        heights("toes.r", 2.0f, { 0.0f, 0.0f, 0.1f, 0.0f, 0.0f }, rightAcross),
    } };
}

HeroSkeletons skeletonsWith(GltfAnimationClip walking, SkinnedMeshData feet = makeFeet())
{
    HeroSkeletons skeletons;
    skeletons.standing = standingClip;
    skeletons.heroes.push_back({
        .model = heroModel,
        .skeleton = feet,
        .modelFromSource = makeGltfSourceTransform(feet.sourceMinimum, feet.sourceMaximum,
            GltfMeshLoadOptions { .preserveSourceScale = true }).modelFromSource,
        .leftFoot = 1,
        .rightFoot = 2,
        .standingHeight = standingHeight,
    });
    skeletons.clips.push_back({ standingClip, standing() });
    skeletons.clips.push_back({ walkClip, std::move(walking) });
    // Lifts its feet as a walk does, and is not one.
    skeletons.clips.push_back({ danceClip, walk() });
    return skeletons;
}

RenderFrameData::Tile heroTile(float clipSeconds, RenderAnimation animation = walkClip,
    uint64_t instance = 7)
{
    return {
        .position = { 2.0f, 3.0f },
        .baseElevation = 1.0f,
        .height = 1.0f,
        .model = heroModel,
        .animation = animation,
        .animationInstanceId = instance,
        .animationTimeSeconds = clipSeconds,
    };
}

// Hands a tracker one frame after another, a sixtieth of a second apart.
struct Frames {
    explicit Frames(HeroSkeletons skeletons)
    {
        tracker.setSkeletons(std::move(skeletons));
    }

    std::vector<GameplayFeedbackCue> draw(std::vector<RenderFrameData::Tile> tiles,
        std::vector<uint64_t> onGround = { 7 },
        std::vector<RenderAnimation> walking = { walkClip })
    {
        RenderFrameData frame;
        for (const RenderFrameData::Tile& tile : tiles) {
            frame.tiles.push_back(tile);
        }
        frame.animationTransitionTimeSeconds = static_cast<float>(count) * frameSeconds;
        ++count;
        arena.reset();
        const auto landed = tracker.update(frame, onGround, walking, arena);
        return { landed.begin(), landed.end() };
    }

    // The hero walking on the spot: frame `index` of its clip, counted from
    // `startSeconds` into it.
    std::vector<GameplayFeedbackCue> walkFrame(int index, float startSeconds = 0.0f)
    {
        return draw({ heroTile(startSeconds + static_cast<float>(index) * frameSeconds) });
    }

    FootfallTracker tracker;
    FrameArena arena { "footfall tests", 64 * 1024 };
    int count = 0;
};

void checkAt(const GameplayFeedbackCue& cue, Vec3 place, const char* what,
    float tolerance = 1.0e-4f)
{
    checkNear(cue.position.x, place.x, what, tolerance);
    checkNear(cue.position.y, place.y, what, tolerance);
    checkNear(cue.position.z, place.z, what, tolerance);
}

// Where a place in a model's tile is drawn: about the middle of the tile,
// scaled to its size, and turned a quarter turn at a time and then by the
// odd angle, each taking the tile's x toward its y.
Vec3 drawn(const RenderFrameData::Tile& tile, Vec2 place)
{
    const float angle = static_cast<float>(tile.modelRotationQuarterTurns) *
        std::numbers::pi_v<float> * 0.5f + tile.modelRotationOffsetRadians;
    const Vec2 local { (place.x - 0.5f) * tile.size.x, (place.y - 0.5f) * tile.size.y };
    return {
        tile.position.x + tile.size.x * 0.5f +
            std::cos(angle) * local.x - std::sin(angle) * local.y,
        tile.position.y + tile.size.y * 0.5f +
            std::sin(angle) * local.x + std::cos(angle) * local.y,
        tile.baseElevation,
    };
}

void testAFootIsFoundOnTheFrameItComesDown()
{
    TEST("aFootIsFoundOnTheFrameItComesDown");
    Frames frames(skeletonsWith(walk()));
    CHECK(frames.tracker.ready());
    CHECK(frames.tracker.tracks(heroModel, walkClip));
    CHECK(!frames.tracker.following(7));
    CHECK(!frames.tracker.tracks(heroModel, RenderAnimation { 999 }));
    CHECK(!frames.tracker.tracks(RenderModel { 999 }, walkClip));
    // Two loops of the clip. The left foot comes down for half a second and
    // is within a quarter of its standing height of the ground seven eighths
    // of the way: 0.4375 seconds in, which the frame at 0.45 is the first
    // past. The right foot does the same a second later.
    std::vector<std::pair<int, GameplayFeedbackCue>> steps;
    for (int index = 0; index < 240; ++index) {
        for (const GameplayFeedbackCue& cue : frames.walkFrame(index)) {
            steps.emplace_back(index, cue);
        }
    }
    CHECK(steps.size() == 4);
    CHECK(frames.tracker.following(7));
    if (steps.size() == 4) {
        CHECK(steps[0].first == 27);
        CHECK(steps[1].first == 87);
        CHECK(steps[2].first == 147);
        CHECK(steps[3].first == 207);
        for (std::size_t index = 0; index < steps.size(); ++index) {
            const GameplayFeedbackCue& cue = steps[index].second;
            const bool left = index % 2 == 0;
            CHECK(cue.kind == GameplayFeedback::Footstep);
            CHECK(cue.entity == std::optional<EntityTarget>({ EntityKind::Player, 7 }));
            // Where the bone is in the tile, on the ground the tile stands
            // on and not at the bone's own height.
            checkAt(cue, { 2.0f + (left ? leftAcross : rightAcross), 3.0f + ahead, 1.0f },
                "the foot's place");
            // A hero that goes nowhere is headed the way it faces, which as
            // a model is authored is along its tile's y.
            CHECK(cue.direction == Vec2({ 0.0f, 1.0f }));
            // And its dust leaves on the side the other foot is not.
            CHECK(cue.outward == Vec2({ left ? -1.0f : 1.0f, 0.0f }));
        }
    }
}

void testDustIsWhereTheHeroIsDrawn()
{
    TEST("dustIsWhereTheHeroIsDrawn");
    // The frame the left foot lands in, with the hero drawn every way a tile
    // can be: turned, leaning by an odd angle, larger than its cell, raised.
    for (const uint32_t turns : { 0U, 1U, 2U, 3U }) {
        for (const float lean : { 0.0f, 0.35f }) {
            Frames frames(skeletonsWith(walk()));
            RenderFrameData::Tile tile = heroTile(0.0f);
            tile.position = { 4.95f, 1.95f };
            tile.size = { 1.1f, 1.1f };
            tile.baseElevation = 2.0f;
            tile.modelRotationQuarterTurns = turns;
            tile.modelRotationOffsetRadians = lean;
            std::vector<GameplayFeedbackCue> landed;
            for (int index = 0; index <= 27; ++index) {
                tile.animationTimeSeconds = static_cast<float>(index) * frameSeconds;
                landed = frames.draw({ tile });
                CHECK(landed.empty() == (index < 27));
            }
            if (landed.size() != 1) {
                continue;
            }
            checkAt(landed[0], drawn(tile, { leftAcross, ahead }), "the foot as drawn");
            // The foot's own side is the tile's low x, turned with it.
            const Vec3 middle = drawn(tile, { 0.5f, 0.5f });
            const Vec3 side = drawn(tile, { 0.0f, 0.5f });
            checkNear(landed[0].outward.x, (side.x - middle.x) / 0.55f, "its own side");
            checkNear(landed[0].outward.y, (side.y - middle.y) / 0.55f, "its own side");
        }
    }

    // A hero that is going somewhere is headed where it goes, whichever way
    // it is drawn facing: one that pulls walks backward.
    Frames frames(skeletonsWith(walk()));
    std::vector<GameplayFeedbackCue> landed;
    RenderFrameData::Tile tile = heroTile(0.0f);
    tile.modelRotationQuarterTurns = 3;
    for (int index = 0; index <= 27; ++index) {
        tile.animationTimeSeconds = static_cast<float>(index) * frameSeconds;
        tile.position.x = 2.0f - static_cast<float>(index) * 4.0f * frameSeconds;
        landed = frames.draw({ tile });
    }
    CHECK(landed.size() == 1);
    if (landed.size() == 1) {
        checkNear(landed[0].direction.x, -1.0f, "headed the way it travels");
        checkNear(landed[0].direction.y, 0.0f, "headed the way it travels");
        checkAt(landed[0], drawn(tile, { leftAcross, ahead }), "under the moving hero");
    }
}

void testOnlyAWalkingHeroOnGroundIsWatched()
{
    TEST("onlyAWalkingHeroOnGroundIsWatched");
    // A tracker with nothing to pose finds nothing and says so.
    FootfallTracker unread;
    FrameArena arena("footfall tests", 64 * 1024);
    RenderFrameData frame;
    frame.tiles.push_back(heroTile(0.45f));
    CHECK(!unread.ready());
    CHECK(unread.update(frame, std::vector<uint64_t> { 7 },
        std::vector<RenderAnimation> { walkClip }, arena).empty());

    // In the air, on a ladder, riding: not named, and its feet raise nothing
    // however they move.
    {
        Frames frames(skeletonsWith(walk()));
        for (int index = 0; index < 240; ++index) {
            CHECK(frames.draw({ heroTile(static_cast<float>(index) * frameSeconds) },
                { 8 }).empty());
        }
    }
    // A clip that lifts the feet and is not a walk.
    {
        Frames frames(skeletonsWith(walk()));
        for (int index = 0; index < 240; ++index) {
            CHECK(frames.draw({ heroTile(static_cast<float>(index) * frameSeconds, danceClip) })
                      .empty());
        }
        // Until the catalog says it is one.
        std::size_t steps = 0;
        for (int index = 240; index < 480; ++index) {
            steps += frames.draw(
                { heroTile(static_cast<float>(index) * frameSeconds, danceClip) },
                { 7 }, { walkClip, danceClip }).size();
        }
        CHECK(steps == 4);
    }
    // A hero that comes back to the ground with a foot in the air puts it
    // down like any other; one that comes back with it already down did not
    // put it down where anyone was looking.
    {
        Frames frames(skeletonsWith(walk()));
        for (int index = 0; index < 20; ++index) {
            CHECK(frames.draw({ heroTile(static_cast<float>(index) * frameSeconds) },
                {}).empty());
        }
        std::size_t steps = 0;
        for (int index = 20; index < 60; ++index) {
            const auto landed = frames.walkFrame(index);
            CHECK(landed.empty() == (index != 27));
            steps += landed.size();
        }
        CHECK(steps == 1);
        for (int index = 60; index < 90; ++index) {
            // The right foot lands at 87, unseen.
            CHECK(frames.draw({ heroTile(static_cast<float>(index) * frameSeconds) },
                {}).empty());
        }
        for (int index = 90; index < 120; ++index) {
            CHECK(frames.walkFrame(index).empty());
        }
    }
    // Nor is a hero taken up as it stops. Back on the ground with a foot in
    // the air and the walk already fading into standing, as after an undo
    // has walked it backward, the foot it sets down is no step.
    {
        Frames frames(skeletonsWith(walk()));
        for (int index = 0; index <= 10; ++index) {
            CHECK(frames.draw({ heroTile(static_cast<float>(index) * frameSeconds) },
                {}).empty());
        }
        for (int index = 11; index < 60; ++index) {
            CHECK(frames.draw(
                { heroTile(static_cast<float>(index - 11) * frameSeconds, standingClip) })
                      .empty());
        }
    }
    // Forgetting is the same as never having looked.
    {
        Frames frames(skeletonsWith(walk()));
        for (int index = 0; index < 27; ++index) {
            CHECK(frames.walkFrame(index).empty());
        }
        frames.tracker.forget();
        CHECK(frames.walkFrame(27).empty());
        std::size_t steps = 0;
        for (int index = 28; index < 120; ++index) {
            steps += frames.walkFrame(index).size();
        }
        CHECK(steps == 1);
    }
}

void testAFootThatShufflesLandsOnce()
{
    TEST("aFootThatShufflesLandsOnce");
    // The left foot comes down, lifts to twice its standing height, which is
    // not clear of the ground, and settles again.
    Frames frames(skeletonsWith({ .durationSeconds = 2.0f, .channels = {
        heights("toes.l", 2.0f, { 0.1f, 0.0f, 0.02f, 0.0f, 0.1f }, leftAcross),
        heights("toes.r", 2.0f, { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }, rightAcross),
    } }));
    std::vector<int> steps;
    for (int index = 0; index < 240; ++index) {
        if (!frames.walkFrame(index).empty()) {
            steps.push_back(index);
        }
    }
    CHECK(steps == std::vector<int>({ 27, 147 }));
}

void testAWalkFadingOutSetsItsFootDown()
{
    TEST("aWalkFadingOutSetsItsFootDown");
    Frames frames(skeletonsWith(walk()));
    // A third of a second into the walk the left foot is a third of the way
    // up. The hero stops: it is drawn fading into standing, as the renderer
    // fades it, and the foot comes down with the fade.
    for (int index = 0; index <= 10; ++index) {
        CHECK(frames.walkFrame(index).empty());
    }
    const int fadeFrames =
        static_cast<int>(std::ceil(config::playerAnimationFadeSeconds * 60.0f));
    std::vector<std::pair<int, GameplayFeedbackCue>> steps;
    for (int index = 11; index < 90; ++index) {
        for (const GameplayFeedbackCue& cue : frames.draw(
                 { heroTile(static_cast<float>(index - 11) * frameSeconds, standingClip) })) {
            steps.emplace_back(index, cue);
        }
    }
    CHECK(steps.size() == 1);
    if (steps.size() == 1) {
        CHECK(steps[0].first > 11);
        CHECK(steps[0].first <= 11 + fadeFrames);
        checkAt(steps[0].second, { 2.0f + leftAcross, 3.0f + ahead, 1.0f },
            "the foot that was in the air");
    }

    // Cut to standing with no fade, the foot is down at once.
    Frames cut(skeletonsWith(walk()));
    for (int index = 0; index <= 10; ++index) {
        CHECK(cut.walkFrame(index).empty());
    }
    RenderFrameData::Tile still = heroTile(0.0f, standingClip);
    still.animationCrossfades = false;
    CHECK(cut.draw({ still }).size() == 1);
    CHECK(cut.draw({ still }).empty());
}

void testAHeroTakingOffRaisesDustWithTheFootThatPushes()
{
    TEST("aHeroTakingOffRaisesDustWithTheFootThatPushes");
    // A run: each foot touches down for a moment once a loop, the left half
    // a second in and the right a second later, and between those both are
    // in the air.
    Frames frames(skeletonsWith({ .durationSeconds = 2.0f, .channels = {
        heights("toes.l", 2.0f, { 0.1f, 0.0f, 0.1f, 0.1f, 0.1f }, leftAcross),
        heights("toes.r", 2.0f, { 0.1f, 0.1f, 0.1f, 0.0f, 0.1f }, rightAcross),
    } }));
    for (int index = 0; index < 5; ++index) {
        CHECK(frames.draw({ heroTile(static_cast<float>(index) * frameSeconds, standingClip) })
                  .empty());
    }
    // The hero takes it up 0.31 seconds into the loop, fading in from
    // standing. The right foot goes up with the fade; the left, on its way
    // down in the clip, never gets clear of the ground it stood on, touches,
    // and then kicks up: past three times its standing height 0.65 seconds
    // into the loop. Nothing has landed, and that is the first step.
    std::vector<std::pair<int, GameplayFeedbackCue>> steps;
    for (int index = 0; index <= 120; ++index) {
        for (const GameplayFeedbackCue& cue :
             frames.walkFrame(index, 0.31f)) {
            steps.emplace_back(index, cue);
        }
    }
    CHECK(steps.size() == 2);
    if (steps.size() == 2) {
        CHECK(steps[0].first == 21);
        checkAt(steps[0].second, { 2.0f + leftAcross, 3.0f + ahead, 1.0f },
            "the foot that pushed off");
        CHECK(steps[0].second.outward == Vec2({ -1.0f, 0.0f }));
        // And then the run's own steps: the right foot down, 1.4375 seconds
        // into the loop.
        CHECK(steps[1].first == 68);
        checkAt(steps[1].second, { 2.0f + rightAcross, 3.0f + ahead, 1.0f },
            "the first foot to land");
    }
}

void testEachHeroKeepsItsOwnFeet()
{
    TEST("eachHeroKeepsItsOwnFeet");
    Frames frames(skeletonsWith(walk()));
    // Two heroes, the second a second further into the clip and elsewhere.
    std::vector<std::pair<int, GameplayFeedbackCue>> steps;
    for (int index = 0; index < 120; ++index) {
        RenderFrameData::Tile other =
            heroTile(static_cast<float>(index) * frameSeconds + 1.0f, walkClip, 9);
        other.position = { 5.0f, 0.0f };
        // And one of them drawn a second time, as through a portal: its feet
        // are the first's.
        RenderFrameData::Tile twice = heroTile(static_cast<float>(index) * frameSeconds);
        twice.position = { 8.0f, 8.0f };
        for (const GameplayFeedbackCue& cue : frames.draw(
                 { heroTile(static_cast<float>(index) * frameSeconds), other, twice },
                 { 7, 9 })) {
            steps.emplace_back(index, cue);
        }
    }
    CHECK(steps.size() == 4);
    if (steps.size() == 4) {
        // The second hero's right foot starts in the air and comes down as
        // the first's left does; a second later the other foot of each.
        CHECK(steps[0].first == 27);
        CHECK(steps[1].first == 27);
        checkAt(steps[0].second, { 2.0f + leftAcross, 3.0f + ahead, 1.0f }, "the first's left");
        checkAt(steps[1].second, { 5.0f + rightAcross, ahead, 1.0f }, "the second's right");
        CHECK(steps[2].first == 87);
        CHECK(steps[3].first == 87);
        checkAt(steps[2].second, { 2.0f + rightAcross, 3.0f + ahead, 1.0f }, "the first's right");
        checkAt(steps[3].second, { 5.0f + leftAcross, ahead, 1.0f }, "the second's left");
    }
}

void testSkeletonsAreNamedByTheManifest()
{
    TEST("skeletonsAreNamedByTheManifest");
    const AssetManifest manifest = AssetManifest::parse(R"json({
      "format": 1,
      "textures": [],
      "models": [
        { "name": "Hero", "path": "hero.glb", "geometry": "skinned", "role": "player",
          "rotateHalfTurn": true },
        { "name": "Knight", "path": "knight.glb", "geometry": "skinned" },
        { "name": "Witch", "path": "witch.glb" },
        { "name": "Enemy", "path": "enemy.glb", "geometry": "skinned", "role": "enemy" }
      ],
      "animations": [
        { "name": "Drive", "path": "robot.glb" },
        { "name": "Idle", "path": "a.glb", "clip": 3, "role": "player-idle" },
        { "name": "Move", "path": "b.glb", "clip": 7, "role": "player-move" },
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
    const HeroSkeletonSources sources = heroSkeletonSources(manifest, "assets");
    // The heroes the manifest has a skinned model for, and no other model.
    CHECK(sources.heroes.size() == 2);
    if (sources.heroes.size() == 2) {
        CHECK(sources.heroes[0].model == manifest.modelIdByName("Hero"));
        CHECK(sources.heroes[0].file == std::filesystem::path("assets") / "hero.glb");
        CHECK(sources.heroes[0].rotateHalfTurn);
        CHECK(sources.heroes[1].model == manifest.modelIdByName("Knight"));
        CHECK(!sources.heroes[1].rotateHalfTurn);
    }
    // Every clip, under the number a frame's tiles name it by, which counts
    // from one, and at the index in its file, which counts from nought.
    CHECK(sources.clips.size() == 8);
    if (sources.clips.size() == 8) {
        CHECK(sources.clips[2].animation == manifest.playerMoveAnimation());
        CHECK(sources.clips[2].file == std::filesystem::path("assets") / "b.glb");
        CHECK(sources.clips[2].index == 6u);
        CHECK(sources.clips[1].animation == manifest.playerIdleAnimation());
        CHECK(sources.clips[1].index == 2u);
    }
    CHECK(sources.standing == manifest.playerIdleAnimation());
}

// The shipped heroes and clips, through the same reading the game does.
void testShippedHeroesStepInEveryWalkingClip(const std::filesystem::path& root)
{
    TEST("shippedHeroesStepInEveryWalkingClip");
    const AssetManifest manifest = AssetManifest::loadFromFile(root / "manifest.json");
    const HeroSkeletonSources sources = heroSkeletonSources(manifest, root);
    // Every character a puzzle can name, and every clip the manifest has.
    CHECK(sources.heroes.size() == 10);
    CHECK(sources.clips.size() == manifest.animations().size());
    const HeroSkeletons skeletons = loadHeroSkeletons(sources);
    CHECK(skeletons.heroes.size() == 10);
    CHECK(skeletons.clips.size() == sources.clips.size());
    CHECK(skeletons.standing == manifest.playerIdleAnimation());

    FootfallTracker tracker;
    tracker.setSkeletons(skeletons);
    FrameArena arena("footfall tests", 64 * 1024);
    const std::vector<RenderAnimation> walking {
        manifest.playerMoveAnimation(),
        manifest.playerPushAnimation(),
        manifest.playerPullAnimation(),
    };
    uint64_t instance = 0;
    float clock = 0.0f;
    for (const HeroSkeletons::Hero& hero : skeletons.heroes) {
        // Only the bones were kept.
        CHECK(hero.skeleton.vertices.empty());
        CHECK(hero.standingHeight > 0.004f);
        CHECK(hero.standingHeight < 0.03f);
        for (const RenderAnimation animation : walking) {
            const auto found = std::ranges::find(
                skeletons.clips, animation, &HeroSkeletons::Clip::animation);
            CHECK(found != skeletons.clips.end());
            if (found == skeletons.clips.end()) {
                continue;
            }
            const GltfAnimationClip& clip = found->clip;
            const std::string context = manifest.model(hero.model).name + " in " +
                manifest.animation(animation).name;
            // How far each foot bone swings in this clip.
            std::array<float, 2> lowest { 1.0f, 1.0f };
            std::array<float, 2> highest { 0.0f, 0.0f };
            const auto height = [&](std::size_t foot, float seconds) {
                const SkinnedPoseMatrices pose = sampleGltfSkinPose(hero.skeleton, clip, seconds);
                return transformPoint(hero.modelFromSource, transformPoint(
                    pose.nodeMatrices[foot == 0 ? hero.leftFoot : hero.rightFoot],
                    Vec3 {}));
            };
            for (int sample = 0; sample < 240; ++sample) {
                for (std::size_t foot = 0; foot < 2; ++foot) {
                    const float z = height(foot,
                        clip.durationSeconds * static_cast<float>(sample) / 240.0f).z;
                    lowest[foot] = std::min(lowest[foot], z);
                    highest[foot] = std::max(highest[foot], z);
                }
            }
            // On the spot, at the frame rates the game is likely to be drawn
            // at: two steps a loop, a left and a right, each on a frame the
            // foot is all but as low as it goes, at the place its bone is.
            for (const float rate : { 30.0f, 60.0f, 144.0f }) {
                ++instance;
                const int loopFrames =
                    static_cast<int>(std::lround(clip.durationSeconds * rate));
                std::vector<std::pair<float, GameplayFeedbackCue>> steps;
                for (int index = 0; index < loopFrames * 4; ++index) {
                    const float seconds = static_cast<float>(index) / rate;
                    RenderFrameData frame;
                    frame.tiles.push_back({
                        .height = 1.0f,
                        .model = hero.model,
                        .animation = animation,
                        .animationInstanceId = instance,
                        .animationTimeSeconds = seconds,
                    });
                    clock += 1.0f / rate;
                    frame.animationTransitionTimeSeconds = clock;
                    arena.reset();
                    for (const GameplayFeedbackCue& cue : tracker.update(
                             frame, std::vector<uint64_t> { instance }, walking, arena)) {
                        // The first loop begins with the feet wherever the
                        // clip has them.
                        if (index >= loopFrames) {
                            steps.emplace_back(seconds, cue);
                        }
                    }
                }
                CHECK_MESSAGE(steps.size() == 6, context.c_str());
                for (std::size_t index = 0; index < steps.size(); ++index) {
                    const GameplayFeedbackCue& cue = steps[index].second;
                    const std::size_t foot = cue.outward.x < 0.0f ? 0 : 1;
                    if (index > 0) {
                        CHECK_MESSAGE(cue.outward.x * steps[index - 1].second.outward.x < 0.0f,
                            context.c_str());
                    }
                    const Vec3 place = height(foot, steps[index].first);
                    CHECK_MESSAGE(std::abs(cue.position.x - place.x) < 1.0e-4f, context.c_str());
                    CHECK_MESSAGE(std::abs(cue.position.y - place.y) < 1.0e-4f, context.c_str());
                    CHECK_MESSAGE(cue.position.z == 0.0f, context.c_str());
                    CHECK_MESSAGE(place.z - lowest[foot] <
                        (highest[foot] - lowest[foot]) * 0.15f, context.c_str());
                    // Its own side of the hero, and under it: a foot comes
                    // down within a fifth of a tile of the middle.
                    CHECK_MESSAGE((place.x < 0.5f) == (foot == 0), context.c_str());
                    CHECK_MESSAGE(std::abs(place.x - 0.5f) < 0.2f, context.c_str());
                    CHECK_MESSAGE(std::abs(place.y - 0.5f) < 0.2f, context.c_str());
                }
            }
        }
    }
}

} // namespace

int main()
{
    testAFootIsFoundOnTheFrameItComesDown();
    testDustIsWhereTheHeroIsDrawn();
    testOnlyAWalkingHeroOnGroundIsWatched();
    testAFootThatShufflesLandsOnce();
    testAWalkFadingOutSetsItsFootDown();
    testAHeroTakingOffRaisesDustWithTheFootThatPushes();
    testEachHeroKeepsItsOwnFeet();
    testSkeletonsAreNamedByTheManifest();
    testShippedHeroesStepInEveryWalkingClip(testAssetRoot());

    if (failures == 0) {
        std::cout << "FootfallTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "FootfallTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
