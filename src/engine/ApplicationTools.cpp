#include "engine/ApplicationTools.hpp"

#include "engine/ContentPipeline.hpp"
#include "engine/DecorationAssetRegistry.hpp"
#include "engine/Log.hpp"
#include "engine/TileThumbnailBake.hpp"
#include "engine/TileThumbnailPaths.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/PngWriter.hpp"
#include "engine/render/RenderAssetRequirements.hpp"
#include "engine/ui/Ui.hpp"

#include <SDL3/SDL_events.h>
#include <imgui.h>

#include <exception>
#include <utility>

namespace sokoban {

ApplicationTools::ApplicationTools(AssetManifest& manifest, VulkanRenderer& renderer,
    std::filesystem::path sourceAssetRoot, std::filesystem::path runtimeAssetRoot)
    : manifest_(manifest)
    , renderer_(renderer)
    , sourceAssetRoot_(std::move(sourceAssetRoot))
    , runtimeAssetRoot_(std::move(runtimeAssetRoot))
{
}

void ApplicationTools::initialize(
    const std::filesystem::path& sourceCampaignRoot, PuzzleId currentPuzzle, AnimationCatalog& animations)
{
    const auto runtimeCampaign = runtimeAssetRoot_ / "campaign";
    const auto sourceManifest = sourceAssetRoot_ / "manifest.json";
    const auto runtimeManifest = runtimeAssetRoot_ / "manifest.json";
    puzzleEditor.initialize(sourceCampaignRoot, runtimeCampaign, currentPuzzle, sourceManifest, runtimeManifest);
    overworldMapEditor.initialize(sourceCampaignRoot, runtimeCampaign);
    puzzleEditorDebugUi.initialize(puzzleEditor);
    animationPreviewDebugUi.initialize(sourceAssetRoot_);
    if (animationCatalogEditor.initialize(sourceAssetRoot_ / "animation_catalog.json",
            runtimeAssetRoot_ / "animation_catalog.json", manifest_)) {
        animations = animationCatalogEditor.catalog();
    }
    assetManifestEditor.initialize(sourceManifest, runtimeManifest);
    shaderReload.enable(runtimeAssetRoot_);
}

const DecorationMeshCatalog& ApplicationTools::decorationMeshes()
{
    if (!decorationMeshesScanned_) refreshDecorationMeshes();
    return decorationMeshCatalog_;
}

void ApplicationTools::refreshDecorationMeshes()
{
    // Marked first: a failed scan reports through status() and is retried by
    // the palette's Refresh button, not by every frame that draws it.
    decorationMeshesScanned_ = true;
    (void)decorationMeshCatalog_.refresh(sourceAssetRoot_, manifest_);
}

std::optional<std::string> ApplicationTools::registerDecorationMesh(const std::filesystem::path& relativePath)
{
    DecorationAssetRegistry::Result result = DecorationAssetRegistry::registerMesh({
        .sourceAssetRoot = sourceAssetRoot_,
        .runtimeAssetRoot = runtimeAssetRoot_,
        .relativeMeshPath = relativePath,
        .runtimeManifest = manifest_,
        .manifestEditor = assetManifestEditor,
    });
    if (!result.succeeded) {
        log::error(log::Category::Assets) << result.status;
        return std::nullopt;
    }
    renderer_.syncManifestTextures();
    renderer_.syncManifestModels();
    refreshDecorationMeshes();
    log::info(log::Category::Assets) << result.status;
    return std::move(result.modelName);
}

bool ApplicationTools::matchingOverworldEditorRoot() const
{
    // Both are kept absolute and normalized.
    return overworldMapEditor.projectCampaignRoot() == puzzleEditor.browserRoot();
}

void ApplicationTools::drawSessionMenu()
{
    ImGui::MenuItem("Restore editor tool and layer with --edit", nullptr, &resumeOnLaunch);
    ImGui::TextDisabled("Applies when launching the last editor document with --edit.");
}

void ApplicationTools::drawDetachedCameraMenu(
    SDL_Window* window, const VulkanRenderer::PreparedFrame* shownFrame)
{
    const bool canEnable = shownFrame && shownFrame->cameraValid;
    if (ImGui::MenuItem("Detached FPS Camera", nullptr, detachedCamera.active(),
            detachedCamera.active() || canEnable)) {
        if (detachedCamera.active()) {
            detachedCamera.attach(window);
        } else if (canEnable) {
            detachedCamera.detach(shownFrame->cameraPosition, shownFrame->cameraForward,
                shownFrame->cameraVerticalFovDegrees, shownFrame->cameraRight);
        }
    }
    if (!detachedCamera.active()) {
        if (!canEnable) ImGui::TextDisabled("A rendered 3D scene is required.");
        return;
    }

    ImGui::Separator();
    ImGui::TextDisabled("%s", detachedCamera.capturingMouse()
        ? "Mouse captured - Escape releases it"
        : "Click the game viewport to capture the mouse");
    ImGui::TextDisabled("WASD move, Space/E up, Ctrl/Q down, Shift boosts");
    const auto drag = [](const char* label, float& value, float speed, float low, float high, const char* format) {
        ImGui::SetNextItemWidth(180.0f);
        ImGui::DragFloat(label, &value, speed, low, high, format, ImGuiSliderFlags_AlwaysClamp);
    };
    auto& settings = detachedCamera.settings();
    drag("Move Speed", settings.moveSpeed, 0.1f, 0.1f, 100.0f, "%.1f units/s");
    drag("Fast Multiplier", settings.fastMultiplier, 0.1f, 1.0f, 20.0f, "%.1fx");
    drag("Look Sensitivity", settings.mouseSensitivityDegrees, 0.01f, 0.01f, 2.0f, "%.2f deg/px");
    ImGui::SetNextItemWidth(180.0f);
    ImGui::SliderFloat("Vertical FOV", &settings.verticalFovDegrees, 5.0f, 120.0f, "%.0f deg",
        ImGuiSliderFlags_AlwaysClamp);
    ImGui::DragFloat3("Position", &detachedCamera.position().x, 0.05f, 0.0f, 0.0f, "%.2f");
    if (ImGui::MenuItem("Reset Pose")) detachedCamera.resetPose();
}

void ApplicationTools::drawDraftExitConfirmation()
{
    constexpr const char* popupName = "Stop Testing Draft?";
    if (draftExitConfirmationOpen) ImGui::OpenPopup(popupName);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetWorkCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(popupName, &draftExitConfirmationOpen, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted("Stop testing this draft and return to the editor?");
    ImGui::Separator();
    // Also closes when F5 already stopped the draft underneath.
    bool close = !puzzleEditor.playingDraft();
    if (ImGui::Button("Stop Testing", ImVec2(120.0f, 0.0f)) && !close) {
        stopDraftPlayback();
        close = true;
    }
    ImGui::SameLine();
    close |= ImGui::Button("Cancel", ImVec2(90.0f, 0.0f));
    if (close) {
        draftExitConfirmationOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void ApplicationTools::stopDraftPlayback()
{
    puzzleEditor.setEditingDocument(true);
    hoverCell.reset();
    pickedCell.reset();
    draftExitConfirmationOpen = false;
}

void ApplicationTools::drawManifestReloadStatus() const
{
    if (manifestReloadStatus.empty()) return;
    ImGui::Separator();
    ImGui::TextWrapped("%s", manifestReloadStatus.c_str());
}

bool ApplicationTools::bakeTileThumbnails(UiContext& ui, const PresentationSettings& settings,
    const AnimationCatalog& animations, Vec2 viewportSize)
{
    namespace bake = tileThumbnails;
    bool allSucceeded = true;
    int baked = 0;
    for (const TileTypeDefinition& definition : tileTypeDefinitions()) {
        if (!bake::shouldBake(definition.type)) continue;
        try {
            const RenderFrameData frame =
                bake::buildBakeFrame(definition.type, manifest_, settings, &animations);
            // Load one picture at a time so the entire palette does not fill
            // the shared upload ring before rendering can consume it.
            renderer_.waitForAssets(renderAssetRequirementsForFrame(frame));
            for (int warmup = 0; warmup < 2; ++warmup) {
                SDL_PumpEvents();
                ui.beginFrame(viewportSize, {}, false, false);
                renderer_.beginDebugUiFrame();
                renderer_.drawFrame(renderer_.prepareFrame(frame), ui.drawData());
            }
            const VkExtent2D extent = renderer_.renderedFrameExtent();
            const bake::CropRect crop = bake::cropFor(frame, extent.width, extent.height);
            const ImageData captured = renderer_.captureRenderedFrame(VkRect2D {
                .offset = { crop.x, crop.y },
                .extent = { crop.width, crop.height },
            });
            const auto* bytes = reinterpret_cast<const uint8_t*>(captured.rgba.data());
            const std::vector<uint8_t> pixels(bytes, bytes + captured.rgba.size());
            const std::string relative = bake::assetPathFor(definition.type);
            for (const auto& root : assetRoots()) {
                const std::filesystem::path file = root / relative;
                std::filesystem::create_directories(file.parent_path());
                writeRgbaPng(file, captured.width, captured.height, pixels);
            }
            ++baked;
            log::info(log::Category::Assets)
                << "Baked " << relative << " (" << captured.width << "x" << captured.height << ")";
        } catch (const std::exception& error) {
            allSucceeded = false;
            log::error(log::Category::Assets)
                << "Could not bake a thumbnail for " << tileTypeName(definition.type) << ": " << error.what();
        }
    }
    try {
        (void)refreshContentPackageIndex(runtimeAssetRoot_);
    } catch (const std::exception& error) {
        allSucceeded = false;
        log::error(log::Category::Assets)
            << "Tile thumbnails were written, but the runtime content index "
            << "could not be refreshed: " << error.what();
    }
    log::info(log::Category::Assets)
        << "Baked " << baked << " tile thumbnail(s) into "
        << (sourceAssetRoot_ / "custom/thumbnails").string();
    renderer_.waitIdle();
    return allSucceeded;
}

} // namespace sokoban
