#pragma once

#include "engine/Text.hpp"

namespace sokoban {

// The rows of engine/text/Common.def; see engine/Text.hpp.
enum class CommonText : std::uint16_t {
#define SOKOBAN_TEXT(id, english) id,
#define SOKOBAN_TEXT_PLURAL(id, one, other) id,
#include "engine/text/Common.def"
#undef SOKOBAN_TEXT
#undef SOKOBAN_TEXT_PLURAL
};

[[nodiscard]] constexpr TextDomain textDomainOf(CommonText) noexcept
{
    return TextDomain::Common;
}

} // namespace sokoban
