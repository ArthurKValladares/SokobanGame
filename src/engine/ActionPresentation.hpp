#pragma once

#include "engine/AnimationUse.hpp"
#include "engine/BeamColor.hpp"
#include "engine/EntityId.hpp"
#include "engine/Math.hpp"

#include <array>
#include <optional>
#include <vector>

namespace sokoban {

struct ActionMotionTrack {
    EntityTarget target;
    Vec3 from {};
    Vec3 to {};
    float startSeconds = 0.0f;
    float durationSeconds = 0.0f;
    // Vertical parabola above the straight path, sampled identically by undo.
    float arcHeight = 0.0f;
    // An instantaneous jump at the track's midpoint. Its duration retains
    // the action's cadence; no point between the endpoints is rendered.
    bool teleport = false;
    // Absent on older orange-step timelines; retained for colored effects.
    std::optional<BeamColor> teleportBeam;
    // One of the two that a Witch has change places, or carried by one. Older
    // recordings do not say so, and show no magic.
    bool swap = false;

    bool operator==(const ActionMotionTrack& other) const
    {
        return target == other.target &&
            from.x == other.from.x && from.y == other.from.y && from.z == other.from.z &&
            to.x == other.to.x && to.y == other.to.y && to.z == other.to.z &&
            startSeconds == other.startSeconds &&
            durationSeconds == other.durationSeconds && arcHeight == other.arcHeight &&
            teleport == other.teleport && teleportBeam == other.teleportBeam && swap == other.swap;
    }
};

// One resolved clip on an actor's action-local animation track. Dependencies
// and authored timeline events have already been reduced to startSeconds, so
// playback and undo only sample immutable data.
struct ActionAnimationSegment {
    AnimationUse use = AnimationUse::PlayerIdle;
    AnimationUse completionUse = AnimationUse::PlayerIdle;
    std::optional<AnimationUse> fallbackUse;
    float startSeconds = 0.0f;
    float durationSeconds = 0.0f;
    float clipStartSeconds = 0.0f;
    // How much faster than normal the clip plays, as a running hero's does.
    float clipSpeedup = 0.0f;
    bool loops = false;

    // Where the clip is this long after the segment starts.
    [[nodiscard]] float clipTimeAfter(float seconds) const
    {
        return clipStartSeconds + seconds * (1.0f + clipSpeedup);
    }

    bool operator==(const ActionAnimationSegment&) const = default;
};

struct ActionAnimationTrack {
    EntityTarget target;
    AnimationUse initialUse = AnimationUse::PlayerIdle;
    float initialClipTimeSeconds = 0.0f;
    std::vector<ActionAnimationSegment> segments;

    bool operator==(const ActionAnimationTrack&) const = default;
};

// Normalized mechanical travel of one surface control: up/off is zero and
// down/on is one. A button pulse has separate press and release tracks.
struct ActionControlTrack {
    GridPosition3 cell {};
    float from = 0.0f;
    float to = 0.0f;
    float startSeconds = 0.0f;
    float durationSeconds = 0.0f;

    bool operator==(const ActionControlTrack&) const = default;
};

// A mirror puts the target down on its side or on its head, from which it gets up.
struct ActionOverturnTrack {
    EntityTarget target;
    // The images of the x, y and z axes in the mirrors.
    std::array<GridPosition3, 3> axes {};
    float startSeconds = 0.0f;

    bool operator==(const ActionOverturnTrack&) const = default;
};

// Recorded with a gameplay action. Forward playback and undo both seek this
// exact transaction; reversing an action never reconstructs mechanic-specific
// animation ordering from state snapshots.
struct ActionPresentationTimeline {
    float durationSeconds = 0.0f;
    std::vector<ActionMotionTrack> motions;
    std::vector<ActionAnimationTrack> animations;
    std::vector<ActionControlTrack> controls;
    std::vector<ActionOverturnTrack> overturned;

    [[nodiscard]] bool empty() const
    {
        return durationSeconds <= 0.0f && motions.empty() && animations.empty() &&
            controls.empty();
    }

    bool operator==(const ActionPresentationTimeline&) const = default;
};

} // namespace sokoban
