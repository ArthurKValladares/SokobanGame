#pragma once

#include "engine/AnimationCatalog.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/TileTypes.hpp"
#include "engine/TileVisualGeometry.hpp"
#include "engine/render/WaterGeometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

// The parts of a render frame that both builders build.
//
// `RenderFrameBuilder.cpp` used to hold the gameplay builder and the editor
// builder in one file, in two anonymous namespaces, and the review recorded it
// as "two independent builders that happen to be typed into one". That was
// wrong: the editor calls sixteen of the gameplay helpers directly and pulls in
// six more transitively - 22 of 40 definitions and 718 of 1698 lines, 42% of
// the helper code. They were never independent; they were one shared layer with
// two entry points sitting on top of it, and nothing said which was which.
//
// This header is that layer, named. What is left in each builder is the part
// that genuinely differs: gameplay places actors, mirrors and the static world;
// the editor places the same water, ladders, decorations and selector against a
// document being edited, with previews and pick targets.
//
// Everything here is internal to those two translation units. It lives in its
// own namespace rather than in `sokoban` because these names - `shade`,
// `animationFor`, `includeCameraCell` - are the kind that collide, and they
// had internal linkage before this split.
//
// Templates take the tile or shoreline lookup as a parameter because gameplay
// asks the board and the editor asks the document under edit. That is the only
// thing the two callers disagree about, so it is the only thing parameterised.

namespace sokoban::renderFrameParts {

void applyGroundSplat(
    RenderFrameData& frame, RenderFrameData::Tile& tile, const AssetManifest& manifest,
    const std::vector<Puzzle::GroundSplat>& splats,
    const std::vector<Puzzle::GroundPaint>& paint,
    GridPosition origin = {}, bool showColors = false, OverworldScreenId screen = 0,
    std::span<const GroundMaskPreview> previews = {},
    // The rock of a tile that is not placed yet, instead of its cell's.
    std::optional<GroundRock> rock = std::nullopt);

// ---------------------------------------------- Small shared shaping helpers
//
// Used by both builders and by `tileVisual`. `shade` in particular is called
// from every face-appending helper below, which is why it sits first.

Vec4 shade(Vec4 color, float multiplier);

inline void applyAuthoredTileRotation(RenderFrameData::Tile& tile, uint32_t quarterTurns)
{
    tile.authoredRotationQuarterTurns = quarterTurns % 4;
    tile.modelRotationQuarterTurns =
        (tile.modelRotationQuarterTurns + tile.authoredRotationQuarterTurns) % 4;
}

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

uint32_t facingQuarterTurns(MoveDirection direction);

// --------------------------------------------------------- Animation lookups
//
// A frame names animations by catalogue use, not by index, so both builders
// have to resolve the same fallbacks the same way.

RenderAnimation animationFor(
    const AnimationCatalog* catalog,
    AnimationUse use,
    RenderAnimation fallback);

float animationTimeFor(
    const AnimationCatalog* catalog,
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
    RenderAnimation idleAnimation,
    float animationTimeSeconds,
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
    constexpr std::array<GridPosition, 4> offsets {
        GridPosition { 0, -1 },
        GridPosition { 1, 0 },
        GridPosition { 0, 1 },
        GridPosition { -1, 0 },
    };
    for (GridPosition offset : offsets) {
        const GridPosition3 groundCell {
            ladderCell.x + offset.x,
            ladderCell.y + offset.y,
            ladderCell.z,
        };
        if (tileTypeIsGround(tileAt(groundCell))) {
            appendLadderSegment(frame, ladderCell, groundCell, manifest, preview);
        }
    }
}

// --------------------------------------------------------------------- Water
//
// The largest shared group, and the reason this header exists at all: every
// one of these is called from the gameplay builder and from the editor, and
// the three shaped as templates take a predicate because gameplay asks the
// board and the editor asks the document under edit.

void appendWaterSurface(
    RenderFrameData& frame,
    GridPosition3 cell,
    Vec2 position,
    Vec2 size,
    bool editorPreview = false,
    uint32_t shorelineMask = 0,
    bool pickable = true,
    uint32_t streamDirection = 0,
    uint32_t streamBoundaryMask = 0);

void appendWaterCellSurface(
    RenderFrameData& frame,
    GridPosition3 cell,
    bool editorPreview = false,
    uint32_t shorelineMask = 0,
    bool pickable = true,
    uint32_t streamDirection = 0,
    uint32_t streamBoundaryMask = 0);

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
    constexpr std::array<GridPosition, 4> offsets {
        GridPosition { 0, -1 }, GridPosition { 1, 0 },
        GridPosition { 0, 1 }, GridPosition { -1, 0 },
    };
    uint32_t incoming = 0;
    uint32_t sideFeeders = 0;
    for (uint32_t direction = 1; direction <= offsets.size(); ++direction) {
        const GridPosition offset = offsets[direction - 1];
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
            tile.baseElevation += -1.0f + config::lilyPadRideHeight +
                (floating ? -config::waterDepthBelowGround +
                    lilyPadBob({ static_cast<float>(pad->x), static_cast<float>(pad->y) }, timeSeconds)
                    : 0.0f);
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
    constexpr std::array<GridPosition, 4> offsets {
        GridPosition { 0, -1 }, GridPosition { 1, 0 },
        GridPosition { 0, 1 }, GridPosition { -1, 0 },
    };
    const uint32_t flow = waterStreamFlowForCell(cell, renderedTileAt);
    const uint32_t entrance = ((flow - 1) % 4 + 2) % 4;
    const uint32_t exit = waterStreamDirectionForTile(tile) - 1;
    uint32_t mask = 0;
    for (std::size_t edge = 0; edge < offsets.size(); ++edge) {
        const GridPosition3 neighbor { cell.x + offsets[edge].x,
            cell.y + offsets[edge].y, cell.z };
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

RenderFrameData::WaterGridBounds waterGridBoundsFor(
    const std::optional<RenderFrameData::CameraExtent>& gameplayExtent);

// A bank fills the narrow strip above the waterline. At an open edge the
// water itself has a side below the waterline, drawn with its surface.
void appendWaterCellEdges(
    RenderFrameData& frame,
    RenderFrameData::WaterSurface& water,
    const auto& tileAt)
{
    constexpr std::array<GridPosition, 4> offsets {{
        { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 },
    }};
    constexpr std::array<Vec3, 4> normals {{
        { 0, -1, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { -1, 0, 0 },
    }};
    constexpr std::array<float, 4> shades { 0.92f, 0.82f, 0.70f, 0.82f };
    const auto cell = water.cell;
    const float x = water.position.x;
    const float y = water.position.y;
    const float z = water.elevation;
    const std::array<Vec3, 4> corners {{
        { x, y, z }, { x + 1, y, z }, { x + 1, y + 1, z }, { x, y + 1, z },
    }};
    for (std::size_t side = 0; side < offsets.size(); ++side) {
        const auto adjacent = tileAt(GridPosition3 {
            cell.x + offsets[side].x, cell.y + offsets[side].y, cell.z });
        if (tileTypeIsWater(adjacent)) continue;
        if (!tileTypeIsSolidBlock(adjacent)) {
            water.exposedSides |= 1U << side;
            continue;
        }
        if (water.isEditorPreview) continue;
        const Vec3 a = corners[side];
        const Vec3 b = corners[(side + 1) % corners.size()];
        const float top = static_cast<float>(cell.z + 1);
        frame.isoFaces.push_back({
            .vertices = { a, b, Vec3 { b.x, b.y, top }, Vec3 { a.x, a.y, top } },
            .normal = normals[side],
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

uint32_t shorelineMaskForWaterCell(
    GridPosition3 cell,
    const auto& isShorelineAt)
{
    struct Neighbor {
        GridPosition offset;
        WaterShorelineEdge edge;
    };
    constexpr std::array<Neighbor, 4> neighbors {
        Neighbor { { 0, -1 }, WaterShorelineEdge::NegativeY },
        Neighbor { { 1, 0 }, WaterShorelineEdge::PositiveX },
        Neighbor { { 0, 1 }, WaterShorelineEdge::PositiveY },
        Neighbor { { -1, 0 }, WaterShorelineEdge::NegativeX },
    };

    uint32_t mask = 0;
    std::array<bool, 4> shorelineEdges {};
    std::size_t neighborIndex = 0;
    for (const Neighbor& neighbor : neighbors) {
        const bool shoreline = isShorelineAt({
            cell.x + neighbor.offset.x,
            cell.y + neighbor.offset.y,
            cell.z,
        });
        shorelineEdges[neighborIndex++] = shoreline;
        if (shoreline) {
            mask |= waterShorelineBit(neighbor.edge);
        }
    }

    struct Corner {
        GridPosition offset;
        std::size_t firstEdge;
        std::size_t secondEdge;
        WaterShorelineCorner corner;
    };
    constexpr std::array<Corner, 4> corners {
        Corner {
            { -1, -1 },
            3,
            0,
            WaterShorelineCorner::NegativeXNegativeY,
        },
        Corner {
            { 1, -1 },
            1,
            0,
            WaterShorelineCorner::PositiveXNegativeY,
        },
        Corner {
            { 1, 1 },
            1,
            2,
            WaterShorelineCorner::PositiveXPositiveY,
        },
        Corner {
            { -1, 1 },
            3,
            2,
            WaterShorelineCorner::NegativeXPositiveY,
        },
    };
    for (const Corner& corner : corners) {
        if (!shorelineEdges[corner.firstEdge] &&
            !shorelineEdges[corner.secondEdge] &&
            isShorelineAt({
                cell.x + corner.offset.x,
                cell.y + corner.offset.y,
                cell.z,
            })) {
            mask |= waterShorelineBit(corner.corner);
        }
    }
    return mask;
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
    void measure();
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
                for (int y = -limit; y < OffshoreWindow::cells + limit; ++y) {
                    for (int x = -limit; x < OffshoreWindow::cells + limit; ++x) {
                        window.setLand(x, y, isShorelineAt(GridPosition3 { left + x, top + y, layer }));
                    }
                }
                window.measure();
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
    bool editorPreview,
    const auto& isShorelineAt,
    GridPosition origin = {})
{
    const int left = origin.x;
    const int top = origin.y;
    const int right = left + static_cast<int>(width);
    const int bottom = top + static_cast<int>(height);
    const int z = static_cast<int>(waterLayer);
    auto appendExteriorCell = [&](int x, int y) {
        const GridPosition3 cell { x, y, z };
        appendWaterCellSurface(
            frame,
            cell,
            editorPreview,
            shorelineMaskForWaterCell(cell, isShorelineAt),
            false);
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
            appendExteriorCell(x, y);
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

    auto appendContinuation = [&](Vec2 position, Vec2 size) {
        position += Vec2 { static_cast<float>(left), static_cast<float>(top) };
        appendWaterSurface(
            frame,
            { static_cast<int>(position.x),
              static_cast<int>(position.y),
              z },
            position,
            size,
            editorPreview,
            0,
            false);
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

// ------------------------------------------------------------- Camera extent
//
// What the camera has to contain. Templated over the tile lookup for the same
// reason the ladder helper is.

void includeCameraCell(
    std::optional<RenderFrameData::CameraExtent>& extent,
    GridPosition3 cell);

template <typename TileAt>
std::optional<RenderFrameData::CameraExtent> gameplayExtentForTiles(
    uint32_t width,
    uint32_t height,
    uint32_t depth,
    TileAt tileAt)
{
    std::optional<RenderFrameData::CameraExtent> extent;
    for (uint32_t z = 0; z < depth; ++z) {
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                if (tileTypeAffectsCameraFit(tileAt(x, y, z))) {
                    includeCameraCell(
                        extent,
                        {
                            static_cast<int>(x),
                            static_cast<int>(y),
                            static_cast<int>(z),
                        });
                }
            }
        }
    }
    return extent;
}

// -------------------------------------------------------------- Ground splat

// Ground splat textures are optional: a manifest without them leaves the ids
// unset and ground falls back to the flat tile color. `location` selects that
// puzzle's splat map; an empty location (the editor) takes the shared map.
[[nodiscard]] GroundSplatTextures groundSplatTextures(
    const AssetManifest& manifest,
    std::optional<PuzzleId> location);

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

void appendDecorations(
    RenderFrameData& frame,
    const std::vector<Puzzle::Decoration>& decorations,
    const AssetManifest& manifest,
    std::optional<std::size_t> selected = std::nullopt,
    std::optional<std::size_t> hovered = std::nullopt,
    DecorationPickFilter pickFilter = DecorationPickFilter::None,
    const std::function<bool(GridPosition3)>& visibleCell = {},
    GridPosition origin = {});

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
