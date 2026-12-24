#include "engine/InputBindings.hpp"
#include "engine/PuzzleEditorDebugUi.hpp"
#include "engine/PuzzleEditorDebugUiParts.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/TileDecorations.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/ui/UiTextEdit.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

// What stands on a board without being part of its rules, and the overworld's
// puzzle flags.
namespace sokoban {

using namespace editorWindow;

namespace {

bool hasModel(const PuzzleEditorDebugUi::Callbacks& callbacks, std::string_view model)
{
    return callbacks.assetManifest && callbacks.assetManifest().findModelIdByName(model).has_value();
}

// A fence is drawn from all of its pieces.
bool hasFenceKit(const PuzzleEditorDebugUi::Callbacks& callbacks)
{
    return std::ranges::all_of(TileDecorations::catalog, [&](const auto& entry) {
        return entry.style != TileDecorations::Style::Fence || hasModel(callbacks, entry.model);
    }) && std::ranges::all_of(TileDecorations::fencePostModels,
        [&](std::string_view model) { return hasModel(callbacks, model); });
}

// Chooses the kind of decoration the brush places. Returns whether it changed.
bool styleControls(TileDecorations::Brush& brush)
{
    bool changed = false;
    // Labels are string literals.
    const auto choice = [&]<class Value>(std::string_view label, Value& value, Value option) {
        if (!ImGui::RadioButton(label.data(), value == option)) return;
        value = option;
        changed = true;
    };
    text("Style");
    const ImGuiStyle& look = ImGui::GetStyle();
    const float rightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    for (const auto style : TileDecorations::styles) {
        const std::string_view label = TileDecorations::styleLabel(style);
        if (style != TileDecorations::styles.front()) {
            const float width = ImGui::GetFrameHeight() + look.ItemInnerSpacing.x + ImGui::CalcTextSize(label.data()).x;
            if (ImGui::GetItemRectMax().x + look.ItemSpacing.x + width <= rightEdge) ImGui::SameLine();
        }
        choice(label, brush.style, style);
    }
    ImGui::BeginDisabled(TileDecorations::isUnderwater(brush.style));
    text("Edge layout");
    for (const auto layout : TileDecorations::layouts) {
        choice(TileDecorations::layoutLabel(layout), brush.layout, layout);
    }
    ImGui::EndDisabled();
    text("Variation");
    for (uint8_t variant = 0; variant < TileDecorations::variantCount; ++variant) {
        if (variant != 0) ImGui::SameLine();
        if (ImGui::RadioButton(Label("Variation %d", variant + 1),
                !brush.randomVariation && brush.variant == variant)) {
            brush.variant = variant;
            brush.randomVariation = false;
            changed = true;
        }
    }
    choice("Random", brush.randomVariation, true);
    if (brush.randomVariation) {
        ImGui::SameLine();
        note("New variation after each placement");
    }
    return changed;
}

bool rotationControls(TileDecorations::Brush& brush)
{
    const auto turn = [&](const char* label, uint8_t quarterTurns) {
        if (!ImGui::Button(label)) return false;
        brush.quarterTurns = static_cast<uint8_t>((brush.quarterTurns + quarterTurns) % 4);
        return true;
    };
    const bool left = turn("Rotate Left", 3);
    ImGui::SameLine();
    return turn("Rotate Right", 1) || left;
}

// The edges of a tile that the brush decorates. The diagram follows world
// north (-Y), independent of camera rotation.
void drawDecoratedEdges(const TileDecorations::Brush& brush)
{
    const unsigned decorated = TileDecorations::edgeMask(brush);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const std::array<ImVec2, 4> corners {{
        { origin.x + 8.0f, origin.y + 8.0f },
        { origin.x + 64.0f, origin.y + 8.0f },
        { origin.x + 64.0f, origin.y + 64.0f },
        { origin.x + 8.0f, origin.y + 64.0f },
    }};
    ImDrawList& drawList = *ImGui::GetWindowDrawList();
    drawList.AddRectFilled(corners[0], corners[2], IM_COL32(70, 73, 61, 255), 3.0f);
    Label edges("%s", "Edges: ");
    const char* separator = "";
    for (std::size_t edge = 0; edge < corners.size(); ++edge) {
        const bool here = (decorated & (1u << edge)) != 0;
        drawList.AddLine(corners[edge], corners[(edge + 1) % corners.size()],
            here ? IM_COL32(159, 211, 91, 255) : IM_COL32(120, 124, 111, 255), here ? 5.0f : 1.0f);
        if (!here) continue;
        edges.append("%s%s", separator, sideNames[edge]);
        separator = " + ";
    }
    edges.append("\nRotation: %d degrees", brush.quarterTurns * 90);
    ImGui::Dummy({ 72.0f, 72.0f });
    ImGui::SameLine();
    paragraph(static_cast<const char*>(edges));
}

// A decoration's own light. Returns whether it changed.
bool pointLightControls(Puzzle::Decoration::PointLight& light)
{
    bool changed = ImGui::ColorEdit3("Light Color", &light.color.x);
    changed |= ImGui::DragFloat("Intensity", &light.intensity, 0.05f, 0.0f, 100.0f, "%.2f");
    changed |= ImGui::DragFloat("Range", &light.range, 0.05f, 0.05f, 100.0f, "%.2f");
    changed |= ImGui::DragFloat3("Local Offset", &light.offset.x, 0.02f, -100.0f, 100.0f, "%.3f");
    changed |= ImGui::Checkbox("Cast Shadows", &light.castsShadows);
    if (light.castsShadows) {
        changed |= ImGui::DragFloat("Shadow Bias (World Units)", &light.shadowBias, 0.001f, 0.0f, 0.25f, "%.3f");
        changed |= ImGui::SliderFloat("Shadow Opacity", &light.shadowOpacity, 0.0f, 1.0f, "%.2f");
    }
    // Typed values can be outside the range that dragging keeps to.
    light.color = maxComponents(light.color, {});
    light.intensity = std::max(light.intensity, 0.0f);
    light.range = std::max(light.range, 0.05f);
    light.shadowBias = std::max(light.shadowBias, 0.0f);
    light.shadowOpacity = std::clamp(light.shadowOpacity, 0.0f, 1.0f);
    return changed;
}

} // namespace

void PuzzleEditorDebugUi::drawDecorationPalette(PuzzleEditor& editor, const Callbacks& callbacks)
{
    text("Mesh Library");
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh") && callbacks.refreshDecorationMeshes) callbacks.refreshDecorationMeshes();
    ImGui::InputTextWithHint("##decoration_filter", "Filter mesh files", &decorationFilter_);
    if (callbacks.decorationMeshes) drawMeshLibrary(editor, callbacks);
    if (callbacks.decorationMeshStatus) note(callbacks.decorationMeshStatus());
    if (!decorationRegistrationStatus_.empty()) paragraph(decorationRegistrationStatus_);
    ImGui::Separator();
    drawPlacedDecorations(editor, false);
}

void PuzzleEditorDebugUi::drawMeshLibrary(PuzzleEditor& editor, const Callbacks& callbacks)
{
    const DecorationMeshCatalog::Entry* toRegister = nullptr;
    if (ImGui::BeginChild("DecorationMeshFiles", { 0.0f, 190.0f }, true)) {
        for (const DecorationMeshCatalog::Entry& mesh : callbacks.decorationMeshes()) {
            if (TileDecorations::isTileDecoration(mesh.modelName)) continue;
            const std::array<std::string_view, 2> searched { mesh.relativePath, mesh.modelName };
            if (!matchesSearchTerms(searched, decorationFilter_)) continue;
            const char* path = mesh.relativePath.c_str();
            ImGui::PushID(path);
            if (mesh.registered()) {
                if (ImGui::Selectable(mesh.modelName.c_str(), editor.selectedDecorationModel() == mesh.modelName)) {
                    editor.setSelectedDecorationModel(mesh.modelName);
                    decorationRegistrationStatus_.clear();
                }
            } else if (ImGui::Selectable(Label("%s (add to manifest)", path))) {
                toRegister = &mesh;
            }
            tooltip(path);
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    // Registering refreshes the catalog, so it waits until its list is drawn.
    if (!toRegister || !callbacks.registerDecorationMesh) return;
    if (const auto model = callbacks.registerDecorationMesh(toRegister->relativePath)) {
        editor.setSelectedDecorationModel(*model);
        decorationRegistrationStatus_ = "Registered as " + *model + ".";
    } else {
        decorationRegistrationStatus_ = "Registration failed; see the asset log.";
    }
}

void PuzzleEditorDebugUi::drawTileDecorationPalette(
    PuzzleEditor& editor, const InputBindings& bindings, const Callbacks& callbacks)
{
    using TileDecorations::Style;
    auto brush = editor.tileDecorationBrush();
    bool changed = styleControls(brush);
    const bool fence = brush.style == Style::Fence;
    const bool complete = !fence || hasFenceKit(callbacks);
    if (fence) {
        note("Intact / crooked / missing slats / broken boards");
        if (button("Randomize Fences", complete)) (void)editor.randomizeFences();
    }
    changed |= rotationControls(brush);
    if (changed) {
        editor.setTileDecorationBrush(brush);
        brush = editor.tileDecorationBrush();
    }
    const auto keys = keysFor(bindings, InputAction::EditorRotateTile);
    ImGui::TextDisabled("%.*s: rotate brush while placing", static_cast<int>(keys.size()), keys.data());
    drawDecoratedEdges(brush);

    const bool available = complete && hasModel(callbacks, editor.selectedTileDecorationModel());
    if (!available && fence && editor.placingDecoration()) editor.cancelDecorationPlacement();
    if (button("Place Selected", available)) editor.setTileDecorationBrush(brush);
    ImGui::SameLine();
    if (button("Cancel Placement", editor.placingDecoration())) editor.cancelDecorationPlacement();
    paragraph(!available ? "This decoration is missing from the asset manifest."
        : fence ? "Click a stone or cliff wall. Exposed edges follow its bevels. "
                  "Adjacent sections share posts; each slat section always has two posts. "
                  "Rotate to choose the sides. With the layer locked, choose the wall's base layer."
                : "Click a tile to place. Click a placed decoration to select it. "
                  "Right-click deselects it. Place Selected resumes placement after canceling.");
    ImGui::Separator();
    drawPlacedDecorations(editor, true);
}

// The board's meshes, or its tile decorations, and the selected one's fields.
void PuzzleEditorDebugUi::drawPlacedDecorations(PuzzleEditor& editor, bool tileDecorations)
{
    const auto listed = [&editor, tileDecorations](const Puzzle::Decoration& decoration) {
        return TileDecorations::isTileDecoration(decoration.model) == tileDecorations &&
            editor.decorationEditable(decoration);
    };
    ImGui::Text("%s (%d)", tileDecorations ? "Placed Tile Decorations" : "Placed Meshes",
        static_cast<int>(std::ranges::count_if(editor.decorations(), listed)));
    if (ImGui::BeginListBox("##placed_decorations", { -1.0f, 120.0f })) {
        for (std::size_t index = 0; index < editor.decorations().size(); ++index) {
            const Puzzle::Decoration& decoration = editor.decorations()[index];
            if (!listed(decoration)) continue;
            if (ImGui::Selectable(Label("%zu: %s", index + 1, decoration.model.c_str()),
                    editor.selectedDecorationIndex() == index)) {
                (void)editor.selectDecoration(index);
            }
        }
        ImGui::EndListBox();
    }
    if (const auto* selected = editor.selectedDecoration(); selected && listed(*selected)) {
        drawDecorationInspector(editor, *selected);
    }
}

void PuzzleEditorDebugUi::drawDecorationInspector(PuzzleEditor& editor, const Puzzle::Decoration& selected)
{
    Puzzle::Decoration& edited = editedDecoration_;
    edited = selected;
    ImGui::Text("Transform: %s", edited.model.c_str());
    bool changed = ImGui::DragFloat3("Translate", &edited.position.x, 0.05f, -1000.0f, 1000.0f, "%.3f");
    changed |= ImGui::DragFloat3("Rotate", &edited.rotationDegrees.x, 1.0f, -3600.0f, 3600.0f, "%.1f deg");
    const Vec3 before = edited.scale;
    const bool scaled = ImGui::DragFloat3("Scale", &edited.scale.x, 0.02f, 0.001f, 100.0f, "%.3f");
    const bool mesh = !TileDecorations::isTileDecoration(edited.model);
    if (scaled && mesh && decorationScaleAxesLocked_) {
        const float scale = edited.scale.x != before.x ? edited.scale.x
            : edited.scale.y != before.y ? edited.scale.y : edited.scale.z;
        edited.scale = { scale, scale, scale };
    }
    edited.scale = maxComponents(edited.scale, { 0.001f, 0.001f, 0.001f });
    if (mesh) {
        ImGui::Checkbox("Lock axis", &decorationScaleAxesLocked_);
        tooltip("Changing any scale axis sets X, Y and Z to the same value.");
    }
    if (changed || scaled) (void)editor.updateSelectedDecoration(edited);

    ImGui::Separator();
    ImGui::TextDisabled("Up to %zu point lights are active in one view.", RenderFrameData::pointLightCapacity);
    bool lit = edited.pointLight.has_value();
    if (ImGui::Checkbox("Attach Point Light", &lit)) {
        if (lit) edited.pointLight = Puzzle::Decoration::PointLight {};
        else edited.pointLight.reset();
        (void)editor.updateSelectedDecoration(edited);
    }
    if (edited.pointLight && pointLightControls(*edited.pointLight)) (void)editor.updateSelectedDecoration(edited);

    if (ImGui::Button("Reset Transform")) {
        edited.rotationDegrees = {};
        edited.scale = { 1.0f, 1.0f, 1.0f };
        (void)editor.updateSelectedDecoration(edited);
    }
    ImGui::SameLine();
    if (ImGui::Button("Duplicate")) (void)editor.duplicateSelectedDecoration();
    ImGui::SameLine();
    if (ImGui::Button("Delete")) (void)editor.deleteSelectedDecoration();
}

void PuzzleEditorDebugUi::drawSelectorPalette(PuzzleEditor& editor)
{
    if (!editor.editingOverworld()) {
        paragraph("Puzzle selectors belong to the overworld. Open it from the Overworld tab below.");
        return;
    }
    ImGui::Separator();
    text("Selector Assignments");
    paragraph("Click a flag on the map to select it, or select it in this list. Then choose its puzzle below.");
    text("Map controls: click to place/select, D + click to delete");
    ImGui::Text("Flags (%zu)", editor.selectors().size());
    const auto& puzzles = editor.puzzleBrowserSnapshot();
    const auto targetOf = [&](const Puzzle::PuzzleSelector& selector) {
        labelText_.clear();
        PuzzleEditor::appendSelectorTargetLabel(labelText_, selector, puzzles);
        return labelText_.c_str();
    };
    if (ImGui::BeginListBox("##puzzle_selectors", { -1.0f, 130.0f })) {
        for (std::size_t index = 0; index < editor.selectors().size(); ++index) {
            const Puzzle::PuzzleSelector& selector = editor.selectors()[index];
            if (ImGui::Selectable(Label("Selector %u: %s", selector.id, targetOf(selector)),
                    editor.selectedSelectorIndex() == index)) {
                (void)editor.selectSelector(index);
            }
        }
        ImGui::EndListBox();
    }
    const Puzzle::PuzzleSelector* selected = editor.selectedSelector();
    if (!selected) {
        note("Select a flag above to assign it to a puzzle.");
        return;
    }
    ImGui::Separator();
    const auto target = selected->target;
    if (ImGui::BeginCombo("Puzzle", targetOf(*selected))) {
        for (const auto& puzzle : puzzles) {
            ImGui::PushID(puzzle.id.value);
            const Label label = puzzle.name.empty()
                ? Label("Puzzle %d", puzzle.id.value) : Label("%s", puzzle.name.c_str());
            if (ImGui::Selectable(label, target == puzzle.id)) (void)editor.updateSelectedSelectorTarget(puzzle.id);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::Button("Unassign")) (void)editor.updateSelectedSelectorTarget(std::nullopt);
    ImGui::SameLine();
    if (ImGui::Button("Delete Selector")) (void)editor.deleteSelectedSelector();
}

} // namespace sokoban
