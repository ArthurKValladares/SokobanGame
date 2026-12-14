#pragma once

#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiTheme.hpp"

namespace sokoban::makerControls {

// Palette choices keep their light face so thumbnails and color samples remain
// readable. Seat the selected tile and use its edge for the focus cue.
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
    const bool highlighted = focused || hovered;
    const bool pressed = hovered && interaction.held == id;
    ui.buttonSurface(
        bounds,
        selected ? uiTheme::selectedField : uiTheme::field,
        highlighted    ? uiTheme::brass
            : selected ? uiTheme::accent
                       : uiTheme::rule,
        scale,
        selected && !pressed ? UiPaper::Selected
                             : buttonPaper(false, highlighted, pressed));
    if (selected) uiControls::selectionRule(ui, bounds, uiTheme::accent, scale);
}

} // namespace sokoban::makerControls
