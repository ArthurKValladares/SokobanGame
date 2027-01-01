#include "engine/PresentationSettings.hpp"

#include "engine/AmbientMotesConfig.hpp"
#include "engine/EffectLightConfig.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/MoodLibrary.hpp"
#include "engine/render/BackgroundIslandsConfig.hpp"
#include "engine/render/CloudLightConfig.hpp"
#include "engine/render/GroundSeamConfig.hpp"
#include "engine/render/IslandMistConfig.hpp"
#include "engine/render/IslandShadowConfig.hpp"
#include "engine/render/LightingConfig.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/SkyCloudLayer.hpp"
#include "engine/render/WaterConfig.hpp"
#include "engine/render/WindConfig.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {
namespace {

float clampedTileScale(float scale)
{
    return std::clamp(scale, config::minTileScale, config::maxTileScale);
}

Vec3 directionFromSunAngles(float azimuthDegrees, float tiltDegrees)
{
    const float azimuth = degreesToRadians(azimuthDegrees);
    const float tilt = degreesToRadians(tiltDegrees);
    const float horizontalLength = std::sin(tilt);
    return {
        horizontalLength * std::cos(azimuth),
        horizontalLength * std::sin(azimuth),
        std::cos(tilt),
    };
}

} // namespace

LightingPalette paletteFor(LightingMood mood)
{
    switch (mood) {
    case LightingMood::GoldenHour:
        return {
            .sunColor = { 1.0f, 0.42f, 0.18f }, .sunIntensity = 1.75f,
            .ambientColor = { 0.52f, 0.30f, 0.56f }, .ambientIntensity = 0.58f,
            .atmosphereColor = { 0.82f, 0.43f, 0.32f },
            .skyTint = { 1.12f, 0.78f, 0.59f },
        };
    case LightingMood::Overcast:
        return {
            .sunColor = { 0.78f, 0.85f, 0.94f }, .sunIntensity = 0.60f,
            .ambientColor = { 0.60f, 0.69f, 0.80f }, .ambientIntensity = 0.82f,
            .atmosphereColor = { 0.57f, 0.66f, 0.75f },
            .skyTint = { 0.78f, 0.89f, 0.95f },
        };
    case LightingMood::Moonlight:
        return {
            .sunColor = { 0.43f, 0.61f, 1.0f }, .sunIntensity = 0.65f,
            .ambientColor = { 0.33f, 0.35f, 0.65f }, .ambientIntensity = 0.44f,
            .atmosphereColor = { 0.20f, 0.26f, 0.55f },
            .skyTint = { 0.29f, 0.39f, 0.68f },
        };
    case LightingMood::Daylight:
        return {};
    }
    return {};
}

PresentationSettings::PresentationSettings()
    : lighting {
          .sunAzimuthDegrees = config::sunAzimuthDegrees,
          .sunTiltDegrees = config::sunTiltDegrees,
          .sunColor = config::sunColor,
          .sunIntensity = config::sunIntensity,
          .ambientColor = config::ambientLightColor,
          .ambientIntensity = config::ambientLightIntensity,
          .specularStrength = config::specularStrength,
          .modelShadowReceive = config::modelShadowReceive,
          .ambientOcclusionEnabled = config::ambientOcclusionEnabled,
          .ambientOcclusionStrength = config::ambientOcclusionStrength,
          .ambientOcclusionDebug =
              RenderFrameData::Lighting::AmbientOcclusion::Debug::Off,
          .atmosphereEnabled = config::atmosphereEnabled,
          .atmosphereColor = config::atmosphereColor,
          .atmosphereDensity = config::atmosphereDensity,
          .atmosphereHeightFalloff = config::atmosphereHeightFalloff,
          .atmosphereBaseHeight = config::atmosphereBaseHeight,
          .atmosphereMaxDistance = config::atmosphereMaxDistance,
          .atmosphereScatteringStrength =
              config::atmosphereScatteringStrength,
          .atmosphereAnisotropy = config::atmosphereAnisotropy,
          .islandMistEnabled = config::islandMistEnabled,
          .cloudLightEnabled = config::cloudLightEnabled,
          .backgroundIslandsEnabled = config::backgroundIslandsEnabled,
          .ambientMotesEnabled = config::ambientMotesEnabled,
          .windEnabled = config::windEnabled,
          .effectLightsEnabled = config::effectLightsEnabled,
          .islandShadowEnabled = config::islandShadowEnabled,
          .shadowsEnabled = config::shadowsEnabled,
          .shadowOpacity = config::shadowOpacity,
          .shadowBias = config::shadowBias,
          .stylization = {
              .diffuseSoftness = config::diffuseSoftness,
              .normalDetail = config::normalDetail,
              .roughnessFloor = config::roughnessFloor,
          },
      }
    , grid {
          .color = config::tileGridLineColor,
          .lineWidth = config::tileGridLineWidth,
          .seams = config::groundSeamsEnabled,
      }
    , geometry {
          .surfaceEntityHeight = config::surfaceEntityHeight,
          .surfaceEntityWidthDepth = config::surfaceEntityWidthDepth,
      }
{
    tileScales_.fill(1.0f);
}

void PresentationSettings::applyTileScales(const AssetManifest& manifest)
{
    for (std::size_t i = 0; i < tileScales_.size(); ++i) {
        setTileScale(
            static_cast<TileType>(i),
            manifest.tileScale(static_cast<TileType>(i)));
    }
}

void PresentationSettings::normalize()
{
    geometry.groundRimWidth = std::isfinite(geometry.groundRimWidth)
        ? std::clamp(geometry.groundRimWidth, 0.02f, 0.25f) : 0.12f;
    geometry.groundRimDepth = std::isfinite(geometry.groundRimDepth)
        ? std::clamp(geometry.groundRimDepth, 0.01f, 0.20f) : 0.10f;
    outputTransform.exposureEv = normalizedExposureEv(
        outputTransform.exposureEv);
    lighting.sunAzimuthDegrees = std::clamp(
        lighting.sunAzimuthDegrees,
        config::minimumSunAzimuthDegrees,
        config::maximumSunAzimuthDegrees);
    lighting.sunTiltDegrees = std::clamp(
        lighting.sunTiltDegrees,
        config::minimumSunTiltDegrees,
        config::maximumSunTiltDegrees);
    lighting.sunIntensity = std::clamp(
        lighting.sunIntensity, 0.0f, config::maximumSunIntensity);
    lighting.ambientIntensity = std::clamp(
        lighting.ambientIntensity,
        0.0f,
        config::maximumAmbientLightIntensity);
    lighting.specularStrength = std::clamp(
        lighting.specularStrength, 0.0f, config::maximumSpecularStrength);
    lighting.modelShadowReceive = std::clamp(
        lighting.modelShadowReceive,
        0.0f,
        config::maximumModelShadowReceive);
    lighting.ambientOcclusionStrength =
        std::clamp(
            lighting.ambientOcclusionStrength,
            0.0f,
            config::maximumAmbientOcclusionStrength);
    lighting.atmosphereColor.x = std::max(lighting.atmosphereColor.x, 0.0f);
    lighting.atmosphereColor.y = std::max(lighting.atmosphereColor.y, 0.0f);
    lighting.atmosphereColor.z = std::max(lighting.atmosphereColor.z, 0.0f);
    lighting.atmosphereDensity = std::clamp(
        lighting.atmosphereDensity, 0.0f,
        config::maximumAtmosphereDensity);
    lighting.atmosphereHeightFalloff = std::clamp(
        lighting.atmosphereHeightFalloff, 0.0f,
        config::maximumAtmosphereHeightFalloff);
    lighting.atmosphereBaseHeight = std::clamp(
        lighting.atmosphereBaseHeight,
        config::minimumAtmosphereBaseHeight,
        config::maximumAtmosphereBaseHeight);
    lighting.atmosphereMaxDistance = std::clamp(
        lighting.atmosphereMaxDistance,
        config::minimumAtmosphereMaxDistance,
        config::maximumAtmosphereMaxDistance);
    lighting.atmosphereScatteringStrength = std::clamp(
        lighting.atmosphereScatteringStrength, 0.0f,
        config::maximumAtmosphereScatteringStrength);
    lighting.atmosphereAnisotropy = std::clamp(
        lighting.atmosphereAnisotropy,
        config::minimumAtmosphereAnisotropy,
        config::maximumAtmosphereAnisotropy);
    lighting.shadowOpacity = std::clamp(
        lighting.shadowOpacity, 0.0f, config::maximumShadowOpacity);
    lighting.shadowBias = std::clamp(
        lighting.shadowBias, 0.0f, config::maximumShadowBias);
    auto& stylization = lighting.stylization;
    stylization.diffuseSoftness = std::isfinite(stylization.diffuseSoftness)
        ? std::clamp(stylization.diffuseSoftness, 0.0f, 1.0f) : 0.0f;
    stylization.normalDetail = std::isfinite(stylization.normalDetail)
        ? std::clamp(stylization.normalDetail, 0.0f, 1.0f) : 1.0f;
    stylization.roughnessFloor = std::isfinite(stylization.roughnessFloor)
        ? std::clamp(stylization.roughnessFloor, 0.0f, 1.0f) : 0.0f;

    grid.color.w = std::clamp(grid.color.w, 0.0f, 1.0f);
    grid.lineWidth = std::clamp(
        grid.lineWidth,
        config::minimumTileGridLineWidth,
        config::maximumTileGridLineWidth);
    geometry.surfaceEntityHeight =
        std::clamp(
            geometry.surfaceEntityHeight,
            config::minimumSurfaceEntityHeight,
            config::maximumSurfaceEntityHeight);
    geometry.surfaceEntityWidthDepth =
        std::clamp(
            geometry.surfaceEntityWidthDepth,
            config::minimumSurfaceEntityWidthDepth,
            config::maximumSurfaceEntityWidthDepth);

    water.surfaceColor.x = std::clamp(water.surfaceColor.x, 0.0f, 1.0f);
    water.surfaceColor.y = std::clamp(water.surfaceColor.y, 0.0f, 1.0f);
    water.surfaceColor.z = std::clamp(water.surfaceColor.z, 0.0f, 1.0f);
    water.surfaceColor.w = std::clamp(water.surfaceColor.w, 0.0f, 0.95f);
    water.depthFade = std::clamp(water.depthFade, 0.0f, 1.0f);
    water.primaryRippleOpacity =
        std::clamp(water.primaryRippleOpacity, 0.0f, 1.0f);
    water.secondaryRippleOpacity =
        std::clamp(water.secondaryRippleOpacity, 0.0f, 1.0f);
    water.rippleSpatialFrequency = std::clamp(
        water.rippleSpatialFrequency,
        config::minimumWaterRippleSpatialFrequency,
        config::maximumWaterRippleSpatialFrequency);
    water.rippleSpeed = std::clamp(
        water.rippleSpeed,
        config::minimumWaterRippleSpeed,
        config::maximumWaterRippleSpeed);
    water.refractionStrength = std::clamp(
        water.refractionStrength,
        config::minimumWaterRefractionStrength,
        config::maximumWaterRefractionStrength);
    water.reflectionStrength = std::clamp(
        water.reflectionStrength,
        config::minimumWaterReflectionStrength,
        config::maximumWaterReflectionStrength);
    water.reflectionMaxDistance = std::clamp(
        water.reflectionMaxDistance,
        config::minimumWaterReflectionMaxDistance,
        config::maximumWaterReflectionMaxDistance);
    water.rippleCrestHalfWidth = std::clamp(
        water.rippleCrestHalfWidth,
        config::minimumWaterRippleWidth,
        config::maximumWaterRippleWidth);
    water.rippleHaloWidth = std::clamp(
        water.rippleHaloWidth,
        water.rippleCrestHalfWidth,
        config::maximumWaterRippleWidth);
    water.rippleHaloStrength =
        std::clamp(water.rippleHaloStrength, 0.0f, 1.0f);
    water.rippleCrestStrength =
        std::clamp(water.rippleCrestStrength, 0.0f, 1.0f);
    water.secondaryRippleThicknessScale = std::clamp(
        water.secondaryRippleThicknessScale,
        config::minimumWaterSecondaryRippleThicknessScale,
        config::maximumWaterSecondaryRippleThicknessScale);
    water.underwaterCausticStrength =
        std::clamp(water.underwaterCausticStrength, 0.0f, 1.0f);
    water.primaryShorelineOpacity =
        std::clamp(water.primaryShorelineOpacity, 0.0f, 1.0f);
    water.secondaryShorelineOpacity =
        std::clamp(water.secondaryShorelineOpacity, 0.0f, 1.0f);

    for (float& scale : tileScales_) {
        scale = clampedTileScale(scale);
    }
}

void PresentationSettings::setTileScale(TileType type, float scale)
{
    const auto index = static_cast<std::size_t>(type);
    if (index < tileScales_.size()) {
        tileScales_[index] = clampedTileScale(scale);
    }
}

float PresentationSettings::tileScale(TileType type) const
{
    const auto index = static_cast<std::size_t>(type);
    return index < tileScales_.size() ? clampedTileScale(tileScales_[index]) : 1.0f;
}

LightingPalette PresentationSettings::lightingPalette() const
{
    return {
        .sunColor = lighting.sunColor,
        .sunIntensity = lighting.sunIntensity,
        .ambientColor = lighting.ambientColor,
        .ambientIntensity = lighting.ambientIntensity,
        .atmosphereColor = lighting.atmosphereColor,
    };
}

Vec3 PresentationSettings::sunDirection() const
{
    return directionFromSunAngles(
        lighting.sunAzimuthDegrees, lighting.sunTiltDegrees);
}

RenderFrameData::Lighting PresentationSettings::renderLighting(
    const std::optional<BoardLighting>& screen, const MoodLibrary* moodLibrary) const
{
    RenderFrameData::Lighting frame {
        .sun = {
            .direction = screen
                ? directionFromSunAngles(screen->sunAzimuthDegrees, screen->sunTiltDegrees)
                : sunDirection(),
            .color = lighting.sunColor,
            .intensity = lighting.sunIntensity,
        },
        .ambient = {
            .color = lighting.ambientColor,
            .intensity = lighting.ambientIntensity,
        },
        .shadows = {
            .enabled = lighting.shadowsEnabled && quality.shadows != GraphicsQuality::Off,
            .opacity = lighting.shadowOpacity,
            .bias = lighting.shadowBias,
            .pointLights = quality.shadows >= GraphicsQuality::Medium,
        },
        .ambientOcclusion = {
            .enabled = lighting.ambientOcclusionEnabled,
            .strength = lighting.ambientOcclusionStrength,
            .debug = lighting.ambientOcclusionDebug,
        },
        .atmosphere = {
            .enabled = lighting.atmosphereEnabled,
            .color = lighting.atmosphereColor,
            .density = lighting.atmosphereDensity,
            .heightFalloff = lighting.atmosphereHeightFalloff,
            .baseHeight = lighting.atmosphereBaseHeight,
            .maxDistance = lighting.atmosphereMaxDistance,
            .scatteringStrength = lighting.atmosphereScatteringStrength,
            .anisotropy = lighting.atmosphereAnisotropy,
        },
        // Read on every call rather than cached: these are live tunables in
        // a developer build, and the renderer wants the frame to carry
        // values it can use without checking them again.
        .islandMist = {
            .enabled = lighting.islandMistEnabled,
            .color = {
                std::max(config::islandMistColor.x, 0.0f),
                std::max(config::islandMistColor.y, 0.0f),
                std::max(config::islandMistColor.z, 0.0f),
            },
            .density = std::max(config::islandMistDensity, 0.0f),
            .scatteringStrength =
                std::max(config::islandMistScatteringStrength, 0.0f),
            .anisotropy = std::clamp(
                config::islandMistAnisotropy,
                config::minimumAtmosphereAnisotropy,
                config::maximumAtmosphereAnisotropy),
            .ambientStrength =
                std::max(config::islandMistAmbientStrength, 0.0f),
            .topHeight = config::islandMistTopHeight,
            .depth = std::max(config::islandMistDepth, 0.0f),
            .depthFalloff = std::max(config::islandMistDepthFalloff, 0.0f),
            .reach = std::max(config::islandMistReach, 0.0f),
            .shadowSoftening =
                std::max(config::islandMistShadowSoftening, 0.0f),
            .noiseScale = std::max(config::islandMistNoiseScale, 0.0f),
            .noiseStrength = std::max(config::islandMistNoiseStrength, 0.0f),
            .noiseSpeed = config::islandMistNoiseSpeed,
            .colorNoiseScale =
                std::max(config::islandMistColorNoiseScale, 0.0f),
            .colorNoiseStrength =
                std::max(config::islandMistColorNoiseStrength, 0.0f),
            .colorNoiseSpeed = config::islandMistColorNoiseSpeed,
            .sampleCount = config::islandMistSampleCount,
        },
        .cloudLight = {
            .enabled = lighting.cloudLightEnabled,
            .surfaceStrength = std::clamp(
                config::cloudLightSurfaceStrength, 0.0f, 1.0f),
            .mediumStrength = std::clamp(
                config::cloudLightMediumStrength, 0.0f, 1.0f),
            .mediumGain = std::max(config::cloudLightMediumGain, 1.0f),
            .mediumOpenSky = std::clamp(
                config::cloudLightMediumOpenSky, 0.0f, 1.0f),
        },
        .backgroundIslands = {
            .enabled = lighting.backgroundIslandsEnabled && quality.backgroundIslands,
            .placement = {
                .density = std::clamp(config::backgroundIslandsDensity, 0.0f, 1.0f),
                .farDensity = std::clamp(config::backgroundIslandsFarDensity, 0.0f, 1.0f),
                .treeShare = std::clamp(config::backgroundIslandsTreeShare, 0.0f, 1.0f),
                .bob = std::max(config::backgroundIslandsBob, 0.0f),
                .waterfallShare =
                    std::clamp(config::backgroundIslandsWaterfallShare, 0.0f, 1.0f),
            },
            .rockDrift = std::max(config::backgroundIslandsRockDrift, 0.0f),
            .haze = std::max(config::backgroundIslandsHaze, 0.0f),
            .hazeToSky = std::clamp(config::backgroundIslandsHazeToSky, 0.0f, 1.0f),
            .mistOpacity = std::max(config::backgroundIslandsMistOpacity, 0.0f),
            .mistGather = std::clamp(config::backgroundIslandsMistGather, 0.0f, 0.9f),
            .surfaceDetail = std::clamp(config::backgroundIslandsSurfaceDetail, 0.0f, 2.0f),
            .waterfallOpacity =
                std::clamp(config::backgroundIslandsWaterfallOpacity, 0.0f, 1.5f),
        },
        // The grass leans the way the clouds drift: one wind for all of it.
        .wind = {
            .enabled = lighting.windEnabled,
            .direction = skyClouds::windHeading(),
            .swayAmplitude = std::max(config::windSwayAmplitude, 0.0f),
            .gustLength = std::max(config::windGustLength, 0.01f),
            .gustSpeed = std::max(config::windGustSpeed, 0.0f),
            .flutter = std::clamp(config::windFlutter, 0.0f, 1.0f),
        },
        .islandShadow = {
            .enabled = lighting.islandShadowEnabled,
            .strength = std::clamp(config::islandShadowStrength, 0.0f, 1.0f),
            .below = std::clamp(config::islandShadowBelow, 0.0f, 1.0f),
            .drop = std::max(config::islandShadowDrop, 0.0f),
            .softness = std::max(config::islandShadowSoftness, 0.0f),
        },
        .specularStrength = lighting.specularStrength,
        .modelShadowReceive = lighting.modelShadowReceive,
        .stylization = lighting.stylization,
    };
    if (screen) {
        const LightingPalette palette = screen->customMood && moodLibrary
            ? moodLibrary->resolve(*screen->customMood).palette : screen->palette();
        frame.sun.color = palette.sunColor;
        frame.sun.intensity = palette.sunIntensity;
        frame.ambient = { .color = palette.ambientColor, .intensity = palette.ambientIntensity };
        frame.atmosphere.color = palette.atmosphereColor;
        frame.groundFog = palette.groundFog;
        frame.groundFogColor = palette.groundFogColor;
        frame.skySunDirection = frame.sun.direction;
        frame.skyTint = palette.skyTint;
    }
    // The fog of war is not part of this: it hides what is not known yet.
    switch (quality.fog) {
    case GraphicsQuality::Off:
        frame.atmosphere.enabled = false;
        frame.islandMist.enabled = false;
        frame.groundFog = 0.0f;
        break;
    case GraphicsQuality::Low: frame.fogDetail = 0.4f; break;
    case GraphicsQuality::Medium: frame.fogDetail = 0.7f; break;
    case GraphicsQuality::High: break;
    }
    return frame;
}

RenderFrameData::Lighting::Weather PresentationSettings::renderWeather(
    const std::optional<BoardWeather>& board) const
{
    using Weather = RenderFrameData::Lighting::Weather;
    switch (quality.weather) {
    case GraphicsQuality::Off: return {};
    case GraphicsQuality::Low:
        return Weather { .board = board, .airSteps = 12, .particleShare = 0.5f, .particleShadows = false };
    case GraphicsQuality::Medium: return Weather { .board = board, .airSteps = 20, .particleShare = 0.75f };
    case GraphicsQuality::High: break;
    }
    return Weather { .board = board };
}

RenderFrameData::WaterRendering PresentationSettings::renderWater(
    const std::optional<BoardWater>& board) const
{
    RenderFrameData::WaterRendering rendering = water;
    if (board) {
        rendering.surfaceColor = board->surfaceColor();
        rendering.depthFade = board->depth;
    }
    if (!quality.waterReflections) rendering.reflectionStrength = 0.0f;
    return rendering;
}

RenderFrameData::GridOverlay PresentationSettings::renderGridOverlay() const
{
    return {
        .color = grid.color,
        .width = grid.lineWidth,
        .seams = {
            .enabled = grid.seams,
            .width = std::max(config::groundSeamWidth, 0.0f),
            .wobble = std::max(config::groundSeamWobble, 0.0f),
            .softness = std::max(config::groundSeamSoftness, 0.0f),
            .tint = config::groundSeamTint,
            .wornEdge = std::max(config::groundSeamWornEdge, 0.0f),
        },
    };
}

RenderFrameData::OutputTransform
PresentationSettings::renderOutputTransform() const
{
    return {
        .exposureEv = normalizedExposureEv(outputTransform.exposureEv),
        .curve = outputTransform.curve,
        .bloomEnabled = quality.bloom,
        .bloomWideEnabled = true,
    };
}

} // namespace sokoban
