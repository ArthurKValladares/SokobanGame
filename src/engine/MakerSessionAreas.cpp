#include "engine/MakerSession.hpp"

#include "engine/EditorParts.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <utility>

// Editing whole areas: selecting, filling, copying and pasting them.
namespace sokoban {

// Runs an edit of an area with the messages for having changed nothing and for
// having succeeded.
bool MakerSession::editArea(const Text& unchanged, const Text& done, const auto& edit)
{
    endStroke();
    editor_.clearStatus();
    const auto oldDepth = editor_.documentDepth();
    if (!edit()) return refuse(editor_.status().empty() ? unchanged.view() : editor_.status());
    if (!acceptLayerGrowth(editor_, currentScreenSlot(), oldDepth)) return false;
    commitRegionEdit();
    status_ = done;
    return true;
}

// Each cell gets the next variation of the brush.
bool MakerSession::paintRandomCells(std::span<const GridPosition3> cells)
{
    if (!editor_.beginStroke()) return false;
    for (const auto cell : cells) {
        if (editor_.paintCell(cell)) advanceRandomTileVariation();
    }
    return editor_.endStroke();
}

std::optional<MakerSession::Region> MakerSession::selection() const
{
    return selection_ && std::cmp_equal(selection_->min.z, editor_.activeLayer()) &&
            editor_.onBoard(selection_->min) && editor_.onBoard(selection_->max)
        ? selection_ : std::nullopt;
}

bool MakerSession::selectArea(GridPosition3 anchor, GridPosition3 corner)
{
    const auto layer = static_cast<int>(editor_.activeLayer());
    anchor.z = corner.z = layer;
    if (!editor_.onBoard(anchor)) {
        return refuse(overworld() ? MakerText::StartTheSelectionOnTheActive
                                  : MakerText::StartTheSelectionOnTheBoard);
    }
    endStroke();
    corner.x = std::clamp(corner.x, 0, static_cast<int>(editor_.documentWidth()) - 1);
    corner.y = std::clamp(corner.y, 0, static_cast<int>(editor_.documentHeight()) - 1);
    selection_ = Region {
        { std::min(anchor.x, corner.x), std::min(anchor.y, corner.y), layer },
        { std::max(anchor.x, corner.x), std::max(anchor.y, corner.y), layer },
    };
    status_ = trf(MakerText::SelectedTiles,
        { { "width", selection_->max.x - selection_->min.x + 1 },
          { "height", selection_->max.y - selection_->min.y + 1 } });
    return true;
}

void MakerSession::clearSelection()
{
    selection_.reset();
}

bool MakerSession::fillSelection()
{
    const auto area = selection();
    return area && editArea(MakerText::SelectionAlreadyMatchesTheBrush, MakerText::FilledSelection, [&] {
        if (!randomTileVariation_) return editor_.fillRegion(area->min, area->max);
        std::vector<GridPosition3> cells;
        for (int y = area->min.y; y <= area->max.y; ++y) {
            for (int x = area->min.x; x <= area->max.x; ++x) cells.push_back({ x, y, area->min.z });
        }
        return paintRandomCells(cells);
    });
}

bool MakerSession::clearSelectionTiles()
{
    const auto area = selection();
    return area && editArea(MakerText::TheSelectionIsEmpty, MakerText::ClearedSelection,
        [&] { return editor_.fillRegion(area->min, area->max, true); });
}

bool MakerSession::floodFill(GridPosition3 cell)
{
    cell.z = static_cast<int>(editor_.activeLayer());
    if (!editor_.onBoard(cell)) {
        return refuse(overworld() ? MakerText::FloodFillStartsOnTheActive
                                  : MakerText::FloodFillStartsOnTheBoard);
    }
    return editArea(MakerText::ThisAreaAlreadyMatchesTheBrush, MakerText::FloodFilledArea, [&] {
        return randomTileVariation_ ? paintRandomCells(editor_.connectedCells(cell))
                                    : editor_.floodFill(cell);
    });
}

bool MakerSession::copySelection()
{
    const auto area = selection();
    if (!area) return false;
    endStroke();
    auto copied = editor_.copyRegion(area->min, area->max);
    if (!copied) return false;
    clipboard_ = std::move(copied);
    status_ = tr(MakerText::CopiedSelection);
    return true;
}

bool MakerSession::cutSelection()
{
    const auto area = selection();
    if (!area) return false;
    endStroke();
    auto copied = editor_.copyRegion(area->min, area->max);
    if (!copied) return false;
    editor_.clearStatus();
    // An empty area can be cut too.
    if (editor_.fillRegion(area->min, area->max, true)) commitRegionEdit();
    else if (!editor_.status().empty()) return refuse(editor_.status());
    clipboard_ = std::move(copied);
    status_ = tr(MakerText::CutSelection);
    return true;
}

GridPosition MakerSession::clipboardSize() const
{
    return clipboard_ ? GridPosition { static_cast<int>(clipboard_->width), static_cast<int>(clipboard_->height) }
                      : GridPosition {};
}

std::optional<MakerSession::Region> MakerSession::pastePreview(GridPosition3 origin) const
{
    if (!clipboard_) return std::nullopt;
    origin.z = static_cast<int>(editor_.activeLayer());
    const Region area { origin, origin + clipboardSize() - GridPosition { 1, 1 } };
    return editor_.containsRegion(area.min, area.max) ? std::optional(area) : std::nullopt;
}

bool MakerSession::pasteSelection(GridPosition3 origin)
{
    if (!clipboard_) return false;
    const auto area = pastePreview(origin);
    if (!area) {
        return refuse(overworld() ? MakerText::TheCopiedAreaMustFitOnTheActive
                                  : MakerText::TheCopiedAreaMustFitOnTheBoard);
    }
    if (!editArea(MakerText::TheBoardAlreadyMatchesTheCopied, MakerText::PastedSelection,
            [&] { return editor_.pasteRegion(area->min, *clipboard_); }))
        return false;
    selection_ = *area;
    return true;
}

// Edits of an area can take away flags that others depend on, and bring a hero
// to a screen while another still has one.
void MakerSession::commitRegionEdit()
{
    if (!overworld_) return updateUnsavedChanges();
    auto before = *overworld_;
    const auto original = overworldComponent(currentScreen_)->definition;
    if (!updateOverworldDefinition(currentScreen_, editor_.documentDefinition())) return;
    const Puzzle::Definition& edited = *overworldDefinition(currentScreen_);
    SelectorSet deleted;
    for (const auto& selector : original->selectors) {
        if (!contains(edited.selectors, selector.id, &Puzzle::PuzzleSelector::id))
            deleted.emplace(currentScreen_, selector.id);
    }
    const bool hasPlayer = editorParts::containsPlayer(edited);
    pruneSelectorConnections(deleted);
    if (hasPlayer) removePlayerFromOtherScreens(currentScreen_);
    recordOverworldChange(std::move(before));
}

} // namespace sokoban
