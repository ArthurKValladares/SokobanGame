#include "engine/MakerSession.hpp"

#include "engine/EditorInteraction.hpp"
#include "engine/EditorParts.hpp"
#include "engine/TileTypes.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

// Painting and erasing by dragging, and showing where that would land.
namespace sokoban {
namespace {

// Whether a fence section starts or stops at a post.
bool endsAt(const Puzzle::Decoration& section, const Puzzle::Decoration& post)
{
    if (!TileDecorations::isFenceSlats(section.model) ||
        !approximately(section.position.z, post.position.z, 0.001f))
        return false;
    const float yaw = degreesToRadians(section.rotationDegrees.z);
    const Vec2 toEnd = Vec2 { std::cos(yaw), std::sin(yaw) } * (section.scale.x * 0.5f);
    const Vec2 toPost = xy(post.position) - xy(section.position);
    return distance(toPost, toEnd) < 0.001f || distance(toPost, -toEnd) < 0.001f;
}

} // namespace

// The cell that a click on another would edit.

std::optional<GridPosition3> MakerSession::previewCell(GridPosition cell) const
{
    const GridPosition3 target { cell.x, cell.y, static_cast<int>(editor_.activeLayer()) };
    return (overworld() ? overworldCell(target).has_value() : editor_.onBoard(target))
        ? std::optional(target) : std::nullopt;
}

std::optional<GridPosition3> MakerSession::previewCell(GridPosition3 cell, StrokeMode mode) const
{
    if (editor_.groundAssignmentPainting()) {
        // Map names and assignment colors belong to the selected screen.
        return mode != StrokeMode::Delete && editor_.overBoard({ cell.x, cell.y, 0 })
            ? groundPaintCell(cell) : std::nullopt;
    }
    const auto brushCell = previewCell(xy(cell));
    const auto address = overworldCell(cell);
    if (!brushCell || (overworld() && !address)) return std::nullopt;
    const bool decorating = placingTileDecoration_ || placingMeshDecoration();
    const bool erase = erases(mode);
    if (address && address->screen == 0) {
        // Painting beside the map adds a screen to it.
        return decorating || erase ? std::nullopt : brushCell;
    }
    if (!decorating && mode == StrokeMode::Brush) {
        // A screen can have fewer layers than the current one.
        const bool nothingThere = address && erase &&
            editor_.activeLayer() >= overworldDefinition(address->screen)->layers.size();
        return nothingThere ? std::nullopt : brushCell;
    }
    const PuzzleEditor* editor = &editor_;
    if (address && address->screen != currentScreen_) editor = neighborEditor(address->screen);
    if (!editor) return std::nullopt;
    GridPosition3 local = address ? address->local : cell;
    if (decorating) {
        local = editor->resolveEditTarget(local, false, false);
    } else if (!erase || editor->layerLocked() || !editorParts::recordAt(editor->selectors(), local)) {
        local = editor->resolveEditTarget(local, erase, !erase);
        if (local.z < 0 || std::cmp_greater_equal(local.z, editor->documentDepth())) return std::nullopt;
    }
    return GridPosition3 { cell.x, cell.y, local.z };
}

std::vector<Puzzle::Decoration> MakerSession::decorationPlacementPreviews(GridPosition3 surfaceCell) const
{
    if ((!placingTileDecoration_ && !placingMeshDecoration()) || tool_ != Tool::Paint) return {};
    if (!overworld()) return editor_.decorationPlacementPreviews(surfaceCell);
    const auto address = screenCell(surfaceCell);
    if (!address) return {};
    const PuzzleEditor* editor =
        address->screen == currentScreen_ ? &editor_ : neighborEditor(address->screen);
    if (!editor) return {};
    auto previews = editor->decorationPlacementPreviews(address->local);
    const Vec3 origin = toVec3(surfaceCell - address->local);
    for (auto& decoration : previews) decoration.position = decoration.position + origin;
    return previews;
}

const std::vector<Puzzle::Decoration>& MakerSession::decorationPlacementPreviewsView(
    GridPosition3 surfaceCell) const
{
    auto& cache = decorationPreviewCache_;
    const DecorationPreviewKey key {
        .revision = editRevision_,
        .strokeEdits = strokeEdits_,
        .cell = surfaceCell,
        .screen = currentScreen_,
        .tool = tool_,
        .placingTile = placingTileDecoration_,
        .placingMesh = placingMeshDecoration(),
        .layerLocked = editor_.layerLocked(),
        .activeLayer = editor_.activeLayer(),
        .brush = editor_.tileDecorationBrush(),
    };
    if (cache.key != key || cache.model != editor_.selectedDecorationModel()) {
        cache.previews = decorationPlacementPreviews(surfaceCell);
        cache.key = key;
        cache.model = editor_.selectedDecorationModel();
    }
    return cache.previews;
}

// Strokes.

bool MakerSession::beginStroke(GridPosition cell)
{
    return beginStroke({ cell.x, cell.y, static_cast<int>(editor_.activeLayer()) }, StrokeMode::Brush);
}

bool MakerSession::beginStroke(GridPosition3 cell, StrokeMode mode)
{
    if ((mode == StrokeMode::Brush && tool_ != Tool::Paint && tool_ != Tool::Erase) ||
        (editor_.decorationToolActive() && !placingTileDecoration_) ||
        !previewCell(cell, mode) || strokeActive())
        return false;
    if (overworld_) {
        overworldBeforeStroke_ = *overworld_;
        overworldVisited_.clear();
        status_.clear();
    } else {
        if (!editor_.beginStroke()) return false;
        visited_.assign(
            static_cast<std::size_t>(editor_.documentWidth()) * editor_.documentHeight(), false);
    }
    strokeMode_ = mode;
    strokeAnchor_ = xy(cell);
    (void)continueStroke(cell, false);
    return true;
}

bool MakerSession::continueStroke(std::optional<GridPosition> cell)
{
    if (!cell) return continueStroke(std::nullopt, false);
    return continueStroke(GridPosition3 { cell->x, cell->y, static_cast<int>(editor_.activeLayer()) }, false);
}

bool MakerSession::continueStroke(std::optional<GridPosition3> cell, bool straight)
{
    if (!strokeActive() || groundMaskStrokeActive() || editor_.transformingSelectedDecoration()) return false;
    if (!cell || !previewCell(xy(*cell))) {
        lastCell_.reset();
        return false;
    }
    const GridPosition column =
        straight ? EditorInteraction::constrainToAxis(strokeAnchor_, xy(*cell)) : xy(*cell);
    if (lastCell_ == column) return false;
    bool changed = false;
    EditorInteraction::forEachOnLine(lastCell_.value_or(column), column, [&](GridPosition crossed) {
        changed |= visitCell({ crossed.x, crossed.y, cell->z });
    });
    lastCell_ = column;
    strokeChanged_ |= changed;
    return changed;
}

bool MakerSession::endStroke()
{
    if (editor_.transformingSelectedDecoration()) return endSelectedDecorationTransform();
    if (groundMaskStrokeActive()) return finishGroundMaskStroke();
    lastCell_.reset();
    const bool strokeChanged = std::exchange(strokeChanged_, false);
    if (overworld_) {
        auto before = std::exchange(overworldBeforeStroke_, std::nullopt);
        if (before && strokeChanged) recordOverworldChange(std::move(*before));
        return strokeChanged;
    }
    const bool changed = editor_.endStroke();
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::visitCell(GridPosition3 cell)
{
    ++strokeEdits_;
    if (overworld_) return visitOverworldCell(cell);
    const std::size_t index = static_cast<std::size_t>(cell.y) * editor_.documentWidth() +
        static_cast<std::size_t>(cell.x);
    if (visited_[index]) return false;
    const auto target = previewCell(cell, strokeMode_);
    if (!target) return false;
    visited_[index] = true;
    editor_.clearStatus();
    status_.clear();
    const bool erase = erases(strokeMode_);
    const bool changed = applyBrush(editor_, *target, erase);
    if (!changed && status_.empty()) status_ = editor_.status();
    if (changed && !erase && brushIsTile()) advanceRandomTileVariation();
    return changed;
}

bool MakerSession::visitOverworldCell(GridPosition3 cell)
{
    const auto target = previewCell(cell, strokeMode_);
    if (!target || !overworldVisited_.emplace(cell.x, cell.y).second) return false;
    auto address = *overworldCell(*target);
    const bool erase = erases(strokeMode_);
    const TileType tile = editor_.selectedTile();
    // At a seam the same edge can belong to the other screen. Redirect
    // an erase to its owner, and never grow a screen to paint a duplicate.
    std::optional<Puzzle::Fence> borderFence;
    if (brushIsTile() && tileTypeIsFence(tile)) {
        if (const auto owner = fenceAcross(*target, tile, true)) {
            if (!erase) return false;
            address = *owner;
            borderFence = Puzzle::Fence { owner->local, rotateTileType(tile, 2) };
        }
    }
    const bool creating = address.screen == 0;
    if (creating) {
        if (std::max<std::size_t>(2, deepestScreen()) > overworldLayerCapacity(address.slot))
            return refuse(MakerText::TheOverworldCannotExpandBeyondThe);
        address.screen = unusedScreenId();
        if (address.screen == 0) return refuse(MakerText::AllOverworldScreenIDsAreIn);
    }

    std::optional<PuzzleEditor> other;
    if (address.screen != currentScreen_) {
        loadStrokeEditor(other.emplace(), address.screen,
            creating ? emptyOverworldScreen() : *overworldDefinition(address.screen));
    }
    PuzzleEditor& editor = other ? *other : editor_;
    const auto oldDepth = editor.documentDepth();
    const auto* selector = erase ? editorParts::recordAt(editor.selectors(), address.local) : nullptr;
    const auto selectorId = selector ? std::optional(selector->id) : std::nullopt;
    editor.clearStatus();
    if (!(borderFence ? editor.eraseFence(*borderFence) : applyBrush(editor, address.local, erase))) {
        if (!editor.status().empty()) status_ = editor.status();
        return false;
    }
    // The next random variant goes on with the brush.
    if (placingTileDecoration_ && !erase && other)
        editor_.setTileDecorationBrush(other->tileDecorationBrush(), true);
    if (!acceptLayerGrowth(editor, address.slot, oldDepth)) return false;
    if (creating) {
        overworld_->layout.screens.push_back(
            { .id = address.screen, .file = overworldScreenFilename(address.screen), .slot = address.slot });
        overworld_->components.push_back(
            OverworldComponent::fromDraft({ address.screen, editor.documentDefinition() }));
        status_ = trf(MakerText::CreatedOverworldScreen, { { "screen", address.screen } });
    } else if (!updateOverworldDefinition(address.screen, editor.documentDefinition())) {
        return false;
    }
    if (selectorId && !contains(editor.selectors(), *selectorId, &Puzzle::PuzzleSelector::id))
        pruneSelectorConnections({ { address.screen, *selectorId } });
    if (!erase && brushIsTile()) {
        if (tile == TileType::Player) removePlayerFromOtherScreens(address.screen);
        advanceRandomTileVariation();
    }
    return true;
}

// A screen like the current one, with nothing in it.
Puzzle::Definition MakerSession::emptyOverworldScreen() const
{
    const auto& layout = overworld_->layout;
    const auto& current = *overworldDefinition(currentScreen_);
    Puzzle::Definition definition;
    definition.character = CharacterType::Lorekeeper;
    definition.waterLayer = current.waterLayer;
    definition.layers.assign(std::max<std::size_t>(2, current.layers.size()),
        editorParts::emptyLayer(static_cast<int>(layout.screenWidth), static_cast<int>(layout.screenHeight)));
    return definition;
}

// Prepares an editor to paint on another screen with the brush in use.
void MakerSession::loadStrokeEditor(
    PuzzleEditor& editor, OverworldScreenId screen, Puzzle::Definition definition) const
{
    editor.enableExplicitLinkEditing();
    editor.setHistoryLimits({ .maxRecords = 0 });
    editor.loadOverworldDraft(std::move(definition), screen);
    editor.setSelectedTile(editor_.selectedTile());
    editor.rotateSelectedTile(static_cast<int>(editor_.selectedTileQuarterTurns()));
    editor.setSelectedGroundRock(editor_.selectedGroundRock());
    if (placingTileDecoration_) {
        editor.setLayerLocked(editor_.layerLocked());
        editor.setActiveLayer(static_cast<int>(editor_.activeLayer()));
        editor.setTileDecorationBrush(editor_.tileDecorationBrush(), true);
    }
}

bool MakerSession::applyBrush(PuzzleEditor& editor, GridPosition3 cell, bool erase)
{
    if (editor.groundAssignmentPainting()) return editor.paintGroundSplat(cell);
    if (placingTileDecoration_)
        return erase ? eraseTileDecorations(editor, cell) : editor.placeDecoration(cell);
    if (!erase) return placingSelector_ ? editor.placeSelector(cell) : editor.paintCell(cell);
    const auto selector = editorParts::indexAt(editor.selectors(), cell);
    if (!selector || tileTypeIsFence(editor.selectedTile())) return editor.eraseCell(cell);
    return editor.selectSelector(*selector) && editor.deleteSelectedSelector();
}

bool MakerSession::eraseTileDecorations(PuzzleEditor& editor, GridPosition3 surfaceCell)
{
    const auto brush = editor_.tileDecorationBrush();
    // The wooden Fence stands at its wall's foot; a ground fence on the tile.
    const bool fences = TileDecorations::isSectionStyle(brush.style);
    const bool ground = TileDecorations::isGroundFence(brush.style);
    const bool atFoot = fences && !ground && !editor.layerLocked();
    // Fences stand on the edges of tiles.
    const float margin = fences ? 0.12f : 0.0f;
    const Vec2 first = toVec2(xy(surfaceCell)) - Vec2 { margin, margin };
    const Vec2 last = toVec2(xy(surfaceCell) + GridPosition { 1, 1 }) + Vec2 { margin, margin };
    const float elevation = static_cast<float>(surfaceCell.z - (atFoot ? 1 : 0));
    const auto isNear = [&](Vec3 position) {
        return approximately(position.z, elevation, 0.001f) && position.x >= first.x &&
            position.x <= last.x && position.y >= first.y && position.y <= last.y;
    };
    bool changed = false;
    const auto eraseNearby = [&](const auto& matches) {
        for (std::size_t index = editor.decorations().size(); index-- > 0;) {
            const auto& decoration = editor.decorations()[index];
            if (isNear(decoration.position) && matches(decoration) && editor.selectDecoration(index))
                changed |= editor.deleteSelectedDecoration();
        }
    };
    if (fences) {
        eraseNearby([&](const Puzzle::Decoration& decoration) {
            return TileDecorations::isFenceSlats(decoration.model) &&
                TileDecorations::isGroundFence(TileDecorations::brushForModel(decoration.model)->style) == ground;
        });
        // And the posts that no section is left at.
        eraseNearby([&](const Puzzle::Decoration& post) {
            return TileDecorations::isFencePost(post.model) &&
                std::ranges::none_of(editor.decorations(),
                    [&](const Puzzle::Decoration& section) { return endsAt(section, post); });
        });
    } else {
        eraseNearby([](const Puzzle::Decoration& decoration) {
            return TileDecorations::isTileDecoration(decoration.model) &&
                !TileDecorations::isFenceSlats(decoration.model) &&
                !TileDecorations::isFencePost(decoration.model);
        });
    }
    editor.clearDecorationSelection();
    editor.setTileDecorationBrush(brush, true);
    if (tool_ == Tool::Erase) editor.cancelDecorationPlacement();
    if (!changed) status_ = tr(MakerText::NoTileDecorationsToEraseHere);
    return changed;
}

} // namespace sokoban
