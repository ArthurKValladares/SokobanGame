#include "engine/ui/MakerViewParts.hpp"

#include "engine/ArenaText.hpp"
#include "engine/Lookup.hpp"
#include "engine/Math.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/text/ShellText.hpp"
#include "engine/ui/UiControls.hpp"

#include <algorithm>
#include <cassert>
#include <utility>

namespace sokoban {
namespace makerView {
namespace {

constexpr float controlHeight = 34.0f;
constexpr float firstRowTop = 14.0f;
constexpr float secondRowTop = 53.0f;
constexpr float compactPaletteWidth = 236.0f;
constexpr float labelSize = 24.0f * 0.72f;

// Where everything in the toolbar goes when it has room for all of it.
struct ToolbarRows {
    UiRect help, back, options, testPlay, playSolution, load, save, newDraft;
    UiRect resize, camera, campaigns;
    std::array<UiRect, 7> tools;
    UiRect layerDown, layerUp;
};

ToolbarRows toolbarRows(const MakerLayout& layout, bool overworld)
{
    const float scale = layout.scale;
    const float height = controlHeight * scale;
    const float gap = toolbarControlGap * scale;
    const float inset = margin * scale;
    const float width = layout.toolbar.size.x;
    const bool wide = width >= wideToolbarWidth(layout.solutionButton) * scale;
    ToolbarRows rows;

    float right = width - inset;
    const auto placeLeftwards = [&](float logicalWidth) -> UiRect {
        const float controlWidth = logicalWidth * scale;
        right -= controlWidth;
        const UiRect bounds { { right, firstRowTop * scale },
                              { controlWidth, height } };
        right -= gap;
        return bounds;
    };
    rows.help = placeLeftwards(controlHeight);
    rows.back = placeLeftwards(58.0f);
    rows.options = placeLeftwards(72.0f);
    rows.testPlay = placeLeftwards(84.0f);
    if (layout.solutionButton) rows.playSolution = placeLeftwards(solutionButtonWidth);
    rows.load = placeLeftwards(64.0f);
    rows.save = placeLeftwards(64.0f);
    rows.newDraft = placeLeftwards(100.0f);

    // The tools share the first row when it is wide enough, and otherwise have
    // the second for themselves.
    const float y = (wide ? firstRowTop : secondRowTop) * scale;
    const bool shortResize = wide && layout.solutionButton && width < 1500.0f * scale;
    const float resizeWidth =
        std::min((overworld ? 196.0f : shortResize ? 74.0f : 126.0f) * scale, width * 0.26f);
    const float resizeEnd = wide ? right : width - inset;
    rows.resize = { { resizeEnd - resizeWidth, y }, { resizeWidth, height } };
    const float cameraWidth = std::min(74.0f * scale, width * 0.14f);
    rows.camera = { { rows.resize.position.x - gap - cameraWidth, y },
                    { cameraWidth, height } };

    const float toolsStart = wide ? 222.0f * scale : inset;
    const float toolsEnd =
        rows.camera.position.x - (wide ? 16.0f : 6.0f) * scale;
    const float toolsWidth = std::max(0.0f, toolsEnd - toolsStart);
    const float layerWidth = std::min(148.0f * scale, toolsWidth * 0.28f);
    const float layerButton = std::min(30.0f * scale, layerWidth * 0.24f);
    const float toolCount = overworld ? 7.0f : 6.0f;
    const float toolWidth = std::min(
        92.0f * scale,
        std::max(
            0.0f, (toolsWidth - layerWidth - gap * toolCount) / toolCount));
    for (std::size_t i = 0; i < rows.tools.size(); ++i) {
        rows.tools[i] = {
            { toolsStart + static_cast<float>(i) * (toolWidth + gap), y },
            { toolWidth, height }
        };
    }
    const float layerStart = toolsStart + toolCount * (toolWidth + gap);
    rows.layerDown = { { layerStart, y }, { layerButton, height } };
    rows.layerUp = { { layerStart + layerWidth - layerButton, y },
                     { layerButton, height } };

    const float campaignEnd = wide ? toolsStart - gap : right;
    // At intermediate widths the first column holds the title above its menu.
    const bool stackCampaigns = !wide && campaignEnd < 206.0f * scale;
    rows.campaigns = stackCampaigns
        ? UiRect { { inset, 30.0f * scale },
                   { std::min(96.0f * scale, campaignEnd - inset),
                     19.0f * scale } }
        : UiRect { { campaignEnd - 96.0f * scale, firstRowTop * scale },
                   { 96.0f * scale, height } };
    return rows;
}

// Adds the controls of one frame. Tab visits them in the order they are added.
struct ToolbarBuilder {
    UiContext& ui;
    const MakerLayout& layout;
    const MakerViewState& state;
    bool guideOnly;
    float scale = layout.scale;
    bool connecting = state.linkInspector.has_value();
    bool ordering = connecting &&
        state.linkInspector->kind == MakerLinkInspector::Kind::Selector;
    bool wiring = connecting && !ordering;
    bool showingPalette = !connecting && state.panel == MakerPanel::Palette;
    // The narrowest toolbar keeps most of its controls in a menu.
    bool narrow = toolbarOverflows(layout);
    Toolbar toolbar {};

    // One function for each group, in that order.
    void addToolbarRows(const ToolbarRows& rows);
    void addPaletteHeader();
    void addAreaTools();
    void addPanelTabs();
    void addBoardControls();
    void addFooterControls();
    // Then what a narrow toolbar has room for is placed anew.
    void arrangeNarrow();

    [[nodiscard]] bool canRotate() const;
    [[nodiscard]] bool compactHeader() const
    {
        return showingPalette &&
            layout.palette.size.x < compactPaletteWidth * scale;
    }
    // The footer's controls, which only the overworld has.
    [[nodiscard]] UiRect footerControl(float left, float width) const
    {
        if (!state.overworld) return {};
        return { layout.footer.position +
                     Vec2 { margin * scale, 4.0f * scale } +
                     Vec2 { left * scale, 0.0f },
                 { width * scale, 26.0f * scale } };
    }
};

bool ToolbarBuilder::canRotate() const
{
    if (state.panel == MakerPanel::LevelProperties) return false;
    if (state.panel != MakerPanel::TileProperties) return !state.erasing;
    const auto& inspected = state.tilePanel;
    return inspected.rotationQuarterTurns.has_value() ||
        (inspected.tile && inspected.variants.size() > 1 &&
         rotateTileType(*inspected.tile, 1) != *inspected.tile);
}

void ToolbarBuilder::addToolbarRows(const ToolbarRows& rows)
{
    const bool painting = !state.erasing && !connecting && !state.area.mode &&
        !isMakerPropertyPanel(state.panel) &&
        state.panel != MakerPanel::GroundPaint &&
        !isMakerDecorationPanel(state.panel);
    toolbar.add({ .command = MakerCommand::Paint,
                  .bounds = rows.tools[0],
                  .label = tr(MakerText::Paint),
                  .accented = painting });
    toolbar.add({ .command = MakerCommand::Erase,
                  .bounds = rows.tools[1],
                  .label = tr(MakerText::Erase),
                  .accented = state.erasing && !connecting });
    toolbar.add({ .command = MakerCommand::Connect,
                  .bounds = rows.tools[2],
                  .label = tr(MakerText::Connect),
                  .accented = wiring });
    if (wiring) {
        toolbar.add({ .command = MakerCommand::ToggleLinkLayer,
                      .bounds = rows.tools[3],
                      .label = state.linkLayerIsolated
                          ? tr(MakerText::ThisLayer)
                          : tr(MakerText::AllLayers),
                      .enabled = state.layerCount > 1,
                      .accented = state.linkLayerIsolated });
    } else {
        toolbar.add({ .command = MakerCommand::Rotate,
                      .bounds = rows.tools[3],
                      .label = tr(MakerText::Rotate),
                      .enabled = canRotate() });
    }
    toolbar.add({ .command = MakerCommand::Undo,
                  .bounds = rows.tools[4],
                  .label = tr(MakerText::Undo),
                  .enabled = state.canUndo });
    toolbar.add({ .command = MakerCommand::Redo,
                  .bounds = rows.tools[5],
                  .label = tr(MakerText::Redo),
                  .enabled = state.canRedo });
    toolbar.add({ .command = MakerCommand::ConnectSelectors,
                  .bounds = state.overworld ? rows.tools[6] : UiRect {},
                  .label = tr(MakerText::Order),
                  .enabled = state.overworld,
                  .accented = ordering });
    toolbar.add({ .command = MakerCommand::LayerDown,
                  .bounds = rows.layerDown,
                  .label = "-",
                  .enabled = state.layer > 0 });
    toolbar.add({ .command = MakerCommand::LayerUp,
                  .bounds = rows.layerUp,
                  .label = "+",
                  .enabled = state.layer + 1 < state.layerCount });
    toolbar.add({ .command = MakerCommand::Camera,
                  .bounds = rows.camera,
                  .label = tr(MakerText::Camera) });
    if (state.overworld) {
        toolbar.add({ .command = MakerCommand::ToggleFullOverworld,
                      .bounds = rows.resize,
                      .label = tr(MakerText::ShowFullOverworld),
                      .accented = state.showFullOverworld });
    } else {
        toolbar.add({ .command = MakerCommand::ResizeBoard,
                      .bounds = rows.resize,
                      .label = rows.resize.size.x >= 104.0f * scale
                          ? tr(MakerText::ResizeBoard)
                          : tr(MakerText::Resize) });
    }
    toolbar.add({ .command = MakerCommand::NewDraft,
                  .bounds = rows.newDraft,
                  .label = tr(MakerText::NewDraft) });
    toolbar.add({ .command = MakerCommand::Save,
                  .bounds = rows.save,
                  .label = tr(CommonText::Save) });
    toolbar.add({ .command = MakerCommand::Load,
                  .bounds = rows.load,
                  .label = tr(MakerText::Load),
                  .enabled = state.campaignName.empty() || !state.overworld });
    toolbar.add({ .command = MakerCommand::PlaySolution,
                  .bounds = rows.playSolution,
                  .label = tr(MakerText::PlaySolution),
                  .enabled = layout.solutionButton });
    toolbar.add({ .command = MakerCommand::TestPlay,
                  .bounds = rows.testPlay,
                  .label = tr(MakerText::TestPlay),
                  .accented = true });
    toolbar.add({ .command = MakerCommand::Options,
                  .bounds = rows.options,
                  .label = tr(ShellText::Options) });
    toolbar.add({ .command = MakerCommand::Back,
                  .bounds = rows.back,
                  .label = tr(CommonText::Back) });
    toolbar.add({ .command = MakerCommand::Help,
                  .bounds = rows.help,
                  .label = "?" });
}

void ToolbarBuilder::addPaletteHeader()
{
    const float modeWidth = std::min(
        (compactHeader() ? 74.0f : 88.0f) * scale,
        layout.palette.size.x * 0.46f);
    const UiRect modeSwitch {
        layout.palette.position +
            Vec2 { layout.palette.size.x - margin * scale - modeWidth,
                   9.0f * scale },
        { modeWidth, 28.0f * scale },
    };
    toolbar.add({ .command = MakerCommand::ToggleOverworldMode,
                  .bounds = modeSwitch,
                  .label = state.overworld ? tr(MakerText::Puzzle)
                                           : tr(MakerText::Overworld) });
    const bool canChangeScreen =
        state.overworld && state.hasMultipleOverworldScreens;
    toolbar.add({ .command = MakerCommand::PreviousOverworldScreen,
                  .bounds = footerControl(0.0f, 27.0f),
                  .label = "<",
                  .enabled = canChangeScreen });
    toolbar.add({ .command = MakerCommand::NextOverworldScreen,
                  .bounds = footerControl(31.0f, 27.0f),
                  .label = ">",
                  .enabled = canChangeScreen });

    UiRect areaSwitch;
    if (showingPalette) {
        const UiRect guide = tileGuideButton(layout);
        const float gap = (compactHeader() ? 4.0f : 6.0f) * scale;
        const float areaWidth = std::clamp(
            modeSwitch.position.x - guide.position.x - guide.size.x -
                2.0f * gap,
            0.0f,
            55.0f * scale);
        areaSwitch = { modeSwitch.position - Vec2 { areaWidth + gap, 0.0f },
                       { areaWidth, modeSwitch.size.y } };
    }
    toolbar.add({ .command = MakerCommand::SelectArea,
                  .bounds = areaSwitch,
                  .label = tr(MakerText::Area),
                  .enabled = !connecting,
                  .accented =
                      state.area.mode == MakerAreaViewState::Mode::Rectangle });
}

void ToolbarBuilder::addAreaTools()
{
    using Mode = MakerAreaViewState::Mode;
    const auto& area = state.area;
    const bool shown =
        showingPalette && !guideOnly && (area.mode || area.hasSelection);
    const bool showSelectionActions = area.hasSelection &&
        (!area.mode || area.mode == Mode::Rectangle);
    const auto button = [&](int row, int column, int columns) -> UiRect {
        if (!shown || (row == 1 && !showSelectionActions)) return {};
        const float y =
            listTop + static_cast<float>(row) * (areaRowHeight + areaRowGap);
        if (layout.palette.size.y < (y + areaRowHeight) * scale) return {};
        const float gap = 4.0f * scale;
        const float rowWidth = layout.palette.size.x - 20.0f * scale;
        const float width = (rowWidth - gap * static_cast<float>(columns - 1)) /
            static_cast<float>(columns);
        return { layout.palette.position +
                     Vec2 { 10.0f * scale +
                                (width + gap) * static_cast<float>(column),
                            y * scale },
                 { width, areaRowHeight * scale } };
    };
    toolbar.add({ .command = MakerCommand::FloodFill,
                  .bounds = button(0, 0, 2),
                  .label = tr(MakerText::FloodFill),
                  .accented = area.mode == Mode::FloodFill });
    toolbar.add({ .command = MakerCommand::PasteArea,
                  .bounds = button(0, 1, 2),
                  .label = tr(MakerText::Paste),
                  .enabled = area.hasClipboard,
                  .accented = area.mode == Mode::Paste });
    constexpr std::array<std::pair<MakerCommand, MakerText>, 4> actions { {
        { MakerCommand::FillSelection, MakerText::Fill },
        { MakerCommand::CopySelection, MakerText::Copy },
        { MakerCommand::CutSelection, MakerText::Cut },
        { MakerCommand::EraseSelection, MakerText::Erase },
    } };
    for (int column = 0; const auto& [command, label] : actions) {
        toolbar.add({ .command = command,
                      .bounds = button(1, column++, 4),
                      .label = tr(label),
                      .enabled = area.hasSelection });
    }
}

void ToolbarBuilder::addPanelTabs()
{
    struct Tab {
        MakerCommand command;
        MakerText label;
        MakerPanel panel;
    };
    constexpr std::array<Tab, 4> tabs { {
        { MakerCommand::ShowPalette, MakerText::Tiles, MakerPanel::Palette },
        { MakerCommand::ShowLayers, MakerText::Layers, MakerPanel::Layers },
        { MakerCommand::ShowLevelProperties,
          MakerText::Level,
          MakerPanel::LevelProperties },
        { MakerCommand::ShowProblems,
          MakerText::Problems,
          MakerPanel::Problems },
    } };
    // Reserve the same marker gutter in every tab, then divide the remaining
    // space by label width so all four labels fit at the same type size.
    constexpr float count = static_cast<float>(tabs.size());
    const float inset = sidebarTabInset * scale;
    const float height =
        std::min(layout.palette.size.y, sidebarTabHeight * scale);
    const float y = layout.palette.position.y +
        std::max(0.0f, layout.palette.size.y - height - inset);
    const float space =
        std::max(0.0f, layout.palette.size.x - (count + 1) * inset);
    const UiRect averageTab { {}, { space / count, height } };
    const float labelSpace =
        uiControls::buttonLabelBounds(averageTab, scale).size.x * count;
    const float padding = (space - labelSpace) / count;
    std::array<float, tabs.size()> textWidths;
    float totalText = 0.0f;
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        textWidths[i] = ui.measureText(tr(tabs[i].label), labelSize * scale).x;
        totalText += textWidths[i];
    }
    const float ratio = labelSpace / std::max(1.0f, totalText);
    float x = layout.palette.position.x + inset;
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        const float width = padding + textWidths[i] * ratio;
        const bool showing = tabs[i].panel == MakerPanel::Palette
            ? showingPalette
            : state.panel == tabs[i].panel;
        toolbar.add({ .command = tabs[i].command,
                      .bounds = { { x, y }, { width, height } },
                      .label = tr(tabs[i].label),
                      .accented = showing });
        x += width + inset;
    }
}

void ToolbarBuilder::addBoardControls()
{
    const float gap = toolbarControlGap * scale;
    const float inset = 10.0f * scale;
    const float space = std::max(0.0f, layout.board.size.x - 2.0f * inset);
    const float height =
        std::clamp(layout.board.size.y - 2.0f * inset, 0.0f, 28.0f * scale);
    const Vec2 start = layout.board.position + Vec2 { inset, inset };
    const float topDownWidth = std::min(92.0f * scale, space * 0.42f);
    const UiRect topDown { start, { topDownWidth, height } };
    const UiRect frameSelection {
        start + Vec2 { topDownWidth + gap, 0.0f },
        { std::clamp(space - topDownWidth - gap, 0.0f, 142.0f * scale),
          height },
    };
    const float cursorWidth = 104.0f * scale;
    const bool cursorFits =
        topDownWidth + frameSelection.size.x + 2.0f * gap + cursorWidth <=
        space;
    const UiRect cursor {
        frameSelection.position + Vec2 { frameSelection.size.x + gap, 0.0f },
        { cursorWidth, height },
    };
    const bool shown = state.showViewportControls;
    toolbar.add({ .command = MakerCommand::ToggleTopDown,
                  .bounds = shown ? topDown : UiRect {},
                  .label = tr(MakerText::TopDown),
                  .enabled = shown,
                  .accented = state.topDown });
    toolbar.add({ .command = MakerCommand::FrameSelection,
                  .bounds = shown ? frameSelection : UiRect {},
                  .label = state.canFrameSelection
                      ? tr(MakerText::FrameSelection)
                      : tr(MakerText::FrameBoard),
                  .enabled = shown });
    toolbar.add({ .command = MakerCommand::ToggleBoardCursor,
                  .bounds = shown && cursorFits ? cursor : UiRect {},
                  .label = tr(MakerText::BoardCursor),
                  .enabled = shown,
                  .accented = state.boardCursorFocused,
                  .inOverflow = narrow && shown && !cursorFits });
}

void ToolbarBuilder::addFooterControls()
{
    toolbar.add({ .command = MakerCommand::OverworldMap,
                  .bounds = footerControl(62.0f, 52.0f),
                  .label = tr(MakerText::Map),
                  .enabled = state.overworld });
    toolbar.add({ .command = MakerCommand::ToggleOverworldScreenBoundaries,
                  .bounds = narrow
                      ? UiRect {}
                      : footerControl(120.0f, screenBoundariesWidth),
                  .label = tr(MakerText::ShowScreenBoundaries),
                  .enabled = state.overworld,
                  .accented = state.showScreenBoundaries,
                  .inOverflow = state.overworld && narrow });
    toolbar.add({ .command = MakerCommand::TileUsage,
                  .bounds = narrow
                      ? UiRect {}
                      : footerControl(
                            126.0f + screenBoundariesWidth, tileUsageWidth),
                  .label = tr(MakerText::TileUsage),
                  .enabled = state.overworld,
                  .inOverflow = state.overworld && narrow });
}

void ToolbarBuilder::arrangeNarrow()
{
    const float height = controlHeight * scale;
    const float gap = toolbarControlGap * scale;
    const float inset = margin * scale;
    const float width = layout.toolbar.size.x;
    // Everything from the two rows goes into the menu, unless it is placed
    // below.
    for (auto& control : toolbar) {
        control.bounds = {};
        control.inOverflow =
            control.command == MakerCommand::ConnectSelectors ? state.overworld
            : control.command == MakerCommand::PlaySolution   ? layout.solutionButton
                                                              : true;
        if (control.command == MakerCommand::Help) break;
    }
    const auto place = [&](MakerCommand command, Vec2 at, float buttonWidth) {
        auto& control = toolbar[command];
        control.bounds = { at, { buttonWidth, height } };
        control.inOverflow = false;
    };

    // From the right edge, each where the toolbar is wide enough for it.
    struct FirstRowButton {
        MakerCommand command;
        float width;
        float toolbarWidth;
    };
    constexpr std::array<FirstRowButton, 6> firstRow { {
        { MakerCommand::Help, 34.0f, 410.0f },
        { MakerCommand::Back, 56.0f, 250.0f },
        { MakerCommand::Options, 68.0f, 140.0f },
        { MakerCommand::ToggleToolbarOverflow, 56.0f, 0.0f },
        { MakerCommand::TestPlay, 80.0f, 290.0f },
        { MakerCommand::Save, 50.0f, 420.0f },
    } };
    const float available = std::max(0.0f, width - 2.0f * inset);
    float x = width - inset;
    for (const auto& button : firstRow) {
        if (available < button.toolbarWidth * scale || x <= inset) continue;
        const float buttonWidth = std::min(button.width * scale, x - inset);
        x -= buttonWidth;
        place(button.command, { x, firstRowTop * scale }, buttonWidth);
        x -= gap;
    }

    // From the left edge, as many as fit.
    const float y = secondRowTop * scale;
    x = inset;
    const auto placeTool = [&](MakerCommand command, float logicalWidth) {
        const float buttonWidth = logicalWidth * scale;
        if (x + buttonWidth > width - inset) return;
        place(command, { x, y }, buttonWidth);
        x += buttonWidth + gap;
    };
    placeTool(MakerCommand::Paint, 55.0f);
    placeTool(MakerCommand::Erase, 55.0f);
    placeTool(MakerCommand::Connect, 72.0f);
    placeTool(MakerCommand::Undo, 54.0f);
    placeTool(MakerCommand::Redo, 54.0f);
    if (wiring)
        placeTool(MakerCommand::ToggleLinkLayer, 83.0f);
    else
        placeTool(MakerCommand::Rotate, 62.0f);
    if (state.overworld) placeTool(MakerCommand::ConnectSelectors, 63.0f);
    if (x + 116.0f * scale <= width - inset) {
        place(MakerCommand::LayerDown, { x, y }, 27.0f * scale);
        place(
            MakerCommand::LayerUp, { x + 89.0f * scale, y }, 27.0f * scale);
    }
}

} // namespace

const ToolbarControl& Toolbar::operator[](MakerCommand command) const
{
    const auto found =
        std::ranges::find(*this, command, &ToolbarControl::command);
    assert(found != end());
    return *found;
}

ToolbarControl& Toolbar::operator[](MakerCommand command)
{
    return const_cast<ToolbarControl&>(std::as_const(*this)[command]);
}

UiRect tileGuideButton(const MakerLayout& layout)
{
    // Keep the question mark beside the heading, even on the narrowest palette.
    const bool compact =
        layout.palette.size.x < compactPaletteWidth * layout.scale;
    const float side = compact ? 22.0f : 28.0f;
    return {
        layout.palette.position +
            Vec2 { compact ? 50.0f : 62.0f, 23.0f - side * 0.5f } *
                layout.scale,
        Vec2 { side, side } * layout.scale,
    };
}

Toolbar toolbarControls(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    bool guideOnly)
{
    ToolbarBuilder builder {
        .ui = ui, .layout = layout, .state = state, .guideOnly = guideOnly
    };
    const auto rows = toolbarRows(layout, state.overworld);
    builder.addToolbarRows(rows);
    builder.addPaletteHeader();
    builder.addAreaTools();
    builder.addPanelTabs();
    builder.addBoardControls();
    builder.addFooterControls();
    builder.toolbar.add({ .command = MakerCommand::ToggleToolbarOverflow,
                          .label = tr(MakerText::More),
                          .enabled = builder.narrow });
    builder.toolbar.add(
        { .command = MakerCommand::Campaigns,
          .bounds = builder.narrow ? UiRect {} : rows.campaigns,
          .label = tr(MakerText::Campaigns),
          .inOverflow = builder.narrow });
    if (builder.narrow) builder.arrangeNarrow();
    return builder.toolbar;
}

bool drawToolbarControl(
    UiContext& ui,
    const ToolbarControl& control,
    const UiInteraction& interaction,
    bool showFocus,
    float scale)
{
    if (control.bounds.size.x <= 0.0f || control.bounds.size.y <= 0.0f)
        return false;
    const auto id = commandId(control.command);
    const bool primary = control.command == MakerCommand::TestPlay ||
        control.command == MakerCommand::ReturnToMaker;
    const bool hovered = interaction.hovered == id;
    const auto face = uiControls::drawButtonSurface(ui, control.bounds, {
        .tone = primary ? uiControls::ButtonTone::Accent : uiControls::ButtonTone::Normal,
        .selected = control.accented && !primary,
        .focused = showFocus && interaction.focused == id,
        .hovered = hovered, .pressed = hovered && interaction.held == id,
        .enabled = control.enabled, .choice = !primary,
    }, scale);
    ui.pushClip(control.bounds);
    UiRect labelBounds = uiControls::buttonLabelBounds(control.bounds, scale);
    if (control.swatch && control.bounds.size.x >= 45.0f * scale) {
        const Vec2 swatchSize { 12.0f * scale, 12.0f * scale };
        const Vec2 swatchPosition = control.bounds.position +
            Vec2 { 7.0f * scale,
                   (control.bounds.size.y - swatchSize.y) * 0.5f };
        drawColorSwatch(
            ui, { swatchPosition, swatchSize }, *control.swatch, scale);
        labelBounds.position.x += 14.0f * scale;
        labelBounds.size.x -= 14.0f * scale;
    }
    const float innerWidth = labelBounds.size.x;
    if (innerWidth > 0.0f) {
        ui.centeredText(
            labelBounds,
            control.label,
            face.ink,
            fitLabel(ui, control.label, labelSize * scale, innerWidth));
    }
    ui.popClip();
    return control.enabled && interaction.activated == id;
}

MakerCommand drawToolbar(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const Toolbar& toolbar,
    const UiInteraction& interaction,
    bool showFocus,
    std::optional<UiRect> paletteClip)
{
    MakerCommand command = MakerCommand::None;
    for (const auto& control : toolbar) {
        // Floating board controls own only their individual rectangles. Keep
        // their paper edges inside those bounds so they don't shade the puzzle.
        const bool onBoard = ui.contains(layout.board, control.bounds.position);
        const bool onPalette = paletteClip && ui.contains(layout.palette, control.bounds.position);
        if (onBoard) ui.pushClip(control.bounds);
        else if (onPalette) ui.pushClip(*paletteClip);
        if (drawToolbarControl(
                ui, control, interaction, showFocus, layout.scale))
            command = control.command;
        if (onBoard || onPalette) ui.popClip();
    }
    const UiRect lower = toolbar[MakerCommand::LayerDown].bounds;
    const UiRect upper = toolbar[MakerCommand::LayerUp].bounds;
    if (lower.size.x > 0.0f && upper.size.x > 0.0f) {
        const float left = lower.position.x + lower.size.x;
        ui.centeredText(
            { { left, lower.position.y },
              { upper.position.x - left, lower.size.y } },
            trf(ui.frameArena(),
                MakerText::LayerNumber,
                { { "number", state.layer + 1 } }),
            state.layerLocked ? accentInk : ink,
            15.0f * layout.scale);
    }
    return command;
}

void drawTitle(
    UiContext& ui,
    const MakerLayout& layout,
    float right,
    std::string_view title,
    Vec4 color,
    bool stacked)
{
    const float scale = layout.scale;
    ui.pushClip(
        { {},
          { std::max(0.0f, right - margin * scale), layout.toolbar.size.y } });
    Vec2 position = Vec2 { margin + 4.0f, stacked ? 1.0f : 17.0f } * scale;
    if (!stacked && right >= 168.0f * scale) {
        // The isometric tile on the nameplate echoes the board's projection.
        ui.svgIcon({ position + Vec2 { -1, 7 } * scale, Vec2 { 20, 16 } * scale },
            "maker-tiles", uiTheme::brass);
        position.x += 28.0f * scale;
    }
    drawFittedHeading(
        ui,
        position,
        title,
        color,
        24.0f * scale,
        right - margin * scale - position.x);
    ui.popClip();
}

} // namespace makerView

using namespace makerView;

bool MakerView::closeToolbarOverflow()
{
    return std::exchange(toolbarOverflowOpen_, false);
}

MakerViewAction MakerView::drawToolbarOverflow(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const MakerViewInput& input)
{
    const auto toolbar = toolbarControls(ui, layout, state);
    std::array<ToolbarControl, Toolbar::capacity> entries;
    std::size_t count = 0;
    for (const auto& control : toolbar) {
        if (control.inOverflow) entries[count++] = control;
    }
    const auto rows = std::span(entries).first(count);
    const float scale = layout.scale;
    const float inset = 8.0f * scale;
    const float pitch = 36.0f * scale;
    const UiRect anchor = toolbar[MakerCommand::ToggleToolbarOverflow].bounds;
    const float viewportWidth = layout.toolbar.size.x;
    const float viewportHeight =
        layout.footer.position.y + layout.footer.size.y;
    const float panelTop = anchor.position.y + anchor.size.y + 4.0f * scale;
    const float panelWidth =
        std::min(220.0f * scale, std::max(0.0f, viewportWidth - 2.0f * inset));
    const float panelHeight = std::min(
        pitch * static_cast<float>(count) + 2.0f * inset,
        std::max(0.0f, viewportHeight - panelTop - inset));
    if (panelWidth <= 3.0f * inset || panelHeight <= 2.0f * inset ||
        rows.empty()) {
        closeToolbarOverflow();
        return {};
    }
    const UiRect panel {
        { std::clamp(
              anchor.position.x + anchor.size.x - panelWidth,
              inset,
              viewportWidth - panelWidth - inset),
          panelTop },
        { panelWidth, panelHeight },
    };
    if (const auto press = ui.mousePressPosition();
        press && !ui.contains(panel, *press)) {
        const std::array backdrop { UiControlRegion {
            1, { {}, { viewportWidth, viewportHeight } }, false, false } };
        (void)ui.resolveControls("Maker toolbar overflow", backdrop, 0);
        closeToolbarOverflow();
        ui.cancelPointerInteraction();
        return {};
    }

    const UiContext::Popup popup(ui, UiPopup::MakerOverflow);
    ui.panel(panel, UiPanelPattern::Diamonds);
    const UiRect list { panel.position + Vec2 { inset, inset },
                        { panelWidth - 3.0f * inset,
                          panelHeight - 2.0f * inset } };
    toolbarOverflowScroll_.setExtents(
        list.size.y / scale, pitch / scale * static_cast<float>(count));
    toolbarOverflowScroll_.scrollWheel(
        ui, panel, input.wheelY, input.wheelPosition);
    toolbarOverflowScroll_.drawScrollbar(
        ui,
        "maker.toolbar.scroll",
        {
            list.position + Vec2 { list.size.x + 3.0f * scale, 0.0f },
            { 5.0f * scale, list.size.y },
        });


    UiNavigation navigation = input.navigation;
    if (movesFocus(ui, navigation)) {
        std::array<UiControlId, Toolbar::capacity> enabled;
        std::size_t enabledCount = 0;
        for (const auto& row : rows) {
            if (row.enabled) enabled[enabledCount++] = commandId(row.command);
        }
        const auto order = std::span(enabled).first(enabledCount);
        if (!order.empty()) {
            // The first press only brings the focus into the menu.
            toolbarOverflowFocus_ =
                !contains(order, toolbarOverflowFocus_)
                ? order.front()
                : steppedFocus(order, toolbarOverflowFocus_, navigation.next);
            const auto row = std::ranges::find(
                rows, toolbarOverflowFocus_, [](const ToolbarControl& control) {
                    return commandId(control.command);
                });
            const float top =
                static_cast<float>(row - rows.begin()) * pitch / scale;
            toolbarOverflowScroll_.reveal(top, top + pitch / scale);
        }
        navigation.previous = navigation.next = false;
    }

    std::array<UiControlRegion, Toolbar::capacity> regions;
    const float offset = toolbarOverflowScroll_.offset() * scale;
    ui.pushClip(list);
    for (std::size_t i = 0; i < count; ++i) {
        auto& row = rows[i];
        row.bounds = { list.position +
                           Vec2 { 0.0f,
                                  static_cast<float>(i) * pitch - offset },
                       { list.size.x, pitch - 4.0f * scale } };
        if (row.command == MakerCommand::LayerDown)
            row.label = tr(MakerText::PreviousLayer);
        if (row.command == MakerCommand::LayerUp)
            row.label = tr(MakerText::NextLayer);
        if (row.command == MakerCommand::Help) row.label = tr(MakerText::Help);
        regions[i] = { commandId(row.command),
                       ui.visibleRect(row.bounds),
                       row.enabled };
    }
    const auto interaction = ui.resolveControls(
        "Maker toolbar overflow",
        std::span(regions).first(count),
        toolbarOverflowFocus_,
        navigation);
    toolbarOverflowFocus_ = interaction.focused;
    MakerCommand command = MakerCommand::None;
    for (const auto& row : rows) {
        if (ui.visibleRect(row.bounds).size.y > 0.0f &&
            drawToolbarControl(ui, row, interaction, true, scale)) {
            command = row.command;
        }
    }
    ui.popClip();
    if (command != MakerCommand::None) {
        closeToolbarOverflow();
        ui.cancelPointerInteraction();
    }
    return { .command = command };
}

} // namespace sokoban
