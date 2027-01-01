#pragma once

#include "engine/GameplayFeedback.hpp"
#include "engine/ParticleSystem.hpp"

#include <vector>

namespace sokoban {

class AssetManifest;

// Turns feedback cues into dust and electric teleport bursts. Vulkan-free like the particle system it
// feeds: a cue says what happened and where, and this says what that looks
// like. The puffs are ordinary particles, depth-tested and never on top, so
// a wall or the stone that raised them hides them as it would hide anything.
class ActionFeedbackEffects {
public:
    ActionFeedbackEffects() = default;
    explicit ActionFeedbackEffects(const AssetManifest& manifest);

    void emit(ParticleSystem& particles, const GameplayFeedbackCue& cue) const;

private:
    // A few puffs from one spot, or from within `spawnRadius` of it, each
    // with a velocity somewhere in the box between the two given, in tiles a
    // second. Sizes are ranges in tiles; the shares scale the configured
    // lifetime and opacity, and `paled` is how far the dust's colour is taken
    // toward white.
    void puff(
        ParticleSystem& particles,
        Vec3 origin,
        uint32_t count,
        Vec3 minimumVelocity,
        Vec3 maximumVelocity,
        Vec2 initialSize,
        Vec2 finalSize,
        float lifetimeShare,
        float opacityShare,
        float spawnRadius = 0.05f,
        float paled = 0.0f) const;

    void teleport(ParticleSystem& particles, const GameplayFeedbackCue& cue) const;
    void teleportBlocked(ParticleSystem& particles, const GameplayFeedbackCue& cue) const;
    void stoneBreak(ParticleSystem& particles, const GameplayFeedbackCue& cue) const;
    void swapEnd(ParticleSystem& particles, const GameplayFeedbackCue& cue) const;
    void swapTrail(ParticleSystem& particles, const GameplayFeedbackCue& cue) const;
    // Flat on the ground, or at any other height.
    void ring(ParticleSystem& particles, Vec3 center, float radius, uint32_t pieces,
        const ParticleRibbonDefinition& ribbon) const;

    std::vector<RenderTexture> textures_;
    RenderTexture glowTexture_ = noTexture;
    RenderTexture sparkleTexture_ = noTexture;
    // Kept, as a swap emits them on frame after frame.
    ParticleEffectDefinition swapFlash_;
    ParticleEffectDefinition swapMist_;
    ParticleEffectDefinition swapMotes_;
    ParticleEffectDefinition swapWisp_;
    ParticleEffectDefinition swapSpark_;
};

} // namespace sokoban
