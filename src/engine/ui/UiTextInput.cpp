#include "engine/ui/UiTextInput.hpp"

#include <utility>

namespace sokoban {

void UiTextInput::blur()
{
    focused_ = false;
    caret_ = {};
    edit_.clearComposition();
}

void UiTextInput::hide()
{
    blur();
    hitBounds_ = {};
    pressHandled_ = false;
}

bool UiTextInput::handlePress(
    UiContext& ui,
    Vec2 position,
    bool extendSelection)
{
    if (!visible()) return false;
    pressHandled_ = true;
    if (ui.contains(hitBounds_, position)) {
        focused_ = true;
        field_.placeCaret(
            ui, bounds_, edit_, textSize_, position, extendSelection);
        return true;
    }
    const bool wasFocused = focused_;
    blur();
    return wasFocused;
}

bool UiTextInput::draw(
    UiContext& ui,
    std::string_view id,
    UiRect bounds,
    const UiTextInputOptions& options)
{
    bounds_ = bounds;
    hitBounds_ = ui.visibleRect(bounds);
    textSize_ = options.textSize;
    const bool pressHandled = std::exchange(pressHandled_, false);
    bool pressed = false;
    if (const auto press = ui.mousePressPosition();
        press && !pressHandled && options.enabled) {
        pressed = ui.contains(hitBounds_, *press);
        if (pressed)
            focused_ = true;
        else
            blur();
    }
    caret_ = field_
                 .draw(
                     ui,
                     id,
                     bounds,
                     edit_,
                     {
                         .focused = focused_ && options.enabled,
                         .enabled = options.enabled,
                         .extendSelection = options.extendSelection,
                         .pressAlreadyHandled = pressHandled,
                         .placeholder = options.placeholder,
                         .textSize = textSize_,
                     })
                 .caret;
    return pressed;
}

} // namespace sokoban
