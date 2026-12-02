#pragma once

#include <cstdint>

namespace sokoban {

// Counts describe effect workload, never attributed CPU/GPU milliseconds.
// Frame counters are reset explicitly at the application-frame boundary.
struct EffectMetrics {
    // Retained flame streams, including a volley held after its target dies.
    uint64_t activeFlameJets = 0;
    // Flame-owned source primitives appended to render data this frame, before
    // tessellation, culling and texture readiness. A wisp can expand into many
    // prepared faces; these are not submitted GPU particle/triangle counts.
    uint64_t renderedFlameVolumes = 0;
    uint64_t renderedFlameParticles = 0;
    // Live CPU records include delayed emissions that are not visible yet.
    uint64_t activeParticles = 0;
    uint64_t activeRibbons = 0;
    // Accepted lifetime emissions in this frame. Trail samples count once;
    // smoke is the explicit tagged subset, not a guess from texture or color.
    uint64_t emittedParticles = 0;
    uint64_t emittedSmokeParticles = 0;
    uint64_t emittedRibbons = 0;
};

[[nodiscard]] inline EffectMetrics combineEffectMetrics(
    EffectMetrics first, const EffectMetrics& second) noexcept
{
    first.activeFlameJets += second.activeFlameJets;
    first.renderedFlameVolumes += second.renderedFlameVolumes;
    first.renderedFlameParticles += second.renderedFlameParticles;
    first.activeParticles += second.activeParticles;
    first.activeRibbons += second.activeRibbons;
    first.emittedParticles += second.emittedParticles;
    first.emittedSmokeParticles += second.emittedSmokeParticles;
    first.emittedRibbons += second.emittedRibbons;
    return first;
}

} // namespace sokoban
