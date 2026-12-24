#include "engine/MakerControllerParts.hpp"

#include "engine/text/MakerText.hpp"

#include <array>
#include <cmath>

// The Ground Paint panel and its dialogs, and painting with its brush.
namespace sokoban {

using namespace makerController;

namespace {

constexpr std::array textureFields {
    &Puzzle::GroundSplat::base,     &Puzzle::GroundSplat::detail,
    &Puzzle::GroundSplat::texture2, &Puzzle::GroundSplat::texture3,
    &Puzzle::GroundSplat::mask,
};

struct BrushField {
    float SplatCanvas::Brush::* value;
    float min;
    float max;
};
constexpr std::array brushFields {
    BrushField { &SplatCanvas::Brush::radiusTiles, 0.1f, 64.0f },
    BrushField { &SplatCanvas::Brush::hardness, 0.0f, 1.0f },
    BrushField { &SplatCanvas::Brush::opacity, 0.01f, 1.0f },
};

} // namespace

void MakerController::handleGroundPaintAction(const MakerGroundPaintAction& action)
{
    using Command = MakerGroundPaintAction::Command;
    auto& maker = *session_;
    maker.endStroke();
    const auto& editor = maker.editor();
    const auto* map = editor.selectedGroundSplat();
    const auto index = editor.selectedGroundSplatIndex().value_or(0);
    switch (action.command) {
    case Command::AddMap:
        if (maker.addGroundSplat()) {
            paintingGroundMask_ = false;
            maker.setGroundAssignmentPainting(true);
        }
        break;
    case Command::SelectMap:
        maker.selectGroundSplat(action.index);
        break;
    case Command::RemoveMap:
        if (map) (void)maker.removeGroundSplat(index);
        break;
    case Command::RenameMap:
        if (map) openDraftDialog(MakerDraftDialogMode::RenameGroundMap, map->name);
        break;
    case Command::EditColor:
        if (map) {
            openColorDialog(
                ColorDialog::GroundMap { index },
                map->color,
                tr(MakerText::AssignmentColor));
        }
        break;
    case Command::ChooseTexture:
        if (map && action.index < textureFields.size()) {
            std::string_view name = map->*textureFields[action.index];
            if (name.empty() && action.index == 2) name = groundSplatTexture2Name;
            if (name.empty() && action.index == 3) name = groundSplatTexture3Name;
            openDraftDialog(MakerDraftDialogMode::GroundTexture, name);
            draftDialog_->groundField = action.index;
        }
        break;
    case Command::NewMask:
        if (map) {
            (void)maker.resetGroundMask();
            maker.setGroundAssignmentPainting(false);
            maker.setShowGroundAssignmentColors(false);
            paintingGroundMask_ = true;
        }
        break;
    case Command::ToggleAssignments:
        paintingGroundMask_ = false;
        maker.setGroundAssignmentPainting(!editor.groundAssignmentPainting());
        break;
    case Command::ToggleColors:
        if (!editor.showGroundAssignmentColors()) paintingGroundMask_ = false;
        maker.setShowGroundAssignmentColors(!editor.showGroundAssignmentColors());
        break;
    case Command::ToggleMask:
        maker.setGroundAssignmentPainting(false);
        maker.setShowGroundAssignmentColors(false);
        paintingGroundMask_ = !paintingGroundMask_;
        break;
    case Command::SetBrush:
        groundBrush_ = action.brush;
        break;
    case Command::EditBrushValue:
        if (action.index < brushFields.size()) {
            openDraftDialog(MakerDraftDialogMode::GroundBrushValue,
                numberText(groundBrush_.*brushFields[action.index].value));
            draftDialog_->groundField = action.index;
        }
        break;
    case Command::UndoStroke:
        (void)maker.undo();
        break;
    case Command::SaveMask:
        saveWorkingDraft();
        break;
    }
}

void MakerController::submitGroundPaintDialog(std::string_view value)
{
    auto& dialog = *draftDialog_;
    if (dialog.mode == MakerDraftDialogMode::GroundBrushValue) {
        const auto& field = brushFields.at(dialog.groundField);
        const auto number =
            readNumber(value, field.min, field.max, dialog.error);
        if (!number) return;
        groundBrush_.*field.value = *number;
        closeDraftDialog();
        return;
    }
    const auto& editor = session_->editor();
    const auto* selected = editor.selectedGroundSplat();
    if (!selected) {
        dialog.error = tr(MakerText::SelectAGroundMapFirst);
        return;
    }
    auto edited = *selected;
    if (dialog.mode == MakerDraftDialogMode::RenameGroundMap) {
        edited.name = value;
    } else {
        if (assetManifest_.findTextureIdByName(value).isNone()) {
            dialog.error = tr(MakerText::ChooseATextureFromTheList);
            return;
        }
        const auto field = textureFields.at(dialog.groundField);
        edited.*field = value;
        if (field == &Puzzle::GroundSplat::mask) {
            if (const auto problem = readGroundMask(value, edited)) {
                dialog.error = *problem;
                return;
            }
        }
    }
    finishDraftDialog(
        edited == *selected ||
        session_->updateGroundSplat(
            *editor.selectedGroundSplatIndex(), edited));
}

// Starts painting a map from the blend mask in a texture, or says why it
// cannot.
std::optional<std::string_view> MakerController::readGroundMask(
    std::string_view texture,
    Puzzle::GroundSplat& map)
{
    const auto& editor = session_->editor();
    const uint32_t width = editor.documentWidth();
    const uint32_t height = editor.documentHeight();
    if (!GroundBlendMask::supportsBoardDimensions(width, height))
        return tr(MakerText::ThisBoardExceedsTheBlendMask);
    const auto image = host_.loadGroundMask(texture);
    auto canvas = image ? SplatCanvas::fromImage(*image) : std::nullopt;
    if (!canvas) return tr(MakerText::CouldNotReadTheSelectedBlend);
    (void)canvas->resizeToBoard(width, height);
    map.paintedMask = GroundBlendMask::fromImage(canvas->toImage());
    return std::nullopt;
}

void MakerController::handleGroundPaintPointer(WorkspaceFrame& frame)
{
    if (paintingGroundMask_)
        paintGroundMask(frame);
    else if (session_->editor().groundAssignmentPainting())
        paintGroundAssignment(frame);
}

void MakerController::paintGroundMask(const WorkspaceFrame& frame)
{
    auto& maker = *session_;
    const auto begin = [&](Vec2 point) {
        (void)maker.beginGroundMaskStroke(
            point, groundBrush_, [this](std::string_view texture) {
                return host_.loadGroundMask(texture);
            });
    };
    if (frame.cursorCell && frame.input.makerBoard.activatePressed) {
        if (frame.groundPoint) begin(xy(*frame.groundPoint));
        maker.endStroke();
        return;
    }
    const auto pick = [&](Vec2 position) -> std::optional<Vec2> {
        // The point under the pointer has been picked for the brush's ring.
        const auto hit = position == ui_.mousePosition() && !frame.cursorCell
            ? frame.groundPoint
            : host_.pickGroundPoint(position, frame.scene);
        return hit ? std::optional { xy(*hit) } : std::nullopt;
    };
    const auto drag = ui_.dragPosition("maker.ground", frame.scene);
    if (drag && frame.canPick) {
        const auto press = ui_.mousePressPosition();
        if (press) clearBoardCursor();
        if (press && *press != *drag) {
            if (const auto start = pick(*press)) begin(*start);
        }
        const auto point = pick(*drag);
        if (maker.groundMaskStrokeActive())
            (void)maker.continueGroundMaskStroke(point);
        else if (point)
            begin(*point);
    }
    if (!drag || !ui_.mouseDown()) maker.endStroke();
}

void MakerController::paintGroundAssignment(const WorkspaceFrame& frame)
{
    auto& maker = *session_;
    const auto begin = [&](GridPosition3 cell) {
        (void)maker.beginStroke(cell, MakerSession::StrokeMode::Brush);
    };
    if (frame.cursorCell && frame.input.makerBoard.activatePressed) {
        begin(*frame.cursorCell);
        maker.endStroke();
        return;
    }
    const auto drag = ui_.dragPosition("maker.ground", frame.scene);
    if (drag && frame.canPick) {
        const auto press = ui_.mousePressPosition();
        if (press) clearBoardCursor();
        if (press && *press != *drag) {
            if (const auto start = pickBoardCell(frame, *press)) begin(*start);
        }
        const auto cell = pickBoardCell(frame, *drag);
        if (maker.strokeActive()) {
            (void)maker.continueStroke(
                cell, frame.input.makerEditor.lineConstraint);
        } else if (cell) {
            begin(*cell);
        }
    }
    if (!drag || !ui_.mouseDown()) maker.endStroke();
}

// The reach of the mask brush, and how far in it paints at full strength.
void MakerController::drawGroundBrush(UiRect scene, Vec3 center, float scale)
{
    const auto drawRing = [&](float radius, float opacity) {
        constexpr int segments = 40;
        constexpr float step = twoPi / segments;
        std::optional<Vec2> previous;
        for (int i = 0; i <= segments; ++i) {
            const float angle = step * static_cast<float>(i);
            const auto point = host_.projectToScene(
                { center.x + std::cos(angle) * radius,
                  center.y + std::sin(angle) * radius,
                  center.z },
                scene);
            if (previous && point) {
                ui_.line(
                    *previous,
                    *point,
                    { 1.0f, 1.0f, 1.0f, opacity },
                    1.5f * scale);
            }
            previous = point;
        }
    };
    const auto& brush = groundBrush_;
    ui_.pushClip(scene);
    drawRing(brush.radiusTiles, 0.85f);
    if (brush.hardness > 0.0f && brush.hardness < 1.0f)
        drawRing(brush.radiusTiles * brush.hardness, 0.25f + brush.opacity * 0.4f);
    ui_.popClip();
}

} // namespace sokoban
