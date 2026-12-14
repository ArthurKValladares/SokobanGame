#pragma once

#include "engine/GameplaySession.hpp"
#include "engine/PuzzleId.hpp"
#include "engine/PuzzleSelectorState.hpp"
#include "engine/SettingsTypes.hpp"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

inline constexpr int currentPlayerProfileFormat = 44;
// The oldest format the reader still migrates. Anything older is obsolete:
// SaveStore renames it aside and the player starts fresh.
inline constexpr int oldestReadablePlayerProfileFormat = 41;

// Which top-level sections serialize() writes. Save-slot files carry only
// progress and the shared settings file only settings; both sections are
// optional on read (missing sections decode as defaults).
enum class ProfileSections : uint8_t {
    All,
    ProgressOnly,
    SettingsOnly,
};

struct PlayerProfile {
    enum class WorldContext : uint8_t {
        Overworld,
        Puzzle,
    };

    struct PuzzleProgress {
        PuzzleId puzzle {};
        bool completed = false;
        std::optional<int> bestMoves;
        std::optional<double> bestTimeSeconds;

        bool operator==(const PuzzleProgress&) const = default;
    };

    using AudioSettings = UserSettings::Audio;
    struct ActivePuzzle {
        PuzzleId puzzle {};
        double elapsedSeconds = 0.0;
        GameplaySession::Snapshot session;

        bool operator==(const ActivePuzzle&) const = default;
    };

    struct OverworldCheckpoint {
        // Zero is reserved for the transitional legacy single-overworld
        // runtime. A composed OverworldMap supplies its non-zero fingerprint.
        uint64_t topologyFingerprint = 0;
        // Stable positive OverworldScreenId. Kept as a fixed-width primitive
        // here so the save schema does not depend on editor/map headers.
        uint32_t activeScreen = 0;
        GameplaySession::Snapshot session;

        bool operator==(const OverworldCheckpoint&) const = default;
    };

    struct OverworldDiscovery {
        // Discovery belongs to one exact topology. A changed layout starts a
        // fresh fog map instead of applying stale stable IDs to new content.
        uint64_t topologyFingerprint = 0;
        std::vector<uint32_t> screens;

        bool operator==(const OverworldDiscovery&) const = default;
    };

    PuzzleId currentPuzzle {};
    std::vector<PuzzleProgress> puzzles;
    std::optional<ActivePuzzle> activePuzzle;
    std::optional<OverworldCheckpoint> overworldCheckpoint;
    OverworldDiscovery overworldDiscovery;
    WorldContext worldContext = WorldContext::Overworld;
    UserSettings settings;

    void normalize();
    void setCurrentPuzzle(PuzzleId puzzle);
    // Clears campaign progress while keeping shared settings.
    void resetProgress();
    // True when the profile carries no progress at all (fresh or reset).
    [[nodiscard]] bool progressEmpty() const;
    // A copy with default progress and this profile's settings; the shared
    // settings file stores exactly this shape.
    [[nodiscard]] PlayerProfile settingsOnly() const;
    // Adopts the settings sections of `other`, keeping this progress.
    void adoptSettingsFrom(const PlayerProfile& other);
    void recordPuzzleCompletion(
        PuzzleId puzzle,
        int moves,
        std::optional<double> completionTimeSeconds);

    [[nodiscard]] const PuzzleProgress* progressForPuzzle(
        PuzzleId puzzle) const;
    [[nodiscard]] bool puzzleCompleted(PuzzleId puzzle) const;
    [[nodiscard]] PuzzleSelectorStatus selectorStatus(
        PuzzleId puzzle) const;
    [[nodiscard]] std::string serialize(
        ProfileSections sections = ProfileSections::All) const;
    // Applies the current-format reader's semantic checks before producing
    // the bytes that SaveStore can install.
    [[nodiscard]] std::string serializeForSave(ProfileSections sections) const;

    bool operator==(const PlayerProfile&) const = default;

private:
    [[nodiscard]] std::string serialize(ProfileSections sections, bool validate) const;
};

struct DecodedPlayerProfile {
    PlayerProfile profile;
};

class InvalidPlayerProfileData final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class UnsupportedPlayerProfileFormat final : public std::runtime_error {
public:
    explicit UnsupportedPlayerProfileFormat(int format);

    [[nodiscard]] int format() const noexcept { return format_; }

private:
    int format_ = 0;
};

// A document from before the supported save formats.
class ObsoletePlayerProfileFormat final : public std::runtime_error {
public:
    explicit ObsoletePlayerProfileFormat(int format);

    [[nodiscard]] int format() const noexcept { return format_; }

private:
    int format_ = 0;
};

// Reads current saves and migrates formats 41 through 43. Throws ObsoletePlayerProfileFormat for older saves,
// UnsupportedPlayerProfileFormat for a newer (or nonsensical)
// one, and InvalidPlayerProfileData for malformed or semantically invalid
// data.
[[nodiscard]] DecodedPlayerProfile decodePlayerProfile(std::string_view text);

} // namespace sokoban
