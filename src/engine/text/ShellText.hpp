#pragma once

#include "engine/Text.hpp"

namespace sokoban {

// The rows of engine/text/Shell.def; see engine/Text.hpp.
enum class ShellText : std::uint16_t {
#define SOKOBAN_TEXT(id, english) id,
#define SOKOBAN_TEXT_PLURAL(id, one, other) id,
#include "engine/text/Shell.def"
#undef SOKOBAN_TEXT
#undef SOKOBAN_TEXT_PLURAL
};

[[nodiscard]] constexpr TextDomain textDomainOf(ShellText) noexcept
{
    return TextDomain::Shell;
}

} // namespace sokoban
