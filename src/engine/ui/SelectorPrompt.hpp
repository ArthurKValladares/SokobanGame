#pragma once

#include "engine/FrameArena.hpp"
#include "engine/InputBindings.hpp"
#include "engine/Math.hpp"
#include "engine/ui/SvgIcons.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace sokoban {

class UiContext;
struct GamepadPresentation;
struct UiRect;

// Compact, wordless contextual prompt: a key/button cap beside a sign for what
// it does. The arrow tip is the world-projected point above the actor.
class SelectorPrompt {
public:
    // Borrows the saved binding until the bindings are edited.
    [[nodiscard]] static const InputBinding* bindingView(
        const InputBindings& bindings,
        InputAction action,
        BindingDeviceClass activeDevice);
    [[nodiscard]] static std::string_view bindingLabel(
        const InputBindings& bindings,
        InputAction action,
        BindingDeviceClass activeDevice,
        FrameArena& arena);
    [[nodiscard]] static std::optional<InputBinding> binding(
        const InputBindings& bindings,
        InputAction action,
        BindingDeviceClass activeDevice);
    [[nodiscard]] static std::optional<std::string> bindingLabel(
        const InputBindings& bindings,
        InputAction action,
        BindingDeviceClass activeDevice);

    static void draw(
        UiContext& ui,
        Vec2 arrowTip,
        std::string_view enterBindingLabel,
        std::string_view previewBindingLabel = {},
        float uiScale = 1.0f);
    static void draw(
        UiContext& ui,
        Vec2 arrowTip,
        const SvgIcon& enterBinding,
        const SvgIcon* previewBinding = nullptr,
        float uiScale = 1.0f);

    // The same prompt with Activate as its only choice.
    static void drawActivate(UiContext& ui, Vec2 arrowTip, const InputBindings& bindings,
        BindingDeviceClass activeDevice, const GamepadPresentation& gamepad, float uiScale = 1.0f);
    // The key alone, small and faint: it is there for as long as a level is
    // played whose heroes take turns.
    static void drawSwap(UiContext& ui, Vec2 arrowTip, const InputBindings& bindings,
        BindingDeviceClass activeDevice, const GamepadPresentation& gamepad, float uiScale = 1.0f);
};

// The preview scene itself is rendered by Vulkan. This UI layer supplies the
// proportional inset shared with the renderer and softens its edge after the
// scene has been composited.
class PuzzlePreviewOverlay {
public:
    static constexpr float scale = 0.75f;

    [[nodiscard]] static UiRect previewRect(Vec2 viewport);
    static void draw(UiContext& ui, Vec2 viewport);
};

} // namespace sokoban
