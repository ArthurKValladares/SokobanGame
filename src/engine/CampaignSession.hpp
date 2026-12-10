#pragma once

#include "engine/GameplaySession.hpp"
#include "engine/PuzzleId.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/PlayerProfile.hpp"

#include <optional>
#include <span>
#include <vector>

namespace sokoban {

// Headless navigation state for the playable overworld and independently
// selected puzzles. Application owns file/render/audio/UI effects;
// this class owns context, timing, completion policy, and checkpoints.
class CampaignSession {
public:
    struct WorldRestore {
        std::optional<GameplaySession::Snapshot> snapshot;
        bool checkpointMatched = false;
    };

    struct PuzzleCompleted {
        PuzzleId puzzle {};
        int moves = 0;
        double timeSeconds = 0.0;
        std::optional<int> previousBestMoves;
        std::optional<double> previousBestTimeSeconds;
        bool newBestMoves = false;
        bool newBestTime = false;
        bool gameCompleted = false;
    };

    void setPuzzleIds(std::vector<PuzzleId> puzzles);
    void setOverworldTargets(std::vector<PuzzleId> targets);
    void setOverworldSelectors(const std::vector<Puzzle::PuzzleSelector>& selectors);
    // In an authored campaign, each flag has its own prerequisites. Several
    // flags may point at the same puzzle and share its completion record.
    void setAuthoredSelectorOrder(std::span<const OverworldSelectorRuntime> selectors);
    void setOverworldTopology(
        uint64_t fingerprint,
        std::vector<OverworldScreenId> screens,
        OverworldScreenId startScreen);
    [[nodiscard]] bool restoreProfileLocation(PlayerProfile& profile);
    void resetForProfile(PlayerProfile& profile);

    void startNewGame(PlayerProfile& profile);
    [[nodiscard]] bool startPuzzle(
        PlayerProfile& profile,
        PuzzleId location);
    [[nodiscard]] bool enterSelector(
        PlayerProfile& profile,
        PuzzleId target,
        const GameplaySession::Snapshot& overworldSnapshot,
        std::optional<uint32_t> selectorId = std::nullopt);
    // Activation policy shared by runtime and headless tests: every player
    // must be alive and occupy the same selector cell.
    [[nodiscard]] static const Puzzle::PuzzleSelector* selectorForInteraction(
        const Puzzle& puzzleBoard,
        const GameState& state);
    [[nodiscard]] static const Puzzle::PuzzleSelector* selectorForInteraction(
        const Puzzle& puzzleBoard,
        const GameplaySession& gameplay);
    // Returns one deterministic owner only when every player is alive and all
    // occupy the same authored overworld screen. Used for transition admission
    // and checkpoint validation in the composed-map runtime.
    [[nodiscard]] static std::optional<OverworldScreenId> sharedPlayerScreen(
        const OverworldMap& map,
        const GameState& state);
    // Commits navigation metadata after the corresponding gameplay action has
    // committed. The next checkpoint persists this active screen.
    [[nodiscard]] bool transitionOverworldScreen(
        PlayerProfile& profile,
        OverworldScreenId destination);
    [[nodiscard]] bool overworldScreenDiscovered(
        const PlayerProfile& profile,
        OverworldScreenId screen) const;
    [[nodiscard]] WorldRestore prepareWorldLoad(
        const PlayerProfile& profile);
    void finishWorldLoad(PlayerProfile& profile);
    void markWorldLoaded() { gameLoaded_ = true; }

    [[nodiscard]] PuzzleCompleted completePuzzle(
        PlayerProfile& profile,
        int moveCount);

    void addElapsedTime(float dt);
    void writeCheckpoint(
        PlayerProfile& profile,
        GameplaySession::Snapshot snapshot);
    [[nodiscard]] bool deferCheckpoint();
    [[nodiscard]] bool updateDeferredCheckpoint(
        float dt,
        bool gameplayMoving,
        bool playingDraft);

    [[nodiscard]] bool allTargetsCompleted(
        const PlayerProfile& profile) const;
    [[nodiscard]] PuzzleSelectorViewState selectorViewState(
        const PlayerProfile& profile,
        PuzzleId location,
        std::optional<uint32_t> selectorId = std::nullopt) const;
    [[nodiscard]] bool puzzleExists(PuzzleId puzzle) const;
    [[nodiscard]] OverworldScreenId activeOverworldScreen() const
    {
        return activeOverworldScreen_;
    }
    [[nodiscard]] OverworldScreenId overworldStartScreen() const
    {
        return overworldStartScreen_;
    }
    [[nodiscard]] uint64_t overworldFingerprint() const
    {
        return overworldFingerprint_;
    }

    [[nodiscard]] bool inOverworld() const { return inOverworld_; }
    [[nodiscard]] PuzzleId currentPuzzle() const { return current_; }
    [[nodiscard]] bool gameLoaded() const { return gameLoaded_; }
    [[nodiscard]] double puzzleElapsedSeconds() const
    {
        return puzzleElapsedSeconds_;
    }
    [[nodiscard]] const std::vector<PuzzleId>& overworldTargets() const
    {
        return overworldTargets_;
    }

private:
    static constexpr double autosaveIntervalSeconds_ = 2.0;

    void clearRunState();
    void validateOverworldTargets(
        const std::vector<PuzzleId>& targets) const;
    [[nodiscard]] bool overworldScreenExists(
        OverworldScreenId screen) const;
    [[nodiscard]] bool validateOverworldCheckpoint(
        PlayerProfile& profile);
    void synchronizeOverworldDiscovery(PlayerProfile& profile) const;
    void recordOverworldDiscovery(
        PlayerProfile& profile,
        OverworldScreenId screen) const;

    std::vector<PuzzleId> puzzles_;
    std::vector<PuzzleId> overworldTargets_;
    struct FlagOrder {
        uint32_t id;
        PuzzleId target;
        std::vector<std::optional<PuzzleId>> prerequisites;
    };
    std::optional<std::vector<FlagOrder>> authoredOrder_;
    // The map supplies the available overworld screens and layout fingerprint.
    std::vector<OverworldScreenId> overworldScreens_ { 1 };
    uint64_t overworldFingerprint_ = 0;
    OverworldScreenId overworldStartScreen_ = 1;
    OverworldScreenId activeOverworldScreen_ = 1;
    PuzzleId current_ {};
    double puzzleElapsedSeconds_ = 0.0;
    double deferredCheckpointAgeSeconds_ = 0.0;
    bool deferredCheckpointPending_ = false;
    bool inOverworld_ = true;
    bool gameLoaded_ = false;
};

} // namespace sokoban
