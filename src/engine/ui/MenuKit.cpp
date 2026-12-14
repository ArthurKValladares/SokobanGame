#include "engine/ui/MenuKit.hpp"

#include "engine/ui/Ui.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>

namespace sokoban::menuKit {

void drawMenuRow(UiContext& ui, UiRect rect, std::string_view label, bool focused,
                 bool hovered, bool danger, bool opensPage, float contentScale, bool enabled)
{
    const float scale = std::min(contentScale, rect.size.y / 41.0f);
    const float mid = rect.position.y + rect.size.y * 0.5f;
    const float padding = 20.0f * scale;
    const bool pressed = enabled && hovered && ui.mouseDown();
    Vec4 fill = uiTheme::field;
    Vec4 edge = uiTheme::rule;
    Vec4 ink = danger ? uiTheme::danger : uiTheme::ink;
    if (!enabled) {
        fill = uiTheme::paperShade;
        ink = uiTheme::mutedInk;
    } else if (pressed || focused) {
        fill = pressed ? uiTheme::ink : (danger ? uiTheme::danger : uiTheme::accent);
        edge = uiTheme::brass;
        ink = uiTheme::onAccent;
    } else if (hovered) {
        edge = uiTheme::mutedInk;
    }
    ui.buttonSurface(rect, fill, edge, scale, buttonPaper(focused, hovered, pressed, enabled));

    const float nominal = 24.0f * scale;
    const float available = std::max(0.0f, rect.size.x - 2.0f * padding - (opensPage ? 12.0f * scale : 0.0f));
    const float width = ui.measureText(label, nominal).x;
    const float size = width > available ? nominal * available / width : nominal;
    const auto measured = ui.measureText(label, size);
    ui.text({rect.position.x + padding, mid - measured.y * 0.5f}, label, ink, size);
    if (opensPage) {
        const float end = rect.position.x + rect.size.x - padding;
        const float radius = 3.5f * scale;
        ui.line({end - radius, mid - radius}, {end, mid}, ink, scale);
        ui.line({end, mid}, {end - radius, mid + radius}, ink, scale);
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
