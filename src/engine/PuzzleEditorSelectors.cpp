#include "engine/PuzzleEditor.hpp"

#include "engine/EditorParts.hpp"
#include "engine/Lookup.hpp"

#include <algorithm>
#include <limits>
#include <string>
#include <utility>

// The overworld's puzzle selectors, and the text on lecterns.
namespace sokoban {

const Puzzle::PuzzleSelector* PuzzleEditor::selectedSelector() const
{
    return editorParts::entryAt(document_.selectors, document_.selectedSelector);
}

bool PuzzleEditor::selectSelector(std::size_t index)
{
    if (index >= document_.selectors.size()) return false;
    document_.selectedSelector = index;
    document_.tool = Tool::Selectors;
    return true;
}

bool PuzzleEditor::placeSelector(GridPosition3 cell)
{
    if (!editingOverworld()) return refuse("Puzzle selectors can only be placed in the overworld.");
    auto& selectors = document_.selectors;
    if (const auto* existing = editorParts::recordAt(selectors, cell)) {
        document_.status = "Selected Selector " + std::to_string(existing->id) + ".";
        return selectSelector(static_cast<std::size_t>(existing - selectors.data()));
    }
    if (!onBoard(cell)) return refuse("Selectors must be placed on the board.");

    uint32_t highestId = 0;
    for (const Puzzle::PuzzleSelector& selector : selectors) highestId = std::max(highestId, selector.id);
    if (highestId == std::numeric_limits<uint32_t>::max()) {
        return refuse("This screen has run out of puzzle selector IDs.");
    }
    return edit("Placed Selector " + std::to_string(highestId + 1) + ".", [&] {
        selectors.push_back({ .id = highestId + 1, .cell = cell });
        std::ranges::sort(selectors, {}, &Puzzle::PuzzleSelector::id);
        (void)selectSelector(selectors.size() - 1);
    });
}

bool PuzzleEditor::updateSelectedSelectorTarget(std::optional<PuzzleId> target)
{
    auto* selector = editorParts::entryAt(document_.selectors, document_.selectedSelector);
    if (!selector) return false;
    if (target && target->value < 0) return refuse("Selector targets must not be negative.");
    if (selector->target == target && !selector->draftName && !selector->draftId) return true;
    const std::string name = "Selector " + std::to_string(selector->id);
    return edit(target ? "Assigned " + name + " to puzzle " + std::to_string(target->value) + "."
                       : "Unassigned " + name + ".",
        [&] {
            selector->target = target;
            selector->draftName.reset();
            selector->draftId.reset();
        });
}

bool PuzzleEditor::deleteSelectedSelector()
{
    const Puzzle::PuzzleSelector* selector = selectedSelector();
    return selector && edit("Deleted Selector " + std::to_string(selector->id) + ".", [&] {
        editorParts::eraseSelected(document_.selectors, document_.selectedSelector);
    });
}

std::string PuzzleEditor::selectorTargetLabel(
    const Puzzle::PuzzleSelector& selector, const std::vector<PuzzleFile>& puzzles)
{
    std::string label;
    appendSelectorTargetLabel(label, selector, puzzles);
    return label;
}

void PuzzleEditor::appendSelectorTargetLabel(std::string& label,
    const Puzzle::PuzzleSelector& selector, const std::vector<PuzzleFile>& puzzles)
{
    if (selector.draftName) {
        label += *selector.draftName;
    } else if (selector.draftId) {
        label += "Saved Maker puzzle";
    } else if (!selector.target) {
        label += "Unassigned";
    } else {
        const PuzzleFile* puzzle = findIn(puzzles, *selector.target, &PuzzleFile::id);
        if (puzzle && !puzzle->name.empty()) {
            label += puzzle->name;
            return;
        }
        label += puzzle ? "Puzzle " : "Missing Puzzle ";
        label += std::to_string(selector.target->value);
    }
}

bool PuzzleEditor::setLecternText(std::size_t index, std::string text)
{
    if (index >= document_.lecterns.size() || document_.lecterns[index].text == text) return false;
    return edit("Updated lectern text.", [&] { document_.lecterns[index].text = std::move(text); });
}

} // namespace sokoban
