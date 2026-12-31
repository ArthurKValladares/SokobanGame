#pragma once

#include "engine/GroundBody.hpp"
#include "engine/render/RenderTypes.hpp"

#include <array>
#include <cstdint>
#include <span>

namespace sokoban {

class FrameArena;

// Every face uses the same grid. Share the displaced vertices, keeping the
// two triangles of every square in their original order, diagonal and winding.
inline constexpr auto groundBodyGridIndices = [] {
    constexpr uint32_t stride = groundBodyGrid + 1;
    static_assert(stride * stride <= 65536);
    std::array<uint16_t, groundBodyVertexCount> indices {};
    auto* next = indices.data();
    for (uint32_t y = 0; y < groundBodyGrid; ++y) {
        for (uint32_t x = 0; x < groundBodyGrid; ++x) {
            const uint32_t start = y * stride + x;
            *next++ = static_cast<uint16_t>(start);
            *next++ = static_cast<uint16_t>(start + 1);
            *next++ = static_cast<uint16_t>(start + stride + 1);
            *next++ = static_cast<uint16_t>(start);
            *next++ = static_cast<uint16_t>(start + stride + 1);
            *next++ = static_cast<uint16_t>(start + stride);
        }
    }
    return indices;
}();

// Hand ground and cliff cells whose paint names a baked body set over to it:
// records which neighbours continue the same body, whether anything stands on
// the cell and whether its underside shows. Runs after paint is applied and
// before the modelled kits, which then leave these cells alone. A body only
// joins cells of its own set and kind, so every other contact stays closed.
void processGroundBodyGeometry(std::span<RenderFrameData::Tile> tiles, FrameArena* arena = nullptr);

} // namespace sokoban
