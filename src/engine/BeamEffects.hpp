#pragma once

#include "engine/FrameArena.hpp"
#include "engine/Beams.hpp"
#include "engine/EntityId.hpp"
#include "engine/render/RenderTypes.hpp"

#include <array>
#include <span>
#include <memory>

namespace sokoban {

class AssetManifest;
class GameplayPresentation;

struct BeamEffectTextures {
    RenderTexture glow = noTexture;
    RenderTexture sparkle = noTexture;
    std::array<RenderTexture, 3> clouds {};
};

[[nodiscard]] BeamEffectTextures makeBeamEffectTextures(const AssetManifest& manifest);

// Draws the beams of light the rules trace (see Beams.hpp).
//
// A beam is drawn where things are seen to be, not where the rules have them
// while they move: update() traces the board with every unit in the cell its
// picture is nearest to, starts each beam at its emitter's drawn lens and ends
// it on the drawn face of whatever turns or stops it. So a beam follows an
// emitter that is being pushed, and is cut as a rock slides halfway into it.
//
// Nothing is kept from frame to frame but a clock. Every spark, mote and puff
// is a function of that clock and of where the beam runs, as a turret's
// flame is, so a beam that burns for an hour holds no more than one that has
// just been lit, and a frame can be built twice and come out the same.
class BeamEffectSystem {
public:
    // One straight run as it is drawn, in world space.
    struct Run {
        BeamColor color = BeamColor::Green;
        EntityId emitter = invalidEntityId;
        Vec3 from {};
        Vec3 to {};
        // Distance along the whole beam at which this run starts.
        float pathOffset = 0.0f;
        // The run leaves an emitter's lens, rather than a mirror or a portal.
        bool fromEmitter = false;
        rules::BeamEnd end = rules::BeamEnd::Open;
        // Stretches of the run inside terrain, as distances from `from`,
        // nearest first.
        std::span<const Vec2> terrain;
    };

    // Something organic in a beam: a hero, enemy, crystal or turret.
    struct Touch {
        BeamColor color = BeamColor::Green;
        // On the beam's axis, beside the unit, and the middle of the unit
        // itself at the height beams travel.
        Vec3 position {};
        Vec3 centre {};
        Vec3 direction {};
        // One on the axis, less toward the beam's edge.
        float strength = 1.0f;
        float seed = 0.0f;
        // The unit is inside terrain the beam passes through.
        bool inTerrain = false;
        EntityTarget unit {};
    };

    void update(const Puzzle& puzzle, const GameState& state, float dt,
        const GameplayPresentation* presentation = nullptr);
    // Adds the ribbons and their particles. Terrain is left as it is drawn:
    // a stretch of beam inside it gets a fainter ribbon drawn over the
    // scene, and a unit touched there has its cloud drawn over it too, which
    // is all that shows of a hero walking through a wall.
    void appendRenderData(RenderFrameData& frame,
        const BeamEffectTextures& textures) const;
    void reset();

    [[nodiscard]] std::span<const Run> runs() const { return runs_; }
    [[nodiscard]] std::span<const Touch> touches() const { return touches_; }

private:
    // Everything one update works out, until the next: the two spans below
    // are of arrays in it.
    std::unique_ptr<FrameArena> arena_ = std::make_unique<FrameArena>(
        "beam effects", std::size_t { 512 } * 1024U);
    std::span<const Run> runs_;
    std::span<const Touch> touches_;
    // Kept for their storage alone. The rules read and fill vectors, and
    // these are given a new board and a new trace every frame.
    GameState seen_;
    rules::BeamTrace trace_;
    float ageSeconds_ = 0.0f;
};

} // namespace sokoban
