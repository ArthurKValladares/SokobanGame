#pragma once

#include "engine/BoardLighting.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiTextEdit.hpp"
#include "engine/ui/UiTextInput.hpp"

#include <cstddef>
#include <span>
#include <string>

namespace sokoban {

// Owns the in-progress mood until the Maker saves or cancels the dialog.
class MakerMoodDialog {
public:
    enum class Action : uint8_t { None, Cancel, Save };

    MakerMoodDialog(BoardLighting source, LightingPalette palette);
    [[nodiscard]] const BoardLighting& preview() const { return lighting_; }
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
    [[nodiscard]] UiTextEdit* activeEdit() { return name_.activeEdit(); }
    [[nodiscard]] bool nameFocused() const { return name_.focused(); }
    [[nodiscard]] UiRect caret() const { return name_.caret(); }
    [[nodiscard]] bool handleTextPress(
        UiContext& ui,
        Vec2 position,
        bool extend);
    void blurName() { name_.blur(); }
    void requestCancel() { cancelRequested_ = true; }
    void clearCancelRequest() { cancelRequested_ = false; }

private:
    BoardLighting lighting_;
    UiTextInput name_ { NamedLightingMood::maxNameBytes };
    UiControlId focus_ = 0;
    std::size_t section_ = 0;
    bool cancelRequested_ = false;
    std::string error_;
};

} // namespace sokoban
