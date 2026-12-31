#pragma once

#include "engine/EditorTilePalette.hpp"
#include "engine/Puzzle.hpp"
#include "engine/TileTypes.hpp"

#include <array>
#include <bitset>
#include <cstddef>

namespace sokoban {

using MakerPuzzleTiles = std::bitset<tileTypeCount>;

// Which puzzles to list by the tiles they use. No tiles lists them all.
struct MakerPuzzleTileFilter {
    MakerPuzzleTiles tiles;
    // One of the tiles is enough, and not only all of them together.
    bool any = false;

    [[nodiscard]] bool matches(const MakerPuzzleTiles& used) const
    {
        const auto shared = used & tiles;
        return any && tiles.any() ? shared.any() : shared == tiles;
    }
    [[nodiscard]] bool operator==(const MakerPuzzleTileFilter&) const = default;
};

// Read the editor definition so unfinished puzzles can be filtered too.
[[nodiscard]] inline MakerPuzzleTiles makerPuzzleTiles(
    const Puzzle::Definition& definition)
{
    // Match the palette's groups, so e.g. every direction of conveyor
    // counts, while the different beam colors remain independently searchable.
    static constexpr auto families = [] {
        std::array<TileType, tileTypeCount> result { };
        for (const auto& tile : tileTypeDefinitionTable)
            result[static_cast<std::size_t>(tile.type)] = tile.type;
        for (const auto& group : editorTilePalette::groups)
            for (const auto tile : group.variants())
                result[static_cast<std::size_t>(tile)] = group.tiles.front();
        return result;
    }();
    static constexpr auto tilesBySymbol = [] {
        std::array<TileType, 256> tiles { };
        for (const auto& tile : tileTypeDefinitionTable)
            tiles[static_cast<unsigned char>(tile.character)] = tile.type;
        return tiles;
    }();

    MakerPuzzleTiles used;
    const auto add = [&](TileType tile) {
        if (tile == TileType::Player)
            tile = startTileForCharacter(
                definition.character.value_or(CharacterType::Rogue));
        if (tile != TileType::Air)
            used.set(
                static_cast<std::size_t>(
                    families[static_cast<std::size_t>(tile)]));
    };
    for (const auto& layer : definition.layers) {
        for (const auto& row : layer) {
            for (char symbol : row)
                add(tilesBySymbol[static_cast<unsigned char>(symbol)]);
        }
    }
    // Covered surfaces and edge fences coexist with the grid occupant.
    for (const auto& plate : definition.plates)
        add(plate.tile);
    for (const auto& fence : definition.fences)
        add(fence.tile);
    if (definition.waterLayer) add(TileType::Water);
    return used;
}

} // namespace sokoban
