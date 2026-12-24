#pragma once

#include "engine/GameplaySound.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

// Shared by the parts that work out what an action is heard doing.
namespace sokoban {

// Adds a cue unless its source already makes that sound at that moment. A dead
// state that is kept, or an attack that repeats, must not multiply one event.
inline void appendUnique(std::vector<GameplaySoundCue>& cues, GameplaySoundCue cue)
{
    const bool repeated = std::ranges::any_of(cues, [&](const GameplaySoundCue& other) {
        return other.sound == cue.sound && other.source.entity == cue.source.entity &&
            (cue.source.entity || other.source.position == cue.source.position) &&
            std::abs(other.triggerSeconds - cue.triggerSeconds) < 0.0001f;
    });
    if (repeated) return;
    cue.triggerSeconds = std::max(cue.triggerSeconds, 0.0f);
    cues.push_back(std::move(cue));
}

[[nodiscard]] constexpr SoundMaterial soundMaterialOf(TileType type)
{
    if (type == TileType::Gem || tileTypeIsCrystal(type)) return SoundMaterial::Crystal;
    if (tileTypeIsStone(type)) return SoundMaterial::Stone;
    if (type == TileType::Ice) return SoundMaterial::Ice;
    return tileTypeIsRobot(type) || tileTypeIsTurret(type) || tileTypeIsBeamEmitter(type)
        ? SoundMaterial::Metal
        : SoundMaterial::Wood;
}

} // namespace sokoban
