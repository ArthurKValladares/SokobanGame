#include "engine/MakerControllerParts.hpp"

#include "engine/LinkColors.hpp"
#include "engine/Log.hpp"
#include "engine/MakerPuzzleTiles.hpp"
#include "engine/text/MakerText.hpp"
#include "engine/ui/MakerElevatorShaft.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

// What takes over the workspace while it is open: help, the overworld map, the
// tile graph, the colour, mood and camera dialogs, and choosing an elevator's
// stop. The dialogs about drafts are in MakerControllerDrafts.cpp.
namespace sokoban {

using namespace makerController;

bool MakerController::drawModal(WorkspaceFrame& frame)
{
    // Handled around the workspace layout in drawWorkspace.
    if (makerOptions_) return true;
    if (overworldMapOpen_ && !draftDialog_)
        drawOverworldMap(frame);
    else if (tileGraphOpen_ && !draftDialog_)
        drawTileGraph(frame);
    else if (helpOpen_)
        drawHelp(frame);
    else if (colorDialog_)
        drawColorDialog(frame);
    else if (moodDialog_)
        drawMoodDialog(frame);
    else if (cameraDialog_)
        drawCameraDialog(frame);
    else if (draftDialog_)
        drawDraftDialog(frame);
    else
        return false;
    return true;
}

void MakerController::drawHelp(const WorkspaceFrame& frame)
{
    MakerViewInput input = frame.viewInput;
    addNavigationKeys(input.navigation, navigationKeys_, ArrowKeys::Vertical);
    const bool closed = view_.drawHelp(
        ui_, frame.viewport, frame.scale, input_.bindings(), input);
    if (!closed && !input_.actionPressed(InputAction::MenuBack)) return;
    helpOpen_ = false;
    ui_.cancelPointerInteraction();
    queueSound(UiSound::Back);
}

void MakerController::closeOverworldMap()
{
    overworldMapOpen_ = false;
    ui_.cancelPointerInteraction();
}

void MakerController::drawOverworldMap(const WorkspaceFrame& frame)
{
    auto& maker = *session_;
    MakerViewInput input = frame.viewInput;
    input.interactive = true;
    addNavigationKeys(input.navigation, navigationKeys_, ArrowKeys::All);
    const auto action = view_.drawOverworldMap(
        ui_,
        frame.viewport,
        frame.scale,
        {
            .screens = maker.overworldLayout().screens,
            .activeScreen = maker.currentScreenId(),
            .canUndo = maker.canUndo(),
            .canRedo = maker.canRedo(),
            .status = maker.status(),
        },
        input);
    using Command = MakerOverworldMapAction::Command;
    bool changed = false;
    switch (action.command) {
    case Command::None:
        return;
    case Command::Close:
        closeOverworldMap();
        queueSound(UiSound::Back);
        return;
    case Command::Jump:
        changed = maker.currentScreenId() != action.screen &&
            maker.selectOverworldScreen(action.screen);
        break;
    case Command::Move:
        changed = maker.moveOverworldScreen(action.screen, action.slot);
        break;
    case Command::Delete:
        changed = maker.deleteOverworldScreen(action.screen);
        break;
    case Command::BrowseArchive:
        openDraftDialog(MakerDraftDialogMode::ArchivedScreens);
        return;
    case Command::Restore:
        changed = restoreScreen(action.screen, action.slot);
        break;
    case Command::Undo:
        changed = maker.undo();
        break;
    case Command::Redo:
        changed = maker.redo();
        break;
    }
    if (changed) resetViewportFraming();
}

void MakerController::openTileGraph()
{
    refreshSavedPuzzles();
    const auto ids = currentOverworldPuzzleIds();
    std::vector<MakerTileGraph::Puzzle> puzzles;
    puzzles.reserve(ids.size());
    std::size_t unreadable = 0;
    for (const auto& saved : savedPuzzles_) {
        if (!ids.contains(saved.id)) continue;
        try {
            // The puzzle that is open counts as it is on its board.
            const bool working =
                puzzleSession_ && puzzleSession_->draftId() == saved.id;
            puzzles.push_back(
                { saved.id,
                  saved.name,
                  makerPuzzleTiles(
                      working ? puzzleSession_->editor().definition()
                              : draftStore_.loadById(saved.id)) });
        } catch (const std::exception& error) {
            ++unreadable;
            log::warning(log::Category::Persistence)
                << "Could not read tiles for Maker puzzle " << saved.id << ": "
                << error.what();
        }
    }
    interruptEditing();
    areaDragAnchor_.reset();
    tileGraph_.open(std::move(puzzles), unreadable);
    tileGraphOpen_ = true;
}

void MakerController::closeTileGraph()
{
    tileGraphOpen_ = false;
    ui_.cancelPointerInteraction();
}

void MakerController::drawTileGraph(const WorkspaceFrame& frame)
{
    MakerViewInput input = frame.viewInput;
    input.interactive = true;
    input.primaryReleaseClicks = frame.input.pointer.primaryReleaseClicks;
    addNavigationKeys(input.navigation, navigationKeys_, ArrowKeys::All);
    const auto action = tileGraph_.draw(
        ui_, frame.viewport, frame.scale, campaignName(), input);
    switch (action.command) {
    case MakerTileGraphAction::Command::None:
        break;
    case MakerTileGraphAction::Command::Close:
        closeTileGraph();
        queueSound(UiSound::Back);
        break;
    case MakerTileGraphAction::Command::Load:
        loadTileGraphPuzzle(std::string(action.puzzle), false);
        break;
    }
}

void MakerController::loadTileGraphPuzzle(
    const std::string& id,
    bool discardEdits)
{
    if (!puzzleSession_) puzzleSession_.emplace();
    auto& maker = *puzzleSession_;
    const bool open = maker.draftId() == id;
    if (!open) {
        const auto saved = draftStore_.findPuzzleById(id);
        if (saved && maker.hasUnsavedChanges() && !discardEdits) {
            openDraftDialog(MakerDraftDialogMode::Discard, saved->name);
            draftDialog_->savedPuzzleId = id;
            draftDialog_->overTileGraph = true;
            return;
        }
        const bool loaded =
            saved && maker.loadDraft(draftStore_, saved->name, id);
        if (!loaded) {
            if (draftDialog_) closeDraftDialog();
            tileGraph_.setError(
                saved ? maker.status()
                      : tr(MakerText::ThisSavedPuzzleIsNoLonger));
            queueSound(UiSound::Error);
            return;
        }
    }
    if (draftDialog_) closeDraftDialog();
    closeTileGraph();
    // Both of these may ask about an autosave, so nothing closes a dialog
    // after them.
    if (session_ != &maker) toggleOverworld();
    if (!open) boardReplaced();
}

bool MakerController::restoreScreen(
    OverworldScreenId screen,
    OverworldSlot slot)
{
    auto& maker = *session_;
    bool restored = false;
    std::string failure;
    try {
        if (maker.hasLocalArchivedScreen(screen)) {
            restored = maker.restoreOverworldScreen(screen, slot);
        } else {
            const auto root = repositoryPublishRoot();
            if (root.empty())
                throw std::runtime_error(
                    "The repository archive is unavailable.");
            restored = maker.restoreOverworldScreen(
                campaignLibrary_.loadArchivedOverworldScreen(root, screen),
                slot);
        }
        if (!restored) failure = maker.status();
    } catch (const std::exception& error) {
        failure = error.what();
    }
    view_.beginOverworldMap();
    if (restored) {
        queueSound(UiSound::Confirm);
    } else {
        openDraftDialog(
            MakerDraftDialogMode::ArchivedScreens,
            trf(MakerText::ScreenNumber, { { "number", screen } }),
            trf(MakerText::CouldNotRestoreScreen,
                { { "screen", screen }, { "reason", failure } }));
    }
    return restored;
}

void MakerController::openColorDialog(
    ColorDialog::Target target,
    Vec3 color,
    std::string_view title)
{
    interruptEditing();
    colorPicker_.open(color, title);
    colorDialog_ = ColorDialog { .target = target, .initial = color };
}

void MakerController::closeColorDialog()
{
    host_.blurTextInput();
    ui_.cancelPointerInteraction();
    colorDialog_.reset();
}

bool MakerController::handleColorTextResult(
    const SDL_Event& event,
    SdlTextInputResult result)
{
    if (const auto tab = tabPress(event, result)) {
        if (colorPicker_.textFocused()) colorPicker_.submitText();
        colorPicker_.endAdjustment();
        if (!colorPicker_.textFocused()) colorDialog_->tabNavigation = *tab;
        host_.refreshTextInput();
        return true;
    }
    if (result == SdlTextInputResult::Submit) {
        colorPicker_.submitText();
        host_.refreshTextInput();
    } else if (leftWithEscape(event, result)) {
        colorDialog_->cancelRequested = true;
    } else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        host_.blurTextInput();
        colorPicker_.endAdjustment();
    }
    return result != SdlTextInputResult::Ignored;
}

void MakerController::drawColorDialog(const WorkspaceFrame& frame)
{
    auto navigation = frame.viewInput.navigation;
    const auto tab = std::exchange(colorDialog_->tabNavigation, {});
    if (tab.previous || tab.next) navigation = tab;
    const bool gamepad = input_.activeDevice() == ActiveInputDevice::Gamepad;
    const auto pressed = [&](InputAction action,
                             GameplayLoop::ButtonState key) {
        return static_cast<int>(
            gamepad ? input_.actionPressed(action) : key.pressed);
    };
    UiColorPickerAction action;
    {
        const UiContext::PlainStyle plain(ui_);
        action = colorPicker_.draw(
            ui_,
            frame.viewport,
            frame.scale,
            {
                .navigation = navigation,
                .extendTextSelection = frame.viewInput.extendTextSelection,
                .horizontalStep =
                    pressed(InputAction::MoveRight, navigationKeys_.right) -
                    pressed(InputAction::MoveLeft, navigationKeys_.left),
                .verticalStep = pressed(InputAction::MoveUp, navigationKeys_.up) -
                    pressed(InputAction::MoveDown, navigationKeys_.down),
            });
    }
    using Command = UiColorPickerAction::Command;
    if (colorDialog_->cancelRequested || action.command == Command::Cancel) {
        closeColorDialog();
        queueSound(UiSound::Back);
    } else if (action.command == Command::Apply) {
        if (const auto error = applyColor(action.color)) {
            colorPicker_.setError(*error);
            queueSound(UiSound::Error);
        } else {
            closeColorDialog();
            queueSound(UiSound::Confirm);
        }
    } else if (
        action.command == Command::CopyHex &&
        !SDL_SetClipboardText(action.hex.c_str())) {
        colorPicker_.setError(tr(MakerText::CouldNotCopyTheColorTo));
        queueSound(UiSound::Error);
    }
}

std::optional<std::string_view> MakerController::applyColor(Vec3 color)
{
    auto& maker = *session_;
    const auto& target = colorDialog_->target;
    if (std::holds_alternative<ColorDialog::BrushRock>(target)) {
        maker.setSelectedGroundRock(
            { maker.editor().selectedGroundRock().body, color });
        return std::nullopt;
    }
    if (const auto* light = std::get_if<ColorDialog::MeshLight>(&target))
        return applyMeshLightColor(light->decoration, color);
    if (const auto* map = std::get_if<ColorDialog::GroundMap>(&target)) {
        const auto& maps = maker.editor().groundSplats();
        if (map->index < maps.size()) {
            auto edited = maps[map->index];
            edited.color = color;
            if (edited == maps[map->index] ||
                maker.updateGroundSplat(map->index, edited)) {
                return std::nullopt;
            }
        }
        return maker.status();
    }
    if (maker.selectedLinkEndpoint() != std::get<LinkEndpoint>(target))
        return tr(MakerText::TheSelectedGroupIsUnavailable);
    if (linkColors::same(color, colorDialog_->initial) ||
        maker.recolorSelectedLinkGroup(color)) {
        return std::nullopt;
    }
    return maker.status().empty()
        ? tr(MakerText::TheSelectedGroupIsUnavailable)
        : maker.status();
}

void MakerController::openMoodDialog(const MakerLevelPropertyPanel& panel)
{
    interruptEditing();
    auto source = panel.lighting;
    if (panel.linkedMood) source.customMood = *panel.linkedMood;
    const auto palette = panel.hasBoardLighting
        ? source.palette()
        : presentationSettings_.lightingPalette();
    moodDialog_.emplace(source, palette);
}

void MakerController::drawMoodDialog(const WorkspaceFrame& frame)
{
    const bool focused = moodDialog_->nameFocused();
    const auto action = moodDialog_->draw(
        ui_,
        frame.layout.palette,
        frame.viewport,
        frame.scale,
        frame.viewInput.navigation,
        frame.viewInput.extendTextSelection,
        moodLibrary_.entries());
    if (action == MakerMoodDialog::Action::None) {
        if (focused != moodDialog_->nameFocused()) host_.refreshTextInput();
        return;
    }
    const bool save = action == MakerMoodDialog::Action::Save;
    if (save) {
        if (const auto error = saveMood()) {
            moodDialog_->setError(*error);
            queueSound(UiSound::Error);
            return;
        }
    }
    host_.blurTextInput();
    ui_.cancelPointerInteraction();
    moodDialog_.reset();
    queueSound(save ? UiSound::Confirm : UiSound::Back);
}

std::optional<std::string_view> MakerController::saveMood()
{
    auto named = moodDialog_->namedMood();
    if (!NamedLightingMood::validName(named.name)) {
        const bool reserved =
            std::ranges::any_of(lightingMoods, [&](LightingMood preset) {
                return sameLightingMoodName(
                    named.name, lightingMoodName(preset));
            });
        return tr(
            reserved ? MakerText::PresetNamesAreReservedChooseAnother
                     : MakerText::AvoidControlCharactersAndSpacesAt);
    }
    if (!moodLibrary_.save(named)) return moodLibrary_.status();
    // A board that already has this mood follows the library.
    const auto& current = session_->editor().lighting();
    if (!current || !current->customMood ||
        !sameLightingMoodName(current->customMood->name, named.name)) {
        auto lighting = moodDialog_->preview();
        lighting.customMood = named;
        (void)session_->setLighting(lighting);
    }
    return std::nullopt;
}

void MakerController::openCameraDialog(
    const std::optional<MakerSession::Region>& area)
{
    interruptEditing();
    const PuzzleEditor& editor = session_->editor();
    view_.beginCameraDialog();
    cameraDialog_ = CameraDialog { .angles = editor.cameraAngles(),
                                   .zoom = editor.zoom() };
    if (area && !session_->overworld()) {
        // An area is picked on one layer; keep every layer in the frame.
        BoardZoom zoom = editor.automaticZoom();
        zoom.cell.x = area->min.x;
        zoom.cell.y = area->min.y;
        zoom.width = static_cast<uint32_t>(area->max.x - area->min.x + 1);
        zoom.height = static_cast<uint32_t>(area->max.y - area->min.y + 1);
        cameraDialog_->selectionZoom = zoom;
    }
}

void MakerController::closeCameraDialog()
{
    detachedCamera_.attach(host_.window());
    cameraDialog_.reset();
    viewport_.reset();
    hover_.reset();
    ui_.cancelPointerInteraction();
}

void MakerController::drawCameraDialog(const WorkspaceFrame& frame)
{
    // The panel is a dialog itself, so canPick is never set while it is open.
    const bool canDetach = frame.projectionReady && !frame.navigating && host_.sceneCamera()->valid;
    const bool captured = detachedCamera_.capturingMouse();
    MakerViewInput input = frame.viewInput;
    if (captured) input.navigation = {};
    const auto action = view_.drawCameraDialog(
        ui_,
        frame.layout,
        {
            .angles = cameraDialog_->angles,
            .defaults = CameraAngles {},
            .detached = detachedCamera_.active(),
            .canDetach = canDetach,
            .mouseCaptured = captured,
            .canZoom = !session_->overworld(),
            .zoom = cameraDialog_->zoom,
            .automaticZoom = session_->editor().automaticZoom(),
            .selectionZoom = cameraDialog_->selectionZoom,
        },
        input);
    using Command = MakerCameraDialogAction::Command;
    if (input_.actionPressed(InputAction::MenuBack)) {
        if (captured)
            detachedCamera_.releaseMouse(host_.window());
        else if (detachedCamera_.active())
            detachedCamera_.attach(host_.window());
        else
            closeCameraDialog();
        queueSound(UiSound::Back);
        return;
    }
    cameraDialog_->angles = action.angles;
    cameraDialog_->zoom = action.zoom;
    switch (action.command) {
    case Command::None:
        break;
    case Command::Cancel:
        closeCameraDialog();
        queueSound(UiSound::Back);
        break;
    case Command::Apply:
        (void)session_->setCameraAngles(action.angles);
        // Come back to the view the panel was showing.
        if (session_->setZoom(action.zoom)) viewportCamera_.resetFraming();
        closeCameraDialog();
        queueSound(UiSound::Confirm);
        break;
    case Command::ToggleDetached:
        if (detachedCamera_.active())
            detachedCamera_.attach(host_.window());
        else if (canDetach) {
            const MakerSceneCamera camera = *host_.sceneCamera();
            detachedCamera_.detach(
                camera.position,
                camera.forward,
                camera.verticalFovDegrees,
                camera.right);
        }
        ui_.cancelPointerInteraction();
        break;
    case Command::ResetPose:
        detachedCamera_.resetPose();
        break;
    }
}

void MakerController::beginElevatorPlacement(GridPosition3 cell, int otherLayer)
{
    interruptEditing();
    clearBoardCursor();
    elevatorPlacement_ = ElevatorPlacement { cell, { cell.z, otherLayer } };
    view_.beginElevatorPlacement();
    queueSound(UiSound::Navigate);
}

void MakerController::drawElevatorPlacement(const WorkspaceFrame& frame)
{
    const auto& placement = *elevatorPlacement_;
    const auto depth = session_->editor().documentDepth();
    std::span<const std::optional<Vec2>> layers;
    if (frame.projectionReady) {
        layers = projectMakerElevatorShaft(
            ui_.frameArena(),
            placement.cell,
            depth,
            frame.scene,
            [this, &frame](Vec3 point) {
                return host_.projectToScene(point, frame.scene);
            },
            nearPlane(host_, detachedCamera_));
    }
    MakerViewInput input {
        .wheelY = frame.input.pointer.wheel.y,
        .wheelPosition = frame.wheelPosition,
        .navigation = frame.input.maker,
    };
    addNavigationKeys(input.navigation, navigationKeys_, ArrowKeys::All);
    const auto action = view_.drawElevatorPlacement(
        ui_,
        frame.layout,
        {
            .scene = frame.scene,
            .cell = placement.cell,
            .layerCount = depth,
            .projectedLayers = layers,
            .selectedLayer = placement.stops[1],
            .error = placement.error,
        },
        input);
    if (action.command != MakerElevatorPlacementAction::Command::None)
        applyElevatorPlacement(action);
}

void MakerController::applyElevatorPlacement(
    const MakerElevatorPlacementAction& action)
{
    using Command = MakerElevatorPlacementAction::Command;
    auto& maker = *session_;
    auto& placement = *elevatorPlacement_;
    placement.error.clear();
    if (action.command == Command::ChooseLayer) {
        if (action.layer < 0 || action.layer == placement.cell.z ||
            !std::cmp_less(action.layer, maker.editor().documentDepth())) {
            return;
        }
        placement.stops[1] = action.layer;
        queueSound(UiSound::Adjust);
        return;
    }
    const bool apply = action.command == Command::Apply;
    // A route that stays as it was is refused without a reason.
    if (apply &&
        !maker.setElevatorRoute(
            placement.cell, { placement.stops[0], placement.stops[1] }) &&
        !maker.status().empty()) {
        placement.error = maker.status();
        queueSound(UiSound::Error);
        return;
    }
    elevatorPlacement_.reset();
    ui_.cancelPointerInteraction();
    queueSound(apply ? UiSound::Confirm : UiSound::Back);
}

} // namespace sokoban
