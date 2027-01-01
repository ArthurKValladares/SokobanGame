#pragma once

#include "engine/Math.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace sokoban::config {

inline constexpr std::array<std::string_view, 10>
    mirrorSwapSmokeTextureNames {
        "Smoke01", "Smoke02", "Smoke03", "Smoke04", "Smoke05",
        "Smoke06", "Smoke07", "Smoke08", "Smoke09", "Smoke10",
    };

inline constexpr uint32_t mirrorSwapSmokeParticleCount = 7;
inline constexpr Vec2 mirrorSwapSmokeLifetimeSeconds { 0.42f, 0.72f };
inline constexpr float mirrorSwapSmokeScale = 1.6f;
inline constexpr Vec2 mirrorSwapSmokeInitialSize { 0.34f, 0.52f };
inline constexpr Vec2 mirrorSwapSmokeFinalSize { 0.72f, 1.02f };
inline constexpr float mirrorSwapSmokeSpawnRadius = 0.20f;
inline constexpr Vec3 mirrorSwapSmokeMinimumVelocity {
    -0.18f, -0.18f, 0.28f };
inline constexpr Vec3 mirrorSwapSmokeMaximumVelocity {
    0.18f, 0.18f, 0.62f };
inline constexpr float mirrorSwapSmokeMinimumAngularVelocity = -1.8f;
inline constexpr float mirrorSwapSmokeMaximumAngularVelocity = 1.8f;
inline constexpr float mirrorSwapSmokeElevation = 0.72f;
inline constexpr float mirrorSwapSmokeOpacity = 0.72f;
inline constexpr bool mirrorSwapSmokeDrawOnTop = true;

// Gates use the renderer's animated energy-surface shader for a translucent
// cube and its edge rails. Particles are limited to textured corner blooms,
// giving the barrier a readable silhouette instead of a lattice of dots.
inline constexpr std::string_view gateParticleTextureName = "ParticleGlow";
// Only the lids take the full tint. The sides keep the End visible below.
inline constexpr float gateEnergyShellAlpha = 0.16f;
inline constexpr float enemyGateEnergyShellAlpha = 0.80f;
inline constexpr float gateEnergyEdgeAlpha = 0.96f;
// A closed gate is a solid block, so its shell and rails fill the whole
// cell; the hair of inset only keeps its faces off neighbouring blocks'.
inline constexpr float gateEnergyInset = 0.002f;
inline constexpr float gateEnergyEdgeThickness = 0.040f;
// The frame alone stays, this strong, where an open gate can close again.
inline constexpr uint32_t gateOpenFrameTileCount = 12;
inline constexpr uint32_t gateEnergyTileCount = gateOpenFrameTileCount + 1;
inline constexpr float gateOpenFrameOpacity = 0.34f;
inline constexpr float gateOpenFrameThickness = 0.021f;
// A lifting gate on its way up: how much denser its block is than at rest, how
// thick the rails of its lid are, and how far the ring that leads it gets ahead.
inline constexpr float gateRisingShellStrength = 2.4f;
inline constexpr float gateRisingEdgeThickness = 0.085f;
inline constexpr float gateRisingRingLead = 0.55f;
// Editor opacity of a gate that starts open (closes when its plates are
// pressed), so it reads as the empty space it is during play.
inline constexpr float gateStartOpenEditorOpacity = 0.35f;
inline constexpr float gateCornerParticleOpacity = 0.72f;
inline constexpr float gateCornerParticleEmissiveStrength = 3.1f;
inline constexpr float gateCornerParticleSize = 0.28f;
inline constexpr uint32_t gateCornerParticleCount = 8;

// World-space fire tubes carry flowing billows; bounded, sampled embers peel
// away from the stream and scatter at its impact without particle buildup.
inline constexpr std::string_view turretGlowTextureName = "ParticleGlow";
inline constexpr std::string_view turretSparkTextureName = "FlameSpark";
inline constexpr Vec4 turretFlameCoreColor { 1.0f, 0.86f, 0.20f, 0.96f };
inline constexpr float turretFlameEmissiveStrength = 3.2f;
inline constexpr float turretFlameWidth = 0.46f;
// Preserve the laser's initial origin-to-destination travel time.
inline constexpr float turretFlameGrowthSeconds = 0.08f;
inline constexpr float turretFlameAfterImpactSeconds = 0.08f;

// Fallback for the editor ray and volleys without a pose, at the default turret scale.
inline constexpr float turretMuzzleForwardOffset = 0.9f * 0.5f;
inline constexpr float turretMuzzleElevation = 0.9f * 0.71f;
inline constexpr float turretTargetElevation = 0.58f;
inline constexpr bool turretParticlesDrawOnTop = false;
inline constexpr uint32_t turretFlameEmbersPerSegment = 8;
inline constexpr uint32_t turretFlameImpactEmbers = 24;
inline constexpr uint32_t turretFlameImpactTongues = 6;

inline constexpr float turretRecoilDurationSeconds = 0.20f;
inline constexpr float turretRecoilDistance = 0.12f;

} // namespace sokoban::config
