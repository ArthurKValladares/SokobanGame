#include "engine/PuzzleEditorDebugUi.hpp"
#include "engine/PuzzleEditorDebugUiParts.hpp"

#include "engine/MoodLibrary.hpp"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <string>

namespace sokoban {
namespace {

using namespace editorWindow;

// User-defined names can contain ImGui's "##" label delimiter.
bool selectLibraryMood(const NamedLightingMood& mood, bool selected)
{
    const ImVec2 labelPosition = ImGui::GetCursorScreenPos();
    ImGui::PushID(&mood);
    const bool chosen = ImGui::Selectable("##libraryMood", selected);
    if (selected) ImGui::SetItemDefaultFocus();
    const std::string_view name = mood.name;
    ImGui::GetWindowDrawList()->AddText(labelPosition, ImGui::GetColorU32(ImGuiCol_Text),
        name.data(), name.data() + name.size());
    ImGui::PopID();
    return chosen;
}

void amount(const char* label, float& value, float maximum)
{
    ImGui::SliderFloat(label, &value, 0.0f, maximum, "%.2f", ImGuiSliderFlags_AlwaysClamp);
}

void color(const char* label, Vec3& value, float maximum = 1.0f)
{
    ImGuiColorEditFlags flags = ImGuiColorEditFlags_Float | ImGuiColorEditFlags_DisplayRGB;
    if (maximum > 1.0f) flags |= ImGuiColorEditFlags_HDR;
    if (!ImGui::ColorEdit3(label, &value.x, flags)) return;
    value = { std::clamp(value.x, 0.0f, maximum), std::clamp(value.y, 0.0f, maximum),
        std::clamp(value.z, 0.0f, maximum) };
}

} // namespace

void PuzzleEditorDebugUi::drawBoardLighting(PuzzleEditor& editor, const BoardLighting& defaults,
    MoodLibrary* library, const LightingPalette& defaultPalette)
{
    if (!ImGui::CollapsingHeader("Lighting")) {
        moodDraft_.reset();
        return;
    }
    const auto& authored = editor.lighting();
    if (moodDraft_ && (moodDraft_->documentIdentity != editor.documentIdentity() ||
            moodDraft_->original != authored || !library || !editor.editingDocument())) {
        moodDraft_.reset();
    }
    BoardLighting lighting = authored.value_or(defaults);
    if (lighting.customMood && library) lighting.customMood = library->resolve(*lighting.customMood);
    const auto apply = [&](std::optional<BoardLighting> value) {
        moodDraft_.reset();
        editor.setLighting(value);
        editor.setEditingDocument(true);
    };
    ImGui::BeginDisabled(moodDraft_.has_value());
    const bool customPreview = authored && lighting.customMood.has_value();
    const char* preview = customPreview ? nullptr : authored ? lighting.moodName().data() : "Default";
    if (ImGui::BeginCombo("Mood", preview, customPreview ? ImGuiComboFlags_CustomPreview : 0)) {
        for (const LightingMood mood : lightingMoods) {
            const bool selected = authored && !lighting.customMood && mood == lighting.mood;
            if (ImGui::Selectable(lightingMoodName(mood).data(), selected) && !selected) {
                lighting.mood = mood;
                lighting.customMood.reset();
                apply(lighting);
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        if (library && !library->entries().empty()) {
            ImGui::Separator();
            for (const NamedLightingMood& mood : library->entries()) {
                const bool selected = lighting.customMood &&
                    sameLightingMoodName(lighting.customMood->name, mood.name);
                if (selectLibraryMood(mood, selected) && !selected) {
                    lighting.customMood = mood;
                    apply(lighting);
                }
            }
        }
        ImGui::EndCombo();
    }
    if (customPreview && ImGui::BeginComboPreview()) {
        text(lighting.moodName());
        ImGui::EndComboPreview();
    }
    ImGui::EndDisabled();
    if (library) {
        if (moodDraft_) {
            drawMoodEditor(editor, *library);
        } else if (ImGui::Button("Customize Mood")) {
            const LightingPalette palette = authored ? lighting.palette() : defaultPalette;
            const std::string name(lighting.customMood ? lighting.customMood->name.view() : std::string_view {});
            lighting.customMood = NamedLightingMood { "Preview", palette };
            moodDraft_.emplace(MoodDraft { .documentIdentity = editor.documentIdentity(),
                .original = authored, .preview = lighting, .name = name,
                .lastDrawFrame = ImGui::GetFrameCount() });
            editor.setEditingDocument(true);
        }
    }
    ImGui::BeginDisabled(moodDraft_.has_value());
    const auto applyAngles = [&] { apply(lighting); };
    screenAngle(editor, "Sun Azimuth", lighting.sunAzimuthDegrees,
        config::minimumSunAzimuthDegrees, config::maximumSunAzimuthDegrees, applyAngles);
    screenAngle(editor, "Sun Tilt", lighting.sunTiltDegrees,
        config::minimumSunTiltDegrees, config::maximumSunTiltDegrees, applyAngles);
    ImGui::SetItemTooltip("0 degrees places the sun directly overhead.");
    if (button("Reset Lighting to Default", authored.has_value())) apply(std::nullopt);
    ImGui::EndDisabled();
}

void PuzzleEditorDebugUi::drawMoodEditor(PuzzleEditor& editor, MoodLibrary& library)
{
    MoodDraft& draft = *moodDraft_;
    draft.lastDrawFrame = ImGui::GetFrameCount();
    LightingPalette& palette = draft.preview.customMood->palette;
    const auto match = std::ranges::find_if(
        lightingMoods, [&](LightingMood mood) { return palette == paletteFor(mood); });
    if (ImGui::BeginCombo("Start From", match == lightingMoods.end()
            ? "Custom" : lightingMoodName(*match).data())) {
        for (const LightingMood mood : lightingMoods) {
            if (ImGui::Selectable(lightingMoodName(mood).data(), match != lightingMoods.end() && mood == *match)) {
                draft.preview.mood = mood;
                palette = paletteFor(mood);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::InputText("Mood Name", &draft.name);
    const LightingPalette previous = palette;
    color("Sun Color", palette.sunColor);
    amount("Sun Intensity", palette.sunIntensity, config::maximumSunIntensity);
    color("Ambient Color", palette.ambientColor);
    amount("Ambient Intensity", palette.ambientIntensity, config::maximumAmbientLightIntensity);
    color("Atmosphere Color", palette.atmosphereColor);
    amount("Ground Fog", palette.groundFog, 1.0f);
    color("Ground Fog Color", palette.groundFogColor);
    color("Sky Tint", palette.skyTint, LightingPalette::maximumSkyTint);
    if (!palette.valid()) palette = previous;
    const bool known = library.find(draft.name) != nullptr;
    if (known) paragraph("Updating this mood changes every puzzle and overworld screen that uses it.");
    const bool validName = NamedLightingMood::validName(draft.name);
    if (!draft.name.empty() && !validName) {
        paragraph(
            "Choose a name other than a built-in preset, up to 64 bytes, "
            "without leading or trailing spaces.");
    }
    const bool save = button(known ? "Update & Apply Mood" : "Save & Apply Mood", validName);
    ImGui::SameLine();
    if (ImGui::Button("Cancel Mood Edits")) {
        moodDraft_.reset();
        return;
    }
    if (save) {
        const NamedLightingMood mood { draft.name, palette };
        if (library.save(mood)) {
            const auto& current = editor.lighting();
            if (!current || !current->customMood || !sameLightingMoodName(current->customMood->name, mood.name)) {
                draft.preview.customMood = mood;
                editor.setLighting(draft.preview);
            }
            moodDraft_.reset();
            return;
        }
        draft.status = library.status();
    }
    if (!draft.status.empty()) paragraph(draft.status);
}

std::optional<BoardLighting> PuzzleEditorDebugUi::lightingPreview(const PuzzleEditor& editor) const
{
    if (moodDraft_ && editor.editingDocument() && moodDraft_->documentIdentity == editor.documentIdentity() &&
        moodDraft_->original == editor.lighting() && moodDraft_->lastDrawFrame == ImGui::GetFrameCount()) {
        return moodDraft_->preview;
    }
    return std::nullopt;
}

} // namespace sokoban
