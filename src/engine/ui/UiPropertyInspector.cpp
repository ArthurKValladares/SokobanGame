#include "engine/ui/UiPropertyInspector.hpp"
#include "engine/ui/UiTheme.hpp"

#include "engine/ArenaArray.hpp"
#include "engine/ArenaText.hpp"
#include "engine/ui/TextLayout.hpp"
#include "engine/ui/UiColorValues.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {
namespace {

constexpr float rowGap = 6.0f;
constexpr float actionHeight = 29.0f;
constexpr float noteSize = 14.0f;
constexpr float headingSize = 15.0f;
constexpr float lineHeight = 17.5f;
using uiTheme::mutedInk;
using uiTheme::accent;

} // namespace

UiPropertyInspector::UiPropertyInspector(
    UiContext& ui,
    UiRect viewport,
    float scale,
    UiScroll& scroll)
    : ui_(ui)
    , viewport_(viewport)
    , scale_(scale)
    , scroll_(scroll)
    , rows_(ui.frameArena(), 32)
{
}

void UiPropertyInspector::heading(std::string_view text)
{
    addText(text, true);
}

void UiPropertyInspector::note(std::string_view text)
{
    addText(text, false);
}

void UiPropertyInspector::addText(std::string_view text, bool heading)
{
    if (viewport_.size.x <= 0.0f || text.empty()) return;
    const float textSize = (heading ? headingSize : noteSize) * scale_;
    const auto purpose = heading ? TextLayoutPurpose::Heading : TextLayoutPurpose::Display;
    for (const auto& line : ui_.wrapText(text, viewport_.size.x, textSize, purpose)) {
        rows_.push_back({
            .rect = { { 0.0f, height_ },
                      { viewport_.size.x / scale_, lineHeight } },
            .label = joinText(frameArena(), { line }),
            .heading = heading,
        });
        height_ += lineHeight;
    }
    height_ += rowGap;
}

void UiPropertyInspector::action(Action action)
{
    actionRow(std::span { &action, 1 });
}

void UiPropertyInspector::actionRow(std::span<const Action> actions, float minimumColumnWidth)
{
    if (viewport_.size.x <= 0.0f || actions.empty()) return;
    const float width = viewport_.size.x / scale_;
    const auto columns = std::clamp<std::size_t>(
        static_cast<std::size_t>((width + rowGap) / (minimumColumnWidth + rowGap)),
        1, actions.size());
    // Keep the final row aligned with the choices above it.
    const float actionWidth =
        (width - static_cast<float>(columns - 1) * rowGap) / static_cast<float>(columns);
    while (!actions.empty()) {
        const auto count = std::min(columns, actions.size());
        for (std::size_t column = 0; column < count; ++column) {
            const auto& action = actions[column];
            const float left =
                static_cast<float>(column) * (actionWidth + rowGap);
            rows_.push_back(
                { { { left, height_ }, { actionWidth, actionHeight } },
                  joinText(frameArena(), { action.label }),
                  action.id,
                  action.tone,
                  action.enabled,
                  false,
                  action.swatch,
                  action.thumbnail });
        }
        height_ += actionHeight + rowGap;
        actions = actions.subspan(count);
    }
}

void UiPropertyInspector::stepperRow(Action decrease, Action editValue, Action increase)
{
    const float width = viewport_.size.x / scale_;
    if (width <= 0.0f) return;
    const float buttonWidth = std::min(actionHeight, width * 0.22f);
    const float inset = buttonWidth + rowGap;
    const auto add = [&](Action action, float x, float w) {
        rows_.push_back({ .rect = { {x, height_}, {w, actionHeight} },
            .label = joinText(frameArena(), { action.label }), .id = action.id, .tone = action.tone,
            .enabled = action.enabled });
    };
    add(decrease, 0, buttonWidth);
    add(editValue, inset, std::max(0.0f, width - 2 * inset));
    add(increase, width - buttonWidth, buttonWidth);
    height_ += actionHeight + rowGap;
}

void UiPropertyInspector::sliderRow(Action decrease, std::string_view dragKey,
    float& value, float minimum, float maximum, Action increase)
{
    const float width = viewport_.size.x / scale_;
    if (width <= 0.0f) return;
    const float buttonWidth = std::min(actionHeight, width * 0.22f);
    const float inset = buttonWidth + rowGap;
    rows_.push_back({ .rect = { { 0, height_ }, { buttonWidth, actionHeight } },
        .label = joinText(frameArena(), { decrease.label }), .id = decrease.id, .tone = decrease.tone,
        .enabled = decrease.enabled });
    rows_.push_back({ .rect = { { inset, height_ }, { std::max(0.0f, width - 2 * inset), actionHeight } },
        .slider = Row::Slider { dragKey, &value, minimum, maximum } });
    rows_.push_back({ .rect = { { width - buttonWidth, height_ }, { buttonWidth, actionHeight } },
        .label = joinText(frameArena(), { increase.label }), .id = increase.id, .tone = increase.tone,
        .enabled = increase.enabled });
    height_ += actionHeight + rowGap;
}

void UiPropertyInspector::previewRow(std::span<const float> shades, std::size_t columns)
{
    const float width = viewport_.size.x / scale_;
    if (width <= 0.0f || shades.empty()) return;
    const float height = width * static_cast<float>(shades.size() / columns) / static_cast<float>(columns);
    rows_.push_back({ .rect = { { 0.0f, height_ }, { width, height } }, .shades = shades, .shadeColumns = columns });
    height_ += height + rowGap;
}

void UiPropertyInspector::drawShades(UiRect bounds, std::span<const float> shades, std::size_t columns) const
{
    ui_.latticeSurface(bounds, uiTheme::paper, uiTheme::ink, scale_);
    // Neighbors in a row with nearly the same shade are drawn as one.
    constexpr float levels = 12.0f;
    const Vec2 cell { bounds.size.x / static_cast<float>(columns),
        bounds.size.y / static_cast<float>(shades.size() / columns) };
    const auto level = [&](std::size_t index) { return std::lround(shades[index] * levels); };
    for (std::size_t start = 0; start < shades.size(); start += columns) {
        for (std::size_t from = 0, to = 0; from < columns; from = to) {
            const auto shade = level(start + from);
            while (to < columns && level(start + to) == shade) ++to;
            if (shade == 0) continue;
            ui_.rect({ bounds.position + Vec2 { static_cast<float>(from) * cell.x,
                                             static_cast<float>(start / columns) * cell.y },
                         { static_cast<float>(to - from) * cell.x, cell.y } },
                toVec4(xyz(uiTheme::ink), static_cast<float>(shade) / levels));
        }
    }
}

UiInteraction UiPropertyInspector::resolve(
    std::string_view scope,
    std::string_view scrollbarId,
    std::span<const UiControlRegion> precedingControls,
    UiControlId& focus,
    Input input)
{
    scroll_.setExtents(
        viewport_.size.y / scale_, std::max(0.0f, height_ - rowGap));
    interactive_ = input.interactive;
    if (!input.interactive) return {};

    scroll_.scrollWheel(ui_, viewport_, input.wheelY, input.wheelPosition);
    auto navigation = input.navigation;
    if (navigation.previous != navigation.next && !ui_.mousePressPosition() &&
        !ui_.mouseDown()) {
        ArenaArray<UiControlId> order(frameArena(), precedingControls.size() + rows_.size());
        for (const auto& control : precedingControls) {
            const auto visible = ui_.visibleRect(control.bounds);
            if (control.id && control.enabled && control.focusable &&
                visible.size.x > 0.0f && visible.size.y > 0.0f) {
                order.push_back(control.id);
            }
        }
        for (const auto& row : rows_)
            if (row.id && row.enabled) order.push_back(row.id);

        if (!order.empty()) {
            const auto current = std::ranges::find(order, focus);
            const auto index = current == order.end()
                ? 0U
                : static_cast<std::size_t>(current - order.begin());
            focus = order
                [navigation.next ? (index + 1) % order.size()
                                 : (index + order.size() - 1) % order.size()];
            if (const auto target = std::ranges::find(rows_, focus, &Row::id);
                target != rows_.end()) {
                scroll_.reveal(
                    target->rect.position.y,
                    target->rect.position.y + target->rect.size.y);
            }
        }
        navigation.previous = navigation.next = false;
    }
    scroll_.drawScrollbar(
        ui_,
        scrollbarId,
        {
            { viewport_.position.x + viewport_.size.x + 5.0f * scale_,
              viewport_.position.y },
            { 6.0f * scale_, viewport_.size.y },
        });

    ArenaArray<UiControlRegion> regions(frameArena(), precedingControls.size() + rows_.size());
    for (const auto& control : precedingControls) regions.push_back(control);
    ui_.pushClip(viewport_);
    for (const auto& row : rows_) {
        if (row.id)
            regions.push_back({ row.id,
                                ui_.visibleRect(displayRect(row.rect)),
                                row.enabled });
    }
    ui_.popClip();
    const auto interaction =
        ui_.resolveControls(scope, regions, focus, navigation);
    focus = interaction.focused;
    return interaction;
}

UiControlId UiPropertyInspector::draw(const UiInteraction& interaction) const
{
    UiControlId activated = 0;
    ui_.pushClip(viewport_);
    for (const auto& row : rows_) {
        const auto bounds = displayRect(row.rect);
        if (ui_.visibleRect(bounds).size.y <= 0.0f) continue;
        if (row.slider) {
            const auto& slider = *row.slider;
            float value = std::clamp(*slider.value, slider.minimum, slider.maximum);
            if (uiControls::slider(ui_, slider.key, bounds, value, slider.minimum, slider.maximum,
                    false, interactive_, scale_))
                *slider.value = value;
            continue;
        }
        if (!row.shades.empty()) {
            drawShades(bounds, row.shades, row.shadeColumns);
            continue;
        }
        if (!row.id) {
            if (row.heading)
                ui_.heading(bounds.position, row.label, accent, headingSize * scale_);
            else
                ui_.text(bounds.position, row.label, mutedInk, noteSize * scale_);
            continue;
        }
        const bool selected = row.enabled && row.tone == uiControls::ButtonTone::Accent;
        const auto face = uiControls::drawButtonSurface(ui_, interaction, row.id, bounds,
            { .tone = selected ? uiControls::ButtonTone::Normal : row.tone,
              .selected = selected, .enabled = row.enabled }, scale_);
        auto labelBounds = uiControls::buttonLabelBounds(bounds, scale_);
        if (!row.thumbnail.isNone()) {
            const float side = 23.0f * scale_;
            ui_.textureImage(
                { bounds.position + Vec2 { 4.0f * scale_, (bounds.size.y - side) * 0.5f },
                  { side, side } },
                row.thumbnail);
            const float inset = 21.0f * scale_;
            labelBounds.position.x += inset;
            labelBounds.size.x -= inset;
        } else if (row.swatch) {
            const Vec3 color = ui::color::displayLinear(*row.swatch);
            const auto side = 13.0f * scale_;
            const UiRect swatch {
                labelBounds.position + Vec2 { 0, (bounds.size.y - side) * 0.5f },
                { side, side } };
            ui_.latticeSurface(swatch, toVec4(color, 1.0f), uiTheme::ink, scale_);
            const float inset = side + 6.0f * scale_;
            labelBounds.position.x += inset;
            labelBounds.size.x -= inset;
        }
        const float size = 15.0f * scale_;
        const float textWidth = ui_.measureText(row.label, size).x;
        const float available = std::max(0.0f, labelBounds.size.x);
        const float fitted =
            textWidth > available ? size * (available / textWidth) : size;
        if (fitted > 0.0f) ui_.centeredText(labelBounds, row.label, face.ink, fitted);
        if (row.enabled && interaction.activated == row.id) activated = row.id;
    }
    ui_.popClip();
    return activated;
}

UiRect UiPropertyInspector::displayRect(UiRect logical) const
{
    return {
        viewport_.position +
            (logical.position - Vec2 { 0.0f, scroll_.offset() }) * scale_,
        logical.size * scale_,
    };
}

} // namespace sokoban
