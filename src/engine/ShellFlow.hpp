#pragma once

#include "engine/Flow.hpp"
#include "engine/ui/OptionsMenu.hpp"
#include "engine/ui/TitleScreen.hpp"

#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace sokoban {

// ---- Events: everything the shell reacts to. -------------------------------

struct ShellBackPressed {};
struct ShellLaunchRequested {
    bool showMenu = false;
    bool freshSlot = false;
};
// The window itself asked to close (e.g. SDL_EVENT_QUIT).
struct ShellCloseRequested {};
struct ShellTitleAction {
    TitleAction action;
};
struct ShellOptionsAction {
    OptionsAction action;
};
using ShellEvent = std::variant<
    ShellLaunchRequested,
    ShellBackPressed,
    ShellCloseRequested,
    ShellTitleAction,
    ShellOptionsAction>;

// ---- Facts: a snapshot of the world the flow may consult. ------------------

struct ShellFacts {
    bool gameLoaded = false;
    bool optionsOpen = false;
    bool titleOpen = false;
    bool titleAtMainPage = false;
    bool editorActive = false;
    bool makerOpen = false;
};

// ---- Commands: effects for the caller to execute, in order. ----------------

namespace shell {

struct LoadCurrentWorld {};
struct ResumeCampaign {};
struct CloseTitle {};
struct OpenTitle {};
struct TitleBack {};
struct OpenMaker {};
struct CloseMaker {};
struct StartNewGame {};
struct StartNewGameOnSlot {
    int slot = 0;
};
struct SwitchSlot {
    int slot = 0;
};
struct DeleteSlot {
    int slot = 0;
};
struct SelectCampaign {
    std::string id;
};
struct RemoveCampaign {
    std::string id;
};
struct RenameCampaign {
    std::string id;
    std::string name;
};
struct OpenOptions {
    bool pauseContext = false;
};
struct CloseOptions {};
struct OptionsBack {};
struct ApplySettings {
    UserSettings settings;
};
struct RequestQuitConfirmation {};
struct Quit {};
#if SOKOBAN_ENABLE_DEBUG_UI
struct WipeSaves {};
#endif
} // namespace shell

using ShellCommand = std::variant<
    shell::LoadCurrentWorld,
    shell::ResumeCampaign,
    shell::CloseTitle,
    shell::OpenTitle,
    shell::TitleBack,
    shell::OpenMaker,
    shell::CloseMaker,
    shell::StartNewGame,
    shell::StartNewGameOnSlot,
    shell::SwitchSlot,
    shell::DeleteSlot,
    shell::SelectCampaign,
    shell::RemoveCampaign,
    shell::RenameCampaign,
    shell::OpenOptions,
    shell::CloseOptions,
    shell::OptionsBack,
    shell::ApplySettings,
#if SOKOBAN_ENABLE_DEBUG_UI
    shell::WipeSaves,
#endif
    shell::RequestQuitConfirmation,
    shell::Quit>;

// The slot switch is the prerequisite for starting the game. Keeping the two
// effects in one command prevents a failed switch from leaving a later,
// unconditional StartNewGame command in the execution queue.
template <typename SwitchSlotFunction, typename StartNewGameFunction>
[[nodiscard]] bool executeNewGameOnSlot(
    const shell::StartNewGameOnSlot& command,
    SwitchSlotFunction&& switchSlot,
    StartNewGameFunction&& startNewGame)
{
    if (!std::forward<SwitchSlotFunction>(switchSlot)(command.slot)) {
        return false;
    }
    std::forward<StartNewGameFunction>(startNewGame)();
    return true;
}

struct ShellFlowState {
    // Reserved: the shell currently derives everything from facts and menu
    // results; future flows may hold page-independent state here.
};

// Pure routing for the game shell: menu actions, Back presses, and window
// close requests go in; ordered commands come out. Owns every menu-precedence
// and context rule (pause vs. title Options, the
// no-saves new-game slot pick chain), so those rules are unit-tested without
// menus, SDL, or a world. `Application` executes the commands.
class ShellFlow : public flow::Machine<ShellFlow, ShellFlowState, ShellEvent,
                      ShellCommand, ShellFacts> {
public:
    void reduce(
        ShellFlowState& state,
        const ShellEvent& event,
        const ShellFacts& facts,
        std::vector<ShellCommand>& commands);
};

} // namespace sokoban
