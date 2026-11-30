#pragma once

#include "engine/Math.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/render/SkyCloudLayer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace sokoban {

// Two one-based texture handles fit exactly in a float's 24-bit integer
// precision. Ground splats use these pairs to keep the shared 256-byte draw
// ABI while carrying four albedo, normal and ORM layers. Mirrors GLSL's
// unpackGroundTextureHandles; zero still means an absent companion map.
inline constexpr uint32_t groundTextureHandleBits = 12;
inline constexpr uint32_t groundTextureHandleMask = (1U << groundTextureHandleBits) - 1;
[[nodiscard]] constexpr float packGroundTextureHandles(RenderTexture low, RenderTexture high)
{
    if (low.value > groundTextureHandleMask || high.value > groundTextureHandleMask) {
        throw std::out_of_range("Ground texture handle exceeds terrain packing capacity");
    }
    return static_cast<float>(low.value | (high.value << groundTextureHandleBits));
}

// The arithmetic that several scene draws were each writing out for
// themselves, in one place and reachable from a test.
//
// GpuDrawInstance is a fixed 256-byte block whose lanes mean different things
// depending on which pass claims them, so there is no single "base instance"
// every draw can start from - water and the mirror effect reuse the same lanes
// for border parameters and scanline constants, and building them from a scene
// base would say something false about what they contain. What the scene draws
// genuinely share is smaller and more specific: how the frame's light is packed
// into three lanes, when a grid line counts as present, and how four world
// corners become four vec4s. Those are here; nothing else is.
//
// Vulkan-free, like the numbers it computes.

// The lanes that carry the frame's directional and ambient light.
//
// Ambient is split one channel per lane because the vec4s it shares are
// already full: red rides with the surface normal, green with the sun
// direction, blue with the sun radiance. `ambientRed` is returned on its own
// rather than as a whole lane because the three xyz components it joins differ
// by caller - a face sends its normal, a model sends zeros.
struct SunAmbientLanes {
    float ambientRed = 0.0f;
    Vec4 sunDirectionAndAmbientGreen {};
    Vec4 sunRadianceAndAmbientBlue {};
};

[[nodiscard]] inline SunAmbientLanes sunAmbientLanes(
    const RenderFrameData::Lighting& lighting)
{
    const Vec3 sunRadiance {
        lighting.sun.color.x * lighting.sun.intensity,
        lighting.sun.color.y * lighting.sun.intensity,
        lighting.sun.color.z * lighting.sun.intensity,
    };
    const Vec3 ambientRadiance {
        lighting.ambient.color.x * lighting.ambient.intensity,
        lighting.ambient.color.y * lighting.ambient.intensity,
        lighting.ambient.color.z * lighting.ambient.intensity,
    };
    return SunAmbientLanes {
        .ambientRed = ambientRadiance.x,
        .sunDirectionAndAmbientGreen = {
            lighting.sun.direction.x,
            lighting.sun.direction.y,
            lighting.sun.direction.z,
            ambientRadiance.y,
        },
        .sunRadianceAndAmbientBlue = {
            sunRadiance.x,
            sunRadiance.y,
            sunRadiance.z,
            ambientRadiance.z,
        },
    };
}

// The grid line's width, or zero when the grid is not actually drawable.
//
// The shader treats a non-zero width as "draw the grid", so every one of these
// four conditions has to be checked here rather than left to the shader: a
// transparent grid colour, a zero width, or a degenerate cell in either axis
// all mean no grid. Written out once because it was previously two copies that
// had to agree, and a grid that renders on tiles but not on ground - or the
// reverse - is the kind of difference that reads as an art bug.
[[nodiscard]] inline float gridLineWidthOrZero(
    Vec4 gridColor, float gridLineWidth, Vec2 gridSize)
{
    const bool drawable = gridColor.w > 0.0f && gridLineWidth > 0.0f
        && gridSize.x > 0.0f && gridSize.y > 0.0f;
    return drawable ? gridLineWidth : 0.0f;
}

// The shadow lane for a scene face: whether shadows are on, how strongly they
// darken, the depth bias, and the grid width sharing the spare slot.
//
// Only for face draws. The model path deliberately computes a different
// opacity - it folds in `modelShadowReceive`, which tiles do not have - and
// the mirror-energy model overwrites this lane entirely with scanline
// constants. Those stay written out where they are, because they are one site
// each and pretending they are this function would hide a real difference.
[[nodiscard]] inline Vec4 faceShadowOptions(
    const RenderFrameData::Lighting& lighting,
    Vec4 gridColor,
    float gridLineWidth,
    Vec2 gridSize)
{
    return Vec4 {
        lighting.shadows.enabled ? 1.0f : 0.0f,
        std::clamp(lighting.shadows.opacity, 0.0f, 1.0f),
        std::max(lighting.shadows.bias, 0.0f),
        gridLineWidthOrZero(gridColor, gridLineWidth, gridSize),
    };
}

// Four world corners as four vec4s, with `quadSpace` in w.
//
// w tells the vertex shader whether these corners still need projecting:
// worldSpaceQuad for scene geometry, clipSpaceQuad for the UI and the
// top-down board, which are positioned already. See VulkanRenderConstants.hpp
// for both constants - they are not named here so this header stays a leaf.
[[nodiscard]] inline std::array<Vec4, 4> quadVertices(
    const std::array<Vec3, 4>& corners, float quadSpace)
{
    return std::array<Vec4, 4> {
        Vec4 { corners[0].x, corners[0].y, corners[0].z, quadSpace },
        Vec4 { corners[1].x, corners[1].y, corners[1].z, quadSpace },
        Vec4 { corners[2].x, corners[2].y, corners[2].z, quadSpace },
        Vec4 { corners[3].x, corners[3].y, corners[3].z, quadSpace },
    };
}

// The frame-wide lanes of the cloud light, as SceneFrame.glsl declares them
// and CloudLight.glsl reads them.
//
// The light is laid out along the sun's rays: every shader looks it up
// where the ray through its own position crosses height zero, so a shaft in
// the air and the pool of light under it are one piece. `projection.xy` is
// what gets a position there, per unit of its height. A sun close to the
// horizon would stretch that without limit, so the sun counts as no lower
// than lowestCloudLightSunHeight here; below it shafts and pools part
// company a little rather than the light smearing across the level.
//
// What is looked up there is the cloud light map: for a place on height
// zero, how much of the sky beyond the clouds the camera sees through it.
// The renderer draws that once a frame over the rectangle `mapArea` names,
// with the function the sky draws its clouds with.
struct CloudLightLanes {
    // xy as above; z = the view's effect clock, which the clouds drift by.
    Vec4 projection {};
    // xy = the minimum corner of the rectangle the map covers, zw = one
    // over its size.
    Vec4 mapArea {};
    // x = dimming on surfaces. Zero when the cloud light is off, which is
    // what the shaders test. y = the share of a gap's light the air keeps
    // far from any cloud.
    Vec4 strength {};
};

inline constexpr float lowestCloudLightSunHeight = 0.2f;

// What slides a position along its sun ray to height zero, per unit of its
// height.
[[nodiscard]] inline Vec2 cloudLightProjection(
    const RenderFrameData::Lighting& lighting)
{
    // The fallback and the normalization the lit shaders apply to the sun.
    Vec3 sun = lighting.sun.direction;
    const float length =
        std::sqrt(sun.x * sun.x + sun.y * sun.y + sun.z * sun.z);
    sun = length > 0.0001f
        ? Vec3 { sun.x / length, sun.y / length, sun.z / length }
        : Vec3 { 0.0f, 0.0f, 1.0f };
    const float height = std::max(sun.z, lowestCloudLightSunHeight);
    return { -sun.x / height, -sun.y / height };
}

// The rectangle of height zero the cloud light map covers.
struct CloudLightMapArea {
    Vec2 minimum {};
    Vec2 maximum {};
};

// How far above a level's top something may still stand and ask for its
// sun, and the share of the map, at each edge, that CloudLight.glsl fades
// to an open sun.
inline constexpr float cloudLightMapHeadroom = 2.0f;
inline constexpr float cloudLightMapBorder = 1.0f / 16.0f;

// The rectangle the map has to cover for a board: the places on height zero
// of everything that asks, which is the board from its floor to a little
// over its top and, when there is island mist, the air the mist reaches
// around the board and under it. A point's place is its own, moved along
// the sun's slope by its height, so the rectangle leans the way the sun
// does. The faded border is added outside all of that.
[[nodiscard]] inline CloudLightMapArea cloudLightMapArea(
    const RenderFrameData::Lighting& lighting,
    Vec2 boardMinimum,
    Vec2 boardMaximum,
    float levelTop)
{
    const RenderFrameData::Lighting::IslandMist& mist = lighting.islandMist;
    const float reach = mist.enabled ? std::max(mist.reach, 0.0f) : 0.0f;
    const float lowest = mist.enabled
        ? std::min(mist.topHeight - std::max(mist.depth, 0.0f), 0.0f)
        : 0.0f;
    const float highest = std::max(levelTop, 0.0f) + cloudLightMapHeadroom;
    const Vec2 slope = cloudLightProjection(lighting);
    CloudLightMapArea area {
        .minimum = {
            boardMinimum.x - reach +
                std::min(lowest * slope.x, highest * slope.x),
            boardMinimum.y - reach +
                std::min(lowest * slope.y, highest * slope.y),
        },
        .maximum = {
            boardMaximum.x + reach +
                std::max(lowest * slope.x, highest * slope.x),
            boardMaximum.y + reach +
                std::max(lowest * slope.y, highest * slope.y),
        },
    };
    // The border is a share of the whole, so of what is asked for it is
    // border / (1 - 2 border) at each edge.
    constexpr float padding =
        cloudLightMapBorder / (1.0f - 2.0f * cloudLightMapBorder);
    const Vec2 pad {
        std::max(area.maximum.x - area.minimum.x, 1.0f) * padding,
        std::max(area.maximum.y - area.minimum.y, 1.0f) * padding,
    };
    area.minimum = { area.minimum.x - pad.x, area.minimum.y - pad.y };
    area.maximum = { area.maximum.x + pad.x, area.maximum.y + pad.y };
    return area;
}

[[nodiscard]] inline CloudLightLanes cloudLightLanes(
    const RenderFrameData::Lighting& lighting,
    float effectAnimationTimeSeconds,
    const CloudLightMapArea& area)
{
    const RenderFrameData::Lighting::CloudLight& clouds = lighting.cloudLight;
    if (!clouds.enabled) {
        return {};
    }
    const Vec2 slope = cloudLightProjection(lighting);
    return CloudLightLanes {
        .projection = {
            slope.x,
            slope.y,
            effectAnimationTimeSeconds,
            0.0f,
        },
        .mapArea = {
            area.minimum.x,
            area.minimum.y,
            1.0f / std::max(area.maximum.x - area.minimum.x, 0.001f),
            1.0f / std::max(area.maximum.y - area.minimum.y, 0.001f),
        },
        .strength = {
            std::clamp(clouds.surfaceStrength, 0.0f, 1.0f),
            std::clamp(clouds.mediumOpenSky, 0.0f, 1.0f),
            0.0f,
            0.0f,
        },
    };
}

// Whether a frame's cloud light map holds clouds at all. The light is cut
// by the clouds the sky draws, so a frame without a 3D sky has an open sun
// however its lighting is set.
[[nodiscard]] inline bool cloudLightDrawsClouds(const RenderFrameData& frame)
{
    return frame.lighting.cloudLight.enabled && frame.skyCloudsEnabled &&
        frame.viewMode == RenderViewMode::Isometric3D;
}

// CloudLight.glsl's function of the same name: where the sun ray through a
// world position crosses height zero.
[[nodiscard]] inline Vec2 cloudLightCoordinate(
    const CloudLightLanes& lanes,
    Vec3 worldPosition)
{
    return {
        worldPosition.x + worldPosition.z * lanes.projection.x,
        worldPosition.y + worldPosition.z * lanes.projection.y,
    };
}

// What cloud_light_map.frag.glsl writes to red for one place on height
// zero: how much of the sky beyond the clouds a camera at `eye` sees
// through it. (Its green, how close a cloud stands, only the air reads,
// and nothing on the CPU needs.) The
// map holds this at its texels and the shaders read between them, so the
// two agree to the width of a texel at a cloud's edge and closely elsewhere.
[[nodiscard]] inline float cloudLightOpening(
    const CloudLightLanes& lanes,
    Vec3 eye,
    Vec2 coordinate)
{
    Vec3 ray { coordinate.x - eye.x, coordinate.y - eye.y, -eye.z };
    const float length =
        std::sqrt(ray.x * ray.x + ray.y * ray.y + ray.z * ray.z);
    if (length <= 0.0001f) {
        return 1.0f;
    }
    ray = { ray.x / length, ray.y / length, ray.z / length };
    // No finest erosion, as in the map.
    return skyClouds::opening(eye, ray, lanes.projection.z, 0.0f);
}

// CloudLight.glsl's cloudLightGap, for what has to know on the CPU where
// the sun falls: one for open sky, zero under a cloud no light gets
// through, and one outside the map and with the cloud light off, as in the
// shader. `eye` is the camera the frame is drawn from.
[[nodiscard]] inline float cloudLightGap(
    const CloudLightLanes& lanes,
    Vec3 eye,
    Vec2 coordinate)
{
    if (lanes.mapArea.z <= 0.0f || lanes.mapArea.w <= 0.0f) {
        return 1.0f;
    }
    const Vec2 uv {
        (coordinate.x - lanes.mapArea.x) * lanes.mapArea.z,
        (coordinate.y - lanes.mapArea.y) * lanes.mapArea.w,
    };
    const float fromEdge = std::min(
        std::min(uv.x, 1.0f - uv.x), std::min(uv.y, 1.0f - uv.y));
    const float inside =
        std::clamp(fromEdge / cloudLightMapBorder, 0.0f, 1.0f);
    if (inside <= 0.0f) {
        return 1.0f;
    }
    return 1.0f + (cloudLightOpening(lanes, eye, coordinate) - 1.0f) * inside;
}

// The frame lanes WindSway.glsl reads, in SceneFrame.glsl's order. All zero
// when the wind is off, which is what the shader tests. The gust is a wave
// that travels downwind, so the lanes carry it as phase: radians per world
// unit and radians per second.
struct WindLanes {
    Vec4 directionAndTime {};
    Vec4 sway {};
};

[[nodiscard]] inline WindLanes windLanes(
    const RenderFrameData::Lighting& lighting, float effectAnimationTimeSeconds)
{
    const auto& wind = lighting.wind;
    if (!wind.enabled || wind.swayAmplitude <= 0.0f) {
        return {};
    }
    const float length = std::sqrt(
        wind.direction.x * wind.direction.x + wind.direction.y * wind.direction.y);
    const Vec2 direction = length > 0.0001f
        ? Vec2 { wind.direction.x / length, wind.direction.y / length }
        : Vec2 { 1.0f, 0.0f };
    constexpr float twoPi = 6.28318530718f;
    const float perUnit = twoPi / std::max(wind.gustLength, 0.01f);
    return {
        .directionAndTime = { direction.x, direction.y,
            std::isfinite(effectAnimationTimeSeconds)
                ? std::max(effectAnimationTimeSeconds, 0.0f) : 0.0f,
            0.0f },
        .sway = { wind.swayAmplitude, perUnit,
            perUnit * std::max(wind.gustSpeed, 0.0f),
            std::clamp(wind.flutter, 0.0f, 1.0f) },
    };
}

// The frame lanes GroundSeams.glsl reads, in SceneFrame.glsl's order. All
// zero when the grid is plain lines, which is what the shader tests: a width
// of zero means no seams, whatever the other lanes say.
struct GroundSeamLanes {
    Vec4 shape {};
    Vec4 tint {};
};

[[nodiscard]] inline GroundSeamLanes groundSeamLanes(
    const RenderFrameData::GridOverlay& grid)
{
    const auto& seams = grid.seams;
    if (!seams.enabled || !(seams.width > 0.0f)) {
        return {};
    }
    const auto lane = [](float value, float most, float lost = 0.0f) {
        return std::isfinite(value) ? std::clamp(value, 0.0f, most) : lost;
    };
    return {
        // Past these a joint is no longer one: a border may not stray beyond
        // the middle of its cells, nor a crevice or its shade take over the
        // stones.
        .shape = { std::min(seams.width, 0.25f), lane(seams.wobble, 0.25f),
            lane(seams.softness, 0.5f), 0.0f },
        // A tint that is no number leaves the ground its own colour.
        .tint = { lane(seams.tint.x, 1.0f, 1.0f), lane(seams.tint.y, 1.0f, 1.0f),
            lane(seams.tint.z, 1.0f, 1.0f), lane(seams.wornEdge, 1.0f) },
    };
}

// How the bloom's two scales reach the screen. The tonemap adds the bloom
// target times total. The pass that lays the skirt over the core writes the
// skirt times wideShare and keeps coreShare of the core, so each scale
// arrives at its own intensity whatever the other is set to. A skirt of no
// strength is not drawn, and the core then stands alone at full share.
struct BloomMix {
    float total = 0.0f;
    float coreShare = 1.0f;
    float wideShare = 0.0f;

    [[nodiscard]] bool drawsWide() const { return wideShare > 0.0f; }
};

[[nodiscard]] inline BloomMix bloomMix(float coreIntensity, float wideIntensity)
{
    const float core = std::max(coreIntensity, 0.0f);
    const float wide = std::max(wideIntensity, 0.0f);
    if (wide <= 0.0f) {
        return { .total = core };
    }
    const float total = core + wide;
    return {
        .total = total,
        .coreShare = core / total,
        .wideShare = wide / total,
    };
}

// What the cloud light does to the sun inside one participating medium: how
// much a cloud takes away, and how much brighter a gap glows. The air uses
// its own strength and gain. A medium dense enough to be read as a surface
// takes the light as a surface does: the surfaces' strength and no lift. It
// says so with cloudLightGainOfASurface, which no real gain can be. Off, it
// is no dimming at all, which is what the shader tests.
struct CloudLightMedium {
    float strength = 0.0f;
    float gain = 1.0f;
};

inline constexpr float cloudLightGainOfASurface = 0.0f;

[[nodiscard]] inline CloudLightMedium cloudLightMedium(
    const RenderFrameData::Lighting& lighting,
    bool readsAsSurface)
{
    const RenderFrameData::Lighting::CloudLight& clouds = lighting.cloudLight;
    if (!clouds.enabled) {
        return {};
    }
    if (readsAsSurface) {
        return {
            .strength = std::clamp(clouds.surfaceStrength, 0.0f, 1.0f),
            .gain = cloudLightGainOfASurface,
        };
    }
    return {
        .strength = std::clamp(clouds.mediumStrength, 0.0f, 1.0f),
        .gain = std::max(clouds.mediumGain, 1.0f),
    };
}

} // namespace sokoban
