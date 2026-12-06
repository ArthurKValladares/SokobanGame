#include "engine/SaveSlotManager.hpp"

#include "engine/AtomicFile.hpp"

#include <fstream>
#include <ranges>
#include <stdexcept>
#include <string>
#include <system_error>

namespace sokoban {
namespace {

// Slot 1 keeps the historical stem so pre-slot saves remain valid.
std::string slotFileStem(int slot)
{
    return slot == 0 ? "profile" : "profile-slot" + std::to_string(slot + 1);
}

constexpr const char* activeSlotMarkerName = "active-slot.txt";

std::optional<int> validMarkerSlot(const std::filesystem::path& path)
{
    std::error_code error;
    const bool exists = std::filesystem::exists(path, error);
    if (error) {
        throw std::system_error(error, "cannot inspect active-slot marker " + path.string());
    }
    if (!exists) {
        return std::nullopt;
    }
    if (!std::filesystem::is_regular_file(path, error)) {
        if (error) {
            throw std::system_error(
                error, "cannot inspect active-slot marker " + path.string());
        }
        return std::nullopt;
    }

    std::ifstream stream(path);
    if (!stream) {
        throw std::runtime_error("cannot open active-slot marker " + path.string());
    }
    int slot = 0;
    stream >> slot;
    if (stream.bad()) {
        throw std::runtime_error("cannot read active-slot marker " + path.string());
    }
    if (slot < 1 || slot > SaveSlotManager::slotCount) {
        return std::nullopt;
    }
    return slot - 1;
}

void removeMarkerArtifact(const std::filesystem::path& path)
{
    std::error_code error;
    std::filesystem::remove(path, error);
    if (error) {
        throw std::system_error(
            error, "cannot remove stale active-slot artifact " + path.string());
    }
}

void recoverActiveSlotMarker(const std::filesystem::path& marker)
{
    const std::filesystem::path temporary = marker.string() + ".tmp";
    const std::filesystem::path displaced = marker.string() + ".replace-old";
    const std::optional<int> liveSlot = validMarkerSlot(marker);
    const std::optional<int> temporarySlot = validMarkerSlot(temporary);
    const std::optional<int> displacedSlot = validMarkerSlot(displaced);

    if (liveSlot) {
        removeMarkerArtifact(temporary);
        removeMarkerArtifact(displaced);
        return;
    }

    if (temporarySlot) {
        atomicFile::replace(marker, temporary);
    } else if (displacedSlot) {
        atomicFile::replace(marker, displaced);
    } else {
        return;
    }
    removeMarkerArtifact(temporary);
    removeMarkerArtifact(displaced);
}

} // namespace

SaveSlotManager::SaveSlotManager(
    std::filesystem::path directory,
    std::chrono::milliseconds writeDelay)
    : SaveSlotManager(directory, directory, writeDelay)
{
}

SaveSlotManager::SaveSlotManager(
    std::filesystem::path settingsDirectory,
    std::filesystem::path progressDirectory,
    std::chrono::milliseconds writeDelay)
    : directory_(std::move(settingsDirectory))
    , progressDirectory_(std::move(progressDirectory))
    , writeDelay_(writeDelay)
    , activeSlot_(readActiveSlotMarker())
    , store_(std::make_unique<AsyncSaveStore>(
          directory_, writeDelay_, "settings", ProfileSections::SettingsOnly))
{
    progressChannel_ = store_->addChannel(
        progressDirectory_, slotFileStem(activeSlot_), ProfileSections::ProgressOnly);
}

PlayerProfile SaveSlotManager::loadActiveProfile()
{
    const SaveStore::LoadResult slot = store_->load(progressChannel_);
    if (slot.disposition == SaveStore::LoadDisposition::UnsupportedFormat) {
        throw std::runtime_error(
            "active save slot uses an unsupported profile format: " +
            slot.message);
    }
    PlayerProfile profile = slot.profile;
    const SaveStore::LoadResult settings = store_->load(kSettingsChannel);
    if (settings.disposition == SaveStore::LoadDisposition::UnsupportedFormat) {
        throw std::runtime_error(
            "shared settings use an unsupported profile format: " +
            settings.message);
    }
    // Missing or set-aside settings leave the defaults in place; nothing is
    // written until the player changes a setting.
    profile.adoptSettingsFrom(settings.profile);
    return profile;
}

SaveSlotManager::SlotSummary SaveSlotManager::summarize(
    const PlayerProfile& profile,
    int levelCount)
{
    SlotSummary summary;
    summary.state = profile.progressEmpty()
        ? SaveSlotState::Empty
        : SaveSlotState::Ready;
    summary.currentLevel = profile.currentLevel;
    for (const PlayerProfile::LevelProgress& level : profile.levels) {
        summary.completedLevels += level.completed ? 1 : 0;
    }
    summary.completed = levelCount > 0 && [&] {
        for (const int level : std::views::iota(0, levelCount)) {
            const PlayerProfile::LevelProgress* progress =
                profile.progressForLevel(level);
            if (progress == nullptr || !progress->completed) {
                return false;
            }
        }
        return true;
    }();
    return summary;
}

SaveSlotManager::SlotSummary SaveSlotManager::summarize(
    const PlayerProfile& profile,
    std::span<const LevelLocation> targets)
{
    SlotSummary summary;
    summary.state = profile.progressEmpty()
        ? SaveSlotState::Empty
        : SaveSlotState::Ready;
    summary.currentLevel = profile.worldContext ==
            PlayerProfile::WorldContext::Puzzle
        ? profile.currentLevel
        : -1;
    for (LevelLocation target : targets) {
        summary.completedLevels += profile.screenCompleted(target) ? 1 : 0;
    }
    summary.completed = !targets.empty() &&
        summary.completedLevels == static_cast<int>(targets.size());
    return summary;
}

SaveSlotManager::SlotSummary SaveSlotManager::inspectSlotSummary(
    int slot,
    int levelCount) const
{
    const SaveStore::InspectionResult inspection =
        SaveStore(progressDirectory_, slotFileStem(slot), ProfileSections::ProgressOnly)
            .inspect();
    if (inspection.profile) {
        SlotSummary summary = summarize(*inspection.profile, levelCount);
        if (inspection.disposition ==
            SaveStore::InspectionDisposition::BackupValid) {
            summary.state = SaveSlotState::Recoverable;
        }
        return summary;
    }

    SlotSummary summary;
    if (inspection.disposition == SaveStore::InspectionDisposition::Corrupt) {
        summary.state = SaveSlotState::Corrupt;
    } else if (
        inspection.disposition ==
            SaveStore::InspectionDisposition::StorageUnavailable ||
        inspection.disposition ==
            SaveStore::InspectionDisposition::UnsupportedFormat) {
        summary.state = SaveSlotState::Unavailable;
    }
    return summary;
}

SaveSlotManager::SlotSummary SaveSlotManager::inspectSlotSummary(
    int slot,
    std::span<const LevelLocation> targets) const
{
    const SaveStore::InspectionResult inspection =
        SaveStore(progressDirectory_, slotFileStem(slot), ProfileSections::ProgressOnly)
            .inspect();
    if (inspection.profile) {
        SlotSummary summary = summarize(*inspection.profile, targets);
        if (inspection.disposition ==
            SaveStore::InspectionDisposition::BackupValid) {
            summary.state = SaveSlotState::Recoverable;
        }
        return summary;
    }

    SlotSummary summary;
    if (inspection.disposition == SaveStore::InspectionDisposition::Corrupt) {
        summary.state = SaveSlotState::Corrupt;
    } else if (
        inspection.disposition ==
            SaveStore::InspectionDisposition::StorageUnavailable ||
        inspection.disposition ==
            SaveStore::InspectionDisposition::UnsupportedFormat) {
        summary.state = SaveSlotState::Unavailable;
    }
    return summary;
}

std::vector<SaveSlotManager::SlotSummary> SaveSlotManager::slotSummaries(
    const PlayerProfile& activeProfile,
    int levelCount) const
{
    if (summaryCacheLevelCount_ != levelCount) {
        // A different level set invalidates every cached completed flag.
        summaryCache_.assign(slotCount, std::nullopt);
        summaryCacheLevelCount_ = levelCount;
        summaryCacheUsesTargets_ = false;
        summaryCacheTargets_.clear();
    }

    std::vector<SlotSummary> slots;
    slots.reserve(slotCount);
    for (int slot = 0; slot < slotCount; ++slot) {
        if (slot == activeSlot_) {
            // The active slot's progress is live and unsaved; never cached.
            slots.push_back(summarize(activeProfile, levelCount));
            continue;
        }
        std::optional<SlotSummary>& cached =
            summaryCache_[static_cast<std::size_t>(slot)];
        if (!cached) {
            cached = inspectSlotSummary(slot, levelCount);
        }
        slots.push_back(*cached);
    }
    return slots;
}

std::vector<SaveSlotManager::SlotSummary> SaveSlotManager::slotSummaries(
    const PlayerProfile& activeProfile,
    std::span<const LevelLocation> targets) const
{
    const std::vector<LevelLocation> targetKey(targets.begin(), targets.end());
    if (!summaryCacheUsesTargets_ || summaryCacheTargets_ != targetKey) {
        summaryCache_.assign(slotCount, std::nullopt);
        summaryCacheTargets_ = targetKey;
        summaryCacheUsesTargets_ = true;
        summaryCacheLevelCount_ = -1;
    }

    std::vector<SlotSummary> slots;
    slots.reserve(slotCount);
    for (int slot = 0; slot < slotCount; ++slot) {
        if (slot == activeSlot_) {
            slots.push_back(summarize(activeProfile, targets));
            continue;
        }
        std::optional<SlotSummary>& cached =
            summaryCache_[static_cast<std::size_t>(slot)];
        if (!cached) {
            cached = inspectSlotSummary(slot, targets);
        }
        slots.push_back(*cached);
    }
    return slots;
}

PlayerProfile SaveSlotManager::loadForCampaignSwitch(const PlayerProfile& currentProfile) const
{
    return loadSlotForSwitch(activeSlot_, currentProfile);
}

PlayerProfile SaveSlotManager::loadSlotForSwitch(
    int slot,
    const PlayerProfile& currentProfile) const
{
    // Prepare the incoming profile before changing any live state. Loading
    // may recover a backup or migrate an old profile, but cannot repoint the
    // active asynchronous save channel.
    SaveStore incomingStore(
        progressDirectory_, slotFileStem(slot), ProfileSections::ProgressOnly);
    const SaveStore::InspectionResult inspection = incomingStore.inspect();
    if (inspection.disposition ==
        SaveStore::InspectionDisposition::Corrupt) {
        throw std::runtime_error(
            "save slot " + std::to_string(slot + 1) + " is corrupt");
    }
    if (inspection.disposition ==
            SaveStore::InspectionDisposition::StorageUnavailable) {
        throw std::runtime_error(
            "save slot " + std::to_string(slot + 1) +
            " storage is unavailable: " + inspection.message);
    }
    if (inspection.disposition ==
            SaveStore::InspectionDisposition::UnsupportedFormat) {
        throw std::runtime_error(
            "save slot " + std::to_string(slot + 1) +
            " uses an unsupported profile format: " + inspection.message);
    }
    SaveStore::LoadResult loaded = incomingStore.load();
    if (loaded.disposition == SaveStore::LoadDisposition::StorageUnavailable) {
        throw std::runtime_error(
            "save slot " + std::to_string(slot + 1) +
            " could not be loaded: " + loaded.message);
    }
    if (loaded.disposition == SaveStore::LoadDisposition::UnsupportedFormat) {
        throw std::runtime_error(
            "save slot " + std::to_string(slot + 1) +
            " uses an unsupported profile format: " + loaded.message);
    }
    if (loaded.disposition == SaveStore::LoadDisposition::ResetCorrupt) {
        throw std::runtime_error(
            "save slot " + std::to_string(slot + 1) +
            " became corrupt while loading");
    }
    PlayerProfile profile = std::move(loaded.profile);
    profile.adoptSettingsFrom(currentProfile);
    return profile;
}

std::optional<PlayerProfile> SaveSlotManager::switchTo(
    int slot, const PlayerProfile& currentProfile)
{
    if (slot < 0 || slot >= slotCount || slot == activeSlot_) {
        return std::nullopt;
    }
    const int previousSlot = activeSlot_;
    const std::string incomingStem = slotFileStem(slot);
    PlayerProfile profile = loadSlotForSwitch(slot, currentProfile);
    const AsyncSaveStore::PersistenceResult outgoingPersistence =
        store_->replaceChannel(
            progressChannel_, progressDirectory_, incomingStem,
            ProfileSections::ProgressOnly);
    switch (outgoingPersistence.outcome) {
    case AsyncSaveStore::PersistenceOutcome::Persisted:
        break;
    case AsyncSaveStore::PersistenceOutcome::RetryableFailure:
        throw std::runtime_error(
            "outgoing save slot could not be persisted: " +
            outgoingPersistence.message);
    }

    try {
        // The atomic marker replacement is the commit point. If it cannot be
        // written, restore the outgoing channel before exposing the failure.
        writeActiveSlotMarker(slot);
    } catch (...) {
        const AsyncSaveStore::PersistenceResult restoration =
            store_->replaceChannel(
                progressChannel_, progressDirectory_, slotFileStem(previousSlot),
                ProfileSections::ProgressOnly);
        if (restoration.outcome !=
            AsyncSaveStore::PersistenceOutcome::Persisted) {
            throw std::runtime_error(
                "active save slot marker failed and the outgoing save channel "
                "could not be restored");
        }
        throw;
    }

    activeSlot_ = slot;
    // The old-active slot's on-disk summary now matters again, and the
    // new-active one becomes live; drop the whole non-active cache.
    summaryCache_.assign(slotCount, std::nullopt);
    return profile;
}

SaveSlotManager::DeleteResult SaveSlotManager::deleteSlot(int slot)
{
    if (slot < 0 || slot >= slotCount) {
        return {
            .message = "save slot selection is invalid",
        };
    }
    SaveStore::DeleteResult deletion;
    if (slot == activeSlot_) {
        deletion = store_->deleteProfile(progressChannel_);
    } else {
        SaveStore store(progressDirectory_, slotFileStem(slot));
        deletion = store.deleteProfile();
    }
    if (!deletion.succeeded) {
        return { .message = deletion.message };
    }

    summaryCache_[static_cast<std::size_t>(slot)] = SlotSummary {};
    return {
        .succeeded = true,
        .cleanupPending = deletion.cleanupPending,
        .message = deletion.message,
    };
}

void SaveSlotManager::saveProgress(const PlayerProfile& profile, bool immediate)
{
    store_->requestSave(
        progressChannel_, profile,
        immediate
            ? AsyncSaveStore::Urgency::Immediate
            : AsyncSaveStore::Urgency::Deferred);
}

void SaveSlotManager::saveSettings(const PlayerProfile& profile, bool immediate)
{
    store_->requestSave(
        kSettingsChannel, profile.settingsOnly(),
        immediate
            ? AsyncSaveStore::Urgency::Immediate
            : AsyncSaveStore::Urgency::Deferred);
}

SaveSlotManager::FlushResult SaveSlotManager::flush()
{
    const AsyncSaveStore::FlushResult result = store_->flush();
    return {
        .progress = result.forChannel(progressChannel_),
        .settings = result.forChannel(kSettingsChannel),
    };
}

std::string SaveSlotManager::progressStatus() const
{
    return store_->status(progressChannel_);
}

AsyncSaveStore::Diagnostics SaveSlotManager::progressDiagnostics() const
{
    return store_->diagnostics(progressChannel_);
}

std::string SaveSlotManager::settingsStatus() const
{
    return store_->status(kSettingsChannel);
}

AsyncSaveStore::Diagnostics SaveSlotManager::settingsDiagnostics() const
{
    return store_->diagnostics(kSettingsChannel);
}

int SaveSlotManager::readActiveSlotMarker() const
{
    const std::filesystem::path marker = progressDirectory_ / activeSlotMarkerName;
    recoverActiveSlotMarker(marker);
    return validMarkerSlot(marker).value_or(0);
}

void SaveSlotManager::writeActiveSlotMarker(int slot) const
{
    std::error_code error;
    std::filesystem::create_directories(progressDirectory_, error);
    if (error) {
        throw std::runtime_error(
            "cannot create save directory " + progressDirectory_.string() + ": " +
            error.message());
    }
    atomicFile::write(
        progressDirectory_ / activeSlotMarkerName,
        std::to_string(slot + 1) + '\n');
}

} // namespace sokoban
