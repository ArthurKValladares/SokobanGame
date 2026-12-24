#include "engine/PuzzleEditor.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/EditorParts.hpp"
#include "engine/Lookup.hpp"
#include "engine/SplatCanvas.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <utility>

// Changing the size of the board, and its layers.
namespace sokoban {

void PuzzleEditor::resizeDocument(int width, int height, bool recordHistory)
{
    (void)resizeDocument(BoardResize { .size = { width, height } }, recordHistory);
}

bool PuzzleEditor::resizeDocument(BoardResize board, bool recordHistory, const GroundMaskLoader& loadMask)
{
    const GridPosition oldSize { static_cast<int>(documentWidth()), static_cast<int>(documentHeight()) };
    board.size = { std::max(board.size.x, 1), std::max(board.size.y, 1) };
    if (editingOverworld() && board != BoardResize { .size = oldSize }) {
        return refuse("Overworld screen dimensions are fixed by layout.json.");
    }
    auto splats = resizedGroundSplats(board, loadMask);
    if (!splats) return false;

    auto before = recordHistory ? captureBeforeDocumentChange() : std::nullopt;
    const auto selected = selectedSelectorId();
    document_.groundSplats = std::move(*splats);
    const Puzzle::LayerRows oldLayers = std::exchange(document_.layers, {});
    while (document_.layers.size() < oldLayers.size()) {
        document_.layers.push_back(editorParts::emptyLayer(board.size.x, board.size.y,
            document_.layers.empty() ? TileType::Ground : TileType::Air));
    }
    authored::forEachCell(document_.layers, [&](GridPosition3 cell, char& symbol) {
        const GridPosition3 from = cell + board.origin;
        if (!inRectangle(from, {}, oldSize.x, oldSize.y)) return;
        symbol = oldLayers[static_cast<std::size_t>(from.z)][static_cast<std::size_t>(from.y)]
            [static_cast<std::size_t>(from.x)];
    });
    authored::moveCells(document_, [&](GridPosition3 cell) {
        return board.contains(cell) ? std::optional(cell - board.origin) : std::nullopt;
    });
    authored::shiftScenery(document_, GridPosition {} - board.origin);
    reselectSelector(selected);
    document_.requestedWidth = board.size.x;
    document_.requestedHeight = board.size.y;
    document_.status = "Resized board.";
    if (recordHistory) recordDocumentChange(std::move(before));
    return true;
}

// The splat maps with their blend masks fitted to the new board. Nothing, with
// the reason in the status, when one cannot be.
std::optional<std::vector<Puzzle::GroundSplat>> PuzzleEditor::resizedGroundSplats(
    const BoardResize& board, const GroundMaskLoader& loadMask)
{
    const bool shifts = board.origin != GridPosition {};
    auto maps = document_.groundSplats;
    if (maps.empty() && shifts && loadMask) maps.push_back(defaultGroundSplat());
    for (auto& map : maps) {
        // A map that is still the shared texture covers the board from its
        // first cell. It only needs a copy of its own when that cell moves.
        const bool painted = static_cast<bool>(map.paintedMask);
        if (!painted && (!shifts || !loadMask)) continue;
        if (!GroundBlendMask::supportsBoardDimensions(board.size.x, board.size.y)) {
            document_.status = "The resized board exceeds the blend mask size limit.";
            return std::nullopt;
        }
        std::optional<SplatCanvas> canvas;
        if (painted) canvas = SplatCanvas::fromImage(map.paintedMask.image());
        else if (const auto image = loadMask(map.mask)) canvas = SplatCanvas::fromImage(*image);
        if (!canvas) {
            document_.status = "Could not load blend mask " + map.mask + ".";
            return std::nullopt;
        }
        // New cells are blank in a painted map. A shared texture is drawn
        // with its edge there, and goes on looking like that.
        const auto fill = painted ? std::optional<uint8_t>(0) : std::nullopt;
        if (canvas->resizeToBoard(board.size.x, board.size.y, fill, board.origin)) {
            map.paintedMask = GroundBlendMask::fromImage(canvas->toImage());
        }
    }
    return maps;
}

std::optional<uint32_t> PuzzleEditor::selectedSelectorId() const
{
    const auto* selector = selectedSelector();
    return selector ? std::optional(selector->id) : std::nullopt;
}

void PuzzleEditor::reselectSelector(std::optional<uint32_t> id)
{
    document_.selectedSelector.reset();
    if (!id) return;
    if (const auto* selector = findIn(document_.selectors, *id, &Puzzle::PuzzleSelector::id)) {
        document_.selectedSelector = static_cast<std::size_t>(selector - document_.selectors.data());
    }
}

void PuzzleEditor::insertLayerAt(int layer, std::string_view status)
{
    if (document_.layers.empty()) return;
    edit(status, [&] {
        layer = std::clamp(layer, 0, static_cast<int>(documentDepth()));
        document_.layers.insert(document_.layers.begin() + layer, editorParts::emptyLayer(
            static_cast<int>(documentWidth()), static_cast<int>(documentHeight())));
        const auto raised = [&](int z) { return z >= layer ? z + 1 : z; };
        authored::moveCells(document_, [&](GridPosition3 cell) {
            return std::optional(GridPosition3 { cell.x, cell.y, raised(cell.z) });
        });
        for (auto& elevator : document_.elevators) {
            for (int& stop : elevator.levels) stop = raised(stop);
        }
        for (auto& decoration : document_.decorations) {
            if (decoration.position.z >= static_cast<float>(layer)) decoration.position.z += 1.0f;
        }
        if (auto& water = document_.waterLayer; water && std::cmp_greater_equal(*water, layer)) ++*water;
        if (auto& zoom = document_.zoom) {
            // A layer below the framed box moves it up; one inside it grows it.
            if (zoom->cell.z >= layer) ++zoom->cell.z;
            else if (zoom->cell.z + static_cast<int>(zoom->depth) > layer) ++zoom->depth;
        }
        document_.activeLayer = layer;
    });
}

void PuzzleEditor::deleteActiveLayer()
{
    if (document_.layers.size() <= 1) {
        document_.status = "A board must contain at least one layer.";
        return;
    }
    edit("Deleted layer.", [&] {
        const int layer = document_.activeLayer;
        const auto selected = selectedSelectorId();
        document_.layers.erase(document_.layers.begin() + layer);
        const int top = static_cast<int>(documentDepth()) - 1;
        authored::moveCells(document_, [&](GridPosition3 cell) {
            return cell.z == layer ? std::nullopt
                : std::optional(GridPosition3 { cell.x, cell.y, cell.z > layer ? cell.z - 1 : cell.z });
        });
        if (top == 0) {
            // No second stop is possible. Keep a unit standing over the lift.
            for (const auto& elevator : document_.elevators) {
                if (!tileTypeIsElevator(authoredTileAt(elevator.cell))) continue;
                setTile(elevator.cell, TileType::Air);
                setTileRotation(elevator.cell, 0);
            }
            document_.elevators.clear();
            std::erase_if(document_.plates, [](const auto& plate) { return tileTypeIsElevator(plate.tile); });
        }
        for (auto& elevator : document_.elevators) {
            for (int& stop : elevator.levels) {
                if (stop > layer) {
                    --stop;
                } else if (stop == layer) {
                    // Retain the nearest surviving landing in the same direction
                    // when possible, otherwise put it on the other side.
                    stop = layer > elevator.cell.z ? std::min(layer, top) : std::max(layer - 1, 0);
                    if (stop == elevator.cell.z) stop = stop == 0 ? 1 : stop - 1;
                }
            }
        }
        std::erase_if(document_.decorations, [&](const auto& decoration) {
            return decoration.position.z >= static_cast<float>(layer) &&
                decoration.position.z < static_cast<float>(layer + 1);
        });
        for (auto& decoration : document_.decorations) {
            if (decoration.position.z >= static_cast<float>(layer)) decoration.position.z -= 1.0f;
        }
        if (auto& water = document_.waterLayer; water && std::cmp_greater_equal(*water, layer)) {
            if (std::cmp_equal(*water, layer)) water.reset();
            else --*water;
        }
        if (auto& zoom = document_.zoom) {
            if (zoom->cell.z > layer) --zoom->cell.z;
            else if (zoom->cell.z + static_cast<int>(zoom->depth) > layer && zoom->depth > 1) --zoom->depth;
        }
        document_.selectedDecoration.reset();
        reselectSelector(selected);
        document_.activeLayer = std::min(layer, top);
    });
}

} // namespace sokoban
