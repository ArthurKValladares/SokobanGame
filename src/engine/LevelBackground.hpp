#pragma once

#include "engine/Math.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace sokoban {

// What a level stands in.
//
// A Floating level hangs in the sky: the cloud banks, the islands far below
// and the mist under the board are drawn behind it. A Grounded level has no
// sky. Whatever its tiles and decorations leave uncovered is one flat colour
// (config::groundedBackgroundColor), which is there to be covered, and none
// of the sky's shaders or passes run.
enum class LevelType : uint8_t { Floating, Grounded };

namespace config {
// What a Grounded level shows where nothing covers it: magenta, dim enough
// that neither bloom nor the tone curve touches it, so it comes out as one
// flat colour that is plainly not part of any level.
inline constexpr Vec3 groundedBackgroundColor { 0.72f, 0.0f, 0.72f };
} // namespace config

inline constexpr std::string_view floatingLevelTypeName = "floating";
inline constexpr std::string_view groundedLevelTypeName = "grounded";

[[nodiscard]] constexpr std::string_view levelTypeName(LevelType type)
{
    return type == LevelType::Grounded ? groundedLevelTypeName : floatingLevelTypeName;
}

[[nodiscard]] constexpr std::optional<LevelType> levelTypeFromName(std::string_view name)
{
    if (name == floatingLevelTypeName) return LevelType::Floating;
    if (name == groundedLevelTypeName) return LevelType::Grounded;
    return std::nullopt;
}

// What the islands under a Floating level are made of and what grows on them.
// Every biome has the same islands, column for column, dressed as another
// place (render/BackgroundIslands.hpp), so changing a level's biome moves
// none of its islands. Woodland, green tops and broadleaf trees, is what
// every level had before there was a choice.
enum class IslandBiome : uint8_t {
    Woodland,
    Meadow,
    Autumn,
    Highland,
    Snow,
    Frozen,
    Desert,
    Canyon,
    Volcanic,
    Beach,
    Jungle,
    Bog,
    Marble,
};

// Each biome in the order above, with the name a level's file has for it.
struct IslandBiomeName {
    IslandBiome biome;
    std::string_view name;
};
inline constexpr std::array<IslandBiomeName, 13> islandBiomeNames { {
    { IslandBiome::Woodland, "woodland" },
    { IslandBiome::Meadow, "meadow" },
    { IslandBiome::Autumn, "autumn" },
    { IslandBiome::Highland, "highland" },
    { IslandBiome::Snow, "snow" },
    { IslandBiome::Frozen, "frozen" },
    { IslandBiome::Desert, "desert" },
    { IslandBiome::Canyon, "canyon" },
    { IslandBiome::Volcanic, "volcanic" },
    { IslandBiome::Beach, "beach" },
    { IslandBiome::Jungle, "jungle" },
    { IslandBiome::Bog, "bog" },
    { IslandBiome::Marble, "marble" },
} };

[[nodiscard]] constexpr std::string_view islandBiomeName(IslandBiome biome)
{
    return islandBiomeNames[static_cast<std::size_t>(biome)].name;
}

[[nodiscard]] constexpr std::optional<IslandBiome> islandBiomeFromName(std::string_view name)
{
    for (const IslandBiomeName& entry : islandBiomeNames) {
        if (entry.name == name) return entry.biome;
    }
    return std::nullopt;
}

// One of the islands that float below a Floating level as scenery, where
// the bake put it (render/BackgroundIslandBake.hpp).
struct BackgroundIsland {
    // The middle of the island's rim, in tiles. Always below the board.
    Vec3 position {};
    float yawDegrees = 0.0f;
    float scale = 1.0f;
    // Which of the island models (backgroundIslandCatalog::islands).
    uint8_t kind = 0;
    // Drawn as the one merged model of the far layer instead of a body, its
    // rocks and a draw for each tree.
    bool farCopy = false;
    // Decides everything the game still makes up about the island when it
    // draws it: its trees, its rise and fall and its rocks' beats.
    uint32_t key = 0;

    bool operator==(const BackgroundIsland&) const = default;
};

// The most islands a level's bake holds.
inline constexpr std::size_t backgroundIslandBakeCapacity = 12;

// A level's baked islands. They follow from the rest of the level, so they
// are never what makes two levels differ: any two of these compare equal,
// and a level's saved state, its undo history and its recovery journal do
// not notice a bake. Compare `seed` and `islands` where it matters.
struct BakedBackgroundIslands {
    // Keeps the arrangement steady from one bake of the level to the next.
    // Zero until the level is first baked.
    uint32_t seed = 0;
    // Empty until the level is baked, and then as many islands as found a
    // place where they show, which may be none.
    std::optional<std::vector<BackgroundIsland>> islands;

    bool operator==(const BakedBackgroundIslands&) const { return true; }
};

} // namespace sokoban
