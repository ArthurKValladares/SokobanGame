#pragma once

#include "engine/ScreenLighting.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiTextEdit.hpp"
#include "engine/ui/UiTextField.hpp"

#include <cstddef>
#include <span>
#include <string>

namespace sokoban {

// Owns the in-progress mood until the Maker saves or cancels the dialog.
class MakerMoodDialog {
public:
    enum class Action : uint8_t { None, Cancel, Save };

    MakerMoodDialog(ScreenLighting source, LightingPalette palette);
    [[nodiscard]] const ScreenLighting& preview() const { return lighting_; }
    [[nodiscard]] NamedLightingMood namedMood() const;
    [[nodiscard]] Action draw(
        UiContext& ui,
        UiRect sidebar,
        Vec2 viewport,
        float scale,
        UiNavigation navigation,
        bool extendSelection,
        std::span<const NamedLightingMood> library);
    void setError(std::string_view error) { error_ = error; }
    [[nodiscard]] UiTextEdit* activeEdit()
    {
        return nameFocused_ ? &nameEdit_ : nullptr;
    }
    [[nodiscard]] bool nameFocused() const { return nameFocused_; }
    [[nodiscard]] UiRect caret() const { return caret_; }
    [[nodiscard]] bool handleTextPress(
        UiContext& ui,
        Vec2 position,
        bool extend);
    void blurName();
    void requestCancel() { cancelRequested_ = true; }
    void clearCancelRequest() { cancelRequested_ = false; }

private:
    ScreenLighting lighting_;
    UiTextEdit nameEdit_ { NamedLightingMood::maxNameBytes };
    UiTextField nameField_;
    UiRect nameBounds_;
    UiRect caret_;
    UiControlId focus_ = 0;
    std::size_t section_ = 0;
    float textSize_ = 0.0f;
    bool nameFocused_ = false;
    bool pressHandled_ = false;
    bool cancelRequested_ = false;
    std::string error_;
};

} // namespace sokoban
