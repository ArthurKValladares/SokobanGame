#include "engine/ui/MakerView.hpp"

#include "engine/ArenaText.hpp"
#include "engine/ui/MakerTileGuide.hpp"
#include "engine/ui/MakerViewParts.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <tuple>

// The frame of the Maker's view and what goes where in it. The parts are in
// the other MakerView*.cpp files.
namespace sokoban {

void makerView::drawChrome(UiContext& ui, const MakerLayout& layout)
{
    const UiRect board = layout.board;
    const float scale = layout.scale;
    const float right = board.position.x + board.size.x;
    const float bottom = board.position.y + board.size.y;
    const float width = layout.toolbar.size.x;
    const float height = layout.footer.position.y + layout.footer.size.y;
    ui.rect({ {}, { width, board.position.y } }, background);
    ui.rect(
        { { 0.0f, board.position.y }, { board.position.x, board.size.y } },
        background);
    ui.rect(
        { { right, board.position.y }, { width - right, board.size.y } },
        background);
    ui.rect({ { 0.0f, bottom }, { width, height - bottom } }, background);
    ui.paperRect(layout.toolbar, chrome, UiPaper::Strip, scale);
    ui.paperRect(layout.footer, chrome, UiPaper::Strip, scale);
    ui.panel(layout.palette);
    ui.divider({ { 0.0f, layout.toolbar.size.y - scale }, { width, scale } });
    ui.divider({ layout.footer.position, { width, scale } });

    // The board's border is outside the shared viewport and picking bounds.
    ui.rect(
        { board.position - Vec2 { scale, scale },
          { board.size.x + 2.0f * scale, scale } },
        divider);
    ui.rect(
        { { board.position.x - scale, bottom },
          { board.size.x + 2.0f * scale, scale } },
        divider);
    ui.rect(
        { { board.position.x - scale, board.position.y },
          { scale, board.size.y } },
        divider);
    ui.rect({ { right, board.position.y }, { scale, board.size.y } }, divider);
}

using namespace makerView;

namespace {

constexpr float compactToolbarHeight = 96.0f;
constexpr float footerHeight = 34.0f;

float usableScale(float scale)
{
    return std::isfinite(scale) && scale > 0.0f ? scale : 1.0f;
}


void drawWorkspaceTitle(
    UiContext& ui,
    const MakerLayout& layout,
    const Toolbar& toolbar,
    bool overworld)
{
    const float scale = layout.scale;
    const float firstRow = 14.0f * scale;
    float end = layout.toolbar.size.x;
    for (const auto& control : toolbar) {
        if (control.bounds.size.x > 0.0f && control.bounds.position.y == firstRow)
            end = std::min(end, control.bounds.position.x);
    }
    const bool wide = end >= 210.0f * scale;
    const auto& campaigns = toolbar[MakerCommand::Campaigns].bounds;
    drawTitle(
        ui,
        layout,
        end,
        tr(overworld
               ? (wide ? MakerText::OverworldMaker : MakerText::Overworld)
               : (wide ? MakerText::SokobanMaker : MakerText::Maker)),
        ink,
        campaigns.size.x > 0.0f && campaigns.position.y > firstRow);
}

std::string_view toolLabel(FrameArena& arena, const MakerViewState& state)
{
    if (state.linkInspector) return tr(MakerText::Connect);
    const auto& decoration = state.tileDecoration;
    if (state.erasing)
        return tr(decoration ? MakerText::EraseDecorations : MakerText::Erase);
    auto label = decoration
        ? TileDecorations::styleLabel(decoration->style)
        : makerTileGuide::brushName(state.brush, state.overworld);
    const uint32_t quarterTurns =
        decoration ? decoration->quarterTurns : state.quarterTurns;
    if (quarterTurns != 0)
        label = joinText(arena, { label, "  ", quarterTurns * 90, "\xc2\xb0" });
    if (state.randomTileVariation && !decoration)
        label = trf(arena, MakerText::ToolRandom, { { "tool", label } });
    return label;
}

std::string_view sessionLabel(FrameArena& arena, const MakerViewState& state)
{
    auto label =
        state.draftName.empty() ? tr(MakerText::Untitled) : state.draftName;
    if (!state.campaignName.empty())
        label = joinText(arena, { state.campaignName, " / ", label });
    if (state.unsavedChanges)
        label = trf(arena, MakerText::SessionUnsaved, { { "name", label } });
    if (state.hovered) {
        label = joinText(
            arena,
            { "X ",
              state.hovered->x,
              "  Y ",
              state.hovered->y,
              "  \xc2\xb7  ",
              label });
    }
    return label;
}

// What a click on the board does. None while the brush paints tiles, for
// which there are two hints.
std::optional<MakerText> boardHint(const MakerViewState& state)
{
    switch (state.panel) {
    case MakerPanel::MeshDecorations:
        return state.meshDecorations.placing
            ? MakerText::ClickASurfaceToPlaceThe
            : MakerText::SelectAMeshToEditIts;
    case MakerPanel::TileDecorations:
        return MakerText::SelectAPlacedPieceOnThe;
    case MakerPanel::GroundPaint:
        if (state.groundPaint.assigning) return MakerText::DragToAssignTheSelectedMap;
        if (!state.groundPaint.paintingMask) return MakerText::ChooseAGroundPaintTool;
        switch (state.groundPaint.brush.tool) {
        case SplatBrush::Tool::Paint: return MakerText::DragToPaintTheSelectedTexture;
        case SplatBrush::Tool::Smooth: return MakerText::DragToSmoothTheBlend;
        case SplatBrush::Tool::Fill: return MakerText::ClickToFillWithTheTexture;
        }
        break;
    case MakerPanel::LevelProperties:
        return MakerText::LevelPropertiesHint;
    case MakerPanel::TileProperties:
        return MakerText::ClickATileToInspectIts;
    default:
        break;
    }
    if (state.linkInspector) return MakerText::ClickATileToInspectItsConnections;
    if (state.area.mode) {
        switch (*state.area.mode) {
        case MakerAreaViewState::Mode::Rectangle:
            return MakerText::DragARectangleOnTheActive;
        case MakerAreaViewState::Mode::FloodFill:
            return MakerText::ClickAConnectedRegionToFill;
        case MakerAreaViewState::Mode::Paste:
            return MakerText::ClickToPasteEscCancels;
        }
    }
    if (state.erasing)
        return state.tileDecoration ? MakerText::DragToEraseDecorations
                                    : MakerText::DragToErase;
    if (state.placingSelector) return MakerText::ClickToPlaceAPuzzleSelector;
    if (state.tileDecoration) return MakerText::DragToPaintDecorations;
    if (state.overworld) return MakerText::PaintBeyondTheEdgeToAdd;
    return std::nullopt;
}

// From left to right: the tool or the overworld screen, a status or a hint,
// and the draft with the cell under the pointer.
void drawFooter(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state)
{
    const float scale = layout.scale;
    const UiRect& footer = layout.footer;
    const float top = footer.position.y + 7.0f * scale;
    const float inset = margin * scale;
    const float textSize = 15.0f * scale;
    const auto drawText = [&](float clipLeft, float clipWidth, float left, std::string_view text, Vec4 color) {
        ui.pushClip({ { clipLeft, footer.position.y },
                      { std::max(0.0f, clipWidth), footer.size.y } });
        ui.text({ left, top }, text, color, textSize);
        ui.popClip();
    };

    float toolEnd = 0.0f;
    if (state.overworld) {
        // The toolbar has controls at this end of the footer.
        const float buttons =
            !toolbarOverflows(layout)
            ? (screenBoundariesWidth + tileUsageWidth + 12.0f) * scale
            : 0.0f;
        const float left = (margin + 121.0f) * scale + buttons;
        const auto label = trf(
            ui.frameArena(),
            MakerText::ScreenCoordinates,
            { { "x", state.overworldScreen.x },
              { "y", state.overworldScreen.y } });
        toolEnd = std::min(
            left + ui.measureText(label, textSize).x + inset,
            footer.size.x * 0.43f + buttons);
        drawText(left, toolEnd - left, left, label, accentInk);
    } else if (state.status.empty() &&
               (state.panel == MakerPanel::Palette ||
                state.panel == MakerPanel::Layers ||
                state.panel == MakerPanel::Problems)) {
        toolEnd = std::min(210.0f * scale, footer.size.x * 0.32f);
        drawText(
            footer.position.x,
            toolEnd,
            inset,
            toolLabel(ui.frameArena(), state),
            accentInk);
    }

    const auto session = sessionLabel(ui.frameArena(), state);
    const float sessionWidth = ui.measureText(session, textSize).x;
    const float sessionSpace = std::min(
        { sessionWidth + inset * 2.0f,
          footer.size.x * 0.52f,
          footer.size.x - toolEnd });
    const float statusSpace =
        std::max(0.0f, footer.size.x - toolEnd - sessionSpace);
    auto status = state.status;
    if (status.empty()) status = state.boardCursorHint;
    if (status.empty()) {
        if (const auto hint = boardHint(state)) {
            status = tr(*hint);
        } else {
            const auto full = tr(MakerText::DragToPaintRightClick);
            status = ui.measureText(full, textSize).x <= statusSpace
                ? full
                : tr(MakerText::DragToPaint);
        }
    }
    drawText(
        toolEnd, statusSpace, std::max(toolEnd, inset), status, mutedInk);
    drawText(
        footer.size.x - sessionSpace,
        sessionSpace,
        footer.size.x - inset - sessionWidth,
        session,
        mutedInk);
}

} // namespace

UiRect MakerView::sceneViewport(UiRect bounds, Vec2 source)
{
    const Vec2 start { std::ceil(bounds.position.x),
                       std::ceil(bounds.position.y) };
    const Vec2 end {
        std::floor(bounds.position.x + bounds.size.x),
        std::floor(bounds.position.y + bounds.size.y),
    };
    const Vec2 available = end - start;
    if (source.x <= 0.0f || source.y <= 0.0f || available.x <= 0.0f ||
        available.y <= 0.0f) {
        return { start, {} };
    }
    const float scale =
        std::min(available.x / source.x, available.y / source.y);
    const Vec2 size { std::floor(source.x * scale),
                      std::floor(source.y * scale) };
    const Vec2 spare = available - size;
    return {
        start + Vec2 { std::floor(spare.x * 0.5f), std::floor(spare.y * 0.5f) },
        size,
    };
}

MakerLayout MakerView::layout(Vec2 viewport, float scale, bool solutionButton)
{
    scale = usableScale(scale);
    const float width = std::max(0.0f, viewport.x / scale);
    const float height = std::max(0.0f, viewport.y / scale);
    const float toolbar = std::min(
        height,
        width >= wideToolbarWidth(solutionButton) ? wideToolbarHeight : compactToolbarHeight);
    const float footer = std::min(height - toolbar, footerHeight);
    const float innerHeight =
        std::max(0.0f, height - toolbar - footer - margin * 2.0f);
    const float paletteWidth =
        std::min(width * 0.45f, std::clamp(width * 0.22f, 202.0f, 268.0f));
    const float boardLeft = std::min(width, paletteWidth + margin * 2.0f);
    const auto pixels = [scale](UiRect rect) -> UiRect {
        return { rect.position * scale, rect.size * scale };
    };
    return {
        .toolbar = pixels({ {}, { width, toolbar } }),
        .palette = pixels(
            { { margin, toolbar + margin }, { paletteWidth, innerHeight } }),
        .board = pixels(
            { { boardLeft, toolbar + margin },
              { std::max(0.0f, width - boardLeft - margin), innerHeight } }),
        .footer = pixels({ { 0.0f, height - footer }, { width, footer } }),
        .scale = scale,
        .solutionButton = solutionButton,
    };
}

MakerLayout MakerView::playtestLayout(Vec2 viewport, float scale, bool timeline)
{
    scale = usableScale(scale);
    const float width = std::max(0.0f, viewport.x);
    const float height = std::max(0.0f, viewport.y);
    const float toolbar = std::min(height, wideToolbarHeight * scale);
    const float footer = timeline ? std::min(height - toolbar, timelineHeight * scale) : 0.0f;
    return {
        .toolbar = { {}, { width, toolbar } },
        .board = { { 0.0f, toolbar }, { width, height - toolbar - footer } },
        .footer = timeline ? UiRect { { 0.0f, height - footer }, { width, footer } } : UiRect {},
        .scale = scale,
    };
}

MakerViewAction MakerView::draw(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const MakerViewInput& input)
{
    const UiContext::PlainStyle plain(ui);
    const float scale = layout.scale;
    const UiRect viewport = state.linkViewport.value_or(layout.board);
    drawChrome(ui, layout);
    if (!input.interactive || state.panel != MakerPanel::Palette ||
        state.linkInspector)
        closeVariationMenu();
    if (!input.interactive || !toolbarOverflows(layout))
        closeToolbarOverflow();
    const bool variationsWereOpen = variationMenuOpen();
    MakerViewInput editorInput = input;
    editorInput.interactive =
        input.interactive && !toolbarOverflowOpen_ && !variationsWereOpen;

    if (state.area.outline && !state.linkInspector)
        drawAreaOutline(ui, viewport, scale, *state.area.outline);
    if (editorInput.interactive && state.boardCursorOutline)
        drawAreaOutline(ui, viewport, scale, *state.boardCursorOutline);
    const MakerViewAction result =
        drawEditorControls(ui, layout, state, editorInput);
    if (editorInput.interactive && state.problemMarker) {
        const std::array markers {
            MakerLinkMarker { *state.problemMarker, errorInk, true }
        };
        drawLinkOverlay(ui, viewport, scale, {}, markers);
    }
    drawFooter(ui, layout, state);

    if (variationsWereOpen) return drawVariationMenu(ui, layout, state, input);
    if (toolbarOverflowOpen_)
        return drawToolbarOverflow(ui, layout, state, input);
    if (result.command == MakerCommand::ToggleToolbarOverflow) {
        toolbarOverflowFocus_ = 0;
        toolbarOverflowScroll_ = {};
        toolbarOverflowOpen_ = true;
        search_.hide();
        ui.cancelPointerInteraction();
        return {};
    }
    return input.interactive ? result : MakerViewAction {};
}

MakerViewAction MakerView::drawEditorControls(
    UiContext& ui,
    const MakerLayout& workspace,
    const MakerViewState& state,
    const MakerViewInput& input)
{
    const float scale = workspace.scale;
    // The tabs are along the bottom of the sidebar.
    auto layout = workspace;
    layout.palette.size.y = std::max(
        0.0f,
        layout.palette.size.y -
            (sidebarTabHeight + sidebarTabInset * 2.0f) * scale);
    const auto split =
        advancePaletteSplit(layout, state.area, ui.animationDeltaSeconds());
    auto toolbar = toolbarControls(ui, workspace, state, split.guideOnly());
    toolbar[MakerCommand::ToggleToolbarOverflow].accented =
        toolbarOverflowOpen_;
    ui.divider({ { workspace.palette.position.x,
                   workspace.palette.position.y + layout.palette.size.y },
                 { workspace.palette.size.x, scale } });
    drawWorkspaceTitle(ui, layout, toolbar, state.overworld);
    followInspection(state);
    const bool palette =
        state.panel == MakerPanel::Palette && !state.linkInspector;
    const auto action = palette
        ? drawPalette(ui, layout, state, input, toolbar, split)
        : drawSidePanel(ui, layout, state, input, toolbar);
    if (!state.placementHint.empty() && (palette || input.interactive)) {
        drawPlacementHint(
            ui,
            layout.board,
            scale,
            state.placementHint,
            palette && state.placementBlocked);
    }
    return action;
}

// Choosing another tile or decoration on the board starts its panel at the
// top, with the keyboard focus on the first control.
void MakerView::followInspection(const MakerViewState& state)
{
    const auto piece = state.panel == MakerPanel::TileDecorations
        ? state.meshDecorations.selected
        : std::nullopt;
    if (piece && piece != inspectedTileDecoration_) {
        panelScroll(MakerPanel::TileDecorations).reveal(0.0f, 0.0f);
        focus_ = firstDecorationControlId;
    }
    inspectedTileDecoration_ = piece;

    const auto cell = state.panel == MakerPanel::TileProperties
        ? state.tilePanel.cell
        : std::nullopt;
    if (cell != inspectedCell_ ||
        (cell && state.tilePanel.focus != inspectionFocus_)) {
        panelScroll(MakerPanel::TileProperties) = {};
        if (cell) focus_ = firstPropertyControlId;
    }
    inspectedCell_ = cell;
    inspectionFocus_ = state.tilePanel.focus;
}

MakerViewAction MakerView::drawSidePanel(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const MakerViewInput& input,
    const Toolbar& toolbar)
{
    search_.hide();
    const PanelFrame frame { ui,      layout, state,
                             input,   toolbar, focus_,
                             panelScroll(state.panel) };
    if (state.panel == MakerPanel::Palette) return drawLinkInspector(frame);
    if (state.panel != MakerPanel::Problems) return drawDetailsPanel(frame);
    const auto action = drawProblemsPanel(frame);
    if (input.interactive && state.linkInspector) {
        drawLinkOverlay(
            ui,
            state.linkViewport.value_or(layout.board),
            layout.scale,
            state.linkLines,
            state.linkMarkers);
    }
    return action;
}

MakerPlaytestAction MakerView::drawPlaytest(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerPlaytestState& state)
{
    const UiContext::PlainStyle plain(ui);
    search_.hide();
    const float scale = layout.scale;
    const float width = layout.toolbar.size.x;
    const float buttonWidth = std::min(176.0f * scale, width * 0.55f);
    const ToolbarControl returnControl {
        MakerCommand::ReturnToMaker,
        { { width - margin * scale - buttonWidth, 14.0f * scale },
          { buttonWidth, 34.0f * scale } },
        state.returnLabel,
        true,
        true,
    };
    std::array<UiControlRegion, 1 + std::tuple_size_v<TimelineButtons>> regions;
    std::size_t regionCount = 0;
    regions[regionCount++] = { commandId(returnControl.command), returnControl.bounds, true, false };
    TimelineButtons buttons;
    if (state.timeline) {
        buttons = timelineButtons(layout, *state.timeline);
        for (const auto& button : buttons)
            regions[regionCount++] = { commandId(button.command), button.bounds, button.enabled, false };
    }
    const UiInteraction interaction =
        ui.resolveControls("Maker Test Play", std::span(regions).first(regionCount), 0);

    ui.paperRect(layout.toolbar, chrome, UiPaper::Strip, scale);
    ui.pushClip(layout.toolbar);
    ui.divider({ { 0.0f, std::max(0.0f, layout.toolbar.size.y - scale) },
                 { width, scale } });
    const std::string_view title =
        state.solved ? tr(MakerText::DraftSolved) : state.title;
    drawTitle(
        ui,
        layout,
        returnControl.bounds.position.x,
        title,
        state.solved ? accentInk : ink);
    const float hintLeft =
        ui.measureHeading(title, 24.0f * scale).x + 64.0f * scale;
    const float hintWidth =
        returnControl.bounds.position.x - 12.0f * scale - hintLeft;
    if (!state.hint.empty() && hintWidth > 0.0f) {
        const UiRect hintBounds { { hintLeft, 0.0f },
                                  { hintWidth, layout.toolbar.size.y } };
        ui.pushClip(hintBounds);
        ui.centeredText(hintBounds, state.hint, mutedInk, 16.0f * scale);
        ui.popClip();
    }
    MakerPlaytestAction action;
    const bool returnToMaker =
        drawToolbarControl(ui, returnControl, interaction, false, scale);
    ui.popClip();
    if (state.timeline) action = drawTimeline(ui, layout, *state.timeline, buttons, interaction);
    if (returnToMaker) action = { returnControl.command };
    return action;
}

} // namespace sokoban
