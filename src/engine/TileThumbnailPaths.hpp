#pragma once

#include "engine/TileType.hpp"

#include <string>

namespace sokoban::tileThumbnails {

// Where a baked thumbnail lives, relative to the assets root.
[[nodiscard]] std::string assetPathFor(TileType tile);

// Tiles worth baking: everything the palette offers that is actually drawn.
[[nodiscard]] bool shouldBake(TileType tile);

} // namespace sokoban::tileThumbnails
