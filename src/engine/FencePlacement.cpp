#include "engine/FencePlacement.hpp"

#include "engine/CliffWallGeometry.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>

namespace sokoban::fencePlacement {
namespace {

using Decoration = Puzzle::Decoration;
// Where a section starts and stops: its first end is the one toward the
// previous side of the tile, its second the one toward the next.
using Ends = std::array<Vec2, 2>;

constexpr float tolerance = .0002f;
constexpr std::size_t sideCount = sideOffsets.size();

bool includes(uint8_t sides, std::size_t side)
{
    return (sides & (1U << side)) != 0;
}

// The side that `side` meets at one of its ends.
std::size_t sideAt(std::size_t side, std::size_t end)
{
    return (side + (end == 0 ? 3 : 1)) % sideCount;
}

// The point `u` of the way along a side of the unit tile, moved `inset` into it.
Vec2 edgePoint(std::size_t side, float u, float inset = 0)
{
    const Vec2 edge = side == 0 ? Vec2 { u, 0 }
        : side == 1             ? Vec2 { 1, u }
        : side == 2             ? Vec2 { 1 - u, 1 }
                                : Vec2 { 0, 1 - u };
    return edge - toVec2(sideOffsets[side]) * inset;
}

bool samePlace(Vec3 a, Vec3 b)
{
    return approximately(a.x, b.x, tolerance) && approximately(a.y, b.y, tolerance) &&
        approximately(a.z, b.z, tolerance);
}

// A section looks the same turned around.
bool sameLine(float yaw, float otherYaw, float within = tolerance)
{
    return approximately(std::remainder(yaw - otherYaw, 180.0f), 0.0f, within);
}

float sideYaw(std::size_t side)
{
    return static_cast<float>(side) * 90.0f;
}

// The pieces of one brush stroke.
struct Pieces {
    const std::vector<Decoration>& placed;
    const TileDecorations::Brush& brush;
    float elevation = 0;
    // How the sections and posts lean, and how much taller that makes them.
    float tilt = 0;
    float height = 1;
    std::vector<Decoration> added {};

    [[nodiscard]] bool have(const auto& matches) const
    {
        return std::ranges::any_of(placed, matches) || std::ranges::any_of(added, matches);
    }

    [[nodiscard]] Decoration section(const Ends& ends) const
    {
        const Vec2 span = ends[1] - ends[0];
        const Vec2 middle = (ends[0] + ends[1]) * .5f;
        return {
            .model = std::string(TileDecorations::modelName(brush)),
            .position = { middle.x, middle.y, elevation },
            .rotationDegrees = { tilt, 0, radiansToDegrees(std::atan2(span.y, span.x)) },
            .scale = { std::sqrt(dot(span, span)), 1, height },
        };
    }

    // Adds a section and the posts at its ends, but none that is there already.
    void add(const Decoration& section, const Ends& ends)
    {
        if (!have([&](const Decoration& other) { return sameSection(other, section); })) {
            added.push_back(section);
        }
        for (const Vec2 end : ends) {
            const Vec3 position { end.x, end.y, elevation };
            if (have([&](const Decoration& other) {
                    return TileDecorations::isFencePost(other.model) && samePlace(other.position, position);
                })) continue;
            added.push_back({
                .model = std::string(TileDecorations::postModel(brush.style, brush.variant)),
                .position = position,
                .rotationDegrees = section.rotationDegrees,
                .scale = { 1, 1, height },
            });
        }
    }

    [[nodiscard]] static bool sameSection(const Decoration& a, const Decoration& b)
    {
        return TileDecorations::isFenceSlats(a.model) && samePlace(a.position, b.position) &&
            approximately(a.scale.x, b.scale.x, tolerance) &&
            sameLine(a.rotationDegrees.z, b.rotationDegrees.z);
    }
};

// Fence timbers are rigid meshes. On a wall they follow the broad rock face
// with a small inward lean, keeping the thin slats outside its seam collars.
class WallFence {
public:
    WallFence(const std::vector<Decoration>& placed, const TileDecorations::Brush& brush,
        GridPosition3 wall, const Puzzle::LayerRows& layers)
        : layers_(layers)
        , wall_(wall)
        , pieces_ { .placed = placed, .brush = brush, .elevation = static_cast<float>(wall.z) }
    {
    }

    std::vector<Decoration> build()
    {
        if (!isWall(wall_)) return {};
        for (std::size_t side = 0; side < sideCount; ++side) {
            if (!isWall(wall_ + sideOffsets[side])) exposed_ |= static_cast<uint8_t>(1U << side);
        }
        covered_ = TileDecorations::edgeMask(pieces_.brush) & exposed_;
        if (covered_ == 0) return {};

        const bool cliff = tileTypeIsCliffWall(Puzzle::authoredTile(layers_, wall_));
        chamfer_ = cliff ? cliffWallCornerTaperRadius * .25f : .018f;
        // One lean for both cliff versions preserves full-height post joins
        // when neighboring tiles have different ones.
        const float lean = cliff ? cliffWallCornerTaperAmounts[1] * .5f : 0.0f;
        pieces_.tilt = -radiansToDegrees(std::atan(lean));
        pieces_.height = std::sqrt(1.0f + lean * lean);
        for (std::size_t side = 0; side < sideCount; ++side) faces_[side] = face(side);
        for (std::size_t side = 0; side < sideCount; ++side) {
            if (includes(covered_, side)) pieces_.add(faces_[side].section, faces_[side].ends);
        }
        for (std::size_t side = 0; side < sideCount; ++side) joinOutwardBend(side);
        for (std::size_t side = 0; side < sideCount; ++side) {
            if (!includes(covered_, side)) continue;
            for (std::size_t end = 0; end < 2; ++end) joinInwardBend(side, end);
        }
        return std::move(pieces_.added);
    }

private:
    // The section on one side of the wall, placed or to be.
    struct Face {
        Decoration section;
        Ends ends {};
        bool present = false;
    };

    // Shared clearance lets stone and cliff sections meet at one post.
    static constexpr float clearance = .06f;

    [[nodiscard]] bool isWall(GridPosition3 cell) const
    {
        return tileTypeIsWall(Puzzle::authoredTile(layers_, cell));
    }

    // The section already on a face, if any. It may have been shortened at a
    // convex corner, or extended to an older neighbor's end. Decorations moved
    // or scaled freely are outside this narrow band.
    [[nodiscard]] const Decoration* placedOn(GridPosition3 wall, std::size_t side) const
    {
        const Vec2 center = toVec2(wall) + edgePoint(side, .5f) + toVec2(sideOffsets[side]) * clearance;
        const bool alongX = side % 2 == 0;
        const auto found = std::ranges::find_if(pieces_.placed, [&](const Decoration& other) {
            return TileDecorations::isFenceSlats(other.model) &&
                approximately(other.position.z, static_cast<float>(wall.z), tolerance) &&
                approximately(other.rotationDegrees.y, 0.0f, tolerance) &&
                sameLine(other.rotationDegrees.z, sideYaw(side)) &&
                other.scale.x >= .88f && other.scale.x <= 1.1f &&
                approximately(other.position.x, center.x, alongX ? .06f : tolerance) &&
                approximately(other.position.y, center.y, alongX ? tolerance : .06f);
        });
        return found == pieces_.placed.end() ? nullptr : &*found;
    }

    [[nodiscard]] static Ends endsOf(const Decoration& section, std::size_t side)
    {
        const float yaw = degreesToRadians(section.rotationDegrees.z);
        Vec2 halfSpan { std::cos(yaw) * section.scale.x * .5f, std::sin(yaw) * section.scale.x * .5f };
        if (dot(halfSpan, edgePoint(side, 1) - edgePoint(side, 0)) < 0) halfSpan = -halfSpan;
        const Vec2 center = xy(section.position);
        return { center - halfSpan, center + halfSpan };
    }

    [[nodiscard]] Face face(std::size_t side) const
    {
        if (const Decoration* placed = placedOn(wall_, side)) {
            // Wall edits can change the expected chamfer. Existing timbers
            // keep their authored transforms and terminal posts.
            return { *placed, endsOf(*placed, side), true };
        }
        Face face;
        for (std::size_t end = 0; end < 2; ++end) {
            // Only exposed convex corners are chamfered. Hidden neighbor joins
            // end exactly at the cell seam, so an arbitrarily long run shares
            // one post there rather than leaving gaps or double posts.
            const std::size_t adjacent = sideAt(side, end);
            const bool corner = includes(exposed_, adjacent);
            const float inset = corner ? chamfer_ : 0.0f;
            face.ends[end] = toVec2(wall_) + edgePoint(side, end == 0 ? inset : 1.0f - inset) +
                toVec2(sideOffsets[side]) * clearance;
            if (corner) continue;
            if (const Decoration* neighbor = placedOn(wall_ + sideOffsets[adjacent], side)) {
                const Vec2 join = endsOf(*neighbor, side)[1 - end];
                const Vec2 gap = join - face.ends[end];
                if (dot(gap, gap) <= .09f * .09f) face.ends[end] = join;
            }
        }
        face.section = pieces_.section(face.ends);
        face.present = includes(covered_, side) ||
            std::ranges::any_of(pieces_.placed, [&](const Decoration& other) {
                return Pieces::sameSection(other, face.section);
            });
        return face;
    }

    // Closes the chamfered corner between a side and the next one.
    void joinOutwardBend(std::size_t side)
    {
        const std::size_t next = sideAt(side, 1);
        if (!includes(exposed_, side) || !includes(exposed_, next) ||
            (!includes(covered_, side) && !includes(covered_, next)) ||
            !faces_[side].present || !faces_[next].present) return;
        const Ends ends { faces_[side].ends[1], faces_[next].ends[0] };
        pieces_.add(pieces_.section(ends), ends);
    }

    // At an inward bend, the incident faces belong to two different wall
    // cells. Bridges their terminal posts across the small empty notch.
    void joinInwardBend(std::size_t side, std::size_t end)
    {
        const std::size_t adjacent = sideAt(side, end);
        if (includes(exposed_, adjacent)) return;
        const GridPosition3 otherWall = wall_ + sideOffsets[side] + sideOffsets[adjacent];
        if (!isWall(otherWall)) return;
        const std::size_t otherSide = (adjacent + 2) % sideCount;
        const Decoration* other = placedOn(otherWall, otherSide);
        if (!other) return;

        const Vec2 corner = toVec2(wall_) + edgePoint(side, static_cast<float>(end));
        const Vec2 target = corner + toVec2(sideOffsets[otherSide]) * clearance;
        const Ends otherEnds = endsOf(*other, otherSide);
        const Vec2 firstGap = otherEnds[0] - target;
        const Vec2 secondGap = otherEnds[1] - target;
        Ends ends { faces_[side].ends[end],
            dot(firstGap, firstGap) < dot(secondGap, secondGap) ? otherEnds[0] : otherEnds[1] };
        const Vec2 gap = ends[1] - ends[0];
        if (dot(gap, gap) > .15f * .15f || dot(gap, gap) < tolerance * tolerance) return;
        // Keep the panel's lean toward the supporting walls for either
        // painting order around this concave corner.
        const Vec2 inward = toVec2(sideOffsets[adjacent] - sideOffsets[side]);
        if (dot(Vec2 { -gap.y, gap.x }, inward) < 0) std::swap(ends[0], ends[1]);
        pieces_.add(pieces_.section(ends), ends);
    }

    const Puzzle::LayerRows& layers_;
    GridPosition3 wall_;
    Pieces pieces_;
    // How far a section stops short of a convex corner.
    float chamfer_ = 0;
    uint8_t exposed_ = 0;
    uint8_t covered_ = 0;
    std::array<Face, sideCount> faces_;
};

} // namespace

std::vector<Puzzle::Decoration> onGround(const std::vector<Puzzle::Decoration>& placed,
    const TileDecorations::Brush& brush, GridPosition3 cell)
{
    // The posts are inset as far from the edge's ends as the line is from the
    // edge, so two edges of a tile meet at one corner post.
    constexpr float inset = TileDecorations::groundFenceInset;
    const uint8_t covered = TileDecorations::edgeMask(brush);
    Pieces pieces { .placed = placed, .brush = brush, .elevation = static_cast<float>(cell.z) };
    const auto level = [&](const Decoration& other) {
        return approximately(other.position.z, pieces.elevation, tolerance);
    };
    for (std::size_t side = 0; side < sideCount; ++side) {
        if (!includes(covered, side)) continue;
        const auto edge = [&](float u) { return toVec2(cell) + edgePoint(side, u, inset); };
        Ends ends { edge(inset), edge(1 - inset) };
        const Vec2 along = edge(1) - edge(0);
        const Vec2 across { -along.y, along.x };
        const auto onLine = [&](Vec2 point) { return std::abs(dot(point - ends[0], across)) < .002f; };

        // The edge is already fenced when a section lies along its line with
        // its middle inside this tile.
        if (std::ranges::any_of(placed, [&](const Decoration& other) {
                const Vec2 middle = xy(other.position);
                const float u = dot(middle - edge(0), along);
                return TileDecorations::isFenceSlats(other.model) && level(other) &&
                    onLine(middle) && u > 0 && u < 1 &&
                    sameLine(other.rotationDegrees.z, sideYaw(side), .02f);
            })) continue;

        for (std::size_t end = 0; end < 2; ++end) {
            if (includes(covered, sideAt(side, end))) continue;
            // A free end reaches across the seam to a post already standing
            // on its line, such as the end of a run on the next tile, so runs
            // join without a gap or a double post.
            const Vec2 outward = end == 0 ? -along : along;
            const auto beyond = [&](Vec2 point) { return dot(point - ends[end], outward); };
            std::optional<Vec2> nearest;
            for (const Decoration& other : placed) {
                if (!TileDecorations::isFencePost(other.model) || !level(other)) continue;
                const Vec2 point = xy(other.position);
                const float distance = beyond(point);
                if (!onLine(point) || distance <= .001f || distance > 2 * inset + .03f) continue;
                if (!nearest || distance < beyond(*nearest)) nearest = point;
            }
            if (nearest) ends[end] = *nearest;
        }
        pieces.add(pieces.section(ends), ends);
    }
    return std::move(pieces.added);
}

std::vector<Puzzle::Decoration> onWall(const std::vector<Puzzle::Decoration>& placed,
    const TileDecorations::Brush& brush, GridPosition3 wall, const Puzzle::LayerRows& layers)
{
    return WallFence(placed, brush, wall, layers).build();
}

} // namespace sokoban::fencePlacement
