#pragma once

#include "engine/AnimationCatalog.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/TileTypes.hpp"
#include "engine/TileVisualGeometry.hpp"
#include "engine/render/WaterGeometry.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

// The parts of a render frame that both builders build.
//
// What is left in each builder is the part that genuinely differs: gameplay
// places actors, mirrors and the static world; the editor places the same
// water, ladders, decorations and selector against a document being edited,
// with previews and pick targets.
//
// Everything here is internal to those two translation units and a few tools
// that draw single tiles. It lives in its own namespace rather than in
// `sokoban` because these names - `shade`, `animationFor`,
// `scrollBelts` - are the kind that collide.
//
// Templates take the tile or shoreline lookup as a parameter because gameplay
// asks the board and the editor asks the document under edit. That is the only
// thing the two callers disagree about, so it is the only thing parameterised.

namespace sokoban::renderFrameParts {

// -------------------------------------------------------------------- Ground

// The textures of ground that shows `rock`: those of its map, or of the
// frame's default paint for ground without one.
[[nodiscard]] GroundSplatTextures groundTextures(
    const Puzzle::GroundSplat* splat, const GroundSplatTextures& defaultPaint,
    const GroundRock& rock, const AssetManifest& manifest);

// Gives a frame's ground tiles the paint and rock their board assigns them. A
// board has few looks and many tiles, so the textures of a look are found by
// name once and kept for the next tile that has it.
class GroundPainter {
public:
    // Whose paint a tile takes: a board's, or that of one overworld screen,
    // whose own cells count from `origin`.
    struct Board {
        const std::vector<Puzzle::GroundSplat>& splats;
        const std::vector<Puzzle::GroundPaint>& paint;
        GridPosition origin {};
        OverworldScreenId screen = 0;
    };

    GroundPainter(RenderFrameData& frame, const AssetManifest& manifest)
        : frame_(frame), manifest_(manifest)
    {
    }

    // In the editor: flat map colours instead of paint, and the strokes that
    // are being painted.
    void showColors(bool show) { showColors_ = show; }
    void showPreviews(std::span<const GroundMaskPreview> previews) { previews_ = previews; }

    // `rock` is the rock of a tile that is not placed yet, instead of its
    // cell's. Tiles that are not ground are left alone.
    void paint(RenderFrameData::Tile& tile, const Board& board,
        std::optional<GroundRock> rock = std::nullopt);

private:
    struct Look {
        const Puzzle::GroundSplat* splat = nullptr;
        const GroundSplatTextures* defaultPaint = nullptr;
        GroundRock rock {};
        GroundSplatTextures textures {};
    };

    [[nodiscard]] const GroundSplatTextures& texturesOf(
        const Puzzle::GroundSplat* splat, GridPosition3 cell, const GroundRock& rock);

    RenderFrameData& frame_;
    const AssetManifest& manifest_;
    bool showColors_ = false;
    std::span<const GroundMaskPreview> previews_ {};
    std::array<Look, 16> looks_ {};
    std::size_t lookCount_ = 0;
};

// The lowest layer of a board with rock or a wall in it, or its layer count
// when there is none.
template <typename TileAt>
[[nodiscard]] int lowestTerrainLayer(GridPosition3 size, TileAt tileAt)
{
    GridPosition3 cell;
    for (cell.z = 0; cell.z < size.z; ++cell.z) {
        for (cell.y = 0; cell.y < size.y; ++cell.y) {
            for (cell.x = 0; cell.x < size.x; ++cell.x) {
                const TileType tile = tileAt(std::as_const(cell));
                if (tileTypeIsGround(tile) || tileTypeIsWall(tile)) return cell.z;
            }
        }
    }
    return size.z;
}

[[nodiscard]] inline int lowestTerrainLayer(const Puzzle& puzzle)
{
    return lowestTerrainLayer(
        { static_cast<int>(puzzle.width()), static_cast<int>(puzzle.height()), static_cast<int>(puzzle.depth()) },
        [&](GridPosition3 cell) { return puzzle.tileAt(cell); });
}

// Rock on the lowest layer, over a cell that does not hold it up, shows a
// jagged underside. Whether that is so never depends on what is visible.
template <typename HoldsUpGround>
void markSupportedGround(RenderFrameData& frame, int lowestLayer, HoldsUpGround holdsUpGround)
{
    for (auto& tile : frame.tiles) {
        if (tile.groundModule && tile.cell.z > 0) {
            tile.groundAboveLowest = tile.cell.z > lowestLayer;
            tile.groundModuleSupported =
                holdsUpGround(GridPosition3 { tile.cell.x, tile.cell.y, tile.cell.z - 1 });
        }
    }
}

// Selects the model of every tile that joins its neighbours: painted bodies
// first, as they take cells away from the modelled kits, then cliffs, joined
// walls and ground.
void processModuleGeometry(
    std::span<RenderFrameData::Tile> tiles, const AssetManifest& manifest, FrameArena* arena = nullptr);

// Joins the frame's painted ground and walls to their neighbours, hides the
// sides nobody sees and asks for the rims. Call it once every tile is there.
void processFrameGround(
    RenderFrameData& frame,
    const AssetManifest& manifest,
    const PresentationSettings& settings,
    FrameArena* arena,
    GroundGeometryCache* cache);

// ---------------------------------------------- Small shared shaping helpers

Vec4 shade(Vec4 color, float multiplier);

inline void applyAuthoredTileRotation(RenderFrameData::Tile& tile, uint32_t quarterTurns)
{
    tile.authoredRotationQuarterTurns = quarterTurns % 4;
    tile.modelRotationQuarterTurns =
        (tile.modelRotationQuarterTurns + tile.authoredRotationQuarterTurns) % 4;
}

// The model of an emitter lies on its back when it shines up. Call it when the
// tile has its final place.
void aimEmitterVertically(RenderFrameData::Tile& tile, TileType type);

// One layer of the woven roots under a tree. The pieces fit on each other, so a
// column of them has no seams.
inline constexpr std::string_view treeRootsModelName = "TreeRoots";

void appendLinkedObjectAura(
    RenderFrameData& frame,
    const RenderFrameData::Tile& object,
    Vec3 color);

void appendPortalVisual(
    RenderFrameData& frame,
    const RenderFrameData::Tile& tile,
    TileType type,
    float timeSeconds = 0.0f,
    RenderTexture glowTexture = noTexture);

void scrollBelts(RenderFrameData& frame, const AssetManifest& manifest, float offset);

// --------------------------------------------------------- Animation lookups
//
// A frame names animations by catalogue use, not by index. Without a catalogue
// the manifest's own clips stand in, at their authored speed.

RenderAnimation animationFor(
    const AnimationCatalog* catalog, const AssetManifest& manifest, AnimationUse use);

float animationTimeFor(const AnimationCatalog* catalog, AnimationUse use, float timeSeconds);

void playAnimation(
    RenderFrameData::Tile& tile,
    const AnimationCatalog* catalog,
    const AssetManifest& manifest,
    AnimationUse use,
    float timeSeconds);

uint64_t authoredAnimationInstance(TileType tile, GridPosition3 cell);

// The wardrobe's static crossed arches and its offered character are separate
// draws. Reusing the playable skinned model keeps the miniature recognizable
// and lets a runtime swap update the sign without duplicating six GLBs.
void appendWardrobeMarker(
    RenderFrameData& frame,
    GridPosition3 cell,
    CharacterType character,
    const AssetManifest& manifest,
    const AnimationCatalog* catalog,
    AnimationUse idle,
    float timeSeconds,
    bool editorPreview = false);

// ------------------------------------------------------------------- Ladders
//
// One unit-height model section sits just outside each adjacent ground face.
// Matching rail ends and periodic rungs allow any number of vertical sections.
// Placement depends on neighbours, so both builders share the same lookup.

void appendLadderSegment(
    RenderFrameData& frame,
    GridPosition3 ladderCell,
    GridPosition3 groundCell,
    const AssetManifest& manifest,
    bool preview = false);

template <typename TileAt>
void appendLadderSegmentsForCell(
    RenderFrameData& frame,
    GridPosition3 ladderCell,
    TileAt tileAt,
    const AssetManifest& manifest,
    bool preview = false)
{
    if (tileAt(ladderCell) != TileType::Ladder) {
        return;
    }
    for (const GridPosition offset : sideOffsets) {
        const GridPosition3 groundCell = ladderCell + offset;
        if (tileTypeIsGround(tileAt(groundCell))) {
            appendLadderSegment(frame, ladderCell, groundCell, manifest, preview);
        }
    }
}

// --------------------------------------------------------------------- Water
//
// The templates take a predicate because gameplay asks the board and the
// editor asks the document under edit.

// Still water at the level of its cell's layer. Null when the frame is full.
RenderFrameData::WaterSurface* appendWaterSurface(
    RenderFrameData& frame,
    GridPosition3 cell,
    Vec2 position,
    Vec2 size = { 1.0f, 1.0f });

// 0 is still water; 1..4 flow north, east, south and west.
[[nodiscard]] uint32_t waterStreamDirectionForTile(TileType tile);

// Tiles author the exit direction. A sole perpendicular feeder rounds the
// visual path into that exit; straight feeders and ambiguous junctions keep
// the authored straight flow. Codes 1..4 are N/E/S/W, 5..8 are clockwise
// N->E/E->S/S->W/W->N, and 9..12 are counterclockwise N->W/E->N/S->E/W->S.
template <typename TileAt>
uint32_t waterStreamFlowForCell(GridPosition3 cell, TileAt tileAt)
{
    const uint32_t outgoing = waterStreamDirectionForTile(tileAt(cell));
    if (outgoing == 0) return 0;
    uint32_t incoming = 0;
    uint32_t sideFeeders = 0;
    for (uint32_t direction = 1; direction <= sideOffsets.size(); ++direction) {
        const GridPosition offset = sideOffsets[direction - 1];
        if (waterStreamDirectionForTile(tileAt({ cell.x - offset.x,
                cell.y - offset.y, cell.z })) != direction) {
            continue;
        }
        if (direction == outgoing) return outgoing;
        if ((direction - 1) % 2 != (outgoing - 1) % 2) {
            incoming = direction;
            ++sideFeeders;
        }
    }
    if (sideFeeders != 1) return outgoing;
    return (outgoing == incoming % 4 + 1 ? 5U : 9U) + incoming - 1;
}

// A shared world-space phase lets the leaf and every rider bob together.
[[nodiscard]] float lilyPadBob(Vec2 position, float timeSeconds);
// How far a leaf lifts what stands on it above the bottom of its own cell.
[[nodiscard]] float lilyPadRideOffset(Vec2 position, float floatingAmount, float timeSeconds);
void applyLilyPadVisual(RenderFrameData::Tile& tile, float timeSeconds,
    float floatingAmount = 1.0f);

template <typename TileAt>
std::optional<GridPosition3> lilyPadSupportCellFor(GridPosition3 cell, TileAt tileAt)
{
    for (--cell.z; cell.z >= 0; --cell.z) {
        const TileType below = tileAt(cell);
        if (below == TileType::LilyPad) return cell;
        if (!tileTypeIsMovableObject(below) && !tileTypeIsPlayerStart(below) &&
            below != TileType::Enemy) break;
    }
    return std::nullopt;
}

template <typename TileAt>
void applyEditorLilyPadSupport(RenderFrameData::Tile& tile, TileType type,
    TileAt tileAt, float timeSeconds)
{
    if (type == TileType::LilyPad) {
        applyLilyPadVisual(tile, timeSeconds,
            tileTypeIsWater(tileAt({ tile.cell.x, tile.cell.y, tile.cell.z - 1 }))
                ? 1.0f : 0.0f);
    }
    if (tileTypeIsMovableObject(type) || tileTypeIsPlayerStart(type) ||
        type == TileType::Enemy) {
        GridPosition3 supportCell = tile.cell;
        while (const auto pad = lilyPadSupportCellFor(supportCell, tileAt)) {
            const bool floating = tileTypeIsWater(tileAt({ pad->x, pad->y, pad->z - 1 }));
            // What starts on a pad is drawn one cell above it.
            tile.baseElevation += -1.0f + lilyPadRideOffset(toVec2(*pad), floating ? 1.0f : 0.0f, timeSeconds);
            supportCell = *pad;
        }
    }
}

template <typename TileAt>
uint32_t streamBoundaryMaskForWaterCell(
    GridPosition3 cell, TileType tile, TileAt tileAt)
{
    if (!tileTypeIsWaterStream(tile)) return 0;
    // A placement preview can override the document's current tile. Use the
    // rendered tile for both its flow and its neighbors' inferred entrances.
    const auto renderedTileAt = [&](GridPosition3 position) {
        return position == cell ? tile : tileAt(position);
    };
    const uint32_t flow = waterStreamFlowForCell(cell, renderedTileAt);
    const uint32_t entrance = ((flow - 1) % 4 + 2) % 4;
    const uint32_t exit = waterStreamDirectionForTile(tile) - 1;
    uint32_t mask = 0;
    for (std::size_t edge = 0; edge < sideOffsets.size(); ++edge) {
        const GridPosition3 neighbor = cell + sideOffsets[edge];
        const uint32_t neighborFlow = waterStreamFlowForCell(neighbor, renderedTileAt);
        const uint32_t neighborExit = waterStreamDirectionForTile(renderedTileAt(neighbor));
        const uint32_t oppositeEdge = (static_cast<uint32_t>(edge) + 2) % 4;
        const bool connected = neighborFlow != 0 &&
            ((edge == exit && oppositeEdge == ((neighborFlow - 1) % 4 + 2) % 4) ||
                (edge == entrance && oppositeEdge == neighborExit - 1));
        if (!connected) {
            mask |= 1U << edge;
        }
    }
    return mask;
}

RenderFrameData::WaterGridBounds waterGridBoundsFor(const RenderFrameData::CameraExtent& extent);

// A bank fills the narrow strip above the waterline. At an open edge the
// water itself has a side below the waterline, drawn with its surface.
void appendWaterCellEdges(
    RenderFrameData& frame,
    RenderFrameData::WaterSurface& water,
    const auto& tileAt)
{
    constexpr std::array<float, 4> shades { 0.92f, 0.82f, 0.70f, 0.82f };
    const auto cell = water.cell;
    const float x = water.position.x;
    const float y = water.position.y;
    const float z = water.elevation;
    const std::array<Vec3, 4> corners {{
        { x, y, z }, { x + 1, y, z }, { x + 1, y + 1, z }, { x, y + 1, z },
    }};
    for (std::size_t side = 0; side < sideOffsets.size(); ++side) {
        const TileType adjacent = tileAt(cell + sideOffsets[side]);
        if (tileTypeIsWater(adjacent)) continue;
        if (!tileTypeBanksWater(adjacent)) {
            water.exposedSides |= 1U << side;
            continue;
        }
        if (water.isEditorPreview) continue;
        const Vec3 a = corners[side];
        const Vec3 b = corners[(side + 1) % corners.size()];
        const float top = static_cast<float>(cell.z + 1);
        frame.isoFaces.push_back({
            .vertices = { a, b, Vec3 { b.x, b.y, top }, Vec3 { a.x, a.y, top } },
            .normal = { static_cast<float>(sideOffsets[side].x), static_cast<float>(sideOffsets[side].y), 0.0f },
            .color = water.isResizePreview ? water.color
                : shade(tileColor(TileType::Ground), 0.78f * shades[side]),
            .translucent = water.isResizePreview,
            .castsShadows = !water.isResizePreview,
            .isResizePreview = water.isResizePreview,
        });
    }
    if (water.exposedSides && cell.z > 0 &&
        tileTypeIsWater(tileAt(GridPosition3 { cell.x, cell.y, cell.z - 1 }))) {
        water.sideBaseElevation -= config::waterDepthBelowGround;
    }
}

// Bits 0 to 3 follow sideOffsets and 4 to 7 follow cornerOffsets, as
// WaterShorelineEdge and WaterShorelineCorner have them.
uint32_t shorelineMaskForWaterCell(
    GridPosition3 cell,
    const auto& isShorelineAt)
{
    uint32_t mask = 0;
    for (std::size_t side = 0; side < sideOffsets.size(); ++side) {
        if (isShorelineAt(cell + sideOffsets[side])) mask |= 1U << side;
    }
    // Land at a corner shows only where neither side beside it has any.
    for (std::size_t corner = 0; corner < cornerOffsets.size(); ++corner) {
        const uint32_t besideCorner = 1U << corner | 1U << (corner + 3) % 4;
        if ((mask & besideCorner) == 0 && isShorelineAt(cell + cornerOffsets[corner])) {
            mask |= 1U << (4 + corner);
        }
    }
    return mask;
}
static_assert(waterShorelineBit(WaterShorelineEdge::NegativeY) == 1U << 0 &&
    waterShorelineBit(WaterShorelineEdge::NegativeX) == 1U << 3 &&
    waterShorelineBit(WaterShorelineCorner::NegativeXNegativeY) == 1U << 4 &&
    waterShorelineBit(WaterShorelineCorner::NegativeXPositiveY) == 1U << 7);

// A cell of water with the banks around it and the current of its stream, both
// as `waterTileAt` shows them. Null when the frame is full.
RenderFrameData::WaterSurface* appendWaterCell(
    RenderFrameData& frame,
    GridPosition3 cell,
    const auto& isShorelineAt,
    const auto& waterTileAt)
{
    auto* const water = appendWaterSurface(frame, cell, toVec2(cell));
    if (water != nullptr) {
        water->shorelineMask = shorelineMaskForWaterCell(cell, isShorelineAt);
        water->streamDirection = waterStreamFlowForCell(cell, waterTileAt);
        water->streamBoundaryMask =
            streamBoundaryMaskForWaterCell(cell, waterTileAt(cell), waterTileAt);
    }
    return water;
}

// A square of cells and how far each of their corners is from land, up to
// waterOffshoreLimitTiles. Its size is fixed so that a frame's water, however
// much there is, is measured square by square without the heap.
class OffshoreWindow {
public:
    static constexpr int cells = 32;
    static constexpr int limit = config::waterOffshoreLimitTiles;

    // From -limit up to cells + limit: the shore may lie outside the square.
    void setLand(int x, int y, bool land) { land_[landIndex(x, y)] = land; }
    void measure(int width, int height);
    // Corners run from 0 to cells.
    [[nodiscard]] float at(int x, int y) const { return distances_[index(x, y)]; }

private:
    static constexpr int landCells = cells + 2 * limit;

    [[nodiscard]] static constexpr std::size_t landIndex(int x, int y)
    {
        return static_cast<std::size_t>(y + limit) * landCells + static_cast<std::size_t>(x + limit);
    }
    [[nodiscard]] static constexpr std::size_t index(int x, int y)
    {
        return static_cast<std::size_t>(y) * (cells + 1) + static_cast<std::size_t>(x);
    }
    [[nodiscard]] bool landAt(int x, int y) const { return land_[landIndex(x, y)]; }

    std::array<bool, static_cast<std::size_t>(landCells) * landCells> land_ {};
    std::array<float, static_cast<std::size_t>(cells + 1) * (cells + 1)> distances_ {};
};

// Tells the frame's water how far each corner is from the shore. Call it once
// all the water is there; the strips that carry it to the horizon are open sea.
void setWaterOffshoreDistances(RenderFrameData& frame, const auto& isShorelineAt)
{
    const auto isCell = [](const RenderFrameData::WaterSurface& water) {
        return water.size.x == 1.0f && water.size.y == 1.0f;
    };
    constexpr int none = std::numeric_limits<int>::max();
    int layer = none;
    for (auto& water : frame.waterSurfaces) {
        if (isCell(water)) layer = std::min(layer, water.cell.z);
        else water.offshore.fill(static_cast<float>(OffshoreWindow::limit));
    }
    while (layer != none) {
        GridPosition first { none, none };
        GridPosition last { std::numeric_limits<int>::min(), std::numeric_limits<int>::min() };
        int nextLayer = none;
        for (const auto& water : frame.waterSurfaces) {
            if (!isCell(water)) continue;
            if (water.cell.z > layer) nextLayer = std::min(nextLayer, water.cell.z);
            if (water.cell.z != layer) continue;
            first = { std::min(first.x, water.cell.x), std::min(first.y, water.cell.y) };
            last = { std::max(last.x, water.cell.x), std::max(last.y, water.cell.y) };
        }
        for (int top = first.y; top <= last.y; top += OffshoreWindow::cells) {
            for (int left = first.x; left <= last.x; left += OffshoreWindow::cells) {
                const auto inWindow = [&](const RenderFrameData::WaterSurface& water) {
                    return isCell(water) && water.cell.z == layer &&
                        water.cell.x >= left && water.cell.x < left + OffshoreWindow::cells &&
                        water.cell.y >= top && water.cell.y < top + OffshoreWindow::cells;
                };
                if (std::ranges::none_of(frame.waterSurfaces, inWindow)) continue;
                OffshoreWindow window;
                constexpr int limit = OffshoreWindow::limit;
                // Measure just the part with water, still looking a full
                // limit beyond its last corner for land.
                const int width = std::min(OffshoreWindow::cells, last.x - left + 1);
                const int height = std::min(OffshoreWindow::cells, last.y - top + 1);
                for (int y = -limit; y < height + limit; ++y) {
                    for (int x = -limit; x < width + limit; ++x) {
                        window.setLand(x, y, isShorelineAt(GridPosition3 { left + x, top + y, layer }));
                    }
                }
                window.measure(width, height);
                for (auto& water : frame.waterSurfaces) {
                    if (!inWindow(water)) continue;
                    const int x = water.cell.x - left;
                    const int y = water.cell.y - top;
                    water.offshore = { window.at(x, y), window.at(x + 1, y),
                        window.at(x + 1, y + 1), window.at(x, y + 1) };
                }
            }
        }
        layer = nextLayer;
    }
}

void appendUnboundedWaterExterior(
    RenderFrameData& frame,
    uint32_t width,
    uint32_t height,
    uint32_t waterLayer,
    const auto& isShorelineAt,
    GridPosition origin = {})
{
    const int left = origin.x;
    const int top = origin.y;
    const int right = left + static_cast<int>(width);
    const int bottom = top + static_cast<int>(height);
    const int z = static_cast<int>(waterLayer);
    const auto appendExterior = [&](GridPosition3 cell, Vec2 position, Vec2 size, uint32_t shorelines) {
        if (auto* const water = appendWaterSurface(frame, cell, position, size)) {
            water->shorelineMask = shorelines;
            water->pickable = false;
        }
    };

    // Cells go on around the board until the shore is far enough for the
    // strips past them to be open sea. Land at the edge needs the most.
    const auto shoreInset = [&]() -> int {
        for (int inset = 0; inset < config::waterOffshoreLimitTiles; ++inset) {
            for (int y = top + inset; y < bottom - inset; ++y) {
                const bool wholeRow = y == top + inset || y == bottom - inset - 1;
                const int step = wholeRow ? 1 : std::max(right - left - 2 * inset - 1, 1);
                for (int x = left + inset; x < right - inset; x += step) {
                    if (isShorelineAt({ x, y, z })) return inset;
                }
            }
        }
        return config::waterOffshoreLimitTiles;
    }();
    const int rings = std::max(config::waterOffshoreLimitTiles - shoreInset, 1);
    for (int y = top - rings; y < bottom + rings; ++y) {
        const bool besideBoard = y >= top && y < bottom;
        for (int x = left - rings; x < right + rings; ++x) {
            if (besideBoard && x == left) x = right;
            const GridPosition3 cell { x, y, z };
            appendExterior(cell, toVec2(cell), { 1.0f, 1.0f }, shorelineMaskForWaterCell(cell, isShorelineAt));
        }
    }

    const float boardWidth = static_cast<float>(width);
    const float boardHeight = static_cast<float>(height);
    const float margin = std::max(
        std::max(boardWidth, boardHeight) *
            config::waterExteriorMarginScale,
        config::waterExteriorMinimumMarginTiles) + static_cast<float>(rings - 1);
    const float ring = static_cast<float>(rings);
    const float continuation = std::max(margin - ring, 0.0f);
    static_assert(config::waterExteriorMinimumMarginTiles > 1.0f);

    const auto appendContinuation = [&](Vec2 position, Vec2 size) {
        position += Vec2 { static_cast<float>(left), static_cast<float>(top) };
        appendExterior({ static_cast<int>(position.x), static_cast<int>(position.y), z },
            position, size, 0);
    };
    appendContinuation(
        { -margin, -margin },
        { continuation, boardHeight + margin * 2.0f });
    appendContinuation(
        { boardWidth + ring, -margin },
        { continuation, boardHeight + margin * 2.0f });
    appendContinuation(
        { -ring, -margin },
        { boardWidth + 2.0f * ring, continuation });
    appendContinuation(
        { -ring, boardHeight + ring },
        { boardWidth + 2.0f * ring, continuation });
}

// -------------------------------------------------------------- Ground splat

// The default paint of a puzzle, or of an overworld screen, with its numbered
// map if it has one. An empty location takes the shared map.
[[nodiscard]] GroundSplatTextures groundSplatTextures(
    const AssetManifest& manifest, std::optional<PuzzleId> location);
// The numbered maps belong to the shipped campaign, so other campaigns do
// without them.
[[nodiscard]] GroundSplatTextures overworldGroundSplatTextures(
    const AssetManifest& manifest, OverworldScreenId screen, bool useNumberedMaps);

// --------------------------------------------------------------- Decorations
//
// Decorations are authored objects rather than grid tiles, so both builders
// place them from the same list with the same rules; only the highlighting
// differs, which is what the trailing arguments are for.

RenderFrameData::Tile decorationVisual(
    const Puzzle::Decoration& decoration,
    const AssetManifest& manifest,
    bool preview,
    std::optional<std::size_t> editorIndex = std::nullopt,
    RenderFrameData::EditorDecorationHighlight highlight =
        RenderFrameData::EditorDecorationHighlight::None);

Vec3 decorationLightPosition(const Puzzle::Decoration& decoration);

struct DecorationView {
    std::optional<std::size_t> selected {};
    std::optional<std::size_t> hovered {};
    DecorationPickFilter pickFilter = DecorationPickFilter::None;
    // Null shows them all.
    const std::function<bool(GridPosition3)>* visibleCell = nullptr;
    GridPosition origin {};
};

void appendDecorations(
    RenderFrameData& frame,
    const std::vector<Puzzle::Decoration>& decorations,
    const AssetManifest& manifest,
    const DecorationView& view = {});

// ----------------------------------------------------------- Puzzle selector

void appendSelector(
    RenderFrameData& frame,
    const Puzzle::PuzzleSelector& selector,
    const AssetManifest& manifest,
    const std::function<PuzzleSelectorViewState(PuzzleId)>& stateFor,
    bool preview = false,
    bool pickable = false,
    std::optional<PuzzleSelectorViewState> instanceState = std::nullopt);

} // namespace sokoban::renderFrameParts
