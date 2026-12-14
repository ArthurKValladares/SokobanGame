#pragma once

#include "engine/ui/UiControls.hpp"

namespace sokoban::makerControls {

// Palette navigation may hide focus while retaining the selected brush.
inline void choiceTile(
    UiContext& ui,
    const UiInteraction& interaction,
    UiControlId id,
    UiRect bounds,
    bool selected,
    bool focused,
    float scale)
{
    const bool hovered = id != 0 && interaction.hovered == id;
    uiControls::drawButtonSurface(ui, bounds, {
        .selected = selected, .focused = focused, .hovered = hovered,
        .pressed = hovered && interaction.held == id, .choice = true,
    }, scale);
}

} // namespace sokoban::makerControls
