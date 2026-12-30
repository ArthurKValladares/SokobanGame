#include "engine/MakerControllerParts.hpp"

#include "engine/Log.hpp"
#include "engine/Lookup.hpp"
#include "engine/Puzzle.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

// The campaigns whose drafts the Maker works on, the saved puzzles they share,
// and the archives that deleted puzzles and screens go to.
namespace sokoban {

using namespace makerController;

namespace {

using Command = MakerDraftDialogAction::Command;
using Mode = MakerDraftDialogMode;

[[noreturn]] void fail(std::string_view reason)
{
    throw std::runtime_error(std::string(reason));
}

} // namespace

std::string_view MakerController::campaignName() const
{
    return campaign_ ? std::string_view(campaign_->name) : std::string_view {};
}

void MakerController::openCampaigns()
{
    campaignStatus_ = tr(
        campaign_                 ? MakerText::SaveCampaignForPlayMakesYour
            : session_->overworld() ? MakerText::CreateFromThisOverworldCopiesThe
                                    : MakerText::CreateACampaignOrOpenOne);
    openDraftDialog(Mode::Campaigns);
}

void MakerController::readPuzzleCatalog()
{
    if (!puzzleLibraryPrepared_) {
        campaignLibrary_.preparePuzzleLibrary();
        puzzleLibraryPrepared_ = true;
    }
    std::vector<std::string> retired;
    savedPuzzles_ = draftStore_.listPuzzles(&retired);
    retiredPuzzleNames_ = std::move(retired);
    problemsCheckedAt_ = {};
    for (auto& target : problemTargets_)
        target.second.checkedAt = {};
}

void MakerController::refreshSavedPuzzles()
{
    try {
        readPuzzleCatalog();
    } catch (const std::exception& error) {
        log::warning(log::Category::Persistence)
            << "Could not list saved Maker puzzles: " << error.what();
    }
}

const MakerDraftStore::SavedPuzzle* MakerController::savedPuzzle(
    std::optional<std::string_view> id,
    std::optional<std::string_view> name) const
{
    using SavedPuzzle = MakerDraftStore::SavedPuzzle;
    if (id) return findIn(savedPuzzles_, *id, &SavedPuzzle::id);
    if (!name) return nullptr;
    // A name from before puzzles had ids stays with the puzzle that had it
    // then, whatever is called that now.
    const auto alias = std::ranges::find_if(
        savedPuzzles_, [&](const SavedPuzzle& saved) {
            return saved.legacyName && *saved.legacyName == *name;
        });
    if (alias != savedPuzzles_.end()) return &*alias;
    if (std::ranges::binary_search(retiredPuzzleNames_, *name)) return nullptr;
    return findIn(savedPuzzles_, *name, &SavedPuzzle::name);
}

std::string_view MakerController::selectorLabel(
    const Puzzle::PuzzleSelector* selector) const
{
    if (selector) {
        if (const auto* saved =
                savedPuzzle(selector->draftId, selector->draftName)) {
            return saved->name;
        }
        if (selector->draftId || selector->draftName)
            return tr(MakerText::MissingSavedPuzzle);
        if (selector->target) return tr(MakerText::LegacyPuzzle);
    }
    return tr(MakerText::UnassignedPuzzleSelector);
}

std::unordered_set<std::string> MakerController::currentOverworldPuzzleIds()
    const
{
    std::unordered_set<std::string> ids;
    for (const auto& screen : overworldSession_->overworldLayout().screens) {
        const auto* definition =
            overworldSession_->overworldDefinition(screen.id);
        if (!definition) continue;
        for (const auto& selector : definition->selectors) {
            if (const auto* saved =
                    savedPuzzle(selector.draftId, selector.draftName))
                ids.insert(saved->id);
        }
    }
    return ids;
}

void MakerController::populatePuzzlePicker(DraftDialog& dialog)
{
    readPuzzleCatalog();
    std::unordered_set<std::string> defaults;
    if (campaign_ && campaign_->id == CampaignLibrary::defaultId) {
        defaults = currentOverworldPuzzleIds();
    } else {
        const auto official = campaignLibrary_.defaultPuzzleIds();
        defaults.insert(official.begin(), official.end());
    }
    const auto numbers = campaignLibrary_.defaultPuzzleNumbers();
    dialog.puzzles.reserve(savedPuzzles_.size());
    for (const auto& saved : savedPuzzles_) {
        const auto number = numbers.find(saved.id);
        dialog.puzzles.push_back({ saved.id,
                                   saved.name,
                                   defaults.contains(saved.id),
                                   saved.defaultPuzzle,
                                   {},
                                   number == numbers.end() ? std::nullopt : std::optional { number->second } });
    }
}

void MakerController::populateArchivedPuzzles(DraftDialog& dialog)
{
    // Sorted by name, so puzzles that share one are next to each other.
    const auto shared = draftStore_.archivedPuzzles();
    for (std::size_t i = 0; i < shared.size(); ++i) {
        const auto& saved = shared[i];
        const bool nameShared =
            (i > 0 && shared[i - 1].name == saved.name) ||
            (i + 1 < shared.size() && shared[i + 1].name == saved.name);
        dialog.archivedPuzzles.push_back(
            { saved.id,
              nameShared ? saved.name + " (" + saved.id + ")" : saved.name,
              std::nullopt });
    }
    dialog.repositoryPublishRoot = repositoryPublishRoot();
    if (dialog.repositoryPublishRoot.empty()) return;
    for (const auto& entry :
         campaignLibrary_.archivedPuzzles(dialog.repositoryPublishRoot)) {
        const auto number = std::to_string(entry.id.value);
        dialog.archivedPuzzles.push_back(
            { "repository/" + number,
              entry.name.empty()
                  ? trf(MakerText::PuzzleNumber, { { "number", number } })
                  : entry.name + " (#" + number + ")",
              entry.id });
    }
}

void MakerController::switchWorkspace(
    std::optional<CampaignInfo> campaign,
    bool promptForRecovery)
{
    const bool open = campaign && campaign_ ? campaign->id == campaign_->id
                                            : !campaign && !campaign_;
    if (open) {
        if (draftDialog_) closeDraftDialog();
        return;
    }
    const auto root =
        campaign ? campaignLibrary_.openWorkspace(*campaign) : standaloneRoot_;
    MakerDraftStore drafts(
        standaloneRoot_ / "maker-drafts", root / "maker-drafts");
    MakerSession puzzle;
    std::optional<MakerSession> world;
    if (campaign) {
        world.emplace();
        (void)world->newOverworldDraft(9, 7);
        if (!world->loadDraft(drafts, "Overworld")) fail(world->status());
        refreshRepositoryScreenIds(*world, campaign);
        for (const auto& puzzleId : campaignLibrary_.puzzleIds(*campaign)) {
            if (!drafts.findPuzzleById(puzzleId)) continue;
            if (!puzzle.loadDraft(drafts, {}, puzzleId)) fail(puzzle.status());
            break;
        }
    }

    // Complete both outstanding journals before replacing their writer and
    // index. On a write failure leave the original documents open for retry.
    if (puzzleSession_) updateAutosave(*puzzleSession_, true);
    if (overworldSession_) updateAutosave(*overworldSession_, true);
    autosaveWriter_->flush();
    applyAutosaveResults();
    if (std::ranges::any_of(autosaves_, &AutosaveSlot::writeError))
        fail(tr(MakerText::CouldNotSaveTheWorkingEdits));

    if (draftDialog_) closeDraftDialog();
    elevatorPlacement_.reset();
    draftStore_ = std::move(drafts);
    recoveryStore_ = MakerRecoveryStore(root / "maker-recovery");
    autosaveWriter_.emplace(recoveryStore_);
    autosaves_ = {};
    recoveryChecked_ = false;
    campaign_ = std::move(campaign);
    puzzleSession_ = std::move(puzzle);
    overworldSession_ = std::move(world);
    session_ = campaign_ ? &*overworldSession_ : &*puzzleSession_;
    clearBoardCursor();
    paintingGroundMask_ = false;
    panel_ = MakerPanel::Palette;
    resetViewportFraming();
    problemTargets_.clear();
    savedPuzzles_.clear();
    retiredPuzzleNames_.clear();
    refreshSavedPuzzles();
    if (open_ && promptForRecovery) checkRecovery();
}

void MakerController::leaveCampaignForRemoval(std::string_view id)
{
    if (campaign_ && campaign_->id == id) switchWorkspace(std::nullopt, false);
}

void MakerController::campaignRenamed(std::string_view id, std::string_view name)
{
    if (campaign_ && campaign_->id == id) campaign_->name = name;
}

void MakerController::confirmCampaignRemoval(
    std::string_view id,
    std::string_view name)
{
    openDraftDialog(Mode::ConfirmRemoveCampaign, name);
    draftDialog_->campaignToRemove = id;
}

std::filesystem::path MakerController::repositoryPublishRoot() const
{
    if (!campaign_ || campaign_->id != CampaignLibrary::defaultId) return {};
    return host_.sourceCampaignPublishRoot();
}

void MakerController::refreshRepositoryScreenIds(
    MakerSession& session,
    const std::optional<CampaignInfo>& campaign,
    std::string* error) const
{
    if (!session.overworld() || !campaign ||
        campaign->id != CampaignLibrary::defaultId) {
        return;
    }
    const auto root = host_.sourceCampaignPublishRoot();
    if (root.empty()) return;
    try {
        session.setRepositoryArchivedScreenIds(
            campaignLibrary_.archivedOverworldScreenIds(root));
    } catch (const std::exception& failure) {
        if (error) *error = failure.what();
        log::warning(log::Category::Persistence)
            << "Could not list archived repository screens: "
            << failure.what();
    }
}

void MakerController::saveCampaignDrafts()
{
    if (!campaign_ || !overworldSession_ || !puzzleSession_)
        fail("Open the campaign in Maker before saving it.");
    if (std::ranges::any_of(autosaves_, &AutosaveSlot::unresolved)) {
        fail("Recover or discard the pending working edits before saving the "
             "campaign.");
    }
    const auto save = [this](MakerSession& maker, std::string_view name) {
        if (maker.saveDraft(draftStore_, name, true, &moodLibrary_) !=
            MakerSession::SaveDraftResult::Saved) {
            fail(maker.status());
        }
        if (!maker.overworld()) refreshSavedPuzzles();
        updateAutosave(maker, true);
    };
    auto& puzzle = *puzzleSession_;
    auto& world = *overworldSession_;
    puzzle.endStroke();
    world.endStroke();
    if (puzzle.hasUnsavedChanges() && puzzle.draftId() &&
        currentOverworldPuzzleIds().contains(*puzzle.draftId())) {
        save(islandBaking(puzzle), puzzle.draftName());
    }
    if (world.hasUnsavedChanges() || world.draftName().empty())
        save(world, "Overworld");
}

void MakerController::handleCampaignAction(const MakerDraftDialogAction& action)
{
    const auto mode = draftDialog_->mode;
    try {
        if (action.command == Command::Cancel) {
            if (mode == Mode::Campaigns) {
                closeDraftDialog();
                return;
            }
            openDraftDialog(Mode::Campaigns);
            if (mode == Mode::ConfirmRemoveCampaign && !recoveryChecked_)
                checkRecovery();
        } else if (mode == Mode::Campaigns) {
            applyCampaignCommand(action.command);
        } else if (action.command == Command::Submit) {
            submitCampaignDialog(action);
        }
    } catch (const std::exception& error) {
        if (!draftDialog_) openDraftDialog(Mode::Campaigns);
        if (mode == Mode::RenameCampaign && !view_.draftNameFocused())
            view_.beginDraftDialog(mode, action.name);
        draftDialog_->error = error.what();
    }
}

// The buttons of the Campaigns dialog.
void MakerController::applyCampaignCommand(
    MakerDraftDialogAction::Command command)
{
    switch (command) {
    case Command::NewCampaign:
        openDraftDialog(Mode::NewCampaign);
        break;
    case Command::CampaignFromOverworld:
        if (!campaign_ && session_->overworld())
            openDraftDialog(Mode::CampaignFromOverworld);
        break;
    case Command::OpenCampaign:
        openDraftDialog(Mode::OpenCampaign);
        break;
    case Command::Rename:
        if (campaign_) openDraftDialog(Mode::RenameCampaign, campaign_->name);
        break;
    case Command::Delete:
        if (campaign_) confirmCampaignRemoval(campaign_->id, campaign_->name);
        break;
    case Command::SaveCampaign:
        if (!campaign_) break;
        saveCampaignDrafts();
        campaign_ = campaignLibrary_.publish(*campaign_);
        campaignStatus_ = tr(MakerText::SavedForPlayChooseThisCampaign);
        openDraftDialog(Mode::Campaigns);
        break;
    case Command::PublishToRepository:
        if (auto root = repositoryPublishRoot(); !root.empty()) {
            openDraftDialog(Mode::ConfirmPublishToRepository);
            draftDialog_->repositoryPublishRoot = std::move(root);
        }
        break;
    case Command::SubmitCampaign:
        draftDialog_->error.clear();
        campaignStatus_ = tr(MakerText::SubmissionIsOfflineUntilACampaign);
        break;
    case Command::StandaloneDrafts:
        switchWorkspace(std::nullopt);
        break;
    default:
        break;
    }
}

// The dialogs that the Campaigns dialog leads to.
void MakerController::submitCampaignDialog(const MakerDraftDialogAction& action)
{
    const auto& dialog = *draftDialog_;
    switch (dialog.mode) {
    case Mode::NewCampaign:
        switchWorkspace(campaignLibrary_.create(
            action.name, action.width, action.height));
        break;
    case Mode::CampaignFromOverworld:
        if (campaign_ || !session_->overworld()) break;
        if (std::ranges::any_of(autosaves_, &AutosaveSlot::unresolved))
            fail(tr(MakerText::RecoverOrDiscardThePendingWorking));
        switchWorkspace(campaignLibrary_.createFromDraft(
            action.name, session_->overworldDraft()));
        break;
    case Mode::OpenCampaign:
        if (const auto* chosen = findIn(
                dialog.campaigns, action.name, &CampaignInfo::name)) {
            switchWorkspace(*chosen);
        }
        break;
    case Mode::RenameCampaign:
        if (!campaign_) break;
        host_.renameCampaign(campaign_->id, action.name);
        campaignStatus_ = tr(MakerText::CampaignRenamed);
        openDraftDialog(Mode::Campaigns);
        break;
    case Mode::ConfirmRemoveCampaign:
        removeCampaign(dialog.campaignToRemove, dialog.pendingName);
        break;
    case Mode::ConfirmPublishToRepository: {
        const auto root = repositoryPublishRoot();
        if (root.empty() || root != dialog.repositoryPublishRoot) {
            fail("The repository destination changed. Reopen Campaigns to "
                 "publish.");
        }
        saveCampaignDrafts();
        host_.publishSourceCampaign(campaignLibrary_, *campaign_, root);
        campaignStatus_ = tr(MakerText::PublishedTheOfficialCampaignToThe);
        openDraftDialog(Mode::Campaigns);
        break;
    }
    default:
        break;
    }
}

// Takes copies: the host may switch this workspace, and close the dialog that
// held them, before it removes the campaign from the disk.
void MakerController::removeCampaign(std::string id, std::string name)
{
    try {
        host_.removeCampaign(id);
    } catch (const std::exception&) {
        confirmCampaignRemoval(id, name);
        throw;
    }
    campaignStatus_ = id == CampaignLibrary::defaultId
        ? std::string(tr(MakerText::RestoredTheShippedCampaign))
        : trf(MakerText::DeletedCampaign, { { "name", name } });
    openDraftDialog(Mode::Campaigns);
    checkRecovery();
}

void MakerController::handleScreenArchiveAction(
    const MakerDraftDialogAction& action)
{
    const auto& dialog = *draftDialog_;
    if (action.command == Command::Cancel) {
        closeDraftDialog();
    } else if (action.command == Command::Submit) {
        const auto found = std::ranges::find(dialog.names, action.name);
        if (found == dialog.names.end()) return;
        const auto id = dialog.archivedScreens[found - dialog.names.begin()];
        closeDraftDialog();
        view_.chooseRestoreSlot(id);
    }
}

void MakerController::browseArchivedPuzzles(const ArchiveVisit& visit)
{
    openDraftDialog(Mode::ArchivedPuzzles);
    draftDialog_->archive = visit;
}

void MakerController::leaveArchivedPuzzles(
    const ArchiveVisit& visit,
    std::string_view restoredName)
{
    if (visit.origin != Mode::SelectorTarget || !visit.cell ||
        !openSelectorTarget(*visit.cell)) {
        openDraftDialog(visit.origin, restoredName);
    } else if (!restoredName.empty()) {
        view_.beginDraftDialog(visit.origin, restoredName);
    }
}

void MakerController::handlePuzzleArchiveAction(
    const MakerDraftDialogAction& action)
{
    const auto& dialog = *draftDialog_;
    const bool confirming = dialog.mode == Mode::ConfirmPurgePuzzle;
    if (action.command == Command::BrowseArchivedPuzzles) {
        browseArchivedPuzzles({ dialog.mode, dialog.itemCell });
        return;
    }
    const auto visit = dialog.archive;
    if (action.command == Command::Cancel) {
        if (confirming)
            browseArchivedPuzzles(visit);
        else
            leaveArchivedPuzzles(visit, {});
        return;
    }
    const auto* chosen = confirming
        ? (dialog.purgePuzzle ? &*dialog.purgePuzzle : nullptr)
        : findIn(dialog.archivedPuzzles,
                 action.puzzleId,
                 &MakerArchivedPuzzleRow::key);
    if (!chosen) return;
    const auto puzzle = *chosen;
    const auto root = dialog.repositoryPublishRoot;
    try {
        if (puzzle.repositoryId &&
            (root.empty() || root != repositoryPublishRoot())) {
            fail("The repository destination changed. Reopen Archived "
                 "Puzzles.");
        }
        if (action.command == Command::Delete && !confirming) {
            openDraftDialog(Mode::ConfirmPurgePuzzle, puzzle.name);
            draftDialog_->purgePuzzle = puzzle;
            draftDialog_->repositoryPublishRoot = root;
            draftDialog_->archive = visit;
        } else if (action.command == Command::Submit && confirming) {
            if (puzzle.repositoryId)
                campaignLibrary_.purgeArchivedPuzzle(root, *puzzle.repositoryId);
            else
                draftStore_.purgeArchivedPuzzle(puzzle.key);
            browseArchivedPuzzles(visit);
        } else if (action.command == Command::Submit) {
            const auto restored = puzzle.repositoryId
                ? campaignLibrary_.restoreArchivedPuzzle(
                      root, *puzzle.repositoryId)
                : draftStore_.restoreArchivedPuzzle(puzzle.key);
            refreshSavedPuzzles();
            if (visit.origin == Mode::Campaigns) {
                campaignStatus_ =
                    trf(MakerText::RestoredToSharedLibrary,
                        { { "name", restored.name } });
            }
            leaveArchivedPuzzles(visit, restored.name);
        }
    } catch (const std::exception& error) {
        draftDialog_->error = error.what();
    }
}

} // namespace sokoban
