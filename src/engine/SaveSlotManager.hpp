#pragma once

#include "engine/AsyncSaveStore.hpp"
#include "engine/LevelLocation.hpp"
#include "engine/PlayerProfile.hpp"
#include "engine/SaveSlotState.hpp"

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace sokoban {

// Headless owner of the save-slot lifecycle: the per-slot progress stores,
// the shared settings store, the active-slot marker file, slot summaries,
// switching, and deletion. The caller (Application) owns the live
// PlayerProfile and all gameplay consequences; this class owns every disk
// decision. Fresh installs write nothing: files appear only through explicit
// save requests (first checkpoint or a settings change).
class SaveSlotManager {
public:
    static constexpr int slotCount = 3;

    struct SlotSummary {
        SaveSlotState state = SaveSlotState::Empty;
        bool completed = false;
        int currentLevel = 0; // Legacy summary compatibility.
        int completedLevels = 0; // Selector targets in overworld mode.
    };

    struct DeleteResult {
        bool succeeded = false;
        bool cleanupPending = false;
        std::string message;
    };

    struct FlushResult {
        AsyncSaveStore::PersistenceResult progress;
        AsyncSaveStore::PersistenceResult settings;

        [[nodiscard]] bool allPersisted() const
        {
            return progress.outcome ==
                    AsyncSaveStore::PersistenceOutcome::Persisted &&
                settings.outcome ==
                    AsyncSaveStore::PersistenceOutcome::Persisted;
        }
    };

    explicit SaveSlotManager(
        std::filesystem::path directory,
        std::chrono::milliseconds writeDelay = std::chrono::seconds(2));
    SaveSlotManager(
        std::filesystem::path settingsDirectory,
        std::filesystem::path progressDirectory,
        std::chrono::milliseconds writeDelay = std::chrono::seconds(2));

    // Loads the marker's slot merged with the shared settings file. When the
    // settings file does not exist yet, a pre-split combined save's settings
    // are adopted and written; a genuinely fresh install writes nothing.
    [[nodiscard]] PlayerProfile loadActiveProfile();
    // Requires readable incoming progress and retains live application settings.
    [[nodiscard]] PlayerProfile loadForCampaignSwitch(const PlayerProfile& currentProfile) const;

    [[nodiscard]] int activeSlot() const { return activeSlot_; }
    [[nodiscard]] const std::filesystem::path& directory() const { return directory_; }
    [[nodiscard]] const std::filesystem::path& progressDirectory() const { return progressDirectory_; }

    // One summary per slot; the active slot summarizes `activeProfile`
    // (live, possibly unsaved). Non-active slots decode their files once and
    // are cached - only this process writes them, so the cache is refreshed
    // solely by switchTo/deleteSlot (which is why saving the active slot
    // needs no invalidation).
    [[nodiscard]] std::vector<SlotSummary> slotSummaries(
        const PlayerProfile& activeProfile,
        int levelCount) const;
    // Overworld progression summary. `targets` must contain each distinct
    // selector target once; duplicate selectors intentionally share one
    // completion record.
    [[nodiscard]] std::vector<SlotSummary> slotSummaries(
        const PlayerProfile& activeProfile,
        std::span<const LevelLocation> targets) const;

    // Flushes pending writes, swaps stores and the marker to `slot`, and
    // returns its progress with `currentProfile`'s shared settings carried
    // over. Empty when the slot is invalid or already active. The caller
    // settles (checkpoints/saves) the outgoing profile first.
    [[nodiscard]] std::optional<PlayerProfile> switchTo(
        int slot,
        const PlayerProfile& currentProfile);

    // Commits a durable deletion marker and removes every live/recovery
    // artifact. Active-slot deletion is serialized with in-flight writes and
    // discards queued data only after the marker commits. A committed deletion
    // remains logically empty even when cleanup must be retried later.
    [[nodiscard]] DeleteResult deleteSlot(int slot);

    void saveProgress(const PlayerProfile& profile, bool immediate);
    // Persists only the settings sections into the shared settings file.
    void saveSettings(const PlayerProfile& profile, bool immediate);
    [[nodiscard]] FlushResult flush();

    [[nodiscard]] std::string progressStatus() const;
    [[nodiscard]] AsyncSaveStore::Diagnostics progressDiagnostics() const;
    [[nodiscard]] std::string settingsStatus() const;
    [[nodiscard]] AsyncSaveStore::Diagnostics settingsDiagnostics() const;

private:
    [[nodiscard]] PlayerProfile loadSlotForSwitch(int slot, const PlayerProfile& currentProfile) const;
    [[nodiscard]] static SlotSummary summarize(
        const PlayerProfile& profile,
        int levelCount);
    [[nodiscard]] static SlotSummary summarize(
        const PlayerProfile& profile,
        std::span<const LevelLocation> targets);
    [[nodiscard]] SlotSummary inspectSlotSummary(int slot, int levelCount) const;
    [[nodiscard]] SlotSummary inspectSlotSummary(
        int slot,
        std::span<const LevelLocation> targets) const;
    [[nodiscard]] int readActiveSlotMarker() const;
    void writeActiveSlotMarker(int slot) const;

    std::filesystem::path directory_;
    std::filesystem::path progressDirectory_;
    // Decoded summaries for non-active slots, keyed by slot; nullopt entries
    // are decoded on demand. Cleared on switchTo/deleteSlot.
    mutable std::vector<std::optional<SlotSummary>> summaryCache_ =
        std::vector<std::optional<SlotSummary>>(slotCount);
    mutable int summaryCacheLevelCount_ = -1;
    mutable std::vector<LevelLocation> summaryCacheTargets_;
    mutable bool summaryCacheUsesTargets_ = false;
    std::chrono::milliseconds writeDelay_;
    int activeSlot_ = 0; // 0-based
    // One worker serves both channels: settings (0, shared across slots) and
    // progress (repointed at the active slot's file on switch).
    std::unique_ptr<AsyncSaveStore> store_;
    static constexpr int kSettingsChannel = 0;
    int progressChannel_ = 1;
};

} // namespace sokoban
