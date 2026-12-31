#pragma once

#include "engine/ui/Ui.hpp"
#include "engine/ui/UiTextEdit.hpp"

#include <cstddef>
#include <string>
#include <string_view>

// Where the caret and the selection of a text field are in one laid out line.
namespace sokoban::textCaret {

inline constexpr Vec4 selectionColor { 0.42f, 0.64f, 0.57f, 1.0f };

struct CaretHit {
    std::size_t offset = 0;
    bool trailing = false;
};

[[nodiscard]] CaretHit hitCaret(const TextLayout& layout, float x);
[[nodiscard]] float caretX(
    const TextLayout& layout,
    std::size_t offset,
    bool preferTrailing);

// The text with what an input method is composing in place of the selection.
// Uses `scratch` only for that.
[[nodiscard]] std::string_view displayText(
    const UiTextEdit& edit,
    bool preedit,
    std::string& scratch);

// Fills behind, or a line below, the bytes of a selection.
void drawTextRange(
    UiContext& ui,
    const TextLayout& layout,
    UiTextRange bytes,
    Vec2 origin,
    float height,
    Vec4 color);

} // namespace sokoban::textCaret
