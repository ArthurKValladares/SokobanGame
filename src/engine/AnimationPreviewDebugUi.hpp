#pragma once

#include "engine/AnimationCatalog.hpp"
#include "engine/render/GltfMesh.hpp"
#include "engine/render/VulkanRenderer.hpp"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace sokoban {

class AssetManifest;
class PresentationSettings;

// Developer-tools animation browser state and ImGui adapter. Application only
// schedules update/draw calls; the browser owns scanning, selection, playback,
// and renderer preview delegation.
//
// There are two players: the browser's, for any clip of any file, and the
// catalog's, to place an event on the clip of an animation use. At most one of
// them has the preview scene.
class AnimationPreviewDebugUi {
public:
    void initialize(std::filesystem::path assetRoot);
    void update(float dt, VulkanRenderer& renderer);
    void draw(
        VulkanRenderer& renderer,
        const AssetManifest& manifest);
    void drawCatalogPreview(
        std::span<const AnimationCatalog::TimelineEvent> markers);
    bool previewCatalogAnimation(
        RenderModel model,
        RenderAnimation animation,
        const AssetManifest& manifest,
        VulkanRenderer& renderer);
    void clearCatalogPreview(VulkanRenderer& renderer);
    void setCatalogNormalizedTime(float normalizedTime);
    [[nodiscard]] float catalogNormalizedTime() const;
    [[nodiscard]] float catalogDurationSeconds() const;
    [[nodiscard]] std::optional<RenderFrameData> previewFrame(
        const AssetManifest& manifest,
        const PresentationSettings& settings,
        FrameArena* arena = nullptr) const;

private:
    struct Player {
        std::optional<GltfAnimationClip> clip;
        float time = 0.0f;
        float speed = 1.0f;
        RenderModel model = cubeModel;
        bool playing = true;
        bool loop = true;
        bool active = false;

        void advance(float dt);
        // Stops there.
        void seek(float seconds);
    };

    // The player whose clip is on screen, or null.
    [[nodiscard]] const Player* shown() const;
    // Gives a player the preview scene.
    void show(Player& player);
    void drawTransport(Player& player, const char* sceneLabel);
    void drawModelChoice(VulkanRenderer& renderer, const AssetManifest& manifest);
    void drawFileChoice(VulkanRenderer& renderer);
    void drawClipChoice(VulkanRenderer& renderer);
    void rescan(VulkanRenderer& renderer);

    std::filesystem::path assetRoot_;
    // Every glTF file in the asset root, relative to it.
    std::vector<std::string> files_;
    std::optional<std::size_t> file_;
    std::vector<std::string> clipNames_;
    std::optional<std::size_t> clip_;
    std::string error_;
    std::string catalogError_;
    Player browser_;
    Player catalog_;
    bool scanned_ = false;
};

} // namespace sokoban
