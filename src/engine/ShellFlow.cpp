#include "engine/ShellFlow.hpp"

namespace sokoban {
namespace {

void reduceBack(const ShellFacts& facts, std::vector<ShellCommand>& commands)
{
    if (facts.optionsOpen) {
        commands.push_back(shell::OptionsBack {});
        return;
    }
    if (facts.makerOpen) {
        commands.push_back(shell::CloseMaker {});
        return;
    }
    if (facts.titleOpen) {
        if (facts.titleAtMainPage) {
            if (facts.gameLoaded) {
                commands.push_back(shell::CloseTitle {});
            } else {
                commands.push_back(shell::StartNewGame {});
            }
        } else {
            commands.push_back(shell::TitleBack {});
        }
        return;
    }
    commands.push_back(shell::OpenTitle {});
}

void reduceTitle(
    const TitleAction& action,
    const ShellFacts& facts,
    std::vector<ShellCommand>& commands)
{
    std::visit(flow::Overloaded {
        [&](const title::Continue&) {
            if (!facts.gameLoaded) {
                commands.push_back(shell::LoadCurrentWorld {});
            } else if (facts.editorActive) {
                commands.push_back(shell::ResumeCampaign {});
            }
            commands.push_back(shell::CloseTitle {});
        },
        [&](const title::NewGame&) {
            commands.push_back(shell::StartNewGame {});
        },
        [&](const title::NewGameOnSlot& newGame) {
            commands.push_back(shell::StartNewGameOnSlot { newGame.slot });
        },
        [&](const title::SwitchSlot& switchSlot) {
            commands.push_back(shell::SwitchSlot { switchSlot.slot });
        },
        [&](const title::DeleteSlot& deleteSlot) {
            commands.push_back(shell::DeleteSlot { deleteSlot.slot });
        },
        [&](const title::SelectCampaign& selected) {
            commands.push_back(shell::SelectCampaign { selected.id });
        },
        [&](const title::RemoveCampaign& removed) {
            commands.push_back(shell::RemoveCampaign { removed.id });
        },
        [&](const title::RenameCampaign& renamed) {
            commands.push_back(shell::RenameCampaign { renamed.id, renamed.name });
        },
        [&](const title::OpenMaker&) {
            commands.push_back(shell::OpenMaker {});
        },
        [&](const title::OpenOptions&) {
            commands.push_back(shell::OpenOptions { .pauseContext = false });
        },
        [&](const title::Quit&) {
            commands.push_back(shell::RequestQuitConfirmation {});
        },
    }, action);
}

void reduceOptions(
    const OptionsAction& action,
    std::vector<ShellCommand>& commands)
{
    std::visit(flow::Overloaded {
        [&](const options::SettingsChanged& changed) {
            commands.push_back(shell::ApplySettings {
                changed.settings });
        },
        [&](const options::Quit&) {
            commands.push_back(shell::Quit {});
        },
#if SOKOBAN_ENABLE_DEBUG_UI
        [&](const options::WipeSaves&) {
            commands.push_back(shell::WipeSaves {});
        },
#endif
        [&](const options::ExitToTitle&) {
            commands.push_back(shell::CloseOptions {});
            commands.push_back(shell::OpenTitle {});
        },
    }, action);
}

} // namespace

void ShellFlow::reduce(
    ShellFlowState&,
    const ShellEvent& event,
    const ShellFacts& facts,
    std::vector<ShellCommand>& commands)
{
    std::visit(flow::Overloaded {
        [&](const ShellLaunchRequested& launch) {
            if (launch.showMenu) commands.push_back(shell::OpenTitle {});
            else if (launch.freshSlot) commands.push_back(shell::StartNewGame {});
            else commands.push_back(shell::LoadCurrentWorld {});
        },
        [&](const ShellBackPressed&) { reduceBack(facts, commands); },
        [&](const ShellCloseRequested&) {
            commands.push_back(shell::RequestQuitConfirmation {});
        },
        [&](const ShellTitleAction& titleEvent) {
            reduceTitle(titleEvent.action, facts, commands);
        },
        [&](const ShellOptionsAction& optionsEvent) {
            reduceOptions(optionsEvent.action, commands);
        },
    }, event);
}

} // namespace sokoban
