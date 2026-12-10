#pragma once

#include "engine/ActionPlan.hpp"
#include "engine/GameplaySound.hpp"

#include <vector>

namespace sokoban {

// Form/model and gravity-ring changes follow committed visual state. Crystal
// contacts from intermediate legs share their particle puff's completion time.
void appendHeroSoundCues(
    std::vector<GameplaySoundCue>& cues,
    const Puzzle& puzzle,
    const ActionPlan& action,
    const std::vector<GameState>& legs);

} // namespace sokoban
