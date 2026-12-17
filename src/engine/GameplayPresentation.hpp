#pragma once

#include <span>

#include "engine/GameplayFeedback.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/Math.hpp"
#include "engine/render/RenderTypes.hpp"

#include <array>
#include <cstddef>
#include <optional>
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
        // Signed physical tread travel, independent of idle/world clocks.
        // Per-action deltas make seeks idempotent and let deferred slide
        // continuations inherit the phase reached by their cause.
        float robotDriveTimeSeconds = 0.0f;
        std::vector<RobotDriveSample> robotDriveSamples;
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
    };

    void setAnimationCatalog(const AnimationCatalog* catalog)
    {
        animationCatalog_ = catalog;
    }
    void resetEntities(const GameState& state);
    void advanceClocks(float dt, bool reversed);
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
        const std::vector<GameState>& legs,
        float mechanicalDurationSeconds,
        float elapsedSeconds = 0.0f,
        float activationStepSeconds = config::stepDurationSeconds,
        std::span<const plans::PlannedAction::PistonCue> pistonChanges = {});
    void advanceWaterRipples(float dt);
    // Pending contacts follow the recorded hops, so long routes retain their
    // first impacts even when later contacts exceed the GPU's live budget.
    void scheduleRoundRockSkips(
        const Puzzle& puzzle, const GameplaySession::Action& action,
        float elapsedSeconds = 0.0f);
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
        std::span<const GridPosition3> pulsedButtons = {}) const;
    [[nodiscard]] float reverseDuration(
        const GameplaySession::Action& action) const;
    [[nodiscard]] std::vector<GameplaySoundCue> buildActionSoundCues(
        const Puzzle& puzzle,
        const GameplaySession::Action& action,
        const std::vector<GameState>& legs,
        const std::vector<plans::PlannedAction::PortalCue>& portals,
        float mechanicalDurationSeconds,
        float activationStepSeconds = config::stepDurationSeconds,
        std::span<const plans::TurretShotCue> shots = {},
        std::span<const plans::PlannedAction::PistonCue> pistonChanges = {},
        std::span<const GridPosition3> pulsedButtons = {}) const;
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
        std::optional<GridPosition3> teleportDestination = std::nullopt);
    [[nodiscard]] bool hasPendingStepBumps() const { return !pendingBlockedSteps_.empty(); }
    // Starts the bump of every hero whose report is due, and returns a cue
    // for each: where hero and obstacle meet.
    [[nodiscard]] std::vector<GameplayFeedbackCue> startDueStepBumps(
        const Puzzle& puzzle, const GameState& state,
        std::span<const ActionScheduler::InFlight> actions = {});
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
    [[nodiscard]] float cameraPitchDegrees() const { return cameraPitchDegrees_; }
    [[nodiscard]] float cameraYawDegrees() const { return cameraYawDegrees_; }
    [[nodiscard]] const std::vector<PlayerVisual>& players() const { return players_; }
    [[nodiscard]] const std::vector<EntityVisual>& movables() const { return movables_; }
    [[nodiscard]] const std::vector<EnemyVisual>& enemies() const { return enemies_; }
    // One per GameState::elevators entry; renderPosition is the platform's
    // cell, interpolated while an action carries it between stops.
    [[nodiscard]] const std::vector<EntityVisual>& elevators() const { return elevators_; }
    [[nodiscard]] const std::vector<EntityVisual>& minecarts() const { return minecarts_; }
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
    void scheduleFloorBreaks(const GameplaySession::Action& action, float elapsedSeconds);
    std::vector<FloorBreak> floorBreaks_;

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
    };

    // Shows each shoving hero its push animation, or stands it down once
    // the shove is over.
    void applyStepBumpAnimations();
    // Ends a hero's bump before its time.
    void endStepBump(EntityId playerId);
    static void setImmediatePosition(EntityVisual& visual, Vec3 target);
    [[nodiscard]] EntityVisual* findMotionVisual(EntityTarget target);
    [[nodiscard]] AnimatedActorVisual* findAnimatedVisual(EntityTarget target);
    [[nodiscard]] ActionPresentationTimeline buildActionPresentationLeg(
        const GameplaySession::Action& action,
        const Puzzle* puzzle,
        const std::vector<rules::PortalTransit>* transits,
        bool buttonPulse,
        float activationStepSeconds,
        std::span<const rules::CrystalChange> crystalChanges = {},
        std::span<const rules::PistonChange> pistonChanges = {},
        std::span<const GridPosition3> pulsedButtons = {}) const;

    std::vector<PlayerVisual> players_;
    std::vector<EntityVisual> movables_;
    std::vector<EnemyVisual> enemies_;
    std::vector<EntityVisual> elevators_;
    std::vector<EntityVisual> minecarts_;
    std::vector<ControlVisual> controls_;
    std::vector<TurretRecoil> turretRecoils_;
    std::vector<StepBump> stepBumps_;
    // Heroes that have moved since they last bumped: the ones a held
    // direction may bump again.
    std::vector<EntityId> stepBumpArmed_;
    std::vector<BlockedStepReport> pendingBlockedSteps_;
    std::array<RenderFrameData::WaterRipple,
        RenderFrameData::waterRippleCapacity> waterRipples_ {};
    std::size_t waterRippleCount_ = 0;
    std::vector<RenderFrameData::WaterRipple> roundRockRipples_;
    std::array<RenderFrameData::RockScratch,
        RenderFrameData::rockScratchCapacity> rockScratches_ {};
    std::size_t rockScratchCount_ = 0;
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
    float cameraPitchDegrees_ = 0.0f;
    float cameraPitchStartDegrees_ = 0.0f;
    float cameraPitchTargetDegrees_ = 0.0f;
    float cameraPitchTransitionElapsed_ = 0.0f;
    float cameraYawDegrees_ = 0.0f;
    float cameraYawStartDegrees_ = 0.0f;
    float cameraYawTargetDegrees_ = 0.0f;
    float cameraYawTransitionElapsed_ = 0.0f;
};

} // namespace sokoban
