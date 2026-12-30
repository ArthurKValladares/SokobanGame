#include "engine/PieceVisibility.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/Geometry.hpp"
#include "engine/Lookup.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/IsoScenePreparer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>

namespace sokoban {
namespace {

// Rays per side of a piece, along each edge.
constexpr int raysAcross = 8;

// The room that a tile takes up in its cell.
Aabb boxOf(TileType tile)
{
    const auto box = [](float inset, float height) {
        return Aabb { { inset, inset, 0.0f }, { 1.0f - inset, 1.0f - inset, height } };
    };
    if (tileTypeIsPortal(tile)) {
        // Just inside the edge that its oval is on.
        constexpr float thickness = 0.02f;
        const Vec2 edge = toVec2(portalEdgeOffset(tile));
        const Vec2 middle = Vec2 { 0.5f, 0.5f } + edge * (0.5f - thickness);
        const Vec2 half { edge.x == 0.0f ? 0.4f : thickness, edge.y == 0.0f ? 0.4f : thickness };
        return { { middle.x - half.x, middle.y - half.y, 0.1f }, { middle.x + half.x, middle.y + half.y, 1.5f } };
    }
    if (tileTypeIsPlayerStart(tile) || tile == TileType::Enemy) return box(0.22f, 0.85f);
    if (tileTypeIsButton(tile) || tileTypeIsLever(tile)) return box(0.25f, 0.6f);
    if (tile == TileType::LilyPad || tileTypeIsRail(tile)) return box(0.05f, 0.08f);
    if (tileTypeIsMinecart(tile)) return box(0.1f, 0.35f);
    if (tileTypeIsPowerup(tile)) return box(0.1f, 0.35f);
    if (tileTypeIsConveyor(tile)) return box(0.0f, 0.12f);
    if (tileTypeIsRotator(tile) || tileTypeIsLockPlate(tile)) return box(0.05f, 0.12f);
    if (tileTypeIsElevator(tile)) return box(0.0f, 0.1f);
    if (tileTypeIsPlate(tile)) return box(0.14f, tile == TileType::End ? 0.2f : 0.1f);
    if (tile == TileType::Gem) return box(0.18f, 0.8f);
    if (tileTypeIsMovableObject(tile)) return box(0.08f, tileTypeIsBeamEmitter(tile) || tileTypeIsMirror(tile) ? 0.8f : 0.88f);
    if (tile == TileType::Ladder) return box(0.15f, 1.0f);
    return box(0.0f, 1.0f);
}

// What cannot be seen through. A gate is a frame around light. Portals are
// apart, as only their front is dark.
bool hidesOthers(TileType tile)
{
    return !tileTypeIsWater(tile) && !tileTypeIsFence(tile) && !tileTypeIsPortal(tile) && !tileTypeIsGate(tile) &&
        tile != TileType::Ladder && tile != TileType::Ice && tile != TileType::Air &&
        (!tileTypeIsCrystal(tile) || tileTypeIsBeamEmitter(tile)) &&
        tile != TileType::CrumblingFloor && tile != TileType::GrateFloor;
}

bool canMove(TileType tile) { return tileTypeOccupiesBoardCell(tile) || tileTypeIsMinecart(tile); }

Aabb movedTo(Aabb box, GridPosition3 cell)
{
    const Vec3 offset = toVec3(cell);
    return { box.minimum + offset, box.maximum + offset };
}

// Whether the line from `from`, along `along` up to its end, meets a box.
bool meets(const Aabb& box, Vec3 from, Vec3 along)
{
    float enter = 0.0f;
    float leave = 1.0f;
    const auto clip = [&](float start, float step, float low, float high) {
        if (std::abs(step) < 1e-6f) return start > low && start < high;
        const float first = (low - start) / step;
        const float second = (high - start) / step;
        enter = std::max(enter, std::min(first, second));
        leave = std::min(leave, std::max(first, second));
        return enter < leave;
    };
    return clip(from.x, along.x, box.minimum.x, box.maximum.x) &&
        clip(from.y, along.y, box.minimum.y, box.maximum.y) &&
        clip(from.z, along.z, box.minimum.z, box.maximum.z);
}

// The upright oval of a portal (appendPortalVisual), on the edge of its cell.
struct Oval {
    Vec3 middle {};
    // From the front, which faces into the cell, to the back.
    Vec3 back {};
    Vec3 across {};

    static constexpr float halfWidth = 0.5f;
    static constexpr float halfHeight = 0.8f;

    Oval(TileType portal, GridPosition3 cell)
    {
        const Vec2 edge = toVec2(portalEdgeOffset(portal));
        back = { edge.x, edge.y, 0.0f };
        across = { -edge.y, edge.x, 0.0f };
        middle = toVec3(cell) + Vec3 { 0.5f, 0.5f, halfHeight } + back * 0.5f;
    }

    // Whether the way to the camera comes out of its front.
    [[nodiscard]] bool hides(Vec3 from, Vec3 toCamera) const
    {
        const float speed = dot(toCamera, back);
        const float distance = dot(middle - from, back);
        if (speed >= 0.0f || distance >= 0.0f || distance < speed) return false;
        const Vec3 crossing = from + toCamera * (distance / speed) - middle;
        const float x = dot(crossing, across) / halfWidth;
        const float z = crossing.z / halfHeight;
        return x * x + z * z < 1.0f;
    }
};

class Board {
public:
    explicit Board(const Puzzle::Definition& definition)
        : definition_(definition)
        , depth_(static_cast<int>(definition.layers.size()))
    {
        for (const auto& rows : definition.layers) {
            height_ = std::max(height_, static_cast<int>(rows.size()));
            for (const auto& row : rows) width_ = std::max(width_, static_cast<int>(row.size()));
        }
        blocks_.resize(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) *
            static_cast<std::size_t>(depth_));
        authored::forEachCell(definition.layers, [&](GridPosition3 cell, char symbol) {
            const TileType tile = charToTileType(symbol).value_or(TileType::Air);
            if (hidesOthers(tile)) blocks_[indexOf(cell)] = { movedTo(boxOf(tile), cell), canMove(tile) };
            if (tileTypeIsPortal(tile)) portals_.emplace_back(tile, cell);
        });
        for (const auto& plate : definition.plates) {
            if (tileTypeIsPortal(plate.tile)) portals_.emplace_back(plate.tile, plate.cell);
        }
        placeCamera();
    }

    [[nodiscard]] std::vector<PieceView> pieces() const
    {
        std::vector<PieceView> result;
        const auto look = [&](GridPosition3 cell, TileType tile) {
            if (tileTypeHasInteractionOutline(tile)) result.push_back(view(cell, tile));
        };
        authored::forEachCell(definition_.layers, [&](GridPosition3 cell, char symbol) {
            look(cell, charToTileType(symbol).value_or(TileType::Air));
            if (const auto* plate = findIn(definition_.plates, cell, &Puzzle::Plate::cell)) look(cell, plate->tile);
        });
        return result;
    }

private:
    struct Block {
        std::optional<Aabb> box;
        bool movable = false;
    };

    [[nodiscard]] std::size_t indexOf(GridPosition3 cell) const
    {
        return static_cast<std::size_t>((cell.z * height_ + cell.y) * width_ + cell.x);
    }

    void placeCamera()
    {
        RenderFrameData frame;
        frame.boardWidth = static_cast<uint32_t>(width_);
        frame.boardHeight = static_cast<uint32_t>(height_);
        frame.boardDepth = static_cast<uint32_t>(depth_);
        const auto framed = definition_.zoom ? definition_.zoom : Puzzle::automaticZoom(definition_);
        if (framed) frame.cameraExtent = RenderFrameBuilder::cameraExtent(*framed);
        const CameraAngles angles = definition_.cameraAngles.value_or(CameraAngles {});
        frame.cameraPitchDegrees = angles.pitchDegrees;
        frame.cameraYawDegrees = angles.yawDegrees;
        camera_ = isoCameraPosition(frame);
    }

    [[nodiscard]] PieceView view(GridPosition3 cell, TileType tile) const
    {
        const Aabb box = movedTo(boxOf(tile), cell);
        double all = 0.0;
        double seen = 0.0;
        double seenPastUnits = 0.0;
        const auto lookAtSide = [&](Vec3 corner, Vec3 right, Vec3 up, Vec3 normal) {
            const Vec3 toCamera = camera_ - (corner + (right + up) * 0.5f);
            // As much of the picture as the side takes up.
            const float facing = dot(normal, normalize(toCamera)) * length(right) * length(up);
            if (facing <= 0.0f) return;
            for (int row = 0; row < raysAcross; ++row) {
                for (int column = 0; column < raysAcross; ++column) {
                    const float across = (static_cast<float>(column) + 0.5f) / static_cast<float>(raysAcross);
                    const float along = (static_cast<float>(row) + 0.5f) / static_cast<float>(raysAcross);
                    const auto [units, fixed] = whatHides(corner + right * across + up * along, cell);
                    all += facing;
                    if (!units && !fixed) seen += facing;
                    if (!fixed) seenPastUnits += facing;
                }
            }
        };
        const Vec3 low = box.minimum;
        const Vec3 size = box.maximum - box.minimum;
        const Vec3 x { size.x, 0.0f, 0.0f };
        const Vec3 y { 0.0f, size.y, 0.0f };
        const Vec3 z { 0.0f, 0.0f, size.z };
        lookAtSide(low + z, x, y, { 0.0f, 0.0f, 1.0f });
        lookAtSide(low, x, z, { 0.0f, -1.0f, 0.0f });
        lookAtSide(low + y, x, z, { 0.0f, 1.0f, 0.0f });
        lookAtSide(low, y, z, { -1.0f, 0.0f, 0.0f });
        lookAtSide(low + x, y, z, { 1.0f, 0.0f, 0.0f });
        PieceView result { .cell = cell, .tile = tile };
        if (all > 0.0) {
            result.visible = static_cast<float>(seen / all);
            result.visiblePastUnits = static_cast<float>(seenPastUnits / all);
        }
        return result;
    }

    struct Hidden {
        bool byUnits = false;
        bool byFixed = false;
    };
    // What is between a point of a piece and the camera.
    [[nodiscard]] Hidden whatHides(Vec3 point, GridPosition3 own) const
    {
        const Vec3 toCamera = camera_ - point;
        if (toCamera.z <= 0.0f) return {};
        if (std::ranges::any_of(portals_, [&](const Oval& portal) { return portal.hides(point, toCamera); }))
            return { .byFixed = true };
        // Nothing is higher than the board.
        const float reach = std::min(1.0f, (static_cast<float>(depth_) - point.z) / toCamera.z);
        const Vec3 along = toCamera * std::max(reach, 0.0f);
        const Vec3 end = point + along;
        const auto from = [](float a, float b) { return std::max(static_cast<int>(std::floor(std::min(a, b))), 0); };
        const auto to = [](float a, float b, int size) {
            return std::min(static_cast<int>(std::floor(std::max(a, b))), size - 1);
        };
        Hidden hidden;
        for (int z = from(point.z, end.z); z <= to(point.z, end.z, depth_); ++z) {
            for (int y = from(point.y, end.y); y <= to(point.y, end.y, height_); ++y) {
                for (int x = from(point.x, end.x); x <= to(point.x, end.x, width_); ++x) {
                    const GridPosition3 cell { x, y, z };
                    const Block& block = blocks_[indexOf(cell)];
                    if (!block.box || cell == own || !meets(*block.box, point, along)) continue;
                    (block.movable ? hidden.byUnits : hidden.byFixed) = true;
                    if (hidden.byFixed) return hidden;
                }
            }
        }
        return hidden;
    }

    const Puzzle::Definition& definition_;
    int width_ = 0;
    int height_ = 0;
    int depth_ = 0;
    std::vector<Block> blocks_;
    std::vector<Oval> portals_;
    Vec3 camera_ {};
};

} // namespace

std::vector<PieceView> pieceViews(const Puzzle::Definition& definition)
{
    return definition.layers.empty() ? std::vector<PieceView> {} : Board(definition).pieces();
}

} // namespace sokoban
