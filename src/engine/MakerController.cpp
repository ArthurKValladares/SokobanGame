#include "engine/MakerController.hpp"

#include "engine/ArenaText.hpp"
#include "engine/ArenaVector.hpp"
#include "engine/CampaignSession.hpp"
#include "engine/EditorTilePalette.hpp"
#include "engine/Localization.hpp"
#include "engine/Log.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/Rules.hpp"
#include "engine/render/BackgroundIslandBake.hpp"
#include "engine/render/CameraConfig.hpp"
#include "engine/text/MakerText.hpp"
#include "engine/ui/InputPrompts.hpp"
#include "engine/ui/MakerElevatorShaft.hpp"
#include "engine/ui/MakerHelp.hpp"
#include "engine/ui/MakerScreenBoundaries.hpp"
#include "engine/ui/MakerTileGuide.hpp"
#include "engine/ui/SelectorPrompt.hpp"
#include "engine/ui/UiColorValues.hpp"
#include "engine/ui/UiScale.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <numbers>
#include <ranges>
#include <span>
#include <utility>

namespace sokoban {
namespace {

using AreaMode = MakerAreaViewState::Mode;

std::optional<Plane> makerNearPlane(MakerHost& host, const DetachedCamera& detached)
{
    if (!detached.active()) return std::nullopt;
    const auto camera = host.sceneCamera();
    if (!camera || !camera->valid) return std::nullopt;
    return planeFromPointNormal(
        camera->position + camera->forward * config::freeCameraNearDistance, camera->forward);
}

bool showsMakerResizePreview(MakerDraftDialogMode mode)
{
    return mode == MakerDraftDialogMode::ResizeBoard ||
        mode == MakerDraftDialogMode::ConfirmCrop;
}

bool isMakerDraftPicker(MakerDraftDialogMode mode)
{
    return mode == MakerDraftDialogMode::Load ||
        mode == MakerDraftDialogMode::ArchivedPuzzles ||
        mode == MakerDraftDialogMode::ArchivedScreens ||
        mode == MakerDraftDialogMode::OpenCampaign ||
        mode == MakerDraftDialogMode::GroundTexture ||
        mode == MakerDraftDialogMode::MeshModel ||
        mode == MakerDraftDialogMode::SelectorTarget;
}

MakerSession::StrokeMode makerStrokeMode(const InputRouter::EditorInput& input)
{
    if (input.deleting) return MakerSession::StrokeMode::Delete;
    if (input.replaceLayer) return MakerSession::StrokeMode::Replace;
    return MakerSession::StrokeMode::Brush;
}

bool makerStrokeErases(const MakerSession& maker, MakerSession::StrokeMode mode)
{
    return mode == MakerSession::StrokeMode::Delete ||
        (mode == MakerSession::StrokeMode::Brush &&
         maker.tool() == MakerSession::Tool::Erase);
}

std::optional<MakerAreaViewState::Mode> makerAreaMode(MakerSession::Tool tool)
{
    using Mode = MakerAreaViewState::Mode;
    switch (tool) {
    case MakerSession::Tool::SelectArea:
        return Mode::Rectangle;
    case MakerSession::Tool::FloodFill:
        return Mode::FloodFill;
    case MakerSession::Tool::PasteArea:
        return Mode::Paste;
    default:
        return std::nullopt;
    }
}

MakerCommand makerShortcutCommand(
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
        switch (*input.makerAreaAction) {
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
            break;
        }
    }
    if (keys.cycleToolPressed) {
        switch (maker.tool()) {
        case MakerSession::Tool::Paint:
            return MakerCommand::Erase;
        case MakerSession::Tool::Erase:
            return MakerCommand::Connect;
        case MakerSession::Tool::Connect:
            return maker.overworld() ? MakerCommand::ConnectSelectors
                                     : MakerCommand::SelectArea;
        case MakerSession::Tool::ConnectSelectors:
            return MakerCommand::SelectArea;
        case MakerSession::Tool::SelectArea:
            return MakerCommand::FloodFill;
        case MakerSession::Tool::FloodFill:
        case MakerSession::Tool::PasteArea:
            return MakerCommand::Paint;
        }
    }
    return MakerCommand::None;
}

using LinkEndpoint = PuzzleEditor::LinkEndpoint;
using LinkKind = PuzzleEditor::LinkEndpointKind;

Puzzle::LinkGroupKind makerGroupKind(LinkKind kind)
{
    return kind == LinkKind::Object ? Puzzle::LinkGroupKind::Object
                                    : Puzzle::LinkGroupKind::Device;
}

TileType makerTileAt(const PuzzleEditor& editor, GridPosition3 cell)
{
    if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
        std::cmp_greater_equal(cell.x, editor.documentWidth()) ||
        std::cmp_greater_equal(cell.y, editor.documentHeight()) ||
        std::cmp_greater_equal(cell.z, editor.documentDepth())) {
        return TileType::Air;
    }
    const auto& row = editor.documentLayers()[static_cast<std::size_t>(cell.z)]
                                             [static_cast<std::size_t>(cell.y)];
    const auto tile = charToTileType(row[static_cast<std::size_t>(cell.x)])
                          .value_or(TileType::Air);
    return tile == TileType::Air &&
            editor.waterLayer() == static_cast<uint32_t>(cell.z)
        ? TileType::Water
        : tile;
}

bool makerScreenContains(const PuzzleEditor& editor, GridPosition3 cell)
{
    return cell.x >= 0 && cell.y >= 0 &&
        std::cmp_less(cell.x, editor.documentWidth()) &&
        std::cmp_less(cell.y, editor.documentHeight());
}

struct MakerOverworldCell {
    const Puzzle::Definition& definition;
    GridPosition3 local;
    OverworldScreenId screen;
};

std::optional<MakerOverworldCell> makerOverworldCellAt(
    const MakerSession& maker,
    GridPosition3 cell)
{
    const auto& layout = maker.overworldLayout();
    const OverworldSlot current = maker.currentScreenSlot();
    const auto width = static_cast<int>(layout.screenWidth);
    const auto height = static_cast<int>(layout.screenHeight);
    for (const auto& screen : layout.screens) {
        const GridPosition offset { (screen.slot.x - current.x) * width,
                                    (screen.slot.y - current.y) * height };
        const GridPosition3 local { cell.x - offset.x,
                                    cell.y - offset.y,
                                    cell.z };
        if (local.x < 0 || local.y < 0 || local.x >= width || local.y >= height)
            continue;
        if (const auto* definition = maker.overworldDefinition(screen.id)) {
            return MakerOverworldCell { *definition, local, screen.id };
        }
    }
    return std::nullopt;
}

bool makerCellVisible(const MakerSession& maker, GridPosition3 cell)
{
    return makerScreenContains(maker.editor(), cell) ||
        (maker.overworld() && maker.showFullOverworld() &&
         makerOverworldCellAt(maker, cell).has_value());
}

const MakerDraftStore::SavedPuzzle* makerPuzzleFromCatalog(
    std::span<const MakerDraftStore::SavedPuzzle> puzzles,
    const std::optional<std::string>& id,
    const std::optional<std::string>& legacyName,
    std::span<const std::string> retiredNames = {})
{
    using SavedPuzzle = MakerDraftStore::SavedPuzzle;
    if (id) {
        const auto found = std::ranges::find(puzzles, *id, &SavedPuzzle::id);
        return found == puzzles.end() ? nullptr : &*found;
    }
    if (!legacyName) return nullptr;
    const auto alias =
        std::ranges::find(puzzles, legacyName, &SavedPuzzle::legacyName);
    if (alias != puzzles.end()) return &*alias;
    if (std::ranges::binary_search(retiredNames, *legacyName)) return nullptr;
    const auto current =
        std::ranges::find(puzzles, *legacyName, &SavedPuzzle::name);
    return current == puzzles.end() ? nullptr : &*current;
}

constexpr std::array makerRecoveryKinds { MakerRecoveryKind::Puzzle,
                                          MakerRecoveryKind::Overworld };

std::size_t makerRecoveryIndex(MakerRecoveryKind kind)
{
    return kind == MakerRecoveryKind::Puzzle ? 0U : 1U;
}

std::string makerLecternField(std::string_view text)
{
    std::string field;
    for (const char character : text) {
        switch (character) {
        case '\\':
            field += "\\\\";
            break;
        case '\n':
            field += "\\n";
            break;
        default:
            field += character;
            break;
        }
    }
    return field;
}

std::string makerLecternText(std::string_view field)
{
    std::string text;
    for (std::size_t i = 0; i < field.size(); ++i) {
        if (field[i] == '\\' && i + 1 < field.size()) {
            if (field[i + 1] == 'n') {
                text += '\n';
                ++i;
                continue;
            }
            if (field[i + 1] == '\\') ++i;
        }
        text += field[i];
    }
    return text;
}

TileType makerLinkTile(const PuzzleEditor& editor, LinkEndpoint endpoint)
{
    const auto tile = makerTileAt(editor, endpoint.cell);
    const auto plate =
        editor.documentPlateAt(endpoint.cell).value_or(TileType::Air);
    if (endpoint.kind == LinkKind::Source || endpoint.kind == LinkKind::Portal)
        return plate;
    if (endpoint.kind == LinkKind::Device &&
        (tileTypeIsRotator(plate) || tileTypeIsLockPlate(plate)))
        return plate;
    return tile;
}

TileType makerLinkTile(const MakerSession& maker, LinkEndpoint endpoint)
{
    if (maker.overworld() && endpoint.kind == LinkKind::Portal) {
        if (const auto location = makerOverworldCellAt(maker, endpoint.cell)) {
            const auto& definition = location->definition;
            const auto cell = location->local;
            const auto covered =
                std::ranges::find(definition.plates, cell, &Puzzle::Plate::cell);
            if (covered != definition.plates.end() &&
                tileTypeIsPortal(covered->tile))
                return covered->tile;
            if (cell.z >= 0 &&
                std::cmp_less(cell.z, definition.layers.size())) {
                return charToTileType(definition.layers[cell.z][cell.y][cell.x])
                    .value_or(TileType::Air);
            }
        }
    }
    return makerLinkTile(maker.editor(), endpoint);
}

std::string_view makerConnectionLocation(
    FrameArena& arena, const MakerSession& maker, GridPosition3 cell)
{
    std::string_view screen;
    if (maker.overworld()) {
        if (const auto address = makerOverworldCellAt(maker, cell)) {
            screen = joinText(arena,
                { trf(arena, MakerText::ScreenNumber, { { "number", address->screen } }), "  \xc2\xb7  " });
            cell = address->local;
        }
    }
    return joinText(arena,
        { screen,
          trf(arena, MakerText::CellLocation,
              { { "layer", cell.z + 1 }, { "x", cell.x }, { "y", cell.y } }) });
}

Vec3 makerLinkAnchor(
    const MakerSession& maker,
    LinkEndpoint endpoint,
    const AssetManifest& manifest,
    const PresentationSettings& settings)
{
    const auto tile = makerLinkTile(maker, endpoint);
    const auto visual = tileVisual(tile, endpoint.cell, manifest, settings);
    Vec3 anchor {
        visual.position.x + visual.size.x * 0.5f,
        visual.position.y + visual.size.y * 0.5f,
        visual.baseElevation +
            (tileTypeIsGate(tile) ? 0.55f : visual.height * 0.65f),
    };
    if (tileTypeIsPortal(tile)) {
        const auto edge = portalEdgeOffset(tile);
        anchor.x += static_cast<float>(edge.x) * 0.5f;
        anchor.y += static_cast<float>(edge.y) * 0.5f;
        anchor.z = visual.baseElevation + 0.8f;
    }
    return anchor;
}

constexpr std::array makerLinkKinds { LinkKind::Object, LinkKind::Source,
                                      LinkKind::Device, LinkKind::Portal,
                                      LinkKind::GateColor };

std::optional<LinkEndpoint> otherMakerLinkEndpoint(
    const PuzzleEditor& editor,
    LinkEndpoint current)
{
    for (const auto kind : makerLinkKinds) {
        LinkEndpoint endpoint { current.cell, kind };
        if (endpoint != current && editor.hasLinkEndpoint(endpoint))
            return endpoint;
    }
    return std::nullopt;
}

// Lives in the UI's frame arena with the text it names.
struct MakerLinkPresentation {
    explicit MakerLinkPresentation(FrameArena& frameArena)
        : arena(frameArena)
        , groupNames(frameArena)
        , groupColors(frameArena)
        , members(frameArena)
        , peers(frameArena)
        , lines(frameArena)
        , markers(frameArena)
    {
    }

    FrameArena& arena;
    MakerLinkInspector inspector;
    std::string_view title;
    std::string_view connectionLabel;
    ArenaVector<std::string_view> groupNames;
    ArenaVector<Vec3> groupColors;
    ArenaVector<std::string_view> members;
    ArenaVector<LinkEndpoint> peers;
    ArenaVector<MakerLinkLine> lines;
    ArenaVector<MakerLinkMarker> markers;
};

void populateMakerLinkInspector(
    MakerLinkPresentation& view,
    const PuzzleEditor& editor,
    LinkEndpoint endpoint)
{
    using Kind = MakerLinkInspector::Kind;
    const auto color = editor.linkEndpointColor(endpoint);
    const auto& groups = editor.linkGroupsView();
    view.title = makerTileGuide::name(makerLinkTile(editor, endpoint));
    view.inspector.canClear = true;
    view.inspector.canSelectOther =
        otherMakerLinkEndpoint(editor, endpoint).has_value();
    const auto addPeers = [&](const auto& cells, LinkKind kind) {
        for (const auto cell : cells) {
            if (LinkEndpoint peer { cell, kind }; peer != endpoint)
                view.peers.push_back(peer);
        }
    };
    if (endpoint.kind == LinkKind::GateColor) {
        view.inspector.detail = tr(MakerText::ClickARegularGateToColor);
        return;
    }
    if (endpoint.kind == LinkKind::Portal) {
        view.inspector.kind = Kind::Portal;
        std::size_t pairNumber = 0;
        for (const auto& group : groups) {
            if (group.portals.size() == 2) ++pairNumber;
            if (!color || !PuzzleEditor::sameLinkColor(*color, group.color))
                continue;
            addPeers(group.portals, LinkKind::Portal);
            if (group.portals.size() == 2) {
                view.connectionLabel = trf(
                    view.arena, MakerText::PortalPairNumber, { { "number", pairNumber } });
                view.title = view.connectionLabel;
                view.inspector.groupColor = color;
            }
            view.inspector.canDisconnect = group.portals.size() > 1;
            break;
        }
        view.inspector.detail = view.peers.size() == 1
            ? tr(MakerText::TheseTwoPortalsLeadToEach)
            : view.inspector.canDisconnect
            ? tr(MakerText::MoreThanTwoPortalsShareThis)
            : tr(MakerText::ClickAnotherUnpairedPortalToSet);
        return;
    }

    const bool object = endpoint.kind == LinkKind::Object;
    const bool source = endpoint.kind == LinkKind::Source;
    ArenaVector<GridPosition3> linkedCells(view.arena);
    if (source) {
        editor.appendDevicesDrivenBy(endpoint.cell, linkedCells);
    } else if (!object) {
        editor.appendLinkSourcesForDevice(endpoint.cell, linkedCells);
    }
    view.inspector.kind = object ? Kind::Object : Kind::Device;
    view.inspector.canCreate = true;
    const auto groupKind = makerGroupKind(endpoint.kind);
    const auto addGroup = [&](Vec3 groupColor, std::string_view name) {
        view.groupColors.push_back(groupColor);
        view.groupNames.push_back(
            name.empty() ? trf(view.arena, object ? MakerText::ExistingSyncGroup
                                      : MakerText::ExistingDeviceGroup,
                               { { "number", view.groupColors.size() } })
                         : name);
    };
    for (const auto& group : groups) {
        const auto name = editor.linkGroupName(groupKind, group.color);
        const auto deviceCount = group.gates.size() + group.rotators.size() +
            group.lockPlates.size() + group.minecarts.size() + group.pistons.size();
        const bool active =
            color && PuzzleEditor::sameLinkColor(*color, group.color);
        const bool legacyGroup = object
            ? !group.objects.empty()
            : group.pressurePlates.size() + deviceCount > 1;
        const bool explicitlyWired = active && !linkedCells.empty();
        if (name.empty() && !legacyGroup && !explicitlyWired) continue;
        if (active) {
            view.inspector.activeGroup = view.groupColors.size();
            if (object) addPeers(group.objects, LinkKind::Object);
        }
        addGroup(group.color, name);
    }
    for (const auto& named : editor.linkGroupNames()) {
        if (named.kind == groupKind &&
            std::ranges::none_of(view.groupColors, [&](Vec3 existing) {
                return PuzzleEditor::sameLinkColor(existing, named.color);
            })) {
            addGroup(named.color, named.name);
        }
    }
    if (!object) {
        addPeers(linkedCells, source ? LinkKind::Device : LinkKind::Source);
    }
    view.inspector.canRename = view.inspector.activeGroup.has_value();
    view.inspector.canDisconnect =
        !view.peers.empty() || view.inspector.activeGroup.has_value();
    view.inspector.detail = object
        ? tr(MakerText::ClickAnotherMovableObjectOrChoose)
        : source ? tr(MakerText::ClickADeviceToConnectIt)
        : makerLinkTile(editor, endpoint) == TileType::Gate
        ? tr(MakerText::ClickAPressurePlateButtonOr)
        : tr(MakerText::ClickAPressurePlateButtonOrLeverTo);
    if (view.inspector.activeGroup) {
        view.connectionLabel = view.groupNames[*view.inspector.activeGroup];
        view.inspector.groupColor = color;
    } else if (!view.peers.empty()) {
        view.connectionLabel = tr(MakerText::SignalConnection);
    }
}

void populateMakerOverworldPortalInspector(
    MakerLinkPresentation& view,
    const MakerSession& maker,
    LinkEndpoint endpoint)
{
    view.inspector.kind = MakerLinkInspector::Kind::Portal;
    view.title = makerTileGuide::name(makerLinkTile(maker, endpoint));
    view.inspector.canClear = true;
    view.inspector.canSelectOther =
        otherMakerLinkEndpoint(maker.editor(), endpoint).has_value();
    ArenaVector<GridPosition3> peers(view.arena);
    maker.appendOverworldPortalPeers(endpoint.cell, peers);
    for (const auto peer : peers) {
        view.peers.push_back({ peer, LinkKind::Portal });
    }
    view.inspector.canDisconnect = !view.peers.empty();
    if (view.peers.size() == 1) {
        view.connectionLabel = tr(MakerText::PortalPair);
        view.title = view.connectionLabel;
        if (const auto* portal = maker.overworldPortalAt(endpoint.cell))
            view.inspector.groupColor = portal->color;
        view.inspector.detail = tr(MakerText::TheseTwoPortalsLeadToEach);
    } else {
        view.inspector.detail = view.inspector.canDisconnect
            ? tr(MakerText::MoreThanTwoPortalsShareThis)
            : tr(MakerText::ClickAnotherUnpairedPortalToSet);
    }
}

} // namespace

OverworldScreenId makerPlaytestScreen(
    const OverworldMap& map,
    const GameState& state)
{
    return CampaignSession::sharedPlayerScreen(map, state)
        .value_or(map.startScreen());
}

CameraAngles makerPlaytestAngles(
    const Puzzle& puzzleBoard,
    const OverworldMap* world,
    const GameState& state)
{
    if (world) {
        if (const auto* screen =
                world->screen(makerPlaytestScreen(*world, state))) {
            return screen->definition.cameraAngles.value_or(CameraAngles {});
        }
    }
    return puzzleBoard.cameraAngles().value_or(CameraAngles {});
}

// What one workspace frame works out before it draws and acts on the result.
//
// The steps of drawWorkspace fill this in order. The view state borrows the
// spans kept here, so it has to live for the whole frame. Its text and arrays
// are in the UI's frame arena.
struct MakerController::WorkspaceFrame {
    const InputRouter::Frame& input;
    Vec2 viewport;
    float scale = 1.0f;
    std::optional<Vec2> wheelPosition;

    MakerLayout layout {};
    UiRect scene {};
    // The frame on screen was drawn with this layout, so picks and
    // projections against it are valid.
    bool projectionReady = false;
    bool modalOpen = false;
    bool toolbarOverflowOpen = false;
    bool variationMenuOpen = false;
    bool boardAvailable = false;
    bool showingProblems = false;
    bool navigating = false;
    bool canPick = false;
    bool inspecting = false;

    std::optional<GridPosition3> cursorCell;
    std::optional<GridPosition3> pointerCell;
    std::optional<Vec3> groundPoint;
    std::optional<GridPosition3> hovered;
    std::optional<Vec2> problemMarker;
    std::optional<MakerSession::TileProperties> properties;

    std::optional<MakerSession::Region> areaSelection;
    MakerAreaViewState area {};
    std::optional<GridPosition3> areaHovered;
    std::optional<MakerSession::Region> validPaste;
    std::optional<MakerAreaViewState::Outline> cursorOutline;

    bool moving = false;
    MakerSession::StrokeMode strokeMode = MakerSession::StrokeMode::Brush;
    TileType boardTile = TileType::Air;
    bool painting = false;
    bool connecting = false;
    bool ordering = false;
    std::optional<LinkEndpoint> selectedLink;

    MakerLinkPresentation wiring;
    std::string_view coveredLinkHint;
    const Puzzle::PuzzleSelector* hoveredSelector = nullptr;

    TileType brush = TileType::Air;
    bool showPlacementHint = false;
    bool newOverworldScreen = false;
    std::string_view placementError;
    std::string_view selectorHint;

    MakerTilePropertyPanel tilePanel {};
    MakerLevelPropertyPanel levelPanel {};
    std::array<uint8_t, 4> minecartDirections {};
    std::string_view minecartRoute;

    std::optional<MakerSession::Region> frameRegion;
    MakerViewInput viewInput {};
    MakerViewAction action {};
};

MakerController::MakerController(
    MakerHost& host,
    UiContext& ui,
    InputState& input,
    const AssetManifest& assetManifest,
    const PresentationSettings& presentationSettings,
    const std::filesystem::path& saveDirectory,
    std::filesystem::path bundledCampaignRoot)
    : host_(host)
    , ui_(ui)
    , input_(input)
    , assetManifest_(assetManifest)
    , presentationSettings_(presentationSettings)
    , standaloneRoot_(saveDirectory)
    , campaignLibrary_(saveDirectory, std::move(bundledCampaignRoot))
    , draftStore_(saveDirectory / "maker-drafts")
    , recoveryStore_(saveDirectory / "maker-recovery")
    , moodLibrary_(saveDirectory / "lighting-moods.json")
{
}

void MakerController::open()
{
    if (!puzzleSession_) puzzleSession_.emplace();
    if (!session_) session_ = &*puzzleSession_;
    open_ = true;
    puzzleLibraryPrepared_ = false;
    refreshSavedPuzzles();
    checkRecovery();
}

void MakerController::close()
{
    helpOpen_ = false;
    makerOptions_.reset();
    elevatorPlacement_.reset();
    if (overworldMapOpen_) closeOverworldMap();
    if (cameraDialog_) closeCameraDialog();
    if (playtest_) endPlaytest();
    if (draftDialog_) closeDraftDialog();
    if (colorDialog_) closeColorDialog();
    (void)view_.closeToolbarOverflow();
    (void)view_.closeVariationMenu();
    view_.hideTileGuide();
    clearBoardCursor();
    host_.blurTextInput();
    moodDialog_.reset();
    finishLevelDrag();
    session_->endStroke();
    if (panel_ == MakerPanel::GroundPaint || isMakerDecorationPanel(panel_))
        setPanel(MakerPanel::Palette, false);
    updateAutosave(*session_, true);
    session_->cancelMove();
    session_->clearTileInspection();
    panel_ = MakerPanel::Palette;
    open_ = false;
    viewport_.reset();
    panPosition_.reset();
    hover_.reset();
    areaDragAnchor_.reset();
}

void MakerController::shutdown()
{
    detachedCamera_.attach(host_.window());
    if (session_) session_->endStroke();
    if (puzzleSession_) updateAutosave(*puzzleSession_, true);
    if (overworldSession_) updateAutosave(*overworldSession_, true);
}

bool MakerController::dialogOpen() const
{
    return draftDialog_.has_value() || colorDialog_.has_value() ||
        moodDialog_.has_value() || helpOpen_ || makerOptions_ || cameraDialog_.has_value() ||
        elevatorPlacement_ || overworldMapOpen_ || view_.toolbarOverflowOpen() ||
        view_.variationMenuOpen();
}

void MakerController::updateAutosave()
{
    if (open_ && session_ && !playtest_) updateAutosave(*session_);
}

void MakerController::updateDetachedCamera(float dt)
{
    detachedCamera_.update(dt, input_);
}

void MakerController::windowFocusLost()
{
    panPosition_.reset();
    if (elevatorPlacement_) ui_.cancelPointerInteraction();
    (void)view_.closeVariationMenu();
    if (open_) {
        session_->endStroke();
        session_->cancelMove();
    }
}

bool MakerController::handleBack()
{
    const auto soundRevision = soundRevision_;
    // While the options menu is open the press is its own, apart from a
    // focused text field, which always gives up focus first.
    const bool own = !host_.optionsOpen();
    if (makerOptions_ && own) {
        makerOptions_->requestClose();
        return true;
    }
    // Help and the camera dialog read the press themselves while they draw.
    if ((helpOpen_ || cameraDialog_) && own) return true;
    if (elevatorPlacement_ && own) {
        elevatorPlacement_.reset();
        ui_.cancelPointerInteraction();
    } else if (overworldMapOpen_ && !draftDialog_ && own) {
        if (!view_.cancelOverworldMapAction()) closeOverworldMap();
    } else if (panPosition_ && own) {
        panPosition_.reset();
    } else if (colorDialog_ && own) {
        colorDialog_->cancelRequested = true;
        return true;
    } else if (moodDialog_ && own) {
        moodDialog_->requestCancel();
        return true;
    } else if (draftDialog_ && own) {
        draftDialog_->inputAction = {
            .command = MakerDraftDialogAction::Command::Cancel
        };
        return true;
    } else if (open_ && own && view_.closeVariationMenu()) {
        ui_.cancelPointerInteraction();
        hover_.reset();
    } else if (host_.textInputFocused()) {
        host_.blurTextInput();
    } else if (playtest_ && own) {
        exitPlaytestBoard();
    } else if (open_ && own && meshGizmo_.dragging()) {
        finishMeshDrag(false);
        ui_.cancelPointerInteraction();
    } else if (open_ && own && view_.closeToolbarOverflow()) {
        ui_.cancelPointerInteraction();
    } else if (open_ && own && boardCursor_) {
        clearBoardCursor();
    } else if (open_ && own && panel_ != MakerPanel::Palette) {
        setPanel(MakerPanel::Palette, false);
    } else if (open_ && own && session_->selectedLinkEndpoint()) {
        session_->clearLinkSelection();
    } else if (open_ && own && session_->selectedPuzzleSelectorSource()) {
        session_->clearPuzzleSelectorSource();
    } else if (
        open_ && own &&
        (makerAreaMode(session_->tool()) || session_->selection())) {
        if (session_->tool() == MakerSession::Tool::PasteArea) {
            session_->setTool(MakerSession::Tool::SelectArea);
        } else if (session_->selection()) {
            session_->clearSelection();
        } else {
            session_->setTool(MakerSession::Tool::Paint);
        }
        areaDragAnchor_.reset();
        ui_.cancelPointerInteraction();
    } else {
        return false;
    }
    if (soundRevision_ == soundRevision) queueSound(UiSound::Back);
    return true;
}

void MakerController::releaseCameraMouse()
{
    detachedCamera_.releaseMouse(host_.window());
}

void MakerController::prepareForQuitConfirmation()
{
    finishMeshDrag();
    finishLevelDrag();
    if (makerOptions_) {
        makerOptions_.reset();
        ui_.cancelPointerInteraction();
    }
    if (elevatorPlacement_) ui_.cancelPointerInteraction();
    detachedCamera_.releaseMouse(host_.window());
    (void)view_.closeVariationMenu();
    if (draftDialog_) draftDialog_->inputAction = {};
    if (moodDialog_) moodDialog_->clearCancelRequest();
    if (colorDialog_) {
        colorDialog_->tabNavigation = {};
        colorDialog_->cancelRequested = false;
        colorPicker_.endAdjustment();
    }
}

bool MakerController::textFocused() const
{
    if (!textFieldsAvailable()) return false;
    if (colorDialog_) return colorPicker_.textFocused();
    if (moodDialog_) return moodDialog_->nameFocused();
    return draftDialog_ ? view_.draftNameFocused() : view_.tileSearchFocused();
}

void MakerController::blurTextFields()
{
    colorPicker_.blurText();
    if (moodDialog_) moodDialog_->blurName();
    view_.blurTileSearch();
    view_.blurDraftName();
}

UiTextEdit* MakerController::activeTextEdit()
{
    if (colorDialog_) return colorPicker_.activeTextEdit();
    if (moodDialog_) return moodDialog_->activeEdit();
    return draftDialog_ ? view_.activeDraftNameEdit() : view_.activeTextEdit();
}

UiRect MakerController::textCaret() const
{
    if (colorDialog_) return colorPicker_.textCaret();
    if (moodDialog_) return moodDialog_->caret();
    return draftDialog_ ? view_.draftNameCaret() : view_.textCaret();
}

bool MakerController::handleTextPress(Vec2 position, bool extendSelection)
{
    if (!textFieldsAvailable() || view_.variationMenuOpen()) return false;
    if (moodDialog_)
        return moodDialog_->handleTextPress(ui_, position, extendSelection);
    if (colorDialog_)
        return colorPicker_.handleTextPress(ui_, position, extendSelection);
    return draftDialog_
        ? view_.handleDraftNamePress(ui_, position, extendSelection)
        : view_.handleTileSearchPress(ui_, position, extendSelection);
}

bool MakerController::searchShortcutAvailable() const
{
    return textFieldsAvailable() && (!draftDialog_ || isMakerDraftPicker(draftDialog_->mode)) &&
        !colorDialog_ && !moodDialog_ && !view_.variationMenuOpen();
}

UiTextEdit* MakerController::searchTextEdit()
{
    const bool draftPicker =
        draftDialog_ && isMakerDraftPicker(draftDialog_->mode);
    return draftPicker ? view_.activeDraftNameEdit() : view_.activeTextEdit();
}

bool MakerController::focusSearch()
{
    if (view_.closeVariationMenu()) ui_.cancelPointerInteraction();
    if (!draftDialog_ && panel_ == MakerPanel::MeshDecorations)
        openDraftDialog(MakerDraftDialogMode::MeshModel, session_->editor().selectedDecorationModel());
    if (!draftDialog_ && panel_ == MakerPanel::TileDecorations)
        setPanel(MakerPanel::Palette, false);
    const bool draftPicker =
        draftDialog_ && isMakerDraftPicker(draftDialog_->mode);
    return draftPicker ? view_.focusDraftSearch() : view_.focusTileSearch();
}

bool MakerController::handlePickerKey(const SDL_Event& event)
{
    if (!draftDialog_ || !isMakerDraftPicker(draftDialog_->mode) ||
        event.type != SDL_EVENT_KEY_DOWN ||
        (event.key.key != SDLK_UP && event.key.key != SDLK_DOWN)) {
        return false;
    }
    const auto* edit = view_.activeDraftNameEdit();
    if (!edit || !edit->composition().text.empty()) return false;
    draftDialog_->keyboardNavigation.previous |= event.key.key == SDLK_UP;
    draftDialog_->keyboardNavigation.next |= event.key.key == SDLK_DOWN;
    return true;
}

std::optional<bool> MakerController::handleTextResult(
    const SDL_Event& event,
    SdlTextInputResult result)
{
    const bool consumed = result != SdlTextInputResult::Ignored;
    if (moodDialog_ &&
        (result == SdlTextInputResult::Submit ||
         result == SdlTextInputResult::Blur)) {
        moodDialog_->blurName();
        if (result == SdlTextInputResult::Blur &&
            event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)
            moodDialog_->requestCancel();
        host_.refreshTextInput();
        return true;
    }
    if (colorDialog_) {
        const bool keyDown = event.type == SDL_EVENT_KEY_DOWN &&
            !event.key.repeat &&
            event.key.windowID == SDL_GetWindowID(host_.window());
        if (keyDown && event.key.key == SDLK_TAB &&
            result != SdlTextInputResult::Consumed) {
            if (colorPicker_.textFocused()) colorPicker_.submitText();
            colorPicker_.endAdjustment();
            if (!colorPicker_.textFocused()) {
                const bool previous = (event.key.mod & SDL_KMOD_SHIFT) != 0;
                colorDialog_->tabNavigation = { .previous = previous,
                                                .next = !previous };
            }
            host_.refreshTextInput();
            return true;
        }
        if (result == SdlTextInputResult::Submit) {
            colorPicker_.submitText();
            host_.refreshTextInput();
        } else if (
            keyDown && event.key.key == SDLK_ESCAPE &&
            result == SdlTextInputResult::Blur) {
            colorDialog_->cancelRequested = true;
        } else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            host_.blurTextInput();
            colorPicker_.endAdjustment();
        }
        return consumed;
    }
    if (draftDialog_ && draftDialog_->mode == MakerDraftDialogMode::NewCampaign &&
        event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_TAB &&
        event.key.windowID == SDL_GetWindowID(host_.window()) && result != SdlTextInputResult::Consumed) {
        const bool previous = (event.key.mod & SDL_KMOD_SHIFT) != 0;
        draftDialog_->keyboardNavigation = { .previous = previous, .next = !previous };
        view_.blurDraftName();
        return true;
    }
    if (draftDialog_ && result == SdlTextInputResult::Submit) {
        if (isMakerDraftPicker(draftDialog_->mode)) {
            draftDialog_->keyboardNavigation.activate = true;
        } else {
            draftDialog_->inputAction = view_.submitDraftName();
        }
        return consumed;
    }
    if (draftDialog_ && result == SdlTextInputResult::Blur &&
        event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE) {
        draftDialog_->inputAction = {
            .command = MakerDraftDialogAction::Command::Cancel
        };
        return consumed;
    }
    return std::nullopt;
}

void MakerController::drawWorkspace(
    Vec2 viewport,
    const InputRouter::Frame& input,
    std::optional<Vec2> wheelPosition,
    float makerScale,
    float gameplayScale)
{
    if (viewport.x <= 0.0f || viewport.y <= 0.0f) return;
    navigationKeys_ = input.navigationKeys;
    const float displayScale = std::clamp(
        std::max(host_.displayScale(), viewport.y / 1080.0f), 1.0f, 3.0f);
    // The compact toolbar can overflow into More. Keep enough logical
    // height for a palette row even with the area-selection actions open.
    const float fit = std::min(viewport.x / 480.0f, viewport.y / 400.0f);
    const bool showOptions = makerOptions_ && !host_.optionsOpen();
    if (showOptions) {
        // Resolve the slider before laying out the board and toolbar so that
        // even a held pointer previews its new value on this frame.
        const int saved = static_cast<int>(std::lround(makerScale * 100.0f));
        const bool left = navigationKeys_.left.pressed || input_.actionPressed(InputAction::MoveLeft);
        const bool right = navigationKeys_.right.pressed || input_.actionPressed(InputAction::MoveRight);
        const UiNavigation navigation {
            .previous = navigationKeys_.up.pressed || (input.maker.previous && !left),
            .next = navigationKeys_.down.pressed || (input.maker.next && !right),
            .activate = navigationKeys_.activatePressed || input.maker.activate,
        };
        makerOptions_->update(ui_, viewport, displayScale, saved, navigation, int(right) - int(left));
        const int preview = makerOptions_->percent();
        makerScale = static_cast<float>(preview) / 100.0f;
        if (preview != saved && !makerOptions_->dragging()) {
            host_.saveMakerUiScale(preview);
            queueSound(UiSound::Adjust);
        }
    }
    const float scale = std::min(displayScale * makerScale, fit);
    if (playtest_) {
        // The return toolbar belongs to Maker. Prompts match normal gameplay.
        drawPlaytestWorkspace(viewport, scale, input, gameplayScale);
        return;
    }
    const auto* editedSession = session_;
    const auto revision = session_->editRevision();
    const auto soundRevision = soundRevision_;
    drawEditingWorkspace(viewport, scale, input, wheelPosition);
    if (showOptions) {
        if (makerOptions_->closing() || input_.actionPressed(InputAction::MenuBack)) {
            makerOptions_.reset();
            ui_.cancelPointerInteraction();
            queueSound(UiSound::Back);
        } else {
            makerOptions_->draw(ui_, fit / displayScale);
        }
        return;
    }
    // Revisions commit once when a stroke ends. A held drag can cross many
    // cells and frames without flooding the queue. Save/load/playtest feedback
    // already describes its action, so it takes precedence over an edit tick.
    if (!host_.optionsOpen() && session_ == editedSession &&
        session_->editRevision() != revision &&
        soundRevision_ == soundRevision) {
        queueSound(UiSound::Adjust);
    }
}

void MakerController::queueSound(UiSound sound)
{
    sounds_.push(sound);
    ++soundRevision_;
}

void MakerController::drawEditingWorkspace(
    Vec2 viewport,
    float scale,
    const InputRouter::Frame& input,
    std::optional<Vec2> wheelPosition)
{
    WorkspaceFrame frame { .input = input,
                           .viewport = viewport,
                           .scale = scale,
                           .wheelPosition = wheelPosition,
                           .wiring = MakerLinkPresentation(ui_.frameArena()) };
    if (!beginWorkspaceFrame(frame)) return;
    if (elevatorPlacement_) {
        drawElevatorPlacement(frame);
        return;
    }
    // What the pointer and the board cursor are over.
    resolveBoardCells(frame);
    resolveAreaState(frame);
    resolveHoverState(frame);
    // What the view shows on top of the board.
    buildLinkOverlay(frame);
    buildSelectorOverlay(frame);
    buildInspectionMarkers(frame);
    resolvePlacementHint(frame);
    buildPropertyPanel(frame);
    resolveFrameRegion(frame);
    if (isMakerDecorationPanel(panel_))
        drawMeshGizmo(frame.scene, frame.canPick);
    if (frame.groundPoint) {
        const Vec3 center = *frame.groundPoint;
        const auto drawRing = [&](float radius, Vec4 color) {
            constexpr int segments = 40;
            std::optional<Vec2> previous;
            for (int i = 0; i <= segments; ++i) {
                const float a = (2.0f * std::numbers::pi_v<float> / segments) * i;
                const auto point = host_.projectToScene({
                    center.x + std::cos(a) * radius, center.y + std::sin(a) * radius, center.z
                }, frame.scene);
                if (previous && point) ui_.line(*previous, *point, color, 1.5f * frame.scale);
                previous = point;
            }
        };
        ui_.pushClip(frame.scene);
        drawRing(groundBrush_.radiusTiles, {1.0f, 1.0f, 1.0f, 0.85f});
        if (groundBrush_.hardness > 0.0f && groundBrush_.hardness < 1.0f)
            drawRing(groundBrush_.radiusTiles * groundBrush_.hardness,
                {1.0f, 1.0f, 1.0f, 0.25f + groundBrush_.opacity * 0.4f});
        ui_.popClip();
    }
    if (showScreenBoundaries_ && session_->overworld() && frame.projectionReady) {
        drawMakerScreenBoundaries(ui_, frame.scene, *session_, frame.scale,
            [this, &frame](Vec3 point) { return host_.projectToScene(point, frame.scene); },
            makerNearPlane(host_, detachedCamera_));
    }
    drawWorkspaceView(frame);
    // A modal is drawn after the view so this frame's pointer edges never
    // reach the board, and it takes the rest of the frame.
    if (drawModal(frame)) return;
    if (applyCommand(frame)) return;
    handleBoardPointer(frame);
}

void MakerController::drawElevatorPlacement(const WorkspaceFrame& frame)
{
    const auto& placement = *elevatorPlacement_;
    const auto depth = session_->editor().documentDepth();
    std::span<const std::optional<Vec2>> layers;
    if (frame.projectionReady) {
        layers = projectMakerElevatorShaft(ui_.frameArena(), placement.cell, depth, frame.scene,
            [this, &frame](Vec3 point) { return host_.projectToScene(point, frame.scene); },
            makerNearPlane(host_, detachedCamera_));
    }
    MakerViewInput input {
        .wheelY = frame.input.pointer.wheel.y,
        .wheelPosition = frame.wheelPosition,
        .navigation = frame.input.maker,
    };
    input.navigation.previous |= navigationKeys_.up.pressed || navigationKeys_.left.pressed;
    input.navigation.next |= navigationKeys_.down.pressed || navigationKeys_.right.pressed;
    input.navigation.activate |= navigationKeys_.activatePressed;
    const auto action = view_.drawElevatorPlacement(ui_, frame.layout, {
        .scene = frame.scene,
        .cell = placement.cell,
        .layerCount = depth,
        .projectedLayers = layers,
        .selectedLayer = placement.stops[1],
        .error = placement.error,
    }, input);
    if (action.command != MakerElevatorPlacementAction::Command::None)
        applyElevatorPlacement(action);
}

void MakerController::applyElevatorPlacement(const MakerElevatorPlacementAction& action)
{
    using Command = MakerElevatorPlacementAction::Command;
    auto& placement = *elevatorPlacement_;
    placement.error.clear();
    switch (action.command) {
    case Command::ChooseLayer:
        if (action.layer < 0 || action.layer == placement.cell.z ||
            !std::cmp_less(action.layer, session_->editor().documentDepth())) return;
        placement.stops[1] = action.layer;
        break;
    case Command::Apply:
        if (!session_->setElevatorRoute(placement.cell, { placement.stops[0], placement.stops[1] }) &&
            !session_->status().empty()) {
            placement.error = session_->status();
            break;
        }
        [[fallthrough]];
    case Command::Cancel:
        elevatorPlacement_.reset();
        ui_.cancelPointerInteraction();
        queueSound(action.command == Command::Apply ? UiSound::Confirm : UiSound::Back);
        return;
    case Command::None:
        return;
    }
    queueSound(placement.error.empty() ? UiSound::Adjust : UiSound::Error);
}

MakerSession& MakerController::islandBaking(MakerSession& maker)
{
    maker.setBackgroundIslandBaker(
        [this](const Puzzle::Definition& definition, uint32_t seed) {
            return bakeBackgroundIslands(definition, assetManifest_, seed);
        });
    return maker;
}

std::span<const BackgroundIsland> MakerController::previewedIslands(
    MakerSession& maker)
{
    // The seed tells one puzzle from another where a new session has taken
    // the last one's place. A stroke changes the board with every cell it
    // crosses; the islands wait for it to end.
    const uint32_t seed = maker.backgroundIslandSeed();
    const bool sameDraft =
        islandPreview_.session == &maker && islandPreview_.seed == seed;
    const bool current =
        sameDraft && islandPreview_.revision == maker.editRevision();
    if (!current && !(sameDraft && maker.strokeActive())) {
        islandPreview_.session = &maker;
        islandPreview_.revision = maker.editRevision();
        islandPreview_.seed = seed;
        islandPreview_.islands.clear();
        const Puzzle::Definition definition =
            maker.editor().documentDefinition();
        if (definition.levelType == LevelType::Floating) {
            if (auto islands =
                    bakeBackgroundIslands(definition, assetManifest_, seed)) {
                islandPreview_.islands = std::move(*islands);
            }
        }
    }
    return islandPreview_.islands;
}

RenderFrameData MakerController::buildEditFrame(
    const InputRouter::Frame& input,
    FrameArena& arena,
    const MakerEditFrameEnvironment& environment)
{
    const auto& maker = *session_;
    const auto& editor = maker.editor();
    const auto& keys = input.makerEditor;
    const auto mode =
        maker.strokeActive() ? maker.strokeMode() : makerStrokeMode(keys);
    const bool inspecting = isMakerPropertyPanel(panel_);
    const bool editingDecorations = isMakerDecorationPanel(panel_);
    const bool moving = !inspecting && !editingDecorations && keys.moving && !keys.pickModifier;
    const bool selectingMoveSource = moving && !editor.pendingMove();
    const bool erasing = !inspecting && !editingDecorations &&
        (selectingMoveSource || (!moving && makerStrokeErases(maker, mode)));
    const bool connecting = maker.tool() == MakerSession::Tool::Connect &&
        !moving && mode == MakerSession::StrokeMode::Brush;
    const bool ordering =
        maker.tool() == MakerSession::Tool::ConnectSelectors && !moving &&
        mode == MakerSession::StrokeMode::Brush;
    auto hoverCell = inspecting || panel_ == MakerPanel::GroundPaint || view_.tileSearchFocused() ||
            view_.variationMenuOpen() || connecting || ordering ||
            (!moving && makerAreaMode(maker.tool()))
        ? std::nullopt
        : hover_;
    if (editingDecorations && (!maker.placingMeshDecoration() || meshGizmo_.dragging()))
        hoverCell.reset();
    if (hoverCell && !erasing && !moving && !maker.placingSelector() &&
        !maker.placingTileDecoration() && !editingDecorations &&
        makerScreenContains(editor, *hoverCell) &&
        !editor.tilePlacementError(*hoverCell, editor.selectedTile()).empty()) {
        hoverCell.reset();
    }
    const bool fullOverworld = maker.overworld() && maker.showFullOverworld();
    const auto& world = maker.overworldLayout();
    ArenaArray<RenderFrameBuilder::EditorInput::OverworldNeighbor> neighbors(
        arena, fullOverworld ? world.screens.size() : 0);
    int left = 0;
    int top = 0;
    int right = static_cast<int>(editor.documentWidth());
    int bottom = static_cast<int>(editor.documentHeight());
    uint32_t depth = editor.documentDepth();
    if (fullOverworld) {
        const OverworldSlot active = maker.currentScreenSlot();
        for (const auto& screen : world.screens) {
            if (screen.id == maker.currentScreenId()) continue;
            const int x = screen.slot.x - active.x;
            const int y = screen.slot.y - active.y;
            if (const auto* definition = maker.overworldDefinition(screen.id)) {
                const GridPosition origin {
                    x * static_cast<int>(world.screenWidth),
                    y * static_cast<int>(world.screenHeight)
                };
                neighbors.push_back({
                    .screen = screen.id,
                    .origin = origin,
                    .width = world.screenWidth,
                    .height = world.screenHeight,
                    .definition = definition,
                });
                left = std::min(left, origin.x);
                top = std::min(top, origin.y);
                right = std::max(
                    right, origin.x + static_cast<int>(world.screenWidth));
                bottom = std::max(
                    bottom, origin.y + static_cast<int>(world.screenHeight));
                depth = std::max(
                    depth, static_cast<uint32_t>(definition->layers.size()));
            }
        }
    }
    auto draggedLighting = levelDrag_ ? levelDrag_->lighting : std::nullopt;
    if (draggedLighting && draggedLighting->customMood)
        draggedLighting->customMood = moodLibrary_.resolve(*draggedLighting->customMood);
    const auto resizePreview =
        draftDialog_ && showsMakerResizePreview(draftDialog_->mode)
        ? std::optional { view_.boardResize() }
        : std::nullopt;
    using LinkColorPreview = RenderFrameBuilder::EditorInput::LinkColorPreview;
    using ColorKind = LinkColorPreview::Kind;
    std::optional<LinkColorPreview> linkColorPreview;
    // UI input is processed before this frame is built, so a drag or
    // valid text edit reaches the scene on the same frame as the picker.
    if (const auto& dialog = colorDialog_; dialog && !dialog->groundMap && !dialog->groundRock && !dialog->meshLight &&
        !PuzzleEditor::sameLinkColor(dialog->initial, colorPicker_.color())) {
        const auto endpoint = dialog->endpoint;
        const auto color = colorPicker_.color();
        if (endpoint.kind == LinkKind::Portal && maker.overworld()) {
            const auto location = makerOverworldCellAt(maker, endpoint.cell);
            if (const auto* portal = maker.overworldPortalAt(endpoint.cell);
                portal && location) {
                linkColorPreview = LinkColorPreview {
                    .kind = ColorKind::Portal,
                    .original = dialog->initial,
                    .color = color,
                    .portalScope = portal->scope,
                    .overworldPortalPair = portal->overworldPair,
                    .overworldPortalScreen = location->screen,
                };
            }
        } else if (endpoint.kind == LinkKind::Portal) {
            const auto& portals = editor.portals();
            const auto portal =
                std::ranges::find(portals, endpoint.cell, &Puzzle::Portal::cell);
            if (portal != portals.end()) {
                linkColorPreview = LinkColorPreview {
                    ColorKind::Portal, dialog->initial, color, portal->scope
                };
            }
        } else {
            linkColorPreview = LinkColorPreview {
                endpoint.kind == LinkKind::Object ? ColorKind::Object
                                                  : ColorKind::Device,
                dialog->initial,
                color,
            };
        }
    }
    const auto decorationPreviews =
        hoverCell && (maker.placingTileDecoration() || maker.placingMeshDecoration()) && !erasing && !moving
        ? std::span<const Puzzle::Decoration>(maker.decorationPlacementPreviewsView(*hoverCell))
        : std::span<const Puzzle::Decoration> {};
    auto decorationPickFilter = DecorationPickFilter::All;
    if (!resizePreview) {
        if (panel_ == MakerPanel::MeshDecorations)
            decorationPickFilter = DecorationPickFilter::Mesh;
        else if (panel_ == MakerPanel::TileDecorations ||
                 (panel_ == MakerPanel::Palette && maker.placingTileDecoration()))
            decorationPickFilter = DecorationPickFilter::Tile;
    }
    RenderFrameData frame = RenderFrameBuilder::buildEditor(
        {
            .manifest = assetManifest_,
            .editor = editor,
            .settings = presentationSettings_,
            .ambientLife = true,
            .animations = environment.animations,
            .showDebugView = showDebugView_,
            .hoverCell = hoverCell,
            .hoverDecoration = editingDecorations ? hoveredMesh_ : std::nullopt,
            .deleting = erasing &&
                (!maker.placingTileDecoration() || selectingMoveSource),
            .selectingMoveSource = selectingMoveSource,
            .allowBoardExpansion = false,
            .worldAnimationTimeSeconds = environment.worldAnimationTimeSeconds,
            .animationTransitionTimeSeconds =
                environment.animationTransitionTimeSeconds,
            .overworldScreen = maker.overworld()
                ? std::optional { maker.currentScreenId() }
                : std::nullopt,
            .backgroundIslands = maker.overworld()
                ? std::nullopt
                : std::optional { previewedIslands(*session_) },
            .useNumberedGroundMaps = false,
            .overworldNeighbors = neighbors,
            .selectorState = environment.selectorState,
            .groundGeometryCache = environment.groundGeometryCache,
            .resizePreview = resizePreview,
            .isolateActiveLayer = !elevatorPlacement_ && !inspecting &&
                maker.tool() == MakerSession::Tool::Connect &&
                maker.linkLayerIsolated(),
            .linkColorPreview = linkColorPreview,
            .allowOverworldScreenExpansion = fullOverworld &&
                !maker.placingTileDecoration() && !editingDecorations,
            .previewOverworldSelector =
                !inspecting && maker.placingSelector() && !moving && !erasing,
            .pickOverworldPortals = maker.overworld(),
            .pickOverworldSelectors = maker.overworld(),
            .decorationPreviews = decorationPreviews,
            .lightingPreview = moodDialog_
                ? std::optional { moodDialog_->preview() }
                : draggedLighting,
            .waterLookPreview = levelDrag_ ? levelDrag_->water : std::nullopt,
            .moodLibrary = &moodLibrary_,
            .groundMaskPreviews = maker.groundMaskTargets(),
            .decorationPickFilter = decorationPickFilter,
            .elevatorRoutePreview = elevatorPlacement_
                ? std::optional { RenderFrameBuilder::EditorInput::ElevatorRoutePreview {
                      elevatorPlacement_->cell, elevatorPlacement_->stops } }
                : std::nullopt,
        },
        arena);
    if (colorDialog_ && colorDialog_->meshLight) {
        for (std::size_t i = 0; i < frame.lighting.pointLightCount; ++i) {
            auto& light = frame.lighting.pointLights[i];
            if (light.emitterTileIndex && frame.tiles[*light.emitterTileIndex].editorDecorationIndex ==
                    *colorDialog_->meshLight)
                light.color = colorPicker_.color();
        }
    }
    if (cameraDialog_) {
        const CameraAngles preview =
            cameraDialog_->angles.value_or(CameraAngles {});
        frame.cameraPitchDegrees = preview.pitchDegrees;
        frame.cameraYawDegrees = preview.yawDegrees;
    }
    frame.gridOverlay = { { 0.10f, 0.12f, 0.14f, 0.78f }, 2.0f };
    if (maker.overworld() &&
        (!maker.strokeActive() || !overworldCameraExtent_)) {
        // Keep the projection stable under the cursor until the brush is
        // released.
        overworldCameraExtent_ = RenderFrameData::CameraExtent {
            .originX = left - 1,
            .originY = top - 1,
            .originZ = -1,
            .width = static_cast<uint32_t>(right - left + 2),
            .height = static_cast<uint32_t>(bottom - top + 2),
            .depth = depth + 1,
        };
    }
    if (maker.overworld())
        frame.cameraExtent = overworldCameraExtent_;
    else if (!resizePreview) {
        // The camera panel previews what players will see. Otherwise a board
        // without a set zoom keeps a cell of space around it to work in.
        const auto zoom = !cameraDialog_ ? editor.zoom()
            : cameraDialog_->zoom ? cameraDialog_->zoom
                                  : std::optional { editor.automaticZoom() };
        frame.cameraExtent = zoom ? RenderFrameBuilder::cameraExtent(*zoom)
                                  : RenderFrameData::CameraExtent {
            .originX = -1,
            .originY = -1,
            .originZ = -1,
            .width = frame.boardWidth + 2,
            .height = frame.boardHeight + 2,
            .depth = frame.boardDepth + 1,
        };
    }
    boardFootprint_ = BoardFootprint { left, top, right, bottom };
    if (!cameraDialog_ && !resizePreview) viewportCamera_.apply(frame);
    detachedCamera_.apply(frame);
    return frame;
}

void MakerController::openColorDialog(
    LinkEndpoint endpoint,
    Vec3 color,
    std::string_view groupName)
{
    session_->endStroke();
    session_->cancelMove();
    host_.blurTextInput();
    ui_.cancelPointerInteraction();
    hover_.reset();
    const std::string title = groupName.empty()
        ? std::string(tr(MakerText::GroupColor))
        : trf(MakerText::NamedGroupColor, { { "name", groupName } });
    colorPicker_.open(color, title);
    colorDialog_ = ColorDialog { .endpoint = endpoint, .initial = color };
}

void MakerController::closeColorDialog()
{
    host_.blurTextInput();
    ui_.cancelPointerInteraction();
    colorDialog_.reset();
}

void MakerController::drawColorDialog(
    Vec2 viewport,
    float scale,
    const MakerViewInput& input)
{
    auto navigation = input.navigation;
    const auto tab = std::exchange(colorDialog_->tabNavigation, {});
    if (tab.previous || tab.next) navigation = tab;
    const bool gamepad = input_.activeDevice() == ActiveInputDevice::Gamepad;
    const auto pressed = [&](InputAction action,
                             GameplayLoop::ButtonState key) {
        return static_cast<int>(
            gamepad ? input_.actionPressed(action) : key.pressed);
    };
    UiColorPickerAction action;
    {
        const UiContext::PlainStyle plain(ui_);
        action = colorPicker_.draw(
            ui_,
            viewport,
            scale,
            {
                .navigation = navigation,
                .extendTextSelection = input.extendTextSelection,
                .horizontalStep =
                    pressed(InputAction::MoveRight, navigationKeys_.right) -
                    pressed(InputAction::MoveLeft, navigationKeys_.left),
                .verticalStep = pressed(InputAction::MoveUp, navigationKeys_.up) -
                    pressed(InputAction::MoveDown, navigationKeys_.down),
            });
    }
    using Command = UiColorPickerAction::Command;
    if (colorDialog_->cancelRequested || action.command == Command::Cancel) {
        closeColorDialog();
        queueSound(UiSound::Back);
    } else if (action.command == Command::Apply) {
        if (colorDialog_->meshLight) {
            applyMeshLightColor(action.color);
            return;
        }
        if (colorDialog_->groundRock) {
            session_->setSelectedGroundRock({ session_->editor().selectedGroundRock().body, action.color });
            closeColorDialog();
            queueSound(UiSound::Confirm);
            return;
        }
        if (colorDialog_->groundMap) {
            const auto index = *colorDialog_->groundMap;
            const auto& maps = session_->editor().groundSplats();
            if (index < maps.size()) {
                auto edited = maps[index];
                edited.color = action.color;
                if (edited == maps[index] || session_->updateGroundSplat(index, edited)) {
                    closeColorDialog();
                    queueSound(UiSound::Confirm);
                    return;
                }
            }
            colorPicker_.setError(session_->status());
            queueSound(UiSound::Error);
            return;
        }
        const bool sameGroup =
            session_->selectedLinkEndpoint() == colorDialog_->endpoint;
        if (sameGroup &&
            (PuzzleEditor::sameLinkColor(action.color, colorDialog_->initial) ||
             session_->recolorSelectedLinkGroup(action.color))) {
            closeColorDialog();
            queueSound(UiSound::Confirm);
        } else {
            const auto status = session_->status();
            colorPicker_.setError(
                !sameGroup || status.empty()
                    ? tr(MakerText::TheSelectedGroupIsUnavailable)
                    : status);
            queueSound(UiSound::Error);
        }
    } else if (
        action.command == Command::CopyHex &&
        !SDL_SetClipboardText(action.hex.c_str())) {
        colorPicker_.setError(tr(MakerText::CouldNotCopyTheColorTo));
        queueSound(UiSound::Error);
    }
}

bool MakerController::handleCameraEvent(const SDL_Event& event)
{
    if (!detachedCamera_.active()) return false;

    if (event.type == SDL_EVENT_WINDOW_RESIZED ||
        event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
        viewport_.reset();
    }
    SDL_Window* const window = host_.window();
    const bool canCapture = cameraDialog_ && !host_.optionsOpen() &&
        viewport_ && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
        event.button.windowID == SDL_GetWindowID(window) &&
        ui_.contains(
            *viewport_,
            scaleUiPosition(
                { event.button.x, event.button.y },
                host_.windowSize(),
                host_.windowPixelSize()));
    const bool wasCaptured = detachedCamera_.capturingMouse();
    if (detachedCamera_.handleEvent(event, window, canCapture)) {
        if (wasCaptured != detachedCamera_.capturingMouse())
            ui_.cancelPointerInteraction();
        return true;
    }
    if (detachedCamera_.capturingMouse()) {
        if (event.type == SDL_EVENT_KEY_DOWN ||
            event.type == SDL_EVENT_KEY_UP) {
            input_.handleEvent(event, InputState::PressPolicy::Suppress);
            return true;
        }
        if (event.type == SDL_EVENT_MOUSE_WHEEL) return true;
    }
    return false;
}

void MakerController::closeCameraDialog()
{
    detachedCamera_.attach(host_.window());
    cameraDialog_.reset();
    viewport_.reset();
    hover_.reset();
    ui_.cancelPointerInteraction();
}

void MakerController::drawCameraDialog(
    const MakerLayout& layout,
    MakerViewInput input,
    bool canDetach)
{
    const bool captured = detachedCamera_.capturingMouse();
    if (captured) input.navigation = {};
    const auto action = view_.drawCameraDialog(
        ui_,
        layout,
        {
            .angles = cameraDialog_->angles,
            .defaults = CameraAngles {},
            .detached = detachedCamera_.active(),
            .canDetach = canDetach,
            .mouseCaptured = captured,
            .canZoom = !session_->overworld(),
            .zoom = cameraDialog_->zoom,
            .automaticZoom = session_->editor().automaticZoom(),
            .selectionZoom = cameraDialog_->selectionZoom,
        },
        input);
    using Command = MakerCameraDialogAction::Command;
    if (input_.actionPressed(InputAction::MenuBack)) {
        if (captured)
            detachedCamera_.releaseMouse(host_.window());
        else if (detachedCamera_.active())
            detachedCamera_.attach(host_.window());
        else
            closeCameraDialog();
        queueSound(UiSound::Back);
        return;
    }
    cameraDialog_->angles = action.angles;
    cameraDialog_->zoom = action.zoom;
    switch (action.command) {
    case Command::None:
        break;
    case Command::Cancel:
        closeCameraDialog();
        queueSound(UiSound::Back);
        break;
    case Command::Apply:
        (void)session_->setCameraAngles(action.angles);
        // Come back to the view the panel was showing.
        if (session_->setZoom(action.zoom)) viewportCamera_.resetFraming();
        closeCameraDialog();
        queueSound(UiSound::Confirm);
        break;
    case Command::ToggleDetached:
        if (detachedCamera_.active())
            detachedCamera_.attach(host_.window());
        else if (canDetach) {
            const MakerSceneCamera camera = *host_.sceneCamera();
            detachedCamera_.detach(
                camera.position,
                camera.forward,
                camera.verticalFovDegrees,
                camera.right);
        }
        ui_.cancelPointerInteraction();
        break;
    case Command::ResetPose:
        detachedCamera_.resetPose();
        break;
    }
}

void MakerController::openDraftDialog(
    MakerDraftDialogMode mode,
    std::string_view name,
    std::string errorMessage)
{
    DraftDialog dialog { .mode = mode, .pendingName = std::string(name) };
    if (isMakerDecorationPanel(panel_)) finishMeshDrag();
    if (mode == MakerDraftDialogMode::MeshModel) {
        populateMeshModels(dialog);
    } else if (mode == MakerDraftDialogMode::ArchivedPuzzles) {
        try {
            const auto shared = draftStore_.archivedPuzzles();
            for (std::size_t index = 0; index < shared.size(); ++index) {
                const auto& saved = shared[index];
                const bool duplicate = (index > 0 && shared[index - 1].name == saved.name) ||
                    (index + 1 < shared.size() && shared[index + 1].name == saved.name);
                dialog.archivedPuzzles.push_back({ saved.id,
                    duplicate ? saved.name + " (" + saved.id + ")" : saved.name, std::nullopt });
            }
            dialog.repositoryPublishRoot = repositoryPublishRoot();
            if (!dialog.repositoryPublishRoot.empty()) {
                for (const auto& entry : campaignLibrary_.archivedPuzzles(dialog.repositoryPublishRoot)) {
                    const auto number = std::to_string(entry.id.value);
                    dialog.archivedPuzzles.push_back(
                        { "repository/" + number,
                          entry.name.empty()
                              ? trf(MakerText::PuzzleNumber,
                                    { { "number", number } })
                              : entry.name + " (#" + number + ")",
                          entry.id });
                }
            }
        } catch (const std::exception& error) {
            dialog.error = error.what();
        }
    } else if (mode == MakerDraftDialogMode::ArchivedScreens) {
        refreshRepositoryScreenIds(*session_, campaign_, &dialog.error);
        dialog.archivedScreens = session_->archivedOverworldScreens();
        for (const auto id : dialog.archivedScreens)
            dialog.names.push_back(
                trf(MakerText::ScreenNumber, { { "number", id } }));
    } else if (mode == MakerDraftDialogMode::GroundTexture) {
        for (const auto& texture : assetManifest_.textures())
            dialog.names.push_back(texture.name);
        std::ranges::sort(dialog.names);
    } else if (mode == MakerDraftDialogMode::OpenCampaign) {
        try {
            dialog.campaigns = campaignLibrary_.list();
            for (const auto& campaign : dialog.campaigns) {
                dialog.names.push_back(campaign.name);
            }
        } catch (const std::exception& error) {
            dialog.error = error.what();
        }
    } else if (mode == MakerDraftDialogMode::Load ||
               mode == MakerDraftDialogMode::SelectorTarget) {
        try {
            if (mode == MakerDraftDialogMode::Load && session_->overworld()) {
                dialog.names = draftStore_.listOverworlds();
            } else {
                populatePuzzlePicker(dialog);
            }
        } catch (const std::exception& error) {
            dialog.error = error.what();
        }
    }
    if (!errorMessage.empty()) dialog.error = std::move(errorMessage);
    session_->endStroke();
    session_->cancelMove();
    host_.blurTextInput();
    if (mode == MakerDraftDialogMode::ResizeBoard) {
        const auto& editor = session_->editor();
        view_.beginResizeBoardDialog(
            editor.documentWidth(), editor.documentHeight());
    } else {
        view_.beginDraftDialog(mode, dialog.pendingName);
    }
    ui_.cancelPointerInteraction();
    hover_.reset();
    draftDialog_ = std::move(dialog);
    if (!handlingDraftAction_)
        queueSound(
            draftDialog_->error.empty() ? UiSound::Navigate : UiSound::Error);
}

void MakerController::readPuzzleCatalog()
{
    if (!puzzleLibraryPrepared_) {
        campaignLibrary_.preparePuzzleLibrary();
        puzzleLibraryPrepared_ = true;
    }
    std::vector<std::string> retired;
    savedPuzzles_ = draftStore_.listPuzzles(&retired);
    retiredPuzzleNames_ = std::move(retired);
    problemsCheckedAt_ = {};
    for (auto& target : problemTargets_)
        target.second.checkedAt = {};
}

void MakerController::refreshSavedPuzzles()
{
    try {
        readPuzzleCatalog();
    } catch (const std::exception& error) {
        log::warning(log::Category::Persistence) << "Could not list saved Maker puzzles: " << error.what();
    }
}

std::unordered_set<std::string> MakerController::currentOverworldPuzzleIds() const
{
    std::unordered_set<std::string> ids;
    for (const auto& screen : overworldSession_->overworldLayout().screens) {
        const auto* definition = overworldSession_->overworldDefinition(screen.id);
        if (!definition) continue;
        for (const auto& flag : definition->selectors) {
            if (const auto* saved = makerPuzzleFromCatalog(
                    savedPuzzles_, flag.draftId, flag.draftName, retiredPuzzleNames_))
                ids.insert(saved->id);
        }
    }
    return ids;
}

void MakerController::populatePuzzlePicker(DraftDialog& dialog)
{
    readPuzzleCatalog();
    std::unordered_set<std::string> defaults;
    if (campaign_ && campaign_->id == CampaignLibrary::defaultId) {
        defaults = currentOverworldPuzzleIds();
    } else {
        const auto official = campaignLibrary_.defaultPuzzleIds();
        defaults.insert(official.begin(), official.end());
    }
    std::vector<MakerPuzzleRow> rows;
    for (const auto& puzzleBoard : savedPuzzles_) {
        rows.push_back({puzzleBoard.id, puzzleBoard.name, defaults.contains(puzzleBoard.id), puzzleBoard.defaultPuzzle});
    }
    dialog.puzzles = std::move(rows);
}

void MakerController::switchWorkspace(std::optional<CampaignInfo> campaign, bool promptForRecovery)
{
    if ((!campaign && !campaign_) ||
        (campaign && campaign_ && campaign->id == campaign_->id)) {
        if (draftDialog_) closeDraftDialog();
        return;
    }
    const auto root =
        campaign ? campaignLibrary_.openWorkspace(*campaign) : standaloneRoot_;
    MakerDraftStore drafts(standaloneRoot_ / "maker-drafts", root / "maker-drafts");
    MakerSession puzzle;
    std::optional<MakerSession> world;
    if (campaign) {
        world.emplace();
        (void)world->newOverworldDraft(9, 7);
        if (!world->loadDraft(drafts, "Overworld"))
            throw std::runtime_error(std::string(world->status()));
        refreshRepositoryScreenIds(*world, campaign);
        for (const auto& id : campaignLibrary_.puzzleIds(*campaign)) {
            if (!drafts.findPuzzleById(id)) continue;
            if (!puzzle.loadDraft(drafts, {}, id))
                throw std::runtime_error(std::string(puzzle.status()));
            break;
        }
    }

    // Complete both outstanding journals before replacing their writer and
    // index. On a write failure leave the original documents open for retry.
    if (puzzleSession_) updateAutosave(*puzzleSession_, true);
    if (overworldSession_) updateAutosave(*overworldSession_, true);
    autosaveWriter_->flush();
    applyAutosaveResults();
    if (std::ranges::any_of(autosaves_, &AutosaveSlot::writeError))
        throw std::runtime_error(
            std::string(tr(MakerText::CouldNotSaveTheWorkingEdits)));

    if (draftDialog_) closeDraftDialog();
    elevatorPlacement_.reset();
    draftStore_ = std::move(drafts);
    recoveryStore_ = MakerRecoveryStore(root / "maker-recovery");
    autosaveWriter_.emplace(recoveryStore_);
    autosaves_ = {};
    recoveryChecked_ = false;
    campaign_ = std::move(campaign);
    puzzleSession_ = std::move(puzzle);
    overworldSession_ = std::move(world);
    session_ = campaign_ ? &*overworldSession_ : &*puzzleSession_;
    clearBoardCursor();
    paintingGroundMask_ = false;
    panel_ = MakerPanel::Palette;
    resetViewportFraming();
    problemTargets_.clear();
    savedPuzzles_.clear();
    retiredPuzzleNames_.clear();
    refreshSavedPuzzles();
    if (open_ && promptForRecovery) checkRecovery();
}

void MakerController::leaveCampaignForRemoval(std::string_view id)
{
    if (campaign_ && campaign_->id == id) switchWorkspace(std::nullopt, false);
}

void MakerController::campaignRenamed(std::string_view id, std::string_view name)
{
    if (campaign_ && campaign_->id == id) campaign_->name = name;
}

void MakerController::confirmCampaignRemoval(std::string_view id, std::string_view name)
{
    openDraftDialog(MakerDraftDialogMode::ConfirmRemoveCampaign, name);
    draftDialog_->campaignToRemove = id;
}

std::filesystem::path MakerController::repositoryPublishRoot() const
{
    if (!campaign_ || campaign_->id != CampaignLibrary::defaultId) return {};
    return host_.sourceCampaignPublishRoot();
}

void MakerController::refreshRepositoryScreenIds(
    MakerSession& session, const std::optional<CampaignInfo>& campaign, std::string* error) const
{
    if (!session.overworld() || !campaign || campaign->id != CampaignLibrary::defaultId) return;
    const auto root = host_.sourceCampaignPublishRoot();
    if (root.empty()) return;
    try {
        session.setRepositoryArchivedScreenIds(campaignLibrary_.archivedOverworldScreenIds(root));
    } catch (const std::exception& failure) {
        if (error) *error = failure.what();
        log::warning(log::Category::Persistence) << "Could not list archived repository screens: " << failure.what();
    }
}

void MakerController::saveCampaignDrafts()
{
    if (!campaign_ || !overworldSession_ || !puzzleSession_)
        throw std::runtime_error("Open the campaign in Maker before saving it.");
    if (std::ranges::any_of(autosaves_, &AutosaveSlot::unresolved))
        throw std::runtime_error("Recover or discard the pending working edits "
                                 "before saving the campaign.");
    auto& puzzle = *puzzleSession_;
    puzzle.endStroke();
    overworldSession_->endStroke();
    if (puzzle.hasUnsavedChanges() && puzzle.draftId() &&
        currentOverworldPuzzleIds().contains(*puzzle.draftId())) {
        if (islandBaking(puzzle).saveDraft(
                draftStore_, puzzle.draftName(), true, &moodLibrary_) !=
            MakerSession::SaveDraftResult::Saved)
            throw std::runtime_error(std::string(puzzle.status()));
        refreshSavedPuzzles();
        updateAutosave(puzzle, true);
    }
    if (overworldSession_->hasUnsavedChanges() ||
        overworldSession_->draftName().empty()) {
        if (overworldSession_->saveDraft(
                draftStore_, "Overworld", true, &moodLibrary_) !=
            MakerSession::SaveDraftResult::Saved)
            throw std::runtime_error(std::string(overworldSession_->status()));
        updateAutosave(*overworldSession_, true);
    }
}

void MakerController::handleCampaignAction(const MakerDraftDialogAction& action)
{
    using Command = MakerDraftDialogAction::Command;
    const auto mode = draftDialog_->mode;
    try {
        switch (action.command) {
        case Command::Cancel:
            if (mode == MakerDraftDialogMode::Campaigns)
                closeDraftDialog();
            else {
                openDraftDialog(MakerDraftDialogMode::Campaigns);
                if (mode == MakerDraftDialogMode::ConfirmRemoveCampaign && !recoveryChecked_)
                    checkRecovery();
            }
            return;
        case Command::NewCampaign:
            openDraftDialog(MakerDraftDialogMode::NewCampaign);
            return;
        case Command::CampaignFromOverworld:
            if (!campaign_ && session_->overworld())
                openDraftDialog(MakerDraftDialogMode::CampaignFromOverworld);
            return;
        case Command::OpenCampaign:
            openDraftDialog(MakerDraftDialogMode::OpenCampaign);
            return;
        case Command::Rename:
            if (mode == MakerDraftDialogMode::Campaigns && campaign_)
                openDraftDialog(MakerDraftDialogMode::RenameCampaign, campaign_->name);
            return;
        case Command::Delete:
            if (mode == MakerDraftDialogMode::Campaigns && campaign_)
                confirmCampaignRemoval(campaign_->id, campaign_->name);
            return;
        case Command::SaveCampaign:
            if (mode == MakerDraftDialogMode::Campaigns && campaign_) {
                saveCampaignDrafts();
                campaign_ = campaignLibrary_.publish(*campaign_);
                campaignStatus_ = tr(MakerText::SavedForPlayChooseThisCampaign);
                openDraftDialog(MakerDraftDialogMode::Campaigns);
            }
            return;
        case Command::PublishToRepository:
            if (mode == MakerDraftDialogMode::Campaigns) {
                const auto root = repositoryPublishRoot();
                if (!root.empty()) {
                    openDraftDialog(MakerDraftDialogMode::ConfirmPublishToRepository);
                    draftDialog_->repositoryPublishRoot = root;
                }
            }
            return;
        case Command::SubmitCampaign:
            draftDialog_->error.clear();
            campaignStatus_ = tr(MakerText::SubmissionIsOfflineUntilACampaign);
            return;
        case Command::StandaloneDrafts:
            switchWorkspace(std::nullopt);
            return;
        case Command::Submit:
            if (mode == MakerDraftDialogMode::ConfirmPublishToRepository) {
                const auto root = repositoryPublishRoot();
                if (root.empty() || root != draftDialog_->repositoryPublishRoot)
                    throw std::runtime_error("The repository destination changed. Reopen Campaigns to publish.");
                saveCampaignDrafts();
                host_.publishSourceCampaign(campaignLibrary_, *campaign_, root);
                campaignStatus_ =
                    tr(MakerText::PublishedTheOfficialCampaignToThe);
                openDraftDialog(MakerDraftDialogMode::Campaigns);
            } else if (mode == MakerDraftDialogMode::ConfirmRemoveCampaign) {
                // The host may switch this workspace before removing the on-disk campaign.
                const auto id = draftDialog_->campaignToRemove;
                const auto name = draftDialog_->pendingName;
                try {
                    host_.removeCampaign(id);
                } catch (const std::exception&) {
                    confirmCampaignRemoval(id, name);
                    throw;
                }
                campaignStatus_ = id == CampaignLibrary::defaultId
                    ? std::string(tr(MakerText::RestoredTheShippedCampaign))
                    : trf(MakerText::DeletedCampaign, { { "name", name } });
                openDraftDialog(MakerDraftDialogMode::Campaigns);
                checkRecovery();
            } else if (mode == MakerDraftDialogMode::RenameCampaign && campaign_) {
                host_.renameCampaign(campaign_->id, action.name);
                campaignStatus_ = tr(MakerText::CampaignRenamed);
                openDraftDialog(MakerDraftDialogMode::Campaigns);
            } else if (mode == MakerDraftDialogMode::NewCampaign) {
                switchWorkspace(campaignLibrary_.create(action.name, action.width, action.height));
            } else if (
                mode == MakerDraftDialogMode::CampaignFromOverworld &&
                !campaign_ && session_->overworld()) {
                if (std::ranges::any_of(autosaves_, &AutosaveSlot::unresolved))
                    throw std::runtime_error(std::string(
                        tr(MakerText::RecoverOrDiscardThePendingWorking)));
                switchWorkspace(campaignLibrary_.createFromDraft(action.name, session_->overworldDraft()));
            } else if (mode == MakerDraftDialogMode::OpenCampaign) {
                const auto found =
                    std::ranges::find(draftDialog_->names, action.name);
                if (found != draftDialog_->names.end())
                    switchWorkspace(
                        draftDialog_
                            ->campaigns[found - draftDialog_->names.begin()]);
            }
            return;
        default:
            return;
        }
    } catch (const std::exception& error) {
        if (!draftDialog_) openDraftDialog(MakerDraftDialogMode::Campaigns);
        if (mode == MakerDraftDialogMode::RenameCampaign && !view_.draftNameFocused())
            view_.beginDraftDialog(mode, action.name);
        draftDialog_->error = error.what();
    }
}

std::string_view MakerController::selectorLabel(
    const Puzzle::PuzzleSelector* selector) const
{
    if (selector) {
        if (const auto* saved = makerPuzzleFromCatalog(
                savedPuzzles_,
                selector->draftId,
                selector->draftName,
                retiredPuzzleNames_)) {
            return saved->name;
        }
        if (selector->draftId || selector->draftName)
            return tr(MakerText::MissingSavedPuzzle);
        if (selector->target) return tr(MakerText::LegacyPuzzle);
    }
    return tr(MakerText::UnassignedPuzzleSelector);
}

bool MakerController::recoveryMatchesSaved(
    const MakerRecoverySnapshot& snapshot) const
{
    if (snapshot.draftName.empty()) return false;
    try {
        if (const auto* puzzle =
                std::get_if<Puzzle::Definition>(&snapshot.document)) {
            const auto saved = snapshot.draftId
                ? draftStore_.loadById(*snapshot.draftId)
                : draftStore_.load(snapshot.draftName);
            return saved == *puzzle;
        }
        const auto& world = std::get<OverworldDraftOverride>(snapshot.document);
        const auto saved = draftStore_.loadOverworld(snapshot.draftName);
        return world.layout == saved.layout &&
            std::ranges::equal(
                   world.definitions,
                   saved.definitions,
                   [](const auto& left, const auto& right) {
                       return left.screen == right.screen &&
                           left.definition == right.definition;
                   });
    } catch (const std::exception&) {
        return false;
    }
}

void MakerController::checkRecovery()
{
    if (!recoveryChecked_) {
        for (const auto kind : makerRecoveryKinds) {
            auto& slot = autosaves_[makerRecoveryIndex(kind)];
            try {
                slot.pending = recoveryStore_.load(kind);
                slot.journalPresent = slot.pending.has_value();
                if (slot.pending && recoveryMatchesSaved(*slot.pending)) {
                    recoveryStore_.discard(kind);
                    slot = {};
                }
            } catch (const std::exception& error) {
                slot.loadError = error.what();
            }
        }
        recoveryChecked_ = true;
    }
    const auto current = session_->overworld() ? MakerRecoveryKind::Overworld
                                               : MakerRecoveryKind::Puzzle;
    if (autosaves_[makerRecoveryIndex(current)].unresolved()) {
        openRecovery(current);
    } else {
        const auto other = makerRecoveryKinds[1 - makerRecoveryIndex(current)];
        if (autosaves_[makerRecoveryIndex(other)].unresolved())
            openRecovery(other);
    }
}

void MakerController::openRecovery(MakerRecoveryKind kind, bool confirmDiscard)
{
    const auto& slot = autosaves_[makerRecoveryIndex(kind)];
    if (!slot.unresolved()) return;
    const auto mode = confirmDiscard ? MakerDraftDialogMode::DiscardAutosave
                                     : MakerDraftDialogMode::RecoverAutosave;
    std::string name = kind == MakerRecoveryKind::Puzzle
        ? std::string(tr(MakerText::UntitledPuzzle))
        : std::string(tr(MakerText::UntitledOverworld));
    if (slot.pending) {
        const auto* saved = makerPuzzleFromCatalog(
            savedPuzzles_, slot.pending->draftId, std::nullopt);
        if (saved)
            name = saved->name;
        else if (!slot.pending->draftName.empty())
            name = slot.pending->draftName;
    }
    openDraftDialog(mode, name);
    draftDialog_->recoveryKind = kind;
    if (!confirmDiscard) draftDialog_->error = slot.loadError;
}

void MakerController::updateAutosave(MakerSession& maker, bool force)
{
    if (!recoveryChecked_) return;
    applyAutosaveResults();
    const auto kind = maker.overworld() ? MakerRecoveryKind::Overworld
                                        : MakerRecoveryKind::Puzzle;
    auto& slot = autosaves_[makerRecoveryIndex(kind)];
    if (slot.unresolved()) return;
    const auto now = std::chrono::steady_clock::now();
    if (!force && (maker.strokeActive() || now < slot.nextAttempt)) return;
    if (force) maker.endStroke();
    const bool dirty = maker.hasUnsavedChanges();
    const uint64_t revision = maker.editRevision();
    if (dirty) {
        if (slot.writtenRevision == revision || slot.queuedRevision == revision)
            return;
    } else if (
        slot.discardQueued || (!slot.journalPresent && !slot.queuedRevision)) {
        return;
    }
    slot.nextAttempt = now + std::chrono::seconds(1);
    // Only the snapshot copy is taken here. Serializing it and replacing the
    // journal durably flushes the disk, so that runs on the writer's thread
    // and applyAutosaveResults() records the outcome on a later frame.
    try {
        if (dirty) {
            autosaveWriter_->save(revision, maker.recoverySnapshot());
            slot.queuedRevision = revision;
            slot.discardQueued = false;
        } else {
            autosaveWriter_->discard(kind, revision);
            slot.queuedRevision.reset();
            slot.discardQueued = true;
        }
    } catch (const std::exception& error) {
        if (!slot.writeError)
            log::warning(log::Category::Persistence)
                << "Could not update Maker autosave: " << error.what();
        slot.writeError = true;
    }
}

void MakerController::applyAutosaveResults()
{
    for (const auto& result : autosaveWriter_->takeResults()) {
        auto& slot = autosaves_[makerRecoveryIndex(result.kind)];
        // Clearing the marker lets a failed request be retried at the next
        // attempt.
        if (!result.journalPresent) {
            slot.discardQueued = false;
        } else if (slot.queuedRevision == result.revision) {
            slot.queuedRevision.reset();
        }
        if (!result.error.empty()) {
            if (!slot.writeError)
                log::warning(log::Category::Persistence)
                    << "Could not update Maker autosave: " << result.error;
            slot.writeError = true;
            continue;
        }
        slot.journalPresent = result.journalPresent;
        slot.writtenRevision = result.journalPresent
            ? std::optional { result.revision }
            : std::nullopt;
        slot.writeError = false;
    }
}

void MakerController::inspectBoardCell(GridPosition3 cell)
{
    auto& maker = *session_;
    if (maker.overworld() && !makerScreenContains(maker.editor(), cell)) {
        if (const auto location = makerOverworldCellAt(maker, cell);
            location && maker.selectOverworldScreen(location->screen)) {
            cell = location->local;
            resetViewportFraming();
        }
    }
    if (!maker.inspectTile(cell)) return;
    setPanel(MakerPanel::TileProperties);
    if (maker.puzzleSelectorAt(cell)) refreshSavedPuzzles();
}

bool MakerController::openSelectorTarget(GridPosition3 cell)
{
    if (const auto* selector = session_->puzzleSelectorAt(cell)) {
        refreshSavedPuzzles();
        const auto* saved = makerPuzzleFromCatalog(
            savedPuzzles_,
            selector->draftId,
            selector->draftName,
            retiredPuzzleNames_);
        const bool missingTarget = (selector->draftId || selector->draftName) && !saved;
        const auto previousName = selector->draftName;
        const bool legacyTarget = selector->target.has_value();
        openDraftDialog(
            MakerDraftDialogMode::SelectorTarget,
            saved ? std::string_view(saved->name) : std::string_view {});
        auto& dialog = *draftDialog_;
        dialog.itemCell = cell;
        dialog.legacySelectorTarget = legacyTarget;
        dialog.missingSelectorTarget = missingTarget;
        if (missingTarget && previousName) dialog.pendingName = *previousName;
        return true;
    }
    return false;
}

void MakerController::openLecternText(GridPosition3 cell)
{
    const auto* lectern = session_->lecternAt(cell);
    if (!lectern) return;
    openDraftDialog(
        MakerDraftDialogMode::LecternText, makerLecternField(lectern->text));
    draftDialog_->itemCell = cell;
}

void MakerController::closeDraftDialog()
{
    if (showsMakerResizePreview(draftDialog_->mode)) viewport_.reset();
    host_.blurTextInput();
    ui_.cancelPointerInteraction();
    draftDialog_.reset();
}

void MakerController::handleDraftDialogAction(
    const MakerDraftDialogAction& action)
{
    using Command = MakerDraftDialogAction::Command;
    if (action.command == Command::None) return;
    const auto mode = draftDialog_->mode;
    const auto soundRevision = soundRevision_;
    handlingDraftAction_ = true;
    applyDraftDialogAction(action);
    handlingDraftAction_ = false;
    if (soundRevision_ != soundRevision) return;
    if (action.command == Command::Cancel) {
        queueSound(UiSound::Back);
    } else if (draftDialog_ && !draftDialog_->error.empty()) {
        queueSound(UiSound::Error);
    } else if (!draftDialog_) {
        queueSound(UiSound::Confirm);
    } else if (draftDialog_->mode != mode) {
        queueSound(UiSound::Navigate);
    }
}

void MakerController::handlePuzzleArchiveAction(const MakerDraftDialogAction& action)
{
    using Mode = MakerDraftDialogMode;
    using Command = MakerDraftDialogAction::Command;
    const auto& dialog = *draftDialog_;
    const auto cell = dialog.itemCell;
    const auto origin = action.command == Command::BrowseArchivedPuzzles ? dialog.mode : dialog.archiveOrigin;
    const auto browse = [&] {
        openDraftDialog(Mode::ArchivedPuzzles);
        draftDialog_->archiveOrigin = origin;
        draftDialog_->itemCell = cell;
    };
    const auto goBack = [&](std::string_view restoredName = {}) {
        if (origin == Mode::SelectorTarget && cell && openSelectorTarget(*cell)) {
            if (!restoredName.empty()) view_.beginDraftDialog(origin, restoredName);
        } else {
            openDraftDialog(origin, restoredName);
        }
    };
    if (action.command == Command::BrowseArchivedPuzzles) {
        browse();
        return;
    }
    if (action.command == Command::Cancel) {
        if (dialog.mode == Mode::ConfirmPurgePuzzle) browse();
        else goBack();
        return;
    }
    std::optional<MakerArchivedPuzzleRow> puzzle = dialog.purgePuzzle;
    if (dialog.mode == Mode::ArchivedPuzzles) {
        const auto found = std::ranges::find(dialog.archivedPuzzles, action.puzzleId, &MakerArchivedPuzzleRow::key);
        if (found == dialog.archivedPuzzles.end()) return;
        puzzle = *found;
    }
    if (!puzzle) return;
    const auto root = dialog.repositoryPublishRoot;
    try {
        if (puzzle->repositoryId && (root.empty() || root != repositoryPublishRoot()))
            throw std::runtime_error("The repository destination changed. Reopen Archived Puzzles.");
        if (action.command == Command::Delete && dialog.mode == Mode::ArchivedPuzzles) {
            openDraftDialog(Mode::ConfirmPurgePuzzle, puzzle->name);
            draftDialog_->purgePuzzle = std::move(puzzle);
            draftDialog_->repositoryPublishRoot = root;
            draftDialog_->archiveOrigin = origin;
            draftDialog_->itemCell = cell;
        } else if (action.command == Command::Submit && dialog.mode == Mode::ConfirmPurgePuzzle) {
            if (puzzle->repositoryId) campaignLibrary_.purgeArchivedPuzzle(root, *puzzle->repositoryId);
            else draftStore_.purgeArchivedPuzzle(puzzle->key);
            browse();
        } else if (action.command == Command::Submit) {
            const auto restored = puzzle->repositoryId
                ? campaignLibrary_.restoreArchivedPuzzle(root, *puzzle->repositoryId)
                : draftStore_.restoreArchivedPuzzle(puzzle->key);
            refreshSavedPuzzles();
            if (origin == Mode::Campaigns)
                campaignStatus_ =
                    trf(MakerText::RestoredToSharedLibrary,
                        { { "name", restored.name } });
            goBack(restored.name);
        }
    } catch (const std::exception& error) {
        draftDialog_->error = error.what();
    }
}

void MakerController::applyDraftDialogAction(
    const MakerDraftDialogAction& action)
{
    using Command = MakerDraftDialogAction::Command;
    if (action.command == Command::None) return;

    auto& dialog = *draftDialog_;
    auto& maker = *session_;
    if (action.command == Command::FilterPuzzleTiles) {
        // Read each saved board at most once per picker, and only on demand.
        if (!dialog.puzzleTilesLoaded) {
            for (auto& puzzle : dialog.puzzles) {
                try {
                    puzzle.tiles =
                        makerPuzzleTiles(draftStore_.loadById(puzzle.id));
                } catch (const std::exception& error) {
                    // Keep damaged drafts accessible in the unfiltered list.
                    log::warning(log::Category::Persistence)
                        << "Could not read tiles for Maker puzzle " << puzzle.id
                        << ": " << error.what();
                }
            }
            dialog.puzzleTilesLoaded = true;
        }
        view_.beginPuzzleTileFilter();
        ui_.cancelPointerInteraction();
        queueSound(UiSound::Navigate);
        return;
    }
    if (action.command == Command::Cancel && view_.closePuzzleTileFilter()) {
        ui_.cancelPointerInteraction();
        return;
    }
    if (action.command == Command::BrowseArchivedPuzzles || dialog.mode == MakerDraftDialogMode::ArchivedPuzzles ||
        dialog.mode == MakerDraftDialogMode::ConfirmPurgePuzzle) {
        handlePuzzleArchiveAction(action);
        return;
    }
    if (dialog.mode == MakerDraftDialogMode::ArchivedScreens) {
        if (action.command == Command::Cancel) {
            closeDraftDialog();
        } else if (action.command == Command::Submit) {
            const auto found = std::ranges::find(dialog.names, action.name);
            if (found == dialog.names.end()) return;
            const auto id = dialog.archivedScreens[found - dialog.names.begin()];
            closeDraftDialog();
            view_.chooseRestoreSlot(id);
        }
        return;
    }
    if (dialog.mode == MakerDraftDialogMode::Campaigns ||
        dialog.mode == MakerDraftDialogMode::ConfirmPublishToRepository ||
        dialog.mode == MakerDraftDialogMode::ConfirmRemoveCampaign ||
        dialog.mode == MakerDraftDialogMode::RenameCampaign ||
        dialog.mode == MakerDraftDialogMode::NewCampaign ||
        dialog.mode == MakerDraftDialogMode::CampaignFromOverworld ||
        dialog.mode == MakerDraftDialogMode::OpenCampaign) {
        handleCampaignAction(action);
        return;
    }
    if (dialog.recoveryKind) {
        const auto kind = *dialog.recoveryKind;
        auto& slot = autosaves_[makerRecoveryIndex(kind)];
        const bool confirmingDiscard =
            dialog.mode == MakerDraftDialogMode::DiscardAutosave;
        if (action.command == Command::Cancel) {
            if (confirmingDiscard)
                openRecovery(kind);
            else
                host_.requestBack();
        } else if (action.command == Command::Discard) {
            openRecovery(kind, true);
        } else if (confirmingDiscard) {
            try {
                // Let any journal write still in flight land before the
                // store is used from this thread, then drop its result with
                // the slot below.
                autosaveWriter_->flush();
                applyAutosaveResults();
                recoveryStore_.discard(kind);
            } catch (const std::exception& error) {
                dialog.error = error.what();
                return;
            }
            slot = {};
            closeDraftDialog();
            const auto activeKind = maker.overworld()
                ? MakerRecoveryKind::Overworld
                : MakerRecoveryKind::Puzzle;
            if (autosaves_[makerRecoveryIndex(activeKind)].unresolved())
                checkRecovery();
        } else if (slot.pending) {
            if (kind == MakerRecoveryKind::Overworld) {
                (void)ensureOverworldSession();
            } else if (!puzzleSession_) {
                puzzleSession_.emplace();
            }
            auto& session = kind == MakerRecoveryKind::Puzzle
                ? puzzleSession_
                : overworldSession_;
            auto snapshot = *slot.pending;
            try {
                if (snapshot.draftId) {
                    if (const auto saved =
                            draftStore_.findPuzzleById(*snapshot.draftId)) {
                        snapshot.draftName = saved->name;
                    } else {
                        snapshot.draftId.reset();
                        snapshot.draftName.clear();
                    }
                } else if (
                    kind == MakerRecoveryKind::Overworld &&
                    !snapshot.draftName.empty()) {
                    const auto names = draftStore_.listOverworlds();
                    if (!std::ranges::binary_search(names, snapshot.draftName))
                        snapshot.draftName.clear();
                }
            } catch (const std::exception& error) {
                dialog.error = error.what();
                return;
            }
            if (session->restoreRecovery(std::move(snapshot))) {
                refreshRepositoryScreenIds(*session, campaign_);
                session_ = &*session;
                slot.pending.reset();
                slot.loadError.clear();
                slot.writtenRevision = session->editRevision();
                resetViewportFraming();
                closeDraftDialog();
            } else {
                dialog.error = session->status();
            }
        }
        return;
    }
    if (dialog.mode == MakerDraftDialogMode::Load &&
        (action.command == Command::Rename ||
         action.command == Command::Delete)) {
        const auto mode = action.command == Command::Rename
            ? MakerDraftDialogMode::RenameDraft
            : MakerDraftDialogMode::DeleteDraft;
        try {
            if (maker.overworld()) {
                openDraftDialog(mode, action.name);
            } else {
                const auto saved = draftStore_.findPuzzleById(action.puzzleId);
                if (saved) {
                    openDraftDialog(mode, saved->name);
                    draftDialog_->savedPuzzleId = saved->id;
                } else {
                    dialog.error = tr(MakerText::ThisSavedPuzzleIsNoLonger);
                }
            }
        } catch (const std::exception& error) {
            dialog.error = error.what();
        }
        return;
    }
    if (action.command == Command::Cancel) {
        if (dialog.mode == MakerDraftDialogMode::Overwrite) {
            openDraftDialog(MakerDraftDialogMode::Save, dialog.pendingName);
        } else if (
            dialog.mode == MakerDraftDialogMode::Discard ||
            dialog.mode == MakerDraftDialogMode::RenameDraft ||
            dialog.mode == MakerDraftDialogMode::DeleteDraft) {
            openDraftDialog(MakerDraftDialogMode::Load, dialog.pendingName);
        } else if (
            dialog.mode == MakerDraftDialogMode::DiscardNew ||
            dialog.mode == MakerDraftDialogMode::ConfirmCrop) {
            dialog.mode = dialog.mode == MakerDraftDialogMode::DiscardNew
                ? MakerDraftDialogMode::NewDraft
                : MakerDraftDialogMode::ResizeBoard;
            dialog.error.clear();
            view_.resumeBoardSizeDialog();
            ui_.cancelPointerInteraction();
        } else {
            closeDraftDialog();
        }
        return;
    }

    if (dialog.mode == MakerDraftDialogMode::MeshModel || dialog.mode == MakerDraftDialogMode::MeshValue) {
        submitMeshDialog(action.name);
        return;
    }
    if (dialog.mode == MakerDraftDialogMode::GroundTexture ||
        dialog.mode == MakerDraftDialogMode::GroundBrushValue ||
        dialog.mode == MakerDraftDialogMode::RenameGroundMap) {
        submitGroundPaintDialog(action.name);
        return;
    }

    if (dialog.mode == MakerDraftDialogMode::RenameDraft ||
        dialog.mode == MakerDraftDialogMode::DeleteDraft) {
        const bool renaming = dialog.mode == MakerDraftDialogMode::RenameDraft;
        std::string renamed;
        try {
            if (dialog.savedPuzzleId) {
                if (renaming) {
                    auto saved = draftStore_.renamePuzzle(
                        *dialog.savedPuzzleId, action.name);
                    maker.updateSavedDraftName(saved.id, saved.name);
                    renamed = std::move(saved.name);
                } else {
                    draftStore_.deletePuzzle(*dialog.savedPuzzleId);
                }
            } else if (maker.overworld()) {
                if (renaming) {
                    draftStore_.renameOverworld(
                        dialog.pendingName, action.name);
                    maker.updateSavedOverworldName(
                        dialog.pendingName, action.name);
                    renamed = action.name;
                } else {
                    draftStore_.deleteOverworld(dialog.pendingName);
                }
            } else {
                dialog.error = tr(MakerText::ThisSavedPuzzleIsNoLonger);
                return;
            }
        } catch (const std::exception& error) {
            dialog.error = error.what();
            return;
        }
        if (!renaming)
            maker.detachDeletedDraft(dialog.pendingName, dialog.savedPuzzleId);
        if (!maker.overworld()) refreshSavedPuzzles();
        updateAutosave(maker, true);
        openDraftDialog(MakerDraftDialogMode::Load, renamed);
        return;
    }

    if (dialog.mode == MakerDraftDialogMode::ConfirmDeleteLayer) {
        if (dialog.layer == maker.editor().activeLayer() &&
            maker.deleteLayer(true)) {
            viewport_.reset();
            hover_.reset();
            areaDragAnchor_.reset();
            closeDraftDialog();
        } else {
            dialog.error = maker.status();
        }
        return;
    }

    if (dialog.mode == MakerDraftDialogMode::LecternText ||
        dialog.mode == MakerDraftDialogMode::SelectorTarget) {
        bool changed = dialog.mode == MakerDraftDialogMode::LecternText &&
            action.name == dialog.pendingName;
        if (!changed && dialog.itemCell) {
            if (dialog.mode == MakerDraftDialogMode::LecternText) {
                changed = maker.editLectern(
                    *dialog.itemCell, makerLecternText(action.name));
            } else {
                try {
                    const auto saved = action.puzzleId.empty()
                        ? std::nullopt
                        : draftStore_.findPuzzleById(action.puzzleId);
                    if (!saved && !action.name.empty()) {
                        dialog.error = tr(MakerText::ThisSavedPuzzleIsNoLonger);
                        return;
                    }
                    const auto name =
                        saved ? std::optional { saved->name } : std::nullopt;
                    const auto id =
                        saved ? std::optional { saved->id } : std::nullopt;
                    const auto* selector =
                        maker.puzzleSelectorAt(*dialog.itemCell);
                    changed = selector && !selector->target &&
                        selector->draftId == id && selector->draftName == name;
                    if (!changed)
                        changed = maker.attachSelectorPuzzle(
                            *dialog.itemCell, name, id);
                } catch (const std::exception& error) {
                    dialog.error = error.what();
                    return;
                }
            }
        }
        if (changed)
            closeDraftDialog();
        else
            dialog.error = maker.status();
        return;
    }

    if (dialog.mode == MakerDraftDialogMode::ResizeBoard ||
        dialog.mode == MakerDraftDialogMode::ConfirmCrop) {
        const bool cropConfirmed =
            dialog.mode == MakerDraftDialogMode::ConfirmCrop;
        const BoardResize board = view_.boardResize();
        const std::size_t removedTiles = cropConfirmed
            ? 0
            : maker.resizeTileLossCount(board);
        if (removedTiles != 0) {
            openDraftDialog(MakerDraftDialogMode::ConfirmCrop);
            draftDialog_->removedTileCount = removedTiles;
        } else if (maker.resizeDraft(board, cropConfirmed,
                       [this](std::string_view texture) { return host_.loadGroundMask(texture); })) {
            if (boardCursor_) {
                boardCursor_->x -= board.origin.x;
                boardCursor_->y -= board.origin.y;
            }
            resetViewportFraming();
            closeDraftDialog();
        } else {
            dialog.error = maker.status();
        }
        return;
    }

    if (dialog.mode == MakerDraftDialogMode::NewDraft ||
        dialog.mode == MakerDraftDialogMode::DiscardNew) {
        if (dialog.mode == MakerDraftDialogMode::NewDraft &&
            maker.hasUnsavedChanges()) {
            openDraftDialog(MakerDraftDialogMode::DiscardNew);
        } else if (maker.newDraft(action.width, action.height)) {
            refreshRepositoryScreenIds(maker, campaign_);
            updateAutosave(maker, true);
            resetViewportFraming();
            closeDraftDialog();
        } else {
            dialog.error = maker.status();
        }
        return;
    }

    if (dialog.mode == MakerDraftDialogMode::NameLinkGroup ||
        dialog.mode == MakerDraftDialogMode::RenameLinkGroup) {
        const auto endpoint = maker.selectedLinkEndpoint();
        const auto color = endpoint
            ? maker.editor().linkEndpointColor(*endpoint)
            : std::nullopt;
        bool saved = false;
        if (dialog.mode == MakerDraftDialogMode::NameLinkGroup) {
            saved = maker.createSelectedLinkGroup(action.name);
        } else if (endpoint && color) {
            const auto kind = makerGroupKind(endpoint->kind);
            saved = maker.editor().linkGroupName(kind, *color) == action.name ||
                maker.renameLinkGroup(kind, *color, action.name);
        }
        if (saved)
            closeDraftDialog();
        else
            dialog.error = maker.status().empty()
                ? tr(MakerText::SelectALinkEndpointFirst)
                : maker.status();
        return;
    }

    if (dialog.mode == MakerDraftDialogMode::Load && !action.puzzleId.empty())
        dialog.savedPuzzleId = action.puzzleId;
    const std::string_view name =
        dialog.mode == MakerDraftDialogMode::Overwrite ||
            dialog.mode == MakerDraftDialogMode::Discard
        ? dialog.pendingName
        : action.name;
    if (dialog.mode == MakerDraftDialogMode::Save ||
        dialog.mode == MakerDraftDialogMode::Overwrite) {
        const bool overwrite = dialog.mode == MakerDraftDialogMode::Overwrite ||
            name == maker.draftName();
        switch (islandBaking(maker).saveDraft(
            draftStore_, name, overwrite, &moodLibrary_)) {
        case MakerSession::SaveDraftResult::Saved:
            if (!maker.overworld()) refreshSavedPuzzles();
            updateAutosave(maker, true);
            closeDraftDialog();
            return;
        case MakerSession::SaveDraftResult::NameExists:
            openDraftDialog(MakerDraftDialogMode::Overwrite, name);
            return;
        case MakerSession::SaveDraftResult::Failed:
            break;
        }
    } else if (
        dialog.mode == MakerDraftDialogMode::Load &&
        maker.hasUnsavedChanges()) {
        openDraftDialog(MakerDraftDialogMode::Discard, name);
        if (!action.puzzleId.empty()) draftDialog_->savedPuzzleId = action.puzzleId;
        return;
    } else if (maker.loadDraft(draftStore_, name, dialog.savedPuzzleId)) {
        refreshRepositoryScreenIds(maker, campaign_);
        updateAutosave(maker, true);
        resetViewportFraming();
        closeDraftDialog();
        return;
    }
    dialog.error = maker.status();
}

void MakerController::startPlaytest()
{
    finishMeshDrag();
    finishLevelDrag();
    session_->cancelMove();
    updateAutosave(*session_, true);
    std::optional<OverworldMap> world;
    std::optional<Puzzle> puzzleBoard;
    std::optional<solution::SolveToStore> capture;
    if (session_->overworld()) {
        world = session_->buildOverworldPlaytestMap();
        if (world) puzzleBoard = world->board();
    } else {
        if (!host_.sourceCampaignPublishRoot().empty()) {
            capture.emplace();
            capture->name = session_->draftName().empty() ? "Maker puzzle draft" : session_->draftName();
        }
        puzzleBoard = islandBaking(*session_).buildPlaytestPuzzle(
            capture ? &capture->definition : nullptr);
    }
    if (!puzzleBoard) {
        queueSound(UiSound::Error);
        return;
    }

    auto& playtest = playtest_.emplace();
    playtest.board.solutionCapture = std::move(capture);
    playtest.overworld = std::move(world);
    if (playtest.overworld) {
        try {
            readPuzzleCatalog();
            for (const auto& selector : playtest.overworld->selectors()) {
                const auto* saved = makerPuzzleFromCatalog(savedPuzzles_, selector.draftId,
                    selector.draftName, retiredPuzzleNames_);
                if (saved)
                    playtest.selectorTargets.emplace(selector.runtimeId, *saved);
            }
        } catch (const std::exception& error) {
            log::warning(log::Category::Gameplay)
                << "Could not list saved Maker puzzles: " << error.what();
        }
    }
    initializePlaytestBoard(
        playtest.board,
        std::move(*puzzleBoard),
        playtest.overworld ? &*playtest.overworld : nullptr);
    host_.blurTextInput();
    ui_.cancelPointerInteraction();
    viewport_.reset();
    hover_.reset();
    queueSound(UiSound::Confirm);
}

void MakerController::initializePlaytestBoard(
    PlaytestBoard& board,
    Puzzle puzzleBoard,
    const OverworldMap* world)
{
    board.puzzle = std::move(puzzleBoard);
    host_.configurePlaytest(board.session, board.presentation);
    board.session.reset(board.puzzle);
    board.presentation.resetEntities(board.session.state());
    const CameraAngles angles =
        makerPlaytestAngles(board.puzzle, world, board.session.state());
    board.presentation.updateCameraPitch(angles.pitchDegrees, 0.0f, 0.0f);
    board.presentation.updateCameraYaw(angles.yawDegrees, 0.0f, 0.0f);
    board.solved = rules::isAtUnlockedEnd(board.puzzle, board.session.state());
    host_.ensurePuzzleAssets(board.puzzle);
    host_.setAtmosphere(board.puzzle);
}

void MakerController::endPlaytest()
{
    playtest_.reset();
    host_.restoreAtmosphere();
    ui_.cancelPointerInteraction();
    viewport_.reset();
    hover_.reset();
}

GameplayLoop::UpdateResult MakerController::updatePlaytestGameplay(const GameplayLoop::InputFrame& input, float dt)
{
    auto& board = playtest_->activeBoard();
    auto& capture = board.solutionCapture;
    if (capture) capture->frames.push_back({ .input = input, .elapsedSeconds = dt });
    const auto result = GameplayLoop::update(board.puzzle, board.session, board.presentation, input, dt, true);
    if (capture && result.draftSolved) {
        host_.savePlaytestSolution(std::move(*capture));
        capture.reset();
    }
    return result;
}

void MakerController::exitPlaytestBoard()
{
    queueSound(UiSound::Back);
    auto& playtest = *playtest_;
    if (!playtest.puzzle) {
        endPlaytest();
        return;
    }
    playtest.puzzle.reset();
    host_.setAtmosphere(playtest.board.puzzle);
    ui_.cancelPointerInteraction();
}

const OverworldSelectorRuntime* MakerController::currentPlaytestSelector() const
{
    const auto& playtest = *playtest_;
    if (!playtest.overworld || playtest.puzzle ||
        playtest.board.session.readingLectern())
        return nullptr;
    const auto* selector = CampaignSession::selectorForInteraction(
        playtest.board.puzzle, playtest.board.session);
    return selector ? MakerPuzzleProgress::findSelector(
                          playtest.overworld->selectors(), selector->id)
                    : nullptr;
}

const MakerDraftStore::SavedPuzzle* MakerController::playtestTarget(
    const OverworldSelectorRuntime& selector) const
{
    const auto& targets = playtest_->selectorTargets;
    const auto found = targets.find(selector.runtimeId);
    return found == targets.end() ? nullptr : &found->second;
}

std::optional<uint32_t> MakerController::playtestPrerequisite(
    const OverworldSelectorRuntime& selector) const
{
    const auto& playtest = *playtest_;
    return playtest.progress.unsolvedPrerequisite(
        selector,
        playtest.overworld->selectors(),
        [this](const OverworldSelectorRuntime& prerequisite)
            -> std::optional<std::string_view> {
            if (const auto* target = playtestTarget(prerequisite))
                return target->id;
            return std::nullopt;
        });
}

PuzzleSelectorStatus MakerController::playtestSelectorStatus(
    const OverworldSelectorRuntime& selector) const
{
    const auto& playtest = *playtest_;
    const auto* target = playtestTarget(selector);
    if (!target || playtest.invalidPuzzles.contains(target->id) ||
        playtestPrerequisite(selector)) {
        return PuzzleSelectorStatus::Unavailable;
    }
    return playtest.progress.solved(target->id)
        ? PuzzleSelectorStatus::Solved
        : PuzzleSelectorStatus::Playable;
}

bool MakerController::tryEnterPlaytestSelector()
{
    const auto* selector = currentPlaytestSelector();
    if (!selector ||
        playtestSelectorStatus(*selector) == PuzzleSelectorStatus::Unavailable)
        return false;

    auto& playtest = *playtest_;
    const auto& target = *playtestTarget(*selector);
    try {
        auto definition = draftStore_.loadById(target.id);
        auto puzzleBoard = Puzzle::loadFromDefinition(definition, target.name);
        auto& puzzle = playtest.puzzle.emplace();
        puzzle.id = target.id;
        initializePlaytestBoard(puzzle.board, std::move(puzzleBoard), nullptr);
        if (!host_.sourceCampaignPublishRoot().empty()) {
            puzzle.board.solutionCapture = solution::SolveToStore{
                .name = target.name, .definition = std::move(definition),
            };
        }
        if (puzzle.board.solved) playtest.progress.recordCompletion(target.id);
    } catch (const std::exception& error) {
        playtest.puzzle.reset();
        playtest.invalidPuzzles.emplace(target.id, error.what());
        queueSound(UiSound::Error);
        return false;
    }
    ui_.cancelPointerInteraction();
    queueSound(UiSound::Confirm);
    return true;
}

std::string_view MakerController::playtestSelectorHint(
    const OverworldSelectorRuntime& selector) const
{
    const auto& playtest = *playtest_;
    if (!selector.draftName && !selector.draftId)
        return tr(MakerText::AttachASavedPuzzleToThis);
    const auto* target = playtestTarget(selector);
    if (!target)
        return trf(
            ui_.frameArena(), MakerText::SavedPuzzleMissing,
            { { "name",
                selector.draftName ? std::string_view(*selector.draftName)
                                   : tr(MakerText::PuzzleSelectorTarget) } });
    if (const auto error = playtest.invalidPuzzles.find(target->id);
        error != playtest.invalidPuzzles.end()) {
        return error->second;
    }
    const auto& selectors = playtest.overworld->selectors();
    if (const auto pending = playtestPrerequisite(selector)) {
        const auto* prerequisite =
            MakerPuzzleProgress::findSelector(selectors, *pending);
        const auto* required =
            prerequisite ? playtestTarget(*prerequisite) : nullptr;
        return required
            ? trf(ui_.frameArena(), MakerText::CompleteToUnlock,
                  { { "required", required->name },
                    { "target", target->name } })
            : tr(MakerText::ThePrerequisiteSelectorNeedsASaved);
    }
    return target->name;
}

void MakerController::drawPlaytestSelectorPrompt(UiRect scene, Vec2 viewport, float userScale)
{
    if (!host_.sceneCamera()) return;
    const auto bounds = host_.primaryPlayerBounds();
    if (!bounds) return;
    const auto device = input_.activeDevice() == ActiveInputDevice::Gamepad
        ? BindingDeviceClass::Gamepad
        : BindingDeviceClass::Keyboard;
    const auto* binding = SelectorPrompt::bindingView(input_.bindings(), InputAction::MenuConfirm, device);
    if (!binding) return;
    const auto* icon = InputPromptCatalog {}.glyphForBinding(*binding, input_.activeGamepadPresentation());
    const Vec2 playerTop = scene.position +
        scaleUiPosition(bounds->position + Vec2 { bounds->size.x * 0.5f, 0.0f },
                        viewport,
                        scene.size);
    const Vec2 tip { playerTop.x,
        std::max(playerTop.y - 10.0f * userScale, scene.position.y + 56.0f * userScale) };
    ui_.pushClip(scene);
    if (icon) {
        SelectorPrompt::draw(ui_, tip, *icon, nullptr, userScale);
    } else {
        const auto label = SelectorPrompt::bindingLabel(
            input_.bindings(), InputAction::MenuConfirm, device, ui_.frameArena());
        SelectorPrompt::draw(ui_, tip, label, {}, userScale);
    }
    ui_.popClip();
}

void MakerController::toggleOverworld()
{
    session_->endStroke();
    if (panel_ == MakerPanel::GroundPaint || isMakerDecorationPanel(panel_))
        setPanel(MakerPanel::Palette, false);
    updateAutosave(*session_, true);
    session_->cancelMove();
    session_->clearTileInspection();
    if (session_->overworld()) {
        session_ = &*puzzleSession_;
    } else {
        session_ = &ensureOverworldSession();
    }
    host_.blurTextInput();
    resetViewportFraming();
    ui_.cancelPointerInteraction();
    checkRecovery();
    queueSound(UiSound::Navigate);
}

MakerSession& MakerController::ensureOverworldSession()
{
    if (!overworldSession_) {
        // A new session edits a puzzle until it is given an overworld.
        overworldSession_.emplace();
        (void)overworldSession_->newOverworldDraft(9, 7);
    }
    return *overworldSession_;
}

void MakerController::resetViewportFraming()
{
    viewportCamera_.resetFraming();
    viewport_.reset();
    panPosition_.reset();
    hover_.reset();
    areaDragAnchor_.reset();
    boardAreaAnchor_.reset();
    boardReveal_ = boardCursor_.has_value();
    overworldCameraExtent_.reset();
    boardFootprint_.reset();
    problemFocus_.reset();
    problemsCheckedAt_ = {};
}

bool MakerController::updateViewportNavigation(
    const InputRouter::PointerInput& pointer,
    UiRect scene,
    std::optional<Vec2> wheelPosition,
    bool enabled)
{
    if (!enabled || scene.size.x <= 0.0f || scene.size.y <= 0.0f) {
        panPosition_.reset();
        return false;
    }

    const auto toPixels = [&](Vec2 point) {
        return scaleUiPosition(
            point, host_.windowSize(), host_.windowPixelSize());
    };
    const bool editing = pointer.primaryDown || session_->strokeActive() ||
        meshGizmo_.dragging() || areaDragAnchor_;
    if (!panPosition_ && !editing && pointer.middlePressedAt) {
        const Vec2 press = toPixels(*pointer.middlePressedAt);
        if (ui_.contains(scene, press)) {
            panPosition_ = press;
            session_->cancelMove();
            ui_.cancelPointerInteraction();
        }
    }
    if (panPosition_) {
        if (pointer.middleDown || pointer.middleReleasedAt) {
            const Vec2 current = pointer.middleReleasedAt
                ? toPixels(*pointer.middleReleasedAt)
                : ui_.mousePosition();
            Vec2 delta = current - *panPosition_;
            if (const auto board = projectedBoardFootprint(scene)) {
                delta = MakerViewportCamera::limitPan(delta, *board, scene);
            }
            viewportCamera_.pan(delta, scene.size);
            panPosition_ = current;
        }
        if (!pointer.middleDown) panPosition_.reset();
        return true;
    }
    if (!editing && pointer.wheel.y != 0.0f && wheelPosition &&
        ui_.contains(scene, *wheelPosition)) {
        auto board = projectedBoardFootprint(scene);
        const float factor =
            viewportCamera_.zoom(pointer.wheel.y, *wheelPosition, scene);
        if (board && factor != 1.0f) {
            // Zooming in beside the board pushes it away from the pointer,
            // and far enough in, off the screen. Scale last frame's
            // footprint the way the zoom just did and pan back whatever is
            // missing.
            for (Vec2& corner : *board) {
                corner = *wheelPosition + (corner - *wheelPosition) * factor;
            }
            const Vec2 correction =
                MakerViewportCamera::limitPan({}, *board, scene);
            if (correction != Vec2 {}) {
                viewportCamera_.pan(correction, scene.size);
            }
        }
        return true;
    }
    return false;
}

std::optional<MakerViewportCamera::Footprint> MakerController::
    projectedBoardFootprint(UiRect scene)
{
    if (!boardFootprint_) return std::nullopt;
    const auto& board = *boardFootprint_;
    // The top of the ground layer, where the board cursor is projected too.
    constexpr float surface = 1.0f;
    const std::array<Vec3, 4> corners {
        Vec3 { static_cast<float>(board.left),
               static_cast<float>(board.top),
               surface },
        Vec3 { static_cast<float>(board.right),
               static_cast<float>(board.top),
               surface },
        Vec3 { static_cast<float>(board.right),
               static_cast<float>(board.bottom),
               surface },
        Vec3 { static_cast<float>(board.left),
               static_cast<float>(board.bottom),
               surface },
    };
    MakerViewportCamera::Footprint projected {};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto pixel = host_.projectToScene(corners[i], scene);
        // A corner the camera cannot project leaves nothing to measure
        // against, so the gesture is not limited.
        if (!pixel) return std::nullopt;
        projected[i] = *pixel;
    }
    return projected;
}

void MakerController::clearBoardCursor()
{
    boardCursor_.reset();
    boardAreaAnchor_.reset();
    boardDirection_ = {};
    boardReveal_ = false;
}

std::string_view MakerController::boardCursorHint()
{
    constexpr std::array directions {
        InputAction::MakerBoardUp,
        InputAction::MakerBoardDown,
        InputAction::MakerBoardLeft,
        InputAction::MakerBoardRight,
    };
    const bool gamepad = input_.activeDevice() == ActiveInputDevice::Gamepad;
    const auto device =
        gamepad ? BindingDeviceClass::Gamepad : BindingDeviceClass::Keyboard;
    const InputBindings& bindings = input_.bindings();
    bool current = boardCursorHint_.device == device;
    for (std::size_t i = 0; i < directions.size(); ++i) {
        const auto& saved = bindings.forAction(directions[i]);
        if (boardCursorHint_.bindings[i] == saved) continue;
        boardCursorHint_.bindings[i] = saved;
        current = false;
    }
    if (!current) {
        boardCursorHint_.device = device;
        boardCursorHint_.text = trf(
            gamepad ? MakerText::BoardCursorHintGamepad
                    : MakerText::BoardCursorHintKeyboard,
            { { "keys",
                makerHelp::boardCursorDirectionsLabel(ui_.frameArena(), bindings, device) } });
    }
    return boardCursorHint_.text;
}

void MakerController::toggleBoardCursor(std::optional<GridPosition3> hovered)
{
    if (boardCursor_) {
        clearBoardCursor();
        return;
    }
    auto& maker = *session_;
    const auto& editor = maker.editor();
    if (editor.documentWidth() == 0 || editor.documentHeight() == 0) return;
    maker.endStroke();
    maker.cancelMove();
    areaDragAnchor_.reset();
    ui_.cancelPointerInteraction();
    boardCursor_ = hovered && makerScreenContains(editor, *hovered)
        ? xy(*hovered)
        : GridPosition {
              static_cast<int>(editor.documentWidth() / 2),
              static_cast<int>(editor.documentHeight() / 2),
          };
    boardReveal_ = true;
}

std::optional<GridPosition3> MakerController::updateBoardCursor(
    GridPosition direction,
    UiRect scene,
    bool projectionReady)
{
    if (!boardCursor_) return std::nullopt;
    auto& maker = *session_;
    const auto& editor = maker.editor();
    if (editor.documentWidth() == 0 || editor.documentHeight() == 0)
        return std::nullopt;
    auto& cursor = *boardCursor_;
    const auto now = std::chrono::steady_clock::now();
    GridPosition step;
    if (direction != GridPosition {} &&
        (direction != boardDirection_ || now >= boardNextStep_)) {
        step = direction;
        boardNextStep_ = now +
            (direction == boardDirection_ ? std::chrono::milliseconds(85)
                                          : std::chrono::milliseconds(300));
    }
    boardDirection_ = direction;
    if (step != GridPosition {} && projectionReady) {
        const Vec3 right = host_.sceneCamera()->right;
        const GridPosition along = std::abs(right.x) >= std::abs(right.y)
            ? GridPosition { right.x < 0.0f ? -1 : 1, 0 }
            : GridPosition { 0, right.y < 0.0f ? -1 : 1 };
        step = { along.x * step.x - along.y * step.y,
                 along.y * step.x + along.x * step.y };
    }
    const GridPosition previous = cursor;
    cursor.x = std::clamp(
        cursor.x + step.x, 0, static_cast<int>(editor.documentWidth()) - 1);
    cursor.y = std::clamp(
        cursor.y + step.y, 0, static_cast<int>(editor.documentHeight()) - 1);
    const GridPosition3 cell { cursor.x,
                               cursor.y,
                               static_cast<int>(editor.activeLayer()) };
    if (boardAreaAnchor_ &&
        (maker.tool() != MakerSession::Tool::SelectArea ||
         boardAreaAnchor_->z != cell.z || isMakerPropertyPanel(panel_))) {
        boardAreaAnchor_.reset();
    }
    if (cursor != previous) {
        boardReveal_ = true;
        if (boardAreaAnchor_) (void)maker.selectArea(*boardAreaAnchor_, cell);
    }
    if (boardReveal_ && projectionReady) {
        const auto projected = host_.projectToScene(
            {
                static_cast<float>(cell.x) + 0.5f,
                static_cast<float>(cell.y) + 0.5f,
                static_cast<float>(std::max(1, cell.z)) + 0.03f,
            },
            scene);
        if (projected) {
            const Vec2 inset =
                scene.size * MakerViewportCamera::keepInViewFraction;
            const Vec2 low = scene.position + inset;
            const Vec2 high = scene.position + scene.size - inset;
            const Vec2 visible { std::clamp(projected->x, low.x, high.x),
                                 std::clamp(projected->y, low.y, high.y) };
            if (visible != *projected)
                viewportCamera_.pan(visible - *projected, scene.size);
        } else {
            viewportCamera_.frameSelection(cell, cell);
        }
        boardReveal_ = false;
    }
    return cell;
}

void MakerController::activateBoardCursor(
    GridPosition3 cell,
    const InputRouter::Frame& input)
{
    auto& maker = *session_;
    const auto& keys = input.makerEditor;
    if (input.makerBoard.contextPressed || panel_ == MakerPanel::TileProperties) {
        inspectBoardCell(cell);
        return;
    }
    if (panel_ == MakerPanel::LevelProperties) return;
    if (keys.pickModifier) {
        if (maker.pickTile(cell) && maker.linkLayerIsolated())
            viewport_.reset();
        return;
    }
    if (keys.moving) {
        (void)maker.moveCell(cell);
        return;
    }
    const auto mode = makerStrokeMode(keys);
    if (mode == MakerSession::StrokeMode::Brush) {
        switch (maker.tool()) {
        case MakerSession::Tool::SelectArea:
            if (boardAreaAnchor_) {
                (void)maker.selectArea(*boardAreaAnchor_, cell);
                boardAreaAnchor_.reset();
            } else if (maker.selectArea(cell, cell)) {
                boardAreaAnchor_ = cell;
            }
            return;
        case MakerSession::Tool::FloodFill:
            (void)maker.floodFill(cell);
            return;
        case MakerSession::Tool::PasteArea:
            (void)maker.pasteSelection(cell);
            return;
        case MakerSession::Tool::Connect:
            (void)maker.connectCell(cell);
            return;
        case MakerSession::Tool::ConnectSelectors:
            (void)maker.clickPuzzleSelectorConnection(cell);
            return;
        case MakerSession::Tool::Paint:
            if (maker.overworld() && !maker.placingTileDecoration() &&
                openSelectorTarget(cell))
                return;
            break;
        case MakerSession::Tool::Erase:
            break;
        }
    }
    (void)maker.beginStroke(cell, mode);
    maker.endStroke();
}

void MakerController::closeOverworldMap()
{
    overworldMapOpen_ = false;
    ui_.cancelPointerInteraction();
}

void MakerController::drawOverworldMap(
    Vec2 viewport,
    float scale,
    const MakerViewInput& input)
{
    auto& maker = *session_;
    const auto action = view_.drawOverworldMap(
        ui_,
        viewport,
        scale,
        {
            .screens = maker.overworldLayout().screens,
            .activeScreen = maker.currentScreenId(),
            .canUndo = maker.canUndo(),
            .canRedo = maker.canRedo(),
            .status = maker.status(),
        },
        input);
    using Command = MakerOverworldMapAction::Command;
    bool changed = false;
    switch (action.command) {
    case Command::None:
        break;
    case Command::Close:
        closeOverworldMap();
        queueSound(UiSound::Back);
        return;
    case Command::Jump:
        changed = maker.currentScreenId() != action.screen &&
            maker.selectOverworldScreen(action.screen);
        break;
    case Command::Move:
        changed = maker.moveOverworldScreen(action.screen, action.slot);
        break;
    case Command::Delete:
        changed = maker.deleteOverworldScreen(action.screen);
        break;
    case Command::BrowseArchive:
        openDraftDialog(MakerDraftDialogMode::ArchivedScreens);
        return;
    case Command::Restore: {
        std::string failure;
        try {
            if (maker.hasLocalArchivedScreen(action.screen)) {
                changed = maker.restoreOverworldScreen(action.screen, action.slot);
            } else {
                const auto root = repositoryPublishRoot();
                if (root.empty())
                    throw std::runtime_error("The repository archive is unavailable.");
                changed = maker.restoreOverworldScreen(
                    campaignLibrary_.loadArchivedOverworldScreen(root, action.screen), action.slot);
            }
            if (!changed) failure = maker.status();
        } catch (const std::exception& error) {
            failure = error.what();
        }
        view_.beginOverworldMap();
        if (!changed) {
            openDraftDialog(
                MakerDraftDialogMode::ArchivedScreens,
                trf(MakerText::ScreenNumber, { { "number", action.screen } }),
                trf(MakerText::CouldNotRestoreScreen,
                    { { "screen", action.screen }, { "reason", failure } }));
            return;
        }
        queueSound(UiSound::Confirm);
        break;
    }
    case Command::Undo:
        changed = maker.undo();
        break;
    case Command::Redo:
        changed = maker.redo();
        break;
    }
    if (changed) resetViewportFraming();
}

void MakerController::setPanel(MakerPanel panel, bool feedback)
{
    if (panel_ == panel) return;
    (void)view_.closeVariationMenu();
    session_->endStroke();
    session_->cancelMove();
    if (panel_ == MakerPanel::TileProperties) session_->clearTileInspection();
    if (isMakerDecorationPanel(panel_)) {
        finishMeshDrag();
        session_->setTool(session_->tool());
    }
    if (panel_ == MakerPanel::GroundPaint) {
        session_->setGroundAssignmentPainting(false);
        session_->setShowGroundAssignmentColors(false);
        paintingGroundMask_ = false;
    }
    panel_ = panel;
    if (panel == MakerPanel::MeshDecorations) session_->enterMeshDecorationTool();
    if (panel == MakerPanel::TileDecorations) session_->enterTileDecorationTool();
    problemFocus_.reset();
    problemsCheckedAt_ = {};
    host_.blurTextInput();
    hover_.reset();
    areaDragAnchor_.reset();
    ui_.cancelPointerInteraction();
    if (feedback) queueSound(UiSound::Navigate);
}

bool MakerController::problemTargetPlayable(std::string_view id)
{
    const std::string key(id);
    const auto now = std::chrono::steady_clock::now();
    const auto cached = problemTargets_.find(key);
    // The Problems panel asks four times a second. Look at the file itself
    // once a second; refreshSavedPuzzles() clears the timestamps, so the
    // panel still follows a save or rename made here at once.
    if (cached != problemTargets_.end() &&
        now - cached->second.checkedAt < std::chrono::seconds(1)) {
        return cached->second.playable;
    }
    std::optional<MakerDraftStore::DraftVersion> version;
    try {
        version = draftStore_.draftVersionById(id);
    } catch (const std::exception&) {
        return false;
    }
    if (!version) {
        problemTargets_.insert_or_assign(
            key, ProblemTarget { std::nullopt, false, now });
        return false;
    }
    if (cached != problemTargets_.end() && cached->second.version == version) {
        cached->second.checkedAt = now;
        return cached->second.playable;
    }

    bool playable = false;
    try {
        (void)Puzzle::loadFromDefinition(draftStore_.loadById(id), key);
        playable = true;
    } catch (const std::exception&) { // NOLINT(bugprone-empty-catch)
        // Incomplete drafts can be saved but cannot be entered through a
        // selector.
    }
    problemTargets_.insert_or_assign(
        key, ProblemTarget { version, playable, now });
    return playable;
}

void MakerController::refreshProblems(bool force)
{
    const auto now = std::chrono::steady_clock::now();
    // Scan loaded boards and saved-puzzle metadata only while the panel is
    // visible.
    if (!force && now - problemsCheckedAt_ < std::chrono::milliseconds(250))
        return;
    // The same board has the same problems, but for the saved puzzles it
    // names; problemTargetPlayable() looks at their files once a second.
    const bool known = problemsCheckedAt_ != std::chrono::steady_clock::time_point {} &&
        problemsSession_ == session_ && problemsRevision_ == session_->boardRevision() &&
        problemsLanguage_ == localization::activeLanguage();
    if (!force && known &&
        (!problemsUseSaves_ || now - problemsCheckedAt_ < std::chrono::seconds(1))) {
        return;
    }
    problemsSession_ = session_;
    problemsRevision_ = session_->boardRevision();
    problemsLanguage_ = localization::activeLanguage();
    problemsUseSaves_ = false;
    problems_ = session_->problems(
        [this](std::string_view name) {
            problemsUseSaves_ = true;
            // The catalog is refreshed when the Maker opens and after every
            // save or rename, and resolves legacy names the way the selector
            // labels and Test Play do. Asking the store instead scanned the
            // drafts directory on every refresh.
            const auto* saved = makerPuzzleFromCatalog(
                savedPuzzles_,
                std::nullopt,
                std::string(name),
                retiredPuzzleNames_);
            return saved && problemTargetPlayable(saved->id);
        },
        [this](std::string_view id) {
            problemsUseSaves_ = true;
            return problemTargetPlayable(id);
        });
    problemsCheckedAt_ = now;
    if (problemFocus_ &&
        std::ranges::find(problems_, *problemFocus_) == problems_.end()) {
        problemFocus_.reset();
    }
}

void MakerController::jumpToProblem(const MakerSession::Problem& problem)
{
    auto& maker = *session_;
    maker.endStroke();
    if (problem.screen && maker.currentScreenId() != *problem.screen &&
        !maker.selectOverworldScreen(*problem.screen)) {
        return;
    }
    maker.cancelMove();
    maker.clearSelection();
    maker.clearTileInspection();
    maker.clearLinkSelection();
    maker.clearPuzzleSelectorSource();
    resetViewportFraming();
    problemFocus_ = problem;
    if (problem.cell && makerScreenContains(maker.editor(), *problem.cell)) {
        const auto cell = *problem.cell;
        (void)maker.selectLayer(static_cast<uint32_t>(cell.z));
        viewportCamera_.frameSelection(
            { std::max(0, cell.x - 1), std::max(0, cell.y - 1), cell.z },
            { std::min(
                  static_cast<int>(maker.editor().documentWidth()) - 1,
                  cell.x + 1),
              std::min(
                  static_cast<int>(maker.editor().documentHeight()) - 1,
                  cell.y + 1),
              cell.z });
    }
    ui_.cancelPointerInteraction();
}

void MakerController::drawPlaytestWorkspace(
    Vec2 viewport,
    float scale,
    const InputRouter::Frame& input,
    float userScale)
{
    const MakerLayout layout = MakerView::playtestLayout(viewport, scale);
    const UiRect scene = MakerView::sceneViewport(layout.board, viewport);
    ui_.setSceneViewport(scene);
    if (!host_.optionsOpen()) {
        auto& playtest = *playtest_;
        auto& board = playtest.activeBoard();
        const auto* selector = currentPlaytestSelector();
        const std::string_view hint =
            selector ? playtestSelectorHint(*selector) : std::string_view {};
        if (input.toggleMakerPlaytestPressed ||
            view_.drawPlaytest(
                ui_,
                layout,
                board.solved,
                playtest.puzzle ? tr(MakerText::ReturnToOverworld)
                                : tr(MakerText::ReturnToMaker),
                hint) == MakerCommand::ReturnToMaker) {
            exitPlaytestBoard();
        } else if (const auto cell = board.session.readingLectern()) {
            host_.drawLectern(
                board.lecternDialog, board.puzzle, *cell, viewport);
        } else if (
            selector &&
            playtestSelectorStatus(*selector) !=
                PuzzleSelectorStatus::Unavailable) {
            drawPlaytestSelectorPrompt(scene, viewport, userScale);
        }
    }
}

bool MakerController::beginWorkspaceFrame(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    frame.layout = MakerView::layout(frame.viewport, frame.scale);
    frame.scene = MakerView::sceneViewport(frame.layout.board, frame.viewport);
    ui_.setSceneViewport(frame.scene);
    // The previous prepared frame has the projection used by the scene the
    // pointer actually sees. After a resize, wait for the new layout to draw.
    frame.projectionReady =
        viewport_ == frame.scene && host_.sceneCamera().has_value();
    viewport_ = frame.scene;

    if (!ui_.mouseDown() || host_.optionsOpen()) finishLevelDrag();
    if (host_.optionsOpen()) {
        finishMeshDrag();
        maker.endStroke();
        maker.cancelMove();
        detachedCamera_.releaseMouse(host_.window());
        hover_.reset();
        areaDragAnchor_.reset();
        panPosition_.reset();
        return false;
    }
    frame.modalOpen = draftDialog_ || colorDialog_ || moodDialog_ ||
        helpOpen_ || makerOptions_ || cameraDialog_ || elevatorPlacement_ || overworldMapOpen_;
    frame.toolbarOverflowOpen = view_.toolbarOverflowOpen();
    frame.variationMenuOpen = view_.variationMenuOpen();
    frame.boardAvailable = !frame.modalOpen && !frame.toolbarOverflowOpen &&
        !frame.variationMenuOpen;
    frame.showingProblems = panel_ == MakerPanel::Problems;
    if (frame.showingProblems && !frame.modalOpen) refreshProblems();
    frame.navigating = updateViewportNavigation(
        frame.input.pointer,
        frame.scene,
        frame.wheelPosition,
        frame.boardAvailable);
    frame.canPick =
        frame.projectionReady && !frame.navigating && frame.boardAvailable;
    if (!frame.canPick) finishMeshDrag();
    if (frame.navigating) hover_.reset();
    frame.inspecting = isMakerPropertyPanel(panel_);
    return true;
}

std::optional<GridPosition3> MakerController::pickBoardCell(
    const WorkspaceFrame& frame,
    Vec2 position)
{
    MakerSession& maker = *session_;
    const auto& keys = frame.input.makerEditor;
    if (!frame.canPick) return std::nullopt;
    if (!frame.inspecting && maker.overworld() &&
        maker.tool() == MakerSession::Tool::Connect && !keys.moving &&
        !keys.pickModifier && !keys.deleting && !keys.replaceLayer) {
        if (const auto portal = host_.pickPortalCell(position, frame.scene)) {
            return portal;
        }
    }
    if (const auto cell = host_.pickCell(position, frame.scene)) {
        return cell;
    }
    if (!frame.inspecting && maker.overworld() && maker.showFullOverworld()) {
        return host_.pickCellOnPlane(
            position,
            frame.scene,
            static_cast<int>(maker.editor().activeLayer()));
    }
    return std::nullopt;
}

void MakerController::resolveBoardCells(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const auto& keys = frame.input.makerEditor;
    frame.cursorCell =
        frame.boardAvailable && !frame.navigating && !textFocused()
        ? updateBoardCursor(
              frame.input.makerBoard.direction,
              frame.scene,
              frame.projectionReady)
        : std::nullopt;
    frame.pointerCell = frame.boardAvailable
        ? pickBoardCell(frame, ui_.mousePosition())
        : std::nullopt;
    frame.hovered =
        frame.cursorCell && !keys.primaryPressed && !keys.secondaryPressed
        ? frame.cursorCell
        : frame.pointerCell;
    hoveredMesh_ = isMakerDecorationPanel(panel_) && frame.canPick &&
            (!frame.cursorCell || keys.primaryPressed) && ui_.hovered(frame.scene)
        ? pickEditableMesh(ui_.mousePosition(), frame.scene) : std::nullopt;
    if (panel_ == MakerPanel::GroundPaint && paintingGroundMask_ && frame.canPick) {
        if (frame.cursorCell && !keys.primaryPressed) {
            if (auto cell = maker.groundPaintCell(*frame.cursorCell))
                frame.groundPoint = Vec3 {cell->x + 0.5f, cell->y + 0.5f, cell->z + 1.0f};
        } else {
            frame.groundPoint = host_.pickGroundPoint(ui_.mousePosition(), frame.scene);
        }
    }
    if (frame.showingProblems && frame.canPick && !frame.modalOpen &&
        problemFocus_ && problemFocus_->cell &&
        (!problemFocus_->screen ||
         problemFocus_->screen == maker.currentScreenId())) {
        const auto cell = *problemFocus_->cell;
        Vec3 anchor { static_cast<float>(cell.x) + 0.5f,
                      static_cast<float>(cell.y) + 0.5f,
                      static_cast<float>(cell.z) + 0.12f };
        using ProblemKind = MakerSession::ProblemKind;
        std::optional<LinkKind> linkKind;
        switch (problemFocus_->kind) {
        case ProblemKind::UnpairedPortal:
            linkKind = LinkKind::Portal;
            break;
        case ProblemKind::UnwiredDevice:
            linkKind = LinkKind::Device;
            break;
        case ProblemKind::UnusedSignalSource:
            linkKind = LinkKind::Source;
            break;
        case ProblemKind::MissingPlayerStart:
        case ProblemKind::BrokenPuzzleSelector:
            break;
        }
        if (linkKind)
            anchor = makerLinkAnchor(
                maker,
                { cell, *linkKind },
                assetManifest_,
                presentationSettings_);
        frame.problemMarker = host_.projectToScene(anchor, frame.scene);
    }
    if (panel_ == MakerPanel::TileProperties) frame.properties = maker.tileProperties(&ui_.frameArena());
}

std::optional<GridPosition3> MakerController::pickAreaCell(
    const WorkspaceFrame& frame,
    Vec2 position)
{
    const MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    if (!frame.canPick) return std::nullopt;
    const int layer = static_cast<int>(editor.activeLayer());
    auto cell = host_.pickCell(position, frame.scene);
    if (!cell) {
        cell = host_.pickCellOnPlane(
            position, frame.scene, std::max(0, layer - 1));
    }
    if (cell) cell->z = layer;
    return cell;
}

std::optional<MakerAreaViewState::Outline> MakerController::projectOutline(
    const WorkspaceFrame& frame,
    MakerSession::Region region,
    Vec4 color,
    float lift)
{
    if (!frame.canPick) return std::nullopt;
    const auto& [first, last] = region;
    const float left = static_cast<float>(first.x);
    const float top = static_cast<float>(first.y);
    const float right = static_cast<float>(last.x) + 1.0f;
    const float bottom = static_cast<float>(last.y) + 1.0f;
    const float z = static_cast<float>(std::max(first.z, 1)) + lift;
    const auto project = [&](float x, float y) {
        return host_.projectToScene({ x, y, z }, frame.scene);
    };
    const auto a = project(left, top);
    const auto b = project(right, top);
    const auto c = project(right, bottom);
    const auto d = project(left, bottom);
    if (a && b && c && d)
        return MakerAreaViewState::Outline { { *a, *b, *c, *d }, color };
    return std::nullopt;
}

void MakerController::resolveAreaState(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    frame.areaSelection = maker.selection();
    frame.area = MakerAreaViewState {
        .mode = frame.inspecting ? std::nullopt : makerAreaMode(maker.tool()),
        .hasSelection = !frame.inspecting && frame.areaSelection.has_value(),
        .hasClipboard = maker.hasClipboard(),
    };
    frame.areaHovered = frame.boardAvailable && frame.area.mode
        ? (frame.cursorCell ? frame.cursorCell
                            : pickAreaCell(frame, ui_.mousePosition()))
        : std::nullopt;
    frame.validPaste = frame.area.mode == AreaMode::Paste && frame.areaHovered
        ? maker.pastePreview(*frame.areaHovered)
        : std::nullopt;
    auto outlinedRegion = frame.areaSelection;
    Vec4 outlineColor { 1.0f, 0.78f, 0.35f, 1.0f };
    if (frame.area.mode == AreaMode::Paste) {
        outlinedRegion = frame.validPaste;
        outlineColor = { 0.42f, 0.76f, 1.0f, 1.0f };
        if (!frame.validPaste && frame.areaHovered && frame.area.hasClipboard) {
            const auto size = maker.clipboardSize();
            if (frame.areaHovered->x <=
                    std::numeric_limits<int>::max() - size.x &&
                frame.areaHovered->y <=
                    std::numeric_limits<int>::max() - size.y) {
                outlinedRegion =
                    MakerSession::Region { *frame.areaHovered,
                                           { frame.areaHovered->x + size.x - 1,
                                             frame.areaHovered->y + size.y - 1,
                                             frame.areaHovered->z } };
                outlineColor = { 1.0f, 0.36f, 0.28f, 1.0f };
            }
        }
    } else if (frame.area.mode == AreaMode::FloodFill) {
        outlinedRegion.reset();
        if (frame.areaHovered &&
            makerScreenContains(editor, *frame.areaHovered)) {
            outlinedRegion =
                MakerSession::Region { *frame.areaHovered, *frame.areaHovered };
            outlineColor = { 0.54f, 0.86f, 0.77f, 1.0f };
        }
    }
    if (outlinedRegion && frame.boardAvailable && !frame.inspecting)
        frame.area.outline =
            projectOutline(frame, *outlinedRegion, outlineColor, 0.0f);
    frame.cursorOutline = frame.cursorCell
        ? projectOutline(
              frame,
              { *frame.cursorCell, *frame.cursorCell },
              { 0.54f, 0.86f, 0.77f, 1.0f },
              0.03f)
        : std::nullopt;
}

std::optional<GridPosition3> MakerController::resolveHover(
    const WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const auto& keys = frame.input.makerEditor;
    if (isMakerDecorationPanel(panel_)) {
        if (frame.hovered && maker.placingMeshDecoration())
            return maker.previewCell(*frame.hovered, MakerSession::StrokeMode::Brush);
        return std::nullopt;
    }
    if (!frame.hovered || keys.pickModifier || frame.inspecting)
        return std::nullopt;
    if (frame.moving) return maker.moveTarget(*frame.hovered);
    if (makerAreaMode(maker.tool())) return std::nullopt;
    return maker.previewCell(
        *frame.hovered,
        maker.strokeActive() ? maker.strokeMode() : frame.strokeMode);
}

void MakerController::resolveHoverState(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    const auto& keys = frame.input.makerEditor;
    if (frame.modalOpen) areaDragAnchor_.reset();
    frame.moving = !frame.inspecting && keys.moving && !keys.pickModifier;
    if (!frame.moving) maker.cancelMove();
    frame.strokeMode = makerStrokeMode(keys);
    hover_ = resolveHover(frame);
    frame.boardTile =
        frame.hovered ? makerTileAt(editor, *frame.hovered) : TileType::Air;
    if (frame.hovered && maker.overworld() &&
        !makerScreenContains(editor, *frame.hovered)) {
        if (const auto location = makerOverworldCellAt(maker, *frame.hovered)) {
            const auto& definition = location->definition;
            const auto cell = location->local;
            if (cell.z >= 0 &&
                std::cmp_less(cell.z, definition.layers.size())) {
                frame.boardTile =
                    charToTileType(definition.layers[cell.z][cell.y][cell.x])
                        .value_or(TileType::Air);
            }
        }
    }
    frame.painting =
        !frame.inspecting && maker.tool() == MakerSession::Tool::Paint;
    frame.connecting =
        !frame.inspecting && maker.tool() == MakerSession::Tool::Connect;
    frame.ordering = !frame.inspecting &&
        maker.tool() == MakerSession::Tool::ConnectSelectors;
    frame.selectedLink =
        frame.connecting ? maker.selectedLinkEndpoint() : std::nullopt;
    if (frame.properties && !frame.properties->selector) {
        for (const auto kind : makerLinkKinds) {
            const LinkEndpoint endpoint { frame.properties->cell, kind };
            if (editor.hasLinkEndpoint(endpoint) &&
                makerLinkTile(editor, endpoint) == frame.properties->tile) {
                frame.selectedLink = endpoint;
                break;
            }
        }
    }
}

void MakerController::buildLinkOverlay(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    if (frame.connecting || frame.selectedLink) {
        frame.wiring.inspector.detail =
            tr(MakerText::SelectADeviceSignalSourcePortal);
        if (frame.selectedLink) {
            if (maker.overworld() &&
                frame.selectedLink->kind == LinkKind::Portal) {
                populateMakerOverworldPortalInspector(
                    frame.wiring, maker, *frame.selectedLink);
            } else {
                populateMakerLinkInspector(
                    frame.wiring, editor, *frame.selectedLink);
            }
        }
        const auto project = [&](LinkEndpoint endpoint) -> std::optional<Vec2> {
            if (!frame.canPick ||
                (((frame.connecting && maker.linkLayerIsolated()) || editor.layerLocked()) &&
                 std::cmp_not_equal(endpoint.cell.z, editor.activeLayer())))
                return std::nullopt;
            if (maker.overworld() && !makerCellVisible(maker, endpoint.cell))
                return std::nullopt;
            return host_.projectToScene(
                makerLinkAnchor(
                    maker, endpoint, assetManifest_, presentationSettings_),
                frame.scene);
        };
        const auto highlight = [](LinkKind kind) -> Vec4 {
            if (kind == LinkKind::Portal) return { 0.68f, 0.79f, 1.0f, 1.0f };
            if (kind == LinkKind::Object) return { 1.0f, 0.76f, 0.45f, 1.0f };
            if (kind == LinkKind::GateColor) return { 1.0f, 0.12f, 0.10f, 1.0f };
            return { 0.54f, 0.86f, 0.77f, 1.0f };
        };
        if (frame.selectedLink) {
            const auto from = project(*frame.selectedLink);
            auto color = highlight(frame.selectedLink->kind);
            if (frame.wiring.inspector.groupColor) {
                const auto linear = ui::color::displayLinear(
                    *frame.wiring.inspector.groupColor);
                color = { linear.x, linear.y, linear.z, 1.0f };
            }
            if (from) frame.wiring.markers.push_back({ *from, color, true });
            if (frame.inspecting && frame.wiring.inspector.activeGroup)
                frame.wiring.members.push_back(frame.wiring.connectionLabel);
            for (const auto peer : frame.wiring.peers) {
                const auto cell = peer.cell;
                frame.wiring.members.push_back(joinText(ui_.frameArena(),
                    { makerTileGuide::name(makerLinkTile(maker, peer)), "  ",
                      makerConnectionLocation(ui_.frameArena(), maker, cell) }));
                const auto to = project(peer);
                if (!to) continue;
                frame.wiring.markers.push_back({ *to, color, false });
                if (!from) continue;
                const bool incoming = frame.selectedLink->kind == LinkKind::Device;
                frame.wiring.lines.push_back(
                    { incoming ? *to : *from,
                      incoming ? *from : *to,
                      color,
                      frame.wiring.lines.empty()
                          ? std::string_view(frame.wiring.connectionLabel)
                          : std::string_view {},
                      incoming || frame.selectedLink->kind == LinkKind::Source });
            }
        }
        if (const auto endpoint = frame.hovered
                ? maker.linkTargetAt(*frame.hovered)
                : std::nullopt;
            frame.connecting && endpoint && endpoint != frame.selectedLink &&
            std::ranges::find(frame.wiring.peers, *endpoint) ==
                frame.wiring.peers.end()) {
            if (const auto marker = project(*endpoint))
                frame.wiring.markers.push_back(
                    { *marker, highlight(endpoint->kind), false });
            if (const auto target = makerLinkTile(maker, *endpoint);
                target != frame.boardTile &&
                makerScreenContains(editor, endpoint->cell)) {
                frame.coveredLinkHint =
                    trf(ui_.frameArena(), MakerText::ConnectToUnderTile,
                        { { "tile", makerTileGuide::name(target) } });
            }
        }
        frame.wiring.inspector.title = frame.wiring.title;
        frame.wiring.inspector.members = frame.wiring.members;
        frame.wiring.inspector.groups = frame.wiring.groupNames;
        frame.wiring.inspector.groupColors = frame.wiring.groupColors;
    }
}

void MakerController::buildSelectorOverlay(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    frame.hoveredSelector = frame.hovered && maker.overworld()
        ? maker.puzzleSelectorAt(*frame.hovered)
        : nullptr;
    const bool inspectingSelector = frame.properties && frame.properties->selector;
    if (frame.ordering || inspectingSelector) {
        const auto source = inspectingSelector
            ? std::optional { frame.properties->cell }
            : maker.selectedPuzzleSelectorSource();
        frame.wiring.inspector.kind = MakerLinkInspector::Kind::Selector;
        frame.wiring.inspector.canClear = source.has_value();
        frame.wiring.inspector.detail = source
            ? tr(MakerText::ClickThePuzzleThisPrerequisiteUnlocks)
            : tr(MakerText::ClickAPuzzleSelectorToChoose);
        if (source) {
            if (const auto* selector = maker.puzzleSelectorAt(*source)) {
                frame.wiring.title = selectorLabel(selector);
            } else {
                frame.wiring.title = tr(MakerText::PrerequisiteSelected);
            }
        }
        const auto projectSelector =
            [&](GridPosition3 cell) -> std::optional<Vec2> {
            if (!frame.canPick || !maker.puzzleSelectorAt(cell) ||
                (editor.layerLocked() &&
                 std::cmp_not_equal(cell.z, editor.activeLayer())))
                return std::nullopt;
            return host_.projectToScene(
                { static_cast<float>(cell.x) + 0.5f,
                  static_cast<float>(cell.y) + 0.5f,
                  static_cast<float>(cell.z) + 0.12f },
                frame.scene);
        };
        constexpr Vec4 connected { 0.54f, 0.86f, 0.77f, 1.0f };
        constexpr Vec4 selected { 1.0f, 0.77f, 0.43f, 1.0f };
        ArenaVector<MakerSession::SelectorConnection> connections(ui_.frameArena());
        maker.appendPuzzleSelectorConnections(!inspectingSelector, connections);
        for (const auto& connection : connections) {
            const bool highlight =
                connection.source == source || connection.destination == source;
            if (inspectingSelector && !highlight) continue;
            const auto from = projectSelector(connection.source);
            const auto to = projectSelector(connection.destination);
            const Vec4 color = highlight ? selected : connected;
            if (from && to)
                frame.wiring.lines.push_back(
                    { *from,
                      *to,
                      color,
                      highlight ? tr(MakerText::Unlocks) : "",
                      true });
            if (!highlight) continue;
            const bool unlocks = source == connection.source;
            if (const auto marker = unlocks ? to : from)
                frame.wiring.markers.push_back({ *marker, color, false });
            const auto peer = unlocks ? connection.destination : connection.source;
            auto label = trf(ui_.frameArena(), unlocks ? MakerText::UnlocksName : MakerText::RequiresName,
                { { "name", selectorLabel(maker.puzzleSelectorAt(peer, false)) } });
            if (inspectingSelector) {
                label = joinText(ui_.frameArena(),
                    { label, "  ", makerConnectionLocation(ui_.frameArena(), maker, peer) });
            }
            frame.wiring.members.push_back(label);
        }
        if (source) {
            if (const auto from = projectSelector(*source))
                frame.wiring.markers.push_back({ *from, selected, true });
        }
        if (frame.ordering && frame.hoveredSelector && frame.hovered != source) {
            if (const auto to = projectSelector(*frame.hovered))
                frame.wiring.markers.push_back({ *to, connected, false });
            frame.coveredLinkHint = selectorLabel(frame.hoveredSelector);
        }
        frame.wiring.inspector.title = frame.wiring.title;
        frame.wiring.inspector.members = frame.wiring.members;
    }
}

void MakerController::buildInspectionMarkers(WorkspaceFrame& frame)
{
    const MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    if (panel_ == MakerPanel::TileProperties && frame.canPick && !frame.modalOpen) {
        const auto mark = [&](GridPosition3 cell,
                              TileType tile,
                              bool selected) {
            const auto visual =
                tileVisual(tile, cell, assetManifest_, presentationSettings_);
            const auto position = host_.projectToScene(
                {
                    visual.position.x + visual.size.x * 0.5f,
                    visual.position.y + visual.size.y * 0.5f,
                    visual.baseElevation + visual.height * 0.65f,
                },
                frame.scene);
            if (position)
                frame.wiring.markers.push_back(
                    { *position, { 1.0f, 0.78f, 0.35f, 1.0f }, selected });
        };
        if (frame.properties && !frame.selectedLink && !frame.properties->selector &&
            (!editor.layerLocked() ||
             std::cmp_equal(frame.properties->cell.z, editor.activeLayer()))) {
            mark(frame.properties->cell, frame.properties->tile, true);
        }
        if (frame.hovered && makerScreenContains(editor, *frame.hovered) &&
            frame.boardTile != TileType::Air &&
            (!frame.properties || *frame.hovered != frame.properties->cell)) {
            mark(*frame.hovered, frame.boardTile, false);
        }
    }
}

void MakerController::resolvePlacementHint(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    const auto& keys = frame.input.makerEditor;
    frame.brush = editor.selectedTile();
    if (panel_ == MakerPanel::GroundPaint || isMakerDecorationPanel(panel_)) return;
    const auto hoverStrokeMode =
        maker.strokeActive() ? maker.strokeMode() : frame.strokeMode;
    frame.showPlacementHint =
        (frame.painting ||
         hoverStrokeMode == MakerSession::StrokeMode::Replace) &&
        !frame.moving && !makerStrokeErases(maker, hoverStrokeMode) && hover_ &&
        !view_.tileSearchFocused();
    frame.newOverworldScreen = frame.showPlacementHint && maker.overworld() &&
        !makerScreenContains(editor, *hover_) &&
        !makerOverworldCellAt(maker, *hover_);
    frame.placementError = frame.showPlacementHint &&
            !maker.placingSelector() && !maker.placingTileDecoration() &&
            makerScreenContains(editor, *hover_)
        ? editor.tilePlacementError(*hover_, frame.brush)
        : std::string_view {};
    if (frame.showPlacementHint && maker.placingTileDecoration() &&
        maker.decorationPlacementPreviewsView(*hover_).empty()) {
        frame.placementError =
            editor.tileDecorationBrush().style == TileDecorations::Style::Fence
            ? tr(MakerText::ChooseAnExposedStoneOrCliff)
            : tr(MakerText::PlaceTileDecorationsOnABoard);
    }
    if (frame.hoveredSelector && frame.painting && !frame.moving &&
        !maker.placingTileDecoration() && !keys.pickModifier &&
        !maker.strokeActive() &&
        hoverStrokeMode == MakerSession::StrokeMode::Brush) {
        frame.selectorHint = joinText(ui_.frameArena(),
            { selectorLabel(frame.hoveredSelector), "  \xc2\xb7  Click to attach a puzzle" });
    }
}

std::string_view MakerController::placementHint(
    const WorkspaceFrame& frame) const
{
    const MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    if (frame.area.mode == AreaMode::Paste && frame.areaHovered &&
        !frame.validPaste) {
        return maker.overworld()
            ? tr(MakerText::TheCopiedAreaMustFitOn)
            : tr(MakerText::TheCopiedAreaMustFitOnTheBoard);
    }
    if (!frame.selectorHint.empty()) return frame.selectorHint;
    if (!frame.showPlacementHint) return frame.coveredLinkHint;
    if (!frame.placementError.empty()) return frame.placementError;
    if (maker.placingTileDecoration()) {
        return editor.tileDecorationBrush().style ==
                TileDecorations::Style::Fence
            ? tr(MakerText::DragToAddFenceSectionsRotate)
            : tr(MakerText::DragToAddTileDecorationsErase);
    }
    if (frame.newOverworldScreen)
        return tr(MakerText::PaintHereToCreateAnOverworld);
    if (maker.placingSelector())
        return makerTileGuide::puzzleSelector().placementHint;
    return makerTileGuide::forTile(frame.brush, maker.overworld())
        .placementHint;
}

namespace {

// Water fills the open cells of its layer, and older boards author it a tile
// at a time.
bool boardHasWater(const PuzzleEditor& editor)
{
    if (editor.waterLayer()) return true;
    return std::ranges::any_of(editor.documentLayers(), [](const auto& layer) {
        return std::ranges::any_of(layer, [](const std::string& row) {
            return std::ranges::any_of(row, [](char token) {
                return tileTypeIsWater(charToTileType(token).value_or(TileType::Air));
            });
        });
    });
}

} // namespace

void MakerController::buildPropertyPanel(WorkspaceFrame& frame)
{
    if (frame.properties) {
        std::size_t directionCount = 0;
        for (std::size_t direction = 0;
             direction < frame.minecartDirections.size();
             ++direction) {
            if ((frame.properties->minecartDirectionsMask &
                 (1U << direction)) != 0) {
                frame.minecartDirections[directionCount++] =
                    static_cast<uint8_t>(direction);
            }
        }
        if (const auto& route = frame.properties->minecartRoute) {
            frame.minecartRoute = trf(ui_.frameArena(),
                MakerText::MinecartRouteSummary,
                { { "kind",
                    tr(route->loop ? MakerText::Loop : MakerText::OutAndBack) },
                  { "cells",
                    trn(ui_.frameArena(), MakerText::RouteCells,
                        static_cast<long long>(route->cells)) },
                  { "stops",
                    trn(ui_.frameArena(), MakerText::RouteStops,
                        static_cast<long long>(route->stops)) } });
        }
        const auto& stops = frame.properties->elevatorStops;
        const auto other = std::ranges::find_if(stops, [&](int layer) {
            return layer != frame.properties->cell.z;
        });
        const auto cell = frame.properties->cell;
        const auto* lectern = frame.properties->lectern ? session_->lecternAt(cell) : nullptr;
        frame.tilePanel = {
            .cell = cell,
            .tile = frame.properties->tile,
            .gateStartOpen = frame.properties->gateStartOpen,
            .lockPlateStartEnabled = frame.properties->lockPlateStartEnabled,
            .minecartDirection = frame.properties->minecartDirection,
            .minecartDirections =
                std::span(frame.minecartDirections).first(directionCount),
            .minecartRoute = frame.minecartRoute,
            .elevatorOtherLayer = other == stops.end() ? std::nullopt : std::optional { *other },
            .selector = frame.properties->selector,
            .lectern = frame.properties->lectern,
            .variants = frame.properties->variants,
            .stack = frame.properties->stack,
            .focus = frame.properties->focus,
            .rotationQuarterTurns = frame.properties->rotationQuarterTurns,
            .selectorTarget = frame.properties->selector
                ? selectorLabel(session_->puzzleSelectorAt(cell)) : std::string_view {},
            .lecternText = lectern ? std::string_view(lectern->text) : std::string_view {},
            .canEditConnections = frame.properties->selector || frame.selectedLink.has_value(),
            .connections = frame.wiring.members,
        };
    }
    if (panel_ != MakerPanel::LevelProperties) return;
    frame.levelPanel.levelType = session_->editor().levelType();
    frame.levelPanel.islandBiome = session_->editor().islandBiome();
    const auto lighting = levelDrag_ && levelDrag_->lighting
        ? levelDrag_->lighting : session_->editor().lighting();
    frame.levelPanel.hasBoardLighting = lighting.has_value();
    frame.levelPanel.savedMoods = moodLibrary_.entries();
    if (lighting && lighting->customMood)
        frame.levelPanel.linkedMood =
            moodLibrary_.find(lighting->customMood->name);
    frame.levelPanel.lighting = lighting.value_or(BoardLighting {
        .sunAzimuthDegrees = presentationSettings_.lighting.sunAzimuthDegrees,
        .sunTiltDegrees = presentationSettings_.lighting.sunTiltDegrees,
    });
    if (!boardHasWater(session_->editor())) return;
    const auto water = levelDrag_ && levelDrag_->water
        ? levelDrag_->water : session_->editor().waterLook();
    frame.levelPanel.hasBoardWater = water.has_value();
    frame.levelPanel.water = water.value_or(
        BoardWater::fromLook(presentationSettings_.water.surfaceColor,
            presentationSettings_.water.depthFade));
}

void MakerController::finishLevelDrag()
{
    if (!levelDrag_) return;
    const LevelDrag drag = *std::exchange(levelDrag_, std::nullopt);
    // An undo or another draft under the held slider leaves nothing to set.
    if (drag.session != session_ || drag.revision != session_->editRevision()) return;
    if (drag.lighting) (void)session_->setLighting(drag.lighting);
    if (drag.water) (void)session_->setWaterLook(drag.water);
}

void MakerController::resolveFrameRegion(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    frame.frameRegion = frame.areaSelection;
    const auto frameCell = [&]() -> std::optional<GridPosition3> {
        if (frame.properties) return frame.properties->cell;
        if (frame.selectedLink) return frame.selectedLink->cell;
        if (frame.ordering && maker.selectedPuzzleSelectorSource())
            return maker.selectedPuzzleSelectorSource();
        return frame.areaSelection ? std::nullopt : frame.cursorCell;
    }();
    if (frameCell && makerCellVisible(maker, *frameCell)) {
        frame.frameRegion = MakerSession::Region { *frameCell, *frameCell };
    }
}

void MakerController::drawWorkspaceView(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    frame.viewInput = MakerViewInput {
        .wheelY = frame.input.pointer.wheel.y,
        .wheelPosition = frame.wheelPosition,
        .navigation = frame.input.maker,
        .extendTextSelection = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0,
        .interactive = !frame.modalOpen && !frame.navigating,
        .tileThumbnail =
            [this](TileType tile) { return host_.tileThumbnail(tile); },
        .rockThumbnail =
            [this](GroundBodySet rock) { return host_.rockThumbnail(rock); },
    };
    if (frame.variationMenuOpen) {
        frame.viewInput.navigation.previous |=
            navigationKeys_.up.pressed || navigationKeys_.left.pressed;
        frame.viewInput.navigation.next |=
            navigationKeys_.down.pressed || navigationKeys_.right.pressed;
        frame.viewInput.navigation.activate |= navigationKeys_.activatePressed;
    }
    frame.action = view_.draw(ui_, frame.layout, {
        .brush = frame.brush,
        .quarterTurns = editor.selectedTileQuarterTurns(),
        .layer = editor.activeLayer(),
        .layerCount = editor.documentDepth(),
        .erasing = !frame.inspecting && maker.tool() == MakerSession::Tool::Erase,
        .canUndo = maker.canUndo(),
        .canRedo = maker.canRedo(),
        .hovered = frame.area.mode ? frame.areaHovered : frame.connecting || frame.ordering || frame.inspecting ? frame.hovered : hover_,
        .status = maker.status().empty() && host_.boardAssetsLoading()
            ? tr(MakerText::LoadingBoardAssets) : maker.status(),
        .draftName = maker.draftName(),
        .campaignName = campaign_ ? std::string_view(campaign_->name) : std::string_view{},
        .unsavedChanges = maker.hasUnsavedChanges(),
        .placementHint = placementHint(frame),
        .placementBlocked = !frame.placementError.empty() || (frame.area.mode == AreaMode::Paste && frame.areaHovered && !frame.validPaste),
        .boardTile = frame.boardTile == TileType::Air ? std::nullopt : std::optional { frame.boardTile },
        .linkInspector = frame.connecting || frame.ordering ? std::optional { frame.wiring.inspector } : std::nullopt,
        .linkLines = frame.wiring.lines,
        .linkMarkers = frame.wiring.markers,
        .linkViewport = frame.scene,
        .linkLayerIsolated = maker.linkLayerIsolated(),
        .layerLocked = editor.layerLocked(),
        .overworld = maker.overworld(),
        .showFullOverworld = maker.showFullOverworld(),
        .showScreenBoundaries = maker.overworld() && showScreenBoundaries_,
        .showDebugView = showDebugView_,
        .overworldScreen = maker.overworld() ? GridPosition { maker.currentScreenSlot().x, maker.currentScreenSlot().y }
                                            : GridPosition {},
        .placingSelector = maker.placingSelector(),
        .hasMultipleOverworldScreens = maker.overworld() && maker.overworldLayout().screens.size() > 1,
        .area = frame.area,
        .panel = panel_,
        .layerPanel = {
            .waterLayer = editor.waterLayer(),
            .canAdd = panel_ == MakerPanel::Layers && maker.canAddLayer(),
            .canDelete = panel_ == MakerPanel::Layers && maker.canDeleteLayer(),
            .canSetWater = panel_ == MakerPanel::Layers,
        },
        .tilePanel = frame.tilePanel,
        .levelPanel = frame.levelPanel,
        .topDown = viewportCamera_.topDown(),
        .canFrameSelection = frame.frameRegion.has_value(),
        .showViewportControls = !cameraDialog_ && !moodDialog_ &&
            !(draftDialog_ && showsMakerResizePreview(draftDialog_->mode)),
        .problems = frame.showingProblems ? std::span<const MakerSession::Problem>(problems_) :
            std::span<const MakerSession::Problem> {},
        .problemMarker = frame.problemMarker,
        .boardCursorFocused = boardCursor_.has_value(),
        .boardCursorOutline = frame.cursorOutline,
        .boardCursorHint = frame.cursorCell ? boardCursorHint() : std::string_view {},
        .tileDecoration = maker.placingTileDecoration()
            ? std::optional { editor.tileDecorationBrush() } : std::nullopt,
        .randomTileVariation = maker.randomTileVariation(),
        .groundRock = editor.selectedGroundRock(),
        .groundPaint = {
            .maps = editor.groundSplats(),
            .selected = editor.selectedGroundSplat()
                ? static_cast<std::size_t>(editor.selectedGroundSplat() - editor.groundSplats().data()) : 0,
            .assigning = editor.groundAssignmentPainting(),
            .showColors = editor.showGroundAssignmentColors(),
            .paintingMask = paintingGroundMask_,
            .brush = groundBrush_,
        },
        .meshDecorations = {
            .decorations = editor.decorations(),
            .selected = editor.selectedDecorationIndex(),
            .model = editor.selectedDecorationModel(),
            .placing = maker.placingMeshDecoration(),
            .lockScale = meshScaleLocked_,
            .gizmo = meshGizmo_.mode(),
        },
    }, frame.viewInput);
}

bool MakerController::drawModal(WorkspaceFrame& frame)
{
    if (makerOptions_) return true; // Handled around the workspace layout in drawWorkspace.
    MakerSession& maker = *session_;
    if (overworldMapOpen_ && !draftDialog_) {
        MakerViewInput mapInput = frame.viewInput;
        mapInput.interactive = true;
        mapInput.navigation.previous |= navigationKeys_.up.pressed || navigationKeys_.left.pressed;
        mapInput.navigation.next |= navigationKeys_.down.pressed || navigationKeys_.right.pressed;
        mapInput.navigation.activate |= navigationKeys_.activatePressed;
        drawOverworldMap(frame.viewport, frame.scale, mapInput);
        return true;
    }
    if (helpOpen_) {
        MakerViewInput helpInput = frame.viewInput;
        helpInput.navigation.previous |= navigationKeys_.up.pressed;
        helpInput.navigation.next |= navigationKeys_.down.pressed;
        helpInput.navigation.activate |= navigationKeys_.activatePressed;
        if (view_.drawHelp(
                ui_,
                frame.viewport,
                frame.scale,
                input_.bindings(),
                helpInput) ||
            input_.actionPressed(InputAction::MenuBack)) {
            helpOpen_ = false;
            ui_.cancelPointerInteraction();
            queueSound(UiSound::Back);
        }
        return true;
    }
    if (colorDialog_) {
        drawColorDialog(frame.viewport, frame.scale, frame.viewInput);
        return true;
    }
    if (moodDialog_) {
        const bool focused = moodDialog_->nameFocused();
        const auto action = moodDialog_->draw(
            ui_,
            frame.layout.palette,
            frame.viewport,
            frame.scale,
            frame.viewInput.navigation,
            frame.viewInput.extendTextSelection,
            moodLibrary_.entries());
        if (action == MakerMoodDialog::Action::None) {
            if (focused != moodDialog_->nameFocused()) host_.refreshTextInput();
            return true;
        }
        if (action == MakerMoodDialog::Action::Save) {
            auto named = moodDialog_->namedMood();
            if (!NamedLightingMood::validName(named.name)) {
                const bool reserved = std::ranges::any_of(
                    lightingMoods, [&](LightingMood preset) {
                        return sameLightingMoodName(
                            named.name, lightingMoodName(preset));
                    });
                moodDialog_->setError(
                    reserved
                        ? tr(MakerText::PresetNamesAreReservedChooseAnother)
                        : tr(MakerText::AvoidControlCharactersAndSpacesAt));
                queueSound(UiSound::Error);
                return true;
            }
            if (!moodLibrary_.save(named)) {
                moodDialog_->setError(moodLibrary_.status());
                queueSound(UiSound::Error);
                return true;
            }
            const auto& current = maker.editor().lighting();
            if (!current || !current->customMood ||
                !sameLightingMoodName(current->customMood->name, named.name)) {
                auto lighting = moodDialog_->preview();
                lighting.customMood = std::move(named);
                (void)maker.setLighting(std::move(lighting));
            }
        }
        host_.blurTextInput();
        ui_.cancelPointerInteraction();
        moodDialog_.reset();
        queueSound(
            action == MakerMoodDialog::Action::Save ? UiSound::Confirm
                                                    : UiSound::Back);
        return true;
    }
    if (cameraDialog_) {
        drawCameraDialog(
            frame.layout,
            frame.viewInput,
            frame.canPick && host_.sceneCamera()->valid);
        return true;
    }
    if (auto& dialog = draftDialog_) {
        MakerViewInput dialogInput = frame.viewInput;
        dialogInput.interactive = true;
        dialogInput.primaryReleaseClicks =
            frame.input.pointer.primaryReleaseClicks;
        const bool resizePreview = showsMakerResizePreview(dialog->mode);
        const auto keyboardNavigation = std::exchange(dialog->keyboardNavigation, {});
        dialogInput.navigation.previous |= keyboardNavigation.previous;
        dialogInput.navigation.next |= keyboardNavigation.next;
        dialogInput.navigation.activate |= keyboardNavigation.activate;
        if (isMakerDraftPicker(dialog->mode)) {
            if (dialog->mode == MakerDraftDialogMode::Load || dialog->mode == MakerDraftDialogMode::ArchivedPuzzles ||
                dialog->mode == MakerDraftDialogMode::SelectorTarget) {
                if (input_.activeDevice() == ActiveInputDevice::Gamepad) {
                    dialogInput.pickerRowActionStep =
                        static_cast<int>(
                            input_.actionPressed(InputAction::MoveRight)) -
                        static_cast<int>(
                            input_.actionPressed(InputAction::MoveLeft));
                    dialogInput.navigation.previous =
                        input_.actionPressed(InputAction::MoveUp);
                    dialogInput.navigation.next =
                        input_.actionPressed(InputAction::MoveDown);
                } else if (!view_.draftNameFocused()) {
                    dialogInput.pickerRowActionStep =
                        static_cast<int>(navigationKeys_.right.pressed) -
                        static_cast<int>(navigationKeys_.left.pressed);
                }
            }
            dialogInput.navigation.previous |= navigationKeys_.up.pressed;
            dialogInput.navigation.next |= navigationKeys_.down.pressed;
            dialogInput.navigation.activate |= navigationKeys_.activatePressed;
        }
        if (dialog->mode == MakerDraftDialogMode::NewCampaign && !view_.draftNameFocused()) {
            dialogInput.navigation.previous |= navigationKeys_.up.pressed || navigationKeys_.left.pressed;
            dialogInput.navigation.next |= navigationKeys_.down.pressed || navigationKeys_.right.pressed;
            dialogInput.navigation.activate |= navigationKeys_.activatePressed;
        }
        const bool confirmingCampaignAction =
            dialog->mode == MakerDraftDialogMode::ConfirmRemoveCampaign ||
            dialog->mode == MakerDraftDialogMode::ConfirmPurgePuzzle ||
            dialog->mode == MakerDraftDialogMode::ConfirmPublishToRepository;
        if (dialog->mode == MakerDraftDialogMode::Campaigns || confirmingCampaignAction) {
            dialogInput.navigation.previous |= navigationKeys_.up.pressed;
            dialogInput.navigation.next |= navigationKeys_.down.pressed;
        }
        if (confirmingCampaignAction) {
            dialogInput.navigation.previous |= navigationKeys_.left.pressed;
            dialogInput.navigation.next |= navigationKeys_.right.pressed;
        }
        if (dialog->mode == MakerDraftDialogMode::Campaigns ||
            confirmingCampaignAction ||
            dialog->mode == MakerDraftDialogMode::NewDraft ||
            dialog->mode == MakerDraftDialogMode::DiscardNew ||
            dialog->mode == MakerDraftDialogMode::ConfirmDeleteLayer ||
            dialog->mode == MakerDraftDialogMode::DeleteDraft ||
            dialog->recoveryKind || resizePreview) {
            dialogInput.navigation.activate |= navigationKeys_.activatePressed;
        }
        const auto pointerAction = view_.drawDraftDialog(
            ui_,
            frame.viewport,
            frame.scale,
            {
                .mode = dialog->mode,
                .names = dialog->names,
                .error = dialog->error,
                .pendingName = dialog->pendingName,
                .removedTileCount = dialog->removedTileCount,
                .resizePreviewPanel = resizePreview
                    ? std::optional { frame.layout.palette }
                    : std::nullopt,
                .legacySelectorTarget = dialog->legacySelectorTarget,
                .layer = dialog->layer,
                .removedSelectorCount = dialog->layerLoss.selectors,
                .removedDecorationCount = dialog->layerLoss.decorations,
                .removedElevatorStopCount = dialog->layerLoss.elevatorStops,
                .removesWaterLayer = dialog->layerLoss.water,
                .overworld = dialog->recoveryKind
                    ? *dialog->recoveryKind == MakerRecoveryKind::Overworld
                    : maker.overworld(),
                .canRecoverAutosave = !dialog->recoveryKind ||
                    autosaves_[makerRecoveryIndex(*dialog->recoveryKind)]
                        .pending.has_value(),
                .otherAutosaveAvailable = dialog->recoveryKind &&
                    autosaves_[1 - makerRecoveryIndex(*dialog->recoveryKind)]
                        .unresolved(),
                .missingSelectorTarget = dialog->missingSelectorTarget,
                .campaignName = campaign_ ? std::string_view(campaign_->name)
                                          : std::string_view {},
                .campaignStatus = campaignStatus_,
                .bundledCampaign = dialog->mode == MakerDraftDialogMode::ConfirmRemoveCampaign
                    ? dialog->campaignToRemove == CampaignLibrary::defaultId
                    : campaign_ && campaign_->bundled,
                .canPublishToRepository = dialog->mode == MakerDraftDialogMode::Campaigns &&
                    !repositoryPublishRoot().empty(),
                .puzzles = dialog->puzzles,
                .archivedPuzzles = dialog->archivedPuzzles,
                .repositoryArchive = dialog->mode == MakerDraftDialogMode::ConfirmPurgePuzzle
                    ? dialog->purgePuzzle && dialog->purgePuzzle->repositoryId.has_value()
                    : !dialog->repositoryPublishRoot.empty(),
                .groundField = dialog->groundField,
                .meshField = dialog->meshField,
            },
            dialogInput);
        // Dismiss after drawing the modal so the frame's pointer edges never
        // reach the board.
        const auto inputAction = std::exchange(dialog->inputAction, {});
        handleDraftDialogAction(
            inputAction.command != MakerDraftDialogAction::Command::None
                ? inputAction
                : pointerAction);
        return true;
    }
    return false;
}

void MakerController::refreshLayerView()
{
    viewport_.reset();
    hover_.reset();
    areaDragAnchor_.reset();
    boardReveal_ = boardCursor_.has_value();
    ui_.cancelPointerInteraction();
}

bool MakerController::applyCommand(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    const auto& keys = frame.input.makerEditor;
    const auto applyPaletteAction = [&] {
        std::optional<uint32_t> rotation;
        bool retainRandom = false;
        if (frame.action.tile && !maker.placingTileDecoration()) {
            const auto* previousGroup =
                editorTilePalette::groupFor(editor.selectedTile());
            if (previousGroup && !previousGroup->rotationOnly &&
                previousGroup->contains(*frame.action.tile)) {
                rotation = editor.selectedTileQuarterTurns();
                retainRandom = maker.randomTileVariation();
            }
        }
        if (frame.action.tile) maker.selectTile(*frame.action.tile);
        if (rotation && !maker.placingTileDecoration()) {
            const auto desired = *rotation % 4;
            const auto current = editor.selectedTileQuarterTurns();
            const auto steps = (desired + 4 - current) % 4;
            for (uint32_t step = 0; step < steps; ++step)
                maker.rotateTile();
        }
        if (frame.action.tileDecoration)
            maker.selectTileDecoration(*frame.action.tileDecoration);
        if (frame.action.randomTileVariation || retainRandom)
            maker.setRandomTileVariation(
                frame.action.randomTileVariation.value_or(retainRandom));
        if (frame.action.groundRock) maker.setSelectedGroundRock(*frame.action.groundRock);
        if (frame.action.applyRockEverywhere)
            queueSound(maker.applyGroundRockEverywhere() ? UiSound::Confirm : UiSound::Error);
        if (frame.action.editRockTint) {
            (void)view_.closeVariationMenu();
            host_.blurTextInput();
            ui_.cancelPointerInteraction();
            const Vec3 tint = editor.selectedGroundRock().color;
            colorPicker_.open(tint, tr(MakerText::RockTint));
            colorDialog_ = ColorDialog { .groundRock = true, .initial = tint };
        }
        if ((frame.action.tile || frame.action.tileDecoration) &&
            frame.connecting && maker.linkLayerIsolated())
            viewport_.reset();
    };
    if (frame.variationMenuOpen || view_.variationMenuOpen()) {
        maker.endStroke();
        maker.cancelMove();
        if (!frame.variationMenuOpen) host_.refreshTextInput();
        hover_.reset();
        areaDragAnchor_.reset();
        applyPaletteAction();
        if (keys.rotateTilePressed) maker.rotateTile();
        return true;
    }
    if (frame.navigating || view_.toolbarOverflowOpen() ||
        (frame.toolbarOverflowOpen &&
         frame.action.command == MakerCommand::None))
        return true;

    const MakerCommand command = frame.action.command == MakerCommand::None
        ? makerShortcutCommand(frame.input, maker)
        : frame.action.command;
    if (isMakerDecorationPanel(panel_) && frame.action.command == MakerCommand::None &&
        (command == MakerCommand::None || command == MakerCommand::Rotate) &&
        (keys.translateGizmoPressed || keys.rotateGizmoPressed || keys.scaleGizmoPressed)) {
        handleMeshDecorationAction({
            .command = MakerMeshDecorationAction::Command::SetGizmo,
            .gizmo = keys.translateGizmoPressed ? DecorationGizmo::Mode::Translate :
                keys.rotateGizmoPressed ? DecorationGizmo::Mode::Rotate : DecorationGizmo::Mode::Scale,
        });
        return true;
    }
    if (command != MakerCommand::None) finishMeshDrag();
    if (command != MakerCommand::None && !frame.action.sliding) finishLevelDrag();
    if (command == MakerCommand::None && !frame.action.tile &&
        !frame.action.tileDecoration && !frame.action.randomTileVariation) {
        if (keys.toggleLayerLockPressed) {
            finishMeshDrag();
            maker.toggleLayerLock();
            viewport_.reset();
        } else if (!frame.inspecting && keys.recentTileSlot &&
            maker.selectRecentTile(*keys.recentTileSlot)) {
            if (isMakerDecorationPanel(panel_)) setPanel(MakerPanel::Palette);
            if (frame.connecting && maker.linkLayerIsolated()) viewport_.reset();
        }
    }
    switch (command) {
    case MakerCommand::None:
        break;
    case MakerCommand::Campaigns:
        campaignStatus_ = campaign_
            ? tr(MakerText::SaveCampaignForPlayMakesYour)
            : maker.overworld()
            ? tr(MakerText::CreateFromThisOverworldCopiesThe)
            : tr(MakerText::CreateACampaignOrOpenOne);
        openDraftDialog(MakerDraftDialogMode::Campaigns);
        return true;
    case MakerCommand::ToggleToolbarOverflow:
        return true;
    case MakerCommand::ToggleBoardCursor:
        toggleBoardCursor(frame.pointerCell);
        return true;
    case MakerCommand::ShowPalette:
        if (maker.tool() == MakerSession::Tool::Connect ||
            maker.tool() == MakerSession::Tool::ConnectSelectors) {
            maker.setTool(MakerSession::Tool::Paint);
        }
        setPanel(MakerPanel::Palette);
        return true;
    case MakerCommand::ShowLayers:
        setPanel(MakerPanel::Layers);
        return true;
    case MakerCommand::ShowLevelProperties:
        setPanel(MakerPanel::LevelProperties);
        return true;
    case MakerCommand::ShowGroundPaint:
        maker.setTool(MakerSession::Tool::Paint);
        setPanel(MakerPanel::GroundPaint);
        return true;
    case MakerCommand::GroundPaint:
        handleGroundPaintAction(frame.action.ground);
        return true;
    case MakerCommand::RandomizeRocks:
        (void)maker.randomizeVariations(MakerSession::VariationTarget::Rocks);
        return true;
    case MakerCommand::RandomizeWalls:
        (void)maker.randomizeVariations(MakerSession::VariationTarget::Walls);
        return true;
    case MakerCommand::RandomizeFences:
        (void)maker.randomizeVariations(MakerSession::VariationTarget::Fences);
        return true;
    case MakerCommand::ShowMeshDecorations:
        setPanel(MakerPanel::MeshDecorations);
        return true;
    case MakerCommand::EditTileDecorations:
        setPanel(MakerPanel::TileDecorations);
        return true;
    case MakerCommand::MeshDecoration:
        handleMeshDecorationAction(frame.action.mesh);
        return true;
    case MakerCommand::ShowProblems:
        setPanel(MakerPanel::Problems);
        return true;
    case MakerCommand::JumpToProblem:
        if (frame.action.problem && *frame.action.problem < problems_.size()) {
            const auto problem = problems_[*frame.action.problem];
            refreshProblems(true);
            if (std::ranges::find(problems_, problem) != problems_.end())
                jumpToProblem(problem);
        }
        return true;
    case MakerCommand::Back:
        host_.requestBack();
        return true;
    case MakerCommand::ToggleOverworldMode:
        toggleOverworld();
        return true;
    case MakerCommand::OverworldMap:
        if (!maker.overworld()) break;
        maker.endStroke();
        maker.cancelMove();
        host_.blurTextInput();
        hover_.reset();
        areaDragAnchor_.reset();
        ui_.cancelPointerInteraction();
        view_.beginOverworldMap();
        overworldMapOpen_ = true;
        return true;
    case MakerCommand::ToggleTopDown:
    case MakerCommand::FrameSelection:
        maker.endStroke();
        maker.cancelMove();
        areaDragAnchor_.reset();
        hover_.reset();
        ui_.cancelPointerInteraction();
        if (command == MakerCommand::ToggleTopDown)
            viewportCamera_.toggleTopDown();
        else if (frame.frameRegion)
            viewportCamera_.frameSelection(
                frame.frameRegion->min, frame.frameRegion->max);
        else
            viewportCamera_.resetFraming();
        return true;
    case MakerCommand::ToggleFullOverworld:
        maker.endStroke();
        maker.cancelMove();
        maker.toggleFullOverworld();
        resetViewportFraming();
        break;
    case MakerCommand::ToggleOverworldScreenBoundaries:
        if (maker.overworld()) showScreenBoundaries_ = !showScreenBoundaries_;
        return true;
    case MakerCommand::ToggleDebugView:
        showDebugView_ = !showDebugView_;
        return true;
    case MakerCommand::PreviousOverworldScreen:
    case MakerCommand::NextOverworldScreen: {
        const auto& screens = maker.overworldLayout().screens;
        const auto current = std::ranges::find(
            screens, maker.currentScreenId(), &OverworldScreenSpec::id);
        if (current != screens.end()) {
            const auto count = static_cast<std::size_t>(screens.size());
            const auto index =
                static_cast<std::size_t>(current - screens.begin());
            const auto offset =
                command == MakerCommand::NextOverworldScreen ? 1 : count - 1;
            if (maker.selectOverworldScreen(
                    screens[(index + offset) % count].id)) {
                maker.clearTileInspection();
                resetViewportFraming();
            }
        }
        break;
    }
    case MakerCommand::PaintSelector:
        maker.selectPuzzleSelectorBrush();
        break;
    case MakerCommand::Options:
    case MakerCommand::Help:
        maker.endStroke();
        maker.cancelMove();
        host_.blurTextInput();
        ui_.cancelPointerInteraction();
        hover_.reset();
        if (command == MakerCommand::Options) {
            makerOptions_.emplace();
        } else {
            view_.beginHelp();
            helpOpen_ = true;
        }
        return true;
    case MakerCommand::Camera:
        maker.endStroke();
        maker.cancelMove();
        host_.blurTextInput();
        ui_.cancelPointerInteraction();
        hover_.reset();
        view_.beginCameraDialog();
        cameraDialog_ = CameraDialog { .angles = editor.cameraAngles(), .zoom = editor.zoom() };
        if (frame.areaSelection && !maker.overworld()) {
            // An area is picked on one layer; keep every layer in the frame.
            const auto& area = *frame.areaSelection;
            BoardZoom zoom = editor.automaticZoom();
            zoom.cell.x = area.min.x;
            zoom.cell.y = area.min.y;
            zoom.width = static_cast<uint32_t>(area.max.x - area.min.x + 1);
            zoom.height = static_cast<uint32_t>(area.max.y - area.min.y + 1);
            cameraDialog_->selectionZoom = zoom;
        }
        return true;
    case MakerCommand::Paint:
    case MakerCommand::Erase:
    case MakerCommand::Connect:
    case MakerCommand::ConnectSelectors:
    case MakerCommand::SelectArea:
    case MakerCommand::FloodFill:
    case MakerCommand::PasteArea: {
        const auto tool = command == MakerCommand::Paint
            ? MakerSession::Tool::Paint
            : command == MakerCommand::Erase   ? MakerSession::Tool::Erase
            : command == MakerCommand::Connect ? MakerSession::Tool::Connect
            : command == MakerCommand::ConnectSelectors
            ? MakerSession::Tool::ConnectSelectors
            : command == MakerCommand::SelectArea
            ? MakerSession::Tool::SelectArea
            : command == MakerCommand::FloodFill
            ? MakerSession::Tool::FloodFill
            : MakerSession::Tool::PasteArea;
        if (tool == MakerSession::Tool::PasteArea && !maker.hasClipboard())
            break;
        if (frame.inspecting || panel_ == MakerPanel::GroundPaint || isMakerDecorationPanel(panel_) ||
            (!frame.showingProblems && tool != MakerSession::Tool::Paint &&
             tool != MakerSession::Tool::Erase)) {
            setPanel(MakerPanel::Palette);
        }
        if (tool != maker.tool()) {
            if (maker.linkLayerIsolated()) viewport_.reset();
            if (makerAreaMode(tool) || makerAreaMode(maker.tool())) {
                areaDragAnchor_.reset();
                ui_.cancelPointerInteraction();
            }
        }
        maker.setTool(tool);
        break;
    }
    case MakerCommand::FillSelection:
        if (!frame.inspecting) (void)maker.fillSelection();
        break;
    case MakerCommand::EraseSelection:
        if (!frame.inspecting) (void)maker.clearSelectionTiles();
        break;
    case MakerCommand::CopySelection:
        if (!frame.inspecting) (void)maker.copySelection();
        break;
    case MakerCommand::CutSelection:
        if (!frame.inspecting) (void)maker.cutSelection();
        break;
    case MakerCommand::Disconnect:
        (void)maker.disconnectSelectedLink();
        return true;
    case MakerCommand::ClearLinkSelection:
        if (frame.ordering)
            maker.clearPuzzleSelectorSource();
        else
            maker.clearLinkSelection();
        return true;
    case MakerCommand::NewLinkGroup:
        openDraftDialog(MakerDraftDialogMode::NameLinkGroup);
        return true;
    case MakerCommand::RenameLinkGroup:
        if (frame.wiring.inspector.activeGroup) {
            openDraftDialog(
                MakerDraftDialogMode::RenameLinkGroup,
                frame.wiring.groupNames[*frame.wiring.inspector.activeGroup]);
        }
        return true;
    case MakerCommand::EditLinkGroupColor:
        if (frame.selectedLink && frame.wiring.inspector.groupColor) {
            openColorDialog(
                *frame.selectedLink,
                *frame.wiring.inspector.groupColor,
                frame.wiring.connectionLabel);
        }
        return true;
    case MakerCommand::AssignLinkGroup:
        if (frame.action.linkGroup &&
            *frame.action.linkGroup < frame.wiring.groupColors.size()) {
            (void)maker.assignSelectedLinkGroup(
                frame.wiring.groupColors[*frame.action.linkGroup]);
        }
        break;
    case MakerCommand::SelectOtherLinkEndpoint:
        if (frame.selectedLink) {
            if (const auto other =
                    otherMakerLinkEndpoint(editor, *frame.selectedLink)) {
                (void)maker.selectLinkEndpoint(*other);
            }
        }
        break;
    case MakerCommand::Rotate:
        if (!frame.inspecting) {
            maker.rotateTile();
        } else if (frame.properties) {
            if (const auto turns = frame.properties->rotationQuarterTurns) {
                (void)maker.setInspectedTileRotation((*turns + 1) % 4);
            } else {
                // Skip occupied edges when rotating a fence in place.
                const auto& choices = frame.properties->variants;
                for (int step = 1; step < 4; ++step) {
                    const auto rotated = rotateTileType(frame.properties->tile, step);
                    if (rotated == frame.properties->tile) break;
                    if (std::ranges::find(choices, rotated) != choices.end()) {
                        (void)maker.setInspectedTileVariant(rotated);
                        break;
                    }
                }
            }
        }
        break;
    case MakerCommand::NextDecorationLayout:
        if (maker.placingTileDecoration() &&
            editor.tileDecorationBrush().style !=
                TileDecorations::Style::Fence &&
            !TileDecorations::isUnderwater(editor.tileDecorationBrush().style)) {
            auto brush = editor.tileDecorationBrush();
            brush.layout = static_cast<TileDecorations::Layout>(
                (static_cast<unsigned>(brush.layout) + 1) %
                TileDecorations::layouts.size());
            maker.selectTileDecoration(brush);
        }
        break;
    case MakerCommand::NextDecorationVariant:
        if (maker.placingTileDecoration()) {
            auto brush = editor.tileDecorationBrush();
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
        break;
    case MakerCommand::LayerDown:
    case MakerCommand::LayerUp:
        maker.stepLayer(command == MakerCommand::LayerDown ? -1 : 1);
        areaDragAnchor_.reset();
        boardReveal_ = boardCursor_.has_value();
        if (editor.layerLocked() ||
            (frame.connecting && maker.linkLayerIsolated())) {
            viewport_.reset();
        }
        break;
    case MakerCommand::SelectLayer:
        if (frame.action.layer && maker.selectLayer(*frame.action.layer))
            refreshLayerView();
        break;
    case MakerCommand::AddLayerAbove:
    case MakerCommand::AddLayerBelow:
        if (maker.addLayer(command == MakerCommand::AddLayerAbove))
            refreshLayerView();
        break;
    case MakerCommand::DeleteLayer: {
        if (!maker.canDeleteLayer()) break;
        const auto loss = maker.layerLoss();
        if (loss.any()) {
            openDraftDialog(MakerDraftDialogMode::ConfirmDeleteLayer);
            draftDialog_->layer = editor.activeLayer();
            draftDialog_->layerLoss = loss;
            draftDialog_->removedTileCount = loss.tiles;
        } else if (maker.deleteLayer()) {
            refreshLayerView();
        }
        return true;
    }
    case MakerCommand::ToggleWaterLayer:
        if (maker.setWaterLayer(editor.waterLayer() != editor.activeLayer()))
            refreshLayerView();
        break;
    case MakerCommand::ToggleLayerLock:
        maker.toggleLayerLock();
        refreshLayerView();
        break;
    case MakerCommand::ToggleLinkLayer:
        maker.toggleLinkLayer();
        viewport_.reset();
        break;
    case MakerCommand::SetInspectionFocus:
        (void)maker.setInspectionFocus(frame.action.inspectionFocus);
        return true;
    case MakerCommand::SetTileVariant:
        if (frame.action.tile)
            (void)maker.setInspectedTileVariant(*frame.action.tile);
        return true;
    case MakerCommand::SetTileRotation:
        (void)maker.setInspectedTileRotation(frame.action.quarterTurns);
        return true;
    case MakerCommand::SetElevatorLayer:
        if (frame.properties && frame.tilePanel.elevatorOtherLayer && frame.action.layer) {
            const auto cell = frame.properties->cell;
            (void)maker.setElevatorRoute(cell, { cell.z, static_cast<int>(*frame.action.layer) });
        }
        return true;
    case MakerCommand::EditSelectorTarget:
        if (frame.properties && frame.properties->selector)
            (void)openSelectorTarget(frame.properties->cell);
        return true;
    case MakerCommand::EditLecternText:
        if (frame.properties && frame.properties->lectern)
            openLecternText(frame.properties->cell);
        return true;
    case MakerCommand::EditConnections:
        if (frame.properties && frame.tilePanel.canEditConnections) {
            setPanel(MakerPanel::Palette);
            if (frame.properties->selector) {
                maker.setTool(MakerSession::Tool::ConnectSelectors);
                maker.clearPuzzleSelectorSource();
                (void)maker.clickPuzzleSelectorConnection(frame.properties->cell);
            } else if (frame.selectedLink) {
                maker.setTool(MakerSession::Tool::Connect);
                (void)maker.selectLinkEndpoint(*frame.selectedLink);
            }
            if (maker.linkLayerIsolated()) viewport_.reset();
        }
        return true;
    case MakerCommand::ToggleGateStartOpen:
        if (frame.properties && frame.properties->gateStartOpen)
            (void)maker.setInspectedGateStartOpen(
                !*frame.properties->gateStartOpen);
        break;
    case MakerCommand::ToggleLockPlateStartEnabled:
        if (frame.properties && frame.properties->lockPlateStartEnabled) {
            (void)maker.setInspectedLockPlateStartEnabled(
                !*frame.properties->lockPlateStartEnabled);
        }
        break;
    case MakerCommand::SetMinecartDirection:
        if (frame.action.minecartDirection)
            (void)maker.setInspectedMinecartDirection(
                *frame.action.minecartDirection);
        break;
    case MakerCommand::SetLighting:
    case MakerCommand::SetWaterLook:
        if (frame.action.sliding) {
            levelDrag_ = LevelDrag { .session = session_, .revision = maker.editRevision(),
                .lighting = frame.action.lighting, .water = frame.action.water };
            break;
        }
        levelDrag_.reset();
        if (frame.action.command == MakerCommand::SetLighting)
            (void)maker.setLighting(frame.action.lighting);
        else
            (void)maker.setWaterLook(frame.action.water);
        break;
    case MakerCommand::SetLevelType:
        if (frame.action.levelType)
            (void)maker.setLevelType(*frame.action.levelType);
        break;
    case MakerCommand::SetIslandBiome:
        if (frame.action.islandBiome)
            (void)maker.setIslandBiome(*frame.action.islandBiome);
        break;
    case MakerCommand::EditLightingMood: {
        maker.endStroke();
        maker.cancelMove();
        host_.blurTextInput();
        ui_.cancelPointerInteraction();
        hover_.reset();
        const auto& panel = frame.levelPanel;
        auto source = panel.lighting;
        if (panel.linkedMood) source.customMood = *panel.linkedMood;
        const auto palette = panel.hasBoardLighting
            ? source.palette()
            : presentationSettings_.lightingPalette();
        moodDialog_.emplace(std::move(source), palette);
        return true;
    }
    case MakerCommand::SetElevatorStop: {
        if (!frame.properties || !frame.tilePanel.elevatorOtherLayer) break;
        const auto cell = frame.properties->cell;
        maker.endStroke();
        maker.cancelMove();
        host_.blurTextInput();
        clearBoardCursor();
        hover_.reset();
        ui_.cancelPointerInteraction();
        elevatorPlacement_ = ElevatorPlacement { cell, { cell.z, *frame.tilePanel.elevatorOtherLayer } };
        view_.beginElevatorPlacement();
        queueSound(UiSound::Navigate);
        return true;
    }
    case MakerCommand::Undo:
    case MakerCommand::Redo: {
        const auto width = editor.documentWidth();
        const auto height = editor.documentHeight();
        const auto depth = editor.documentDepth();
        const auto water = editor.waterLayer();
        const auto angles = editor.cameraAngles();
        const auto screen =
            maker.overworld() ? maker.currentScreenId() : OverworldScreenId {};
        const auto slot =
            maker.overworld() ? maker.currentScreenSlot() : OverworldSlot {};
        const auto screenCount =
            maker.overworld() ? maker.overworldLayout().screens.size() : 0U;
        if (command == MakerCommand::Undo)
            maker.undo();
        else
            maker.redo();
        if (editor.documentWidth() != width ||
            editor.documentHeight() != height ||
            editor.documentDepth() != depth || editor.waterLayer() != water ||
            editor.cameraAngles() != angles ||
            (maker.overworld() &&
             (maker.currentScreenId() != screen ||
              maker.currentScreenSlot() != slot ||
              maker.overworldLayout().screens.size() != screenCount))) {
            resetViewportFraming();
        }
        break;
    }
    case MakerCommand::NewDraft:
        openDraftDialog(MakerDraftDialogMode::NewDraft);
        return true;
    case MakerCommand::ResizeBoard:
        openDraftDialog(MakerDraftDialogMode::ResizeBoard);
        return true;
    case MakerCommand::Save:
        saveWorkingDraft();
        return true;
    case MakerCommand::Load:
        if (campaign_ && maker.overworld()) return true;
        openDraftDialog(MakerDraftDialogMode::Load);
        return true;
    case MakerCommand::TestPlay:
        startPlaytest();
        return true;
    case MakerCommand::ReturnToMaker:
        break;
    }
    applyPaletteAction();
    if (!viewport_) {
        hover_.reset();
        return true;
    }
    return false;
}

void MakerController::handleGroundPaintPointer(WorkspaceFrame& frame)
{
    auto& maker = *session_;
    const bool mask = paintingGroundMask_;
    if (!mask && !maker.editor().groundAssignmentPainting()) return;
    const auto load = [this](std::string_view texture) { return host_.loadGroundMask(texture); };
    if (frame.cursorCell && frame.input.makerBoard.activatePressed) {
        if (mask && frame.groundPoint)
            (void)maker.beginGroundMaskStroke({frame.groundPoint->x, frame.groundPoint->y}, groundBrush_, load);
        else if (!mask)
            (void)maker.beginStroke(*frame.cursorCell, MakerSession::StrokeMode::Brush);
        maker.endStroke();
        return;
    }
    const auto drag = ui_.dragPosition("maker.ground", frame.scene);
    if (drag && frame.canPick) {
        const auto press = ui_.mousePressPosition();
        if (press) clearBoardCursor();
        if (mask) {
            const auto pick = [&](Vec2 position) -> std::optional<Vec2> {
                const auto hit = (position == ui_.mousePosition() && !frame.cursorCell)
                    ? frame.groundPoint : host_.pickGroundPoint(position, frame.scene);
                return hit ? std::optional {Vec2 {hit->x, hit->y}} : std::nullopt;
            };
            if (press && *press != *drag) {
                if (const auto start = pick(*press))
                    (void)maker.beginGroundMaskStroke(*start, groundBrush_, load);
            }
            const auto point = pick(*drag);
            if (maker.groundMaskStrokeActive())
                (void)maker.continueGroundMaskStroke(point);
            else if (point)
                (void)maker.beginGroundMaskStroke(*point, groundBrush_, load);
        } else {
            if (press && *press != *drag) {
                if (const auto start = pickBoardCell(frame, *press))
                    (void)maker.beginStroke(*start, MakerSession::StrokeMode::Brush);
            }
            const auto cell = pickBoardCell(frame, *drag);
            if (maker.strokeActive())
                (void)maker.continueStroke(cell, frame.input.makerEditor.lineConstraint);
            else if (cell)
                (void)maker.beginStroke(*cell, MakerSession::StrokeMode::Brush);
        }
    }
    if (!drag || !ui_.mouseDown()) maker.endStroke();
}

void MakerController::handleBoardPointer(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const auto& keys = frame.input.makerEditor;
    if (keys.secondaryPressed && frame.canPick && ui_.hovered(frame.scene)) {
        clearBoardCursor();
        if (panel_ == MakerPanel::Palette && maker.placingTileDecoration()) {
            if (const auto piece = pickEditableMesh(ui_.mousePosition(), frame.scene)) {
                setPanel(MakerPanel::TileDecorations);
                (void)maker.selectDecoration(*piece);
                return;
            }
        }
        if (frame.pointerCell)
            inspectBoardCell(*frame.pointerCell);
        else if (panel_ == MakerPanel::TileProperties)
            maker.clearTileInspection();
        return;
    }
    if (isMakerDecorationPanel(panel_)) {
        handleMeshPointer(frame.scene, frame.input, frame.cursorCell, frame.canPick);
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
        if (ui_.clicked(frame.scene)) {
            if (const auto cell =
                    pickBoardCell(frame, *ui_.mousePressPosition()))
                inspectBoardCell(*cell);
            else
                maker.clearTileInspection();
        }
        return;
    }

    if (const auto mode = makerAreaMode(maker.tool());
        mode && !keys.pickModifier && !frame.moving) {
        if (mode == AreaMode::Rectangle) {
            const auto drag = view_.tileSearchFocused()
                ? std::nullopt
                : ui_.dragPosition("maker.area", frame.scene);
            if (const auto press = ui_.mousePressPosition(); drag && press) {
                areaDragAnchor_ = pickAreaCell(frame, *press);
            }
            if (drag && areaDragAnchor_ && frame.scene.size.x >= 1.0f &&
                frame.scene.size.y >= 1.0f) {
                const Vec2 corner {
                    std::clamp(
                        drag->x,
                        frame.scene.position.x,
                        frame.scene.position.x + frame.scene.size.x - 1.0f),
                    std::clamp(
                        drag->y,
                        frame.scene.position.y,
                        frame.scene.position.y + frame.scene.size.y - 1.0f),
                };
                if (const auto cell = pickAreaCell(frame, corner);
                    cell && !maker.selectArea(*areaDragAnchor_, *cell)) {
                    areaDragAnchor_.reset();
                }
            }
            if (!drag || !ui_.mouseDown()) areaDragAnchor_.reset();
        } else if (!view_.tileSearchFocused() && ui_.clicked(frame.scene)) {
            if (const auto cell =
                    pickAreaCell(frame, *ui_.mousePressPosition())) {
                if (mode == AreaMode::FloodFill)
                    (void)maker.floodFill(*cell);
                else
                    (void)maker.pasteSelection(*cell);
            }
        }
        hover_.reset();
        return;
    }
    areaDragAnchor_.reset();

    if (keys.pickModifier || frame.moving) {
        maker.endStroke();
        if (ui_.clicked(frame.scene)) {
            if (const auto cell =
                    pickBoardCell(frame, *ui_.mousePressPosition())) {
                if (frame.moving)
                    (void)maker.moveCell(*cell);
                else {
                    const bool isolated =
                        maker.tool() == MakerSession::Tool::Connect &&
                        maker.linkLayerIsolated();
                    if (maker.pickTile(*cell) && isolated) viewport_.reset();
                }
            }
        }
        hover_ = resolveHover(frame);
        return;
    }

    const auto tool = maker.tool();
    if (frame.strokeMode == MakerSession::StrokeMode::Brush &&
        !maker.strokeActive() &&
        (tool == MakerSession::Tool::Connect ||
         tool == MakerSession::Tool::ConnectSelectors)) {
        if (ui_.clicked(frame.scene)) {
            if (const auto cell =
                    pickBoardCell(frame, *ui_.mousePressPosition())) {
                if (tool == MakerSession::Tool::ConnectSelectors)
                    (void)maker.clickPuzzleSelectorConnection(*cell);
                else
                    (void)maker.connectCell(*cell);
            }
        }
        return;
    }
    if (maker.overworld() && tool == MakerSession::Tool::Paint &&
        !maker.placingTileDecoration() &&
        frame.strokeMode == MakerSession::StrokeMode::Brush &&
        !maker.strokeActive() && ui_.clicked(frame.scene)) {
        if (const auto cell = pickBoardCell(frame, *ui_.mousePressPosition());
            cell && openSelectorTarget(*cell))
            return;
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
    if (maker.strokeActive() && (!drag || !ui_.mouseDown())) {
        maker.endStroke();
    }
    hover_ = resolveHover(frame);
}

} // namespace sokoban
