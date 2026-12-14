#pragma once

#include "engine/Input.hpp"
#include "engine/InputBindings.hpp"
#include "engine/ui/SvgIcons.hpp"

#include <cstdint>

namespace sokoban {

enum class InputPromptTheme : uint8_t {
    Keyboard,
    Generic,
    Xbox,
    PlayStation,
    NintendoSwitch,
    NintendoGameCube,
    SteamDeck,
};

// Resolves stable SDL bindings to compiled Kenney vector icons.
// Saved bindings remain controller-agnostic; the active SDL gamepad type and
// its reported face-button labels choose what the player sees.
class InputPromptCatalog {
public:
    [[nodiscard]] InputPromptTheme themeForGamepad(
        const GamepadPresentation& gamepad) const;
    [[nodiscard]] const SvgIcon* glyphForBinding(
        const InputBinding& binding,
        const GamepadPresentation& gamepad = {}) const;
};

} // namespace sokoban
