#pragma once

#include "engine/DecorationMeshCatalog.hpp"
#include "engine/FrameArena.hpp"
#include "engine/InputBindings.hpp"
#include "engine/OverworldMapEditor.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/SplatPainter.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

class AssetManifest;
class MoodLibrary;

// ImGui adapter for PuzzleEditor. This class owns presentation-only state and
// delegates every editor operation to the headless model.
class PuzzleEditorDebugUi {
public:
    struct Callbacks {
        std::function<void(Puzzle)> playDraft;
        std::function<void()> resumeCampaign;
        // Opens the splat map for the document being edited. Returns false
        // when it has none; the painter's status says why.
        std::function<bool()> openGroundPainting;
        // Adds a map with its own registered mask and selects tile assignments.
        std::function<bool()> createGroundSplatMap;
        // Gives the selected map a fresh blank mask and starts mask painting.
        std::function<bool()> createGroundBlendMask;
        // Imports an existing color texture as an independent editable mask.
        // Already registered mask textures retain their existing identity.
        std::function<std::optional<std::string>(std::string_view)> prepareGroundBlendMask;
        std::function<const AssetManifest&()> assetManifest;
        // Rendered preview of a tile type for the palette, or 0 when there is
        // none to show (still loading, no model, or thumbnails unavailable).
        // An ImGui ImTextureID, typed as uint64_t so this header does not
        // require imgui.h - which builds without developer tools omit.
        std::function<uint64_t(TileType)> tileThumbnail;
        // Re-bakes the palette pictures. Same work as the
        // --bake-tile-thumbnails command line, offered here because that flag
        // is easy to forget and awkward to pass when launching from an IDE.
        std::function<bool()> bakeTileThumbnails;
        std::function<const std::vector<DecorationMeshCatalog::Entry>&()>
            decorationMeshes;
        std::function<const std::string&()> decorationMeshStatus;
        std::function<void()> refreshDecorationMeshes;
        // Registers an arbitrary source mesh on first selection and returns
        // the stable manifest model name used by the puzzle document.
        std::function<std::optional<std::string>(
            const std::filesystem::path&)> registerDecorationMesh;
    };

    void initialize(const PuzzleEditor& editor);
    void draw(
        PuzzleEditor& editor,
        OverworldMapEditor& overworldEditor,
        SplatPainter& painter,
        const InputBindings& bindings,
        const Callbacks& callbacks,
        BoardLighting defaultLighting = {},
        MoodLibrary* moodLibrary = nullptr,
        const LightingPalette& defaultPalette = {});
    [[nodiscard]] std::optional<BoardLighting> lightingPreview(const PuzzleEditor& editor) const;
    // Refreshes the Path field after a save or load made outside this panel
    // (the Ctrl+S shortcut).
    void syncDocumentPath(const PuzzleEditor& editor);
    [[nodiscard]] bool showDebugView() const { return showDebugView_; }

private:
    struct MoodDraft {
        uint64_t documentIdentity;
        std::optional<BoardLighting> original;
        BoardLighting preview;
        std::string name;
        std::string status;
        int lastDrawFrame = -1;
    };
    struct PuzzleDialog {
        enum class Action : uint8_t { Rename, Delete, DeleteForever };

        Action action;
        PuzzleEditor::PuzzleFile puzzle;
        std::string name; // The one typed so far.
    };

    // The keys an action has, for this frame.
    [[nodiscard]] std::string_view keysFor(const InputBindings& bindings, InputAction action);

    void drawDocument(PuzzleEditor& editor, const OverworldMapEditor& overworldEditor,
        const InputBindings& bindings, const Callbacks& callbacks);
    void drawBoardSize(PuzzleEditor& editor);
    void drawCamera(PuzzleEditor& editor);
    void drawLayers(PuzzleEditor& editor);
    void drawTools(PuzzleEditor& editor, const InputBindings& bindings, const Callbacks& callbacks);
    void drawEditingHelp(const InputBindings& bindings);

    // PuzzleEditorDebugUiLighting.cpp
    void drawBoardLighting(PuzzleEditor& editor, const BoardLighting& defaults,
        MoodLibrary* library, const LightingPalette& defaultPalette);
    void drawMoodEditor(PuzzleEditor& editor, MoodLibrary& library);

    // PuzzleEditorDebugUiGround.cpp
    void drawGroundPaint(PuzzleEditor& editor, SplatPainter& painter, const Callbacks& callbacks);
    void drawGroundSplat(PuzzleEditor& editor, SplatPainter& painter, const Callbacks& callbacks);
    void drawGroundSplatFields(PuzzleEditor& editor, SplatPainter& painter, const Callbacks& callbacks);
    void drawMaskPainting(const PuzzleEditor& editor, SplatPainter& painter);

    // PuzzleEditorDebugUiTiles.cpp
    void drawTilePalette(PuzzleEditor& editor, const InputBindings& bindings, const Callbacks& callbacks);

    // PuzzleEditorDebugUiDevices.cpp
    void drawLinks(PuzzleEditor& editor, const InputBindings& bindings);
    void drawLinkGroups(PuzzleEditor& editor);
    void drawDevices(PuzzleEditor& editor);
    void drawGates(PuzzleEditor& editor);
    void drawLecterns(PuzzleEditor& editor);
    void drawLockPlates(PuzzleEditor& editor);
    void drawPistons(const PuzzleEditor& editor);
    void drawElevators(PuzzleEditor& editor);
    void drawMinecarts(PuzzleEditor& editor);

    // PuzzleEditorDebugUiDecorations.cpp
    void drawDecorationPalette(PuzzleEditor& editor, const Callbacks& callbacks);
    void drawMeshLibrary(PuzzleEditor& editor, const Callbacks& callbacks);
    void drawTileDecorationPalette(
        PuzzleEditor& editor, const InputBindings& bindings, const Callbacks& callbacks);
    void drawPlacedDecorations(PuzzleEditor& editor, bool tileDecorations);
    void drawDecorationInspector(PuzzleEditor& editor, const Puzzle::Decoration& selected);
    void drawSelectorPalette(PuzzleEditor& editor);

    // PuzzleEditorDebugUiFiles.cpp
    void drawFileBrowser(PuzzleEditor& editor, OverworldMapEditor& overworldEditor);
    void drawActivePuzzles(PuzzleEditor& editor);
    void drawDeletedPuzzles(PuzzleEditor& editor);
    void drawPuzzleDialog(PuzzleEditor& editor);
    void drawOverworld(PuzzleEditor& editor, OverworldMapEditor& map);
    void drawOverworldMap(PuzzleEditor& editor, OverworldMapEditor& map);
    void drawScreenCard(PuzzleEditor& editor, OverworldMapEditor& map,
        const OverworldMapEditor::ScreenSummary& screen, Vec2 position);
    void drawSelectedScreen(PuzzleEditor& editor, OverworldMapEditor& map);
    void drawDeletedScreens(OverworldMapEditor& map);
    void openScreen(PuzzleEditor& editor, OverworldScreenId id, const std::filesystem::path& path);

    // Text for one frame, such as the names of keys.
    FrameArena frameText_ { "Editor window text", 16 * 1024 };
    // Kept only so that writing them again every frame takes no memory.
    std::string labelText_;
    std::string lecternText_;
    Puzzle::GroundSplat editedSplat_;
    Puzzle::Decoration editedDecoration_;
    std::vector<OverworldMapEditor::ScreenSummary> screenCards_;

    std::string filePathBuffer_;
    std::string browserRootBuffer_;
    std::string decorationFilter_;
    std::string decorationRegistrationStatus_;
    std::string groundPaintActionStatus_;
    std::optional<MoodDraft> moodDraft_;
    std::optional<PuzzleEditor::Tool> selectedToolTab_;
    // The link group (by color) the Links section recolors.
    std::optional<Vec3> selectedLinkGroup_;
    // The device that each settings section shows.
    std::size_t selectedGate_ = 0;
    std::size_t selectedLectern_ = 0;
    std::size_t selectedLockPlate_ = 0;
    std::size_t selectedElevator_ = 0;
    std::size_t selectedMinecart_ = 0;
    int requestedWidth_ = 12;
    int requestedHeight_ = 8;
    std::optional<PuzzleDialog> puzzleDialog_;
    std::filesystem::path overworldEditorRoot_;
    OverworldSlot overworldMoveSlot_;
    OverworldSlot overworldRestoreSlot_;
    bool showDebugView_ = false;
    bool decorationScaleAxesLocked_ = false;
};

} // namespace sokoban
