#pragma once

#include "engine/render/LightingConfig.hpp"

#include <cstdint>
#include <optional>

namespace sokoban {

enum class AntiAliasingMode : uint8_t {
    None,
    Msaa2x,
    Msaa4x,
    Msaa8x,
};

[[nodiscard]] constexpr AntiAliasingMode antiAliasingModeForSamples(int samples)
{
    switch (samples) {
    case 1: return AntiAliasingMode::None;
    case 2: return AntiAliasingMode::Msaa2x;
    case 4: return AntiAliasingMode::Msaa4x;
    default: return AntiAliasingMode::Msaa8x;
    }
}

struct RendererSettingsSnapshot {
    // Matches config::antiAliasingSamples. See UserSettingsConfig.hpp for why
    // the shipping default is 4x rather than 8x.
    AntiAliasingMode antiAliasing = AntiAliasingMode::Msaa4x;
    int renderScalePercent = 100;
    config::ShadowMapSizes shadowMaps {};
    bool wireframe = false;
    // Bumped when shader modules on disk have been replaced, so pipelines
    // are rebuilt from them without changing any other resource.
    uint64_t shaderRevision = 0;

    bool operator==(const RendererSettingsSnapshot&) const = default;
};

struct RendererReconfigurationPlan {
    RendererSettingsSnapshot settings;
    bool rebuildRenderResources = false;
    bool rebuildPipelines = false;
    bool recreateSwapchain = false;
};

// Coalesces any number of UI/settings writes into one frame-boundary plan.
// Requested values are visible immediately; active values advance only after
// Vulkan replacement resources have been created successfully.
class RendererReconfigurationQueue {
public:
    explicit RendererReconfigurationQueue(
        RendererSettingsSnapshot initial);

    void requestAntiAliasing(AntiAliasingMode mode);
    void requestRenderScalePercent(int percent);
    void requestShadowMaps(config::ShadowMapSizes sizes);
    void requestWireframe(bool enabled);
    void requestShaderReload();

    [[nodiscard]] const RendererSettingsSnapshot& active() const;
    [[nodiscard]] const RendererSettingsSnapshot& requested() const;
    [[nodiscard]] std::optional<RendererReconfigurationPlan> plan(
        bool recreateSwapchain) const;
    void commit(const RendererReconfigurationPlan& plan);

private:
    RendererSettingsSnapshot active_;
    RendererSettingsSnapshot requested_;
};

} // namespace sokoban
