#pragma once

#include "engine/Text.hpp"

namespace sokoban {

// The rows of engine/text/MakerGuide.def; see engine/Text.hpp.
enum class MakerGuideText : std::uint16_t {
#define SOKOBAN_TEXT(id, english) id,
#define SOKOBAN_TEXT_PLURAL(id, one, other) id,
#include "engine/text/MakerGuide.def"
#undef SOKOBAN_TEXT
#undef SOKOBAN_TEXT_PLURAL
};

[[nodiscard]] constexpr TextDomain textDomainOf(MakerGuideText) noexcept
{
    return TextDomain::MakerGuide;
}

} // namespace sokoban
