#include "engine/GameplayAudioMotion.hpp"

#include "engine/Footfalls.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/Puzzle.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {
namespace {

constexpr float epsilon = 0.0001f;

struct MovingContact {
    const ActionScheduler::InFlight* action = nullptr;
    const ActionMotionTrack* track = nullptr;
};

MovingContact motionOf(
    const GameplayPresentation::EntityVisual& visual,
    std::span<const ActionScheduler::InFlight> actions)
{
    for (const auto& action : actions) {
        for (const auto& track : action.plan.presentation.motions) {
            if (!track.teleport && track.target == visual.target &&
                action.elapsedSeconds >= track.startSeconds &&
                action.elapsedSeconds <
                    track.startSeconds + track.durationSeconds &&
                length(track.from - visual.animationStart) < epsilon &&
                length(track.to - visual.animationEnd) < epsilon) {
                return { &action, &track };
            }
        }
    }
    return { };
}

bool carried(const MovingContact& contact)
{
    const auto& track = *contact.track;
    return std::ranges::any_of(
        contact.action->plan.presentation.motions,
        [&](const ActionMotionTrack& carrier) {
            const Vec3 offset = track.from - carrier.from;
            return carrier.target != track.target &&
                std::abs(offset.x) < epsilon && std::abs(offset.y) < epsilon &&
                (std::abs(offset.z - 1.0f) < epsilon ||
                 (carrier.target.kind == EntityKind::Minecart &&
                  std::abs(offset.z) < epsilon)) &&
                std::abs(carrier.startSeconds - track.startSeconds) < epsilon &&
                std::abs(carrier.durationSeconds - track.durationSeconds) <
                epsilon &&
                length((carrier.to - carrier.from) - (track.to - track.from)) <
                epsilon;
        });
}

bool groundContact(
    const Puzzle& puzzle,
    Vec3 position,
    const GameState* state = nullptr)
{
    if (std::abs(position.z - std::round(position.z)) > epsilon) return false;
    const GridPosition3 cell {
        static_cast<int>(std::lround(position.x)),
        static_cast<int>(std::lround(position.y)),
        static_cast<int>(std::lround(position.z)),
    };
    const auto support = puzzle.supportingTileAt(cell);
    if (!support || !tileTypeIsGround(*support)) return false;
    // Ice blocks become a floor in the unit's cell after falling. The static
    // puzzle no longer contains those movable blocks.
    if (state && std::ranges::any_of(state->movables, [&](const auto& movable) {
            return movable.type == TileType::Ice && movable.fallen &&
                movable.cell == cell;
        }))
        return false;
    // Ice and belts occupy the unit's own cell over its supporting terrain.
    if (puzzle.inBounds(cell)) {
        const TileType surface = puzzle.tileAt(cell.x, cell.y, cell.z);
        if (surface == TileType::Ice || tileTypeIsConveyor(surface))
            return false;
    }
    return true;
}

bool horizontalContact(
    const Puzzle& puzzle,
    const GameplayPresentation::EntityVisual& visual,
    const MovingContact& contact)
{
    if (!contact.track || contact.action->plan.reversed || contact.action->silentReset || !visual.moving ||
        contact.track->arcHeight > epsilon)
        return false;
    const Vec3 delta = contact.track->to - contact.track->from;
    // The horizontal part of a step off a ledge still has ground contact.
    // Its falling part, vertical travel, and rising platform travel do not.
    return std::abs(delta.x) + std::abs(delta.y) > epsilon &&
        delta.z <= epsilon &&
        std::abs(visual.renderPosition.z - contact.track->from.z) < epsilon &&
        !carried(contact) &&
        groundContact(
               puzzle, visual.renderPosition, &contact.action->plan.before);
}

} // namespace

void walkingHeroesOnGround(
    const Puzzle& puzzle,
    const GameplayPresentation& presentation,
    std::span<const ActionScheduler::InFlight> actions,
    std::vector<uint64_t>& heroes)
{
    heroesOnGround(puzzle, presentation, heroes);
    std::erase_if(heroes, [&](uint64_t id) {
        const auto hero = std::ranges::find_if(
            presentation.players(), [id](const auto& candidate) {
                return candidate.motion.target.id == id;
            });
        if (hero == presentation.players().end() ||
            !groundContact(puzzle, hero->motion.renderPosition))
            return true;
        // A final foot may land after displacement ends. The caller retains
        // stationary contacts only for heroes its pose tracker already follows.
        if (!hero->motion.moving) {
            return hero->animationUse != AnimationUse::PlayerIdle;
        }
        if (hero->animationUse != AnimationUse::PlayerMove &&
            hero->animationUse != AnimationUse::PlayerPush &&
            hero->animationUse != AnimationUse::PlayerPull)
            return true;
        const MovingContact contact = motionOf(hero->motion, actions);
        if (!horizontalContact(puzzle, hero->motion, contact)) return true;
        // A belt/ice ride can finish on ordinary ground. Its last half tile
        // remains a ride even after its centre crosses the surface boundary.
        if (!groundContact(
                puzzle, contact.track->from, &contact.action->plan.before))
            return true;
        const auto& before = contact.action->plan.before.players;
        for (std::size_t index = 0; index < before.size(); ++index) {
            if (resolvedEntityId(EntityKind::Player, before[index].id, index) ==
                id) {
                return before[index].dead || before[index].drowned ||
                    before[index].sliding.has_value();
            }
        }
        return true;
    });
}

bool stonesScrapingGround(
    const Puzzle& puzzle,
    const GameplayPresentation& presentation,
    std::span<const ActionScheduler::InFlight> actions)
{
    for (const auto& visual : presentation.movables()) {
        const MovingContact contact = motionOf(visual, actions);
        if (!horizontalContact(puzzle, visual, contact)) continue;
        const auto& before = contact.action->plan.before.movables;
        for (std::size_t index = 0; index < before.size(); ++index) {
            const auto& movable = before[index];
            if (resolvedEntityId(EntityKind::Movable, movable.id, index) ==
                    visual.target.id &&
                tileTypeIsStone(movable.type) && !movable.fallen &&
                !movable.dead) {
                return true;
            }
        }
    }
    return false;
}

MovementLoopState movementLoopState(
    const Puzzle& puzzle,
    const GameplayPresentation& presentation,
    std::span<const ActionScheduler::InFlight> actions)
{
    MovementLoopState loops;
    // Platform travel can be vertical. Share only action ownership/lifetime
    // checks with grounded horizontal motion, then apply its extra contact
    // rules to walking/sliding units below.
    const auto activeTrack = [&](const GameplayPresentation::EntityVisual& visual) {
        const auto contact = motionOf(visual, actions);
        if (!contact.track || !visual.moving || contact.action->plan.reversed ||
            contact.action->silentReset || contact.track->arcHeight > epsilon) return MovingContact {};
        return contact;
    };
    const auto activeMotion = [&](const GameplayPresentation::EntityVisual& visual) {
        const auto contact = activeTrack(visual);
        if (!contact.track) return MovingContact {};
        const auto delta = contact.track->to - contact.track->from;
        if (std::abs(delta.x) + std::abs(delta.y) <= epsilon ||
            std::abs(visual.renderPosition.z - contact.track->from.z) > epsilon ||
            carried(contact)) return MovingContact {};
        return contact;
    };
    for (const auto& cart : presentation.minecarts()) {
        loops.minecartTravel |= activeTrack(cart).track != nullptr;
    }
    for (const auto& elevator : presentation.elevators()) {
        loops.elevatorTravel |= activeTrack(elevator).track != nullptr;
    }
    const auto iceAt = [&](const GameState& state, Vec3 position) {
        const GridPosition3 cell {
            static_cast<int>(std::lround(position.x)), static_cast<int>(std::lround(position.y)),
            static_cast<int>(std::lround(position.z)),
        };
        return (puzzle.inBounds(cell) && puzzle.tileAt(cell.x, cell.y, cell.z) == TileType::Ice) ||
            std::ranges::any_of(state.movables, [&](const auto& unit) {
                return unit.type == TileType::Ice && unit.fallen && unit.cell == cell;
            });
    };
    const auto onWater = [&](Vec3 position) {
        const GridPosition3 cell {
            static_cast<int>(std::lround(position.x)), static_cast<int>(std::lround(position.y)),
            static_cast<int>(std::lround(position.z)),
        };
        return tileTypeIsWater(puzzle.supportingTileAt(cell).value_or(TileType::Air));
    };
    for (const auto& visual : presentation.movables()) {
        const auto contact = activeMotion(visual);
        if (!contact.track) continue;
        const auto& before = contact.action->plan.before.movables;
        for (std::size_t index = 0; index < before.size(); ++index) {
            const auto& unit = before[index];
            if (resolvedEntityId(EntityKind::Movable, unit.id, index) != visual.target.id ||
                unit.dead || unit.fallen) continue;
            loops.robotTravel |= tileTypeIsRobot(unit.type);
            loops.iceSlide |= unit.type == TileType::Ice ||
                iceAt(contact.action->plan.before, visual.renderPosition) ||
                (unit.sliding && iceAt(contact.action->plan.before, contact.track->from));
            loops.lilyDrift |= unit.type == TileType::LilyPad &&
                (onWater(visual.renderPosition) || onWater(contact.track->from));
            break;
        }
    }
    const auto slidingActor = [&](const GameplayPresentation::EntityVisual& visual,
                                  const auto& units, const MovingContact& contact) {
        for (std::size_t index = 0; index < units.size(); ++index) {
            const auto& unit = units[index];
            if (resolvedEntityId(visual.target.kind, unit.id, index) != visual.target.id || unit.dead) continue;
            loops.iceSlide |= iceAt(contact.action->plan.before, visual.renderPosition) ||
                (unit.sliding && iceAt(contact.action->plan.before, contact.track->from));
            break;
        }
    };
    for (const auto& hero : presentation.players()) {
        const auto contact = activeMotion(hero.motion);
        if (contact.track) slidingActor(hero.motion, contact.action->plan.before.players, contact);
    }
    for (const auto& enemy : presentation.enemies()) {
        const auto contact = activeMotion(enemy.motion);
        if (contact.track) slidingActor(enemy.motion, contact.action->plan.before.enemies, contact);
    }
    return loops;
}

} // namespace sokoban
