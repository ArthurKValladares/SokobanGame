#include "TestHarness.hpp"

#include "engine/Input.hpp"

#include <SDL3/SDL.h>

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

void testDefaultKeyboardBindings()
{
    sokoban::InputState input(false);
    const sokoban::GamepadPresentation gamepad =
        input.activeGamepadPresentation();
    CHECK(gamepad.type == SDL_GAMEPAD_TYPE_UNKNOWN);
    CHECK(gamepad.name.empty());
    CHECK(input.invalidBindingCount() == 0);
    CHECK(input.keyBoundToAction(SDL_SCANCODE_W, sokoban::InputAction::MoveUp));
    CHECK(input.keyBoundToAction(
        SDL_SCANCODE_SPACE, sokoban::InputAction::MenuConfirm));
    CHECK(!input.keyBoundToAction(
        SDL_SCANCODE_RETURN, sokoban::InputAction::MenuConfirm));
    CHECK(input.keyBoundToAction(SDL_SCANCODE_Z, sokoban::InputAction::Undo));
    CHECK(input.keyBoundToAction(
        SDL_SCANCODE_T, sokoban::InputAction::ShowTopDownView));
    CHECK(!input.keyBoundToAction(
        SDL_SCANCODE_TAB, sokoban::InputAction::ShowTopDownView));
    CHECK(input.keyBoundToAction(
        SDL_SCANCODE_TAB, sokoban::InputAction::ShowOverworldMap));
    CHECK(input.keyBoundToAction(
        SDL_SCANCODE_B, sokoban::InputAction::PreviewPuzzle));
    CHECK(input.keyBoundToAction(
        SDL_SCANCODE_V, sokoban::InputAction::HandleGem));
    CHECK(!input.keyBoundToAction(
        SDL_SCANCODE_V, sokoban::InputAction::MenuConfirm));
    CHECK(input.keyBoundToAction(
        SDL_SCANCODE_Q, sokoban::InputAction::CycleHero));
    CHECK(input.keyBoundToAction(
        SDL_SCANCODE_Q, sokoban::InputAction::EditorReplaceTile));
    CHECK(!input.keyBoundToAction(
        SDL_SCANCODE_R, sokoban::InputAction::EditorReplaceTile));
    CHECK(input.keyBoundToAction(
        SDL_SCANCODE_R, sokoban::InputAction::EditorRotateTile));
    CHECK(input.keyBoundToAction(
        SDL_SCANCODE_D, sokoban::InputAction::EditorDeleteTile));
    CHECK(input.keyBoundToAction(
        SDL_SCANCODE_M, sokoban::InputAction::EditorMoveTile));
    CHECK(!input.keyBoundToAction(SDL_SCANCODE_F, sokoban::InputAction::Undo));

    input.beginFrame();
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_W));
    CHECK(input.actionPressed(sokoban::InputAction::MoveUp));
    CHECK(input.actionDown(sokoban::InputAction::MoveUp));
    CHECK(input.activeDevice() == sokoban::ActiveInputDevice::KeyboardMouse);

    input.beginFrame();
    CHECK(!input.actionPressed(sokoban::InputAction::MoveUp));
    CHECK(input.actionDown(sokoban::InputAction::MoveUp));
    input.handleEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_W));
    CHECK(!input.actionDown(sokoban::InputAction::MoveUp));

    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_T));
    CHECK(input.actionPressed(sokoban::InputAction::ShowTopDownView));
    CHECK(input.actionDown(sokoban::InputAction::ShowTopDownView));

    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_TAB));
    CHECK(input.actionPressed(sokoban::InputAction::ShowOverworldMap));
    CHECK(input.actionDown(sokoban::InputAction::ShowOverworldMap));

    input.beginFrame();
    input.handleEvent(gamepadAxisEvent(
        SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 24000));
    CHECK(input.actionPressed(sokoban::InputAction::ShowOverworldMap));
    CHECK(input.actionDown(sokoban::InputAction::ShowOverworldMap));

    input.beginFrame();
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_V));
    CHECK(input.actionPressed(sokoban::InputAction::HandleGem));
    CHECK(!input.actionPressed(sokoban::InputAction::MenuConfirm));
    CHECK(!input.actionPressed(sokoban::InputAction::PreviewPuzzle));
    input.beginFrame();
    input.handleEvent(gamepadAxisEvent(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 24000));
    CHECK(input.actionPressed(sokoban::InputAction::HandleGem));
}

void testActionRegistry()
{
    TEST("actionRegistryHasUnambiguousNamesLabelsAliasesAndMenuOrder");
    const auto defaults = sokoban::defaultInputBindings();
    for (std::size_t index = 0; index < sokoban::inputActionCount; ++index) {
        const auto& definition = sokoban::inputActionDefinitions[index];
        CHECK(static_cast<std::size_t>(definition.action) == index);
        CHECK(!definition.name.empty());
        CHECK(!definition.label.empty());
        CHECK(!defaults.forAction(definition.action).empty());
        CHECK(sokoban::inputActionFromName(definition.name) == definition.action);
        CHECK(sokoban::findInputAction(definition.name) == definition.action);
        CHECK(sokoban::findInputAction(definition.label) == definition.action);
        std::string_view aliases = definition.aliases;
        while (!aliases.empty()) {
            const auto end = aliases.find('|');
            CHECK(sokoban::findInputAction(aliases.substr(0, end)) == definition.action);
            if (end == std::string_view::npos) break;
            aliases.remove_prefix(end + 1);
        }
        for (std::size_t other = index + 1; other < sokoban::inputActionCount; ++other) {
            const auto& next = sokoban::inputActionDefinitions[other];
            CHECK(definition.name != next.name);
            CHECK(definition.group != next.group || definition.menuOrder != next.menuOrder);
        }
    }
    CHECK(sokoban::findInputAction(" mOvE-uP ") == sokoban::InputAction::MoveUp);
    CHECK(sokoban::findInputAction("Confirm / Activate") == sokoban::InputAction::MenuConfirm);
    CHECK(sokoban::findInputAction("editor_save") == sokoban::InputAction::EditorSave);
    CHECK(!sokoban::findInputAction("Fly"));
    CHECK(!sokoban::findInputAction(""));
    CHECK(!sokoban::findInputAction(" _- / "));
}

void testMenuConfirmBindings()
{
    sokoban::InputState input(false);
    input.beginFrame();
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_RETURN));
    CHECK(!input.actionPressed(sokoban::InputAction::MenuConfirm));

    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_SPACE));
    CHECK(input.actionPressed(sokoban::InputAction::MenuConfirm));

    input.beginFrame();
    input.handleEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_RETURN));
    input.handleEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_SPACE));
    input.handleEvent(gamepadButtonEvent(
        SDL_EVENT_GAMEPAD_BUTTON_DOWN,
        SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK(input.actionPressed(sokoban::InputAction::MenuConfirm));
}

void testGemActionRebindsIndependentlyOfActivate()
{
    TEST("gemActionRebindsIndependentlyOfActivate");
    using namespace sokoban;
    auto bindings = defaultInputBindings();
    assignBinding(bindings, InputAction::HandleGem, KeyboardBinding { "G" });
    InputState input(false);
    input.setBindings(bindings);
    input.beginFrame();
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_V));
    CHECK(!input.actionPressed(InputAction::HandleGem));
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_G));
    CHECK(input.actionPressed(InputAction::HandleGem));
    CHECK(!input.actionPressed(InputAction::MenuConfirm));
    input.beginFrame();
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_SPACE));
    CHECK(input.actionPressed(InputAction::MenuConfirm));
    CHECK(!input.actionPressed(InputAction::HandleGem));
}

void testKeyboardRemapping()
{
    sokoban::InputBindings bindings = sokoban::defaultInputBindings();
    bindings.forAction(sokoban::InputAction::Undo) = {
        sokoban::KeyboardBinding { "Backspace" },
    };
    sokoban::InputState input(false);
    input.setBindings(bindings);

    input.beginFrame();
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Z));
    CHECK(!input.actionPressed(sokoban::InputAction::Undo));
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_BACKSPACE));
    CHECK(input.actionPressed(sokoban::InputAction::Undo));
}

void testEditorBindingsMayReuseGameplayKeys()
{
    sokoban::InputBindings bindings = sokoban::defaultInputBindings();
    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::EditorReplaceTile,
        sokoban::KeyboardBinding { "P" });
    CHECK(std::ranges::find(
        bindings.forAction(sokoban::InputAction::EditorReplaceTile),
        sokoban::InputBinding { sokoban::KeyboardBinding { "P" } }) !=
        bindings.forAction(sokoban::InputAction::EditorReplaceTile).end());

    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::Restart,
        sokoban::KeyboardBinding { "P" });
    CHECK(std::ranges::find(
        bindings.forAction(sokoban::InputAction::EditorReplaceTile),
        sokoban::InputBinding { sokoban::KeyboardBinding { "P" } }) !=
        bindings.forAction(sokoban::InputAction::EditorReplaceTile).end());
    CHECK(std::ranges::find(
        bindings.forAction(sokoban::InputAction::Restart),
        sokoban::InputBinding { sokoban::KeyboardBinding { "P" } }) !=
        bindings.forAction(sokoban::InputAction::Restart).end());

    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::EditorMoveTile,
        sokoban::KeyboardBinding { "P" });
    CHECK(sokoban::actionBindingsDisplay(
        bindings, sokoban::InputAction::EditorMoveTile) == "P");
    CHECK(sokoban::actionBindingsDisplay(
        bindings, sokoban::InputAction::EditorReplaceTile) == "M");
}

void testTileAndGizmoRotationMayShareBindings()
{
    TEST("tileAndGizmoRotationMayShareBindings");
    auto bindings = sokoban::defaultInputBindings();
    const auto assertSharedRotationKey = [&](std::string_view key) {
        CHECK(sokoban::actionBindingsDisplay(bindings,
            sokoban::InputAction::EditorRotateTile) == key);
        CHECK(sokoban::actionBindingsDisplay(bindings,
            sokoban::InputAction::EditorGizmoRotate) == key);
    };
    sokoban::assignBinding(bindings, sokoban::InputAction::EditorGizmoRotate,
        sokoban::KeyboardBinding { "R" });
    assertSharedRotationKey("R");
    sokoban::assignBinding(bindings, sokoban::InputAction::EditorRotateTile,
        sokoban::KeyboardBinding { "R" });
    assertSharedRotationKey("R");
    sokoban::assignBinding(bindings, sokoban::InputAction::EditorRotateTile,
        sokoban::KeyboardBinding { "P" });
    sokoban::assignBinding(bindings, sokoban::InputAction::EditorGizmoRotate,
        sokoban::KeyboardBinding { "P" });
    assertSharedRotationKey("P");
}

void testGamepadButtonsAndRemapping()
{
    sokoban::InputState input(false);
    input.beginFrame();
    input.handleEvent(gamepadButtonEvent(
        SDL_EVENT_GAMEPAD_BUTTON_DOWN,
        SDL_GAMEPAD_BUTTON_WEST));
    CHECK(input.actionPressed(sokoban::InputAction::Undo));
    CHECK(input.actionDown(sokoban::InputAction::Undo));
    CHECK(input.activeDevice() == sokoban::ActiveInputDevice::Gamepad);

    input.beginFrame();
    CHECK(!input.actionPressed(sokoban::InputAction::Undo));
    input.handleEvent(gamepadButtonEvent(
        SDL_EVENT_GAMEPAD_BUTTON_UP,
        SDL_GAMEPAD_BUTTON_WEST));
    CHECK(!input.actionDown(sokoban::InputAction::Undo));

    sokoban::InputBindings remapped = sokoban::defaultInputBindings();
    remapped.forAction(sokoban::InputAction::Undo) = {
        sokoban::GamepadButtonBinding { "south" },
    };
    input.setBindings(remapped);
    input.beginFrame();
    input.handleEvent(gamepadButtonEvent(
        SDL_EVENT_GAMEPAD_BUTTON_DOWN,
        SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK(input.actionPressed(sokoban::InputAction::Undo));
}

void testStickThresholdAndPressEdges()
{
    sokoban::InputState input(false);
    input.beginFrame();
    input.handleEvent(gamepadAxisEvent(SDL_GAMEPAD_AXIS_LEFTX, -12000));
    CHECK(!input.actionDown(sokoban::InputAction::MoveLeft));
    input.handleEvent(gamepadAxisEvent(SDL_GAMEPAD_AXIS_LEFTX, -22000));
    CHECK(input.actionPressed(sokoban::InputAction::MoveLeft));
    CHECK(input.actionDown(sokoban::InputAction::MoveLeft));

    input.beginFrame();
    CHECK(!input.actionPressed(sokoban::InputAction::MoveLeft));
    CHECK(input.actionDown(sokoban::InputAction::MoveLeft));
    input.handleEvent(gamepadAxisEvent(SDL_GAMEPAD_AXIS_LEFTX, 0));
    CHECK(!input.actionDown(sokoban::InputAction::MoveLeft));

    input.beginFrame();
    input.handleEvent(gamepadAxisEvent(SDL_GAMEPAD_AXIS_LEFTX, 24000));
    CHECK(input.actionPressed(sokoban::InputAction::MoveRight));
    CHECK(input.actionDown(sokoban::InputAction::MoveRight));
}

void testInvalidBindingIsDiagnosed()
{
    sokoban::InputBindings bindings = sokoban::defaultInputBindings();
    bindings.forAction(sokoban::InputAction::Restart) = {
        sokoban::GamepadButtonBinding { "not-a-button" },
    };
    sokoban::InputState input(false);
    input.setBindings(bindings);
    CHECK(input.invalidBindingCount() == 1);
    CHECK(!input.actionDown(sokoban::InputAction::Restart));
}

void testBindingCaptureCandidates()
{
    const std::optional<sokoban::InputBinding> keyboard =
        sokoban::InputState::bindingCandidate(
            keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_BACKSPACE));
    CHECK(keyboard.has_value());
    CHECK(std::get<sokoban::KeyboardBinding>(*keyboard).scancode == "Backspace");

    const std::optional<sokoban::InputBinding> button =
        sokoban::InputState::bindingCandidate(gamepadButtonEvent(
            SDL_EVENT_GAMEPAD_BUTTON_DOWN,
            SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK(button.has_value());
    CHECK(std::get<sokoban::GamepadButtonBinding>(*button).button == "south");

    CHECK(!sokoban::InputState::bindingCandidate(
        gamepadAxisEvent(SDL_GAMEPAD_AXIS_LEFTY, -12000)).has_value());
    const std::optional<sokoban::InputBinding> axis =
        sokoban::InputState::bindingCandidate(
            gamepadAxisEvent(SDL_GAMEPAD_AXIS_LEFTY, -30000));
    CHECK(axis.has_value());
    const auto& axisBinding = std::get<sokoban::GamepadAxisBinding>(*axis);
    CHECK(axisBinding.axis == "lefty");
    CHECK(axisBinding.direction == sokoban::AxisDirection::Negative);
}

void testFocusLossClearsHeldActions()
{
    sokoban::InputState input(false);
    input.beginFrame();
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_W));
    CHECK(input.actionDown(sokoban::InputAction::MoveUp));

    SDL_Event focusLost {};
    focusLost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    input.handleEvent(focusLost);
    CHECK(!input.actionDown(sokoban::InputAction::MoveUp));
    CHECK(!input.actionPressed(sokoban::InputAction::MoveUp));
}

void testKeyboardChordsPreferTheMostSpecificBinding()
{
    TEST("keyboardChordsPreferTheMostSpecificBinding");
    sokoban::InputState input(false);
    CHECK(input.invalidBindingCount() == 0);
    const auto press = [&](std::initializer_list<SDL_Scancode> keys) {
        input.handleEvent(keyEvent(SDL_EVENT_WINDOW_FOCUS_LOST, SDL_SCANCODE_UNKNOWN));
        input.beginFrame();
        for (const SDL_Scancode key : keys) {
            input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, key));
        }
    };

    press({ SDL_SCANCODE_S });
    CHECK(input.actionPressed(sokoban::InputAction::MoveDown));
    CHECK(input.actionPressed(sokoban::InputAction::EditorGizmoScale));
    CHECK(!input.actionPressed(sokoban::InputAction::EditorSave));

    press({ SDL_SCANCODE_RCTRL, SDL_SCANCODE_S });
    CHECK(input.actionPressed(sokoban::InputAction::EditorSave));
    CHECK(!input.actionPressed(sokoban::InputAction::MoveDown));
    CHECK(!input.actionDown(sokoban::InputAction::MoveDown));
    CHECK(!input.actionPressed(sokoban::InputAction::EditorGizmoScale));

    press({ SDL_SCANCODE_F5 });
    CHECK(input.actionPressed(sokoban::InputAction::EditorPlayDraft));
    CHECK(!input.actionPressed(sokoban::InputAction::EditorPlayFromCursor));
    press({ SDL_SCANCODE_LSHIFT, SDL_SCANCODE_F5 });
    CHECK(input.actionPressed(sokoban::InputAction::EditorPlayFromCursor));
    CHECK(!input.actionPressed(sokoban::InputAction::EditorPlayDraft));

    // Ctrl+Z has no chord of its own, so Undo still answers it; Ctrl+Shift+Z
    // is Redo's.
    press({ SDL_SCANCODE_LCTRL, SDL_SCANCODE_Z });
    CHECK(input.actionPressed(sokoban::InputAction::Undo));
    CHECK(!input.actionPressed(sokoban::InputAction::EditorRedo));
    press({ SDL_SCANCODE_LCTRL, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_Z });
    CHECK(input.actionPressed(sokoban::InputAction::EditorRedo));
    CHECK(!input.actionPressed(sokoban::InputAction::Undo));

    // Held modifier actions are plain keys and combine with each other.
    press({ SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RALT, SDL_SCANCODE_D });
    CHECK(input.actionDown(sokoban::InputAction::EditorStraightLine));
    CHECK(input.actionDown(sokoban::InputAction::EditorPickTile));
    CHECK(input.actionDown(sokoban::InputAction::EditorDeleteTile));

    CHECK(sokoban::actionBindingsDisplay(
              input.bindings(), sokoban::InputAction::EditorRedo) ==
        "Y / Ctrl+Shift+Z");
}

void testKeyboardChordStaysSelectedUntilTheKeyIsReleased()
{
    TEST("keyboardChordStaysSelectedUntilTheKeyIsReleased");
    using sokoban::InputAction;
    sokoban::InputState input(false);
    input.beginFrame();
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_LCTRL));
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_S));
    input.handleEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_LCTRL));
    CHECK(input.actionPressed(InputAction::EditorSave));
    CHECK(input.actionDown(InputAction::EditorSave));
    CHECK(!input.actionPressed(InputAction::MoveDown));
    CHECK(!input.actionDown(InputAction::MoveDown));

    input.handleEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_S));
    CHECK(input.actionPressed(InputAction::EditorSave));
    CHECK(!input.actionDown(InputAction::EditorSave));
    CHECK(!input.actionPressed(InputAction::MoveDown));

    input.beginFrame();
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_S));
    input.handleEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_LCTRL));
    CHECK(input.actionPressed(InputAction::MoveDown));
    CHECK(input.actionDown(InputAction::MoveDown));
    CHECK(!input.actionPressed(InputAction::EditorSave));
    CHECK(!input.actionDown(InputAction::EditorSave));
    input.handleEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_S));
    input.handleEvent(keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_LCTRL));

    // SDL supplies the modifiers at the time of a press, even if the
    // application did not receive a modifier key-down while it had focus.
    SDL_Event chord = keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_S);
    chord.key.mod = SDL_KMOD_LCTRL;
    input.handleEvent(chord);
    CHECK(input.actionPressed(InputAction::EditorSave));
    CHECK(input.actionPressed(InputAction::MoveDown));
    CHECK(input.actionDown(InputAction::EditorSave));
    CHECK(!input.actionDown(InputAction::MoveDown));
}

void testChordCaptureAndContexts()
{
    TEST("chordCaptureAndContexts");
    SDL_Event chord = keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_S);
    chord.key.mod = SDL_KMOD_LCTRL | SDL_KMOD_RSHIFT;
    const std::optional<sokoban::InputBinding> captured =
        sokoban::InputState::bindingCandidate(chord);
    CHECK(captured.has_value());
    if (captured) {
        CHECK((std::get<sokoban::KeyboardBinding>(*captured) ==
            sokoban::KeyboardBinding {
                "S", sokoban::keyModifierCtrl | sokoban::keyModifierShift }));
    }

    // A modifier alone is captured on release, so it can start a chord.
    SDL_Event shiftDown = keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_LSHIFT);
    shiftDown.key.mod = SDL_KMOD_LSHIFT;
    CHECK(!sokoban::InputState::bindingCandidate(shiftDown).has_value());
    const std::optional<sokoban::InputBinding> shift =
        sokoban::InputState::bindingCandidate(
            keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_LSHIFT));
    CHECK(shift.has_value());
    if (shift) {
        CHECK((std::get<sokoban::KeyboardBinding>(*shift) ==
            sokoban::KeyboardBinding { "Left Shift" }));
    }
    CHECK(!sokoban::InputState::bindingCandidate(
        keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_S)).has_value());

    // Play/Stop Draft is live during play, so it takes keys from gameplay.
    CHECK(sokoban::inputActionContext(sokoban::InputAction::EditorPlayDraft) ==
        sokoban::InputActionContext::Global);
    sokoban::InputBindings bindings = sokoban::defaultInputBindings();
    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::EditorPlayDraft,
        sokoban::KeyboardBinding { "Q" });
    CHECK(sokoban::actionBindingsDisplay(
              bindings, sokoban::InputAction::CycleHero,
              sokoban::BindingDeviceClass::Keyboard) == "Unbound");
    // Editor-only shortcuts may share gameplay keys.
    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::EditorLayerUp,
        sokoban::KeyboardBinding { "W" });
    CHECK(sokoban::actionBindingsDisplay(
              bindings, sokoban::InputAction::MoveUp,
              sokoban::BindingDeviceClass::Keyboard) == "W");
    // A chord and its plain key are different bindings.
    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::EditorLayerDown,
        sokoban::KeyboardBinding { "W", sokoban::keyModifierAlt });
    CHECK(sokoban::actionBindingsDisplay(
              bindings, sokoban::InputAction::EditorLayerUp) == "W");
    CHECK(sokoban::actionBindingsDisplay(
              bindings, sokoban::InputAction::EditorLayerDown) == "Alt+W");
}

} // namespace

int main()
{
    testActionRegistry();
    testDefaultKeyboardBindings();
    testMenuConfirmBindings();
    testGemActionRebindsIndependentlyOfActivate();
    testKeyboardRemapping();
    testEditorBindingsMayReuseGameplayKeys();
    testTileAndGizmoRotationMayShareBindings();
    testGamepadButtonsAndRemapping();
    testStickThresholdAndPressEdges();
    testInvalidBindingIsDiagnosed();
    testBindingCaptureCandidates();
    testFocusLossClearsHeldActions();
    testKeyboardChordsPreferTheMostSpecificBinding();
    testKeyboardChordStaysSelectedUntilTheKeyIsReleased();
    testChordCaptureAndContexts();

    if (failures == 0) {
        std::cout << "InputTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "InputTests: " << failures << " of " << checks << " checks failed\n";
    return 1;
}
