#pragma once

#include "engine/Math.hpp"

#include <cstdint>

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
    // A walking hero puts a foot down on ground.
    Footstep,
};

// Transient, action-local timing, exactly as GameplaySoundCue: neither cues
// nor their delivery state enter undo history or checkpoints, so loading and
// rewinding cannot replay an effect.
struct GameplayFeedbackCue {
    GameplayFeedback kind = GameplayFeedback::PushOff;
    // Where it happens, in world units, on the surface the unit stands on.
    // A footstep's is where the foot comes down: ahead of the hero as it
    // faces, and to that foot's side.
    Vec3 position {};
    // The unit's heading along the ground, of unit length. Zero for a unit
    // that came straight down.
    Vec2 direction {};
    // The way out from under what raised the dust, of unit length. A
    // footstep's is to the foot's own side, away from the hero's other
    // foot: the dust leaves from under that edge of the shoe. Zero for
    // dust with no side to it.
    Vec2 outward {};
    // How fast what raises the dust is travelling over the ground when it
    // does, in tiles a second. A cue is taken on the first frame after its
    // moment, and by then a running hero is some way past where it was: the
    // session moves the cue on by that much as it hands it over, so the dust
    // is first drawn where the foot is drawn, not where it was.
    Vec2 velocity {};
    // 0..1, how hard: a landing's grows with the drop and the weight.
    float strength = 1.0f;
    float triggerSeconds = 0.0f;
    bool emitted = false;

    bool operator==(const GameplayFeedbackCue&) const = default;
};

} // namespace sokoban
