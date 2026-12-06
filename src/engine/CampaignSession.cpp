#include "engine/CampaignSession.hpp"
#include "engine/LevelCatalog.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace sokoban {

void CampaignSession::setLevelScreenCounts(std::vector<int> screenCounts)
{
    levelScreenCounts_ = std::move(screenCounts);
}

void CampaignSession::setOverworldTargets(std::vector<LevelLocation> targets)
{
    std::ranges::sort(targets, [](LevelLocation left, LevelLocation right) {
        return std::pair { left.level, left.screen } <
            std::pair { right.level, right.screen };
    });
    targets.erase(std::unique(targets.begin(), targets.end()), targets.end());
    validateOverworldTargets(targets);
    overworldTargets_ = std::move(targets);
    authoredOrder_.reset();
}

void CampaignSession::setAuthoredSelectorOrder(std::span<const OverworldSelectorRuntime> selectors)
{
    std::vector<FlagOrder> order;
    order.reserve(selectors.size());
    for (const auto& flag : selectors) {
        if (!flag.target) continue;
        FlagOrder entry { flag.runtimeId, *flag.target, {} };
        for (const auto id : flag.prerequisites) {
            const auto source = std::ranges::lower_bound(selectors, id, {}, &OverworldSelectorRuntime::runtimeId);
            entry.prerequisites.push_back(source != selectors.end() && source->runtimeId == id
                ? source->target : std::nullopt);
        }
        order.push_back(std::move(entry));
    }
    authoredOrder_ = std::move(order);
}

void CampaignSession::setOverworldSelectors(
    const std::vector<Level::ScreenSelector>& selectors)
{
    std::vector<LevelLocation> targets;
    for (const Level::ScreenSelector& selector : selectors) {
        if (selector.target) {
            targets.push_back(*selector.target);
        }
    }
    setOverworldTargets(std::move(targets));
}

void CampaignSession::setOverworldTopology(
    uint64_t fingerprint,
    std::vector<OverworldScreenId> screens,
    OverworldScreenId startScreen)
{
    if (startScreen == 0 || screens.empty() ||
        std::ranges::any_of(screens, [](OverworldScreenId screen) {
            return screen == 0;
        })) {
        throw std::invalid_argument(
            "overworld topology requires positive screen IDs");
    }
    std::ranges::sort(screens);
    if (std::ranges::adjacent_find(screens) != screens.end()) {
        throw std::invalid_argument(
            "overworld topology contains duplicate screen IDs");
    }
    if (!std::ranges::binary_search(screens, startScreen)) {
        throw std::invalid_argument(
            "overworld topology start screen does not exist");
    }

    const bool topologyUnchanged = fingerprint == overworldFingerprint_ &&
        screens == overworldScreens_ &&
        startScreen == overworldStartScreen_;
    overworldFingerprint_ = fingerprint;
    overworldScreens_ = std::move(screens);
    overworldStartScreen_ = startScreen;
    if (!topologyUnchanged ||
        !overworldScreenExists(activeOverworldScreen_)) {
        activeOverworldScreen_ = overworldStartScreen_;
    }
}

bool CampaignSession::restoreProfileLocation(PlayerProfile& profile)
{
    clearRunState();
    // Browsing campaigns and save slots must leave an unplayed slot empty.
    // New Game records discovery when the player actually enters this world.
    if (profile.worldContext == PlayerProfile::WorldContext::Overworld && profile.progressEmpty()) return true;
    const bool overworldCheckpointValid =
        validateOverworldCheckpoint(profile);
    synchronizeOverworldDiscovery(profile);
    recordOverworldDiscovery(profile, activeOverworldScreen_);
    if (profile.worldContext == PlayerProfile::WorldContext::Overworld) {
        inOverworld_ = true;
        return overworldCheckpointValid;
    }

    const LevelLocation saved {
        .level = profile.currentLevel,
        .screen = profile.currentScreen,
    };
    if (!screenExists(saved.level, saved.screen) || !profile.activeScreen) {
        profile.worldContext = PlayerProfile::WorldContext::Overworld;
        profile.activeScreen.reset();
        inOverworld_ = true;
        return false;
    }
    current_ = saved;
    inOverworld_ = false;
    puzzleElapsedSeconds_ = profile.activeScreen->levelElapsedSeconds;
    return true;
}

void CampaignSession::resetForProfile(PlayerProfile& profile)
{
    (void)restoreProfileLocation(profile);
}

void CampaignSession::startNewGame(PlayerProfile& profile)
{
    profile.resetProgress();
    clearRunState();
    inOverworld_ = true;
    activeOverworldScreen_ = overworldStartScreen_;
    profile.worldContext = PlayerProfile::WorldContext::Overworld;
    synchronizeOverworldDiscovery(profile);
    recordOverworldDiscovery(profile, activeOverworldScreen_);
}

bool CampaignSession::startPuzzle(
    PlayerProfile& profile,
    LevelLocation location)
{
    if (!screenExists(location.level, location.screen)) {
        return false;
    }
    current_ = location;
    inOverworld_ = false;
    puzzleElapsedSeconds_ = 0.0;
    profile.worldContext = PlayerProfile::WorldContext::Puzzle;
    profile.activeScreen.reset();
    profile.setCurrentScreen(location.level, location.screen);
    return true;
}

bool CampaignSession::enterSelector(
    PlayerProfile& profile,
    LevelLocation target,
    const GameplaySession::Snapshot& overworldSnapshot,
    std::optional<uint32_t> selectorId)
{
    if (!inOverworld_ || !screenExists(target.level, target.screen) ||
        selectorViewState(profile, target, selectorId).status ==
            ScreenSelectorStatus::Unavailable) {
        return false;
    }
    profile.overworldCheckpoint = PlayerProfile::OverworldCheckpoint {
        .topologyFingerprint = overworldFingerprint_,
        .activeScreen = activeOverworldScreen_,
        .session = overworldSnapshot,
    };
    return startPuzzle(profile, target);
}

const Level::ScreenSelector* CampaignSession::selectorForInteraction(
    const Level& level,
    const GameState& state)
{
    if (state.players.empty()) {
        return nullptr;
    }

    const Level::ScreenSelector* sharedSelector = nullptr;
    for (const GameState::Player& player : state.players) {
        if (player.dead) {
            return nullptr;
        }
        const Level::ScreenSelector* selector = level.selectorAt(player.cell);
        if (!selector || (sharedSelector && selector->id != sharedSelector->id)) {
            return nullptr;
        }
        sharedSelector = selector;
    }
    return sharedSelector;
}

const Level::ScreenSelector* CampaignSession::selectorForInteraction(
    const Level& level,
    const GameplaySession& gameplay)
{
    const Level::ScreenSelector* selector =
        selectorForInteraction(level, gameplay.state());
    return selector && gameplay.readyForScreenSelection(level) ? selector : nullptr;
}

std::optional<OverworldScreenId> CampaignSession::sharedPlayerScreen(
    const OverworldMap& map,
    const GameState& state)
{
    if (state.players.empty()) {
        return std::nullopt;
    }
    std::optional<OverworldScreenId> shared;
    for (const GameState::Player& player : state.players) {
        if (player.dead) {
            return std::nullopt;
        }
        const std::optional<OverworldScreenId> owner =
            map.screenAt(player.cell);
        if (!owner || (shared && *shared != *owner)) {
            return std::nullopt;
        }
        shared = owner;
    }
    return shared;
}

bool CampaignSession::transitionOverworldScreen(
    PlayerProfile& profile,
    OverworldScreenId destination)
{
    if (!inOverworld_ || !overworldScreenExists(destination)) {
        return false;
    }
    activeOverworldScreen_ = destination;
    recordOverworldDiscovery(profile, destination);
    return true;
}

bool CampaignSession::overworldScreenDiscovered(
    const PlayerProfile& profile,
    OverworldScreenId screen) const
{
    return profile.overworldDiscovery.topologyFingerprint ==
            overworldFingerprint_ &&
        std::ranges::binary_search(
            profile.overworldDiscovery.screens, screen);
}

CampaignSession::WorldRestore CampaignSession::prepareWorldLoad(
    const PlayerProfile& profile)
{
    if (inOverworld_) {
        if (!profile.overworldCheckpoint ||
            profile.overworldCheckpoint->topologyFingerprint !=
                overworldFingerprint_ ||
            profile.overworldCheckpoint->activeScreen !=
                activeOverworldScreen_) {
            return {};
        }
        return {
            .snapshot = profile.overworldCheckpoint->session,
            .checkpointMatched = true,
        };
    }
    if (!profile.activeScreen ||
        profile.activeScreen->level != current_.level ||
        profile.activeScreen->screen != current_.screen) {
        return {};
    }
    puzzleElapsedSeconds_ = profile.activeScreen->levelElapsedSeconds;
    return {
        .snapshot = profile.activeScreen->session,
        .checkpointMatched = true,
    };
}

void CampaignSession::finishWorldLoad(PlayerProfile& profile)
{
    if (inOverworld_) {
        profile.worldContext = PlayerProfile::WorldContext::Overworld;
        profile.activeScreen.reset();
        synchronizeOverworldDiscovery(profile);
        recordOverworldDiscovery(profile, activeOverworldScreen_);
    } else {
        profile.worldContext = PlayerProfile::WorldContext::Puzzle;
        profile.setCurrentScreen(current_.level, current_.screen);
    }
    gameLoaded_ = true;
}

std::optional<LevelLocation> CampaignSession::resolvePuzzleExit(
    PlayerProfile& profile, const Level& overworld) const
{
    auto& checkpoint = profile.overworldCheckpoint;
    if (!checkpoint || checkpoint->topologyFingerprint != overworldFingerprint_) {
        return std::nullopt;
    }
    const auto& players = checkpoint->session.state.players;
    if (players.empty()) {
        return std::nullopt;
    }
    const GridPosition3 entryCell = players.front().cell;
    if (std::ranges::any_of(players, [entryCell](const auto& player) {
            return player.dead || player.cell != entryCell;
        })) {
        return std::nullopt;
    }
    const auto& selectors = overworld.selectors();
    auto selector = std::ranges::find(
        selectors, entryCell, &Level::ScreenSelector::cell);
    if (selector == selectors.end() || !selector->target ||
        selector->target->level != current_.level ||
        selector->target->screen > current_.screen) {
        return std::nullopt;
    }

    const auto findNext = [this, &selectors](const Level::ScreenSelector& flag) {
        const GridPosition3 cell = flag.cell;
        const LevelLocation next { current_.level, flag.target->screen + 1 };
        return std::ranges::find_if(selectors,
            [cell, next](const Level::ScreenSelector& candidate) {
                return candidate.target == next && candidate.cell.z == cell.z &&
                    std::abs(candidate.cell.x - cell.x) +
                        std::abs(candidate.cell.y - cell.y) == 1;
            });
    };

    // Reconstruct the route from the original checkpoint after a reload.
    std::vector<const Level::ScreenSelector*> route { &*selector };
    while (selector->target->screen < current_.screen) {
        selector = findNext(*selector);
        if (selector == selectors.end()) {
            return std::nullopt;
        }
        route.push_back(&*selector);
    }
    if (const auto next = findNext(*selector);
        next != selectors.end() &&
        selectorViewState(profile, *next->target, next->id).status != ScreenSelectorStatus::Unavailable) {
        return next->target;
    }

    for (std::size_t i = 1; i < route.size(); ++i) {
        if (!GameplaySession::appendOverworldReturnStep(
                overworld, checkpoint->session, *route[i - 1], *route[i])) {
            break;
        }
    }
    return std::nullopt;
}

CampaignSession::PuzzleCompleted CampaignSession::completePuzzle(
    PlayerProfile& profile,
    int moveCount,
    const Level* overworld)
{
    const PlayerProfile::ScreenProgress* progress =
        profile.progressForScreen(current_);
    const std::optional<int> previousBestMoves =
        progress ? progress->bestMoves : std::nullopt;
    const std::optional<double> previousBestTime =
        progress ? progress->bestTimeSeconds : std::nullopt;
    const int moves = std::max(moveCount, 0);
    profile.recordScreenCompletion(
        current_, moves, puzzleElapsedSeconds_);
    const LevelLocation completedLocation = current_;
    profile.activeScreen.reset();
    profile.worldContext = PlayerProfile::WorldContext::Overworld;
    inOverworld_ = true;
    deferredCheckpointPending_ = false;
    deferredCheckpointAgeSeconds_ = 0.0;
    const PuzzleCompleted completed {
        .location = completedLocation,
        .moves = moves,
        .timeSeconds = puzzleElapsedSeconds_,
        .previousBestMoves = previousBestMoves,
        .previousBestTimeSeconds = previousBestTime,
        .newBestMoves = !previousBestMoves || moves < *previousBestMoves,
        .newBestTime = !previousBestTime ||
            puzzleElapsedSeconds_ < *previousBestTime,
        .gameCompleted = allTargetsCompleted(profile),
        .nextPuzzle = overworld
            ? resolvePuzzleExit(profile, *overworld) : std::nullopt,
    };
    puzzleElapsedSeconds_ = 0.0;
    return completed;
}

void CampaignSession::addElapsedTime(float dt)
{
    if (!inOverworld_) {
        puzzleElapsedSeconds_ +=
            static_cast<double>(std::max(dt, 0.0f));
    }
}

void CampaignSession::writeCheckpoint(
    PlayerProfile& profile,
    GameplaySession::Snapshot snapshot)
{
    if (inOverworld_) {
        synchronizeOverworldDiscovery(profile);
        recordOverworldDiscovery(profile, activeOverworldScreen_);
        profile.worldContext = PlayerProfile::WorldContext::Overworld;
        profile.activeScreen.reset();
        profile.overworldCheckpoint = PlayerProfile::OverworldCheckpoint {
            .topologyFingerprint = overworldFingerprint_,
            .activeScreen = activeOverworldScreen_,
            .session = std::move(snapshot),
        };
    } else {
        profile.worldContext = PlayerProfile::WorldContext::Puzzle;
        profile.setCurrentScreen(current_.level, current_.screen);
        profile.activeScreen = PlayerProfile::ActiveScreen {
            .level = current_.level,
            .screen = current_.screen,
            .completedLevelMoveCount = 0,
            .levelElapsedSeconds = puzzleElapsedSeconds_,
            .session = std::move(snapshot),
        };
    }
    deferredCheckpointPending_ = false;
    deferredCheckpointAgeSeconds_ = 0.0;
}

bool CampaignSession::deferCheckpoint()
{
    if (!deferredCheckpointPending_) {
        deferredCheckpointPending_ = true;
        deferredCheckpointAgeSeconds_ = 0.0;
    }
    return deferredCheckpointAgeSeconds_ >= autosaveIntervalSeconds_;
}

bool CampaignSession::updateDeferredCheckpoint(
    float dt,
    bool gameplayMoving,
    bool playingDraft)
{
    if (!deferredCheckpointPending_ || playingDraft) {
        return false;
    }
    deferredCheckpointAgeSeconds_ +=
        static_cast<double>(std::max(dt, 0.0f));
    return deferredCheckpointAgeSeconds_ >= autosaveIntervalSeconds_ &&
        !gameplayMoving;
}

bool CampaignSession::allTargetsCompleted(const PlayerProfile& profile) const
{
    if (overworldTargets_.empty()) {
        return false;
    }
    if (authoredOrder_) {
        return std::ranges::all_of(overworldTargets_, [&](LevelLocation target) {
            return profile.screenCompleted(target);
        });
    }
    for (int level = 0; level < levelCount(); ++level) {
        for (int screen = 0; screen < screenCount(level); ++screen) {
            const LevelLocation required { .level = level, .screen = screen };
            if (std::ranges::find(overworldTargets_, required) ==
                    overworldTargets_.end() ||
                !profile.screenCompleted(required)) {
                return false;
            }
        }
    }
    return true;
}

ScreenSelectorViewState CampaignSession::selectorViewState(
    const PlayerProfile& profile,
    LevelLocation location, std::optional<uint32_t> selectorId) const
{
    if (!screenExists(location.level, location.screen)) return {};
    ScreenSelectorViewState state {
        .status = profile.selectorStatus(location),
        .lastScreenInLevel = location.screen == screenCount(location.level) - 1,
    };
    if (!authoredOrder_) return state;

    const auto playable = [&](const FlagOrder& flag) {
        return flag.target == location &&
            std::ranges::all_of(flag.prerequisites, [&](const auto& prerequisite) {
                return prerequisite && profile.screenCompleted(*prerequisite);
            });
    };
    bool available;
    if (selectorId) {
        const auto flag = std::ranges::lower_bound(*authoredOrder_, *selectorId, {}, &FlagOrder::id);
        available = flag != authoredOrder_->end() && flag->id == *selectorId && playable(*flag);
    } else {
        available = std::ranges::any_of(*authoredOrder_, playable);
    }
    state.status = ScreenSelectorStatus::Unavailable;
    if (available) {
        state.status = profile.screenCompleted(location) ? ScreenSelectorStatus::Solved : ScreenSelectorStatus::Playable;
    }
    return state;
}

bool CampaignSession::screenExists(int level, int screen) const
{
    return levelLocationExists(
        levelScreenCounts_,
        { .level = level, .screen = screen });
}

int CampaignSession::levelCount() const
{
    return static_cast<int>(levelScreenCounts_.size());
}

int CampaignSession::screenCount(int level) const
{
    if (level < 0 || level >= levelCount()) {
        return 0;
    }
    return levelScreenCounts_[static_cast<std::size_t>(level)];
}

bool CampaignSession::overworldScreenExists(
    OverworldScreenId screen) const
{
    return std::ranges::binary_search(overworldScreens_, screen);
}

bool CampaignSession::validateOverworldCheckpoint(PlayerProfile& profile)
{
    if (!profile.overworldCheckpoint) {
        activeOverworldScreen_ = overworldStartScreen_;
        return true;
    }
    if (profile.overworldCheckpoint->topologyFingerprint !=
            overworldFingerprint_ ||
        !overworldScreenExists(
            profile.overworldCheckpoint->activeScreen)) {
        profile.overworldCheckpoint.reset();
        activeOverworldScreen_ = overworldStartScreen_;
        return false;
    }
    activeOverworldScreen_ =
        profile.overworldCheckpoint->activeScreen;
    return true;
}

void CampaignSession::synchronizeOverworldDiscovery(
    PlayerProfile& profile) const
{
    const bool invalidScreen = std::ranges::any_of(
        profile.overworldDiscovery.screens,
        [this](OverworldScreenId screen) {
            return !overworldScreenExists(screen);
        });
    if (profile.overworldDiscovery.topologyFingerprint !=
            overworldFingerprint_ || invalidScreen) {
        profile.overworldDiscovery = {
            .topologyFingerprint = overworldFingerprint_,
        };
    }
}

void CampaignSession::recordOverworldDiscovery(
    PlayerProfile& profile,
    OverworldScreenId screen) const
{
    synchronizeOverworldDiscovery(profile);
    if (!overworldScreenExists(screen)) {
        return;
    }
    auto& discovered = profile.overworldDiscovery.screens;
    const auto insertion = std::ranges::lower_bound(discovered, screen);
    if (insertion == discovered.end() || *insertion != screen) {
        discovered.insert(insertion, screen);
    }
}

void CampaignSession::validateOverworldTargets(
    const std::vector<LevelLocation>& targets) const
{
    if (std::ranges::any_of(targets, [&](LevelLocation target) {
            return !screenExists(target.level, target.screen);
        })) {
        throw std::invalid_argument(
            "overworld selector targets a screen outside the catalog");
    }
}

void CampaignSession::clearRunState()
{
    current_ = {};
    puzzleElapsedSeconds_ = 0.0;
    deferredCheckpointAgeSeconds_ = 0.0;
    deferredCheckpointPending_ = false;
    inOverworld_ = true;
    gameLoaded_ = false;
    activeOverworldScreen_ = overworldStartScreen_;
}

} // namespace sokoban
