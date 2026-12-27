#include "engine/SolutionStoreQueue.hpp"

#include "engine/Log.hpp"

#include <imgui.h>

#include <chrono>
#include <exception>
#include <filesystem>
#include <sstream>
#include <utility>

namespace sokoban {
namespace {

// What a change to the store reads as, for the solve called `name`.
std::string describe(const solution::StoreChange& change, const std::string& name)
{
    const std::string file = change.file.filename().string();
    std::ostringstream line;
    using Kind = solution::StoreChange::Kind;
    switch (change.kind) {
    case Kind::Saved: {
        const bool draft = change.file.parent_path().filename() == "drafts";
        line << "Verified and saved the " << change.inputCount << "-input solution of " << name
             << " as solutions/" << (draft ? "drafts/" : "") << file << '.';
        if (draft) line << " Publishing the matching puzzle to the repository promotes this solution.";
        break;
    }
    case Kind::KeptExisting:
        line << "Solved " << name << ". Kept the stored " << change.inputCount
             << "-input solution in " << file << '.';
        break;
    case Kind::Moved:
        line << "Moved a recorded solution " << change.message << " to " << file
             << " to match the puzzles on disk.";
        break;
    case Kind::NotRecorded:
        line << "Could not verify the solve of " << name << ". " << change.message;
        break;
    }
    return std::move(line).str();
}

} // namespace

void SolutionStoreQueue::save(solution::SolveToStore solve)
{
    waiting_.emplace_back(std::move(solve));
}

void SolutionStoreQueue::requestReconcile()
{
    // One pending pass covers any number of puzzle edits.
    if (waiting_.empty() || waiting_.back()) waiting_.emplace_back(std::nullopt);
}

void SolutionStoreQueue::report(std::string line, bool warning)
{
    if (warning) log::warning(log::Category::Editor) << line;
    else log::info(log::Category::Editor) << line;
    constexpr std::size_t kept = 6;
    if (recent_.size() == kept) recent_.erase(recent_.begin());
    recent_.push_back(std::move(line));
}

void SolutionStoreQueue::flush() noexcept
{
    while (busy()) {
        try {
            service(true);
        } catch (const std::exception& error) {
            try {
                log::error(log::Category::Editor)
                    << "Could not finish a queued solution job (" << error.what() << ").";
            } catch (...) { // NOLINT(bugprone-empty-catch): nothing left to report to
                // Logging must not prevent shutdown if resources are exhausted.
            }
        }
    }
}

std::vector<solution::Solution> SolutionStoreQueue::find(
    const Puzzle::Definition& definition, std::string_view name)
{
    flush();
    return solution::findRecordings(std::filesystem::path(SOKOBAN_SOURCE_ROOT_DIR) / "solutions", definition, name);
}

void SolutionStoreQueue::reportFinishedJob()
{
    const std::string name = std::move(jobName_);
    try {
        for (const solution::StoreChange& change : job_.get()) {
            report(describe(change, name), change.kind == solution::StoreChange::Kind::NotRecorded);
        }
    } catch (const std::exception& error) {
        report("Could not update solutions/: " + std::string(error.what()), true);
    }
}

void SolutionStoreQueue::service(bool draining)
{
    if (job_.valid()) {
        if (!draining && job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        reportFinishedJob();
    }
    if (waiting_.empty()) return;
    std::optional<solution::SolveToStore> job = std::move(waiting_.front());
    waiting_.pop_front();
    jobName_ = job ? job->name : std::string {};
    const std::filesystem::path root = SOKOBAN_SOURCE_ROOT_DIR;
    // Recording replays the whole solve, so it runs off the main thread. The
    // job owns copies of everything it reads. During shutdown, get() runs
    // the remaining jobs in order without launching more threads.
    job_ = std::async(draining ? std::launch::deferred : std::launch::async,
        [campaignRoot = root / "campaign", solutions = root / "solutions", job = std::move(job)] {
            return solution::reconcileStore(campaignRoot, solutions, job);
        });
}

void SolutionStoreQueue::drawPanel() const
{
    if (!ImGui::CollapsingHeader("Solutions", ImGuiTreeNodeFlags_DefaultOpen)) return;
    ImGui::TextWrapped("Campaign and draft solves are verified and saved automatically. "
                       "Publishing a matching puzzle to the repository promotes its recorded solution.");
    if (busy()) ImGui::TextDisabled("Checking solutions...");
    for (const std::string& line : recent_) {
        ImGui::Bullet();
        ImGui::TextWrapped("%s", line.c_str());
    }
}

} // namespace sokoban
