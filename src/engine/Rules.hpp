#pragma once

#include "engine/BeamColor.hpp"
#include "engine/EntityId.hpp"
#include "engine/Math.hpp"
#include "engine/Puzzle.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace sokoban {

enum class MoveDirection : uint8_t {
    Up,
    Down,
    Left,
    Right,
};

// Complete gameplay state for one board: everything the rules need besides
// the static Puzzle. Values of this type are cheap to copy and compare, which
// is what step application, undo history, and tests are built on.
//
// `sliding` fields retain movement momentum: ice slides, round rocks skipping
// over water, and lily pads coasting from a stone or its wake. Momentum moves
// one tile in its direction every world step until blocked or reaching shore.
// A coasting lily pad stops in the final water cell and keeps its riders.
struct GameState {
    struct Player {
        EntityId id = invalidEntityId;
        GridPosition3 cell {};
        // Authored heroes carry a concrete character. A player constructed
        // without one uses the puzzle's default character.
        std::optional<CharacterType> character;
        // Independently controlled authored heroes use their own id. Mirror
        // copies inherit this value from their source and therefore continue
        // to share that source's input.
        EntityId controller = invalidEntityId;
        bool dead = false;
        // Death and submersion are separate facts: enemy attacks leave the
        // actor on the board, while water deaths render below the surface.
        bool drowned = false;
        std::optional<MoveDirection> sliding;
        // An upward or downward mirror has put it down on its side, and it has
        // yet to come to its feet. That is a fall, however short, so pink light
        // that goes up or down takes it along even from a floor.
        bool tumbling = false;
        // Clockwise quarter turns (0-3) applied by rotators or a carrier.
        uint8_t quarterTurns = 0;

        // Additive powers that travel with this player through wardrobe changes.
        CharacterAbilityGrants abilityGrants {};
        // Last movement heading. Legacy states start facing down, with their
        // authored turns applied. Carried units turn by changes in this heading.
        std::optional<MoveDirection> facing;

        // The way the hero went into the wardrobe it stands in, when that is
        // one of the two ways through it. Going on that way changes the hero.
        std::optional<MoveDirection> enteredWardrobe {};

        // Gem identities in pickup order. Held gems remain indexed in movables
        // with dead set, so they do not occupy or render in the world.
        std::vector<EntityId> carriedGems {};

        [[nodiscard]] constexpr CharacterAbilities abilities(
            CharacterType fallback) const
        {
            auto result = baseCharacterAbilities(character.value_or(fallback));
            if (result.pushPower != CharacterAbilities::unlimitedPush) {
                const int power = result.pushPower + abilityGrants.pushPower;
                result.pushPower = power < CharacterAbilityGrants::unlimitedPush
                    ? power : CharacterAbilities::unlimitedPush;
            }
            result.flags |= abilityGrants.flags;
            if (abilityGrants.pushPower != 0) {
                result.grant(CharacterAbility::PushEnemy);
            }
            return result;
        }

        bool operator==(const Player&) const = default;
    };

    struct CrystalOrigin {
        // An enemy and a turret have no character. Heroes retain their
        // controller and grants.
        std::optional<CharacterType> character;
        EntityId controller = invalidEntityId;
        CharacterAbilityGrants abilityGrants {};
        uint8_t quarterTurns = 0;
        std::optional<MoveDirection> facing;

        std::vector<EntityId> carriedGems {};
        // The turret it was. The crystal keeps the turns of one.
        std::optional<TileType> turret {};

        bool operator==(const CrystalOrigin&) const = default;
    };

    struct Movable {
        EntityId id = invalidEntityId;
        TileType type = TileType::Rock;
        GridPosition3 cell {};
        bool fallen = false;
        // Destroyed turrets stay in the indexed state for stable identity and
        // undo/save deltas, but no longer block, move, fire, or render.
        bool dead = false;
        std::optional<MoveDirection> sliding;
        // As for a hero.
        bool tumbling = false;
        // Clockwise quarter turns (0-3) applied since the unit was authored.
        // Carriers and portals turn payloads too. Turrets fire and robots patrol along their
        // authored direction turned by this amount. Robots also add two
        // quarter turns when a blocked patrol reverses direction.
        uint8_t quarterTurns = 0;
        std::optional<CrystalOrigin> crystalOrigin {};

        bool operator==(const Movable&) const = default;
    };

    struct Enemy {
        EntityId id = invalidEntityId;
        GridPosition3 cell {};
        bool fallen = false;
        // Killed enemies leave gameplay without masquerading as water falls.
        // They no longer block, support, attack, occlude, or render.
        bool dead = false;
        std::optional<MoveDirection> sliding;
        // As for a hero.
        bool tumbling = false;
        // Clockwise quarter turns (0-3) applied by rotator plates. It has no
        // rule effect: the presentation turns the enemy when this changes and
        // returns it to facing the nearest hero when the next action begins.
        uint8_t quarterTurns = 0;

        bool operator==(const Enemy&) const = default;
    };

    // Where an elevator's platform is, one entry per Puzzle::elevators() record
    // in the same order. Screens without elevators have an empty list.
    struct Elevator {
        // The plate and the first rider share a cell, even over open air.
        GridPosition3 cell {};
        // Index of the current stop in the elevator's two authored levels.
        uint8_t phase = 0;

        bool operator==(const Elevator&) const = default;
    };

    // Current stop of each Puzzle::minecarts() record, in the same order.
    struct Minecart {
        GridPosition3 cell {};
        // Open routes use a back-and-forth phase; loops use a wrapping stop
        // index. uint16 leaves ample room for authored board-sized routes.
        uint16_t phase = 0;

        bool operator==(const Minecart&) const = default;
    };

    struct Wardrobe {
        GridPosition3 cell {};
        CharacterType character = CharacterType::Lorekeeper;

        bool operator==(const Wardrobe&) const = default;
    };

    struct Piston {
        bool extended = false;

        bool operator==(const Piston&) const = default;
    };

    std::vector<Player> players;
    std::vector<Movable> movables;
    std::vector<Enemy> enemies;
    std::vector<Elevator> elevators;
    std::vector<Minecart> minecarts;
    std::vector<Piston> pistons;
    std::vector<Wardrobe> wardrobes;
    // Button signals are high only while Activate resolves its ON phase.
    // The OFF phase settles before the action returns. Legacy snapshots may
    // retain pulses until the next world step. Eligibility is sampled before
    // reflection, so copies cannot press newly reached buttons in that action.
    std::vector<GridPosition3> activeButtons;
    // Levers latch until another Activate action toggles them off. Cells are
    // stored in Puzzle::pressurePlates() order, independent of hero order.
    std::vector<GridPosition3> activeLevers;
    // Gates permanently opened by Red light, in Puzzle::gates() (z/y/x) order.
    // This state survives leaving the light and is restored by undo/restart.
    std::vector<GridPosition3> unlockedGates;
    // Collected floor items, in authored z/y/x order for this board.
    std::vector<GridPosition3> collectedPowerups {};
    // Broken support cells, one layer below the units that left them.
    // Kept in z/y/x order so simultaneous departures have a canonical state.
    std::vector<GridPosition3> crumbledFloors {};

    bool operator==(const GameState&) const = default;
};

// Pure, headless gameplay rules. Nothing here touches rendering, input,
// animation, or the file system; every function is a deterministic function
// of its arguments.
//
// Time advances in discrete world steps. Within one step, every entity moves
// at most its per-step rate in movement attempts (see StepRates). A hero's
// attempt covers its step distance, which defaults to one tile; only its
// origin and destination participate in collisions and reactions. All
// entities move simultaneously: an entity blocked only by
// another entity that vacates its cell this step still advances.
namespace rules {

[[nodiscard]] MoveDirection playerFacing(const GameState::Player& player);
// The nearest hero supporting a unit at this cell through a contiguous stack.
[[nodiscard]] std::optional<std::size_t> carryingPlayer(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);

// Movement attempts per world step, by movement source. The step
// algorithm supports any non-negative rate: repeated movement resolves as
// simultaneous micro-steps, each covering the actor's step distance, so faster
// entities still interact correctly with slower ones (blocking, vacating, pushing).
struct StepRates {
    int playerMove = 1; // input-driven walking and pushing
    int slide = 1;      // ice-slide momentum (all movable units)
    int conveyor = 1;   // belt riders
    int robot = 1;      // autonomous robot patrol

    bool operator==(const StepRates&) const = default;
};

// A presentation cue emitted at the exact point where rule resolution decides
// that a turret has a clear shot. Keeping this in the rules result means
// visuals never have to guess whether a death came from a turret, an enemy, or
// water, and a volley can retain every firing turret.
struct TurretRaySegment {
    GridPosition3 from {};
    GridPosition3 to {};
    // Half a tile from the middle of the cell, as in BeamSegment.
    GridPosition3 fromEdge {};
    GridPosition3 toEdge {};
    bool operator==(const TurretRaySegment&) const = default;
};

struct TurretShot {
    EntityTarget turret;
    EntityTarget target;
    GridPosition3 turretCell {};
    GridPosition3 targetCell {};
    MoveDirection direction = MoveDirection::Up;
    std::vector<TurretRaySegment> beamSegments;

    bool operator==(const TurretShot&) const = default;
};

struct PortalTransit {
    EntityTarget target;
    GridPosition3 from {};
    GridPosition3 entrance {};
    GridPosition3 exit {};
    MoveDirection direction = MoveDirection::Up; // outgoing
    MoveDirection entryDirection = MoveDirection::Up;
    bool operator==(const PortalTransit&) const = default;
};

struct CrystalChange {
    EntityId actor = invalidEntityId;
    GridPosition3 cell {};

    bool operator==(const CrystalChange&) const = default;
};

// A committed actuator pose change, in rule-resolution order. The fixed
// base cell identifies the piston even when a stroke retracts again before
// the action ends. Presentation metadata only; never part of GameState.
struct PistonChange {
    GridPosition3 cell {};
    bool extended = false;

    bool operator==(const PistonChange&) const = default;
};

// Part of the way of a falling or rising unit that the states before and after
// do not show. Light took it over this part at once, orange for a longer way
// and pink to the end of its beam, or a piston that points up raised it, which
// has no color. `to` is where it arrives, before it falls on. What the unit
// carries has entries of its own. Presentation metadata only.
struct LightMove {
    EntityTarget target;
    GridPosition3 from {};
    GridPosition3 to {};
    std::optional<BeamColor> color;
    // An elevator that went up began it, rather than a fall or a piston.
    bool onElevator = false;

    bool operator==(const LightMove&) const = default;
};

struct StepResult {
    GameState state;
    std::vector<TurretShot> turretShots;
    std::vector<PortalTransit> portalTransits;
    std::vector<CrystalChange> crystalChanges;
    // Includes activity that changes and returns to its starting value within
    // one world step. Transient planning metadata, never part of GameState.
    bool pressurePlateActivityChanged = false;
    // An input-driven move actually displaced another player.
    bool playerPushedAlly = false;
    std::vector<PistonChange> pistonChanges;
    std::vector<LightMove> lightMoves;
    // The board once the lift that a hero called had come, before that hero
    // walked onto it.
    std::optional<GameState> calledLift;

    bool operator==(const StepResult&) const = default;
};

// Whoever a turret attacks where it starts is dead already.
[[nodiscard]] GameState initialState(const Puzzle& puzzle);
// Grant a floor item's power to the living hero occupying it and mark that
// item collected. Returns whether any item was collected.
bool collectPowerups(const Puzzle& puzzle, GameState& state);

[[nodiscard]] bool anyPlayerDead(const GameState& state);
// Nobody is left to play with. A board without heroes, as when all of them are
// crystals, is not one of these.
[[nodiscard]] bool allPlayersDead(const GameState& state);

// A living Cleric always shares attack immunity with its four same-layer
// neighbours. An attack on the Cleric or a protected neighbour activates
// gravity immunity for that entire aura, including the Cleric itself.
// Both masks derive from direct attacks on the live board, without relaying.
[[nodiscard]] std::vector<char> clericAttackProtection(
    const Puzzle& puzzle, const GameState& state);
[[nodiscard]] std::vector<char> clericGravityProtection(
    const Puzzle& puzzle, const GameState& state);
// The output and scratch each have one entry per player and do not overlap.
void clericGravityProtection(const Puzzle& puzzle, const GameState& state,
    std::span<char> protectedPlayers, std::span<char> attackedPlayers);

[[nodiscard]] EntityId playerControllerId(
    const GameState& state, std::size_t playerIndex);

[[nodiscard]] GridPosition directionOffset(MoveDirection direction);
// A hero's base abilities and saved grants, with powers from the beams
// currently lighting its cell. These derived powers are never stored.
[[nodiscard]] CharacterAbilities heroAbilities(
    const Puzzle& puzzle, const GameState& state, std::size_t playerIndex);
// Step distance is distinct from movement rate. It is sampled at a hero's
// origin for each attempt; things between origin and destination are skipped.
[[nodiscard]] int heroStepDistance(
    const Puzzle& puzzle, const GameState& state, std::size_t playerIndex);
// A walking attempt's destination before collision, pushing and gravity.
// Pink light replaces the ordinary step with its directional endpoint.
struct HeroMovementTarget {
    GridPosition3 cell {};
    std::optional<BeamColor> teleportBeam;
    bool lethal = false;

    bool operator==(const HeroMovementTarget&) const = default;
};
[[nodiscard]] HeroMovementTarget heroMovementTarget(
    const Puzzle& puzzle, const GameState& state, std::size_t playerIndex,
    MoveDirection direction);
// Where a hero in orange light would land, past the cells it steps over.
// Nothing when this step is an ordinary one, or pink light or a portal takes it.
[[nodiscard]] std::optional<GridPosition3> heroStrideTarget(
    const Puzzle& puzzle, const GameState& state, std::size_t playerIndex,
    MoveDirection direction);
[[nodiscard]] GridPosition3 movementTarget(
    GridPosition3 origin, MoveDirection direction, int stepDistance = 1);
// The way that a directional tile faces, for those that start out facing north.
[[nodiscard]] std::optional<MoveDirection> tileDirection(TileType tile);
[[nodiscard]] std::optional<MoveDirection> conveyorDirectionForTile(TileType tile);
[[nodiscard]] std::optional<MoveDirection> waterStreamDirectionForTile(TileType tile);
// A stream occupies the water volume immediately below a floating unit.
[[nodiscard]] std::optional<MoveDirection> waterStreamDirectionAt(const Puzzle& puzzle, GridPosition3 position);
// Includes water currents below the cell as well as belts in the cell.
[[nodiscard]] std::optional<MoveDirection> conveyorDirectionAt(const Puzzle& puzzle, GridPosition3 position);
// Filled water blocks its current; an ordinary belt remains active.
[[nodiscard]] std::optional<MoveDirection> conveyorDirectionAt(const Puzzle& puzzle, const GameState& state, GridPosition3 position);
[[nodiscard]] std::optional<MoveDirection> turretDirectionForTile(TileType tile);
[[nodiscard]] std::optional<MoveDirection> robotDirectionForTile(TileType tile);
// Live patrol direction, including reversals and turns from rotators/portals.
[[nodiscard]] std::optional<MoveDirection> robotDirection(
    const GameState::Movable& movable);
// `direction` turned by `quarterTurns` clockwise quarter turns (negative
// values turn counter-clockwise).
[[nodiscard]] MoveDirection rotateDirection(
    MoveDirection direction, int quarterTurns);
// Clockwise quarter turns from one direction to the other, 0-3.
[[nodiscard]] int quarterTurnsBetween(MoveDirection from, MoveDirection to);
// Quarter turns that make a model look in a direction. Models are built to
// look Down.
[[nodiscard]] inline uint32_t facingQuarterTurns(MoveDirection direction)
{
    return static_cast<uint32_t>(quarterTurnsBetween(MoveDirection::Down, direction));
}
// `quarterTurns` advanced by a signed number of quarter turns, kept in 0-3.
[[nodiscard]] uint8_t addQuarterTurns(uint8_t quarterTurns, int delta);
// The direction a live turret movable fires: its authored tile direction
// turned by the quarter turns rotator plates have applied. Empty for
// anything that is not a turret.
[[nodiscard]] std::optional<MoveDirection> turretDirection(
    const GameState::Movable& movable);
// Quarter turns rotators have applied to the mirror at `cell` (0 if none).
[[nodiscard]] uint8_t mirrorQuarterTurnsAt(
    const GameState& state, GridPosition3 cell);
// The mirror tile currently at `cell`, including rotator turns. Empty when
// the cell holds no mirror. Either kind of mirror answers: this is what a
// beam asks.
[[nodiscard]] std::optional<TileType> mirrorTileAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);
// A corner in a line of sight, where both cells are that of the mirror, or a
// portal that it goes through.
struct SightTurn {
    GridPosition3 from {};
    GridPosition3 to {};
};
// What a Witch who looks `facing` sees and changes places with, and the way there.
struct WitchSight {
    GridPosition3 cell {};
    std::vector<SightTurn> turns;
};
[[nodiscard]] std::optional<WitchSight> witchSight(const Puzzle& puzzle,
    const GameState& state, std::size_t playerIndex, MoveDirection facing);
// The same for magic mirrors only, which is what Activate asks. To a
// reflection a plain mirror is one more solid unit: it reflects nothing,
// passes nothing on, and blocks a sightline as a rock does.
[[nodiscard]] std::optional<TileType> magicMirrorTileAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);
// The two sides a mirror reflects between, as offsets from its cell toward
// the neighbours it faces. The second face of a vertical mirror is up or down. What arrives through one leaves through the other;
// anything arriving from another side meets the mirror's back. The same for
// both kinds of mirror. Empty for a tile that is not a mirror.
struct MirrorFaces {
    GridPosition3 first {};
    GridPosition3 second {};
};
[[nodiscard]] std::optional<MirrorFaces> mirrorFaces(TileType tile);
// Whether an elevator's platform closes the way straight up or down between a
// cell and the one that `offset` leads to. It is the only floor that is not a
// block of its own under the cell it carries.
[[nodiscard]] bool platformClosesWay(
    const Puzzle& puzzle, const GameState& state, GridPosition3 from, GridPosition3 offset);

// The two stops alternate. Incomplete editor previews stay at stop zero.
[[nodiscard]] std::size_t elevatorStopIndex(
    std::size_t stopCount, uint8_t phase);
[[nodiscard]] uint8_t elevatorNextPhase(std::size_t stopCount, uint8_t phase);
// The platform starts at the authored layer.
[[nodiscard]] uint8_t elevatorInitialPhase(const Puzzle::Elevator& elevator);
// Where elevator `index`'s platform currently is. States built without
// elevator entries (hand-written tests) fall back to the authored cell.
[[nodiscard]] GridPosition3 elevatorPlatformCell(
    const Puzzle& puzzle, const GameState& state, std::size_t index);
// The elevator whose platform currently occupies `cell`, if any.
[[nodiscard]] std::optional<std::size_t> elevatorPlatformAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);
[[nodiscard]] std::size_t minecartStopIndex(
    const Puzzle::MinecartRoute& route, uint16_t phase);
[[nodiscard]] uint16_t minecartNextPhase(
    const Puzzle::MinecartRoute& route, uint16_t phase);
[[nodiscard]] GridPosition3 minecartPlatformCell(
    const Puzzle& puzzle, const GameState& state, std::size_t index);
[[nodiscard]] std::optional<std::size_t> minecartPlatformAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);
// The tile at `position` on the live board. Broken floors become air, an
// elevator's authored cell is open shaft while it rests elsewhere, and a
// minecart reveals its covered stop after it leaves. Both moving platforms
// support a unit in their cell.
[[nodiscard]] TileType liveTileAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 position);

// Whether a hero that goes this way goes through the wardrobe in `cell`: from
// side to side, or from top to bottom when the tile is turned by a quarter. The
// other two sides are closed to heroes.
[[nodiscard]] bool leadsThroughWardrobe(
    const Puzzle& puzzle, GridPosition3 cell, MoveDirection direction);

// How many cells the roots of a tree in `tree` enclose straight below it. A tree
// without ground under it sends them down to the ground, through grates and
// around whatever is there.
[[nodiscard]] int treeRootDepth(
    const Puzzle& puzzle, const GameState& state, GridPosition3 tree);
// Where the living tree above stands whose roots enclose this cell, if any does.
// Roots close the four sides of a cell as fences do, for as long as the tree
// stands.
[[nodiscard]] std::optional<GridPosition3> treeRootedIn(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);
// Whether an enemy in one cell can hit a hero in the other: beside it with no
// fence or roots in between, or right above or below it with no
// grate between.
[[nodiscard]] bool enemyReaches(
    const Puzzle& puzzle, const GameState& state, GridPosition3 enemy, GridPosition3 hero);

// The live units that fight without anything having to move: turrets in an
// unobstructed pair where both barrels face the other, and enemies beside
// another enemy or a turret, with whatever they stand beside.
[[nodiscard]] std::vector<EntityId> unitsAtStandoff(
    const Puzzle& puzzle,
    const GameState& state);
// The enemy or turret that died beside this enemy between two states of an
// action, which is what the enemy came to blows with.
[[nodiscard]] std::optional<EntityTarget> foeKilledBeside(
    const GameState& before, const GameState& after, EntityId enemy);

// A cell entities may occupy, ignoring movables. The plane directly above the
// top layer (z == depth) is intentionally allowed so entities can stand on
// top-layer blocks. Gates and moving-platform cells are treated as potentially
// passable here. Use cellAllowsEntity for state-aware collision.
[[nodiscard]] bool staticCellAllowsEntity(const Puzzle& puzzle, GridPosition3 position);
// State-aware static collision. A Gate cell allows entry only while every
// pressure plate linked by its authored gate record has a live occupant.
// A platform can share its cell with a rider.
[[nodiscard]] bool cellAllowsEntity(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 position);

// Whether a living player would remain at its current cell after gravity.
[[nodiscard]] bool playerHasSupport(
    const Puzzle& puzzle, const GameState& state, std::size_t playerIndex);

[[nodiscard]] const GameState::Movable* movableAt(const GameState& state, GridPosition3 position);
[[nodiscard]] const GameState::Movable* fallenMovableAt(const GameState& state, GridPosition3 position);
[[nodiscard]] const GameState::Enemy* enemyAt(const GameState& state, GridPosition3 position);
[[nodiscard]] const GameState::Enemy* fallenEnemyAt(const GameState& state, GridPosition3 position);

// What is right below `position`. A gate that stands in water is water while
// it is open.
[[nodiscard]] std::optional<TileType> supportingTileAt(
    const Puzzle& puzzle, const GameState& state, GridPosition3 position);

// The live lily pad in `cell`, under whatever stands there.
[[nodiscard]] std::optional<std::size_t> lilyPadAt(const GameState& state, GridPosition3 cell);
// Water that has not been filled by a fallen movable. A drowned player remains
// below the water surface and does not displace it.
[[nodiscard]] bool isOpenWater(const Puzzle& puzzle, const GameState& state, GridPosition3 position);
// The same with no lily pad on it either: what comes there sinks.
[[nodiscard]] bool isUnfilledWater(const Puzzle& puzzle, const GameState& state, GridPosition3 position);
// Whether this transition spends a stone impulse on a lily pad, including a
// coasting stop and one-tile physical or linked rock shoves. Merely assigning
// momentum to a stationary pad (pickup or a blocked wake) is not movement.
[[nodiscard]] bool lilyPadDrivenByRock(const Puzzle& puzzle,
    const GameState& before, const GameState& after, std::size_t padIndex);

// Gem receivers accept only a live, non-sunken gem in their own cell.
[[nodiscard]] bool isGemReceiverActive(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);
// All receivers power every beam together, so beams are on while every
// receiver holds a gem. A puzzle without receivers has nothing to power them.
[[nodiscard]] bool beamsPowered(const Puzzle& puzzle, const GameState& state);

// A pressure plate is pressed by a live hero, movable or enemy, or a mirror
// standing on it. Gem receivers accept only gems. Buttons pulse; levers
// supply input while latched on.
[[nodiscard]] bool isPressurePlateActive(
    const Puzzle& puzzle,
    const GameState& state,
    GridPosition3 plate);

// Changes to physical plates, gem receivers, unlocked gates or broken floors
// can affect other actions. Buttons and levers have explicit signal state.
[[nodiscard]] bool pressurePlateActivityChanged(
    const Puzzle& puzzle,
    const GameState& before,
    const GameState& after);
[[nodiscard]] std::vector<GridPosition3> activatableButtons(
    const Puzzle& puzzle, const GameState& state);
[[nodiscard]] std::vector<GridPosition3> activatableLevers(
    const Puzzle& puzzle, const GameState& state);
[[nodiscard]] bool isGateOpen(
    const Puzzle& puzzle,
    const GameState& state,
    const Puzzle::Gate& gate);
// Whether an open gate can never close again.
[[nodiscard]] bool isGateGoneForGood(
    const Puzzle& puzzle, const GameState& state, const Puzzle::Gate& gate);
[[nodiscard]] bool isLockPlateEnabled(
    const Puzzle& puzzle, const GameState& state, const Puzzle::LockPlate& plate);
// Whether what stands in `cell` is held in place, by an enabled lock plate or
// because it is an object, which nothing moves out of the terrain a Witch left
// it in.
[[nodiscard]] bool isUnitLocked(
    const Puzzle& puzzle, const GameState& state, GridPosition3 cell);

// True while every pressure plate linked to the rotator has a live occupant.
// A rotator turns its occupant only on the step this becomes true, so a unit
// left standing on a pressed plate does not keep the rotator spinning.
[[nodiscard]] bool isRotatorEngaged(
    const Puzzle& puzzle,
    const GameState& state,
    const Puzzle::Rotator& rotator);
// True while a live unit occupies the platform. Motion is triggered by a
// hero arriving on the platform or beside the other stop.
[[nodiscard]] bool isElevatorEngaged(
    const Puzzle& puzzle,
    const GameState& state,
    const Puzzle::Elevator& elevator);
[[nodiscard]] bool isMinecartEngaged(
    const Puzzle& puzzle,
    const GameState& state,
    const Puzzle::Minecart& minecart);
[[nodiscard]] bool isPistonEngaged(
    const Puzzle& puzzle, const GameState& state, const Puzzle::Piston& piston);
// From the base to the cell that the head goes out into: beside it, or above.
[[nodiscard]] GridPosition3 pistonOffset(
    const Puzzle& puzzle, const Puzzle::Piston& piston);
[[nodiscard]] GridPosition3 pistonHeadCell(
    const Puzzle& puzzle, const Puzzle::Piston& piston);
// An End authored one layer above a movable stays on that original support.
// An End covered by a unit in its own cell remains part of the fixed floor.
[[nodiscard]] std::optional<std::size_t> endSupportMovableIndex(
    const Puzzle& puzzle, GridPosition3 authoredEnd);
// Authored End cells are stable identities. A missing or destroyed support
// removes its End from the live world without satisfying that goal.
[[nodiscard]] std::optional<GridPosition3> endCell(
    const Puzzle& puzzle, const GameState& state, GridPosition3 authoredEnd);
// A puzzle is solved when every living hero stands on an End and every End
// holds a hero. A puzzle with more Ends than heroes needs hero copies (mirrors)
// to be solved. Pressure plates now control Gates rather than completion.
[[nodiscard]] bool isAtUnlockedEnd(const Puzzle& puzzle, const GameState& state);

// True when the world has an automatic action to resolve: a mutual turret
// volley, slide momentum, a surviving entity standing on a conveyor, or an
// unlocked robot patrol. Excluding robots lets replay stop at a finite action
// boundary even though a patrol continues indefinitely.
[[nodiscard]] bool hasPendingMotion(
    const Puzzle& puzzle, const GameState& state, bool includeRobots = true);
// The same without what is falling. It takes nothing from the heap, so a frame may ask it.
[[nodiscard]] bool hasPendingMotionBesidesFalls(
    const Puzzle& puzzle, const GameState& state, bool includeRobots = true);

struct MirrorBeamSegment {
    GridPosition3 from {};
    GridPosition3 to {};
    GridPosition fromEdge {};
    GridPosition toEdge {};

    bool operator==(const MirrorBeamSegment&) const = default;
};

// The images of the x, y and z axes in the mirrors of a reflection.
using ReflectedAxes = std::array<GridPosition3, 3>;
inline constexpr ReflectedAxes unreflectedAxes {
    GridPosition3 { 1, 0, 0 }, GridPosition3 { 0, 1, 0 }, GridPosition3 { 0, 0, 1 } };

struct MirrorEntityPreview {
    bool player = false;
    bool enemy = false;
    std::size_t playerIndex = 0;
    // Which of its images this is: a unit leaves one for each mirror that sees it.
    std::size_t reflectionIndex = 0;
    // The unit in `after`, among those of its kind. Images that meet share it.
    std::size_t resultIndex = 0;
    std::size_t movableIndex = 0;
    std::size_t enemyIndex = 0;
    GridPosition3 start {};
    // Where the image is, at the end of the beam. A unit with nothing below it
    // there falls on from it.
    GridPosition3 destination {};
    // It sinks into the water there.
    bool fallen = false;
    ReflectedAxes axes = unreflectedAxes;

    // Whether it comes out lying down or upside down.
    [[nodiscard]] bool overturned() const { return axes[2] != unreflectedAxes[2]; }
    std::vector<MirrorBeamSegment> beamSegments;

    bool operator==(const MirrorEntityPreview&) const = default;
};

struct MirrorActivationPreview {
    GameState after;
    std::vector<MirrorEntityPreview> entities;
    bool pressurePlateActivityChanged = false;
    // Force Push uses the same Activate transaction, but its displaced units
    // have no mirror beam path. Identities include cascade blocks and riders.
    std::vector<EntityId> forcePushedUnits {};
    std::vector<EntityId> forcePushPlayers {};
    // Turned by a Rotator, or given another color by a Prism.
    bool rotatedEmitters = false;
    std::vector<PistonChange> pistonChanges;
    std::vector<LightMove> lightMoves;
    // At what came into the line of a turret by a mirror, a lift or a cart.
    std::vector<TurretShot> turretShots {};
    // Sampled before reflections or device shoves, retained for presentation
    // after the logical pulse has already returned to its OFF state.
    std::vector<GridPosition3> pulsedButtons;

    bool operator==(const MirrorActivationPreview&) const = default;
};

struct InvalidMirrorPreview {
    std::vector<MirrorBeamSegment> beamSegments;
    std::vector<MirrorEntityPreview> entities;

    bool operator==(const InvalidMirrorPreview&) const = default;
};

// Describes the exact valid transaction activation would commit, including
// every input/output leg used to visualize chained reflections.
[[nodiscard]] std::optional<MirrorActivationPreview> previewMirrorActivation(
    const Puzzle& puzzle,
    const GameState& state);

// One Activate transaction: pulse occupied buttons, toggle occupied levers,
// reflect eligible units, and use all equipped powerups. The starting board
// determines which movables to push and which beam emitters to turn. What it
// sends over an edge comes all the way down, unless `leavesFalling` leaves that
// to fallWithEvents.
[[nodiscard]] std::optional<MirrorActivationPreview> previewActivation(
    const Puzzle& puzzle, const GameState& state, bool leavesFalling = false);
// Attempted reflection paths that cannot execute. A mirror whose view of the
// unit is blocked attempts nothing. Uses Activate's switch state and the same
// portal/chain tracing.
// Returned geometry is for warning previews only; it never grants activation.
// Entities retain their source identity and intended destination for red ghosts.
[[nodiscard]] InvalidMirrorPreview previewInvalidMirrors(
    const Puzzle& puzzle, const GameState& state);
[[nodiscard]] std::vector<MirrorBeamSegment> invalidMirrorBeamSegments(
    const Puzzle& puzzle, const GameState& state);
[[nodiscard]] std::optional<GameState> activate(
    const Puzzle& puzzle, const GameState& state);

// Engineers pick up the live gem underfoot, or place their most recently
// picked-up gem into an empty receiver underfoot. An optional controller
// restricts the transaction to that independently controlled hero group.
// The optional sink appends committed piston transitions in resolution order.
[[nodiscard]] std::optional<GameState> handleGem(
    const Puzzle& puzzle, const GameState& state,
    std::optional<EntityId> controller = std::nullopt,
    std::vector<PistonChange>* pistonChanges = nullptr,
    std::vector<LightMove>* lightMoves = nullptr,
    bool leavesFalling = false);

// Each magic mirror reflects the closest visible live unit across its two
// rays; equally close units conflict. Plain mirrors take no part. All
// reflections form one atomic transaction. A gate lets a reflection through if
// it is open before the transaction or after it; everything else is in the way
// as it stands before.
// Returns no state when nothing is reflected or any
// reflected destination/chain is invalid.
[[nodiscard]] std::optional<GameState> activateMirrors(
    const Puzzle& puzzle,
    const GameState& state);

// Which entities a step is allowed to move.
//
// An entity outside the scope is scenery. It blocks, supports, occludes and
// stops a slide exactly as it always did, but it forms no intent of its own and
// is never written. That is what lets one action move a player without also
// re-deciding what every other entity in the world is doing.
//
// Why this exists: planning used to be whole-world, so a plan made while a
// slide was in flight re-planned that slide too, and its claims collided
// head-on with the copy already running. Nothing could ever be admitted
// alongside anything else. A scope is the seam that a per-entity planner needs.
//
// The scope grows during resolution, because the causal closure is not knowable
// before the step is resolved: whether a move turns out to be a push, and what
// that push sets off, is decided while resolving it. A movable that gets
// pushed, an enemy that movable shoves, and a bystander an enemy is shoved next
// to all join the closure - they are written, so they belong to the action.
struct StepScope {
    // Entities permitted to act. Empty means every entity, which is the
    // whole-world step this game has always taken.
    std::vector<EntityId> actors;
    // A slide can end on a stream while other members of its action are
    // still sliding. The current gets a separate action and clock.
    bool deferLilyPadStreamRides = false;
    // Leave what the step sends over an edge in the air. The caller goes on
    // with fallWithEvents, one layer at a time, and heroes can act in between.
    bool leavesFalling = false;
    // Nothing acts by itself: only what falls moves.
    bool onlyFalls = false;
    // Heroes that only turn when they are told to walk. With `onlyFalls`, units
    // that hang where they are.
    std::vector<EntityId> staying {};
    // Whose song moves things: the bards of this control group, which is the
    // one that is being played. Unset, every bard sings.
    std::optional<EntityId> singer {};

    [[nodiscard]] bool wholeWorld() const { return actors.empty(); }
};

// Advances the world one discrete step and returns the resulting state
// (unchanged if nothing can move). Movement intents per entity:
//   - slide momentum first (it overrides player input),
//   - then player input (which may push a movable; only direct input pushes),
//   - then conveyors for entities standing on them.
//   - then autonomous robot patrols, which may shove one unit or reverse.
// Each entity moves at most its rate in tiles per step (intents and rates are
// re-derived between micro-steps, so e.g. an entity carried off a belt stops
// even with budget left). Falls resolve within the step and cancel momentum.
// Ladder climbing applies to input-driven moves only.
[[nodiscard]] GameState step(
    const Puzzle& puzzle,
    const GameState& state,
    std::optional<MoveDirection> playerInput = std::nullopt,
    const StepRates& rates = {});

// Event-bearing forms used by action planning. The ordinary state-only entry
// points remain the stable gameplay/save replay API.
[[nodiscard]] StepResult stepWithEvents(
    const Puzzle& puzzle,
    const GameState& state,
    std::optional<MoveDirection> playerInput = std::nullopt,
    const StepRates& rates = {});

// Falling. A unit falls while nothing holds it up, one layer at a time, and what
// stands on it comes down with it. On every layer gates, turrets and enemies
// react as they do to a step, and a hero can still act. Nothing about a fall is
// stored: whatever has nothing under it is falling.
//
// A step ends once everything has come to rest. `scopedStep` with
// `leavesFalling` ends before that, and then `fallWithEvents` takes everything
// that falls one layer further.
[[nodiscard]] bool anythingFalls(const Puzzle& puzzle, const GameState& state);
[[nodiscard]] bool isFalling(const Puzzle& puzzle, const GameState& state, EntityId unit);
// Units in `staying` hang where they are for now.
[[nodiscard]] StepResult fallWithEvents(
    const Puzzle& puzzle, const GameState& state, std::span<const EntityId> staying = {});
// The board once everything has come down.
[[nodiscard]] GameState settled(const Puzzle& puzzle, GameState state);

// The same step, restricted to the entities the scope names.
//
// `step` is exactly this with an empty scope, and the two must stay that way:
// every save in existence is validated by replaying it through the whole-world
// form, so it cannot be allowed to drift.
[[nodiscard]] GameState scopedStep(
    const Puzzle& puzzle,
    const GameState& state,
    std::optional<MoveDirection> playerInput,
    const StepRates& rates,
    const StepScope& scope);

[[nodiscard]] StepResult scopedStepWithEvents(
    const Puzzle& puzzle,
    const GameState& state,
    std::optional<MoveDirection> playerInput,
    const StepRates& rates,
    const StepScope& scope);

} // namespace rules

} // namespace sokoban
