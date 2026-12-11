#pragma once

#include "engine/PuzzleId.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace sokoban {

// Manifest texture names for ground splatting. Declared here so the frame
// builder and the asset-requirement planner cannot drift apart: a texture
// that is resolved but never required would silently sample the fallback.
inline constexpr std::string_view groundSplatBaseTextureName = "GroundGrass";
inline constexpr std::string_view groundSplatDetailTextureName = "GroundRock";
inline constexpr std::string_view groundSplatTexture2Name = "GroundAutumnGrass";
inline constexpr std::string_view groundSplatTexture3Name = "GroundAutumnRock";
inline constexpr std::string_view groundRockSideTextureName = "GroundRockSide";
inline constexpr std::string_view groundSplatMapTextureName = "GroundSplatMap";

// Optional paint resources belong to a stable puzzle ID.
[[nodiscard]] inline std::string groundSplatMapTextureNameForPuzzle(PuzzleId puzzle)
{
    return std::string(groundSplatMapTextureName) + "Puzzle" + std::to_string(puzzle.value);
}

[[nodiscard]] inline std::string groundSplatMapAssetPathForPuzzle(PuzzleId puzzle)
{
    return "custom/textures/" + groundSplatMapTextureNameForPuzzle(puzzle) + ".png";
}

// Stable-ID naming for separately authored overworld screens. These must not
// use layout slots: moving a screen in the topology must preserve its paint.
[[nodiscard]] inline std::string groundSplatMapTextureNameForOverworldScreen(
    uint32_t screenId)
{
    return std::string(groundSplatMapTextureName) +
        "Overworld" + std::to_string(screenId);
}

[[nodiscard]] inline std::string groundSplatMapAssetPathForOverworldScreen(
    uint32_t screenId)
{
    return "custom/textures/ground_splat_overworld_" +
        std::to_string(screenId) + ".png";
}

} // namespace sokoban
