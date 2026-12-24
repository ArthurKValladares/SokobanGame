#pragma once

#include "engine/MakerPuzzleTiles.hpp"
#include "engine/Math.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace sokoban {

// Which tiles the puzzles of a campaign use, and which they use together. A
// node is a tile, and a link joins two tiles that at least one puzzle has both
// of. The variants of a tile count as one, as they do in MakerPuzzleTiles.
class MakerTileGraph {
public:
    struct Puzzle {
        std::string id;
        std::string name;
        MakerPuzzleTiles tiles;
    };
    struct Node {
        TileType tile = TileType::Air;
        uint32_t puzzles = 0;
        // Set by arrange().
        Vec2 position {};
    };
    struct Link {
        // Into nodes().
        std::size_t from = 0;
        std::size_t to = 0;
        uint32_t puzzles = 0;
    };

    // One entry for all the variants of a tile, as in MakerPuzzleTiles.
    [[nodiscard]] static MakerPuzzleTiles allTiles();

    // Tiles out of `shown` that no puzzle uses are nodes too, after the
    // others, so that a list of the nodes tells what is missing. They are in
    // no pair.
    void build(std::span<const Puzzle> puzzles, const MakerPuzzleTiles& shown);

    // Places the used nodes inside `size`, with those that are often together
    // near each other. `boxes` has what each node takes up around its
    // position, by index. The same graph always gets the same places.
    void arrange(Vec2 size, std::span<const Vec2> boxes);

    // From the most used to the least.
    [[nodiscard]] std::span<const Node> nodes() const { return nodes_; }
    [[nodiscard]] std::span<const Node> usedNodes() const
    {
        return nodes().first(used_);
    }
    // From the most puzzles to the fewest.
    [[nodiscard]] std::span<const Link> links() const
    {
        return pairs().first(linked_);
    }
    // The links, and then the used tiles that no puzzle has together.
    [[nodiscard]] std::span<const Link> pairs() const { return pairs_; }
    [[nodiscard]] uint32_t mostPuzzles() const
    {
        return nodes_.empty() ? 0 : nodes_.front().puzzles;
    }
    [[nodiscard]] uint32_t mostShared() const
    {
        return linked_ == 0 ? 0 : pairs_.front().puzzles;
    }

private:
    std::vector<Node> nodes_;
    std::size_t used_ = 0;
    std::vector<Link> pairs_;
    std::size_t linked_ = 0;
};

} // namespace sokoban
