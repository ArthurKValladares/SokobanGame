#pragma once

#include "engine/DemoList.hpp"
#include "engine/DemoOpinions.hpp"
#include "engine/InputBindings.hpp"
#include "engine/ui/SdlTextInput.hpp"
#include "engine/ui/TitleScreen.hpp"
#include "engine/ui/UiScroll.hpp"
#include "engine/ui/UiSound.hpp"
#include "engine/ui/UiTextArea.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace sokoban {

// What the player asks the demo for. Levels are named by their number.
namespace demo {

struct Play {
    int level = 0;
};
struct Share { };
struct OpenOptions { };
struct Quit { };

} // namespace demo

using DemoAction =
    std::variant<demo::Play, demo::Share, demo::OpenOptions, demo::Quit>;

struct DemoScreenInput {
    TitleScreenInput menu;
    float wheel = 0.0f;
    std::optional<Vec2> wheelPosition;
    // For the line that says how to play, which is left out without them.
    const InputBindings* bindings = nullptr;
    BindingDeviceClass device = BindingDeviceClass::Keyboard;
};

// The menu of a demo: its levels by group, and the page where the player says
// what they think of one, which comes up when they solve it.
class DemoScreen {
public:
    enum class Page : uint8_t { Levels, Opinion };

    // The three belong to the caller, who changes them, and outlive this.
    DemoScreen(
        const DemoList& list,
        const DemoOpinions& opinions,
        const std::vector<DemoResult>& solved);

    // Shows the list, with the focus on a level.
    void openLevels(int level);
    // Asks about a level just solved.
    void openSolved(int level, int moves, double seconds);
    void close();
    // From the opinion to the list.
    void back();
    [[nodiscard]] bool isOpen() const { return open_; }
    [[nodiscard]] Page page() const { return page_; }

    // Once for each change that is to be kept. Typing is one change, which
    // ends when the player goes elsewhere.
    [[nodiscard]] std::optional<DemoOpinion> takeChangedOpinion();
    // Below the list, until the list is opened again.
    void setNotice(std::string text, bool failure);

    [[nodiscard]] bool textAvailable() const
    {
        return open_ && page_ == Page::Opinion;
    }
    [[nodiscard]] bool textFocused() const { return text_.focused(); }
    [[nodiscard]] UiTextEdit* activeTextEdit() { return text_.activeEdit(); }
    [[nodiscard]] UiRect textCaret() const { return text_.caret(); }
    bool handleTextPress(UiContext& ui, Vec2 position, bool extend);
    // For a result that ends the typing.
    void handleTextResult(const SDL_Event& event);
    void blurTextField();

    [[nodiscard]] UiSoundQueue::Sounds takeSounds()
    {
        return sounds_.takeSounds();
    }
    [[nodiscard]] std::optional<DemoAction> draw(
        UiContext& ui,
        Vec2 viewport,
        const DemoScreenInput& input,
        float uiScale = 1.0f);

private:
    [[nodiscard]] std::optional<DemoAction> drawLevels(
        UiContext& ui,
        UiRect panel,
        float scale,
        const DemoScreenInput& input);
    [[nodiscard]] std::optional<DemoAction> drawOpinion(
        UiContext& ui,
        UiRect panel,
        float scale,
        const DemoScreenInput& input);
    void openOpinion(int level);
    void moveInLevels(const TitleScreenInput& input);
    void moveInOpinion(const TitleScreenInput& input);
    [[nodiscard]] bool isSolved(int level) const;
    [[nodiscard]] std::optional<int> nextLevel() const;

    const DemoList& list_;
    const DemoOpinions& opinions_;
    const std::vector<DemoResult>& solved_;
    bool open_ = false;
    Page page_ = Page::Levels;
    UiControlId focus_ = 0;
    UiScroll scroll_;
    // The focus moved by other means than the pointer, so it has to be seen.
    bool revealFocus_ = false;
    std::string notice_;
    bool noticeIsFailure_ = false;

    // The opinion being given. Its text is in the field.
    DemoOpinion opinion_;
    struct Solve {
        int moves = 0;
        double seconds = 0.0;
    };
    std::optional<Solve> solve_;
    UiTextArea text_ { DemoOpinion::maximumTextBytes };
    bool opinionChanged_ = false;
    UiSoundQueue sounds_;
};

} // namespace sokoban
