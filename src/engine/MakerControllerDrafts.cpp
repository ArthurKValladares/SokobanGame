#include "engine/MakerControllerParts.hpp"

#include "engine/Log.hpp"
#include "engine/MakerPuzzleTiles.hpp"
#include "engine/text/MakerText.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <exception>
#include <utility>

// The dialogs that ask about a draft or a part of the board: opening one,
// drawing it, and doing what was chosen in it. Those about campaigns, archived
// puzzles and autosaves hand their action on to the files of those.
namespace sokoban {

using namespace makerController;

namespace {

using Command = MakerDraftDialogAction::Command;
using Mode = MakerDraftDialogMode;

// A lectern's text as one line: a line break is written \n.
std::string lecternField(std::string_view text)
{
    std::string field;
    for (const char character : text) {
        switch (character) {
        case '\\':
            field += "\\\\";
            break;
        case '\n':
            field += "\\n";
            break;
        default:
            field += character;
            break;
        }
    }
    return field;
}

std::string lecternText(std::string_view field)
{
    std::string text;
    for (std::size_t i = 0; i < field.size(); ++i) {
        if (field[i] == '\\' && i + 1 < field.size()) {
            if (field[i + 1] == 'n') {
                text += '\n';
                ++i;
                continue;
            }
            if (field[i + 1] == '\\') ++i;
        }
        text += field[i];
    }
    return text;
}

// A list whose rows have buttons of their own beside them.
constexpr bool hasRowActions(Mode mode)
{
    return mode == Mode::Load || mode == Mode::ArchivedPuzzles ||
        mode == Mode::SelectorTarget;
}

// The fixed arrow keys that walk through a dialog. Nothing when even Enter is
// left to its text field.
std::optional<ArrowKeys> dialogArrowKeys(Mode mode, bool typing)
{
    if (MakerView::isPicker(mode)) return ArrowKeys::Vertical;
    switch (mode) {
    case Mode::Campaigns:
        return ArrowKeys::Vertical;
    case Mode::ConfirmRemoveCampaign:
    case Mode::ConfirmPurgePuzzle:
    case Mode::ConfirmPublishToRepository:
        return ArrowKeys::All;
    case Mode::NewCampaign:
        return typing ? std::nullopt : std::optional { ArrowKeys::All };
    case Mode::NewDraft:
    case Mode::DiscardNew:
    case Mode::ResizeBoard:
    case Mode::ConfirmCrop:
    case Mode::ConfirmDeleteLayer:
    case Mode::DeleteDraft:
    case Mode::RecoverAutosave:
    case Mode::DiscardAutosave:
        return ArrowKeys::None;
    default:
        return std::nullopt;
    }
}

} // namespace

void MakerController::openDraftDialog(
    MakerDraftDialogMode mode,
    std::string_view name,
    std::string errorMessage)
{
    DraftDialog dialog { .mode = mode, .pendingName = std::string(name) };
    if (isMakerDecorationPanel(panel_)) finishMeshDrag();
    try {
        fillDraftDialog(dialog);
    } catch (const std::exception& error) {
        dialog.error = error.what();
    }
    if (!errorMessage.empty()) dialog.error = std::move(errorMessage);
    interruptEditing();
    if (mode == Mode::ResizeBoard) {
        const auto& editor = session_->editor();
        view_.beginResizeBoardDialog(
            editor.documentWidth(), editor.documentHeight());
    } else {
        const bool puzzles = mode == Mode::Load && !session_->overworld();
        view_.beginDraftDialog(mode, dialog.pendingName, puzzles);
        if (view_.filtersPuzzleTiles()) readPuzzleTiles(dialog);
    }
    draftDialog_ = std::move(dialog);
    if (!handlingDraftAction_) {
        queueSound(
            draftDialog_->error.empty() ? UiSound::Navigate : UiSound::Error);
    }
}

// What a dialog lets the player choose from.
void MakerController::fillDraftDialog(DraftDialog& dialog)
{
    switch (dialog.mode) {
    case Mode::MeshModel:
        populateMeshModels(dialog);
        break;
    case Mode::GroundTexture:
        for (const auto& texture : assetManifest_.textures())
            dialog.names.push_back(texture.name);
        std::ranges::sort(dialog.names);
        break;
    case Mode::ArchivedPuzzles:
        populateArchivedPuzzles(dialog);
        break;
    case Mode::ArchivedScreens:
        refreshRepositoryScreenIds(*session_, campaign_, &dialog.error);
        dialog.archivedScreens = session_->archivedOverworldScreens();
        for (const auto id : dialog.archivedScreens) {
            dialog.names.push_back(
                trf(MakerText::ScreenNumber, { { "number", id } }));
        }
        break;
    case Mode::OpenCampaign:
        dialog.campaigns = campaignLibrary_.list();
        for (const auto& campaign : dialog.campaigns)
            dialog.names.push_back(campaign.name);
        break;
    case Mode::Load:
        if (session_->overworld())
            dialog.names = draftStore_.listOverworlds();
        else
            populatePuzzlePicker(dialog);
        break;
    case Mode::SelectorTarget:
        populatePuzzlePicker(dialog);
        break;
    default:
        break;
    }
}

void MakerController::closeDraftDialog()
{
    if (showsResizePreview(draftDialog_->mode)) viewport_.reset();
    host_.blurTextInput();
    ui_.cancelPointerInteraction();
    draftDialog_.reset();
}

// Closes the dialog once the session did what it asked, and otherwise shows
// why it did not.
void MakerController::finishDraftDialog(bool done)
{
    if (done)
        closeDraftDialog();
    else
        draftDialog_->error = session_->status();
}

void MakerController::saveWorkingDraft()
{
    auto& maker = *session_;
    maker.endStroke();
    if (!campaign_ || !maker.overworld()) {
        openDraftDialog(Mode::Save, maker.draftName());
        return;
    }
    // The overworld of a campaign has a name of its own.
    if (maker.saveDraft(draftStore_, "Overworld", true, &moodLibrary_) ==
        MakerSession::SaveDraftResult::Saved) {
        updateAutosave(maker, true);
    }
}

void MakerController::inspectBoardCell(GridPosition3 cell)
{
    auto& maker = *session_;
    if (maker.overworld() && !screenContains(maker.editor(), cell)) {
        if (const auto location = overworldCellAt(maker, cell);
            location && maker.selectOverworldScreen(location->screen)) {
            cell = location->local;
            resetViewportFraming();
        }
    }
    if (!maker.inspectTile(cell)) return;
    setPanel(MakerPanel::TileProperties);
    if (maker.puzzleSelectorAt(cell)) refreshSavedPuzzles();
}

bool MakerController::openSelectorTarget(GridPosition3 cell)
{
    const auto* selector = session_->puzzleSelectorAt(cell);
    if (!selector) return false;
    refreshSavedPuzzles();
    const auto* saved = savedPuzzle(selector->draftId, selector->draftName);
    const bool missing = (selector->draftId || selector->draftName) && !saved;
    const auto previousName = selector->draftName;
    const bool legacy = selector->target.has_value();
    openDraftDialog(
        Mode::SelectorTarget,
        saved ? std::string_view(saved->name) : std::string_view {});
    auto& dialog = *draftDialog_;
    dialog.itemCell = cell;
    dialog.legacySelectorTarget = legacy;
    dialog.missingSelectorTarget = missing;
    if (missing && previousName) dialog.pendingName = *previousName;
    return true;
}

void MakerController::openLecternText(GridPosition3 cell)
{
    const auto* lectern = session_->lecternAt(cell);
    if (!lectern) return;
    openDraftDialog(Mode::LecternText, lecternField(lectern->text));
    draftDialog_->itemCell = cell;
}

std::optional<bool> MakerController::handleDraftTextResult(
    const SDL_Event& event,
    SdlTextInputResult result)
{
    auto& dialog = *draftDialog_;
    // The only dialog with controls to walk through beside its name.
    if (dialog.mode == Mode::NewCampaign) {
        if (const auto tab = tabPress(event, result)) {
            dialog.keyboardNavigation = *tab;
            view_.blurDraftName();
            return true;
        }
    }
    if (result == SdlTextInputResult::Submit) {
        if (pickerOpen())
            dialog.keyboardNavigation.activate = true;
        else
            dialog.inputAction = view_.submitDraftName();
        return true;
    }
    if (leftWithEscape(event, result)) {
        dialog.inputAction = { .command = Command::Cancel };
        return true;
    }
    return std::nullopt;
}

MakerViewInput MakerController::draftDialogInput(const WorkspaceFrame& frame)
{
    auto& dialog = *draftDialog_;
    const bool typing = view_.draftNameFocused();
    MakerViewInput input = frame.viewInput;
    input.interactive = true;
    input.primaryReleaseClicks = frame.input.pointer.primaryReleaseClicks;
    auto& navigation = input.navigation;
    const auto pending = std::exchange(dialog.keyboardNavigation, {});
    navigation.previous |= pending.previous;
    navigation.next |= pending.next;
    navigation.activate |= pending.activate;
    if (hasRowActions(dialog.mode)) {
        const auto pressed = [this](InputAction action) {
            return static_cast<int>(input_.actionPressed(action));
        };
        if (input_.activeDevice() == ActiveInputDevice::Gamepad) {
            // Up and down go through the rows, left and right through the
            // buttons of one.
            navigation.previous = input_.actionPressed(InputAction::MoveUp);
            navigation.next = input_.actionPressed(InputAction::MoveDown);
            input.pickerRowActionStep =
                pressed(InputAction::MoveRight) - pressed(InputAction::MoveLeft);
        } else if (!typing) {
            input.pickerRowActionStep =
                static_cast<int>(navigationKeys_.right.pressed) -
                static_cast<int>(navigationKeys_.left.pressed);
        }
    }
    if (const auto arrows = dialogArrowKeys(dialog.mode, typing))
        addNavigationKeys(navigation, navigationKeys_, *arrows);
    return input;
}

void MakerController::drawDraftDialog(const WorkspaceFrame& frame)
{
    auto& dialog = *draftDialog_;
    const auto& loss = dialog.layerLoss;
    const auto input = draftDialogInput(frame);
    MakerDraftDialogState state {
        .mode = dialog.mode,
        .names = dialog.names,
        .error = dialog.error,
        .pendingName = dialog.pendingName,
        .removedTileCount = dialog.removedTileCount,
        .legacySelectorTarget = dialog.legacySelectorTarget,
        .layer = dialog.layer,
        .removedSelectorCount = loss.selectors,
        .removedDecorationCount = loss.decorations,
        .removedElevatorStopCount = loss.elevatorStops,
        .removesWaterLayer = loss.water,
        .overworld = session_->overworld(),
        .missingSelectorTarget = dialog.missingSelectorTarget,
        .campaignName = campaignName(),
        .campaignStatus = campaignStatus_,
        .bundledCampaign = campaign_ && campaign_->bundled,
        .canPublishToRepository =
            dialog.mode == Mode::Campaigns && !repositoryPublishRoot().empty(),
        .puzzles = dialog.puzzles,
        .archivedPuzzles = dialog.archivedPuzzles,
        .repositoryArchive = !dialog.repositoryPublishRoot.empty(),
        .groundField = dialog.groundField,
        .meshField = dialog.meshField,
    };
    if (showsResizePreview(dialog.mode))
        state.resizePreviewPanel = frame.layout.palette;
    if (dialog.mode == Mode::ConfirmRemoveCampaign) {
        state.bundledCampaign =
            dialog.campaignToRemove == CampaignLibrary::defaultId;
    }
    if (dialog.mode == Mode::ConfirmPurgePuzzle) {
        state.repositoryArchive =
            dialog.purgePuzzle && dialog.purgePuzzle->repositoryId.has_value();
    }
    if (const auto kind = dialog.recoveryKind) {
        const bool world = *kind == MakerRecoveryKind::Overworld;
        state.overworld = world;
        state.canRecoverAutosave = autosave(*kind).pending.has_value();
        state.otherAutosaveAvailable =
            autosave(world ? MakerRecoveryKind::Puzzle
                           : MakerRecoveryKind::Overworld)
                .unresolved();
    }
    const auto chosen = view_.drawDraftDialog(
        ui_, frame.viewport, frame.scale, state, input);
    // Dismiss after drawing the modal so the frame's pointer edges never
    // reach the board.
    const auto pending = std::exchange(dialog.inputAction, {});
    handleDraftDialogAction(
        pending.command != Command::None ? pending : chosen);
}

void MakerController::handleDraftDialogAction(
    const MakerDraftDialogAction& action)
{
    if (action.command == Command::None) return;
    const auto mode = draftDialog_->mode;
    const auto soundRevision = soundRevision_;
    handlingDraftAction_ = true;
    applyDraftDialogAction(action);
    handlingDraftAction_ = false;
    if (soundRevision_ != soundRevision) return;
    if (action.command == Command::Cancel) {
        queueSound(UiSound::Back);
    } else if (!draftDialog_) {
        queueSound(UiSound::Confirm);
    } else if (!draftDialog_->error.empty()) {
        queueSound(UiSound::Error);
    } else if (draftDialog_->mode != mode) {
        queueSound(UiSound::Navigate);
    }
}

void MakerController::applyDraftDialogAction(
    const MakerDraftDialogAction& action)
{
    if (action.command == Command::FilterPuzzleTiles) {
        beginPuzzleTileFilter();
        return;
    }
    if (action.command == Command::Cancel && view_.closePuzzleTileFilter()) {
        ui_.cancelPointerInteraction();
        return;
    }
    if (action.command == Command::BrowseArchivedPuzzles) {
        handlePuzzleArchiveAction(action);
        return;
    }
    switch (draftDialog_->mode) {
    case Mode::ArchivedPuzzles:
    case Mode::ConfirmPurgePuzzle:
        handlePuzzleArchiveAction(action);
        return;
    case Mode::ArchivedScreens:
        handleScreenArchiveAction(action);
        return;
    case Mode::Campaigns:
    case Mode::ConfirmPublishToRepository:
    case Mode::ConfirmRemoveCampaign:
    case Mode::RenameCampaign:
    case Mode::NewCampaign:
    case Mode::CampaignFromOverworld:
    case Mode::OpenCampaign:
        handleCampaignAction(action);
        return;
    case Mode::RecoverAutosave:
    case Mode::DiscardAutosave:
        handleRecoveryAction(action);
        return;
    default:
        break;
    }
    if (action.command == Command::Cancel) {
        cancelDraftDialog();
        return;
    }
    try {
        submitDraftDialog(action);
    } catch (const std::exception& error) {
        if (!draftDialog_) throw;
        draftDialog_->error = error.what();
    }
}

// Reads each saved board at most once per picker, and only on demand.
void MakerController::readPuzzleTiles(DraftDialog& dialog)
{
    if (std::exchange(dialog.puzzleTilesLoaded, true)) return;
    for (auto& puzzle : dialog.puzzles) {
        try {
            puzzle.tiles = makerPuzzleTiles(draftStore_.loadById(puzzle.id));
        } catch (const std::exception& error) {
            // Keep damaged drafts accessible in the unfiltered list.
            log::warning(log::Category::Persistence)
                << "Could not read tiles for Maker puzzle " << puzzle.id
                << ": " << error.what();
        }
    }
}

void MakerController::beginPuzzleTileFilter()
{
    readPuzzleTiles(*draftDialog_);
    view_.beginPuzzleTileFilter();
    ui_.cancelPointerInteraction();
    queueSound(UiSound::Navigate);
}

// A question asked on the way goes back to the dialog it came from.
void MakerController::cancelDraftDialog()
{
    auto& dialog = *draftDialog_;
    switch (dialog.mode) {
    case Mode::Overwrite:
        openDraftDialog(Mode::Save, dialog.pendingName);
        return;
    case Mode::Discard:
        if (dialog.overTileGraph) {
            closeDraftDialog();
            return;
        }
        [[fallthrough]];
    case Mode::RenameDraft:
    case Mode::DeleteDraft:
        openDraftDialog(Mode::Load, dialog.pendingName);
        return;
    case Mode::DiscardNew:
    case Mode::ConfirmCrop:
        dialog.mode = dialog.mode == Mode::DiscardNew ? Mode::NewDraft
                                                      : Mode::ResizeBoard;
        dialog.error.clear();
        view_.resumeBoardSizeDialog();
        ui_.cancelPointerInteraction();
        return;
    default:
        closeDraftDialog();
        return;
    }
}

void MakerController::submitDraftDialog(const MakerDraftDialogAction& action)
{
    switch (draftDialog_->mode) {
    case Mode::NewDraft:
    case Mode::DiscardNew:
        submitNewDraft(action.width, action.height);
        break;
    case Mode::Save:
    case Mode::Overwrite:
        submitSave(action.name);
        break;
    case Mode::Load:
        if (action.command == Command::Rename)
            openSavedDraftDialog(Mode::RenameDraft, action);
        else if (action.command == Command::Delete)
            openSavedDraftDialog(Mode::DeleteDraft, action);
        else
            submitLoad(action);
        break;
    case Mode::Discard:
        if (draftDialog_->overTileGraph)
            loadTileGraphPuzzle(
                std::string(*draftDialog_->savedPuzzleId), true);
        else
            submitLoad(action);
        break;
    case Mode::RenameDraft:
        renameSavedDraft(action.name);
        break;
    case Mode::DeleteDraft:
        deleteSavedDraft();
        break;
    case Mode::ResizeBoard:
    case Mode::ConfirmCrop:
        submitBoardResize();
        break;
    case Mode::ConfirmDeleteLayer:
        submitLayerDeletion();
        break;
    case Mode::NameLinkGroup:
    case Mode::RenameLinkGroup:
        submitLinkGroupName(action.name);
        break;
    case Mode::LecternText:
        submitLecternText(action.name);
        break;
    case Mode::SelectorTarget:
        submitSelectorTarget(action);
        break;
    case Mode::MeshModel:
    case Mode::MeshValue:
        submitMeshDialog(action.name);
        break;
    case Mode::GroundTexture:
    case Mode::GroundBrushValue:
    case Mode::RenameGroundMap:
        submitGroundPaintDialog(action.name);
        break;
    default:
        break;
    }
}

// Another board took the place of the one that was being edited.
void MakerController::boardReplaced()
{
    refreshRepositoryScreenIds(*session_, campaign_);
    updateAutosave(*session_, true);
    resetViewportFraming();
}

void MakerController::submitNewDraft(uint32_t width, uint32_t height)
{
    auto& maker = *session_;
    if (draftDialog_->mode == Mode::NewDraft && maker.hasUnsavedChanges()) {
        openDraftDialog(Mode::DiscardNew);
        return;
    }
    const bool created = maker.newDraft(width, height);
    if (created) boardReplaced();
    finishDraftDialog(created);
}

void MakerController::submitSave(std::string_view typedName)
{
    auto& maker = *session_;
    const auto& dialog = *draftDialog_;
    const bool confirmed = dialog.mode == Mode::Overwrite;
    const std::string_view name =
        confirmed ? std::string_view(dialog.pendingName) : typedName;
    const auto result = islandBaking(maker).saveDraft(
        draftStore_,
        name,
        confirmed || name == maker.draftName(),
        &moodLibrary_);
    if (result == MakerSession::SaveDraftResult::NameExists) {
        openDraftDialog(Mode::Overwrite, name);
        return;
    }
    const bool saved = result == MakerSession::SaveDraftResult::Saved;
    if (saved) {
        if (!maker.overworld()) refreshSavedPuzzles();
        updateAutosave(maker, true);
    }
    finishDraftDialog(saved);
}

void MakerController::submitLoad(const MakerDraftDialogAction& action)
{
    auto& maker = *session_;
    auto& dialog = *draftDialog_;
    const bool confirmed = dialog.mode == Mode::Discard;
    if (!confirmed) {
        if (!action.puzzleId.empty()) dialog.savedPuzzleId = action.puzzleId;
        if (maker.hasUnsavedChanges()) {
            const auto id = dialog.savedPuzzleId;
            openDraftDialog(Mode::Discard, action.name);
            draftDialog_->savedPuzzleId = id;
            return;
        }
    }
    const bool loaded = maker.loadDraft(
        draftStore_,
        confirmed ? dialog.pendingName : action.name,
        dialog.savedPuzzleId);
    if (loaded) boardReplaced();
    finishDraftDialog(loaded);
}

void MakerController::openSavedDraftDialog(
    MakerDraftDialogMode mode,
    const MakerDraftDialogAction& action)
{
    if (session_->overworld()) {
        openDraftDialog(mode, action.name);
        return;
    }
    const auto saved = draftStore_.findPuzzleById(action.puzzleId);
    if (!saved) {
        draftDialog_->error = tr(MakerText::ThisSavedPuzzleIsNoLonger);
        return;
    }
    openDraftDialog(mode, saved->name);
    draftDialog_->savedPuzzleId = saved->id;
}

void MakerController::renameSavedDraft(std::string_view typedName)
{
    auto& maker = *session_;
    const auto& dialog = *draftDialog_;
    std::string name(typedName);
    if (dialog.savedPuzzleId) {
        const auto saved = draftStore_.renamePuzzle(*dialog.savedPuzzleId, name);
        maker.updateSavedDraftName(saved.id, saved.name);
        name = saved.name;
    } else {
        draftStore_.renameOverworld(dialog.pendingName, name);
        maker.updateSavedOverworldName(dialog.pendingName, name);
    }
    returnToSavedDrafts(name);
}

void MakerController::deleteSavedDraft()
{
    const auto& dialog = *draftDialog_;
    if (dialog.savedPuzzleId)
        draftStore_.deletePuzzle(*dialog.savedPuzzleId);
    else
        draftStore_.deleteOverworld(dialog.pendingName);
    session_->detachDeletedDraft(dialog.pendingName, dialog.savedPuzzleId);
    returnToSavedDrafts({});
}

void MakerController::returnToSavedDrafts(std::string_view name)
{
    if (!session_->overworld()) refreshSavedPuzzles();
    updateAutosave(*session_, true);
    openDraftDialog(Mode::Load, name);
}

void MakerController::submitBoardResize()
{
    auto& maker = *session_;
    const bool confirmed = draftDialog_->mode == Mode::ConfirmCrop;
    const BoardResize board = view_.boardResize();
    if (!confirmed) {
        if (const auto removed = maker.resizeTileLossCount(board)) {
            openDraftDialog(Mode::ConfirmCrop);
            draftDialog_->removedTileCount = removed;
            return;
        }
    }
    const bool resized = maker.resizeDraft(
        board, confirmed, [this](std::string_view texture) {
            return host_.loadGroundMask(texture);
        });
    if (resized) {
        if (boardCursor_) boardCursor_ = *boardCursor_ - board.origin;
        resetViewportFraming();
    }
    finishDraftDialog(resized);
}

void MakerController::submitLayerDeletion()
{
    auto& maker = *session_;
    const bool deleted =
        draftDialog_->layer == maker.editor().activeLayer() &&
        maker.deleteLayer(true);
    if (deleted) {
        viewport_.reset();
        hover_.reset();
        areaDragAnchor_.reset();
    }
    finishDraftDialog(deleted);
}

void MakerController::submitLinkGroupName(const std::string& name)
{
    auto& maker = *session_;
    const auto& editor = maker.editor();
    bool named = false;
    if (draftDialog_->mode == Mode::NameLinkGroup) {
        named = maker.createSelectedLinkGroup(name);
    } else if (const auto endpoint = maker.selectedLinkEndpoint()) {
        if (const auto color = editor.linkEndpointColor(*endpoint)) {
            const auto kind = groupKind(endpoint->kind);
            named = editor.linkGroupName(kind, *color) == name ||
                maker.renameLinkGroup(kind, *color, name);
        }
    }
    finishDraftDialog(named);
    if (!named && draftDialog_->error.empty())
        draftDialog_->error = tr(MakerText::SelectALinkEndpointFirst);
}

void MakerController::submitLecternText(std::string_view field)
{
    const auto& dialog = *draftDialog_;
    finishDraftDialog(
        field == dialog.pendingName ||
        (dialog.itemCell &&
         session_->editLectern(*dialog.itemCell, lecternText(field))));
}

void MakerController::submitSelectorTarget(const MakerDraftDialogAction& action)
{
    auto& maker = *session_;
    const auto cell = draftDialog_->itemCell;
    const auto saved = action.puzzleId.empty()
        ? std::nullopt
        : draftStore_.findPuzzleById(action.puzzleId);
    if (!saved && !action.name.empty()) {
        draftDialog_->error = tr(MakerText::ThisSavedPuzzleIsNoLonger);
        return;
    }
    const auto name = saved ? std::optional { saved->name } : std::nullopt;
    const auto id = saved ? std::optional { saved->id } : std::nullopt;
    const auto* selector = cell ? maker.puzzleSelectorAt(*cell) : nullptr;
    const bool attached = selector && !selector->target &&
        selector->draftId == id && selector->draftName == name;
    finishDraftDialog(
        attached || (cell && maker.attachSelectorPuzzle(*cell, name, id)));
}

} // namespace sokoban
