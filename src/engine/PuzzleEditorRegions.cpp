#include "engine/PuzzleEditor.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/EditorParts.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Lookup.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <map>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <utility>

// Areas of one layer: copying, pasting, filling and clearing them.
namespace sokoban {
namespace {

// Includes both corners, which are on one layer.
struct EditRectangle {
    GridPosition3 min;
    GridPosition3 max;

    [[nodiscard]] bool contains(GridPosition3 cell) const
    {
        return cell.z == min.z && cell.x >= min.x && cell.x <= max.x &&
            cell.y >= min.y && cell.y <= max.y;
    }

    [[nodiscard]] bool containsDecoration(const Puzzle::Decoration& decoration) const
    {
        // Decorations rest on the top face of the selected layer.
        const auto& position = decoration.position;
        return position.x >= static_cast<float>(min.x) && position.x < static_cast<float>(max.x + 1) &&
            position.y >= static_cast<float>(min.y) && position.y < static_cast<float>(max.y + 1) &&
            position.z > static_cast<float>(min.z) && position.z <= static_cast<float>(min.z + 1);
    }

    [[nodiscard]] std::vector<GridPosition3> cells() const
    {
        std::vector<GridPosition3> cells;
        cells.reserve(static_cast<std::size_t>(max.x - min.x + 1) * static_cast<std::size_t>(max.y - min.y + 1));
        for (int y = min.y; y <= max.y; ++y) {
            for (int x = min.x; x <= max.x; ++x) cells.push_back({ x, y, min.z });
        }
        return cells;
    }
};

// `screen` is the overworld screen the definition is, or 0.
void clearRegion(Puzzle::Definition& definition, const EditRectangle& region, uint32_t screen)
{
    std::set<uint32_t> deletedSelectors;
    for (const auto& selector : definition.selectors) {
        if (region.contains(selector.cell)) deletedSelectors.insert(selector.id);
    }
    const auto inRegion = [&](GridPosition3 cell) { return region.contains(cell); };
    authored::forEachRecordList([&](auto list) {
        std::erase_if(definition.*list, [&](const auto& record) { return inRegion(record.cell); });
    });
    std::erase_if(definition.decorations,
        [&](const auto& decoration) { return region.containsDecoration(decoration); });
    linkColors::forEachDevice(definition,
        [&](auto& device) { std::erase_if(device.pressurePlates, inRegion); });
    for (auto& selector : definition.selectors) {
        std::erase_if(selector.prerequisites, [&](Puzzle::SelectorRef source) {
            return source.screen == screen && deletedSelectors.contains(source.id);
        });
    }
    for (const auto cell : region.cells()) {
        definition.layers[cell.z][cell.y][cell.x] = tileTypeToChar(TileType::Air);
    }
}

// Moves a copied area to the place it is pasted. Returns why it cannot be.
std::string_view movePasted(Puzzle::Definition& pasted, GridPosition3 offset, uint32_t depth)
{
    authored::moveCells(pasted, [&](GridPosition3 cell) { return std::optional(cell + offset); });
    for (auto& decoration : pasted.decorations) decoration.position = decoration.position + toVec3(offset);
    for (auto& elevator : pasted.elevators) {
        for (int& stop : elevator.levels) {
            stop += offset.z;
            if (stop < 0 || std::cmp_greater_equal(stop, depth)) {
                return "The pasted elevator needs all its stop layers.";
            }
        }
    }
    return {};
}

// Gives pasted selectors ids that their new screen does not have yet.
std::string_view renumberSelectors(Puzzle::Definition& pasted,
    const std::vector<Puzzle::PuzzleSelector>& existing, uint32_t screen)
{
    if (pasted.selectors.empty()) return {};
    if (screen == 0) return "Puzzle Selectors can only be pasted into the overworld.";
    uint32_t last = 0;
    for (const auto& selector : existing) last = std::max(last, selector.id);
    if (pasted.selectors.size() > std::numeric_limits<uint32_t>::max() - last) {
        return "This screen has run out of puzzle selector IDs.";
    }
    std::map<uint32_t, uint32_t> ids;
    for (auto& selector : pasted.selectors) {
        ids.emplace(selector.id, ++last);
        selector.id = last;
    }
    for (auto& selector : pasted.selectors) {
        for (auto& source : selector.prerequisites) source = { .screen = screen, .id = ids.at(source.id) };
    }
    return {};
}

// Gives pasted links colors that nothing on the board has, so that they connect
// the copies to each other only.
void separateLinks(Puzzle::Definition& pasted, const Puzzle::Definition& board)
{
    using linkColors::Key;
    auto taken = linkColors::used(board);
    const auto newColor = [&](auto& colors, const auto& group) {
        const auto [found, inserted] = colors.try_emplace(group);
        if (inserted) {
            found->second = linkColors::unused(taken);
            taken.insert(linkColors::key(found->second));
        }
        return found->second;
    };
    std::map<Key, Vec3> deviceColors, objectColors;
    std::map<std::pair<uint32_t, Key>, Vec3> portalColors;
    const auto recolorDevice = [&](auto& record) {
        record.color = newColor(deviceColors, linkColors::key(record.color));
    };
    linkColors::forEachDevice(pasted, recolorDevice);
    std::ranges::for_each(pasted.linkColors, recolorDevice);
    for (auto& object : pasted.objectLinks) {
        object.color = newColor(objectColors, linkColors::key(object.color));
        object.scope = 0;
    }
    for (auto& portal : pasted.portals) {
        // A copied local pair gets a fresh color. An explicit pair's source
        // identity must never reconnect a pasted portal to a different screen.
        portal.color = newColor(portalColors, std::pair { portal.overworldPair,
            portal.overworldPair == 0 ? linkColors::key(portal.color) : Key {} });
        portal.scope = 0;
        portal.overworldPair = 0;
    }

    auto& names = pasted.linkGroupNames;
    for (std::size_t index = 0; index < names.size(); ++index) {
        auto& group = names[index];
        const auto& colors = group.kind == Puzzle::LinkGroupKind::Object ? objectColors : deviceColors;
        const auto color = colors.find(linkColors::key(group.color));
        if (color == colors.end()) {
            group.name.clear();
            continue;
        }
        group.color = color->second;
        const std::string original = group.name;
        const auto earlier = std::span(names).first(index);
        for (std::size_t copy = 1; linkColors::nameTaken(board.linkGroupNames, group.kind, group.name) ||
             linkColors::nameTaken(earlier, group.kind, group.name); ++copy) {
            group.name = original + (copy == 1 ? " Copy" : " Copy " + std::to_string(copy));
        }
    }
    std::erase_if(names, [](const auto& group) { return !Puzzle::isValidLinkGroupName(group.name); });
}

// Puts the pasted tiles on the board, as the tiles that the kind of board uses.
std::string_view placePastedTiles(Puzzle::Definition& board,
    const Puzzle::Definition& pasted, GridPosition3 origin, bool overworld)
{
    if (overworld && contains(pasted.plates, TileType::End, &Puzzle::Plate::tile)) {
        return "End tiles are only available in puzzles.";
    }
    // Water that comes from the layer has to be placed where the layer has none.
    const bool placeWater = pasted.waterLayer && board.waterLayer != static_cast<uint32_t>(origin.z);
    auto rows = pasted.layers.front();
    std::size_t players = 0;
    for (char& symbol : rows | std::views::join) {
        const auto tile = charToTileType(symbol).value_or(TileType::Air);
        if (overworld && tileTypeIsPlayerStart(tile)) {
            symbol = tileTypeToChar(TileType::Player);
            ++players;
        } else if (!overworld && tile == TileType::Player) {
            symbol = tileTypeToChar(TileType::Rogue);
        } else if (tile == TileType::Air && placeWater) {
            symbol = tileTypeToChar(TileType::Water);
        }
    }
    if (players > 1) return "Only one Lorekeeper can be pasted into the overworld.";
    if (players != 0) (void)editorParts::removePlayer(board);
    for (std::size_t row = 0; row < rows.size(); ++row) {
        board.layers[origin.z][origin.y + row].replace(origin.x, rows[row].size(), rows[row]);
    }
    return {};
}

void placePastedRecords(Puzzle::Definition& board, Puzzle::Definition pasted)
{
    // An adjacent cell outside the pasted area may already own a border edge.
    std::erase_if(pasted.fences, [&](const Puzzle::Fence& fence) {
        return std::ranges::binary_search(board.fences, fence.edgeKey(), {}, &Puzzle::Fence::edgeKey);
    });
    // Only a splat map that this board has too can stay on the tiles.
    for (auto& paint : pasted.groundPaint) {
        const auto* splat = findIn(pasted.groundSplats, paint.splat, &Puzzle::GroundSplat::name);
        if (!splat || !contains(board.groundSplats, *splat)) paint.splat.clear();
    }
    const auto append = [](auto& list, const auto& added) {
        list.insert(list.end(), added.begin(), added.end());
    };
    authored::forEachRecordList([&](auto list) { append(board.*list, pasted.*list); });
    append(board.decorations, pasted.decorations);
    append(board.linkGroupNames, pasted.linkGroupNames);
    // Stored only where it differs from the rock of the map it landed on.
    for (const auto& paint : pasted.groundPaint) {
        editorParts::assignGroundRock(board, paint.cell, paint.rock);
    }
    const auto byCell = [](const auto& record) { return gridOrder(record.cell); };
    std::ranges::sort(board.linkColors, {}, byCell);
    std::ranges::sort(board.tileRotations, {}, byCell);
    std::ranges::sort(board.fences, {}, &Puzzle::Fence::edgeKey);
}

} // namespace

std::optional<PuzzleEditor::RegionClipboard> PuzzleEditor::copyRegion(GridPosition3 min, GridPosition3 max) const
{
    if (!containsRegion(min, max)) return std::nullopt;
    const EditRectangle region { min, max };
    RegionClipboard clipboard;
    clipboard.width = static_cast<uint32_t>(max.x - min.x + 1);
    clipboard.height = static_cast<uint32_t>(max.y - min.y + 1);
    clipboard.origin = min;
    clipboard.documentIdentity = document_.identity;
    auto& contents = clipboard.contents;
    auto& rows = contents.layers.emplace_back();
    for (int y = min.y; y <= max.y; ++y) {
        rows.push_back(document_.layers[min.z][y].substr(min.x, clipboard.width));
    }
    if (document_.waterLayer == static_cast<uint32_t>(min.z)) contents.waterLayer = 0;

    const auto copyIf = [](const auto& from, auto& to, const auto& wanted) {
        std::ranges::copy_if(from, std::back_inserter(to), wanted);
    };
    authored::forEachRecordList([&](auto list) {
        copyIf(document_.*list, contents.*list,
            [&](const auto& record) { return region.contains(record.cell); });
    });
    copyIf(document_.decorations, contents.decorations,
        [&](const auto& decoration) { return region.containsDecoration(decoration); });
    linkColors::forEachDevice(contents, [&](auto& device) {
        std::erase_if(device.pressurePlates, [&](GridPosition3 cell) { return !region.contains(cell); });
    });
    const auto screen = overworldScreenId().value_or(0);
    for (auto& selector : contents.selectors) {
        std::erase_if(selector.prerequisites, [&](Puzzle::SelectorRef source) {
            return source.screen != screen ||
                !contains(contents.selectors, source.id, &Puzzle::PuzzleSelector::id);
        });
    }
    const auto colors = linkColors::used(contents);
    copyIf(document_.linkGroupNames, contents.linkGroupNames,
        [&](const auto& group) { return colors.contains(linkColors::key(group.color)); });
    copyIf(document_.groundSplats, contents.groundSplats, [&](const auto& splat) {
        return contains(contents.groundPaint, splat.name, &Puzzle::GroundPaint::splat);
    });
    // The board it lands on may have another rock, so every tile carries its own.
    for (const auto cell : region.cells()) {
        if (!tileTypeHasSplatTop(authoredTileAt(cell))) continue;
        auto* paint = editorParts::recordAt(contents.groundPaint, cell);
        if (!paint) paint = &contents.groundPaint.emplace_back(Puzzle::GroundPaint { .cell = cell });
        paint->rock = groundRockAt(cell);
    }
    return clipboard;
}

bool PuzzleEditor::pasteRegion(GridPosition3 origin, const RegionClipboard& clipboard)
{
    endStroke();
    if (clipboard.contents.layers.empty()) return refuse("There is no valid copied area to paste.");
    const EditRectangle region { origin, { origin.x + static_cast<int>(clipboard.width) - 1,
        origin.y + static_cast<int>(clipboard.height) - 1, origin.z } };
    if (!containsRegion(region.min, region.max)) return refuse("The copied area must fit inside the board.");
    if (origin == clipboard.origin && document_.identity == clipboard.documentIdentity &&
        copyRegion(region.min, region.max)->contents == clipboard.contents) {
        return refuse("The copied area is already here.");
    }

    const auto screen = overworldScreenId().value_or(0);
    Puzzle::Definition pasted = clipboard.contents;
    if (const auto error = movePasted(pasted, origin - clipboard.origin, documentDepth()); !error.empty()) {
        return refuse(error);
    }
    if (const auto error = renumberSelectors(pasted, document_.selectors, screen); !error.empty()) {
        return refuse(error);
    }
    separateLinks(pasted, document_);

    Puzzle::Definition board = document_;
    clearRegion(board, region, screen);
    if (const auto error = placePastedTiles(board, pasted, origin, editingOverworld()); !error.empty()) {
        return refuse(error);
    }
    placePastedRecords(board, std::move(pasted));
    if (board == document_) return refuse("The pasted area is unchanged.");

    auto before = captureDocumentSnapshot();
    static_cast<Puzzle::Definition&>(document_) = std::move(board);
    for (const auto cell : region.cells()) {
        const auto error = tilePlacementError(cell, authoredTileAt(cell));
        if (error.empty()) continue;
        static_cast<DocumentVersion&>(document_) = std::move(before);
        return refuse(error);
    }
    document_.selectedDecoration.reset();
    document_.selectedSelector.reset();
    document_.status = "Pasted area.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::paintRegionCells(std::span<const GridPosition3> cells)
{
    endStroke();
    if (editingOverworld() && tileTypeIsPlayerStart(selectedTile()) && cells.size() > 1) {
        return refuse("Place the Lorekeeper in a single cell.");
    }
    (void)beginStroke();
    const auto accepted = [&](GridPosition3 cell) {
        const auto error = tilePlacementError(cell, selectedTile());
        if (error.empty()) return true;
        static_cast<DocumentVersion&>(document_) = std::move(*strokeBefore_);
        discardStroke();
        return refuse(error);
    };
    for (const GridPosition3 cell : cells) {
        if (!accepted(cell)) return false;
        paintCell(cell);
    }
    // Painting one cell can remove support needed by another in the same area.
    if (!std::ranges::all_of(cells, accepted)) return false;
    const bool changed = endStroke();
    document_.status = changed ? "Filled area." : "The area already has the selected tile.";
    return changed;
}

bool PuzzleEditor::fillRegion(GridPosition3 min, GridPosition3 max, bool erase)
{
    endStroke();
    if (!containsRegion(min, max)) return refuse("Select an area inside one layer of the board.");
    const EditRectangle region { min, max };
    if (!erase) return paintRegionCells(region.cells());

    auto before = captureDocumentSnapshot();
    clearRegion(document_, region, overworldScreenId().value_or(0));
    if (static_cast<const Puzzle::Definition&>(before) == document_) return refuse("The area is already clear.");
    document_.selectedSelector.reset();
    document_.selectedDecoration.reset();
    document_.status = "Cleared area.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::floodFill(GridPosition3 cell)
{
    endStroke();
    if (!onBoard(cell)) return refuse("Choose a cell inside the board to fill.");
    return paintRegionCells(connectedCells(cell));
}

std::vector<GridPosition3> PuzzleEditor::connectedCells(GridPosition3 cell) const
{
    const auto kindAt = [&](GridPosition3 position) {
        const auto tile = authoredTileAt(position);
        return tile == TileType::Air && documentHasWater(position) ? TileType::Water : tile;
    };
    const auto kind = kindAt(cell);
    const auto indexOf = [width = std::size_t { documentWidth() }](GridPosition3 at) {
        return static_cast<std::size_t>(at.y) * width + static_cast<std::size_t>(at.x);
    };
    std::vector<bool> visited(static_cast<std::size_t>(documentWidth()) * documentHeight());
    visited[indexOf(cell)] = true;
    std::vector<GridPosition3> cells { cell };
    constexpr std::array<GridPosition, 4> neighbors { { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } } };
    for (std::size_t index = 0; index < cells.size(); ++index) {
        const GridPosition3 current = cells[index];
        for (const auto offset : neighbors) {
            const GridPosition3 adjacent = current + offset;
            if (!onBoard(adjacent) || visited[indexOf(adjacent)]) continue;
            visited[indexOf(adjacent)] = true;
            if (kindAt(adjacent) == kind) cells.push_back(adjacent);
        }
    }
    return cells;
}

} // namespace sokoban
