#pragma once

#include "engine/ui/Ui.hpp"
#include "engine/ui/UiTheme.hpp"

#include <cstdint>
#include <span>
#include <string_view>

namespace sokoban::uiControls {

enum class ButtonTone : uint8_t {
    Normal,
    Accent,
    Danger,
};

struct ButtonOptions {
    ButtonTone tone = ButtonTone::Normal;
    bool focused = false;
    bool activate = false;
    bool enabled = true;
    // Scales internal strokes and type with the surrounding layout.
    float contentScale = 1.0f;
    bool selected = false;
};

// Persistent choices keep dark ink and a light face, including during keyboard
// navigation. Action buttons can use a dark face for primary actions or focus.
struct ButtonState {
    ButtonTone tone = ButtonTone::Normal;
    bool selected = false;
    bool focused = false;
    bool hovered = false;
    bool pressed = false;
    bool enabled = true;
    bool choice = false;
    bool quiet = false; // Leave idle rows printed directly on the sheet.
    Vec4 idleFill = uiTheme::field;

    [[nodiscard]] Vec4 fill() const;
    void drawMarker(UiContext& ui, UiRect rect, float scale) const;
};

struct ChoiceOption {
    int value = 0;
    std::string_view label;
};

struct SegmentedControlOptions {
    bool focused = false;
    bool selectPrevious = false;
    bool selectNext = false;
    float contentScale = 1.0f;
};

// For controls that draw a custom label or value over the button surface.
[[nodiscard]] Vec4 buttonInk(ButtonTone tone, bool focused, bool enabled = true);
[[nodiscard]] UiRect buttonLabelBounds(UiRect rect, float scale);
// Hold the face through the label and icons so they travel with the paper.
struct ButtonFace {
    UiContext::ButtonMotion motion;
    Vec4 ink;

    ButtonFace(UiContext& ui, UiRect rect, ButtonState state, float scale);
};
[[nodiscard]] ButtonFace drawButtonSurface(UiContext& ui, UiRect rect, ButtonState state, float scale);
[[nodiscard]] ButtonFace drawButtonSurface(UiContext& ui, const UiInteraction& interaction, UiControlId id,
    UiRect rect, ButtonState state, float scale);
void latticeMark(UiContext& ui, Vec2 center, float size, Vec4 color);
void selectionRule(UiContext& ui, UiRect rect, Vec4 color, float scale = 1.0f);

[[nodiscard]] bool button(
    UiContext& ui,
    UiRect rect,
    std::string_view label,
    ButtonOptions options = {});
[[nodiscard]] bool button(
    UiContext& ui,
    const UiInteraction& interaction,
    UiControlId id,
    UiRect rect,
    std::string_view label,
    ButtonTone tone = ButtonTone::Normal,
    float contentScale = 1.0f,
    bool enabled = true);
[[nodiscard]] bool slider(
    UiContext& ui,
    std::string_view id,
    UiRect rect,
    float& value,
    float minimum,
    float maximum,
    bool focused = false,
    bool enabled = true,
    float contentScale = 1.0f);
// For controls whose value must be resolved before the workspace is laid out.
void drawSlider(UiContext& ui, UiRect rect, float fraction, bool focused,
    bool enabled, bool dragging, float contentScale);
[[nodiscard]] bool checkbox(
    UiContext& ui,
    UiRect rect,
    std::string_view label,
    bool& value,
    bool focused = false,
    bool activate = false,
    float contentScale = 1.0f,
    bool enabled = true);
[[nodiscard]] bool segmentedControl(
    UiContext& ui,
    UiRect rect,
    std::span<const ChoiceOption> choices,
    int& selectedValue,
    SegmentedControlOptions options = {});
[[nodiscard]] bool choiceStepper(
    UiContext& ui,
    UiRect rect,
    std::span<const ChoiceOption> choices,
    int& selectedValue,
    bool focused = false,
    float contentScale = 1.0f);

} // namespace sokoban::uiControls
