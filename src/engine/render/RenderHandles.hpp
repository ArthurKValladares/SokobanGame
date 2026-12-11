#pragma once

#include <cstddef>
#include <cstdint>

namespace sokoban {

// Runtime model identity: 0 is the built-in untextured unit cube, and any
// other value addresses entry value-1 of the asset manifest's model list.
struct RenderModel {
    uint32_t value = 0;

    [[nodiscard]] constexpr bool isCube() const { return value == 0; }
    [[nodiscard]] constexpr std::size_t index() const { return value - 1; }
    friend constexpr bool operator==(RenderModel, RenderModel) = default;
};

inline constexpr RenderModel cubeModel {};

// Runtime animation identity: 0 means "no animation"; any other value
// addresses entry value-1 of the asset manifest's animation list.
struct RenderAnimation {
    uint32_t value = 0;

    [[nodiscard]] constexpr bool isNone() const { return value == 0; }
    [[nodiscard]] constexpr std::size_t index() const { return value - 1; }
    friend constexpr bool operator==(RenderAnimation, RenderAnimation) = default;
};

inline constexpr RenderAnimation noAnimation {};

// Runtime texture identity: 0 means no texture; any other value addresses
// entry value-1 of the asset manifest's descriptor texture list.
struct RenderTexture {
    uint32_t value = 0;

    [[nodiscard]] constexpr bool isNone() const { return value == 0; }
    [[nodiscard]] constexpr std::size_t index() const { return value - 1; }
    friend constexpr bool operator==(RenderTexture, RenderTexture) = default;
};

inline constexpr RenderTexture noTexture {};

} // namespace sokoban
