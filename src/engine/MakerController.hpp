#pragma once

#include "engine/AnimationCatalog.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/BeamEffects.hpp"
#include "engine/CameraAngles.hpp"
#include "engine/CampaignLibrary.hpp"
#include "engine/DecorationGizmo.hpp"
#include "engine/DetachedCamera.hpp"
#include "engine/FrameArena.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/GroundGeometry.hpp"
#include "engine/Input.hpp"
#include "engine/InputRouter.hpp"
#include "engine/Puzzle.hpp"
#include "engine/PuzzleId.hpp"
#include "engine/MakerAutosaveWriter.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerPuzzleProgress.hpp"
#include "engine/MakerRecoveryStore.hpp"
#include "engine/MakerSession.hpp"
#include "engine/MakerViewportCamera.hpp"
#include "engine/Math.hpp"
#include "engine/MoodLibrary.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/ParticleSystem.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/PuzzleSelectorState.hpp"
#include "engine/SolutionStore.hpp"
#include "engine/SplatCanvas.hpp"
#include "engine/TurretParticleEffect.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/ui/LecternDialog.hpp"
#include "engine/ui/MakerMoodDialog.hpp"
#include "engine/ui/MakerOptions.hpp"
#include "engine/ui/MakerView.hpp"
#include "engine/ui/SdlTextInput.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiColorPicker.hpp"
#include "engine/ui/UiSound.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct SDL_Window;
union SDL_Event;

namespace sokoban {

// The camera of the scene the player currently sees.
struct MakerSceneCamera {
    Vec3 position {};
    Vec3 forward {};
    Vec3 right {};
    float verticalFovDegrees = 60.0f;
    bool valid = false;
};

// Everything the Maker needs from the application around it.
//
// The Maker edits a board that somebody else renders, in a window somebody
// else owns, beside a shell and a text-input service it shares with the
// options menu. This interface is that boundary. Application implements it
// with the renderer and the window; a test implements it with a few lines and
// can then drive whole Maker interactions without a window or a GPU.
class MakerHost {
public:
    // Scene queries, answered against the frame that is on screen. They
    // return nothing until a frame has been prepared.
    [[nodiscard]] virtual std::optional<MakerSceneCamera> sceneCamera() = 0;
    [[nodiscard]] virtual std::optional<GridPosition3> pickCell(
        Vec2 position,
        UiRect scene) = 0;
    [[nodiscard]] virtual std::optional<Vec3> pickGroundPoint(Vec2 position, UiRect scene) = 0;
    [[nodiscard]] virtual std::optional<std::size_t> pickMeshDecoration(Vec2 position, UiRect scene) = 0;
    [[nodiscard]] virtual std::optional<ImageData> loadGroundMask(std::string_view name) = 0;
    // Only portal apertures, including those on other visible screens.
    [[nodiscard]] virtual std::optional<GridPosition3> pickPortalCell(
        Vec2 position,
        UiRect scene) = 0;
    [[nodiscard]] virtual std::optional<GridPosition3> pickCellOnPlane(
        Vec2 position,
        UiRect scene,
        int layer) = 0;
    [[nodiscard]] virtual std::optional<Vec2> projectToScene(
        Vec3 worldPoint,
        UiRect scene) = 0;
    [[nodiscard]] virtual std::optional<UiRect> primaryPlayerBounds() = 0;
    [[nodiscard]] virtual bool boardAssetsLoading() = 0;
    [[nodiscard]] virtual RenderTexture tileThumbnail(TileType tile) = 0;
    [[nodiscard]] virtual RenderTexture rockThumbnail(GroundBodySet rock) = 0;
    // Developer builds can also register source meshes in the installed catalog.
    [[nodiscard]] virtual std::vector<std::filesystem::path> unregisteredDecorationMeshes() { return {}; }
    [[nodiscard]] virtual std::optional<std::string> registerDecorationMesh(const std::filesystem::path&) { return {}; }
    [[nodiscard]] virtual std::filesystem::path sourceCampaignPublishRoot() const { return {}; }
    virtual void publishSourceCampaign(const CampaignLibrary& library, const CampaignInfo& campaign,
        const std::filesystem::path& root)
    {
        library.publishToSource(campaign, root, library.shipped().contentRoot);
    }
    virtual void savePlaytestSolution(solution::SolveToStore solve) = 0;

    // The window. A host without one returns null and zero sizes.
    [[nodiscard]] virtual SDL_Window* window() = 0;
    [[nodiscard]] virtual Vec2 windowSize() = 0;
    [[nodiscard]] virtual Vec2 windowPixelSize() = 0;
    [[nodiscard]] virtual float displayScale() = 0;

    // The shell and the text-input service shared with the options menu.
    [[nodiscard]] virtual bool optionsOpen() = 0;
    virtual void saveMakerUiScale(int percent) = 0;
    virtual void requestBack() = 0;
    virtual void removeCampaign(std::string_view id) = 0;
    virtual void renameCampaign(std::string_view id, std::string_view name) = 0;
    [[nodiscard]] virtual bool textInputFocused() = 0;
    virtual void blurTextInput() = 0;
    // Re-reads which text field is focused after the Maker moved the focus.
    virtual void refreshTextInput() = 0;

    // Test Play borrows the game's simulation settings, assets and sound.
    virtual void configurePlaytest(
        GameplaySession& session,
        GameplayPresentation& presentation) = 0;
    virtual void ensurePuzzleAssets(const Puzzle& puzzleBoard) = 0;
    virtual void setAtmosphere(const Puzzle& puzzleBoard) = 0;
    virtual void restoreAtmosphere() = 0;
    virtual void drawLectern(
        LecternDialog& dialog,
        const Puzzle& puzzleBoard,
        GridPosition3 cell,
        Vec2 viewport) = 0;

protected:
    ~MakerHost() = default;
};

// What the Maker's editing frame needs from the game's own presentation.
struct MakerEditFrameEnvironment {
    const AnimationCatalog* animations = nullptr;
    float worldAnimationTimeSeconds = 0.0f;
    float animationTransitionTimeSeconds = 0.0f;
    std::function<PuzzleSelectorViewState(PuzzleId)> selectorState;
    GroundGeometryCache* groundGeometryCache = nullptr;
};

// The screen whose camera a Test Play of an overworld follows.
[[nodiscard]] OverworldScreenId makerPlaytestScreen(
    const OverworldMap& map,
    const GameState& state);
[[nodiscard]] CameraAngles makerPlaytestAngles(
    const Puzzle& puzzleBoard,
    const OverworldMap* world,
    const GameState& state);

// The Maker: its sessions, panels, dialogs, autosave, board cursor, viewport
// and Test Play state, and the frame that draws and drives them.
//
// Application owns one, forwards events and one draw call per frame, and
// answers MakerHost. Application drives Test Play and presents its effects,
// audio and render frame. Each board owns its simulation and solution capture.
class MakerController {
public:
    struct PlaytestBoard {
        Puzzle puzzle;
        GameplaySession session;
        GameplayPresentation presentation;
        GroundGeometryCache groundGeometry;
        ParticleSystem particles;
        TurretFlameSystem turretFlames;
        BeamEffectSystem beams;
        LecternDialog lecternDialog;
        std::optional<solution::SolveToStore> solutionCapture;
        bool solved = false;
    };
    // Playtest and Puzzle write their default constructors out rather than
    // leaving them implicit, for Clang. PlaytestBoard has a member
    // initializer, so until MakerController is complete Clang has no usable
    // implicit default constructor for a class that holds one; std::optional
    // asks before then, and the answer sticks - emplace() would not compile.
    struct Playtest {
        struct Puzzle {
            Puzzle() { }

            std::string id;
            PlaytestBoard board;
        };

        Playtest() { }

        PlaytestBoard board;
        std::optional<OverworldMap> overworld;
        std::optional<Puzzle> puzzle;
        std::unordered_map<uint32_t, MakerDraftStore::SavedPuzzle>
            selectorTargets;
        std::unordered_map<std::string, std::string> invalidPuzzles;
        MakerPuzzleProgress progress;

        PlaytestBoard& activeBoard() { return puzzle ? puzzle->board : board; }
        const PlaytestBoard& activeBoard() const
        {
            return puzzle ? puzzle->board : board;
        }
    };

    MakerController(
        MakerHost& host,
        UiContext& ui,
        InputState& input,
        const AssetManifest& assetManifest,
        const PresentationSettings& presentationSettings,
        const std::filesystem::path& saveDirectory,
        std::filesystem::path bundledCampaignRoot = {});

    MakerController(const MakerController&) = delete;
    MakerController& operator=(const MakerController&) = delete;

    // Shell commands.
    void open();
    void close();
    // Finish outstanding journal writes and release this campaign's workspace.
    void leaveCampaignForRemoval(std::string_view id);
    void campaignRenamed(std::string_view id, std::string_view name);
    // Reattaches the camera and writes both sessions' autosaves. Call before
    // the window goes away.
    void shutdown();

    [[nodiscard]] bool isOpen() const { return open_; }
    [[nodiscard]] bool hasSession() const { return session_ != nullptr; }
    [[nodiscard]] bool playing() const { return playtest_.has_value(); }
    // Open and not in Test Play.
    [[nodiscard]] bool editing() const { return open_ && !playtest_; }
    // Presentation feedback stays outside the editable document and autosaves.
    [[nodiscard]] UiSoundQueue::Sounds takeSounds()
    {
        return sounds_.takeSounds();
    }
    // A dialog, the help, the map or the toolbar overflow owns the input.
    [[nodiscard]] bool dialogOpen() const;
    [[nodiscard]] bool boardCursorFocused() const
    {
        return boardCursor_.has_value();
    }
    // The session being edited. Valid once the Maker has been opened.
    [[nodiscard]] MakerSession& session() { return *session_; }
    [[nodiscard]] const MakerSession& session() const { return *session_; }
    [[nodiscard]] MoodLibrary& moodLibrary() { return moodLibrary_; }
    [[nodiscard]] const MoodLibrary& moodLibrary() const
    {
        return moodLibrary_;
    }

    // One frame of the workspace: layout, picking, overlays, the view, the
    // command it returned and the pointer on the board. Positions stay in
    // physical pixels. userScale multiplies the native display/layout scale.
    void drawWorkspace(
        Vec2 viewport,
        const InputRouter::Frame& input,
        std::optional<Vec2> wheelPosition,
        float makerScale,
        float gameplayScale);
    // Queues the autosave of the session being edited when it is due.
    void updateAutosave();
    void updateDetachedCamera(float dt);
    // The scene of the board being edited, with hover, previews and the
    // viewport camera applied.
    [[nodiscard]] RenderFrameData buildEditFrame(
        const InputRouter::Frame& input,
        FrameArena& arena,
        const MakerEditFrameEnvironment& environment);

    // Events.
    [[nodiscard]] bool handleCameraEvent(const SDL_Event& event);
    void windowFocusLost();
    // Unwinds one level of Maker state for a Back press: a dialog, a pan, a
    // focused field, Test Play, the board cursor, a panel, a selection. False
    // when nothing was left to unwind, and the shell should take the press.
    [[nodiscard]] bool handleBack();
    void releaseCameraMouse();
    // Drops pending dialog input before the quit confirmation takes over.
    void prepareForQuitConfirmation();

    // The text fields the application's native text input serves while
    // editing() and the options menu is closed.
    [[nodiscard]] bool textFieldsAvailable() const
    {
        return !helpOpen_ && !makerOptions_ && !cameraDialog_ && !elevatorPlacement_;
    }
    [[nodiscard]] bool toolbarOverflowOpen() const
    {
        return view_.toolbarOverflowOpen();
    }
    [[nodiscard]] bool variationMenuOpen() const
    {
        return view_.variationMenuOpen();
    }
    [[nodiscard]] bool textFocused() const;
    void blurTextFields();
    [[nodiscard]] UiTextEdit* activeTextEdit();
    [[nodiscard]] UiRect textCaret() const;
    [[nodiscard]] bool handleTextPress(Vec2 position, bool extendSelection);
    // Ctrl+F: whether a search field can take focus now, the field it would
    // use, and the focus change itself.
    [[nodiscard]] bool searchShortcutAvailable() const;
    [[nodiscard]] UiTextEdit* searchTextEdit();
    [[nodiscard]] bool focusSearch();
    // Up and Down step a draft picker's rows while its search is empty.
    [[nodiscard]] bool handlePickerKey(const SDL_Event& event);
    // Applies the outcome of a native text event to a Maker dialog and
    // returns whether the event was consumed. Empty when no dialog claimed
    // it and the generic blur rules apply.
    [[nodiscard]] std::optional<bool> handleTextResult(
        const SDL_Event& event,
        SdlTextInputResult result);

    // Test Play.
    [[nodiscard]] Playtest* playtest()
    {
        return playtest_ ? &*playtest_ : nullptr;
    }
    [[nodiscard]] const Playtest* playtest() const
    {
        return playtest_ ? &*playtest_ : nullptr;
    }
    [[nodiscard]] bool tryEnterPlaytestSelector();
    [[nodiscard]] GameplayLoop::UpdateResult updatePlaytestGameplay(const GameplayLoop::InputFrame& input, float dt);
    [[nodiscard]] PuzzleSelectorStatus playtestSelectorStatus(
        const OverworldSelectorRuntime& selector) const;

private:
    struct WorkspaceFrame;
    struct AutosaveSlot {
        std::optional<MakerRecoverySnapshot> pending;
        std::optional<uint64_t> writtenRevision;
        // Requests handed to the writer whose results have not arrived.
        std::optional<uint64_t> queuedRevision;
        bool discardQueued = false;
        std::chrono::steady_clock::time_point nextAttempt;
        std::string loadError;
        bool journalPresent = false;
        bool writeError = false;

        [[nodiscard]] bool unresolved() const
        {
            return pending.has_value() || !loadError.empty();
        }
    };
    struct ProblemTarget {
        // Empty when the saved puzzle was missing at the last check.
        std::optional<MakerDraftStore::DraftVersion> version;
        bool playable = false;
        std::chrono::steady_clock::time_point checkedAt;
    };
    struct DraftDialog {
        MakerDraftDialogMode mode;
        std::vector<std::string> names;
        std::vector<MakerPuzzleRow> puzzles;
        bool puzzleTilesLoaded = false;
        std::vector<MakerArchivedPuzzleRow> archivedPuzzles;
        std::vector<OverworldScreenId> archivedScreens;
        MakerDraftDialogMode archiveOrigin = MakerDraftDialogMode::Load;
        std::optional<MakerArchivedPuzzleRow> purgePuzzle;
        std::vector<CampaignInfo> campaigns;
        std::unordered_map<std::string, std::filesystem::path> sourceMeshes;
        std::string campaignToRemove;
        std::filesystem::path repositoryPublishRoot;
        std::string pendingName;
        std::string error;
        MakerDraftDialogAction inputAction;
        std::size_t removedTileCount = 0;
        std::size_t groundField = 0;
        MakerMeshField meshField {};
        uint32_t layer = 0;
        MakerSession::LayerLoss layerLoss;
        std::optional<GridPosition3> itemCell;
        bool legacySelectorTarget = false;
        bool missingSelectorTarget = false;
        std::optional<std::string> savedPuzzleId;
        std::optional<MakerRecoveryKind> recoveryKind;
        UiNavigation keyboardNavigation;
    };
    struct ColorDialog {
        PuzzleEditor::LinkEndpoint endpoint;
        std::optional<std::size_t> groundMap;
        // The tint of the rock the brush places.
        bool groundRock = false;
        std::optional<std::size_t> meshLight;
        Vec3 initial;
        UiNavigation tabNavigation;
        bool cancelRequested = false;
    };
    struct CameraDialog {
        std::optional<CameraAngles> angles;
        std::optional<BoardZoom> zoom;
        // What the area selected when the panel opened would be framed at.
        std::optional<BoardZoom> selectionZoom;
    };
    struct ElevatorPlacement {
        GridPosition3 cell;
        std::array<int, 2> stops;
        std::string error;
    };

    // The workspace frame, in the order drawWorkspace runs it.
    void drawPlaytestWorkspace(
        Vec2 viewport,
        float scale,
        const InputRouter::Frame& input,
        float userScale);
    void drawEditingWorkspace(
        Vec2 viewport,
        float scale,
        const InputRouter::Frame& input,
        std::optional<Vec2> wheelPosition);
    void queueSound(UiSound sound);
    // False when the options menu owns the frame.
    [[nodiscard]] bool beginWorkspaceFrame(WorkspaceFrame& frame);
    void drawElevatorPlacement(const WorkspaceFrame& frame);
    void applyElevatorPlacement(const MakerElevatorPlacementAction& action);
    void resolveBoardCells(WorkspaceFrame& frame);
    void resolveAreaState(WorkspaceFrame& frame);
    void resolveHoverState(WorkspaceFrame& frame);
    void buildLinkOverlay(WorkspaceFrame& frame);
    void buildSelectorOverlay(WorkspaceFrame& frame);
    void buildInspectionMarkers(WorkspaceFrame& frame);
    void resolvePlacementHint(WorkspaceFrame& frame);
    void buildPropertyPanel(WorkspaceFrame& frame);
    void resolveFrameRegion(WorkspaceFrame& frame);
    void drawWorkspaceView(WorkspaceFrame& frame);
    // True when a modal drew and took the rest of the frame.
    [[nodiscard]] bool drawModal(WorkspaceFrame& frame);
    // True when the command ended the frame.
    [[nodiscard]] bool applyCommand(WorkspaceFrame& frame);
    void handleBoardPointer(WorkspaceFrame& frame);
    void handleGroundPaintAction(const MakerGroundPaintAction& action);
    void submitGroundPaintDialog(std::string_view value);
    void populateMeshModels(DraftDialog& dialog);
    void handleMeshDecorationAction(const MakerMeshDecorationAction& action);
    void submitMeshDialog(std::string_view value);
    void applyMeshLightColor(Vec3 color);
    void handleGroundPaintPointer(WorkspaceFrame& frame);
    void drawMeshGizmo(UiRect scene, bool canPick);
    void handleMeshPointer(UiRect scene, const InputRouter::Frame& input,
        std::optional<GridPosition3> cursorCell, bool canPick);
    void finishMeshDrag(bool commit = true);
    [[nodiscard]] std::optional<std::size_t> pickEditableMesh(Vec2 position, UiRect scene);
    void saveWorkingDraft();

    [[nodiscard]] std::optional<GridPosition3> pickBoardCell(
        const WorkspaceFrame& frame,
        Vec2 position);
    [[nodiscard]] std::optional<GridPosition3> pickAreaCell(
        const WorkspaceFrame& frame,
        Vec2 position);
    [[nodiscard]] std::optional<MakerAreaViewState::Outline> projectOutline(
        const WorkspaceFrame& frame,
        MakerSession::Region region,
        Vec4 color,
        float lift);
    [[nodiscard]] std::optional<GridPosition3> resolveHover(
        const WorkspaceFrame& frame);
    [[nodiscard]] std::string_view placementHint(
        const WorkspaceFrame& frame) const;
    void refreshLayerView();

    void toggleOverworld();
    // The overworld session, created with an empty overworld on first use.
    [[nodiscard]] MakerSession& ensureOverworldSession();
    void resetViewportFraming();
    [[nodiscard]] bool updateViewportNavigation(
        const InputRouter::PointerInput& pointer,
        UiRect scene,
        std::optional<Vec2> wheelPosition,
        bool enabled);
    // Where the board was drawn in the last frame, in scene pixels. Empty
    // until a frame has been built and projected.
    [[nodiscard]] std::optional<MakerViewportCamera::Footprint>
    projectedBoardFootprint(UiRect scene);
    void toggleBoardCursor(std::optional<GridPosition3> hovered);
    void clearBoardCursor();
    // The status line while the board cursor is focused: which controls move
    // it on the device in use, read from the saved bindings.
    [[nodiscard]] std::string_view boardCursorHint();
    std::optional<GridPosition3> updateBoardCursor(
        GridPosition direction,
        UiRect scene,
        bool projectionReady);
    void activateBoardCursor(
        GridPosition3 cell,
        const InputRouter::Frame& input);
    void drawOverworldMap(
        Vec2 viewport,
        float scale,
        const MakerViewInput& input);
    void closeOverworldMap();
    void setPanel(MakerPanel panel, bool feedback = true);
    void refreshProblems(bool force = false);
    [[nodiscard]] bool problemTargetPlayable(std::string_view name);
    void jumpToProblem(const MakerSession::Problem& problem);
    void inspectBoardCell(GridPosition3 cell);
    [[nodiscard]] bool openSelectorTarget(GridPosition3 cell);
    void openLecternText(GridPosition3 cell);
    void openDraftDialog(MakerDraftDialogMode mode, std::string_view name = {}, std::string error = {});
    void closeDraftDialog();
    void handleDraftDialogAction(const MakerDraftDialogAction& action);
    void applyDraftDialogAction(const MakerDraftDialogAction& action);
    void handleCampaignAction(const MakerDraftDialogAction& action);
    void handlePuzzleArchiveAction(const MakerDraftDialogAction& action);
    void confirmCampaignRemoval(std::string_view id, std::string_view name);
    void switchWorkspace(std::optional<CampaignInfo> campaign, bool promptForRecovery = true);
    void saveCampaignDrafts();
    [[nodiscard]] std::filesystem::path repositoryPublishRoot() const;
    void refreshRepositoryScreenIds(MakerSession& session, const std::optional<CampaignInfo>& campaign,
        std::string* error = nullptr) const;
    void readPuzzleCatalog();
    [[nodiscard]] std::unordered_set<std::string> currentOverworldPuzzleIds() const;
    void populatePuzzlePicker(DraftDialog& dialog);
    void refreshSavedPuzzles();
    [[nodiscard]] std::string_view selectorLabel(
        const Puzzle::PuzzleSelector* selector) const;
    void checkRecovery();
    void openRecovery(MakerRecoveryKind kind, bool confirmDiscard = false);
    void updateAutosave(MakerSession& maker, bool force = false);
    void applyAutosaveResults();
    [[nodiscard]] bool recoveryMatchesSaved(
        const MakerRecoverySnapshot& snapshot) const;
    void openColorDialog(
        PuzzleEditor::LinkEndpoint endpoint,
        Vec3 color,
        std::string_view groupName);
    void closeColorDialog();
    void drawColorDialog(
        Vec2 viewport,
        float scale,
        const MakerViewInput& input);
    void drawCameraDialog(
        const MakerLayout& layout,
        MakerViewInput input,
        bool canDetach);
    void closeCameraDialog();
    void initializePlaytestBoard(
        PlaytestBoard& board,
        Puzzle puzzleBoard,
        const OverworldMap* world);
    void startPlaytest();
    void endPlaytest();
    void exitPlaytestBoard();
    [[nodiscard]] const OverworldSelectorRuntime* currentPlaytestSelector()
        const;
    [[nodiscard]] const MakerDraftStore::SavedPuzzle* playtestTarget(
        const OverworldSelectorRuntime& selector) const;
    [[nodiscard]] std::optional<uint32_t> playtestPrerequisite(
        const OverworldSelectorRuntime& selector) const;
    [[nodiscard]] std::string_view playtestSelectorHint(
        const OverworldSelectorRuntime& selector) const;
    void drawPlaytestSelectorPrompt(UiRect scene, Vec2 viewport, float userScale);

    MakerHost& host_;
    UiContext& ui_;
    InputState& input_;
    const AssetManifest& assetManifest_;
    const PresentationSettings& presentationSettings_;

    MakerView view_;
    UiSoundQueue sounds_;
    uint64_t soundRevision_ = 0;
    bool handlingDraftAction_ = false;
    MakerPanel panel_ = MakerPanel::Palette;
    SplatCanvas::Brush groundBrush_;
    bool paintingGroundMask_ = false;
    DecorationGizmo meshGizmo_;
    std::optional<DecorationGizmo::Geometry> meshHandles_;
    std::optional<std::size_t> hoveredMesh_;
    bool meshScaleLocked_ = false;
    std::filesystem::path standaloneRoot_;
    CampaignLibrary campaignLibrary_;
    std::optional<CampaignInfo> campaign_;
    std::string campaignStatus_;
    MakerDraftStore draftStore_;
    MakerRecoveryStore recoveryStore_;
    MoodLibrary moodLibrary_;
    // Journal writes run on this writer's thread. Flush it before using
    // recoveryStore_ directly.
    std::optional<MakerAutosaveWriter> autosaveWriter_ { std::in_place,
                                                         recoveryStore_ };
    std::vector<MakerDraftStore::SavedPuzzle> savedPuzzles_;
    bool puzzleLibraryPrepared_ = false;
    std::vector<std::string> retiredPuzzleNames_;
    std::array<AutosaveSlot, 2> autosaves_;
    bool recoveryChecked_ = false;
    std::optional<MakerSession> puzzleSession_;
    std::optional<MakerSession> overworldSession_;
    MakerSession* session_ = nullptr;
    // The islands the puzzle on screen would be saved with, worked out
    // again whenever it changes, so the Maker shows what a save will keep.
    struct IslandPreview {
        const MakerSession* session = nullptr;
        uint64_t revision = 0;
        uint32_t seed = 0;
        std::vector<BackgroundIsland> islands;
    };
    IslandPreview islandPreview_;
    [[nodiscard]] std::span<const BackgroundIsland> previewedIslands(
        MakerSession& maker);
    // Gives a session the means to place its puzzle's islands when it
    // saves or test plays, and returns it.
    MakerSession& islandBaking(MakerSession& maker);
    std::vector<MakerSession::Problem> problems_;
    std::optional<MakerSession::Problem> problemFocus_;
    std::chrono::steady_clock::time_point problemsCheckedAt_;
    // The board problems_ were found on, and whether finding them asked about
    // saved puzzles, whose files can change without it.
    const MakerSession* problemsSession_ = nullptr;
    std::pair<uint64_t, uint64_t> problemsRevision_;
    std::string problemsLanguage_;
    bool problemsUseSaves_ = false;
    std::unordered_map<std::string, ProblemTarget> problemTargets_;
    std::optional<DraftDialog> draftDialog_;
    UiColorPicker colorPicker_;
    std::optional<ColorDialog> colorDialog_;
    std::optional<MakerMoodDialog> moodDialog_;
    // What a held slider in Level Properties shows. The board gets it when
    // the slider is let go, so one drag is one undo step.
    struct LevelDrag {
        const MakerSession* session = nullptr;
        uint64_t revision = 0;
        std::optional<BoardLighting> lighting;
        std::optional<BoardWater> water;
    };
    std::optional<LevelDrag> levelDrag_;
    void finishLevelDrag();
    std::optional<CameraDialog> cameraDialog_;
    std::optional<ElevatorPlacement> elevatorPlacement_;
    DetachedCamera detachedCamera_;
    std::optional<Playtest> playtest_;
    std::optional<UiRect> viewport_;
    MakerViewportCamera viewportCamera_;
    bool showScreenBoundaries_ = false;
    bool showDebugView_ = false;
    std::optional<Vec2> panPosition_;
    std::optional<GridPosition3> hover_;
    std::optional<GridPosition3> areaDragAnchor_;
    std::optional<GridPosition> boardCursor_;
    std::optional<GridPosition3> boardAreaAnchor_;
    GridPosition boardDirection_;
    std::chrono::steady_clock::time_point boardNextStep_;
    bool boardReveal_ = false;
    // Rebuilt only when the device or one of the four bindings changes, so a
    // focused cursor does not format the same line every frame.
    struct BoardCursorHint {
        std::optional<BindingDeviceClass> device;
        std::array<std::vector<InputBinding>, 4> bindings;
        std::string text;
    };
    BoardCursorHint boardCursorHint_;
    std::optional<RenderFrameData::CameraExtent> overworldCameraExtent_;
    // The cells of the last edit frame: the board, with the neighbours shown
    // around it in overworld mode. Panning and zooming keep part of this on
    // screen.
    struct BoardFootprint {
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;
    };
    std::optional<BoardFootprint> boardFootprint_;
    // The fixed arrow and Enter keys of the frame being drawn.
    InputRouter::NavigationKeys navigationKeys_;
    bool open_ = false;
    bool helpOpen_ = false;
    std::optional<MakerOptions> makerOptions_;
    bool overworldMapOpen_ = false;
};

} // namespace sokoban
