#pragma once

#include "engine/Puzzle.hpp"

#include <cstddef>
#include <optional>

// Walks everything that a puzzle's definition places in a cell, for edits that
// treat all of it the same.
namespace sokoban::authored {

// Calls visit(cell, symbol) for each cell of the layers, by layer, row and
// column. The symbol can be replaced where the layers can.
void forEachCell(auto& layers, const auto& visit)
{
    for (std::size_t z = 0; z < layers.size(); ++z) {
        for (std::size_t y = 0; y < layers[z].size(); ++y) {
            for (std::size_t x = 0; x < layers[z][y].size(); ++x) {
                visit(GridPosition3 { static_cast<int>(x), static_cast<int>(y), static_cast<int>(z) },
                    layers[z][y][x]);
            }
        }
    }
}

// Calls visit with each list of records that stand in a cell, as the member of
// Definition that holds it.
void forEachRecordList(const auto& visit)
{
    visit(&Puzzle::Definition::selectors);
    visit(&Puzzle::Definition::lecterns);
    visit(&Puzzle::Definition::gates);
    visit(&Puzzle::Definition::rotators);
    visit(&Puzzle::Definition::pistons);
    visit(&Puzzle::Definition::lockPlates);
    visit(&Puzzle::Definition::plates);
    visit(&Puzzle::Definition::fences);
    visit(&Puzzle::Definition::elevators);
    visit(&Puzzle::Definition::minecarts);
    visit(&Puzzle::Definition::objectLinks);
    visit(&Puzzle::Definition::portals);
    visit(&Puzzle::Definition::linkColors);
    visit(&Puzzle::Definition::groundPaint);
    visit(&Puzzle::Definition::tileRotations);
}

// Follows cells that move: `movedTo` gives the place of a cell afterwards, or
// nothing when it is gone, which takes its records with it. An elevator's stops
// are layers rather than cells, and are up to the caller.
void moveCells(Puzzle::Definition& definition, const auto& movedTo)
{
    const auto follow = [&](auto& list, const auto& cellOf) {
        std::erase_if(list, [&](const auto& entry) { return !movedTo(cellOf(entry)); });
        for (auto& entry : list) cellOf(entry) = *movedTo(cellOf(entry));
    };
    forEachRecordList([&](auto list) {
        follow(definition.*list, [](auto& record) -> auto& { return record.cell; });
        for (auto& record : definition.*list) {
            if constexpr (requires { record.pressurePlates; }) {
                follow(record.pressurePlates, [](auto& cell) -> auto& { return cell; });
            }
        }
    });
}

// Moves what follows the board's first cell without standing in a cell itself:
// decorations, the area of an enemy gate, and the part of the board that the
// camera frames.
inline void shiftScenery(Puzzle::Definition& definition, GridPosition offset)
{
    for (Puzzle::Decoration& decoration : definition.decorations) {
        decoration.position.x += static_cast<float>(offset.x);
        decoration.position.y += static_cast<float>(offset.y);
    }
    for (Puzzle::Gate& gate : definition.gates) {
        if (!gate.enemyArea) continue;
        gate.enemyArea->from = gate.enemyArea->from + offset;
        gate.enemyArea->to = gate.enemyArea->to + offset;
    }
    if (definition.zoom) definition.zoom->cell = definition.zoom->cell + offset;
}

} // namespace sokoban::authored
