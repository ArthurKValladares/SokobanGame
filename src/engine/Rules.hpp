#pragma once

#include "engine/Level.hpp"
#include "engine/Math.hpp"
#include "engine/EntityId.hpp"
#include "engine/TileTypes.hpp"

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

// Complete gameplay state for one screen: everything the rules need besides
// the static Level. Values of this type are cheap to copy and compare, which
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
        // Authored heroes carry a concrete character. Null is accepted only
        // while upgrading legacy checkpoints, whose level-wide character is
        // applied by GameplaySession::restore.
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
        // Clockwise quarter turns (0-3) applied by rotators or a carrier.
        uint8_t quarterTurns = 0;

        // Additive powers that travel with this player through wardrobe changes.
        CharacterAbilityGrants abilityGrants {};
        // Last movement heading. Legacy states start facing down, with their
        // authored turns applied. Carried units turn by changes in this heading.
        std::optional<MoveDirection> facing;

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
        // An enemy has no character. Heroes retain their controller and grants.
        std::optional<CharacterType> character;
        EntityId controller = invalidEntityId;
        CharacterAbilityGrants abilityGrants {};
        uint8_t quarterTurns = 0;
        std::optional<MoveDirection> facing;

        std::vector<EntityId> carriedGems {};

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
        // Clockwise quarter turns (0-3) applied by rotator plates. It has no
        // rule effect: the presentation turns the enemy when this changes and
        // returns it to facing the nearest hero when the next action begins.
        uint8_t quarterTurns = 0;

        bool operator==(const Enemy&) const = default;
    };

    // Legacy checkpoint representation for turns of formerly static mirrors.
    // Live mirrors are Movables; this list is retained for save compatibility.
    struct TurnedMirror {
        GridPosition3 cell {};
        // Clockwise quarter turns (1-3) from the authored mirror tile.
        uint8_t quarterTurns = 0;

        bool operator==(const TurnedMirror&) const = default;
    };

    // Where an elevator's platform is, one entry per Level::elevators() record
    // in the same order. Screens without elevators have an empty list.
    struct Elevator {
        // The platform's current cell: the authored column, at the layer of
        // its current stop. The platform's top is flush with that layer's
        // blocks, so riders stand in the cell above.
        GridPosition3 cell {};
        // Position in the back-and-forth cycle over the stops (see
        // rules::elevatorStopIndex): 0..n-1 travelling forward through the
        // authored list, then n..2n-3 travelling back.
        uint8_t phase = 0;

        bool operator==(const Elevator&) const = default;
    };

    // Current stop of each Level::minecarts() record, in the same order.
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

    std::vector<Player> players;
    std::vector<Movable> movables;
    std::vector<Enemy> enemies;
    std::vector<TurnedMirror> turnedMirrors;
    std::vector<Elevator> elevators;
    std::vector<Minecart> minecarts;
    std::vector<Wardrobe> wardrobes;
    // Button pulses remain high through the next world step, then expire.
    // Eligibility is sampled before reflection, so copies cannot press newly
    // reached buttons during the same Activate action.
    std::vector<GridPosition3> activeButtons;
    // Levers latch until another Activate action toggles them off. Cells are
    // stored in Level::pressurePlates() order, independent of hero order.
    std::vector<GridPosition3> activeLevers;
    // Gates permanently opened by Red light, in Level::gates() (z/y/x) order.
    // This state survives leaving the light and is restored by undo/restart.
    std::vector<GridPosition3> unlockedGates;
    // Collected floor items, in authored z/y/x order for this screen only.
    std::vector<GridPosition3> collectedPowerups {};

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
    const Level& level, const GameState& state, GridPosition3 cell);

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
    GridPosition fromEdge {};
    GridPosition toEdge {};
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

    bool operator==(const StepResult&) const = default;
};

[[nodiscard]] GameState initialState(const Level& level);
// Grant a floor item's power to the living hero occupying it and mark that
// item collected. Returns whether any item was collected.
bool collectPowerups(const Level& level, GameState& state);

[[nodiscard]] bool anyPlayerDead(const GameState& state);

// A living Cleric always shares attack immunity with its four same-layer
// neighbours. An attack on the Cleric or a protected neighbour activates
// gravity immunity for that entire aura, including the Cleric itself.
// Both masks derive from direct attacks on the live board, without relaying.
[[nodiscard]] std::vector<char> clericAttackProtection(
    const Level& level, const GameState& state);
[[nodiscard]] std::vector<char> clericGravityProtection(
    const Level& level, const GameState& state);
// The output and scratch each have one entry per player and do not overlap.
void clericGravityProtection(const Level& level, const GameState& state,
    std::span<char> protectedPlayers, std::span<char> attackedPlayers);

[[nodiscard]] EntityId playerControllerId(
    const GameState& state, std::size_t playerIndex);

[[nodiscard]] GridPosition directionOffset(MoveDirection direction);
// A hero's base abilities and saved grants, with powers from the beams
// currently lighting its cell. These derived powers are never stored.
[[nodiscard]] CharacterAbilities heroAbilities(
    const Level& level, const GameState& state, std::size_t playerIndex);
// Step distance is distinct from movement rate. It is sampled at a hero's
// origin for each attempt; things between origin and destination are skipped.
[[nodiscard]] int heroStepDistance(
    const Level& level, const GameState& state, std::size_t playerIndex);
// A walking attempt's destination before collision, pushing and gravity.
// Pink light replaces the ordinary step with its directional endpoint.
struct HeroMovementTarget {
    GridPosition3 cell {};
    std::optional<BeamColor> teleportBeam;
    bool lethal = false;

    bool operator==(const HeroMovementTarget&) const = default;
};
[[nodiscard]] HeroMovementTarget heroMovementTarget(
    const Level& level, const GameState& state, std::size_t playerIndex,
    MoveDirection direction);
[[nodiscard]] GridPosition3 movementTarget(
    GridPosition3 origin, MoveDirection direction, int stepDistance = 1);
[[nodiscard]] std::optional<MoveDirection> conveyorDirectionForTile(TileType tile);
[[nodiscard]] std::optional<MoveDirection> waterStreamDirectionForTile(TileType tile);
// A stream occupies the water volume immediately below a floating unit.
[[nodiscard]] std::optional<MoveDirection> waterStreamDirectionAt(const Level& level, GridPosition3 position);
// Includes water currents below the cell as well as belts in the cell.
[[nodiscard]] std::optional<MoveDirection> conveyorDirectionAt(const Level& level, GridPosition3 position);
// Filled water blocks its current; an ordinary belt remains active.
[[nodiscard]] std::optional<MoveDirection> conveyorDirectionAt(const Level& level, const GameState& state, GridPosition3 position);
[[nodiscard]] std::optional<MoveDirection> turretDirectionForTile(TileType tile);
[[nodiscard]] std::optional<MoveDirection> robotDirectionForTile(TileType tile);
// Live patrol direction, including reversals and turns from rotators/portals.
[[nodiscard]] std::optional<MoveDirection> robotDirection(
    const GameState::Movable& movable);
// `direction` turned by `quarterTurns` clockwise quarter turns (negative
// values turn counter-clockwise).
[[nodiscard]] MoveDirection rotateDirection(
    MoveDirection direction, int quarterTurns);
// `quarterTurns` advanced by a signed number of quarter turns, kept in 0-3.
[[nodiscard]] uint8_t addQuarterTurns(uint8_t quarterTurns, int delta);
// The direction a live turret movable fires: its authored tile direction
// turned by the quarter turns rotator plates have applied. Empty for
// anything that is not a turret.
[[nodiscard]] std::optional<MoveDirection> turretDirection(
    const GameState::Movable& movable);
// A mirror tile turned by `quarterTurns` clockwise quarter turns, keeping its
// kind (magic or plain); any other tile is returned unchanged.
[[nodiscard]] TileType rotateMirrorTile(TileType tile, int quarterTurns);
// Quarter turns rotators have applied to the mirror at `cell` (0 if none).
[[nodiscard]] uint8_t mirrorQuarterTurnsAt(
    const GameState& state, GridPosition3 cell);
// Updates a live mirror's orientation, or records a legacy static mirror turn
// when no live mirror occupies the cell.
void setMirrorQuarterTurns(
    GameState& state, GridPosition3 cell, uint8_t quarterTurns);
// The mirror tile currently at `cell`, including rotator turns. Empty when
// the cell holds no mirror. Either kind of mirror answers: this is what a
// beam asks.
[[nodiscard]] std::optional<TileType> mirrorTileAt(
    const Level& level, const GameState& state, GridPosition3 cell);
// The same for magic mirrors only, which is what Activate asks. To a
// reflection a plain mirror is one more solid unit: it reflects nothing,
// passes nothing on, and blocks a sightline as a rock does.
[[nodiscard]] std::optional<TileType> magicMirrorTileAt(
    const Level& level, const GameState& state, GridPosition3 cell);
// The two sides a mirror reflects between, as offsets from its cell toward
// the neighbours it faces. What arrives through one leaves through the other;
// anything arriving from another side meets the mirror's back. The same for
// both kinds of mirror. Empty for a tile that is not a mirror.
struct MirrorFaces {
    GridPosition first {};
    GridPosition second {};
};
[[nodiscard]] std::optional<MirrorFaces> mirrorFaces(TileType tile);

// Elevator cycles. With n stops the phase runs 0..2n-3: phases below n are
// stops 0..n-1 travelling forward, later phases come back down the list, so
// [0, 3, 5, 7] visits 0, 3, 5, 7, 5, 3, 0, 3, ... A single stop never moves.
[[nodiscard]] std::size_t elevatorStopIndex(
    std::size_t stopCount, uint8_t phase);
[[nodiscard]] uint8_t elevatorNextPhase(std::size_t stopCount, uint8_t phase);
// The phase an elevator starts in: at its authored layer, travelling forward.
[[nodiscard]] uint8_t elevatorInitialPhase(const Level::Elevator& elevator);
// Where elevator `index`'s platform currently is. States built without
// elevator entries (hand-written tests) fall back to the authored cell.
[[nodiscard]] GridPosition3 elevatorPlatformCell(
    const Level& level, const GameState& state, std::size_t index);
// The elevator whose platform currently occupies `cell`, if any.
[[nodiscard]] std::optional<std::size_t> elevatorPlatformAt(
    const Level& level, const GameState& state, GridPosition3 cell);
[[nodiscard]] std::size_t minecartStopIndex(
    const Level::MinecartRoute& route, uint16_t phase);
[[nodiscard]] uint16_t minecartNextPhase(
    const Level::MinecartRoute& route, uint16_t phase);
[[nodiscard]] GridPosition3 minecartPlatformCell(
    const Level& level, const GameState& state, std::size_t index);
[[nodiscard]] std::optional<std::size_t> minecartPlatformAt(
    const Level& level, const GameState& state, GridPosition3 cell);
// The static tile at `position` as the live board has it. Equal to
// Level::tileAt except around moving platforms: an elevator's authored cell is
// open shaft while it rests elsewhere, and a minecart's authored cell reveals
// its covered stop after it leaves. A live platform cell reads as solid.
[[nodiscard]] TileType liveTileAt(
    const Level& level, const GameState& state, GridPosition3 position);

// Live turret ids participating in at least one unobstructed pair where both
// barrels face the other turret. These pairs fire without requiring movement.
[[nodiscard]] std::vector<EntityId> mutuallyFacingTurrets(
    const Level& level,
    const GameState& state);

// A cell entities may occupy, ignoring movables. The plane directly above the
// top layer (z == depth) is intentionally allowed so entities can stand on
// top-layer blocks. Gates and moving-platform cells are treated as potentially
// passable here. Use cellAllowsEntity for state-aware collision.
[[nodiscard]] bool staticCellAllowsEntity(const Level& level, GridPosition3 position);
// State-aware static collision. A Gate cell allows entry only while every
// pressure plate linked by its authored gate record has a live occupant. An
// A moving platform blocks the cell it currently rests in; its authored cell
// is open, or reveals its covered rail stop, while it is elsewhere.
[[nodiscard]] bool cellAllowsEntity(
    const Level& level,
    const GameState& state,
    GridPosition3 position);

// Whether a living player would remain at its current cell after gravity.
[[nodiscard]] bool playerHasSupport(
    const Level& level, const GameState& state, std::size_t playerIndex);

[[nodiscard]] const GameState::Movable* movableAt(const GameState& state, GridPosition3 position);
[[nodiscard]] const GameState::Movable* fallenMovableAt(const GameState& state, GridPosition3 position);
[[nodiscard]] const GameState::Enemy* enemyAt(const GameState& state, GridPosition3 position);
[[nodiscard]] const GameState::Enemy* fallenEnemyAt(const GameState& state, GridPosition3 position);

// Water that has not been filled by a fallen movable. A drowned player remains
// below the water surface and does not displace it.
[[nodiscard]] bool isUnfilledWater(const Level& level, const GameState& state, GridPosition3 position);
// Whether this transition spends a stone impulse on a lily pad, including a
// coasting stop and one-tile physical or linked rock shoves. Merely assigning
// momentum to a stationary pad (pickup or a blocked wake) is not movement.
[[nodiscard]] bool lilyPadDrivenByRock(const Level& level,
    const GameState& before, const GameState& after, std::size_t padIndex);

// Gem receivers accept only a live, non-sunken gem in their own cell.
[[nodiscard]] bool isGemReceiverActive(
    const Level& level, const GameState& state, GridPosition3 cell);
// All receivers power every beam together. Without receivers, beams are on.
[[nodiscard]] bool gemReceiversFilled(const Level& level, const GameState& state);

// A pressure plate is pressed by a live hero, movable or enemy, or a mirror
// standing on it. Gem receivers accept only gems. Buttons pulse; levers
// supply input while latched on.
[[nodiscard]] bool isPressurePlateActive(
    const Level& level,
    const GameState& state,
    GridPosition3 plate);

// Physical pressure plates and gem receivers: buttons and levers have explicit signal
// state. Useful when an action has endpoints but no intermediate rule events.
[[nodiscard]] bool pressurePlateActivityChanged(
    const Level& level,
    const GameState& before,
    const GameState& after);
[[nodiscard]] std::vector<GridPosition3> activatableButtons(
    const Level& level, const GameState& state);
[[nodiscard]] std::vector<GridPosition3> activatableLevers(
    const Level& level, const GameState& state);
[[nodiscard]] bool isGateOpen(
    const Level& level,
    const GameState& state,
    const Level::Gate& gate);
// True while every pressure plate linked to the rotator has a live occupant.
// A rotator turns its occupant only on the step this becomes true, so a unit
// left standing on a pressed plate does not keep the rotator spinning.
[[nodiscard]] bool isLockPlateEnabled(
    const Level& level, const GameState& state, const Level::LockPlate& plate);
[[nodiscard]] bool isUnitLocked(
    const Level& level, const GameState& state, GridPosition3 cell);

[[nodiscard]] bool isRotatorEngaged(
    const Level& level,
    const GameState& state,
    const Level::Rotator& rotator);
// True while every pressure plate linked to the elevator has a live occupant.
// Like a rotator, an elevator moves only on the step this becomes true.
[[nodiscard]] bool isElevatorEngaged(
    const Level& level,
    const GameState& state,
    const Level::Elevator& elevator);
[[nodiscard]] bool isMinecartEngaged(
    const Level& level,
    const GameState& state,
    const Level::Minecart& minecart);
// A screen is solved when every living hero stands on an End and every End
// holds a hero. A level with more Ends than heroes needs hero copies (mirrors)
// to be solved. Pressure plates now control Gates rather than completion.
[[nodiscard]] bool isAtUnlockedEnd(const Level& level, const GameState& state);

// True when the world has an automatic action to resolve: a mutual turret
// volley, slide momentum, a surviving entity standing on a conveyor, or an
// unlocked robot patrol. Excluding robots lets replay stop at a finite action
// boundary even though a patrol continues indefinitely.
[[nodiscard]] bool hasPendingMotion(
    const Level& level, const GameState& state, bool includeRobots = true);

struct MirrorBeamSegment {
    GridPosition3 from {};
    GridPosition3 to {};
    GridPosition fromEdge {};
    GridPosition toEdge {};

    bool operator==(const MirrorBeamSegment&) const = default;
};

struct MirrorEntityPreview {
    bool player = false;
    bool enemy = false;
    std::size_t playerIndex = 0;
    std::size_t reflectionIndex = 0;
    std::size_t resultPlayerIndex = 0;
    std::size_t movableIndex = 0;
    std::size_t enemyIndex = 0;
    GridPosition3 start {};
    GridPosition3 destination {};
    bool fallen = false;
    std::vector<MirrorBeamSegment> beamSegments;

    bool operator==(const MirrorEntityPreview&) const = default;
};

struct MirrorActivationPreview {
    GameState after;
    std::vector<MirrorEntityPreview> entities;
    bool pressurePlateActivityChanged = false;
    // Force Push uses the same Activate transaction, but its displaced units
    // have no mirror beam path. Identities include cascade blocks and riders.
    std::vector<EntityId> forcePushedMovables {};
    std::vector<EntityId> forcePushPlayers {};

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
    const Level& level,
    const GameState& state);

// One Activate transaction: pulse occupied buttons, toggle occupied levers,
// reflect eligible units, and Force Push adjacent movables, using the same
// starting board for eligibility.
[[nodiscard]] std::optional<MirrorActivationPreview> previewActivation(
    const Level& level, const GameState& state);
// Attempted reflection paths that cannot execute, including blocked incoming
// sightlines. Uses Activate's switch state and the same portal/chain tracing.
// Returned geometry is for warning previews only; it never grants activation.
// Entities retain their source identity and intended destination for red ghosts.
[[nodiscard]] InvalidMirrorPreview previewInvalidMirrors(
    const Level& level, const GameState& state);
[[nodiscard]] std::vector<MirrorBeamSegment> invalidMirrorBeamSegments(
    const Level& level, const GameState& state);
[[nodiscard]] std::optional<GameState> activate(
    const Level& level, const GameState& state);

// Engineers pick up the live gem underfoot, or place their most recently
// picked-up gem into an empty receiver underfoot. An optional controller
// restricts the transaction to that independently controlled hero group.
[[nodiscard]] std::optional<GameState> handleGem(
    const Level& level, const GameState& state,
    std::optional<EntityId> controller = std::nullopt);

// Each magic mirror reflects the closest visible live unit across its two
// rays; equally close units conflict. Plain mirrors take no part. All
// reflections form one atomic transaction.
// Returns no state when nothing is reflected or any
// reflected destination/chain is invalid.
[[nodiscard]] std::optional<GameState> activateMirrors(
    const Level& level,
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
    const Level& level,
    const GameState& state,
    std::optional<MoveDirection> playerInput = std::nullopt,
    const StepRates& rates = {});

// Event-bearing forms used by action planning. The ordinary state-only entry
// points remain the stable gameplay/save replay API.
[[nodiscard]] StepResult stepWithEvents(
    const Level& level,
    const GameState& state,
    std::optional<MoveDirection> playerInput = std::nullopt,
    const StepRates& rates = {});

// The same step, restricted to the entities the scope names.
//
// `step` is exactly this with an empty scope, and the two must stay that way:
// every save in existence is validated by replaying it through the whole-world
// form, so it cannot be allowed to drift.
[[nodiscard]] GameState scopedStep(
    const Level& level,
    const GameState& state,
    std::optional<MoveDirection> playerInput,
    const StepRates& rates,
    const StepScope& scope);

[[nodiscard]] StepResult scopedStepWithEvents(
    const Level& level,
    const GameState& state,
    std::optional<MoveDirection> playerInput,
    const StepRates& rates,
    const StepScope& scope);

} // namespace rules

} // namespace sokoban
