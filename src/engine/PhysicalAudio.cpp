#include "engine/PhysicalAudio.hpp"

#include "engine/TileTypes.hpp"
#include "engine/render/WaterGeometry.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {
namespace {

constexpr float epsilon = 0.0001f;

template <EntityKind kind, typename Entity>
EntityTarget targetOf(const Entity& entity, std::size_t index)
{
    return { kind, resolvedEntityId(kind, entity.id, index) };
}

const GameState::Movable* movableOf(const GameState& state, EntityTarget target)
{
    for (std::size_t index = 0; index < state.movables.size(); ++index) {
        if (targetOf<EntityKind::Movable>(state.movables[index], index) ==
            target)
            return &state.movables[index];
    }
    return nullptr;
}

SoundMaterial materialOf(const GameState::Movable& movable)
{
    if (movable.type == TileType::Gem || movable.type == TileType::Crystal ||
        movable.type == TileType::SkippingCrystal)
        return SoundMaterial::Crystal;
    if (tileTypeIsStone(movable.type)) return SoundMaterial::Stone;
    if (movable.type == TileType::Ice) return SoundMaterial::Ice;
    if (tileTypeIsRobot(movable.type) || tileTypeIsTurret(movable.type) ||
        tileTypeIsBeamEmitter(movable.type))
        return SoundMaterial::Metal;
    return SoundMaterial::Wood;
}

GameplaySound impactSound(SoundMaterial material)
{
    switch (material) {
    case SoundMaterial::Metal:
        return GameplaySound::MetalImpact;
    case SoundMaterial::Wood:
        return GameplaySound::WoodImpact;
    case SoundMaterial::Ice:
        return GameplaySound::IceImpact;
    default:
        return GameplaySound::StoneImpact;
    }
}

} // namespace

std::vector<WaterContact> waterEntryContacts(
    const Puzzle& puzzle,
    const ActionPlan& action,
    const std::vector<GameState>& legs,
    float mechanicalDurationSeconds,
    float activationStepSeconds,
    std::span<const plans::PlannedAction::PistonCue> pistonChanges)
{
    std::vector<WaterContact> contacts;
    if (action.reversed) return contacts;
    const auto legEnds = physicalActionLegEnds(
        puzzle, action, legs, mechanicalDurationSeconds, activationStepSeconds, pistonChanges);
    float legStart = 0.0f;
    for (std::size_t leg = 0; leg < legEnds.size(); ++leg) {
        const GameState& before = leg == 0 ? action.before : legs[leg - 1];
        const GameState& after = legs.empty() ? action.after : legs[leg];
        const float legEnd = legEnds[leg];
        const auto schedule = [&](EntityTarget target, GridPosition3 cell) {
            if (!tileTypeIsWater(
                    puzzle.supportingTileAt(cell).value_or(TileType::Air)))
                return;
            const float elevation =
                static_cast<float>(cell.z) - config::waterDepthBelowGround;
            float contactSeconds = legEnd;
            float drop = 0.0f;
            // This is also the ripple's contact: grid motion crosses the
            // horizontal distance before descending through the water surface.
            for (const ActionMotionTrack& track : action.presentation.motions) {
                if (track.teleport || track.target != target ||
                    track.startSeconds + epsilon < legStart ||
                    track.startSeconds > legEnd + epsilon ||
                    track.startSeconds + track.durationSeconds >
                        legEnd + epsilon ||
                    std::abs(track.to.x - static_cast<float>(cell.x)) >
                        epsilon ||
                    std::abs(track.to.y - static_cast<float>(cell.y)) >
                        epsilon ||
                    track.to.z > elevation + epsilon)
                    continue;
                const Vec3 delta = track.to - track.from;
                const float distance = std::abs(delta.x) + std::abs(delta.y) + std::abs(delta.z);
                const float horizontalDistance =
                    std::abs(track.to.x - track.from.x) +
                    std::abs(track.to.y - track.from.y);
                const bool enteringAcrossSurface =
                    target.kind == EntityKind::Movable &&
                    horizontalDistance > epsilon &&
                    track.from.z <= static_cast<float>(cell.z) + epsilon;
                // A block disturbs water as its leading half enters the cell;
                // a drop waits until it reaches the surface's actual height.
                const float contactDistance = enteringAcrossSurface
                    ? std::max(horizontalDistance - 0.5f, 0.0f)
                    : horizontalDistance +
                        std::max(track.from.z - elevation, 0.0f);
                const float fraction = distance > epsilon
                    ? std::clamp(contactDistance / distance, 0.0f, 1.0f)
                    : 0.0f;
                contactSeconds =
                    track.startSeconds + track.durationSeconds * fraction;
                drop =
                    std::max(track.from.z - static_cast<float>(cell.z), 0.0f);
            }
            const auto* movable = target.kind == EntityKind::Movable
                ? movableOf(after, target)
                : nullptr;
            const bool heavy = movable && movable->type != TileType::LilyPad;
            const float weight = heavy ? 1.0f : movable ? 0.5f : 0.75f;
            contacts.push_back({
                .position = { static_cast<float>(cell.x) + 0.5f,
                              static_cast<float>(cell.y) + 0.5f,
                              elevation },
                .target = target,
                .triggerSeconds = contactSeconds,
                .heavy = heavy,
                .intensity =
                    weight * std::clamp(0.8f + 0.1f * drop, 0.0f, 1.0f),
            });
        };
        const auto entries = [&](const auto& from,
                                 const auto& to,
                                 auto entityTarget,
                                 auto submerged) {
            for (std::size_t index = 0; index < to.size(); ++index) {
                if (!submerged(to[index])) continue;
                const EntityTarget target = entityTarget(to[index], index);
                bool wasSubmerged = false;
                if (index < from.size() &&
                    entityTarget(from[index], index) == target) {
                    wasSubmerged = submerged(from[index]);
                } else {
                    for (std::size_t prior = 0; prior < from.size(); ++prior) {
                        if (entityTarget(from[prior], prior) == target) {
                            wasSubmerged = submerged(from[prior]);
                            break;
                        }
                    }
                }
                if (!wasSubmerged) schedule(target, to[index].cell);
            }
        };
        entries(
            before.players,
            after.players,
            targetOf<EntityKind::Player, GameState::Player>,
            [](const auto& player) { return player.drowned; });
        entries(
            before.movables,
            after.movables,
            targetOf<EntityKind::Movable, GameState::Movable>,
            [](const auto& movable) { return movable.fallen; });
        entries(
            before.enemies,
            after.enemies,
            targetOf<EntityKind::Enemy, GameState::Enemy>,
            [](const auto& enemy) { return enemy.fallen; });
        legStart = legEnd;
    }
    return contacts;
}

std::vector<WaterContact> waterSkipContacts(
    const Puzzle& puzzle,
    const ActionPlan& action)
{
    std::vector<WaterContact> contacts;
    if (action.reversed) return contacts;
    for (const auto& track : action.presentation.motions) {
        if (track.teleport || track.arcHeight <= 0.0f ||
            track.target.kind != EntityKind::Movable ||
            track.durationSeconds <= 0.0f)
            continue;
        const auto* rock = movableOf(action.before, track.target);
        if (!rock || !tileTypeIsSkippingStone(rock->type)) continue;
        const GridPosition3 cell {
            static_cast<int>(std::lround(track.to.x)),
            static_cast<int>(std::lround(track.to.y)),
            static_cast<int>(std::lround(track.to.z)),
        };
        // Portal mouths and mounted landings do not strike exposed water.
        if (std::abs(track.to.x - static_cast<float>(cell.x)) > 0.001f ||
            std::abs(track.to.y - static_cast<float>(cell.y)) > 0.001f ||
            !tileTypeIsWater(
                puzzle.supportingTileAt(cell).value_or(TileType::Air)))
            continue;
        contacts.push_back({
            .position = { track.to.x + 0.5f,
                          track.to.y + 0.5f,
                          static_cast<float>(cell.z) -
                              config::waterDepthBelowGround },
            .target = track.target,
            .triggerSeconds = track.startSeconds + track.durationSeconds,
            .skip = true,
            .intensity = 0.75f,
        });
    }
    return contacts;
}

std::vector<GameplayFeedbackCue> physicalFeedbackCues(
    const Puzzle& puzzle,
    const ActionPlan& action)
{
    std::vector<GameplayFeedbackCue> cues;
    if (action.reversed) {
        return cues;
    }
    const auto& motions = action.presentation.motions;
    // A rider's track is its platform's, moved over: the same times and the
    // same travel. That is what tells being carried down from dropping.
    const auto carried = [&](const ActionMotionTrack& track) {
        return std::ranges::any_of(
            motions, [&](const ActionMotionTrack& carrier) {
                const Vec3 offset = track.from - carrier.from;
                return carrier.target != track.target &&
                    std::abs(offset.x) < epsilon &&
                    std::abs(offset.y) < epsilon &&
                    (std::abs(offset.z - 1.0f) < epsilon ||
                     (carrier.target.kind == EntityKind::Minecart &&
                      std::abs(offset.z) < epsilon)) &&
                    std::abs(carrier.startSeconds - track.startSeconds) <
                    epsilon &&
                    std::abs(carrier.durationSeconds - track.durationSeconds) <
                    epsilon &&
                    length(
                        (carrier.to - carrier.from) - (track.to - track.from)) <
                    epsilon;
            });
    };
    const auto onGround = [&](Vec3 position) {
        const GridPosition3 cell {
            static_cast<int>(std::lround(position.x)),
            static_cast<int>(std::lround(position.y)),
            static_cast<int>(std::lround(position.z)),
        };
        const auto support = puzzle.supportingTileAt(cell);
        return std::abs(position.z - std::round(position.z)) < epsilon &&
            support && tileTypeIsGround(*support);
    };
    for (std::size_t index = 0; index < motions.size(); ++index) {
        const ActionMotionTrack& track = motions[index];
        if (track.teleport || track.durationSeconds <= epsilon ||
            (track.target.kind != EntityKind::Player &&
             track.target.kind != EntityKind::Movable &&
             track.target.kind != EntityKind::Enemy)) {
            continue;
        }
        const GameState::Movable* movable =
            track.target.kind == EntityKind::Movable
            ? movableOf(action.before, track.target)
            : nullptr;
        if (track.target.kind == EntityKind::Movable &&
            (movable == nullptr || movable->dead)) {
            continue;
        }
        const Vec3 travel = track.to - track.from;
        const float along = std::abs(travel.x) + std::abs(travel.y);
        const Vec2 heading = along > epsilon
            ? Vec2 { travel.x / along, travel.y / along }
            : Vec2 {};

        // A stone a hero shoves or drags grinds the ground it leaves. Only
        // where it sets off: the scratches follow it the rest of the way.
        const bool axisAligned =
            (std::abs(travel.x) > epsilon) != (std::abs(travel.y) > epsilon);
        const bool firstOfItsUnit = std::ranges::none_of(
            motions.begin(),
            motions.begin() + static_cast<std::ptrdiff_t>(index),
            [&](const ActionMotionTrack& earlier) {
                return earlier.target == track.target;
            });
        if ((action.playerPushing || action.playerPulling) &&
            movable != nullptr && tileTypeIsStone(movable->type) &&
            !movable->fallen && axisAligned && travel.z <= epsilon &&
            firstOfItsUnit && onGround(track.from)) {
            cues.push_back({
                .kind = GameplayFeedback::PushOff,
                .position = { track.from.x + 0.5f,
                              track.from.y + 0.5f,
                              track.from.z },
                .direction = heading,
                .triggerSeconds = track.startSeconds,
                .entity = track.target,
            });
        }

        // Motion runs along the ground and then down, so a track that ends
        // lower than it began ends with the unit coming down. One that ends
        // sunk in water or below the board came down on no ground, and a
        // hero who ends on a ladder climbed down it.
        const float drop = track.from.z - track.to.z;
        const GridPosition3 arrival {
            static_cast<int>(std::lround(track.to.x)),
            static_cast<int>(std::lround(track.to.y)),
            static_cast<int>(std::lround(track.to.z)),
        };
        const bool climbedDown = puzzle.inBounds(arrival) &&
            puzzle.tileAt(
                static_cast<uint32_t>(arrival.x),
                static_cast<uint32_t>(arrival.y),
                static_cast<uint32_t>(arrival.z)) == TileType::Ladder;
        if (drop > 0.5f && track.to.z > -epsilon && onGround(track.to) &&
            !climbedDown && !carried(track)) {
            const float weight = movable == nullptr ? 0.55f
                : tileTypeIsStone(movable->type)    ? 1.0f
                                                    : 0.8f;
            cues.push_back({
                .kind = GameplayFeedback::Landing,
                .position = { track.to.x + 0.5f,
                              track.to.y + 0.5f,
                              track.to.z },
                .direction = heading,
                .strength =
                    weight * std::clamp(0.55f + 0.225f * drop, 0.0f, 1.0f),
                .triggerSeconds = track.startSeconds + track.durationSeconds,
                .entity = track.target,
            });
        }
    }
    return cues;
}

void appendPhysicalSoundCues(
    std::vector<GameplaySoundCue>& cues,
    const Puzzle& puzzle,
    const ActionPlan& action,
    const std::vector<GameState>& legs,
    float mechanicalDurationSeconds,
    float activationStepSeconds,
    std::span<const plans::PlannedAction::PistonCue> pistonChanges)
{
    if (action.reversed) return;
    const auto appendWater = [&](const WaterContact& contact) {
        cues.push_back({
            .sound = contact.skip ? GameplaySound::WaterSkip
                : contact.heavy ? GameplaySound::WaterSplashHeavy : GameplaySound::WaterSplashLight,
            .triggerSeconds = contact.triggerSeconds,
            .source = {
                .position = contact.position - Vec3 { 0.5f, 0.5f, 0.0f },
                .entity = contact.target,
                .material = SoundMaterial::Water,
                .intensity = contact.intensity,
            },
        });
    };
    for (const auto& contact : waterEntryContacts(
             puzzle,
             action,
             legs,
             mechanicalDurationSeconds,
             activationStepSeconds,
             pistonChanges))
        appendWater(contact);
    for (const auto& contact : waterSkipContacts(puzzle, action))
        appendWater(contact);
    for (const auto& contact : physicalFeedbackCues(puzzle, action)) {
        if (contact.kind != GameplayFeedback::Landing || !contact.entity)
            continue;
        const auto* movable = contact.entity->kind == EntityKind::Movable
            ? movableOf(action.before, *contact.entity)
            : nullptr;
        const SoundMaterial material =
            movable ? materialOf(*movable) : SoundMaterial::Stone;
        cues.push_back({
            .sound = movable ? impactSound(material) : GameplaySound::HeroLanding,
            .triggerSeconds = contact.triggerSeconds,
            .source = {
                .position = contact.position - Vec3 { 0.5f, 0.5f, 0.0f },
                .entity = contact.entity,
                .material = material,
                .intensity = contact.strength,
            },
        });
    }
}

} // namespace sokoban
