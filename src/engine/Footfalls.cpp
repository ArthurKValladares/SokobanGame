#include "engine/Footfalls.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/render/GltfMesh.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace sokoban {
namespace {

constexpr std::array walkingUses {
    AnimationUse::PlayerMove,
    AnimationUse::PlayerPush,
    AnimationUse::PlayerPull,
};

constexpr std::array heroes {
    CharacterType::Lorekeeper,
    CharacterType::Rogue,
    CharacterType::Knight,
    CharacterType::Druid,
    CharacterType::Witch,
    CharacterType::Bard,
    CharacterType::Cleric,
    CharacterType::Ranger,
    CharacterType::CrystalDruid,
};

// Shares of a foot's vertical travel. Below the first it is on the ground;
// it has to rise past the second before coming down counts as a new step, so
// a foot that shuffles on the ground does not land again and again. The
// first has to be small. A running foot comes down steeply but not at once:
// one called grounded a sixth of the way up is two frames from touching, and
// in two frames a hero is more than a tenth of a tile further on, which
// leaves its dust visibly behind the step.
constexpr float groundedShare = 0.05f;
constexpr float liftedShare = 0.5f;
// Clips are keyed at thirty frames a second. Eight times that puts a
// footfall within half a millisecond after interpolation.
constexpr float samplesPerSecond = 240.0f;

[[nodiscard]] std::optional<std::size_t> footNode(
    const SkinnedMeshData& skeleton, char side)
{
    for (const std::string_view bone : { "toes.", "foot." }) {
        const std::string name = std::string(bone) + side;
        const auto node = std::ranges::find(
            skeleton.nodes, name, &SkeletonNode::name);
        if (node != skeleton.nodes.end()) {
            return static_cast<std::size_t>(node - skeleton.nodes.begin());
        }
    }
    return std::nullopt;
}

// One foot through the loop, in the model's own space: z is up, and a tile
// is one unit with its middle at a half.
void appendFootfalls(
    std::vector<Footfall>& footfalls, bool left, const std::vector<Vec3>& places)
{
    const auto [lowest, highest] = std::ranges::minmax_element(places, {}, &Vec3::z);
    const float travel = highest->z - lowest->z;
    if (!(travel > 1.0e-5f)) {
        return;
    }
    const float grounded = lowest->z + travel * groundedShare;
    const float lifted = lowest->z + travel * liftedShare;
    const std::size_t count = places.size();
    // Begin at the top of the swing, where the foot is certainly in the air,
    // and go once round the loop from there.
    const std::size_t first = static_cast<std::size_t>(highest - places.begin());
    bool inTheAir = true;
    for (std::size_t step = 1; step <= count; ++step) {
        const Vec3& now = places[(first + step) % count];
        const Vec3& before = places[(first + step - 1) % count];
        if (inTheAir && now.z <= grounded) {
            const float fall = before.z - now.z;
            const float share = fall > 0.0f
                ? std::clamp((before.z - grounded) / fall, 0.0f, 1.0f)
                : 1.0f;
            float time = (static_cast<float>((first + step - 1) % count) + share) /
                static_cast<float>(count);
            time -= std::floor(time);
            footfalls.push_back({
                .left = left,
                .normalizedTime = time,
                .offset = { before.x + (now.x - before.x) * share - 0.5f,
                    before.y + (now.y - before.y) * share - 0.5f },
            });
            inTheAir = false;
        } else if (!inTheAir && now.z >= lifted) {
            inTheAir = true;
        }
    }
}

[[nodiscard]] std::optional<std::size_t> useIndex(AnimationUse use)
{
    const auto found = std::ranges::find(walkingUses, use);
    return found == walkingUses.end()
        ? std::nullopt
        : std::optional(static_cast<std::size_t>(found - walkingUses.begin()));
}

} // namespace

std::vector<Footfall> findFootfalls(
    const SkinnedMeshData& skeleton, const GltfAnimationClip& clip)
{
    std::vector<Footfall> footfalls;
    const std::optional<std::size_t> leftNode = footNode(skeleton, 'l');
    const std::optional<std::size_t> rightNode = footNode(skeleton, 'r');
    if ((!leftNode && !rightNode) || !(clip.durationSeconds > 0.0f)) {
        return footfalls;
    }
    // The model's space, not the file's: the same transform the renderer
    // fits the mesh into a tile with decides which way is up and where in
    // the tile the feet are.
    const Mat4 modelFromSource = makeGltfSourceTransform(
        skeleton.sourceMinimum, skeleton.sourceMaximum,
        GltfMeshLoadOptions {
            .preserveAspectRatio = skeleton.preserveAspectRatio,
            .preserveSourceScale = skeleton.preserveSourceScale,
            .rotateHalfTurn = skeleton.rotateHalfTurn,
        }).modelFromSource;
    const std::size_t count = std::max<std::size_t>(64,
        static_cast<std::size_t>(std::ceil(clip.durationSeconds * samplesPerSecond)));
    std::vector<Vec3> leftPlaces;
    std::vector<Vec3> rightPlaces;
    leftPlaces.reserve(count);
    rightPlaces.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        const float time = clip.durationSeconds *
            static_cast<float>(index) / static_cast<float>(count);
        const SkinnedPoseMatrices pose = sampleGltfSkinPose(skeleton, clip, time);
        const auto place = [&](std::size_t node) {
            return transformPoint(modelFromSource,
                transformPoint(pose.nodeMatrices[node], Vec3 {}));
        };
        if (leftNode) {
            leftPlaces.push_back(place(*leftNode));
        }
        if (rightNode) {
            rightPlaces.push_back(place(*rightNode));
        }
    }
    if (leftNode) {
        appendFootfalls(footfalls, true, leftPlaces);
    }
    if (rightNode) {
        appendFootfalls(footfalls, false, rightPlaces);
    }
    std::ranges::sort(footfalls, {}, &Footfall::normalizedTime);
    return footfalls;
}

std::span<const AnimationUse> footfallAnimationUses()
{
    return walkingUses;
}

std::span<const Footfall> HeroFootfalls::of(
    CharacterType character, AnimationUse use) const
{
    const std::size_t hero = static_cast<std::size_t>(character);
    const std::optional<std::size_t> index = useIndex(use);
    if (hero >= footfalls_.size() || !index) {
        return {};
    }
    return footfalls_[hero][*index];
}

void HeroFootfalls::set(
    CharacterType character, AnimationUse use, std::vector<Footfall> footfalls)
{
    const std::size_t hero = static_cast<std::size_t>(character);
    const std::optional<std::size_t> index = useIndex(use);
    if (hero < footfalls_.size() && index) {
        footfalls_[hero][*index] = std::move(footfalls);
    }
}

bool HeroFootfalls::empty() const
{
    return std::ranges::all_of(footfalls_, [](const auto& hero) {
        return std::ranges::all_of(hero, &std::vector<Footfall>::empty);
    });
}

HeroFootfallSources heroFootfallSources(
    const AssetManifest& manifest,
    const AnimationCatalog& catalog,
    const std::filesystem::path& assetRoot)
{
    HeroFootfallSources sources;
    sources.heroScale = manifest.tileScale(TileType::Player);
    for (const CharacterType character : heroes) {
        try {
            const AssetManifest::Model& model =
                manifest.model(manifest.characterModel(character));
            if (model.geometry != ModelGeometry::Skinned) {
                continue;
            }
            sources.heroes.push_back({
                .character = character,
                .model = assetRoot / model.path,
                .preserveAspectRatio = model.preserveAspectRatio,
                .preserveSourceScale = model.preserveSourceScale,
                .rotateHalfTurn = model.rotateHalfTurn,
            });
        } catch (const std::exception&) {
            // The manifest names no model for this hero.
        }
    }
    for (const AnimationUse use : walkingUses) {
        const AssetManifest::Animation& animation =
            manifest.animation(catalog.animation(use));
        sources.clips.push_back({
            .use = use,
            .file = assetRoot / animation.path,
            .index = animationIndexFromManifestClip(animation.clip),
        });
    }
    return sources;
}

HeroFootfalls loadHeroFootfalls(const HeroFootfallSources& sources)
{
    std::vector<GltfAnimationClip> clips;
    clips.reserve(sources.clips.size());
    for (const HeroFootfallSources::Clip& clip : sources.clips) {
        clips.push_back(loadGltfAnimationClip(clip.file, clip.index));
    }
    HeroFootfalls footfalls;
    for (const HeroFootfallSources::Hero& hero : sources.heroes) {
        const SkinnedMeshData skeleton = loadGltfSkinnedMesh(
            hero.model,
            GltfMeshLoadOptions {
                .preserveAspectRatio = hero.preserveAspectRatio,
                .preserveSourceScale = hero.preserveSourceScale,
                .rotateHalfTurn = hero.rotateHalfTurn,
            });
        for (std::size_t index = 0; index < clips.size(); ++index) {
            std::vector<Footfall> found = findFootfalls(skeleton, clips[index]);
            // A hero is drawn scaled about the middle of its tile, and its
            // feet with it.
            for (Footfall& footfall : found) {
                footfall.offset.x *= sources.heroScale;
                footfall.offset.y *= sources.heroScale;
            }
            footfalls.set(hero.character, sources.clips[index].use, std::move(found));
        }
    }
    return footfalls;
}

} // namespace sokoban
