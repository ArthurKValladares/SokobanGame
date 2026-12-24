#pragma once

#include "engine/GameplayLoop.hpp"
#include "engine/Input.hpp"
#include "engine/ui/OptionsMenu.hpp"
#include "engine/ui/TitleScreen.hpp"

#include <SDL3/SDL_events.h>

#include <cstddef>
#include <optional>
#include <cstdint>

namespace sokoban {

// Routes raw device state to the one active interaction context. It contains
// no gameplay or UI behavior; consumers execute the semantic frames it emits.
class InputRouter {
public:
    struct EventContext {
        bool bindingCapture = false;
        bool shellMenuOpen = false;
        bool keyboardCaptured = false;
        bool mouseCaptured = false;
        bool editorEditing = false;
    };

    struct EventResult {
        std::optional<InputBinding> bindingCandidate;
        bool closeRequested = false;
        bool forwardedToInput = false;
    };

    enum class BackAction : uint8_t {
        None,
        CloseDraftConfirmation,
        OpenDraftConfirmation,
        CancelDecorationPlacement,
        ShellBack,
    };

    struct RoutingContext {
        bool optionsOpen = false;
        bool titleOpen = false;
        bool makerOpen = false;
        bool makerPlaying = false;
        bool editorEditing = false;
        bool tilePlacementReady = false;
        bool decorationPlacementReady = false;
        bool tileDecorationPlacementReady = false;
        bool draftPlaying = false;
        bool lecternOpen = false;
        bool draftExitConfirmationOpen = false;
        bool keyboardCaptured = false;
        bool mouseCaptured = false;
        bool nativeTextEditing = false;
        bool makerDialogOpen = false;
        bool makerVariationMenuOpen = false;
        bool makerBoardFocused = false;
        // The pointer is over the game viewport with no active widget,
        // text input, popup or modal. Passive palette focus may still set
        // keyboardCaptured until the next viewport click.
        bool editorViewportShortcutsAllowed = false;
    };

    struct PointerInput {
        Vec2 position;
        bool primaryDown = false;
        std::optional<Vec2> primaryPressedAt;
        std::optional<Vec2> primaryReleasedAt;
        std::uint8_t primaryReleaseClicks = 0;
        Vec2 wheel;
        std::optional<Vec2> wheelPosition;
        bool middleDown = false;
        std::optional<Vec2> middlePressedAt;
        std::optional<Vec2> middleReleasedAt;
    };

    struct EditorInput {
        Vec2 pointerPosition;
        // Edge: true only on the frame the button goes down. Tile placement
        // wants this, so one click places one tile.
        bool primaryPressed = false;
        // Puzzle: true for as long as the button is held. Brush strokes want
        // this, so a drag keeps painting instead of stopping after one frame.
        bool primaryDown = false;
        bool secondaryPressed = false;
        bool undoPressed = false;
        // Editor shortcuts; each is an InputAction the player can rebind
        // under Options > Controls > Editor Controls.
        bool redoPressed = false;
        bool savePressed = false;
        bool layerUpPressed = false;
        bool layerDownPressed = false;
        bool cycleToolPressed = false;
        bool toggleLayerLockPressed = false;
        // Recent-tile shortcuts select slots 0-8.
        std::optional<std::size_t> recentTileSlot;
        // Held: turns a click into the eyedropper, which also picks up a
        // pressure plate's or device's link color.
        bool pickModifier = false;
        // Held: turns a click (or drag) into the link-color brush, which gives
        // each pressure plate or device it touches the active link color.
        bool paintLinkColorModifier = false;
        // Held: keeps a drag stroke on its starting row or column.
        bool lineConstraint = false;
        bool deleting = false;
        bool replaceLayer = false;
        bool moving = false;
        bool translateGizmoPressed = false;
        bool rotateGizmoPressed = false;
        // Edge: one clockwise quarter turn of the active tile brush.
        bool rotateTilePressed = false;
        // The configured rotate action turns the tile-decoration brush while
        // placing, leaving the selected decoration's gizmo mode unchanged.
        bool rotateTileDecorationPressed = false;
        bool scaleGizmoPressed = false;
        // For the ground paint brush: a step down, none or a step up.
        int brushSizeStep = 0;
        int brushHardnessStep = 0;
        bool swapBrushTexturePressed = false;
        bool pointerCaptured = false;
    };

    // Arrow keys and Enter always move through lists and dialogs, alongside
    // whatever is bound to the Move and Confirm actions, and Enter also uses
    // the tool at the Maker board cursor. They are fixed keys, read here and
    // nowhere else. The board cursor's directions are not among them: they
    // are the MakerBoardUp, Down, Left and Right actions.
    struct NavigationKeys {
        GameplayLoop::ButtonState up;
        GameplayLoop::ButtonState down;
        GameplayLoop::ButtonState left;
        GameplayLoop::ButtonState right;
        bool activatePressed = false;
    };

    struct MakerBoardInput {
        GridPosition direction;
        bool togglePressed = false;
        bool activatePressed = false;
        bool contextPressed = false;
    };

    struct Frame {
        GameplayLoop::InputFrame gameplay;
        bool showTopDownView = false;
        bool showOverworldMap = false;
        bool previewPuzzle = false;
        TitleScreenInput title;
        OptionsMenuInput options;
        UiNavigation maker;
        EditorInput makerEditor;
        MakerBoardInput makerBoard;
        NavigationKeys navigationKeys;
        std::optional<InputAction> makerAreaAction;
        bool makerTopDownPressed = false;
        bool makerFrameSelectionPressed = false;
        bool toggleMakerPlaytestPressed = false;
        // Play/Stop Draft plays the draft from the editor and returns to the
        // editor while it plays. Play From Cursor plays with the hero moved
        // to the cursor (and also stops a playing draft).
        bool toggleDraftPlaybackPressed = false;
        bool playDraftFromCursorPressed = false;
        PointerInput pointer;
        EditorInput editor;
    };

    [[nodiscard]] EventResult routeEvent(
        const SDL_Event& event,
        InputState& input,
        const EventContext& context) const;
    [[nodiscard]] BackAction backAction(
        const InputState& input,
        const RoutingContext& context) const;
    [[nodiscard]] Frame routeFrame(
        const InputState& input,
        const RoutingContext& context) const;
};

} // namespace sokoban
