#include "engine/InputBindings.hpp"
#include "engine/PuzzleEditorDebugUi.hpp"
#include "engine/PuzzleEditorDebugUiParts.hpp"

#include "engine/DebugUiColors.hpp"
#include "engine/LinkColors.hpp"
#include "engine/text/MakerText.hpp"
#include "engine/ui/MakerTileGuide.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <string>
#include <vector>

// The links between a board's devices, and the settings of each device.
namespace sokoban {

using namespace editorWindow;

namespace {

// "2 sources -> Gate (4, 0, 1), Rotator (3, 0, 1)".
void describeLinkGroup(const PuzzleEditor::LinkGroup& group, std::string& description)
{
    description.clear();
    const auto count = [&](const std::vector<GridPosition3>& cells, const char* one, const char* more) {
        if (!description.empty()) description += ", ";
        description += Label("%zu %s", cells.size(), cells.size() == 1 ? one : more);
    };
    count(group.pressurePlates, "source", "sources");
    if (!group.objects.empty()) count(group.objects, "linked object", "linked objects");
    if (!group.portals.empty()) count(group.portals, "portal entrances", "portal entrances");
    const char* separator = " -> ";
    const auto list = [&](std::string_view name, const std::vector<GridPosition3>& cells) {
        for (const GridPosition3 cell : cells) {
            description += separator;
            description += cellLabel(name, cell);
            separator = ", ";
        }
    };
    list("Gate", group.gates);
    list("Rotator", group.rotators);
    list("Lock Plate", group.lockPlates);
    list("Minecart", group.minecarts);
    list(tr(MakerText::PalettePiston), group.pistons);
}

// A list to choose one of a board's devices from, or `none` and false when
// there are none. `chosen` is brought back in range after some were removed.
template <class Device>
[[nodiscard]] bool chooseDevice(const char* label, const std::vector<Device>& devices, std::size_t& chosen,
    const char* none, const auto& nameOf)
{
    if (chosen >= devices.size()) chosen = 0;
    if (devices.empty()) {
        note(none);
        return false;
    }
    const auto labelOf = [&](const Device& device) { return cellLabel(nameOf(device), device.cell); };
    if (ImGui::BeginCombo(label, labelOf(devices[chosen]))) {
        for (std::size_t i = 0; i < devices.size(); ++i) {
            if (ImGui::Selectable(labelOf(devices[i]), i == chosen)) chosen = i;
        }
        ImGui::EndCombo();
    }
    return true;
}

template <class Device>
[[nodiscard]] bool chooseDevice(
    const char* name, const std::vector<Device>& devices, std::size_t& chosen, const char* none)
{
    return chooseDevice(name, devices, chosen, none, [name](const Device&) { return name; });
}

void heading(std::string_view title)
{
    ImGui::Separator();
    text(title);
}

} // namespace

// How links work, the color new links take, and the board's groups.
void PuzzleEditorDebugUi::drawLinks(PuzzleEditor& editor, const InputBindings& bindings)
{
    heading("Links");
    paragraph(
        "Gates, rotators, lock plates, pistons and minecarts are driven by every pressure "
        "plate, button and lever of their color: give sources and devices the same color to link "
        "them. A gate opens while all of its sources are active; a rotator "
        "turns and a minecart moves each time they all become "
        "active. A device with no sources of its color never activates. "
        "Movable objects of the same color repeat one another's successful "
        "moves when their own path is clear.");
    paragraph(
        "Activate pulses every button and toggles every lever occupied by a living hero, and activates "
        "all eligible magic mirrors together. Button pulses last through the next "
        "game step; repeated presses trigger devices again without stepping off. "
        "A lever stays on or off until activated again.");
    Vec3 paintColor = editor.activeLinkColor();
    if (ImGui::ColorEdit3("Link Color", &paintColor.x)) editor.setActiveLinkColor(paintColor);
    ImGui::BulletText("New pressure plates, buttons, levers, devices and portals take this "
                      "color; paint it onto movable "
                      "objects to link them.");
    const auto pick = keysFor(bindings, InputAction::EditorPickTile);
    ImGui::BulletText(
        "%.*s + click: eyedropper - picks up the color of the plate, device or linked object clicked.",
        static_cast<int>(pick.size()), pick.data());
    const auto brush = keysFor(bindings, InputAction::EditorPaintLinkColor);
    ImGui::BulletText(
        "%.*s + click or drag: brush - paints the color onto each plate, "
        "device or movable object it touches. Painting a linkable tile over itself does "
        "the same.",
        static_cast<int>(brush.size()), brush.data());
    drawLinkGroups(editor);
}

void PuzzleEditorDebugUi::drawLinkGroups(PuzzleEditor& editor)
{
    const auto& groups = editor.linkGroupsView();
    const auto isSelected = [&](const PuzzleEditor::LinkGroup& group) {
        return selectedLinkGroup_ && linkColors::same(group.color, *selectedLinkGroup_);
    };
    if (std::ranges::none_of(groups, isSelected)) selectedLinkGroup_.reset();
    if (groups.empty()) {
        note("Paint matching colors onto plates and devices, or onto two movable objects, to link them.");
    }
    for (std::size_t index = 0; index < groups.size(); ++index) {
        const PuzzleEditor::LinkGroup& group = groups[index];
        ImGui::PushID(static_cast<int>(index));
        const bool selected = isSelected(group);
        if (ImGui::ColorButton("##group", { group.color.x, group.color.y, group.color.z, 1.0f },
                ImGuiColorEditFlags_NoTooltip)) {
            selectedLinkGroup_ = group.color;
            editor.setActiveLinkColor(group.color);
        }
        tooltip("Select this group and paint with its color.");
        ImGui::SameLine();
        describeLinkGroup(group, labelText_);
        if (selected) ImGui::TextColored(ImGui::GetStyleColorVec4(ImGuiCol_CheckMark), "%s", labelText_.c_str());
        else paragraph(labelText_);
        if (group.hasDevice() && group.pressurePlates.empty()) {
            ImGui::TextColored(debugUiColors::warning(), "    No signal sources of this color: never activates.");
        }
        if (!group.portals.empty() && group.portals.size() != 2) {
            note("    Exactly two portals of this color form an active pair.");
        }
        if (group.objects.size() == 1) {
            note("    Add another movable object of this color to link movement.");
        } else if (!group.hasDevice() && group.objects.empty() && group.portals.empty()) {
            note("    Drives nothing yet.");
        }
        ImGui::PopID();
    }
    const Vec3 target = editor.activeLinkColor();
    if (button("Recolor Selected Group to Link Color",
            selectedLinkGroup_ && !linkColors::same(*selectedLinkGroup_, target)) &&
        editor.recolorLinkGroup(*selectedLinkGroup_, target)) {
        selectedLinkGroup_ = target;
    }
    tooltip(
        "Gives every plate, device and object of the selected group the link "
        "color. Choosing another group's color merges the two groups.",
        ImGuiHoveredFlags_AllowWhenDisabled);
}

void PuzzleEditorDebugUi::drawDevices(PuzzleEditor& editor)
{
    drawGates(editor);
    drawLecterns(editor);
    drawLockPlates(editor);
    drawPistons(editor);
    drawElevators(editor);
    drawMinecarts(editor);
}

void PuzzleEditorDebugUi::drawGates(PuzzleEditor& editor)
{
    heading("Gates");
    paragraph(
        "A closed gate is a solid block that units can stand on; an open gate "
        "is empty space. A gate opens while all its linked sources are active, "
        "or, when it starts open, closes while they are. Closing destroys "
        "whatever stands in it, unless the gate lifts it.");
    paragraph(
        "Enemy Gates react to every enemy and turret on the board. They open "
        "when all are defeated, including by water or crystallization. Start Open "
        "reverses this. Restoring a crystallized enemy restores its signal too.");
    if (!chooseDevice("Gate", editor.gates(), selectedGate_, "Paint a Gate tile to configure it here.",
            [](const Puzzle::Gate& gate) { return gate.enemyGate ? "Enemy Gate" : "Gate"; })) {
        return;
    }
    const Puzzle::Gate& gate = editor.gates()[selectedGate_];
    bool startOpen = gate.startOpen;
    const bool changed = ImGui::Checkbox("Start Open", &startOpen);
    tooltip(gate.enemyGate
            ? "Open while any enemies or turrets remain; closed when all are defeated. Drawn faded in the editor."
            : "Inverts the gate: open while its plates are released, closed while they are all pressed. Drawn faded in the editor.");
    if (changed) (void)editor.setGateStartOpen(selectedGate_, startOpen);
    bool lifts = editor.gates()[selectedGate_].lifts;
    const bool liftsChanged = ImGui::Checkbox("Lifts What Is In It", &lifts);
    tooltip("The gate comes up out of the floor and takes what stands in its cell up with it. "
            "Any other gate destroys that when it closes.");
    if (liftsChanged) (void)editor.setGateLifts(selectedGate_, lifts);
    if (!editor.gates()[selectedGate_].enemyGate) return;
    auto area = editor.gates()[selectedGate_].enemyArea;
    bool limited = area.has_value();
    bool areaChanged = ImGui::Checkbox("Only Part Of The Board", &limited);
    tooltip("React to the enemies and turrets that are inside an area, on every layer, and to no others.");
    if (areaChanged) {
        const GridPosition3 cell = editor.gates()[selectedGate_].cell;
        area = limited ? std::optional { Puzzle::Gate::Area { { cell.x, cell.y }, { cell.x, cell.y } } }
                       : std::nullopt;
    }
    if (area) {
        std::array first { area->from.x, area->from.y };
        std::array last { area->to.x, area->to.y };
        areaChanged |= ImGui::InputInt2("Left, Top", first.data(), ImGuiInputTextFlags_EnterReturnsTrue);
        areaChanged |= ImGui::InputInt2("Right, Bottom", last.data(), ImGuiInputTextFlags_EnterReturnsTrue);
        area = Puzzle::Gate::Area { { first[0], first[1] }, { last[0], last[1] } };
    }
    if (areaChanged) (void)editor.setEnemyGateArea(selectedGate_, area);
}

void PuzzleEditorDebugUi::drawLecterns(PuzzleEditor& editor)
{
    heading("Lecterns");
    paragraph("Walk into a lectern to read its text. Line breaks are preserved; long text uses pages.");
    paragraph("Use <!Move Up!>, <!Undo!>, or <!Activate!> to show the current binding icon. Unknown actions appear in red.");
    if (!chooseDevice("Lectern", editor.lecterns(), selectedLectern_,
            "Paint a Lectern tile to configure its text here.")) {
        return;
    }
    lecternText_ = editor.lecterns()[selectedLectern_].text;
    const bool changed = ImGui::InputTextMultiline(
        "Text##lectern", &lecternText_, { -1.0f, ImGui::GetTextLineHeight() * 7.0f });
    if (ImGui::IsItemActivated()) (void)editor.beginStroke();
    if (changed) (void)editor.setLecternText(selectedLectern_, lecternText_);
    if (ImGui::IsItemDeactivated()) editor.endStroke();
}

void PuzzleEditorDebugUi::drawLockPlates(PuzzleEditor& editor)
{
    heading("Lock Plates");
    paragraph(
        "An enabled Lock Plate holds every unit on it in place, including heroes. "
        "All signal sources of its color must be active to invert its start state.");
    if (!chooseDevice("Lock Plate", editor.lockPlates(), selectedLockPlate_,
            "Paint a Lock Plate tile to configure it here.")) {
        return;
    }
    bool startEnabled = editor.lockPlates()[selectedLockPlate_].startEnabled;
    if (ImGui::Checkbox("Start Enabled", &startEnabled)) {
        (void)editor.setLockPlateStartEnabled(selectedLockPlate_, startEnabled);
    }
    tooltip(
        "Enabled while plates are released; disabled while all are pressed. "
        "Without linked plates, keeps its start state.");
}

void PuzzleEditorDebugUi::drawPistons(const PuzzleEditor& editor)
{
    heading(tr(MakerText::PalettePiston));
    const auto guide = makerTileGuide::forTile(TileType::PistonNorth);
    paragraph(guide.description);
    paragraph(guide.placementHint);
    if (editor.pistons().empty()) note(tr(MakerText::PaintAPistonTileToList));
    for (const auto& piston : editor.pistons()) {
        const TileType tile = Puzzle::authoredTile(editor.documentLayers(), piston.cell);
        ImGui::BulletText("%s", static_cast<const char*>(cellLabel(tileTypeLocalizedName(tile), piston.cell)));
    }
}

void PuzzleEditorDebugUi::drawElevators(PuzzleEditor& editor)
{
    heading("Elevator Stops");
    paragraph(
        "Stand on it and use Activate to ride to the other stop. Walking into the empty stop calls it. "
        "Set the second stop below and leave the shaft clear.");
    if (!chooseDevice("Elevator", editor.elevators(), selectedElevator_,
            "Paint an Elevator tile to configure it here.")) {
        return;
    }
    const Puzzle::Elevator& elevator = editor.elevators()[selectedElevator_];
    const int start = elevator.cell.z;
    const auto other = std::ranges::find_if(elevator.levels, [start](int layer) { return layer != start; });
    const int destination = other == elevator.levels.end() ? -1 : *other;
    ImGui::Text("Starting layer: %d", start);
    if (!ImGui::BeginCombo("Other Stop", destination >= 0 ? Label("%d", destination) : Label("%s", "Choose a layer"))) {
        return;
    }
    for (int layer = 0; layer < static_cast<int>(editor.documentDepth()); ++layer) {
        if (layer == start) continue;
        if (ImGui::Selectable(Label("%d", layer), layer == destination) && layer != destination) {
            (void)editor.setElevatorLevels(selectedElevator_, { start, layer });
        }
        if (layer == destination) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
}

void PuzzleEditorDebugUi::drawMinecarts(PuzzleEditor& editor)
{
    heading("Minecart Route Direction");
    paragraph(
        "A minecart starts on a Rail Stop. Choose which of that stop's two "
        "exits it follows first. An open route visits the stops on that side "
        "and turns back at the end; a loop keeps circling in the chosen direction.");
    if (!chooseDevice("Minecart", editor.minecarts(), selectedMinecart_,
            "Paint a Minecart on a Rail Stop to configure it here.")) {
        return;
    }
    const Puzzle::Minecart& cart = editor.minecarts()[selectedMinecart_];
    const uint8_t first = cart.initialDirection;
    const uint8_t exits = railConnectionMask(editor.documentPlateAt(cart.cell).value_or(TileType::Air));
    for (std::size_t side = 0; side < sideNames.size(); ++side) {
        if ((exits & (1U << side)) == 0) continue;
        if (ImGui::RadioButton(sideNames[side], first == side)) {
            (void)editor.setMinecartInitialDirection(selectedMinecart_, static_cast<uint8_t>(side));
        }
        if (side < 3) ImGui::SameLine();
    }
}

} // namespace sokoban
