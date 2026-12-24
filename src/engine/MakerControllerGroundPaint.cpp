#include "engine/EditorInteraction.hpp"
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
    case Command::ToggleBrushOptions:
        groundBrushOptions_ = !groundBrushOptions_;
        break;
    case Command::EditBrushValue:
        if (action.index < splatBrushFields.size()) {
            openDraftDialog(MakerDraftDialogMode::GroundBrushValue,
                numberText(groundBrush_.*splatBrushFields[action.index].value));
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

bool MakerController::handleGroundBrushKeys(const InputRouter::Frame& input)
{
    if (panel_ != MakerPanel::GroundPaint || !paintingGroundMask_) return false;
    // A stroke that is under way keeps the brush it began with.
    if (EditorInteraction::adjustBrush(groundBrush_, groundTextures_, input.makerEditor)) return true;
    if (input.makerAreaAction == InputAction::MakerSelectArea) {
        groundBrush_.tool = SplatBrush::Tool::Paint;
    } else if (input.makerAreaAction == InputAction::MakerFloodFill) {
        groundBrush_.tool = SplatBrush::Tool::Fill;
    } else {
        return false;
    }
    return true;
}

void MakerController::submitGroundPaintDialog(std::string_view value)
{
    auto& dialog = *draftDialog_;
    if (dialog.mode == MakerDraftDialogMode::GroundBrushValue) {
        const auto& field = splatBrushFields.at(dialog.groundField);
        const auto number =
            readNumber(value, field.minimum, field.maximum, dialog.error);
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
    const auto& keys = frame.input.makerEditor;
    const auto load = [this](std::string_view texture) { return host_.loadGroundMask(texture); };
    // Does what a press does. False if a drag goes on with it.
    const auto press = [&](Vec2 point) {
        if (keys.pickModifier) {
            if (const auto color = maker.groundMaskColorAt(point, load)) groundBrush_.color = *color;
            return true;
        }
        auto brush = groundBrush_;
        if (keys.deleting) brush.color = SplatBrush::Color::Layer0;
        const bool fills = brush.tool == SplatBrush::Tool::Fill;
        const auto from = keys.lineConstraint && !fills ? maker.lastGroundMaskPoint() : std::nullopt;
        if (maker.beginGroundMaskStroke(from.value_or(point), brush, load) && from)
            (void)maker.continueGroundMaskStroke(point);
        return fills;
    };
    if (frame.cursorCell && frame.input.makerBoard.activatePressed) {
        if (frame.groundPoint) (void)press(xy(*frame.groundPoint));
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
        const auto pressedAt = ui_.mousePressPosition();
        if (pressedAt) {
            clearBoardCursor();
            groundDrag_.emplace();
        }
        if (!groundDrag_) groundDrag_.emplace();
        auto& state = *groundDrag_;
        const auto begin = [&](Vec2 point) {
            state.anchor = point;
            state.done = press(point);
        };
        if (pressedAt && *pressedAt != *drag) {
            if (const auto start = pick(*pressedAt)) begin(*start);
        }
        auto point = pick(*drag);
        if (!state.done && maker.groundMaskStrokeActive()) {
            if (point && keys.lineConstraint && state.anchor) {
                const Vec2 moved = *point - *state.anchor;
                if (!state.alongX && lengthSquared(moved) > 0.01f)
                    state.alongX = std::abs(moved.x) >= std::abs(moved.y);
                if (state.alongX.value_or(true))
                    point->y = state.anchor->y;
                else
                    point->x = state.anchor->x;
            }
            (void)maker.continueGroundMaskStroke(point);
        } else if (!state.done && point) {
            begin(*point);
        }
    }
    if (!drag || !ui_.mouseDown()) {
        groundDrag_.reset();
        maker.endStroke();
    }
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

// The outline of the mask brush, and how far in it paints at full strength.
void MakerController::drawGroundBrush(const WorkspaceFrame& frame)
{
    const Vec3 center = *frame.groundPoint;
    const auto& keys = frame.input.makerEditor;
    const auto drawRing = [&](float reach, float opacity, const SplatBrush& brush) {
        constexpr std::size_t segments = 48;
        std::array<std::optional<Vec2>, segments> points;
        for (std::size_t i = 0; i < segments; ++i) {
            const Vec2 rim = EditorInteraction::brushRim(brush, i, segments) * reach;
            points[i] = host_.projectToScene(center + Vec3 { rim.x, rim.y, 0.0f }, frame.scene);
        }
        // Dark under light, to stand out on snow as much as on soil.
        for (const auto& [color, width] : { std::pair { Vec4 { 0.0f, 0.0f, 0.0f, opacity * 0.55f }, 3.5f },
                 std::pair { Vec4 { 1.0f, 1.0f, 1.0f, opacity }, 1.5f } }) {
            for (std::size_t i = 0; i < segments; ++i) {
                const auto& from = points[i];
                const auto& to = points[(i + 1) % segments];
                if (from && to) ui_.line(*from, *to, color, width * frame.scale);
            }
        }
    };
    const auto& brush = groundBrush_;
    ui_.pushClip(frame.scene);
    if (keys.pickModifier || brush.tool == SplatBrush::Tool::Fill) {
        // These act on one point.
        drawRing(1.0f, 0.95f, { .radiusTiles = 0.1f });
    } else {
        drawRing(1.0f, 0.85f, brush);
        if (brush.hardness > 0.0f && brush.hardness < 1.0f)
            drawRing(brush.hardness, 0.25f + brush.opacity * 0.4f, brush);
        // Where scattered dabs can land.
        if (brush.scatter > 0.0f)
            drawRing(1.0f + brush.scatter, 0.3f, { .radiusTiles = brush.radiusTiles });
    }
    ui_.popClip();
}

} // namespace sokoban
