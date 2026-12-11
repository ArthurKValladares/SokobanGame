#pragma once

#include <cstdint>

namespace sokoban {

// Beams differ by color, and each color grants its own power to a hero
// standing in it (see rules::traceBeams). Append new colors: emitters are
// stored by tile type, four per color in this order.
enum class BeamColor : uint8_t {
    Green,
    Orange,
    Pink,
    Blue,
    Yellow,
    Red,
};

} // namespace sokoban
