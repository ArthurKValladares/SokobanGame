#include "engine/InputRouter.hpp"

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <array>

namespace sokoban {
namespace {

constexpr std::array makerAreaActions {
    InputAction::MakerSelectArea, InputAction::MakerFloodFill, InputAction::MakerCopySelection,
    InputAction::MakerCutSelection, InputAction::MakerPasteArea, InputAction::MakerEraseSelection,
};

GameplayLoop::ButtonState buttonState(
    const InputState& input,
    InputAction action)
{
    return {
        .pressed = input.actionPressedInPlay(action),
        .down = input.actionDownInPlay(action),
    };
}

InputRouter::EditorInput editorControls(const InputState& input, bool shortcuts)
{
    const auto pressed = [&](InputAction action) {
        return shortcuts && input.actionPressed(action);
    };
    const auto step = [&](InputAction down, InputAction up) {
        return static_cast<int>(pressed(up)) - static_cast<int>(pressed(down));
    };
    std::optional<std::size_t> recentTileSlot;
    for (int slot = 0; slot < editorRecentTileActionCount; ++slot) {
        if (pressed(editorRecentTileAction(slot))) {
            recentTileSlot = static_cast<std::size_t>(slot);
            break;
        }
    }
    return {
        .pointerPosition = input.mousePosition(),
        .primaryPressed = input.mouseButtonPressed(SDL_BUTTON_LEFT),
        .primaryDown = input.mouseButtonDown(SDL_BUTTON_LEFT),
        .secondaryPressed = input.mouseButtonPressed(SDL_BUTTON_RIGHT),
        .undoPressed = input.actionPressed(InputAction::Undo),
        .redoPressed = pressed(InputAction::EditorRedo),
        .savePressed = pressed(InputAction::EditorSave),
        .layerUpPressed = pressed(InputAction::EditorLayerUp),
        .layerDownPressed = pressed(InputAction::EditorLayerDown),
        .cycleToolPressed = pressed(InputAction::EditorCycleTool),
        .toggleLayerLockPressed = pressed(InputAction::EditorToggleLayerLock),
        .recentTileSlot = recentTileSlot,
        .pickModifier = input.actionDown(InputAction::EditorPickTile),
        .lineConstraint = input.actionDown(InputAction::EditorStraightLine),
        .deleting = input.actionDown(InputAction::EditorDeleteTile),
        .replaceLayer = input.actionDown(InputAction::EditorReplaceTile),
        .moving = input.actionDown(InputAction::EditorMoveTile),
        .rotateTilePressed = pressed(InputAction::EditorRotateTile),
        .brushSizeStep = step(InputAction::BrushSmaller, InputAction::BrushLarger),
        .brushHardnessStep = step(InputAction::BrushSofter, InputAction::BrushHarder),
        .swapBrushTexturePressed = pressed(InputAction::BrushSwapTexture),
    };
}

InputRouter::NavigationKeys navigationKeys(const InputState& input)
{
    const auto key = [&](SDL_Scancode scancode) {
        return GameplayLoop::ButtonState {
            .pressed = input.keyPressed(scancode),
            .down = input.keyDown(scancode),
        };
    };
    return {
        .up = key(SDL_SCANCODE_UP),
        .down = key(SDL_SCANCODE_DOWN),
        .left = key(SDL_SCANCODE_LEFT),
        .right = key(SDL_SCANCODE_RIGHT),
        .activatePressed = input.keyPressed(SDL_SCANCODE_RETURN) ||
            input.keyPressed(SDL_SCANCODE_KP_ENTER),
    };
}

bool makerNavigationPressed(const InputState& input, InputAction navigationAction)
{
    if (!input.actionPressed(navigationAction)) return false;

    // Maker navigation uses the gameplay directions. A shared binding, such
    // as D for Move Right and Delete Tile, belongs to the editor.
    constexpr std::array shortcuts {
        InputAction::Undo, InputAction::EditorRedo, InputAction::EditorSave,
        InputAction::EditorLayerUp, InputAction::EditorLayerDown, InputAction::EditorCycleTool,
        InputAction::EditorToggleLayerLock, InputAction::EditorRotateTile, InputAction::EditorPickTile,
        InputAction::EditorStraightLine, InputAction::EditorDeleteTile, InputAction::EditorReplaceTile,
        InputAction::EditorMoveTile, InputAction::EditorPlayDraft,
        InputAction::ShowTopDownView, InputAction::MakerFrameSelection, InputAction::MakerBoardFocus,
        InputAction::BrushSmaller, InputAction::BrushLarger, InputAction::BrushSofter,
        InputAction::BrushHarder, InputAction::BrushSwapTexture,
    };
    const auto& navigation = input.bindings().forAction(navigationAction);
    const auto sharesPressedBinding = [&](InputAction shortcut) {
        if (!input.actionPressed(shortcut)) return false;
        const auto& bindings = input.bindings().forAction(shortcut);
        return std::ranges::find_first_of(navigation, bindings) != navigation.end();
    };
    if (std::ranges::any_of(shortcuts, sharesPressedBinding) ||
        std::ranges::any_of(makerAreaActions, sharesPressedBinding)) return false;
    for (int slot = 0; slot < editorRecentTileActionCount; ++slot) {
        if (sharesPressedBinding(editorRecentTileAction(slot))) return false;
    }
    return true;
}

} // namespace

InputRouter::EventResult InputRouter::routeEvent(
    const SDL_Event& event,
    InputState& input,
    const EventContext& context) const
{
    EventResult result;
    result.closeRequested = event.type == SDL_EVENT_QUIT;

    if (context.bindingCapture) {
        result.bindingCandidate = InputState::bindingCandidate(event);
    }

    const bool keyboardEvent =
        event.type == SDL_EVENT_KEY_DOWN ||
        event.type == SDL_EVENT_KEY_UP;
    const bool mouseEvent =
        event.type == SDL_EVENT_MOUSE_MOTION ||
        event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
        event.type == SDL_EVENT_MOUSE_BUTTON_UP ||
        event.type == SDL_EVENT_MOUSE_WHEEL;
    // Held editor modifiers, the modifier keys chords need, and the gizmo
    // keys keep their physical state accurate while a panel has keyboard
    // focus; they only change what the next viewport click does.
    const auto boundTo = [&](InputAction action) {
        return input.keyBoundToAction(event.key.scancode, action);
    };
    const bool editorEditModifier = keyboardEvent &&
        context.editorEditing &&
        (boundTo(InputAction::EditorReplaceTile) ||
            boundTo(InputAction::EditorDeleteTile) ||
            boundTo(InputAction::EditorMoveTile) ||
            boundTo(InputAction::EditorPickTile) ||
            boundTo(InputAction::EditorPaintLinkColor) ||
            boundTo(InputAction::EditorStraightLine) ||
            boundTo(InputAction::EditorRotateTile) ||
            boundTo(InputAction::EditorGizmoTranslate) ||
            boundTo(InputAction::EditorGizmoRotate) ||
            boundTo(InputAction::EditorGizmoScale) ||
            InputState::isModifierKey(event.key.scancode));
    const bool menuBackKey = keyboardEvent &&
        input.keyBoundToAction(event.key.scancode, InputAction::MenuBack);

    const bool allowKeyboard = !keyboardEvent ||
        context.shellMenuOpen ||
        !context.keyboardCaptured ||
        event.type == SDL_EVENT_KEY_UP ||
        editorEditModifier ||
        menuBackKey;
    const bool allowMouse = !mouseEvent ||
        context.shellMenuOpen ||
        !context.mouseCaptured ||
        event.type == SDL_EVENT_MOUSE_BUTTON_UP;
    const bool suppressPressForBindingCapture = context.bindingCapture &&
        ((keyboardEvent && !menuBackKey) ||
            event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
            event.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
            event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION);

    if (suppressPressForBindingCapture) {
        // Capture owns the edge, but InputState still needs the current
        // physical value. In particular, dropping releases or neutral axis
        // motion would leave an action held after capture ends.
        input.handleEvent(event, InputState::PressPolicy::Suppress);
        result.forwardedToInput = true;
    } else if (allowKeyboard && allowMouse) {
        input.handleEvent(event);
        result.forwardedToInput = true;
    }
    return result;
}

InputRouter::BackAction InputRouter::backAction(
    const InputState& input,
    const RoutingContext& context) const
{
    if (!input.actionPressed(InputAction::MenuBack)) {
        return BackAction::None;
    }
    if (context.nativeTextEditing) return BackAction::ShellBack;
    if (context.makerPlaying) {
        return context.lecternOpen && !context.optionsOpen
            ? BackAction::None : BackAction::ShellBack;
    }
    if (context.makerOpen) return BackAction::ShellBack;
    if (context.lecternOpen) return BackAction::None;
    if (context.draftExitConfirmationOpen) {
        return BackAction::CloseDraftConfirmation;
    }
    if (context.draftPlaying) {
        return BackAction::OpenDraftConfirmation;
    }
    if (context.editorEditing && context.decorationPlacementReady) {
        return BackAction::CancelDecorationPlacement;
    }
    return BackAction::ShellBack;
}

InputRouter::Frame InputRouter::routeFrame(
    const InputState& input,
    const RoutingContext& context) const
{
    const bool up = input.actionPressed(InputAction::MoveUp);
    const bool down = input.actionPressed(InputAction::MoveDown);
    const bool left = input.actionPressed(InputAction::MoveLeft);
    const bool right = input.actionPressed(InputAction::MoveRight);
    const bool confirm = input.actionPressed(InputAction::MenuConfirm);
    const bool makerActive = context.makerOpen || context.makerPlaying;
    const bool shellOpen = context.optionsOpen || context.titleOpen || makerActive;
    const bool gameplayActive = !context.nativeTextEditing &&
        (context.makerPlaying
            ? !context.optionsOpen
            : !shellOpen && !context.editorEditing && !context.draftExitConfirmationOpen);

    Frame frame;
    frame.navigationKeys = navigationKeys(input);
    if (gameplayActive) {
        frame.showTopDownView =
            input.actionDownInPlay(InputAction::ShowTopDownView);
        if (!context.makerPlaying) {
            frame.showOverworldMap =
                input.actionDownInPlay(InputAction::ShowOverworldMap);
            frame.previewPuzzle =
                input.actionDownInPlay(InputAction::PreviewPuzzle);
        }
        frame.gameplay = {
            .up = buttonState(input, InputAction::MoveUp),
            .down = buttonState(input, InputAction::MoveDown),
            .left = buttonState(input, InputAction::MoveLeft),
            .right = buttonState(input, InputAction::MoveRight),
            .undoPressed = input.actionPressedInPlay(InputAction::Undo),
            .undoDown = input.actionDownInPlay(InputAction::Undo),
            .restartPressed = input.actionPressedInPlay(InputAction::Restart),
            .cycleHeroPressed = input.actionPressedInPlay(InputAction::CycleHero),
            .interactPressed = input.actionPressedInPlay(InputAction::MenuConfirm),
            .dismissPressed = input.actionPressedInPlay(InputAction::MenuBack),
            .handleGemPressed = input.actionPressedInPlay(InputAction::HandleGem),
            .runDown = input.actionDownInPlay(InputAction::Run),
            .fastTimeDown = input.actionDownInPlay(InputAction::FastTime),
            .runSlowTimeDown = input.actionDownInPlay(InputAction::RunSlowTime),
        };
    }
    const bool gamepadActive = input.activeDevice() == ActiveInputDevice::Gamepad;
    if (context.titleOpen && !context.optionsOpen && !makerActive &&
        (!context.nativeTextEditing || gamepadActive)) {
        frame.title = { up, down, left, right, confirm };
    }
    if (context.optionsOpen && !context.nativeTextEditing) {
        frame.options = { up, down, left, right, confirm };
    }
    const bool makerDialogGamepad = context.makerDialogOpen && gamepadActive;
    const bool makerShortcuts = makerActive && !context.optionsOpen &&
        !context.makerDialogOpen && !context.nativeTextEditing &&
        !context.keyboardCaptured && !context.lecternOpen;
    if (context.makerOpen && !context.makerPlaying && !context.optionsOpen &&
        !(context.makerBoardFocused && makerShortcuts) &&
        (!context.nativeTextEditing || makerDialogGamepad)) {
        const auto navigate = [&](InputAction action) {
            return makerShortcuts ? makerNavigationPressed(input, action) : input.actionPressed(action);
        };
        frame.maker = {
            .previous = navigate(InputAction::MoveUp) || navigate(InputAction::MoveLeft),
            .next = navigate(InputAction::MoveDown) || navigate(InputAction::MoveRight),
            .activate = navigate(InputAction::MenuConfirm),
        };
    }
    if (makerShortcuts) {
        frame.toggleMakerPlaytestPressed = input.actionPressed(InputAction::EditorPlayDraft);
        if (!context.makerPlaying) {
            frame.makerEditor = editorControls(input, true);
            frame.makerEditor.translateGizmoPressed = input.actionPressed(InputAction::EditorGizmoTranslate);
            frame.makerEditor.rotateGizmoPressed = input.actionPressed(InputAction::EditorGizmoRotate);
            frame.makerEditor.scaleGizmoPressed = input.actionPressed(InputAction::EditorGizmoScale);
            frame.makerBoard.togglePressed = input.actionPressed(InputAction::MakerBoardFocus);
            if (context.makerBoardFocused) {
                // A press that begins and ends inside one frame still counts.
                const auto held = [&](InputAction action) {
                    return static_cast<int>(input.actionDown(action) || input.actionPressed(action));
                };
                frame.makerBoard.direction = {
                    held(InputAction::MakerBoardRight) - held(InputAction::MakerBoardLeft),
                    held(InputAction::MakerBoardDown) - held(InputAction::MakerBoardUp),
                };
                frame.makerBoard.activatePressed = confirm || frame.navigationKeys.activatePressed;
                frame.makerBoard.contextPressed = input.actionPressed(InputAction::MakerBoardContext);
            }
            frame.makerTopDownPressed = input.actionPressed(InputAction::ShowTopDownView);
            frame.makerFrameSelectionPressed = input.actionPressed(InputAction::MakerFrameSelection);
            const auto areaAction = std::ranges::find_if(makerAreaActions,
                [&](InputAction action) { return input.actionPressed(action); });
            if (areaAction != makerAreaActions.end()) frame.makerAreaAction = *areaAction;
        }
    }
    if (makerActive && !context.makerPlaying && context.makerVariationMenuOpen &&
        !context.optionsOpen && !context.nativeTextEditing &&
        !context.keyboardCaptured && !context.lecternOpen) {
        frame.makerEditor.rotateTilePressed = input.actionPressed(InputAction::EditorRotateTile);
    }

    if ((context.editorEditing || context.draftPlaying) && !shellOpen &&
        !context.keyboardCaptured && !context.nativeTextEditing) {
        const bool fromCursor =
            input.actionPressed(InputAction::EditorPlayFromCursor);
        frame.toggleDraftPlaybackPressed =
            input.actionPressed(InputAction::EditorPlayDraft) ||
            // While playing, either key returns to the editor.
            (context.draftPlaying && fromCursor);
        frame.playDraftFromCursorPressed =
            context.editorEditing && fromCursor;
    }

    frame.pointer = {
        .position = input.mousePosition(),
        .primaryDown = input.mouseButtonDown(SDL_BUTTON_LEFT),
        .primaryPressedAt = input.primaryPressPosition(),
        .primaryReleasedAt = input.primaryReleasePosition(),
        .primaryReleaseClicks = input.primaryReleaseClicks(),
        .wheel = input.mouseWheel(),
        .wheelPosition = input.mouseWheelPosition(),
        .middleDown = input.mouseButtonDown(SDL_BUTTON_MIDDLE),
        .middlePressedAt = input.middlePressPosition(),
        .middleReleasedAt = input.middleReleasePosition(),
    };
    if (context.editorEditing && !shellOpen && !context.nativeTextEditing) {
        // A focused text field or panel owns the keyboard. Held modifiers
        // still apply so a panel click does not strand them.
        const bool shortcuts = !context.keyboardCaptured;
        const auto pressed = [&](InputAction action) {
            return shortcuts && input.actionPressed(action);
        };
        frame.editor = editorControls(input, shortcuts);
        frame.editor.paintLinkColorModifier = input.actionDown(InputAction::EditorPaintLinkColor);
        frame.editor.translateGizmoPressed = pressed(InputAction::EditorGizmoTranslate);
        frame.editor.rotateGizmoPressed = !context.tilePlacementReady &&
            !context.tileDecorationPlacementReady && pressed(InputAction::EditorGizmoRotate);
        const bool rotateTile = context.editorViewportShortcutsAllowed &&
            input.actionPressed(InputAction::EditorRotateTile);
        frame.editor.rotateTilePressed = context.tilePlacementReady && rotateTile;
        frame.editor.rotateTileDecorationPressed = context.tileDecorationPlacementReady && rotateTile;
        frame.editor.scaleGizmoPressed = pressed(InputAction::EditorGizmoScale);
        frame.editor.pointerCaptured = context.mouseCaptured;
    }
    return frame;
}

} // namespace sokoban
