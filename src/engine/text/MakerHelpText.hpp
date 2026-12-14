#pragma once

#include "engine/Text.hpp"

namespace sokoban {

// The rows of engine/text/MakerHelp.def; see engine/Text.hpp.
enum class MakerHelpText : std::uint16_t {
#define SOKOBAN_TEXT(id, english) id,
#define SOKOBAN_TEXT_PLURAL(id, one, other) id,
#include "engine/text/MakerHelp.def"
#undef SOKOBAN_TEXT
#undef SOKOBAN_TEXT_PLURAL
};

[[nodiscard]] constexpr TextDomain textDomainOf(MakerHelpText) noexcept
{
    return TextDomain::MakerHelp;
}

} // namespace sokoban
