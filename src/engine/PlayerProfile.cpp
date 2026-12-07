#include "engine/PlayerProfile.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace sokoban {

void PlayerProfile::normalize()
{
    currentLevel = std::max(currentLevel, 0);
    currentScreen = std::max(currentScreen, 0);
    settings.normalize();
    for (ScreenProgress& screen : screens) {
        screen.level = std::max(screen.level, 0);
        screen.screen = std::max(screen.screen, 0);
    }
    std::ranges::sort(screens, [](const ScreenProgress& left,
                                  const ScreenProgress& right) {
        return std::pair { left.level, left.screen } <
            std::pair { right.level, right.screen };
    });
    std::erase(overworldDiscovery.screens, 0U);
    std::ranges::sort(overworldDiscovery.screens);
    overworldDiscovery.screens.erase(
        std::unique(
            overworldDiscovery.screens.begin(),
            overworldDiscovery.screens.end()),
        overworldDiscovery.screens.end());
    if (activeScreen &&
        (activeScreen->level != currentLevel || activeScreen->screen != currentScreen)) {
        activeScreen.reset();
    }
}

void PlayerProfile::setCurrentScreen(int level, int screen)
{
    const int normalizedLevel = std::max(level, 0);
    const int normalizedScreen = std::max(screen, 0);
    if (currentLevel != normalizedLevel || currentScreen != normalizedScreen) {
        activeScreen.reset();
    }
    currentLevel = normalizedLevel;
    currentScreen = normalizedScreen;
}

void PlayerProfile::resetProgress()
{
    currentLevel = 0;
    currentScreen = 0;
    screens.clear();
    activeScreen.reset();
    overworldCheckpoint.reset();
    overworldDiscovery = {};
    worldContext = WorldContext::Overworld;
    normalize();
}

bool PlayerProfile::progressEmpty() const
{
    return screens.empty() &&
        !activeScreen &&
        !overworldCheckpoint &&
        overworldDiscovery.screens.empty() &&
        currentLevel == 0 &&
        currentScreen == 0;
}

PlayerProfile PlayerProfile::settingsOnly() const
{
    PlayerProfile result;
    result.adoptSettingsFrom(*this);
    return result;
}

void PlayerProfile::adoptSettingsFrom(const PlayerProfile& other)
{
    settings = other.settings;
    normalize();
}

void PlayerProfile::recordScreenCompletion(
    LevelLocation location,
    int moves,
    std::optional<double> completionTimeSeconds)
{
    if (location.level < 0 || location.screen < 0 || moves < 0 ||
        (completionTimeSeconds &&
            (!std::isfinite(*completionTimeSeconds) ||
                *completionTimeSeconds < 0.0))) {
        throw std::invalid_argument("invalid screen completion metrics");
    }
    auto found = std::ranges::find_if(
        screens,
        [&](const ScreenProgress& progress) {
            return progress.level == location.level &&
                progress.screen == location.screen;
        });
    if (found == screens.end()) {
        screens.push_back({
            .level = location.level,
            .screen = location.screen,
        });
        found = std::prev(screens.end());
    }
    found->completed = true;
    if (!found->bestMoves || moves < *found->bestMoves) {
        found->bestMoves = moves;
    }
    if (completionTimeSeconds &&
        (!found->bestTimeSeconds ||
            *completionTimeSeconds < *found->bestTimeSeconds)) {
        found->bestTimeSeconds = completionTimeSeconds;
    }
    normalize();
}

const PlayerProfile::ScreenProgress* PlayerProfile::progressForScreen(
    LevelLocation location) const
{
    const auto found = std::ranges::find_if(
        screens,
        [&](const ScreenProgress& progress) {
            return progress.level == location.level &&
                progress.screen == location.screen;
        });
    return found == screens.end() ? nullptr : &*found;
}

bool PlayerProfile::screenCompleted(LevelLocation location) const
{
    const ScreenProgress* progress = progressForScreen(location);
    return progress && progress->completed;
}

ScreenSelectorStatus PlayerProfile::selectorStatus(
    LevelLocation location) const
{
    if (location.level < 0 || location.screen < 0) {
        return ScreenSelectorStatus::Unavailable;
    }
    if (screenCompleted(location)) {
        return ScreenSelectorStatus::Solved;
    }
    if (location.screen == 0 || screenCompleted({
            .level = location.level,
            .screen = location.screen - 1,
        })) {
        return ScreenSelectorStatus::Playable;
    }
    return ScreenSelectorStatus::Unavailable;
}

} // namespace sokoban
