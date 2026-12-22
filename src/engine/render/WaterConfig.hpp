#pragma once

#include "engine/BoardWater.hpp"
#include "engine/Math.hpp"
#include "engine/render/WaterGeometry.hpp"

// Water look. Only the few files that apply or edit these values include
// this header; RenderTypes.hpp gets its defaults from
// RenderFrameData::defaultWaterRendering() so editing a value here does not
// recompile the renderer's clients. Geometry lives in WaterGeometry.hpp.

namespace sokoban::config {

inline constexpr Vec4 waterSurfaceColor { 0.12f, 0.18f, 0.46f, 0.72f };

// How soon the light is gone on its way down, from 0 (never) to 1.
inline constexpr float waterDepthFade = BoardWater::defaultDepth;

inline constexpr float waterToneSpatialFrequency = 0.38f;
inline constexpr float waterDarkToneMultiplier = 0.90f;
inline constexpr float waterLightToneMultiplier = 1.04f;
inline constexpr float waterToneTransitionWidth = 0.05f;
inline constexpr float waterToneSpeed = 0.04f;

inline constexpr Vec3 waterSecondaryRippleColor {
    0.42f,
    0.48f,
    0.78f,
};
inline constexpr float waterPrimaryRippleOpacity = 0.13f;
inline constexpr float waterSecondaryRippleOpacity = 0.05f;
inline constexpr float waterRippleSpatialFrequency = 1.5f;
inline constexpr float waterRippleSpeed = 0.575f;
inline constexpr float waterRefractionStrength = 0.0045f;
inline constexpr float waterReflectionStrength = 0.85f;
inline constexpr float waterReflectionMaxDistance = 12.0f;
inline constexpr float waterRippleCrestHalfWidth = 0.038f;
inline constexpr float waterRippleHaloWidth = 0.085f;
inline constexpr float waterRippleHaloStrength = 0.08f;
inline constexpr float waterRippleCrestStrength = 0.35f;
inline constexpr float waterSecondaryRippleThicknessScale = 0.48f;
inline constexpr float waterUnderwaterCausticStrength = 0.10f;
inline constexpr float waterImpactRippleLifetimeSeconds = 1.5f;

inline constexpr float minimumWaterRippleSpatialFrequency = 0.1f;
inline constexpr float maximumWaterRippleSpatialFrequency = 6.0f;
inline constexpr float minimumWaterRippleSpeed = 0.0f;
inline constexpr float maximumWaterRippleSpeed = 5.0f;
inline constexpr float minimumWaterRefractionStrength = 0.0f;
inline constexpr float maximumWaterRefractionStrength = 0.02f;
inline constexpr float minimumWaterReflectionStrength = 0.0f;
inline constexpr float maximumWaterReflectionStrength = 1.0f;
inline constexpr float minimumWaterReflectionMaxDistance = 1.0f;
inline constexpr float maximumWaterReflectionMaxDistance = 32.0f;
inline constexpr float minimumWaterRippleWidth = 0.001f;
inline constexpr float maximumWaterRippleWidth = 0.5f;
inline constexpr float minimumWaterSecondaryRippleThicknessScale = 0.05f;
inline constexpr float maximumWaterSecondaryRippleThicknessScale = 2.0f;

inline constexpr Vec3 waterTileBorderColor {
    0.58f,
    0.60f,
    0.86f,
};
inline constexpr float waterGridLineOpacity = 0.085f;
inline constexpr float waterTileBorderWidth = 0.014f;
inline constexpr float waterTileBorderWarpAmplitude = 0.035f;
inline constexpr float waterTileBorderWarpFrequency = 4.2f;
inline constexpr float waterTileBorderSpeed = 0.425f;
inline constexpr float waterTileBorderExteriorFadeDistance = 0.25f;

inline constexpr float waterShorelineNearDistance = 0.055f;
inline constexpr float waterShorelineFarDistance = 0.090f;
inline constexpr float waterPrimaryShorelineOpacity = 0.7f;
inline constexpr float waterSecondaryShorelineOpacity = 0.35f;
inline constexpr float waterShorelineFarThickness = 0.010f;

static_assert(waterDepthFade >= 0.0f && waterDepthFade <= 1.0f);
static_assert(
    waterPrimaryRippleOpacity >= 0.0f &&
    waterPrimaryRippleOpacity <= 1.0f);
static_assert(
    waterSecondaryRippleOpacity >= 0.0f &&
    waterSecondaryRippleOpacity <= 1.0f);
static_assert(
    waterUnderwaterCausticStrength >= 0.0f &&
    waterUnderwaterCausticStrength <= 1.0f);
static_assert(
    waterReflectionStrength >= minimumWaterReflectionStrength &&
    waterReflectionStrength <= maximumWaterReflectionStrength);
static_assert(
    waterReflectionMaxDistance >= minimumWaterReflectionMaxDistance &&
    waterReflectionMaxDistance <= maximumWaterReflectionMaxDistance);
static_assert(
    waterPrimaryShorelineOpacity >= 0.0f &&
    waterPrimaryShorelineOpacity <= 1.0f);
static_assert(
    waterSecondaryShorelineOpacity >= 0.0f &&
    waterSecondaryShorelineOpacity <= 1.0f);
static_assert(
    waterGridLineOpacity >= 0.0f && waterGridLineOpacity <= 1.0f);

static_assert(
    waterTileBorderWidth > 0.0f && waterTileBorderWidth < 0.5f);
static_assert(
    waterTileBorderWarpAmplitude >= 0.0f &&
    waterTileBorderWarpAmplitude < 0.5f);
static_assert(waterTileBorderExteriorFadeDistance > 0.0f);

} // namespace sokoban::config
