#pragma once

#include "engine/ActionPresentation.hpp"
#include "engine/Rules.hpp"

#include <span>
#include <vector>

// Reading the motion tracks an action recorded. The board, its sounds and its
// effects all sample the same tracks, so what is heard and what is seen agree
// on where a unit is.
namespace sokoban {

// Lengths and times below this are none at all.
inline constexpr float trackEpsilon = 0.0001f;

// The middle of a tile's floor, from its corner.
inline constexpr Vec3 tileCentre { 0.5f, 0.5f, 0.0f };

// A unit travels one axis at a time: up first, then along x, then y, then down.
[[nodiscard]] Vec3 interpolateGridMotion(
    Vec3 from, Vec3 to, float elapsedSeconds, float secondsPerTile);

// Where a track has its unit at `time`. It waits at the start and stays at
// the end.
[[nodiscard]] Vec3 positionOnTrack(const ActionMotionTrack& track, float time);

[[nodiscard]] inline float endOf(const ActionMotionTrack& track)
{
    return track.startSeconds + track.durationSeconds;
}

// Whether something else on the board carried the unit along this track. A
// rider's track is its carrier's, moved over: the same times and the same
// travel. That is what tells being carried down from dropping.
[[nodiscard]] bool carried(
    const ActionMotionTrack& track, std::span<const ActionMotionTrack> motions);

// The middle of a cell's edge, where a unit goes into a portal or comes out.
[[nodiscard]] Vec3 portalMouth(GridPosition3 cell, GridPosition edge);
[[nodiscard]] Vec3 portalEntry(const rules::PortalTransit& transit);
[[nodiscard]] Vec3 portalExit(const Puzzle& puzzle, const rules::PortalTransit& transit);

// Which of the tracks that `belongs` accepts shows at `time`. An entity can
// have several, one per leg of a chained slide, and only the one it is on may
// be applied: the last that has begun or, before any has, the first to come.
// Of two that begin together that is the longer one.
template <typename Track, typename Belongs>
[[nodiscard]] const Track* trackAt(
    const std::vector<Track>& tracks, float time, Belongs belongs)
{
    const Track* chosen = nullptr;
    for (const Track& track : tracks) {
        if (!belongs(track)) continue;
        if (chosen == nullptr) {
            chosen = &track;
            continue;
        }
        const bool begun = track.startSeconds <= time;
        const bool chosenBegun = chosen->startSeconds <= time;
        const bool better = track.startSeconds == chosen->startSeconds
            ? track.durationSeconds > chosen->durationSeconds
            : begun ? !chosenBegun || track.startSeconds > chosen->startSeconds
                    : !chosenBegun && track.startSeconds < chosen->startSeconds;
        if (better) chosen = &track;
    }
    return chosen;
}

} // namespace sokoban
