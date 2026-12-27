#include "engine/MakerControllerParts.hpp"

#include "engine/ui/MakerScreenBoundaries.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace sokoban {

using namespace makerController;

MakerController::MakerController(
    MakerHost& host,
    UiContext& ui,
    InputState& input,
    const AssetManifest& assetManifest,
    const PresentationSettings& presentationSettings,
    const std::filesystem::path& saveDirectory,
    std::filesystem::path bundledCampaignRoot)
    : host_(host)
    , ui_(ui)
    , input_(input)
    , assetManifest_(assetManifest)
    , presentationSettings_(presentationSettings)
    , standaloneRoot_(saveDirectory)
    , campaignLibrary_(saveDirectory, std::move(bundledCampaignRoot))
    , draftStore_(saveDirectory / "maker-drafts")
    , recoveryStore_(saveDirectory / "maker-recovery")
    , moodLibrary_(saveDirectory / "lighting-moods.json")
{
}

void MakerController::open()
{
    if (!puzzleSession_) puzzleSession_.emplace();
    if (!session_) session_ = &*puzzleSession_;
    open_ = true;
    puzzleLibraryPrepared_ = false;
    refreshSavedPuzzles();
    checkRecovery();
}

void MakerController::close()
{
    helpOpen_ = false;
    makerOptions_.reset();
    elevatorPlacement_.reset();
    if (overworldMapOpen_) closeOverworldMap();
    if (tileGraphOpen_) closeTileGraph();
    if (cameraDialog_) closeCameraDialog();
    if (playtest_) endPlaytest();
    if (draftDialog_) closeDraftDialog();
    if (colorDialog_) closeColorDialog();
    (void)view_.closeToolbarOverflow();
    (void)view_.closeVariationMenu();
    view_.hideTileGuide();
    clearBoardCursor();
    host_.blurTextInput();
    moodDialog_.reset();
    finishLevelDrag();
    session_->endStroke();
    if (panel_ == MakerPanel::GroundPaint || isMakerDecorationPanel(panel_))
        setPanel(MakerPanel::Palette, false);
    updateAutosave(*session_, true);
    session_->cancelMove();
    session_->clearTileInspection();
    panel_ = MakerPanel::Palette;
    open_ = false;
    viewport_.reset();
    panPosition_.reset();
    hover_.reset();
    areaDragAnchor_.reset();
}

void MakerController::shutdown()
{
    detachedCamera_.attach(host_.window());
    if (session_) session_->endStroke();
    if (puzzleSession_) updateAutosave(*puzzleSession_, true);
    if (overworldSession_) updateAutosave(*overworldSession_, true);
}

bool MakerController::modalOpen() const
{
    return draftDialog_ || colorDialog_ || moodDialog_ || helpOpen_ ||
        makerOptions_ || cameraDialog_ || elevatorPlacement_ ||
        overworldMapOpen_ || tileGraphOpen_;
}

bool MakerController::dialogOpen() const
{
    return modalOpen() || view_.toolbarOverflowOpen() ||
        view_.variationMenuOpen();
}

bool MakerController::pickerOpen() const
{
    return draftDialog_ && MakerView::isPicker(draftDialog_->mode);
}

void MakerController::interruptEditing()
{
    session_->endStroke();
    session_->cancelMove();
    host_.blurTextInput();
    ui_.cancelPointerInteraction();
    hover_.reset();
}

void MakerController::updateDetachedCamera(float dt)
{
    detachedCamera_.update(dt, input_);
}

void MakerController::windowFocusLost()
{
    panPosition_.reset();
    if (elevatorPlacement_) ui_.cancelPointerInteraction();
    (void)view_.closeVariationMenu();
    if (open_) {
        session_->endStroke();
        session_->cancelMove();
    }
}

bool MakerController::handleBack()
{
    const auto soundRevision = soundRevision_;
    switch (unwind()) {
    case Unwound::Nothing:
        return false;
    case Unwound::Later:
        return true;
    case Unwound::Now:
        break;
    }
    if (soundRevision_ == soundRevision) queueSound(UiSound::Back);
    return true;
}

MakerController::Unwound MakerController::unwind()
{
    // While the options menu is open the press is its own, apart from a
    // focused text field, which always gives up focus first.
    if (host_.optionsOpen()) {
        if (!host_.textInputFocused()) return Unwound::Nothing;
        host_.blurTextInput();
        return Unwound::Now;
    }
    if (makerOptions_) {
        makerOptions_->requestClose();
        return Unwound::Later;
    }
    // Help and the camera dialog read the press themselves while they draw.
    if (helpOpen_ || cameraDialog_) return Unwound::Later;
    if (elevatorPlacement_) {
        elevatorPlacement_.reset();
        ui_.cancelPointerInteraction();
        return Unwound::Now;
    }
    if (overworldMapOpen_ && !draftDialog_) {
        if (!view_.cancelOverworldMapAction()) closeOverworldMap();
        return Unwound::Now;
    }
    if (tileGraphOpen_ && !draftDialog_) {
        if (!tileGraph_.clearSelection()) closeTileGraph();
        return Unwound::Now;
    }
    if (panPosition_) {
        panPosition_.reset();
        return Unwound::Now;
    }
    if (colorDialog_) {
        colorDialog_->cancelRequested = true;
        return Unwound::Later;
    }
    if (moodDialog_) {
        moodDialog_->requestCancel();
        return Unwound::Later;
    }
    if (draftDialog_) {
        draftDialog_->inputAction = {
            .command = MakerDraftDialogAction::Command::Cancel
        };
        return Unwound::Later;
    }
    if (open_ && view_.closeVariationMenu()) {
        ui_.cancelPointerInteraction();
        hover_.reset();
        return Unwound::Now;
    }
    if (host_.textInputFocused()) {
        host_.blurTextInput();
        return Unwound::Now;
    }
    if (playtest_) {
        exitPlaytestBoard();
        return Unwound::Now;
    }
    return open_ ? unwindEditing() : Unwound::Nothing;
}

MakerController::Unwound MakerController::unwindEditing()
{
    if (meshGizmo_.dragging()) {
        finishMeshDrag(false);
        ui_.cancelPointerInteraction();
    } else if (view_.closeToolbarOverflow()) {
        ui_.cancelPointerInteraction();
    } else if (boardCursor_) {
        clearBoardCursor();
    } else if (panel_ != MakerPanel::Palette) {
        setPanel(MakerPanel::Palette, false);
    } else if (session_->selectedLinkEndpoint()) {
        session_->clearLinkSelection();
    } else if (session_->selectedPuzzleSelectorSource()) {
        session_->clearPuzzleSelectorSource();
    } else if (areaModeFor(session_->tool()) || session_->selection()) {
        if (session_->tool() == MakerSession::Tool::PasteArea) {
            session_->setTool(MakerSession::Tool::SelectArea);
        } else if (session_->selection()) {
            session_->clearSelection();
        } else {
            session_->setTool(MakerSession::Tool::Paint);
        }
        areaDragAnchor_.reset();
        ui_.cancelPointerInteraction();
    } else {
        return Unwound::Nothing;
    }
    return Unwound::Now;
}

void MakerController::releaseCameraMouse()
{
    detachedCamera_.releaseMouse(host_.window());
}

void MakerController::prepareForQuitConfirmation()
{
    finishMeshDrag();
    finishLevelDrag();
    if (makerOptions_) {
        makerOptions_.reset();
        ui_.cancelPointerInteraction();
    }
    if (elevatorPlacement_) ui_.cancelPointerInteraction();
    detachedCamera_.releaseMouse(host_.window());
    (void)view_.closeVariationMenu();
    if (draftDialog_) draftDialog_->inputAction = {};
    if (moodDialog_) moodDialog_->clearCancelRequest();
    if (colorDialog_) {
        colorDialog_->tabNavigation = {};
        colorDialog_->cancelRequested = false;
        colorPicker_.endAdjustment();
    }
}

bool MakerController::textFocused() const
{
    if (!textFieldsAvailable()) return false;
    if (colorDialog_) return colorPicker_.textFocused();
    if (moodDialog_) return moodDialog_->nameFocused();
    return draftDialog_ ? view_.draftNameFocused() : view_.tileSearchFocused();
}

void MakerController::blurTextFields()
{
    colorPicker_.blurText();
    if (moodDialog_) moodDialog_->blurName();
    view_.blurTileSearch();
    view_.blurDraftName();
}

UiTextEdit* MakerController::activeTextEdit()
{
    if (colorDialog_) return colorPicker_.activeTextEdit();
    if (moodDialog_) return moodDialog_->activeEdit();
    return draftDialog_ ? view_.activeDraftNameEdit() : view_.activeTextEdit();
}

UiRect MakerController::textCaret() const
{
    if (colorDialog_) return colorPicker_.textCaret();
    if (moodDialog_) return moodDialog_->caret();
    return draftDialog_ ? view_.draftNameCaret() : view_.textCaret();
}

bool MakerController::handleTextPress(Vec2 position, bool extendSelection)
{
    if (!textFieldsAvailable() || view_.variationMenuOpen()) return false;
    if (moodDialog_)
        return moodDialog_->handleTextPress(ui_, position, extendSelection);
    if (colorDialog_)
        return colorPicker_.handleTextPress(ui_, position, extendSelection);
    return draftDialog_
        ? view_.handleDraftNamePress(ui_, position, extendSelection)
        : view_.handleTileSearchPress(ui_, position, extendSelection);
}

bool MakerController::searchShortcutAvailable() const
{
    return textFieldsAvailable() && (!draftDialog_ || pickerOpen()) &&
        !colorDialog_ && !moodDialog_ && !view_.variationMenuOpen();
}

UiTextEdit* MakerController::searchTextEdit()
{
    return pickerOpen() ? view_.activeDraftNameEdit() : view_.activeTextEdit();
}

bool MakerController::focusSearch()
{
    if (view_.closeVariationMenu()) ui_.cancelPointerInteraction();
    if (!draftDialog_ && panel_ == MakerPanel::MeshDecorations) {
        openDraftDialog(
            MakerDraftDialogMode::MeshModel,
            session_->editor().selectedDecorationModel());
    }
    if (!draftDialog_ && panel_ == MakerPanel::TileDecorations)
        setPanel(MakerPanel::Palette, false);
    return pickerOpen() ? view_.focusDraftSearch() : view_.focusTileSearch();
}

bool MakerController::handlePickerKey(const SDL_Event& event)
{
    if (!pickerOpen() || event.type != SDL_EVENT_KEY_DOWN ||
        (event.key.key != SDLK_UP && event.key.key != SDLK_DOWN)) {
        return false;
    }
    const auto* edit = view_.activeDraftNameEdit();
    if (!edit || !edit->composition().text.empty()) return false;
    draftDialog_->keyboardNavigation.previous |= event.key.key == SDLK_UP;
    draftDialog_->keyboardNavigation.next |= event.key.key == SDLK_DOWN;
    return true;
}

std::optional<bool> MakerController::handleTextResult(
    const SDL_Event& event,
    SdlTextInputResult result)
{
    if (moodDialog_ &&
        (result == SdlTextInputResult::Submit ||
         result == SdlTextInputResult::Blur)) {
        moodDialog_->blurName();
        if (leftWithEscape(event, result)) moodDialog_->requestCancel();
        host_.refreshTextInput();
        return true;
    }
    if (colorDialog_) return handleColorTextResult(event, result);
    if (draftDialog_) return handleDraftTextResult(event, result);
    return std::nullopt;
}

bool MakerController::leftWithEscape(
    const SDL_Event& event,
    SdlTextInputResult result)
{
    return result == SdlTextInputResult::Blur &&
        event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE;
}

std::optional<UiNavigation> MakerController::tabPress(
    const SDL_Event& event,
    SdlTextInputResult result)
{
    if (event.type != SDL_EVENT_KEY_DOWN || event.key.repeat ||
        event.key.key != SDLK_TAB ||
        event.key.windowID != SDL_GetWindowID(host_.window()) ||
        result == SdlTextInputResult::Consumed) {
        return std::nullopt;
    }
    const bool previous = (event.key.mod & SDL_KMOD_SHIFT) != 0;
    return UiNavigation { .previous = previous, .next = !previous };
}

float MakerController::updateOptions(
    Vec2 viewport,
    const InputRouter::Frame& input,
    float displayScale,
    float makerScale)
{
    const int saved = static_cast<int>(std::lround(makerScale * 100.0f));
    const bool left = navigationKeys_.left.pressed ||
        input_.actionPressed(InputAction::MoveLeft);
    const bool right = navigationKeys_.right.pressed ||
        input_.actionPressed(InputAction::MoveRight);
    const UiNavigation navigation {
        .previous = navigationKeys_.up.pressed ||
            (input.maker.previous && !left),
        .next = navigationKeys_.down.pressed || (input.maker.next && !right),
        .activate = navigationKeys_.activatePressed || input.maker.activate,
    };
    makerOptions_->update(
        ui_,
        viewport,
        displayScale,
        saved,
        navigation,
        static_cast<int>(right) - static_cast<int>(left));
    const int preview = makerOptions_->percent();
    if (preview != saved && !makerOptions_->dragging()) {
        host_.saveMakerUiScale(preview);
        queueSound(UiSound::Adjust);
    }
    return static_cast<float>(preview) / 100.0f;
}

void MakerController::drawWorkspace(
    Vec2 viewport,
    const InputRouter::Frame& input,
    std::optional<Vec2> wheelPosition,
    float makerScale,
    float gameplayScale)
{
    if (viewport.x <= 0.0f || viewport.y <= 0.0f) return;
    navigationKeys_ = input.navigationKeys;
    const float displayScale = std::clamp(
        std::max(host_.displayScale(), viewport.y / 1080.0f), 1.0f, 3.0f);
    // The compact toolbar can overflow into More. Keep enough logical
    // height for a palette row even with the area-selection actions open.
    const float fit = std::min(viewport.x / 480.0f, viewport.y / 400.0f);
    const bool showOptions = makerOptions_ && !host_.optionsOpen();
    // Resolve the slider before laying out the board and toolbar so that
    // even a held pointer previews its new value on this frame.
    if (showOptions)
        makerScale = updateOptions(viewport, input, displayScale, makerScale);
    const float scale = std::min(displayScale * makerScale, fit);
    if (playtest_) {
        // The return toolbar belongs to Maker. Prompts match normal gameplay.
        drawPlaytestWorkspace(viewport, scale, input, gameplayScale);
        return;
    }
    const auto* editedSession = session_;
    const auto revision = session_->editRevision();
    const auto soundRevision = soundRevision_;
    drawEditingWorkspace(viewport, scale, input, wheelPosition);
    if (showOptions) {
        if (makerOptions_->closing() || input_.actionPressed(InputAction::MenuBack)) {
            makerOptions_.reset();
            ui_.cancelPointerInteraction();
            queueSound(UiSound::Back);
        } else {
            makerOptions_->draw(ui_, fit / displayScale);
        }
        return;
    }
    // Revisions commit once when a stroke ends. A held drag can cross many
    // cells and frames without flooding the queue. Save/load/playtest feedback
    // already describes its action, so it takes precedence over an edit tick.
    if (!host_.optionsOpen() && session_ == editedSession &&
        session_->editRevision() != revision &&
        soundRevision_ == soundRevision) {
        queueSound(UiSound::Adjust);
    }
}

void MakerController::queueSound(UiSound sound)
{
    sounds_.push(sound);
    ++soundRevision_;
}

void MakerController::drawEditingWorkspace(
    Vec2 viewport,
    float scale,
    const InputRouter::Frame& input,
    std::optional<Vec2> wheelPosition)
{
    WorkspaceFrame frame { .input = input,
                           .viewport = viewport,
                           .scale = scale,
                           .wheelPosition = wheelPosition,
                           .wiring = LinkPresentation(ui_.frameArena()) };
    if (!beginWorkspaceFrame(frame)) return;
    if (elevatorPlacement_) {
        drawElevatorPlacement(frame);
        return;
    }
    // What the pointer and the board cursor are over.
    resolveBoardCells(frame);
    resolveAreaState(frame);
    resolveHoverState(frame);
    // What the view shows on top of the board.
    buildLinkOverlay(frame);
    buildSelectorOverlay(frame);
    buildInspectionMarkers(frame);
    resolvePlacementHint(frame);
    buildPropertyPanel(frame);
    resolveFrameRegion(frame);
    if (isMakerDecorationPanel(panel_))
        drawMeshGizmo(frame.scene, frame.canPick);
    if (frame.groundPoint)
        drawGroundBrush(frame);
    if (showScreenBoundaries_ && session_->overworld() &&
        frame.projectionReady) {
        drawMakerScreenBoundaries(
            ui_,
            frame.scene,
            *session_,
            frame.scale,
            [this, &frame](Vec3 point) {
                return host_.projectToScene(point, frame.scene);
            },
            nearPlane(host_, detachedCamera_));
    }
    drawWorkspaceView(frame);
    // A modal is drawn after the view so this frame's pointer edges never
    // reach the board, and it takes the rest of the frame.
    if (drawModal(frame)) return;
    if (applyCommand(frame)) return;
    handleBoardPointer(frame);
}

bool MakerController::beginWorkspaceFrame(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    frame.layout = MakerView::layout(frame.viewport, frame.scale,
        host_.recordsSolutions() && !session_->overworld());
    frame.scene = MakerView::sceneViewport(frame.layout.board, frame.viewport);
    ui_.setSceneViewport(frame.scene);
    // The previous prepared frame has the projection used by the scene the
    // pointer actually sees. After a resize, wait for the new layout to draw.
    frame.projectionReady =
        viewport_ == frame.scene && host_.sceneCamera().has_value();
    viewport_ = frame.scene;

    if (!ui_.mouseDown() || host_.optionsOpen()) finishLevelDrag();
    if (host_.optionsOpen()) {
        finishMeshDrag();
        maker.endStroke();
        maker.cancelMove();
        detachedCamera_.releaseMouse(host_.window());
        hover_.reset();
        areaDragAnchor_.reset();
        panPosition_.reset();
        return false;
    }
    frame.modalOpen = modalOpen();
    frame.toolbarOverflowOpen = view_.toolbarOverflowOpen();
    frame.variationMenuOpen = view_.variationMenuOpen();
    frame.boardAvailable = !frame.modalOpen && !frame.toolbarOverflowOpen &&
        !frame.variationMenuOpen;
    frame.showingProblems = panel_ == MakerPanel::Problems;
    if (frame.showingProblems && !frame.modalOpen) refreshProblems();
    frame.navigating = updateViewportNavigation(
        frame.input.pointer,
        frame.scene,
        frame.wheelPosition,
        frame.boardAvailable);
    frame.canPick =
        frame.projectionReady && !frame.navigating && frame.boardAvailable;
    if (!frame.canPick) finishMeshDrag();
    if (frame.navigating) hover_.reset();
    frame.inspecting = isMakerPropertyPanel(panel_);
    return true;
}

void MakerController::drawWorkspaceView(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    frame.viewInput = MakerViewInput {
        .wheelY = frame.input.pointer.wheel.y,
        .wheelPosition = frame.wheelPosition,
        .navigation = frame.input.maker,
        .extendTextSelection = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0,
        .interactive = !frame.modalOpen && !frame.navigating,
        .tileThumbnail =
            [this](TileType tile) { return host_.tileThumbnail(tile); },
        .rockThumbnail =
            [this](GroundBodySet rock) { return host_.rockThumbnail(rock); },
        .groundTexture =
            [this](std::string_view name) { return assetManifest_.findTextureIdByName(name); },
    };
    if (frame.variationMenuOpen) {
        addNavigationKeys(
            frame.viewInput.navigation, navigationKeys_, ArrowKeys::All);
    }
    const bool overworld = maker.overworld();
    const bool onLayers = panel_ == MakerPanel::Layers;
    const auto hovered = frame.area.mode ? frame.areaHovered
        : frame.connecting || frame.ordering || frame.inspecting
        ? frame.hovered
        : hover_;
    MakerViewState state {
        .brush = frame.brush,
        .quarterTurns = editor.selectedTileQuarterTurns(),
        .layer = editor.activeLayer(),
        .layerCount = editor.documentDepth(),
        .erasing = !frame.inspecting &&
            maker.tool() == MakerSession::Tool::Erase,
        .canUndo = maker.canUndo(),
        .canRedo = maker.canRedo(),
        .hovered = hovered,
        .status = maker.status().empty() && host_.boardAssetsLoading()
            ? tr(MakerText::LoadingBoardAssets)
            : maker.status(),
        .draftName = maker.draftName(),
        .campaignName = campaignName(),
        .unsavedChanges = maker.hasUnsavedChanges(),
        .placementHint = placementHint(frame),
        .placementBlocked = !frame.placementError.empty() ||
            frame.pasteBlocked(),
        .linkLines = frame.wiring.lines,
        .linkMarkers = frame.wiring.markers,
        .linkViewport = frame.scene,
        .linkLayerIsolated = maker.linkLayerIsolated(),
        .layerLocked = editor.layerLocked(),
        .overworld = overworld,
        .showFullOverworld = maker.showFullOverworld(),
        .showScreenBoundaries = overworld && showScreenBoundaries_,
        .showDebugView = showDebugView_,
        .placingSelector = maker.placingSelector(),
        .area = frame.area,
        .panel = panel_,
        .layerPanel = {
            .waterLayer = editor.waterLayer(),
            .canAdd = onLayers && maker.canAddLayer(),
            .canDelete = onLayers && maker.canDeleteLayer(),
            .canSetWater = onLayers,
        },
        .tilePanel = frame.tilePanel,
        .levelPanel = frame.levelPanel,
        .topDown = viewportCamera_.topDown(),
        .canFrameSelection = frame.frameRegion.has_value(),
        .showViewportControls = !cameraDialog_ && !moodDialog_ &&
            !(draftDialog_ && showsResizePreview(draftDialog_->mode)),
        .problemMarker = frame.problemMarker,
        .boardCursorFocused = boardCursor_.has_value(),
        .boardCursorOutline = frame.cursorOutline,
        .randomTileVariation = maker.randomTileVariation(),
        .groundRock = editor.selectedGroundRock(),
        .groundPaint = {
            .maps = editor.groundSplats(),
            .selected = editor.selectedGroundSplatIndex().value_or(0),
            .assigning = editor.groundAssignmentPainting(),
            .showColors = editor.showGroundAssignmentColors(),
            .paintingMask = paintingGroundMask_,
            .showBrushOptions = groundBrushOptions_,
            .brush = groundBrush_,
            .stroke = paintingGroundMask_ && panel_ == MakerPanel::GroundPaint
                ? std::span<const float>(groundBrushPreview_.stroke(groundBrush_))
                : std::span<const float>(),
        },
        .meshDecorations = {
            .decorations = editor.decorations(),
            .selected = editor.selectedDecorationIndex(),
            .model = editor.selectedDecorationModel(),
            .placing = maker.placingMeshDecoration(),
            .lockScale = meshScaleLocked_,
            .gizmo = meshGizmo_.mode(),
        },
    };
    if (frame.boardTile != TileType::Air) state.boardTile = frame.boardTile;
    if (frame.connecting || frame.ordering)
        state.linkInspector = frame.wiring.inspector;
    if (overworld) {
        const OverworldSlot slot = maker.currentScreenSlot();
        state.overworldScreen = { slot.x, slot.y };
        state.hasMultipleOverworldScreens =
            maker.overworldLayout().screens.size() > 1;
    }
    if (frame.showingProblems) state.problems = problems_;
    if (frame.cursorCell) state.boardCursorHint = boardCursorHint();
    if (maker.placingTileDecoration())
        state.tileDecoration = editor.tileDecorationBrush();
    frame.action = view_.draw(ui_, frame.layout, state, frame.viewInput);
}

void MakerController::finishLevelDrag()
{
    if (!levelDrag_) return;
    const LevelDrag drag = *std::exchange(levelDrag_, std::nullopt);
    // An undo or another draft under the held slider leaves nothing to set.
    if (drag.session != session_ || drag.revision != session_->editRevision()) return;
    if (drag.lighting) (void)session_->setLighting(drag.lighting);
    if (drag.water) (void)session_->setWaterLook(drag.water);
    if (drag.weather) (void)session_->setWeather(drag.weather);
}

void MakerController::toggleOverworld()
{
    session_->endStroke();
    if (panel_ == MakerPanel::GroundPaint || isMakerDecorationPanel(panel_))
        setPanel(MakerPanel::Palette, false);
    updateAutosave(*session_, true);
    session_->cancelMove();
    session_->clearTileInspection();
    if (session_->overworld()) {
        session_ = &*puzzleSession_;
    } else {
        session_ = &ensureOverworldSession();
    }
    host_.blurTextInput();
    resetViewportFraming();
    ui_.cancelPointerInteraction();
    checkRecovery();
    queueSound(UiSound::Navigate);
}

MakerSession& MakerController::ensureOverworldSession()
{
    if (!overworldSession_) {
        // A new session edits a puzzle until it is given an overworld.
        overworldSession_.emplace();
        (void)overworldSession_->newOverworldDraft(9, 7);
    }
    return *overworldSession_;
}

void MakerController::resetViewportFraming()
{
    viewportCamera_.resetFraming();
    viewport_.reset();
    panPosition_.reset();
    hover_.reset();
    areaDragAnchor_.reset();
    boardAreaAnchor_.reset();
    boardReveal_ = boardCursor_.has_value();
    overworldCameraExtent_.reset();
    boardFootprint_.reset();
    problemFocus_.reset();
    problemsCheckedAt_ = {};
}

void MakerController::refreshLayerView()
{
    viewport_.reset();
    hover_.reset();
    areaDragAnchor_.reset();
    boardReveal_ = boardCursor_.has_value();
    ui_.cancelPointerInteraction();
}

void MakerController::setPanel(MakerPanel panel, bool feedback)
{
    if (panel_ == panel) return;
    (void)view_.closeVariationMenu();
    session_->endStroke();
    session_->cancelMove();
    if (panel_ == MakerPanel::TileProperties) session_->clearTileInspection();
    if (isMakerDecorationPanel(panel_)) {
        finishMeshDrag();
        session_->setTool(session_->tool());
    }
    if (panel_ == MakerPanel::GroundPaint) {
        session_->setGroundAssignmentPainting(false);
        session_->setShowGroundAssignmentColors(false);
        paintingGroundMask_ = false;
    }
    panel_ = panel;
    if (panel == MakerPanel::MeshDecorations) session_->enterMeshDecorationTool();
    if (panel == MakerPanel::TileDecorations) session_->enterTileDecorationTool();
    problemFocus_.reset();
    problemsCheckedAt_ = {};
    host_.blurTextInput();
    hover_.reset();
    areaDragAnchor_.reset();
    ui_.cancelPointerInteraction();
    if (feedback) queueSound(UiSound::Navigate);
}

} // namespace sokoban
