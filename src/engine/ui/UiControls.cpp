#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban::uiControls {
namespace {

Vec4 buttonColor(ButtonOptions options, bool hovered, bool pressed)
{
    if (!options.enabled) return uiTheme::paperShade;
    if (options.tone == ButtonTone::Danger) return uiTheme::danger;
    if (options.focused || options.tone == ButtonTone::Accent)
        return pressed ? uiTheme::ink : uiTheme::accent;
    return pressed || hovered ? uiTheme::paperShade : uiTheme::field;
}

void drawButton(
    UiContext& ui,
    UiRect rect,
    std::string_view label,
    ButtonOptions options,
    bool hovered,
    bool pressed)
{
    const float scale = std::clamp(options.contentScale, 0.5f, 1.0f);
    const bool focused = options.enabled && options.focused;
    ui.latticeSurface(rect, buttonColor(options, hovered, pressed),
        focused ? uiTheme::brass : (hovered ? uiTheme::mutedInk : uiTheme::rule), scale);
    if (!label.empty()) {
        const float size = 24.0f * scale;
        const float width = ui.measureText(label, size).x;
        const float available = std::max(0.0f, rect.size.x - 10.0f * scale);
        const float fitted = width > available ? size * available / width : size;
        const Vec4 ink = buttonInk(options.tone, focused, options.enabled);
        const float markSpace = 20.0f * scale;
        if (options.enabled && options.tone != ButtonTone::Normal &&
            rect.size.y >= 26.0f * scale && width + markSpace + 16.0f * scale <= available) {
            const float left = rect.position.x + (rect.size.x - width - markSpace) * 0.5f;
            latticeMark(ui, { left + 6.0f * scale, rect.position.y + rect.size.y * 0.5f }, 12.0f * scale, ink);
            rect.position.x += markSpace;
            rect.size.x -= markSpace;
        }
        ui.centeredText(rect, label, ink, fitted);
    }
}

} // namespace

void latticeMark(UiContext& ui, Vec2 center, float size, Vec4 color)
{
    if (size <= 0.0f) return;
    const Vec2 origin = center - Vec2 { size, size } * 0.5f;
    const float side = size * 0.78f;
    const float pen = std::max(0.8f, size * 0.10f);
    ui.rect({ origin, { side, pen } }, color);
    ui.rect({ origin + Vec2 { 0.0f, pen }, { pen, side - pen } }, color);
    ui.rect({ origin + Vec2 { side - pen, pen }, { pen, side * 0.57f } }, color);
    ui.rect({ origin + Vec2 { pen, side - pen }, { side * 0.57f, pen } }, color);
    const float tile = size * 0.41f;
    ui.rect({ origin + Vec2 { size - tile, size - tile }, { tile, tile } }, color);
}

void selectionRule(UiContext& ui, UiRect rect, Vec4 color, float scale)
{
    // On compact toolbar tiles the label can use almost the full width.
    if (rect.size.x < 72.0f * scale) {
        const float width = std::min(22.0f * scale, rect.size.x * 0.5f);
        ui.rect({ rect.position + Vec2 { (rect.size.x - width) * 0.5f, rect.size.y - 3.0f * scale },
            { width, 2.0f * scale } }, color);
        return;
    }
    const float height = std::min(18.0f * scale, rect.size.y * 0.58f);
    ui.rect({ rect.position + Vec2 { 3.0f * scale, (rect.size.y - height) * 0.5f },
        { 2.5f * scale, height } }, color);
}

Vec4 buttonInk(ButtonTone tone, bool focused, bool enabled)
{
    if (!enabled) return uiTheme::mutedInk;
    return focused || tone != ButtonTone::Normal ? uiTheme::onAccent : uiTheme::ink;
}

bool button(
    UiContext& ui,
    UiRect rect,
    std::string_view label,
    ButtonOptions options)
{
    const bool hovered = options.enabled && ui.hovered(rect);
    drawButton(ui, rect, label, options, hovered, hovered && ui.mouseDown());
    return options.enabled && (ui.clicked(rect) || options.activate);
}

bool button(
    UiContext& ui,
    const UiInteraction& interaction,
    UiControlId id,
    UiRect rect,
    std::string_view label,
    ButtonTone tone)
{
    const bool hovered = id != 0 && interaction.hovered == id;
    drawButton(
        ui,
        rect,
        label,
        {
            .tone = tone,
            .focused = id != 0 && interaction.focused == id,
        },
        hovered,
        hovered && interaction.held == id);
    return id != 0 && interaction.activated == id;
}

bool slider(
    UiContext& ui,
    std::string_view id,
    UiRect rect,
    float& value,
    float minimum,
    float maximum,
    bool focused,
    bool enabled,
    float contentScale)
{
    if (maximum <= minimum) {
        return false;
    }
    const float oldValue = value;
    if (enabled && rect.size.x > 0.0f) {
        if (const auto pointer = ui.dragPosition(id, rect)) {
            const float fraction = std::clamp(
                (pointer->x - rect.position.x) / rect.size.x, 0.0f, 1.0f);
            value = minimum + fraction * (maximum - minimum);
        }
    }
    value = std::clamp(value, minimum, maximum);
    const float fraction = (value - minimum) / (maximum - minimum);
    const float scale = std::clamp(contentScale, 0.5f, 1.0f);
    const float trackHeight = std::min(7.0f * scale, rect.size.y);
    const UiRect track {
        { rect.position.x,
          rect.position.y + (rect.size.y - trackHeight) * 0.5f },
        { rect.size.x, trackHeight },
    };
    const auto ink = [enabled](Vec4 color) {
        if (!enabled) color.w *= 0.36f;
        return color;
    };
    ui.rect(track, ink(uiTheme::rule));
    ui.rect({ track.position + Vec2 { 0.0f, scale },
        { track.size.x, trackHeight - 2.0f * scale } }, ink(uiTheme::selectedField));
    ui.rect({ track.position, { track.size.x * fraction, track.size.y } }, ink(uiTheme::accent));
    const int intervals = std::clamp(static_cast<int>(track.size.x / (17.0f * scale)), 1, 24);
    for (int tick = 1; tick < intervals; ++tick) {
        const float x = track.position.x + track.size.x * static_cast<float>(tick) / intervals;
        Vec4 tickColor = uiTheme::brass;
        tickColor.w = 0.46f;
        ui.rect({ { x, track.position.y + scale }, { scale, 3.0f * scale } }, ink(tickColor));
    }
    const float knobX = rect.position.x + rect.size.x * fraction;
    const float knobWidth = std::min(16.0f * scale, rect.size.y);
    const Vec2 knobSize { knobWidth, knobWidth };
    const Vec2 corner { knobX - knobWidth * 0.5f, rect.position.y + (rect.size.y - knobWidth) * 0.5f };
    const Vec2 inset { 1.8f * scale, 1.8f * scale };
    ui.rect({ corner, knobSize }, ink(focused ? uiTheme::focusKnob : uiTheme::ink));
    ui.rect({ corner + inset, knobSize - inset * 2.0f }, ink(uiTheme::field));
    ui.rect({ corner + inset * 2.0f, knobSize - inset * 4.0f }, ink(uiTheme::brass));
    ui.rect({ corner + inset * 3.0f, knobSize - inset * 6.0f }, ink(uiTheme::field));
    return std::abs(value - oldValue) > 0.0001f;
}

bool checkbox(
    UiContext& ui,
    UiRect rect,
    std::string_view label,
    bool& value,
    bool focused,
    bool activate,
    float contentScale,
    bool enabled)
{
    const float scale = std::clamp(contentScale, 0.5f, 1.0f);
    const bool clicked = enabled && (ui.clicked(rect) || activate);
    if (clicked) {
        value = !value;
    }
    if (enabled && (focused || ui.hovered(rect))) {
        ui.latticeSurface(rect, focused ? uiTheme::selectedField : uiTheme::field,
            focused ? uiTheme::brass : uiTheme::rule, scale);
        if (focused) selectionRule(ui, rect, uiTheme::accent, scale);
    }
    const float height = std::min(19.0f * scale, rect.size.y * 0.79f);
    const float width = 2.1f * height;
    const float padding = 10.0f * scale;
    const float stateWidth = rect.size.x >= 160.0f * scale ? 28.0f * scale : 0.0f;
    const float end = rect.position.x + rect.size.x - padding;
    const Vec2 top { end - stateWidth - 7.0f * scale - width,
        rect.position.y + (rect.size.y - height) * 0.5f };
    const Vec2 inset { scale, scale };
    const Vec4 thumbEdge = enabled ? (value ? uiTheme::brass : uiTheme::mutedInk) : uiTheme::rule;
    ui.rect({ top, { width, height } }, enabled ? (focused ? uiTheme::brass : uiTheme::mutedInk) : uiTheme::rule);
    ui.rect({ top + inset, Vec2 { width, height } - inset * 2.0f },
        enabled ? (value ? uiTheme::accent : uiTheme::field) : uiTheme::paperShade);
    const float thumb = height - 6.0f * scale;
    const Vec2 thumbPos = top + Vec2 { value ? width - 3.0f * scale - thumb : 3.0f * scale, 3.0f * scale };
    ui.rect({ thumbPos, { thumb, thumb } }, thumbEdge);
    ui.rect({ thumbPos + inset, Vec2 { thumb, thumb } - inset * 2.0f }, uiTheme::field);
    const Vec4 labelInk = enabled ? uiTheme::ink : uiTheme::mutedInk;
    if (stateWidth > 0.0f) {
        ui.centeredText({ { end - stateWidth, rect.position.y }, { stateWidth, rect.size.y } },
            value ? "On" : "Off", labelInk, 18.0f * scale);
    }
    const float nominal = 23.0f * scale;
    const float labelWidth = ui.measureText(label, nominal).x;
    const float available = std::max(0.0f, top.x - rect.position.x - 2.0f * padding);
    const float textSize = labelWidth > available ? nominal * available / labelWidth : nominal;
    const Vec2 textExtent = ui.measureText(label, textSize);
    ui.text(
        {
            rect.position.x + padding,
            rect.position.y + (rect.size.y - textExtent.y) * 0.5f,
        },
        label,
        labelInk,
        textSize);
    return clicked;
}

bool segmentedControl(
    UiContext& ui,
    UiRect rect,
    std::span<const ChoiceOption> choices,
    int& selectedValue,
    SegmentedControlOptions options)
{
    if (choices.empty()) {
        return false;
    }
    const int oldValue = selectedValue;
    const auto selected =
        std::ranges::find(choices, selectedValue, &ChoiceOption::value);
    int selectedIndex = selected == choices.end()
        ? 0
        : static_cast<int>(selected - choices.begin());
    if (options.selectPrevious) {
        selectedIndex = (selectedIndex + static_cast<int>(choices.size()) - 1) %
            static_cast<int>(choices.size());
    }
    if (options.selectNext) {
        selectedIndex = (selectedIndex + 1) % static_cast<int>(choices.size());
    }
    const float segmentWidth = rect.size.x / static_cast<float>(choices.size());
    if (segmentWidth > 0.0f && ui.clicked(rect)) {
        const float localX = ui.mousePressPosition()->x - rect.position.x;
        selectedIndex = std::clamp(static_cast<int>(localX / segmentWidth), 0, static_cast<int>(choices.size()) - 1);
    }
    selectedValue = choices[static_cast<size_t>(selectedIndex)].value;
    const float scale = std::clamp(options.contentScale, 0.5f, 1.0f);
    for (size_t index = 0; index < choices.size(); ++index) {
        const UiRect segment {
            { rect.position.x + segmentWidth * static_cast<float>(index),
              rect.position.y },
            { std::max(0.0f, segmentWidth - scale), rect.size.y },
        };
        const bool active = static_cast<int>(index) == selectedIndex;
        const bool focused = active && options.focused;
        ui.latticeSurface(segment, active ? uiTheme::selectedField :
            (ui.hovered(segment) ? uiTheme::paperShade : uiTheme::field),
            focused ? uiTheme::brass : (active ? uiTheme::accent : uiTheme::rule), scale);
        if (active) {
            const float length = std::min(45.0f * scale, segment.size.x * 0.5f);
            ui.rect({ segment.position + Vec2 { (segment.size.x - length) * 0.5f, segment.size.y - 3.0f * scale },
                { length, 2.5f * scale } }, uiTheme::accent);
        }
        const auto label = choices[index].label;
        const float size = 23.0f * scale;
        const float width = ui.measureText(label, size).x;
        const float available = std::max(0.0f, segment.size.x - 10.0f * scale);
        ui.centeredText(segment, label, uiTheme::ink, width > available ? size * available / width : size);
    }
    return selectedValue != oldValue;
}

bool choiceStepper(
    UiContext& ui,
    UiRect rect,
    std::span<const ChoiceOption> choices,
    int& selectedValue,
    bool focused,
    float contentScale)
{
    if (choices.empty()) {
        return false;
    }
    const int oldValue = selectedValue;
    const auto selected =
        std::ranges::find(choices, selectedValue, &ChoiceOption::value);
    int selectedIndex = selected == choices.end()
        ? 0
        : static_cast<int>(selected - choices.begin());
    const float scale = std::clamp(contentScale, 0.5f, 1.0f);
    const float arrowWidth = std::min(52.0f * scale, rect.size.x * 0.25f);
    if (button(
            ui,
            { rect.position, { arrowWidth, rect.size.y } },
            "<",
            {
                .focused = focused,
                .contentScale = scale,
            })) {
        selectedIndex = (selectedIndex + static_cast<int>(choices.size()) - 1) %
            static_cast<int>(choices.size());
    }
    ui.rect(
        {
            { rect.position.x + arrowWidth + 2.0f, rect.position.y },
            { rect.size.x - arrowWidth * 2.0f - 4.0f, rect.size.y },
        },
        uiTheme::paper);
    ui.centeredText(
        {
            { rect.position.x + arrowWidth, rect.position.y },
            { rect.size.x - arrowWidth * 2.0f, rect.size.y },
        },
        choices[static_cast<size_t>(selectedIndex)].label,
        uiTheme::ink,
        22.0f * scale);
    if (button(
            ui,
            { { rect.position.x + rect.size.x - arrowWidth, rect.position.y },
              { arrowWidth, rect.size.y } },
            ">",
            {
                .focused = focused,
                .contentScale = scale,
            })) {
        selectedIndex = (selectedIndex + 1) % static_cast<int>(choices.size());
    }
    selectedValue = choices[static_cast<size_t>(selectedIndex)].value;
    return selectedValue != oldValue;
}

} // namespace sokoban::uiControls
