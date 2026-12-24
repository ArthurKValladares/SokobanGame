#include "engine/ui/MakerViewParts.hpp"

#include "engine/FrameArray.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/ui/MakerControls.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban::makerView {
namespace {

constexpr UiControlId firstLinkGroupId = 100;
constexpr float rowHeight = 29.0f;
constexpr float rowGap = 3.0f;
constexpr float headerHeight = 25.0f;
constexpr std::size_t actionCapacity = 6;

std::string_view linkKindTitle(const MakerLinkInspector& inspector)
{
    if (!inspector.kind) return tr(MakerText::ConnectTiles);
    switch (*inspector.kind) {
    case MakerLinkInspector::Kind::Device:
        return tr(MakerText::SignalWiring);
    case MakerLinkInspector::Kind::Portal:
        return tr(MakerText::PortalPair);
    case MakerLinkInspector::Kind::Object:
        return tr(MakerText::SynchronizedObjects);
    case MakerLinkInspector::Kind::Selector:
        return tr(MakerText::ConnectPuzzles);
    }
    return {};
}

// What can be done with the selected link.
struct LinkActions {
    std::array<ToolbarControl, actionCapacity> controls;
    std::size_t count = 0;

    [[nodiscard]] std::span<ToolbarControl> all()
    {
        return std::span(controls).first(count);
    }
};

LinkActions linkActions(const MakerLinkInspector& inspector)
{
    using Kind = MakerLinkInspector::Kind;
    LinkActions actions;
    const auto add = [&](bool shown, const ToolbarControl& control) {
        if (shown) actions.controls[actions.count++] = control;
    };
    add(inspector.canCreate,
        { .command = MakerCommand::NewLinkGroup,
          .label = tr(MakerText::NewGroup) });
    add(inspector.canRename,
        { .command = MakerCommand::RenameLinkGroup,
          .label = tr(CommonText::Rename) });
    add(inspector.groupColor.has_value(),
        { .command = MakerCommand::EditLinkGroupColor,
          .label = tr(MakerText::Color),
          .swatch = inspector.groupColor });
    add(inspector.canDisconnect,
        { .command = MakerCommand::Disconnect,
          .label = inspector.kind == Kind::Portal
              ? tr(MakerText::Unpair)
              : tr(MakerText::Disconnect) });
    add(inspector.canClear,
        { .command = MakerCommand::ClearLinkSelection,
          .label = inspector.kind == Kind::Selector
              ? tr(MakerText::ClearSource)
              : tr(MakerText::Deselect) });
    add(inspector.canSelectOther,
        { .command = MakerCommand::SelectOtherLinkEndpoint,
          .label = inspector.kind == Kind::Object
              ? tr(MakerText::CoveredTile)
              : tr(MakerText::TopTile) });
    return actions;
}

// The groups a signal can join, then the tiles or puzzles of the link. Only
// the rows in sight are drawn, since a board may have any number of them.
class LinkRows {
public:
    LinkRows(
        const MakerLinkInspector& inspector,
        UiRect bounds,
        float scale,
        UiScroll& scroll)
        : inspector_(inspector)
        , bounds_(bounds)
        , scale_(scale)
        , scroll_(scroll)
    {
        const float members = inspector.members.empty()
            ? 0.0f
            : headerHeight +
                static_cast<float>(inspector.members.size()) * rowHeight;
        scroll.setExtents(bounds.size.y / scale, groupsHeight() + members);
    }

    [[nodiscard]] std::size_t groupCount() const
    {
        return inspector_.groups.size();
    }
    [[nodiscard]] std::size_t rowsInSight() const
    {
        return static_cast<std::size_t>(
                   std::ceil(bounds_.size.y / (rowHeight * scale_))) +
            2;
    }
    [[nodiscard]] std::size_t firstGroup() const
    {
        return std::min(
            groupCount(),
            static_cast<std::size_t>(
                std::max(0.0f, scroll_.offset() - headerHeight) / rowHeight));
    }
    [[nodiscard]] std::size_t endGroup() const
    {
        return std::min(groupCount(), firstGroup() + rowsInSight());
    }
    [[nodiscard]] UiRect groupBounds(std::size_t index) const
    {
        return { { bounds_.position.x,
                   bounds_.position.y +
                       (headerHeight + static_cast<float>(index) * rowHeight -
                        scroll_.offset()) *
                           scale_ },
                 { bounds_.size.x, (rowHeight - rowGap) * scale_ } };
    }
    void revealGroup(std::size_t index)
    {
        const float top =
            headerHeight + static_cast<float>(index) * rowHeight;
        scroll_.reveal(top, top + rowHeight);
    }
    // Returns the group that was chosen.
    std::optional<std::size_t> draw(
        UiContext& ui,
        const UiInteraction& interaction) const;

private:
    [[nodiscard]] float groupsHeight() const
    {
        return groupCount() > 0
            ? headerHeight + static_cast<float>(groupCount()) * rowHeight
            : 0.0f;
    }

    const MakerLinkInspector& inspector_;
    UiRect bounds_;
    float scale_;
    UiScroll& scroll_;
};

std::optional<std::size_t> LinkRows::draw(
    UiContext& ui,
    const UiInteraction& interaction) const
{
    std::optional<std::size_t> chosen;
    const float textSize = 14.0f * scale_;
    const float left = bounds_.position.x;
    float y = bounds_.position.y - scroll_.offset() * scale_;
    if (groupCount() > 0)
        ui.text({ left, y }, tr(MakerText::AssignToGroup), mutedInk, textSize);
    for (std::size_t i = firstGroup(); i < endGroup(); ++i) {
        const UiRect row = groupBounds(i);
        if (ui.visibleRect(row).size.y <= 0.0f) continue;
        const bool active = inspector_.activeGroup == i;
        const UiControlId id = firstLinkGroupId + i;
        const auto face = makerControls::choiceTile(
            ui, interaction, id, row, active, interaction.focused == id, scale_);
        if (interaction.activated == id && !active) chosen = i;
        float textInset = 10.0f * scale_;
        if (i < inspector_.groupColors.size()) {
            const Vec2 size { 11.0f * scale_, 11.0f * scale_ };
            drawColorSwatch(
                ui,
                { row.position +
                      Vec2 { textInset, (row.size.y - size.y) * 0.5f },
                  size },
                inspector_.groupColors[i],
                scale_);
            textInset += 17.0f * scale_;
        }
        ui.text(
            row.position + Vec2 { textInset, 3.0f * scale_ },
            inspector_.groups[i],
            face.ink,
            textSize);
    }
    if (inspector_.members.empty()) return chosen;

    y += groupsHeight() * scale_;
    ui.text(
        { left, y },
        inspector_.kind == MakerLinkInspector::Kind::Selector
            ? tr(MakerText::UnlockOrder)
            : tr(MakerText::ConnectedTiles),
        mutedInk,
        textSize);
    y += headerHeight * scale_;
    for (const auto& member : inspector_.members) {
        if (y + rowHeight * scale_ > bounds_.position.y &&
            y < bounds_.position.y + bounds_.size.y)
            ui.text({ left, y }, member, ink, textSize);
        y += rowHeight * scale_;
    }
    return chosen;
}

} // namespace

MakerViewAction drawLinkInspector(const PanelFrame& frame)
{
    auto& ui = frame.ui;
    const auto& layout = frame.layout;
    const auto& input = frame.input;
    const auto& toolbar = frame.toolbar;
    const auto& inspector = *frame.state.linkInspector;
    const float scale = layout.scale;
    const float padding = 10.0f * scale;
    const float gap = 6.0f * scale;
    const Vec2 content = layout.palette.position + Vec2 { padding, padding };
    const float width = std::max(0.0f, layout.palette.size.x - padding * 2.0f);
    const float endY =
        layout.palette.position.y + layout.palette.size.y - padding;
    ui.pushClip(layout.palette);
    drawFittedHeading(
        ui,
        content,
        linkKindTitle(inspector),
        ink,
        22.0f * scale,
        toolbar[MakerCommand::ToggleOverworldMode].bounds.position.x -
            content.x - gap);
    ui.divider({ content + Vec2 { 0.0f, 31.0f } * scale, { width, scale } });
    float y = content.y + 39.0f * scale;
    if (!inspector.title.empty()) {
        drawFittedHeading(
            ui, { content.x, y }, inspector.title, accentInk, 16.0f * scale, width);
        y += 23.0f * scale;
    }
    y += drawWrappedText(
        ui,
        { { content.x, y }, { width, std::max(0.0f, endY - y) } },
        inspector.detail.empty() ? tr(MakerText::ClickASignalSourceDevicePortal)
                                 : inspector.detail,
        mutedInk,
        14.0f * scale);
    y += gap;

    auto actions = linkActions(inspector);
    constexpr std::size_t columns = 2;
    const Vec2 button { (width - gap) / static_cast<float>(columns),
                        29.0f * scale };
    for (std::size_t i = 0; i < actions.count; ++i) {
        const std::size_t row = i / columns;
        actions.controls[i].bounds = {
            { content.x + (button.x + gap) * static_cast<float>(i % columns),
              y + (button.y + gap) * static_cast<float>(row) },
            button
        };
    }
    const std::size_t buttonRows = (actions.count + columns - 1) / columns;
    y += static_cast<float>(buttonRows) * (button.y + gap);
    if (!inspector.groups.empty() || !inspector.members.empty()) {
        ui.divider({ { content.x, y + gap }, { width, scale } });
        y += 2.0f * gap;
    }
    const UiRect list { { content.x, y },
                        { std::max(0.0f, width - 9.0f * scale),
                          std::max(0.0f, endY - y) } };
    LinkRows rows(inspector, list, scale, frame.scroll);

    FrameArray<UiControlRegion> regions(
        ui.frameArena(),
        toolbar.size() + actions.count + rows.rowsInSight());
    for (const auto& control : toolbar)
        regions.push_back(
            { commandId(control.command), control.bounds, control.enabled });
    for (const auto& action : actions.all()) {
        regions.push_back({ commandId(action.command),
                            ui.visibleRect(action.bounds),
                            action.enabled });
    }
    UiNavigation navigation = input.navigation;
    if (input.interactive) {
        frame.scroll.scrollWheel(ui, list, input.wheelY, input.wheelPosition);
        if (rows.groupCount() > 0 && list.size.y > 0.0f &&
            movesFocus(ui, navigation)) {
            // The groups out of sight have no region to move to, so the order
            // is worked out here. The group in use cannot be chosen again.
            FrameArray<UiControlId> order(
                ui.frameArena(), regions.size() + rows.groupCount());
            for (const auto& region : regions) {
                if (region.enabled && region.bounds.size.x > 0.0f &&
                    region.bounds.size.y > 0.0f)
                    order.push_back(region.id);
            }
            for (std::size_t i = 0; i < rows.groupCount(); ++i) {
                const UiControlId id = firstLinkGroupId + i;
                if (inspector.activeGroup != i || frame.focus == id)
                    order.push_back(id);
            }
            frame.focus = steppedFocus(order, frame.focus, navigation.next);
            if (frame.focus >= firstLinkGroupId)
                rows.revealGroup(
                    static_cast<std::size_t>(frame.focus - firstLinkGroupId));
            navigation.previous = navigation.next = false;
        }
        frame.scroll.drawScrollbar(
            ui,
            "maker.wiring.scroll",
            {
                { list.position.x + list.size.x + 4.0f * scale,
                  list.position.y },
                { 5.0f * scale, list.size.y },
            });
    }

    ui.pushClip(list);
    for (std::size_t i = rows.firstGroup(); i < rows.endGroup(); ++i) {
        regions.push_back({ firstLinkGroupId + i,
                            ui.visibleRect(rows.groupBounds(i)),
                            true,
                            inspector.activeGroup != i });
    }
    ui.popClip();
    ui.popClip();

    UiInteraction interaction;
    if (input.interactive) {
        interaction = ui.resolveControls(
            "Maker wiring", regions, frame.focus, navigation);
        frame.focus = interaction.focused;
    }
    MakerViewAction result {
        .command =
            drawToolbar(ui, layout, frame.state, toolbar, interaction, true)
    };
    ui.pushClip(layout.palette);
    for (const auto& action : actions.all()) {
        if (drawToolbarControl(ui, action, interaction, true, scale))
            result.command = action.command;
    }
    ui.pushClip(list);
    if (const auto group = rows.draw(ui, interaction)) {
        result.command = MakerCommand::AssignLinkGroup;
        result.linkGroup = group;
    }
    ui.popClip();
    ui.popClip();
    if (input.interactive) {
        drawLinkOverlay(
            ui,
            frame.state.linkViewport.value_or(layout.board),
            scale,
            frame.state.linkLines,
            frame.state.linkMarkers);
    }
    return result;
}

} // namespace sokoban::makerView
