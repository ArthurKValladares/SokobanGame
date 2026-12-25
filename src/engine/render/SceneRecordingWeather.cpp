#include "engine/render/SceneRecordingSession.hpp"

#include "engine/Profiler.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/VulkanWeatherResources.hpp"
#include "engine/render/WeatherLook.hpp"

#include <cstddef>

namespace sokoban {
namespace {

// What weather_particle.vert.glsl and its fragment shader are pushed.
struct ParticleConstants {
    Vec4 kindAndShadow;
    Vec4 shape;
    Vec4 motion;
    Vec4 range;
    Vec4 colorA;
    Vec4 colorB;
};
static_assert(sizeof(ParticleConstants) == 96);
static_assert(sizeof(ParticleConstants) <= sizeof(GpuDrawInstance));

[[nodiscard]] ParticleConstants particleConstants(const WeatherParticleDraw& draw)
{
    const WeatherParticles& look = *draw.look;
    const WeatherParticles& motion = *draw.motion;
    return {
        .kindAndShadow = { static_cast<float>(look.kind), draw.shadow ? 1.0f : 0.0f,
            draw.seed, look.shadow },
        .shape = { look.size, look.length, look.alpha, look.glow },
        .motion = { motion.fall, motion.drift, motion.sway, motion.rest },
        .range = { motion.top, motion.bottom, 0.0f, 0.0f },
        .colorA = toVec4(look.colorA, 0.0f),
        .colorB = toVec4(look.colorB, 0.0f),
    };
}

} // namespace

// The weather over the finished scene. The board is drawn from above first,
// for what falls to land on. The air is marched small, evened out and laid
// over the graded scene together with the particles.
void SceneRecordingSession::recordWeather()
{
    if (!weatherDrawn(inputs_.game.frameData)) {
        return;
    }
    SOKOBAN_PROFILE_SCOPE("Renderer.Record weather");
    const Label label(*this, "Weather", { 0.55f, 0.75f, 0.95f, 1.0f });
    recordWeatherGround();
    const auto draw = [&](RenderPipeline pipeline, VulkanColorTarget& target) {
        target.beginDrawing(commandBuffer_, stats_);
        drawFullscreen({
            .pipeline = pipeline,
            .target = target.view(),
            .area = wholeArea(target.extent()),
        }, {});
        target.publish(commandBuffer_, stats_);
    };
    draw(RenderPipeline::WeatherAir, postTargets_.weatherAirMarch);
    draw(RenderPipeline::WeatherAirSoften, postTargets_.weatherAir);
    recordWeatherParticles();
    // The composite reads the scene and writes it back.
    swapchain_.copyResolvedSceneColor(commandBuffer_, stats_);
    drawFullscreen({
        .pipeline = RenderPipeline::WeatherCompose,
        .target = swapchain_.resolvedColorView(),
        .area = wholeArea(swapchain_.renderExtent()),
    }, {});
}

void SceneRecordingSession::recordWeatherGround()
{
    const SceneInput& scene = inputs_.game;
    const ShadowRenderLayout layout =
        weatherGroundLayout(scene.frameData, recorder_.weatherGround_);
    weather_.beginGroundDepth(commandBuffer_, stats_);
    drawShadowCasters(scene, layout, VulkanWeatherResources::groundMapSize);
    weather_.endGroundDepth(commandBuffer_, stats_);

    VulkanColorTarget& map = weather_.groundMap();
    map.beginDrawing(commandBuffer_, stats_);
    drawFullscreen({
        .pipeline = RenderPipeline::WeatherGround,
        .target = map.view(),
        .area = wholeArea(map.extent()),
    }, {});
    map.publish(commandBuffer_, stats_);
    // Particles look up what is under them, and whether the sun reaches them,
    // as their vertices are placed. Everything else reads these maps in
    // fragments, which is all their own barriers wait for.
    const VkMemoryBarrier2 toVertices {
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
        .dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
    };
    const VkDependencyInfo dependency {
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .memoryBarrierCount = 1,
        .pMemoryBarriers = &toVertices,
    };
    vkCmdPipelineBarrier2(commandBuffer_, &dependency);
}

void SceneRecordingSession::recordWeatherParticles()
{
    WeatherParticleDraws storage;
    const auto draws = weatherParticleDraws(
        inputs_.game.frameData, recorder_.weatherGround_, storage);
    VulkanColorTarget& target = postTargets_.weatherParticles;
    const VkRect2D area = wholeArea(target.extent());
    target.beginDrawing(commandBuffer_, stats_);
    const VkRenderingAttachmentInfo color {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = target.view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    const VkRenderingInfo rendering {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = area,
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    vkCmdBeginRendering(commandBuffer_, &rendering);
    ++stats_.renderPasses;
    if (!draws.empty()) {
        bindPipeline(RenderPipeline::WeatherParticles);
        const VkViewport viewport = viewportOver(area);
        vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer_, 0, 1, &area);
    }
    for (const WeatherParticleDraw& draw : draws) {
        if (draw.instances == 0) {
            continue;
        }
        const ParticleConstants constants = particleConstants(draw);
        pushConstants(&constants, sizeof(constants));
        vkCmdDraw(commandBuffer_, draw.vertices, draw.instances, 0, 0);
        ++stats_.drawCalls;
        countGeometry(draw.vertices, draw.instances);
    }
    vkCmdEndRendering(commandBuffer_);
    target.publish(commandBuffer_, stats_);
}

} // namespace sokoban
