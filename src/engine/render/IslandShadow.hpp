#pragma once

#include "engine/Math.hpp"
#include "engine/render/RenderTypes.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace sokoban {

// The island's shadow on the sea of cloud under it.
//
// The sky is a picture drawn behind the board, and nothing in it knows the
// board is there. This is what tells it: where the board stands between the
// sun and the clouds, softened, as a small grid the sky reads while it
// colours its banks (shaders/include/IslandShadow.glsl).
//
// The grid is laid out the way the cloud light's map is: over places on
// height zero, a point's place being where the sun ray through it comes
// down. Everything on one ray shares a place, so a node holds how much of
// the sun the island keeps from that ray, a cliff's top casting further
// than its foot. The island is the tiles that stand still: the ground, the
// cliffs and the rest of the board that has no life of its own. The sky
// then asks for the place of a point on the plane the shadow is drawn on,
// `drop` under height zero, which slides the whole shape down-sun by the
// drop.
//
// The plane is not the cloud bank. See islandShadowDrop in
// IslandShadowConfig.hpp for why a shadow drawn at the bank's own depth is
// never in the picture.

// The grid's nodes, row by row from its minimum corner. IslandShadow.glsl
// has the same two numbers and island_shadow holds them together.
inline constexpr uint32_t islandShadowGridWidth = 48;
inline constexpr uint32_t islandShadowGridHeight = 32;
// A node is a byte, sixteen to a uvec4.
inline constexpr uint32_t islandShadowGridLanes =
    islandShadowGridWidth * islandShadowGridHeight / 16U;
static_assert(islandShadowGridWidth * islandShadowGridHeight % 16U == 0U);

struct IslandShadowLanes {
    // xy = the place of the grid's minimum corner, z = one over the size of
    // a node, w = how much of its light the nearest bank loses in full
    // shadow. All zero when there is no shadow, which is what the sky tests.
    Vec4 area {};
    // xy slides a position along its sun ray to height zero, per unit of
    // its height. z = the height of the plane the shadow is drawn on.
    // w = the share of area.w the banks and the air under the nearest lose.
    Vec4 plane {};
    // The nodes: node i is byte i % 4 of word i / 4, the low byte first.
    std::array<uint32_t, islandShadowGridLanes * 4U> grid {};

    friend bool operator==(
        const IslandShadowLanes&, const IslandShadowLanes&) = default;
};

// The rectangle of the shadow's plane a view can see, in world units.
struct IslandShadowView {
    Vec2 minimum {};
    Vec2 maximum {};
};

// The height of the plane a frame's shadow is drawn on, for whoever has to
// say what a view sees of it.
[[nodiscard]] float islandShadowPlaneHeight(
    const RenderFrameData::Lighting& lighting);

// How far from the board the plane can still hold any of its shadow.
inline constexpr float islandShadowReach = 48.0f;

// What a view sees of the plane that the board's shadow can lie on: `seen`,
// the rectangle the rays of the view's corners meet the plane in, kept to
// within islandShadowReach of the board. A view that looks out over the
// horizon has a corner whose ray never comes down, and no `seen`; it is
// given all of the plane that is in reach of the board. A view that looks
// away from the board altogether is left with nothing.
[[nodiscard]] IslandShadowView islandShadowView(
    Vec2 boardMinimum,
    Vec2 boardMaximum,
    const std::optional<IslandShadowView>& seen);

// The lanes for one view of a frame. All zero when the frame's lighting has
// no island shadow, when the frame draws no sky to put one on, and when
// nothing of the board stands over what the view sees of the plane.
//
// A node is one tile across, or two, four and so on when the view sees more
// of the plane than the grid has nodes for; the grid always covers what the
// view sees and the soft edge around it, and its nodes stay where they are
// while the view pans, so a shadow does not shimmer as the camera moves.
[[nodiscard]] IslandShadowLanes islandShadowLanes(
    const RenderFrameData& frame,
    const IslandShadowView& view);

// A view's lanes, kept from one frame to the next. The grid depends on the
// tiles that stand still, the sun, the lighting and where the grid stands,
// and for most frames none of those has changed since the last; this fills
// the grid again only when one has. The renderer keeps one for each view.
class IslandShadowCache {
public:
    // What islandShadowLanes returns for the frame and the view, valid
    // until the next call.
    [[nodiscard]] const IslandShadowLanes& lanes(
        const RenderFrameData& frame,
        const IslandShadowView& view);

    // How many times the grid has had to be filled.
    [[nodiscard]] uint64_t fills() const { return fills_; }

private:
    IslandShadowLanes lanes_ {};
    uint64_t key_ = 0;
    uint64_t fills_ = 0;
    bool held_ = false;
};

// IslandShadow.glsl's functions of the same names, for what has to know on
// the CPU where the shadow falls: how much of the sun the island keeps from
// a place on height zero, zero to one, and the same for the place a ray
// from `eye` meets the shadow's plane at.
[[nodiscard]] float islandShadowCover(
    const IslandShadowLanes& lanes, Vec2 place);
[[nodiscard]] float islandShadowAlongRay(
    const IslandShadowLanes& lanes, Vec3 eye, Vec3 ray);

} // namespace sokoban
