#include "engine/ui/MakerOptions.hpp"

#include "engine/ArenaText.hpp"

#include "engine/UserSettingsConfig.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/text/ShellText.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace sokoban {
namespace {

constexpr UiControlId sliderId = 1;
constexpr UiControlId resetId = 2;
constexpr UiControlId backId = 3;
constexpr int minimum = config::minimumUiScalePercent;
constexpr int maximum = config::maximumUiScalePercent;

} // namespace

bool MakerOptions::dragging() const
{
    return interaction_.held == sliderId;
}

void MakerOptions::update(UiContext& ui, Vec2 viewport, float displayScale,
    int savedPercent, UiNavigation navigation, int horizontal)
{
    // Keep the toolbar and the palette visible, including at the largest
    // supported workspace scale. Never use the preview to position the track.
    const float s = std::min({ displayScale, viewport.x / 640.0f, viewport.y / 400.0f });
    scale_ = s;
    panel_ = { { viewport.x - 356.0f * s, (viewport.y - 208.0f * s) * 0.5f },
               Vec2 { 336, 208 } * s };
    const auto bounds = [&](float x, float y, float w, float h) -> UiRect {
        return { panel_.position + Vec2 { x, y } * s, Vec2 { w, h } * s };
    };
    track_ = bounds(26, 94, 284, 32);
    reset_ = bounds(20, 154, 176, 34);
    back_ = bounds(204, 154, 112, 34);
    const std::array regions {
        UiControlRegion { sliderId, bounds(18, 94, 300, 32) },
        UiControlRegion { resetId, reset_ },
        UiControlRegion { backId, back_ },
    };
    const UiControlId focus = interaction_.focused ? interaction_.focused : sliderId;
    if (horizontal && focus != sliderId) {
        navigation.previous = horizontal < 0;
        navigation.next = horizontal > 0;
    }
    interaction_ = ui.resolveControls("Maker options", regions, focus, navigation);
    percent_ = savedPercent;
    if (dragging() || interaction_.released == sliderId) {
        // The release can be outside the popup, including past either end.
        const auto point = ui.mouseReleasePosition().value_or(ui.mousePosition());
        const float fraction = std::clamp((point.x - track_.position.x) / track_.size.x, 0.0f, 1.0f);
        percent_ = minimum + static_cast<int>(std::lround(fraction * (maximum - minimum)));
    } else if (interaction_.activated == resetId) {
        percent_ = config::makerUiScalePercent;
    } else if (focus == sliderId && interaction_.focused == sliderId && horizontal) {
        percent_ = std::clamp(percent_ + 5 * horizontal, minimum, maximum);
    }
    if (interaction_.activated == backId ||
        (interaction_.activated == sliderId && interaction_.released != sliderId))
        requestClose();
}

void MakerOptions::draw(UiContext& ui, float maximumScale) const
{
    const UiContext::PlainStyle plain(ui);
    const float s = scale_;
    const UiContext::Popup popup(ui, UiPopup::MakerOptions);
    ui.panel(panel_);
    ui.heading(panel_.position + Vec2 { 20, 13 } * s, tr(ShellText::Options), uiTheme::ink, 25 * s);
    ui.divider({ panel_.position + Vec2 { 20, 51 } * s, Vec2 { 296, 1 } * s });
    const bool focused = interaction_.focused == sliderId;
    const UiRect caption { panel_.position + Vec2 { 18, 61 } * s, Vec2 { 300, 31 } * s };
    const auto face = uiControls::drawButtonSurface(ui, caption, { .focused = focused, .quiet = true }, s);
    const auto ink = face.ink;
    const auto label = tr(ShellText::OptionsMakerUiScale);
    const float size = 18 * s * std::min(1.0f, 217 * s / ui.measureText(label, 18 * s).x);
    ui.text(caption.position + Vec2 { 10 * s, (caption.size.y - ui.measureText(label, size).y) * 0.5f },
        label, ink, size);
    ui.centeredText({ caption.position + Vec2 { 232, 0 } * s, Vec2 { 64, 31 } * s },
        joinText(ui.frameArena(), { percent_, "%" }), ink, 18 * s);
    const float fraction = static_cast<float>(percent_ - minimum) / (maximum - minimum);
    uiControls::drawSlider(ui, track_, fraction, focused, true, dragging(), s);
    if (percent_ > maximumScale * 100.0f + 0.01f) {
        const int value = static_cast<int>(std::floor(maximumScale * 100.0f + 0.01f));
        ui.centeredText({ panel_.position + Vec2 { 20, 125 } * s, Vec2 { 296, 20 } * s },
            trf(ui.frameArena(), ShellText::MakerScaleLimit, { { "value", value } }), uiTheme::mutedInk, 14 * s);
    }
    (void)uiControls::button(ui, interaction_, resetId, reset_, tr(ShellText::OptionsResetToDefaults),
        uiControls::ButtonTone::Normal, 0.70f * s);
    (void)uiControls::button(ui, interaction_, backId, back_, tr(CommonText::Back),
        uiControls::ButtonTone::Normal, 0.70f * s);
}

} // namespace sokoban
