#include "engine/ui/MenuKit.hpp"

#include "engine/ui/Ui.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>

namespace sokoban::menuKit {

void drawMenuRow(UiContext& ui, UiRect rect, std::string_view label, bool focused,
                 bool hovered, bool danger, bool opensPage)
{
    const float scale = std::min(1.0f, rect.size.y / 41.0f);
    const float mid = rect.position.y + rect.size.y * 0.5f;
    const float x = rect.position.x + 17.0f * scale;
    const Vec4 ink = focused ? uiTheme::onAccent : (danger ? uiTheme::danger : uiTheme::ink);
    if (focused)
        ui.latticeSurface(rect, danger ? uiTheme::danger : uiTheme::accent, uiTheme::brass, scale);
    else if (hovered)
        ui.latticeSurface(rect, uiTheme::field, uiTheme::rule, scale);
    const float radius = 3.5f * scale;
    const Vec4 mark = focused ? uiTheme::onAccent : uiTheme::mutedInk;
    uiControls::latticeMark(ui, {x, mid}, 10.0f * scale, mark);
    const float size = 24.0f * scale;
    const auto measured = ui.measureText(label, size);
    ui.text({x + 16.0f * scale, mid - measured.y * 0.5f}, label, ink, size);
    if (opensPage) {
        const float end = rect.position.x + rect.size.x - 18.0f * scale;
        ui.line({end - radius, mid - radius}, {end, mid}, mark, scale);
        ui.line({end, mid}, {end - radius, mid + radius}, mark, scale);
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
    float verticalScale,
    FrameArena* arena)
    : tree(
          UiLayoutAxis::Vertical,
          { 42.0f, 34.0f * verticalScale, 42.0f, 40.0f * verticalScale },
          0.0f,
          arena)
    , hasSubtitle(withSubtitle)
{
    title = tree.item(tree.root(), 58.0f * verticalScale);
    if (withSubtitle) {
        subtitle = tree.item(tree.root(), 24.0f * verticalScale);
    }
    tree.spacer(tree.root(), 12.0f * verticalScale);
    divider = tree.item(tree.root(), 1.0f * verticalScale);
    tree.spacer(tree.root(), afterHeader * verticalScale);
}

void MenuPage::drawHeader(
    UiContext& ui,
    std::string_view titleText,
    float titleSize,
    std::string_view subtitleText) const
{
    ui.centeredText(
        tree.rect(title), titleText, uiTheme::ink, titleSize);
    if (hasSubtitle && !subtitleText.empty()) {
        ui.centeredText(
            tree.rect(subtitle),
            subtitleText,
            uiTheme::mutedInk,
            std::min(17.0f, tree.rect(subtitle).size.y * 0.78f));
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
