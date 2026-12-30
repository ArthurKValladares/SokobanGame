#include "engine/PuzzleEditor.hpp"

#include "engine/EditorParts.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Lookup.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <utility>
#include <vector>

// Moving what stands in a cell to another, and the cell that a click means.
namespace sokoban {

bool PuzzleEditor::beginMove(GridPosition3 source)
{
    pendingMove_.reset();
    if (tileTypeIsFence(selectedTile())) {
        // Match the highlighted edge even when its owner is on the far side.
        const auto fence = fenceToErase(source);
        if (!fence) return refuse("Select a fence on this edge to move.");
        pendingMove_ = MoveObject { .source = fence->cell, .tile = fence->tile };
        document_.status = "Fence selected. Hold Move Tile and click its destination.";
        return true;
    }
    if (const auto* selector = editorParts::recordAt(document_.selectors, source)) {
        document_.selectedSelector = static_cast<std::size_t>(selector - document_.selectors.data());
        pendingMove_ = MoveObject { .kind = MoveObject::Kind::PuzzleSelector,
            .source = source, .selectorId = selector->id };
    } else {
        const TileType tile = pickableTileAt(source);
        if (tile == TileType::Air) return refuse("Select an occupied object to move.");
        pendingMove_ = MoveObject { .source = source, .tile = tile };
    }
    document_.status = "Object selected. Hold Move Tile and click its destination.";
    return true;
}

void PuzzleEditor::cancelMove()
{
    if (pendingMove_) document_.status = "Cancelled object move.";
    pendingMove_.reset();
}

bool PuzzleEditor::moveObject(GridPosition3 destination)
{
    const auto move = std::exchange(pendingMove_, std::nullopt);
    if (!move) return refuse("Select an occupied object to move first.");
    if (move->source == destination) return refuse("Move destination must differ from the source.");
    return move->kind == MoveObject::Kind::PuzzleSelector
        ? moveSelector(*move, destination) : moveTile(*move, destination);
}

bool PuzzleEditor::moveSelector(const MoveObject& move, GridPosition3 destination)
{
    auto* selector = findIn(document_.selectors, move.selectorId, &Puzzle::PuzzleSelector::id);
    if (!selector) return refuse("The selected object no longer exists.");
    if (!onBoard(destination)) return refuse("The object must stay on the board.");
    if (authoredTileAt(destination) != TileType::Air ||
        editorParts::recordAt(document_.selectors, destination)) return refuse("Move destination must be empty.");
    return edit("Moved object.", [&] {
        selector->cell = destination;
        document_.selectedSelector = static_cast<std::size_t>(selector - document_.selectors.data());
    });
}

bool PuzzleEditor::moveTile(const MoveObject& move, GridPosition3 destination)
{
    const TileType tile = move.tile;
    const GridPosition3 source = move.source;
    const bool fence = tileTypeIsFence(tile);
    const bool stream = tileTypeIsWaterStream(tile);
    if (tile == TileType::Air) return refuse("The selected object no longer exists.");
    if (!canPlaceWaterTile(destination, tile)) return refuse(tilePlacementError(destination, tile));
    // Units and mirrors may move onto plates; minecart gates onto rails.
    const TileType there = authoredTileAt(destination);
    const bool fits = there == TileType::Air || tileTypeCanCoverSurface(tile, there) ||
        (there == TileType::GrateFloor && tileTypeFitsUnderGrate(tile)) ||
        (stream && tileTypeIsWater(there));
    if (!fence && (!fits || editorParts::recordAt(document_.selectors, destination))) {
        return refuse(tile == TileType::MinecartGate ? "Move destination must be empty or an unoccupied rail."
            : tileTypeCanStandOnPlate(tile) ? "Move destination must be empty or an unoccupied plate."
                                            : "Move destination must be empty.");
    }

    // The erase and the placement are one command: record neither
    // separately, and leave the history untouched if the placement fails.
    DocumentVersion before = captureDocumentSnapshot();
    historySuppressed_ = true;
    const bool removed = fence ? std::erase(document_.fences, Puzzle::Fence { source, tile }) != 0
                               : setCell(source, stream ? TileType::Water : TileType::Air);
    const bool placed = removed &&
        (setCell(destination, tile) || (stream && authoredTileAt(destination) == tile));
    historySuppressed_ = false;
    if (!placed) {
        applyDocumentSnapshot(before);
        return refuse("Tile cannot be moved to that destination.");
    }
    if (!fence) restoreMovedRecords(before, source, destination, tile);
    document_.status = fence ? "Moved fence." : "Moved object.";
    recordDocumentChange(std::move(before));
    return true;
}

// Placing a tile gave it new records. This gives it back those it had at its
// source in the document `before` the move.
void PuzzleEditor::restoreMovedRecords(
    const DocumentVersion& before, GridPosition3 source, GridPosition3 destination, TileType tile)
{
    // Placing beyond the left or top edge moved everything else on the board.
    const GridPosition shift { std::max(-destination.x, 0), std::max(-destination.y, 0) };
    destination = destination + shift;
    const auto restore = [&](auto list, bool (*has)(TileType)) {
        if (!has(tile)) return;
        const auto* old = editorParts::recordAt(before.*list, source);
        auto* record = editorParts::recordAt(document_.*list, destination);
        if (!old || !record) return;
        *record = *old;
        record->cell = destination;
        if constexpr (requires { record->pressurePlates; }) {
            for (auto& plate : record->pressurePlates) plate = plate + shift;
        }
        // An elevator starts where its tile is, so a move to another layer moves
        // that stop with it.
        if constexpr (requires { record->levels; }) {
            if (!contains(record->levels, destination.z)) {
                std::ranges::replace(record->levels, source.z, destination.z);
            }
        }
    };
    restore(&Puzzle::Definition::lecterns, tileTypeIsLectern);
    restore(&Puzzle::Definition::gates, tileTypeIsGate);
    restore(&Puzzle::Definition::rotators, tileTypeIsRotator);
    restore(&Puzzle::Definition::pistons, tileTypeIsPiston);
    restore(&Puzzle::Definition::lockPlates, tileTypeIsLockPlate);
    restore(&Puzzle::Definition::elevators, tileTypeIsElevator);
    restore(&Puzzle::Definition::portals, tileTypeIsPortal);
    restore(&Puzzle::Definition::linkColors, tileTypeIsSignalSource);
    restore(&Puzzle::Definition::minecarts, tileTypeIsMinecart);
    if (tileTypeIsMinecart(tile)) {
        if (auto* cart = editorParts::recordAt(document_.minecarts, destination)) {
            cart->initialDirection = railDirection(
                documentPlateAt(destination).value_or(TileType::Air), cart->initialDirection);
        }
    }

    const auto* rotation = editorParts::recordAt(before.tileRotations, source);
    setTileRotation(destination, rotation ? rotation->quarterTurns : 0U);
    if (tileTypeHasSplatTop(tile)) {
        // Placing it gave the cell the brush's rock; a moved tile keeps its own.
        editorParts::eraseAt(document_.groundPaint, destination);
        if (const auto* paint = editorParts::recordAt(before.groundPaint, source)) {
            document_.groundPaint.push_back({ .cell = destination, .splat = paint->splat, .rock = paint->rock });
        }
    }
    if (tileTypeCanSyncMoves(tile)) {
        if (const auto* link = editorParts::recordAt(before.objectLinks, source)) {
            Puzzle::ObjectLink moved = *link;
            moved.cell = destination;
            editorParts::insertByCell(document_.objectLinks, moved);
        }
    }
    // A source goes on driving the same devices.
    if (tileTypeIsSignalSource(tile) && explicitLinkEditing_) {
        std::vector<GridPosition3> driven;
        linkColors::forEachDevice(before, [&](const auto& device) {
            if (contains(device.pressurePlates, source)) driven.push_back(device.cell + shift);
        });
        linkColors::forEachDevice(document_, [&](auto& device) {
            if (!contains(driven, device.cell)) return;
            device.pressurePlates.push_back(destination);
            std::ranges::sort(device.pressurePlates, {}, gridOrder);
        });
    }
}

GridPosition3 PuzzleEditor::resolveMoveTarget(GridPosition3 pickedCell) const
{
    if (pendingMove_) return resolveEditTarget(pickedCell, false, false);
    if (!document_.layerLocked && editorParts::recordAt(document_.selectors, pickedCell)) return pickedCell;
    return resolveEditTarget(pickedCell, true, false);
}

GridPosition3 PuzzleEditor::resolveSelectorTarget(GridPosition3 pickedCell) const
{
    const auto at = [&](int layer) { return GridPosition3 { pickedCell.x, pickedCell.y, layer }; };
    if (document_.layerLocked) return at(document_.activeLayer);
    const auto* selector = findIn(document_.selectors, xy(pickedCell),
        [](const Puzzle::PuzzleSelector& candidate) { return xy(candidate.cell); });
    if (selector) return selector->cell;
    const auto top = topCell(pickedCell);
    return at(top ? top->z + 1 : 0);
}

GridPosition3 PuzzleEditor::resolveEditTarget(GridPosition3 pickedCell, bool deleting, bool replaceLayer) const
{
    const auto at = [&](int layer) { return GridPosition3 { pickedCell.x, pickedCell.y, layer }; };
    if (document_.layerLocked) return at(document_.activeLayer);
    const std::optional<GridPosition3> top = topCell(pickedCell);
    if (deleting) {
        // The topmost thing in the column, which can be a fence.
        std::optional<int> layer = top ? std::optional(top->z) : std::nullopt;
        for (const auto& fence : fences()) {
            const GridPosition3 cell = at(fence.cell.z);
            const bool hit = fence.cell == cell || (tileTypeIsFence(selectedTile()) &&
                fence.edgeKey() == Puzzle::Fence { cell, selectedTile() }.edgeKey());
            if (hit && (!layer || cell.z > *layer)) layer = cell.z;
        }
        return at(layer.value_or(pickedCell.z));
    }

    const bool movingTile = pendingMove_ && pendingMove_->kind == MoveObject::Kind::Tile;
    const TileType placed = movingTile ? pendingMove_->tile
        : !pendingMove_ && document_.tool == Tool::Tiles ? document_.selectedTile : TileType::Air;
    if (tileTypeIsFence(placed)) {
        // Fences share the walker's layer, even over a plate or starting unit.
        const GridPosition3 cell = replaceLayer ? pickedCell : top.value_or(pickedCell);
        return at(cell.z + (tileTypeSupportsEntity(authoredTileAt(cell)) ? 1 : 0));
    }
    if (placed == TileType::LilyPad || tileTypeIsWaterStream(placed)) {
        return resolveWaterTarget(pickedCell, placed);
    }
    if (replaceLayer) return pickedCell;
    if (!overBoard(at(0))) return at(0);
    if (top) {
        // An elevator and what can ride it share a cell.
        const TileType tile = authoredTileAt(*top);
        const bool sharesCell =
            (tileTypeIsElevator(placed) && (tileTypeIsElevator(tile) || tileTypeCanCoverSurface(tile, placed))) ||
            (tileTypeIsElevator(tile) && tileTypeCanCoverSurface(placed, tile));
        if (sharesCell) return *top;
    }
    int layer = top ? top->z + 1 : 0;
    if (document_.tool == Tool::TileDecorations &&
        TileDecorations::isUnderwater(document_.tileDecorationBrush.style)) {
        // Pieces for the bottom of water sink through it to the bed.
        while (documentHasWater(at(layer - 1))) --layer;
    }
    return at(layer);
}

// A water brush follows the surface that was actually picked, never
// the normal "add another block" height. A pad is the only occupied
// pick through which the water directly below remains editable.
GridPosition3 PuzzleEditor::resolveWaterTarget(GridPosition3 pickedCell, TileType tile) const
{
    const auto at = [&](int layer) { return GridPosition3 { pickedCell.x, pickedCell.y, layer }; };
    const TileType picked = authoredTileAt(pickedCell);
    std::optional<int> surface;
    if (documentHasWater(pickedCell)) {
        surface = pickedCell.z;
    } else if ((picked == TileType::Air || picked == TileType::LilyPad) &&
        documentHasWater(at(pickedCell.z - 1))) {
        surface = pickedCell.z - 1;
    } else if (picked == TileType::Air && document_.waterLayer) {
        // Empty implicit-water columns sometimes arrive as a plane pick.
        // Do not project the brush through a wall or another unit.
        const int water = static_cast<int>(*document_.waterLayer);
        const auto top = topCell(pickedCell);
        if ((!top || top->z <= water) && documentHasWater(at(water))) surface = water;
    }
    return surface ? at(*surface + (tile == TileType::LilyPad ? 1 : 0)) : pickedCell;
}

} // namespace sokoban
