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
#include <iterator>
#include <utility>

namespace sokoban {

using namespace makerView;

namespace {

using Command = MakerTileGraphAction::Command;
using Tone = uiControls::ButtonTone;

constexpr UiControlId closeId = 1;
constexpr UiControlId graphId = 2;
constexpr UiControlId fewerId = 3;
constexpr UiControlId moreId = 4;
constexpr UiControlId allTilesId = 5;
constexpr UiControlId loadId = 6;
constexpr UiControlId canvasId = 7;
constexpr UiControlId listId = 8;
constexpr UiControlId fewestId = 9;
constexpr UiControlId tilesTabId = 10;
constexpr UiControlId puzzlesTabId = 11;
constexpr UiControlId onlyWithId = 12;
constexpr UiControlId withoutId = 13;
constexpr UiControlId firstKindId = 100;
constexpr UiControlId firstFilterId = 200;
// More would leave their buttons too narrow to read.
constexpr std::size_t maximumFilters = 6;
// The rows of the list: a tile by its type, or a puzzle by its index.
constexpr UiControlId firstTileRowId = 1000;
constexpr UiControlId firstPuzzleRowId = 2000;
// A tile or a pair in the graph, or a pair in its list, by its tiles.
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

struct Button {
    UiControlId id;
    UiRect bounds;
    std::string_view label;
    Tone tone = Tone::Normal;
    bool enabled = true;
    bool selected = false;
    bool choice = false;
};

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
    UiRect side;
};

// A tile, a pair of them, or a puzzle.
struct MakerTileGraphView::Row {
    UiControlId id;
    Subject subject;
    std::string_view puzzle;
    uint32_t puzzles = 0;
    bool selected = false;
};

struct MakerTileGraphView::Pane {
    UiRect bounds;
    std::string_view scrollId;
    UiScroll& scroll;
    ArenaArray<Row> rows;
    // Whether a row tells its share of the puzzles too.
    bool shares = false;

    [[nodiscard]] UiRect rowBounds(std::size_t index, float scale) const
    {
        const float pitch = rowPitch * scale;
        return {
            bounds.position +
                Vec2 { 0.0f,
                       static_cast<float>(index) * pitch -
                           scroll.offset() * scale },
            { bounds.size.x - 10.0f * scale, pitch - 3.0f * scale },
        };
    }
};

void MakerTileGraphView::open(
    std::vector<MakerTileGraph::Puzzle> puzzles,
    std::size_t unreadable)
{
    allPuzzles_ = std::move(puzzles);
    unreadable_ = unreadable;
    error_.clear();
    scroll_ = {};
    tileScroll_ = {};
    pairScroll_ = {};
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
    puzzles_.clear();
    std::ranges::copy_if(
        allPuzzles_, std::back_inserter(puzzles_), [&](const auto& puzzle) {
            return std::ranges::all_of(filters_, [&](const Filter& filter) {
                return uses(puzzle, { filter.tile }) != filter.without;
            });
        });
    selectedPuzzle_.reset();
    MakerPuzzleTiles shown;
    for (const auto& definition : tileTypeDefinitions()) {
        if (showsKind(static_cast<std::size_t>(tileKind(definition.type))))
            shown.set(static_cast<std::size_t>(definition.type));
    }
    graph_.build(puzzles_, shown);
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
    // A pair chosen among those with one tile leaves that list as it is.
    if (!subject || !subject->pair() || !subject->has(pairsWith_)) {
        pairsWith_ =
            subject && !subject->pair() ? subject->first : TileType::Air;
        pairScroll_ = {};
    }
    selectedPuzzle_.reset();
    scroll_ = {};
    error_.clear();
}

bool MakerTileGraphView::filteredBy(TileType tile) const
{
    return findIn(filters_, tile, &Filter::tile) != nullptr;
}

void MakerTileGraphView::addFilter(TileType tile, bool without)
{
    if (filteredBy(tile) || filters_.size() >= maximumFilters) return;
    filters_.push_back({ tile, without });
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
    const MakerTileGraph::Puzzle* puzzle,
    const MakerViewInput& input) const
{
    const float scale = layout.scale;
    // A puzzle that is pointed at or chosen shows its own tiles.
    if (pointed) puzzle = nullptr;
    const auto subject = pointed ? pointed : puzzle ? std::nullopt : selected_;
    const auto lit = [&](const MakerTileGraph::Link& link) {
        const auto ends = subjectOf(link);
        if (puzzle) return uses(*puzzle, ends);
        if (!subject) return false;
        return ends.has(subject->first) &&
            (!subject->pair() || ends.has(subject->second));
    };
    const auto drawLinks = [&](bool drawLit) {
        for (const auto& link : shownLinks()) {
            if (lit(link) != drawLit) continue;
            const float share = static_cast<float>(link.puzzles) /
                static_cast<float>(graph_.mostShared());
            const float strength = drawLit ? 0.9f
                : subject || puzzle        ? 0.08f
                                           : 0.22f + 0.4f * share;
            ui.line(
                canvas_.position + graph_.nodes()[link.from].position,
                canvas_.position + graph_.nodes()[link.to].position,
                faded(drawLit ? uiTheme::brass : accentInk, strength),
                thickness(link));
        }
    };
    drawLinks(false);
    drawLinks(true);

    // The tiles that share a puzzle with the subject stay clear with it.
    ArenaArray<bool> near(ui.frameArena(), graph_.usedNodes().size());
    for (const auto& node : graph_.usedNodes())
        near.push_back(
            puzzle ? uses(*puzzle, { node.tile })
                   : !subject || subject->has(node.tile));
    if (subject && !subject->pair() && near.full()) {
        for (const auto& link : shownLinks())
            if (lit(link)) near[link.from] = near[link.to] = true;
    }
    for (std::size_t i = 0; i < near.size(); ++i) {
        const auto& node = graph_.nodes()[i];
        const Vec2 center = canvas_.position + node.position;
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

void MakerTileGraphView::drawPane(
    UiContext& ui,
    const UiInteraction& interaction,
    const Pane& pane,
    float scale,
    const MakerViewInput& input) const
{
    auto& arena = ui.frameArena();
    const float textSize = 15.0f * scale;
    ui.pushClip(pane.bounds);
    for (std::size_t i = 0; i < pane.rows.size(); ++i) {
        const auto& row = pane.rows[i];
        const UiRect bounds = pane.rowBounds(i, scale);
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
        const float textTop = bounds.position.y + 6.5f * scale;
        if (!row.puzzle.empty()) {
            ui.text(
                { label.position.x, textTop },
                row.puzzle,
                face.ink,
                fitLabel(ui, row.puzzle, textSize, label.size.x));
            continue;
        }
        const auto thumbnail = [&](TileType tile) {
            const float side = 23.0f * scale;
            drawTileThumbnail(
                ui,
                { { label.position.x,
                    bounds.position.y + (bounds.size.y - side) * 0.5f },
                  { side, side } },
                tile,
                14.0f * scale,
                input);
            label.position.x += side + 6.0f * scale;
            label.size.x -= side + 6.0f * scale;
        };
        thumbnail(row.subject.first);
        if (row.subject.pair()) thumbnail(row.subject.second);
        // Right-aligned, so that the digits of all the rows line up.
        const auto number = [&](std::string_view text, float width) {
            ui.text(
                { label.position.x + label.size.x -
                      ui.measureText(text, textSize).x,
                  textTop },
                text,
                row.puzzles > 0 ? accentInk : mutedInk,
                textSize);
            label.size.x -= width;
        };
        if (pane.shares) {
            const float share = static_cast<float>(row.puzzles) /
                static_cast<float>(std::max<std::size_t>(1, puzzles_.size()));
            const float thick = 3.0f * scale;
            ui.rect(
                { { bounds.position.x,
                    bounds.position.y + bounds.size.y - thick },
                  { bounds.size.x * share, thick } },
                accentInk);
            number(
                joinText(arena, { std::lround(share * 100.0f), "%" }),
                50.0f * scale);
        }
        const auto count = joinText(arena, { row.puzzles });
        number(count, ui.measureText(count, textSize).x + 6.0f * scale);
        const auto name = title(arena, row.subject);
        ui.text(
            { label.position.x, textTop },
            name,
            row.puzzles == 0 ? mutedInk : face.ink,
            fitLabel(ui, name, textSize, label.size.x));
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
    const auto rect = [scale](float x, float y, float width, float height) {
        return UiRect { { x, y }, { width, height * scale } };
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
    const float space = gap * scale;
    const float controlsTop = layout.panel.position.y + 46.0f * scale;
    const float kindsTop = controlsTop + (buttonHeight + gap) * scale;
    const float top = kindsTop + (28.0f + gap) * scale;
    const float sideWidth = std::min(270.0f * scale, size.x * 0.30f);
    layout.side = { { end.x - sideWidth, top }, { sideWidth, end.y - top } };
    layout.canvas = { { start.x, top },
                      { end.x - sideWidth - 12.0f * scale - start.x,
                        end.y - top } };
    const float edge = 8.0f * scale;
    arrange(
        ui,
        { layout.canvas.position + Vec2 { edge, edge },
          layout.canvas.size - Vec2 { edge, edge } * 2.0f },
        scale);

    // In the order that the keyboard goes through them, except that Load comes
    // after the rows.
    ArenaArray<Button> buttons(arena, 14 + tileKindCount + maximumFilters);
    const float closeLeft = end.x - 115.0f * scale;
    buttons.push_back(
        { closeId,
          rect(closeLeft, start.y - 8.0f * scale, 115.0f * scale, 30.0f),
          tr(MakerText::BackToBoard) });
    const float viewWidth = 74.0f * scale;
    buttons.push_back(
        { .id = graphId,
          .bounds = rect(start.x, controlsTop, viewWidth, buttonHeight),
          .label = tr(MakerText::TileUsageGraph),
          .selected = !listView_,
          .choice = true });
    buttons.push_back(
        { .id = listId,
          .bounds = rect(
              start.x + viewWidth + space,
              controlsTop,
              viewWidth,
              buttonHeight),
          .label = tr(MakerText::TileUsageList),
          .selected = listView_,
          .choice = true });
    // At the right end, what changes the view that is open.
    const float square = buttonHeight * scale;
    const float minimumWidth = 150.0f * scale;
    const float optionsLeft = end.x - minimumWidth - 2.0f * (square + space);

    const bool warns = !error_.empty() || unreadable_ > 0;
    UiRect note = rect(
        start.x + 2.0f * viewWidth + 3.0f * space,
        controlsTop,
        0.0f,
        buttonHeight);
    note.size.x = optionsLeft - 2.0f * space - note.position.x;
    if (!filters_.empty()) {
        // The filters are where the hint is without any.
        const float room = note.size.x * (warns ? 0.6f : 1.0f);
        const float width = std::min(
            170.0f * scale, room / static_cast<float>(filters_.size()) - space);
        for (std::size_t i = 0; i < filters_.size(); ++i) {
            const auto name = trf(
                arena,
                filters_[i].without ? MakerText::TileUsageWithout
                                    : MakerText::TileUsageWith,
                { { "tile", makerTileGuide::familyName(filters_[i].tile) } });
            buttons.push_back(
                { .id = firstFilterId + i,
                  .bounds =
                      rect(note.position.x, controlsTop, width, buttonHeight),
                  .label = joinText(arena, { name, "  \xc3\x97" }),
                  .selected = true });
            note.position.x += width + space;
            note.size.x -= width + space;
        }
    }
    if (listView_) {
        buttons.push_back(
            { .id = fewestId,
              .bounds = rect(
                  optionsLeft, controlsTop, end.x - optionsLeft, buttonHeight),
              .label = tr(MakerText::TileUsageFewestFirst),
              .selected = fewestFirst_,
              .choice = true });
    } else {
        buttons.push_back(
            { .id = fewerId,
              .bounds = rect(optionsLeft, controlsTop, square, buttonHeight),
              .label = "-",
              .enabled = minimumShared_ > 1 });
        buttons.push_back(
            { .id = moreId,
              .bounds = rect(end.x - square, controlsTop, square, buttonHeight),
              .label = "+",
              .enabled = minimumShared_ < graph_.mostShared() });
    }
    const float kindPitch =
        (end.x - start.x + space) / static_cast<float>(tileKindCount);
    for (std::size_t kind = 0; kind < tileKindCount; ++kind) {
        buttons.push_back(
            { .id = firstKindId + kind,
              .bounds = rect(
                  start.x + kindPitch * static_cast<float>(kind),
                  kindsTop,
                  kindPitch - space,
                  28.0f),
              .label = tileKindName(static_cast<TileKind>(kind)),
              .selected = showsKind(kind),
              .choice = true });
    }
    const float sideLeft = layout.side.position.x;
    const float halfWidth = (sideWidth - space) * 0.5f;
    const auto sideHalves = [&](float y, Button first, Button second) {
        first.bounds = rect(sideLeft, y, halfWidth, 28.0f);
        second.bounds = rect(sideLeft + halfWidth + space, y, halfWidth, 28.0f);
        buttons.push_back(first);
        buttons.push_back(second);
    };
    // Beside the graph are the puzzles of what is selected, or a choice of all
    // the tiles and all the puzzles. The other view has the tiles already.
    const bool listsPuzzles = selected_ || listView_ || sidePuzzles_;
    float sideTextTop = top + 4.0f * scale;
    float rowsTop = top + 32.0f * scale;
    if (selected_) {
        sideTextTop = top + 36.0f * scale;
        rowsTop = top + 120.0f * scale;
        buttons.push_back(
            { allTilesId,
              rect(sideLeft, top, sideWidth, 28.0f),
              tr(MakerText::TileUsageAllTiles) });
        const float filterTop = top + 86.0f * scale;
        const bool room = filters_.size() < maximumFilters;
        if (selected_->pair()) {
            const auto wanted =
                static_cast<std::size_t>(!filteredBy(selected_->first)) +
                static_cast<std::size_t>(!filteredBy(selected_->second));
            buttons.push_back(
                { .id = onlyWithId,
                  .bounds = rect(sideLeft, filterTop, sideWidth, 28.0f),
                  .label = tr(MakerText::TileUsageOnlyWithBoth),
                  .enabled = wanted > 0 &&
                      filters_.size() + wanted <= maximumFilters });
        } else {
            const bool enabled = room && !filteredBy(selected_->first);
            sideHalves(
                filterTop,
                { .id = onlyWithId,
                  .label = tr(MakerText::TileUsageOnlyWith),
                  .enabled = enabled },
                { .id = withoutId,
                  .label = tr(MakerText::TileUsageExclude),
                  .enabled = enabled });
        }
    } else if (!listView_) {
        sideTextTop = top + 36.0f * scale;
        rowsTop = top + 62.0f * scale;
        sideHalves(
            top,
            { .id = tilesTabId,
              .label = tr(MakerText::Tiles),
              .selected = !sidePuzzles_,
              .choice = true },
            { .id = puzzlesTabId,
              .label = tr(MakerText::TileUsagePuzzlesTab),
              .selected = sidePuzzles_,
              .choice = true });
    }
    if (listsPuzzles) {
        buttons.push_back(
            { .id = loadId,
              .bounds = rect(sideLeft, end.y - square, sideWidth, buttonHeight),
              .label = tr(MakerText::TileUsageLoadPuzzle),
              .tone = Tone::Accent,
              .enabled = selectedPuzzle_.has_value() });
    }

    // The lists: beside the graph, and in its place.
    const auto addTiles = [&](ArenaArray<Row>& rows) {
        const auto nodes = graph_.nodes();
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const auto& node =
                nodes[listView_ && fewestFirst_ ? nodes.size() - 1 - i : i];
            rows.push_back(
                { .id = firstTileRowId + static_cast<UiControlId>(node.tile),
                  .subject = { node.tile },
                  .puzzles = node.puzzles,
                  .selected = selected_ == Subject { node.tile } });
        }
    };
    const auto pairId = [](Subject subject) {
        return firstSubjectId +
            static_cast<UiControlId>(subject.first) * tileTypeCount +
            static_cast<UiControlId>(subject.second);
    };
    ArenaArray<Pane> panes(arena, 3);
    if (listView_) {
        const float headingHeight = 32.0f * scale;
        const float columns = layout.canvas.size.x - 12.0f * scale;
        const float height = layout.canvas.size.y - headingHeight;
        const float tilesWidth = columns * 0.42f;
        panes.push_back(
            { .bounds = { { start.x, top + headingHeight },
                          { tilesWidth, height } },
              .scrollId = "maker.tile.usage.tiles",
              .scroll = tileScroll_,
              .rows = ArenaArray<Row>(arena, graph_.nodes().size()),
              .shares = true });
        addTiles(panes.back().rows);
        const auto pairs = graph_.pairs();
        panes.push_back(
            { .bounds = { { start.x + tilesWidth + 12.0f * scale,
                            top + headingHeight },
                          { columns - tilesWidth, height } },
              .scrollId = "maker.tile.usage.pairs",
              .scroll = pairScroll_,
              .rows = ArenaArray<Row>(arena, pairs.size()),
              .shares = true });
        for (std::size_t i = 0; i < pairs.size(); ++i) {
            const auto& pair = pairs[fewestFirst_ ? pairs.size() - 1 - i : i];
            const auto subject = subjectOf(pair);
            if (pairsWith_ != TileType::Air && !subject.has(pairsWith_))
                continue;
            panes.back().rows.push_back(
                { .id = pairId(subject),
                  .subject = subject,
                  .puzzles = pair.puzzles,
                  .selected = selected_ == subject });
        }
    }
    const float rowsBottom = end.y - (listsPuzzles ? square + space : 0.0f);
    panes.push_back(
        { .bounds = { { sideLeft, rowsTop },
                      { sideWidth, std::max(0.0f, rowsBottom - rowsTop) } },
          .scrollId = "maker.tile.graph.scroll",
          .scroll = scroll_,
          .rows = ArenaArray<Row>(
              arena, listsPuzzles ? puzzles_.size() : graph_.nodes().size()) });
    if (listsPuzzles) {
        for (std::size_t i = 0; i < puzzles_.size(); ++i) {
            if (selected_ && !uses(puzzles_[i], *selected_)) continue;
            panes.back().rows.push_back(
                { .id = firstPuzzleRowId + i,
                  .puzzle = puzzles_[i].name,
                  .selected = selectedPuzzle_ == i });
        }
    } else {
        addTiles(panes.back().rows);
    }
    std::size_t rowCount = 0;
    for (const auto& pane : panes)
        rowCount += pane.rows.size();

    const UiContext::Popup popup(ui, UiPopup::MakerTileGraph);
    ui.rect({ {}, viewport }, uiTheme::veil);
    ui.panel(layout.panel, UiPanelPattern::Diamonds);
    ui.pushClip(layout.panel);
    for (auto& pane : panes) {
        pane.scroll.setExtents(
            pane.bounds.size.y / scale,
            rowPitch * static_cast<float>(pane.rows.size()));
        pane.scroll.scrollWheel(
            ui, pane.bounds, input.wheelY, input.wheelPosition);
        pane.scroll.drawScrollbar(
            ui,
            pane.scrollId,
            { pane.bounds.position +
                  Vec2 { pane.bounds.size.x - 7.0f * scale, 0.0f },
              { 7.0f * scale, pane.bounds.size.y } });
    }

    // The keyboard also reaches the rows that are scrolled out of view.
    UiNavigation navigation = input.navigation;
    if (movesFocus(ui, navigation)) {
        ArenaArray<UiControlId> order(arena, buttons.size() + rowCount);
        for (const auto& button : buttons) {
            if (button.id != loadId && button.enabled)
                order.push_back(button.id);
        }
        for (const auto& pane : panes)
            for (const auto& row : pane.rows)
                order.push_back(row.id);
        if (buttons.back().id == loadId && buttons.back().enabled)
            order.push_back(loadId);
        focus_ = steppedFocus(order, focus_, navigation.next);
        for (auto& pane : panes) {
            const auto row = std::ranges::find(pane.rows, focus_, &Row::id);
            if (row == pane.rows.end()) continue;
            const float rowTop =
                rowPitch * static_cast<float>(row - pane.rows.begin());
            pane.scroll.reveal(rowTop, rowTop + rowPitch);
        }
        navigation.previous = navigation.next = false;
    }

    // The whole graph is one control, whose identity is what the pointer is on.
    // A press and its release must then be on the same tile or line.
    const Vec2 pointer = ui.mouseReleasePosition().value_or(
        ui.mousePressPosition().value_or(ui.mousePosition()));
    const auto under = listView_ ? std::nullopt : subjectAt(pointer);
    const UiControlId underId = under ? pairId(*under) : canvasId;
    ArenaArray<UiControlRegion> regions(arena, buttons.size() + rowCount + 1);
    if (!listView_) regions.push_back({ underId, layout.canvas, true, false });
    for (const auto& button : buttons)
        regions.push_back({ button.id, button.bounds, button.enabled });
    for (const auto& pane : panes) {
        ui.pushClip(pane.bounds);
        for (std::size_t i = 0; i < pane.rows.size(); ++i) {
            const UiRect visible = ui.visibleRect(pane.rowBounds(i, scale));
            if (visible.size.y > 0.0f)
                regions.push_back({ pane.rows[i].id, visible });
        }
        ui.popClip();
    }
    UiInteraction interaction;
    if (input.interactive) {
        interaction = ui.resolveControls(
            "Maker Tile Usage",
            regions,
            focus_ == 0 ? closeId : focus_,
            navigation);
        focus_ = interaction.focused;
    }

    // The tile or pair of a control, in the graph or in a list. Nothing for one
    // that no puzzle has, which there is nothing to show of.
    const auto subjectOfControl =
        [&](UiControlId id) -> std::optional<Subject> {
        Subject subject;
        if (id >= firstSubjectId) {
            const auto tiles = id - firstSubjectId;
            subject = { static_cast<TileType>(tiles / tileTypeCount),
                        static_cast<TileType>(tiles % tileTypeCount) };
        } else if (id >= firstTileRowId && id < firstPuzzleRowId) {
            subject = { static_cast<TileType>(id - firstTileRowId) };
        } else {
            return std::nullopt;
        }
        return count(subject) > 0 ? std::optional { subject } : std::nullopt;
    };
    const auto pointed = subjectOfControl(interaction.hovered);
    // The puzzles of what is selected are in the list already.
    const bool showTooltip = pointed && pointed != selected_ &&
        (listView_ || interaction.hovered >= firstSubjectId);
    const MakerTileGraph::Puzzle* shownPuzzle =
        selectedPuzzle_ ? &puzzles_[*selectedPuzzle_] : nullptr;
    if (interaction.hovered >= firstPuzzleRowId &&
        interaction.hovered < firstSubjectId)
        shownPuzzle = &puzzles_[interaction.hovered - firstPuzzleRowId];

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
    if (warns || filters_.empty()) {
        ui.pushClip(note);
        const std::string_view text = !error_.empty() ? std::string_view(error_)
            : unreadable_ > 0 ? trn(arena,
                                    MakerText::TileUsageUnreadable,
                                    static_cast<long long>(unreadable_))
                              : tr(MakerText::TileUsageHint);
        ui.text(
            note.position + Vec2 { 0.0f, 7.0f * scale },
            text,
            warns ? errorInk : mutedInk,
            fitLabel(ui, text, noteSize, note.size.x));
        ui.popClip();
    }

    const bool empty = graph_.usedNodes().empty();
    if (listView_) {
        const auto columnHeading = [&](const Pane& pane,
                                       std::string_view text) {
            ui.text(
                pane.bounds.position - Vec2 { 0.0f, 26.0f * scale },
                text,
                ink,
                fitLabel(ui, text, 17.0f * scale, pane.bounds.size.x));
        };
        columnHeading(panes[0], tr(MakerText::Tiles));
        columnHeading(
            panes[1],
            pairsWith_ == TileType::Air
                ? tr(MakerText::TileUsageCombinations)
                : trf(arena,
                      MakerText::TileUsageCombinationsWith,
                      { { "tile", makerTileGuide::familyName(pairsWith_) } }));
    } else {
        const auto minimum =
            trf(arena,
                MakerText::TileUsageMinimum,
                { { "count", minimumShared_ } });
        const UiRect bounds = rect(
            optionsLeft + square + space,
            controlsTop,
            minimumWidth,
            buttonHeight);
        ui.centeredText(
            bounds,
            minimum,
            ink,
            fitLabel(ui, minimum, noteSize, bounds.size.x));
        ui.paperRect(layout.canvas, background, UiPaper::Inset, scale);
        ui.pushClip(layout.canvas);
        if (empty) {
            const auto text =
                tr(allPuzzles_.empty()    ? MakerText::TileUsageNoPuzzles
                       : puzzles_.empty() ? MakerText::TileUsageNoMatch
                                          : MakerText::NoTilesUsed);
            ui.centeredText(
                layout.canvas,
                text,
                mutedInk,
                fitLabel(ui, text, 17.0f * scale, layout.canvas.size.x));
        } else {
            drawGraph(ui, layout, pointed, shownPuzzle, input);
        }
        ui.popClip();
    }

    // Beside it, what the list is of.
    if (selected_) {
        const auto heading = title(arena, *selected_);
        ui.text(
            { sideLeft, sideTextTop },
            heading,
            ink,
            fitLabel(ui, heading, 18.0f * scale, sideWidth));
        ui.text(
            { sideLeft, sideTextTop + 24.0f * scale },
            trn(arena,
                MakerText::TileUsagePuzzles,
                static_cast<long long>(panes.back().rows.size())),
            accentInk,
            noteSize);
    } else {
        const auto text = filters_.empty()
            ? trn(arena,
                  MakerText::TileUsageOfPuzzles,
                  static_cast<long long>(puzzles_.size()))
            : trf(arena,
                  MakerText::TileUsageMatching,
                  { { "count", puzzles_.size() },
                    { "total", allPuzzles_.size() } });
        ui.text(
            { sideLeft, sideTextTop },
            text,
            accentInk,
            fitLabel(ui, text, noteSize, sideWidth));
    }
    for (const auto& pane : panes)
        drawPane(ui, interaction, pane, scale, input);
    for (const auto& button : buttons) {
        const auto face = uiControls::drawButtonSurface(
            ui,
            interaction,
            button.id,
            button.bounds,
            { .tone = button.tone,
              .selected = button.selected,
              .enabled = button.enabled,
              .choice = button.choice },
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
    case graphId:
    case listId:
        listView_ = activated == listId;
        scroll_ = {};
        return {};
    case fewestId:
        fewestFirst_ = !fewestFirst_;
        tileScroll_ = {};
        pairScroll_ = {};
        return {};
    case tilesTabId:
    case puzzlesTabId:
        sidePuzzles_ = activated == puzzlesTabId;
        selectedPuzzle_.reset();
        scroll_ = {};
        return {};
    case onlyWithId:
    case withoutId: {
        const auto subject = *selected_;
        addFilter(subject.first, activated == withoutId);
        if (subject.pair()) addFilter(subject.second, false);
        rebuild();
        return {};
    }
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
    if (const auto subject = subjectOfControl(activated)) {
        select(subject);
        // The row it was chosen with is gone when the puzzles replace it.
        if (!listView_ && activated < firstSubjectId) focus_ = allTilesId;
    } else if (activated >= firstPuzzleRowId && activated < firstSubjectId) {
        // As in the other lists of puzzles, a second click or Enter opens it.
        const auto index =
            static_cast<std::size_t>(activated - firstPuzzleRowId);
        const bool again = selectedPuzzle_ == index;
        const bool pointerClick = ui.mouseReleasePosition().has_value();
        selectedPuzzle_ = index;
        if (again && (!pointerClick || input.primaryReleaseClicks > 1))
            return { .command = Command::Load, .puzzle = puzzles_[index].id };
    } else if (activated >= firstFilterId && activated < firstTileRowId) {
        filters_.erase(
            filters_.begin() +
            static_cast<std::ptrdiff_t>(activated - firstFilterId));
        rebuild();
    } else if (activated >= firstKindId && activated < firstFilterId) {
        hiddenKinds_ ^= 1U << (activated - firstKindId);
        rebuild();
    }
    return {};
}

} // namespace sokoban
