#include "engine/PlayerProfile.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace sokoban {

void PlayerProfile::normalize()
{
    currentPuzzle.value = std::max(currentPuzzle.value, 0);
    settings.normalize();
    for (PuzzleProgress& progress : puzzles) {
        progress.puzzle.value = std::max(progress.puzzle.value, 0);
    }
    std::ranges::sort(puzzles, {}, &PuzzleProgress::puzzle);
    std::erase(overworldDiscovery.screens, 0U);
    std::ranges::sort(overworldDiscovery.screens);
    overworldDiscovery.screens.erase(
        std::unique(
            overworldDiscovery.screens.begin(),
            overworldDiscovery.screens.end()),
        overworldDiscovery.screens.end());
    if (activePuzzle && activePuzzle->puzzle != currentPuzzle) {
        activePuzzle.reset();
    }
}

void PlayerProfile::setCurrentPuzzle(PuzzleId puzzle)
{
    puzzle.value = std::max(puzzle.value, 0);
    if (currentPuzzle != puzzle) {
        activePuzzle.reset();
    }
    currentPuzzle = puzzle;
}

void PlayerProfile::resetProgress()
{
    currentPuzzle = {};
    puzzles.clear();
    activePuzzle.reset();
    overworldCheckpoint.reset();
    overworldDiscovery = {};
    worldContext = WorldContext::Overworld;
    normalize();
}

bool PlayerProfile::progressEmpty() const
{
    return puzzles.empty() &&
        !activePuzzle &&
        !overworldCheckpoint &&
        overworldDiscovery.screens.empty() &&
        currentPuzzle == PuzzleId {};
}

PlayerProfile PlayerProfile::settingsOnly() const
{
    PlayerProfile result;
    result.adoptSettingsFrom(*this);
    return result;
}

void PlayerProfile::adoptSettingsFrom(const PlayerProfile& other)
{
    settings = other.settings;
    normalize();
}

void PlayerProfile::recordPuzzleCompletion(
    PuzzleId puzzle,
    int moves,
    std::optional<double> completionTimeSeconds)
{
    if (puzzle.value < 0 || moves < 0 ||
        (completionTimeSeconds &&
            (!std::isfinite(*completionTimeSeconds) ||
                *completionTimeSeconds < 0.0))) {
        throw std::invalid_argument("invalid puzzle completion metrics");
    }
    auto found = std::ranges::find(puzzles, puzzle, &PuzzleProgress::puzzle);
    if (found == puzzles.end()) {
        puzzles.push_back({ .puzzle = puzzle });
        found = std::prev(puzzles.end());
    }
    found->completed = true;
    if (!found->bestMoves || moves < *found->bestMoves) {
        found->bestMoves = moves;
    }
    if (completionTimeSeconds &&
        (!found->bestTimeSeconds ||
            *completionTimeSeconds < *found->bestTimeSeconds)) {
        found->bestTimeSeconds = completionTimeSeconds;
    }
    normalize();
}

const PlayerProfile::PuzzleProgress* PlayerProfile::progressForPuzzle(
    PuzzleId puzzle) const
{
    const auto found = std::ranges::find(puzzles, puzzle, &PuzzleProgress::puzzle);
    return found == puzzles.end() ? nullptr : &*found;
}

bool PlayerProfile::puzzleCompleted(PuzzleId puzzle) const
{
    const PuzzleProgress* progress = progressForPuzzle(puzzle);
    return progress && progress->completed;
}

PuzzleSelectorStatus PlayerProfile::selectorStatus(PuzzleId puzzle) const
{
    if (puzzle.value < 0) return PuzzleSelectorStatus::Unavailable;
    return puzzleCompleted(puzzle) ? PuzzleSelectorStatus::Solved : PuzzleSelectorStatus::Playable;
}

} // namespace sokoban
