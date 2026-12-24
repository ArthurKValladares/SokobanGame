#include "engine/MakerControllerParts.hpp"

#include "engine/Log.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <exception>

// The autosaves of the puzzle and the overworld being edited, and getting them
// back.
namespace sokoban {

using namespace makerController;

MakerController::AutosaveSlot& MakerController::autosave(MakerRecoveryKind kind)
{
    return autosaves_[static_cast<std::size_t>(kind)];
}

void MakerController::updateAutosave()
{
    if (open_ && session_ && !playtest_) updateAutosave(*session_);
}

bool MakerController::recoveryMatchesSaved(
    const MakerRecoverySnapshot& snapshot) const
{
    if (snapshot.draftName.empty()) return false;
    try {
        if (const auto* puzzle =
                std::get_if<Puzzle::Definition>(&snapshot.document)) {
            const auto saved = snapshot.draftId
                ? draftStore_.loadById(*snapshot.draftId)
                : draftStore_.load(snapshot.draftName);
            return saved == *puzzle;
        }
        const auto& world = std::get<OverworldDraftOverride>(snapshot.document);
        const auto saved = draftStore_.loadOverworld(snapshot.draftName);
        return world.layout == saved.layout &&
            std::ranges::equal(
                   world.definitions,
                   saved.definitions,
                   [](const auto& left, const auto& right) {
                       return left.screen == right.screen &&
                           left.definition == right.definition;
                   });
    } catch (const std::exception&) {
        return false;
    }
}

void MakerController::checkRecovery()
{
    constexpr std::array kinds { MakerRecoveryKind::Puzzle,
                                 MakerRecoveryKind::Overworld };
    if (!recoveryChecked_) {
        for (const auto kind : kinds) {
            auto& slot = autosave(kind);
            try {
                slot.pending = recoveryStore_.load(kind);
                slot.journalPresent = slot.pending.has_value();
                if (slot.pending && recoveryMatchesSaved(*slot.pending)) {
                    recoveryStore_.discard(kind);
                    slot = {};
                }
            } catch (const std::exception& error) {
                slot.loadError = error.what();
            }
        }
        recoveryChecked_ = true;
    }
    // The one of the board on screen first.
    const auto current = recoveryKind(*session_);
    const auto unresolved = [this](MakerRecoveryKind kind) {
        return autosave(kind).unresolved();
    };
    if (unresolved(current)) {
        openRecovery(current);
    } else if (const auto other = std::ranges::find_if(kinds, unresolved);
               other != kinds.end()) {
        openRecovery(*other);
    }
}

void MakerController::openRecovery(MakerRecoveryKind kind, bool confirmDiscard)
{
    const auto& slot = autosave(kind);
    if (!slot.unresolved()) return;
    std::string_view name = tr(
        kind == MakerRecoveryKind::Puzzle ? MakerText::UntitledPuzzle
                                          : MakerText::UntitledOverworld);
    if (slot.pending) {
        if (const auto* saved = savedPuzzle(slot.pending->draftId, {}))
            name = saved->name;
        else if (!slot.pending->draftName.empty())
            name = slot.pending->draftName;
    }
    openDraftDialog(
        confirmDiscard ? MakerDraftDialogMode::DiscardAutosave
                       : MakerDraftDialogMode::RecoverAutosave,
        name);
    draftDialog_->recoveryKind = kind;
    if (!confirmDiscard) draftDialog_->error = slot.loadError;
}

void MakerController::handleRecoveryAction(const MakerDraftDialogAction& action)
{
    using Command = MakerDraftDialogAction::Command;
    const auto kind = *draftDialog_->recoveryKind;
    const bool confirmingDiscard =
        draftDialog_->mode == MakerDraftDialogMode::DiscardAutosave;
    if (action.command == Command::Cancel) {
        if (confirmingDiscard)
            openRecovery(kind);
        else
            host_.requestBack();
    } else if (action.command == Command::Discard) {
        openRecovery(kind, true);
    } else {
        try {
            if (confirmingDiscard)
                discardAutosave(kind);
            else if (autosave(kind).pending)
                recoverAutosave(kind);
        } catch (const std::exception& error) {
            if (!draftDialog_) throw;
            draftDialog_->error = error.what();
        }
    }
}

void MakerController::discardAutosave(MakerRecoveryKind kind)
{
    // Let any journal write still in flight land before the store is used from
    // this thread, then drop its result with the slot.
    autosaveWriter_->flush();
    applyAutosaveResults();
    recoveryStore_.discard(kind);
    autosave(kind) = {};
    closeDraftDialog();
    if (autosave(recoveryKind(*session_)).unresolved()) checkRecovery();
}

void MakerController::recoverAutosave(MakerRecoveryKind kind)
{
    auto& slot = autosave(kind);
    // The draft it came from may have another name by now, or be gone.
    auto snapshot = *slot.pending;
    if (snapshot.draftId) {
        if (const auto saved = draftStore_.findPuzzleById(*snapshot.draftId)) {
            snapshot.draftName = saved->name;
        } else {
            snapshot.draftId.reset();
            snapshot.draftName.clear();
        }
    } else if (kind == MakerRecoveryKind::Overworld &&
               !snapshot.draftName.empty() &&
               !std::ranges::binary_search(
                   draftStore_.listOverworlds(), snapshot.draftName)) {
        snapshot.draftName.clear();
    }
    if (kind == MakerRecoveryKind::Puzzle && !puzzleSession_)
        puzzleSession_.emplace();
    auto& maker = kind == MakerRecoveryKind::Puzzle ? *puzzleSession_
                                                    : ensureOverworldSession();
    if (!maker.restoreRecovery(std::move(snapshot))) {
        draftDialog_->error = maker.status();
        return;
    }
    refreshRepositoryScreenIds(maker, campaign_);
    session_ = &maker;
    slot.pending.reset();
    slot.loadError.clear();
    slot.writtenRevision = maker.editRevision();
    resetViewportFraming();
    closeDraftDialog();
}

void MakerController::updateAutosave(MakerSession& maker, bool force)
{
    if (!recoveryChecked_) return;
    applyAutosaveResults();
    const auto kind = recoveryKind(maker);
    auto& slot = autosave(kind);
    if (slot.unresolved()) return;
    const auto now = std::chrono::steady_clock::now();
    if (!force && (maker.strokeActive() || now < slot.nextAttempt)) return;
    if (force) maker.endStroke();
    const bool dirty = maker.hasUnsavedChanges();
    const uint64_t revision = maker.editRevision();
    if (dirty) {
        if (slot.writtenRevision == revision || slot.queuedRevision == revision)
            return;
    } else if (
        slot.discardQueued || (!slot.journalPresent && !slot.queuedRevision)) {
        return;
    }
    slot.nextAttempt = now + std::chrono::seconds(1);
    // Only the snapshot copy is taken here. Serializing it and replacing the
    // journal durably flushes the disk, so that runs on the writer's thread
    // and applyAutosaveResults() records the outcome on a later frame.
    try {
        if (dirty) {
            autosaveWriter_->save(revision, maker.recoverySnapshot());
            slot.queuedRevision = revision;
            slot.discardQueued = false;
        } else {
            autosaveWriter_->discard(kind, revision);
            slot.queuedRevision.reset();
            slot.discardQueued = true;
        }
    } catch (const std::exception& error) {
        if (!slot.writeError)
            log::warning(log::Category::Persistence)
                << "Could not update Maker autosave: " << error.what();
        slot.writeError = true;
    }
}

void MakerController::applyAutosaveResults()
{
    for (const auto& result : autosaveWriter_->takeResults()) {
        auto& slot = autosave(result.kind);
        // Clearing the marker lets a failed request be retried at the next
        // attempt.
        if (!result.journalPresent) {
            slot.discardQueued = false;
        } else if (slot.queuedRevision == result.revision) {
            slot.queuedRevision.reset();
        }
        if (!result.error.empty()) {
            if (!slot.writeError)
                log::warning(log::Category::Persistence)
                    << "Could not update Maker autosave: " << result.error;
            slot.writeError = true;
            continue;
        }
        slot.journalPresent = result.journalPresent;
        slot.writtenRevision = result.journalPresent
            ? std::optional { result.revision }
            : std::nullopt;
        slot.writeError = false;
    }
}

} // namespace sokoban
