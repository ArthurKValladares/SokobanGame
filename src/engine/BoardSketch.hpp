#pragma once

#include "engine/Puzzle.hpp"

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>

// Boards as small text drawings, for making and reading levels without the
// Maker. docs/level-tools.md describes the notation:
//
//   hero cleric
//   key p  plate cyan
//   key D  gate cyan
//   key c  crystal on plate cyan
//   board
//   #######
//   #C.c.D#
//   #..p.E#
//   #######
//
// A drawing has what a level plays with and leaves out its looks: rock kinds,
// decorations and lighting.
namespace sokoban {

struct GameState;

namespace boardSketch {

// What drawings call a tile. All versions of a wall or of the ground are one
// thing, as they only look different.
[[nodiscard]] std::string nameOf(TileType tile);

// Makes the board through the Maker's own editor, so that it is wired and
// stacked as one painted there. Throws std::runtime_error, with the line, for
// a drawing that makes no sense.
[[nodiscard]] Puzzle::Definition parse(std::string_view text);

// A board from a file: a drawing, unless it is one of the game's .scr files.
[[nodiscard]] bool isBoardFile(const std::filesystem::path& path);
[[nodiscard]] Puzzle::Definition load(const std::filesystem::path& path);

// The drawing of a board, which parse() reads back.
[[nodiscard]] std::string write(const Puzzle::Definition& definition);

} // namespace boardSketch

// Draws one board again and again while it is played. A thing keeps its
// character from one drawing to the next.
class BoardStateDrawing {
public:
    BoardStateDrawing(const Puzzle& puzzle, const Puzzle::Definition& definition);

    // The layers that have anything to see beside each other, from the lowest,
    // and then where the beams are.
    [[nodiscard]] std::string draw(const GameState& state);
    // What the characters of the drawings so far mean, but for the usual ones.
    [[nodiscard]] std::string key() const;

private:
    [[nodiscard]] char symbolFor(const std::string& thing);
    [[nodiscard]] char symbolAt(const GameState& state, GridPosition3 cell);

    const Puzzle& puzzle_;
    Puzzle::Definition colors_;
    std::map<std::string, char> symbols_;
    std::set<char> taken_;
};

} // namespace sokoban
