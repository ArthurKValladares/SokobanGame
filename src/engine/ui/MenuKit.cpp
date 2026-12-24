#include "engine/ui/MenuKit.hpp"

#include "engine/ui/Ui.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>

namespace sokoban::menuKit {

void drawMenuRow(UiContext& ui, UiRect rect, std::string_view label, bool focused,
                 bool hovered, bool danger, bool opensPage, float contentScale, bool enabled)
{
    const float scale = std::min(contentScale, rect.size.y / 41.0f);
    const float padding = 20.0f * scale;
    const bool pressed = enabled && hovered && ui.mouseDown();
    const auto face = uiControls::drawButtonSurface(ui, rect, {
        .tone = danger && focused ? uiControls::ButtonTone::Danger : uiControls::ButtonTone::Normal,
        .focused = focused, .hovered = hovered, .pressed = pressed, .enabled = enabled,
    }, scale);
    const auto ink = danger && enabled && !focused ? uiTheme::danger : face.ink;

    leadingText(ui, rect, label, ink, 24.0f * scale, padding,
        rect.size.x - 2.0f * padding - (opensPage ? 12.0f * scale : 0.0f));
    if (opensPage) {
        const float mid = rect.position.y + rect.size.y * 0.5f;
        const float end = rect.position.x + rect.size.x - padding;
        ui.svgIcon({ { end - 4 * scale, mid - 4 * scale }, Vec2 { 5, 8 } * scale },
            "menu-chevron", ink);
    }
}

bool RowList::navigateCount(int& selectedRow, int rowCount, bool up, bool down)
{
    if (rowCount <= 0) {
        return false;
    }
    const int oldRow = selectedRow;
    if (up) {
        selectedRow = (selectedRow + rowCount - 1) % rowCount;
    }
    if (down) {
        selectedRow = (selectedRow + 1) % rowCount;
    }
    return selectedRow != oldRow;
}

MenuPage::MenuPage(
    float afterHeader,
    bool withSubtitle,
    float scale,
    FrameArena* arena)
    : tree(
          UiLayoutAxis::Vertical,
          { 42.0f * scale, 34.0f * scale, 42.0f * scale, 40.0f * scale },
          0.0f,
          arena)
    , hasSubtitle(withSubtitle)
{
    title = tree.item(tree.root(), 58.0f * scale);
    if (withSubtitle) {
        subtitle = tree.item(tree.root(), 24.0f * scale);
    }
    tree.spacer(tree.root(), 12.0f * scale);
    divider = tree.item(tree.root(), scale);
    tree.spacer(tree.root(), afterHeader * scale);
}

void MenuPage::drawHeader(
    UiContext& ui,
    std::string_view titleText,
    float titleSize,
    std::string_view subtitleText) const
{
    const auto bounds = tree.rect(title);
    const float width = ui.measureHeading(titleText, titleSize).x;
    const float available = std::max(1.0f, bounds.size.x - titleSize * 0.65f);
    ui.centeredHeading(bounds, titleText, uiTheme::ink,
        width > available ? titleSize * available / width : titleSize);
    if (hasSubtitle && !subtitleText.empty()) {
        ui.centeredText(
            tree.rect(subtitle),
            subtitleText,
            uiTheme::mutedInk,
            tree.rect(subtitle).size.y * (17.0f / 24.0f));
    }
    ui.divider(tree.rect(divider));
}

UiRect centeredPanel(
    Vec2 viewport,
    float desiredWidth,
    float desiredHeight)
{
    const float width = std::clamp(desiredWidth, 0.0f, std::max(viewport.x - 32.0f, 0.0f));
    const float height = std::clamp(desiredHeight, 0.0f, std::max(viewport.y - 32.0f, 0.0f));
    return {
        { (viewport.x - width) * 0.5f, (viewport.y - height) * 0.5f },
        { width, height },
    };
}

float fittedTextSize(
    const UiContext& ui,
    std::string_view text,
    float preferredSize,
    float availableWidth)
{
    const float width = ui.measureText(text, preferredSize).x;
    return width > availableWidth && width > 0.0f ? preferredSize * availableWidth / width : preferredSize;
}

void leadingText(
    UiContext& ui,
    UiRect row,
    std::string_view text,
    Vec4 color,
    float preferredSize,
    float leftPadding,
    float availableWidth)
{
    const float size = fittedTextSize(ui, text, preferredSize, std::max(0.0f, availableWidth));
    const float height = ui.measureText(text, size).y;
    ui.text({ row.position.x + leftPadding, row.position.y + (row.size.y - height) * 0.5f }, text, color, size);
}

void trailingText(
    UiContext& ui,
    UiRect row,
    std::string_view text,
    Vec4 color,
    float size,
    float rightPadding)
{
    const Vec2 measured = ui.measureText(text, size);
    ui.text(
        {
            row.position.x + row.size.x - measured.x - rightPadding,
            row.position.y + (row.size.y - measured.y) * 0.5f,
        },
        text,
        color,
        size);
}

} // namespace sokoban::menuKit
