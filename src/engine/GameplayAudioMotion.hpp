#pragma once

#include "engine/ActionScheduler.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace sokoban {

class GameplayPresentation;
class Level;

// Contact eligibility shared by pose-based footsteps and the startup fallback.
// Carried, sliding, airborne and reversed heroes do not walk on the ground.
void walkingHeroesOnGround(
    const Level& level,
    const GameplayPresentation& presentation,
    std::span<const ActionScheduler::InFlight> actions,
    std::vector<uint64_t>& heroes);

// Any stone's actual ground contact, including autonomous movement. Stone
// material is determined from the entity, never from the pushing hero's clip.
[[nodiscard]] bool stonesScrapingGround(
    const Level& level,
    const GameplayPresentation& presentation,
    std::span<const ActionScheduler::InFlight> actions);

} // namespace sokoban
