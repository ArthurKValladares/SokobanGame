#include "engine/ui/UiControls.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban::uiControls {
namespace {

void drawButton(
    UiContext& ui,
    UiRect rect,
    std::string_view label,
    ButtonOptions options,
    bool hovered,
    bool pressed)
{
    const float scale = options.contentScale;
    const auto face = drawButtonSurface(ui, rect,
        { .tone = options.tone, .selected = options.selected, .focused = options.focused,
          .hovered = hovered, .pressed = pressed, .enabled = options.enabled }, scale);
    if (!label.empty()) {
        const float size = 24.0f * scale;
        const float width = ui.measureText(label, size).x;
        const auto bounds = buttonLabelBounds(rect, scale);
        const float fitted = width > bounds.size.x ? size * bounds.size.x / width : size;
        ui.centeredText(bounds, label, face.ink, fitted);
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
    const float strokeScale = std::min(scale, rect.size.x / 24.0f);
    const float height = std::min(18.0f * scale, rect.size.y * 0.58f);
    ui.rect({ rect.position + Vec2 { 3.0f * strokeScale, (rect.size.y - height) * 0.5f },
        { 2.5f * strokeScale, height } }, color);
}

UiRect buttonLabelBounds(UiRect rect, float scale)
{
    // Always reserve the marker's gutter so a hover cannot shift the label.
    const float unit = std::min(scale, rect.size.x / 24.0f);
    rect.position.x += 7.0f * unit;
    rect.size.x -= 10.5f * unit;
    return rect;
}

Vec4 ButtonState::fill() const
{
    if (!enabled) return uiTheme::paperShade;
    if (!selected && !choice && (focused || tone != ButtonTone::Normal)) {
        const Vec4 base = tone == ButtonTone::Danger ? uiTheme::danger : uiTheme::accent;
        if (pressed) return uiTheme::ink;
        return hovered ? base * 0.68f + uiTheme::ink * 0.32f : base;
    }
    if (pressed) return uiTheme::paperShade;
    if (hovered) return uiTheme::paper;
    return selected ? uiTheme::selectedField : idleFill;
}

void ButtonState::drawMarker(UiContext& ui, UiRect rect, float scale) const
{
    if (!enabled) return;
    if (hovered || (focused && !selected))
        selectionRule(ui, rect, uiTheme::brass, scale);
    else if (selected)
        selectionRule(ui, rect, uiTheme::accent, scale);
}

ButtonFace::ButtonFace(UiContext& ui, UiRect rect, ButtonState state, float scale)
    : motion(ui, rect, state.hovered, state.pressed, state.enabled ? scale : 0.0f)
{
    const bool choice = state.choice || state.selected;
    const bool highlighted = state.enabled && (state.focused || state.hovered);
    ink = buttonInk(choice ? ButtonTone::Normal : state.tone, state.focused && !choice, state.enabled);
    if (state.quiet && !highlighted && !state.selected) return;
    const auto edge = highlighted ? uiTheme::brass :
        state.enabled && state.selected ? uiTheme::accent : uiTheme::rule;
    const auto paper = state.enabled && state.selected && !state.pressed ? UiPaper::Selected :
        buttonPaper(state.focused && !choice, highlighted, state.pressed, state.enabled);
    ui.buttonSurface(rect, state.fill(), edge, scale, paper);
    state.drawMarker(ui, rect, scale);
}

ButtonFace drawButtonSurface(UiContext& ui, UiRect rect, ButtonState state, float scale)
{
    return { ui, rect, state, scale };
}

ButtonFace drawButtonSurface(UiContext& ui, const UiInteraction& interaction, UiControlId id,
    UiRect rect, ButtonState state, float scale)
{
    state.focused = id != 0 && interaction.focused == id;
    state.hovered = id != 0 && interaction.hovered == id;
    state.pressed = state.hovered && interaction.held == id;
    return drawButtonSurface(ui, rect, state, scale);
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
    ButtonTone tone,
    float contentScale,
    bool enabled)
{
    const bool hovered = enabled && id != 0 && interaction.hovered == id;
    drawButton(
        ui,
        rect,
        label,
        {
            .tone = tone,
            .focused = id != 0 && interaction.focused == id,
            .enabled = enabled,
            .contentScale = contentScale,
        },
        hovered,
        hovered && interaction.held == id);
    return enabled && id != 0 && interaction.activated == id;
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
    bool dragging = false;
    if (enabled && rect.size.x > 0.0f) {
        if (const auto pointer = ui.dragPosition(id, rect)) {
            dragging = ui.mouseDown();
            const float fraction = std::clamp(
                (pointer->x - rect.position.x) / rect.size.x, 0.0f, 1.0f);
            value = minimum + fraction * (maximum - minimum);
        }
    }
    value = std::clamp(value, minimum, maximum);
    const float fraction = (value - minimum) / (maximum - minimum);
    drawSlider(ui, rect, fraction, focused, enabled, dragging, contentScale);
    return std::abs(value - oldValue) > 0.0001f;
}

void drawSlider(UiContext& ui, UiRect rect, float fraction, bool focused,
    bool enabled, bool dragging, float contentScale)
{
    const float scale = contentScale;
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
    ui.paperRect(track, ink(uiTheme::paperShade), UiPaper::Inset, scale);
    ui.paperRect({ track.position, { track.size.x * fraction, track.size.y } },
        ink(uiTheme::accent), UiPaper::Inset, scale);
    const float knobX = rect.position.x + rect.size.x * fraction;
    const float knobWidth = std::min(16.0f * scale, rect.size.y);
    const Vec2 knobSize { knobWidth, knobWidth };
    const Vec2 corner { knobX - knobWidth * 0.5f, rect.position.y + (rect.size.y - knobWidth) * 0.5f };
    const Vec2 inset { 1.4f * scale, 1.4f * scale };
    ui.paperRect({ corner, knobSize }, ink(focused ? uiTheme::focusKnob : uiTheme::brass),
        !enabled ? UiPaper::Disabled : (dragging ? UiPaper::Pressed : UiPaper::Handle), scale);
    ui.rect({ corner + inset, knobSize - inset * 2.0f }, ink(uiTheme::field));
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
    const float scale = contentScale;
    const bool clicked = enabled && (ui.clicked(rect) || activate);
    if (clicked) {
        value = !value;
    }
    const bool hovered = enabled && ui.hovered(rect);
    const bool pressed = hovered && ui.mouseDown();
    const auto face = drawButtonSurface(ui, rect, { .focused = focused, .hovered = hovered,
        .pressed = pressed, .enabled = enabled, .choice = true, .quiet = true }, scale);
    const float height = std::min(19.0f * scale, rect.size.y * 0.79f);
    const float width = 2.1f * height;
    const float padding = 10.0f * scale;
    const float stateWidth = rect.size.x >= 160.0f * scale ? 28.0f * scale : 0.0f;
    const float end = rect.position.x + rect.size.x - padding;
    const Vec2 top { end - stateWidth - 7.0f * scale - width,
        rect.position.y + (rect.size.y - height) * 0.5f };
    const Vec2 inset { scale, scale };
    const Vec4 thumbEdge = enabled ? (value ? uiTheme::brass : uiTheme::mutedInk) : uiTheme::rule;
    ui.buttonSurface({ top, { width, height } },
        enabled && value ? uiTheme::accent : uiTheme::paperShade,
        enabled && focused ? uiTheme::brass : uiTheme::rule, scale, UiPaper::Inset);
    const float thumb = height - 6.0f * scale;
    const Vec2 thumbPos = top + Vec2 { value ? width - 3.0f * scale - thumb : 3.0f * scale, 3.0f * scale };
    ui.paperRect({ thumbPos, { thumb, thumb } }, thumbEdge,
        !enabled ? UiPaper::Disabled : (pressed ? UiPaper::Pressed : UiPaper::Handle), scale);
    ui.rect({ thumbPos + inset, Vec2 { thumb, thumb } - inset * 2.0f }, uiTheme::field);
    const Vec4 labelInk = enabled ? uiTheme::ink : uiTheme::mutedInk;
    if (stateWidth > 0.0f) {
        ui.centeredText(
            { { end - stateWidth, rect.position.y },
              { stateWidth, rect.size.y } },
            value ? tr(CommonText::On) : tr(CommonText::Off),
            labelInk,
            18.0f * scale);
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
    const float scale = options.contentScale;
    for (size_t index = 0; index < choices.size(); ++index) {
        const UiRect segment {
            { rect.position.x + segmentWidth * static_cast<float>(index),
              rect.position.y },
            { std::max(0.0f, segmentWidth - scale), rect.size.y },
        };
        const bool active = static_cast<int>(index) == selectedIndex;
        const bool focused = active && options.focused;
        const bool hovered = ui.hovered(segment);
        const auto face = drawButtonSurface(ui, segment, { .selected = active, .focused = focused,
            .hovered = hovered, .pressed = hovered && ui.mouseDown(), .choice = true }, scale);
        const auto label = choices[index].label;
        const float size = 23.0f * scale;
        const float width = ui.measureText(label, size).x;
        const auto labelRect = buttonLabelBounds(segment, scale);
        ui.centeredText(labelRect, label, face.ink,
            width > labelRect.size.x ? size * labelRect.size.x / width : size);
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
    const float scale = contentScale;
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
    ui.paperRect(
        {
            { rect.position.x + arrowWidth + 2.0f, rect.position.y },
            { rect.size.x - arrowWidth * 2.0f - 4.0f, rect.size.y },
        },
        uiTheme::paper, UiPaper::Inset, scale);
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
