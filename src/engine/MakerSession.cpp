#include "engine/MakerSession.hpp"

#include "engine/EditorTilePalette.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <functional>
#include <utility>

// Tools and brushes, decorations, the settings of a board, and the history of
// edits. The other files of the session each have one topic.
namespace sokoban {
namespace {

// The art meshes to choose from at random for a tile, or null if it has only one.
const editorTilePalette::Group* randomVariants(TileType tile)
{
    const auto* group = editorTilePalette::groupFor(tile);
    return group && group->count > 1 && !group->rotationOnly && editorTilePalette::isTerrain(tile)
        ? group : nullptr;
}

} // namespace

MakerSession::MakerSession()
{
    editor_.enableExplicitLinkEditing();
    editor_.newDocument(defaultDraftWidth, defaultDraftHeight, false);
    // The board to start from is not an edit of an empty one.
    const auto historyLimits = editor_.historyLimits();
    editor_.setHistoryLimits({ .maxRecords = 0 });
    (void)editor_.beginStroke();
    editor_.eraseCell({ 0, 0, 1 });
    editor_.setCell({ 1, 3, 1 }, TileType::Rogue);
    editor_.setCell({ 3, 3, 1 }, TileType::Rock);
    editor_.setCell({ 7, 3, 1 }, TileType::End);
    editor_.setCell({ 3, 2, 1 }, TileType::Wall);
    editor_.setCell({ 4, 2, 1 }, TileType::Wall);
    editor_.setCell({ 5, 2, 1 }, TileType::Wall);
    editor_.setCell({ 5, 3, 1 }, TileType::Wall);
    editor_.endStroke();
    editor_.setHistoryLimits(historyLimits);
    editor_.setSelectedTile(TileType::Wall);
    editor_.markDraftSaved();
}

bool MakerSession::refuse(std::string_view why)
{
    status_ = why;
    return false;
}

bool MakerSession::refuse(const Text& why)
{
    return refuse(why.view());
}

bool MakerSession::finishEditorEdit(bool changed)
{
    if (changed) updateUnsavedChanges();
    status_ = editor_.status();
    return changed;
}

// Tools.

void MakerSession::setTool(Tool tool)
{
    if ((tool == Tool::ConnectSelectors && !overworld()) ||
        (tool == Tool::PasteArea && !hasClipboard()))
        return;
    endStroke();
    status_.clear();
    if (tool != tool_) {
        clearLinkSelection();
        clearPuzzleSelectorSource();
        cancelMove();
    }
    cancelMeshPlacement();
    placingSelector_ = false;
    editor_.setGroundAssignmentPainting(false);
    tool_ = tool;
    placingTileDecoration_ &= tool == Tool::Paint || tool == Tool::Erase;
    if (!placingTileDecoration_)
        editor_.setTool(PuzzleEditor::Tool::Tiles);
    else if (tool == Tool::Erase)
        editor_.cancelDecorationPlacement();
    else
        editor_.setTileDecorationBrush(editor_.tileDecorationBrush());
}

void MakerSession::startTool(Tool tool)
{
    placingTileDecoration_ = false;
    randomTileVariation_ = false;
    setTool(tool);
}

MakerSession::Tool MakerSession::toolForTiles() const
{
    return tool_ == Tool::SelectArea || tool_ == Tool::FloodFill ? tool_ : Tool::Paint;
}

void MakerSession::selectTile(TileType tile)
{
    if (overworld() && tile == TileType::End) {
        status_ = tr(MakerText::EndTilesAreOnlyAvailableIn);
        return;
    }
    if (tile == TileType::Air) return startTool(Tool::Erase);
    startTool(toolForTiles());
    editor_.setSelectedTile(
        overworld() && tileTypeIsPlayerStart(tile) ? TileType::Player : tile);
}

bool MakerSession::selectRecentTile(std::size_t slot)
{
    if (!editor_.selectRecentTile(slot)) return false;
    startTool(toolForTiles());
    status_ = editor_.status();
    return true;
}

bool MakerSession::pickTile(GridPosition3 cell)
{
    endStroke();
    cancelMove();
    const auto address = screenCell(cell);
    if (overworld() && !address) return false;
    if (address && address->screen != currentScreen_) {
        PuzzleEditor* neighbor = neighborEditor(address->screen);
        const auto tile = neighbor ? neighbor->pickTile(address->local) : std::nullopt;
        if (!tile) return false;
        selectTile(*tile);
        editor_.rotateSelectedTile(
            static_cast<int>(neighbor->selectedTileQuarterTurns()) -
            static_cast<int>(editor_.selectedTileQuarterTurns()));
        if (tileTypeHasSplatTop(*tile)) editor_.setSelectedGroundRock(neighbor->selectedGroundRock());
        status_ = neighbor->status();
        return true;
    }
    const bool picked = editor_.pickTile(cell).has_value();
    if (picked) startTool(Tool::Paint);
    status_ = editor_.status();
    return picked;
}

void MakerSession::rotateTile()
{
    endStroke();
    status_.clear();
    if (placingTileDecoration_) {
        editor_.rotateTileDecorationBrush();
        if (tool_ == Tool::Erase) editor_.cancelDecorationPlacement();
    } else {
        editor_.rotateSelectedTile();
    }
}

// Rocks and random variations.

void MakerSession::setSelectedGroundRock(GroundRock rock)
{
    endStroke();
    editor_.setSelectedGroundRock(rock);
}

bool MakerSession::applyGroundRockEverywhere()
{
    const TileType tile = editor_.selectedTile();
    if (!tileTypeHasSplatTop(tile)) return false;
    const bool changed =
        editBoard([&] { return editor_.applySelectedGroundRock(!tileTypeIsGround(tile)); });
    status_ = tr(changed ? MakerText::ChangedPlacedRock : MakerText::PlacedTilesAlreadyHaveThisRock);
    return changed;
}

bool MakerSession::randomizeVariations(VariationTarget target, std::optional<uint32_t> seed)
{
    return editBoard([&] {
        switch (target) {
        case VariationTarget::Rocks: return editor_.randomizeRocks(seed);
        case VariationTarget::Walls: return editor_.randomizeWalls(seed);
        case VariationTarget::Fences: return editor_.randomizeFences(seed);
        }
        return false;
    });
}

void MakerSession::setRandomTileVariation(bool enabled)
{
    endStroke();
    randomTileVariation_ =
        enabled && !placingTileDecoration_ && randomVariants(editor_.selectedTile());
}

void MakerSession::advanceRandomTileVariation()
{
    if (!randomTileVariation_) return;
    const auto* group = randomVariants(editor_.selectedTile());
    randomTileVariation_ = group != nullptr;
    if (!group) return;
    const auto variants = group->variants();
    const auto selected = std::ranges::find(variants, editor_.selectedTile());
    if (selected == variants.end()) return;
    std::uniform_int_distribution<std::size_t> step(1, variants.size() - 1);
    const auto next =
        (static_cast<std::size_t>(selected - variants.begin()) + step(tileVariationRandom_)) %
        variants.size();
    const auto turns = editor_.selectedTileQuarterTurns();
    editor_.setSelectedTile(variants[next]);
    editor_.rotateSelectedTile(static_cast<int>(turns));
}

// Decorations.

void MakerSession::enterDecorationTool(PuzzleEditor::Tool tool)
{
    startTool(Tool::Paint);
    clearSelection();
    clearTileInspection();
    cancelMove();
    editor_.setTool(tool);
    if (editor_.placingDecoration()) editor_.cancelDecorationPlacement(true);
    clearMismatchedDecorationSelection();
}

void MakerSession::clearMismatchedDecorationSelection()
{
    const auto* selected = editor_.selectedDecoration();
    if (selected && editor_.decorationToolActive() &&
        TileDecorations::isTileDecoration(selected->model) !=
            (editor_.tool() == PuzzleEditor::Tool::TileDecorations))
        editor_.clearDecorationSelection();
}

void MakerSession::selectTileDecoration(TileDecorations::Brush brush)
{
    startTool(Tool::Paint);
    clearSelection();
    clearTileInspection();
    editor_.clearDecorationSelection();
    placingTileDecoration_ = true;
    editor_.setTileDecorationBrush(brush);
}

void MakerSession::selectMeshDecoration(std::string model)
{
    enterMeshDecorationTool();
    editor_.clearDecorationSelection();
    editor_.setSelectedDecorationModel(std::move(model));
}

bool MakerSession::placingMeshDecoration() const
{
    return editor_.tool() == PuzzleEditor::Tool::Decorations && editor_.placingDecoration();
}

void MakerSession::cancelMeshPlacement()
{
    if (placingMeshDecoration()) editor_.cancelDecorationPlacement(true);
}

bool MakerSession::placeMeshDecoration(GridPosition3 surfaceCell)
{
    if (!placingMeshDecoration()) return false;
    endStroke();
    const auto address = screenCell(surfaceCell);
    if (overworld() && !address) return false;
    if (!address || address->screen == currentScreen_)
        return editBoard([&] { return editor_.placeDecoration(surfaceCell); });

    const auto* neighbor = neighborEditor(address->screen);
    if (!neighbor) return false;
    const auto addition = neighbor->decorationPlacementPreview(address->local);
    if (!addition) return false;
    auto definition = *overworldDefinition(address->screen);
    definition.decorations.push_back(*addition);
    if (!editOverworldScreen(address->screen, std::move(definition))) return false;
    status_ = trf(MakerText::PlacedDecoration, { { "name", addition->model } });
    return true;
}

bool MakerSession::selectDecoration(std::size_t index)
{
    endStroke();
    editor_.clearStatus();
    if (!editor_.selectDecoration(index)) return refuse(editor_.status());
    if (editor_.placingDecoration()) editor_.cancelDecorationPlacement(true);
    placingTileDecoration_ = placingSelector_ = randomTileVariation_ = false;
    editor_.setGroundAssignmentPainting(false);
    tool_ = Tool::Paint;
    status_.clear();
    return true;
}

void MakerSession::clearDecorationSelection()
{
    endStroke();
    editor_.clearDecorationSelection();
}

bool MakerSession::updateSelectedDecoration(const Puzzle::Decoration& decoration)
{
    return editBoard([&] { return editor_.updateSelectedDecoration(decoration); });
}

bool MakerSession::duplicateSelectedDecoration()
{
    return editBoard([&] { return editor_.duplicateSelectedDecoration(); });
}

bool MakerSession::deleteSelectedDecoration()
{
    return editBoard([&] {
        const bool deleted = editor_.deleteSelectedDecoration();
        clearMismatchedDecorationSelection();
        return deleted;
    });
}

bool MakerSession::beginSelectedDecorationTransform()
{
    if (editor_.transformingSelectedDecoration()) return false;
    endStroke();
    editor_.clearStatus();
    const bool started = editor_.beginSelectedDecorationTransform();
    status_ = editor_.status();
    return started;
}

bool MakerSession::previewSelectedDecorationTransform(const Puzzle::Decoration& decoration)
{
    const bool changed = editor_.previewSelectedDecorationTransform(decoration);
    status_ = editor_.status();
    return changed;
}

bool MakerSession::endSelectedDecorationTransform(bool commit)
{
    const bool changed = editor_.selectedDecorationTransformChanged();
    if (!editor_.endSelectedDecorationTransform(commit)) return false;
    (void)finishEditorEdit(commit && changed);
    return true;
}

// Settings of the board.

template <class Value>
bool MakerSession::changeSetting(const auto& get, const auto& set, const Value& value)
{
    const Value before = std::invoke(get, editor_);
    return before != value && editBoard([&] {
        std::invoke(set, editor_, value);
        return std::invoke(get, editor_) != before;
    });
}

bool MakerSession::setCameraAngles(std::optional<CameraAngles> angles)
{
    return changeSetting(&PuzzleEditor::cameraAngles, &PuzzleEditor::setCameraAngles, angles);
}

bool MakerSession::setZoom(std::optional<BoardZoom> zoom)
{
    return !overworld() && changeSetting(&PuzzleEditor::zoom, &PuzzleEditor::setZoom, zoom);
}

bool MakerSession::setLighting(std::optional<BoardLighting> lighting)
{
    return changeSetting(&PuzzleEditor::lighting, &PuzzleEditor::setLighting, lighting);
}

bool MakerSession::setWaterLook(std::optional<BoardWater> water)
{
    return changeSetting(&PuzzleEditor::waterLook, &PuzzleEditor::setWaterLook, water);
}

bool MakerSession::setWeather(std::optional<BoardWeather> weather)
{
    return changeSetting(&PuzzleEditor::weather, &PuzzleEditor::setWeather, weather);
}

bool MakerSession::setLevelType(LevelType type)
{
    return changeSetting(&PuzzleEditor::levelType, &PuzzleEditor::setLevelType, type);
}

bool MakerSession::setIslandBiome(IslandBiome biome)
{
    return changeSetting(&PuzzleEditor::islandBiome, &PuzzleEditor::setIslandBiome, biome);
}

// Moving things.

std::optional<GridPosition3> MakerSession::moveTarget(GridPosition3 cell) const
{
    const GridPosition3 target = editor_.resolveMoveTarget(cell);
    return editor_.onBoard(target) ? std::optional(target) : std::nullopt;
}

bool MakerSession::moveCell(GridPosition3 cell)
{
    endStroke();
    const auto target = moveTarget(cell);
    if (!target) return refuse(MakerText::MoveTargetMustBeWithinThe);
    if (editor_.pendingMove()) return finishEditorEdit(editor_.moveObject(*target));
    const bool selected = editor_.beginMove(*target);
    status_ = editor_.status();
    return selected;
}

void MakerSession::cancelMove()
{
    if (!editor_.pendingMove()) return;
    editor_.cancelMove();
    status_ = editor_.status();
}

// Undo and redo.

bool MakerSession::undo()
{
    endStroke();
    status_.clear();
    return overworld_ ? stepOverworldHistory(overworldUndo_, overworldRedo_)
                      : stepHistory(&PuzzleEditor::tryUndoEdit);
}

bool MakerSession::redo()
{
    endStroke();
    status_.clear();
    return overworld_ ? stepOverworldHistory(overworldRedo_, overworldUndo_)
                      : stepHistory(&PuzzleEditor::tryRedoEdit);
}

bool MakerSession::stepHistory(bool (PuzzleEditor::*step)())
{
    const auto width = editor_.documentWidth();
    const auto height = editor_.documentHeight();
    if (!(editor_.*step)()) return false;
    if (editor_.documentWidth() != width || editor_.documentHeight() != height) {
        // A resize may have been from the left or top, which renumbers the
        // cells that were selected.
        clearSelection();
        clearTileInspection();
        clearLinkSelection();
        maskStrokeEnd_.reset();
    }
    clearMismatchedDecorationSelection();
    updateUnsavedChanges();
    return true;
}

bool MakerSession::canUndo() const
{
    return overworld_ ? !overworldUndo_.empty() : editor_.canUndo();
}

bool MakerSession::canRedo() const
{
    return overworld_ ? !overworldRedo_.empty() : editor_.canRedo();
}

void MakerSession::updateUnsavedChanges()
{
    if (!overworld_) {
        unsavedChanges_ = editor_.dirty();
        ++editRevision_;
        return;
    }
    auto before = *overworld_;
    if (updateOverworldDefinition(currentScreen_, editor_.documentDefinition()))
        recordOverworldChange(std::move(before));
}

} // namespace sokoban
