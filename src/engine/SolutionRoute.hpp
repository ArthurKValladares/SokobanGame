#pragma once

#include "engine/GameplayLoop.hpp"
#include "engine/PuzzleId.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

inline constexpr std::size_t solutionRouteMaximumPuzzles = 256;
inline constexpr std::size_t solutionRouteMaximumFrames = 216'000;
inline constexpr std::size_t solutionRouteMaximumNameBytes = 128;
inline constexpr std::size_t solutionRouteMaximumSlugBytes = 64;
inline constexpr std::string_view solutionRoutePlaybackPolicy = "solution_frames_v1";

struct SolutionRoute {
    std::string name;
    std::vector<PuzzleId> puzzles;
    uint32_t randomSeed = 0x534f4b4fU;

    bool operator==(const SolutionRoute&) const = default;
};

struct SolutionRouteSource {
    PuzzleId location;
    std::filesystem::path solutionFile;
    std::string label;
    std::size_t inputs = 0;
    std::string error;

    [[nodiscard]] bool available() const { return error.empty(); }
};

struct SolutionRouteDocument {
    std::filesystem::path file;
    std::optional<SolutionRoute> route;
    std::string error;
};

// Only ASCII letters, digits, '-' and '_', beginning with a letter or digit.
[[nodiscard]] bool validSolutionRouteSlug(std::string_view slug) noexcept;
[[nodiscard]] std::string serializeSolutionRoute(const SolutionRoute& route);
[[nodiscard]] SolutionRoute parseSolutionRoute(std::string_view text);
[[nodiscard]] SolutionRoute loadSolutionRoute(const std::filesystem::path& file);
// Managed filenames are <slug>.json. Save As can forbid replacing an existing
// file; editing uses atomic replacement. Linked/non-regular targets are rejected.
[[nodiscard]] std::filesystem::path saveSolutionRoute(const std::filesystem::path& directory,
    std::string_view slug, const SolutionRoute& route, bool overwrite = true);
void removeSolutionRoute(const std::filesystem::path& directory, std::string_view slug);
[[nodiscard]] std::vector<SolutionRouteDocument> listSolutionRoutes(const std::filesystem::path& directory);
// One row per catalog puzzle, including an explanation for missing, stale or
// invalid solutions. Reads existing files and never reconciles or changes them.
[[nodiscard]] std::vector<SolutionRouteSource> scanSolutionRouteSources(
    const std::filesystem::path& campaignRoot, const std::filesystem::path& solutionsRoot,
    const AnimationCatalog* animations = nullptr);

struct SolutionRouteFrame {
    GameplayLoop::InputFrame input;
    // Simulation time passed to GameplayLoop when the solution was recorded.
    float elapsedSeconds = 0.0f;
    std::string stateFingerprint;
};

struct SolutionRouteSegment {
    PuzzleId location;
    bool playingDraft = true;
    std::string solutionFingerprint;
    std::vector<SolutionRouteFrame> frames;
};

struct SolutionRoutePlan {
    SolutionRoute route;
    std::string fingerprint;
    std::string solutionsFingerprint;
    std::string contentFingerprint;
    std::string expectedFinalAggregate;
    std::vector<SolutionRouteSegment> segments;
    std::size_t frameCount = 0;
};

// The part of a state fingerprint that recorded gameplay routes share: the
// lectern being read and the actions still running.
void writeActionsInFlight(std::ostream& state, const GameplaySession& session);
// Both compiler and renderer call this after GameplayLoop::update. Includes
// committed/projected state and scheduler clocks, rather than only final cells.
[[nodiscard]] std::string solutionRouteStateFingerprint(const GameplaySession& session);
// Validates all selected recordings and compiles their actual GameplayLoop
// frames. A missing, stale, divergent or excessive segment fails the whole plan.
// Every runtime segment starts with a fresh session/presentation at authored
// state and the supplied animation catalog; campaign completion is handled by
// the caller only after the segment's final verified frame.
[[nodiscard]] SolutionRoutePlan compileSolutionRoute(const SolutionRoute& route,
    const std::filesystem::path& campaignRoot, const std::filesystem::path& solutionsRoot,
    const AnimationCatalog* animations = nullptr);

} // namespace sokoban
