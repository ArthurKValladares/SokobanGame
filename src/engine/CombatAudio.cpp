#include "engine/CombatAudio.hpp"

#include "engine/ActionPlan.hpp"
#include "engine/AnimationCatalog.hpp"
#include "engine/Puzzle.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

namespace sokoban {
namespace {

constexpr float epsilon = 0.0001f;

Vec3 toVec3(GridPosition3 cell)
{
    return { static_cast<float>(cell.x), static_cast<float>(cell.y),
        static_cast<float>(cell.z) };
}

template <EntityKind kind, typename Entity>
const Entity* matchingEntity(
    const std::vector<Entity>& entities, EntityId id)
{
    for (std::size_t index = 0; index < entities.size(); ++index) {
        if (resolvedEntityId(kind, entities[index].id, index) == id) {
            return &entities[index];
        }
    }
    return nullptr;
}

SoundMaterial materialOf(TileType type)
{
    if (tileTypeIsCrystal(type)) return SoundMaterial::Crystal;
    if (tileTypeIsStone(type)) return SoundMaterial::Stone;
    if (type == TileType::Ice) return SoundMaterial::Ice;
    if (tileTypeIsTurret(type) || tileTypeIsRobot(type) || tileTypeIsBeamEmitter(type)) {
        return SoundMaterial::Metal;
    }
    return SoundMaterial::Unknown;
}

bool crystallized(const ActionPlan& action, EntityId id)
{
    return std::ranges::any_of(action.after.movables, [&](const auto& movable) {
        const auto index = static_cast<std::size_t>(&movable - action.after.movables.data());
        return movable.crystalOrigin &&
            resolvedEntityId(EntityKind::Movable, movable.id, index) == id;
    });
}

// Match the timeline sampler: upward travel precedes horizontal travel;
// downward travel follows it. Portal jumps are separate physical tracks.
Vec3 sampleTrack(const ActionMotionTrack& track, float time)
{
    if (track.teleport) {
        return time < track.startSeconds + track.durationSeconds * 0.5f
            ? track.from : track.to;
    }
    const Vec3 delta = track.to - track.from;
    const float distance = std::abs(delta.x) + std::abs(delta.y) + std::abs(delta.z);
    if (track.durationSeconds <= epsilon || time >= track.startSeconds + track.durationSeconds) {
        return track.to;
    }
    const float progress = std::clamp(
        (time - track.startSeconds) / track.durationSeconds, 0.0f, 1.0f);
    if (track.arcHeight > 0.0f) {
        Vec3 position = track.from + delta * progress;
        position.z += 4.0f * track.arcHeight * progress * (1.0f - progress);
        return position;
    }
    float travel = distance * progress;
    Vec3 position = track.from;
    const auto travelAxis = [&](float end, float& value) {
        const float step = std::min(std::abs(end - value), travel);
        value += std::copysign(step, end - value);
        travel -= step;
    };
    if (delta.z > 0.0f) travelAxis(track.to.z, position.z);
    travelAxis(track.to.x, position.x);
    travelAxis(track.to.y, position.y);
    if (delta.z < 0.0f) travelAxis(track.to.z, position.z);
    return position;
}

Vec3 positionAt(
    const ActionPlan& action, EntityTarget target, float time, GridPosition3 fallback)
{
    const ActionMotionTrack* chosen = nullptr;
    for (const auto& track : action.presentation.motions) {
        if (track.target != target || track.startSeconds > time + epsilon) continue;
        if (chosen == nullptr || track.startSeconds > chosen->startSeconds) chosen = &track;
    }
    return chosen ? sampleTrack(*chosen, time) : toVec3(fallback);
}

void appendCue(std::vector<GameplaySoundCue>& into, GameplaySound sound,
    EntityTarget target, Vec3 position, float time, SoundMaterial material)
{
    // A retained dead state or a repeated attack segment must not multiply
    // the same event at one timeline instant. Distinct entities still speak.
    const bool duplicate = std::ranges::any_of(into, [&](const auto& cue) {
        return cue.sound == sound && cue.source.entity == target &&
            std::abs(cue.triggerSeconds - time) < epsilon;
    });
    if (duplicate) return;
    into.push_back({
        .sound = sound,
        .triggerSeconds = std::max(time, 0.0f),
        .source = { .position = position, .entity = target, .material = material },
    });
}

std::optional<float> firstSegmentStart(
    const ActionPlan& action, EntityTarget target, AnimationUse use)
{
    std::optional<float> start;
    for (const auto& track : action.presentation.animations) {
        if (track.target != target) continue;
        for (const auto& segment : track.segments) {
            if (segment.use == use && (!start || segment.startSeconds < *start)) {
                start = segment.startSeconds;
            }
        }
    }
    return start;
}

float attackContactOffset(
    const ActionAnimationSegment& segment, const AnimationCatalog* catalog)
{
    if (!catalog || catalog->animation(AnimationUse::EnemyAttack).isNone()) return 0.0f;
    // Follow the same marker as the death dependency, including authoring
    // edits that rename it, rather than hard-coding a fraction of the clip.
    std::string_view marker = "attack-connected";
    const auto& gate = catalog->startGate(AnimationUse::PlayerDeath);
    if (gate && gate->sourceUse == AnimationUse::EnemyAttack) marker = gate->eventId;
    const auto events = catalog->events(AnimationUse::EnemyAttack);
    if (std::ranges::find(events, marker, &AnimationCatalog::TimelineEvent::id) == events.end()) {
        return 0.0f;
    }
    const float speed = catalog->effectiveSpeed(AnimationUse::EnemyAttack);
    if (!(speed > 0.0f)) return 0.0f;
    const float markerTime = catalog->eventSourceTime(AnimationUse::EnemyAttack, marker) / speed;
    return std::clamp(markerTime - segment.clipStartSeconds, 0.0f, segment.durationSeconds);
}

const ActionMotionTrack* voidTrack(const ActionPlan& action, EntityTarget target)
{
    const ActionMotionTrack* terminal = nullptr;
    for (const auto& track : action.presentation.motions) {
        if (track.target == target && track.to.z < -epsilon && track.to.z < track.from.z &&
            (terminal == nullptr || track.startSeconds > terminal->startSeconds)) {
            terminal = &track;
        }
    }
    return terminal;
}

bool appendVoidFall(std::vector<GameplaySoundCue>& into,
    const ActionPlan& action, EntityTarget target, SoundMaterial material)
{
    const auto* track = voidTrack(action, target);
    if (!track) return false;
    const Vec3 delta = track->to - track->from;
    const float horizontal = std::abs(delta.x) + std::abs(delta.y);
    const float distance = horizontal + std::abs(delta.z);
    const float time = track->startSeconds + track->durationSeconds *
        horizontal / std::max(distance, epsilon);
    appendCue(into, GameplaySound::VoidFall, target,
        { track->to.x, track->to.y, track->from.z }, time, material);
    return true;
}

float destructionTime(const ActionPlan& action, EntityTarget target, GridPosition3 cell)
{
    // A moving victim can only be destroyed after it reaches its last pose.
    // An incoming block supplies a more precise crush contact for a victim
    // that stayed still. No shot metadata lives in ActionPlan, so a stationary
    // ranged kill falls back to the mechanical action boundary.
    float arrival = 0.0f;
    bool victimMoved = false;
    for (const auto& track : action.presentation.motions) {
        if (track.target != target) continue;
        victimMoved = true;
        arrival = std::max(arrival, track.startSeconds + track.durationSeconds);
    }
    std::optional<float> impact;
    for (const auto& track : action.presentation.motions) {
        if (track.target == target || length(track.to - toVec3(cell)) > epsilon) continue;
        if (length(track.to - track.from) <= epsilon) continue;
        const float end = track.startSeconds + track.durationSeconds;
        if (end + epsilon >= arrival && (!impact || end < *impact)) impact = end;
    }
    if (impact) return *impact;
    return victimMoved ? arrival : std::max(action.durationSeconds, 0.0f);
}

struct ShotImpact {
    float time = 0.0f;
    GridPosition3 cell {};
};

std::optional<bool> deadAt(const GameState& state, EntityTarget target)
{
    if (target.kind == EntityKind::Player) {
        if (const auto* unit = matchingEntity<EntityKind::Player>(state.players, target.id)) return unit->dead;
    } else if (target.kind == EntityKind::Enemy) {
        if (const auto* unit = matchingEntity<EntityKind::Enemy>(state.enemies, target.id)) return unit->dead;
    } else if (target.kind == EntityKind::Movable) {
        if (const auto* unit = matchingEntity<EntityKind::Movable>(state.movables, target.id)) return unit->dead;
    }
    return std::nullopt;
}

const GameState& stateOfLeg(
    const ActionPlan& action, std::span<const GameState> legs, std::size_t index)
{
    return index < legs.size() ? legs[index] : action.after;
}

const GameState& attackState(const ActionPlan& action,
    std::span<const GameState> legs, std::span<const float> legEnds, float segmentStart)
{
    for (std::size_t index = 0; index < legEnds.size(); ++index) {
        if (segmentStart < legEnds[index] - epsilon) return stateOfLeg(action, legs, index);
    }
    return action.after;
}

bool protectedHero(const Puzzle& puzzle, const GameState& state,
    std::span<const char> protection, std::size_t index)
{
    const auto& player = state.players[index];
    return !player.dead && !player.drowned &&
        (protection[index] ||
            player.abilities(puzzle.character()).has(CharacterAbility::AttackImmunity));
}

std::optional<ShotImpact> shotImpact(const ActionPlan& action, EntityTarget target,
    std::span<const plans::TurretShotCue> shots, std::span<const float> legEnds,
    std::span<const GameState> legs)
{
    std::optional<ShotImpact> impact;
    for (const auto& shot : shots) {
        if (shot.shot.target != target || shot.legIndex >= legEnds.size()) continue;
        if (!legs.empty()) {
            const auto& before = shot.legIndex == 0
                ? action.before : stateOfLeg(action, legs, shot.legIndex - 1);
            const auto& after = stateOfLeg(action, legs, shot.legIndex);
            // A shot against an immune hero in an earlier leg must not be
            // mistaken for the later shot that actually kills that hero.
            const auto wasDead = deadAt(before, target);
            const auto dead = deadAt(after, target);
            if (!wasDead || *wasDead || !dead || !*dead) continue;
        }
        const float time = legEnds[shot.legIndex];
        if (!impact || time < impact->time) impact = ShotImpact { time, shot.shot.targetCell };
    }
    return impact;
}

} // namespace

void appendCombatSoundCues(std::vector<GameplaySoundCue>& into,
    const Puzzle& puzzle, const ActionPlan& action, const AnimationCatalog* catalog,
    std::span<const plans::TurretShotCue> shots, std::span<const float> legEnds,
    std::span<const GameState> legs)
{
    if (action.reversed) return;

    // A failed push broken by Yellow has no movable travel track. Match the
    // direct walking target so turret kills and rocks lost to the void cannot
    // masquerade as this contact.
    for (std::size_t index = 0; index < action.before.players.size(); ++index) {
        if (const auto broken = plans::stoneBrokenByPlayer(puzzle, action, index)) {
            const auto& stone = action.before.movables[*broken];
            const EntityTarget target { EntityKind::Movable,
                resolvedEntityId(EntityKind::Movable, stone.id, *broken) };
            appendCue(into, GameplaySound::UnitDestroyed, target, toVec3(stone.cell),
                plans::stoneBreakContactSeconds(action, index, stone.cell), materialOf(stone.type));
        }
    }

    for (const auto& track : action.presentation.animations) {
        if (track.target.kind != EntityKind::Enemy) continue;
        for (const auto& segment : track.segments) {
            if (segment.use != AnimationUse::EnemyAttack) continue;
            const auto& state = attackState(action, legs, legEnds, segment.startSeconds);
            auto* enemy = matchingEntity<EntityKind::Enemy>(state.enemies, track.target.id);
            if (!enemy) enemy = matchingEntity<EntityKind::Enemy>(action.before.enemies, track.target.id);
            if (!enemy) continue;
            const auto protection = rules::clericAttackProtection(puzzle, state);
            const float time = segment.startSeconds + attackContactOffset(segment, catalog);
            const Vec3 attacker = positionAt(action, track.target, time, enemy->cell);
            appendCue(into, GameplaySound::EnemyAttack, track.target,
                attacker, time, SoundMaterial::Unknown);
            for (std::size_t index = 0; index < state.players.size(); ++index) {
                if (!protectedHero(puzzle, state, protection, index)) continue;
                const auto& player = state.players[index];
                const EntityTarget target { EntityKind::Player,
                    resolvedEntityId(EntityKind::Player, player.id, index) };
                const Vec3 victim = positionAt(action, target, time, player.cell);
                const Vec3 delta = toVec3(player.cell) - toVec3(enemy->cell);
                if (std::abs(delta.z) < epsilon &&
                    std::abs(std::abs(delta.x) + std::abs(delta.y) - 1.0f) < epsilon) {
                    appendCue(into, GameplaySound::ProtectionHit, target,
                        victim, time, SoundMaterial::Unknown);
                }
            }
        }
    }

    for (const auto& shot : shots) {
        if (shot.shot.target.kind != EntityKind::Player || shot.legIndex >= legEnds.size()) continue;
        const auto& state = stateOfLeg(action, legs, shot.legIndex);
        const auto protection = rules::clericAttackProtection(puzzle, state);
        for (std::size_t index = 0; index < state.players.size(); ++index) {
            const auto& player = state.players[index];
            const EntityTarget target { EntityKind::Player,
                resolvedEntityId(EntityKind::Player, player.id, index) };
            if (target == shot.shot.target && protectedHero(puzzle, state, protection, index)) {
                appendCue(into, GameplaySound::ProtectionHit, target,
                    toVec3(shot.shot.targetCell), legEnds[shot.legIndex], SoundMaterial::Unknown);
            }
        }
    }

    for (std::size_t index = 0; index < action.before.players.size(); ++index) {
        const auto& before = action.before.players[index];
        if (before.dead) continue;
        const EntityTarget target { EntityKind::Player,
            resolvedEntityId(EntityKind::Player, before.id, index) };
        const auto* after = matchingEntity<EntityKind::Player>(action.after.players, target.id);
        if (!after || !after->dead || after->drowned || crystallized(action, target.id)) continue;
        if (const auto impact = shotImpact(action, target, shots, legEnds, legs)) {
            appendCue(into, GameplaySound::HeroDeath, target,
                toVec3(impact->cell), impact->time, SoundMaterial::Unknown);
            continue;
        }
        if (appendVoidFall(into, action, target, SoundMaterial::Unknown)) continue;
        const float time = firstSegmentStart(action, target, AnimationUse::PlayerDeath)
            .value_or(destructionTime(action, target, after->cell));
        appendCue(into, GameplaySound::HeroDeath, target,
            positionAt(action, target, time, after->cell), time, SoundMaterial::Unknown);
    }

    for (std::size_t index = 0; index < action.before.enemies.size(); ++index) {
        const auto& before = action.before.enemies[index];
        if (before.dead || before.fallen) continue;
        const EntityTarget target { EntityKind::Enemy,
            resolvedEntityId(EntityKind::Enemy, before.id, index) };
        const auto* after = matchingEntity<EntityKind::Enemy>(action.after.enemies, target.id);
        // Crystallization removes the enemy, rather than retaining a dead
        // body. Matching stable identity prevents vector compaction mistakes.
        if (!after || !after->dead || after->fallen || crystallized(action, target.id)) continue;
        if (const auto impact = shotImpact(action, target, shots, legEnds, legs)) {
            appendCue(into, GameplaySound::UnitDestroyed, target,
                toVec3(impact->cell), impact->time, SoundMaterial::Unknown);
            continue;
        }
        if (appendVoidFall(into, action, target, SoundMaterial::Unknown)) continue;
        const float time = destructionTime(action, target, after->cell);
        appendCue(into, GameplaySound::UnitDestroyed, target,
            positionAt(action, target, time, after->cell), time, SoundMaterial::Unknown);
    }

    for (std::size_t index = 0; index < action.before.movables.size(); ++index) {
        const auto& before = action.before.movables[index];
        if (before.dead || before.fallen) continue;
        const EntityTarget target { EntityKind::Movable,
            resolvedEntityId(EntityKind::Movable, before.id, index) };
        const auto* after = matchingEntity<EntityKind::Movable>(action.after.movables, target.id);
        if (!after || !after->dead || after->fallen) continue;
        const auto material = materialOf(before.type);
        if (const auto impact = shotImpact(action, target, shots, legEnds, legs)) {
            if (tileTypeIsTurret(before.type)) {
                appendCue(into, GameplaySound::UnitDestroyed, target,
                    toVec3(impact->cell), impact->time, material);
            }
            continue;
        }
        if (appendVoidFall(into, action, target, material)) continue;
        if (!tileTypeIsTurret(before.type)) continue;
        const float time = destructionTime(action, target, after->cell);
        appendCue(into, GameplaySound::UnitDestroyed, target,
            positionAt(action, target, time, after->cell), time, material);
    }
}

} // namespace sokoban
