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

// Hedge wall modules, one row per shape in tileModuleCanonicalMasks order and
// one column per Hedge Wall brush. The island is the brush's own model.
inline constexpr std::array<std::array<std::string_view, 4>, 6> hedgeWallModelNames {{
    { "HedgeWall01", "HedgeWall02", "HedgeWall03", "HedgeWall04" },
    { "HedgeWallEnd01", "HedgeWallEnd02", "HedgeWallEnd03", "HedgeWallEnd04" },
    { "HedgeWallStrip01", "HedgeWallStrip02", "HedgeWallStrip03", "HedgeWallStrip04" },
    { "HedgeWallCorner01", "HedgeWallCorner02", "HedgeWallCorner03", "HedgeWallCorner04" },
    { "HedgeWallEdge01", "HedgeWallEdge02", "HedgeWallEdge03", "HedgeWallEdge04" },
    { "HedgeWallInterior01", "HedgeWallInterior02", "HedgeWallInterior03", "HedgeWallInterior04" },
}};

// Sandstone wall modules, laid out like the hedge wall's.
inline constexpr std::array<std::array<std::string_view, 4>, 6> sandstoneWallModelNames {{
    { "SandstoneWall01", "SandstoneWall02", "SandstoneWall03", "SandstoneWall04" },
    { "SandstoneWallEnd01", "SandstoneWallEnd02", "SandstoneWallEnd03", "SandstoneWallEnd04" },
    { "SandstoneWallStrip01", "SandstoneWallStrip02", "SandstoneWallStrip03", "SandstoneWallStrip04" },
    { "SandstoneWallCorner01", "SandstoneWallCorner02", "SandstoneWallCorner03", "SandstoneWallCorner04" },
    { "SandstoneWallEdge01", "SandstoneWallEdge02", "SandstoneWallEdge03", "SandstoneWallEdge04" },
    { "SandstoneWallInterior01", "SandstoneWallInterior02", "SandstoneWallInterior03",
      "SandstoneWallInterior04" },
}};

// Basalt column wall modules, one row per set of open sides (the row is
// that set's mask, N=1 E=2 S=4 W=8) and one column per Basalt Wall brush.
// Their columns stand on one lattice across the board, which a quarter turn
// would break, so they are never turned; row 15 is the brush's own model.
inline constexpr std::array<std::array<std::string_view, 4>, 16> basaltWallModelNames {{
    { "BasaltWall00_01", "BasaltWall00_02", "BasaltWall00_03", "BasaltWall00_04" },
    { "BasaltWall01_01", "BasaltWall01_02", "BasaltWall01_03", "BasaltWall01_04" },
    { "BasaltWall02_01", "BasaltWall02_02", "BasaltWall02_03", "BasaltWall02_04" },
    { "BasaltWall03_01", "BasaltWall03_02", "BasaltWall03_03", "BasaltWall03_04" },
    { "BasaltWall04_01", "BasaltWall04_02", "BasaltWall04_03", "BasaltWall04_04" },
    { "BasaltWall05_01", "BasaltWall05_02", "BasaltWall05_03", "BasaltWall05_04" },
    { "BasaltWall06_01", "BasaltWall06_02", "BasaltWall06_03", "BasaltWall06_04" },
    { "BasaltWall07_01", "BasaltWall07_02", "BasaltWall07_03", "BasaltWall07_04" },
    { "BasaltWall08_01", "BasaltWall08_02", "BasaltWall08_03", "BasaltWall08_04" },
    { "BasaltWall09_01", "BasaltWall09_02", "BasaltWall09_03", "BasaltWall09_04" },
    { "BasaltWall10_01", "BasaltWall10_02", "BasaltWall10_03", "BasaltWall10_04" },
    { "BasaltWall11_01", "BasaltWall11_02", "BasaltWall11_03", "BasaltWall11_04" },
    { "BasaltWall12_01", "BasaltWall12_02", "BasaltWall12_03", "BasaltWall12_04" },
    { "BasaltWall13_01", "BasaltWall13_02", "BasaltWall13_03", "BasaltWall13_04" },
    { "BasaltWall14_01", "BasaltWall14_02", "BasaltWall14_03", "BasaltWall14_04" },
    { "BasaltWall15_01", "BasaltWall15_02", "BasaltWall15_03", "BasaltWall15_04" },
}};

// Mossy ruin wall modules, laid out like the hedge wall's.
inline constexpr std::array<std::array<std::string_view, 4>, 6> mossyRuinWallModelNames {{
    { "MossyRuinWall01", "MossyRuinWall02", "MossyRuinWall03", "MossyRuinWall04" },
    { "MossyRuinWallEnd01", "MossyRuinWallEnd02", "MossyRuinWallEnd03", "MossyRuinWallEnd04" },
    { "MossyRuinWallStrip01", "MossyRuinWallStrip02", "MossyRuinWallStrip03", "MossyRuinWallStrip04" },
    { "MossyRuinWallCorner01", "MossyRuinWallCorner02", "MossyRuinWallCorner03",
      "MossyRuinWallCorner04" },
    { "MossyRuinWallEdge01", "MossyRuinWallEdge02", "MossyRuinWallEdge03", "MossyRuinWallEdge04" },
    { "MossyRuinWallInterior01", "MossyRuinWallInterior02", "MossyRuinWallInterior03",
      "MossyRuinWallInterior04" },
}};

// Log Palisade Wall modules, laid out like the hedge wall's.
inline constexpr std::array<std::array<std::string_view, 4>, 6> logPalisadeWallModelNames {{
    { "LogPalisadeWall01", "LogPalisadeWall02", "LogPalisadeWall03", "LogPalisadeWall04" },
    { "LogPalisadeWallEnd01", "LogPalisadeWallEnd02", "LogPalisadeWallEnd03", "LogPalisadeWallEnd04" },
    { "LogPalisadeWallStrip01", "LogPalisadeWallStrip02", "LogPalisadeWallStrip03", "LogPalisadeWallStrip04" },
    { "LogPalisadeWallCorner01", "LogPalisadeWallCorner02", "LogPalisadeWallCorner03", "LogPalisadeWallCorner04" },
    { "LogPalisadeWallEdge01", "LogPalisadeWallEdge02", "LogPalisadeWallEdge03", "LogPalisadeWallEdge04" },
    { "LogPalisadeWallInterior01", "LogPalisadeWallInterior02", "LogPalisadeWallInterior03", "LogPalisadeWallInterior04" },
}};

// Adobe Wall modules, laid out like the hedge wall's.
inline constexpr std::array<std::array<std::string_view, 4>, 6> adobeWallModelNames {{
    { "AdobeWall01", "AdobeWall02", "AdobeWall03", "AdobeWall04" },
    { "AdobeWallEnd01", "AdobeWallEnd02", "AdobeWallEnd03", "AdobeWallEnd04" },
    { "AdobeWallStrip01", "AdobeWallStrip02", "AdobeWallStrip03", "AdobeWallStrip04" },
    { "AdobeWallCorner01", "AdobeWallCorner02", "AdobeWallCorner03", "AdobeWallCorner04" },
    { "AdobeWallEdge01", "AdobeWallEdge02", "AdobeWallEdge03", "AdobeWallEdge04" },
    { "AdobeWallInterior01", "AdobeWallInterior02", "AdobeWallInterior03", "AdobeWallInterior04" },
}};

// Stacked Slate Wall modules, laid out like the hedge wall's.
inline constexpr std::array<std::array<std::string_view, 4>, 6> stackedSlateWallModelNames {{
    { "StackedSlateWall01", "StackedSlateWall02", "StackedSlateWall03", "StackedSlateWall04" },
    { "StackedSlateWallEnd01", "StackedSlateWallEnd02", "StackedSlateWallEnd03", "StackedSlateWallEnd04" },
    { "StackedSlateWallStrip01", "StackedSlateWallStrip02", "StackedSlateWallStrip03", "StackedSlateWallStrip04" },
    { "StackedSlateWallCorner01", "StackedSlateWallCorner02", "StackedSlateWallCorner03", "StackedSlateWallCorner04" },
    { "StackedSlateWallEdge01", "StackedSlateWallEdge02", "StackedSlateWallEdge03", "StackedSlateWallEdge04" },
    { "StackedSlateWallInterior01", "StackedSlateWallInterior02", "StackedSlateWallInterior03", "StackedSlateWallInterior04" },
}};

// Ice Block Wall modules, laid out like the hedge wall's.
inline constexpr std::array<std::array<std::string_view, 4>, 6> iceBlockWallModelNames {{
    { "IceBlockWall01", "IceBlockWall02", "IceBlockWall03", "IceBlockWall04" },
    { "IceBlockWallEnd01", "IceBlockWallEnd02", "IceBlockWallEnd03", "IceBlockWallEnd04" },
    { "IceBlockWallStrip01", "IceBlockWallStrip02", "IceBlockWallStrip03", "IceBlockWallStrip04" },
    { "IceBlockWallCorner01", "IceBlockWallCorner02", "IceBlockWallCorner03", "IceBlockWallCorner04" },
    { "IceBlockWallEdge01", "IceBlockWallEdge02", "IceBlockWallEdge03", "IceBlockWallEdge04" },
    { "IceBlockWallInterior01", "IceBlockWallInterior02", "IceBlockWallInterior03", "IceBlockWallInterior04" },
}};

// Packed Snow Wall modules, laid out like the hedge wall's.
inline constexpr std::array<std::array<std::string_view, 4>, 6> packedSnowWallModelNames {{
    { "PackedSnowWall01", "PackedSnowWall02", "PackedSnowWall03", "PackedSnowWall04" },
    { "PackedSnowWallEnd01", "PackedSnowWallEnd02", "PackedSnowWallEnd03", "PackedSnowWallEnd04" },
    { "PackedSnowWallStrip01", "PackedSnowWallStrip02", "PackedSnowWallStrip03", "PackedSnowWallStrip04" },
    { "PackedSnowWallCorner01", "PackedSnowWallCorner02", "PackedSnowWallCorner03", "PackedSnowWallCorner04" },
    { "PackedSnowWallEdge01", "PackedSnowWallEdge02", "PackedSnowWallEdge03", "PackedSnowWallEdge04" },
    { "PackedSnowWallInterior01", "PackedSnowWallInterior02", "PackedSnowWallInterior03", "PackedSnowWallInterior04" },
}};

// The joined wall families in JoinedWall order, after None.
inline constexpr std::array<JoinedWall, 9> joinedWallFamilies {
    JoinedWall::Hedge, JoinedWall::Sandstone, JoinedWall::Basalt, JoinedWall::MossyRuin,
    JoinedWall::LogPalisade, JoinedWall::Adobe, JoinedWall::StackedSlate, JoinedWall::IceBlock,
    JoinedWall::PackedSnow };

// A family's modules: one row per shape in tileModuleCanonicalMasks order,
// or for a family that is never turned, one row per mask of open sides.
[[nodiscard]] constexpr std::span<const std::array<std::string_view, 4>> joinedWallModelNames(
    JoinedWall family)
{
    return family == JoinedWall::Sandstone ? std::span<const std::array<std::string_view, 4>>(sandstoneWallModelNames)
        : family == JoinedWall::Basalt     ? std::span<const std::array<std::string_view, 4>>(basaltWallModelNames)
        : family == JoinedWall::MossyRuin  ? std::span<const std::array<std::string_view, 4>>(mossyRuinWallModelNames)
        : family == JoinedWall::LogPalisade ? std::span<const std::array<std::string_view, 4>>(logPalisadeWallModelNames)
        : family == JoinedWall::Adobe      ? std::span<const std::array<std::string_view, 4>>(adobeWallModelNames)
        : family == JoinedWall::StackedSlate ? std::span<const std::array<std::string_view, 4>>(stackedSlateWallModelNames)
        : family == JoinedWall::IceBlock   ? std::span<const std::array<std::string_view, 4>>(iceBlockWallModelNames)
        : family == JoinedWall::PackedSnow ? std::span<const std::array<std::string_view, 4>>(packedSnowWallModelNames)
                                           : std::span<const std::array<std::string_view, 4>>(hedgeWallModelNames);
}

// Whether a family has a module for every mask of open sides and keeps its
// modules unturned, so their pattern lines up across the board.
[[nodiscard]] constexpr bool joinedWallUnturned(JoinedWall family)
{
    return family == JoinedWall::Basalt;
}

[[nodiscard]] constexpr JoinedWall joinedWallFor(TileType tile)
{
    return tileTypeIsHedgeWall(tile)       ? JoinedWall::Hedge
        : tileTypeIsSandstoneWall(tile)    ? JoinedWall::Sandstone
        : tileTypeIsBasaltWall(tile)       ? JoinedWall::Basalt
        : tileTypeIsMossyRuinWall(tile)    ? JoinedWall::MossyRuin
        : tileTypeIsLogPalisadeWall(tile)  ? JoinedWall::LogPalisade
        : tileTypeIsAdobeWall(tile)        ? JoinedWall::Adobe
        : tileTypeIsStackedSlateWall(tile) ? JoinedWall::StackedSlate
        : tileTypeIsIceBlockWall(tile)     ? JoinedWall::IceBlock
        : tileTypeIsPackedSnowWall(tile)   ? JoinedWall::PackedSnow
                                           : JoinedWall::None;
}

[[nodiscard]] constexpr uint32_t joinedWallVariantFor(TileType tile)
{
    return tileTypeIsHedgeWall(tile)      ? hedgeWallVariantFor(tile)
        : tileTypeIsSandstoneWall(tile)   ? sandstoneWallVariantFor(tile)
        : tileTypeIsBasaltWall(tile)      ? basaltWallVariantFor(tile)
        : tileTypeIsLogPalisadeWall(tile) ? logPalisadeWallVariantFor(tile)
        : tileTypeIsAdobeWall(tile)       ? adobeWallVariantFor(tile)
        : tileTypeIsStackedSlateWall(tile) ? stackedSlateWallVariantFor(tile)
        : tileTypeIsIceBlockWall(tile)    ? iceBlockWallVariantFor(tile)
        : tileTypeIsPackedSnowWall(tile)  ? packedSnowWallVariantFor(tile)
                                          : mossyRuinWallVariantFor(tile);
}

// Join same-height walls of one family, of any version, into one continuous
// body: each picks the module whose flat, open sides face its neighbours.
void processJoinedWallGeometry(
    std::span<RenderFrameData::Tile> tiles, const AssetManifest& manifest,
    FrameArena* arena = nullptr);

} // namespace sokoban
