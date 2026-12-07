#pragma once

#include "engine/AnimationCatalog.hpp"
#include "engine/EntityId.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/Level.hpp"
#include "engine/LevelLocation.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Recorded puzzle solutions and their replay.
//
// A recording replays one screen through the gameplay loop with its captured
// frame durations and controls, and checks when and how the screen was won.
//
// Solutions live in `solutions/` at the repository root rather than beside
// the screen, because level directories only admit screen and metadata files.
// A solution names the gameplay content it was recorded against by digest,
// so renumbering screens keeps it attached and editing a screen detaches it.
namespace sokoban::solution {

struct TimedFrame {
    GameplayLoop::InputFrame input;
    float elapsedSeconds = 0.0f;

    bool operator==(const TimedFrame&) const = default;
};

struct TimedRun {
    std::vector<TimedFrame> frames;
    std::size_t inputCount = 0;
    GameState finalState;
    EntityId activeHeroController = invalidEntityId;
    bool automaticMotionPaused = false;
    // Draft play finishes the entire winning frame.
    // Campaign play ends the frame at the winning commit.
    bool playingDraft = true;

    bool operator==(const TimedRun&) const = default;
};

struct Solution {
    std::uint64_t levelDigest = 0;
    // Where it was recorded, for people reading the file. Lookup uses the
    // digest.
    std::string recordedFor;
    TimedRun run;

    bool operator==(const Solution&) const = default;
};

// Digest of what gameplay depends on: layers, water layer, character and,
// when present, gate/rotator/lock links, elevator links and stops, minecart
// links and direction, object/portal groups and plates authored beneath units.
// Decorations and selectors do not affect a solution and are left out.
[[nodiscard]] std::uint64_t levelDigest(const Level::Definition& definition);
// Complete mechanical state, including the selected controller and ambient
// motion policy, using the same canonical fields as the recording.
[[nodiscard]] std::uint64_t stateDigest(const GameState& state,
    EntityId activeHeroController, bool automaticMotionPaused);
[[nodiscard]] std::string digestText(std::uint64_t digest);

[[nodiscard]] std::string serialize(const Solution& solution);
// Throws std::runtime_error naming the line on malformed input.
[[nodiscard]] Solution parse(std::string_view text);

// `solutions/level<L>-screen<S>.solution` style name for a new recording.
[[nodiscard]] std::string fileNameFor(LevelLocation location);

struct Recording {
    bool solved = false;
    Solution solution;
    std::string error;
};

// Replays the controls and simulation deltas from the authored start through
// the first winning frame, including inputs during concurrent board motion.
[[nodiscard]] Recording recordTimed(
    const Level& level,
    const Level::Definition& definition,
    std::span<const TimedFrame> frames,
    std::string recordedFor,
    const AnimationCatalog* animations = nullptr,
    bool playingDraft = true);

// Timing of some actions depends on the authored animation catalog. Headless
// fixtures without an assets directory use default presentation timings.
[[nodiscard]] std::optional<AnimationCatalog> loadReplayAnimationCatalog(
    const std::filesystem::path& assetsRoot);

struct ReplayReport {
    bool passed = false;
    // One readable sentence: where replay first diverged, or that it passed.
    std::string message;
};

[[nodiscard]] ReplayReport replay(const Level& level, const Solution& solution,
    const AnimationCatalog* animations = nullptr);

} // namespace sokoban::solution
