#include "TestAssetRoot.hpp"
#include "TestHarness.hpp"

#include "engine/AnimationCatalog.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/Footfalls.hpp"
#include "engine/render/GltfMesh.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace sokoban;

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
    float across = 0.0f, float back = 0.0f)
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

// The feet and the moments, whatever the places.
bool sameSteps(const std::vector<Footfall>& first, const std::vector<Footfall>& second)
{
    return std::ranges::equal(first, second, [](const Footfall& a, const Footfall& b) {
        return a.left == b.left && std::abs(a.normalizedTime - b.normalizedTime) < 1.0e-4f;
    });
}

void testFootfallsAreWhereAFootComesDown()
{
    TEST("footfallsAreWhereAFootComesDown");
    const SkinnedMeshData feet = makeFeet();
    // Two seconds. The left foot is up at the start, down from a quarter of
    // the way through to three quarters, and up again; the right foot does
    // the same half a loop later. Each keeps to its own place on the ground.
    const GltfAnimationClip walk { .durationSeconds = 2.0f, .channels = {
        heights("toes.l", 2.0f, { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f }, 0.42f, -0.6f),
        heights("toes.r", 2.0f, { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f }, 0.58f, -0.7f),
    } };
    const std::vector<Footfall> found = findFootfalls(feet, walk);
    CHECK(found.size() == 2);
    if (found.size() == 2) {
        // Down means within the lowest twentieth of its travel, which a foot
        // falling for a quarter of the clip reaches 95 percent of the way.
        CHECK(found[0].left);
        checkNear(found[0].normalizedTime, 0.25f * 0.95f, "left foot down", 0.002f);
        CHECK(!found[1].left);
        checkNear(found[1].normalizedTime, 0.5f + 0.25f * 0.95f, "right foot down", 0.002f);
        // From the middle of the tile, which is at a half: across as the
        // file has it, and ahead where the file has it back.
        checkNear(found[0].offset.x, -0.08f, "left foot's side", 1.0e-4f);
        checkNear(found[0].offset.y, 0.1f, "left foot ahead", 1.0e-4f);
        checkNear(found[1].offset.x, 0.08f, "right foot's side", 1.0e-4f);
        checkNear(found[1].offset.y, 0.2f, "right foot ahead", 1.0e-4f);
    }

    // The same clip twice as long has the same footfalls: they are places in
    // the loop, not times.
    GltfAnimationClip slow = walk;
    slow.durationSeconds = 4.0f;
    for (AnimationChannel& channel : slow.channels) {
        for (float& time : channel.keyframes.times) {
            time *= 2.0f;
        }
    }
    CHECK(sameSteps(findFootfalls(feet, slow), found));

    // Nor do the height of the ground and the size of the stride matter.
    GltfAnimationClip high = walk;
    for (AnimationChannel& channel : high.channels) {
        for (Vec4& value : channel.keyframes.values) {
            value.y = 30.0f + value.y * 0.01f;
        }
    }
    CHECK(sameSteps(findFootfalls(feet, high), found));

    // A foot that travels as it comes down is placed where it is when it
    // arrives, not where it set out from.
    GltfAnimationClip striding = walk;
    for (std::size_t key = 0; key < 5; ++key) {
        striding.channels[0].keyframes.values[key].z = -0.5f - 0.4f * static_cast<float>(key);
    }
    const std::vector<Footfall> strode = findFootfalls(feet, striding);
    CHECK(strode.size() == 2);
    if (strode.size() == 2) {
        checkNear(strode[0].offset.y, 0.4f * 0.95f, "where the foot arrives", 0.005f);
    }
}

void testAFootHasToLiftToLandAgain()
{
    TEST("aFootHasToLiftToLandAgain");
    const SkinnedMeshData feet = makeFeet();
    // The left foot comes down once and then shuffles: up a third of the way
    // and back, which is no step. The right foot takes two.
    const GltfAnimationClip shuffle { .durationSeconds = 1.0f, .channels = {
        heights("toes.l", 1.0f, { 1.0f, 0.0f, 0.3f, 0.0f, 0.3f, 0.0f, 0.0f, 0.0f, 1.0f }),
        heights("toes.r", 1.0f, { 1.0f, 0.0f, 1.0f, 0.0f, 1.0f }),
    } };
    const std::vector<Footfall> found = findFootfalls(feet, shuffle);
    CHECK(std::ranges::count(found, true, &Footfall::left) == 1);
    CHECK(std::ranges::count(found, false, &Footfall::left) == 2);
    CHECK(std::ranges::is_sorted(found, {}, &Footfall::normalizedTime));
    for (const Footfall& footfall : found) {
        CHECK(footfall.normalizedTime >= 0.0f && footfall.normalizedTime < 1.0f);
    }

    // A foot that is down where the clip begins landed at the end of the
    // loop before.
    const GltfAnimationClip wrapped { .durationSeconds = 1.0f, .channels = {
        heights("toes.l", 1.0f, { 0.0f, 0.0f, 1.0f, 1.0f, 0.0f }),
    } };
    const std::vector<Footfall> late = findFootfalls(feet, wrapped);
    CHECK(late.size() == 1);
    if (late.size() == 1) {
        CHECK(late[0].left);
        checkNear(late[0].normalizedTime, 0.75f + 0.25f * 0.95f, "landing before the loop", 0.002f);
    }
}

void testSkeletonsWithoutFeetOrStepsHaveNoFootfalls()
{
    TEST("skeletonsWithoutFeetOrStepsHaveNoFootfalls");
    const GltfAnimationClip walk { .durationSeconds = 1.0f, .channels = {
        heights("toes.l", 1.0f, { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f }),
        heights("foot.l", 1.0f, { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f }),
        heights("wheel.l", 1.0f, { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f }),
    } };
    CHECK(findFootfalls(makeFeet(), walk).size() == 1);
    // An ankle will do where a rig has no toes, and nothing else will.
    CHECK(findFootfalls(makeFeet("foot.l", "foot.r"), walk).size() == 1);
    CHECK(findFootfalls(makeFeet("wheel.l", "wheel.r"), walk).empty());

    // Standing still, and a clip of no length.
    const GltfAnimationClip idle { .durationSeconds = 1.0f, .channels = {
        heights("toes.l", 1.0f, { 0.2f, 0.2f, 0.2f }),
    } };
    CHECK(findFootfalls(makeFeet(), idle).empty());
    GltfAnimationClip empty = walk;
    empty.durationSeconds = 0.0f;
    CHECK(findFootfalls(makeFeet(), empty).empty());
}

void testHeroFootfallsAreKeptByHeroAndUse()
{
    TEST("heroFootfallsAreKeptByHeroAndUse");
    HeroFootfalls footfalls;
    CHECK(footfalls.empty());
    CHECK(footfalls.of(CharacterType::Knight, AnimationUse::PlayerMove).empty());
    const std::vector<Footfall> stride {
        { .left = true, .normalizedTime = 0.25f, .offset = { -0.1f, 0.2f } } };
    footfalls.set(CharacterType::Knight, AnimationUse::PlayerPush, stride);
    CHECK(!footfalls.empty());
    CHECK(std::ranges::equal(
        footfalls.of(CharacterType::Knight, AnimationUse::PlayerPush), stride));
    CHECK(footfalls.of(CharacterType::Knight, AnimationUse::PlayerMove).empty());
    CHECK(footfalls.of(CharacterType::Bard, AnimationUse::PlayerPush).empty());
    // Only walking has footfalls. Anything else is neither kept nor found.
    footfalls.set(CharacterType::Knight, AnimationUse::PlayerIdle, stride);
    CHECK(footfalls.of(CharacterType::Knight, AnimationUse::PlayerIdle).empty());
    CHECK(std::ranges::find(footfallAnimationUses(), AnimationUse::PlayerIdle) ==
        footfallAnimationUses().end());
    CHECK(footfallAnimationUses().size() == 3);
}

// The shipped heroes and clips, through the same reading the game does.
void testShippedHeroesWalkOnTheirOwnFeet(const std::filesystem::path& root)
{
    TEST("shippedHeroesWalkOnTheirOwnFeet");
    const AssetManifest manifest = AssetManifest::loadFromFile(root / "manifest.json");
    const AnimationCatalog catalog =
        AnimationCatalog::loadFromFile(root / "animation_catalog.json", manifest);
    const HeroFootfallSources sources = heroFootfallSources(manifest, catalog, root);
    // Every character a level can name.
    CHECK(sources.heroes.size() == 9);
    CHECK(sources.clips.size() == 3);
    checkNear(sources.heroScale, manifest.tileScale(TileType::Player), "the hero's scale");
    const HeroFootfalls footfalls = loadHeroFootfalls(sources);

    for (const HeroFootfallSources::Hero& hero : sources.heroes) {
        for (const AnimationUse use : footfallAnimationUses()) {
            const std::string context = std::string(characterTypeName(hero.character)) +
                " " + std::string(animationUseId(use));
            const std::span<const Footfall> found = footfalls.of(hero.character, use);
            // A step with each foot, half a loop apart.
            CHECK_MESSAGE(found.size() == 2, context.c_str());
            if (found.size() != 2) {
                continue;
            }
            CHECK_MESSAGE(found[0].left != found[1].left, context.c_str());
            CHECK_MESSAGE(std::abs(found[1].normalizedTime -
                found[0].normalizedTime - 0.5f) < 0.05f, context.c_str());
            // The heroes share a skeleton, and so the moments.
            const std::span<const Footfall> paladin = footfalls.of(CharacterType::Rogue, use);
            CHECK_MESSAGE(sameSteps({ found.begin(), found.end() },
                { paladin.begin(), paladin.end() }), context.c_str());
            for (const Footfall& footfall : found) {
                // Each foot to its own side, the two a foot's width or so
                // apart, and somewhere under the hero: a tile is one unit.
                CHECK_MESSAGE(std::abs(footfall.offset.x) < 0.25f &&
                    std::abs(footfall.offset.y) < 0.3f, context.c_str());
            }
            const Footfall& left = found[0].left ? found[0] : found[1];
            const Footfall& right = found[0].left ? found[1] : found[0];
            CHECK_MESSAGE(right.offset.x - left.offset.x > 0.1f &&
                right.offset.x - left.offset.x < 0.25f, context.c_str());
        }
    }

    // The places are each model's own. A knight stands further back in its
    // tile than a lorekeeper, by more than a tenth of it: the measure that
    // put one fixed spot behind every hero's foot but one.
    const float knight =
        footfalls.of(CharacterType::Knight, AnimationUse::PlayerMove).front().offset.y;
    const float lorekeeper =
        footfalls.of(CharacterType::Lorekeeper, AnimationUse::PlayerMove).front().offset.y;
    CHECK(lorekeeper - knight > 0.1f);

    // And they are the bones': at each footfall the toes are on the ground,
    // having come down to it, at the place the table gives, once the model
    // is drawn at the hero's scale about the middle of its tile.
    for (const HeroFootfallSources::Hero& hero : sources.heroes) {
        if (hero.character != CharacterType::Knight &&
            hero.character != CharacterType::Lorekeeper) {
            continue;
        }
        const GltfMeshLoadOptions options {
            .preserveAspectRatio = hero.preserveAspectRatio,
            .preserveSourceScale = hero.preserveSourceScale,
            .rotateHalfTurn = hero.rotateHalfTurn,
        };
        const SkinnedMeshData skeleton = loadGltfSkinnedMesh(hero.model, options);
        const Mat4 modelFromSource = makeGltfSourceTransform(
            skeleton.sourceMinimum, skeleton.sourceMaximum, options).modelFromSource;
        const auto node = [&](std::string_view name) {
            return static_cast<std::size_t>(
                std::ranges::find(skeleton.nodes, name, &SkeletonNode::name) -
                skeleton.nodes.begin());
        };
        for (const HeroFootfallSources::Clip& source : sources.clips) {
            const std::string context = std::string(characterTypeName(hero.character)) +
                " " + std::string(animationUseId(source.use));
            const GltfAnimationClip clip = loadGltfAnimationClip(source.file, source.index);
            for (const Footfall& footfall : footfalls.of(hero.character, source.use)) {
                const auto toes = [&](float normalizedTime) {
                    const float loop = normalizedTime - std::floor(normalizedTime);
                    const SkinnedPoseMatrices pose = sampleGltfSkinPose(
                        skeleton, clip, clip.durationSeconds * loop);
                    return transformPoint(modelFromSource, transformPoint(
                        pose.nodeMatrices[node(footfall.left ? "toes.l" : "toes.r")],
                        Vec3 {}));
                };
                const Vec3 landed = toes(footfall.normalizedTime);
                const Vec3 before = toes(footfall.normalizedTime - 0.08f);
                CHECK_MESSAGE(landed.z < 0.02f, context.c_str());
                CHECK_MESSAGE(before.z > landed.z + 0.015f, context.c_str());
                CHECK_MESSAGE(std::abs((landed.x - 0.5f) * sources.heroScale -
                    footfall.offset.x) < 0.005f, context.c_str());
                CHECK_MESSAGE(std::abs((landed.y - 0.5f) * sources.heroScale -
                    footfall.offset.y) < 0.005f, context.c_str());
                // And all but touching: within a twentieth of how far the
                // foot swings of the lowest it ever is.
                float lowest = landed.z;
                float highest = landed.z;
                for (int sample = 0; sample < 96; ++sample) {
                    const float height = toes(static_cast<float>(sample) / 96.0f).z;
                    lowest = std::min(lowest, height);
                    highest = std::max(highest, height);
                }
                CHECK_MESSAGE(landed.z - lowest < (highest - lowest) * 0.07f, context.c_str());
            }
        }
    }
}

// A manifest with one hero, as a test fixture has.
void testAManifestWithoutAHeroHasNoFootfallsForIt()
{
    TEST("aManifestWithoutAHeroHasNoFootfallsForIt");
    const AssetManifest manifest = AssetManifest::parse(R"json({
      "format": 1,
      "textures": [],
      "models": [
        { "name": "Hero", "path": "hero.glb", "geometry": "skinned", "role": "player",
          "rotateHalfTurn": true },
        { "name": "Enemy", "path": "enemy.glb", "geometry": "skinned", "role": "enemy" }
      ],
      "animations": [
        { "name": "Idle", "path": "a.glb", "role": "player-idle" },
        { "name": "Move", "path": "walk.glb", "clip": 3, "role": "player-move" },
        { "name": "Push", "path": "a.glb", "role": "player-push" },
        { "name": "Pull", "path": "a.glb", "role": "player-pull" },
        { "name": "Death", "path": "a.glb", "role": "player-death" },
        { "name": "DeadIdle", "path": "a.glb", "role": "player-dead-idle" },
        { "name": "EnemyAttack", "path": "a.glb", "role": "enemy-attack" }
      ],
      "tiles": [
        { "tile": "Player", "model": "Hero", "scale": 1.25 },
        { "tile": "Enemy", "model": "Enemy" }
      ]
    })json");
    const AnimationCatalog catalog = AnimationCatalog::parse(R"json({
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
    const HeroFootfallSources sources = heroFootfallSources(manifest, catalog, "assets");
    // The player model is the paladin's. Nobody else has one here.
    CHECK(sources.heroes.size() == 1);
    if (sources.heroes.size() == 1) {
        CHECK(sources.heroes[0].character == CharacterType::Rogue);
        CHECK(sources.heroes[0].model == std::filesystem::path("assets") / "hero.glb");
        CHECK(sources.heroes[0].rotateHalfTurn);
    }
    checkNear(sources.heroScale, 1.25f, "the fixture's scale");
    CHECK(sources.clips.size() == 3);
    if (sources.clips.size() == 3) {
        CHECK(sources.clips[0].use == AnimationUse::PlayerMove);
        CHECK(sources.clips[0].file == std::filesystem::path("assets") / "walk.glb");
        // A manifest counts clips from one.
        CHECK(sources.clips[0].index == 2u);
    }
}

} // namespace

int main()
{
    testFootfallsAreWhereAFootComesDown();
    testAFootHasToLiftToLandAgain();
    testSkeletonsWithoutFeetOrStepsHaveNoFootfalls();
    testHeroFootfallsAreKeptByHeroAndUse();
    testAManifestWithoutAHeroHasNoFootfallsForIt();
    testShippedHeroesWalkOnTheirOwnFeet(testAssetRoot());

    if (failures == 0) {
        std::cout << "FootfallTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "FootfallTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
