#pragma once

#include "engine/BoardLighting.hpp"
#include "engine/BoardResize.hpp"
#include "engine/BoardWater.hpp"
#include "engine/BoardZoom.hpp"
#include "engine/CameraAngles.hpp"
#include "engine/DecorationGizmo.hpp"
#include "engine/LevelBackground.hpp"
#include "engine/MakerPuzzleTiles.hpp"
#include "engine/MakerSession.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/SplatCanvas.hpp"
#include "engine/TileType.hpp"
#include "engine/text/MakerText.hpp"
#include "engine/ui/MakerMeshFields.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiScroll.hpp"
#include "engine/ui/UiSearchPicker.hpp"
#include "engine/ui/UiTextEdit.hpp"
#include "engine/ui/UiTextField.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace sokoban {

struct InputBindings;

struct MakerLayout {
    UiRect toolbar;
    UiRect palette;
    UiRect board;
    UiRect footer;
    float scale = 1.0f;
};

struct MakerLinkInspector {
    enum class Kind : uint8_t { Device, Portal, Object, Selector };

    std::optional<Kind> kind;
    std::string_view title;
    std::string_view detail;
    std::span<const std::string_view> members;
    std::span<const std::string_view> groups;
    std::optional<std::size_t> activeGroup;
    bool canDisconnect = false;
    bool canClear = false;
    bool canRename = false;
    bool canCreate = false;
    bool canSelectOther = false;
    std::optional<Vec3> groupColor;
    std::span<const Vec3> groupColors;
};

struct MakerLinkLine {
    Vec2 from;
    Vec2 to;
    Vec4 color;
    std::string_view label;
    bool directional = false;
};

struct MakerLinkMarker {
    Vec2 position;
    Vec4 color;
    bool selected = false;
};

struct MakerAreaViewState {
    enum class Mode : uint8_t { Rectangle, FloodFill, Paste };

    struct Outline {
        std::array<Vec2, 4> corners;
        Vec4 color;
    };

    std::optional<Mode> mode;
    bool hasSelection = false;
    bool hasClipboard = false;
    std::optional<Outline> outline;
};

enum class MakerPanel : uint8_t {
    Palette, Layers, TileProperties, LevelProperties, Problems, GroundPaint, MeshDecorations, TileDecorations
};

[[nodiscard]] constexpr bool isMakerPropertyPanel(MakerPanel panel)
{
    return panel == MakerPanel::TileProperties || panel == MakerPanel::LevelProperties;
}

[[nodiscard]] constexpr bool isMakerDecorationPanel(MakerPanel panel)
{
    return panel == MakerPanel::MeshDecorations || panel == MakerPanel::TileDecorations;
}

struct MakerMeshDecorationPanel {
    std::span<const Puzzle::Decoration> decorations;
    std::optional<std::size_t> selected;
    std::string_view model;
    bool placing = false;
    bool lockScale = false;
    DecorationGizmo::Mode gizmo = DecorationGizmo::Mode::Translate;
};

struct MakerMeshDecorationAction {
    enum class Command : uint8_t {
        BrowseModels, TogglePlacement, Select, SetGizmo, ToggleScaleLock, EditValue, SetValue,
        ToggleLight, EditLightColor, ToggleShadows, ResetTransform, Duplicate, Delete
    };
    Command command = Command::BrowseModels;
    std::size_t index = 0;
    MakerMeshField field = MakerMeshField::PositionX;
    DecorationGizmo::Mode gizmo = DecorationGizmo::Mode::Translate;
    float value = 0;
};

struct MakerGroundPaintPanel {
    std::span<const Puzzle::GroundSplat> maps;
    std::size_t selected = 0;
    bool assigning = false;
    bool showColors = false;
    bool paintingMask = false;
    SplatCanvas::Brush brush;
};

struct MakerGroundPaintAction {
    enum class Command : uint8_t {
        SelectMap, AddMap, RemoveMap, RenameMap, EditColor, ChooseTexture,
        NewMask, ToggleAssignments, ToggleColors, ToggleMask, SaveMask,
        UndoStroke, SetBrush, EditBrushValue
    };
    Command command = Command::SelectMap;
    std::size_t index = 0;
    SplatCanvas::Brush brush;
};

struct MakerLayerPanel {
    std::optional<uint32_t> waterLayer;
    bool canAdd = false;
    bool canDelete = false;
    bool canSetWater = false;
};

struct MakerTilePropertyPanel {
    std::optional<GridPosition3> cell;
    std::optional<TileType> tile;
    std::optional<bool> gateStartOpen;
    std::optional<bool> lockPlateStartEnabled;
    std::optional<uint8_t> minecartDirection;
    std::span<const uint8_t> minecartDirections;
    std::string_view minecartRoute;
    std::optional<int> elevatorOtherLayer;
    bool selector = false;
    bool lectern = false;
    std::span<const TileType> variants;
    std::span<const TileType> stack;
    std::size_t focus = 0;
    std::optional<uint32_t> rotationQuarterTurns;
    std::string_view selectorTarget;
    std::string_view lecternText;
    bool canEditConnections = false;
    std::span<const std::string_view> connections;
};

struct MakerLevelPropertyPanel {
    LevelType levelType = LevelType::Floating;
    IslandBiome islandBiome = IslandBiome::Woodland;
    BoardLighting lighting;
    bool hasBoardLighting = false;
    // The water section is shown only for a board with water in it.
    std::optional<BoardWater> water;
    bool hasBoardWater = false;
    std::span<const NamedLightingMood> savedMoods;
    const NamedLightingMood* linkedMood = nullptr;
};

// Built once per frame. The fields are grouped by what they describe, and
// callers set them with designated initializers in this order, so they are
// not sorted by size to save padding.
struct MakerViewState { // NOLINT(clang-analyzer-optin.performance.Padding)
    TileType brush = TileType::Ground;
    uint32_t quarterTurns = 0;
    uint32_t layer = 0;
    uint32_t layerCount = 1;
    bool erasing = false;
    bool canUndo = false;
    bool canRedo = false;
    std::optional<GridPosition3> hovered;
    std::string_view status;
    std::string_view draftName;
    std::string_view campaignName;
    bool unsavedChanges = false;
    std::string_view placementHint;
    bool placementBlocked = false;
    std::optional<TileType> boardTile;
    std::optional<MakerLinkInspector> linkInspector;
    std::span<const MakerLinkLine> linkLines;
    std::span<const MakerLinkMarker> linkMarkers;
    std::optional<UiRect> linkViewport;
    bool linkLayerIsolated = false;
    bool layerLocked = false;
    bool overworld = false;
    bool showFullOverworld = true;
    bool showScreenBoundaries = false;
    bool showDebugView = false;
    GridPosition overworldScreen {};
    bool placingSelector = false;
    bool hasMultipleOverworldScreens = false;
    MakerAreaViewState area;
    MakerPanel panel = MakerPanel::Palette;
    MakerLayerPanel layerPanel;
    MakerTilePropertyPanel tilePanel;
    MakerLevelPropertyPanel levelPanel;
    bool topDown = false;
    bool canFrameSelection = false;
    bool showViewportControls = true;
    std::span<const MakerSession::Problem> problems;
    std::optional<Vec2> problemMarker;
    bool boardCursorFocused = false;
    std::optional<MakerAreaViewState::Outline> boardCursorOutline;
    std::string_view boardCursorHint;
    std::optional<TileDecorations::Brush> tileDecoration;
    bool randomTileVariation = false;
    // What the ground and cliff brushes place.
    GroundRock groundRock;
    MakerGroundPaintPanel groundPaint;
    MakerMeshDecorationPanel meshDecorations;
};

struct MakerViewInput {
    float wheelY = 0.0f;
    std::optional<Vec2> wheelPosition;
    UiNavigation navigation;
    bool extendTextSelection = false;
    bool interactive = true;
    std::function<RenderTexture(TileType)> tileThumbnail;
    std::function<RenderTexture(GroundBodySet)> rockThumbnail;
    int pickerRowActionStep = 0;
    std::uint8_t primaryReleaseClicks = 0;
};

enum class MakerCommand : uint8_t {
    None,
    Back,
    Paint,
    Erase,
    Rotate,
    LayerDown,
    LayerUp,
    Undo,
    Redo,
    TestPlay,
    ReturnToMaker,
    Save,
    Load,
    NewDraft,
    ResizeBoard,
    Connect,
    Disconnect,
    ClearLinkSelection,
    NewLinkGroup,
    RenameLinkGroup,
    AssignLinkGroup,
    SelectOtherLinkEndpoint,
    ToggleLinkLayer,
    SetElevatorStop,
    EditLinkGroupColor,
    Help,
    Options,
    Camera,
    ToggleOverworldMode,
    ToggleFullOverworld,
    ToggleOverworldScreenBoundaries,
    PreviousOverworldScreen,
    NextOverworldScreen,
    PaintSelector,
    ConnectSelectors,
    SelectArea,
    FloodFill,
    FillSelection,
    EraseSelection,
    CopySelection,
    CutSelection,
    PasteArea,
    ShowPalette,
    ShowLayers,
    ShowLevelProperties,
    SelectLayer,
    AddLayerAbove,
    AddLayerBelow,
    DeleteLayer,
    ToggleLayerLock,
    ToggleWaterLayer,
    ToggleGateStartOpen,
    ToggleLockPlateStartEnabled,
    SetMinecartDirection,
    SetInspectionFocus,
    SetTileVariant,
    SetTileRotation,
    SetElevatorLayer,
    EditSelectorTarget,
    EditLecternText,
    EditConnections,
    ToggleTopDown,
    FrameSelection,
    OverworldMap,
    ShowProblems,
    JumpToProblem,
    ToggleBoardCursor,
    ToggleToolbarOverflow,
    NextDecorationLayout,
    NextDecorationVariant,
    SetLighting,
    EditLightingMood,
    Campaigns,
    ShowGroundPaint,
    GroundPaint,
    ShowMeshDecorations,
    MeshDecoration,
    EditTileDecorations,
    RandomizeRocks,
    RandomizeWalls,
    RandomizeFences,
    ToggleDebugView,
    SetLevelType,
    SetIslandBiome,
    SetWaterLook,
};

struct MakerViewAction {
    std::optional<TileType> tile;
    MakerCommand command = MakerCommand::None;
    std::optional<std::size_t> linkGroup;
    std::optional<uint32_t> layer;
    std::optional<uint8_t> minecartDirection;
    std::size_t inspectionFocus = 0;
    uint32_t quarterTurns = 0;
    std::optional<std::size_t> problem;
    std::optional<TileDecorations::Brush> tileDecoration;
    std::optional<bool> randomTileVariation;
    std::optional<GroundRock> groundRock;
    // Mix a tint of one's own for the brush's rock.
    bool editRockTint = false;
    // Give the brush's rock to every placed tile of the brush's kind.
    bool applyRockEverywhere = false;
    std::optional<BoardLighting> lighting;
    std::optional<BoardWater> water;
    // A slider still held: show the value, and record it once it is let go.
    bool sliding = false;
    std::optional<LevelType> levelType;
    std::optional<IslandBiome> islandBiome;
    MakerGroundPaintAction ground;
    MakerMeshDecorationAction mesh;
};

enum class MakerDraftDialogMode : uint8_t {
    Save,
    Load,
    Overwrite,
    Discard,
    NewDraft,
    DiscardNew,
    ResizeBoard,
    ConfirmCrop,
    NameLinkGroup,
    RenameLinkGroup,
    LecternText,
    SelectorTarget,
    ConfirmDeleteLayer,
    RenameDraft,
    RecoverAutosave,
    DiscardAutosave,
    DeleteDraft,
    Campaigns,
    OpenCampaign,
    NewCampaign,
    RenameCampaign,
    CampaignFromOverworld,
    ConfirmRemoveCampaign,
    ConfirmPublishToRepository,
    ArchivedPuzzles,
    ConfirmPurgePuzzle,
    ArchivedScreens,
    RenameGroundMap,
    GroundTexture,
    GroundBrushValue,
    MeshModel,
    MeshValue,
};

struct MakerPuzzleRow {
    std::string id;
    std::string name;
    bool defaultPuzzle = false;
    bool shippedPuzzle = false;
    MakerPuzzleTiles tiles {};
};

struct MakerArchivedPuzzleRow {
    std::string key;
    std::string name;
    std::optional<PuzzleId> repositoryId;
};

struct MakerDraftDialogState {
    MakerDraftDialogMode mode = MakerDraftDialogMode::Save;
    std::span<const std::string> names;
    std::string_view error;
    std::string_view pendingName;
    std::size_t removedTileCount = 0;
    std::optional<UiRect> resizePreviewPanel;
    bool legacySelectorTarget = false;
    uint32_t layer = 0;
    std::size_t removedSelectorCount = 0;
    std::size_t removedDecorationCount = 0;
    std::size_t removedElevatorStopCount = 0;
    bool removesWaterLayer = false;
    bool overworld = false;
    bool canRecoverAutosave = true;
    bool otherAutosaveAvailable = false;
    bool missingSelectorTarget = false;
    std::string_view campaignName;
    std::string_view campaignStatus;
    bool bundledCampaign = false;
    bool canPublishToRepository = false;
    std::span<const MakerPuzzleRow> puzzles;
    std::span<const MakerArchivedPuzzleRow> archivedPuzzles;
    bool repositoryArchive = false;
    std::size_t groundField = 0;
    MakerMeshField meshField = MakerMeshField::PositionX;
};

struct MakerDraftDialogAction {
    enum class Command : uint8_t {
        None,
        Cancel,
        Submit,
        Rename,
        Discard,
        Delete,
        NewCampaign,
        CampaignFromOverworld,
        OpenCampaign,
        SaveCampaign,
        PublishToRepository,
        SubmitCampaign,
        StandaloneDrafts,
        BrowseArchivedPuzzles,
        FilterPuzzleTiles,
    };
    Command command = Command::None;
    std::string name;
    uint32_t width = 0;
    uint32_t height = 0;
    std::string puzzleId;
};

struct MakerCameraDialogState {
    std::optional<CameraAngles> angles;
    CameraAngles defaults;
    bool detached = false;
    bool canDetach = false;
    bool mouseCaptured = false;
    // An overworld screen has no zoom of its own.
    bool canZoom = false;
    // The zoom set for the board, or nothing while it is automatic.
    std::optional<BoardZoom> zoom;
    BoardZoom automaticZoom;
    // What fitting the selected area would frame, when one is selected.
    std::optional<BoardZoom> selectionZoom;
};

struct MakerCameraDialogAction {
    enum class Command : uint8_t {
        None,
        Cancel,
        Apply,
        ToggleDetached,
        ResetPose
    };
    Command command = Command::None;
    // The pending angles include slider edits and an explicit reset to default.
    std::optional<CameraAngles> angles;
    std::optional<BoardZoom> zoom;
};

struct MakerElevatorPlacementState {
    UiRect scene;
    GridPosition3 cell;
    uint32_t layerCount = 0;
    std::span<const std::optional<Vec2>> projectedLayers;
    int selectedLayer = 0;
    std::string_view error;
};

struct MakerElevatorPlacementAction {
    enum class Command : uint8_t {
        None,
        ChooseLayer,
        Apply,
        Cancel
    };
    Command command = Command::None;
    int layer = -1;
};

struct MakerOverworldMapState {
    std::span<const OverworldScreenSpec> screens;
    OverworldScreenId activeScreen = 0;
    bool canUndo = false;
    bool canRedo = false;
    std::string_view status;
};

struct MakerOverworldMapAction {
    enum class Command : uint8_t {
        None,
        Close,
        Jump,
        Move,
        Delete,
        Undo,
        Redo,
        BrowseArchive,
        Restore,
    };
    Command command = Command::None;
    OverworldScreenId screen = 0;
    OverworldSlot slot;
};

// Draws the Maker controls and leaves the board viewport open for the scene.
// The same layout rectangle is shared by rendering and board hit testing.
class MakerView {
public:
    [[nodiscard]] static MakerLayout layout(Vec2 viewport, float scale = 1.0f);
    [[nodiscard]] static UiRect sceneViewport(UiRect board, Vec2 viewport);
    [[nodiscard]] static MakerLayout playtestLayout(
        Vec2 viewport,
        float scale = 1.0f);
    [[nodiscard]] bool focusTileSearch();
    // Returns true when the platform should refresh its text input target.
    [[nodiscard]] bool handleTileSearchPress(
        UiContext& ui,
        Vec2 position,
        bool extendSelection);
    void blurTileSearch();
    void hideTileGuide()
    {
        tileGuideOpen_ = false;
        tileGuideProgress_ = 0.0f;
    }
    [[nodiscard]] bool tileSearchFocused() const { return searchFocused_; }
    [[nodiscard]] UiTextEdit* activeTextEdit()
    {
        return searchFocused_ ? &searchEdit_ : nullptr;
    }
    [[nodiscard]] UiRect textCaret() const { return textCaret_; }

    [[nodiscard]] MakerViewAction draw(
        UiContext& ui,
        const MakerLayout& layout,
        const MakerViewState& state,
        const MakerViewInput& input = {});
    [[nodiscard]] bool toolbarOverflowOpen() const
    {
        return toolbarOverflowOpen_;
    }
    bool closeToolbarOverflow();
    [[nodiscard]] bool variationMenuOpen() const
    {
        return variationTile_.has_value() || variationDecoration_.has_value();
    }
    bool closeVariationMenu();
    [[nodiscard]] MakerCommand drawPlaytest(
        UiContext& ui,
        const MakerLayout& layout,
        bool solved,
        std::string_view returnLabel = tr(MakerText::ReturnToMaker),
        std::string_view hint = {});
    void beginHelp();
    [[nodiscard]] bool drawHelp(
        UiContext& ui,
        Vec2 viewport,
        float scale,
        const InputBindings& bindings,
        const MakerViewInput& input = {});
    void beginCameraDialog();
    [[nodiscard]] MakerCameraDialogAction drawCameraDialog(
        UiContext& ui,
        const MakerLayout& layout,
        const MakerCameraDialogState& state,
        const MakerViewInput& input = {});
    void beginElevatorPlacement();
    [[nodiscard]] MakerElevatorPlacementAction drawElevatorPlacement(
        UiContext& ui,
        const MakerLayout& layout,
        const MakerElevatorPlacementState& state,
        const MakerViewInput& input = {});
    void beginOverworldMap();
    void chooseRestoreSlot(OverworldScreenId screen);
    // Back cancels a pending move or deletion before closing the overview.
    [[nodiscard]] bool cancelOverworldMapAction();
    [[nodiscard]] MakerOverworldMapAction drawOverworldMap(
        UiContext& ui,
        Vec2 viewport,
        float scale,
        const MakerOverworldMapState& state,
        const MakerViewInput& input = {});

    void beginDraftDialog(
        MakerDraftDialogMode mode,
        std::string_view initialName = {});
    void beginResizeBoardDialog(uint32_t width, uint32_t height);
    void beginPuzzleTileFilter();
    [[nodiscard]] bool closePuzzleTileFilter();
    // The bounds chosen in the Resize Board panel.
    [[nodiscard]] BoardResize boardResize() const;
    void resumeBoardSizeDialog();
    [[nodiscard]] MakerDraftDialogAction drawDraftDialog(
        UiContext& ui,
        Vec2 viewport,
        float scale,
        const MakerDraftDialogState& state,
        const MakerViewInput& input = {});
    [[nodiscard]] MakerDraftDialogAction submitDraftName() const;
    [[nodiscard]] bool focusDraftSearch();
    [[nodiscard]] bool handleDraftNamePress(
        UiContext& ui,
        Vec2 position,
        bool extendSelection);
    [[nodiscard]] bool draftNameFocused() const
    {
        return draftUsesPicker_ ? draftPicker_.searchFocused()
                                : draftNameFocused_;
    }
    [[nodiscard]] UiTextEdit* activeDraftNameEdit()
    {
        return draftUsesPicker_ ? draftPicker_.activeTextEdit()
            : draftNameFocused_ ? &draftNameEdit_
                                : nullptr;
    }
    [[nodiscard]] UiRect draftNameCaret() const
    {
        return draftUsesPicker_ ? draftPicker_.caret() : draftNameCaret_;
    }
    void blurDraftName();

private:
    void drawPuzzleTileFilter(
        UiContext& ui,
        const UiDialogLayout& layout,
        std::span<const MakerPuzzleRow> puzzles,
        const MakerViewInput& input,
        const UiSearchPickerInput& pickerInput);
    static void drawChrome(UiContext& ui, const MakerLayout& layout);
    struct MapMove {
        OverworldScreenId screen;
        OverworldSlot origin;
    };

    void drawPaletteHeader(
        UiContext& ui,
        const MakerLayout& layout,
        const MakerViewInput& input,
        bool guideOnly);
    [[nodiscard]] MakerViewAction drawEditorControls(
        UiContext& ui,
        const MakerLayout& layout,
        const MakerViewState& state,
        const MakerViewInput& input);
    [[nodiscard]] MakerViewAction drawToolbarOverflow(
        UiContext& ui,
        const MakerLayout& layout,
        const MakerViewState& state,
        const MakerViewInput& input);
    [[nodiscard]] MakerViewAction drawVariationMenu(
        UiContext& ui,
        const MakerLayout& layout,
        const MakerViewState& state,
        const MakerViewInput& input);

    UiScroll paletteScroll_;
    bool tileGuideOpen_ = false;
    float tileGuideProgress_ = 0.0f;
    using PaletteSections = std::array<bool, 10>;
    PaletteSections collapsedPaletteSections_ {};
    PaletteSections collapsedSearchSections_ {};
    std::array<float, std::tuple_size_v<PaletteSections>> paletteCollapseProgress_ {};
    UiScroll linkScroll_;
    UiScroll helpScroll_;
    UiScroll layerScroll_;
    UiScroll tilePropertyScroll_;
    UiScroll levelPropertyScroll_;
    std::optional<GridPosition3> inspectedCell_;
    std::size_t inspectionFocus_ = 0;
    UiScroll groundPaintScroll_;
    UiScroll meshDecorationScroll_;
    UiScroll tileDecorationScroll_;
    std::optional<std::size_t> inspectedTileDecoration_;
    UiScroll problemsScroll_;
    UiScroll toolbarOverflowScroll_;
    UiControlId toolbarOverflowFocus_ = 0;
    bool toolbarOverflowOpen_ = false;
    std::optional<TileType> variationTile_;
    std::optional<TileDecorations::Style> variationDecoration_;
    UiRect variationAnchor_;
    UiControlId variationFocus_ = 0;
    UiScroll variationScroll_;
    UiControlId focus_ = 0;
    UiControlId cameraDialogFocus_ = 0;
    UiControlId elevatorFocus_ = 0;
    int elevatorPage_ = -1;
    UiControlId overworldMapFocus_ = 0;
    std::optional<MapMove> overworldMapMove_;
    std::optional<OverworldScreenId> overworldMapDelete_;
    std::optional<OverworldScreenId> overworldMapRestore_;
    Vec2 palettePointer_;
    bool paletteKeyboardFocus_ = false;
    UiTextField searchField_;
    UiTextEdit searchEdit_ { 128 };
    std::string renderedQuery_;
    bool renderedOverworld_ = false;
    UiRect searchBounds_;
    UiRect searchHitBounds_;
    UiRect textCaret_;
    float searchTextSize_ = 0.0f;
    bool searchFocused_ = false;
    bool searchPressHandled_ = false;
    UiTextField draftNameField_;
    UiTextEdit draftNameEdit_ { 256 };
    UiRect draftNameBounds_;
    UiRect draftNameCaret_;
    float draftNameTextSize_ = 0.0f;
    bool draftNameFocused_ = false;
    bool draftNamePressHandled_ = false;
    MakerDraftDialogMode draftMode_ = MakerDraftDialogMode::Save;
    bool draftUsesPicker_ = false;
    UiControlId draftDialogFocus_ = 0;
    UiSearchPicker draftPicker_;
    // Save the puzzle list's query, tab and scroll position while editing its filter.
    std::optional<UiSearchPicker> savedPuzzlePicker_;
    MakerPuzzleTiles puzzleTileFilter_;
    MakerPuzzleTiles pendingTileFilter_;
    uint32_t draftWidth_ = 0;
    uint32_t draftHeight_ = 0;
    uint32_t resizeOriginalWidth_ = 0;
    uint32_t resizeOriginalHeight_ = 0;
    BoardResizeSide resizeColumns_ = BoardResizeSide::End;
    BoardResizeSide resizeRows_ = BoardResizeSide::End;
};

} // namespace sokoban
