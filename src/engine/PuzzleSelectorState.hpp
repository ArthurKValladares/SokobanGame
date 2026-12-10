#pragma once

#include <cstdint>

namespace sokoban {

// Availability belongs to the selector. Completion belongs to its target puzzle.
enum class PuzzleSelectorStatus : uint8_t {
    Unavailable,
    Playable,
    Solved,
};

struct PuzzleSelectorViewState {
    PuzzleSelectorStatus status = PuzzleSelectorStatus::Unavailable;
};

} // namespace sokoban
