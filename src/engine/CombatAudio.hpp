#pragma once

#include "engine/ActionLegs.hpp"
#include "engine/GameplaySound.hpp"

#include <span>
#include <vector>

namespace sokoban {

class AnimationCatalog;

// Adds transient combat cues to an already resolved presentation timeline.
// Turret firing is delivered from the rules' separate shot events; drowning
// and ordinary landing contacts belong to physical audio.
void appendCombatSoundCues(
    std::vector<GameplaySoundCue>& into,
    const Puzzle& puzzle,
    const ActionPlan& action,
    std::span<const ActionLeg> legs,
    const AnimationCatalog* catalog = nullptr,
    std::span<const plans::TurretShotCue> shots = {});

} // namespace sokoban
