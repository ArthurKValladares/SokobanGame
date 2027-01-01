#pragma once

#include "engine/EntityId.hpp"
#include "engine/Math.hpp"

#include <cstdint>
#include <optional>

namespace sokoban {

// What the world does back when something is done to it. None of it is a
// rule: a cue changes nothing a move can depend on, only what is drawn.
enum class GameplayFeedback : uint8_t {
    // A stone leaves its spot under a push or a pull, and grinds the ground.
    PushOff,
    // A unit that dropped comes down on ground.
    Landing,
    // A hero walked into something that will not move.
    Bump,
    // A walking hero puts a foot down on ground. No action schedules this
    // one: it is found in the frame being drawn, by `FootfallTracker`, on the
    // frame the foot as drawn comes down.
    Footstep,
    // A hero disappears or appears at the endpoint of a longer step.
    Teleport,
    // A teleport's destination rejects the hero before it leaves its cell.
    TeleportBlocked,
    // Yellow power shattered the stone blocking an ordinary walking attempt.
    StoneBreak,
    // A Witch changes places with something. Each of the two leaves, trails
    // light along its way and arrives.
    SwapLeave,
    SwapTrail,
    SwapArrive,
};

// Transient, action-local timing, exactly as GameplaySoundCue: neither cues
// nor their delivery state enter undo history or checkpoints, so loading and
// rewinding cannot replay an effect. A footstep has no timing at all and is
// used on the frame it is found.
struct GameplayFeedbackCue {
    GameplayFeedback kind = GameplayFeedback::PushOff;
    // Where it happens, in world units, on the surface the unit stands on.
    // A footstep's is where the foot bone is as the hero is drawn.
    Vec3 position {};
    // The unit's heading along the ground, of unit length. Zero for a unit
    // that came straight down.
    Vec2 direction {};
    // The way out from under what raised the dust, of unit length. A
    // footstep's is to the foot's own side, away from the hero's other
    // foot: the dust leaves from under that edge of the shoe. Zero for
    // dust with no side to it.
    Vec2 outward {};
    // 0..1, how hard: a landing's grows with the drop and the weight.
    float strength = 1.0f;
    float triggerSeconds = 0.0f;
    bool emitted = false;
    std::optional<EntityTarget> entity;
    // Teleport effects inherit the light that supplied the longer step.
    Vec3 color { 1.0f, 1.0f, 1.0f };

    bool operator==(const GameplayFeedbackCue&) const = default;
};

} // namespace sokoban
