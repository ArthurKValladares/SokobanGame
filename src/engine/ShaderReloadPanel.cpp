#include "engine/ShaderReloadPanel.hpp"

#include "engine/DebugUiColors.hpp"
#include "engine/Log.hpp"
#include "engine/render/ShaderCatalog.hpp"
#include "engine/render/VulkanRenderer.hpp"

#include "ShaderToolchain.hpp"

#include <SDL3/SDL_timer.h>
#include <imgui.h>

#include <algorithm>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace sokoban {

void ShaderReloadPanel::enable(const std::filesystem::path& runtimeAssetRoot)
{
    std::error_code error;
    if (!std::filesystem::is_regular_file(shaderToolchain::glslc, error)) {
        status_ = std::string("Unavailable: glslc not found at ") + shaderToolchain::glslc;
        log::warning(log::Category::Rendering) << "Shader hot reload is off. " << status_;
        return;
    }
    reload_ = std::make_unique<ShaderHotReload>(ShaderHotReload::Config {
        .sourceDirectory = shaderToolchain::sourceDirectory,
        .includeDirectory = shaderToolchain::includeDirectory,
        .runtimeAssetRoot = runtimeAssetRoot,
        .moduleNames = { shaderCatalog::sources.begin(), shaderCatalog::sources.end() },
        .compiler = glslcCompiler(shaderToolchain::glslc,
            { shaderToolchain::flags.begin(), shaderToolchain::flags.end() },
            shaderToolchain::includeDirectory),
    });
    status_ = std::string("Watching ") + shaderToolchain::sourceDirectory;
}

void ShaderReloadPanel::service(VulkanRenderer& renderer)
{
    if (!reload_) return;
    // Sampling the sources and a handful of includes is cheap, but there is
    // no reason to stat them every frame.
    constexpr std::uint64_t pollInterval = 250;
    const std::uint64_t now = SDL_GetTicks();
    if (!watching_ || (now - lastPollTicks_ < pollInterval && !reload_->compiling())) return;
    lastPollTicks_ = now;
    reload_->poll();
    if (auto result = reload_->takeResult()) {
        report(std::move(*result), renderer);
    } else if (reload_->compiling()) {
        status_ = "Compiling...";
    }
}

void ShaderReloadPanel::report(ShaderHotReload::Result result, VulkanRenderer& renderer)
{
    std::string names;
    for (const std::string& module : result.modules) {
        if (!names.empty()) names += ", ";
        names += module;
    }
    diagnostics_ = std::move(result.diagnostics);
    compileFailed_ = !result.published;
    if (compileFailed_) {
        status_ = "Compile failed; still running the last good shaders";
        log::error(log::Category::Rendering)
            << "Shader hot reload: compile failed for " << names << "\n" << diagnostics_;
        return;
    }
    renderer.requestShaderReload();
    status_ = "Reloaded " + names;
    log::info(log::Category::Rendering) << "Shader hot reload: recompiled " << names;
    if (!diagnostics_.empty()) {
        log::warning(log::Category::Rendering) << "glslc reported:\n" << diagnostics_;
    }
}

void ShaderReloadPanel::recompileAll()
{
    reload_->requestFullRecompile();
    lastPollTicks_ = 0;
}

void ShaderReloadPanel::draw(const VulkanRenderer& renderer)
{
    ImGui::TextWrapped("%s", status_.c_str());
    if (!renderer.shaderReloadError().empty()) {
        ImGui::TextColored(debugUiColors::error(), "Pipelines were not rebuilt: %s",
            renderer.shaderReloadError().c_str());
    }
    if (!reload_) return;
    ImGui::Checkbox("Recompile shaders when they are saved", &watching_);
    if (ImGui::Button("Recompile All (F6)")) recompileAll();
    ImGui::SameLine();
    ImGui::TextDisabled("%zu modules; applied revision %llu", reload_->modules().size(),
        static_cast<unsigned long long>(renderer.appliedShaderRevision()));
    if (diagnostics_.empty()) return;
    ImGui::SeparatorText(compileFailed_ ? "Compiler errors" : "Compiler warnings");
    ImGui::InputTextMultiline("##ShaderDiagnostics", diagnostics_.data(), diagnostics_.size() + 1,
        ImVec2(-1.0f, ImGui::GetTextLineHeight() * 14.0f), ImGuiInputTextFlags_ReadOnly);
}

void ShaderReloadPanel::drawOverlay(const VulkanRenderer& renderer)
{
    if (!reload_) return;
    if (ImGui::IsKeyPressed(ImGuiKey_F6, false)) recompileAll();
    if (!compileFailed_ && renderer.shaderReloadError().empty()) return;
    // A failed compile is easy to miss while looking at the game, which
    // keeps drawing the previous shaders. Say so where the game is.
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(
        ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 12.0f, viewport->WorkPos.y + 12.0f),
        ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.85f);
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoDocking;
    if (ImGui::Begin("##ShaderCompileFailed", nullptr, flags)) {
        ImGui::TextColored(debugUiColors::error(), "%s",
            compileFailed_ ? "Shader compile failed" : "Shader pipelines failed to rebuild");
        // The first few lines carry the file, line, and message.
        const std::string_view detail = compileFailed_ ? diagnostics_ : renderer.shaderReloadError();
        std::size_t end = 0;
        for (int line = 0; line < 4 && end < detail.size(); ++line) {
            end = std::min(detail.find('\n', end), detail.size() - 1) + 1;
        }
        ImGui::TextUnformatted(detail.data(), detail.data() + end);
        ImGui::TextDisabled("Still drawing the last good shaders. "
                            "Details in the Shaders tab.");
    }
    ImGui::End();
}

} // namespace sokoban
