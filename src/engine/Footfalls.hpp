#pragma once

#include "engine/GameplayFeedback.hpp"
#include "engine/Math.hpp"
#include "engine/render/AnimationController.hpp"
#include "engine/render/GltfMesh.hpp"
#include "engine/render/RenderTypes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace sokoban {

class AssetManifest;
class FrameArena;
class GameplayPresentation;
class Puzzle;

// What `loadHeroSkeletons` reads, gathered where the manifest may be read:
// the load itself only opens files, so it can run on another thread.
struct HeroSkeletonSources {
    struct Hero {
        RenderModel model {};
        std::filesystem::path file;
        bool preserveAspectRatio = false;
        bool preserveSourceScale = false;
        bool rotateHalfTurn = false;
    };
    struct Clip {
        RenderAnimation animation {};
        std::filesystem::path file;
        uint32_t index = 0;
    };
    std::vector<Hero> heroes;
    // Every clip the manifest has, not the walking ones alone: a hero is
    // drawn fading out of whatever it was doing before.
    std::vector<Clip> clips;
    // The clip a hero stands in, which is also the one drawn for a hero
    // whose own clip is missing.
    RenderAnimation standing {};
};

// A manifest that lacks a hero's model, as a test fixture may, has no
// skeleton for that hero.
[[nodiscard]] HeroSkeletonSources heroSkeletonSources(
    const AssetManifest& manifest, const std::filesystem::path& assetRoot);

// The bones of every hero and the clips that move them: what is needed to
// work out, on the processor, the pose the renderer draws on the card.
struct HeroSkeletons {
    struct Hero {
        RenderModel model {};
        // Nodes and joints only. The vertices are dropped once read.
        SkinnedMeshData skeleton;
        // From the file's space into the model's unit tile, as the renderer
        // fits the mesh.
        Mat4 modelFromSource {};
        // `toes.l` and `toes.r`, or failing those `foot.l` and `foot.r`.
        std::size_t leftFoot = 0;
        std::size_t rightFoot = 0;
        // How high the foot bones are when the hero stands, in the model's
        // units. A bone sits inside its shoe, so this is not zero, and it
        // differs from hero to hero as each model is fitted into its tile by
        // its own bounds. Heights are judged against it.
        float standingHeight = 0.0f;
    };
    struct Clip {
        RenderAnimation animation {};
        GltfAnimationClip clip;
    };
    std::vector<Hero> heroes;
    std::vector<Clip> clips;
    RenderAnimation standing {};
};

// Loads each hero's skeleton and each clip. A hero without foot bones, or
// whose feet are not above the ground when it stands, is left out, and so is
// a clip that does not load. A few model files' worth of work: the game does
// it once, off the main thread. Throws what loading a model throws.
[[nodiscard]] HeroSkeletons loadHeroSkeletons(const HeroSkeletonSources& sources);

// Finds the footsteps in the frames that are drawn.
//
// A step's dust has to leave the ground where the foot is seen to come down
// and on the frame it does, and a running hero covers a fifteenth of a tile
// a frame: anything worked out ahead of time from the clip and the action
// is a prediction of the picture, and is wrong whenever the picture is not
// the plain clip. A walk fades in from standing and out again, a shove plays
// a few frames of the push clip in place, a turn carries the clip's phase
// across it, and the hero is drawn leaning, turned and scaled. So this reads
// the frame itself. It is handed every gameplay frame once its tiles are
// built, poses each walking hero's skeleton exactly as the renderer will -
// the same crossfade, from the same `AnimationController` fed the same tiles,
// and the same transform into the world - and reports a foot on the frame its
// bone comes down, at the place the bone is drawn.
//
// One foot is reported as it goes up. A run starts with both feet on the
// ground and no step behind it, and the foot that pushes the hero off kicks
// back in plain view with nothing having landed to raise dust under it: the
// first stride of every run looked like a step the dust had missed. So the
// last foot to leave the ground a hero has stood on since it took up walking,
// leaving it with the other foot already in the air, is a footstep too.
class FootfallTracker {
public:
    // Until it has the skeletons it finds nothing.
    void setSkeletons(HeroSkeletons skeletons);
    [[nodiscard]] bool ready() const { return !heroes_.empty(); }
    // Audio retains a grounded cadence while a model/clip has no pose data.
    [[nodiscard]] bool tracks(RenderModel model, RenderAnimation animation) const;
    [[nodiscard]] bool following(uint64_t instance) const;

    // Forgets where every foot was, for when the board is replaced: the next
    // frame starts from wherever the feet are in it and reports none of them.
    void forget();

    // The feet that came down in `frame`, and any that pushed off in it, as
    // `Footstep` cues: where the bone is over the ground, the way its hero is
    // travelling, and the foot's own side of it. Good until the next call.
    //
    // `heroesOnGround` names, by the instance their tiles are animated as,
    // the heroes whose feet can raise dust in this frame. `walking` is the
    // clips that walk: a hero drawn in none of them, and not fading out of
    // one, is not looked at, so a hero standing still costs nothing. Call it
    // for every gameplay frame, steps or no steps: the crossfades are followed
    // from one frame to the next.
    [[nodiscard]] std::span<const GameplayFeedbackCue> update(
        const RenderFrameData& frame,
        std::span<const uint64_t> heroesOnGround,
        std::span<const RenderAnimation> walking,
        FrameArena& arena);

private:
    struct Walker {
        uint64_t instance = 0;
        uint64_t frame = 0;
        // Lifted clear of the ground since it last came down, left then right.
        std::array<bool, 2> raised {};
        // On the ground ever since the hero took up walking.
        std::array<bool, 2> standing {};
        // The middle of its tile along the ground, to tell which way it goes.
        Vec2 middle {};
    };

    std::vector<HeroSkeletons::Hero> heroes_;
    AnimationController poses_;
    std::vector<Walker> walkers_;
    std::vector<GameplayFeedbackCue> landed_;
    uint64_t frame_ = 0;
};

// The heroes that stand on ground in the frame about to be built, by the
// instance their tiles are animated as: not in the air over a drop, on a
// ladder or a platform between floors, or on anything that is not ground.
// A hero an undo is walking backward is left out as well, since its feet
// come down where they once went up.
void heroesOnGround(
    const Puzzle& puzzle,
    const GameplayPresentation& presentation,
    std::vector<uint64_t>& heroes);

} // namespace sokoban
