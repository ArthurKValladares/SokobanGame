#include "engine/ui/OptionsMenu.hpp"

#include "engine/ArenaText.hpp"
#include "engine/render/RenderResolution.hpp"
#include "engine/text/ShellText.hpp"
#include "engine/ui/InputPrompts.hpp"
#include "engine/ui/MenuKit.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiLayout.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace sokoban {
namespace {

using Kind = OptionsMenuRowKind;
using Page = OptionsMenuPage;

std::string_view pageTitle(Page page)
{
    switch (page) {
    case Page::Main: break;
    case Page::Graphics: return tr(ShellText::OptionsGraphics);
    case Page::Audio: return tr(ShellText::OptionsAudio);
    case Page::Controls: return tr(ShellText::OptionsControls);
    case Page::EditorControls: return tr(ShellText::OptionsEditorControlsTitle);
    case Page::QuitConfirmation: return tr(ShellText::OptionsQuitGameQuestion);
#if SOKOBAN_ENABLE_DEBUG_UI
    case Page::Developer: return "Developer Menu";
    case Page::WipeConfirmation: return "Wipe off saves?";
#endif
    }
    return tr(ShellText::Options);
}

std::string_view pageMessage(const OptionsMenuState& state)
{
    if (state.page == Page::QuitConfirmation) return tr(ShellText::OptionsReturnToDesktop);
#if SOKOBAN_ENABLE_DEBUG_UI
    if (state.page == Page::WipeConfirmation)
        return "Erase all campaign play saves and restart the main campaign? Settings and Maker work are kept.";
    if (state.page == Page::Developer) return state.wipeError;
#endif
    return {};
}

// ---------------------------------------------------- Where everything goes

constexpr float headerGap = 16.0f;
constexpr float searchHeight = 38.0f;
constexpr float searchGap = 10.0f;
constexpr float messageTextSize = 20.0f;
constexpr float messageLineHeight = 26.0f;

// The heights of a row's parts, in UI pixels at a scale of one.
struct RowSizes {
    float button = 44.0f; // Toggles and bindings too.
    float caption = 30.0f;
    float choices = 52.0f;
    float slider = 34.0f;
    float sliderGap = 8.0f;
    float customSlider = 32.0f;
    float customDetail = 24.0f;
    float gap = 10.0f;
};

RowSizes rowSizes(Page page)
{
    switch (page) {
    case Page::Main: return { .gap = 5.0f };
    case Page::Graphics:
        return { .button = 32.0f, .caption = 20.0f, .choices = 28.0f, .slider = 24.0f, .sliderGap = 4.0f,
            .customSlider = 24.0f, .customDetail = 16.0f, .gap = 3.0f };
    case Page::Controls:
    case Page::EditorControls: return { .button = 35.0f, .gap = 2.0f };
    default: return {};
    }
}

struct RowLayout {
    UiLayoutNode divider {};
    UiLayoutNode primary {};
    UiLayoutNode control {};
    UiLayoutNode detail {};
};

bool hasNode(UiLayoutNode node)
{
    return node != 0;
}

struct PageLayout {
    menuKit::MenuPage page;
    FrameArray<RowLayout> rows;
    UiLayoutNode search {};
    UiLayoutNode message {};
    UiLayoutNode hint {};

    [[nodiscard]] UiRect rect(UiLayoutNode node) const { return page.tree.rect(node); }
};

PageLayout layoutPage(FrameArena& arena, const FrameArray<OptionsMenuRow>& rows, Page page,
    float messageHeight, float scale)
{
    PageLayout layout {
        .page = menuKit::MenuPage(headerGap, false, scale, &arena),
        .rows = FrameArray<RowLayout>(arena, rows.size()),
    };
    UiLayoutTree& tree = layout.page.tree;
    const RowSizes sizes = rowSizes(page);
    const bool hasBindings = optionsPageHasBindings(page);
    if (hasBindings) {
        layout.search = tree.item(tree.root(), searchHeight * scale);
        tree.spacer(tree.root(), searchGap * scale);
    }
    layout.message = tree.item(tree.root(), messageHeight * scale);

    for (std::size_t index = 0; index < rows.size(); ++index) {
        const OptionsMenuRow& row = rows[index];
        RowLayout parts;
        if (row.flexibleSpaceBefore) {
            if (hasBindings) {
                layout.hint = tree.item(tree.root(), 22.0f * scale);
                tree.spacer(tree.root(), 4.0f * scale);
            }
            tree.flexibleSpacer(tree.root());
        }
        if (row.dividerBefore) {
            parts.divider = tree.item(tree.root(), scale);
            tree.spacer(tree.root(), 20.0f * scale);
        }
        const auto column = [&](float gap) {
            return tree.column(tree.root(), UiLayoutSize::content(), gap * scale);
        };
        switch (row.kind) {
        case Kind::Tabs: parts.primary = tree.item(tree.root(), 44.0f * scale); break;
        case Kind::SegmentedChoice:
        case Kind::StepperChoice:
        case Kind::Slider: {
            const bool slider = row.kind == Kind::Slider;
            const UiLayoutNode group = column(slider ? sizes.sliderGap : 4.0f);
            parts.primary = tree.item(group, sizes.caption * scale);
            parts.control = tree.item(group, (slider ? sizes.slider : sizes.choices) * scale);
            break;
        }
        case Kind::CustomRenderScale: {
            const UiLayoutNode group = column(4.0f);
            parts.primary = tree.item(group, sizes.button * scale);
            parts.control = tree.item(group, sizes.customSlider * scale);
            parts.detail = tree.item(group, sizes.customDetail * scale);
            break;
        }
        case Kind::Button:
        case Kind::Toggle:
        case Kind::Binding: parts.primary = tree.item(tree.root(), sizes.button * scale); break;
        }
        if (index + 1 < rows.size() && !rows[index + 1].flexibleSpaceBefore)
            tree.spacer(tree.root(), sizes.gap * scale);
        (void)layout.rows.push_back(parts);
    }
    return layout;
}

float rowBottom(const PageLayout& layout, const RowLayout& row)
{
    const UiRect last = layout.rect(
        hasNode(row.detail) ? row.detail : hasNode(row.control) ? row.control : row.primary);
    return last.position.y + last.size.y;
}

// --------------------------------------------------------- Drawing the rows

using Intent = std::optional<OptionsMenuIntent>;

// What the rows are drawn with, and the one being drawn.
struct RowDraw {
    UiContext& ui;
    const PageLayout& layout;
    Vec2 viewport;
    const OptionsMenuState& state;
    const UserSettings& settings;
    const InputPromptCatalog* prompts;
    const GamepadPresentation* gamepad;
    float scale;
    const OptionsMenuRow& row;
    const RowLayout& parts;
    bool focused;

    [[nodiscard]] UiRect primary() const { return layout.rect(parts.primary); }
    [[nodiscard]] UiRect control() const { return layout.rect(parts.control); }
    [[nodiscard]] std::string_view controlId() const
    {
        return joinText(ui.frameArena(), { "options.row.", static_cast<int>(row.id) });
    }
    [[nodiscard]] FrameArray<uiControls::ChoiceOption> choices() const
    {
        FrameArray<uiControls::ChoiceOption> result(ui.frameArena(), row.choices.size());
        for (const OptionsMenuChoice& choice : row.choices) (void)result.push_back({ choice.value, choice.label });
        return result;
    }
};

uiControls::ButtonTone buttonTone(OptionsMenuRowTone tone)
{
    switch (tone) {
    case OptionsMenuRowTone::Normal: break;
    case OptionsMenuRowTone::Accent: return uiControls::ButtonTone::Accent;
    case OptionsMenuRowTone::Danger: return uiControls::ButtonTone::Danger;
    }
    return uiControls::ButtonTone::Normal;
}

// The caption and active value share one ink strip. The control beneath it
// still owns pointer input, including the entire slider drag gesture.
void drawCaption(const RowDraw& d, std::string_view value = {})
{
    const UiRect heading = d.primary();
    const auto face = uiControls::drawButtonSurface(d.ui, heading,
        { .focused = d.focused && d.row.enabled, .enabled = d.row.enabled, .quiet = true }, d.scale);
    const float padding = 14.0f * d.scale;
    const float size = std::min(22.0f * d.scale, heading.size.y * 0.82f);
    const float valueWidth = value.empty() ? 0.0f : d.ui.measureText(value, size * 0.9f).x + padding;
    menuKit::leadingText(d.ui, heading, d.row.label, face.ink, size, padding,
        heading.size.x - 2.0f * padding - valueWidth);
    if (!value.empty()) menuKit::trailingText(d.ui, heading, value, face.ink, size * 0.9f, padding);
}

Intent drawSegmentedControl(const RowDraw& d, UiRect bounds)
{
    int value = d.row.choiceValue;
    if (!uiControls::segmentedControl(
            d.ui, bounds, d.choices(), value, { .focused = d.focused, .contentScale = d.scale })) {
        return std::nullopt;
    }
    return options::intent::SelectChoice { d.row.id, value };
}

Intent drawStepper(const RowDraw& d)
{
    // The caption owns keyboard focus. Only the arrow under the pointer
    // should display a preview.
    drawCaption(d);
    int value = d.row.choiceValue;
    if (!uiControls::choiceStepper(d.ui, d.control(), d.choices(), value, false, d.scale)) return std::nullopt;
    return options::intent::SelectChoice { d.row.id, value };
}

Intent drawButton(const RowDraw& d)
{
    bool clicked = false;
    if (d.state.page == Page::Main) {
        const bool opensPage = d.row.id != OptionsMenuRowId::Back && d.row.id != OptionsMenuRowId::Quit;
        const UiRect bounds = d.primary();
        menuKit::drawMenuRow(d.ui, bounds, d.row.label, d.focused, d.ui.hovered(bounds),
            d.row.tone == OptionsMenuRowTone::Danger, opensPage, d.scale, d.row.enabled);
        clicked = d.row.enabled && d.ui.clicked(bounds);
    } else {
        clicked = uiControls::button(d.ui, d.primary(), d.row.label,
            { .tone = buttonTone(d.row.tone), .focused = d.focused, .enabled = d.row.enabled,
                .contentScale = d.scale });
    }
    return clicked ? Intent(options::intent::ActivateRow { d.row.id }) : std::nullopt;
}

Intent drawToggle(const RowDraw& d, bool focused, bool enabled)
{
    bool value = d.row.toggleValue;
    if (!uiControls::checkbox(d.ui, d.primary(), d.row.label, value, focused, false, d.scale, enabled))
        return std::nullopt;
    return options::intent::SetToggle { d.row.id, value };
}

bool drawSliderControl(const RowDraw& d, float& value)
{
    return uiControls::slider(d.ui, d.controlId(), d.control(), value, d.row.sliderMinimum, d.row.sliderMaximum,
        d.focused && d.row.enabled, d.row.enabled, d.scale);
}

Intent drawSlider(const RowDraw& d)
{
    float value = d.row.sliderValue;
    const bool changed = drawSliderControl(d, value);
    FrameArena& arena = d.ui.frameArena();
    if (d.row.sliderDisplay == OptionsMenuSliderDisplay::ExposureEv) {
        const int tenths = static_cast<int>(std::round(d.row.sliderValue * 10.0f));
        const std::string_view sign = tenths > 0 ? "+" : tenths < 0 ? "-" : "";
        const auto stops = joinText(arena, { sign, std::abs(tenths) / 10, ".", std::abs(tenths) % 10 });
        drawCaption(d, trf(arena, ShellText::OptionsExposureValue, { { "value", stops } }));
    } else {
        drawCaption(d, joinText(arena, { static_cast<int>(std::round(value * 100.0f)), "%" }));
    }
    // The knob and caption can follow the captured pointer every frame. Keep
    // the menu's own size until release, including a release off the panel.
    if (!changed || (d.row.id == OptionsMenuRowId::UiScale && d.ui.mouseDown())) return std::nullopt;
    return options::intent::SetSlider { d.row.id, value, true, d.ui.firstAdjustmentOfGesture() };
}

// The render scale of the player's own, and the resolution it comes to.
Intent drawCustomRenderScale(const RowDraw& d)
{
    Intent intent = drawToggle(d, d.focused, true);
    float value = d.row.sliderValue;
    if (drawSliderControl(d, value)) {
        intent = options::intent::SetSlider {
            d.row.id, value, !d.ui.mouseDown(), d.ui.firstAdjustmentOfGesture() };
    } else if (d.state.customRenderScalePreview && !d.ui.mouseDown()) {
        intent = options::intent::SetSlider {
            d.row.id, static_cast<float>(*d.state.customRenderScalePreview) / 100.0f, true, false };
    }

    FrameArena& arena = d.ui.frameArena();
    const int percent = static_cast<int>(std::round(d.row.sliderValue * 100.0f));
    const PixelExtent internal = scaledRenderExtent(
        {
            .width = static_cast<uint32_t>(std::max(d.viewport.x, 0.0f)),
            .height = static_cast<uint32_t>(std::max(d.viewport.y, 0.0f)),
        },
        d.row.enabled ? percent : d.settings.video.renderScalePercent);
    const UiRect detail = d.layout.rect(d.parts.detail);
    const float size = std::min(detail.size.y, 18.0f * d.scale);
    d.ui.text(detail.position,
        trf(arena, ShellText::OptionsInternalResolution,
            { { "width", internal.width }, { "height", internal.height } }),
        uiTheme::mutedInk, size);
    menuKit::trailingText(d.ui, detail,
        d.row.enabled ? joinText(arena, { percent, "%" })
                      : trf(arena, ShellText::OptionsPercentSaved, { { "percent", percent } }),
        uiTheme::mutedInk, size);
    return intent;
}

// The glyphs of an action's bindings on the device shown, or none when one
// of them has no glyph.
ArenaArray<const SvgIcon*> bindingGlyphs(const RowDraw& d, InputAction action)
{
    const auto& bindings = d.settings.input.forAction(action);
    ArenaArray<const SvgIcon*> glyphs(d.ui.frameArena(), bindings.size());
    if (!d.prompts) return glyphs;
    const GamepadPresentation noGamepad;
    for (const InputBinding& binding : bindings) {
        if (bindingDeviceClass(binding) != d.state.controlsBindingDevice) continue;
        const SvgIcon* glyph = d.prompts->glyphForBinding(binding, d.gamepad ? *d.gamepad : noGamepad);
        if (!glyph) {
            glyphs.clear();
            break;
        }
        glyphs.push_back(glyph);
    }
    return glyphs;
}

// One input binding, including the capture state while it is being rebound.
Intent drawBinding(const RowDraw& d)
{
    UiContext& ui = d.ui;
    const UiRect bounds = d.primary();
    const auto tone = buttonTone(d.row.tone);
    const bool clicked =
        uiControls::button(ui, bounds, "", { .tone = tone, .focused = d.focused, .contentScale = d.scale });
    const Intent intent = clicked ? Intent(options::intent::ActivateRow { d.row.id }) : std::nullopt;
    const auto action = optionsRowAction(d.row.id);
    if (!action) return intent;

    const float padding = 16.0f * d.scale;
    const float contentWidth = std::max(bounds.size.x - padding * 2.0f - 12.0f * d.scale, 0.0f);
    const float labelWidth = contentWidth * 0.43f;
    const float bindingWidth = contentWidth - labelWidth;
    const auto ink = uiControls::buttonInk(tone, d.focused);
    menuKit::leadingText(ui, bounds, d.row.label, ink, 20.0f * d.scale, padding, labelWidth);

    const bool capturing = d.state.capturingAction == action;
    if (!capturing) {
        if (const auto glyphs = bindingGlyphs(d, *action); !glyphs.empty()) {
            const float gap = 5.0f * d.scale;
            const float count = static_cast<float>(glyphs.size());
            const float size = std::max(0.0f, std::min({ 36.0f * d.scale, bounds.size.y - 4.0f * d.scale,
                (bindingWidth - (count - 1.0f) * gap) / count }));
            float x = bounds.position.x + bounds.size.x - padding - (count * size + (count - 1.0f) * gap);
            const float y = bounds.position.y + (bounds.size.y - size) * 0.5f;
            for (const SvgIcon* glyph : glyphs) {
                ui.svgIcon({ { x, y }, { size, size } }, *glyph, ink);
                x += size + gap;
            }
            return intent;
        }
    }
    const auto device = d.state.controlsBindingDevice;
    const std::string_view text = !capturing
        ? actionBindingsDisplay(d.settings.input, *action, device, ui.frameArena())
        : tr(device == BindingDeviceClass::Keyboard ? ShellText::OptionsPressKey
                                                    : ShellText::OptionsPressControllerInput);
    menuKit::trailingText(ui, bounds, text, d.focused || capturing ? ink : uiTheme::mutedInk,
        menuKit::fittedTextSize(ui, text, 16.0f * d.scale, bindingWidth), padding);
    return intent;
}

Intent drawRow(const RowDraw& d)
{
    switch (d.row.kind) {
    case Kind::Tabs: return drawSegmentedControl(d, d.primary());
    case Kind::Button: return drawButton(d);
    case Kind::Toggle: return drawToggle(d, d.focused && d.row.enabled, d.row.enabled);
    case Kind::SegmentedChoice: drawCaption(d); return drawSegmentedControl(d, d.control());
    case Kind::StepperChoice: return drawStepper(d);
    case Kind::Slider: return drawSlider(d);
    case Kind::CustomRenderScale: return drawCustomRenderScale(d);
    case Kind::Binding: return drawBinding(d);
    }
    return std::nullopt;
}

// The line under a list of bindings that says what to do.
void drawBindingsHint(UiContext& ui, UiRect bounds, const FrameArray<OptionsMenuRow>& rows,
    const OptionsMenuState& state, float scale)
{
    const bool empty = !state.controlsFilter.empty() &&
        std::ranges::none_of(rows, [](const OptionsMenuRow& row) { return row.kind == Kind::Binding; });
    const std::string_view hint = tr(!state.capturingAction
            ? (empty ? ShellText::OptionsNoMatchingActions : ShellText::OptionsRemapHint)
            : state.page == Page::EditorControls ? ShellText::OptionsChordHint
                                                 : ShellText::OptionsCaptureCancelHint);
    ui.centeredText(bounds, hint, uiTheme::mutedInk,
        menuKit::fittedTextSize(ui, hint, 17.0f * scale, bounds.size.x));
}

} // namespace

void OptionsMenuView::prepareControlsSearch(const OptionsMenuState& state)
{
    const auto page = state.open && optionsPageHasBindings(state.page) ? std::optional(state.page) : std::nullopt;
    if (searchPage_ != page) {
        searchPage_ = page;
        search_.hide();
        search_.edit().setText(page ? std::string_view(state.controlsFilter) : std::string_view {});
    }
    if (state.capturingAction) blurControlsSearch();
}

bool OptionsMenuView::focusControlsSearch(const OptionsMenuState& state)
{
    prepareControlsSearch(state);
    if (!searchPage_ || state.capturingAction) return false;
    search_.focus();
    search_.edit().selectAll();
    return true;
}

bool OptionsMenuView::handleControlsSearchPress(
    UiContext& ui,
    const OptionsMenuState& state,
    Vec2 position,
    bool extendSelection)
{
    prepareControlsSearch(state);
    return searchPage_ && !state.capturingAction && search_.handlePress(ui, position, extendSelection);
}

bool OptionsMenuView::controlsSearchFocused(const OptionsMenuState& state) const
{
    return search_.focused() && state.open && searchPage_ == state.page && !state.capturingAction;
}

UiTextEdit* OptionsMenuView::activeTextEdit(const OptionsMenuState& state)
{
    return controlsSearchFocused(state) ? &search_.edit() : nullptr;
}

std::optional<std::string_view> OptionsMenuView::controlsSearchQuery(const OptionsMenuState& state) const
{
    if (!state.open || searchPage_ != state.page) return std::nullopt;
    return search_.text();
}

bool OptionsMenuView::revealSelection(
    const OptionsMenuState& state, std::optional<OptionsMenuRowId> selected, Vec2 viewport, float uiScale)
{
    const bool newList = scrollPage_ != state.page || lastControlsFilter_ != state.controlsFilter;
    if (newList) {
        scroll_ = {};
        scrollPage_ = state.page;
        lastControlsFilter_ = state.controlsFilter;
    }
    const bool moved = lastSelectedRow_ != selected || lastScrollViewport_ != viewport || lastUiScale_ != uiScale;
    lastSelectedRow_ = selected;
    lastScrollViewport_ = viewport;
    lastUiScale_ = uiScale;
    return newList || moved;
}

std::optional<OptionsMenuIntent> OptionsMenuView::draw(
    UiContext& ui,
    Vec2 viewport,
    const OptionsMenuState& state,
    const UserSettings& settings,
    const InputPromptCatalog* inputPrompts,
    const GamepadPresentation* gamepad,
    OptionsMenuViewInput input)
{
    prepareControlsSearch(state);
    if (!state.open) {
        scrollPage_.reset();
        return std::nullopt;
    }

    const UiContext::Popup popup(ui, UiPopup::Options);
    ui.rect({ {}, viewport }, uiTheme::veil);
    FrameArena& arena = ui.frameArena();
    const auto rows = optionsMenuRows(state, settings, &arena);
    const bool hasBindings = optionsPageHasBindings(state.page);
    const float uiScale = settings.video.uiScale();
    const float panelWidth = (hasBindings || state.page == Page::Graphics ? 560.0f : 456.0f) * uiScale;

    const std::string_view message = pageMessage(state);
    const float messageWidth = std::max(1.0f, std::min(panelWidth, viewport.x - 32.0f) / uiScale - 84.0f);
    const auto& messageLines = ui.wrapText(message, messageWidth, messageTextSize);
    const float messageHeight =
        message.empty() ? 0.0f : messageLineHeight * static_cast<float>(messageLines.size()) + 16.0f;

    // Measure first so short pages still fit in one panel. Long pages scroll
    // below the title once further scaling would make controls hard to read.
    // Search should never move the field while someone is typing, so the panel
    // is the size of the unfiltered page.
    const auto heightOf = [&](const FrameArray<OptionsMenuRow>& all) {
        return layoutPage(arena, all, state.page, messageHeight, 1.0f).page.tree.minimumSize().y;
    };
    const float requiredHeight = hasBindings && !state.controlsFilter.empty()
        ? heightOf(optionsMenuRows(state, settings, &arena, {}))
        : heightOf(rows);
    constexpr float minimumReadableScale = 0.85f;
    const float scale = uiScale * std::clamp(
        std::max(viewport.y - 32.0f, 1.0f) / std::max(requiredHeight, 1.0f), minimumReadableScale, 1.0f);
    const UiRect panel = menuKit::centeredPanel(viewport, panelWidth, requiredHeight * scale);
    ui.panel(panel, UiPanelPattern::Diamonds);

    PageLayout layout = layoutPage(arena, rows, state.page, messageHeight, scale);
    UiRect content = panel;
    content.size.y = std::max(panel.size.y, layout.page.tree.minimumSize().y);
    layout.page.tree.arrange(content);
    layout.page.drawHeader(ui, pageTitle(state.page), 36.0f * scale);

    const UiRect divider = layout.rect(layout.page.divider);
    float bodyTop = divider.position.y + divider.size.y;
    if (hasBindings) {
        const UiRect bounds = layout.rect(layout.search);
        (void)search_.draw(ui, "options.controls.search", bounds,
            {
                .enabled = !state.capturingAction,
                .extendSelection = input.extendTextSelection,
                .placeholder = tr(ShellText::OptionsSearchActions),
                .textSize = 18.0f * scale,
            });
        bodyTop = bounds.position.y + bounds.size.y + searchGap * scale;
    }

    const auto selected = static_cast<std::size_t>(state.selectedRow);
    const bool reveal = revealSelection(state,
        selected < rows.size() ? std::optional(rows[selected].id) : std::nullopt, viewport, uiScale);
    const float overflow = content.size.y - panel.size.y;
    const bool scrollable = overflow > 0.01f;
    if (scrollable) {
        const float edgeInset = 8.0f * uiScale;
        const UiRect body {
            { panel.position.x + 1.0f, bodyTop },
            { panel.size.x - 2.0f, std::max(panel.position.y + panel.size.y - edgeInset - bodyTop, 0.0f) },
        };
        scroll_.setExtents(body.size.y, body.size.y + overflow);
        if ((reveal || input.revealSelection) && selected < rows.size()) {
            const RowLayout& row = layout.rows[selected];
            scroll_.reveal(layout.rect(row.primary).position.y - bodyTop, rowBottom(layout, row) - bodyTop);
        }
        scroll_.scrollWheel(ui, body, input.wheelY, input.wheelPosition, 52.0f * uiScale);
        scroll_.drawScrollbar(ui, "options.scroll",
            { { panel.position.x + panel.size.x - 2.0f * edgeInset, bodyTop }, { edgeInset, body.size.y } });
        if (scroll_.offset() > 0.0f) {
            content.position.y -= scroll_.offset();
            layout.page.tree.arrange(content);
        }
        ui.pushClip(body);
    } else {
        scroll_.setExtents(0.0f, 0.0f);
    }

    if (!message.empty()) {
        UiRect line = layout.rect(layout.message);
        line.size.y = messageLineHeight * scale;
        for (const auto& text : messageLines) {
            ui.centeredText(line, text, uiTheme::ink, messageTextSize * scale);
            line.position.y += line.size.y;
        }
    }
    if (hasBindings) drawBindingsHint(ui, layout.rect(layout.hint), rows, state, scale);

    std::optional<OptionsMenuIntent> intent;
    for (std::size_t index = 0; index < rows.size(); ++index) {
        const RowLayout& parts = layout.rows[index];
        if (hasNode(parts.divider)) ui.divider(layout.rect(parts.divider));
        const bool focused = !controlsSearchFocused(state) && index == selected;
        if (auto next = drawRow({ ui, layout, viewport, state, settings, inputPrompts, gamepad, scale,
                rows[index], parts, focused })) {
            intent = std::move(next);
        }
    }
    if (scrollable) ui.popClip();
    return intent;
}

} // namespace sokoban
