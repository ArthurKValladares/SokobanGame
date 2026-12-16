#include "engine/text/CommonText.hpp"
#include "engine/text/MakerText.hpp"
#include "engine/ui/MakerView.hpp"

#include "engine/ui/MakerControls.hpp"
#include "engine/ui/MakerElevatorShaft.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace sokoban {
namespace {

enum Control : UiControlId {
    Earlier = 1,
    Later,
    Move,
    Remove,
    Lower,
    Higher,
    Cancel,
    Apply
};
constexpr UiControlId orderBase = UiControlId { 1 } << 32;
constexpr UiControlId markerBase = UiControlId { 1 } << 48;
// The elevation overlay and world-space markers share a dark backing to
// remain legible against changing board lighting.
constexpr Vec4 dark = uiTheme::ink;
constexpr Vec4 mint { 0.49f, 0.76f, 0.63f, 1.0f };
constexpr Vec4 gold { 0.93f, 0.70f, 0.32f, 1.0f };

int stopRank(std::span<const int> stops, int layer)
{
    const auto it = std::ranges::find(stops, layer);
    return it == stops.end() ? 0 : 1 + static_cast<int>(it - stops.begin());
}

UiRect around(Vec2 center, float radius)
{
    return { center - Vec2 { radius, radius },
             { radius * 2.0f, radius * 2.0f } };
}

void drawBoardAnchor(
    UiContext& ui,
    const MakerElevatorPlacementState& state,
    UiRect elevationPanel,
    float scale)
{
    if (state.cell.z < 0 ||
        static_cast<std::size_t>(state.cell.z) >= state.projectedLayers.size())
        return;
    const auto platform = state.projectedLayers[state.cell.z];
    if (!platform || !ui.contains(state.scene, *platform) ||
        ui.contains(elevationPanel, *platform))
        return;
    ui.pushClip(state.scene);
    ui.latticeSurface(
        around(*platform, 10.0f * scale), dark, gold, scale, UiPaper::Raised);
    uiControls::latticeMark(ui, *platform, 9.0f * scale, gold);
    const UiRect label { *platform + Vec2 { -29.0f * scale, 12.0f * scale },
                         { 58.0f * scale, 18.0f * scale } };
    ui.paperRect(label, dark, UiPaper::Raised, scale);
    ui.centeredText(label, tr(MakerText::Elevator), gold, 13.0f * scale);
    ui.popClip();
}

struct PlacementButton {
    Control id;
    UiRect bounds;
    std::string_view label;
    bool enabled = true;
};

} // namespace

void MakerView::beginElevatorPlacement()
{
    elevatorFocus_ = 0;
    elevatorDragLayer_.reset();
    elevatorMoveLayer_.reset();
    elevatorPage_ = -1;
    elevatorListSelection_ = -1;
    elevatorOrderScroll_ = {};
}

bool MakerView::cancelElevatorStopMove()
{
    const bool moving =
        elevatorMoveLayer_.has_value() || elevatorDragLayer_.has_value();
    elevatorMoveLayer_.reset();
    elevatorDragLayer_.reset();
    return moving;
}

MakerElevatorPlacementAction MakerView::drawElevatorPlacement(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerElevatorPlacementState& state,
    const MakerViewInput& input)
{
    const UiContext::PlainStyle plain(ui);
    using Command = MakerElevatorPlacementAction::Command;
    const float s = layout.scale;
    const int count = static_cast<int>(state.layerCount);
    const int rank = stopRank(state.stops, state.selectedLayer);
    const bool movable = rank != 0 && state.selectedLayer != state.cell.z;
    const auto layerLabel = [](int layer) {
        return trf(MakerText::LayerNumber, { { "number", layer + 1 } });
    };

    drawChrome(ui, layout);
    ui.setSceneViewport(state.scene);
    const bool elevation = state.projectedLayers.size() != state.layerCount ||
        makerElevatorShaftNeedsElevation(state.projectedLayers, s);
    const UiRect shaft = elevation ? layout.board : state.scene;
    const float bottom = shaft.position.y + shaft.size.y;
    const float pitch = 26.0f * s;
    // Reserve a heading and, on tall shafts, a second row for page controls.
    const auto slots = [&](float header) {
        return std::max(
            1,
            1 +
                static_cast<int>(
                    (shaft.size.y - (header + 30.0f) * s) / pitch));
    };
    const int pageSize = count > slots(28.0f) ? slots(61.0f) : slots(28.0f);
    const int lastPage = count > 0 ? (count - 1) / pageSize : 0;
    if (elevatorPage_ < 0) elevatorPage_ = state.selectedLayer / pageSize;
    elevatorPage_ = std::clamp(elevatorPage_, 0, lastPage);
    const int first = elevation ? elevatorPage_ * pageSize : 0;
    std::vector<std::optional<Vec2>> elevationPoints;
    std::span<const std::optional<Vec2>> points = state.projectedLayers;
    const float railX =
        shaft.position.x + std::min(shaft.size.x * 0.38f, 100.0f * s);
    const UiRect elevationPanel {
        shaft.position, { std::min(shaft.size.x, 232.0f * s), shaft.size.y }
    };
    if (elevation) {
        for (int layer = first; layer < std::min(count, first + pageSize);
             ++layer) {
            elevationPoints.emplace_back(
                Vec2 { railX, bottom - 20.0f * s - (layer - first) * pitch });
        }
        points = elevationPoints;
        drawBoardAnchor(ui, state, elevationPanel, s);
        ui.paperRect(elevationPanel, dark, UiPaper::Raised, s);
        ui.heading(
            shaft.position + Vec2 { 8.0f * s, 4.0f * s },
            tr(MakerText::ShaftElevation),
            uiTheme::onAccent,
            16.0f * s);
    }

    const float inset = 8.0f * s;
    const UiRect palette = layout.palette;
    const float halfWidth =
        std::max(0.0f, (palette.size.x - 3.0f * inset) * 0.5f);
    const float buttonH = 28.0f * s;
    const float controlsY =
        palette.position.y + palette.size.y - inset - buttonH;
    const auto sidebarButton = [&](int col, int row) -> UiRect {
        return { { palette.position.x + inset + col * (halfWidth + inset),
                   controlsY - (1 - row) * (buttonH + 5.0f * s) },
                 { halfWidth, buttonH } };
    };
    const UiRect list { palette.position + Vec2 { inset, 32.0f * s },
                        { std::max(0.0f, palette.size.x - inset * 2.0f),
                          std::max(
                              0.0f,
                              sidebarButton(0, 0).position.y -
                                  palette.position.y - 38.0f * s) } };
    const float rowHeight = 26.0f * s;
    const float listHeight = static_cast<float>(state.stops.size()) * rowHeight;
    elevatorOrderScroll_.setExtents(list.size.y, listHeight);
    if (rank != elevatorListSelection_ && rank != 0)
        elevatorOrderScroll_.reveal((rank - 1) * rowHeight, rank * rowHeight);
    elevatorListSelection_ = rank;
    if (input.interactive)
        elevatorOrderScroll_.scrollWheel(
            ui, list, input.wheelY, input.wheelPosition, 2.0f * rowHeight);
    const bool scrollable = listHeight > list.size.y;
    const auto orderRow = [&](std::size_t index) -> UiRect {
        return { { list.position.x,
                   list.position.y + static_cast<float>(index) * rowHeight -
                       elevatorOrderScroll_.offset() },
                 { list.size.x - (scrollable ? 9.0f * s : 0.0f),
                   rowHeight - 2.0f * s } };
    };

    const float headerWidth = layout.toolbar.size.x;
    const float headerButtonW = std::min(72.0f * s, headerWidth * 0.23f);
    const float headerY =
        layout.toolbar.position.y + (layout.toolbar.size.y - buttonH) * 0.5f;
    const auto headerButton = [&](int index) -> UiRect {
        return { { headerWidth - inset - headerButtonW -
                       index * (headerButtonW + inset),
                   headerY },
                 { headerButtonW, buttonH } };
    };
    const float pageButtonW =
        std::max(0.0f, (elevationPanel.size.x - 3.0f * inset) * 0.5f);
    const auto pageButton = [&](int index) -> UiRect {
        return { shaft.position +
                     Vec2 { inset + index * (pageButtonW + inset), 27.0f * s },
                 { pageButtonW, buttonH } };
    };
    const bool paged = elevation && lastPage > 0;
    const std::array buttons {
        PlacementButton {
            Earlier, sidebarButton(0, 0), tr(MakerText::Earlier), rank > 1 },
        PlacementButton { Later,
                          sidebarButton(1, 0),
                          tr(MakerText::Later),
                          rank > 0 &&
                              rank < static_cast<int>(state.stops.size()) },
        PlacementButton { Move,
                          sidebarButton(0, 1),
                          elevatorMoveLayer_ ? tr(MakerText::StopMove)
                                             : tr(MakerText::Move),
                          movable },
        PlacementButton {
            Remove, sidebarButton(1, 1), tr(MakerText::Remove), movable },
        PlacementButton { Lower,
                          pageButton(0),
                          tr(MakerText::Lower),
                          paged && elevatorPage_ > 0 },
        PlacementButton { Higher,
                          pageButton(1),
                          tr(MakerText::Higher),
                          paged && elevatorPage_ < lastPage },
        PlacementButton { Cancel, headerButton(1), tr(CommonText::Cancel) },
        PlacementButton { Apply, headerButton(0), tr(CommonText::Apply) },
    };

    std::vector<UiControlRegion> regions;
    ui.pushClip(shaft);
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (points[i])
            regions.push_back(
                { markerBase + first + i,
                  ui.visibleRect(around(*points[i], 10.0f * s)) });
    }
    ui.popClip();
    if (elevatorFocus_ == 0) elevatorFocus_ = markerBase + state.selectedLayer;
    auto navigation = input.navigation;
    if (scrollable && list.size.y > 0.0f && input.interactive &&
        navigation.previous != navigation.next && !ui.mousePressPosition() &&
        !ui.mouseDown()) {
        // Include every stop in tab order and reveal it before resolving its
        // clipped hit box.
        std::vector<UiControlId> tabOrder;
        for (const auto& region : regions)
            tabOrder.push_back(region.id);
        for (const int layer : state.stops)
            tabOrder.push_back(orderBase + layer);
        for (const auto& b : buttons)
            if (b.enabled) tabOrder.push_back(b.id);
        const auto it = std::ranges::find(tabOrder, elevatorFocus_);
        const auto index = it == tabOrder.end()
            ? 0U
            : static_cast<std::size_t>(it - tabOrder.begin());
        elevatorFocus_ = tabOrder
            [(index + (navigation.next ? 1 : tabOrder.size() - 1)) %
             tabOrder.size()];
        if (elevatorFocus_ >= orderBase && elevatorFocus_ < markerBase) {
            const int target = stopRank(
                state.stops, static_cast<int>(elevatorFocus_ - orderBase));
            elevatorOrderScroll_.reveal(
                (target - 1) * rowHeight, target * rowHeight);
        }
        navigation.previous = navigation.next = false;
    }
    ui.pushClip(list);
    for (std::size_t i = 0; i < state.stops.size(); ++i)
        regions.push_back(
            { orderBase + state.stops[i], ui.visibleRect(orderRow(i)) });
    ui.popClip();
    for (const auto& b : buttons) {
        if (!paged && (b.id == Lower || b.id == Higher)) continue;
        regions.push_back({ b.id, b.bounds, b.enabled });
    }
    const UiInteraction interaction = input.interactive
        ? ui.resolveControls(
              "maker.elevator-placement", regions, elevatorFocus_, navigation)
        : UiInteraction {};
    if (input.interactive) elevatorFocus_ = interaction.focused;
    const auto pick = [&](Vec2 point) -> std::optional<int> {
        if (const auto slot = pickMakerElevatorLayer(points, shaft, point, s))
            return first + *slot;
        return std::nullopt;
    };
    const auto hovered = pick(ui.mousePosition());
    if (input.interactive) {
        if (const auto press = ui.mousePressPosition())
            elevatorDragLayer_ =
                interaction.pressed >= markerBase ? pick(*press) : std::nullopt;
    }

    const auto selectLayer = [&](int layer) -> MakerElevatorPlacementAction {
        if (!elevatorMoveLayer_) return { Command::ChooseLayer, layer };
        const int source = *elevatorMoveLayer_;
        if (layer == source || stopRank(state.stops, layer) == 0)
            elevatorMoveLayer_.reset();
        return { Command::MoveStop, layer, source };
    };
    MakerElevatorPlacementAction action;
    const UiControlId activated = interaction.activated;
    if (elevatorDragLayer_ && !ui.mouseDown()) {
        const int source = *elevatorDragLayer_;
        elevatorDragLayer_.reset();
        if (const auto release = ui.mouseReleasePosition();
            release && input.interactive) {
            if (const auto dest = pick(*release)) {
                if (source == *dest)
                    action = selectLayer(*dest);
                else if (
                    !elevatorMoveLayer_ && source != state.cell.z &&
                    stopRank(state.stops, source) > 0)
                    action = { Command::MoveStop, *dest, source };
            }
        }
    } else if (
        activated >= markerBase && input.navigation.activate &&
        !interaction.released) {
        action = selectLayer(static_cast<int>(activated - markerBase));
    } else if (activated >= orderBase && activated < markerBase) {
        const int layer = static_cast<int>(activated - orderBase);
        elevatorMoveLayer_.reset();
        action = { Command::ChooseLayer, layer };
        if (elevation) elevatorPage_ = layer / pageSize;
    } else {
        switch (activated) {
        case Earlier:
            action = { Command::Earlier, state.selectedLayer };
            break;
        case Later:
            action = { Command::Later, state.selectedLayer };
            break;
        case Remove:
            action = { Command::Remove, state.selectedLayer };
            break;
        case Move:
            if (elevatorMoveLayer_)
                elevatorMoveLayer_.reset();
            else {
                elevatorMoveLayer_ = state.selectedLayer;
                elevatorFocus_ = markerBase + state.selectedLayer;
            }
            break;
        case Lower:
            --elevatorPage_;
            break;
        case Higher:
            ++elevatorPage_;
            break;
        case Cancel:
            action.command = Command::Cancel;
            break;
        case Apply:
            action.command = Command::Apply;
            break;
        }
        if (activated == Earlier || activated == Later || activated == Remove)
            elevatorMoveLayer_.reset();
    }

    ui.pushClip(
        { layout.toolbar.position,
          { headerButton(1).position.x - inset, layout.toolbar.size.y } });
    ui.centeredHeading(
        { { inset, headerY },
          { std::min(164.0f * s, headerButton(1).position.x - inset * 2.0f),
            buttonH } },
        tr(MakerText::ElevatorStops),
        uiTheme::ink,
        20.0f * s);
    ui.popClip();
    ui.heading(
        palette.position + Vec2 { inset, 4.0f * s },
        tr(MakerText::TravelOrder),
        uiTheme::ink,
        17.0f * s);
    ui.pushClip(list);
    for (std::size_t i = 0; i < state.stops.size(); ++i) {
        const int layer = state.stops[i];
        const UiRect row = orderRow(i);
        if (ui.visibleRect(row).size.y <= 0.0f) continue;
        const UiControlId id = orderBase + layer;
        const bool selected = layer == state.selectedLayer;
        const auto face = makerControls::choiceTile(
            ui, interaction, id, row, selected, interaction.focused == id, s);
        const UiRect badge { uiControls::buttonLabelBounds(row, s).position,
                             { 24.0f * s, row.size.y } };
        ui.centeredText(
            badge, std::to_string(i + 1), uiTheme::accent, 15.0f * s);
        ui.text(
            row.position + Vec2 { 34.0f * s, 2.0f * s },
            layer == state.cell.z
                ? trf(MakerText::LayerNumberStart, { { "number", layer + 1 } })
                : layerLabel(layer),
            face.ink,
            15.0f * s);
    }
    ui.popClip();
    if (scrollable && input.interactive)
        elevatorOrderScroll_.drawScrollbar(
            ui,
            "maker.elevator-order",
            { { list.position.x + list.size.x - 7.0f * s, list.position.y },
              { 7.0f * s, list.size.y } });
    for (const auto& b : buttons) {
        if (!paged && (b.id == Lower || b.id == Higher)) continue;
        (void)uiControls::button(ui, interaction, b.id, b.bounds, b.label,
            b.id == Apply ? uiControls::ButtonTone::Accent : uiControls::ButtonTone::Normal,
            0.65f * s, b.enabled);
    }

    ui.pushClip(shaft);
    std::optional<Vec2> previous;
    for (const auto& point : points) {
        if (previous && point) {
            ui.line(*previous, *point, dark, 5.0f * s);
            ui.line(*previous, *point, mint, 2.0f * s);
        }
        previous = point;
    }
    const auto moving =
        elevatorMoveLayer_ ? elevatorMoveLayer_ : elevatorDragLayer_;
    const int movingRank =
        moving && *moving != state.cell.z ? stopRank(state.stops, *moving) : 0;
    std::optional<int> destination = hovered;
    if (!destination && elevatorMoveLayer_ && interaction.focused >= markerBase)
        destination = static_cast<int>(interaction.focused - markerBase);
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (!points[i]) continue;
        const int layer = first + static_cast<int>(i);
        const Vec2 center = *points[i];
        const int authoredRank = stopRank(state.stops, layer);
        const bool preview =
            movingRank > 0 && !authoredRank && destination == layer;
        const int number = preview ? movingRank : authoredRank;
        const bool start = layer == state.cell.z;
        const bool active = layer == state.selectedLayer ||
            interaction.focused == markerBase + layer || hovered == layer;
        const bool movingAway =
            movingRank > 0 && moving == layer && destination != layer;
        const Vec4 color = start
            ? gold
            : (!movingAway && (active || number) ? mint : uiTheme::paperShade);
        const float r = (number ? 9.0f : 5.0f) * s;
        if (active || preview)
            ui.rect(around(center, r + 3.5f * s), preview ? gold : uiTheme::onAccent);
        ui.rect(around(center, r + 2.0f * s), dark);
        ui.rect(around(center, r), color);
        if (number)
            ui.centeredText(
                around(center, r), std::to_string(number), dark, 13.0f * s);
        else
            ui.rect(around(center, 2.5f * s), dark);
        if (!elevation && !start && !active) continue;
        const std::string label = start
            ? trf(MakerText::LayerNumberStart, { { "number", layer + 1 } })
            : layerLabel(layer);
        const float labelWidth = ui.measureText(label, 13.0f * s).x + 8.0f * s;
        const bool fitsRight = center.x + 12.0f * s + labelWidth <=
            shaft.position.x + shaft.size.x;
        const float x = fitsRight || elevation
            ? center.x + 12.0f * s
            : center.x - 12.0f * s - labelWidth;
        const UiRect labelBounds { { x, center.y - 9.0f * s },
                                   { labelWidth, 18.0f * s } };
        ui.paperRect(labelBounds, dark, UiPaper::Raised, s);
        ui.centeredText(labelBounds, label, color, 13.0f * s);
    }
    ui.popClip();

    std::string_view hint = tr(MakerText::ClickALayerToAddA);
    if (layout.footer.size.x < 460.0f * s)
        hint = tr(MakerText::ClickToPlaceDragToMove);
    if (elevatorMoveLayer_) hint = tr(MakerText::ChooseAnEmptyLayerForThis);
    if (!state.error.empty()) hint = state.error;
    ui.pushClip(layout.footer);
    ui.text(
        layout.footer.position + Vec2 { inset, 5.0f * s },
        hint,
        state.error.empty() ? uiTheme::ink : uiTheme::danger,
        15.0f * s);
    ui.popClip();
    return action;
}

} // namespace sokoban
