#pragma once

// What the files that draw the puzzle editor's window share. All of them are
// built only with the developer tools.
#include "engine/DebugUiWidgets.hpp"
#include "engine/PuzzleEditorDebugUi.hpp"

#include <array>
#include <string_view>

namespace sokoban::editorWindow {

// In the order of sideOffsets.
inline constexpr std::array sideNames { "North", "East", "South", "West" };

using debugUi::button;
using debugUi::Label;
using debugUi::note;
using debugUi::paragraph;
using debugUi::SelectedButton;
using debugUi::text;
using debugUi::tooltip;

[[nodiscard]] inline Label cellLabel(std::string_view name, GridPosition3 cell)
{
    return Label("%.*s (%d, %d, %d)", static_cast<int>(name.size()), name.data(), cell.x, cell.y, cell.z);
}

// A slider whose whole drag is one undo step. Calls `apply` with each change.
void screenSlider(PuzzleEditor& editor, const char* label, float& value,
    float minimum, float maximum, const char* format, const auto& apply)
{
    const bool changed = ImGui::SliderFloat(label, &value, minimum, maximum, format, ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemActivated()) (void)editor.beginStroke();
    if (changed) apply();
    if (ImGui::IsItemDeactivated()) editor.endStroke();
}

void screenAngle(PuzzleEditor& editor, const char* label, float& value, float minimum, float maximum, const auto& apply)
{
    screenSlider(editor, label, value, minimum, maximum, "%.1f deg", apply);
}

// A rock type, and the tint of those that take one. Returns whether it changed.
[[nodiscard]] bool rockControls(GroundRock& rock, const char* tooltip);

} // namespace sokoban::editorWindow
