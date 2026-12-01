#include "engine/render/IslandShadow.hpp"

#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/SceneDrawLanes.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <initializer_list>
#include <optional>

namespace sokoban {

namespace {

constexpr int gridWidth = static_cast<int>(islandShadowGridWidth);
constexpr int gridHeight = static_cast<int>(islandShadowGridHeight);
constexpr std::size_t nodeCount =
    static_cast<std::size_t>(gridWidth) * static_cast<std::size_t>(gridHeight);

// A node is the mean of this many samples a side, each of which asks
// whether its own sun ray meets a tile.
constexpr int samplesPerNode = 2;
constexpr int sampleWidth = gridWidth * samplesPerNode;
constexpr int sampleHeight = gridHeight * samplesPerNode;

// A view that sees more of the plane than nodes this size cover has no
// shadow: an island is a speck in it, and so would its shadow be.
constexpr float largestNode = 64.0f;

// The nodes the sky's reading of a place takes in on each side of it, and
// so the least the grid has to reach past what is asked of it.
constexpr float readingReach = 2.0f;

using Nodes = std::array<float, nodeCount>;

// The island is what casts into the sun's shadow map and stands still: the
// ground, the cliffs and whatever else of the board has no life of its own.
// A hero, a rock or a moving platform is left out, since it is small, it
// stands on the island, and with it the shadow would have to be worked out
// again on every frame it moves; so is an authored decoration, whose box is
// not its mesh's.
bool castsIslandShadow(const RenderFrameData::Tile& tile)
{
    return !tile.isEditorPreview && !tile.isResizePreview && !tile.pickOnly &&
        tile.renderableId == 0 && tile.animationInstanceId == 0 &&
        !tile.modelTransform && !isEnergyEffect(tile.effect) &&
        tile.size.x > 0.0f && tile.size.y > 0.0f && tile.height >= 0.0f;
}

// A stretch of heights; nothing when it ends before it begins.
struct Heights {
    float low = 0.0f;
    float high = 0.0f;
};

// The heights within `within` at which the sun ray that comes down at
// `place` is between `minimum` and `maximum`, on one axis. The ray stands at
// place - height * slope.
Heights heightsOver(
    float place, float slope, float minimum, float maximum, Heights within)
{
    if (std::abs(slope) < 1.0e-5f) {
        return place >= minimum && place <= maximum
            ? within
            : Heights { 1.0f, 0.0f };
    }
    const float one = (place - maximum) / slope;
    const float other = (place - minimum) / slope;
    return {
        std::max(within.low, std::min(one, other)),
        std::min(within.high, std::max(one, other)),
    };
}

// The first sample at or after a coordinate, and the last at or before it,
// along an axis of `count` samples `step` apart whose first stands half a
// step in from `origin`.
int firstSampleFrom(float coordinate, float origin, float step, int count)
{
    const float index = std::ceil((coordinate - origin) / step - 0.5f);
    return static_cast<int>(std::clamp(index, 0.0f, static_cast<float>(count)));
}

int lastSampleUpTo(float coordinate, float origin, float step, int count)
{
    const float index = std::floor((coordinate - origin) / step - 0.5f);
    return static_cast<int>(
        std::clamp(index, -1.0f, static_cast<float>(count - 1)));
}

// One pass of a box `halfWidth` nodes to each side, along rows or along
// columns. Past the grid there is no island.
void blur(const Nodes& from, Nodes& to, float halfWidth, bool alongRows)
{
    if (halfWidth <= 0.5f) {
        // The box is inside one node.
        to = from;
        return;
    }
    const int reach = static_cast<int>(std::ceil(halfWidth + 0.5f));
    const int length = alongRows ? gridWidth : gridHeight;
    const int lines = alongRows ? gridHeight : gridWidth;
    const std::size_t stride =
        alongRows ? 1U : static_cast<std::size_t>(gridWidth);
    const std::size_t lineStride =
        alongRows ? static_cast<std::size_t>(gridWidth) : 1U;
    for (int line = 0; line < lines; ++line) {
        const std::size_t start = static_cast<std::size_t>(line) * lineStride;
        for (int at = 0; at < length; ++at) {
            float sum = 0.0f;
            for (int offset = -reach; offset <= reach; ++offset) {
                const int source = at + offset;
                if (source < 0 || source >= length) {
                    continue;
                }
                // How much of the node the box lies over.
                const float centre = static_cast<float>(offset);
                const float share =
                    std::min(halfWidth, centre + 0.5f) -
                    std::max(-halfWidth, centre - 0.5f);
                if (share > 0.0f) {
                    sum += share *
                        from[start + static_cast<std::size_t>(source) * stride];
                }
            }
            to[start + static_cast<std::size_t>(at) * stride] =
                sum / (2.0f * halfWidth);
        }
    }
}

// Where a view's grid stands and what it is filled by: everything the lanes
// depend on besides the tiles.
struct Grid {
    Vec2 origin {};
    float node = 1.0f;
    Vec2 slope {};
    float plane = 0.0f;
    float softness = 0.0f;
    float strength = 0.0f;
    float below = 0.0f;
};

// Nothing when the frame has no island shadow to give this view.
std::optional<Grid> gridFor(
    const RenderFrameData& frame, const IslandShadowView& view)
{
    const RenderFrameData::Lighting::IslandShadow& shadow =
        frame.lighting.islandShadow;
    const float strength = std::clamp(shadow.strength, 0.0f, 1.0f);
    if (!shadow.enabled || strength <= 0.0f || !frame.skyCloudsEnabled ||
        frame.viewMode != RenderViewMode::Isometric3D ||
        !(view.maximum.x > view.minimum.x) ||
        !(view.maximum.y > view.minimum.y)) {
        return std::nullopt;
    }

    const Vec2 slope = cloudLightProjection(frame.lighting);
    const float plane = islandShadowPlaneHeight(frame.lighting);
    const float softness = std::max(shadow.softness, 0.0f);
    // The places the view can ask about, and around them the soft edge's
    // reach, inside which a tile still darkens one of them.
    const Vec2 minimum {
        view.minimum.x + plane * slope.x - softness,
        view.minimum.y + plane * slope.y - softness,
    };
    const Vec2 maximum {
        view.maximum.x + plane * slope.x + softness,
        view.maximum.y + plane * slope.y + softness,
    };
    // Room for all of that, for the reading's reach on either side and for
    // the node the grid's corner gives up to stand on the lattice.
    float node = 1.0f;
    const float spare = 2.0f * readingReach + 1.0f;
    while (maximum.x - minimum.x + spare * node >
               static_cast<float>(gridWidth) * node ||
           maximum.y - minimum.y + spare * node >
               static_cast<float>(gridHeight) * node) {
        node *= 2.0f;
        if (node > largestNode) {
            return std::nullopt;
        }
    }
    return Grid {
        // The nodes stand on a lattice of their own size wherever the view
        // is, so a pan takes nodes from one side and gives them to the
        // other and changes none in between.
        .origin = {
            std::floor(minimum.x / node - readingReach) * node,
            std::floor(minimum.y / node - readingReach) * node,
        },
        .node = node,
        .slope = slope,
        .plane = plane,
        .softness = softness,
        .strength = strength,
        .below = std::clamp(shadow.below, 0.0f, 1.0f),
    };
}

// All zero when no tile stands over the grid.
IslandShadowLanes fill(const RenderFrameData& frame, const Grid& grid)
{
    std::array<uint8_t, static_cast<std::size_t>(sampleWidth) *
        static_cast<std::size_t>(sampleHeight)> samples {};
    const float step = grid.node / static_cast<float>(samplesPerNode);
    const Vec2 slope = grid.slope;
    const Vec2 origin = grid.origin;
    const Vec2 end {
        origin.x + static_cast<float>(gridWidth) * grid.node,
        origin.y + static_cast<float>(gridHeight) * grid.node,
    };
    bool any = false;
    for (const RenderFrameData::Tile& tile : frame.tiles) {
        if (!castsIslandShadow(tile)) {
            continue;
        }
        const Heights body { tile.baseElevation, tile.baseElevation + tile.height };
        const Vec2 corner = tile.position;
        const Vec2 opposite {
            corner.x + tile.size.x,
            corner.y + tile.size.y,
        };
        // Where the tile's rays come down, from its foot's to its top's.
        // Most of a large island is nowhere near the grid.
        const float top =
            corner.y + std::min(body.low * slope.y, body.high * slope.y);
        const float bottom =
            opposite.y + std::max(body.low * slope.y, body.high * slope.y);
        if (bottom < origin.y || top > end.y ||
            opposite.x + std::max(body.low * slope.x, body.high * slope.x) <
                origin.x ||
            corner.x + std::min(body.low * slope.x, body.high * slope.x) >
                end.x) {
            continue;
        }
        const int firstY = firstSampleFrom(top, origin.y, step, sampleHeight);
        const int lastY = lastSampleUpTo(bottom, origin.y, step, sampleHeight);
        for (int y = firstY; y <= lastY; ++y) {
            // The heights at which this row's rays are over the tile, and
            // the stretch of the row the rays of those heights come down on.
            const float placeY =
                origin.y + (static_cast<float>(y) + 0.5f) * step;
            const Heights over =
                heightsOver(placeY, slope.y, corner.y, opposite.y, body);
            if (over.low > over.high) {
                continue;
            }
            const int firstX = firstSampleFrom(
                corner.x + std::min(over.low * slope.x, over.high * slope.x),
                origin.x, step, sampleWidth);
            const int lastX = lastSampleUpTo(
                opposite.x + std::max(over.low * slope.x, over.high * slope.x),
                origin.x, step, sampleWidth);
            uint8_t* const row = samples.data() +
                static_cast<std::size_t>(y) *
                    static_cast<std::size_t>(sampleWidth);
            for (int x = firstX; x <= lastX; ++x) {
                row[x] = 1;
                any = true;
            }
        }
    }
    if (!any) {
        return {};
    }

    Nodes nodes {};
    for (int y = 0; y < gridHeight; ++y) {
        for (int x = 0; x < gridWidth; ++x) {
            uint32_t met = 0;
            for (int sampleY = 0; sampleY < samplesPerNode; ++sampleY) {
                for (int sampleX = 0; sampleX < samplesPerNode; ++sampleX) {
                    met += samples[
                        static_cast<std::size_t>(y * samplesPerNode + sampleY) *
                            static_cast<std::size_t>(sampleWidth) +
                        static_cast<std::size_t>(x * samplesPerNode + sampleX)];
                }
            }
            nodes[static_cast<std::size_t>(y) *
                static_cast<std::size_t>(gridWidth) +
                static_cast<std::size_t>(x)] = static_cast<float>(met) /
                static_cast<float>(samplesPerNode * samplesPerNode);
        }
    }
    // Two passes of a box each way make a tent as wide to either side as
    // the soft edge: whole that far inside the outline, gone that far out.
    const float halfWidth = grid.softness / (2.0f * grid.node);
    Nodes scratch {};
    blur(nodes, scratch, halfWidth, true);
    blur(scratch, nodes, halfWidth, true);
    blur(nodes, scratch, halfWidth, false);
    blur(scratch, nodes, halfWidth, false);

    IslandShadowLanes lanes {
        .area = { origin.x, origin.y, 1.0f / grid.node, grid.strength },
        .plane = { slope.x, slope.y, grid.plane, grid.below },
    };
    for (std::size_t index = 0; index < nodeCount; ++index) {
        const auto byte = static_cast<uint32_t>(std::lround(
            std::clamp(nodes[index], 0.0f, 1.0f) * 255.0f));
        lanes.grid[index / 4U] |= byte << (8U * (index % 4U));
    }
    return lanes;
}

// One number for everything fill reads, so that a view whose grid has not
// moved over an island that has not changed is not filled again.
uint64_t keyOf(const RenderFrameData& frame, const Grid& grid)
{
    uint64_t key = 0x9e3779b97f4a7c15ULL;
    const auto mix = [&key](float value) {
        key ^= std::bit_cast<uint32_t>(value);
        key *= 0xff51afd7ed558ccdULL;
        key ^= key >> 29U;
    };
    for (float value : { grid.origin.x, grid.origin.y, grid.node,
             grid.slope.x, grid.slope.y, grid.plane, grid.softness,
             grid.strength, grid.below }) {
        mix(value);
    }
    for (const RenderFrameData::Tile& tile : frame.tiles) {
        if (!castsIslandShadow(tile)) {
            continue;
        }
        mix(tile.position.x);
        mix(tile.position.y);
        mix(tile.size.x);
        mix(tile.size.y);
        mix(tile.baseElevation);
        mix(tile.height);
    }
    return key;
}

float nodeAt(const IslandShadowLanes& lanes, int x, int y)
{
    if (x < 0 || y < 0 || x >= gridWidth || y >= gridHeight) {
        return 0.0f;
    }
    const std::size_t index = static_cast<std::size_t>(y) *
        static_cast<std::size_t>(gridWidth) + static_cast<std::size_t>(x);
    const uint32_t byte = (lanes.grid[index / 4U] >> (8U * (index % 4U))) & 0xffU;
    return static_cast<float>(byte) * (1.0f / 255.0f);
}

} // namespace

float islandShadowPlaneHeight(const RenderFrameData::Lighting& lighting)
{
    return -std::max(lighting.islandShadow.drop, 0.0f);
}

IslandShadowView islandShadowView(
    Vec2 boardMinimum,
    Vec2 boardMaximum,
    const std::optional<IslandShadowView>& seen)
{
    IslandShadowView view {
        .minimum = {
            boardMinimum.x - islandShadowReach,
            boardMinimum.y - islandShadowReach,
        },
        .maximum = {
            boardMaximum.x + islandShadowReach,
            boardMaximum.y + islandShadowReach,
        },
    };
    if (seen) {
        view.minimum.x = std::max(view.minimum.x, seen->minimum.x);
        view.minimum.y = std::max(view.minimum.y, seen->minimum.y);
        view.maximum.x = std::min(view.maximum.x, seen->maximum.x);
        view.maximum.y = std::min(view.maximum.y, seen->maximum.y);
    }
    return view;
}

IslandShadowLanes islandShadowLanes(
    const RenderFrameData& frame,
    const IslandShadowView& view)
{
    const std::optional<Grid> grid = gridFor(frame, view);
    return grid ? fill(frame, *grid) : IslandShadowLanes {};
}

const IslandShadowLanes& IslandShadowCache::lanes(
    const RenderFrameData& frame,
    const IslandShadowView& view)
{
    const std::optional<Grid> grid = gridFor(frame, view);
    if (!grid) {
        if (held_) {
            lanes_ = {};
            held_ = false;
        }
        return lanes_;
    }
    const uint64_t key = keyOf(frame, *grid);
    if (!held_ || key != key_) {
        lanes_ = fill(frame, *grid);
        key_ = key;
        held_ = true;
        ++fills_;
    }
    return lanes_;
}

float islandShadowCover(const IslandShadowLanes& lanes, Vec2 place)
{
    if (lanes.area.w <= 0.0f) {
        return 0.0f;
    }
    // In nodes, a node's centre on a whole number.
    const float gridX = (place.x - lanes.area.x) * lanes.area.z - 0.5f;
    const float gridY = (place.y - lanes.area.y) * lanes.area.z - 0.5f;
    if (gridX < -1.5f || gridY < -1.5f ||
        gridX > static_cast<float>(gridWidth) + 0.5f ||
        gridY > static_cast<float>(gridHeight) + 0.5f) {
        return 0.0f;
    }
    // The nearest node and the one to each side of it, weighed by the
    // quadratic B-spline: smooth across every node, with no crease where
    // the nearest node changes.
    const float nearestX = std::floor(gridX + 0.5f);
    const float nearestY = std::floor(gridY + 0.5f);
    const float fromX = gridX - nearestX;
    const float fromY = gridY - nearestY;
    const std::array<float, 3> weightX {
        0.5f * (0.5f - fromX) * (0.5f - fromX),
        0.75f - fromX * fromX,
        0.5f * (0.5f + fromX) * (0.5f + fromX),
    };
    const std::array<float, 3> weightY {
        0.5f * (0.5f - fromY) * (0.5f - fromY),
        0.75f - fromY * fromY,
        0.5f * (0.5f + fromY) * (0.5f + fromY),
    };
    float cover = 0.0f;
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            cover += weightX[static_cast<std::size_t>(x)] *
                weightY[static_cast<std::size_t>(y)] *
                nodeAt(lanes,
                    static_cast<int>(nearestX) + x - 1,
                    static_cast<int>(nearestY) + y - 1);
        }
    }
    return cover;
}

float islandShadowAlongRay(const IslandShadowLanes& lanes, Vec3 eye, Vec3 ray)
{
    const float plane = lanes.plane.z;
    if (lanes.area.w <= 0.0f || ray.z >= -0.001f || eye.z <= plane) {
        return 0.0f;
    }
    const float distance = (plane - eye.z) / ray.z;
    const Vec3 on {
        eye.x + ray.x * distance,
        eye.y + ray.y * distance,
        plane,
    };
    return islandShadowCover(lanes, {
        on.x + on.z * lanes.plane.x,
        on.y + on.z * lanes.plane.y,
    });
}

} // namespace sokoban
