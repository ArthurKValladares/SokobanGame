#include "engine/render/SceneRecordingSession.hpp"

#include "engine/Profiler.hpp"
#include "engine/render/AtmosphereMath.hpp"
#include "engine/render/FogOfWarConfig.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/LightingConfig.hpp"
#include "engine/render/SceneDrawLanes.hpp"

#include <algorithm>

namespace sokoban {
namespace {

using FogVolume = RenderFrameData::OverworldFogVolume;

// Bounded volumes use the camera-to-surface ray rather than the global
// cutoff; a positive value keeps the shared shader input valid and documents
// that distinction.
constexpr float unusedMaxDistance = 1.0f;

[[nodiscard]] bool airReadsDepth(const RenderFrameData::Lighting::Atmosphere& air)
{
    return air.enabled && air.density > 0.0f && air.maxDistance > 0.0f &&
        air.scatteringStrength > 0.0f;
}

// The mist needs a board to hang under as well as a medium worth marching.
[[nodiscard]] bool islandMistReadsDepth(const RenderFrameData& frame)
{
    const RenderFrameData::Lighting::IslandMist& mist = frame.lighting.islandMist;
    return mist.enabled && mist.density > 0.0f && mist.depth > 0.0f &&
        mist.scatteringStrength > 0.0f && mist.sampleCount > 0 &&
        frame.boardWidth > 0 && frame.boardHeight > 0;
}

// What is left of a medium's samples at the player's fog quality.
[[nodiscard]] uint32_t fogSamples(const RenderFrameData& frame, uint32_t full)
{
    const float share = std::clamp(frame.lighting.fogDetail, 0.0f, 1.0f);
    return std::max(1U, static_cast<uint32_t>(static_cast<float>(full) * share + 0.5f));
}

[[nodiscard]] constexpr Vec3 positive(Vec3 value) { return maxComponents(value, {}); }

// The part of the reduced target that an area of the view is marched in.
[[nodiscard]] VkRect2D integrationArea(
    const VkRect2D& area, VkExtent2D viewExtent, VkExtent2D integrationExtent)
{
    struct Span {
        uint32_t start;
        uint32_t length;
    };
    const auto scaled = [](int32_t start, uint32_t length, uint32_t from, uint32_t to) {
        // The full-resolution composite gathers a 3x3 neighborhood centred on
        // each pixel, which reaches one integration texel to either side.
        // Retain two around the projected silhouette so that every gathered
        // sample has been refreshed for this medium: one for that reach, and
        // one because the two extents are not an exact ratio of each other.
        constexpr uint64_t margin = 2;
        const uint64_t first = static_cast<uint64_t>(start) * to / from;
        const uint64_t last =
            ((static_cast<uint64_t>(start) + length) * to + from - 1U) / from;
        const uint64_t low = first > margin ? first - margin : 0U;
        const uint64_t high = std::min<uint64_t>(last + margin, to);
        return Span { static_cast<uint32_t>(low), static_cast<uint32_t>(high - low) };
    };
    const Span across = scaled(
        area.offset.x, area.extent.width, viewExtent.width, integrationExtent.width);
    const Span down = scaled(
        area.offset.y, area.extent.height, viewExtent.height, integrationExtent.height);
    return {
        .offset = { static_cast<int32_t>(across.start), static_cast<int32_t>(down.start) },
        .extent = { across.length, down.length },
    };
}

} // namespace

// The view a medium is laid over.
struct SceneRecordingSession::AtmosphereView {
    const RenderFrameData& frame;
    Mat4 clipFromWorld;
    // The part of the scene target the view fills.
    VkRect2D area;
    // How much of the reduced target it is marched in, from its corner.
    VkExtent2D integrationExtent;
    // Whether the multisampled color is still drawn into afterwards, and the
    // media go over it as well as over what it resolves to.
    bool multisampled = false;
    bool preview = false;
};

// One participating medium. Without a volume it fills the view up to a
// distance, and the settings past `sampleCount` say nothing.
struct SceneRecordingSession::AtmosphereMedium {
    Lighting::Atmosphere air;
    uint32_t sampleCount = 0;
    std::optional<RenderFrameData::OverworldFogVolume> volume {};
    // Density fades to nothing over this distance inside the box's sides.
    float edgeFadeDistance = 0.0f;
    // Thinning per world unit below the medium's base height.
    float depthFalloff = 0.0f;
    // The share of the frame's ambient light the medium scatters.
    float ambientScale = 1.0f;
    // At one the medium's thickness is measured straight down: a ray that
    // crosses it at a slant gathers no more of it than a vertical one. At
    // zero it is measured along the ray, as a real medium's is.
    float verticalThickness = 0.0f;
    // How far the sun's shadow spreads in the medium for each world unit
    // under its base height. See sunVisibility in atmosphere.frag.glsl.
    float shadowSoftening = 0.0f;
    // A medium dense enough to be read as a surface takes the cloud light as
    // a surface does: at the surfaces' strength, and without the rays.
    bool readsAsSurface = false;
    // How finely noise breaks the medium up, how much, and how far it has
    // drifted: the effect clock times the field's speed.
    struct Noise {
        float scale = 0.0f;
        float strength = 0.0f;
        float offset = 0.0f;
    };
    Noise density {};
    Noise tint {};

    // What draws both of the medium's passes.
    [[nodiscard]] GpuDrawInstance constants(const AtmosphereView& view) const;
};

bool groundFogReadsDepth(const RenderFrameData& frame)
{
    return frame.lighting.groundFog > 0.0f && frame.viewMode == RenderViewMode::Isometric3D &&
        frame.boardWidth > 0 && frame.boardHeight > 0;
}

bool atmosphereReadsDepth(const RenderFrameData& frame)
{
    return airReadsDepth(frame.lighting.atmosphere) || groundFogReadsDepth(frame) ||
        islandMistReadsDepth(frame) || !frame.overworldFogVolumes.empty();
}

GpuDrawInstance SceneRecordingSession::AtmosphereMedium::constants(
    const AtmosphereView& view) const
{
    const Lighting& lighting = view.frame.lighting;
    const CloudLightMedium clouds = cloudLightMedium(lighting, readsAsSurface);
    const Vec2 marched = toVec2(view.integrationExtent);
    GpuDrawInstance result {
        .vertices = matrixColumns(inverse(view.clipFromWorld)),
        .passData = {},
        .color = toVec4(positive(air.color), std::max(air.density, 0.0f)),
        .normalAndAmbientRed = toVec4(positive(lighting.sun.color * lighting.sun.intensity),
            std::max(air.scatteringStrength, 0.0f)),
        .sunDirectionAndAmbientGreen =
            toVec4(lighting.sun.direction, std::clamp(air.anisotropy, -0.85f, 0.85f)),
        .sunRadianceAndAmbientBlue = {
            std::max(air.heightFalloff, 0.0f),
            air.baseHeight,
            std::max(air.maxDistance, 0.0f),
            static_cast<float>(sampleCount),
        },
        .shadowOptions = {
            lighting.shadows.enabled && !readsAsSurface ? 1.0f : 0.0f,
            std::clamp(lighting.shadows.opacity, 0.0f, 1.0f),
            std::max(lighting.shadows.bias, 0.0f),
            tint.strength,
        },
        .materialOptions = toVec4(positive(lighting.ambient.color *
            (lighting.ambient.intensity * std::max(ambientScale, 0.0f))), tint.offset),
        .gridColor = {
            marched.x,
            marched.y,
            // Two flags for the composite: one that it replaces the scene, two
            // that it leaves alone what no geometry covers.
            (view.multisampled ? 1.0f : 0.0f) + (view.frame.flatBackground ? 2.0f : 0.0f),
            std::max(shadowSoftening, 0.0f),
        },
        .textureOptions = {
            std::max(depthFalloff, 0.0f),
            std::clamp(verticalThickness, 0.0f, 1.0f),
            clouds.strength,
            clouds.gain,
        },
    };
    if (volume) {
        result.passData = {
            toVec4(volume->minimum, view.preview ? 2.0f : 1.0f),
            toVec4(volume->maximum, tint.scale),
            // Ground fog, all a preview has, has no reveal circle. There these
            // lanes locate the camera's depth pixels in the shared target.
            view.preview ? toVec4(view.area)
                         : Vec4 { volume->revealOrigin.x, volume->revealOrigin.y,
                               volume->revealRadius, volume->revealFeather },
            Vec4 { density.offset, edgeFadeDistance, density.scale, density.strength },
        };
    }
    return result;
}

void SceneRecordingSession::recordAtmosphere(const SceneInput& scene, bool keepMultisampledColor)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record atmosphere");
    const RenderFrameData& frame = scene.frameData;
    const Lighting& lighting = frame.lighting;
    // An SSAO debug view is a diagnostic replacement for scene color. Fogging
    // it would turn the supposedly raw mask into a tinted image and invalidate
    // captures used to tune the bilateral filter.
    if (!atmosphereReadsDepth(frame) ||
        lighting.ambientOcclusion.debug != Lighting::AmbientOcclusion::Debug::Off) {
        return;
    }
    const AtmosphereView view {
        .frame = frame,
        .clipFromWorld = isoClipFromWorld(scene.prepared.isoLayout, scene.prepared.renderExtent),
        .area = wholeArea(swapchain_.renderExtent()),
        .integrationExtent = postTargets_.atmosphere.extent(),
        .multisampled = keepMultisampledColor && swapchain_.resolveColorView(),
    };
    if (airReadsDepth(lighting.atmosphere)) {
        const GpuPhase phase(*this, VulkanGpuPhase::AtmosphereGlobal);
        recordAtmosphereMedium(view, {
            .air = lighting.atmosphere,
            .sampleCount = fogSamples(frame, config::atmosphereSampleCount),
        });
    }
    const bool mist = islandMistReadsDepth(frame);
    const bool groundFog = groundFogReadsDepth(frame);
    if (!mist && !groundFog && frame.overworldFogVolumes.empty()) {
        return;
    }
    // The mist lies below the board and the fog of war on top of it, so the
    // mist goes first: each medium is composited over what is already there.
    const GpuPhase phase(*this, VulkanGpuPhase::AtmosphereVolumes);
    if (mist) {
        recordAtmosphereMedium(view, islandMist(frame));
    }
    if (groundFog) {
        recordAtmosphereMedium(view, groundFogBank(frame));
    }
    for (const FogVolume& volume : frame.overworldFogVolumes) {
        recordAtmosphereMedium(view, fogOfWar(frame, volume));
    }
}

// All of the atmosphere a preview shows. The main view's phases already own
// this frame's timestamps.
void SceneRecordingSession::recordPreviewGroundFog(
    const SceneInput& preview, const VkRect2D& area)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record atmosphere");
    recordAtmosphereMedium({
        .frame = preview.frameData,
        .clipFromWorld =
            isoClipFromWorld(preview.prepared.isoLayout, preview.prepared.renderExtent),
        .area = area,
        .integrationExtent = atmosphereIntegrationExtent(area.extent),
        .preview = true,
    }, groundFogBank(preview.frameData));
}

// The island mist: one bounded medium hanging below the part of the board the
// camera frames. Its box comes from the frame's own camera extent, so the
// frame builders do not have to place it, and in the overworld it stays with
// the screen in view instead of filling the air under the whole map.
SceneRecordingSession::AtmosphereMedium SceneRecordingSession::islandMist(
    const RenderFrameData& frame)
{
    const Lighting::IslandMist& mist = frame.lighting.islandMist;
    const FramedBoardArea framed = framedBoardArea(frame);
    const AtmosphereVolumeBounds bounds = islandMistBounds(
        framed.minimum, framed.maximum, mist.topHeight, mist.depth, mist.reach);
    const float clock = frame.effectAnimationTimeSeconds;
    return {
        .air = {
            .enabled = true,
            .color = mist.color,
            .density = mist.density,
            // The box ends at the top height, so nothing lies above it.
            .heightFalloff = 0.0f,
            .baseHeight = mist.topHeight,
            .maxDistance = unusedMaxDistance,
            .scatteringStrength = mist.scatteringStrength,
            .anisotropy = mist.anisotropy,
        },
        .sampleCount = fogSamples(frame, mist.sampleCount),
        // A negative reveal radius is the default: nothing is cleared.
        .volume = FogVolume { .minimum = bounds.minimum, .maximum = bounds.maximum },
        .edgeFadeDistance = mist.reach,
        .depthFalloff = mist.depthFalloff,
        .ambientScale = mist.ambientStrength,
        // Otherwise the glow would thicken toward the top of the screen, where
        // rays run flatter, and with every degree a board's camera is pitched
        // away from straight down.
        .verticalThickness = 1.0f,
        .shadowSoftening = mist.shadowSoftening,
        .density = { mist.noiseScale, mist.noiseStrength, clock * mist.noiseSpeed },
        .tint = { mist.colorNoiseScale, mist.colorNoiseStrength, clock * mist.colorNoiseSpeed },
    };
}

// A bank resting at terrain and water level, thinning through the actors
// above it and spilling into the open air around the board.
SceneRecordingSession::AtmosphereMedium SceneRecordingSession::groundFogBank(
    const RenderFrameData& frame)
{
    const FramedBoardArea board = framedBoardArea(frame);
    const float base = groundFogBaseHeight(frame, board.minimum, board.maximum);
    const float clock = frame.effectAnimationTimeSeconds;
    constexpr float reach = 14.0f;
    return {
        .air = {
            .enabled = true,
            .color = frame.lighting.groundFogColor,
            .density = 0.32f * std::clamp(frame.lighting.groundFog, 0.0f, 1.0f),
            .heightFalloff = 1.25f,
            .baseHeight = base,
            .maxDistance = unusedMaxDistance,
            .scatteringStrength = 0.72f,
            .anisotropy = 0.12f,
        },
        .sampleCount = fogSamples(frame, 20),
        .volume = FogVolume {
            .minimum = { board.minimum.x - reach, board.minimum.y - reach, base - 4.0f },
            .maximum = { board.maximum.x + reach, board.maximum.y + reach, base + 3.5f },
        },
        .edgeFadeDistance = reach,
        .depthFalloff = 0.8f,
        .verticalThickness = 0.4f,
        .density = { 0.38f, 0.20f, clock * 0.09f },
        .tint = { 0.23f, 0.10f, clock * 0.05f },
    };
}

SceneRecordingSession::AtmosphereMedium SceneRecordingSession::fogOfWar(
    const RenderFrameData& frame, const FogVolume& volume)
{
    const float clock = frame.effectAnimationTimeSeconds;
    return {
        .air = {
            .enabled = true,
            .color = config::fogOfWarColor,
            .density = config::fogOfWarDensity,
            .heightFalloff = 0.0f,
            .baseHeight = config::fogOfWarMinimumHeight,
            .maxDistance = unusedMaxDistance,
            .scatteringStrength = config::fogOfWarScatteringStrength,
            .anisotropy = config::fogOfWarAnisotropy,
        },
        .sampleCount = config::fogOfWarSampleCount,
        .volume = volume,
        .edgeFadeDistance = config::fogOfWarEdgeFadeDistance,
        // Thick enough to hide a screen: the cloud light falls on its top as
        // it would on the ground under it.
        .readsAsSurface = true,
        .density = { config::fogOfWarNoiseScale, config::fogOfWarNoiseStrength,
            clock * config::fogOfWarNoiseSpeed },
        .tint = { config::fogOfWarColorNoiseScale, config::fogOfWarColorNoiseStrength,
            clock * config::fogOfWarColorNoiseSpeed },
    };
}

// Marches the medium into the reduced-resolution target, then lays it over
// the scene.
void SceneRecordingSession::recordAtmosphereMedium(
    const AtmosphereView& view, const AtmosphereMedium& medium)
{
    const VkExtent2D extent = view.area.extent;
    VkRect2D covered = wholeArea(extent);
    if (medium.volume) {
        const std::optional<AtmosphereScreenRect> projected = projectAtmosphereVolumeToScreen(
            view.clipFromWorld, medium.volume->minimum, medium.volume->maximum,
            extent.width, extent.height);
        if (!projected) {
            return;
        }
        covered = {
            .offset = { static_cast<int32_t>(projected->x), static_cast<int32_t>(projected->y) },
            .extent = { projected->width, projected->height },
        };
    }
    ++stats_.atmosphereMediaCount;
    stats_.atmosphereCompositePixels +=
        static_cast<uint64_t>(covered.extent.width) * covered.extent.height;
    stats_.atmosphereUnscissoredPixels += static_cast<uint64_t>(extent.width) * extent.height;

    // Only the medium that fills the view has timestamps of its own.
    const bool timed = !medium.volume;
    const GpuDrawInstance constants = medium.constants(view);
    VulkanColorTarget& target = postTargets_.atmosphere;
    {
        const GpuPhase phase(*this, VulkanGpuPhase::AtmosphereGlobalIntegration, timed);
        target.beginDrawing(commandBuffer_, stats_);
        drawFullscreen({
            .pipeline = RenderPipeline::Atmosphere,
            .target = target.view(),
            .area = integrationArea(covered, extent, view.integrationExtent),
        }, constants);
        target.publish(commandBuffer_, stats_);
    }

    covered.offset.x += view.area.offset.x;
    covered.offset.y += view.area.offset.y;
    // The ordinary path uses fixed-function blending in place. Where the
    // multisampled color is drawn into later, it has to be replaced as well:
    // the composite samples the already-resolved scene there, so that SSAO and
    // the media before this one survive.
    if (view.multisampled) {
        swapchain_.copyResolvedSceneColor(commandBuffer_, stats_, covered);
    }
    swapchain_.synchronizeAtmosphereComposite(commandBuffer_, view.multisampled, stats_);
    const GpuPhase phase(*this, VulkanGpuPhase::AtmosphereGlobalComposite, timed);
    drawFullscreen({
        .pipeline = view.multisampled ? RenderPipeline::AtmosphereCompositeMultisample
                                      : RenderPipeline::AtmosphereComposite,
        .target = view.multisampled ? swapchain_.renderColorView()
                                    : swapchain_.resolvedColorView(),
        .area = covered,
        .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
        .resolveTarget = view.multisampled ? swapchain_.resolveColorView() : VK_NULL_HANDLE,
    }, constants);
}

} // namespace sokoban
