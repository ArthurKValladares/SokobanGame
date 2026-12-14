#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace sokoban::config {

// Draw commands one UI frame may hold in its arena. One rect, panel half, or
// glyph is one command; the busiest current page (game complete, at 4K) draws
// about 115. The budget is reserved in a single allocation at the start of
// every frame, so this is also the arena's usable capacity rather than a
// third of it. Exceeding it costs a heap allocation and a logged warning, not
// a lost frame.
inline constexpr std::size_t uiFrameCommandBudget = 8192;

struct UiFontAsset {
    std::string_view path;
    std::string_view license;
};

// Body and heading faces come first, followed by their shared fallbacks.
// Keep DejaVu last for symbols and scripts in older custom text.
inline constexpr std::array<UiFontAsset, 7> uiFonts {{
    { "ui/Outfit-450.ttf", "ui/Outfit-OFL.txt" },
    { "ui/Outfit-550.ttf", "ui/Outfit-OFL.txt" },
    { "ui/NotoSans.ttf", "ui/NotoSans-OFL.txt" },
    { "ui/NotoSansArabic.ttf", "ui/NotoSansArabic-OFL.txt" },
    { "ui/NotoSansHebrew.ttf", "ui/NotoSansHebrew-OFL.txt" },
    { "ui/NotoSansDevanagari.ttf", "ui/NotoSansDevanagari-OFL.txt" },
    { "ui/DejaVuSerif.ttf", "ui/DejaVuSerif-LICENSE.txt" },
}};
inline constexpr std::string_view uiFontPath = uiFonts.front().path;
inline constexpr uint16_t uiHeadingFontIndex = 1;
inline constexpr float uiFontPixelHeight = 36.0f;
inline constexpr uint32_t uiFontAtlasSize = 2048;

} // namespace sokoban::config
