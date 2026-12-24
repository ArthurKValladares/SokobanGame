#include "engine/Lookup.hpp"
#include "engine/PuzzleRecords.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <utility>

// What older versions of the game saved, as the board that it is now.
namespace sokoban::puzzleRecords {
namespace {

// A lectern had its direction in its record, and one tile for all four. The
// other tiles say for themselves how they stand.
void turnOldLecterns(const BoardFile& file, Puzzle::Definition& board)
{
    for (const Piece& lectern : file.oldLecterns) {
        char* symbol = symbolAt(board.layers, lectern.cell);
        if (!symbol) fail("Lectern metadata must reference a Lectern tile");
        if (*symbol == tileTypeToChar(TileType::LecternSouth)) *symbol = tileTypeToChar(lectern.tile);
    }
}

// Elevators were solid blocks with any number of stops, and their riders stood
// on top, one layer above the stops that were written down. Now they are
// plates with two stops in the layer of their riders.
class ElevatorUpgrade {
public:
    ElevatorUpgrade(Puzzle::Definition& board, const std::vector<Puzzle::Elevator>& oldElevators)
        : board_(board), oldElevators_(oldElevators), depth_(static_cast<int>(board.layers.size()))
    {
        for (const auto& layer : board.layers) {
            height_ = std::max(height_, static_cast<int>(layer.size()));
            for (const auto& row : layer) width_ = std::max(width_, static_cast<int>(row.size()));
        }
    }

    void upgrade(const Puzzle::Elevator& old)
    {
        if (tileAt(old.cell) != TileType::Elevator) {
            fail("Elevator metadata cell must contain an Elevator tile");
        }
        // Never replace a second surface, scenery or a blocked ceiling.
        const GridPosition3 above { old.cell.x, old.cell.y, old.cell.z + 1 };
        const bool raise = !contains(board_.plates, above, &Puzzle::Plate::cell) &&
            (tileAt(above) == TileType::Air || tileTypeCanCoverSurface(tileAt(above), TileType::Elevator));
        const GridPosition3 start = raise ? above : old.cell;
        const std::vector<int> stops = otherStops(old, start);

        const int top = std::max(start.z, std::ranges::max(stops));
        while (std::cmp_greater_equal(top, board_.layers.size())) {
            board_.layers.emplace_back(height_, std::string(static_cast<std::size_t>(width_), ' '));
        }
        if (raise) moveUp(old.cell, start, stops.front() > start.z);
        board_.elevators.push_back({ .cell = start, .color = old.color, .levels = { start.z, stops.front() } });
        // Each further stop gets an elevator of its own from the first landing.
        for (std::size_t i = 1; i < stops.size(); ++i) {
            const GridPosition3 cell = clearColumn(start, stops[i]);
            setTile(cell, TileType::Elevator);
            board_.elevators.push_back({ .cell = cell, .color = old.color, .levels = { start.z, stops[i] } });
        }
    }

private:
    [[nodiscard]] TileType tileAt(GridPosition3 cell) const
    {
        const char* symbol = symbolAt(std::as_const(board_.layers), cell);
        return symbol ? charToTileType(*symbol).value_or(TileType::Wall) : TileType::Air;
    }

    // Rows end at their last tile, so they may have to grow.
    void setTile(GridPosition3 cell, TileType tile)
    {
        auto& rows = board_.layers[static_cast<std::size_t>(cell.z)];
        rows.resize(std::max(rows.size(), static_cast<std::size_t>(cell.y) + 1), " ");
        std::string& row = rows[static_cast<std::size_t>(cell.y)];
        row.resize(std::max(row.size(), static_cast<std::size_t>(cell.x) + 1), ' ');
        row[static_cast<std::size_t>(cell.x)] = tileTypeToChar(tile);
    }

    // The layers it goes to from `start`. There is always one.
    [[nodiscard]] std::vector<int> otherStops(const Puzzle::Elevator& old, GridPosition3 start) const
    {
        std::vector<int> stops;
        for (const int level : old.levels) {
            if (level < 0 || level >= depth_) fail("Elevator stop levels must refer to existing layers");
            const int stop = level + start.z - old.cell.z;
            if (stop != start.z && !contains(stops, stop)) stops.push_back(stop);
        }
        if (stops.empty()) {
            // Up, unless there is a ceiling.
            const bool blocked = tileAt({ start.x, start.y, start.z + 1 }) != TileType::Air;
            stops.push_back(blocked && start.z > 0 ? start.z - 1 : start.z + 1);
        }
        return stops;
    }

    void moveUp(GridPosition3 from, GridPosition3 to, bool goesUp)
    {
        // The floor around it goes on beneath the shaft. An elevator that goes
        // down needs that cell to stay open.
        TileType floor = TileType::Air;
        if (goesUp) {
            for (const GridPosition side : std::array {
                     GridPosition { -1, 0 }, GridPosition { 1, 0 }, GridPosition { 0, -1 }, GridPosition { 0, 1 } }) {
                if (tileTypeIsGround(tileAt(from + side))) {
                    floor = tileAt(from + side);
                    break;
                }
            }
        }
        setTile(from, floor);
        if (tileAt(to) == TileType::Air) setTile(to, TileType::Elevator);
        else board_.plates.push_back({ to, TileType::Elevator });
        if (floor != TileType::Air) return;
        for (Puzzle::TileRotation& rotation : board_.tileRotations) {
            if (rotation.cell == from) rotation.cell = to;
        }
    }

    [[nodiscard]] bool isClear(GridPosition column, int from, int to) const
    {
        const auto inColumn = [column](const Puzzle::Elevator& elevator) { return xy(elevator.cell) == column; };
        if (std::ranges::any_of(board_.elevators, inColumn) || std::ranges::any_of(oldElevators_, inColumn)) {
            return false;
        }
        for (int z = std::min(from, to); z <= std::max(from, to); ++z) {
            if (tileAt({ column.x, column.y, z }) != TileType::Air) return false;
            if (board_.waterLayer == static_cast<uint32_t>(z)) return false;
        }
        return true;
    }

    // The nearest column that is clear between two layers, the northern one of
    // two as near. A full board gets a new column at its right edge.
    [[nodiscard]] GridPosition3 clearColumn(GridPosition3 start, int stop)
    {
        int nearest = std::numeric_limits<int>::max();
        GridPosition3 found { width_, start.y, stop };
        for (int y = 0; y < height_; ++y) {
            for (int x = 0; x < width_; ++x) {
                const int distance = std::abs(x - start.x) + std::abs(y - start.y);
                if (distance == 0 || distance >= nearest || !isClear({ x, y }, start.z, stop)) continue;
                nearest = distance;
                found = { x, y, stop };
            }
        }
        if (found.x == width_) ++width_;
        return found;
    }

    Puzzle::Definition& board_;
    const std::vector<Puzzle::Elevator>& oldElevators_;
    // As the board was. Only the width grows with it.
    int depth_ = 0;
    int height_ = 0;
    int width_ = 0;
};

// Boards used to have a decorative block: a solid-looking tile that nothing
// could stand on and that the camera did not frame, which was how a level got
// scenery around its edges. Such a tile is now ground. When that would change
// what is framed, the board keeps the frame it had.
void replaceDecorativeBlocks(Puzzle::Definition& board)
{
    const auto hasBlock = [](const std::string& row) { return contains(row, placeholderSymbol); };
    if (std::ranges::none_of(board.layers,
            [&](const auto& rows) { return std::ranges::any_of(rows, hasBlock); })) return;
    const auto before = board.zoom ? board.zoom : Puzzle::automaticZoom(board);
    for (auto& rows : board.layers) {
        for (std::string& row : rows) {
            std::ranges::replace(row, placeholderSymbol, tileTypeToChar(TileType::Ground));
        }
    }
    if (before != Puzzle::automaticZoom(board)) board.zoom = before;
}

} // namespace

void upgradeOldBoard(BoardFile& file)
{
    turnOldLecterns(file, file.board);
    ElevatorUpgrade elevators(file.board, file.oldElevators);
    for (const Puzzle::Elevator& old : file.oldElevators) elevators.upgrade(old);
    replaceDecorativeBlocks(file.board);
}

} // namespace sokoban::puzzleRecords
