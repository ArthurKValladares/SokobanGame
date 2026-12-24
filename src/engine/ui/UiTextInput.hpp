#pragma once

#include "engine/ui/UiTextEdit.hpp"
#include "engine/ui/UiTextField.hpp"

#include <cstddef>
#include <string>
#include <string_view>

namespace sokoban {

struct UiTextInputOptions {
    bool enabled = true;
    bool extendSelection = false;
    std::string_view placeholder {};
    float textSize = 18.0f;
};

// A text field with its own text and focus, for a view that has one. A press
// on the field takes the focus and a press anywhere else ends it.
class UiTextInput {
public:
    explicit UiTextInput(std::size_t maxBytes)
        : edit_(maxBytes)
    {
    }

    [[nodiscard]] UiTextEdit& edit() { return edit_; }
    [[nodiscard]] const UiTextEdit& edit() const { return edit_; }
    [[nodiscard]] const std::string& text() const { return edit_.text(); }
    [[nodiscard]] bool focused() const { return focused_; }
    // Where typing goes: nowhere without the focus.
    [[nodiscard]] UiTextEdit* activeEdit()
    {
        return focused_ ? &edit_ : nullptr;
    }
    // For the IME's candidates. Empty without the focus.
    [[nodiscard]] UiRect caret() const { return caret_; }
    // Whether a press can reach the field where it was last drawn.
    [[nodiscard]] bool visible() const
    {
        return hitBounds_.size.x > 0.0f && hitBounds_.size.y > 0.0f;
    }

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
        const UiTextInputOptions& options);

private:
    UiTextEdit edit_;
    UiTextField field_;
    UiRect bounds_;
    UiRect hitBounds_;
    UiRect caret_;
    float textSize_ = 0.0f;
    bool focused_ = false;
    bool pressHandled_ = false;
};

} // namespace sokoban
