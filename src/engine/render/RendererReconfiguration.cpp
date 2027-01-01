#include "engine/render/RendererReconfiguration.hpp"

#include "engine/render/RenderResolution.hpp"

#include <algorithm>

namespace sokoban {

RendererReconfigurationQueue::RendererReconfigurationQueue(
    RendererSettingsSnapshot initial)
    : active_(initial)
    , requested_(initial)
{
    active_.renderScalePercent =
        normalizedRenderScalePercent(active_.renderScalePercent);
    requested_ = active_;
}

void RendererReconfigurationQueue::requestAntiAliasing(
    AntiAliasingMode mode)
{
    requested_.antiAliasing = mode;
}

void RendererReconfigurationQueue::requestRenderScalePercent(int percent)
{
    requested_.renderScalePercent =
        normalizedRenderScalePercent(percent);
}

void RendererReconfigurationQueue::requestShadowMaps(config::ShadowMapSizes sizes)
{
    requested_.shadowMaps = sizes;
}

void RendererReconfigurationQueue::requestWireframe(bool enabled)
{
    requested_.wireframe = enabled;
}

void RendererReconfigurationQueue::requestShaderReload()
{
    requested_.shaderRevision = std::max(
        requested_.shaderRevision, active_.shaderRevision) + 1U;
}

const RendererSettingsSnapshot&
RendererReconfigurationQueue::active() const
{
    return active_;
}

const RendererSettingsSnapshot&
RendererReconfigurationQueue::requested() const
{
    return requested_;
}

std::optional<RendererReconfigurationPlan>
RendererReconfigurationQueue::plan(bool recreateSwapchain) const
{
    const bool rebuildRenderResources =
        recreateSwapchain ||
        requested_.antiAliasing != active_.antiAliasing ||
        requested_.renderScalePercent !=
            active_.renderScalePercent ||
        requested_.shadowMaps != active_.shadowMaps;
    const bool rebuildPipelines =
        rebuildRenderResources ||
        requested_.wireframe != active_.wireframe ||
        requested_.shaderRevision != active_.shaderRevision;
    if (!rebuildPipelines && !recreateSwapchain) {
        return std::nullopt;
    }
    return RendererReconfigurationPlan {
        .settings = requested_,
        .rebuildRenderResources = rebuildRenderResources,
        .rebuildPipelines = rebuildPipelines,
        .recreateSwapchain = recreateSwapchain,
    };
}

void RendererReconfigurationQueue::commit(
    const RendererReconfigurationPlan& plan)
{
    active_ = plan.settings;
}

} // namespace sokoban
