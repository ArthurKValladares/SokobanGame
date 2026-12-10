#include "engine/HeroAudio.hpp"

#include <algorithm>

namespace sokoban {
namespace {

Vec3 positionOf(GridPosition3 cell)
{
    return { static_cast<float>(cell.x),
             static_cast<float>(cell.y),
             static_cast<float>(cell.z) };
}

template <EntityKind kind, typename Entity>
const Entity* sameEntity(const std::vector<Entity>& entities, EntityId id)
{
    for (std::size_t index = 0; index < entities.size(); ++index) {
        if (resolvedEntityId(kind, entities[index].id, index) == id)
            return &entities[index];
    }
    return nullptr;
}

void crystalChanges(
    std::vector<GameplaySoundCue>& cues,
    const GameState& before,
    const GameState& after,
    float seconds)
{
    for (std::size_t index = 0; index < after.movables.size(); ++index) {
        const auto& crystal = after.movables[index];
        if (!crystal.crystalOrigin) continue;
        const auto id =
            resolvedEntityId(EntityKind::Movable, crystal.id, index);
        const auto* previous =
            sameEntity<EntityKind::Movable>(before.movables, id);
        if (previous && previous->crystalOrigin) continue;
        const auto* originalHero =
            sameEntity<EntityKind::Player>(before.players, id);
        const auto* originalEnemy =
            sameEntity<EntityKind::Enemy>(before.enemies, id);
        const auto cell = originalHero ? originalHero->cell
            : originalEnemy            ? originalEnemy->cell
                                       : crystal.cell;
        cues.push_back(
            {
                .sound = GameplaySound::CrystalForm,
                .triggerSeconds = seconds,
                .source = { .position = positionOf(cell),
                            .entity = EntityTarget { EntityKind::Movable, id },
                            .material = SoundMaterial::Crystal },
            });
    }
    for (std::size_t index = 0; index < before.movables.size(); ++index) {
        const auto& crystal = before.movables[index];
        if (!crystal.crystalOrigin) continue;
        const auto id =
            resolvedEntityId(EntityKind::Movable, crystal.id, index);
        const auto* remaining =
            sameEntity<EntityKind::Movable>(after.movables, id);
        if (remaining && remaining->crystalOrigin) continue;
        const auto* hero = sameEntity<EntityKind::Player>(after.players, id);
        const auto* enemy = sameEntity<EntityKind::Enemy>(after.enemies, id);
        if (!hero && !enemy) continue;
        cues.push_back(
            {
                .sound = GameplaySound::CrystalRelease,
                .triggerSeconds = seconds,
                .source = { .position = positionOf(crystal.cell),
                            .entity = EntityTarget { hero ? EntityKind::Player
                                                          : EntityKind::Enemy,
                                                     id },
                            .material = SoundMaterial::Crystal },
            });
    }
}

} // namespace

void appendHeroSoundCues(
    std::vector<GameplaySoundCue>& cues,
    const Puzzle& puzzle,
    const ActionPlan& action,
    const std::vector<GameState>& legs)
{
    if (action.reversed) return;
    const float seconds =
        std::max(action.durationSeconds, action.presentation.durationSeconds);
    const std::size_t count = std::max<std::size_t>(legs.size(), 1);
    for (std::size_t leg = 0; leg < count; ++leg) {
        const auto& before = leg == 0 ? action.before : legs[leg - 1];
        const auto& after = legs.empty() ? action.after : legs[leg];
        crystalChanges(cues, before, after, seconds);
    }
    const auto& before = action.before;
    const auto& after = action.after;
    const auto protectedBefore = rules::clericGravityProtection(puzzle, before);
    const auto protectedAfter = rules::clericGravityProtection(puzzle, after);
    bool activated = false;
    bool released = false;
    for (std::size_t index = 0; index < after.players.size(); ++index) {
        const auto& player = after.players[index];
        const auto id = resolvedEntityId(EntityKind::Player, player.id, index);
        const auto* previous =
            sameEntity<EntityKind::Player>(before.players, id);
        if (previous && previous->character != player.character &&
            !previous->dead && !player.dead) {
            cues.push_back(
                {
                    .sound = GameplaySound::WardrobeChange,
                    .triggerSeconds = seconds,
                    .source = { .position = positionOf(player.cell),
                                .entity =
                                    EntityTarget { EntityKind::Player, id },
                                .material = SoundMaterial::Wood },
                });
        }
        const bool wasProtected = previous &&
            protectedBefore[static_cast<std::size_t>(
                previous - before.players.data())];
        const bool protectedNow = protectedAfter[index] != 0;
        if (wasProtected == protectedNow ||
            (protectedNow ? activated : released))
            continue;
        activated |= protectedNow;
        released |= !protectedNow;
        cues.push_back(
            {
                .sound = protectedNow ? GameplaySound::ProtectionOn
                                      : GameplaySound::ProtectionOff,
                .triggerSeconds = seconds,
                .source = { .position = positionOf(player.cell),
                            .entity = EntityTarget { EntityKind::Player, id },
                            .intensity = 0.8f },
            });
    }
    // A protected hero can leave the player list through crystallization.
    if (!released) {
        for (std::size_t index = 0; index < before.players.size(); ++index) {
            const auto& player = before.players[index];
            const auto id =
                resolvedEntityId(EntityKind::Player, player.id, index);
            if (!protectedBefore[index] ||
                sameEntity<EntityKind::Player>(after.players, id))
                continue;
            cues.push_back(
                {
                    .sound = GameplaySound::ProtectionOff,
                    .triggerSeconds = seconds,
                    .source = { .position = positionOf(player.cell),
                                .entity =
                                    EntityTarget { EntityKind::Player, id },
                                .intensity = 0.8f },
                });
            break;
        }
    }
}

} // namespace sokoban
