#pragma once

#include "engine/ArenaVector.hpp"
#include "engine/FrameArray.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/SplatCanvas.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

class MakerDraftStore;
struct MakerRecoverySnapshot;

// Owns the active Maker draft and its edit history independently of the
// campaign.
class MakerSession {
public:
    enum class Tool : uint8_t {
        Paint,
        Erase,
        Connect,
        ConnectSelectors,
        SelectArea,
        FloodFill,
        PasteArea
    };
    enum class StrokeMode : uint8_t { Brush, Delete, Replace };
    enum class VariationTarget : uint8_t { Rocks, Walls, Fences };
    enum class SaveDraftResult : uint8_t { Saved, NameExists, Failed };

    struct SelectorConnection {
        GridPosition3 source;
        GridPosition3 destination;
    };

    struct Region {
        GridPosition3 min;
        GridPosition3 max;

        bool operator==(const Region&) const = default;
    };

    struct LayerLoss {
        std::size_t tiles = 0;
        std::size_t selectors = 0;
        std::size_t decorations = 0;
        std::size_t elevatorStops = 0;
        bool water = false;

        [[nodiscard]] bool any() const
        {
            return tiles || selectors || decorations || elevatorStops || water;
        }
    };

    struct MinecartRouteInfo {
        std::size_t cells = 0;
        std::size_t stops = 0;
        bool loop = false;
    };

    struct TileProperties {
        GridPosition3 cell;
        TileType tile;
        bool selector = false;
        bool lectern = false;
        // The selector is a separate record, represented by Air in the stack.
        FrameArray<TileType> stack;
        std::size_t focus = 0;
        FrameArray<TileType> variants;
        std::optional<uint32_t> rotationQuarterTurns;
        std::optional<bool> gateStartOpen;
        std::optional<bool> lockPlateStartEnabled;
        std::optional<uint8_t> minecartDirection;
        uint8_t minecartDirectionsMask = 0;
        std::optional<MinecartRouteInfo> minecartRoute;
        FrameArray<int> elevatorStops;
    };

    enum class ProblemKind : uint8_t {
        MissingPlayerStart,
        UnpairedPortal,
        BrokenPuzzleSelector,
        UnwiredDevice,
        UnusedSignalSource,
    };

    struct Problem {
        ProblemKind kind;
        std::optional<OverworldScreenId> screen;
        // Coordinates are local to the problem's screen.
        std::optional<GridPosition3> cell;
        std::string message;

        bool operator==(const Problem&) const = default;
    };

    static constexpr uint32_t minDraftDimension = 1;
    static constexpr uint32_t maxDraftDimension = 64;
    static constexpr uint32_t defaultDraftWidth = 10;
    static constexpr uint32_t defaultDraftHeight = 8;

    MakerSession();

    [[nodiscard]] const PuzzleEditor& editor() const { return editor_; }
    [[nodiscard]] Tool tool() const { return tool_; }
    [[nodiscard]] std::string_view status() const { return status_; }
    [[nodiscard]] std::string_view draftName() const { return draftName_; }
    [[nodiscard]] const std::optional<std::string>& draftId() const
    {
        return draftId_;
    }
    [[nodiscard]] bool hasUnsavedChanges() const
    {
        return unsavedChanges_ || needsSave_ || strokeChanged_ ||
            editor_.selectedDecorationTransformChanged();
    }
    [[nodiscard]] uint64_t editRevision() const { return editRevision_; }
    // Another whenever the board may be, a stroke not yet ended included.
    [[nodiscard]] std::pair<uint64_t, uint64_t> boardRevision() const
    {
        return { editRevision_, strokeEdits_ };
    }
    [[nodiscard]] bool newDraft(uint32_t width, uint32_t height);
    [[nodiscard]] bool overworld() const { return overworld_.has_value(); }
    [[nodiscard]] bool newOverworldDraft(
        uint32_t screenWidth,
        uint32_t screenHeight);
    [[nodiscard]] OverworldScreenId currentScreenId() const
    {
        return currentScreen_;
    }
    [[nodiscard]] OverworldSlot currentScreenSlot() const;
    [[nodiscard]] const OverworldLayout& overworldLayout() const;
    // Captures all screens of the currently open overworld.
    [[nodiscard]] OverworldDraftOverride overworldDraft() const;
    [[nodiscard]] const Puzzle::Definition* overworldDefinition(
        OverworldScreenId screen) const;
    bool selectOverworldScreen(OverworldScreenId screen);
    bool moveOverworldScreen(
        OverworldScreenId screen,
        OverworldSlot destination);
    bool deleteOverworldScreen(OverworldScreenId screen);
    [[nodiscard]] std::vector<OverworldScreenId> archivedOverworldScreens()
        const;
    [[nodiscard]] bool hasLocalArchivedScreen(OverworldScreenId screen) const;
    bool restoreOverworldScreen(
        OverworldScreenId screen,
        OverworldSlot destination);
    bool restoreOverworldScreen(
        OverworldDefinitionOverride source,
        OverworldSlot destination);
    void setRepositoryArchivedScreenIds(std::vector<OverworldScreenId> ids);
    [[nodiscard]] bool showFullOverworld() const { return showFullOverworld_; }
    void toggleFullOverworld();
    [[nodiscard]] bool placingSelector() const { return placingSelector_; }
    void selectPuzzleSelectorBrush();
    [[nodiscard]] const Puzzle::PuzzleSelector* puzzleSelectorAt(
        GridPosition3 cell, bool visibleOnly = true) const;
    bool attachSelectorPuzzle(
        GridPosition3 cell,
        std::optional<std::string> draftName,
        std::optional<std::string> draftId = {});
    [[nodiscard]] std::optional<GridPosition3> selectedPuzzleSelectorSource()
        const;
    bool clickPuzzleSelectorConnection(GridPosition3 cell);
    void clearPuzzleSelectorSource();
    [[nodiscard]] std::vector<SelectorConnection> puzzleSelectorConnections(
        bool visibleOnly = true) const;
    // For a caller that asks every frame.
    void appendPuzzleSelectorConnections(
        bool visibleOnly, ArenaVector<SelectorConnection>& connections) const;
    [[nodiscard]] const Puzzle::Lectern* lecternAt(GridPosition3 cell) const;
    bool editLectern(GridPosition3 cell, std::string text);
    using GroundMaskLoader = PuzzleEditor::GroundMaskLoader;
    [[nodiscard]] std::size_t resizeTileLossCount(const BoardResize& board) const;
    [[nodiscard]] bool resizeDraft(
        const BoardResize& board,
        bool allowCrop = false,
        const GroundMaskLoader& loadMask = {});
    // The same from the right and bottom edges.
    [[nodiscard]] std::size_t resizeTileLossCount(uint32_t width, uint32_t height) const
    {
        return resizeTileLossCount({ .size = { static_cast<int>(width), static_cast<int>(height) } });
    }
    [[nodiscard]] bool resizeDraft(uint32_t width, uint32_t height, bool allowCrop = false)
    {
        return resizeDraft({ .size = { static_cast<int>(width), static_cast<int>(height) } }, allowCrop);
    }
    [[nodiscard]] SaveDraftResult saveDraft(
        const MakerDraftStore& store,
        std::string_view name,
        bool overwrite = false,
        const MoodLibrary* library = nullptr);
    [[nodiscard]] bool loadDraft(
        const MakerDraftStore& store,
        std::string_view name,
        std::optional<std::string_view> puzzleId = std::nullopt);
    void updateSavedDraftName(std::string_view id, std::string name);
    void updateSavedOverworldName(
        std::string_view previousName,
        std::string name);
    void detachDeletedDraft(
        std::string_view name,
        const std::optional<std::string>& id);
    [[nodiscard]] MakerRecoverySnapshot recoverySnapshot() const;
    // Refuses an autosave of the other kind: a puzzle session restores
    // puzzles and an overworld session restores overworlds.
    [[nodiscard]] bool restoreRecovery(MakerRecoverySnapshot snapshot);
    bool setCameraAngles(std::optional<CameraAngles> angles);
    // Ignored for an overworld screen, which the world camera frames.
    bool setZoom(std::optional<BoardZoom> zoom);
    bool setLighting(std::optional<BoardLighting> lighting);
    bool setWaterLook(std::optional<BoardWater> water);
    // Floating or Grounded, for the puzzle or the overworld screen on
    // screen. One undo step, like the lighting.
    bool setLevelType(LevelType type);
    bool setIslandBiome(IslandBiome biome);
    // Who places the islands under a puzzle when it is saved or test
    // played. See PuzzleEditor::setBackgroundIslandBaker.
    void setBackgroundIslandBaker(PuzzleEditor::BackgroundIslandBaker baker)
    {
        editor_.setBackgroundIslandBaker(std::move(baker));
    }
    // The seed the puzzle's islands are arranged by; chosen now if needed.
    [[nodiscard]] uint32_t backgroundIslandSeed()
    {
        return editor_.backgroundIslandSeed();
    }
    bool addGroundSplat();
    bool addGroundSplat(Puzzle::GroundSplat splat);
    bool updateGroundSplat(std::size_t index, const Puzzle::GroundSplat& splat);
    bool removeGroundSplat(std::size_t index);
    void selectGroundSplat(std::size_t index);
    void setGroundAssignmentPainting(bool enabled);
    void setShowGroundAssignmentColors(bool enabled);
    bool resetGroundMask();
    [[nodiscard]] std::optional<GridPosition3> groundPaintCell(GridPosition3 cell) const;
    using GroundMaskTarget = GroundMaskPreview;
    // Coordinates are in tiles relative to the current screen's top-left corner.
    bool beginGroundMaskStroke(Vec2 position, const SplatCanvas::Brush& brush,
        const GroundMaskLoader& load);
    bool continueGroundMaskStroke(std::optional<Vec2> position);
    [[nodiscard]] bool groundMaskStrokeActive() const { return maskStroke_.has_value(); }
    [[nodiscard]] std::span<const GroundMaskTarget> groundMaskTargets() const;
    void setTool(Tool tool);
    void selectTile(TileType tile);
    [[nodiscard]] bool randomTileVariation() const
    {
        return randomTileVariation_;
    }
    // Uses the selected art mesh as the next stable placement preview.
    void setRandomTileVariation(bool enabled);
    void setSelectedGroundRock(GroundRock rock);
    // Every placed tile of the brush's kind, ground or cliff, on this board.
    bool applyGroundRockEverywhere();
    // Rerolls existing pieces on all layers of the current screen in one edit.
    bool randomizeVariations(VariationTarget target, std::optional<uint32_t> seed = std::nullopt);
    void selectTileDecoration(TileDecorations::Brush brush);
    void enterMeshDecorationTool() { enterDecorationTool(PuzzleEditor::Tool::Decorations); }
    void enterTileDecorationTool() { enterDecorationTool(PuzzleEditor::Tool::TileDecorations); }
    void selectMeshDecoration(std::string model);
    [[nodiscard]] bool placingMeshDecoration() const;
    void cancelMeshPlacement();
    // Surface coordinates come from previewCell and may refer to an adjacent screen.
    bool placeMeshDecoration(GridPosition3 surfaceCell);
    bool selectDecoration(std::size_t index);
    void clearDecorationSelection();
    bool updateSelectedDecoration(const Puzzle::Decoration& decoration);
    bool duplicateSelectedDecoration();
    bool deleteSelectedDecoration();
    bool beginSelectedDecorationTransform();
    bool previewSelectedDecorationTransform(const Puzzle::Decoration& decoration);
    bool endSelectedDecorationTransform(bool commit = true);
    [[nodiscard]] bool placingTileDecoration() const
    {
        return placingTileDecoration_;
    }
    // The cell is a resolved surface from previewCell. Neighbor previews use
    // coordinates relative to the active screen, like the board cursor.
    [[nodiscard]] std::vector<Puzzle::Decoration> decorationPlacementPreviews(
        GridPosition3 surfaceCell) const;
    // The same, worked out again only when the board, the brush or the cell is
    // another: the pointer rests on a cell for many frames. Valid until the
    // next call.
    [[nodiscard]] const std::vector<Puzzle::Decoration>& decorationPlacementPreviewsView(
        GridPosition3 surfaceCell) const;
    bool selectRecentTile(std::size_t slot);
    bool pickTile(GridPosition3 cell);
    void rotateTile();
    void stepLayer(int delta);
    void toggleLayerLock();
    bool selectLayer(uint32_t layer);
    [[nodiscard]] bool canAddLayer() const;
    bool addLayer(bool above);
    [[nodiscard]] bool canDeleteLayer() const;
    [[nodiscard]] LayerLoss layerLoss() const;
    bool deleteLayer(bool allowLoss = false);
    bool setWaterLayer(bool enabled);
    bool inspectTile(GridPosition3 cell);
    [[nodiscard]] std::optional<TileProperties> tileProperties(FrameArena* arena = nullptr) const;
    void clearTileInspection();
    bool setInspectionFocus(std::size_t focus);
    bool setInspectedTileVariant(TileType tile);
    bool setInspectedTileRotation(uint32_t quarterTurns);
    bool setInspectedGateStartOpen(bool startOpen);
    bool setInspectedLockPlateStartEnabled(bool startEnabled);
    bool setInspectedMinecartDirection(uint8_t direction);
    bool setElevatorRoute(GridPosition3 cell, std::vector<int> stops);
    [[nodiscard]] std::optional<Region> selection() const;
    bool selectArea(GridPosition3 anchor, GridPosition3 corner);
    void clearSelection();
    bool fillSelection();
    bool clearSelectionTiles();
    bool floodFill(GridPosition3 cell);
    bool copySelection();
    bool cutSelection();
    bool pasteSelection(GridPosition3 origin);
    [[nodiscard]] bool hasClipboard() const { return clipboard_.has_value(); }
    [[nodiscard]] GridPosition clipboardSize() const;
    [[nodiscard]] std::optional<Region> pastePreview(
        GridPosition3 origin) const;
    [[nodiscard]] std::optional<GridPosition3> moveTarget(
        GridPosition3 cell) const;
    bool moveCell(GridPosition3 cell);
    void cancelMove();
    bool undo();
    bool redo();
    [[nodiscard]] bool canUndo() const;
    [[nodiscard]] bool canRedo() const;
    [[nodiscard]] std::optional<PuzzleEditor::LinkEndpoint>
    selectedLinkEndpoint() const;
    [[nodiscard]] std::optional<PuzzleEditor::LinkEndpoint> linkTargetAt(
        GridPosition3 cell) const;
    // Cells are relative to the active screen, even for a portal on a
    // different screen. The inspector can list peers outside the viewport.
    [[nodiscard]] const Puzzle::Portal* overworldPortalAt(
        GridPosition3 cell) const;
    [[nodiscard]] std::vector<GridPosition3> overworldPortalPeers(
        GridPosition3 cell) const;
    void appendOverworldPortalPeers(GridPosition3 cell, ArenaVector<GridPosition3>& peers) const;
    [[nodiscard]] bool linkLayerIsolated() const { return linkLayerIsolated_; }
    void toggleLinkLayer();
    bool connectCell(GridPosition3 cell);
    bool selectLinkEndpoint(PuzzleEditor::LinkEndpoint endpoint);
    void clearLinkSelection();
    bool assignSelectedLinkGroup(Vec3 color);
    bool disconnectSelectedLink();
    bool createSelectedLinkGroup(std::string name);
    bool renameLinkGroup(
        Puzzle::LinkGroupKind kind,
        Vec3 color,
        std::string name);
    bool recolorSelectedLinkGroup(Vec3 color);

    // Finish an open edit stroke and compile a playable puzzle for Test
    // Play. Invalid drafts stay editable and report the loader's explanation.
    // An authored puzzle run can retain the exact source used to build it for
    // replay.
    [[nodiscard]] std::optional<Puzzle> buildPlaytestPuzzle(
        Puzzle::Definition* testedDefinition = nullptr);
    [[nodiscard]] std::optional<OverworldMap> buildOverworldPlaytestMap();
    // A supplied lookup can check both presence and playability of saved
    // puzzles.
    [[nodiscard]] std::vector<Problem> problems(
        const std::function<bool(std::string_view)>& savedDraftExists = {},
        const std::function<bool(std::string_view)>& savedDraftIdExists = {})
        const;

    [[nodiscard]] std::optional<GridPosition3> previewCell(
        GridPosition cell) const;
    [[nodiscard]] std::optional<GridPosition3> previewCell(
        GridPosition3 cell,
        StrokeMode mode) const;
    [[nodiscard]] bool strokeActive() const
    {
        return editor_.transformingSelectedDecoration() || groundMaskStrokeActive() ||
            (overworld_ ? overworldBeforeStroke_.has_value()
                          : editor_.strokeActive());
    }
    [[nodiscard]] StrokeMode strokeMode() const { return strokeMode_; }
    // An in-bounds press owns the stroke even when its first cell is unchanged.
    bool beginStroke(GridPosition cell);
    bool beginStroke(GridPosition3 cell, StrokeMode mode);
    // A missing cell breaks interpolation while the pointer is off the board.
    bool continueStroke(std::optional<GridPosition> cell);
    bool continueStroke(std::optional<GridPosition3> cell, bool straight);
    bool endStroke();

private:
    enum class LayerEdit : uint8_t { Insert, Erase, Water };
    struct OverworldComponent {
        OverworldScreenId screen = 0;
        // A world history entry shares every component it didn't modify.
        std::shared_ptr<const Puzzle::Definition> definition;
        std::optional<std::string> sourceFingerprint;

        [[nodiscard]] OverworldDefinitionOverride draftOverride() const;
        static OverworldComponent fromDraft(OverworldDefinitionOverride draft);
    };
    struct OverworldState {
        OverworldLayout layout;
        std::vector<OverworldComponent> components;
        // Ordinary strokes share the whole archive with their undo history.
        std::shared_ptr<std::vector<OverworldComponent>> archivedScreens =
            std::make_shared<std::vector<OverworldComponent>>();
        std::vector<OverworldComponent>& editArchive();
        uint64_t revision = 0;
        // Weight of immutable masks replaced by the edit leading to this state.
        std::size_t maskHistoryBytes = 0;
    };
    struct OverworldCell {
        OverworldSlot slot;
        GridPosition3 local;
        OverworldScreenId screen = 0;
    };
    // An editor loaded with a neighbouring screen, kept between hover
    // previews. It is valid for as long as that screen still has the same
    // definition object; every edit installs a new one.
    struct NeighborPreview {
        // Written out rather than implicit, for Clang: a nested class with
        // member initializers has no usable implicit default constructor
        // until the enclosing class is complete, std::optional asks before
        // then, and the answer sticks - emplace() would not compile.
        NeighborPreview() { }

        OverworldScreenId screen = 0;
        std::shared_ptr<const Puzzle::Definition> definition;
        PuzzleEditor editor;
    };

    [[nodiscard]] bool validateOverworldEdit(
        const OverworldDraftOverride& draft);
    [[nodiscard]] OverworldDraftOverride activeOverworldDraft() const;
    bool restoreArchivedScreen(
        OverworldDefinitionOverride source,
        OverworldSlot destination,
        std::optional<std::size_t> localIndex);
    void replaceOverworld(OverworldDraftOverride draft, std::string name);
    [[nodiscard]] std::optional<OverworldCell> overworldCell(
        GridPosition3 cell,
        bool visibleOnly = true) const;
    [[nodiscard]] const Puzzle::PuzzleSelector* puzzleSelector(
        Puzzle::SelectorRef reference) const;
    [[nodiscard]] std::optional<GridPosition3> puzzleSelectorCell(
        Puzzle::SelectorRef reference,
        bool visibleOnly) const;
    [[nodiscard]] bool dependsOnSelector(
        Puzzle::SelectorRef selector,
        Puzzle::SelectorRef prerequisite) const;
    void pruneSelectorConnections(
        const std::set<std::pair<OverworldScreenId, uint32_t>>& deleted);
    void removeOverworldPlayerFromOtherScreens(OverworldScreenId screen);
    [[nodiscard]] bool regionContains(GridPosition3 cell) const;
    void commitRegionEdit();
    [[nodiscard]] bool acceptLayerGrowth(PuzzleEditor& edited, OverworldSlot slot, uint32_t oldDepth);
    [[nodiscard]] bool editOverworldLayers(
        LayerEdit edit,
        uint32_t layer,
        std::optional<uint32_t> water);
    [[nodiscard]] std::optional<TileProperties> tilePropertiesAt(
        GridPosition3 cell, FrameArena* arena) const;
    template <class Connections>
    void collectPuzzleSelectorConnections(bool visibleOnly, Connections& connections) const;
    template <class Cells>
    void collectOverworldPortalPeers(GridPosition3 cell, Cells& peers) const;
    [[nodiscard]] bool hasOverworldPortal(GridPosition3 cell) const;
    [[nodiscard]] Vec3 unusedOverworldPortalColor(
        std::optional<Vec3> reserved = std::nullopt) const;
    bool connectOverworldPortals(GridPosition3 first, GridPosition3 second);
    bool disconnectOverworldPortal(GridPosition3 cell);
    bool recolorOverworldPortals(GridPosition3 cell, Vec3 color);
    bool updateOverworldPortals(
        std::span<const Puzzle::Portal> updates,
        std::string status);
    [[nodiscard]] bool visitOverworldCell(GridPosition3 cell);
    [[nodiscard]] bool updateOverworldDefinition(
        OverworldScreenId screen,
        Puzzle::Definition definition);
    void recordOverworldChange(OverworldState before);
    void restoreCurrentOverworldScreen();
    PuzzleEditor& neighborPreviewEditor(OverworldScreenId screen) const;
    void replaceDraft(Puzzle::Definition definition, std::string name);
    bool visitCell(GridPosition3 cell);
    bool editTileDecorations(
        PuzzleEditor& editor,
        GridPosition3 surfaceCell,
        bool deleting);
    void advanceRandomTileVariation();
    bool paintRandomRegionCells(std::span<const GridPosition3> cells);
    void updateUnsavedChanges();

    struct GroundMaskCanvas {
        OverworldScreenId screen = 0;
        std::size_t mapIndex = 0;
        Vec2 origin {};
        Puzzle::GroundSplat splat;
        std::optional<SplatCanvas> canvas;
    };
    struct GroundMaskStroke {
        GroundMaskLoader load;
        SplatCanvas::Brush brush;
        std::optional<Vec2> last;
        std::vector<GroundMaskCanvas> maps;
        std::vector<GroundMaskTarget> previews;
    };
    bool finishGroundMaskStroke();
    void enterDecorationTool(PuzzleEditor::Tool tool);
    void clearMismatchedDecorationSelection();
    bool finishEditorEdit(bool changed);
    // Undoes or redoes an edit of the draft with `step`.
    bool stepHistory(bool (PuzzleEditor::*step)());
    static std::size_t changedMaskBytes(const OverworldState& before, const OverworldState& after);
    std::optional<GroundMaskStroke> maskStroke_;

    struct DecorationPreviewKey {
        uint64_t revision = 0;
        uint64_t strokeEdits = 0;
        GridPosition3 cell;
        OverworldScreenId screen = 0;
        Tool tool = Tool::Paint;
        bool placingTile = false;
        bool placingMesh = false;
        bool layerLocked = false;
        uint32_t activeLayer = 0;
        TileDecorations::Brush brush;

        bool operator==(const DecorationPreviewKey&) const = default;
    };
    struct DecorationPreviewCache {
        std::optional<DecorationPreviewKey> key;
        std::string model;
        std::vector<Puzzle::Decoration> previews;
    };
    mutable DecorationPreviewCache decorationPreviewCache_;

    PuzzleEditor editor_;
    Tool tool_ = Tool::Paint;
    std::string status_;
    std::string draftName_;
    std::optional<std::string> draftId_;
    uint64_t editRevision_ = 0;
    // Cells changed by strokes, which count as one edit once they end.
    uint64_t strokeEdits_ = 0;
    bool unsavedChanges_ = false;
    bool needsSave_ = false;
    bool strokeChanged_ = false;
    std::optional<PuzzleEditor::LinkEndpoint> selectedLinkEndpoint_;
    std::optional<Puzzle::SelectorRef> selectedPuzzleSelectorSource_;
    std::optional<GridPosition3> inspectedCell_;
    std::size_t inspectedFocus_ = 0;
    std::vector<TileType> otherInspectedFences_;
    std::optional<Region> selection_;
    std::optional<PuzzleEditor::RegionClipboard> clipboard_;
    bool linkLayerIsolated_ = false;
    StrokeMode strokeMode_ = StrokeMode::Brush;
    GridPosition strokeAnchor_;
    std::optional<GridPosition> lastCell_;
    std::vector<bool> visited_;
    std::optional<OverworldState> overworld_;
    // Checkout files are indexed by ID. Their definitions are loaded on demand.
    std::vector<OverworldScreenId> repositoryArchivedScreenIds_;
    std::optional<OverworldState> overworldBeforeStroke_;
    std::vector<OverworldState> overworldUndo_;
    std::vector<OverworldState> overworldRedo_;
    std::set<std::pair<int, int>> overworldVisited_;
    mutable std::optional<NeighborPreview> neighborPreview_;
    OverworldScreenId currentScreen_ = 0;
    uint64_t nextOverworldRevision_ = 0;
    uint64_t savedOverworldRevision_ = 0;
    bool showFullOverworld_ = true;
    bool placingSelector_ = false;
    bool placingTileDecoration_ = false;
    bool randomTileVariation_ = false;
    std::mt19937 tileVariationRandom_ { std::random_device {}() };
};

} // namespace sokoban
