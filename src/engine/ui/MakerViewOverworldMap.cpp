#include "engine/ui/MakerViewParts.hpp"

#include "engine/ArenaArray.hpp"
#include "engine/ArenaText.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/ui/MakerControls.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sokoban {

using namespace makerView;

namespace {

using Command = MakerOverworldMapAction::Command;
using Tone = uiControls::ButtonTone;

constexpr UiControlId closeId = 1;
constexpr UiControlId moveId = 2;
constexpr UiControlId deleteId = 3;
constexpr UiControlId undoId = 4;
constexpr UiControlId redoId = 5;
constexpr UiControlId archiveId = 6;
constexpr UiControlId firstSlotId = 7;

constexpr float dialogInset = 18.0f;
constexpr float dialogGap = 6.0f;
constexpr float dialogButtonHeight = 32.0f;

struct SlotRange {
    int first = 0;
    int count = 0;
};

// The slots to show along one axis, with room beyond the occupied ones so
// that a screen at the edge can be moved outward.
SlotRange shownSlots(
    std::span<const OverworldScreenSpec> screens,
    int OverworldSlot::* axis)
{
    const auto [first, last] = std::ranges::minmax_element(
        screens, {}, [axis](const OverworldScreenSpec& screen) {
            return screen.slot.*axis;
        });
    const int64_t minimum = first->slot.*axis;
    const int64_t maximum = last->slot.*axis;
    const int64_t padding = maximum - minimum + 1 >= 3 ? 1 : 2;
    using Limits = std::numeric_limits<int>;
    const auto low = std::max<int64_t>(Limits::min(), minimum - padding);
    const auto high = std::min<int64_t>(Limits::max(), maximum + padding);
    return { static_cast<int>(low), static_cast<int>(high - low + 1) };
}

// The slots of the overworld, with the screen in each.
class MapGrid {
public:
    // `area` is what the grid may cover, and its center is the grid's.
    MapGrid(
        FrameArena& arena,
        std::span<const OverworldScreenSpec> screens,
        UiRect area,
        float scale)
        : columns_(shownSlots(screens, &OverworldSlot::x))
        , rows_(shownSlots(screens, &OverworldSlot::y))
        , occupants_(
              arena,
              static_cast<std::size_t>(columns_.count) *
                  static_cast<std::size_t>(rows_.count))
    {
        const float inset = 8.0f * scale;
        pitch_ = std::min(
            { 68.0f * scale,
              (area.size.x - 2.0f * inset) / static_cast<float>(columns_.count),
              (area.size.y - 2.0f * inset) / static_cast<float>(rows_.count) });
        const Vec2 size { static_cast<float>(columns_.count) * pitch_,
                          static_cast<float>(rows_.count) * pitch_ };
        bounds_ = { area.position + (area.size - size) * 0.5f, size };
        for (std::size_t i = 0; i < occupants_.capacity(); ++i)
            occupants_.push_back(0);
        if (occupants_.empty()) return;
        for (const auto& screen : screens)
            occupants_[indexOf(screen.slot)] = screen.id;
    }

    [[nodiscard]] int columns() const { return columns_.count; }
    [[nodiscard]] int rows() const { return rows_.count; }
    [[nodiscard]] float pitch() const { return pitch_; }
    [[nodiscard]] UiRect bounds() const { return bounds_; }
    // By slot, and 0 in an empty one. There are none when the arena has no
    // room for slots this far apart.
    [[nodiscard]] std::span<const OverworldScreenId> occupants() const
    {
        return occupants_;
    }

    [[nodiscard]] std::size_t index(int column, int row) const
    {
        return static_cast<std::size_t>(row) *
            static_cast<std::size_t>(columns_.count) +
            static_cast<std::size_t>(column);
    }
    [[nodiscard]] std::size_t indexOf(OverworldSlot slot) const
    {
        return index(slot.x - columns_.first, slot.y - rows_.first);
    }
    [[nodiscard]] OverworldSlot slotAt(std::size_t index) const
    {
        const auto [column, row] = cellOf(index);
        return { columns_.first + column, rows_.first + row };
    }
    [[nodiscard]] UiRect slotBounds(std::size_t index) const
    {
        const auto [column, row] = cellOf(index);
        return { bounds_.position +
                     Vec2 { static_cast<float>(column) * pitch_,
                            static_cast<float>(row) * pitch_ },
                 { pitch_, pitch_ } };
    }

private:
    [[nodiscard]] std::pair<int, int> cellOf(std::size_t index) const
    {
        const auto offset = static_cast<int>(index);
        return { offset % columns_.count, offset / columns_.count };
    }

    SlotRange columns_;
    SlotRange rows_;
    float pitch_ = 0.0f;
    UiRect bounds_;
    ArenaArray<OverworldScreenId> occupants_;
};

// How full each block of slots is. A very large world would not leave room in
// the draw list for the dialog and its controls if every screen were drawn.
void drawCoverage(UiContext& ui, const MapGrid& grid, float cellInset)
{
    constexpr int blockSize = 3;
    for (int row = 0; row < grid.rows(); row += blockSize) {
        const int height = std::min(blockSize, grid.rows() - row);
        for (int column = 0; column < grid.columns(); column += blockSize) {
            const int width = std::min(blockSize, grid.columns() - column);
            int count = 0;
            for (int dy = 0; dy < height; ++dy) {
                for (int dx = 0; dx < width; ++dx) {
                    if (grid.occupants()[grid.index(column + dx, row + dy)] != 0)
                        ++count;
                }
            }
            if (count == 0) continue;
            const Vec2 inset { cellInset, cellInset };
            const Vec2 block { static_cast<float>(width) * grid.pitch(),
                               static_cast<float>(height) * grid.pitch() };
            const float density = static_cast<float>(count) /
                static_cast<float>(width * height);
            ui.rect(
                { grid.slotBounds(grid.index(column, row)).position + inset,
                  block - inset * 2.0f },
                toVec4(xyz(accentInk), 0.22f + density * 0.78f));
        }
    }
}

void drawGrid(
    UiContext& ui,
    const MapGrid& grid,
    std::size_t screenCount,
    OverworldScreenId activeScreen,
    const UiInteraction& interaction,
    float scale)
{
    const float pitch = grid.pitch();
    const auto [origin, size] = grid.bounds();
    const float stroke = std::min(scale, pitch * 0.18f);
    for (int column = 0; column <= grid.columns(); ++column) {
        const float x = origin.x + static_cast<float>(column) * pitch;
        ui.rect({ { x, origin.y }, { stroke, size.y + stroke } }, divider);
    }
    for (int row = 0; row <= grid.rows(); ++row) {
        const float y = origin.y + static_cast<float>(row) * pitch;
        ui.rect({ { origin.x, y }, { size.x + stroke, stroke } }, divider);
    }
    const float cellInset = std::min(2.0f * scale, pitch * 0.14f);
    const Vec2 inset { cellInset, cellInset };
    const bool dense = screenCount > 3500;
    if (dense) drawCoverage(ui, grid, cellInset);
    const auto occupants = grid.occupants();
    for (std::size_t i = 0; i < occupants.size(); ++i) {
        const auto occupant = occupants[i];
        const UiControlId id = firstSlotId + i;
        const bool highlight =
            interaction.hovered == id || interaction.focused == id;
        const bool selected = occupant != 0 && occupant == activeScreen;
        if (!highlight && (occupant == 0 || (dense && !selected))) continue;
        const UiRect cell = grid.slotBounds(i);
        const UiRect bounds { cell.position + inset, cell.size - inset * 2.0f };
        if (pitch < 18.0f * scale) {
            ui.rect(
                bounds,
                selected        ? accentInk
                    : highlight ? uiTheme::field
                                : chrome);
            continue;
        }
        const auto face = makerControls::choiceTile(
            ui, interaction, id, bounds, selected, highlight, scale);
        if (occupant == 0) continue;
        const auto label = joinText(ui.frameArena(), { occupant });
        const auto labelBounds = uiControls::buttonLabelBounds(bounds, scale);
        ui.centeredText(
            labelBounds,
            label,
            face.ink,
            fitLabel(ui, label, 17.0f * scale, labelBounds.size.x));
    }
}

void drawClippedText(
    UiContext& ui,
    UiRect bounds,
    std::string_view text,
    float size)
{
    ui.pushClip(bounds);
    ui.text(bounds.position, text, mutedInk, size);
    ui.popClip();
}

enum class DeleteAnswer : uint8_t { None, Cancel, Delete };

DeleteAnswer askToDelete(
    UiContext& ui,
    Vec2 viewport,
    float maximumWidth,
    float scale,
    OverworldScreenId screen,
    const MakerViewInput& input,
    UiControlId& focus)
{
    constexpr UiControlId cancelId = 1;
    constexpr UiControlId confirmId = 2;
    const float inset = dialogInset * scale;
    const float buttonHeight = dialogButtonHeight * scale;
    const Vec2 size { std::min(440.0f * scale, maximumWidth), 184.0f * scale };
    const UiRect panel { (viewport - size) * 0.5f, size };
    const float width = size.x - 2.0f * inset;
    const float right = panel.position.x + size.x - inset;
    const float bottom = panel.position.y + size.y - inset;
    const UiRect confirm { { right - 128.0f * scale, bottom - buttonHeight },
                           { 128.0f * scale, buttonHeight } };
    const UiRect cancel {
        confirm.position - Vec2 { 94.0f * scale + dialogGap * scale, 0.0f },
        { 94.0f * scale, buttonHeight },
    };
    const UiContext::Popup popup(ui, UiPopup::MakerMapConfirm);
    ui.rect({ {}, viewport }, uiTheme::veil);
    ui.panel(panel, UiPanelPattern::Diamonds);
    ui.pushClip(panel);
    drawFittedHeading(
        ui,
        panel.position + Vec2 { inset, 14.0f * scale },
        trf(ui.frameArena(),
            MakerText::DeleteScreenQuestion,
            { { "screen", screen } }),
        ink,
        24.0f * scale,
        width);
    ui.divider({ panel.position + Vec2 { inset, 49.0f * scale },
                 { width, scale } });
    const auto& lines = ui.wrapText(
        tr(MakerText::ThisMovesTheScreenAndIts), width, 16.0f * scale);
    float y = panel.position.y + 60.0f * scale;
    for (const auto& line : lines) {
        ui.text({ panel.position.x + inset, y }, line, mutedInk, 16.0f * scale);
        y += 22.0f * scale;
    }
    UiInteraction interaction;
    if (input.interactive) {
        const std::array regions { UiControlRegion { cancelId, cancel },
                                   UiControlRegion { confirmId, confirm } };
        interaction = ui.resolveControls(
            "Maker Delete Screen",
            regions,
            focus == 0 ? cancelId : focus,
            input.navigation);
        focus = interaction.focused;
    }
    const auto button = [&](UiControlId id, UiRect bounds, std::string_view label, Tone tone) {
        return uiControls::button(
            ui, interaction, id, bounds, label, tone, 0.70f * scale);
    };
    const bool cancelled =
        button(cancelId, cancel, tr(CommonText::Cancel), Tone::Normal);
    const bool confirmed =
        button(confirmId, confirm, tr(MakerText::DeleteScreen), Tone::Danger);
    ui.popClip();
    return confirmed ? DeleteAnswer::Delete
        : cancelled  ? DeleteAnswer::Cancel
                     : DeleteAnswer::None;
}

// The slot that the focus begins at: the active screen's, or to restore a
// screen, the next empty one after it.
std::size_t firstFocusedSlot(const MapGrid& grid, OverworldSlot active, bool restoring)
{
    const auto occupants = grid.occupants();
    const auto start = occupants.begin() + static_cast<std::ptrdiff_t>(grid.indexOf(active));
    const auto empty = restoring
        ? std::find(start, occupants.end(), OverworldScreenId { 0 }) : occupants.end();
    return static_cast<std::size_t>((empty == occupants.end() ? start : empty) - occupants.begin());
}

// What a slot holds and where it is. Without one, where the active screen is.
std::string_view slotDescription(FrameArena& arena, const MapGrid& grid,
    std::optional<std::size_t> pointed, std::optional<OverworldSlot> active)
{
    const auto occupants = grid.occupants();
    if (pointed && *pointed < occupants.size()) {
        const auto slot = grid.slotAt(*pointed);
        const auto screen = occupants[*pointed];
        return screen == 0
            ? trf(arena, MakerText::EmptySlotAt, { { "x", slot.x }, { "y", slot.y } })
            : trf(arena, MakerText::ScreenAt, { { "number", screen }, { "x", slot.x }, { "y", slot.y } });
    }
    if (!active) return {};
    return trf(arena, MakerText::SlotCoordinates, { { "x", active->x }, { "y", active->y } });
}

} // namespace

void MakerView::beginOverworldMap()
{
    overworldMap_ = {};
}

void MakerView::chooseRestoreSlot(OverworldScreenId screen)
{
    overworldMap_ = { .restoring = screen };
}

bool MakerView::cancelOverworldMapAction()
{
    if (!overworldMap_.moving && !overworldMap_.deleting &&
        !overworldMap_.restoring)
        return false;
    beginOverworldMap();
    return true;
}

MakerOverworldMapAction MakerView::drawOverworldMap(
    UiContext& ui,
    Vec2 viewport,
    float scale,
    const MakerOverworldMapState& state,
    const MakerViewInput& input)
{
    const UiContext::PlainStyle plain(ui);
    scale = std::min({ scale, viewport.x / 440.0f, viewport.y / 344.0f });
    if (!std::isfinite(scale) || scale <= 0.0f || state.screens.empty())
        return {};
    const float inset = dialogInset * scale;
    const float gap = dialogGap * scale;
    const float buttonHeight = dialogButtonHeight * scale;
    const Vec2 size {
        std::min(780.0f * scale, viewport.x - 2.0f * margin * scale),
        std::min(620.0f * scale, viewport.y - 2.0f * margin * scale),
    };
    const UiRect panel { (viewport - size) * 0.5f, size };
    const float right = panel.position.x + size.x - inset;
    const float bottom = panel.position.y + size.y - inset;
    const float contentWidth = size.x - 2.0f * inset;
    const UiRect map {
        panel.position + Vec2 { inset, 84.0f * scale },
        { contentWidth, size.y - 158.0f * scale },
    };

    // What was begun with a screen ends when another is chosen or it is gone.
    const auto active = std::ranges::find(
        state.screens, state.activeScreen, &OverworldScreenSpec::id);
    const bool canMove = active != state.screens.end();
    auto& pending = overworldMap_;
    if (pending.moving &&
        (!canMove || active->id != pending.moving->screen ||
         active->slot != pending.moving->origin)) {
        pending.moving.reset();
        pending.focus = 0;
    }
    if (pending.deleting &&
        (state.screens.size() <= 1 || !canMove ||
         active->id != *pending.deleting)) {
        pending.deleting.reset();
        pending.focus = 0;
    }
    const bool moving = pending.moving.has_value();
    const bool restoring = pending.restoring.has_value();
    // Either of them asks for an empty slot.
    const bool placing = moving || restoring;

    struct Button {
        UiControlId id;
        UiRect bounds;
        std::string_view label;
        Tone tone = Tone::Normal;
        bool enabled = true;
    };
    std::array<Button, 6> buttons { {
        { closeId,
          { { right - 115.0f * scale, panel.position.y + 12.0f * scale },
            { 115.0f * scale, buttonHeight } },
          tr(MakerText::BackToBoard) },
        { moveId,
          {},
          moving ? tr(MakerText::CancelMove) : tr(MakerText::Move),
          Tone::Accent,
          canMove && !restoring },
        { deleteId,
          {},
          tr(CommonText::Delete),
          Tone::Danger,
          canMove && state.screens.size() > 1 && !placing },
        { undoId, {}, tr(MakerText::Undo), Tone::Normal, state.canUndo },
        { redoId, {}, tr(MakerText::Redo), Tone::Normal, state.canRedo },
        { archiveId,
          {},
          restoring ? tr(MakerText::CancelRestore)
                    : tr(MakerText::RecoverScreen),
          Tone::Normal,
          !moving },
    } };
    const auto actions = std::span(buttons).subspan(1);
    const float actionWidth =
        std::min(136.0f * scale, (contentWidth - 4.0f * gap) / 5.0f);
    for (std::size_t i = 0; i < actions.size(); ++i) {
        actions[i].bounds = { { map.position.x +
                                    static_cast<float>(i) * (actionWidth + gap),
                                bottom - buttonHeight },
                              { actionWidth, buttonHeight } };
    }

    const MapGrid grid(ui.frameArena(), state.screens, map, scale);
    const auto occupants = grid.occupants();
    if (occupants.empty()) return {};
    UiInteraction interaction;
    if (!pending.deleting && input.interactive) {
        ArenaArray<UiControlRegion> regions(
            ui.frameArena(), buttons.size() + occupants.size());
        for (const auto& button : buttons)
            regions.push_back({ button.id, button.bounds, button.enabled });
        for (std::size_t i = 0; i < occupants.size(); ++i) {
            if (placing != (occupants[i] != 0))
                regions.push_back({ firstSlotId + i, grid.slotBounds(i) });
        }
        if (pending.focus == 0) {
            pending.focus = canMove ? firstSlotId + firstFocusedSlot(grid, active->slot, restoring) : closeId;
        }
        interaction = ui.resolveControls(
            "Maker Overworld Map", regions, pending.focus, input.navigation);
        pending.focus = interaction.focused;
    }

    const UiContext::Popup popup(ui, UiPopup::MakerMap);
    ui.rect({ {}, viewport }, uiTheme::veil);
    ui.panel(panel, UiPanelPattern::Diamonds);
    ui.pushClip(panel);
    ui.heading(
        panel.position + Vec2 { inset, 15.0f * scale },
        tr(MakerText::OverworldMap),
        ink,
        24.0f * scale);
    ui.divider({ panel.position + Vec2 { inset, 53.0f * scale },
                 { contentWidth, scale } });
    const auto screenHint = [&](MakerText hint, OverworldScreenId screen) {
        return trf(ui.frameArena(), hint, { { "screen", screen } });
    };
    ui.text(
        panel.position + Vec2 { inset, 61.0f * scale },
        restoring     ? screenHint(MakerText::MapRestoreHint, *pending.restoring)
            : moving  ? screenHint(MakerText::MapMoveHint, active->id)
            : canMove ? screenHint(MakerText::MapOpenHint, active->id)
                      : tr(MakerText::ThereAreNoScreensToBrowse),
        mutedInk,
        15.0f * scale);
    ui.paperRect(map, background, UiPaper::Inset, scale);
    ui.pushClip(map);
    drawGrid(
        ui, grid, state.screens.size(), state.activeScreen, interaction, scale);
    ui.popClip();

    const UiControlId pointed = interaction.hovered >= firstSlotId
        ? interaction.hovered
        : interaction.focused;
    const std::string_view coordinates = slotDescription(ui.frameArena(), grid,
        pointed >= firstSlotId ? std::optional<std::size_t>(pointed - firstSlotId) : std::nullopt,
        canMove ? std::optional(active->slot) : std::nullopt);
    const float statusSize = 14.0f * scale;
    const float statusTop = map.position.y + map.size.y + gap;
    const float statusHeight = 23.0f * scale;
    const float coordinateWidth =
        std::min(contentWidth, ui.measureText(coordinates, statusSize).x);
    if (!coordinates.empty()) {
        drawClippedText(
            ui,
            { { right - coordinateWidth, statusTop },
              { coordinateWidth, statusHeight } },
            coordinates,
            statusSize);
    }
    if (!state.status.empty()) {
        drawClippedText(
            ui,
            { { map.position.x, statusTop },
              { std::max(0.0f, contentWidth - coordinateWidth - gap),
                statusHeight } },
            state.status,
            statusSize);
    }
    for (const auto& button : buttons) {
        (void)uiControls::button(
            ui,
            interaction,
            button.id,
            button.bounds,
            button.label,
            button.tone,
            0.70f * scale,
            button.enabled);
    }
    ui.popClip();

    if (pending.deleting) {
        const auto screen = *pending.deleting;
        const auto answer = askToDelete(
            ui, viewport, size.x, scale, screen, input, pending.focus);
        if (answer != DeleteAnswer::None) beginOverworldMap();
        if (answer != DeleteAnswer::Delete) return {};
        return { .command = Command::Delete, .screen = screen };
    }
    switch (interaction.activated) {
    case 0:
        return {};
    case closeId:
        return { .command = Command::Close };
    case archiveId:
        beginOverworldMap();
        return { .command =
                     restoring ? Command::None : Command::BrowseArchive };
    case moveId:
        if (moving)
            beginOverworldMap();
        else
            pending.moving = MapMove { active->id, active->slot };
        return {};
    case deleteId:
        pending.deleting = active->id;
        pending.focus = 0;
        return {};
    case undoId:
    case redoId:
        beginOverworldMap();
        return { .command = interaction.activated == undoId ? Command::Undo
                                                            : Command::Redo };
    default:
        break;
    }
    const auto index =
        static_cast<std::size_t>(interaction.activated - firstSlotId);
    if (restoring)
        return { .command = Command::Restore,
                 .screen = *pending.restoring,
                 .slot = grid.slotAt(index) };
    if (moving)
        return { .command = Command::Move,
                 .screen = pending.moving->screen,
                 .slot = grid.slotAt(index) };
    return { .command = Command::Jump, .screen = occupants[index] };
}

} // namespace sokoban
