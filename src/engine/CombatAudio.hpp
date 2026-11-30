#pragma once

#include "engine/GameplaySound.hpp"

#include <span>
#include <vector>

namespace sokoban {

struct ActionPlan;
struct GameState;
class AnimationCatalog;
class Level;
namespace plans {
struct TurretShotCue;
}

// Adds transient combat cues to an already resolved presentation timeline.
// Turret firing is delivered from the rules' separate shot events; drowning
// and ordinary landing contacts belong to physical audio.
void appendCombatSoundCues(
    std::vector<GameplaySoundCue>& into,
    const Level& level,
    const ActionPlan& action,
    const AnimationCatalog* catalog = nullptr,
    std::span<const plans::TurretShotCue> shots = {},
    std::span<const float> legEnds = {},
    std::span<const GameState> legs = {});

} // namespace sokoban
