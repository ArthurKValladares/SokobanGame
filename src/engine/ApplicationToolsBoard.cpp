// The pointer over the board of the puzzle editor: painting, erasing, picking,
// moving, the gizmo, and what is drawn over the board for them.

#include "engine/ApplicationTools.hpp"

#include "engine/EditorCursorArt.hpp"
#include "engine/EditorInteraction.hpp"
#include "engine/EditorParts.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Log.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace sokoban {
namespace {

using Tool = PuzzleEditor::Tool;

bool selectedDecorationMatchesTool(const PuzzleEditor& editor)
{
    const auto* selected = editor.selectedDecoration();
    return selected && editor.decorationToolActive() && editor.decorationEditable(*selected) &&
        TileDecorations::isTileDecoration(selected->model) == (editor.tool() == Tool::TileDecorations);
}

SDL_Cursor* createEditorCursor(const editorCursorArt::Image& image)
{
    SDL_Surface* surface =
        SDL_CreateSurface(editorCursorArt::size, editorCursorArt::size, SDL_PIXELFORMAT_RGBA32);
    if (!surface) return nullptr;
    constexpr std::size_t rowBytes = std::size_t { editorCursorArt::size } * 4;
    auto* pixels = static_cast<std::uint8_t*>(surface->pixels);
    for (std::size_t row = 0; row < editorCursorArt::size; ++row) {
        std::copy_n(image.rgba.data() + row * rowBytes, rowBytes, pixels + row * static_cast<std::size_t>(surface->pitch));
    }
    SDL_Cursor* cursor = SDL_CreateColorCursor(surface, image.hotspotX, image.hotspotY);
    SDL_DestroySurface(surface);
    return cursor;
}

void destroyCursor(SDL_Cursor*& cursor)
{
    if (cursor) SDL_DestroyCursor(cursor);
    cursor = nullptr;
}

ImVec2 toImVec2(Vec2 point) { return { point.x, point.y }; }

// Where things over the board are drawn: above its viewport among the docked
// tools, or behind the tools when the game has the whole window.
ImDrawList& boardDrawList(const VulkanRenderer& renderer)
{
    return renderer.hasGameViewportDisplay() ? *ImGui::GetForegroundDrawList()
                                             : *ImGui::GetBackgroundDrawList();
}

EditorInteraction::ProjectToPixels projection(
    const VulkanRenderer& renderer, const VulkanRenderer::PreparedFrame& frame)
{
    return [&](Vec3 world) { return renderer.projectToPixels(frame, world); };
}

} // namespace

void ApplicationTools::updateEditorCursor(bool editorActive)
{
    const EditorCursor wanted = editorActive ? wantedEditorCursor_ : EditorCursor::Default;
    SDL_Cursor* cursor = nullptr;
    if (wanted == EditorCursor::Eyedropper) {
        if (!eyedropperCursor_) eyedropperCursor_ = createEditorCursor(editorCursorArt::eyedropper());
        cursor = eyedropperCursor_;
    } else if (wanted == EditorCursor::Brush) {
        const auto* ground =
            puzzleEditor.groundAssignmentPainting() ? puzzleEditor.selectedGroundSplat() : nullptr;
        const Vec3 paint = ground ? ground->color : puzzleEditor.activeLinkColor();
        if (brushCursor_ && !linkColors::same(paint, brushCursorColor_)) {
            if (shownEditorCursor_ == EditorCursor::Brush) {
                SDL_SetCursor(SDL_GetDefaultCursor());
                shownEditorCursor_ = EditorCursor::Default;
            }
            destroyCursor(brushCursor_);
        }
        if (!brushCursor_) {
            brushCursor_ = createEditorCursor(editorCursorArt::brush(paint));
            brushCursorColor_ = paint;
        }
        cursor = brushCursor_;
    }
    if (wanted == shownEditorCursor_) return;
    // Dear ImGui's backend only sets the cursor when the one it wants
    // changes, and over the board it wants the arrow throughout, so it leaves
    // ours alone; leaving a tool cursor restores the arrow ourselves.
    SDL_SetCursor(cursor ? cursor : SDL_GetDefaultCursor());
    shownEditorCursor_ = cursor ? wanted : EditorCursor::Default;
}

void ApplicationTools::shutdownEditorCursors()
{
    if (shownEditorCursor_ != EditorCursor::Default) {
        SDL_SetCursor(SDL_GetDefaultCursor());
        shownEditorCursor_ = EditorCursor::Default;
    }
    destroyCursor(eyedropperCursor_);
    destroyCursor(brushCursor_);
}

std::optional<DecorationGizmo::Geometry> ApplicationTools::gizmoGeometry(
    const VulkanRenderer::PreparedFrame& frame) const
{
    if (!selectedDecorationMatchesTool(puzzleEditor)) return std::nullopt;
    return EditorInteraction::decorationGizmoGeometry(*puzzleEditor.selectedDecoration(),
        projection(renderer_, frame), decorationGizmo.mode() == DecorationGizmo::Mode::Rotate);
}

void ApplicationTools::drawBrushPreview(const VulkanRenderer::PreparedFrame* shownFrame) const
{
    if (!splatPainter.active() || !brushPoint_ || !shownFrame) return;
    const SplatCanvas::Brush& brush = splatPainter.brush();
    const auto preview =
        EditorInteraction::brushPreview(brush, *brushPoint_, projection(renderer_, *shownFrame));
    if (!preview) return;

    // Without their alpha.
    constexpr std::array<ImU32, SplatCanvas::layerCount> layerTints {
        IM_COL32(240, 100, 100, 0), IM_COL32(110, 225, 120, 0),
        IM_COL32(115, 155, 255, 0), IM_COL32(235, 190, 245, 0),
    };
    const ImU32 tint = layerTints[std::min(static_cast<std::size_t>(brush.color), layerTints.size() - 1)];
    ImDrawList& drawList = boardDrawList(renderer_);
    constexpr std::size_t indexLimit = std::numeric_limits<ImDrawIdx>::max();
    if (drawList._VtxCurrentIdx + preview->vertices.size() > indexLimit) return;

    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const auto base = static_cast<ImDrawIdx>(drawList._VtxCurrentIdx);
    const auto indices = EditorInteraction::BrushPreview::indices();
    drawList.PrimReserve(static_cast<int>(indices.size()), static_cast<int>(preview->vertices.size()));
    for (const EditorInteraction::BrushVertex& vertex : preview->vertices) {
        const auto alpha = static_cast<ImU32>(std::lround(vertex.opacity * 255.0f));
        drawList.PrimWriteVtx(toImVec2(vertex.position), uv, tint | (alpha << IM_COL32_A_SHIFT));
    }
    for (const auto index : indices) drawList.PrimWriteIdx(static_cast<ImDrawIdx>(base + index));

    // The draw list's own path keeps its storage between frames.
    for (const auto& vertex : preview->rim()) drawList.PathLineTo(toImVec2(vertex.position));
    drawList.PathStroke(tint | (150u << IM_COL32_A_SHIFT), ImDrawFlags_Closed, 1.5f);
}

void ApplicationTools::drawDecorationGizmo(const VulkanRenderer::PreparedFrame* shownFrame, Vec2 pointer,
    Vec2 windowSize, Vec2 pixelSize, bool pointerCaptured) const
{
    if (!shownFrame || !puzzleEditor.editingDocument()) return;
    const auto geometry = gizmoGeometry(*shownFrame);
    if (!geometry) return;

    const auto hovered = pointerCaptured ? std::nullopt : decorationGizmo.hoveredAxis(
        *geometry, EditorInteraction::pointerPixels(pointer, windowSize, pixelSize));
    constexpr std::array<ImU32, 3> axisColors {
        IM_COL32(235, 75, 72, 255), IM_COL32(80, 210, 105, 255), IM_COL32(72, 135, 245, 255),
    };
    ImDrawList& drawList = boardDrawList(renderer_);
    // A line with a dark edge.
    const auto line = [&](Vec2 from, Vec2 to, ImU32 color, float width, ImU32 edge, float edgeWidth) {
        drawList.AddLine(toImVec2(from), toImVec2(to), edge, edgeWidth);
        drawList.AddLine(toImVec2(from), toImVec2(to), color, width);
    };
    for (const DecorationGizmo::Axis axis : DecorationGizmo::axes) {
        const auto index = static_cast<std::size_t>(axis);
        const bool lit = decorationGizmo.activeAxis() == axis || hovered == axis;
        const ImU32 color = lit ? IM_COL32(255, 226, 92, 255) : axisColors[index];
        if (decorationGizmo.mode() == DecorationGizmo::Mode::Rotate) {
            const DecorationGizmo::Ring& ring = geometry->rings[index];
            for (std::size_t point = 1; point < ring.size(); ++point) {
                line(ring[point - 1], ring[point], color, 2.8f, IM_COL32(20, 24, 30, 210), 5.5f);
            }
            continue;
        }
        const auto& [start, end, worldLength] = geometry->axes[index];
        line(start, end, color, 3.5f, IM_COL32(20, 24, 30, 220), 6.5f);
        if (decorationGizmo.mode() == DecorationGizmo::Mode::Translate) {
            const Vec2 direction = (end - start) / std::max(distance(start, end), 1.0f);
            const Vec2 side = Vec2 { -direction.y, direction.x } * 6.0f;
            const Vec2 base = end - direction * 13.0f;
            drawList.AddTriangleFilled(toImVec2(end), toImVec2(base + side), toImVec2(base - side), color);
        } else {
            constexpr Vec2 half { 5.5f, 5.5f };
            drawList.AddRectFilled(toImVec2(end - half), toImVec2(end + half), color, 1.0f);
        }
    }
}

void ApplicationTools::drawSelectorLabels(const VulkanRenderer::PreparedFrame* shownFrame)
{
    if (!shownFrame || !puzzleEditor.editingDocument() || !puzzleEditor.editingOverworld()) return;
    const auto& puzzles = puzzleEditor.puzzleBrowserSnapshot();
    const auto project = projection(renderer_, *shownFrame);
    ImDrawList& drawList = boardDrawList(renderer_);
    std::string& label = selectorLabelText_;
    for (const Puzzle::PuzzleSelector& selector : puzzleEditor.selectors()) {
        const auto anchor = EditorInteraction::selectorLabelAnchor(selector, project);
        if (!anchor) continue;
        label = "Selector ";
        label += std::to_string(selector.id);
        label += ": ";
        PuzzleEditor::appendSelectorTargetLabel(label, selector, puzzles);
        const ImVec2 size = ImGui::CalcTextSize(label.c_str());
        const Vec2 from = *anchor - Vec2 { size.x, size.y } * 0.5f;
        const Vec2 to = from + Vec2 { size.x, size.y };
        constexpr Vec2 margin { 4.0f, 2.0f };
        drawList.AddRectFilled(
            toImVec2(from - margin), toImVec2(to + margin), IM_COL32(16, 20, 26, 205), 3.0f);
        drawList.AddText(toImVec2(from), IM_COL32(245, 247, 250, 255), label.c_str());
    }
}

void ApplicationTools::endGizmoDrag(bool commit)
{
    if (!decorationGizmo.dragging()) return;
    decorationGizmo.endDrag();
    (void)puzzleEditor.endSelectedDecorationTransform(commit);
}

void ApplicationTools::endLinkColorStroke()
{
    if (!linkColorLast_) return;
    (void)puzzleEditor.endStroke();
    linkColorLast_.reset();
}

// Where the pointer is on the last frame, if that shows the open document at
// the size it still has.
std::optional<Vec2> ApplicationTools::boardPointer(const InputRouter::EditorInput& input,
    const VulkanRenderer::PreparedFrame* shownFrame, Vec2 windowSize, Vec2 pixelSize) const
{
    const uint32_t width = puzzleEditor.documentWidth();
    const uint32_t height = puzzleEditor.documentHeight();
    if (!shownFrame || width == 0 || height == 0 ||
        shownFrame->boardWidth != width || shownFrame->boardHeight != height ||
        windowSize.x <= 0.0f || windowSize.y <= 0.0f || pixelSize.x <= 0.0f || pixelSize.y <= 0.0f) {
        return std::nullopt;
    }
    return EditorInteraction::pointerPixels(input.pointerPosition, windowSize, pixelSize);
}

// Ground painting ends when another document is opened, or when the screens
// round the painted one are moved. False when its paint could not be saved.
bool ApplicationTools::closeStalePainting()
{
    if (!splatPainter.active()) return true;
    const bool layoutChanged = paintedLayout_ &&
        (!overworldMapEditor.loaded() || !matchingOverworldEditorRoot() ||
            *paintedLayout_ != overworldMapEditor.layout());
    if (splatPainter.documentPath() == puzzleEditor.loadedDocumentPath() && !layoutChanged) return true;
    splatPainter.endStroke();
    uploadPaint();
    if (!closeSavedGroundPainting()) return false;
    paintedScreens_.clear();
    paintedLayout_.reset();
    if (layoutChanged) {
        log::info(log::Category::Assets)
            << "Overworld layout changed; saved the blend masks and stopped painting. "
               "Open Paint Blend Mask to use the new layout.";
    }
    return true;
}

void ApplicationTools::updateEditorInteraction(const InputRouter::EditorInput& input,
    const VulkanRenderer::PreparedFrame* shownFrame, Vec2 windowSize, Vec2 pixelSize)
{
    wantedEditorCursor_ = EditorCursor::Default;
    hoverCell.reset();
    pickedCell.reset();
    hoverDecoration.reset();
    brushPoint_.reset();
    if (!closeStalePainting()) return;
    if (tileStroke_ && !input.primaryDown) {
        (void)puzzleEditor.endStroke();
        tileStroke_.reset();
    }
    if (!input.primaryDown || !input.paintLinkColorModifier) endLinkColorStroke();
    if (!input.moving) puzzleEditor.cancelMove();
    if (input.undoPressed || input.redoPressed) {
        undoOrRedo(input.undoPressed);
        return;
    }
    handleEditorShortcuts(input);
    // A tab switch can happen while a gizmo owns the pointer. Stop its
    // transform before the hidden decoration can consume another drag update.
    if (!selectedDecorationMatchesTool(puzzleEditor) || !puzzleEditor.transformingSelectedDecoration()) {
        endGizmoDrag(false);
    }
    if (input.pointerCaptured) {
        if (tileStroke_) tileStroke_->resumeWithoutLine = true;
        splatPainter.endStroke();
        if (!input.primaryDown) endGizmoDrag(true);
        return;
    }
    // The eyedropper and the link-color brush take over the pointer while
    // their key is held, whatever the tool or other held keys: no placing,
    // deleting, moving, decoration or ground editing, and no preview of any
    // of those.
    if (input.pickModifier || input.paintLinkColorModifier) {
        updateHeldTool(input, shownFrame, windowSize, pixelSize);
        return;
    }
    if (puzzleEditor.decorationToolActive() && input.secondaryPressed && puzzleEditor.selectedDecoration()) {
        endGizmoDrag(false);
        puzzleEditor.clearDecorationSelection();
        return;
    }
    const auto pointer = boardPointer(input, shownFrame, windowSize, pixelSize);
    if (!pointer || updateGroundPainting(input, *shownFrame, *pointer)) return;
    if (puzzleEditor.decorationToolActive() && updateDecorationEditing(input, *shownFrame, *pointer)) return;
    if (const auto picked = renderer_.pickIsoGridCell(*shownFrame, *pointer)) {
        updateCell(input, *picked);
    } else if (tileStroke_) {
        tileStroke_->resumeWithoutLine = true;
    } else if (input.primaryPressed && puzzleEditor.decorationToolActive()) {
        puzzleEditor.clearDecorationSelection();
    } else if (input.primaryPressed && puzzleEditor.tool() == Tool::Selectors) {
        puzzleEditor.clearSelectorSelection();
    }
}

void ApplicationTools::undoOrRedo(bool undo)
{
    endGizmoDrag(false);
    interruptTileStroke();
    endLinkColorStroke();
    groundAssignmentLast_.reset();
    if (!splatPainter.active()) {
        (void)(undo ? puzzleEditor.tryUndoEdit() : puzzleEditor.tryRedoEdit());
    } else {
        (void)(undo ? splatPainter.undo() : splatPainter.redo());
        uploadPaint();
    }
}

void ApplicationTools::handleEditorShortcuts(const InputRouter::EditorInput& input)
{
    if (input.savePressed) {
        interruptTileStroke();
        if (splatPainter.active() && !splatPainter.save()) return;
        if (puzzleEditor.saveLoadedDocument().sourceSaved()) {
            puzzleEditorDebugUi.syncDocumentPath(puzzleEditor);
        }
    }
    // These keys are the brush's while it paints a blend mask.
    if (splatPainter.active() &&
        EditorInteraction::adjustBrush(splatPainter.brush(), brushTextures_, input)) return;
    if (input.layerUpPressed) puzzleEditor.stepActiveLayer(1);
    if (input.layerDownPressed) puzzleEditor.stepActiveLayer(-1);
    if (input.cycleToolPressed) {
        endGizmoDrag(false);
        interruptTileStroke();
        puzzleEditor.cycleTool();
    }
    if (input.recentTileSlot) (void)puzzleEditor.selectRecentTile(*input.recentTileSlot);
    if (input.toggleLayerLockPressed) puzzleEditor.toggleLayerLock();
    if (input.rotateTilePressed && puzzleEditor.tool() == Tool::Tiles) {
        interruptTileStroke();
        puzzleEditor.rotateSelectedTile();
    }
    if (input.rotateTileDecorationPressed && puzzleEditor.tool() == Tool::TileDecorations &&
        puzzleEditor.placingDecoration()) {
        puzzleEditor.rotateTileDecorationBrush();
    }
}

void ApplicationTools::updateHeldTool(const InputRouter::EditorInput& input,
    const VulkanRenderer::PreparedFrame* shownFrame, Vec2 windowSize, Vec2 pixelSize)
{
    // The eyedropper wins when both keys are held.
    const bool eyedropper = input.pickModifier;
    wantedEditorCursor_ = eyedropper ? EditorCursor::Eyedropper : EditorCursor::Brush;

    // Whatever the pointer was doing stops here. A tile drag keeps ignoring
    // the held button until it is released, so letting go of the key
    // mid-drag does not start painting.
    interruptTileStroke();
    splatPainter.endStroke();
    endGizmoDrag(true);
    if (eyedropper) endLinkColorStroke();

    const auto pointer = boardPointer(input, shownFrame, windowSize, pixelSize);
    if (!pointer) return;
    // hoverCell stays empty: neither tool shows a tile preview.
    if (eyedropper && splatPainter.active()) {
        const auto point = input.primaryPressed
            ? renderer_.pickIsoGroundPoint(*shownFrame, *pointer) : std::nullopt;
        if (point) (void)splatPainter.pickColor(xy(*point));
        return;
    }
    pickedCell = renderer_.pickIsoGridCell(*shownFrame, *pointer);
    if (!pickedCell) return;
    if (eyedropper) {
        if (input.primaryPressed) (void)puzzleEditor.pickTile(*pickedCell);
        return;
    }
    if (input.primaryPressed) {
        (void)puzzleEditor.endStroke();
        (void)puzzleEditor.beginStroke();
    } else if (!linkColorLast_ || *linkColorLast_ == xy(*pickedCell)) {
        // Each tile once per drag; the drag is one undo step.
        return;
    }
    (void)puzzleEditor.paintLinkColorAt(*pickedCell);
    linkColorLast_ = xy(*pickedCell);
}

void ApplicationTools::updateCell(const InputRouter::EditorInput& input, GridPosition3 picked)
{
    const bool decorations = puzzleEditor.decorationToolActive();
    const bool selectors = puzzleEditor.tool() == Tool::Selectors;
    const bool deleting = input.deleting && !decorations;
    pickedCell = picked;
    const GridPosition3 target =
        input.moving ? puzzleEditor.resolveMoveTarget(picked) :
        selectors    ? puzzleEditor.resolveSelectorTarget(picked) :
        puzzleEditor.resolveEditTarget(picked, deleting, input.replaceLayer && !decorations);
    hoverCell = target;
    if (!input.primaryPressed) {
        if (tileStroke_ && !input.moving && !decorations && !selectors) continueTileStroke(input, picked);
    } else if (input.moving) {
        (void)(puzzleEditor.pendingMove() ? puzzleEditor.moveObject(target) : puzzleEditor.beginMove(target));
    } else if (decorations) {
        (void)puzzleEditor.placeDecoration(target);
    } else if (selectors) {
        pressSelector(target, deleting);
    } else {
        beginTileStroke(input, target, deleting);
    }
}

void ApplicationTools::pressSelector(GridPosition3 cell, bool deleting)
{
    if (const auto index = editorParts::indexAt(puzzleEditor.selectors(), cell)) {
        (void)puzzleEditor.selectSelector(*index);
        if (deleting) (void)puzzleEditor.deleteSelectedSelector();
    } else if (!deleting) {
        (void)puzzleEditor.placeSelector(cell);
    }
}

void ApplicationTools::interruptTileStroke()
{
    if (!tileStroke_) return;
    (void)puzzleEditor.endStroke();
    tileStroke_->blocked = true;
}

void ApplicationTools::beginTileStroke(
    const InputRouter::EditorInput& input, GridPosition3 target, bool deleting)
{
    (void)puzzleEditor.endStroke();
    (void)puzzleEditor.beginStroke();
    const uint32_t width = puzzleEditor.documentWidth();
    const uint32_t height = puzzleEditor.documentHeight();
    (void)(deleting ? puzzleEditor.eraseCell(target) : puzzleEditor.paintCell(target));
    tileStroke_ = TileStroke {
        .deleting = deleting,
        .replaceLayer = input.replaceLayer,
        .anchor = xy(target),
        .last = xy(target),
    };
    tileStroke_->visited.emplace(target.x, target.y);
    if (puzzleEditor.documentWidth() != width || puzzleEditor.documentHeight() != height) {
        interruptTileStroke();
    }
}

void ApplicationTools::continueTileStroke(const InputRouter::EditorInput& input, GridPosition3 picked)
{
    TileStroke& stroke = *tileStroke_;
    if (stroke.blocked) return;
    const GridPosition current = input.lineConstraint
        ? EditorInteraction::constrainToAxis(stroke.anchor, xy(picked)) : xy(picked);
    if (current == stroke.last && !stroke.resumeWithoutLine) return;
    const GridPosition from = stroke.resumeWithoutLine ? current : stroke.last;
    stroke.resumeWithoutLine = false;
    stroke.last = current;
    EditorInteraction::forEachOnLine(from, current, [&](GridPosition column) {
        // Only the first cell of a stroke may grow the board.
        if (column.x < 0 || column.y < 0 ||
            column.x >= static_cast<int>(puzzleEditor.documentWidth()) ||
            column.y >= static_cast<int>(puzzleEditor.documentHeight()) ||
            !stroke.visited.emplace(column.x, column.y).second) return;
        const GridPosition3 cell = puzzleEditor.resolveEditTarget(
            { column.x, column.y, picked.z }, stroke.deleting, stroke.replaceLayer);
        (void)(stroke.deleting ? puzzleEditor.eraseCell(cell) : puzzleEditor.paintCell(cell));
    });
}

bool ApplicationTools::updateDecorationEditing(const InputRouter::EditorInput& input,
    const VulkanRenderer::PreparedFrame& frame, Vec2 pointerPixels)
{
    if (input.translateGizmoPressed) decorationGizmo.setMode(DecorationGizmo::Mode::Translate);
    else if (input.rotateGizmoPressed) decorationGizmo.setMode(DecorationGizmo::Mode::Rotate);
    else if (input.scaleGizmoPressed) decorationGizmo.setMode(DecorationGizmo::Mode::Scale);

    const auto& decorations = puzzleEditor.decorations();
    hoverDecoration = renderer_.pickDecoration(frame, pointerPixels);
    if (hoverDecoration && (*hoverDecoration >= decorations.size() ||
            !puzzleEditor.decorationEditable(decorations[*hoverDecoration]))) {
        hoverDecoration.reset();
    }

    if (decorationGizmo.dragging()) {
        if (!input.primaryDown) {
            endGizmoDrag(true);
        } else if (const auto transformed = decorationGizmo.updateDrag(pointerPixels)) {
            (void)puzzleEditor.previewSelectedDecorationTransform(*transformed);
        }
        return true;
    }
    if (!input.primaryPressed) return false;
    const auto geometry = gizmoGeometry(frame);
    if (geometry && decorationGizmo.beginDrag(*geometry, pointerPixels, *puzzleEditor.selectedDecoration())) {
        if (!puzzleEditor.beginSelectedDecorationTransform()) decorationGizmo.endDrag();
        return true;
    }
    if (!hoverDecoration) return false;
    (void)puzzleEditor.selectDecoration(*hoverDecoration);
    return true;
}

void ApplicationTools::updateGroundAssignment(const InputRouter::EditorInput& input,
    const VulkanRenderer::PreparedFrame& frame, Vec2 pointerPixels)
{
    wantedEditorCursor_ = EditorCursor::Brush;
    if (!input.primaryDown) (void)puzzleEditor.endStroke();
    const auto cell = input.primaryDown ? renderer_.pickIsoGridCell(frame, pointerPixels) : std::nullopt;
    if (cell) {
        const bool joined = puzzleEditor.strokeActive() &&
            groundAssignmentLast_ && groundAssignmentLast_->z == cell->z;
        (void)puzzleEditor.beginStroke();
        EditorInteraction::forEachOnLine(xy(joined ? *groundAssignmentLast_ : *cell), xy(*cell),
            [&](GridPosition column) {
                (void)puzzleEditor.paintGroundSplat({ column.x, column.y, cell->z });
            });
    }
    groundAssignmentLast_ = cell;
}

bool ApplicationTools::updateGroundPainting(const InputRouter::EditorInput& input,
    const VulkanRenderer::PreparedFrame& frame, Vec2 pointerPixels)
{
    if (puzzleEditor.groundAssignmentPainting()) {
        updateGroundAssignment(input, frame, pointerPixels);
        return true;
    }
    groundAssignmentLast_.reset();
    if (!splatPainter.active()) return false;
    (void)splatPainter.followBoardResize(puzzleEditor.documentWidth(), puzzleEditor.documentHeight());
    brushPoint_ = renderer_.pickIsoGroundPoint(frame, pointerPixels);
    if (!input.primaryDown) {
        splatPainter.endStroke();
    } else if (brushPoint_) {
        const Vec2 point = xy(*brushPoint_);
        if (splatPainter.strokeInProgress()) {
            (void)splatPainter.paintTo(point);
        } else if (splatPainter.brush().tool != SplatBrush::Tool::Fill) {
            // A line on from the last stroke.
            const auto from = input.lineConstraint && input.primaryPressed
                ? splatPainter.lastStrokeEnd() : std::nullopt;
            (void)splatPainter.beginStroke(from.value_or(point));
            if (from) (void)splatPainter.paintTo(point);
        } else if (input.primaryPressed) {
            (void)splatPainter.beginStroke(point);
        }
    }
    uploadPaint();
    return true;
}

} // namespace sokoban
