#pragma once

#include "engine/PuzzleSelectorState.hpp"

#include <array>
#include <string_view>

namespace sokoban::selectorRender {

inline constexpr std::string_view playableModelName =
    "PuzzleSelectorAPlayable";
inline constexpr std::string_view solvedModelName =
    "PuzzleSelectorASolved";
inline constexpr std::string_view unavailableModelName =
    "PuzzleSelectorAUnavailable";
inline constexpr std::array modelNames {
    playableModelName,
    solvedModelName,
    unavailableModelName,
};

[[nodiscard]] constexpr std::string_view modelName(
    PuzzleSelectorViewState state)
{
    switch (state.status) {
    case PuzzleSelectorStatus::Playable: return playableModelName;
    case PuzzleSelectorStatus::Solved: return solvedModelName;
    case PuzzleSelectorStatus::Unavailable: return unavailableModelName;
    }
    return unavailableModelName;
}

} // namespace sokoban::selectorRender
