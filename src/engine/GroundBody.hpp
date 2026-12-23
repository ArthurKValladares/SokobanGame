#pragma once

#include "engine/Math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace sokoban {

// The rock on the exposed sides of ground and cliff cells. Classic is the
// modelled sandstone kit. The others are baked wall surfaces, four tiles long
// and two layers high, that follow world position: they run on across tiles,
// round corners and up through layers, and take the board's rock colour.
// tools/make_ground_bodies.py bakes them.
enum class GroundBodySet : uint8_t {
    Classic,
    Ledges,
    Crags,
    Boulders,
    Earth,
};

inline constexpr std::array groundBodySets {
    GroundBodySet::Classic, GroundBodySet::Ledges, GroundBodySet::Crags,
    GroundBodySet::Boulders, GroundBodySet::Earth,
};

// As a board file spells them, in GroundBodySet order.
inline constexpr std::array<std::string_view, groundBodySets.size()> groundBodySetKeys {
    "classic", "ledges", "crags", "boulders", "earth",
};

// The albedo's manifest name; its maps add Normal, Orm and Height.
inline constexpr std::array<std::string_view, groundBodySets.size()> groundBodyTextureNames {
    "", "GroundBodyLedges", "GroundBodyCrags", "GroundBodyBoulders", "GroundBodyEarth",
};

[[nodiscard]] constexpr std::string_view groundBodySetKey(GroundBodySet set)
{
    return groundBodySetKeys[static_cast<std::size_t>(set) % groundBodySetKeys.size()];
}

[[nodiscard]] constexpr std::optional<GroundBodySet> groundBodySetFromKey(std::string_view key)
{
    for (const GroundBodySet set : groundBodySets) {
        if (groundBodySetKey(set) == key) return set;
    }
    return std::nullopt;
}

// A rock colour is what a colour picker shows (sRGB), not linear light.
struct GroundRockColor {
    std::string_view key;
    Vec3 color {};
};

inline constexpr std::array<GroundRockColor, 10> groundRockColors {{
    { "sandstone", { .725f, .620f, .460f } },
    { "loam", { .520f, .425f, .325f } },
    { "slate", { .470f, .505f, .560f } },
    { "frost", { .680f, .725f, .780f } },
    { "redrock", { .775f, .470f, .300f } },
    { "basalt", { .320f, .295f, .295f } },
    { "beach", { .800f, .745f, .640f } },
    { "marble", { .850f, .840f, .815f } },
    { "mossstone", { .530f, .565f, .430f } },
    { "dusk", { .560f, .455f, .500f } },
}};
inline constexpr Vec3 defaultGroundRockColor = groundRockColors[0].color;

// The rock of one ground or cliff tile.
struct GroundRock {
    GroundBodySet body = GroundBodySet::Classic;
    Vec3 color = defaultGroundRockColor;

    // Classic is modelled in its own colours, so its tint says nothing.
    [[nodiscard]] constexpr bool sameLook(const GroundRock& other) const
    {
        return body == other.body && (body == GroundBodySet::Classic || color == other.color);
    }

    bool operator==(const GroundRock&) const = default;
};

// Eight bits a channel pack exactly into the integer range of a float, which
// is how the colour reaches the shader. Mirrors unpackGroundRockColor in
// shaders/include/GroundBody.glsl.
[[nodiscard]] inline float packGroundRockColor(Vec3 color)
{
    const auto byte = [](float value) {
        return static_cast<uint32_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
    };
    return static_cast<float>(byte(color.x) | (byte(color.y) << 8U) | (byte(color.z) << 16U));
}

// How far the surface may stand behind the cell's face, in tiles, how far a
// ragged underside hangs below its cell, and where shadow casters stand.
inline constexpr float groundBodyInset = 0.16f;
inline constexpr float groundBodyFringeDepth = 0.62f;
inline constexpr float groundBodyShadowInset = 0.12f;
inline constexpr float groundBodyCliffShadowInset = 0.18f;

// Each face is drawn as a grid of this many cells a side, without vertex
// buffers. Mirrors GROUND_BODY_GRID in GroundBody.glsl.
inline constexpr uint32_t groundBodyGrid = 24;
inline constexpr uint32_t groundBodyVertexCount = groundBodyGrid * groundBodyGrid * 6;

// The eight same-layer neighbours of a cell, as bits. The first four match
// the N/E/S/W side bits, then NW, NE, SE and SW.
inline constexpr std::array<GridPosition, 8> groundBodyNeighborOffsets {{
    { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 }, { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 },
}};

enum class GroundBodyFace : uint32_t {
    Top,
    North,
    East,
    South,
    West,
};

// Mirrors the unpacking in GroundBody.glsl: neighbours in bits 0-7, the face
// in 8-10, then whether the top is open, the cliff form and the underside,
// the set in 14-16, an abutted underside in 17 and a change between
// ground and cliff below in 18. The neighbours of another rock follow from
// groundBodyMetShift on; the recorder sends those in another lane, so that
// each lane fits a float exactly.
inline constexpr uint32_t groundBodyMetShift = 19;
[[nodiscard]] constexpr uint32_t packGroundBodyFlags(uint8_t neighbors, GroundBodyFace face,
    bool capped, bool cliff, bool fringe, GroundBodySet set, bool abutted = false, uint8_t met = 0,
    bool blendBelow = false)
{
    return uint32_t { neighbors } | (static_cast<uint32_t>(face) << 8U) |
        (uint32_t { capped } << 11U) | (uint32_t { cliff } << 12U) |
        (uint32_t { fringe } << 13U) | (static_cast<uint32_t>(set) << 14U) |
        (uint32_t { abutted } << 17U) | (uint32_t { blendBelow } << 18U) |
        (uint32_t { met } << groundBodyMetShift);
}

} // namespace sokoban
