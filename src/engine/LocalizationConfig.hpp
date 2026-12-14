#pragma once

#include <array>
#include <string_view>

namespace sokoban::config {

// Language files live in this directory of the content tree, one
// `<tag>.json` per language.
inline constexpr std::string_view localizationDirectory = "localization";

// The languages a package ships beside English, by BCP 47 tag. Content
// staging copies and checks exactly these files, and the game offers them
// in this order. Adding one: write its file, add its tag here, and give
// its script a font in config::uiFonts if it needs one.
inline constexpr std::array<std::string_view, 1> shippedLanguages {
    "pt-BR",
};

} // namespace sokoban::config
