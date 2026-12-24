#include "engine/ui/MakerViewParts.hpp"

#include "engine/Math.hpp"
#include "engine/TileTypes.hpp"
#include "engine/ui/MakerDecorationPalette.hpp"
#include "engine/ui/UiColorValues.hpp"
#include "engine/ui/UiControls.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban::makerView {
namespace {

// A square mark with a border, for the marks over the board.
void drawDot(
    UiContext& ui,
    Vec2 center,
    float border,
    Vec4 borderColor,
    float radius,
    Vec4 color)
{
    const Vec2 outer { border, border };
    const Vec2 inner { radius, radius };
    ui.rect({ center - outer, outer * 2.0f }, borderColor);
    ui.rect({ center - inner, inner * 2.0f }, color);
}

// What a frame may spend on wiring, so that a board full of links cannot fill
// the UI's draw list. The markers come first, then the lines share the rest.
constexpr std::size_t overlayCommandBudget = 3072;
constexpr std::size_t reservedCommands = 512;
constexpr std::size_t arrowCommands = 8;
constexpr std::size_t maximumLineLabels = 8;

void drawArrowHead(UiContext& ui, const MakerLinkLine& line, Vec2 direction, float scale)
{
    const Vec2 normal { -direction.y, direction.x };
    const Vec2 tip = line.to - direction * (9.0f * scale);
    const Vec2 radius { 1.8f * scale, 1.8f * scale };
    for (int step = 0; step < 4; ++step) {
        const float offset = static_cast<float>(step) * scale;
        const Vec2 base = tip - direction * (2.0f * offset);
        for (const float side : { -1.0f, 1.0f }) {
            const Vec2 point = base + normal * (1.3f * offset * side);
            ui.rect({ point - radius, radius * 2.0f }, line.color);
        }
    }
}

void drawLineLabel(
    UiContext& ui,
    const MakerLinkLine& line,
    Vec2 direction,
    float viewportWidth,
    float scale)
{
    const float textSize = 13.0f * scale;
    const float width = std::min(
        ui.measureText(line.label, textSize).x + 14.0f * scale, viewportWidth);
    const Vec2 size { width, 22.0f * scale };
    Vec2 center = (line.from + line.to) * 0.5f;
    if (line.directional) {
        // Beside the line, so that the arrow stays in sight.
        const Vec2 normal { -direction.y, direction.x };
        const float clearance =
            (std::abs(normal.x) * size.x + std::abs(normal.y) * size.y) * 0.5f;
        center = center + normal * (clearance + 5.0f * scale);
    }
    const UiRect label { center - size * 0.5f, size };
    ui.paperRect(label, background, UiPaper::Raised, scale);
    ui.pushClip(label);
    ui.centeredText(label, line.label, ink, textSize);
    ui.popClip();
}

} // namespace

float fitLabel(
    UiContext& ui,
    std::string_view label,
    float textSize,
    float availableWidth,
    TextLayoutPurpose purpose)
{
    const float width = ui.layoutText(label, textSize, purpose).extent.x;
    return width > availableWidth ? textSize * availableWidth / width
                                  : textSize;
}

void drawFittedHeading(
    UiContext& ui,
    Vec2 position,
    std::string_view title,
    Vec4 color,
    float size,
    float availableWidth)
{
    if (availableWidth <= 0.0f) return;
    ui.heading(position, title, color,
        fitLabel(ui, title, size, availableWidth, TextLayoutPurpose::Heading));
}

float drawWrappedText(
    UiContext& ui,
    UiRect bounds,
    std::string_view text,
    Vec4 color,
    float size)
{
    if (text.empty() || bounds.size.x <= 0.0f || bounds.size.y <= 0.0f)
        return 0.0f;
    const auto& lines = ui.wrapText(text, bounds.size.x, size);
    ui.pushClip(bounds);
    float y = bounds.position.y;
    for (const auto& line : lines) {
        if (y >= bounds.position.y + bounds.size.y) break;
        ui.text({ bounds.position.x, y }, line, color, size);
        y += size * 1.25f;
    }
    ui.popClip();
    return y - bounds.position.y;
}

void drawColorSwatch(UiContext& ui, UiRect bounds, Vec3 color, float scale)
{
    const Vec2 inset { scale, scale };
    const Vec3 linear = ui::color::displayLinear(color);
    ui.paperRect(bounds, ink, UiPaper::Swatch, scale);
    ui.rect(
        { bounds.position + inset, bounds.size - inset * 2.0f },
        { linear.x, linear.y, linear.z, 1.0f });
}

void drawTileThumbnail(
    UiContext& ui,
    UiRect bounds,
    TileType tile,
    float fallbackSize,
    const MakerViewInput& input,
    float cornerRadius)
{
    const RenderTexture texture =
        input.tileThumbnail ? input.tileThumbnail(tile) : noTexture;
    if (!texture.isNone()) {
        ui.textureImage(
            bounds,
            texture,
            { {}, { 1.0f, 1.0f } },
            { 1.0f, 1.0f, 1.0f, 1.0f },
            {},
            cornerRadius);
    } else {
        const Vec2 size { fallbackSize, fallbackSize };
        ui.rect(
            { bounds.position + (bounds.size - size) * 0.5f, size },
            tileColor(tile));
    }
}

void drawSelectorThumbnail(UiContext& ui, UiRect bounds)
{
    const float scale = std::min(bounds.size.x, bounds.size.y) / 28.0f;
    ui.rect(bounds, { 0.72f, 0.74f, 0.73f, 1.0f });
    ui.rect(
        { bounds.position + Vec2 { 8.0f, 6.0f } * scale,
          Vec2 { 2.0f, 17.0f } * scale },
        { 0.12f, 0.20f, 0.20f, 1.0f });
    ui.rect(
        { bounds.position + Vec2 { 10.0f, 6.0f } * scale,
          Vec2 { 11.0f, 8.0f } * scale },
        { 0.10f, 0.46f, 0.39f, 1.0f });
}

void drawDecorationThumbnail(
    UiContext& ui,
    UiRect bounds,
    TileDecorations::Style style)
{
    const float scale = std::min(bounds.size.x, bounds.size.y) / 28.0f;
    ui.rect(bounds, { 0.17f, 0.23f, 0.20f, 1.0f });
    for (const auto& shape : makerDecorationPalette::entryFor(style).thumbnail()) {
        ui.rect(
            { bounds.position + shape.position * scale, shape.size * scale },
            shape.color,
            shape.radius * scale);
    }
}

void drawPlacementHint(
    UiContext& ui,
    UiRect board,
    float scale,
    std::string_view hint,
    bool blocked)
{
    const float inset = 12.0f * scale;
    const float textSize = 15.0f * scale;
    const float lineHeight = textSize * 1.25f;
    const float width = std::min(
        board.size.x - 2.0f * inset,
        ui.measureText(hint, textSize).x + 2.0f * inset);
    if (width <= 2.0f * inset) return;
    const auto& lines = ui.wrapText(hint, width - 2.0f * inset, textSize);
    const float height = static_cast<float>(lines.size()) * lineHeight + inset;
    if (height > board.size.y - 2.0f * inset) return;
    UiRect hintBounds {
        board.position +
            Vec2 { (board.size.x - width) * 0.5f,
                   board.size.y - height - inset },
        { width, height },
    };
    if (ui.contains(hintBounds, ui.mousePosition())) {
        hintBounds.position.y = board.position.y + inset;
    }
    ui.pushClip(board);
    const Vec4 color = blocked ? errorInk : accentInk;
    ui.latticeSurface(hintBounds, uiTheme::paper, color, scale, UiPaper::Raised);
    uiControls::selectionRule(ui, hintBounds, color, scale);
    float y = hintBounds.position.y + inset * 0.5f;
    for (const auto& line : lines) {
        ui.text({ hintBounds.position.x + inset, y }, line, color, textSize);
        y += lineHeight;
    }
    ui.popClip();
}

void drawLinkOverlay(
    UiContext& ui,
    UiRect viewport,
    float scale,
    std::span<const MakerLinkLine> lines,
    std::span<const MakerLinkMarker> markers)
{
    const auto markerCount = std::min(markers.size(), overlayCommandBudget / 6);
    const bool directional =
        std::ranges::any_of(lines, &MakerLinkLine::directional);
    const std::size_t lineBudget =
        overlayCommandBudget - markerCount * 2 - reservedCommands;
    const auto lineCount =
        std::min(lines.size(), lineBudget / (directional ? 12 : 4));
    const std::size_t maxDots = lineCount == 0
        ? 0
        : std::min<std::size_t>(
              (lineBudget - (directional ? lineCount * arrowCommands : 0)) /
                  (lineCount * 2),
              109);
    std::size_t labels = 0;
    ui.pushClip(viewport);
    for (const auto& line : lines.first(lineCount)) {
        const Vec2 delta = line.to - line.from;
        const float distance = length(delta);
        if (!std::isfinite(distance) || distance <= 0.0f) continue;
        const Vec2 direction = delta * (1.0f / distance);
        const int steps = static_cast<int>(std::clamp(
            std::ceil(distance / (7.0f * scale)),
            1.0f,
            static_cast<float>(maxDots + 1)));
        for (int step = 1; step < steps; ++step) {
            const Vec2 point = line.from +
                delta * (static_cast<float>(step) / static_cast<float>(steps));
            const float radius = 2.0f * scale;
            drawDot(ui, point, radius, ink, radius * 0.65f, line.color);
        }
        if (line.directional && distance > 12.0f * scale)
            drawArrowHead(ui, line, direction, scale);
        if (!line.label.empty() && labels < maximumLineLabels) {
            ++labels;
            drawLineLabel(ui, line, direction, viewport.size.x, scale);
        }
    }
    for (const auto& marker : markers.first(markerCount)) {
        if (!std::isfinite(marker.position.x) ||
            !std::isfinite(marker.position.y))
            continue;
        const float radius = (marker.selected ? 12.0f : 8.0f) * scale * 0.5f;
        drawDot(ui, marker.position, radius, ink, radius * 0.58f, marker.color);
    }
    ui.popClip();
}

void drawAreaOutline(
    UiContext& ui,
    UiRect viewport,
    float scale,
    const MakerAreaViewState::Outline& outline)
{
    ui.pushClip(viewport);
    for (std::size_t i = 0; i < outline.corners.size(); ++i) {
        const Vec2 from = outline.corners[i];
        const Vec2 delta =
            outline.corners[(i + 1) % outline.corners.size()] - from;
        const float distance = length(delta);
        if (!std::isfinite(distance)) continue;
        const int steps = static_cast<int>(
            std::clamp(std::ceil(distance / (6.0f * scale)), 1.0f, 160.0f));
        for (int step = 1; step < steps; ++step) {
            const Vec2 point = from +
                delta * (static_cast<float>(step) / static_cast<float>(steps));
            drawDot(ui, point, 2.6f * scale, background, 1.7f * scale, outline.color);
        }
        drawDot(ui, from, 5.0f * scale, background, 3.0f * scale, outline.color);
    }
    ui.popClip();
}

bool movesFocus(const UiContext& ui, const UiNavigation& navigation)
{
    return navigation.previous != navigation.next && !ui.mouseDown() &&
        !ui.mousePressPosition();
}

UiControlId steppedFocus(
    std::span<const UiControlId> order,
    UiControlId focus,
    bool forward)
{
    if (order.empty()) return focus;
    const auto found = std::ranges::find(order, focus);
    const std::size_t current = found == order.end()
        ? 0
        : static_cast<std::size_t>(found - order.begin());
    return order[(current + (forward ? 1 : order.size() - 1)) % order.size()];
}

TileDecorations::Brush decorationBrush(
    const MakerViewState& state,
    TileDecorations::Style style)
{
    auto brush = state.tileDecoration.value_or(TileDecorations::Brush {});
    brush.style = style;
    // A wall's fence always runs along its edge.
    if (style == TileDecorations::Style::Fence)
        brush.layout = TileDecorations::Layout::Edge;
    return brush;
}

} // namespace sokoban::makerView
