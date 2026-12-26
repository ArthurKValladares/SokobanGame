#pragma once

#include "engine/Puzzle.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Beams need a gem in a gem receiver somewhere on the board. Tests about what
// a beam does are not about that, so this puts a filled receiver on a shelf of
// its own, two layers above the board's last cell: out of reach of its beams
// and heroes, and last among its movables, whose indices stay as written.
//
// A board without an emitter, or with a receiver of its own, is left alone.
inline sokoban::Puzzle::Definition withBeamPower(sokoban::Puzzle::Definition board)
{
    using namespace sokoban;
    const auto holds = [&](auto&& wanted) {
        return std::ranges::any_of(board.layers, [&](const auto& layer) {
            return std::ranges::any_of(layer, [&](const std::string& row) {
                return std::ranges::any_of(row, [&](char symbol) {
                    const auto tile = charToTileType(symbol);
                    return tile && wanted(*tile);
                });
            });
        });
    };
    const auto isReceiver = [](TileType tile) { return tile == TileType::GemReceiver; };
    if (!holds(tileTypeIsBeamEmitter) || holds(isReceiver) ||
        std::ranges::any_of(board.plates, isReceiver, &Puzzle::Plate::tile)) {
        return board;
    }
    std::size_t width = 0, height = 0;
    for (const auto& layer : board.layers) {
        height = std::max(height, layer.size());
        for (const std::string& row : layer) width = std::max(width, row.size());
    }
    const std::vector<std::string> empty(height, std::string(width, ' '));
    for (const TileType tile : { TileType::Ground, TileType::Gem }) {
        board.layers.push_back(empty);
        board.layers.back().back().back() = tileTypeToChar(tile);
    }
    board.plates.push_back({
        .cell = { static_cast<int>(width) - 1, static_cast<int>(height) - 1,
            static_cast<int>(board.layers.size()) - 1 },
        .tile = TileType::GemReceiver,
    });
    return board;
}

inline sokoban::Puzzle loadWithBeamPower(
    sokoban::Puzzle::Definition board, std::string_view name)
{
    return sokoban::Puzzle::loadFromDefinition(withBeamPower(std::move(board)), name);
}
