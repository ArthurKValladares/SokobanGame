#include "engine/MakerControllerParts.hpp"

#include "engine/ArenaText.hpp"
#include "engine/EditorTilePalette.hpp"
#include "engine/Lookup.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>

// What a button, a menu or a shortcut asks of the Maker, and what the pointer
// does on the board.
namespace sokoban {

using namespace makerController;

namespace {

using Tool = MakerSession::Tool;
using StrokeMode = MakerSession::StrokeMode;

// The tool the cycle shortcut takes up next.
MakerCommand nextTool(const MakerSession& maker)
{
    switch (maker.tool()) {
    case Tool::Paint:
        return MakerCommand::Erase;
    case Tool::Erase:
        return MakerCommand::Connect;
    case Tool::Connect:
        return maker.overworld() ? MakerCommand::ConnectSelectors
                                 : MakerCommand::SelectArea;
    case Tool::ConnectSelectors:
        return MakerCommand::SelectArea;
    case Tool::SelectArea:
        return MakerCommand::FloodFill;
    case Tool::FloodFill:
    case Tool::PasteArea:
        break;
    }
    return MakerCommand::Paint;
}

MakerCommand areaCommand(InputAction action)
{
    switch (action) {
    case InputAction::MakerSelectArea:
        return MakerCommand::SelectArea;
    case InputAction::MakerFloodFill:
        return MakerCommand::FloodFill;
    case InputAction::MakerCopySelection:
        return MakerCommand::CopySelection;
    case InputAction::MakerCutSelection:
        return MakerCommand::CutSelection;
    case InputAction::MakerPasteArea:
        return MakerCommand::PasteArea;
    case InputAction::MakerEraseSelection:
        return MakerCommand::EraseSelection;
    default:
        return MakerCommand::None;
    }
}

MakerCommand shortcutCommand(
    const InputRouter::Frame& input,
    const MakerSession& maker)
{
    const auto& keys = input.makerEditor;
    if (input.toggleMakerPlaytestPressed) return MakerCommand::TestPlay;
    if (keys.savePressed) return MakerCommand::Save;
    if (keys.undoPressed) return MakerCommand::Undo;
    if (keys.redoPressed) return MakerCommand::Redo;
    if (input.makerBoard.togglePressed) return MakerCommand::ToggleBoardCursor;
    if (input.makerTopDownPressed) return MakerCommand::ToggleTopDown;
    if (input.makerFrameSelectionPressed) return MakerCommand::FrameSelection;
    if (keys.rotateTilePressed) return MakerCommand::Rotate;
    if (keys.layerDownPressed) return MakerCommand::LayerDown;
    if (keys.layerUpPressed) return MakerCommand::LayerUp;
    if (input.makerAreaAction) {
        const auto command = areaCommand(*input.makerAreaAction);
        if (command != MakerCommand::None) return command;
    }
    return keys.cycleToolPressed ? nextTool(maker) : MakerCommand::None;
}

std::optional<DecorationGizmo::Mode> gizmoShortcut(
    const InputRouter::EditorInput& keys)
{
    if (keys.translateGizmoPressed) return DecorationGizmo::Mode::Translate;
    if (keys.rotateGizmoPressed) return DecorationGizmo::Mode::Rotate;
    if (keys.scaleGizmoPressed) return DecorationGizmo::Mode::Scale;
    return std::nullopt;
}

// Another tile of the group in the brush keeps the way it is turned. Returns
// whether it also keeps its art random.
bool selectPaletteTile(MakerSession& maker, TileType tile)
{
    const auto& editor = maker.editor();
    const auto* group = maker.placingTileDecoration()
        ? nullptr
        : editorTilePalette::groupFor(editor.selectedTile());
    const bool sameGroup =
        group && !group->rotationOnly && group->contains(tile);
    const uint32_t rotation = editor.selectedTileQuarterTurns();
    const bool random = maker.randomTileVariation();
    maker.selectTile(tile);
    if (!sameGroup) return false;
    const uint32_t steps =
        (rotation % 4 + 4 - editor.selectedTileQuarterTurns()) % 4;
    for (uint32_t step = 0; step < steps; ++step)
        maker.rotateTile();
    return random;
}

void rotateInspected(
    MakerSession& maker,
    const MakerSession::TileProperties& properties)
{
    if (const auto turns = properties.rotationQuarterTurns) {
        (void)maker.setInspectedTileRotation((*turns + 1) % 4);
        return;
    }
    // Skip occupied edges when rotating a fence in place.
    for (int step = 1; step < 4; ++step) {
        const auto rotated = rotateTileType(properties.tile, step);
        if (rotated == properties.tile) return;
        if (contains(properties.variants, rotated)) {
            (void)maker.setInspectedTileVariant(rotated);
            return;
        }
    }
}

void nextDecorationLayout(MakerSession& maker)
{
    auto brush = maker.editor().tileDecorationBrush();
    if (!maker.placingTileDecoration() ||
        brush.style == TileDecorations::Style::Fence ||
        TileDecorations::isUnderwater(brush.style)) {
        return;
    }
    brush.layout = static_cast<TileDecorations::Layout>(
        (static_cast<unsigned>(brush.layout) + 1) %
        TileDecorations::layouts.size());
    maker.selectTileDecoration(brush);
}

// Random comes after the last variant.
void nextDecorationVariant(MakerSession& maker)
{
    if (!maker.placingTileDecoration()) return;
    auto brush = maker.editor().tileDecorationBrush();
    if (brush.randomVariation) {
        brush.randomVariation = false;
        brush.variant = 0;
    } else if (brush.variant + 1 < TileDecorations::variantCount) {
        ++brush.variant;
    } else {
        brush.randomVariation = true;
    }
    maker.selectTileDecoration(brush);
}

// What the viewport is framed by. It is framed again when an undo or a redo
// changes any of it.
struct Framing {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t depth = 0;
    std::optional<uint32_t> water;
    std::optional<CameraAngles> angles;
    OverworldScreenId screen = 0;
    OverworldSlot slot {};
    std::size_t screenCount = 0;

    explicit Framing(const MakerSession& maker)
        : width(maker.editor().documentWidth())
        , height(maker.editor().documentHeight())
        , depth(maker.editor().documentDepth())
        , water(maker.editor().waterLayer())
        , angles(maker.editor().cameraAngles())
    {
        if (!maker.overworld()) return;
        screen = maker.currentScreenId();
        slot = maker.currentScreenSlot();
        screenCount = maker.overworldLayout().screens.size();
    }

    bool operator==(const Framing&) const = default;
};

} // namespace

bool MakerController::applyCommand(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const auto& keys = frame.input.makerEditor;
    const auto& action = frame.action;
    if (frame.variationMenuOpen || view_.variationMenuOpen()) {
        maker.endStroke();
        maker.cancelMove();
        if (!frame.variationMenuOpen) host_.refreshTextInput();
        hover_.reset();
        areaDragAnchor_.reset();
        applyPaletteAction(frame);
        if (keys.rotateTilePressed) maker.rotateTile();
        return true;
    }
    if (frame.navigating || view_.toolbarOverflowOpen() ||
        (frame.toolbarOverflowOpen && action.command == MakerCommand::None)) {
        return true;
    }

    if (action.command == MakerCommand::None && handleGroundBrushKeys(frame.input)) return true;
    const MakerCommand command = action.command == MakerCommand::None
        ? shortcutCommand(frame.input, maker)
        : action.command;
    // In a decoration panel the shortcut that rotates a tile is the gizmo's.
    if (const auto gizmo = gizmoShortcut(keys); gizmo &&
        isMakerDecorationPanel(panel_) &&
        action.command == MakerCommand::None &&
        (command == MakerCommand::None || command == MakerCommand::Rotate)) {
        handleMeshDecorationAction(
            { .command = MakerMeshDecorationAction::Command::SetGizmo,
              .gizmo = *gizmo });
        return true;
    }
    if (command != MakerCommand::None) {
        finishMeshDrag();
        if (!action.sliding) finishLevelDrag();
    } else if (!action.tile && !action.tileDecoration &&
               !action.randomTileVariation) {
        if (keys.toggleLayerLockPressed) {
            finishMeshDrag();
            maker.toggleLayerLock();
            viewport_.reset();
        } else if (!frame.inspecting && keys.recentTileSlot &&
                   maker.selectRecentTile(*keys.recentTileSlot)) {
            if (isMakerDecorationPanel(panel_)) setPanel(MakerPanel::Palette);
            if (frame.connecting && maker.linkLayerIsolated())
                viewport_.reset();
        }
    }
    if (!runCommand(command, frame)) return true;
    applyPaletteAction(frame);
    if (viewport_) return false;
    hover_.reset();
    return true;
}

void MakerController::applyPaletteAction(const WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const auto& action = frame.action;
    const bool keepRandom =
        action.tile && selectPaletteTile(maker, *action.tile);
    if (action.tileDecoration)
        maker.selectTileDecoration(*action.tileDecoration);
    if (action.randomTileVariation || keepRandom)
        maker.setRandomTileVariation(action.randomTileVariation.value_or(true));
    if (action.groundRock) maker.setSelectedGroundRock(*action.groundRock);
    if (action.applyRockEverywhere) {
        queueSound(
            maker.applyGroundRockEverywhere() ? UiSound::Confirm
                                              : UiSound::Error);
    }
    if (action.editRockTint) {
        (void)view_.closeVariationMenu();
        openColorDialog(
            ColorDialog::BrushRock {},
            maker.editor().selectedGroundRock().color,
            tr(MakerText::RockTint));
    }
    if ((action.tile || action.tileDecoration) && frame.connecting &&
        maker.linkLayerIsolated()) {
        viewport_.reset();
    }
}

bool MakerController::runCommand(MakerCommand command, WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    const auto& action = frame.action;
    const auto& properties = frame.properties;
    switch (command) {
    case MakerCommand::None:
    case MakerCommand::ReturnToMaker:
        return true;
    case MakerCommand::ToggleToolbarOverflow:
        return false;
    case MakerCommand::Back:
        host_.requestBack();
        return false;
    case MakerCommand::TestPlay:
        startPlaytest();
        return false;
    case MakerCommand::PlaySolution:
        startSolution();
        return false;
    case MakerCommand::Undo:
    case MakerCommand::Redo: {
        const Framing before(maker);
        (void)(command == MakerCommand::Undo ? maker.undo() : maker.redo());
        if (Framing(maker) != before) resetViewportFraming();
        return true;
    }

    // Drafts and campaigns.
    case MakerCommand::Campaigns:
        openCampaigns();
        return false;
    case MakerCommand::NewDraft:
        openDraftDialog(MakerDraftDialogMode::NewDraft);
        return false;
    case MakerCommand::ResizeBoard:
        openDraftDialog(MakerDraftDialogMode::ResizeBoard);
        return false;
    case MakerCommand::Save:
        saveWorkingDraft();
        return false;
    case MakerCommand::Load:
        // The overworld of a campaign is the only one it has.
        if (!campaign_ || !maker.overworld())
            openDraftDialog(MakerDraftDialogMode::Load);
        return false;

    // Panels.
    case MakerCommand::ShowPalette:
        if (maker.tool() == Tool::Connect ||
            maker.tool() == Tool::ConnectSelectors) {
            maker.setTool(Tool::Paint);
        }
        setPanel(MakerPanel::Palette);
        return false;
    case MakerCommand::ShowLayers:
        setPanel(MakerPanel::Layers);
        return false;
    case MakerCommand::ShowLevelProperties:
        setPanel(MakerPanel::LevelProperties);
        return false;
    case MakerCommand::ShowProblems:
        setPanel(MakerPanel::Problems);
        return false;
    case MakerCommand::JumpToProblem:
        if (action.problem) jumpToListedProblem(*action.problem);
        return false;
    case MakerCommand::ShowGroundPaint:
        maker.setTool(Tool::Paint);
        setPanel(MakerPanel::GroundPaint);
        return false;
    case MakerCommand::GroundPaint:
        handleGroundPaintAction(action.ground);
        return false;
    case MakerCommand::ShowMeshDecorations:
        setPanel(MakerPanel::MeshDecorations);
        return false;
    case MakerCommand::EditTileDecorations:
        setPanel(MakerPanel::TileDecorations);
        return false;
    case MakerCommand::MeshDecoration:
        handleMeshDecorationAction(action.mesh);
        return false;
    case MakerCommand::Options:
        interruptEditing();
        makerOptions_.emplace();
        return false;
    case MakerCommand::Help:
        interruptEditing();
        view_.beginHelp();
        helpOpen_ = true;
        return false;
    case MakerCommand::Camera:
        openCameraDialog(frame.areaSelection);
        return false;

    // The view of the board.
    case MakerCommand::ToggleBoardCursor:
        toggleBoardCursor(frame.pointerCell);
        return false;
    case MakerCommand::ToggleTopDown:
        interruptPointer();
        viewportCamera_.toggleTopDown();
        return false;
    case MakerCommand::FrameSelection:
        interruptPointer();
        if (const auto& region = frame.frameRegion)
            viewportCamera_.frameSelection(region->min, region->max);
        else
            viewportCamera_.resetFraming();
        return false;
    case MakerCommand::ToggleOverworldScreenBoundaries:
        if (maker.overworld()) showScreenBoundaries_ = !showScreenBoundaries_;
        return false;
    case MakerCommand::ToggleDebugView:
        showDebugView_ = !showDebugView_;
        return false;

    // The overworld.
    case MakerCommand::ToggleOverworldMode:
        toggleOverworld();
        return false;
    case MakerCommand::OverworldMap:
        if (!maker.overworld()) return true;
        interruptEditing();
        areaDragAnchor_.reset();
        view_.beginOverworldMap();
        overworldMapOpen_ = true;
        return false;
    case MakerCommand::TileUsage:
        if (!maker.overworld()) return true;
        openTileGraph();
        return false;
    case MakerCommand::ToggleFullOverworld:
        maker.endStroke();
        maker.cancelMove();
        maker.toggleFullOverworld();
        resetViewportFraming();
        return true;
    case MakerCommand::PreviousOverworldScreen:
        stepOverworldScreen(false);
        return true;
    case MakerCommand::NextOverworldScreen:
        stepOverworldScreen(true);
        return true;

    // Tools and the brush.
    case MakerCommand::Paint:
        selectTool(Tool::Paint, frame);
        return true;
    case MakerCommand::Erase:
        selectTool(Tool::Erase, frame);
        return true;
    case MakerCommand::Connect:
        selectTool(Tool::Connect, frame);
        return true;
    case MakerCommand::ConnectSelectors:
        selectTool(Tool::ConnectSelectors, frame);
        return true;
    case MakerCommand::SelectArea:
        selectTool(Tool::SelectArea, frame);
        return true;
    case MakerCommand::FloodFill:
        selectTool(Tool::FloodFill, frame);
        return true;
    case MakerCommand::PasteArea:
        if (maker.hasClipboard()) selectTool(Tool::PasteArea, frame);
        return true;
    case MakerCommand::PaintSelector:
        maker.selectPuzzleSelectorBrush();
        return true;
    case MakerCommand::Rotate:
        if (!frame.inspecting)
            maker.rotateTile();
        else if (properties)
            rotateInspected(maker, *properties);
        return true;
    case MakerCommand::NextDecorationLayout:
        nextDecorationLayout(maker);
        return true;
    case MakerCommand::NextDecorationVariant:
        nextDecorationVariant(maker);
        return true;
    case MakerCommand::RandomizeRocks:
        (void)maker.randomizeVariations(MakerSession::VariationTarget::Rocks);
        return false;
    case MakerCommand::RandomizeWalls:
        (void)maker.randomizeVariations(MakerSession::VariationTarget::Walls);
        return false;
    case MakerCommand::RandomizeFences:
        (void)maker.randomizeVariations(MakerSession::VariationTarget::Fences);
        return false;

    // The selected area.
    case MakerCommand::FillSelection:
        if (!frame.inspecting) (void)maker.fillSelection();
        return true;
    case MakerCommand::EraseSelection:
        if (!frame.inspecting) (void)maker.clearSelectionTiles();
        return true;
    case MakerCommand::CopySelection:
        if (!frame.inspecting) (void)maker.copySelection();
        return true;
    case MakerCommand::CutSelection:
        if (!frame.inspecting) (void)maker.cutSelection();
        return true;

    // Links.
    case MakerCommand::Disconnect:
        (void)maker.disconnectSelectedLink();
        return false;
    case MakerCommand::ClearLinkSelection:
        if (frame.ordering)
            maker.clearPuzzleSelectorSource();
        else
            maker.clearLinkSelection();
        return false;
    case MakerCommand::NewLinkGroup:
        openDraftDialog(MakerDraftDialogMode::NameLinkGroup);
        return false;
    case MakerCommand::RenameLinkGroup:
        if (const auto group = frame.wiring.inspector.activeGroup) {
            openDraftDialog(
                MakerDraftDialogMode::RenameLinkGroup,
                frame.wiring.groupNames[*group]);
        }
        return false;
    case MakerCommand::EditLinkGroupColor:
        if (frame.selectedLink && frame.wiring.inspector.groupColor) {
            const auto name = frame.wiring.connectionLabel;
            openColorDialog(
                *frame.selectedLink,
                *frame.wiring.inspector.groupColor,
                name.empty() ? tr(MakerText::GroupColor)
                             : trf(ui_.frameArena(),
                                   MakerText::NamedGroupColor,
                                   { { "name", name } }));
        }
        return false;
    case MakerCommand::AssignLinkGroup:
        if (action.linkGroup &&
            *action.linkGroup < frame.wiring.groupColors.size()) {
            (void)maker.assignSelectedLinkGroup(
                frame.wiring.groupColors[*action.linkGroup]);
        }
        return true;
    case MakerCommand::SelectOtherLinkEndpoint:
        if (frame.selectedLink) {
            if (const auto other = otherLinkEndpoint(editor, *frame.selectedLink))
                (void)maker.selectLinkEndpoint(*other);
        }
        return true;
    case MakerCommand::ToggleLinkLayer:
        maker.toggleLinkLayer();
        viewport_.reset();
        return true;

    // Layers.
    case MakerCommand::LayerDown:
    case MakerCommand::LayerUp:
        maker.stepLayer(command == MakerCommand::LayerDown ? -1 : 1);
        areaDragAnchor_.reset();
        boardReveal_ = boardCursor_.has_value();
        if (editor.layerLocked() ||
            (frame.connecting && maker.linkLayerIsolated())) {
            viewport_.reset();
        }
        return true;
    case MakerCommand::SelectLayer:
        if (action.layer && maker.selectLayer(*action.layer))
            refreshLayerView();
        return true;
    case MakerCommand::AddLayerAbove:
        if (maker.addLayer(true)) refreshLayerView();
        return true;
    case MakerCommand::AddLayerBelow:
        if (maker.addLayer(false)) refreshLayerView();
        return true;
    case MakerCommand::DeleteLayer:
        if (!maker.canDeleteLayer()) return true;
        deleteLayer();
        return false;
    case MakerCommand::ToggleWaterLayer:
        if (maker.setWaterLayer(editor.waterLayer() != editor.activeLayer()))
            refreshLayerView();
        return true;
    case MakerCommand::ToggleLayerLock:
        maker.toggleLayerLock();
        refreshLayerView();
        return true;

    // The inspected tile.
    case MakerCommand::SetInspectionFocus:
        (void)maker.setInspectionFocus(action.inspectionFocus);
        return false;
    case MakerCommand::SetTileVariant:
        if (action.tile) (void)maker.setInspectedTileVariant(*action.tile);
        return false;
    case MakerCommand::SetTileRotation:
        (void)maker.setInspectedTileRotation(action.quarterTurns);
        return false;
    case MakerCommand::ToggleGateStartOpen:
        if (properties && properties->gateStartOpen)
            (void)maker.setInspectedGateStartOpen(!*properties->gateStartOpen);
        return true;
    case MakerCommand::ToggleGateLifts:
        if (properties && properties->gateLifts)
            (void)maker.setInspectedGateLifts(!*properties->gateLifts);
        return true;
    case MakerCommand::ToggleLockPlateStartEnabled:
        if (properties && properties->lockPlateStartEnabled) {
            (void)maker.setInspectedLockPlateStartEnabled(
                !*properties->lockPlateStartEnabled);
        }
        return true;
    case MakerCommand::SetMinecartDirection:
        if (action.minecartDirection)
            (void)maker.setInspectedMinecartDirection(*action.minecartDirection);
        return true;
    case MakerCommand::SetElevatorLayer:
        if (properties && frame.tilePanel.elevatorOtherLayer && action.layer) {
            const auto cell = properties->cell;
            (void)maker.setElevatorRoute(
                cell, { cell.z, static_cast<int>(*action.layer) });
        }
        return false;
    case MakerCommand::SetElevatorStop:
        if (!properties || !frame.tilePanel.elevatorOtherLayer) return true;
        beginElevatorPlacement(
            properties->cell, *frame.tilePanel.elevatorOtherLayer);
        return false;
    case MakerCommand::EditSelectorTarget:
        if (properties && properties->selector)
            (void)openSelectorTarget(properties->cell);
        return false;
    case MakerCommand::EditLecternText:
        if (properties && properties->lectern)
            openLecternText(properties->cell);
        return false;
    case MakerCommand::EditConnections:
        if (properties && frame.tilePanel.canEditConnections)
            editConnections(frame);
        return false;

    // The level.
    case MakerCommand::SetLighting:
    case MakerCommand::SetWaterLook:
    case MakerCommand::SetWeather:
        if (action.sliding) {
            levelDrag_ = LevelDrag { .session = session_,
                                     .revision = maker.editRevision(),
                                     .lighting = action.lighting,
                                     .water = action.water,
                                     .weather = action.weather };
            return true;
        }
        levelDrag_.reset();
        if (command == MakerCommand::SetLighting)
            (void)maker.setLighting(action.lighting);
        else if (command == MakerCommand::SetWaterLook)
            (void)maker.setWaterLook(action.water);
        else
            (void)maker.setWeather(action.weather);
        return true;
    case MakerCommand::EditLightingMood:
        openMoodDialog(frame.levelPanel);
        return false;
    case MakerCommand::SetLevelType:
        if (action.levelType) (void)maker.setLevelType(*action.levelType);
        return true;
    case MakerCommand::SetIslandBiome:
        if (action.islandBiome) (void)maker.setIslandBiome(*action.islandBiome);
        return true;
    }
    return true;
}

void MakerController::interruptPointer()
{
    session_->endStroke();
    session_->cancelMove();
    areaDragAnchor_.reset();
    hover_.reset();
    ui_.cancelPointerInteraction();
}

void MakerController::stepOverworldScreen(bool forward)
{
    MakerSession& maker = *session_;
    const auto& screens = maker.overworldLayout().screens;
    const auto current = std::ranges::find(
        screens, maker.currentScreenId(), &OverworldScreenSpec::id);
    if (current == screens.end()) return;
    const std::size_t count = screens.size();
    const auto index = static_cast<std::size_t>(current - screens.begin());
    const std::size_t next = (index + (forward ? 1 : count - 1)) % count;
    if (maker.selectOverworldScreen(screens[next].id)) {
        maker.clearTileInspection();
        resetViewportFraming();
    }
}

void MakerController::selectTool(
    MakerSession::Tool tool,
    const WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    // The other tools have their controls in the palette, but leave a list of
    // problems up to work through.
    const bool needsPalette = tool != Tool::Paint && tool != Tool::Erase;
    if (frame.inspecting || panel_ == MakerPanel::GroundPaint ||
        isMakerDecorationPanel(panel_) ||
        (!frame.showingProblems && needsPalette)) {
        setPanel(MakerPanel::Palette);
    }
    if (tool != maker.tool()) {
        if (maker.linkLayerIsolated()) viewport_.reset();
        if (areaModeFor(tool) || areaModeFor(maker.tool())) {
            areaDragAnchor_.reset();
            ui_.cancelPointerInteraction();
        }
    }
    maker.setTool(tool);
}

void MakerController::deleteLayer()
{
    MakerSession& maker = *session_;
    const auto loss = maker.layerLoss();
    if (loss.any()) {
        openDraftDialog(MakerDraftDialogMode::ConfirmDeleteLayer);
        draftDialog_->layer = maker.editor().activeLayer();
        draftDialog_->layerLoss = loss;
        draftDialog_->removedTileCount = loss.tiles;
    } else if (maker.deleteLayer()) {
        refreshLayerView();
    }
}

// From the tile in the inspector to the tool that links it.
void MakerController::editConnections(const WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    setPanel(MakerPanel::Palette);
    if (frame.properties->selector) {
        maker.setTool(Tool::ConnectSelectors);
        maker.clearPuzzleSelectorSource();
        (void)maker.clickPuzzleSelectorConnection(frame.properties->cell);
    } else if (frame.selectedLink) {
        maker.setTool(Tool::Connect);
        (void)maker.selectLinkEndpoint(*frame.selectedLink);
    }
    if (maker.linkLayerIsolated()) viewport_.reset();
}

std::optional<GridPosition3> MakerController::clickedCell(
    const WorkspaceFrame& frame)
{
    if (!ui_.clicked(frame.scene)) return std::nullopt;
    return pickBoardCell(frame, *ui_.mousePressPosition());
}

void MakerController::handleBoardPointer(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const auto& keys = frame.input.makerEditor;
    if (keys.secondaryPressed && frame.canPick && ui_.hovered(frame.scene)) {
        inspectAtPointer(frame);
        return;
    }
    if (isMakerDecorationPanel(panel_)) {
        handleMeshPointer(
            frame.scene, frame.input, frame.cursorCell, frame.canPick);
        return;
    }
    if (panel_ == MakerPanel::GroundPaint) {
        handleGroundPaintPointer(frame);
        return;
    }
    if (frame.cursorCell &&
        (frame.input.makerBoard.activatePressed ||
         frame.input.makerBoard.contextPressed)) {
        activateBoardCursor(*frame.cursorCell, frame.input);
        return;
    }
    if (boardCursor_ && ui_.clicked(frame.scene)) clearBoardCursor();
    if (panel_ == MakerPanel::LevelProperties) return;
    if (panel_ == MakerPanel::TileProperties) {
        if (const auto cell = clickedCell(frame))
            inspectBoardCell(*cell);
        else if (ui_.clicked(frame.scene))
            maker.clearTileInspection();
        return;
    }

    if (const auto mode = areaModeFor(maker.tool());
        mode && !keys.pickModifier && !frame.moving) {
        handleAreaPointer(frame, *mode);
        hover_.reset();
        return;
    }
    areaDragAnchor_.reset();

    if (keys.pickModifier || frame.moving) {
        maker.endStroke();
        if (const auto cell = clickedCell(frame)) {
            const bool isolated = maker.tool() == Tool::Connect &&
                maker.linkLayerIsolated();
            if (frame.moving)
                (void)maker.moveCell(*cell);
            else if (maker.pickTile(*cell) && isolated)
                viewport_.reset();
        }
        hover_ = resolveHover(frame);
        return;
    }

    if (frame.strokeMode == StrokeMode::Brush && !maker.strokeActive()) {
        const auto tool = maker.tool();
        if (tool == Tool::Connect || tool == Tool::ConnectSelectors) {
            if (const auto cell = clickedCell(frame)) {
                if (tool == Tool::ConnectSelectors)
                    (void)maker.clickPuzzleSelectorConnection(*cell);
                else
                    (void)maker.connectCell(*cell);
            }
            return;
        }
        if (maker.overworld() && tool == Tool::Paint &&
            !maker.placingTileDecoration()) {
            if (const auto cell = clickedCell(frame);
                cell && openSelectorTarget(*cell)) {
                return;
            }
        }
    }

    const auto drag = view_.tileSearchFocused()
        ? std::nullopt
        : ui_.dragPosition("maker.board", frame.scene);
    if (drag) {
        if (const auto press = ui_.mousePressPosition()) {
            maker.endStroke();
            if (const auto cell = pickBoardCell(frame, *press))
                maker.beginStroke(*cell, frame.strokeMode);
        }
        maker.continueStroke(pickBoardCell(frame, *drag), keys.lineConstraint);
    }
    if (maker.strokeActive() && (!drag || !ui_.mouseDown())) maker.endStroke();
    hover_ = resolveHover(frame);
}

void MakerController::inspectAtPointer(const WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    clearBoardCursor();
    if (panel_ == MakerPanel::Palette && maker.placingTileDecoration()) {
        if (const auto piece =
                pickEditableMesh(ui_.mousePosition(), frame.scene)) {
            setPanel(MakerPanel::TileDecorations);
            (void)maker.selectDecoration(*piece);
            return;
        }
    }
    if (frame.pointerCell)
        inspectBoardCell(*frame.pointerCell);
    else if (panel_ == MakerPanel::TileProperties)
        maker.clearTileInspection();
}

void MakerController::handleAreaPointer(
    const WorkspaceFrame& frame,
    MakerAreaViewState::Mode mode)
{
    MakerSession& maker = *session_;
    if (mode != AreaMode::Rectangle) {
        if (view_.tileSearchFocused() || !ui_.clicked(frame.scene)) return;
        if (const auto cell = pickAreaCell(frame, *ui_.mousePressPosition())) {
            (void)(mode == AreaMode::FloodFill ? maker.floodFill(*cell)
                                               : maker.pasteSelection(*cell));
        }
        return;
    }
    const auto drag = view_.tileSearchFocused()
        ? std::nullopt
        : ui_.dragPosition("maker.area", frame.scene);
    if (const auto press = ui_.mousePressPosition(); drag && press)
        areaDragAnchor_ = pickAreaCell(frame, *press);
    if (drag && areaDragAnchor_ && frame.scene.size.x >= 1.0f &&
        frame.scene.size.y >= 1.0f) {
        const Vec2 first = frame.scene.position;
        const Vec2 last = first + frame.scene.size - Vec2 { 1.0f, 1.0f };
        const Vec2 corner { std::clamp(drag->x, first.x, last.x),
                            std::clamp(drag->y, first.y, last.y) };
        if (const auto cell = pickAreaCell(frame, corner);
            cell && !maker.selectArea(*areaDragAnchor_, *cell)) {
            areaDragAnchor_.reset();
        }
    }
    if (!drag || !ui_.mouseDown()) areaDragAnchor_.reset();
}

} // namespace sokoban
