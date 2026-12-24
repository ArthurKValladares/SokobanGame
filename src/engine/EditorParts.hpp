#pragma once

#include "engine/Lookup.hpp"
#include "engine/Puzzle.hpp"
#include "engine/TileType.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Small pieces that the files of the puzzle editor and the overworld map
// editor share.
namespace sokoban::editorParts {

// The entry a selection names, or null without one.
[[nodiscard]] auto* entryAt(auto& list, std::optional<std::size_t> selected)
{
    return selected && *selected < list.size() ? &list[*selected] : nullptr;
}

// Erases the selected entry, and selects the one after it, or the last.
void eraseSelected(auto& list, std::optional<std::size_t>& selected)
{
    list.erase(list.begin() + static_cast<std::ptrdiff_t>(*selected));
    if (list.empty()) selected.reset();
    else selected = std::min(*selected, list.size() - 1);
}

// The record a list has for a cell, or null.
[[nodiscard]] auto* recordAt(auto& records, GridPosition3 cell)
{
    return findIn(records, cell, [](const auto& record) { return record.cell; });
}

// The same as its index in the list.
[[nodiscard]] std::optional<std::size_t> indexAt(const auto& records, GridPosition3 cell)
{
    const auto* record = recordAt(records, cell);
    return record ? std::optional(static_cast<std::size_t>(record - records.data())) : std::nullopt;
}

// Erases whatever a list of records has for a cell.
void eraseAt(auto& records, GridPosition3 cell)
{
    std::erase_if(records, [&](const auto& record) { return record.cell == cell; });
}

// Adds a record to a list that is kept in the order of its cells.
void insertByCell(auto& records, auto record)
{
    records.push_back(std::move(record));
    std::ranges::sort(records, {}, [](const auto& entry) { return gridOrder(entry.cell); });
}

[[nodiscard]] std::vector<std::string> emptyLayer(int width, int height, TileType fill = TileType::Air);

// A layer of ground, and one above it with nothing but a hero in the given cell.
[[nodiscard]] Puzzle::LayerRows newBoard(int width, int height, GridPosition hero);

// Whether a screen has the overworld's hero, and taking the hero off it. A hero
// standing on a plate leaves the plate. Returns whether there was one.
[[nodiscard]] bool containsPlayer(const Puzzle::Definition& definition);
bool removePlayer(Puzzle::Definition& definition);

// Gives a cell a rock of its own, or none when its splat map already has it.
void assignGroundRock(Puzzle::Definition& definition, GridPosition3 cell, std::optional<GroundRock> rock);

// Moves a splat map that is still as `before` describes it to the mask of
// `after`. Without a `before`, gives a definition that has no maps `after`.
// Returns whether anything changed.
bool remapGroundSplat(std::vector<Puzzle::GroundSplat>& splats,
    const std::optional<Puzzle::GroundSplat>& before, const Puzzle::GroundSplat& after);

// Writes a board file into the private copy of a project that is being
// changed, along with the folders it needs.
void writeBoard(const std::filesystem::path& path, std::string_view contents);
void writeBoard(const std::filesystem::path& path, const Puzzle::Definition& definition);

} // namespace sokoban::editorParts
