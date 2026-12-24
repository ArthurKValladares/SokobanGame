#pragma once

#include "engine/EvidenceScenarios.hpp"
#include "engine/InputRouter.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

inline constexpr std::size_t gameplayRouteMaximumFrames = 216'000;
inline constexpr std::size_t gameplayRouteMaximumProfileBytes = 16 * 1024 * 1024;
inline constexpr std::size_t gameplayRouteMaximumFileBytes = 64 * 1024 * 1024;
inline constexpr uint32_t gameplayRouteGameplayMask = (1U << 15U) - 1U;
inline constexpr uint32_t gameplayRouteViewMask = 7U;

struct GameplayRouteInput {
    // In order: up pressed/down, down pressed/down, left pressed/down,
    // right pressed/down, undo pressed/down, restart, cycle, interact, dismiss,
    // handle gem. Append new controls to preserve earlier route bits.
    uint32_t gameplay = 0;
    // Held top-down view, overworld map, selector preview, in that order.
    uint32_t views = 0;

    bool operator==(const GameplayRouteInput&) const = default;
};

[[nodiscard]] GameplayRouteInput packGameplayRouteInput(const InputRouter::Frame& input);
// Rejects unknown bits. This deliberately reconstructs only the documented
// gameplay/view surface: shell, pointer, Maker and editor inputs remain empty.
[[nodiscard]] InputRouter::Frame unpackGameplayRouteInput(GameplayRouteInput input);

// Presses the scripted keys held on a frame counted from zero, as if the
// player had. A key is newly pressed on its move's first frame.
void pressScriptedKeys(std::span<const EvidenceMove> moves, uint64_t frame, GameplayLoop::InputFrame& keys);

struct GameplayRouteFrame {
    // Recorded wall-clock simulation delta BEFORE simulation-speed scaling.
    // The route preserves the exact float stream, including zero-time frames.
    float wallSeconds = 0.0f;
    GameplayRouteInput input;
    std::string stateFingerprint;
};

struct GameplayRoute {
    std::string initialProfile;
    std::string contentFingerprint;
    std::string initialStateFingerprint;
    std::string settingsFingerprint;
    uint32_t randomSeed = 0;
    std::vector<GameplayRouteFrame> frames;
};

// Strict version-1 JSON: duplicate/unknown fields, invalid profile data,
// unsupported input bits, nonfinite/out-of-range deltas, count/checksum
// mismatches and empty/oversized routes throw. All fingerprints are FNV-1a-64,
// lower-case, sixteen hex characters. They detect changes, not adversaries.
[[nodiscard]] std::string serializeGameplayRoute(const GameplayRoute& route);
[[nodiscard]] GameplayRoute parseGameplayRoute(std::string_view text);
[[nodiscard]] GameplayRoute loadGameplayRoute(const std::filesystem::path& path);
// Publishes one complete file atomically and refuses an existing destination.
void writeGameplayRoute(const std::filesystem::path& path, const GameplayRoute& route);
[[nodiscard]] std::string gameplayRouteFingerprint(const GameplayRoute& route);
[[nodiscard]] std::string gameplayRouteTextFingerprint(std::string_view text);

// Fingerprints actual bytes and sorted relative paths of manifest.json,
// animation_catalog.json and every campaign/**/*.scr / campaign/**/*.json.
// Shader/model/texture payloads are deliberately excluded so their optimization
// can reuse the same route. This is a gameplay/authoring identity, not a claim
// that every visual asset is identical. Missing required inputs throw.
[[nodiscard]] std::string gameplayRouteContentFingerprint(const std::filesystem::path& assetRoot);

} // namespace sokoban
