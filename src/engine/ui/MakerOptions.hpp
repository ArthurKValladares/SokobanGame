#pragma once

#include "engine/ui/Ui.hpp"

namespace sokoban {

// This popup stays in display coordinates while the workspace beneath it
// changes scale. Resolve its input first, then paint it over the new layout.
class MakerOptions {
public:
    void update(UiContext& ui, Vec2 viewport, float displayScale, int savedPercent,
        UiNavigation navigation, int horizontal);
    void draw(UiContext& ui, float maximumScale) const;

    [[nodiscard]] int percent() const { return percent_; }
    [[nodiscard]] bool dragging() const;
    [[nodiscard]] bool closing() const { return closing_; }
    void requestClose() { closing_ = true; }

private:
    UiRect panel_;
    UiRect track_;
    UiRect reset_;
    UiRect back_;
    UiInteraction interaction_;
    float scale_ = 1.0f;
    int percent_ = 0;
    bool closing_ = false;
};

} // namespace sokoban
