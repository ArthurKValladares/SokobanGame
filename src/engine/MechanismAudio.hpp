#pragma once

#include "engine/ActionPlan.hpp"
#include "engine/GameplaySound.hpp"

#include <span>
#include <vector>

namespace sokoban {

// World mechanism edges and travel contacts, timed against the same physical
// leg boundaries and motion tracks as their presentation.
void appendMechanismSoundCues(
    std::vector<GameplaySoundCue>& cues,
    const Puzzle& puzzle,
    const ActionPlan& action,
    const std::vector<GameState>& legs,
    float mechanicalDurationSeconds,
    float activationStepSeconds = config::stepDurationSeconds,
    std::span<const plans::PlannedAction::PistonCue> pistonChanges = {});

} // namespace sokoban
