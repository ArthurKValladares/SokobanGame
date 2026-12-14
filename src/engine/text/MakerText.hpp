#pragma once

#include "engine/Text.hpp"

namespace sokoban {

// The rows of engine/text/Maker.def; see engine/Text.hpp.
enum class MakerText : std::uint16_t {
#define SOKOBAN_TEXT(id, english) id,
#define SOKOBAN_TEXT_PLURAL(id, one, other) id,
#include "engine/text/Maker.def"
#undef SOKOBAN_TEXT
#undef SOKOBAN_TEXT_PLURAL
};

[[nodiscard]] constexpr TextDomain textDomainOf(MakerText) noexcept
{
    return TextDomain::Maker;
}

} // namespace sokoban
