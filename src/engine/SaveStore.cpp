#include "engine/SaveStore.hpp"

#include "engine/AtomicFile.hpp"

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace sokoban {
namespace {

std::string readFile(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw std::runtime_error("cannot open " + path.string());
    }
    std::ostringstream contents;
    contents << stream.rdbuf();
    if (!stream.eof() && stream.fail()) {
        throw std::runtime_error("cannot read " + path.string());
    }
    return contents.str();
}

bool fileHasContents(
    const std::filesystem::path& path, std::string_view contents)
{
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
        return false;
    }
    try {
        return readFile(path) == contents;
    } catch (const std::runtime_error&) {
        // Let the normal backup write attempt repair an unreadable file.
        return false;
    }
}

std::uint64_t archiveStamp()
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

// Renames a file that is of no use any more, so that it can still be looked at.
void setAside(const std::filesystem::path& path, const std::string& suffix, const std::string& failure)
{
    static std::atomic_uint64_t sequence = 0;
    const std::filesystem::path archive = path.string() + suffix + '-' + std::to_string(archiveStamp()) +
        '-' + std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
    std::error_code error;
    std::filesystem::rename(path, archive, error);
    if (error) {
        throw std::runtime_error(failure + ' ' + path.string() + ": " + error.message());
    }
}

void archiveCorruptFile(const std::filesystem::path& path)
{
    setAside(path, ".corrupt", "cannot archive corrupt save");
}

void setAsideObsoleteFile(const std::filesystem::path& path, int format)
{
    setAside(path, ".obsolete-format-" + std::to_string(format), "cannot set aside obsolete save");
}

enum class ProfileFileState : std::uint8_t {
    Missing,
    Valid,
    // Written by a newer build.
    Unsupported,
    // Written by an older build than this one can still read.
    Obsolete,
    Invalid,
};

struct ProfileFile {
    ProfileFileState state = ProfileFileState::Missing;
    std::string contents;
    // Only of a valid file.
    std::optional<PlayerProfile> profile;
    // Only of an obsolete file.
    int format = 0;
    std::string error;
};

ProfileFile decodeProfileFile(std::string contents)
{
    ProfileFile file { .contents = std::move(contents) };
    try {
        file.profile = decodePlayerProfile(file.contents);
        file.state = ProfileFileState::Valid;
    } catch (const UnsupportedPlayerProfileFormat& error) {
        file.state = ProfileFileState::Unsupported;
        file.error = error.what();
    } catch (const ObsoletePlayerProfileFormat& error) {
        file.state = ProfileFileState::Obsolete;
        file.format = error.format();
    } catch (const InvalidPlayerProfileData& error) {
        file.state = ProfileFileState::Invalid;
        file.error = error.what();
    }
    return file;
}

ProfileFile readProfileFile(const std::filesystem::path& path)
{
    return std::filesystem::is_regular_file(path) ? decodeProfileFile(readFile(path)) : ProfileFile {};
}

// Whether there is a file. Anything else in its place is an error.
bool fileExists(const std::filesystem::path& path, const std::string& what)
{
    std::error_code error;
    const std::filesystem::file_type type = std::filesystem::status(path, error).type();
    if (type == std::filesystem::file_type::not_found) return false;
    if (error) throw std::system_error(error, "cannot inspect " + what + ' ' + path.string());
    if (type != std::filesystem::file_type::regular) {
        throw std::runtime_error(what + " is not a regular file: " + path.string());
    }
    return true;
}

std::string unsupportedMessage(std::string_view what, const ProfileFile& file)
{
    return std::string(what) + " format is unsupported; the file was preserved: " + file.error;
}

void removeArtifact(const std::filesystem::path& path)
{
    std::error_code error;
    std::filesystem::remove(path, error);
    if (error) {
        throw std::system_error(error, "cannot remove stale save artifact " + path.string());
    }
}

// Finishes a write that was cut short, for a file with its two siblings:
// the temporary one it was written to and the one it displaced. Whether the
// file is another one now.
bool recoverInterruptedWrite(
    std::span<const std::filesystem::path, 3> paths, std::span<ProfileFile, 3> files)
{
    for (const std::filesystem::path& path : paths) (void)fileExists(path, "profile artifact");
    // This build cannot determine whether same-stem artifacts are stale
    // relative to a committed save written by a newer build. Preserve all of
    // them rather than replacing or deleting future-version data.
    if (files[0].state == ProfileFileState::Unsupported) return false;

    // A committed profile is authoritative, and its siblings are stale data
    // from an interrupted write that never reached the live path. Otherwise
    // the temporary file is the newest candidate: it was produced for the
    // attempted replacement and was fully written before the old fallback
    // could have displaced the live file.
    const auto source = std::ranges::find(files, ProfileFileState::Valid, &ProfileFile::state);
    if (source == files.end()) return false;
    const bool recovered = source != files.begin();
    if (recovered) {
        atomicFile::replace(paths[0], paths[static_cast<std::size_t>(source - files.begin())]);
        files[0] = std::move(*source);
        *source = {};
    }
    removeArtifact(paths[1]);
    removeArtifact(paths[2]);
    return recovered;
}

} // namespace

SaveStore::SaveStore(
    std::filesystem::path root,
    const std::string& fileStem,
    ProfileSections sections)
    : root_(std::move(root))
    , primaryPath_(root_ / (fileStem + ".json"))
    , backupPath_(root_ / (fileStem + ".backup.json"))
    , deletionMarkerPath_(root_ / (fileStem + ".deleted"))
    , sections_(sections)
{
}

std::array<std::filesystem::path, 6>
SaveStore::recoverableArtifactPaths() const
{
    return {
        primaryPath_,
        std::filesystem::path(primaryPath_.string() + ".tmp"),
        std::filesystem::path(primaryPath_.string() + ".replace-old"),
        backupPath_,
        std::filesystem::path(backupPath_.string() + ".tmp"),
        std::filesystem::path(backupPath_.string() + ".replace-old"),
    };
}

bool SaveStore::deletionMarked() const
{
    return fileExists(deletionMarkerPath_, "deletion marker");
}

std::string SaveStore::removeRecoverableArtifacts() const
{
    std::string failures;
    for (const std::filesystem::path& path : recoverableArtifactPaths()) {
        std::error_code error;
        (void)std::filesystem::remove(path, error);
        if (!error) {
            continue;
        }
        if (!failures.empty()) {
            failures += "; ";
        }
        failures += "could not delete " + path.filename().string() + ": " +
            error.message();
    }
    return failures;
}

std::filesystem::path SaveStore::preferencePath(
    std::string_view organization,
    std::string_view application)
{
    const std::string organizationText(organization);
    const std::string applicationText(application);
    char* path = SDL_GetPrefPath(organizationText.c_str(), applicationText.c_str());
    if (path == nullptr || *path == '\0') {
        SDL_free(path);
        throw std::runtime_error("SDL_GetPrefPath failed: preference directory is unavailable");
    }
    const std::filesystem::path result(path);
    SDL_free(path);
    return result;
}

SaveStore::LoadResult SaveStore::load()
{
    lastSavedProfile_.reset();
    validatedPrimary_.reset();
    LoadResult result;
    try {
        std::filesystem::create_directories(root_);
        result = loadFiles();
    } catch (const std::exception& error) {
        result = {
            .profile = {},
            .disposition = LoadDisposition::StorageUnavailable,
            .message = "Player profile storage unavailable: " + std::string(error.what()),
        };
    }
    status_ = result.message;
    return result;
}

SaveStore::LoadResult SaveStore::loadFiles()
{
    using enum LoadDisposition;
    if (deletionMarked()) {
        const std::string cleanupFailure = removeRecoverableArtifacts();
        return { {}, CreatedDefault,
            cleanupFailure.empty()
                ? "Save slot was deleted; starting fresh."
                : "Save slot was deleted; artifact cleanup remains pending: " + cleanupFailure };
    }

    const std::array<std::filesystem::path, 6> paths = recoverableArtifactPaths();
    std::array<ProfileFile, 6> files;
    // Saves from an older build are not migrated. Move them out of the way
    // first, so that everything below sees only current-format files.
    int obsoleteFormat = 0;
    for (std::size_t i = 0; i < files.size(); ++i) {
        files[i] = readProfileFile(paths[i]);
        if (files[i].state != ProfileFileState::Obsolete) continue;
        setAsideObsoleteFile(paths[i], files[i].format);
        obsoleteFormat = std::max(obsoleteFormat, files[i].format);
        files[i] = {};
    }
    ProfileFile& primary = files[0];
    ProfileFile& backup = files[3];
    if (primary.state == ProfileFileState::Unsupported) {
        return { {}, UnsupportedFormat, unsupportedMessage("Player profile", primary) };
    }
    if (primary.state == ProfileFileState::Valid) validatedPrimary_ = primary.contents;

    bool recovered = false;
    try {
        recovered = recoverInterruptedWrite(std::span(paths).first<3>(), std::span(files).first<3>());
        recovered |= recoverInterruptedWrite(std::span(paths).last<3>(), std::span(files).last<3>());
    } catch (const std::exception& error) {
        // Usable progress must remain available even though persistence needs
        // attention. Recovery may have found some and failed while promoting
        // it, so return the best there is and leave every artifact for retry.
        const auto usable = std::ranges::find(files, ProfileFileState::Valid, &ProfileFile::state);
        if (usable == files.end()) throw;
        return { std::move(*usable->profile), LoadedWithPersistenceError,
            "Loaded player profile, but save artifact maintenance failed: " + std::string(error.what()) };
    }

    if (primary.state == ProfileFileState::Valid) {
        validatedPrimary_ = std::move(primary.contents);
        return { std::move(*primary.profile), recovered ? RecoveredInterruptedWrite : Loaded,
            recovered ? "Recovered interrupted player profile write." : "Loaded player profile." };
    }
    if (primary.state == ProfileFileState::Invalid) archiveCorruptFile(primaryPath_);

    if (backup.state == ProfileFileState::Unsupported) {
        return { {}, UnsupportedFormat, unsupportedMessage("Player profile backup", backup) };
    }
    if (backup.state == ProfileFileState::Invalid) archiveCorruptFile(backupPath_);
    if (backup.state == ProfileFileState::Valid) {
        try {
            writePrimary(*backup.profile, false);
        } catch (const std::exception& error) {
            return { std::move(*backup.profile), LoadedWithPersistenceError,
                "Recovered player profile from backup in memory, but primary repair failed: " +
                    std::string(error.what()) };
        }
        return { std::move(*backup.profile), RecoveredBackup, "Recovered player profile from backup." };
    }

    // Also counts what an earlier load archived.
    const bool resetCorrupt = std::ranges::any_of(
        std::filesystem::directory_iterator(root_), [&](const std::filesystem::directory_entry& entry) {
            const std::string name = entry.path().filename().string();
            return name.starts_with(primaryPath_.filename().string() + ".corrupt-") ||
                name.starts_with(backupPath_.filename().string() + ".corrupt-");
        });
    if (resetCorrupt) {
        // There was a save; archive-and-replace is recovery, so a valid
        // default file takes its place for diagnosis.
        const PlayerProfile profile;
        writePrimary(profile, false);
        return { profile, ResetCorrupt, "Corrupt player saves were archived; defaults were restored." };
    }
    // A fresh start writes nothing: no file exists until the player actually
    // begins a game or changes a setting.
    if (obsoleteFormat > 0) {
        return { {}, SetAsideObsolete,
            "Player profile from an older build (format " + std::to_string(obsoleteFormat) +
                ") was set aside; starting fresh." };
    }
    return { {}, CreatedDefault, "No player profile found; starting fresh." };
}

SaveStore::InspectionResult SaveStore::inspect() const
{
    using enum InspectionDisposition;
    try {
        if (deletionMarked()) return { {}, Missing, "Save slot was deleted." };

        bool found = false;
        std::optional<std::string> corruption;
        for (const std::filesystem::path* path : { &primaryPath_, &backupPath_ }) {
            const bool isBackup = path == &backupPath_;
            const std::string what = isBackup ? "Player profile backup" : "Player profile";
            if (!std::filesystem::exists(*path)) continue;
            if (!std::filesystem::is_regular_file(*path)) {
                return { {}, StorageUnavailable, what + " path is not a regular file." };
            }
            found = true;
            ProfileFile file = readProfileFile(*path);
            if (file.state == ProfileFileState::Valid) {
                return { std::move(file.profile), isBackup ? BackupValid : PrimaryValid,
                    isBackup ? "Player profile can be recovered from backup." : "Player profile is ready." };
            }
            if (file.state == ProfileFileState::Unsupported) {
                return { {}, UnsupportedFormat, unsupportedMessage(what, file) };
            }
            if (file.state == ProfileFileState::Invalid && !corruption) corruption = std::move(file.error);
        }
        if (corruption) return { {}, Corrupt, "Player profile is corrupt: " + *corruption };
        return { {}, Missing,
            found ? "Player profile is from an older build and will be set aside." : "No player profile found." };
    } catch (const std::exception& error) {
        return { {}, StorageUnavailable, "Player profile storage unavailable: " + std::string(error.what()) };
    }
}

bool SaveStore::save(const PlayerProfile& profile)
{
    try {
        std::filesystem::create_directories(root_);
        const bool replacingDeletedSlot = deletionMarked();
        if (replacingDeletedSlot) {
            const std::string cleanupFailure = removeRecoverableArtifacts();
            if (!cleanupFailure.empty()) {
                throw std::runtime_error(
                    "cannot replace deleted save slot: " + cleanupFailure);
            }
        }
        writePrimary(profile, !replacingDeletedSlot);
        if (replacingDeletedSlot) {
            removeArtifact(deletionMarkerPath_);
        }
        status_ = "Saved player profile.";
        return true;
    } catch (const std::exception& error) {
        // Replacement can install bytes and then fail to synchronize them.
        // A retry must go through the atomic writes even when the bytes match.
        lastSavedProfile_.reset();
        validatedPrimary_.reset();
        status_ = "Player profile save failed: " + std::string(error.what());
        return false;
    }
}

SaveStore::DeleteResult SaveStore::deleteProfile()
{
    try {
        std::filesystem::create_directories(root_);
        // The durable marker is the deletion commit point. It remains until a
        // later successful save creates a new slot, so an interrupted cleanup
        // can never make an old temporary or displaced file recoverable.
        if (!deletionMarked()) {
            atomicFile::write(deletionMarkerPath_, "deleted\n");
        }
        lastSavedProfile_.reset();
        validatedPrimary_.reset();
        const std::string cleanupFailure = removeRecoverableArtifacts();
        return {
            .succeeded = true,
            .cleanupPending = !cleanupFailure.empty(),
            .message = cleanupFailure.empty()
                ? std::string {}
                : "save slot was deleted, but cleanup remains pending: " +
                    cleanupFailure,
        };
    } catch (const std::exception& error) {
        return {
            .message = "could not commit save-slot deletion: " +
                std::string(error.what()),
        };
    }
}

void SaveStore::writePrimary(const PlayerProfile& profile, bool updateBackup)
{
    const bool reuseSerialization =
        lastSavedProfile_ && *lastSavedProfile_ == profile;
    std::string serialized;
    std::optional<PlayerProfile> profileToCache;
    if (!reuseSerialization) {
        serialized = profile.serialize(sections_);
        profileToCache = profile;
    }
    const std::string& contents = reuseSerialization ? *validatedPrimary_ : serialized;

    bool primaryIsCurrent = false;
    if (updateBackup && std::filesystem::is_regular_file(primaryPath_)) {
        const std::string previous = readFile(primaryPath_);
        const bool sameContents = previous == contents;
        primaryIsCurrent = sameContents && validatedPrimary_ == contents;
        ProfileFile unknown;
        if (!sameContents && validatedPrimary_ != previous) unknown = decodeProfileFile(previous);
        if (unknown.state == ProfileFileState::Unsupported || unknown.state == ProfileFileState::Invalid) {
            throw std::runtime_error(unknown.error);
        }
        if (unknown.state == ProfileFileState::Obsolete) {
            // Never back up a file this build cannot read.
            setAsideObsoleteFile(primaryPath_, unknown.format);
        } else if (!primaryIsCurrent || !fileHasContents(backupPath_, previous)) {
            atomicFile::write(backupPath_, previous);
        }
    }
    if (!primaryIsCurrent) {
        atomicFile::write(primaryPath_, contents);
    }
    if (!reuseSerialization) {
        validatedPrimary_ = std::move(serialized);
        lastSavedProfile_ = std::move(profileToCache);
    }
}

} // namespace sokoban
