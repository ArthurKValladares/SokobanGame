#include "engine/Rules.hpp"

#include "engine/Beams.hpp"
#include "engine/ElevatorRoute.hpp"
#include "engine/TileTypes.hpp"
#include "engine/TurretRayTrace.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <ranges>
#include <utility>
#include <vector>

namespace sokoban::rules {
namespace {

void applyPistonChanges(const Puzzle& puzzle, const GameState& before,
    GameState& after, bool* pressurePlateActivityChanged = nullptr,
    std::vector<PistonChange>* pistonChanges = nullptr,
    bool finishButtonPulse = false);

// Compare against the immutable input rather than copying every intermediate
// board. Once a physical plate differs, later reactions cannot undo the fact
// that this action changed a signal along the way. A beam is such a signal
// too: what it lights decides collision and survival along its whole path.
struct PressurePlateActivityTracker {
    const Puzzle& puzzle;
    const GameState& before;
    bool* changed = nullptr;

    void observe(const GameState& state) const
    {
        if (changed != nullptr && !*changed) {
            *changed = pressurePlateActivityChanged(puzzle, before, state) ||
                beamsChanged(puzzle, before, state);
        }
    }
};

[[nodiscard]] MoveDirection oppositeDirection(MoveDirection direction)
{
    switch (direction) {
    case MoveDirection::Up:
        return MoveDirection::Down;
    case MoveDirection::Down:
        return MoveDirection::Up;
    case MoveDirection::Left:
        return MoveDirection::Right;
    case MoveDirection::Right:
        return MoveDirection::Left;
    }
    return MoveDirection::Up;
}

struct FallResult {
    GridPosition3 cell {};
    bool fallen = false;
    // False when the fall ran out of layers in an all-air column. The cell
    // stops at the bottom layer so deaths can be saved and undone normally.
    bool supported = true;
    std::optional<std::size_t> impactVictim = std::nullopt;
};

// Fall queries also run on preview boards. Queue consequences only when the
// caller applies a fall or removes a unit that was supporting riders.
struct FallImpacts {
    std::vector<std::size_t> victims;
    std::vector<GridPosition3> lostSupports;

    void record(const FallResult& fall)
    {
        if (fall.impactVictim) {
            victims.push_back(*fall.impactVictim);
        }
    }
};

struct LiveUnitAt {
    EntityKind kind = EntityKind::Player;
    std::size_t index = 0;
};

// An escaping sightline only needs to visit authored terrain (including
// portals) and the units it can encounter, even though the air is unbounded.
struct RayBounds {
    GridPosition min {};
    GridPosition max {};

    explicit RayBounds(const Puzzle& puzzle)
        : max { static_cast<int>(puzzle.width()) - 1,
              static_cast<int>(puzzle.height()) - 1 }
    {
    }

    void include(GridPosition3 cell)
    {
        min.x = std::min(min.x, cell.x);
        min.y = std::min(min.y, cell.y);
        max.x = std::max(max.x, cell.x);
        max.y = std::max(max.y, cell.y);
    }

    [[nodiscard]] bool contains(GridPosition3 cell) const
    {
        return cell.x >= min.x && cell.y >= min.y &&
            cell.x <= max.x && cell.y <= max.y;
    }
};

std::optional<LiveUnitAt> liveUnitAt(const GameState& state, GridPosition3 cell);
std::vector<LiveUnitAt> liveUnitsAt(const GameState& state, GridPosition3 cell);
std::vector<LiveUnitAt> stackAbove(const GameState& state, GridPosition3 cell);
void rotateUnit(GameState& state, LiveUnitAt unit, int turns);
void killUnitAndQueueDrop(GameState& state, LiveUnitAt unit, FallImpacts& impacts);

void queueUnsupportedRiders(
    const GameState& state, GridPosition3 support, FallImpacts& impacts)
{
    if (liveUnitAt(state, { support.x, support.y, support.z + 1 })) {
        impacts.lostSupports.push_back(support);
    }
}

// A push, pull or swap can replace the departing unit in the same micro-step.
// Drop the replacement stack through the same support pass as opening gates.
void crumbleFloorOnDeparture(
    const Puzzle& puzzle, GameState& state, GridPosition3 from, FallImpacts& impacts)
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
    queueUnsupportedRiders(state, floor, impacts);
}

std::optional<std::size_t> supportingHero(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);

TileType tileAt(const Puzzle& puzzle, GridPosition3 position)
{
    return puzzle.tileAt(
        static_cast<uint32_t>(position.x),
        static_cast<uint32_t>(position.y),
        static_cast<uint32_t>(position.z));
}

std::optional<TileType> fallenTileAt(const GameState& state, GridPosition3 position)
{
    if (const GameState::Movable* movable = fallenMovableAt(state, position)) {
        return movable->type;
    }

    return std::nullopt;
}

bool isIceFloor(const Puzzle& puzzle, const GameState& state, GridPosition3 position)
{
    if (!puzzle.inBounds(position)) {
        return false;
    }

    if (tileAt(puzzle, position) == TileType::Ice) {
        return true;
    }

    return fallenTileAt(state, position) == TileType::Ice;
}

// A fence obstructs a physical step, never occupancy or a ray. Climbing
// onto a ledge or a lily pad also crosses the edge at the upper height.
bool crossesFence(const Puzzle& puzzle, GridPosition3 from, GridPosition3 entry)
{
    return puzzle.hasFenceBetween(from, { entry.x, entry.y, from.z }) ||
        (entry.z > from.z &&
            puzzle.hasFenceBetween({ from.x, from.y, entry.z }, entry));
}

bool fenceBlocksStep(const Puzzle& puzzle, const GameState& state,
    GridPosition3 from, GridPosition3 entry, bool movingHero)
{
    if (!crossesFence(puzzle, from, entry)) return false;
    // Like walking through a wall, a hero's own step needs green light at
    // both ends. A fence can border open floor, so neither cell need be solid.
    if (!movingHero || !hasLiveBeamEmitter(state)) return true;
    const auto trace = traceBeams(puzzle, state);
    return !beamLights(trace, from, BeamColor::Green) ||
        !beamLights(trace, entry, BeamColor::Green);
}

bool canStartSlide(const Puzzle& puzzle, const GameState& state, GridPosition3 from,
    MoveDirection direction, std::optional<std::size_t> playerIndex = std::nullopt)
{
    if (const auto portal = puzzle.portalCrossing(from, directionOffset(direction))) {
        return cellAllowsEntity(puzzle, state, portal->exit);
    }
    const auto next = movementTarget(from, direction,
        playerIndex ? heroStepDistance(puzzle, state, *playerIndex) : 1);
    return !fenceBlocksStep(puzzle, state, from, next, playerIndex.has_value()) &&
        cellAllowsEntity(puzzle, state, next);
}

bool movableBlocksAt(const GameState& state, GridPosition3 position, size_t ignoreIndex)
{
    for (size_t i = 0; i < state.movables.size(); ++i) {
        if (i != ignoreIndex && !state.movables[i].fallen &&
            !state.movables[i].dead &&
            state.movables[i].cell == position) {
            return true;
        }
    }

    return false;
}

bool enemyBlocksAt(
    const GameState& state,
    GridPosition3 position,
    std::optional<std::size_t> ignoredEnemy = std::nullopt)
{
    for (std::size_t i = 0; i < state.enemies.size(); ++i) {
        if ((!ignoredEnemy || i != *ignoredEnemy) &&
            !state.enemies[i].fallen && !state.enemies[i].dead &&
            state.enemies[i].cell == position) {
            return true;
        }
    }
    return false;
}

const GridPosition3& playerCell(const GameState& state, std::size_t playerIndex)
{
    return state.players.at(playerIndex).cell;
}

GridPosition3& playerCell(GameState& state, std::size_t playerIndex)
{
    return state.players.at(playerIndex).cell;
}

bool playerDead(const GameState& state, std::size_t playerIndex)
{
    return state.players.at(playerIndex).dead;
}

bool& playerDead(GameState& state, std::size_t playerIndex)
{
    return state.players.at(playerIndex).dead;
}

const std::optional<MoveDirection>& playerSliding(
    const GameState& state,
    std::size_t playerIndex)
{
    return state.players.at(playerIndex).sliding;
}

std::optional<MoveDirection>& playerSliding(
    GameState& state,
    std::size_t playerIndex)
{
    return state.players.at(playerIndex).sliding;
}

std::optional<std::size_t> blockingPlayerAt(
    const GameState& state,
    GridPosition3 position,
    std::optional<std::size_t> ignoredPlayer = std::nullopt)
{
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        if ((!ignoredPlayer || i != *ignoredPlayer) &&
            !playerDead(state, i) && playerCell(state, i) == position) {
            return i;
        }
    }
    return std::nullopt;
}

bool playerBlocksAt(
    const GameState& state,
    GridPosition3 position,
    std::optional<std::size_t> ignoredPlayer = std::nullopt)
{
    return blockingPlayerAt(state, position, ignoredPlayer).has_value();
}

const GameState::Movable* movableBlockingPlayerAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell,
    std::size_t playerIndex)
{
    const auto* movable = movableAt(state, cell);
    return movable && movable->type == TileType::Gem &&
            state.players[playerIndex].character.value_or(puzzle.character()) == CharacterType::Engineer
        ? nullptr : movable;
}

// Walks an entity down from `position` until something can hold it. The
// player and movables fall identically apart from who counts as an occupying
// blocker below, which `occupiedBelow` supplies.
template <typename OccupiedBelow>
FallResult fallTarget(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 position,
    OccupiedBelow occupiedBelow,
    bool floats = false)
{
    GridPosition3 current = position;
    // A minecart is a low platform inside its rail cell, so a unit occupying
    // that same cell is supported even when the rail is on the bottom layer.
    if (minecartPlatformAt(puzzle, state, current)) {
        return { .cell = current, .fallen = false };
    }
    // An elevator catches a fall at its own height, including the bottom
    // layer. An occupied platform still stops a falling unit one cell above.
    for (;;) {
        if (elevatorPlatformAt(puzzle, state, current)) {
            return { .cell = current };
        }
        if (current.z <= 0) break;
        const GridPosition3 below { current.x, current.y, current.z - 1 };
        const TileType support = liveTileAt(puzzle, state, below);

        if (tileTypeIsSolidBlock(support)) {
            return { .cell = current, .fallen = false };
        }
        if (occupiedBelow(below)) {
            return { .cell = current, .impactVictim = current.z < position.z
                    ? supportingHero(puzzle, state, below) : std::nullopt };
        }
        if (tileTypeIsWater(support)) {
            return {
                .cell = current,
                .fallen = !floats && isUnfilledWater(puzzle, state, current),
            };
        }
        if (!cellAllowsEntity(puzzle, state, below)) {
            return { .cell = current, .fallen = false };
        }

        current = below;
    }

    return { .cell = current, .fallen = false, .supported = false };
}

FallResult unprotectedPlayerFallTarget(
    const Puzzle& puzzle,
    const GameState& state,
    std::size_t playerIndex,
    GridPosition3 position)
{
    return fallTarget(puzzle, state, position, [&](GridPosition3 below) {
        return movableAt(state, below) != nullptr ||
            fallenMovableAt(state, below) != nullptr ||
            enemyAt(state, below) != nullptr ||
            fallenEnemyAt(state, below) != nullptr ||
            playerBlocksAt(state, below, playerIndex);
    });
}

FallResult playerFallTarget(
    const Puzzle& puzzle,
    const GameState& state,
    std::size_t playerIndex,
    GridPosition3 position)
{
    if (std::ranges::any_of(state.players, [&](const auto& player) {
            return !player.dead && player.abilities(puzzle.character()).has(CharacterAbility::ProtectionAura);
        })) {
        // Query the landing board: entering an attack activates protection,
        // while leaving its range cannot carry protection into an empty gap.
        if (state.players[playerIndex].cell == position) {
            if (clericGravityProtection(puzzle, state)[playerIndex]) {
                return { .cell = position };
            }
        } else {
            GameState landing = state;
            landing.players[playerIndex].cell = position;
            if (clericGravityProtection(puzzle, landing)[playerIndex]) {
                return { .cell = position };
            }
        }
    }
    return unprotectedPlayerFallTarget(puzzle, state, playerIndex, position);
}

FallResult movableFallTarget(const Puzzle& puzzle, const GameState& state, size_t movableIndex, GridPosition3 position)
{
    return fallTarget(puzzle, state, position, [&](GridPosition3 below) {
        for (size_t i = 0; i < state.movables.size(); ++i) {
            if (i != movableIndex && !state.movables[i].dead &&
                state.movables[i].cell == below) {
                return true;
            }
        }
        return playerBlocksAt(state, below) || enemyBlocksAt(state, below);
    }, state.movables[movableIndex].type == TileType::LilyPad);
}

std::vector<std::size_t> dropLostClericProtection(
    const Puzzle& puzzle, GameState& state, std::vector<char>& previouslyProtected,
    FallImpacts& impacts)
{
    std::vector<std::size_t> dropped;
    bool changed;
    do {
        changed = false;
        const auto protectedNow = clericGravityProtection(puzzle, state);
        for (std::size_t i = 0; i < previouslyProtected.size() && i < state.players.size(); ++i) {
            auto& player = state.players[i];
            if (player.dead || !previouslyProtected[i] || protectedNow[i]) {
                continue;
            }
            const auto fall = playerFallTarget(puzzle, state, i, player.cell);
            if (fall.cell == player.cell && !fall.fallen && fall.supported) {
                continue;
            }
            impacts.record(fall);
            const GridPosition3 support = player.cell;
            player.cell = fall.cell;
            player.dead = fall.fallen || !fall.supported;
            player.drowned = fall.fallen;
            player.sliding.reset();
            if (player.dead) {
                queueUnsupportedRiders(state, support, impacts);
            }
            dropped.push_back(i);
            changed = true;
        }
        previouslyProtected = protectedNow;
    } while (changed);
    return dropped;
}

FallResult enemyFallTarget(
    const Puzzle& puzzle,
    const GameState& state,
    std::size_t enemyIndex,
    GridPosition3 position)
{
    return fallTarget(puzzle, state, position, [&](GridPosition3 below) {
        for (std::size_t i = 0; i < state.enemies.size(); ++i) {
            if (i != enemyIndex && !state.enemies[i].dead &&
                state.enemies[i].cell == below) {
                return true;
            }
        }
        return movableAt(state, below) != nullptr ||
            fallenMovableAt(state, below) != nullptr ||
            playerBlocksAt(state, below);
    });
}

void resolveEnemyAttacks(const Puzzle& puzzle, GameState& state, FallImpacts& impacts)
{
    const auto protectedPlayers = clericAttackProtection(puzzle, state);
    for (std::size_t playerIndex = 0;
         playerIndex < state.players.size();
         ++playerIndex) {
        GameState::Player& player = state.players[playerIndex];
        if (player.dead || player.abilities(puzzle.character()).has(CharacterAbility::AttackImmunity) || protectedPlayers[playerIndex]) {
            continue;
        }
        const bool threatened = std::ranges::any_of(
            state.enemies,
            [&](const GameState::Enemy& enemy) {
                if (enemy.fallen || enemy.dead ||
                    enemy.cell.z != player.cell.z) {
                    return false;
                }
                return std::abs(enemy.cell.x - player.cell.x) +
                        std::abs(enemy.cell.y - player.cell.y) ==
                    1;
            });
        if (threatened) {
            killUnitAndQueueDrop(state, { EntityKind::Player, playerIndex }, impacts);
        }
    }
}

std::optional<GridPosition3> ladderClimbTarget(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 ladderCell,
    GridPosition3 groundCell,
    std::size_t playerIndex)
{
    if (ladderCell.z != groundCell.z ||
        !puzzle.inBounds(ladderCell) ||
        !puzzle.inBounds(groundCell)) {
        return std::nullopt;
    }

    if (tileAt(puzzle, ladderCell) != TileType::Ladder ||
        !tileTypeIsGround(tileAt(puzzle, groundCell))) {
        return std::nullopt;
    }

    const GridPosition3 topCell {
        groundCell.x,
        groundCell.y,
        groundCell.z + 1,
    };
    if (!cellAllowsEntity(puzzle, state, topCell)) {
        return std::nullopt;
    }
    if (movableBlockingPlayerAt(puzzle, state, topCell, playerIndex) != nullptr) {
        return std::nullopt;
    }
    if (playerBlocksAt(state, topCell)) {
        return std::nullopt;
    }
    if (enemyAt(state, topCell) != nullptr) {
        return std::nullopt;
    }

    return topCell;
}

std::optional<GridPosition3> playerLadderClimbTarget(
    const Puzzle& puzzle,
    const GameState& state,
    std::size_t playerIndex,
    MoveDirection direction,
    int stepDistance)
{
    const GridPosition3 current = playerCell(state, playerIndex);
    const GridPosition3 flatTarget = movementTarget(current, direction, stepDistance);
    if (!puzzle.inBounds(flatTarget) || !puzzle.inBounds(current)) {
        return std::nullopt;
    }

    if (tileAt(puzzle, current) == TileType::Ladder) {
        return ladderClimbTarget(puzzle, state, current, flatTarget, playerIndex);
    }

    return std::nullopt;
}

} // namespace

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
            .controller = id,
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
    return state;
}

bool collectPowerups(const Puzzle& puzzle, GameState& state)
{
    bool collected = false;
    for (const auto& powerup : puzzle.powerups()) {
        if (std::ranges::find(state.collectedPowerups, powerup.cell) != state.collectedPowerups.end()) continue;
        const auto player = std::ranges::find_if(state.players, [&](const auto& hero) {
            return !hero.dead && hero.cell == powerup.cell;
        });
        if (player == state.players.end()) continue;
        if (const auto* definition = powerupDefinition(powerup.type)) {
            player->abilityGrants.grant(definition->ability);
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
    return std::ranges::any_of(
        state.players,
        [](const GameState::Player& player) { return player.dead; });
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
    if (tileTypeIsSolidBlock(liveTileAt(puzzle, state, cell))) {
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

std::optional<MoveDirection> conveyorDirectionForTile(TileType tile)
{
    switch (tile) {
    case TileType::ConveyorUp:
        return MoveDirection::Up;
    case TileType::ConveyorDown:
        return MoveDirection::Down;
    case TileType::ConveyorRight:
        return MoveDirection::Right;
    case TileType::ConveyorLeft:
        return MoveDirection::Left;
    default:
        return std::nullopt;
    }
}

std::optional<MoveDirection> conveyorDirectionAt(const Puzzle& puzzle, GridPosition3 position)
{
    if (!puzzle.inBounds(position)) {
        return std::nullopt;
    }

    if (const auto belt = conveyorDirectionForTile(tileAt(puzzle, position))) {
        return belt;
    }
    return waterStreamDirectionAt(puzzle, position);
}

std::optional<MoveDirection> waterStreamDirectionForTile(TileType tile)
{
    switch (tile) {
    case TileType::StreamUp: return MoveDirection::Up;
    case TileType::StreamRight: return MoveDirection::Right;
    case TileType::StreamDown: return MoveDirection::Down;
    case TileType::StreamLeft: return MoveDirection::Left;
    default: return std::nullopt;
    }
}

std::optional<MoveDirection> conveyorDirectionAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 position)
{
    if (!puzzle.inBounds(position) || elevatorPlatformAt(puzzle, state, position)) {
        return std::nullopt;
    }
    if (const auto belt = conveyorDirectionForTile(tileAt(puzzle, position))) {
        return belt;
    }
    return fallenMovableAt(state, position) == nullptr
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
    switch (tile) {
    case TileType::TurretNorth:
        return MoveDirection::Up;
    case TileType::TurretEast:
        return MoveDirection::Right;
    case TileType::TurretSouth:
        return MoveDirection::Down;
    case TileType::TurretWest:
        return MoveDirection::Left;
    default:
        return std::nullopt;
    }
}

std::optional<MoveDirection> robotDirectionForTile(TileType tile)
{
    switch (tile) {
    case TileType::RobotNorth: return MoveDirection::Up;
    case TileType::RobotEast: return MoveDirection::Right;
    case TileType::RobotSouth: return MoveDirection::Down;
    case TileType::RobotWest: return MoveDirection::Left;
    default: return std::nullopt;
    }
}

std::optional<MoveDirection> robotDirection(const GameState::Movable& movable)
{
    const auto authored = robotDirectionForTile(movable.type);
    return authored ? std::optional(rotateDirection(*authored, movable.quarterTurns))
                    : std::nullopt;
}

MoveDirection rotateDirection(MoveDirection direction, int quarterTurns)
{
    // Clockwise order seen from above: north, east, south, west.
    constexpr std::array clockwise {
        MoveDirection::Up,
        MoveDirection::Right,
        MoveDirection::Down,
        MoveDirection::Left,
    };
    const auto found = std::ranges::find(clockwise, direction);
    const int index = static_cast<int>(found - clockwise.begin());
    const int turned = ((index + quarterTurns) % 4 + 4) % 4;
    return clockwise[static_cast<std::size_t>(turned)];
}

uint8_t addQuarterTurns(uint8_t quarterTurns, int delta)
{
    return static_cast<uint8_t>(
        ((static_cast<int>(quarterTurns) + delta) % 4 + 4) % 4);
}

std::optional<MoveDirection> turretDirection(const GameState::Movable& movable)
{
    const std::optional<MoveDirection> authored =
        turretDirectionForTile(movable.type);
    if (!authored) {
        return std::nullopt;
    }
    return rotateDirection(*authored, movable.quarterTurns);
}

TileType rotateMirrorTile(TileType tile, int quarterTurns)
{
    // Clockwise order: the corner a mirror faces turns NW, NE, SE, SW.
    constexpr std::array clockwise {
        TileType::MagicMirrorNorthWest,
        TileType::MagicMirrorNorthEast,
        TileType::MagicMirrorSouthEast,
        TileType::MagicMirrorSouthWest,
    };
    // A turn keeps a mirror's kind, so a plain one is turned as the magic
    // mirror facing the same corner and handed back plain.
    const auto found = std::ranges::find(clockwise, magicMirrorTileFor(tile));
    if (found == clockwise.end()) {
        return tile;
    }
    const int index = static_cast<int>(found - clockwise.begin());
    const TileType turned = clockwise[static_cast<std::size_t>(
        ((index + quarterTurns) % 4 + 4) % 4)];
    return tileTypeIsPlainMirror(tile) ? plainMirrorTileFor(turned) : turned;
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
        return rotateMirrorTile(mirror->type, mirror->quarterTurns);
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

TileType liveTileAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 position)
{
    // A head is a solid extension of its base, including over air beyond
    // the authored terrain bounds. It is never a movable unit.
    for (std::size_t i = 0; i < std::min(puzzle.pistons().size(), state.pistons.size()); ++i) {
        const auto& piston = puzzle.pistons()[i];
        if (state.pistons[i].extended && pistonHeadCell(puzzle, piston) == position) {
            return tileAt(puzzle, piston.cell);
        }
    }
    if (!puzzle.inBounds(position)) {
        return TileType::Air;
    }
    TileType tile = tileAt(puzzle, position);
    if (tile == TileType::CrumblingFloor &&
        std::ranges::binary_search(state.crumbledFloors, gridOrder(position), {}, gridOrder)) {
        tile = TileType::Air;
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

    const TileType tile = tileAt(puzzle, position);
    return tileTypeAllowsEntity(tile) || tileTypeIsGate(tile) || tile == TileType::Minecart;
}

bool cellAllowsEntity(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 position)
{
    // A cart at the gate does not grant entry to units walking or being
    // pushed in from outside. Carried characters are admitted by the sweep.
    if (puzzle.inBounds(position) &&
        tileAt(puzzle, position) == TileType::MinecartGate) {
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
    const FallResult fall = playerFallTarget(puzzle, state, playerIndex, cell);
    return fall.supported && !fall.fallen && fall.cell == cell;
}

const GameState::Movable* movableAt(const GameState& state, GridPosition3 position)
{
    const auto movable = std::ranges::find_if(state.movables, [position](const GameState::Movable& candidate) {
        return !candidate.fallen && !candidate.dead &&
            candidate.cell == position;
    });

    return movable != state.movables.end() ? &*movable : nullptr;
}

const GameState::Movable* fallenMovableAt(const GameState& state, GridPosition3 position)
{
    const auto movable = std::ranges::find_if(state.movables, [position](const GameState::Movable& candidate) {
        return candidate.fallen && !candidate.dead &&
            candidate.cell == position;
    });

    return movable != state.movables.end() ? &*movable : nullptr;
}

const GameState::Enemy* enemyAt(const GameState& state, GridPosition3 position)
{
    const auto enemy = std::ranges::find_if(
        state.enemies,
        [position](const GameState::Enemy& candidate) {
            return !candidate.fallen && !candidate.dead &&
                candidate.cell == position;
        });
    return enemy != state.enemies.end() ? &*enemy : nullptr;
}

const GameState::Enemy* fallenEnemyAt(const GameState& state, GridPosition3 position)
{
    const auto enemy = std::ranges::find_if(
        state.enemies,
        [position](const GameState::Enemy& candidate) {
            return candidate.fallen && !candidate.dead &&
                candidate.cell == position;
        });
    return enemy != state.enemies.end() ? &*enemy : nullptr;
}

bool isUnfilledWater(const Puzzle& puzzle, const GameState& state, GridPosition3 position)
{
    if (!puzzle.inBounds(position) || elevatorPlatformAt(puzzle, state, position)) {
        return false;
    }

    const auto support = puzzle.supportingTileAt(position);
    return support && tileTypeIsWater(*support) &&
        fallenMovableAt(state, position) == nullptr;
}

static bool isUnfilledStream(const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    return waterStreamDirectionAt(puzzle, cell).has_value() &&
        !elevatorPlatformAt(puzzle, state, cell) &&
        fallenMovableAt(state, cell) == nullptr &&
        !conveyorDirectionForTile(tileAt(puzzle, cell));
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
        fromPad.dead || fromPad.fallen || toPad.dead || toPad.fallen) {
        return false;
    }
    const bool fromWater = isUnfilledWater(puzzle, before, fromPad.cell);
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
    const auto movedRock = [&](std::size_t index, MoveDirection expectedDirection) {
        if (index >= after.movables.size()) return false;
        const auto& rock = before.movables[index];
        if (rock.dead || rock.fallen || after.movables[index].dead ||
            (!tileTypeIsStone(rock.type))) {
            return false;
        }
        const auto movement = directions(rock.cell, after.movables[index].cell);
        return movement && movement->second == expectedDirection;
    };
    for (std::size_t index = 0; index < before.movables.size(); ++index) {
        if (movedRock(index, padDirections->second) &&
            puzzle.movablesAreLinked(index, padIndex)) return true;
    }

    // A wake may start and spend its momentum in the same step when the pad
    // lands in a current. Its source is the skipping stone beside the old pad.
    if (fromWater && isUnfilledStream(puzzle, after, toPad.cell) &&
        !isUnfilledStream(puzzle, before, fromPad.cell)) {
        const auto wakeSource = movementTarget(
            fromPad.cell, oppositeDirection(padDirections->first));
        const auto padTravel = directionOffset(padDirections->first);
        const std::size_t count = std::min(before.movables.size(), after.movables.size());
        for (std::size_t index = 0; index < count; ++index) {
            const auto& rock = after.movables[index];
            if (!tileTypeIsSkippingStone(rock.type) || rock.dead || rock.fallen || !rock.sliding ||
                rock.cell != wakeSource || rock.cell == before.movables[index].cell) {
                continue;
            }
            const auto travel = directionOffset(*rock.sliding);
            if (travel.x * padTravel.x + travel.y * padTravel.y == 0) {
                return true;
            }
        }
    }

    // A Knight chain or a Bard shove can transmit a rock's force through
    // intervening blocks and enemies. Require every intervening unit to move.
    auto cell = movementTarget(fromPad.cell, oppositeDirection(padDirections->first));
    while (puzzle.inBounds(cell)) {
        if (const auto* movable = movableAt(before, cell)) {
            const auto index = static_cast<std::size_t>(movable - before.movables.data());
            if (movedRock(index, padDirections->first)) return true;
            if (index >= after.movables.size()) return false;
            const auto movement = directions(movable->cell, after.movables[index].cell);
            if (!movement || movement->second != padDirections->first) return false;
        } else if (const auto* enemy = enemyAt(before, cell)) {
            const auto index = static_cast<std::size_t>(enemy - before.enemies.data());
            if (index >= after.enemies.size()) return false;
            const auto movement = directions(enemy->cell, after.enemies[index].cell);
            if (!movement || movement->second != padDirections->first) return false;
        } else {
            return false;
        }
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

bool gemReceiversFilled(const Puzzle& puzzle, const GameState& state)
{
    return std::ranges::all_of(puzzle.gemReceivers(), [&](GridPosition3 cell) {
        return isGemReceiverActive(puzzle, state, cell);
    });
}

bool isPressurePlateActive(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 plate)
{
    if (puzzle.plateAt(plate) == TileType::GemReceiver) {
        return isGemReceiverActive(puzzle, state, plate);
    }
    if (tileTypeIsButton(puzzle.plateAt(plate).value_or(TileType::Air))) {
        return std::ranges::find(state.activeButtons, plate) !=
            state.activeButtons.end();
    }
    if (tileTypeIsLever(puzzle.plateAt(plate).value_or(TileType::Air))) {
        return std::ranges::find(state.activeLevers, plate) !=
            state.activeLevers.end();
    }
    return playerBlocksAt(state, plate) ||
        movableAt(state, plate) != nullptr ||
        enemyAt(state, plate) != nullptr;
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
        if (puzzle.plateAt(plate).value_or(TileType::Air) ==
                TileType::PressurePlate &&
            isPressurePlateActive(puzzle, before, plate) !=
                isPressurePlateActive(puzzle, after, plate)) {
            return true;
        }
    }
    return false;
}

std::vector<GridPosition3> activatableButtons(
    const Puzzle& puzzle, const GameState& state)
{
    std::vector<GridPosition3> buttons;
    // Puzzle order makes pulse state canonical regardless of hero vector order.
    for (const GridPosition3 cell : puzzle.pressurePlates()) {
        if (tileTypeIsButton(puzzle.plateAt(cell).value_or(TileType::Air)) &&
            playerBlocksAt(state, cell) && !isUnitLocked(puzzle, state, cell)) {
            buttons.push_back(cell);
        }
    }
    return buttons;
}

std::vector<GridPosition3> activatableLevers(
    const Puzzle& puzzle, const GameState& state)
{
    std::vector<GridPosition3> levers;
    for (const GridPosition3 cell : puzzle.pressurePlates()) {
        if (tileTypeIsLever(puzzle.plateAt(cell).value_or(TileType::Air)) &&
            playerBlocksAt(state, cell) && !isUnitLocked(puzzle, state, cell)) {
            levers.push_back(cell);
        }
    }
    return levers;
}

bool isGateOpen(
    const Puzzle& puzzle,
    const GameState& state,
    const Puzzle::Gate& gate)
{
    if (redBeamCanUnlockGate(gate) &&
        std::ranges::find(state.unlockedGates, gate.cell) != state.unlockedGates.end()) {
        return true;
    }
    // A closed gate is a solid block. Rocks and ice blocks cannot be
    // destroyed, so one standing in the cell holds the gate open until it
    // leaves. Heroes, enemies and turrets can die: the gate closes on them
    // and kills them (see applySupportChanges).
    if (const GameState::Movable* movable = movableAt(state, gate.cell);
        movable != nullptr && !tileTypeIsTurret(movable->type)) {
        return true;
    }
    // Like an indestructible stone, an extended head holds an open gate
    // apart until the actuator retracts; a closing gate cannot crush it.
    for (std::size_t i = 0; i < std::min(puzzle.pistons().size(), state.pistons.size()); ++i) {
        if (state.pistons[i].extended && pistonHeadCell(puzzle, puzzle.pistons()[i]) == gate.cell) {
            return true;
        }
    }
    const bool activated = gate.enemyGate
        ? std::ranges::none_of(state.enemies, [](const auto& enemy) {
              return !enemy.dead && !enemy.fallen;
          }) && std::ranges::none_of(state.movables, [](const auto& movable) {
              return tileTypeIsTurret(movable.type) && !movable.dead && !movable.fallen;
          })
        : !gate.pressurePlates.empty() &&
        std::ranges::all_of(
            gate.pressurePlates,
            [&](GridPosition3 plate) {
                return isPressurePlateActive(puzzle, state, plate);
            });
    return activated != gate.startOpen;
}

bool isLockPlateEnabled(
    const Puzzle& puzzle, const GameState& state, const Puzzle::LockPlate& plate)
{
    const bool pressed = !plate.pressurePlates.empty() &&
        std::ranges::all_of(plate.pressurePlates, [&](GridPosition3 cell) {
            return isPressurePlateActive(puzzle, state, cell);
        });
    return pressed != plate.startEnabled;
}

bool isUnitLocked(const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    const auto* plate = puzzle.lockPlateAt(cell);
    return plate && isLockPlateEnabled(puzzle, state, *plate);
}

bool isRotatorEngaged(
    const Puzzle& puzzle,
    const GameState& state,
    const Puzzle::Rotator& rotator)
{
    return !rotator.pressurePlates.empty() &&
        std::ranges::all_of(
            rotator.pressurePlates,
            [&](GridPosition3 plate) {
                return isPressurePlateActive(puzzle, state, plate);
            });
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
    return !minecart.pressurePlates.empty() &&
        std::ranges::all_of(
            minecart.pressurePlates,
            [&](GridPosition3 plate) {
                return isPressurePlateActive(puzzle, state, plate);
            });
}

bool isPistonEngaged(
    const Puzzle& puzzle, const GameState& state, const Puzzle::Piston& piston)
{
    return !piston.pressurePlates.empty() &&
        std::ranges::all_of(piston.pressurePlates, [&](GridPosition3 plate) {
            return isPressurePlateActive(puzzle, state, plate);
        });
}

GridPosition3 pistonHeadCell(const Puzzle& puzzle, const Puzzle::Piston& piston)
{
    const auto turns = pistonOrientationQuarterTurns(tileAt(puzzle, piston.cell)).value_or(0);
    constexpr std::array directions { MoveDirection::Up, MoveDirection::Right,
        MoveDirection::Down, MoveDirection::Left };
    return movementTarget(piston.cell, directions[turns % directions.size()]);
}

namespace {

// Per-rotator engagement, in Puzzle::rotators() order.
std::vector<char> rotatorEngagement(const Puzzle& puzzle, const GameState& state)
{
    std::vector<char> engaged(puzzle.rotators().size(), 0);
    for (std::size_t i = 0; i < engaged.size(); ++i) {
        engaged[i] = static_cast<char>(
            isRotatorEngaged(puzzle, state, puzzle.rotators()[i]));
    }
    return engaged;
}

// Which state entities a rotator activation turned.
struct RotatedOccupants {
    std::vector<std::size_t> players;
    std::vector<std::size_t> movables;
    std::vector<std::size_t> enemies;

    [[nodiscard]] bool empty() const
    {
        return players.empty() && movables.empty() && enemies.empty();
    }
};

// Turns the live occupant of every rotator whose linked plates became fully
// pressed since `engagedBefore` was sampled. A rotator is a floor tile, so at
// most one live unit stands on it; the loops below do not rely on that.
RotatedOccupants applyRotatorActivations(
    const Puzzle& puzzle,
    GameState& state,
    const std::vector<char>& engagedBefore)
{
    RotatedOccupants rotated;
    for (std::size_t r = 0; r < puzzle.rotators().size(); ++r) {
        const Puzzle::Rotator& rotator = puzzle.rotators()[r];
        if ((r < engagedBefore.size() && engagedBefore[r]) ||
            !isRotatorEngaged(puzzle, state, rotator) ||
            !puzzle.inBounds(rotator.cell)) {
            continue;
        }
        // The rotator may be covered by a mirror, so ask for the plate.
        const std::optional<int> turns = rotatorQuarterTurns(
            puzzle.plateAt(rotator.cell).value_or(TileType::Air));
        if (!turns) {
            continue;
        }
        const auto occupant = liveUnitAt(state, rotator.cell);
        if (!occupant) continue;
        const auto rotate = [&](LiveUnitAt unit) {
            rotateUnit(state, unit, *turns);
            switch (unit.kind) {
            case EntityKind::Player: rotated.players.push_back(unit.index); break;
            case EntityKind::Movable: rotated.movables.push_back(unit.index); break;
            case EntityKind::Enemy: rotated.enemies.push_back(unit.index); break;
            default: break;
            }
        };
        rotate(*occupant);
        for (const auto unit : liveUnitsAt(state, rotator.cell)) {
            if (unit.kind != occupant->kind || unit.index != occupant->index) rotate(unit);
        }
        if (occupant->kind == EntityKind::Player) {
            for (const auto rider : stackAbove(state, rotator.cell)) rotate(rider);
        }
    }
    return rotated;
}

std::vector<char> minecartEngagement(const Puzzle& puzzle, const GameState& state)
{
    std::vector<char> engaged(puzzle.minecarts().size(), 0);
    for (std::size_t i = 0; i < engaged.size(); ++i) {
        engaged[i] = static_cast<char>(
            isMinecartEngaged(puzzle, state, puzzle.minecarts()[i]));
    }
    return engaged;
}

// Which state entities elevator activations carried.
struct ElevatorRiders {
    std::vector<std::size_t> players;
    std::vector<std::size_t> movables;
    std::vector<std::size_t> enemies;
    std::vector<std::size_t> elevators;

    [[nodiscard]] bool empty() const { return elevators.empty(); }
};

// One live unit standing in `cell`, as a state index. Units never share a
// cell, so the first match is the only one.
GridPosition3 unitCell(const GameState& state, LiveUnitAt unit)
{
    switch (unit.kind) {
    case EntityKind::Player: return state.players[unit.index].cell;
    case EntityKind::Movable: return state.movables[unit.index].cell;
    case EntityKind::Enemy: return state.enemies[unit.index].cell;
    default: return {};
    }
}

std::optional<LiveUnitAt> liveUnitAt(const GameState& state, GridPosition3 cell)
{
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        if (!state.players[i].dead && state.players[i].cell == cell) {
            return LiveUnitAt { EntityKind::Player, i };
        }
    }
    for (std::size_t i = 0; i < state.movables.size(); ++i) {
        const GameState::Movable& movable = state.movables[i];
        if (!movable.fallen && !movable.dead && movable.cell == cell) {
            return LiveUnitAt { EntityKind::Movable, i };
        }
    }
    for (std::size_t i = 0; i < state.enemies.size(); ++i) {
        const GameState::Enemy& enemy = state.enemies[i];
        if (!enemy.fallen && !enemy.dead && enemy.cell == cell) {
            return LiveUnitAt { EntityKind::Enemy, i };
        }
    }
    return std::nullopt;
}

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
        if (tileTypeIsSolidBlock(liveTileAt(puzzle, state, cell))) {
            break;
        }
    }
    return std::nullopt;
}

// Anything at all in `cell`, including fallen units filling water. A cell an
// elevator moves through must hold none of it.
bool anyUnitIn(const GameState& state, GridPosition3 cell)
{
    return liveUnitAt(state, cell).has_value() ||
        fallenMovableAt(state, cell) != nullptr ||
        fallenEnemyAt(state, cell) != nullptr;
}

std::vector<LiveUnitAt> liveUnitsAt(const GameState& state, GridPosition3 cell)
{
    std::vector<LiveUnitAt> result;
    if (const auto first = liveUnitAt(state, cell)) result.push_back(*first);
    // Engineer and gem are the only permitted shared-cell pair.
    if (!result.empty() && result.front().kind == EntityKind::Player) {
        for (std::size_t i = 0; i < state.movables.size(); ++i) {
            const auto& movable = state.movables[i];
            if (!movable.dead && !movable.fallen && movable.type == TileType::Gem && movable.cell == cell) {
                result.push_back({ EntityKind::Movable, i });
            }
        }
    }
    return result;
}

std::vector<LiveUnitAt> stackAbove(const GameState& state, GridPosition3 cell)
{
    std::vector<LiveUnitAt> riders;
    for (++cell.z; ; ++cell.z) {
        const auto occupants = liveUnitsAt(state, cell);
        // A platform supports its own load even when a unit walks directly
        // underneath it. That load must stay behind when the unit leaves.
        if (occupants.empty() ||
            std::ranges::find(state.elevators, cell, &GameState::Elevator::cell) != state.elevators.end()) {
            return riders;
        }
        riders.insert(riders.end(), occupants.begin(), occupants.end());
    }
}

std::vector<LiveUnitAt> platformRiders(const GameState& state, std::size_t index)
{
    const auto& movable = state.movables[index];
    return tileTypeIsMovableObject(movable.type)
        ? stackAbove(state, movable.cell) : std::vector<LiveUnitAt> {};
}

void setUnitCell(GameState& state, LiveUnitAt unit, GridPosition3 cell)
{
    switch (unit.kind) {
    case EntityKind::Player: state.players[unit.index].cell = cell; break;
    case EntityKind::Movable: state.movables[unit.index].cell = cell; break;
    case EntityKind::Enemy: state.enemies[unit.index].cell = cell; break;
    default: break;
    }
}

void rotateUnit(GameState& state, LiveUnitAt unit, int turns)
{
    switch (unit.kind) {
    case EntityKind::Player: {
        auto& player = state.players[unit.index];
        player.quarterTurns = addQuarterTurns(player.quarterTurns, turns);
        if (player.facing) player.facing = rotateDirection(*player.facing, turns);
        break;
    }
    case EntityKind::Movable:
        state.movables[unit.index].quarterTurns = addQuarterTurns(
            state.movables[unit.index].quarterTurns, turns);
        break;
    case EntityKind::Enemy:
        state.enemies[unit.index].quarterTurns = addQuarterTurns(
            state.enemies[unit.index].quarterTurns, turns);
        break;
    default: break;
    }
}

int quarterTurnsBetween(MoveDirection from, MoveDirection to)
{
    int turns = 0;
    while (rotateDirection(from, turns) != to) ++turns;
    return turns;
}

GridPosition3 riderLanding(GridPosition3 from, GridPosition3 to, GridPosition3 rider)
{
    return { to.x, to.y, to.z + rider.z - from.z };
}

bool ridersCanMove(
    const Puzzle& puzzle, const GameState& state, const std::vector<LiveUnitAt>& riders,
    GridPosition3 from, GridPosition3 landing, int entryZ, bool teleport = false)
{
    for (const LiveUnitAt rider : riders) {
        const GridPosition3 cell = unitCell(state, rider);
        const GridPosition3 entry { landing.x, landing.y, std::max(landing.z, entryZ) + cell.z - from.z };
        if (isUnitLocked(puzzle, state, cell) ||
            (!teleport && crossesFence(puzzle, cell, entry))) {
            return false;
        }
        // Check the entry height and the entire fall for overhangs.
        for (int z = std::max(landing.z, entryZ); z >= landing.z; --z) {
            const GridPosition3 target { landing.x, landing.y, z + cell.z - from.z };
            if (!cellAllowsEntity(puzzle, state, target)) {
                return false;
            }
            if (const auto occupant = liveUnitAt(state, target)) {
                const bool inStack = std::ranges::any_of(riders, [&](LiveUnitAt other) {
                    return occupant->kind == other.kind && occupant->index == other.index;
                });
                if (!inStack && target != from) {
                    return false;
                }
            }
            if (fallenMovableAt(state, target) || fallenEnemyAt(state, target)) {
                return false;
            }
        }
    }
    return true;
}

bool platformRidersCanMove(
    const Puzzle& puzzle, const GameState& state, std::size_t index,
    GridPosition3 landing, int entryZ = -1)
{
    return ridersCanMove(puzzle, state, platformRiders(state, index),
        state.movables[index].cell, landing, entryZ);
}

// Per-gate open state, in Puzzle::gates() order.
std::vector<char> gateOpenness(const Puzzle& puzzle, const GameState& state)
{
    std::vector<char> open(puzzle.gates().size(), 0);
    for (std::size_t i = 0; i < open.size(); ++i) {
        open[i] = static_cast<char>(isGateOpen(puzzle, state, puzzle.gates()[i]));
    }
    return open;
}

// State indices of units, by kind.
struct UnitIndices {
    std::vector<std::size_t> players;
    std::vector<std::size_t> movables;
    std::vector<std::size_t> enemies;

    [[nodiscard]] bool empty() const
    {
        return players.empty() && movables.empty() && enemies.empty();
    }

    void add(LiveUnitAt unit)
    {
        std::vector<std::size_t>& into = unit.kind == EntityKind::Player
            ? players
            : unit.kind == EntityKind::Movable ? movables
                                               : enemies;
        if (std::ranges::find(into, unit.index) == into.end()) {
            into.push_back(unit.index);
        }
    }
};

struct SupportChanges {
    // Fell after a gate opened or the unit below stopped supporting it.
    UnitIndices dropped;
    // Killed by a closing gate, an excessive load, or a falling unit.
    UnitIndices crushed;

    [[nodiscard]] bool empty() const
    {
        return dropped.empty() && crushed.empty();
    }
};

// Lets one live unit fall from where it stands, as though it had just
// stepped there. Returns false when something still holds it in place.
bool dropUnit(const Puzzle& puzzle, GameState& state, LiveUnitAt unit, FallImpacts& impacts)
{
    if (isUnitLocked(puzzle, state, unitCell(state, unit))) {
        return false;
    }
    switch (unit.kind) {
    case EntityKind::Player: {
        GameState::Player& player = state.players[unit.index];
        const FallResult fall =
            playerFallTarget(puzzle, state, unit.index, player.cell);
        if (fall.supported && fall.cell == player.cell && !fall.fallen) {
            return false;
        }
        impacts.record(fall);
        player.cell = fall.cell;
        player.dead = fall.fallen || !fall.supported;
        player.drowned = fall.fallen;
        player.sliding.reset();
        return true;
    }
    case EntityKind::Movable: {
        GameState::Movable& movable = state.movables[unit.index];
        const FallResult fall =
            movableFallTarget(puzzle, state, unit.index, movable.cell);
        if (fall.supported && fall.cell == movable.cell && !fall.fallen) {
            return false;
        }
        impacts.record(fall);
        movable.cell = fall.cell;
        movable.fallen = fall.fallen;
        movable.dead = !fall.supported;
        movable.sliding.reset();
        return true;
    }
    case EntityKind::Enemy: {
        GameState::Enemy& enemy = state.enemies[unit.index];
        const FallResult fall =
            enemyFallTarget(puzzle, state, unit.index, enemy.cell);
        if (fall.supported && fall.cell == enemy.cell && !fall.fallen) {
            return false;
        }
        impacts.record(fall);
        enemy.cell = fall.cell;
        enemy.fallen = fall.fallen;
        enemy.dead = !fall.supported;
        enemy.sliding.reset();
        return true;
    }
    default:
        return false;
    }
}

// Bodies stay in their cells. Dead enemies and turrets stop blocking and
// rendering, and dead heroes stop supporting other units.
void killUnit(GameState& state, LiveUnitAt unit)
{
    switch (unit.kind) {
    case EntityKind::Player:
        state.players[unit.index].dead = true;
        state.players[unit.index].drowned = false;
        state.players[unit.index].sliding.reset();
        break;
    case EntityKind::Movable:
        state.movables[unit.index].dead = true;
        state.movables[unit.index].sliding.reset();
        break;
    case EntityKind::Enemy:
        state.enemies[unit.index].dead = true;
        state.enemies[unit.index].sliding.reset();
        break;
    default:
        break;
    }
}

void killUnitAndQueueDrop(GameState& state, LiveUnitAt unit, FallImpacts& impacts)
{
    killUnit(state, unit);
    queueUnsupportedRiders(state, unitCell(state, unit), impacts);
}

bool dropStackAbove(
    const Puzzle& puzzle, GameState& state, GridPosition3 support,
    const PressurePlateActivityTracker& plateActivity, SupportChanges& changes,
    FallImpacts& impacts)
{
    bool dropped = false;
    // Visit the original column bottom first. Higher units can land on a
    // rider that just fell, including one that now fills a water cell.
    for (++support.z; liveUnitAt(state, support); ++support.z) {
        if (elevatorPlatformAt(puzzle, state, support)) break;
        for (const auto rider : liveUnitsAt(state, support)) {
            if (dropUnit(puzzle, state, rider, impacts)) {
                plateActivity.observe(state);
                changes.dropped.add(rider);
                dropped = true;
            }
        }
    }
    return dropped;
}

void crushHeroAndDropStack(
    const Puzzle& puzzle, GameState& state, std::size_t index,
    const PressurePlateActivityTracker& plateActivity, SupportChanges& changes,
    FallImpacts& impacts)
{
    const LiveUnitAt hero { EntityKind::Player, index };
    killUnit(state, hero);
    changes.crushed.add(hero);
    plateActivity.observe(state);
    dropStackAbove(puzzle, state, unitCell(state, hero), plateActivity, changes, impacts);
}

// Resolve an overloaded hero from the top down so the falling stack can
// settle on the next support before checking the load on heroes below it.
bool crushOverloadedHero(
    const Puzzle& puzzle, GameState& state,
    const PressurePlateActivityTracker& plateActivity, SupportChanges& changes,
    FallImpacts& impacts)
{
    std::optional<std::size_t> overloaded;
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        const auto& hero = state.players[i];
        if (hero.dead ||
            (overloaded && state.players[*overloaded].cell.z >= hero.cell.z)) {
            continue;
        }
        const int capacity = heroAbilities(puzzle, state, i).pushPower;
        if (capacity == CharacterAbilities::unlimitedPush) {
            continue;
        }
        GridPosition3 cell = hero.cell;
        int load = 0;
        for (++cell.z; liveUnitAt(state, cell); ++cell.z) {
            if (elevatorPlatformAt(puzzle, state, cell)) break;
            if (++load > capacity) {
                overloaded = i;
                break;
            }
        }
    }
    if (!overloaded) {
        return false;
    }
    crushHeroAndDropStack(puzzle, state, *overloaded, plateActivity, changes, impacts);
    return true;
}

// A closed gate is a solid block and an open gate is empty space.
//
// A gate that opens drops the column of live units resting on top of it,
// bottom first so each lands on the one beneath it. `openBefore` holds each
// gate's state when it was last looked at and is brought up to date; only a
// gate that was closed then and is open now drops anything (the rotator edge
// rule), so a unit that a bard holds over an already-open gate keeps floating
// exactly as it would over any other gap.
//
// A closed gate with a live unit in its cell has just closed on it. Only
// heroes, enemies and turrets can be there (a rock or ice block holds its
// gate open, see isGateOpen), and the gate kills them.
//
// Landings and deaths can press or release further plates, so this repeats
// until nothing changes.
SupportChanges applySupportChanges(
    const Puzzle& puzzle,
    GameState& state,
    std::vector<char>& openBefore,
    const PressurePlateActivityTracker& plateActivity,
    FallImpacts& impacts)
{
    plateActivity.observe(state);
    SupportChanges changes;
    for (const GridPosition3 support : impacts.lostSupports) {
        dropStackAbove(puzzle, state, support, plateActivity, changes, impacts);
    }
    impacts.lostSupports.clear();
    const std::vector<Puzzle::Gate>& gates = puzzle.gates();
    openBefore.resize(gates.size(), 0);
    bool changed = true;
    while (changed) {
        changed = false;
        std::vector<char> openNow = gateOpenness(puzzle, state);
        for (std::size_t g = 0; g < gates.size(); ++g) {
            if (!openNow[g]) {
                if (const std::optional<LiveUnitAt> occupant =
                        liveUnitAt(state, gates[g].cell)) {
                    killUnit(state, *occupant);
                    plateActivity.observe(state);
                    changes.crushed.add(*occupant);
                    changed = true;
                }
                continue;
            }
            if (openBefore[g]) {
                continue;
            }
            changed = dropStackAbove(
                puzzle, state, gates[g].cell, plateActivity, changes, impacts) || changed;
        }
        openBefore = std::move(openNow);
        while (!impacts.victims.empty()) {
            const std::size_t victim = impacts.victims.back();
            impacts.victims.pop_back();
            if (!playerDead(state, victim)) {
                crushHeroAndDropStack(puzzle, state, victim, plateActivity, changes, impacts);
                changed = true;
            }
        }
        if (crushOverloadedHero(puzzle, state, plateActivity, changes, impacts)) {
            changed = true;
        }
        // A hero is inside terrain only by a green beam's power. When that
        // beam no longer lights the cell the terrain closes on the hero, as
        // a gate does. A death can release a plate and so move a gate that
        // was holding another beam back, which is why this is in the loop.
        for (const std::size_t lost : heroesLostInTerrain(puzzle, state)) {
            crushHeroAndDropStack(puzzle, state, lost, plateActivity, changes, impacts);
            changed = true;
        }
    }
    return changes;
}

bool besideStop(GridPosition3 hero, GridPosition3 stop)
{
    return hero.z == stop.z &&
        std::abs(int64_t { hero.x } - stop.x) + std::abs(int64_t { hero.y } - stop.y) == 1;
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

// Arriving on the plate boards the lift. Arriving beside its other stop
// calls it. Sample all arrivals before moving any platforms, so a ride
// never re-triggers that lift or calls another.
void requestElevatorsForArrival(
    const Puzzle& puzzle, const GameState& state, GridPosition3 arrival,
    std::vector<char>& requests)
{
    for (std::size_t e = 0; e < requests.size(); ++e) {
        const auto other = otherElevatorStop(puzzle, state, e);
        if (arrival == elevatorPlatformCell(puzzle, state, e) || (other && besideStop(arrival, *other))) {
            requests[e] = true;
        }
    }
}

ElevatorRiders applyElevatorActivations(
    const Puzzle& puzzle,
    GameState& state,
    const PressurePlateActivityTracker& plateActivity,
    std::vector<char> requests = {})
{
    ElevatorRiders riders;
    if (puzzle.elevators().empty() || state.elevators.size() != puzzle.elevators().size()) {
        return riders;
    }
    if (requests.empty()) {
        // Non-walking actions have no micro-steps. Reflections can add
        // copies or merge them, so compare the two boards by identity.
        requests.resize(state.elevators.size());
        for (const auto& hero : state.players) {
            if (hero.dead || std::ranges::any_of(plateActivity.before.players, [&](const auto& old) {
                    return !old.dead && old.id == hero.id && old.cell == hero.cell;
                })) continue;
            requestElevatorsForArrival(puzzle, state, hero.cell, requests);
        }
    }
    plateActivity.observe(state);
    for (std::size_t e = 0; e < puzzle.elevators().size(); ++e) {
        const Puzzle::Elevator& elevator = puzzle.elevators()[e];
        if (!requests[e] || elevator.levels.size() != elevatorStopCount) continue;
        GameState::Elevator& platform = state.elevators[e];
        const uint8_t nextPhase = elevatorNextPhase(elevatorStopCount, platform.phase);
        const int targetZ = elevator.levels[nextPhase];
        const GridPosition3 from = platform.cell;
        const int delta = targetZ - from.z;
        if (delta == 0) continue;

        // The bottom rider shares the plate cell. A gem and an Engineer
        // can travel together without adding an extra layer of headroom.
        std::vector<LiveUnitAt> stack;
        int stackHeight = 0;
        for (GridPosition3 cell = from; ; ++cell.z) {
            if (cell != from && (elevatorPlatformAt(puzzle, state, cell) ||
                    minecartPlatformAt(puzzle, state, cell))) break;
            const auto occupants = liveUnitsAt(state, cell);
            if (occupants.empty()) {
                break;
            }
            stack.insert(stack.end(), occupants.begin(), occupants.end());
            ++stackHeight;
        }

        // Cells the moving column sweeps into: above the stack going up,
        // below the platform going down.
        const int height = std::max(1, stackHeight);
        const int firstSwept = delta > 0 ? from.z + height : targetZ;
        const int lastSwept = delta > 0 ? targetZ + height - 1 : from.z - 1;
        bool blocked = std::ranges::any_of(stack, [&](LiveUnitAt unit) {
            return isUnitLocked(puzzle, state, unitCell(state, unit));
        });
        for (int z = firstSwept; z <= lastSwept && !blocked; ++z) {
            const GridPosition3 cell { from.x, from.y, z };
            blocked = !cellAllowsEntity(puzzle, state, cell) ||
                elevatorPlatformAt(puzzle, state, cell) || minecartPlatformAt(puzzle, state, cell) ||
                anyUnitIn(state, cell);
        }
        if (blocked) {
            continue;
        }

        platform.cell.z = targetZ;
        platform.phase = nextPhase;
        riders.elevators.push_back(e);
        for (const LiveUnitAt& unit : stack) {
            switch (unit.kind) {
            case EntityKind::Player:
                state.players[unit.index].cell.z += delta;
                riders.players.push_back(unit.index);
                break;
            case EntityKind::Movable:
                state.movables[unit.index].cell.z += delta;
                riders.movables.push_back(unit.index);
                break;
            case EntityKind::Enemy:
                state.enemies[unit.index].cell.z += delta;
                riders.enemies.push_back(unit.index);
                break;
            default:
                break;
            }
        }
        plateActivity.observe(state);
    }
    return riders;
}

struct MinecartRiders {
    std::vector<std::size_t> players;
    std::vector<std::size_t> movables;
    std::vector<std::size_t> enemies;
    std::vector<std::size_t> minecarts;

    [[nodiscard]] bool empty() const { return minecarts.empty(); }
};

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

MinecartRiders applyMinecartActivations(
    const Puzzle& puzzle,
    GameState& state,
    const std::vector<char>& engagedBefore,
    const PressurePlateActivityTracker& plateActivity)
{
    plateActivity.observe(state);
    MinecartRiders riders;
    if (state.minecarts.size() != puzzle.minecarts().size() ||
        puzzle.minecartRoutes().size() != puzzle.minecarts().size()) {
        return riders;
    }
    for (std::size_t m = 0; m < puzzle.minecarts().size(); ++m) {
        const Puzzle::Minecart& minecart = puzzle.minecarts()[m];
        const Puzzle::MinecartRoute& route = puzzle.minecartRoutes()[m];
        if ((m < engagedBefore.size() && engagedBefore[m]) ||
            route.stops.size() < 2 ||
            !isMinecartEngaged(puzzle, state, minecart)) {
            continue;
        }

        GameState::Minecart& platform = state.minecarts[m];
        const std::size_t fromStop = minecartStopIndex(route, platform.phase);
        const uint16_t nextPhase = minecartNextPhase(route, platform.phase);
        const std::size_t toStop = minecartStopIndex(route, nextPhase);
        const GridPosition3 from = platform.cell;
        const GridPosition3 target = route.stops[toStop];
        const std::vector<GridPosition3> sweep =
            minecartSweepCells(route, fromStop, toStop);
        if (sweep.empty() || target == from) {
            platform.phase = nextPhase;
            continue;
        }

        // New carts carry an occupant in their own rail cell. Preserve the
        // older above-cart form as well so existing authored puzzles continue
        // to work; either form may have a contiguous stack above it.
        const int firstRiderHeight = liveUnitAt(state, from) ? 0 : 1;
        std::vector<LiveUnitAt> stack;
        int stackHeight = 0;
        for (GridPosition3 cell {
                 from.x, from.y, from.z + firstRiderHeight,
             };
             cell.z <= static_cast<int>(puzzle.depth());
             ++cell.z) {
            if (elevatorPlatformAt(puzzle, state, cell)) break;
            const auto occupants = liveUnitsAt(state, cell);
            if (occupants.empty()) {
                break;
            }
            stack.insert(stack.end(), occupants.begin(), occupants.end());
            ++stackHeight;
        }

        bool blocked = std::ranges::any_of(stack, [&](LiveUnitAt unit) {
            return isUnitLocked(puzzle, state, unitCell(state, unit));
        });
        if (blocked) {
            continue;
        }
        GridPosition3 previous = from;
        for (const GridPosition3 railCell : sweep) {
            const bool cartGate = tileAt(puzzle, railCell) == TileType::MinecartGate;
            if (cartGate && std::ranges::any_of(stack, [](LiveUnitAt unit) {
                    return unit.kind == EntityKind::Movable;
                })) {
                blocked = true;
                break;
            }
            const std::optional<std::size_t> other =
                minecartPlatformAt(puzzle, state, railCell);
            if ((other && *other != m) || elevatorPlatformAt(puzzle, state, railCell) ||
                anyUnitIn(state, railCell) ||
                puzzle.hasFenceBetween(previous, railCell)) {
                blocked = true;
                break;
            }
            for (int height = firstRiderHeight;
                 height < firstRiderHeight + stackHeight;
                 ++height) {
                const GridPosition3 riderCell {
                    railCell.x, railCell.y, railCell.z + height,
                };
                const bool carriedThroughGate = cartGate && height == 0;
                if ((!carriedThroughGate &&
                        !cellAllowsEntity(puzzle, state, riderCell)) ||
                    elevatorPlatformAt(puzzle, state, riderCell) || anyUnitIn(state, riderCell) ||
                    (height > 0 && puzzle.hasFenceBetween(
                        { previous.x, previous.y, riderCell.z }, riderCell))) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) {
                break;
            }
            previous = railCell;
        }
        if (blocked) {
            continue;
        }

        const int dx = target.x - from.x;
        const int dy = target.y - from.y;
        platform.cell = target;
        platform.phase = nextPhase;
        riders.minecarts.push_back(m);
        for (const LiveUnitAt& unit : stack) {
            switch (unit.kind) {
            case EntityKind::Player:
                state.players[unit.index].cell.x += dx;
                state.players[unit.index].cell.y += dy;
                riders.players.push_back(unit.index);
                break;
            case EntityKind::Movable:
                state.movables[unit.index].cell.x += dx;
                state.movables[unit.index].cell.y += dy;
                riders.movables.push_back(unit.index);
                break;
            case EntityKind::Enemy:
                state.enemies[unit.index].cell.x += dx;
                state.enemies[unit.index].cell.y += dy;
                riders.enemies.push_back(unit.index);
                break;
            default:
                break;
            }
        }
        plateActivity.observe(state);
    }
    return riders;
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
    const GridPosition3 cell = state.movables[*support].cell;
    return GridPosition3 { cell.x, cell.y, cell.z + 1 };
}

bool isAtUnlockedEnd(const Puzzle& puzzle, const GameState& state)
{
    if (puzzle.ends().empty() || anyPlayerDead(state)) {
        return false;
    }
    // Every hero stands on an End, and every End holds a hero.
    for (const std::size_t i :
         std::views::iota(std::size_t { 0 }, state.players.size())) {
        if (!std::ranges::any_of(puzzle.ends(), [&](GridPosition3 authoredEnd) {
                return endCell(puzzle, state, authoredEnd) == playerCell(state, i);
            })) {
            return false;
        }
    }
    return std::ranges::all_of(puzzle.ends(), [&](GridPosition3 authoredEnd) {
        const auto cell = endCell(puzzle, state, authoredEnd);
        return cell && playerBlocksAt(state, *cell);
    });
}

namespace {

bool turretHasLineOfSight(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 turret,
    MoveDirection direction,
    GridPosition3 target,
    std::vector<TurretRaySegment>* segments = nullptr)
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
            return movableAt(state, cell) || playerBlocksAt(state, cell) || enemyAt(state, cell)
                ? TurretRayCell::Occupied : TurretRayCell::Open;
        },
        [&](GridPosition3 cell, MoveDirection ray) {
            return puzzle.portalCrossing(cell, directionOffset(ray));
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
    return !ally.dead && ally.cell.z == cleric.cell.z &&
        std::abs(ally.cell.x - cleric.cell.x) + std::abs(ally.cell.y - cleric.cell.y) <= 1;
}

void writeClericAttackProtection(const Puzzle& puzzle, const GameState& state,
    std::span<char> protectedPlayers)
{
    std::ranges::fill(protectedPlayers, 0);
    for (const auto& cleric : state.players) {
        if (cleric.dead || !cleric.abilities(puzzle.character()).has(CharacterAbility::ProtectionAura)) {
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
        const auto& player = state.players[playerIndex];
        bool attacked = std::ranges::any_of(state.enemies, [&](const auto& enemy) {
            return !enemy.dead && !enemy.fallen && enemy.cell.z == player.cell.z &&
                std::abs(enemy.cell.x - player.cell.x) +
                    std::abs(enemy.cell.y - player.cell.y) == 1;
        });
        if (!attacked) {
            attacked = std::ranges::any_of(state.movables, [&](const auto& turret) {
                const auto direction = turretDirection(turret);
                return !turret.dead && !turret.fallen && direction &&
                    turretHasLineOfSight(puzzle, state, turret.cell, *direction, player.cell);
            });
        }
        attackedPlayers[playerIndex] = static_cast<char>(attacked);
    }
    std::ranges::fill(protectedPlayers, 0);
    for (const auto& cleric : state.players) {
        if (cleric.dead || !cleric.abilities(puzzle.character()).has(CharacterAbility::ProtectionAura)) {
            continue;
        }
        bool active = false;
        for (std::size_t i = 0; i < state.players.size(); ++i) {
            if (attackedPlayers[i] && inClericAura(cleric, state.players[i])) {
                active = true;
                break;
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
        const std::optional<MoveDirection> aDirection =
            turretDirection(a);
        if (a.dead || a.fallen || !aDirection) {
            continue;
        }
        for (std::size_t second = first + 1;
             second < state.movables.size();
             ++second) {
            const GameState::Movable& b = state.movables[second];
            const std::optional<MoveDirection> bDirection =
                turretDirection(b);
            if (b.dead || b.fallen || !bDirection ||
                !turretHasLineOfSight(
                    puzzle, state, a.cell, *aDirection, b.cell) ||
                !turretHasLineOfSight(
                    puzzle, state, b.cell, *bDirection, a.cell)) {
                continue;
            }
            if (visitor(first, second)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

std::vector<EntityId> mutuallyFacingTurrets(const Puzzle& puzzle, const GameState& state)
{
    std::vector<EntityId> participants;
    visitMutuallyFacingTurrets(puzzle, state, [&](std::size_t first, std::size_t second) {
        for (std::size_t index : { first, second }) {
            const EntityId id = resolvedEntityId(EntityKind::Movable,
                state.movables[index].id, index);
            if (std::ranges::find(participants, id) == participants.end()) {
                participants.push_back(id);
            }
        }
        return false;
    });
    return participants;
}

bool hasPendingMotion(const Puzzle& puzzle, const GameState& state, bool includeRobots)
{
    if (visitMutuallyFacingTurrets(puzzle, state,
            [](std::size_t, std::size_t) { return true; })) {
        return true;
    }
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        if (!playerDead(state, i) &&
            !isUnitLocked(puzzle, state, playerCell(state, i)) &&
            (playerSliding(state, i) ||
                conveyorDirectionAt(puzzle, state, playerCell(state, i)))) {
            return true;
        }
    }

    return std::ranges::any_of(state.movables, [&](const GameState::Movable& movable) {
        return !movable.fallen && !movable.dead &&
            !isUnitLocked(puzzle, state, movable.cell) &&
            (movable.sliding || conveyorDirectionAt(puzzle, state, movable.cell).has_value() ||
                (includeRobots && tileTypeIsRobot(movable.type)));
    }) || std::ranges::any_of(
        state.enemies,
        [&](const GameState::Enemy& enemy) {
            return !enemy.fallen && !enemy.dead &&
                !isUnitLocked(puzzle, state, enemy.cell) &&
                (enemy.sliding ||
                    conveyorDirectionAt(puzzle, state, enemy.cell).has_value());
        });
}

namespace {

using MirrorRays = MirrorFaces;

struct MirrorHit {
    GridPosition3 cell {};
    GridPosition output {};
    GridPosition input {};
    int distance = 0;
    bool inputBlocked = false;
    bool conflict = false;
};

std::optional<MirrorRays> mirrorRays(TileType tile)
{
    return mirrorFaces(tile);
}

struct PortalRayPath {
    GridPosition3 destination {};
    std::vector<GridPosition3> cells;
    std::vector<MirrorBeamSegment> segments;
};

PortalRayPath portalRayPath(
    const Puzzle& puzzle,
    GridPosition3 origin,
    GridPosition ray,
    int distance,
    std::optional<GridPosition3> stop = std::nullopt)
{
    PortalRayPath path { .destination = origin };
    GridPosition3 segmentStart = origin;
    GridPosition startEdge {};
    for (int step = 0; step < distance; ++step) {
        auto& cell = path.destination;
        if (const auto crossing = puzzle.portalCrossing(cell, ray)) {
            path.segments.push_back({ segmentStart, cell, startEdge, ray });
            cell = crossing->exit;
            ray = crossing->direction;
            segmentStart = cell;
            startEdge = portalEdgeOffset(*puzzle.plateAt(cell));
        } else {
            cell = { cell.x + ray.x, cell.y + ray.y, cell.z };
        }
        path.cells.push_back(cell);
        if (stop && cell == *stop) {
            break;
        }
    }
    path.segments.push_back({ segmentStart, path.destination, startEdge, {} });
    return path;
}

std::optional<int> distanceAlongRay(
    const Puzzle& puzzle,
    GridPosition3 origin,
    GridPosition3 target,
    GridPosition ray)
{
    if (puzzle.portals().empty()) {
        const int dx = target.x - origin.x;
        const int dy = target.y - origin.y;
        if (origin.z == target.z && ray.x != 0 && dy == 0 && dx * ray.x > 0) {
            return std::abs(dx);
        }
        if (origin.z == target.z && ray.y != 0 && dx == 0 && dy * ray.y > 0) {
            return std::abs(dy);
        }
        return std::nullopt;
    }
    // A portal can change elevation and apparent alignment, so distance is
    // the number of physical ray steps rather than a coordinate difference.
    GridPosition3 cell = origin;
    std::vector<std::pair<GridPosition3, GridPosition>> visited;
    for (int distance = 1;; ++distance) {
        const auto key = std::pair { cell, ray };
        if (std::ranges::find(visited, key) != visited.end()) {
            return std::nullopt;
        }
        visited.push_back(key);
        if (const auto crossing = puzzle.portalCrossing(cell, ray)) {
            cell = crossing->exit;
            ray = crossing->direction;
        } else {
            cell = { cell.x + ray.x, cell.y + ray.y, cell.z };
        }
        if (!puzzle.inBounds(cell)) {
            return std::nullopt;
        }
        if (cell == target) {
            return distance;
        }
    }
}

bool entityBlocksSight(
    const GameState& state,
    GridPosition3 cell,
    std::size_t ignoredEntity)
{
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        const std::size_t entityIndex = state.movables.size() + i;
        if (ignoredEntity != entityIndex && !playerDead(state, i) &&
            playerCell(state, i) == cell) {
            return true;
        }
    }
    for (std::size_t i = 0; i < state.movables.size(); ++i) {
        if (i != ignoredEntity && !state.movables[i].fallen &&
            !state.movables[i].dead &&
            state.movables[i].cell == cell) {
            return true;
        }
    }
    for (std::size_t i = 0; i < state.enemies.size(); ++i) {
        const std::size_t entityIndex =
            state.movables.size() + state.players.size() + i;
        if (ignoredEntity != entityIndex && !state.enemies[i].fallen &&
            !state.enemies[i].dead && state.enemies[i].cell == cell) {
            return true;
        }
    }
    return false;
}

enum class MirrorInputSight : uint8_t { Clear, GeometryBlocked, UnitBlocked };

MirrorInputSight inputRaySight(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 mirror,
    GridPosition ray,
    int distance,
    std::size_t entityIndex)
{
    const PortalRayPath path = portalRayPath(puzzle, mirror, ray, distance);
    bool geometryBlocked = false;
    for (const auto cell : path.cells) {
        if (entityBlocksSight(state, cell, entityIndex)) {
            return MirrorInputSight::UnitBlocked;
        }
        geometryBlocked = geometryBlocked ||
            !cellAllowsEntity(puzzle, state, cell);
        // The ignored source may occupy an entrance before it teleports.
        const auto matchesSource = [&](const auto& units, std::size_t offset) {
            return entityIndex >= offset &&
                entityIndex - offset < units.size() &&
                units[entityIndex - offset].cell == cell;
        };
        if (matchesSource(state.movables, 0) ||
            matchesSource(state.players, state.movables.size()) ||
            matchesSource(
                state.enemies, state.movables.size() + state.players.size())) {
            break;
        }
    }
    return geometryBlocked ? MirrorInputSight::GeometryBlocked
                           : MirrorInputSight::Clear;
}

struct MirrorOutputPath {
    PortalRayPath path;
    bool blocked = false;
};

MirrorOutputPath mirrorOutputPath(
    const Puzzle& puzzle, const GameState& state, GridPosition3 origin,
    GridPosition ray, int distance, std::size_t entityIndex)
{
    MirrorOutputPath result { .path = { .destination = origin } };
    GridPosition3 segmentStart = origin;
    GridPosition startEdge {};
    for (int step = 0; step < distance; ++step) {
        auto& cell = result.path.destination;
        if (const auto crossing = puzzle.portalCrossing(cell, ray)) {
            result.path.segments.push_back({ segmentStart, cell, startEdge, ray });
            cell = crossing->exit;
            ray = crossing->direction;
            segmentStart = cell;
            startEdge = portalEdgeOffset(*puzzle.plateAt(cell));
        } else {
            cell = { cell.x + ray.x, cell.y + ray.y, cell.z };
        }
        result.path.cells.push_back(cell);
        // Only a magic mirror passes a reflection on. A plain one is in the
        // way, which entityBlocksSight finds below.
        if (const auto tile = magicMirrorTileAt(puzzle, state, cell)) {
            const auto rays = mirrorRays(*tile);
            const GridPosition incoming { -ray.x, -ray.y };
            if (incoming == rays->first || incoming == rays->second) {
                result.path.segments.push_back({ segmentStart, cell, startEdge, {} });
                ray = incoming == rays->first ? rays->second : rays->first;
                segmentStart = cell;
                startEdge = {};
                // Entering a reflector consumes a step, including the last one.
                result.blocked = result.blocked || step + 1 == distance;
                continue;
            }
            result.blocked = true;
        }
        result.blocked = result.blocked || !cellAllowsEntity(puzzle, state, cell) ||
            entityBlocksSight(state, cell, entityIndex);
    }
    result.path.segments.push_back({ segmentStart, result.path.destination, startEdge, {} });
    return result;
}

std::optional<int> firstUnitOnRay(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 mirror,
    GridPosition ray,
    int distance,
    std::size_t entityIndex)
{
    int step = 0;
    for (const auto cell : portalRayPath(puzzle, mirror, ray, distance).cells) {
        ++step;
        if (!cellAllowsEntity(puzzle, state, cell) ||
            magicMirrorTileAt(puzzle, state, cell)) {
            break;
        }
        // Ignore the source's original cell during chained reflections.
        if (entityBlocksSight(state, cell, entityIndex)) {
            return step;
        }
    }
    return std::nullopt;
}

std::vector<MirrorHit> nearestMirrors(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 entityCell,
    std::size_t entityIndex,
    const std::vector<GridPosition3>& usedMirrors,
    bool /*includeBlockedInputs*/ = false)
{
    std::vector<MirrorHit> nearest;
    int nearestDistance = 0;
    if (entityCell.z < 0 || entityCell.z >= static_cast<int>(puzzle.depth())) {
        return nearest;
    }

    const uint32_t firstLayer =
        puzzle.portals().empty() ? static_cast<uint32_t>(entityCell.z) : 0;
    const uint32_t lastLayer =
        puzzle.portals().empty() ? firstLayer + 1 : puzzle.depth() + 1;
    for (uint32_t z = firstLayer; z < lastLayer; ++z) {
        for (uint32_t y = 0; y < puzzle.height(); ++y) {
            for (uint32_t x = 0; x < puzzle.width(); ++x) {
                const GridPosition3 mirror {
                    static_cast<int>(x),
                    static_cast<int>(y),
                    static_cast<int>(z),
                };
                if (std::ranges::find(usedMirrors, mirror) !=
                    usedMirrors.end()) {
                    continue;
                }
                const std::optional<TileType> mirrorTile =
                    magicMirrorTileAt(puzzle, state, mirror);
                const std::optional<MirrorRays> rays =
                    mirrorTile ? mirrorRays(*mirrorTile) : std::nullopt;
                if (!rays) {
                    continue;
                }

                const std::array pairs {
                    std::pair { rays->first, rays->second },
                    std::pair { rays->second, rays->first },
                };
                for (const auto& [input, output] : pairs) {
                    const std::optional<int> distance =
                        distanceAlongRay(puzzle, mirror, entityCell, input);
                    if (!distance) {
                        continue;
                    }
                    const MirrorInputSight sight = inputRaySight(
                        puzzle, state, mirror, input, *distance, entityIndex);
                    if (sight != MirrorInputSight::Clear) {
                        continue;
                    }
                    const auto opposite = firstUnitOnRay(
                        puzzle, state, mirror, output, *distance, entityIndex);
                    if (opposite && *opposite < *distance) {
                        continue;
                    }
                    const MirrorHit hit { mirror, output, input, *distance,
                        sight == MirrorInputSight::GeometryBlocked,
                        opposite && *opposite == *distance };
                    if (nearest.empty() || *distance < nearestDistance) {
                        nearest.clear();
                        nearest.push_back(hit);
                        nearestDistance = *distance;
                    } else if (
                        *distance == nearestDistance &&
                        std::ranges::none_of(
                            nearest, [&](const MirrorHit& existing) {
                                return existing.cell == mirror;
                            })) {
                        nearest.push_back(hit);
                    }
                }
            }
        }
    }
    return nearest;
}

struct ReflectedPath {
    GridPosition3 cell {};
    bool reflected = false;
    std::vector<MirrorBeamSegment> beamSegments;
};

struct PendingReflectionPath {
    GridPosition3 cell {};
    std::vector<GridPosition3> usedMirrors;
    std::vector<MirrorBeamSegment> beamSegments;
};

std::optional<std::vector<ReflectedPath>> reflectedPathsForEntity(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 start,
    std::size_t entityIndex,
    bool allowBranches,
    bool includeBlockedInputs = false,
    std::vector<ReflectedPath>* attemptedPaths = nullptr,
    std::vector<ReflectedPath>* invalidPaths = nullptr)
{
    const std::size_t maximumChain =
        static_cast<std::size_t>(puzzle.width()) * puzzle.height();
    constexpr std::size_t maximumBranches = 256;
    std::vector<PendingReflectionPath> pending {
        { .cell = start },
    };
    std::vector<ReflectedPath> results;
    bool invalid = false;
    const bool collecting = attemptedPaths || invalidPaths;
    const auto appendPath = [](std::vector<ReflectedPath>* destination,
                              const PendingReflectionPath& source) {
        if (destination) {
            destination->push_back({
                .cell = source.cell,
                .reflected = !source.usedMirrors.empty(),
                .beamSegments = source.beamSegments,
            });
        }
    };

    while (!pending.empty()) {
        PendingReflectionPath path = std::move(pending.back());
        pending.pop_back();
        if (path.usedMirrors.size() >= maximumChain) {
            if (!collecting) {
                return std::nullopt;
            }
            appendPath(attemptedPaths, path);
            appendPath(invalidPaths, path);
            invalid = true;
            continue;
        }

        const std::vector<MirrorHit> hits = nearestMirrors(
            puzzle, state, path.cell, entityIndex, path.usedMirrors,
            includeBlockedInputs);
        if (hits.empty()) {
            appendPath(attemptedPaths, path);
            results.push_back({
                .cell = path.cell,
                .reflected = !path.usedMirrors.empty(),
                .beamSegments = std::move(path.beamSegments),
            });
            continue;
        }
        const bool invalidBranches = (!allowBranches && hits.size() > 1) ||
            pending.size() + results.size() + hits.size() > maximumBranches;
        if (invalidBranches && !collecting) {
            return std::nullopt;
        }

        // Preserve the board scan order for duplicated player previews.
        for (auto hit = hits.begin(); hit != hits.end(); ++hit) {
            const MirrorOutputPath traced = mirrorOutputPath(
                puzzle, state, hit->cell, hit->output, hit->distance, entityIndex);
            const bool blocked = hit->inputBlocked || hit->conflict ||
                invalidBranches || traced.blocked;
            if (blocked && !collecting) {
                return std::nullopt;
            }
            PendingReflectionPath branch = path;
            const PortalRayPath& output = traced.path;
            const GridPosition3 destination = output.destination;
            const PortalRayPath input = portalRayPath(
                puzzle, hit->cell, hit->input, hit->distance, path.cell);
            branch.usedMirrors.push_back(hit->cell);
            for (auto segment = input.segments.rbegin();
                 segment != input.segments.rend();
                 ++segment) {
                branch.beamSegments.push_back({ segment->to,
                                                segment->from,
                                                segment->toEdge,
                                                segment->fromEdge });
            }
            branch.beamSegments.insert(
                branch.beamSegments.end(),
                output.segments.begin(),
                output.segments.end());
            branch.cell = destination;
            if (blocked) {
                appendPath(attemptedPaths, branch);
                appendPath(invalidPaths, branch);
                invalid = true;
                continue;
            }
            appendPath(attemptedPaths, branch);
            results.push_back({ .cell = branch.cell, .reflected = true,
                .beamSegments = std::move(branch.beamSegments) });
        }
    }

    if (invalid) {
        return std::nullopt;
    }
    return results;
}

bool liveCellsAreUnique(const Puzzle& puzzle, const GameState& state)
{
    std::vector<GridPosition3> occupied;
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        if (playerDead(state, i)) {
            continue;
        }
        if (std::ranges::find(occupied, playerCell(state, i)) != occupied.end()) {
            return false;
        }
        occupied.push_back(playerCell(state, i));
    }
    for (const GameState::Movable& movable : state.movables) {
        if (movable.fallen || movable.dead) {
            continue;
        }
        if (std::ranges::find(occupied, movable.cell) != occupied.end()) {
            const auto hero = blockingPlayerAt(state, movable.cell);
            if (movable.type != TileType::Gem || !hero ||
                state.players[*hero].character.value_or(puzzle.character()) != CharacterType::Engineer ||
                std::ranges::count(occupied, movable.cell) != 1) {
                return false;
            }
        }
        occupied.push_back(movable.cell);
    }
    for (const GameState::Enemy& enemy : state.enemies) {
        if (enemy.fallen || enemy.dead) {
            continue;
        }
        if (std::ranges::find(occupied, enemy.cell) != occupied.end()) {
            return false;
        }
        occupied.push_back(enemy.cell);
    }
    return true;
}

} // namespace

namespace {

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
            if (!tileTypeIsLever(puzzle.plateAt(cell).value_or(TileType::Air))) {
                continue;
            }
            const bool wasOn = std::ranges::find(state.activeLevers, cell) !=
                state.activeLevers.end();
            const bool flip = std::ranges::find(levers, cell) != levers.end();
            if (wasOn != flip) {
                result.state.activeLevers.push_back(cell);
            }
        }
    }
    return result;
}

// Force Push moves across fixed terrain without treating the intervening
// cells as swept volume. The first cell that admits a movable is mandatory:
// another movable there joins the cascade, while a hero or enemy blocks it.
bool forcePushMovable(
    const Puzzle& puzzle, GameState& state, std::size_t index,
    MoveDirection direction, std::vector<std::size_t>& moved,
    std::span<const EntityId> alreadyMoved, FallImpacts& impacts,
    const PressurePlateActivityTracker& plateActivity)
{
    auto& movable = state.movables[index];
    if (movable.dead || movable.fallen || isUnitLocked(puzzle, state, movable.cell) ||
        std::ranges::find(moved, index) != moved.end() ||
        std::ranges::find(alreadyMoved, resolvedEntityId(EntityKind::Movable, movable.id, index)) != alreadyMoved.end()) return false;
    const GridPosition3 from = movable.cell;
    const auto riders = platformRiders(state, index);
    GridPosition3 target = movementTarget(from, direction);
    const auto inBoard = [&](GridPosition3 cell) {
        return cell.x >= 0 && cell.y >= 0 && cell.z >= 0 &&
            cell.x < static_cast<int>(puzzle.width()) &&
            cell.y < static_cast<int>(puzzle.height()) &&
            cell.z <= static_cast<int>(puzzle.depth());
    };
    const auto fixedAt = [&](GridPosition3 cell) {
        return !cellAllowsEntity(puzzle, state, cell) ||
            (movableAt(state, cell) && isUnitLocked(puzzle, state, cell));
    };
    while (inBoard(target) && fixedAt(target)) {
        target = movementTarget(target, direction);
    }
    if (!inBoard(target) || playerBlocksAt(state, target) || enemyAt(state, target)) return false;
    if (const auto* blocker = movableAt(state, target)) {
        const auto blockerIndex = static_cast<std::size_t>(blocker - state.movables.data());
        if (!forcePushMovable(puzzle, state, blockerIndex, direction, moved, alreadyMoved, impacts, plateActivity)) return false;
    }
    const auto fall = movableFallTarget(puzzle, state, index, target);
    if (!ridersCanMove(puzzle, state, riders, from, fall.cell, target.z, true)) return false;
    impacts.record(fall);
    movable.cell = fall.cell;
    const bool skipping = tileTypeIsSkippingStone(movable.type) && isUnfilledWater(puzzle, state, fall.cell);
    movable.fallen = fall.fallen && !skipping;
    movable.dead = !fall.supported;
    const bool fell = fall.cell.z != target.z || movable.fallen || movable.dead;
    movable.sliding = !movable.dead && (skipping ||
            (!fell && (movable.type == TileType::Ice || isIceFloor(puzzle, state, fall.cell)) &&
                canStartSlide(puzzle, state, fall.cell, direction)))
        ? std::optional(direction) : std::nullopt;
    moved.push_back(index);
    for (const auto rider : riders) {
        const auto destination = riderLanding(from, fall.cell, unitCell(state, rider));
        setUnitCell(state, rider, destination);
        switch (rider.kind) {
        case EntityKind::Player: {
            auto& player = state.players[rider.index];
            player.sliding.reset();
            const auto wardrobe = std::ranges::find(state.wardrobes, destination, &GameState::Wardrobe::cell);
            if (wardrobe != state.wardrobes.end()) {
                const auto previous = player.character.value_or(puzzle.character());
                player.character = wardrobe->character;
                wardrobe->character = previous;
            }
            break;
        }
        case EntityKind::Movable:
            state.movables[rider.index].sliding.reset();
            if (std::ranges::find(moved, rider.index) == moved.end()) moved.push_back(rider.index);
            break;
        case EntityKind::Enemy: state.enemies[rider.index].sliding.reset(); break;
        default: break;
        }
    }
    if (movable.dead) queueUnsupportedRiders(state, fall.cell, impacts);
    plateActivity.observe(state);
    return true;
}

struct ForcePushResult {
    std::vector<EntityId> movables;
    std::vector<EntityId> players;
};

ForcePushResult applyForcePushes(
    const Puzzle& puzzle, const GameState& before, GameState& after,
    FallImpacts& impacts, bool& signalChanged)
{
    ForcePushResult result;
    for (std::size_t actor = 0; actor < before.players.size(); ++actor) {
        const auto& player = before.players[actor];
        if (player.dead || !player.abilities(puzzle.character()).has(CharacterAbility::ForcePush)) continue;
        const auto direction = playerFacing(player);
        const auto* originalTarget = movableAt(before, movementTarget(player.cell, direction));
        if (!originalTarget) continue;
        const auto index = static_cast<std::size_t>(originalTarget - before.movables.data());
        // Mirrors and earlier successful casters own their already-displaced
        // targets. They cannot receive a second displacement in this action.
        if (index >= after.movables.size() || after.movables[index] != *originalTarget ||
            std::ranges::find(result.movables,
                resolvedEntityId(EntityKind::Movable, originalTarget->id, index)) != result.movables.end()) continue;
        GameState trial = after;
        std::vector<std::size_t> moved;
        FallImpacts trialImpacts;
        bool trialSignalsChanged = false;
        const PressurePlateActivityTracker tracker { puzzle, before, &trialSignalsChanged };
        if (!forcePushMovable(puzzle, trial, index, direction, moved, result.movables, trialImpacts, tracker)) continue;
        if (!liveCellsAreUnique(puzzle, trial)) continue;
        // Wait for the entire cascade so a following rock can fall into
        // the hole left by the one ahead of it.
        for (const auto movedIndex : moved) {
            const auto from = after.movables[movedIndex].cell;
            if (from != trial.movables[movedIndex].cell) {
                crumbleFloorOnDeparture(puzzle, trial, from, trialImpacts);
            }
        }
        after = std::move(trial);
        signalChanged = signalChanged || trialSignalsChanged;
        impacts.victims.insert(impacts.victims.end(), trialImpacts.victims.begin(), trialImpacts.victims.end());
        impacts.lostSupports.insert(impacts.lostSupports.end(),
            trialImpacts.lostSupports.begin(), trialImpacts.lostSupports.end());
        result.players.push_back(resolvedEntityId(EntityKind::Player, player.id, actor));
        for (const auto movedIndex : moved) {
            const auto id = resolvedEntityId(EntityKind::Movable, after.movables[movedIndex].id, movedIndex);
            if (std::ranges::find(result.movables, id) == result.movables.end()) result.movables.push_back(id);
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
        if (player.dead || !player.abilities(puzzle.character()).has(CharacterAbility::Rotator)) continue;
        if (!trace) trace = traceBeams(puzzle, before);
        for (const auto& lit : trace->cells) {
            if (lit.cell != player.cell) continue;
            const auto index = trace->segments[lit.segment].emitter;
            // A folded beam can visit a hero twice. As with Force Push, the
            // first eligible hero in player order claims a shared target.
            if (std::ranges::find(targets, index, &Target::emitter) == targets.end()) {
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
        for (const auto rider : platformRiders(after, index)) rotateUnit(after, rider, turns);
        rotated = true;
    }
    return rotated;
}

std::optional<MirrorActivationPreview> previewActivationImpl(
    const Puzzle& puzzle,
    const GameState& state,
    const GameState& signals,
    bool reflect,
    bool pulse,
    bool toggled = false,
    bool usePowerups = false)
{
    GameState after = signals;
    auto clericProtection = clericGravityProtection(puzzle, state);
    // A complete ON/OFF pulse changes collision and support during this
    // transaction even when every settled endpoint is identical.
    bool pressurePlateActivityChanged = pulse;
    const PressurePlateActivityTracker plateActivity {
        puzzle, state, &pressurePlateActivityChanged,
    };
    std::vector<MirrorEntityPreview> entities;
    std::vector<PistonChange> pistonChanges;
    bool anyReflected = false;
    const std::size_t originalPlayerCount = state.players.size();
    std::vector<std::size_t> reflectedPlayerIndices;
    std::vector<bool> movableReflected(state.movables.size(), false);
    std::vector<bool> enemyReflected(state.enemies.size(), false);
    EntityId nextEntityId = 1;
    for (const GameState::Player& player : state.players) {
        nextEntityId = std::max(nextEntityId, player.id + 1);
    }
    for (const GameState::Movable& movable : state.movables) {
        nextEntityId = std::max(nextEntityId, movable.id + 1);
    }
    for (const GameState::Enemy& enemy : state.enemies) {
        nextEntityId = std::max(nextEntityId, enemy.id + 1);
    }

    for (std::size_t sourcePlayer = 0;
         reflect && sourcePlayer < originalPlayerCount;
         ++sourcePlayer) {
        if (playerDead(state, sourcePlayer) ||
            isUnitLocked(puzzle, state, playerCell(state, sourcePlayer))) {
            continue;
        }
        const std::optional<std::vector<ReflectedPath>> reflectedPaths =
            reflectedPathsForEntity(
                puzzle,
                signals,
                playerCell(state, sourcePlayer),
                state.movables.size() + sourcePlayer,
                true);
        if (!reflectedPaths) {
            return std::nullopt;
        }
        std::size_t reflectionIndex = 0;
        for (const ReflectedPath& reflected : *reflectedPaths) {
            if (!reflected.reflected) {
                continue;
            }
            std::size_t resultPlayer = sourcePlayer;
            if (reflectionIndex == 0) {
                playerCell(after, resultPlayer) = reflected.cell;
                playerSliding(after, resultPlayer).reset();
            } else {
                const GameState::Player& source = state.players[sourcePlayer];
                after.players.push_back({
                    .id = nextEntityId++,
                    .cell = reflected.cell,
                    .character = source.character,
                    .controller = playerControllerId(state, sourcePlayer),
                    .dead = source.dead,
                    .drowned = source.drowned,
                    .sliding = std::nullopt,
                    .quarterTurns = source.quarterTurns,
                    .abilityGrants = source.abilityGrants,
                    .facing = source.facing,
                });
                resultPlayer = after.players.size() - 1;
            }
            reflectedPlayerIndices.push_back(resultPlayer);
            entities.push_back({
                .player = true,
                .playerIndex = sourcePlayer,
                .reflectionIndex = reflectionIndex,
                .resultPlayerIndex = resultPlayer,
                .start = playerCell(state, sourcePlayer),
                .destination = reflected.cell,
                .beamSegments = reflected.beamSegments,
            });
            anyReflected = true;
            ++reflectionIndex;
        }
    }

    for (std::size_t i = 0; reflect && i < state.movables.size(); ++i) {
        if (state.movables[i].fallen || state.movables[i].dead ||
            !tileTypeIsOrganic(state.movables[i].type) ||
            isUnitLocked(puzzle, state, state.movables[i].cell)) {
            continue;
        }
        const std::optional<std::vector<ReflectedPath>> reflectedPaths =
            reflectedPathsForEntity(
                puzzle, signals, state.movables[i].cell, i, false);
        if (!reflectedPaths) {
            return std::nullopt;
        }
        const ReflectedPath& reflected = reflectedPaths->front();
        if (reflected.reflected) {
            after.movables[i].cell = reflected.cell;
            after.movables[i].sliding.reset();
            movableReflected[i] = true;
            entities.push_back({
                .movableIndex = i,
                .start = state.movables[i].cell,
                .destination = reflected.cell,
                .beamSegments = reflected.beamSegments,
            });
            anyReflected = true;
        }
    }

    for (std::size_t i = 0; reflect && i < state.enemies.size(); ++i) {
        if (state.enemies[i].fallen || state.enemies[i].dead ||
            isUnitLocked(puzzle, state, state.enemies[i].cell)) {
            continue;
        }
        const std::optional<std::vector<ReflectedPath>> reflectedPaths =
            reflectedPathsForEntity(
                puzzle,
                signals,
                state.enemies[i].cell,
                state.movables.size() + state.players.size() + i,
                false);
        if (!reflectedPaths) {
            return std::nullopt;
        }
        const ReflectedPath& reflected = reflectedPaths->front();
        if (reflected.reflected) {
            after.enemies[i].cell = reflected.cell;
            after.enemies[i].sliding.reset();
            enemyReflected[i] = true;
            entities.push_back({
                .enemy = true,
                .enemyIndex = i,
                .start = state.enemies[i].cell,
                .destination = reflected.cell,
                .beamSegments = reflected.beamSegments,
            });
            anyReflected = true;
        }
    }

    // Reflections can reunite copies of one hero. Keep the first identity
    // and remap every preview before removing the redundant player records.
    // Different controller groups still collide and invalidate the swap.
    if (anyReflected) {
        std::vector<std::size_t> remapped(after.players.size());
        std::vector<GameState::Player> merged;
        for (std::size_t i = 0; i < after.players.size(); ++i) {
            const auto& player = after.players[i];
            const auto existing = std::ranges::find_if(merged, [&](const auto& candidate) {
                return !player.dead && !candidate.dead &&
                    player.cell == candidate.cell &&
                    player.character == candidate.character &&
                    player.abilityGrants == candidate.abilityGrants &&
                    player.controller != invalidEntityId &&
                    player.controller == candidate.controller;
            });
            if (existing == merged.end()) {
                remapped[i] = merged.size();
                merged.push_back(player);
            } else {
                remapped[i] = static_cast<std::size_t>(existing - merged.begin());
                existing->carriedGems.insert(existing->carriedGems.end(),
                    player.carriedGems.begin(), player.carriedGems.end());
            }
        }
        after.players = std::move(merged);
        for (auto& index : reflectedPlayerIndices) {
            index = remapped[index];
        }
        std::ranges::sort(reflectedPlayerIndices);
        const auto duplicates = std::ranges::unique(reflectedPlayerIndices);
        reflectedPlayerIndices.erase(duplicates.begin(), duplicates.end());
        for (auto& entity : entities) {
            if (entity.player) {
                entity.resultPlayerIndex = remapped[entity.resultPlayerIndex];
            }
        }
    }

    if (!liveCellsAreUnique(puzzle, after)) {
        return std::nullopt;
    }

    FallImpacts impacts;
    for (const auto& entity : entities) {
        if (entity.start != entity.destination) {
            crumbleFloorOnDeparture(puzzle, after, entity.start, impacts);
        }
    }
    for (std::size_t playerIndex : reflectedPlayerIndices) {
        const FallResult fall = playerFallTarget(
            puzzle, after, playerIndex, playerCell(after, playerIndex));
        if (!fall.supported) {
            return std::nullopt;
        }
        impacts.record(fall);
        playerCell(after, playerIndex) = fall.cell;
        playerDead(after, playerIndex) = fall.fallen;
        after.players[playerIndex].drowned = fall.fallen;
    }
    for (std::size_t i = 0; i < after.movables.size(); ++i) {
        if (!movableReflected[i]) {
            continue;
        }
        const FallResult fall = movableFallTarget(
            puzzle, after, i, after.movables[i].cell);
        if (!fall.supported) {
            return std::nullopt;
        }
        impacts.record(fall);
        after.movables[i].cell = fall.cell;
        after.movables[i].fallen = fall.fallen;
    }
    for (std::size_t i = 0; i < after.enemies.size(); ++i) {
        if (!enemyReflected[i]) {
            continue;
        }
        const FallResult fall = enemyFallTarget(
            puzzle, after, i, after.enemies[i].cell);
        if (!fall.supported) {
            return std::nullopt;
        }
        impacts.record(fall);
        after.enemies[i].cell = fall.cell;
        after.enemies[i].fallen = fall.fallen;
    }

    ForcePushResult force;
    bool rotatedEmitters = false;
    if (usePowerups) {
        force = applyForcePushes(puzzle, state, after, impacts, pressurePlateActivityChanged);
        rotatedEmitters = applyRotatorPowerups(puzzle, state, after);
    }
    (void)collectPowerups(puzzle, after);
    if ((!anyReflected && !pulse && !toggled && force.players.empty() && !rotatedEmitters) ||
        !liveCellsAreUnique(puzzle, after) || (!pulse && !toggled && after == state)) {
        return std::nullopt;
    }
    // Reflected units can open or close gates, dropping whatever rests on
    // them or crushing whatever stands in them.
    std::vector<char> gatesOpen = gateOpenness(puzzle, state);
    (void)applySupportChanges(puzzle, after, gatesOpen, plateActivity, impacts);
    GameState engagementBefore = state;
    if (pulse) {
        // Each key press is a new edge, including consecutive presses while
        // the hero remains on the same button.
        engagementBefore.activeButtons.clear();
    }
    // Reflected units can land on pressure plates or rotators exactly as a
    // step can, so linked rotators fire here too.
    (void)applyRotatorActivations(
        puzzle, after, rotatorEngagement(puzzle, engagementBefore));
    (void)applyElevatorActivations(puzzle, after, plateActivity);
    (void)applyMinecartActivations(
        puzzle, after, minecartEngagement(puzzle, engagementBefore), plateActivity);
    (void)applySupportChanges(puzzle, after, gatesOpen, plateActivity, impacts);
    if (!dropLostClericProtection(puzzle, after, clericProtection, impacts).empty()) {
        (void)applySupportChanges(puzzle, after, gatesOpen, plateActivity, impacts);
    }
    resolveEnemyAttacks(puzzle, after, impacts);
    // An attack can empty a plate, opening or closing its gates.
    (void)applySupportChanges(puzzle, after, gatesOpen, plateActivity, impacts);
    if (!dropLostClericProtection(puzzle, after, clericProtection, impacts).empty()) {
        (void)applySupportChanges(puzzle, after, gatesOpen, plateActivity, impacts);
    }
    applyPistonChanges(puzzle, state, after, &pressurePlateActivityChanged, &pistonChanges, pulse);
    (void)collectPowerups(puzzle, after);
    for (MirrorEntityPreview& entity : entities) {
        if (entity.player) {
            entity.destination = playerCell(after, entity.resultPlayerIndex);
            entity.fallen = after.players[entity.resultPlayerIndex].drowned;
        } else if (entity.enemy) {
            entity.destination = after.enemies[entity.enemyIndex].cell;
            entity.fallen = after.enemies[entity.enemyIndex].fallen;
        } else {
            entity.destination = after.movables[entity.movableIndex].cell;
            entity.fallen = after.movables[entity.movableIndex].fallen;
        }
    }
    return MirrorActivationPreview {
        .after = std::move(after),
        .entities = std::move(entities),
        .pressurePlateActivityChanged = pressurePlateActivityChanged,
        .forcePushedMovables = std::move(force.movables),
        .forcePushPlayers = std::move(force.players),
        .rotatedEmitters = rotatedEmitters,
        .pistonChanges = std::move(pistonChanges),
        .pulsedButtons = pulse ? signals.activeButtons : std::vector<GridPosition3> {},
    };
}

} // namespace

std::optional<MirrorActivationPreview> previewMirrorActivation(
    const Puzzle& puzzle, const GameState& state)
{
    return previewActivationImpl(puzzle, state, state, true, false);
}

std::optional<MirrorActivationPreview> previewActivation(
    const Puzzle& puzzle, const GameState& state)
{
    const ActivationSignals signals = activationSignals(puzzle, state);
    auto preview = previewActivationImpl(
        puzzle, state, signals.state, true, signals.pulse, signals.toggled, true);
    // Invalid reflections do not discard independent switches or powerups.
    if (!preview) {
        preview = previewActivationImpl(
            puzzle, state, signals.state, false, signals.pulse, signals.toggled, true);
    }
    return preview;
}

InvalidMirrorPreview previewInvalidMirrors(
    const Puzzle& puzzle, const GameState& state)
{
    if (anyPlayerDead(state)) {
        return {};
    }
    const ActivationSignals signals = activationSignals(puzzle, state);
    // Validate the full reflection transaction, before the independent switch
    // fallback. This also detects unsupported landings and destination clashes.
    const auto valid = previewActivationImpl(
        puzzle, state, signals.state, true, signals.pulse, signals.toggled);
    InvalidMirrorPreview result;
    std::size_t nextGhostPlayerIndex = valid
        ? valid->after.players.size() : state.players.size();
    const auto inspect = [&](const MirrorEntityPreview& source, std::size_t entityIndex,
                             bool allowBranches) {
        std::vector<ReflectedPath> attempted;
        std::vector<ReflectedPath> invalid;
        (void)reflectedPathsForEntity(puzzle, signals.state, source.start, entityIndex,
            allowBranches, true, &attempted, &invalid);
        const bool allInvalid = !valid || isUnitLocked(puzzle, state, source.start);
        for (std::size_t index = 0; index < attempted.size(); ++index) {
            const ReflectedPath& path = attempted[index];
            if (!path.reflected || (!allInvalid &&
                std::ranges::none_of(invalid, [&](const ReflectedPath& rejected) {
                    return path.cell == rejected.cell &&
                        path.beamSegments == rejected.beamSegments;
                }))) {
                continue;
            }
            MirrorEntityPreview entity = source;
            entity.reflectionIndex = index;
            entity.resultPlayerIndex = source.player ? nextGhostPlayerIndex++ : 0;
            // Keep the geometric target even when it has no support or is
            // occupied. Warning ghosts describe the attempt, never a state
            // that activation is allowed to commit.
            entity.destination = path.cell;
            entity.beamSegments = path.beamSegments;
            result.entities.push_back(std::move(entity));
        }
    };
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        if (!playerDead(state, i)) {
            inspect({ .player = true, .playerIndex = i,
                .start = playerCell(state, i) }, state.movables.size() + i, true);
        }
    }
    for (std::size_t i = 0; i < state.movables.size(); ++i) {
        const auto& movable = state.movables[i];
        if (!movable.fallen && !movable.dead &&
            tileTypeIsOrganic(movable.type)) {
            inspect({ .movableIndex = i, .start = movable.cell }, i, false);
        }
    }
    for (std::size_t i = 0; i < state.enemies.size(); ++i) {
        const auto& enemy = state.enemies[i];
        if (!enemy.fallen && !enemy.dead) {
            inspect({ .enemy = true, .enemyIndex = i, .start = enemy.cell },
                state.movables.size() + state.players.size() + i, false);
        }
    }
    for (const auto& entity : result.entities) {
        for (const auto& segment : entity.beamSegments) {
            if (segment.from == segment.to && segment.fromEdge == segment.toEdge) {
                continue;
            }
            if (std::ranges::none_of(result.beamSegments, [&](const auto& existing) {
                    return existing == segment ||
                        (existing.from == segment.to && existing.to == segment.from &&
                            existing.fromEdge == segment.toEdge &&
                            existing.toEdge == segment.fromEdge);
                })) {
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
    if (!preview) {
        return std::nullopt;
    }
    return std::move(preview->after);
}

std::optional<GameState> activateMirrors(
    const Puzzle& puzzle,
    const GameState& state)
{
    std::optional<MirrorActivationPreview> preview =
        previewMirrorActivation(puzzle, state);
    if (!preview) {
        return std::nullopt;
    }
    return std::move(preview->after);
}

std::optional<GameState> handleGem(
    const Puzzle& puzzle, const GameState& state, std::optional<EntityId> controller,
    std::vector<PistonChange>* pistonChanges)
{
    if (anyPlayerDead(state)) return std::nullopt;
    GameState after = state;
    bool changed = false;
    for (std::size_t index = 0; index < after.players.size(); ++index) {
        auto& player = after.players[index];
        if (player.dead || player.character.value_or(puzzle.character()) != CharacterType::Engineer ||
            (controller && playerControllerId(state, index) != *controller) ||
            isUnitLocked(puzzle, state, player.cell)) {
            continue;
        }
        if (const auto* underfoot = movableAt(after, player.cell)) {
            if (underfoot->type != TileType::Gem) continue;
            const auto gemIndex = static_cast<std::size_t>(underfoot - after.movables.data());
            auto& gem = after.movables[gemIndex];
            gem.id = resolvedEntityId(EntityKind::Movable, gem.id, gemIndex);
            player.carriedGems.push_back(gem.id);
            gem.dead = true;
            gem.sliding.reset();
            changed = true;
        } else if (!player.carriedGems.empty() &&
            puzzle.plateAt(player.cell) == TileType::GemReceiver &&
            !enemyAt(after, player.cell)) {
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
    auto gatesOpen = gateOpenness(puzzle, state);
    auto clericProtection = clericGravityProtection(puzzle, state);
    FallImpacts impacts;
    (void)applySupportChanges(puzzle, after, gatesOpen, plateActivity, impacts);
    (void)applyRotatorActivations(puzzle, after, rotatorEngagement(puzzle, state));
    (void)applyElevatorActivations(puzzle, after, plateActivity);
    (void)applyMinecartActivations(puzzle, after, minecartEngagement(puzzle, state), plateActivity);
    (void)applySupportChanges(puzzle, after, gatesOpen, plateActivity, impacts);
    if (!dropLostClericProtection(puzzle, after, clericProtection, impacts).empty()) {
        (void)applySupportChanges(puzzle, after, gatesOpen, plateActivity, impacts);
    }
    resolveEnemyAttacks(puzzle, after, impacts);
    (void)applySupportChanges(puzzle, after, gatesOpen, plateActivity, impacts);
    applyPistonChanges(puzzle, state, after, nullptr, pistonChanges);
    (void)collectPowerups(puzzle, after);
    return after;
}

namespace {

// Resolves one world step as repeated simultaneous one-tile micro-steps.
//
// Entities are indexed uniformly: 0..movableCount-1 are the movables and the
// last index is the player. The player deliberately resolves after the
// movables inside each pass - the same order the pre-refactor loop used -
// so mid-pass fall interactions stay byte-for-byte identical.
//
// A micro-step runs four named phases:
//   deriveIntents  - what does each entity want, given momentum, input,
//                    belts, and its movement source's remaining budget?
//   markContested  - simultaneous intents for one destination all lose;
//                    without this pre-pass, storage order would pick a winner.
//   resolveMoves   - multi-pass move resolution, so an entity blocked only
//                    by another entity that vacates its cell this micro-step
//                    still advances; direct input may push a resolved
//                    blocker. Each entity moves at most once per micro-step.
//   linkedMoves    - successful movable displacements are repeated by the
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
// Keep resolver indices stable while a living unit changes entity kind.
// Temporary slots are dead until used and are removed before publishing state.
std::size_t allocateCrystalSlots(
    GameState& state, const Puzzle& puzzle,
    std::optional<MoveDirection> input, const StepScope& scope)
{
    if (input && (std::ranges::any_of(state.players, [&](const auto& player) {
            const auto index = static_cast<std::size_t>(&player - state.players.data());
            return !player.dead &&
                player.abilities(puzzle.character()).has(CharacterAbility::Crystallize) &&
                (scope.wholeWorld() || std::ranges::find(scope.actors,
                    resolvedEntityId(EntityKind::Player, player.id, index)) != scope.actors.end());
        }) || std::ranges::any_of(state.wardrobes, [](const auto& wardrobe) {
            return baseCharacterAbilities(wardrobe.character).has(CharacterAbility::Crystallize);
        }))) {
        state.movables.resize(
            state.movables.size() + state.players.size() + state.enemies.size(),
            GameState::Movable { .dead = true });
    }
    return state.movables.size();
}

class MicroStepResolver {
public:
    MicroStepResolver(
        const Puzzle& puzzle,
        const GameState& before,
        GameState& after,
        std::optional<MoveDirection> playerInput,
        const StepRates& rates,
        const StepScope& scope,
        std::vector<TurretShot>* turretShots = nullptr,
        std::vector<PortalTransit>* portalTransits = nullptr,
        bool* pressurePlateActivityChanged = nullptr,
        std::vector<CrystalChange>* crystalChanges = nullptr,
        std::vector<PistonChange>* pistonChanges = nullptr)
        : board_(puzzle)
        , after_(after)
        , plateActivity_ { puzzle, before, pressurePlateActivityChanged }
        , playerInput_(playerInput)
        , rates_(rates)
        , deferLilyPadStreamRides_(scope.deferLilyPadStreamRides && !playerInput)
        , originalMovableCount_(after.movables.size())
        , movableCount_(allocateCrystalSlots(after, puzzle, playerInput, scope))
        , playerCount_(after.players.size())
        , enemyCount_(after.enemies.size())
        , status_(movableCount_ + playerCount_ + enemyCount_)
        , enemyMoved_(after.enemies.size(), 0)
        , enemyMovedThisMicro_(after.enemies.size(), 0)
        , movableMovedDirections_(movableCount_)
        , turretShots_(turretShots)
        , portalTransits_(portalTransits)
        , crystalChanges_(crystalChanges)
        , pistonChanges_(pistonChanges)
        , rotatorsEngagedAtStart_(rotatorEngagement(puzzle, after))
        , elevatorCalls_(puzzle.elevators().size())
        , elevatorsAnsweredThisAction_(puzzle.elevators().size())
        , minecartsEngagedAtStart_(minecartEngagement(puzzle, after))
        , pistonsExtendedThisAction_(puzzle.pistons().size())
        , gatesOpen_(gateOpenness(puzzle, after))
    {
        for (Status& status : status_) {
            status.active = scope.wholeWorld();
        }
        for (const EntityId actor : scope.actors) {
            activate(actor);
        }
        for (std::size_t i = 0; i < std::min(before.elevators.size(), after.elevators.size()); ++i) {
            if (i < elevatorsAnsweredThisAction_.size()) {
                elevatorsAnsweredThisAction_[i] = before.elevators[i] != after.elevators[i];
            }
        }
        for (std::size_t i = 0; i < playerCount_; ++i) {
            status_[entityIndexForPlayer(i)].done = playerDead(after_, i);
        }
        for (std::size_t i = 0; i < movableCount_; ++i) {
            status_[i].done = after_.movables[i].fallen ||
                after_.movables[i].dead;
        }
        for (std::size_t i = 0; i < enemyCount_; ++i) {
            status_[entityIndexForEnemy(i)].done = after_.enemies[i].fallen ||
                after_.enemies[i].dead;
        }
        clericProtection_ = clericGravityProtection(board_, after_);
        clericAttackProtection_ = clericAttackProtection(board_, after_);
    }

    void run()
    {
        turretSightlines_ = captureTurretSightlines();
        // A mutual face-off is itself an event; it does not need some unrelated
        // actor to move before both turrets fire.
        while (resolveTurretShots()) {
        }
        markDeadEntitiesDone();
        bool anyMovement = true;
        while (anyMovement) {
            const bool mayPulse = anyBardHasMovementIntent();
            GameState beforeBardPulse;
            std::vector<Status> statusesBeforeBardPulse;
            std::vector<char> enemiesBeforeBardPulse;
            if (mayPulse) {
                beforeBardPulse = after_;
                statusesBeforeBardPulse = status_;
                enemiesBeforeBardPulse = enemyMoved_;
            }
            const std::size_t transitCount =
                portalTransits_ ? portalTransits_->size() : 0;
            const std::size_t crystalCount =
                crystalChanges_ ? crystalChanges_->size() : 0;
            const std::size_t impactCount = fallImpacts_.victims.size();
            const std::size_t lostSupportCount = fallImpacts_.lostSupports.size();
            const bool pushedAllyBeforeBardPulse = playerPushedAlly_;
            deriveIntents();
            const bool hasBardPulse = std::ranges::any_of(
                status_,
                [](const Status& status) { return status.bardDriven; });
            markContested();
            anyMovement = resolveMoves();
            anyMovement = resolveLinkedMoves() || anyMovement;
            settleBlocked();
            if (mayPulse && hasBardPulse && !anyBardMovedThisMicro()) {
                if (portalTransits_) {
                    portalTransits_->resize(transitCount);
                }
                if (crystalChanges_) {
                    crystalChanges_->resize(crystalCount);
                }
                fallImpacts_.victims.resize(impactCount);
                fallImpacts_.lostSupports.resize(lostSupportCount);
                after_ = beforeBardPulse;
                status_ = statusesBeforeBardPulse;
                enemyMoved_ = enemiesBeforeBardPulse;
                playerPushedAlly_ = pushedAllyBeforeBardPulse;
                suppressBardInfluences_ = true;
                deriveIntents();
                markContested();
                anyMovement = resolveMoves();
                anyMovement = resolveLinkedMoves() || anyMovement;
                settleBlocked();
                suppressBardInfluences_ = false;
            }
            // Commit only actual departures, after any cancelled Bard pulse
            // has been replayed and before the next movement attempt.
            for (std::size_t i = 0; i < status_.size(); ++i) {
                const auto& status = status_[i];
                if (status.movedThisMicro && status.origin != cellOf(i)) {
                    crumbleFloorOnDeparture(board_, after_, status.origin, fallImpacts_);
                }
            }
            (void)collectPowerups(board_, after_);
            anyMovement = resolveSupportChanges() || anyMovement;
            (void)collectPowerups(board_, after_);
            if (anyMovement) {
                // A shove can first use the aura and then lose it to linked
                // movement before reactions sample the board.
                if (playerPushedAlly_) {
                    for (std::size_t i = 0; i < playerCount_; ++i) {
                        if (status_[entityIndexForPlayer(i)].usedProjectedClericProtection) {
                            clericProtection_[i] = true;
                        }
                    }
                }
                resolveReactions();
                // A fast hero can pass an adjacent stop before the last
                // micro-step. Retain its call until the action settles.
                if (!elevatorCalls_.empty()) {
                    for (std::size_t i = 0; i < playerCount_; ++i) {
                        if (status_[entityIndexForPlayer(i)].movedThisMicro && !playerDead(after_, i)) {
                            requestElevatorsForArrival(board_, after_, playerCell(after_, i), elevatorCalls_);
                        }
                    }
                }
            }
        }
        if (faceBlockedCopies()) {
            resolveReactions();
        }
        resolvePistonDevices();
        resolveRotators();
        resolveElevators();
        while (resolveSupportChanges()) {
            resolveReactions();
        }
        resolveMinecarts();
        while (resolveSupportChanges()) {
            resolveReactions();
        }
        resolvePistonDevices();
        // A pulse supplies input for one complete step, including movement
        // through its gates. Expiration uses normal gate crush/fall reactions.
        after_.activeButtons.clear();
        resolvePistonDevices();
        while (resolveSupportChanges()) {
            resolveReactions();
        }
        if (resolveLostClericProtection()) {
            (void)resolveSupportChanges();
            resolveReactions();
        }
        finishCrystalChanges();
        (void)collectPowerups(board_, after_);
    }

    [[nodiscard]] bool playerPushedAlly() const { return playerPushedAlly_; }

    // Device strokes have their own physical micro-step. They share the
    // ordinary atomic push path, riders, linked motion and hazard reactions,
    // but never consume a second player command or ambient movement beat.
    void resolvePistonDevices()
    {
        if (board_.pistons().empty()) return;
        if (turretSightlines_.empty()) turretSightlines_ = captureTurretSightlines();
        for (;;) {
            for (std::size_t i = 0; i < status_.size(); ++i) {
                status_[i].origin = cellOf(i);
                status_[i].movedThisMicro = false;
                status_[i].resolved = true;
            }
            std::ranges::fill(movableMovedDirections_, std::nullopt);
            std::ranges::fill(enemyMovedThisMicro_, 0);
            if (!resolvePistons()) break;
            (void)resolveLinkedMoves();
            for (std::size_t i = 0; i < status_.size(); ++i) {
                if (status_[i].movedThisMicro && status_[i].origin != cellOf(i)) {
                    crumbleFloorOnDeparture(board_, after_, status_[i].origin, fallImpacts_);
                }
            }
            (void)collectPowerups(board_, after_);
            (void)resolveSupportChanges();
            resolveReactions();
            while (resolveSupportChanges()) resolveReactions();
            resolveRotators();
            rotatorsEngagedAtStart_ = rotatorEngagement(board_, after_);
            if (!elevatorCalls_.empty()) {
                for (std::size_t i = 0; i < playerCount_; ++i) {
                    if (status_[entityIndexForPlayer(i)].movedThisMicro && !playerDead(after_, i)) {
                        requestElevatorsForArrival(board_, after_, playerCell(after_, i), elevatorCalls_);
                    }
                }
                resolveElevators();
            }
            resolveMinecarts();
            minecartsEngagedAtStart_ = minecartEngagement(board_, after_);
            while (resolveSupportChanges()) resolveReactions();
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
        for (auto& status : status_) {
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
        resolveElevators();
        while (resolveSupportChanges()) resolveReactions();
        resolveMinecarts();
        minecartsEngagedAtStart_ = minecartEngagement(board_, after_);
        while (resolveSupportChanges()) resolveReactions();
        resolvePistonDevices();
        (void)collectPowerups(board_, after_);
    }

private:
    // Rocks, ice, turrets, and enemies all participate in forced movement.
    // The storage stays separate because enemies retain attack/death state.
    struct ChainEntity {
        bool movable = false;
        std::size_t index = 0;
    };

    struct Status {
        // Persistent across micro-steps: movement budget consumed and
        // whether this entity's movement source is finished for the step.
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
        // Re-derived every micro-step.
        GridPosition3 origin {};
        std::optional<MoveDirection> intent;
        std::optional<GridPosition3> target;
        bool contested = false;
        bool resolved = false;
        bool movedThisMicro = false;
        bool turnedTurretThisMicro = false;
        bool inputDriven = false; // player only
        int stepDistance = 1;
        std::optional<HeroMovementTarget> beamJump;
        bool beamJumpOccupied = false;
        bool usedProjectedClericProtection = false;
        bool crystallized = false;
        EntityId crystalRestorer = invalidEntityId;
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
        std::optional<ChainEntity> witchSwapTarget;
    };

    void finishCrystalChanges()
    {
        if (originalMovableCount_ == movableCount_) {
            return;
        }
        std::size_t index = 0;
        std::erase_if(after_.players, [&](const auto&) {
            return status_[entityIndexForPlayer(index++)].crystallized;
        });
        index = 0;
        std::erase_if(after_.enemies, [&](const auto&) {
            return status_[entityIndexForEnemy(index++)].crystallized;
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
            const auto crystal = after_.movables[i];
            const auto& origin = *crystal.crystalOrigin;
            after_.movables.erase(after_.movables.begin() + static_cast<std::ptrdiff_t>(i));
            if (origin.character) {
                auto& player = after_.players.emplace_back(GameState::Player {
                    .id = crystal.id,
                    .cell = crystal.cell,
                    .character = origin.character,
                    .controller = origin.controller,
                    .quarterTurns = origin.quarterTurns,
                    .abilityGrants = origin.abilityGrants,
                    .facing = origin.facing,
                    .carriedGems = origin.carriedGems,
                });
                const auto fall = playerFallTarget(
                    board_, after_, after_.players.size() - 1, crystal.cell);
                fallImpacts_.record(fall);
                player.cell = fall.cell;
                player.dead = fall.fallen || !fall.supported;
                player.drowned = fall.fallen;
            } else {
                auto& enemy = after_.enemies.emplace_back(GameState::Enemy {
                    .id = crystal.id,
                    .cell = crystal.cell,
                    .quarterTurns = origin.quarterTurns,
                });
                const auto fall = enemyFallTarget(
                    board_, after_, after_.enemies.size() - 1, crystal.cell);
                fallImpacts_.record(fall);
                enemy.cell = fall.cell;
                enemy.fallen = fall.fallen;
                enemy.dead = !fall.supported;
            }
            if (crystalChanges_) {
                crystalChanges_->push_back({ status_[i].crystalRestorer, crystal.cell });
            }
            plateActivity_.observe(after_);
            restored = true;
        }
        if (restored) {
            (void)applySupportChanges(board_, after_, gatesOpen_, plateActivity_, fallImpacts_);
        }
    }

    bool crystallize(std::size_t actor, LiveUnitAt victim, GridPosition3 cell)
    {
        auto& victimStatus = status_[entityIndexForUnit(victim)];
        if (!victimStatus.resolved) {
            return false;
        }
        const bool hero = victim.kind == EntityKind::Player;
        const std::size_t rockIndex = originalMovableCount_ + victim.index +
            (hero ? 0 : playerCount_);
        auto& rock = after_.movables[rockIndex];
        rock = { .type = TileType::Crystal, .cell = cell };
        if (hero) {
            auto& player = after_.players[victim.index];
            rock.id = resolvedEntityId(victim.kind, player.id, victim.index);
            rock.crystalOrigin = GameState::CrystalOrigin {
                .character = player.character.value_or(board_.character()),
                .controller = player.controller,
                .abilityGrants = player.abilityGrants,
                .quarterTurns = player.quarterTurns,
                .facing = player.facing,
                .carriedGems = player.carriedGems,
            };
            if (player.character.value_or(board_.character()) == CharacterType::Ranger) {
                rock.type = TileType::SkippingCrystal;
            }
            player.dead = true;
            player.sliding.reset();
        } else {
            auto& enemy = after_.enemies[victim.index];
            rock.id = resolvedEntityId(victim.kind, enemy.id, victim.index);
            rock.crystalOrigin = GameState::CrystalOrigin { .quarterTurns = enemy.quarterTurns };
            enemy.dead = true;
            enemy.sliding.reset();
        }
        victimStatus.crystallized = true;
        victimStatus.done = true;
        const auto fall = movableFallTarget(board_, after_, rockIndex, cell);
        fallImpacts_.record(fall);
        rock.cell = fall.cell;
        rock.fallen = fall.fallen;
        rock.dead = !fall.supported;
        status_[rockIndex].active = true;
        status_[rockIndex].done = rock.dead || rock.fallen;
        status_[rockIndex].resolved = true;
        status_[actor].done = true;
        status_[actor].resolved = true;
        turnPlayerInPlace(playerIndexForEntity(actor), *status_[actor].intent);
        if (crystalChanges_) {
            const auto index = playerIndexForEntity(actor);
            crystalChanges_->push_back({
                resolvedEntityId(EntityKind::Player, after_.players[index].id, index), cell,
            });
        }
        plateActivity_.observe(after_);
        return true;
    }

    // Brings one entity into the causal closure, by the id the rest of the
    // engine knows it by. Unmatched ids are ignored rather than rejected: a
    // caller may name an entity a previous action has already removed from the
    // world, and that is not an error, it is just nothing left to move.
    void activate(EntityId actor)
    {
        if (actor == invalidEntityId) {
            return;
        }
        for (std::size_t i = 0; i < movableCount_; ++i) {
            if (resolvedEntityId(
                    EntityKind::Movable, after_.movables[i].id, i) == actor) {
                status_[i].active = true;
                return;
            }
        }
        for (std::size_t i = 0; i < playerCount_; ++i) {
            if (resolvedEntityId(
                    EntityKind::Player, after_.players[i].id, i) == actor) {
                status_[entityIndexForPlayer(i)].active = true;
                return;
            }
        }
        for (std::size_t i = 0; i < enemyCount_; ++i) {
            if (resolvedEntityId(
                    EntityKind::Enemy, after_.enemies[i].id, i) == actor) {
                status_[entityIndexForEnemy(i)].active = true;
                return;
            }
        }
    }

    [[nodiscard]] std::size_t entityIndexForPlayer(
        std::size_t playerIndex) const
    {
        return movableCount_ + playerIndex;
    }
    [[nodiscard]] bool isPlayer(std::size_t index) const
    {
        return index >= movableCount_ &&
            index < movableCount_ + playerCount_;
    }
    [[nodiscard]] std::size_t entityIndexForEnemy(
        std::size_t enemyIndex) const
    {
        return movableCount_ + playerCount_ + enemyIndex;
    }
    [[nodiscard]] bool isEnemy(std::size_t index) const
    {
        return index >= movableCount_ + playerCount_;
    }
    [[nodiscard]] std::size_t playerIndexForEntity(std::size_t index) const
    {
        return index - movableCount_;
    }
    [[nodiscard]] std::size_t enemyIndexForEntity(std::size_t index) const
    {
        return index - movableCount_ - playerCount_;
    }

    [[nodiscard]] GridPosition3 movementDestination(
        GridPosition3 origin,
        MoveDirection direction,
        int stepDistance = 1) const
    {
        const auto crossing =
            board_.portalCrossing(origin, directionOffset(direction));
        return crossing ? crossing->exit : movementTarget(origin, direction, stepDistance);
    }

    // Pushed and linked units have no intent of their own to validate.
    // They need a clear edge, or an empty exit if a portal takes them.
    [[nodiscard]] bool displacementEdgeClear(
        GridPosition3 from,
        MoveDirection direction,
        const GameState& state) const
    {
        const auto crossing =
            board_.portalCrossing(from, directionOffset(direction));
        if (!crossing) {
            return !board_.hasFenceBetween(from, movementTarget(from, direction));
        }
        return !movableAt(state, crossing->exit) &&
            !playerBlocksAt(state, crossing->exit) &&
            !enemyAt(state, crossing->exit);
    }

    [[nodiscard]] MoveDirection outgoingDirection(
        GridPosition3 from,
        MoveDirection direction) const
    {
        const auto crossing =
            board_.portalCrossing(from, directionOffset(direction));
        return crossing ? rotateDirection(direction, crossing->quarterTurns)
                        : direction;
    }

    [[nodiscard]] bool occupied(GridPosition3 cell) const
    {
        return movableAt(after_, cell) || playerBlocksAt(after_, cell) ||
            enemyAt(after_, cell);
    }

    [[nodiscard]] bool occupiedForPlayer(GridPosition3 cell, std::size_t index) const
    {
        return movableBlockingPlayerAt(board_, after_, cell, index) ||
            playerBlocksAt(after_, cell) || enemyAt(after_, cell);
    }

    [[nodiscard]] GridPosition3 transportedLanding(
        GridPosition3 from,
        MoveDirection direction,
        GridPosition3 target) const
    {
        const auto crossing =
            board_.portalCrossing(from, directionOffset(direction));
        if (crossing && target == movementTarget(from, direction)) {
            return crossing->exit;
        }
        return target;
    }

    void recordPortalTransit(
        EntityKind kind,
        EntityId id,
        std::size_t index,
        GridPosition3 from,
        MoveDirection direction,
        GridPosition3 to)
    {
        const auto crossing =
            board_.portalCrossing(from, directionOffset(direction));
        if (portalTransits_ && crossing && crossing->exit == to) {
            portalTransits_->push_back({
                .target = { kind, resolvedEntityId(kind, id, index) },
                .from = from,
                .entrance = from,
                .exit = crossing->exit,
                .direction = rotateDirection(direction, crossing->quarterTurns),
                .entryDirection = direction,
            });
        }
    }

    [[nodiscard]] bool portalCarriesMomentum(
        GridPosition3 origin,
        MoveDirection direction,
        const std::optional<MoveDirection>& sliding,
        int stepDistance = 1) const
    {
        return (board_.portalCrossing(origin, directionOffset(direction)) ||
                board_.portalCrossing(
                    movementTarget(origin, direction, stepDistance),
                    directionOffset(direction))) &&
            (sliding.has_value() ||
             conveyorDirectionAt(board_, after_, origin).has_value());
    }

    [[nodiscard]] std::optional<MoveDirection>& slidingOf(std::size_t index)
    {
        if (isPlayer(index)) {
            return playerSliding(after_, playerIndexForEntity(index));
        }
        if (isEnemy(index)) {
            return after_.enemies[enemyIndexForEntity(index)].sliding;
        }
        return after_.movables[index].sliding;
    }

    [[nodiscard]] GridPosition3 cellOf(std::size_t index) const
    {
        if (isPlayer(index)) {
            return playerCell(after_, playerIndexForEntity(index));
        }
        if (isEnemy(index)) {
            return after_.enemies[enemyIndexForEntity(index)].cell;
        }
        return after_.movables[index].cell;
    }

    [[nodiscard]] std::optional<ChainEntity> visibleMovableForWitch(
        std::size_t playerIndex,
        MoveDirection direction,
        int stepDistance) const
    {
        GridPosition3 current = playerCell(after_, playerIndex);
        RayBounds bounds(board_);
        bounds.include(current);
        for (const auto& movable : after_.movables) {
            if (!movable.dead && !movable.fallen) bounds.include(movable.cell);
        }
        for (const auto& enemy : after_.enemies) {
            if (!enemy.dead && !enemy.fallen) bounds.include(enemy.cell);
        }
        std::vector<std::pair<GridPosition3, MoveDirection>> visited;
        const auto inspect =
            [&](GridPosition3 cell) -> std::optional<ChainEntity> {
            if (const auto* movable = movableAt(after_, cell)) {
                return ChainEntity { .movable = true,
                                     .index = static_cast<std::size_t>(
                                         movable - after_.movables.data()) };
            }
            if (const auto* enemy = enemyAt(after_, cell)) {
                return ChainEntity { .movable = false,
                                     .index = static_cast<std::size_t>(
                                         enemy - after_.enemies.data()) };
            }
            return std::nullopt;
        };
        while (true) {
            const auto key = std::pair { current, direction };
            if (std::ranges::find(visited, key) != visited.end()) {
                return std::nullopt;
            }
            visited.push_back(key);
            if (const auto crossing = board_.portalCrossing(
                    current, directionOffset(direction))) {
                current = crossing->exit;
                direction = rotateDirection(direction, crossing->quarterTurns);
            } else {
                current = movementTarget(current, direction, stepDistance);
            }
            if (!bounds.contains(current) || !cellAllowsEntity(board_, after_, current)) {
                return std::nullopt;
            }
            if (const auto entity = inspect(current)) {
                return entity;
            }
            if (playerBlocksAt(after_, current, playerIndex)) {
                return std::nullopt;
            }
        }
    }

    [[nodiscard]] std::optional<GridPosition3> lilyPadBoardTarget(
        std::size_t playerIndex, MoveDirection direction, int stepDistance) const
    {
        const GridPosition3 from = playerCell(after_, playerIndex);
        // Boarding is a local shore step. An occupied portal exit retains
        // the ordinary portal collision rules.
        if (board_.portalCrossing(from, directionOffset(direction))) {
            return std::nullopt;
        }
        const GridPosition3 adjacent = movementTarget(from, direction, stepDistance);
        const auto* pad = movableAt(after_, adjacent);
        const auto support = board_.supportingTileAt(adjacent);
        if (pad == nullptr || pad->type != TileType::LilyPad ||
            elevatorPlatformAt(board_, after_, adjacent) ||
            !support || !tileTypeIsWater(*support)) {
            return std::nullopt;
        }
        const GridPosition3 top { adjacent.x, adjacent.y, adjacent.z + 1 };
        if (!cellAllowsEntity(board_, after_, top) ||
            movableAt(after_, top) || fallenMovableAt(after_, top) ||
            enemyAt(after_, top) || fallenEnemyAt(after_, top) ||
            playerBlocksAt(after_, top)) {
            return std::nullopt;
        }
        return top;
    }

    struct PlayerMovementIntent {
        MoveDirection direction = MoveDirection::Up;
        int budget = 0;
        bool inputDriven = false;
    };

    [[nodiscard]] std::optional<PlayerMovementIntent> movementIntentForPlayer(
        std::size_t playerIndex) const
    {
        const Status& status = status_[entityIndexForPlayer(playerIndex)];
        if (status.done || !status.active || playerDead(after_, playerIndex) ||
            isUnitLocked(board_, after_, playerCell(after_, playerIndex))) {
            return std::nullopt;
        }
        if (playerSliding(after_, playerIndex)) {
            if (status.consumed < rates_.slide) {
                return PlayerMovementIntent {
                    .direction = *playerSliding(after_, playerIndex),
                    .budget = rates_.slide,
                };
            }
            return std::nullopt;
        }
        if (playerInput_) {
            if (status.consumed < rates_.playerMove) {
                return PlayerMovementIntent {
                    .direction = status.inputDirection.value_or(*playerInput_),
                    .budget = rates_.playerMove,
                    .inputDriven = true,
                };
            }
            return std::nullopt;
        }
        if (const std::optional<MoveDirection> belt =
                conveyorDirectionAt(board_, after_, playerCell(after_, playerIndex))) {
            if (status.consumed < rates_.conveyor) {
                return PlayerMovementIntent {
                    .direction = *belt,
                    .budget = rates_.conveyor,
                };
            }
        }
        return std::nullopt;
    }

    void addBardInfluence(
        std::size_t entityIndex,
        MoveDirection direction,
        int budget)
    {
        Status& status = status_[entityIndex];
        if (status.done) {
            return;
        }
        status.active = true;
        if (status.bardDirection && *status.bardDirection != direction) {
            status.bardDirectionContested = true;
            return;
        }
        status.bardDirection = direction;
        status.bardMoveBudget = std::max(status.bardMoveBudget, budget);
    }

    void deriveBardInfluences()
    {
        if (suppressBardInfluences_) {
            return;
        }
        for (std::size_t playerIndex = 0;
             playerIndex < playerCount_;
             ++playerIndex) {
            if (!after_.players[playerIndex].abilities(board_.character()).has(CharacterAbility::MovementAura)) {
                continue;
            }
            const std::optional<PlayerMovementIntent> bardIntent =
                movementIntentForPlayer(playerIndex);
            if (!bardIntent) {
                continue;
            }

            const GridPosition3 bardCell = playerCell(after_, playerIndex);
            auto inAura = [&](GridPosition3 cell) {
                return std::abs(cell.x - bardCell.x) <= 2 &&
                    std::abs(cell.y - bardCell.y) <= 2 &&
                    std::abs(cell.z - bardCell.z) <= 1;
            };
            for (std::size_t i = 0; i < movableCount_; ++i) {
                if (!after_.movables[i].fallen &&
                    !after_.movables[i].dead &&
                    inAura(after_.movables[i].cell)) {
                    addBardInfluence(
                        i, bardIntent->direction, bardIntent->budget);
                }
            }
            for (std::size_t i = 0; i < enemyCount_; ++i) {
                if (!after_.enemies[i].fallen && !after_.enemies[i].dead &&
                    inAura(after_.enemies[i].cell)) {
                    addBardInfluence(
                        entityIndexForEnemy(i),
                        bardIntent->direction,
                        bardIntent->budget);
                }
            }
        }
    }

    [[nodiscard]] bool anyBardMovedThisMicro() const
    {
        for (std::size_t playerIndex = 0;
             playerIndex < playerCount_;
             ++playerIndex) {
            if (after_.players[playerIndex].abilities(board_.character()).has(CharacterAbility::MovementAura) &&
                status_[entityIndexForPlayer(playerIndex)].movedThisMicro) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool anyBardHasMovementIntent() const
    {
        for (std::size_t playerIndex = 0;
             playerIndex < playerCount_;
             ++playerIndex) {
            if (after_.players[playerIndex].abilities(board_.character()).has(CharacterAbility::MovementAura) &&
                movementIntentForPlayer(playerIndex)) {
                return true;
            }
        }
        return false;
    }

    // A hero may start beside an absent lift. Call it before walking
    // into the gap, but allow ordinary pushes to clear an occupied shaft.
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
        std::fill(
            enemyMovedThisMicro_.begin(),
            enemyMovedThisMicro_.end(),
            0);
        for (std::size_t i = 0; i < status_.size(); ++i) {
            Status& status = status_[i];
            status.origin = cellOf(i);
            status.intent.reset();
            status.target.reset();
            status.contested = false;
            status.resolved = false;
            status.movedThisMicro = false;
            status.turnedTurretThisMicro = false;
            status.inputDriven = false;
            status.stepDistance = 1;
            status.beamJump.reset();
            status.beamJumpOccupied = false;
            status.usedProjectedClericProtection = false;
            status.bardDirection.reset();
            status.bardMoveBudget = 0;
            status.bardDirectionContested = false;
            status.bardDriven = false;
            status.robotDriven = false;
            status.witchSwapTarget.reset();
        }
        std::fill(
            movableMovedDirections_.begin(),
            movableMovedDirections_.end(),
            std::nullopt);

        deriveBardInfluences();

        for (std::size_t i = 0; i < status_.size(); ++i) {
            Status& status = status_[i];

            // Out of scope means scenery: still an obstacle to everyone else,
            // but it wants nothing and will not be written.
            if (status.done || status.interceptedByStream || !status.active) {
                continue;
            }
            if (isUnitLocked(board_, after_, cellOf(i))) {
                slidingOf(i).reset();
                continue;
            }
            if (isPlayer(i)) {
                const std::size_t playerIndex = playerIndexForEntity(i);
                if (const std::optional<PlayerMovementIntent> movement =
                        movementIntentForPlayer(playerIndex)) {
                    status.intent = movement->direction;
                    status.inputDriven = movement->inputDriven;
                    status.stepDistance = heroStepDistance(board_, after_, playerIndex);
                }
            } else if (isEnemy(i)) {
                const std::size_t enemyIndex = enemyIndexForEntity(i);
                if (after_.enemies[enemyIndex].fallen ||
                    after_.enemies[enemyIndex].dead) {
                    continue;
                }
                if (status.bardDirection &&
                    !status.bardDirectionContested &&
                    status.consumed < status.bardMoveBudget) {
                    status.intent = status.bardDirection;
                    status.bardDriven = true;
                } else if (after_.enemies[enemyIndex].sliding) {
                    if (status.consumed < rates_.slide) {
                        status.intent = after_.enemies[enemyIndex].sliding;
                    }
                } else if (const std::optional<MoveDirection> belt =
                               conveyorDirectionAt(
                                   board_, after_, after_.enemies[enemyIndex].cell)) {
                    if (status.consumed < rates_.conveyor) {
                        status.intent = belt;
                    }
                }
            } else {
                if (after_.movables[i].fallen || after_.movables[i].dead) {
                    continue;
                }
                if (after_.movables[i].type == TileType::LilyPad &&
                    after_.movables[i].sliding && floatingPadStreamAt(cellOf(i))) {
                    // Older saves could keep an impulse on a current tile.
                    after_.movables[i].sliding.reset();
                    status.interceptedByStream = true;
                    continue;
                }
                if (status.bardDirection &&
                    !status.bardDirectionContested &&
                    status.consumed < status.bardMoveBudget) {
                    status.intent = status.bardDirection;
                    status.bardDriven = true;
                } else if (after_.movables[i].sliding) {
                    if (status.consumed < rates_.slide) {
                        status.intent = after_.movables[i].sliding;
                    }
                } else if (const std::optional<MoveDirection> belt =
                               conveyorDirectionAt(board_, after_, after_.movables[i].cell)) {
                    if (status.consumed < rates_.conveyor &&
                        !(deferLilyPadStreamRides_ &&
                            after_.movables[i].type == TileType::LilyPad &&
                            floatingPadStreamAt(cellOf(i)))) {
                        status.intent = belt;
                    }
                } else if (const auto patrol = robotDirection(after_.movables[i]);
                           patrol && status.consumed < rates_.robot) {
                    status.intent = patrol;
                    status.robotDriven = true;
                }
            }

            if (status.intent) {
                status.target = movementDestination(
                    cellOf(i), *status.intent, status.stepDistance);
                if (isPlayer(i) && status.inputDriven) {
                    const std::size_t playerIndex =
                        playerIndexForEntity(i);
                    const auto attempted = heroMovementTarget(
                        board_, after_, playerIndex, *status.intent);
                    status.target = attempted.cell;
                    if (attempted.teleportBeam) {
                        status.beamJump = attempted;
                        // A teleport needs a destination that was empty when
                        // attempted, even if its occupant will move this step.
                        status.beamJumpOccupied = occupiedForPlayer(attempted.cell, playerIndex);
                        // Already at this endpoint is no movement intent;
                        // it must not contest another hero's valid shove.
                        if (attempted.cell == cellOf(i)) {
                            status.intent.reset();
                            status.target.reset();
                            status.done = true;
                        }
                        continue;
                    }
                    const auto boarding = lilyPadBoardTarget(
                        playerIndex, *status.intent, status.stepDistance);
                    if (boarding) {
                        status.target = boarding;
                    } else if (after_.players[playerIndex].abilities(board_.character()).has(CharacterAbility::Swap)) {
                        status.witchSwapTarget = visibleMovableForWitch(
                            playerIndex, *status.intent, status.stepDistance);
                    }
                    if (status.witchSwapTarget) {
                        const ChainEntity swap = *status.witchSwapTarget;
                        status.target = swap.movable
                            ? after_.movables[swap.index].cell
                            : after_.enemies[swap.index].cell;
                    } else if (!boarding) {
                        status.target =
                            playerLadderClimbTarget(
                                board_,
                                after_,
                                playerIndex,
                                *status.intent,
                                status.stepDistance)
                                .value_or(*status.target);
                    }
                }
                // Do not contest a destination across a blocked edge. Keep
                // the intent so settleBlocked can stop slides and turn robots.
                // Beam jumps already continued above. Swaps and portals also
                // transport units without walking across the intervening edge.
                if (!status.witchSwapTarget &&
                    fenceBlocksStep(board_, after_, cellOf(i), *status.target, isPlayer(i)) &&
                    !board_.portalCrossing(cellOf(i), directionOffset(*status.intent))) {
                    status.target.reset();
                }
                if (status.target && isPlayer(i) && !status.witchSwapTarget &&
                    !elevatorCalls_.empty() && besideStop(cellOf(i), *status.target) &&
                    !board_.portalCrossing(cellOf(i), directionOffset(*status.intent)) &&
                    callMissingElevator(*status.target)) {
                    status.target.reset();
                    status.done = true;
                }
            }
        }
    }

    void markContested()
    {
        for (std::size_t i = 0; i < status_.size(); ++i) {
            if (!status_[i].target) {
                continue;
            }
            for (std::size_t j = i + 1; j < status_.size(); ++j) {
                if (status_[j].target &&
                    *status_[i].target == *status_[j].target) {
                    if (status_[i].bardDriven != status_[j].bardDriven) {
                        Status& follower = status_[i].bardDriven
                            ? status_[i]
                            : status_[j];
                        follower.contested = true;
                    } else {
                        status_[i].contested = true;
                        status_[j].contested = true;
                    }
                }
            }
        }
    }

    // Cancels slide momentum and finishes the entity's step: the treatment
    // for contested destinations and statically impossible moves.
    void cancelAndFinish(std::size_t index, bool onlyWhenSliding)
    {
        if (slidingOf(index)) {
            // A skipping stone loses its support when its forward travel is
            // stopped. Fallen stones fill water exactly like ordinary rocks.
            if (index < movableCount_ &&
                tileTypeIsSkippingStone(after_.movables[index].type) &&
                isUnfilledWater(board_, after_, cellOf(index))) {
                after_.movables[index].fallen = true;
            }
            slidingOf(index) = std::nullopt;
            status_[index].done = true;
        } else if (!onlyWhenSliding) {
            status_[index].done = true;
        }
    }

    [[nodiscard]] bool canDisplaceThisMicro(std::size_t index) const
    {
        return !status_[index].movedThisMicro && !status_[index].interceptedByStream &&
            !(deferLilyPadStreamRides_ && index < movableCount_ &&
                after_.movables[index].type == TileType::LilyPad &&
                floatingPadStreamAt(cellOf(index)));
    }

    [[nodiscard]] bool floatingPadStreamAt(GridPosition3 cell) const
    {
        return isUnfilledStream(board_, after_, cell);
    }

    [[nodiscard]] std::optional<std::size_t> roundRockPadAt(
        std::size_t index, GridPosition3 target) const
    {
        if (!tileTypeIsSkippingStone(after_.movables[index].type)) {
            return std::nullopt;
        }
        const auto* pad = movableAt(after_, target);
        if (pad == nullptr || pad->type != TileType::LilyPad ||
            !isUnfilledWater(board_, after_, target) ||
            isUnitLocked(board_, after_, target)) {
            return std::nullopt;
        }
        ++target.z;
        if (!cellAllowsEntity(board_, after_, target) ||
            anyUnitIn(after_, target)) {
            return std::nullopt;
        }
        return static_cast<std::size_t>(pad - after_.movables.data());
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
            const auto* pad = movableAt(after_, neighbor);
            if (pad == nullptr || pad->type != TileType::LilyPad ||
                !isUnfilledWater(board_, after_, neighbor) ||
                isUnitLocked(board_, after_, neighbor) ||
                floatingPadStreamAt(neighbor)) {
                continue;
            }
            const auto padIndex = static_cast<std::size_t>(
                pad - after_.movables.data());
            after_.movables[padIndex].sliding = side;
            status_[padIndex].active = true;
            status_[padIndex].done = false;
        }
    }

    // A bard-driven movable unit has the same one-block shove available to an
    // ordinary hero. This is deliberately not a chain push: the knight keeps
    // that distinct ability, while every aura participant can still advance
    // through a single loose rock, ice block, or turret when space permits.
    [[nodiscard]] bool pushOneMovableForBard(
        std::size_t blockerIndex,
        MoveDirection direction,
        bool pushedByRock = false)
    {
        Status& blockerStatus = status_[blockerIndex];
        if (!canDisplaceThisMicro(blockerIndex) ||
            isUnitLocked(board_, after_, after_.movables[blockerIndex].cell)) {
            return false;
        }
        const GridPosition3 destination =
            movementDestination(after_.movables[blockerIndex].cell, direction);
        if (pushedByRock && after_.movables[blockerIndex].type == TileType::LilyPad &&
            !isUnfilledWater(board_, after_,
                movableFallTarget(board_, after_, blockerIndex, destination).cell)) {
            return false;
        }
        if (!displacementEdgeClear(
                after_.movables[blockerIndex].cell, direction, after_) ||
            !cellAllowsEntity(board_, after_, destination) ||
            (movableBlocksAt(after_, destination, blockerIndex) &&
                !roundRockPadAt(blockerIndex, destination)) ||
            playerBlocksAt(after_, destination) ||
            enemyBlocksAt(after_, destination) ||
            !canCarryPlatformRiders(blockerIndex, destination, blockerStatus.bardDriven)) {
            return false;
        }

        applyMovableMove(
            blockerIndex,
            direction,
            destination,
            blockerStatus.bardDriven);
        blockerStatus.active = true;
        blockerStatus.resolved = true;
        blockerStatus.movedThisMicro = true;
        blockerStatus.done = false;
        return true;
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
                progressed |= isPlayer(i)
                    ? resolvePlayer(i, anyMovement)
                    : (isEnemy(i)
                            ? resolveEnemy(i, anyMovement)
                            : resolveMovable(i, anyMovement));
            }
        }
        return anyMovement;
    }

    // A successful move is the trigger, not an intent: this catches pushes,
    // pulls and chain movement as well as slides and conveyors. Followers are
    // attempted farthest-first along the movement direction, allowing a row
    // of linked objects to vacate into one another's cells. A blocked follower
    // simply stays put and never cancels the move that triggered it.
    [[nodiscard]] bool resolveLinkedMoves()
    {
        bool anyMovement = false;
        std::vector<char> handled(movableCount_, 0);
        for (std::size_t source = 0; source < movableCount_; ++source) {
            if (handled[source] || !movableMovedDirections_[source] ||
                !board_.movableLinkColor(source)) {
                continue;
            }

            const MoveDirection direction = *movableMovedDirections_[source];
            std::vector<std::size_t> members;
            bool conflictingDirections = false;
            for (std::size_t index = 0; index < movableCount_; ++index) {
                if (!board_.movablesAreLinked(source, index)) {
                    continue;
                }
                handled[index] = 1;
                members.push_back(index);
                if (movableMovedDirections_[index] &&
                    *movableMovedDirections_[index] != direction) {
                    conflictingDirections = true;
                }
            }
            if (conflictingDirections) {
                continue;
            }
            const bool rockDriven = std::ranges::any_of(members, [&](std::size_t index) {
                const auto type = after_.movables[index].type;
                return movableMovedDirections_[index] &&
                    (tileTypeIsStone(type));
            });

            const GridPosition offset = directionOffset(direction);
            std::ranges::sort(members, {}, [&](std::size_t index) {
                const GridPosition3 cell = after_.movables[index].cell;
                return -(cell.x * offset.x + cell.y * offset.y);
            });
            for (const std::size_t index : members) {
                GameState::Movable& movable = after_.movables[index];
                Status& status = status_[index];
                if (!canDisplaceThisMicro(index) || movable.fallen || movable.dead ||
                    isUnitLocked(board_, after_, movable.cell)) {
                    continue;
                }
                const GridPosition3 destination =
                    movementDestination(movable.cell, direction);
                if (rockDriven && movable.type == TileType::LilyPad &&
                    !isUnfilledWater(board_, after_,
                        movableFallTarget(board_, after_, index, destination).cell)) {
                    continue;
                }
                if (!displacementEdgeClear(movable.cell, direction, after_) ||
                    !cellAllowsEntity(board_, after_, destination) ||
                    movableBlocksAt(after_, destination, index) ||
                    playerBlocksAt(after_, destination) ||
                    enemyBlocksAt(after_, destination) ||
                    !canCarryPlatformRiders(index, destination)) {
                    continue;
                }
                applyMovableMove(index, direction, destination);
                status.active = true;
                status.resolved = true;
                status.movedThisMicro = true;
                status.done = false;
                anyMovement = true;
            }
        }
        return anyMovement;
    }

    [[nodiscard]] bool resolveMovable(std::size_t index, bool& anyMovement)
    {
        Status& status = status_[index];
        if (isUnitLocked(board_, after_, cellOf(index))) {
            slidingOf(index).reset();
            status.resolved = true;
            return true;
        }
        const MoveDirection direction = *status.intent;
        const GridPosition3 target = *status.target;

        const auto crossing =
            board_.portalCrossing(cellOf(index), directionOffset(direction));
        if (!status.contested && crossing && target == crossing->exit &&
            occupied(crossing->exit)) {
            return false;
        }

        if (status.contested) {
            cancelAndFinish(index, true);
            status.resolved = true;
            return true;
        }
        if (status.robotDriven) {
            return resolveRobot(index, anyMovement);
        }
        if (!cellAllowsEntity(board_, after_, target)) {
            cancelAndFinish(index, false);
            status.resolved = true;
            return true;
        }
        const auto boardingPad = roundRockPadAt(index, target);
        const bool skipping = tileTypeIsSkippingStone(after_.movables[index].type) &&
            after_.movables[index].sliding &&
            isUnfilledWater(board_, after_, cellOf(index));
        const bool coasting = after_.movables[index].type == TileType::LilyPad &&
            after_.movables[index].sliding &&
            isUnfilledWater(board_, after_, cellOf(index));
        if ((skipping || coasting) && !boardingPad) {
            if (const auto blocker = liveUnitAt(after_, target)) {
                if (!status_[entityIndexForUnit(*blocker)].resolved) {
                    return false;
                }
                cancelAndFinish(index, false);
                status.resolved = true;
                return true;
            }
        }
        // Water currents and stone impulses stop on the water side of the
        // bank. A hero's ordinary shove can still beach an idle leaf.
        const bool padCurrent = after_.movables[index].type == TileType::LilyPad &&
            !status.bardDriven && !after_.movables[index].sliding &&
            floatingPadStreamAt(cellOf(index));
        if ((padCurrent || coasting) && !isUnfilledWater(board_, after_,
                movableFallTarget(board_, after_, index, target).cell)) {
            cancelAndFinish(index, false);
            status.resolved = true;
            return true;
        }
        // A rider in the destination column may still leave with another
        // platform this micro-step. Retry after that platform has resolved.
        if (!canCarryPlatformRiders(index, target, status.bardDriven)) {
            return false;
        }
        if (const GameState::Movable* blocker = movableAt(after_, target);
            blocker != nullptr && !boardingPad) {
            const std::size_t blockerIndex = static_cast<std::size_t>(
                blocker - after_.movables.data());
            if (blockerIndex != index && !status_[blockerIndex].resolved) {
                return false;
            }
            if (!status.bardDriven || blockerIndex == index ||
                !pushOneMovableForBard(blockerIndex, direction,
                    tileTypeIsStone(after_.movables[index].type))) {
                cancelAndFinish(index, true);
                status.resolved = true;
                return true;
            }
        }
        if (playerBlocksAt(after_, target)) {
            return false; // the blocking entity may still move this micro-step
        }
        if (const GameState::Enemy* enemy = enemyAt(after_, target)) {
            const std::size_t enemyIndex =
                static_cast<std::size_t>(enemy - after_.enemies.data());
            if (!status_[entityIndexForEnemy(enemyIndex)].resolved) {
                return false;
            }
            if (!pushEnemy(enemyIndex, direction)) {
                slidingOf(index) = std::nullopt;
                status.done = true;
                status.resolved = true;
                return true;
            }
        }
        applyMovableMove(index, direction, target, status.bardDriven, padCurrent);
        status.resolved = true;
        status.movedThisMicro = true;
        anyMovement = true;
        return true;
    }

    [[nodiscard]] std::size_t entityIndexForUnit(LiveUnitAt unit) const
    {
        return unit.kind == EntityKind::Player ? entityIndexForPlayer(unit.index)
            : unit.kind == EntityKind::Enemy ? entityIndexForEnemy(unit.index)
                                             : unit.index;
    }

    [[nodiscard]] bool canCarryPlatformRiders(
        std::size_t index, GridPosition3 target, bool preserveElevation = false) const
    {
        if (!tileTypeIsMovableObject(after_.movables[index].type)) {
            return true;
        }
        for (const LiveUnitAt rider : platformRiders(after_, index)) {
            if (status_[entityIndexForUnit(rider)].movedThisMicro) {
                return false;
            }
        }
        if (roundRockPadAt(index, target)) {
            ++target.z;
        }
        const auto landing = preserveElevation ? target
            : movableFallTarget(board_, after_, index, target).cell;
        return platformRidersCanMove(board_, after_, index, landing, target.z);
    }

    [[nodiscard]] bool canCarryPlayerRiders(
        const GameState& board, std::size_t playerIndex, GridPosition3 landing,
        int entryZ, bool teleport = false) const
    {
        const auto& player = after_.players[playerIndex];
        const auto riders = stackAbove(after_, player.cell);
        const int capacity = heroAbilities(board_, after_, playerIndex).pushPower;
        return riders.size() <= static_cast<std::size_t>(capacity) &&
            std::ranges::none_of(riders, [&](LiveUnitAt rider) {
                return status_[entityIndexForUnit(rider)].movedThisMicro;
            }) &&
            ridersCanMove(board_, board, riders, player.cell, landing, entryZ, teleport);
    }

    // Validate a robot's one-unit shove on a scratch board. This deliberately
    // never recurses: a second unit in front of the victim blocks the motor.
    [[nodiscard]] bool previewRobotPush(
        GameState& trial, LiveUnitAt unit, MoveDirection direction) const
    {
        const GridPosition3 from = unitCell(trial, unit);
        GridPosition3 target = movementDestination(from, direction);
        const bool boardingPad = unit.kind == EntityKind::Movable &&
            roundRockPadAt(unit.index, target).has_value();
        if (isUnitLocked(board_, trial, from) ||
            !displacementEdgeClear(from, direction, trial) ||
            !cellAllowsEntity(board_, trial, target) ||
            (liveUnitAt(trial, target) && !boardingPad)) {
            return false;
        }
        if (boardingPad) ++target.z;
        FallResult fall;
        if (unit.kind == EntityKind::Player) {
            fall = playerFallTarget(board_, trial, unit.index, target);
        } else if (unit.kind == EntityKind::Enemy) {
            fall = enemyFallTarget(board_, trial, unit.index, target);
        } else {
            fall = movableFallTarget(board_, trial, unit.index, target);
        }
        if (unit.kind == EntityKind::Player) {
            if (!canCarryPlayerRiders(trial, unit.index, fall.cell, target.z)) {
                return false;
            }
            for (const auto rider : stackAbove(trial, from)) {
                setUnitCell(trial, rider, riderLanding(from, fall.cell, unitCell(trial, rider)));
            }
        } else if (unit.kind == EntityKind::Movable &&
            tileTypeIsMovableObject(trial.movables[unit.index].type)) {
            if (!platformRidersCanMove(board_, trial, unit.index, fall.cell, target.z)) {
                return false;
            }
            for (const auto rider : platformRiders(trial, unit.index)) {
                if (status_[entityIndexForUnit(rider)].movedThisMicro) {
                    return false;
                }
                const auto cell = unitCell(trial, rider);
                setUnitCell(trial, rider,
                    { fall.cell.x, fall.cell.y, fall.cell.z + cell.z - from.z });
            }
        }
        setUnitCell(trial, unit, fall.cell);
        if (!fall.supported || (unit.kind == EntityKind::Player && fall.fallen)) {
            killUnit(trial, unit);
        }
        return true;
    }

    [[nodiscard]] bool resolveRobot(std::size_t index, bool& anyMovement)
    {
        Status& status = status_[index];
        const MoveDirection direction = *status.intent;
        const GridPosition3 target = *status.target;
        if (!cellAllowsEntity(board_, after_, target)) {
            status.resolved = true;
            return true;
        }
        const auto blocker = liveUnitAt(after_, target);
        if (blocker && !status_[entityIndexForUnit(*blocker)].resolved) {
            return false;
        }
        // Portals require an empty exit, just as they do for hero pushes.
        if (blocker && board_.portalCrossing(
                cellOf(index), directionOffset(direction))) {
            status.resolved = true;
            return true;
        }
        GameState trial = after_;
        if (blocker &&
            (!canDisplaceThisMicro(entityIndexForUnit(*blocker)) ||
                !previewRobotPush(trial, *blocker, direction))) {
            status.resolved = true;
            return true;
        }
        const FallResult fall = movableFallTarget(board_, trial, index, target);
        // A patrol never deliberately changes elevation or enters water.
        // Being pushed retains the ordinary movable fall rules.
        if (!fall.supported || fall.fallen || fall.cell != target ||
            !platformRidersCanMove(board_, trial, index, target)) {
            status.resolved = true;
            return true;
        }
        for (const auto rider : platformRiders(after_, index)) {
            if (status_[entityIndexForUnit(rider)].movedThisMicro) {
                status.resolved = true;
                return true;
            }
        }
        if (blocker) {
            if (blocker->kind == EntityKind::Movable) {
                applyMovableMove(blocker->index, direction,
                    movementDestination(unitCell(after_, *blocker), direction));
            } else if (blocker->kind == EntityKind::Enemy) {
                applyEnemyMove(blocker->index, direction);
            } else {
                applyPlayerMove(entityIndexForPlayer(blocker->index), direction,
                    movementDestination(unitCell(after_, *blocker), direction));
            }
            Status& pushed = status_[entityIndexForUnit(*blocker)];
            pushed.active = true;
            pushed.resolved = true;
            pushed.movedThisMicro = true;
            pushed.done = false;
        }
        applyMovableMove(index, direction, target);
        status.resolved = true;
        status.movedThisMicro = true;
        anyMovement = true;
        return true;
    }

    [[nodiscard]] bool resolveEnemy(
        std::size_t entityIndex,
        bool& anyMovement)
    {
        Status& status = status_[entityIndex];
        if (isUnitLocked(board_, after_, cellOf(entityIndex))) {
            slidingOf(entityIndex).reset();
            status.resolved = true;
            return true;
        }
        const std::size_t enemyIndex = enemyIndexForEntity(entityIndex);
        const MoveDirection direction = *status.intent;
        const GridPosition3 target = *status.target;

        const auto crossing = board_.portalCrossing(
            cellOf(entityIndex), directionOffset(direction));
        if (!status.contested && crossing && target == crossing->exit &&
            occupied(crossing->exit)) {
            return false;
        }

        if (status.contested) {
            cancelAndFinish(entityIndex, true);
            status.resolved = true;
            return true;
        }
        if (!cellAllowsEntity(board_, after_, target)) {
            after_.enemies[enemyIndex].sliding.reset();
            status.done = true;
            status.resolved = true;
            return true;
        }

        if (const GameState::Movable* movable = movableAt(after_, target)) {
            const std::size_t blockerIndex = static_cast<std::size_t>(
                movable - after_.movables.data());
            if (!status_[blockerIndex].resolved) {
                return false;
            }
            if (!status.bardDriven ||
                !pushOneMovableForBard(blockerIndex, direction)) {
                cancelAndFinish(entityIndex, true);
                status.resolved = true;
                return true;
            }
        }
        for (std::size_t i = 0; i < playerCount_; ++i) {
            if (playerDead(after_, i) || !(playerCell(after_, i) == target)) {
                continue;
            }
            if (!status_[entityIndexForPlayer(i)].resolved) {
                return false;
            }
            cancelAndFinish(entityIndex, true);
            status.resolved = true;
            return true;
        }
        if (const GameState::Enemy* enemy = enemyAt(after_, target)) {
            const std::size_t blockerIndex = static_cast<std::size_t>(
                enemy - after_.enemies.data());
            if (blockerIndex != enemyIndex &&
                !status_[entityIndexForEnemy(blockerIndex)].resolved) {
                return false;
            }
            cancelAndFinish(entityIndex, true);
            status.resolved = true;
            return true;
        }

        applyEnemyMove(enemyIndex, direction, status.bardDriven);
        status.resolved = true;
        status.movedThisMicro = true;
        anyMovement = true;
        return true;
    }

    // A failed push destroys its first stone and finishes this walking
    // attempt in place. Riders on that stone use ordinary support rules.
    [[nodiscard]] bool tryBreakStone(
        std::size_t entityIndex, MoveDirection direction, GridPosition3 target,
        const CharacterAbilities& abilities)
    {
        if (!status_[entityIndex].inputDriven || !abilities.breaksStones) {
            return false;
        }
        const auto* stone = movableAt(after_, target);
        if (!stone || !tileTypeIsStone(stone->type)) return false;
        const std::size_t stoneIndex = static_cast<std::size_t>(stone - after_.movables.data());
        if (!status_[stoneIndex].resolved) return false;
        const std::size_t playerIndex = playerIndexForEntity(entityIndex);
        // A lock prevents displacement, not destruction.
        killUnitAndQueueDrop(after_, { EntityKind::Movable, stoneIndex }, fallImpacts_);
        status_[stoneIndex].active = true;
        status_[stoneIndex].resolved = true;
        status_[stoneIndex].done = true;
        plateActivity_.observe(after_);
        auto& status = status_[entityIndex];
        ++status.consumed;
        status.done = true;
        playerSliding(after_, playerIndex).reset();
        turnPlayerInPlace(playerIndex, direction);
        return true;
    }

    [[nodiscard]] bool tryUnlockRedGate(
        std::size_t entityIndex, MoveDirection direction, GridPosition3 target,
        const CharacterAbilities& abilities)
    {
        if (!status_[entityIndex].inputDriven || !abilities.unlocksRedGates) return false;
        const auto* gate = board_.gateAt(target);
        if (!gate || !redBeamCanUnlockGate(*gate) || isGateOpen(board_, after_, *gate)) {
            return false;
        }
        // Gate records are in canonical board order, independent of which
        // hero opened each gate or which action finished first.
        std::vector<GridPosition3> unlocked;
        unlocked.reserve(after_.unlockedGates.size() + 1);
        for (const auto& candidate : board_.gates()) {
            if (candidate.cell == target ||
                std::ranges::find(after_.unlockedGates, candidate.cell) != after_.unlockedGates.end()) {
                unlocked.push_back(candidate.cell);
            }
        }
        after_.unlockedGates = std::move(unlocked);
        auto& status = status_[entityIndex];
        ++status.consumed;
        status.done = true;
        const auto playerIndex = playerIndexForEntity(entityIndex);
        playerSliding(after_, playerIndex).reset();
        turnPlayerInPlace(playerIndex, direction);
        plateActivity_.observe(after_);
        return true;
    }

    [[nodiscard]] bool resolvePlayer(
        std::size_t entityIndex,
        bool& anyMovement)
    {
        Status& status = status_[entityIndex];
        if (isUnitLocked(board_, after_, cellOf(entityIndex))) {
            slidingOf(entityIndex).reset();
            status.resolved = true;
            return true;
        }
        const std::size_t playerIndex = playerIndexForEntity(entityIndex);
        const MoveDirection direction = *status.intent;
        const GridPosition3 target = *status.target;

        const auto crossing = board_.portalCrossing(
            cellOf(entityIndex), directionOffset(direction));
        if (!status.contested && !status.witchSwapTarget && !status.beamJump && crossing &&
            target == crossing->exit &&
            occupiedForPlayer(crossing->exit, playerIndex)) {
            return false;
        }

        if (status.contested) {
            cancelAndFinish(entityIndex, true);
            status.resolved = true;
            return true;
        }
        if (status.beamJump) {
            if (target == cellOf(entityIndex)) {
                status.done = true;
                status.resolved = true;
                return true;
            }
            if (status.beamJump->lethal) {
                // An open beam carries the hero beyond the board, even if
                // gravity immunity would normally hold it over a gap.
                const auto riders = stackAbove(after_, cellOf(entityIndex));
                const FallResult death {
                    .cell = { target.x, target.y, 0 }, .supported = false,
                };
                applyPlayerMove(entityIndex, direction, target, &death, 1, true);
                for (const LiveUnitAt rider : riders) {
                    setUnitCell(after_, rider, death.cell);
                    killUnit(after_, rider);
                }
                status.done = true;
                status.resolved = true;
                status.movedThisMicro = true;
                anyMovement = true;
                return true;
            }
            if (status.beamJumpOccupied || occupiedForPlayer(target, playerIndex) ||
                (!cellAllowsEntity(board_, after_, target) &&
                    !beamAdmitsHero(board_, after_, cellOf(entityIndex), target))) {
                status.done = true;
                status.resolved = true;
                return true;
            }
            const FallResult fall = playerFallTarget(board_, after_, playerIndex, target);
            if (!canCarryPlayerRiders(after_, playerIndex, fall.cell, target.z, true)) {
                status.done = true;
                status.resolved = true;
                return true;
            }
            // Arrival does not shove, swap, crystallize or pull another unit.
            // Only the hero and the stack it was already carrying teleport.
            applyPlayerMove(entityIndex, direction, target, &fall, 1, true);
            status.resolved = true;
            status.movedThisMicro = true;
            anyMovement = true;
            return true;
        }
        if (status.witchSwapTarget && isUnitLocked(board_, after_, target)) {
            status.resolved = true;
            return true;
        }
        if (status.witchSwapTarget) {
            const ChainEntity swap = *status.witchSwapTarget;
            // In a whole-world step the target may also have an automatic
            // intent. Let it resolve first, then refuse a stale spell rather
            // than teleporting an entity the witch can no longer see.
            if (swap.movable) {
                if (!status_[swap.index].resolved) {
                    return false;
                }
                if (!canDisplaceThisMicro(swap.index) ||
                    !(after_.movables[swap.index].cell == target)) {
                    status.resolved = true;
                    return true;
                }
            } else {
                const std::size_t enemyEntityIndex =
                    entityIndexForEnemy(swap.index);
                if (!status_[enemyEntityIndex].resolved) {
                    return false;
                }
                if (status_[enemyEntityIndex].movedThisMicro ||
                    !(after_.enemies[swap.index].cell == target)) {
                    status.resolved = true;
                    return true;
                }
            }

            const GridPosition3 origin = playerCell(after_, playerIndex);
            if (!canCarryPlayerRiders(after_, playerIndex, target, target.z, true)) {
                return false;
            }
            const auto riders = stackAbove(after_, origin);
            playerCell(after_, playerIndex) = target;
            playerSliding(after_, playerIndex).reset();
            if (swap.movable) {
                after_.movables[swap.index].cell = origin;
                after_.movables[swap.index].sliding.reset();
            } else {
                after_.enemies[swap.index].cell = origin;
                after_.enemies[swap.index].sliding.reset();
                enemyMoved_[swap.index] = true;
                enemyMovedThisMicro_[swap.index] = true;
                Status& enemyStatus =
                    status_[entityIndexForEnemy(swap.index)];
                enemyStatus.active = true;
                enemyStatus.resolved = true;
                enemyStatus.movedThisMicro = true;
                enemyStatus.done = true;
            }

            ++status.consumed;
            status.resolved = true;
            status.movedThisMicro = true;
            status.done = true;
            if (swap.movable) {
                status_[swap.index].active = true;
                status_[swap.index].resolved = true;
                status_[swap.index].movedThisMicro = true;
                status_[swap.index].done = true;
            }
            status.inputDirection = direction;
            applyRiderMoves(riders, origin, target, facePlayer(playerIndex, direction));
            anyMovement = true;
            return true;
        }
        const auto abilities = heroAbilities(board_, after_, playerIndex);
        if (tryUnlockRedGate(entityIndex, direction, target, abilities)) {
            status.resolved = true;
            anyMovement = true;
            return true;
        }
        // Terrain stops a hero unless a green beam lights both the hero and
        // the cell: its power carries whoever stands in it through whatever
        // the beam itself passes through.
        if (!cellAllowsEntity(board_, after_, target) &&
            !beamAdmitsHero(board_, after_, playerCell(after_, playerIndex), target)) {
            playerSliding(after_, playerIndex) = std::nullopt;
            status.done = true;
            status.resolved = true;
            return true;
        }
        if (status.inputDriven && originalMovableCount_ != movableCount_ &&
            abilities.has(CharacterAbility::Crystallize)) {
            const auto victim = liveUnitAt(after_, target);
            if (victim && victim->kind == EntityKind::Movable &&
                victim->index < originalMovableCount_ &&
                after_.movables[victim->index].crystalOrigin) {
                auto& crystalStatus = status_[victim->index];
                if (!crystalStatus.resolved) return false;
                if (crystalStatus.crystalRestorer == invalidEntityId) {
                    crystalStatus.crystalRestorer = resolvedEntityId(
                        EntityKind::Player, after_.players[playerIndex].id, playerIndex);
                }
                crystalStatus.done = true;
                after_.movables[victim->index].sliding.reset();
                status.done = true;
                status.resolved = true;
                turnPlayerInPlace(playerIndex, direction);
                anyMovement = true;
                return true;
            }
            if (victim && victim->kind != EntityKind::Movable &&
                entityIndexForUnit(*victim) != entityIndex) {
                if (!crystallize(entityIndex, *victim, target)) {
                    return false;
                }
                anyMovement = true;
                return true;
            }
        }
        const auto blockingPlayer = blockingPlayerAt(after_, target, playerIndex);
        const bool pushes = status.inputDriven && abilities.pushPower != 0;
        if (blockingPlayer && !pushes) {
            return false;
        }
        // A hero in the way is one more unit against the push limit, exactly
        // like a block or an enemy. One hero with room behind it is shoved
        // here; a longer line is left to the chain push below.
        const std::vector<LiveUnitAt> chain =
            blockingPlayer || (pushes && abilities.pushPower > 1 &&
                (!movableAt(after_, target) || movableBlockingPlayerAt(board_, after_, target, playerIndex)))
            ? pushChainAt(target, direction, playerIndex)
            : std::vector<LiveUnitAt> {};
        if (blockingPlayer) {
            if (!chainResolved(chain)) {
                return false;
            }
            if (chain.size() <= 1) {
                return resolveAllyPush(entityIndex, *blockingPlayer, direction, target, anyMovement);
            }
            if (chain.size() > static_cast<std::size_t>(abilities.pushPower)) {
                status.resolved = true;
                return true;
            }
        }
        const FallResult fall = playerFallTarget(board_, after_, playerIndex, target);
        if (!canCarryPlayerRiders(after_, playerIndex, fall.cell, target.z)) {
            if (tryBreakStone(entityIndex, direction, target, abilities)) {
                status.resolved = true;
                anyMovement = true;
                return true;
            }
            return false;
        }
        if (abilities.has(CharacterAbility::Pull)) {
            const GridPosition3 pullSource = movementDestination(
                playerCell(after_, playerIndex), oppositeDirection(direction));
            if (const GameState::Enemy* enemy = enemyAt(after_, pullSource)) {
                const std::size_t enemyIndex = static_cast<std::size_t>(
                    enemy - after_.enemies.data());
                if (!status_[entityIndexForEnemy(enemyIndex)].resolved) {
                    return false;
                }
            }
        }
        if (!chain.empty()) {
            // A unit with its own unresolved intent gets the same chance to
            // vacate that the ordinary one-block push gives it.
            if (!chainResolved(chain)) {
                return false;
            }
            if (chain.size() <= static_cast<std::size_t>(abilities.pushPower) &&
                pushChain(playerIndex, target, chain, direction)) {
                applyPlayerMoveAndPull(entityIndex, direction, target);
                status.movedThisMicro = true;
                // Following a shoved hero can rest on the same borrowed
                // protection that the two-hero shove records.
                status.usedProjectedClericProtection =
                    std::ranges::any_of(chain, [](LiveUnitAt unit) {
                        return unit.kind == EntityKind::Player;
                    }) && clericGravityProtection(board_, after_)[playerIndex];
                anyMovement = true;
            } else if (tryBreakStone(entityIndex, direction, target, abilities)) {
                anyMovement = true;
            }
            status.resolved = true;
            return true;
        }
        if (const GameState::Enemy* blocker = enemyAt(after_, target)) {
            const std::size_t enemyIndex = static_cast<std::size_t>(
                blocker - after_.enemies.data());
            if (!status_[entityIndexForEnemy(enemyIndex)].resolved) {
                return false;
            }
            if (status.inputDriven && abilities.pushPower != 0 &&
                abilities.has(CharacterAbility::PushEnemy) &&
                !enemyMovedThisMicro_[enemyIndex] &&
                pushEnemy(enemyIndex, direction)) {
                applyPlayerMoveAndPull(entityIndex, direction, target);
                status.movedThisMicro = true;
                anyMovement = true;
            } else if (playerSliding(after_, playerIndex)) {
                playerSliding(after_, playerIndex).reset();
                status.done = true;
            }
            status.resolved = true;
            return true;
        }
        if (const GameState::Movable* blocker = movableBlockingPlayerAt(board_, after_, target, playerIndex)) {
            const auto blockerIndex =
                static_cast<std::size_t>(blocker - after_.movables.data());
            if (!status_[blockerIndex].resolved) {
                return false; // wait for the blocker to resolve first
            }
            // Direct input pushes one movable. Its existing collision rules
            // can then carry riders or displace an enemy in its path.
            const GridPosition3 pushTarget =
                movementDestination(target, direction);
            const GameState::Enemy* pushedEnemy = enemyAt(after_, pushTarget);
            if (pushedEnemy != nullptr) {
                const std::size_t enemyIndex = static_cast<std::size_t>(
                    pushedEnemy - after_.enemies.data());
                if (!status_[entityIndexForEnemy(enemyIndex)].resolved) {
                    return false;
                }
            }
            const bool enemyCanMove = pushedEnemy == nullptr ||
                canPushEnemy(
                    static_cast<std::size_t>(pushedEnemy - after_.enemies.data()),
                    direction);
            const bool occupiedPortalExit =
                board_.portalCrossing(target, directionOffset(direction))
                    .has_value() &&
                occupied(pushTarget);
            if (status.inputDriven && abilities.pushPower != 0 &&
                !isUnitLocked(board_, after_, target) &&
                canDisplaceThisMicro(blockerIndex) &&
                !occupiedPortalExit &&
                displacementEdgeClear(target, direction, after_) &&
                cellAllowsEntity(board_, after_, pushTarget) &&
                (!movableBlocksAt(after_, pushTarget, blockerIndex) ||
                    roundRockPadAt(blockerIndex, pushTarget)) &&
                !playerBlocksAt(after_, pushTarget, playerIndex) &&
                enemyCanMove && canCarryPlatformRiders(blockerIndex, pushTarget)) {
                if (pushedEnemy != nullptr) {
                    (void)pushEnemy(
                        static_cast<std::size_t>(pushedEnemy - after_.enemies.data()),
                        direction);
                }
                applyMovableMove(blockerIndex, direction, pushTarget);
                status_[blockerIndex].movedThisMicro = true;
                status_[blockerIndex].done = false;
                // Pushing it is what makes it part of this action: it has been
                // written, and if it lands on ice it has to keep sliding under
                // the same action rather than be left for whatever comes next.
                status_[blockerIndex].active = true;
                applyPlayerMoveAndPull(entityIndex, direction, target);
                status.movedThisMicro = true;
                anyMovement = true;
            } else if (tryBreakStone(entityIndex, direction, target, abilities)) {
                anyMovement = true;
            } else if (playerSliding(after_, playerIndex)) {
                // Blocked slides stop for good.
                playerSliding(after_, playerIndex) = std::nullopt;
                status.done = true;
            }
            status.resolved = true;
            return true;
        }
        applyPlayerMoveAndPull(entityIndex, direction, target);
        status.resolved = true;
        status.movedThisMicro = true;
        anyMovement = true;
        return true;
    }

    // One hero shoves another that has room behind it. Evaluate the complete
    // shove before either hero falls: a Cleric's protection is judged where
    // both come to rest, and an attack can transfer from a shoved Cleric to
    // the pusher when it enters the vacated cell.
    [[nodiscard]] bool resolveAllyPush(
        std::size_t pusherEntity, std::size_t allyIndex, MoveDirection direction,
        GridPosition3 target, bool& anyMovement)
    {
        const std::size_t allyEntity = entityIndexForPlayer(allyIndex);
        if (!status_[allyEntity].resolved) {
            return false;
        }
        Status& pusherStatus = status_[pusherEntity];
        pusherStatus.resolved = true;
        if (status_[allyEntity].movedThisMicro ||
            isUnitLocked(board_, after_, target) ||
            !displacementEdgeClear(target, direction, after_)) {
            return true;
        }
        const std::size_t pusherIndex = playerIndexForEntity(pusherEntity);
        const GridPosition3 destination = movementDestination(target, direction);
        GameState trial = after_;
        trial.players[pusherIndex].cell = target;
        trial.players[allyIndex].cell = destination;
        if (!cellAllowsEntity(board_, trial, destination) ||
            playerBlocksAt(trial, destination, allyIndex) ||
            movableAt(trial, destination) || enemyAt(trial, destination)) {
            return true;
        }
        const auto previewLanding = [&](std::size_t playerIndex, const FallResult& fall, int entryZ) {
            auto& player = trial.players[playerIndex];
            player.cell = fall.cell;
            player.dead = fall.fallen || !fall.supported;
            if (!canCarryPlayerRiders(trial, playerIndex, fall.cell, entryZ)) {
                return false;
            }
            const GridPosition3 from = playerCell(after_, playerIndex);
            for (const auto rider : stackAbove(after_, from)) {
                setUnitCell(trial, rider, riderLanding(from, fall.cell, unitCell(trial, rider)));
            }
            return true;
        };
        const bool allyProtected = clericGravityProtection(board_, trial)[allyIndex];
        const auto normalAllyFall =
            unprotectedPlayerFallTarget(board_, trial, allyIndex, destination);
        const auto allyFall = allyProtected
            ? FallResult { .cell = destination } : normalAllyFall;
        if (!previewLanding(allyIndex, allyFall, destination.z)) {
            return true;
        }
        const bool pusherProtected = clericGravityProtection(board_, trial)[pusherIndex];
        const auto normalPusherFall = unprotectedPlayerFallTarget(board_, trial, pusherIndex, target);
        const auto pusherFall = pusherProtected
            ? FallResult { .cell = target } : normalPusherFall;
        if (!previewLanding(pusherIndex, pusherFall, target.z) || !liveCellsAreUnique(board_, trial)) {
            return true;
        }
        applyPlayerMove(allyEntity, direction, destination, &allyFall);
        auto& allyStatus = status_[allyEntity];
        allyStatus.active = true;
        allyStatus.resolved = true;
        allyStatus.movedThisMicro = true;
        allyStatus.done = true; // A passive shove does not spend another input.
        allyStatus.usedProjectedClericProtection = allyProtected &&
            (!normalAllyFall.supported || normalAllyFall.fallen || normalAllyFall.cell != destination);
        applyPlayerMoveAndPull(pusherEntity, direction, target, &pusherFall);
        pusherStatus.movedThisMicro = true;
        pusherStatus.usedProjectedClericProtection = pusherProtected &&
            (!normalPusherFall.supported || normalPusherFall.fallen || normalPusherFall.cell != target);
        playerPushedAlly_ = true;
        anyMovement = true;
        return true;
    }

    [[nodiscard]] std::optional<ChainEntity> pushableAt(
        const GameState& state,
        GridPosition3 cell) const
    {
        if (const GameState::Movable* movable = movableAt(state, cell)) {
            return ChainEntity {
                .movable = true,
                .index = static_cast<std::size_t>(
                    movable - state.movables.data()),
            };
        }
        if (const GameState::Enemy* enemy = enemyAt(state, cell)) {
            return ChainEntity {
                .movable = false,
                .index = static_cast<std::size_t>(
                    enemy - state.enemies.data()),
            };
        }
        return std::nullopt;
    }

    // The contiguous line of units a push into `firstCell` has to move,
    // nearest first. Heroes count in it like blocks, turrets and enemies. It
    // ends at the pusher, which a portal can put ahead of its own push.
    [[nodiscard]] std::vector<LiveUnitAt> pushChainAt(
        GridPosition3 firstCell,
        MoveDirection direction,
        std::optional<std::size_t> pusherIndex) const
    {
        std::vector<LiveUnitAt> chain;
        GridPosition3 cell = firstCell;
        while (const std::optional<LiveUnitAt> unit = liveUnitAt(after_, cell)) {
            if (unit->kind == EntityKind::Player && pusherIndex && unit->index == *pusherIndex) {
                break;
            }
            if (std::ranges::any_of(chain, [&](LiveUnitAt seen) {
                    return seen.kind == unit->kind && seen.index == unit->index;
                })) {
                return {};
            }
            chain.push_back(*unit);
            // A floating leaf is the round stone's landing support. It does
            // not become another block in the Knight's shove chain.
            if (unit->kind == EntityKind::Movable && roundRockPadAt(unit->index,
                    movementTarget(cell, direction))) {
                break;
            }
            if (board_.portalCrossing(cell, directionOffset(direction))) {
                break;
            }
            cell = movementTarget(cell, direction);
        }
        return chain;
    }

    [[nodiscard]] bool chainResolved(const std::vector<LiveUnitAt>& chain) const
    {
        return std::ranges::all_of(chain, [&](LiveUnitAt unit) {
            return status_[entityIndexForUnit(unit)].resolved;
        });
    }

    // Validates the complete mixed chain against a copy before committing any
    // entity. Farthest-first movement then gives every block, turret, enemy,
    // or hero exactly one newly vacated destination and keeps a failed push
    // atomic.
    [[nodiscard]] bool pushChain(
        std::optional<std::size_t> pusherIndex,
        GridPosition3 pusherTarget,
        const std::vector<LiveUnitAt>& chain,
        MoveDirection direction,
        std::optional<GridPosition3> mustVacate = std::nullopt)
    {
        // As in the two-hero shove, a Cleric's protection is judged where the
        // whole line comes to rest, before any hero in it falls.
        std::vector<char> shielded;
        if (std::ranges::any_of(chain, [](LiveUnitAt unit) {
                return unit.kind == EntityKind::Player;
            })) {
            GameState shoved = after_;
            if (pusherIndex) shoved.players[*pusherIndex].cell = pusherTarget;
            for (const LiveUnitAt unit : chain) {
                setUnitCell(shoved, unit,
                    movementDestination(unitCell(after_, unit), direction));
            }
            shielded = clericGravityProtection(board_, shoved);
        }
        std::vector<FallResult> heroFalls(chain.size());

        GameState trial = after_;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const LiveUnitAt unit = *it;
            const GridPosition3 origin = unitCell(trial, unit);
            if (isUnitLocked(board_, trial, origin)) {
                return false;
            }
            if (unit.kind == EntityKind::Movable) {
                if (!canDisplaceThisMicro(unit.index)) {
                    return false;
                }
                GridPosition3 destination = movementDestination(
                    trial.movables[unit.index].cell, direction);
                const bool boardingPad =
                    roundRockPadAt(unit.index, destination).has_value();
                if (!displacementEdgeClear(
                        trial.movables[unit.index].cell, direction, trial) ||
                    !cellAllowsEntity(board_, trial, destination) ||
                    (movableBlocksAt(trial, destination, unit.index) && !boardingPad) ||
                    enemyBlocksAt(trial, destination) ||
                    playerBlocksAt(trial, destination)) {
                    return false;
                }
                if (boardingPad) ++destination.z;
                const FallResult fall = movableFallTarget(
                    board_, trial, unit.index, destination);
                const bool rockDrivenPad = trial.movables[unit.index].type == TileType::LilyPad &&
                    std::ranges::any_of(chain.begin(), it.base() - 1,
                        [&](LiveUnitAt pusher) {
                            return pusher.kind == EntityKind::Movable &&
                                tileTypeIsStone(trial.movables[pusher.index].type);
                        });
                if (rockDrivenPad && !isUnfilledWater(board_, trial, fall.cell)) {
                    return false;
                }
                if (!platformRidersCanMove(board_, trial, unit.index, fall.cell,
                        destination.z)) {
                    return false;
                }
                for (const auto rider : platformRiders(trial, unit.index)) {
                    if (status_[entityIndexForUnit(rider)].movedThisMicro) {
                        return false;
                    }
                    const GridPosition3 cell = unitCell(trial, rider);
                    setUnitCell(trial, rider, { fall.cell.x, fall.cell.y,
                        fall.cell.z + cell.z - origin.z });
                }
                trial.movables[unit.index].cell = fall.cell;
                trial.movables[unit.index].fallen = fall.fallen;
                trial.movables[unit.index].dead = !fall.supported;
            } else if (unit.kind == EntityKind::Player) {
                const GridPosition3 destination = movementDestination(origin, direction);
                if (status_[entityIndexForPlayer(unit.index)].movedThisMicro ||
                    !displacementEdgeClear(origin, direction, trial) ||
                    !cellAllowsEntity(board_, trial, destination) ||
                    liveUnitAt(trial, destination)) {
                    return false;
                }
                const FallResult fall = shielded[unit.index]
                    ? FallResult { .cell = destination }
                    : unprotectedPlayerFallTarget(board_, trial, unit.index, destination);
                if (!canCarryPlayerRiders(trial, unit.index, fall.cell, destination.z)) {
                    return false;
                }
                for (const LiveUnitAt rider : stackAbove(after_, origin)) {
                    setUnitCell(trial, rider,
                        riderLanding(origin, fall.cell, unitCell(trial, rider)));
                }
                trial.players[unit.index].cell = fall.cell;
                trial.players[unit.index].dead = fall.fallen || !fall.supported;
                heroFalls[static_cast<std::size_t>(it.base() - 1 - chain.begin())] = fall;
            } else {
                const GridPosition3 destination = movementDestination(
                    trial.enemies[unit.index].cell, direction);
                if (!displacementEdgeClear(
                        trial.enemies[unit.index].cell, direction, trial) ||
                    !cellAllowsEntity(board_, trial, destination) ||
                    movableBlocksAt(
                        trial, destination, trial.movables.size()) ||
                    enemyBlocksAt(trial, destination, unit.index) ||
                    playerBlocksAt(trial, destination)) {
                    return false;
                }
                const FallResult fall = enemyFallTarget(
                    board_, trial, unit.index, destination);
                trial.enemies[unit.index].cell = fall.cell;
                trial.enemies[unit.index].fallen = fall.fallen;
                trial.enemies[unit.index].dead = !fall.supported;
            }
        }
        if (!shielded.empty() && !liveCellsAreUnique(board_, trial)) {
            return false;
        }
        if (mustVacate && liveUnitAt(trial, *mustVacate)) return false;

        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const LiveUnitAt unit = *it;
            if (unit.kind == EntityKind::Movable) {
                const GridPosition3 destination = movementDestination(
                    after_.movables[unit.index].cell, direction);
                applyMovableMove(unit.index, direction, destination);
                status_[unit.index].movedThisMicro = true;
                status_[unit.index].done = false;
                status_[unit.index].active = true;
            } else if (unit.kind == EntityKind::Player) {
                const std::size_t entity = entityIndexForPlayer(unit.index);
                applyPlayerMove(entity, direction,
                    movementDestination(playerCell(after_, unit.index), direction),
                    &heroFalls[static_cast<std::size_t>(it.base() - 1 - chain.begin())]);
                Status& shoved = status_[entity];
                shoved.active = true;
                shoved.resolved = true;
                shoved.movedThisMicro = true;
                shoved.done = true; // A passive shove does not spend another input.
                shoved.usedProjectedClericProtection = shielded[unit.index];
                if (pusherIndex) playerPushedAlly_ = true;
            } else {
                applyEnemyMove(unit.index, direction);
            }
        }
        return true;
    }

    [[nodiscard]] bool resolvePistons()
    {
        bool changed = false;
        const std::size_t count = std::min(board_.pistons().size(), after_.pistons.size());
        // Retract before attempting extensions, so a released head can make
        // room for a different actuator in this same action.
        for (std::size_t i = 0; i < count; ++i) {
            const auto& piston = board_.pistons()[i];
            if (after_.pistons[i].extended && !isPistonEngaged(board_, after_, piston)) {
                after_.pistons[i].extended = false;
                if (pistonChanges_) pistonChanges_->push_back({ piston.cell, false });
                fallImpacts_.lostSupports.push_back(pistonHeadCell(board_, piston));
                plateActivity_.observe(after_);
                changed = true;
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            const auto& piston = board_.pistons()[i];
            if (after_.pistons[i].extended || pistonsExtendedThisAction_[i] ||
                !isPistonEngaged(board_, after_, piston)) continue;
            const GridPosition3 head = pistonHeadCell(board_, piston);
            if (!cellAllowsEntity(board_, after_, head) ||
                elevatorPlatformAt(board_, after_, head) || minecartPlatformAt(board_, after_, head) ||
                board_.hasFenceBetween(piston.cell, head)) continue;
            const auto direction = rotateDirection(MoveDirection::Up,
                static_cast<int>(pistonOrientationQuarterTurns(tileAt(board_, piston.cell)).value_or(0)));
            const auto chain = pushChainAt(head, direction, std::nullopt);
            if (liveUnitAt(after_, head) && chain.empty()) continue;
            if (!chain.empty() && !pushChain(std::nullopt, head, chain, direction, head)) continue;
            after_.pistons[i].extended = true;
            if (pistonChanges_) pistonChanges_->push_back({ piston.cell, true });
            pistonsExtendedThisAction_[i] = true;
            plateActivity_.observe(after_);
            changed = true;
        }
        return changed;
    }

    [[nodiscard]] bool canPushEnemy(
        std::size_t enemyIndex,
        MoveDirection direction) const
    {
        const GridPosition3 destination =
            movementDestination(after_.enemies[enemyIndex].cell, direction);
        return !isUnitLocked(board_, after_, after_.enemies[enemyIndex].cell) &&
            displacementEdgeClear(
                after_.enemies[enemyIndex].cell, direction, after_) &&
            cellAllowsEntity(board_, after_, destination) &&
            !movableBlocksAt(after_, destination, after_.movables.size()) &&
            !playerBlocksAt(after_, destination) &&
            !enemyBlocksAt(after_, destination, enemyIndex);
    }

    [[nodiscard]] bool pushEnemy(
        std::size_t enemyIndex,
        MoveDirection direction)
    {
        if (!canPushEnemy(enemyIndex, direction)) {
            return false;
        }
        applyEnemyMove(enemyIndex, direction);
        return true;
    }

    void applyEnemyMove(
        std::size_t enemyIndex,
        MoveDirection direction,
        bool preserveElevation = false)
    {
        const GridPosition3 destination =
            movementDestination(after_.enemies[enemyIndex].cell, direction);
        const bool portalMomentum = portalCarriesMomentum(
            after_.enemies[enemyIndex].cell,
            direction,
            after_.enemies[enemyIndex].sliding);
        const MoveDirection outgoing =
            outgoingDirection(after_.enemies[enemyIndex].cell, direction);
        recordPortalTransit(
            EntityKind::Enemy,
            after_.enemies[enemyIndex].id,
            enemyIndex,
            after_.enemies[enemyIndex].cell,
            direction,
            destination);
        direction = outgoing;
        after_.enemies[enemyIndex].cell = destination;
        const FallResult fall = preserveElevation
            ? FallResult { .cell = destination, .supported = true }
            : enemyFallTarget(board_, after_, enemyIndex, destination);
        fallImpacts_.record(fall);
        after_.enemies[enemyIndex].cell = fall.cell;
        after_.enemies[enemyIndex].fallen = fall.fallen;
        after_.enemies[enemyIndex].dead = !fall.supported;
        const bool fell = fall.cell != destination || fall.fallen || !fall.supported;
        after_.enemies[enemyIndex].sliding =
            (!fell &&
             (portalMomentum || isIceFloor(board_, after_, fall.cell)) &&
             canStartSlide(board_, after_, fall.cell, direction))
            ? std::optional<MoveDirection>(direction)
            : std::nullopt;
        Status& status = status_[entityIndexForEnemy(enemyIndex)];
        ++status.consumed;
        status.active = true;
        status.resolved = true;
        status.movedThisMicro = true;
        status.done = fall.fallen || !fall.supported;
        // Shoved, therefore written, therefore this action's responsibility -
        // including for whoever it has just been parked next to.
        enemyMoved_[enemyIndex] = true;
        enemyMovedThisMicro_[enemyIndex] = true;
    }

    // Gates, overloads, and impacts react as soon as each micro-step settles.
    // Dropped units join the closure because
    // they are written, and count as having just moved for turrets and
    // attacks. One that was not acting (scenery to this step) only falls: it
    // must not pick up this step's input, and a belt it lands on moves it as
    // pending motion on the next step. Crushed units are written too, and
    // are finished.
    [[nodiscard]] bool resolveSupportChanges()
    {
        const SupportChanges changes =
            applySupportChanges(board_, after_, gatesOpen_, plateActivity_, fallImpacts_);
        const auto joinClosure = [this](std::size_t entity, bool finished) {
            Status& status = status_[entity];
            if (!status.active || finished) {
                status.done = true;
            }
            status.active = true;
            status.movedThisMicro = true;
        };
        const UnitIndices& dropped = changes.dropped;
        for (const std::size_t index : dropped.players) {
            joinClosure(entityIndexForPlayer(index), playerDead(after_, index));
        }
        for (const std::size_t index : dropped.movables) {
            joinClosure(index, after_.movables[index].fallen);
        }
        for (const std::size_t index : dropped.enemies) {
            joinClosure(entityIndexForEnemy(index), after_.enemies[index].fallen);
            enemyMoved_[index] = true;
            enemyMovedThisMicro_[index] = true;
        }
        const auto finish = [this](std::size_t entity) {
            Status& status = status_[entity];
            status.active = true;
            status.done = true;
        };
        for (const std::size_t index : changes.crushed.players) {
            finish(entityIndexForPlayer(index));
        }
        for (const std::size_t index : changes.crushed.movables) {
            finish(index);
        }
        for (const std::size_t index : changes.crushed.enemies) {
            finish(entityIndexForEnemy(index));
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
        const RotatedOccupants rotated = applyRotatorActivations(
            board_, after_, rotatorsEngagedAtStart_);
        if (rotated.empty()) {
            return;
        }
        for (const std::size_t index : rotated.players) {
            status_[entityIndexForPlayer(index)].active = true;
        }
        for (const std::size_t index : rotated.enemies) {
            status_[entityIndexForEnemy(index)].active = true;
        }
        std::vector<char> sweeping(movableCount_, 0);
        bool anyTurret = false;
        for (const std::size_t index : rotated.movables) {
            status_[index].active = true;
            if (turretDirection(after_.movables[index])) {
                sweeping[index] = 1;
                anyTurret = true;
            }
        }
        if (anyTurret) {
            resolveReactions(&sweeping);
        }
    }

    // Elevators act after rotators, once the step's movement has settled.
    // Carried units join the closure because they are
    // written, and count as having just moved: a turret sees a unit carried
    // into its line, and an enemy carried next to a hero (or a hero carried
    // next to an enemy) attacks. A carried turret sweeps its line at the new
    // board, like a turret a rotator has turned.
    void resolveElevators()
    {
        if (elevatorCalls_.empty()) return;
        auto requests = elevatorCalls_;
        std::ranges::fill(elevatorCalls_, 0);
        for (std::size_t i = 0; i < requests.size(); ++i) {
            if (elevatorsAnsweredThisAction_[i]) requests[i] = false;
        }
        const ElevatorRiders carried = applyElevatorActivations(
            board_, after_, plateActivity_, std::move(requests));
        for (const std::size_t i : carried.elevators) elevatorsAnsweredThisAction_[i] = true;
        if (carried.empty()) {
            return;
        }
        for (const std::size_t index : carried.players) {
            Status& status = status_[entityIndexForPlayer(index)];
            status.active = true;
            status.movedThisMicro = true;
        }
        for (const std::size_t index : carried.enemies) {
            Status& status = status_[entityIndexForEnemy(index)];
            status.active = true;
            status.movedThisMicro = true;
            enemyMoved_[index] = true;
            enemyMovedThisMicro_[index] = true;
        }
        for (const std::size_t index : carried.movables) {
            status_[index].active = true;
            status_[index].movedThisMicro = true;
        }
        resolveReactions();
    }

    // Minecarts follow linked inputs and travel horizontally along rails.
    void resolveMinecarts()
    {
        const MinecartRiders carried = applyMinecartActivations(
            board_, after_, minecartsEngagedAtStart_, plateActivity_);
        if (carried.empty()) {
            return;
        }
        for (const std::size_t index : carried.players) {
            Status& status = status_[entityIndexForPlayer(index)];
            status.active = true;
            status.movedThisMicro = true;
        }
        for (const std::size_t index : carried.enemies) {
            Status& status = status_[entityIndexForEnemy(index)];
            status.active = true;
            status.movedThisMicro = true;
            enemyMoved_[index] = true;
            enemyMovedThisMicro_[index] = true;
        }
        for (const std::size_t index : carried.movables) {
            status_[index].active = true;
            status_[index].movedThisMicro = true;
        }
        resolveReactions();
    }

    // Track visibility by entity, including inactive targets. Comparing with
    // the previous reaction catches a blocker moving/falling, a gate opening,
    // or a platform moving away, without firing at unchanged idle sightlines.
    using TurretSightlines = std::vector<std::vector<char>>;

    [[nodiscard]] TurretSightlines captureTurretSightlines() const
    {
        TurretSightlines visible(movableCount_);
        for (std::size_t turretIndex = 0; turretIndex < movableCount_;
             ++turretIndex) {
            const auto& turret = after_.movables[turretIndex];
            const auto direction = turretDirection(turret);
            if (turret.dead || turret.fallen || !direction) {
                continue;
            }
            visible[turretIndex].resize(status_.size(), 0);
            for (std::size_t target = 0; target < status_.size(); ++target) {
                bool aliveTarget;
                if (isPlayer(target)) {
                    aliveTarget =
                        !after_.players[playerIndexForEntity(target)].dead;
                } else if (isEnemy(target)) {
                    const auto& enemy =
                        after_.enemies[enemyIndexForEntity(target)];
                    aliveTarget = !enemy.dead && !enemy.fallen;
                } else {
                    const auto& movable = after_.movables[target];
                    aliveTarget = target != turretIndex && !movable.dead &&
                        !movable.fallen && tileTypeIsOrganic(movable.type);
                }
                visible[turretIndex][target] = static_cast<char>(aliveTarget &&
                    turretHasLineOfSight(
                        board_, after_, turret.cell, *direction, cellOf(target)));
            }
        }
        return visible;
    }

    // Finish reactions before the next movement/device phase. Each volley
    // sees one consistent board; its deaths can expose targets for the next
    // volley. Each repeat kills at least one live entity, so chains terminate.
    void resolveReactions(const std::vector<char>* sweepingTurrets = nullptr)
    {
        bool changed;
        do {
            changed = resolveLostClericProtection();
            if (changed) {
                (void)resolveSupportChanges();
            }
            changed = resolveTurretShots(sweepingTurrets) || changed;
            changed = resolveAttacks() || changed;
            if (!fallImpacts_.lostSupports.empty()) {
                (void)resolveSupportChanges();
            }
            sweepingTurrets = nullptr;
        } while (changed);
        markDeadEntitiesDone();
    }

    // Movement and newly opened sightlines trigger shots. Mutually facing
    // turrets remain an ambient event. Collect kills before applying them so
    // the result never depends on turret iteration order within a volley.
    [[nodiscard]] bool resolveTurretShots(
        const std::vector<char>* sweepingTurrets = nullptr)
    {
        TurretSightlines visible = captureTurretSightlines();
        const auto protectedPlayers = clericAttackProtection(board_, after_);
        bool anyKilled = false;
        std::vector<char> killedPlayers(playerCount_, 0);
        std::vector<char> killedMovables(movableCount_, 0);
        std::vector<char> killedEnemies(after_.enemies.size(), 0);
        for (std::size_t turretIndex = 0;
             turretIndex < after_.movables.size();
             ++turretIndex) {
            const GameState::Movable& turret = after_.movables[turretIndex];
            const std::optional<MoveDirection> direction =
                turretDirection(turret);
            if (turret.fallen || turret.dead || !direction) {
                continue;
            }
            auto& status = status_[turretIndex];
            const bool turned = std::exchange(status.turnedTurretThisMicro, false);
            const bool sweeping = status.movedThisMicro || turned ||
                (sweepingTurrets != nullptr &&
                    (*sweepingTurrets)[turretIndex] != 0);
            const auto newlyVisible = [&](std::size_t target) {
                return turretSightlines_[turretIndex].empty() ||
                    !turretSightlines_[turretIndex][target];
            };
            for (std::size_t targetIndex = 0;
                 targetIndex < movableCount_;
                 ++targetIndex) {
                if (targetIndex == turretIndex) {
                    continue;
                }
                const GameState::Movable& target =
                    after_.movables[targetIndex];
                const std::optional<MoveDirection> targetDirection =
                    turretDirection(target);
                if (!visible[turretIndex][targetIndex]) {
                    continue;
                }
                const bool faceEachOther = targetDirection && turretHasLineOfSight(
                    board_,
                    after_,
                    target.cell,
                    *targetDirection,
                    turret.cell);
                if (!sweeping && !status_[targetIndex].movedThisMicro &&
                    !newlyVisible(targetIndex) &&
                    !(faceEachOther &&
                        (status_[turretIndex].active ||
                            status_[targetIndex].active))) {
                    continue;
                }
                killedMovables[targetIndex] = true;
                anyKilled = true;
                if (turretShots_ != nullptr) {
                    turretShots_->push_back({
                        .turret = {
                            EntityKind::Movable,
                            resolvedEntityId(
                                EntityKind::Movable,
                                turret.id,
                                turretIndex),
                        },
                        .target = {
                            EntityKind::Movable,
                            resolvedEntityId(
                                EntityKind::Movable,
                                target.id,
                                targetIndex),
                        },
                        .turretCell = turret.cell,
                        .targetCell = target.cell,
                        .direction = *direction,
                        .beamSegments = turretBeamSegments(
                            board_, after_, turret.cell, *direction, target.cell),
                    });
                }
            }
            for (std::size_t playerIndex = 0;
                 playerIndex < playerCount_;
                 ++playerIndex) {
                const std::size_t entityIndex =
                    entityIndexForPlayer(playerIndex);
                const GameState::Player& player =
                    after_.players[playerIndex];
                if (!player.dead &&
                    (sweeping || status_[entityIndex].movedThisMicro ||
                        newlyVisible(entityIndex) ||
                        (clericAttackProtection_[playerIndex] && !protectedPlayers[playerIndex])) &&
                    visible[turretIndex][entityIndex]) {
                    if (!player.abilities(board_.character()).has(CharacterAbility::AttackImmunity) && !protectedPlayers[playerIndex]) {
                        killedPlayers[playerIndex] = true;
                        anyKilled = true;
                    }
                    if (turretShots_ != nullptr) {
                        turretShots_->push_back({
                            .turret = {
                                EntityKind::Movable,
                                resolvedEntityId(
                                    EntityKind::Movable,
                                    turret.id,
                                    turretIndex),
                            },
                            .target = {
                                EntityKind::Player,
                                resolvedEntityId(
                                    EntityKind::Player,
                                    player.id,
                                    playerIndex),
                            },
                            .turretCell = turret.cell,
                            .targetCell = player.cell,
                            .direction = *direction,
                            .beamSegments = turretBeamSegments(
                                board_, after_, turret.cell, *direction, player.cell),
                        });
                    }
                }
            }
            for (std::size_t enemyIndex = 0;
                 enemyIndex < after_.enemies.size();
                 ++enemyIndex) {
                const GameState::Enemy& enemy = after_.enemies[enemyIndex];
                if (!enemy.dead && !enemy.fallen &&
                    (sweeping || enemyMovedThisMicro_[enemyIndex] ||
                        newlyVisible(entityIndexForEnemy(enemyIndex))) &&
                    visible[turretIndex][entityIndexForEnemy(enemyIndex)]) {
                    killedEnemies[enemyIndex] = true;
                    anyKilled = true;
                    if (turretShots_ != nullptr) {
                        turretShots_->push_back({
                            .turret = {
                                EntityKind::Movable,
                                resolvedEntityId(
                                    EntityKind::Movable,
                                    turret.id,
                                    turretIndex),
                            },
                            .target = {
                                EntityKind::Enemy,
                                resolvedEntityId(
                                    EntityKind::Enemy,
                                    enemy.id,
                                    enemyIndex),
                            },
                            .turretCell = turret.cell,
                            .targetCell = enemy.cell,
                            .direction = *direction,
                            .beamSegments = turretBeamSegments(
                                board_, after_, turret.cell, *direction, enemy.cell),
                        });
                    }
                }
            }
        }

        turretSightlines_ = std::move(visible);
        clericAttackProtection_ = protectedPlayers;
        for (std::size_t playerIndex = 0;
             playerIndex < playerCount_;
             ++playerIndex) {
            if (!killedPlayers[playerIndex]) {
                continue;
            }
            killUnitAndQueueDrop(after_, { EntityKind::Player, playerIndex }, fallImpacts_);
        }
        for (std::size_t enemyIndex = 0;
             enemyIndex < after_.enemies.size();
             ++enemyIndex) {
            if (killedEnemies[enemyIndex]) {
                killUnitAndQueueDrop(after_, { EntityKind::Enemy, enemyIndex }, fallImpacts_);
            }
        }
        for (std::size_t movableIndex = 0;
             movableIndex < movableCount_;
             ++movableIndex) {
            if (!killedMovables[movableIndex]) {
                continue;
            }
            killUnitAndQueueDrop(after_, { EntityKind::Movable, movableIndex }, fallImpacts_);
        }
        plateActivity_.observe(after_);
        return anyKilled;
    }

    void markDeadEntitiesDone()
    {
        for (std::size_t i = 0; i < movableCount_; ++i) {
            if (after_.movables[i].dead) {
                status_[i].done = true;
            }
        }
        for (std::size_t i = 0; i < playerCount_; ++i) {
            if (playerDead(after_, i)) {
                status_[entityIndexForPlayer(i)].done = true;
            }
        }
        for (std::size_t i = 0; i < enemyCount_; ++i) {
            if (after_.enemies[i].dead || after_.enemies[i].fallen) {
                after_.enemies[i].sliding.reset();
                status_[entityIndexForEnemy(i)].done = true;
            }
        }
    }

    // Enemies kill orthogonally adjacent players.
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
    // written.
    [[nodiscard]] bool resolveAttacks()
    {
        bool anyKilled = false;
        const auto protectedPlayers = clericAttackProtection(board_, after_);
        for (std::size_t playerIndex = 0;
             playerIndex < playerCount_;
             ++playerIndex) {
            GameState::Player& player = after_.players[playerIndex];
            if (player.dead || player.abilities(board_.character()).has(CharacterAbility::AttackImmunity) || protectedPlayers[playerIndex]) {
                continue;
            }

            bool threatened = false;
            bool byMovedEnemy = false;
            for (std::size_t i = 0; i < after_.enemies.size(); ++i) {
                const GameState::Enemy& enemy = after_.enemies[i];
                if (enemy.fallen || enemy.dead ||
                    enemy.cell.z != player.cell.z) {
                    continue;
                }
                if (std::abs(enemy.cell.x - player.cell.x) +
                        std::abs(enemy.cell.y - player.cell.y) != 1) {
                    continue;
                }
                threatened = true;
                byMovedEnemy = byMovedEnemy || enemyMoved_[i];
            }
            if (!threatened) {
                continue;
            }

            const std::size_t entityIndex = entityIndexForPlayer(playerIndex);
            if (!status_[entityIndex].active && !byMovedEnemy) {
                continue;
            }
            status_[entityIndex].active = true;
            killUnitAndQueueDrop(after_, { EntityKind::Player, playerIndex }, fallImpacts_);
            anyKilled = true;
        }
        plateActivity_.observe(after_);
        return anyKilled;
    }

    // Losing an aura can drop a bystander outside the moving action's scope.
    // Join it to the closure so saves, animation and undo own that consequence.
    [[nodiscard]] bool resolveLostClericProtection()
    {
        bool attackProtectionLost = false;
        const auto protectedNow = clericAttackProtection(board_, after_);
        for (std::size_t i = 0; i < playerCount_; ++i) {
            if (!after_.players[i].dead && clericAttackProtection_[i] && !protectedNow[i]) {
                auto& status = status_[entityIndexForPlayer(i)];
                if (!status.active) status.done = true;
                status.active = true;
                attackProtectionLost = true;
            }
        }
        const auto dropped = dropLostClericProtection(board_, after_, clericProtection_, fallImpacts_);
        for (const std::size_t i : dropped) {
            auto& status = status_[entityIndexForPlayer(i)];
            status.active = true;
            status.movedThisMicro = true;
            status.done = true;
        }
        plateActivity_.observe(after_);
        return attackProtectionLost || !dropped.empty();
    }

    // Moves one tile, resolves the fall, and updates slide momentum.
    // Water momentum uses the same state and action legs as ice slides.
    // An impulse carries a leaf through open water until a current takes
    // over. An ordinary hero shove may also beach an idle leaf.
    void applyMovableMove(
        std::size_t index,
        MoveDirection direction,
        GridPosition3 target,
        bool preserveElevation = false,
        bool ridingStream = false)
    {
        const GridPosition3 from = after_.movables[index].cell;
        const bool padCoasting = after_.movables[index].type == TileType::LilyPad &&
            after_.movables[index].sliding.has_value();
        const auto riders = platformRiders(after_, index);
        target =
            transportedLanding(after_.movables[index].cell, direction, target);
        const auto boardingPad = roundRockPadAt(index, target);
        if (boardingPad) {
            ++target.z;
        }
        const bool portalMomentum = portalCarriesMomentum(
            after_.movables[index].cell,
            direction,
            after_.movables[index].sliding);
        const MoveDirection outgoing =
            outgoingDirection(after_.movables[index].cell, direction);
        recordPortalTransit(
            EntityKind::Movable,
            after_.movables[index].id,
            index,
            after_.movables[index].cell,
            direction,
            target);
        movableMovedDirections_[index] = direction;
        int riderTurns = 0;
        if (const auto crossing = board_.portalCrossing(
                after_.movables[index].cell, directionOffset(direction))) {
            riderTurns = crossing->quarterTurns;
            after_.movables[index].quarterTurns = addQuarterTurns(
                after_.movables[index].quarterTurns, crossing->quarterTurns);
        }
        direction = outgoing;
        after_.movables[index].cell = target;
        const FallResult fall = preserveElevation
            ? FallResult { .cell = target, .supported = true }
            : movableFallTarget(board_, after_, index, target);
        fallImpacts_.record(fall);
        const bool skipping = tileTypeIsSkippingStone(after_.movables[index].type) &&
            !boardingPad && isUnfilledWater(board_, after_, fall.cell);
        const bool fell = fall.cell.z != target.z || !fall.supported || (fall.fallen && !skipping);
        after_.movables[index].cell = fall.cell;
        after_.movables[index].fallen = fall.fallen && !skipping;
        after_.movables[index].dead = !fall.supported;
        const bool padInStream = after_.movables[index].type == TileType::LilyPad &&
            floatingPadStreamAt(fall.cell);
        // Finish the push at the first current tile even if either source
        // has movement budget left. Later stream motion is ambient.
        status_[index].interceptedByStream = padInStream && !ridingStream;
        const bool coasting = padCoasting &&
            isUnfilledWater(board_, after_, fall.cell);
        const bool slippery = portalMomentum ||
            after_.movables[index].type == TileType::Ice ||
            isIceFloor(board_, after_, fall.cell);
        after_.movables[index].sliding =
            !padInStream && (skipping || coasting || (!fell && slippery &&
             canStartSlide(board_, after_, fall.cell, direction)))
            ? std::optional<MoveDirection>(direction)
            : std::nullopt;
        if (boardingPad) {
            auto& pad = after_.movables[*boardingPad];
            after_.movables[index].sliding.reset();
            if (isUnfilledWater(board_, after_, pad.cell)) {
                const bool boardingOnStream = floatingPadStreamAt(pad.cell);
                pad.sliding = boardingOnStream ? std::nullopt : std::optional(direction);
                auto& padStatus = status_[*boardingPad];
                padStatus.interceptedByStream = boardingOnStream;
                padStatus.active = true;
                padStatus.done = false;
                padStatus.resolved = true;
                padStatus.movedThisMicro = true;
                ++padStatus.consumed;
            }
        }
        if (skipping) {
            pushRoundRockWake(index, direction);
        }
        ++status_[index].consumed;
        applyRiderMoves(riders, from, fall.cell, riderTurns);
        if (!fall.supported) {
            queueUnsupportedRiders(after_, fall.cell, fallImpacts_);
        }
    }

    int facePlayer(std::size_t index, MoveDirection direction)
    {
        auto& player = after_.players[index];
        const int turns = quarterTurnsBetween(playerFacing(player), direction);
        player.facing = direction;
        return turns;
    }

    bool turnPlayerInPlace(std::size_t index, MoveDirection direction)
    {
        if (after_.players[index].character.value_or(board_.character()) == CharacterType::Engineer) {
            return false;
        }
        status_[entityIndexForPlayer(index)].inputDirection = direction;
        const int turns = facePlayer(index, direction);
        if (turns == 0) {
            return false;
        }
        const auto cell = after_.players[index].cell;
        applyRiderMoves(stackAbove(after_, cell), cell, cell, turns);
        return true;
    }

    bool faceBlockedCopies()
    {
        if (!playerInput_) return false;
        bool turned = false;
        for (std::size_t index = 0; index < playerCount_; ++index) {
            if (playerDead(after_, index) || status_[entityIndexForPlayer(index)].inputDirection) continue;
            const auto controller = playerControllerId(after_, index);
            const bool groupActed = std::ranges::any_of(after_.players, [&](const auto& hero) {
                const auto other = static_cast<std::size_t>(&hero - after_.players.data());
                return !hero.dead && playerControllerId(after_, other) == controller &&
                    status_[entityIndexForPlayer(other)].inputDirection.has_value();
            });
            if (!groupActed) continue;
            turned = turnPlayerInPlace(index, *playerInput_) || turned;
        }
        return turned;
    }

    void applyRiderMoves(
        const std::vector<LiveUnitAt>& riders, GridPosition3 from, GridPosition3 to,
        int turns = 0)
    {
        const bool translated = from != to;
        if (!translated && turns == 0) {
            return;
        }
        for (const LiveUnitAt rider : riders) {
            if (turns != 0) {
                rotateUnit(after_, rider, turns);
            }
            if (!translated) {
                // Turning in place leaves momentum and tile occupancy intact.
                // A carried turret still sweeps its new direction once.
                if (rider.kind == EntityKind::Movable &&
                    turretDirection(after_.movables[rider.index])) {
                    status_[rider.index].turnedTurretThisMicro = true;
                }
                continue;
            }
            setUnitCell(after_, rider, riderLanding(from, to, unitCell(after_, rider)));
            const std::size_t riderIndex = entityIndexForUnit(rider);
            slidingOf(riderIndex).reset();
            Status& riderStatus = status_[riderIndex];
            ++riderStatus.consumed;
            riderStatus.active = true;
            riderStatus.resolved = true;
            riderStatus.movedThisMicro = true;
            riderStatus.done = true;
            if (rider.kind == EntityKind::Enemy) {
                enemyMoved_[rider.index] = true;
                enemyMovedThisMicro_[rider.index] = true;
            } else if (rider.kind == EntityKind::Player) {
                applyWardrobeSwap(rider.index);
            }
        }
    }

    void applyPlayerMove(
        std::size_t entityIndex,
        MoveDirection direction,
        GridPosition3 target,
        const FallResult* simultaneousLanding = nullptr,
        int stepDistance = 1,
        bool beamTeleport = false)
    {
        const std::size_t playerIndex = playerIndexForEntity(entityIndex);
        const GridPosition3 from = playerCell(after_, playerIndex);
        const auto riders = stackAbove(after_, from);
        if (!beamTeleport) target = transportedLanding(
            playerCell(after_, playerIndex), direction, target);
        const bool portalMomentum = !beamTeleport && portalCarriesMomentum(
            playerCell(after_, playerIndex),
            direction,
            playerSliding(after_, playerIndex),
            stepDistance);
        const MoveDirection outgoing = beamTeleport ? direction
            : outgoingDirection(playerCell(after_, playerIndex), direction);
        if (!beamTeleport) recordPortalTransit(
            EntityKind::Player,
            after_.players[playerIndex].id,
            playerIndex,
            playerCell(after_, playerIndex),
            direction,
            target);
        direction = outgoing;
        status_[entityIndex].inputDirection = direction;
        playerCell(after_, playerIndex) = target;
        const FallResult fall = simultaneousLanding
            ? *simultaneousLanding
            : playerFallTarget(board_, after_, playerIndex, target);
        fallImpacts_.record(fall);
        const bool died = fall.fallen || !fall.supported;
        const bool fell = fall.cell.z != target.z || died;
        playerCell(after_, playerIndex) = fall.cell;
        playerDead(after_, playerIndex) = died;
        after_.players[playerIndex].drowned = fall.fallen;
        playerSliding(after_, playerIndex) =
            (!fell && !playerDead(after_, playerIndex) &&
             (portalMomentum || isIceFloor(board_, after_, fall.cell)) &&
             canStartSlide(board_, after_, fall.cell, direction, playerIndex))
            ? std::optional<MoveDirection>(direction)
            : std::nullopt;
        if (!fell && !playerDead(after_, playerIndex)) {
            applyWardrobeSwap(playerIndex);
        }
        if (!died && elevatorPlatformAt(board_, after_, fall.cell)) {
            // Even a fast walk ends on the plate for this ride.
            status_[entityIndex].done = true;
            playerSliding(after_, playerIndex).reset();
        }
        ++status_[entityIndex].consumed;
        applyRiderMoves(riders, from, fall.cell, facePlayer(playerIndex, direction));
        if (died) {
            queueUnsupportedRiders(after_, fall.cell, fallImpacts_);
        }
    }

    void applyWardrobeSwap(std::size_t playerIndex)
    {
        const GridPosition3 cell = playerCell(after_, playerIndex);
        const auto found = std::ranges::find(
            after_.wardrobes, cell, &GameState::Wardrobe::cell);
        if (found == after_.wardrobes.end()) {
            return;
        }
        GameState::Player& player = after_.players[playerIndex];
        const CharacterType previous = player.character.value_or(
            board_.character());
        player.character = found->character;
        found->character = previous;
    }

    // Thieves drag the movable unit immediately behind them into the cell they
    // vacate. The pull is part of the same micro-step as the player move, so
    // it is atomic for planning, undo, reservations, and presentation. Pulled
    // objects join the action's causal closure exactly as pushed objects do.
    void applyPlayerMoveAndPull(
        std::size_t entityIndex,
        MoveDirection direction,
        GridPosition3 target,
        const FallResult* resolvedFall = nullptr)
    {
        const std::size_t playerIndex = playerIndexForEntity(entityIndex);
        const GridPosition3 vacated = playerCell(after_, playerIndex);
        std::optional<ChainEntity> pulled;
        if (after_.players[playerIndex].abilities(board_.character()).has(CharacterAbility::Pull)) {
            const GridPosition3 pullSource =
                movementTarget(vacated, oppositeDirection(direction));
            if (const std::optional<ChainEntity> entity =
                    pushableAt(after_, pullSource)) {
                const bool canDisplace = entity->movable
                    ? canDisplaceThisMicro(entity->index)
                    : !enemyMovedThisMicro_[entity->index];
                if (canDisplace && !board_.hasFenceBetween(pullSource, vacated) &&
                    !isUnitLocked(board_, after_, pullSource)) {
                    pulled = entity;
                }
            }
        }

        applyPlayerMove(entityIndex, direction, target, resolvedFall,
            status_[entityIndex].stepDistance, status_[entityIndex].beamJump.has_value());
        if (!pulled) {
            return;
        }

        // A follower enters the vacated tile normally; only crossing its
        // own active edge can transport it to a remote exit.
        const GridPosition3 pulledFrom = pulled->movable
            ? after_.movables[pulled->index].cell
            : after_.enemies[pulled->index].cell;
        const GridPosition3 landing =
            movementDestination(pulledFrom, direction);
        if (!cellAllowsEntity(board_, after_, landing) || occupied(landing) ||
            (pulled->movable && !canCarryPlatformRiders(pulled->index, landing))) {
            return;
        }
        if (pulled->movable) {
            applyMovableMove(pulled->index, direction, landing);
            status_[pulled->index].resolved = true;
            status_[pulled->index].movedThisMicro = true;
            status_[pulled->index].done = false;
            status_[pulled->index].active = true;
        } else {
            applyEnemyMove(pulled->index, direction);
        }
    }

    void settleBlocked()
    {
        for (std::size_t i = 0; i < status_.size(); ++i) {
            if (status_[i].intent && !status_[i].movedThisMicro) {
                cancelAndFinish(i, true);
                if (status_[i].robotDriven) {
                    after_.movables[i].quarterTurns = addQuarterTurns(
                        after_.movables[i].quarterTurns, 2);
                    status_[i].done = true;
                }
            }
        }
    }

    const Puzzle& board_;
    GameState& after_;
    const PressurePlateActivityTracker plateActivity_;
    const std::optional<MoveDirection> playerInput_;
    const StepRates& rates_;
    const bool deferLilyPadStreamRides_;
    const std::size_t originalMovableCount_;
    const std::size_t movableCount_;
    const std::size_t playerCount_;
    const std::size_t enemyCount_;
    std::vector<Status> status_;
    // Tracks whether enemy movement in this action caused a new attack.
    std::vector<char> enemyMoved_;
    // Motion triggers count only in the current micro-step; visibility edges
    // also catch targets exposed by blockers, devices, and previous deaths.
    std::vector<char> enemyMovedThisMicro_;
    // Last volley's visibility, sampled before its kills are applied.
    TurretSightlines turretSightlines_;
    std::vector<char> clericProtection_;
    // Sampled with the previous volley, so loss of protection exposes even
    // a stationary ally when its Cleric leaves or is removed.
    std::vector<char> clericAttackProtection_;
    // Direction of each successful movable displacement in the current
    // micro-step. Linked groups react after ordinary resolution completes.
    std::vector<std::optional<MoveDirection>> movableMovedDirections_;
    std::vector<TurretShot>* turretShots_ = nullptr;
    std::vector<PortalTransit>* portalTransits_ = nullptr;
    std::vector<CrystalChange>* crystalChanges_ = nullptr;
    std::vector<PistonChange>* pistonChanges_ = nullptr;
    FallImpacts fallImpacts_;
    bool suppressBardInfluences_ = false;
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
    // Which gates were open when last looked at (see applySupportChanges). Unlike
    // the engagement samples above this is kept current through the step,
    // so a gate that closes and opens again drops what has since stepped on.
    std::vector<char> gatesOpen_;
};

void applyPistonChanges(const Puzzle& puzzle, const GameState& before,
    GameState& after, bool* pressurePlateActivityChanged,
    std::vector<PistonChange>* pistonChanges, bool finishButtonPulse)
{
    if (puzzle.pistons().empty() && !finishButtonPulse) return;
    const StepRates rates { .playerMove = 0, .slide = 0, .conveyor = 0, .robot = 0 };
    MicroStepResolver resolver(puzzle, before, after, std::nullopt, rates, StepScope {},
        nullptr, nullptr, pressurePlateActivityChanged, nullptr, pistonChanges);
    resolver.resolvePistonDevices();
    if (finishButtonPulse) resolver.finishButtonPulse();
}

} // namespace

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
    return scopedStepWithEvents(
        puzzle, state, playerInput, rates, StepScope {});
}

GameState scopedStep(
    const Puzzle& puzzle,
    const GameState& state,
    std::optional<MoveDirection> playerInput,
    const StepRates& rates,
    const StepScope& scope)
{
    GameState after = state;
    MicroStepResolver resolver(puzzle, state, after, playerInput, rates, scope);
    resolver.run();
    return after;
}

StepResult scopedStepWithEvents(
    const Puzzle& puzzle,
    const GameState& state,
    std::optional<MoveDirection> playerInput,
    const StepRates& rates,
    const StepScope& scope)
{
    StepResult result { .state = state };
    MicroStepResolver resolver(
        puzzle,
        state,
        result.state,
        playerInput,
        rates,
        scope,
        &result.turretShots,
        &result.portalTransits,
        &result.pressurePlateActivityChanged,
        &result.crystalChanges,
        &result.pistonChanges);
    resolver.run();
    result.playerPushedAlly = resolver.playerPushedAlly();
    return result;
}

} // namespace sokoban::rules
