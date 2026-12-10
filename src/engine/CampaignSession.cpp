#include "engine/CampaignSession.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace sokoban {

void CampaignSession::setPuzzleIds(std::vector<PuzzleId> puzzles)
{
    std::ranges::sort(puzzles);
    if ((!puzzles.empty() && puzzles.front().value < 0) ||
        std::ranges::adjacent_find(puzzles) != puzzles.end()) {
        throw std::invalid_argument("invalid or duplicate puzzle ID");
    }
    puzzles_ = std::move(puzzles);
}

void CampaignSession::setOverworldTargets(std::vector<PuzzleId> targets)
{
    std::ranges::sort(targets);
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
    const std::vector<Puzzle::PuzzleSelector>& selectors)
{
    std::vector<PuzzleId> targets;
    for (const Puzzle::PuzzleSelector& selector : selectors) {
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

    const PuzzleId saved = profile.currentPuzzle;
    if (!puzzleExists(saved) || !profile.activePuzzle || profile.activePuzzle->puzzle != saved) {
        profile.worldContext = PlayerProfile::WorldContext::Overworld;
        profile.activePuzzle.reset();
        inOverworld_ = true;
        return false;
    }
    current_ = saved;
    inOverworld_ = false;
    puzzleElapsedSeconds_ = profile.activePuzzle->elapsedSeconds;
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
    PuzzleId location)
{
    if (!puzzleExists(location)) {
        return false;
    }
    current_ = location;
    inOverworld_ = false;
    puzzleElapsedSeconds_ = 0.0;
    profile.worldContext = PlayerProfile::WorldContext::Puzzle;
    profile.activePuzzle.reset();
    profile.setCurrentPuzzle(location);
    return true;
}

bool CampaignSession::enterSelector(
    PlayerProfile& profile,
    PuzzleId target,
    const GameplaySession::Snapshot& overworldSnapshot,
    std::optional<uint32_t> selectorId)
{
    if (!inOverworld_ || !puzzleExists(target) ||
        selectorViewState(profile, target, selectorId).status ==
            PuzzleSelectorStatus::Unavailable) {
        return false;
    }
    profile.overworldCheckpoint = PlayerProfile::OverworldCheckpoint {
        .topologyFingerprint = overworldFingerprint_,
        .activeScreen = activeOverworldScreen_,
        .session = overworldSnapshot,
    };
    return startPuzzle(profile, target);
}

const Puzzle::PuzzleSelector* CampaignSession::selectorForInteraction(
    const Puzzle& puzzleBoard,
    const GameState& state)
{
    if (state.players.empty()) {
        return nullptr;
    }

    const Puzzle::PuzzleSelector* sharedSelector = nullptr;
    for (const GameState::Player& player : state.players) {
        if (player.dead) {
            return nullptr;
        }
        const Puzzle::PuzzleSelector* selector = puzzleBoard.selectorAt(player.cell);
        if (!selector || (sharedSelector && selector->id != sharedSelector->id)) {
            return nullptr;
        }
        sharedSelector = selector;
    }
    return sharedSelector;
}

const Puzzle::PuzzleSelector* CampaignSession::selectorForInteraction(
    const Puzzle& puzzleBoard,
    const GameplaySession& gameplay)
{
    const Puzzle::PuzzleSelector* selector =
        selectorForInteraction(puzzleBoard, gameplay.state());
    return selector && gameplay.readyForPuzzleSelection(puzzleBoard) ? selector : nullptr;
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
    if (!profile.activePuzzle ||
        profile.activePuzzle->puzzle != current_) {
        return {};
    }
    puzzleElapsedSeconds_ = profile.activePuzzle->elapsedSeconds;
    return {
        .snapshot = profile.activePuzzle->session,
        .checkpointMatched = true,
    };
}

void CampaignSession::finishWorldLoad(PlayerProfile& profile)
{
    if (inOverworld_) {
        profile.worldContext = PlayerProfile::WorldContext::Overworld;
        profile.activePuzzle.reset();
        synchronizeOverworldDiscovery(profile);
        recordOverworldDiscovery(profile, activeOverworldScreen_);
    } else {
        profile.worldContext = PlayerProfile::WorldContext::Puzzle;
        profile.setCurrentPuzzle(current_);
    }
    gameLoaded_ = true;
}

CampaignSession::PuzzleCompleted CampaignSession::completePuzzle(
    PlayerProfile& profile,
    int moveCount)
{
    const PlayerProfile::PuzzleProgress* progress =
        profile.progressForPuzzle(current_);
    const std::optional<int> previousBestMoves =
        progress ? progress->bestMoves : std::nullopt;
    const std::optional<double> previousBestTime =
        progress ? progress->bestTimeSeconds : std::nullopt;
    const int moves = std::max(moveCount, 0);
    profile.recordPuzzleCompletion(
        current_, moves, puzzleElapsedSeconds_);
    const PuzzleId completedLocation = current_;
    profile.activePuzzle.reset();
    profile.worldContext = PlayerProfile::WorldContext::Overworld;
    inOverworld_ = true;
    deferredCheckpointPending_ = false;
    deferredCheckpointAgeSeconds_ = 0.0;
    const PuzzleCompleted completed {
        .puzzle = completedLocation,
        .moves = moves,
        .timeSeconds = puzzleElapsedSeconds_,
        .previousBestMoves = previousBestMoves,
        .previousBestTimeSeconds = previousBestTime,
        .newBestMoves = !previousBestMoves || moves < *previousBestMoves,
        .newBestTime = !previousBestTime ||
            puzzleElapsedSeconds_ < *previousBestTime,
        .gameCompleted = allTargetsCompleted(profile),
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
        profile.activePuzzle.reset();
        profile.overworldCheckpoint = PlayerProfile::OverworldCheckpoint {
            .topologyFingerprint = overworldFingerprint_,
            .activeScreen = activeOverworldScreen_,
            .session = std::move(snapshot),
        };
    } else {
        profile.worldContext = PlayerProfile::WorldContext::Puzzle;
        profile.setCurrentPuzzle(current_);
        profile.activePuzzle = PlayerProfile::ActivePuzzle {
            .puzzle = current_,
            .elapsedSeconds = puzzleElapsedSeconds_,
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
    return !overworldTargets_.empty() &&
        std::ranges::all_of(overworldTargets_, [&](PuzzleId target) {
            return profile.puzzleCompleted(target);
        });
}

PuzzleSelectorViewState CampaignSession::selectorViewState(
    const PlayerProfile& profile,
    PuzzleId location, std::optional<uint32_t> selectorId) const
{
    if (!puzzleExists(location)) return {};
    PuzzleSelectorViewState state {
        .status = profile.selectorStatus(location),
    };
    if (!authoredOrder_) return state;

    const auto playable = [&](const FlagOrder& flag) {
        return flag.target == location &&
            std::ranges::all_of(flag.prerequisites, [&](const auto& prerequisite) {
                return prerequisite && profile.puzzleCompleted(*prerequisite);
            });
    };
    bool available;
    if (selectorId) {
        const auto flag = std::ranges::lower_bound(*authoredOrder_, *selectorId, {}, &FlagOrder::id);
        available = flag != authoredOrder_->end() && flag->id == *selectorId && playable(*flag);
    } else {
        available = std::ranges::any_of(*authoredOrder_, playable);
    }
    state.status = PuzzleSelectorStatus::Unavailable;
    if (available) {
        state.status = profile.puzzleCompleted(location) ? PuzzleSelectorStatus::Solved : PuzzleSelectorStatus::Playable;
    }
    return state;
}

bool CampaignSession::puzzleExists(PuzzleId puzzle) const
{
    return std::ranges::binary_search(puzzles_, puzzle);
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
    const std::vector<PuzzleId>& targets) const
{
    if (std::ranges::any_of(targets, [&](PuzzleId target) {
            return !puzzleExists(target);
        })) {
        throw std::invalid_argument(
            "overworld selector targets a puzzle outside the catalog");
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
