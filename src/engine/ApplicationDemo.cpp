#include "engine/Application.hpp"

#include "engine/DemoMode.hpp"
#include "engine/Flow.hpp"
#include "engine/Log.hpp"

#include <SDL3/SDL_video.h>

#include <memory>
#include <utility>
#include <variant>

// The game as a demo: a list of levels in place of the start menu, and a
// question after each. There is no overworld to go back to, no Maker and no
// choice of campaign or save slot.

namespace sokoban {

void Application::startDemo()
{
    const auto file = demoListPath(assetRoot_ / "campaign");
    if (!std::filesystem::exists(file)) return;
    demo_ = std::make_unique<DemoMode>(loadDemoList(file, true), saveDirectory_ / "opinions.json");
    demo_->refreshSolved(playerProfile_);
    (void)SDL_SetWindowTitle(window_.nativeHandle(), demo_->list.title.c_str());
    log::info(log::Category::Application)
        << "This is a demo of " << demo_->list.levelCount() << " levels, made " << demo_->list.build;
}

// The level behind the menu is the one the player was in, or the first.
void Application::openDemoScreen()
{
    if (!campaign_.gameLoaded()) {
        if (campaign_.inOverworld() || !demo_->list.find(campaign_.currentPuzzle().value)) {
            (void)campaign_.startPuzzle(playerProfile_, { demo_->list.at({}).number });
        }
        loadCurrentWorld();
    }
    demo_->screen.openLevels(campaign_.currentPuzzle().value);
}

void Application::playDemoLevel(int level)
{
    demo_->screen.close();
    demo_->keepOpinion();
    // It is behind the menu, as the player left it.
    if (!campaign_.inOverworld() && campaign_.currentPuzzle().value == level) return;
    // The menu can come up while the picture is still opening.
    worldTransition_ = {};
    beginWorldTransition([this, level] {
        (void)campaign_.startPuzzle(playerProfile_, { level });
        loadCurrentWorld();
    }, GameplaySound::WorldEnter);
}

void Application::finishDemoLevel(int moves)
{
    beginWorldTransition([this, moves] {
        const auto completed = campaign_.completePuzzle(playerProfile_, moves);
        // From its start again, for who goes back to it.
        (void)campaign_.startPuzzle(playerProfile_, completed.puzzle);
        loadCurrentWorld();
        demo_->refreshSolved(playerProfile_);
        demo_->screen.openSolved(completed.puzzle.value, completed.moves, completed.timeSeconds);
    }, GameplaySound::WorldReturn);
}

void Application::drawDemoScreen(const InputRouter::Frame& input, Vec2 viewport, std::optional<Vec2> wheelPosition)
{
    demo_->finishSharing();
    const auto action = demo_->screen.draw(ui_, viewport,
        { .menu = input.title, .wheel = input.pointer.wheel.y, .wheelPosition = wheelPosition,
            .bindings = &input_.bindings(), .device = activeBindingDevice() },
        settingsCoordinator_.userSettings().video.uiScale());
    if (!action) return;
    std::visit(flow::Overloaded {
        [&](const demo::Play& play) { playDemoLevel(play.level); },
        [&](const demo::Share&) { demo_->share(window_.nativeHandle()); },
        [&](const demo::OpenOptions&) { handleShellEvent(ShellTitleAction { title::OpenOptions {} }); },
        [&](const demo::Quit&) { handleShellEvent(ShellTitleAction { title::Quit {} }); },
    }, *action);
}

bool Application::demoScreenOpen() const { return demo_ && demo_->screen.isOpen(); }

bool Application::demoTextAvailable() const
{
    return demoScreenOpen() && demo_->screen.textAvailable() && !optionsMenu_.isOpen();
}

} // namespace sokoban
