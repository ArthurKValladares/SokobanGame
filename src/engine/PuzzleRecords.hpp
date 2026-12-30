#pragma once

#include "engine/Puzzle.hpp"

#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// How board files are read and written. A file is its records, one line each
// (`@gate {"cell":[1,0,1],…}`), and then the rows of its layers. Everything
// here says only what is wrong with a board; inSource() adds which one it is.
namespace sokoban::puzzleRecords {

[[noreturn]] void fail(const auto&... parts)
{
    std::string reason;
    (reason.append(std::string_view(parts)), ...);
    throw std::runtime_error(reason);
}

// Does `work`, and names the file or the board in what it throws.
decltype(auto) inSource(std::string_view source, const auto& work)
{
    try {
        return work();
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(std::string(error.what()) + ": " + std::string(source));
    }
}

// A tile whose symbol is not printable. The rows of a file have another
// symbol in its place (printedSymbol), and a record says what is there.
struct Piece {
    GridPosition3 cell {};
    TileType tile = TileType::Air;
    std::string_view kind;
};

// What the lines of a file say, before the parts of it are put together.
struct BoardFile {
    Puzzle::Definition board;
    std::vector<Piece> pieces;
    // Of old files, for upgradeOldBoard.
    std::vector<Piece> oldLecterns;
    std::vector<Puzzle::Elevator> oldElevators;
    bool hasOldSelectorTargets = false;
};

using Lines = std::vector<std::string>;

enum class RecordRule {
    // Any number of lines, before the first layer.
    BeforeLayers,
    // The same, but at most one line.
    Once,
    // Also after the first layer, and in a file without layers.
    Anywhere,
};

struct RecordType {
    // As it is written after the '@'.
    std::string_view name;
    // For errors.
    std::string_view kind;
    // Adds what the text after the name says.
    void (*read)(std::string_view text, BoardFile& file) = nullptr;
    // Adds the lines for all that a board has of it. The records of pieces
    // have none: pieceRecord() writes them.
    void (*write)(const Puzzle::Definition& board, Lines& lines) = nullptr;
    RecordRule rule = RecordRule::BeforeLayers;
};

// Every type of record but the heroes', in the order that they are written.
[[nodiscard]] std::span<const RecordType> recordTypes();
// The hero that a record of this name places, or null.
[[nodiscard]] const CharacterDefinition* recordedHero(std::string_view name);
void readHero(const CharacterDefinition& hero, std::string_view text, BoardFile& file);

// Stands in the rows for a piston or a powerup. It was once a tile of its own,
// the decorative block (see upgradeOldBoard).
inline constexpr char placeholderSymbol = 'D';
// The symbol that a tile has in the rows of a file.
[[nodiscard]] char printedSymbol(TileType tile);
// The record of a piece, or an empty line if the tile has none. A file has its
// pieces in this order, and those with the same one by cell.
struct PieceRecord {
    int order = 0;
    std::string line;
};
[[nodiscard]] PieceRecord pieceRecord(
    TileType tile, GridPosition3 cell, const std::vector<Puzzle::Piston>& pistons);

// The symbol of a cell, or null outside the rows.
[[nodiscard]] auto* symbolAt(auto& layers, GridPosition3 cell)
{
    using Symbol = std::remove_reference_t<decltype(layers[0][0][0])>;
    const auto within = [](int index, const auto& list) { return index >= 0 && std::cmp_less(index, list.size()); };
    if (!within(cell.z, layers)) return static_cast<Symbol*>(nullptr);
    auto& rows = layers[static_cast<std::size_t>(cell.z)];
    if (!within(cell.y, rows)) return static_cast<Symbol*>(nullptr);
    auto& row = rows[static_cast<std::size_t>(cell.y)];
    return within(cell.x, row) ? &row[static_cast<std::size_t>(cell.x)] : nullptr;
}

// Brings what an older version of the game saved up to date, in memory only:
// opening a board cannot rewrite its file.
void upgradeOldBoard(BoardFile& file);

// Checks every record of a board and puts each list in the order that it is
// written in, so that reading, saving and playing a board agree on one. Fences
// among the rows become records.
void canonicalize(Puzzle::Definition& board);
// Makes each grate that has nothing left below it in its cell the tile of that
// cell, and drops those over what now fills the cell.
void settleGrates(Puzzle::Definition& board);

} // namespace sokoban::puzzleRecords
