#include "engine/RenderFrameBuilder.hpp"

#include "engine/AmbientMotes.hpp"
#include "engine/EffectLights.hpp"
#include "engine/AnimationCatalog.hpp"
#include "engine/Beams.hpp"
#include "engine/GemVisuals.hpp"
#include "engine/CliffWallGeometry.hpp"
#include "engine/ElevatorVisuals.hpp"
#include "engine/GateEffect.hpp"
#include "engine/GroundGeometry.hpp"
#include "engine/GroundBodyGeometry.hpp"
#include "engine/GroundTileGeometry.hpp"
#include "engine/MinecartGateVisuals.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/PistonVisuals.hpp"
#include "engine/RenderFrameParts.hpp"
#include "engine/RotatorVisuals.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"
#include "engine/TurretRayTrace.hpp"
#include "engine/render/MirrorConfig.hpp"
#include "engine/render/RenderAssetRequirements.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/SelectorRenderConfig.hpp"
#include "engine/render/WaterGeometry.hpp"

#include "engine/RobotVisuals.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

// The editor frame, and `tileVisual`.
//
// Split out of RenderFrameBuilder.cpp, where it sat in a second anonymous
// namespace below the gameplay builder. It shares 22 helpers with gameplay;
// those are in RenderFrameParts.hpp. What is here is the part that is only the
// editor's: previews of the tile being placed, pick targets, hover and
// selection highlighting, and the neighbouring overworld screens.
//
// `tileVisual` is public and lives here because the editor is its only caller
// inside this pair - the other callers are the thumbnail bake and the palette.

namespace sokoban {

using namespace renderFrameParts;

namespace {

constexpr Vec4 resizeRemovedColor { 0.94f, 0.07f, 0.09f, 0.56f };
constexpr Vec4 resizeAddedColor { 0.05f, 0.33f, 0.98f, 0.56f };

bool authoredGemReceiversFilled(
    const Puzzle::LayerRows& layers, const std::vector<Puzzle::Plate>& covered)
{
    const char receiver = tileTypeToChar(TileType::GemReceiver);
    for (const auto& layer : layers) {
        for (const auto& row : layer) {
            if (row.find(receiver) != std::string::npos) return false;
        }
    }
    for (const auto& plate : covered) {
        if (plate.tile != TileType::GemReceiver) continue;
        const auto cell = plate.cell;
        if (cell.z < 0 || std::cmp_greater_equal(cell.z, layers.size()) ||
            cell.y < 0 || std::cmp_greater_equal(cell.y, layers[cell.z].size()) ||
            cell.x < 0 || std::cmp_greater_equal(cell.x, layers[cell.z][cell.y].size()) ||
            layers[cell.z][cell.y][cell.x] != tileTypeToChar(TileType::Gem)) return false;
    }
    return true;
}

class EditorFrameBuild {
public:
    explicit EditorFrameBuild(
        const RenderFrameBuilder::EditorInput& input,
        FrameArena* arena = nullptr)
        : input_(input)
        , arena_(arena)
        , layers_(input.editor.documentLayers())
        , activeLayer_(input.editor.activeLayer())
        , layerCount_(static_cast<uint32_t>(layers_.size()))
        , waterLayer_(input.editor.waterLayer())
        , layerLocked_((input.editor.layerLocked() || input.isolateActiveLayer) &&
              !input.resizePreview && !input.elevatorRoutePreview)
    {
        beamsPowered_ = authoredGemReceiversFilled(layers_, input.editor.coveredPlates());
        if (input.deleting && input.hoverCell && !input.resizePreview) {
            erasedFence_ = input.editor.fenceToErase(*input.hoverCell);
        }
    }

    [[nodiscard]] RenderFrameData build()
    {
        RenderFrameData frame = initializeEditorFrame();
        appendOverworldNeighbors(frame);
        appendEditorLayers(frame);
        appendDebugView(frame);
        if (input_.resizePreview) {
            appendResizeFill(frame);
        } else {
            appendEditorPreviews(frame);
        }
        appendEditorCamera(frame);
        applyEditorScrollingMaterials(frame);
        for (RenderFrameData::Tile& tile : frame.tiles) {
            if (tile.groundModule && tile.cell.z > 0) {
                const GridPosition3 below { tile.cell.x, tile.cell.y, tile.cell.z - 1 };
                TileType support = documentTileAt(below);
                for (const auto& neighbor : input_.overworldNeighbors) {
                    if (!neighbor.definition || below.x < neighbor.origin.x || below.y < neighbor.origin.y ||
                        below.x >= neighbor.origin.x + static_cast<int>(neighbor.width) ||
                        below.y >= neighbor.origin.y + static_cast<int>(neighbor.height)) continue;
                    support = definitionTileAt(*neighbor.definition,
                        { below.x - neighbor.origin.x, below.y - neighbor.origin.y, below.z });
                    break;
                }
                tile.groundModuleSupported = pendingTileMoveSource() != below && groundTileBottomSupport(support);
            }
            if (tile.effect != RenderSurfaceEffect::GroundSplat) continue;
            // A brush shows the rock it would place, a carried tile its own.
            std::optional<GroundRock> rock;
            if (tile.isEditorPreview && !input_.deleting) {
                rock = pendingTileMoveSource() ? input_.editor.groundRockAt(*pendingTileMoveSource())
                                               : input_.editor.selectedGroundRock();
            }
            bool neighborTile = false;
            for (const auto& neighbor : input_.overworldNeighbors) {
                if (neighbor.definition && tile.cell.x >= neighbor.origin.x && tile.cell.y >= neighbor.origin.y &&
                    tile.cell.x < neighbor.origin.x + static_cast<int>(neighbor.width) &&
                    tile.cell.y < neighbor.origin.y + static_cast<int>(neighbor.height)) {
                    applyGroundSplat(frame, tile, input_.manifest, neighbor.definition->groundSplats,
                        neighbor.definition->groundPaint, neighbor.origin, input_.editor.showGroundAssignmentColors(),
                        neighbor.screen, input_.groundMaskPreviews, rock);
                    neighborTile = true;
                    break;
                }
            }
            if (!neighborTile) {
                applyGroundSplat(frame, tile, input_.manifest, input_.editor.groundSplats(),
                    input_.editor.groundPaint(), {}, input_.editor.showGroundAssignmentColors(),
                    input_.overworldScreen.value_or(0), input_.groundMaskPreviews, rock);
            }
        }
        processGroundBodyGeometry({ frame.tiles.data(), frame.tiles.size() }, arena_);
        processCliffWallGeometry({ frame.tiles.data(), frame.tiles.size() }, input_.manifest, arena_);
        processJoinedWallGeometry({ frame.tiles.data(), frame.tiles.size() }, input_.manifest, arena_);
        processGroundTileGeometry({ frame.tiles.data(), frame.tiles.size() }, input_.manifest, arena_);
        if (input_.settings.geometry.processGroundGeometry) {
            processGroundGeometry({ frame.tiles.data(), frame.tiles.size() }, input_.manifest,
                arena_, input_.groundGeometryCache);
            if (input_.settings.geometry.smoothGroundRim) {
                frame.requestedGroundRimWidth = input_.settings.geometry.groundRimWidth;
                frame.requestedGroundRimDepth = input_.settings.geometry.groundRimDepth;
                for (auto& tile : frame.tiles) if (tile.groundGeometryEligible) {
                    tile.groundRimWidth = frame.requestedGroundRimWidth;
                    tile.groundRimDepth = frame.requestedGroundRimDepth;
                }
            }
        }
        if (input_.resizePreview) {
            tintResizeTiles(frame);
        }
        return frame;
    }

private:
    using LinkColorKind = RenderFrameBuilder::EditorInput::LinkColorPreview::Kind;

    [[nodiscard]] std::span<const int> elevatorStops(const Puzzle::Elevator& elevator) const
    {
        const auto& preview = input_.elevatorRoutePreview;
        if (preview && preview->cell == elevator.cell) return preview->levels;
        return elevator.levels;
    }

    [[nodiscard]] Vec3 previewLinkColor(Vec3 authored, LinkColorKind kind, uint32_t scope = 0) const
    {
        const auto& preview = input_.linkColorPreview;
        if (preview && preview->kind == kind && preview->portalScope == scope &&
            PuzzleEditor::sameLinkColor(authored, preview->original)) {
            return preview->color;
        }
        return authored;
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

    [[nodiscard]] static bool onPresentBoard(const RenderFrameData& frame, GridPosition3 cell)
    {
        return cell.x >= 0 && cell.y >= 0 && std::cmp_less(cell.x, frame.boardWidth) &&
            std::cmp_less(cell.y, frame.boardHeight);
    }

    void appendResizeFill(RenderFrameData& frame) const
    {
        const BoardResize& board = *input_.resizePreview;
        for (int y = board.origin.y; y < board.origin.y + board.size.y; ++y) {
            for (int x = board.origin.x; x < board.origin.x + board.size.x; ++x) {
                if (onPresentBoard(frame, { x, y, 0 })) continue;
                frame.tiles.push_back(tileVisual(TileType::Ground, { x, y, 0 },
                    input_.manifest, input_.settings));
                // Resize fills upper layers with air, which an authored
                // water layer treats as water in both editor and gameplay.
                if (waterLayer_ && *waterLayer_ > 0 && *waterLayer_ < layerCount_) {
                    const std::size_t first = frame.waterSurfaces.size();
                    appendWaterCellSurface(frame, { x, y, static_cast<int>(*waterLayer_) },
                        false, 0, false);
                    if (frame.waterSurfaces.size() > first) {
                        auto& surface = frame.waterSurfaces[first];
                        surface.isResizePreview = true;
                        surface.color = resizeAddedColor;
                    }
                }
            }
        }
    }

    void tintResizeTiles(RenderFrameData& frame) const
    {
        for (auto& tile : frame.tiles) {
            if (tile.pickOnly || tile.editorDecorationIndex) continue;
            const bool removed = removedByResize(tile.cell);
            const bool added = !removed && !onPresentBoard(frame, tile.cell);
            if (!removed && !added) continue;
            tile.isResizePreview = true;
            if (tile.effect == RenderSurfaceEffect::GateEnergy ||
                tile.effect == RenderSurfaceEffect::EnemyGateEnergy) {
                tile.color = { resizeRemovedColor.x, resizeRemovedColor.y, resizeRemovedColor.z,
                    resizeRemovedColor.w * tile.color.w };
            } else {
                tile.color = removed ? resizeRemovedColor : resizeAddedColor;
            }
            tile.pickable = false;
            tile.showGrid = tile.showGrid && tile.groundTop;
            tile.affectsCameraFit = false;
            tile.interactionOutline = false;
            tile.facetedInteractionOutline = false;
            tile.blurBehind = false;
        }
    }

    void appendDebugView(RenderFrameData& frame) const
    {
        if (!input_.showDebugView) {
            return;
        }
        frame.showOccludedEntities = true;
        if (arena_) {
            frame.debugItemOutlines = FrameArray<RenderFrameData::Tile>(
                *arena_, RenderFrameData::tileCapacity);
            frame.debugItemLinks = FrameArray<RenderFrameData::DebugItemLink>(
                *arena_, RenderFrameData::debugItemLinkCapacity);
            frame.debugItemLabels = FrameArray<RenderFrameData::DebugItemLabel>(
                *arena_, RenderFrameData::tileCapacity);
        }
        const auto visible = [this](GridPosition3 cell) {
            return (!layerLocked_ || cell.z == static_cast<int>(activeLayer_)) &&
                pendingTileMoveSource() != cell;
        };
        const auto visualFor = [&](GridPosition3 cell, Vec3 color, bool plate) {
            const TileType type = plate
                ? input_.editor.documentPlateAt(cell).value_or(
                      documentTileAt(cell))
                : documentTileAt(cell);
            auto tile = tileVisual(type, cell, input_.manifest, input_.settings);
            // Procedural gates need a unit-height debug proxy instead of
            // tileVisual's flat fallback.
            if (tileTypeIsGate(type) || type == TileType::MinecartGate) {
                tile.position = { static_cast<float>(cell.x), static_cast<float>(cell.y) };
                tile.size = { 1.0f, 1.0f };
                tile.baseElevation = static_cast<float>(cell.z);
                tile.height = 1.0f;
                tile.model = cubeModel;
            }
            // Match the cart's authored orientation on its underlying rail.
            if (tileTypeIsMinecart(type)) {
                tile.modelRotationQuarterTurns = railOrientationQuarterTurns(
                    input_.editor.documentPlateAt(cell).value_or(TileType::Air))
                    .value_or(0);
            }
            if (!plate) applyAuthoredTileRotation(tile, input_.editor.tileRotationQuarterTurns(cell));
            tile.color = { color.x, color.y, color.z, 1.0f };
            tile.pickable = false;
            tile.showGrid = false;
            tile.affectsCameraFit = false;
            return tile;
        };
        const auto anchor = [](const RenderFrameData::Tile& tile) {
            return Vec3 {
                tile.position.x + tile.size.x * 0.5f,
                tile.position.y + tile.size.y * 0.5f,
                tile.baseElevation + tile.height,
            };
        };
        const auto configurable = [](TileType type) {
            return tileTypeIsSignalSource(type) || tileTypeIsGate(type) ||
                tileTypeIsPiston(type) ||
                tileTypeIsRotator(type) || type == TileType::LockPlate ||
                type == TileType::Elevator || type == TileType::Minecart ||
                tileTypeIsPortal(type) || tileTypeIsLectern(type) ||
                type == TileType::MinecartGate || tileTypeIsTurret(type);
        };
        const auto label = [&](GridPosition3 cell, Vec3 position) {
            if (visible(cell) && frame.debugItemLabels.size() < RenderFrameData::tileCapacity) {
                frame.debugItemLabels.push_back({ position, cell });
            }
        };
        const auto outline = [&](const RenderFrameData::Tile& tile) {
            if (visible(tile.cell) &&
                frame.debugItemOutlines.size() < RenderFrameData::tileCapacity &&
                !std::ranges::any_of(frame.debugItemOutlines, [&](const auto& existing) {
                    return existing.cell == tile.cell && existing.model == tile.model;
                })) {
                frame.debugItemOutlines.push_back(tile);
            }
        };
        const auto connect = [&](const RenderFrameData::Tile& from,
                                 const RenderFrameData::Tile& to) {
            if (visible(from.cell) && visible(to.cell) &&
                from.cell != to.cell &&
                frame.debugItemLinks.size() <
                    RenderFrameData::debugItemLinkCapacity) {
                frame.debugItemLinks.push_back({
                    .from = anchor(from), .to = anchor(to), .color = from.color,
                });
            }
        };
        // These are the editor's 8-bit color groups, including unsaved edits.
        // Explicit device pressurePlates lists are rebuilt only when saving.
        const auto& groups = input_.editor.linkGroupsView();
        for (const auto& group : groups) {
            if (group.hasDevice() && !group.pressurePlates.empty()) {
                for (GridPosition3 cell : group.pressurePlates) {
                    outline(visualFor(cell, group.color, true));
                }
                const auto devices = [&](const auto& cells, bool coveredPlate) {
                    for (GridPosition3 cell : cells) {
                        const auto device = visualFor(cell, group.color, coveredPlate);
                        outline(device);
                        for (GridPosition3 plate : group.pressurePlates) {
                            connect(visualFor(plate, group.color, true), device);
                        }
                    }
                };
                devices(group.gates, false);
                devices(group.rotators, true);
                devices(group.lockPlates, true);
                devices(group.pistons, false);
                devices(group.minecarts, false);
            }
            // Movable groups synchronize together; a star keeps large groups
            // readable without inventing pressure-plate links to the objects.
            if (group.objects.size() > 1) {
                const auto first = visualFor(group.objects.front(), group.color, false);
                for (GridPosition3 cell : group.objects) {
                    const auto object = visualFor(cell, group.color, false);
                    outline(object);
                    connect(first, object);
                }
            }
            if (group.portals.size() == 2) {
                const auto first = visualFor(group.portals[0], group.color, false);
                const auto second = visualFor(group.portals[1], group.color, false);
                outline(first);
                outline(second);
                connect(first, second);
            }
        }

        using Style = RenderFrameData::DebugItemLink::Style;
        const auto segment = [&](GridPosition3 fromCell, GridPosition3 toCell,
                                 Vec3 from, Vec3 to, Vec3 color, Style style) {
            if (visible(fromCell) && visible(toCell) &&
                frame.debugItemLinks.size() < RenderFrameData::debugItemLinkCapacity) {
                frame.debugItemLinks.push_back({ from, to,
                    { color.x, color.y, color.z, 1.0f }, style });
            }
        };
        const auto stop = [&](GridPosition3 cell, Vec3 position, Vec3 color) {
            segment(cell, cell, position, position, color, Style::Stop);
        };
        for (const auto& elevator : input_.editor.elevators()) {
            const auto levels = elevatorStops(elevator);
            if (!visible(elevator.cell) || levels.size() < 2) {
                continue;
            }
            const auto platform = visualFor(elevator.cell, elevator.color, true);
            outline(platform);
            const auto point = [&](int layer) {
                Vec3 result = anchor(platform);
                result.z += static_cast<float>(layer - elevator.cell.z);
                return result;
            };
            for (std::size_t index = 1; index < levels.size(); ++index) {
                const int from = levels[index - 1];
                const int to = levels[index];
                segment({ elevator.cell.x, elevator.cell.y, from },
                    { elevator.cell.x, elevator.cell.y, to }, point(from), point(to),
                    elevator.color, Style::BidirectionalArrows);
            }
            for (int layer : levels) {
                stop({ elevator.cell.x, elevator.cell.y, layer }, point(layer), elevator.color);
            }
        }
        const auto& routes = input_.editor.minecartRoutesView();
        for (std::size_t cartIndex = 0; cartIndex < input_.editor.minecarts().size(); ++cartIndex) {
            const auto& cart = input_.editor.minecarts()[cartIndex];
            if (!visible(cart.cell)) {
                continue;
            }
            const auto platform = visualFor(cart.cell, cart.color, false);
            outline(platform);
            if (!routes[cartIndex]) continue;
            const auto& route = *routes[cartIndex];
            const auto point = [&](GridPosition3 cell) {
                return Vec3 { static_cast<float>(cell.x) + 0.5f,
                    static_cast<float>(cell.y) + 0.5f, anchor(platform).z };
            };
            if (route.stops.size() > 1) {
                // A shuttle never travels beyond its last stop, even when
                // connected rail continues farther. Loops use the whole track.
                const std::size_t count = route.loop ? route.cells.size()
                    : route.stopCellIndices.back() + 1;
                const Style style = route.loop ? Style::Arrows : Style::BidirectionalArrows;
                for (std::size_t index = 1; index < count; ++index) {
                    const auto from = route.cells[index - 1];
                    const auto to = route.cells[index];
                    segment(from, to, point(from), point(to), cart.color, style);
                }
                if (route.loop) {
                    const auto from = route.cells.back();
                    const auto to = route.cells.front();
                    segment(from, to, point(from), point(to), cart.color, style);
                }
            }
            for (GridPosition3 cell : route.stops) {
                stop(cell, point(cell), cart.color);
            }
        }

        const auto occupied = [&](GridPosition3 cell) {
            return pendingTileMoveSource() != cell && tileTypeOccupiesBoardCell(documentTileAt(cell));
        };
        const auto rayCell = [&](GridPosition3 cell) {
            if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
                cell.x >= static_cast<int>(input_.editor.documentWidth()) ||
                cell.y >= static_cast<int>(input_.editor.documentHeight()) ||
                cell.z >= static_cast<int>(layerCount_)) {
                return rules::TurretRayCell::Blocked;
            }
            const TileType type = documentTileAt(cell);
            if (occupied(cell)) {
                return rules::TurretRayCell::Occupied;
            }
            if (tileTypeIsGate(type)) {
                const auto gate = std::ranges::find(input_.editor.gates(), cell, &Puzzle::Gate::cell);
                if (gate != input_.editor.gates().end()) {
                    bool hasPlate = false;
                    bool pressed = true;
                    for (const auto& plate : input_.editor.pressurePlateColors()) {
                        if (PuzzleEditor::sameLinkColor(plate.color, gate->color)) {
                            hasPlate = true;
                            pressed &= occupied(plate.cell);
                        }
                    }
                    pressed &= hasPlate;
                    if (gate->enemyGate) {
                        pressed = true;
                        for (const auto& layer : input_.editor.documentLayers()) {
                            for (const auto& row : layer) {
                                for (char token : row) {
                                    const auto tile = charToTileType(token).value_or(TileType::Air);
                                    if (tile == TileType::Enemy || tileTypeIsTurret(tile)) pressed = false;
                                }
                            }
                        }
                    }
                    if (pressed != gate->startOpen) {
                        return rules::TurretRayCell::Open;
                    }
                }
                return rules::TurretRayCell::Blocked;
            }
            return type == TileType::Minecart || tileTypeAllowsEntity(type)
                ? rules::TurretRayCell::Open : rules::TurretRayCell::Blocked;
        };
        const auto portalCrossing = [&](GridPosition3 cell, MoveDirection direction)
            -> std::optional<Puzzle::PortalCrossing> {
            const TileType entrance = input_.editor.documentPlateAt(cell).value_or(TileType::Air);
            const GridPosition incoming = rules::directionOffset(direction);
            if (!tileTypeIsPortal(entrance) || portalEdgeOffset(entrance) != incoming) {
                return std::nullopt;
            }
            for (const auto& group : groups) {
                if (group.portals.size() != 2 ||
                    std::ranges::find(group.portals, cell) == group.portals.end()) {
                    continue;
                }
                const auto exit = group.portals[group.portals[0] == cell ? 1 : 0];
                const TileType exitTile = input_.editor.documentPlateAt(exit).value_or(TileType::Air);
                if (!tileTypeIsPortal(exitTile) || pendingTileMoveSource() == exit) {
                    return std::nullopt;
                }
                const GridPosition edge = portalEdgeOffset(exitTile);
                const GridPosition outgoing { -edge.x, -edge.y };
                GridPosition rotated = incoming;
                int turns = 0;
                while (rotated != outgoing) {
                    rotated = { -rotated.y, rotated.x };
                    ++turns;
                }
                return Puzzle::PortalCrossing { exit, outgoing, turns };
            }
            return std::nullopt;
        };
        for (uint32_t z = 0; z < layerCount_; ++z) {
            for (uint32_t y = 0; y < input_.editor.documentHeight(); ++y) {
                for (uint32_t x = 0; x < input_.editor.documentWidth(); ++x) {
                    const GridPosition3 cell { static_cast<int>(x), static_cast<int>(y), static_cast<int>(z) };
                    if (!visible(cell)) { continue; }
                    const TileType type = documentTileAt(cell);
                    if (const auto direction = rules::turretDirectionForTile(type)) {
                        const Vec3 color = input_.editor.objectLinkColorAt(cell)
                            .value_or(Vec3 { 1.0f, 0.25f, 0.12f });
                        outline(visualFor(cell, color, false));
                        const auto point = [](GridPosition3 position, GridPosition edge) {
                            return Vec3 { static_cast<float>(position.x) + 0.5f + static_cast<float>(edge.x) * 0.5f,
                                static_cast<float>(position.y) + 0.5f + static_cast<float>(edge.y) * 0.5f,
                                static_cast<float>(position.z) + config::turretMuzzleElevation };
                        };
                        bool firstSegment = true;
                        rules::traceTurretRayWithSegments(cell, *direction, std::nullopt,
                            rayCell, portalCrossing, [&](const rules::TurretRaySegment& ray) {
                            Vec3 from = point(ray.from, ray.fromEdge);
                            if (firstSegment) {
                                firstSegment = false;
                                const auto offset = rules::directionOffset(*direction);
                                from.x += static_cast<float>(offset.x) * config::turretMuzzleForwardOffset;
                                from.y += static_cast<float>(offset.y) * config::turretMuzzleForwardOffset;
                            }
                            segment(ray.from, ray.to, from, point(ray.to, ray.toEdge), color, Style::Sightline);
                        });
                    }
                    const TileType plate = input_.editor.documentPlateAt(cell).value_or(type);
                    if (configurable(type) || configurable(plate) ||
                        input_.editor.objectLinkColorAt(cell)) {
                        // One label per authored cell, even when a configurable
                        // plate is covered. Lift it to the visible occupant's top.
                        label(cell, anchor(visualFor(cell, { 1.0f, 1.0f, 1.0f }, false)));
                    }
                    if (const auto direction = rules::conveyorDirectionForTile(plate)) {
                        constexpr Vec3 color { 0.22f, 0.70f, 1.0f };
                        Vec3 from { static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f,
                            static_cast<float>(z) + config::surfaceEntityHeight };
                        const auto offset = rules::directionOffset(*direction);
                        const Vec3 delta { static_cast<float>(offset.x) * 0.38f, static_cast<float>(offset.y) * 0.38f, 0.0f };
                        segment(cell, cell, from - delta, from + delta, color, Style::Arrows);
                    }
                }
            }
        }
        for (const auto& selector : input_.editor.selectors()) {
            if (pendingSelectorMoveId() == selector.id) { continue; }
            if (std::ranges::any_of(frame.debugItemLabels, [&](const auto& existing) {
                return existing.cell == selector.cell;
            })) { continue; }
            label(selector.cell, { static_cast<float>(selector.cell.x) + 0.5f,
                static_cast<float>(selector.cell.y) + 0.5f,
                static_cast<float>(selector.cell.z) + 1.0f });
        }
    }

    [[nodiscard]] std::optional<GridPosition3> pendingTileMoveSource() const
    {
        const std::optional<PuzzleEditor::MoveObject>& move =
            input_.editor.pendingMove();
        // An edge move leaves the contents of its cell in place.
        return move && move->kind == PuzzleEditor::MoveObject::Kind::Tile && !tileTypeIsFence(move->tile)
            ? std::optional<GridPosition3> { move->source }
            : std::nullopt;
    }

    [[nodiscard]] std::optional<uint32_t> pendingSelectorMoveId() const
    {
        const std::optional<PuzzleEditor::MoveObject>& move =
            input_.editor.pendingMove();
        return move &&
                move->kind == PuzzleEditor::MoveObject::Kind::PuzzleSelector
            ? std::optional<uint32_t> { move->selectorId }
            : std::nullopt;
    }

    [[nodiscard]] TileType selectedPreviewTile() const
    {
        if (input_.deleting) return TileType::Air;
        if (input_.editorPreviewTile) return *input_.editorPreviewTile;
        const auto& move = input_.editor.pendingMove();
        return move && move->kind == PuzzleEditor::MoveObject::Kind::Tile
            ? move->tile : input_.editor.selectedTile();
    }

    [[nodiscard]] bool tilePreviewActive() const
    {
        return !pendingSelectorMoveId() &&
            (input_.editor.tool() == PuzzleEditor::Tool::Tiles ||
                input_.deleting || input_.editorPreviewTile || pendingTileMoveSource());
    }

    [[nodiscard]] bool hoverAllowsTilePreview(TileType tile) const
    {
        if (!tilePreviewActive() || !input_.hoverCell) return false;
        const GridPosition3 cell = *input_.hoverCell;
        const auto width = static_cast<int>(input_.editor.documentWidth());
        const auto height = static_cast<int>(input_.editor.documentHeight());
        const bool expansion = input_.allowOverworldScreenExpansion &&
            (cell.x < 0 || cell.x >= width || cell.y < 0 || cell.y >= height);
        return cell.z >= 0 &&
            (expansion || (cell.x >= -1 && cell.y >= -1 && cell.x <= width && cell.y <= height)) &&
            (!layerLocked_ || cell.z == static_cast<int>(activeLayer_)) &&
            (expansion || input_.deleting || tile == TileType::Air ||
                input_.editor.canPlaceWaterTile(cell, tile));
    }

    [[nodiscard]] std::optional<TileType> hoverStreamPreview() const
    {
        const TileType tile = selectedPreviewTile();
        return tileTypeIsWaterStream(tile) && hoverAllowsTilePreview(tile) &&
                input_.hoverCell != pendingTileMoveSource()
            ? std::optional<TileType> { tile } : std::nullopt;
    }

    [[nodiscard]] TileType previewWaterTileAt(GridPosition3 cell) const
    {
        if (const auto stream = hoverStreamPreview();
            stream && input_.hoverCell == cell) {
            return *stream;
        }
        const TileType tile = documentTileAt(cell);
        // Moving a stream removes its current, while retaining the water.
        return pendingTileMoveSource() == cell && tileTypeIsWaterStream(tile)
            ? TileType::Water : tile;
    }

    [[nodiscard]] RenderFrameData initializeEditorFrame() const
    {
        RenderFrameData frame = arena_ != nullptr
            ? RenderFrameData(*arena_)
            : RenderFrameData {};
        frame.viewMode = RenderViewMode::Isometric3D;
        const CameraAngles angles = input_.editor.cameraAngles().value_or(CameraAngles {});
        frame.cameraPitchDegrees = angles.pitchDegrees;
        frame.cameraYawDegrees = angles.yawDegrees;
        frame.lighting = input_.lightingPreview
            ? input_.settings.renderLighting(input_.lightingPreview)
            : input_.settings.renderLighting(input_.editor.lighting(), input_.moodLibrary);
        // A screen of the overworld is edited among its neighbours, as it is
        // played: on the world's grid. A puzzle shows the islands it would
        // be saved with if whoever draws it worked those out, and otherwise
        // the ones it was last saved with.
        const std::vector<BackgroundIsland>* stored = input_.editor.backgroundIslands().islands
            ? &*input_.editor.backgroundIslands().islands : nullptr;
        applyLevelBackground(
            frame,
            input_.editor.levelType(),
            input_.editor.islandBiome(),
            input_.overworldScreen || input_.editor.editingOverworld()
                ? std::nullopt
                : input_.backgroundIslands
                    ? input_.backgroundIslands
                    : std::optional<std::span<const BackgroundIsland>> {
                          stored ? std::span<const BackgroundIsland> { *stored }
                                 : std::span<const BackgroundIsland> {} },
            input_.manifest);
        frame.gridOverlay = input_.settings.renderGridOverlay();
        frame.outputTransform = input_.settings.renderOutputTransform();
        frame.waterRendering = input_.settings.renderWater(
            input_.waterLookPreview ? input_.waterLookPreview : input_.editor.waterLook());
        frame.boardWidth = input_.editor.documentWidth();
        frame.boardHeight = input_.editor.documentHeight();
        frame.boardDepth = std::max(layerCount_, 1U);
        // Ordinary puzzles can be expanded by painting the one-cell border.
        // Overworld component dimensions are fixed by layout.json, and a
        // border would make a displayed neighbor look editable.
        frame.gridPickBorder =
            input_.allowBoardExpansion && !input_.editor.editingOverworld() &&
                !input_.resizePreview ? 1U : 0U;
        frame.groundRockSideTexture = input_.manifest.findTextureIdByName(groundRockSideTextureName);
        // Previews the edited screen's own map, so what the brush paints is
        // what is on screen. A scratch document belongs to no screen and falls
        // back to the shared map.
        frame.groundSplat = input_.overworldScreen
            ? groundSplatTexturesForOverworldScreen(
                  [&manifest = input_.manifest](std::string_view name) {
                      return manifest.findTextureIdByName(name);
                  },
                  *input_.overworldScreen, input_.useNumberedGroundMaps)
            : groundSplatTextures(input_.manifest,
                  input_.useNumberedGroundMaps ? input_.puzzleId : std::nullopt);
        frame.waterAnimationTimeSeconds = input_.worldAnimationTimeSeconds;
        frame.effectAnimationTimeSeconds = input_.worldAnimationTimeSeconds;
        frame.animationTransitionTimeSeconds =
            input_.animationTransitionTimeSeconds;
        frame.tiles.reserve(
            static_cast<std::size_t>(frame.boardWidth) *
                frame.boardHeight *
                layerCount_ *
                2 +
            input_.editor.decorations().size() + 2);

        return frame;
    }

    void appendEditorCamera(RenderFrameData& frame) const
    {
        auto gameplayExtent = gameplayExtentForTiles(
            frame.boardWidth,
            frame.boardHeight,
            layerCount_,
            [this](uint32_t x, uint32_t y, uint32_t z) {
                return documentTileAt(x, y, z);
            });
        for (const auto& fence : input_.editor.fences()) {
            includeCameraCell(gameplayExtent, fence.cell);
        }
        for (const auto& elevator : input_.editor.elevators()) {
            for (int z : elevator.levels) {
                includeCameraCell(gameplayExtent, { elevator.cell.x, elevator.cell.y, z });
            }
        }
        if (input_.editor.zoom()) {
            gameplayExtent = RenderFrameBuilder::cameraExtent(*input_.editor.zoom());
        }
        frame.cameraExtent =
            gameplayExtent.value_or(RenderFrameData::CameraExtent {});
        frame.waterGridBounds = waterGridBoundsFor(gameplayExtent);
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

    [[nodiscard]] TileType documentTileAt(
        uint32_t x,
        uint32_t y,
        uint32_t z) const
    {
        if (z >= layers_.size() ||
            y >= layers_[z].size() ||
            x >= layers_[z][y].size()) {
            return TileType::Air;
        }
        const TileType authored =
            charToTileType(layers_[z][y][x]).value_or(TileType::Air);
        if (authored == TileType::Air && waterLayer_ == z) {
            return TileType::Water;
        }
        return authored;
    }

    [[nodiscard]] TileType documentTileAt(GridPosition3 position) const
    {
        if (position.x < 0 || position.y < 0 || position.z < 0) {
            return TileType::Air;
        }
        return documentTileAt(
            static_cast<uint32_t>(position.x),
            static_cast<uint32_t>(position.y),
            static_cast<uint32_t>(position.z));
    }

    [[nodiscard]] static TileType definitionTileAt(
        const Puzzle::Definition& definition,
        GridPosition3 position)
    {
        if (position.x < 0 || position.y < 0 || position.z < 0 ||
            position.z >= static_cast<int>(definition.layers.size())) {
            return TileType::Air;
        }
        const std::vector<std::string>& layer =
            definition.layers[static_cast<std::size_t>(position.z)];
        if (position.y >= static_cast<int>(layer.size()) ||
            position.x >= static_cast<int>(
                layer[static_cast<std::size_t>(position.y)].size())) {
            return TileType::Air;
        }
        const TileType authored = charToTileType(
            layer[static_cast<std::size_t>(position.y)]
                 [static_cast<std::size_t>(position.x)])
                                      .value_or(TileType::Air);
        if (authored == TileType::Air && definition.waterLayer &&
            *definition.waterLayer == static_cast<uint32_t>(position.z)) {
            return TileType::Water;
        }
        return authored;
    }

    void appendOverworldNeighborTile(
        RenderFrameData& frame,
        const Puzzle::Definition& definition,
        OverworldScreenId screen,
        GridPosition origin,
        GridPosition3 localCell,
        TileType tile,
        std::optional<uint32_t> rotationOverride = std::nullopt) const
    {
        if (tile == TileType::Air) {
            return;
        }
        const GridPosition3 cell {
            localCell.x + origin.x,
            localCell.y + origin.y,
            localCell.z,
        };
        const auto authoredRotation = std::ranges::find(definition.tileRotations,
            localCell, &Puzzle::TileRotation::cell);
        const uint32_t rotation = rotationOverride.value_or(
            authoredRotation == definition.tileRotations.end() ? 0U : authoredRotation->quarterTurns);
        const auto neighborTileAt = [&](GridPosition3 globalCell) {
            return definitionTileAt(definition, {
                globalCell.x - origin.x,
                globalCell.y - origin.y,
                globalCell.z,
            });
        };
        if (tileTypeIsWater(tile)) {
            appendWaterCellSurface(
                frame,
                cell,
                false,
                shorelineMaskForWaterCell(
                    cell,
                    [&](GridPosition3 adjacent) {
                        return tileTypeIsSolidBlock(
                            neighborTileAt(adjacent));
                    }),
                false,
                waterStreamFlowForCell(cell, neighborTileAt),
                streamBoundaryMaskForWaterCell(cell, tile, neighborTileAt));
            return;
        }
        if (tile == TileType::Ladder) {
            const std::size_t firstTile = frame.tiles.size();
            appendLadderSegmentsForCell(
                frame, cell, neighborTileAt, input_.manifest, false);
            for (std::size_t index = firstTile;
                 index < frame.tiles.size();
                 ++index) {
                frame.tiles[index].pickable = false;
                frame.tiles[index].affectsCameraFit = false;
                applyAuthoredTileRotation(frame.tiles[index], rotation);
            }
            return;
        }
        if (tile == TileType::MinecartGate) {
            const auto covered = std::ranges::find(
                definition.plates, localCell, &Puzzle::Plate::cell);
            appendMinecartGateVisual(frame, cell,
                covered != definition.plates.end() ? covered->tile : TileType::Air,
                0.0f, 1.0f, false, rotation);
            return;
        }
        if (tileTypeIsGate(tile)) {
            const auto found = std::ranges::find(
                definition.gates, localCell, &Puzzle::Gate::cell);
            Puzzle::Gate gate { .cell = cell, .enemyGate = tile == TileType::EnemyGate };
            if (found != definition.gates.end()) {
                gate.color = found->color;
                gate.startOpen = found->startOpen;
            }
            appendGateEffect(
                frame,
                gate,
                input_.manifest,
                gate.startOpen ? config::gateStartOpenEditorOpacity : 1.0f,
                input_.worldAnimationTimeSeconds);
            return;
        }

        RenderFrameData::Tile renderTile = tileVisual(
            tile, cell, input_.manifest, input_.settings);
        if (tileTypeIsBeamEmitter(tile)) {
            renderTile.model = beamEmitterModel(input_.manifest, tile,
                authoredGemReceiversFilled(definition.layers, definition.plates));
        }
        if (tile == TileType::GemReceiver) {
            renderTile.model = gemReceiverModel(input_.manifest,
                charToTileType(definition.layers[localCell.z][localCell.y][localCell.x]) ==
                    TileType::Gem);
        }
        if (tileTypeIsPlayerStart(tile)) {
            renderTile.model = input_.manifest.characterModel(
                characterForStartTile(
                    tile,
                    input_.editor.editingOverworld()
                        ? CharacterType::Lorekeeper
                        : definition.character.value_or(
                              CharacterType::Rogue)));
        }
        if (tileTypeIsRotator(tile)) {
            const auto found = std::ranges::find(
                definition.rotators, localCell, &Puzzle::Rotator::cell);
            const Vec3 color = found != definition.rotators.end()
                ? found->color
                : Puzzle::Rotator {}.color;
            renderTile.color = { color.x, color.y, color.z, 1.0f };
        }
        if (tileTypeIsLockPlate(tile)) {
            const auto found = std::ranges::find(
                definition.lockPlates, localCell, &Puzzle::LockPlate::cell);
            const Vec3 color = found != definition.lockPlates.end()
                ? found->color
                : Puzzle::LockPlate {}.color;
            renderTile.color = { color.x, color.y, color.z, 1.0f };
        }
        if (tileTypeIsPiston(tile)) {
            const auto found = std::ranges::find(
                definition.pistons, localCell, &Puzzle::Piston::cell);
            const Vec3 color = found != definition.pistons.end()
                ? found->color : Puzzle::Piston {}.color;
            renderTile.color = { color.x, color.y, color.z, 1.0f };
        }
        if (tileTypeIsElevator(tile)) {
            const auto found = std::ranges::find(
                definition.elevators, localCell, &Puzzle::Elevator::cell);
            renderTile.color = elevatorPlatformColor(
                found != definition.elevators.end()
                    ? found->color
                    : Puzzle::Elevator {}.color,
                1.0f);
        }
        if (tileTypeIsMinecart(tile)) {
            const auto found = std::ranges::find(
                definition.minecarts, localCell, &Puzzle::Minecart::cell);
            const Vec3 color = found != definition.minecarts.end()
                ? found->color
                : Puzzle::Minecart {}.color;
            renderTile.color = { color.x, color.y, color.z, 1.0f };
            const auto stop = std::ranges::find(
                definition.plates, localCell, &Puzzle::Plate::cell);
            renderTile.modelRotationQuarterTurns = railOrientationQuarterTurns(
                stop != definition.plates.end()
                    ? stop->tile
                    : TileType::Air)
                .value_or(0);
        }
        if (tileTypeIsPortal(tile)) {
            const auto portal = std::ranges::find(
                definition.portals, localCell, &Puzzle::Portal::cell);
            if (portal != definition.portals.end()) {
                const Vec3 color = previewPortalColor(*portal, screen);
                renderTile.color = {
                    color.x, color.y, color.z, 1.0f
                };
            }
        }
        renderTile.pickable = input_.pickOverworldPortals && tileTypeIsPortal(tile);
        renderTile.affectsCameraFit = false;
        applyAuthoredTileRotation(renderTile, rotation);
        applyEditorLilyPadSupport(renderTile, tile, neighborTileAt,
            input_.worldAnimationTimeSeconds);
        const bool animatedActor =
            tileTypeIsPlayerStart(tile) || tile == TileType::Enemy;
        const AnimationUse editorUse = tile == TileType::Enemy
            ? AnimationUse::EditorEnemyIdle
            : AnimationUse::EditorPlayerIdle;
        renderTile.animation = animatedActor
            ? animationFor(
                  input_.animations,
                  editorUse,
                  input_.manifest.playerIdleAnimation())
            : tileTypeIsRobot(tile) ? robotDriveAnimation(input_.manifest) : noAnimation;
        renderTile.animationTimeSeconds = animatedActor
            ? animationTimeFor(
                  input_.animations,
                  editorUse,
                  input_.worldAnimationTimeSeconds)
            : 0.0f;
        if (tileTypeIsMovableObject(tile)) {
            const auto link = std::ranges::find(
                definition.objectLinks,
                localCell,
                &Puzzle::ObjectLink::cell);
            if (link != definition.objectLinks.end()) {
                appendLinkedObjectAura(frame, renderTile, link->color);
            }
        }
        if (tileTypeIsPortal(tile)) {
            appendPortalVisual(
                frame,
                renderTile,
                tile,
                input_.worldAnimationTimeSeconds,
                input_.manifest.findTextureIdByName(
                    config::turretGlowTextureName));
        } else {
            frame.tiles.push_back(renderTile);
            if (const std::optional<CharacterType> character =
                    wardrobeCharacterForTile(tile)) {
                appendWardrobeMarker(
                    frame,
                    cell,
                    *character,
                    input_.manifest,
                    animationFor(
                        input_.animations,
                        AnimationUse::EditorPlayerIdle,
                        input_.manifest.playerIdleAnimation()),
                    animationTimeFor(
                        input_.animations,
                        AnimationUse::EditorPlayerIdle,
                        input_.worldAnimationTimeSeconds));
                applyAuthoredTileRotation(frame.tiles.back(), rotation);
                frame.tiles.back().pickable = false;
                frame.tiles.back().affectsCameraFit = false;
            }
        }
    }

    void appendOverworldNeighbors(RenderFrameData& frame) const
    {
        for (const RenderFrameBuilder::EditorInput::OverworldNeighbor& neighbor :
             input_.overworldNeighbors) {
            if (neighbor.definition == nullptr) {
                continue;
            }
            const Puzzle::Definition& definition = *neighbor.definition;
            if (frame.groundSplatRegionCount <
                RenderFrameData::groundSplatRegionCapacity) {
                frame.groundSplatRegions[frame.groundSplatRegionCount++] = {
                    .origin = neighbor.origin,
                    .width = neighbor.width,
                    .height = neighbor.height,
                    .textures = groundSplatTexturesForOverworldScreen(
                        [&manifest = input_.manifest](std::string_view name) {
                            return manifest.findTextureIdByName(name);
                        },
                        neighbor.screen, input_.useNumberedGroundMaps),
                };
            }

            for (std::size_t z = 0; z < definition.layers.size(); ++z) {
                if (layerLocked_ && z != activeLayer_) {
                    continue;
                }
                const std::vector<std::string>& layer = definition.layers[z];
                for (std::size_t y = 0; y < layer.size(); ++y) {
                    for (std::size_t x = 0; x < layer[y].size(); ++x) {
                        const GridPosition3 localCell {
                            static_cast<int>(x),
                            static_cast<int>(y),
                            static_cast<int>(z),
                        };
                        appendOverworldNeighborTile(
                            frame,
                            definition,
                            neighbor.screen,
                            neighbor.origin,
                            localCell,
                            definitionTileAt(definition, localCell));
                        const auto covered = std::ranges::find(
                            definition.plates,
                            localCell,
                            &Puzzle::Plate::cell);
                        if (covered != definition.plates.end()) {
                            appendOverworldNeighborTile(
                                frame,
                                definition,
                                neighbor.screen,
                                neighbor.origin,
                                localCell,
                                covered->tile,
                                0U);
                        }
                    }
                }
            }

            for (const auto& fence : definition.fences) {
                if (layerLocked_ && fence.cell.z != static_cast<int>(activeLayer_)) continue;
                appendOverworldNeighborTile(frame, definition, neighbor.screen,
                    neighbor.origin, fence.cell, fence.tile, 0U);
            }
            appendDecorations(
                frame,
                definition.decorations,
                input_.manifest,
                std::nullopt,
                std::nullopt,
                DecorationPickFilter::None,
                [this](GridPosition3 cell) {
                    return !layerLocked_ ||
                        cell.z == static_cast<int>(activeLayer_);
                },
                neighbor.origin);

            for (Puzzle::PuzzleSelector selector : definition.selectors) {
                if (layerLocked_ &&
                    selector.cell.z != static_cast<int>(activeLayer_)) {
                    continue;
                }
                selector.cell.x += neighbor.origin.x;
                selector.cell.y += neighbor.origin.y;
                appendSelector(
                    frame,
                    selector,
                    input_.manifest,
                    input_.selectorState,
                    false,
                    input_.pickOverworldSelectors);
            }
        }
    }

    void appendEditorTile(
        RenderFrameData& frame,
        int x,
        int y,
        int z,
        TileType tile,
        bool preview,
        bool pickOnly = false,
        std::optional<uint32_t> rotationOverride = std::nullopt) const
    {
        const GridPosition3 rotationCell { x, y, z };
        const uint32_t rotation = rotationOverride.value_or(!preview
            ? input_.editor.tileRotationQuarterTurns(rotationCell)
            : pendingTileMoveSource()
                ? input_.editor.tileRotationQuarterTurns(*pendingTileMoveSource())
                : input_.deleting
                    ? input_.editor.tileRotationQuarterTurns(rotationCell)
                    : input_.editor.selectedTileQuarterTurns());
        if (tile == TileType::Air) {
            return;
        }
        if (tileTypeIsWater(tile)) {
            if (pickOnly) {
                frame.tiles.push_back({
                    .cell = { x, y, z },
                    .position = {
                        static_cast<float>(x),
                        static_cast<float>(y),
                    },
                    .baseElevation = static_cast<float>(z) + 1.0f -
                        config::waterDepthBelowGround,
                    .pickOnly = true,
                    .showGrid = false,
                    .affectsCameraFit = false,
                });
                return;
            }
            const GridPosition3 waterCell { x, y, z };
            const auto renderedWaterTileAt = [&](GridPosition3 position) {
                return position == waterCell ? tile : previewWaterTileAt(position);
            };
            const std::size_t firstSurface = frame.waterSurfaces.size();
            appendWaterCellSurface(
                frame,
                waterCell,
                preview,
                shorelineMaskForWaterCell(
                    waterCell,
                    [this](GridPosition3 position) {
                        return tileTypeIsSolidBlock(
                            documentTileAt(position));
                    }),
                true,
                waterStreamFlowForCell(waterCell, renderedWaterTileAt),
                streamBoundaryMaskForWaterCell(waterCell, tile, renderedWaterTileAt));
            if (removedByResize(waterCell) && frame.waterSurfaces.size() > firstSurface) {
                auto& surface = frame.waterSurfaces.back();
                surface.isResizePreview = true;
                surface.color = resizeRemovedColor;
                surface.pickable = false;
            }
            if (preview && tileTypeIsWaterStream(tile)) {
                // The preview replaces the water surface, so it can remain
                // flush with the surrounding shader instead of floating above it.
                frame.waterSurfaces.back().elevation -= 0.02f;
            }
            if (preview && frame.waterSurfaces.size() > firstSurface) {
                appendWaterCellEdges(frame, frame.waterSurfaces.back(),
                    [this](GridPosition3 cell) { return waterNeighborAt(cell); });
            }
            return;
        }
        if (tile == TileType::Ladder) {
            if (pickOnly) {
                frame.tiles.push_back({
                    .cell = { x, y, z },
                    .position = {
                        static_cast<float>(x),
                        static_cast<float>(y),
                    },
                    .baseElevation = static_cast<float>(z) + 1.0f,
                    .pickOnly = true,
                    .showGrid = false,
                    .affectsCameraFit = false,
                });
                return;
            }
            const auto tileAtForLadder =
                [this, preview, x, y, z](GridPosition3 position) {
                    if (preview &&
                        position.x == x &&
                        position.y == y &&
                        position.z == z) {
                        return TileType::Ladder;
                    }
                    return documentTileAt(position);
                };
            const std::size_t firstSegment = frame.tiles.size();
            appendLadderSegmentsForCell(
                frame,
                { x, y, z },
                tileAtForLadder,
                input_.manifest,
                preview);
            for (std::size_t index = firstSegment; index < frame.tiles.size(); ++index) {
                applyAuthoredTileRotation(frame.tiles[index], rotation);
            }
            return;
        }
        if (tile == TileType::MinecartGate) {
            const GridPosition3 cell { x, y, z };
            if (!pickOnly) {
                TileType rail = input_.editor.documentPlateAt(cell).value_or(TileType::Air);
                if (!tileTypeIsRail(rail)) {
                    rail = documentTileAt(cell);
                }
                appendMinecartGateVisual(frame, cell, rail, 0.0f,
                    preview ? 0.68f : 1.0f, true, rotation, preview);
                frame.tiles.back().isEditorPreview = preview;
            } else {
                frame.tiles.push_back({
                    .cell = cell,
                    .position = { static_cast<float>(x), static_cast<float>(y) },
                    .baseElevation = static_cast<float>(z),
                    .height = 1.0f,
                    .pickOnly = true,
                    .showGrid = false,
                });
            }
            return;
        }
        if (tileTypeIsGate(tile)) {
            const GridPosition3 cell { x, y, z };
            const auto found = std::ranges::find(
                input_.editor.gates(), cell, &Puzzle::Gate::cell);
            const Puzzle::Gate fallback { .cell = cell, .enemyGate = tile == TileType::EnemyGate };
            const Puzzle::Gate& gate = found != input_.editor.gates().end()
                ? *found : fallback;
            if (!pickOnly) {
                // A start-open gate is drawn faded: it is empty space
                // until its plates are pressed.
                const std::size_t firstParticle = frame.particles.size();
                appendGateEffect(
                    frame,
                    gate,
                    input_.manifest,
                    (preview ? 0.68f : 1.0f) *
                        (gate.startOpen
                                ? config::gateStartOpenEditorOpacity
                                : 1.0f),
                    input_.worldAnimationTimeSeconds,
                    found != input_.editor.gates().end()
                        ? std::optional { previewLinkColor(gate.color, LinkColorKind::Device) }
                        : std::nullopt);
                if (removedByResize(cell) && frame.particles.size() > firstParticle) {
                    frame.particles.erase(frame.particles.begin() + firstParticle, frame.particles.end());
                }
            }
            frame.tiles.push_back({
                .cell = cell,
                .position = {
                    static_cast<float>(x),
                    static_cast<float>(y),
                },
                .color = { 0.0f, 0.0f, 0.0f, 0.0f },
                .baseElevation = static_cast<float>(z),
                .height = 1.0f,
                .pickOnly = true,
                .showGrid = false,
                .isEditorPreview = preview,
            });
            return;
        }

        // Shared with the thumbnail bake, so a palette icon cannot end up
        // looking different from the tile the editor draws.
        RenderFrameData::Tile renderTile = tileVisual(
            tile, { x, y, z }, input_.manifest, input_.settings);
        if (tileTypeIsBeamEmitter(tile)) {
            renderTile.model = beamEmitterModel(input_.manifest, tile, beamsPowered_);
        }
        if (tile == TileType::GemReceiver) {
            renderTile.model = gemReceiverModel(input_.manifest,
                !preview && documentTileAt({ x, y, z }) == TileType::Gem);
        }
        if (tileTypeIsPortal(tile)) {
            const auto portal = std::ranges::find(
                input_.editor.portals(),
                GridPosition3 { x, y, z },
                &Puzzle::Portal::cell);
            if (portal != input_.editor.portals().end()) {
                const auto tint = previewPortalColor(*portal, input_.overworldScreen);
                renderTile.color = { tint.x, tint.y, tint.z, 1.0f };
            }
        }
        if (tileTypeIsSignalSource(tile)) {
            // In the editor a plate shows its own link color: the color is
            // the link (see PuzzleEditor::linkGroups).
            const auto color = std::ranges::find(
                input_.editor.pressurePlateColors(),
                GridPosition3 { x, y, z },
                &Puzzle::LinkColor::cell);
            if (color != input_.editor.pressurePlateColors().end()) {
                const auto tint = previewLinkColor(color->color, LinkColorKind::Device);
                renderTile.color = { tint.x, tint.y, tint.z, 1.0f };
            }
        }
        if (tileTypeIsElevator(tile)) {
            const GridPosition3 cell { x, y, z };
            const auto found = std::ranges::find(
                input_.editor.elevators(), cell, &Puzzle::Elevator::cell);
            renderTile.color = elevatorPlatformColor(
                found != input_.editor.elevators().end()
                    ? found->color
                    : Puzzle::Elevator {}.color,
                1.0f);
        }
        if (tileTypeIsMinecart(tile)) {
            const GridPosition3 cell { x, y, z };
            const auto found = std::ranges::find(
                input_.editor.minecarts(), cell, &Puzzle::Minecart::cell);
            const Vec3 color = found != input_.editor.minecarts().end()
                ? previewLinkColor(found->color, LinkColorKind::Device)
                : Puzzle::Minecart {}.color;
            renderTile.color = { color.x, color.y, color.z, 1.0f };
            renderTile.modelRotationQuarterTurns = railOrientationQuarterTurns(
                input_.editor.documentPlateAt(cell).value_or(TileType::Air))
                .value_or(0);
        }
        if (tileTypeIsRotator(tile)) {
            const GridPosition3 cell { x, y, z };
            const auto found = std::ranges::find(
                input_.editor.rotators(), cell, &Puzzle::Rotator::cell);
            const Vec3 color = found != input_.editor.rotators().end()
                ? previewLinkColor(found->color, LinkColorKind::Device)
                : Puzzle::Rotator {}.color;
            renderTile.color = { color.x, color.y, color.z, 1.0f };
        }
        if (tileTypeIsLockPlate(tile)) {
            const GridPosition3 cell { x, y, z };
            const auto found = std::ranges::find(
                input_.editor.lockPlates(), cell, &Puzzle::LockPlate::cell);
            const Vec3 color = found != input_.editor.lockPlates().end()
                ? previewLinkColor(found->color, LinkColorKind::Device)
                : Puzzle::LockPlate {}.color;
            renderTile.color = { color.x, color.y, color.z, 1.0f };
        }
        if (tileTypeIsPiston(tile)) {
            const GridPosition3 cell { x, y, z };
            const auto found = std::ranges::find(
                input_.editor.pistons(), cell, &Puzzle::Piston::cell);
            const Vec3 color = found != input_.editor.pistons().end()
                ? previewLinkColor(found->color, LinkColorKind::Device)
                : Puzzle::Piston {}.color;
            renderTile.color = { color.x, color.y, color.z, 1.0f };
        }
        if (tileTypeIsPlayerStart(tile)) {
            renderTile.model = input_.manifest.characterModel(
                characterForStartTile(tile, input_.editor.character()));
        }
        applyAuthoredTileRotation(renderTile, rotation);
        applyEditorLilyPadSupport(renderTile, tile,
            [this](GridPosition3 position) { return documentTileAt(position); },
            input_.worldAnimationTimeSeconds);
        renderTile.baseElevation += preview && tile != TileType::LilyPad ? 0.02f : 0.0f;
        renderTile.pickOnly = pickOnly;
        renderTile.isEditorPreview = preview;
        const bool animatedActor =
            tileTypeIsPlayerStart(tile) || tile == TileType::Enemy;
        const AnimationUse editorUse = tile == TileType::Enemy
            ? AnimationUse::EditorEnemyIdle
            : AnimationUse::EditorPlayerIdle;
        renderTile.animation = animatedActor
            ? animationFor(
                  input_.animations,
                  editorUse,
                  input_.manifest.playerIdleAnimation())
            : tileTypeIsRobot(tile) ? robotDriveAnimation(input_.manifest) : noAnimation;
        renderTile.animationTimeSeconds = animatedActor
            ? animationTimeFor(
                  input_.animations,
                  editorUse,
                  input_.worldAnimationTimeSeconds)
            : 0.0f;
        if (!preview && !pickOnly && !removedByResize(renderTile.cell) && tileTypeIsMovableObject(tile)) {
            if (const std::optional<Vec3> linkColor =
                    input_.editor.objectLinkColorAt({ x, y, z })) {
                appendLinkedObjectAura(frame, renderTile, previewLinkColor(*linkColor, LinkColorKind::Object));
            }
        }
        if (tileTypeIsPortal(tile)) {
            const bool removed = !pickOnly && removedByResize(renderTile.cell);
            if (removed) {
                // Reuse the aperture volume as the doorway's silhouette and
                // omit the energy beams and particles that extend past it.
                renderTile.pickOnly = true;
            }
            const std::size_t first = frame.tiles.size();
            appendPortalVisual(
                frame,
                renderTile,
                tile,
                input_.worldAnimationTimeSeconds,
                input_.manifest.findTextureIdByName(
                    config::turretGlowTextureName));
            if (removed && frame.tiles.size() > first) {
                frame.tiles[first].pickOnly = false;
            }
        } else {
            frame.tiles.push_back(renderTile);
            if (!pickOnly) {
                if (const std::optional<CharacterType> character =
                        wardrobeCharacterForTile(tile)) {
                    appendWardrobeMarker(
                        frame,
                        { x, y, z },
                        *character,
                        input_.manifest,
                        animationFor(
                            input_.animations,
                            AnimationUse::EditorPlayerIdle,
                            input_.manifest.playerIdleAnimation()),
                        animationTimeFor(
                            input_.animations,
                            AnimationUse::EditorPlayerIdle,
                            input_.worldAnimationTimeSeconds),
                        preview);
                    applyAuthoredTileRotation(frame.tiles.back(), rotation);
                }
            }
        }
    }

    static void appendEditorPickCell(
        RenderFrameData& frame,
        GridPosition3 cell,
        bool affectsCameraFit = false)
    {
        frame.tiles.push_back({
            .cell = cell,
            .position = {
                static_cast<float>(cell.x),
                static_cast<float>(cell.y),
            },
            // Pick the visible top of the edited cell. Picking its lower plane
            // introduces perspective parallax against a block preview.
            .baseElevation = static_cast<float>(cell.z) + 1.0f,
            .pickOnly = true,
            .showGrid = false,
            .affectsCameraFit = affectsCameraFit,
        });
    }

    void appendExpansionPickCells(RenderFrameData& frame) const
    {
        if (frame.gridPickBorder == 0) {
            return;
        }
        const int expansionPickLayer = layerLocked_
            ? static_cast<int>(activeLayer_)
            : 0;
        const int editorWidth = static_cast<int>(frame.boardWidth);
        const int editorHeight = static_cast<int>(frame.boardHeight);
        for (int x = -1; x <= editorWidth; ++x) {
            appendEditorPickCell(
                frame, { x, -1, expansionPickLayer }, true);
            appendEditorPickCell(
                frame, { x, editorHeight, expansionPickLayer }, true);
        }
        for (int y = 0; y < editorHeight; ++y) {
            appendEditorPickCell(
                frame, { -1, y, expansionPickLayer }, true);
            appendEditorPickCell(
                frame, { editorWidth, y, expansionPickLayer }, true);
        }
    }

    void appendAuthoredCells(RenderFrameData& frame) const
    {
        for (uint32_t z = 0; z < layerCount_; ++z) {
            if (layerLocked_ && z != activeLayer_) {
                continue;
            }
            for (uint32_t y = 0; y < frame.boardHeight; ++y) {
                for (uint32_t x = 0; x < frame.boardWidth; ++x) {
                    const TileType tile = documentTileAt(x, y, z);
                    if (layerLocked_ && tile == TileType::Air) {
                        appendEditorPickCell(frame, {
                            static_cast<int>(x),
                            static_cast<int>(y),
                            static_cast<int>(z),
                        });
                        continue;
                    }
                    if (!layerLocked_ && z == 0 &&
                        tile == TileType::Air &&
                        columnIsEmpty(x, y)) {
                        appendEditorPickCell(frame, {
                            static_cast<int>(x),
                            static_cast<int>(y),
                            0,
                        });
                        continue;
                    }
                    const bool deletePreviewTarget = !input_.resizePreview &&
                        !erasedFence_ && !tileTypeIsFence(input_.editor.selectedTile()) &&
                        input_.deleting && input_.hoverCell &&
                        *input_.hoverCell == GridPosition3 {
                            static_cast<int>(x),
                            static_cast<int>(y),
                            static_cast<int>(z),
                    };
                    const bool movePreviewSource =
                        pendingTileMoveSource() ==
                        std::optional<GridPosition3>({
                            static_cast<int>(x),
                            static_cast<int>(y),
                            static_cast<int>(z),
                        });
                    const bool streamPreviewTarget = tileTypeIsWater(tile) &&
                        hoverStreamPreview() && input_.hoverCell == GridPosition3 {
                            static_cast<int>(x), static_cast<int>(y), static_cast<int>(z),
                        };
                    appendEditorTile(
                        frame,
                        static_cast<int>(x),
                        static_cast<int>(y),
                        static_cast<int>(z),
                        tile,
                        false,
                        deletePreviewTarget || movePreviewSource || streamPreviewTarget);
                    appendCoveredPlate(frame, {
                        static_cast<int>(x),
                        static_cast<int>(y),
                        static_cast<int>(z),
                    });
                    if (tileTypeIsElevator(tile)) {
                        appendElevatorStops(frame, {
                            static_cast<int>(x),
                            static_cast<int>(y),
                            static_cast<int>(z),
                        });
                    }
                }
            }
        }
    }

    // The other stops of the elevator authored at `cell`, as dithered
    // platforms that cannot be picked, so the route reads in the editor.
    void appendElevatorStops(RenderFrameData& frame, GridPosition3 cell) const
    {
        const auto found = std::ranges::find(
            input_.editor.elevators(), cell, &Puzzle::Elevator::cell);
        if (found == input_.editor.elevators().end()) {
            return;
        }
        for (const int stop : elevatorStops(*found)) {
            if (stop == cell.z) {
                continue;
            }
            RenderFrameData::Tile ghost = tileVisual(
                TileType::Elevator,
                { cell.x, cell.y, stop },
                input_.manifest,
                input_.settings);
            ghost.color = elevatorPlatformColor(found->color, 1.0f);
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
        const auto covered = std::ranges::find(
            input_.editor.coveredPlates(), cell, &Puzzle::Plate::cell);
        if (covered == input_.editor.coveredPlates().end()) {
            return;
        }
        const std::size_t first = frame.tiles.size();
        appendEditorTile(frame, cell.x, cell.y, cell.z, covered->tile, false, false, 0U);
        if (tileTypeIsElevator(covered->tile)) appendElevatorStops(frame, cell);
        for (std::size_t index = first; index < frame.tiles.size(); ++index) {
            frame.tiles[index].pickable = false;
        }
    }

    [[nodiscard]] bool columnIsEmpty(uint32_t x, uint32_t y) const
    {
        for (uint32_t layer = 1; layer < layerCount_; ++layer) {
            if (documentTileAt(x, y, layer) != TileType::Air) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] TileType waterNeighborAt(GridPosition3 cell) const
    {
        if (layerLocked_ && cell.z != static_cast<int>(activeLayer_)) return TileType::Air;
        if (cell.x >= 0 && cell.y >= 0 &&
            cell.x < static_cast<int>(input_.editor.documentWidth()) &&
            cell.y < static_cast<int>(input_.editor.documentHeight())) {
            return documentTileAt(cell);
        }
        for (const auto& neighbor : input_.overworldNeighbors) {
            const int x = cell.x - neighbor.origin.x;
            const int y = cell.y - neighbor.origin.y;
            if (neighbor.definition && x >= 0 && y >= 0 &&
                x < static_cast<int>(neighbor.width) && y < static_cast<int>(neighbor.height)) {
                return definitionTileAt(*neighbor.definition, { x, y, cell.z });
            }
        }
        return waterLayer_ == static_cast<uint32_t>(cell.z) ? TileType::Water : TileType::Air;
    }

    void appendEditorWater(RenderFrameData& frame) const
    {
        for (auto& water : frame.waterSurfaces) {
            appendWaterCellEdges(frame, water,
                [this](GridPosition3 cell) { return waterNeighborAt(cell); });
        }
        if (waterLayer_ &&
            (!layerLocked_ || *waterLayer_ == activeLayer_)) {
            // Leave both board footprints available to the preview. An
            // exterior strip drawn across new ground can obscure the tint.
            const BoardResize inside = input_.resizePreview ? resizeFootprint(frame)
                : BoardResize { .size = { static_cast<int>(frame.boardWidth), static_cast<int>(frame.boardHeight) } };
            appendUnboundedWaterExterior(
                frame,
                static_cast<uint32_t>(inside.size.x),
                static_cast<uint32_t>(inside.size.y),
                *waterLayer_,
                false,
                [this](GridPosition3 position) {
                    return tileTypeIsSolidBlock(documentTileAt(position));
                },
                inside.origin);
        }
        setWaterOffshoreDistances(frame, [this](GridPosition3 cell) {
            return tileTypeIsSolidBlock(waterNeighborAt(cell));
        });
    }

    void appendEditorLayers(RenderFrameData& frame) const
    {
        appendExpansionPickCells(frame);
        appendAuthoredCells(frame);
        const auto& move = input_.editor.pendingMove();
        for (const auto& fence : input_.editor.fences()) {
            if (layerLocked_ && fence.cell.z != static_cast<int>(activeLayer_)) continue;
            auto visual = tileVisual(fence.tile, fence.cell, input_.manifest, input_.settings);
            visual.isEditorPreview = erasedFence_ == fence ||
                (move && move->source == fence.cell && move->tile == fence.tile);
            if (visual.isEditorPreview) {
                auto pickVolume = visual;
                pickVolume.isEditorPreview = false;
                pickVolume.pickOnly = true;
                frame.tiles.push_back(pickVolume);
            }
            frame.tiles.push_back(visual);
        }
        appendEditorWater(frame);
        appendDecorations(
            frame,
            input_.editor.decorations(),
            input_.manifest,
            input_.editor.decorationToolActive() ? input_.editor.selectedDecorationIndex() : std::nullopt,
            input_.hoverDecoration,
            input_.decorationPickFilter,
            [this](GridPosition3 cell) {
                return !layerLocked_ ||
                    cell.z == static_cast<int>(activeLayer_);
            });
        const std::optional<uint32_t> movingSelector =
            pendingSelectorMoveId();
        for (const Puzzle::PuzzleSelector& selector :
            input_.editor.selectors()) {
            if (layerLocked_ &&
                selector.cell.z != static_cast<int>(activeLayer_)) {
                continue;
            }
            const bool hoveredMoveSource = !tileTypeIsFence(input_.editor.selectedTile()) &&
                input_.selectingMoveSource && input_.hoverCell &&
                selector.cell == *input_.hoverCell;
            appendSelector(
                frame,
                selector,
                input_.manifest,
                input_.selectorState,
                movingSelector == selector.id || hoveredMoveSource,
                true);
        }
    }

    void appendEditorPreviews(RenderFrameData& frame) const
    {
        const std::optional<uint32_t> movingSelector =
            pendingSelectorMoveId();
        if (const std::optional<GridPosition3> source =
                pendingTileMoveSource();
            source && (!layerLocked_ || source->z == static_cast<int>(activeLayer_))) {
            appendEditorTile(
                frame,
                source->x,
                source->y,
                source->z,
                selectedPreviewTile(),
                true);
        }
        const TileType selectedTile = selectedPreviewTile();
        if (input_.previewOverworldSelector && input_.hoverCell && !input_.deleting) {
            appendSelector(frame, { .cell = *input_.hoverCell }, input_.manifest,
                input_.selectorState, true, false);
        } else if (tileTypeIsFence(selectedTile) && hoverAllowsTilePreview(selectedTile)) {
            const Puzzle::Fence preview { *input_.hoverCell, selectedTile };
            // Painting the same edge from either side is a no-op.
            if (!std::ranges::binary_search(input_.editor.fences(), preview.edgeKey(),
                    {}, &Puzzle::Fence::edgeKey)) {
                appendEditorTile(frame, preview.cell.x, preview.cell.y, preview.cell.z,
                    preview.tile, true, false, 0U);
            }
        } else if (hoverAllowsTilePreview(selectedTile) && !erasedFence_ &&
            !(input_.deleting && tileTypeIsFence(input_.editor.selectedTile()))) {
            const TileType hoveredTile =
                documentTileAt(*input_.hoverCell);
            const TileType previewTile = selectedTile == TileType::Air
                ? hoveredTile
                : selectedTile;
            if (input_.hoverCell != pendingTileMoveSource()) {
                appendEditorTile(
                    frame,
                    input_.hoverCell->x,
                    input_.hoverCell->y,
                    input_.hoverCell->z,
                    previewTile,
                    true);
            }
        }

        if (input_.hoverCell && movingSelector) {
            const auto source = std::ranges::find(
                input_.editor.selectors(),
                *movingSelector,
                &Puzzle::PuzzleSelector::id);
            if (source != input_.editor.selectors().end() &&
                source->cell != *input_.hoverCell) {
                Puzzle::PuzzleSelector preview = *source;
                preview.cell = *input_.hoverCell;
                appendSelector(
                    frame,
                    preview,
                    input_.manifest,
                    input_.selectorState,
                    true);
            }
        }

        if (!input_.hoverDecoration && input_.hoverCell) {
            const auto automatic = input_.decorationPreviews
                ? std::vector<Puzzle::Decoration> {}
                : input_.editor.decorationPlacementPreviews(*input_.hoverCell);
            const auto previews = input_.decorationPreviews.value_or(automatic);
            if (std::ranges::all_of(previews, [this](const auto& preview) {
                    return input_.manifest.findModelIdByName(preview.model).has_value();
                })) {
                for (const auto& preview : previews) {
                    frame.tiles.push_back(decorationVisual(preview, input_.manifest, true));
                }
            }
        }
    }

    void applyEditorScrollingMaterials(RenderFrameData& frame) const
    {
        for (RenderFrameData::Tile& tile : frame.tiles) {
            if (!tile.model.isCube() &&
                input_.manifest.model(tile.model).hasScrollingMaterial()) {
                tile.beltScrollOffset = input_.conveyorBeltScrollOffset;
            }
        }
    }

    const RenderFrameBuilder::EditorInput& input_;
    FrameArena* arena_ = nullptr;
    const Puzzle::LayerRows& layers_;
    uint32_t activeLayer_ = 0;
    uint32_t layerCount_ = 0;
    std::optional<uint32_t> waterLayer_;
    bool layerLocked_ = false;
    bool beamsPowered_ = true;
    std::optional<Puzzle::Fence> erasedFence_;
};

} // namespace

RenderFrameData RenderFrameBuilder::buildEditor(const EditorInput& input)
{
    RenderFrameData frame = EditorFrameBuild(input).build();
    if (input.ambientLife) {
        appendAmbientLife(frame, input.manifest, input.settings);
    }
    appendEffectLights(frame, input.settings);
    return frame;
}

RenderFrameData RenderFrameBuilder::buildEditor(
    const EditorInput& input,
    FrameArena& arena)
{
    RenderFrameData frame = EditorFrameBuild(input, &arena).build();
    if (input.ambientLife) {
        appendAmbientLife(frame, input.manifest, input.settings);
    }
    appendEffectLights(frame, input.settings);
    return frame;
}

RenderFrameData::Tile tileVisual(
    TileType tile,
    GridPosition3 cell,
    const AssetManifest& manifest,
    const PresentationSettings& settings)
{
    if (tileTypeIsGround(tile)) {
        return groundTileVisual(tile, cell, manifest, settings.tileScale(tile));
    }
    if (tile == TileType::CrumblingFloor) {
        // The slab hangs from the walking plane at the top of its support cell.
        constexpr float thickness = 0.14f;
        return {
            .cell = cell,
            .position = { static_cast<float>(cell.x), static_cast<float>(cell.y) },
            .color = tileColor(tile),
            .baseElevation = static_cast<float>(cell.z + 1) - thickness,
            .height = thickness,
            .showGrid = false,
            .model = manifest.modelForTile(tile),
        };
    }
    if (tileTypeIsFence(tile)) {
        // The model and pick volume straddle only the shared edge. Neither
        // the scale nor the authored rotation of the underlying tile applies.
        const GridPosition edge = fenceEdgeOffset(tile);
        const Vec2 size = edge.x == 0 ? Vec2 { 1.0f, 0.10f } : Vec2 { 0.10f, 1.0f };
        return {
            .cell = cell,
            .position = {
                static_cast<float>(cell.x) + (1.0f + edge.x - size.x) * 0.5f,
                static_cast<float>(cell.y) + (1.0f + edge.y - size.y) * 0.5f,
            },
            .size = size,
            .color = tileColor(tile),
            .baseElevation = static_cast<float>(cell.z),
            .height = 0.84f,
            .showGrid = false,
            .model = manifest.modelForTile(tile),
            .modelRotationQuarterTurns = static_cast<uint32_t>(tile) -
                static_cast<uint32_t>(TileType::FenceNorth),
        };
    }
    const bool surfaceEntity = tileTypeIsSurfaceEntity(tile);
    const bool edgeControl = tileTypeIsButton(tile) || tileTypeIsLever(tile);
    const uint32_t edgeControlQuarterTurns = tileTypeIsLever(tile)
        ? leverOrientationQuarterTurns(tile).value_or(0)
        : buttonOrientationQuarterTurns(tile).value_or(0);
    const bool rail = tileTypeIsRail(tile);
    const bool conveyor = tileTypeIsConveyor(tile);
    const bool rotator = tileTypeIsRotator(tile) || tileTypeIsLockPlate(tile);
    const bool elevator = tileTypeIsElevator(tile);
    // Edge controls keep their authored compact footprint and edge placement
    // inside a unit tile transform, just like the other source-scale models.
    const float tileSize = rail || elevator || edgeControl || tile == TileType::GemReceiver || tileTypeIsPowerup(tile)
        ? 1.0f
        : rotator
        ? config::rotatorPlateWidthDepth
        : (surfaceEntity ? settings.geometry.surfaceEntityWidthDepth : 1.0f);
    const float centeredOffset = (1.0f - tileSize) * 0.5f;

    Vec4 color = tileColor(tile);
    if (tileTypeIsPlayerStart(tile) || tile == TileType::Enemy ||
        tileTypeIsTurret(tile) || tileTypeIsRobot(tile) || tile == TileType::Ladder ||
        tile == TileType::LilyPad || tileTypeIsBeamEmitter(tile)) {
        color = { 1.0f, 1.0f, 1.0f, 1.0f };
    }
    if (tile == TileType::Ice) {
        color.w = config::iceTintAlpha;
    }
    if (elevator) {
        color = elevatorPlatformColor(Puzzle::Elevator {}.color, 1.0f);
    }

    const RenderModel model = tileTypeIsPlayerStart(tile)
        ? manifest.characterModel(characterForStartTile(tile)) : manifest.modelForTile(tile);
    RenderFrameData::Tile visual {
        .cell = cell,
        .position = {
            static_cast<float>(cell.x) + centeredOffset,
            static_cast<float>(cell.y) + centeredOffset,
        },
        .size = { tileSize, tileSize },
        .color = color,
        .baseElevation = static_cast<float>(cell.z),
        // Conveyors are the reason this is shared: they are neither a surface
        // entity nor a solid block, so anything that only tests those two ends
        // up drawing them flat.
        .height = tile == TileType::Ladder || edgeControl || tile == TileType::GemReceiver || tileTypeIsPowerup(tile)
            ? 1.0f
            : rotator
            ? config::rotatorPlateHeight
            : elevator
            ? config::elevatorPlatformHeight
            : surfaceEntity
            ? settings.geometry.surfaceEntityHeight
            : (conveyor
                    ? config::conveyorTileHeight
                    : (tileTypeIsSolidBlock(tile) ||
                              tileTypeOccupiesBoardCell(tile) ||
                              tileTypeIsMirror(tile) ||
                              tileTypeIsWardrobe(tile)
                            ? 1.0f
                            : 0.0f)),
        .pickHeight = tileTypeIsPowerup(tile)
            ? std::optional { 0.34f } : tile == TileType::GemReceiver
            ? std::optional { 0.14f } : std::nullopt,
        .blurBehind = tile == TileType::Ice || tileTypeIsCrystal(tile),
        .showGrid = !tileTypeIsPlayerStart(tile) && tile != TileType::LilyPad,
        .affectsCameraFit = tileTypeAffectsCameraFit(tile),
        .interactionOutline = tileTypeHasInteractionOutline(tile),
        .facetedInteractionOutline = tileTypeIsCrystal(tile),
        .model = model,
        .animation = tileTypeIsPlayerStart(tile) || tile == TileType::Enemy
            ? manifest.playerIdleAnimation()
            : tileTypeIsRobot(tile) ? robotDriveAnimation(manifest) : noAnimation,
        .animationInstanceId = tileTypeIsPlayerStart(tile) || tile == TileType::Enemy || tileTypeIsRobot(tile)
            ? authoredAnimationInstance(tile, cell)
            : uint64_t { 0 },
        .animationCrossfades = !tileTypeIsRobot(tile),
        // Conveyors, robots, turrets, mirrors, rails and edge controls carry an
        // orientation in their tile type. Each family rotates one shared model.
        .modelRotationQuarterTurns =
            tileTypeIsPiston(tile)
            ? pistonModelQuarterTurns(tile)
            : edgeControl
            ? edgeControlQuarterTurns
            : rules::conveyorDirectionForTile(tile)
            ? facingQuarterTurns(*rules::conveyorDirectionForTile(tile))
            : rules::robotDirectionForTile(tile)
            ? facingQuarterTurns(*rules::robotDirectionForTile(tile))
            : rules::beamEmitterDirectionForTile(tile)
            ? facingQuarterTurns(*rules::beamEmitterDirectionForTile(tile))
            : (rules::turretDirectionForTile(tile)
                    ? facingQuarterTurns(*rules::turretDirectionForTile(tile))
                    : railOrientationQuarterTurns(tile).value_or(
                          mirrorOrientationQuarterTurns(tile).value_or(
                              lecternOrientationQuarterTurns(tile).value_or(0)))),
        .modelRotationOffsetRadians = tileTypeIsMirror(tile)
            ? config::mirrorModelRotationOffsetRadians
            : 0.0f,
        .effect = tileTypeHasSplatTop(tile)
            ? RenderSurfaceEffect::GroundSplat
            : (tile == TileType::PressurePlate || edgeControl || tile == TileType::End)
            ? RenderSurfaceEffect::PlateEnergy
            : RenderSurfaceEffect::Standard,
        .cliffWall = tileTypeIsCliffWall(tile),
        .cliffWallVariant = cliffWallVariantFor(tile),
        .joinedWall = joinedWallFor(tile),
        .joinedWallVariant = joinedWallVariantFor(tile),
        .groundTop = tileTypeHasSplatTop(tile),
    };
    // Ladders must retain their one-unit repeat interval and wall offset.
    if (!elevator && tile != TileType::Ladder) {
        applyTileScale(
            visual,
            settings.tileScale(
                tileTypeIsPlayerStart(tile) ? TileType::Player : tile));
    }
    if (tile == TileType::LilyPad) {
        visual.pickHeight = config::lilyPadPickHeight * visual.height;
    }
    return visual;
}

} // namespace sokoban
