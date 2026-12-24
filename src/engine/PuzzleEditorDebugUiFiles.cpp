#include "engine/PuzzleEditorDebugUi.hpp"
#include "engine/PuzzleEditorDebugUiParts.hpp"

#include "engine/Lookup.hpp"
#include "engine/Math.hpp"
#include "engine/Paths.hpp"
#include "engine/Profiler.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>

// The project's puzzles, its overworld screens, and what was deleted.
namespace sokoban {

using namespace editorWindow;

namespace {

constexpr ImVec2 screenCardSize { 112.0f, 62.0f };

// Around the selected screen's card, a button for each side with no neighbor.
void drawAddScreenButtons(
    OverworldMapEditor& map, const OverworldMapEditor::ScreenSummary& screen, ImVec2 card)
{
    constexpr ImVec2 size = screenCardSize;
    static constexpr struct {
        const char* label;
        const char* tooltip;
        ImVec2 offset;
    } sides[] {
        { "+N", "Add screen north", { size.x * 0.5f - 18.0f, -28.0f } },
        { "+E", "Add screen east", { size.x + 6.0f, size.y * 0.5f - 10.0f } },
        { "+S", "Add screen south", { size.x * 0.5f - 18.0f, size.y + 6.0f } },
        { "+W", "Add screen west", { -42.0f, size.y * 0.5f - 10.0f } },
    };
    for (std::size_t side = 0; side < sideOffsets.size(); ++side) {
        const auto& [label, explanation, offset] = sides[side];
        const OverworldSlot slot { screen.slot.x + sideOffsets[side].x, screen.slot.y + sideOffsets[side].y };
        const bool occupied = contains(map.screens(), slot, &OverworldMapEditor::ScreenSummary::slot);
        ImGui::SetCursorScreenPos({ card.x + offset.x, card.y + offset.y });
        ImGui::BeginDisabled(occupied);
        if (ImGui::SmallButton(label)) (void)map.addAdjacentScreen(screen.id, slot);
        ImGui::EndDisabled();
        tooltip(occupied ? Label("%s (slot occupied)", explanation) : Label("%s", explanation),
            ImGuiHoveredFlags_AllowWhenDisabled);
    }
}

// Its name, or that of its file.
Label puzzleLabel(const PuzzleEditor::PuzzleFile& puzzle)
{
    return puzzle.name.empty() ? Label("puzzle%d.scr", puzzle.id.value) : Label("%s", puzzle.name.c_str());
}

} // namespace

void PuzzleEditorDebugUi::drawFileBrowser(PuzzleEditor& editor, OverworldMapEditor& overworldEditor)
{
    const auto tab = [&](const char* label, const auto& drawTab) {
        if (!ImGui::BeginTabItem(label)) return;
        ImGui::InputText("Root", &browserRootBuffer_);
        ImGui::SameLine();
        if (ImGui::Button("Set Root") && editor.setBrowserRoot(browserRootBuffer_)) {
            browserRootBuffer_ = editor.browserRoot().string();
        }
        drawTab();
        ImGui::EndTabItem();
    };
    if (ImGui::BeginTabBar("PuzzleBrowserTabs")) {
        tab("Puzzles", [&] { drawActivePuzzles(editor); });
        tab("Overworld", [&] { drawOverworld(editor, overworldEditor); });
        tab("Deleted", [&] { drawDeletedPuzzles(editor); });
        ImGui::EndTabBar();
    }
    if (puzzleDialog_) drawPuzzleDialog(editor);
}

void PuzzleEditorDebugUi::drawActivePuzzles(PuzzleEditor& editor)
{
    SOKOBAN_PROFILE_SCOPE("Editor.Draw puzzle browser");
    if (ImGui::Button("New Puzzle")) {
        editor.addPuzzle();
        syncDocumentPath(editor);
    }
    if (ImGui::BeginChild("PuzzleFiles", { 0.0f, 210.0f }, true) &&
        ImGui::BeginTable("Puzzles", 3, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Puzzle");
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, 58.0f);
        ImGui::TableSetupColumn("Delete", ImGuiTableColumnFlags_WidthFixed, 58.0f);
        for (const auto& puzzle : editor.puzzleBrowserSnapshot()) {
            ImGui::PushID(puzzle.id.value);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            Label label = puzzleLabel(puzzle);
            if (editor.hasInProgressDraft(puzzle.path)) label.append("%s", " *");
            if (ImGui::Selectable(label, puzzle.path == editor.documentPath(), ImGuiSelectableFlags_AllowDoubleClick)) {
                editor.selectDocument(puzzle.path);
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) (void)editor.openDocument(puzzle.path);
                syncDocumentPath(editor);
            }
            ImGui::TableSetColumnIndex(1);
            if (ImGui::SmallButton("Rename")) {
                puzzleDialog_ = { PuzzleDialog::Action::Rename, puzzle, puzzle.name };
            }
            ImGui::TableSetColumnIndex(2);
            if (ImGui::SmallButton("Delete")) {
                puzzleDialog_ = { PuzzleDialog::Action::Delete, puzzle, {} };
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void PuzzleEditorDebugUi::drawDeletedPuzzles(PuzzleEditor& editor)
{
    const auto& puzzles = editor.deletedPuzzleBrowserSnapshot();
    if (puzzles.empty()) text("No deleted puzzles.");
    for (const auto& puzzle : puzzles) {
        ImGui::PushID(puzzle.id.value);
        text(static_cast<const char*>(puzzleLabel(puzzle)));
        ImGui::SameLine();
        if (ImGui::SmallButton("Restore")) {
            editor.restoreDeletedPuzzle(puzzle.path);
            syncDocumentPath(editor);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Permanently Delete")) {
            puzzleDialog_ = { PuzzleDialog::Action::DeleteForever, puzzle, {} };
        }
        ImGui::PopID();
    }
}

// The question asked before a puzzle is renamed or deleted.
void PuzzleEditorDebugUi::drawPuzzleDialog(PuzzleEditor& editor)
{
    using Action = PuzzleDialog::Action;
    PuzzleDialog& dialog = *puzzleDialog_;
    const Action action = dialog.action;
    const char* title = action == Action::Rename ? "Name Puzzle"
        : action == Action::Delete ? "Delete Puzzle?" : "Permanently Delete?";
    ImGui::OpenPopup(title);
    bool open = true;
    if (!ImGui::BeginPopupModal(title, &open, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (!open) puzzleDialog_.reset();
        return;
    }
    bool confirmed = false;
    if (action == Action::Rename) {
        text("Puzzle name");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        confirmed = ImGui::InputText("##puzzle_name", &dialog.name, ImGuiInputTextFlags_EnterReturnsTrue);
        note("Leave blank to use the numbered default.");
    } else {
        const int id = dialog.puzzle.id.value;
        if (action == Action::Delete) {
            ImGui::Text("Delete puzzle%d.scr?", id);
            text("The puzzle will be moved to the Deleted tab.");
        } else {
            ImGui::Text("Permanently delete puzzle%d.scr?", id);
            text("This cannot be restored from the Deleted tab.");
        }
        ImGui::Separator();
    }
    confirmed = confirmed || (action == Action::Rename ? ImGui::Button("Save", { 90.0f, 0.0f })
        : action == Action::Delete ? ImGui::Button("Delete", { 90.0f, 0.0f })
                                   : ImGui::Button("Delete Forever", { 120.0f, 0.0f }));
    if (confirmed) {
        if (action == Action::Rename) editor.renamePuzzle(dialog.puzzle, dialog.name);
        if (action == Action::Delete) editor.deletePuzzle(dialog.puzzle);
        if (action == Action::Delete) syncDocumentPath(editor);
        if (action == Action::DeleteForever) (void)editor.permanentlyDelete(dialog.puzzle.path);
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", { 90.0f, 0.0f }) || confirmed) {
        ImGui::CloseCurrentPopup();
        puzzleDialog_.reset();
    }
    ImGui::EndPopup();
}

// The overworld tab: the map of its screens, and the selected screen.
void PuzzleEditorDebugUi::drawOverworld(PuzzleEditor& editor, OverworldMapEditor& map)
{
    if (overworldEditorRoot_ != editor.browserRoot()) {
        overworldEditorRoot_ = editor.browserRoot();
        map.initialize(overworldEditorRoot_, samePath(editor.sourceCampaignRoot(), overworldEditorRoot_)
                ? std::optional(editor.runtimeCampaignRoot()) : std::nullopt);
    }
    ImGui::Text("Overworld Map%s", map.dirty() ? " (modified)" : "");
    ImGui::SameLine();
    if (ImGui::Button("Reload Map")) (void)map.reload();
    ImGui::SameLine();
    if (button("Save Map", map.dirty())) (void)map.save();
    ImGui::SameLine();
    if (button("Undo Map", map.canUndo())) (void)map.undo();
    ImGui::SameLine();
    if (button("Redo Map", map.canRedo())) (void)map.redo();
    if (!map.loaded()) {
        paragraph(map.status());
        if (std::filesystem::is_regular_file(overworldEditorRoot_ / "overworld.scr")) {
            note("This project still uses legacy overworld.scr; migrate it before using the topology editor.");
        }
        return;
    }
    note("Select a screen, then use its +N / +E / +S / +W controls to add a neighbor.");
    drawOverworldMap(editor, map);
    if (editor.editingOverworld()) {
        bool showNeighbors = editor.showOverworldNeighbors();
        if (ImGui::Checkbox("Show Neighboring Screens", &showNeighbors)) {
            editor.setShowOverworldNeighbors(showNeighbors);
        }
        tooltip(
            "Shows adjacent cardinal and diagonal screens as read-only "
            "context. Camera framing and editing remain limited to the "
            "current screen.");
    }
    if (map.selectedScreen()) drawSelectedScreen(editor, map);
    if (!map.deletedScreens().empty()) drawDeletedScreens(map);
    if (!map.status().empty()) paragraph(map.status());
}

// A card for each screen, laid out as the screens lie.
void PuzzleEditorDebugUi::drawOverworldMap(PuzzleEditor& editor, OverworldMapEditor& map)
{
    static constexpr float gap = 58.0f;
    static constexpr float margin = 42.0f;
    // The middle slot is always on the map.
    OverworldSlot least;
    OverworldSlot most;
    for (const auto& screen : map.screens()) {
        least = { std::min(least.x, screen.slot.x), std::min(least.y, screen.slot.y) };
        most = { std::max(most.x, screen.slot.x), std::max(most.y, screen.slot.y) };
    }
    const auto place = [&](ImVec2 from, OverworldSlot slot) {
        return ImVec2 { from.x + margin + static_cast<float>(slot.x - least.x) * (screenCardSize.x + gap),
            from.y + margin + static_cast<float>(slot.y - least.y) * (screenCardSize.y + gap) };
    };
    if (ImGui::BeginChild("OverworldMapCanvas", { 0.0f, 250.0f }, true, ImGuiWindowFlags_HorizontalScrollbar)) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 size = place({ margin, margin }, { most.x + 1, most.y + 1 });
        ImGui::Dummy(size);
        // A card's buttons can add a screen, which is drawn from the next frame.
        screenCards_ = map.screens();
        for (const auto& screen : screenCards_) {
            ImGui::PushID(static_cast<int>(screen.id));
            const ImVec2 position = place(origin, screen.slot);
            drawScreenCard(editor, map, screen, { position.x, position.y });
            if (screen.selected) drawAddScreenButtons(map, screen, position);
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
}

void PuzzleEditorDebugUi::drawScreenCard(PuzzleEditor& editor, OverworldMapEditor& map,
    const OverworldMapEditor::ScreenSummary& screen, Vec2 position)
{
    ImGui::SetCursorScreenPos({ position.x, position.y });
    Label label("Screen %u\n(%d, %d)  %zu flags", static_cast<unsigned>(screen.id),
        screen.slot.x, screen.slot.y, screen.selectorCount);
    if (editor.hasInProgressDraft(screen.path)) label.append("%s", " *");
    const SelectedButton look(screen.selected);
    if (ImGui::Button(label, screenCardSize)) {
        (void)map.selectScreen(screen.id);
        overworldMoveSlot_ = screen.slot;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        openScreen(editor, screen.id, screen.path);
    }
}

void PuzzleEditorDebugUi::openScreen(
    PuzzleEditor& editor, OverworldScreenId id, const std::filesystem::path& path)
{
    if (editor.overworldScreenId() == id) {
        editor.setEditingDocument(true);
        return;
    }
    // A screen that was only just added has no file yet.
    if (!std::filesystem::is_regular_file(path)) return;
    editor.selectDocument(path);
    if (editor.openDocument(path)) syncDocumentPath(editor);
}

void PuzzleEditorDebugUi::drawSelectedScreen(PuzzleEditor& editor, OverworldMapEditor& map)
{
    const OverworldScreenId id = *map.selectedScreen();
    ImGui::SeparatorText(Label("Screen %u", static_cast<unsigned>(id)));
    if (ImGui::Button("Open Screen")) openScreen(editor, id, map.screenPath(id));
    ImGui::SameLine();
    if (ImGui::Button("Delete Screen")) (void)map.deleteScreen(id);
    ImGui::InputInt2("Move To Slot", &overworldMoveSlot_.x);
    if (ImGui::Button("Move Screen")) (void)map.moveScreen(id, overworldMoveSlot_);
    paragraph(
        "To add a neighboring screen, use the +N, +E, +S, or +W "
        "button around this screen's card above. During play, regular "
        "movement rules decide whether the player can cross an edge. "
        "Place exactly one Player tile across all overworld screens.");
}

void PuzzleEditorDebugUi::drawDeletedScreens(OverworldMapEditor& map)
{
    ImGui::SeparatorText("Deleted Screens");
    ImGui::InputInt2("Restore To Slot", &overworldRestoreSlot_.x);
    for (const OverworldScreenId id : map.deletedScreens()) {
        ImGui::PushID(static_cast<int>(id));
        ImGui::Text("Screen %u", static_cast<unsigned>(id));
        ImGui::SameLine();
        if (ImGui::SmallButton("Restore")) (void)map.restoreDeletedScreen(id, overworldRestoreSlot_);
        ImGui::PopID();
    }
}

} // namespace sokoban
