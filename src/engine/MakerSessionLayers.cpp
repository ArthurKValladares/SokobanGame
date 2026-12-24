#include "engine/MakerSession.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/MakerSessionParts.hpp"
#include "engine/TileTypes.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

// The size of the board: its layers and its edges. The screens of an overworld
// share their size, and have their layers added and removed together.
namespace sokoban {

void MakerSession::stepLayer(int delta)
{
    endStroke();
    status_.clear();
    const uint32_t previous = editor_.activeLayer();
    editor_.setActiveLayer(static_cast<int>(previous) + delta);
    if (editor_.activeLayer() != previous) clearSelection();
}

bool MakerSession::selectLayer(uint32_t layer)
{
    if (layer >= editor_.documentDepth()) return false;
    const uint32_t previous = editor_.activeLayer();
    stepLayer(static_cast<int>(layer) - static_cast<int>(previous));
    return layer != previous;
}

void MakerSession::toggleLayerLock()
{
    endStroke();
    editor_.toggleLayerLock();
    status_ = editor_.status();
}

bool MakerSession::canAddLayer() const
{
    if (editor_.documentDepth() == 0 ||
        !std::cmp_less(editor_.documentDepth(), std::numeric_limits<int>::max()))
        return false;
    return !overworld_ || deepestScreen() < overworldLayerCapacity(currentScreenSlot());
}

bool MakerSession::addLayer(bool above)
{
    endStroke();
    if (!canAddLayer()) return refuse(MakerText::AddingALayerWouldExceedThe);
    cancelMove();
    const uint32_t layer = editor_.activeLayer() + (above ? 1U : 0U);
    if (overworld_) {
        auto water = editor_.waterLayer();
        if (water && *water >= layer) ++*water;
        if (!editOverworldLayers(LayerEdit::Insert, layer, water)) return false;
    } else {
        if (above) editor_.addLayerAbove();
        else editor_.addLayerBelow();
        updateUnsavedChanges();
    }
    clearSelection();
    clearLinkSelection();
    if (inspectedCell_ && std::cmp_greater_equal(inspectedCell_->z, layer)) ++inspectedCell_->z;
    status_ = tr(above ? MakerText::AddedLayerAbove : MakerText::AddedLayerBelow);
    return true;
}

bool MakerSession::canDeleteLayer() const
{
    return (overworld_ ? deepestScreen() : editor_.documentDepth()) > 1;
}

MakerSession::LayerLoss MakerSession::layerLoss() const
{
    const int layer = static_cast<int>(editor_.activeLayer());
    LayerLoss loss { .water = editor_.waterLayer() == editor_.activeLayer() };
    const auto count = [](const auto& list, const auto& lost) {
        return static_cast<std::size_t>(std::ranges::count_if(list, lost));
    };
    const auto onLayer = [layer](const auto& record) { return record.cell.z == layer; };
    const auto addLoss = [&](const Puzzle::Definition& board) {
        if (std::cmp_less(layer, board.layers.size())) {
            const char air = tileTypeToChar(TileType::Air);
            for (const auto& row : board.layers[static_cast<std::size_t>(layer)])
                loss.tiles += count(row, [air](char tile) { return tile != air; });
        }
        loss.tiles += count(board.fences, onLayer);
        loss.selectors += count(board.selectors, onLayer);
        loss.decorations += count(board.decorations, [layer](const Puzzle::Decoration& decoration) {
            return std::floor(decoration.position.z) == static_cast<float>(layer);
        });
        for (const auto& elevator : board.elevators) {
            if (onLayer(elevator) || !contains(elevator.levels, layer)) continue;
            ++loss.elevatorStops;
            // A lift with nowhere left to go is taken away.
            if (board.layers.size() == 2) ++loss.tiles;
        }
    };
    if (!overworld_) addLoss(editor_.definition());
    else for (const auto& component : overworld_->components) addLoss(*component.definition);
    return loss;
}

bool MakerSession::deleteLayer(bool allowLoss)
{
    endStroke();
    if (!canDeleteLayer()) return refuse(MakerText::ADraftNeedsAtLeastOne);
    if (!allowLoss && layerLoss().any()) return refuse(MakerText::ConfirmDeletingThisLayerAndIts);
    cancelMove();
    const uint32_t layer = editor_.activeLayer();
    if (overworld_) {
        auto water = editor_.waterLayer();
        if (water == layer) water.reset();
        else if (water && *water > layer) --*water;
        if (!editOverworldLayers(LayerEdit::Erase, layer, water)) return false;
    } else {
        editor_.deleteActiveLayer();
        updateUnsavedChanges();
    }
    clearSelection();
    clearLinkSelection();
    if (inspectedCell_ && std::cmp_equal(inspectedCell_->z, layer)) clearTileInspection();
    else if (inspectedCell_ && std::cmp_greater(inspectedCell_->z, layer)) --inspectedCell_->z;
    status_ = tr(MakerText::DeletedLayer);
    return true;
}

bool MakerSession::setWaterLayer(bool enabled)
{
    endStroke();
    const auto water = enabled ? std::optional { editor_.activeLayer() } : std::nullopt;
    if (water == editor_.waterLayer()) return false;
    if (!overworld_) {
        return editBoard([&] {
            editor_.setWaterLayer(water);
            return editor_.waterLayer() == water;
        });
    }
    if (!editOverworldLayers(LayerEdit::Water, editor_.activeLayer(), water)) return false;
    status_ = water
        ? trf(MakerText::SetOverworldWaterLayer, { { "layer", *water + 1 } })
        : std::string(tr(MakerText::RemovedTheOverworldWaterLayer));
    return true;
}

std::size_t MakerSession::deepestScreen() const
{
    std::size_t deepest = 0;
    for (const auto& component : overworld_->components)
        deepest = std::max(deepest, component.definition->layers.size());
    return deepest;
}

// Painting an elevator can add headroom to one screen. The composed board
// must still fit, including an adjacent slot created by the current stroke.
uint64_t MakerSession::overworldLayerCapacity(OverworldSlot slot) const
{
    const auto& layout = overworld_->layout;
    OverworldSlot first = slot, last = slot;
    for (const auto& screen : layout.screens) {
        first = { std::min(first.x, screen.slot.x), std::min(first.y, screen.slot.y) };
        last = { std::max(last.x, screen.slot.x), std::max(last.y, screen.slot.y) };
    }
    const auto width = static_cast<int64_t>(last.x) - first.x + 1;
    const auto height = static_cast<int64_t>(last.y) - first.y + 1;
    if (width > OverworldLayout::maxSlotSpan || height > OverworldLayout::maxSlotSpan) return 0;
    const uint64_t cells =
        static_cast<uint64_t>(width * height) * layout.screenWidth * layout.screenHeight;
    return OverworldLayout::maxComposedCells / cells;
}

bool MakerSession::acceptLayerGrowth(PuzzleEditor& edited, OverworldSlot slot, uint32_t oldDepth)
{
    if (!overworld_ || edited.documentDepth() <= oldDepth ||
        edited.documentDepth() <= overworldLayerCapacity(slot))
        return true;
    if (&edited == &editor_)
        editor_.loadOverworldDraft(*overworldDefinition(currentScreen_), currentScreen_);
    return refuse(MakerText::AddingALayerWouldExceedThe);
}

bool MakerSession::editOverworldLayers(LayerEdit edit, uint32_t layer, std::optional<uint32_t> water)
{
    auto draft = activeOverworldDraft();
    SelectorSet deleted;
    PuzzleEditor editor;
    editor.enableExplicitLinkEditing();
    editor.setHistoryLimits({ .maxRecords = 0 });
    for (auto& component : draft.definitions) {
        auto& definition = component.definition;
        const auto depth = definition.layers.size();
        const bool inserts = edit == LayerEdit::Insert && layer <= depth;
        const bool erases = edit == LayerEdit::Erase && layer < depth;
        if (erases) {
            for (const auto& selector : definition.selectors) {
                if (std::cmp_equal(selector.cell.z, layer)) deleted.insert({ component.screen, selector.id });
            }
            // A screen needs a layer even when its only one is removed.
            if (depth == 1) makerSessionParts::reachLayer(definition, 1);
        }
        if (inserts || erases) {
            editor.loadOverworldDraft(std::move(definition), component.screen);
            editor.setActiveLayer(static_cast<int>(layer));
            if (erases) editor.deleteActiveLayer();
            else if (layer == depth) editor.addLayerAbove();
            else editor.addLayerBelow();
            definition = editor.documentDefinition();
        }
        makerSessionParts::setWater(definition, water);
    }
    if (!deleted.empty()) {
        for (auto& component : draft.definitions)
            makerSessionParts::dropPrerequisites(component.definition, deleted);
    }
    if (!validateOverworldEdit(draft)) return false;

    auto before = *overworld_;
    for (auto& component : draft.definitions)
        updateOverworldDefinition(component.screen, std::move(component.definition));
    if (selectedPuzzleSelectorSource_ && deleted.contains(*selectedPuzzleSelectorSource_))
        clearPuzzleSelectorSource();
    restoreCurrentOverworldScreen();
    editor_.setActiveLayer(static_cast<int>(layer));
    recordOverworldChange(std::move(before));
    return true;
}

// The edges of the board.

std::size_t MakerSession::resizeTileLossCount(const BoardResize& board) const
{
    const char air = tileTypeToChar(TileType::Air);
    std::size_t count = 0;
    authored::forEachCell(editor_.documentLayers(), [&](GridPosition3 cell, char tile) {
        if (tile != air && !board.contains(cell)) ++count;
    });
    const auto cropped = [&](const auto& record) { return !board.contains(record.cell); };
    count += static_cast<std::size_t>(std::ranges::count_if(editor_.coveredPlates(), cropped));
    count += static_cast<std::size_t>(std::ranges::count_if(editor_.fences(), cropped));
    return count;
}

bool MakerSession::resizeDraft(
    const BoardResize& board, bool allowCrop, const GroundMaskLoader& loadMask)
{
    if (overworld()) return refuse(MakerText::OverworldScreensShareOneSizePaint);
    const auto width = editor_.documentWidth();
    const auto height = editor_.documentHeight();
    // A board that is already larger can stay so.
    const auto maxWidth = std::max(maxDraftDimension, width);
    const auto maxHeight = std::max(maxDraftDimension, height);
    const auto fits = [](int length, uint32_t most) {
        return std::cmp_greater_equal(length, minDraftDimension) && std::cmp_less_equal(length, most);
    };
    if (!fits(board.size.x, maxWidth) || !fits(board.size.y, maxHeight)) {
        return refuse(trf(MakerText::BoardWidthHeightLimits,
            { { "minWidth", minDraftDimension },
              { "maxWidth", maxWidth },
              { "minHeight", minDraftDimension },
              { "maxHeight", maxHeight } }));
    }
    if (board == BoardResize { .size = { static_cast<int>(width), static_cast<int>(height) } }) return true;
    if (!allowCrop && resizeTileLossCount(board) != 0)
        return refuse(MakerText::ShrinkingToThisSizeWouldRemove);

    endStroke();
    cancelMove();
    if (!editor_.resizeDocument(board, true, loadMask)) return refuse(editor_.status());
    // What is selected stays on its cells.
    if (selection_) selection_ = Region { selection_->min - board.origin, selection_->max - board.origin };
    if (inspectedCell_) inspectedCell_ = *inspectedCell_ - board.origin;
    if (selectedLinkEndpoint_) selectedLinkEndpoint_->cell = selectedLinkEndpoint_->cell - board.origin;
    if (maskStrokeEnd_) maskStrokeEnd_->position -= toVec2(board.origin);
    if (!selection()) clearSelection();
    updateUnsavedChanges();
    status_ = tr(MakerText::ResizedBoard);
    return true;
}

} // namespace sokoban
