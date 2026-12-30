#include "engine/AuthoredRecords.hpp"
#include "engine/Lookup.hpp"
#include "engine/PathText.hpp"
#include "engine/PuzzleRecords.hpp"
#include "engine/TileTypes.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <set>
#include <utility>

// Board files as a whole: the records, then the rows of each layer.
namespace sokoban {
namespace {

using namespace puzzleRecords;

constexpr std::string_view layerPrefix = "@layer ";

// A line such as `@gate {…}`, split at its space. The name is empty for one
// that is no record, which makes it a row.
struct RecordLine {
    std::string_view name;
    std::string_view text;

    explicit RecordLine(std::string_view line)
    {
        const auto space = line.find(' ');
        if (!line.starts_with('@') || space == std::string_view::npos) return;
        name = line.substr(1, space - 1);
        text = line.substr(space + 1);
    }
};

bool isLayerNumber(std::string_view text, std::size_t expected)
{
    std::size_t layer = 0;
    const auto read = std::from_chars(text.data(), text.data() + text.size(), layer);
    return read.ec == std::errc {} && read.ptr == text.data() + text.size() && layer == expected;
}

// Does `read`, and says which record it is about in what it throws.
void readRecord(std::string_view kind, const auto& read)
{
    try {
        read();
    } catch (const nlohmann::json::exception& error) {
        fail("Invalid ", kind, " JSON: ", error.what());
    } catch (const std::runtime_error& error) {
        fail("Invalid ", kind, ": ", error.what());
    }
}

// The oldest boards are nothing but the rows of their one layer. They may
// have the records of their pieces, and nothing else.
BoardFile readLines(const Lines& lines)
{
    BoardFile file;
    auto& layers = file.board.layers;
    const bool layered = std::ranges::any_of(
        lines, [](const std::string& line) { return line.starts_with(layerPrefix); });
    if (!layered) layers.emplace_back();
    std::set<std::string_view> seen;
    for (const std::string& line : lines) {
        const RecordLine record(line);
        if (line.starts_with(layerPrefix)) {
            if (!isLayerNumber(record.text, layers.size())) {
                fail("Layer headers must be sequential, starting with '@layer 0'");
            }
            layers.emplace_back();
        } else if (const auto* hero = recordedHero(record.name)) {
            readRecord(hero->name, [&] { readHero(*hero, record.text, file); });
        } else if (const auto* type = findIn(recordTypes(), record.name, &RecordType::name)) {
            if (type->rule != RecordRule::Anywhere) {
                if (!layered) fail("Puzzle metadata requires explicit '@layer 0' sections");
                if (!layers.empty()) fail("'@", type->name, "' records must appear before '@layer 0'");
            }
            if (type->rule == RecordRule::Once && !seen.insert(type->name).second) {
                fail("Puzzle contains more than one '@", type->name, "' directive");
            }
            readRecord(type->kind, [&] { type->read(record.text, file); });
        } else if (!layered || !line.empty()) {
            if (layers.empty()) fail("Puzzle data appears before '@layer 0'");
            layers.back().push_back(line);
        }
    }
    return file;
}

// Puts a piece in the place of the symbol that the rows have for it.
void place(const Piece& piece, Puzzle::Definition& board)
{
    const auto refuse = [&](const auto&... why) {
        fail("The ", piece.kind, " at ", std::to_string(piece.cell.x), ",", std::to_string(piece.cell.y), ",",
            std::to_string(piece.cell.z), " ", why...);
    };
    char* symbol = symbolAt(board.layers, piece.cell);
    if (!symbol) return refuse("is outside the board");
    std::string expected;
    for (int turns = 0; turns < 4; ++turns) {
        // Only the symbol has the direction of a beam or a mirror.
        const TileType tile = rotateTileType(piece.tile, turns);
        const char printed = printedSymbol(tile);
        if (*symbol == printed) {
            *symbol = tileTypeToChar(tile);
            return;
        }
        if (!contains(expected, printed)) expected += printed;
    }
    const TileType here = charToTileType(*symbol).value_or(TileType::Air);
    if (tileTypeIsPowerup(piece.tile) && tileTypeCanCoverSurface(here, piece.tile)) {
        board.plates.push_back({ piece.cell, piece.tile });
    } else if (piece.tile == TileType::GrateFloor && tileTypeFitsUnderGrate(here)) {
        board.fences.push_back({ piece.cell, piece.tile });
    } else if (here == piece.tile) {
        refuse("has more than one record");
    } else {
        refuse("needs one of these in its cell: ", expected, tileTypeIsPowerup(piece.tile) ? ", or a unit" : "");
    }
}

BoardFile readBoard(const Lines& lines)
{
    if (lines.empty()) fail("Puzzle is empty");
    BoardFile file = readLines(lines);
    if (std::ranges::any_of(file.board.layers, &Lines::empty)) {
        fail("Every layer must contain at least one row");
    }
    // What is below a grate in its cell has to be there before it.
    std::ranges::stable_partition(file.pieces, [](const Piece& piece) { return piece.tile != TileType::GrateFloor; });
    for (const Piece& piece : file.pieces) place(piece, file.board);
    upgradeOldBoard(file);
    canonicalize(file.board);
    return file;
}

// Takes the pieces out of the rows and returns their records.
Lines takePieces(Puzzle::Definition& board)
{
    std::vector<PieceRecord> records;
    std::size_t pistons = 0;
    authored::forEachCell(board.layers, [&](GridPosition3 cell, char& symbol) {
        const auto tile = charToTileType(symbol);
        if (!tile || symbol == printedSymbol(*tile)) return;
        symbol = printedSymbol(*tile);
        pistons += tileTypeIsPiston(*tile);
        if (auto record = pieceRecord(*tile, cell, board.pistons); !record.line.empty()) {
            records.push_back(std::move(record));
        }
    });
    if (pistons != board.pistons.size()) fail("Piston metadata cell must contain a Piston tile");
    std::ranges::stable_sort(records, {}, &PieceRecord::order);
    Lines lines;
    for (PieceRecord& record : records) lines.push_back(std::move(record.line));
    return lines;
}

} // namespace

Puzzle::Definition Puzzle::parseDefinition(const std::vector<std::string>& lines, std::string_view sourceName)
{
    return inSource(sourceName, [&] { return readBoard(lines).board; });
}

std::vector<std::string> Puzzle::serializeDefinition(const Definition& definition)
{
    return inSource("serialized puzzle", [&] {
        Definition board = definition;
        canonicalize(board);
        Lines lines = takePieces(board);
        const std::size_t pieces = lines.size();
        for (const RecordType& type : recordTypes()) {
            if (type.write) type.write(board, lines);
        }
        if (lines.empty() && board.layers.size() == 1) return board.layers.front();
        if (lines.size() > pieces) lines.emplace_back();
        for (std::size_t layer = 0; layer < board.layers.size(); ++layer) {
            if (layer > 0) lines.emplace_back();
            lines.push_back(std::string(layerPrefix) + std::to_string(layer));
            std::ranges::move(board.layers[layer], std::back_inserter(lines));
        }
        return lines;
    });
}

Puzzle::LayerRows Puzzle::parseLayerRows(const std::vector<std::string>& lines, std::string_view sourceName)
{
    return parseDefinition(lines, sourceName).layers;
}

std::vector<std::string> Puzzle::serializeLayerRows(const LayerRows& layers)
{
    return serializeDefinition({ .layers = layers });
}

std::string Puzzle::fileText(const std::vector<std::string>& lines)
{
    std::size_t size = lines.size();
    for (const std::string& line : lines) size += line.size();
    std::string text;
    text.reserve(size);
    for (const std::string& line : lines) {
        text += line;
        text += '\n';
    }
    return text;
}

Puzzle::Definition Puzzle::loadDefinitionFromFile(
    const std::filesystem::path& path, bool* hasLegacySelectorTargets)
{
    std::ifstream file(path);
    if (!file) throw std::runtime_error("Failed to open puzzle file: " + pathText(path));
    Lines lines;
    for (std::string line; std::getline(file, line);) {
        if (line.ends_with('\r')) line.pop_back();
        lines.push_back(std::move(line));
    }
    BoardFile board = inSource(pathText(path), [&] { return readBoard(lines); });
    if (hasLegacySelectorTargets && board.hasOldSelectorTargets) *hasLegacySelectorTargets = true;
    return std::move(board.board);
}

Puzzle Puzzle::loadFromFile(const std::filesystem::path& path)
{
    return loadFromDefinition(loadDefinitionFromFile(path), pathText(path));
}

Puzzle Puzzle::loadFromLines(const std::vector<std::string>& lines, std::string_view sourceName)
{
    return loadFromDefinition(parseDefinition(lines, sourceName), sourceName);
}

} // namespace sokoban
