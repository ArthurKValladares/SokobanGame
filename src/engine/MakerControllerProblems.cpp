#include "engine/MakerControllerParts.hpp"

#include "engine/Localization.hpp"
#include "engine/Lookup.hpp"
#include "engine/Puzzle.hpp"

#include <algorithm>
#include <exception>

// The list of what keeps a board from being played, and going to where it is.
namespace sokoban {

using namespace makerController;

bool MakerController::problemTargetPlayable(std::string_view id)
{
    const auto now = std::chrono::steady_clock::now();
    auto found = problemTargets_.find(id);
    if (found == problemTargets_.end())
        found = problemTargets_.emplace(id, ProblemTarget {}).first;
    auto& target = found->second;
    // The Problems panel asks four times a second. Look at the file itself
    // once a second; refreshSavedPuzzles() clears the timestamps, so the
    // panel still follows a save or rename made here at once.
    if (now - target.checkedAt < std::chrono::seconds(1))
        return target.playable;
    std::optional<MakerDraftStore::DraftVersion> version;
    try {
        version = draftStore_.draftVersionById(id);
    } catch (const std::exception&) {
        return false;
    }
    target.checkedAt = now;
    if (target.version == version) return target.playable;
    target.version = version;
    target.playable = false;
    if (!version) return false;
    try {
        (void)Puzzle::loadFromDefinition(draftStore_.loadById(id), id);
        target.playable = true;
    } catch (const std::exception&) { // NOLINT(bugprone-empty-catch)
        // Incomplete drafts can be saved but cannot be entered through a
        // selector.
    }
    return target.playable;
}

void MakerController::refreshProblems(bool force)
{
    const auto now = std::chrono::steady_clock::now();
    const auto age = now - problemsCheckedAt_;
    // Scan loaded boards and saved-puzzle metadata only while the panel is
    // visible.
    if (!force && age < std::chrono::milliseconds(250)) return;
    // The same board has the same problems, but for the saved puzzles it
    // names; problemTargetPlayable() looks at their files once a second.
    const ProblemsKey key { session_,
                            session_->boardRevision(),
                            std::string(localization::activeLanguage()) };
    const bool checked =
        problemsCheckedAt_ != std::chrono::steady_clock::time_point {};
    if (!force && checked && key == problemsKey_ &&
        (!problemsUseSaves_ || age < std::chrono::seconds(1))) {
        return;
    }
    problemsKey_ = key;
    problemsUseSaves_ = false;
    problems_ = session_->problems(
        [this](std::string_view name) {
            problemsUseSaves_ = true;
            // The catalog is refreshed when the Maker opens and after every
            // save or rename, and resolves legacy names the way the selector
            // labels and Test Play do. Asking the store instead scanned the
            // drafts directory on every refresh.
            const auto* saved = savedPuzzle({}, name);
            return saved && problemTargetPlayable(saved->id);
        },
        [this](std::string_view id) {
            problemsUseSaves_ = true;
            return problemTargetPlayable(id);
        });
    problemsCheckedAt_ = now;
    if (problemFocus_ && !contains(problems_, *problemFocus_))
        problemFocus_.reset();
}

void MakerController::jumpToListedProblem(std::size_t index)
{
    if (index >= problems_.size()) return;
    const auto problem = problems_[index];
    refreshProblems(true);
    if (contains(problems_, problem)) jumpToProblem(problem);
}

void MakerController::jumpToProblem(const MakerSession::Problem& problem)
{
    auto& maker = *session_;
    maker.endStroke();
    if (problem.screen && maker.currentScreenId() != *problem.screen &&
        !maker.selectOverworldScreen(*problem.screen)) {
        return;
    }
    maker.cancelMove();
    maker.clearSelection();
    maker.clearTileInspection();
    maker.clearLinkSelection();
    maker.clearPuzzleSelectorSource();
    resetViewportFraming();
    problemFocus_ = problem;
    const auto& editor = maker.editor();
    if (problem.cell && screenContains(editor, *problem.cell)) {
        // The cell with one around it.
        const auto cell = *problem.cell;
        const int right = static_cast<int>(editor.documentWidth()) - 1;
        const int bottom = static_cast<int>(editor.documentHeight()) - 1;
        (void)maker.selectLayer(static_cast<uint32_t>(cell.z));
        viewportCamera_.frameSelection(
            { std::max(0, cell.x - 1), std::max(0, cell.y - 1), cell.z },
            { std::min(right, cell.x + 1),
              std::min(bottom, cell.y + 1),
              cell.z });
    }
    ui_.cancelPointerInteraction();
}

} // namespace sokoban
