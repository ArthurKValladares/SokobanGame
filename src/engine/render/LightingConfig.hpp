#pragma once

#include "engine/GraphicsQuality.hpp"
#include "engine/Math.hpp"

#include <cstdint>

namespace sokoban::config {

inline constexpr float sunAzimuthDegrees = -122.5f;
inline constexpr float minimumSunAzimuthDegrees = -180.0f;
inline constexpr float maximumSunAzimuthDegrees = 180.0f;
inline constexpr float sunTiltDegrees = 52.0f;
inline constexpr float minimumSunTiltDegrees = -90.0f;
inline constexpr float maximumSunTiltDegrees = 90.0f;
// Linear-light peach sun against periwinkle sky fill. Shadowed surfaces lose
// the warm key and reveal the cool fill, preserving each material's own hue.
inline constexpr Vec3 sunColor { 1.0f, 0.64f, 0.50f };
inline constexpr float sunIntensity = 1.50f;
inline constexpr float maximumSunIntensity = 4.0f;
inline constexpr Vec3 ambientLightColor { 0.28f, 0.34f, 0.86f };
inline constexpr float ambientLightIntensity = 0.55f;
inline constexpr float maximumAmbientLightIntensity = 2.0f;
// Keep material-driven highlights, with restrained gloss for the painted look.
// Ambient metallic fill is independent of this direct-specular multiplier.
inline constexpr float specularStrength = 0.65f;
inline constexpr float maximumSpecularStrength = 1.0f;
inline constexpr float diffuseSoftness = 0.35f;
inline constexpr float normalDetail = 0.65f;
inline constexpr float roughnessFloor = 0.38f;
inline constexpr float modelShadowReceive = 1.0f;
inline constexpr float maximumModelShadowReceive = 1.0f;

inline constexpr bool ambientOcclusionEnabled = true;
inline constexpr float ambientOcclusionStrength = 0.55f;
inline constexpr float maximumAmbientOcclusionStrength = 1.0f;
// Physical scene units: one board cell is one unit. Projection and render
// scale therefore change the pixel footprint, not the AO neighborhood.
inline constexpr float ssaoRadiusWorld = 0.45f;
inline constexpr float ssaoBiasWorld = 0.025f;
// Bilateral upsampling compares reconstructed planes in scene units.
inline constexpr float ssaoBilateralDepthSigmaWorld = 0.10f;

// Depth-aware height fog. The density is extinction per world unit, so the
// look remains stable when render scale or camera projection changes.
inline constexpr bool atmosphereEnabled = true;
inline constexpr Vec3 atmosphereColor { 0.48f, 0.43f, 0.72f };
inline constexpr float atmosphereDensity = 0.018f;
inline constexpr float maximumAtmosphereDensity = 0.20f;
inline constexpr float atmosphereHeightFalloff = 0.28f;
inline constexpr float maximumAtmosphereHeightFalloff = 4.0f;
inline constexpr float atmosphereBaseHeight = 0.0f;
inline constexpr float minimumAtmosphereBaseHeight = -16.0f;
inline constexpr float maximumAtmosphereBaseHeight = 16.0f;
inline constexpr float atmosphereMaxDistance = 28.0f;
inline constexpr float minimumAtmosphereMaxDistance = 1.0f;
inline constexpr float maximumAtmosphereMaxDistance = 128.0f;
inline constexpr float atmosphereScatteringStrength = 0.55f;
inline constexpr float maximumAtmosphereScatteringStrength = 4.0f;
inline constexpr float atmosphereAnisotropy = 0.35f;
inline constexpr float minimumAtmosphereAnisotropy = -0.85f;
inline constexpr float maximumAtmosphereAnisotropy = 0.85f;
inline constexpr uint32_t atmosphereSampleCount = 16;
// Volumetric integration is deliberately quarter-resolution in each axis.
// The full-resolution composite uses scene-depth-aware reconstruction, so
// edges stay attached to geometry while the expensive ray march processes
// one sixteenth as many pixels as the full-resolution target.
inline constexpr uint32_t atmosphereResolutionDivisor = 4;

inline constexpr bool shadowsEnabled = true;
inline constexpr float shadowOpacity = 0.85f;
inline constexpr float maximumShadowOpacity = 0.85f;
inline constexpr float shadowBias = 0.010f;
inline constexpr float maximumShadowBias = 0.05f;
inline constexpr float shadowMapPadding = 1.0f;
inline constexpr uint32_t shadowMapSize = 2048;
inline constexpr uint32_t pointShadowMapSize = 512;

// The two sizes at the player's shadow quality. Without shadows the maps are
// still bound and cleared, so the smallest do.
struct ShadowMapSizes {
    uint32_t sun = shadowMapSize;
    uint32_t point = pointShadowMapSize;

    bool operator==(const ShadowMapSizes&) const = default;
};
[[nodiscard]] constexpr ShadowMapSizes shadowMapSizesFor(GraphicsQuality quality)
{
    switch (quality) {
    case GraphicsQuality::High: break;
    case GraphicsQuality::Medium: return { .sun = 1536, .point = 256 };
    case GraphicsQuality::Low:
    case GraphicsQuality::Off: return { .sun = 1024, .point = 64 };
    }
    return {};
}
inline constexpr float pointShadowNearPlane = 0.05f;

} // namespace sokoban::config
