#include "engine/Footfalls.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/Character.hpp"
#include "engine/FrameArray.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/Level.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/IsoScenePreparer.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace sokoban {
namespace {

constexpr std::array heroCharacters {
    CharacterType::Lorekeeper,
    CharacterType::Rogue,
    CharacterType::Knight,
    CharacterType::Druid,
    CharacterType::Witch,
    CharacterType::Bard,
    CharacterType::Cleric,
    CharacterType::Ranger,
    CharacterType::CrystalDruid,
    CharacterType::Engineer,
};

// Heights a foot bone is judged by, as multiples of the height it is at when
// its hero stands. At or below the first it is on the ground; it has to rise
// past the second before coming down counts as a step, so a foot that
// shuffles on the ground does not land again and again.
//
// The first is a little over one so that a foot set down as a walk fades out
// into standing counts, and little enough that a running foot is within a
// frame of its lowest when it is called down: called down two frames early,
// its dust is left a tenth of a tile behind the step. The second is under
// half of how high the lowest-stepping clip, the push, lifts a foot.
constexpr float groundedHeights = 1.25f;
constexpr float liftedHeights = 3.0f;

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

// Where a bone is in the model's unit tile: x and y across it from a corner,
// z up from the ground under it.
[[nodiscard]] Vec3 bonePlace(
    const HeroSkeletons::Hero& hero, const SkinnedPoseMatrices& pose, std::size_t node)
{
    return transformPoint(hero.modelFromSource,
        transformPoint(pose.nodeMatrices[node], Vec3 {}));
}

} // namespace

HeroSkeletonSources heroSkeletonSources(
    const AssetManifest& manifest, const std::filesystem::path& assetRoot)
{
    HeroSkeletonSources sources;
    sources.standing = manifest.playerIdleAnimation();
    for (const CharacterType character : heroCharacters) {
        try {
            const RenderModel id = manifest.characterModel(character);
            const AssetManifest::Model& model = manifest.model(id);
            // Two heroes may be drawn with one model.
            if (model.geometry != ModelGeometry::Skinned ||
                std::ranges::find(sources.heroes, id, &HeroSkeletonSources::Hero::model) !=
                    sources.heroes.end()) {
                continue;
            }
            sources.heroes.push_back({
                .model = id,
                .file = assetRoot / model.path,
                .preserveAspectRatio = model.preserveAspectRatio,
                .preserveSourceScale = model.preserveSourceScale,
                .rotateHalfTurn = model.rotateHalfTurn,
            });
        } catch (const std::exception&) {
            // The manifest names no model for this hero.
        }
    }
    for (std::size_t index = 0; index < manifest.animations().size(); ++index) {
        const AssetManifest::Animation& animation = manifest.animations()[index];
        sources.clips.push_back({
            .animation = RenderAnimation { static_cast<uint32_t>(index + 1) },
            .file = assetRoot / animation.path,
            .index = animationIndexFromManifestClip(animation.clip),
        });
    }
    return sources;
}

HeroSkeletons loadHeroSkeletons(const HeroSkeletonSources& sources)
{
    HeroSkeletons skeletons;
    skeletons.standing = sources.standing;
    for (const HeroSkeletonSources::Clip& clip : sources.clips) {
        try {
            skeletons.clips.push_back({
                .animation = clip.animation,
                .clip = loadGltfAnimationClip(clip.file, clip.index),
            });
        } catch (const std::exception&) {
            // The renderer draws the standing clip in its place, and so does
            // the tracker.
        }
    }
    const auto standing = std::ranges::find(
        skeletons.clips, sources.standing, &HeroSkeletons::Clip::animation);
    // With no clip to stand in, a hero stands as its file has it at rest.
    const GltfAnimationClip rest;
    for (const HeroSkeletonSources::Hero& source : sources.heroes) {
        const GltfMeshLoadOptions options {
            .preserveAspectRatio = source.preserveAspectRatio,
            .preserveSourceScale = source.preserveSourceScale,
            .rotateHalfTurn = source.rotateHalfTurn,
        };
        HeroSkeletons::Hero hero {
            .model = source.model,
            .skeleton = loadGltfSkinnedMesh(source.file, options),
        };
        const std::optional<std::size_t> left = footNode(hero.skeleton, 'l');
        const std::optional<std::size_t> right = footNode(hero.skeleton, 'r');
        if (!left || !right) {
            continue;
        }
        hero.leftFoot = *left;
        hero.rightFoot = *right;
        // The same transform the renderer fits the mesh into a tile with:
        // it decides which way is up and where in the tile the feet are.
        hero.modelFromSource = makeGltfSourceTransform(
            hero.skeleton.sourceMinimum, hero.skeleton.sourceMaximum, options).modelFromSource;
        // Only the bones are wanted from here on.
        hero.skeleton.vertices = {};
        hero.skeleton.indices = {};
        hero.skeleton.materials = {};
        hero.skeleton.attachments = {};
        const SkinnedPoseMatrices pose = sampleGltfSkinPose(
            hero.skeleton, standing != skeletons.clips.end() ? standing->clip : rest, 0.0f);
        hero.standingHeight = std::max(
            bonePlace(hero, pose, hero.leftFoot).z, bonePlace(hero, pose, hero.rightFoot).z);
        if (hero.standingHeight > 0.0f) {
            skeletons.heroes.push_back(std::move(hero));
        }
    }
    return skeletons;
}

void FootfallTracker::setSkeletons(HeroSkeletons skeletons)
{
    heroes_ = std::move(skeletons.heroes);
    poses_.clear();
    // What the renderer's own controller is told, so that a clip that is
    // missing is stood in for by the same one.
    poses_.configure(skeletons.standing);
    for (HeroSkeletons::Clip& clip : skeletons.clips) {
        poses_.setClip(clip.animation, std::move(clip.clip));
    }
    walkers_.clear();
    landed_.clear();
}

void FootfallTracker::forget()
{
    walkers_.clear();
}

bool FootfallTracker::tracks(RenderModel model, RenderAnimation animation) const
{
    return poses_.hasClip(animation) &&
        std::ranges::find(heroes_, model, &HeroSkeletons::Hero::model) != heroes_.end();
}

bool FootfallTracker::following(uint64_t instance) const
{
    return std::ranges::find(walkers_, instance, &Walker::instance) != walkers_.end();
}

std::span<const GameplayFeedbackCue> FootfallTracker::update(
    const RenderFrameData& frame,
    std::span<const uint64_t> heroesOnGround,
    std::span<const RenderAnimation> walking,
    FrameArena& arena)
{
    landed_.clear();
    if (!ready()) {
        return landed_;
    }
    ++frame_;
    // Every animated tile, as the renderer does it: which clip each instance
    // is fading from is carried from one frame to the next in there.
    const FrameArray<AnimationController::InstanceSkinningRequest> requests =
        poses_.updateInstances(frame, arena);
    const auto walks = [&](const GltfAnimationClip* clip) {
        return clip != nullptr && std::ranges::any_of(walking, [&](RenderAnimation animation) {
            return poses_.hasClip(animation) && &poses_.clip(animation) == clip;
        });
    };
    for (const RenderFrameData::Tile& tile : frame.tiles) {
        const uint64_t instance = tile.animationInstanceId;
        if (instance == 0 ||
            std::ranges::find(heroesOnGround, instance) == heroesOnGround.end()) {
            continue;
        }
        auto walker = std::ranges::find(walkers_, instance, &Walker::instance);
        if (walker != walkers_.end() && walker->frame == frame_) {
            // Drawn a second time in this frame. The first is the hero.
            continue;
        }
        const auto request = std::ranges::find_if(requests,
            [&](const AnimationController::InstanceSkinningRequest& candidate) {
                return candidate.instanceId == instance && candidate.model == tile.model;
            });
        const auto hero = std::ranges::find(heroes_, tile.model, &HeroSkeletons::Hero::model);
        if (request == requests.end() || hero == heroes_.end()) {
            continue;
        }
        const AnimationController::SkinningRequest& skinning = request->skinning;
        // A hero is taken up while it walks and followed until it has
        // stopped. One first seen already fading out of a walk is left
        // alone: what that walk was is not known, and after an undo it was
        // a walk backward, whose last foot is not a step either.
        const bool walkingNow = walks(skinning.toClip);
        const bool stillWalking = walkingNow || walks(skinning.fromClip);
        if (walker == walkers_.end() && !walkingNow) {
            continue;
        }
        // The pose, by the calls the renderer makes for it.
        const SkinnedPoseMatrices pose = skinning.blended()
            ? sampleGltfSkinPoseBlended(
                hero->skeleton,
                *skinning.fromClip,
                skinning.fromTimeSeconds,
                *skinning.toClip,
                skinning.toTimeSeconds,
                skinning.blend,
                skinning.fromPlaybackMode,
                skinning.toPlaybackMode)
            : sampleGltfSkinPose(
                hero->skeleton,
                *skinning.toClip,
                skinning.toTimeSeconds,
                skinning.toPlaybackMode);
        // And the tile's place in the world, by the renderer's own sums:
        // where the hero stands, how it is turned and leaning, and its size.
        const ModelTransformPoints points = IsoScenePreparer::modelTransformPoints(tile);
        const Vec3 across = points.xPoint - points.origin;
        const Vec3 ahead = points.yPoint - points.origin;
        const Vec2 middle {
            points.origin.x + (across.x + ahead.x) * 0.5f,
            points.origin.y + (across.y + ahead.y) * 0.5f,
        };
        const bool seenLastFrame =
            walker != walkers_.end() && walker->frame + 1 == frame_;
        if (walker == walkers_.end()) {
            walkers_.push_back({ .instance = instance });
            walker = walkers_.end() - 1;
        }
        const Vec2 facing = normalize(Vec2 { ahead.x, ahead.y });
        const Vec2 heading = seenLastFrame
            ? normalizeOr(middle - walker->middle, facing)
            : facing;
        const float grounded = hero->standingHeight * groundedHeights;
        const float lifted = hero->standingHeight * liftedHeights;
        const std::array feet { hero->leftFoot, hero->rightFoot };
        for (std::size_t foot = 0; foot < feet.size(); ++foot) {
            const Vec3 place = bonePlace(*hero, pose, feet[foot]);
            bool steps = false;
            if (!seenLastFrame) {
                // Nothing is known of where this foot has been.
                walker->raised[foot] = place.z >= lifted;
                walker->standing[foot] = !walker->raised[foot];
            } else if (!walker->raised[foot]) {
                if (place.z >= lifted) {
                    walker->raised[foot] = true;
                    // Pushing off: see the class.
                    steps = walker->standing[foot] && walker->raised[1 - foot];
                    walker->standing[foot] = false;
                }
            } else if (place.z <= grounded) {
                walker->raised[foot] = false;
                steps = true;
            }
            if (!steps) {
                continue;
            }
            // A model's right is not the tile's: which side of the hero the
            // foot is on is read off where the bone is.
            const float side = place.x < 0.5f ? -1.0f : 1.0f;
            landed_.push_back({
                .kind = GameplayFeedback::Footstep,
                .position = {
                    points.origin.x + across.x * place.x + ahead.x * place.y,
                    points.origin.y + across.y * place.x + ahead.y * place.y,
                    points.origin.z,
                },
                .direction = heading,
                .outward = normalize(Vec2 { across.x, across.y }) * side,
                .entity = EntityTarget { EntityKind::Player, instance },
            });
        }
        // The frame after a walk is looked at too, and then no more: a foot
        // that was in the air as the walk faded out may only arrive in the
        // first frame drawn without it.
        if (stillWalking) {
            walker->frame = frame_;
        }
        walker->middle = middle;
    }
    std::erase_if(walkers_, [&](const Walker& walker) {
        return walker.frame != frame_;
    });
    return landed_;
}

void heroesOnGround(
    const Level& level,
    const GameplayPresentation& presentation,
    std::vector<uint64_t>& heroes)
{
    constexpr float epsilon = 0.0001f;
    heroes.clear();
    for (const GameplayPresentation::PlayerVisual& hero : presentation.players()) {
        const Vec3 at = hero.motion.renderPosition;
        if (hero.clipPlaybackRate < 0.0f || std::abs(at.z - std::round(at.z)) > epsilon) {
            continue;
        }
        const std::optional<TileType> support = level.supportingTileAt({
            static_cast<int>(std::lround(at.x)),
            static_cast<int>(std::lround(at.y)),
            static_cast<int>(std::lround(at.z)),
        });
        if (support && tileTypeIsGround(*support)) {
            heroes.push_back(hero.motion.target.id);
        }
    }
}

} // namespace sokoban
