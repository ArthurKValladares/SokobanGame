#pragma once

#include "engine/BoardLighting.hpp"
#include "engine/BoardResize.hpp"
#include "engine/BoardWater.hpp"
#include "engine/BoardWeather.hpp"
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
#include "engine/ui/UiTextInput.hpp"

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

namespace makerView {
class Toolbar;
struct PaletteSplit;
}

struct MakerLayout {
    UiRect toolbar;
    UiRect palette;
    UiRect board;
    UiRect footer;
    float scale = 1.0f;
    // Where solutions are recorded, a puzzle has a button to play its own.
    bool solutionButton = false;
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
inline constexpr std::size_t makerPanelCount = static_cast<std::size_t>(MakerPanel::TileDecorations) + 1;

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
    bool showBrushOptions = false;
    SplatBrush brush;
    // A stroke of the brush, as SplatBrushPreview has it.
    std::span<const float> stroke;
};

struct MakerGroundPaintAction {
    enum class Command : uint8_t {
        SelectMap, AddMap, RemoveMap, RenameMap, EditColor, ChooseTexture,
        NewMask, ToggleAssignments, ToggleColors, ToggleMask, SaveMask,
        UndoStroke, SetBrush, EditBrushValue, ToggleBrushOptions
    };
    Command command = Command::SelectMap;
    // For EditBrushValue, a SplatBrushField.
    std::size_t index = 0;
    SplatBrush brush;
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
    std::optional<bool> gateLifts;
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
    std::optional<BoardWeather> weather;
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
    std::function<RenderTexture(std::string_view)> groundTexture;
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
    PlaySolution,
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
    ToggleGateLifts,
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
    TileUsage,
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
    SetWeather,
    // Of a solution that is shown.
    PlayOrPauseSolution,
    StepSolutionBack,
    StepSolutionForward,
    ShowSolutionStart,
    ShowSolutionEnd,
    ShowSolutionMove,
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
    std::optional<BoardWeather> weather;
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
    // Its number in the default campaign, for a puzzle that is in it.
    std::optional<PuzzleId> number {};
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

// One axis of the board in the dialogs that ask for its size.
struct MakerBoardLength {
    uint32_t value = 0;
    // What a resize starts from, and the side that gains or loses tiles.
    uint32_t original = 0;
    BoardResizeSide side = BoardResizeSide::End;
};

// The solution that is shown on the board.
struct MakerTimeline {
    // A key for each move, as MoveScript has them.
    std::string_view moves;
    std::size_t made = 0;
    bool playing = false;
};

struct MakerPlaytestState {
    bool solved = false;
    std::string_view title = tr(MakerText::TestPlay);
    std::string_view hint;
    std::string_view returnLabel = tr(MakerText::ReturnToMaker);
    // Needs a layout that has room for it.
    std::optional<MakerTimeline> timeline;
};

struct MakerPlaytestAction {
    MakerCommand command = MakerCommand::None;
    // How many moves ShowSolutionMove asks for.
    std::size_t made = 0;
};

// Draws the Maker controls and leaves the board viewport open for the scene.
// The same layout rectangle is shared by rendering and board hit testing.
class MakerView {
public:
    [[nodiscard]] static MakerLayout layout(
        Vec2 viewport, float scale = 1.0f, bool solutionButton = false);
    [[nodiscard]] static UiRect sceneViewport(UiRect board, Vec2 viewport);
    // The footer is where a timeline goes, if there is one.
    [[nodiscard]] static MakerLayout playtestLayout(
        Vec2 viewport,
        float scale = 1.0f,
        bool timeline = false);
    [[nodiscard]] bool focusTileSearch();
    // Returns true when the platform should refresh its text input target.
    [[nodiscard]] bool handleTileSearchPress(
        UiContext& ui,
        Vec2 position,
        bool extendSelection)
    {
        return search_.handlePress(ui, position, extendSelection);
    }
    void blurTileSearch() { search_.blur(); }
    void hideTileGuide()
    {
        tileGuideOpen_ = false;
        tileGuideProgress_ = 0.0f;
    }
    [[nodiscard]] bool tileSearchFocused() const { return search_.focused(); }
    [[nodiscard]] UiTextEdit* activeTextEdit() { return search_.activeEdit(); }
    [[nodiscard]] UiRect textCaret() const { return search_.caret(); }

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
        return variations_.tile || variations_.decoration;
    }
    bool closeVariationMenu();
    [[nodiscard]] MakerPlaytestAction drawPlaytest(
        UiContext& ui,
        const MakerLayout& layout,
        const MakerPlaytestState& state);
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

    // The dialogs that list things to choose from under a search field.
    [[nodiscard]] static bool isPicker(MakerDraftDialogMode mode);
    // With `resumeSearch` a list of puzzles opens with the search, tile filter
    // and scroll offset that it was last closed with.
    void beginDraftDialog(
        MakerDraftDialogMode mode,
        std::string_view initialName = {},
        bool resumeSearch = false);
    void beginResizeBoardDialog(uint32_t width, uint32_t height);
    void beginPuzzleTileFilter();
    [[nodiscard]] bool closePuzzleTileFilter();
    [[nodiscard]] bool filtersPuzzleTiles() const { return puzzleTileFilter_.tiles.any(); }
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
    [[nodiscard]] bool draftNameFocused() const;
    [[nodiscard]] UiTextEdit* activeDraftNameEdit();
    [[nodiscard]] UiRect draftNameCaret() const;
    void blurDraftName();

private:
    using Toolbar = makerView::Toolbar;
    using PaletteSplit = makerView::PaletteSplit;

    struct MapMove {
        OverworldScreenId screen;
        OverworldSlot origin;
    };
    // At most one of the three is under way.
    struct OverworldMapDialog {
        std::optional<MapMove> moving;
        std::optional<OverworldScreenId> deleting;
        std::optional<OverworldScreenId> restoring;
        UiControlId focus = 0;
    };
    // Open while it has a tile or a decoration, of which it lists the variants.
    struct VariationMenu {
        std::optional<TileType> tile;
        std::optional<TileDecorations::Style> decoration;
        UiRect anchor;
        UiControlId focus = 0;
        UiScroll scroll;
    };

    [[nodiscard]] MakerViewAction drawEditorControls(
        UiContext& ui,
        const MakerLayout& workspace,
        const MakerViewState& state,
        const MakerViewInput& input);
    void followInspection(const MakerViewState& state);
    [[nodiscard]] MakerViewAction drawSidePanel(
        UiContext& ui,
        const MakerLayout& layout,
        const MakerViewState& state,
        const MakerViewInput& input,
        const Toolbar& toolbar);
    [[nodiscard]] UiScroll& panelScroll(MakerPanel panel)
    {
        return panelScrolls_[static_cast<std::size_t>(panel)];
    }

    [[nodiscard]] PaletteSplit advancePaletteSplit(
        const MakerLayout& layout,
        const MakerAreaViewState& area,
        float dt);
    void drawPaletteHeader(
        UiContext& ui,
        const MakerLayout& layout,
        const MakerViewInput& input,
        bool guideOnly);
    [[nodiscard]] MakerViewAction drawPalette(
        UiContext& ui,
        const MakerLayout& layout,
        const MakerViewState& state,
        const MakerViewInput& input,
        Toolbar& toolbar,
        const PaletteSplit& split);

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

    [[nodiscard]] MakerDraftDialogAction drawCampaignsDialog(
        UiContext& ui,
        Vec2 viewport,
        float scale,
        const MakerDraftDialogState& state,
        const MakerViewInput& input);
    [[nodiscard]] MakerDraftDialogAction drawPickerDialog(
        UiContext& ui,
        Vec2 viewport,
        float scale,
        const MakerDraftDialogState& state,
        const MakerViewInput& input);
    void drawPuzzleTileFilter(
        UiContext& ui,
        const UiDialogLayout& layout,
        std::span<const MakerPuzzleRow> puzzles,
        const MakerViewInput& input,
        const UiSearchPickerInput& pickerInput);
    // The dialogs that ask for a name, a size or an answer.
    [[nodiscard]] MakerDraftDialogAction drawFormDialog(
        UiContext& ui,
        Vec2 viewport,
        float scale,
        const MakerDraftDialogState& state,
        const MakerViewInput& input);
    [[nodiscard]] bool usesDraftPicker() const;
    // The control that has the focus while the name is typed.
    [[nodiscard]] UiControlId draftNameId() const;

    UiControlId focus_ = 0;
    // The palette has its own, and lends its place here to the link inspector.
    std::array<UiScroll, makerPanelCount> panelScrolls_;
    std::optional<GridPosition3> inspectedCell_;
    std::size_t inspectionFocus_ = 0;
    std::optional<std::size_t> inspectedTileDecoration_;

    using PaletteSections = std::array<bool, 10>;
    UiTextInput search_ { 128 };
    // What the list was last built for.
    std::string renderedQuery_;
    bool renderedOverworld_ = false;
    UiScroll paletteScroll_;
    PaletteSections collapsedPaletteSections_ {};
    PaletteSections collapsedSearchSections_ {};
    std::array<float, std::tuple_size_v<PaletteSections>> paletteCollapseProgress_ {};
    Vec2 palettePointer_;
    bool paletteKeyboardFocus_ = false;
    bool tileGuideOpen_ = false;
    float tileGuideProgress_ = 0.0f;
    VariationMenu variations_;

    bool toolbarOverflowOpen_ = false;
    UiControlId toolbarOverflowFocus_ = 0;
    UiScroll toolbarOverflowScroll_;

    UiScroll helpScroll_;
    UiControlId cameraDialogFocus_ = 0;
    UiControlId elevatorFocus_ = 0;
    int elevatorPage_ = -1;
    OverworldMapDialog overworldMap_;

    MakerDraftDialogMode draftMode_ = MakerDraftDialogMode::Save;
    UiControlId draftDialogFocus_ = 0;
    UiTextInput draftName_ { 256 };
    MakerBoardLength draftWidth_;
    MakerBoardLength draftHeight_;
    UiSearchPicker draftPicker_;
    // Save the puzzle list's query, tab and scroll position while editing its filter.
    std::optional<UiSearchPicker> savedPuzzlePicker_;
    MakerPuzzleTileFilter puzzleTileFilter_;
    MakerPuzzleTileFilter pendingTileFilter_;
    // What resumeSearch goes back to, and whether the open dialog is to be kept
    // there.
    struct PuzzleSearch {
        UiSearchPicker picker;
        MakerPuzzleTileFilter filter;
    };
    std::optional<PuzzleSearch> lastPuzzleSearch_;
    bool keepsPuzzleSearch_ = false;
};

} // namespace sokoban
