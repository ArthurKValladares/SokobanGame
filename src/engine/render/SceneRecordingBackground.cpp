#include "engine/render/SceneRecordingSession.hpp"

#include "engine/render/BackgroundIslandBake.hpp"
#include "engine/render/IsoScenePreparer.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>

namespace sokoban {
namespace {

// What sky_clouds.frag.glsl is given. The mist that gathers round the islands
// below the board is part of the sky.
struct SkyPush {
    std::array<Vec4, 4> worldFromClip;
    Vec4 viewArea;
    // x = the effect clock the clouds drift by.
    Vec4 clock;
    Vec4 sunDirection;
    Vec4 tint;
    // How dense the mist is, how close it gathers, and how many islands.
    Vec4 mist;
    std::array<Vec4, backgroundIslandMistSphereCount> mistSpheres;
};
static_assert(offsetof(SkyPush, mist) == 128);
static_assert(sizeof(SkyPush) == sizeof(GpuDrawInstance));

// The CPU twin of shaders/include/BackgroundIslandDraw.glsl.
struct IslandPush {
    // Pushed for every draw.
    struct Draw {
        Mat4 worldFromModel;
        Vec4 part;
        Vec4 island;
    } draw;
    // Pushed once for the pass.
    struct View {
        Mat4 clipFromWorld;
        Vec4 air;
        Vec4 sunDirection;
        Vec4 skyTint;
        Vec4 sunRadiance;
        Vec4 ambientRadiance;
        Vec4 lightDirection;
    } view;
};
static_assert(offsetof(IslandPush, view) == 96);
static_assert(sizeof(IslandPush) == sizeof(GpuDrawInstance));

// The islands stand dozens of tiles beyond the board, outside the scene's own
// depth range, so they are projected with one fitted to those in view.
[[nodiscard]] IsoRenderLayout layoutReaching(
    IsoRenderLayout layout, std::span<const BackgroundIslandDraw> draws)
{
    float nearest = std::numeric_limits<float>::max();
    float farthest = 0.0f;
    for (const BackgroundIslandDraw& draw : draws) {
        const float depth = dot(xyz(draw.sphere) - layout.cameraPosition, layout.cameraForward);
        // Peak, keel, trees and drifting rocks all lie within this of the
        // middle of the rim.
        const float bound = draw.sphere.w * 2.5f + 6.0f;
        nearest = std::min(nearest, depth - bound);
        farthest = std::max(farthest, depth + bound);
    }
    layout.nearestDepth = std::max(nearest * 0.9f, 1.0f);
    layout.farthestDepth = std::max(farthest * 1.1f, layout.nearestDepth + 1.0f);
    return layout;
}

} // namespace

// Drawn before any geometry, so that refraction, fog and the preview inset
// all see the same sky. It leaves the depth clear and the ambient mask at
// zero: the background must neither hide tiles nor receive SSAO.
void SceneRecordingSession::drawBackground(const ScenePass& pass)
{
    placeIslands(pass.scene);
    drawSkyClouds(pass);
    if (!islands_.draws.empty()) {
        drawBackgroundIslands(pass);
    }
}

// The islands in view for this scene, placed afresh for every pass: a
// refraction or an inset sees them from its own camera.
void SceneRecordingSession::placeIslands(const SceneInput& scene)
{
    islands_.clear();
    const RenderFrameData& frame = scene.frameData;
    const Lighting::BackgroundIslands& settings = frame.lighting.backgroundIslands;
    if (!settings.enabled) {
        return;
    }
    const float seconds = frame.effectAnimationTimeSeconds;
    const BackgroundIslandView view =
        backgroundIslandView(scene.prepared.isoLayout, scene.prepared.renderExtent);
    if (frame.backgroundIslandSource == RenderFrameData::BackgroundIslandSource::Baked) {
        // The level's own islands, where its bake put them.
        expandBackgroundIslands(
            std::span(frame.backgroundIslands).first(frame.backgroundIslandCount),
            view, seconds, settings.placement, islands_);
    } else {
        // A frame that names no arrangement gets one from its board's size, so
        // worlds of different sizes do not share their scenery.
        const uint32_t seed = frame.backgroundIslandSeed != 0
            ? frame.backgroundIslandSeed
            : 0x9e3779b9U ^ (frame.boardWidth * 73856093U) ^
                (frame.boardHeight * 19349663U) ^ (frame.boardDepth * 83492791U);
        placeBackgroundIslands(seed, view, seconds, settings.placement, islands_);
    }
    // All of it or none: an island without its trees, or the mist of an island
    // that is not there yet, would show for the frames its models take to
    // load. The frame asks for every model whatever is in view
    // (renderAssetRequirementsForFrame), so this ends once and for good.
    if (!std::ranges::all_of(islands_.draws, [&](const BackgroundIslandDraw& draw) {
            const RenderModel model = frame.backgroundIslandModels[draw.model];
            return !model.isCube() && models_.modelReady(model);
        })) {
        islands_.clear();
    }
}

void SceneRecordingSession::drawSkyClouds(const ScenePass& pass)
{
    const RenderFrameData& frame = pass.scene.frameData;
    const PreparedRenderScene& scene = pass.scene.prepared;
    const Lighting::BackgroundIslands& settings = frame.lighting.backgroundIslands;
    SkyPush sky {
        .worldFromClip = matrixColumns(
            inverse(isoClipFromWorld(scene.isoLayout, scene.renderExtent))),
        .viewArea = toVec4(pass.area),
        .clock = { frame.effectAnimationTimeSeconds, 0.0f, 0.0f, 0.0f },
        .sunDirection = toVec4(frame.lighting.skySunDirection, 0.0f),
        .tint = toVec4(frame.lighting.skyTint, 0.0f),
        .mist = { settings.mistOpacity, settings.mistGather,
            static_cast<float>(islands_.mistSphereCount), 0.0f },
        .mistSpheres = {},
    };
    std::copy_n(islands_.mistSpheres.begin(), islands_.mistSphereCount, sky.mistSpheres.begin());
    bindPipeline(RenderPipeline::SkyClouds);
    setDrawState({ .depthTest = false, .depthWrite = false });
    pushConstants(&sky, sizeof(sky));
    vkCmdDraw(commandBuffer_, 3, 1, 0, 0);
    ++stats_.drawCalls;
    countGeometry(3);
}

// They use the depth buffer among themselves and hand it back empty, so that
// nothing on the board, and no pass that reads depth afterwards, ever meets
// them. They are part of the background, like the sky.
void SceneRecordingSession::drawBackgroundIslands(const ScenePass& pass)
{
    const RenderFrameData& frame = pass.scene.frameData;
    const PreparedRenderScene& scene = pass.scene.prepared;
    const Lighting& lighting = frame.lighting;
    const Lighting::BackgroundIslands& settings = lighting.backgroundIslands;
    const Vec2 viewSize = toVec2(pass.area.extent);
    // The last float of three of these is the waterfalls': how much their
    // water hides, and the picture's size in pixels, by which a particle too
    // small to show is widened.
    const IslandPush::View view {
        .clipFromWorld =
            isoClipFromWorld(layoutReaching(scene.isoLayout, islands_.draws), scene.renderExtent),
        .air = { frame.effectAnimationTimeSeconds, settings.haze, settings.hazeToSky,
            settings.mistOpacity },
        .sunDirection = toVec4(lighting.skySunDirection, settings.mistGather),
        .skyTint = toVec4(lighting.skyTint, settings.surfaceDetail),
        .sunRadiance =
            toVec4(lighting.sun.color * lighting.sun.intensity, settings.waterfallOpacity),
        .ambientRadiance =
            toVec4(lighting.ambient.color * lighting.ambient.intensity, viewSize.x),
        .lightDirection = toVec4(
            normalizeOr(lighting.sun.direction, lighting.skySunDirection), viewSize.y),
    };
    const auto pushDraw = [this](const IslandPush::Draw& draw) {
        pushConstants(&draw, sizeof(draw), offsetof(IslandPush, draw));
    };
    bindPipeline(RenderPipeline::BackgroundIslands);
    setDrawState({});
    pushConstants(&view, sizeof(view), offsetof(IslandPush, view));
    Tile tile {};
    for (const BackgroundIslandDraw& draw : islands_.draws) {
        tile.model = frame.backgroundIslandModels[draw.model];
        const VulkanModelResources::MeshView mesh = models_.meshForTile(tile, frameIndex_);
        if (!mesh.vertexBuffer || mesh.indexCount == 0) {
            continue;
        }
        pushDraw({
            .worldFromModel = draw.worldFromModel,
            // A rock's drift is given in tiles; the model is scaled.
            .part = { draw.seed, settings.rockDrift / std::max(draw.scale, 0.01f), draw.scale,
                0.0f },
            .island = draw.sphere,
        });
        bindMesh(mesh.vertexBuffer, mesh.vertexOffset, mesh.indexBuffer, mesh.indexOffset);
        vkCmdDrawIndexed(commandBuffer_, mesh.indexCount, 1, 0, 0, 0);
        ++stats_.drawCalls;
        countGeometry(mesh.indexCount);
    }

    // The waterfalls, over the islands and behind whatever of them is nearer:
    // tested against the depth the islands wrote, writing none. No vertex
    // buffers: the shader makes each particle from its number.
    if (!islands_.waterfalls.empty() && settings.waterfallOpacity > 0.0f) {
        bindPipeline(RenderPipeline::BackgroundIslandWaterfalls);
        setDrawState({ .depthWrite = false });
        const auto liquid =
            static_cast<float>(backgroundIslandLiquid(settings.placement.biome));
        constexpr uint32_t vertexCount = backgroundIslandWaterfallParticles * 6U;
        for (const BackgroundIslandWaterfall& waterfall : islands_.waterfalls) {
            pushDraw({
                .worldFromModel = waterfall.worldFromFall,
                .part = { waterfall.seed, waterfall.fall, waterfall.width, liquid },
                .island = waterfall.sphere,
            });
            vkCmdDraw(commandBuffer_, vertexCount, 1, 0, 0);
            ++stats_.drawCalls;
            countGeometry(vertexCount);
        }
    }

    // Hand the depth buffer back as the pass began it.
    const VkClearAttachment clear {
        .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
        .clearValue = { .depthStencil = { .depth = 1.0f, .stencil = 0 } },
    };
    const VkClearRect area { .rect = pass.area, .baseArrayLayer = 0, .layerCount = 1 };
    vkCmdClearAttachments(commandBuffer_, 1, &clear, 1, &area);
}

} // namespace sokoban
