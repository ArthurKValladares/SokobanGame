#include "engine/ui/MakerTileGraphView.hpp"

#include "engine/ArenaArray.hpp"
#include "engine/ArenaText.hpp"
#include "engine/Localization.hpp"
#include "engine/Lookup.hpp"
#include "engine/ui/MakerControls.hpp"
#include "engine/ui/MakerTileGuide.hpp"
#include "engine/ui/MakerViewParts.hpp"
#include "engine/ui/UiControls.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sokoban {

using namespace makerView;

namespace {

using Command = MakerTileGraphAction::Command;
using Tone = uiControls::ButtonTone;

constexpr UiControlId closeId = 1;
constexpr UiControlId basicId = 2;
constexpr UiControlId fewerId = 3;
constexpr UiControlId moreId = 4;
constexpr UiControlId allTilesId = 5;
constexpr UiControlId loadId = 6;
constexpr UiControlId canvasId = 7;
constexpr std::size_t buttonCount = 6;
// The rows of the list: a tile by its type, or a puzzle by its index.
constexpr UiControlId firstTileRowId = 1000;
constexpr UiControlId firstPuzzleRowId = 2000;
// What is under the pointer in the graph, by the types of its tiles.
constexpr UiControlId firstSubjectId = UiControlId { 1 } << 32;

constexpr float inset = 18.0f;
constexpr float gap = 6.0f;
constexpr float buttonHeight = 32.0f;
constexpr float rowPitch = 32.0f;
constexpr float labelSize = 14.0f;
constexpr float smallestRadius = 13.0f;
constexpr float largestRadius = 34.0f;
constexpr float thinnestLine = 1.0f;
constexpr float thickestLine = 11.0f;
// How far from a line the pointer still counts as on it.
constexpr float lineReach = 5.0f;
constexpr std::size_t tooltipNames = 10;

Vec4 faded(Vec4 color, float alpha)
{
    return toVec4(xyz(color), color.w * alpha);
}

} // namespace

struct MakerTileGraphView::Layout {
    Vec2 viewport;
    float scale;
    UiRect panel;
    UiRect canvas;
    // Beside the graph, and the list in it.
    UiRect side;
    UiRect list;
};

void MakerTileGraphView::open(
    std::vector<MakerTileGraph::Puzzle> puzzles,
    std::size_t unreadable)
{
    puzzles_ = std::move(puzzles);
    unreadable_ = unreadable;
    error_.clear();
    selectedPuzzle_.reset();
    scroll_ = {};
    focus_ = 0;
    rebuild();
}

bool MakerTileGraphView::clearSelection()
{
    if (!selected_) return false;
    select(std::nullopt);
    return true;
}

void MakerTileGraphView::rebuild()
{
    graph_.build(puzzles_, showBasic_);
    minimumShared_ =
        std::clamp(minimumShared_, 1U, std::max(1U, graph_.mostShared()));
    arrangement_.reset();
    if (selected_ &&
        (!nodeFor(selected_->first) || count(*selected_) == 0 ||
         (selected_->pair() && !nodeFor(selected_->second)))) {
        select(std::nullopt);
    }
}

void MakerTileGraphView::select(std::optional<Subject> subject)
{
    if (subject == selected_) return;
    selected_ = subject;
    selectedPuzzle_.reset();
    scroll_ = {};
    error_.clear();
}

const MakerTileGraph::Node* MakerTileGraphView::nodeFor(TileType tile) const
{
    return findIn(graph_.nodes(), tile, &MakerTileGraph::Node::tile);
}

MakerTileGraphView::Subject MakerTileGraphView::subjectOf(
    const MakerTileGraph::Link& link) const
{
    return { graph_.nodes()[link.from].tile, graph_.nodes()[link.to].tile };
}

bool MakerTileGraphView::uses(
    const MakerTileGraph::Puzzle& puzzle,
    Subject subject) const
{
    const auto has = [&](TileType tile) {
        return puzzle.tiles.test(static_cast<std::size_t>(tile));
    };
    return has(subject.first) && (!subject.pair() || has(subject.second));
}

std::size_t MakerTileGraphView::count(Subject subject) const
{
    return static_cast<std::size_t>(std::ranges::count_if(
        puzzles_, [&](const auto& puzzle) { return uses(puzzle, subject); }));
}

std::string_view MakerTileGraphView::title(FrameArena& arena, Subject subject)
    const
{
    const auto first = makerTileGuide::familyName(subject.first);
    if (!subject.pair()) return first;
    return joinText(
        arena, { first, " + ", makerTileGuide::familyName(subject.second) });
}

// The area of a node grows with its puzzles, so twice as many look twice as
// large.
float MakerTileGraphView::radius(const MakerTileGraph::Node& node) const
{
    const float share = static_cast<float>(node.puzzles) /
        static_cast<float>(std::max(1U, graph_.mostPuzzles()));
    const float area = std::lerp(
        smallestRadius * smallestRadius, largestRadius * largestRadius, share);
    return std::sqrt(area) * arrangement_->scale;
}

float MakerTileGraphView::thickness(const MakerTileGraph::Link& link) const
{
    const float most =
        static_cast<float>(std::max(2U, graph_.mostShared()) - 1);
    return std::lerp(
               thinnestLine,
               thickestLine,
               static_cast<float>(link.puzzles - 1) / most) *
        arrangement_->scale;
}

std::span<const MakerTileGraph::Link> MakerTileGraphView::shownLinks() const
{
    const auto links = graph_.links();
    const auto end = std::ranges::find_if(
        links, [&](const auto& link) { return link.puzzles < minimumShared_; });
    return links.first(static_cast<std::size_t>(end - links.begin()));
}

// Works out where the nodes go when the room for them, their names or the
// graph changed.
void MakerTileGraphView::arrange(UiContext& ui, UiRect canvas, float scale)
{
    canvas_ = canvas;
    const Arrangement wanted { canvas.size,
                               scale,
                               localization::activeLanguage() };
    if (arrangement_ == wanted) return;
    arrangement_ = wanted;
    std::vector<Vec2> boxes;
    boxes.reserve(graph_.usedNodes().size());
    for (const auto& node : graph_.usedNodes()) {
        const float side = 2.0f * radius(node);
        const float label =
            ui.measureText(
                  makerTileGuide::familyName(node.tile), labelSize * scale)
                .x;
        // The name is under the circle, and the same room is kept above it.
        boxes.push_back(
            { std::max(side, label) + 10.0f * scale,
              side + 2.0f * (labelSize + 6.0f) * scale });
    }
    graph_.arrange(canvas.size, boxes);
}

std::optional<Vec2> MakerTileGraphView::drawnAt(TileType tile) const
{
    const auto* node = nodeFor(tile);
    if (!arrangement_ || !node || node->puzzles == 0) return std::nullopt;
    return canvas_.position + node->position;
}

std::optional<Vec2> MakerTileGraphView::drawnAt(TileType a, TileType b) const
{
    const auto from = drawnAt(a);
    const auto to = drawnAt(b);
    if (!from || !to) return std::nullopt;
    const bool shown = std::ranges::any_of(shownLinks(), [&](const auto& link) {
        const auto subject = subjectOf(link);
        return subject.has(a) && subject.has(b);
    });
    return shown ? std::optional { lerp(*from, *to, 0.5f) } : std::nullopt;
}

std::optional<MakerTileGraphView::Subject> MakerTileGraphView::subjectAt(
    Vec2 position) const
{
    if (!UiContext::contains(canvas_, position)) return std::nullopt;
    const Vec2 point = position - canvas_.position;
    for (const auto& node : graph_.usedNodes()) {
        if (distance(point, node.position) <= radius(node))
            return Subject { node.tile };
    }
    // With a tile selected only its own lines are easy to see, so only those
    // can be pointed at.
    const bool onlySelected = selected_ && !selected_->pair();
    std::optional<Subject> nearest;
    float nearestDistance = lineReach * arrangement_->scale;
    for (const auto& link : shownLinks()) {
        const auto subject = subjectOf(link);
        if (onlySelected && !subject.has(selected_->first)) continue;
        // From the middle of a thin line, and from the edge of a thick one.
        const float away = distanceToSegment(
                               point,
                               graph_.nodes()[link.from].position,
                               graph_.nodes()[link.to].position) -
            0.5f * thickness(link);
        if (away >= nearestDistance) continue;
        nearestDistance = away;
        nearest = subject;
    }
    return nearest;
}

void MakerTileGraphView::drawGraph(
    UiContext& ui,
    const Layout& layout,
    std::optional<Subject> pointed,
    const MakerViewInput& input) const
{
    const float scale = layout.scale;
    const auto subject = pointed ? pointed : selected_;
    const auto lit = [&](const MakerTileGraph::Link& link) {
        if (!subject) return false;
        const auto ends = subjectOf(link);
        return ends.has(subject->first) &&
            (!subject->pair() || ends.has(subject->second));
    };
    const auto drawLinks = [&](bool drawLit) {
        for (const auto& link : shownLinks()) {
            if (lit(link) != drawLit) continue;
            const float share = static_cast<float>(link.puzzles) /
                static_cast<float>(graph_.mostShared());
            const float strength = drawLit ? 0.9f
                : subject                  ? 0.08f
                                           : 0.22f + 0.4f * share;
            ui.line(
                layout.canvas.position + graph_.nodes()[link.from].position,
                layout.canvas.position + graph_.nodes()[link.to].position,
                faded(drawLit ? uiTheme::brass : accentInk, strength),
                thickness(link));
        }
    };
    drawLinks(false);
    drawLinks(true);

    // The tiles that share a puzzle with the subject stay clear with it.
    ArenaArray<bool> near(ui.frameArena(), graph_.usedNodes().size());
    for (const auto& node : graph_.usedNodes())
        near.push_back(!subject || subject->has(node.tile));
    if (subject && !subject->pair() && near.full()) {
        for (const auto& link : shownLinks())
            if (lit(link)) near[link.from] = near[link.to] = true;
    }
    for (std::size_t i = 0; i < near.size(); ++i) {
        const auto& node = graph_.nodes()[i];
        const Vec2 center = layout.canvas.position + node.position;
        const float reach = radius(node);
        const auto circle = [&](float size, Vec4 color) {
            ui.rect(
                { center - Vec2 { size, size }, { 2.0f * size, 2.0f * size } },
                color,
                size);
        };
        const bool marked = subject && subject->has(node.tile);
        circle(
            reach + (marked ? 3.0f : 1.5f) * scale,
            marked        ? uiTheme::brass
                : near[i] ? accentInk
                          : divider);
        circle(reach, uiTheme::field);
        drawTileThumbnail(
            ui,
            { center - Vec2 { reach, reach }, { 2.0f * reach, 2.0f * reach } },
            node.tile,
            reach,
            input,
            reach);
        if (!near[i]) circle(reach, faded(background, 0.72f));
        const auto label = makerTileGuide::familyName(node.tile);
        const float width = ui.measureText(label, labelSize * scale).x;
        ui.text(
            center + Vec2 { -0.5f * width, reach + 3.0f * scale },
            label,
            faded(ink, near[i] ? 1.0f : 0.45f),
            labelSize * scale);
    }
}

void MakerTileGraphView::drawTooltip(
    UiContext& ui,
    const Layout& layout,
    Subject subject) const
{
    const float scale = layout.scale;
    const float titleSize = 17.0f * scale;
    const float textSize = labelSize * scale;
    const float lineHeight = 19.0f * scale;
    const float padding = 10.0f * scale;
    auto& arena = ui.frameArena();
    const auto total = count(subject);
    const auto heading = title(arena, subject);
    ArenaArray<std::string_view> lines(arena, tooltipNames + 2);
    lines.push_back(
        trn(arena, MakerText::TileUsagePuzzles, static_cast<long long>(total)));
    // One name more takes no more room than saying that there is one more.
    const auto named = total <= tooltipNames + 1 ? total : tooltipNames;
    for (const auto& puzzle : puzzles_) {
        if (lines.size() > named) break;
        if (uses(puzzle, subject)) lines.push_back(puzzle.name);
    }
    if (named < total) {
        lines.push_back(
            trf(arena,
                MakerText::TileUsageAndMore,
                { { "count", total - named } }));
    }
    float width = ui.measureText(heading, titleSize).x;
    for (const auto line : lines)
        width = std::max(width, ui.measureText(line, textSize).x);
    const Vec2 size {
        std::min(width + 2.0f * padding, layout.viewport.x),
        2.0f * padding + 24.0f * scale +
            lineHeight * static_cast<float>(lines.size()),
    };
    // Beside the pointer, on the side that has room.
    const Vec2 pointer = ui.mousePosition();
    const float offset = 16.0f * scale;
    Vec2 position = pointer + Vec2 { offset, offset };
    if (position.x + size.x > layout.viewport.x)
        position.x = pointer.x - offset - size.x;
    position.x = std::max(0.0f, position.x);
    position.y = std::clamp(
        position.y, 0.0f, std::max(0.0f, layout.viewport.y - size.y));
    const UiRect bounds { position, size };
    ui.paperRect(bounds, uiTheme::field, UiPaper::Raised, scale);
    ui.pushClip(bounds);
    Vec2 at = position + Vec2 { padding, padding };
    ui.text(at, heading, ink, titleSize);
    at.y += 24.0f * scale;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        ui.text(at, lines[i], i == 0 ? accentInk : mutedInk, textSize);
        at.y += lineHeight;
    }
    ui.popClip();
}

MakerTileGraphAction MakerTileGraphView::draw(
    UiContext& ui,
    Vec2 viewport,
    float scale,
    std::string_view campaign,
    const MakerViewInput& input)
{
    const UiContext::PlainStyle plain(ui);
    scale = std::min({ scale, viewport.x / 820.0f, viewport.y / 480.0f });
    if (!std::isfinite(scale) || scale <= 0.0f) return {};
    auto& arena = ui.frameArena();
    const auto rect = [scale](Vec2 position, float width, float height) {
        return UiRect { position, Vec2 { width, height } * scale };
    };

    Layout layout { .viewport = viewport, .scale = scale };
    const Vec2 size {
        std::min(1560.0f * scale, viewport.x - 2.0f * margin * scale),
        std::min(980.0f * scale, viewport.y - 2.0f * margin * scale),
    };
    layout.panel = { (viewport - size) * 0.5f, size };
    const Vec2 start = layout.panel.position + Vec2 { inset, inset } * scale;
    const Vec2 end =
        layout.panel.position + size - Vec2 { inset, inset } * scale;
    const float top = layout.panel.position.y + 88.0f * scale;
    const float sideWidth = std::min(270.0f * scale, size.x * 0.30f);
    layout.side = { { end.x - sideWidth, top }, { sideWidth, end.y - top } };
    layout.canvas = { { start.x, top },
                      { end.x - sideWidth - 12.0f * scale - start.x,
                        end.y - top } };
    const float rowsTop = top + (selected_ ? 86.0f : 32.0f) * scale;
    const float rowsBottom =
        end.y - (selected_ ? buttonHeight + gap : 0.0f) * scale;
    layout.list = { { layout.side.position.x, rowsTop },
                    { sideWidth - 10.0f * scale,
                      std::max(0.0f, rowsBottom - rowsTop) } };
    const float edge = 8.0f * scale;
    arrange(
        ui,
        { layout.canvas.position + Vec2 { edge, edge },
          layout.canvas.size - Vec2 { edge, edge } * 2.0f },
        scale);

    struct Button {
        UiControlId id;
        UiRect bounds;
        std::string_view label;
        Tone tone = Tone::Normal;
        bool enabled = true;
        bool selected = false;
    };
    const float controlsTop = layout.panel.position.y + 46.0f * scale;
    const float moreLeft = end.x - buttonHeight * scale;
    const float minimumWidth = 168.0f * scale;
    const float fewerLeft =
        moreLeft - minimumWidth - (buttonHeight + 2.0f * gap) * scale;
    const UiRect minimumBounds {
        { fewerLeft + (buttonHeight + gap) * scale, controlsTop },
        { minimumWidth, buttonHeight * scale },
    };
    const std::array<Button, buttonCount> buttons { {
        { closeId,
          rect(
              { end.x - 115.0f * scale, start.y - 8.0f * scale },
              115.0f,
              30.0f),
          tr(MakerText::BackToBoard) },
        { basicId,
          rect(
              { fewerLeft - 246.0f * scale, controlsTop },
              234.0f,
              buttonHeight),
          tr(MakerText::TileUsageShowBasic),
          Tone::Normal,
          true,
          showBasic_ },
        { fewerId,
          rect({ fewerLeft, controlsTop }, buttonHeight, buttonHeight),
          "-",
          Tone::Normal,
          minimumShared_ > 1 },
        { moreId,
          rect({ moreLeft, controlsTop }, buttonHeight, buttonHeight),
          "+",
          Tone::Normal,
          minimumShared_ < graph_.mostShared() },
        { allTilesId,
          selected_
              ? UiRect { layout.side.position, { sideWidth, 28.0f * scale } }
              : UiRect {},
          tr(MakerText::TileUsageAllTiles) },
        { loadId,
          selected_ ? UiRect { { layout.side.position.x,
                                 end.y - buttonHeight * scale },
                               { sideWidth, buttonHeight * scale } }
                    : UiRect {},
          tr(MakerText::TileUsageLoadPuzzle),
          Tone::Accent,
          selectedPuzzle_.has_value() },
    } };

    // The list holds every tile, or the puzzles of what is selected.
    struct Row {
        UiControlId id;
        std::string_view label;
        TileType tile = TileType::Air;
        uint32_t puzzles = 0;
        bool selected = false;
    };
    ArenaArray<Row> rows(
        arena, selected_ ? puzzles_.size() : graph_.nodes().size());
    if (selected_) {
        for (std::size_t i = 0; i < puzzles_.size(); ++i) {
            if (!uses(puzzles_[i], *selected_)) continue;
            rows.push_back(
                { .id = firstPuzzleRowId + i,
                  .label = puzzles_[i].name,
                  .selected = selectedPuzzle_ == i });
        }
    } else {
        for (const auto& node : graph_.nodes()) {
            rows.push_back(
                { .id = firstTileRowId + static_cast<UiControlId>(node.tile),
                  .label = makerTileGuide::familyName(node.tile),
                  .tile = node.tile,
                  .puzzles = node.puzzles });
        }
    }

    const UiContext::Popup popup(ui, UiPopup::MakerTileGraph);
    ui.rect({ {}, viewport }, uiTheme::veil);
    ui.panel(layout.panel, UiPanelPattern::Diamonds);
    ui.pushClip(layout.panel);
    const float pitch = rowPitch * scale;
    scroll_.setExtents(
        layout.list.size.y / scale, rowPitch * static_cast<float>(rows.size()));
    scroll_.scrollWheel(ui, layout.side, input.wheelY, input.wheelPosition);
    scroll_.drawScrollbar(
        ui,
        "maker.tile.graph.scroll",
        { layout.list.position +
              Vec2 { layout.list.size.x + 3.0f * scale, 0.0f },
          { 7.0f * scale, layout.list.size.y } });

    // The keyboard also reaches the rows that are scrolled out of view.
    UiNavigation navigation = input.navigation;
    if (movesFocus(ui, navigation)) {
        ArenaArray<UiControlId> order(arena, buttons.size() + rows.size());
        for (const auto& button : buttons) {
            if (button.id != loadId && button.enabled &&
                button.bounds.size.x > 0.0f)
                order.push_back(button.id);
        }
        for (const auto& row : rows)
            order.push_back(row.id);
        if (buttons.back().enabled && buttons.back().bounds.size.x > 0.0f)
            order.push_back(loadId);
        focus_ = steppedFocus(order, focus_, navigation.next);
        const auto row = std::ranges::find(rows, focus_, &Row::id);
        if (row != rows.end()) {
            const float rowTop =
                rowPitch * static_cast<float>(row - rows.begin());
            scroll_.reveal(rowTop, rowTop + rowPitch);
        }
        navigation.previous = navigation.next = false;
    }

    // The whole graph is one control, whose identity is what the pointer is on.
    // A press and its release must then be on the same tile or line.
    const Vec2 pointer = ui.mouseReleasePosition().value_or(
        ui.mousePressPosition().value_or(ui.mousePosition()));
    const auto under = subjectAt(pointer);
    const UiControlId underId = !under ? canvasId
                                       : firstSubjectId +
            static_cast<UiControlId>(under->first) * tileTypeCount +
            static_cast<UiControlId>(under->second);
    ArenaArray<UiControlRegion> regions(
        arena, buttons.size() + rows.size() + 1);
    regions.push_back({ underId, layout.canvas, true, false });
    for (const auto& button : buttons) {
        if (button.bounds.size.x > 0.0f)
            regions.push_back({ button.id, button.bounds, button.enabled });
    }
    const auto rowBounds = [&](std::size_t index) {
        return UiRect {
            layout.list.position +
                Vec2 { 0.0f,
                       static_cast<float>(index) * pitch -
                           scroll_.offset() * scale },
            { layout.list.size.x, pitch - 3.0f * scale },
        };
    };
    ui.pushClip(layout.list);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const UiRect visible = ui.visibleRect(rowBounds(i));
        if (visible.size.y > 0.0f) regions.push_back({ rows[i].id, visible });
    }
    ui.popClip();
    UiInteraction interaction;
    if (input.interactive) {
        interaction = ui.resolveControls(
            "Maker Tile Usage",
            regions,
            focus_ == 0 ? closeId : focus_,
            navigation);
        focus_ = interaction.focused;
    }

    // What is pointed at: in the graph, or a tile's row in the list.
    std::optional<Subject> pointed;
    if (under && interaction.hovered == underId) pointed = under;
    // The puzzles of what is selected are in the list already.
    const bool showTooltip = pointed && pointed != selected_;
    if (!selected_ && interaction.hovered >= firstTileRowId &&
        interaction.hovered < firstPuzzleRowId) {
        const auto tile =
            static_cast<TileType>(interaction.hovered - firstTileRowId);
        if (const auto* node = nodeFor(tile); node && node->puzzles > 0)
            pointed = Subject { tile };
    }

    const float closeLeft = buttons.front().bounds.position.x;
    drawFittedHeading(
        ui,
        layout.panel.position + Vec2 { inset, 13.0f } * scale,
        campaign.empty()
            ? tr(MakerText::TileUsage)
            : trf(arena, MakerText::TileUsageIn, { { "campaign", campaign } }),
        ink,
        24.0f * scale,
        closeLeft - start.x - 12.0f * scale);
    const float noteSize = 15.0f * scale;
    const UiRect note { { start.x, controlsTop },
                        { buttons[1].bounds.position.x - start.x - 8.0f * scale,
                          buttonHeight * scale } };
    ui.pushClip(note);
    const std::string_view noteText = !error_.empty() ? std::string_view(error_)
        : unreadable_ > 0 ? trn(arena,
                                MakerText::TileUsageUnreadable,
                                static_cast<long long>(unreadable_))
                          : tr(MakerText::TileUsageHint);
    ui.text(
        note.position + Vec2 { 0.0f, 7.0f * scale },
        noteText,
        error_.empty() && unreadable_ == 0 ? mutedInk : errorInk,
        fitLabel(ui, noteText, noteSize, note.size.x));
    ui.popClip();
    const auto minimum = trf(
        arena, MakerText::TileUsageMinimum, { { "count", minimumShared_ } });
    ui.centeredText(
        minimumBounds,
        minimum,
        ink,
        fitLabel(ui, minimum, noteSize, minimumBounds.size.x));

    ui.paperRect(layout.canvas, background, UiPaper::Inset, scale);
    ui.pushClip(layout.canvas);
    if (graph_.usedNodes().empty()) {
        ui.centeredText(
            layout.canvas,
            puzzles_.empty() ? tr(MakerText::TileUsageNoPuzzles)
                             : tr(MakerText::NoTilesUsed),
            mutedInk,
            17.0f * scale);
    } else {
        drawGraph(ui, layout, pointed, input);
    }
    ui.popClip();

    // Beside it, what the list is of.
    if (selected_) {
        const float headingTop = layout.side.position.y + 36.0f * scale;
        const auto heading = title(arena, *selected_);
        ui.text(
            { layout.side.position.x, headingTop },
            heading,
            ink,
            fitLabel(ui, heading, 18.0f * scale, sideWidth));
        ui.text(
            { layout.side.position.x, headingTop + 24.0f * scale },
            trn(arena,
                MakerText::TileUsagePuzzles,
                static_cast<long long>(rows.size())),
            accentInk,
            noteSize);
    } else {
        ui.text(
            layout.side.position + Vec2 { 0.0f, 4.0f * scale },
            trn(arena,
                MakerText::TileUsageOfPuzzles,
                static_cast<long long>(puzzles_.size())),
            accentInk,
            noteSize);
    }
    ui.pushClip(layout.list);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        const UiRect bounds = rowBounds(i);
        if (ui.visibleRect(bounds).size.y <= 0.0f) continue;
        const auto face = makerControls::choiceTile(
            ui,
            interaction,
            row.id,
            bounds,
            row.selected,
            interaction.focused == row.id,
            scale);
        UiRect label = uiControls::buttonLabelBounds(bounds, scale);
        if (row.tile != TileType::Air) {
            const float side = 23.0f * scale;
            drawTileThumbnail(
                ui,
                { { label.position.x,
                    bounds.position.y + (bounds.size.y - side) * 0.5f },
                  { side, side } },
                row.tile,
                14.0f * scale,
                input);
            label.position.x += side + 6.0f * scale;
            label.size.x -= side + 6.0f * scale;
            const auto number = joinText(arena, { row.puzzles });
            const float width = ui.measureText(number, noteSize).x;
            ui.text(
                { label.position.x + label.size.x - width,
                  bounds.position.y + 6.5f * scale },
                number,
                row.puzzles > 0 ? accentInk : mutedInk,
                noteSize);
            label.size.x -= width + 6.0f * scale;
        }
        ui.text(
            { label.position.x, bounds.position.y + 6.5f * scale },
            row.label,
            row.tile != TileType::Air && row.puzzles == 0 ? mutedInk : face.ink,
            fitLabel(ui, row.label, noteSize, label.size.x));
    }
    ui.popClip();
    for (const auto& button : buttons) {
        if (button.bounds.size.x <= 0.0f) continue;
        const auto face = uiControls::drawButtonSurface(
            ui,
            interaction,
            button.id,
            button.bounds,
            { .tone = button.tone,
              .selected = button.selected,
              .enabled = button.enabled,
              .choice = button.id == basicId },
            scale);
        const auto label = uiControls::buttonLabelBounds(button.bounds, scale);
        ui.centeredText(
            label,
            button.label,
            face.ink,
            fitLabel(ui, button.label, 16.0f * scale, label.size.x));
    }
    ui.popClip();
    if (showTooltip) drawTooltip(ui, layout, *pointed);

    const auto activated = interaction.activated;
    switch (activated) {
    case 0:
        return {};
    case closeId:
        return { .command = Command::Close };
    case basicId:
        showBasic_ = !showBasic_;
        rebuild();
        return {};
    case fewerId:
        --minimumShared_;
        return {};
    case moreId:
        ++minimumShared_;
        return {};
    case allTilesId:
    case canvasId:
        select(std::nullopt);
        return {};
    case loadId:
        return { .command = Command::Load,
                 .puzzle = puzzles_[*selectedPuzzle_].id };
    default:
        break;
    }
    if (activated >= firstSubjectId) {
        select(under);
    } else if (activated >= firstPuzzleRowId) {
        // As in the other lists of puzzles, a second click or Enter opens it.
        const auto index =
            static_cast<std::size_t>(activated - firstPuzzleRowId);
        const bool again = selectedPuzzle_ == index;
        const bool pointerClick = ui.mouseReleasePosition().has_value();
        selectedPuzzle_ = index;
        if (again && (!pointerClick || input.primaryReleaseClicks > 1))
            return { .command = Command::Load, .puzzle = puzzles_[index].id };
    } else {
        const auto tile = static_cast<TileType>(activated - firstTileRowId);
        if (const auto* node = nodeFor(tile); node && node->puzzles > 0) {
            select(Subject { tile });
            focus_ = allTilesId;
        }
    }
    return {};
}

} // namespace sokoban
