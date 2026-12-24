#include "engine/text/CommonText.hpp"
#include "engine/text/MakerText.hpp"
#include "engine/ui/MakerViewParts.hpp"

#include "engine/ArenaArray.hpp"
#include "engine/ArenaText.hpp"

#include "engine/ui/MakerElevatorShaft.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <array>

namespace sokoban {
namespace {

enum Control : std::uint8_t {
    ShowStart = 1,
    ShowOther,
    Lower,
    Higher,
    Cancel,
    Apply
};
constexpr UiControlId markerBase = UiControlId { 1 } << 48;
// The elevation overlay and world-space markers share a dark backing to
// remain legible against changing board lighting.
constexpr Vec4 dark = uiTheme::ink;
constexpr Vec4 mint { 0.49f, 0.76f, 0.63f, 1.0f };
constexpr Vec4 gold { 0.93f, 0.70f, 0.32f, 1.0f };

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
    elevatorPage_ = -1;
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
    const auto layerLabel = [&](int layer) {
        return trf(ui.frameArena(), MakerText::LayerNumber, { { "number", layer + 1 } });
    };

    makerView::drawChrome(ui, layout);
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
    ArenaArray<std::optional<Vec2>> elevationPoints(
        ui.frameArena(), elevation ? static_cast<std::size_t>(pageSize) : 0);
    std::span<const std::optional<Vec2>> points = state.projectedLayers;
    const float railX =
        shaft.position.x + std::min(shaft.size.x * 0.38f, 100.0f * s);
    const UiRect elevationPanel {
        shaft.position, { std::min(shaft.size.x, 232.0f * s), shaft.size.y }
    };
    if (elevation) {
        for (int layer = first; layer < std::min(count, first + pageSize);
             ++layer) {
            elevationPoints.push_back(
                Vec2 { railX, bottom - 20.0f * s - static_cast<float>(layer - first) * pitch });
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
    const float buttonH = 28.0f * s;
    const auto sideRow = [&](float row) -> UiRect {
        return { palette.position + Vec2 { inset, (30.0f + row * 34.0f) * s },
                 { std::max(0.0f, palette.size.x - inset * 2.0f), buttonH } };
    };
    const auto startLabel = trf(ui.frameArena(), MakerText::LayerNumberStart, { { "number", state.cell.z + 1 } });
    const auto destinationLabel = trf(ui.frameArena(), MakerText::OtherStopLayer, { { "number", state.selectedLayer + 1 } });

    const float headerWidth = layout.toolbar.size.x;
    const float headerButtonW = std::min(72.0f * s, headerWidth * 0.23f);
    const float headerY =
        layout.toolbar.position.y + (layout.toolbar.size.y - buttonH) * 0.5f;
    const auto headerButton = [&](float index) -> UiRect {
        return { { headerWidth - inset - headerButtonW -
                       index * (headerButtonW + inset),
                   headerY },
                 { headerButtonW, buttonH } };
    };
    const float pageButtonW =
        std::max(0.0f, (elevationPanel.size.x - 3.0f * inset) * 0.5f);
    const auto pageButton = [&](float index) -> UiRect {
        return { shaft.position +
                     Vec2 { inset + index * (pageButtonW + inset), 27.0f * s },
                 { pageButtonW, buttonH } };
    };
    const bool paged = elevation && lastPage > 0;
    const std::array buttons {
        PlacementButton { ShowStart, sideRow(0.0f), startLabel },
        PlacementButton { ShowOther, sideRow(1.0f), destinationLabel },
        PlacementButton { Lower,
                          pageButton(0.0f),
                          tr(MakerText::Lower),
                          paged && elevatorPage_ > 0 },
        PlacementButton { Higher,
                          pageButton(1.0f),
                          tr(MakerText::Higher),
                          paged && elevatorPage_ < lastPage },
        PlacementButton { Cancel, headerButton(1.0f), tr(CommonText::Cancel) },
        PlacementButton { Apply, headerButton(0.0f), tr(CommonText::Apply) },
    };

    ArenaArray<UiControlRegion> regions(ui.frameArena(), points.size() + buttons.size());
    ui.pushClip(shaft);
    for (std::size_t i = 0; i < points.size(); ++i) {
        const int layer = first + static_cast<int>(i);
        if (points[i] && layer != state.cell.z)
            regions.push_back(
                { markerBase + layer, ui.visibleRect(around(*points[i], 10.0f * s)) });
    }
    ui.popClip();
    if (elevatorFocus_ == 0) elevatorFocus_ = markerBase + state.selectedLayer;
    for (const auto& b : buttons) {
        if (!paged && b.id != Apply && b.id != Cancel) continue;
        regions.push_back({ b.id, b.bounds, b.enabled });
    }
    const UiInteraction interaction = input.interactive
        ? ui.resolveControls(
              "maker.elevator-placement", regions, elevatorFocus_, input.navigation)
        : UiInteraction {};
    if (input.interactive) elevatorFocus_ = interaction.focused;
    MakerElevatorPlacementAction action;
    const auto activated = interaction.activated;
    if (activated >= markerBase) {
        action = { Command::ChooseLayer, static_cast<int>(activated - markerBase) };
    } else {
        switch (activated) {
        case ShowStart: elevatorPage_ = state.cell.z / pageSize; break;
        case ShowOther: elevatorPage_ = state.selectedLayer / pageSize; break;
        case Lower: --elevatorPage_; break;
        case Higher: ++elevatorPage_; break;
        case Cancel: action.command = Command::Cancel; break;
        case Apply: action.command = Command::Apply; break;
        default: break;
        }
    }

    ui.pushClip(
        { layout.toolbar.position,
          { headerButton(1.0f).position.x - inset, layout.toolbar.size.y } });
    ui.centeredHeading(
        { { inset, headerY },
          { std::min(164.0f * s, headerButton(1.0f).position.x - inset * 2.0f),
            buttonH } },
        tr(MakerText::ElevatorStops),
        uiTheme::ink,
        20.0f * s);
    ui.popClip();
    ui.heading(
        palette.position + Vec2 { inset, 4.0f * s },
        tr(MakerText::Elevator),
        uiTheme::ink,
        17.0f * s);
    for (const auto& b : buttons) {
        if (!paged && (b.id == Lower || b.id == Higher)) continue;
        if (!paged && (b.id == ShowStart || b.id == ShowOther)) {
            ui.centeredText(b.bounds, b.label, b.id == ShowOther ? uiTheme::accent : uiTheme::ink, 15.0f * s);
            continue;
        }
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
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (!points[i]) continue;
        const int layer = first + static_cast<int>(i);
        const Vec2 center = *points[i];
        const bool start = layer == state.cell.z;
        const bool selected = layer == state.selectedLayer;
        const bool active = interaction.focused == markerBase + layer ||
            interaction.hovered == markerBase + layer;
        const Vec4 color = start ? gold : (active || selected ? mint : uiTheme::paperShade);
        const float r = (start || selected ? 9.0f : 5.0f) * s;
        if (active)
            ui.rect(around(center, r + 3.5f * s), uiTheme::onAccent);
        ui.rect(around(center, r + 2.0f * s), dark);
        ui.rect(around(center, r), color);
        if (start || selected)
            ui.centeredText(around(center, r), start ? "1" : "2", dark, 13.0f * s);
        else
            ui.rect(around(center, 2.5f * s), dark);
        if (!elevation && !start && !selected && !active) continue;
        const auto label = start ? startLabel : layerLabel(layer);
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

    std::string_view hint = tr(MakerText::ChooseTheOtherStop);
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
