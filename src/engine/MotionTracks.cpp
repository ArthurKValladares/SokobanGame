#include "engine/MotionTracks.hpp"

#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {

Vec3 interpolateGridMotion(Vec3 from, Vec3 to, float elapsedSeconds, float secondsPerTile)
{
    const float distance = gridDistance(from, to);
    if (distance <= trackEpsilon || secondsPerTile <= 0.0f) return to;

    float remaining = std::min(elapsedSeconds / secondsPerTile, distance);
    Vec3 result = from;
    const auto travelAxis = [&](float target, float& value) {
        const float step = std::min(std::abs(target - value), remaining);
        if (step > 0.0f) {
            value += std::copysign(step, target - value);
            remaining -= step;
        }
    };
    if (to.z > from.z) travelAxis(to.z, result.z);
    travelAxis(to.x, result.x);
    travelAxis(to.y, result.y);
    if (to.z <= from.z) travelAxis(to.z, result.z);
    return result;
}

Vec3 positionOnTrack(const ActionMotionTrack& track, float time)
{
    if (track.teleport) {
        return time < track.startSeconds + track.durationSeconds * 0.5f ? track.from : track.to;
    }
    if (time < track.startSeconds) return track.from;
    if (time >= endOf(track)) return track.to;
    const float elapsed = time - track.startSeconds;
    if (track.arcHeight > 0.0f) {
        const float progress = std::clamp(elapsed / track.durationSeconds, 0.0f, 1.0f);
        Vec3 position = track.from + (track.to - track.from) * progress;
        position.z += 4.0f * track.arcHeight * progress * (1.0f - progress);
        return position;
    }
    const float distance = gridDistance(track.from, track.to);
    return interpolateGridMotion(track.from, track.to, elapsed,
        distance > trackEpsilon ? track.durationSeconds / distance : 0.0f);
}

bool carried(const ActionMotionTrack& track, std::span<const ActionMotionTrack> motions)
{
    const auto near = [](float a, float b) { return std::abs(a - b) < trackEpsilon; };
    return std::ranges::any_of(motions, [&](const ActionMotionTrack& carrier) {
        const Vec3 offset = track.from - carrier.from;
        // A cart holds its rider in its own cell, anything else on top of it.
        const bool rides = near(offset.z, 1.0f) ||
            (carrier.target.kind == EntityKind::Minecart && near(offset.z, 0.0f));
        return rides && carrier.target != track.target && near(offset.x, 0.0f) && near(offset.y, 0.0f) &&
            near(carrier.startSeconds, track.startSeconds) &&
            near(carrier.durationSeconds, track.durationSeconds) &&
            length((carrier.to - carrier.from) - (track.to - track.from)) < trackEpsilon;
    });
}

Vec3 portalMouth(GridPosition3 cell, GridPosition edge)
{
    return toVec3(cell) + Vec3 { static_cast<float>(edge.x) * 0.5f, static_cast<float>(edge.y) * 0.5f, 0.0f };
}

Vec3 portalEntry(const rules::PortalTransit& transit)
{
    return portalMouth(transit.entrance, rules::directionOffset(transit.entryDirection));
}

Vec3 portalExit(const Puzzle& puzzle, const rules::PortalTransit& transit)
{
    return portalMouth(transit.exit, portalEdgeOffset(*puzzle.plateAt(transit.exit)));
}

} // namespace sokoban
