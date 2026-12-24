#include "TestHarness.hpp"

#include "engine/InputRouter.hpp"
#include "engine/PlayerProfile.hpp"
#include "engine/ui/SelectorPrompt.hpp"

#include <SDL3/SDL.h>

#include <cstddef>
#include <initializer_list>
#include <iostream>
#include <optional>

namespace {

SDL_Event keyEvent(Uint32 type, SDL_Scancode scancode)
{
    SDL_Event event {};
    event.type = type;
    event.key.scancode = scancode;
    return event;
}

SDL_Event gamepadButtonEvent(Uint32 type, SDL_GamepadButton button)
{
    SDL_Event event {};
    event.type = type;
    event.gbutton.which = 42;
    event.gbutton.button = static_cast<Uint8>(button);
    return event;
}

SDL_Event gamepadAxisEvent(SDL_GamepadAxis axis, Sint16 value)
{
    SDL_Event event {};
    event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    event.gaxis.which = 42;
    event.gaxis.axis = static_cast<Uint8>(axis);
    event.gaxis.value = value;
    return event;
}

void pressKey(
    sokoban::InputRouter& router,
    sokoban::InputState& input,
    SDL_Scancode scancode)
{
    (void)router.routeEvent(
        keyEvent(SDL_EVENT_KEY_DOWN, scancode), input, {});
}

void testBindingCaptureAndUiCaptureAdmission()
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();

    sokoban::InputRouter::EventResult result = router.routeEvent(
        keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_BACKSPACE),
        input,
        { .bindingCapture = true });
    CHECK(result.bindingCandidate.has_value());
    CHECK(result.forwardedToInput);
    CHECK(input.keyDown(SDL_SCANCODE_BACKSPACE));
    CHECK(!input.keyPressed(SDL_SCANCODE_BACKSPACE));

    result = router.routeEvent(
        keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_ESCAPE),
        input,
        { .bindingCapture = true, .keyboardCaptured = true });
    CHECK(result.bindingCandidate.has_value());
    CHECK(result.forwardedToInput);
    CHECK(input.actionPressed(sokoban::InputAction::MenuBack));

    input.beginFrame();
    result = router.routeEvent(
        keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Z),
        input,
        { .keyboardCaptured = true, .editorEditing = true });
    CHECK(!result.forwardedToInput);
    result = router.routeEvent(
        keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_D),
        input,
        { .keyboardCaptured = true, .editorEditing = true });
    CHECK(result.forwardedToInput);
}

void testBindingCaptureSynchronizesKeyboardRelease()
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_W);
    CHECK(input.actionDown(sokoban::InputAction::MoveUp));

    input.beginFrame();
    const sokoban::InputRouter::EventResult release = router.routeEvent(
        keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_W),
        input,
        { .bindingCapture = true });
    CHECK(release.forwardedToInput);
    CHECK(!release.bindingCandidate.has_value());
    CHECK(!input.actionDown(sokoban::InputAction::MoveUp));
    CHECK(!input.actionPressed(sokoban::InputAction::MoveUp));

    // Completion and cancellation both leave capture by changing the routing
    // context. Neither transition can restore the released key.
    CHECK(!router.routeFrame(input, {}).gameplay.up.down);
    CHECK(!router.routeFrame(input, { .optionsOpen = true }).options.up);
}

void testPointerWheelRouting()
{
    TEST("pointerWheelRouting");
    using namespace sokoban;
    InputRouter router;
    InputState input(false);
    input.beginFrame();
    SDL_Event wheel {};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.x = 0.5f;
    wheel.wheel.y = 1.25f;
    wheel.wheel.mouse_x = 32.0f;
    wheel.wheel.mouse_y = 45.0f;

    CHECK(!router.routeEvent(wheel, input, { .mouseCaptured = true })
        .forwardedToInput);
    CHECK(router.routeFrame(input, {}).pointer.wheel == Vec2 {});
    CHECK(router.routeEvent(wheel, input,
        { .shellMenuOpen = true, .mouseCaptured = true }).forwardedToInput);
    wheel.wheel.x = 0.25f;
    wheel.wheel.y = 0.75f;
    wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    CHECK(router.routeEvent(wheel, input, {}).forwardedToInput);
    SDL_Event motion {};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.x = 200.0f;
    motion.motion.y = 140.0f;
    CHECK(router.routeEvent(motion, input, {}).forwardedToInput);
    const InputRouter::PointerInput pointer =
        router.routeFrame(input, { .optionsOpen = true }).pointer;
    CHECK(pointer.position == (Vec2 { 200.0f, 140.0f }));
    CHECK(pointer.wheelPosition == (Vec2 { 32.0f, 45.0f }));
    CHECK(pointer.wheel == (Vec2 { 0.25f, 0.5f }));
    input.beginFrame();
    CHECK(router.routeFrame(input, {}).pointer.wheel == Vec2 {});
    CHECK(!router.routeFrame(input, {}).pointer.wheelPosition);
}

void testBindingCaptureSynchronizesGamepadButtonStateWithoutAnEdge()
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();
    (void)router.routeEvent(
        gamepadButtonEvent(
            SDL_EVENT_GAMEPAD_BUTTON_DOWN,
            SDL_GAMEPAD_BUTTON_DPAD_UP),
        input,
        {});
    CHECK(input.actionDown(sokoban::InputAction::MoveUp));

    input.beginFrame();
    (void)router.routeEvent(
        gamepadButtonEvent(
            SDL_EVENT_GAMEPAD_BUTTON_UP,
            SDL_GAMEPAD_BUTTON_DPAD_UP),
        input,
        { .bindingCapture = true });
    CHECK(!input.actionDown(sokoban::InputAction::MoveUp));

    (void)router.routeEvent(
        gamepadButtonEvent(
            SDL_EVENT_GAMEPAD_BUTTON_DOWN,
            SDL_GAMEPAD_BUTTON_DPAD_UP),
        input,
        { .bindingCapture = true });
    CHECK(input.actionDown(sokoban::InputAction::MoveUp));
    CHECK(!input.actionPressed(sokoban::InputAction::MoveUp));

    input.beginFrame();
    CHECK(input.actionDown(sokoban::InputAction::MoveUp));
    CHECK(!input.actionPressed(sokoban::InputAction::MoveUp));
}

void testBindingCaptureSynchronizesAxisStateWithoutAnEdge()
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();
    (void)router.routeEvent(
        gamepadAxisEvent(SDL_GAMEPAD_AXIS_LEFTX, -24000), input, {});
    CHECK(input.actionDown(sokoban::InputAction::MoveLeft));

    input.beginFrame();
    (void)router.routeEvent(
        gamepadAxisEvent(SDL_GAMEPAD_AXIS_LEFTX, 0),
        input,
        { .bindingCapture = true });
    CHECK(!input.actionDown(sokoban::InputAction::MoveLeft));
    CHECK(!input.actionPressed(sokoban::InputAction::MoveRight));

    (void)router.routeEvent(
        gamepadAxisEvent(SDL_GAMEPAD_AXIS_LEFTX, 24000),
        input,
        { .bindingCapture = true });
    CHECK(input.actionDown(sokoban::InputAction::MoveRight));
    CHECK(!input.actionPressed(sokoban::InputAction::MoveRight));

    input.beginFrame();
    CHECK(input.actionDown(sokoban::InputAction::MoveRight));
    CHECK(!input.actionPressed(sokoban::InputAction::MoveRight));
}

void testModalFrameRouting()
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_W);
    pressKey(router, input, SDL_SCANCODE_T);
    pressKey(router, input, SDL_SCANCODE_TAB);
    pressKey(router, input, SDL_SCANCODE_V);
    pressKey(router, input, SDL_SCANCODE_B);
    pressKey(router, input, SDL_SCANCODE_Q);
    pressKey(router, input, SDL_SCANCODE_SPACE);

    sokoban::InputRouter::Frame frame = router.routeFrame(
        input,
        { .optionsOpen = true, .titleOpen = true });
    CHECK(frame.options.up);
    CHECK(frame.options.confirm);
    CHECK(!frame.title.up);
    CHECK(!frame.gameplay.up.pressed);
    CHECK(!frame.gameplay.interactPressed);
    CHECK(!frame.gameplay.handleGemPressed);
    CHECK(!frame.gameplay.cycleHeroPressed);
    CHECK(!frame.showTopDownView);
    CHECK(!frame.showOverworldMap);
    CHECK(!frame.previewPuzzle);

    frame = router.routeFrame(input, { .titleOpen = true });
    CHECK(frame.title.up);
    CHECK(frame.title.confirm);
    CHECK(!frame.options.up);
    CHECK(!frame.gameplay.up.pressed);
    CHECK(!frame.gameplay.interactPressed);
    CHECK(!frame.gameplay.handleGemPressed);
    CHECK(!frame.gameplay.cycleHeroPressed);
    CHECK(!frame.showTopDownView);
    CHECK(!frame.showOverworldMap);
    CHECK(!frame.previewPuzzle);

    frame = router.routeFrame(input, {});
    CHECK(frame.gameplay.up.pressed);
    CHECK(frame.gameplay.up.down);
    CHECK(frame.gameplay.interactPressed);
    CHECK(frame.gameplay.handleGemPressed);
    CHECK(frame.gameplay.cycleHeroPressed);
    CHECK(frame.showTopDownView);
    CHECK(frame.showOverworldMap);
    CHECK(frame.previewPuzzle);
}

void testMenuControlsRemainReachableAfterRebinding()
{
    TEST("menuControlsRemainReachableAfterRebinding");
    using namespace sokoban;
    InputRouter router;
    InputState input(false);
    auto bindings = defaultInputBindings();
    assignBinding(bindings, InputAction::MoveUp, KeyboardBinding { "Space" });
    assignBinding(bindings, InputAction::MoveUp, GamepadButtonBinding { "south" });
    input.setBindings(bindings);

    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_SPACE);
    auto frame = router.routeFrame(input, { .titleOpen = true });
    CHECK(frame.title.up);
    CHECK(!frame.title.confirm);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_W);
    frame = router.routeFrame(input, { .titleOpen = true });
    CHECK(frame.title.confirm);
    CHECK(!frame.title.up);

    input.beginFrame();
    (void)router.routeEvent(gamepadButtonEvent(SDL_EVENT_GAMEPAD_BUTTON_DOWN,
        SDL_GAMEPAD_BUTTON_SOUTH), input, {});
    frame = router.routeFrame(input, { .optionsOpen = true });
    CHECK(frame.options.up);
    CHECK(!frame.options.confirm);
    input.beginFrame();
    (void)router.routeEvent(gamepadButtonEvent(SDL_EVENT_GAMEPAD_BUTTON_DOWN,
        SDL_GAMEPAD_BUTTON_DPAD_UP), input, {});
    frame = router.routeFrame(input, { .optionsOpen = true });
    CHECK(frame.options.confirm);
    CHECK(!frame.options.up);

    // A previously keyboard-only action has no gamepad control to trade.
    bindings = defaultInputBindings();
    assignBinding(bindings, InputAction::ShowTopDownView, GamepadButtonBinding { "south" });
    input.setBindings(bindings);
    input.beginFrame();
    (void)router.routeEvent(gamepadButtonEvent(SDL_EVENT_GAMEPAD_BUTTON_DOWN,
        SDL_GAMEPAD_BUTTON_EAST), input, {});
    CHECK(router.routeFrame(input, { .optionsOpen = true }).options.confirm);
}

void testLegacyBindingsRecoverKeyboardConfirmWithoutMovingNavigation()
{
    TEST("legacyBindingsRecoverKeyboardConfirmWithoutMovingNavigation");
    using namespace sokoban;
    PlayerProfile profile;
    auto& oldBindings = profile.settings.input;
    oldBindings.forAction(InputAction::MoveUp).front() = KeyboardBinding { "Space" };
    oldBindings.forAction(InputAction::MenuConfirm) = { GamepadButtonBinding { "south" } };
    const auto decoded = decodePlayerProfile(profile.serialize(ProfileSections::SettingsOnly));
    const auto& bindings = decoded.settings.input;
    CHECK(bindings.forAction(InputAction::MoveUp) == oldBindings.forAction(InputAction::MoveUp));
    CHECK(actionBindingsDisplay(bindings, InputAction::MenuConfirm, BindingDeviceClass::Keyboard) == "Return");
    CHECK(actionBindingsDisplay(bindings, InputAction::MenuConfirm, BindingDeviceClass::Gamepad) == "Pad south");

    InputRouter router;
    InputState input(false);
    input.setBindings(bindings);
    CHECK(input.invalidBindingCount() == 0);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_SPACE);
    auto frame = router.routeFrame(input, { .titleOpen = true });
    CHECK(frame.title.up);
    CHECK(!frame.title.confirm);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_RETURN);
    frame = router.routeFrame(input, { .titleOpen = true });
    CHECK(frame.title.confirm);
    CHECK(!frame.title.up);
}

void testLegacyMenuBindingsRecoverFromUnknownKeysAndSharedAliases()
{
    TEST("legacyMenuBindingsRecoverFromUnknownKeysAndSharedAliases");
    using namespace sokoban;
    PlayerProfile profile;
    auto& oldBindings = profile.settings.input;
    oldBindings.forAction(InputAction::MoveLeft).front() = KeyboardBinding { "No such key" };
    oldBindings.forAction(InputAction::MoveUp).push_back(GamepadButtonBinding { "south" });
    oldBindings.forAction(InputAction::MenuConfirm).back() = GamepadButtonBinding { "a" };
    const auto decoded = decodePlayerProfile(profile.serialize(ProfileSections::SettingsOnly));
    const auto& bindings = decoded.settings.input;
    CHECK(SelectorPrompt::bindingLabel(bindings, InputAction::MoveLeft,
        BindingDeviceClass::Keyboard) == "A");
    CHECK(SelectorPrompt::bindingLabel(bindings, InputAction::MenuConfirm,
        BindingDeviceClass::Gamepad) == "B");

    InputRouter router;
    InputState input(false);
    input.setBindings(bindings);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_A);
    CHECK(router.routeFrame(input, { .titleOpen = true }).title.left);
    input.beginFrame();
    (void)router.routeEvent(gamepadButtonEvent(SDL_EVENT_GAMEPAD_BUTTON_DOWN,
        SDL_GAMEPAD_BUTTON_EAST), input, {});
    const auto frame = router.routeFrame(input, { .optionsOpen = true });
    CHECK(frame.options.confirm);
    CHECK(!frame.options.up);
}

void testBackPriority()
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_ESCAPE);

    CHECK(router.backAction(input, { .draftPlaying = true, .lecternOpen = true }) ==
        sokoban::InputRouter::BackAction::None);
    CHECK(router.routeFrame(input, { .lecternOpen = true }).gameplay.dismissPressed);
    CHECK(router.backAction(input, { .draftPlaying = true }) ==
        sokoban::InputRouter::BackAction::OpenDraftConfirmation);
    CHECK(router.backAction(
        input,
        { .draftPlaying = true, .draftExitConfirmationOpen = true }) ==
        sokoban::InputRouter::BackAction::CloseDraftConfirmation);
    CHECK(router.backAction(input, {}) ==
        sokoban::InputRouter::BackAction::ShellBack);
    CHECK(router.backAction(
        input,
        { .editorEditing = true, .decorationPlacementReady = true }) ==
        sokoban::InputRouter::BackAction::CancelDecorationPlacement);

    input.beginFrame();
    CHECK(router.backAction(input, {}) ==
        sokoban::InputRouter::BackAction::None);
}

void testEditorFrameUsesConfiguredControls()
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_Z);
    pressKey(router, input, SDL_SCANCODE_D);
    pressKey(router, input, SDL_SCANCODE_Q);
    pressKey(router, input, SDL_SCANCODE_R);
    pressKey(router, input, SDL_SCANCODE_M);
    pressKey(router, input, SDL_SCANCODE_T);
    pressKey(router, input, SDL_SCANCODE_S);

    const sokoban::InputRouter::Frame frame = router.routeFrame(
        input,
        { .editorEditing = true, .mouseCaptured = true });
    CHECK(frame.editor.undoPressed);
    CHECK(frame.editor.deleting);
    CHECK(frame.editor.replaceLayer);
    CHECK(frame.editor.moving);
    CHECK(frame.editor.rotateGizmoPressed);
    CHECK(frame.editor.translateGizmoPressed);
    CHECK(frame.editor.scaleGizmoPressed);
    CHECK(frame.editor.pointerCaptured);
    CHECK(!frame.gameplay.undoPressed);
}

void testEditorFrameRespectsRemappedTileControls()
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    sokoban::InputBindings bindings = sokoban::defaultInputBindings();
    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::EditorMoveTile,
        sokoban::KeyboardBinding { "P" });
    input.setBindings(bindings);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_P);

    const sokoban::InputRouter::Frame frame = router.routeFrame(
        input, { .editorEditing = true });
    CHECK(frame.editor.moving);
}

void testMakerAreaShortcutsRespectContext()
{
    TEST("makerAreaShortcutsRespectContext");
    using namespace sokoban;
    InputRouter router;
    InputState input(false);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_LCTRL);
    pressKey(router, input, SDL_SCANCODE_C);
    const auto copy = router.routeFrame(input, { .makerOpen = true });
    CHECK(copy.makerAreaAction == InputAction::MakerCopySelection);
    CHECK(!copy.makerBoard.togglePressed);
    CHECK(!router.routeFrame(input, { .makerOpen = true, .makerPlaying = true }).makerAreaAction);
    CHECK(!router.routeFrame(input, { .makerOpen = true, .nativeTextEditing = true }).makerAreaAction);
    CHECK(!router.routeFrame(input, { .makerOpen = true, .makerDialogOpen = true }).makerAreaAction);
    CHECK(!router.routeFrame(input, { .editorEditing = true }).makerAreaAction);
}

void testMakerViewportShortcutsAndPanEdges()
{
    TEST("makerViewportShortcutsAndPanEdges");
    using namespace sokoban;
    InputRouter router;
    InputState input(false);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_T);
    pressKey(router, input, SDL_SCANCODE_F);
    const auto workspace = router.routeFrame(input, { .makerOpen = true });
    CHECK(workspace.makerTopDownPressed && workspace.makerFrameSelectionPressed);
    for (const auto context : { InputRouter::RoutingContext { .makerOpen = true, .nativeTextEditing = true },
             InputRouter::RoutingContext { .makerOpen = true, .makerDialogOpen = true },
             InputRouter::RoutingContext { .makerOpen = true, .makerPlaying = true },
             InputRouter::RoutingContext { .editorEditing = true } }) {
        const auto frame = router.routeFrame(input, context);
        CHECK(!frame.makerTopDownPressed && !frame.makerFrameSelectionPressed);
    }
    input.beginFrame();
    CHECK(!router.routeFrame(input, { .makerOpen = true }).makerTopDownPressed);

    SDL_Event button {};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.button = SDL_BUTTON_MIDDLE;
    button.button.x = 20.0f;
    button.button.y = 30.0f;
    (void)router.routeEvent(button, input, { .shellMenuOpen = true });
    auto pointer = router.routeFrame(input, { .makerOpen = true }).pointer;
    CHECK(pointer.middleDown && pointer.middlePressedAt == (Vec2 { 20.0f, 30.0f }));
    CHECK(!pointer.primaryDown && !pointer.primaryPressedAt);
    input.beginFrame();
    CHECK(!router.routeFrame(input, { .makerOpen = true }).pointer.middlePressedAt);
    button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    button.button.x = 90.0f;
    (void)router.routeEvent(button, input, { .shellMenuOpen = true });
    pointer = router.routeFrame(input, { .makerOpen = true }).pointer;
    CHECK(!pointer.middleDown && pointer.middleReleasedAt == (Vec2 { 90.0f, 30.0f }));
    CHECK(!pointer.primaryReleasedAt);
}

void testMakerBoardCursorOwnsEditingInput()
{
    TEST("makerBoardCursorOwnsEditingInput");
    using namespace sokoban;
    InputRouter router;
    InputState keyboard(false);
    keyboard.beginFrame();
    pressKey(router, keyboard, SDL_SCANCODE_C);
    CHECK(router.routeFrame(keyboard, { .makerOpen = true }).makerBoard.togglePressed);

    keyboard.beginFrame();
    pressKey(router, keyboard, SDL_SCANCODE_RIGHT);
    pressKey(router, keyboard, SDL_SCANCODE_RETURN);
    pressKey(router, keyboard, SDL_SCANCODE_D);
    const auto focused = router.routeFrame(keyboard, { .makerOpen = true, .makerBoardFocused = true });
    CHECK(focused.makerBoard.direction == (GridPosition { 1, 0 }));
    CHECK(focused.makerBoard.activatePressed);
    CHECK(focused.makerEditor.deleting);
    CHECK(!focused.maker.activate && !focused.maker.previous && !focused.maker.next);

    InputState gamepad(false);
    gamepad.beginFrame();
    const auto pressButton = [&](SDL_GamepadButton button) {
        (void)router.routeEvent(gamepadButtonEvent(SDL_EVENT_GAMEPAD_BUTTON_DOWN, button), gamepad, {});
    };
    pressButton(SDL_GAMEPAD_BUTTON_BACK);
    CHECK(router.routeFrame(gamepad, { .makerOpen = true }).makerBoard.togglePressed);
    gamepad.beginFrame();
    pressButton(SDL_GAMEPAD_BUTTON_DPAD_UP);
    pressButton(SDL_GAMEPAD_BUTTON_SOUTH);
    pressButton(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    const auto board = router.routeFrame(gamepad, { .makerOpen = true, .makerBoardFocused = true });
    CHECK(board.makerBoard.direction == (GridPosition { 0, -1 }));
    CHECK(board.makerBoard.activatePressed && board.makerBoard.contextPressed);
    const auto picker = router.routeFrame(gamepad, { .makerOpen = true, .nativeTextEditing = true,
        .makerDialogOpen = true, .makerBoardFocused = true });
    CHECK(picker.makerBoard.direction == GridPosition {});
    CHECK(!picker.makerBoard.activatePressed && !picker.makerBoard.contextPressed);
    CHECK(picker.maker.previous && picker.maker.activate);
    CHECK(!router.routeFrame(gamepad, { .makerOpen = true, .makerPlaying = true,
        .makerBoardFocused = true }).makerBoard.activatePressed);

    // The directions are actions of their own. On a keyboard the gameplay
    // directions do not move the cursor, because W, A, S and D edit.
    const auto boardDirection = [&](InputState& input, SDL_Scancode key) {
        input.beginFrame();
        pressKey(router, input, key);
        const auto direction = router.routeFrame(
            input, { .makerOpen = true, .makerBoardFocused = true }).makerBoard.direction;
        (void)router.routeEvent(keyEvent(SDL_EVENT_KEY_UP, key), input, {});
        return direction;
    };
    InputState defaults(false);
    CHECK(boardDirection(defaults, SDL_SCANCODE_UP) == (GridPosition { 0, -1 }));
    CHECK(boardDirection(defaults, SDL_SCANCODE_DOWN) == (GridPosition { 0, 1 }));
    CHECK(boardDirection(defaults, SDL_SCANCODE_LEFT) == (GridPosition { -1, 0 }));
    CHECK(boardDirection(defaults, SDL_SCANCODE_W) == GridPosition {});
    // Without the board cursor the same keys do nothing to it.
    defaults.beginFrame();
    pressKey(router, defaults, SDL_SCANCODE_UP);
    CHECK(router.routeFrame(defaults, { .makerOpen = true }).makerBoard.direction == GridPosition {});

    // A rebound direction moves the cursor, and the key it left does not.
    auto bindings = defaultInputBindings();
    assignBinding(bindings, InputAction::MakerBoardRight, KeyboardBinding { "L" });
    InputState rebound(false);
    rebound.setBindings(bindings);
    CHECK(boardDirection(rebound, SDL_SCANCODE_L) == (GridPosition { 1, 0 }));
    CHECK(boardDirection(rebound, SDL_SCANCODE_RIGHT) == GridPosition {});
    CHECK(boardDirection(rebound, SDL_SCANCODE_LEFT) == (GridPosition { -1, 0 }));
}

void testEditorGizmoShortcutsRespectKeyboardCapture()
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_R);
    pressKey(router, input, SDL_SCANCODE_T);
    pressKey(router, input, SDL_SCANCODE_S);

    const sokoban::InputRouter::Frame frame = router.routeFrame(
        input,
        { .editorEditing = true, .keyboardCaptured = true });
    CHECK(!frame.editor.rotateGizmoPressed);
    CHECK(!frame.editor.translateGizmoPressed);
    CHECK(!frame.editor.scaleGizmoPressed);
}

void testTileDecorationRotationUsesOneExclusivePress()
{
    TEST("tileDecorationRotationUsesOneExclusivePress");
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    const sokoban::InputRouter::RoutingContext placing {
        .editorEditing = true,
        .decorationPlacementReady = true,
        .tileDecorationPlacementReady = true,
        .editorViewportShortcutsAllowed = true,
    };
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_R);
    auto frame = router.routeFrame(input, placing);
    CHECK(frame.editor.rotateTileDecorationPressed);
    CHECK(!frame.editor.rotateGizmoPressed);
    CHECK(!frame.gameplay.restartPressed);

    // Holding R, including an OS key-repeat event, must not turn again.
    input.beginFrame();
    frame = router.routeFrame(input, placing);
    CHECK(!frame.editor.rotateTileDecorationPressed);
    CHECK(!frame.editor.rotateGizmoPressed);
    SDL_Event repeat = keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_R);
    repeat.key.repeat = true;
    (void)router.routeEvent(repeat, input, { .editorEditing = true });
    CHECK(!router.routeFrame(input, placing).editor.rotateTileDecorationPressed);

    (void)router.routeEvent(
        keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_R), input, {});
    pressKey(router, input, SDL_SCANCODE_R);
    frame = router.routeFrame(input, placing);
    CHECK(frame.editor.rotateTileDecorationPressed);
    CHECK(!frame.editor.rotateGizmoPressed);

    // Canceling placement restores R's existing gizmo behavior. The mesh
    // decoration tool continues to use its gizmo even while a mesh is armed.
    frame = router.routeFrame(input, { .editorEditing = true });
    CHECK(frame.editor.rotateGizmoPressed);
    CHECK(!frame.editor.rotateTileDecorationPressed);
    frame = router.routeFrame(input, {
        .editorEditing = true, .decorationPlacementReady = true,
    });
    CHECK(frame.editor.rotateGizmoPressed);
    CHECK(!frame.editor.rotateTileDecorationPressed);
}

void testTileDecorationRotationRespectsRebindingAndCapture()
{
    TEST("tileDecorationRotationRespectsRebindingAndCapture");
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    sokoban::InputBindings bindings = sokoban::defaultInputBindings();
    sokoban::assignBinding(
        bindings, sokoban::InputAction::EditorRotateTile,
        sokoban::KeyboardBinding { "P" });
    input.setBindings(bindings);
    sokoban::InputRouter::RoutingContext placing {
        .editorEditing = true,
        .decorationPlacementReady = true,
        .tileDecorationPlacementReady = true,
        .editorViewportShortcutsAllowed = true,
    };
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_R);
    CHECK(!router.routeFrame(input, placing).editor.rotateTileDecorationPressed);
    pressKey(router, input, SDL_SCANCODE_P);
    auto frame = router.routeFrame(input, placing);
    CHECK(frame.editor.rotateTileDecorationPressed);
    CHECK(!frame.editor.rotateGizmoPressed);

    placing.keyboardCaptured = true;
    placing.editorViewportShortcutsAllowed = false;
    frame = router.routeFrame(input, placing);
    CHECK(!frame.editor.rotateTileDecorationPressed);
    CHECK(!frame.editor.rotateGizmoPressed);
    placing.keyboardCaptured = false;
    placing.editorViewportShortcutsAllowed = true;
    placing.optionsOpen = true;
    frame = router.routeFrame(input, placing);
    CHECK(!frame.editor.rotateTileDecorationPressed);
    CHECK(!frame.editor.rotateGizmoPressed);
    placing.optionsOpen = false;
    placing.titleOpen = true;
    CHECK(!router.routeFrame(input, placing).editor.rotateTileDecorationPressed);
    placing.titleOpen = false;

    // Capture updates physical key state without queuing a rotation for when
    // focus returns to the viewport.
    input.beginFrame();
    (void)router.routeEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_P), input, {});
    (void)router.routeEvent(
        keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_P), input,
        { .bindingCapture = true, .editorEditing = true });
    CHECK(!router.routeFrame(input, placing).editor.rotateTileDecorationPressed);
}

void testTileDecorationRotationAfterPaletteFocus()
{
    TEST("tileDecorationRotationAfterPaletteFocus");
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    sokoban::InputRouter::RoutingContext placing {
        .editorEditing = true,
        .decorationPlacementReady = true,
        .tileDecorationPlacementReady = true,
        // Clicking a palette radio button or Place Selected leaves passive
        // keyboard focus in the panel until the first viewport click.
        .keyboardCaptured = true,
        .editorViewportShortcutsAllowed = true,
    };
    input.beginFrame();
    const auto result = router.routeEvent(
        keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_R), input,
        { .keyboardCaptured = true, .editorEditing = true });
    CHECK(result.forwardedToInput);
    SDL_Event click {};
    click.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    click.button.button = SDL_BUTTON_LEFT;
    (void)router.routeEvent(click, input, {});
    auto frame = router.routeFrame(input, placing);
    CHECK(frame.editor.rotateTileDecorationPressed);
    CHECK(frame.editor.primaryPressed);
    CHECK(!frame.editor.rotateGizmoPressed);
    CHECK(!frame.gameplay.restartPressed);

    // Hovering the palette or an active text/numeric field or popup keeps
    // ownership of the key. Permission only bypasses passive focus.
    placing.editorViewportShortcutsAllowed = false;
    frame = router.routeFrame(input, placing);
    CHECK(!frame.editor.rotateTileDecorationPressed);
    CHECK(!frame.editor.rotateGizmoPressed);
    placing.keyboardCaptured = false;
    frame = router.routeFrame(input, placing);
    CHECK(!frame.editor.rotateTileDecorationPressed);
    CHECK(!frame.editor.rotateGizmoPressed);

    // Returning to the viewport with R held must not queue a missed turn.
    input.beginFrame();
    placing.editorViewportShortcutsAllowed = true;
    CHECK(!router.routeFrame(input, placing).editor.rotateTileDecorationPressed);
    (void)router.routeEvent(
        keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_R), input, {});
    pressKey(router, input, SDL_SCANCODE_R);
    CHECK(router.routeFrame(input, placing).editor.rotateTileDecorationPressed);
}

void testTileRotationUsesOnePressAndKeepsReplaceIndependent()
{
    TEST("tileRotationUsesOnePressAndKeepsReplaceIndependent");
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    sokoban::InputRouter::RoutingContext placing {
        .editorEditing = true,
        .tilePlacementReady = true,
        .keyboardCaptured = true,
        .editorViewportShortcutsAllowed = true,
    };
    input.beginFrame();
    CHECK(router.routeEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_R), input,
        { .keyboardCaptured = true, .editorEditing = true }).forwardedToInput);
    auto frame = router.routeFrame(input, placing);
    CHECK(frame.editor.rotateTilePressed);
    CHECK(!frame.editor.rotateTileDecorationPressed);
    CHECK(!frame.editor.rotateGizmoPressed);
    CHECK(!frame.editor.replaceLayer);
    CHECK(!frame.gameplay.restartPressed);
    pressKey(router, input, SDL_SCANCODE_Q);
    CHECK(router.routeFrame(input, placing).editor.replaceLayer);

    input.beginFrame();
    SDL_Event repeat = keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_R);
    repeat.key.repeat = true;
    (void)router.routeEvent(repeat, input, { .editorEditing = true });
    CHECK(!router.routeFrame(input, placing).editor.rotateTilePressed);
    (void)router.routeEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_R), input, {});
    pressKey(router, input, SDL_SCANCODE_R);
    CHECK(router.routeFrame(input, placing).editor.rotateTilePressed);

    placing.editorViewportShortcutsAllowed = false;
    CHECK(!router.routeFrame(input, placing).editor.rotateTilePressed);
    placing.editorViewportShortcutsAllowed = true;
    placing.optionsOpen = true;
    CHECK(!router.routeFrame(input, placing).editor.rotateTilePressed);
    placing.optionsOpen = false;
    placing.titleOpen = true;
    CHECK(!router.routeFrame(input, placing).editor.rotateTilePressed);
    placing.titleOpen = false;

    auto bindings = sokoban::defaultInputBindings();
    sokoban::assignBinding(bindings, sokoban::InputAction::EditorRotateTile,
        sokoban::KeyboardBinding { "P" });
    input.setBindings(bindings);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_R);
    CHECK(!router.routeFrame(input, placing).editor.rotateTilePressed);
    CHECK(router.routeEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_P), input,
        { .keyboardCaptured = true, .editorEditing = true }).forwardedToInput);
    CHECK(router.routeFrame(input, placing).editor.rotateTilePressed);

    input.beginFrame();
    (void)router.routeEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_P), input, {});
    (void)router.routeEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_P), input,
        { .bindingCapture = true, .editorEditing = true });
    CHECK(!router.routeFrame(input, placing).editor.rotateTilePressed);
}

void testEditorPointerExposesPressAndHold()
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();

    SDL_Event press {};
    press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    press.button.button = SDL_BUTTON_LEFT;
    (void)router.routeEvent(press, input, {});

    // On the press frame both are set.
    sokoban::InputRouter::Frame frame =
        router.routeFrame(input, { .editorEditing = true });
    CHECK(frame.editor.primaryPressed);
    CHECK(frame.editor.primaryDown);

    // On the next frame the button is still held but no longer newly pressed.
    // Brush strokes key off the held state: driving them from primaryPressed
    // ends every stroke one frame after it starts, so dragging is impossible
    // and a click paints at most a single dot.
    input.beginFrame();
    frame = router.routeFrame(input, { .editorEditing = true });
    CHECK(!frame.editor.primaryPressed);
    CHECK(frame.editor.primaryDown);

    SDL_Event release {};
    release.type = SDL_EVENT_MOUSE_BUTTON_UP;
    release.button.button = SDL_BUTTON_LEFT;
    (void)router.routeEvent(release, input, {});
    frame = router.routeFrame(input, { .editorEditing = true });
    CHECK(!frame.editor.primaryPressed);
    CHECK(!frame.editor.primaryDown);
}

void testEditorPointerExposesSecondaryPress()
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();

    SDL_Event press {};
    press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    press.button.button = SDL_BUTTON_RIGHT;
    (void)router.routeEvent(press, input, {});

    sokoban::InputRouter::Frame frame =
        router.routeFrame(input, { .editorEditing = true });
    CHECK(frame.editor.secondaryPressed);

    input.beginFrame();
    frame = router.routeFrame(input, { .editorEditing = true });
    CHECK(!frame.editor.secondaryPressed);
}

sokoban::InputRouter::Frame editorFrameAfter(
    std::initializer_list<SDL_Scancode> keys,
    sokoban::InputRouter::RoutingContext context = { .editorEditing = true })
{
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();
    for (const SDL_Scancode key : keys) {
        pressKey(router, input, key);
    }
    return router.routeFrame(input, context);
}

void testEditorShortcuts()
{
    TEST("editorShortcuts");
    auto frame = editorFrameAfter({ SDL_SCANCODE_LCTRL, SDL_SCANCODE_S });
    CHECK(frame.editor.savePressed);
    CHECK(!frame.editor.scaleGizmoPressed);

    frame = editorFrameAfter({ SDL_SCANCODE_S });
    CHECK(!frame.editor.savePressed);
    CHECK(frame.editor.scaleGizmoPressed);

    frame = editorFrameAfter({ SDL_SCANCODE_Y });
    CHECK(frame.editor.redoPressed);
    CHECK(!frame.editor.undoPressed);

    frame = editorFrameAfter(
        { SDL_SCANCODE_RCTRL, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_Z });
    CHECK(frame.editor.redoPressed);
    CHECK(!frame.editor.undoPressed);

    frame = editorFrameAfter({ SDL_SCANCODE_LCTRL, SDL_SCANCODE_Z });
    CHECK(frame.editor.undoPressed);
    CHECK(!frame.editor.redoPressed);

    frame = editorFrameAfter({ SDL_SCANCODE_PAGEUP });
    CHECK(frame.editor.layerUpPressed);
    CHECK(!frame.editor.layerDownPressed);
    frame = editorFrameAfter({ SDL_SCANCODE_PAGEDOWN });
    CHECK(frame.editor.layerDownPressed);

    frame = editorFrameAfter({ SDL_SCANCODE_TAB });
    CHECK(frame.editor.cycleToolPressed);

    frame = editorFrameAfter({ SDL_SCANCODE_L });
    CHECK(frame.editor.toggleLayerLockPressed);

    frame = editorFrameAfter({ SDL_SCANCODE_3 });
    CHECK(frame.editor.recentTileSlot == std::optional<std::size_t> { 2 });
    // Extra modifiers do not block a plain key unless a chord claims them.
    frame = editorFrameAfter({ SDL_SCANCODE_LCTRL, SDL_SCANCODE_3 });
    CHECK(frame.editor.recentTileSlot == std::optional<std::size_t> { 2 });

    frame = editorFrameAfter({ SDL_SCANCODE_LALT, SDL_SCANCODE_LSHIFT });
    CHECK(frame.editor.pickModifier);
    CHECK(frame.editor.lineConstraint);
    CHECK(!frame.editor.paintLinkColorModifier);

    // Ctrl alone holds the link-color brush, and still takes part in chords.
    frame = editorFrameAfter({ SDL_SCANCODE_RCTRL });
    CHECK(frame.editor.paintLinkColorModifier);
    CHECK(!frame.editor.pickModifier);
    frame = editorFrameAfter({ SDL_SCANCODE_LCTRL, SDL_SCANCODE_S });
    CHECK(frame.editor.paintLinkColorModifier);
    CHECK(frame.editor.savePressed);

    // A focused text field owns the keyboard.
    frame = editorFrameAfter(
        { SDL_SCANCODE_Y, SDL_SCANCODE_PAGEUP, SDL_SCANCODE_TAB,
            SDL_SCANCODE_1 },
        { .editorEditing = true, .keyboardCaptured = true });
    CHECK(!frame.editor.redoPressed);
    CHECK(!frame.editor.layerUpPressed);
    CHECK(!frame.editor.cycleToolPressed);
    CHECK(!frame.editor.recentTileSlot);

    // Y stays Undo for a player who bound Undo to it.
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    sokoban::InputBindings bindings = sokoban::defaultInputBindings();
    sokoban::assignBinding(
        bindings, sokoban::InputAction::Undo, sokoban::KeyboardBinding { "Y" });
    input.setBindings(bindings);
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_Y);
    frame = router.routeFrame(input, { .editorEditing = true });
    CHECK(frame.editor.undoPressed);
    CHECK(!frame.editor.redoPressed);

    // Likewise L stays the delete modifier for a player who put it there.
    sokoban::InputState remapped(false);
    bindings = sokoban::defaultInputBindings();
    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::EditorDeleteTile,
        sokoban::KeyboardBinding { "L" });
    remapped.setBindings(bindings);
    remapped.beginFrame();
    pressKey(router, remapped, SDL_SCANCODE_L);
    frame = router.routeFrame(remapped, { .editorEditing = true });
    CHECK(frame.editor.deleting);
    CHECK(!frame.editor.toggleLayerLockPressed);
}

void testEditorShortcutsFollowRebinding()
{
    TEST("editorShortcutsFollowRebinding");
    sokoban::InputRouter router;
    sokoban::InputBindings bindings = sokoban::defaultInputBindings();
    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::EditorSave,
        sokoban::KeyboardBinding { "F2" });
    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::EditorRecentTile3,
        sokoban::KeyboardBinding { "3", sokoban::keyModifierCtrl });
    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::EditorPickTile,
        sokoban::KeyboardBinding { "Left Ctrl" });

    const auto frameAfter = [&](std::initializer_list<SDL_Scancode> keys) {
        sokoban::InputState input(false);
        input.setBindings(bindings);
        input.beginFrame();
        for (const SDL_Scancode key : keys) {
            pressKey(router, input, key);
        }
        return router.routeFrame(input, { .editorEditing = true });
    };
    CHECK(frameAfter({ SDL_SCANCODE_F2 }).editor.savePressed);
    CHECK(!frameAfter({ SDL_SCANCODE_LCTRL, SDL_SCANCODE_S })
               .editor.savePressed);
    CHECK(!frameAfter({ SDL_SCANCODE_3 }).editor.recentTileSlot);
    CHECK(frameAfter({ SDL_SCANCODE_LCTRL, SDL_SCANCODE_3 })
              .editor.recentTileSlot == std::optional<std::size_t> { 2 });
    CHECK(frameAfter({ SDL_SCANCODE_LCTRL }).editor.pickModifier);
    CHECK(!frameAfter({ SDL_SCANCODE_LALT }).editor.pickModifier);
    // Taking Left Ctrl for the eyedropper leaves the brush on Right Ctrl.
    CHECK(!frameAfter({ SDL_SCANCODE_LCTRL }).editor.paintLinkColorModifier);
    CHECK(frameAfter({ SDL_SCANCODE_RCTRL }).editor.paintLinkColorModifier);
}

void testDraftPlaybackShortcuts()
{
    TEST("draftPlaybackShortcuts");
    auto frame = editorFrameAfter({ SDL_SCANCODE_F5 });
    CHECK(frame.toggleDraftPlaybackPressed);
    CHECK(!frame.playDraftFromCursorPressed);

    frame = editorFrameAfter({ SDL_SCANCODE_LSHIFT, SDL_SCANCODE_F5 });
    CHECK(frame.playDraftFromCursorPressed);
    CHECK(!frame.toggleDraftPlaybackPressed);

    frame = editorFrameAfter({ SDL_SCANCODE_F5 }, { .draftPlaying = true });
    CHECK(frame.toggleDraftPlaybackPressed);
    // Shift+F5 while playing just stops, like F5.
    frame = editorFrameAfter(
        { SDL_SCANCODE_LSHIFT, SDL_SCANCODE_F5 }, { .draftPlaying = true });
    CHECK(frame.toggleDraftPlaybackPressed);
    CHECK(!frame.playDraftFromCursorPressed);

    frame = editorFrameAfter({ SDL_SCANCODE_F5 }, {});
    CHECK(!frame.toggleDraftPlaybackPressed);
    frame = editorFrameAfter(
        { SDL_SCANCODE_F5 },
        { .editorEditing = true, .keyboardCaptured = true });
    CHECK(!frame.toggleDraftPlaybackPressed);
    frame = editorFrameAfter(
        { SDL_SCANCODE_F5 },
        { .optionsOpen = true, .editorEditing = true });
    CHECK(!frame.toggleDraftPlaybackPressed);
}

void testPrimaryPointerEdgesKeepEventPositions()
{
    TEST("primaryPointerEdgesKeepEventPositions");
    using namespace sokoban;
    InputState input(false);
    const InputRouter router;
    input.beginFrame();
    SDL_Event press {};
    press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    press.button.button = SDL_BUTTON_LEFT;
    press.button.x = 12.0f;
    press.button.y = 23.0f;
    (void)router.routeEvent(press, input, {});
    SDL_Event release = press;
    release.type = SDL_EVENT_MOUSE_BUTTON_UP;
    release.button.x = 35.0f;
    release.button.y = 42.0f;
    release.button.clicks = 2;
    (void)router.routeEvent(release, input, { .mouseCaptured = true });
    SDL_Event move {};
    move.type = SDL_EVENT_MOUSE_MOTION;
    move.motion.x = 73.0f;
    move.motion.y = 84.0f;
    (void)router.routeEvent(move, input, {});

    const auto pointer = router.routeFrame(input, {}).pointer;
    CHECK(!pointer.primaryDown);
    CHECK(pointer.primaryPressedAt == (Vec2 { 12.0f, 23.0f }));
    CHECK(pointer.primaryReleasedAt == (Vec2 { 35.0f, 42.0f }));
    CHECK(pointer.primaryReleaseClicks == 2);
    CHECK(pointer.position == (Vec2 { 73.0f, 84.0f }));

    input.beginFrame();
    CHECK(router.routeFrame(input, {}).pointer.primaryReleaseClicks == 0);
    (void)router.routeEvent(release, input, {});
    (void)router.routeEvent(press, input, {});
    SDL_Event focusLost {};
    focusLost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    (void)router.routeEvent(focusLost, input, {});
    const auto canceled = router.routeFrame(input, {}).pointer;
    CHECK(!canceled.primaryDown);
    CHECK(!canceled.primaryPressedAt);
    CHECK(!canceled.primaryReleasedAt);
    CHECK(canceled.primaryReleaseClicks == 0);
}

void testNativeTextFocusSuppressesActions()
{
    TEST("nativeTextFocusSuppressesActions");
    using namespace sokoban;
    InputState input(false);
    InputRouter router;
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_D);
    pressKey(router, input, SDL_SCANCODE_SPACE);
    pressKey(router, input, SDL_SCANCODE_F5);

    const auto optionsWithoutFocus = router.routeFrame(input, { .optionsOpen = true }).options;
    CHECK(optionsWithoutFocus.right && optionsWithoutFocus.confirm);
    const auto options = router.routeFrame(input, {
        .optionsOpen = true, .nativeTextEditing = true,
    });
    CHECK(!options.options.right && !options.options.confirm);

    CHECK(router.routeFrame(input, {}).gameplay.right.pressed);
    CHECK(!router.routeFrame(input, { .nativeTextEditing = true }).gameplay.right.down);
    CHECK(router.routeFrame(input, { .editorEditing = true }).toggleDraftPlaybackPressed);
    CHECK(!router.routeFrame(input, {
        .editorEditing = true, .nativeTextEditing = true,
    }).toggleDraftPlaybackPressed);
}

void testMakerRoutesNavigationWithoutCampaignActions()
{
    TEST("makerRoutesNavigationWithoutCampaignActions");
    using namespace sokoban;
    InputState input(false);
    InputRouter router;
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_D);
    pressKey(router, input, SDL_SCANCODE_W);
    pressKey(router, input, SDL_SCANCODE_SPACE);
    pressKey(router, input, SDL_SCANCODE_ESCAPE);
    pressKey(router, input, SDL_SCANCODE_F5);
    const InputRouter::RoutingContext context {
        .titleOpen = true, .makerOpen = true, .editorEditing = true,
    };
    const auto frame = router.routeFrame(input, context);
    CHECK(frame.maker.previous && frame.maker.activate);
    CHECK(!frame.maker.next && frame.makerEditor.deleting);
    CHECK(frame.toggleMakerPlaytestPressed);
    CHECK(!frame.title.confirm);
    CHECK(!frame.gameplay.right.down && !frame.toggleDraftPlaybackPressed);
    CHECK(router.backAction(input, context) == InputRouter::BackAction::ShellBack);
    const auto search = router.routeFrame(input, {
        .titleOpen = true, .makerOpen = true, .nativeTextEditing = true,
    });
    CHECK(!search.maker.next && !search.maker.activate);
    const auto modal = router.routeFrame(input, {
        .optionsOpen = true, .titleOpen = true, .makerOpen = true,
    });
    CHECK(modal.options.confirm && !modal.maker.activate);
}

void testMakerEditorShortcutsRespectContext()
{
    TEST("makerEditorShortcutsRespectContext");
    using namespace sokoban;
    InputState input(false);
    InputRouter router;
    InputRouter::RoutingContext context { .titleOpen = true, .makerOpen = true };
    input.beginFrame();
    for (const SDL_Scancode key : {
            SDL_SCANCODE_R, SDL_SCANCODE_M, SDL_SCANCODE_D, SDL_SCANCODE_Q,
            SDL_SCANCODE_Z, SDL_SCANCODE_Y, SDL_SCANCODE_PAGEUP, SDL_SCANCODE_PAGEDOWN,
            SDL_SCANCODE_TAB, SDL_SCANCODE_L, SDL_SCANCODE_3, SDL_SCANCODE_F5,
            SDL_SCANCODE_LALT, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_LCTRL, SDL_SCANCODE_S }) {
        pressKey(router, input, key);
    }
    const auto active = router.routeFrame(input, context);
    CHECK(active.makerEditor.rotateTilePressed);
    CHECK(active.makerEditor.moving && active.makerEditor.deleting && active.makerEditor.replaceLayer);
    CHECK(active.makerEditor.pickModifier && active.makerEditor.lineConstraint);
    CHECK(active.makerEditor.undoPressed && active.makerEditor.redoPressed && active.makerEditor.savePressed);
    CHECK(active.makerEditor.layerUpPressed && active.makerEditor.layerDownPressed);
    CHECK(active.makerEditor.cycleToolPressed && active.makerEditor.toggleLayerLockPressed);
    CHECK(active.makerEditor.recentTileSlot == std::optional<std::size_t> { 2 });
    CHECK(active.toggleMakerPlaytestPressed);
    CHECK(!active.editor.rotateTilePressed && !active.gameplay.restartPressed);
    CHECK(!active.maker.next);

    const auto checkBlocked = [&] {
        const auto blocked = router.routeFrame(input, context);
        CHECK(!blocked.makerEditor.rotateTilePressed && !blocked.makerEditor.moving);
        CHECK(!blocked.makerEditor.deleting && !blocked.makerEditor.undoPressed);
        CHECK(!blocked.makerEditor.savePressed && !blocked.toggleMakerPlaytestPressed);
    };
    context.nativeTextEditing = true;
    checkBlocked();
    context.nativeTextEditing = false;
    context.makerDialogOpen = true;
    checkBlocked();
    context.makerVariationMenuOpen = true;
    const auto variation = router.routeFrame(input, context);
    CHECK(variation.makerEditor.rotateTilePressed);
    CHECK(!variation.makerEditor.moving && !variation.makerEditor.deleting);
    CHECK(!variation.makerEditor.savePressed && !variation.toggleMakerPlaytestPressed);
    context.makerVariationMenuOpen = false;
    context.makerDialogOpen = false;
    context.optionsOpen = true;
    checkBlocked();
    context.optionsOpen = false;
    context.keyboardCaptured = true;
    checkBlocked();
    context.keyboardCaptured = false;

    input.beginFrame();
    auto held = router.routeFrame(input, context);
    CHECK(held.makerEditor.moving && held.makerEditor.deleting);
    CHECK(!held.makerEditor.rotateTilePressed && !held.toggleMakerPlaytestPressed);
    (void)router.routeEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_M), input, {});
    (void)router.routeEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_D), input, {});
    held = router.routeFrame(input, context);
    CHECK(!held.makerEditor.moving && !held.makerEditor.deleting);
}

void testBrushShortcuts()
{
    TEST("brushShortcuts");
    using namespace sokoban;
    InputState input(false);
    InputRouter router;
    const InputRouter::RoutingContext context { .makerOpen = true };
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_LEFTBRACKET);
    pressKey(router, input, SDL_SCANCODE_X);
    auto keys = router.routeFrame(input, context).makerEditor;
    CHECK(keys.brushSizeStep == -1 && keys.brushHardnessStep == 0 && keys.swapBrushTexturePressed);
    // Held, they do not go on.
    input.beginFrame();
    keys = router.routeFrame(input, context).makerEditor;
    CHECK(keys.brushSizeStep == 0 && !keys.swapBrushTexturePressed);
    // With Shift the same key is the hardness.
    pressKey(router, input, SDL_SCANCODE_LSHIFT);
    pressKey(router, input, SDL_SCANCODE_RIGHTBRACKET);
    keys = router.routeFrame(input, context).makerEditor;
    CHECK(keys.brushSizeStep == 0 && keys.brushHardnessStep == 1);
}

void testMakerEditorShortcutsUseConfiguredBindings()
{
    TEST("makerEditorShortcutsUseConfiguredBindings");
    using namespace sokoban;
    InputState input(false);
    InputRouter router;
    InputBindings bindings = defaultInputBindings();
    assignBinding(bindings, InputAction::EditorRotateTile, KeyboardBinding { "P" });
    assignBinding(bindings, InputAction::EditorMoveTile, KeyboardBinding { "A" });
    input.setBindings(bindings);
    input.beginFrame();
    const InputRouter::RoutingContext context { .makerOpen = true };
    pressKey(router, input, SDL_SCANCODE_R);
    pressKey(router, input, SDL_SCANCODE_M);
    auto frame = router.routeFrame(input, context);
    CHECK(!frame.makerEditor.rotateTilePressed && !frame.makerEditor.moving);
    pressKey(router, input, SDL_SCANCODE_P);
    pressKey(router, input, SDL_SCANCODE_A);
    frame = router.routeFrame(input, context);
    CHECK(frame.makerEditor.rotateTilePressed && frame.makerEditor.moving);
    CHECK(!frame.maker.previous);
    pressKey(router, input, SDL_SCANCODE_W);
    CHECK(router.routeFrame(input, context).maker.previous);
}

void testMakerPlaytestRoutesIsolatedGameplay()
{
    TEST("makerPlaytestRoutesIsolatedGameplay");
    using namespace sokoban;
    InputState input(false);
    InputRouter router;
    input.beginFrame();
    for (const SDL_Scancode key : { SDL_SCANCODE_W, SDL_SCANCODE_D,
             SDL_SCANCODE_Z, SDL_SCANCODE_R, SDL_SCANCODE_Q, SDL_SCANCODE_SPACE,
             SDL_SCANCODE_T, SDL_SCANCODE_TAB, SDL_SCANCODE_V, SDL_SCANCODE_B, SDL_SCANCODE_F5,
             SDL_SCANCODE_ESCAPE }) {
        pressKey(router, input, key);
    }
    SDL_Event press {};
    press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    press.button.button = SDL_BUTTON_LEFT;
    press.button.x = 20.0f;
    press.button.y = 40.0f;
    (void)router.routeEvent(press, input, {});

    const auto campaign = router.routeFrame(input, {});
    CHECK(campaign.showOverworldMap && campaign.previewPuzzle);

    InputRouter::RoutingContext context {
        .titleOpen = true,
        .makerOpen = true,
        .makerPlaying = true,
        .editorEditing = true,
        .draftPlaying = true,
    };
    const auto playtest = router.routeFrame(input, context);
    CHECK(playtest.gameplay.up.pressed && playtest.gameplay.right.down);
    CHECK(playtest.gameplay.undoPressed && playtest.gameplay.restartPressed);
    CHECK(playtest.gameplay.cycleHeroPressed && playtest.gameplay.interactPressed);
    CHECK(playtest.gameplay.handleGemPressed);
    CHECK(playtest.showTopDownView);
    CHECK(!playtest.showOverworldMap && !playtest.previewPuzzle);
    CHECK(!playtest.title.confirm && !playtest.maker.activate);
    CHECK(!playtest.editor.primaryPressed && !playtest.editor.undoPressed);
    CHECK(!playtest.makerEditor.undoPressed && !playtest.makerEditor.rotateTilePressed);
    CHECK(playtest.toggleMakerPlaytestPressed);
    CHECK(!playtest.toggleDraftPlaybackPressed && !playtest.playDraftFromCursorPressed);
    CHECK(playtest.pointer.primaryPressedAt == (Vec2 { 20.0f, 40.0f }));
    CHECK(router.backAction(input, context) == InputRouter::BackAction::ShellBack);

    context.lecternOpen = true;
    CHECK(router.backAction(input, context) == InputRouter::BackAction::None);
    CHECK(router.routeFrame(input, context).gameplay.dismissPressed);

    context.optionsOpen = true;
    const auto modal = router.routeFrame(input, context);
    CHECK(modal.options.confirm);
    CHECK(!modal.toggleMakerPlaytestPressed);
    CHECK(modal.gameplay == GameplayLoop::InputFrame {});
    CHECK(router.backAction(input, context) == InputRouter::BackAction::ShellBack);
}

void testMakerDraftDialogAcceptsGamepadWithNameFocused()
{
    TEST("makerDraftDialogAcceptsGamepadWithNameFocused");
    using namespace sokoban;
    InputState input(false);
    InputRouter router;
    const InputRouter::RoutingContext dialog {
        .titleOpen = true, .makerOpen = true, .nativeTextEditing = true, .makerDialogOpen = true,
    };
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_SPACE);
    CHECK(!router.routeFrame(input, dialog).maker.activate);

    input.beginFrame();
    (void)router.routeEvent(gamepadButtonEvent(SDL_EVENT_GAMEPAD_BUTTON_DOWN,
        SDL_GAMEPAD_BUTTON_SOUTH), input, {});
    const auto frame = router.routeFrame(input, dialog);
    CHECK(frame.maker.activate);
    CHECK(!frame.title.confirm);
    CHECK(!frame.gameplay.interactPressed);
    CHECK(!router.routeFrame(input, {
        .titleOpen = true, .makerOpen = true, .nativeTextEditing = true,
    }).maker.activate);
}

void testTitleRenameRoutesGamepadWhileTyping()
{
    TEST("titleRenameRoutesGamepadWhileTyping");
    using namespace sokoban;
    InputState input(false);
    InputRouter router;
    const InputRouter::RoutingContext dialog { .titleOpen = true, .nativeTextEditing = true };
    input.beginFrame();
    pressKey(router, input, SDL_SCANCODE_SPACE);
    CHECK(!router.routeFrame(input, dialog).title.confirm);

    input.beginFrame();
    (void)router.routeEvent(gamepadButtonEvent(SDL_EVENT_GAMEPAD_BUTTON_DOWN,
        SDL_GAMEPAD_BUTTON_SOUTH), input, {});
    CHECK(router.routeFrame(input, dialog).title.confirm);
}

void testEditorModifiersPassUiKeyboardCapture()
{
    TEST("editorModifiersPassUiKeyboardCapture");
    sokoban::InputRouter router;
    sokoban::InputState input(false);
    input.beginFrame();
    const sokoban::InputRouter::EventContext captured {
        .keyboardCaptured = true,
        .editorEditing = true,
    };
    CHECK(router.routeEvent(
        keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_LALT), input, captured)
            .forwardedToInput);
    CHECK(router.routeEvent(
        keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_RSHIFT), input, captured)
            .forwardedToInput);
    CHECK(!router.routeEvent(
        keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Y), input, captured)
            .forwardedToInput);
    CHECK(!router.routeEvent(
        keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_F5), input, captured)
            .forwardedToInput);
}

} // namespace

int main()
{
    testBindingCaptureAndUiCaptureAdmission();
    testBindingCaptureSynchronizesKeyboardRelease();
    testPointerWheelRouting();
    testPrimaryPointerEdgesKeepEventPositions();
    testNativeTextFocusSuppressesActions();
    testMakerRoutesNavigationWithoutCampaignActions();
    testMakerEditorShortcutsRespectContext();
    testMakerEditorShortcutsUseConfiguredBindings();
    testBrushShortcuts();
    testMakerAreaShortcutsRespectContext();
    testMakerViewportShortcutsAndPanEdges();
    testMakerBoardCursorOwnsEditingInput();
    testMakerPlaytestRoutesIsolatedGameplay();
    testMakerDraftDialogAcceptsGamepadWithNameFocused();
    testTitleRenameRoutesGamepadWhileTyping();
    testBindingCaptureSynchronizesGamepadButtonStateWithoutAnEdge();
    testBindingCaptureSynchronizesAxisStateWithoutAnEdge();
    testModalFrameRouting();
    testMenuControlsRemainReachableAfterRebinding();
    testLegacyBindingsRecoverKeyboardConfirmWithoutMovingNavigation();
    testLegacyMenuBindingsRecoverFromUnknownKeysAndSharedAliases();
    testBackPriority();
    testEditorFrameUsesConfiguredControls();
    testEditorFrameRespectsRemappedTileControls();
    testEditorPointerExposesPressAndHold();
    testEditorPointerExposesSecondaryPress();
    testEditorGizmoShortcutsRespectKeyboardCapture();
    testTileDecorationRotationUsesOneExclusivePress();
    testTileDecorationRotationRespectsRebindingAndCapture();
    testTileDecorationRotationAfterPaletteFocus();
    testTileRotationUsesOnePressAndKeepsReplaceIndependent();
    testEditorShortcuts();
    testDraftPlaybackShortcuts();
    testEditorShortcutsFollowRebinding();
    testEditorModifiersPassUiKeyboardCapture();

    if (failures == 0) {
        std::cout << "InputRouterTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "InputRouterTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
