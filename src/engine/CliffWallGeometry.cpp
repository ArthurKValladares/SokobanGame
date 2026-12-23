#include "engine/CliffWallGeometry.hpp"

#include "engine/FrameArray.hpp"

#include <algorithm>
#include <cassert>

namespace sokoban {
namespace {

bool compatibleCliff(const RenderFrameData::Tile& tile)
{
    return tile.cliffWall && !tile.pickOnly && !tile.blurBehind &&
        (tile.color.w == 1.0f || tile.isEditorPreview) && tile.groundTop &&
        (tile.effect == RenderSurfaceEffect::GroundSplat ||
            tile.effect == RenderSurfaceEffect::Standard) &&
        !tile.modelTransform && tile.modelRotationOffsetRadians == 0.0f &&
        tile.size == Vec2 { 1.0f, 1.0f } && tile.height == 1.0f &&
        tile.position == Vec2 { static_cast<float>(tile.cell.x),
            static_cast<float>(tile.cell.y) } &&
        (tile.isEditorPreview || tile.baseElevation == static_cast<float>(tile.cell.z));
}

bool compatibleJoinedWall(const RenderFrameData::Tile& tile)
{
    return tile.joinedWall != JoinedWall::None && !tile.pickOnly && !tile.blurBehind &&
        (tile.color.w == 1.0f || tile.isEditorPreview) &&
        tile.effect == RenderSurfaceEffect::Standard &&
        !tile.modelTransform && tile.modelRotationOffsetRadians == 0.0f &&
        tile.size == Vec2 { 1.0f, 1.0f } && tile.height == 1.0f &&
        tile.position == Vec2 { static_cast<float>(tile.cell.x),
            static_cast<float>(tile.cell.y) } &&
        (tile.isEditorPreview || tile.baseElevation == static_cast<float>(tile.cell.z));
}

// The cells of the tiles `counts` picks, in order and each once. Their number
// is known before any are kept, so an arena gives exactly what they need.
template <class Counts>
FrameArray<GridPosition3> occupiedCells(
    std::span<const RenderFrameData::Tile> tiles, FrameArena* arena, Counts counts)
{
    FrameArray<GridPosition3> cells;
    if (arena) {
        cells = FrameArray<GridPosition3>(
            *arena, static_cast<std::size_t>(std::ranges::count_if(tiles, counts)));
    }
    for (const auto& tile : tiles) {
        if (counts(tile)) (void)cells.push_back(tile.cell);
    }
    std::ranges::sort(cells, tileModuleCellLess);
    cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
    return cells;
}

} // namespace

std::array<std::array<Vec3, 4>, cliffWallTopPatchCount> cliffWallTopPatches(
    const RenderFrameData::Tile& tile)
{
    const auto boundary = cliffWallTopBoundary(tile.cliffWallSideMask, tile.cliffWallVariant);
    const float topHeight = tile.baseElevation + std::max(tile.height, 0.0f);
    const auto worldPoint = [&](Vec2 point) {
        return Vec3 { tile.position.x + point.x * tile.size.x,
            tile.position.y + point.y * tile.size.y, topHeight };
    };
    const Vec3 center = worldPoint({ .5f, .5f });
    std::array<std::array<Vec3, 4>, cliffWallTopPatchCount> patches {};
    for (std::size_t patch = 0; patch < patches.size(); ++patch) {
        const std::size_t first = patch * 2;
        patches[patch] = { center, worldPoint(boundary[first]),
            worldPoint(boundary[(first + 1) % boundary.size()]),
            worldPoint(boundary[(first + 2) % boundary.size()]) };
    }
    return patches;
}

void processCliffWallGeometry(
    std::span<RenderFrameData::Tile> tiles, const AssetManifest& manifest, FrameArena* arena)
{
    if (std::ranges::none_of(tiles, [](const auto& tile) { return tile.cliffWall; })) return;
    const auto occupied = occupiedCells(tiles, arena, [](const auto& tile) {
        return compatibleCliff(tile) && !tile.isEditorPreview;
    });
    std::array<std::array<std::optional<RenderModel>, 2>, 6> models;
    for (std::size_t shape = 0; shape < models.size(); ++shape) {
        for (std::size_t variant = 0; variant < 2; ++variant) {
            models[shape][variant] = manifest.findModelIdByName(cliffWallModelNames[shape][variant]);
        }
    }
    for (auto& tile : tiles) {
        if (!tile.cliffWall) continue;
        const std::size_t variant = tile.cliffWallVariant % 2;
        const uint8_t exposed = compatibleCliff(tile)
            ? tileModuleExposedSides(tile.cell, occupied) : groundAllSides;
        const auto selected = cliffWallModuleForMask(exposed, tile.authoredRotationQuarterTurns);
        if (const auto model = models[selected.shapeIndex][variant]) {
            tile.model = *model;
            tile.modelRotationQuarterTurns = selected.quarterTurns;
            tile.cliffWallSideMask = exposed;
        } else {
            // A partial/custom manifest still draws a complete isolated body.
            tile.model = models[0][variant].value_or(manifest.modelForTile(
                variant == 0 ? TileType::CliffWall : TileType::CliffWall02));
            tile.modelRotationQuarterTurns = tile.authoredRotationQuarterTurns & 3;
            tile.cliffWallSideMask = groundAllSides;
        }
    }
}

void processJoinedWallGeometry(
    std::span<RenderFrameData::Tile> tiles, const AssetManifest& manifest, FrameArena* arena)
{
    for (const JoinedWall family : joinedWallFamilies) {
        if (std::ranges::none_of(tiles, [&](const auto& tile) { return tile.joinedWall == family; }))
            continue;
        // Only walls of the same family join.
        const auto occupied = occupiedCells(tiles, arena, [&](const auto& tile) {
            return tile.joinedWall == family && compatibleJoinedWall(tile) && !tile.isEditorPreview;
        });
        const auto& names = joinedWallModelNames(family);
        constexpr std::size_t variants = hedgeWallModelNames[0].size();
        // A module for each mask of the four sides is as many as any family has.
        std::array<std::array<std::optional<RenderModel>, variants>, 16> models;
        assert(names.size() <= models.size());
        for (std::size_t shape = 0; shape < names.size(); ++shape) {
            for (std::size_t variant = 0; variant < variants; ++variant) {
                models[shape][variant] = manifest.findModelIdByName(names[shape][variant]);
            }
        }
        for (auto& tile : tiles) {
            if (tile.joinedWall != family || !compatibleJoinedWall(tile)) continue;
            const std::size_t variant = tile.joinedWallVariant % variants;
            const uint8_t exposed = tileModuleExposedSides(tile.cell, occupied);
            // An unturned family has a module for each mask, used as authored.
            const auto selected = joinedWallUnturned(family)
                ? TileModule { .shapeIndex = exposed, .quarterTurns = 0 }
                : tileModuleForMask(exposed, tile.authoredRotationQuarterTurns);
            // A partial manifest keeps the brush's own block.
            if (const auto model = models[selected.shapeIndex][variant]) {
                tile.model = *model;
                tile.modelRotationQuarterTurns = selected.quarterTurns;
            }
        }
    }
}

} // namespace sokoban
