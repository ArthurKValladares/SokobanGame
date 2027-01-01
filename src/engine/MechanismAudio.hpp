#pragma once

#include "engine/ActionLegs.hpp"
#include "engine/GameplaySound.hpp"

#include <optional>
#include <span>
#include <vector>

namespace sokoban {

// World mechanism edges and travel contacts, timed against the same physical
// leg boundaries and motion tracks as their presentation. `singer` is the hero
// being played, whose bards alone are heard; unset, every bard is.
void appendMechanismSoundCues(std::vector<GameplaySoundCue>& cues,
    const Puzzle& puzzle, const ActionPlan& action, std::span<const ActionLeg> legs,
    std::optional<EntityId> singer = std::nullopt);

} // namespace sokoban
