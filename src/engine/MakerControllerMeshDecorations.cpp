#include "engine/MakerControllerParts.hpp"

#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <cmath>

// The Mesh Decorations panel and its dialogs.
namespace sokoban {

using namespace makerController;

void MakerController::populateMeshModels(DraftDialog& dialog)
{
    for (const auto& model : assetManifest_.models()) {
        if (!TileDecorations::isTileDecoration(model.name))
            dialog.names.push_back(model.name);
    }
    std::ranges::sort(dialog.names);
    for (const auto& path : host_.unregisteredDecorationMeshes()) {
        auto label = trf(
            MakerText::AddToManifest, { { "path", path.generic_string() } });
        dialog.sourceMeshes.emplace(label, path);
        dialog.names.push_back(std::move(label));
    }
}

void MakerController::handleMeshDecorationAction(const MakerMeshDecorationAction& action)
{
    using Command = MakerMeshDecorationAction::Command;
    auto& maker = *session_;
    finishMeshDrag();
    const auto& editor = maker.editor();
    const auto* selected = editor.selectedDecoration();
    switch (action.command) {
    case Command::BrowseModels:
        openDraftDialog(MakerDraftDialogMode::MeshModel, editor.selectedDecorationModel());
        return;
    case Command::TogglePlacement:
        if (maker.placingMeshDecoration()) maker.cancelMeshPlacement();
        else if (!editor.selectedDecorationModel().empty()) maker.selectMeshDecoration(editor.selectedDecorationModel());
        else if (selected) maker.selectMeshDecoration(selected->model);
        else openDraftDialog(MakerDraftDialogMode::MeshModel);
        return;
    case Command::Select:
        (void)maker.selectDecoration(action.index);
        return;
    case Command::SetGizmo:
        maker.cancelMeshPlacement();
        meshGizmo_.setMode(action.gizmo);
        return;
    case Command::ToggleScaleLock:
        meshScaleLocked_ = !meshScaleLocked_;
        return;
    case Command::Duplicate:
        (void)maker.duplicateSelectedDecoration();
        return;
    case Command::Delete:
        (void)maker.deleteSelectedDecoration();
        return;
    default:
        break;
    }
    if (!selected || !editor.decorationEditable(*selected)) return;
    auto edited = *selected;
    switch (action.command) {
    case Command::ToggleLight:
        if (edited.pointLight) edited.pointLight.reset();
        else edited.pointLight = Puzzle::Decoration::PointLight {};
        break;
    case Command::EditLightColor:
        if (edited.pointLight) {
            openColorDialog(
                ColorDialog::MeshLight { *editor.selectedDecorationIndex() },
                edited.pointLight->color,
                tr(MakerText::PointLightColor));
        }
        return;
    case Command::ToggleShadows:
        if (!edited.pointLight) return;
        edited.pointLight->castsShadows = !edited.pointLight->castsShadows;
        break;
    case Command::ResetTransform:
        edited.rotationDegrees = {};
        edited.scale = {1, 1, 1};
        break;
    case Command::EditValue:
        if (!makerMeshFieldInfo(action.field).transform && !edited.pointLight) return;
        openDraftDialog(MakerDraftDialogMode::MeshValue, numberText(makerMeshFieldValue(edited, action.field)));
        draftDialog_->meshField = action.field;
        return;
    case Command::SetValue: {
        const auto& info = makerMeshFieldInfo(action.field);
        if ((!info.transform && !edited.pointLight) || !std::isfinite(action.value)) return;
        setMakerMeshFieldValue(edited, action.field, std::clamp(action.value, info.minimum, info.maximum), meshScaleLocked_);
        break;
    }
    default:
        return;
    }
    (void)maker.updateSelectedDecoration(edited);
}

void MakerController::submitMeshDialog(std::string_view value)
{
    auto& dialog = *draftDialog_;
    if (dialog.mode == MakerDraftDialogMode::MeshModel) {
        std::string model(value);
        if (const auto source = dialog.sourceMeshes.find(model); source != dialog.sourceMeshes.end()) {
            const auto registered = host_.registerDecorationMesh(source->second);
            if (!registered) {
                dialog.error = tr(MakerText::CouldNotRegisterThisMeshSee);
                return;
            }
            model = *registered;
        }
        if (!assetManifest_.findModelIdByName(model) || TileDecorations::isTileDecoration(model)) {
            dialog.error = tr(MakerText::ChooseAMeshFromTheList);
            return;
        }
        session_->selectMeshDecoration(std::move(model));
        closeDraftDialog();
        return;
    }

    const auto* selected = session_->editor().selectedDecoration();
    const auto& field = makerMeshFieldInfo(dialog.meshField);
    if (!selected || (!field.transform && !selected->pointLight)) {
        dialog.error = tr(MakerText::SelectADecorationToEdit);
        return;
    }
    const auto number =
        readNumber(value, field.minimum, field.maximum, dialog.error);
    if (!number) return;
    auto edited = *selected;
    setMakerMeshFieldValue(edited, dialog.meshField, *number, meshScaleLocked_);
    finishDraftDialog(
        edited == *selected || session_->updateSelectedDecoration(edited));
}

std::optional<std::string_view> MakerController::applyMeshLightColor(
    std::size_t decoration,
    Vec3 color)
{
    const auto& editor = session_->editor();
    const auto* selected = editor.selectedDecoration();
    if (editor.selectedDecorationIndex() == decoration && selected &&
        selected->pointLight) {
        auto edited = *selected;
        edited.pointLight->color = color;
        if (edited == *selected || session_->updateSelectedDecoration(edited))
            return std::nullopt;
    }
    return tr(MakerText::TheSelectedLightIsUnavailable);
}

} // namespace sokoban
