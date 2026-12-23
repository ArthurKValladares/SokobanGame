#pragma once

#include "engine/Rules.hpp"
#include "engine/EffectMetrics.hpp"
#include "engine/FrameArena.hpp"
#include "engine/render/RenderTypes.hpp"

#include <memory>
#include <vector>

namespace sokoban {

class AssetManifest;
class GameplayPresentation;

struct TurretParticleEffects {
    RenderTexture glowTexture = noTexture;
    RenderTexture sparkTexture = noTexture;
};

[[nodiscard]] TurretParticleEffects makeTurretParticleEffects(
    const AssetManifest& manifest);

// Continuous streams target the first organic unit along a ray. Other units
// and terrain occlude it. Animation is sampled without accumulating particles,
// keeping idle flames bounded; collision and portals follow gameplay traversal.
class TurretFlameSystem {
public:
    void update(const Puzzle& puzzle, const GameState& state, float dt,
        const GameplayPresentation* presentation = nullptr);
    // A lethal volley must remain visible long enough for the flame to arrive
    // even when gameplay has already removed its target or both turrets.
    void triggerShot(const rules::TurretShot& shot, float impactDelaySeconds);
    void appendRenderData(RenderFrameData& frame,
        const TurretParticleEffects& effects) const;
    void reset();
    void beginMetricsFrame() noexcept { frameMetrics_ = {}; }
    [[nodiscard]] EffectMetrics metrics() const noexcept;

private:
    struct Stream {
        EntityId turret = invalidEntityId;
        GridPosition3 origin {};
        MoveDirection direction = MoveDirection::Up;
        std::vector<rules::TurretRaySegment> segments;
        std::optional<Vec3> muzzleFallbackPosition;
        std::optional<Vec3> impactPosition;
        std::optional<EntityTarget> impactTarget;
        float ageSeconds = 0.0f;
        float shotHoldSeconds = 0.0f;
        bool visible = false;
    };

    std::vector<Stream> streams_;
    // What one update works out and leaves behind.
    std::unique_ptr<FrameArena> scratch_ = std::make_unique<FrameArena>(
        "turret flames", std::size_t { 256 } * 1024U);
    mutable EffectMetrics frameMetrics_ {};
};

} // namespace sokoban
