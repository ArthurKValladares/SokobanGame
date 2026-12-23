#include "engine/TurretParticleEffect.hpp"

#include "engine/ArenaArray.hpp"
#include "engine/ArenaVector.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/Profiler.hpp"
#include "engine/TileTypes.hpp"
#include "engine/TurretRayTrace.hpp"
#include "engine/render/IsoScenePreparer.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sokoban {
namespace {

Vec3 rayPoint(GridPosition3 cell, GridPosition edge, float elevation)
{
    return { static_cast<float>(cell.x) + 0.5f + static_cast<float>(edge.x) * 0.5f,
        static_cast<float>(cell.y) + 0.5f + static_cast<float>(edge.y) * 0.5f,
        static_cast<float>(cell.z) + elevation };
}

Vec3 muzzlePosition(const RenderFrameData& frame, EntityId turret,
    GridPosition3 origin, MoveDirection direction,
    std::optional<Vec3> fallbackPosition = std::nullopt)
{
    const auto tile = std::ranges::find_if(frame.tiles, [&](const auto& visual) {
        return turret != invalidEntityId && visual.renderableId == turret;
    });
    if (tile != frame.tiles.end()) {
        // Midpoint of the two front barrel rims in Turret.glb, after the
        // loader's aspect-preserving normalization and authored half turn.
        constexpr Vec3 socket { 0.5001996f, 0.9979431f, 0.8496013f };
        const auto pose = IsoScenePreparer::modelTransformPoints(*tile);
        return pose.origin + (pose.xPoint - pose.origin) * socket.x +
            (pose.yPoint - pose.origin) * socket.y +
            (pose.zPoint - pose.origin) * socket.z;
    }
    // Synthetic fixtures and the final instant of a destroyed turret's
    // volley have no rendered model to attach to.
    if (fallbackPosition) return *fallbackPosition;
    const auto offset = rules::directionOffset(direction);
    Vec3 muzzle = rayPoint(origin, {}, config::turretMuzzleElevation);
    muzzle.x += static_cast<float>(offset.x) * config::turretMuzzleForwardOffset;
    muzzle.y += static_cast<float>(offset.y) * config::turretMuzzleForwardOffset;
    return muzzle;
}

std::pair<Vec3, Vec3> segmentPoints(const rules::TurretRaySegment& segment,
    Vec3 muzzle, float elevation, bool first, bool last,
    std::optional<Vec3> impactPosition = std::nullopt)
{
    const Vec3 from = first ? muzzle : rayPoint(segment.from, segment.fromEdge, elevation);
    Vec3 to = rayPoint(segment.to, segment.toEdge, elevation);
    if (last && segment.toEdge == GridPosition {}) {
        to.z = static_cast<float>(segment.to.z) + config::turretTargetElevation;
    }
    if (last && impactPosition) {
        to = *impactPosition;
    }
    return { from, to };
}

Vec3 entityPosition(const GameplayPresentation* presentation, EntityTarget target,
    GridPosition3 cell)
{
    if (presentation) {
        if (target.kind == EntityKind::Movable) {
            for (const auto& visual : presentation->movables()) {
                if (visual.target == target) return visual.renderPosition;
            }
        } else if (target.kind == EntityKind::Player) {
            for (const auto& visual : presentation->players()) {
                if (visual.motion.target == target) return visual.motion.renderPosition;
            }
        } else if (target.kind == EntityKind::Enemy) {
            for (const auto& visual : presentation->enemies()) {
                if (visual.motion.target == target) return visual.motion.renderPosition;
            }
        }
    }
    return { static_cast<float>(cell.x), static_cast<float>(cell.y),
        static_cast<float>(cell.z) };
}

struct FlameBlocker {
    EntityTarget target;
    GridPosition3 cell;
    Vec3 center;
    float radius;
    bool organic;
};

std::optional<float> blockerDistance(Vec3 from, Vec3 direction, float maximum,
    const FlameBlocker& blocker)
{
    const Vec3 offset = from - blocker.center;
    const float along = dot(offset, direction);
    const float discriminant = along * along - dot(offset, offset) +
        blocker.radius * blocker.radius;
    if (discriminant < 0.0f) return std::nullopt;
    const float root = std::sqrt(discriminant);
    const float near = -along - root;
    const float far = -along + root;
    if (far < 0.0f || near > maximum) return std::nullopt;
    return std::max(near, 0.0f);
}

void appendFlameEmbers(RenderFrameData& frame, RenderTexture texture,
    Vec3 from, Vec3 direction, float distance, float time, float seed, bool impact,
    bool streakTexture = false, RenderTexture headTexture = noTexture)
{
    if (texture.isNone()) return;
    const Vec3 reference = std::abs(direction.z) < 0.92f
        ? Vec3 { 0.0f, 0.0f, 1.0f } : Vec3 { 0.0f, 1.0f, 0.0f };
    const Vec3 right = normalize(cross(direction, reference));
    const Vec3 up = cross(direction, right);
    const uint32_t count = impact ? config::turretFlameImpactEmbers
                                 : config::turretFlameEmbersPerSegment;
    for (uint32_t index = 0; index < count; ++index) {
        const float sample = static_cast<float>(index);
        if (impact) {
            // Staggered, short ballistic arcs form a continuous shower. New
            // sparks kick sideways off the surface, then fall and cool.
            const float variation = std::sin(sample * 12.9898f + seed * 2.3f) * 43758.5453f;
            const float random = variation - std::floor(variation);
            const float lifetime = 0.42f + random * 0.36f;
            const float phase = time / lifetime + sample * 0.618034f + seed;
            const float age = phase - std::floor(phase);
            const float elapsed = age * lifetime;
            const float angle = sample * 2.3999632f + seed + std::floor(phase) * 0.83f;
            const Vec3 radial = right * std::cos(angle) + up * std::sin(angle);
            const Vec3 velocity = radial * (1.0f + random * 1.25f) -
                direction * (0.30f + random * 0.55f) + Vec3 { 0.0f, 0.0f, 0.65f };
            const Vec3 gravity { 0.0f, 0.0f, -2.8f };
            const Vec3 position = from + direction * (distance - 0.025f) + radial * 0.035f +
                velocity * elapsed + gravity * (elapsed * elapsed * 0.5f);
            const float fade = std::min(age / 0.06f, 1.0f) * std::pow(1.0f - age, 0.65f);
            const float shrink = 1.0f - age * 0.45f;
            frame.particles.push_back({ .position = position,
                .size = { (streakTexture ? 0.17f : 0.06f) * shrink,
                    (0.17f + random * 0.16f) * shrink },
                .billboardAlignment = velocity + gravity * elapsed,
                .billboardAlignmentUsesY = true,
                .color = { 1.0f, 0.20f + (1.0f - age) * 0.68f, 0.025f, fade * 0.95f },
                .emissiveStrength = 4.2f, .texture = texture, .waitsForTexture = true,
                .drawOnTop = config::turretParticlesDrawOnTop, .drawOrder = 1 });
            if (index % 4 == 0 && !headTexture.isNone()) {
                const float size = 0.075f * shrink;
                frame.particles.push_back({
                    .position = position + normalize(velocity + gravity * elapsed) * (0.025f * shrink),
                    .size = { size, size },
                    .color = { 1.0f, 0.88f, 0.24f, fade * (1.0f - age) },
                    .emissiveStrength = 4.8f, .texture = headTexture, .waitsForTexture = true,
                    .drawOnTop = config::turretParticlesDrawOnTop, .drawOrder = 1 });
            }
            continue;
        }
        const float phase = time * 1.9f + sample * 0.618034f + seed;
        const float age = phase - std::floor(phase);
        const float angle = sample * 2.3999632f + seed * 2.1f;
        const Vec3 radial = right * std::cos(angle) + up * std::sin(angle);
        const float along = distance * (0.12f + 0.78f * (sample + 0.5f) / static_cast<float>(count));
        const Vec3 velocity = radial * 0.72f +
            direction * 0.55f + Vec3 { 0.0f, 0.0f, 0.48f };
        const Vec3 position = from + direction * along +
            radial * (config::turretFlameWidth * 0.5f) +
            velocity * (age * 0.42f) + Vec3 { 0.0f, 0.0f, age * age * 0.12f };
        const float fade = std::sin(age * pi) * (1.0f - age);
        const float size = 0.068f * (1.0f - age * 0.6f);
        frame.particles.push_back({ .position = position,
            .size = { size, size * 1.9f },
            .billboardAlignment = velocity, .billboardAlignmentUsesY = true,
            .color = { 1.0f, 0.44f + (1.0f - age) * 0.38f, 0.07f, fade * 0.9f },
            .emissiveStrength = 3.0f, .texture = texture, .waitsForTexture = true,
            .drawOnTop = config::turretParticlesDrawOnTop, .drawOrder = 1 });
    }
}

void appendFlameImpactWisps(RenderFrameData& frame, Vec3 target, Vec3 incoming,
    float pathOffset, float time, float seed)
{
    const Vec3 reference = std::abs(incoming.z) < 0.92f
        ? Vec3 { 0.0f, 0.0f, 1.0f } : Vec3 { 0.0f, 1.0f, 0.0f };
    const Vec3 right = normalize(cross(incoming, reference));
    const Vec3 up = cross(incoming, right);
    for (uint32_t index = 0; index < config::turretFlameImpactTongues; ++index) {
        const float sample = static_cast<float>(index);
        const float angle = sample * (2.0f * pi / static_cast<float>(config::turretFlameImpactTongues)) +
            std::sin(time * 3.1f + seed + sample) * 0.22f;
        const Vec3 radial = right * std::cos(angle) + up * std::sin(angle);
        const float flutter = 0.72f + 0.28f * std::sin(time * 13.0f + sample * 2.1f + seed);
        const float spread = 0.30f + flutter * 0.16f;
        const Vec3 start = target - incoming * 0.18f + radial * 0.045f;
        const Vec3 control = target + incoming * 0.20f + radial * 0.10f;
        const Vec3 tip = target - incoming * 0.105f + radial * (0.045f + spread) +
            Vec3 { 0.0f, 0.0f, 0.24f };
        // One curve owns the whole tongue. Its shared edges and continuous
        // material coordinates avoid the bright joints of separate ribbons.
        frame.particles.push_back({ .position = start,
            .size = { 0.28f * flutter, 1.0f },
            .color = { 1.0f, 0.80f, 0.38f, 0.58f * flutter },
            .emissiveStrength = 2.0f, .drawOnTop = config::turretParticlesDrawOnTop,
            .flameStream = RenderFrameData::FlameStream {
                .timeSeconds = time, .pathOffset = pathOffset,
                .pathLength = length(control - start) + length(tip - control),
                .seed = seed + sample * 0.37f },
            .flameWisp = RenderFrameData::FlameWisp { .control = control, .end = tip },
        });
    }
}

} // namespace

TurretParticleEffects makeTurretParticleEffects(const AssetManifest& manifest)
{
    TurretParticleEffects effects;
    effects.glowTexture = manifest.findTextureIdByName(config::turretGlowTextureName);
    effects.sparkTexture = manifest.findTextureIdByName(config::turretSparkTextureName);
    return effects;
}

void TurretFlameSystem::update(const Puzzle& puzzle, const GameState& state, float dt,
    const GameplayPresentation* presentation)
{
    SOKOBAN_PROFILE_SCOPE("Effects.Flame update");
    dt = std::max(dt, 0.0f);
    for (auto& stream : streams_) {
        stream.ageSeconds += dt;
        stream.shotHoldSeconds = std::max(stream.shotHoldSeconds - dt, 0.0f);
        stream.visible = false;
    }
    // Collision follows the same interpolated positions as the objects on
    // screen. Gameplay cells remain at an action boundary while they move.
    scratch_->reset();
    ArenaArray<FlameBlocker> blockers(*scratch_,
        state.movables.size() + state.players.size() + state.enemies.size());
    int minimumX = 0;
    int minimumY = 0;
    int maximumX = static_cast<int>(puzzle.width()) - 1;
    int maximumY = static_cast<int>(puzzle.height()) - 1;
    const auto includeInRayBounds = [&](int x, int y) {
        minimumX = std::min(minimumX, x);
        minimumY = std::min(minimumY, y);
        maximumX = std::max(maximumX, x);
        maximumY = std::max(maximumY, y);
    };
    const auto addBlocker = [&](EntityTarget target, GridPosition3 cell, float radius,
                                bool organic) {
        const Vec3 position = entityPosition(presentation, target, cell);
        const Vec3 center = position + Vec3 { 0.5f, 0.5f, config::turretTargetElevation };
        blockers.push_back({ target, cell, center, radius, organic });
        includeInRayBounds(cell.x, cell.y);
        includeInRayBounds(static_cast<int>(std::floor(center.x - radius)),
            static_cast<int>(std::floor(center.y - radius)));
        includeInRayBounds(static_cast<int>(std::floor(center.x + radius)),
            static_cast<int>(std::floor(center.y + radius)));
    };
    for (std::size_t index = 0; index < state.movables.size(); ++index) {
        const auto& movable = state.movables[index];
        if (!movable.dead && !movable.fallen) {
            addBlocker({ EntityKind::Movable,
                resolvedEntityId(EntityKind::Movable, movable.id, index) }, movable.cell, 0.42f,
                tileTypeIsOrganic(movable.type));
        }
    }
    for (std::size_t index = 0; index < state.players.size(); ++index) {
        const auto& player = state.players[index];
        if (!player.dead && !player.drowned) {
            addBlocker({ EntityKind::Player,
                resolvedEntityId(EntityKind::Player, player.id, index) }, player.cell, 0.32f, true);
        }
    }
    for (std::size_t index = 0; index < state.enemies.size(); ++index) {
        const auto& enemy = state.enemies[index];
        if (!enemy.dead && !enemy.fallen) {
            addBlocker({ EntityKind::Enemy,
                resolvedEntityId(EntityKind::Enemy, enemy.id, index) }, enemy.cell, 0.34f, true);
        }
    }
    for (std::size_t turretIndex = 0; turretIndex < state.movables.size(); ++turretIndex) {
        const auto& turret = state.movables[turretIndex];
        const auto direction = rules::turretDirection(turret);
        if (!direction || turret.dead || turret.fallen) {
            continue;
        }
        const EntityId turretId = resolvedEntityId(EntityKind::Movable, turret.id, turretIndex);
        auto found = std::ranges::find(streams_, turretId, &Stream::turret);
        const bool heldTargetAlive = found != streams_.end() && found->impactTarget &&
            std::ranges::any_of(blockers, [&](const auto& blocker) {
                return blocker.target == *found->impactTarget;
            });
        // A removed target still needs its final impact. Living targets,
        // including ones moving out of the ray, are resampled immediately.
        if (found != streams_.end() && found->shotHoldSeconds > 0.0f &&
            found->impactTarget && !heldTargetAlive) {
            found->visible = true;
            continue;
        }
        const Vec3 source = entityPosition(presentation,
            { EntityKind::Movable, turretId }, turret.cell);
        const GridPosition3 origin { static_cast<int>(std::floor(source.x + 0.5f)),
            static_cast<int>(std::floor(source.y + 0.5f)),
            static_cast<int>(std::floor(source.z + 0.5f)) };
        // Open sky is traversable. Once a ray leaves the board and every
        // live rendered blocker, it cannot find another target or portal.
        const int rayMinimumX = std::min(minimumX, origin.x);
        const int rayMinimumY = std::min(minimumY, origin.y);
        const int rayMaximumX = std::max(maximumX, origin.x);
        const int rayMaximumY = std::max(maximumY, origin.y);
        const auto offset = rules::directionOffset(*direction);
        const Vec3 muzzle = source + Vec3 {
            0.5f + static_cast<float>(offset.x) * config::turretMuzzleForwardOffset,
            0.5f + static_cast<float>(offset.y) * config::turretMuzzleForwardOffset,
            config::turretMuzzleElevation };
        const float elevation = muzzle.z - static_cast<float>(origin.z);
        bool targetFound = false;
        ArenaVector<rules::TurretRaySegment> segments(*scratch_);
        rules::traceTurretRayWithSegments(origin, *direction, std::nullopt,
            [&](GridPosition3 cell) {
                if (cell.x < rayMinimumX || cell.y < rayMinimumY ||
                    cell.x > rayMaximumX || cell.y > rayMaximumY ||
                    !rules::cellAllowsEntity(puzzle, state, cell)) {
                    // Terrain and closed gates occlude organic targets
                    // without themselves drawing fire.
                    return rules::TurretRayCell::Blocked;
                }
                return rules::TurretRayCell::Open;
            },
            [&](GridPosition3 cell, MoveDirection ray) {
                return puzzle.portalCrossing(cell, rules::directionOffset(ray));
            }, [&](const rules::TurretRaySegment& segment) { segments.push_back(segment); });
        std::optional<Vec3> impactPosition;
        std::optional<EntityTarget> impactTarget;
        for (std::size_t index = 0; index < segments.size(); ++index) {
            auto [from, to] = segmentPoints(segments[index], muzzle, elevation,
                index == 0, index + 1 == segments.size());
            if (segments.size() == 1) {
                // A moving barrel keeps its jet parallel to its facing until
                // a portal establishes a new fixed entrance/exit segment.
                if (offset.x != 0) to.y = from.y;
                else to.x = from.x;
                to.z = from.z;
            }
            const float distance = length(to - from);
            if (distance < 0.001f) continue;
            const Vec3 ray = (to - from) * (1.0f / distance);
            float nearest = distance;
            const FlameBlocker* hit = nullptr;
            for (const auto& blocker : blockers) {
                if (const auto contact = blockerDistance(from, ray, nearest, blocker)) {
                    nearest = *contact;
                    hit = &blocker;
                }
            }
            if (hit) {
                segments.truncate(index + 1);
                segments.back().to = hit->cell;
                segments.back().toEdge = {};
                impactPosition = hit->center;
                impactTarget = hit->target;
                targetFound = hit->organic &&
                    hit->target != EntityTarget { EntityKind::Movable, turretId };
                break;
            }
            if (index + 1 == segments.size() && targetFound) impactPosition = to;
        }
        if (!targetFound) {
            if (heldTargetAlive) found->shotHoldSeconds = 0.0f;
            continue;
        }
        if (found == streams_.end()) {
            streams_.push_back({ .turret = turretId, .origin = origin,
                .direction = *direction, .segments = { segments.begin(), segments.end() },
                .muzzleFallbackPosition = muzzle,
                .impactPosition = impactPosition, .impactTarget = impactTarget, .visible = true });
        } else {
            found->visible = true;
            // Retarget the existing jet on this frame. Replaying the startup
            // front on each moving cell made continuous fire visibly lag.
            found->origin = origin;
            found->direction = *direction;
            // A jet keeps its own list between frames, and its storage.
            found->segments.assign(segments.begin(), segments.end());
            found->muzzleFallbackPosition = muzzle;
            found->impactPosition = impactPosition;
            found->impactTarget = impactTarget;
        }
    }
    std::erase_if(streams_, [](const auto& stream) {
        return !stream.visible && stream.shotHoldSeconds <= 0.0f;
    });
}

void TurretFlameSystem::triggerShot(const rules::TurretShot& shot, float impactDelaySeconds)
{
    SOKOBAN_PROFILE_SCOPE("Effects.Flame shot");
    auto segments = shot.beamSegments;
    if (segments.empty()) {
        segments.push_back({ .from = shot.turretCell, .to = shot.targetCell });
    }
    auto found = std::ranges::find(streams_, shot.turret.id, &Stream::turret);
    if (found == streams_.end()) {
        streams_.push_back({ .turret = shot.turret.id });
        found = streams_.end() - 1;
    }
    if (found->impactTarget != shot.target) found->impactPosition.reset();
    found->origin = shot.turretCell;
    found->direction = shot.direction;
    found->segments = std::move(segments);
    found->impactTarget = shot.target;
    found->shotHoldSeconds = std::max(impactDelaySeconds, 0.0f) +
        config::turretFlameGrowthSeconds + config::turretFlameAfterImpactSeconds;
}

void TurretFlameSystem::appendRenderData(RenderFrameData& frame,
    const TurretParticleEffects& effects) const
{
    SOKOBAN_PROFILE_SCOPE("Effects.Flame render data");
    const std::size_t initialVolumes = frame.flameVolumes.size();
    const std::size_t initialParticles = frame.particles.size();
    for (const auto& stream : streams_) {
        const Vec3 muzzle = muzzlePosition(frame, stream.turret, stream.origin, stream.direction,
            stream.muzzleFallbackPosition);
        const float elevation = muzzle.z - static_cast<float>(stream.origin.z);
        auto impactPosition = stream.impactPosition;
        if (impactPosition && !stream.impactTarget && stream.muzzleFallbackPosition) {
            impactPosition->z += muzzle.z - stream.muzzleFallbackPosition->z;
        }
        auto foregroundTarget = frame.tiles.end();
        if (stream.impactTarget && stream.impactTarget->id != invalidEntityId &&
            !stream.segments.empty()) {
            foregroundTarget = std::ranges::find(frame.tiles,
                stream.impactTarget->id, &RenderFrameData::Tile::renderableId);
            if (foregroundTarget != frame.tiles.end()) {
                // Aim into the visible torso instead of stopping at a proxy
                // sphere's near face. The target is composited over the fire.
                impactPosition = Vec3 {
                    foregroundTarget->position.x + foregroundTarget->size.x * 0.5f,
                    foregroundTarget->position.y + foregroundTarget->size.y * 0.5f,
                    foregroundTarget->baseElevation +
                        foregroundTarget->height * config::turretTargetElevation };
            }
        }
        float totalLength = 0.0f;
        for (std::size_t index = 0; index < stream.segments.size(); ++index) {
            const auto [from, to] = segmentPoints(stream.segments[index], muzzle, elevation,
                index == 0, index + 1 == stream.segments.size(), impactPosition);
            totalLength += length(to - from);
        }
        if (totalLength < 0.001f) {
            continue;
        }
        // One front advances over the whole path, including portal segments.
        // The original laser grew in 0.08 s, independent of distance.
        const float reach = totalLength * std::clamp(
            stream.ageSeconds / config::turretFlameGrowthSeconds, 0.0f, 1.0f);
        const float seed = static_cast<float>(stream.turret % 997U) * 0.73f;
        float traveled = 0.0f;
        for (std::size_t index = 0; index < stream.segments.size(); ++index) {
            const auto [from, to] = segmentPoints(stream.segments[index], muzzle, elevation,
                index == 0, index + 1 == stream.segments.size(), impactPosition);
            const float distance = length(to - from);
            if (distance < 0.001f) {
                continue;
            }
            const Vec3 direction = (to - from) * (1.0f / distance);
            const float visibleLength = std::clamp(reach - traveled, 0.0f, distance);
            if (visibleLength > 0.0001f) {
                // The flowing material wraps a rounded world-space tube;
                // embers peel off its surface and scatter at the impact.
                const bool impact = index + 1 == stream.segments.size() && reach >= totalLength;
                frame.flameVolumes.push_back({
                    .start = from, .end = from + direction * visibleLength,
                    .radius = config::turretFlameWidth * 0.5f,
                    .flow = {
                        .timeSeconds = stream.ageSeconds,
                        .pathOffset = traveled,
                        .pathLength = visibleLength,
                        .seed = seed,
                    },
                    .emissiveStrength = config::turretFlameEmissiveStrength,
                    .impactEnd = impact,
                    .drawOnTop = config::turretParticlesDrawOnTop,
                });
                appendFlameEmbers(frame, effects.glowTexture, from, direction,
                    visibleLength, stream.ageSeconds, seed + traveled, false);
                if (impact) {
                    if (foregroundTarget != frame.tiles.end()) {
                        foregroundTarget->flameForeground = true;
                    }
                    appendFlameImpactWisps(frame, to, direction, traveled + visibleLength,
                        stream.ageSeconds, seed);
                    const RenderTexture spark = effects.sparkTexture.isNone()
                        ? effects.glowTexture : effects.sparkTexture;
                    appendFlameEmbers(frame, spark, from, direction,
                        visibleLength, stream.ageSeconds, seed, true,
                        !effects.sparkTexture.isNone(), effects.glowTexture);
                }
            }
            traveled += distance;
        }
        // Keep a small nozzle bloom. Contact is carried by wisps and sparks,
        // rather than a detached round glow between the jet and the object.
        if (reach > 0.0f && !effects.glowTexture.isNone()) {
            frame.particles.push_back({ .position = muzzle, .size = { 0.30f, 0.30f },
                .color = config::turretFlameCoreColor, .emissiveStrength = 2.0f,
                .texture = effects.glowTexture, .drawOnTop = config::turretParticlesDrawOnTop,
                .drawOrder = 2 });
        }
    }
    frameMetrics_.renderedFlameVolumes += frame.flameVolumes.size() - initialVolumes;
    frameMetrics_.renderedFlameParticles += frame.particles.size() - initialParticles;
}

void TurretFlameSystem::reset()
{
    streams_.clear();
    frameMetrics_ = {};
}

EffectMetrics TurretFlameSystem::metrics() const noexcept
{
    EffectMetrics result = frameMetrics_;
    result.activeFlameJets = static_cast<uint64_t>(streams_.size());
    return result;
}

} // namespace sokoban
