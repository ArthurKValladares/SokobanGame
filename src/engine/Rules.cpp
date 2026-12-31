#pragma warning(disable:4996) // EXPERIMENT
#include "engine/Rules.hpp"

#include "engine/Beams.hpp"
#include "engine/ElevatorRoute.hpp"
#include "engine/Lookup.hpp"
#include "engine/StateUnits.hpp"
#include "engine/TileTypes.hpp"
#include "engine/TurretRayTrace.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace sokoban::rules {
namespace {

void applyPistonChanges(const Puzzle& puzzle, const GameState& before,
    GameState& after, bool* pressurePlateActivityChanged = nullptr,
    std::vector<PistonChange>* pistonChanges = nullptr,
    bool finishButtonPulse = false,
    std::vector<LightMove>* lightMoves = nullptr);

// Lets the turrets and the enemies answer to where Activate brought everyone.
void reactToActivation(const Puzzle& puzzle, const GameState& before, GameState& after,
    MirrorActivationPreview& activation);

// Lets everything come all the way down in the middle of another change.
void settleFalls(const Puzzle& puzzle, GameState& state,
    bool* pressurePlateActivityChanged, std::vector<LightMove>& lightMoves);

// Compare against the immutable input rather than copying every intermediate
// board. Once a physical plate differs, later reactions cannot undo the fact
// that this action changed a signal along the way. A beam is such a signal
// too: what it lights decides collision and survival along its whole path.
struct PressurePlateActivityTracker {
    const Puzzle& puzzle;
    const GameState& before;
    bool* changed = nullptr;
    // What the starting board's beams light, traced when first needed.
    mutable std::optional<std::vector<BeamCell>> litBefore {};

    void observe(const GameState& state) const
    {
        if (changed == nullptr || *changed) {
            return;
        }
        *changed = pressurePlateActivityChanged(puzzle, before, state);
        if (*changed || (!hasLiveBeamEmitter(before) && !hasLiveBeamEmitter(state))) {
            return;
        }
        if (!litBefore) {
            litBefore = traceBeams(puzzle, before).cells;
        }
        *changed = *litBefore != traceBeams(puzzle, state).cells;
    }
};

[[nodiscard]] MoveDirection oppositeDirection(MoveDirection direction)
{
    return rotateDirection(direction, 2);
}

// Neighbours across one tile edge, on the same layer.
bool besideCell(GridPosition3 a, GridPosition3 b)
{
    return a.z == b.z &&
        std::abs(int64_t { a.x } - b.x) + std::abs(int64_t { a.y } - b.y) == 1;
}

CharacterType characterOf(const Puzzle& puzzle, const GameState::Player& player)
{
    return player.character.value_or(puzzle.character());
}

bool hasAbility(
    const Puzzle& puzzle, const GameState::Player& player, CharacterAbility ability)
{
    return player.abilities(puzzle.character()).has(ability);
}

// A stretch that light takes a unit over at once: orange goes further down, and
// pink to the end of its beam.
struct LightJump {
    GridPosition3 from {};
    GridPosition3 to {};
    BeamColor color = BeamColor::Orange;
};

// How many layers of a fall to follow. A walk or a push only puts a unit over
// the edge, and everything then comes down one layer at a time.
inline constexpr int noLayer = 0;
inline constexpr int oneLayer = 1;
inline constexpr int allLayers = std::numeric_limits<int>::max();

struct FallResult {
    GridPosition3 cell {};
    bool fallen = false;
    // False when the fall ran out of layers in an all-air column. The cell
    // stops at the bottom layer so deaths can be saved and undone normally.
    bool supported = true;
    // What light did on the way, in order.
    std::vector<LightJump> jumps {};
    // Pink light keeps it in mid-air, because the end of its beam is taken.
    bool held = false;
    // Nothing holds it in `cell`: it goes on down from there.
    bool falling = false;

    // Whether something already holds the unit up where it is.
    [[nodiscard]] bool restsAt(GridPosition3 from) const
    {
        return supported && !fallen && !falling && cell == from;
    }
};

GridPosition3 riderLanding(GridPosition3 from, GridPosition3 to, GridPosition3 rider)
{
    return { to.x, to.y, to.z + rider.z - from.z };
}

// What falls did that the board does not show by itself.
struct FallImpacts {
    // Landed on by something that fell.
    std::vector<UnitAt> victims;
    // What the light did, for the presentation.
    std::vector<LightMove> lightMoves;

    // `riders` have not moved yet from where they stand over `from`.
    void record(const GameState& state, UnitAt unit, const FallResult& fall,
        std::span<const UnitAt> riders = {}, GridPosition3 from = {})
    {
        for (const LightJump& jump : fall.jumps) {
            const auto add = [&](UnitAt moved, int height) {
                lightMoves.push_back({ { moved.kind, unitId(state, moved) },
                    { jump.from.x, jump.from.y, jump.from.z + height },
                    { jump.to.x, jump.to.y, jump.to.z + height }, jump.color });
            };
            add(unit, 0);
            for (const UnitAt rider : riders) add(rider, unitCell(state, rider).z - from.z);
        }
    }

    void append(const FallImpacts& other)
    {
        victims.insert(victims.end(), other.victims.begin(), other.victims.end());
        lightMoves.insert(lightMoves.end(), other.lightMoves.begin(), other.lightMoves.end());
    }
};

void setUnitCell(GameState& state, UnitAt unit, GridPosition3 cell)
{
    visitUnit(state, unit, [&](auto& stored) {
        stored.cell = cell;
        if constexpr (requires { stored.enteredWardrobe; }) {
            stored.enteredWardrobe.reset();
        }
    });
}

void stopUnit(GameState& state, UnitAt unit)
{
    visitUnit(state, unit, [](auto& stored) { stored.sliding.reset(); });
}

void rotateUnit(GameState& state, UnitAt unit, int turns)
{
    visitUnit(state, unit, [&](auto& stored) {
        stored.quarterTurns = addQuarterTurns(stored.quarterTurns, turns);
        if constexpr (requires { stored.facing; }) {
            if (stored.facing) stored.facing = rotateDirection(*stored.facing, turns);
        }
    });
}

// Whether a mirror lies in the water under `cell` that a unit of that kind breaks: it sinks
// in the mirror's place. A thing breaks any mirror there. A vertical one holds a hero or an
// enemy.
bool breaksMirrorIn(const GameState& state, GridPosition3 cell, EntityKind kind)
{
    const auto* sunk = fallenMovableAt(state, cell);
    return sunk != nullptr && tileTypeIsMirror(sunk->type) &&
        (kind == EntityKind::Movable || !tileTypeIsVerticalMirror(sunk->type));
}

// On land only heroes break a mirror, and only a level one.
bool heroBreaks(const GameState::Movable& unit)
{
    return tileTypeIsMirror(unit.type) && !tileTypeIsVerticalMirror(unit.type);
}

void killUnit(GameState& state, UnitAt unit);

// Puts a unit where its fall ended, sunk or dead as the fall says.
void landUnit(GameState& state, UnitAt unit, const FallResult& fall)
{
    if (fall.fallen) {
        for (auto& mirror : state.movables) {
            if (mirror.fallen && mirror.cell == fall.cell && tileTypeIsMirror(mirror.type)) mirror.dead = true;
        }
    }
    // A hero comes down into the place of the mirror that broke underfoot.
    if (unit.kind == EntityKind::Player) {
        const auto broken = liveIndexAt(state.movables, fall.cell);
        if (broken && heroBreaks(state.movables[*broken])) {
            killUnit(state, { EntityKind::Movable, *broken });
        }
    }
    visitUnit(state, unit, [&](auto& stored) {
        stored.cell = fall.cell;
        if constexpr (requires { stored.fallen; }) {
            stored.fallen = fall.fallen;
            stored.dead = !fall.supported;
        } else {
            stored.drowned = fall.fallen;
            stored.dead = fall.fallen || !fall.supported;
        }
    });
}

// Bodies stay in their cells. Dead enemies and turrets stop blocking and
// rendering, and dead heroes stop supporting other units.
void killUnit(GameState& state, UnitAt unit)
{
    visitUnit(state, unit, [](auto& stored) {
        stored.dead = true;
        stored.sliding.reset();
        if constexpr (requires { stored.drowned; }) {
            stored.drowned = false;
        }
    });
}

// Pink light with an open end carries a unit off the board, and with it what
// that unit carries.
void loseToVoid(GameState& state, UnitAt unit, std::span<const UnitAt> riders, GridPosition3 beyond)
{
    const auto lose = [&](UnitAt lost) {
        setUnitCell(state, lost, { beyond.x, beyond.y, 0 });
        killUnit(state, lost);
    };
    lose(unit);
    std::ranges::for_each(riders, lose);
}

// Whether a unit of one kind lies in `cell`, live or sunk.
template <typename Unit>
bool anyBodyAt(const std::vector<Unit>& units, GridPosition3 cell)
{
    return std::ranges::any_of(
        units, [&](const Unit& unit) { return unit.cell == cell && !unit.dead; });
}

// Anything at all in `cell`, including fallen units filling water. A cell an
// elevator moves through must hold none of it.
bool anyUnitIn(const GameState& state, GridPosition3 cell)
{
    return anyBodyAt(state.players, cell) || anyBodyAt(state.movables, cell) ||
        anyBodyAt(state.enemies, cell);
}

std::vector<UnitAt> liveUnitsAt(const GameState& state, GridPosition3 cell)
{
    std::vector<UnitAt> result;
    if (const auto first = liveUnitAt(state, cell)) result.push_back(*first);
    // Engineer and gem are the only permitted shared-cell pair.
    if (!result.empty() && result.front().kind == EntityKind::Player) {
        for (std::size_t i = 0; i < state.movables.size(); ++i) {
            const auto& movable = state.movables[i];
            if (isLive(movable) && movable.type == TileType::Gem && movable.cell == cell) {
                result.push_back({ EntityKind::Movable, i });
            }
        }
    }
    return result;
}

// Whether what is in the cell above stands on this one.
bool isFloor(const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    return tileTypeIsSolidBlock(liveTileAt(puzzle, state, cell)) || puzzle.hasGrate(cell);
}

std::vector<UnitAt> stackAbove(const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    std::vector<UnitAt> riders;
    for (;;) {
        // What stands on a grate is not on the unit below it.
        if (puzzle.hasGrate(cell)) return riders;
        ++cell.z;
        const auto occupants = liveUnitsAt(state, cell);
        // A platform supports its own load even when a unit walks directly
        // underneath it. That load must stay behind when the unit leaves. A
        // tree needs no support at all.
        if (occupants.empty() ||
            contains(state.elevators, cell, &GameState::Elevator::cell) ||
            (occupants.front().kind == EntityKind::Movable &&
                state.movables[occupants.front().index].type == TileType::Tree)) {
            return riders;
        }
        riders.insert(riders.end(), occupants.begin(), occupants.end());
    }
}

// The nearest hero holding up `cell` through a contiguous stack.
std::optional<std::size_t> supportingHero(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    for (auto unit = liveUnitAt(state, cell); unit; unit = liveUnitAt(state, cell)) {
        if (unit->kind == EntityKind::Player) {
            return unit->index;
        }
        if (minecartPlatformAt(puzzle, state, cell) || elevatorPlatformAt(puzzle, state, cell)) {
            break;
        }
        --cell.z;
        if (isFloor(puzzle, state, cell)) {
            break;
        }
    }
    return std::nullopt;
}

// An escaping sightline only needs to visit authored terrain (including
// portals) and the units it can encounter, even though the air is unbounded.
struct RayBounds {
    GridPosition3 min {};
    GridPosition3 max {};

    explicit RayBounds(const Puzzle& puzzle)
        : max { static_cast<int>(puzzle.width()) - 1,
              static_cast<int>(puzzle.height()) - 1, static_cast<int>(puzzle.depth()) }
    {
    }

    void include(GridPosition3 cell)
    {
        min.x = std::min(min.x, cell.x);
        min.y = std::min(min.y, cell.y);
        max.x = std::max(max.x, cell.x);
        max.y = std::max(max.y, cell.y);
        max.z = std::max(max.z, cell.z);
    }

    [[nodiscard]] bool contains(GridPosition3 cell) const
    {
        return cell.x >= min.x && cell.y >= min.y && cell.z >= min.z &&
            cell.x <= max.x && cell.y <= max.y && cell.z <= max.z;
    }
};

// A push, pull or swap can replace the departing unit in the same micro-step.
// Its floor is gone all the same.
void crumbleFloorOnDeparture(const Puzzle& puzzle, GameState& state, GridPosition3 from)
{
    if (puzzle.supportingTileAt(from) != TileType::CrumblingFloor ||
        elevatorPlatformAt(puzzle, state, from) || minecartPlatformAt(puzzle, state, from)) {
        return;
    }
    const GridPosition3 floor { from.x, from.y, from.z - 1 };
    auto& broken = state.crumbledFloors;
    const auto place = std::ranges::lower_bound(broken, gridOrder(floor), {}, gridOrder);
    if (place != broken.end() && *place == floor) return;
    broken.insert(place, floor);
}

bool isIceFloor(const Puzzle& puzzle, const GameState& state, GridPosition3 position)
{
    if (!puzzle.inBounds(position)) {
        return false;
    }
    if (puzzle.tileAt(position) == TileType::Ice) {
        return true;
    }
    const auto* sunken = fallenMovableAt(state, position);
    return sunken != nullptr && sunken->type == TileType::Ice;
}

// Whether the edge between two neighbours on the same layer is closed, by a
// fence or by the roots that enclose either cell.
bool closedBetween(const Puzzle& puzzle, const GameState& state, GridPosition3 a, GridPosition3 b)
{
    return puzzle.hasFenceBetween(a, b) ||
        (besideCell(a, b) && (treeRootedIn(puzzle, state, a) || treeRootedIn(puzzle, state, b)));
}

// A fence obstructs a physical step, never occupancy or a ray. Climbing
// onto a ledge or a lily pad also crosses the edge at the upper height.
bool crossesFence(
    const Puzzle& puzzle, const GameState& state, GridPosition3 from, GridPosition3 entry)
{
    return closedBetween(puzzle, state, from, { entry.x, entry.y, from.z }) ||
        (entry.z > from.z &&
            (closedBetween(puzzle, state, { from.x, from.y, entry.z }, entry) ||
                puzzle.hasGrate(from) || puzzle.hasGrate({ entry.x, entry.y, from.z })));
}

// The sides of a wardrobe are closed to heroes on their way in and out.
// Everything else goes through them.
bool crossesWardrobeSide(const Puzzle& puzzle, GridPosition3 from, GridPosition3 entry)
{
    if (puzzle.wardrobes().empty() || (from.x == entry.x && from.y == entry.y)) return false;
    const MoveDirection along = from.x == entry.x ? MoveDirection::Down : MoveDirection::Right;
    return std::ranges::any_of(std::array { from, entry }, [&](GridPosition3 cell) {
        return puzzle.wardrobeAt(cell) && !leadsThroughWardrobe(puzzle, cell, along);
    });
}

bool crossesClosedEdge(const Puzzle& puzzle, const GameState& state,
    GridPosition3 from, GridPosition3 entry, EntityKind kind)
{
    return crossesFence(puzzle, state, from, entry) ||
        (kind == EntityKind::Player && crossesWardrobeSide(puzzle, from, entry));
}

bool edgeBlocksStep(const Puzzle& puzzle, const GameState& state,
    GridPosition3 from, GridPosition3 entry, UnitAt unit)
{
    if (!crossesClosedEdge(puzzle, state, from, entry, unit.kind)) return false;
    // Like going through a wall, crossing such an edge needs green light at
    // both ends. It can border open floor, so neither cell need be solid.
    if (!unitIsOrganic(state, unit) || !hasLiveBeamEmitter(state)) return true;
    const auto trace = traceBeams(puzzle, state);
    return !beamLights(trace, from, BeamColor::Green) ||
        !beamLights(trace, entry, BeamColor::Green);
}

bool canStartSlide(const Puzzle& puzzle, const GameState& state, GridPosition3 from,
    MoveDirection direction, int stepDistance, UnitAt unit)
{
    if (const auto portal = puzzle.portalCrossing(from, directionOffset(direction))) {
        return cellAllowsEntity(puzzle, state, portal->exit);
    }
    if (unitIsOrganic(state, unit)) {
        if (const auto end = beamTeleportTarget(puzzle, state, from, direction)) {
            return end->lethal || (end->cell != from && (cellAllowsEntity(puzzle, state, end->cell) ||
                beamAdmits(puzzle, state, from, end->cell)));
        }
    }
    const auto next = movementTarget(from, direction, stepDistance);
    return !edgeBlocksStep(puzzle, state, from, next, unit) &&
        cellAllowsEntity(puzzle, state, next);
}

// A gem underfoot does not block an Engineer.
std::optional<std::size_t> movableBlockingPlayerAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell,
    std::size_t playerIndex)
{
    const auto movable = liveIndexAt(state.movables, cell);
    return movable && state.movables[*movable].type == TileType::Gem &&
            characterOf(puzzle, state.players[playerIndex]) == CharacterType::Engineer
        ? std::nullopt : movable;
}

// What light makes of the falls of a unit. It is traced once, and only for a
// unit that it can matter to.
class FallingLight {
public:
    FallingLight(const Puzzle& puzzle, const GameState& state, UnitAt unit)
        : puzzle_(puzzle)
        , state_(state)
        , organic_(unitIsOrganic(state, unit))
    {
        visitUnit(state, unit, [&](const auto& stored) {
            if (stored.tumbling) tumblesIn_ = stored.cell;
        });
    }

    // Whether the unit falls there though something holds it.
    [[nodiscard]] bool tumblesIn(GridPosition3 cell) const { return tumblesIn_ == cell; }

    // The lowest floor holds in any light: there is nothing under it.
    [[nodiscard]] bool admits(GridPosition3 from, GridPosition3 to)
    {
        return to.z > 0 && uses(BeamColor::Green) &&
            (cellIsBeamTerrain(puzzle_, state_, to) || puzzle_.hasGrate(to)) &&
            beamAdmits(trace(), from, to);
    }

    [[nodiscard]] int stepDistance(GridPosition3 cell)
    {
        return uses(BeamColor::Orange) ? orangeStepDistance(trace(), cell) : 1;
    }

    // Where a pink beam that goes straight up or down through `cell` takes a
    // unit that falls there.
    [[nodiscard]] std::optional<HeroMovementTarget> end(GridPosition3 cell)
    {
        return uses(BeamColor::Pink)
            ? beamTeleportTarget(trace(), cell, LightDirection(GridPosition3 { 0, 0, -1 }))
            : std::nullopt;
    }

    // Whether that beam goes through the terrain in `cell`, or up or down from
    // a mirror that lies in the water there.
    [[nodiscard]] bool shinesThrough(GridPosition3 cell)
    {
        if (!uses(BeamColor::Pink)) return false;
        const auto* sunk = fallenMovableAt(state_, { cell.x, cell.y, cell.z + 1 });
        const bool mirror = sunk != nullptr && tileTypeIsMirror(sunk->type);
        return std::ranges::any_of(trace().cells, [&](const BeamCell& lit) {
                return lit.color == BeamColor::Pink && lit.terrain && lit.direction.vertical() &&
                    lit.cell == cell;
            }) ||
            (mirror && std::ranges::any_of(trace().segments, [&](const BeamSegment& run) {
                return run.color == BeamColor::Pink && run.direction.vertical() &&
                    (run.from == cell || (run.to == cell && run.end == BeamEnd::Mirror));
            }));
    }

private:
    [[nodiscard]] bool uses(BeamColor color) const
    {
        return organic_ && hasLiveBeamEmitter(state_, color);
    }

    [[nodiscard]] const BeamTrace& trace()
    {
        if (!trace_) trace_ = traceBeams(puzzle_, state_);
        return *trace_;
    }

    const Puzzle& puzzle_;
    const GameState& state_;
    bool organic_;
    std::optional<GridPosition3> tumblesIn_;
    std::optional<BeamTrace> trace_;
};

// Walks an entity down from `position` until something can hold it. Units
// fall identically apart from who counts as an occupying blocker below, which
// `occupiedBelow` supplies.
//
// Light acts on a fall in each cell that it lights. Green lets the unit through
// the terrain below it. Orange takes it several layers at once, over whatever
// is between, as a longer step does. Pink takes it to the end of a beam that
// goes up or down, and it falls on from there. A unit that stands on something
// is not falling, except on terrain that pink light goes up or down through, and
// on a mirror that turns pink light up or down: the light takes it from there. When orange light finds no room below, the unit falls
// on in the ordinary way, onto the first thing that holds it. When anything is at
// the end of a pink beam, the only way along the light is blocked, and the unit
// stays where it is, in mid-air. Orange light holds a unit up over open water, where
// a fall of two layers has nowhere to end. Only live units occupy a cell: what sank fills
// the water below its own cell, so a fall ends in that cell and not above it.
//
// A level mirror does not hold a hero, who falls on into its place. The bars of a grate
// over the mirror do. `kind` is what falls.
//
// `layers` is how far to follow it. A jump by light counts as one layer.
template <typename OccupiedBelow>
FallResult fallTarget(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 position,
    OccupiedBelow occupiedBelow,
    FallingLight light,
    int layers,
    EntityKind kind,
    bool floats = false)
{
    GridPosition3 current = position;
    // Where this drop began: at `position`, or at the end of a pink beam.
    GridPosition3 top = position;
    std::vector<LightJump> jumps;
    const auto hasPlatform = [&](GridPosition3 cell) {
        return elevatorPlatformAt(puzzle, state, cell) || minecartPlatformAt(puzzle, state, cell);
    };
    const auto open = [&](GridPosition3 target) {
        return !occupiedBelow(target) &&
            (cellAllowsEntity(puzzle, state, target) || light.admits(current, target));
    };
    const auto breaksUnderfoot = [&](GridPosition3 below) {
        const auto mirror = kind == EntityKind::Player ? liveIndexAt(state.movables, below) : std::nullopt;
        return mirror && heroBreaks(state.movables[*mirror]);
    };
    const auto occupiedFloor = [&](GridPosition3 below) {
        return occupiedBelow(below) && !breaksUnderfoot(below);
    };
    // Where pink light takes the unit from here. A beam takes it along once: two
    // of them could otherwise pass it back and forth for ever.
    const auto pinkEnd = [&]() -> std::optional<HeroMovementTarget> {
        const auto end = light.end(current);
        const bool used = std::ranges::any_of(jumps, [&](const LightJump& jump) {
            return jump.color == BeamColor::Pink && jump.from == current;
        });
        return end && end->cell != current && !used ? end : std::nullopt;
    };
    // Whether orange light may act. Once it has found no room, the unit falls
    // in the ordinary way until it is out of that light.
    bool strides = true;
    const auto stride = [&] {
        const int distance = light.stepDistance(current);
        if (distance <= 1) {
            strides = true;
            return false;
        }
        const GridPosition3 target { current.x, current.y, current.z - distance };
        // Platforms close the way up and down, to light as to units, and the
        // bars of a grate stop a fall however long it is.
        bool clear = strides && target.z >= 0 && open(target) && !puzzle.hasGrate(target);
        for (int z = current.z - 1; clear && z > target.z; --z) {
            const GridPosition3 between { current.x, current.y, z };
            clear = !hasPlatform(between) && !puzzle.hasGrate(between);
        }
        strides = clear;
        if (!clear) return false;
        jumps.push_back({ current, target, BeamColor::Orange });
        current = target;
        --layers;
        return true;
    };
    // One layer at a time, a unit that something holds where it came to is
    // still falling as far as orange light goes, which takes it over that.
    const auto goesOverSupport = [&] {
        return layers <= 0 && current != top && !pinkEnd() && stride();
    };
    for (;;) {
        // A minecart is a low platform inside its rail cell, so a unit occupying
        // that same cell is supported even when the rail is on the bottom layer.
        // An elevator catches a fall at its own height, including the bottom
        // layer. An occupied platform still stops a falling unit one cell above.
        if (((current == top || layers <= 0) && minecartPlatformAt(puzzle, state, current)) ||
            elevatorPlatformAt(puzzle, state, current)) {
            return { .cell = current, .jumps = std::move(jumps) };
        }
        if (current.z <= 0) break;
        // Pink goes before orange, as it does for a step.
        if (current != top && layers > 0 && !pinkEnd() && stride()) continue;
        const GridPosition3 below { current.x, current.y, current.z - 1 };
        const TileType support = liveTileAt(puzzle, state, below);
        const auto taken = [&] {
            const auto end = light.tumblesIn(current) || light.shinesThrough(below)
                ? pinkEnd() : std::nullopt;
            static const bool X2 = std::getenv("SOK_X2") != nullptr;
            if (X2 && !light.tumblesIn(current)) return false;
            static const bool X1 = std::getenv("SOK_X1") != nullptr;
            static const bool X3 = std::getenv("SOK_X3") != nullptr;
            static const char* const logTo = std::getenv("SOK_LOG");
            if (logTo && end && end->lethal) if (FILE* f = std::fopen(logTo, "a")) {
                std::fprintf(f, "%d,%d,%d kind %d low %d occ %d\n", current.x, current.y, current.z, int(kind), int(below.z), int(occupiedFloor(below)));
                std::fclose(f);
            }
            if (!end || (end->lethal && xy(end->cell) == xy(current) && !(X3 || (X1 && light.tumblesIn(current))))) return false;
            // What stands there holds it when nothing fits at the other end.
            return !occupiedFloor(below) || end->lethal || open(end->cell);
        };
        const bool passable =
            (!occupiedFloor(below) && light.admits(current, below)) || taken();

        if ((occupiedFloor(below) || isFloor(puzzle, state, below)) && !passable) {
            if (goesOverSupport()) continue;
            return { .cell = current, .jumps = std::move(jumps) };
        }
        if (tileTypeIsWater(support) && !passable) {
            if (goesOverSupport()) continue;
            return {
                .cell = current,
                .fallen = !floats && light.stepDistance(current) <= 1 &&
                    (isUnfilledWater(puzzle, state, current) || breaksMirrorIn(state, current, kind)),
                .jumps = std::move(jumps),
            };
        }
        if (!passable && !cellAllowsEntity(puzzle, state, below)) {
            if (goesOverSupport()) continue;
            return { .cell = current, .jumps = std::move(jumps) };
        }
        // Nothing holds it, so it falls from here. Light does not take a hero who walks
        // onto a mirror that breaks, only one whom a mirror has just put there.
        const auto end = breaksUnderfoot(below) && !light.tumblesIn(current) ? std::nullopt : pinkEnd();
        if (end && !end->lethal && !open(end->cell)) {
            return { .cell = current, .jumps = std::move(jumps), .held = true };
        }
        if (layers <= 0) {
            return { .cell = current, .jumps = std::move(jumps), .falling = true };
        }
        if (end) {
            if (end->lethal && (std::getenv("SOK_X1") || xy(end->cell) != xy(current))) {
                jumps.push_back({ current, end->cell, BeamColor::Pink });
                return { .cell = { end->cell.x, end->cell.y, 0 }, .supported = false,
                    .jumps = std::move(jumps) };
            }
            // Straight down through an open end is where it falls anyway.
            if (!end->lethal && open(end->cell)) {
                jumps.push_back({ current, end->cell, BeamColor::Pink });
                current = top = end->cell;
                strides = true;
                --layers;
                continue;
            }
        }
        if (current == top && stride()) continue;
        current = below;
        --layers;
    }

    const bool leaves = layers > 0;
    return { .cell = current, .supported = !leaves, .jumps = std::move(jumps),
        .falling = !leaves };
}

FallResult unprotectedPlayerFallTarget(
    const Puzzle& puzzle,
    const GameState& state,
    std::size_t playerIndex,
    GridPosition3 position,
    int layers = allLayers)
{
    return fallTarget(puzzle, state, position, [&](GridPosition3 below) {
        return liveIndexAt(state.movables, below) || liveIndexAt(state.enemies, below) ||
            liveIndexAt(state.players, below, playerIndex);
    }, FallingLight(puzzle, state, { EntityKind::Player, playerIndex }), layers, EntityKind::Player);
}

FallResult playerFallTarget(
    const Puzzle& puzzle,
    const GameState& state,
    std::size_t playerIndex,
    GridPosition3 position,
    int layers = allLayers)
{
    const auto isProtected = [&](const GameState& board) {
        return clericGravityProtection(puzzle, board)[playerIndex] != 0;
    };
    if (std::ranges::any_of(state.players, [&](const auto& player) {
            return isLive(player) && hasAbility(puzzle, player, CharacterAbility::ProtectionAura);
        })) {
        // Query the landing board: entering an attack activates protection,
        // while leaving its range cannot carry protection into an empty gap.
        bool held = false;
        if (state.players[playerIndex].cell == position) {
            held = isProtected(state);
        } else {
            GameState landing = state;
            landing.players[playerIndex].cell = position;
            held = isProtected(landing);
        }
        if (held) {
            return { .cell = position };
        }
    }
    return unprotectedPlayerFallTarget(puzzle, state, playerIndex, position, layers);
}

FallResult movableFallTarget(const Puzzle& puzzle, const GameState& state,
    std::size_t movableIndex, GridPosition3 position, int layers = allLayers)
{
    const bool floats = state.movables[movableIndex].type == TileType::LilyPad;
    return fallTarget(puzzle, state, position, [&](GridPosition3 below) {
        return liveIndexAt(state.movables, below, movableIndex) ||
            liveIndexAt(state.players, below) || liveIndexAt(state.enemies, below);
    }, FallingLight(puzzle, state, { EntityKind::Movable, movableIndex }), layers, EntityKind::Movable, floats);
}

FallResult enemyFallTarget(
    const Puzzle& puzzle,
    const GameState& state,
    std::size_t enemyIndex,
    GridPosition3 position,
    int layers = allLayers)
{
    return fallTarget(puzzle, state, position, [&](GridPosition3 below) {
        return liveIndexAt(state.enemies, below, enemyIndex) ||
            liveIndexAt(state.movables, below) || liveIndexAt(state.players, below);
    }, FallingLight(puzzle, state, { EntityKind::Enemy, enemyIndex }), layers, EntityKind::Enemy);
}

FallResult unitFallTarget(const Puzzle& puzzle, const GameState& state, UnitAt unit,
    GridPosition3 position, int layers = allLayers)
{
    switch (unit.kind) {
    case EntityKind::Player: return playerFallTarget(puzzle, state, unit.index, position, layers);
    case EntityKind::Enemy: return enemyFallTarget(puzzle, state, unit.index, position, layers);
    default: return movableFallTarget(puzzle, state, unit.index, position, layers);
    }
}

// Whether a stone goes over the water below it: it stays up for as long as it
// keeps going.
bool skipsOverWater(const Puzzle& puzzle, const GameState& state, UnitAt unit)
{
    if (unit.kind != EntityKind::Movable) return false;
    const auto& stone = state.movables[unit.index];
    return stone.sliding && tileTypeIsSkippingStone(stone.type) &&
        isUnfilledWater(puzzle, state, stone.cell);
}

// Whether a live unit stays in its cell without a closer look. Most stand on
// solid ground, which only green and pink light open.
bool standsFirm(const Puzzle& puzzle, const GameState& state, UnitAt unit)
{
    const GridPosition3 cell = unitCell(state, unit);
    const bool onGround = cell.z > 0 && !hasLiveBeamEmitter(state, BeamColor::Green) &&
        !hasLiveBeamEmitter(state, BeamColor::Pink) &&
        isFloor(puzzle, state, { cell.x, cell.y, cell.z - 1 });
    return onGround || isUnitLocked(puzzle, state, cell) || skipsOverWater(puzzle, state, unit);
}

// What becomes of a live unit in its cell within one layer.
FallResult nextFall(const Puzzle& puzzle, const GameState& state, UnitAt unit)
{
    const GridPosition3 cell = unitCell(state, unit);
    if (standsFirm(puzzle, state, unit)) return { .cell = cell };
    return unitFallTarget(puzzle, state, unit, cell, oneLayer);
}

// Whether a stone that has just come to its cell goes on in its direction: over
// water, or down through the air until it meets some.
bool keepsHeading(const Puzzle& puzzle, const GameState& state,
    const GameState::Movable& stone, const FallResult& fall)
{
    return tileTypeIsSkippingStone(stone.type) &&
        (fall.falling || isUnfilledWater(puzzle, state, fall.cell));
}

bool isFalling(const Puzzle& puzzle, const GameState& state, UnitAt unit)
{
    return isLive(state, unit) && !standsFirm(puzzle, state, unit) &&
        !nextFall(puzzle, state, unit).restsAt(unitCell(state, unit));
}

bool turretHasLineOfSight(const Puzzle& puzzle, const GameState& state, GridPosition3 turret,
    MoveDirection direction, GridPosition3 target, std::vector<TurretRaySegment>* segments = nullptr);

// Whether an enemy hits the heroes within its reach. One that lost its footing
// is on its way down before it can.
bool canStrike(const Puzzle& puzzle, const GameState& state, const GameState::Enemy& enemy)
{
    const auto index = static_cast<std::size_t>(&enemy - state.enemies.data());
    return isLive(enemy) && !isFalling(puzzle, state, UnitAt { EntityKind::Enemy, index });
}

// Calls `visit(enemy, foe)` for every live enemy and each enemy or turret it
// stands beside with the way open, until one returns true. Such neighbours
// fight at once: the
// enemies kill each other, and an enemy kills the turret, which only takes the
// enemy with it when it points that way. Two enemies are visited both ways.
template <typename Visitor>
bool visitEnemyFoes(const Puzzle& puzzle, const GameState& state, Visitor visit)
{
    const auto fights = [&](GridPosition3 enemy, GridPosition3 foe) {
        return besideCell(enemy, foe) && !closedBetween(puzzle, state, enemy, foe);
    };
    for (std::size_t i = 0; i < state.enemies.size(); ++i) {
        if (!isLive(state.enemies[i])) continue;
        const GridPosition3 cell = state.enemies[i].cell;
        for (std::size_t foe = 0; foe < state.enemies.size(); ++foe) {
            if (isLive(state.enemies[foe]) && fights(cell, state.enemies[foe].cell) &&
                visit(i, UnitAt { EntityKind::Enemy, foe })) {
                return true;
            }
        }
        for (std::size_t foe = 0; foe < state.movables.size(); ++foe) {
            const GameState::Movable& turret = state.movables[foe];
            if (tileTypeIsTurret(turret.type) && isLive(turret) && fights(cell, turret.cell) &&
                visit(i, UnitAt { EntityKind::Movable, foe })) {
                return true;
            }
        }
    }
    return false;
}

void resolveEnemyAttacks(const Puzzle& puzzle, GameState& state)
{
    const auto protectedPlayers = clericAttackProtection(puzzle, state);
    std::vector<UnitAt> struck;
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        const GameState::Player& player = state.players[i];
        if (!player.dead && !protectedPlayers[i] &&
            !hasAbility(puzzle, player, CharacterAbility::AttackImmunity) &&
            std::ranges::any_of(state.enemies, [&](const GameState::Enemy& enemy) {
                return enemyReaches(puzzle, state, enemy.cell, player.cell) &&
                    canStrike(puzzle, state, enemy);
            })) {
            struck.push_back({ EntityKind::Player, i });
        }
    }
    visitEnemyFoes(puzzle, state, [&](std::size_t enemy, UnitAt foe) {
        struck.push_back(foe);
        if (foe.kind == EntityKind::Movable) {
            const auto direction = turretDirection(state.movables[foe.index]);
            const GridPosition3 target = state.enemies[enemy].cell;
            if (direction && turretHasLineOfSight(
                    puzzle, state, state.movables[foe.index].cell, *direction, target)) {
                struck.push_back({ EntityKind::Enemy, enemy });
            }
        }
        return false;
    });
    for (const UnitAt unit : struck) {
        if (isLive(state, unit)) killUnit(state, unit);
    }
}

// Where a hero on a ladder climbs to: the top of the ground block ahead.
std::optional<GridPosition3> playerLadderClimbTarget(
    const Puzzle& puzzle,
    const GameState& state,
    std::size_t playerIndex,
    MoveDirection direction,
    int stepDistance)
{
    const GridPosition3 ladder = state.players[playerIndex].cell;
    const GridPosition3 ledge = movementTarget(ladder, direction, stepDistance);
    if (puzzle.tileAt(ladder) != TileType::Ladder || !tileTypeIsGround(puzzle.tileAt(ledge))) {
        return std::nullopt;
    }
    const GridPosition3 top { ledge.x, ledge.y, ledge.z + 1 };
    if (!cellAllowsEntity(puzzle, state, top) ||
        movableBlockingPlayerAt(puzzle, state, top, playerIndex) ||
        liveIndexAt(state.players, top) || liveIndexAt(state.enemies, top)) {
        return std::nullopt;
    }
    return top;
}

// How a hero that goes from one cell to the next meets the wardrobes in both. It
// changes places with the character in the first one when it leaves the way it
// came in, which is through the wardrobe. `wasInside` is its enteredWardrobe
// from before the step, and `arriving` differs from `leaving` past a portal.
void passWardrobes(const Puzzle& puzzle, GameState& state, std::size_t playerIndex,
    GridPosition3 from, std::optional<MoveDirection> wasInside,
    MoveDirection leaving, MoveDirection arriving)
{
    GameState::Player& player = state.players[playerIndex];
    player.enteredWardrobe.reset();
    if (player.dead) return;
    const auto passed = std::ranges::find(state.wardrobes, from, &GameState::Wardrobe::cell);
    if (passed != state.wardrobes.end() && wasInside == leaving) {
        player.character = std::exchange(passed->character, characterOf(puzzle, player));
    }
    if (contains(state.wardrobes, player.cell, &GameState::Wardrobe::cell) &&
        leadsThroughWardrobe(puzzle, player.cell, arriving)) {
        player.enteredWardrobe = arriving;
    }
}

// Moves what a unit carries along with it.
void carryRider(const Puzzle& puzzle, GameState& state, UnitAt rider, GridPosition3 cell)
{
    const GridPosition3 from = unitCell(state, rider);
    if (rider.kind != EntityKind::Player) {
        setUnitCell(state, rider, cell);
        return;
    }
    const auto wasInside = state.players[rider.index].enteredWardrobe;
    setUnitCell(state, rider, cell);
    if (from.x != cell.x && from.y != cell.y) return;
    if (from.x == cell.x && from.y == cell.y) return;
    const MoveDirection direction = from.x != cell.x
        ? (cell.x > from.x ? MoveDirection::Right : MoveDirection::Left)
        : (cell.y > from.y ? MoveDirection::Down : MoveDirection::Up);
    passWardrobes(puzzle, state, rider.index, from, wasInside, direction, direction);
}

} // namespace

bool leadsThroughWardrobe(
    const Puzzle& puzzle, GridPosition3 cell, MoveDirection direction)
{
    const bool vertical = direction == MoveDirection::Up || direction == MoveDirection::Down;
    return vertical == (puzzle.tileRotationQuarterTurns(cell) % 2 != 0);
}

namespace {

// At the start everything has just come into the line of a turret, so whoever
// stands there starts dead. An enemy strikes only once it or the hero moves, and
// enemies and turrets that fight each other do that by themselves, as an action
// (see unitsAtStandoff).
void killThoseUnderFire(const Puzzle& puzzle, GameState& state)
{
    const auto shot = [&](GridPosition3 cell) {
        return std::ranges::any_of(state.movables, [&](const auto& turret) {
            const auto direction = turretDirection(turret);
            return direction && isLive(turret) &&
                turretHasLineOfSight(puzzle, state, turret.cell, *direction, cell);
        });
    };
    const auto standoff = unitsAtStandoff(puzzle, state);
    const auto protectedPlayers = clericAttackProtection(puzzle, state);
    std::vector<UnitAt> victims;
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        const auto& hero = state.players[i];
        if (protectedPlayers[i] || hasAbility(puzzle, hero, CharacterAbility::AttackImmunity)) continue;
        if (shot(hero.cell)) victims.push_back({ EntityKind::Player, i });
    }
    for (std::size_t i = 0; i < state.enemies.size(); ++i) {
        if (!contains(standoff, idAt(state.enemies, i)) && shot(state.enemies[i].cell)) {
            victims.push_back({ EntityKind::Enemy, i });
        }
    }
    for (std::size_t i = 0; i < state.movables.size(); ++i) {
        if (tileTypeIsTurret(state.movables[i].type) && !contains(standoff, idAt(state.movables, i)) &&
            shot(state.movables[i].cell)) {
            victims.push_back({ EntityKind::Movable, i });
        }
    }
    for (const UnitAt victim : victims) killUnit(state, victim);
}

} // namespace

namespace {

// The nearest unit a witch sees, past nothing but open cells. The front of a
// mirror sends her line on round the corner, as it does light. From behind
// it is a thing like any other.
std::optional<UnitAt> visibleUnitForWitch(const Puzzle& puzzle, const GameState& state,
    std::size_t playerIndex, MoveDirection facing, int stepDistance,
    std::vector<SightTurn>* turns = nullptr)
{
    const UnitAt witch { EntityKind::Player, playerIndex };
    GridPosition3 current = unitCell(state, witch);
    LightDirection direction(facing);
    RayBounds bounds(puzzle);
    forEachUnit(state, [&](EntityId, const auto& unit) {
        if (isLive(unit)) bounds.include(unit.cell);
    });
    std::vector<std::pair<GridPosition3, LightDirection>> visited;
    for (;;) {
        const auto key = std::pair { current, direction };
        if (contains(visited, key)) {
            return std::nullopt;
        }
        visited.push_back(key);
        const auto crossing = direction.vertical()
            ? std::nullopt : puzzle.portalCrossing(current, xy(direction.offset));
        if (crossing) {
            if (turns) turns->push_back({ current, crossing->exit });
            current = crossing->exit;
            direction = LightDirection({ crossing->direction.x, crossing->direction.y, 0 });
        } else {
            current = { current.x + direction.offset.x * stepDistance,
                current.y + direction.offset.y * stepDistance,
                current.z + direction.offset.z * stepDistance };
        }
        if (!bounds.contains(current) || !cellAllowsEntity(puzzle, state, current)) {
            return std::nullopt;
        }
        if (const auto turned = turnedByMirror(puzzle, state, current, direction)) {
            if (turns) turns->push_back({ current, current });
            direction = *turned;
            continue;
        }
        if (const auto unit = liveUnitAt(state, current); unit && *unit != witch) {
            return unit;
        }
    }
}

} // namespace

std::optional<WitchSight> witchSight(const Puzzle& puzzle, const GameState& state,
    std::size_t playerIndex, MoveDirection facing)
{
    WitchSight sight;
    const auto unit = visibleUnitForWitch(puzzle, state, playerIndex, facing,
        heroStepDistance(puzzle, state, playerIndex), &sight.turns);
    if (!unit) return std::nullopt;
    sight.cell = unitCell(state, *unit);
    return sight;
}

GameState initialState(const Puzzle& puzzle)
{
    GameState state;
    EntityId nextId = 1;
    state.players.reserve(puzzle.playerStarts().size());
    for (const Puzzle::PlayerStart& start : puzzle.playerStarts()) {
        const EntityId id = nextId++;
        state.players.push_back({
            .id = id,
            .cell = start.position,
            .character = start.character,
            // Heroes that belong together are moved as one, like the copies of a mirror.
            .controller = static_cast<EntityId>(puzzle.leadingStart(id - 1) + 1),
            .quarterTurns = static_cast<uint8_t>(puzzle.tileRotationQuarterTurns(start.position)),
        });
    }
    state.movables.reserve(puzzle.movableTiles().size());
    for (const Puzzle::MovableTile& movable : puzzle.movableTiles()) {
        GameState::Movable entry;
        entry.id = nextId++;
        entry.type = movable.type;
        entry.cell = movable.position;
        entry.quarterTurns = static_cast<uint8_t>(puzzle.tileRotationQuarterTurns(movable.position));
        state.movables.push_back(entry);
    }
    state.enemies.reserve(puzzle.enemyStarts().size());
    for (GridPosition3 position : puzzle.enemyStarts()) {
        state.enemies.push_back({ .id = nextId++, .cell = position,
            .quarterTurns = static_cast<uint8_t>(puzzle.tileRotationQuarterTurns(position)) });
    }
    // A drawing has one thing in a cell, so what starts on a pad is drawn above it.
    for (const GameState::Movable& pad : state.movables) {
        if (!isThinFloor(pad)) continue;
        for (GridPosition3 cell = pad.cell; ++cell.z < static_cast<int>(puzzle.depth());) {
            const auto rider = liveUnitAt(state, cell);
            if (!rider) break;
            setUnitCell(state, *rider, { cell.x, cell.y, cell.z - 1 });
        }
    }
    state.elevators.reserve(puzzle.elevators().size());
    for (const Puzzle::Elevator& elevator : puzzle.elevators()) {
        state.elevators.push_back({
            .cell = elevator.cell,
            .phase = elevatorInitialPhase(elevator),
        });
    }
    state.minecarts.reserve(puzzle.minecarts().size());
    for (const Puzzle::Minecart& minecart : puzzle.minecarts()) {
        state.minecarts.push_back({ .cell = minecart.cell, .phase = 0 });
    }
    state.pistons.resize(puzzle.pistons().size());
    state.wardrobes.reserve(puzzle.wardrobes().size());
    for (const Puzzle::Wardrobe& wardrobe : puzzle.wardrobes()) {
        state.wardrobes.push_back({
            .cell = wardrobe.cell,
            .character = wardrobe.character,
        });
    }

    (void)collectPowerups(puzzle, state);
    if (!state.pistons.empty()) {
        const GameState beforePistons = state;
        applyPistonChanges(puzzle, beforePistons, state);
    }
    killThoseUnderFire(puzzle, state);
    return state;
}

bool collectPowerups(const Puzzle& puzzle, GameState& state)
{
    bool collected = false;
    for (const auto& powerup : puzzle.powerups()) {
        if (contains(state.collectedPowerups, powerup.cell)) continue;
        const auto hero = liveIndexAt(state.players, powerup.cell);
        if (!hero) continue;
        if (const auto* definition = powerupDefinition(powerup.type)) {
            state.players[*hero].abilityGrants.grant(definition->ability);
            state.collectedPowerups.push_back(powerup.cell);
            collected = true;
        }
    }
    if (collected) {
        std::ranges::sort(state.collectedPowerups, {}, gridOrder);
    }
    return collected;
}

bool anyPlayerDead(const GameState& state)
{
    return std::ranges::any_of(state.players, &GameState::Player::dead);
}

bool allPlayersDead(const GameState& state)
{
    return !state.players.empty() && std::ranges::all_of(state.players, &GameState::Player::dead);
}

EntityId playerControllerId(const GameState& state, std::size_t playerIndex)
{
    const GameState::Player& player = state.players.at(playerIndex);
    return player.controller != invalidEntityId
        ? player.controller
        : resolvedEntityId(EntityKind::Player, player.id, playerIndex);
}

GridPosition directionOffset(MoveDirection direction)
{
    switch (direction) {
    case MoveDirection::Up:
        return { 0, -1 };
    case MoveDirection::Down:
        return { 0, 1 };
    case MoveDirection::Left:
        return { -1, 0 };
    case MoveDirection::Right:
        return { 1, 0 };
    }
    return {};
}

MoveDirection playerFacing(const GameState::Player& player)
{
    return player.facing.value_or(rotateDirection(MoveDirection::Down, player.quarterTurns));
}

std::optional<std::size_t> carryingPlayer(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    if (elevatorPlatformAt(puzzle, state, cell)) return std::nullopt;
    --cell.z;
    if (isFloor(puzzle, state, cell)) {
        return std::nullopt;
    }
    return supportingHero(puzzle, state, cell);
}

GridPosition3 movementTarget(
    GridPosition3 origin, MoveDirection direction, int stepDistance)
{
    const GridPosition offset = directionOffset(direction);
    const auto advance = [stepDistance](int coordinate, int axis) {
        return static_cast<int>(std::clamp(
            static_cast<int64_t>(coordinate) + static_cast<int64_t>(axis) * stepDistance,
            static_cast<int64_t>(std::numeric_limits<int>::min()) + 1,
            static_cast<int64_t>(std::numeric_limits<int>::max())));
    };
    return {
        advance(origin.x, offset.x),
        advance(origin.y, offset.y),
        origin.z,
    };
}

std::optional<MoveDirection> tileDirection(TileType tile)
{
    const auto turns = tileTypeQuarterTurns(tile);
    return turns ? std::optional(rotateDirection(MoveDirection::Up, static_cast<int>(*turns))) : std::nullopt;
}

std::optional<MoveDirection> conveyorDirectionForTile(TileType tile)
{
    return tileTypeIsConveyor(tile) ? tileDirection(tile) : std::nullopt;
}

std::optional<MoveDirection> conveyorDirectionAt(const Puzzle& puzzle, GridPosition3 position)
{
    if (!puzzle.inBounds(position)) {
        return std::nullopt;
    }

    if (const auto belt = conveyorDirectionForTile(puzzle.tileAt(position))) {
        return belt;
    }
    return waterStreamDirectionAt(puzzle, position);
}

std::optional<MoveDirection> waterStreamDirectionForTile(TileType tile)
{
    return tileTypeIsWaterStream(tile) ? tileDirection(tile) : std::nullopt;
}

std::optional<MoveDirection> conveyorDirectionAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 position)
{
    if (!puzzle.inBounds(position) || elevatorPlatformAt(puzzle, state, position)) {
        return std::nullopt;
    }
    if (const auto belt = conveyorDirectionForTile(puzzle.tileAt(position))) {
        return belt;
    }
    return fallenMovableAt(state, position) == nullptr && !lilyPadAt(state, position)
        ? waterStreamDirectionAt(puzzle, position) : std::nullopt;
}

std::optional<MoveDirection> waterStreamDirectionAt(const Puzzle& puzzle, GridPosition3 position)
{
    if (!puzzle.inBounds(position)) {
        return std::nullopt;
    }
    const auto support = puzzle.supportingTileAt(position);
    return support ? waterStreamDirectionForTile(*support) : std::nullopt;
}

std::optional<MoveDirection> turretDirectionForTile(TileType tile)
{
    return tileTypeIsTurret(tile) ? tileDirection(tile) : std::nullopt;
}

std::optional<MoveDirection> robotDirectionForTile(TileType tile)
{
    return tileTypeIsRobot(tile) ? tileDirection(tile) : std::nullopt;
}

std::optional<MoveDirection> robotDirection(const GameState::Movable& movable)
{
    const auto authored = robotDirectionForTile(movable.type);
    return authored ? std::optional(rotateDirection(*authored, movable.quarterTurns))
                    : std::nullopt;
}

namespace {

// Clockwise seen from above: north, east, south, west.
constexpr std::array clockwiseDirections {
    MoveDirection::Up,
    MoveDirection::Right,
    MoveDirection::Down,
    MoveDirection::Left,
};

// Clockwise quarter turns from north.
int quarterTurnsOf(MoveDirection direction)
{
    constexpr std::array<int, 4> turns { 0, 2, 3, 1 };
    return turns[static_cast<std::size_t>(direction)];
}

} // namespace

MoveDirection rotateDirection(MoveDirection direction, int quarterTurns)
{
    return clockwiseDirections[static_cast<std::size_t>((quarterTurnsOf(direction) + quarterTurns % 4 + 4) % 4)];
}

int quarterTurnsBetween(MoveDirection from, MoveDirection to)
{
    return (quarterTurnsOf(to) - quarterTurnsOf(from) + 4) % 4;
}

uint8_t addQuarterTurns(uint8_t quarterTurns, int delta)
{
    return static_cast<uint8_t>(
        ((static_cast<int>(quarterTurns) + delta) % 4 + 4) % 4);
}

std::optional<MoveDirection> turretDirection(const GameState::Movable& movable)
{
    const auto authored = turretDirectionForTile(movable.type);
    return authored ? std::optional(rotateDirection(*authored, movable.quarterTurns))
                    : std::nullopt;
}

uint8_t mirrorQuarterTurnsAt(const GameState& state, GridPosition3 cell)
{
    if (const GameState::Movable* mirror = movableAt(state, cell);
        mirror && tileTypeIsMirror(mirror->type)) {
        return mirror->quarterTurns;
    }
    return 0;
}

std::optional<TileType> mirrorTileAt(
    const Puzzle&, const GameState& state, GridPosition3 cell)
{
    if (const GameState::Movable* mirror = movableAt(state, cell);
        mirror && tileTypeIsMirror(mirror->type)) {
        return rotateTileType(mirror->type, mirror->quarterTurns);
    }
    return std::nullopt;
}

std::optional<TileType> magicMirrorTileAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    const std::optional<TileType> mirror = mirrorTileAt(puzzle, state, cell);
    return mirror && tileTypeIsMagicMirror(*mirror) ? mirror : std::nullopt;
}

std::optional<MirrorFaces> mirrorFaces(TileType tile)
{
    if (tileTypeIsVerticalMirror(tile)) {
        const GridPosition side = sideOffsets[*tileTypeQuarterTurns(tile)];
        return MirrorFaces { { side.x, side.y, 0 }, { 0, 0, mirrorVerticalFace(tile) } };
    }
    switch (magicMirrorTileFor(tile)) {
    case TileType::MagicMirrorNorthWest:
        return MirrorFaces { { 0, -1 }, { -1, 0 } };
    case TileType::MagicMirrorNorthEast:
        return MirrorFaces { { 0, -1 }, { 1, 0 } };
    case TileType::MagicMirrorSouthWest:
        return MirrorFaces { { 0, 1 }, { -1, 0 } };
    case TileType::MagicMirrorSouthEast:
        return MirrorFaces { { 0, 1 }, { 1, 0 } };
    default:
        return std::nullopt;
    }
}

std::size_t elevatorStopIndex(std::size_t stopCount, uint8_t phase)
{
    return stopCount == elevatorStopCount ? phase % stopCount : 0U;
}

uint8_t elevatorNextPhase(std::size_t stopCount, uint8_t phase)
{
    return stopCount == elevatorStopCount ? static_cast<uint8_t>((phase + 1U) % stopCount) : 0;
}

uint8_t elevatorInitialPhase(const Puzzle::Elevator& elevator)
{
    return static_cast<uint8_t>(elevator.startStop());
}

GridPosition3 elevatorPlatformCell(
    const Puzzle& puzzle, const GameState& state, std::size_t index)
{
    return index < state.elevators.size()
        ? state.elevators[index].cell
        : puzzle.elevators().at(index).cell;
}

std::optional<std::size_t> elevatorPlatformAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    for (std::size_t i = 0; i < puzzle.elevators().size(); ++i) {
        if (elevatorPlatformCell(puzzle, state, i) == cell) {
            return i;
        }
    }
    return std::nullopt;
}

bool platformClosesWay(
    const Puzzle& puzzle, const GameState& state, GridPosition3 from, GridPosition3 offset)
{
    // The platform lies on the floor of its cell, under what stands there.
    return offset.z != 0 && !puzzle.elevators().empty() &&
        elevatorPlatformAt(puzzle, state, offset.z > 0 ? from + offset : from).has_value();
}

std::size_t minecartStopIndex(
    const Puzzle::MinecartRoute& route, uint16_t phase)
{
    const std::size_t count = route.stops.size();
    if (count <= 1) {
        return 0;
    }
    if (route.loop) {
        return static_cast<std::size_t>(phase) % count;
    }
    const std::size_t period = 2 * (count - 1);
    const std::size_t wrapped = static_cast<std::size_t>(phase) % period;
    return wrapped < count ? wrapped : period - wrapped;
}

uint16_t minecartNextPhase(
    const Puzzle::MinecartRoute& route, uint16_t phase)
{
    const std::size_t count = route.stops.size();
    if (count <= 1) {
        return 0;
    }
    const std::size_t period = route.loop ? count : 2 * (count - 1);
    return static_cast<uint16_t>(
        (static_cast<std::size_t>(phase) % period + 1) % period);
}

GridPosition3 minecartPlatformCell(
    const Puzzle& puzzle, const GameState& state, std::size_t index)
{
    return index < state.minecarts.size()
        ? state.minecarts[index].cell
        : puzzle.minecarts().at(index).cell;
}

std::optional<std::size_t> minecartPlatformAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    for (std::size_t i = 0; i < puzzle.minecarts().size(); ++i) {
        if (minecartPlatformCell(puzzle, state, i) == cell) {
            return i;
        }
    }
    return std::nullopt;
}

// The piston whose extended head fills `cell`.
static const Puzzle::Piston* extendedPistonAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    const std::size_t count = std::min(puzzle.pistons().size(), state.pistons.size());
    for (std::size_t i = 0; i < count; ++i) {
        const Puzzle::Piston& piston = puzzle.pistons()[i];
        if (state.pistons[i].extended && pistonHeadCell(puzzle, piston) == cell) {
            return &piston;
        }
    }
    return nullptr;
}

// The water around an open gate fills its cell.
static bool isFloodedGate(const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    if (!puzzle.gateHoldsWater(cell)) return false;
    const Puzzle::Gate* gate = puzzle.gateAt(cell);
    return gate != nullptr && isGateOpen(puzzle, state, *gate);
}

TileType liveTileAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 position)
{
    // A head is a solid extension of its base, including over air beyond
    // the authored terrain bounds. It is never a movable unit.
    if (const Puzzle::Piston* piston = extendedPistonAt(puzzle, state, position)) {
        return puzzle.tileAt(piston->cell);
    }
    if (!puzzle.inBounds(position)) {
        return TileType::Air;
    }
    TileType tile = puzzle.tileAt(position);
    if (tile == TileType::CrumblingFloor &&
        std::ranges::binary_search(state.crumbledFloors, gridOrder(position), {}, gridOrder)) {
        tile = TileType::Air;
    }
    if (isFloodedGate(puzzle, state, position)) {
        return TileType::Water;
    }
    if (puzzle.elevators().empty() && puzzle.minecarts().empty()) {
        return tile;
    }
    if (elevatorPlatformAt(puzzle, state, position)) {
        return TileType::Elevator;
    }
    if (minecartPlatformAt(puzzle, state, position)) {
        return TileType::Minecart;
    }
    if (tile == TileType::Elevator) {
        return TileType::Air;
    }
    if (tile == TileType::Minecart) {
        return puzzle.plateAt(position).value_or(TileType::Air);
    }
    return tile;
}

bool staticCellAllowsEntity(const Puzzle& puzzle, GridPosition3 position)
{
    // Authored bounds limit terrain storage, not movement through open air.
    if (!puzzle.inBounds(position)) {
        return true;
    }

    const TileType tile = puzzle.tileAt(position);
    return tileTypeAllowsEntity(tile) || tileTypeIsGate(tile) || tile == TileType::Minecart;
}

bool cellAllowsEntity(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 position)
{
    // A cart at the gate does not grant entry to units walking or being
    // pushed in from outside. Carried units are admitted by the sweep.
    if (puzzle.tileAt(position) == TileType::MinecartGate) {
        return false;
    }
    const TileType tile = liveTileAt(puzzle, state, position);
    if (!tileTypeIsGate(tile)) {
        return tileTypeAllowsEntity(tile) || tile == TileType::Minecart;
    }
    const Puzzle::Gate* gate = puzzle.gateAt(position);
    return gate != nullptr && isGateOpen(puzzle, state, *gate);
}

bool playerHasSupport(
    const Puzzle& puzzle, const GameState& state, std::size_t playerIndex)
{
    const GridPosition3 cell = state.players[playerIndex].cell;
    return playerFallTarget(puzzle, state, playerIndex, cell).restsAt(cell);
}

template <typename Unit>
static const Unit* liveBodyAt(const std::vector<Unit>& units, GridPosition3 cell)
{
    const auto index = liveIndexAt(units, cell);
    return index ? &units[*index] : nullptr;
}

template <typename Unit>
static const Unit* sunkenBodyAt(const std::vector<Unit>& units, GridPosition3 cell)
{
    const auto unit = std::ranges::find_if(units, [cell](const Unit& candidate) {
        return candidate.fallen && !candidate.dead && candidate.cell == cell;
    });
    return unit != units.end() ? &*unit : nullptr;
}

const GameState::Movable* movableAt(const GameState& state, GridPosition3 position)
{
    return liveBodyAt(state.movables, position);
}

const GameState::Movable* fallenMovableAt(const GameState& state, GridPosition3 position)
{
    return sunkenBodyAt(state.movables, position);
}

const GameState::Enemy* enemyAt(const GameState& state, GridPosition3 position)
{
    return liveBodyAt(state.enemies, position);
}

const GameState::Enemy* fallenEnemyAt(const GameState& state, GridPosition3 position)
{
    return sunkenBodyAt(state.enemies, position);
}

std::optional<TileType> supportingTileAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 position)
{
    if (isFloodedGate(puzzle, state, { position.x, position.y, position.z - 1 })) {
        return TileType::Water;
    }
    return puzzle.supportingTileAt(position);
}

std::optional<std::size_t> lilyPadAt(const GameState& state, GridPosition3 cell)
{
    const auto pad = std::ranges::find_if(state.movables, [&](const GameState::Movable& movable) {
        return movable.cell == cell && isThinFloor(movable) && isLive(movable);
    });
    return pad != state.movables.end()
        ? std::optional(static_cast<std::size_t>(pad - state.movables.begin())) : std::nullopt;
}

bool isUnfilledWater(const Puzzle& puzzle, const GameState& state, GridPosition3 position)
{
    return isOpenWater(puzzle, state, position) && !lilyPadAt(state, position);
}

bool isOpenWater(const Puzzle& puzzle, const GameState& state, GridPosition3 position)
{
    if (!puzzle.inBounds(position) || elevatorPlatformAt(puzzle, state, position)) {
        return false;
    }

    const auto support = supportingTileAt(puzzle, state, position);
    return support && tileTypeIsWater(*support) &&
        fallenMovableAt(state, position) == nullptr;
}

static bool isUnfilledStream(const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    return waterStreamDirectionAt(puzzle, cell).has_value() &&
        !elevatorPlatformAt(puzzle, state, cell) &&
        fallenMovableAt(state, cell) == nullptr &&
        !conveyorDirectionForTile(puzzle.tileAt(cell));
}

bool lilyPadDrivenByRock(const Puzzle& puzzle,
    const GameState& before, const GameState& after, std::size_t padIndex)
{
    if (padIndex >= before.movables.size() || padIndex >= after.movables.size()) {
        return false;
    }
    const auto& fromPad = before.movables[padIndex];
    const auto& toPad = after.movables[padIndex];
    if (fromPad.type != TileType::LilyPad || toPad.type != TileType::LilyPad ||
        !isLive(fromPad) || !isLive(toPad)) {
        return false;
    }
    const bool fromWater = isOpenWater(puzzle, before, fromPad.cell);
    if (fromPad.cell == toPad.cell) {
        return fromWater && fromPad.sliding && !toPad.sliding &&
            !isUnfilledStream(puzzle, before, fromPad.cell);
    }
    if (fromWater && (fromPad.sliding || toPad.sliding)) {
        return true;
    }

    // Keep entry and exit directions distinct for a shove crossing a portal.
    const auto directions = [&](GridPosition3 from, GridPosition3 to)
        -> std::optional<std::pair<MoveDirection, MoveDirection>> {
        if (from.x == to.x && from.y == to.y) return std::nullopt;
        for (const auto direction : { MoveDirection::Up, MoveDirection::Down,
                 MoveDirection::Left, MoveDirection::Right }) {
            if (const auto portal = puzzle.portalCrossing(from, directionOffset(direction));
                portal && portal->exit.x == to.x && portal->exit.y == to.y) {
                return std::pair { direction, rotateDirection(direction, portal->quarterTurns) };
            }
        }
        if (from.x == to.x) {
            const auto direction = to.y < from.y ? MoveDirection::Up : MoveDirection::Down;
            return std::pair { direction, direction };
        }
        if (from.y == to.y) {
            const auto direction = to.x < from.x ? MoveDirection::Left : MoveDirection::Right;
            return std::pair { direction, direction };
        }
        return std::nullopt;
    };
    const auto padDirections = directions(fromPad.cell, toPad.cell);
    if (!padDirections) return false;
    // The direction a unit ended up travelling in, if it moved.
    const auto travel = [&](const auto& from, const auto& to, std::size_t index)
        -> std::optional<MoveDirection> {
        const auto movement = index < to.size()
            ? directions(from[index].cell, to[index].cell) : std::nullopt;
        return movement ? std::optional(movement->second) : std::nullopt;
    };
    const auto movedRock = [&](std::size_t index, MoveDirection expectedDirection) {
        const auto& rock = before.movables[index];
        return isLive(rock) && tileTypeIsStone(rock.type) &&
            index < after.movables.size() && !after.movables[index].dead &&
            travel(before.movables, after.movables, index) == expectedDirection;
    };
    // Orange light sends a crystal further than the next cell.
    const auto crystalTook = [&](GridPosition3 vacated) {
        for (std::size_t index = 0; index < before.movables.size(); ++index) {
            if (tileTypeIsCrystal(before.movables[index].type) &&
                movedRock(index, padDirections->first) &&
                xy(after.movables[index].cell) == xy(vacated)) return true;
        }
        return false;
    };
    for (std::size_t index = 0; index < before.movables.size(); ++index) {
        if (movedRock(index, padDirections->second) &&
            puzzle.movablesAreLinked(index, padIndex)) return true;
    }

    // A Knight chain or a Bard shove can transmit a rock's force through
    // intervening blocks and enemies. Require every intervening unit to move.
    if (crystalTook(fromPad.cell)) return true;
    auto cell = movementTarget(fromPad.cell, oppositeDirection(padDirections->first));
    while (puzzle.inBounds(cell)) {
        if (const auto movable = liveIndexAt(before.movables, cell)) {
            if (movedRock(*movable, padDirections->first)) return true;
            if (travel(before.movables, after.movables, *movable) != padDirections->first) return false;
        } else if (const auto enemy = liveIndexAt(before.enemies, cell)) {
            if (travel(before.enemies, after.enemies, *enemy) != padDirections->first) return false;
        } else {
            return false;
        }
        if (crystalTook(cell)) return true;
        cell = movementTarget(cell, oppositeDirection(padDirections->first));
    }
    return false;
}

bool isGemReceiverActive(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    if (puzzle.plateAt(cell) != TileType::GemReceiver) return false;
    const auto* gem = movableAt(state, cell);
    return gem != nullptr && gem->type == TileType::Gem;
}

bool beamsPowered(const Puzzle& puzzle, const GameState& state)
{
    const auto& receivers = puzzle.gemReceivers();
    return !receivers.empty() && std::ranges::all_of(receivers, [&](GridPosition3 cell) {
        return isGemReceiverActive(puzzle, state, cell);
    });
}

bool isPressurePlateActive(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 plate)
{
    const TileType source = puzzle.plateAt(plate).value_or(TileType::Air);
    if (source == TileType::GemReceiver) {
        return isGemReceiverActive(puzzle, state, plate);
    }
    if (tileTypeIsButton(source)) {
        return contains(state.activeButtons, plate);
    }
    if (tileTypeIsLever(source)) {
        return contains(state.activeLevers, plate);
    }
    // What sank into the water lies on the plate on its bed.
    return liveUnitAt(state, plate).has_value() ||
        (tileTypeIsWater(puzzle.tileAt(plate)) &&
            fallenMovableAt(state, { plate.x, plate.y, plate.z + 1 }));
}

bool pressurePlateActivityChanged(
    const Puzzle& puzzle,
    const GameState& before,
    const GameState& after)
{
    // Unlocked gates and broken floors change collision, support and
    // sightlines globally, just as a linked source changing state does.
    if (before.pistons != after.pistons || before.unlockedGates != after.unlockedGates ||
        before.crumbledFloors != after.crumbledFloors) return true;
    for (const auto cell : puzzle.gemReceivers()) {
        if (isGemReceiverActive(puzzle, before, cell) !=
            isGemReceiverActive(puzzle, after, cell)) return true;
    }
    for (const GridPosition3 plate : puzzle.pressurePlates()) {
        if (puzzle.plateAt(plate) == TileType::PressurePlate &&
            isPressurePlateActive(puzzle, before, plate) !=
                isPressurePlateActive(puzzle, after, plate)) {
            return true;
        }
    }
    return false;
}

// Sources of one kind with an unlocked hero on them. Puzzle order makes the
// signal state canonical regardless of hero vector order.
static std::vector<GridPosition3> sourcesUnderHeroes(
    const Puzzle& puzzle, const GameState& state, bool (*isSource)(TileType))
{
    std::vector<GridPosition3> sources;
    for (const GridPosition3 cell : puzzle.pressurePlates()) {
        if (isSource(puzzle.plateAt(cell).value_or(TileType::Air)) &&
            liveIndexAt(state.players, cell) && !isUnitLocked(puzzle, state, cell)) {
            sources.push_back(cell);
        }
    }
    return sources;
}

std::vector<GridPosition3> activatableButtons(
    const Puzzle& puzzle, const GameState& state)
{
    return sourcesUnderHeroes(puzzle, state, tileTypeIsButton);
}

std::vector<GridPosition3> activatableLevers(
    const Puzzle& puzzle, const GameState& state)
{
    return sourcesUnderHeroes(puzzle, state, tileTypeIsLever);
}

// Linked devices act while every one of their sources is active.
static bool allSourcesActive(
    const Puzzle& puzzle, const GameState& state, const std::vector<GridPosition3>& sources)
{
    return !sources.empty() && std::ranges::all_of(sources, [&](GridPosition3 source) {
        return isPressurePlateActive(puzzle, state, source);
    });
}

bool isGateOpen(
    const Puzzle& puzzle,
    const GameState& state,
    const Puzzle::Gate& gate)
{
    if (redBeamCanUnlockGate(gate) && contains(state.unlockedGates, gate.cell)) {
        return true;
    }
    // A closed gate is a solid block, and no unit holds it open: it closes on
    // whatever is in its cell and destroys it (see applySupportChanges). Only
    // the extended head of a piston, which is not a unit, holds an open gate
    // apart until the actuator retracts.
    if (extendedPistonAt(puzzle, state, gate.cell)) {
        return true;
    }
    const auto counts = [&](const auto& enemy) {
        return isLive(enemy) && (!gate.enemyArea || gate.enemyArea->contains(enemy.cell));
    };
    const bool activated = gate.enemyGate
        ? std::ranges::none_of(state.enemies, counts) &&
            std::ranges::none_of(state.movables, [&](const auto& movable) {
                return tileTypeIsTurret(movable.type) && counts(movable);
            })
        : allSourcesActive(puzzle, state, gate.pressurePlates);
    return activated != gate.startOpen;
}

bool isGateGoneForGood(const Puzzle& puzzle, const GameState& state, const Puzzle::Gate& gate)
{
    if (redBeamCanUnlockGate(gate) && contains(state.unlockedGates, gate.cell)) return true;
    if (!gate.enemyGate || gate.startOpen || !isGateOpen(puzzle, state, gate)) return false;
    // Who is outside its part of the board can come in, and a crystal can turn back.
    return std::ranges::none_of(state.enemies, [](const auto& enemy) { return isLive(enemy); }) &&
        std::ranges::none_of(state.movables, [](const auto& movable) {
            return isLive(movable) && (tileTypeIsTurret(movable.type) || movable.crystalOrigin);
        });
}

bool isLockPlateEnabled(
    const Puzzle& puzzle, const GameState& state, const Puzzle::LockPlate& plate)
{
    return allSourcesActive(puzzle, state, plate.pressurePlates) != plate.startEnabled;
}

// Whether `cell` holds an object that a Witch left inside terrain. Light moves
// nothing that is not organic, so it is stuck there. Only an Engineer gets one
// out, by standing on a gem and picking it up.
static bool isObjectStuckInTerrain(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    if (staticCellAllowsEntity(puzzle, cell)) return false;
    const GameState::Movable* object = movableAt(state, cell);
    return object != nullptr && !tileTypeIsOrganic(object->type) &&
        cellIsBeamTerrain(puzzle, state, cell) && !liveIndexAt(state.players, cell);
}

// Whether someone in `cell` is inside terrain that no green light reaches.
// They live, and wait there until it does.
static bool isStuckWithoutLight(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    if (staticCellAllowsEntity(puzzle, cell) || !cellIsBeamTerrain(puzzle, state, cell)) return false;
    const auto unit = liveUnitAt(state, cell);
    return unit && unitIsOrganic(state, *unit) &&
        !beamLights(traceBeams(puzzle, state), cell, BeamColor::Green);
}

static bool isTreeAt(const GameState& state, GridPosition3 cell)
{
    const GameState::Movable* object = movableAt(state, cell);
    return object != nullptr && object->type == TileType::Tree;
}

// Roots go down through whatever something could fall through, and through
// grates. Units are no obstacle: the roots grow around them.
static bool rootsPass(const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    return cell.z >= 0 && cellAllowsEntity(puzzle, state, cell);
}

int treeRootDepth(const Puzzle& puzzle, const GameState& state, GridPosition3 tree)
{
    int depth = 0;
    while (rootsPass(puzzle, state, { tree.x, tree.y, tree.z - depth - 1 })) ++depth;
    return depth;
}

std::optional<GridPosition3> treeRootedIn(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    std::optional<GridPosition3> lowest;
    for (const GameState::Movable& tree : state.movables) {
        if (tree.type == TileType::Tree && isLive(tree) && tree.cell.x == cell.x &&
            tree.cell.y == cell.y && tree.cell.z > cell.z &&
            (!lowest || tree.cell.z < lowest->z) &&
            tree.cell.z - treeRootDepth(puzzle, state, tree.cell) <= cell.z) {
            lowest = tree.cell;
        }
    }
    return lowest;
}

bool enemyReaches(
    const Puzzle& puzzle, const GameState& state, GridPosition3 enemy, GridPosition3 hero)
{
    if (enemy.x == hero.x && enemy.y == hero.y) {
        return std::abs(enemy.z - hero.z) == 1 &&
            !puzzle.hasGrate({ enemy.x, enemy.y, std::min(enemy.z, hero.z) });
    }
    return besideCell(enemy, hero) && !closedBetween(puzzle, state, enemy, hero);
}

// Whether something other than missing light keeps what is in `cell` there.
static bool isHeldInPlace(const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    const auto* plate = puzzle.lockPlateAt(cell);
    return (plate && isLockPlateEnabled(puzzle, state, *plate)) || isTreeAt(state, cell) ||
        isObjectStuckInTerrain(puzzle, state, cell);
}

bool isUnitLocked(const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    return isHeldInPlace(puzzle, state, cell) || isStuckWithoutLight(puzzle, state, cell);
}

bool isRotatorEngaged(
    const Puzzle& puzzle,
    const GameState& state,
    const Puzzle::Rotator& rotator)
{
    return allSourcesActive(puzzle, state, rotator.pressurePlates);
}

bool isElevatorEngaged(
    const Puzzle& puzzle,
    const GameState& state,
    const Puzzle::Elevator& elevator)
{
    const auto& elevators = puzzle.elevators();
    const auto found = std::ranges::find(elevators, elevator.cell, &Puzzle::Elevator::cell);
    if (found == elevators.end()) return false;
    const auto index = static_cast<std::size_t>(found - elevators.begin());
    return liveUnitAt(state, elevatorPlatformCell(puzzle, state, index)).has_value();
}

bool isMinecartEngaged(
    const Puzzle& puzzle,
    const GameState& state,
    const Puzzle::Minecart& minecart)
{
    return allSourcesActive(puzzle, state, minecart.pressurePlates);
}

bool isPistonEngaged(
    const Puzzle& puzzle, const GameState& state, const Puzzle::Piston& piston)
{
    return allSourcesActive(puzzle, state, piston.pressurePlates);
}

GridPosition3 pistonOffset(const Puzzle& puzzle, const Puzzle::Piston& piston)
{
    const TileType tile = puzzle.tileAt(piston.cell);
    if (tile == TileType::PistonUp) return { 0, 0, 1 };
    const GridPosition side = directionOffset(tileDirection(tile).value_or(MoveDirection::Up));
    return { side.x, side.y, 0 };
}

GridPosition3 pistonHeadCell(const Puzzle& puzzle, const Puzzle::Piston& piston)
{
    return piston.cell + pistonOffset(puzzle, piston);
}

namespace {

// One flag per device or gate, in the puzzle's order.
template <typename Device>
std::vector<char> sampleDevices(const Puzzle& puzzle, const GameState& state,
    const std::vector<Device>& devices,
    bool (*test)(const Puzzle&, const GameState&, const Device&))
{
    std::vector<char> flags(devices.size(), 0);
    for (std::size_t i = 0; i < flags.size(); ++i) {
        flags[i] = static_cast<char>(test(puzzle, state, devices[i]));
    }
    return flags;
}

std::vector<char> rotatorEngagement(const Puzzle& puzzle, const GameState& state)
{
    return sampleDevices(puzzle, state, puzzle.rotators(), isRotatorEngaged);
}

std::vector<char> minecartEngagement(const Puzzle& puzzle, const GameState& state)
{
    return sampleDevices(puzzle, state, puzzle.minecarts(), isMinecartEngaged);
}

std::vector<char> gateOpenness(const Puzzle& puzzle, const GameState& state)
{
    return sampleDevices(puzzle, state, puzzle.gates(), isGateOpen);
}

// A set of units, in the order they were added.
class UnitSet {
public:
    void add(UnitAt unit)
    {
        if (!contains(units_, unit)) {
            units_.push_back(unit);
        }
    }
    [[nodiscard]] bool empty() const { return units_.empty(); }
    [[nodiscard]] auto begin() const { return units_.begin(); }
    [[nodiscard]] auto end() const { return units_.end(); }

private:
    std::vector<UnitAt> units_;
};

// Turns the live occupant of every rotator whose linked plates became fully
// pressed since `engagedBefore` was sampled, and returns the turned units.
UnitSet applyRotatorActivations(
    const Puzzle& puzzle,
    GameState& state,
    const std::vector<char>& engagedBefore)
{
    UnitSet rotated;
    for (std::size_t r = 0; r < puzzle.rotators().size(); ++r) {
        const Puzzle::Rotator& rotator = puzzle.rotators()[r];
        if ((r < engagedBefore.size() && engagedBefore[r]) ||
            !isRotatorEngaged(puzzle, state, rotator)) {
            continue;
        }
        // The rotator may be covered by a mirror, so ask for the plate.
        const std::optional<int> turns = rotatorQuarterTurns(
            puzzle.plateAt(rotator.cell).value_or(TileType::Air));
        if (!turns) {
            continue;
        }
        auto turned = liveUnitsAt(state, rotator.cell);
        if (!turned.empty() && turned.front().kind == EntityKind::Player) {
            const auto riders = stackAbove(puzzle, state, rotator.cell);
            turned.insert(turned.end(), riders.begin(), riders.end());
        }
        for (const UnitAt unit : turned) {
            rotateUnit(state, unit, *turns);
            rotated.add(unit);
        }
    }
    return rotated;
}

std::vector<UnitAt> platformRiders(const Puzzle& puzzle, const GameState& state, std::size_t index)
{
    const auto& movable = state.movables[index];
    if (!tileTypeIsMovableObject(movable.type)) return {};
    std::vector<UnitAt> riders;
    if (isThinFloor(movable)) {
        riders = liveUnitsAt(state, movable.cell);
        if (riders.empty()) return riders;
    }
    const auto higher = stackAbove(puzzle, state, movable.cell);
    riders.insert(riders.end(), higher.begin(), higher.end());
    return riders;
}

// What comes down after a unit that falls.
std::vector<UnitAt> stackOn(const Puzzle& puzzle, const GameState& state, UnitAt unit)
{
    return unit.kind == EntityKind::Movable && isThinFloor(state.movables[unit.index])
        ? platformRiders(puzzle, state, unit.index) : stackAbove(puzzle, state, unitCell(state, unit));
}

// Whether nothing is where a rider would go along to. `ahead` is what moves on
// before it and so is not in the way.
bool riderHasRoom(
    const Puzzle& puzzle, const GameState& state, UnitAt rider, std::span<const UnitAt> riders,
    GridPosition3 from, GridPosition3 to, std::span<const UnitAt> ahead)
{
    const GridPosition3 target = riderLanding(from, to, unitCell(state, rider));
    if (!cellAllowsEntity(puzzle, state, target)) return false;
    const auto occupant = liveUnitAt(state, target);
    return (!occupant || contains(riders, *occupant) || contains(ahead, *occupant) ||
               target == from) &&
        !fallenMovableAt(state, target) && !fallenEnemyAt(state, target);
}

// Whether what a unit carries has room to go along to `to`, at the height that
// the unit arrives in. What falls from there falls by itself. `ahead` is what
// moves on before it and so is not in the way.
bool ridersCanMove(
    const Puzzle& puzzle, const GameState& state, std::span<const UnitAt> riders,
    GridPosition3 from, GridPosition3 to, bool teleport = false,
    std::span<const UnitAt> ahead = {})
{
    return std::ranges::all_of(riders, [&](UnitAt rider) {
        const GridPosition3 cell = unitCell(state, rider);
        return !isHeldInPlace(puzzle, state, cell) &&
            (teleport || !crossesClosedEdge(
                puzzle, state, cell, riderLanding(from, to, cell), rider.kind)) &&
            riderHasRoom(puzzle, state, rider, riders, from, to, ahead);
    });
}

bool platformRidersCanMove(
    const Puzzle& puzzle, const GameState& state, std::size_t index, GridPosition3 to)
{
    return ridersCanMove(puzzle, state, platformRiders(puzzle, state, index),
        state.movables[index].cell, to);
}

struct SupportChanges {
    // Killed by a closing gate, an excessive load, or a falling unit.
    UnitSet crushed;
    // Red light opened a gate under a unit.
    bool unlocked = false;

    [[nodiscard]] bool empty() const { return crushed.empty() && !unlocked; }
};

// Pink light takes what a unit carries along with it. Each by itself, they
// would find the end of the beam taken by the one before. Returns the units it
// moved, or none when this is an ordinary fall.
std::vector<UnitAt> dropCarrierThroughLight(
    const Puzzle& puzzle, GameState& state, UnitAt unit, const FallResult& fall,
    FallImpacts& impacts)
{
    if (!fall.supported || !contains(fall.jumps, BeamColor::Pink, &LightJump::color)) return {};
    const GridPosition3 cell = unitCell(state, unit);
    auto riders = stackOn(puzzle, state, unit);
    if (riders.empty() || !ridersCanMove(puzzle, state, riders, cell, fall.cell, true)) return {};
    impacts.record(state, unit, fall, riders, cell);
    for (const UnitAt rider : riders) {
        setUnitCell(state, rider, riderLanding(cell, fall.cell, unitCell(state, rider)));
        stopUnit(state, rider);
    }
    landUnit(state, unit, fall);
    stopUnit(state, unit);
    riders.insert(riders.begin(), unit);
    return riders;
}

// Takes everything that nothing holds up one layer further down, and lets what
// is over open water sink. The lowest units go first, so a stack comes down
// together. What lands on a hero, or on an enemy or a turret, kills it, unless
// that one came down at the same time. Units in `staying` hang where they are.
// Returns the units that moved.
UnitSet dropUnsupported(const Puzzle& puzzle, GameState& state, FallImpacts& impacts,
    std::span<const EntityId> staying)
{
    std::vector<UnitAt> order;
    const auto collect = [&](EntityKind kind, const auto& units) {
        for (std::size_t index = 0; index < units.size(); ++index) {
            const UnitAt unit { kind, index };
            if (isFalling(puzzle, state, unit) && !contains(staying, unitId(state, unit))) {
                order.push_back(unit);
            }
        }
    };
    // What stands on a unit that falls falls after it, so look again at what is
    // above each one that moved.
    collect(EntityKind::Movable, state.movables);
    collect(EntityKind::Player, state.players);
    collect(EntityKind::Enemy, state.enemies);
    UnitSet moved;
    const auto height = [&](UnitAt unit) { return unitCell(state, unit).z; };
    while (!order.empty()) {
        const auto lowest = std::ranges::min_element(order, {}, height);
        const UnitAt unit = *lowest;
        order.erase(lowest);
        if (contains(moved, unit) || !isLive(state, unit) ||
            contains(staying, unitId(state, unit))) {
            continue;
        }
        const GridPosition3 from = unitCell(state, unit);
        const FallResult fall = nextFall(puzzle, state, unit);
        if (fall.restsAt(from)) continue;
        const auto riders = stackOn(puzzle, state, unit);
        if (const auto carried = dropCarrierThroughLight(puzzle, state, unit, fall, impacts);
            !carried.empty()) {
            for (const UnitAt each : carried) moved.add(each);
            continue;
        }
        impacts.record(state, unit, fall);
        landUnit(state, unit, fall);
        // A round stone keeps its heading to skip on when it comes down on
        // water. Everything else has lost its speed.
        if (unit.kind != EntityKind::Movable || !isLive(state, unit) ||
            !keepsHeading(puzzle, state, state.movables[unit.index], fall)) {
            stopUnit(state, unit);
        }
        moved.add(unit);
        order.insert(order.end(), riders.begin(), riders.end());
        if (fall.falling || fall.cell == from || !isLive(state, unit)) continue;
        const GridPosition3 below { fall.cell.x, fall.cell.y, fall.cell.z - 1 };
        const auto hit = puzzle.hasGrate(below) ? std::nullopt : liveUnitAt(state, below);
        if (!hit || contains(moved, *hit) || elevatorPlatformAt(puzzle, state, fall.cell)) continue;
        if (const auto hero = supportingHero(puzzle, state, below)) {
            if (const UnitAt victim { EntityKind::Player, *hero }; !contains(moved, victim)) {
                impacts.victims.push_back(victim);
            }
        } else if (hit->kind == EntityKind::Enemy || (hit->kind == EntityKind::Movable &&
                       tileTypeIsTurret(state.movables[hit->index].type))) {
            impacts.victims.push_back(*hit);
        }
    }
    const auto standUp = [&](auto& units) {
        for (auto& unit : units) unit.tumbling = unit.tumbling && contains(staying, unit.id);
    };
    standUp(state.players);
    standUp(state.movables);
    standUp(state.enemies);
    return moved;
}

// The highest hero that carries more than it can push. What is above a unit in
// the air comes down with it and is no load before they land.
std::optional<UnitAt> overloadedUnit(const Puzzle& puzzle, const GameState& state)
{
    std::optional<std::size_t> overloaded;
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        const auto& hero = state.players[i];
        if (hero.dead ||
            (overloaded && state.players[*overloaded].cell.z >= hero.cell.z)) {
            continue;
        }
        GridPosition3 cell { hero.cell.x, hero.cell.y, hero.cell.z + 1 };
        if (!liveUnitAt(state, cell) || isFalling(puzzle, state, UnitAt { EntityKind::Player, i })) {
            continue;
        }
        const int capacity = heroAbilities(puzzle, state, i).pushPower;
        if (capacity == CharacterAbilities::unlimitedPush) {
            continue;
        }
        for (int load = 0; liveUnitAt(state, cell); ++cell.z) {
            if (elevatorPlatformAt(puzzle, state, cell) ||
                puzzle.hasGrate({ cell.x, cell.y, cell.z - 1 })) break;
            if (++load > capacity) {
                overloaded = i;
                break;
            }
        }
    }
    if (overloaded) return UnitAt { EntityKind::Player, *overloaded };
    // An enemy carries one unit.
    for (std::size_t i = 0; i < state.enemies.size(); ++i) {
        const GridPosition3 cell = state.enemies[i].cell;
        const GridPosition3 above { cell.x, cell.y, cell.z + 1 };
        if (isLive(state.enemies[i]) && liveUnitAt(state, above) &&
            liveUnitAt(state, { cell.x, cell.y, cell.z + 2 }) &&
            !puzzle.hasGrate(cell) && !puzzle.hasGrate(above) &&
            !elevatorPlatformAt(puzzle, state, above) &&
            !isFalling(puzzle, state, UnitAt { EntityKind::Enemy, i })) {
            return UnitAt { EntityKind::Enemy, i };
        }
    }
    return std::nullopt;
}

// The live unit in a gate's cell, or what sank into the gate's water.
std::optional<UnitAt> unitInsideGate(
    const Puzzle& puzzle, const GameState& state, GridPosition3 gate)
{
    if (const auto occupant = liveUnitAt(state, gate)) return occupant;
    if (const auto pad = lilyPadAt(state, gate)) return UnitAt { EntityKind::Movable, *pad };
    if (!puzzle.gateHoldsWater(gate)) return std::nullopt;
    const auto* sunken = fallenMovableAt(state, { gate.x, gate.y, gate.z + 1 });
    return sunken ? std::optional(UnitAt { EntityKind::Movable,
                        static_cast<std::size_t>(sunken - state.movables.data()) })
                  : std::nullopt;
}

// Opens a closed red gate for good. False when there is none in `cell`.
bool unlockRedGate(const Puzzle& puzzle, GameState& state, GridPosition3 cell)
{
    const auto* gate = puzzle.gateAt(cell);
    if (!gate || !redBeamCanUnlockGate(*gate) || isGateOpen(puzzle, state, *gate)) {
        return false;
    }
    // Gate records are in canonical board order, independent of what
    // opened each gate or which action finished first.
    std::vector<GridPosition3> unlocked;
    unlocked.reserve(state.unlockedGates.size() + 1);
    for (const auto& candidate : puzzle.gates()) {
        if (candidate.cell == cell || contains(state.unlockedGates, candidate.cell)) {
            unlocked.push_back(candidate.cell);
        }
    }
    state.unlockedGates = std::move(unlocked);
    return true;
}

// Red light on a unit unlocks the red gate that it stands on.
bool unlockGatesUnderfoot(const Puzzle& puzzle, GameState& state)
{
    if (!hasLiveBeamEmitter(state, BeamColor::Red)) return false;
    bool unlocked = false;
    for (const Puzzle::Gate& gate : puzzle.gates()) {
        const GridPosition3 above { gate.cell.x, gate.cell.y, gate.cell.z + 1 };
        const auto unit = liveUnitAt(state, above);
        if (unit && !elevatorPlatformAt(puzzle, state, above) && !minecartPlatformAt(puzzle, state, above) &&
            lightPowersOf(puzzle, state, *unit).unlocksRedGates) {
            unlocked = unlockRedGate(puzzle, state, gate.cell) || unlocked;
        }
    }
    return unlocked;
}

// A closed gate is a solid block and an open gate is empty space, or water
// where it stands in water (Puzzle::gateHoldsWater). What stood on it when it
// opened comes down like anything else that nothing holds up.
//
// A closed gate with a unit in its cell has just closed on it, and destroys
// it, whatever it is. That includes one that sank into the water of the open
// gate, whose cell is the one above, like that of everything that fills water.
// A gate that lifts takes it up instead, with all that stands on it, as long as
// there is room.
//
// Deaths can release further plates, so this repeats until nothing changes.
bool liftStack(const Puzzle& puzzle, GameState& state, GridPosition3 from, FallImpacts& impacts);

SupportChanges applySupportChanges(
    const Puzzle& puzzle,
    GameState& state,
    const PressurePlateActivityTracker& plateActivity,
    FallImpacts& impacts)
{
    plateActivity.observe(state);
    SupportChanges changes;
    const auto crush = [&](UnitAt unit) {
        killUnit(state, unit);
        changes.crushed.add(unit);
        plateActivity.observe(state);
    };
    bool changed = true;
    while (changed) {
        changed = false;
        if (unlockGatesUnderfoot(puzzle, state)) {
            plateActivity.observe(state);
            changes.unlocked = changed = true;
        }
        const std::vector<char> open = gateOpenness(puzzle, state);
        for (std::size_t g = 0; g < open.size(); ++g) {
            if (open[g]) continue;
            const Puzzle::Gate& gate = puzzle.gates()[g];
            if (const auto occupant = unitInsideGate(puzzle, state, gate.cell)) {
                if (!gate.lifts || !liftStack(puzzle, state, gate.cell, impacts)) {
                    crush(*occupant);
                }
                plateActivity.observe(state);
                changed = true;
            }
        }
        for (const UnitAt victim : std::exchange(impacts.victims, {})) {
            if (isLive(state, victim)) {
                crush(victim);
                changed = true;
            }
        }
        if (const auto unit = overloadedUnit(puzzle, state)) {
            crush(*unit);
            changed = true;
        }
    }
    return changes;
}

std::optional<GridPosition3> otherElevatorStop(
    const Puzzle& puzzle, const GameState& state, std::size_t index)
{
    const auto& levels = puzzle.elevators()[index].levels;
    if (levels.size() != elevatorStopCount || index >= state.elevators.size()) return std::nullopt;
    const auto& platform = state.elevators[index];
    return GridPosition3 { platform.cell.x, platform.cell.y,
        levels[elevatorNextPhase(levels.size(), platform.phase)] };
}

// A hero on a platform starts the ride with the activate key.
std::vector<char> elevatorsUnderHeroes(const Puzzle& puzzle, const GameState& state)
{
    std::vector<char> requests(puzzle.elevators().size());
    for (std::size_t i = 0; i < state.players.size() && !requests.empty(); ++i) {
        if (state.players[i].dead || isFalling(puzzle, state, { EntityKind::Player, i })) continue;
        if (const auto elevator = elevatorPlatformAt(puzzle, state, state.players[i].cell)) {
            requests[*elevator] = true;
        }
    }
    return requests;
}

// The platforms one activation moved, and every unit they carried.
struct PlatformMoves {
    UnitSet riders;
    std::vector<std::size_t> platforms;

    void carry(GameState& state, const std::vector<UnitAt>& stack, GridPosition3 delta)
    {
        for (const UnitAt unit : stack) {
            const GridPosition3 cell = unitCell(state, unit);
            setUnitCell(state, unit, { cell.x + delta.x, cell.y + delta.y, cell.z + delta.z });
            riders.add(unit);
        }
    }
};

bool anyUnitLocked(
    const Puzzle& puzzle, const GameState& state, const std::vector<UnitAt>& units)
{
    return std::ranges::any_of(units, [&](UnitAt unit) {
        return isUnitLocked(puzzle, state, unitCell(state, unit));
    });
}

// The units on something that rises that light takes further than it goes: the
// lowest lit one, and all that stands on it.
struct LightLaunch {
    std::vector<UnitAt> units;
    GridPosition3 from {};
    HeroMovementTarget to;
    BeamColor color = BeamColor::Orange;
};

// An elevator or piston that goes up pushes what is on it. Light acts on such a
// push as on any other: orange makes it longer in each cell that it lights, and
// a pink beam that goes up or down takes the unit to its end. `stack` is what
// stands there, lowest first.
std::optional<LightLaunch> launchByLight(
    const GameState& state, const BeamTrace& trace,
    const std::vector<UnitAt>& stack, int delta, bool fromGate)
{
    for (auto unit = stack.begin(); unit != stack.end(); ++unit) {
        if (!unitIsOrganic(state, *unit)) continue;
        const GridPosition3 cell = unitCell(state, *unit);
        LightLaunch launch { .units = { *unit }, .from = cell };
        // The gem an Engineer stands on is not carried by it, and stays.
        std::copy_if(unit + 1, stack.end(), std::back_inserter(launch.units),
            [&](UnitAt above) { return unitCell(state, above) != cell; });
        // A gate has already closed on the light that came through it, so what it
        // takes up meets that light one layer higher.
        const bool inGate = fromGate && unit == stack.begin();
        const GridPosition3 lit { cell.x, cell.y, cell.z + (inGate ? 1 : 0) };
        if (const auto end = beamTeleportTarget(trace, lit, LightDirection(GridPosition3 { 0, 0, 1 }))) {
            launch.to = *end;
            launch.color = BeamColor::Pink;
            return launch;
        }
        launch.to.cell = cell;
        for (int layer = 0; layer < delta; ++layer) {
            constexpr int farAbove = std::numeric_limits<int>::max() / 4;
            launch.to.cell.z = std::min(farAbove,
                launch.to.cell.z + std::min(farAbove, orangeStepDistance(trace, launch.to.cell)));
        }
        if (launch.to.cell.z != cell.z + delta) return launch;
    }
    return std::nullopt;
}

// Puts launched units where the light takes them. Returns false, with `state`
// half changed, when there is no room.
bool applyLaunch(
    const Puzzle& puzzle, GameState& state, const BeamTrace& trace, const LightLaunch& launch,
    bool onElevator, FallImpacts& impacts)
{
    const UnitAt unit = launch.units.front();
    const auto riders = std::span(launch.units).subspan(1);
    const GridPosition3 target = launch.to.cell;
    const auto report = [&] {
        for (const UnitAt lifted : launch.units) {
            const GridPosition3 cell = unitCell(state, lifted);
            impacts.lightMoves.push_back({ { lifted.kind, unitId(state, lifted) }, cell,
                riderLanding(launch.from, target, cell), launch.color, onElevator });
        }
    };
    if (launch.to.lethal) {
        report();
        loseToVoid(state, unit, riders, target);
        return true;
    }
    const auto occupant = liveUnitAt(state, target);
    if (target == launch.from || (occupant && !contains(launch.units, *occupant)) ||
        fallenMovableAt(state, target) || fallenEnemyAt(state, target) ||
        (!cellAllowsEntity(puzzle, state, target) && !beamAdmits(trace, launch.from, target))) {
        return false;
    }
    if (!ridersCanMove(puzzle, state, riders, launch.from, target, true)) return false;
    report();
    for (const UnitAt lifted : launch.units) {
        setUnitCell(state, lifted, riderLanding(launch.from, target, unitCell(state, lifted)));
        stopUnit(state, lifted);
    }
    return true;
}

// What stands on an elevator, or on the base of a piston that points up: the
// unit in `from` and all above it.
struct RaisedStack {
    std::vector<UnitAt> units;
    // The bottom rider shares the plate cell. A gem and an Engineer can travel
    // together without adding an extra layer of headroom.
    int height = 0;
};

RaisedStack stackOnLift(const Puzzle& puzzle, const GameState& state, GridPosition3 from)
{
    RaisedStack stack;
    for (GridPosition3 cell = from; ; ++cell.z) {
        if (cell != from && (elevatorPlatformAt(puzzle, state, cell) ||
                minecartPlatformAt(puzzle, state, cell) ||
                puzzle.hasGrate({ cell.x, cell.y, cell.z - 1 }))) return stack;
        const auto occupants = liveUnitsAt(state, cell);
        if (occupants.empty()) return stack;
        stack.units.insert(stack.units.end(), occupants.begin(), occupants.end());
        ++stack.height;
    }
}

enum class LiftOutcome : uint8_t {
    Blocked,
    // It did not move, but red light on the top unit opened the gate above.
    Unlocked,
    Moved,
};

// Takes a stack `delta` layers up or down with what is under it, which
// `moveSupport` puts in its new place on a given board. An elevator needs its
// own way clear too, even with nothing on it.
template <typename MoveSupport>
LiftOutcome moveStack(const Puzzle& puzzle, GameState& state, GridPosition3 from, int delta,
    const RaisedStack& stack, bool onElevator, MoveSupport moveSupport, FallImpacts& impacts,
    bool fromGate = false)
{
    const auto& units = stack.units;
    if (anyUnitLocked(puzzle, state, units)) return LiftOutcome::Blocked;
    const auto light = !units.empty() && delta > 0 && hasLiveBeamEmitter(state)
        ? std::optional(traceBeams(puzzle, state)) : std::nullopt;
    // Green light opens terrain above to the part of a stack that goes in.
    const auto lightAdmits = [&](GridPosition3 cell) {
        return light && cell.z >= from.z + delta && std::ranges::all_of(units, [&](UnitAt unit) {
            const GridPosition3 start = unitCell(state, unit);
            return start.z + delta < cell.z ||
                (unitIsOrganic(state, unit) && beamAdmits(*light, start, cell));
        });
    };
    // It goes through a grate above only with green light along the way.
    const auto lightOpens = [&](GridPosition3 grate) {
        return light && std::ranges::all_of(units, [&](UnitAt unit) {
            const GridPosition3 start = unitCell(state, unit);
            return start.z + delta <= grate.z ||
                (unitIsOrganic(state, unit) && beamAdmits(*light, start, grate));
        });
    };
    // The first cell in the way of the moving column: above the stack going up,
    // below the platform going down.
    const auto obstacle = [&](int unitsHigh) -> std::optional<GridPosition3> {
        const int height = std::max(onElevator || fromGate ? 1 : 0, unitsHigh);
        const int first = delta > 0 ? from.z + height : from.z + delta;
        const int last = delta > 0 ? from.z + delta + height - 1 : from.z - 1;
        for (int z = first; z <= last; ++z) {
            const GridPosition3 cell { from.x, from.y, z };
            const bool ownWay = onElevator && z <= from.z + delta;
            // The bars between this cell and the one that the column comes from.
            const bool barred = puzzle.hasGrate({ from.x, from.y, delta > 0 ? z - 1 : z });
            if ((barred && (ownWay || !lightOpens({ from.x, from.y, z - 1 }))) ||
                (!cellAllowsEntity(puzzle, state, cell) && (ownWay || !lightAdmits(cell))) ||
                elevatorPlatformAt(puzzle, state, cell) || minecartPlatformAt(puzzle, state, cell) ||
                (anyUnitIn(state, cell) && (z < from.z || z >= from.z + stack.height))) {
                return cell;
            }
        }
        return std::nullopt;
    };
    const auto carry = [&](GameState& board, const std::vector<UnitAt>& carried, FallImpacts& reports) {
        moveSupport(board);
        for (const UnitAt unit : carried) {
            const GridPosition3 cell = unitCell(board, unit);
            const GridPosition3 raised { cell.x, cell.y, cell.z + delta };
            setUnitCell(board, unit, raised);
            if (!onElevator) {
                reports.lightMoves.push_back({ { unit.kind, unitId(board, unit) }, cell, raised });
            }
        }
    };
    // Light can take the upper part of the stack its own way. Without room
    // there, all of it stays on what lifts it.
    if (const auto launch = light ? launchByLight(state, *light, units, delta, fromGate) : std::nullopt;
        launch && !obstacle(launch->from.z - from.z)) {
        std::vector<UnitAt> staying = units;
        std::erase_if(staying, [&](UnitAt unit) { return contains(launch->units, unit); });
        GameState trial = state;
        FallImpacts trialImpacts;
        carry(trial, staying, trialImpacts);
        if (applyLaunch(puzzle, trial, *light, *launch, onElevator, trialImpacts)) {
            state = std::move(trial);
            impacts.append(trialImpacts);
            return LiftOutcome::Moved;
        }
        // With a unit at the end of a pink beam nothing goes along it, so this
        // unit holds what would lift it.
        const auto occupant = liveUnitAt(state, launch->to.cell);
        if (launch->color == BeamColor::Pink && !launch->to.lethal && occupant &&
            !contains(units, *occupant)) {
            return LiftOutcome::Blocked;
        }
    }
    if (const auto stop = obstacle(stack.height)) {
        return light && lightPowersOf(puzzle, state, units.back()).unlocksRedGates &&
                unlockRedGate(puzzle, state, *stop)
            ? LiftOutcome::Unlocked : LiftOutcome::Blocked;
    }
    carry(state, units, impacts);
    return LiftOutcome::Moved;
}

// Takes what stands in a cell one layer up. False when it cannot.
bool liftStack(const Puzzle& puzzle, GameState& state, GridPosition3 from, FallImpacts& impacts)
{
    if (!liveUnitAt(state, from)) return false;
    return moveStack(puzzle, state, from, 1, stackOnLift(puzzle, state, from), false,
               [](GameState&) {}, impacts, true) == LiftOutcome::Moved;
}

PlatformMoves applyElevatorActivations(
    const Puzzle& puzzle,
    GameState& state,
    const PressurePlateActivityTracker& plateActivity,
    FallImpacts& impacts,
    const std::vector<char>& requests)
{
    PlatformMoves moves;
    if (requests.empty() || state.elevators.size() != requests.size()) {
        return moves;
    }
    plateActivity.observe(state);
    for (std::size_t e = 0; e < puzzle.elevators().size(); ++e) {
        const Puzzle::Elevator& elevator = puzzle.elevators()[e];
        if (!requests[e] || elevator.levels.size() != elevatorStopCount) continue;
        const GridPosition3 from = state.elevators[e].cell;
        const uint8_t nextPhase = elevatorNextPhase(elevatorStopCount, state.elevators[e].phase);
        const int targetZ = elevator.levels[nextPhase];
        if (targetZ == from.z) continue;

        const RaisedStack stack = stackOnLift(puzzle, state, from);
        const LiftOutcome outcome = moveStack(puzzle, state, from, targetZ - from.z, stack, true,
            [&](GameState& board) {
                board.elevators[e].cell.z = targetZ;
                board.elevators[e].phase = nextPhase;
            }, impacts);
        plateActivity.observe(state);
        if (outcome != LiftOutcome::Moved) continue;
        moves.platforms.push_back(e);
        for (const UnitAt unit : stack.units) moves.riders.add(unit);
    }
    return moves;
}

// Grid cells swept by one transition between adjacent stops in route order.
// The starting cell is excluded and the destination is included.
std::vector<GridPosition3> minecartSweepCells(
    const Puzzle::MinecartRoute& route,
    std::size_t fromStop,
    std::size_t toStop)
{
    std::vector<GridPosition3> result;
    if (fromStop >= route.stopCellIndices.size() ||
        toStop >= route.stopCellIndices.size() || route.cells.empty()) {
        return result;
    }
    const std::size_t from = route.stopCellIndices[fromStop];
    const std::size_t to = route.stopCellIndices[toStop];
    if (to > from) {
        result.insert(
            result.end(),
            route.cells.begin() + static_cast<std::ptrdiff_t>(from + 1),
            route.cells.begin() + static_cast<std::ptrdiff_t>(to + 1));
    } else if (route.loop && fromStop + 1 == route.stops.size() && toStop == 0) {
        result.insert(
            result.end(),
            route.cells.begin() + static_cast<std::ptrdiff_t>(from + 1),
            route.cells.end());
        result.push_back(route.cells.front());
    } else {
        for (std::size_t index = from; index > to; --index) {
            result.push_back(route.cells[index - 1]);
        }
    }
    return result;
}

PlatformMoves applyMinecartActivations(
    const Puzzle& puzzle,
    GameState& state,
    const std::vector<char>& engagedBefore,
    const PressurePlateActivityTracker& plateActivity)
{
    plateActivity.observe(state);
    PlatformMoves moves;
    if (state.minecarts.size() != puzzle.minecarts().size() ||
        puzzle.minecartRoutes().size() != puzzle.minecarts().size()) {
        return moves;
    }
    for (std::size_t m = 0; m < puzzle.minecarts().size(); ++m) {
        const Puzzle::MinecartRoute& route = puzzle.minecartRoutes()[m];
        if ((m < engagedBefore.size() && engagedBefore[m]) ||
            route.stops.size() < 2 ||
            !isMinecartEngaged(puzzle, state, puzzle.minecarts()[m])) {
            continue;
        }

        GameState::Minecart& platform = state.minecarts[m];
        const uint16_t nextPhase = minecartNextPhase(route, platform.phase);
        const std::size_t toStop = minecartStopIndex(route, nextPhase);
        const GridPosition3 from = platform.cell;
        const GridPosition3 target = route.stops[toStop];
        const std::vector<GridPosition3> sweep =
            minecartSweepCells(route, minecartStopIndex(route, platform.phase), toStop);
        if (sweep.empty() || target == from) {
            platform.phase = nextPhase;
            continue;
        }

        // New carts carry an occupant in their own rail cell. Preserve the
        // older above-cart form as well so existing authored puzzles continue
        // to work; either form may have a contiguous stack above it.
        const int firstRiderHeight = liveUnitAt(state, from) ? 0 : 1;
        std::vector<UnitAt> stack;
        int stackEnd = firstRiderHeight;
        for (; from.z + stackEnd <= static_cast<int>(puzzle.depth()); ++stackEnd) {
            const GridPosition3 cell { from.x, from.y, from.z + stackEnd };
            const auto occupants = liveUnitsAt(state, cell);
            if (occupants.empty() || elevatorPlatformAt(puzzle, state, cell)) {
                break;
            }
            stack.insert(stack.end(), occupants.begin(), occupants.end());
        }
        if (anyUnitLocked(puzzle, state, stack)) {
            continue;
        }

        const auto obstructed = [&](GridPosition3 previous, GridPosition3 rail) {
            const bool cartGate = puzzle.tileAt(rail) == TileType::MinecartGate;
            const auto other = minecartPlatformAt(puzzle, state, rail);
            if ((other && *other != m) ||
                elevatorPlatformAt(puzzle, state, rail) || anyUnitIn(state, rail) ||
                closedBetween(puzzle, state, previous, rail)) {
                return true;
            }
            for (int height = firstRiderHeight; height < stackEnd; ++height) {
                const GridPosition3 rider { rail.x, rail.y, rail.z + height };
                const bool carriedThroughGate = cartGate && height == 0;
                if ((!carriedThroughGate && !cellAllowsEntity(puzzle, state, rider)) ||
                    elevatorPlatformAt(puzzle, state, rider) || anyUnitIn(state, rider) ||
                    (height > 0 && closedBetween(puzzle, state,
                        { previous.x, previous.y, rider.z }, rider))) {
                    return true;
                }
            }
            return false;
        };
        GridPosition3 previous = from;
        if (std::ranges::any_of(sweep, [&](GridPosition3 rail) {
                return obstructed(std::exchange(previous, rail), rail);
            })) {
            continue;
        }

        platform.cell = target;
        platform.phase = nextPhase;
        moves.platforms.push_back(m);
        moves.carry(state, stack, { target.x - from.x, target.y - from.y, 0 });
        plateActivity.observe(state);
    }
    return moves;
}

// What a change made outside the micro-steps sets off, from gates to enemy
// attacks. `engagedBefore` is the board the devices last answered to.
void settleDevices(
    const Puzzle& puzzle, const GameState& engagedBefore,
    GameState& after, const PressurePlateActivityTracker& plateActivity,
    FallImpacts& impacts, const std::vector<char>& elevatorRides = {})
{
    const auto settleSupports = [&] {
        (void)applySupportChanges(puzzle, after, plateActivity, impacts);
    };
    settleSupports();
    (void)applyRotatorActivations(puzzle, after, rotatorEngagement(puzzle, engagedBefore));
    (void)applyElevatorActivations(puzzle, after, plateActivity, impacts, elevatorRides);
    (void)applyMinecartActivations(
        puzzle, after, minecartEngagement(puzzle, engagedBefore), plateActivity);
    settleSupports();
    resolveEnemyAttacks(puzzle, after);
    // An attack can empty a plate, opening or closing its gates.
    settleSupports();
}

} // namespace

std::optional<std::size_t> endSupportMovableIndex(
    const Puzzle& puzzle, GridPosition3 authoredEnd)
{
    if (!puzzle.isEnd(authoredEnd) || authoredEnd.z <= 0) {
        return std::nullopt;
    }
    const GridPosition3 below { authoredEnd.x, authoredEnd.y, authoredEnd.z - 1 };
    const auto& movables = puzzle.movableTiles();
    const auto support = std::ranges::find(movables, below, &Puzzle::MovableTile::position);
    if (support == movables.end() || !tileTypeIsMovableObject(support->type)) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(support - movables.begin());
}

std::optional<GridPosition3> endCell(
    const Puzzle& puzzle, const GameState& state, GridPosition3 authoredEnd)
{
    if (!puzzle.isEnd(authoredEnd)) {
        return std::nullopt;
    }
    const auto support = endSupportMovableIndex(puzzle, authoredEnd);
    if (!support) {
        return authoredEnd;
    }
    if (*support >= state.movables.size() || state.movables[*support].dead) {
        return std::nullopt;
    }
    // One that sank is itself the floor of its cell.
    const auto& carrier = state.movables[*support];
    return GridPosition3 { carrier.cell.x, carrier.cell.y,
        carrier.cell.z + (carrier.fallen || isThinFloor(carrier) ? 0 : 1) };
}

bool isAtUnlockedEnd(const Puzzle& puzzle, const GameState& state)
{
    if (puzzle.ends().empty() || anyPlayerDead(state)) {
        return false;
    }
    // Every hero stands on an End, and every End holds a hero.
    return std::ranges::all_of(state.players, [&](const GameState::Player& player) {
        return std::ranges::any_of(puzzle.ends(), [&](GridPosition3 authoredEnd) {
            return endCell(puzzle, state, authoredEnd) == player.cell;
        });
    }) && std::ranges::all_of(puzzle.ends(), [&](GridPosition3 authoredEnd) {
        const auto cell = endCell(puzzle, state, authoredEnd);
        return cell && liveIndexAt(state.players, *cell);
    });
}

namespace {

bool turretHasLineOfSight(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 turret,
    MoveDirection direction,
    GridPosition3 target,
    std::vector<TurretRaySegment>* segments)
{
    // All portals are on the authored board. Beyond both the board and the
    // endpoints, an escaping ray cannot reach its target or turn back.
    RayBounds bounds(puzzle);
    bounds.include(turret);
    bounds.include(target);
    return traceTurretRay(turret, direction, target,
        [&](GridPosition3 cell) {
            if (!bounds.contains(cell) ||
                !cellAllowsEntity(puzzle, state, cell)) {
                return TurretRayCell::Blocked;
            }
            return liveUnitAt(state, cell) ? TurretRayCell::Occupied : TurretRayCell::Open;
        },
        [&](GridPosition3 cell, LightDirection ray) {
            return puzzle.portalCrossing(cell, xy(ray.offset));
        },
        [&](GridPosition3 cell, LightDirection ray) {
            return turnedByMirror(puzzle, state, cell, ray);
        }, segments);
}

std::vector<TurretRaySegment> turretBeamSegments(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 from,
    MoveDirection direction,
    GridPosition3 to)
{
    std::vector<TurretRaySegment> segments;
    if (!turretHasLineOfSight(puzzle, state, from, direction, to, &segments) ||
        segments.size() <= 1) {
        return {};
    }
    return segments;
}

bool inClericAura(const GameState::Player& cleric, const GameState::Player& ally)
{
    return !ally.dead && (ally.cell == cleric.cell || besideCell(ally.cell, cleric.cell));
}

void writeClericAttackProtection(const Puzzle& puzzle, const GameState& state,
    std::span<char> protectedPlayers)
{
    std::ranges::fill(protectedPlayers, 0);
    for (const auto& cleric : state.players) {
        if (cleric.dead || !hasAbility(puzzle, cleric, CharacterAbility::ProtectionAura)) {
            continue;
        }
        for (std::size_t i = 0; i < state.players.size(); ++i) {
            if (inClericAura(cleric, state.players[i])) {
                protectedPlayers[i] = true;
            }
        }
    }
}

} // namespace

void clericGravityProtection(const Puzzle& puzzle, const GameState& state,
    std::span<char> protectedPlayers, std::span<char> attackedPlayers)
{
    assert(protectedPlayers.size() == state.players.size());
    assert(attackedPlayers.size() == state.players.size());
    writeClericAttackProtection(puzzle, state, attackedPlayers);
    for (std::size_t playerIndex = 0; playerIndex < state.players.size(); ++playerIndex) {
        if (!attackedPlayers[playerIndex]) {
            continue;
        }
        const GridPosition3 cell = state.players[playerIndex].cell;
        attackedPlayers[playerIndex] = static_cast<char>(
            std::ranges::any_of(state.enemies, [&](const auto& enemy) {
                return isLive(enemy) && enemyReaches(puzzle, state, enemy.cell, cell);
            }) ||
            std::ranges::any_of(state.movables, [&](const auto& turret) {
                const auto direction = turretDirection(turret);
                return direction && isLive(turret) &&
                    turretHasLineOfSight(puzzle, state, turret.cell, *direction, cell);
            }));
    }
    std::ranges::fill(protectedPlayers, 0);
    for (std::size_t clericIndex = 0; clericIndex < state.players.size(); ++clericIndex) {
        const auto& cleric = state.players[clericIndex];
        if (cleric.dead || !hasAbility(puzzle, cleric, CharacterAbility::ProtectionAura)) {
            continue;
        }
        // Clerics who act as one keep each other's auras up.
        const EntityId controller = playerControllerId(state, clericIndex);
        bool active = false;
        for (std::size_t other = 0; other < state.players.size() && !active; ++other) {
            const auto& linked = state.players[other];
            if (linked.dead || playerControllerId(state, other) != controller ||
                !hasAbility(puzzle, linked, CharacterAbility::ProtectionAura)) {
                continue;
            }
            for (std::size_t i = 0; i < state.players.size() && !active; ++i) {
                active = attackedPlayers[i] && inClericAura(linked, state.players[i]);
            }
        }
        if (!active) {
            continue;
        }
        for (std::size_t i = 0; i < state.players.size(); ++i) {
            if (inClericAura(cleric, state.players[i])) {
                protectedPlayers[i] = true;
            }
        }
    }
}

std::vector<char> clericGravityProtection(const Puzzle& puzzle, const GameState& state)
{
    std::vector<char> protectedPlayers(state.players.size());
    std::vector<char> attackedPlayers(state.players.size());
    clericGravityProtection(puzzle, state, protectedPlayers, attackedPlayers);
    return protectedPlayers;
}

std::vector<char> clericAttackProtection(const Puzzle& puzzle, const GameState& state)
{
    std::vector<char> protectedPlayers(state.players.size());
    writeClericAttackProtection(puzzle, state, protectedPlayers);
    return protectedPlayers;
}

namespace {

template <typename Visitor>
bool visitMutuallyFacingTurrets(
    const Puzzle& puzzle, const GameState& state, Visitor visitor)
{
    for (std::size_t first = 0; first < state.movables.size(); ++first) {
        const GameState::Movable& a = state.movables[first];
        const auto aDirection = turretDirection(a);
        if (!aDirection || !isLive(a)) {
            continue;
        }
        for (std::size_t second = first + 1; second < state.movables.size(); ++second) {
            const GameState::Movable& b = state.movables[second];
            const auto bDirection = turretDirection(b);
            if (bDirection && isLive(b) &&
                turretHasLineOfSight(puzzle, state, a.cell, *aDirection, b.cell) &&
                turretHasLineOfSight(puzzle, state, b.cell, *bDirection, a.cell) &&
                visitor(first, second)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

std::vector<EntityId> unitsAtStandoff(const Puzzle& puzzle, const GameState& state)
{
    std::vector<EntityId> participants;
    const auto add = [&](UnitAt unit) {
        const EntityId id = unitId(state, unit);
        if (!contains(participants, id)) {
            participants.push_back(id);
        }
    };
    visitMutuallyFacingTurrets(puzzle, state, [&](std::size_t first, std::size_t second) {
        add({ EntityKind::Movable, first });
        add({ EntityKind::Movable, second });
        return false;
    });
    visitEnemyFoes(puzzle, state, [&](std::size_t enemy, UnitAt foe) {
        add({ EntityKind::Enemy, enemy });
        add(foe);
        return false;
    });
    return participants;
}

std::optional<EntityTarget> foeKilledBeside(
    const GameState& before, const GameState& after, EntityId enemy)
{
    const auto index = indexOfUnit(after.enemies, enemy);
    if (!index) return std::nullopt;
    const GridPosition3 cell = after.enemies[*index].cell;
    std::optional<EntityTarget> killed;
    const auto look = [&](const auto& units, const auto& unitsAfter) {
        forEachPair(units, unitsAfter, [&](std::size_t i, const auto& unit, const auto& remains) {
            if constexpr (requires { unit.type; }) {
                if (!tileTypeIsTurret(unit.type)) return;
            }
            if (!killed && isLive(unit) && remains.dead && !remains.fallen && besideCell(cell, remains.cell)) {
                killed = targetAt(units, i);
            }
        });
    };
    look(before.enemies, after.enemies);
    look(before.movables, after.movables);
    return killed;
}

bool hasPendingMotionBesidesFalls(const Puzzle& puzzle, const GameState& state, bool includeRobots)
{
    const auto moves = [&](const auto& unit) {
        bool patrols = false;
        if constexpr (requires { unit.type; }) {
            patrols = includeRobots && tileTypeIsRobot(unit.type);
        }
        return isLive(unit) && !isUnitLocked(puzzle, state, unit.cell) &&
            (patrols || unit.sliding || beltUnder(puzzle, state, unit));
    };
    return std::ranges::any_of(state.players, moves) ||
        std::ranges::any_of(state.movables, moves) ||
        std::ranges::any_of(state.enemies, moves) ||
        visitMutuallyFacingTurrets(
            puzzle, state, [](std::size_t, std::size_t) { return true; }) ||
        visitEnemyFoes(puzzle, state, [](std::size_t, UnitAt) { return true; });
}

bool hasPendingMotion(const Puzzle& puzzle, const GameState& state, bool includeRobots)
{
    return hasPendingMotionBesidesFalls(puzzle, state, includeRobots) || anythingFalls(puzzle, state);
}

namespace {

// A reflection travels one cell at a time and passes through portals.
struct ReflectionRay {
    const Puzzle& puzzle;
    GridPosition3 cell {};
    GridPosition3 direction {};

    // Returns whether a portal carried this step.
    bool advance()
    {
        // Portals stand on the sides of a cell.
        if (const auto crossing = direction.z == 0
                ? puzzle.portalCrossing(cell, xy(direction)) : std::nullopt) {
            cell = crossing->exit;
            direction = { crossing->direction.x, crossing->direction.y, 0 };
            return true;
        }
        cell = cell + direction;
        return false;
    }
};

// The same ray, keeping the straight runs it draws.
struct DrawnRay {
    ReflectionRay ray;
    std::vector<MirrorBeamSegment> runs {};
    GridPosition3 runStart = ray.cell;
    GridPosition runEdge {};

    void advance()
    {
        const GridPosition3 entrance = ray.cell;
        const GridPosition edge = xy(ray.direction);
        if (ray.advance()) {
            runs.push_back({ runStart, entrance, runEdge, edge });
            runStart = ray.cell;
            runEdge = { -ray.direction.x, -ray.direction.y };
        }
    }

    void finishRun()
    {
        runs.push_back({ runStart, ray.cell, runEdge, {} });
        runStart = ray.cell;
        runEdge = {};
    }
};

// Whether a live unit other than `self` stands in `cell`.
bool otherUnitAt(const GameState& state, GridPosition3 cell, UnitAt self)
{
    const auto ignored = [&](EntityKind kind) {
        return self.kind == kind ? std::optional(self.index) : std::nullopt;
    };
    return liveIndexAt(state.players, cell, ignored(EntityKind::Player)) ||
        liveIndexAt(state.movables, cell, ignored(EntityKind::Movable)) ||
        liveIndexAt(state.enemies, cell, ignored(EntityKind::Enemy));
}

// The board that reflections are traced on: everything as it stands before the
// swap, its gates included. One that only the swap opens is still in the way.
struct ReflectionBoard {
    const Puzzle& puzzle;
    const GameState& state;

    // What has sunk lies in the cell of the water, though its record keeps the one
    // above. A mirror down there works in the water, and one above does not see in.
    [[nodiscard]] bool inWater(GridPosition3 cell) const
    {
        return puzzle.inBounds(cell) && tileTypeIsWater(puzzle.tileAt(cell));
    }

    [[nodiscard]] static GridPosition3 above(GridPosition3 cell) { return { cell.x, cell.y, cell.z + 1 }; }

    [[nodiscard]] static bool sunk(const GameState& state, UnitAt unit)
    {
        return unit.kind == EntityKind::Movable && state.movables[unit.index].fallen;
    }

    [[nodiscard]] bool admits(GridPosition3 cell, bool fromWater) const
    {
        return inWater(cell) ? fromWater : cellAllowsEntity(puzzle, state, cell);
    }

    [[nodiscard]] std::optional<UnitAt> unitIn(GridPosition3 cell) const
    {
        if (!inWater(cell)) return liveUnitAt(state, cell);
        if (const auto* movable = fallenMovableAt(state, above(cell))) {
            return UnitAt { EntityKind::Movable, static_cast<std::size_t>(movable - state.movables.data()) };
        }
        if (const auto* enemy = fallenEnemyAt(state, above(cell))) {
            return UnitAt { EntityKind::Enemy, static_cast<std::size_t>(enemy - state.enemies.data()) };
        }
        return std::nullopt;
    }

    // Whether a unit other than `self` is in the way there.
    [[nodiscard]] bool otherUnitIn(GridPosition3 cell, UnitAt self) const
    {
        if (!inWater(cell)) return otherUnitAt(state, cell, self);
        const auto unit = unitIn(cell);
        return unit && *unit != self;
    }

    // Where a mirror in the cell, one that is not magic, sends light on to.
    [[nodiscard]] std::optional<LightDirection> turned(GridPosition3 cell, GridPosition3 direction) const
    {
        if (!inWater(cell)) return turnedByMirror(puzzle, state, cell, LightDirection(direction));
        const auto* mirror = fallenMovableAt(state, above(cell));
        return mirror && tileTypeIsMirror(mirror->type)
            ? turnedByMirror(rotateTileType(mirror->type, mirror->quarterTurns), LightDirection(direction))
            : std::nullopt;
    }

    // Takes the ray one step on. False when a platform lies in between.
    [[nodiscard]] bool advance(ReflectionRay& ray) const
    {
        const bool open = !platformClosesWay(puzzle, state, ray.cell, ray.direction);
        ray.advance();
        return open;
    }
};

// A horizontal turn that takes `from` to `to`, both level.
GridPosition3 turned(GridPosition3 heading, GridPosition3 from, GridPosition3 to)
{
    const int cosine = from.x * to.x + from.y * to.y;
    const int sine = from.x * to.y - from.y * to.x;
    return { heading.x * cosine - heading.y * sine,
        heading.x * sine + heading.y * cosine, heading.z };
}

// `heading` seen in a mirror whose surface is square to `normal`, which is a
// sum or difference of two of the axes.
GridPosition3 mirrored(GridPosition3 heading, GridPosition3 normal)
{
    const int along = heading.x * normal.x + heading.y * normal.y + heading.z * normal.z;
    return { heading.x - along * normal.x, heading.y - along * normal.y,
        heading.z - along * normal.z };
}

// What one face of a magic mirror sees: the first unit along the ray, which
// plain mirrors turn.
struct MirrorHit {
    UnitAt unit;
    GridPosition3 cell {};
    GridPosition3 input {};
    GridPosition3 output {};
    int distance = 0;
    // An equally near unit across the other face wants the same reflection.
    bool conflict = false;
    bool fromWater = false;
};

// Follows a ray out of a mirror to the first unit, at most `reach` steps.
struct MirrorSight {
    UnitAt unit;
    int distance = 0;
};
std::optional<MirrorSight> firstUnitSeen(const ReflectionBoard& board, GridPosition3 mirror,
    GridPosition3 face, int reach, bool pastMagicMirrors)
{
    const Puzzle& puzzle = board.puzzle;
    const GameState& state = board.state;
    const bool fromWater = board.inWater(mirror);
    ReflectionRay ray { puzzle, mirror, face };
    for (int step = 1; step <= reach; ++step) {
        if (!board.advance(ray) || !puzzle.inStandingBounds(ray.cell) ||
            !board.admits(ray.cell, fromWater)) {
            return std::nullopt;
        }
        const auto unit = board.unitIn(ray.cell);
        if (!unit) continue;
        const bool magic = board.inWater(ray.cell)
            ? unit->kind == EntityKind::Movable && tileTypeIsMagicMirror(state.movables[unit->index].type)
            : magicMirrorTileAt(puzzle, state, ray.cell).has_value();
        const auto onward = board.turned(ray.cell, ray.direction);
        // One in crystal is seen from behind, like any unit. Into its glass there
        // is nobody to see.
        if (magic && (onward || (pastMagicMirrors && !unitIsOrganic(state, *unit)))) return std::nullopt;
        if (!onward) return MirrorSight { *unit, step };
        ray.direction = onward->offset;
    }
    return std::nullopt;
}

// Every reflection on the board. Each magic mirror takes what it sees along one
// face, near or far, unless something is nearer along the other. In z/y/x order
// of the mirrors, so that the copies of a unit are numbered the same way however
// the mirrors moved there.
std::vector<MirrorHit> mirrorHits(const ReflectionBoard& board)
{
    const Puzzle& puzzle = board.puzzle;
    const GameState& state = board.state;
    // A ray through portals or round mirrors may never leave the board.
    const int farthest = 4 * static_cast<int>(puzzle.width() + puzzle.height() + puzzle.depth());
    std::vector<MirrorHit> hits;
    for (const GameState::Movable& mirror : state.movables) {
        if (mirror.dead || !tileTypeIsMagicMirror(mirror.type) ||
            !puzzle.inStandingBounds(mirror.cell)) {
            continue;
        }
        GridPosition3 cell = mirror.cell;
        if (mirror.fallen) --cell.z;
        const bool fromWater = board.inWater(cell);
        if (mirror.fallen != fromWater) continue;
        const MirrorFaces faces = *mirrorFaces(rotateTileType(mirror.type, mirror.quarterTurns));
        const std::size_t first = hits.size();
        for (const auto& [input, output] : { std::pair { faces.first, faces.second },
                 std::pair { faces.second, faces.first } }) {
            const auto seen = firstUnitSeen(board, cell, input, farthest, false);
            // A unit seen through both faces is reflected through the first.
            if (!seen || !unitIsOrganic(state, seen->unit) || unitCell(state, seen->unit).z < 0 ||
                !(isLive(state, seen->unit) || ReflectionBoard::sunk(state, seen->unit)) ||
                (hits.size() > first && hits.back().unit == seen->unit)) {
                continue;
            }
            const auto rival =
                firstUnitSeen(board, cell, output, seen->distance, true);
            if (rival && rival->unit != seen->unit && rival->distance < seen->distance) {
                continue;
            }
            hits.push_back({ seen->unit, cell, input, output, seen->distance,
                rival && rival->unit != seen->unit, fromWater });
        }
    }
    std::ranges::stable_sort(hits, {}, [](const MirrorHit& hit) { return gridOrder(hit.cell); });
    return hits;
}

struct ReflectedPath {
    GridPosition3 cell {};
    // It lies in the water below that cell.
    bool sunk = false;
    std::vector<MirrorBeamSegment> beamSegments;
    // Activation cannot commit this path. Warning previews still draw it.
    bool blocked = false;
    ReflectedAxes axes = unreflectedAxes;
};

// Where a mirror sends what it sees, following chains of mirrors.
ReflectedPath reflectedPath(const ReflectionBoard& board, const MirrorHit& hit)
{
    const Puzzle& puzzle = board.puzzle;
    const GameState& state = board.state;
    const bool sunk = ReflectionBoard::sunk(state, hit.unit);
    ReflectedPath path { .blocked = hit.conflict };
    const auto change = [&](auto&& image) {
        for (GridPosition3& axis : path.axes) axis = image(axis);
    };

    // Traced from the mirror, though light travels from the unit.
    DrawnRay input { { puzzle, hit.cell, hit.input } };
    // How the ray has turned so far, undone on the way back.
    std::array<GridPosition3, 3> seen {
        GridPosition3 { 1, 0, 0 }, GridPosition3 { 0, 1, 0 }, GridPosition3 { 0, 0, 1 } };
    const auto turnSeen = [&](auto&& image) {
        for (GridPosition3& axis : seen) axis = image(axis);
    };
    for (int step = 1; step <= hit.distance; ++step) {
        const GridPosition3 before = input.ray.direction;
        input.advance();
        if (input.ray.direction != before) {
            turnSeen([&](GridPosition3 axis) { return turned(axis, before, input.ray.direction); });
        }
        if (step == hit.distance) break;
        const GridPosition3 arrival = input.ray.direction;
        if (const auto onward =
                board.turned(input.ray.cell, arrival)) {
            input.finishRun();
            input.ray.direction = onward->offset;
            const GridPosition3 normal { onward->offset.x - arrival.x,
                onward->offset.y - arrival.y, onward->offset.z - arrival.z };
            turnSeen([&](GridPosition3 axis) { return mirrored(axis, normal); });
        }
    }
    input.finishRun();
    for (const MirrorBeamSegment& run : std::views::reverse(input.runs)) {
        path.beamSegments.push_back({ run.to, run.from, run.toEdge, run.fromEdge });
    }
    // These turns only swap and flip axes, so the way back is the transpose.
    change([&](GridPosition3 axis) {
        const auto along = [&](GridPosition3 other) {
            return axis.x * other.x + axis.y * other.y + axis.z * other.z;
        };
        return GridPosition3 { along(seen[0]), along(seen[1]), along(seen[2]) };
    });
    const GridPosition3 surface { hit.input.x - hit.output.x,
        hit.input.y - hit.output.y, hit.input.z - hit.output.z };
    change([&](GridPosition3 axis) { return mirrored(axis, surface); });

    DrawnRay output { { puzzle, hit.cell, hit.output } };
    for (int step = 1; step <= hit.distance; ++step) {
        path.blocked = path.blocked ||
            platformClosesWay(puzzle, state, output.ray.cell, output.ray.direction);
        const GridPosition3 before = output.ray.direction;
        output.advance();
        auto& [ignored, cell, direction] = output.ray;
        if (direction != before) {
            change([&](GridPosition3 axis) { return turned(axis, before, direction); });
        }
        // A mirror turns a reflection that comes to its front. Its back is in the
        // way like any other unit.
        if (const auto onward = board.turned(cell, direction)) {
            output.finishRun();
            const GridPosition3 normal { onward->offset.x - direction.x,
                onward->offset.y - direction.y, onward->offset.z - direction.z };
            change([&](GridPosition3 axis) { return mirrored(axis, normal); });
            direction = onward->offset;
            // Entering a reflector consumes a step, so a path cannot
            // end on one.
            path.blocked = path.blocked || step == hit.distance;
            continue;
        }
        // There is no bottom to land on under the board.
        path.blocked = path.blocked || !board.admits(cell, hit.fromWater) ||
            board.otherUnitIn(cell, hit.unit) || cell.z < 0;
    }
    output.finishRun();
    path.beamSegments.insert(
        path.beamSegments.end(), output.runs.begin(), output.runs.end());
    path.cell = output.ray.cell;
    if (board.inWater(path.cell)) {
        // Only what lies in the water already stays under it.
        path.sunk = true;
        path.blocked = path.blocked || !sunk;
        ++path.cell.z;
    }
    return path;
}

// The image of a level direction, or the same one if the mirrors stand it up.
MoveDirection imageOf(const ReflectedPath& path, MoveDirection heading)
{
    const GridPosition offset = directionOffset(heading);
    const auto part = [&](auto member) {
        return offset.x * path.axes[0].*member + offset.y * path.axes[1].*member;
    };
    const GridPosition image { part(&GridPosition3::x), part(&GridPosition3::y) };
    for (const MoveDirection direction : { MoveDirection::Up, MoveDirection::Down,
             MoveDirection::Left, MoveDirection::Right }) {
        if (directionOffset(direction) == image) return direction;
    }
    return heading;
}

// Turns a unit as its image in the mirrors is turned.
void turnAsImage(GameState::Player& player, const ReflectedPath& path)
{
    // One that never moved looks down, without saying so.
    const MoveDirection heading = playerFacing(player);
    const MoveDirection image = imageOf(path, heading);
    if (image != heading) player.facing = image;
}
void turnAsImage(GameState::Movable& movable, const ReflectedPath& path)
{
    if (movable.crystalOrigin) {
        auto& origin = *movable.crystalOrigin;
        const MoveDirection heading =
            origin.facing.value_or(rotateDirection(MoveDirection::Down, origin.quarterTurns));
        const MoveDirection image = imageOf(path, heading);
        if (image != heading) origin.facing = image;
    }
    const TileType turning = movable.crystalOrigin && movable.crystalOrigin->turret
        ? *movable.crystalOrigin->turret : movable.type;
    if (tileTypeIsMirror(movable.type)) {
        // Both faces of the image, in either order.
        const auto sideOf = [](GridPosition3 face) {
            return face.y != 0 ? (face.y < 0 ? MoveDirection::Up : MoveDirection::Down)
                               : (face.x < 0 ? MoveDirection::Left : MoveDirection::Right);
        };
        const auto facesAfter = [&](int turns) {
            const auto faces = *mirrorFaces(rotateTileType(movable.type, movable.quarterTurns + turns));
            return std::pair { sideOf(faces.first), sideOf(faces.second) };
        };
        const auto [first, second] = facesAfter(0);
        const std::pair image { imageOf(path, first), imageOf(path, second) };
        for (int turns = 1; turns < 4; ++turns) {
            const auto turned = facesAfter(turns);
            if (turned != image && std::pair { turned.second, turned.first } != image) continue;
            movable.quarterTurns = addQuarterTurns(movable.quarterTurns, turns);
            break;
        }
    } else if (const auto authored = tileDirection(turning)) {
        const MoveDirection heading = rotateDirection(*authored, movable.quarterTurns);
        movable.quarterTurns = addQuarterTurns(
            movable.quarterTurns, quarterTurnsBetween(heading, imageOf(path, heading)));
    }
}
void turnAsImage(GameState::Enemy&, const ReflectedPath&) {}

bool liveCellsAreUnique(const Puzzle& puzzle, const GameState& state)
{
    const auto shared = [&](const auto& units) {
        return std::ranges::any_of(units, [&](const auto& unit) {
            return isLive(unit) && !isThinFloor(unit) &&
                liveIndexAt(units, unit.cell, static_cast<std::size_t>(&unit - units.data()));
        });
    };
    if (shared(state.players) || shared(state.movables) || shared(state.enemies)) {
        return false;
    }
    return std::ranges::none_of(state.movables, [&](const GameState::Movable& movable) {
        const auto hero = isLive(movable) && !isThinFloor(movable)
            ? liveIndexAt(state.players, movable.cell) : std::nullopt;
        // An Engineer may stand on a gem.
        return hero && (movable.type != TileType::Gem ||
            characterOf(puzzle, state.players[*hero]) != CharacterType::Engineer);
    }) && std::ranges::none_of(state.enemies, [&](const GameState::Enemy& enemy) {
        return isLive(enemy) && (liveIndexAt(state.players, enemy.cell) ||
            liveIndexAt(state.movables, enemy.cell));
    });
}

struct ActivationSignals {
    GameState state;
    bool pulse = false;
    bool toggled = false;
};

ActivationSignals activationSignals(const Puzzle& puzzle, const GameState& state)
{
    ActivationSignals result { .state = state };
    result.state.activeButtons = activatableButtons(puzzle, state);
    result.pulse = !result.state.activeButtons.empty();
    const auto levers = activatableLevers(puzzle, state);
    result.toggled = !levers.empty();
    if (result.toggled) {
        result.state.activeLevers.clear();
        // Sample switches from the starting board, before any reflections.
        for (const GridPosition3 cell : puzzle.pressurePlates()) {
            if (tileTypeIsLever(puzzle.plateAt(cell).value_or(TileType::Air)) &&
                contains(state.activeLevers, cell) != contains(levers, cell)) {
                result.state.activeLevers.push_back(cell);
            }
        }
    }
    return result;
}

// Force Push moves across fixed terrain without treating the intervening
// cells as swept volume. The first cell that admits the unit is mandatory: another
// movable or hero there joins the cascade, while an enemy blocks it. What
// stands on a unit stays where it is, and comes down when that is gone.
bool forcePushUnit(
    const Puzzle& puzzle, GameState& state, UnitAt unit,
    MoveDirection direction, std::vector<UnitAt>& moved,
    std::span<const EntityId> alreadyMoved, const PressurePlateActivityTracker& plateActivity)
{
    const GridPosition3 from = unitCell(state, unit);
    if (unit.kind == EntityKind::Enemy || !isLive(state, unit) || isUnitLocked(puzzle, state, from) ||
        contains(moved, unit) || contains(alreadyMoved, unitId(state, unit))) return false;
    // A pad goes with what is on it.
    const auto riders = unit.kind == EntityKind::Movable && isThinFloor(state.movables[unit.index])
        ? platformRiders(puzzle, state, unit.index) : std::vector<UnitAt> {};
    const auto recordMoved = [&] {
        moved.push_back(unit);
        for (const UnitAt rider : riders) {
            if (!contains(moved, rider)) moved.push_back(rider);
        }
        plateActivity.observe(state);
    };
    const bool organic = unitIsOrganic(state, unit);
    const auto fixedAt = [&](GridPosition3 cell) {
        return (!cellAllowsEntity(puzzle, state, cell) &&
                   !(organic && beamAdmits(puzzle, state, from, cell))) ||
            (liveUnitAt(state, cell) && isUnitLocked(puzzle, state, cell));
    };
    const int stepDistance = unitStepDistance(puzzle, state, unit);
    GridPosition3 target;
    if (const auto jump = unitTeleportTarget(puzzle, state, unit, direction)) {
        if (jump->lethal) {
            loseToVoid(state, unit, riders, jump->cell);
            recordMoved();
            return true;
        }
        target = jump->cell;
        if (target == from || fixedAt(target) || liveUnitAt(state, target)) return false;
    } else {
        target = movementTarget(from, direction, stepDistance);
        while (puzzle.inStandingBounds(target) && fixedAt(target)) {
            target = movementTarget(target, direction, stepDistance);
        }
    }
    if (!puzzle.inStandingBounds(target)) return false;
    if (const auto blocker = liveUnitAt(state, target);
        blocker && !forcePushUnit(
            puzzle, state, *blocker, direction, moved, alreadyMoved, plateActivity)) return false;
    if (!ridersCanMove(puzzle, state, riders, from, target, true)) return false;
    setUnitCell(state, unit, target);
    if (unit.kind == EntityKind::Movable) {
        auto& movable = state.movables[unit.index];
        const FallResult fall = movableFallTarget(puzzle, state, unit.index, target, noLayer);
        movable.sliding = keepsHeading(puzzle, state, movable, fall) ||
                (fall.restsAt(target) && !fall.held &&
                    (movable.type == TileType::Ice || isIceFloor(puzzle, state, target)) &&
                    canStartSlide(puzzle, state, target, direction, stepDistance, unit))
            ? std::optional(direction) : std::nullopt;
    } else {
        stopUnit(state, unit);
    }
    for (const UnitAt rider : riders) {
        carryRider(puzzle, state, rider, riderLanding(from, target, unitCell(state, rider)));
        stopUnit(state, rider);
    }
    recordMoved();
    return true;
}

struct ForcePushResult {
    // Movables and heroes.
    std::vector<EntityId> units;
    std::vector<EntityId> players;
};

ForcePushResult applyForcePushes(
    const Puzzle& puzzle, const GameState& before, GameState& after, bool& signalChanged)
{
    ForcePushResult result;
    for (std::size_t actor = 0; actor < before.players.size(); ++actor) {
        const auto& player = before.players[actor];
        if (player.dead || !hasAbility(puzzle, player, CharacterAbility::ForcePush)) continue;
        const auto direction = playerFacing(player);
        const auto unit = liveUnitAt(before, movementTarget(player.cell, direction));
        // Mirrors and earlier successful casters own their already-displaced
        // targets. They cannot receive a second displacement in this action.
        if (!unit || unit->kind == EntityKind::Enemy || contains(result.units, unitId(before, *unit)) ||
            (unit->kind == EntityKind::Movable
                ? after.movables[unit->index] != before.movables[unit->index]
                : after.players[unit->index] != before.players[unit->index])) continue;
        GameState trial = after;
        std::vector<UnitAt> moved;
        bool trialSignalsChanged = false;
        const PressurePlateActivityTracker tracker { puzzle, before, &trialSignalsChanged };
        if (!forcePushUnit(puzzle, trial, *unit, direction, moved, result.units, tracker) ||
            !liveCellsAreUnique(puzzle, trial)) continue;
        // Wait for the entire cascade so a following rock can fall into
        // the hole left by the one ahead of it.
        for (const UnitAt movedUnit : moved) {
            const auto from = unitCell(after, movedUnit);
            if (from != unitCell(trial, movedUnit)) {
                crumbleFloorOnDeparture(puzzle, trial, from);
            }
        }
        after = std::move(trial);
        signalChanged = signalChanged || trialSignalsChanged;
        result.players.push_back(unitId(before, { EntityKind::Player, actor }));
        for (const UnitAt movedUnit : moved) {
            const auto id = unitId(after, movedUnit);
            if (!contains(result.units, id)) result.units.push_back(id);
        }
    }
    return result;
}

bool applyRotatorPowerups(const Puzzle& puzzle, const GameState& before, GameState& after)
{
    // Use the original light paths and hero headings, even when Force Push
    // moves the emitter or a mirror during this same activation.
    struct Target {
        std::size_t emitter;
        MoveDirection facing;
    };
    std::optional<BeamTrace> trace;
    std::vector<Target> targets;
    for (const auto& player : before.players) {
        if (player.dead || !hasAbility(puzzle, player, CharacterAbility::Rotator)) continue;
        if (!trace) trace = traceBeams(puzzle, before);
        for (const auto& lit : trace->cells) {
            if (lit.cell != player.cell) continue;
            const auto index = trace->segments[lit.segment].emitter;
            if (!beamEmitterDirection(before.movables[index])) continue;
            // A folded beam can visit a hero twice. As with Force Push, the
            // first eligible hero in player order claims a shared target.
            if (!contains(targets, index, &Target::emitter)) {
                targets.push_back({ index, playerFacing(player) });
            }
        }
    }

    // Turn lower carriers first so a targeted emitter riding another one
    // can still finish at its own requested heading.
    std::ranges::sort(targets, {}, [&](const Target& target) {
        return after.movables[target.emitter].cell.z;
    });
    bool rotated = false;
    for (const auto& [index, facing] : targets) {
        const int turns = quarterTurnsBetween(*beamEmitterDirection(after.movables[index]), facing);
        if (turns == 0) continue;
        rotateUnit(after, { EntityKind::Movable, index }, turns);
        for (const auto rider : platformRiders(puzzle, after, index)) rotateUnit(after, rider, turns);
        rotated = true;
    }
    return rotated;
}

// Changes the color of the lamp in front of each hero that has a Prism. A lamp
// that Force Push launched in this same activation changes as well.
bool applyPrisms(const Puzzle& puzzle, const GameState& before, GameState& after)
{
    bool changed = false;
    for (const auto& player : before.players) {
        if (player.dead || !hasAbility(puzzle, player, CharacterAbility::Prism)) continue;
        const auto index = liveIndexAt(before.movables, movementTarget(player.cell, playerFacing(player)));
        if (!index) continue;
        const TileType lamp = before.movables[*index].type;
        // For two heroes at one lamp it is one change.
        const TileType painted = prismaticLamp(lamp);
        if (painted == lamp) continue;
        after.movables[*index].type = painted;
        changed = true;
    }
    return changed;
}

struct Reflections {
    std::vector<MirrorEntityPreview> entities;
    // Every displaced unit and new copy: heroes, movables, then enemies, each
    // in state order.
    std::vector<UnitAt> moved;
};

// Images of one unit can meet, and are one unit again. Two heroes with
// different controllers still collide and invalidate the activation.
bool imagesUnite(const GameState::Player& a, const GameState::Player& b)
{
    return a.character == b.character && a.abilityGrants == b.abilityGrants &&
        a.controller != invalidEntityId && a.controller == b.controller;
}
bool imagesUnite(const GameState::Movable& a, const GameState::Movable& b)
{
    if (a.type != b.type || a.crystalOrigin.has_value() != b.crystalOrigin.has_value()) {
        return false;
    }
    // Not even which way they look tells two crystals or two turrets apart.
    return !a.crystalOrigin || (a.crystalOrigin->character == b.crystalOrigin->character &&
        a.crystalOrigin->controller == b.crystalOrigin->controller &&
        a.crystalOrigin->turret == b.crystalOrigin->turret &&
        a.crystalOrigin->abilityGrants == b.crystalOrigin->abilityGrants);
}
bool imagesUnite(const GameState::Enemy&, const GameState::Enemy&) { return true; }

std::vector<EntityId>* gemsCarriedBy(GameState::Player& player) { return &player.carriedGems; }
std::vector<EntityId>* gemsCarriedBy(GameState::Movable& movable)
{
    return movable.crystalOrigin ? &movable.crystalOrigin->carriedGems : nullptr;
}
std::vector<EntityId>* gemsCarriedBy(GameState::Enemy&) { return nullptr; }

// Keeps the first of the units that met and remaps every preview before the
// redundant records go.
template<class Unit>
void uniteImages(std::vector<Unit>& units, EntityKind kind, Reflections& reflections)
{
    std::vector<std::size_t> images;
    for (const UnitAt unit : reflections.moved) {
        if (unit.kind == kind) images.push_back(unit.index);
    }
    std::ranges::sort(images);
    std::vector<std::size_t> kept(units.size());
    for (std::size_t i = 0; i < kept.size(); ++i) kept[i] = i;
    std::vector<char> gone(units.size());
    for (std::size_t later = 1; later < images.size(); ++later) {
        for (std::size_t earlier = 0; earlier < later; ++earlier) {
            Unit& first = units[images[earlier]];
            Unit& second = units[images[later]];
            if (gone[images[earlier]] || first.cell != second.cell || !imagesUnite(first, second)) {
                continue;
            }
            if (auto* gems = gemsCarriedBy(first)) {
                const auto& more = *gemsCarriedBy(second);
                gems->insert(gems->end(), more.begin(), more.end());
            }
            kept[images[later]] = images[earlier];
            gone[images[later]] = 1;
            break;
        }
    }
    if (std::ranges::find(gone, 1) == gone.end()) return;
    std::vector<std::size_t> position(units.size());
    std::vector<Unit> united;
    united.reserve(units.size());
    for (std::size_t i = 0; i < units.size(); ++i) {
        position[i] = united.size();
        if (!gone[i]) united.push_back(std::move(units[i]));
    }
    units = std::move(united);
    const auto now = [&](std::size_t index) { return position[kept[index]]; };
    for (auto& entity : reflections.entities) {
        const EntityKind of = entity.player ? EntityKind::Player
            : entity.enemy ? EntityKind::Enemy : EntityKind::Movable;
        if (of == kind) entity.resultIndex = now(entity.resultIndex);
    }
    std::vector<UnitAt> moved;
    for (UnitAt unit : reflections.moved) {
        if (unit.kind == kind) unit.index = now(unit.index);
        if (!contains(moved, unit)) moved.push_back(unit);
    }
    reflections.moved = std::move(moved);
}

// Moves every unit a magic mirror reflects, and copies one that several of them
// reflect. No value when any path is blocked, since the reflections are one
// transaction.
std::optional<Reflections> reflectUnits(
    const ReflectionBoard& board, const GameState& before, GameState& after)
{
    const Puzzle& puzzle = board.puzzle;
    Reflections result;
    const std::vector<MirrorHit> hits = mirrorHits(board);
    if (hits.empty()) return result;

    EntityId nextEntityId = 1;
    const auto reserveIds = [&](const auto& units) {
        for (const auto& unit : units) nextEntityId = std::max(nextEntityId, unit.id + 1);
    };
    reserveIds(before.players);
    reserveIds(before.movables);
    reserveIds(before.enemies);

    bool blocked = false;
    const auto reflectAll = [&](EntityKind kind, const auto& sources, auto& images) {
        for (std::size_t source = 0; source < sources.size(); ++source) {
            const UnitAt unit { kind, source };
            if (!contains(hits, unit, &MirrorHit::unit) ||
                isUnitLocked(puzzle, before, sources[source].cell)) {
                continue;
            }
            std::size_t reflection = 0;
            for (const MirrorHit& hit : hits) {
                if (hit.unit != unit) continue;
                ReflectedPath path = reflectedPath(board, hit);
                blocked = blocked || path.blocked;
                std::size_t index = source;
                if (reflection != 0) {
                    index = images.size();
                    auto& copy = images.emplace_back(sources[source]);
                    copy.id = nextEntityId++;
                    if constexpr (requires { copy.controller; }) {
                        copy.controller = playerControllerId(before, source);
                    }
                    if (auto* gems = gemsCarriedBy(copy)) gems->clear();
                }
                images[index].cell = path.cell;
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(images[index])>, GameState::Movable>) {
                    images[index].fallen = path.sunk;
                }
                if constexpr (requires { images[index].enteredWardrobe; }) {
                    images[index].enteredWardrobe.reset();
                }
                turnAsImage(images[index], path);
                images[index].tumbling = !path.sunk && path.axes[2] != unreflectedAxes[2];
                stopUnit(after, { kind, index });
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(images[index])>, GameState::Movable>) {
                    // Taken out of its skip, a stone skips on the way the glass turned it.
                    if (sources[source].sliding && tileTypeIsSkippingStone(sources[source].type)) {
                        images[index].sliding = imageOf(path, *sources[source].sliding);
                    }
                }
                result.moved.push_back({ kind, index });
                result.entities.push_back({
                    .player = kind == EntityKind::Player,
                    .enemy = kind == EntityKind::Enemy,
                    .playerIndex = kind == EntityKind::Player ? source : 0,
                    .reflectionIndex = reflection,
                    .resultIndex = index,
                    .movableIndex = kind == EntityKind::Movable ? source : 0,
                    .enemyIndex = kind == EntityKind::Enemy ? source : 0,
                    .start = sources[source].cell,
                    .destination = path.cell,
                    .axes = path.axes,
                    .beamSegments = std::move(path.beamSegments),
                });
                ++reflection;
            }
        }
    };
    reflectAll(EntityKind::Player, before.players, after.players);
    reflectAll(EntityKind::Movable, before.movables, after.movables);
    reflectAll(EntityKind::Enemy, before.enemies, after.enemies);
    if (blocked) return std::nullopt;
    uniteImages(after.players, EntityKind::Player, result);
    uniteImages(after.movables, EntityKind::Movable, result);
    uniteImages(after.enemies, EntityKind::Enemy, result);
    for (const UnitAt unit : result.moved) {
        if (unit.kind != EntityKind::Movable) continue;
        auto& stone = after.movables[unit.index];
        // Nothing else has room in the water that one of them lies in.
        if (stone.fallen && std::ranges::count_if(after.movables, [&](const auto& other) {
                return other.fallen && !other.dead && other.cell == stone.cell;
            }) > 1) {
            return std::nullopt;
        }
        if (stone.sliding && !keepsHeading(puzzle, after, stone,
                movableFallTarget(puzzle, after, unit.index, stone.cell, noLayer))) {
            stone.sliding.reset();
        }
    }
    return result;
}

// Only those that light takes along are still falling once they are on a floor.
void standUpAtRest(const Puzzle& puzzle, GameState& state)
{
    const auto settle = [&](EntityKind kind, auto& units) {
        for (std::size_t index = 0; index < units.size(); ++index) {
            if (units[index].tumbling && !isFalling(puzzle, state, { kind, index })) {
                units[index].tumbling = false;
            }
        }
    };
    settle(EntityKind::Player, state.players);
    settle(EntityKind::Movable, state.movables);
    settle(EntityKind::Enemy, state.enemies);
}

enum class Reflecting : bool { No, Yes };

// `leavesFalling` is as for a step.
std::optional<MirrorActivationPreview> attemptActivation(
    const Puzzle& puzzle,
    const GameState& state,
    const ActivationSignals& signals,
    Reflecting reflecting,
    bool usePowerups,
    bool leavesFalling = false)
{
    GameState after = signals.state;
    // A complete ON/OFF pulse changes collision and support during this
    // transaction even when every settled endpoint is identical.
    bool pressurePlateActivityChanged = signals.pulse;
    const PressurePlateActivityTracker plateActivity {
        puzzle, state, &pressurePlateActivityChanged,
    };
    Reflections reflections;
    if (reflecting == Reflecting::Yes) {
        auto reflected = reflectUnits({ puzzle, signals.state }, state, after);
        if (!reflected) {
            return std::nullopt;
        }
        reflections = std::move(*reflected);
    }
    if (!liveCellsAreUnique(puzzle, after)) {
        return std::nullopt;
    }

    auto& entities = reflections.entities;
    FallImpacts impacts;
    for (const auto& entity : entities) {
        if (entity.start != entity.destination) {
            crumbleFloorOnDeparture(puzzle, after, entity.start);
        }
    }
    standUpAtRest(puzzle, after);
    // Nothing is reflected into the void.
    if (std::ranges::any_of(reflections.moved, [&](UnitAt unit) {
            return !ReflectionBoard::sunk(after, unit) &&
                !unitFallTarget(puzzle, after, unit, unitCell(after, unit)).supported;
        })) {
        return std::nullopt;
    }

    ForcePushResult force;
    bool changedEmitters = false;
    std::vector<char> elevatorRides;
    if (usePowerups) {
        elevatorRides = elevatorsUnderHeroes(puzzle, state);
        force = applyForcePushes(puzzle, state, after, pressurePlateActivityChanged);
        changedEmitters = applyRotatorPowerups(puzzle, state, after);
        changedEmitters = applyPrisms(puzzle, state, after) || changedEmitters;
    }
    (void)collectPowerups(puzzle, after);
    const bool rides = contains(elevatorRides, char { true });
    const bool switched = signals.pulse || signals.toggled || rides;
    if ((entities.empty() && !switched && force.players.empty() && !changedEmitters) ||
        !liveCellsAreUnique(puzzle, after) || (!switched && after == state)) {
        return std::nullopt;
    }
    std::vector<PistonChange> pistonChanges;
    if (signals.pulse && !state.activeButtons.empty()) {
        // Each key press is a new edge, including consecutive presses while
        // the hero remains on the same button.
        GameState released = state;
        released.activeButtons.clear();
        settleDevices(puzzle, released, after, plateActivity, impacts, elevatorRides);
    } else {
        settleDevices(puzzle, state, after, plateActivity, impacts, elevatorRides);
    }
    // The gates of a button are open only for as long as the pulse lasts, so
    // what they let fall comes down within it.
    if (signals.pulse) {
        settleFalls(puzzle, after, &pressurePlateActivityChanged, impacts.lightMoves);
    }
    applyPistonChanges(
        puzzle, state, after, &pressurePlateActivityChanged, &pistonChanges, signals.pulse,
        &impacts.lightMoves);
    MirrorActivationPreview reactions;
    if (after != state) reactToActivation(puzzle, state, after, reactions);
    pistonChanges.insert(
        pistonChanges.end(), reactions.pistonChanges.begin(), reactions.pistonChanges.end());
    impacts.lightMoves.insert(
        impacts.lightMoves.end(), reactions.lightMoves.begin(), reactions.lightMoves.end());
    if (!leavesFalling) {
        settleFalls(puzzle, after, &pressurePlateActivityChanged, impacts.lightMoves);
    }
    standUpAtRest(puzzle, after);
    (void)collectPowerups(puzzle, after);
    // A lift whose shaft is blocked does not move.
    if (rides && !signals.pulse && after == state) return std::nullopt;
    for (MirrorEntityPreview& entity : entities) {
        const auto sinks = [&](const auto& unit, bool sunk) {
            return sunk && unit.cell == entity.destination;
        };
        if (entity.player) {
            const auto& hero = after.players[entity.resultIndex];
            entity.fallen = sinks(hero, hero.drowned);
        } else if (entity.enemy) {
            const auto& enemy = after.enemies[entity.resultIndex];
            entity.fallen = sinks(enemy, enemy.fallen);
        } else {
            const auto& thing = after.movables[entity.resultIndex];
            entity.fallen = sinks(thing, thing.fallen);
        }
    }
    return MirrorActivationPreview {
        .after = std::move(after),
        .entities = std::move(entities),
        .pressurePlateActivityChanged =
            pressurePlateActivityChanged || reactions.pressurePlateActivityChanged,
        .forcePushedUnits = std::move(force.units),
        .forcePushPlayers = std::move(force.players),
        .rotatedEmitters = changedEmitters,
        .pistonChanges = std::move(pistonChanges),
        .lightMoves = std::move(impacts.lightMoves),
        .turretShots = std::move(reactions.turretShots),
        .pulsedButtons = signals.pulse ? signals.state.activeButtons
                                       : std::vector<GridPosition3> {},
    };
}

} // namespace

std::optional<MirrorActivationPreview> previewMirrorActivation(
    const Puzzle& puzzle, const GameState& state)
{
    return attemptActivation(puzzle, state, { .state = state }, Reflecting::Yes, false);
}

std::optional<MirrorActivationPreview> previewActivation(
    const Puzzle& puzzle, const GameState& state, bool leavesFalling)
{
    const ActivationSignals signals = activationSignals(puzzle, state);
    auto preview = attemptActivation(
        puzzle, state, signals, Reflecting::Yes, true, leavesFalling);
    // Invalid reflections do not discard independent switches or powerups.
    return preview ? std::move(preview)
                   : attemptActivation(
                         puzzle, state, signals, Reflecting::No, true, leavesFalling);
}

InvalidMirrorPreview previewInvalidMirrors(
    const Puzzle& puzzle, const GameState& state)
{
    if (allPlayersDead(state)) {
        return {};
    }
    const ActivationSignals signals = activationSignals(puzzle, state);
    // Validate the full reflection transaction, before the independent switch
    // fallback. This also detects unsupported landings and destination clashes.
    const auto valid = attemptActivation(puzzle, state, signals, Reflecting::Yes, true);
    const ReflectionBoard board { puzzle, signals.state };
    InvalidMirrorPreview result;
    std::size_t nextGhostPlayerIndex = valid
        ? valid->after.players.size() : state.players.size();
    const std::vector<MirrorHit> hits = mirrorHits(board);
    const auto inspect = [&](const MirrorEntityPreview& source, UnitAt unit) {
        const bool allInvalid = !valid || isUnitLocked(puzzle, state, source.start);
        std::size_t reflection = 0;
        for (const MirrorHit& hit : hits) {
            if (hit.unit != unit) continue;
            const std::size_t index = reflection++;
            ReflectedPath path = reflectedPath(board, hit);
            if (!allInvalid && !path.blocked) continue;
            MirrorEntityPreview entity = source;
            entity.reflectionIndex = index;
            entity.resultIndex = source.player ? nextGhostPlayerIndex++ : unit.index;
            // Keep the geometric target even when it has no support or is
            // occupied. Warning ghosts describe the attempt, never a state
            // that activation is allowed to commit.
            entity.destination = path.cell;
            entity.fallen = path.sunk;
            entity.axes = path.axes;
            entity.beamSegments = std::move(path.beamSegments);
            result.entities.push_back(std::move(entity));
        }
    };
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        inspect({ .player = true, .playerIndex = i, .start = state.players[i].cell },
            { EntityKind::Player, i });
    }
    for (std::size_t i = 0; i < state.movables.size(); ++i) {
        inspect({ .movableIndex = i, .start = state.movables[i].cell },
            { EntityKind::Movable, i });
    }
    for (std::size_t i = 0; i < state.enemies.size(); ++i) {
        inspect({ .enemy = true, .enemyIndex = i, .start = state.enemies[i].cell },
            { EntityKind::Enemy, i });
    }
    for (const auto& entity : result.entities) {
        for (const auto& segment : entity.beamSegments) {
            if (segment.from == segment.to && segment.fromEdge == segment.toEdge) {
                continue;
            }
            const MirrorBeamSegment reversed {
                segment.to, segment.from, segment.toEdge, segment.fromEdge,
            };
            if (!contains(result.beamSegments, segment) &&
                !contains(result.beamSegments, reversed)) {
                result.beamSegments.push_back(segment);
            }
        }
    }
    return result;
}

std::vector<MirrorBeamSegment> invalidMirrorBeamSegments(
    const Puzzle& puzzle, const GameState& state)
{
    return previewInvalidMirrors(puzzle, state).beamSegments;
}

std::optional<GameState> activate(const Puzzle& puzzle, const GameState& state)
{
    auto preview = previewActivation(puzzle, state);
    return preview ? std::optional(std::move(preview->after)) : std::nullopt;
}

std::optional<GameState> activateMirrors(const Puzzle& puzzle, const GameState& state)
{
    auto preview = previewMirrorActivation(puzzle, state);
    return preview ? std::optional(std::move(preview->after)) : std::nullopt;
}

std::optional<GameState> handleGem(
    const Puzzle& puzzle, const GameState& state, std::optional<EntityId> controller,
    std::vector<PistonChange>* pistonChanges, std::vector<LightMove>* lightMoves,
    bool leavesFalling)
{
    GameState after = state;
    bool changed = false;
    for (std::size_t index = 0; index < after.players.size(); ++index) {
        auto& player = after.players[index];
        if (player.dead || characterOf(puzzle, player) != CharacterType::Engineer ||
            (controller && playerControllerId(state, index) != *controller) ||
            isUnitLocked(puzzle, state, player.cell)) {
            continue;
        }
        if (const auto underfoot = liveIndexAt(after.movables, player.cell)) {
            auto& gem = after.movables[*underfoot];
            if (gem.type != TileType::Gem) continue;
            gem.id = resolvedEntityId(EntityKind::Movable, gem.id, *underfoot);
            player.carriedGems.push_back(gem.id);
            gem.dead = true;
            gem.sliding.reset();
            changed = true;
        } else if (!player.carriedGems.empty() &&
            puzzle.plateAt(player.cell) == TileType::GemReceiver &&
            !liveIndexAt(after.enemies, player.cell)) {
            const auto gem = std::ranges::find_if(after.movables, [&](const auto& candidate) {
                return candidate.id == player.carriedGems.back() &&
                    candidate.type == TileType::Gem && candidate.dead && !candidate.fallen;
            });
            if (gem == after.movables.end()) continue;
            gem->cell = player.cell;
            gem->dead = false;
            gem->sliding.reset();
            player.carriedGems.pop_back();
            changed = true;
        }
    }
    if (!changed) return std::nullopt;

    // Removing or installing a gem changes receiver signals immediately, with
    // the same gate, platform and lost-beam consequences as Activate.
    const PressurePlateActivityTracker plateActivity { puzzle, state };
    FallImpacts impacts;
    settleDevices(puzzle, state, after, plateActivity, impacts);
    applyPistonChanges(puzzle, state, after, nullptr, pistonChanges, false, &impacts.lightMoves);
    if (!leavesFalling) settleFalls(puzzle, after, nullptr, impacts.lightMoves);
    if (lightMoves) *lightMoves = std::move(impacts.lightMoves);
    (void)collectPowerups(puzzle, after);
    return after;
}

namespace {

// Keep resolver indices stable while a living unit changes entity kind.
// Temporary slots are dead until used and are removed before publishing state.
std::size_t allocateCrystalSlots(
    GameState& state, const Puzzle& puzzle,
    std::optional<MoveDirection> input, const StepScope& scope)
{
    const auto crystallizerMayAct = [&] {
        for (std::size_t i = 0; i < state.players.size(); ++i) {
            const auto& player = state.players[i];
            if (!player.dead && hasAbility(puzzle, player, CharacterAbility::Crystallize) &&
                (scope.wholeWorld() ||
                    contains(scope.actors, unitId(state, { EntityKind::Player, i })))) {
                return true;
            }
        }
        return std::ranges::any_of(state.wardrobes, [](const auto& wardrobe) {
            return baseCharacterAbilities(wardrobe.character).has(CharacterAbility::Crystallize);
        });
    };
    if (input && crystallizerMayAct()) {
        state.movables.resize(
            state.movables.size() + state.players.size() + state.enemies.size(),
            GameState::Movable { .dead = true });
    }
    return state.movables.size();
}

// Where a step reports what happened along the way. An empty sink skips the
// work of collecting that event.
struct StepEventSinks {
    std::vector<TurretShot>* turretShots = nullptr;
    std::vector<PortalTransit>* portalTransits = nullptr;
    bool* pressurePlateActivityChanged = nullptr;
    std::vector<CrystalChange>* crystalChanges = nullptr;
    std::vector<PistonChange>* pistonChanges = nullptr;
    std::vector<LightMove>* lightMoves = nullptr;
    std::optional<GameState>* calledLift = nullptr;
};

// Resolves one world step as repeated simultaneous one-tile micro-steps.
//
// Entities are indexed uniformly: the movables first, then the players, then
// the enemies. Each pass visits them in that order, so the players
// deliberately resolve after the movables and mid-pass fall interactions stay
// exactly as recorded solutions expect.
//
// A micro-step runs five named phases:
//   deriveIntents  - what does each entity want, given momentum, input,
//                    belts, and its movement source's remaining budget?
//   markContested  - simultaneous intents for one destination all lose;
//                    without this pre-pass, storage order would pick a winner.
//   resolveMoves   - multi-pass move resolution, so an entity blocked only
//                    by another entity that vacates its cell this micro-step
//                    still advances; direct input may push a resolved
//                    blocker. Each entity moves at most once per micro-step.
//   linked moves   - successful movable displacements are repeated by the
//                    other members of their color group when space permits.
//   settleBlocked  - anything with an intent that could not move is in a
//                    mutual block; blocked slide momentum does not survive.
//
// Micro-steps repeat until one completes with no movement at all.
//
// A scope restricts which entities may act. Out-of-scope entities keep every
// passive role they had - they block, support, and stop slides - but derive no
// intent. An action can still pull a bystander into its closure by exposing it
// to a turret or enemy. An empty scope means everything acts, which is the
// behaviour every existing save was written against.
class MicroStepResolver {
public:
    MicroStepResolver(
        const Puzzle& puzzle,
        const GameState& before,
        GameState& after,
        std::optional<MoveDirection> playerInput,
        const StepRates& rates,
        const StepScope& scope,
        const StepEventSinks& events = {})
        : board_(puzzle)
        , after_(after)
        , events_(events)
        , plateActivity_ { puzzle, before, events.pressurePlateActivityChanged }
        , playerInput_(playerInput)
        , rates_(rates)
        , deferLilyPadStreamRides_(scope.deferLilyPadStreamRides && !playerInput)
        , staying_(scope.staying)
        , originalMovableCount_(after.movables.size())
        , movableCount_(allocateCrystalSlots(after, puzzle, playerInput, scope))
        , playerCount_(after.players.size())
        , status_(movableCount_ + playerCount_ + after.enemies.size())
        , rotatorsEngagedAtStart_(rotatorEngagement(puzzle, after))
        , elevatorCalls_(puzzle.elevators().size())
        , elevatorsAnsweredThisAction_(puzzle.elevators().size())
        , minecartsEngagedAtStart_(minecartEngagement(puzzle, after))
        , pistonsExtendedThisAction_(puzzle.pistons().size())
    {
        for (std::size_t i = 0; i < status_.size(); ++i) {
            const UnitAt unit = unitAt(i);
            status_[i].done = !isLive(after_, unit);
            status_[i].active = !scope.onlyFalls &&
                (scope.wholeWorld() || contains(scope.actors, unitId(after_, unit)));
        }
        for (std::size_t i = 0; i < std::min({ before.elevators.size(), after.elevators.size(),
                 elevatorsAnsweredThisAction_.size() }); ++i) {
            elevatorsAnsweredThisAction_[i] = before.elevators[i] == after.elevators[i] ? 0 : 1;
        }
        clericAttackProtection_ = clericAttackProtection(board_, after_);
    }

    void run()
    {
        turretSightlines_ = captureTurretSightlines();
        // A mutual face-off is itself an event; it does not need some unrelated
        // actor to move before both turrets fire.
        // So is an enemy that stands beside another or beside a turret.
        while (resolveBlows(Blows::OnFoes)) {
        }
        markDeadEntitiesDone();
        for (;;) {
            bool anyMovement =
                anyBardHasMovementIntent() ? resolveBardMicroStep() : resolveMicroStep();
            // Commit only actual departures, after any cancelled Bard pulse
            // has been replayed and before the next movement attempt.
            crumbleDepartures();
            (void)collectPowerups(board_, after_);
            anyMovement = resolveSupportChanges() || anyMovement;
            (void)collectPowerups(board_, after_);
            anyMovement = bringCalledElevators() || anyMovement;
            if (!anyMovement) {
                break;
            }
            resolveReactions();
        }
        if (faceBlockedCopies()) {
            resolveReactions();
        }
        finish();
    }

    // One layer of every fall, and what that sets off. What falls is part of
    // the action that made it fall, and everything else is scenery to it.
    void runFall()
    {
        turretSightlines_ = captureTurretSightlines();
        beginMicroStep();
        for (Status& status : status_) {
            status.resolved = true;
        }
        for (const UnitAt unit : dropUnsupported(board_, after_, fallImpacts_, staying_)) {
            statusOf(unit).markMoved();
            statusOf(unit).done = true;
        }
        crumbleDepartures();
        (void)collectPowerups(board_, after_);
        (void)resolveSupportChanges();
        resolveReactions();
        finish();
    }

    // What was not in the line of a turret where it stood before is a new target.
    void meetArrivals(const GameState& before)
    {
        turretSightlines_ = turretSightlinesOn(before);
        for (std::size_t i = 0; i < status_.size(); ++i) {
            const UnitAt unit = unitAt(i);
            const auto earlier = unitWithId(before, unit.kind, unitId(after_, unit));
            if (!earlier || unitCell(before, *earlier) != unitCell(after_, unit)) {
                status_[i].active = true;
                status_[i].stirred = true;
                status_[i].movedThisAction = true;
            }
        }
        resolveReactions();
        resolvePistonDevices();
        reportLightMoves();
    }

    // Devices answer once the movement has settled.
    void finish()
    {
        resolvePistonDevices();
        resolveRotators();
        settleSupports();
        resolveMinecarts();
        settleSupports();
        resolvePistonDevices();
        // A pulse supplies input for one complete step, including movement
        // through its gates. Expiration uses normal gate crush/fall reactions.
        after_.activeButtons.clear();
        resolvePistonDevices();
        settleSupports();
        if (resolveLostClericProtection()) {
            (void)resolveSupportChanges();
            resolveReactions();
        }
        finishCrystalChanges();
        (void)collectPowerups(board_, after_);
        reportLightMoves();
    }

    void reportLightMoves()
    {
        if (!events_.lightMoves) return;
        const auto& moves = fallImpacts_.lightMoves;
        events_.lightMoves->insert(events_.lightMoves->end(), moves.begin(), moves.end());
        fallImpacts_.lightMoves.clear();
    }

    [[nodiscard]] bool playerPushedAlly() const { return playerPushedAlly_; }
    [[nodiscard]] const std::vector<EntityId>& walkers() const { return walkers_; }

    // Device strokes have their own physical micro-step. They share the
    // ordinary atomic push path, riders, linked motion and hazard reactions,
    // but never consume a second player command or ambient movement beat.
    void resolvePistonDevices()
    {
        if (board_.pistons().empty()) return;
        if (turretSightlines_.empty()) turretSightlines_ = captureTurretSightlines();
        for (;;) {
            beginMicroStep();
            for (Status& status : status_) {
                status.resolved = true;
            }
            if (!resolvePistons()) break;
            (void)resolveLinkedMoves();
            crumbleDepartures();
            (void)collectPowerups(board_, after_);
            (void)resolveSupportChanges();
            resolveReactions();
            settleSupports();
            resolveRotators();
            rotatorsEngagedAtStart_ = rotatorEngagement(board_, after_);
            resolveMinecarts();
            minecartsEngagedAtStart_ = minecartEngagement(board_, after_);
            settleSupports();
        }
    }

    // A button is a complete pulse inside Activate. Keep the same resolver
    // across both phases so a feedback circuit cannot gain a second stroke
    // when its OFF reactions move another source. No input or ambient beat
    // is spent here; only consequences of the falling signal are settled.
    void finishButtonPulse()
    {
        if (after_.activeButtons.empty()) return;
        if (turretSightlines_.empty()) turretSightlines_ = captureTurretSightlines();
        // The OFF phase has no ambient actors. Only units affected by a
        // retracting head, changing support, or newly exposed sightline join
        // its reactions; an unrelated stationary turret gets no extra beat.
        for (Status& status : status_) {
            status.active = false;
            status.movedThisMicro = false;
        }
        after_.activeButtons.clear();
        plateActivity_.observe(after_);
        resolvePistonDevices();
        (void)resolveSupportChanges();
        resolveReactions();
        resolveRotators();
        rotatorsEngagedAtStart_ = rotatorEngagement(board_, after_);
        settleSupports();
        resolveMinecarts();
        minecartsEngagedAtStart_ = minecartEngagement(board_, after_);
        settleSupports();
        resolvePistonDevices();
        (void)collectPowerups(board_, after_);
    }

private:
    // Where a unit goes when it does not walk there itself.
    struct Displacement {
        GridPosition3 cell {};
        int stepDistance = 1;
        // Pink light takes it to the end of its beam, over anything between.
        bool teleports = false;
        // That end is open, and the unit is lost beyond it.
        bool lethal = false;
    };

    // One entity's part in the current micro-step.
    struct MicroStatus {
        GridPosition3 origin {};
        std::optional<MoveDirection> intent;
        std::optional<GridPosition3> target;
        // How a movable or an enemy reaches `target`.
        Displacement displacement {};
        bool contested = false;
        bool resolved = false;
        bool movedThisMicro = false;
        // Moved or, for a turret, turned since the turrets last looked.
        bool stirred = false;
        // A turret that shot in the volley being resolved.
        bool fired = false;
        bool inputDriven = false; // player only
        int stepDistance = 1;
        std::optional<HeroMovementTarget> beamJump;
        bool beamJumpOccupied = false;
        // In the air, where a hero can only use its power on what it sees.
        bool midAir = false;
        // A live bard moving within range overrides this movable unit's
        // ordinary slide or conveyor intent for the current micro-step.
        // The budget mirrors the bard's movement source so faster configured
        // movement still produces exactly one pulse per bard tile.
        std::optional<MoveDirection> bardDirection;
        int bardMoveBudget = 0;
        bool bardDirectionContested = false;
        bool bardDriven = false;
        bool robotDriven = false;
        // A witch replaces an input-driven walk with one teleport to the
        // nearest visible movable unit on that ray.
        std::optional<UnitAt> witchSwapTarget;
        // The tree whose roots a Druid steps against.
        std::optional<GridPosition3> touchedTree;
        // The empty stop that a hero walked up to, until its lift has come.
        std::optional<GridPosition3> awaitsElevator;
        // Direction of a successful movable displacement, before any portal
        // turned it. Linked groups react after ordinary resolution completes.
        std::optional<MoveDirection> displacedDirection;
    };

    struct Status : MicroStatus {
        // Movement budget consumed, and whether this entity's movement source
        // is finished for the step.
        int consumed = 0;
        std::optional<MoveDirection> inputDirection;
        bool done = false;
        // Yield the rest of this step to the next stream ride.
        bool interceptedByStream = false;
        // Whether this entity may act at all. Deliberately not folded into
        // `done`, which means "has finished acting": an entity that gets pushed
        // joins the causal closure part-way through and has to start acting,
        // and reusing one flag for both would make that indistinguishable from
        // an entity resuming after it had already stopped.
        bool active = false;
        // Whether anything moved it since the action began.
        bool movedThisAction = false;
        // Hit by the fire or the blows being resolved, which all land at once.
        bool shot = false;
        bool struck = false;
        bool crystallized = false;
        EntityId crystalRestorer = invalidEntityId;

        // Moved units belong to the action, whoever moved them, and
        // reactions treat them as just arrived.
        void markMoved()
        {
            active = true;
            resolved = true;
            movedThisMicro = true;
            stirred = true;
            movedThisAction = true;
        }
    };

    // The outcome of one entity's attempt to act on its intent.
    enum class Attempt : uint8_t {
        // Depends on an entity that has not resolved yet. Tried again.
        Waiting,
        // Resolved without changing the board.
        Settled,
        // Resolved, and the board changed.
        Acted,
    };

    // Entity indices

    [[nodiscard]] UnitAt unitAt(std::size_t index) const
    {
        if (index < movableCount_) {
            return { EntityKind::Movable, index };
        }
        index -= movableCount_;
        return index < playerCount_
            ? UnitAt { EntityKind::Player, index }
            : UnitAt { EntityKind::Enemy, index - playerCount_ };
    }

    [[nodiscard]] std::size_t indexOf(UnitAt unit) const
    {
        return unit.kind == EntityKind::Player ? movableCount_ + unit.index
            : unit.kind == EntityKind::Enemy ? movableCount_ + playerCount_ + unit.index
                                             : unit.index;
    }

    [[nodiscard]] Status& statusOf(UnitAt unit) { return status_[indexOf(unit)]; }
    [[nodiscard]] const Status& statusOf(UnitAt unit) const { return status_[indexOf(unit)]; }
    [[nodiscard]] Status& playerStatus(std::size_t playerIndex)
    {
        return status_[movableCount_ + playerIndex];
    }

    [[nodiscard]] GridPosition3 cellOf(std::size_t index) const
    {
        return unitCell(after_, unitAt(index));
    }

    [[nodiscard]] std::optional<MoveDirection>& slidingOf(std::size_t index)
    {
        return visitUnit(after_, unitAt(index),
            [](auto& unit) -> std::optional<MoveDirection>& { return unit.sliding; });
    }

    // Portals

    [[nodiscard]] GridPosition3 movementDestination(
        GridPosition3 origin,
        MoveDirection direction,
        int stepDistance = 1) const
    {
        const auto crossing =
            board_.portalCrossing(origin, directionOffset(direction));
        return crossing ? crossing->exit : movementTarget(origin, direction, stepDistance);
    }

    // Where a unit goes by the light on it, whatever moves it: something else,
    // its own momentum, a belt or a motor.
    [[nodiscard]] Displacement displacementOf(
        UnitAt unit, MoveDirection direction) const
    {
        if (const auto jump = unitTeleportTarget(board_, after_, unit, direction)) {
            return { .cell = jump->cell, .teleports = true, .lethal = jump->lethal };
        }
        const int stepDistance = unitStepDistance(board_, after_, unit);
        return { .cell = movementDestination(unitCell(after_, unit), direction, stepDistance),
            .stepDistance = stepDistance };
    }

    // Terrain keeps a unit out unless green light on the unit and in the cell
    // lets it in. Light is read as it was before anything moved, and the rest
    // from `state`.
    [[nodiscard]] bool terrainAdmits(
        UnitAt unit, GridPosition3 cell, const GameState& state) const
    {
        return cellOpenTo(cell, state) ||
            (unitIsOrganic(after_, unit) &&
                beamAdmits(board_, after_, unitCell(after_, unit), cell));
    }

    // Everything in a micro-step moves at once, so what one of them does to a gate
    // is too late for the others.
    [[nodiscard]] bool cellOpenTo(GridPosition3 cell, const GameState& state) const
    {
        const Puzzle::Gate* gate = gatesAtStart_.empty() ? nullptr : board_.gateAt(cell);
        return gate ? gatesAtStart_[static_cast<std::size_t>(gate - board_.gates().data())] != 0
                    : cellAllowsEntity(board_, state, cell);
    }

    // Pushed and linked units have no intent of their own to validate.
    // They need a clear edge, or an empty exit if a portal takes them.
    [[nodiscard]] bool displacementEdgeClear(UnitAt unit, MoveDirection direction,
        GridPosition3 destination, const GameState& state) const
    {
        const GridPosition3 from = unitCell(after_, unit);
        const auto crossing =
            board_.portalCrossing(from, directionOffset(direction));
        return crossing ? !liveUnitAt(state, crossing->exit)
                        : !edgeBlocksStep(board_, after_, from, destination, unit);
    }

    // Whether the way is clear, leaving what stands at the far end to the
    // caller. A teleport has nothing on its way and pushes nothing.
    [[nodiscard]] bool displacementOpen(UnitAt unit, MoveDirection direction,
        const Displacement& to, const GameState& state) const
    {
        if (to.lethal) return true;
        if (to.teleports) {
            return !liveUnitAt(state, to.cell) && terrainAdmits(unit, to.cell, state);
        }
        return displacementEdgeClear(unit, direction, to.cell, state) &&
            terrainAdmits(unit, to.cell, state);
    }

    // What a portal changes about one move.
    struct PortalPassage {
        // The heading after the move.
        MoveDirection direction;
        int quarterTurns = 0;
        // A slide or belt ride keeps its speed into and out of a portal.
        bool carriesMomentum = false;
    };

    // Reads and records the passage of a unit that is about to leave its cell
    // for `to`.
    PortalPassage passPortal(
        UnitAt unit, MoveDirection direction, GridPosition3 to, int stepDistance = 1)
    {
        const GridPosition3 from = unitCell(after_, unit);
        const GridPosition offset = directionOffset(direction);
        const auto crossing = board_.portalCrossing(from, offset);
        PortalPassage passage { .direction = direction };
        passage.carriesMomentum =
            (crossing || board_.portalCrossing(movementTarget(from, direction, stepDistance), offset)) &&
            (slidingOf(indexOf(unit)) || conveyorDirectionAt(board_, after_, from));
        if (crossing) {
            passage.quarterTurns = crossing->quarterTurns;
            passage.direction = rotateDirection(direction, crossing->quarterTurns);
            if (events_.portalTransits && crossing->exit == to) {
                events_.portalTransits->push_back({
                    .target = { unit.kind, unitId(after_, unit) },
                    .from = from,
                    .entrance = from,
                    .exit = crossing->exit,
                    .direction = passage.direction,
                    .entryDirection = direction,
                });
            }
        }
        return passage;
    }

    // Micro-steps

    void beginMicroStep()
    {
        for (std::size_t i = 0; i < status_.size(); ++i) {
            static_cast<MicroStatus&>(status_[i]) = { .origin = cellOf(i) };
        }
        if (!board_.gates().empty()) gatesAtStart_ = gateOpenness(board_, after_);
    }

    // The light at the start of the micro-step counts: a hero in rock and the
    // lamp that shines on them can move together.
    void findStuck()
    {
        stuck_.clear();
        for (const UnitAt unit : unitsStuckInTerrain(board_, after_)) stuck_.push_back(unitCell(after_, unit));
    }

    [[nodiscard]] bool isUnitLocked(
        const Puzzle& puzzle, const GameState& state, GridPosition3 cell) const
    {
        return isHeldInPlace(puzzle, state, cell) || contains(stuck_, cell);
    }

    [[nodiscard]] bool resolveMicroStep()
    {
        findStuck();
        deriveIntents();
        markContested();
        const bool moved = resolveMoves();
        const bool linked = resolveLinkedMoves();
        settleBlocked();
        return moved || linked;
    }

    // A bard moves its neighbours only when it moves itself. When every bard
    // was blocked, take the micro-step back and repeat it without the pulse.
    [[nodiscard]] bool resolveBardMicroStep()
    {
        const GameState before = after_;
        const std::vector<Status> statusBefore = status_;
        const std::size_t transitCount =
            events_.portalTransits ? events_.portalTransits->size() : 0;
        const std::size_t crystalCount =
            events_.crystalChanges ? events_.crystalChanges->size() : 0;
        const std::size_t impactCount = fallImpacts_.victims.size();
        const std::size_t lightMoveCount = fallImpacts_.lightMoves.size();
        const bool pushedAllyBefore = playerPushedAlly_;

        const bool moved = resolveMicroStep();
        if (anyBardMovedThisMicro()) {
            const bool drifted = moveRaftsForBard(before);
            carryForBard(before);
            return moved || drifted;
        }
        if (!std::ranges::any_of(status_, &Status::bardDriven)) return moved;
        if (events_.portalTransits) {
            events_.portalTransits->resize(transitCount);
        }
        if (events_.crystalChanges) {
            events_.crystalChanges->resize(crystalCount);
        }
        fallImpacts_.victims.resize(impactCount);
        fallImpacts_.lightMoves.resize(lightMoveCount);
        after_ = before;
        status_ = statusBefore;
        playerPushedAlly_ = pushedAllyBefore;
        suppressBardInfluences_ = true;
        const bool movedWithoutPulse = resolveMicroStep();
        suppressBardInfluences_ = false;
        return movedWithoutPulse;
    }

    // A crystal that fills water is a raft: a bard moves it through the water with
    // everything that still stands on it.
    [[nodiscard]] bool moveRaftsForBard(const GameState& before)
    {
        bool anyMovement = false;
        for (bool progressed = true; std::exchange(progressed, false);) {
            for (std::size_t i = 0; i < movableCount_; ++i) {
                Status& status = status_[i];
                if (!status.bardDirection || status.bardDirectionContested || status.movedThisMicro ||
                    !isRaft(i)) {
                    continue;
                }
                const GridPosition3 from = after_.movables[i].cell;
                const GridPosition3 to = movementTarget(from, *status.bardDirection);
                if (!isUnfilledWater(board_, after_, to)) continue;
                // What floats there is in the way. Who has just walked there is not.
                if (const auto there = liveUnitAt(after_, to);
                    there && unitCell(before, *there) == to) {
                    continue;
                }
                std::vector<UnitAt> riders = stackAbove(board_, after_, { from.x, from.y, from.z - 1 });
                if (!riders.empty() && unitCell(before, riders.front()) != from) riders.clear();
                if (!ridersCanMove(board_, after_, riders, from, to)) continue;
                for (const UnitAt rider : riders) {
                    setUnitCell(after_, rider, riderLanding(from, to, unitCell(after_, rider)));
                    statusOf(rider).markMoved();
                }
                after_.movables[i].cell = to;
                status.movedThisMicro = true;
                progressed = anyMovement = true;
            }
        }
        return anyMovement;
    }

    [[nodiscard]] bool isRaft(std::size_t index) const
    {
        const GameState::Movable& movable = after_.movables[index];
        return movable.fallen && !movable.dead && tileTypeIsCrystal(movable.type);
    }

    // What a bard moves takes along whoever stands on it, and that counts on top
    // of the step that they take themselves or for the bard: they go one further.
    void carryForBard(const GameState& before)
    {
        std::vector<std::size_t> units;
        for (std::size_t i = 0; i < status_.size(); ++i) {
            if (isLive(after_, unitAt(i))) units.push_back(i);
        }
        std::ranges::sort(units, {}, [&](std::size_t i) { return status_[i].origin.z; });
        for (const std::size_t i : units) {
            const UnitAt unit = unitAt(i);
            Status& status = status_[i];
            const GridPosition3 origin = status.origin;
            const auto carrier = carrierBeneath(before, origin);
            if (!carrier || *carrier == unit) continue;
            const Status& under = statusOf(*carrier);
            const GridPosition3 cell = unitCell(after_, unit);
            if (!under.movedThisMicro || !under.bardDirection || !carries(*carrier, cell)) continue;
            const MoveDirection direction = *under.bardDirection;
            const bool walks = unit.kind == EntityKind::Player && status.inputDriven &&
                isBard(unit.index) && status.intent == direction;
            if (!walks && status.bardDirection != direction) continue;
            const Displacement to = displacementOf(unit, direction);
            if (to.lethal || isUnitLocked(board_, after_, cell) ||
                !displacementOpen(unit, direction, to, after_) || liveUnitAt(after_, to.cell) ||
                !ridersCanMove(board_, after_, stackAbove(board_, after_, cell), cell, to.cell, to.teleports)) {
                continue;
            }
            if (unit.kind == EntityKind::Movable) {
                applyMovableMove(unit.index, direction, to);
            } else if (unit.kind == EntityKind::Enemy) {
                applyEnemyMove(unit.index, direction, to);
            } else {
                applyDisplacedPlayer(unit.index, direction, to);
                status.markMoved();
                status.done = true;
                noteWalk(unit.index);
            }
        }
    }

    // What a unit in `cell` stands on that a bard can move.
    [[nodiscard]] std::optional<UnitAt> carrierBeneath(const GameState& state, GridPosition3 cell) const
    {
        if (const auto* raft = fallenMovableAt(state, cell)) {
            return UnitAt { EntityKind::Movable,
                static_cast<std::size_t>(raft - state.movables.data()) };
        }
        if (const auto pad = lilyPadAt(state, cell)) return UnitAt { EntityKind::Movable, *pad };
        const GridPosition3 below { cell.x, cell.y, cell.z - 1 };
        return board_.hasGrate(below) ? std::nullopt : liveUnitAt(state, below);
    }

    [[nodiscard]] bool carries(UnitAt carrier, GridPosition3 rider) const
    {
        const GridPosition3 cell = unitCell(after_, carrier);
        const bool raft = carrier.kind == EntityKind::Movable &&
            (isRaft(carrier.index) || isLilyPad(carrier.index));
        return rider == GridPosition3 { cell.x, cell.y, cell.z + (raft ? 0 : 1) };
    }

    void crumbleDepartures()
    {
        for (std::size_t i = 0; i < status_.size(); ++i) {
            const Status& status = status_[i];
            if (status.movedThisMicro && status.origin != cellOf(i)) {
                crumbleFloorOnDeparture(board_, after_, status.origin);
            }
        }
    }

    void settleSupports()
    {
        while (resolveSupportChanges()) {
            resolveReactions();
        }
    }

    // Intents

    struct PlayerMovementIntent {
        MoveDirection direction = MoveDirection::Up;
        int budget = 0;
        bool inputDriven = false;
    };

    // What a hero does by itself. A bard can still move one that does nothing.
    [[nodiscard]] std::optional<PlayerMovementIntent> movementIntentForPlayer(
        std::size_t playerIndex) const
    {
        const GameState::Player& player = after_.players[playerIndex];
        const Status& status = statusOf({ EntityKind::Player, playerIndex });
        if (status.done || !status.active || player.dead ||
            isUnitLocked(board_, after_, player.cell)) {
            return std::nullopt;
        }
        std::optional<PlayerMovementIntent> movement;
        if (player.sliding) {
            movement = { .direction = *player.sliding, .budget = rates_.slide };
        } else if (playerInput_) {
            movement = { .direction = status.inputDirection.value_or(*playerInput_),
                .budget = rates_.playerMove, .inputDriven = true };
        } else if (const auto belt = conveyorDirectionAt(board_, after_, player.cell)) {
            movement = { .direction = *belt, .budget = rates_.conveyor };
        }
        if (!movement || status.consumed >= movement->budget) {
            return std::nullopt;
        }
        // Nobody walks on air, but a spell needs no ground.
        const auto abilities = player.abilities(board_.character());
        return (movement->inputDriven && (abilities.has(CharacterAbility::Swap) ||
                   abilities.has(CharacterAbility::Crystallize))) ||
                !isFalling(board_, after_, { EntityKind::Player, playerIndex })
            ? movement : std::nullopt;
    }

    [[nodiscard]] bool isBard(std::size_t playerIndex) const
    {
        return hasAbility(board_, after_.players[playerIndex], CharacterAbility::MovementAura);
    }

    // A bard moves everything alive around it, and what blocks can be, but not
    // the mirrors, the lamps and the gems, unless in crystal. Heroes that walk by themselves in
    // this step do not need it.
    [[nodiscard]] bool followsBard(UnitAt unit) const
    {
        if (statusOf(unit).done || !isLive(after_, unit)) return false;
        if (unit.kind == EntityKind::Player) return !movementIntentForPlayer(unit.index);
        if (unit.kind == EntityKind::Enemy) return true;
        const TileType type = after_.movables[unit.index].type;
        return (!tileTypeIsMirror(type) || tileTypeIsOrganic(type)) && type != TileType::Gem &&
            (!tileTypeIsBeamEmitter(type) || tileTypeIsCrystalBeamEmitter(type));
    }

    void deriveBardInfluences()
    {
        if (suppressBardInfluences_) {
            return;
        }
        constexpr int reach = 2;
        for (std::size_t playerIndex = 0; playerIndex < playerCount_; ++playerIndex) {
            if (!isBard(playerIndex)) {
                continue;
            }
            const auto bardIntent = movementIntentForPlayer(playerIndex);
            if (!bardIntent) {
                continue;
            }
            const GridPosition3 bard = after_.players[playerIndex].cell;
            for (std::size_t i = 0; i < status_.size(); ++i) {
                const UnitAt unit = unitAt(i);
                const bool raft = unit.kind == EntityKind::Movable && isRaft(unit.index);
                GridPosition3 cell = unitCell(after_, unit);
                if (raft) --cell.z;
                if (std::abs(cell.x - bard.x) > reach || std::abs(cell.y - bard.y) > reach ||
                    std::abs(cell.z - bard.z) > reach || (!raft && !followsBard(unit))) {
                    continue;
                }
                Status& status = status_[i];
                status.active = status.active || !raft;
                if (status.bardDirection && *status.bardDirection != bardIntent->direction) {
                    status.bardDirectionContested = true;
                    continue;
                }
                status.bardDirection = bardIntent->direction;
                status.bardMoveBudget = std::max(status.bardMoveBudget, bardIntent->budget);
            }
        }
    }

    [[nodiscard]] bool anyBardMovedThisMicro() const
    {
        for (std::size_t i = 0; i < playerCount_; ++i) {
            if (statusOf({ EntityKind::Player, i }).movedThisMicro && isBard(i)) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool anyBardHasMovementIntent() const
    {
        for (std::size_t i = 0; i < playerCount_; ++i) {
            if (isBard(i) && movementIntentForPlayer(i)) {
                return true;
            }
        }
        return false;
    }

    // Walking into the stop that a lift has left brings it there first. An
    // occupied stop is for an ordinary push to clear.
    bool callMissingElevator(GridPosition3 target)
    {
        if (elevatorPlatformAt(board_, after_, target) || anyUnitIn(after_, target)) return false;
        for (std::size_t e = 0; e < elevatorCalls_.size(); ++e) {
            if (otherElevatorStop(board_, after_, e) == target) {
                elevatorCalls_[e] = true;
                return true;
            }
        }
        return false;
    }

    void deriveIntents()
    {
        beginMicroStep();
        deriveBardInfluences();
        for (std::size_t i = 0; i < status_.size(); ++i) {
            // Out of scope means scenery: still an obstacle to everyone else,
            // but it wants nothing and will not be written.
            Status& status = status_[i];
            if (status.done || status.interceptedByStream || !status.active) {
                continue;
            }
            const UnitAt unit = unitAt(i);
            if (isUnitLocked(board_, after_, unitCell(after_, unit))) {
                stopUnit(after_, unit);
                continue;
            }
            if (unit.kind == EntityKind::Player && !status.bardDirection) {
                derivePlayerIntent(unit.index);
            } else if (isLive(after_, unit)) {
                deriveUnitIntent(unit);
            }
        }
    }

    // A bard's pulse, then momentum, then the belt or current underneath, and
    // last a robot's own patrol.
    void deriveUnitIntent(UnitAt unit)
    {
        const std::size_t index = indexOf(unit);
        Status& status = status_[index];
        const GridPosition3 cell = unitCell(after_, unit);
        std::optional<MoveDirection>& sliding = slidingOf(index);
        if (sliding && isLilyPad(index) && floatingPadStreamAt(cell)) {
            // Older saves could keep an impulse on a current tile.
            sliding.reset();
            status.interceptedByStream = true;
            return;
        }
        if (status.bardDirection && !status.bardDirectionContested &&
            status.consumed < status.bardMoveBudget) {
            status.intent = status.bardDirection;
            status.bardDriven = true;
        } else if (isFalling(board_, after_, unit)) {
            return;
        } else if (sliding) {
            if (status.consumed < rates_.slide) {
                status.intent = sliding;
            }
        } else if (const auto belt = unit.kind == EntityKind::Movable
                ? beltUnder(board_, after_, after_.movables[unit.index])
                : conveyorDirectionAt(board_, after_, cell)) {
            if (status.consumed < rates_.conveyor && !waitsForStreamRide(index)) {
                status.intent = belt;
            }
        } else if (unit.kind == EntityKind::Movable && status.consumed < rates_.robot) {
            status.intent = robotDirection(after_.movables[index]);
            status.robotDriven = status.intent.has_value();
        }
        if (!status.intent) {
            return;
        }
        status.displacement = displacementOf(unit, *status.intent);
        if (status.displacement.teleports && status.displacement.cell == cell) {
            // Already at the end of its beam, as for a hero.
            status.intent.reset();
            stopForThisStep(index);
            return;
        }
        status.target = status.displacement.cell;
        if (!status.displacement.teleports) {
            dropTargetAcrossEdge(index);
        }
    }

    void derivePlayerIntent(std::size_t playerIndex)
    {
        const auto movement = movementIntentForPlayer(playerIndex);
        if (!movement) {
            return;
        }
        Status& status = playerStatus(playerIndex);
        const GridPosition3 cell = after_.players[playerIndex].cell;
        const MoveDirection direction = movement->direction;
        status.intent = direction;
        status.inputDriven = movement->inputDriven;
        status.stepDistance = heroStepDistance(board_, after_, playerIndex);
        status.midAir = isFalling(board_, after_, { EntityKind::Player, playerIndex });
        const auto attempted = heroMovementTarget(board_, after_, playerIndex, direction);
        if (attempted.teleportBeam && !status.midAir) {
            // Already at this endpoint is no movement intent; it must not
            // contest another hero's valid shove.
            if (attempted.cell == cell) {
                status.intent.reset();
                stopForThisStep(indexOf({ EntityKind::Player, playerIndex }));
                return;
            }
            status.target = attempted.cell;
            status.beamJump = attempted;
            // A teleport needs a destination that was empty when
            // attempted, even if its occupant will move this step.
            status.beamJumpOccupied = occupiedForPlayer(attempted.cell, playerIndex);
            return;
        }
        if (!status.inputDriven) {
            status.target = attempted.cell;
        } else {
            if (hasAbility(board_, after_.players[playerIndex], CharacterAbility::Swap)) {
                status.witchSwapTarget =
                    visibleUnitForWitch(board_, after_, playerIndex, direction, status.stepDistance);
            }
            if (status.witchSwapTarget) {
                // Swapping transports both units without crossing any edge.
                status.target = unitCell(after_, *status.witchSwapTarget);
                return;
            } else {
                status.target = playerLadderClimbTarget(
                    board_, after_, playerIndex, direction, status.stepDistance)
                    .value_or(attempted.cell);
            }
            status.touchedTree = treeTouchedByDruid(playerIndex, *status.target);
            if (status.touchedTree) return;
        }
        dropTargetAcrossEdge(indexOf({ EntityKind::Player, playerIndex }));
        if (status.target && !elevatorCalls_.empty() && besideCell(cell, *status.target) &&
            !board_.portalCrossing(cell, directionOffset(direction)) &&
            callMissingElevator(*status.target)) {
            status.awaitsElevator = status.target;
            status.target.reset();
            status.done = true;
        }
    }

    // Roots are part of their tree, so a Druid touches it by them, from either
    // side.
    [[nodiscard]] std::optional<GridPosition3> treeTouchedByDruid(
        std::size_t playerIndex, GridPosition3 target) const
    {
        const GridPosition3 cell = after_.players[playerIndex].cell;
        if (!hasAbility(board_, after_.players[playerIndex], CharacterAbility::Crystallize) ||
            !besideCell(cell, target) || board_.hasFenceBetween(cell, target) ||
            !edgeBlocksStep(board_, after_, cell, target, { EntityKind::Player, playerIndex })) {
            return std::nullopt;
        }
        const auto around = treeRootedIn(board_, after_, cell);
        return around ? around : treeRootedIn(board_, after_, target);
    }

    // Do not contest a destination across a blocked edge. Keep the intent so
    // settleBlocked can stop slides and turn robots. A portal transports a
    // unit without walking across the intervening edge.
    void dropTargetAcrossEdge(std::size_t index)
    {
        Status& status = status_[index];
        const UnitAt unit = unitAt(index);
        const GridPosition3 cell = unitCell(after_, unit);
        if (edgeBlocksStep(board_, after_, cell, *status.target, unit) &&
            !board_.portalCrossing(cell, directionOffset(*status.intent))) {
            status.target.reset();
        }
    }

    void markContested()
    {
        for (std::size_t i = 0; i < status_.size(); ++i) {
            if (!status_[i].target) {
                continue;
            }
            for (std::size_t j = i + 1; j < status_.size(); ++j) {
                if (status_[i].target != status_[j].target) {
                    continue;
                }
                if (status_[i].bardDriven != status_[j].bardDriven) {
                    status_[status_[i].bardDriven ? i : j].contested = true;
                } else {
                    status_[i].contested = true;
                    status_[j].contested = true;
                }
            }
        }
    }

    // Moves

    // Blocked momentum is lost, and with it the rest of the entity's step.
    void stopSlide(std::size_t index)
    {
        auto& sliding = slidingOf(index);
        if (!sliding) {
            return;
        }
        // This is also what lets a skipping stone sink.
        sliding.reset();
        status_[index].done = true;
    }

    // The treatment for statically impossible moves.
    void stopForThisStep(std::size_t index)
    {
        stopSlide(index);
        status_[index].done = true;
    }

    [[nodiscard]] bool isLilyPad(std::size_t index) const
    {
        return index < movableCount_ && after_.movables[index].type == TileType::LilyPad;
    }

    [[nodiscard]] bool floatingPadStreamAt(GridPosition3 cell) const
    {
        return isUnfilledStream(board_, after_, cell);
    }

    // The current under a pad belongs to a later action.
    [[nodiscard]] bool waitsForStreamRide(std::size_t index) const
    {
        return deferLilyPadStreamRides_ && isLilyPad(index) &&
            floatingPadStreamAt(after_.movables[index].cell);
    }

    [[nodiscard]] bool canDisplaceThisMicro(UnitAt unit) const
    {
        const Status& status = statusOf(unit);
        return !status.movedThisMicro && !status.interceptedByStream &&
            !waitsForStreamRide(indexOf(unit));
    }

    [[nodiscard]] bool anyMovedThisMicro(const std::vector<UnitAt>& units) const
    {
        return std::ranges::any_of(units, [&](UnitAt unit) {
            return statusOf(unit).movedThisMicro;
        });
    }

    [[nodiscard]] bool occupiedForPlayer(GridPosition3 cell, std::size_t index) const
    {
        return movableBlockingPlayerAt(board_, after_, cell, index) ||
            liveIndexAt(after_.players, cell) || liveIndexAt(after_.enemies, cell);
    }

    [[nodiscard]] std::optional<UnitAt> movableOrEnemyAt(GridPosition3 cell) const
    {
        if (const auto movable = liveIndexAt(after_.movables, cell)) {
            return UnitAt { EntityKind::Movable, *movable };
        }
        if (const auto enemy = liveIndexAt(after_.enemies, cell)) {
            return UnitAt { EntityKind::Enemy, *enemy };
        }
        return std::nullopt;
    }

    // The floating leaf a round stone moving into `target` comes to rest on.
    [[nodiscard]] std::optional<std::size_t> roundRockPadAt(
        std::size_t index, GridPosition3 target) const
    {
        if (!tileTypeIsSkippingStone(after_.movables[index].type)) {
            return std::nullopt;
        }
        const auto pad = lilyPadAt(after_, target);
        return pad && isOpenWater(board_, after_, target) && !isUnitLocked(board_, after_, target) &&
                cellAllowsEntity(board_, after_, target) && !liveUnitAt(after_, target)
            ? pad : std::nullopt;
    }

    // The wake travels sideways away from the stone on either side of its
    // path. Momentum is ordinary saved state, so these pads join the same
    // causal closure and remain deterministic through undo and replay.
    void pushRoundRockWake(std::size_t index, MoveDirection direction)
    {
        const auto cell = after_.movables[index].cell;
        const bool horizontal = direction == MoveDirection::Left ||
            direction == MoveDirection::Right;
        for (const auto side : horizontal
                 ? std::array { MoveDirection::Up, MoveDirection::Down }
                 : std::array { MoveDirection::Left, MoveDirection::Right }) {
            const auto neighbor = movementTarget(cell, side);
            const auto pad = lilyPadAt(after_, neighbor);
            if (!pad || !isOpenWater(board_, after_, neighbor) ||
                isUnitLocked(board_, after_, neighbor) || floatingPadStreamAt(neighbor)) {
                continue;
            }
            // It drifts off as the stone goes on, on its own clock.
            after_.movables[*pad].sliding = side;
            status_[*pad].active = true;
            status_[*pad].done = true;
        }
    }

    [[nodiscard]] bool resolveMoves()
    {
        for (Status& status : status_) {
            status.resolved = !status.target.has_value();
        }

        bool anyMovement = false;
        bool progressed = true;
        while (progressed) {
            progressed = false;
            for (std::size_t i = 0; i < status_.size(); ++i) {
                if (status_[i].resolved) {
                    continue;
                }
                const Attempt attempt = resolve(i);
                if (attempt == Attempt::Waiting) {
                    continue;
                }
                status_[i].resolved = true;
                progressed = true;
                anyMovement = anyMovement || attempt == Attempt::Acted;
            }
        }
        return anyMovement;
    }

    [[nodiscard]] Attempt resolve(std::size_t index)
    {
        const Status& status = status_[index];
        const UnitAt unit = unitAt(index);
        const GridPosition3 cell = unitCell(after_, unit);
        if (isUnitLocked(board_, after_, cell)) {
            stopUnit(after_, unit);
            return Attempt::Settled;
        }
        if (status.contested) {
            stopSlide(index);
            return Attempt::Settled;
        }
        // Whatever stands at a portal's exit may still leave.
        const auto crossing =
            board_.portalCrossing(cell, directionOffset(*status.intent));
        if (crossing && status.target == crossing->exit &&
            !status.witchSwapTarget && !status.beamJump && !status.displacement.teleports &&
            (unit.kind == EntityKind::Player ? occupiedForPlayer(crossing->exit, unit.index)
                                             : liveUnitAt(after_, crossing->exit).has_value())) {
            return Attempt::Waiting;
        }
        const Attempt attempt =
            unit.kind == EntityKind::Player && status.bardDriven ? resolveDrivenHero(unit.index)
            : unit.kind == EntityKind::Player  ? resolvePlayer(unit.index)
            : unit.kind == EntityKind::Enemy   ? resolveEnemy(unit.index)
            : status.robotDriven               ? resolveRobot(unit.index)
                                               : resolveMovable(unit.index);
        // A turret that a bard leads faces the way it goes. A shove does not turn it.
        if (attempt == Attempt::Acted && status.bardDriven && unit.kind == EntityKind::Movable) {
            if (const auto facing = turretDirection(after_.movables[unit.index])) {
                rotateUnit(after_, unit, quarterTurnsBetween(*facing, *status.bardDirection));
            }
        }
        return attempt;
    }

    struct Shove {
        MoveDirection direction = MoveDirection::Up;
    };

    // Moves one movable a step when nothing stands in its way.
    bool tryShove(std::size_t index, const Shove& shove)
    {
        const UnitAt unit { EntityKind::Movable, index };
        const GameState::Movable& movable = after_.movables[index];
        if (!isLive(movable) || !canDisplaceThisMicro(unit) ||
            isUnitLocked(board_, after_, movable.cell)) {
            return false;
        }
        const Displacement to = displacementOf(unit, shove.direction);
        if (!displacementOpen(unit, shove.direction, to, after_) ||
            (!to.lethal &&
                (liveUnitAt(after_, to.cell) ||
                    (isLilyPad(index) && !isUnfilledWater(board_, after_,
                        movableFallTarget(board_, after_, index, to.cell).cell)) ||
                    !canCarryPlatformRiders(index, to)))) {
            return false;
        }
        displaceMovable(index, shove.direction, to);
        return true;
    }

    // Moves a unit that did not ask to move. What moved it is what makes it
    // part of this action: if it lands on ice it has to keep sliding under
    // the same action rather than be left for whatever comes next.
    void displaceMovable(
        std::size_t index, MoveDirection direction, const Displacement& to)
    {
        applyMovableMove(index, direction, to);
        status_[index].done = to.lethal;
    }

    // A successful move is the trigger, not an intent: this catches pushes,
    // pulls and chain movement as well as slides and conveyors. Followers are
    // attempted farthest-first along the movement direction, allowing a row
    // of linked objects to vacate into one another's cells. A blocked follower
    // simply stays put and never cancels the move that triggered it.
    [[nodiscard]] bool resolveLinkedMoves()
    {
        if (board_.objectLinks().empty()) {
            return false;
        }
        bool anyMovement = false;
        std::vector<char> handled(movableCount_, 0);
        std::vector<std::size_t> members;
        for (std::size_t source = 0; source < movableCount_; ++source) {
            if (handled[source] || !status_[source].displacedDirection ||
                !board_.movableLinkColor(source)) {
                continue;
            }
            const MoveDirection direction = *status_[source].displacedDirection;
            members.clear();
            bool conflictingDirections = false;
            for (std::size_t index = 0; index < movableCount_; ++index) {
                if (!board_.movablesAreLinked(source, index)) {
                    continue;
                }
                handled[index] = 1;
                members.push_back(index);
                if (const auto displaced = status_[index].displacedDirection) {
                    conflictingDirections = conflictingDirections || *displaced != direction;
                }
            }
            if (conflictingDirections) {
                continue;
            }
            const GridPosition offset = directionOffset(direction);
            std::ranges::sort(members, {}, [&](std::size_t index) {
                const GridPosition3 cell = after_.movables[index].cell;
                return -(cell.x * offset.x + cell.y * offset.y);
            });
            for (const std::size_t index : members) {
                const UnitAt member { EntityKind::Movable, index };
                if (tryShove(index, { .direction = direction }) ||
                    (isLive(after_, member) && canDisplaceThisMicro(member) &&
                        pushByLight(unitCell(after_, member), direction, 1))) {
                    anyMovement = true;
                }
            }
        }
        return anyMovement;
    }

    [[nodiscard]] Attempt resolveMovable(std::size_t index)
    {
        const UnitAt unit { EntityKind::Movable, index };
        const Status& status = status_[index];
        const GameState::Movable& movable = after_.movables[index];
        const MoveDirection direction = *status.intent;
        const GridPosition3 target = *status.target;
        const Displacement to = status.displacement;
        if (to.lethal) {
            applyMovableMove(index, direction, to);
            return Attempt::Acted;
        }
        if (!terrainAdmits(unit, target, after_)) {
            const bool acted = status.bardDriven && useLightInPlace(unit, direction);
            stopForThisStep(index);
            return acted ? Attempt::Acted : Attempt::Settled;
        }
        if (to.teleports && liveUnitAt(after_, target)) {
            stopForThisStep(index);
            return Attempt::Settled;
        }
        const auto boardingPad = roundRockPadAt(index, target);
        const bool skipping = movable.sliding && tileTypeIsSkippingStone(movable.type) &&
            isUnfilledWater(board_, after_, movable.cell);
        const bool coasting = movable.sliding && isLilyPad(index) &&
            isOpenWater(board_, after_, movable.cell);
        if ((skipping || coasting) && !boardingPad) {
            if (const auto blocker = liveUnitAt(after_, target)) {
                if (!statusOf(*blocker).resolved) {
                    return Attempt::Waiting;
                }
                stopForThisStep(index);
                return Attempt::Settled;
            }
        }
        // A pad never leaves the water, whatever moves it.
        const bool padCurrent = isLilyPad(index) && !status.bardDriven && !movable.sliding &&
            floatingPadStreamAt(movable.cell);
        if (isLilyPad(index)) {
            // The pad ahead may still drift on.
            const auto ahead = lilyPadAt(after_, target);
            if (ahead && *ahead != index && !status_[*ahead].resolved) return Attempt::Waiting;
        }
        if (isLilyPad(index) && !isUnfilledWater(board_, after_,
                movableFallTarget(board_, after_, index, target).cell)) {
            stopForThisStep(index);
            return Attempt::Settled;
        }
        // A rider in the destination column may still leave with another
        // platform this micro-step. Retry after that platform has resolved.
        if (!canCarryPlatformRiders(index, to)) {
            return Attempt::Waiting;
        }
        if (const auto blocker = liveIndexAt(after_.movables, target); blocker && !boardingPad) {
            if (!status_[*blocker].resolved) {
                return Attempt::Waiting;
            }
            const LightHelp help = status.bardDriven
                ? pushAheadByLight(unit, target, direction) : LightHelp::None;
            if (help != LightHelp::Cleared) {
                stopSlide(index);
                return help == LightHelp::Spent ? Attempt::Acted : Attempt::Settled;
            }
        }
        if (liveIndexAt(after_.players, target)) {
            return Attempt::Waiting; // the hero may still move this micro-step
        }
        if (const auto enemy = liveIndexAt(after_.enemies, target)) {
            if (!statusOf({ EntityKind::Enemy, *enemy }).resolved) {
                return Attempt::Waiting;
            }
            if (status.bardDriven || !pushEnemy(*enemy, direction)) {
                const LightHelp help = status.bardDriven
                    ? pushAheadByLight(unit, target, direction) : LightHelp::None;
                if (help != LightHelp::Cleared) {
                    stopForThisStep(index);
                    return help == LightHelp::Spent ? Attempt::Acted : Attempt::Settled;
                }
            }
        }
        applyMovableMove(index, direction, to, padCurrent);
        return Attempt::Acted;
    }

    // Light and pushes

    // How many units of a line a push reaches when it can move `power` of
    // them. Blue light on one it reaches adds to what is left for the next.
    [[nodiscard]] std::size_t pushReach(const std::vector<UnitAt>& line, int power) const
    {
        if (power == CharacterAbilities::unlimitedPush) {
            return line.size();
        }
        std::size_t reached = 0;
        for (; reached < line.size() && power > 0; ++reached) {
            power += lightPowersOf(board_, after_, line[reached]).pushPower - 1;
        }
        return reached;
    }

    // A lit unit that is pushed in vain uses its light on what stops it, as a
    // hero does: red unlocks a gate and yellow breaks a stone. It stays put.
    [[nodiscard]] bool useLightInPlace(UnitAt unit, MoveDirection direction)
    {
        const LightPowers light = lightPowersOf(board_, after_, unit);
        if (!light.breaksStones && !light.unlocksRedGates) {
            return false;
        }
        const GridPosition3 from = unitCell(after_, unit);
        const Displacement to = displacementOf(unit, direction);
        return !to.teleports && !isUnitLocked(board_, after_, from) &&
            !board_.portalCrossing(from, directionOffset(direction)) &&
            displacementEdgeClear(unit, direction, to.cell, after_) &&
            ((light.unlocksRedGates && unlockRedGate(to.cell)) ||
                (light.breaksStones && breakStone(to.cell)));
    }

    // The same for the units that a failed push reached. The farthest of them
    // is the one that is stopped, so it answers first.
    [[nodiscard]] bool useLightInLine(
        const std::vector<UnitAt>& line, std::size_t reach, MoveDirection direction)
    {
        while (reach > 0) {
            if (useLightInPlace(line[--reach], direction)) return true;
        }
        return false;
    }

    // What light adds to a push that can move `power` units by itself and was
    // refused: a longer line, or a stone or gate out of the way. Returns
    // whether the board changed.
    [[nodiscard]] bool pushByLight(GridPosition3 firstCell, MoveDirection direction, int power)
    {
        const auto line = pushChainAt(firstCell, direction, std::nullopt);
        const std::size_t reach = pushReach(line, power);
        return (reach == line.size() && line.size() > static_cast<std::size_t>(power) &&
                   pushChain(false, line, direction)) ||
            useLightInLine(line, reach, direction);
    }

    enum class LightHelp : uint8_t {
        None,
        // What was in the way has moved on.
        Cleared,
        // Light was used on what is in the way, which takes the whole move.
        Spent,
    };

    // The same for a unit that a bard moves against `blocked`. Without blue light
    // it pushes nothing.
    [[nodiscard]] LightHelp pushAheadByLight(
        UnitAt unit, GridPosition3 blocked, MoveDirection direction)
    {
        const int light = lightPowersOf(board_, after_, unit).pushPower;
        const auto line = pushChainAt(blocked, direction, std::nullopt);
        const std::size_t reach = pushReach(line, light);
        if (!chainResolved(line)) {
            return LightHelp::None;
        }
        if (reach == line.size() && pushChain(false, line, direction)) {
            return LightHelp::Cleared;
        }
        return useLightInLine(line, reach, direction) || useLightInPlace(unit, direction)
            ? LightHelp::Spent : LightHelp::None;
    }

    // The stack on a unit that goes along with it. When a hero walks, or a bard
    // moves the unit, who has just stepped onto it stays behind, whichever of the
    // two moved first. A slide or a belt waits for them.
    [[nodiscard]] std::vector<UnitAt> ridersOf(UnitAt unit) const
    {
        std::vector<UnitAt> riders = stackCarriedBy(board_, after_, unit);
        const Status& status = statusOf(unit);
        if (!status.inputDriven && !status.bardDriven) return riders;
        const auto arrival = std::ranges::find_if(riders, [&](UnitAt rider) {
            return statusOf(rider).movedThisMicro;
        });
        riders.erase(arrival, riders.end());
        return riders;
    }

    // The part of that stack that comes along to `to`. When a hero walks, what
    // has no room there stays behind, with all that stands on it: a low arch
    // takes the top off a stack.
    [[nodiscard]] std::vector<UnitAt> comingAlong(const GameState& board, UnitAt unit,
        GridPosition3 from, GridPosition3 to, bool teleport,
        std::span<const UnitAt> ahead = {}) const
    {
        std::vector<UnitAt> riders = ridersOf(unit);
        if (!heroWalks_ || teleport) return riders;
        const auto left = std::ranges::find_if(riders, [&](UnitAt rider) {
            const GridPosition3 target = riderLanding(from, to, unitCell(board, rider));
            return !riderHasRoom(board_, board, rider, riders, from, to, ahead) &&
                columnResolved(target);
        });
        riders.erase(left, riders.end());
        return riders;
    }

    // Whether everything from `cell` down has had its turn, so that nothing
    // carries away what is there.
    [[nodiscard]] bool columnResolved(GridPosition3 cell) const
    {
        for (; cell.z > 0; --cell.z) {
            const auto unit = liveUnitAt(after_, cell);
            if (!unit) return true;
            if (!statusOf(*unit).resolved) return false;
        }
        return true;
    }

    [[nodiscard]] bool canCarryPlatformRiders(std::size_t index, const Displacement& to) const
    {
        const auto riders = ridersOf({ EntityKind::Movable, index });
        const GridPosition3 cell = after_.movables[index].cell;
        const GridPosition3 top = riders.empty() ? cell : unitCell(after_, riders.back());
        // A tree holds what it stands on in place.
        if (isTreeAt(after_, { top.x, top.y, top.z + 1 })) {
            return false;
        }
        if (riders.empty() || to.lethal) {
            return true;
        }
        return !anyMovedThisMicro(riders) && ridersCanMove(board_, after_,
            comingAlong(after_, { EntityKind::Movable, index }, cell, to.cell, to.teleports),
            cell, to.cell, to.teleports);
    }

    // `ahead` is what the hero's own push takes out of its way.
    [[nodiscard]] bool canCarryPlayerRiders(const GameState& board, std::size_t playerIndex,
        GridPosition3 to, bool teleport = false, std::span<const UnitAt> ahead = {}) const
    {
        const GridPosition3 cell = after_.players[playerIndex].cell;
        const auto riders = ridersOf({ EntityKind::Player, playerIndex });
        if (riders.empty()) {
            return true;
        }
        const int capacity = heroAbilities(board_, after_, playerIndex).pushPower;
        return riders.size() <= static_cast<std::size_t>(capacity) &&
            !anyMovedThisMicro(riders) &&
            ridersCanMove(board_, board,
                comingAlong(board, { EntityKind::Player, playerIndex }, cell, to, teleport, ahead),
                cell, to, teleport, ahead);
    }

    // Moves one pushed unit and the stack it carries on a scratch board.
    // Returns false when the stack cannot come along.
    [[nodiscard]] bool previewShove(GameState& trial, UnitAt unit,
        GridPosition3 destination, bool teleport = false) const
    {
        const GridPosition3 from = unitCell(trial, unit);
        std::vector<UnitAt> riders;
        if (unit.kind == EntityKind::Player) {
            if (!canCarryPlayerRiders(trial, unit.index, destination, teleport)) {
                return false;
            }
            riders = comingAlong(trial, unit, from, destination, teleport);
        } else if (unit.kind == EntityKind::Movable) {
            riders = heroWalks_ ? comingAlong(trial, unit, from, destination, teleport)
                                : platformRiders(board_, trial, unit.index);
            if (anyMovedThisMicro(riders) ||
                !ridersCanMove(board_, trial, riders, from, destination, teleport)) {
                return false;
            }
        }
        for (const UnitAt rider : riders) {
            setUnitCell(trial, rider, riderLanding(from, destination, unitCell(trial, rider)));
        }
        setUnitCell(trial, unit, destination);
        return true;
    }

    // Validate a robot's one-unit shove on a scratch board. This deliberately
    // never recurses: a second unit in front of the victim blocks the motor.
    [[nodiscard]] bool previewRobotPush(
        GameState& trial, UnitAt unit, MoveDirection direction) const
    {
        const Displacement to = displacementOf(unit, direction);
        const GridPosition3 target = to.cell;
        if (isUnitLocked(board_, trial, unitCell(trial, unit)) ||
            !displacementOpen(unit, direction, to, trial) ||
            (!to.lethal && liveUnitAt(trial, target))) {
            return false;
        }
        if (to.lethal) {
            loseToVoid(trial, unit, stackCarriedBy(board_, trial, unit), target);
            return true;
        }
        return previewShove(trial, unit, target, to.teleports);
    }

    // What goes along when a unit moves.
    [[nodiscard]] static std::vector<UnitAt> stackCarriedBy(const Puzzle& puzzle, const GameState& state, UnitAt unit)
    {
        return unit.kind == EntityKind::Player ? stackAbove(puzzle, state, unitCell(state, unit))
            : unit.kind == EntityKind::Movable ? platformRiders(puzzle, state, unit.index)
                                               : std::vector<UnitAt> {};
    }

    [[nodiscard]] Attempt resolveRobot(std::size_t index)
    {
        const MoveDirection direction = *status_[index].intent;
        const GridPosition3 target = *status_[index].target;
        if (!cellAllowsEntity(board_, after_, target)) {
            return Attempt::Settled;
        }
        const auto blocker = liveUnitAt(after_, target);
        std::optional<GameState> shoved;
        std::optional<LinePush> line;
        if (blocker) {
            if (!statusOf(*blocker).resolved) {
                return Attempt::Waiting;
            }
            // Portals require an empty exit, just as they do for hero pushes.
            if (board_.portalCrossing(cellOf(index), directionOffset(direction)) ||
                !canDisplaceThisMicro(*blocker)) {
                return Attempt::Settled;
            }
            shoved = after_;
            if (!previewRobotPush(*shoved, *blocker, direction)) {
                // Blue light on what the robot meets can push the rest along.
                const auto units = pushChainAt(target, direction, std::nullopt);
                const std::size_t reach = pushReach(units, 1);
                shoved = after_;
                if (reach > 1 && reach == units.size() && chainResolved(units)) {
                    line = previewPush(*shoved, false, units, direction);
                }
                if (!line) {
                    return useLightInLine(units, reach, direction)
                        ? Attempt::Acted : Attempt::Settled;
                }
            }
        }
        // A patrol never deliberately changes elevation or enters water.
        // Being pushed retains the ordinary movable fall rules.
        const GameState& board = shoved ? *shoved : after_;
        if (!movableFallTarget(board_, board, index, target).restsAt(target) ||
            !platformRidersCanMove(board_, board, index, target) ||
            anyMovedThisMicro(platformRiders(board_, after_, index))) {
            return Attempt::Settled;
        }
        if (line) {
            applyPush(*line);
        } else if (blocker) {
            const Displacement to = displacementOf(*blocker, direction);
            if (blocker->kind == EntityKind::Movable) {
                applyMovableMove(blocker->index, direction, to);
            } else if (blocker->kind == EntityKind::Enemy) {
                applyEnemyMove(blocker->index, direction, to);
            } else {
                applyDisplacedPlayer(blocker->index, direction, to);
            }
            statusOf(*blocker).markMoved();
            statusOf(*blocker).done = to.lethal;
        }
        applyMovableMove(index, direction, status_[index].displacement);
        return Attempt::Acted;
    }

    [[nodiscard]] Attempt resolveEnemy(std::size_t enemyIndex)
    {
        const UnitAt unit { EntityKind::Enemy, enemyIndex };
        const std::size_t index = indexOf(unit);
        const Status& status = status_[index];
        const MoveDirection direction = *status.intent;
        const GridPosition3 target = *status.target;
        const Displacement to = status.displacement;
        if (to.lethal) {
            applyEnemyMove(enemyIndex, direction, to);
            return Attempt::Acted;
        }
        if (!terrainAdmits(unit, target, after_)) {
            const bool acted = status.bardDriven && useLightInPlace(unit, direction);
            stopForThisStep(index);
            return acted ? Attempt::Acted : Attempt::Settled;
        }
        if (to.teleports && liveUnitAt(after_, target)) {
            stopForThisStep(index);
            return Attempt::Settled;
        }
        if (const auto blocker = liveIndexAt(after_.movables, target)) {
            if (!status_[*blocker].resolved) {
                return Attempt::Waiting;
            }
            const LightHelp help = status.bardDriven
                ? pushAheadByLight(unit, target, direction) : LightHelp::None;
            if (help != LightHelp::Cleared) {
                stopSlide(index);
                return help == LightHelp::Spent ? Attempt::Acted : Attempt::Settled;
            }
        }
        if (const auto blocker = liveUnitAt(after_, target)) {
            if (!statusOf(*blocker).resolved) {
                return Attempt::Waiting;
            }
            const LightHelp help = status.bardDriven
                ? pushAheadByLight(unit, target, direction) : LightHelp::None;
            if (help != LightHelp::Cleared) {
                stopSlide(index);
                return help == LightHelp::Spent ? Attempt::Acted : Attempt::Settled;
            }
        }
        applyEnemyMove(enemyIndex, direction, to);
        return Attempt::Acted;
    }

    // Player moves

    // A bard takes a hero along as it does a block, with what the hero carries.
    // The hero does nothing itself.
    [[nodiscard]] Attempt resolveDrivenHero(std::size_t playerIndex)
    {
        const UnitAt unit { EntityKind::Player, playerIndex };
        const std::size_t index = indexOf(unit);
        Status& status = status_[index];
        const MoveDirection direction = *status.intent;
        const GridPosition3 target = *status.target;
        const Displacement to = status.displacement;
        const auto stop = [&](bool acted) {
            stopForThisStep(index);
            return acted ? Attempt::Acted : Attempt::Settled;
        };
        if (!to.lethal) {
            if (!terrainAdmits(unit, target, after_)) {
                return stop(useLightInPlace(unit, direction));
            }
            const auto blocker = liveUnitAt(after_, target);
            if (blocker && to.teleports) {
                return stop(false);
            }
            if (blocker) {
                if (!statusOf(*blocker).resolved) {
                    return Attempt::Waiting;
                }
                const LightHelp help = pushAheadByLight(unit, target, direction);
                if (help != LightHelp::Cleared) {
                    return stop(help == LightHelp::Spent);
                }
            }
            if (!canCarryPlayerRiders(after_, playerIndex, target, to.teleports)) {
                return Attempt::Waiting;
            }
        }
        applyDisplacedPlayer(playerIndex, direction, to);
        status.markMoved();
        status.done = true;
        return Attempt::Acted;
    }

    // A hero that acts without leaving its cell still spends its step.
    void actInPlace(std::size_t playerIndex, MoveDirection direction)
    {
        Status& status = playerStatus(playerIndex);
        ++status.consumed;
        status.done = true;
        after_.players[playerIndex].sliding.reset();
        turnPlayerInPlace(playerIndex, direction);
    }

    // A failed push destroys its first stone and finishes this walking
    // attempt in place. Riders on that stone use ordinary support rules.
    [[nodiscard]] bool tryBreakStone(
        std::size_t playerIndex, MoveDirection direction, GridPosition3 target,
        const CharacterAbilities& abilities)
    {
        if (!playerStatus(playerIndex).inputDriven || !abilities.breaksStones ||
            !breakStone(target)) {
            return false;
        }
        actInPlace(playerIndex, direction);
        return true;
    }

    [[nodiscard]] bool breakStone(GridPosition3 cell)
    {
        const auto stone = liveIndexAt(after_.movables, cell);
        if (!stone || !tileTypeIsStone(after_.movables[*stone].type) ||
            !status_[*stone].resolved) {
            return false;
        }
        // A lock prevents displacement, not destruction.
        killUnit(after_, { EntityKind::Movable, *stone });
        status_[*stone].active = true;
        status_[*stone].done = true;
        plateActivity_.observe(after_);
        return true;
    }

    [[nodiscard]] bool tryUnlockRedGate(
        std::size_t playerIndex, MoveDirection direction, GridPosition3 target,
        const CharacterAbilities& abilities)
    {
        if (!playerStatus(playerIndex).inputDriven || !abilities.unlocksRedGates ||
            !unlockRedGate(target)) {
            return false;
        }
        actInPlace(playerIndex, direction);
        return true;
    }

    [[nodiscard]] bool unlockRedGate(GridPosition3 cell)
    {
        if (!rules::unlockRedGate(board_, after_, cell)) return false;
        plateActivity_.observe(after_);
        return true;
    }

    [[nodiscard]] Attempt resolvePlayer(std::size_t playerIndex)
    {
        heroWalks_ = playerStatus(playerIndex).inputDriven;
        const Attempt attempt = resolveHero(playerIndex);
        heroWalks_ = false;
        return attempt;
    }

    [[nodiscard]] Attempt resolveHero(std::size_t playerIndex)
    {
        Status& status = playerStatus(playerIndex);
        // Nobody walks to their death by falling or by water. Pink light that
        // leaves the board does take whoever walks along it.
        if (status.inputDriven && !(status.beamJump && status.beamJump->lethal) &&
            contains(staying_, unitId(after_, { EntityKind::Player, playerIndex }))) {
            stopForThisStep(indexOf({ EntityKind::Player, playerIndex }));
            return Attempt::Settled;
        }
        if (status.beamJump) {
            return resolveBeamJump(playerIndex);
        }
        if (status.witchSwapTarget) {
            return resolveWitchSwap(playerIndex);
        }
        if (status.touchedTree) {
            return resolveCrystallize(playerIndex, *status.intent, *status.touchedTree)
                .value_or(Attempt::Settled);
        }
        const std::size_t index = indexOf({ EntityKind::Player, playerIndex });
        const GridPosition3 cell = after_.players[playerIndex].cell;
        const MoveDirection direction = *status.intent;
        const GridPosition3 target = *status.target;
        const CharacterAbilities abilities = heroAbilities(board_, after_, playerIndex);
        if (tryUnlockRedGate(playerIndex, direction, target, abilities)) {
            return Attempt::Acted;
        }
        if (!terrainAdmits({ EntityKind::Player, playerIndex }, target, after_)) {
            stopForThisStep(index);
            return Attempt::Settled;
        }
        if (status.inputDriven && originalMovableCount_ != movableCount_ &&
            abilities.has(CharacterAbility::Crystallize)) {
            if (const auto attempt = resolveCrystallize(playerIndex, direction, target)) {
                return *attempt;
            }
        }
        if (status.midAir) {
            stopForThisStep(index);
            return Attempt::Settled;
        }
        const bool pushes = status.inputDriven && abilities.pushPower != 0;
        const auto ally = liveIndexAt(after_.players, target, playerIndex);
        if (ally && !pushes) {
            return Attempt::Waiting;
        }
        const auto movable = movableBlockingPlayerAt(board_, after_, target, playerIndex);
        // A hero in the way is one more unit against the push limit, exactly
        // like a block or an enemy. One hero with room behind it is shoved
        // here; a longer line is left to the chain push below.
        const bool gemUnderfoot = !movable && liveIndexAt(after_.movables, target);
        const auto pushed = pushes && !gemUnderfoot ? liveUnitAt(after_, target) : std::nullopt;
        // Blue light on the nearest unit carries even a one-unit push further.
        const std::vector<UnitAt> chain =
            ally || (pushed && (abilities.pushPower > 1 ||
                lightPowersOf(board_, after_, *pushed).pushPower > 0))
            ? pushChainAt(target, direction, playerIndex)
            : std::vector<UnitAt> {};
        const bool withinPushLimit = pushReach(chain, abilities.pushPower) == chain.size();
        // A push that fails leaves the light on what it reached to act on
        // what is in the way, and then the light on the hero.
        const auto failPush = [&](Attempt otherwise) {
            if (pushed && (pushed->kind != EntityKind::Enemy ||
                    abilities.has(CharacterAbility::PushEnemy))) {
                const auto line = chain.empty()
                    ? pushChainAt(target, direction, playerIndex) : chain;
                if (useLightInLine(line, pushReach(line, abilities.pushPower), direction)) {
                    actInPlace(playerIndex, direction);
                    return Attempt::Acted;
                }
            }
            return tryBreakStone(playerIndex, direction, target, abilities)
                ? Attempt::Acted : otherwise;
        };
        // A hero that steps off what is pushed, in the same moment, keeps it where it is:
        // it has not moved on yet when the push comes.
        if (pushes) {
            for (std::size_t other = 0; other < playerCount_; ++other) {
                const Status& walker = playerStatus(other);
                if (other == playerIndex || !walker.inputDriven || !walker.intent ||
                    walker.origin != GridPosition3 { target.x, target.y, target.z + 1 }) continue;
                if (!walker.resolved) return Attempt::Waiting;
                if (walker.movedThisMicro) {
                    stopForThisStep(index);
                    return failPush(Attempt::Settled);
                }
            }
        }
        if (ally) {
            if (!chainResolved(chain)) {
                return Attempt::Waiting;
            }
            if (chain.size() <= 1 &&
                !displacementOf({ EntityKind::Player, *ally }, direction).teleports) {
                const Attempt attempt = resolveAllyPush(playerIndex, *ally, direction, target);
                return attempt == Attempt::Settled ? failPush(attempt) : attempt;
            }
            if (!withinPushLimit) {
                return failPush(Attempt::Settled);
            }
        }
        // What the unit ahead carries goes on with it, out of the way of what
        // this hero carries.
        const auto ahead = pushed ? stackCarriedBy(board_, after_, *pushed) : std::vector<UnitAt> {};
        if (!canCarryPlayerRiders(after_, playerIndex, target, false, ahead)) {
            return tryBreakStone(playerIndex, direction, target, abilities)
                ? Attempt::Acted : Attempt::Waiting;
        }
        if (abilities.has(CharacterAbility::Pull)) {
            const auto follower = liveIndexAt(after_.enemies,
                movementDestination(cell, oppositeDirection(direction)));
            if (follower && !statusOf({ EntityKind::Enemy, *follower }).resolved) {
                return Attempt::Waiting;
            }
        }
        if (!chain.empty()) {
            // A unit with its own unresolved intent gets the same chance to
            // vacate that the ordinary one-block push gives it.
            if (!chainResolved(chain)) {
                return Attempt::Waiting;
            }
            if (withinPushLimit && pushChain(true, chain, direction)) {
                applyPlayerMoveAndPull(playerIndex, direction, target);
                return Attempt::Acted;
            }
            return failPush(Attempt::Settled);
        }
        if (const auto enemy = liveIndexAt(after_.enemies, target)) {
            const Status& enemyStatus = statusOf({ EntityKind::Enemy, *enemy });
            if (!enemyStatus.resolved) {
                return Attempt::Waiting;
            }
            if (!pushes || !abilities.has(CharacterAbility::PushEnemy) ||
                enemyStatus.movedThisMicro || !pushEnemy(*enemy, direction)) {
                const Attempt attempt = failPush(Attempt::Settled);
                if (attempt == Attempt::Settled) {
                    stopSlide(index);
                }
                return attempt;
            }
        } else if (movable) {
            if (!status_[*movable].resolved) {
                return Attempt::Waiting; // wait for the blocker to resolve first
            }
            // Direct input pushes one movable. Its existing collision rules
            // can then carry riders or displace an enemy in its path.
            const Displacement pushTo =
                displacementOf({ EntityKind::Movable, *movable }, direction);
            const auto pushedEnemy = pushTo.teleports
                ? std::nullopt : liveIndexAt(after_.enemies, pushTo.cell);
            if (pushedEnemy && !statusOf({ EntityKind::Enemy, *pushedEnemy }).resolved) {
                return Attempt::Waiting;
            }
            if (!pushes || !canPushMovable(*movable, direction, pushTo, playerIndex)) {
                const Attempt attempt = failPush(Attempt::Settled);
                if (attempt == Attempt::Settled) {
                    stopSlide(index); // Blocked slides stop for good.
                }
                return attempt;
            }
            if (pushedEnemy) {
                applyEnemyMove(*pushedEnemy, direction,
                    displacementOf({ EntityKind::Enemy, *pushedEnemy }, direction));
            }
            displaceMovable(*movable, direction, pushTo);
        }
        applyPlayerMoveAndPull(playerIndex, direction, target);
        return Attempt::Acted;
    }

    // Whether a hero's push can send one movable along `to`, taking along an
    // enemy that stands there.
    [[nodiscard]] bool canPushMovable(std::size_t index, MoveDirection direction,
        const Displacement& to, std::size_t playerIndex) const
    {
        const UnitAt unit { EntityKind::Movable, index };
        if (isUnitLocked(board_, after_, unitCell(after_, unit)) ||
            !canDisplaceThisMicro(unit) || !displacementOpen(unit, direction, to, after_)) {
            return false;
        }
        if (to.lethal) {
            return true;
        }
        const auto enemy = liveIndexAt(after_.enemies, to.cell);
        return !liveIndexAt(after_.movables, to.cell) &&
            !liveIndexAt(after_.players, to.cell, playerIndex) &&
            (!enemy || canPushEnemy(*enemy, direction)) &&
            canCarryPlatformRiders(index, to);
    }

    // Carries a hero over the open end of a pink beam, even if gravity
    // immunity would normally hold it over a gap.
    void losePlayerToVoid(std::size_t playerIndex, MoveDirection direction, GridPosition3 beyond)
    {
        const auto riders = stackAbove(board_, after_, after_.players[playerIndex].cell);
        applyPlayerMove(playerIndex, direction, { beyond.x, beyond.y, 0 }, 1, true);
        killUnit(after_, { EntityKind::Player, playerIndex });
        for (const UnitAt rider : riders) {
            setUnitCell(after_, rider, { beyond.x, beyond.y, 0 });
            killUnit(after_, rider);
        }
        playerStatus(playerIndex).done = true;
    }

    // Moves a hero that something else moves. They keep looking the same way.
    void applyDisplacedPlayer(
        std::size_t playerIndex, MoveDirection direction, const Displacement& to)
    {
        if (to.lethal) {
            losePlayerToVoid(playerIndex, direction, to.cell);
        } else {
            applyPlayerMove(playerIndex, direction, to.cell, to.stepDistance, to.teleports, false);
        }
    }

    [[nodiscard]] Attempt resolveBeamJump(std::size_t playerIndex)
    {
        Status& status = playerStatus(playerIndex);
        const GridPosition3 cell = after_.players[playerIndex].cell;
        const MoveDirection direction = *status.intent;
        const GridPosition3 target = *status.target;
        if (target != cell && status.beamJump->lethal) {
            losePlayerToVoid(playerIndex, direction, target);
            status.markMoved();
            return Attempt::Acted;
        }
        if (target != cell && !status.beamJumpOccupied && !occupiedForPlayer(target, playerIndex) &&
            terrainAdmits({ EntityKind::Player, playerIndex }, target, after_)) {
            if (canCarryPlayerRiders(after_, playerIndex, target, true)) {
                // Arrival does not shove, swap, crystallize or pull another
                // unit. Only the hero and the stack it was already carrying
                // teleport.
                applyPlayerMove(playerIndex, direction, target, 1, true);
                status.markMoved();
                noteWalk(playerIndex);
                return Attempt::Acted;
            }
        }
        // Someone is where the light would put the hero. A Druid reaches that far
        // instead of going there.
        if (target != cell && status.inputDriven && originalMovableCount_ != movableCount_ &&
            heroAbilities(board_, after_, playerIndex).has(CharacterAbility::Crystallize)) {
            if (const auto attempt = resolveCrystallize(playerIndex, direction, target)) {
                return *attempt;
            }
        }
        stopForThisStep(indexOf({ EntityKind::Player, playerIndex }));
        return Attempt::Settled;
    }

    [[nodiscard]] Attempt resolveWitchSwap(std::size_t playerIndex)
    {
        Status& status = playerStatus(playerIndex);
        const UnitAt swapped = *status.witchSwapTarget;
        const MoveDirection direction = *status.intent;
        const GridPosition3 target = *status.target;
        if (isUnitLocked(board_, after_, target)) {
            return Attempt::Settled;
        }
        // In a whole-world step the target may also have an automatic
        // intent. Let it resolve first, then refuse a stale spell rather
        // than teleporting an entity the witch can no longer see. Two witches
        // that see each other change places once.
        if (!statusOf(swapped).resolved &&
            statusOf(swapped).witchSwapTarget != UnitAt { EntityKind::Player, playerIndex }) {
            return Attempt::Waiting;
        }
        if (!canDisplaceThisMicro(swapped) || unitCell(after_, swapped) != target) {
            return Attempt::Settled;
        }
        if (!canCarryPlayerRiders(after_, playerIndex, target, true)) {
            return Attempt::Waiting;
        }
        const UnitAt witch { EntityKind::Player, playerIndex };
        const GridPosition3 origin = unitCell(after_, witch);
        const auto riders = stackAbove(board_, after_, origin);
        setUnitCell(after_, witch, target);
        setUnitCell(after_, swapped, origin);
        for (const UnitAt unit : { witch, swapped }) {
            stopUnit(after_, unit);
            statusOf(unit).markMoved();
            statusOf(unit).done = true;
        }
        ++status.consumed;
        status.inputDirection = direction;
        applyRiderMoves(riders, origin, target, facePlayer(playerIndex, direction));
        return Attempt::Acted;
    }

    // Turns the unit ahead to crystal, or a crystal back. A crystal that never
    // was anything else becomes a tree, and a tree a crystal. No value when there
    // is nothing ahead to change.
    [[nodiscard]] std::optional<Attempt> resolveCrystallize(
        std::size_t playerIndex, MoveDirection direction, GridPosition3 target)
    {
        const auto victim = liveUnitAt(after_, target);
        if (!victim || *victim == UnitAt { EntityKind::Player, playerIndex }) {
            return std::nullopt;
        }
        Status& status = playerStatus(playerIndex);
        Status& victimStatus = statusOf(*victim);
        const EntityId actor = unitId(after_, { EntityKind::Player, playerIndex });
        if (victim->kind == EntityKind::Movable) {
            GameState::Movable& crystal = after_.movables[victim->index];
            if (victim->index >= originalMovableCount_ ||
                (!crystal.crystalOrigin && crystal.type != TileType::Crystal &&
                    crystal.type != TileType::Tree && !tileTypeIsTurret(crystal.type) &&
                    !tileTypeIsCrystalBeamEmitter(crystal.type))) {
                return std::nullopt;
            }
            if (!victimStatus.resolved) {
                return Attempt::Waiting;
            }
            if (victimStatus.crystalRestorer == invalidEntityId) {
                victimStatus.crystalRestorer = actor;
            }
            crystal.sliding.reset();
        } else {
            if (!victimStatus.resolved) {
                return Attempt::Waiting;
            }
            crystallize(*victim);
            plateActivity_.observe(after_);
            if (events_.crystalChanges) {
                events_.crystalChanges->push_back({ actor, target });
            }
        }
        victimStatus.done = true;
        status.done = true;
        turnPlayerInPlace(playerIndex, direction);
        return Attempt::Acted;
    }

    // Replaces a hero or enemy with a crystal in its reserved movable slot.
    void crystallize(UnitAt victim)
    {
        const GridPosition3 cell = unitCell(after_, victim);
        const EntityId id = unitId(after_, victim);
        const std::size_t rockIndex = originalMovableCount_ + victim.index +
            (victim.kind == EntityKind::Player ? 0 : playerCount_);
        GameState::Movable& rock = after_.movables[rockIndex];
        rock = { .id = id, .type = TileType::Crystal, .cell = cell };
        if (victim.kind == EntityKind::Player) {
            const GameState::Player& player = after_.players[victim.index];
            const CharacterType character = characterOf(board_, player);
            rock.crystalOrigin = GameState::CrystalOrigin {
                .character = character,
                .controller = player.controller,
                .abilityGrants = player.abilityGrants,
                .quarterTurns = player.quarterTurns,
                .facing = player.facing,
                .carriedGems = player.carriedGems,
            };
            if (character == CharacterType::Ranger) {
                rock.type = TileType::SkippingCrystal;
            }
        } else {
            rock.crystalOrigin = GameState::CrystalOrigin {
                .quarterTurns = after_.enemies[victim.index].quarterTurns,
            };
        }
        visitUnit(after_, victim, [](auto& unit) { unit.dead = true; });
        stopUnit(after_, victim);
        statusOf(victim).crystallized = true;
        status_[rockIndex].active = true;
        status_[rockIndex].done = false;
        status_[rockIndex].resolved = true;
    }

    void finishCrystalChanges()
    {
        if (originalMovableCount_ == movableCount_) {
            return;
        }
        std::size_t index = 0;
        std::erase_if(after_.players, [&](const auto&) {
            return statusOf({ EntityKind::Player, index++ }).crystallized;
        });
        index = 0;
        std::erase_if(after_.enemies, [&](const auto&) {
            return statusOf({ EntityKind::Enemy, index++ }).crystallized;
        });
        const auto slots = after_.movables.begin() +
            static_cast<std::ptrdiff_t>(originalMovableCount_);
        after_.movables.erase(
            std::remove_if(slots, after_.movables.end(), [](const auto& rock) {
                return rock.id == invalidEntityId;
            }),
            after_.movables.end());

        // Keep the crystal as a blocker until this action settles. The
        // restored actor enters the board at commit, with fresh momentum.
        bool restored = false;
        for (std::size_t i = originalMovableCount_; i-- > 0;) {
            if (status_[i].crystalRestorer == invalidEntityId || after_.movables[i].dead) {
                continue;
            }
            if (GameState::Movable& object = after_.movables[i];
                !object.crystalOrigin || object.crystalOrigin->turret) {
                if (object.crystalOrigin) {
                    object.type = *object.crystalOrigin->turret;
                    object.crystalOrigin.reset();
                } else if (tileTypeIsTurret(object.type)) {
                    object.crystalOrigin = GameState::CrystalOrigin { .turret = object.type };
                    object.type = TileType::Crystal;
                } else if (tileTypeIsCrystalBeamEmitter(object.type)) {
                    object.crystalOrigin = GameState::CrystalOrigin { .turret = object.type };
                    object.type = TileType::Tree;
                } else {
                    object.type = object.type == TileType::Tree ? TileType::Crystal : TileType::Tree;
                }
                if (events_.crystalChanges) {
                    events_.crystalChanges->push_back({ status_[i].crystalRestorer, object.cell });
                }
                plateActivity_.observe(after_);
                restored = true;
                continue;
            }
            const auto crystal = after_.movables[i];
            const auto& origin = *crystal.crystalOrigin;
            after_.movables.erase(after_.movables.begin() + static_cast<std::ptrdiff_t>(i));
            if (origin.character) {
                after_.players.push_back({
                    .id = crystal.id,
                    .cell = crystal.cell,
                    .character = origin.character,
                    .controller = origin.controller,
                    .quarterTurns = origin.quarterTurns,
                    .abilityGrants = origin.abilityGrants,
                    .facing = origin.facing,
                    .carriedGems = origin.carriedGems,
                });
            } else {
                after_.enemies.push_back({
                    .id = crystal.id,
                    .cell = crystal.cell,
                    .quarterTurns = origin.quarterTurns,
                });
            }
            if (events_.crystalChanges) {
                events_.crystalChanges->push_back({ status_[i].crystalRestorer, crystal.cell });
            }
            plateActivity_.observe(after_);
            restored = true;
        }
        if (restored) {
            (void)applySupportChanges(board_, after_, plateActivity_, fallImpacts_);
        }
    }

    // One hero shoves another that has room behind it. Neither falls before the
    // whole shove is done: a Cleric's protection is judged where both arrive,
    // and an attack can transfer from a shoved Cleric to the pusher when it
    // enters the vacated cell.
    [[nodiscard]] Attempt resolveAllyPush(
        std::size_t pusherIndex, std::size_t allyIndex, MoveDirection direction,
        GridPosition3 target)
    {
        Status& allyStatus = playerStatus(allyIndex);
        if (!allyStatus.resolved) {
            return Attempt::Waiting;
        }
        const UnitAt shoved { EntityKind::Player, allyIndex };
        const Displacement to = displacementOf(shoved, direction);
        const GridPosition3 destination = to.cell;
        if (allyStatus.movedThisMicro || isUnitLocked(board_, after_, target) ||
            !displacementEdgeClear(shoved, direction, destination, after_)) {
            return Attempt::Settled;
        }
        GameState trial = after_;
        trial.players[pusherIndex].cell = target;
        trial.players[allyIndex].cell = destination;
        if (!terrainAdmits(shoved, destination, trial) ||
            liveIndexAt(trial.players, destination, allyIndex) ||
            liveIndexAt(trial.movables, destination) || liveIndexAt(trial.enemies, destination)) {
            return Attempt::Settled;
        }

        // Brings one of the heroes and its stack along on the scratch board.
        const auto bring = [&](std::size_t playerIndex, GridPosition3 entry) {
            if (!canCarryPlayerRiders(trial, playerIndex, entry)) return false;
            const GridPosition3 from = after_.players[playerIndex].cell;
            for (const auto rider : comingAlong(
                     trial, { EntityKind::Player, playerIndex }, from, entry, false)) {
                setUnitCell(trial, rider, riderLanding(from, entry, unitCell(trial, rider)));
            }
            return true;
        };
        if (!bring(allyIndex, destination) || !bring(pusherIndex, target) ||
            !liveCellsAreUnique(board_, trial)) {
            return Attempt::Settled;
        }
        applyDisplacedPlayer(allyIndex, direction, to);
        allyStatus.markMoved();
        allyStatus.done = true; // A passive shove does not spend another input.
        applyPlayerMoveAndPull(pusherIndex, direction, target);
        playerPushedAlly_ = true;
        return Attempt::Acted;
    }

    // The line of units a push into `firstCell` has to move, nearest first,
    // each standing where the one before it goes: the next cell, or further on
    // for one in orange light. Heroes count in it like blocks, turrets and
    // enemies. It ends at the pusher, which a portal can put ahead of its own
    // push, and at a unit that pink light takes away.
    [[nodiscard]] std::vector<UnitAt> pushChainAt(
        GridPosition3 firstCell,
        MoveDirection direction,
        std::optional<std::size_t> pusherIndex) const
    {
        std::vector<UnitAt> chain;
        GridPosition3 cell = firstCell;
        while (const std::optional<UnitAt> unit = liveUnitAt(after_, cell)) {
            if (pusherIndex && *unit == UnitAt { EntityKind::Player, *pusherIndex }) {
                break;
            }
            if (contains(chain, *unit)) {
                return {};
            }
            chain.push_back(*unit);
            const Displacement to = displacementOf(*unit, direction);
            // A floating leaf is the round stone's landing support. It does
            // not become another block in the Knight's shove chain.
            if (to.teleports || board_.portalCrossing(cell, directionOffset(direction)) ||
                (unit->kind == EntityKind::Movable && roundRockPadAt(unit->index, to.cell))) {
                break;
            }
            cell = to.cell;
        }
        return chain;
    }

    [[nodiscard]] bool chainResolved(const std::vector<UnitAt>& chain) const
    {
        return std::ranges::all_of(chain, [&](UnitAt unit) {
            return statusOf(unit).resolved;
        });
    }

    [[nodiscard]] static bool containsHero(const std::vector<UnitAt>& chain)
    {
        return contains(chain, EntityKind::Player, &UnitAt::kind);
    }

    // A push of a whole line that has been checked, and where each unit goes.
    struct LinePush {
        std::vector<UnitAt> units;
        std::vector<Displacement> to;
        MoveDirection direction = MoveDirection::Up;
        bool byHero = false;
    };

    // Validates the complete mixed chain on `trial`, a copy of the board, before
    // anything commits. Farthest-first movement then gives every block, turret,
    // enemy, or hero exactly one newly vacated destination and keeps a failed
    // push atomic.
    [[nodiscard]] std::optional<LinePush> previewPush(
        GameState& trial,
        bool byHero,
        const std::vector<UnitAt>& chain,
        MoveDirection direction) const
    {
        LinePush push { .units = chain, .direction = direction, .byHero = byHero };
        // Read before anything moves: a block leaving a beam lights whatever
        // it stood in front of.
        push.to.reserve(chain.size());
        for (const UnitAt unit : chain) {
            push.to.push_back(displacementOf(unit, direction));
        }
        for (std::size_t link = chain.size(); link-- > 0;) {
            const UnitAt unit = chain[link];
            const Displacement& to = push.to[link];
            const GridPosition3 destination = to.cell;
            if (isUnitLocked(board_, trial, unitCell(trial, unit)) ||
                (unit.kind != EntityKind::Enemy && !canDisplaceThisMicro(unit)) ||
                !displacementOpen(unit, direction, to, trial) ||
                (!to.lethal && liveUnitAt(trial, destination))) {
                return std::nullopt;
            }
            if (to.lethal) {
                loseToVoid(trial, unit, stackCarriedBy(board_, trial, unit), destination);
                continue;
            }
            if (!previewShove(trial, unit, destination, to.teleports)) {
                return std::nullopt;
            }
        }
        if (containsHero(chain) && !liveCellsAreUnique(board_, trial)) {
            return std::nullopt;
        }
        return push;
    }

    void applyPush(const LinePush& push)
    {
        for (std::size_t link = push.units.size(); link-- > 0;) {
            const UnitAt unit = push.units[link];
            if (unit.kind == EntityKind::Movable) {
                displaceMovable(unit.index, push.direction, push.to[link]);
            } else if (unit.kind == EntityKind::Player) {
                applyDisplacedPlayer(unit.index, push.direction, push.to[link]);
                Status& shoved = playerStatus(unit.index);
                shoved.markMoved();
                shoved.done = true; // A passive shove does not spend another input.
                playerPushedAlly_ = playerPushedAlly_ || push.byHero;
            } else {
                applyEnemyMove(unit.index, push.direction, push.to[link]);
            }
        }
    }

    [[nodiscard]] bool pushChain(
        bool byHero,
        const std::vector<UnitAt>& chain,
        MoveDirection direction,
        std::optional<GridPosition3> mustVacate = std::nullopt)
    {
        GameState trial = after_;
        const auto push = previewPush(trial, byHero, chain, direction);
        if (!push || (mustVacate && liveUnitAt(trial, *mustVacate))) {
            return false;
        }
        applyPush(*push);
        return true;
    }

    // Devices and reactions

    [[nodiscard]] bool resolvePistons()
    {
        bool changed = false;
        const std::size_t count = std::min(board_.pistons().size(), after_.pistons.size());
        const auto setExtended = [&](std::size_t i, bool extended) {
            after_.pistons[i].extended = extended;
            if (events_.pistonChanges) {
                events_.pistonChanges->push_back({ board_.pistons()[i].cell, extended });
            }
            plateActivity_.observe(after_);
            changed = true;
        };
        // Retract before attempting extensions, so a released head can make
        // room for a different actuator in this same action.
        for (std::size_t i = 0; i < count; ++i) {
            const auto& piston = board_.pistons()[i];
            if (after_.pistons[i].extended && !isPistonEngaged(board_, after_, piston)) {
                setExtended(i, false);
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            const auto& piston = board_.pistons()[i];
            if (after_.pistons[i].extended || pistonsExtendedThisAction_[i] ||
                !isPistonEngaged(board_, after_, piston)) continue;
            const GridPosition3 head = pistonHeadCell(board_, piston);
            if (!cellAllowsEntity(board_, after_, head) ||
                elevatorPlatformAt(board_, after_, head) || minecartPlatformAt(board_, after_, head) ||
                closedBetween(board_, after_, piston.cell, head)) continue;
            const GridPosition3 stroke = pistonOffset(board_, piston);
            if (stroke.z != 0) {
                const LiftOutcome outcome = raiseByPiston(i, head);
                changed = changed || outcome == LiftOutcome::Unlocked;
                if (outcome != LiftOutcome::Moved) continue;
            } else if (liveUnitAt(after_, head)) {
                const MoveDirection direction = *tileDirection(board_.tileAt(piston.cell));
                const auto chain = pushChainAt(head, direction, std::nullopt);
                if (chain.empty() || !pushChain(false, chain, direction, head)) {
                    changed = useLightInLine(chain, chain.size(), direction) || changed;
                    continue;
                }
            }
            pistonsExtendedThisAction_[i] = true;
            setExtended(i, true);
        }
        return changed;
    }

    // A piston that points up raises what stands on it as an elevator does.
    [[nodiscard]] LiftOutcome raiseByPiston(std::size_t index, GridPosition3 head)
    {
        const RaisedStack stack = stackOnLift(board_, after_, head);
        if (stack.units.empty()) return LiftOutcome::Moved;
        if (anyMovedThisMicro(stack.units)) return LiftOutcome::Blocked;
        const LiftOutcome outcome = moveStack(board_, after_, head, 1, stack, false,
            [&](GameState& board) { board.pistons[index].extended = true; }, fallImpacts_);
        if (outcome == LiftOutcome::Moved) {
            for (const UnitAt unit : stack.units) {
                statusOf(unit).markMoved();
                if (!isLive(after_, unit)) statusOf(unit).done = true;
            }
        }
        return outcome;
    }

    [[nodiscard]] bool canPushEnemy(
        std::size_t enemyIndex,
        MoveDirection direction) const
    {
        const UnitAt unit { EntityKind::Enemy, enemyIndex };
        const Displacement to = displacementOf(unit, direction);
        return !isUnitLocked(board_, after_, unitCell(after_, unit)) &&
            displacementOpen(unit, direction, to, after_) &&
            (to.lethal || !liveUnitAt(after_, to.cell));
    }

    [[nodiscard]] bool pushEnemy(
        std::size_t enemyIndex,
        MoveDirection direction)
    {
        if (!canPushEnemy(enemyIndex, direction)) {
            return false;
        }
        applyEnemyMove(enemyIndex, direction,
            displacementOf({ EntityKind::Enemy, enemyIndex }, direction));
        return true;
    }

    void applyEnemyMove(
        std::size_t enemyIndex,
        MoveDirection direction,
        const Displacement& to)
    {
        // An enemy carries nothing along.
        const UnitAt unit { EntityKind::Enemy, enemyIndex };
        GameState::Enemy& enemy = after_.enemies[enemyIndex];
        if (to.lethal) {
            applyLossToVoid(unit, to.cell);
            return;
        }
        const GridPosition3 destination = to.cell;
        const PortalPassage passage = to.teleports
            ? PortalPassage { .direction = direction }
            : passPortal(unit, direction, destination, to.stepDistance);
        enemy.cell = destination;
        const FallResult fall =
            enemyFallTarget(board_, after_, enemyIndex, destination, noLayer);
        const bool slides = fall.restsAt(destination) && !fall.held &&
            (passage.carriesMomentum || isIceFloor(board_, after_, destination)) &&
            canStartSlide(board_, after_, destination, passage.direction,
                unitStepDistance(board_, after_, unit), unit);
        enemy.sliding = slides ? std::optional(passage.direction) : std::nullopt;
        Status& status = statusOf(unit);
        ++status.consumed;
        status.markMoved();
        status.done = false;
    }

    // Gates, overloads, and impacts react as soon as each micro-step settles.
    // What they crush joins the closure because it is written, and is finished.
    [[nodiscard]] bool resolveSupportChanges()
    {
        const SupportChanges changes =
            applySupportChanges(board_, after_, plateActivity_, fallImpacts_);
        for (const UnitAt unit : changes.crushed) {
            statusOf(unit).active = true;
            statusOf(unit).done = true;
        }
        return !changes.empty();
    }

    // Rotator plates act once the step's movement has settled: a plate is
    // pressed by where units end up, not by what passes over it mid-step.
    // Turned units join the action's closure because they are written. A
    // turret that turns sweeps its new line of fire once, so it shoots a
    // target already standing there rather than waiting for it to move.
    void resolveRotators()
    {
        bool anyTurret = false;
        for (const UnitAt unit :
             applyRotatorActivations(board_, after_, rotatorsEngagedAtStart_)) {
            statusOf(unit).active = true;
            if (unit.kind == EntityKind::Movable && tileTypeIsTurret(after_.movables[unit.index].type)) {
                statusOf(unit).stirred = true;
                anyTurret = true;
            }
        }
        if (anyTurret) {
            resolveReactions();
        }
    }

    // The lifts that heroes called by walking up to an empty stop. A hero whose
    // lift came takes the step that called it in the next micro-step.
    bool bringCalledElevators()
    {
        if (!contains(elevatorCalls_, char { true })) return false;
        auto requests = elevatorCalls_;
        std::ranges::fill(elevatorCalls_, 0);
        for (std::size_t i = 0; i < requests.size(); ++i) {
            if (elevatorsAnsweredThisAction_[i]) requests[i] = false;
        }
        const PlatformMoves moves =
            applyElevatorActivations(board_, after_, plateActivity_, fallImpacts_, requests);
        for (const std::size_t i : moves.platforms) elevatorsAnsweredThisAction_[i] = true;
        joinCarriedUnits(moves);
        bool boards = false;
        for (std::size_t i = 0; i < playerCount_; ++i) {
            Status& status = playerStatus(i);
            const auto stop = std::exchange(status.awaitsElevator, std::nullopt);
            if (stop && !after_.players[i].dead && elevatorPlatformAt(board_, after_, *stop)) {
                status.done = false;
                boards = true;
            }
        }
        if (boards && events_.calledLift && !*events_.calledLift) *events_.calledLift = after_;
        return boards || !moves.platforms.empty();
    }

    // Minecarts follow linked inputs and travel horizontally along rails.
    void resolveMinecarts()
    {
        joinCarriedUnits(applyMinecartActivations(
            board_, after_, minecartsEngagedAtStart_, plateActivity_));
    }

    // Carried units join the closure because they are written, and count as
    // having just moved: a turret sees a unit carried into its line, and an
    // enemy carried next to a hero (or a hero carried next to an enemy)
    // attacks. A carried turret sweeps its line at the new board, like a
    // turret a rotator has turned.
    void joinCarriedUnits(const PlatformMoves& moves)
    {
        if (moves.platforms.empty()) {
            return;
        }
        for (const UnitAt unit : moves.riders) {
            statusOf(unit).markMoved();
            if (!isLive(after_, unit)) statusOf(unit).done = true;
        }
        resolveReactions();
    }

    // Track visibility by entity, including inactive targets. Comparing with
    // the previous reaction catches a blocker moving/falling, a gate opening,
    // or a platform moving away, without firing at unchanged idle sightlines.
    // One row for each movable, filled only for live turrets.
    using TurretSightlines = std::vector<std::vector<char>>;

    [[nodiscard]] TurretSightlines captureTurretSightlines() const
    {
        TurretSightlines visible(movableCount_);
        for (std::size_t turretIndex = 0; turretIndex < movableCount_;
             ++turretIndex) {
            const auto& turret = after_.movables[turretIndex];
            const auto direction = turretDirection(turret);
            if (!direction || !isLive(turret)) {
                continue;
            }
            visible[turretIndex].resize(status_.size(), 0);
            for (std::size_t target = 0; target < status_.size(); ++target) {
                const UnitAt unit = unitAt(target);
                visible[turretIndex][target] = static_cast<char>(
                    isLive(after_, unit) &&
                    (unit.kind != EntityKind::Movable ||
                        tileTypeIsTurret(after_.movables[target].type)) &&
                    turretHasLineOfSight(
                        board_, after_, turret.cell, *direction, unitCell(after_, unit)));
            }
        }
        return visible;
    }

    // The same for the board as it was `before`.
    [[nodiscard]] TurretSightlines turretSightlinesOn(const GameState& before) const
    {
        TurretSightlines seen(movableCount_);
        for (std::size_t turretIndex = 0; turretIndex < movableCount_; ++turretIndex) {
            const auto turret = unitWithId(before, EntityKind::Movable,
                unitId(after_, { EntityKind::Movable, turretIndex }));
            const auto direction =
                turret ? turretDirection(before.movables[turret->index]) : std::nullopt;
            if (!direction || !isLive(before, *turret)) continue;
            seen[turretIndex].resize(status_.size(), 0);
            for (std::size_t target = 0; target < status_.size(); ++target) {
                const UnitAt unit = unitAt(target);
                const auto earlier = unitWithId(before, unit.kind, unitId(after_, unit));
                seen[turretIndex][target] = static_cast<char>(earlier &&
                    isLive(before, *earlier) && turretHasLineOfSight(board_, before,
                        unitCell(before, *turret), *direction, unitCell(before, *earlier)));
            }
        }
        return seen;
    }

    // Finish reactions before the next movement/device phase. Each volley
    // sees one consistent board; its deaths can expose targets for the next
    // volley. Each repeat kills at least one live entity, so chains terminate.
    void resolveReactions()
    {
        bool changed;
        do {
            changed = resolveLostClericProtection();
            if (changed) {
                (void)resolveSupportChanges();
            }
            changed = resolveBlows(Blows::OnEveryone) || changed;
            changed = resolveSupportChanges() || changed;
        } while (changed);
        markDeadEntitiesDone();
    }

    enum class Blows : uint8_t { OnFoes, OnEveryone };

    // Fire and the blows of the enemies land in the same moment, so a unit that
    // dies by one of them still deals its own.
    [[nodiscard]] bool resolveBlows(Blows blows)
    {
        fireTurrets();
        strikeWithEnemies(blows);
        bool anyKilled = false;
        bool anyShot = false;
        // Heroes and enemies first, then movables.
        for (std::size_t n = 0; n < status_.size(); ++n) {
            const std::size_t index = (movableCount_ + n) % status_.size();
            Status& status = status_[index];
            const bool shot = std::exchange(status.shot, false);
            const bool struck = std::exchange(status.struck, false);
            if (!shot && !struck) continue;
            if (struck) status.active = true;
            killUnit(after_, unitAt(index));
            anyKilled = true;
            anyShot = anyShot || shot;
        }
        // One shot each: who stood behind what a turret hit is no new target for
        // it yet, though it can be one for another.
        TurretSightlines exposed;
        for (std::size_t i = 0; i < movableCount_; ++i) {
            if (!std::exchange(status_[i].fired, false) || !anyShot) continue;
            if (exposed.empty()) exposed = captureTurretSightlines();
            turretSightlines_[i] = std::move(exposed[i]);
        }
        plateActivity_.observe(after_);
        return anyKilled;
    }

    // Movement and newly opened sightlines trigger shots. Mutually facing
    // turrets and enemies beside a barrel remain an ambient event.
    void fireTurrets()
    {
        TurretSightlines visible = captureTurretSightlines();
        const auto protectedPlayers = clericAttackProtection(board_, after_);
        for (std::size_t turretIndex = 0; turretIndex < movableCount_; ++turretIndex) {
            if (visible[turretIndex].empty()) {
                continue;
            }
            const GameState::Movable& turret = after_.movables[turretIndex];
            const MoveDirection direction = *turretDirection(turret);
            Status& status = status_[turretIndex];
            const std::vector<char>& seenBefore = turretSightlines_[turretIndex];
            for (std::size_t target = 0; target < status_.size(); ++target) {
                if (!visible[turretIndex][target]) {
                    continue;
                }
                const UnitAt unit = unitAt(target);
                const GridPosition3 targetCell = unitCell(after_, unit);
                bool fires = status.stirred || status_[target].stirred ||
                    seenBefore.empty() || !seenBefore[target];
                // An enemy beside the barrel, with nothing in between.
                const bool fight = unit.kind == EntityKind::Enemy &&
                    besideCell(turret.cell, targetCell) &&
                    !closedBetween(board_, after_, turret.cell, targetCell);
                bool harmless = false;
                if (unit.kind == EntityKind::Player) {
                    // A hero that lost its protection is a new target.
                    fires = fires ||
                        (clericAttackProtection_[unit.index] && !protectedPlayers[unit.index]);
                    harmless = protectedPlayers[unit.index] || hasAbility(board_,
                        after_.players[unit.index], CharacterAbility::AttackImmunity);
                } else if (unit.kind == EntityKind::Movable && !fires &&
                    (status.active || status_[target].active)) {
                    const auto facing = turretDirection(after_.movables[target]);
                    fires = facing && turretHasLineOfSight(
                        board_, after_, targetCell, *facing, turret.cell);
                } else if (unit.kind == EntityKind::Enemy && !fires) {
                    fires = (status.active || status_[target].active) && fight;
                }
                if (!fires) {
                    continue;
                }
                status.fired = true;
                if (!harmless) {
                    status_[target].shot = true;
                }
                if (fight) {
                    status.shot = true;
                }
                if (events_.turretShots) {
                    events_.turretShots->push_back({
                        .turret = { EntityKind::Movable,
                            unitId(after_, { EntityKind::Movable, turretIndex }) },
                        .target = { unit.kind, unitId(after_, unit) },
                        .turretCell = turret.cell,
                        .targetCell = targetCell,
                        .direction = direction,
                        .beamSegments = turretBeamSegments(
                            board_, after_, turret.cell, direction, targetCell),
                    });
                }
            }
        }

        for (Status& status : status_) status.stirred = false;
        turretSightlines_ = std::move(visible);
        clericAttackProtection_ = protectedPlayers;
    }

    void markDeadEntitiesDone()
    {
        for (std::size_t i = 0; i < status_.size(); ++i) {
            const UnitAt unit = unitAt(i);
            if (isLive(after_, unit)) {
                continue;
            }
            if (unit.kind == EntityKind::Enemy) {
                stopUnit(after_, unit);
            }
            // A stone that filled water has nothing left to spend its step on.
            status_[i].done = true;
        }
    }

    // Enemies kill the players that they reach and the enemies and turrets that
    // they stand beside, all at once: two enemies side by side both die.
    //
    // Scoping matters here in a way it does not elsewhere. Adjacency is a
    // standing fact about the board, so an unscoped sweep would have any action
    // anywhere kill a bystander who was already standing next to an enemy
    // before the action began - writing an entity far outside the closure and
    // attributing a death to the wrong action.
    //
    // An action is answerable for a death only when it caused the adjacency:
    // either it moved the player, or it shoved the enemy into place. The second
    // case pulls the victim into the closure, because it is about to be
    // written. Enemies and turrets do not stay side by side: they fight by
    // themselves, as an action of their own.
    void strikeWithEnemies(Blows blows)
    {
        visitEnemyFoes(board_, after_, [&](std::size_t enemy, UnitAt foe) {
            const Status& attacker = statusOf({ EntityKind::Enemy, enemy });
            Status& status = statusOf(foe);
            status.struck = status.struck || attacker.active || status.active ||
                attacker.movedThisAction || status.movedThisAction;
            return false;
        });
        const auto protectedPlayers = clericAttackProtection(board_, after_);
        const std::size_t players = blows == Blows::OnEveryone ? playerCount_ : 0;
        for (std::size_t playerIndex = 0; playerIndex < players; ++playerIndex) {
            const UnitAt victim { EntityKind::Player, playerIndex };
            const GameState::Player& player = after_.players[playerIndex];
            if (player.dead || protectedPlayers[playerIndex] ||
                hasAbility(board_, player, CharacterAbility::AttackImmunity)) {
                continue;
            }
            Status& status = statusOf(victim);
            for (std::size_t i = 0; i < after_.enemies.size() && !status.struck; ++i) {
                status.struck =
                    enemyReaches(board_, after_, after_.enemies[i].cell, player.cell) &&
                    (status.active || statusOf({ EntityKind::Enemy, i }).movedThisAction) &&
                    canStrike(board_, after_, after_.enemies[i]);
            }
        }
    }

    // Losing an aura exposes a bystander outside the moving action's scope.
    // Join it to the closure so saves, animation and undo own that consequence.
    [[nodiscard]] bool resolveLostClericProtection()
    {
        bool attackProtectionLost = false;
        const auto protectedNow = clericAttackProtection(board_, after_);
        for (std::size_t i = 0; i < playerCount_; ++i) {
            if (!after_.players[i].dead && clericAttackProtection_[i] && !protectedNow[i]) {
                Status& status = playerStatus(i);
                if (!status.active) status.done = true;
                status.active = true;
                attackProtectionLost = true;
            }
        }
        return attackProtectionLost;
    }

    // Applying moves

    // The open end of a pink beam takes a movable or an enemy off the board.
    void applyLossToVoid(UnitAt unit, GridPosition3 beyond)
    {
        const auto riders = stackCarriedBy(board_, after_, unit);
        loseToVoid(after_, unit, riders, beyond);
        ++statusOf(unit).consumed;
        statusOf(unit).markMoved();
        statusOf(unit).done = true;
        for (const UnitAt rider : riders) {
            statusOf(rider).markMoved();
            statusOf(rider).done = true;
        }
    }

    // Moves one step and updates slide momentum. Falling comes after it.
    // Water momentum uses the same state and action legs as ice slides.
    // An impulse carries a leaf through open water until a current takes
    // over. An ordinary hero shove may also beach an idle leaf.
    void applyMovableMove(
        std::size_t index,
        MoveDirection direction,
        const Displacement& to,
        bool ridingStream = false)
    {
        const UnitAt unit { EntityKind::Movable, index };
        GameState::Movable& movable = after_.movables[index];
        Status& status = status_[index];
        status.displacedDirection = direction;
        if (to.lethal) {
            applyLossToVoid(unit, to.cell);
            return;
        }
        const GridPosition3 from = movable.cell;
        const GridPosition3 target = to.cell;
        const bool padCoasting = isLilyPad(index) && movable.sliding.has_value();
        const auto riders = comingAlong(after_, unit, from, target, to.teleports);
        const auto boardingPad = roundRockPadAt(index, target);
        const PortalPassage passage = to.teleports
            ? PortalPassage { .direction = direction }
            : passPortal(unit, direction, target, to.stepDistance);
        movable.quarterTurns = addQuarterTurns(movable.quarterTurns, passage.quarterTurns);
        movable.cell = target;
        const FallResult fall = movableFallTarget(board_, after_, index, target, noLayer);
        const bool skipping = !boardingPad && keepsHeading(board_, after_, movable, fall);
        const bool padInStream = isLilyPad(index) && floatingPadStreamAt(target);
        // Finish the push at the first current tile even if either source
        // has movement budget left. Later stream motion is ambient.
        status.interceptedByStream = padInStream && !ridingStream;
        const bool coasting = padCoasting && isOpenWater(board_, after_, target);
        const bool slippery = passage.carriesMomentum || movable.type == TileType::Ice ||
            isIceFloor(board_, after_, target);
        const bool slides = !boardingPad && !padInStream && (skipping || coasting ||
            (fall.restsAt(target) && !fall.held && slippery &&
                canStartSlide(board_, after_, target, passage.direction,
                    unitStepDistance(board_, after_, unit), unit)));
        movable.sliding = slides ? std::optional(passage.direction) : std::nullopt;
        if (boardingPad) {
            auto& pad = after_.movables[*boardingPad];
            if (isOpenWater(board_, after_, pad.cell)) {
                const bool boardingOnStream = floatingPadStreamAt(pad.cell);
                pad.sliding = boardingOnStream ? std::nullopt : std::optional(passage.direction);
                Status& padStatus = status_[*boardingPad];
                padStatus.interceptedByStream = boardingOnStream;
                padStatus.markMoved();
                padStatus.done = false;
                ++padStatus.consumed;
            }
        }
        if (skipping && !fall.falling) {
            pushRoundRockWake(index, passage.direction);
        }
        ++status.consumed;
        status.markMoved();
        applyRiderMoves(riders, from, target, passage.quarterTurns);
    }

    // Returns the clockwise turns the hero made, for the units it carries.
    int facePlayer(std::size_t playerIndex, MoveDirection direction)
    {
        auto& player = after_.players[playerIndex];
        const int turns = quarterTurnsBetween(playerFacing(player), direction);
        player.facing = direction;
        return turns;
    }

    bool turnPlayerInPlace(std::size_t playerIndex, MoveDirection direction)
    {
        const GameState::Player& player = after_.players[playerIndex];
        if (characterOf(board_, player) == CharacterType::Engineer) {
            return false;
        }
        playerStatus(playerIndex).inputDirection = direction;
        const int turns = facePlayer(playerIndex, direction);
        // What came to lie on this hero in the same step does not turn along.
        std::vector<UnitAt> riders = stackAbove(board_, after_, player.cell);
        riders.erase(std::ranges::find_if(riders, [&](UnitAt rider) {
            return statusOf(rider).movedThisAction;
        }), riders.end());
        applyRiderMoves(riders, player.cell, player.cell, turns);
        return turns != 0;
    }

    bool faceBlockedCopies()
    {
        if (!playerInput_) return false;
        bool turned = false;
        for (std::size_t index = 0; index < playerCount_; ++index) {
            if (after_.players[index].dead || playerStatus(index).inputDirection) continue;
            const auto controller = playerControllerId(after_, index);
            bool groupActed = false;
            for (std::size_t other = 0; other < playerCount_ && !groupActed; ++other) {
                groupActed = !after_.players[other].dead &&
                    playerStatus(other).inputDirection.has_value() &&
                    playerControllerId(after_, other) == controller;
            }
            if (groupActed) {
                turned = turnPlayerInPlace(index, *playerInput_) || turned;
            }
        }
        return turned;
    }

    void applyRiderMoves(
        const std::vector<UnitAt>& riders, GridPosition3 from, GridPosition3 to,
        int turns)
    {
        const bool translated = from != to;
        for (const UnitAt rider : riders) {
            if (turns != 0) {
                rotateUnit(after_, rider, turns);
            }
            Status& status = statusOf(rider);
            if (!translated) {
                // Turning in place leaves momentum and tile occupancy intact.
                // A carried turret still sweeps its new direction once.
                if (turns != 0 && rider.kind == EntityKind::Movable &&
                    tileTypeIsTurret(after_.movables[rider.index].type)) {
                    status.stirred = true;
                }
                continue;
            }
            carryRider(board_, after_, rider, riderLanding(from, to, unitCell(after_, rider)));
            stopUnit(after_, rider);
            ++status.consumed;
            status.markMoved();
            status.done = true;
        }
    }

    // Callers mark the hero as moved once the whole move is applied.
    void applyPlayerMove(
        std::size_t playerIndex,
        MoveDirection direction,
        GridPosition3 target,
        int stepDistance = 1,
        bool beamTeleport = false,
        bool turns = true)
    {
        const UnitAt unit { EntityKind::Player, playerIndex };
        GameState::Player& player = after_.players[playerIndex];
        Status& status = statusOf(unit);
        const GridPosition3 from = player.cell;
        const auto riders = comingAlong(after_, unit, from, target, beamTeleport);
        const PortalPassage passage = beamTeleport
            ? PortalPassage { .direction = direction }
            : passPortal(unit, direction, target, stepDistance);
        status.inputDirection = passage.direction;
        const auto wasInsideWardrobe = player.enteredWardrobe;
        player.cell = target;
        const FallResult fall = playerFallTarget(board_, after_, playerIndex, target, noLayer);
        const bool slides = fall.restsAt(target) && !fall.held &&
            (passage.carriesMomentum || isIceFloor(board_, after_, target)) &&
            canStartSlide(board_, after_, target, passage.direction,
                heroStepDistance(board_, after_, playerIndex), unit);
        player.sliding = slides ? std::optional(passage.direction) : std::nullopt;
        // Light that carries a hero off takes it past the doors.
        if (beamTeleport) {
            player.enteredWardrobe.reset();
        } else {
            passWardrobes(board_, after_, playerIndex, from, wasInsideWardrobe, direction, passage.direction);
        }
        if (elevatorPlatformAt(board_, after_, target)) {
            // Even a fast walk ends on the plate for this ride.
            status.done = true;
            player.sliding.reset();
        }
        ++status.consumed;
        const MoveDirection facing = turns ? passage.direction
            : rotateDirection(playerFacing(player), passage.quarterTurns);
        applyRiderMoves(riders, from, target, facePlayer(playerIndex, facing));
    }

    // Thieves drag whatever is immediately behind them into the cell they
    // vacate, also another hero. The pull is part of the same micro-step as the player move, so
    // it is atomic for planning, undo, reservations, and presentation. Pulled
    // objects join the action's causal closure exactly as pushed objects do.
    void noteWalk(std::size_t playerIndex)
    {
        if (playerStatus(playerIndex).inputDriven) {
            walkers_.push_back(unitId(after_, { EntityKind::Player, playerIndex }));
        }
    }

    void applyPlayerMoveAndPull(
        std::size_t playerIndex,
        MoveDirection direction,
        GridPosition3 target)
    {
        const GameState::Player& player = after_.players[playerIndex];
        Status& status = playerStatus(playerIndex);
        const GridPosition3 behind = movementTarget(player.cell, oppositeDirection(direction));
        std::optional<UnitAt> pulled;
        if (hasAbility(board_, player, CharacterAbility::Pull) &&
            !isUnitLocked(board_, after_, behind)) {
            pulled = liveUnitAt(after_, behind);
            // A hero that walks by itself comes along anyway.
            if (pulled && (!canDisplaceThisMicro(*pulled) ||
                    (pulled->kind == EntityKind::Player && statusOf(*pulled).intent))) {
                pulled.reset();
            }
        }

        applyPlayerMove(playerIndex, direction, target, status.stepDistance);
        heroWalks_ = false;
        noteWalk(playerIndex);
        if (pulled) {
            // A follower enters the vacated tile normally; only crossing its
            // own active edge can transport it to a remote exit. One in orange
            // light needs room further on, so it only follows a hero whose own
            // step was long enough to leave it.
            const Displacement to = displacementOf(*pulled, direction);
            if (!displacementOpen(*pulled, direction, to, after_) ||
                (!to.lethal && liveUnitAt(after_, to.cell))) {
                pulled.reset();
            } else if (pulled->kind == EntityKind::Enemy) {
                applyEnemyMove(pulled->index, direction, to);
            } else if (pulled->kind == EntityKind::Player) {
                if (to.lethal || canCarryPlayerRiders(after_, pulled->index, to.cell, to.teleports)) {
                    applyDisplacedPlayer(pulled->index, direction, to);
                    statusOf(*pulled).markMoved();
                    statusOf(*pulled).done = true;
                }
            } else if (canCarryPlatformRiders(pulled->index, to)) {
                displaceMovable(pulled->index, direction, to);
            }
        }
        status.markMoved();
    }

    void settleBlocked()
    {
        for (std::size_t i = 0; i < status_.size(); ++i) {
            Status& status = status_[i];
            if (!status.intent || status.movedThisMicro) {
                continue;
            }
            stopSlide(i);
            if (status.robotDriven) {
                rotateUnit(after_, unitAt(i), 2);
                status.done = true;
            }
        }
    }

    const Puzzle& board_;
    GameState& after_;
    const StepEventSinks events_;
    const PressurePlateActivityTracker plateActivity_;
    const std::optional<MoveDirection> playerInput_;
    const StepRates& rates_;
    const bool deferLilyPadStreamRides_;
    const std::span<const EntityId> staying_;
    // Which gates were open when the micro-step began.
    std::vector<char> gatesAtStart_;
    // Heroes that walked by themselves in this step.
    std::vector<EntityId> walkers_;
    const std::size_t originalMovableCount_;
    const std::size_t movableCount_;
    const std::size_t playerCount_;
    std::vector<Status> status_;
    // Last volley's visibility, sampled before its kills are applied.
    TurretSightlines turretSightlines_;
    // Sampled with the previous volley, so loss of protection exposes even
    // a stationary ally when its Cleric leaves or is removed.
    std::vector<char> clericAttackProtection_;
    FallImpacts fallImpacts_;
    bool suppressBardInfluences_ = false;
    std::vector<GridPosition3> stuck_;
    // While a hero that walks by itself has its turn.
    bool heroWalks_ = false;
    bool playerPushedAlly_ = false;
    // Which rotators had every linked plate pressed when the step began. A
    // rotator activates on the step that presses its last plate, never on a
    // step that merely leaves it pressed.
    std::vector<char> rotatorsEngagedAtStart_;
    // Each lift can answer at most one call or boarding per step.
    std::vector<char> elevatorCalls_;
    std::vector<char> elevatorsAnsweredThisAction_;
    // Which minecarts had every linked plate pressed when the step began.
    std::vector<char> minecartsEngagedAtStart_;
    // A stroke may release its own source. Allow its immediate retraction,
    // but never repeatedly extend a feedback circuit within one action.
    std::vector<char> pistonsExtendedThisAction_;
};

StepEventSinks eventsOf(StepResult& result)
{
    return {
        .turretShots = &result.turretShots,
        .portalTransits = &result.portalTransits,
        .pressurePlateActivityChanged = &result.pressurePlateActivityChanged,
        .crystalChanges = &result.crystalChanges,
        .pistonChanges = &result.pistonChanges,
        .lightMoves = &result.lightMoves,
        .calledLift = &result.calledLift,
    };
}

void dropOneLayer(const Puzzle& puzzle, const GameState& before, GameState& after,
    const StepEventSinks& events, std::span<const EntityId> staying = {})
{
    const StepRates rates { .playerMove = 0, .slide = 0, .conveyor = 0, .robot = 0 };
    const StepScope scope { .onlyFalls = true, .staying = { staying.begin(), staying.end() } };
    MicroStepResolver(puzzle, before, after, std::nullopt, rates, scope, events).runFall();
}

// Two pink beams can pass a unit back and forth for ever, so there is an end to
// how long this waits for everything to come down.
void settleFallsWith(const Puzzle& puzzle, GameState& state, const StepEventSinks& events)
{
    const std::size_t units = state.players.size() + state.movables.size() + state.enemies.size();
    for (std::size_t left = (puzzle.depth() + 2) * (units + 1);
         left > 0 && anythingFalls(puzzle, state); --left) {
        const GameState before = state;
        dropOneLayer(puzzle, before, state, events);
        if (state == before) return;
    }
}

// Whether a hero who has just walked somewhere is on the way into water or out of
// the board. What catches it on the way down, and an attack, are no reason to
// stay: light and a Cleric's protection count in each layer.
bool walkedToDeath(const Puzzle& puzzle, const GameState& state, EntityId hero)
{
    const auto unit = [&](const GameState& board) -> std::optional<UnitAt> {
        const auto found = std::ranges::find(board.players, hero, &GameState::Player::id);
        if (found == board.players.end() || !isLive(*found)) return std::nullopt;
        return UnitAt { EntityKind::Player,
            static_cast<std::size_t>(found - board.players.begin()) };
    };
    const auto walker = unit(state);
    if (!walker || !isFalling(puzzle, state, *walker)) return false;
    GameState later = state;
    for (std::size_t layer = 0; layer <= puzzle.depth() + 1; ++layer) {
        const auto falling = unit(later);
        if (!falling) return false;
        const FallResult fall = nextFall(puzzle, later, *falling);
        // They do step onto a mirror that will not hold them.
        if (!fall.supported || fall.fallen) return !fall.fallen || !breaksMirrorIn(later, fall.cell, EntityKind::Player);
        if (fall.restsAt(unitCell(later, *falling))) return false;
        const GameState before = later;
        dropOneLayer(puzzle, before, later, {});
    }
    return false;
}

// Takes the step, and takes it again with everyone staying who would have walked
// to their death. `attempt` starts from the same board every time.
template <typename Attempt>
void stepWithoutDeadlyWalks(const Puzzle& puzzle, StepScope scope, Attempt attempt)
{
    for (;;) {
        const auto [state, walkers] = attempt(scope);
        const std::size_t staying = scope.staying.size();
        for (const EntityId walker : walkers) {
            if (!contains(scope.staying, walker) && walkedToDeath(puzzle, *state, walker)) {
                scope.staying.push_back(walker);
            }
        }
        if (scope.staying.size() == staying) return;
    }
}

void applyPistonChanges(const Puzzle& puzzle, const GameState& before,
    GameState& after, bool* pressurePlateActivityChanged,
    std::vector<PistonChange>* pistonChanges, bool finishButtonPulse,
    std::vector<LightMove>* lightMoves)
{
    if (puzzle.pistons().empty() && !finishButtonPulse) return;
    const StepRates rates { .playerMove = 0, .slide = 0, .conveyor = 0, .robot = 0 };
    MicroStepResolver resolver(puzzle, before, after, std::nullopt, rates, StepScope {},
        { .pressurePlateActivityChanged = pressurePlateActivityChanged,
            .pistonChanges = pistonChanges, .lightMoves = lightMoves });
    resolver.resolvePistonDevices();
    if (finishButtonPulse) resolver.finishButtonPulse();
    resolver.reportLightMoves();
}

void reactToActivation(const Puzzle& puzzle, const GameState& before, GameState& after,
    MirrorActivationPreview& activation)
{
    if (std::ranges::none_of(after.movables, [](const GameState::Movable& movable) {
            return tileTypeIsTurret(movable.type) && isLive(movable);
        })) {
        return;
    }
    const StepRates rates { .playerMove = 0, .slide = 0, .conveyor = 0, .robot = 0 };
    // Nobody acts by themselves; who moved joins as it is found.
    MicroStepResolver resolver(puzzle, before, after, std::nullopt, rates,
        StepScope { .actors = { invalidEntityId } },
        { .turretShots = &activation.turretShots,
            .pressurePlateActivityChanged = &activation.pressurePlateActivityChanged,
            .pistonChanges = &activation.pistonChanges, .lightMoves = &activation.lightMoves });
    resolver.meetArrivals(before);
}

void settleFalls(const Puzzle& puzzle, GameState& state,
    bool* pressurePlateActivityChanged, std::vector<LightMove>& lightMoves)
{
    settleFallsWith(puzzle, state, { .pressurePlateActivityChanged = pressurePlateActivityChanged,
        .lightMoves = &lightMoves });
}

} // namespace

bool anythingFalls(const Puzzle& puzzle, const GameState& state)
{
    const auto falls = [&](EntityKind kind, const auto& units) {
        for (std::size_t index = 0; index < units.size(); ++index) {
            if (isFalling(puzzle, state, { kind, index })) return true;
        }
        return false;
    };
    return falls(EntityKind::Movable, state.movables) || falls(EntityKind::Player, state.players) ||
        falls(EntityKind::Enemy, state.enemies);
}

bool isFalling(const Puzzle& puzzle, const GameState& state, EntityId id)
{
    const auto falls = [&](EntityKind kind, const auto& units) {
        for (std::size_t index = 0; index < units.size(); ++index) {
            if (idAt(units, index) == id) {
                return isFalling(puzzle, state, UnitAt { kind, index });
            }
        }
        return false;
    };
    return falls(EntityKind::Player, state.players) || falls(EntityKind::Movable, state.movables) ||
        falls(EntityKind::Enemy, state.enemies);
}

StepResult fallWithEvents(
    const Puzzle& puzzle, const GameState& state, std::span<const EntityId> staying)
{
    StepResult result { .state = state };
    dropOneLayer(puzzle, state, result.state, eventsOf(result), staying);
    return result;
}

GameState settled(const Puzzle& puzzle, GameState state)
{
    settleFallsWith(puzzle, state, {});
    return state;
}

GameState step(
    const Puzzle& puzzle,
    const GameState& state,
    std::optional<MoveDirection> playerInput,
    const StepRates& rates)
{
    return scopedStep(puzzle, state, playerInput, rates, StepScope {});
}

StepResult stepWithEvents(
    const Puzzle& puzzle,
    const GameState& state,
    std::optional<MoveDirection> playerInput,
    const StepRates& rates)
{
    return scopedStepWithEvents(puzzle, state, playerInput, rates, StepScope {});
}

GameState scopedStep(
    const Puzzle& puzzle,
    const GameState& state,
    std::optional<MoveDirection> playerInput,
    const StepRates& rates,
    const StepScope& scope)
{
    if (scope.onlyFalls) return fallWithEvents(puzzle, state, scope.staying).state;
    GameState after = state;
    stepWithoutDeadlyWalks(puzzle, scope, [&](const StepScope& allowed) {
        after = state;
        MicroStepResolver resolver(puzzle, state, after, playerInput, rates, allowed);
        resolver.run();
        return std::pair { &after, resolver.walkers() };
    });
    if (!scope.leavesFalling) settleFallsWith(puzzle, after, {});
    return after;
}

StepResult scopedStepWithEvents(
    const Puzzle& puzzle,
    const GameState& state,
    std::optional<MoveDirection> playerInput,
    const StepRates& rates,
    const StepScope& scope)
{
    if (scope.onlyFalls) return fallWithEvents(puzzle, state, scope.staying);
    StepResult result;
    stepWithoutDeadlyWalks(puzzle, scope, [&](const StepScope& allowed) {
        result = { .state = state };
        MicroStepResolver resolver(
            puzzle, state, result.state, playerInput, rates, allowed, eventsOf(result));
        resolver.run();
        result.playerPushedAlly = resolver.playerPushedAlly();
        return std::pair { &result.state, resolver.walkers() };
    });
    if (!scope.leavesFalling) settleFallsWith(puzzle, result.state, eventsOf(result));
    return result;
}

} // namespace sokoban::rules
