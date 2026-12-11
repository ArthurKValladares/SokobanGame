#include "engine/TileVisualGeometry.hpp"

#include "engine/GroundTileGeometry.hpp"
#include "engine/render/SceneConfig.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {

void applyTileScale(RenderFrameData::Tile& tile, float scale)
{
    scale = std::clamp(scale, config::minTileScale, config::maxTileScale);
    if (std::abs(scale - 1.0f) < 0.0001f) {
        return;
    }

    const Vec2 center {
        tile.position.x + tile.size.x * 0.5f,
        tile.position.y + tile.size.y * 0.5f,
    };
    tile.size = { tile.size.x * scale, tile.size.y * scale };
    tile.position = {
        center.x - tile.size.x * 0.5f,
        center.y - tile.size.y * 0.5f,
    };
    tile.height *= scale;
}

RenderFrameData::Tile groundTileVisual(
    TileType tile, GridPosition3 cell, const AssetManifest& manifest, float scale)
{
    const RenderModel model = manifest.modelForTile(tile);
    RenderFrameData::Tile visual {
        .cell = cell,
        .position = { static_cast<float>(cell.x), static_cast<float>(cell.y) },
        .color = tileColor(tile),
        .baseElevation = static_cast<float>(cell.z),
        .height = 1.0f,
        .model = model,
        .effect = RenderSurfaceEffect::GroundSplat,
        .groundRockVariant = groundRockVariantFor(tile),
        .groundModule = !model.isCube() && authoredGroundTileVariant(manifest.model(model)).has_value(),
        .groundTop = true,
    };
    applyTileScale(visual, scale);
    return visual;
}

} // namespace sokoban
