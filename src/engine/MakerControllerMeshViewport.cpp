#include "engine/MakerController.hpp"

#include "engine/EditorInteraction.hpp"
#include "engine/RenderFrameParts.hpp"

#include <array>
#include <cmath>

namespace sokoban {
namespace {

bool selectableDecoration(const PuzzleEditor& editor, const Puzzle::Decoration& decoration, MakerPanel panel)
{
    const bool tilePiece = TileDecorations::isTileDecoration(decoration.model);
    return (panel == MakerPanel::MeshDecorations ? !tilePiece : tilePiece) && editor.decorationEditable(decoration);
}

} // namespace

std::optional<std::size_t> MakerController::pickEditableMesh(Vec2 position, UiRect scene)
{
    const auto index = host_.pickMeshDecoration(position, scene);
    const auto& editor = session_->editor();
    if (!index || *index >= editor.decorations().size() ||
        !selectableDecoration(editor, editor.decorations()[*index], panel_)) return std::nullopt;
    return index;
}

void MakerController::drawMeshGizmo(UiRect scene, bool canPick)
{
    meshHandles_.reset();
    const auto& editor = session_->editor();
    const auto* selected = editor.selectedDecoration();
    if (!canPick || !selected || !selectableDecoration(editor, *selected, panel_)) return;

    const auto project = [this, scene](Vec3 point) { return host_.projectToScene(point, scene); };
    meshHandles_ = EditorInteraction::decorationGizmoGeometry(*selected, project,
        meshGizmo_.mode() == DecorationGizmo::Mode::Rotate);
    if (!meshHandles_) return;
    const auto& handles = *meshHandles_;
    ui_.pushClip(scene);
    if (selected->pointLight) {
        if (const auto center = project(renderFrameParts::decorationLightPosition(*selected))) {
            const auto rgb = selected->pointLight->color;
            ui_.line(handles.origin, *center, {1, 1, 1, 0.6f}, 1.0f);
            ui_.rect({*center - Vec2 {5, 5}, {10, 10}}, {0.09f, 0.09f, 0.09f, 1}, 5.0f);
            ui_.rect({*center - Vec2 {3, 3}, {6, 6}}, {rgb.x, rgb.y, rgb.z, 1}, 3.0f);
        }
    }
    constexpr std::array<Vec4, 3> colors {{
        {0.96f, 0.33f, 0.27f, 1}, {0.40f, 0.88f, 0.42f, 1}, {0.34f, 0.65f, 1, 1},
    }};
    const auto highlighted = meshGizmo_.dragging() ? meshGizmo_.activeAxis() :
        ui_.hovered(scene) ? meshGizmo_.hoveredAxis(handles, ui_.mousePosition()) : std::nullopt;
    for (std::size_t i = 0; i < handles.axes.size(); ++i) {
        const bool active = highlighted == static_cast<DecorationGizmo::Axis>(i);
        const Vec4 color = active ? Vec4 {1, 0.88f, 0.42f, 1} : colors[i];
        if (meshGizmo_.mode() == DecorationGizmo::Mode::Rotate) {
            const auto& ring = handles.rings[i];
            for (std::size_t p = 1; p < ring.size(); ++p)
                ui_.line(ring[p - 1], ring[p], color, active ? 3.5f : 2.0f);
        } else {
            const auto& axis = handles.axes[i];
            ui_.line(axis.start, axis.end, color, active ? 4.0f : 2.5f);
            if (meshGizmo_.mode() == DecorationGizmo::Mode::Scale) {
                ui_.rect({axis.end - Vec2 {4, 4}, {8, 8}}, color);
            } else {
                const Vec2 direction = normalize(axis.end - axis.start);
                const Vec2 side {-direction.y, direction.x};
                const Vec2 base = axis.end - direction * 10.0f;
                ui_.line(base + side * 4.0f, axis.end, color, 2.5f);
                ui_.line(base - side * 4.0f, axis.end, color, 2.5f);
            }
        }
    }
    ui_.popClip();
}

void MakerController::finishMeshDrag(bool commit)
{
    if (!meshGizmo_.dragging()) return;
    meshGizmo_.endDrag();
    (void)session_->endSelectedDecorationTransform(commit);
}

void MakerController::handleMeshPointer(UiRect scene, const InputRouter::Frame& input,
    std::optional<GridPosition3> cursorCell, bool canPick)
{
    if (!canPick) return;
    auto& maker = *session_;
    const auto& editor = maker.editor();
    if (cursorCell && input.makerBoard.activatePressed) {
        if (maker.placingMeshDecoration()) {
            if (const auto surface = maker.previewCell(*cursorCell, MakerSession::StrokeMode::Brush))
                (void)maker.placeMeshDecoration(*surface);
        } else {
            const auto& objects = editor.decorations();
            // A column can contain several objects; their individual list
            // entries remain accessible in the inspector.
            for (std::size_t i = objects.size(); i > 0; --i) {
                const auto& object = objects[i - 1];
                if (std::floor(object.position.x) == static_cast<float>(cursorCell->x) &&
                    std::floor(object.position.y) == static_cast<float>(cursorCell->y) &&
                    selectableDecoration(editor, object, panel_)) {
                    (void)maker.selectDecoration(i - 1);
                    break;
                }
            }
        }
        return;
    }
    const auto drag = ui_.dragPosition("maker.mesh", scene);
    if (!drag) {
        finishMeshDrag();
        return;
    }
    if (const auto press = ui_.mousePressPosition()) {
        clearBoardCursor();
        const auto* selected = editor.selectedDecoration();
        if (meshHandles_ && selected && !input.makerEditor.deleting &&
            meshGizmo_.beginDrag(*meshHandles_, *press, *selected)) {
            if (!maker.beginSelectedDecorationTransform()) meshGizmo_.endDrag();
        } else if (const auto hit = pickEditableMesh(*press, scene)) {
            if (maker.selectDecoration(*hit) && input.makerEditor.deleting)
                (void)maker.deleteSelectedDecoration();
        } else if (maker.placingMeshDecoration() && !input.makerEditor.deleting) {
            auto cell = host_.pickCell(*press, scene);
            if (!cell && maker.overworld() && maker.showFullOverworld())
                cell = host_.pickCellOnPlane(*press, scene, static_cast<int>(editor.activeLayer()));
            if (cell) {
                if (const auto surface = maker.previewCell(*cell, MakerSession::StrokeMode::Brush))
                    (void)maker.placeMeshDecoration(*surface);
            }
        } else {
            maker.clearDecorationSelection();
        }
    }
    if (auto edited = meshGizmo_.updateDrag(*drag)) {
        if (meshScaleLocked_ && meshGizmo_.mode() == DecorationGizmo::Mode::Scale &&
            editor.selectedDecoration() && editor.selectedDecoration()->scale != edited->scale) {
            const auto axis = *meshGizmo_.activeAxis();
            const float scale = axis == DecorationGizmo::Axis::X ? edited->scale.x :
                axis == DecorationGizmo::Axis::Y ? edited->scale.y : edited->scale.z;
            edited->scale = {scale, scale, scale};
        }
        (void)maker.previewSelectedDecorationTransform(*edited);
    }
    if (!ui_.mouseDown()) finishMeshDrag();
}

} // namespace sokoban
