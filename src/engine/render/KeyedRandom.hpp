#pragma once

#include <cstdint>

namespace sokoban {

// Spreads every bit of a value over all of the result.
[[nodiscard]] constexpr uint32_t mix(uint32_t value)
{
    value ^= value >> 16;
    value *= 0x7feb352dU;
    value ^= value >> 15;
    value *= 0x846ca68bU;
    value ^= value >> 16;
    return value;
}

// A stream of numbers in [0, 1) that depends on nothing but its key.
class Random {
public:
    explicit Random(uint32_t key) : state_(mix(key ^ 0x2545f491U)) {}

    [[nodiscard]] float next()
    {
        state_ = mix(state_ + 0x9e3779b9U);
        return static_cast<float>(state_ >> 8) * (1.0f / 16777216.0f);
    }

    [[nodiscard]] float between(float low, float high) { return low + (high - low) * next(); }

private:
    uint32_t state_;
};

} // namespace sokoban
