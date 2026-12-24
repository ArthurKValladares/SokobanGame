#pragma once

#include "engine/ActionLegs.hpp"
#include "engine/GameplaySound.hpp"

#include <span>
#include <vector>

namespace sokoban {

// World mechanism edges and travel contacts, timed against the same physical
// leg boundaries and motion tracks as their presentation.
void appendMechanismSoundCues(std::vector<GameplaySoundCue>& cues,
    const Puzzle& puzzle, const ActionPlan& action, std::span<const ActionLeg> legs);

} // namespace sokoban
