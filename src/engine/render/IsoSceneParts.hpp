#pragma once

#include "engine/render/IsoScenePreparer.hpp"

#include <array>
#include <optional>
#include <span>

// What the source files behind IsoScenePreparer.hpp share. Nothing else
// includes this.
namespace sokoban::isoScene {

// A box as corners: the four at the bottom going round from the one nearest
// the origin, then the four above them.
using BoxCorners = std::array<Vec3, 8>;

[[nodiscard]] constexpr bool cornerIsWest(std::size_t corner) { return corner % 4 == 0 || corner % 4 == 3; }
[[nodiscard]] constexpr bool cornerIsNorth(std::size_t corner) { return corner % 4 < 2; }

// One upright side of such a box: the two bottom corners it stands on, in the
// order of sideOffsets, and the way it faces.
struct BoxSide {
    std::size_t first;
    std::size_t second;
    Vec3 normal;

    // The four corners of the face, from its bottom edge up.
    [[nodiscard]] constexpr std::array<Vec3, 4> of(const BoxCorners& box) const
    {
        return { box[first], box[second], box[second + 4], box[first + 4] };
    }
};
inline constexpr std::array<BoxSide, 4> boxSides {{
    { 0, 1, { 0.0f, -1.0f, 0.0f } },
    { 1, 2, { 1.0f, 0.0f, 0.0f } },
    { 2, 3, { 0.0f, 1.0f, 0.0f } },
    { 3, 0, { -1.0f, 0.0f, 0.0f } },
}};

[[nodiscard]] constexpr std::array<Vec3, 4> boxBottom(const BoxCorners& box)
{
    return { box[0], box[1], box[2], box[3] };
}
[[nodiscard]] constexpr std::array<Vec3, 4> boxTop(const BoxCorners& box)
{
    return { box[4], box[5], box[6], box[7] };
}

// The box of a tile's position, size and height, whatever is drawn in it.
[[nodiscard]] BoxCorners logicalTileCorners(
    const RenderFrameData::Tile& tile, std::optional<float> height = std::nullopt);

// Both take isoTileCorners of every tile of the frame.
[[nodiscard]] IsoRenderLayout isoLayoutFor(const RenderFrameData& frame,
    Vec2 renderExtent, std::span<const BoxCorners> tileCorners);
[[nodiscard]] ShadowRenderLayout shadowLayoutFor(
    const RenderFrameData& frame, std::span<const BoxCorners> tileCorners);

// The point of a level plane that is drawn at `clip`.
[[nodiscard]] std::optional<Vec3> worldPointOnIsoPlane(
    const IsoRenderLayout& layout, Vec2 renderExtent, Vec2 clip, float planeHeight);

// What the rays through a view's corners meet of a level plane.
struct PlaneHits {
    FramedBoardArea area;
    int count = 0;
};
[[nodiscard]] PlaneHits visiblePlaneHits(
    const IsoRenderLayout& layout, Vec2 renderExtent, float planeHeight);

[[nodiscard]] inline float cameraDepth(const IsoRenderLayout& layout, Vec3 point)
{
    return dot(point - layout.cameraPosition, layout.cameraForward);
}

[[nodiscard]] constexpr Vec3 faceCenter(const std::array<Vec3, 4>& vertices)
{
    return ((vertices[0] + vertices[1]) + (vertices[2] + vertices[3])) * 0.25f;
}

[[nodiscard]] constexpr bool faceVisible(
    const IsoRenderLayout& layout, const std::array<Vec3, 4>& vertices, Vec3 normal)
{
    return dot(normal, layout.cameraPosition - faceCenter(vertices)) > 0.0f;
}

// The frame's particles, flames and beams as quads, in drawing order.
void prepareParticles(const RenderFrameData& frame,
    const IsoRenderLayout& layout, std::vector<PreparedParticle>& particles);

} // namespace sokoban::isoScene
