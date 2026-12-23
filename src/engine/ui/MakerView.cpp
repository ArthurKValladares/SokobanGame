#include "engine/ui/MakerView.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/text/MakerText.hpp"

#include "engine/ArenaText.hpp"
#include "engine/ArenaVector.hpp"
#include "engine/CampaignLibrary.hpp"
#include "engine/EditorTilePalette.hpp"
#include "engine/text/ShellText.hpp"
#include "engine/ui/LecternDialog.hpp"
#include "engine/ui/MakerControls.hpp"
#include "engine/ui/MakerHelp.hpp"
#include "engine/ui/MakerPaletteVariants.hpp"
#include "engine/ui/MakerTileGuide.hpp"
#include "engine/ui/MakerUnderwaterPalette.hpp"
#include "engine/ui/UiColorValues.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiPropertyInspector.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace sokoban {
namespace {

constexpr float margin = 12.0f;
constexpr float compactToolbarHeight = 96.0f;
constexpr float wideToolbarHeight = 62.0f;
constexpr float wideToolbarWidth = 1370.0f;
constexpr float toolbarOverflowWidth = 640.0f;
constexpr float footerHeight = 34.0f;
constexpr float screenBoundariesWidth = 160.0f;
constexpr float tileHeight = 32.0f;
constexpr float groupHeight = 28.0f;
constexpr float expandedGroupGap = 6.0f;
constexpr float collapsedGroupGap = 2.0f;
constexpr float paletteSlideSeconds = 0.17f;
constexpr float searchTop = 48.0f;
constexpr float searchHeight = 32.0f;
constexpr float listTop = searchTop + searchHeight + 8.0f;
constexpr float guideHeight = 157.0f;
constexpr float compactGuideHeight = 108.0f;
constexpr float paletteHeaderHeight = 42.0f;
constexpr float compactPaletteWidth = 236.0f;
constexpr float areaRowHeight = 28.0f;
constexpr float areaRowGap = 6.0f;
constexpr float sidebarTabHeight = 27.0f;
constexpr float sidebarTabInset = 6.0f;
constexpr float toolbarLabelSize = 24.0f * 0.72f;

using uiTheme::ink;
using uiTheme::mutedInk;
constexpr Vec4 background = uiTheme::paperShade;
constexpr Vec4 chrome = uiTheme::paper;
constexpr Vec4 tileGroupPaper { 0.760f, 0.833f, 0.800f, 1.0f };
constexpr Vec4 divider = uiTheme::rule;
constexpr Vec4 accentInk = uiTheme::accent;
constexpr Vec4 errorInk = uiTheme::danger;
constexpr Vec4 removedTileInk { 0.94f, 0.07f, 0.09f, 1.0f };
constexpr Vec4 addedTileInk { 0.05f, 0.33f, 0.98f, 1.0f };

constexpr UiControlId draftCancelId = 1;
constexpr UiControlId draftSubmitId = 2;
constexpr UiControlId widthDecreaseId = 3;
constexpr UiControlId widthIncreaseId = 4;
constexpr UiControlId heightDecreaseId = 5;
constexpr UiControlId heightIncreaseId = 6;
constexpr UiControlId campaignNameId = 8;
// Three each, in the order of BoardResizeSide.
constexpr UiControlId firstColumnSideId = 9;
constexpr UiControlId firstRowSideId = 12;

constexpr std::array basics {
    TileType::Ground,
    TileType::Wall,
    TileType::CliffWall,
    TileType::HedgeWall,
    TileType::SandstoneWall,
    TileType::BasaltWall,
    TileType::MossyRuinWall,
    TileType::LogPalisadeWall,
    TileType::AdobeWall,
    TileType::StackedSlateWall,
    TileType::IceBlockWall,
    TileType::PackedSnowWall,
    TileType::Rock,
    TileType::End,
};
constexpr std::array terrain {
    TileType::Ladder,         TileType::Water,      TileType::StreamUp,
    TileType::LilyPad,        TileType::FenceNorth, TileType::CrumblingFloor,
};
constexpr auto characters = [] {
    std::array<TileType, characterRoster.size() - 1> tiles {};
    auto next = tiles.begin();
    for (const auto& character : characterRoster) {
        if (character.type != CharacterType::Lorekeeper) *next++ = character.startTile;
    }
    return tiles;
}();
constexpr std::array overworldCharacters { characterDefinition(CharacterType::Lorekeeper).startTile };
// The wardrobe family row exposes all roster wardrobes through its variant picker.
constexpr std::array furnishings { TileType::LecternNorth, TileType::WardrobeRogue };
constexpr std::array objects {
    TileType::RoundRock,
    TileType::Gem,
    TileType::Crystal,
    TileType::SkippingCrystal,
    TileType::Ice,
    TileType::PlainMirrorNorthWest,
    TileType::MagicMirrorNorthWest,
    TileType::RobotNorth,
    TileType::Enemy,
};
constexpr std::array mechanisms {
    TileType::PressurePlate,
    TileType::GemReceiver,
    TileType::Gate,
    TileType::EnemyGate,
    TileType::LockPlate,
    TileType::ButtonNorth,
    TileType::LeverNorth,
    TileType::ConveyorUp,
    TileType::RotatorClockwise,
    TileType::RotatorCounterClockwise,
    TileType::PistonNorth,
    TileType::Elevator,
    TileType::PortalNorth,
    TileType::TurretNorth,
    TileType::BeamEmitterGreenNorth,
    TileType::BeamEmitterOrangeNorth,
    TileType::BeamEmitterPinkNorth,
    TileType::BeamEmitterBlueNorth,
    TileType::BeamEmitterYellowNorth,
    TileType::BeamEmitterRedNorth,
};
constexpr std::array rail {
    TileType::RailStraightNorthSouth, TileType::RailCornerNorthEast,
    TileType::RailStopNorthSouth,     TileType::Minecart,
    TileType::MinecartGate,
};
constexpr auto powerups = [] {
    std::array<TileType, powerupDefinitions.size()> tiles {};
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        tiles[i] = powerupDefinitions[i].tile;
    }
    return tiles;
}();

struct TileGroup {
    Text label;
    std::span<const TileType> tiles;
};

constexpr std::array groups {
    TileGroup { MakerText::Basics, basics },
    TileGroup { MakerText::Terrain, terrain },
    TileGroup { MakerText::Characters, characters },
    TileGroup { MakerText::Overworld, furnishings },
    TileGroup { MakerText::Objects, objects },
    TileGroup { MakerText::Mechanisms, mechanisms },
    TileGroup { MakerText::Rails, rail },
    TileGroup { MakerText::Powerups, powerups },
    TileGroup { MakerText::Decorations, {} },
    TileGroup { MakerText::Underwater, {} },
};
constexpr std::size_t charactersSection = 2;
constexpr std::size_t terrainSection = 1;
constexpr std::size_t overworldSection = 3;
constexpr std::size_t objectsSection = 4;
constexpr std::size_t decorationsSection = 8;
constexpr std::size_t underwaterSection = 9;

struct PaletteTool {
    std::size_t section;
    MakerCommand command;
    Text label;
    std::string_view aliases;
    Text description;
};

constexpr std::array paletteTools {
    PaletteTool { terrainSection,
                  MakerCommand::ShowGroundPaint,
                  MakerText::GroundPaint,
                  "textures splat map blend mask assignments",
                  MakerText::EditSplatMapsPaintTexturesAnd },
    PaletteTool { decorationsSection,
                  MakerCommand::ShowMeshDecorations,
                  MakerText::MeshDecorations,
                  "lights point light models props transform gizmo shadows",
                  MakerText::PlaceAMeshOrEditIts },
    PaletteTool { decorationsSection,
                  MakerCommand::EditTileDecorations,
                  MakerText::EditPlacedDecorations,
                  "tile foliage grass pebbles moss leaves fence posts slats "
                  "move rotate scale duplicate light",
                  MakerText::SelectAPlacedPieceToMove },
    PaletteTool { terrainSection,
                  MakerCommand::RandomizeRocks,
                  MakerText::RandomizeGround,
                  "bulk rocks variations rotation",
                  MakerText::VaryGroundOnAllLayersOf },
    PaletteTool { terrainSection,
                  MakerCommand::RandomizeWalls,
                  MakerText::RandomizeWalls,
                  "bulk stone cliff variations rotation",
                  MakerText::VaryWallsOnAllLayersOf },
    PaletteTool { decorationsSection,
                  MakerCommand::RandomizeFences,
                  MakerText::RandomizeFences,
                  "bulk posts slats variations",
                  MakerText::VaryPostsAndSlatsOnAll },
};

constexpr std::size_t paletteTileCount = basics.size() + terrain.size() +
    characters.size() + objects.size() + mechanisms.size() + rail.size() + powerups.size() +
    furnishings.size() + 1 + TileDecorations::styles.size() + paletteTools.size();
constexpr UiControlId firstTileId = 100;
constexpr UiControlId firstPaletteSectionId = firstTileId - groups.size();
constexpr UiControlId tileGuideId = firstPaletteSectionId - 1;
static_assert(tileGuideId > static_cast<UiControlId>(MakerCommand::ToggleDebugView));
constexpr std::size_t paletteRowCapacity = paletteTileCount + groups.size();
constexpr UiControlId selectorTileId = firstTileId + tileTypeCount;
constexpr UiControlId firstDecorationId = selectorTileId + 1;
constexpr UiControlId firstPaletteToolId = firstDecorationId + TileDecorations::styles.size();
constexpr UiControlId firstDecorationControlId = 200;
constexpr UiControlId firstLinkGroupId = 100;
constexpr UiControlId firstVariationDotId = 10000;

UiControlId commandId(MakerCommand command)
{
    return static_cast<UiControlId>(command);
}

UiControlId tileId(TileType tile)
{
    return firstTileId + static_cast<UiControlId>(tile);
}

bool selectedTile(TileType tile, TileType brush)
{
    return makerPaletteVariants::tileFamily(tile) ==
        makerPaletteVariants::tileFamily(brush);
}

struct ToolbarControl {
    MakerCommand command;
    UiRect bounds;
    std::string_view label;
    bool enabled = true;
    bool accented = false;
    std::optional<Vec3> swatch;
    bool inOverflow = false;
};

constexpr std::size_t toolbarControlCount = 39;
constexpr std::size_t linkActionCapacity = 6;

void drawColorSwatch(UiContext& ui, UiRect bounds, Vec3 color, float scale)
{
    const Vec2 inset { scale, scale };
    const Vec3 linear = ui::color::displayLinear(color);
    ui.paperRect(bounds, ink, UiPaper::Swatch, scale);
    ui.rect(
        { bounds.position + inset, bounds.size - inset * 2.0f },
        { linear.x, linear.y, linear.z, 1.0f });
}

float fitLabel(
    UiContext& ui,
    std::string_view label,
    float textSize,
    float availableWidth,
    TextLayoutPurpose purpose = TextLayoutPurpose::Display)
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
            fitLabel(ui, control.label, toolbarLabelSize * scale, innerWidth));
    }
    ui.popClip();
    return control.enabled && interaction.activated == id;
}

UiRect tileGuideButton(const MakerLayout& layout)
{
    // Keep the question mark beside the heading, even on the narrowest palette.
    const bool compact = layout.palette.size.x < compactPaletteWidth * layout.scale;
    const float side = compact ? 22.0f : 28.0f;
    return {
        layout.palette.position + Vec2 { compact ? 50.0f : 62.0f, 23.0f - side * 0.5f } * layout.scale,
        Vec2 { side, side } * layout.scale,
    };
}

// Keep the linear phase so a second click can reverse the same eased path.
float advancePaletteSlide(float& progress, bool forward, float dt)
{
    const float step = dt == 0.0f ? 1.0f : dt / paletteSlideSeconds;
    progress = std::clamp(progress + (forward ? step : -step), 0.0f, 1.0f);
    return progress * progress * (3.0f - 2.0f * progress);
}

std::array<ToolbarControl, toolbarControlCount> toolbarControls(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    bool guideOnly = false)
{
    const float scale = layout.scale;
    const float height = 34.0f * scale;
    const float gap = 6.0f * scale;
    const float inset = margin * scale;
    const float width = layout.toolbar.size.x;
    const bool wide = width >= wideToolbarWidth * scale;
    const bool narrow = width < toolbarOverflowWidth * scale;
    const UiRect help { { width - inset - height, 14.0f * scale },
                        { height, height } };
    // Share the file controls' existing footprint with Options so changing
    // the editor scale never pushes it into the overflow menu.
    const float backWidth = 58.0f * scale;
    const UiRect back { { help.position.x - gap - backWidth, help.position.y },
                        { backWidth, height } };
    const float optionsWidth = 72.0f * scale;
    const UiRect options { { back.position.x - gap - optionsWidth, back.position.y },
                           { optionsWidth, height } };
    const float testWidth = 84.0f * scale;
    const UiRect test { { options.position.x - gap - testWidth, options.position.y },
                        { testWidth, height } };
    const float fileWidth = 64.0f * scale;
    const UiRect load { { test.position.x - gap - fileWidth, back.position.y },
                        { fileWidth, height } };
    const UiRect save { { load.position.x - gap - fileWidth, back.position.y },
                        { fileWidth, height } };
    const float newWidth = 100.0f * scale;
    const UiRect newDraft { { save.position.x - gap - newWidth,
                              back.position.y },
                            { newWidth, height } };
    const float resizeWidth =
        std::min((state.overworld ? 196.0f : 126.0f) * scale, width * 0.26f);
    const float resizeEnd = wide ? newDraft.position.x - gap : width - inset;
    const UiRect resize { { resizeEnd - resizeWidth,
                            (wide ? 14.0f : 53.0f) * scale },
                          { resizeWidth, height } };
    const float cameraWidth = std::min(74.0f * scale, width * 0.14f);
    const UiRect camera { { resize.position.x - gap - cameraWidth,
                            resize.position.y },
                          { cameraWidth, height } };
    const float toolsStart = wide ? 222.0f * scale : inset;
    const float campaignEnd = (wide ? toolsStart : newDraft.position.x) - gap;
    // At intermediate widths the first column holds the title above its menu.
    const bool stackCampaigns = !wide && campaignEnd < 206.0f * scale;
    const UiRect campaignButton = stackCampaigns
        ? UiRect { { inset, 30.0f * scale },
                   { std::min(96.0f * scale, campaignEnd - inset),
                     19.0f * scale } }
        : UiRect { { campaignEnd - 96.0f * scale, help.position.y },
                   { 96.0f * scale, height } };
    const float toolsEnd = camera.position.x - (wide ? 16.0f : 6.0f) * scale;
    const float toolsWidth = std::max(0.0f, toolsEnd - toolsStart);
    const float y = (wide ? 14.0f : 53.0f) * scale;
    const float layerWidth = std::min(148.0f * scale, toolsWidth * 0.28f);
    const float layerButton = std::min(30.0f * scale, layerWidth * 0.24f);
    const float toolCount = state.overworld ? 7.0f : 6.0f;
    const float buttonWidth = std::min(
        92.0f * scale,
        std::max(
            0.0f, (toolsWidth - layerWidth - gap * toolCount) / toolCount));
    const auto tool = [&](int index) -> UiRect {
        return { { toolsStart + static_cast<float>(index) * (buttonWidth + gap),
                   y },
                 { buttonWidth, height } };
    };
    const float layerStart = toolsStart + toolCount * (buttonWidth + gap);
    const bool connecting = state.linkInspector.has_value();
    const bool ordering = connecting &&
        state.linkInspector->kind == MakerLinkInspector::Kind::Selector;
    const bool showingPalette = !connecting && state.panel == MakerPanel::Palette;
    const auto& inspected = state.tilePanel;
    const bool canRotate = state.panel == MakerPanel::TileProperties
        ? inspected.rotationQuarterTurns.has_value() ||
            (inspected.tile && inspected.variants.size() > 1 && rotateTileType(*inspected.tile, 1) != *inspected.tile)
        : state.panel != MakerPanel::LevelProperties && !state.erasing;
    const bool compactHeader = showingPalette && layout.palette.size.x < compactPaletteWidth * scale;
    const float modeWidth =
        std::min((compactHeader ? 74.0f : 88.0f) * scale, layout.palette.size.x * 0.46f);
    const UiRect modeSwitch {
        layout.palette.position +
            Vec2 { layout.palette.size.x - inset - modeWidth, 9.0f * scale },
        { modeWidth, 28.0f * scale },
    };
    using AreaMode = MakerAreaViewState::Mode;
    const bool showAreaTools =
        showingPalette && !guideOnly && (state.area.mode || state.area.hasSelection);
    const bool showSelectionActions = state.area.hasSelection &&
        (!state.area.mode || state.area.mode == AreaMode::Rectangle);
    const UiRect guide = tileGuideButton(layout);
    const float headerGap = (compactHeader ? 4.0f : 6.0f) * scale;
    const float areaSwitchWidth = std::clamp(
        modeSwitch.position.x - guide.position.x - guide.size.x - 2.0f * headerGap, 0.0f, 55.0f * scale);
    const UiRect areaSwitch = showingPalette ? UiRect {
        modeSwitch.position - Vec2 { areaSwitchWidth + headerGap, 0.0f }, { areaSwitchWidth, modeSwitch.size.y },
    } : UiRect {};
    const auto areaButton = [&](int row, int column, int count) -> UiRect {
        if (!showAreaTools || (row == 1 && !showSelectionActions)) return {};
        const float buttonY =
            listTop + static_cast<float>(row) * (areaRowHeight + areaRowGap);
        if (layout.palette.size.y < (buttonY + areaRowHeight) * scale)
            return {};
        const float buttonGap = 4.0f * scale;
        const float areaWidth = layout.palette.size.x - 20.0f * scale;
        const float actionWidth =
            (areaWidth - buttonGap * static_cast<float>(count - 1)) /
            static_cast<float>(count);
        return { layout.palette.position +
                     Vec2 { 10.0f * scale +
                                (actionWidth + buttonGap) *
                                    static_cast<float>(column),
                            buttonY * scale },
                 { actionWidth, areaRowHeight * scale } };
    };
    const Vec2 screenNavStart =
        layout.footer.position + Vec2 { margin, 4.0f } * scale;
    const Vec2 screenNavSize { 27.0f * scale, 26.0f * scale };
    const UiRect previousScreen =
        state.overworld ? UiRect { screenNavStart, screenNavSize } : UiRect {};
    const UiRect nextScreen = state.overworld
        ? UiRect { screenNavStart + Vec2 { 31.0f * scale, 0.0f },
                   screenNavSize }
        : UiRect {};
    const UiRect overworldMap = state.overworld
        ? UiRect { screenNavStart + Vec2 { 62.0f * scale, 0.0f },
                   { 52.0f * scale, screenNavSize.y } }
        : UiRect {};
    const float viewInset = 10.0f * scale;
    const float viewWidth =
        std::max(0.0f, layout.board.size.x - 2.0f * viewInset);
    const float viewHeight =
        std::clamp(layout.board.size.y - 2.0f * viewInset, 0.0f, 28.0f * scale);
    const Vec2 viewStart =
        layout.board.position + Vec2 { viewInset, viewInset };
    const float topDownWidth = std::min(92.0f * scale, viewWidth * 0.42f);
    const UiRect topDown { viewStart, { topDownWidth, viewHeight } };
    const UiRect frameSelection {
        viewStart + Vec2 { topDownWidth + gap, 0.0f },
        { std::clamp(viewWidth - topDownWidth - gap, 0.0f, 142.0f * scale),
          viewHeight },
    };
    const float cursorWidth = 104.0f * scale;
    const bool cursorFits =
        topDownWidth + frameSelection.size.x + 2.0f * gap + cursorWidth <=
        viewWidth;
    const UiRect cursor {
        frameSelection.position + Vec2 { frameSelection.size.x + gap, 0.0f },
        { cursorWidth, viewHeight },
    };
    // Reserve the same marker gutter in every tab, then divide the remaining
    // space by label width so all four labels fit at the same type size.
    const std::array<std::string_view, 4> tabs { tr(MakerText::Tiles),
                                                 tr(MakerText::Layers),
                                                 tr(MakerText::Level),
                                                 tr(MakerText::Problems) };
    constexpr float tabCount = static_cast<float>(tabs.size());
    const float tabInset = sidebarTabInset * scale;
    const float tabHeight = std::min(layout.palette.size.y, sidebarTabHeight * scale);
    const float tabY = layout.palette.position.y +
        std::max(0.0f, layout.palette.size.y - tabHeight - tabInset);
    const float tabSpace = std::max(0.0f, layout.palette.size.x - (tabCount + 1) * tabInset);
    const UiRect averageTab { {}, { tabSpace / tabCount, tabHeight } };
    const float labelSpace = uiControls::buttonLabelBounds(averageTab, scale).size.x * tabCount;
    const float padding = (tabSpace - labelSpace) / tabCount;
    std::array<float, tabs.size()> textWidths;
    float totalText = 0;
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        textWidths[i] = ui.measureText(tabs[i], toolbarLabelSize * scale).x;
        totalText += textWidths[i];
    }
    std::array<UiRect, tabs.size()> panelTabs;
    float tabX = layout.palette.position.x + tabInset;
    const float ratio = labelSpace / std::max(1.0f, totalText);
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        const float tabWidth = padding + textWidths[i] * ratio;
        panelTabs[i] = { { tabX, tabY }, { tabWidth, tabHeight } };
        tabX += tabWidth + tabInset;
    }
    std::array<ToolbarControl, toolbarControlCount> controls { {
        { MakerCommand::Paint,
          tool(0),
          tr(MakerText::Paint),
          true,
          !state.erasing && !connecting && !state.area.mode &&
              !isMakerPropertyPanel(state.panel) &&
              state.panel != MakerPanel::GroundPaint &&
              !isMakerDecorationPanel(state.panel) },
        { MakerCommand::Erase,
          tool(1),
          tr(MakerText::Erase),
          true,
          state.erasing && !connecting },
        { MakerCommand::Connect,
          tool(2),
          tr(MakerText::Connect),
          true,
          connecting && !ordering },
        connecting && !ordering
            ? ToolbarControl { MakerCommand::ToggleLinkLayer,
                               tool(3),
                               state.linkLayerIsolated
                                   ? tr(MakerText::ThisLayer)
                                   : tr(MakerText::AllLayers),
                               state.layerCount > 1,
                               state.linkLayerIsolated }
            : ToolbarControl { MakerCommand::Rotate, tool(3), tr(MakerText::Rotate), canRotate },
        { MakerCommand::Undo, tool(4), tr(MakerText::Undo), state.canUndo },
        { MakerCommand::Redo, tool(5), tr(MakerText::Redo), state.canRedo },
        { MakerCommand::ConnectSelectors,
          state.overworld ? tool(6) : UiRect {},
          tr(MakerText::Order),
          state.overworld,
          ordering },
        { MakerCommand::LayerDown,
          { { layerStart, y }, { layerButton, height } },
          "-",
          state.layer > 0 },
        { MakerCommand::LayerUp,
          { { layerStart + layerWidth - layerButton, y },
            { layerButton, height } },
          "+",
          state.layer + 1 < state.layerCount },
        { MakerCommand::Camera, camera, tr(MakerText::Camera) },
        state.overworld ? ToolbarControl { MakerCommand::ToggleFullOverworld,
                                           resize,
                                           tr(MakerText::ShowFullOverworld),
                                           true,
                                           state.showFullOverworld }
                        : ToolbarControl { MakerCommand::ResizeBoard,
                                           resize,
                                           resizeWidth >= 104.0f * scale
                                               ? tr(MakerText::ResizeBoard)
                                               : tr(MakerText::Resize) },
        { MakerCommand::NewDraft, newDraft, tr(MakerText::NewDraft) },
        { MakerCommand::Save, save, tr(CommonText::Save) },
        { MakerCommand::Load,
          load,
          tr(MakerText::Load),
          state.campaignName.empty() || !state.overworld },
        { MakerCommand::TestPlay, test, tr(MakerText::TestPlay), true, true },
        { MakerCommand::Options, options, tr(ShellText::Options) },
        { MakerCommand::Back, back, tr(CommonText::Back) },
        { MakerCommand::Help, help, "?" },
        { MakerCommand::ToggleOverworldMode,
          modeSwitch,
          state.overworld ? tr(MakerText::Puzzle) : tr(MakerText::Overworld) },
        { MakerCommand::PreviousOverworldScreen,
          previousScreen,
          "<",
          state.overworld && state.hasMultipleOverworldScreens },
        { MakerCommand::NextOverworldScreen,
          nextScreen,
          ">",
          state.overworld && state.hasMultipleOverworldScreens },
        { MakerCommand::SelectArea,
          areaSwitch,
          tr(MakerText::Area),
          !connecting,
          state.area.mode == AreaMode::Rectangle },
        { MakerCommand::FloodFill,
          areaButton(0, 0, 2),
          tr(MakerText::FloodFill),
          true,
          state.area.mode == AreaMode::FloodFill },
        { MakerCommand::PasteArea,
          areaButton(0, 1, 2),
          tr(MakerText::Paste),
          state.area.hasClipboard,
          state.area.mode == AreaMode::Paste },
        { MakerCommand::FillSelection,
          areaButton(1, 0, 4),
          tr(MakerText::Fill),
          state.area.hasSelection },
        { MakerCommand::CopySelection,
          areaButton(1, 1, 4),
          tr(MakerText::Copy),
          state.area.hasSelection },
        { MakerCommand::CutSelection,
          areaButton(1, 2, 4),
          tr(MakerText::Cut),
          state.area.hasSelection },
        { MakerCommand::EraseSelection,
          areaButton(1, 3, 4),
          tr(MakerText::Erase),
          state.area.hasSelection },
        { MakerCommand::ShowPalette,
          panelTabs[0],
          tabs[0],
          true,
          showingPalette },
        { MakerCommand::ShowLayers,
          panelTabs[1],
          tabs[1],
          true,
          state.panel == MakerPanel::Layers },
        { MakerCommand::ShowLevelProperties,
          panelTabs[2],
          tabs[2],
          true,
          state.panel == MakerPanel::LevelProperties },
        { MakerCommand::ShowProblems,
          panelTabs[3],
          tabs[3],
          true,
          state.panel == MakerPanel::Problems },
        { MakerCommand::ToggleTopDown,
          state.showViewportControls ? topDown : UiRect {},
          tr(MakerText::TopDown),
          state.showViewportControls,
          state.topDown },
        { MakerCommand::FrameSelection,
          state.showViewportControls ? frameSelection : UiRect {},
          state.canFrameSelection ? tr(MakerText::FrameSelection)
                                  : tr(MakerText::FrameBoard),
          state.showViewportControls },
        { MakerCommand::ToggleBoardCursor,
          state.showViewportControls && cursorFits ? cursor : UiRect {},
          tr(MakerText::BoardCursor),
          state.showViewportControls,
          state.boardCursorFocused,
          std::nullopt,
          narrow && state.showViewportControls && !cursorFits },
        { MakerCommand::OverworldMap,
          overworldMap,
          tr(MakerText::Map),
          state.overworld },
        { MakerCommand::ToggleOverworldScreenBoundaries,
          state.overworld && !narrow
              ? UiRect { screenNavStart + Vec2 { 120.0f * scale, 0.0f },
                         { screenBoundariesWidth * scale, screenNavSize.y } }
              : UiRect {},
          tr(MakerText::ShowScreenBoundaries),
          state.overworld,
          state.showScreenBoundaries,
          std::nullopt,
          state.overworld && narrow },
        { MakerCommand::ToggleToolbarOverflow,
          {},
          tr(MakerText::More),
          narrow },
        { MakerCommand::Campaigns,
          narrow ? UiRect {} : campaignButton,
          tr(MakerText::Campaigns),
          true,
          false,
          std::nullopt,
          narrow },
    } };
    if (!narrow) return controls;

    const auto at = [&](MakerCommand command) -> ToolbarControl& {
        return *std::ranges::find(controls, command, &ToolbarControl::command);
    };
    const auto topRowEnd = std::ranges::find(
        controls, MakerCommand::Help, &ToolbarControl::command);
    for (auto& control : std::span(controls.begin(), topRowEnd + 1)) {
        control.bounds = {};
        control.inOverflow =
            control.command != MakerCommand::ConnectSelectors ||
            state.overworld;
    }
    const float available = std::max(0.0f, width - 2.0f * inset);
    float x = width - inset;
    const auto placeRight =
        [&](MakerCommand command, float logicalWidth, bool show) {
            if (!show || x <= inset) return;
            auto& control = at(command);
            const float button = std::min(logicalWidth * scale, x - inset);
            x -= button;
            control.bounds = { { x, help.position.y }, { button, height } };
            control.inOverflow = false;
            x -= gap;
        };
    placeRight(MakerCommand::Help, 34.0f, available >= 410.0f * scale);
    placeRight(MakerCommand::Back, 56.0f, available >= 250.0f * scale);
    placeRight(MakerCommand::Options, 68.0f, available >= 140.0f * scale);
    placeRight(MakerCommand::ToggleToolbarOverflow, 56.0f, true);
    placeRight(MakerCommand::TestPlay, 80.0f, available >= 290.0f * scale);
    placeRight(MakerCommand::Save, 50.0f, available >= 420.0f * scale);

    x = inset;
    const auto placeTool = [&](MakerCommand command, float logicalWidth) {
        const float button = logicalWidth * scale;
        if (x + button > width - inset) return;
        auto& control = at(command);
        control.bounds = { { x, y }, { button, height } };
        control.inOverflow = false;
        x += button + gap;
    };
    placeTool(MakerCommand::Paint, 55.0f);
    placeTool(MakerCommand::Erase, 55.0f);
    placeTool(MakerCommand::Connect, 72.0f);
    placeTool(MakerCommand::Undo, 54.0f);
    placeTool(MakerCommand::Redo, 54.0f);
    placeTool(controls[3].command, connecting && !ordering ? 83.0f : 62.0f);
    if (state.overworld) placeTool(MakerCommand::ConnectSelectors, 63.0f);
    if (x + 116.0f * scale <= width - inset) {
        auto& lower = at(MakerCommand::LayerDown);
        auto& upper = at(MakerCommand::LayerUp);
        const Vec2 button { 27.0f * scale, height };
        lower.bounds = { { x, y }, button };
        upper.bounds = { { x + 89.0f * scale, y }, button };
        lower.inOverflow = upper.inOverflow = false;
    }
    return controls;
}

MakerCommand drawToolbar(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    std::span<const ToolbarControl> controls,
    const UiInteraction& interaction,
    bool showFocus,
    std::optional<UiRect> paletteClip = {})
{
    MakerCommand command = MakerCommand::None;
    for (const auto& control : controls) {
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
    const auto lower = std::ranges::find(
        controls, MakerCommand::LayerDown, &ToolbarControl::command);
    const auto upper = std::ranges::find(
        controls, MakerCommand::LayerUp, &ToolbarControl::command);
    if (lower->bounds.size.x > 0.0f && upper->bounds.size.x > 0.0f) {
        const float left = lower->bounds.position.x + lower->bounds.size.x;
        ui.centeredText(
            { { left, lower->bounds.position.y },
              { upper->bounds.position.x - left, lower->bounds.size.y } },
            trf(ui.frameArena(), MakerText::LayerNumber, { { "number", state.layer + 1 } }),
            state.layerLocked ? accentInk : ink,
            15.0f * layout.scale);
    }
    return command;
}

} // namespace

void MakerView::drawChrome(UiContext& ui, const MakerLayout& layout)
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

namespace {

void drawTitle(
    UiContext& ui,
    const MakerLayout& layout,
    float right,
    std::string_view title,
    Vec4 color = ink,
    bool stacked = false)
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

struct PaletteRow {
    UiControlId id;
    UiRect bounds;
    std::size_t section;
    std::optional<TileType> tile;
    bool selector = false;
    std::optional<TileDecorations::Style> decoration;
    const PaletteTool* tool = nullptr;

    bool heading() const { return !tile && !selector && !decoration && !tool; }

    std::optional<UiRect> variationButton(float scale) const
    {
        if (!decoration && !(tile && makerPaletteVariants::hasTileVariants(*tile)))
            return std::nullopt;
        const float side = 22.0f * scale;
        return UiRect {
            bounds.position + Vec2 { bounds.size.x - side - 2.0f * scale, (bounds.size.y - side) * 0.5f },
            { side, side },
        };
    }
};

struct PaletteBlock {
    UiRect bounds {};
    float openness = 1.0f;

    bool reveals(UiRect row) const
    {
        return openness == 1.0f || row.position.y < bounds.position.y + bounds.size.y;
    }
};

// Apply the same moving paper edge to pointer regions, icons, labels and
// variation buttons. At rest the palette's normal scroll clip is sufficient.
struct PaletteRowClip {
    UiContext* context;

    PaletteRowClip(UiContext& ui, const PaletteRow& row, const PaletteBlock& block)
        : context(!row.heading() && block.openness < 1.0f ? &ui : nullptr)
    {
        if (context) context->pushClip(block.bounds);
    }
    PaletteRowClip(const PaletteRowClip&) = delete;
    PaletteRowClip& operator=(const PaletteRowClip&) = delete;

    ~PaletteRowClip()
    {
        if (context) context->popClip();
    }
};

void drawPaletteGroupButton(
    UiContext& ui, const UiInteraction& interaction, const PaletteRow& row,
    bool focused, float openness, float scale)
{
    const auto bounds = row.bounds;
    const auto face = makerControls::choiceTile(
        ui, interaction, row.id, bounds, false, focused, scale, tileGroupPaper);
    const auto label = groups[row.section].label;
    const float arrowWidth = bounds.size.y;
    const float textSize = fitLabel(ui, label, 15.0f * scale,
        bounds.size.x - arrowWidth - 16.0f * scale, TextLayoutPurpose::Heading);
    const float mid = bounds.position.y + bounds.size.y * 0.5f;
    ui.heading({ bounds.position.x + 10.0f * scale, mid - ui.measureHeading(label, textSize).y * 0.5f },
        label, accentInk, textSize);

    // The arrow shares the full button's hit target and turns with the expanding list.
    const Vec2 center { bounds.position.x + bounds.size.x - arrowWidth * 0.5f, mid };
    ui.rect({ { center.x - arrowWidth * 0.5f, mid - 7.0f * scale },
              { scale, 14.0f * scale } }, uiTheme::paperShade);
    const float angle = openness * pi;
    const Vec2 direction { std::sin(angle), std::cos(angle) };
    const Vec2 across { direction.y, -direction.x };
    const Vec2 tip = center + direction * (2.5f * scale);
    for (float side : { -1.0f, 1.0f })
        ui.line(tip, center + (across * (side * 5.0f) - direction * 2.5f) * scale,
            accentInk, 1.75f * scale);
}

// The group owns the paper edge and shadow. Keep feedback inside each row
// so hovering or selecting a tile never adds a second border at the seam.
void drawPaletteRow(
    UiContext& ui, const UiInteraction& interaction, const PaletteRow& row,
    UiRect block, bool selected, bool focused, float scale)
{
    const auto bounds = row.bounds;
    const float line = std::max(1.0f, std::round(0.75f * scale));
    if (bounds.position.y > block.position.y)
        ui.rect({ bounds.position, { bounds.size.x, line } }, uiTheme::paperShade);
    const bool hovered = interaction.hovered == row.id;
    if (!selected && !focused && !hovered) return;

    const float bottom = std::min(bounds.position.y + bounds.size.y, block.position.y + block.size.y - line);
    const UiRect face { bounds.position + Vec2 { line, line },
                        { bounds.size.x - 2 * line, bottom - bounds.position.y - line } };
    const uiControls::ButtonState state {
        .selected = selected, .focused = focused, .hovered = hovered,
        .pressed = hovered && interaction.held == row.id, .choice = true,
    };
    if (state.pressed)
        ui.paperRect(face, state.fill(), UiPaper::Pressed, scale);
    else
        ui.rect(face, state.fill());
    state.drawMarker(ui, bounds, scale);
}

struct DraftDialogCopy {
    std::string_view title;
    std::string_view submitLabel;
    std::string_view scope;
};

DraftDialogCopy draftDialogCopy(MakerDraftDialogMode mode, bool overworld, bool bundledCampaign)
{
    switch (mode) {
    case MakerDraftDialogMode::Save:
        return { tr(MakerText::SaveDraft),
                 tr(CommonText::Save),
                 "Maker Draft Save" };
    case MakerDraftDialogMode::Load:
        return { tr(MakerText::LoadDraft),
                 tr(MakerText::Load),
                 "Maker Draft Load" };
    case MakerDraftDialogMode::ArchivedPuzzles:
        return { tr(MakerText::ArchivedPuzzles),
                 tr(CommonText::Restore),
                 "Maker Archived Puzzles" };
    case MakerDraftDialogMode::ConfirmPurgePuzzle:
        return { tr(MakerText::PermanentlyDeletePuzzle),
                 tr(MakerText::DeleteForever),
                 "Maker Purge Puzzle" };
    case MakerDraftDialogMode::ArchivedScreens:
        return { tr(MakerText::ArchivedScreens),
                 tr(MakerText::ChooseSlot),
                 "Maker Archived Screens" };
    case MakerDraftDialogMode::GroundTexture:
        return { tr(MakerText::ChooseGroundTexture),
                 tr(MakerText::Choose),
                 "Maker Ground Texture" };
    case MakerDraftDialogMode::MeshModel:
        return { tr(MakerText::ChooseMesh),
                 tr(MakerText::Choose),
                 "Maker Choose Mesh" };
    case MakerDraftDialogMode::MeshValue:
        return { tr(MakerText::EditValue),
                 tr(CommonText::Apply),
                 "Maker Mesh Value" };
    case MakerDraftDialogMode::RenameGroundMap:
        return { tr(MakerText::RenameSplatMap),
                 tr(CommonText::Rename),
                 "Maker Rename Ground Map" };
    case MakerDraftDialogMode::GroundBrushValue:
        return { tr(MakerText::SetBrushValue),
                 tr(CommonText::Apply),
                 "Maker Ground Brush Value" };
    case MakerDraftDialogMode::Campaigns:
        return { tr(MakerText::Campaigns), "", "Maker Campaigns" };
    case MakerDraftDialogMode::OpenCampaign:
        return { tr(MakerText::OpenCampaign),
                 tr(MakerText::Edit),
                 "Maker Open Campaign" };
    case MakerDraftDialogMode::NewCampaign:
        return { tr(MakerText::CreateCampaign),
                 tr(MakerText::Create),
                 "Maker New Campaign" };
    case MakerDraftDialogMode::RenameCampaign:
        return { tr(MakerText::RenameCampaign),
                 tr(CommonText::Rename),
                 "Maker Rename Campaign" };
    case MakerDraftDialogMode::CampaignFromOverworld:
        return { tr(MakerText::CampaignFromThisOverworld),
                 tr(MakerText::Create),
                 "Maker Campaign from Overworld" };
    case MakerDraftDialogMode::ConfirmRemoveCampaign:
        return { bundledCampaign ? tr(MakerText::RestoreShippedCampaign)
                                 : tr(MakerText::DeleteCampaign),
                 bundledCampaign ? tr(CommonText::Restore)
                                 : tr(CommonText::Delete),
                 "Maker Remove Campaign" };
    case MakerDraftDialogMode::ConfirmPublishToRepository:
        return { tr(MakerText::PublishToRepository),
                 tr(MakerText::Publish),
                 "Maker Publish to Repository" };
    case MakerDraftDialogMode::Overwrite:
        return { tr(MakerText::ReplaceDraft),
                 tr(MakerText::Replace),
                 "Maker Draft Overwrite" };
    case MakerDraftDialogMode::Discard:
        return { tr(MakerText::DiscardChanges),
                 tr(MakerText::DiscardAndLoad),
                 "Maker Draft Discard" };
    case MakerDraftDialogMode::NewDraft:
        return { tr(MakerText::NewDraft),
                 tr(MakerText::Create),
                 "Maker New Draft" };
    case MakerDraftDialogMode::DiscardNew:
        return { tr(MakerText::DiscardChanges),
                 tr(MakerText::DiscardAndCreate),
                 "Maker Discard for New Draft" };
    case MakerDraftDialogMode::ResizeBoard:
        return { tr(MakerText::ResizeBoard),
                 tr(MakerText::Resize),
                 "Maker Resize Board" };
    case MakerDraftDialogMode::ConfirmCrop:
        return { tr(MakerText::CropBoard),
                 tr(MakerText::CropAndResize),
                 "Maker Confirm Crop" };
    case MakerDraftDialogMode::NameLinkGroup:
        return { tr(MakerText::NewGroup),
                 tr(MakerText::Create),
                 "Maker New Link Group" };
    case MakerDraftDialogMode::RenameLinkGroup:
        return { tr(MakerText::RenameGroup),
                 tr(CommonText::Rename),
                 "Maker Rename Link Group" };
    case MakerDraftDialogMode::LecternText:
        return { tr(MakerText::LecternText),
                 tr(CommonText::Apply),
                 "Maker Lectern Text" };
    case MakerDraftDialogMode::SelectorTarget:
        return { tr(MakerText::AttachPuzzle),
                 tr(CommonText::Apply),
                 "Maker Selector Target" };
    case MakerDraftDialogMode::ConfirmDeleteLayer:
        return { tr(MakerText::DeleteLayer),
                 tr(MakerText::DeleteLayerTitle),
                 "Maker Delete Layer" };
    case MakerDraftDialogMode::RenameDraft:
        return { overworld ? tr(MakerText::RenameOverworld)
                           : tr(MakerText::RenamePuzzle),
                 tr(CommonText::Rename),
                 "Maker Rename Draft" };
    case MakerDraftDialogMode::DeleteDraft:
        return { overworld ? tr(MakerText::DeleteOverworld)
                           : tr(MakerText::DeletePuzzle),
                 tr(CommonText::Delete),
                 "Maker Delete Draft" };
    case MakerDraftDialogMode::RecoverAutosave:
        return { tr(MakerText::RecoverAutosave),
                 tr(MakerText::Recover),
                 "Maker Recover Autosave" };
    case MakerDraftDialogMode::DiscardAutosave:
        return { tr(MakerText::DiscardAutosave),
                 tr(MakerText::DiscardAutosaveTitle),
                 "Maker Discard Autosave" };
    }
    return {};
}

bool nameDialog(MakerDraftDialogMode mode)
{
    return mode == MakerDraftDialogMode::Save ||
        mode == MakerDraftDialogMode::RenameGroundMap ||
        mode == MakerDraftDialogMode::GroundBrushValue ||
        mode == MakerDraftDialogMode::MeshValue ||
        mode == MakerDraftDialogMode::NewCampaign ||
        mode == MakerDraftDialogMode::RenameCampaign ||
        mode == MakerDraftDialogMode::CampaignFromOverworld ||
        mode == MakerDraftDialogMode::RenameDraft ||
        mode == MakerDraftDialogMode::NameLinkGroup ||
        mode == MakerDraftDialogMode::RenameLinkGroup ||
        mode == MakerDraftDialogMode::LecternText;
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

void drawTileThumbnail(
    UiContext& ui,
    UiRect bounds,
    TileType tile,
    float fallbackSize,
    const MakerViewInput& input)
{
    const RenderTexture texture =
        input.tileThumbnail ? input.tileThumbnail(tile) : noTexture;
    if (!texture.isNone()) {
        ui.textureImage(bounds, texture);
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
    const auto shape = [&](Vec2 position, Vec2 size, Vec4 color, float radius) {
        ui.rect(
            { bounds.position + position * scale, size * scale },
            color,
            radius * scale);
    };
    if (const auto* underwater = makerUnderwaterPalette::find(style)) {
        for (const auto& part : underwater->thumbnail())
            shape(part.position, part.size, part.color, part.radius);
    } else if (style == TileDecorations::Style::Fence) {
        const Vec4 wood { 0.65f, 0.44f, 0.24f, 1.0f };
        shape({ 4, 5 }, { 4, 20 }, wood, 1);
        shape({ 20, 5 }, { 4, 20 }, wood, 1);
        shape({ 6, 10 }, { 16, 3 }, wood, 1);
        shape({ 6, 18 }, { 16, 3 }, wood, 1);
    } else if (style == TileDecorations::Style::LogRail) {
        const Vec4 bark { 0.42f, 0.30f, 0.20f, 1.0f };
        shape({ 4, 4 }, { 5, 21 }, bark, 2.5f);
        shape({ 19, 4 }, { 5, 21 }, bark, 2.5f);
        shape({ 3, 9 }, { 22, 3.5f }, { 0.55f, 0.41f, 0.27f, 1.0f }, 1.75f);
        shape({ 3, 16 }, { 22, 3.5f }, { 0.55f, 0.41f, 0.27f, 1.0f }, 1.75f);
    } else if (style == TileDecorations::Style::Rope) {
        const Vec4 timber { 0.55f, 0.49f, 0.41f, 1.0f };
        const Vec4 hemp { 0.86f, 0.71f, 0.46f, 1.0f };
        shape({ 4, 6 }, { 4, 19 }, timber, 2);
        shape({ 20, 6 }, { 4, 19 }, timber, 2);
        for (int step = 0; step < 6; ++step) {
            const float t = static_cast<float>(step) / 5.0f;
            shape({ 7.0f + 12.0f * t, 9.5f + 9.0f * t * (1.0f - t) }, { 3, 2.5f }, hemp, 1.25f);
        }
    } else if (style == TileDecorations::Style::Wattle) {
        const Vec4 stake { 0.40f, 0.30f, 0.20f, 1.0f };
        for (int row = 0; row < 5; ++row) {
            shape({ 4, 8.0f + static_cast<float>(row) * 3.4f }, { 20, 2.8f },
                row % 2 ? Vec4 { 0.62f, 0.55f, 0.43f, 1.0f } : Vec4 { 0.72f, 0.58f, 0.38f, 1.0f }, 1.4f);
        }
        for (const float x : { 4.0f, 11.0f, 17.0f, 22.0f })
            shape({ x, 5 }, { 2.5f, 20 }, stake, 1);
    } else if (style == TileDecorations::Style::IronRailing) {
        const Vec4 iron { 0.30f, 0.31f, 0.35f, 1.0f };
        shape({ 3, 6 }, { 4, 19 }, iron, 0.5f);
        shape({ 21, 6 }, { 4, 19 }, iron, 0.5f);
        shape({ 3.5f, 3.5f }, { 3, 3 }, iron, 1.5f);
        shape({ 21.5f, 3.5f }, { 3, 3 }, iron, 1.5f);
        shape({ 6, 10 }, { 16, 1.5f }, iron, 0.5f);
        shape({ 6, 21 }, { 16, 1.5f }, iron, 0.5f);
        for (const float x : { 9.0f, 13.0f, 17.0f }) {
            shape({ x, 8 }, { 1.5f, 16 }, iron, 0.5f);
            shape({ x - 0.75f, 6 }, { 3, 2.5f }, iron, 1.25f);
        }
    } else if (style == TileDecorations::Style::SnowFence) {
        const Vec4 post { 0.58f, 0.49f, 0.39f, 1.0f };
        const Vec4 paint { 0.80f, 0.36f, 0.22f, 1.0f };
        const Vec4 snow { 0.93f, 0.95f, 0.99f, 1.0f };
        for (const float x : { 7.0f, 10.0f, 13.0f, 16.0f, 19.0f })
            shape({ x, 6 }, { 2, 19 }, paint, 0.5f);
        shape({ 3, 5 }, { 4, 20 }, post, 1.5f);
        shape({ 21, 5 }, { 4, 20 }, post, 1.5f);
        shape({ 3, 21 }, { 22, 4 }, snow, 2);
        shape({ 2.5f, 3.5f }, { 5, 3 }, snow, 1.5f);
        shape({ 20.5f, 3.5f }, { 5, 3 }, snow, 1.5f);
    } else if (style == TileDecorations::Style::Grass) {
        constexpr std::array heights { 10.0f, 16.0f, 12.0f, 19.0f, 13.0f };
        for (std::size_t i = 0; i < heights.size(); ++i) {
            shape(
                { 5.0f + static_cast<float>(i) * 4.0f, 25.0f - heights[i] },
                { 2.5f, heights[i] },
                { 0.40f, 0.69f, 0.25f, 1.0f },
                1);
        }
    } else {
        const Vec4 color = style == TileDecorations::Style::Pebbles
            ? Vec4 { 0.64f, 0.67f, 0.61f, 1.0f }
            : style == TileDecorations::Style::Moss
            ? Vec4 { 0.46f, 0.60f, 0.22f, 1.0f }
            : Vec4 { 0.83f, 0.46f, 0.18f, 1.0f };
        shape({ 4, 18 }, { 8, 6 }, color, 3);
        shape({ 13, 16 }, { 7, 5 }, color, 2.5f);
        shape({ 18, 21 }, { 6, 4 }, color, 2);
        shape({ 6, 10 }, { 6, 4 }, color, 2);
    }
}

std::string_view decorationDescription(TileDecorations::Style style)
{
    return style == TileDecorations::Style::Fence
        ? tr(MakerText::WoodenFencesJoinTheirPostsAlong)
        : TileDecorations::isGroundFence(style)
        ? tr(MakerText::FencesRunAlongTileEdges)
        : TileDecorations::isUnderwater(style)
        ? tr(MakerText::UnderwaterPiecesFillATile)
        : tr(MakerText::SurfaceDetailsDecorateTileEdgesWithout);
}

std::string_view decorationHint(TileDecorations::Style style)
{
    return style == TileDecorations::Style::Fence
        ? tr(MakerText::PaintAWallEdgeRotateTo)
        : TileDecorations::isUnderwater(style)
        ? tr(MakerText::PaintUnderwaterPiecesOnWater)
        : tr(MakerText::ChooseLayoutAndVariationThenPaint);
}

void drawTileGuide(
    UiContext& ui,
    UiRect panel,
    float scale,
    TileType tile,
    const MakerViewInput& input,
    bool overworld,
    bool selector,
    std::optional<TileDecorations::Style> decoration,
    const PaletteTool* tool)
{
    ui.pushClip(panel);
    ui.divider({ panel.position, { panel.size.x, scale } });
    const Vec2 header = panel.position + Vec2 { 2.0f, 7.0f } * scale;
    if (tool) {
        drawFittedHeading(ui, header, tool->label, ink,
            18.0f * scale, panel.size.x - 4.0f * scale);
        drawWrappedText(ui,
            { panel.position + Vec2 { 2.0f, 32.0f } * scale,
              panel.size - Vec2 { 4.0f, 32.0f } * scale },
            tool->description, ink, 14.0f * scale);
        ui.popClip();
        return;
    }
    const auto entry = selector ? makerTileGuide::puzzleSelector()
                                : makerTileGuide::forTile(tile, overworld);
    const float iconSize = 30.0f * scale;
    const UiRect icon { header, { iconSize, iconSize } };
    if (decoration)
        drawDecorationThumbnail(ui, icon, *decoration);
    else if (selector)
        drawSelectorThumbnail(ui, icon);
    else
        drawTileThumbnail(ui, icon, tile, 20.0f * scale, input);
    const auto label = decoration ? TileDecorations::styleLabel(*decoration)
        : selector                ? makerTileGuide::puzzleSelectorName()
                                  : makerTileGuide::brushName(tile, overworld);
    drawFittedHeading(
        ui,
        header + Vec2 { 38.0f, 3.0f } * scale,
        label,
        ink,
        18.0f * scale,
        panel.size.x - 42.0f * scale);

    const Vec2 copy = panel.position + Vec2 { 2.0f, 41.0f } * scale;
    const float copyWidth = panel.size.x - 4.0f * scale;
    const float copyHeight = panel.size.y - 41.0f * scale;
    const float bodySize =
        std::clamp(panel.size.x / (15.0f * scale), 12.0f, 14.0f) * scale;
    const float descriptionHeight = drawWrappedText(
        ui,
        { copy, { copyWidth, copyHeight } },
        decoration ? decorationDescription(*decoration) : entry.description,
        ink,
        bodySize);
    const float hintOffset = descriptionHeight + 4.0f * scale;
    drawWrappedText(
        ui,
        { copy + Vec2 { 0.0f, hintOffset },
          { copyWidth, copyHeight - hintOffset } },
        decoration ? decorationHint(*decoration) : entry.placementHint,
        accentInk,
        bodySize);
    ui.popClip();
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
    constexpr std::size_t overlayCommandBudget = 3072;
    const auto markerCount = std::min(markers.size(), overlayCommandBudget / 6);
    const bool directional =
        std::ranges::any_of(lines, &MakerLinkLine::directional);
    const std::size_t commandsPerLine = directional ? 12 : 4;
    const auto lineCount = std::min(
        lines.size(),
        (overlayCommandBudget - markerCount * 2 - 512) / commandsPerLine);
    const std::size_t maxDots = lineCount == 0
        ? 0
        : std::min<std::size_t>(
              (overlayCommandBudget - markerCount * 2 - 512 -
               (directional ? lineCount * 8 : 0)) /
                  (lineCount * 2),
              109);
    std::size_t labels = 0;
    ui.pushClip(viewport);
    for (const auto& line : lines.first(lineCount)) {
        const Vec2 delta = line.to - line.from;
        const float distance = length(delta);
        if (!std::isfinite(distance) || distance <= 0.0f) continue;
        const Vec2 direction = delta * (1.0f / distance);
        const Vec2 normal { -direction.y, direction.x };
        const int steps = static_cast<int>(std::clamp(
            std::ceil(distance / (7.0f * scale)),
            1.0f,
            static_cast<float>(maxDots + 1)));
        for (int step = 1; step < steps; ++step) {
            const Vec2 point = line.from +
                delta * (static_cast<float>(step) / static_cast<float>(steps));
            const Vec2 radius = Vec2 { 2.0f, 2.0f } * scale;
            ui.rect({ point - radius, radius * 2.0f }, ink);
            ui.rect({ point - radius * 0.65f, radius * 1.3f }, line.color);
        }
        if (line.directional && distance > 12.0f * scale) {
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
        if (!line.label.empty() && labels < 8) {
            ++labels;
            const float textSize = 13.0f * scale;
            const float width = std::min(
                ui.measureText(line.label, textSize).x + 14.0f * scale,
                viewport.size.x);
            const Vec2 size { width, 22.0f * scale };
            Vec2 center = (line.from + line.to) * 0.5f;
            if (line.directional) {
                const float clearance = (std::abs(normal.x) * size.x +
                                         std::abs(normal.y) * size.y) *
                    0.5f;
                center = center + normal * (clearance + 5.0f * scale);
            }
            const UiRect label { center - size * 0.5f, size };
            ui.paperRect(label, background, UiPaper::Raised, scale);
            ui.pushClip(label);
            ui.centeredText(label, line.label, ink, textSize);
            ui.popClip();
        }
    }
    for (const auto& marker : markers.first(markerCount)) {
        if (!std::isfinite(marker.position.x) ||
            !std::isfinite(marker.position.y))
            continue;
        const float size = (marker.selected ? 12.0f : 8.0f) * scale;
        const Vec2 radius { size * 0.5f, size * 0.5f };
        ui.rect({ marker.position - radius, radius * 2.0f }, ink);
        ui.rect(
            { marker.position - radius * 0.58f, radius * 1.16f }, marker.color);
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
            const Vec2 border = Vec2 { 2.6f, 2.6f } * scale;
            const Vec2 center = Vec2 { 1.7f, 1.7f } * scale;
            ui.rect({ point - border, border * 2.0f }, background);
            ui.rect({ point - center, center * 2.0f }, outline.color);
        }
        const Vec2 border = Vec2 { 5.0f, 5.0f } * scale;
        const Vec2 center = Vec2 { 3.0f, 3.0f } * scale;
        ui.rect({ from - border, border * 2.0f }, background);
        ui.rect({ from - center, center * 2.0f }, outline.color);
    }
    ui.popClip();
}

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

MakerViewAction drawLinkInspector(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const MakerViewInput& input,
    std::span<const ToolbarControl> toolbar,
    UiControlId& focus,
    UiScroll& scroll)
{
    const auto& inspector = *state.linkInspector;
    const float scale = layout.scale;
    const float padding = 10.0f * scale;
    const float gap = 6.0f * scale;
    const Vec2 content = layout.palette.position + Vec2 { padding, padding };
    const float width = std::max(0.0f, layout.palette.size.x - padding * 2.0f);
    const float endY =
        layout.palette.position.y + layout.palette.size.y - padding;
    ui.pushClip(layout.palette);
    const auto mode = std::ranges::find(
        toolbar, MakerCommand::ToggleOverworldMode, &ToolbarControl::command);
    const auto title = linkKindTitle(inspector);
    drawFittedHeading(
        ui,
        content,
        title,
        ink,
        22.0f * scale,
        mode == toolbar.end() ? width : mode->bounds.position.x - content.x - gap);
    ui.divider({ content + Vec2 { 0.0f, 31.0f } * scale, { width, scale } });
    float y = content.y + 39.0f * scale;
    if (!inspector.title.empty()) {
        drawFittedHeading(
            ui, { content.x, y }, inspector.title, accentInk, 16.0f * scale, width);
        y += 23.0f * scale;
    }
    const auto describe = [&](std::string_view text) {
        y += drawWrappedText(
            ui,
            { { content.x, y }, { width, std::max(0.0f, endY - y) } },
            text,
            mutedInk,
            14.0f * scale);
    };
    describe(
        inspector.detail.empty() ? tr(MakerText::ClickASignalSourceDevicePortal)
                                 : inspector.detail);
    y += gap;

    std::array<ToolbarControl, linkActionCapacity> actions;
    std::size_t actionCount = 0;
    const auto addAction =
        [&](MakerCommand command, std::string_view label, bool show) {
            if (show) actions[actionCount++] = { command, {}, label };
        };
    addAction(
        MakerCommand::NewLinkGroup,
        tr(MakerText::NewGroup),
        inspector.canCreate);
    addAction(
        MakerCommand::RenameLinkGroup,
        tr(CommonText::Rename),
        inspector.canRename);
    if (inspector.groupColor) {
        actions[actionCount++] = { .command = MakerCommand::EditLinkGroupColor,
                                   .label = tr(MakerText::Color),
                                   .swatch = inspector.groupColor };
    }
    addAction(
        MakerCommand::Disconnect,
        inspector.kind == MakerLinkInspector::Kind::Portal
            ? tr(MakerText::Unpair)
            : tr(MakerText::Disconnect),
        inspector.canDisconnect);
    addAction(
        MakerCommand::ClearLinkSelection,
        inspector.kind == MakerLinkInspector::Kind::Selector
            ? tr(MakerText::ClearSource)
            : tr(MakerText::Deselect),
        inspector.canClear);
    addAction(
        MakerCommand::SelectOtherLinkEndpoint,
        inspector.kind == MakerLinkInspector::Kind::Object
            ? tr(MakerText::CoveredTile)
            : tr(MakerText::TopTile),
        inspector.canSelectOther);
    constexpr int buttonColumns = 2;
    const float buttonWidth = (width - gap) / buttonColumns;
    const float buttonHeight = 29.0f * scale;
    for (std::size_t i = 0; i < actionCount; ++i) {
        const std::size_t buttonColumn = i % buttonColumns;
        const std::size_t buttonRow = i / buttonColumns;
        actions[i].bounds = {
            { content.x +
                  (buttonWidth + gap) * static_cast<float>(buttonColumn),
              y + (buttonHeight + gap) * static_cast<float>(buttonRow) },
            { buttonWidth, buttonHeight }
        };
    }
    const std::size_t buttonRows =
        (actionCount + buttonColumns - 1) / buttonColumns;
    y += static_cast<float>(buttonRows) * (buttonHeight + gap);

    const std::size_t linkGroupCount = inspector.groups.size();
    if (linkGroupCount > 0 || !inspector.members.empty()) {
        ui.divider({ { content.x, y + gap }, { width, scale } });
        y += 2.0f * gap;
    }
    const UiRect rows { { content.x, y },
                        { std::max(0.0f, width - 9.0f * scale),
                          std::max(0.0f, endY - y) } };
    const float rowHeight = 29.0f;
    const float headerHeight = 25.0f;
    const float groupRowsHeight = linkGroupCount > 0
        ? headerHeight + static_cast<float>(linkGroupCount) * rowHeight
        : 0.0f;
    const float memberHeight = inspector.members.empty() ? 0.0f
                                                         : headerHeight +
            static_cast<float>(inspector.members.size()) * rowHeight;
    scroll.setExtents(rows.size.y / scale, groupRowsHeight + memberHeight);
    const auto visibleRows =
        static_cast<std::size_t>(std::ceil(rows.size.y / (rowHeight * scale))) +
        2;
    FrameArray<UiControlRegion> regions(
        ui.frameArena(), toolbar.size() + actionCount + visibleRows);
    for (const auto& button : toolbar)
        regions.push_back(
            { commandId(button.command), button.bounds, button.enabled });
    for (const auto& action : std::span(actions).first(actionCount)) {
        regions.push_back({ commandId(action.command),
                            ui.visibleRect(action.bounds),
                            action.enabled });
    }
    UiNavigation navigation = input.navigation;
    if (input.interactive) {
        scroll.scrollWheel(ui, rows, input.wheelY, input.wheelPosition);
        if (linkGroupCount > 0 && rows.size.y > 0.0f &&
            navigation.previous != navigation.next &&
            !ui.mousePressPosition() && !ui.mouseDown()) {
            std::array<UiControlId, toolbarControlCount + linkActionCapacity>
                fixedOrder;
            std::size_t fixedCount = 0;
            for (const auto& region : regions) {
                if (region.enabled && region.bounds.size.x > 0.0f &&
                    region.bounds.size.y > 0.0f) {
                    fixedOrder[fixedCount++] = region.id;
                }
            }
            const auto order = std::span(fixedOrder).first(fixedCount);
            const auto current = std::ranges::find(order, focus);
            const bool groupFocused = focus >= firstLinkGroupId &&
                focus - firstLinkGroupId < linkGroupCount;
            const std::size_t index = groupFocused
                ? fixedCount + focus - firstLinkGroupId
                : current == order.end()
                ? 0
                : static_cast<std::size_t>(current - order.begin());
            const std::size_t count = fixedCount + linkGroupCount;
            const auto step = [&](std::size_t item) {
                return navigation.next ? (item + 1) % count
                                       : (item + count - 1) % count;
            };
            std::size_t target = step(index);
            if (target >= fixedCount &&
                inspector.activeGroup == target - fixedCount)
                target = step(target);
            focus = target < fixedCount
                ? order[target]
                : firstLinkGroupId + target - fixedCount;
            if (focus >= firstLinkGroupId) {
                const float top = headerHeight +
                    static_cast<float>(focus - firstLinkGroupId) * rowHeight;
                scroll.reveal(top, top + rowHeight);
            }
            navigation.previous = navigation.next = false;
        }
        scroll.drawScrollbar(
            ui,
            "maker.wiring.scroll",
            {
                { rows.position.x + rows.size.x + 4.0f * scale,
                  rows.position.y },
                { 5.0f * scale, rows.size.y },
            });
    }

    const auto rowBounds = [&](std::size_t index) -> UiRect {
        return { { rows.position.x,
                   y +
                       (headerHeight + static_cast<float>(index) * rowHeight -
                        scroll.offset()) *
                           scale },
                 { rows.size.x, (rowHeight - 3.0f) * scale } };
    };
    const auto firstGroup = std::min(
        linkGroupCount,
        static_cast<std::size_t>(
            std::max(0.0f, scroll.offset() - headerHeight) / rowHeight));
    const auto lastGroup = std::min(linkGroupCount, firstGroup + visibleRows);
    ui.pushClip(rows);
    for (std::size_t i = firstGroup; i < lastGroup; ++i) {
        regions.push_back({ firstLinkGroupId + i,
                            ui.visibleRect(rowBounds(i)),
                            true,
                            inspector.activeGroup != i });
    }
    ui.popClip();
    ui.popClip();

    UiInteraction interaction;
    if (input.interactive) {
        interaction =
            ui.resolveControls("Maker wiring", regions, focus, navigation);
        focus = interaction.focused;
    }
    MakerViewAction result {
        .command = drawToolbar(ui, layout, state, toolbar, interaction, true)
    };
    ui.pushClip(layout.palette);
    for (const auto& action : std::span(actions).first(actionCount)) {
        if (drawToolbarControl(ui, action, interaction, true, scale))
            result.command = action.command;
    }
    ui.pushClip(rows);
    const float listY = y - scroll.offset() * scale;
    if (linkGroupCount > 0)
        ui.text(
            { rows.position.x, listY },
            tr(MakerText::AssignToGroup),
            mutedInk,
            14.0f * scale);
    for (std::size_t i = firstGroup; i < lastGroup; ++i) {
        const UiRect row = rowBounds(i);
        if (ui.visibleRect(row).size.y <= 0.0f) continue;
        const bool active = inspector.activeGroup == i;
        const UiControlId id = firstLinkGroupId + i;
        const auto face = makerControls::choiceTile(
            ui,
            interaction,
            id,
            row,
            active,
            interaction.focused == id,
            scale);
        if (interaction.activated == id && !active) {
            result.command = MakerCommand::AssignLinkGroup;
            result.linkGroup = i;
        }
        float textInset = 10.0f * scale;
        if (i < inspector.groupColors.size()) {
            const Vec2 size { 11.0f * scale, 11.0f * scale };
            drawColorSwatch(
                ui,
                { row.position +
                      Vec2 { textInset, (row.size.y - size.y) * 0.5f },
                  size },
                inspector.groupColors[i],
                scale);
            textInset += 17.0f * scale;
        }
        ui.text(
            row.position + Vec2 { textInset, 3.0f * scale },
            inspector.groups[i],
            face.ink,
            14.0f * scale);
    }
    if (!inspector.members.empty()) {
        float memberY = listY + groupRowsHeight * scale;
        ui.text(
            { rows.position.x, memberY },
            inspector.kind == MakerLinkInspector::Kind::Selector
                ? tr(MakerText::UnlockOrder)
                : tr(MakerText::ConnectedTiles),
            mutedInk,
            14.0f * scale);
        memberY += headerHeight * scale;
        for (const auto& member : inspector.members) {
            if (memberY + rowHeight * scale > rows.position.y &&
                memberY < rows.position.y + rows.size.y) {
                ui.text(
                    { rows.position.x, memberY }, member, ink, 14.0f * scale);
            }
            memberY += rowHeight * scale;
        }
    }
    ui.popClip();
    ui.popClip();
    if (input.interactive) {
        drawLinkOverlay(
            ui,
            state.linkViewport.value_or(layout.board),
            scale,
            state.linkLines,
            state.linkMarkers);
    }
    return result;
}

constexpr UiControlId firstPropertyControlId = UiControlId { 1 } << 32;

std::string_view variantLabel(TileType tile)
{
    if (const auto character = wardrobeCharacterForTile(tile))
        return characterLocalizedName(*character);
    if (tileTypeIsPlayerStart(tile))
        return characterLocalizedName(characterForStartTile(tile));
    switch (tile) {
    case TileType::RailStraightNorthSouth:
    case TileType::RailStopNorthSouth: return tr(MakerText::NorthSouth);
    case TileType::RailStraightEastWest:
    case TileType::RailStopEastWest: return tr(MakerText::EastWest);
    case TileType::MagicMirrorNorthWest:
    case TileType::PlainMirrorNorthWest:
    case TileType::RailCornerNorthWest: return tr(MakerText::NorthWest);
    case TileType::MagicMirrorNorthEast:
    case TileType::PlainMirrorNorthEast:
    case TileType::RailCornerNorthEast: return tr(MakerText::NorthEast);
    case TileType::MagicMirrorSouthWest:
    case TileType::PlainMirrorSouthWest:
    case TileType::RailCornerSouthWest: return tr(MakerText::SouthWest);
    case TileType::MagicMirrorSouthEast:
    case TileType::PlainMirrorSouthEast:
    case TileType::RailCornerSouthEast: return tr(MakerText::SouthEast);
    default: break;
    }
    // All cardinal families are ordered clockwise from north. A fence's
    // available variants can omit occupied edges, so use its full family.
    const auto* group = editorTilePalette::groupFor(tile);
    if (group && group->rotationOnly && group->count == 4) {
        constexpr std::array labels {
            MakerText::North, MakerText::East, MakerText::South, MakerText::West };
        const auto variants = group->variants();
        return tr(labels[static_cast<std::size_t>(
            std::ranges::find(variants, tile) - variants.begin())]);
    }
    return tileTypeLocalizedName(tile);
}

// What each of a panel's controls does when it is activated.
using PanelActions = ArenaVector<std::pair<UiControlId, MakerViewAction>>;

void appendTileProperties(
    UiPropertyInspector& inspector,
    const MakerViewState& state,
    const MakerViewInput& input,
    PanelActions& actions)
{
    const auto& properties = state.tilePanel;
    if (!properties.cell || !properties.tile) {
        inspector.note(tr(MakerText::ClickAPlacedTileToInspect));
        return;
    }
    const TileType tile = *properties.tile;
    const auto cell = *properties.cell;
    using Tone = uiControls::ButtonTone;
    using Control = UiPropertyInspector::Action;
    UiControlId nextId = firstPropertyControlId;
    const auto control = [&](std::string_view label, MakerViewAction action,
                             bool selected = false, bool enabled = true) {
        const auto id = nextId++;
        actions.emplace_back(id, action);
        return Control { id, label, selected ? Tone::Accent : Tone::Normal, enabled };
    };
    const auto thumbnail = [&](TileType type) {
        return input.tileThumbnail && type != TileType::Air ? input.tileThumbnail(type) : noTexture;
    };

    inspector.heading(properties.selector ? makerTileGuide::puzzleSelectorName()
                                          : makerTileGuide::brushName(tile, state.overworld));
    inspector.note(trf(inspector.frameArena(), properties.elevatorOtherLayer ? MakerText::ElevatorLocation : MakerText::CellLocation,
        { { "layer", cell.z + 1 }, { "x", cell.x }, { "y", cell.y } }));
    if (properties.stack.size() > 1) {
        ArenaVector<Control> stack(inspector.frameArena(), properties.stack.size());
        for (const TileType item : properties.stack) {
            const auto name = item == TileType::Air ? makerTileGuide::puzzleSelectorName()
                : makerTileGuide::brushName(item, state.overworld);
            stack.push_back(control(name,
                { .command = MakerCommand::SetInspectionFocus, .inspectionFocus = stack.size() },
                properties.focus == stack.size()));
        }
        inspector.actionRow(stack);
    }
    if (properties.selector) {
        inspector.action(control(tr(MakerText::ChoosePuzzle), { .command = MakerCommand::EditSelectorTarget }));
        inspector.note(properties.selectorTarget.empty() ? tr(MakerText::UnassignedPuzzleSelector)
                                                         : properties.selectorTarget);
    } else if (properties.lectern) {
        inspector.action(control(tr(MakerText::EditText), { .command = MakerCommand::EditLecternText }));
        if (!properties.lecternText.empty()) {
            // Limit the preview to one short paragraph without cutting UTF-8.
            const auto text = properties.lecternText;
            auto end = std::min<std::size_t>(text.find_first_of("\r\n"), 64);
            if (end < text.size()) {
                while (end > 0 && (text[end] & 0xc0) == 0x80) --end;
                inspector.note(joinText(inspector.frameArena(), { text.substr(0, end), "..." }));
            } else {
                inspector.note(text);
            }
        }
    } else if (properties.gateStartOpen) {
        inspector.heading(tr(MakerText::InitialState));
        inspector.action(control(*properties.gateStartOpen ? tr(MakerText::StartsOpen) : tr(MakerText::StartsClosed),
            { .command = MakerCommand::ToggleGateStartOpen }, *properties.gateStartOpen));
    } else if (properties.lockPlateStartEnabled) {
        inspector.heading(tr(MakerText::InitialState));
        inspector.action(control(*properties.lockPlateStartEnabled ? tr(MakerText::StartsEnabled) : tr(MakerText::StartsDisabled),
            { .command = MakerCommand::ToggleLockPlateStartEnabled }, *properties.lockPlateStartEnabled));
    } else if (properties.minecartDirection) {
        inspector.heading(tr(MakerText::LaunchDirection));
        const std::array names { tr(MakerText::North), tr(MakerText::East), tr(MakerText::South), tr(MakerText::West) };
        const auto directionControl = [&](uint8_t direction) {
            const auto allowed = std::ranges::find(properties.minecartDirections, direction) != properties.minecartDirections.end();
            return control(names[direction],
                { .command = MakerCommand::SetMinecartDirection, .minecartDirection = direction },
                properties.minecartDirection == direction, allowed);
        };
        inspector.actionRow(std::array { directionControl(0), directionControl(1) });
        inspector.actionRow(std::array { directionControl(2), directionControl(3) });
        inspector.note(properties.minecartRoute.empty() ? tr(MakerText::ConnectRailsToThisStopTo)
                                                      : properties.minecartRoute);
    } else if (properties.elevatorOtherLayer) {
        inspector.heading(tr(MakerText::OtherStop));
        const int destination = *properties.elevatorOtherLayer;
        const auto step = [&](int delta) {
            int to = destination + delta;
            if (to == cell.z) to += delta;
            const bool valid = to >= 0 && std::cmp_less(to, state.layerCount);
            return control(delta < 0 ? "-" : "+",
                { .command = MakerCommand::SetElevatorLayer, .layer = static_cast<uint32_t>(valid ? to : destination) },
                false, valid);
        };
        inspector.stepperRow(step(-1),
            control(trf(inspector.frameArena(), MakerText::LayerNumber, { { "number", destination + 1 } }),
                { .command = MakerCommand::SetElevatorStop }, true), step(1));
        inspector.action(control(tr(MakerText::SetOtherStop), { .command = MakerCommand::SetElevatorStop }));
    } else if (properties.variants.size() < 2 && !properties.rotationQuarterTurns &&
               !properties.canEditConnections && properties.connections.empty()) {
        inspector.note(tr(MakerText::ThisTileHasNoAdjustableProperties));
    }

    if (properties.variants.size() > 1) {
        const auto variant = [&](TileType type, std::string_view label) {
            auto option = control(label, { .tile = type, .command = MakerCommand::SetTileVariant }, tile == type);
            option.thumbnail = thumbnail(type);
            return option;
        };
        const auto color = beamColorForTile(tile);
        if (color) {
            inspector.heading(tr(MakerText::Color));
            constexpr std::array labels { MakerText::Green, MakerText::Orange, MakerText::Pink,
                                          MakerText::Blue, MakerText::Yellow, MakerText::Red };
            const auto swatches = makerPaletteVariants::beamSwatches(tile);
            ArenaVector<Control> colors(inspector.frameArena(), swatches.size());
            for (const TileType type : swatches) {
                const Vec4 swatch = tileColor(type);
                auto option = control(tr(labels[colors.size()]),
                    { .tile = type, .command = MakerCommand::SetTileVariant }, type == tile);
                option.swatch = Vec3 { swatch.x, swatch.y, swatch.z };
                colors.push_back(option);
            }
            inspector.actionRow(colors);
        }
        const bool models = tileTypeIsGround(tile) || tileTypeIsWall(tile);
        const auto* family = editorTilePalette::groupFor(tile);
        const bool direction = (family && family->rotationOnly) || tileTypeIsWater(tile) || tileTypeIsRotator(tile);
        inspector.heading(tr(models ? MakerText::Model : direction ? MakerText::Direction
            : tileTypeIsPlayerStart(tile) || tileTypeIsWardrobe(tile) ? MakerText::Characters : MakerText::Variant));
        ArenaVector<Control> choices(inspector.frameArena(), properties.variants.size());
        for (const TileType type : properties.variants) {
            if (color && beamColorForTile(type) != color) continue;
            if (models) {
                choices.push_back(variant(type, joinText(inspector.frameArena(), { choices.size() + 1 })));
            } else {
                choices.push_back(variant(type, variantLabel(type)));
            }
        }
        inspector.actionRow(choices, models ? 53.0f : 76.0f);
    }
    if (properties.rotationQuarterTurns) {
        inspector.heading(tr(MakerText::Rotation));
        constexpr std::array angles { "0\xc2\xb0", "90\xc2\xb0", "180\xc2\xb0", "270\xc2\xb0" };
        std::array<Control, 4> turns {};
        for (uint32_t i = 0; i < angles.size(); ++i)
            turns[i] = control(angles[i], { .command = MakerCommand::SetTileRotation, .quarterTurns = i },
                *properties.rotationQuarterTurns == i);
        inspector.actionRow(turns, 43.0f);
    }
    if (tileTypeHasSplatTop(tile))
        inspector.action(control(tr(MakerText::GroundPaint), { .command = MakerCommand::ShowGroundPaint }));
    if (properties.canEditConnections || !properties.connections.empty()) {
        inspector.heading(tr(MakerHelpText::Connections));
        if (properties.canEditConnections)
            inspector.action(control(tr(MakerText::EditConnections), { .command = MakerCommand::EditConnections }));
        if (properties.connections.empty()) inspector.note(tr(MakerText::NoConnections));
        for (const auto& connection : properties.connections)
            inspector.note(connection);
    }
}

// Floating or Grounded. The two ids lie just under the lighting controls',
// which follow in the same panel.
void appendLevelTypeControls(
    UiPropertyInspector& inspector,
    const MakerLevelPropertyPanel& properties,
    PanelActions& actions)
{
    using Tone = uiControls::ButtonTone;
    constexpr UiControlId firstLevelTypeId = 198;
    constexpr std::array types { LevelType::Floating, LevelType::Grounded };
    inspector.heading(tr(MakerText::LevelType));
    std::array<UiPropertyInspector::Action, types.size()> choices;
    for (std::size_t i = 0; i < types.size(); ++i) {
        const UiControlId id = firstLevelTypeId + i;
        actions.emplace_back(
            id,
            MakerViewAction { .command = MakerCommand::SetLevelType,
                              .levelType = types[i] });
        choices[i] = {
            id,
            tr(types[i] == LevelType::Grounded ? MakerText::LevelTypeGrounded
                                               : MakerText::LevelTypeFloating),
            properties.levelType == types[i] ? Tone::Accent : Tone::Normal,
            true,
        };
    }
    inspector.actionRow(choices);
    if (properties.levelType == LevelType::Grounded)
        inspector.note(tr(MakerText::LevelTypeGroundedNote));
}

std::string_view islandBiomeLabel(IslandBiome biome)
{
    switch (biome) {
    case IslandBiome::Woodland: return tr(MakerText::IslandsWoodland);
    case IslandBiome::Meadow: return tr(MakerText::IslandsMeadow);
    case IslandBiome::Autumn: return tr(MakerText::IslandsAutumn);
    case IslandBiome::Highland: return tr(MakerText::IslandsHighland);
    case IslandBiome::Snow: return tr(MakerText::IslandsSnow);
    case IslandBiome::Frozen: return tr(MakerText::IslandsFrozen);
    case IslandBiome::Desert: return tr(MakerText::IslandsDesert);
    case IslandBiome::Canyon: return tr(MakerText::IslandsCanyon);
    case IslandBiome::Volcanic: return tr(MakerText::IslandsVolcanic);
    case IslandBiome::Beach: return tr(MakerText::IslandsBeach);
    case IslandBiome::Jungle: return tr(MakerText::IslandsJungle);
    case IslandBiome::Bog: return tr(MakerText::IslandsBog);
    case IslandBiome::Marble: return tr(MakerText::IslandsMarble);
    }
    return {};
}

// What the islands of a Floating level look like, one biome at a time: the
// level behind the panel shows each as it is stepped to, and after the last
// comes the first again. The three ids lie just under the level type's.
void appendIslandBiomeControls(
    UiPropertyInspector& inspector,
    const MakerLevelPropertyPanel& properties,
    PanelActions& actions)
{
    UiControlId nextId = 195;
    constexpr std::size_t count = islandBiomeNames.size();
    const auto current = static_cast<std::size_t>(properties.islandBiome);
    const auto control = [&](std::string_view label, std::size_t biome,
                             uiControls::ButtonTone tone = uiControls::ButtonTone::Normal) {
        const UiControlId id = nextId++;
        actions.emplace_back(
            id,
            MakerViewAction { .command = MakerCommand::SetIslandBiome,
                              .islandBiome = islandBiomeNames[biome % count].biome });
        return UiPropertyInspector::Action { .id = id, .label = label, .tone = tone };
    };
    inspector.heading(tr(MakerText::Islands));
    const auto previous = control("<", current + count - 1);
    const auto shown = control(
        islandBiomeLabel(properties.islandBiome), current + 1, uiControls::ButtonTone::Accent);
    inspector.stepperRow(previous, shown, control(">", current + 1));
}

// A dragged value lands between the steps its row shows, so it is rounded to
// them. The end of the slider stays reachable where it is no whole step.
float roundedToStep(float value, float step, float minimum, float maximum)
{
    return std::clamp(std::round(value / step) * step, minimum, maximum);
}

void appendBoardLightingControls(
    UiPropertyInspector& inspector,
    const MakerLevelPropertyPanel& properties,
    BoardLighting& sliderLighting,
    PanelActions& actions)
{
    UiControlId nextId = 200;
    using Tone = uiControls::ButtonTone;
    const auto control = [&](std::string_view label,
                             std::optional<BoardLighting> value,
                             bool enabled,
                             Tone tone = Tone::Normal) {
        const auto id = nextId++;
        actions.emplace_back(
            id,
            MakerViewAction { .command = MakerCommand::SetLighting,
                              .lighting = value });
        return UiPropertyInspector::Action { id, label, tone, enabled };
    };

    inspector.heading(tr(MakerText::Lighting));
    if (properties.lighting.customMood)
        inspector.note(
            trf(inspector.frameArena(), MakerText::MoodNamed,
                { { "name",
                    properties.linkedMood
                        ? properties.linkedMood->name
                        : properties.lighting.customMood->name } }));
    else
        inspector.note(
            properties.hasBoardLighting ? tr(MakerText::Mood)
                                        : tr(MakerText::MoodDefault));
    std::array<UiPropertyInspector::Action, lightingMoods.size()> moods;
    for (std::size_t i = 0; i < moods.size(); ++i) {
        auto lighting = properties.lighting;
        lighting.mood = lightingMoods[i];
        lighting.customMood.reset();
        moods[i] = control(
            lightingMoodName(lighting.mood),
            lighting,
            true,
            properties.hasBoardLighting && !properties.lighting.customMood &&
                    properties.lighting.mood == lighting.mood
                ? Tone::Accent
                : Tone::Normal);
    }
    inspector.actionRow(moods);

    const auto angleRow = [&](std::string_view name,
                              std::string_view dragKey,
                              float BoardLighting::*member,
                              float minimum,
                              float maximum) {
        // The slider sweeps and the buttons place the last degree.
        constexpr float step = 1.0f;
        const float current = properties.lighting.*member;
        char heading[64];
        std::snprintf(
            heading,
            sizeof(heading),
            "%.*s %.1f\xc2\xb0",
            static_cast<int>(name.size()),
            name.data(),
            static_cast<double>(current));
        inspector.note(heading);
        auto lower = properties.lighting;
        auto higher = properties.lighting;
        lower.*member = std::max(minimum, current - step);
        higher.*member = std::min(maximum, current + step);
        inspector.sliderRow(
            control("-", lower, current > minimum),
            dragKey, sliderLighting.*member, minimum, maximum,
            control("+", higher, current < maximum));
    };
    angleRow(
        tr(MakerText::SunAzimuth),
        "maker.level.azimuth",
        &BoardLighting::sunAzimuthDegrees,
        config::minimumSunAzimuthDegrees,
        config::maximumSunAzimuthDegrees);
    angleRow(
        tr(MakerText::SunTilt),
        "maker.level.tilt",
        &BoardLighting::sunTiltDegrees,
        config::minimumSunTiltDegrees,
        config::maximumSunTiltDegrees);
    inspector.action(control(
        tr(MakerText::UseDefaultLighting),
        std::nullopt,
        properties.hasBoardLighting));
    const auto editId = commandId(MakerCommand::EditLightingMood);
    actions.emplace_back(
        editId, MakerViewAction { .command = MakerCommand::EditLightingMood });
    inspector.action({ editId, tr(MakerText::EditMood) });
    if (!properties.savedMoods.empty()) {
        inspector.heading(tr(MakerText::SavedMoods));
        for (const auto& mood : properties.savedMoods) {
            auto lighting = properties.lighting;
            const bool selected = properties.linkedMood == &mood;
            if (!selected) lighting.customMood = mood;
            inspector.action(control(
                mood.name,
                lighting,
                true,
                selected ? Tone::Accent : Tone::Normal));
        }
    }
}

// The clarity, depth and color of the board's water. The ids lie under the level
// type's, clear of the saved moods', which have no upper limit.
void appendBoardWaterControls(
    UiPropertyInspector& inspector,
    const MakerLevelPropertyPanel& properties,
    BoardWater& sliderWater,
    PanelActions& actions)
{
    UiControlId nextId = 180;
    const auto control = [&](std::string_view label,
                             std::optional<BoardWater> value,
                             bool enabled) {
        const auto id = nextId++;
        actions.emplace_back(
            id,
            MakerViewAction { .command = MakerCommand::SetWaterLook,
                              .water = value });
        return UiPropertyInspector::Action {
            .id = id, .label = label, .enabled = enabled };
    };
    const auto row = [&](std::string_view name,
                         std::string_view dragKey,
                         auto&& field,
                         float minimum,
                         float maximum) {
        constexpr float step = 0.01f;
        const float current = field(*properties.water);
        char heading[64];
        std::snprintf(
            heading,
            sizeof(heading),
            "%.*s %.2f",
            static_cast<int>(name.size()),
            name.data(),
            static_cast<double>(current));
        inspector.note(heading);
        auto lower = *properties.water;
        auto higher = *properties.water;
        field(lower) = roundedToStep(current - step, step, minimum, maximum);
        field(higher) = roundedToStep(current + step, step, minimum, maximum);
        inspector.sliderRow(
            control("-", lower, current > minimum),
            dragKey, field(sliderWater), minimum, maximum,
            control("+", higher, current < maximum));
    };

    inspector.heading(tr(MakerText::Water));
    row(tr(MakerText::WaterClarity), "maker.level.water.clarity",
        [](auto& water) -> auto& { return water.clarity; },
        BoardWater::minimumClarity, BoardWater::maximumClarity);
    row(tr(MakerText::WaterDepth), "maker.level.water.depth",
        [](auto& water) -> auto& { return water.depth; }, 0.0f, 1.0f);
    row(tr(MakerText::Red), "maker.level.water.red",
        [](auto& water) -> auto& { return water.color.x; }, 0.0f, 1.0f);
    row(tr(MakerText::Green), "maker.level.water.green",
        [](auto& water) -> auto& { return water.color.y; }, 0.0f, 1.0f);
    row(tr(MakerText::Blue), "maker.level.water.blue",
        [](auto& water) -> auto& { return water.color.z; }, 0.0f, 1.0f);
    inspector.action(control(
        tr(MakerText::UseDefaultWater), std::nullopt, properties.hasBoardWater));
}

void appendGroundPaintControls(
    UiPropertyInspector& inspector,
    const MakerViewState& state,
    SplatCanvas::Brush& sliderBrush,
    PanelActions& actions)
{
    using Command = MakerGroundPaintAction::Command;
    using Tone = uiControls::ButtonTone;
    const auto& panel = state.groundPaint;
    UiControlId nextId = 200;
    const auto control = [&](std::string_view label, MakerGroundPaintAction action,
                             bool enabled = true, Tone tone = Tone::Normal,
                             std::optional<Vec3> swatch = {}) {
        const auto id = nextId++;
        actions.emplace_back(id, MakerViewAction { .command = MakerCommand::GroundPaint, .ground = action });
        return UiPropertyInspector::Action { id, label, tone, enabled, swatch };
    };

    inspector.action(control(tr(MakerText::AddSplatMap), { Command::AddMap }));
    for (std::size_t i = 0; i < panel.maps.size(); ++i) {
        const auto& map = panel.maps[i];
        const auto name = i == 0
            ? trf(inspector.frameArena(), MakerText::NameDefault, { { "name", map.name } })
            : std::string_view(map.name);
        inspector.action(control(name, { Command::SelectMap, i }, true,
            panel.selected == i ? Tone::Accent : Tone::Normal, map.color));
    }
    const auto* map = panel.selected < panel.maps.size() ? &panel.maps[panel.selected] : nullptr;
    if (map) {
        inspector.action(control(
            tr(MakerText::PaintTileAssignments),
            { Command::ToggleAssignments },
            true,
            panel.assigning ? Tone::Accent : Tone::Normal));
        inspector.action(control(
            tr(MakerText::ShowAssignmentColors),
            { Command::ToggleColors },
            true,
            panel.showColors ? Tone::Accent : Tone::Normal));
    }
    inspector.action(control(
        panel.paintingMask ? tr(MakerText::StopPaintingMask)
                           : tr(MakerText::PaintBlendMask),
        { Command::ToggleMask },
        true,
        panel.paintingMask ? Tone::Accent : Tone::Normal));

    const std::array<std::string_view, 4> textures {
        map ? std::string_view(map->base) : groundSplatBaseTextureName,
        map ? std::string_view(map->detail) : groundSplatDetailTextureName,
        map && !map->texture2.empty() ? std::string_view(map->texture2) : groundSplatTexture2Name,
        map && !map->texture3.empty() ? std::string_view(map->texture3) : groundSplatTexture3Name,
    };
    constexpr std::array channelNames { "R", "G", "B", "A" };
    if (panel.paintingMask) {
        inspector.heading(tr(MakerText::PaintTexture));
        for (std::size_t i = 0; i < textures.size(); ++i) {
            auto brush = panel.brush;
            brush.color = static_cast<SplatCanvas::BrushColor>(i);
            const auto label = joinText(inspector.frameArena(), { channelNames[i], "   ", textures[i] });
            inspector.action(control(label, { .command = Command::SetBrush, .brush = brush }, true,
                panel.brush.color == brush.color ? Tone::Accent : Tone::Normal));
        }
        const auto brushValue = [&](std::string_view label,
                                    std::string_view dragKey,
                                    std::size_t index,
                                    float SplatCanvas::Brush::*field,
                                    float step,
                                    float minimum,
                                    float sliderMaximum,
                                    float maximum) {
            const float value = panel.brush.*field;
            auto lower = panel.brush;
            auto higher = panel.brush;
            lower.*field = std::max(minimum, value - step);
            higher.*field = std::min(maximum, value + step);
            char text[48];
            std::snprintf(
                text,
                sizeof(text),
                "%.*s  %.2f",
                static_cast<int>(label.size()),
                label.data(),
                static_cast<double>(value));
            inspector.action(control(text, { Command::EditBrushValue, index }));
            inspector.sliderRow(
                control("-", { .command = Command::SetBrush, .brush = lower }, value > minimum),
                dragKey, sliderBrush.*field, minimum, sliderMaximum,
                control("+", { .command = Command::SetBrush, .brush = higher }, value < maximum));
        };
        brushValue(
            tr(MakerText::RadiusTiles),
            "maker.ground.radius",
            0,
            &SplatCanvas::Brush::radiusTiles,
            0.25f,
            0.1f,
            8.0f,
            64.0f);
        brushValue(
            tr(MakerText::Hardness),
            "maker.ground.hardness",
            1,
            &SplatCanvas::Brush::hardness,
            0.05f,
            0.0f,
            1.0f,
            1.0f);
        brushValue(
            tr(MakerText::Opacity),
            "maker.ground.opacity",
            2,
            &SplatCanvas::Brush::opacity,
            0.05f,
            0.01f,
            1.0f,
            1.0f);
        inspector.actionRow(std::array {
            control(
                tr(MakerText::Undo), { Command::UndoStroke }, state.canUndo),
            control(
                tr(MakerText::SaveDraft),
                { Command::SaveMask },
                state.unsavedChanges),
        });
    }

    if (!map) {
        inspector.note(tr(MakerText::AddASplatMapToChoose));
        return;
    }
    inspector.heading(tr(MakerText::MapSettings));
    inspector.actionRow(std::array {
        control(tr(CommonText::Rename), { Command::RenameMap }),
        control(
            tr(MakerText::Color),
            { Command::EditColor },
            true,
            Tone::Normal,
            map->color),
    });
    for (std::size_t i = 0; i < textures.size(); ++i) {
        const auto label = joinText(inspector.frameArena(), { channelNames[i], "   ", textures[i] });
        inspector.action(control(label, { Command::ChooseTexture, i }));
    }
    inspector.action(
        control(tr(MakerText::ChooseBlendMask), { Command::ChooseTexture, 4 }));
    inspector.action(
        control(tr(MakerText::NewBlendMask), { Command::NewMask }));
    if (panel.selected > 0)
        inspector.action(control(
            tr(MakerText::RemoveSplatMap),
            { Command::RemoveMap },
            true,
            Tone::Danger));
}

void appendDecorationControls(
    UiPropertyInspector& inspector, const MakerViewState& state,
    PanelActions& actions)
{
    using Command = MakerMeshDecorationAction::Command;
    using Mode = DecorationGizmo::Mode;
    using Field = MakerMeshField;
    using Tone = uiControls::ButtonTone;
    const auto& panel = state.meshDecorations;
    const bool tilePieces = state.panel == MakerPanel::TileDecorations;
    UiControlId nextId = firstDecorationControlId;
    const auto control = [&](std::string_view label, MakerMeshDecorationAction action,
                             Tone tone = Tone::Normal, bool enabled = true,
                             std::optional<Vec3> swatch = {}) {
        const auto id = nextId++;
        actions.emplace_back(id, MakerViewAction { .command = MakerCommand::MeshDecoration, .mesh = action });
        return UiPropertyInspector::Action { id, label, tone, enabled, swatch };
    };
    if (!tilePieces) {
        inspector.action(
            control(tr(MakerText::BrowseMeshes), { Command::BrowseModels }));
        if (!panel.model.empty()) {
            const auto label = panel.placing
                ? tr(MakerText::StopPlacing)
                : trf(inspector.frameArena(), MakerText::PlaceModel, { { "name", panel.model } });
            inspector.action(control(label, { Command::TogglePlacement }, panel.placing ? Tone::Accent : Tone::Normal));
            if (panel.placing) inspector.note(panel.model);
        }
    }

    const auto editableName = [&](const Puzzle::Decoration& decoration) -> std::optional<std::string_view> {
        const float layer = static_cast<float>(state.layer);
        if (state.layerLocked && (decoration.position.z < layer || decoration.position.z >= layer + 1.0f))
            return std::nullopt;
        const auto brush = TileDecorations::brushForModel(decoration.model);
        if (brush.has_value() != tilePieces) return std::nullopt;
        if (!brush) return decoration.model;
        if (TileDecorations::isFencePost(decoration.model))
            return tr(MakerText::FencePost);
        if (brush->style == TileDecorations::Style::Fence)
            return tr(MakerText::FenceSlats);
        return TileDecorations::styleLabel(brush->style);
    };
    const auto* selected = panel.selected && *panel.selected < panel.decorations.size()
        ? &panel.decorations[*panel.selected] : nullptr;
    if (const auto selectedName =
            selected ? editableName(*selected) : std::nullopt) {
        inspector.heading(*selectedName);
        const auto modeButton = [&](std::string_view label, Mode mode) {
            return control(label, { .command = Command::SetGizmo, .gizmo = mode },
                panel.gizmo == mode ? Tone::Accent : Tone::Normal);
        };
        inspector.actionRow(
            std::array { modeButton(tr(MakerText::Move), Mode::Translate),
                         modeButton(tr(MakerText::Rotate), Mode::Rotate),
                         modeButton(tr(MakerText::Scale), Mode::Scale) });
        const auto fieldRow = [&](std::string_view label, Field field, float step) {
            const auto& info = makerMeshFieldInfo(field);
            const float value = makerMeshFieldValue(*selected, field);
            char formatted[32];
            std::snprintf(formatted, sizeof(formatted), "%.5g", static_cast<double>(value));
            const auto caption = joinText(inspector.frameArena(), { label, "  ", formatted });
            inspector.stepperRow(
                control("-", { .command = Command::SetValue, .field = field, .value = std::clamp(value - step, info.minimum, info.maximum) },
                    Tone::Normal, value > info.minimum),
                control(caption, { .command = Command::EditValue, .field = field }),
                control("+", { .command = Command::SetValue, .field = field, .value = std::clamp(value + step, info.minimum, info.maximum) },
                    Tone::Normal, value < info.maximum));
        };
        if (panel.gizmo == Mode::Scale) {
            inspector.action(control(
                panel.lockScale ? tr(MakerText::UnlockScaleAxes)
                                : tr(MakerText::LockScaleAxes),
                { Command::ToggleScaleLock },
                panel.lockScale ? Tone::Accent : Tone::Normal));
            fieldRow("X", Field::ScaleX, 0.05f);
            fieldRow("Y", Field::ScaleY, 0.05f);
            fieldRow("Z", Field::ScaleZ, 0.05f);
        } else if (panel.gizmo == Mode::Rotate) {
            fieldRow(tr(MakerText::XDeg), Field::RotationX, 5);
            fieldRow(tr(MakerText::YDeg), Field::RotationY, 5);
            fieldRow(tr(MakerText::ZDeg), Field::RotationZ, 5);
        } else {
            fieldRow("X", Field::PositionX, 0.1f);
            fieldRow("Y", Field::PositionY, 0.1f);
            fieldRow("Z", Field::PositionZ, 0.1f);
        }
        inspector.action(control(
            tr(MakerText::ResetTransform), { Command::ResetTransform }));
        inspector.actionRow(std::array {
            control(tr(MakerText::Duplicate), { Command::Duplicate }),
            control(
                tr(CommonText::Delete), { Command::Delete }, Tone::Danger) });
        inspector.heading(tr(MakerText::PointLight));
        inspector.action(control(
            selected->pointLight ? tr(MakerText::DetachLight)
                                 : tr(MakerText::AttachPointLight),
            { Command::ToggleLight }));
        if (const auto& light = selected->pointLight) {
            inspector.action(control(
                tr(MakerText::LightColor),
                { Command::EditLightColor },
                Tone::Normal,
                true,
                light->color));
            fieldRow(tr(MakerText::Intensity), Field::Intensity, 0.1f);
            fieldRow(tr(MakerText::Range), Field::Range, 0.25f);
            inspector.heading(tr(MakerText::LocalOffset));
            fieldRow("X", Field::OffsetX, 0.1f);
            fieldRow("Y", Field::OffsetY, 0.1f);
            fieldRow("Z", Field::OffsetZ, 0.1f);
            inspector.action(control(
                light->castsShadows ? tr(MakerText::DisableShadows)
                                    : tr(MakerText::CastShadows),
                { Command::ToggleShadows },
                light->castsShadows ? Tone::Accent : Tone::Normal));
            if (light->castsShadows) {
                fieldRow(tr(MakerText::ShadowBias), Field::ShadowBias, 0.001f);
                fieldRow(tr(MakerText::Opacity), Field::ShadowOpacity, 0.05f);
            }
            inspector.note(
                trf(inspector.frameArena(), MakerText::PointLightLimit,
                    { { "count", RenderFrameData::pointLightCapacity } }));
        }
    }

    inspector.heading(
        tilePieces ? tr(MakerText::PlacedPieces) : tr(MakerText::PlacedMeshes));
    bool hasEntries = false;
    for (std::size_t i = 0; i < panel.decorations.size(); ++i) {
        const auto& decoration = panel.decorations[i];
        const auto label = editableName(decoration);
        if (!label) continue;
        hasEntries = true;
        nextId = 512 + static_cast<UiControlId>(i);
        char position[64] = "";
        if (tilePieces) {
            std::snprintf(position, sizeof(position), "  (%.4g, %.4g, %.4g)",
                static_cast<double>(decoration.position.x), static_cast<double>(decoration.position.y),
                static_cast<double>(decoration.position.z));
        }
        const auto name = joinText(inspector.frameArena(), { i + 1, ". ", *label, position });
        inspector.action(control(name, { Command::Select, i }, panel.selected == i ? Tone::Accent : Tone::Normal,
            true, decoration.pointLight ? std::optional { decoration.pointLight->color } : std::nullopt));
    }
    if (!hasEntries) {
        inspector.note(
            tr(tilePieces
                   ? (state.layerLocked ? MakerText::NoTileDecorationsOnLayer
                                        : MakerText::NoTileDecorationsOnBoard)
                   : (state.layerLocked ? MakerText::NoMeshesOnLayer
                                        : MakerText::NoMeshesOnBoard)));
    }
}

MakerViewAction drawMakerDetailsPanel(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const MakerViewInput& input,
    std::span<const ToolbarControl> toolbar,
    UiControlId& focus,
    UiScroll& scroll)
{
    constexpr UiControlId firstValueRow = 100;
    const bool layers = state.panel == MakerPanel::Layers;
    const bool level = state.panel == MakerPanel::LevelProperties;
    const bool groundPaint = state.panel == MakerPanel::GroundPaint;
    const bool meshes = state.panel == MakerPanel::MeshDecorations;
    const bool tilePieces = state.panel == MakerPanel::TileDecorations;
    const float scale = layout.scale;
    const Vec2 start = layout.palette.position + Vec2 { 10.0f, 40.0f } * scale;
    const float width = std::max(0.0f, layout.palette.size.x / scale - 29.0f);
    const UiRect viewport {
        start,
        { width * scale, std::max(0.0f, layout.palette.size.y - 43.0f * scale) }
    };
    const auto mode = std::ranges::find(
        toolbar, MakerCommand::ToggleOverworldMode, &ToolbarControl::command);
    const float headerWidth = mode->bounds.position.x - start.x - 6.0f * scale;
    const std::string_view title = layers ? tr(MakerText::Layers)
        : groundPaint                     ? tr(MakerText::GroundPaint)
        : meshes                          ? tr(MakerText::MeshDecorations)
        : tilePieces                      ? tr(MakerText::TileDecorations)
        : level                           ? tr(MakerText::LevelProperties)
                                          : tr(MakerText::TileProperties);
    ui.pushClip(layout.palette);
    drawFittedHeading(
        ui,
        layout.palette.position + Vec2 { 10.0f, 10.0f } * scale,
        title,
        ink,
        22.0f * scale,
        headerWidth);
    ui.divider(
        { layout.palette.position + Vec2 { 10.0f, 32.0f } * scale,
          { std::max(0.0f, layout.palette.size.x - 20.0f * scale), scale } });
    ui.popClip();

    UiPropertyInspector inspector(ui, viewport, scale, scroll);
    PanelActions actions(ui.frameArena());
    auto sliderBrush = state.groundPaint.brush;
    auto sliderLighting = state.levelPanel.lighting;
    auto sliderWater = state.levelPanel.water.value_or(BoardWater {});
    using Tone = uiControls::ButtonTone;
    const auto makeAction =
        [&](std::string_view label,
            MakerViewAction action,
            bool enabled = true,
            Tone tone = Tone::Normal) -> UiPropertyInspector::Action {
        const auto id = action.layer ? firstValueRow + *action.layer : commandId(action.command);
        actions.emplace_back(id, action);
        return { id, label, tone, enabled };
    };
    const auto button = [&](std::string_view label,
                            MakerViewAction action,
                            bool enabled = true,
                            Tone tone = Tone::Normal) {
        inspector.action(makeAction(label, action, enabled, tone));
    };
    if (meshes || tilePieces) {
        appendDecorationControls(inspector, state, actions);
    } else if (groundPaint) {
        appendGroundPaintControls(inspector, state, sliderBrush, actions);
    } else if (layers) {
        if (state.overworld)
            inspector.note(tr(MakerText::LayerChangesApplyToTheWhole));
        inspector.actionRow(std::array {
            makeAction(
                tr(MakerText::AddAbove),
                { .command = MakerCommand::AddLayerAbove },
                state.layerPanel.canAdd),
            makeAction(
                tr(MakerText::AddBelow),
                { .command = MakerCommand::AddLayerBelow },
                state.layerPanel.canAdd),
        });
        const bool waterHere = state.layerPanel.waterLayer == state.layer;
        button(
            waterHere                         ? tr(MakerText::ClearWaterLayer)
                : state.layerPanel.waterLayer ? tr(MakerText::MoveWaterHere)
                                              : tr(MakerText::SetWaterLayer),
            { .command = MakerCommand::ToggleWaterLayer },
            state.layerPanel.canSetWater,
            waterHere ? Tone::Accent : Tone::Normal);
        button(
            state.layerLocked ? tr(MakerText::ShowAllLayers)
                              : tr(MakerText::ShowOnlyThisLayer),
            { .command = MakerCommand::ToggleLayerLock },
            true,
            state.layerLocked ? Tone::Accent : Tone::Normal);
        button(
            state.showDebugView ? tr(MakerText::HideDebugView)
                                : tr(MakerText::ShowDebugView),
            { .command = MakerCommand::ToggleDebugView },
            true,
            state.showDebugView ? Tone::Accent : Tone::Normal);
        button(
            tr(MakerText::DeleteLayerTitle),
            { .command = MakerCommand::DeleteLayer },
            state.layerPanel.canDelete,
            Tone::Danger);
        for (uint32_t layer = state.layerCount; layer > 0; --layer) {
            const auto label =
                trf(ui.frameArena(), state.layerPanel.waterLayer == layer - 1
                        ? MakerText::LayerNumberWater
                        : MakerText::LayerNumber,
                    { { "number", layer } });
            button(
                label,
                { .command = MakerCommand::SelectLayer, .layer = layer - 1 },
                true,
                state.layer == layer - 1 ? Tone::Accent : Tone::Normal);
        }
    } else if (level) {
        appendLevelTypeControls(inspector, state.levelPanel, actions);
        if (state.levelPanel.levelType == LevelType::Floating)
            appendIslandBiomeControls(inspector, state.levelPanel, actions);
        appendBoardLightingControls(
            inspector, state.levelPanel, sliderLighting, actions);
        if (state.levelPanel.water)
            appendBoardWaterControls(
                inspector, state.levelPanel, sliderWater, actions);
    } else {
        appendTileProperties(inspector, state, input, actions);
    }

    ArenaArray<UiControlRegion> regions(ui.frameArena(), toolbar.size());
    for (const auto& control : toolbar)
        regions.push_back(
            { commandId(control.command), control.bounds, control.enabled });
    const auto interaction = inspector.resolve(
        layers ? "Maker Layers" : groundPaint ? "Maker Ground Paint" : meshes ? "Maker Mesh Decorations" :
            tilePieces ? "Maker Tile Decorations" : level ? "Maker Level Properties" : "Maker Tile Properties",
        layers ? "maker.layers.scroll" : groundPaint ? "maker.ground.scroll" : meshes ? "maker.meshes.scroll" :
            tilePieces ? "maker.tileDecorations.scroll" : level ? "maker.levelProperties.scroll" : "maker.tileProperties.scroll",
        regions,
        focus,
        {
            .navigation = input.navigation,
            .wheelY = input.wheelY,
            .wheelPosition = input.wheelPosition,
            .interactive = input.interactive,
        });
    MakerViewAction result {
        .command = drawToolbar(ui, layout, state, toolbar, interaction, true)
    };
    if (const auto activated = inspector.draw(interaction)) {
        const auto action = std::ranges::find(
            actions,
            activated,
            &std::pair<UiControlId, MakerViewAction>::first);
        if (action != actions.end()) result = action->second;
    }
    if (sliderBrush.radiusTiles != state.groundPaint.brush.radiusTiles ||
        sliderBrush.hardness != state.groundPaint.brush.hardness ||
        sliderBrush.opacity != state.groundPaint.brush.opacity)
        result = { .command = MakerCommand::GroundPaint,
            .ground = { .command = MakerGroundPaintAction::Command::SetBrush, .brush = sliderBrush } };
    const auto& levelPanel = state.levelPanel;
    if (sliderLighting != levelPanel.lighting) {
        auto& angles = sliderLighting;
        if (angles.sunAzimuthDegrees != levelPanel.lighting.sunAzimuthDegrees)
            angles.sunAzimuthDegrees = roundedToStep(angles.sunAzimuthDegrees, 1.0f,
                config::minimumSunAzimuthDegrees, config::maximumSunAzimuthDegrees);
        if (angles.sunTiltDegrees != levelPanel.lighting.sunTiltDegrees)
            angles.sunTiltDegrees = roundedToStep(angles.sunTiltDegrees, 1.0f,
                config::minimumSunTiltDegrees, config::maximumSunTiltDegrees);
        result = { .command = MakerCommand::SetLighting, .lighting = sliderLighting,
            .sliding = ui.mouseDown() };
    } else if (levelPanel.water && sliderWater != *levelPanel.water) {
        const auto round = [](float& value, float previous, float minimum, float maximum) {
            if (value != previous) value = roundedToStep(value, 0.01f, minimum, maximum);
        };
        round(sliderWater.clarity, levelPanel.water->clarity,
            BoardWater::minimumClarity, BoardWater::maximumClarity);
        round(sliderWater.depth, levelPanel.water->depth, 0.0f, 1.0f);
        round(sliderWater.color.x, levelPanel.water->color.x, 0.0f, 1.0f);
        round(sliderWater.color.y, levelPanel.water->color.y, 0.0f, 1.0f);
        round(sliderWater.color.z, levelPanel.water->color.z, 0.0f, 1.0f);
        result = { .command = MakerCommand::SetWaterLook, .water = sliderWater,
            .sliding = ui.mouseDown() };
    }
    if (input.interactive && state.panel == MakerPanel::TileProperties && !state.linkMarkers.empty()) {
        drawLinkOverlay(
            ui,
            state.linkViewport.value_or(layout.board),
            scale,
            state.linkLines,
            state.linkMarkers);
    }
    return result;
}

MakerViewAction drawMakerProblemsPanel(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const MakerViewInput& input,
    std::span<const ToolbarControl> toolbar,
    UiControlId& focus,
    UiScroll& scroll)
{
    constexpr UiControlId firstProblemId = 100;
    constexpr float rowHeight = 64.0f;
    constexpr float rowGap = 5.0f;
    constexpr float rowStride = rowHeight + rowGap;
    const float scale = layout.scale;
    const Vec2 start = layout.palette.position + Vec2 { 10.0f, 40.0f } * scale;
    const UiRect list { start,
                        { std::max(0.0f, layout.palette.size.x - 29.0f * scale),
                          std::max(
                              0.0f, layout.palette.size.y - 43.0f * scale) } };
    const auto mode = std::ranges::find(
        toolbar, MakerCommand::ToggleOverworldMode, &ToolbarControl::command);
    const float headerWidth =
        std::max(0.0f, mode->bounds.position.x - start.x - 6.0f * scale);
    const auto count = state.problems.size();
    const auto title = count == 0
        ? tr(MakerText::Problems)
        : trf(ui.frameArena(), MakerText::ProblemsCount, { { "count", count } });
    ui.pushClip(layout.palette);
    drawFittedHeading(
        ui,
        layout.palette.position + Vec2 { 10.0f, 10.0f } * scale,
        title,
        ink,
        22.0f * scale,
        headerWidth);
    ui.divider(
        { layout.palette.position + Vec2 { 10.0f, 32.0f } * scale,
          { std::max(0.0f, layout.palette.size.x - 20.0f * scale), scale } });
    ui.popClip();

    const float listHeight = list.size.y / scale;
    scroll.setExtents(
        listHeight,
        std::max(0.0f, static_cast<float>(count) * rowStride - rowGap));
    UiNavigation navigation = input.navigation;
    if (input.interactive) {
        scroll.scrollWheel(ui, list, input.wheelY, input.wheelPosition);
        if (count != 0 && list.size.x > 0.0f && list.size.y > 0.0f &&
            navigation.previous != navigation.next &&
            !ui.mousePressPosition() && !ui.mouseDown()) {
            const auto enabled = [](const ToolbarControl& control) {
                return control.enabled && control.bounds.size.x > 0.0f &&
                    control.bounds.size.y > 0.0f;
            };
            std::optional<std::size_t> target;
            if (focus >= firstProblemId && focus - firstProblemId < count) {
                const auto row =
                    static_cast<std::size_t>(focus - firstProblemId);
                if (navigation.next && row + 1 < count) target = row + 1;
                if (navigation.previous && row > 0) target = row - 1;
            } else if (navigation.next) {
                const auto last =
                    std::find_if(toolbar.rbegin(), toolbar.rend(), enabled);
                if (last != toolbar.rend() && focus == commandId(last->command))
                    target = 0;
            } else {
                const auto first = std::ranges::find_if(toolbar, enabled);
                if (first != toolbar.end() &&
                    focus == commandId(first->command))
                    target = count - 1;
            }
            if (target) {
                focus = firstProblemId + *target;
                const float rowTop = static_cast<float>(*target) * rowStride;
                scroll.reveal(rowTop, rowTop + rowHeight);
                navigation.previous = navigation.next = false;
            }
        }
        scroll.drawScrollbar(
            ui,
            "maker.problems.scroll",
            {
                { list.position.x + list.size.x + 5.0f * scale,
                  list.position.y },
                { 6.0f * scale, list.size.y },
            });
    }
    const auto firstVisible =
        std::min(count, static_cast<std::size_t>(scroll.offset() / rowStride));
    const auto endVisible = std::min(
        count,
        static_cast<std::size_t>(
            std::ceil((scroll.offset() + listHeight) / rowStride)));
    const auto rowBounds = [&](std::size_t index) -> UiRect {
        return { start +
                     Vec2 { 0.0f,
                            (static_cast<float>(index) * rowStride -
                             scroll.offset()) *
                                scale },
                 { list.size.x, rowHeight * scale } };
    };
    UiInteraction interaction;
    if (input.interactive) {
        ArenaArray<UiControlRegion> regions(ui.frameArena(), toolbar.size() + endVisible - firstVisible);
        for (const auto& control : toolbar) {
            regions.push_back({ commandId(control.command),
                                control.bounds,
                                control.enabled });
        }
        ui.pushClip(list);
        for (std::size_t index = firstVisible; index < endVisible; ++index) {
            regions.push_back(
                { firstProblemId + index, ui.visibleRect(rowBounds(index)) });
        }
        ui.popClip();
        interaction =
            ui.resolveControls("Maker Problems", regions, focus, navigation);
        focus = interaction.focused;
    }

    MakerViewAction result {
        .command = drawToolbar(ui, layout, state, toolbar, interaction, true)
    };
    ui.pushClip(list);
    if (count == 0)
        ui.text(start, tr(MakerText::NoProblemsFound), mutedInk, 14.0f * scale);
    for (std::size_t index = firstVisible; index < endVisible; ++index) {
        const UiRect row = rowBounds(index);
        const float textWidth = row.size.x - 16.0f * scale;
        if (textWidth <= 0.0f || ui.visibleRect(row).size.y <= 0.0f) continue;
        const UiControlId id = firstProblemId + index;
        if (uiControls::button(ui, interaction, id, row, "", uiControls::ButtonTone::Normal, scale)) {
            result = { .command = MakerCommand::JumpToProblem,
                       .problem = index };
        }
        const auto& problem = state.problems[index];
        const float textSize = 14.0f * scale;
        const auto& lines = ui.wrapText(problem.message, textWidth, textSize);
        ui.pushClip(row);
        for (std::size_t line = 0;
             line < std::min<std::size_t>(2, lines.size());
             ++line) {
            const std::string_view label = line == 1 && lines.size() > 2
                ? joinText(ui.frameArena(), { lines[line], "\xe2\x80\xa6" })
                : std::string_view(lines[line]);
            ui.text(
                row.position +
                    Vec2 { 8.0f, 7.0f + static_cast<float>(line) * 17.0f } *
                        scale,
                label,
                interaction.focused == id
                    ? uiControls::buttonInk(
                          uiControls::ButtonTone::Normal, true)
                    : errorInk,
                fitLabel(ui, label, textSize, textWidth));
        }
        std::string_view location = problem.screen
            ? trf(ui.frameArena(), MakerText::ScreenNumber, { { "number", *problem.screen } })
            : tr(MakerText::Board);
        if (problem.cell) {
            location =
                trf(ui.frameArena(), MakerText::ProblemLocation,
                    { { "place", location },
                      { "x", problem.cell->x },
                      { "y", problem.cell->y },
                      { "layer", problem.cell->z + 1 } });
        }
        ui.text(
            row.position + Vec2 { 8.0f, 44.0f } * scale,
            location,
            interaction.focused == id
                ? uiControls::buttonInk(uiControls::ButtonTone::Normal, true)
                : mutedInk,
            fitLabel(ui, location, 13.0f * scale, textWidth));
        ui.popClip();
    }
    ui.popClip();
    return result;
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

MakerLayout MakerView::layout(Vec2 viewport, float scale)
{
    if (!std::isfinite(scale) || scale <= 0.0f) {
        scale = 1.0f;
    }
    const float width = std::max(0.0f, viewport.x / scale);
    const float height = std::max(0.0f, viewport.y / scale);
    const float toolbar = std::min(
        height,
        width >= wideToolbarWidth ? wideToolbarHeight : compactToolbarHeight);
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
    };
}

MakerLayout MakerView::playtestLayout(Vec2 viewport, float scale)
{
    if (!std::isfinite(scale) || scale <= 0.0f) {
        scale = 1.0f;
    }
    const float width = std::max(0.0f, viewport.x);
    const float height = std::max(0.0f, viewport.y);
    const float toolbar = std::min(height, wideToolbarHeight * scale);
    return {
        .toolbar = { {}, { width, toolbar } },
        .board = { { 0.0f, toolbar }, { width, height - toolbar } },
        .scale = scale,
    };
}

bool MakerView::focusTileSearch()
{
    if (searchHitBounds_.size.x <= 0.0f || searchHitBounds_.size.y <= 0.0f) {
        return false;
    }
    searchFocused_ = true;
    searchEdit_.selectAll();
    return true;
}

bool MakerView::handleTileSearchPress(
    UiContext& ui,
    Vec2 position,
    bool extendSelection)
{
    if (searchHitBounds_.size.x <= 0.0f || searchHitBounds_.size.y <= 0.0f) {
        return false;
    }
    // Use the last drawn field so the rest of this event batch reaches the
    // correct text input target.
    searchPressHandled_ = true;
    if (ui.contains(searchHitBounds_, position)) {
        searchFocused_ = true;
        searchField_.placeCaret(
            ui,
            searchBounds_,
            searchEdit_,
            searchTextSize_,
            position,
            extendSelection);
        return true;
    }
    const bool wasFocused = searchFocused_;
    blurTileSearch();
    return wasFocused;
}

void MakerView::blurTileSearch()
{
    searchFocused_ = false;
    searchEdit_.clearComposition();
}

void MakerView::drawPaletteHeader(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewInput& input,
    bool guideOnly)
{
    const float scale = layout.scale;
    ui.pushClip(layout.palette);
    const float titleWidth = tileGuideButton(layout).position.x - layout.palette.position.x - 14.0f * scale;
    const float titleSize = fitLabel(
        ui,
        tr(MakerText::Tiles),
        23.0f * scale,
        titleWidth,
        TextLayoutPurpose::Heading);
    ui.heading(
        layout.palette.position +
            Vec2 { 10.0f * scale, 23.0f * scale - titleSize * 0.56f },
        tr(MakerText::Tiles),
        ink,
        titleSize);
    if (!guideOnly) {
        ui.divider(
            { layout.palette.position + Vec2 { 10.0f, paletteHeaderHeight } * scale,
              { std::max(0.0f, layout.palette.size.x - 20.0f * scale), scale } });
    }
    searchBounds_ = {
        layout.palette.position + Vec2 { 10.0f, searchTop } * scale,
        { std::max(0.0f, layout.palette.size.x - 20.0f * scale),
          searchHeight * scale },
    };
    searchHitBounds_ = guideOnly ? UiRect {} : ui.visibleRect(searchBounds_);
    searchTextSize_ = 16.0f * scale;
    const bool pressHandled = std::exchange(searchPressHandled_, false);
    if (searchHitBounds_.size.x <= 0.0f || searchHitBounds_.size.y <= 0.0f) {
        blurTileSearch();
        textCaret_ = {};
    } else {
        if (const auto press = ui.mousePressPosition();
            press && !pressHandled && input.interactive) {
            if (ui.contains(searchHitBounds_, *press)) {
                searchFocused_ = true;
            } else {
                blurTileSearch();
            }
        }
        textCaret_ =
            searchField_
                .draw(
                    ui,
                    "maker.palette.search",
                    searchBounds_,
                    searchEdit_,
                    {
                        .focused = searchFocused_ && input.interactive,
                        .enabled = input.interactive,
                        .extendSelection = input.extendTextSelection,
                        .pressAlreadyHandled = pressHandled,
                        .placeholder = tr(MakerText::SearchPaletteCtrlF),
                        .textSize = searchTextSize_,
                    })
                .caret;
    }
    ui.popClip();
}

bool MakerView::closeToolbarOverflow()
{
    return std::exchange(toolbarOverflowOpen_, false);
}

bool MakerView::closeVariationMenu()
{
    const bool open = variationMenuOpen();
    variationTile_.reset();
    variationDecoration_.reset();
    variationFocus_ = 0;
    return open;
}

MakerViewAction MakerView::drawVariationMenu(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const MakerViewInput& input)
{
    struct Option {
        UiRect bounds;
        std::optional<TileType> tile;
        std::optional<TileDecorations::Brush> decoration;
        std::optional<bool> randomVariation;
        std::optional<Vec4> color;
        std::string_view label;
        bool selected = false;
        bool orientation = false;
        std::optional<GroundRock> rock {};
        // Picks the tint alone, so it shows only that.
        bool tint = false;
        bool mixTint = false;
        bool everywhere = false;
    };
    const bool decorating = variationDecoration_.has_value();
    // A fence follows its wall and an underwater piece fills its tile, so
    // neither has a layout to choose.
    const bool oneLayout = variationDecoration_ &&
        (*variationDecoration_ == TileDecorations::Style::Fence ||
         TileDecorations::isUnderwater(*variationDecoration_));
    const TileType current =
        variationTile_ && selectedTile(*variationTile_, state.brush)
        ? state.brush
        : variationTile_.value_or(state.brush);
    const bool beam = !decorating && tileTypeIsBeamEmitter(current);
    const auto beamSwatches = makerPaletteVariants::beamSwatches(current);
    const float wantedWidth = beam
        ? std::max(
              274.0f,
              32.0f + static_cast<float>(beamSwatches.size() - 1) * 48.0f +
                  40.0f)
        : 274.0f;
    const float scale = std::min(layout.scale, layout.toolbar.size.x / (wantedWidth + 16.0f));
    if (scale <= 0.0f) return {};
    const float cell = 42.0f * scale;
    const float pitch = 50.0f * scale;
    const float inset = 16.0f * scale;
    const float width = wantedWidth * scale;
    const auto variants = decorating
        ? std::span<const TileType> {}
        : makerPaletteVariants::tileVariants(current);
    const bool randomMeshes = !decorating &&
        makerPaletteVariants::supportsRandomTileVariation(current);
    const std::size_t variantRows =
        (variants.size() + (randomMeshes ? 1U : 0U) + 3) / 4;
    // Ground and cliffs choose their rock first. Its baked sets have no mesh
    // variations, and Classic no tint, so each shows only what it can vary.
    const bool rocky = !decorating && tileTypeHasSplatTop(current);
    const bool classicRock = state.groundRock.body == GroundBodySet::Classic;
    const float meshTop = rocky ? 156.0f : 42.0f;
    const float everywhereTop = classicRock
        ? meshTop + 24.0f + static_cast<float>(variantRows) * 50.0f : 214.0f;
    const float wantedHeight = rocky ? (everywhereTop + 60.0f) * scale
        : decorating ? (oneLayout ? 126.0f : 194.0f) * scale
        : beam                            ? 126.0f * scale
               : (94.0f + static_cast<float>(variantRows) * 50.0f) * scale;
    const float viewportHeight = layout.footer.position.y;
    const float height = std::min(
        wantedHeight,
        std::max(
            100.0f * scale,
            viewportHeight - layout.toolbar.size.y - 16.0f * scale));
    const UiRect panel {
        { std::clamp(
              variationAnchor_.position.x + variationAnchor_.size.x +
                  8.0f * scale,
              8.0f * scale,
              std::max(
                  8.0f * scale, layout.toolbar.size.x - width - 8.0f * scale)),
          std::clamp(
              variationAnchor_.position.y - 10.0f * scale,
              layout.toolbar.size.y + 8.0f * scale,
              std::max(
                  layout.toolbar.size.y + 8.0f * scale,
                  viewportHeight - height - 8.0f * scale)) },
        { width, height },
    };
    const UiRect close { panel.position +
                             Vec2 { width - 35.0f * scale, 10.0f * scale },
                         Vec2 { 25.0f, 25.0f } * scale };
    const auto press = ui.mousePressPosition();
    if (press && !ui.contains(panel, *press)) {
        const std::array regions { UiControlRegion {
            1, { {}, ui.drawData().viewportSize }, false, false } };
        (void)ui.resolveControls("Maker variations", regions, 0);
        closeVariationMenu();
        ui.cancelPointerInteraction();
        return {};
    }
    const UiContext::Popup popup(ui, UiPopup::MakerVariations);
    ui.panel(panel, UiPanelPattern::Diamonds);
    const auto title = decorating
        ? TileDecorations::styleLabel(*variationDecoration_)
        : makerPaletteVariants::tileFamilyLabel(current);
    drawFittedHeading(
        ui,
        panel.position + Vec2 { 16, 13 } * scale,
        title,
        ink,
        17.0f * scale,
        width - 62.0f * scale);
    const UiRect content { panel.position + Vec2 { 8, 42 } * scale,
                           { width - 16.0f * scale,
                             std::max(0.0f, height - 68.0f * scale) } };
    ArenaVector<std::pair<float, std::string_view>> sectionLabels(ui.frameArena(), 4);
    ArenaVector<Option> options(ui.frameArena(), std::max<std::size_t>(24, variants.size() + 2));
    const auto bounds = [&](float y, std::size_t column) {
        return UiRect { panel.position +
                            Vec2 { inset + static_cast<float>(column) * pitch,
                                   y },
                        Vec2 { cell, cell } };
    };
    if (decorating) {
        auto brush = state.tileDecoration.value_or(TileDecorations::Brush {});
        brush.style = *variationDecoration_;
        if (!oneLayout) {
            sectionLabels.emplace_back(42.0f * scale, tr(MakerText::Layout));
            for (std::size_t layoutIndex = 0;
                 layoutIndex < TileDecorations::layouts.size();
                 ++layoutIndex) {
                auto choice = brush;
                choice.layout = TileDecorations::layouts[layoutIndex];
                options.push_back(
                    { .bounds = bounds(60.0f * scale, layoutIndex),
                      .decoration = choice,
                      .label = TileDecorations::layoutLabel(choice.layout),
                      .selected = choice.layout == brush.layout,
                      .orientation = true });
            }
        }
        const float y = (oneLayout ? 42.0f : 110.0f) * scale;
        sectionLabels.emplace_back(y, tr(MakerText::MeshVariation));
        for (uint8_t variant = 0; variant <= TileDecorations::variantCount;
             ++variant) {
            auto choice = brush;
            choice.variant = variant % TileDecorations::variantCount;
            choice.randomVariation = variant == TileDecorations::variantCount;
            options.push_back(
                { .bounds = { panel.position +
                                  Vec2 { inset +
                                             static_cast<float>(variant) *
                                                 48.0f * scale,
                                         y + 18.0f * scale },
                              Vec2 { 40, 40 } * scale },
                  .decoration = choice,
                  .label = choice.randomVariation
                      ? tr(MakerText::Random)
                      : trf(ui.frameArena(), MakerText::VariationNumber,
                            { { "number", variant + 1 } }),
                  .selected = choice.randomVariation
                      ? brush.randomVariation
                      : !brush.randomVariation && brush.variant == variant });
        }
    } else if (beam) {
        sectionLabels.emplace_back(42.0f * scale, tr(MakerText::Color));
        for (std::size_t index = 0; index < beamSwatches.size(); ++index) {
            const auto tile = beamSwatches[index];
            options.push_back(
                { .bounds = { panel.position +
                                  Vec2 { inset +
                                             static_cast<float>(index) * 48.0f *
                                                 scale,
                                         60.0f * scale },
                              Vec2 { 40, 40 } * scale },
                  .tile = tile,
                  .color = makerPaletteVariants::tileSwatchColor(tile),
                  .label = makerPaletteVariants::tileVariantLabel(tile),
                  .selected = tile == current });
        }
    } else {
        if (rocky) {
            sectionLabels.emplace_back(42.0f * scale, tr(MakerText::RockType));
            constexpr std::array rockNames { MakerText::RockClassic, MakerText::RockLedges,
                MakerText::RockCrags, MakerText::RockBoulders, MakerText::RockEarth };
            static_assert(rockNames.size() == groundBodySets.size());
            for (std::size_t index = 0; index < groundBodySets.size(); ++index) {
                const GroundRock rock { groundBodySets[index], state.groundRock.color };
                options.push_back({ .bounds = bounds(60.0f * scale, index), .tile = current,
                    .label = tr(rockNames[index]),
                    .selected = rock.body == state.groundRock.body, .rock = rock });
            }
            sectionLabels.emplace_back(112.0f * scale, tr(MakerText::RockTint));
        }
        if (rocky && classicRock) {
            sectionLabels.emplace_back(130.0f * scale, tr(MakerText::ClassicRockKeepsItsColors));
        } else if (rocky) {
            constexpr std::array tintNames { MakerText::TintSandstone, MakerText::TintLoam,
                MakerText::TintSlate, MakerText::TintFrost, MakerText::TintRedRock,
                MakerText::TintBasalt, MakerText::TintBeach, MakerText::TintMarble,
                MakerText::TintMossyStone, MakerText::TintDusk };
            static_assert(tintNames.size() == groundRockColors.size());
            const auto tintBounds = [&](std::size_t index) {
                return UiRect { panel.position +
                        Vec2 { inset + static_cast<float>(index % 6) * 42.0f * scale,
                            (130.0f + static_cast<float>(index / 6) * 40.0f) * scale },
                    Vec2 { 32.0f, 32.0f } * scale };
            };
            bool preset = false;
            for (std::size_t index = 0; index < groundRockColors.size(); ++index) {
                const Vec3 tint = groundRockColors[index].color;
                const Vec3 shown = ui::color::displayLinear(tint);
                const bool selected = PuzzleEditor::sameLinkColor(tint, state.groundRock.color);
                preset = preset || selected;
                options.push_back({ .bounds = tintBounds(index), .tile = current,
                    .color = Vec4 { shown.x, shown.y, shown.z, 1.0f },
                    .label = tr(tintNames[index]), .selected = selected,
                    .rock = GroundRock { state.groundRock.body, tint }, .tint = true });
            }
            const Vec3 own = ui::color::displayLinear(state.groundRock.color);
            options.push_back({ .bounds = tintBounds(groundRockColors.size()), .tile = current,
                .color = preset ? std::nullopt : std::optional(Vec4 { own.x, own.y, own.z, 1.0f }),
                .label = tr(MakerText::TintYourOwn), .selected = !preset,
                .tint = true, .mixTint = true });
        }
        if (!rocky || classicRock) sectionLabels.emplace_back(
            meshTop * scale,
            randomMeshes ? tr(MakerText::MeshVariation)
                         : tr(MakerText::Variation));
        for (std::size_t index = 0; (!rocky || classicRock) && index < variants.size(); ++index) {
            const auto tile = variants[index];
            options.push_back(
                { .bounds = bounds(
                      (meshTop + 18.0f + static_cast<float>(index / 4) * 50.0f) * scale,
                      index % 4),
                  .tile = tile,
                  .randomVariation =
                      randomMeshes ? std::optional { false } : std::nullopt,
                  .label = makerPaletteVariants::tileVariantLabel(tile),
                  .selected = tile == current &&
                      !(randomMeshes && state.randomTileVariation) });
        }
        if (randomMeshes && (!rocky || classicRock)) {
            options.push_back(
                { .bounds = bounds(
                      (meshTop + 18.0f +
                       static_cast<float>(variants.size() / 4) * 50.0f) *
                          scale,
                      variants.size() % 4),
                  .tile = current,
                  .randomVariation = true,
                  .label = tr(MakerText::Random),
                  .selected = state.randomTileVariation });
        }
        if (rocky) {
            options.push_back({ .bounds = { panel.position + Vec2 { inset, everywhereTop * scale },
                    { width - inset * 2, 28.0f * scale } },
                .tile = current,
                .label = trf(ui.frameArena(), MakerText::UseRockOnAllPlaced,
                    { { "tile", makerPaletteVariants::tileFamilyLabel(current) } }),
                .everywhere = true });
        }
    }
    variationScroll_.setExtents(
        content.size.y / scale, (wantedHeight - 68.0f * scale) / scale);
    variationScroll_.scrollWheel(ui, panel, input.wheelY, input.wheelPosition);
    UiNavigation navigation = input.navigation;
    if (!ui.mousePressPosition() && !ui.mouseDown() &&
        navigation.previous != navigation.next) {
        const std::size_t count = options.size() + 1;
        const std::size_t currentIndex = variationFocus_ >= 100
            ? std::min<std::size_t>(variationFocus_ - 99, options.size())
            : 0;
        const std::size_t next = navigation.next
            ? (currentIndex + 1) % count
            : (currentIndex + count - 1) % count;
        variationFocus_ = next == 0 ? 2 : 99 + next;
        if (next != 0) {
            const auto& target = options[next - 1].bounds;
            const float top = (target.position.y - content.position.y) / scale;
            variationScroll_.reveal(top, top + target.size.y / scale);
        }
        navigation.previous = navigation.next = false;
    }
    const float scroll = variationScroll_.offset() * scale;
    for (auto& option : options)
        option.bounds.position.y -= scroll;
    ui.pushClip(content);
    for (const auto& [top, label] : sectionLabels)
        ui.text(
            panel.position + Vec2 { inset, top - scroll },
            label,
            mutedInk,
            12.0f * scale);
    ui.popClip();
    variationScroll_.drawScrollbar(
        ui,
        "maker.variation.scroll",
        { { panel.position.x + width - 8.0f * scale, content.position.y },
          { 4.0f * scale, content.size.y } });
    ArenaArray<UiControlRegion> regions(ui.frameArena(), options.size() + 2);
    regions.push_back({ 1, { {}, ui.drawData().viewportSize }, false, false });
    regions.push_back({ 2, close });
    ui.pushClip(content);
    for (std::size_t index = 0; index < options.size(); ++index)
        regions.push_back(
            { 100 + index, ui.visibleRect(options[index].bounds) });
    ui.popClip();
    const auto interaction = ui.resolveControls(
        "Maker variations", regions, variationFocus_, navigation);
    variationFocus_ = interaction.focused;
    if (uiControls::button(ui, interaction, 2, close, "\xc3\x97",
            uiControls::ButtonTone::Normal, scale)) {
        closeVariationMenu();
        ui.cancelPointerInteraction();
        return {};
    }
    MakerViewAction result;
    std::string_view hint = tr(MakerText::RRotatesClickOutsideToClose);
    ui.pushClip(content);
    for (std::size_t index = 0; index < options.size(); ++index) {
        const auto& option = options[index];
        const auto id = 100 + index;
        const bool focused = interaction.focused == id;
        if (option.everywhere) {
            if (uiControls::button(ui, interaction, id, option.bounds, option.label,
                    uiControls::ButtonTone::Normal, scale * 0.54f)) {
                result.tile = option.tile;
                result.applyRockEverywhere = true;
                ui.cancelPointerInteraction();
            }
            continue;
        }
        const auto face = makerControls::choiceTile(
            ui, interaction, id, option.bounds, option.selected, focused, 0.65f * scale);
        const UiRect icon { option.bounds.position + Vec2 { 5, 5 } * scale,
                            option.bounds.size - Vec2 { 10, 10 } * scale };
        if (option.randomVariation.value_or(false)) {
            ui.centeredText(
                icon, tr(MakerText::Random), accentInk, 10.0f * scale);
        } else if (option.color) {
            ui.paperRect(icon, *option.color, UiPaper::Swatch, scale);
        } else if (option.mixTint) {
            ui.centeredText(icon, "+", face.ink, 18.0f * scale);
        } else if (option.rock) {
            // Classic is what the plain tile's picture shows.
            const auto texture = option.rock->body == GroundBodySet::Classic || !input.rockThumbnail
                ? noTexture : input.rockThumbnail(option.rock->body);
            const Vec3 tint = ui::color::displayLinear(option.rock->color);
            if (option.rock->body == GroundBodySet::Classic)
                drawTileThumbnail(ui, icon, makerPaletteVariants::tileFamily(current), 24.0f * scale, input);
            else if (!texture.isNone())
                ui.textureImage(icon, texture, { {}, { 1.0f, 1.0f } }, { tint.x, tint.y, tint.z, 1.0f });
            else
                ui.rect(icon, { tint.x, tint.y, tint.z, 1.0f });
        } else if (option.decoration && option.orientation) {
            makerPaletteVariants::drawDecorationOrientation(
                ui, icon, *option.decoration, option.selected);
        } else if (option.decoration) {
            ui.centeredText(
                icon,
                option.decoration->randomVariation
                    ? tr(MakerText::Random)
                    : joinText(ui.frameArena(), { option.decoration->variant + 1 }),
                face.ink,
                (option.decoration->randomVariation ? 11.0f : 21.0f) * scale);
        } else if (option.tile) {
            drawTileThumbnail(ui, icon, *option.tile, 24.0f * scale, input);
        }
        if (interaction.hovered == id || focused) hint = option.label;
        if (interaction.activated == id) {
            result.tile = option.tile;
            result.tileDecoration = option.decoration;
            result.randomTileVariation = option.randomVariation;
            result.groundRock = option.rock;
            result.editRockTint = option.mixTint;
            if (result.tile) variationTile_ = result.tile;
            ui.cancelPointerInteraction();
        }
    }
    ui.popClip();
    const UiRect hintBounds { panel.position +
                                  Vec2 { inset, height - 21.0f * scale },
                              { width - inset * 2, 16.0f * scale } };
    ui.centeredText(
        hintBounds,
        hint,
        mutedInk,
        fitLabel(ui, hint, 11.0f * scale, hintBounds.size.x));
    return result;
}

MakerViewAction MakerView::drawToolbarOverflow(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const MakerViewInput& input)
{
    std::array<ToolbarControl, toolbarControlCount> entries;
    std::size_t count = 0;
    const auto controls = toolbarControls(ui, layout, state);
    for (const auto& control : controls) {
        if (control.inOverflow) entries[count++] = control;
    }
    const auto rows = std::span(entries).first(count);
    const float scale = layout.scale;
    const float inset = 8.0f * scale;
    const float pitch = 36.0f * scale;
    const auto anchor = std::ranges::find(
                            controls,
                            MakerCommand::ToggleToolbarOverflow,
                            &ToolbarControl::command)
                            ->bounds;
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
    if (!ui.mouseDown() && !ui.mousePressPosition() &&
        navigation.previous != navigation.next) {
        const auto current =
            std::ranges::find_if(rows, [&](const ToolbarControl& row) {
                return row.enabled &&
                    commandId(row.command) == toolbarOverflowFocus_;
            });
        const auto enabled =
            std::ranges::find_if(rows, &ToolbarControl::enabled);
        if (enabled != rows.end()) {
            auto index = current == rows.end() ? enabled - rows.begin()
                                               : current - rows.begin();
            if (current != rows.end()) {
                const auto size = static_cast<std::ptrdiff_t>(rows.size());
                const auto direction = navigation.next ? 1 : -1;
                do {
                    index = (index + size + direction) % size;
                } while (!rows[static_cast<std::size_t>(index)].enabled);
            }
            toolbarOverflowFocus_ =
                commandId(rows[static_cast<std::size_t>(index)].command);
            const float top = static_cast<float>(index) * pitch / scale;
            toolbarOverflowScroll_.reveal(top, top + pitch / scale);
        }
        navigation.previous = navigation.next = false;
    }

    std::array<UiControlRegion, toolbarControlCount> regions;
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

MakerViewAction MakerView::draw(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const MakerViewInput& input)
{
    const UiContext::PlainStyle plain(ui);
    drawChrome(ui, layout);
    if (!input.interactive || state.panel != MakerPanel::Palette ||
        state.linkInspector)
        closeVariationMenu();
    const bool variationsWereOpen = variationMenuOpen();
    if (state.area.outline && !state.linkInspector) {
        drawAreaOutline(
            ui,
            state.linkViewport.value_or(layout.board),
            layout.scale,
            *state.area.outline);
    }
    if (!input.interactive ||
        layout.toolbar.size.x >= toolbarOverflowWidth * layout.scale)
        closeToolbarOverflow();
    MakerViewInput editorInput = input;
    editorInput.interactive =
        input.interactive && !toolbarOverflowOpen_ && !variationsWereOpen;
    if (editorInput.interactive && state.boardCursorOutline) {
        drawAreaOutline(
            ui,
            state.linkViewport.value_or(layout.board),
            layout.scale,
            *state.boardCursorOutline);
    }
    const MakerViewAction result =
        drawEditorControls(ui, layout, state, editorInput);
    if (editorInput.interactive && state.problemMarker) {
        const std::array markers { MakerLinkMarker {
            *state.problemMarker, errorInk, true } };
        drawLinkOverlay(
            ui,
            state.linkViewport.value_or(layout.board),
            layout.scale,
            {},
            markers);
    }
    const float scale = layout.scale;
    const float footerY = layout.footer.position.y + 7.0f * scale;
    const float footerInset = margin * scale;
    const float footerText = 15.0f * scale;
    const bool inspecting = isMakerPropertyPanel(state.panel);
    float leftWidth = 0.0f;
    if (state.overworld) {
        const float boundariesSpace = layout.toolbar.size.x >= toolbarOverflowWidth * scale
            ? (screenBoundariesWidth + 6.0f) * scale : 0.0f;
        const float screenLeft = (margin + 121.0f) * scale + boundariesSpace;
        const auto screenLabel =
            trf(ui.frameArena(), MakerText::ScreenCoordinates,
                { { "x", state.overworldScreen.x },
                  { "y", state.overworldScreen.y } });
        leftWidth = std::min(screenLeft + ui.measureText(screenLabel, footerText).x + footerInset,
            layout.footer.size.x * 0.43f + boundariesSpace);
        ui.pushClip({ { screenLeft, layout.footer.position.y },
                      { std::max(0.0f, leftWidth - screenLeft),
                        layout.footer.size.y } });
        ui.text(
            { screenLeft, footerY },
            screenLabel,
            accentInk,
            footerText);
        ui.popClip();
    } else if (state.status.empty() && !inspecting && state.panel != MakerPanel::GroundPaint &&
               !isMakerDecorationPanel(state.panel)) {
        std::string_view toolLabel = state.linkInspector
            ? tr(MakerText::Connect)
            : state.erasing
            ? (state.tileDecoration
                   ? tr(MakerText::EraseDecorations)
                   : tr(MakerText::Erase))
            : state.tileDecoration
            ? TileDecorations::styleLabel(state.tileDecoration->style)
            : makerTileGuide::brushName(state.brush, state.overworld);
        const uint32_t quarterTurns = state.tileDecoration
            ? state.tileDecoration->quarterTurns
            : state.quarterTurns;
        if (!state.linkInspector && !state.erasing && quarterTurns != 0) {
            toolLabel = joinText(ui.frameArena(), { toolLabel, "  ", quarterTurns * 90, "\xc2\xb0" });
        }
        if (state.randomTileVariation && !state.tileDecoration &&
            !state.linkInspector && !state.erasing)
            toolLabel = trf(ui.frameArena(), MakerText::ToolRandom, { { "tool", toolLabel } });
        leftWidth = std::min(210.0f * scale, layout.footer.size.x * 0.32f);
        ui.pushClip(
            { layout.footer.position, { leftWidth, layout.footer.size.y } });
        ui.text({ footerInset, footerY }, toolLabel, accentInk, footerText);
        ui.popClip();
    }
    std::string_view sessionLabel = state.draftName.empty()
        ? tr(MakerText::Untitled)
        : state.draftName;
    if (!state.campaignName.empty())
        sessionLabel = joinText(ui.frameArena(), { state.campaignName, " / ", sessionLabel });
    if (state.unsavedChanges) {
        sessionLabel =
            trf(ui.frameArena(), MakerText::SessionUnsaved, { { "name", sessionLabel } });
    }
    if (state.hovered) {
        sessionLabel = joinText(ui.frameArena(), { "X ", state.hovered->x, "  Y ",
            state.hovered->y, "  \xc2\xb7  ", sessionLabel });
    }
    const float sessionWidth = ui.measureText(sessionLabel, footerText).x;
    const float rightWidth = std::min({ sessionWidth + footerInset * 2.0f,
        layout.footer.size.x * 0.52f, layout.footer.size.x - leftWidth });
    const float statusWidth =
        std::max(0.0f, layout.footer.size.x - leftWidth - rightWidth);
    ui.pushClip({ { leftWidth, layout.footer.position.y },
                  { statusWidth, layout.footer.size.y } });
    const std::string_view defaultStatus = !state.boardCursorHint.empty()
        ? state.boardCursorHint
        : state.panel == MakerPanel::MeshDecorations
        ? (state.meshDecorations.placing
               ? tr(MakerText::ClickASurfaceToPlaceThe)
               : tr(MakerText::SelectAMeshToEditIts))
        : state.panel == MakerPanel::TileDecorations
        ? tr(MakerText::SelectAPlacedPieceOnThe)
        : state.panel == MakerPanel::GroundPaint
        ? (state.groundPaint.assigning
               ? tr(MakerText::DragToAssignTheSelectedMap)
               : state.groundPaint.paintingMask
               ? tr(MakerText::DragToPaintTheSelectedTexture)
               : tr(MakerText::ChooseAGroundPaintTool))
        : state.panel == MakerPanel::LevelProperties ? tr(MakerText::LevelPropertiesHint)
        : inspecting          ? tr(MakerText::ClickATileToInspectIts)
        : state.linkInspector ? tr(MakerText::ClickATileToInspectItsConnections)
        : state.area.mode == MakerAreaViewState::Mode::Rectangle
        ? tr(MakerText::DragARectangleOnTheActive)
        : state.area.mode == MakerAreaViewState::Mode::FloodFill
        ? tr(MakerText::ClickAConnectedRegionToFill)
        : state.area.mode == MakerAreaViewState::Mode::Paste
        ? tr(MakerText::ClickToPasteEscCancels)
        : state.erasing && state.tileDecoration
        ? tr(MakerText::DragToEraseDecorations)
        : state.erasing         ? tr(MakerText::DragToErase)
        : state.placingSelector ? tr(MakerText::ClickToPlaceAPuzzleSelector)
        : state.tileDecoration  ? tr(MakerText::DragToPaintDecorations)
        : state.overworld       ? tr(MakerText::PaintBeyondTheEdgeToAdd)
        : ui.measureText(tr(MakerText::DragToPaintRightClick), footerText).x <= statusWidth
        ? tr(MakerText::DragToPaintRightClick)
        : tr(MakerText::DragToPaint);
    ui.text(
        { std::max(leftWidth, footerInset), footerY },
        state.status.empty() ? defaultStatus : state.status,
        mutedInk,
        footerText);
    ui.popClip();
    ui.pushClip(
        { { layout.footer.size.x - rightWidth, layout.footer.position.y },
          { rightWidth, layout.footer.size.y } });
    ui.text(
        { layout.footer.size.x - footerInset - sessionWidth, footerY },
        sessionLabel,
        mutedInk,
        footerText);
    ui.popClip();
    if (variationsWereOpen) return drawVariationMenu(ui, layout, state, input);
    if (toolbarOverflowOpen_)
        return drawToolbarOverflow(ui, layout, state, input);
    if (result.command == MakerCommand::ToggleToolbarOverflow) {
        toolbarOverflowFocus_ = 0;
        toolbarOverflowScroll_ = {};
        toolbarOverflowOpen_ = true;
        blurTileSearch();
        searchHitBounds_ = {};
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
    auto layout = workspace;
    layout.palette.size.y = std::max(
        0.0f,
        layout.palette.size.y -
            (sidebarTabHeight + sidebarTabInset * 2.0f) * scale);
    const bool showSelectionActions = state.area.hasSelection &&
        (!state.area.mode ||
         state.area.mode == MakerAreaViewState::Mode::Rectangle);
    const float areaHeight = showSelectionActions
        ? 2.0f * (areaRowHeight + areaRowGap)
        : state.area.mode ? areaRowHeight + areaRowGap
                          : 0.0f;
    const float dt = ui.animationDeltaSeconds();
    const float reveal = advancePaletteSlide(tileGuideProgress_, tileGuideOpen_, dt);
    const float paletteListTop = listTop + areaHeight;
    const float available = layout.palette.size.y - (paletteListTop + 5.0f) * scale;
    const bool compactGuide = available < (compactGuideHeight + groupHeight + tileHeight) * scale;
    const bool guideOnly = compactGuide && reveal == 1.0f;
    auto controls = toolbarControls(ui, workspace, state, guideOnly);
    if (auto more = std::ranges::find(
            controls,
            MakerCommand::ToggleToolbarOverflow,
            &ToolbarControl::command);
        more != controls.end())
        more->accented = toolbarOverflowOpen_;
    ui.divider({ { workspace.palette.position.x,
                   workspace.palette.position.y + layout.palette.size.y },
                 { workspace.palette.size.x, scale } });
    float titleEnd = layout.toolbar.size.x;
    bool stackedTitle = false;
    for (const auto& control : controls) {
        if (control.command == MakerCommand::Campaigns &&
            control.bounds.size.x > 0.0f)
            stackedTitle = control.bounds.position.y > 14.0f * scale;
        if (control.bounds.size.x > 0.0f &&
            control.bounds.position.y == 14.0f * scale) {
            titleEnd = std::min(titleEnd, control.bounds.position.x);
        }
    }
    drawTitle(
        ui,
        layout,
        titleEnd,
        state.overworld
            ? (titleEnd >= 210.0f * scale ? tr(MakerText::OverworldMaker)
                                          : tr(MakerText::Overworld))
            : (titleEnd >= 210.0f * scale ? tr(MakerText::SokobanMaker)
                                          : tr(MakerText::Maker)),
        ink,
        stackedTitle);
    const auto selectedPiece = state.panel == MakerPanel::TileDecorations ? state.meshDecorations.selected : std::nullopt;
    if (selectedPiece && selectedPiece != inspectedTileDecoration_) {
        tileDecorationScroll_.reveal(0.0f, 0.0f);
        focus_ = firstDecorationControlId;
    }
    inspectedTileDecoration_ = selectedPiece;
    const auto selectedCell = state.panel == MakerPanel::TileProperties ? state.tilePanel.cell : std::nullopt;
    if (selectedCell != inspectedCell_ || (selectedCell && state.tilePanel.focus != inspectionFocus_)) {
        tilePropertyScroll_ = {};
        if (selectedCell) focus_ = firstPropertyControlId;
    }
    inspectedCell_ = selectedCell;
    inspectionFocus_ = state.tilePanel.focus;
    if (state.panel != MakerPanel::Palette || state.linkInspector) {
        blurTileSearch();
        searchHitBounds_ = {};
        textCaret_ = {};
        searchPressHandled_ = false;
        MakerViewAction action;
        if (state.panel == MakerPanel::Problems) {
            action = drawMakerProblemsPanel(
                ui, layout, state, input, controls, focus_, problemsScroll_);
            if (input.interactive && state.linkInspector) {
                drawLinkOverlay(
                    ui,
                    state.linkViewport.value_or(layout.board),
                    scale,
                    state.linkLines,
                    state.linkMarkers);
            }
        } else if (state.panel == MakerPanel::Palette) {
            action = drawLinkInspector(
                ui, layout, state, input, controls, focus_, linkScroll_);
        } else {
            action = drawMakerDetailsPanel(
                ui,
                layout,
                state,
                input,
                controls,
                focus_,
                state.panel == MakerPanel::GroundPaint ? groundPaintScroll_
                    : state.panel == MakerPanel::MeshDecorations ? meshDecorationScroll_
                    : state.panel == MakerPanel::TileDecorations ? tileDecorationScroll_
                    : state.panel == MakerPanel::Layers ? layerScroll_
                    : state.panel == MakerPanel::LevelProperties ? levelPropertyScroll_
                    : tilePropertyScroll_);
        }
        if (input.interactive && !state.placementHint.empty()) {
            drawPlacementHint(
                ui, layout.board, scale, state.placementHint, false);
        }
        return action;
    }
    const UiRect guideButton = tileGuideButton(layout);
    const float basicsHeight = (groupHeight + basics.size() * tileHeight) * scale;
    const float fullGuideHeight = compactGuide
        ? std::max(0.0f, layout.palette.size.y - (paletteHeaderHeight + 5.0f) * scale)
        : std::clamp(available - basicsHeight, compactGuideHeight * scale, guideHeight * scale);
    const float guideSize = fullGuideHeight * reveal;
    // The moving divider is the lower edge of the list and its hit regions.
    // On short windows it continues over the area tools and search field.
    const float guideTop = layout.palette.size.y - std::lerp(11.0f, 5.0f, reveal) * scale - guideSize;
    std::optional<UiRect> paletteClip;
    if (compactGuide && guideSize > 0.0f) {
        paletteClip = UiRect { layout.palette.position, { layout.palette.size.x, guideTop } };
        ui.pushClip(*paletteClip);
    }
    drawPaletteHeader(ui, layout, input, guideOnly);
    if (paletteClip) ui.popClip();
    const UiRect list {
        layout.palette.position + Vec2 { 10.0f, paletteListTop } * scale,
        { std::max(0.0f, layout.palette.size.x - 28.0f * scale),
          std::max(0.0f, guideTop - paletteListTop * scale) },
    };
    const UiRect scrollbar {
        { list.position.x + list.size.x + 5.0f * scale, list.position.y },
        { 6.0f * scale, list.size.y },
    };
    const auto& query = searchEdit_.text();
    const bool paletteChanged = renderedQuery_ != query || renderedOverworld_ != state.overworld;
    if (paletteChanged) {
        paletteScroll_ = {};
        renderedQuery_ = query;
        renderedOverworld_ = state.overworld;
        collapsedSearchSections_ = {};
    }
    const auto firstTerm = query.find_first_not_of(" \t");
    const bool searching = firstTerm != std::string::npos;
    const auto trimmedQuery = searching
        ? std::string_view(query).substr(firstTerm, query.find_last_not_of(" \t") - firstTerm + 1)
        : std::string_view {};
    const auto isExactLabel = [&](std::string_view label) {
        return std::ranges::equal(label, trimmedQuery,
            [](unsigned char left, unsigned char right) { return std::tolower(left) == std::tolower(right); });
    };
    const auto hasExactName = [&](TileType variant) {
        return isExactLabel(makerTileGuide::brushName(variant, state.overworld));
    };
    static_assert(std::tuple_size_v<PaletteSections> == groups.size());
    auto& collapsedSections =
        searching ? collapsedSearchSections_ : collapsedPaletteSections_;
    // Only a heading toggle should slide. A new search immediately restores
    // the requested list, including the saved state when clearing the query.
    std::array<PaletteBlock, groups.size()> blocks {};
    std::array<PaletteRow, paletteRowCapacity> rows;
    std::size_t rowCount = 0;
    float y = list.position.y;
    for (std::size_t index = 0; list.size.y > 0.0f && index < groups.size(); ++index) {
        if (!state.overworld && index == overworldSection) continue;
        auto& block = blocks[index];
        block.openness = 1.0f - advancePaletteSlide(
            paletteCollapseProgress_[index], collapsedSections[index], paletteChanged ? 0.0f : dt);
        const auto firstRow = rowCount;
        bool hasMatches = false;
        const auto appendRow = [&](UiControlId id,
                                    std::optional<TileType> tile,
                                    bool selector,
                                    std::optional<TileDecorations::Style>
                                        decoration = {},
                                    const PaletteTool* tool = nullptr) {
            if (!hasMatches) {
                rows[rowCount++] = { firstPaletteSectionId + index,
                                     { { list.position.x, y },
                                       { list.size.x, groupHeight * scale } },
                                     index,
                                     std::nullopt };
                y += groupHeight * scale;
                block.bounds = { { list.position.x, y }, { list.size.x, 0.0f } };
                hasMatches = true;
            }
            if (block.openness == 0.0f) return;
            rows[rowCount++] = {
                id,
                { { list.position.x, y }, { list.size.x, tileHeight * scale } },
                index,
                tile,
                selector,
                decoration,
                tool
            };
            y += tileHeight * scale;
        };
        const auto appendTile = [&](TileType tile) {
            if (state.overworld && tile == TileType::End) return;
            if (makerPaletteVariants::tileFamily(tile) != tile) return;
            const auto variants = makerPaletteVariants::tileVariants(tile);
            const bool selected = selectedTile(tile, state.brush);
            auto displayed = selected ? state.brush : tile;
            if (searching && !hasExactName(displayed)) {
                const auto exact = std::ranges::find_if(variants, hasExactName);
                if (exact != variants.end()) {
                    // A family such as Ground can share its name with its first variant.
                    if (!selected || !isExactLabel(makerPaletteVariants::tileFamilyLabel(tile))) {
                        displayed = *exact;
                    }
                } else {
                    const auto match = std::ranges::find_if(variants, [&](TileType variant) {
                        return makerTileGuide::matches(variant, groups[index].label, query, state.overworld);
                    });
                    if (match == variants.end()) return;
                    if (!selected) displayed = *match;
                }
            }
            appendRow(tileId(tile), displayed, false);
        };
        const auto tiles = state.overworld && index == charactersSection
            ? std::span<const TileType> { overworldCharacters }
            : groups[index].tiles;
        for (const auto tile : tiles) appendTile(tile);
        if (!state.overworld && index == objectsSection) {
            for (const auto tile : furnishings) appendTile(tile);
        }
        if (index == overworldSection) {
            const auto& entry = makerTileGuide::puzzleSelector();
            const std::array<std::string_view, 5> fields {
                makerTileGuide::puzzleSelectorName(),
                groups[index].label,
                entry.description,
                entry.placementHint,
                entry.aliases
            };
            if (!searching || matchesSearchTerms(fields, query))
                appendRow(selectorTileId, std::nullopt, true);
        }
        if (index == decorationsSection || index == underwaterSection) {
            for (std::size_t style = 0; style < TileDecorations::styles.size();
                 ++style) {
                const auto value = TileDecorations::styles[style];
                const auto* underwater = makerUnderwaterPalette::find(value);
                if ((underwater != nullptr) != (index == underwaterSection)) continue;
                const std::string_view aliases = underwater
                    ? underwater->aliases
                    : value == TileDecorations::Style::Fence
                    ? "fences railing barrier wood"
                    : value == TileDecorations::Style::LogRail
                    ? "log rail fence split rail paddock farm forest posts timber"
                    : value == TileDecorations::Style::Rope
                    ? "rope and post fence cord bollards beach dock harbour pier"
                    : value == TileDecorations::Style::Wattle
                    ? "wattle fence woven willow hurdle wicker marsh garden"
                    : value == TileDecorations::Style::IronRailing
                    ? "iron railing fence wrought metal spikes finials park town garden gate"
                    : value == TileDecorations::Style::SnowFence
                    ? "snow fence slat lath wire winter red drift"
                    : value == TileDecorations::Style::Leaves
                    ? "leaves fallen autumn litter foliage"
                    : value == TileDecorations::Style::Flowers
                    ? "flowers wildflowers meadow blossoms daisies foliage"
                    : value == TileDecorations::Style::Hedge
                    ? "hedge box hedge topiary garden border shrub"
                    : value == TileDecorations::Style::SnowDrift
                    ? "snow drift winter bank ice wall foot"
                    : value == TileDecorations::Style::SnowCap
                    ? "snow cap winter frost wall top"
                    : value == TileDecorations::Style::Reeds
                    ? "reeds cattails bulrush marsh pond water edge swamp"
                    : value == TileDecorations::Style::DryStone
                    ? "dry stone wall drystone field stones low wall border rustic"
                    : value == TileDecorations::Style::SandDrift
                    ? "sand drift ripples dune desert beach wall foot"
                    : value == TileDecorations::Style::Ferns
                    ? "mushrooms ferns fungi toadstools forest woodland undergrowth foliage"
                    : value == TileDecorations::Style::Shore
                    ? "shells driftwood beach seashells coast shore strand wood"
                    : value == TileDecorations::Style::Scree
                    ? "scree slate shards rubble rocks talus mountain loose stones"
                    : value == TileDecorations::Style::Tufts
                    ? "dry tufts twigs straw steppe savanna dead grass sticks autumn"
                    : value == TileDecorations::Style::Pine
                    ? "pine needles cones conifer forest litter evergreen"
                    : "foliage surface details";
                const std::array<std::string_view, 4> fields {
                    TileDecorations::styleLabel(value),
                    groups[index].label,
                    aliases,
                    groups[decorationsSection].label
                };
                if (!searching || matchesSearchTerms(fields, query))
                    appendRow(
                        firstDecorationId + style, std::nullopt, false, value);
            }
        }
        for (std::size_t i = 0; i < paletteTools.size(); ++i) {
            const auto& tool = paletteTools[i];
            if (index != tool.section) continue;
            const std::array<std::string_view, 3> fields { tool.label,
                                                           groups[index].label,
                                                           tool.aliases };
            if (!searching || matchesSearchTerms(fields, query))
                appendRow(firstPaletteToolId + i, std::nullopt, false, {}, &tool);
        }
        if (!hasMatches) continue;
        const float top = block.bounds.position.y;
        block.bounds.size.y = (y - top) * block.openness;
        if (block.openness < 1.0f) {
            // Slide the print under the heading a short way, even in long
            // groups. The paper height drives everything that follows it.
            const float slide = (1.0f - block.openness) * 12.0f * scale;
            for (auto i = firstRow + 1; i < rowCount; ++i)
                rows[i].bounds.position.y -= slide;
            y = top + block.bounds.size.y;
        }
        y += std::lerp(collapsedGroupGap, expandedGroupGap, block.openness) * scale;
    }
    // Keep the scroll offset in logical units across monitor scale changes.
    if (list.size.y > 0.0f)
        paletteScroll_.setExtents(list.size.y / scale, (y - list.position.y) / scale);
    if (list.size.y > 0.0f && input.interactive) {
        paletteScroll_.scrollWheel(
            ui, layout.palette, input.wheelY, input.wheelPosition);
    }

    constexpr auto regionCapacity = controls.size() + 1 + paletteRowCapacity * 2;
    std::array<UiControlRegion, regionCapacity> regions;
    std::size_t regionCount = 0;
    for (auto& control : controls) {
        auto hit = control.bounds;
        if (paletteClip && ui.contains(layout.palette, hit.position)) {
            hit.size.y = std::clamp(paletteClip->position.y + guideTop - hit.position.y, 0.0f, hit.size.y);
            if (hit.size.y == 0.0f) control.bounds = {};
        }
        regions[regionCount++] = { commandId(control.command), hit, control.enabled };
    }
    regions[regionCount++] = { tileGuideId, guideButton };
    UiNavigation navigation =
        searchFocused_ ? UiNavigation {} : input.navigation;
    const auto paletteRows = std::span(rows).first(rowCount);
    const bool navigationMoved = navigation.previous != navigation.next;
    if (input.interactive && navigationMoved && !ui.mousePressPosition() &&
        !ui.mouseDown()) {
        // Resolve the complete palette's navigation before its clipped
        // pointer regions are submitted, so offscreen rows can receive focus.
        std::array<UiControlId, regionCapacity> focusOrder;
        std::size_t focusCount = 0;
        for (const auto& control : controls) {
            if (control.enabled && control.bounds.size.x > 0.0f)
                focusOrder[focusCount++] = commandId(control.command);
        }
        focusOrder[focusCount++] = tileGuideId;
        for (const auto& row : paletteRows) {
            const auto& block = blocks[row.section];
            if (!row.heading() && (collapsedSections[row.section] || !block.reveals(row.bounds)))
                continue;
            focusOrder[focusCount++] = row.id;
            if (const auto dot = row.variationButton(scale); dot && block.reveals(*dot))
                focusOrder[focusCount++] = firstVariationDotId + row.id;
        }
        const auto order = std::span(focusOrder).first(focusCount);
        const auto current = std::ranges::find(order, focus_);
        if (!order.empty()) {
            const auto index = current == order.end()
                ? std::size_t { 0 }
                : static_cast<std::size_t>(current - order.begin());
            const auto next = navigation.next
                ? (index + 1) % order.size()
                : (index + order.size() - 1) % order.size();
            const auto targetId = order[next] >= firstVariationDotId
                ? order[next] - firstVariationDotId
                : order[next];
            const auto target =
                std::ranges::find(paletteRows, targetId, &PaletteRow::id);
            if (target != paletteRows.end()) {
                const float top =
                    (target->bounds.position.y - list.position.y) / scale;
                paletteScroll_.reveal(top, top + target->bounds.size.y / scale);
            }
            focus_ = order[next];
        }
        navigation.previous = navigation.next = false;
    }
    if (list.size.y > 0.0f && input.interactive)
        paletteScroll_.drawScrollbar(ui, "maker.palette.scroll", scrollbar);
    const float scroll = paletteScroll_.offset() * scale;
    ui.pushClip(list);
    for (auto& block : blocks) block.bounds.position.y -= scroll;
    for (auto& row : paletteRows) {
        row.bounds.position.y -= scroll;
        if (!row.heading() && collapsedSections[row.section]) continue;
        const PaletteRowClip clip(ui, row, blocks[row.section]);
        regions[regionCount++] = { row.id, ui.visibleRect(row.bounds) };
        if (const auto dot = row.variationButton(scale)) {
            regions[regionCount++] = { firstVariationDotId + row.id,
                                       ui.visibleRect(*dot) };
        }
    }
    ui.popClip();

    UiInteraction interaction;
    if (input.interactive) {
        interaction = ui.resolveControls(
            tr(MakerText::Maker),
            std::span(regions).first(regionCount),
            focus_,
            navigation);
        focus_ = interaction.focused;
    }
    if (palettePointer_ != ui.mousePosition() || ui.mousePressPosition() ||
        searchFocused_) {
        paletteKeyboardFocus_ = false;
    }
    if (input.interactive && navigationMoved) paletteKeyboardFocus_ = true;
    palettePointer_ = ui.mousePosition();
    MakerViewAction result {
        .command = drawToolbar(
            ui, layout, state, controls, interaction, paletteKeyboardFocus_ && !searchFocused_, paletteClip)
    };
    if (interaction.activated == tileGuideId) tileGuideOpen_ = !tileGuideOpen_;
    {
        const auto face = makerControls::choiceTile(ui, interaction, tileGuideId, guideButton,
            tileGuideOpen_, paletteKeyboardFocus_ && focus_ == tileGuideId, scale);
        ui.centeredText(guideButton, "?", face.ink, 18.0f * scale);
    }

    ui.pushClip(list);
    if (list.size.y > 0.0f && paletteRows.empty()) {
        ui.text(
            list.position + Vec2 { 2.0f, 6.0f } * scale,
            tr(MakerText::NoMatchingTilesOrDecorations),
            mutedInk,
            15.0f * scale);
    }
    for (const auto& block : blocks)
        ui.buttonSurface(block.bounds, uiTheme::field, divider, scale);
    for (const auto& row : paletteRows) {
        const auto& [id, bounds, section, tile, selector, decoration, tool] = row;
        const auto& block = blocks[section];
        const PaletteRowClip clip(ui, row, block);
        const auto visible = ui.visibleRect(bounds);
        if (visible.size.y <= 0.0f) continue;
        if (row.heading()) {
            const bool focused = paletteKeyboardFocus_ && interaction.focused == id;
            drawPaletteGroupButton(ui, interaction, row, focused, block.openness, scale);
            if (interaction.activated == id)
                collapsedSections[section] = !collapsedSections[section];
            continue;
        }
        const bool selected = !tool && !state.erasing &&
            (decoration ? state.tileDecoration &&
                     state.tileDecoration->style == *decoration
                 : selector ? state.placingSelector
                            : !state.placingSelector && !state.tileDecoration &&
                     selectedTile(*tile, state.brush));
        const bool focused =
            input.interactive && paletteKeyboardFocus_ && focus_ == id;
        drawPaletteRow(ui, interaction, row, block.bounds, selected, focused, scale);
        const UiContext::ButtonMotion rowMotion(ui, bounds, interaction.hovered == id,
            interaction.held == id && interaction.hovered == id, scale * 0.55f);
        if (tool) {
            const auto labelBounds = uiControls::buttonLabelBounds(bounds, scale);
            ui.centeredText(labelBounds, tool->label, accentInk,
                fitLabel(ui, tool->label, 16.0f * scale, labelBounds.size.x));
            if (interaction.activated == id) result.command = tool->command;
            continue;
        }
        if (interaction.activated == id) {
            if (decoration) {
                auto brush =
                    state.tileDecoration.value_or(TileDecorations::Brush {});
                brush.style = *decoration;
                if (*decoration == TileDecorations::Style::Fence)
                    brush.layout = TileDecorations::Layout::Edge;
                result.tileDecoration = brush;
            } else if (selector)
                result.command = MakerCommand::PaintSelector;
            else {
                result.tile = tile;
                if (searching &&
                    !makerTileGuide::matches(
                        *tile, groups[section].label, query, state.overworld)) {
                    const auto variants =
                        makerPaletteVariants::tileVariants(*tile);
                    const auto match =
                        std::ranges::find_if(variants, [&](TileType variant) {
                            return makerTileGuide::matches(
                                variant,
                                groups[section].label,
                                query,
                                state.overworld);
                        });
                    if (match != variants.end()) result.tile = *match;
                }
            }
        }
        const UiRect icon { bounds.position + Vec2 { 7.0f, 2.0f } * scale,
                            Vec2 { 28.0f, 28.0f } * scale };
        if (decoration)
            drawDecorationThumbnail(ui, icon, *decoration);
        else if (selector)
            drawSelectorThumbnail(ui, icon);
        else
            drawTileThumbnail(ui, icon, *tile, 16.0f * scale, input);
        const auto label = decoration ? TileDecorations::styleLabel(*decoration)
            : selector                ? makerTileGuide::puzzleSelectorName()
            : makerPaletteVariants::hasTileVariants(*tile)
            ? makerPaletteVariants::tileFamilyLabel(*tile)
            : selected ? makerTileGuide::brushName(*tile, state.overworld)
            : makerTileGuide::name(*tile, state.overworld);
        ui.text(
            bounds.position + Vec2 { 37.0f, 6.0f } * scale,
            label,
            ink,
            fitLabel(
                ui,
                label,
                16.0f * scale,
                std::max(0.0f, bounds.size.x - 68.0f * scale)));
        if (const auto dot = row.variationButton(scale)) {
            const auto dotId = firstVariationDotId + id;
            const Vec4 color = decoration
                ? makerPaletteVariants::decorationColor(*decoration)
                : makerPaletteVariants::tileSwatchColor(*tile).value_or(
                      accentInk);
            const auto face = makerControls::choiceTile(
                ui, interaction, dotId, *dot, false, paletteKeyboardFocus_ && focus_ == dotId, 0.55f * scale);
            ui.paperRect(
                { dot->position + Vec2 { 4, 4 } * scale,
                  dot->size - Vec2 { 8, 8 } * scale },
                color, UiPaper::Swatch, scale);
            if (interaction.activated == dotId) {
                variationTile_ = tile;
                variationDecoration_ = decoration;
                variationAnchor_ = *dot;
                variationFocus_ = 100;
                variationScroll_ = {};
                blurTileSearch();
                ui.cancelPointerInteraction();
                if (decoration) {
                    auto brush = state.tileDecoration.value_or(
                        TileDecorations::Brush {});
                    brush.style = *decoration;
                    if (*decoration == TileDecorations::Style::Fence)
                        brush.layout = TileDecorations::Layout::Edge;
                    result.tileDecoration = brush;
                } else
                    result.tile = tile;
            }
        }
    }
    ui.popClip();

    if (guideSize > 0.0f) {
        TileType inspected = state.erasing ? TileType::Air : state.brush;
        bool inspectingSelector = state.placingSelector && !state.erasing;
        std::optional<TileDecorations::Style> inspectingDecoration =
            state.tileDecoration ? std::optional { state.tileDecoration->style }
                                 : std::nullopt;
        const PaletteTool* inspectedTool = nullptr;
        if (state.hovered && !inspectingDecoration) {
            inspected = state.boardTile.value_or(inspected);
            if (state.boardTile) inspectingSelector = false;
        } else if (input.interactive) {
            const UiControlId inspectId =
                paletteKeyboardFocus_ ? interaction.focused : interaction.hovered;
            const auto inspectedRow =
                std::ranges::find(paletteRows, inspectId, &PaletteRow::id);
            if (inspectedRow != paletteRows.end()) inspectedTool = inspectedRow->tool;
            if (!searchFocused_ && inspectedRow != paletteRows.end() &&
                (inspectedRow->tile || inspectedRow->selector ||
                 inspectedRow->decoration)) {
                inspected = inspectedRow->tile.value_or(inspected);
                inspectingSelector = inspectedRow->selector;
                inspectingDecoration = inspectedRow->decoration;
            }
        }
        drawTileGuide(
            ui,
            { { list.position.x, layout.palette.position.y + guideTop },
              { layout.palette.size.x - 20.0f * scale, guideSize } },
            scale,
            inspected,
            input,
            state.overworld,
            inspectingSelector,
            inspectingDecoration,
            inspectedTool);
    }
    if (!state.placementHint.empty()) {
        drawPlacementHint(
            ui,
            layout.board,
            scale,
            state.placementHint,
            state.placementBlocked);
    }
    return result;
}

MakerCommand MakerView::drawPlaytest(
    UiContext& ui,
    const MakerLayout& layout,
    bool solved,
    std::string_view returnLabel,
    std::string_view hint)
{
    const UiContext::PlainStyle plain(ui);
    blurTileSearch();
    searchHitBounds_ = {};
    textCaret_ = {};
    searchPressHandled_ = false;
    const float scale = layout.scale;
    const float width = layout.toolbar.size.x;
    const float buttonWidth = std::min(176.0f * scale, width * 0.55f);
    const ToolbarControl returnControl {
        MakerCommand::ReturnToMaker,
        { { width - margin * scale - buttonWidth, 14.0f * scale },
          { buttonWidth, 34.0f * scale } },
        returnLabel,
        true,
        true,
    };
    ui.paperRect(layout.toolbar, chrome, UiPaper::Strip, scale);
    ui.pushClip(layout.toolbar);
    ui.divider({ { 0.0f, std::max(0.0f, layout.toolbar.size.y - scale) },
                 { width, scale } });
    const std::string_view title =
        solved ? tr(MakerText::DraftSolved) : tr(MakerText::TestPlay);
    drawTitle(
        ui,
        layout,
        returnControl.bounds.position.x,
        title,
        solved ? accentInk : ink);
    const float hintLeft =
        ui.measureHeading(title, 24.0f * scale).x + 64.0f * scale;
    const float hintWidth =
        returnControl.bounds.position.x - 12.0f * scale - hintLeft;
    if (!hint.empty() && hintWidth > 0.0f) {
        const UiRect hintBounds { { hintLeft, 0.0f },
                                  { hintWidth, layout.toolbar.size.y } };
        ui.pushClip(hintBounds);
        ui.centeredText(hintBounds, hint, mutedInk, 16.0f * scale);
        ui.popClip();
    }
    const std::array regions {
        UiControlRegion { commandId(returnControl.command),
                          returnControl.bounds,
                          true,
                          false },
    };
    const UiInteraction interaction =
        ui.resolveControls("Maker Test Play", regions, 0);
    const bool returnToMaker =
        drawToolbarControl(ui, returnControl, interaction, false, scale);
    ui.popClip();
    return returnToMaker ? returnControl.command : MakerCommand::None;
}

void MakerView::beginHelp()
{
    helpScroll_ = {};
}

void MakerView::beginOverworldMap()
{
    overworldMapFocus_ = 0;
    overworldMapMove_.reset();
    overworldMapDelete_.reset();
    overworldMapRestore_.reset();
}

void MakerView::chooseRestoreSlot(OverworldScreenId screen)
{
    beginOverworldMap();
    overworldMapRestore_ = screen;
}

bool MakerView::cancelOverworldMapAction()
{
    if (!overworldMapMove_ && !overworldMapDelete_ && !overworldMapRestore_) return false;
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
    using Command = MakerOverworldMapAction::Command;
    using Tone = uiControls::ButtonTone;
    constexpr UiControlId closeId = 1;
    constexpr UiControlId moveId = 2;
    constexpr UiControlId deleteId = 3;
    constexpr UiControlId undoId = 4;
    constexpr UiControlId redoId = 5;
    constexpr UiControlId archiveId = 6;
    constexpr UiControlId firstSlotId = 7;

    scale = std::min({ scale, viewport.x / 440.0f, viewport.y / 344.0f });
    if (!std::isfinite(scale) || scale <= 0.0f) return {};
    const float inset = 18.0f * scale;
    const float gap = 6.0f * scale;
    const float buttonHeight = 32.0f * scale;
    const Vec2 size {
        std::min(780.0f * scale, viewport.x - 2.0f * margin * scale),
        std::min(620.0f * scale, viewport.y - 2.0f * margin * scale),
    };
    const UiRect panel { (viewport - size) * 0.5f, size };
    const float right = panel.position.x + size.x - inset;
    const float bottom = panel.position.y + size.y - inset;
    const float contentWidth = size.x - 2.0f * inset;
    const UiRect closeButton { { right - 115.0f * scale,
                                 panel.position.y + 12.0f * scale },
                               { 115.0f * scale, buttonHeight } };
    const UiRect map {
        panel.position + Vec2 { inset, 84.0f * scale },
        { contentWidth, size.y - 158.0f * scale },
    };
    const float actionWidth =
        std::min(136.0f * scale, (contentWidth - 4.0f * gap) / 5.0f);
    const auto actionButton = [&](int index) -> UiRect {
        return { { map.position.x +
                       static_cast<float>(index) * (actionWidth + gap),
                   bottom - buttonHeight },
                 { actionWidth, buttonHeight } };
    };

    const auto active = std::ranges::find(
        state.screens, state.activeScreen, &OverworldScreenSpec::id);
    if (overworldMapMove_ &&
        (active == state.screens.end() ||
         active->id != overworldMapMove_->screen ||
         active->slot != overworldMapMove_->origin)) {
        overworldMapMove_.reset();
        overworldMapFocus_ = 0;
    }
    if (overworldMapDelete_ &&
        (state.screens.size() <= 1 || active == state.screens.end() ||
         active->id != *overworldMapDelete_)) {
        overworldMapDelete_.reset();
        overworldMapFocus_ = 0;
    }
    const bool moving = overworldMapMove_.has_value();
    const bool restoring = overworldMapRestore_.has_value();
    const bool placing = moving || restoring;
    const bool deleting = overworldMapDelete_.has_value();
    const bool canMove = active != state.screens.end();
    const bool canDelete = canMove && state.screens.size() > 1 && !placing;

    // Leave room beyond the occupied extent so edge screens can be moved
    // outward.
    const auto overviewRange = [](int minimum, int maximum) {
        const auto span = static_cast<int64_t>(maximum) - minimum + 1;
        const auto padding = span >= 3 ? 1 : 2;
        const auto low = std::max<int64_t>(
            std::numeric_limits<int>::min(),
            static_cast<int64_t>(minimum) - padding);
        const auto high = std::min<int64_t>(
            std::numeric_limits<int>::max(),
            static_cast<int64_t>(maximum) + padding);
        return std::pair { static_cast<int>(low), static_cast<int>(high) };
    };
    OverworldSlot gridStart;
    int columns = 0;
    int rows = 0;
    if (!state.screens.empty()) {
        const auto [left, rightmost] = std::ranges::minmax_element(
            state.screens, {}, [](const OverworldScreenSpec& screen) {
                return screen.slot.x;
            });
        const auto [top, bottommost] = std::ranges::minmax_element(
            state.screens, {}, [](const OverworldScreenSpec& screen) {
                return screen.slot.y;
            });
        const auto [minX, maxX] =
            overviewRange(left->slot.x, rightmost->slot.x);
        const auto [minY, maxY] =
            overviewRange(top->slot.y, bottommost->slot.y);
        gridStart = { minX, minY };
        columns = maxX - minX + 1;
        rows = maxY - minY + 1;
    }
    const float mapInset = 8.0f * scale;
    const float pitch = columns > 0 && rows > 0
        ? std::min(
              { 68.0f * scale,
                (map.size.x - 2.0f * mapInset) / static_cast<float>(columns),
                (map.size.y - 2.0f * mapInset) / static_cast<float>(rows) })
        : 0.0f;
    const Vec2 gridSize { static_cast<float>(columns) * pitch,
                          static_cast<float>(rows) * pitch };
    const Vec2 gridOrigin = map.position + (map.size - gridSize) * 0.5f;
    // Row-major index of a grid cell. Each term is widened before the
    // arithmetic rather than after it.
    const auto gridIndex = [columns](int column, int row) {
        return static_cast<std::size_t>(row) *
            static_cast<std::size_t>(columns) +
            static_cast<std::size_t>(column);
    };
    const auto slotIndex = [&](OverworldSlot slot) {
        return gridIndex(slot.x - gridStart.x, slot.y - gridStart.y);
    };
    const auto slotAt = [&](std::size_t index) -> OverworldSlot {
        const auto offset = static_cast<int>(index);
        return { gridStart.x + offset % columns,
                 gridStart.y + offset / columns };
    };
    const auto slotBounds = [&](std::size_t index) -> UiRect {
        const auto offset = static_cast<int>(index);
        const int slotColumn = offset % columns;
        const int slotRow = offset / columns;
        return {
            gridOrigin +
                Vec2 { static_cast<float>(slotColumn) * pitch,
                       static_cast<float>(slotRow) * pitch },
            { pitch, pitch },
        };
    };
    ArenaArray<OverworldScreenId> occupants(
        ui.frameArena(), static_cast<std::size_t>(columns * rows));
    // Without room for the grid there is nothing to index into.
    if (occupants.capacity() == 0) return {};
    for (std::size_t index = 0; index < occupants.capacity(); ++index) occupants.push_back(0);
    for (const auto& screen : state.screens)
        occupants[slotIndex(screen.slot)] = screen.id;

    UiInteraction interaction;
    if (!deleting && input.interactive) {
        ArenaArray<UiControlRegion> regions(
            ui.frameArena(), 6 + (placing ? occupants.size() : state.screens.size()));
        regions.push_back({ closeId, closeButton });
        regions.push_back({ moveId, actionButton(0), canMove && !restoring });
        regions.push_back({ deleteId, actionButton(1), canDelete });
        regions.push_back({ undoId, actionButton(2), state.canUndo });
        regions.push_back({ redoId, actionButton(3), state.canRedo });
        regions.push_back({ archiveId, actionButton(4), !moving });
        for (std::size_t index = 0; index < occupants.size(); ++index) {
            if (placing == (occupants[index] != 0)) continue;
            regions.push_back({ firstSlotId + index, slotBounds(index) });
        }
        UiControlId initial = canMove ? firstSlotId + slotIndex(active->slot) : closeId;
        if (restoring && canMove) {
            const auto index = slotIndex(active->slot);
            const auto empty = std::find(occupants.begin() + index, occupants.end(), 0);
            if (empty != occupants.end()) initial = firstSlotId + (empty - occupants.begin());
        }
        interaction = ui.resolveControls(
            "Maker Overworld Map",
            regions,
            overworldMapFocus_ == 0 ? initial : overworldMapFocus_,
            input.navigation);
        overworldMapFocus_ = interaction.focused;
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
    const auto description = restoring
        ? trf(ui.frameArena(), MakerText::MapRestoreHint,
              { { "screen", *overworldMapRestore_ } })
        : moving  ? trf(ui.frameArena(), MakerText::MapMoveHint, { { "screen", active->id } })
        : canMove ? trf(ui.frameArena(), MakerText::MapOpenHint, { { "screen", active->id } })
                  : tr(MakerText::ThereAreNoScreensToBrowse);
    ui.text(
        panel.position + Vec2 { inset, 61.0f * scale },
        description,
        mutedInk,
        15.0f * scale);
    ui.paperRect(map, background, UiPaper::Inset, scale);
    ui.pushClip(map);
    const float stroke = std::min(scale, pitch * 0.18f);
    for (int column = 0; pitch > 0.0f && column <= columns; ++column) {
        const float x = gridOrigin.x + static_cast<float>(column) * pitch;
        ui.rect(
            { { x, gridOrigin.y }, { stroke, gridSize.y + stroke } }, divider);
    }
    for (int row = 0; pitch > 0.0f && row <= rows; ++row) {
        const float y = gridOrigin.y + static_cast<float>(row) * pitch;
        ui.rect(
            { { gridOrigin.x, y }, { gridSize.x + stroke, stroke } }, divider);
    }
    const float cellInset = std::min(2.0f * scale, pitch * 0.14f);
    // Very large worlds still need space in the command buffer for the modal
    // and its controls. Draw their coverage at an overview scale and keep the
    // active, focused, and hovered cells individually resolved.
    const bool dense = state.screens.size() > 3500;
    if (dense) {
        constexpr int blockSize = 3;
        for (int row = 0; row < rows; row += blockSize) {
            const int height = std::min(blockSize, rows - row);
            for (int column = 0; column < columns; column += blockSize) {
                const int width = std::min(blockSize, columns - column);
                int count = 0;
                for (int dy = 0; dy < height; ++dy) {
                    for (int dx = 0; dx < width; ++dx) {
                        const auto index = gridIndex(column + dx, row + dy);
                        if (occupants[index] != 0) ++count;
                    }
                }
                if (count == 0) continue;
                const auto index = gridIndex(column, row);
                const Vec2 position =
                    slotBounds(index).position + Vec2 { cellInset, cellInset };
                const Vec2 block { static_cast<float>(width) * pitch,
                                   static_cast<float>(height) * pitch };
                const float density = static_cast<float>(count) /
                    static_cast<float>(width * height);
                ui.rect(
                    { position,
                      block - Vec2 { 2.0f * cellInset, 2.0f * cellInset } },
                    { accentInk.x, accentInk.y, accentInk.z, 0.22f + density * 0.78f });
            }
        }
    }
    for (std::size_t index = 0; index < occupants.size(); ++index) {
        const auto occupant = occupants[index];
        const UiControlId id = firstSlotId + index;
        const bool highlight =
            interaction.hovered == id || interaction.focused == id;
        const bool selected = occupant != 0 && occupant == state.activeScreen;
        if (!highlight && (occupant == 0 || (dense && !selected))) continue;
        const UiRect cell = slotBounds(index);
        const UiRect bounds { cell.position + Vec2 { cellInset, cellInset },
                              cell.size - Vec2 { 2.0f * cellInset, 2.0f * cellInset } };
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
        if (occupant != 0) {
            const auto label = joinText(ui.frameArena(), { occupant });
            const auto labelBounds = uiControls::buttonLabelBounds(bounds, scale);
            ui.centeredText(
                labelBounds,
                label,
                face.ink,
                fitLabel(ui, label, 17.0f * scale, labelBounds.size.x));
        }
    }
    ui.popClip();
    std::string_view coordinates;
    const UiControlId pointed = interaction.hovered >= firstSlotId
        ? interaction.hovered
        : interaction.focused;
    if (pointed >= firstSlotId && pointed - firstSlotId < occupants.size()) {
        const auto index = static_cast<std::size_t>(pointed - firstSlotId);
        const auto slot = slotAt(index);
        coordinates = occupants[index] == 0
            ? trf(ui.frameArena(), MakerText::EmptySlotAt, { { "x", slot.x }, { "y", slot.y } })
            : trf(ui.frameArena(), MakerText::ScreenAt,
                  { { "number", occupants[index] },
                    { "x", slot.x },
                    { "y", slot.y } });
    } else if (canMove) {
        coordinates =
            trf(ui.frameArena(), MakerText::SlotCoordinates,
                { { "x", active->slot.x }, { "y", active->slot.y } });
    }
    const UiRect status { { map.position.x, map.position.y + map.size.y + gap },
                          { contentWidth, 23.0f * scale } };
    const float coordinateWidth =
        std::min(contentWidth, ui.measureText(coordinates, 14.0f * scale).x);
    if (!coordinates.empty()) {
        const UiRect slotStatus { { right - coordinateWidth,
                                    status.position.y },
                                  { coordinateWidth, status.size.y } };
        ui.pushClip(slotStatus);
        ui.text(slotStatus.position, coordinates, mutedInk, 14.0f * scale);
        ui.popClip();
    }
    if (!state.status.empty()) {
        const UiRect editStatus {
            status.position,
            { std::max(0.0f, contentWidth - coordinateWidth - gap),
              status.size.y }
        };
        ui.pushClip(editStatus);
        ui.text(editStatus.position, state.status, mutedInk, 14.0f * scale);
        ui.popClip();
    }

    const auto button = [&](UiRect bounds,
                            UiControlId id,
                            std::string_view label,
                            Tone tone,
                            bool enabled) {
        return uiControls::button(ui, interaction, id, bounds, label, tone, 0.70f * scale, enabled);
    };
    const bool close = button(
        closeButton, closeId, tr(MakerText::BackToBoard), Tone::Normal, true);
    const bool move = button(
        actionButton(0),
        moveId,
        moving ? tr(MakerText::CancelMove) : tr(MakerText::Move),
        Tone::Accent,
        canMove && !restoring);
    const bool remove = button(
        actionButton(1),
        deleteId,
        tr(CommonText::Delete),
        Tone::Danger,
        canDelete);
    const bool undo = button(
        actionButton(2),
        undoId,
        tr(MakerText::Undo),
        Tone::Normal,
        state.canUndo);
    const bool redo = button(
        actionButton(3),
        redoId,
        tr(MakerText::Redo),
        Tone::Normal,
        state.canRedo);
    const bool archive = button(
        actionButton(4),
        archiveId,
        restoring ? tr(MakerText::CancelRestore) : tr(MakerText::RecoverScreen),
        Tone::Normal,
        !moving);
    ui.popClip();

    if (deleting) {
        constexpr UiControlId cancelId = 1;
        constexpr UiControlId confirmId = 2;
        const Vec2 confirmSize { std::min(440.0f * scale, size.x),
                                 184.0f * scale };
        const UiRect confirm { (viewport - confirmSize) * 0.5f, confirmSize };
        const float confirmRight = confirm.position.x + confirmSize.x - inset;
        const float confirmBottom = confirm.position.y + confirmSize.y - inset;
        const UiRect confirmButton { { confirmRight - 128.0f * scale,
                                       confirmBottom - buttonHeight },
                                     { 128.0f * scale, buttonHeight } };
        const UiRect cancelButton {
            confirmButton.position - Vec2 { 94.0f * scale + gap, 0.0f },
            { 94.0f * scale, buttonHeight },
        };
        const UiContext::Popup confirmPopup(ui, UiPopup::MakerMapConfirm);
        ui.rect({ {}, viewport }, uiTheme::veil);
        ui.panel(confirm, UiPanelPattern::Diamonds);
        ui.pushClip(confirm);
        const auto title =
            trf(ui.frameArena(), MakerText::DeleteScreenQuestion,
                { { "screen", *overworldMapDelete_ } });
        drawFittedHeading(
            ui,
            confirm.position + Vec2 { inset, 14.0f * scale },
            title,
            ink,
            24.0f * scale,
            confirmSize.x - 2.0f * inset);
        ui.divider({ confirm.position + Vec2 { inset, 49.0f * scale },
                     { confirmSize.x - 2.0f * inset, scale } });
        const auto& lines = ui.wrapText(
            tr(MakerText::ThisMovesTheScreenAndIts),
            confirmSize.x - 2.0f * inset,
            16.0f * scale);
        float lineY = confirm.position.y + 60.0f * scale;
        for (const auto& line : lines) {
            ui.text(
                { confirm.position.x + inset, lineY },
                line,
                mutedInk,
                16.0f * scale);
            lineY += 22.0f * scale;
        }
        if (input.interactive) {
            const std::array confirmRegions {
                UiControlRegion { cancelId, cancelButton },
                UiControlRegion { confirmId, confirmButton }
            };
            interaction = ui.resolveControls(
                "Maker Delete Screen",
                confirmRegions,
                overworldMapFocus_ == 0 ? cancelId : overworldMapFocus_,
                input.navigation);
            overworldMapFocus_ = interaction.focused;
        }
        const bool cancel = button(
            cancelButton, cancelId, tr(CommonText::Cancel), Tone::Normal, true);
        const bool submit = button(
            confirmButton,
            confirmId,
            tr(MakerText::DeleteScreen),
            Tone::Danger,
            true);
        ui.popClip();
        const auto screen = *overworldMapDelete_;
        if (cancel || submit) beginOverworldMap();
        return submit ? MakerOverworldMapAction { .command = Command::Delete,
                                                  .screen = screen }
                      : MakerOverworldMapAction {};
    }
    if (close) return { .command = Command::Close };
    if (archive) {
        beginOverworldMap();
        return { .command = restoring ? Command::None : Command::BrowseArchive };
    }
    if (move) {
        if (moving)
            beginOverworldMap();
        else
            overworldMapMove_ = MapMove { active->id, active->slot };
        return {};
    }
    if (remove) {
        overworldMapDelete_ = active->id;
        overworldMapFocus_ = 0;
        return {};
    }
    if (undo || redo) {
        beginOverworldMap();
        return { .command = undo ? Command::Undo : Command::Redo };
    }
    if (interaction.activated >= firstSlotId &&
        interaction.activated - firstSlotId < occupants.size()) {
        const auto index =
            static_cast<std::size_t>(interaction.activated - firstSlotId);
        if (restoring)
            return { .command = Command::Restore, .screen = *overworldMapRestore_, .slot = slotAt(index) };
        if (moving)
            return { .command = Command::Move,
                     .screen = overworldMapMove_->screen,
                     .slot = slotAt(index) };
        return { .command = Command::Jump, .screen = occupants[index] };
    }
    return {};
}

bool MakerView::drawHelp(
    UiContext& ui,
    Vec2 viewport,
    float scale,
    const InputBindings& bindings,
    const MakerViewInput& input)
{
    const UiContext::PlainStyle plain(ui);
    const float inset = 18.0f * scale;
    const Vec2 panelSize {
        std::max(
            0.0f, std::min(704.0f * scale, viewport.x - 2.0f * margin * scale)),
        std::max(
            0.0f, std::min(620.0f * scale, viewport.y - 2.0f * margin * scale)),
    };
    const UiRect panel { (viewport - panelSize) * 0.5f, panelSize };
    const float headerHeight = 56.0f * scale;
    const float right = panel.position.x + panel.size.x - inset;
    const float trackWidth = 10.0f * scale;
    const UiRect body {
        panel.position + Vec2 { inset, headerHeight + 10.0f * scale },
        { std::max(
              0.0f, panel.size.x - 2.0f * inset - trackWidth - 8.0f * scale),
          std::max(0.0f, panel.size.y - headerHeight - 10.0f * scale - inset) },
    };
    const UiRect scrollbar { { right - trackWidth, body.position.y },
                             { trackWidth, body.size.y } };
    const float closeWidth =
        std::clamp(panel.size.x - 2.0f * inset, 0.0f, 74.0f * scale);
    const UiRect closeButton {
        { right - closeWidth, panel.position.y + 11.0f * scale },
        { closeWidth, 34.0f * scale },
    };
    const UiContext::Popup popup(ui, UiPopup::MakerHelp);
    ui.rect({ {}, viewport }, uiTheme::veil);
    ui.panel(panel, UiPanelPattern::Diamonds);
    ui.pushClip(panel);
    ui.divider({ { panel.position.x, panel.position.y + headerHeight },
                 { panel.size.x, scale } });
    ui.pushClip({ panel.position + Vec2 { inset, 0.0f },
                  { std::max(
                        0.0f,
                        panel.size.x - 2.0f * inset - closeButton.size.x -
                            8.0f * scale),
                    headerHeight } });
    ui.heading(
        panel.position + Vec2 { inset, 13.0f * scale },
        tr(MakerText::MakerHelp),
        ink,
        25.0f * scale);
    ui.popClip();

    struct Line {
        std::string_view text;
        Vec2 offset;
        float size;
        Vec4 color;
        TextLayoutPurpose purpose = TextLayoutPurpose::Display;
    };
    ArenaVector<Line> lines(ui.frameArena(), 256);
    float y = 3.0f * scale;
    const auto addWrapped = [&](std::string_view text, float size, Vec4 color,
                                TextLayoutPurpose purpose = TextLayoutPurpose::Display) {
        const auto addLine = [&](std::string_view line) {
            lines.push_back({ line, { 0.0f, y }, size, color, purpose });
            y += size * 1.25f;
        };
        if (ui.layoutText(text, size, purpose).extent.x <= body.size.x) {
            addLine(text);
            return;
        }
        for (const auto& line : ui.wrapText(text, body.size.x, size, purpose))
            addLine(line);
    };
    if (body.size.x > 0.0f && body.size.y > 0.0f) {
        constexpr float headingSize = 20.0f;
        const float actionSize = 17.0f * scale;
        const float detailSize = 15.0f * scale;
        for (const auto& section : makerHelp::sections) {
            addWrapped(section.title, headingSize * scale, accentInk,
                TextLayoutPurpose::Heading);
            y += 8.0f * scale;
            for (const auto& row : section.rows) {
                auto shortcut = makerHelp::shortcutLabel(ui.frameArena(), row, bindings);
                const float startY = y;
                addWrapped(row.action, actionSize, ink);
                if (!shortcut.empty()) {
                    const float keyWidth =
                        ui.measureText(shortcut, detailSize).x;
                    if (ui.measureText(row.action, actionSize).x + keyWidth +
                            16.0f * scale <=
                        body.size.x) {
                        lines.push_back(
                            { shortcut,
                              { body.size.x - keyWidth, startY + scale },
                              detailSize,
                              accentInk });
                    } else {
                        addWrapped(shortcut, detailSize, accentInk);
                    }
                }
                addWrapped(row.detail, detailSize, mutedInk);
                y += 10.0f * scale;
            }
            y += 11.0f * scale;
        }
    }
    helpScroll_.setExtents(body.size.y / scale, y / scale);
    helpScroll_.scrollWheel(
        ui,
        { body.position, { right - body.position.x, body.size.y } },
        input.wheelY,
        input.wheelPosition);
    const int scrollDirection = static_cast<int>(input.navigation.next) -
        static_cast<int>(input.navigation.previous);
    helpScroll_.scrollBy(46.0f * static_cast<float>(scrollDirection));
    helpScroll_.drawScrollbar(ui, "maker.help.scroll", scrollbar);
    const float scroll = helpScroll_.offset() * scale;
    ui.pushClip(body);
    for (const auto& line : lines) {
        const float top = line.offset.y - scroll;
        if (top < body.size.y && top + line.size * 1.25f > 0.0f) {
            ui.drawTextLayout(
                body.position + Vec2 { line.offset.x, top },
                ui.layoutText(line.text, line.size, line.purpose),
                line.color,
                line.size);
        }
    }
    ui.popClip();
    constexpr UiControlId closeId = 1;
    const std::array regions { UiControlRegion { closeId, closeButton } };
    const auto interaction = ui.resolveControls(
        tr(MakerText::MakerHelp),
        regions,
        closeId,
        { .activate = input.navigation.activate && !ui.mousePressPosition() });
    const bool close = uiControls::button(
        ui,
        interaction,
        closeId,
        closeButton,
        tr(MakerText::Close),
        uiControls::ButtonTone::Normal,
        0.76f * scale);
    ui.popClip();
    return close;
}

void MakerView::beginCameraDialog()
{
    cameraDialogFocus_ = 0;
}

MakerCameraDialogAction MakerView::drawCameraDialog(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerCameraDialogState& state,
    const MakerViewInput& input)
{
    const UiContext::PlainStyle plain(ui);
    using Command = MakerCameraDialogAction::Command;
    MakerCameraDialogAction action { .angles = state.angles, .zoom = state.zoom };
    const UiRect panel = layout.palette;
    // The zoom has its own block between the angles and the detached camera.
    const float zoomHeight = state.canZoom ? 131.0f : 0.0f;
    const float scale = std::min({ layout.scale, panel.size.x / 190.0f,
        panel.size.y / (350.0f + zoomHeight) });
    if (scale <= 0.0f) return action;

    const float inset = 12.0f * scale;
    const float width = panel.size.x - 2.0f * inset;
    const float gap = 6.0f * scale;
    const float half = (width - gap) * 0.5f;
    const Vec2 content = panel.position + Vec2 { inset, 0.0f };
    const auto position = [&](float y) {
        return content + Vec2 { 0.0f, y * scale };
    };
    const auto bounds =
        [&](float offset, float y, float buttonWidth, float height) {
            return UiRect { position(y) + Vec2 { offset, 0.0f },
                            { buttonWidth, height * scale } };
        };
    const UiContext::Popup popup(ui, UiPopup::MakerCamera);
    ui.panel(panel, UiPanelPattern::Lattice);
    ui.pushClip(panel);
    drawFittedHeading(
        ui,
        position(12.0f),
        tr(MakerText::BoardCamera),
        ink,
        24.0f * scale,
        width);
    ui.divider({ position(45.0f), { width, scale } });

    constexpr UiControlId tiltMinus = 1;
    constexpr UiControlId tiltPlus = 2;
    constexpr UiControlId rotationMinus = 3;
    constexpr UiControlId rotationPlus = 4;
    constexpr UiControlId resetAngles = 5;
    constexpr UiControlId detach = 6;
    constexpr UiControlId resetPose = 7;
    constexpr UiControlId cancel = 8;
    constexpr UiControlId apply = 9;
    constexpr UiControlId zoomMinus = 10;
    constexpr UiControlId zoomPlus = 11;
    constexpr UiControlId automaticZoom = 12;
    constexpr UiControlId fixedZoom = 13;
    constexpr UiControlId fitSelection = 14;
    constexpr float tiltY = 74.0f;
    constexpr float rotateY = 119.0f;
    constexpr float zoomY = 219.0f;
    const float detachY = 199.0f + zoomHeight;
    const float confirmY = 309.0f + zoomHeight;
    const float stepWidth = 28.0f * scale;
    const bool canEdit = !state.detached && !state.mouseCaptured;
    CameraAngles angles = state.angles.value_or(state.defaults);
    bool changed = uiControls::slider(
        ui,
        "maker.camera.tilt",
        bounds(stepWidth + gap, tiltY, width - 2.0f * (stepWidth + gap), 24.0f),
        angles.pitchDegrees,
        0.0f,
        CameraAngles::maximumPitchDegrees,
        false,
        canEdit,
        scale);
    changed |= uiControls::slider(
        ui,
        "maker.camera.rotation",
        bounds(
            stepWidth + gap, rotateY, width - 2.0f * (stepWidth + gap), 24.0f),
        angles.yawDegrees,
        -180.0f,
        180.0f,
        false,
        canEdit,
        scale);

    BoardZoom zoom = state.zoom.value_or(state.automaticZoom);
    float zoomTiles = zoom.framedTiles();
    const auto zoomRange = zoom.tileRange(state.automaticZoom);
    const auto setZoomTiles = [&](float tiles) {
        zoom.setFramedTiles(std::clamp(tiles, zoomRange.least, zoomRange.most));
        action.zoom = zoom;
    };
    if (state.canZoom && uiControls::slider(
            ui,
            "maker.camera.zoom",
            bounds(stepWidth + gap, zoomY, width - 2.0f * (stepWidth + gap), 24.0f),
            zoomTiles,
            zoomRange.least,
            zoomRange.most,
            false,
            canEdit,
            scale)) {
        setZoomTiles(zoomTiles);
    }
    const auto zoomBounds = [&](float offset, float y, float buttonWidth, float height) {
        return state.canZoom ? bounds(offset, y, buttonWidth, height) : UiRect {};
    };
    const bool canZoom = canEdit && state.canZoom;

    struct Control {
        UiControlRegion region;
        std::string_view label;
        // Set for the two choices, of which one is in force.
        std::optional<bool> chosen {};
    };
    const std::array controls {
        Control { { tiltMinus,
                    bounds(0.0f, tiltY, stepWidth, 24.0f),
                    canEdit && angles.pitchDegrees > 0.0f },
                  "-" },
        Control {
            { tiltPlus,
              bounds(width - stepWidth, tiltY, stepWidth, 24.0f),
              canEdit &&
                  angles.pitchDegrees < CameraAngles::maximumPitchDegrees },
            "+" },
        Control { { rotationMinus,
                    bounds(0.0f, rotateY, stepWidth, 24.0f),
                    canEdit && angles.yawDegrees > -180.0f },
                  "-" },
        Control { { rotationPlus,
                    bounds(width - stepWidth, rotateY, stepWidth, 24.0f),
                    canEdit && angles.yawDegrees < 180.0f },
                  "+" },
        Control { { resetAngles,
                    bounds(0.0f, 154.0f, width, 28.0f),
                    canEdit && state.angles.has_value() },
                  tr(MakerText::ResetAngles) },
        Control { { zoomMinus,
                    zoomBounds(0.0f, zoomY, stepWidth, 24.0f),
                    canZoom && zoomTiles > zoomRange.least },
                  "-" },
        Control { { zoomPlus,
                    zoomBounds(width - stepWidth, zoomY, stepWidth, 24.0f),
                    canZoom && zoomTiles < zoomRange.most },
                  "+" },
        Control { { automaticZoom,
                    zoomBounds(0.0f, 252.0f, half, 28.0f),
                    canZoom },
                  tr(MakerText::AutomaticZoom), !action.zoom },
        Control { { fixedZoom,
                    zoomBounds(half + gap, 252.0f, half, 28.0f),
                    canZoom },
                  tr(MakerText::FixedZoom), action.zoom.has_value() },
        Control { { fitSelection,
                    zoomBounds(0.0f, 286.0f, width, 28.0f),
                    canZoom && state.selectionZoom },
                  tr(MakerText::FitZoomToSelection) },
        Control {
            { detach,
              bounds(0.0f, detachY, state.detached ? half : width, 30.0f),
              !state.mouseCaptured && (state.canDetach || state.detached) },
            state.detached ? tr(MakerText::Reattach)
                           : tr(MakerText::DetachCamera) },
        Control { { resetPose,
                    state.detached ? bounds(half + gap, detachY, half, 30.0f)
                                   : UiRect {},
                    state.detached && !state.mouseCaptured },
                  tr(MakerText::ResetView) },
        Control {
            { cancel, bounds(0.0f, confirmY, half, 30.0f), !state.mouseCaptured },
            tr(CommonText::Cancel) },
        Control { { apply,
                    bounds(half + gap, confirmY, half, 30.0f),
                    !state.mouseCaptured },
                  tr(CommonText::Apply) },
    };
    std::array<UiControlRegion, controls.size()> regions;
    std::ranges::transform(controls, regions.begin(), &Control::region);
    const UiInteraction interaction = ui.resolveControls(
        "Maker Camera",
        regions,
        cameraDialogFocus_,
        state.mouseCaptured ? UiNavigation {} : input.navigation);
    cameraDialogFocus_ = interaction.focused;
    for (const auto& [region, label, chosen] : controls) {
        if (region.bounds.size.x <= 0.0f) continue;
        const auto tone = region.id == apply ? uiControls::ButtonTone::Accent : uiControls::ButtonTone::Normal;
        const auto face = uiControls::drawButtonSurface(ui, interaction, region.id,
            region.bounds, { .tone = tone, .selected = chosen.value_or(false),
                .enabled = region.enabled, .choice = chosen.has_value() }, scale);
        const auto labelBounds = uiControls::buttonLabelBounds(region.bounds, scale);
        ui.centeredText(labelBounds, label, face.ink,
            fitLabel(ui, label, 16.0f * scale, labelBounds.size.x));
    }

    const auto activated = interaction.activated;
    constexpr float step = 5.0f;
    const auto stepAngle = [&](float& angle,
                               float minimum,
                               float maximum,
                               UiControlId minus,
                               UiControlId plus) {
        if (activated != minus && activated != plus) return;
        angle = std::clamp(
            angle + (activated == plus ? step : -step), minimum, maximum);
        changed = true;
    };
    stepAngle(
        angles.pitchDegrees,
        0.0f,
        CameraAngles::maximumPitchDegrees,
        tiltMinus,
        tiltPlus);
    stepAngle(angles.yawDegrees, -180.0f, 180.0f, rotationMinus, rotationPlus);
    if (changed) action.angles = angles;
    if (activated == resetAngles) action.angles.reset();
    if (activated == zoomMinus) setZoomTiles(zoom.previousWholeTile());
    if (activated == zoomPlus) setZoomTiles(zoom.nextWholeTile());
    if (activated == automaticZoom) action.zoom.reset();
    if (activated == fixedZoom) action.zoom = zoom;
    if (activated == fitSelection) action.zoom = state.selectionZoom;
    if (activated == detach) action.command = Command::ToggleDetached;
    if (activated == resetPose) action.command = Command::ResetPose;
    if (activated == cancel) action.command = Command::Cancel;
    if (activated == apply) action.command = Command::Apply;

    const auto drawValue = [&](float y, std::string_view label, std::string_view value) {
        ui.text(position(y), label, ink, 16.0f * scale);
        const float labelWidth = ui.measureText(label, 16.0f * scale).x;
        const float size = fitLabel(ui, value, 15.0f * scale, std::max(1.0f, width - labelWidth - gap));
        ui.text(
            position(y) + Vec2 { width - ui.measureText(value, size).x, 0.0f },
            value,
            mutedInk,
            size);
    };
    const auto drawAngle = [&](float y, std::string_view label, float value) {
        char number[24];
        std::snprintf(
            number, sizeof(number), "%.1f\xc2\xb0", static_cast<double>(value));
        drawValue(y, label, number);
    };
    const CameraAngles current = action.angles.value_or(state.defaults);
    drawAngle(54.0f, tr(MakerText::Tilt), current.pitchDegrees);
    drawAngle(99.0f, tr(MakerText::Rotation), current.yawDegrees);
    ui.divider({ position(190.0f), { width, scale } });
    if (state.canZoom) {
        const BoardZoom framed = action.zoom.value_or(state.automaticZoom);
        const auto tiles = [&](float value) {
            char number[16];
            std::snprintf(number, sizeof(number), "%.4g",
                std::round(static_cast<double>(value) * 10.0) / 10.0);
            return joinText(ui.frameArena(), { number });
        };
        drawValue(199.0f, tr(MakerText::BoardZoom), trf(ui.frameArena(), MakerText::BoardZoomTiles,
            { { "width", tiles(framed.framedWidth()) }, { "height", tiles(framed.framedHeight()) } }));
        ui.divider({ position(190.0f + zoomHeight), { width, scale } });
    }
    const std::string_view hint = state.detached
        ? (state.mouseCaptured
               ? "Esc releases the mouse. WASD moves, Space/E goes up, Ctrl/Q "
                 "goes down, and Shift moves faster."
               : "Click the board to fly. WASD moves, Space/E goes up, Ctrl/Q "
                 "goes down, and Shift moves faster.")
        : state.canZoom
        ? tr(MakerText::BoardZoomHint)
        : "Tilt 0\xc2\xb0 looks straight down. The draft stores these angles "
          "when saved.";
    drawWrappedText(
        ui, bounds(0.0f, 240.0f + zoomHeight, width, 65.0f), hint, mutedInk, 13.0f * scale);
    ui.popClip();
    return action;
}

void MakerView::beginDraftDialog(
    MakerDraftDialogMode mode,
    std::string_view initialName)
{
    blurTileSearch();
    blurDraftName();
    savedPuzzlePicker_.reset();
    puzzleTileFilter_.reset();
    draftNameBounds_ = {};
    draftNamePressHandled_ = false;
    draftDialogFocus_ = 0;
    draftMode_ = mode;
    draftUsesPicker_ = mode == MakerDraftDialogMode::Load ||
        mode == MakerDraftDialogMode::ArchivedPuzzles ||
        mode == MakerDraftDialogMode::ArchivedScreens ||
        mode == MakerDraftDialogMode::OpenCampaign ||
        mode == MakerDraftDialogMode::GroundTexture ||
        mode == MakerDraftDialogMode::MeshModel ||
        mode == MakerDraftDialogMode::SelectorTarget;
    if (nameDialog(mode)) {
        const bool lectern = mode == MakerDraftDialogMode::LecternText;
        draftNameField_ = {};
        draftNameEdit_ = UiTextEdit(lectern ? std::numeric_limits<std::size_t>::max() : 256U);
        draftNameEdit_.setText(initialName);
        if (!lectern) draftNameEdit_.selectAll();
        draftNameFocused_ = true;
        draftDialogFocus_ = draftSubmitId;
        if (mode == MakerDraftDialogMode::NewCampaign) {
            draftWidth_ = CampaignLibrary::defaultScreenWidth;
            draftHeight_ = CampaignLibrary::defaultScreenHeight;
            draftDialogFocus_ = campaignNameId;
        }
    } else if (draftUsesPicker_) {
        draftPicker_.open(initialName);
    } else if (mode == MakerDraftDialogMode::ConfirmPurgePuzzle ||
               mode == MakerDraftDialogMode::ConfirmRemoveCampaign ||
               mode == MakerDraftDialogMode::ConfirmPublishToRepository) {
        draftDialogFocus_ = draftCancelId;
    } else if (mode == MakerDraftDialogMode::RecoverAutosave) {
        draftDialogFocus_ = draftSubmitId;
    } else if (mode == MakerDraftDialogMode::NewDraft) {
        draftWidth_ = MakerSession::defaultDraftWidth;
        draftHeight_ = MakerSession::defaultDraftHeight;
        resumeBoardSizeDialog();
    }
}

void MakerView::beginPuzzleTileFilter()
{
    draftPicker_.blurSearch();
    savedPuzzlePicker_ = std::move(draftPicker_);
    pendingTileFilter_ = puzzleTileFilter_;
    draftPicker_.open();
}

bool MakerView::closePuzzleTileFilter()
{
    if (!savedPuzzlePicker_) return false;
    draftPicker_ = std::move(*savedPuzzlePicker_);
    savedPuzzlePicker_.reset();
    return true;
}

namespace {

std::string_view puzzleTileLabel(TileType tile)
{
    if (tile == TileType::RotatorClockwise) return tr(MakerText::RotatorPlate);
    if (const auto* group = editorTilePalette::groupFor(tile))
        return editorTilePalette::localizedName(*group);
    return makerTileGuide::name(tile);
}

std::string_view puzzleTileSummary(
    UiContext& ui,
    const UiDialogLayout& layout,
    const MakerPuzzleTiles& filter)
{
    std::string_view summary;
    auto remaining = filter.count();
    for (const auto& tile : tileTypeDefinitions()) {
        if (remaining == 0) break;
        if (!filter.test(static_cast<std::size_t>(tile.type))) continue;
        const auto label = puzzleTileLabel(tile.type);
        if (!summary.empty()) {
            const auto width = ui.measureText(summary, 15.0f * layout.scale).x +
                ui.measureText(label, 15.0f * layout.scale).x;
            if (width + 44.0f * layout.scale > layout.content.size.x) {
                return joinText(ui.frameArena(), { summary, " +", remaining });
            }
        }
        summary = joinText(ui.frameArena(), { summary, summary.empty() ? "" : ", ", label });
        --remaining;
    }
    return summary;
}

} // namespace

void MakerView::drawPuzzleTileFilter(
    UiContext& ui,
    const UiDialogLayout& layout,
    std::span<const MakerPuzzleRow> puzzles,
    const MakerViewInput& input,
    const UiSearchPickerInput& pickerInput)
{
    // Offer tiles from both tabs, independent of the current puzzle name
    // search.
    MakerPuzzleTiles available;
    for (const auto& puzzle : puzzles)
        available |= puzzle.tiles;
    ArenaArray<UiSearchPickerEntry> entries(ui.frameArena(), available.count());
    for (const auto& tile : tileTypeDefinitions()) {
        if (available.test(static_cast<std::size_t>(tile.type)))
            entries.push_back(
                { .label = puzzleTileLabel(tile.type), .key = tile.name });
    }
    std::ranges::sort(entries, { }, &UiSearchPickerEntry::label);
    const float scale = layout.scale;
    const auto drawTile = [&](const UiSearchPickerEntry& entry,
                              UiRect row,
                              bool focused,
                              bool activated) {
        const auto tile = tileTypeFromName(entry.key);
        if (!tile) return;
        const auto index = static_cast<std::size_t>(*tile);
        bool checked = pendingTileFilter_.test(index);
        const UiRect icon { row.position + Vec2 { 4.0f, 4.0f } * scale,
                            Vec2 { 28.0f, 28.0f } * scale };
        drawTileThumbnail(ui, icon, *tile, 16.0f * scale, input);
        row.position.x += 34.0f * scale;
        row.size.x -= 34.0f * scale;
        if (uiControls::checkbox(
                ui,
                row,
                entry.label,
                checked,
                focused,
                activated,
                0.74f * scale,
                input.interactive))
            pendingTileFilter_.set(index, checked);
    };
    const auto summary = puzzleTileSummary(ui, layout, pendingTileFilter_);
    const auto result = draftPicker_.draw(
        ui,
        layout,
        {
            .scope = "maker.puzzle.tiles",
            .title = tr(MakerText::FilterByTiles),
            .submitLabel = tr(CommonText::Apply),
            .description = tr(MakerText::MatchAllTiles),
            .placeholder = tr(MakerText::SearchTiles),
            .emptyMessage = tr(MakerText::NoTilesUsed),
            .noMatchesMessage = tr(MakerText::NoMatchingTiles),
            .entries = entries,
            .secondaryLabel = tr(MakerText::Clear),
            .filterSummary = summary,
            .drawToggle = std::ref(drawTile),
        },
        pickerInput);
    using Command = UiSearchPickerResult::Command;
    if (result.command == Command::Secondary) {
        pendingTileFilter_.reset();
    } else if (
        result.command == Command::Cancel || result.command == Command::Apply) {
        (void)closePuzzleTileFilter();
        if (result.command == Command::Apply &&
            puzzleTileFilter_ != pendingTileFilter_) {
            puzzleTileFilter_ = pendingTileFilter_;
            draftPicker_.resetResults();
        }
        ui.cancelPointerInteraction();
    }
}

void MakerView::beginResizeBoardDialog(uint32_t width, uint32_t height)
{
    beginDraftDialog(MakerDraftDialogMode::ResizeBoard);
    resizeOriginalWidth_ = draftWidth_ = width;
    resizeOriginalHeight_ = draftHeight_ = height;
    resizeColumns_ = resizeRows_ = BoardResizeSide::End;
    resumeBoardSizeDialog();
}

BoardResize MakerView::boardResize() const
{
    const GridPosition before { static_cast<int>(resizeOriginalWidth_), static_cast<int>(resizeOriginalHeight_) };
    const GridPosition after { static_cast<int>(draftWidth_), static_cast<int>(draftHeight_) };
    return { { BoardResize::originFor(before.x, after.x, resizeColumns_),
               BoardResize::originFor(before.y, after.y, resizeRows_) },
             after };
}

void MakerView::resumeBoardSizeDialog()
{
    draftDialogFocus_ = draftSubmitId;
}

void MakerView::blurDraftName()
{
    draftPicker_.blurSearch();
    draftNameFocused_ = false;
    draftNameCaret_ = {};
    draftNameEdit_.clearComposition();
}

bool MakerView::focusDraftSearch()
{
    if (!draftUsesPicker_) return false;
    draftPicker_.focusSearch();
    return true;
}

bool MakerView::handleDraftNamePress(
    UiContext& ui,
    Vec2 position,
    bool extendSelection)
{
    if (draftUsesPicker_)
        return draftPicker_.handleSearchPress(ui, position, extendSelection);
    if (draftNameBounds_.size.x <= 0.0f || draftNameBounds_.size.y <= 0.0f)
        return false;
    draftNamePressHandled_ = true;
    if (ui.contains(draftNameBounds_, position)) {
        draftNameFocused_ = true;
        draftDialogFocus_ = draftMode_ == MakerDraftDialogMode::NewCampaign ? campaignNameId : draftSubmitId;
        draftNameField_.placeCaret(
            ui,
            draftNameBounds_,
            draftNameEdit_,
            draftNameTextSize_,
            position,
            extendSelection);
        return true;
    }
    const bool wasFocused = draftNameFocused_;
    blurDraftName();
    return wasFocused;
}

MakerDraftDialogAction MakerView::submitDraftName() const
{
    if (draftUsesPicker_ ||
        (draftMode_ != MakerDraftDialogMode::LecternText && draftNameEdit_.text().empty()) ||
        !draftNameEdit_.composition().text.empty())
        return {};
    MakerDraftDialogAction action { MakerDraftDialogAction::Command::Submit, draftNameEdit_.text() };
    if (draftMode_ == MakerDraftDialogMode::NewCampaign) {
        action.width = draftWidth_;
        action.height = draftHeight_;
    }
    return action;
}

MakerDraftDialogAction MakerView::drawDraftDialog(
    UiContext& ui,
    Vec2 viewport,
    float scale,
    const MakerDraftDialogState& state,
    const MakerViewInput& input)
{
    const UiContext::PlainStyle plain(ui);
    using Command = MakerDraftDialogAction::Command;
    const bool enterName = nameDialog(state.mode);
    const bool chooseTarget =
        state.mode == MakerDraftDialogMode::SelectorTarget;
    const bool chooseCampaign =
        state.mode == MakerDraftDialogMode::OpenCampaign;
    const bool chooseTexture = state.mode == MakerDraftDialogMode::GroundTexture;
    const bool chooseMesh = state.mode == MakerDraftDialogMode::MeshModel;
    const bool archivedPuzzles = state.mode == MakerDraftDialogMode::ArchivedPuzzles;
    const bool archivedScreens = state.mode == MakerDraftDialogMode::ArchivedScreens;
    DraftDialogCopy copy = draftDialogCopy(state.mode, state.overworld, state.bundledCampaign);
    if (chooseTexture) {
        const std::array titles { tr(MakerText::ChooseRedTexture),
                                  tr(MakerText::ChooseGreenTexture),
                                  tr(MakerText::ChooseBlueTexture),
                                  tr(MakerText::ChooseAlphaTexture),
                                  tr(MakerText::ChooseBlendMask) };
        if (state.groundField < titles.size()) copy.title = titles[state.groundField];
    }
    if (state.mode == MakerDraftDialogMode::Campaigns) {
        const float extraRow = state.canPublishToRepository ? 41.0f : 0.0f;
        const auto dialog = UiDialogLayout::centered(
            viewport, scale, { 500, 589 + extraRow }, 617 + extraRow);
        if (dialog.scale <= 0.0f) return {};
        const bool inCampaign = !state.campaignName.empty();
        const UiContext::Popup popup(ui, UiPopup::MakerDraft);
        dialog.draw(ui, copy.title);
        const auto& bounds = dialog.content;
        const float unit = dialog.scale;
        const auto location = inCampaign
            ? trf(ui.frameArena(), MakerText::EditingCampaign,
                  { { "name", state.campaignName } })
            : tr(MakerText::EditingStandaloneDrafts);
        ui.text(
            bounds.position,
            location,
            ink,
            fitLabel(ui, location, 19.0f * unit, bounds.size.x));
        struct Action {
            Command command;
            std::string_view label;
            bool enabled;
        };
        const std::array campaignActions {
            Action {
                Command::NewCampaign, tr(MakerText::CreateCampaign), true },
            Action { Command::CampaignFromOverworld,
                     tr(MakerText::CreateFromThisOverworld),
                     !inCampaign && state.overworld },
            Action { Command::OpenCampaign, tr(MakerText::OpenCampaign), true },
            Action { Command::SaveCampaign,
                     tr(MakerText::SaveCampaignForPlay),
                     inCampaign },
            Action { Command::SubmitCampaign,
                     tr(MakerText::SubmitCampaign),
                     inCampaign },
            Action { Command::StandaloneDrafts,
                     tr(MakerText::ReturnToStandaloneDrafts),
                     inCampaign },
            Action {
                Command::Rename, tr(MakerText::RenameCampaign), inCampaign },
            Action { Command::Delete,
                     state.bundledCampaign
                         ? tr(MakerText::RestoreShippedCampaignTitle)
                         : tr(MakerText::DeleteCampaignTitle),
                     inCampaign },
        };
        FrameArray<Action> actions(ui.frameArena(), campaignActions.size() + 3);
        for (const auto& action : campaignActions) actions.push_back(action);
        if (state.canPublishToRepository)
            actions.push_back({ Command::PublishToRepository,
                                tr(MakerText::PublishToRepositoryTitle),
                                true });
        actions.push_back({ Command::BrowseArchivedPuzzles,
                            tr(MakerText::ArchivedPuzzles),
                            true });
        actions.push_back({ Command::Cancel, tr(CommonText::Back), true });
        FrameArray<UiControlRegion> regions(ui.frameArena(), actions.size());
        for (std::size_t i = 0; i < actions.size(); ++i) {
            UiRect button = actions[i].command == Command::BrowseArchivedPuzzles
                ? dialog.footerButton(160, 106)
                : i + 1 == actions.size() ? dialog.footerButton(96)
                : UiRect { bounds.position +
                               Vec2 { 0.0f,
                                      (34.0f + 41.0f * static_cast<float>(i)) *
                                          unit },
                           { bounds.size.x, 34.0f * unit } };
            regions.push_back({ static_cast<UiControlId>(i + 1), button, actions[i].enabled });
        }
        auto navigation = input.navigation;
        if (ui.mousePressPosition()) navigation = {};
        const auto interaction = ui.resolveControls(
            copy.scope, regions, draftDialogFocus_, navigation);
        draftDialogFocus_ = interaction.focused;
        for (std::size_t i = 0; i < actions.size(); ++i) {
            const auto& row = regions[i];
            const auto tone = actions[i].command == Command::Delete
                ? uiControls::ButtonTone::Danger : uiControls::ButtonTone::Normal;
            if (uiControls::button(ui, interaction, row.id, row.bounds, actions[i].label,
                    tone, 0.8f * unit, row.enabled))
                return { .command = actions[i].command };
        }
        drawWrappedText(
            ui,
            { bounds.position + Vec2 { 0, (370 + extraRow) * unit },
              { bounds.size.x, 88 * unit } },
            state.error.empty() ? state.campaignStatus : state.error,
            state.error.empty() ? mutedInk : errorInk,
            16 * unit);
        return {};
    }
    if (state.mode == MakerDraftDialogMode::Load || chooseTarget || chooseCampaign || chooseTexture || chooseMesh ||
        archivedPuzzles || archivedScreens) {
        const bool puzzleTabs = (!state.puzzles.empty() || state.names.empty()) &&
            (chooseTarget || (state.mode == MakerDraftDialogMode::Load && !state.overworld));
        const bool archiveTabs = archivedPuzzles && state.repositoryArchive;
        const float height = (chooseTarget ? 490.0f : 432.0f) + (puzzleTabs || archiveTabs ? 40.0f : 0.0f);
        const auto dialog = UiDialogLayout::centered(
            viewport,
            scale,
            { 510.0f, height },
            chooseTarget || puzzleTabs || archivedPuzzles || archivedScreens ? height + 30.0f : 260.0f);
        const UiContext::Popup popup(ui, UiPopup::MakerDraft);
        const UiSearchPickerInput pickerInput {
            .navigation = input.navigation,
            .wheelPosition = input.wheelPosition,
            .wheelY = input.wheelY,
            .extendSelection = input.extendTextSelection,
            .interactive = input.interactive,
            .rowActionStep = input.pickerRowActionStep,
            .doubleClick = state.mode == MakerDraftDialogMode::Load &&
                input.primaryReleaseClicks >= 2,
        };
        if (savedPuzzlePicker_) {
            drawPuzzleTileFilter(ui, dialog, state.puzzles, input, pickerInput);
            return { };
        }
        ArenaArray<UiSearchPickerEntry> entries(
            ui.frameArena(), state.puzzles.size() + state.archivedPuzzles.size());
        for (const auto& puzzle : state.puzzles) {
            if ((puzzle.tiles & puzzleTileFilter_) != puzzleTileFilter_) continue;
            entries.push_back({ .label = puzzle.name, .key = puzzle.id,
                .tab = puzzle.defaultPuzzle ? 1U : 0U,
                .canDelete = !puzzle.shippedPuzzle });
        }
        for (const auto& puzzle : state.archivedPuzzles) {
            entries.push_back({ .label = puzzle.name, .key = puzzle.key, .tab = puzzle.repositoryId ? 1U : 0U });
        }
        std::string_view description;
        if (chooseTarget) {
            if (state.missingSelectorTarget)
                description = tr(MakerText::AttachedSavedPuzzleMissingProblem);
            else if (state.legacySelectorTarget)
                description = tr(MakerText::AttachedToALegacyPuzzle);
            else if (state.pendingName.empty())
                description = tr(MakerText::NoPuzzleAttached);
            else
                description = trf(
                    ui.frameArena(), MakerText::AttachedTo, { { "name", state.pendingName } });
        }
        const auto summary = puzzleTileSummary(ui, dialog, puzzleTileFilter_);
        const auto result = draftPicker_.draw(
            ui,
            dialog,
            {
                .scope = copy.scope,
                .title = copy.title,
                .submitLabel = copy.submitLabel,
                .choices = state.names,
                .currentChoice = state.missingSelectorTarget
                    ? std::string_view {}
                    : state.pendingName,
                .emptyChoiceLabel = chooseTarget &&
                        (!state.pendingName.empty() ||
                         state.legacySelectorTarget ||
                         state.missingSelectorTarget)
                    ? tr(MakerText::DetachPuzzle)
                    : "",
                .description = description,
                .placeholder = archivedPuzzles
                    ? tr(MakerText::SearchArchivedPuzzles)
                    : archivedScreens ? tr(MakerText::SearchArchivedScreens)
                    : chooseCampaign  ? tr(MakerText::SearchCampaigns)
                    : chooseTexture   ? tr(MakerText::SearchTextures)
                    : chooseMesh      ? tr(MakerText::SearchMeshes)
                    : puzzleTabs      ? tr(MakerText::SearchPuzzles)
                    : chooseTarget    ? tr(MakerText::SearchSavedPuzzles)
                                      : tr(MakerText::SearchSavedDrafts),
                .emptyMessage = archivedPuzzles
                    ? tr(MakerText::NoArchivedPuzzlesHere)
                    : archivedScreens
                    ? tr(MakerText::NoArchivedScreensInThisOverworld)
                    : chooseCampaign ? tr(MakerText::NoCampaignsAvailable)
                    : chooseTexture  ? tr(MakerText::NoTexturesAvailable)
                    : chooseMesh     ? tr(MakerText::NoMeshesAvailable)
                    : puzzleTabs     ? tr(MakerText::NoPuzzlesInThisTab)
                    : chooseTarget   ? tr(MakerText::NoSavedPuzzlesYet)
                                     : tr(MakerText::NoSavedDraftsYet),
                .noMatchesMessage = archivedScreens
                    ? tr(MakerText::NoMatchingScreens)
                    : archivedPuzzles ? tr(MakerText::NoMatchingPuzzles)
                    : chooseCampaign  ? tr(MakerText::NoMatchingCampaigns)
                    : chooseTexture   ? tr(MakerText::NoMatchingTextures)
                    : chooseMesh      ? tr(MakerText::NoMatchingMeshes)
                    : puzzleTabs      ? tr(MakerText::NoMatchingPuzzles)
                    : chooseTarget    ? tr(MakerText::NoMatchingPuzzles)
                                      : tr(MakerText::NoMatchingDrafts),
                .error = state.error,
                .rowRenameLabel = state.mode == MakerDraftDialogMode::Load
                    ? tr(CommonText::Rename)
                    : "",
                .rowDeleteLabel =
                    state.mode == MakerDraftDialogMode::Load || archivedPuzzles
                    ? tr(CommonText::Delete)
                    : "",
                .selectEmptyChoiceInitially = state.missingSelectorTarget,
                .tabs = archiveTabs ? std::array<
                                          std::string_view,
                                          2> { tr(MakerText::SharedDrafts),
                                               tr(MakerText::Repository) }
                    : puzzleTabs ? std::array<
                                       std::string_view,
                                       2> { tr(MakerText::SavedPuzzles),
                                            tr(MakerText::DefaultPuzzles) }
                                 : std::array<std::string_view, 2> {},
                .entries = entries,
                .secondaryLabel =
                    puzzleTabs ? tr(MakerText::ArchivedPuzzles) : "",
                .filterLabel = puzzleTabs ? tr(MakerText::FilterByTiles) : "",
                .filterSummary = summary,
            },
            pickerInput);
        if (result.command == UiSearchPickerResult::Command::Filter)
            return { .command = Command::FilterPuzzleTiles };
        if (result.command == UiSearchPickerResult::Command::Cancel)
            return { .command = Command::Cancel };
        if (result.command == UiSearchPickerResult::Command::Secondary)
            return { .command = Command::BrowseArchivedPuzzles };
        if (result.command == UiSearchPickerResult::Command::Choose) {
            return { .command = Command::Submit, .name = std::string(result.choice), .puzzleId = std::string(result.key) };
        }
        if (result.command == UiSearchPickerResult::Command::Rename) {
            return { .command = Command::Rename, .name = std::string(result.choice), .puzzleId = std::string(result.key) };
        }
        if (result.command == UiSearchPickerResult::Command::Delete) {
            return { .command = Command::Delete, .name = std::string(result.choice), .puzzleId = std::string(result.key) };
        }
        return {};
    }
    const bool resize = state.mode == MakerDraftDialogMode::ResizeBoard;
    const bool newCampaign = state.mode == MakerDraftDialogMode::NewCampaign;
    const bool chooseDimensions =
        newCampaign || resize || state.mode == MakerDraftDialogMode::NewDraft;
    const bool discardForNew = state.mode == MakerDraftDialogMode::DiscardNew;
    const bool crop = state.mode == MakerDraftDialogMode::ConfirmCrop;
    const bool deleteLayer =
        state.mode == MakerDraftDialogMode::ConfirmDeleteLayer;
    const bool deleteDraft = state.mode == MakerDraftDialogMode::DeleteDraft;
    const bool purgePuzzle = state.mode == MakerDraftDialogMode::ConfirmPurgePuzzle;
    const bool removeCampaign = state.mode == MakerDraftDialogMode::ConfirmRemoveCampaign;
    const bool publishToRepository = state.mode == MakerDraftDialogMode::ConfirmPublishToRepository;
    const bool recovering = state.mode == MakerDraftDialogMode::RecoverAutosave;
    const bool discardingAutosave =
        state.mode == MakerDraftDialogMode::DiscardAutosave;
    const bool previewingResize = resize || crop;
    const bool confirmation = !enterName && !chooseDimensions;
    const bool tallConfirmation = deleteLayer || deleteDraft || purgePuzzle || recovering || removeCampaign || publishToRepository;
    const float preferredHeight = newCampaign ? 370.0f
        : chooseDimensions                        ? 278.0f
        : tallConfirmation                         ? 286.0f
                                                   : 230.0f;
    const UiRect previewPanel = previewingResize
        ? state.resizePreviewPanel.value_or(layout(viewport, scale).palette)
        : UiRect {};
    const float previewPanelHeight = crop ? 300.0f : 400.0f;
    const auto dialog = UiDialogLayout::centered(
        viewport,
        scale,
        { 510.0f, preferredHeight },
        chooseDimensions || tallConfirmation ? preferredHeight + 30.0f : 260.0f);
    scale = previewingResize
        ? std::min({ scale,
                     previewPanel.size.x / 190.0f,
                     previewPanel.size.y / previewPanelHeight })
        : dialog.scale;
    if (scale <= 0.0f) return {};

    const float inset = (previewingResize ? 14.0f : 20.0f) * scale;
    const UiRect panel = previewingResize
        ? UiRect { previewPanel.position,
                   { previewPanel.size.x, previewPanelHeight * scale } }
        : dialog.panel;
    const float contentX = panel.position.x + inset;
    const float contentWidth = panel.size.x - inset * 2.0f;
    const float buttonY = panel.position.y + panel.size.y - 54.0f * scale;
    const float centeredSubmitWidth = confirmation ? 166.0f : 110.0f;
    const float submitWidth = crop ? contentWidth : contentWidth * 0.53f;
    const UiRect submitButton = previewingResize
        ? UiRect { { contentX + contentWidth - submitWidth, buttonY },
                   { submitWidth, 34.0f * scale } }
        : dialog.footerButton(centeredSubmitWidth);
    const UiRect cancelButton = crop
        ? UiRect { { contentX, buttonY - 42.0f * scale },
                   { contentWidth, 34.0f * scale } }
        : resize ? UiRect { { contentX, buttonY },
                            { contentWidth - submitWidth - 8.0f * scale,
                              34.0f * scale } }
                 : dialog.footerButton(96.0f, centeredSubmitWidth + 10.0f);
    auto discardButton = dialog.footerButton(132.0f);
    discardButton.position.x = contentX;
    if (previewingResize)
        ui.paperRect(previewPanel, chrome, UiPaper::Strip, scale);
    const UiContext::Popup popup(ui, UiPopup::MakerDraft);
    if (previewingResize) {
        drawDialogPanel(ui, panel, copy.title, inset, scale);
        ui.pushClip(previewPanel);
    } else {
        dialog.draw(ui, copy.title);
    }

    if (enterName) {
        const bool saveDraft = state.mode == MakerDraftDialogMode::Save ||
            state.mode == MakerDraftDialogMode::RenameDraft;
        const bool campaignName =
            state.mode == MakerDraftDialogMode::NewCampaign ||
            state.mode == MakerDraftDialogMode::RenameCampaign ||
            state.mode == MakerDraftDialogMode::CampaignFromOverworld;
        const bool lectern = state.mode == MakerDraftDialogMode::LecternText;
        const std::array brushLabels { tr(MakerText::RadiusRange),
                                       tr(MakerText::HardnessRange),
                                       tr(MakerText::OpacityRange) };
        const std::string_view label = lectern
            ? R"(Message (use \n for a new line))"
            : state.mode == MakerDraftDialogMode::RenameGroundMap
            ? tr(MakerText::MapName)
            : state.mode == MakerDraftDialogMode::MeshValue
            ? makerMeshFieldInfo(state.meshField).label
            : state.mode == MakerDraftDialogMode::GroundBrushValue &&
                state.groundField < brushLabels.size()
            ? brushLabels[state.groundField]
            : campaignName ? tr(MakerText::CampaignName)
            : saveDraft    ? (state.overworld ? tr(MakerText::OverworldName)
                                              : tr(MakerText::DraftName))
                           : tr(MakerText::GroupName);
        const UiRect labelBounds { { contentX,
                                     panel.position.y + 63.0f * scale },
                                   { contentWidth, 21.0f * scale } };
        ui.pushClip(labelBounds);
        ui.text(labelBounds.position, label, mutedInk, 15.0f * scale);
        ui.popClip();
        draftNameBounds_ = {
            { contentX, panel.position.y + 86.0f * scale },
            { contentWidth, 38.0f * scale },
        };
        draftNameTextSize_ = 18.0f * scale;
        const bool pressHandled = std::exchange(draftNamePressHandled_, false);
        if (const auto press = ui.mousePressPosition();
            press && !pressHandled) {
            if (ui.contains(draftNameBounds_, *press)) {
                draftNameFocused_ = true;
                draftDialogFocus_ = newCampaign ? campaignNameId : draftSubmitId;
            } else {
                blurDraftName();
            }
        }
        draftNameCaret_ =
            draftNameField_
                .draw(
                    ui,
                    "maker.draft.name",
                    draftNameBounds_,
                    draftNameEdit_,
                    {
                        .focused = draftNameFocused_,
                        .extendSelection = input.extendTextSelection,
                        .pressAlreadyHandled = pressHandled,
                        .placeholder = lectern
                            ? tr(MakerText::WriteTheMessageForThisLectern)
                            : state.mode ==
                                MakerDraftDialogMode::RenameGroundMap
                            ? tr(MakerText::NameThisMap)
                            : state.mode ==
                                    MakerDraftDialogMode::GroundBrushValue ||
                                state.mode == MakerDraftDialogMode::MeshValue
                            ? tr(MakerText::EnterANumber)
                            : campaignName ? tr(MakerText::NameThisCampaign)
                            : saveDraft    ? tr(MakerText::NameThisDraft)
                                           : tr(MakerText::NameThisGroup),
                        .textSize = draftNameTextSize_,
                    })
                .caret;
        if (newCampaign) {
            ui.text(
                { contentX, panel.position.y + 138.0f * scale },
                tr(MakerText::OverworldScreenSizeTiles),
                mutedInk,
                15.0f * scale);
        }
    } else if (confirmation) {
        FrameArena& arena = ui.frameArena();
        std::string_view message;
        if (recovering) {
            message = state.canRecoverAutosave
                ? trf(arena, MakerText::RecoverAutosaveBody,
                      { { "name", state.pendingName } })
                : tr(MakerText::MakerFoundAnAutosaveItCould);
            if (state.otherAutosaveAvailable) {
                message = joinText(arena, { message, " ", tr(state.overworld
                           ? MakerText::PuzzleAutosaveAlsoAvailable
                           : MakerText::OverworldAutosaveAlsoAvailable) });
            }
        } else if (discardingAutosave) {
            message =
                trf(arena, MakerText::RemoveAutosaveQuestion,
                    { { "name", state.pendingName } });
        } else if (removeCampaign) {
            message =
                trf(arena, state.bundledCampaign ? MakerText::RestoreCampaignBody
                                          : MakerText::DeleteCampaignBody,
                    { { "name", state.pendingName } });
        } else if (publishToRepository) {
            message = tr(MakerText::UpdateTheOfficialCampaignSDisplay);
        } else if (purgePuzzle) {
            message = trf(arena, state.repositoryArchive ? MakerText::PurgeFromRepositoryArchive
                                        : MakerText::PurgeFromDraftArchive,
                { { "name", state.pendingName } });
        } else if (deleteDraft) {
            message =
                trf(arena, state.overworld ? MakerText::DeleteSavedOverworldQuestion
                                    : MakerText::DeleteSavedPuzzleQuestion,
                    { { "name", state.pendingName } });
        } else if (discardForNew) {
            message =
                trf(arena, MakerText::DiscardForNewQuestion,
                    { { "width", draftWidth_ }, { "height", draftHeight_ } });
        } else if (crop) {
            message =
                trn(arena, MakerText::CropRemovesTiles,
                    static_cast<long long>(state.removedTileCount),
                    { { "width", draftWidth_ }, { "height", draftHeight_ } });
        } else if (deleteLayer) {
            message =
                trf(arena, state.overworld ? MakerText::DeleteLayerOverworldQuestion
                                    : MakerText::DeleteLayerQuestion,
                    { { "layer", state.layer + 1 } });
            struct Loss {
                std::size_t count;
                MakerText text;
            };
            const std::array losses {
                Loss { state.removedTileCount, MakerText::LossTiles },
                Loss { state.removedSelectorCount, MakerText::LossSelectors },
                Loss { state.removedDecorationCount,
                       MakerText::LossDecorations },
                Loss { state.removedElevatorStopCount,
                       MakerText::LossElevatorStops },
            };
            std::string_view removed;
            for (const auto& loss : losses) {
                if (!loss.count) continue;
                removed = joinText(arena, { removed, removed.empty() ? std::string_view() : tr(MakerText::ListSeparator),
                    trn(arena, loss.text, static_cast<long long>(loss.count)) });
            }
            if (!removed.empty()) {
                message = joinText(arena, { message, " ", trf(arena, MakerText::ThisRemoves, { { "items", removed } }) });
            }
            if (state.removesWaterLayer) {
                message = joinText(arena, { message, " ", tr(MakerText::WaterLayerWillBeCleared) });
            }
        } else if (state.mode == MakerDraftDialogMode::Overwrite) {
            message =
                trf(arena, MakerText::ReplaceSavedDraftQuestion,
                    { { "name", state.pendingName } });
        } else {
            message =
                trf(arena, MakerText::LoadAndDiscardQuestion,
                    { { "name", state.pendingName } });
        }
        drawWrappedText(
            ui,
            { { contentX, panel.position.y + 65.0f * scale },
              { contentWidth,
                (tallConfirmation ? 122.0f
                     : crop       ? 67.0f
                                  : 58.0f) *
                    scale } },
            message,
            mutedInk,
            17.0f * scale);
    }

    const bool submitEnabled =
        (!enterName || state.mode == MakerDraftDialogMode::LecternText || !draftNameEdit_.text().empty()) &&
        (!recovering || state.canRecoverAutosave);
    UiNavigation navigation = input.navigation;
    if (ui.mousePressPosition()) navigation = {};
    const bool waitingForName = enterName && draftNameFocused_ &&
        !submitEnabled && draftDialogFocus_ == draftSubmitId &&
        !navigation.previous && !navigation.next;
    if (waitingForName) navigation.activate = false;
    FrameArray<UiControlRegion> regions(ui.frameArena(), 13);
    if (newCampaign) regions.push_back({ campaignNameId, draftNameBounds_ });
    const auto dimensionButton = [&](float y, bool increase) -> UiRect {
        if (resize) {
            return { { contentX + contentWidth -
                           (increase ? 28.0f : 104.0f) * scale,
                       panel.position.y + y * scale },
                     { 28.0f * scale, 30.0f * scale } };
        }
        const float offset = increase ? 36.0f : 120.0f;
        return { { contentX + contentWidth - offset * scale,
                   panel.position.y + y * scale },
                 { 36.0f * scale, 34.0f * scale } };
    };
    const float widthRow = newCampaign ? 165.0f : resize ? 63.0f : 65.0f;
    const float heightRow = newCampaign ? 211.0f : resize ? 165.0f : 111.0f;
    // One axis of the board: its length, and the side a resize works from.
    struct Dimension {
        std::string_view label;
        std::string_view sliderId;
        float row;
        uint32_t& length;
        uint32_t original;
        BoardResizeSide& side;
        UiControlId firstSideId;
        std::array<std::string_view, 3> sideLabels;
        uint32_t most;
        uint32_t step;
    };
    const std::array dimensionButtons {
        UiControlRegion { widthDecreaseId, dimensionButton(widthRow, false) },
        UiControlRegion { widthIncreaseId, dimensionButton(widthRow, true) },
        UiControlRegion { heightDecreaseId, dimensionButton(heightRow, false) },
        UiControlRegion { heightIncreaseId, dimensionButton(heightRow, true) },
    };
    constexpr auto minimumDimension = MakerSession::minDraftDimension;
    constexpr auto maximumDimension = MakerSession::maxDraftDimension;
    const auto most = [&](uint32_t original) {
        return resize ? std::max(maximumDimension, original) : maximumDimension;
    };
    const auto step = [&](BoardResizeSide side) {
        return resize && side == BoardResizeSide::Both ? 2U : 1U;
    };
    const std::array dimensions {
        Dimension { tr(MakerText::Width), "maker.draft.width", widthRow, draftWidth_, resizeOriginalWidth_,
            resizeColumns_, firstColumnSideId,
            { tr(MakerText::ResizeLeft), tr(MakerText::ResizeBothSides), tr(MakerText::ResizeRight) },
            most(resizeOriginalWidth_), step(resizeColumns_) },
        Dimension { tr(MakerText::Height), "maker.draft.height", heightRow, draftHeight_, resizeOriginalHeight_,
            resizeRows_, firstRowSideId,
            { tr(MakerText::ResizeTop), tr(MakerText::ResizeBothSides), tr(MakerText::ResizeBottom) },
            most(resizeOriginalHeight_), step(resizeRows_) },
    };
    const auto setLength = [&](const Dimension& dimension, uint32_t length) {
        dimension.length = !resize ? length : BoardResize::reachableLength(dimension.original, length,
            dimension.side, minimumDimension, dimension.most);
    };
    const auto sideButton = [&](const Dimension& dimension, std::size_t index) -> UiRect {
        const float gap = 6.0f * scale;
        const float width = (contentWidth - 2.0f * gap) / 3.0f;
        return { { contentX + static_cast<float>(index) * (width + gap),
                   panel.position.y + (dimension.row + 61.0f) * scale },
                 { width, 28.0f * scale } };
    };
    if (chooseDimensions) {
        const auto slider = [&](const Dimension& dimension) {
            const float y = dimension.row;
            const UiRect bounds = resize
                ? UiRect { { contentX + 7.0f * scale,
                             panel.position.y + (y + 33.0f) * scale },
                           { contentWidth - 14.0f * scale, 22.0f * scale } }
                : UiRect { { contentX + 78.0f * scale,
                             panel.position.y + (y + 1.0f) * scale },
                           { contentWidth - 218.0f * scale, 32.0f * scale } };
            float value = static_cast<float>(dimension.length);
            if (uiControls::slider(
                    ui,
                    dimension.sliderId,
                    bounds,
                    value,
                    static_cast<float>(minimumDimension),
                    static_cast<float>(dimension.most),
                    false,
                    true,
                    scale)) {
                setLength(dimension, static_cast<uint32_t>(std::lround(value)));
            }
        };
        for (std::size_t index = 0; index < dimensions.size(); ++index) {
            const auto& dimension = dimensions[index];
            slider(dimension);
            auto decrease = dimensionButtons[2 * index];
            auto increase = dimensionButtons[2 * index + 1];
            decrease.enabled = dimension.length >= minimumDimension + dimension.step;
            increase.enabled = dimension.length + dimension.step <= dimension.most;
            regions.push_back(decrease);
            regions.push_back(increase);
            if (!resize) continue;
            for (std::size_t side = 0; side < dimension.sideLabels.size(); ++side)
                regions.push_back({ dimension.firstSideId + side, sideButton(dimension, side) });
        }
    }
    constexpr UiControlId discardAutosaveId = 7;
    regions.push_back({ draftCancelId, cancelButton });
    regions.push_back({ draftSubmitId, submitButton, submitEnabled });
    if (recovering) regions.push_back({ discardAutosaveId, discardButton });
    const UiInteraction interaction =
        ui.resolveControls(copy.scope, regions, draftDialogFocus_, navigation);
    if (!waitingForName || interaction.pressed != 0 ||
        interaction.activated != 0) {
        draftDialogFocus_ = interaction.focused;
    }
    if (newCampaign && (navigation.next || navigation.previous || interaction.activated == campaignNameId)) {
        if (draftDialogFocus_ == campaignNameId) draftNameFocused_ = true;
        else blurDraftName();
    }

    if (previewingResize) {
        const auto drawSwatch =
            [&](float y, Vec4 color, std::string_view label) {
                const Vec2 position { contentX, panel.position.y + y * scale };
                ui.paperRect(
                    { position + Vec2 { 0.0f, 3.0f } * scale,
                      Vec2 { 11.0f, 11.0f } * scale },
                    color, UiPaper::Swatch, scale);
                ui.text(
                    position + Vec2 { 18.0f, 0.0f } * scale,
                    label,
                    ink,
                    15.0f * scale);
            };
        drawSwatch(
            crop ? 136.0f : 272.0f,
            removedTileInk,
            tr(MakerText::RemovedTiles));
        drawSwatch(
            crop ? 157.0f : 293.0f, addedTileInk, tr(MakerText::AddedGround));
    }
    const float errorY = panel.position.y +
        (newCampaign            ? 255.0f
             : resize           ? 315.0f
             : tallConfirmation ? 190.0f
             : crop             ? 178.0f
             : chooseDimensions ? 155.0f
                                : 130.0f) *
            scale;
    const float errorBottom = crop ? cancelButton.position.y : buttonY;
    drawWrappedText(
        ui,
        { { contentX, errorY },
          { contentWidth, errorBottom - errorY - 5.0f * scale } },
        state.error,
        errorInk,
        15.0f * scale);
    const auto drawButton = [&](UiControlId id,
                                UiRect bounds,
                                std::string_view label,
                                uiControls::ButtonTone tone,
                                bool enabled) {
        return uiControls::button(ui, interaction, id, bounds, label, tone, 0.76f * scale, enabled);
    };
    if (chooseDimensions) {
        for (std::size_t index = 0; index < dimensions.size(); ++index) {
            const auto& dimension = dimensions[index];
            const auto& decrease = dimensionButtons[2 * index];
            const auto& increase = dimensionButtons[2 * index + 1];
            if (drawButton(
                    decrease.id,
                    decrease.bounds,
                    "\xe2\x88\x92",
                    uiControls::ButtonTone::Normal,
                    dimension.length >= minimumDimension + dimension.step))
                dimension.length -= dimension.step;
            if (drawButton(
                    increase.id,
                    increase.bounds,
                    "+",
                    uiControls::ButtonTone::Normal,
                    dimension.length + dimension.step <= dimension.most))
                dimension.length += dimension.step;
            for (std::size_t side = 0; resize && side < dimension.sideLabels.size(); ++side) {
                if (interaction.activated != dimension.firstSideId + side) continue;
                dimension.side = static_cast<BoardResizeSide>(side);
                setLength(dimension, dimension.length);
            }
            for (std::size_t side = 0; resize && side < dimension.sideLabels.size(); ++side) {
                const auto id = dimension.firstSideId + side;
                const UiRect bounds = sideButton(dimension, side);
                const auto face = uiControls::drawButtonSurface(ui, interaction, id, bounds,
                    { .selected = dimension.side == static_cast<BoardResizeSide>(side), .choice = true }, scale);
                const auto labelBounds = uiControls::buttonLabelBounds(bounds, scale);
                ui.centeredText(labelBounds, dimension.sideLabels[side], face.ink,
                    fitLabel(ui, dimension.sideLabels[side], 15.0f * scale, labelBounds.size.x));
            }
            ui.text(
                { contentX, decrease.bounds.position.y + 6.0f * scale },
                dimension.label,
                ink,
                18.0f * scale);
            const Vec2 numberPosition = decrease.bounds.position +
                Vec2 { decrease.bounds.size.x, 0.0f };
            ui.centeredText(
                { numberPosition,
                  { increase.bounds.position.x - numberPosition.x,
                    decrease.bounds.size.y } },
                joinText(ui.frameArena(), { dimension.length }),
                ink,
                20.0f * scale);
        }
    }
    const bool cancel = drawButton(
        draftCancelId,
        cancelButton,
        recovering ? tr(MakerText::BackToTitle) : tr(CommonText::Cancel),
        uiControls::ButtonTone::Normal,
        true);
    if (recovering &&
        drawButton(
            discardAutosaveId,
            discardButton,
            tr(MakerText::DiscardAutosaveTitle),
            uiControls::ButtonTone::Danger,
            true)) {
        return { .command = Command::Discard };
    }
    const bool submit = drawButton(
        draftSubmitId,
        submitButton,
        copy.submitLabel,
        confirmation && !recovering ? uiControls::ButtonTone::Danger
                                    : uiControls::ButtonTone::Accent,
        submitEnabled);
    if (previewingResize) ui.popClip();
    if (cancel) return { Command::Cancel, {} };
    if (!submit) return {};
    if (enterName) return submitDraftName();
    if (chooseDimensions || discardForNew || crop) {
        return { .command = Command::Submit,
                 .width = draftWidth_,
                 .height = draftHeight_ };
    }
    return { Command::Submit, std::string(state.pendingName) };
}

} // namespace sokoban
