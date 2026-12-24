#include "engine/MakerTileGraph.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace sokoban {
namespace {

// One entry for each tile that MakerPuzzleTiles can hold.
bool countsAsOneTile(TileType tile)
{
    // A puzzle's generic start counts as the hero it stands for.
    if (tile == TileType::Air || tile == TileType::Player) return false;
    const auto* group = editorTilePalette::groupFor(tile);
    return !group || group->tiles.front() == tile;
}

// Pulls what is linked together and pushes everything apart, in a square of
// side 1 around the origin.
void settle(
    std::span<Vec2> places,
    std::span<const MakerTileGraph::Node> nodes,
    std::span<const MakerTileGraph::Link> links)
{
    constexpr int steps = 300;
    const auto count = static_cast<float>(places.size());
    const float spacing = 1.0f / std::sqrt(count);
    std::vector<Vec2> moves(places.size());
    for (int step = 0; step < steps; ++step) {
        std::ranges::fill(moves, Vec2 {});
        for (std::size_t a = 0; a < places.size(); ++a) {
            for (std::size_t b = a + 1; b < places.size(); ++b) {
                const Vec2 apart = places[a] - places[b];
                const Vec2 push = apart *
                    (spacing * spacing / std::max(lengthSquared(apart), 1e-6f));
                moves[a] += push;
                moves[b] -= push;
            }
            // Keeps tiles that share no puzzle from drifting away.
            moves[a] -= places[a] * 0.6f;
        }
        for (const auto& link : links) {
            // How much of the rarer tile's use is with the other. Raw counts
            // would pull everything onto the few most used tiles.
            const float together = static_cast<float>(link.puzzles) /
                static_cast<float>(std::min(
                    nodes[link.from].puzzles, nodes[link.to].puzzles));
            const Vec2 apart = places[link.from] - places[link.to];
            const Vec2 pull = apart *
                (length(apart) / spacing * together * together * 4.0f / count);
            moves[link.from] -= pull;
            moves[link.to] += pull;
        }
        const float longest = 0.1f *
            (1.0f - static_cast<float>(step) / static_cast<float>(steps));
        for (std::size_t i = 0; i < places.size(); ++i) {
            const float distance = length(moves[i]);
            if (distance > 0.0f)
                places[i] +=
                    moves[i] * (std::min(distance, longest) / distance);
        }
    }
}

// Moves boxes that overlap apart, the shorter way, inside `size`.
void separate(std::span<Vec2> places, std::span<const Vec2> boxes, Vec2 size)
{
    const auto keepInside = [&](std::size_t i) {
        const Vec2 half = boxes[i] * 0.5f;
        places[i].x =
            std::clamp(places[i].x, half.x, std::max(half.x, size.x - half.x));
        places[i].y =
            std::clamp(places[i].y, half.y, std::max(half.y, size.y - half.y));
    };
    for (std::size_t i = 0; i < places.size(); ++i)
        keepInside(i);
    for (int step = 0; step < 400; ++step) {
        bool moved = false;
        for (std::size_t a = 0; a < places.size(); ++a) {
            for (std::size_t b = a + 1; b < places.size(); ++b) {
                const Vec2 apart = places[b] - places[a];
                const Vec2 reach = (boxes[a] + boxes[b]) * 0.5f;
                const Vec2 overlap { reach.x - std::abs(apart.x),
                                     reach.y - std::abs(apart.y) };
                if (overlap.x <= 0.01f || overlap.y <= 0.01f) continue;
                moved = true;
                Vec2 push;
                if (overlap.x < overlap.y)
                    push.x = std::copysign(overlap.x * 0.5f, apart.x);
                else
                    push.y = std::copysign(overlap.y * 0.5f, apart.y);
                places[a] -= push;
                places[b] += push;
                keepInside(a);
                keepInside(b);
            }
        }
        if (!moved) break;
    }
}

} // namespace

MakerPuzzleTiles MakerTileGraph::allTiles()
{
    MakerPuzzleTiles tiles;
    for (const auto& definition : tileTypeDefinitions()) {
        if (countsAsOneTile(definition.type))
            tiles.set(static_cast<std::size_t>(definition.type));
    }
    return tiles;
}

void MakerTileGraph::build(
    std::span<const Puzzle> puzzles,
    const MakerPuzzleTiles& shown)
{
    nodes_.clear();
    pairs_.clear();
    const auto tiles = allTiles() & shown;
    for (const auto& definition : tileTypeDefinitions()) {
        const auto tile = static_cast<std::size_t>(definition.type);
        if (!tiles.test(tile)) continue;
        const auto uses =
            std::ranges::count_if(puzzles, [&](const Puzzle& puzzle) {
                return puzzle.tiles.test(tile);
            });
        nodes_.push_back({ definition.type, static_cast<uint32_t>(uses) });
    }
    std::ranges::stable_sort(nodes_, std::greater {}, &Node::puzzles);
    used_ = static_cast<std::size_t>(
        std::ranges::find(nodes_, 0U, &Node::puzzles) - nodes_.begin());
    for (std::size_t from = 0; from < used_; ++from) {
        for (std::size_t to = from + 1; to < used_; ++to) {
            MakerPuzzleTiles both;
            both.set(static_cast<std::size_t>(nodes_[from].tile));
            both.set(static_cast<std::size_t>(nodes_[to].tile));
            const auto shared =
                std::ranges::count_if(puzzles, [&](const Puzzle& puzzle) {
                    return (puzzle.tiles & both) == both;
                });
            pairs_.push_back({ from, to, static_cast<uint32_t>(shared) });
        }
    }
    std::ranges::stable_sort(pairs_, std::greater {}, &Link::puzzles);
    linked_ = static_cast<std::size_t>(
        std::ranges::find(pairs_, 0U, &Link::puzzles) - pairs_.begin());
}

void MakerTileGraph::arrange(Vec2 size, std::span<const Vec2> boxes)
{
    if (used_ == 0) return;
    // A spiral with the most used tiles in the middle.
    std::vector<Vec2> places(used_);
    for (std::size_t i = 0; i < used_; ++i) {
        const float turn = static_cast<float>(i) * 2.39996323f;
        const float reach = 0.5f *
            std::sqrt((static_cast<float>(i) + 0.5f) /
                      static_cast<float>(used_));
        places[i] = Vec2 { std::cos(turn), std::sin(turn) } * reach;
    }
    settle(places, usedNodes(), links());

    // Stretch over all the room there is.
    Vec2 low = places.front();
    Vec2 high = low;
    for (const Vec2 place : places) {
        low = { std::min(low.x, place.x), std::min(low.y, place.y) };
        high = { std::max(high.x, place.x), std::max(high.y, place.y) };
    }
    const auto stretch = [](float value, float from, float to, float room) {
        return to - from > 1e-4f ? (value - from) / (to - from) * room
                                 : room * 0.5f;
    };
    for (Vec2& place : places) {
        place = { stretch(place.x, low.x, high.x, size.x),
                  stretch(place.y, low.y, high.y, size.y) };
    }
    separate(places, boxes, size);
    for (std::size_t i = 0; i < used_; ++i)
        nodes_[i].position = places[i];
}

} // namespace sokoban
