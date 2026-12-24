#include "engine/PuzzleEditorDebugUi.hpp"
#include "engine/PuzzleEditorDebugUiParts.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/SplatPainter.hpp"
#include "engine/render/GroundSplatNames.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <string>

namespace sokoban {

using namespace editorWindow;

namespace {

// A slider for quick adjustment plus a box for typing an exact value.
//
// `sliderMaximum` is the comfortable range to drag within; `hardMaximum` is
// the real limit typing may reach, so the slider can stay usefully fine
// without capping what can be entered. Values are only clamped once the box
// is no longer being edited, otherwise clamping would fight the user
// mid-keystroke (typing "0.5" passes through "0").
void brushValue(const char* label, float& value, float minimum, float sliderMaximum, float hardMaximum)
{
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x * 0.45f, 60.0f));
    ImGui::SliderFloat("##slider", &value, minimum, sliderMaximum, "%.3f");
    const bool sliderActive = ImGui::IsItemActive();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(78.0f);
    ImGui::InputFloat("##input", &value, 0.0f, 0.0f, "%.3f");
    const bool inputActive = ImGui::IsItemActive();
    ImGui::SameLine();
    text(label);
    if (!sliderActive && !inputActive) value = std::clamp(value, minimum, hardMaximum);
    ImGui::PopID();
}

// Before the painter leaves a mask. False if its strokes could not be saved.
bool keepStrokes(SplatPainter& painter)
{
    return !painter.dirty() || painter.save();
}

std::string_view orDefault(std::string_view texture, std::string_view fallback)
{
    return texture.empty() ? fallback : texture;
}

} // namespace

bool editorWindow::rockControls(GroundRock& rock, const char* explanation)
{
    bool changed = false;
    if (ImGui::BeginCombo("Rock", groundBodySetKey(rock.body).data())) {
        for (const GroundBodySet set : groundBodySets) {
            if (ImGui::Selectable(groundBodySetKey(set).data(), set == rock.body)) {
                changed |= set != rock.body;
                rock.body = set;
            }
        }
        ImGui::EndCombo();
    }
    tooltip(explanation);
    if (rock.body == GroundBodySet::Classic) return changed;
    changed |= ImGui::ColorEdit3("Rock Color", &rock.color.x, ImGuiColorEditFlags_NoAlpha);
    for (std::size_t i = 0; i < groundRockColors.size(); ++i) {
        const auto& preset = groundRockColors[i];
        if (i % 5 != 0) ImGui::SameLine();
        if (ImGui::ColorButton(preset.key.data(), { preset.color.x, preset.color.y, preset.color.z, 1 })) {
            changed |= rock.color != preset.color;
            rock.color = preset.color;
        }
    }
    return changed;
}

void PuzzleEditorDebugUi::drawGroundPaint(PuzzleEditor& editor, SplatPainter& painter, const Callbacks& callbacks)
{
    text("Ground Paint");
    if (ImGui::Button("Add Splat Map") && callbacks.createGroundSplatMap) {
        groundPaintActionStatus_ = callbacks.createGroundSplatMap()
            ? "" : "Could not add the splat map. Check Logs for details.";
    }
    paragraph("Each map blends four textures using its red, green, blue, and alpha weights. Choose its assignment color, then paint ground or cliff tops to assign it. The first map is the default.");
    if (editor.selectedGroundSplat()) drawGroundSplat(editor, painter, callbacks);
    if (!groundPaintActionStatus_.empty()) paragraph(groundPaintActionStatus_);
    if (painter.active()) {
        drawMaskPainting(editor, painter);
        return;
    }
    if (ImGui::Button("Paint Blend Mask") && callbacks.openGroundPainting) (void)callbacks.openGroundPainting();
    ImGui::SameLine();
    note("(edits the selected map's blend mask)");
    if (!painter.status().empty()) paragraph(painter.status());
}

// The selected map, and choosing another.
void PuzzleEditorDebugUi::drawGroundSplat(PuzzleEditor& editor, SplatPainter& painter, const Callbacks& callbacks)
{
    const auto& splats = editor.groundSplats();
    const std::size_t shown = *editor.selectedGroundSplatIndex();
    if (ImGui::BeginCombo("Splat Map", splats[shown].name.c_str())) {
        for (std::size_t i = 0; i < splats.size(); ++i) {
            const auto& splat = splats[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::ColorButton("##color", { splat.color.x, splat.color.y, splat.color.z, 1 });
            ImGui::SameLine();
            if (ImGui::Selectable(splat.name.c_str(), i == shown) && keepStrokes(painter)) {
                const bool paintingMask = painter.active();
                editor.selectGroundSplat(i);
                if (paintingMask && callbacks.openGroundPainting) (void)callbacks.openGroundPainting();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    drawGroundSplatFields(editor, painter, callbacks);
    if (ImGui::Button("New Blend Mask") && callbacks.createGroundBlendMask) {
        groundPaintActionStatus_ = callbacks.createGroundBlendMask()
            ? "" : "Could not create the blend mask. Check Logs for details.";
    }
    tooltip("Creates a blank PNG for this map and starts painting. The previous mask is kept.");
    const std::size_t selected = *editor.selectedGroundSplatIndex();
    if (selected > 0 && ImGui::Button("Remove Splat Map") && keepStrokes(painter)) {
        painter.close();
        (void)editor.removeGroundSplat(selected);
    }
    bool assigning = editor.groundAssignmentPainting();
    if (ImGui::Checkbox("Paint Tile Assignments", &assigning) && keepStrokes(painter)) {
        painter.close();
        editor.setGroundAssignmentPainting(assigning);
    }
    ImGui::Checkbox("Show Assignment Colors", &editor.showGroundAssignmentColors());
    note("Save the document to keep maps and tile assignments.");
}

void PuzzleEditorDebugUi::drawGroundSplatFields(
    PuzzleEditor& editor, SplatPainter& painter, const Callbacks& callbacks)
{
    const std::size_t index = *editor.selectedGroundSplatIndex();
    const Puzzle::GroundSplat& current = editor.groundSplats()[index];
    Puzzle::GroundSplat& edited = editedSplat_;
    edited = current;
    const auto textureChoice = [&](const char* label, std::string& name, std::string_view fallback = "") {
        bool picked = false;
        if (ImGui::BeginCombo(label, orDefault(name, fallback).data())) {
            if (callbacks.assetManifest) {
                for (const auto& texture : callbacks.assetManifest().textures()) {
                    if (ImGui::Selectable(texture.name.c_str(), texture.name == name)) {
                        name = texture.name;
                        picked = true;
                    }
                }
            }
            ImGui::EndCombo();
        }
        return picked;
    };
    bool changed = ImGui::InputText("Map Name", &edited.name);
    changed |= ImGui::ColorEdit3("Assignment Color", &edited.color.x, ImGuiColorEditFlags_NoAlpha);
    changed |= textureChoice("Texture 0 (R)", edited.base);
    changed |= textureChoice("Texture 1 (G)", edited.detail);
    changed |= textureChoice("Texture 2 (B)", edited.texture2, groundSplatTexture2Name);
    changed |= textureChoice("Texture 3 (A)", edited.texture3, groundSplatTexture3Name);
    GroundRock rock = edited.rock();
    if (rockControls(rock, "The rock on the sides of the tiles this map is painted on, unless a tile chose its own. "
            "Classic is the sandstone kit; the others take the rock color.")) {
        changed = true;
        edited.body = rock.body;
        edited.rockColor = rock.color;
    }
    const bool maskChanged = textureChoice("Blend Mask", edited.mask);
    if (!changed && !maskChanged) return;

    // The painter shows the map by its name, textures and mask, so it opens
    // the map again when one of those changes.
    const bool paintTargetChanged = maskChanged || edited.name != current.name ||
        edited.base != current.base || edited.detail != current.detail ||
        edited.texture2 != current.texture2 || edited.texture3 != current.texture3;
    if (paintTargetChanged && !keepStrokes(painter)) return;
    const bool paintingMask = painter.active();
    if (paintTargetChanged) painter.close();
    if (maskChanged && callbacks.prepareGroundBlendMask) {
        auto prepared = callbacks.prepareGroundBlendMask(edited.mask);
        if (!prepared) {
            groundPaintActionStatus_ = "Could not prepare the blend mask. Check Logs for details.";
            return;
        }
        edited.mask = std::move(*prepared);
    }
    (void)editor.updateGroundSplat(index, edited);
    if (paintingMask && paintTargetChanged && callbacks.openGroundPainting) (void)callbacks.openGroundPainting();
}

void PuzzleEditorDebugUi::drawMaskPainting(const PuzzleEditor& editor, SplatPainter& painter)
{
    if (ImGui::Button("Stop Painting")) {
        if (keepStrokes(painter)) painter.close();
        return;
    }
    ImGui::SameLine();
    // Saving is explicit: a mis-stroke should never reach disk on its own.
    if (ImGui::Button("Save Map")) (void)painter.save();
    ImGui::SameLine();
    text(painter.dirty() ? "unsaved" : "saved");

    SplatCanvas::Brush& brush = painter.brush();
    static constexpr std::array tools { "Brush", "Smooth", "Fill" };
    static_assert(tools.size() == SplatBrush::toolCount);
    for (std::size_t i = 0; i < tools.size(); ++i) {
        const auto tool = static_cast<SplatBrush::Tool>(i);
        if (i > 0) ImGui::SameLine();
        if (ImGui::RadioButton(tools[i], brush.tool == tool)) brush.tool = tool;
    }
    for (std::size_t i = 0; i < splatBrushPresets.size(); ++i) {
        if (i % 3 != 0) ImGui::SameLine();
        if (ImGui::Button(splatBrushPresets[i].name.data())) brush = withSplatPreset(brush, splatBrushPresets[i]);
    }
    // In the order of the fields.
    static constexpr std::array fieldLabels {
        "Size (tiles)", "Hardness", "Opacity", "Flow", "Spacing", "Scatter", "Size Variation", "Angle",
        "Angle Variation", "Grain", "Grain Size (tiles)", "Stroke Smoothing",
    };
    static_assert(fieldLabels.size() == splatBrushFields.size());
    const auto drawFields = [&](std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < to; ++i) {
            const auto& field = splatBrushFields[i];
            brushValue(fieldLabels[i], brush.*field.value, field.minimum, field.sliderMaximum, field.maximum);
        }
    };
    constexpr std::size_t mainFields = 4;
    drawFields(0, mainFields);
    if (ImGui::TreeNode("Brush Options")) {
        drawFields(mainFields, splatBrushFields.size());
        ImGui::Checkbox("Turn with the Stroke", &brush.followStroke);
        for (uint32_t i = 0; i < SplatCanvas::layerCount; ++i) {
            static constexpr std::array protectLabels {
                "Protect Texture 0", "Protect Texture 1", "Protect Texture 2", "Protect Texture 3",
            };
            bool kept = brush.protects(i);
            if (ImGui::Checkbox(protectLabels[i], &kept))
                brush.protectedLayers = static_cast<uint8_t>(brush.protectedLayers ^ 1u << i);
        }
        ImGui::TreePop();
    }

    text("Paint Texture");
    static constexpr std::array labels {
        "Texture 0 (R)##brush", "Texture 1 (G)##brush", "Texture 2 (B)##brush", "Texture 3 (A)##brush",
    };
    std::array<std::string_view, labels.size()> textures {
        groundSplatBaseTextureName, groundSplatDetailTextureName, groundSplatTexture2Name, groundSplatTexture3Name,
    };
    if (const auto* splat = editor.selectedGroundSplat()) {
        textures = { splat->base, splat->detail, orDefault(splat->texture2, textures[2]),
            orDefault(splat->texture3, textures[3]) };
    }
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const auto channel = static_cast<SplatCanvas::BrushColor>(i);
        if (ImGui::RadioButton(labels[i], brush.color == channel)) brush.color = channel;
        ImGui::SameLine();
        note(textures[i]);
    }
    note("Painting adds the selected texture and reduces the other weights.");

    if (ImGui::Button("Undo Stroke")) (void)painter.undo();
    ImGui::SameLine();
    if (ImGui::Button("Redo Stroke")) (void)painter.redo();
    ImGui::SameLine();
    ImGui::TextDisabled("%zu to undo, %zu to redo", painter.undoDepth(), painter.redoDepth());
    if (!painter.status().empty()) paragraph(painter.status());
}

} // namespace sokoban
