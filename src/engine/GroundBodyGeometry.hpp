#pragma once

#include "engine/render/RenderTypes.hpp"

#include <span>

namespace sokoban {

class FrameArena;

// Hand ground and cliff cells whose paint names a baked body set over to it:
// records which neighbours continue the same body, whether anything stands on
// the cell and whether its underside shows. Runs after paint is applied and
// before the modelled kits, which then leave these cells alone. A body only
// joins cells of its own set and kind, so every other contact stays closed.
void processGroundBodyGeometry(std::span<RenderFrameData::Tile> tiles, FrameArena* arena = nullptr);

} // namespace sokoban
