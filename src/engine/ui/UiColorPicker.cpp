#include "engine/ui/UiColorPicker.hpp"
#include "engine/ui/UiTheme.hpp"

#include "engine/text/CommonText.hpp"
#include "engine/text/ShellText.hpp"
#include "engine/ui/UiColorValues.hpp"
#include "engine/ui/UiControls.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace sokoban {
namespace {

namespace colorValues = ui::color;
using colorValues::Format;

struct FieldInfo {
    Format format;
    std::string_view label;
    std::string_view id;
};

constexpr std::array fieldInfo {
    FieldInfo { Format::Hex, "HEX", "color.hex" },
    FieldInfo { Format::Rgb, "RGB", "color.rgb" },
    FieldInfo { Format::Cmyk, "CMYK", "color.cmyk" },
    FieldInfo { Format::Hsv, "HSV", "color.hsv" },
    FieldInfo { Format::Hsl, "HSL", "color.hsl" },
};
constexpr UiControlId svId = 1;
constexpr UiControlId hueId = 2;
constexpr UiControlId firstFieldId = 3;
constexpr UiControlId copyId = firstFieldId + fieldInfo.size();
constexpr UiControlId cancelId = copyId + 1;
constexpr UiControlId applyId = cancelId + 1;
constexpr UiControlId headerId = applyId + 1;

using uiTheme::ink;
using uiTheme::mutedInk;
constexpr auto errorInk = uiTheme::danger;
constexpr auto titleBar = uiTheme::paperShade;
constexpr auto activeTitleBar = uiTheme::paper;

Vec4 opaque(Vec3 color)
{
    const Vec3 linear = colorValues::displayLinear(color);
    return { linear.x, linear.y, linear.z, 1.0f };
}

float normalized(float coordinate, float start, float span)
{
    return std::clamp((coordinate - start) / span, 0.0f, 1.0f);
}

void drawFocus(UiContext& ui, UiRect bounds, float scale)
{
    const Vec2 inset { 1.5f * scale, 1.5f * scale };
    ui.rect({ bounds.position - inset, bounds.size + inset * 2.0f }, uiTheme::brass);
}

void drawColorField(
    UiContext& ui,
    UiRect bounds,
    Vec3 hueColor,
    Vec2 indicator,
    float scale,
    UiPaper handle)
{
    constexpr Vec3 white { 1.0f, 1.0f, 1.0f };
    ui.colorGradient(bounds, { white, hueColor, {}, {} });
    const Vec2 point = bounds.position +
        Vec2 { bounds.size.x * indicator.x, bounds.size.y * indicator.y };
    const Vec3 sample = lerp(white, hueColor, indicator.x) * (1.0f - indicator.y);
    const Vec2 radius = Vec2 { 6.0f, 6.0f } * scale;
    const Vec2 inner = Vec2 { 4.0f, 4.0f } * scale;
    ui.paperRect({ point - radius, radius * 2.0f }, ink, handle, scale);
    ui.latticeSurface({ point - inner, inner * 2.0f }, opaque(sample), uiTheme::onAccent, scale);
}

void drawHueBar(UiContext& ui, UiRect bounds, float hue, float scale, UiPaper handle)
{
    const float step = bounds.size.x / 6.0f;
    for (int segment = 0; segment < 6; ++segment) {
        const float start = static_cast<float>(segment);
        const Vec3 left = colorValues::fromHsv({ start * 60.0f, 1.0f, 1.0f });
        const Vec3 right =
            colorValues::fromHsv({ (start + 1.0f) * 60.0f, 1.0f, 1.0f });
        ui.colorGradient(
            { bounds.position + Vec2 { step * start, 0.0f },
              { step, bounds.size.y } },
            { left, right, left, right });
    }
    const Vec2 center = bounds.position +
        Vec2 { bounds.size.x * hue / 360.0f, bounds.size.y * 0.5f };
    const Vec2 radius = Vec2 { 7.0f, 7.0f } * scale;
    ui.latticeSurface({ center - radius, radius * 2.0f }, uiTheme::field, ink, scale, handle);
    const Vec2 chip = Vec2 { 3.5f, 3.5f } * scale;
    ui.rect({ center - chip, chip * 2.0f }, opaque(colorValues::fromHsv({ hue, 1.0f, 1.0f })));
}

bool isColorControl(UiControlId id)
{
    return id == svId || id == hueId;
}

bool isField(UiControlId id)
{
    return id >= firstFieldId && id < copyId;
}

} // namespace

// One frame of the picker: where its parts go, and what the pointer holds.
struct UiColorPicker::Frame {
    UiContext& ui;
    const UiColorPickerInput& input;
    bool stacked = false; // The fields below the color, in a narrow window.
    Vec2 size;            // Before `scale`, as are the numbers below.
    float scale = 1.0f;

    UiRect panel;
    UiRect header;
    // Where a press this frame has taken hold of the header.
    std::optional<UiRect> grabbedHeader;
    bool headerHeld = false;

    // The square of saturation and value, and the bar of hues.
    UiRect sv;
    UiRect hue;
    bool svHeld = false;
    bool hueHeld = false;

    UiRect copy;
    UiRect cancel;
    UiRect apply;
    UiNavigation navigation;

    [[nodiscard]] UiRect at(float x, float y, float width, float height) const
    {
        return { panel.position + Vec2 { x, y } * scale, Vec2 { width, height } * scale };
    }
    [[nodiscard]] float visualHeight() const { return stacked ? 172.0f : 222.0f; }
    [[nodiscard]] Vec2 fields() const { return stacked ? Vec2 { 20.0f, 326.0f } : Vec2 { 318.0f, 63.0f }; }
};

void UiColorPicker::open(Vec3 initial, std::string_view title)
{
    title_ = title;
    const auto unit = [](float v) {
        return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
    };
    color_ = { unit(initial.x), unit(initial.y), unit(initial.z) };
    const auto hsv = colorValues::toHsv(color_);
    hue_ = hsv.hue;
    saturation_ = hsv.saturation;
    value_ = hsv.value;
    focus_ = svId;
    adjusting_ = false;
    pressHandled_ = false;
    panelPosition_.reset();
    headerGrab_.reset();
    fieldBounds_ = {};
    fields_ = {};
    error_.clear();
    resetFieldFocus();
    syncFields();
}

void UiColorPicker::setError(std::string_view error)
{
    error_ = error;
}

UiTextEdit* UiColorPicker::activeTextEdit()
{
    return activeField_ ? &edits_[*activeField_] : nullptr;
}

void UiColorPicker::focusField(std::size_t index)
{
    activeField_ = index;
    parsedText_ = edits_[index].text();
    focus_ = firstFieldId + index;
    adjusting_ = false;
}

bool UiColorPicker::handleTextPress(
    UiContext& ui,
    Vec2 position,
    bool extendSelection)
{
    pressHandled_ = true;
    const auto target = std::ranges::find_if(fieldBounds_, [&](UiRect bounds) {
        return ui.contains(bounds, position);
    });
    const bool hadFocus = textFocused();
    if (target == fieldBounds_.end()) {
        submitText();
        return hadFocus;
    }

    const auto index = static_cast<std::size_t>(target - fieldBounds_.begin());
    if (activeField_ != index) {
        submitText();
        if (textFocused()) return true;
        focusField(index);
    }
    fields_[index].placeCaret(
        ui, *target, edits_[index], textSize_, position, extendSelection);
    return true;
}

void UiColorPicker::submitText()
{
    if (activeField_ && updateField(true)) {
        resetFieldFocus();
        syncFields();
    }
}

void UiColorPicker::blurText()
{
    if (activeField_) {
        (void)updateField(false);
        resetFieldFocus();
        syncFields();
    }
}

void UiColorPicker::resetFieldFocus()
{
    if (auto* edit = activeTextEdit()) edit->clearComposition();
    activeField_.reset();
    caret_ = {};
    fieldError_ = false;
}

bool UiColorPicker::updateField(bool showError)
{
    auto* edit = activeTextEdit();
    if (!edit) return true;
    if (!edit->composition().text.empty()) return false;
    if (edit->text() == parsedText_) {
        fieldError_ = false;
        return true;
    }
    const auto parsed =
        colorValues::parse(edit->text(), fieldInfo[*activeField_].format);
    if (!parsed) {
        fieldError_ |= showError;
        return false;
    }
    parsedText_ = edit->text();
    fieldError_ = false;
    if (*parsed != color_) {
        color_ = *parsed;
        const auto hsv = colorValues::toHsv(color_);
        if (hsv.saturation > 0.0f) hue_ = hsv.hue;
        saturation_ = hsv.saturation;
        value_ = hsv.value;
        error_.clear();
    }
    syncFields();
    return true;
}

void UiColorPicker::syncFields()
{
    static_assert(fieldCount == fieldInfo.size());
    for (std::size_t i = 0; i < edits_.size(); ++i) {
        if (activeField_ == i) continue;
        // Every frame of a drag comes through here.
        colorValues::format(color_, fieldInfo[i].format, formatted_);
        if (edits_[i].text() != formatted_) edits_[i].setText(formatted_);
    }
}

void UiColorPicker::setHsv(float hue, float saturation, float value)
{
    resetFieldFocus();
    hue_ = std::clamp(hue, 0.0f, 359.999f);
    saturation_ = std::clamp(saturation, 0.0f, 1.0f);
    value_ = std::clamp(value, 0.0f, 1.0f);
    const Vec3 next = colorValues::fromHsv({ hue_, saturation_, value_ });
    if (next != color_) error_.clear();
    color_ = next;
    syncFields();
}

void UiColorPicker::movePanel(Frame& frame, Vec2 viewport)
{
    UiContext& ui = frame.ui;
    const float scale = frame.scale;
    const Vec2 size = frame.size * scale;
    const float margin = 12.0f * scale;
    const Vec2 headerSize { size.x, 49.0f * scale };
    const bool resized = viewport != previousViewport_ || size != previousPanelSize_;
    previousViewport_ = viewport;
    previousPanelSize_ = size;
    Vec2 position = panelPosition_.value_or((viewport - size) * 0.5f);
    if (resized) {
        position.x = std::clamp(position.x, margin, std::max(margin, viewport.x - size.x - margin));
        position.y = std::clamp(position.y, margin, std::max(margin, viewport.y - size.y - margin));
    }

    const UiRect header { position, headerSize };
    if (ui.clicked(header)) {
        frame.grabbedHeader = header;
        headerGrab_ = *ui.mousePressPosition() - position;
    }
    const auto pointer = ui.dragPosition("color.window-header", header);
    frame.headerHeld = pointer.has_value();
    if (pointer && headerGrab_) {
        if (resized && !frame.grabbedHeader) *headerGrab_ = *pointer - position;
        const Vec2 target = *pointer - *headerGrab_;
        // The panel can be moved aside even in a compact viewport. Keep the
        // header reachable, and fit the whole panel again when the viewport
        // changes.
        const float gripWidth = 128.0f * scale;
        position.x = std::clamp(target.x, margin + gripWidth - size.x, viewport.x - margin - gripWidth);
        position.y = std::clamp(target.y, margin, viewport.y - margin - headerSize.y);
    }
    if (!pointer || !ui.mouseDown()) headerGrab_.reset();
    panelPosition_ = position;
    frame.panel = { position, size };
    frame.header = { position, headerSize };

    const float width = frame.stacked ? 332.0f : 276.0f;
    frame.sv = frame.at(20.0f, 63.0f, width, frame.visualHeight());
    frame.hue = frame.at(20.0f, 78.0f + frame.visualHeight(), width, 18.0f);
    const Vec2 fields = frame.fields();
    for (std::size_t i = 0; i < fieldBounds_.size(); ++i) {
        // The first shares its line with the button that copies it.
        fieldBounds_[i] = frame.at(fields.x + 48.0f, fields.y + 49.0f * static_cast<float>(i),
            frame.size.x - fields.x - (i == 0 ? 164.0f : 68.0f), 34.0f);
    }
    frame.copy = frame.at(frame.size.x - 108.0f, fields.y, 88.0f, 34.0f);
    frame.cancel = frame.at(frame.size.x - 230.0f, frame.size.y - 58.0f, 96.0f, 38.0f);
    frame.apply = frame.at(frame.size.x - 124.0f, frame.size.y - 58.0f, 104.0f, 38.0f);
}

// Changes the color with the pointer, or with the arrow keys once Enter has
// taken hold of the square or the bar.
void UiColorPicker::adjustColor(Frame& frame)
{
    UiContext& ui = frame.ui;
    if (frame.headerHeld) adjusting_ = false;
    if (const auto pointer = ui.dragPosition("color.saturation-value", frame.sv)) {
        const UiRect& sv = frame.sv;
        frame.svHeld = ui.mouseDown();
        adjusting_ = false;
        setHsv(hue_, normalized(pointer->x, sv.position.x, sv.size.x),
            1.0f - normalized(pointer->y, sv.position.y, sv.size.y));
    }
    if (const auto pointer = ui.dragPosition("color.hue", frame.hue)) {
        frame.hueHeld = ui.mouseDown();
        adjusting_ = false;
        setHsv(360.0f * normalized(pointer->x, frame.hue.position.x, frame.hue.size.x), saturation_, value_);
    }

    frame.navigation = frame.headerHeld ? UiNavigation {} : frame.input.navigation;
    if (adjusting_) {
        frame.navigation.previous = frame.navigation.next = false;
        const float dx = static_cast<float>(frame.input.horizontalStep);
        const float dy = static_cast<float>(frame.input.verticalStep);
        if (dx == 0.0f && dy == 0.0f) return;
        if (focus_ == hueId) setHsv(std::fmod(hue_ + (dx + dy) * 3.0f + 360.0f, 360.0f), saturation_, value_);
        else setHsv(hue_, saturation_ + dx * 0.02f, value_ + dy * 0.02f);
    } else if (activeField_ && (frame.navigation.previous || frame.navigation.next)) {
        submitText();
        if (activeField_) frame.navigation.previous = frame.navigation.next = false;
    }
}

void UiColorPicker::drawColor(const Frame& frame) const
{
    UiContext& ui = frame.ui;
    const float scale = frame.scale;
    ui.panel(frame.panel, UiPanelPattern::Diamonds);
    ui.paperRect(frame.header, headerGrab_ || ui.hovered(frame.header) ? activeTitleBar : titleBar,
        headerGrab_ ? UiPaper::Pressed : UiPaper::Strip, scale);
    const UiRect title = frame.at(20.0f, 12.0f, frame.size.x - 69.0f, 32.0f);
    ui.pushClip(title);
    ui.heading(title.position, title_, ink, 25.0f * scale);
    ui.popClip();
    for (const float top : { 19.0f, 24.0f, 29.0f }) ui.rect(frame.at(frame.size.x - 34.0f, top, 14.0f, 1.0f), mutedInk);
    ui.divider(frame.at(20.0f, 49.0f, frame.size.x - 40.0f, 1.0f));

    if (focus_ == svId) drawFocus(ui, frame.sv, scale);
    if (focus_ == hueId) drawFocus(ui, frame.hue, scale);
    drawColorField(ui, frame.sv, colorValues::fromHsv({ hue_, 1.0f, 1.0f }), { saturation_, 1.0f - value_ }, scale,
        frame.svHeld ? UiPaper::Pressed : UiPaper::Handle);
    drawHueBar(ui, frame.hue, hue_, scale, frame.hueHeld ? UiPaper::Pressed : UiPaper::Handle);
    const UiRect swatch = frame.at(20.0f, 110.0f + frame.visualHeight(), 56.0f, 28.0f);
    ui.latticeSurface(swatch, opaque(color_), ink, scale);
    ui.text(swatch.position + Vec2 { 66.0f, 2.0f } * scale, tr(ShellText::ColorPreview), mutedInk, 15.0f * scale);
    if (adjusting_) {
        ui.text(swatch.position + Vec2 { 130.0f, 4.0f } * scale, tr(ShellText::ColorArrowKeys), mutedInk,
            13.0f * scale);
    }
}

void UiColorPicker::drawFields(const Frame& frame, bool pressHandled)
{
    for (std::size_t i = 0; i < fieldInfo.size(); ++i) {
        const UiRect bounds = fieldBounds_[i];
        frame.ui.text(bounds.position + Vec2 { -48.0f, 7.0f } * frame.scale, fieldInfo[i].label, mutedInk,
            14.0f * frame.scale);
        const auto result = fields_[i].draw(frame.ui, fieldInfo[i].id, bounds, edits_[i],
            {
                .focused = activeField_ == i,
                .extendSelection = frame.input.extendTextSelection,
                .pressAlreadyHandled = pressHandled,
                .textSize = textSize_,
            });
        if (activeField_ == i) caret_ = result.caret;
    }
}

// Moves the focus, and starts and ends typing and adjusting with the keyboard.
// Returns the control that was activated.
UiControlId UiColorPicker::updateFocus(const Frame& frame)
{
    std::array<UiControlRegion, headerId> regions;
    const auto add = [&](UiControlId id, UiRect bounds) { regions[id - 1] = { id, bounds }; };
    add(svId, frame.sv);
    add(hueId, frame.hue);
    for (std::size_t i = 0; i < fieldBounds_.size(); ++i) add(firstFieldId + i, fieldBounds_[i]);
    add(copyId, frame.copy);
    add(cancelId, frame.cancel);
    add(applyId, frame.apply);
    regions[headerId - 1] = { headerId, frame.grabbedHeader.value_or(frame.header), true, false };

    const auto interaction = frame.ui.resolveControls("Color picker", regions, focus_, frame.navigation);
    const UiControlId previousFocus = std::exchange(focus_, interaction.focused);
    const bool wasAdjusting = std::exchange(adjusting_, adjusting_ && isColorControl(focus_));
    const bool wasTyping = textFocused();
    const bool keyboardActivate =
        frame.navigation.activate && !frame.ui.mousePressPosition() && !interaction.released;
    if (keyboardActivate) {
        if (isColorControl(interaction.activated)) adjusting_ = !wasAdjusting;
        else if (wasTyping && interaction.activated == firstFieldId + *activeField_) submitText();
    }
    // Arrow/Tab navigation activates a field for typing. A mouse press goes
    // through its caret hit-test before controls resolve.
    const bool entered = !wasTyping && keyboardActivate && interaction.activated == focus_;
    const bool moved = focus_ != previousFocus && (frame.navigation.previous || frame.navigation.next);
    if (isField(focus_) && !textFocused() && (entered || moved)) {
        const auto index = static_cast<std::size_t>(focus_ - firstFieldId);
        focusField(index);
        edits_[index].selectAll();
    }
    return interaction.activated;
}

UiColorPickerAction UiColorPicker::drawFooter(const Frame& frame, UiControlId activated)
{
    using Command = UiColorPickerAction::Command;
    using Tone = uiControls::ButtonTone;
    UiContext& ui = frame.ui;
    const auto button = [&](UiControlId id, UiRect bounds, std::string_view label, Tone tone = Tone::Normal) {
        return uiControls::button(ui, bounds, label,
            { .tone = tone, .focused = focus_ == id, .activate = activated == id,
                .contentScale = 0.73f * frame.scale });
    };
    const bool copied = button(copyId, frame.copy, tr(ShellText::ColorCopyHex));
    const bool cancelled = button(cancelId, frame.cancel, tr(CommonText::Cancel));
    const bool submitted = button(applyId, frame.apply, tr(CommonText::Apply), Tone::Accent);
    if (submitted || copied) submitText();
    const UiRect error = frame.at(20.0f, frame.size.y - 86.0f, frame.size.x - 40.0f, 23.0f);
    ui.pushClip(error);
    ui.text(error.position, fieldError_ ? tr(ShellText::ColorInvalidValue) : std::string_view(error_), errorInk,
        15.0f * frame.scale);
    ui.popClip();
    if (cancelled) return { .command = Command::Cancel };
    // A field that holds no color keeps the picker open.
    if (activeField_) return {};
    if (submitted) return { .command = Command::Apply, .color = color_ };
    if (copied) return { .command = Command::CopyHex, .hex = colorValues::format(color_, Format::Hex) };
    return {};
}

UiColorPickerAction UiColorPicker::draw(
    UiContext& ui,
    Vec2 viewport,
    float scale,
    const UiColorPickerInput& input)
{
    Frame frame { .ui = ui, .input = input };
    frame.stacked = viewport.x < 540.0f * scale && viewport.y > viewport.x;
    frame.size = frame.stacked ? Vec2 { 372.0f, 652.0f } : Vec2 { 608.0f, 450.0f };
    frame.scale = std::min(
        { scale, viewport.x / (frame.size.x + 24.0f), viewport.y / (frame.size.y + 24.0f) });
    if (!std::isfinite(frame.scale) || frame.scale <= 0.0f) return {};
    textSize_ = 17.0f * frame.scale;
    movePanel(frame, viewport);

    bool pressHandled = std::exchange(pressHandled_, false);
    if (const auto press = ui.mousePressPosition(); press && !pressHandled) {
        if (frame.grabbedHeader) submitText();
        else (void)handleTextPress(ui, *press, input.extendTextSelection);
        pressHandled_ = false;
        pressHandled = true;
    }
    (void)updateField(false);
    adjustColor(frame);

    const UiContext::Popup popup(ui, UiPopup::ColorPicker);
    drawColor(frame);
    drawFields(frame, pressHandled);
    return drawFooter(frame, updateFocus(frame));
}

} // namespace sokoban
