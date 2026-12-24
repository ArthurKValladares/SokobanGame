#include "engine/AtmosphericAudio.hpp"

#include "engine/GameplayPresentation.hpp"
#include "engine/Puzzle.hpp"
#include "engine/StateUnits.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sokoban {

void AtmosphericAudio::reset(const Puzzle& puzzle)
{
    portals_.clear();
    conveyors_.clear();
    puzzle.forEachCell([&](GridPosition3 cell) {
        const auto plate = puzzle.plateAt(cell);
        if (plate && tileTypeIsPortal(*plate)) portals_.push_back(toVec3(cell));
        // Conveyors are terrain, not overlay plates. Riders occupy the belt's
        // grid cell while its authored tile stays static.
        if (tileTypeIsConveyor(puzzle.tileAt(cell))) conveyors_.push_back(toVec3(cell));
    });
}

float AtmosphericAudio::distanceGain(
    float distanceTiles, const AssetManifest::Atmosphere& settings)
{
    if (!std::isfinite(distanceTiles) ||
        !std::isfinite(settings.audibleDistanceTiles) ||
        !std::isfinite(settings.fullVolumeDistanceTiles) ||
        !std::isfinite(settings.falloffExponent) ||
        !(settings.audibleDistanceTiles > settings.fullVolumeDistanceTiles) ||
        !(settings.fullVolumeDistanceTiles >= 0.0f) ||
        !(settings.falloffExponent > 0.0f)) {
        return 0.0f;
    }
    const float linear = std::clamp(
        (settings.audibleDistanceTiles - distanceTiles) /
            (settings.audibleDistanceTiles - settings.fullVolumeDistanceTiles),
        0.0f, 1.0f);
    return std::pow(linear, settings.falloffExponent);
}

float AtmosphericAudio::gain(
    Vec3 listener, const AssetManifest::Atmosphere& settings) const
{
    const auto& sources = settings.source == AssetManifest::AtmosphericSource::Portal
        ? portals_ : conveyors_;
    float nearestSquared = std::numeric_limits<float>::infinity();
    for (const auto source : sources) {
        const Vec3 offset = source - listener;
        nearestSquared = std::min(nearestSquared, dot(offset, offset));
    }
    return distanceGain(std::sqrt(nearestSquared), settings);
}

std::optional<Vec3> AtmosphericAudio::listenerPosition(
    const GameState& state, const GameplayPresentation& presentation,
    EntityId controller)
{
    // Prefer the original's id; choosing a different copy every frame would
    // make ambience jump between widely separated mirror destinations.
    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t index = 0; index < state.players.size(); ++index) {
            const auto& player = state.players[index];
            const EntityTarget target = rules::targetAt(state.players, index);
            if (player.dead || (controller != invalidEntityId &&
                (pass == 0 ? target.id != controller : player.controller != controller))) {
                continue;
            }
            return shownPosition(&presentation, target, player.cell, index);
        }
    }
    return std::nullopt;
}

} // namespace sokoban
