#pragma once

#include "engine/AnimationCatalog.hpp"
#include "engine/Character.hpp"
#include "engine/Math.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace sokoban {

class AssetManifest;
struct GltfAnimationClip;
struct SkinnedMeshData;

// The moment a walk cycle puts a foot on the ground, and where the foot is
// then. The dust a step raises leaves the ground at that moment and from
// that spot, so both have to come from the animation and the model: the
// clip's own speed, its phase when a step begins and the catalog's speed
// multipliers all move a footfall in time, and a foot comes down ahead of
// the body, at a place that depends on how the model sits in its tile.
struct Footfall {
    bool left = false;
    // 0..1 through the clip.
    float normalizedTime = 0.0f;
    // Where the foot is, from the middle of the model's tile, with the model
    // facing as it is authored: x toward its right foot and y ahead of it,
    // in tiles.
    Vec2 offset {};

    bool operator==(const Footfall&) const = default;
};

// Reads the footfalls of one clip off the skeleton: a foot has landed when,
// having swung clear of the ground, it comes back down to it. Both are
// measured against how far that foot travels up and down in the clip, so the
// skeleton's size and the ground's height in it do not matter. Sorted by
// time. Empty for a clip that lifts no foot, or a skeleton with no foot bones
// (`toes.l` and `toes.r`, or failing those `foot.l` and `foot.r`).
[[nodiscard]] std::vector<Footfall> findFootfalls(
    const SkinnedMeshData& skeleton, const GltfAnimationClip& clip);

// The uses whose clips walk.
[[nodiscard]] std::span<const AnimationUse> footfallAnimationUses();

// Every hero's footfalls in every walking clip. The heroes share a skeleton
// and so share the times, but not the places: each model is fitted into its
// tile by its own bounds, and a hero with a staff held out in front stands
// further back in it than one without.
class HeroFootfalls {
public:
    // Empty for a hero or a use that has none.
    [[nodiscard]] std::span<const Footfall> of(
        CharacterType character, AnimationUse use) const;
    void set(CharacterType character, AnimationUse use, std::vector<Footfall> footfalls);
    [[nodiscard]] bool empty() const;

    bool operator==(const HeroFootfalls&) const = default;

private:
    static constexpr std::size_t characterCount = 9;
    static constexpr std::size_t useCount = 3;
    std::array<std::array<std::vector<Footfall>, useCount>, characterCount> footfalls_;
};

// What `loadHeroFootfalls` reads, gathered where the manifest and the catalog
// may be read: the load itself only opens files, so it can run on another
// thread while an editor changes either.
struct HeroFootfallSources {
    struct Hero {
        CharacterType character = CharacterType::Rogue;
        std::filesystem::path model;
        bool preserveAspectRatio = false;
        bool preserveSourceScale = false;
        bool rotateHalfTurn = false;
    };
    struct Clip {
        AnimationUse use = AnimationUse::PlayerMove;
        std::filesystem::path file;
        uint32_t index = 0;
    };
    std::vector<Hero> heroes;
    std::vector<Clip> clips;
    // The scale a hero is drawn at, which its feet are drawn at too.
    float heroScale = 1.0f;
};

// A manifest that lacks a hero's model, as a test fixture may, has no
// footfalls for that hero.
[[nodiscard]] HeroFootfallSources heroFootfallSources(
    const AssetManifest& manifest,
    const AnimationCatalog& catalog,
    const std::filesystem::path& assetRoot);

// Loads each hero's skeleton and each walking clip and finds the footfalls,
// with their places scaled as the hero is drawn. A few model files' worth of
// work: the game does it once, off the main thread. Throws what loading
// throws.
[[nodiscard]] HeroFootfalls loadHeroFootfalls(const HeroFootfallSources& sources);

} // namespace sokoban
