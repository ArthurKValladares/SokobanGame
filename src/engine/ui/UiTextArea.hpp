#pragma once

#include "engine/ui/Ui.hpp"
#include "engine/ui/UiScroll.hpp"
#include "engine/ui/UiTextEdit.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

struct UiTextAreaOptions {
    std::string_view placeholder { };
    float textSize = 18.0f;
    // Outlined as the control that the menu is at, without the focus.
    bool highlighted = false;
    float wheel = 0.0f;
    std::optional<Vec2> wheelPosition;
};

// A text field of several lines, with its own text and focus. A press on it
// takes the focus and a press anywhere else ends it, like UiTextInput.
class UiTextArea {
public:
    explicit UiTextArea(std::size_t maxBytes)
        : edit_(maxBytes, UiTextEdit::Lines::Many)
    {
    }

    [[nodiscard]] const std::string& text() const { return edit_.text(); }
    void setText(std::string_view text);
    [[nodiscard]] bool focused() const { return focused_; }
    [[nodiscard]] UiTextEdit* activeEdit()
    {
        return focused_ ? &edit_ : nullptr;
    }
    // For the IME's candidates. Empty without the focus.
    [[nodiscard]] UiRect caret() const { return caret_; }
    // How many lines the text was last drawn in.
    [[nodiscard]] std::size_t lineCount() const { return lines_.size(); }

    void focus() { focused_ = true; }
    void blur();
    // Once the view stops showing the field, a press must not find it.
    void hide();

    // Call this before dispatching text events, so that a press and the typing
    // after it in the same poll reach the right field. The press is taken when
    // it is on the field or ends its focus.
    bool handlePress(UiContext& ui, Vec2 position, bool extendSelection);
    // Returns whether a press has just reached the field.
    bool draw(
        UiContext& ui,
        std::string_view id,
        UiRect bounds,
        const UiTextAreaOptions& options);

private:
    struct Metrics {
        UiRect content;
        UiRect track;
        float lineHeight = 0.0f;
    };

    [[nodiscard]] Metrics metrics(UiContext& ui) const;
    // Lays the text out in lines, if it is not already.
    void wrap(UiContext& ui, std::string_view text, float width);
    [[nodiscard]] std::size_t lineAt(std::size_t offset) const;
    [[nodiscard]] std::string_view lineText(std::size_t line) const;
    [[nodiscard]] const TextLayout& lineLayout(UiContext& ui, std::size_t line)
        const;
    [[nodiscard]] float caretX(UiContext& ui, std::size_t offset) const;
    [[nodiscard]] std::size_t offsetAt(UiContext& ui, std::size_t line, float x)
        const;
    // The last place for the caret on a line.
    [[nodiscard]] std::size_t lineEnd(std::size_t line) const;
    void placeCaret(UiContext& ui, Vec2 pointer, bool extend);
    void moveBetweenLines(UiContext& ui);

    UiTextEdit edit_;
    UiScroll scroll_;
    // What `lines_` was worked out from.
    std::string wrapped_;
    float wrappedWidth_ = 0.0f;
    float wrappedSize_ = 0.0f;
    // The bytes of each line. A line break is between two of them.
    std::vector<UiTextRange> lines_;
    std::string preeditText_;
    // Where Up and Down aim, as long as the caret only moves between lines.
    std::optional<float> aimX_;
    std::size_t aimedCaret_ = 0;
    std::size_t shownCaret_ = 0;
    UiRect bounds_;
    UiRect hitBounds_;
    UiRect caret_;
    float textSize_ = 0.0f;
    std::optional<Vec2> lastDrag_;
    bool focused_ = false;
    bool pressHandled_ = false;
};

} // namespace sokoban
