#include "engine/PuzzleEditor.hpp"

#include "engine/EditorParts.hpp"
#include "engine/FencePlacement.hpp"

#include <cmath>
#include <utility>

// Mesh and tile decorations: placing, selecting and transforming them.
namespace sokoban {
namespace {

bool finite(Vec3 value)
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool validLight(const Puzzle::Decoration::PointLight& light)
{
    return finite(light.offset) && finite(light.color) &&
        std::isfinite(light.intensity) && std::isfinite(light.range) &&
        std::isfinite(light.shadowBias) && std::isfinite(light.shadowOpacity) &&
        light.color.x >= 0.0f && light.color.y >= 0.0f && light.color.z >= 0.0f &&
        light.intensity >= 0.0f && light.range > 0.0f && light.shadowBias >= 0.0f &&
        light.shadowOpacity >= 0.0f && light.shadowOpacity <= 1.0f;
}

bool validTransform(const Puzzle::Decoration& decoration)
{
    return !decoration.model.empty() && finite(decoration.position) &&
        finite(decoration.rotationDegrees) && finite(decoration.scale) &&
        decoration.scale.x > 0.0f && decoration.scale.y > 0.0f && decoration.scale.z > 0.0f &&
        (!decoration.pointLight || validLight(*decoration.pointLight));
}

} // namespace

bool PuzzleEditor::decorationToolActive() const
{
    return document_.tool == Tool::Decorations || document_.tool == Tool::TileDecorations;
}

bool PuzzleEditor::placingDecoration() const
{
    return document_.tool == Tool::TileDecorations
        ? document_.tileDecorationPlacementEnabled
        : document_.tool == Tool::Decorations && document_.meshDecorationPlacementEnabled &&
            !document_.selectedDecorationModel.empty();
}

std::optional<Puzzle::Decoration> PuzzleEditor::decorationPlacementPreview(GridPosition3 surfaceCell) const
{
    const auto previews = decorationPlacementPreviews(surfaceCell);
    return previews.empty() ? std::nullopt : std::optional(previews.front());
}

std::vector<Puzzle::Decoration> PuzzleEditor::decorationPlacementPreviews(GridPosition3 surfaceCell) const
{
    if (document_.layerLocked) surfaceCell.z = document_.activeLayer;
    if (!placingDecoration() || !overBoard(surfaceCell)) return {};
    if (document_.tool == Tool::Decorations) {
        return { { .model = document_.selectedDecorationModel,
            .position = toVec3(surfaceCell) + Vec3 { 0.5f, 0.5f, 0.0f } } };
    }
    const TileDecorations::Brush& brush = document_.tileDecorationBrush;
    if (TileDecorations::isGroundFence(brush.style)) {
        return fencePlacement::onGround(document_.decorations, brush, surfaceCell);
    }
    if (brush.style == TileDecorations::Style::Fence) {
        if (!document_.layerLocked) --surfaceCell.z;
        return fencePlacement::onWall(document_.decorations, brush, surfaceCell, document_.layers);
    }
    return { { .model = std::string(selectedTileDecorationModel()),
        .position = toVec3(surfaceCell) + Vec3 { 0.5f, 0.5f, 0.0f },
        .rotationDegrees = { 0.0f, 0.0f, static_cast<float>(brush.quarterTurns) * 90.0f } } };
}

bool PuzzleEditor::placeDecoration(GridPosition3 surfaceCell)
{
    if (!placingDecoration()) return refuse("Select a decoration to place first.");
    if (document_.layerLocked) surfaceCell.z = document_.activeLayer;
    if (!overBoard(surfaceCell)) return refuse("Decorations must be placed over the board.");

    TileDecorations::Brush& brush = document_.tileDecorationBrush;
    const bool onTile = document_.tool == Tool::TileDecorations;
    const auto additions = decorationPlacementPreviews(surfaceCell);
    if (additions.empty()) {
        return onTile && brush.style == TileDecorations::Style::Fence &&
            refuse("Fence needs an exposed stone or cliff wall edge; existing sections are already filled.");
    }
    edit("Placed decoration " + additions.front().model + ".", [&] {
        document_.decorations.insert(document_.decorations.end(), additions.begin(), additions.end());
    });
    if (onTile && brush.randomVariation) {
        // Each of the other variants is equally likely. Never immediately
        // repeat the one just placed, and only roll after a successful edit.
        std::uniform_int_distribution<uint32_t> step(1, TileDecorations::variantCount - 1);
        brush.variant = static_cast<uint8_t>(
            (brush.variant + step(tileDecorationRandom_)) % TileDecorations::variantCount);
    }
    return true;
}

void PuzzleEditor::cancelDecorationPlacement(bool keepMeshChoice)
{
    if (document_.tool == Tool::TileDecorations) {
        document_.tileDecorationPlacementEnabled = false;
    } else {
        document_.meshDecorationPlacementEnabled = false;
        if (!keepMeshChoice) document_.selectedDecorationModel.clear();
    }
    document_.status = "Cancelled decoration placement.";
}

const Puzzle::Decoration* PuzzleEditor::selectedDecoration() const
{
    return editorParts::entryAt(document_.decorations, document_.selectedDecoration);
}

bool PuzzleEditor::selectDecoration(std::size_t index)
{
    if (index >= document_.decorations.size()) return false;
    const Puzzle::Decoration& decoration = document_.decorations[index];
    if (!decorationEditable(decoration)) return refuse("Decoration is outside the locked layer.");
    document_.selectedDecoration = index;
    document_.tool = TileDecorations::isTileDecoration(decoration.model)
        ? Tool::TileDecorations : Tool::Decorations;
    return true;
}

bool PuzzleEditor::decorationEditable(const Puzzle::Decoration& decoration) const
{
    const float layer = static_cast<float>(document_.activeLayer);
    return !document_.layerLocked ||
        (decoration.position.z >= layer && decoration.position.z < layer + 1.0f);
}

Puzzle::Decoration* PuzzleEditor::editableDecoration()
{
    Puzzle::Decoration* selected =
        editorParts::entryAt(document_.decorations, document_.selectedDecoration);
    if (!selected || decorationEditable(*selected)) return selected;
    document_.status = "Decoration is outside the locked layer.";
    return nullptr;
}

// Whether a transform is a change that the locked layer allows.
bool PuzzleEditor::canMoveDecoration(const Puzzle::Decoration& from, const Puzzle::Decoration& to)
{
    if (!decorationEditable(from) || !decorationEditable(to)) {
        return refuse("Decoration edits are locked to the current layer.");
    }
    return from != to;
}

bool PuzzleEditor::updateSelectedDecoration(const Puzzle::Decoration& decoration)
{
    auto* selected = editorParts::entryAt(document_.decorations, document_.selectedDecoration);
    if (!selected) return false;
    if (!validTransform(decoration)) return refuse("Decoration transform is invalid.");
    return canMoveDecoration(*selected, decoration) &&
        edit("Updated decoration transform.", [&] { *selected = decoration; });
}

bool PuzzleEditor::beginSelectedDecorationTransform()
{
    if (decorationTransformBefore_ || !editableDecoration()) return false;
    decorationTransformBefore_ = captureDocumentSnapshot();
    return true;
}

bool PuzzleEditor::previewSelectedDecorationTransform(const Puzzle::Decoration& decoration)
{
    auto* selected = editorParts::entryAt(document_.decorations, document_.selectedDecoration);
    if (!decorationTransformBefore_ || !selected || !validTransform(decoration) ||
        !canMoveDecoration(*selected, decoration)) return false;
    *selected = decoration;
    document_.status = "Transforming decoration.";
    return true;
}

bool PuzzleEditor::endSelectedDecorationTransform(bool commit)
{
    if (!decorationTransformBefore_) return false;
    DocumentVersion before = std::move(*decorationTransformBefore_);
    decorationTransformBefore_.reset();
    if (commit) recordDocumentChange(std::move(before));
    else applyDocumentSnapshot(before);
    document_.status = commit ? "Updated decoration transform." : "Cancelled decoration transform.";
    return true;
}

bool PuzzleEditor::selectedDecorationTransformChanged() const
{
    if (!decorationTransformBefore_) return false;
    const auto index = decorationTransformBefore_->selectedDecoration;
    return index && *index < document_.decorations.size() &&
        document_.decorations[*index] != decorationTransformBefore_->decorations[*index];
}

bool PuzzleEditor::duplicateSelectedDecoration()
{
    const Puzzle::Decoration* selected = editableDecoration();
    return selected && edit("Duplicated decoration.", [&] {
        Puzzle::Decoration duplicate = *selected;
        duplicate.position.x += 0.25f;
        duplicate.position.y += 0.25f;
        document_.decorations.push_back(std::move(duplicate));
        document_.selectedDecoration = document_.decorations.size() - 1;
    });
}

bool PuzzleEditor::deleteSelectedDecoration()
{
    return editableDecoration() && edit("Deleted decoration.", [&] {
        editorParts::eraseSelected(document_.decorations, document_.selectedDecoration);
    });
}

} // namespace sokoban
