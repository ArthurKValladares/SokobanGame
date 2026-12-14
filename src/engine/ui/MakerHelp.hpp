#pragma once

#include "engine/InputBindings.hpp"

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace sokoban::makerHelp {

// The tables below fill rows positionally, most of them with only the first
// three fields, so the order is the order a row is written in rather than
// the one with the least padding.
struct Row { // NOLINT(clang-analyzer-optin.performance.Padding)
    std::string_view action;
    std::string_view detail;
    std::optional<InputAction> shortcut {};
    std::string_view fixedShortcut {};
    bool usesRecentSlots = false;
    bool usesBoardCursorDirections = false;
};

struct Section {
    std::string_view title;
    std::span<const Row> rows;
};

inline constexpr Row boardRows[] {
    { "Find a tile",
      "Search the palette and click a group heading to expand or collapse it. "
      "Click ? beside Tiles to show or hide descriptions and placement rules.",
      {},
      "Ctrl+F" },
    { "Choose a variation",
      "Click the dot at the bottom right of a palette entry to open its "
      "variations. Choose a mesh thumbnail or Random; beam colors use "
      "swatches. Use Rotate to change direction. Back closes the menu." },
    { "Vary placed terrain",
      "In Terrain, choose Randomize Ground or Randomize Walls to vary the meshes "
      "and rotations across all layers of this board. Undo restores the previous choices." },
    { "Paint",
      "Choose a tile and click the board to place it on the active layer. Drag "
      "to paint multiple cells." },
    { "Rotate",
      "Press to turn the selected tile or decoration brush clockwise before "
      "placing it.",
      InputAction::EditorRotateTile },
    { "Move",
      "Hold the key and click a tile, then its destination. Release the key to "
      "cancel a pending move.",
      InputAction::EditorMoveTile },
    { "Delete",
      "Hold the key while clicking or dragging on the board. The Erase tool "
      "clears the active layer.",
      InputAction::EditorDeleteTile },
    { "Replace",
      "Hold the key while clicking or dragging to paint on the tile's layer.",
      InputAction::EditorReplaceTile },
    { "Pick up a tile",
      "Hold the key and click a tile to use it as your brush.",
      InputAction::EditorPickTile },
    { "Draw a straight line",
      "Hold the key while dragging to stay on the starting row or column.",
      InputAction::EditorStraightLine },
    { "Cycle tools",
      "Cycle through Paint, Erase, Connect, Area, and Flood Fill. In the "
      "overworld, Order follows Connect.",
      InputAction::EditorCycleTool },
    { "Recent tiles",
      "Recall a brush from one of nine recent slots.",
      {},
      {},
      true },
    { "Lecterns and wardrobes",
      "Find them in Objects when editing a puzzle or in Overworld when editing "
      "the map. Right-click a placed lectern to edit its message. Use the "
      "wardrobe's variation dot to choose a character." },
};

inline constexpr Row groundPaintRows[] {
    { "Ground Paint",
      "Choose Ground Paint in the Terrain palette. Add a splat map and choose "
      "its four textures under Map settings. The first map supplies the default "
      "material for ground and cliff tops on this board." },
    { "Tile assignments",
      "Select a map, turn on Paint Tile Assignments, and drag across tiles. "
      "Show Assignment Colors identifies the map on each surface." },
    { "Blend mask",
      "Choose Paint Blend Mask and select the texture to brush onto the ground. "
      "Radius uses board tiles. Hardness changes the edge and opacity controls "
      "how strongly each stroke adds texture. Select a value to enter it exactly. "
      "Undo reverses the stroke. Save the draft to keep your changes." },
};

inline constexpr Row decorationRows[] {
    { "Mesh decorations",
      "Open Mesh Decorations in the Decorations palette. Choose Browse Meshes, "
      "search for a model, and click a surface to place it. Select an existing "
      "mesh on the board or in Placed meshes to edit it." },
    { "Edit placed tile decorations",
      "Choose Edit Placed Decorations in the Decorations palette, then select a piece "
      "on the board or in the list. You can also right-click a piece while using a "
      "tile decoration brush. Fence posts and slats can each be edited or duplicated." },
    { "Move a decoration",
      "Drag an axis handle to move the selected piece. Use the axis buttons for "
      "small adjustments or select a value to enter it exactly.", InputAction::EditorGizmoTranslate },
    { "Rotate a decoration",
      "Drag a colored ring or enter the angle in degrees for that axis.", InputAction::EditorGizmoRotate },
    { "Scale a decoration",
      "Drag a scale handle or enter the size. Lock Scale Axes sets all three "
      "axes to the same size.", InputAction::EditorGizmoScale },
    { "Point lights",
      "Select a decoration and choose Attach Point Light. Set its color, intensity, "
      "range, and local offset. Cast Shadows adds shadow bias and opacity controls." },
    { "Choose a decoration",
      "Open Decorations in the palette and choose Grass, Pebbles, Moss, Fallen "
      "Leaves, or Fence. Search also finds these brushes." },
    { "Layout and variation",
      "Click the brush's variation dot. Edge icons show the four layouts; "
      "choose a mesh variation or Random in the same menu. Rotate turns the "
      "brush before placement." },
    { "Paint decorations",
      "Click a surface or drag across several cells. Decorations are saved "
      "with the draft and do not change movement or puzzle rules." },
    { "Fences",
      "Paint an exposed stone or cliff wall edge. Rotate chooses the side; "
      "neighboring sections join and share posts automatically." },
    { "Vary placed fences",
      "Choose Randomize Fences in Decorations to vary the posts and slats on all "
      "layers of this board. Each piece keeps its transform and attached light." },
    { "Erase decorations",
      "With a decoration brush selected, use Erase or hold the delete binding "
      "while painting. Each drag is one edit you can undo." },
};

inline constexpr Row layerRows[] {
    { "Layers panel",
      "Open Layers below the palette to select a layer or insert one above or "
      "below it. Deleting a layer with content asks for confirmation. In an "
      "overworld, layer changes apply to the whole map." },
    { "Water layer",
      "Select a layer in Layers, then choose Set Water Layer. You can move the "
      "water to another layer or clear it." },
    { "Layer up",
      "Move the active layer up. The toolbar's plus button does the same.",
      InputAction::EditorLayerUp },
    { "Layer down",
      "Move the active layer down. The toolbar's minus button does the same.",
      InputAction::EditorLayerDown },
    { "Lock to layer",
      "Show and edit only the active layer. Press again to show all layers.",
      InputAction::EditorToggleLayerLock },
    { "Show Debug View",
      "Open Layers to reveal hidden pieces, links between mechanisms, movement "
      "paths, turret sightlines and object coordinates. Use Show Only This Layer "
      "to inspect one layer at a time." },
    { "Undo",
      "Undo the last edit. Moving a tile or dragging across the board counts "
      "as one edit.",
      InputAction::Undo },
    { "Redo", "Reapply the last edit you undid.", InputAction::EditorRedo },
};

inline constexpr Row propertyRows[] {
    { "Lighting",
      "In Properties, choose a mood and adjust the sun's azimuth and tilt. "
      "At zero tilt the sun is directly overhead. Choose Use default lighting "
      "to restore the game's lighting for this board." },
    { "Custom moods",
      "Choose Edit mood to preview sun, ambient, atmosphere and sky "
      "colors. Name the mood and choose Save & apply to use it on this board. "
      "Choose it under Saved moods to use it on another screen." },
    { "Inspect a tile",
      "Open Properties below the palette and click a placed tile to see its "
      "settings." },
    { "Gates and lock plates",
      "Choose whether a gate starts open or closed, or whether a lock plate "
      "starts enabled or disabled." },
    { "Minecarts",
      "Choose an available launch direction and read the route summary." },
    { "Elevator route",
      "Select an elevator in Properties and choose Place Stops. Click heights on "
      "the shaft in travel order, or use the side elevation. Drag a stop to "
      "change its height. Earlier and Later change its order. Choose Apply "
      "to keep the route. Edit Route also accepts a list of layer numbers." },
};

inline constexpr Row areaRows[] {
    { "Rectangle select",
      "Choose Area and drag over the cells you want on the active layer. In an "
      "overworld, work inside the current screen.",
      InputAction::MakerSelectArea },
    { "Fill selection",
      "Choose a palette tile, then click Fill to paint the selected "
      "rectangle." },
    { "Flood fill",
      "Click Flood Fill, then a cell to fill adjacent matching tiles on the "
      "active layer.",
      InputAction::MakerFloodFill },
    { "Copy",
      "Copy the rectangle to the Maker clipboard.",
      InputAction::MakerCopySelection },
    { "Cut",
      "Copy the rectangle, then erase it in one undoable edit.",
      InputAction::MakerCutSelection },
    { "Paste",
      "Preview the copied area on the active layer and click to place it. Keep "
      "clicking to stamp more copies.",
      InputAction::MakerPasteArea },
    { "Erase selection",
      "Erase the tiles in the selected rectangle in one edit.",
      InputAction::MakerEraseSelection },
    { "Cancel or deselect",
      "Cancel a paste preview or clear the current selection.",
      {},
      "Esc" },
};

inline constexpr Row viewportRows[] {
    { "Pan", "Drag the board to move the view.", {}, "Middle mouse" },
    { "Zoom", "Scroll over the board to zoom in or out.", {}, "Mouse wheel" },
    { "Top down",
      "Switch between the overhead view and the authored camera angle.",
      InputAction::ShowTopDownView },
    { "Frame selection",
      "Fit the selected area or inspected tile in view. Frame Board fits the "
      "full board.",
      InputAction::MakerFrameSelection },
    { "Board cursor",
      "Focus the board to edit without a mouse. Press Escape or toggle Board "
      "Cursor to return to the controls.",
      InputAction::MakerBoardFocus },
    { "Move the board cursor",
      "Step one cell at a time, or hold to keep moving.",
      {},
      {},
      false,
      true },
    { "Use the tool",
      "Confirm or press Enter to apply the selected tool. In Area mode, "
      "confirm each corner to select a rectangle.",
      InputAction::MenuConfirm },
    { "Open item at cursor",
      "Open a Puzzle Selector or lectern at the board cursor.",
      InputAction::MakerBoardContext },
};

inline constexpr Row connectionRows[] {
    { "Power beams",
      "Push a gem onto every Gem Receiver to turn all beams on. Receivers "
      "need no wiring. Removing any gem turns the beams off." },
    { "Wire a device",
      "Choose Connect, click a device such as a gate, then click a signal "
      "source such as a pressure plate." },
    { "Color a red gate",
      "In Connect, click a regular gate and a red beam emitter in either "
      "order. The gate turns red and keeps its existing signal connections." },
    { "Pair portals",
      "In Connect, click two unpaired portals. In an overworld, the other "
      "portal can be on any visible screen." },
    { "Synchronize objects",
      "In Connect, click two movable objects, such as stones, to put them in "
      "one sync group." },
    { "Inspect links",
      "Select a connected tile to highlight its links and manage the group "
      "from the inspector." },
    { "Group colors",
      "Choose Color to preview a new group color on the board. Drag the picker "
      "aside for a better view, then choose Apply." },
    { "Elevator stops",
      "Select the platform in Connect and choose Place Stops to edit its route "
      "on the shaft. The platform's own height always has a stop. For a single "
      "change on the active layer, choose Add Stop or Remove Stop." },
};

inline constexpr Row draftRows[] {
    { "Powerups",
      "Place powerups on a path. Heroes keep each one they walk over for "
      "the rest of the puzzle. Activate uses them all at once. Force Push "
      "launches the object directly ahead. Rotator turns every emitter "
      "lighting a hero to face the same way as that hero." },
    { "Problems",
      "Open Problems below the palette to check player starts, portal pairs, "
      "device wiring, and Puzzle Selector links. Select an issue to jump to its "
      "tile or overworld screen." },
    { "New Draft",
      "Choose the board's width and height to start a fresh draft." },
    { "Campaigns",
      "Choose the width and height in tiles for each overworld screen when "
      "creating a campaign. Switch between its overworld and puzzles using "
      "the palette header. Save keeps a working draft. Save "
      "Campaign for Play updates the version available on this device. "
      "Rename Campaign changes the name in Maker and on the title screen." },
    { "Publish to Repository",
      "In a developer checkout, open the official campaign and choose Campaigns, then "
      "Publish to Repository. This saves the display name, overworld and linked puzzles in the repository "
      "and refreshes this build's playable copy." },
    { "Start from an overworld",
      "In a standalone overworld, choose Campaigns and Create from This "
      "Overworld "
      "to copy the map and include the puzzles attached to its selectors." },
    { "Delete a campaign",
      "Open the campaign in Maker, then choose Campaigns and Delete Campaign. "
      "This removes its overworld drafts and play saves. Shared puzzle drafts stay "
      "in the library. For the Official Campaign, "
      "Restore Shipped Campaign restores its original name and puzzles, discards "
      "local edits, and keeps your play saves." },
    { "Resize Board",
      "Blue shows added cells. Red shows cells that will be removed. Confirm a "
      "resize that cuts off tiles." },
    { "Board Camera",
      "Use Camera to preview tilt and rotation, then apply the view to this "
      "draft." },
    { "Detached Camera",
      "Choose Detach Camera and click the board to look around freely. Press "
      "Esc to release the mouse." },
    { "Save",
      "Name your draft so you can reopen it later with Load.",
      InputAction::EditorSave },
    { "Load",
      "Choose a saved draft. Both New Draft and Load ask before discarding "
      "unsaved edits." },
    { "Rename or delete a draft",
      "Open Load and use Rename or Delete on the right of a saved puzzle or "
      "overworld. Puzzle Selectors keep their links when a puzzle is renamed." },
    { "Recover a puzzle",
      "Open Archived Puzzles from the puzzle picker or Campaigns. Restore returns the "
      "puzzle to the shared library with its original ID. In a developer checkout, "
      "the official campaign also offers repository archives. Attach the restored "
      "puzzle to a selector and publish to ship it again." },
    { "Recover an autosave",
      "Maker saves working edits as you go. When it finds an autosave on "
      "entry, choose Recover to reopen the board, then use Save to keep the "
      "edits." },
    { "Test Play",
      "Play the current draft. Return to Maker or press the same shortcut to "
      "resume with your edits and undo history. In a developer build, solve a "
      "puzzle from its authored start here or through an overworld Puzzle "
      "Selector to record a verified solution for CI. Publish to Repository "
      "pairs a saved recording with the matching puzzle layout.",
      InputAction::EditorPlayDraft },
};

inline constexpr Row overworldRows[] {
    { "Switch editors",
      "Use Overworld in the palette header to edit an overworld. Use Puzzle to "
      "switch back to puzzle drafts." },
    { "Grow the map",
      "With Show Full Overworld on, paint beyond any screen's edge to create "
      "a screen with the tile you painted and air everywhere else." },
    { "Show Full Overworld",
      "See and paint across every screen by default. Turn this off to focus "
      "on the active screen. Use the arrows in the footer to browse screens." },
    { "Show Screen Boundaries",
      "Outline each visible overworld screen. Use the button next to Map, or "
      "open More in a narrow window." },
    { "Overworld map",
      "Open Map in the footer and click a screen to jump to it. Use Move and "
      "click an empty slot, or choose Delete and confirm. Undo and Redo work "
      "from the map." },
    { "Recover a screen",
      "Open Map and choose Recover Screen. Pick the archived screen, then click "
      "an empty slot to place it. Undo reverses the placement. Save keeps the map "
      "and its archived screens for the next editing session." },
    { "Lorekeeper",
      "The overworld has one player start. Choose Lorekeeper in Characters to "
      "place it." },
    { "Puzzle Selectors",
      "Place a Puzzle Selector on a path and click it to attach any saved puzzle. "
      "Default Puzzles lists puzzles used by the default campaign. Saved Puzzles "
      "lists the rest. Save Campaign for Play includes puzzles linked to selectors." },
    { "Unlock order",
      "Choose Order. Click the prerequisite first, then the puzzle it unlocks. "
      "Click the same destination again to remove the connection. A puzzle with "
      "several prerequisites unlocks when all are complete." },
};

inline constexpr Section sections[] {
    { "Editing the board", boardRows },
    { "Ground paint", groundPaintRows },
    { "Decorations", decorationRows },
    { "Viewport", viewportRows },
    { "Area tools", areaRows },
    { "Layers and history", layerRows },
    { "Board and tile properties", propertyRows },
    { "Connections", connectionRows },
    { "Drafts and test play", draftRows },
    { "Overworld editing", overworldRows },
};

// The four board-cursor directions on one device as a single label: a short
// name while they are the defaults, otherwise each direction's bindings in
// the order up, down, left, right.
[[nodiscard]] inline std::string boardCursorDirectionsLabel(
    const InputBindings& bindings,
    BindingDeviceClass device)
{
    constexpr std::array directions {
        InputAction::MakerBoardUp,
        InputAction::MakerBoardDown,
        InputAction::MakerBoardLeft,
        InputAction::MakerBoardRight,
    };
    static const InputBindings defaults = defaultInputBindings();
    std::string labels;
    bool usesDefaults = true;
    for (const InputAction direction : directions) {
        const auto label = actionBindingsDisplay(bindings, direction, device);
        usesDefaults = usesDefaults &&
            label == actionBindingsDisplay(defaults, direction, device);
        if (!labels.empty()) labels += ", ";
        labels += label;
    }
    if (!usesDefaults) return labels;
    return device == BindingDeviceClass::Keyboard ? "Arrow keys"
                                                  : "D-pad or left stick";
}

[[nodiscard]] inline std::string shortcutLabel(
    const Row& row,
    const InputBindings& bindings)
{
    if (row.usesBoardCursorDirections) {
        return boardCursorDirectionsLabel(
                   bindings, BindingDeviceClass::Keyboard) +
            " / " +
            boardCursorDirectionsLabel(bindings, BindingDeviceClass::Gamepad);
    }
    if (row.usesRecentSlots) {
        std::string labels;
        bool usesDefaultKeys = true;
        for (int slot = 0; slot < editorRecentTileActionCount; ++slot) {
            const auto label =
                actionBindingsDisplay(bindings, editorRecentTileAction(slot));
            usesDefaultKeys =
                usesDefaultKeys && label == std::to_string(slot + 1);
            if (slot != 0) labels += ", ";
            labels += label;
        }
        return usesDefaultKeys ? "1\xe2\x80\x93"
                                 "9"
                               : labels;
    }
    return row.shortcut ? actionBindingsDisplay(bindings, *row.shortcut)
                        : std::string(row.fixedShortcut);
}

} // namespace sokoban::makerHelp
