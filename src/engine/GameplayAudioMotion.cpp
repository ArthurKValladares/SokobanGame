#include "engine/GameplayAudioMotion.hpp"

#include "engine/Footfalls.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/MotionTracks.hpp"
#include "engine/Puzzle.hpp"
#include "engine/StateUnits.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {
namespace {

using EntityVisual = GameplayPresentation::EntityVisual;

// The stretch a visual is moving along, and the action that moves it.
struct Travel {
    const ActionPlan* plan = nullptr;
    const ActionMotionTrack* track = nullptr;

    explicit operator bool() const { return track != nullptr; }
};

// What an action really carries out now: not one that is being undone or a
// restart, and not a stone skipping through the air.
Travel activeTravel(const EntityVisual& visual, std::span<const ActionScheduler::InFlight> actions)
{
    if (!visual.moving) return {};
    for (const auto& action : actions) {
        for (const auto& track : action.plan.presentation.motions) {
            if (track.teleport || track.target != visual.target ||
                action.elapsedSeconds < track.startSeconds || action.elapsedSeconds >= endOf(track) ||
                length(track.from - visual.animationStart) >= trackEpsilon ||
                length(track.to - visual.animationEnd) >= trackEpsilon) {
                continue;
            }
            return action.plan.reversed || action.silentReset || track.arcHeight > trackEpsilon
                ? Travel {} : Travel { &action.plan, &track };
        }
    }
    return {};
}

// Movement along a surface, by the unit itself. The horizontal part of a step
// off a ledge counts; falling and riding a platform do not.
Travel surfaceTravel(const EntityVisual& visual, std::span<const ActionScheduler::InFlight> actions)
{
    const Travel travel = activeTravel(visual, actions);
    if (!travel) return {};
    const Vec3 delta = travel.track->to - travel.track->from;
    const bool onSurface = std::abs(delta.x) + std::abs(delta.y) > trackEpsilon &&
        std::abs(visual.renderPosition.z - travel.track->from.z) <= trackEpsilon &&
        !carried(*travel.track, travel.plan->presentation.motions);
    return onSurface ? travel : Travel {};
}

// Whether the surface at `position` is ice. Ice blocks become a floor in the
// unit's own cell after falling, which the static puzzle does not contain.
bool isIce(const Puzzle& puzzle, const GameState& state, Vec3 position)
{
    const GridPosition3 cell = nearestCell(position);
    return puzzle.tileAt(cell) == TileType::Ice ||
        std::ranges::any_of(state.movables, [&](const auto& unit) {
            return unit.type == TileType::Ice && unit.fallen && unit.cell == cell;
        });
}

// Ice and belts occupy the unit's own cell over its supporting terrain.
bool isBareGround(const Puzzle& puzzle, Vec3 position)
{
    if (std::abs(position.z - std::round(position.z)) > trackEpsilon) return false;
    const GridPosition3 cell = nearestCell(position);
    const auto support = puzzle.supportingTileAt(cell);
    const TileType surface = puzzle.tileAt(cell);
    return support && tileTypeIsGround(*support) && surface != TileType::Ice &&
        !tileTypeIsConveyor(surface);
}

// Movement that rubs over bare ground.
Travel groundTravel(const Puzzle& puzzle, const EntityVisual& visual,
    std::span<const ActionScheduler::InFlight> actions)
{
    const Travel travel = surfaceTravel(visual, actions);
    return travel && travel.track->to.z - travel.track->from.z <= trackEpsilon &&
            isBareGround(puzzle, visual.renderPosition) &&
            !isIce(puzzle, travel.plan->before, visual.renderPosition)
        ? travel : Travel {};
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
        const auto* hero = presentation.heroVisual(id);
        if (!hero || !isBareGround(puzzle, hero->motion.renderPosition)) return true;
        const AnimationUse use = hero->animationUse;
        // A final foot may land after displacement ends. The caller retains
        // stationary contacts only for heroes its pose tracker already follows.
        if (!hero->motion.moving) return use != AnimationUse::PlayerIdle;
        if (use != AnimationUse::PlayerMove && use != AnimationUse::PlayerPush &&
            use != AnimationUse::PlayerPull) {
            return true;
        }
        const Travel travel = groundTravel(puzzle, hero->motion, actions);
        // A belt/ice ride can finish on ordinary ground. Its last half tile
        // remains a ride even after its centre crosses the surface boundary.
        if (!travel || !isBareGround(puzzle, travel.track->from) ||
            isIce(puzzle, travel.plan->before, travel.track->from)) {
            return true;
        }
        const auto* before = rules::findUnit(travel.plan->before.players, id);
        return !before || before->dead || before->sliding.has_value();
    });
}

bool stonesScrapingGround(
    const Puzzle& puzzle,
    const GameplayPresentation& presentation,
    std::span<const ActionScheduler::InFlight> actions)
{
    return std::ranges::any_of(presentation.movables(), [&](const EntityVisual& visual) {
        const Travel travel = groundTravel(puzzle, visual, actions);
        const auto* stone = travel
            ? rules::findUnit(travel.plan->before.movables, visual.target.id) : nullptr;
        return stone && tileTypeIsStone(stone->type) && rules::isLive(*stone);
    });
}

MovementLoopState movementLoopState(
    const Puzzle& puzzle,
    const GameplayPresentation& presentation,
    std::span<const ActionScheduler::InFlight> actions)
{
    const auto anyTravels = [&](const std::vector<EntityVisual>& platforms) {
        return std::ranges::any_of(platforms,
            [&](const EntityVisual& visual) { return static_cast<bool>(activeTravel(visual, actions)); });
    };
    MovementLoopState loops {
        .minecartTravel = anyTravels(presentation.minecarts()),
        .elevatorTravel = anyTravels(presentation.elevators()),
    };
    // Calls `visit(unit, travel)` with what the travelling unit was as it set
    // off, unless it is off the board.
    const auto withTraveller = [&](const EntityVisual& visual, const auto& unitsOf, const auto& visit) {
        const Travel travel = surfaceTravel(visual, actions);
        const auto* unit = travel ? rules::findUnit(unitsOf(travel.plan->before), visual.target.id) : nullptr;
        if (!unit || !rules::isLive(*unit)) return;
        const auto onIce = [&](Vec3 position) { return isIce(puzzle, travel.plan->before, position); };
        loops.iceSlide |= onIce(visual.renderPosition) || (unit->sliding && onIce(travel.track->from));
        visit(*unit, travel);
    };
    const auto onWater = [&](const GameState& state, Vec3 position) {
        return tileTypeIsWater(
            rules::supportingTileAt(puzzle, state, nearestCell(position)).value_or(TileType::Air));
    };
    for (const EntityVisual& visual : presentation.movables()) {
        withTraveller(visual, [](const GameState& state) -> const auto& { return state.movables; },
            [&](const GameState::Movable& unit, const Travel& travel) {
                loops.robotTravel |= tileTypeIsRobot(unit.type);
                loops.iceSlide |= unit.type == TileType::Ice;
                loops.lilyDrift |= unit.type == TileType::LilyPad &&
                    (onWater(travel.plan->before, visual.renderPosition) ||
                        onWater(travel.plan->before, travel.track->from));
            });
    }
    const auto nothingMore = [](const auto&, const Travel&) {};
    for (const auto& hero : presentation.players()) {
        withTraveller(hero.motion,
            [](const GameState& state) -> const auto& { return state.players; }, nothingMore);
    }
    for (const auto& enemy : presentation.enemies()) {
        withTraveller(enemy.motion,
            [](const GameState& state) -> const auto& { return state.enemies; }, nothingMore);
    }
    return loops;
}

} // namespace sokoban
