#pragma once

#include <compare>
#include <optional>

namespace sokoban {

struct PuzzleId {
    int value = 0;
    auto operator<=>(const PuzzleId&) const = default;
};

// Converts addresses in saved content from before independent puzzle IDs.
[[nodiscard]] std::optional<PuzzleId> tryLegacyPuzzleId(int level, int screen) noexcept;
[[nodiscard]] PuzzleId legacyPuzzleId(int level, int screen);

} // namespace sokoban
