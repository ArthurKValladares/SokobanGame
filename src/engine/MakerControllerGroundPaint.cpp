#include "engine/MakerController.hpp"
#include "engine/text/MakerText.hpp"

#include <array>
#include <charconv>
#include <cmath>

namespace sokoban {
namespace {

constexpr std::array textureFields {
    &Puzzle::GroundSplat::base, &Puzzle::GroundSplat::detail,
    &Puzzle::GroundSplat::texture2, &Puzzle::GroundSplat::texture3, &Puzzle::GroundSplat::mask,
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

std::string brushNumber(float value)
{
    char buffer[32];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return {buffer, result.ptr};
}

} // namespace

void MakerController::handleGroundPaintAction(const MakerGroundPaintAction& action)
{
    using Command = MakerGroundPaintAction::Command;
    auto& maker = *session_;
    maker.endStroke();
    const auto& editor = maker.editor();
    const auto* map = editor.selectedGroundSplat();
    const auto index = map ? static_cast<std::size_t>(map - editor.groundSplats().data()) : 0;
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
            host_.blurTextInput();
            ui_.cancelPointerInteraction();
            colorPicker_.open(map->color, tr(MakerText::AssignmentColor));
            colorDialog_ = ColorDialog { .groundMap = index, .initial = map->color };
        }
        break;
    case Command::NextRock:
        if (map) {
            auto edited = *map;
            edited.body = groundBodySets[
                (static_cast<std::size_t>(map->body) + 1) % groundBodySets.size()];
            (void)maker.updateGroundSplat(index, edited);
        }
        break;
    case Command::EditRockColor:
        if (map) {
            host_.blurTextInput();
            ui_.cancelPointerInteraction();
            colorPicker_.open(map->rockColor, tr(MakerText::RockColor));
            colorDialog_ = ColorDialog { .groundMap = index, .groundRock = true, .initial = map->rockColor };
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
                brushNumber(groundBrush_.*brushFields[action.index].value));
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
        float number = 0.0f;
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
        if (error != std::errc{} || end != value.data() + value.size() || !std::isfinite(number) ||
            number < field.min || number > field.max) {
            dialog.error =
                trf(MakerText::EnterValueRange,
                    { { "minimum", brushNumber(field.min) },
                      { "maximum", brushNumber(field.max) } });
            return;
        }
        groundBrush_.*field.value = number;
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
        const auto texture = assetManifest_.findTextureIdByName(value);
        if (texture.isNone()) {
            dialog.error = tr(MakerText::ChooseATextureFromTheList);
            return;
        }
        edited.*textureFields.at(dialog.groundField) = value;
        if (dialog.groundField == 4) {
            if (!GroundBlendMask::supportsBoardDimensions(editor.documentWidth(), editor.documentHeight())) {
                dialog.error = tr(MakerText::ThisBoardExceedsTheBlendMask);
                return;
            }
            try {
                const auto image = host_.loadGroundMask(value);
                auto canvas = image ? SplatCanvas::fromImage(*image) : std::nullopt;
                if (!canvas) {
                    dialog.error = tr(MakerText::CouldNotReadTheSelectedBlend);
                    return;
                }
                (void)canvas->resizeToBoard(editor.documentWidth(), editor.documentHeight());
                edited.paintedMask = GroundBlendMask::fromImage(canvas->toImage());
            } catch (const std::exception& error) {
                dialog.error = error.what();
                return;
            }
        }
    }
    const auto index = static_cast<std::size_t>(selected - editor.groundSplats().data());
    if (edited == *selected || session_->updateGroundSplat(index, edited))
        closeDraftDialog();
    else
        dialog.error = session_->status();
}

void MakerController::saveWorkingDraft()
{
    auto& maker = *session_;
    maker.endStroke();
    if (campaign_ && maker.overworld()) {
        if (maker.saveDraft(draftStore_, "Overworld", true, &moodLibrary_) ==
            MakerSession::SaveDraftResult::Saved)
            updateAutosave(maker, true);
        return;
    }
    openDraftDialog(MakerDraftDialogMode::Save, maker.draftName());
}

} // namespace sokoban
