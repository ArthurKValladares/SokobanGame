#pragma once

#include "engine/SolutionStore.hpp"

#include <deque>
#include <future>
#include <optional>
#include <string>
#include <vector>

namespace sokoban {

// Records solves in solutions/ on a worker thread (engine/SolutionStore.hpp).
// Jobs run one at a time, in order; results go to the Log and the panel.
class SolutionStoreQueue {
public:
    // A puzzle or draft was just solved.
    void save(solution::SolveToStore solve);
    // Re-files recordings after puzzle files change, e.g. a draft was saved.
    void requestReconcile();
    // Every frame: reports a finished job and starts the next one.
    void service() { service(false); }
    // Finishes active and queued recordings before the developer app exits.
    void flush() noexcept;
    // Puzzle Editor panel section: what the store did recently.
    void drawPanel() const;

private:
    [[nodiscard]] bool busy() const { return job_.valid() || !waiting_.empty(); }
    void service(bool draining);
    void reportFinishedJob();
    void report(std::string line, bool warning = false);

    // A queued solve, or nullopt for a reconcile-only pass.
    std::deque<std::optional<solution::SolveToStore>> waiting_;
    std::future<std::vector<solution::StoreChange>> job_;
    std::string jobName_;
    std::vector<std::string> recent_;
};

} // namespace sokoban
