#include "engine/render/SceneRecordingSession.hpp"

#include "engine/Profiler.hpp"
#include "engine/render/BloomConfig.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/LightingConfig.hpp"
#include "engine/render/SceneDrawLanes.hpp"
#include "engine/render/Tonemap.hpp"

#include <algorithm>

namespace sokoban {
namespace {

// The two intensities as this frame wants them: the skirt only where the
// frame asked for it.
[[nodiscard]] BloomMix bloomMixFor(const RenderFrameData::OutputTransform& output)
{
    return bloomMix(config::bloomIntensity,
        output.bloomWideEnabled ? config::bloomWideIntensity : 0.0f);
}

} // namespace

bool ambientOcclusionReadsScene(const RenderFrameData& frame)
{
    using AmbientOcclusion = RenderFrameData::Lighting::AmbientOcclusion;
    const AmbientOcclusion& settings = frame.lighting.ambientOcclusion;
    return settings.enabled &&
        (settings.strength > 0.0f || settings.debug != AmbientOcclusion::Debug::Off);
}

// Every full-screen shader works from gl_FragCoord alone, so where the
// viewport lies does not matter as long as it covers the area.
void SceneRecordingSession::drawFullscreen(
    const FullscreenPass& pass, const GpuDrawInstance& constants)
{
    const VkRenderingAttachmentInfo color {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = pass.target,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .resolveMode = pass.resolveTarget ? VK_RESOLVE_MODE_AVERAGE_BIT : VK_RESOLVE_MODE_NONE,
        .resolveImageView = pass.resolveTarget,
        .resolveImageLayout = pass.resolveTarget
            ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        .loadOp = pass.loadOp,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = { .color = pass.clearColor },
    };
    const VkRenderingInfo rendering {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = pass.area,
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    vkCmdBeginRendering(commandBuffer_, &rendering);
    ++stats_.renderPasses;
    if (pass.draws) {
        bindPipeline(pass.pipeline);
        const VkViewport viewport = viewportOver(pass.area);
        vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer_, 0, 1, &pass.area);
        pushConstants(constants);
        vkCmdDraw(commandBuffer_, 3, 1, 0, 0);
        ++stats_.drawCalls;
    }
    vkCmdEndRendering(commandBuffer_);
}

// Drawn before every pass that looks the cloud light up, and in every frame:
// the shaders that sample the map are bound whether or not a frame has a
// cloud light.
void SceneRecordingSession::recordCloudLightMap()
{
    const Label label(*this, "Cloud light map", { 0.85f, 0.75f, 0.35f, 1.0f });
    const bool drawsClouds = cloudLightDrawsClouds(inputs_.game.frameData);
    const Vec2 size = toVec2(cloudLightMap_.extent());
    cloudLightMap_.beginDrawing(commandBuffer_, stats_);
    drawFullscreen({
        .pipeline = RenderPipeline::CloudLightMap,
        .target = cloudLightMap_.view(),
        .area = wholeArea(cloudLightMap_.extent()),
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        // An open sun far from any cloud, for a frame that draws none.
        .clearColor = { { 1.0f, 0.0f, 0.0f, 1.0f } },
        .draws = drawsClouds,
    }, { .vertices = {}, .passData = { Vec4 { 0.0f, 0.0f, size.x, size.y } } });
    if (drawsClouds) {
        countGeometry(3);
    }
    cloudLightMap_.publish(commandBuffer_, stats_);
}

// Works out at half resolution how much of the ambient light reaches each
// pixel, then darkens the ambient part of the scene by it.
void SceneRecordingSession::recordAmbientOcclusion()
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record SSAO");
    const bool enabled = stats_.ssaoColorSnapshotCopied;
    const RenderFrameData::Lighting::AmbientOcclusion& settings =
        inputs_.game.frameData.lighting.ambientOcclusion;
    VulkanColorTarget& occlusion = postTargets_.ambientOcclusion;
    using Debug = RenderFrameData::Lighting::AmbientOcclusion::Debug;
    // Both draws read the same block. The estimator uses the half-resolution
    // extent to map its fragment coordinates over the full depth image. The
    // composite reuses the inverse projection and plane-distance threshold.
    GpuDrawInstance constants {};
    if (enabled) {
        const PreparedRenderScene& scene = inputs_.game.prepared;
        const Mat4 clipFromView = isoClipFromView(scene.isoLayout, scene.renderExtent);
        const Vec2 size = toVec2(occlusion.extent());
        constants.vertices = matrixColumns(inverse(clipFromView));
        constants.passData = matrixColumns(clipFromView);
        constants.color = {
            settings.strength,
            config::ssaoRadiusWorld,
            config::ssaoBiasWorld,
            settings.debug == Debug::AmbientMask ? 2.0f
                : settings.debug == Debug::Occlusion ? 1.0f : 0.0f,
        };
        constants.normalAndAmbientRed = {
            size.x, size.y, config::ssaoBilateralDepthSigmaWorld, 0.0f };
    }
    {
        // The composite reads the scene and writes it back, which it cannot do
        // to the attachment it is bound to.
        const GpuPhase phase(*this, VulkanGpuPhase::SsaoSnapshot);
        if (enabled) {
            swapchain_.copyResolvedSceneColor(commandBuffer_, stats_);
        }
    }
    {
        const GpuPhase phase(*this, VulkanGpuPhase::SsaoOcclusion);
        if (enabled) {
            occlusion.beginDrawing(commandBuffer_, stats_);
            drawFullscreen({
                .pipeline = RenderPipeline::Ssao,
                .target = occlusion.view(),
                .area = wholeArea(occlusion.extent()),
                .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                .clearColor = { { 1.0f, 1.0f, 1.0f, 1.0f } },
            }, constants);
            occlusion.publish(commandBuffer_, stats_);
        }
    }
    const GpuPhase phase(*this, VulkanGpuPhase::SsaoComposite);
    if (enabled) {
        drawFullscreen({
            .pipeline = RenderPipeline::SsaoComposite,
            .target = swapchain_.resolvedColorView(),
            .area = wholeArea(swapchain_.renderExtent()),
        }, constants);
    }
}

void SceneRecordingSession::recordWorldTransition()
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record transition");
    const Label label(*this, "Puzzle transition", { 1.0f, 0.4f, 0.2f, 1.0f });
    const float amount = inputs_.game.frameData.worldTransitionAmount;
    if (amount <= 0.0f) {
        return;
    }
    // Sample a copy: Vulkan does not permit the transition shader to read and
    // overwrite the scene in the same draw.
    swapchain_.copyResolvedSceneColor(commandBuffer_, stats_, std::nullopt, previewView_);
    drawFullscreen({
        .pipeline = RenderPipeline::WorldTransition,
        .target = swapchain_.resolvedColorView(),
        .area = wholeArea(swapchain_.renderExtent()),
    }, { .vertices = {}, .passData = {}, .color = { std::min(amount, 1.0f), 0.0f, 0.0f, 0.0f } });
}

// Bloom samples the completed scene target itself, which beginOutput has
// already made readable. Leaving the snapshots alone keeps the main view
// intact for the preview's UI feather.
void SceneRecordingSession::recordBloom()
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record bloom");
    const Label label(*this, "Bloom", { 1.0f, 0.65f, 0.15f, 1.0f });
    const RenderFrameData::OutputTransform& output = inputs_.game.frameData.outputTransform;
    if (!output.bloomEnabled) {
        // The tonemap has the target bound, and multiplies it by nothing.
        postTargets_.bloom.publish(commandBuffer_, stats_);
        return;
    }
    const auto draw = [&](RenderPipeline pipeline, VulkanColorTarget& target, Vec4 options,
                          VkAttachmentLoadOp loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE) {
        const Vec2 size = toVec2(target.extent());
        target.beginDrawing(commandBuffer_, stats_);
        drawFullscreen({
            .pipeline = pipeline,
            .target = target.view(),
            .area = wholeArea(target.extent()),
            .loadOp = loadOp,
        }, {
            .vertices = {},
            .passData = {},
            .color = options,
            .normalAndAmbientRed = { size.x, size.y, 0.0f, 0.0f },
        });
        target.publish(commandBuffer_, stats_);
    };
    const Vec4 bright { config::bloomThreshold, config::bloomSoftKnee, 0.0f, 0.0f };
    draw(RenderPipeline::BloomExtract, postTargets_.bloomExtract, bright);
    draw(RenderPipeline::BloomBlur, postTargets_.bloom, bright);

    // The bloom target now holds the core. The skirt is that core spread much
    // wider: across into the extract target, which is free again, then down
    // and over the core it came from.
    const BloomMix mix = bloomMixFor(output);
    if (mix.drawsWide()) {
        draw(RenderPipeline::BloomWideHorizontal, postTargets_.bloomExtract,
            { config::bloomWideSpread, 0.0f, 0.0f, 0.0f });
        draw(RenderPipeline::BloomWideVertical, postTargets_.bloom,
            { config::bloomWideSpread, mix.wideShare, mix.coreShare, 0.0f },
            VK_ATTACHMENT_LOAD_OP_LOAD);
    }
}

// Maps the scene's light to the display, for the whole of the image.
void SceneRecordingSession::recordTonemap()
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record tonemap");
    const Label label(*this, "Tonemap", { 0.6f, 0.5f, 1.0f, 1.0f });
    const RenderFrameData::OutputTransform& output = inputs_.game.frameData.outputTransform;
    const Vec2 size = toVec2(swapchain_.displayExtent());
    drawFullscreen({
        .pipeline = RenderPipeline::Tonemap,
        .target = swapchain_.displayColorView(),
        .area = wholeArea(swapchain_.displayExtent()),
    }, {
        .vertices = {},
        .passData = { Vec4 { size.x, size.y, 0.0f, 0.0f } },
        .color = {
            // The fragment shader converts EV to a multiplier with exp2.
            // Keeping the persisted value in photographic stops makes the
            // setting symmetric and gives zero an exact no-exposure-change
            // meaning.
            normalizedExposureEv(output.exposureEv),
            static_cast<float>(output.curve),
            output.bloomEnabled ? bloomMixFor(output).total : 0.0f,
            0.0f,
        },
    });
}

} // namespace sokoban
