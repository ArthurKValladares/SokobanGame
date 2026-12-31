#pragma once

#include "engine/AnimationCatalogDebugUi.hpp"
#include "engine/AnimationCatalogEditor.hpp"
#include "engine/AnimationPreviewDebugUi.hpp"
#include "engine/ApplicationDebugUi.hpp"
#include "engine/AssetManifestDebugUi.hpp"
#include "engine/AssetManifestEditor.hpp"
#include "engine/DecorationGizmo.hpp"
#include "engine/DecorationMeshCatalog.hpp"
#include "engine/DemoListDebugUi.hpp"
#include "engine/DetachedCamera.hpp"
#include "engine/InputRouter.hpp"
#include "engine/LogDebugUi.hpp"
#include "engine/OverworldMapEditor.hpp"
#include "engine/ProfilerDebugUi.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/PuzzleEditorDebugUi.hpp"
#include "engine/ShaderReloadPanel.hpp"
#include "engine/SolutionRouteDebugUi.hpp"
#include "engine/SolutionStoreQueue.hpp"
#include "engine/SourceWatcher.hpp"
#include "engine/SplatPainter.hpp"
#include "engine/TuningDebugUi.hpp"
#include "engine/render/VulkanRenderer.hpp"

#include <SDL3/SDL_mouse.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sokoban {

struct OverworldSplatTilingPlan;
class UiContext;

// Owns the editor and debug-only state coordinated by Application. Keeping this
// bundle out of Application.hpp isolates runtime code from tool dependencies.
//
// ApplicationTools.cpp has what the tabs and menus need,
// ApplicationToolsGround.cpp the masks for ground painting, and
// ApplicationToolsBoard.cpp the pointer over the editor's board.
class ApplicationTools {
public:
    ApplicationTools(AssetManifest& manifest, VulkanRenderer& renderer,
        std::filesystem::path sourceAssetRoot, std::filesystem::path runtimeAssetRoot);

    void initialize(const std::filesystem::path& sourceCampaignRoot, PuzzleId currentPuzzle,
        AnimationCatalog& animations);

    // The mesh library lists every model file under the source asset tree,
    // which means walking all of it - tens of thousands of files. Nothing
    // reads that list until the decoration palette is drawn, so the first
    // walk happens there instead of at every launch.
    [[nodiscard]] const DecorationMeshCatalog& decorationMeshes();
    void refreshDecorationMeshes();
    [[nodiscard]] std::optional<std::string> registerDecorationMesh(
        const std::filesystem::path& relativePath);

    // Whether the editor's documents are those of the overworld map editor.
    [[nodiscard]] bool matchingOverworldEditorRoot() const;
    [[nodiscard]] const Puzzle::Definition* groundPaintingNeighborDefinition(
        OverworldScreenId screen) const;
    [[nodiscard]] bool openGroundPainting();
    [[nodiscard]] bool createGroundSplatMap();
    [[nodiscard]] bool createGroundBlendMask();
    [[nodiscard]] std::optional<std::string> prepareGroundBlendMask(std::string_view textureName);

    // Works on the open document with the pointer over the last frame.
    void updateEditorInteraction(const InputRouter::EditorInput& input,
        const VulkanRenderer::PreparedFrame* shownFrame, Vec2 windowSize, Vec2 pixelSize);
    // The puzzle editor's tool cursors: the eyedropper while the Pick Tile key
    // is held over the board and the link-color brush (tipped with the active
    // link color) while the Paint Link Color key is. updateEditorInteraction
    // decides which one the pointer wants; this shows it, or the ordinary
    // cursor whenever `editorActive` is false (menus, draft play, panels).
    // Called once a frame.
    void updateEditorCursor(bool editorActive);
    // Restores the system cursor and frees the tool cursors. Call while the
    // window still exists.
    void shutdownEditorCursors();

    void drawBrushPreview(const VulkanRenderer::PreparedFrame* shownFrame) const;
    void drawDecorationGizmo(const VulkanRenderer::PreparedFrame* shownFrame, Vec2 pointer,
        Vec2 windowSize, Vec2 pixelSize, bool pointerCaptured) const;
    void drawSelectorLabels(const VulkanRenderer::PreparedFrame* shownFrame);

    void drawDraftExitConfirmation();
    // Leaves draft playback for the document view (the modal's Stop Testing
    // button, and F5 while a draft is playing).
    void stopDraftPlayback();
    // The workspace's Session menu.
    void drawSessionMenu();
    // The workspace's Camera menu. Enabling the fly camera starts it at the
    // last rendered pose; clicking the game viewport captures relative mouse
    // motion until Escape releases it.
    void drawDetachedCameraMenu(SDL_Window* window, const VulkanRenderer::PreparedFrame* shownFrame);
    void drawManifestReloadStatus() const;
    [[nodiscard]] bool bakeTileThumbnails(UiContext& ui, const PresentationSettings& settings,
        const AnimationCatalog& animations, Vec2 viewportSize);

    ApplicationDebugUi applicationDebugUi;
    SolutionRouteDebugUi solutionRouteDebugUi { SOKOBAN_SOURCE_CAMPAIGN_DIR };
    DemoListDebugUi demoListDebugUi { std::filesystem::path(SOKOBAN_SOURCE_CAMPAIGN_DIR).parent_path() };
    ProfilerDebugUi profilerDebugUi;
    LogDebugUi logDebugUi;
    TuningDebugUi tuningDebugUi { SOKOBAN_SOURCE_ROOT_DIR };
    ShaderReloadPanel shaderReload;
    SolutionStoreQueue solutions;
    AssetManifestEditor assetManifestEditor;
    AssetManifestDebugUi assetManifestDebugUi;
    PuzzleEditor puzzleEditor;
    OverworldMapEditor overworldMapEditor;
    PuzzleEditorDebugUi puzzleEditorDebugUi;
    AnimationPreviewDebugUi animationPreviewDebugUi;
    AnimationCatalogEditor animationCatalogEditor;
    AnimationCatalogDebugUi animationCatalogDebugUi;
    DecorationGizmo decorationGizmo;
    SplatPainter splatPainter;
    // The developer fly-camera.
    DetachedCamera detachedCamera;

    std::optional<GridPosition3> hoverCell;
    // The board cell under the pointer before any edit-target resolution;
    // Shift+F5 plays the draft with the hero moved here.
    std::optional<GridPosition3> pickedCell;
    std::optional<std::size_t> hoverDecoration;

    // Source hot reload (DI-10). Application::serviceSourceWatcher drives it.
    SourceWatcher sourceWatcher;
    std::uint64_t lastSourcePollTicks = 0;
    bool sourceWatcherConfigured = false;
    // Shown under the Asset Manifest tab after a manifest file changes.
    std::string manifestReloadStatus;

    bool draftExitConfirmationOpen = false;
    bool bakeThumbnailsRequested = false;
    // Persisted in the developer session file (DevSession.hpp).
    bool resumeOnLaunch = true;

private:
    // Ground painting
    [[nodiscard]] std::vector<std::filesystem::path> assetRoots() const;
    [[nodiscard]] bool roomForTextures(std::size_t count) const;
    [[nodiscard]] CreatedSplatMap createUniqueMask(const std::string& namePrefix) const;
    bool registerMask(const std::string& name, const std::string& relativePath);
    bool prepareOverworldPainting(
        SplatPainter::OpenRequest& request, std::optional<Puzzle::GroundSplat> selected);
    void copyMasks(const OverworldSplatTilingPlan& plan, const OverworldLayout& layout);
    void assignMasks(const OverworldSplatTilingPlan& plan, const OverworldLayout& layout, bool useTopology);
    // False when the paint cannot be saved, which keeps it open.
    bool closeSavedGroundPainting();
    // Shows what was painted since the last upload.
    void uploadPaint();

    // The pointer over the board
    [[nodiscard]] std::optional<Vec2> boardPointer(const InputRouter::EditorInput& input,
        const VulkanRenderer::PreparedFrame* shownFrame, Vec2 windowSize, Vec2 pixelSize) const;
    [[nodiscard]] std::optional<DecorationGizmo::Geometry> gizmoGeometry(
        const VulkanRenderer::PreparedFrame& frame) const;
    [[nodiscard]] bool closeStalePainting();
    void endGizmoDrag(bool commit);
    void endLinkColorStroke();
    void handleEditorShortcuts(const InputRouter::EditorInput& input);
    void undoOrRedo(bool undo);
    // While the Pick Tile or Paint Link Color key is held, the pointer is the
    // eyedropper or the link-color brush and nothing else.
    void updateHeldTool(const InputRouter::EditorInput& input,
        const VulkanRenderer::PreparedFrame* shownFrame, Vec2 windowSize, Vec2 pixelSize);
    // These two return whether they took the pointer.
    bool updateGroundPainting(const InputRouter::EditorInput& input,
        const VulkanRenderer::PreparedFrame& frame, Vec2 pointerPixels);
    bool updateDecorationEditing(const InputRouter::EditorInput& input,
        const VulkanRenderer::PreparedFrame& frame, Vec2 pointerPixels);
    void updateGroundAssignment(const InputRouter::EditorInput& input,
        const VulkanRenderer::PreparedFrame& frame, Vec2 pointerPixels);
    void updateCell(const InputRouter::EditorInput& input, GridPosition3 picked);
    void pressSelector(GridPosition3 cell, bool deleting);
    void beginTileStroke(const InputRouter::EditorInput& input, GridPosition3 target, bool deleting);
    void continueTileStroke(const InputRouter::EditorInput& input, GridPosition3 picked);
    // Closes the editor's undo stroke but keeps ignoring the held button
    // until it is released.
    void interruptTileStroke();

    // A held-button tile drag. Each board column is edited at most once per
    // stroke, so holding still does not stack tiles or erase down through
    // layers, and PuzzleEditor folds the whole stroke into one undo record.
    struct TileStroke {
        bool deleting = false;
        bool replaceLayer = false;
        GridPosition anchor;
        GridPosition last;
        std::set<std::pair<int, int>> visited;
        // The pointer left the board (or crossed a panel) since `last`; the
        // next cell starts fresh instead of drawing a line back to it.
        bool resumeWithoutLine = false;
        // Painting outside grew the board, which shifts every coordinate.
        // Also set by undo/redo/save mid-drag. Nothing more until release.
        bool blocked = false;
    };

    enum class EditorCursor : uint8_t {
        Default,
        Eyedropper,
        Brush,
    };

    AssetManifest& manifest_;
    VulkanRenderer& renderer_;
    std::filesystem::path sourceAssetRoot_;
    std::filesystem::path runtimeAssetRoot_;

    DecorationMeshCatalog decorationMeshCatalog_;
    bool decorationMeshesScanned_ = false;

    // The overworld as it was when painting started, with its new masks.
    std::vector<OverworldDefinitionOverride> paintedScreens_;
    std::optional<OverworldLayout> paintedLayout_;
    std::uint64_t uploadedPaintRevision_ = 0;
    std::optional<Vec3> brushPoint_;
    SplatTextureSwap brushTextures_;

    std::optional<TileStroke> tileStroke_;
    // The last tile of a held-button link-color brush drag: every linkable
    // tile it crosses takes the active color, as one undo step.
    std::optional<GridPosition> linkColorLast_;
    std::optional<GridPosition3> groundAssignmentLast_;

    // What updateEditorInteraction found the pointer wants this frame.
    EditorCursor wantedEditorCursor_ = EditorCursor::Default;
    EditorCursor shownEditorCursor_ = EditorCursor::Default;
    SDL_Cursor* eyedropperCursor_ = nullptr;
    SDL_Cursor* brushCursor_ = nullptr;
    // The color the brush cursor was drawn with; it is redrawn when the
    // active color changes.
    Vec3 brushCursorColor_ {};
    // Written again for each label, and kept for its storage.
    std::string selectorLabelText_;
};

} // namespace sokoban
