#include "engine/RenderFrameBuilder.hpp"

#include "engine/AmbientMotes.hpp"
#include "engine/AnimationCatalog.hpp"
#include "engine/EffectLights.hpp"
#include "engine/ElevatorVisuals.hpp"
#include "engine/GateEffect.hpp"
#include "engine/GemVisuals.hpp"
#include "engine/GroundTileGeometry.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Lookup.hpp"
#include "engine/MinecartGateVisuals.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/RenderFrameParts.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"
#include "engine/TurretRayTrace.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/WaterGeometry.hpp"

#include <algorithm>
#include <utility>

// The editor frame.
//
// It shares its parts with gameplay; those are in RenderFrameParts.hpp. What
// is here is only the editor's: previews of the tile being placed, pick
// targets, hover and selection highlighting, the neighbouring overworld
// screens and the debug view.

namespace sokoban {

using namespace renderFrameParts;

namespace {

using Input = RenderFrameBuilder::EditorInput;
using Definition = Puzzle::Definition;
using RenderTile = RenderFrameData::Tile;
using LinkColorKind = Input::LinkColorPreview::Kind;

constexpr float previewOpacity = 0.68f;
constexpr Vec4 resizeRemovedColor { 0.94f, 0.07f, 0.09f, 0.56f };
constexpr Vec4 resizeAddedColor { 0.05f, 0.33f, 0.98f, 0.56f };

// What an unfinished board holds. An empty cell of its water layer is water.
TileType tileIn(const Definition& board, GridPosition3 cell)
{
    if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
        std::cmp_greater_equal(cell.z, board.layers.size())) {
        return TileType::Air;
    }
    const auto& layer = board.layers[static_cast<std::size_t>(cell.z)];
    if (std::cmp_greater_equal(cell.y, layer.size())) return TileType::Air;
    const std::string& row = layer[static_cast<std::size_t>(cell.y)];
    if (std::cmp_greater_equal(cell.x, row.size())) return TileType::Air;
    const TileType authored =
        charToTileType(row[static_cast<std::size_t>(cell.x)]).value_or(TileType::Air);
    return authored == TileType::Air && board.waterLayer == static_cast<uint32_t>(cell.z)
        ? TileType::Water : authored;
}

// The plate in a cell, alone or under a unit.
std::optional<TileType> plateIn(const Definition& board, GridPosition3 cell)
{
    if (const auto* covered = findIn(board.plates, cell, &Puzzle::Plate::cell)) {
        return covered->tile;
    }
    const TileType tile = tileIn(board, cell);
    return tileTypeIsPlate(tile) ? std::optional { tile } : std::nullopt;
}

// rules::beamsPowered for the document: it has a gem receiver, and every one
// has its gem. A receiver written in a layer is one with nothing on it.
bool beamsPowered(const Definition& board)
{
    const char receiver = tileTypeToChar(TileType::GemReceiver);
    for (const auto& layer : board.layers) {
        for (const std::string& row : layer) {
            if (row.find(receiver) != std::string::npos) return false;
        }
    }
    bool powered = false;
    for (const Puzzle::Plate& plate : board.plates) {
        if (plate.tile != TileType::GemReceiver) continue;
        if (tileIn(board, plate.cell) != TileType::Gem) return false;
        powered = true;
    }
    return powered;
}

// The document under edit and what the editor's view and tools make of it.
class EditedBoard {
public:
    explicit EditedBoard(const Input& input)
        : definition(input.editor.definition())
        , layerCount(static_cast<int>(definition.layers.size()))
        , activeLayer(static_cast<int>(input.editor.activeLayer()))
        , layerLocked((input.editor.layerLocked() || input.isolateActiveLayer) &&
              !input.resizePreview && !input.elevatorRoutePreview)
        , size_ { static_cast<int>(input.editor.documentWidth()),
              static_cast<int>(input.editor.documentHeight()) }
        , route_(input.elevatorRoutePreview)
    {
        using Kind = PuzzleEditor::MoveObject::Kind;
        if (const auto& move = input.editor.pendingMove()) {
            // An edge move leaves the contents of its cell in place.
            if (move->kind == Kind::Tile && !tileTypeIsFence(move->tile)) movedCell = move->source;
            if (move->kind == Kind::PuzzleSelector) movedSelector = move->selectorId;
        }
    }

    [[nodiscard]] TileType tileAt(GridPosition3 cell) const { return tileIn(definition, cell); }
    [[nodiscard]] bool layerShown(int z) const { return !layerLocked || z == activeLayer; }
    // In its columns and rows, on any layer.
    [[nodiscard]] bool covers(GridPosition3 cell) const
    {
        return cell.x >= 0 && cell.y >= 0 && cell.x < size_.x && cell.y < size_.y;
    }

    [[nodiscard]] std::span<const int> elevatorStops(const Puzzle::Elevator& elevator) const
    {
        return route_ && route_->cell == elevator.cell ? route_->levels : elevator.levels;
    }

    template <typename Visitor>
    void forEachShownCell(Visitor visit) const
    {
        GridPosition3 cell;
        for (cell.z = 0; cell.z < layerCount; ++cell.z) {
            if (!layerShown(cell.z)) continue;
            for (cell.y = 0; cell.y < size_.y; ++cell.y) {
                for (cell.x = 0; cell.x < size_.x; ++cell.x) visit(std::as_const(cell));
            }
        }
    }

    // Every tile, of whichever layers are shown.
    template <typename Visitor>
    void forEachTile(Visitor visit) const
    {
        for (const auto& layer : definition.layers) {
            for (const std::string& row : layer) {
                for (const char encoded : row) visit(charToTileType(encoded).value_or(TileType::Air));
            }
        }
    }

    const Definition& definition;
    const int layerCount;
    const int activeLayer;
    const bool layerLocked;
    // What a move under way has picked up.
    std::optional<GridPosition3> movedCell;
    std::optional<uint32_t> movedSelector;

private:
    GridPosition size_;
    std::optional<Input::ElevatorRoutePreview> route_;
};

// ------------------------------------------------------------ The debug view

// The document's links, routes and sight lines, drawn over it.
class EditorDebugView {
public:
    EditorDebugView(const Input& input, const EditedBoard& board, RenderFrameData& frame, FrameArena* arena)
        : input_(input), board_(board), frame_(frame)
    {
        frame.occludedPieces = RenderFrameData::OccludedPieces::Highlighted;
        if (arena) {
            frame.debugItemOutlines = { *arena, RenderFrameData::tileCapacity };
            frame.debugItemLinks = { *arena, RenderFrameData::debugItemLinkCapacity };
            frame.debugItemLabels = { *arena, RenderFrameData::tileCapacity };
        }
    }

    void append()
    {
        for (const auto& group : input_.editor.linkGroupsView()) {
            appendDeviceLinks(group);
            appendObjectLinks(group);
        }
        for (const auto& elevator : board_.definition.elevators) appendElevatorRoute(elevator);
        const auto& routes = input_.editor.minecartRoutesView();
        for (std::size_t cart = 0; cart < board_.definition.minecarts.size(); ++cart) {
            appendMinecartRoute(board_.definition.minecarts[cart], routes[cart]);
        }
        board_.forEachShownCell([&](GridPosition3 cell) {
            if (visible(cell)) appendCell(cell);
        });
        for (const auto& selector : board_.definition.selectors) {
            if (board_.movedSelector != selector.id &&
                !contains(frame_.debugItemLabels, selector.cell, &RenderFrameData::DebugItemLabel::cell)) {
                label(selector.cell, center(selector.cell, 1.0f));
            }
        }
    }

private:
    using Link = RenderFrameData::DebugItemLink;
    using LinkGroup = PuzzleEditor::LinkGroup;

    [[nodiscard]] bool visible(GridPosition3 cell) const
    {
        return board_.layerShown(cell.z) && board_.movedCell != cell;
    }

    [[nodiscard]] static Vec3 center(GridPosition3 cell, float height)
    {
        return toVec3(cell) + Vec3 { 0.5f, 0.5f, height };
    }

    // The middle of a tile's top.
    [[nodiscard]] static Vec3 anchor(const RenderTile& tile)
    {
        return { tile.position.x + tile.size.x * 0.5f, tile.position.y + tile.size.y * 0.5f,
            tile.baseElevation + tile.height };
    }

    // The tile in a cell, or the plate under it, as a flat shape in `color`.
    [[nodiscard]] RenderTile visualFor(GridPosition3 cell, Vec3 color, bool plate = false) const
    {
        const Definition& board = board_.definition;
        const TileType top = board_.tileAt(cell);
        const TileType type = plate ? plateIn(board, cell).value_or(top) : top;
        auto tile = tileVisual(type, cell, input_.manifest, input_.settings);
        // Procedural gates need a unit-height debug proxy instead of
        // tileVisual's flat fallback.
        if (tileTypeIsGate(type) || type == TileType::MinecartGate) {
            tile.position = toVec2(cell);
            tile.size = { 1.0f, 1.0f };
            tile.baseElevation = static_cast<float>(cell.z);
            tile.height = 1.0f;
            tile.model = cubeModel;
        }
        // Match the cart's authored orientation on its underlying rail.
        if (tileTypeIsMinecart(type)) {
            tile.modelRotationQuarterTurns = tileTypeQuarterTurns(
                plateIn(board, cell).value_or(TileType::Air)).value_or(0);
        }
        if (!plate) applyAuthoredTileRotation(tile, input_.editor.tileRotationQuarterTurns(cell));
        tile.color = toVec4(color, 1.0f);
        tile.pickable = false;
        tile.showGrid = false;
        tile.affectsCameraFit = false;
        return tile;
    }

    void label(GridPosition3 cell, Vec3 position)
    {
        if (visible(cell) && frame_.debugItemLabels.size() < RenderFrameData::tileCapacity) {
            frame_.debugItemLabels.push_back({ position, cell });
        }
    }

    void outline(const RenderTile& tile)
    {
        if (visible(tile.cell) && frame_.debugItemOutlines.size() < RenderFrameData::tileCapacity &&
            std::ranges::none_of(frame_.debugItemOutlines, [&](const RenderTile& existing) {
                return existing.cell == tile.cell && existing.model == tile.model;
            })) {
            frame_.debugItemOutlines.push_back(tile);
        }
    }

    void line(GridPosition3 fromCell, GridPosition3 toCell, Vec3 from, Vec3 to, Vec3 color, Link::Style style)
    {
        if (visible(fromCell) && visible(toCell) &&
            frame_.debugItemLinks.size() < RenderFrameData::debugItemLinkCapacity) {
            frame_.debugItemLinks.push_back({ from, to, toVec4(color, 1.0f), style });
        }
    }

    void connect(const RenderTile& from, const RenderTile& to)
    {
        if (from.cell != to.cell) {
            line(from.cell, to.cell, anchor(from), anchor(to), xyz(from.color), Link::Style::Dots);
        }
    }

    // These are the editor's 8-bit color groups, including unsaved edits.
    // Explicit device pressurePlates lists are rebuilt only when saving.
    void appendDeviceLinks(const LinkGroup& group)
    {
        if (!group.hasDevice() || group.pressurePlates.empty()) return;
        for (const GridPosition3 plate : group.pressurePlates) {
            outline(visualFor(plate, group.color, true));
        }
        const auto devices = [&](const std::vector<GridPosition3>& cells, bool plate) {
            for (const GridPosition3 cell : cells) {
                const auto device = visualFor(cell, group.color, plate);
                outline(device);
                for (const GridPosition3 source : group.pressurePlates) {
                    connect(visualFor(source, group.color, true), device);
                }
            }
        };
        devices(group.gates, false);
        devices(group.rotators, true);
        devices(group.lockPlates, true);
        devices(group.pistons, false);
        devices(group.minecarts, false);
    }

    void appendObjectLinks(const LinkGroup& group)
    {
        // Movable groups synchronize together; a star keeps large groups
        // readable without inventing pressure-plate links to the objects.
        const auto star = [&](const std::vector<GridPosition3>& cells) {
            const auto first = visualFor(cells.front(), group.color);
            for (const GridPosition3 cell : cells) {
                const auto object = visualFor(cell, group.color);
                outline(object);
                connect(first, object);
            }
        };
        if (group.objects.size() > 1) star(group.objects);
        if (group.portals.size() == 2) star(group.portals);
    }

    void appendElevatorRoute(const Puzzle::Elevator& elevator)
    {
        const auto levels = board_.elevatorStops(elevator);
        if (!visible(elevator.cell) || levels.size() < 2) return;
        const auto platform = visualFor(elevator.cell, elevator.color, true);
        outline(platform);
        const auto cellOn = [&](int layer) {
            return GridPosition3 { elevator.cell.x, elevator.cell.y, layer };
        };
        const auto point = [&](int layer) {
            return anchor(platform) + Vec3 { 0.0f, 0.0f, static_cast<float>(layer - elevator.cell.z) };
        };
        for (std::size_t index = 1; index < levels.size(); ++index) {
            const int from = levels[index - 1];
            const int to = levels[index];
            line(cellOn(from), cellOn(to), point(from), point(to), elevator.color,
                Link::Style::BidirectionalArrows);
        }
        for (const int layer : levels) {
            line(cellOn(layer), cellOn(layer), point(layer), point(layer), elevator.color, Link::Style::Stop);
        }
    }

    void appendMinecartRoute(const Puzzle::Minecart& cart, const std::optional<Puzzle::MinecartRoute>& route)
    {
        if (!visible(cart.cell)) return;
        const auto platform = visualFor(cart.cell, cart.color);
        outline(platform);
        if (!route) return;
        const float top = anchor(platform).z;
        const auto connectCells = [&](GridPosition3 from, GridPosition3 to, Link::Style style) {
            const auto point = [&](GridPosition3 cell) {
                return Vec3 { static_cast<float>(cell.x) + 0.5f, static_cast<float>(cell.y) + 0.5f, top };
            };
            line(from, to, point(from), point(to), cart.color, style);
        };
        if (route->stops.size() > 1) {
            // A shuttle never travels beyond its last stop, even when
            // connected rail continues farther. Loops use the whole track.
            const std::size_t count = route->loop ? route->cells.size() : route->stopCellIndices.back() + 1;
            const auto style = route->loop ? Link::Style::Arrows : Link::Style::BidirectionalArrows;
            for (std::size_t index = 1; index < count; ++index) {
                connectCells(route->cells[index - 1], route->cells[index], style);
            }
            if (route->loop) connectCells(route->cells.back(), route->cells.front(), style);
        }
        for (const GridPosition3 stop : route->stops) connectCells(stop, stop, Link::Style::Stop);
    }

    // The label, sight line and direction arrow of one cell.
    void appendCell(GridPosition3 cell)
    {
        const TileType type = board_.tileAt(cell);
        const TileType plate = plateIn(board_.definition, cell).value_or(type);
        const auto linkColor = input_.editor.objectLinkColorAt(cell);
        if (const auto direction = rules::turretDirectionForTile(type)) {
            appendSightline(cell, *direction, linkColor.value_or(Vec3 { 1.0f, 0.25f, 0.12f }));
        }
        const auto configurable = [](TileType tile) {
            return tileTypeIsSignalSource(tile) || tileTypeIsGate(tile) || tileTypeIsPiston(tile) ||
                tileTypeIsRotator(tile) || tile == TileType::LockPlate ||
                tile == TileType::Elevator || tile == TileType::Minecart ||
                tileTypeIsPortal(tile) || tileTypeIsLectern(tile) ||
                tile == TileType::MinecartGate || tileTypeIsTurret(tile);
        };
        if (configurable(type) || configurable(plate) || linkColor) {
            // One label per authored cell, even when a configurable plate is
            // covered. Lift it to the visible occupant's top.
            label(cell, anchor(visualFor(cell, { 1.0f, 1.0f, 1.0f })));
        }
        if (const auto direction = rules::conveyorDirectionForTile(plate)) {
            const Vec2 along = toVec2(rules::directionOffset(*direction)) * 0.38f;
            const Vec3 delta { along.x, along.y, 0.0f };
            const Vec3 from = center(cell, config::surfaceEntityHeight);
            line(cell, cell, from - delta, from + delta, { 0.22f, 0.70f, 1.0f }, Link::Style::Arrows);
        }
    }

    void appendSightline(GridPosition3 turret, MoveDirection direction, Vec3 color)
    {
        outline(visualFor(turret, color));
        const auto point = [](GridPosition3 cell, GridPosition3 edge) {
            return center(cell, config::turretMuzzleElevation) +
                Vec3 { static_cast<float>(edge.x), static_cast<float>(edge.y),
                    static_cast<float>(edge.z) } * 0.5f;
        };
        const Vec2 muzzle = toVec2(rules::directionOffset(direction)) * config::turretMuzzleForwardOffset;
        bool atMuzzle = true;
        rules::traceTurretRayWithSegments(turret, direction, std::nullopt,
            [this](GridPosition3 cell) { return rayCell(cell); },
            [this](GridPosition3 cell, rules::LightDirection ray) {
                return portalCrossing(cell, xy(ray.offset));
            },
            [this](GridPosition3 cell, rules::LightDirection ray) {
                return rules::turnedByMirror(occupied(cell) ? board_.tileAt(cell) : TileType::Air, ray);
            },
            [&](const rules::TurretRaySegment& ray) {
                Vec3 from = point(ray.from, ray.fromEdge);
                if (std::exchange(atMuzzle, false)) {
                    from += Vec3 { muzzle.x, muzzle.y, 0.0f };
                }
                line(ray.from, ray.to, from, point(ray.to, ray.toEdge), color, Link::Style::Sightline);
            });
    }

    [[nodiscard]] bool occupied(GridPosition3 cell) const
    {
        return board_.movedCell != cell && tileTypeOccupiesBoardCell(board_.tileAt(cell));
    }

    // How the board a player would start on lets a ray through.
    [[nodiscard]] rules::TurretRayCell rayCell(GridPosition3 cell) const
    {
        using RayCell = rules::TurretRayCell;
        if (!board_.covers(cell) || cell.z < 0 || cell.z >= board_.layerCount) return RayCell::Blocked;
        if (occupied(cell)) return RayCell::Occupied;
        const TileType type = board_.tileAt(cell);
        if (tileTypeIsGate(type)) {
            const auto* gate = findIn(board_.definition.gates, cell, &Puzzle::Gate::cell);
            return gate && startsOpen(*gate) ? RayCell::Open : RayCell::Blocked;
        }
        return type == TileType::Minecart || tileTypeAllowsEntity(type) ? RayCell::Open : RayCell::Blocked;
    }

    [[nodiscard]] bool startsOpen(const Puzzle::Gate& gate) const
    {
        bool engaged = true;
        if (gate.enemyGate) {
            board_.forEachTile([&](TileType tile) {
                engaged &= tile != TileType::Enemy && !tileTypeIsTurret(tile);
            });
        } else {
            bool hasPlate = false;
            for (const auto& plate : board_.definition.linkColors) {
                if (!linkColors::same(plate.color, gate.color)) continue;
                hasPlate = true;
                engaged &= occupied(plate.cell);
            }
            engaged &= hasPlate;
        }
        return engaged != gate.startOpen;
    }

    [[nodiscard]] std::optional<Puzzle::PortalCrossing> portalCrossing(
        GridPosition3 cell, GridPosition incoming) const
    {
        const Definition& board = board_.definition;
        const TileType entrance = plateIn(board, cell).value_or(TileType::Air);
        if (!tileTypeIsPortal(entrance) || portalEdgeOffset(entrance) != incoming) return std::nullopt;
        for (const auto& group : input_.editor.linkGroupsView()) {
            if (group.portals.size() != 2 || !contains(group.portals, cell)) continue;
            const GridPosition3 exit = group.portals[group.portals[0] == cell ? 1 : 0];
            const TileType portal = plateIn(board, exit).value_or(TileType::Air);
            if (!tileTypeIsPortal(portal) || board_.movedCell == exit) return std::nullopt;
            return Puzzle::crossingInto(exit, portal, incoming);
        }
        return std::nullopt;
    }

    const Input& input_;
    const EditedBoard& board_;
    RenderFrameData& frame_;
};

// ----------------------------------------------------------------- The frame

// How the editor shows one tile.
struct TilePlacement {
    // What a tool would leave here.
    bool preview = false;
    // Stands in for a tile that a preview replaces: picked, not drawn.
    bool pickOnly = false;
    // Instead of the authored rotation.
    std::optional<uint32_t> quarterTurns {};
};

class EditorFrameBuild {
public:
    EditorFrameBuild(const Input& input, FrameArena* arena)
        : input_(input)
        , arena_(arena)
        , board_(input)
        , drawnBoard_ {
            .definition = board_.definition,
            .screen = input.overworldScreen,
            .character = input.editor.character(),
            .beamsPowered = beamsPowered(board_.definition),
            .edited = true,
        }
    {
        if (input.deleting && input.hoverCell && !input.resizePreview) {
            erasedFence_ = input.editor.fenceToErase(*input.hoverCell);
        }
        const auto& move = input.editor.pendingMove();
        previewTile_ = input.deleting ? TileType::Air
            : input.editorPreviewTile ? *input.editorPreviewTile
            : move && move->kind == PuzzleEditor::MoveObject::Kind::Tile
            ? move->tile : input.editor.selectedTile();
        if (tileTypeIsWaterStream(previewTile_) && hoverTakes(previewTile_) &&
            input.hoverCell != board_.movedCell) {
            hoveredStream_ = input.hoverCell;
        }
    }

    [[nodiscard]] RenderFrameData build()
    {
        RenderFrameData frame = initializeFrame();
        for (const auto& neighbor : input_.overworldNeighbors) {
            if (neighbor.definition) appendNeighbor(frame, neighbor);
        }
        appendDocument(frame);
        if (input_.showDebugView) {
            EditorDebugView(input_, board_, frame, arena_).append();
        }
        if (input_.resizePreview) {
            appendResizeFill(frame);
        } else {
            appendPreviews(frame);
        }
        frameCamera(frame);
        scrollBelts(frame, input_.manifest, input_.conveyorBeltScrollOffset);
        markSupportedGround(frame, lowestTerrainLayer(), [&](GridPosition3 cell) {
            const auto* neighbor = neighborAt(cell);
            return board_.movedCell != cell && groundTileBottomSupport(neighbor
                ? tileIn(*neighbor->definition, cell - neighbor->origin) : board_.tileAt(cell));
        });
        paintGround(frame);
        processFrameGround(frame, input_.manifest, input_.settings, arena_, input_.groundGeometryCache);
        if (input_.resizePreview) {
            tintResizeTiles(frame);
        }
        if (input_.ambientLife) {
            appendAmbientLife(frame, input_.manifest, input_.settings);
        }
        appendEffectLights(frame, input_.settings);
        return frame;
    }

private:
    // A board in the frame: the document, or an overworld screen beside it.
    // The cells of its definition count from its origin.
    struct Board {
        const Definition& definition;
        std::optional<OverworldScreenId> screen;
        GridPosition origin {};
        CharacterType character = CharacterType::Rogue;
        bool beamsPowered = true;
        bool edited = false;
    };

    // ------------------------------------------------------------- Lookups

    // Of the document and the screens around it, which play as one board.
    [[nodiscard]] int lowestTerrainLayer() const
    {
        const auto lowestOf = [](const Puzzle::Definition& board, int width, int height) {
            return renderFrameParts::lowestTerrainLayer(
                { width, height, static_cast<int>(board.layers.size()) },
                [&](GridPosition3 cell) { return tileIn(board, cell); });
        };
        int lowest = lowestOf(board_.definition, static_cast<int>(input_.editor.documentWidth()),
            static_cast<int>(input_.editor.documentHeight()));
        for (const auto& neighbor : input_.overworldNeighbors) {
            if (!neighbor.definition) continue;
            lowest = std::min(lowest, lowestOf(*neighbor.definition,
                static_cast<int>(neighbor.width), static_cast<int>(neighbor.height)));
        }
        return lowest;
    }

    [[nodiscard]] const Input::OverworldNeighbor* neighborAt(GridPosition3 cell) const
    {
        const auto found = std::ranges::find_if(input_.overworldNeighbors, [&](const auto& neighbor) {
            return neighbor.definition && neighbor.contains(cell);
        });
        return found == input_.overworldNeighbors.end() ? nullptr : &*found;
    }

    [[nodiscard]] Vec3 previewLinkColor(Vec3 authored, LinkColorKind kind, uint32_t scope = 0) const
    {
        const auto& preview = input_.linkColorPreview;
        return preview && preview->kind == kind && preview->portalScope == scope &&
                linkColors::same(authored, preview->original)
            ? preview->color : authored;
    }

    [[nodiscard]] Vec3 previewPortalColor(
        const Puzzle::Portal& portal, std::optional<OverworldScreenId> screen) const
    {
        const auto& preview = input_.linkColorPreview;
        if (preview && preview->kind == LinkColorKind::Portal) {
            if (preview->overworldPortalPair != 0) {
                return portal.overworldPair == preview->overworldPortalPair ? preview->color : portal.color;
            }
            if (preview->overworldPortalScreen &&
                (portal.overworldPair != 0 || screen != preview->overworldPortalScreen)) {
                return portal.color;
            }
        }
        return previewLinkColor(portal.color, LinkColorKind::Portal, portal.scope);
    }

    // The link color of the device in `cell`, or that of a new one.
    template <typename Device>
    [[nodiscard]] Vec4 deviceColor(
        const Board& board, const std::vector<Device>& devices, GridPosition3 cell) const
    {
        const Device* const device = findIn(devices, cell, &Device::cell);
        return toVec4(!device ? Device {}.color
            : board.edited ? previewLinkColor(device->color, LinkColorKind::Device) : device->color, 1.0f);
    }

    [[nodiscard]] uint32_t authoredTurns(const Board& board, GridPosition3 cell, bool preview) const
    {
        if (!board.edited) {
            const auto* rotation = findIn(board.definition.tileRotations, cell, &Puzzle::TileRotation::cell);
            return rotation ? rotation->quarterTurns : 0U;
        }
        return preview && !board_.movedCell && !input_.deleting
            ? input_.editor.selectedTileQuarterTurns()
            : input_.editor.tileRotationQuarterTurns(preview ? board_.movedCell.value_or(cell) : cell);
    }

    [[nodiscard]] TileType previewWaterTileAt(GridPosition3 cell) const
    {
        if (hoveredStream_ == cell) return previewTile_;
        const TileType tile = board_.tileAt(cell);
        // Moving a stream removes its current, while retaining the water.
        return board_.movedCell == cell && tileTypeIsWaterStream(tile) ? TileType::Water : tile;
    }

    // What borders a water surface on any side, off the board as well.
    [[nodiscard]] TileType waterNeighborAt(GridPosition3 cell) const
    {
        if (!board_.layerShown(cell.z)) return TileType::Air;
        if (board_.covers(cell)) return board_.tileAt(cell);
        if (const auto* neighbor = neighborAt(cell)) {
            return tileIn(*neighbor->definition, cell - neighbor->origin);
        }
        return board_.definition.waterLayer == static_cast<uint32_t>(cell.z)
            ? TileType::Water : TileType::Air;
    }

    // Whether the hovered cell would take `tile` from the current tool.
    [[nodiscard]] bool hoverTakes(TileType tile) const
    {
        const bool placingTiles = !board_.movedSelector &&
            (input_.editor.tool() == PuzzleEditor::Tool::Tiles ||
                input_.deleting || input_.editorPreviewTile || board_.movedCell);
        if (!placingTiles || !input_.hoverCell) return false;
        const GridPosition3 cell = *input_.hoverCell;
        if (cell.z < 0 || !board_.layerShown(cell.z)) return false;
        if (input_.allowOverworldScreenExpansion && !board_.covers(cell)) return true;
        const bool onBoardOrBorder = cell.x >= -1 && cell.y >= -1 &&
            cell.x <= static_cast<int>(input_.editor.documentWidth()) &&
            cell.y <= static_cast<int>(input_.editor.documentHeight());
        return onBoardOrBorder && (input_.deleting || tile == TileType::Air ||
            input_.editor.canPlaceWaterTile(cell, tile));
    }

    // -------------------------------------------------------- Resizing a board

    [[nodiscard]] bool removedByResize(GridPosition3 cell) const
    {
        return input_.resizePreview && !input_.resizePreview->contains(cell);
    }

    // The present board and the resized one together.
    [[nodiscard]] BoardResize resizeFootprint(const RenderFrameData& frame) const
    {
        const BoardResize& board = *input_.resizePreview;
        const GridPosition origin { std::min(board.origin.x, 0), std::min(board.origin.y, 0) };
        return { origin,
            { std::max(static_cast<int>(frame.boardWidth), board.origin.x + board.size.x) - origin.x,
              std::max(static_cast<int>(frame.boardHeight), board.origin.y + board.size.y) - origin.y } };
    }

    void appendResizeFill(RenderFrameData& frame) const
    {
        const BoardResize& board = *input_.resizePreview;
        const auto waterLayer = board_.definition.waterLayer;
        for (int y = board.origin.y; y < board.origin.y + board.size.y; ++y) {
            for (int x = board.origin.x; x < board.origin.x + board.size.x; ++x) {
                if (board_.covers({ x, y, 0 })) continue;
                frame.tiles.push_back(tileVisual(TileType::Ground, { x, y, 0 },
                    input_.manifest, input_.settings));
                // Resize fills upper layers with air, which an authored
                // water layer treats as water in both editor and gameplay.
                if (!waterLayer || *waterLayer == 0 ||
                    std::cmp_greater_equal(*waterLayer, board_.layerCount)) {
                    continue;
                }
                const GridPosition3 cell { x, y, static_cast<int>(*waterLayer) };
                if (auto* const water = appendWaterSurface(frame, cell, toVec2(cell))) {
                    water->isResizePreview = true;
                    water->pickable = false;
                    water->color = resizeAddedColor;
                }
            }
        }
    }

    void tintResizeTiles(RenderFrameData& frame) const
    {
        for (RenderTile& tile : frame.tiles) {
            if (tile.pickOnly || tile.editorDecorationIndex) continue;
            const bool removed = removedByResize(tile.cell);
            if (!removed && board_.covers(tile.cell)) continue;
            tile.isResizePreview = true;
            const bool energy = tile.effect == RenderSurfaceEffect::GateEnergy ||
                tile.effect == RenderSurfaceEffect::EnemyGateEnergy;
            tile.color = energy ? toVec4(xyz(resizeRemovedColor), resizeRemovedColor.w * tile.color.w)
                : removed ? resizeRemovedColor : resizeAddedColor;
            tile.pickable = false;
            tile.showGrid = tile.showGrid && tile.groundTop;
            tile.affectsCameraFit = false;
            tile.interactionOutline = false;
            tile.facetedInteractionOutline = false;
            tile.blurBehind = false;
        }
    }

    // ---------------------------------------------------- The tiles of a board

    [[nodiscard]] static RenderTile pickVolume(GridPosition3 cell, float elevation, float height = 0.0f)
    {
        return {
            .cell = cell,
            .position = toVec2(cell),
            .baseElevation = elevation,
            .height = height,
            .pickOnly = true,
            .showGrid = false,
        };
    }

    // Pick the visible top of the edited cell. Picking its lower plane
    // introduces perspective parallax against a block preview.
    static void appendPickCell(RenderFrameData& frame, GridPosition3 cell, bool affectsCameraFit = false)
    {
        RenderTile volume = pickVolume(cell, static_cast<float>(cell.z) + 1.0f);
        volume.affectsCameraFit = affectsCameraFit;
        frame.tiles.push_back(volume);
    }

    // Draws `tile` in `local`, a cell of the board's definition.
    void appendTile(RenderFrameData& frame, const Board& board, GridPosition3 local,
        TileType tile, const TilePlacement& placement = {}) const
    {
        if (tile == TileType::Air) return;
        const uint32_t turns = placement.quarterTurns
            ? *placement.quarterTurns : authoredTurns(board, local, placement.preview);
        if (tileTypeIsWater(tile)) {
            appendWaterTile(frame, board, local, tile, placement);
        } else if (tile == TileType::Ladder) {
            appendLadderTile(frame, board, local, placement, turns);
        } else if (tile == TileType::MinecartGate) {
            appendMinecartGateTile(frame, board, local, placement, turns);
        } else if (tileTypeIsGate(tile)) {
            appendGateTile(frame, board, local, tile, placement);
        } else {
            appendModelTile(frame, board, local, tile, placement, turns);
        }
    }

    void appendWaterTile(RenderFrameData& frame, const Board& board, GridPosition3 local,
        TileType tile, const TilePlacement& placement) const
    {
        const GridPosition3 cell = local + board.origin;
        if (placement.pickOnly) {
            RenderTile volume = pickVolume(
                cell, static_cast<float>(cell.z) + 1.0f - config::waterDepthBelowGround);
            volume.affectsCameraFit = false;
            frame.tiles.push_back(volume);
            return;
        }
        auto* const water = appendWaterCell(frame, cell,
            [&](GridPosition3 at) {
                return tileTypeBanksWater(tileIn(board.definition, at - board.origin));
            },
            [&](GridPosition3 at) {
                return at == cell ? tile
                    : board.edited ? previewWaterTileAt(at) : tileIn(board.definition, at - board.origin);
            });
        if (!water) return;
        water->pickable = board.edited;
        if (board.edited && removedByResize(cell)) {
            water->isResizePreview = true;
            water->color = resizeRemovedColor;
            water->pickable = false;
        }
        if (placement.preview) {
            water->isEditorPreview = true;
            // A stream replaces the water surface, so it can remain flush
            // with the surrounding shader instead of floating above it.
            if (!tileTypeIsWaterStream(tile)) water->elevation += 0.02f;
            appendWaterCellEdges(frame, *water, [this](GridPosition3 at) { return waterNeighborAt(at); });
        }
    }

    void appendLadderTile(RenderFrameData& frame, const Board& board, GridPosition3 local,
        const TilePlacement& placement, uint32_t turns) const
    {
        const GridPosition3 cell = local + board.origin;
        if (placement.pickOnly) {
            appendPickCell(frame, cell);
            return;
        }
        const std::size_t first = frame.tiles.size();
        appendLadderSegmentsForCell(frame, cell, [&](GridPosition3 at) {
            return at == cell ? TileType::Ladder : tileIn(board.definition, at - board.origin);
        }, input_.manifest, placement.preview);
        for (std::size_t index = first; index < frame.tiles.size(); ++index) {
            RenderTile& segment = frame.tiles[index];
            applyAuthoredTileRotation(segment, turns);
            if (!board.edited) {
                segment.pickable = false;
                segment.affectsCameraFit = false;
            }
        }
    }

    void appendMinecartGateTile(RenderFrameData& frame, const Board& board, GridPosition3 local,
        const TilePlacement& placement, uint32_t turns) const
    {
        const GridPosition3 cell = local + board.origin;
        if (placement.pickOnly) {
            frame.tiles.push_back(pickVolume(cell, static_cast<float>(cell.z), 1.0f));
            return;
        }
        // A brush can hover over the bare rail it would stand on.
        TileType rail = plateIn(board.definition, local).value_or(TileType::Air);
        if (!tileTypeIsRail(rail)) rail = tileIn(board.definition, local);
        appendMinecartGateVisual(frame, cell, rail, 0.0f,
            placement.preview ? previewOpacity : 1.0f, board.edited, turns, placement.preview);
    }

    void appendGateTile(RenderFrameData& frame, const Board& board, GridPosition3 local,
        TileType tile, const TilePlacement& placement) const
    {
        Puzzle::Gate gate { .cell = local + board.origin, .enemyGate = tile == TileType::EnemyGate };
        if (const auto* authored = findIn(board.definition.gates, local, &Puzzle::Gate::cell)) {
            gate.color = board.edited
                ? previewLinkColor(authored->color, LinkColorKind::Device) : authored->color;
            gate.startOpen = authored->startOpen;
            gate.enemyGate = authored->enemyGate;
        }
        if (!placement.pickOnly) {
            const std::size_t firstParticle = frame.particles.size();
            // A start-open gate is drawn faded: it is empty space until its
            // plates are pressed.
            appendGateEffect(frame, gate, input_.manifest,
                (placement.preview ? previewOpacity : 1.0f) *
                    (gate.startOpen ? config::gateStartOpenEditorOpacity : 1.0f),
                input_.worldAnimationTimeSeconds);
            if (board.edited && removedByResize(gate.cell)) {
                frame.particles.erase(frame.particles.begin() + firstParticle, frame.particles.end());
            }
        }
        if (board.edited) {
            RenderTile volume = pickVolume(gate.cell, static_cast<float>(gate.cell.z), 1.0f);
            volume.isEditorPreview = placement.preview;
            frame.tiles.push_back(volume);
        }
    }

    // What the board's records add to the look of a tile type.
    void applyRecords(RenderTile& visual, const Board& board, GridPosition3 cell,
        TileType tile, bool preview) const
    {
        const Definition& definition = board.definition;
        if (tileTypeIsBeamEmitter(tile)) {
            visual.model = beamEmitterModel(input_.manifest, tile, board.beamsPowered);
        } else if (tile == TileType::GemReceiver) {
            visual.model = gemReceiverModel(input_.manifest,
                !preview && tileIn(definition, cell) == TileType::Gem);
        } else if (tileTypeIsPlayerStart(tile)) {
            visual.model = input_.manifest.characterModel(characterForStartTile(tile, board.character));
        } else if (tileTypeIsRotator(tile)) {
            visual.color = deviceColor(board, definition.rotators, cell);
        } else if (tileTypeIsLockPlate(tile)) {
            visual.color = deviceColor(board, definition.lockPlates, cell);
        } else if (tileTypeIsPiston(tile)) {
            visual.color = deviceColor(board, definition.pistons, cell);
        } else if (tileTypeIsMinecart(tile)) {
            visual.color = deviceColor(board, definition.minecarts, cell);
            visual.modelRotationQuarterTurns = tileTypeQuarterTurns(
                plateIn(definition, cell).value_or(TileType::Air)).value_or(0);
        } else if (tileTypeIsElevator(tile)) {
            const auto* elevator = findIn(definition.elevators, cell, &Puzzle::Elevator::cell);
            visual.color = elevatorPlatformColor(
                elevator ? elevator->color : Puzzle::Elevator {}.color, 1.0f);
        } else if (tileTypeIsPortal(tile)) {
            if (const auto* portal = findIn(definition.portals, cell, &Puzzle::Portal::cell)) {
                visual.color = toVec4(previewPortalColor(*portal, board.screen), 1.0f);
            }
        } else if (tileTypeIsSignalSource(tile) && board.edited) {
            // In the editor a plate shows its own link color: the color is
            // the link (see PuzzleEditor::linkGroups).
            if (const auto* link = findIn(definition.linkColors, cell, &Puzzle::LinkColor::cell)) {
                visual.color = toVec4(previewLinkColor(link->color, LinkColorKind::Device), 1.0f);
            }
        }
    }

    void appendModelTile(RenderFrameData& frame, const Board& board, GridPosition3 local,
        TileType tile, const TilePlacement& placement, uint32_t turns) const
    {
        const GridPosition3 cell = local + board.origin;
        const float time = input_.worldAnimationTimeSeconds;
        const bool removed = board.edited && removedByResize(cell);
        // Shared with the thumbnail bake, so a palette icon cannot end up
        // looking different from the tile the editor draws.
        RenderTile visual = tileVisual(tile, cell, input_.manifest, input_.settings);
        applyRecords(visual, board, local, tile, placement.preview);
        applyAuthoredTileRotation(visual, turns);
        applyEditorLilyPadSupport(visual, tile,
            [&](GridPosition3 at) { return tileIn(board.definition, at - board.origin); }, time);
        if (placement.preview && tile != TileType::LilyPad) visual.baseElevation += 0.02f;
        if (tile == TileType::PressurePlate && tileTypeIsWater(tileIn(board.definition, local))) {
            visual.baseElevation += config::plateHeightAboveWaterBed;
        }
        aimEmitterVertically(visual, tile);
        visual.pickOnly = placement.pickOnly;
        visual.isEditorPreview = placement.preview;
        if (!board.edited) {
            visual.pickable = input_.pickOverworldPortals && tileTypeIsPortal(tile);
            visual.affectsCameraFit = false;
        }
        if (tileTypeIsPlayerStart(tile) || tile == TileType::Enemy) {
            playAnimation(visual, input_.animations, input_.manifest,
                tile == TileType::Enemy ? AnimationUse::EditorEnemyIdle : AnimationUse::EditorPlayerIdle, time);
        }
        if (tileTypeIsMovableObject(tile) && !placement.preview && !placement.pickOnly && !removed) {
            if (const auto* link = findIn(board.definition.objectLinks, local, &Puzzle::ObjectLink::cell)) {
                appendLinkedObjectAura(frame, visual,
                    board.edited ? previewLinkColor(link->color, LinkColorKind::Object) : link->color);
            }
        }
        if (tileTypeIsPortal(tile)) {
            // For a portal a resize removes, reuse the aperture volume as the
            // doorway's silhouette and omit the energy beams and particles
            // that extend past it.
            const bool silhouette = removed && !placement.pickOnly;
            visual.pickOnly |= silhouette;
            const std::size_t first = frame.tiles.size();
            appendPortalVisual(frame, visual, tile, time,
                input_.manifest.findTextureIdByName(config::turretGlowTextureName));
            if (silhouette && frame.tiles.size() > first) frame.tiles[first].pickOnly = false;
            return;
        }
        frame.tiles.push_back(visual);
        const auto character = wardrobeCharacterForTile(tile);
        if (character && !placement.pickOnly) {
            appendWardrobeMarker(frame, cell, *character, input_.manifest,
                input_.animations, AnimationUse::EditorPlayerIdle, time, placement.preview);
            RenderTile& marker = frame.tiles.back();
            applyAuthoredTileRotation(marker, turns);
            if (!board.edited) {
                marker.pickable = false;
                marker.affectsCameraFit = false;
            }
        }
    }

    // ------------------------------------------------- Neighbouring screens

    void appendNeighbor(RenderFrameData& frame, const Input::OverworldNeighbor& neighbor) const
    {
        const Definition& definition = *neighbor.definition;
        if (frame.groundSplatRegionCount < RenderFrameData::groundSplatRegionCapacity) {
            frame.groundSplatRegions[frame.groundSplatRegionCount++] = {
                .origin = neighbor.origin,
                .width = neighbor.width,
                .height = neighbor.height,
                .textures = overworldGroundSplatTextures(
                    input_.manifest, neighbor.screen, input_.useNumberedGroundMaps),
            };
        }
        const Board board {
            .definition = definition,
            .screen = neighbor.screen,
            .origin = neighbor.origin,
            .character = input_.editor.editingOverworld()
                ? CharacterType::Lorekeeper : definition.character.value_or(CharacterType::Rogue),
            .beamsPowered = beamsPowered(definition),
        };
        GridPosition3 cell;
        for (cell.z = 0; std::cmp_less(cell.z, definition.layers.size()); ++cell.z) {
            if (!board_.layerShown(cell.z)) continue;
            const auto& layer = definition.layers[static_cast<std::size_t>(cell.z)];
            for (cell.y = 0; std::cmp_less(cell.y, layer.size()); ++cell.y) {
                const std::string& row = layer[static_cast<std::size_t>(cell.y)];
                for (cell.x = 0; std::cmp_less(cell.x, row.size()); ++cell.x) {
                    appendTile(frame, board, cell, tileIn(definition, cell));
                    if (const auto* covered = findIn(definition.plates, cell, &Puzzle::Plate::cell)) {
                        appendTile(frame, board, cell, covered->tile, { .quarterTurns = 0U });
                    }
                }
            }
        }
        for (const auto& fence : definition.fences) {
            if (board_.layerShown(fence.cell.z)) {
                appendTile(frame, board, fence.cell, fence.tile, { .quarterTurns = 0U });
            }
        }
        appendDecorations(frame, definition.decorations, input_.manifest,
            { .visibleCell = &shownCell_, .origin = neighbor.origin });
        for (Puzzle::PuzzleSelector selector : definition.selectors) {
            if (!board_.layerShown(selector.cell.z)) continue;
            selector.cell = selector.cell + neighbor.origin;
            appendSelector(frame, selector, input_.manifest, input_.selectorState,
                false, input_.pickOverworldSelectors);
        }
    }

    // --------------------------------------------------------- The document

    // Cells around the board that a brush can extend it to.
    void appendExpansionPickCells(RenderFrameData& frame) const
    {
        if (frame.gridPickBorder == 0) return;
        const int z = board_.layerLocked ? board_.activeLayer : 0;
        const int width = static_cast<int>(frame.boardWidth);
        const int height = static_cast<int>(frame.boardHeight);
        for (int x = -1; x <= width; ++x) {
            appendPickCell(frame, { x, -1, z }, true);
            appendPickCell(frame, { x, height, z }, true);
        }
        for (int y = 0; y < height; ++y) {
            appendPickCell(frame, { -1, y, z }, true);
            appendPickCell(frame, { width, y, z }, true);
        }
    }

    [[nodiscard]] bool columnIsEmpty(GridPosition3 cell) const
    {
        for (cell.z = 0; cell.z < board_.layerCount; ++cell.z) {
            if (board_.tileAt(cell) != TileType::Air) return false;
        }
        return true;
    }

    void appendAuthoredCells(RenderFrameData& frame) const
    {
        const bool erasesTiles = input_.deleting && !input_.resizePreview &&
            !erasedFence_ && !tileTypeIsFence(input_.editor.selectedTile());
        const auto erased = erasesTiles ? input_.hoverCell : std::nullopt;
        board_.forEachShownCell([&](GridPosition3 cell) {
            const TileType tile = board_.tileAt(cell);
            if (tile == TileType::Air &&
                (board_.layerLocked || (cell.z == 0 && columnIsEmpty(cell)))) {
                appendPickCell(frame, cell);
                return;
            }
            appendTile(frame, drawnBoard_, cell, tile, {
                .pickOnly = erased == cell || board_.movedCell == cell ||
                    (hoveredStream_ == cell && tileTypeIsWater(tile)),
            });
            appendCoveredPlate(frame, cell);
            if (tileTypeIsElevator(tile)) appendElevatorStops(frame, cell);
        });
    }

    // The other stops of the elevator authored at `cell`, as dithered
    // platforms that cannot be picked, so the route reads in the editor.
    void appendElevatorStops(RenderFrameData& frame, GridPosition3 cell) const
    {
        const auto* elevator = findIn(board_.definition.elevators, cell, &Puzzle::Elevator::cell);
        if (!elevator) return;
        for (const int stop : board_.elevatorStops(*elevator)) {
            if (stop == cell.z) continue;
            RenderTile ghost = tileVisual(TileType::Elevator, { cell.x, cell.y, stop },
                input_.manifest, input_.settings);
            ghost.color = elevatorPlatformColor(elevator->color, 1.0f);
            ghost.isEditorPreview = true;
            ghost.pickable = false;
            ghost.showGrid = false;
            ghost.affectsCameraFit = false;
            ghost.interactionOutline = false;
            applyAuthoredTileRotation(ghost, input_.editor.tileRotationQuarterTurns(cell));
            frame.tiles.push_back(ghost);
        }
    }

    // A plate authored beneath a unit or mirror. It draws under its occupant
    // but never takes picks from it: hover, delete and move address the top.
    void appendCoveredPlate(RenderFrameData& frame, GridPosition3 cell) const
    {
        const auto* covered = findIn(board_.definition.plates, cell, &Puzzle::Plate::cell);
        if (!covered) return;
        const std::size_t first = frame.tiles.size();
        appendTile(frame, drawnBoard_, cell, covered->tile, { .quarterTurns = 0U });
        if (tileTypeIsElevator(covered->tile)) appendElevatorStops(frame, cell);
        for (std::size_t index = first; index < frame.tiles.size(); ++index) {
            frame.tiles[index].pickable = false;
        }
    }

    void appendFences(RenderFrameData& frame) const
    {
        const auto& move = input_.editor.pendingMove();
        for (const auto& fence : board_.definition.fences) {
            if (!board_.layerShown(fence.cell.z)) continue;
            auto visual = tileVisual(fence.tile, fence.cell, input_.manifest, input_.settings);
            visual.isEditorPreview = erasedFence_ == fence ||
                (move && move->source == fence.cell && move->tile == fence.tile);
            if (visual.isEditorPreview) {
                auto volume = visual;
                volume.isEditorPreview = false;
                volume.pickOnly = true;
                frame.tiles.push_back(volume);
            }
            frame.tiles.push_back(visual);
        }
    }

    // The sides of every water surface so far, and the sea around the board.
    void appendWaterSurroundings(RenderFrameData& frame) const
    {
        for (auto& water : frame.waterSurfaces) {
            appendWaterCellEdges(frame, water, [this](GridPosition3 cell) { return waterNeighborAt(cell); });
        }
        const auto waterLayer = board_.definition.waterLayer;
        if (waterLayer && board_.layerShown(static_cast<int>(*waterLayer))) {
            // Leave both board footprints available to the preview. An
            // exterior strip drawn across new ground can obscure the tint.
            const BoardResize inside = input_.resizePreview ? resizeFootprint(frame)
                : BoardResize { .size = { static_cast<int>(frame.boardWidth), static_cast<int>(frame.boardHeight) } };
            appendUnboundedWaterExterior(frame,
                static_cast<uint32_t>(inside.size.x), static_cast<uint32_t>(inside.size.y), *waterLayer,
                [this](GridPosition3 cell) { return tileTypeBanksWater(board_.tileAt(cell)); },
                inside.origin);
        }
        setWaterOffshoreDistances(frame, [this](GridPosition3 cell) {
            return tileTypeBanksWater(waterNeighborAt(cell));
        });
    }

    void appendDocument(RenderFrameData& frame) const
    {
        appendExpansionPickCells(frame);
        appendAuthoredCells(frame);
        appendFences(frame);
        appendWaterSurroundings(frame);
        appendDecorations(frame, board_.definition.decorations, input_.manifest, {
            .selected = input_.editor.decorationToolActive()
                ? input_.editor.selectedDecorationIndex() : std::nullopt,
            .hovered = input_.hoverDecoration,
            .pickFilter = input_.decorationPickFilter,
            .visibleCell = &shownCell_,
        });
        const auto moveSource = input_.selectingMoveSource && !tileTypeIsFence(input_.editor.selectedTile())
            ? input_.hoverCell : std::nullopt;
        for (const auto& selector : board_.definition.selectors) {
            if (board_.layerShown(selector.cell.z)) {
                appendSelector(frame, selector, input_.manifest, input_.selectorState,
                    board_.movedSelector == selector.id || moveSource == selector.cell, true);
            }
        }
    }

    // ------------------------------------------------- What a tool would do

    void appendTilePreview(RenderFrameData& frame) const
    {
        const GridPosition3 hovered = *input_.hoverCell;
        if (tileTypeIsFence(previewTile_)) {
            // Painting the same edge from either side is a no-op.
            const Puzzle::Fence fence { hovered, previewTile_ };
            if (!std::ranges::binary_search(
                    board_.definition.fences, fence.edgeKey(), {}, &Puzzle::Fence::edgeKey)) {
                appendTile(frame, drawnBoard_, hovered, previewTile_, { .preview = true, .quarterTurns = 0U });
            }
            return;
        }
        const bool erasingFences = erasedFence_ ||
            (input_.deleting && tileTypeIsFence(input_.editor.selectedTile()));
        if (!erasingFences && hovered != board_.movedCell) {
            // An eraser shows the tile it would take.
            appendTile(frame, drawnBoard_, hovered,
                previewTile_ == TileType::Air ? board_.tileAt(hovered) : previewTile_, { .preview = true });
        }
    }

    void appendDecorationPreviews(RenderFrameData& frame) const
    {
        const auto placed = input_.decorationPreviews
            ? std::vector<Puzzle::Decoration> {}
            : input_.editor.decorationPlacementPreviews(*input_.hoverCell);
        const auto previews = input_.decorationPreviews.value_or(placed);
        if (std::ranges::all_of(previews, [this](const auto& preview) {
                return input_.manifest.findModelIdByName(preview.model).has_value();
            })) {
            for (const auto& preview : previews) {
                frame.tiles.push_back(decorationVisual(preview, input_.manifest, true));
            }
        }
    }

    void appendPreviews(RenderFrameData& frame) const
    {
        if (board_.movedCell && board_.layerShown(board_.movedCell->z)) {
            appendTile(frame, drawnBoard_, *board_.movedCell, previewTile_, { .preview = true });
        }
        if (!input_.hoverCell) return;
        if (input_.previewOverworldSelector && !input_.deleting) {
            appendSelector(frame, { .cell = *input_.hoverCell }, input_.manifest, input_.selectorState, true);
        } else if (hoverTakes(previewTile_)) {
            appendTilePreview(frame);
        }
        if (board_.movedSelector) {
            const auto* source = findIn(
                board_.definition.selectors, *board_.movedSelector, &Puzzle::PuzzleSelector::id);
            if (source && source->cell != *input_.hoverCell) {
                Puzzle::PuzzleSelector moved = *source;
                moved.cell = *input_.hoverCell;
                appendSelector(frame, moved, input_.manifest, input_.selectorState, true);
            }
        }
        if (!input_.hoverDecoration) appendDecorationPreviews(frame);
    }

    // ----------------------------------------------------- The frame around it

    void paintGround(RenderFrameData& frame) const
    {
        const PuzzleEditor& editor = input_.editor;
        GroundPainter painter(frame, input_.manifest);
        painter.showColors(editor.showGroundAssignmentColors());
        painter.showPreviews(input_.groundMaskPreviews);
        // A brush shows the rock it would place, a carried tile its own.
        const GroundRock brushRock = board_.movedCell
            ? editor.groundRockAt(*board_.movedCell) : editor.selectedGroundRock();
        for (RenderTile& tile : frame.tiles) {
            if (tile.effect != RenderSurfaceEffect::GroundSplat) continue;
            const auto* neighbor = neighborAt(tile.cell);
            const Definition& definition = neighbor ? *neighbor->definition : board_.definition;
            painter.paint(tile, {
                .splats = definition.groundSplats,
                .paint = definition.groundPaint,
                .origin = neighbor ? neighbor->origin : GridPosition {},
                .screen = neighbor ? neighbor->screen : input_.overworldScreen.value_or(0),
            }, tile.isEditorPreview && !input_.deleting ? std::optional { brushRock } : std::nullopt);
        }
    }

    // The islands the board stands among. A screen of the overworld is edited
    // among its neighbours, as it is played: on the world's grid. A puzzle
    // shows the islands it would be saved with if whoever draws it worked
    // those out, and otherwise the ones it was last saved with.
    [[nodiscard]] std::optional<std::span<const BackgroundIsland>> backgroundIslands() const
    {
        if (input_.overworldScreen || input_.editor.editingOverworld()) return std::nullopt;
        if (input_.backgroundIslands) return input_.backgroundIslands;
        const auto& stored = board_.definition.backgroundIslands.islands;
        return stored ? std::span<const BackgroundIsland>(*stored) : std::span<const BackgroundIsland>();
    }

    [[nodiscard]] RenderFrameData initializeFrame() const
    {
        const Definition& document = board_.definition;
        const PresentationSettings& settings = input_.settings;
        RenderFrameData frame = arena_ ? RenderFrameData(*arena_) : RenderFrameData {};
        frame.viewMode = RenderViewMode::Isometric3D;
        frame.occludedPieces = RenderFrameData::OccludedPieces::Outlined;
        const CameraAngles angles = document.cameraAngles.value_or(CameraAngles {});
        frame.cameraPitchDegrees = angles.pitchDegrees;
        frame.cameraYawDegrees = angles.yawDegrees;
        frame.lighting = input_.lightingPreview
            ? settings.renderLighting(input_.lightingPreview)
            : settings.renderLighting(document.lighting, input_.moodLibrary);
        frame.lighting.weather = settings.renderWeather(document.weather);
        // Whoever picks a weather has to see it, also with weather turned off.
        if (input_.weatherPreview) frame.lighting.weather.board = input_.weatherPreview;
        applyLevelBackground(
            frame, document.levelType, document.islandBiome, backgroundIslands(), input_.manifest);
        frame.gridOverlay = settings.renderGridOverlay();
        frame.outputTransform = settings.renderOutputTransform();
        frame.waterRendering = settings.renderWater(
            input_.waterLookPreview ? input_.waterLookPreview : document.waterLook);
        frame.boardWidth = input_.editor.documentWidth();
        frame.boardHeight = input_.editor.documentHeight();
        frame.boardDepth = static_cast<uint32_t>(std::max(board_.layerCount, 1));
        // Ordinary puzzles can be expanded by painting the one-cell border.
        // Overworld component dimensions are fixed by layout.json, and a
        // border would make a displayed neighbor look editable.
        frame.gridPickBorder = input_.allowBoardExpansion &&
            !input_.editor.editingOverworld() && !input_.resizePreview ? 1U : 0U;
        frame.groundRockSideTexture = input_.manifest.findTextureIdByName(groundRockSideTextureName);
        // Previews the edited screen's own map, so what the brush paints is
        // what is on screen. A scratch document belongs to no screen and falls
        // back to the shared map.
        frame.groundSplat = input_.overworldScreen
            ? overworldGroundSplatTextures(
                  input_.manifest, *input_.overworldScreen, input_.useNumberedGroundMaps)
            : groundSplatTextures(
                  input_.manifest, input_.useNumberedGroundMaps ? input_.puzzleId : std::nullopt);
        frame.waterAnimationTimeSeconds = input_.worldAnimationTimeSeconds;
        frame.effectAnimationTimeSeconds = input_.worldAnimationTimeSeconds;
        frame.animationTransitionTimeSeconds = input_.animationTransitionTimeSeconds;
        frame.tiles.reserve(static_cast<std::size_t>(frame.boardWidth) * frame.boardHeight *
                document.layers.size() * 2 +
            document.decorations.size() + 2);
        return frame;
    }

    void frameCamera(RenderFrameData& frame) const
    {
        const Definition& document = board_.definition;
        const auto framed = document.zoom ? document.zoom : Puzzle::automaticZoom(document);
        const auto extent = framed ? RenderFrameBuilder::cameraExtent(*framed) : RenderFrameData::CameraExtent {};
        frame.cameraExtent = extent;
        if (framed) frame.waterGridBounds = waterGridBoundsFor(extent);
        if (input_.resizePreview) {
            const BoardResize both = resizeFootprint(frame);
            frame.cameraExtent = RenderFrameData::CameraExtent {
                .originX = both.origin.x - 1,
                .originY = both.origin.y - 1,
                .originZ = -1,
                .width = static_cast<uint32_t>(both.size.x) + 2,
                .height = static_cast<uint32_t>(both.size.y) + 2,
                .depth = frame.boardDepth + 2,
            };
        }
    }

    const Input& input_;
    FrameArena* const arena_;
    const EditedBoard board_;
    const Board drawnBoard_;
    // What decorations and other screens' pieces ask before they are drawn.
    const std::function<bool(GridPosition3)> shownCell_ =
        [this](GridPosition3 cell) { return board_.layerShown(cell.z); };
    std::optional<Puzzle::Fence> erasedFence_;
    // The tile the current tool would place; air for an eraser.
    TileType previewTile_ = TileType::Air;
    // Where the tool would place a stream, whose neighbours bend toward it.
    std::optional<GridPosition3> hoveredStream_;
};

} // namespace

RenderFrameData RenderFrameBuilder::buildEditor(const EditorInput& input)
{
    return EditorFrameBuild(input, nullptr).build();
}

RenderFrameData RenderFrameBuilder::buildEditor(const EditorInput& input, FrameArena& arena)
{
    return EditorFrameBuild(input, &arena).build();
}

} // namespace sokoban
