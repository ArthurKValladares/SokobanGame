#pragma once

#include "engine/GroundBody.hpp"
#include "engine/TileType.hpp"

#include <string>

namespace sokoban::tileThumbnails {

// Where a baked thumbnail lives, relative to the assets root.
[[nodiscard]] std::string assetPathFor(TileType tile);

// A neutral cut-out of a rock set, drawn in the tint it is offered in. Written
// by tools/make_ground_bodies.py; empty for Classic, which has a tile's picture.
[[nodiscard]] std::string assetPathFor(GroundBodySet rock);

// Tiles worth baking: everything the palette offers that is actually drawn.
[[nodiscard]] bool shouldBake(TileType tile);

} // namespace sokoban::tileThumbnails
