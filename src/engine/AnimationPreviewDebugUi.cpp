#include "engine/AnimationPreviewDebugUi.hpp"

#include "engine/AnimationPreviewScene.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/DebugUiColors.hpp"
#include "engine/DebugUiWidgets.hpp"
#include "engine/PresentationSettings.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <system_error>
#include <utility>

namespace sokoban {
namespace {

using debugUi::Label;

void clearPreview(VulkanRenderer& renderer)
{
    renderer.setAnimationPreview(cubeModel, nullptr, 0.0f);
}

void drawError(const std::string& error)
{
    if (!error.empty()) ImGui::TextColored(debugUiColors::error(), "%s", error.c_str());
}

} // namespace

void AnimationPreviewDebugUi::Player::advance(float dt)
{
    if (!playing || !clip) return;
    time += dt * speed;
    const float duration = clip->durationSeconds;
    if (duration <= 0.0001f || time < duration) return;
    if (loop) {
        time = std::fmod(time, duration);
    } else {
        time = duration;
        playing = false;
    }
}

void AnimationPreviewDebugUi::Player::seek(float seconds)
{
    time = std::clamp(seconds, 0.0f, clip->durationSeconds);
    playing = false;
}

void AnimationPreviewDebugUi::initialize(std::filesystem::path assetRoot)
{
    assetRoot_ = std::move(assetRoot);
}

const AnimationPreviewDebugUi::Player* AnimationPreviewDebugUi::shown() const
{
    const Player& player = browser_.active ? browser_ : catalog_;
    return player.active && player.clip && !player.model.isCube() ? &player : nullptr;
}

void AnimationPreviewDebugUi::show(Player& player)
{
    browser_.active = &player == &browser_;
    catalog_.active = &player == &catalog_;
}

void AnimationPreviewDebugUi::update(float dt, VulkanRenderer& renderer)
{
    if (shown() == nullptr) {
        clearPreview(renderer);
        return;
    }
    Player& player = browser_.active ? browser_ : catalog_;
    player.advance(dt);
    renderer.setAnimationPreview(player.model, &*player.clip, player.time);
}

std::optional<RenderFrameData> AnimationPreviewDebugUi::previewFrame(
    const AssetManifest& manifest,
    const PresentationSettings& settings,
    FrameArena* arena) const
{
    const Player* player = shown();
    if (player == nullptr) return std::nullopt;
    return animationPreviewScene::build(player->model, manifest, settings, arena);
}

void AnimationPreviewDebugUi::drawModelChoice(VulkanRenderer& renderer, const AssetManifest& manifest)
{
    const auto& models = manifest.models();
    std::optional<std::size_t> selected;
    if (!browser_.model.isCube()) selected = browser_.model.index();
    const auto clicked = debugUi::combo("Model", selected ? models[*selected].name.c_str() : "Select model...",
        models.size(), selected, [&](std::size_t index) {
            return models[index].geometry == ModelGeometry::Skinned ? models[index].name.c_str() : nullptr;
        });
    if (!clicked || clicked == selected) return;
    clearPreview(renderer);
    browser_.model = RenderModel { static_cast<uint32_t>(*clicked + 1) };
    browser_.active = browser_.clip.has_value();
    catalog_.active = false;
}

void AnimationPreviewDebugUi::drawFileChoice(VulkanRenderer& renderer)
{
    const auto clicked = debugUi::combo("File", file_ ? files_[*file_].c_str() : "Select file...",
        files_.size(), file_, [&](std::size_t index) { return files_[index].c_str(); });
    if (!clicked || clicked == file_) return;
    clearPreview(renderer);
    file_ = clicked;
    clipNames_ = listGltfAnimationNames(assetRoot_ / files_[*clicked]);
    clip_.reset();
    browser_.clip.reset();
    browser_.active = false;
    error_.clear();
}

void AnimationPreviewDebugUi::drawClipChoice(VulkanRenderer& renderer)
{
    const auto clicked = debugUi::combo("Animation", clip_ ? clipNames_[*clip_].c_str() : "Select animation...",
        clipNames_.size(), clip_, [&](std::size_t index) { return clipNames_[index].c_str(); });
    if (!clicked || clicked == clip_) return;
    clip_ = clicked;
    error_.clear();
    try {
        browser_.clip = loadGltfAnimationClip(assetRoot_ / files_[*file_], static_cast<uint32_t>(*clicked));
        browser_.time = 0.0f;
        browser_.playing = true;
        browser_.active = !browser_.model.isCube();
        catalog_.active = false;
    } catch (const std::exception& exception) {
        clearPreview(renderer);
        browser_.clip.reset();
        browser_.active = false;
        error_ = exception.what();
    }
}

// What both players have above their timeline. The caller ends the disabled
// part this leaves open.
void AnimationPreviewDebugUi::drawTransport(Player& player, const char* sceneLabel)
{
    constexpr float frame = 1.0f / 60.0f;
    const float duration = player.clip->durationSeconds;
    ImGui::Text("Duration %.2fs, %zu channels", duration, player.clip->channels.size());
    if (ImGui::Checkbox(sceneLabel, &player.active) && player.active) show(player);
    ImGui::BeginDisabled(player.model.isCube());
    const auto seekButton = [&](const char* label, float seconds) {
        if (ImGui::Button(label)) {
            player.seek(seconds);
            show(player);
        }
        ImGui::SameLine();
    };
    seekButton("|<", 0.0f);
    seekButton("< Frame", player.time - frame);
    if (ImGui::Button(player.playing ? "Pause" : "Play")) {
        player.playing = !player.playing;
        show(player);
    }
    ImGui::SameLine();
    seekButton("Frame >", player.time + frame);
    seekButton(">|", duration);
    ImGui::Checkbox("Loop", &player.loop);
    ImGui::SliderFloat("Speed", &player.speed, 0.1f, 3.0f, "%.2fx");
}

void AnimationPreviewDebugUi::draw(
    VulkanRenderer& renderer,
    const AssetManifest& manifest)
{
    if (!scanned_) rescan(renderer);

    drawModelChoice(renderer, manifest);
    if (ImGui::Button("Rescan Assets")) rescan(renderer);
    ImGui::SameLine();
    ImGui::TextDisabled("%zu glTF files", files_.size());
    drawFileChoice(renderer);
    if (!file_) {
        ImGui::TextDisabled("Pick a glTF/GLB file to browse its animations.");
        return;
    }
    if (clipNames_.empty()) {
        ImGui::TextDisabled("No animations in this file.");
        return;
    }
    drawClipChoice(renderer);
    drawError(error_);
    if (!browser_.clip) return;

    drawTransport(browser_, "Show Preview Scene");
    const float duration = std::max(browser_.clip->durationSeconds, 0.0001f);
    if (ImGui::SliderFloat("Timeline", &browser_.time, 0.0f, duration, "%.3fs")) {
        browser_.playing = false;
        show(browser_);
    }
    ImGui::EndDisabled();
}

void AnimationPreviewDebugUi::drawCatalogPreview(
    std::span<const AnimationCatalog::TimelineEvent> markers)
{
    drawError(catalogError_);
    if (!catalog_.clip) {
        ImGui::TextDisabled("Preview this use to author events against its source clip.");
        return;
    }
    ImGui::PushID("CatalogEventPreview");
    drawTransport(catalog_, "Show Event Preview");
    const float duration = std::max(catalog_.clip->durationSeconds, 0.0001f);
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderFloat("##EventTimeline", &catalog_.time, 0.0f, duration, "")) {
        catalog_.playing = false;
        show(catalog_);
    }

    // The events there are, over the slider, and the time in the middle of it.
    const ImVec2 low = ImGui::GetItemRectMin();
    const ImVec2 high = ImGui::GetItemRectMax();
    ImDrawList& list = *ImGui::GetWindowDrawList();
    for (const AnimationCatalog::TimelineEvent& marker : markers) {
        const float x = low.x + (high.x - low.x) * marker.normalizedTime;
        list.AddLine({ x, low.y }, { x, high.y }, ImGui::GetColorU32(debugUiColors::warning()), 2.0f);
    }
    const Label time("%.3fs / %.1f%%", catalog_.time, catalogNormalizedTime() * 100.0f);
    const ImVec2 size = ImGui::CalcTextSize(time);
    list.AddText({ low.x + (high.x - low.x - size.x) * 0.5f, low.y + (high.y - low.y - size.y) * 0.5f },
        ImGui::GetColorU32(ImGuiCol_Text), time);
    ImGui::EndDisabled();
    ImGui::PopID();
}

bool AnimationPreviewDebugUi::previewCatalogAnimation(
    RenderModel model,
    RenderAnimation animation,
    const AssetManifest& manifest,
    VulkanRenderer& renderer)
{
    if (model.isCube() || animation.isNone() ||
        manifest.model(model).geometry != ModelGeometry::Skinned) {
        return false;
    }
    const AssetManifest::Animation& definition = manifest.animation(animation);
    const std::filesystem::path path = (assetRoot_ / definition.path).lexically_normal();
    std::error_code errorCode;
    if (!std::filesystem::is_regular_file(path, errorCode) || errorCode) {
        catalogError_ = "Animation source file is unavailable.";
        return false;
    }
    try {
        catalog_ = {
            .clip = loadGltfAnimationClip(path, animationIndexFromManifestClip(definition.clip)),
            .model = model,
            .playing = false,
            .loop = false,
        };
        show(catalog_);
        catalogError_.clear();
        return true;
    } catch (const std::exception& exception) {
        clearPreview(renderer);
        catalog_ = {};
        catalogError_ = exception.what();
        return false;
    }
}

void AnimationPreviewDebugUi::clearCatalogPreview(VulkanRenderer& renderer)
{
    catalog_ = {};
    catalogError_.clear();
    if (!browser_.active) clearPreview(renderer);
}

void AnimationPreviewDebugUi::setCatalogNormalizedTime(float normalizedTime)
{
    if (!catalog_.clip) return;
    catalog_.seek(catalog_.clip->durationSeconds * std::clamp(normalizedTime, 0.0f, 1.0f));
    if (catalog_.model.isCube()) {
        catalog_.active = false;
    } else {
        show(catalog_);
    }
}

float AnimationPreviewDebugUi::catalogNormalizedTime() const
{
    const float duration = catalogDurationSeconds();
    return duration > 0.0f ? std::clamp(catalog_.time / duration, 0.0f, 1.0f) : 0.0f;
}

float AnimationPreviewDebugUi::catalogDurationSeconds() const
{
    return catalog_.clip ? catalog_.clip->durationSeconds : 0.0f;
}

void AnimationPreviewDebugUi::rescan(VulkanRenderer& renderer)
{
    clearPreview(renderer);
    files_.clear();
    file_.reset();
    clipNames_.clear();
    clip_.reset();
    error_.clear();
    browser_ = {};
    scanned_ = true;

    std::error_code errorCode;
    std::filesystem::recursive_directory_iterator it(assetRoot_, errorCode);
    const std::filesystem::recursive_directory_iterator end;
    for (; !errorCode && it != end; it.increment(errorCode)) {
        if (!it->is_regular_file(errorCode)) continue;
        const std::filesystem::path extension = it->path().extension();
        if (extension == ".glb" || extension == ".gltf") {
            files_.push_back(it->path().lexically_relative(assetRoot_).generic_string());
        }
    }
    std::ranges::sort(files_);
}

} // namespace sokoban
