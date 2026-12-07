#include "engine/LevelEditorDebugUi.hpp"

#include "engine/EditorTilePalette.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/MoodLibrary.hpp"
#include "engine/Rules.hpp"
#include "engine/Profiler.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/RenderTypes.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <system_error>
#include <string_view>
#include <utility>
#include <vector>

#ifndef SOKOBAN_ENABLE_DEBUG_UI
// Deliberately fatal rather than defaulting to 0. This flag decides whether
// Application and DebugUi declare some of their members, so a translation unit
// that quietly assumed a value would disagree with the rest of the program
// about those class layouts - and link anyway. CMake defines it PUBLIC on
// sokoban_core, so anything linking a Sokoban library already has it.
#error "SOKOBAN_ENABLE_DEBUG_UI must be defined by the build (see CMakeLists.txt)"
#endif

#if SOKOBAN_ENABLE_DEBUG_UI
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>
#endif

namespace sokoban {
namespace {

#if SOKOBAN_ENABLE_DEBUG_UI
// Large enough to actually read a model in. Baked thumbnails come out around
// 330px square, so there is plenty of detail to enlarge into.
constexpr ImVec2 paletteButtonSize { 93.6f, 83.2f };

// Laying the row out is the caller's job: at this size the palette no longer
// fits on one line and has to wrap.
bool drawPaintButton(
    const TileTypeDefinition& definition,
    TileType selectedTile,
    ImTextureID thumbnail,
    const editorTilePalette::Group* group = nullptr)
{
    const std::string_view displayName = tileTypeDisplayName(definition.type);
    const bool selected = group != nullptr
        ? group->contains(selectedTile)
        : selectedTile == definition.type;
    if (selected) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25f, 0.50f, 0.85f, 1.0f));
    }

    ImGui::PushID(static_cast<int>(definition.type));
    const bool clicked = ImGui::Button("##paint_tile", paletteButtonSize);
    const ImVec2 buttonMin = ImGui::GetItemRectMin();
    const ImVec2 buttonMax = ImGui::GetItemRectMax();
    const Vec4 color = tileColor(definition.type);
    const float insetX = paletteButtonSize.x * 0.22f;
    const float insetY = paletteButtonSize.y * 0.20f;
    const ImVec2 swatchMin { buttonMin.x + insetX, buttonMin.y + insetY };
    const ImVec2 swatchMax { buttonMax.x - insetX, buttonMax.y - insetY };
    ImDrawList* drawList = ImGui::GetWindowDrawList();

    if (thumbnail != 0) {
        // A rendered preview of the real asset, drawn over the whole button
        // rather than the swatch inset because a model needs the room, and
        // with straight alpha so only the silhouette shows.
        //
        // The thumbnail is square and the button is not, so it is centred at
        // its own aspect rather than stretched to fill.
        const float side = std::min(
            paletteButtonSize.x, paletteButtonSize.y) - 2.0f;
        const ImVec2 centre {
            (buttonMin.x + buttonMax.x) * 0.5f,
            (buttonMin.y + buttonMax.y) * 0.5f,
        };
        drawList->AddImage(
            thumbnail,
            ImVec2(centre.x - side * 0.5f, centre.y - side * 0.5f),
            ImVec2(centre.x + side * 0.5f, centre.y + side * 0.5f));
    } else {
        // Fall back to a colour swatch while a thumbnail is unavailable.
        drawList->AddRectFilled(
            swatchMin,
            swatchMax,
            ImGui::ColorConvertFloat4ToU32(ImVec4(color.x, color.y, color.z, color.w)),
            2.0f);
        drawList->AddRect(
            swatchMin,
            swatchMax,
            ImGui::ColorConvertFloat4ToU32(ImVec4(0.0f, 0.0f, 0.0f, 0.55f)),
            2.0f);
        if (definition.type == TileType::Air) {
            const ImU32 airLine = ImGui::ColorConvertFloat4ToU32(ImVec4(0.62f, 0.68f, 0.76f, 0.9f));
            drawList->AddLine(swatchMin, swatchMax, airLine, 1.5f);
            drawList->AddLine(
                ImVec2 { swatchMin.x, swatchMax.y },
                ImVec2 { swatchMax.x, swatchMin.y },
                airLine,
                1.5f);
        }
    }
    if (group != nullptr && !group->rotationOnly) {
        drawList->AddText(
            ImVec2(buttonMax.x - 20.0f, buttonMin.y + 2.0f),
            ImGui::GetColorU32(ImGuiCol_Text), "...");
    }
    if (ImGui::IsItemHovered()) {
        if (group != nullptr && group->rotationOnly) {
            ImGui::SetTooltip("%.*s\nUse Rotate to change direction.",
                static_cast<int>(displayName.size()), displayName.data());
        } else if (group != nullptr) {
            ImGui::SetTooltip("%.*s: choose %s\n%.*s",
                static_cast<int>(group->name.size()), group->name.data(),
                tileTypeIsCliffWall(definition.type) ? "cliff style"
                    : tileTypeIsGround(definition.type) ? "rock version"
                    : tileTypeIsWall(definition.type) ? "stone version"
                    : tileTypeIsWardrobe(definition.type) ? "character" : "behavior",
                static_cast<int>(displayName.size()), displayName.data());
        } else {
            ImGui::SetTooltip("%.*s", static_cast<int>(displayName.size()), displayName.data());
        }
    }
    ImGui::PopID();

    if (selected) {
        ImGui::PopStyleColor();
    }
    return clicked;
}

bool containsInsensitive(std::string_view value, std::string_view filter)
{
    if (filter.empty()) {
        return true;
    }
    std::string loweredValue(value);
    std::string loweredFilter(filter);
    auto lower = [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    };
    std::ranges::transform(loweredValue, loweredValue.begin(), lower);
    std::ranges::transform(loweredFilter, loweredFilter.begin(), lower);
    return loweredValue.find(loweredFilter) != std::string::npos;
}

void drawScreenAngle(LevelEditor& editor, const char* label, float& value,
    float minimum, float maximum, const auto& apply)
{
    const bool changed = ImGui::SliderFloat(label, &value, minimum, maximum,
        "%.1f deg", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemActivated()) {
        (void)editor.beginStroke();
    }
    if (changed) {
        apply();
    }
    if (ImGui::IsItemDeactivated()) {
        editor.endStroke();
    }
}

// User-defined names can contain ImGui's "##" label delimiter.
bool selectLibraryMood(const NamedLightingMood& mood, bool selected)
{
    const ImVec2 labelPosition = ImGui::GetCursorScreenPos();
    ImGui::PushID(&mood);
    const bool chosen = ImGui::Selectable("##libraryMood", selected);
    if (selected) ImGui::SetItemDefaultFocus();
    ImGui::GetWindowDrawList()->AddText(labelPosition, ImGui::GetColorU32(ImGuiCol_Text),
        mood.name.c_str());
    ImGui::PopID();
    return chosen;
}
#endif

} // namespace

#if SOKOBAN_ENABLE_DEBUG_UI
void LevelEditorDebugUi::drawScreenLighting(LevelEditor& editor, const ScreenLighting& defaults,
    MoodLibrary* library, const LightingPalette& defaultPalette)
{
    if (!ImGui::CollapsingHeader("Screen Lighting")) {
        moodDraft_.reset();
        return;
    }
    const auto& authored = editor.lighting();
    if (moodDraft_ && (moodDraft_->documentIdentity != editor.documentIdentity() ||
            moodDraft_->original != authored || !library || !editor.editingDocument())) {
        moodDraft_.reset();
    }
    ScreenLighting lighting = authored.value_or(defaults);
    if (lighting.customMood && library) {
        lighting.customMood = library->resolve(*lighting.customMood);
    }
    const auto apply = [&](std::optional<ScreenLighting> value) {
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
        ImGui::TextUnformatted(lighting.moodName().data());
        ImGui::EndComboPreview();
    }
    ImGui::EndDisabled();
    if (library) {
        if (moodDraft_) {
            drawMoodEditor(editor, *library);
        } else if (ImGui::Button("Customize Mood")) {
            const LightingPalette palette = authored ? lighting.palette() : defaultPalette;
            const std::string name = lighting.customMood ? lighting.customMood->name : std::string {};
            lighting.customMood = NamedLightingMood { "Preview", palette };
            moodDraft_.emplace(MoodDraft { .documentIdentity = editor.documentIdentity(),
                .original = authored, .preview = lighting, .name = name,
                .lastDrawFrame = ImGui::GetFrameCount() });
            editor.setEditingDocument(true);
        }
    }
    ImGui::BeginDisabled(moodDraft_.has_value());
    const auto applyAngles = [&] { apply(lighting); };
    drawScreenAngle(editor, "Sun Azimuth", lighting.sunAzimuthDegrees,
        config::minimumSunAzimuthDegrees, config::maximumSunAzimuthDegrees, applyAngles);
    drawScreenAngle(editor, "Sun Tilt", lighting.sunTiltDegrees,
        config::minimumSunTiltDegrees, config::maximumSunTiltDegrees, applyAngles);
    ImGui::SetItemTooltip("0 degrees places the sun directly overhead.");
    ImGui::BeginDisabled(!authored);
    if (ImGui::Button("Reset Lighting to Default")) {
        apply(std::nullopt);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
}

void LevelEditorDebugUi::drawMoodEditor(LevelEditor& editor, MoodLibrary& library)
{
    MoodDraft& draft = *moodDraft_;
    draft.lastDrawFrame = ImGui::GetFrameCount();
    LightingPalette& palette = draft.preview.customMood->palette;
    const auto match = std::ranges::find_if(lightingMoods, [&](LightingMood mood) {
        return palette == paletteFor(mood);
    });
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
    const auto color = [](const char* label, Vec3& value, float maximum = 1.0f) {
        ImGuiColorEditFlags flags = ImGuiColorEditFlags_Float | ImGuiColorEditFlags_DisplayRGB;
        if (maximum > 1.0f) flags |= ImGuiColorEditFlags_HDR;
        if (ImGui::ColorEdit3(label, &value.x, flags)) {
            value = { std::clamp(value.x, 0.0f, maximum), std::clamp(value.y, 0.0f, maximum),
                std::clamp(value.z, 0.0f, maximum) };
        }
    };
    const LightingPalette previous = palette;
    color("Sun Color", palette.sunColor);
    ImGui::SliderFloat("Sun Intensity", &palette.sunIntensity, 0.0f, config::maximumSunIntensity,
        "%.2f", ImGuiSliderFlags_AlwaysClamp);
    color("Ambient Color", palette.ambientColor);
    ImGui::SliderFloat("Ambient Intensity", &palette.ambientIntensity, 0.0f,
        config::maximumAmbientLightIntensity, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    color("Atmosphere Color", palette.atmosphereColor);
    ImGui::SliderFloat("Ground Fog", &palette.groundFog, 0.0f, 1.0f, "%.2f",
        ImGuiSliderFlags_AlwaysClamp);
    color("Ground Fog Color", palette.groundFogColor);
    color("Sky Tint", palette.skyTint, LightingPalette::maximumSkyTint);
    if (!palette.valid()) palette = previous;
    const bool known = library.find(draft.name) != nullptr;
    if (known) ImGui::TextWrapped("Updating this mood changes every screen that uses it.");
    const bool validName = NamedLightingMood::validName(draft.name);
    if (!draft.name.empty() && !validName) {
        ImGui::TextWrapped("Choose a name other than a built-in preset, up to 64 bytes, "
            "without leading or trailing spaces.");
    }
    ImGui::BeginDisabled(!validName);
    const bool save = ImGui::Button(known ? "Update & Apply Mood" : "Save & Apply Mood");
    ImGui::EndDisabled();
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
    if (!draft.status.empty()) ImGui::TextWrapped("%s", draft.status.c_str());
}
#endif

std::optional<ScreenLighting> LevelEditorDebugUi::lightingPreview(const LevelEditor& editor) const
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (moodDraft_ && editor.editingDocument() && moodDraft_->documentIdentity == editor.documentIdentity() &&
        moodDraft_->original == editor.lighting() && moodDraft_->lastDrawFrame == ImGui::GetFrameCount()) {
        return moodDraft_->preview;
    }
#else
    (void)editor;
#endif
    return std::nullopt;
}

void LevelEditorDebugUi::initialize(const LevelEditor& editor)
{
    moodDraft_.reset();
    syncDocumentPath(editor);
    browserRootBuffer_ = editor.browserRoot().string();
    requestedWidth_ = editor.requestedWidth();
    requestedHeight_ = editor.requestedHeight();
    overworldEditorRoot_ = editor.sourceLevelRoot();
    selectedToolTab_.reset();
}

void LevelEditorDebugUi::draw(
    LevelEditor& editor,
    OverworldMapEditor& overworldEditor,
    SplatPainter& painter,
    const InputBindings& bindings,
    const Callbacks& callbacks,
    ScreenLighting defaultLighting,
    MoodLibrary* moodLibrary,
    const LightingPalette& defaultPalette)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    SOKOBAN_PROFILE_SCOPE("Editor.Draw panel");
    if (callbacks.resumeCampaign &&
        (editor.editingDocument() || editor.playingDraft()) &&
        ImGui::Button("Resume Campaign")) {
        callbacks.resumeCampaign();
    }
    ImGui::Text("Document");
    ImGui::SameLine();
    ImGui::TextUnformatted(editor.dirty() ? "modified" : "clean");
    ImGui::InputText("Path", &filePathBuffer_);

    if (ImGui::Button("Load")) {
        if (editor.openDocument(filePathBuffer_)) {
            syncDocumentPath(editor);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Save")) {
        if (editor.saveDocument(filePathBuffer_)) {
            syncDocumentPath(editor);
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "%s saves to the file the document came from.",
            actionBindingsDisplay(bindings, InputAction::EditorSave).c_str());
    }
    ImGui::SameLine();
    if (ImGui::Button("Play Draft")) {
        if (std::optional<Level> level =
                editor.beginDraftPlayback(&overworldEditor);
            level && callbacks.playDraft) {
            callbacks.playDraft(std::move(*level));
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "%s plays the draft and returns here.\n"
            "%s plays with the hero moved to the cursor.",
            actionBindingsDisplay(
                bindings, InputAction::EditorPlayDraft).c_str(),
            actionBindingsDisplay(
                bindings, InputAction::EditorPlayFromCursor).c_str());
    }
    ImGui::BeginDisabled(!editor.canUndo());
    if (ImGui::Button("Undo")) {
        (void)editor.tryUndoEdit();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!editor.canRedo());
    if (ImGui::Button("Redo")) {
        (void)editor.tryRedoEdit();
    }
    ImGui::EndDisabled();

    ImGui::Separator();
    drawFileBrowser(editor, overworldEditor);

    ImGui::Separator();
    ImGui::Text("View: %s", editor.editingDocument() ? "editing draft" : editor.playingDraft() ? "playing draft" : "current screen");
    ImGui::Checkbox("Show Debug View", &showDebugView_);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Shared-color outlines and dotted links; elevator stops and cart cycles; "
            "turret sightlines, conveyor directions and configurable-block coordinates.\n"
            "Arrows show travel direction; circles mark stops. Hidden layers follow the layer lock.");
    }
    ImGui::BeginDisabled(editor.editingOverworld());
    const bool widthChanged = ImGui::InputInt("Width", &requestedWidth_);
    const bool heightChanged = ImGui::InputInt("Height", &requestedHeight_);
    if (widthChanged || heightChanged) {
        editor.setRequestedSize(requestedWidth_, requestedHeight_);
        requestedWidth_ = editor.requestedWidth();
        requestedHeight_ = editor.requestedHeight();
    }
    if (ImGui::Button("New")) {
        editor.newDocument(requestedWidth_, requestedHeight_);
    }
    ImGui::SameLine();
    if (ImGui::Button("Resize")) {
        editor.resizeDocument(requestedWidth_, requestedHeight_);
    }
    ImGui::EndDisabled();
    if (editor.editingOverworld()) {
        ImGui::TextDisabled(
            "Screen size is fixed by the active overworld layout.");
    }

    ImGui::Separator();
    if (ImGui::CollapsingHeader(
            "Screen Camera", ImGuiTreeNodeFlags_DefaultOpen)) {
        CameraAngles angles = editor.cameraAngles().value_or(CameraAngles {});
        const auto apply = [&] { editor.setCameraAngles(angles); };
        drawScreenAngle(editor, "Tilt", angles.pitchDegrees, 0.0f,
            CameraAngles::maximumPitchDegrees, apply);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "0 degrees looks straight down; larger angles lower the camera.");
        }
        drawScreenAngle(editor, "Rotation", angles.yawDegrees, -180.0f, 180.0f, apply);
        ImGui::BeginDisabled(!editor.cameraAngles());
        if (ImGui::Button("Reset Camera To Default")) {
            editor.endStroke();
            editor.setCameraAngles(std::nullopt);
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled("Saved with this screen. Preview updates live.");
    }
    drawScreenLighting(editor, defaultLighting, moodLibrary, defaultPalette);

    ImGui::Separator();
    ImGui::Text("Layer %d of %d", static_cast<int>(editor.activeLayer()) + 1, static_cast<int>(editor.documentDepth()));
    int selectedLayer = static_cast<int>(editor.activeLayer());
    if (ImGui::SliderInt("Current Layer", &selectedLayer, 0, std::max(static_cast<int>(editor.documentDepth()) - 1, 0))) {
        editor.setActiveLayer(selectedLayer);
    }
    bool waterOnCurrentLayer =
        editor.waterLayer() == editor.activeLayer();
    if (ImGui::Checkbox("Water On This Layer", &waterOnCurrentLayer)) {
        editor.setWaterLayer(
            waterOnCurrentLayer
                ? std::optional<uint32_t>(editor.activeLayer())
                : std::nullopt);
    }
    if (editor.waterLayer() &&
        editor.waterLayer() != editor.activeLayer()) {
        ImGui::TextDisabled(
            "Water is on layer %d.",
            static_cast<int>(*editor.waterLayer()) + 1);
    }
    bool layerLocked = editor.layerLocked();
    if (ImGui::Checkbox("Lock Edits To Current Layer", &layerLocked)) {
        editor.setLayerLocked(layerLocked);
    }
    if (ImGui::Button("+ Layer Below")) {
        editor.addLayerBelow();
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Layer Above")) {
        editor.addLayerAbove();
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete Layer")) {
        editor.deleteActiveLayer();
    }

    if (editor.editingOverworld() &&
        editor.tool() != LevelEditor::Tool::Selectors &&
        ImGui::Button("Assign Screens To Flags...")) {
        editor.setTool(LevelEditor::Tool::Selectors);
    }
    const LevelEditor::Tool requestedTool = editor.tool();
    const bool selectRequestedTool =
        !selectedToolTab_ || *selectedToolTab_ != requestedTool;
    if (selectRequestedTool) {
        selectedToolTab_ = requestedTool;
    }
    const auto toolTabFlags = [&](LevelEditor::Tool tool) {
        return selectRequestedTool && requestedTool == tool
            ? ImGuiTabItemFlags_SetSelected
            : ImGuiTabItemFlags_None;
    };
    const auto activateToolTab = [&](LevelEditor::Tool tool) {
        // While a programmatic selection is queued, ImGui can expose the old
        // tab's contents for one frame. Do not let that stale tab overwrite
        // the requested tool before the new selection becomes visible.
        if (!selectRequestedTool || requestedTool == tool) {
            selectedToolTab_ = tool;
            if (editor.tool() != tool) {
                editor.setTool(tool);
            }
        }
    };
    if (ImGui::BeginTabBar("LevelEditorToolTabs")) {
        if (ImGui::BeginTabItem(
                "Tiles",
                nullptr,
                toolTabFlags(LevelEditor::Tool::Tiles))) {
            activateToolTab(LevelEditor::Tool::Tiles);
            drawTilePalette(editor, bindings, callbacks);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(
                "Mesh Decorations",
                nullptr,
                toolTabFlags(LevelEditor::Tool::Decorations))) {
            activateToolTab(LevelEditor::Tool::Decorations);
            drawDecorationPalette(editor, callbacks);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(
                "Tile Decorations",
                nullptr,
                toolTabFlags(LevelEditor::Tool::TileDecorations))) {
            activateToolTab(LevelEditor::Tool::TileDecorations);
            drawTileDecorationPalette(editor, bindings, callbacks);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(
                "Screen Selectors",
                nullptr,
                toolTabFlags(LevelEditor::Tool::Selectors))) {
            activateToolTab(LevelEditor::Tool::Selectors);
            drawSelectorPalette(editor);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::Separator();
    drawGroundPaintTab(editor, painter, callbacks);

    if (!editor.status().empty()) {
        ImGui::Separator();
        ImGui::TextWrapped("%s", editor.status().c_str());
    }

    ImGui::Separator();
    if (ImGui::CollapsingHeader(
            "Tile Editing Controls", ImGuiTreeNodeFlags_DefaultOpen)) {
        SOKOBAN_PROFILE_SCOPE("Editor.Draw editing controls");
        ImGui::BulletText("Click: paint above the resolved tile");
        ImGui::BulletText(
            "%s + click: replace the resolved tile",
            actionBindingsDisplay(
                bindings, InputAction::EditorReplaceTile).c_str());
        ImGui::BulletText(
            "%s + click twice: select and move any tile object, including flags",
            actionBindingsDisplay(
                bindings, InputAction::EditorMoveTile).c_str());
        ImGui::BulletText(
            "%s + click: delete the resolved tile",
            actionBindingsDisplay(
                bindings, InputAction::EditorDeleteTile).c_str());
        ImGui::BulletText(
            "%s: undo the latest editor change",
            actionBindingsDisplay(bindings, InputAction::Undo).c_str());
        const auto shortcut = [&](InputAction action, const char* what) {
            ImGui::BulletText(
                "%s: %s", actionBindingsDisplay(bindings, action).c_str(), what);
        };
        shortcut(InputAction::EditorRotateTile, "rotate the active tile brush clockwise by 90 degrees");
        ImGui::BulletText(
            "Drag: paint (or delete) every tile the pointer crosses; "
            "the whole drag is one undo step");
        ImGui::BulletText(
            "%s + drag: stay on the starting row or column",
            actionBindingsDisplay(
                bindings, InputAction::EditorStraightLine).c_str());
        ImGui::BulletText(
            "%s + click: eyedropper (the cursor turns into one) - pick up "
            "the tile under the pointer, and the link color of a pressure "
            "plate, gate, rotator, lock plate or elevator",
            actionBindingsDisplay(
                bindings, InputAction::EditorPickTile).c_str());
        ImGui::BulletText(
            "%s + click or drag: link-color brush (the cursor turns into a "
            "brush dipped in the link color) - give each pressure plate, button, lever, "
            "gate, rotator, lock plate or elevator touched the active link color; the "
            "whole drag is one undo step",
            actionBindingsDisplay(
                bindings, InputAction::EditorPaintLinkColor).c_str());
        ImGui::BulletText(
            "While either is held it is the only thing a click does, in any "
            "tool: nothing is placed, deleted, moved or ground-painted, and "
            "the tile preview is hidden");
        shortcut(InputAction::EditorRedo, "redo");
        shortcut(
            InputAction::EditorSave,
            "save the document (or the ground paint)");
        shortcut(
            InputAction::EditorPlayDraft,
            "play the draft, and again to return");
        shortcut(
            InputAction::EditorPlayFromCursor,
            "play with the hero moved to the pointer");
        shortcut(InputAction::EditorLayerUp, "next layer up");
        shortcut(InputAction::EditorLayerDown, "next layer down");
        shortcut(
            InputAction::EditorToggleLayerLock, "lock edits to the layer");
        shortcut(InputAction::EditorCycleTool, "next tool");
        ImGui::BulletText(
            "%s / %s / %s: gizmo move / rotate / scale",
            actionBindingsDisplay(
                bindings, InputAction::EditorGizmoTranslate).c_str(),
            actionBindingsDisplay(
                bindings, InputAction::EditorGizmoRotate).c_str(),
            actionBindingsDisplay(
                bindings, InputAction::EditorGizmoScale).c_str());
        ImGui::BulletText(
            "%s ... %s: recent tiles",
            actionBindingsDisplay(bindings, editorRecentTileAction(0))
                .c_str(),
            actionBindingsDisplay(
                bindings,
                editorRecentTileAction(editorRecentTileActionCount - 1))
                .c_str());
        ImGui::TextDisabled(
            "Rebind these under Options > Controls > Editor Controls. "
            "Click the game view first if a panel has keyboard focus.");
    }
#else
    (void)editor;
    (void)overworldEditor;
    (void)painter;
    (void)bindings;
    (void)callbacks;
    (void)defaultLighting;
    (void)moodLibrary;
    (void)defaultPalette;
#endif
}

#if SOKOBAN_ENABLE_DEBUG_UI
namespace {

// A slider for quick adjustment plus a box for typing an exact value.
//
// `sliderMaximum` is the comfortable range to drag within; `hardMaximum` is
// the real limit typing may reach, so the slider can stay usefully fine
// without capping what can be entered. Values are only clamped once the box
// is no longer being edited, otherwise clamping would fight the user
// mid-keystroke (typing "0.5" passes through "0").
void drawBrushValue(
    const char* label,
    float& value,
    float minimum,
    float sliderMaximum,
    float hardMaximum)
{
    constexpr float inputWidth = 78.0f;
    ImGui::PushID(label);

    const float available = ImGui::GetContentRegionAvail().x;
    ImGui::SetNextItemWidth(std::max(available * 0.45f, 60.0f));
    ImGui::SliderFloat("##slider", &value, minimum, sliderMaximum, "%.3f");
    const bool sliderActive = ImGui::IsItemActive();

    ImGui::SameLine();
    ImGui::SetNextItemWidth(inputWidth);
    ImGui::InputFloat("##input", &value, 0.0f, 0.0f, "%.3f");
    const bool inputActive = ImGui::IsItemActive();

    ImGui::SameLine();
    ImGui::TextUnformatted(label);

    if (!sliderActive && !inputActive) {
        value = std::clamp(value, minimum, hardMaximum);
    }
    ImGui::PopID();
}

} // namespace
#endif

void LevelEditorDebugUi::drawGroundPaintTab(
    LevelEditor& editor, SplatPainter& painter, const Callbacks& callbacks)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    ImGui::Text("Ground Paint");

    if (ImGui::Button("Add Splat Map") && callbacks.createGroundSplatMap) {
        groundPaintActionStatus_ = callbacks.createGroundSplatMap()
            ? std::string {}
            : "Could not add the splat map. Check Logs for details.";
    }
    ImGui::TextWrapped("Each map blends four textures using its red, green, blue, and alpha weights. Choose its assignment color, then paint ground or cliff tops to assign it. The first map is the default.");
    const Level::GroundSplat* selected = editor.selectedGroundSplat();
    if (selected) {
        std::size_t selectedIndex = static_cast<std::size_t>(selected - editor.groundSplats().data());
        if (ImGui::BeginCombo("Splat Map", selected->name.c_str())) {
            for (std::size_t i = 0; i < editor.groundSplats().size(); ++i) {
                const auto& splat = editor.groundSplats()[i];
                ImGui::PushID(static_cast<int>(i));
                ImGui::ColorButton("##color", { splat.color.x, splat.color.y, splat.color.z, 1 });
                ImGui::SameLine();
                if (ImGui::Selectable(splat.name.c_str(), i == selectedIndex) &&
                    (!painter.dirty() || painter.save())) {
                    const bool paintingMask = painter.active();
                    editor.selectGroundSplat(i);
                    if (paintingMask && callbacks.openGroundPainting) (void)callbacks.openGroundPainting();
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        selected = editor.selectedGroundSplat();
        selectedIndex = static_cast<std::size_t>(selected - editor.groundSplats().data());
        Level::GroundSplat edited = *selected;
        bool changed = ImGui::InputText("Map Name", &edited.name);
        changed |= ImGui::ColorEdit3("Assignment Color", &edited.color.x, ImGuiColorEditFlags_NoAlpha);
        const auto textureChoice = [&](const char* label, std::string& name, const char* fallback = "") {
            bool picked = false;
            if (ImGui::BeginCombo(label, name.empty() ? fallback : name.c_str())) {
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
        changed |= textureChoice("Texture 0 (R)", edited.base);
        changed |= textureChoice("Texture 1 (G)", edited.detail);
        changed |= textureChoice("Texture 2 (B)", edited.texture2, "GroundAutumnGrass");
        changed |= textureChoice("Texture 3 (A)", edited.texture3, "GroundAutumnRock");
        const bool maskChanged = textureChoice("Blend Mask", edited.mask);
        changed |= maskChanged;
        if (changed) {
            const bool paintTargetChanged = edited.name != selected->name ||
                edited.base != selected->base || edited.detail != selected->detail ||
                edited.texture2 != selected->texture2 || edited.texture3 != selected->texture3 || maskChanged;
            if (!paintTargetChanged || !painter.dirty() || painter.save()) {
                const bool paintingMask = painter.active();
                if (paintTargetChanged) painter.close();
                bool maskReady = true;
                if (maskChanged && callbacks.prepareGroundBlendMask) {
                    const auto prepared = callbacks.prepareGroundBlendMask(edited.mask);
                    maskReady = prepared.has_value();
                    if (prepared) edited.mask = *prepared;
                    else groundPaintActionStatus_ = "Could not prepare the blend mask. Check Logs for details.";
                }
                if (maskReady) {
                    (void)editor.updateGroundSplat(selectedIndex, edited);
                    if (paintingMask && paintTargetChanged && callbacks.openGroundPainting) (void)callbacks.openGroundPainting();
                }
            }
        }
        if (ImGui::Button("New Blend Mask") && callbacks.createGroundBlendMask) {
            groundPaintActionStatus_ = callbacks.createGroundBlendMask()
                ? std::string {}
                : "Could not create the blend mask. Check Logs for details.";
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Creates a blank PNG for this map and starts painting. The previous mask is kept.");
        }
        if (selectedIndex > 0 && ImGui::Button("Remove Splat Map")) {
            if (!painter.dirty() || painter.save()) {
                painter.close();
                (void)editor.removeGroundSplat(selectedIndex);
            }
        }
        bool assigning = editor.groundAssignmentPainting();
        if (ImGui::Checkbox("Paint Tile Assignments", &assigning)) {
            if (!painter.dirty() || painter.save()) {
                painter.close();
                editor.setGroundAssignmentPainting(assigning);
            }
        }
        ImGui::Checkbox("Show Assignment Colors", &editor.showGroundAssignmentColors());
        ImGui::TextDisabled("Save the document to keep maps and tile assignments.");
    }

    if (!groundPaintActionStatus_.empty()) {
        ImGui::TextWrapped("%s", groundPaintActionStatus_.c_str());
    }

    if (!painter.active()) {
        if (ImGui::Button("Paint Blend Mask") && callbacks.openGroundPainting) {
            (void)callbacks.openGroundPainting();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(edits the selected map's blend mask)");
        if (!painter.status().empty()) {
            ImGui::TextWrapped("%s", painter.status().c_str());
        }
        return;
    }

    if (ImGui::Button("Stop Painting")) {
        if (!painter.dirty() || painter.save()) painter.close();
        return;
    }
    ImGui::SameLine();
    // Saving is explicit: a mis-stroke should never reach disk on its own.
    if (ImGui::Button("Save Map")) {
        (void)painter.save();
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(painter.dirty() ? "unsaved" : "saved");

    SplatCanvas::Brush& brush = painter.brush();
    // Radius is in board tiles, so the brush keeps its size on the ground
    // regardless of camera distance or board dimensions.
    drawBrushValue("Size (tiles)", brush.radiusTiles, 0.1f, 8.0f, 64.0f);
    drawBrushValue("Hardness", brush.hardness, 0.0f, 1.0f, 1.0f);
    drawBrushValue("Opacity", brush.opacity, 0.01f, 1.0f, 1.0f);

    int layer = static_cast<int>(brush.color);
    ImGui::TextUnformatted("Paint Texture");
    constexpr std::array<const char*, 4> layerLabels {
        "Texture 0 (R)##brush", "Texture 1 (G)##brush",
        "Texture 2 (B)##brush", "Texture 3 (A)##brush",
    };
    const auto* paintSplat = editor.selectedGroundSplat();
    const std::array<std::string_view, 4> layerNames {
        paintSplat ? std::string_view(paintSplat->base) : groundSplatBaseTextureName,
        paintSplat ? std::string_view(paintSplat->detail) : groundSplatDetailTextureName,
        paintSplat && !paintSplat->texture2.empty() ? std::string_view(paintSplat->texture2) : "GroundAutumnGrass",
        paintSplat && !paintSplat->texture3.empty() ? std::string_view(paintSplat->texture3) : "GroundAutumnRock",
    };
    for (int index = 0; index < 4; ++index) {
        ImGui::RadioButton(layerLabels[static_cast<std::size_t>(index)], &layer, index);
        ImGui::SameLine();
        const auto name = layerNames[static_cast<std::size_t>(index)];
        ImGui::TextDisabled("%.*s", static_cast<int>(name.size()), name.data());
    }
    brush.color = static_cast<SplatCanvas::BrushColor>(layer);
    ImGui::TextDisabled("Painting adds the selected texture and reduces the other weights.");

    if (ImGui::Button("Undo Stroke")) {
        (void)painter.undo();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%zu stroke(s) undoable", painter.undoDepth());

    if (!painter.status().empty()) {
        ImGui::TextWrapped("%s", painter.status().c_str());
    }
#else
    (void)editor;
    (void)painter;
    (void)callbacks;
#endif
}

void LevelEditorDebugUi::syncDocumentPath(const LevelEditor& editor)
{
    filePathBuffer_ = editor.documentPath().string();
}

namespace {

std::string cellText(GridPosition3 cell)
{
    return "(" + std::to_string(cell.x) + ", " + std::to_string(cell.y) +
        ", " + std::to_string(cell.z) + ")";
}

// "2 sources -> Gate (4, 0, 1), Rotator (3, 0, 1)".
std::string linkGroupText(const LevelEditor::LinkGroup& group)
{
    std::string text = std::to_string(group.pressurePlates.size()) +
        (group.pressurePlates.size() == 1 ? " source" : " sources");
    if (!group.objects.empty()) {
        text += ", " + std::to_string(group.objects.size()) +
            (group.objects.size() == 1 ? " linked object" : " linked objects");
    }
    if (!group.portals.empty()) {
        text +=
            ", " + std::to_string(group.portals.size()) + " portal entrances";
    }
    std::vector<std::string> devices;
    devices.reserve(group.gates.size() + group.rotators.size() +
        group.lockPlates.size() + group.elevators.size() +
        group.minecarts.size());
    for (const GridPosition3 cell : group.gates) {
        devices.push_back("Gate " + cellText(cell));
    }
    for (const GridPosition3 cell : group.rotators) {
        devices.push_back("Rotator " + cellText(cell));
    }
    for (const GridPosition3 cell : group.lockPlates) {
        devices.push_back("Lock Plate " + cellText(cell));
    }
    for (const GridPosition3 cell : group.elevators) {
        devices.push_back("Elevator " + cellText(cell));
    }
    for (const GridPosition3 cell : group.minecarts) {
        devices.push_back("Minecart " + cellText(cell));
    }
    for (std::size_t i = 0; i < devices.size(); ++i) {
        text += (i == 0 ? " -> " : ", ") + devices[i];
    }
    return text;
}

// "0, 3, 5, 7", "[0 3 5 7]" and similar: integers separated by commas,
// spaces or semicolons, optionally bracketed. Empty when anything else is
// in the text.
std::optional<std::vector<int>> parseElevatorLevels(std::string_view text)
{
    std::vector<int> levels;
    std::size_t position = 0;
    const auto separator = [](char character) {
        return character == ',' || character == ';' || character == '[' ||
            character == ']' || std::isspace(static_cast<unsigned char>(character));
    };
    while (position < text.size()) {
        if (separator(text[position])) {
            ++position;
            continue;
        }
        int value = 0;
        const char* begin = text.data() + position;
        const char* end = text.data() + text.size();
        const auto [next, error] = std::from_chars(begin, end, value);
        if (error != std::errc {} || next == begin ||
            (next != end && !separator(*next))) {
            return std::nullopt;
        }
        levels.push_back(value);
        position = static_cast<std::size_t>(next - text.data());
    }
    return levels;
}

std::string formatElevatorLevels(const std::vector<int>& levels)
{
    std::string text;
    for (std::size_t i = 0; i < levels.size(); ++i) {
        text += (i == 0 ? "" : ", ") + std::to_string(levels[i]);
    }
    return text;
}

// One full trip from the start: 0 -> 3 -> 5 -> 7 -> 5 -> 3 -> 0 for [0, 3, 5,
// 7] starting at 0. Starting part-way along shows the trip from there.
std::string elevatorCycleText(const Level::Elevator& elevator)
{
    if (elevator.levels.size() < 2) {
        return "stays at layer " + std::to_string(elevator.cell.z);
    }
    const std::size_t stops = elevator.levels.size();
    uint8_t phase = rules::elevatorInitialPhase(elevator);
    std::string text = std::to_string(
        elevator.levels[rules::elevatorStopIndex(stops, phase)]);
    for (std::size_t step = 0; step < 2 * (stops - 1); ++step) {
        phase = rules::elevatorNextPhase(stops, phase);
        text += " -> " +
            std::to_string(
                elevator.levels[rules::elevatorStopIndex(stops, phase)]);
    }
    return text;
}

} // namespace

#if SOKOBAN_ENABLE_DEBUG_UI
namespace {

void drawRecentTiles(LevelEditor& editor)
{
    if (!editor.recentTiles().empty()) {
        ImGui::Text("Recent");
        const std::vector<TileType>& recent = editor.recentTiles();
        const ImGuiStyle& style = ImGui::GetStyle();
        const float rightEdge = ImGui::GetCursorScreenPos().x +
            ImGui::GetContentRegionAvail().x;
        const auto labelFor = [&](std::size_t slot) {
            return std::to_string(slot + 1) + " " +
                std::string(tileTypeDisplayName(recent[slot]));
        };
        for (std::size_t slot = 0; slot < recent.size(); ++slot) {
            const std::string text = labelFor(slot);
            const bool selected = editor.selectedTile() == recent[slot] &&
                editor.tool() == LevelEditor::Tool::Tiles;
            if (selected) {
                ImGui::PushStyleColor(
                    ImGuiCol_Button,
                    ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            }
            const std::string label = text + "##recent" + std::to_string(slot);
            if (ImGui::SmallButton(label.c_str())) {
                (void)editor.selectRecentTile(slot);
            }
            if (selected) {
                ImGui::PopStyleColor();
            }
            if (slot + 1 < recent.size()) {
                const float nextWidth =
                    ImGui::CalcTextSize(labelFor(slot + 1).c_str()).x +
                    style.FramePadding.x * 2.0f;
                if (ImGui::GetItemRectMax().x + style.ItemSpacing.x +
                        nextWidth < rightEdge) {
                    ImGui::SameLine();
                }
            }
        }
    }
}

// Keep rocks and crystals together without changing persistent tile IDs.
constexpr auto paletteDefinitions = [] {
    auto definitions = tileTypeDefinitionTable;
    std::rotate(definitions.begin() + static_cast<std::size_t>(TileType::Rock) + 1,
        definitions.begin() + static_cast<std::size_t>(TileType::RoundRock),
        definitions.end());
    const auto gate = std::ranges::find(definitions, TileType::Gate, &TileTypeDefinition::type);
    const auto enemyGate = std::ranges::find(definitions, TileType::EnemyGate, &TileTypeDefinition::type);
    std::rotate(gate + 1, enemyGate, enemyGate + 1);
    // Likewise the two kinds of mirror, the plain one first.
    const auto magicMirror = std::ranges::find(
        definitions, TileType::MagicMirrorNorthWest, &TileTypeDefinition::type);
    const auto plainMirror = std::ranges::find(
        definitions, TileType::PlainMirrorNorthWest, &TileTypeDefinition::type);
    if (plainMirror < magicMirror) {
        std::rotate(plainMirror, plainMirror + 4, magicMirror);
    } else {
        std::rotate(magicMirror, plainMirror, plainMirror + 4);
    }
    return definitions;
}();

enum class PaletteSection : uint8_t {
    Water, Terrain, Characters, Minecart, Hazards, Activators, Rocks, Powerups, Miscellaneous
};

PaletteSection paletteSectionFor(TileType tile)
{
    if (tile == TileType::LilyPad || tileTypeIsWaterStream(tile)) {
        return PaletteSection::Water;
    }
    if (editorTilePalette::isTerrain(tile)) {
        return PaletteSection::Terrain;
    }
    if (tileTypeIsPlayerStart(tile)) {
        return PaletteSection::Characters;
    }
    if (tileTypeIsPowerup(tile)) {
        return PaletteSection::Powerups;
    }
    if (tileTypeIsRail(tile) || tileTypeIsMinecart(tile) || tile == TileType::MinecartGate) {
        return PaletteSection::Minecart;
    }
    if (tileTypeIsTurret(tile) || tile == TileType::Enemy) {
        return PaletteSection::Hazards;
    }
    if (tileTypeIsSignalSource(tile) || tile == TileType::GemReceiver) {
        return PaletteSection::Activators;
    }
    if (tileTypeIsStone(tile) || tile == TileType::Ice || tile == TileType::Gem) {
        return PaletteSection::Rocks;
    }
    return PaletteSection::Miscellaneous;
}

// One section's buttons, wrapped to `perRow`. A family of tiles shares one
// button, which opens its variants.
void drawPaletteIcons(
    LevelEditor& editor,
    const LevelEditorDebugUi::Callbacks& callbacks,
    PaletteSection section,
    int perRow)
{
    const bool editingOverworld = editor.editingOverworld();
    int column = 0;
    for (const TileTypeDefinition& definition : paletteDefinitions) {
        if (paletteSectionFor(definition.type) != section) {
            continue;
        }
        const auto* group = editorTilePalette::groupFor(definition.type);
        if (group != nullptr && group->tiles.front() != definition.type) {
            continue;
        }
        if (definition.type == TileType::Water ||
            (!editingOverworld &&
             definition.type == TileType::Player) ||
            (editingOverworld &&
             (definition.type != TileType::Player &&
              tileTypeIsPlayerStart(definition.type))) ||
            (editingOverworld &&
             definition.type == TileType::End)) {
            continue;
        }
        if (column % perRow != 0) {
            ImGui::SameLine();
        }
        // Keep the selected direction visible on its single family button.
        const TileType displayedTile = group != nullptr &&
                group->contains(editor.selectedTile())
            ? editor.selectedTile() : definition.type;
        const auto& displayedDefinition = tileTypeDefinitions()[
            static_cast<std::size_t>(displayedTile)];
        const auto thumbnailFor = [&](TileType tile) {
            // Clipped palette rows need layout, but their pictures can
            // stay unloaded until the player scrolls them into view.
            return static_cast<ImTextureID>(callbacks.tileThumbnail &&
                    ImGui::IsRectVisible(paletteButtonSize)
                ? callbacks.tileThumbnail(tile) : 0);
        };
        ImGui::PushID(static_cast<int>(definition.type));
        if (drawPaintButton(displayedDefinition, editor.selectedTile(),
                thumbnailFor(displayedTile), group)) {
            if (group != nullptr && !group->rotationOnly) {
                ImGui::OpenPopup("Direction");
            } else {
                editor.setSelectedTile(displayedTile);
            }
        }
        if (group != nullptr && !group->rotationOnly && ImGui::BeginPopup("Direction")) {
            ImGui::Text("%.*s %s",
                static_cast<int>(group->name.size()), group->name.data(),
                tileTypeIsCliffWall(definition.type)
                    ? "style"
                    : tileTypeIsGround(definition.type)
                    ? "rock version"
                    : tileTypeIsWall(definition.type)
                        ? "stone version"
                    : tileTypeIsWardrobe(definition.type)
                        ? "character"
                        : "behavior");
            ImGui::Separator();
            if (ImGui::BeginTable("Variants", 2,
                    ImGuiTableFlags_SizingFixedFit)) {
                for (TileType variant : group->variants()) {
                    ImGui::TableNextColumn();
                    const auto& variantDefinition = tileTypeDefinitions()[
                        static_cast<std::size_t>(variant)];
                    if (drawPaintButton(variantDefinition,
                            editor.selectedTile(), thumbnailFor(variant))) {
                        editor.setSelectedTile(variant);
                        ImGui::CloseCurrentPopup();
                    }
                }
                ImGui::EndTable();
            }
            if (ImGui::SmallButton("Cancel")) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
        ++column;
    }
}

void drawPaletteSections(LevelEditor& editor, const LevelEditorDebugUi::Callbacks& callbacks)
{
    SOKOBAN_PROFILE_SCOPE("Editor.Draw palette icons");
    // Wrap to the panel width instead of one long row, which these buttons are
    // far too wide for.
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float available = ImGui::GetContentRegionAvail().x;
    const int perRow = std::max(
        1,
        static_cast<int>(
            (available + spacing) / (paletteButtonSize.x + spacing)));
    if (ImGui::CollapsingHeader("Water Tiles", ImGuiTreeNodeFlags_DefaultOpen)) {
        drawPaletteIcons(editor, callbacks, PaletteSection::Water, perRow);
        ImGui::TextWrapped("Place only on water. Streams follow the water surface; lily pads float above it. Rotate changes the stream direction.");
    }
    if (ImGui::CollapsingHeader("Terrain", ImGuiTreeNodeFlags_DefaultOpen)) {
        drawPaletteIcons(editor, callbacks, PaletteSection::Terrain, perRow);
        if (ImGui::Button("Randomize Ground")) {
            (void)editor.randomizeRocks();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Choose a random style and quarter-turn rotation for every ground tile on all layers of this screen. Joined terrain uses only rotations that preserve its connections: isolated tiles allow four orientations, strips allow two, and asymmetric connections constrain rotation. Undo restores the previous choices.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Randomize Walls")) {
            (void)editor.randomizeWalls();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Choose a random variant and quarter-turn rotation for every wall tile on all layers of this screen, preserving its stone or cliff family. Joined terrain uses only rotations that preserve its connections: isolated tiles allow four orientations, strips allow two, and asymmetric connections constrain rotation. Undo restores the previous choices.");
        }
    }
    for (const auto& [label, section] : std::array {
             std::pair { "Characters", PaletteSection::Characters },
             std::pair { "Minecart", PaletteSection::Minecart },
             std::pair { "Hazards", PaletteSection::Hazards },
             std::pair { "Activators", PaletteSection::Activators },
             std::pair { "Rocks", PaletteSection::Rocks },
             std::pair { "Powerups", PaletteSection::Powerups },
             std::pair { "Miscelaneous", PaletteSection::Miscellaneous },
         }) {
        if (ImGui::CollapsingHeader(label, ImGuiTreeNodeFlags_DefaultOpen)) {
            drawPaletteIcons(editor, callbacks, section, perRow);
        }
    }
}

// The selected tile, its rotation, and what is worth knowing before painting it.
void drawSelectedTileNotes(const LevelEditor& editor)
{
    const std::string_view selectedName = tileTypeDisplayName(editor.selectedTile());
    if (tileTypeIsGround(editor.selectedTile())) {
        ImGui::Text("Selected: Ground Rock %02u", groundRockVariantFor(editor.selectedTile()) + 1U);
    } else {
        ImGui::Text("Selected: %.*s", static_cast<int>(selectedName.size()), selectedName.data());
    }
    const auto* selectedGroup = editorTilePalette::groupFor(editor.selectedTile());
    if (selectedGroup == nullptr || !selectedGroup->rotationOnly) {
        ImGui::Text("Rotation: %u degrees", editor.selectedTileQuarterTurns() * 90U);
    }
    if (tileTypeHasSplatTop(editor.selectedTile())) {
        ImGui::TextWrapped("Terrain shapes join automatically. Rotate and Randomize preserve those joins: isolated tiles allow four orientations, strips allow two, and asymmetric connections constrain rotation. Paint their tops with Ground Paint.");
    }
    if (tileTypeIsRobot(editor.selectedTile())) {
        ImGui::TextWrapped("Robots patrol along their arrow axis and reverse when blocked or facing an unsafe drop. Rotate chooses their initial heading and axis. They push one unit, including a hero. Push a robot to reposition it, or stand on top to ride along.");
    }
    if (editor.selectedTile() == TileType::RoundRock) {
        ImGui::TextWrapped("Round rocks push like ordinary rocks on land. Over water they skip to shore or sink when blocked, becoming stepping stones. They ride lily pads at a quarter of skipping speed. Passing beside a pad sends it away perpendicular to the rock's travel. Driven pads stop before shore or an obstacle, with riders staying aboard.");
    }
    if (editor.selectedTile() == TileType::Gem) {
        ImGui::TextWrapped("Gems are pushable, non-organic objects. Push one onto each gem receiver to power every beam in the level. Only gems fill receivers; ordinary rocks and crystals do not.");
    }
    if (editor.selectedTile() == TileType::GemReceiver) {
        ImGui::TextWrapped("Every gem receiver must contain a gem for beams to turn on. Paint a receiver beneath a gem, or a gem on a receiver, in either order. Receivers need no signal links; levels with no receivers keep their beams on.");
    }
    if (tileTypeIsPowerup(editor.selectedTile())) {
        ImGui::TextWrapped("A hero collects a powerup automatically by walking over it. Force Push lasts for this puzzle screen: use Activate while facing an adjacent movable object to launch it until blocked. Paint beneath a hero or object in either order; the item remains on the floor.");
    }
    if (editor.selectedTile() == TileType::LilyPad) {
        ImGui::TextWrapped("Lily pads can be placed only on water. Click a water surface to float a pad above it. Place riders on the layer above the pad, or board from shore. Water streams carry the pad and its riders together when their path is clear.");
    }
    if (tileTypeIsWaterStream(editor.selectedTile())) {
        ImGui::TextWrapped("Water streams can be placed only on water. Click an existing water surface to paint a current; Rotate chooses its exit direction. Feed a stream from either side to make a smooth corner automatically. Streams carry floating lily pads like conveyors; unprotected units still sink in water.");
    }
    ImGui::TextWrapped(
        "Plates (Pressure, Gem Receivers, Buttons, Levers, End, Rotators, Lock Plates, Rail Stops) stack with units and mirrors; "
        "a Minecart can only stack on a Rail Stop. A Minecart Gate stacks on "
        "any rail and lifts for passing carts and their character riders; "
        "loose blocks cannot pass, even aboard a cart. Paint "
        "one onto the other in either order. Erasing lifts the unit or mirror "
        "off and leaves the plate.");
}

// How links work, and the color new links take.
void drawLinkColorControls(LevelEditor& editor, const InputBindings& bindings)
{
    ImGui::Separator();
    ImGui::TextUnformatted("Links");
    ImGui::TextWrapped(
        "Gates, rotators, lock plates, elevators and minecarts are driven by every pressure "
        "plate, button and lever of their color: give sources and devices the same color to link "
        "them. A gate opens while all of its sources are active; a rotator "
        "turns and an elevator or minecart moves each time they all become "
        "active. A device with no sources of its color never activates. "
        "Movable objects of the same color repeat one another's successful "
        "moves when their own path is clear.");
    ImGui::TextWrapped(
        "Activate pulses every button and toggles every lever occupied by a living hero, and activates "
        "all eligible magic mirrors together. Button pulses last through the next "
        "game step; repeated presses trigger devices again without stepping off. "
        "A lever stays on or off until activated again.");
    Vec3 paintColor = editor.activeLinkColor();
    if (ImGui::ColorEdit3("Link Color", &paintColor.x)) {
        editor.setActiveLinkColor(paintColor);
    }
    const std::string pickKeys =
        actionBindingsDisplay(bindings, InputAction::EditorPickTile);
    const std::string brushKeys =
        actionBindingsDisplay(bindings, InputAction::EditorPaintLinkColor);
    ImGui::BulletText("New pressure plates, buttons, levers, devices and portals take this "
                      "color; paint it onto movable "
                      "objects to link them.");
    ImGui::BulletText(
        "%s + click: eyedropper - picks up the color of the plate, device or linked object "
        "clicked.",
        pickKeys.c_str());
    ImGui::BulletText(
        "%s + click or drag: brush - paints the color onto each plate, "
        "device or movable object it touches. Painting a linkable tile over itself does "
        "the same.",
        brushKeys.c_str());
}

} // namespace

// The link groups in the document, and recoloring one of them.
void LevelEditorDebugUi::drawLinkGroups(LevelEditor& editor)
{
    const auto& groups = editor.linkGroupsView();
    if (selectedLinkGroup_ &&
        std::ranges::none_of(groups, [&](const LevelEditor::LinkGroup& group) {
            return LevelEditor::sameLinkColor(group.color, *selectedLinkGroup_);
        })) {
        selectedLinkGroup_.reset();
    }
    if (groups.empty()) {
        ImGui::TextDisabled(
            "Paint matching colors onto plates and devices, or onto two "
            "movable objects, to link them.");
    }
    for (std::size_t index = 0; index < groups.size(); ++index) {
        const LevelEditor::LinkGroup& group = groups[index];
        ImGui::PushID(static_cast<int>(index));
        const bool selected = selectedLinkGroup_ &&
            LevelEditor::sameLinkColor(*selectedLinkGroup_, group.color);
        if (ImGui::ColorButton(
                "##group",
                ImVec4 { group.color.x, group.color.y, group.color.z, 1.0f },
                ImGuiColorEditFlags_NoTooltip)) {
            selectedLinkGroup_ = group.color;
            editor.setActiveLinkColor(group.color);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Select this group and paint with its color.");
        }
        ImGui::SameLine();
        const std::string text = linkGroupText(group);
        if (selected) {
            ImGui::TextColored(
                ImGui::GetStyleColorVec4(ImGuiCol_CheckMark), "%s", text.c_str());
        } else {
            ImGui::TextWrapped("%s", text.c_str());
        }
        if (group.hasDevice() && group.pressurePlates.empty()) {
            ImGui::TextColored(
                ImVec4 { 1.0f, 0.65f, 0.3f, 1.0f },
                "    No signal sources of this color: never activates.");
        }
        if (!group.portals.empty() && group.portals.size() != 2) {
            ImGui::TextDisabled(
                "    Exactly two portals of this color form an active pair.");
        }
        if (group.objects.size() == 1) {
            ImGui::TextDisabled(
                "    Add another movable object of this color to link movement.");
        } else if (
            !group.hasDevice() && group.objects.empty() &&
            group.portals.empty()) {
            ImGui::TextDisabled("    Drives nothing yet.");
        }
        ImGui::PopID();
    }
    ImGui::BeginDisabled(!selectedLinkGroup_ ||
        LevelEditor::sameLinkColor(*selectedLinkGroup_, editor.activeLinkColor()));
    if (ImGui::Button("Recolor Selected Group to Link Color") &&
        selectedLinkGroup_) {
        const Vec3 target = editor.activeLinkColor();
        if (editor.recolorLinkGroup(*selectedLinkGroup_, target)) {
            selectedLinkGroup_ = target;
        }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip(
            "Gives every plate, device and object of the selected group the link "
            "color. Choosing another group's color merges the two groups.");
    }
}

void LevelEditorDebugUi::drawGateSettings(LevelEditor& editor)
{
    ImGui::Separator();
    ImGui::TextUnformatted("Gates");
    ImGui::TextWrapped(
        "A closed gate is a solid block that units can stand on; an open gate "
        "is empty space. A gate opens while all its linked sources are active, "
        "or, when it starts open, closes while they are. Closing on a hero, "
        "enemy or turret kills it; a rock or ice block holds it open.");
    ImGui::TextWrapped(
        "Enemy Gates react to every enemy and turret in the screen. They open "
        "when all are defeated, including by water or crystallization. Start Open "
        "reverses this. Restoring a crystallized enemy restores its signal too.");
    const std::vector<Level::Gate>& gates = editor.gates();
    if (selectedGateIndex_ && *selectedGateIndex_ >= gates.size()) {
        selectedGateIndex_.reset();
    }
    if (!selectedGateIndex_ && !gates.empty()) {
        selectedGateIndex_ = 0;
    }
    if (gates.empty()) {
        ImGui::TextDisabled("Paint a Gate tile to configure it here.");
    } else {
        const std::size_t index = *selectedGateIndex_;
        const std::string preview = std::string(gates[index].enemyGate ? "Enemy Gate " : "Gate ") + cellText(gates[index].cell);
        if (ImGui::BeginCombo("Gate", preview.c_str())) {
            for (std::size_t candidate = 0; candidate < gates.size(); ++candidate) {
                const std::string label = std::string(gates[candidate].enemyGate ? "Enemy Gate " : "Gate ") +
                    cellText(gates[candidate].cell) + "##gate" +
                    std::to_string(candidate);
                if (ImGui::Selectable(label.c_str(), candidate == index)) {
                    selectedGateIndex_ = candidate;
                }
            }
            ImGui::EndCombo();
        }
        bool startOpen = gates[*selectedGateIndex_].startOpen;
        if (ImGui::Checkbox("Start Open", &startOpen)) {
            (void)editor.setGateStartOpen(*selectedGateIndex_, startOpen);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "%s", gates[*selectedGateIndex_].enemyGate
                    ? "Open while any enemies or turrets remain; closed when all are defeated. Drawn faded in the editor."
                    : "Inverts the gate: open while its plates are released, closed while they are all pressed. Drawn faded in the editor.");
        }
    }
}

void LevelEditorDebugUi::drawLecternSettings(LevelEditor& editor)
{
    ImGui::Separator();
    ImGui::TextUnformatted("Lecterns");
    ImGui::TextWrapped("Walk into a lectern to read its text. Line breaks are preserved; long text uses pages.");
    ImGui::TextWrapped("Use <!Move Up!>, <!Undo!>, or <!Activate!> to show the current binding icon. Unknown actions appear in red.");
    const auto& lecterns = editor.lecterns();
    if (!selectedLecternIndex_ || *selectedLecternIndex_ >= lecterns.size()) {
        selectedLecternIndex_ = lecterns.empty() ? std::nullopt : std::optional<std::size_t>(0);
    }
    if (lecterns.empty()) {
        ImGui::TextDisabled("Paint a Lectern tile to configure its text here.");
    } else {
        const std::string preview = "Lectern " + cellText(lecterns[*selectedLecternIndex_].cell);
        if (ImGui::BeginCombo("Lectern", preview.c_str())) {
            for (std::size_t i = 0; i < lecterns.size(); ++i) {
                const std::string label = "Lectern " + cellText(lecterns[i].cell);
                if (ImGui::Selectable(label.c_str(), i == *selectedLecternIndex_)) selectedLecternIndex_ = i;
            }
            ImGui::EndCombo();
        }
        std::string text = lecterns[*selectedLecternIndex_].text;
        const bool changed = ImGui::InputTextMultiline("Text##lectern", &text,
            ImVec2(-1.0f, ImGui::GetTextLineHeight() * 7.0f));
        if (ImGui::IsItemActivated()) (void)editor.beginStroke();
        if (changed) {
            (void)editor.setLecternText(*selectedLecternIndex_, std::move(text));
        }
        if (ImGui::IsItemDeactivated()) (void)editor.endStroke();
    }
}

void LevelEditorDebugUi::drawLockPlateSettings(LevelEditor& editor)
{
    ImGui::Separator();
    ImGui::TextUnformatted("Lock Plates");
    ImGui::TextWrapped(
        "An enabled Lock Plate holds every unit on it in place, including heroes. "
        "All signal sources of its color must be active to invert its start state.");
    const std::vector<Level::LockPlate>& lockPlates = editor.lockPlates();
    if (selectedLockPlateIndex_ && *selectedLockPlateIndex_ >= lockPlates.size()) {
        selectedLockPlateIndex_.reset();
    }
    if (!selectedLockPlateIndex_ && !lockPlates.empty()) {
        selectedLockPlateIndex_ = 0;
    }
    if (lockPlates.empty()) {
        ImGui::TextDisabled("Paint a Lock Plate tile to configure it here.");
    } else {
        const std::size_t index = *selectedLockPlateIndex_;
        const std::string preview = "Lock Plate " + cellText(lockPlates[index].cell);
        if (ImGui::BeginCombo("Lock Plate", preview.c_str())) {
            for (std::size_t candidate = 0; candidate < lockPlates.size(); ++candidate) {
                const std::string label = "Lock Plate " +
                    cellText(lockPlates[candidate].cell) + "##lockplate" +
                    std::to_string(candidate);
                if (ImGui::Selectable(label.c_str(), candidate == index)) {
                    selectedLockPlateIndex_ = candidate;
                }
            }
            ImGui::EndCombo();
        }
        bool startEnabled = lockPlates[*selectedLockPlateIndex_].startEnabled;
        if (ImGui::Checkbox("Start Enabled", &startEnabled)) {
            (void)editor.setLockPlateStartEnabled(*selectedLockPlateIndex_, startEnabled);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Enabled while plates are released; disabled while all are pressed. "
                "Without linked plates, keeps its start state.");
        }
    }
}

void LevelEditorDebugUi::drawElevatorSettings(LevelEditor& editor)
{
    ImGui::Separator();
    ImGui::TextUnformatted("Elevator Stops");
    ImGui::TextWrapped(
        "An elevator platform moves to its next stop each time it activates, "
        "carrying whatever stands on it, and turns back at the first and "
        "last stop: 0, 3, 5, 7 travels 0 -> 3 -> 5 -> 7 -> 5 -> 3 -> 0. It "
        "starts on its tile's layer, which must be one of the stops. A "
        "blocked shaft cancels the move.");
    const std::vector<Level::Elevator>& elevators = editor.elevators();
    if (selectedElevatorIndex_ && *selectedElevatorIndex_ >= elevators.size()) {
        selectedElevatorIndex_.reset();
    }
    if (!selectedElevatorIndex_ && !elevators.empty()) {
        selectedElevatorIndex_ = 0;
    }
    if (elevators.empty()) {
        ImGui::TextDisabled("Paint an Elevator tile to configure it here.");
    } else {
        const std::size_t index = *selectedElevatorIndex_;
        const std::string preview = "Elevator " + cellText(elevators[index].cell);
        if (ImGui::BeginCombo("Elevator", preview.c_str())) {
            for (std::size_t candidate = 0; candidate < elevators.size(); ++candidate) {
                const std::string label = "Elevator " +
                    cellText(elevators[candidate].cell) + "##elevator" +
                    std::to_string(candidate);
                if (ImGui::Selectable(label.c_str(), candidate == index)) {
                    selectedElevatorIndex_ = candidate;
                }
            }
            ImGui::EndCombo();
        }
        const Level::Elevator& elevator = elevators[*selectedElevatorIndex_];
        // Rebuild the text whenever the record it describes changes
        // underneath it (another elevator selected, undo, a layer inserted),
        // but never while the user is typing in it.
        const std::pair<std::size_t, std::vector<int>> source {
            *selectedElevatorIndex_, elevator.levels,
        };
        if (elevatorLevelsSource_ != source && !elevatorLevelsEditing_) {
            elevatorLevelsSource_ = source;
            elevatorLevelsBuffer_ = formatElevatorLevels(elevator.levels);
        }
        ImGui::InputText("Stop Layers", &elevatorLevelsBuffer_);
        elevatorLevelsEditing_ = ImGui::IsItemActive();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Layers the platform stops at, in travel order, e.g. "
                "0, 3, 5, 7. Press Enter or click away to apply.");
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            const std::optional<std::vector<int>> parsed =
                parseElevatorLevels(elevatorLevelsBuffer_);
            elevatorLevelsError_ = !parsed;
            if (parsed) {
                (void)editor.setElevatorLevels(*selectedElevatorIndex_, *parsed);
            }
            // Show the stored stops again if the editor refuses these.
            elevatorLevelsSource_.reset();
        }
        if (elevatorLevelsError_) {
            ImGui::TextColored(
                ImVec4 { 1.0f, 0.45f, 0.35f, 1.0f },
                "Stops must be whole layer numbers, e.g. 0, 3, 5, 7.");
        }
        const std::string cycle = elevatorCycleText(elevator);
        ImGui::TextWrapped("Cycle: %s", cycle.c_str());
    }
}

void LevelEditorDebugUi::drawMinecartSettings(LevelEditor& editor)
{
    ImGui::Separator();
    ImGui::TextUnformatted("Minecart Route Direction");
    ImGui::TextWrapped(
        "A minecart starts on a Rail Stop. Choose which of that stop's two "
        "exits it follows first. An open route visits the stops on that side "
        "and turns back at the end; a loop keeps circling in the chosen direction.");
    const std::vector<Level::Minecart>& minecarts = editor.minecarts();
    if (selectedMinecartIndex_ && *selectedMinecartIndex_ >= minecarts.size()) {
        selectedMinecartIndex_.reset();
    }
    if (!selectedMinecartIndex_ && !minecarts.empty()) {
        selectedMinecartIndex_ = 0;
    }
    if (minecarts.empty()) {
        ImGui::TextDisabled(
            "Paint a Minecart on a Rail Stop to configure it here.");
    } else {
        const std::size_t index = *selectedMinecartIndex_;
        const std::string preview =
            "Minecart " + cellText(minecarts[index].cell);
        if (ImGui::BeginCombo("Minecart", preview.c_str())) {
            for (std::size_t candidate = 0;
                 candidate < minecarts.size();
                 ++candidate) {
                const std::string label = "Minecart " +
                    cellText(minecarts[candidate].cell) + "##minecart" +
                    std::to_string(candidate);
                if (ImGui::Selectable(label.c_str(), candidate == index)) {
                    selectedMinecartIndex_ = candidate;
                }
            }
            ImGui::EndCombo();
        }
        const Level::Minecart& minecart = minecarts[*selectedMinecartIndex_];
        const TileType stop = editor.documentPlateAt(minecart.cell)
            .value_or(TileType::Air);
        const uint8_t mask = railConnectionMask(stop);
        constexpr std::array<const char*, 4> names {
            "North", "East", "South", "West",
        };
        for (uint8_t direction = 0; direction < 4; ++direction) {
            if ((mask & static_cast<uint8_t>(1U << direction)) == 0) {
                continue;
            }
            bool selected = minecart.initialDirection == direction;
            if (ImGui::RadioButton(names[direction], selected)) {
                (void)editor.setMinecartInitialDirection(
                    *selectedMinecartIndex_, direction);
            }
            if (direction < 3) {
                ImGui::SameLine();
            }
        }
    }
}

#endif

void LevelEditorDebugUi::drawTilePalette(
    LevelEditor& editor,
    const InputBindings& bindings,
    const Callbacks& callbacks)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    SOKOBAN_PROFILE_SCOPE("Editor.Draw tile palette");
    if (ImGui::Button("Rotate")) {
        editor.rotateSelectedTile();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Turn the brush clockwise by 90 degrees. Joined terrain keeps its connection shape: isolated tiles allow four orientations, strips allow two, and asymmetric connections constrain rotation.");
    }
    ImGui::SameLine();
    ImGui::Text("%s: clockwise 90 degrees",
        actionBindingsDisplay(bindings, InputAction::EditorRotateTile).c_str());
    drawRecentTiles(editor);
    drawPaletteSections(editor, callbacks);

    // These pictures are screenshots of the real render, so they go stale when
    // models, materials or lighting change.
    if (ImGui::Button("Re-bake Tile Pictures") && callbacks.bakeTileThumbnails) {
        (void)callbacks.bakeTileThumbnails();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Renders every tile through the normal game path and saves the "
            "results to assets/custom/thumbnails. Takes a moment and the "
            "window will flicker through each tile.");
    }

    drawSelectedTileNotes(editor);

    drawLinkColorControls(editor, bindings);
    drawLinkGroups(editor);
    drawGateSettings(editor);
    drawLecternSettings(editor);
    drawLockPlateSettings(editor);
    drawElevatorSettings(editor);
    drawMinecartSettings(editor);
#else
    (void)editor;
    (void)bindings;
    (void)callbacks;
#endif
}

// The mesh library half of the decoration palette: the filter, the list, and
// the deferred registration.
//
// Registration has to happen after the list iteration releases its Entry
// references, which is why the pending path is a local here rather than an
// action taken inline - the comment that says so moved with it.
void LevelEditorDebugUi::drawDecorationMeshLibrary(
    LevelEditor& editor, const Callbacks& callbacks)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    std::optional<std::filesystem::path> meshToRegister;
    if (callbacks.decorationMeshes) {
        const auto& meshes = callbacks.decorationMeshes();
        if (ImGui::BeginChild(
                "DecorationMeshFiles",
                ImVec2(0.0f, 190.0f),
                true)) {
            for (const DecorationMeshCatalog::Entry& mesh : meshes) {
                if (TileDecorations::isTileDecoration(mesh.modelName)) {
                    continue;
                }
                const std::string path = mesh.relativePath.generic_string();
                if (!containsInsensitive(path, decorationFilter_) &&
                    !containsInsensitive(mesh.modelName, decorationFilter_)) {
                    continue;
                }
                ImGui::PushID(path.c_str());
                const bool registered = mesh.registered();
                const bool selected = registered &&
                    editor.selectedDecorationModel() == mesh.modelName;
                const std::string label = registered
                    ? mesh.modelName
                    : path + " (add to manifest)";
                if (ImGui::Selectable(label.c_str(), selected)) {
                    if (registered) {
                        editor.setSelectedDecorationModel(mesh.modelName);
                        decorationRegistrationStatus_.clear();
                    } else if (callbacks.registerDecorationMesh) {
                        meshToRegister = mesh.relativePath;
                    }
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", path.c_str());
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }
    // Registration refreshes the catalog, so perform it only after the list
    // iteration has released all Entry references.
    if (meshToRegister && callbacks.registerDecorationMesh) {
        const std::optional<std::string> modelName =
            callbacks.registerDecorationMesh(*meshToRegister);
        if (modelName) {
            editor.setSelectedDecorationModel(*modelName);
            decorationRegistrationStatus_ =
                "Registered as " + *modelName + ".";
        } else {
            decorationRegistrationStatus_ =
                "Registration failed; see the asset log.";
        }
    }
    if (callbacks.decorationMeshStatus) {
        ImGui::TextDisabled(
            "%s", callbacks.decorationMeshStatus().c_str());
    }
    if (!decorationRegistrationStatus_.empty()) {
        ImGui::TextWrapped("%s", decorationRegistrationStatus_.c_str());
    }

#else
    (void)editor;
    (void)callbacks;
#endif
}

// The transform, point light and actions for whichever decoration is selected.
// Returns immediately when nothing is.
void LevelEditorDebugUi::drawSelectedDecorationInspector(LevelEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    const Level::Decoration* selected = editor.selectedDecoration();
    if (!selected || !editor.decorationEditable(*selected)) {
        return;
    }

    Level::Decoration edited = *selected;
    ImGui::Text("Transform: %s", edited.model.c_str());
    bool changed = ImGui::DragFloat3(
        "Translate",
        &edited.position.x,
        0.05f,
        -1000.0f,
        1000.0f,
        "%.3f");
    changed = ImGui::DragFloat3(
                  "Rotate",
                  &edited.rotationDegrees.x,
                  1.0f,
                  -3600.0f,
                  3600.0f,
                  "%.1f deg") ||
        changed;
    const Vec3 previousScale = edited.scale;
    const bool scaleChanged = ImGui::DragFloat3(
        "Scale",
        &edited.scale.x,
        0.02f,
        0.001f,
        100.0f,
        "%.3f");
    const bool meshDecoration = !TileDecorations::isTileDecoration(edited.model);
    if (scaleChanged && meshDecoration && decorationScaleAxesLocked_) {
        const float scale = edited.scale.x != previousScale.x ? edited.scale.x
            : edited.scale.y != previousScale.y ? edited.scale.y
                                               : edited.scale.z;
        edited.scale = { scale, scale, scale };
    }
    edited.scale.x = std::max(edited.scale.x, 0.001f);
    edited.scale.y = std::max(edited.scale.y, 0.001f);
    edited.scale.z = std::max(edited.scale.z, 0.001f);
    if (meshDecoration) {
        ImGui::Checkbox("Lock axis", &decorationScaleAxesLocked_);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Changing any scale axis sets X, Y and Z to the same value.");
        }
    }
    changed = scaleChanged || changed;
    if (changed) {
        (void)editor.updateSelectedDecoration(edited);
    }

    ImGui::Separator();
    ImGui::TextDisabled(
        "Up to %zu point lights are active in one view.",
        RenderFrameData::pointLightCapacity);
    bool hasPointLight = edited.pointLight.has_value();
    if (ImGui::Checkbox("Attach Point Light", &hasPointLight)) {
        edited.pointLight = hasPointLight
            ? std::optional<Level::Decoration::PointLight> {
                  Level::Decoration::PointLight {} }
            : std::nullopt;
        (void)editor.updateSelectedDecoration(edited);
    }
    if (edited.pointLight) {
        Level::Decoration::PointLight& light = *edited.pointLight;
        bool lightChanged = ImGui::ColorEdit3("Light Color", &light.color.x);
        lightChanged = ImGui::DragFloat(
                           "Intensity", &light.intensity, 0.05f,
                           0.0f, 100.0f, "%.2f") ||
            lightChanged;
        lightChanged = ImGui::DragFloat(
                           "Range", &light.range, 0.05f,
                           0.05f, 100.0f, "%.2f") ||
            lightChanged;
        lightChanged = ImGui::DragFloat3(
                           "Local Offset", &light.offset.x, 0.02f,
                           -100.0f, 100.0f, "%.3f") ||
            lightChanged;
        lightChanged = ImGui::Checkbox(
                           "Cast Shadows", &light.castsShadows) ||
            lightChanged;
        if (light.castsShadows) {
            lightChanged = ImGui::DragFloat(
                               "Shadow Bias (World Units)",
                               &light.shadowBias, 0.001f,
                               0.0f, 0.25f, "%.3f") ||
                lightChanged;
            lightChanged = ImGui::SliderFloat(
                               "Shadow Opacity", &light.shadowOpacity,
                               0.0f, 1.0f, "%.2f") ||
                lightChanged;
        }
        light.color.x = std::max(light.color.x, 0.0f);
        light.color.y = std::max(light.color.y, 0.0f);
        light.color.z = std::max(light.color.z, 0.0f);
        light.intensity = std::max(light.intensity, 0.0f);
        light.range = std::max(light.range, 0.05f);
        light.shadowBias = std::max(light.shadowBias, 0.0f);
        light.shadowOpacity = std::clamp(light.shadowOpacity, 0.0f, 1.0f);
        if (lightChanged) {
            (void)editor.updateSelectedDecoration(edited);
        }
    }

    if (ImGui::Button("Reset Transform")) {
        edited.rotationDegrees = {};
        edited.scale = { 1.0f, 1.0f, 1.0f };
        (void)editor.updateSelectedDecoration(edited);
    }
    ImGui::SameLine();
    if (ImGui::Button("Duplicate")) {
        (void)editor.duplicateSelectedDecoration();
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete")) {
        (void)editor.deleteSelectedDecoration();
    }
#else
    (void)editor;
#endif
}

void LevelEditorDebugUi::drawDecorationPalette(
    LevelEditor& editor,
    const Callbacks& callbacks)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    ImGui::TextUnformatted("Mesh Library");
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh") &&
        callbacks.refreshDecorationMeshes) {
        callbacks.refreshDecorationMeshes();
    }
    ImGui::InputTextWithHint(
        "##decoration_filter",
        "Filter mesh files",
        &decorationFilter_);

    drawDecorationMeshLibrary(editor, callbacks);
    ImGui::Separator();
    drawPlacedDecorations(editor, false);
#else
    (void)editor;
    (void)callbacks;
#endif
}

void LevelEditorDebugUi::drawTileDecorationPalette(
    LevelEditor& editor, const InputBindings& bindings, const Callbacks& callbacks)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    auto brush = editor.tileDecorationBrush();
    bool changed = false;
    const bool fenceKitAvailable = callbacks.assetManifest &&
        std::ranges::all_of(TileDecorations::catalog, [&](const auto& entry) {
            return entry.style != TileDecorations::Style::Fence ||
                callbacks.assetManifest().findModelIdByName(entry.model).has_value();
        }) && std::ranges::all_of(TileDecorations::fencePostModels, [&](auto model) {
            return callbacks.assetManifest().findModelIdByName(model).has_value();
        });
    ImGui::TextUnformatted("Style");
    const float styleRightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    for (const auto style : TileDecorations::styles) {
        if (style != TileDecorations::styles.front()) {
            const float radioWidth = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
                ImGui::CalcTextSize(TileDecorations::styleLabel(style).data()).x;
            if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + radioWidth <= styleRightEdge) {
                ImGui::SameLine();
            }
        }
        if (ImGui::RadioButton(TileDecorations::styleLabel(style).data(), brush.style == style)) {
            brush.style = style;
            changed = true;
        }
    }
    ImGui::TextUnformatted("Edge layout");
    for (const auto layout : TileDecorations::layouts) {
        if (ImGui::RadioButton(TileDecorations::layoutLabel(layout).data(), brush.layout == layout)) {
            brush.layout = layout;
            changed = true;
        }
    }
    ImGui::TextUnformatted("Variation");
    for (uint8_t variant = 0; variant < TileDecorations::variantCount; ++variant) {
        if (variant != 0) ImGui::SameLine();
        const std::string label = "Variation " + std::to_string(variant + 1);
        if (ImGui::RadioButton(label.c_str(), !brush.randomVariation && brush.variant == variant)) {
            brush.variant = variant;
            brush.randomVariation = false;
            changed = true;
        }
    }
    if (ImGui::RadioButton("Random", brush.randomVariation)) {
        brush.randomVariation = true;
        changed = true;
    }
    if (brush.randomVariation) {
        ImGui::SameLine();
        ImGui::TextDisabled("New variation after each placement");
    }
    if (brush.style == TileDecorations::Style::Fence) {
        ImGui::TextDisabled("Intact / crooked / missing slats / broken boards");
        ImGui::BeginDisabled(!fenceKitAvailable);
        if (ImGui::Button("Randomize Fences")) (void)editor.randomizeFences();
        ImGui::EndDisabled();
    }

    if (ImGui::Button("Rotate Left")) {
        brush.quarterTurns = (brush.quarterTurns + 3) % 4;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Rotate Right")) {
        brush.quarterTurns = (brush.quarterTurns + 1) % 4;
        changed = true;
    }
    if (changed) {
        editor.setTileDecorationBrush(brush);
        brush = editor.tileDecorationBrush();
    }
    ImGui::TextDisabled("%s: rotate brush while placing",
        actionBindingsDisplay(bindings, InputAction::EditorRotateTile).c_str());

    // The diagram follows world north (-Y), independent of camera rotation.
    const unsigned turns = brush.quarterTurns;
    const unsigned rotatedMask = TileDecorations::edgeMask(brush);
    constexpr std::array<const char*, 4> edgeNames { "North", "East", "South", "West" };
    std::string edges;
    for (std::size_t edge = 0; edge < edgeNames.size(); ++edge) {
        if ((rotatedMask & (1u << edge)) == 0) continue;
        if (!edges.empty()) edges += " + ";
        edges += edgeNames[edge];
    }
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const std::array<ImVec2, 4> corners {{
        { origin.x + 8.0f, origin.y + 8.0f },
        { origin.x + 64.0f, origin.y + 8.0f },
        { origin.x + 64.0f, origin.y + 64.0f },
        { origin.x + 8.0f, origin.y + 64.0f },
    }};
    auto* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(corners[0], corners[2], IM_COL32(70, 73, 61, 255), 3.0f);
    for (std::size_t edge = 0; edge < corners.size(); ++edge) {
        const bool decorated = (rotatedMask & (1u << edge)) != 0;
        drawList->AddLine(corners[edge], corners[(edge + 1) % corners.size()],
            decorated ? IM_COL32(159, 211, 91, 255) : IM_COL32(120, 124, 111, 255),
            decorated ? 5.0f : 1.0f);
    }
    ImGui::Dummy({ 72.0f, 72.0f });
    ImGui::SameLine();
    ImGui::TextWrapped("Edges: %s\nRotation: %u degrees", edges.c_str(), turns * 90);

    const auto model = editor.selectedTileDecorationModel();
    const bool available = callbacks.assetManifest &&
        callbacks.assetManifest().findModelIdByName(model).has_value() &&
        (brush.style != TileDecorations::Style::Fence || fenceKitAvailable);
    if (!available && brush.style == TileDecorations::Style::Fence && editor.placingDecoration()) {
        editor.cancelDecorationPlacement();
    }
    ImGui::BeginDisabled(!available);
    if (ImGui::Button("Place Selected")) editor.setTileDecorationBrush(brush);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!editor.placingDecoration());
    if (ImGui::Button("Cancel Placement")) editor.cancelDecorationPlacement();
    ImGui::EndDisabled();
    if (!available) {
        ImGui::TextWrapped("This decoration is missing from the asset manifest.");
    } else if (brush.style == TileDecorations::Style::Fence) {
        ImGui::TextWrapped("Click a stone or cliff wall. Exposed edges follow its bevels. "
            "Adjacent sections share posts; each slat section always has two posts. "
            "Rotate to choose the sides. With the layer locked, choose the wall's base layer.");
    } else {
        ImGui::TextWrapped("Click a tile to place. Click a placed decoration to select it. "
                           "Right-click deselects it. Place Selected resumes placement after canceling.");
    }
    ImGui::Separator();
    drawPlacedDecorations(editor, true);
#else
    (void)editor;
    (void)bindings;
    (void)callbacks;
#endif
}

void LevelEditorDebugUi::drawPlacedDecorations(LevelEditor& editor, bool tileDecorations)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    const auto matches = [&editor, tileDecorations](const Level::Decoration& decoration) {
        return TileDecorations::isTileDecoration(decoration.model) == tileDecorations &&
            editor.decorationEditable(decoration);
    };
    const auto count = static_cast<std::size_t>(std::ranges::count_if(editor.decorations(), matches));
    ImGui::Text(tileDecorations ? "Placed Tile Decorations (%zu)" : "Placed Meshes (%zu)", count);
    if (ImGui::BeginListBox(
            "##placed_decorations",
            ImVec2(-1.0f, 120.0f))) {
        for (std::size_t index = 0;
             index < editor.decorations().size();
             ++index) {
            const Level::Decoration& decoration =
                editor.decorations()[index];
            if (!matches(decoration)) continue;
            const std::string label =
                std::to_string(index + 1) + ": " + decoration.model;
            const bool selected =
                editor.selectedDecorationIndex() == index;
            if (ImGui::Selectable(label.c_str(), selected)) {
                (void)editor.selectDecoration(index);
            }
        }
        ImGui::EndListBox();
    }

    if (const auto* selected = editor.selectedDecoration(); selected && matches(*selected)) {
        drawSelectedDecorationInspector(editor);
    }
#else
    (void)editor;
    (void)tileDecorations;
#endif
}

void LevelEditorDebugUi::drawSelectorPalette(LevelEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (!editor.editingOverworld()) {
        ImGui::TextWrapped(
            "Screen selectors can only be authored in overworld.scr. "
            "Open it from the Overworld tab below.");
        return;
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Selector Assignments");
    ImGui::TextWrapped(
        "Click a flag on the map to select it, or select it in this list. "
        "Then choose its level and screen below.");
    ImGui::TextUnformatted("Map controls: click to place/select, D + click to delete");
    ImGui::Text("Flags (%zu)", editor.selectors().size());
    const auto& levels = editor.levelBrowserSnapshot();
    if (ImGui::BeginListBox("##screen_selectors", ImVec2(-1.0f, 130.0f))) {
        for (std::size_t index = 0; index < editor.selectors().size(); ++index) {
            const Level::ScreenSelector& selector = editor.selectors()[index];
            const std::string label =
                "Selector " + std::to_string(selector.id) + ": " +
                LevelEditor::selectorTargetLabel(selector, levels);
            const bool selected = editor.selectedSelectorIndex() == index;
            if (ImGui::Selectable(label.c_str(), selected)) {
                (void)editor.selectSelector(index);
            }
        }
        ImGui::EndListBox();
    }

    const Level::ScreenSelector* selected = editor.selectedSelector();
    if (!selected) {
        ImGui::TextDisabled(
            "Select a flag above to assign it to a puzzle screen.");
        return;
    }
    const uint32_t selectorId = selected->id;
    std::optional<LevelLocation> target = selected->target;
    const auto levelLabel = [](const LevelEditor::LevelDirectory& level) {
        return level.name.empty()
            ? "Level " + std::to_string(level.index + 1)
            : level.name;
    };
    const auto screenLabel = [](const LevelEditor::ScreenFile& screen) {
        return screen.name.empty()
            ? "Screen " + std::to_string(screen.index + 1)
            : screen.name;
    };

    ImGui::Separator();
    ImGui::Text("Assign Selector %u To", selectorId);
    ImGui::TextDisabled(
        "Current: %s",
        LevelEditor::selectorTargetLabel(*selected, levels).c_str());
    std::string levelPreview = "Unassigned";
    if (target) {
        const auto found = std::ranges::find(
            levels, target->level, &LevelEditor::LevelDirectory::index);
        if (found != levels.end()) {
            levelPreview = levelLabel(*found);
        } else {
            levelPreview = "Missing Level " +
                std::to_string(target->level + 1);
        }
    }
    if (ImGui::BeginCombo("Level", levelPreview.c_str())) {
        for (const LevelEditor::LevelDirectory& level : levels) {
            std::string label = levelLabel(level);
            const std::optional<OverworldScreenId> owner =
                editor.selectorLevelOwner(level.index);
            const bool blocked = owner &&
                owner != editor.overworldScreenId();
            if (blocked) {
                label += " (owned by overworld screen " +
                    std::to_string(*owner) + ")";
            }
            const bool current = target && target->level == level.index;
            ImGui::BeginDisabled(blocked);
            if (ImGui::Selectable(label.c_str(), current)) {
                target = LevelLocation {
                    .level = level.index,
                    .screen = level.screens.empty()
                        ? 0
                        : level.screens.front().index,
                };
                (void)editor.updateSelectedSelectorTarget(target);
            }
            ImGui::EndDisabled();
        }
        ImGui::EndCombo();
    }

    // Re-resolve after the level combo because updating the editor can
    // invalidate the pointer captured above.
    selected = editor.selectedSelector();
    target = selected ? selected->target : std::nullopt;
    const LevelEditor::LevelDirectory* targetLevel = nullptr;
    if (target) {
        const auto found = std::ranges::find(
            levels, target->level, &LevelEditor::LevelDirectory::index);
        if (found != levels.end()) {
            targetLevel = &*found;
        }
    }
    std::string screenPreview = "Unassigned";
    if (target && targetLevel) {
        const auto found = std::ranges::find(
            targetLevel->screens,
            target->screen,
            &LevelEditor::ScreenFile::index);
        screenPreview = found == targetLevel->screens.end()
            ? "Missing Screen " + std::to_string(target->screen + 1)
            : screenLabel(*found);
    }
    ImGui::BeginDisabled(targetLevel == nullptr);
    if (ImGui::BeginCombo("Screen", screenPreview.c_str())) {
        for (const LevelEditor::ScreenFile& screen : targetLevel->screens) {
            const std::string label = screenLabel(screen);
            const bool current = target && target->screen == screen.index;
            if (ImGui::Selectable(label.c_str(), current)) {
                (void)editor.updateSelectedSelectorTarget(LevelLocation {
                    .level = targetLevel->index,
                    .screen = screen.index,
                });
            }
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();

    if (ImGui::Button("Unassign")) {
        (void)editor.updateSelectedSelectorTarget(std::nullopt);
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete Selector")) {
        (void)editor.deleteSelectedSelector();
    }
#else
    (void)editor;
#endif
}

void LevelEditorDebugUi::drawFileBrowser(
    LevelEditor& editor,
    OverworldMapEditor& overworldEditor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    const auto drawRootSelector = [&]() {
        ImGui::InputText("Root", &browserRootBuffer_);
        ImGui::SameLine();
        if (ImGui::Button("Set Root") &&
            editor.setBrowserRoot(browserRootBuffer_)) {
            browserRootBuffer_ = editor.browserRoot().string();
        }
    };

    if (ImGui::BeginTabBar("LevelBrowserTabs")) {
        if (ImGui::BeginTabItem("Levels")) {
            drawRootSelector();
            drawActiveLevelsTab(editor);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Overworld")) {
            drawRootSelector();
            drawOverworldTab(editor, overworldEditor);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Deleted")) {
            drawRootSelector();
            drawDeletedLevelsTab(editor);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    drawDeleteLevelConfirmation(editor);
    drawPermanentDeleteConfirmation(editor);
    drawRenamePopup(editor);
#else
    (void)editor;
    (void)overworldEditor;
#endif
}

// The overworld tab's toolbar: reload, save, undo, redo, and the modified
// marker, each disabled when its action is unavailable.
void LevelEditorDebugUi::drawOverworldToolbar(
    OverworldMapEditor& overworldEditor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    ImGui::Text("Overworld Map%s", overworldEditor.dirty() ? " (modified)" : "");
    ImGui::SameLine();
    if (ImGui::Button("Reload Map")) {
        (void)overworldEditor.reload();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!overworldEditor.dirty());
    if (ImGui::Button("Save Map")) {
        (void)overworldEditor.save();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!overworldEditor.canUndo());
    if (ImGui::Button("Undo Map")) {
        (void)overworldEditor.undo();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!overworldEditor.canRedo());
    if (ImGui::Button("Redo Map")) {
        (void)overworldEditor.redo();
    }
    ImGui::EndDisabled();
#else
    (void)overworldEditor;
#endif
}

// The inspector for whichever screen is selected on the map: its slot, its
// file, and the actions that act on it.
void LevelEditorDebugUi::drawSelectedOverworldScreen(
    LevelEditor& editor, OverworldMapEditor& overworldEditor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (const auto selectedId = overworldEditor.selectedScreen()) {
        const OverworldScreenSpec* selected =
            overworldEditor.screen(*selectedId);
        if (selected) {
            ImGui::SeparatorText(
                ("Screen " + std::to_string(*selectedId)).c_str());
            const std::filesystem::path path =
                overworldEditor.screenPath(*selectedId);
            auto openSelectedScreen = [&]() {
                if (editor.overworldScreenId() == *selectedId) {
                    editor.setEditingDocument(true);
                    return true;
                }
                if (!std::filesystem::is_regular_file(path)) {
                    return false;
                }
                editor.selectDocument(path);
                if (!editor.openDocument(path)) {
                    return false;
                }
                syncDocumentPath(editor);
                return true;
            };
            if (ImGui::Button("Open Screen") &&
                std::filesystem::is_regular_file(path)) {
                (void)openSelectedScreen();
            }
            ImGui::SameLine();
            if (ImGui::Button("Delete Screen")) {
                (void)overworldEditor.deleteScreen(*selectedId);
            }

            ImGui::InputInt2("Move To Slot", overworldMoveSlot_);
            if (ImGui::Button("Move Screen")) {
                (void)overworldEditor.moveScreen(
                    *selectedId,
                    { overworldMoveSlot_[0], overworldMoveSlot_[1] });
            }

            ImGui::TextWrapped(
                "To add a neighboring screen, use the +N, +E, +S, or +W "
                "button around this screen's card above. During play, regular "
                "movement rules decide whether the player can cross an edge. "
                "Place exactly one Player tile across all overworld screens.");
        }
    }

#else
    (void)editor;
    (void)overworldEditor;
#endif
}

// What the tab reports after the map itself: screens deleted this frame, and
// the editor's status line.
void LevelEditorDebugUi::drawOverworldDeletionsAndStatus(
    OverworldMapEditor& overworldEditor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    const std::vector<OverworldScreenId> deleted =
        overworldEditor.deletedScreens();
    if (!deleted.empty()) {
        ImGui::SeparatorText("Deleted Screens");
        ImGui::InputInt2("Restore To Slot", overworldRestoreSlot_);
        for (OverworldScreenId id : deleted) {
            ImGui::PushID(static_cast<int>(id));
            ImGui::Text("Screen %u", static_cast<unsigned>(id));
            ImGui::SameLine();
            if (ImGui::SmallButton("Restore")) {
                (void)overworldEditor.restoreDeletedScreen(
                    id,
                    { overworldRestoreSlot_[0], overworldRestoreSlot_[1] });
            }
            ImGui::PopID();
        }
    }

    if (!overworldEditor.status().empty()) {
        ImGui::TextWrapped("%s", overworldEditor.status().c_str());
    }
#else
    (void)overworldEditor;
#endif
}

void LevelEditorDebugUi::drawOverworldTab(
    LevelEditor& editor,
    OverworldMapEditor& overworldEditor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    const std::filesystem::path root = editor.browserRoot().lexically_normal();
    if (overworldEditorRoot_.lexically_normal() != root) {
        overworldEditorRoot_ = root;
        std::optional<std::filesystem::path> runtimeRoot;
        if (editor.sourceLevelRoot().lexically_normal() == root) {
            runtimeRoot = editor.runtimeLevelRoot();
        }
        overworldEditor.initialize(root, runtimeRoot);
    }

    drawOverworldToolbar(overworldEditor);

    if (!overworldEditor.loaded()) {
        ImGui::TextWrapped("%s", overworldEditor.status().c_str());
        const std::filesystem::path legacyPath = root / "overworld.scr";
        if (std::filesystem::is_regular_file(legacyPath)) {
            ImGui::TextDisabled(
                "This project still uses legacy overworld.scr; migrate it "
                "before using the topology editor.");
        }
        return;
    }

    const std::vector<OverworldMapEditor::ScreenSummary> screens =
        overworldEditor.screens();
    auto openScreenForEditing =
        [&](const OverworldMapEditor::ScreenSummary& screen) {
            if (editor.overworldScreenId() == screen.id) {
                editor.setEditingDocument(true);
                return true;
            }
            if (!std::filesystem::is_regular_file(screen.path)) {
                return false;
            }
            editor.selectDocument(screen.path);
            if (!editor.openDocument(screen.path)) {
                return false;
            }
            syncDocumentPath(editor);
            return true;
        };
    auto slotOccupied = [&](OverworldSlot slot) {
        return std::ranges::any_of(
            screens,
            [&](const OverworldMapEditor::ScreenSummary& candidate) {
                return candidate.slot == slot;
            });
    };
    int minX = 0;
    int maxX = 0;
    int minY = 0;
    int maxY = 0;
    for (const auto& screen : screens) {
        minX = std::min(minX, screen.slot.x);
        maxX = std::max(maxX, screen.slot.x);
        minY = std::min(minY, screen.slot.y);
        maxY = std::max(maxY, screen.slot.y);
    }

    constexpr float cardWidth = 112.0f;
    constexpr float cardHeight = 62.0f;
    constexpr float gap = 58.0f;
    constexpr float margin = 42.0f;
    const float cellWidth = cardWidth + gap;
    const float cellHeight = cardHeight + gap;
    const ImVec2 canvasSize {
        margin * 2.0f + static_cast<float>(maxX - minX + 1) * cellWidth,
        margin * 2.0f + static_cast<float>(maxY - minY + 1) * cellHeight,
    };
    ImGui::TextDisabled(
        "Select a screen, then use its +N / +E / +S / +W controls to add a neighbor.");
    if (ImGui::BeginChild(
            "OverworldMapCanvas",
            ImVec2(0.0f, 250.0f),
            true,
            ImGuiWindowFlags_HorizontalScrollbar)) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::Dummy(canvasSize);
        auto cardPosition = [&](OverworldSlot slot) {
            return ImVec2 {
                origin.x + margin + static_cast<float>(slot.x - minX) * cellWidth,
                origin.y + margin + static_cast<float>(slot.y - minY) * cellHeight,
            };
        };
        for (const auto& screen : screens) {
            ImGui::PushID(static_cast<int>(screen.id));
            const ImVec2 position = cardPosition(screen.slot);
            ImGui::SetCursorScreenPos(position);
            if (screen.selected) {
                ImGui::PushStyleColor(
                    ImGuiCol_Button,
                    ImVec4(0.20f, 0.48f, 0.76f, 1.0f));
            }
            std::string label = "Screen " + std::to_string(screen.id) + "\n(" +
                std::to_string(screen.slot.x) + ", " +
                std::to_string(screen.slot.y) + ")  " +
                std::to_string(screen.selectorCount) + " flags";
            if (editor.hasInProgressDraft(screen.path)) {
                label += " *";
            }
            if (ImGui::Button(label.c_str(), ImVec2(cardWidth, cardHeight))) {
                (void)overworldEditor.selectScreen(screen.id);
                overworldMoveSlot_[0] = screen.slot.x;
                overworldMoveSlot_[1] = screen.slot.y;
            }
            const bool open = ImGui::IsItemHovered() &&
                ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            if (screen.selected) {
                ImGui::PopStyleColor();
            }
            if (open) {
                (void)openScreenForEditing(screen);
            }

            if (screen.selected) {
                const struct AddControl {
                    const char* label;
                    const char* tooltip;
                    int dx;
                    int dy;
                    ImVec2 offset;
                } controls[] {
                    { "+N", "Add screen north", 0, -1,
                        { cardWidth * 0.5f - 18.0f, -28.0f } },
                    { "+E", "Add screen east", 1, 0,
                        { cardWidth + 6.0f, cardHeight * 0.5f - 10.0f } },
                    { "+S", "Add screen south", 0, 1,
                        { cardWidth * 0.5f - 18.0f, cardHeight + 6.0f } },
                    { "+W", "Add screen west", -1, 0,
                        { -42.0f, cardHeight * 0.5f - 10.0f } },
                };
                for (const AddControl& control : controls) {
                    const OverworldSlot target {
                        screen.slot.x + control.dx,
                        screen.slot.y + control.dy,
                    };
                    ImGui::SetCursorScreenPos({
                        position.x + control.offset.x,
                        position.y + control.offset.y,
                    });
                    ImGui::BeginDisabled(slotOccupied(target));
                    if (ImGui::SmallButton(control.label)) {
                        (void)overworldEditor.addAdjacentScreen(
                            screen.id, target);
                    }
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::SetTooltip(
                            "%s%s",
                            control.tooltip,
                            slotOccupied(target) ? " (slot occupied)" : "");
                    }
                }
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    if (editor.editingOverworld()) {
        bool showNeighbors = editor.showOverworldNeighbors();
        if (ImGui::Checkbox("Show Neighboring Screens", &showNeighbors)) {
            editor.setShowOverworldNeighbors(showNeighbors);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Shows adjacent cardinal and diagonal screens as read-only "
                "context. Camera framing and editing remain limited to the "
                "current screen.");
        }
    }

    drawSelectedOverworldScreen(editor, overworldEditor);
    drawOverworldDeletionsAndStatus(overworldEditor);
#else
    (void)editor;
    (void)overworldEditor;
#endif
}

void LevelEditorDebugUi::drawActiveLevelsTab(LevelEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    SOKOBAN_PROFILE_SCOPE("Editor.Draw level browser");
    const auto& levels = editor.levelBrowserSnapshot();
    bool browserChanged = false;

    if (ImGui::BeginChild("ActiveLevelFiles", ImVec2(0.0f, 210.0f), true)) {
        if (levels.empty() && ImGui::Button("+ Level")) {
            editor.addLevelAt(0);
            syncDocumentPath(editor);
            browserChanged = true;
        }

        for (const LevelEditor::LevelDirectory& level : levels) {
            if (browserChanged) {
                break;
            }

            ImGui::PushID(level.path.string().c_str());
            const bool selectedLevel = editor.documentPath().parent_path() == level.path;
            ImGui::SetNextItemOpen(selectedLevel, ImGuiCond_Once);
            const std::string levelLabel = level.name.empty()
                ? level.path.filename().string()
                : level.path.filename().string() + ": " + level.name;
            const bool levelOpen = ImGui::TreeNodeEx(
                levelLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
            ImGui::SameLine();
            if (ImGui::SmallButton("Rename")) {
                pendingRenameLevel_ = level;
                pendingRenameScreen_.reset();
                renameBuffer_ = level.name;
                renamePopupOpen_ = true;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("+ Before")) {
                editor.addLevelAt(level.index);
                syncDocumentPath(editor);
                browserChanged = true;
            }
            ImGui::SameLine();
            if (!browserChanged && ImGui::SmallButton("+ After")) {
                editor.addLevelAt(level.index + 1);
                syncDocumentPath(editor);
                browserChanged = true;
            }
            ImGui::SameLine();
            if (!browserChanged && ImGui::SmallButton("Delete")) {
                pendingDeleteLevel_ = level;
                deleteLevelConfirmationOpen_ = true;
                browserChanged = true;
            }

            if (levelOpen) {
                if (!browserChanged && ImGui::BeginTable("Screens", 5, ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Screen");
                    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, 58.0f);
                    ImGui::TableSetupColumn("Before", ImGuiTableColumnFlags_WidthFixed, 70.0f);
                    ImGui::TableSetupColumn("After", ImGuiTableColumnFlags_WidthFixed, 70.0f);
                    ImGui::TableSetupColumn("Delete", ImGuiTableColumnFlags_WidthFixed, 58.0f);

                    for (const LevelEditor::ScreenFile& screen : level.screens) {
                        if (browserChanged) {
                            break;
                        }

                        ImGui::PushID(screen.path.string().c_str());
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        std::string screenLabel = screen.name.empty()
                            ? screen.path.filename().string()
                            : screen.path.filename().string() + ": " + screen.name;
                        if (editor.hasInProgressDraft(screen.path)) {
                            screenLabel += " *";
                        }
                        if (ImGui::Selectable(
                                screenLabel.c_str(),
                                screen.path == editor.documentPath(),
                                ImGuiSelectableFlags_AllowDoubleClick)) {
                            editor.selectDocument(screen.path);
                            if (ImGui::IsMouseDoubleClicked(
                                    ImGuiMouseButton_Left)) {
                                (void)editor.openDocument(screen.path);
                            }
                            syncDocumentPath(editor);
                        }

                        ImGui::TableSetColumnIndex(1);
                        if (ImGui::SmallButton("Rename")) {
                            pendingRenameLevel_ = level;
                            pendingRenameScreen_ = screen.index;
                            renameBuffer_ = screen.name;
                            renamePopupOpen_ = true;
                        }
                        ImGui::TableSetColumnIndex(2);
                        if (ImGui::SmallButton("+ Before")) {
                            editor.addScreenAt(level, screen.index);
                            syncDocumentPath(editor);
                            browserChanged = true;
                        }
                        ImGui::TableSetColumnIndex(3);
                        if (!browserChanged && ImGui::SmallButton("+ After")) {
                            editor.addScreenAt(level, screen.index + 1);
                            syncDocumentPath(editor);
                            browserChanged = true;
                        }
                        ImGui::TableSetColumnIndex(4);
                        if (!browserChanged && ImGui::SmallButton("Delete")) {
                            editor.deleteScreen(level, screen.index);
                            syncDocumentPath(editor);
                            browserChanged = true;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
#else
    (void)editor;
#endif
}

void LevelEditorDebugUi::drawDeletedLevelsTab(LevelEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    const auto& deletedLevels = editor.deletedLevelBrowserSnapshot();
    if (deletedLevels.empty()) {
        ImGui::TextUnformatted("No deleted levels.");
        return;
    }

    bool browserChanged = false;
    if (ImGui::BeginChild("DeletedLevelFiles", ImVec2(0.0f, 210.0f), true)) {
        for (const LevelEditor::LevelDirectory& deletedLevel : deletedLevels) {
            if (browserChanged) {
                break;
            }

            ImGui::PushID(deletedLevel.path.string().c_str());
            const bool levelOpen = ImGui::TreeNodeEx(deletedLevel.path.filename().string().c_str(), ImGuiTreeNodeFlags_DefaultOpen);
            ImGui::SameLine();
            if (ImGui::Button("Restore")) {
                editor.restoreDeletedLevel(deletedLevel.path);
                syncDocumentPath(editor);
                browserChanged = true;
            }
            ImGui::SameLine();
            if (!browserChanged && ImGui::Button("Permanently Delete")) {
                pendingPermanentDeletePath_ = deletedLevel.path;
                permanentDeleteConfirmationOpen_ = true;
                browserChanged = true;
            }

            if (levelOpen) {
                if (!browserChanged && deletedLevel.screens.empty()) {
                    ImGui::TextUnformatted("No screens.");
                }
                if (!browserChanged && ImGui::BeginTable("DeletedScreens", 2, ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Screen");
                    ImGui::TableSetupColumn("Delete", ImGuiTableColumnFlags_WidthFixed, 126.0f);
                    for (const LevelEditor::ScreenFile& screen : deletedLevel.screens) {
                        if (browserChanged) {
                            break;
                        }
                        ImGui::PushID(screen.path.string().c_str());
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::TextUnformatted(screen.path.filename().string().c_str());
                        ImGui::TableSetColumnIndex(1);
                        if (ImGui::SmallButton("Permanently Delete")) {
                            pendingPermanentDeletePath_ = screen.path;
                            permanentDeleteConfirmationOpen_ = true;
                            browserChanged = true;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
#else
    (void)editor;
#endif
}

void LevelEditorDebugUi::drawRenamePopup(LevelEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    constexpr const char* popupName = "Name Level or Screen";
    if (renamePopupOpen_) {
        ImGui::OpenPopup(popupName);
    }

    if (ImGui::BeginPopupModal(
            popupName,
            &renamePopupOpen_,
            ImGuiWindowFlags_AlwaysAutoResize)) {
        const bool namingScreen = pendingRenameScreen_.has_value();
        ImGui::TextUnformatted(
            namingScreen ? "Screen name" : "Level name");
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        const bool submitted = ImGui::InputText(
            "##level_name",
            &renameBuffer_,
            ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::TextDisabled(
            "Leave blank to use the numbered default.");

        if (submitted || ImGui::Button("Save", ImVec2(90.0f, 0.0f))) {
            if (pendingRenameLevel_) {
                if (pendingRenameScreen_) {
                    editor.renameScreen(
                        *pendingRenameLevel_,
                        *pendingRenameScreen_,
                        renameBuffer_);
                } else {
                    editor.renameLevel(*pendingRenameLevel_, renameBuffer_);
                }
            }
            pendingRenameLevel_.reset();
            pendingRenameScreen_.reset();
            renamePopupOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f))) {
            pendingRenameLevel_.reset();
            pendingRenameScreen_.reset();
            renamePopupOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
#else
    (void)editor;
#endif
}

void LevelEditorDebugUi::drawDeleteLevelConfirmation(LevelEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    constexpr const char* popupName = "Delete Level?";
    if (deleteLevelConfirmationOpen_) {
        ImGui::OpenPopup(popupName);
    }

    if (ImGui::BeginPopupModal(popupName, &deleteLevelConfirmationOpen_, ImGuiWindowFlags_AlwaysAutoResize)) {
        const std::filesystem::path path = pendingDeleteLevel_ ? pendingDeleteLevel_->path : std::filesystem::path {};
        ImGui::Text("Delete %s?", path.filename().string().c_str());
        ImGui::TextUnformatted("The level will be moved to the Deleted tab.");
        ImGui::Separator();
        if (ImGui::Button("Delete", ImVec2(90.0f, 0.0f))) {
            if (pendingDeleteLevel_) {
                editor.deleteLevel(*pendingDeleteLevel_);
                syncDocumentPath(editor);
            }
            pendingDeleteLevel_.reset();
            deleteLevelConfirmationOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f))) {
            pendingDeleteLevel_.reset();
            deleteLevelConfirmationOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
#else
    (void)editor;
#endif
}

void LevelEditorDebugUi::drawPermanentDeleteConfirmation(LevelEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    constexpr const char* popupName = "Permanently Delete?";
    if (permanentDeleteConfirmationOpen_) {
        ImGui::OpenPopup(popupName);
    }

    if (ImGui::BeginPopupModal(popupName, &permanentDeleteConfirmationOpen_, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Permanently delete %s?", pendingPermanentDeletePath_.filename().string().c_str());
        ImGui::TextUnformatted("This cannot be restored from the Deleted tab.");
        ImGui::Separator();
        if (ImGui::Button("Delete Forever", ImVec2(120.0f, 0.0f))) {
            (void)editor.permanentlyDelete(pendingPermanentDeletePath_);
            pendingPermanentDeletePath_.clear();
            permanentDeleteConfirmationOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f))) {
            pendingPermanentDeletePath_.clear();
            permanentDeleteConfirmationOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
#else
    (void)editor;
#endif
}

} // namespace sokoban
