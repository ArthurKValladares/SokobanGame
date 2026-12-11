#include "engine/ui/SelectorPrompt.hpp"

#include "engine/ui/Ui.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <cctype>
#include <utility>
#include <variant>

namespace sokoban {
namespace {

std::string uppercase(std::string value)
{
    std::ranges::transform(value, value.begin(), [](unsigned char character) {
        return static_cast<char>(std::toupper(character));
    });
    return value;
}

std::string compactBindingLabel(const InputBinding& binding)
{
    if (const auto* keyboard = std::get_if<KeyboardBinding>(&binding)) {
        return keyModifierPrefix(keyboard->modifiers) + keyboard->scancode;
    }
    if (const auto* button = std::get_if<GamepadButtonBinding>(&binding)) {
        if (button->button == "south") return "A";
        if (button->button == "east") return "B";
        if (button->button == "west") return "X";
        if (button->button == "north") return "Y";
        if (button->button == "rightshoulder") return "RB";
        if (button->button == "leftshoulder") return "LB";
        return uppercase(button->button);
    }
    const auto& axis = std::get<GamepadAxisBinding>(binding);
    return uppercase(axis.axis) +
        (axis.direction == AxisDirection::Negative ? "-" : "+");
}

} // namespace

std::optional<std::string> SelectorPrompt::bindingLabel(
    const InputBindings& bindings,
    InputAction action,
    BindingDeviceClass activeDevice)
{
    const std::optional<InputBinding> selected =
        binding(bindings, action, activeDevice);
    if (!selected) return std::nullopt;
    std::string label = compactBindingLabel(*selected);
    return label.empty() ? std::nullopt
                         : std::optional<std::string> { std::move(label) };
}

std::optional<InputBinding> SelectorPrompt::binding(
    const InputBindings& bindings,
    InputAction action,
    BindingDeviceClass activeDevice)
{
    const auto* selected = bindingView(bindings, action, activeDevice);
    return selected ? std::optional<InputBinding>(*selected) : std::nullopt;
}

std::string_view SelectorPrompt::bindingLabel(
    const InputBindings& bindings,
    InputAction action,
    BindingDeviceClass activeDevice,
    FrameArena& arena)
{
    const auto* selected = bindingView(bindings, action, activeDevice);
    if (!selected) return {};
    const auto visit = [&](auto append) {
        if (const auto* keyboard = std::get_if<KeyboardBinding>(selected)) {
            if ((keyboard->modifiers & keyModifierCtrl) != 0U)
                append("Ctrl+", false);
            if ((keyboard->modifiers & keyModifierShift) != 0U)
                append("Shift+", false);
            if ((keyboard->modifiers & keyModifierAlt) != 0U)
                append("Alt+", false);
            append(keyboard->scancode, false);
        } else if (
            const auto* button = std::get_if<GamepadButtonBinding>(selected)) {
            const auto name = std::string_view(button->button);
            if (name == "south")
                append("A", false);
            else if (name == "east")
                append("B", false);
            else if (name == "west")
                append("X", false);
            else if (name == "north")
                append("Y", false);
            else if (name == "rightshoulder")
                append("RB", false);
            else if (name == "leftshoulder")
                append("LB", false);
            else
                append(name, true);
        } else {
            const auto& axis = std::get<GamepadAxisBinding>(*selected);
            append(axis.axis, true);
            append(
                axis.direction == AxisDirection::Negative ? "-" : "+", false);
        }
    };
    std::size_t size = 0;
    visit([&](std::string_view part, bool) { size += part.size(); });
    char* const label = arena.allocateUninitialized<char>(size);
    if (!label) return {};
    std::size_t offset = 0;
    visit([&](std::string_view part, bool upper) {
        for (unsigned char character : part) {
            label[offset++] = upper ? static_cast<char>(std::toupper(character))
                                    : static_cast<char>(character);
        }
    });
    return { label, size };
}

const InputBinding* SelectorPrompt::bindingView(
    const InputBindings& bindings,
    InputAction action,
    BindingDeviceClass activeDevice)
{
    const std::vector<InputBinding>& actionBindings =
        bindings.forAction(action);
    auto found = action == InputAction::MenuConfirm &&
            activeDevice == BindingDeviceClass::Keyboard
        ? std::ranges::find_if(
              actionBindings,
              [](const InputBinding& binding) {
                  const auto* keyboard = std::get_if<KeyboardBinding>(&binding);
                  return keyboard && keyboard->scancode == "Space";
              })
        : actionBindings.end();
    if (found == actionBindings.end()) {
        found = std::ranges::find_if(
            actionBindings, [&](const InputBinding& binding) {
                return bindingDeviceClass(binding) == activeDevice;
            });
    }
    if (found == actionBindings.end()) {
        found = actionBindings.begin();
    }
    if (found == actionBindings.end()) {
        return nullptr;
    }
    return &*found;
}

namespace {

// Both the atlas and text fallback use one marker. Its tail points at the
// selector even when the label has to shift away from a viewport edge.
void drawSelectorMarker(
    UiContext& ui,
    Vec2 tip,
    std::string_view enterLabel,
    std::string_view previewLabel,
    const InputPromptGlyph* enterGlyph,
    const InputPromptGlyph* previewGlyph,
    float uiScale)
{
    const UiRect clip = ui.currentClip();
    if (clip.size.x <= 0.0f || clip.size.y <= 0.0f) return;
    const float scale =
        std::min({ uiScale, clip.size.x / 244.0f, clip.size.y / 64.0f });
    tip.y = std::clamp(tip.y, clip.position.y + 51.0f * scale, clip.position.y + clip.size.y);
    const float textSize = 18.0f * scale;
    const bool hasPreview = previewGlyph || !previewLabel.empty();
    const auto keyWidth = [&](const InputPromptGlyph* glyph,
                              std::string_view label) {
        return glyph ? 32.0f * scale
                     : std::clamp(
                           ui.measureText(label, textSize).x + 8.0f * scale,
                           22.0f * scale,
                           80.0f * scale);
    };
    const float enterWidth = keyWidth(enterGlyph, enterLabel);
    const float previewWidth = keyWidth(previewGlyph, previewLabel);
    const float width = 40.0f * scale + enterWidth +
        (hasPreview ? 34.0f * scale + previewWidth : 0.0f);
    const float left = std::clamp(
        tip.x - width * 0.5f,
        clip.position.x,
        clip.position.x + clip.size.x - width);
    const UiRect badge { { left, tip.y - 51.0f * scale },
                         { width, 40.0f * scale } };
    // A flat map label points at the world. Only fallback keycaps carry
    // the stepped control outline used for bindings elsewhere.
    ui.rect(badge, uiTheme::brass, 2.0f * scale);
    ui.rect(
        { badge.position + Vec2 { 1, 1 } * scale,
          badge.size - Vec2 { 2, 2 } * scale },
        uiTheme::ink,
        1.0f * scale);
    const auto key = [&](float x,
                         float w,
                         const InputPromptGlyph* glyph,
                         std::string_view label) {
        const UiRect bounds { badge.position + Vec2 { x, 4.0f * scale },
                              { w, 32.0f * scale } };
        if (glyph) {
            drawInputPromptGlyph(ui, bounds, *glyph);
        } else {
            ui.latticeSurface(bounds, uiTheme::paper, uiTheme::rule, scale);
            const float measured = ui.measureText(label, textSize).x;
            const float fit = measured > 0.0f
                ? std::min(1.0f, (w - 6.0f * scale) / measured)
                : 1.0f;
            ui.centeredText(bounds, label, uiTheme::ink, textSize * fit);
        }
    };
    key(7.0f * scale, enterWidth, enterGlyph, enterLabel);
    const Vec2 arrow =
        badge.position + Vec2 { 19.0f * scale + enterWidth, 21.0f * scale };
    const float stroke = 1.8f * scale;
    ui.line(
        arrow + Vec2 { 0, -8 } * scale,
        arrow + Vec2 { 0, 5 } * scale,
        uiTheme::onAccent,
        stroke);
    for (float side : { -1.0f, 1.0f })
        ui.line(
            arrow + Vec2 { side * 5, 0 } * scale,
            arrow + Vec2 { 0, 5 } * scale,
            uiTheme::onAccent,
            stroke);

    if (hasPreview) {
        ui.rect(
            { badge.position +
                  Vec2 { enterWidth + 34.0f * scale, 9.0f * scale },
              { scale, 22.0f * scale } },
            uiTheme::brass);
        key(42.0f * scale + enterWidth,
            previewWidth,
            previewGlyph,
            previewLabel);
        const Vec2 eye =
            badge.position + Vec2 { width - 17.0f * scale, 20.0f * scale };
        for (float side : { -1.0f, 1.0f }) {
            const Vec2 edge = eye + Vec2 { side * 8.0f, 0 } * scale;
            ui.line(
                edge, eye + Vec2 { 0, -5 } * scale, uiTheme::onAccent, stroke);
            ui.line(
                edge, eye + Vec2 { 0, 5 } * scale, uiTheme::onAccent, stroke);
        }
        ui.rect(
            { eye - Vec2 { 2, 2 } * scale, Vec2 { 4, 4 } * scale },
            uiTheme::onAccent,
            2.0f * scale);
    }
    const float tailX =
        std::clamp(tip.x, left + 5.0f * scale, left + width - 5.0f * scale);
    ui.line(
        { tailX, badge.position.y + badge.size.y },
        { tailX, tip.y - 2.0f * scale },
        uiTheme::brass,
        stroke);
    ui.rect(
        { { tailX - 2.0f * scale, tip.y - 4.0f * scale },
          Vec2 { 4, 4 } * scale },
        uiTheme::brass);
}

} // namespace

void SelectorPrompt::draw(
    UiContext& ui,
    Vec2 arrowTip,
    std::string_view enterBindingLabel,
    std::string_view previewBindingLabel,
    float uiScale)
{
    if (!enterBindingLabel.empty())
        drawSelectorMarker(
            ui,
            arrowTip,
            enterBindingLabel,
            previewBindingLabel,
            nullptr,
            nullptr,
            uiScale);
}

void SelectorPrompt::draw(
    UiContext& ui,
    Vec2 arrowTip,
    const InputPromptGlyph& enterBinding,
    const InputPromptGlyph& previewBinding,
    float uiScale)
{
    drawSelectorMarker(ui, arrowTip, {}, {}, &enterBinding, &previewBinding, uiScale);
}

UiRect PuzzlePreviewOverlay::previewRect(Vec2 viewport)
{
    const Vec2 size { viewport.x * scale, viewport.y * scale };
    return {
        { (viewport.x - size.x) * 0.5f, (viewport.y - size.y) * 0.5f },
        size,
    };
}

void PuzzlePreviewOverlay::draw(UiContext& ui, Vec2 viewport)
{
    const UiRect inset = previewRect(viewport);

    // Composite the untouched main scene over the entire preview through one
    // continuous rounded-rectangle mask. The shader keeps the preview fully
    // transparent at the rounded perimeter, then smoothly reveals it inward.
    // Scale the feather with the window so larger previews do not regain a
    // comparatively narrow, harsh edge.
    const float fadeWidth =
        std::clamp(std::min(viewport.x, viewport.y) * 0.08f, 64.0f, 104.0f);
    // Keep the radius larger than the feather. Otherwise the inward opacity
    // contours run out of curvature before the fade finishes and the fully
    // visible preview regains a subtly square corner.
    const float cornerRadius = fadeWidth * 1.5f;
    const UiRect sceneUv {
        {
            inset.position.x / viewport.x,
            inset.position.y / viewport.y,
        },
        {
            inset.size.x / viewport.x,
            inset.size.y / viewport.y,
        },
    };
    ui.sceneImage(
        inset,
        sceneUv,
        { 1.0f, 1.0f, 1.0f, 1.0f },
        { inset.size.x, inset.size.y, fadeWidth, cornerRadius });
}

} // namespace sokoban
