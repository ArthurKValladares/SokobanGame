#pragma once

#include "engine/ui/UiControls.hpp"

namespace sokoban::makerControls {

// Palette navigation may hide focus while retaining the selected brush.
[[nodiscard]] inline uiControls::ButtonFace choiceTile(
    UiContext& ui,
    const UiInteraction& interaction,
    UiControlId id,
    UiRect bounds,
    bool selected,
    bool focused,
    float scale,
    Vec4 idleFill = uiTheme::field)
{
    const bool hovered = id != 0 && interaction.hovered == id;
    return uiControls::drawButtonSurface(ui, bounds, {
        .selected = selected, .focused = focused, .hovered = hovered,
        .pressed = hovered && interaction.held == id, .choice = true, .idleFill = idleFill,
    }, scale);
}

} // namespace sokoban::makerControls
