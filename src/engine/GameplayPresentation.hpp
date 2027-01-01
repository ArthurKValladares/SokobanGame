#pragma once

#include "engine/ActionLegs.hpp"
#include "engine/GameplayFeedback.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/Math.hpp"
#include "engine/render/RenderTypes.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace sokoban {

class AnimationCatalog;

// Presentation-only state sampled from immutable action transactions. It owns
// interpolation, animation clocks, facing, and world animation time, but never
// mutates authoritative gameplay state.
class GameplayPresentation {
public:
    GameplayPresentation();

    struct EntityVisual {
        // Activate can turn a whole stack without any translation. Sample
        // this separately so even a simultaneous Force Push jump can turn.
        struct ActivatedTurn {
            int quarterTurns = 0;
            float progress = 0.0f;
        };
        struct RobotDriveSample {
            // Motion vector storage survives scheduler action moves. This is
            // an identity only; completed actions' pointers are never read.
            const ActionMotionTrack* timeline = nullptr;
            float signedTravel = 0.0f;
            bool complete = false;
        };
        EntityTarget target;
        Vec3 renderPosition {};
        Vec3 animationStart {};
        Vec3 animationEnd {};
        float animationElapsed = 0.0f;
        float animationDuration = 0.0f;
        float animationSecondsPerTile = 0.0f;
        float arcHeight = 0.0f;
        bool moving = false;
        ActivatedTurn activatedTurn {};
        // How a mirror put it down, until it has got up from that.
        struct Overturned {
            rules::ReflectedAxes axes = rules::unreflectedAxes;
            float elapsedSeconds = 0.0f;
            bool hurries = false;
            // An undo lays it down again, by its own clock.
            bool rewinds = false;

            // From 0, as the mirror put it down, to 1, upright.
            [[nodiscard]] float risen() const;
        };
        std::optional<Overturned> overturned;
        // How far a Witch's swap has turned it into light, from 0 to 1. It
        // becomes solid again on its own once it has arrived.
        float ether = 0.0f;
        // Signed physical tread travel, independent of idle/world clocks.
        // Per-action deltas make seeks idempotent and let deferred slide
        // continuations inherit the phase reached by their cause.
        float robotDriveTimeSeconds = 0.0f;
        std::vector<RobotDriveSample> robotDriveSamples;

        // Puts the visual at rest.
        void settleAt(Vec3 position);
    };

    struct AnimatedActorVisual {
        static constexpr std::size_t animationUseCount =
            static_cast<std::size_t>(AnimationUse::Count);

        EntityVisual motion;
        AnimationUse animationUse = AnimationUse::PlayerIdle;
        std::optional<AnimationUse> animationFallbackUse;
        float clipTimeSeconds = 0.0f;
        // Each semantic animation owns its own clock. A single shared clock
        // made a short movement action overwrite locomotion phase with the
        // idle clip's time, so every following step restarted on the same
        // foot. Keeping the clocks here also makes newly added looping uses
        // phase-continuous without adding another special case.
        std::array<float, animationUseCount> clipTimeSecondsByUse {};
        float clipPlaybackRate = 1.0f;
        bool animationLoops = true;
        bool animationCrossfades = true;
        // Unit quaternion. Actor presentation owns smooth orientation;
        // render data receives only the resulting yaw angle.
        Quat orientation {};

        [[nodiscard]] float clipTimeFor(AnimationUse use) const
        {
            return clipTimeSecondsByUse[static_cast<std::size_t>(use)];
        }

        void setClipTimeFor(AnimationUse use, float timeSeconds)
        {
            clipTimeSecondsByUse[static_cast<std::size_t>(use)] = timeSeconds;
            if (animationUse == use) {
                clipTimeSeconds = timeSeconds;
            }
        }

        // Plays `use` from this point of its clip.
        void show(AnimationUse use, float timeSeconds,
            std::optional<AnimationUse> fallback = std::nullopt, bool loops = true);
        // Goes on with a resting animation from where its clock stopped.
        void rest(AnimationUse use);
    };

    struct PlayerVisual : AnimatedActorVisual {
        uint32_t facingQuarterTurns = 0;
        // The way a hero stands turned since it last shoved at something
        // that would not move. A blocked step is no move and leaves
        // facingQuarterTurns alone, and whatever the hero carries with it,
        // so this is drawn on the hero only, on top of its facing, until an
        // action next touches the hero.
        std::optional<MoveDirection> shovedToward;
    };

    struct EnemyVisual : AnimatedActorVisual {
        // Set when a rotator plate turns this enemy. The enemy keeps tracking
        // the nearest hero but offset by this yaw, until the next action
        // begins, when it clears and the enemy turns back to face the hero.
        float rotatorYawOffsetRadians = 0.0f;
        // The enemy or turret it is fighting, which it faces instead of the
        // hero for as long as both are there.
        std::optional<EntityTarget> foe;
    };

    void setAnimationCatalog(const AnimationCatalog* catalog)
    {
        animationCatalog_ = catalog;
    }
    void resetEntities(const GameState& state);
    // Mirrors have put these down on their sides or on their heads.
    void overturn(std::span<const ActionOverturnTrack> tracks);
    void advanceClocks(float dt, bool reversed);
    // Keeps to the hero that is being played, so that the song of a bard fades
    // in and out when the player takes another hero.
    void followPlayedHero(EntityId controller, float dt);
    // How much of the song of this hero is there, from 0 to 1. `played` is the
    // hero being played, for a board whose changes nobody follows.
    [[nodiscard]] float songStrength(EntityId controller, EntityId played) const;
    void updateCameraPitch(
        float targetDegrees,
        float dt,
        float transitionSeconds);
    void updateCameraYaw(
        float targetDegrees,
        float dt,
        float transitionSeconds);
    void advanceAnimations(float dt, const GameState& state);
    void advanceAnimations(float dt) { advanceAnimations(dt, {}); }
    void triggerTurretShot(
        EntityId turretId,
        MoveDirection direction,
        float delaySeconds = 0.0f);
    // Scheduled once when an action is admitted. Action-local motion and leg
    // states locate the contact; negative elapsed time keeps deferred entries
    // pending until their action actually reaches the water.
    void scheduleWaterEntries(
        const Puzzle& puzzle,
        const GameplaySession::Action& action,
        std::span<const ActionLeg> legs,
        float elapsedSeconds = 0.0f);
    void advanceWaterRipples(float dt);
    void scheduleRoundRockSkips(
        const Puzzle& puzzle, const GameplaySession::Action& action,
        float elapsedSeconds = 0.0f);
    // Takes back the ripples that a slide would have made after somebody caught it.
    void forgetRipplesAfter(const Puzzle& puzzle, const GameplaySession::Action& planned, float seconds);
    void clearWaterRipples();
    void appendWaterRippleRenderData(RenderFrameData& frame) const;
    // Physical horizontal tracks are clipped to supporting ground cells. Each
    // segment retains its deposition duration so reveal and fading follow the
    // rock's movement, including pending action starts.
    void scheduleRockScratches(
        const Puzzle& puzzle,
        const GameplaySession::Action& action,
        float elapsedSeconds = 0.0f);
    void advanceRockScratches(float dt);
    void clearRockScratches();
    void appendRockScratchRenderData(RenderFrameData& frame) const;
    // A break starts as the hero crosses the edge and can outlast the move.
    // Keep the effect clock independent of the action scheduler's lifetime.
    static constexpr float floorBreakDuration = 0.60f;
    [[nodiscard]] std::optional<float> floorBreakAge(GridPosition3 cell) const;
    void advanceWorldEffects(float dt);
    [[nodiscard]] Vec2 turretRecoilOffset(EntityId turretId) const;
    // Zero-time activations still move platforms at the current world-step
    // speed. Use activationStepSeconds for their travel without delaying
    // departure or adding travel time to mirror reflections.
    [[nodiscard]] ActionPresentationTimeline buildActionPresentation(
        const GameplaySession::Action& action,
        const Puzzle* puzzle = nullptr,
        const std::vector<rules::PortalTransit>* transits = nullptr,
        float activationStepSeconds = config::stepDurationSeconds,
        std::span<const GridPosition3> pulsedButtons = {}) const;
    // Chain-aware: `legs` are the states the action passes through, one per
    // world step, so a slide animates tile by tile instead of interpolating
    // once from start to finish. One leg (or none) is the ordinary case above.
    [[nodiscard]] ActionPresentationTimeline buildActionPresentation(
        const GameplaySession::Action& action,
        const std::vector<GameState>& legs,
        const Puzzle* puzzle = nullptr,
        const std::vector<plans::PlannedAction::PortalCue>* cues =
            nullptr,
        float activationStepSeconds = config::stepDurationSeconds,
        std::span<const rules::CrystalChange> crystalChanges = {},
        std::span<const plans::PlannedAction::PistonCue> pistonChanges = {},
        std::span<const GridPosition3> pulsedButtons = {},
        std::span<const plans::PlannedAction::LightCue> lightMoves = {}) const;
    [[nodiscard]] float reverseDuration(
        const GameplaySession::Action& action) const;
    // `legs` are those of actionLegs() for this action.
    [[nodiscard]] std::vector<GameplaySoundCue> buildActionSoundCues(
        const Puzzle& puzzle,
        const GameplaySession::Action& action,
        std::span<const ActionLeg> legs,
        std::span<const plans::PlannedAction::PortalCue> portals,
        std::span<const plans::TurretShotCue> shots = {},
        std::span<const GridPosition3> pulsedButtons = {},
        std::optional<EntityId> singer = std::nullopt) const;
    // The action's physical moments, read off its motion timeline: a stone
    // shoved off its spot by a hero, and a unit that dropped coming down on
    // ground. A platform's riders are carried, not dropped, and get none.
    [[nodiscard]] std::vector<GameplayFeedbackCue> buildActionFeedbackCues(
        const Puzzle& puzzle,
        const GameplaySession::Action& action) const;
    // A hero walked into something that will not move, and shoves at it: the
    // push animation, turned to face it, with a lean toward it and back. It
    // stays turned that way when the shove is over. The session reports a
    // blocked step on every frame a direction is held, so this decides
    // which reports the hero shows: a press always, a held direction only
    // once after the hero last moved, so that walking into a wall bumps it
    // and standing against it does not. A report that arrives while the
    // hero is still walking waits for it to stop.
    void noteBlockedStep(
        const GameState& state,
        EntityId controller,
        MoveDirection direction,
        bool pressed,
        EntityId player = invalidEntityId,
        std::optional<GridPosition3> teleportDestination = std::nullopt,
        std::optional<GridPosition3> strideDestination = std::nullopt);
    [[nodiscard]] bool hasPendingStepBumps() const { return !pendingBlockedSteps_.empty(); }
    // Starts the bump of every hero whose report is due, and returns a cue
    // for each: where hero and obstacle meet.
    [[nodiscard]] std::vector<GameplayFeedbackCue> startDueStepBumps(
        const Puzzle& puzzle, const GameState& state,
        std::span<const ActionScheduler::InFlight> actions = {});
    // A hero in orange or pink light could not land where its step would have
    // taken it. For a moment a red ghost stands on that cell and the hero is tinted
    // red with it. Drawn only: a step that succeeds fades it, and a rewind or
    // a reset ends it.
    struct StepRefusal {
        EntityId playerId = invalidEntityId;
        GridPosition3 cell {};
        float ageSeconds = 0.0f;

        // The share of its time after which it only fades.
        static constexpr float fadeStart = 0.5f;
        // How strongly both are lit, from 0 to 1: a flash, and its echo.
        [[nodiscard]] float flash() const;
    };
    [[nodiscard]] const StepRefusal* stepRefusal(EntityId playerId) const;
    // How far a bumping hero is from its cell, along the ground.
    [[nodiscard]] Vec2 stepBumpOffset(EntityId playerId) const;
    // How far a hero stands turned from its own facing toward what it last
    // shoved at. A blocked step is no move, so the rules leave the hero
    // facing as it was, and whatever it carries with it: the turn is drawn
    // on the hero alone. It lasts until an action moves the hero, animates
    // it or changes it, which gives the hero its facing back, or until the
    // board is rewound or reset.
    [[nodiscard]] float shoveFacingOffsetRadians(EntityId playerId) const;
    // `worldState` is the session's current state, used to create and remove
    // visuals. Deliberately not taken from `action.before`: see the definition.
    void beginAction(
        const GameplaySession::Action& action, const GameState& worldState,
        float elapsedSeconds = 0.0f);
    void seekAction(
        const GameplaySession::Action& action,
        float elapsedSeconds);
    void finishAction(const GameState& state);
    void syncToGameState(const GameState& state);

    // The two session clocks below are kept as double and handed out as float
    // wrapped to this period. A float that only ever grows resolves 4 ms after
    // nine hours and 16 ms after a day and a half, and adding a frame time to
    // it rounds to that: animation first ran at the wrong speed and then, once
    // a frame was less than half a step, stopped. Wrapped, the float never
    // resolves worse than 4 ms. Everything driven by the clocks jumps once
    // when they wrap, about every 18 hours of running.
    static constexpr double clockWrapSeconds = 65536.0;

    [[nodiscard]] float conveyorBeltScrollOffset(float stepDurationSeconds) const;
    // Runs backward during undo, so it can be negative; the wrap keeps the
    // sign and is continuous through zero.
    [[nodiscard]] float worldAnimationTimeSeconds() const
    {
        return wrappedClockSeconds(worldAnimationTimeSeconds_);
    }
    // Monotonic presentation time used for transitions between clips. Unlike
    // worldAnimationTimeSeconds it does not run backward during undo, and
    // unlike clip-local clocks it does not jump when the selected clip changes.
    // Consumers use the difference between two readings; the reading after a
    // wrap is lower than the one before it.
    [[nodiscard]] float animationTransitionTimeSeconds() const
    {
        return wrappedClockSeconds(animationTransitionTimeSeconds_);
    }
    [[nodiscard]] float cameraPitchDegrees() const { return cameraPitch_.degrees; }
    [[nodiscard]] float cameraYawDegrees() const { return cameraYaw_.degrees; }
    [[nodiscard]] const std::vector<PlayerVisual>& players() const { return players_; }
    [[nodiscard]] const std::vector<EntityVisual>& movables() const { return movables_; }
    [[nodiscard]] const std::vector<EnemyVisual>& enemies() const { return enemies_; }
    // One per GameState::elevators entry; renderPosition is the platform's
    // cell, interpolated while an action carries it between stops.
    [[nodiscard]] const std::vector<EntityVisual>& elevators() const { return elevators_; }
    [[nodiscard]] const std::vector<EntityVisual>& minecarts() const { return minecarts_; }
    // The visual of one unit or platform, or null. The visuals are in the
    // order of the state they were last matched to, so the place of the unit
    // in a state is a good place to look first: `expected`.
    [[nodiscard]] const EntityVisual* visualOf(EntityTarget target, std::size_t expected = 0) const;
    [[nodiscard]] const PlayerVisual* heroVisual(EntityId id, std::size_t expected = 0) const;
    [[nodiscard]] const EnemyVisual* enemyVisual(EntityId id, std::size_t expected = 0) const;
    // Missing samples use the settled gameplay state. Buttons rest released
    // even while their logical signal remains active through a world step.
    [[nodiscard]] std::optional<float> controlActivation(GridPosition3 cell) const;

private:
    struct FloorBreak {
        GridPosition3 cell;
        float age;
        float untilCommit;
        float playbackRate;
    };

    struct ControlVisual {
        GridPosition3 cell {};
        float activation = 0.0f;
    };

    struct TurretRecoil {
        EntityId turretId = invalidEntityId;
        MoveDirection direction = MoveDirection::Up;
        float ageSeconds = 0.0f;
    };

    struct StepBump {
        EntityId playerId = invalidEntityId;
        MoveDirection direction = MoveDirection::Up;
        float ageSeconds = 0.0f;
        // Something stood in the way to shove at. A hero that leans out past
        // the edge of the board, or failing a teleport, only leans.
        bool pushes = false;
        // The push clip's own clock when the shove began, so that the clip
        // goes on from where the last push left it.
        float pushClipStartSeconds = 0.0f;
    };

    struct BlockedStepReport {
        EntityId controller = invalidEntityId;
        MoveDirection direction = MoveDirection::Up;
        EntityId player = invalidEntityId;
        std::optional<GridPosition3> teleportDestination;
        std::optional<GridPosition3> strideDestination;
    };

    // One angle of the camera, easing toward its latest target.
    struct CameraAngle {
        float degrees = 0.0f;
        float start = 0.0f;
        float target = 0.0f;
        float elapsedSeconds = 0.0f;

        // An angle that `wraps` turns the short way round.
        void moveTo(float newTarget, float dt, float transitionSeconds, bool wraps);
    };

    [[nodiscard]] PlayerVisual* hero(EntityId id);
    [[nodiscard]] EnemyVisual* enemy(EntityId id);
    [[nodiscard]] AnimatedActorVisual* actor(EntityTarget target);
    [[nodiscard]] EntityVisual* motion(EntityTarget target);

    // The parts of beginAction.
    void scheduleFloorBreaks(const GameplaySession::Action& action, float elapsedSeconds);
    void clearOverturned();
    void releaseShoves(const GameplaySession::Action& action);
    void startRobotTreads(const GameplaySession::Action& action, const GameState& worldState);
    void faceHeroes(const GameplaySession::Action& action);
    void turnEnemies(const GameplaySession::Action& action);
    // Where the living unit an enemy looks at is, seen from the enemy.
    [[nodiscard]] std::optional<Vec2> enemyGaze(EnemyVisual& enemy, const GameState& state) const;

    // The parts of seekAction. `sourceTime` is a time of the timeline, which
    // undo plays backwards.
    void seekTurns(const GameplaySession::Action& action, float progress);
    void seekControls(const ActionPresentationTimeline& timeline, float sourceTime);
    void seekMotions(const ActionPresentationTimeline& timeline, float sourceTime, bool reversed);
    void seekAnimations(const ActionPresentationTimeline& timeline, float sourceTime, bool reversed);

    void scheduleRipple(RenderFrameData::WaterRipple ripple);
    void scratchAlong(const Puzzle& puzzle, const ActionMotionTrack& track, float elapsedSeconds);
    void retainScratch(const RenderFrameData::RockScratch& scratch);
    void startStepBump(const Puzzle& puzzle, const GameState& state, const BlockedStepReport& report,
        std::size_t index, std::vector<GameplayFeedbackCue>& cues);
    // Shows each shoving hero its push animation, or stands it down once
    // the shove is over.
    void applyStepBumpAnimations();
    // Ends a hero's bump before its time.
    void endStepBump(EntityId playerId);

    std::vector<PlayerVisual> players_;
    std::vector<EntityVisual> movables_;
    std::vector<EnemyVisual> enemies_;
    std::vector<EntityVisual> elevators_;
    std::vector<EntityVisual> minecarts_;
    std::vector<ControlVisual> controls_;
    std::vector<TurretRecoil> turretRecoils_;
    std::vector<StepBump> stepBumps_;
    std::vector<StepRefusal> stepRefusals_;
    // Heroes that have moved since they last bumped: the ones a held
    // direction may bump again.
    std::vector<EntityId> stepBumpArmed_;
    struct SongFade {
        EntityId controller = invalidEntityId;
        float strength = 0.0f;
    };
    SongFade playedSong_;
    SongFade leavingSong_;
    std::vector<BlockedStepReport> pendingBlockedSteps_;
    std::vector<FloorBreak> floorBreaks_;
    // Both include contacts that an action has yet to reach, whose age is
    // negative. The scratches run from the first deposited to the last.
    std::vector<RenderFrameData::WaterRipple> waterRipples_;
    std::vector<RenderFrameData::RockScratch> rockScratches_;
    std::uint8_t nextRockScratchPattern_ = 0;
    const AnimationCatalog* animationCatalog_ = nullptr;
    // Where a reversed action's timeline is sampled from. The only piece of
    // per-action state the presentation keeps; three sibling members were
    // written on every action and never read once, so they are gone.
    //
    // Undo is the only reversed action, and only runs when nothing else is in
    // flight, so one value suffices even with concurrent actions.
    float reverseSourceStartSeconds_ = 0.0f;
    [[nodiscard]] static float wrappedClockSeconds(double clockSeconds);
    double worldAnimationTimeSeconds_ = 0.0;
    double animationTransitionTimeSeconds_ = 0.0;
    CameraAngle cameraPitch_;
    CameraAngle cameraYaw_;
};

// Where a unit is drawn, or its cell when no presentation shows it. The place
// is the corner of the tile the unit fills.
[[nodiscard]] inline Vec3 shownPosition(const GameplayPresentation* presentation,
    EntityTarget target, GridPosition3 cell, std::size_t expected = 0)
{
    const auto* visual = presentation ? presentation->visualOf(target, expected) : nullptr;
    return visual ? visual->renderPosition : toVec3(cell);
}

} // namespace sokoban
