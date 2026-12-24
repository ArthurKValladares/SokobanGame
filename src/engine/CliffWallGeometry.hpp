#pragma once

#include "engine/AssetManifest.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/TileModuleGeometry.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <string_view>

namespace sokoban {

inline constexpr std::array<std::array<std::string_view, 2>, 6> cliffWallModelNames {{
    { "CliffWallIslandA", "CliffWallIslandB" },
    { "CliffWallEndA", "CliffWallEndB" },
    { "CliffWallStripA", "CliffWallStripB" },
    { "CliffWallCornerA", "CliffWallCornerB" },
    { "CliffWallEdgeA", "CliffWallEdgeB" },
    { "CliffWallInteriorA", "CliffWallInteriorB" },
}};

inline constexpr std::array<std::array<float, 13>, 2> cliffWallTopInsetProfiles {{
    { 0, 0, .0429f, .066f, .05808f, .07788f, .06864f, .0594f, .07392f, .05478f, .03762f, 0, 0 },
    { 0, 0, .05412f, .04026f, .07128f, .05808f, .07986f, .06468f, .05544f, .06864f, .04884f, 0, 0 },
}};
inline constexpr std::size_t cliffWallTopBoundaryCount = 48;
inline constexpr std::size_t cliffWallTopPatchCount = 24;
inline constexpr float cliffWallCornerTaperRadius = 1.0f / 6.0f;
inline constexpr std::array<float, 2> cliffWallCornerTaperAmounts { .0605f, .066f };

// Match the native convex-corner taper. Shared or concave corners stay fixed:
// only a corner with both incident sides exposed can move inward. Weights use
// the original point, and the disjoint supports leave neighboring joins intact.
[[nodiscard]] constexpr Vec2 cliffWallConvexCornerTaper(
    Vec2 point, uint8_t exposedSideMask, uint32_t variant, float height = 1.0f)
{
    constexpr std::array<Vec2, 4> corners {{ { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } }};
    constexpr std::array<uint8_t, 4> cornerMasks { 9, 3, 6, 12 };
    const float amount = cliffWallCornerTaperAmounts[variant % cliffWallCornerTaperAmounts.size()] *
        std::clamp(height, 0.0f, 1.0f);
    Vec2 tapered = point;
    for (std::size_t corner = 0; corner < corners.size(); ++corner) {
        if ((exposedSideMask & cornerMasks[corner]) != cornerMasks[corner]) continue;
        const Vec2 origin = corners[corner];
        const float dx = std::max(0.0f, origin.x == 0 ? point.x : 1.0f - point.x);
        const float dy = std::max(0.0f, origin.y == 0 ? point.y : 1.0f - point.y);
        const float shift = amount * std::max(0.0f, 1.0f - dx / cliffWallCornerTaperRadius) *
            std::max(0.0f, 1.0f - dy / cliffWallCornerTaperRadius);
        tapered.x += origin.x == 0 ? shift : -shift;
        tapered.y += origin.y == 0 ? shift : -shift;
    }
    return tapered;
}

// The native upper boundary, in local unit-cell XY. Side samples run
// North/East/South/West with no duplicated corner; hidden sides stay straight.
[[nodiscard]] constexpr std::array<Vec2, cliffWallTopBoundaryCount> cliffWallTopBoundary(
    uint8_t exposedSideMask, uint32_t variant)
{
    std::array<Vec2, cliffWallTopBoundaryCount> points {};
    const auto& profile = cliffWallTopInsetProfiles[variant % cliffWallTopInsetProfiles.size()];
    for (std::size_t side = 0; side < 4; ++side) {
        for (std::size_t sample = 0; sample < 12; ++sample) {
            const float u = static_cast<float>(sample) / 12.0f;
            const float depth = (exposedSideMask & (1U << side)) != 0 ? profile[sample] : 0.0f;
            const Vec2 point = side == 0 ? Vec2 { u, depth }
                : side == 1 ? Vec2 { 1.0f - depth, u }
                : side == 2 ? Vec2 { 1.0f - u, 1.0f - depth }
                : Vec2 { depth, 1.0f - u };
            points[side * 12 + sample] = cliffWallConvexCornerTaper(point, exposedSideMask, variant);
        }
    }
    return points;
}

// The same planar fan is used by drawing, continuous paint picking and
// shadows. Visual scale/elevation affect these points, never the logical cell.
[[nodiscard]] std::array<std::array<Vec3, 4>, cliffWallTopPatchCount> cliffWallTopPatches(
    const RenderFrameData::Tile& tile);

using CliffWallModule = TileModule;

// Native unit-cell modules rotate about the cell center, North toward East.
[[nodiscard]] constexpr CliffWallModule cliffWallModuleForMask(uint8_t mask)
{
    return tileModuleForMask(mask);
}

[[nodiscard]] constexpr CliffWallModule cliffWallModuleForMask(uint8_t mask, uint32_t authoredQuarterTurns)
{
    return tileModuleForMask(mask, authoredQuarterTurns);
}

// Resolve authored and hover-preview cliffs against emitted, same-height
// cliff cells. Their body stays undeformed and their flat top stays splattable.
// Authored rotation is retained wherever the connection shape is symmetric;
// asymmetric modules keep their exposed faces and hidden joins in place.
void processCliffWallGeometry(
    std::span<RenderFrameData::Tile> tiles, const AssetManifest& manifest,
    FrameArena* arena = nullptr);

// The models of one shape of a joined wall, by variant.
using WallModuleNames = std::array<std::string_view, joinedWallVariantCount>;

namespace joinedWallModels {

#define SOKOBAN_WALL_MODULE(name) WallModuleNames { name "01", name "02", name "03", name "04" }
#define SOKOBAN_WALL_MODULES(name) std::array { \
    SOKOBAN_WALL_MODULE(name), SOKOBAN_WALL_MODULE(name "End"), SOKOBAN_WALL_MODULE(name "Strip"), \
    SOKOBAN_WALL_MODULE(name "Corner"), SOKOBAN_WALL_MODULE(name "Edge"), SOKOBAN_WALL_MODULE(name "Interior") }

// One row per shape in tileModuleCanonicalMasks order. The island is the
// brush's own model.
inline constexpr auto hedge = SOKOBAN_WALL_MODULES("HedgeWall");
inline constexpr auto sandstone = SOKOBAN_WALL_MODULES("SandstoneWall");
inline constexpr auto mossyRuin = SOKOBAN_WALL_MODULES("MossyRuinWall");
inline constexpr auto logPalisade = SOKOBAN_WALL_MODULES("LogPalisadeWall");
inline constexpr auto adobe = SOKOBAN_WALL_MODULES("AdobeWall");
inline constexpr auto stackedSlate = SOKOBAN_WALL_MODULES("StackedSlateWall");
inline constexpr auto iceBlock = SOKOBAN_WALL_MODULES("IceBlockWall");
inline constexpr auto packedSnow = SOKOBAN_WALL_MODULES("PackedSnowWall");

// Basalt columns stand on one lattice across the board, which a quarter turn
// would break, so they are never turned. They have a row for each set of open
// sides instead (the row is that set's mask, N=1 E=2 S=4 W=8); the last is the
// brush's own model.
inline constexpr std::array basalt {
    SOKOBAN_WALL_MODULE("BasaltWall00_"), SOKOBAN_WALL_MODULE("BasaltWall01_"),
    SOKOBAN_WALL_MODULE("BasaltWall02_"), SOKOBAN_WALL_MODULE("BasaltWall03_"),
    SOKOBAN_WALL_MODULE("BasaltWall04_"), SOKOBAN_WALL_MODULE("BasaltWall05_"),
    SOKOBAN_WALL_MODULE("BasaltWall06_"), SOKOBAN_WALL_MODULE("BasaltWall07_"),
    SOKOBAN_WALL_MODULE("BasaltWall08_"), SOKOBAN_WALL_MODULE("BasaltWall09_"),
    SOKOBAN_WALL_MODULE("BasaltWall10_"), SOKOBAN_WALL_MODULE("BasaltWall11_"),
    SOKOBAN_WALL_MODULE("BasaltWall12_"), SOKOBAN_WALL_MODULE("BasaltWall13_"),
    SOKOBAN_WALL_MODULE("BasaltWall14_"), SOKOBAN_WALL_MODULE("BasaltWall15_"),
};

#undef SOKOBAN_WALL_MODULES
#undef SOKOBAN_WALL_MODULE

} // namespace joinedWallModels

inline constexpr auto joinedWallFamilies = [] {
    std::array<JoinedWall, joinedWallFamilyCount> families {};
    for (std::size_t index = 0; index < families.size(); ++index)
        families[index] = static_cast<JoinedWall>(index + 1);
    return families;
}();

[[nodiscard]] constexpr std::span<const WallModuleNames> joinedWallModelNames(JoinedWall family)
{
    switch (family) {
    case JoinedWall::None: break;
    case JoinedWall::Hedge: return joinedWallModels::hedge;
    case JoinedWall::Sandstone: return joinedWallModels::sandstone;
    case JoinedWall::Basalt: return joinedWallModels::basalt;
    case JoinedWall::MossyRuin: return joinedWallModels::mossyRuin;
    case JoinedWall::LogPalisade: return joinedWallModels::logPalisade;
    case JoinedWall::Adobe: return joinedWallModels::adobe;
    case JoinedWall::StackedSlate: return joinedWallModels::stackedSlate;
    case JoinedWall::IceBlock: return joinedWallModels::iceBlock;
    case JoinedWall::PackedSnow: return joinedWallModels::packedSnow;
    }
    return {};
}

// Whether a family has a module for every mask of open sides and keeps its
// modules unturned, so their pattern lines up across the board.
[[nodiscard]] constexpr bool joinedWallUnturned(JoinedWall family)
{
    return family == JoinedWall::Basalt;
}

// Join same-height walls of one family, of any version, into one continuous
// body: each picks the module whose flat, open sides face its neighbours.
void processJoinedWallGeometry(
    std::span<RenderFrameData::Tile> tiles, const AssetManifest& manifest,
    FrameArena* arena = nullptr);

} // namespace sokoban
