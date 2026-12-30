#include "engine/MakerControllerParts.hpp"

#include "engine/ArenaText.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Lookup.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/text/MakerText.hpp"
#include "engine/ui/MakerTileGuide.hpp"
#include "engine/ui/UiColorValues.hpp"

#include <algorithm>
#include <limits>
#include <ranges>
#include <span>

// What the pointer and the board cursor are over, and what the view draws on
// top of the board: outlines, links, markers and hints.
namespace sokoban {

using namespace makerController;

namespace {

constexpr Vec4 cursorInk { 0.54f, 0.86f, 0.77f, 1.0f };
constexpr Vec4 selectionInk { 1.0f, 0.78f, 0.35f, 1.0f };
constexpr Vec4 pasteInk { 0.42f, 0.76f, 1.0f, 1.0f };
constexpr Vec4 blockedPasteInk { 1.0f, 0.36f, 0.28f, 1.0f };
constexpr Vec4 portalInk { 0.68f, 0.79f, 1.0f, 1.0f };
constexpr Vec4 objectInk { 1.0f, 0.76f, 0.45f, 1.0f };
constexpr Vec4 gateInk { 1.0f, 0.12f, 0.10f, 1.0f };
constexpr Vec4 selectorInk { 1.0f, 0.77f, 0.43f, 1.0f };

TileType tileAt(const PuzzleEditor& editor, GridPosition3 cell)
{
    const auto tile = Puzzle::authoredTile(editor.documentLayers(), cell);
    const bool water = tile == TileType::Air && screenContains(editor, cell) &&
        editor.waterLayer() == static_cast<uint32_t>(cell.z);
    return water ? TileType::Water : tile;
}

// The tile an endpoint belongs to, which may be a plate under what stands on
// the cell.
TileType linkTile(const PuzzleEditor& editor, LinkEndpoint endpoint)
{
    const auto plate =
        editor.documentPlateAt(endpoint.cell).value_or(TileType::Air);
    const bool onPlate = endpoint.kind == LinkKind::Source ||
        endpoint.kind == LinkKind::Portal ||
        (endpoint.kind == LinkKind::Device &&
         (tileTypeIsRotator(plate) || tileTypeIsLockPlate(plate)));
    return onPlate ? plate : tileAt(editor, endpoint.cell);
}

TileType linkTile(const MakerSession& maker, LinkEndpoint endpoint)
{
    if (maker.overworld() && endpoint.kind == LinkKind::Portal) {
        if (const auto location = overworldCellAt(maker, endpoint.cell)) {
            const auto& [definition, cell, screen] = *location;
            const auto* covered =
                findIn(definition.plates, cell, &Puzzle::Plate::cell);
            if (covered && tileTypeIsPortal(covered->tile))
                return covered->tile;
            if (cell.z >= 0 && std::cmp_less(cell.z, definition.layers.size()))
                return Puzzle::authoredTile(definition.layers, cell);
        }
    }
    return linkTile(maker.editor(), endpoint);
}

std::string_view connectionLocation(
    FrameArena& arena,
    const MakerSession& maker,
    GridPosition3 cell)
{
    std::string_view screen;
    if (maker.overworld()) {
        if (const auto address = overworldCellAt(maker, cell)) {
            screen = joinText(arena,
                { trf(arena, MakerText::ScreenNumber,
                      { { "number", address->screen } }),
                  "  \xc2\xb7  " });
            cell = address->local;
        }
    }
    return joinText(arena,
        { screen,
          trf(arena, MakerText::CellLocation,
              { { "layer", cell.z + 1 }, { "x", cell.x }, { "y", cell.y } }) });
}

// Over the middle of what stands at a cell, `height` of the way up it.
Vec3 above(const RenderFrameData::Tile& visual, float height)
{
    const Vec2 center = visual.position + visual.size * 0.5f;
    return { center.x, center.y, visual.baseElevation + height };
}

Vec3 linkAnchor(
    const MakerSession& maker,
    LinkEndpoint endpoint,
    const AssetManifest& manifest,
    const PresentationSettings& settings)
{
    const auto tile = linkTile(maker, endpoint);
    const auto visual = tileVisual(tile, endpoint.cell, manifest, settings);
    if (tileTypeIsPortal(tile)) {
        const Vec2 edge = toVec2(portalEdgeOffset(tile)) * 0.5f;
        return above(visual, 0.8f) + Vec3 { edge.x, edge.y, 0.0f };
    }
    return above(
        visual, tileTypeIsGate(tile) ? 0.55f : visual.height * 0.65f);
}

Vec4 highlightInk(LinkKind kind)
{
    switch (kind) {
    case LinkKind::Portal:
        return portalInk;
    case LinkKind::Object:
        return objectInk;
    case LinkKind::GateColor:
        return gateInk;
    default:
        return cursorInk;
    }
}

void addPeers(
    LinkPresentation& view,
    std::span<const GridPosition3> cells,
    LinkKind kind,
    LinkEndpoint endpoint)
{
    for (const auto cell : cells) {
        if (const LinkEndpoint peer { cell, kind }; peer != endpoint)
            view.peers.push_back(peer);
    }
}

// A portal leads to one other portal. More than two of a color, or none, is
// something to put right.
std::string_view portalDetail(const LinkPresentation& view)
{
    if (view.peers.size() == 1)
        return tr(MakerText::TheseTwoPortalsLeadToEach);
    return tr(
        view.inspector.canDisconnect
            ? MakerText::MoreThanTwoPortalsShareThis
            : MakerText::ClickAnotherUnpairedPortalToSet);
}

void describePortal(
    LinkPresentation& view,
    const PuzzleEditor& editor,
    LinkEndpoint endpoint,
    std::optional<Vec3> color)
{
    view.inspector.kind = MakerLinkInspector::Kind::Portal;
    std::size_t pairNumber = 0;
    for (const auto& group : editor.linkGroupsView()) {
        const bool paired = group.portals.size() == 2;
        if (paired) ++pairNumber;
        if (!color || !linkColors::same(*color, group.color))
            continue;
        addPeers(view, group.portals, LinkKind::Portal, endpoint);
        if (paired) {
            view.connectionLabel = trf(
                view.arena,
                MakerText::PortalPairNumber,
                { { "number", pairNumber } });
            view.inspector.title = view.connectionLabel;
            view.inspector.groupColor = color;
        }
        view.inspector.canDisconnect = group.portals.size() > 1;
        break;
    }
    view.inspector.detail = portalDetail(view);
}

void describeOverworldPortal(
    LinkPresentation& view,
    const MakerSession& maker,
    LinkEndpoint endpoint)
{
    view.inspector.kind = MakerLinkInspector::Kind::Portal;
    ArenaVector<GridPosition3> peers(view.arena);
    maker.appendOverworldPortalPeers(endpoint.cell, peers);
    for (const auto peer : peers)
        view.peers.push_back({ peer, LinkKind::Portal });
    view.inspector.canDisconnect = !view.peers.empty();
    if (view.peers.size() == 1) {
        view.connectionLabel = tr(MakerText::PortalPair);
        view.inspector.title = view.connectionLabel;
        if (const auto* portal = maker.overworldPortalAt(endpoint.cell))
            view.inspector.groupColor = portal->color;
    }
    view.inspector.detail = portalDetail(view);
}

// Lists the groups an endpoint can join, and finds the one it is in.
void listGroups(
    LinkPresentation& view,
    const PuzzleEditor& editor,
    LinkEndpoint endpoint,
    std::optional<Vec3> color,
    bool wired)
{
    const bool object = endpoint.kind == LinkKind::Object;
    const auto kind = groupKind(endpoint.kind);
    const auto addGroup = [&](Vec3 groupColor, std::string_view name) {
        view.groupColors.push_back(groupColor);
        view.groupNames.push_back(
            name.empty()
                ? trf(view.arena,
                      object ? MakerText::ExistingSyncGroup
                             : MakerText::ExistingDeviceGroup,
                      { { "number", view.groupColors.size() } })
                : name);
    };
    for (const auto& group : editor.linkGroupsView()) {
        const auto name = editor.linkGroupName(kind, group.color);
        const bool active =
            color && linkColors::same(*color, group.color);
        // Boards from before groups had names have only what they connect.
        const bool legacyGroup = object
            ? !group.objects.empty()
            : group.pressurePlates.size() + group.gates.size() +
                    group.rotators.size() + group.lockPlates.size() +
                    group.minecarts.size() + group.pistons.size() >
                1;
        if (name.empty() && !legacyGroup && !(active && wired)) continue;
        if (active) {
            view.inspector.activeGroup = view.groupColors.size();
            if (object)
                addPeers(view, group.objects, LinkKind::Object, endpoint);
        }
        addGroup(group.color, name);
    }
    // A named group stays while nothing is in it.
    for (const auto& named : editor.linkGroupNames()) {
        const auto listed = [&](Vec3 existing) {
            return linkColors::same(existing, named.color);
        };
        if (named.kind == kind &&
            std::ranges::none_of(view.groupColors, listed)) {
            addGroup(named.color, named.name);
        }
    }
}

void describeLink(
    LinkPresentation& view,
    const PuzzleEditor& editor,
    LinkEndpoint endpoint)
{
    using Kind = MakerLinkInspector::Kind;
    auto& inspector = view.inspector;
    const auto color = editor.linkEndpointColor(endpoint);
    if (endpoint.kind == LinkKind::GateColor) {
        inspector.detail = tr(MakerText::ClickARegularGateToColor);
        return;
    }
    if (endpoint.kind == LinkKind::Portal) {
        describePortal(view, editor, endpoint, color);
        return;
    }

    const bool object = endpoint.kind == LinkKind::Object;
    const bool source = endpoint.kind == LinkKind::Source;
    ArenaVector<GridPosition3> linked(view.arena);
    if (source)
        editor.appendDevicesDrivenBy(endpoint.cell, linked);
    else if (!object)
        editor.appendLinkSourcesForDevice(endpoint.cell, linked);
    inspector.kind = object ? Kind::Object : Kind::Device;
    inspector.canCreate = true;
    listGroups(view, editor, endpoint, color, !linked.empty());
    if (!object) {
        addPeers(
            view,
            linked,
            source ? LinkKind::Device : LinkKind::Source,
            endpoint);
    }
    inspector.canRename = inspector.activeGroup.has_value();
    inspector.canDisconnect =
        !view.peers.empty() || inspector.activeGroup.has_value();
    inspector.detail = tr(
        object       ? MakerText::ClickAnotherMovableObjectOrChoose
            : source ? MakerText::ClickADeviceToConnectIt
            : linkTile(editor, endpoint) == TileType::Gate
            ? MakerText::ClickAPressurePlateButtonOr
            : MakerText::ClickAPressurePlateButtonOrLeverTo);
    if (inspector.activeGroup) {
        view.connectionLabel = view.groupNames[*inspector.activeGroup];
        inspector.groupColor = color;
    } else if (!view.peers.empty()) {
        view.connectionLabel = tr(MakerText::SignalConnection);
    }
}

// Water fills the open cells of its layer, and older boards author it a tile
// at a time.
bool boardHasWater(const PuzzleEditor& editor)
{
    if (editor.waterLayer()) return true;
    return std::ranges::any_of(
        editor.documentLayers() | std::views::join | std::views::join,
        [](char token) {
            return tileTypeIsWater(
                charToTileType(token).value_or(TileType::Air));
        });
}

} // namespace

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

std::optional<GridPosition3> MakerController::pickAreaCell(
    const WorkspaceFrame& frame,
    Vec2 position)
{
    if (!frame.canPick) return std::nullopt;
    const int layer =
        static_cast<int>(session_->editor().activeLayer());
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

void MakerController::resolveBoardCells(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const auto& keys = frame.input.makerEditor;
    if (frame.boardAvailable && !frame.navigating && !textFocused()) {
        frame.cursorCell = updateBoardCursor(
            frame.input.makerBoard.direction,
            frame.scene,
            frame.projectionReady);
    }
    frame.pointerCell = pickBoardCell(frame, ui_.mousePosition());
    frame.hovered =
        frame.cursorCell && !keys.primaryPressed && !keys.secondaryPressed
        ? frame.cursorCell
        : frame.pointerCell;
    const bool usingPointer = !frame.cursorCell || keys.primaryPressed;
    hoveredMesh_ = isMakerDecorationPanel(panel_) && frame.canPick &&
            usingPointer && ui_.hovered(frame.scene)
        ? pickEditableMesh(ui_.mousePosition(), frame.scene)
        : std::nullopt;
    if (panel_ == MakerPanel::GroundPaint && paintingGroundMask_ &&
        frame.canPick) {
        if (usingPointer) {
            frame.groundPoint =
                host_.pickGroundPoint(ui_.mousePosition(), frame.scene);
        } else if (const auto cell = maker.groundPaintCell(*frame.cursorCell)) {
            frame.groundPoint = toVec3(*cell) + Vec3 { 0.5f, 0.5f, 1.0f };
        }
    }
    frame.problemMarker = projectProblem(frame);
    if (panel_ == MakerPanel::TileProperties)
        frame.properties = maker.tileProperties(&ui_.frameArena());
}

std::optional<Vec2> MakerController::projectProblem(const WorkspaceFrame& frame)
{
    if (!frame.showingProblems || !frame.canPick || !problemFocus_ ||
        !problemFocus_->cell ||
        (problemFocus_->screen &&
         problemFocus_->screen != session_->currentScreenId())) {
        return std::nullopt;
    }
    const auto cell = *problemFocus_->cell;
    const auto linkKind = [&]() -> std::optional<LinkKind> {
        using ProblemKind = MakerSession::ProblemKind;
        switch (problemFocus_->kind) {
        case ProblemKind::UnpairedPortal:
            return LinkKind::Portal;
        case ProblemKind::UnwiredDevice:
            return LinkKind::Device;
        case ProblemKind::UnusedSignalSource:
            return LinkKind::Source;
        case ProblemKind::MissingPlayerStart:
        case ProblemKind::BrokenPuzzleSelector:
        case ProblemKind::HiddenPiece:
        case ProblemKind::StartsDead:
            break;
        }
        return std::nullopt;
    }();
    return linkKind
        ? projectLink(frame, { cell, *linkKind })
        : host_.projectToScene(
              toVec3(cell) + Vec3 { 0.5f, 0.5f, 0.12f }, frame.scene);
}

std::optional<Vec2> MakerController::projectLink(
    const WorkspaceFrame& frame,
    LinkEndpoint endpoint)
{
    return host_.projectToScene(
        linkAnchor(*session_, endpoint, assetManifest_, presentationSettings_),
        frame.scene);
}

void MakerController::resolveAreaState(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    frame.areaSelection = maker.selection();
    frame.area = MakerAreaViewState {
        .mode = frame.inspecting ? std::nullopt : areaModeFor(maker.tool()),
        .hasSelection = !frame.inspecting && frame.areaSelection.has_value(),
        .hasClipboard = maker.hasClipboard(),
    };
    if (frame.boardAvailable && frame.area.mode) {
        frame.areaHovered = frame.cursorCell
            ? frame.cursorCell
            : pickAreaCell(frame, ui_.mousePosition());
    }
    if (frame.area.mode == AreaMode::Paste && frame.areaHovered)
        frame.validPaste = maker.pastePreview(*frame.areaHovered);
    if (frame.boardAvailable && !frame.inspecting)
        frame.area.outline = projectArea(frame);
    if (frame.cursorCell) {
        frame.cursorOutline = projectOutline(
            frame, { *frame.cursorCell, *frame.cursorCell }, cursorInk, 0.03f);
    }
}

// The selection, or what a click with the area tool in hand would affect.
std::optional<MakerAreaViewState::Outline> MakerController::projectArea(
    const WorkspaceFrame& frame)
{
    const auto outline = [&](MakerSession::Region region, Vec4 ink) {
        return projectOutline(frame, region, ink, 0.0f);
    };
    const auto& hovered = frame.areaHovered;
    if (frame.area.mode == AreaMode::FloodFill) {
        if (!hovered || !screenContains(session_->editor(), *hovered))
            return std::nullopt;
        return outline({ *hovered, *hovered }, cursorInk);
    }
    if (frame.area.mode != AreaMode::Paste) {
        if (!frame.areaSelection) return std::nullopt;
        return outline(*frame.areaSelection, selectionInk);
    }
    if (frame.validPaste) return outline(*frame.validPaste, pasteInk);
    if (!hovered || !frame.area.hasClipboard) return std::nullopt;
    const auto size = session_->clipboardSize();
    constexpr int limit = std::numeric_limits<int>::max();
    if (hovered->x > limit - size.x || hovered->y > limit - size.y)
        return std::nullopt;
    return outline(
        { *hovered,
          { hovered->x + size.x - 1, hovered->y + size.y - 1, hovered->z } },
        blockedPasteInk);
}

std::optional<GridPosition3> MakerController::resolveHover(
    const WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    if (isMakerDecorationPanel(panel_)) {
        if (frame.hovered && maker.placingMeshDecoration()) {
            return maker.previewCell(
                *frame.hovered, MakerSession::StrokeMode::Brush);
        }
        return std::nullopt;
    }
    if (!frame.hovered || frame.input.makerEditor.pickModifier ||
        frame.inspecting) {
        return std::nullopt;
    }
    if (frame.moving) return maker.moveTarget(*frame.hovered);
    if (areaModeFor(maker.tool())) return std::nullopt;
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
    frame.strokeMode = strokeModeFor(keys);
    hover_ = resolveHover(frame);
    if (frame.hovered) {
        frame.boardTile = tileAt(editor, *frame.hovered);
        if (maker.overworld() && !screenContains(editor, *frame.hovered)) {
            if (const auto location = overworldCellAt(maker, *frame.hovered)) {
                frame.boardTile = Puzzle::authoredTile(
                    location->definition.layers, location->local);
            }
        }
    }
    const auto usingTool = [&](MakerSession::Tool tool) {
        return !frame.inspecting && maker.tool() == tool;
    };
    frame.painting = usingTool(MakerSession::Tool::Paint);
    frame.connecting = usingTool(MakerSession::Tool::Connect);
    frame.ordering = usingTool(MakerSession::Tool::ConnectSelectors);
    if (frame.connecting) frame.selectedLink = maker.selectedLinkEndpoint();
    if (frame.properties && !frame.properties->selector) {
        for (const auto kind : linkKinds) {
            const LinkEndpoint endpoint { frame.properties->cell, kind };
            if (editor.hasLinkEndpoint(endpoint) &&
                linkTile(editor, endpoint) == frame.properties->tile) {
                frame.selectedLink = endpoint;
                break;
            }
        }
    }
}

void MakerController::buildLinkOverlay(WorkspaceFrame& frame)
{
    if (!frame.connecting && !frame.selectedLink) return;
    MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    auto& wiring = frame.wiring;
    wiring.inspector.detail = tr(MakerText::SelectADeviceSignalSourcePortal);
    if (frame.selectedLink) {
        const auto endpoint = *frame.selectedLink;
        const bool worldPortal =
            maker.overworld() && endpoint.kind == LinkKind::Portal;
        wiring.inspector.title = makerTileGuide::name(
            worldPortal ? linkTile(maker, endpoint)
                        : linkTile(editor, endpoint));
        wiring.inspector.canClear = true;
        wiring.inspector.canSelectOther =
            otherLinkEndpoint(editor, endpoint).has_value();
        if (worldPortal)
            describeOverworldPortal(wiring, maker, endpoint);
        else
            describeLink(wiring, editor, endpoint);
        drawLinks(frame, endpoint);
    }
    if (frame.connecting) offerLink(frame);
    wiring.inspector.members = wiring.members;
    wiring.inspector.groups = wiring.groupNames;
    wiring.inspector.groupColors = wiring.groupColors;
}

// Where an endpoint is on screen, unless its layer or screen is hidden.
std::optional<Vec2> MakerController::projectVisibleLink(
    const WorkspaceFrame& frame,
    LinkEndpoint endpoint)
{
    const MakerSession& maker = *session_;
    const bool oneLayer = maker.editor().layerLocked() ||
        (frame.connecting && maker.linkLayerIsolated());
    if (!frame.canPick ||
        (oneLayer &&
         std::cmp_not_equal(
             endpoint.cell.z, maker.editor().activeLayer())) ||
        (maker.overworld() && !cellVisible(maker, endpoint.cell))) {
        return std::nullopt;
    }
    return projectLink(frame, endpoint);
}

// Marks the selected endpoint and everything it is connected to, and lists
// the latter.
void MakerController::drawLinks(WorkspaceFrame& frame, LinkEndpoint selected)
{
    auto& wiring = frame.wiring;
    auto ink = highlightInk(selected.kind);
    if (wiring.inspector.groupColor) {
        ink = toVec4(
            ui::color::displayLinear(*wiring.inspector.groupColor), 1.0f);
    }
    const auto from = projectVisibleLink(frame, selected);
    if (from) wiring.markers.push_back({ *from, ink, true });
    if (frame.inspecting && wiring.inspector.activeGroup)
        wiring.members.push_back(wiring.connectionLabel);
    // Arrows lead from a signal's source to what it drives.
    const bool incoming = selected.kind == LinkKind::Device;
    const bool directional = incoming || selected.kind == LinkKind::Source;
    for (const auto peer : wiring.peers) {
        wiring.members.push_back(joinText(ui_.frameArena(),
            { makerTileGuide::name(linkTile(*session_, peer)), "  ",
              connectionLocation(ui_.frameArena(), *session_, peer.cell) }));
        const auto to = projectVisibleLink(frame, peer);
        if (!to) continue;
        wiring.markers.push_back({ *to, ink, false });
        if (!from) continue;
        wiring.lines.push_back(
            { incoming ? *to : *from,
              incoming ? *from : *to,
              ink,
              wiring.lines.empty() ? wiring.connectionLabel
                                   : std::string_view {},
              directional });
    }
}

// Marks what a click would connect.
void MakerController::offerLink(WorkspaceFrame& frame)
{
    if (!frame.hovered) return;
    const MakerSession& maker = *session_;
    const auto endpoint = maker.linkTargetAt(*frame.hovered);
    if (!endpoint || endpoint == frame.selectedLink ||
        contains(frame.wiring.peers, *endpoint)) {
        return;
    }
    if (const auto marker = projectVisibleLink(frame, *endpoint)) {
        frame.wiring.markers.push_back(
            { *marker, highlightInk(endpoint->kind), false });
    }
    if (const auto target = linkTile(maker, *endpoint);
        target != frame.boardTile &&
        screenContains(maker.editor(), endpoint->cell)) {
        frame.coveredLinkHint = trf(
            ui_.frameArena(),
            MakerText::ConnectToUnderTile,
            { { "tile", makerTileGuide::name(target) } });
    }
}

std::optional<Vec2> MakerController::projectSelector(
    const WorkspaceFrame& frame,
    GridPosition3 cell)
{
    const PuzzleEditor& editor = session_->editor();
    if (!frame.canPick || !session_->puzzleSelectorAt(cell) ||
        (editor.layerLocked() &&
         std::cmp_not_equal(cell.z, editor.activeLayer()))) {
        return std::nullopt;
    }
    return host_.projectToScene(
        toVec3(cell) + Vec3 { 0.5f, 0.5f, 0.12f }, frame.scene);
}

void MakerController::buildSelectorOverlay(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    if (frame.hovered && maker.overworld())
        frame.hoveredSelector = maker.puzzleSelectorAt(*frame.hovered);
    const bool inspecting = frame.properties && frame.properties->selector;
    if (!frame.ordering && !inspecting) return;

    auto& arena = ui_.frameArena();
    auto& wiring = frame.wiring;
    const auto source = inspecting ? std::optional { frame.properties->cell }
                                   : maker.selectedPuzzleSelectorSource();
    wiring.inspector.kind = MakerLinkInspector::Kind::Selector;
    wiring.inspector.canClear = source.has_value();
    wiring.inspector.detail = tr(
        source ? MakerText::ClickThePuzzleThisPrerequisiteUnlocks
               : MakerText::ClickAPuzzleSelectorToChoose);
    if (source) {
        const auto* selector = maker.puzzleSelectorAt(*source);
        wiring.inspector.title = selector
            ? selectorLabel(selector)
            : tr(MakerText::PrerequisiteSelected);
    }
    ArenaVector<MakerSession::SelectorConnection> connections(arena);
    maker.appendPuzzleSelectorConnections(!inspecting, connections);
    for (const auto& connection : connections) {
        const bool highlight =
            connection.source == source || connection.destination == source;
        if (inspecting && !highlight) continue;
        const auto from = projectSelector(frame, connection.source);
        const auto to = projectSelector(frame, connection.destination);
        const Vec4 ink = highlight ? selectorInk : cursorInk;
        if (from && to) {
            wiring.lines.push_back(
                { *from,
                  *to,
                  ink,
                  highlight ? tr(MakerText::Unlocks) : "",
                  true });
        }
        if (!highlight) continue;
        const bool unlocks = source == connection.source;
        if (const auto marker = unlocks ? to : from)
            wiring.markers.push_back({ *marker, ink, false });
        const auto peer = unlocks ? connection.destination : connection.source;
        const auto label = trf(
            arena,
            unlocks ? MakerText::UnlocksName : MakerText::RequiresName,
            { { "name", selectorLabel(maker.puzzleSelectorAt(peer, false)) } });
        wiring.members.push_back(
            inspecting
                ? joinText(arena,
                      { label, "  ", connectionLocation(arena, maker, peer) })
                : label);
    }
    if (source) {
        if (const auto from = projectSelector(frame, *source))
            wiring.markers.push_back({ *from, selectorInk, true });
    }
    if (frame.ordering && frame.hoveredSelector && frame.hovered != source) {
        if (const auto to = projectSelector(frame, *frame.hovered))
            wiring.markers.push_back({ *to, cursorInk, false });
        frame.coveredLinkHint = selectorLabel(frame.hoveredSelector);
    }
    wiring.inspector.members = wiring.members;
}

void MakerController::buildInspectionMarkers(WorkspaceFrame& frame)
{
    if (panel_ != MakerPanel::TileProperties || !frame.canPick) return;
    const PuzzleEditor& editor = session_->editor();
    const auto mark = [&](GridPosition3 cell, TileType tile, bool selected) {
        const auto visual =
            tileVisual(tile, cell, assetManifest_, presentationSettings_);
        if (const auto position = host_.projectToScene(
                above(visual, visual.height * 0.65f), frame.scene)) {
            frame.wiring.markers.push_back(
                { *position, selectionInk, selected });
        }
    };
    const auto& properties = frame.properties;
    if (properties && !frame.selectedLink && !properties->selector &&
        (!editor.layerLocked() ||
         std::cmp_equal(properties->cell.z, editor.activeLayer()))) {
        mark(properties->cell, properties->tile, true);
    }
    if (frame.hovered && screenContains(editor, *frame.hovered) &&
        frame.boardTile != TileType::Air &&
        (!properties || *frame.hovered != properties->cell)) {
        mark(*frame.hovered, frame.boardTile, false);
    }
}

void MakerController::resolvePlacementHint(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    const PuzzleEditor& editor = maker.editor();
    frame.brush = editor.selectedTile();
    if (panel_ == MakerPanel::GroundPaint || isMakerDecorationPanel(panel_))
        return;
    const auto mode =
        maker.strokeActive() ? maker.strokeMode() : frame.strokeMode;
    frame.showPlacementHint = hover_ && !frame.moving &&
        (frame.painting || mode == MakerSession::StrokeMode::Replace) &&
        !strokeErases(maker, mode) && !view_.tileSearchFocused();
    if (frame.showPlacementHint) {
        const bool onScreen = screenContains(editor, *hover_);
        frame.newOverworldScreen = maker.overworld() && !onScreen &&
            !overworldCellAt(maker, *hover_);
        if (maker.placingTileDecoration()) {
            if (maker.decorationPlacementPreviewsView(*hover_).empty()) {
                frame.placementError = tr(
                    editor.tileDecorationBrush().style ==
                            TileDecorations::Style::Fence
                        ? MakerText::ChooseAnExposedStoneOrCliff
                        : MakerText::PlaceTileDecorationsOnABoard);
            }
        } else if (!maker.placingSelector() && onScreen) {
            frame.placementError =
                editor.tilePlacementError(*hover_, frame.brush);
        }
    }
    if (frame.hoveredSelector && frame.painting && !frame.moving &&
        !maker.placingTileDecoration() &&
        !frame.input.makerEditor.pickModifier && !maker.strokeActive() &&
        mode == MakerSession::StrokeMode::Brush) {
        frame.selectorHint = joinText(ui_.frameArena(),
            { selectorLabel(frame.hoveredSelector),
              "  \xc2\xb7  Click to attach a puzzle" });
    }
}

std::string_view MakerController::placementHint(
    const WorkspaceFrame& frame) const
{
    const MakerSession& maker = *session_;
    if (frame.pasteBlocked()) {
        return tr(
            maker.overworld() ? MakerText::TheCopiedAreaMustFitOn
                              : MakerText::TheCopiedAreaMustFitOnTheBoard);
    }
    if (!frame.selectorHint.empty()) return frame.selectorHint;
    if (!frame.showPlacementHint) return frame.coveredLinkHint;
    if (!frame.placementError.empty()) return frame.placementError;
    if (maker.placingTileDecoration()) {
        return tr(
            maker.editor().tileDecorationBrush().style ==
                    TileDecorations::Style::Fence
                ? MakerText::DragToAddFenceSectionsRotate
                : MakerText::DragToAddTileDecorationsErase);
    }
    if (frame.newOverworldScreen)
        return tr(MakerText::PaintHereToCreateAnOverworld);
    if (maker.placingSelector())
        return makerTileGuide::puzzleSelector().placementHint;
    return makerTileGuide::forTile(frame.brush, maker.overworld())
        .placementHint;
}

void MakerController::buildPropertyPanel(WorkspaceFrame& frame)
{
    if (frame.properties) buildTilePanel(frame);
    if (panel_ == MakerPanel::LevelProperties) buildLevelPanel(frame);
}

void MakerController::buildTilePanel(WorkspaceFrame& frame)
{
    auto& arena = ui_.frameArena();
    const auto& properties = *frame.properties;
    const auto cell = properties.cell;
    std::size_t directionCount = 0;
    for (std::size_t direction = 0; direction < frame.minecartDirections.size(); ++direction) {
        if ((properties.minecartDirectionsMask & (1U << direction)) != 0)
            frame.minecartDirections[directionCount++] = static_cast<uint8_t>(direction);
    }
    frame.tilePanel = {
        .cell = cell,
        .tile = properties.tile,
        .gateStartOpen = properties.gateStartOpen,
        .gateLifts = properties.gateLifts,
        .lockPlateStartEnabled = properties.lockPlateStartEnabled,
        .minecartDirection = properties.minecartDirection,
        .minecartDirections =
            std::span(frame.minecartDirections).first(directionCount),
        .selector = properties.selector,
        .lectern = properties.lectern,
        .variants = properties.variants,
        .stack = properties.stack,
        .focus = properties.focus,
        .rotationQuarterTurns = properties.rotationQuarterTurns,
        .canEditConnections =
            properties.selector || frame.selectedLink.has_value(),
        .connections = frame.wiring.members,
    };
    if (const auto& route = properties.minecartRoute) {
        frame.tilePanel.minecartRoute = trf(
            arena,
            MakerText::MinecartRouteSummary,
            { { "kind",
                tr(route->loop ? MakerText::Loop : MakerText::OutAndBack) },
              { "cells",
                trn(arena, MakerText::RouteCells,
                    static_cast<long long>(route->cells)) },
              { "stops",
                trn(arena, MakerText::RouteStops,
                    static_cast<long long>(route->stops)) } });
    }
    for (const int layer : properties.elevatorStops) {
        if (layer == cell.z) continue;
        frame.tilePanel.elevatorOtherLayer = layer;
        break;
    }
    if (properties.selector) {
        frame.tilePanel.selectorTarget =
            selectorLabel(session_->puzzleSelectorAt(cell));
    }
    if (properties.lectern) {
        if (const auto* lectern = session_->lecternAt(cell))
            frame.tilePanel.lecternText = lectern->text;
    }
}

void MakerController::buildLevelPanel(WorkspaceFrame& frame)
{
    const auto& editor = session_->editor();
    auto& panel = frame.levelPanel;
    panel.levelType = editor.levelType();
    panel.islandBiome = editor.islandBiome();
    // A held slider shows its value before the board has it.
    const auto lighting = levelDrag_ && levelDrag_->lighting
        ? levelDrag_->lighting
        : editor.lighting();
    panel.hasBoardLighting = lighting.has_value();
    panel.savedMoods = moodLibrary_.entries();
    if (lighting && lighting->customMood)
        panel.linkedMood = moodLibrary_.find(lighting->customMood->name);
    panel.lighting = lighting.value_or(BoardLighting {
        .sunAzimuthDegrees = presentationSettings_.lighting.sunAzimuthDegrees,
        .sunTiltDegrees = presentationSettings_.lighting.sunTiltDegrees,
    });
    panel.weather = levelDrag_ && levelDrag_->weather ? levelDrag_->weather : editor.weather();
    if (!boardHasWater(editor)) return;
    const auto water = levelDrag_ && levelDrag_->water ? levelDrag_->water
                                                       : editor.waterLook();
    panel.hasBoardWater = water.has_value();
    panel.water = water.value_or(BoardWater::fromLook(
        presentationSettings_.water.surfaceColor,
        presentationSettings_.water.depthFade));
}

void MakerController::resolveFrameRegion(WorkspaceFrame& frame)
{
    MakerSession& maker = *session_;
    frame.frameRegion = frame.areaSelection;
    const auto cell = [&]() -> std::optional<GridPosition3> {
        if (frame.properties) return frame.properties->cell;
        if (frame.selectedLink) return frame.selectedLink->cell;
        if (frame.ordering && maker.selectedPuzzleSelectorSource())
            return maker.selectedPuzzleSelectorSource();
        return frame.areaSelection ? std::nullopt : frame.cursorCell;
    }();
    if (cell && cellVisible(maker, *cell))
        frame.frameRegion = MakerSession::Region { *cell, *cell };
}

} // namespace sokoban
