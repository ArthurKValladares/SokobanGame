#pragma once

#include "engine/ActionPlan.hpp"
#include "engine/ActionPresentation.hpp"
#include "engine/ActionScheduler.hpp"
#include "engine/GameplayConfig.hpp"
#include "engine/Puzzle.hpp"
#include "engine/Rules.hpp"

#include <cstddef>
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <utility>
#include <span>
#include <vector>

namespace sokoban {

// An input as far as solutions are concerned: one that started something.
enum class PlayerInput : std::uint8_t {
    Up,
    Down,
    Left,
    Right,
    CycleHero,
    Interact,
    Undo,
    HandleGem,
};

// Headless orchestration for a puzzle or overworld. This owns command buffering,
// authoritative state, action timing, history, undo/restart, and automatic
// world steps. GameplayLoop translates semantic input and advances the
// presentation around its actions.
class GameplaySession {
public:
    struct Controls {
        bool undoHeld = false;
        std::optional<MoveDirection> verticalMove;
        std::optional<MoveDirection> horizontalMove;
    };

    // One discrete world step (or undo/restart transition). State remains at
    // `before` until the presentation layer completes the action.
    //
    // The type lives in ActionPlan.hpp, where the pure functions that produce
    // it live too. It is an alias rather than its own struct so that the save
    // format, which persists these inside `Snapshot`, is unaffected.
    using Action = ActionPlan;

    struct Snapshot {
        GameState state;
        std::vector<Action> undoStack;
        int playerMoveCount = 0;
        bool automaticMotionPaused = false;
        EntityId activeHeroController = invalidEntityId;

        bool operator==(const Snapshot&) const = default;
    };

    void reset(const Puzzle& puzzle);
    // Starts a test session from a supplied state with an empty undo history.
    // Saved checkpoints go through restore(), which validates their history.
    void resetToState(
        const GameState& state, EntityId activeHeroController);
    [[nodiscard]] Snapshot snapshot() const;
    // Validation checks at most this many rule steps per candidate input/scope,
    // including its first step. This exceeds one planner batch because slide
    // continuations can fold into a single history entry. Replay stops on a
    // cycle or at this budget; an endpoint not reached by then is rejected
    // without changing the session.
    static constexpr std::size_t maxCheckpointReplaySteps = 10'000;
    [[nodiscard]] bool restore(
        const Puzzle& puzzle, const Snapshot& snapshot,
        bool allowOverworldReturns = false);

    void queueMove(MoveDirection direction);
    void queueActivate();
    void queueHandleGem();
    void queueMirror() { queueActivate(); }
    void queueUndo();
    void queueRestart();
    void cycleActiveHero();
    // One of the heroes that `cycleActiveHero` would hand over to, or
    // `invalidEntityId` when nobody else is there and alive.
    [[nodiscard]] EntityId nextHero() const;
    // The player's hero died, and another took over by itself. Undoing the death
    // gives the first one back, unless the player has chosen since.
    [[nodiscard]] bool leftDeadHero() const { return deadHeroController_ != invalidEntityId; }
    // Whether Activate would do something now, and still once everything in
    // flight has landed. Allocates only when the board has changed.
    [[nodiscard]] bool offersActivate(const Puzzle& puzzle) const;
    [[nodiscard]] std::optional<GridPosition3> readingLectern() const { return readingLectern_; }
    void dismissLectern();
    void dropQueuedCommands() { pendingCommands_.clear(); }

    // The heroes stand on the Ends of this board and will not stay there alive.
    void refuseEnd() { refusedEnd_ = state(); }
    [[nodiscard]] bool endRefused() const { return refusedEnd_ == state(); }

    // While set, a hero's own steps take less time than anything else's.
    void setRunning(bool running) { running_ = running; }

    [[nodiscard]] bool tryStartNextAction(const Puzzle& puzzle, const Controls& controls);
    void advanceActiveAction(float dt);
    void completeActiveAction(std::vector<GridPosition3>* crystalPuffs = nullptr);

    struct TurretShotEvent {
        rules::TurretShot shot;
        float impactDelaySeconds = 0.0f;
    };
    // Takes presentation events whose trigger point has been reached. Shots
    // caused by movement become ready only after that movement leg has
    // finished; stationary volleys remain ready at action start.
    [[nodiscard]] std::vector<TurretShotEvent> takeReadyTurretShots();
    [[nodiscard]] std::vector<GameplaySoundEvent> takeReadySounds();
    void setActionSoundCues(std::size_t actionId, std::vector<GameplaySoundCue> cues);
    // Delivered as the sound cues are: once, when the action reaches them,
    // and never by an action running backward.
    void appendReadyFeedback(std::vector<GameplayFeedbackCue>& ready);
    void setActionFeedbackCues(
        std::size_t actionId, std::vector<GameplayFeedbackCue> cues);

    // A hero could not take its requested step. A shared controller can
    // still admit the steps of its other copies.
    struct BlockedStep {
        EntityId controller = invalidEntityId;
        MoveDirection direction = MoveDirection::Up;
        // The attempt answered a press. A direction that is merely held down
        // is tried again on every frame, and reports again on every frame.
        bool pressed = false;
        EntityId player = invalidEntityId;
        // Captured when the attempt is planned, so feedback cannot drift to
        // a different endpoint while another action is still being drawn.
        std::optional<GridPosition3> teleportDestination;
        // The same for a step that orange light lengthens.
        std::optional<GridPosition3> strideDestination;

        bool operator==(const BlockedStep&) const = default;
    };
    // The blocked steps since the last call, one for each hero and
    // direction. Presentation decides which of them the hero shows; a
    // session nobody asks holds at most that handful.
    [[nodiscard]] std::vector<BlockedStep> takeBlockedSteps();
    // The same in two steps, keeping their storage: a held direction can be
    // refused every frame.
    [[nodiscard]] std::span<const BlockedStep> blockedSteps() const { return blockedSteps_; }
    void clearBlockedSteps() { blockedSteps_.clear(); }
    [[nodiscard]] bool hasBlockedSteps() const { return !blockedSteps_.empty(); }

    [[nodiscard]] const GameState& state() const { return scheduler_.state(); }
    [[nodiscard]] bool moving() const { return !scheduler_.idle(); }
    [[nodiscard]] bool readyForPuzzleSelection(const Puzzle& puzzle) const;
    // The world as it will stand once everything in flight has committed.
    //
    // What rendering needs when it wants to know where an action is going: no
    // single action's `after` answers that any more, since each is a snapshot
    // taken when it started and blind to the others. Applying every in-flight
    // delta to the live state does, and the deltas are disjoint by construction
    // so the order they are applied in does not matter.
    [[nodiscard]] GameState projectedState() const { return projectedStateView(); }
    [[nodiscard]] const GameState& projectedStateView() const
    {
        return scheduler_.projectedStateView();
    }
    // These owning previews survive frames; refresh at discrete world changes.
    [[nodiscard]] const std::optional<rules::MirrorActivationPreview>&
    activationPreview(const Puzzle& puzzle, bool projected = false) const;
    [[nodiscard]] const std::vector<rules::MirrorBeamSegment>&
    invalidMirrorBeams(const Puzzle& puzzle, bool projected = false) const;
    [[nodiscard]] const rules::InvalidMirrorPreview&
    invalidMirrorPreview(const Puzzle& puzzle, bool projected = false) const;

    // Several actions can be in flight at once. The accessors below still speak
    // in terms of a single "active" action, resolving to the one that has been
    // running longest, so callers that have no notion of concurrency yet -
    // `Application` and `RenderFrameBuilder` - keep working unchanged. They read
    // as a default-constructed action while idle.
    [[nodiscard]] const Action& activeAction() const;
    [[nodiscard]] float activeActionDuration() const;
    [[nodiscard]] float activeActionElapsedSeconds() const;
    [[nodiscard]] float activeActionRemainingSeconds() const;
    [[nodiscard]] bool activeActionComplete() const;
    [[nodiscard]] const std::vector<ActionScheduler::InFlight>& inFlight() const
    {
        return scheduler_.inFlight();
    }
    // A slide that somebody caught before its end: the action as it was planned,
    // and when it ends now. Effects planned for later than that do not happen.
    struct CaughtSlide {
        Action planned;
        float endSeconds = 0.0f;
    };
    [[nodiscard]] const std::vector<CaughtSlide>& caughtSlides() const { return caughtSlides_; }
    void clearCaughtSlides() { caughtSlides_.clear(); }
    // One action in flight, by the id `tryStart` gave it. Null once it has
    // committed.
    [[nodiscard]] const ActionScheduler::InFlight* findInFlight(
        std::size_t actionId) const;
    // How long until the next action finishes. Advancing by more than this
    // would step over a completion boundary, committing an action late and
    // planning whatever follows it from a state that never existed. Zero when
    // idle, or when something is already due.
    [[nodiscard]] float timeToNextCompletion() const;
    // A stopped robot releases its cells and riders between patrol tiles.
    // This simulation-time deadline also wakes an otherwise idle world.
    [[nodiscard]] std::optional<float> timeToNextRobotPatrol() const;
    // Whether any action has run its full duration. `activeActionComplete`
    // asks the same of the oldest one only.
    [[nodiscard]] bool anyActionComplete() const;
    // Number of actions committed since reset or restore, including reversed
    // actions. This is telemetry only; `undoCount` reports retained undo state.
    [[nodiscard]] std::size_t completedActionCount() const
    {
        return completedActionCount_;
    }
    [[nodiscard]] std::size_t undoCount() const { return undoHistory_.size(); }
    [[nodiscard]] std::size_t mirrorActivationSequence() const
    {
        return mirrorActivationSequence_;
    }
    [[nodiscard]] const std::vector<GridPosition3>&
        lastMirrorSwapDestinations() const
    {
        return lastMirrorSwapDestinations_;
    }
    [[nodiscard]] std::size_t witchSwapSequence() const
    {
        return witchSwapSequence_;
    }
    [[nodiscard]] const std::vector<GridPosition3>&
        lastWitchSwapDestinations() const
    {
        return lastWitchSwapDestinations_;
    }
    [[nodiscard]] int playerMoveCount() const { return playerMoveCount_; }
    // Every input that started an action (or switched hero) since the last
    // reset, restore or restart, in order. Developer builds save it as a solution
    // when a puzzle is solved; held-key repeats appear once per step.
    [[nodiscard]] const std::vector<PlayerInput>& inputLog() const
    {
        return inputLog_;
    }
    // After an undo, slides and belts wait for the next input-driven step.
    [[nodiscard]] bool automaticMotionPaused() const
    {
        return autoMotionPaused_;
    }
    [[nodiscard]] EntityId activeHeroController() const
    {
        return activeHeroController_;
    }
    [[nodiscard]] std::optional<CharacterType> activeHeroCharacter() const;
    // Admission results for the current board, for deciding whether the
    // reservation machinery is earning its keep. See `AdmissionStats`.
    [[nodiscard]] const ActionScheduler::AdmissionStats& admissionStats() const
    {
        return scheduler_.admissionStats();
    }
    [[nodiscard]] float stepDurationSeconds() const { return stepDurationSeconds_; }
    [[nodiscard]] const rules::StepRates& stepRates() const { return stepRates_; }

    void setStepDurationSeconds(float durationSeconds);
    void setStepRates(rules::StepRates rates)
    {
        if (!(stepRates_ == rates)) {
            stepRates_ = rates;
            ++planningPolicyRevision_;
        }
    }
    // Optional world-level invariant checked against the state projected after
    // each newly planned action. Composed overworlds use this to prevent one
    // input from leaving living players owned by different screens.
    //
    // The policy is runtime configuration, not checkpoint state. Reset and
    // restore deliberately preserve it so Application can install the map
    // invariant once for the currently loaded world. If its captured invariant
    // changes, reinstall the policy to invalidate cached unsuccessful plans.
    using ActionAdmissionPolicy = std::function<bool(const GameState&)>;
    void setActionAdmissionPolicy(ActionAdmissionPolicy policy)
    {
        actionAdmissionPolicy_ = std::move(policy);
        ++planningPolicyRevision_;
    }
    void clearActionAdmissionPolicy()
    {
        actionAdmissionPolicy_ = {};
        ++planningPolicyRevision_;
    }
    // Targets the oldest in-flight action. `GameplayLoop` installs a
    // timeline on the action it has just started, which is the oldest only
    // because it starts one at a time; the id overloads are what a caller
    // starting several in a frame needs.
    void setActiveActionPresentation(ActionPresentationTimeline presentation);
    void setActionPresentation(
        std::size_t actionId, ActionPresentationTimeline presentation);
    void setActionPresentationLegEnds(
        std::size_t actionId, std::vector<float> legEnds);
    void setActionDuration(std::size_t actionId, float durationSeconds);

private:
    std::optional<GridPosition3> readingLectern_;
    EntityId readingHero_ = invalidEntityId;
    bool waitingForMoveRelease_ = false;
    enum class CommandType : uint8_t {
        Move,
        Activate,
        Undo,
        Restart,
        HandleGem,
    };

    struct Command {
        CommandType type = CommandType::Move;
        MoveDirection direction = MoveDirection::Up;
        EntityId controller = invalidEntityId;
        // When it was entered, on the session clock, so a command the player
        // has visibly outlived can be dropped rather than played back.
        float queuedAtSeconds = 0.0f;
    };

    // Why an attempt to start something did or did not produce an action.
    //
    // The distinction exists for the command queue. Under the one-at-a-time
    // guard a pop was always followed by an admission, so a plain bool was
    // enough; once the reservation table can refuse, a command that was refused
    // has to go back on the queue and one that was impossible must not, or a
    // player walking into a wall would retry it until it went stale.
    enum class StartOutcome : uint8_t {
        // Admitted, and now in flight.
        Started,
        // Nothing to do. There was no plan to make - the move is into a wall,
        // there is no undo history, the mirror activation is invalid. Retrying
        // cannot help, because only a committed action changes the state this
        // was judged against, and by then the command is the player's stale
        // idea of a world that has moved on.
        Impossible,
        // Planned, but something already in flight holds a cell it needs. The
        // decision is queued, not rejected: it goes back on the front of the
        // queue and is retried on a later frame, and staleness is what stops it
        // retrying forever.
        Refused,
    };

    void enqueue(Command command);
    [[nodiscard]] bool isStale(const Command& command) const;

    [[nodiscard]] StartOutcome tryStartHeldMove(
        const Puzzle& puzzle, const Controls& controls);
    // One input-driven step for the selected authored hero and its mirror
    // copies, together with the slide it sets off, admitted as one causal
    // group.
    //
    // The consequence is planned here rather than when the step commits. Both
    // plans are therefore made from the same instant, which is what settles the
    // slide's destination at the moment of the push; planning it on commit
    // would settle it against a state that arrives a step late, and that is
    // precisely the stability bug this whole design exists to remove.
    [[nodiscard]] StartOutcome tryStartPlayerStep(
        const Puzzle& puzzle, MoveDirection input, EntityId controller);
    [[nodiscard]] StartOutcome planPlayerStep(
        const Puzzle& puzzle, MoveDirection input, EntityId controller);
    // Motion nobody asked for: entities still carrying momentum, and entities
    // standing on a belt.
    //
    // Sliders and riders are two actions, not one. A slide is committed to its
    // end as a chain, while a ride is one step and re-planned - belts never
    // terminate, so a chained ride would be an action that never ends.
    // Entities an action already owns are left out, or the same motion would be
    // planned twice and the copy refused by the claims of the original.
    [[nodiscard]] StartOutcome tryStartAmbientMotion(const Puzzle& puzzle);
    // A key that was pressed, between two layers of a fall. False leaves it queued.
    [[nodiscard]] bool tryStartDuringFall(const Puzzle& puzzle, const Controls& controls);
    // What hangs in the air, one layer further down. It folds into the last undo
    // entry: undo puts the board back as it was when that action began, with
    // whatever was in the air then still in the air.
    [[nodiscard]] StartOutcome tryStartFalls(const Puzzle& puzzle);
    [[nodiscard]] StartOutcome planAmbientMotion(const Puzzle& puzzle);
    [[nodiscard]] StartOutcome tryStartActivationAction(const Puzzle& puzzle);
    [[nodiscard]] StartOutcome planActivationAction(const Puzzle& puzzle);
    [[nodiscard]] StartOutcome tryStartGemAction(const Puzzle& puzzle, EntityId controller);
    [[nodiscard]] StartOutcome tryStartUndoMove(const Puzzle& puzzle);
    [[nodiscard]] StartOutcome tryStartRestart(const Puzzle& puzzle);
    [[nodiscard]] StartOutcome tryStartHeldDirection(
        const Puzzle& puzzle,
        MoveDirection direction,
        std::optional<MoveDirection> queuedDirection,
        EntityId controller);
    // Runs one queued command. `Impossible` also covers a command this context
    // ignores entirely, such as a step while every hero is dead.
    [[nodiscard]] StartOutcome runCommand(
        const Puzzle& puzzle, const Command& command, const Controls& controls);
    [[nodiscard]] bool hasPendingMove(
        MoveDirection direction, EntityId controller) const;
    // Hands over when the active hero has died, and back once that is undone.
    void leaveDeadHero(const Controls& controls);
    // A key that is still down from walking the last hero to its death does not
    // move the next one. It counts again once it was let go.
    [[nodiscard]] Controls withoutKeysOfDeadHero(Controls controls);
    // Rules planning sees entities at the last world-step boundary they have
    // reached, while persistence and commits continue to use `state()`.
    [[nodiscard]] const GameState& planningState() const;
    // Whether a key that was just pressed waits for something to slide the last bit
    // into reach, as a Thief does who drags a stone that is skipping past. The slide
    // then ends there, and the key goes before what is left of it.
    [[nodiscard]] bool waitsToCatch(const Puzzle& puzzle, MoveDirection input, EntityId controller);
    // The same for Activate: a mirror takes a stone out of its skip, or puts somebody
    // down on a lily pad that drifts by.
    [[nodiscard]] bool waitsToActivate(const Puzzle& puzzle);
    // A pad is on its way to the next tile with one of these heroes, or to the tile that
    // one of them wants to step onto. A key that is pressed meanwhile counts from there.
    [[nodiscard]] bool waitsForPad(const Puzzle& puzzle, MoveDirection input, EntityId controller) const;
    // Whether a pad is taking one of these heroes to the next tile. A key that is
    // pressed on the way counts from there.
    [[nodiscard]] bool ridesPad(EntityId controller) const;
    // Ends that slide once its leg `leg` is over.
    void catchAfterLeg(const ActionScheduler::InFlight& action, std::size_t leg);
    // What a caught slide leaves moving goes on when the key turns out to have to wait.
    [[nodiscard]] bool resumeCaughtSlide(const Puzzle& puzzle);
    struct PlanningStamp {
        const Puzzle* puzzle = nullptr;
        uint64_t state = 0;
        uint64_t progress = 0;
        uint64_t policy = 0;
        EntityId hero = invalidEntityId;
        int reservationStep = 0;
        float robotSecondsPerTile = 0.0f;
        bool operator==(const PlanningStamp&) const = default;
    };
    struct FailedPlanningAttempt {
        PlanningStamp stamp;
        EntityId controller = invalidEntityId;
        StartOutcome outcome = StartOutcome::Impossible;
        bool valid = false;
    };
    [[nodiscard]] PlanningStamp planningStamp(const Puzzle& puzzle) const;
    uint64_t planningPolicyRevision_ = 1;
    void noteBlockedStep(const Puzzle& puzzle, EntityId controller, MoveDirection direction);
    void noteBlockedStep(BlockedStep blocked);
    // Mirror copies share an input, not an outcome: one can teleport while
    // another is blocked. Reports only the copies whose pink attempt failed,
    // with the endpoint from the same board that planned that attempt.
    void noteBlockedTeleports(const Puzzle& puzzle, const Action& step,
        MoveDirection input, EntityId controller);
    // Whether the reading hero will still be next to its lectern once
    // everything in flight has landed.
    [[nodiscard]] bool canReachLectern(const Puzzle& puzzle) const;
    // Everything but the board, its history's base and the active hero.
    void clearTransientState();
    std::vector<BlockedStep> blockedSteps_;
    std::array<FailedPlanningAttempt, 4> failedPlayerAttempts_;
    FailedPlanningAttempt failedAmbientAttempt_;
    FailedPlanningAttempt failedFallAttempt_;
    // The swap in the air that the falls wait for.
    std::optional<std::size_t> midAirSwap_;
    // The slide that was last ended early.
    std::optional<std::size_t> caughtSlide_;
    std::vector<CaughtSlide> caughtSlides_;
    // The command that is being tried was pressed, and is not only held.
    bool tryingPressedKey_ = false;
    // What has fallen a layer or more and has not come down yet. The first layer
    // does not wait for a key.
    std::vector<EntityId> fallenLayer_;
    FailedPlanningAttempt failedActivationAttempt_;
    std::optional<GameState> refusedEnd_;
    // Whether Activate waits for what slides, as asked at `stamp`.
    struct ActivationWait {
        PlanningStamp stamp {};
        bool waits = false;
        bool valid = false;
    };
    ActivationWait activationWait_;
    mutable const Puzzle* previewPuzzleBoard_ = nullptr;
    mutable std::array<uint64_t, 2> previewRevisions_ {};
    mutable std::array<std::optional<rules::MirrorActivationPreview>, 2>
        activationPreviews_;
    mutable std::array<rules::InvalidMirrorPreview, 2> invalidMirrorPreviews_;
    // Finds the completed action whose momentum an automatic continuation is
    // spending. A slide resumed after a checkpoint must still fold into that
    // cause so later player steps remain ordered behind it in history.
    [[nodiscard]] std::size_t continuationCausalGroup(
        const Action& action) const;
    // Hands a plan to the scheduler, which admits it only if nothing already
    // running would be disturbed: `Refused` when something is, `Impossible`
    // when the admission policy forbids where it ends.
    //
    // `causalGroup` is the player action this one belongs to; zero opens a new
    // one. Consequences of an action - the slide a push starts - pass the group
    // of the action that caused them, so that they undo together.
    [[nodiscard]] StartOutcome beginAction(
        const Puzzle& puzzle, plans::PlannedAction planned, std::size_t causalGroup = 0);
    // The same for an action that is not a move and leaves the total as it is.
    [[nodiscard]] StartOutcome beginUncountedAction(
        const Puzzle& puzzle, plans::PlannedAction planned, std::size_t causalGroup = 0);
    // The same for an undo or a restart, known only by its endpoints.
    [[nodiscard]] StartOutcome beginWorldRewrite(const Puzzle& puzzle, Action action);
    [[nodiscard]] bool actionAdmissionAllows(
        std::span<const ActionScheduler::Pending> actions) const;
    // Everything the scheduler needs to admit one plan, including the claims
    // derived from the cells its entities pass through.
    //
    // `deferral` holds an action back that was planned now but begins later -
    // the slide a push sets off. It is admitted immediately, so its cells are
    // held from this moment and nothing can invalidate the outcome already
    // promised for it.
    [[nodiscard]] static ActionScheduler::Pending makePending(
        const Puzzle& puzzle, plans::PlannedAction planned, ActionDeferral deferral = {});
    // Drops entities some action in flight is already moving.
    //
    // Nothing may plan for them: authoritative state does not change until an
    // action commits, so a second plan made from it would be the same motion
    // over again, and its claims would collide with the copy already running.
    // This applies as much to the consequences of a player's step as to ambient
    // motion - a block still sliding is visible in the state that step produces
    // and would otherwise be handed a second slide.
    [[nodiscard]] std::vector<EntityId> withoutEntitiesInFlight(
        std::vector<EntityId> candidates) const;
    [[nodiscard]] bool robotHasRiderInFlight(EntityId robot) const;
    [[nodiscard]] bool actionUsesMovingPlatformSupport(const Action& action) const;
    // Bookkeeping for one action that has just committed: history, the undo
    // stack, and the running move total.
    void recordCompletion(Action action, std::size_t causalGroup);
    // Re-derives entries from `index` onward so each begins where the previous
    // one ended.
    //
    // An entry records what its action *changed*, not the state that action was
    // planned against - under concurrency those differ, because another action
    // may have committed in between and written entities of its own. Storing
    // the change and replaying it onto the running chain keeps `restore`'s
    // linear-chain invariant true by construction, whatever order things
    // actually committed in.
    //
    // Needed on a fold: composing a consequence into the entry its cause opened
    // moves that entry's endpoint, and anything appended after it has to
    // follow. The tail is short - only what committed between the two - so this
    // is not the whole stack.
    void rebaseUndoFrom(std::size_t index);

    // Buffered input is a courtesy, not a recording. Once slides resolve as one
    // long action, an unbounded queue turns a moment of mashing during a slide
    // into a burst of moves afterwards that the player is no longer asking for.
    //
    // Two is enough for the input this game actually produces: a move plus the
    // perpendicular one that `tryStartHeldDirection` buffers for diagonals.
    static constexpr std::size_t maxQueuedCommands = 2;
    // Long enough to survive a normal step, short enough that a command does
    // not outlive the situation it was meant for.
    static constexpr float commandStalenessSeconds = 1.0f;

    // Owns the authoritative state, every action in flight, their per-action
    // clocks, the shared step clock, and the reservations that decide whether a
    // new action may join them. The session decides *what* to plan and in what
    // order; the scheduler only executes.
    ActionScheduler scheduler_;
    struct RobotPatrolPause {
        EntityId robot = invalidEntityId;
        float remainingSeconds = 0.0f;
    };
    struct RobotPatrolAction {
        std::size_t actionId = 0;
        std::vector<EntityId> robots;
    };
    // Transient scheduling state; checkpoints resume from a free tile boundary.
    std::vector<RobotPatrolPause> robotPatrolPauses_;
    std::vector<RobotPatrolAction> robotPatrolActions_;
    std::deque<Command> pendingCommands_;
    // Completed forward actions that can still be undone. Reversed actions
    // remove entries from this stack and never become undoable again.
    //
    // One entry per *player* action, not per scheduled action. A push and the
    // slide it sets off are two actions to the scheduler and one entry here:
    // the consequence folds into the entry its cause created. Checkpoint
    // validation replays that combined transition through the scoped rules;
    // the planner's transient legs do not enter the save format.
    std::vector<Action> undoHistory_;
    // Which causal group each undo entry belongs to, so a consequence folds
    // into its own cause rather than into whatever committed most recently -
    // ambient motion can interleave. Parallel to `undoHistory_`, never
    // persisted: a restored session has no action in flight, so every group is
    // closed and each entry is its own.
    std::vector<std::size_t> undoGroups_;
    std::size_t nextCausalGroup_ = 1;
    // Diagnostic telemetry needs the number of completions, not copies of
    // their before/after states and presentation data.
    std::size_t completedActionCount_ = 0;
    // The puzzle's opening state, which is where the undo chain is anchored.
    // `restore` validates the stack by replaying from exactly this.
    GameState undoBaseState_;
    float stepDurationSeconds_ = config::stepDurationSeconds;
    int playerMoveCount_ = 0;
    EntityId activeHeroController_ = invalidEntityId;
    EntityId deadHeroController_ = invalidEntityId;
    Controls keysOfDeadHero_;
    // Transient event sequence; intentionally excluded from save snapshots.
    std::size_t mirrorActivationSequence_ = 0;
    std::vector<GridPosition3> lastMirrorSwapDestinations_;
    // Transient presentation event for a witch spell. The two endpoints of
    // every admitted swap are retained until the next spell so the frame loop
    // can emit smoke exactly once without persisting visual state in saves.
    std::size_t witchSwapSequence_ = 0;
    std::vector<GridPosition3> lastWitchSwapDestinations_;
    rules::StepRates stepRates_ {};
    // Rewinding freezes pending slides and conveyors until the next
    // input-driven step.
    bool autoMotionPaused_ = false;
    bool running_ = false;
    ActionAdmissionPolicy actionAdmissionPolicy_;
    std::vector<PlayerInput> inputLog_;
};

} // namespace sokoban
