#include "engine/PuzzleEditorDebugUi.hpp"
#include "engine/InputBindings.hpp"
#include "engine/PuzzleEditorDebugUiParts.hpp"

#include "engine/ArenaText.hpp"
#include "engine/Paths.hpp"
#include "engine/Profiler.hpp"
#include "engine/SplatPainter.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>

// The window as a whole, and the sections that are about the whole board.
// PuzzleEditorDebugUiLighting, Ground, Tiles, Devices, Decorations and Files
// have the others.
namespace sokoban {

using namespace editorWindow;

void PuzzleEditorDebugUi::initialize(const PuzzleEditor& editor)
{
    moodDraft_.reset();
    syncDocumentPath(editor);
    browserRootBuffer_ = editor.browserRoot().string();
    requestedWidth_ = editor.requestedWidth();
    requestedHeight_ = editor.requestedHeight();
    overworldEditorRoot_ = normalizedPath(editor.sourceCampaignRoot());
    selectedToolTab_.reset();
}

void PuzzleEditorDebugUi::syncDocumentPath(const PuzzleEditor& editor)
{
    filePathBuffer_ = editor.documentPath().string();
}

std::string_view PuzzleEditorDebugUi::keysFor(const InputBindings& bindings, InputAction action)
{
    return actionBindingsDisplay(bindings, action, frameText_);
}

void PuzzleEditorDebugUi::draw(
    PuzzleEditor& editor,
    OverworldMapEditor& overworldEditor,
    SplatPainter& painter,
    const InputBindings& bindings,
    const Callbacks& callbacks,
    BoardLighting defaultLighting,
    MoodLibrary* moodLibrary,
    const LightingPalette& defaultPalette)
{
    SOKOBAN_PROFILE_SCOPE("Editor.Draw panel");
    frameText_.reset();
    if (callbacks.resumeCampaign &&
        (editor.editingDocument() || editor.playingDraft()) &&
        ImGui::Button("Resume Campaign")) {
        callbacks.resumeCampaign();
    }
    drawDocument(editor, overworldEditor, bindings, callbacks);
    ImGui::Separator();
    drawFileBrowser(editor, overworldEditor);
    ImGui::Separator();
    drawBoardSize(editor);
    ImGui::Separator();
    drawCamera(editor);
    drawBoardLighting(editor, defaultLighting, moodLibrary, defaultPalette);
    ImGui::Separator();
    drawLayers(editor);
    drawTools(editor, bindings, callbacks);
    ImGui::Separator();
    drawGroundPaint(editor, painter, callbacks);
    if (!editor.status().empty()) {
        ImGui::Separator();
        paragraph(editor.status());
    }
    ImGui::Separator();
    drawEditingHelp(bindings);
}

void PuzzleEditorDebugUi::drawDocument(PuzzleEditor& editor, const OverworldMapEditor& overworldEditor,
    const InputBindings& bindings, const Callbacks& callbacks)
{
    text("Document");
    ImGui::SameLine();
    text(editor.dirty() ? "modified" : "clean");
    ImGui::InputText("Path", &filePathBuffer_);

    if (ImGui::Button("Load") && editor.openDocument(filePathBuffer_)) syncDocumentPath(editor);
    ImGui::SameLine();
    if (ImGui::Button("Save") && editor.saveDocument(filePathBuffer_)) syncDocumentPath(editor);
    if (ImGui::IsItemHovered()) {
        const auto keys = keysFor(bindings, InputAction::EditorSave);
        ImGui::SetTooltip("%.*s saves to the file the document came from.", static_cast<int>(keys.size()), keys.data());
    }
    ImGui::SameLine();
    if (ImGui::Button("Play Draft")) {
        if (auto puzzle = editor.beginDraftPlayback(&overworldEditor); puzzle && callbacks.playDraft) {
            callbacks.playDraft(std::move(*puzzle));
        }
    }
    if (ImGui::IsItemHovered()) {
        const auto play = keysFor(bindings, InputAction::EditorPlayDraft);
        const auto fromCursor = keysFor(bindings, InputAction::EditorPlayFromCursor);
        ImGui::SetTooltip(
            "%.*s plays the draft and returns here.\n"
            "%.*s plays with the hero moved to the cursor.",
            static_cast<int>(play.size()), play.data(), static_cast<int>(fromCursor.size()), fromCursor.data());
    }
    if (button("Undo", editor.canUndo())) (void)editor.tryUndoEdit();
    ImGui::SameLine();
    if (button("Redo", editor.canRedo())) (void)editor.tryRedoEdit();
}

void PuzzleEditorDebugUi::drawBoardSize(PuzzleEditor& editor)
{
    ImGui::Text("View: %s", editor.editingDocument() ? "editing draft" : editor.playingDraft() ? "playing draft" : "current board");
    ImGui::Checkbox("Show Debug View", &showDebugView_);
    tooltip(
        "Shared-color outlines and dotted links; elevator stops and cart cycles; "
        "turret sightlines, conveyor directions and configurable-block coordinates.\n"
        "Arrows show travel direction; circles mark stops. Hidden layers follow the layer lock.");
    ImGui::BeginDisabled(editor.editingOverworld());
    const bool widthChanged = ImGui::InputInt("Width", &requestedWidth_);
    const bool heightChanged = ImGui::InputInt("Height", &requestedHeight_);
    if (widthChanged || heightChanged) {
        editor.setRequestedSize(requestedWidth_, requestedHeight_);
        requestedWidth_ = editor.requestedWidth();
        requestedHeight_ = editor.requestedHeight();
    }
    if (ImGui::Button("New")) editor.newDocument(requestedWidth_, requestedHeight_);
    ImGui::SameLine();
    if (ImGui::Button("Resize")) editor.resizeDocument(requestedWidth_, requestedHeight_);
    ImGui::EndDisabled();
    if (editor.editingOverworld()) note("Screen size is fixed by the active overworld layout.");
}

void PuzzleEditorDebugUi::drawCamera(PuzzleEditor& editor)
{
    if (!ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen)) return;
    CameraAngles angles = editor.cameraAngles().value_or(CameraAngles {});
    const auto apply = [&] { editor.setCameraAngles(angles); };
    screenAngle(editor, "Tilt", angles.pitchDegrees, 0.0f, CameraAngles::maximumPitchDegrees, apply);
    tooltip("0 degrees looks straight down; larger angles lower the camera.");
    screenAngle(editor, "Rotation", angles.yawDegrees, -180.0f, 180.0f, apply);
    if (button("Reset Camera To Default", editor.cameraAngles().has_value())) {
        editor.endStroke();
        editor.setCameraAngles(std::nullopt);
    }
    // The overworld's own camera frames its screens.
    ImGui::BeginDisabled(editor.editingOverworld());
    bool fixedZoom = editor.zoom().has_value();
    const BoardZoom automaticZoom = editor.automaticZoom();
    if (ImGui::Checkbox("Fixed Zoom", &fixedZoom)) {
        editor.endStroke();
        editor.setZoom(fixedZoom ? std::optional { automaticZoom } : std::nullopt);
    }
    ImGui::SetItemTooltip("Keeps the board framed as it is now while tiles are added around it.");
    BoardZoom zoom = editor.zoom().value_or(automaticZoom);
    const auto range = zoom.tileRange(automaticZoom);
    float tiles = zoom.framedTiles();
    screenSlider(editor, "Zoom Size", tiles, range.least, range.most, "%.1f tiles", [&] {
        zoom.setFramedTiles(tiles);
        editor.setZoom(zoom);
    });
    ImGui::EndDisabled();
    note("Saved with this board. Preview updates live.");
}

void PuzzleEditorDebugUi::drawLayers(PuzzleEditor& editor)
{
    const int depth = static_cast<int>(editor.documentDepth());
    int layer = static_cast<int>(editor.activeLayer());
    ImGui::Text("Layer %d of %d", layer + 1, depth);
    if (ImGui::SliderInt("Current Layer", &layer, 0, std::max(depth - 1, 0))) editor.setActiveLayer(layer);
    bool water = editor.waterLayer() == editor.activeLayer();
    if (ImGui::Checkbox("Water On This Layer", &water)) {
        editor.setWaterLayer(water ? std::optional(editor.activeLayer()) : std::nullopt);
    }
    if (editor.waterLayer() && editor.waterLayer() != editor.activeLayer()) {
        ImGui::TextDisabled("Water is on layer %d.", static_cast<int>(*editor.waterLayer()) + 1);
    }
    bool locked = editor.layerLocked();
    if (ImGui::Checkbox("Lock Edits To Current Layer", &locked)) editor.setLayerLocked(locked);
    if (ImGui::Button("+ Layer Below")) editor.addLayerBelow();
    ImGui::SameLine();
    if (ImGui::Button("+ Layer Above")) editor.addLayerAbove();
    ImGui::SameLine();
    if (ImGui::Button("Delete Layer")) editor.deleteActiveLayer();
}

// A tab for each tool. The tab in front and the editor's tool follow each other.
void PuzzleEditorDebugUi::drawTools(
    PuzzleEditor& editor, const InputBindings& bindings, const Callbacks& callbacks)
{
    using Tool = PuzzleEditor::Tool;
    if (editor.editingOverworld() && editor.tool() != Tool::Selectors &&
        ImGui::Button("Assign Puzzles To Flags...")) {
        editor.setTool(Tool::Selectors);
    }
    const Tool requested = editor.tool();
    const bool selectRequested = selectedToolTab_ != requested;
    selectedToolTab_ = requested;
    if (!ImGui::BeginTabBar("PuzzleEditorToolTabs")) return;
    const auto tab = [&](const char* label, Tool tool, const auto& drawTab) {
        const bool select = selectRequested && requested == tool;
        if (!ImGui::BeginTabItem(label, nullptr, select ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None)) return;
        // While a programmatic selection is queued, ImGui can expose the old
        // tab's contents for one frame. Do not let that stale tab overwrite
        // the requested tool before the new selection becomes visible.
        if (!selectRequested || requested == tool) {
            selectedToolTab_ = tool;
            if (editor.tool() != tool) editor.setTool(tool);
        }
        drawTab();
        ImGui::EndTabItem();
    };
    tab("Tiles", Tool::Tiles, [&] { drawTilePalette(editor, bindings, callbacks); });
    tab("Mesh Decorations", Tool::Decorations, [&] { drawDecorationPalette(editor, callbacks); });
    tab("Tile Decorations", Tool::TileDecorations, [&] { drawTileDecorationPalette(editor, bindings, callbacks); });
    tab("Puzzle Selectors", Tool::Selectors, [&] { drawSelectorPalette(editor); });
    ImGui::EndTabBar();
}

void PuzzleEditorDebugUi::drawEditingHelp(const InputBindings& bindings)
{
    if (!ImGui::CollapsingHeader("Tile Editing Controls", ImGuiTreeNodeFlags_DefaultOpen)) return;
    SOKOBAN_PROFILE_SCOPE("Editor.Draw editing controls");
    // Each line starts with the keys of its action, if it has one.
    struct Line {
        std::optional<InputAction> action;
        const char* text;
    };
    using enum InputAction;
    static constexpr Line lines[] {
        { {}, "Click: paint above the resolved tile" },
        { EditorReplaceTile, " + click: replace the resolved tile" },
        { EditorMoveTile, " + click twice: select and move any tile object, including flags" },
        { EditorDeleteTile, " + click: delete the resolved tile" },
        { Undo, ": undo the latest editor change" },
        { EditorRotateTile, ": rotate the active tile brush clockwise by 90 degrees" },
        { {}, "Drag: paint (or delete) every tile the pointer crosses; the whole drag is one undo step" },
        { EditorStraightLine, " + drag: stay on the starting row or column" },
        { EditorPickTile,
            " + click: eyedropper (the cursor turns into one) - pick up "
            "the tile under the pointer, and the link color of a pressure "
            "plate, gate, rotator, lock plate, piston or minecart" },
        { EditorPaintLinkColor,
            " + click or drag: link-color brush (the cursor turns into a "
            "brush dipped in the link color) - give each pressure plate, button, lever, "
            "gate, rotator, lock plate, piston or minecart touched the active link color; the "
            "whole drag is one undo step" },
        { {},
            "While either is held it is the only thing a click does, in any "
            "tool: nothing is placed, deleted, moved or ground-painted, and "
            "the tile preview is hidden" },
        { EditorRedo, ": redo" },
        { BrushSmaller, ": smaller ground paint brush" },
        { BrushLarger, ": larger ground paint brush" },
        { BrushSofter, ": softer ground paint brush" },
        { BrushHarder, ": harder ground paint brush" },
        { BrushSwapTexture, ": back to the texture painted with before" },
        { {},
            "While painting a blend mask, the eyedropper picks the texture under the pointer, the straight "
            "drag key and a click draw a line from the last stroke, the next tool key goes through the paint "
            "tools, rotate turns the brush, and the first four recent tile keys choose the texture" },
        { EditorSave, ": save the document (or the ground paint)" },
        { EditorPlayDraft, ": play the draft, and again to return" },
        { EditorPlayFromCursor, ": play with the hero moved to the pointer" },
        { EditorLayerUp, ": next layer up" },
        { EditorLayerDown, ": next layer down" },
        { EditorToggleLayerLock, ": lock edits to the layer" },
        { EditorCycleTool, ": next tool" },
    };
    const auto bullet = [&](std::initializer_list<TextPiece> pieces) {
        const auto line = joinText(frameText_, pieces);
        ImGui::BulletText("%.*s", static_cast<int>(line.size()), line.data());
    };
    for (const Line& line : lines) bullet({ line.action ? keysFor(bindings, *line.action) : "", line.text });
    bullet({ keysFor(bindings, EditorGizmoTranslate), " / ", keysFor(bindings, EditorGizmoRotate), " / ",
        keysFor(bindings, EditorGizmoScale), ": gizmo move / rotate / scale" });
    bullet({ keysFor(bindings, editorRecentTileAction(0)), " ... ",
        keysFor(bindings, editorRecentTileAction(editorRecentTileActionCount - 1)), ": recent tiles" });
    note(
        "Rebind these under Options > Controls > Editor Controls. "
        "Click the game view first if a panel has keyboard focus.");
}

} // namespace sokoban
