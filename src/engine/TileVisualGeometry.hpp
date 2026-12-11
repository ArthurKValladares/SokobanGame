#pragma once

#include "engine/TileType.hpp"
#include "engine/render/RenderTypes.hpp"

namespace sokoban {

class AssetManifest;

// Shared by the editor, thumbnail baker and offline ground compiler.
[[nodiscard]] RenderFrameData::Tile groundTileVisual(
    TileType tile, GridPosition3 cell, const AssetManifest& manifest, float scale);

void applyTileScale(RenderFrameData::Tile& tile, float scale);

} // namespace sokoban
