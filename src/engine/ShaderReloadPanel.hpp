#pragma once

#include "engine/ShaderHotReload.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace sokoban {

class VulkanRenderer;

// Shader hot reload in the developer tools: watches the source shaders this
// build compiled, recompiles edits with the build's glslc and flags, publishes
// them into the staged tree, and asks the renderer to rebuild its pipelines.
class ShaderReloadPanel {
public:
    void enable(const std::filesystem::path& runtimeAssetRoot);
    // Between frames: polls sources (a few times a second) and hands any
    // published modules to the renderer.
    void service(VulkanRenderer& renderer);
    void draw(const VulkanRenderer& renderer);
    // Every frame: the F6 recompile shortcut and a compile-error notice that
    // stays up until a compile succeeds.
    void drawOverlay(const VulkanRenderer& renderer);

private:
    void recompileAll();
    void report(ShaderHotReload::Result result, VulkanRenderer& renderer);

    std::unique_ptr<ShaderHotReload> reload_;
    std::string status_;
    std::string diagnostics_;
    std::uint64_t lastPollTicks_ = 0;
    bool compileFailed_ = false;
    bool watching_ = true;
};

} // namespace sokoban
