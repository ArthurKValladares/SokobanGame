#include "engine/GameplayLoop.hpp"

#include "engine/ActionLegs.hpp"
#include "engine/Rules.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace sokoban {
namespace {

std::optional<MoveDirection> pressedAxis(
    const GameplayLoop::ButtonState& negative,
    const GameplayLoop::ButtonState& positive,
    MoveDirection negativeDirection,
    MoveDirection positiveDirection)
{
    if (negative.pressed == positive.pressed) {
        return std::nullopt;
    }
    if ((negative.pressed && positive.down) ||
        (positive.pressed && negative.down)) {
        return std::nullopt;
    }
    return negative.pressed ? negativeDirection : positiveDirection;
}

std::optional<MoveDirection> heldAxis(
    const GameplayLoop::ButtonState& negative,
    const GameplayLoop::ButtonState& positive,
    MoveDirection negativeDirection,
    MoveDirection positiveDirection)
{
    if (negative.down == positive.down) {
        return std::nullopt;
    }
    return negative.down ? negativeDirection : positiveDirection;
}

// Gives an action that has just started its presentation timeline, and puts its
// entities at their starting positions.
//
// Keyed by id rather than acting on "the" active action: several actions can be
// started in one pass, and the newest is not the one the single-action setters
// target.
void startPresentation(
    const Puzzle& puzzle,
    GameplaySession& session,
    GameplayPresentation& presentation,
    std::size_t actionId)
{
    const ActionScheduler::InFlight* started = session.findInFlight(actionId);
    if (started == nullptr) {
        return;
    }

    if (started->plan.presentation.empty()) {
        // An undone action without a recorded timeline gets the one it had
        // going forward.
        std::optional<GameplaySession::Action> forward;
        if (started->plan.reversed) {
            forward = started->plan;
            std::swap(forward->before, forward->after);
            forward->reversed = false;
            forward->durationSeconds = session.stepDurationSeconds();
        }
        session.setActionPresentation(
            actionId,
            presentation.buildActionPresentation(
                forward ? *forward : started->plan, started->legs, &puzzle, &started->portalTransits,
                session.stepDurationSeconds(), started->crystalChanges, started->pistonChanges,
                started->pulsedButtons, started->lightMoves));
        // Re-fetched after every mutation: the setters write through the
        // scheduler, and holding a pointer across them invites a stale read.
        started = session.findInFlight(actionId);
    }
    if (started->plan.reversed) {
        session.setActionDuration(
            actionId, presentation.reverseDuration(started->plan));
        started = session.findInFlight(actionId);
    }
    // The legs refer to the states of the action, which its setters below
    // leave where they are.
    const auto legs = actionLegs(&puzzle, started->plan, started->legs,
        started->mechanicalDurationSeconds, session.stepDurationSeconds(), started->pistonChanges,
        started->lightMoves);
    std::vector<float> legEnds;
    legEnds.reserve(legs.size());
    for (const ActionLeg& leg : legs) legEnds.push_back(leg.endSeconds);
    session.setActionPresentationLegEnds(actionId, std::move(legEnds));
    session.setActionSoundCues(actionId, started->silentReset
        ? std::vector<GameplaySoundCue> {}
        : presentation.buildActionSoundCues(puzzle, started->plan, legs,
            started->portalTransits, started->turretShots, started->pulsedButtons,
            session.activeHeroController()));
    session.setActionFeedbackCues(
        actionId, presentation.buildActionFeedbackCues(puzzle, started->plan));
    const float elapsed = started->elapsedSeconds;
    presentation.beginAction(started->plan, session.state(), elapsed);
    presentation.scheduleWaterEntries(puzzle, started->plan, legs, elapsed);
    presentation.scheduleRockScratches(puzzle, started->plan, elapsed);
    presentation.scheduleRoundRockSkips(puzzle, started->plan, elapsed);
    // A deferred action holds its claims but has not begun, and its entities
    // are still being driven by the action that caused it. Seeking it to zero
    // would snap them to where that action is going to leave them, cutting its
    // animation short. It takes them over when its own clock reaches zero.
    if (started->elapsedSeconds >= 0.0f) {
        presentation.seekAction(started->plan, 0.0f);
    }
}

// The highest action id in flight, used as a watermark for "already has a
// timeline". Ids only ever increase, so anything above it is new.
std::size_t highestInFlightId(const GameplaySession& session)
{
    std::size_t highest = 0;
    for (const ActionScheduler::InFlight& action : session.inFlight()) {
        highest = std::max(highest, action.id);
    }
    return highest;
}

// Installs a timeline on every action admitted since the watermark.
//
// One call to `tryStartNextAction` can start more than one action - a push and
// the slide it sets off are planned together - so taking the newest and
// assuming it is the only one would leave the others without a timeline, which
// makes them instantaneous and commits them on the frame they started.
void startNewPresentations(
    const Puzzle& puzzle,
    GameplaySession& session,
    GameplayPresentation& presentation,
    std::size_t& watermark,
    GameplayLoop::UpdateResult& result)
{
    std::vector<std::size_t> fresh;
    for (const ActionScheduler::InFlight& action : session.inFlight()) {
        if (action.id > watermark) {
            fresh.push_back(action.id);
        }
    }
    // Collected first: `startPresentation` writes through the session, and the
    // in-flight vector must not be iterated across a mutation.
    for (const std::size_t id : fresh) {
        watermark = std::max(watermark, id);
        startPresentation(puzzle, session, presentation, id);
        const auto* action = session.findInFlight(id);
        if (!action || (!action->plan.reversed && !action->silentReset)) continue;
        const auto sound = action->silentReset ? GameplaySound::Restart : GameplaySound::Undo;
        if (std::ranges::none_of(result.sounds,
                [sound](const auto& event) { return event.sound == sound; })) {
            result.sounds.push_back({ .sound = sound });
        }
    }
}

void appendReadyTurretShots(
    GameplaySession& session,
    std::vector<GameplayLoop::UpdateResult::TurretShotPresentation>& into,
    std::vector<GameplaySoundEvent>& sounds)
{
    for (GameplaySession::TurretShotEvent& event :
         session.takeReadyTurretShots()) {
        const auto cell = event.shot.turretCell;
        sounds.push_back({ .sound = GameplaySound::TurretFire,
            .source = { .position = toVec3(cell),
                .entity = event.shot.turret, .material = SoundMaterial::Metal } });
        into.push_back({
            .shot = std::move(event.shot),
            .impactDelaySeconds = event.impactDelaySeconds,
        });
    }
}

void appendReadySounds(GameplaySession& session, GameplayLoop::UpdateResult& result)
{
    const auto ready = session.takeReadySounds();
    result.sounds.insert(result.sounds.end(), ready.begin(), ready.end());
}

// The cues the actions in flight have reached, and the bumps of heroes whose
// step turned out to be blocked. The session only says that a step was
// blocked; which of those the hero shows is the presentation's to decide.
void appendReadyFeedback(
    const Puzzle& puzzle,
    GameplaySession& session,
    GameplayPresentation& presentation,
    GameplayLoop::UpdateResult& result)
{
    session.appendReadyFeedback(result.feedback);
    if (session.hasBlockedSteps()) {
        for (const GameplaySession::BlockedStep& blocked : session.blockedSteps()) {
            presentation.noteBlockedStep(
                session.state(), blocked.controller, blocked.direction, blocked.pressed,
                blocked.player, blocked.teleportDestination, blocked.strideDestination);
        }
        session.clearBlockedSteps();
    }
    if (!presentation.hasPendingStepBumps()) return;
    const auto bumps = presentation.startDueStepBumps(puzzle, session.state(), session.inFlight());
    result.feedback.insert(result.feedback.end(), bumps.begin(), bumps.end());
    if (!bumps.empty() && std::ranges::none_of(result.sounds,
            [](const auto& event) { return event.sound == GameplaySound::BlockedBump; })) {
        const auto& bump = bumps.front();
        result.sounds.push_back({ .sound = GameplaySound::BlockedBump,
            .source = { .position = bump.position - Vec3 { 0.5f, 0.5f, 0.0f },
                .entity = bump.entity, .intensity = bump.strength } });
    }
}

// Samples every action in flight at its own elapsed time. Each one clears and
// sets only the entities its own timeline names, so they compose.
void seekAllInFlight(
    const GameplaySession& session, GameplayPresentation& presentation)
{
    for (const ActionScheduler::InFlight& action : session.inFlight()) {
        // Not started yet; see `startPresentation`.
        if (action.elapsedSeconds < 0.0f) {
            continue;
        }
        presentation.seekAction(
            action.plan,
            std::min(
                action.elapsedSeconds,
                std::max(action.plan.durationSeconds, 0.0f)));
    }
}

} // namespace

// Whether the heroes stand on the Ends, and still do, alive, once what moves has come to
// rest. A gate that shuts on them a moment later makes it no win.
bool GameplayLoop::wins(const Puzzle& puzzle, GameplaySession& session)
{
    if (!rules::isAtUnlockedEnd(puzzle, session.state()) || session.endRefused()) return false;
    if (!session.moving() && !rules::hasPendingMotion(puzzle, session.state())) return true;

    // A patrol or a ring of belts never rests. Most are around within this time.
    constexpr float longestSeconds = 30.0f;
    constexpr float stepSeconds = 0.25f;
    GameplaySession ahead = session;
    ahead.dropQueuedCommands();
    GameplayPresentation unseen;
    unseen.resetEntities(ahead.state());
    for (float seconds = 0.0f; seconds < longestSeconds && !rules::anyPlayerDead(ahead.state()); seconds += stepSeconds) {
        (void)advance(puzzle, ahead, unseen, {}, stepSeconds, After::GoOn);
        if (!ahead.moving() && !rules::hasPendingMotion(puzzle, ahead.state())) break;
    }
    if (rules::isAtUnlockedEnd(puzzle, ahead.state())) return true;
    session.refuseEnd();
    return false;
}

float GameplayLoop::timeScale(const InputFrame& input)
{
    return input.runSlowTimeDown ? config::slowTimeScale
        : input.fastTimeDown ? config::fastTimeScale : 1.0f;
}

GameplayLoop::UpdateResult GameplayLoop::update(
    const Puzzle& puzzle,
    GameplaySession& session,
    GameplayPresentation& presentation,
    const InputFrame& input,
    float dt,
    bool playingDraft)
{
    const EntityId before = session.activeHeroController();
    const bool hadLeftDeadHero = session.leftDeadHero();
    UpdateResult result = advance(
        puzzle, session, presentation, input, dt, playingDraft ? After::NoteWin : After::StopAtWin);
    if (session.activeHeroController() != before && !result.activeHeroChanged) {
        result.activeHeroChanged = true;
        // Undo has its own sound when it gives the dead hero back.
        if (session.leftDeadHero() && !hadLeftDeadHero) {
            result.sounds.push_back({ .sound = GameplaySound::HeroSelect });
        }
    }
    presentation.followPlayedHero(session.activeHeroController(), dt);
    return result;
}

GameplayLoop::UpdateResult GameplayLoop::advance(
    const Puzzle& puzzle,
    GameplaySession& session,
    GameplayPresentation& presentation,
    const InputFrame& input,
    float dt,
    After after)
{
    session.setRunning(input.runDown || input.runSlowTimeDown);
    dt *= timeScale(input);
    UpdateResult result;
    const auto readingAtStart = session.readingLectern();
    const auto appendLecternSounds = [&]() {
        const auto reading = session.readingLectern();
        if (reading != readingAtStart) {
            if (readingAtStart) {
                result.sounds.push_back({ .sound = GameplaySound::BookClose,
                    .source = { .position = Vec3 { static_cast<float>(readingAtStart->x),
                        static_cast<float>(readingAtStart->y), static_cast<float>(readingAtStart->z) },
                        .material = SoundMaterial::Wood } });
            }
            if (reading) {
                result.sounds.push_back({ .sound = GameplaySound::BookOpen,
                    .source = { .position = Vec3 { static_cast<float>(reading->x),
                        static_cast<float>(reading->y), static_cast<float>(reading->z) },
                        .material = SoundMaterial::Wood } });
            }
        }
    };
    bool previouslySolved = after != After::GoOn && !session.endRefused() &&
        rules::isAtUnlockedEnd(puzzle, session.state());
    // A restored checkpoint can already satisfy the current End layout.
    if (after == After::StopAtWin && !session.moving() && wins(puzzle, session)) {
        result.puzzleSolved = true;
        return result;
    }

    const bool readingLectern = session.readingLectern().has_value();
    if (readingLectern && (input.interactPressed || input.dismissPressed)) {
        session.dismissLectern();
        appendLecternSounds();
        return result;
    }
    if (!readingLectern && input.cycleHeroPressed) {
        const EntityId before = session.activeHeroController();
        session.cycleActiveHero();
        result.activeHeroChanged =
            session.activeHeroController() != before;
        if (result.activeHeroChanged) result.sounds.push_back({ .sound = GameplaySound::HeroSelect });
    }
    if (!readingLectern && input.interactPressed) {
        session.queueActivate();
    }
    if (!readingLectern && input.handleGemPressed) {
        session.queueHandleGem();
    }
    if (!readingLectern && input.undoPressed) {
        session.queueUndo();
    }
    if (!readingLectern && input.restartPressed) {
        session.queueRestart();
        presentation.clearWaterRipples();
        presentation.clearRockScratches();
    }
    if (const std::optional<MoveDirection> vertical =
            pressedVertical(input)) {
        session.queueMove(*vertical);
    }
    if (const std::optional<MoveDirection> horizontal =
            pressedHorizontal(input)) {
        session.queueMove(*horizontal);
    }

    presentation.advanceAnimations(dt, session.state());
    float remainingTime = dt;
    std::size_t observedMirrorActivation =
        session.mirrorActivationSequence();
    std::size_t observedWitchSwap = session.witchSwapSequence();
    // Anything already running arrived with a timeline in an earlier frame.
    std::size_t presentedThrough = highestInFlightId(session);

    // The old loop had to finish one action before it could start the next,
    // because there was only ever one. It does not any more: admit whatever can
    // be admitted, advance everything, commit whatever finished.
    //
    // What is left of the loop is catch-up, not sequencing. A frame longer than
    // an action still has to run the world forward more than once, and it must
    // stop at each completion rather than step over it - an action committed
    // late would have whatever follows it planned against a state that never
    // existed.
    while (remainingTime > 0.0f) {
        const GameplaySession::Controls controls {
            .undoHeld = input.undoDown,
            .verticalMove = heldVertical(input),
            .horizontalMove = heldHorizontal(input),
        };
        while (session.tryStartNextAction(puzzle, controls)) {
            if (session.mirrorActivationSequence() !=
                observedMirrorActivation) {
                observedMirrorActivation = session.mirrorActivationSequence();
                result.mirrorActivated = true;
                result.mirrorSwapDestinations =
                    session.lastMirrorSwapDestinations();
            }
            if (session.witchSwapSequence() != observedWitchSwap) {
                observedWitchSwap = session.witchSwapSequence();
                result.witchSwapped = true;
                result.witchSwapDestinations =
                    session.lastWitchSwapDestinations();
                if (!result.witchSwapDestinations.empty()) {
                    const auto cell = result.witchSwapDestinations.front();
                    result.sounds.push_back({ .sound = GameplaySound::WitchSwap,
                        .source = { .position = toVec3(cell) } });
                }
            }
            startNewPresentations(
                puzzle,
                session,
                presentation,
                presentedThrough, result);
        }
        for (const auto& caught : session.caughtSlides()) {
            presentation.forgetRipplesAfter(puzzle, caught.planned, caught.endSeconds);
        }
        session.clearCaughtSlides();
        appendReadyTurretShots(session, result.turretShots, result.sounds);
        appendReadySounds(session, result);
        appendReadyFeedback(puzzle, session, presentation, result);
        const auto robotWake = session.timeToNextRobotPatrol();
        if (!session.moving() && !robotWake) {
            presentation.advanceWorldEffects(remainingTime);
            appendLecternSounds();
            return result;
        }

        float step = remainingTime;
        if (session.moving()) step = std::min(step, session.timeToNextCompletion());
        if (robotWake) step = std::min(step, *robotWake);
        remainingTime -= step;
        presentation.advanceWorldEffects(step);
        session.advanceActiveAction(step);
        for (UpdateResult::TurretShotPresentation& shot : result.turretShots) {
            shot.impactDelaySeconds = std::max(
                shot.impactDelaySeconds - step,
                0.0f);
        }
        appendReadyTurretShots(session, result.turretShots, result.sounds);
        appendReadySounds(session, result);
        appendReadyFeedback(puzzle, session, presentation, result);
        seekAllInFlight(session, presentation);
        if (!session.anyActionComplete()) {
            continue;
        }

        const bool forwardCompletion = std::ranges::any_of(session.inFlight(),
            [](const auto& action) {
                return !action.plan.reversed && !action.silentReset &&
                    action.elapsedSeconds >= action.plan.durationSeconds;
            });
        // A hero that the swap makes is only there once it has committed.
        std::vector<ActionOverturnTrack> overturned;
        for (const auto& action : session.inFlight()) {
            if (action.plan.reversed || action.elapsedSeconds < action.plan.durationSeconds) continue;
            const auto& tracks = action.plan.presentation.overturned;
            overturned.insert(overturned.end(), tracks.begin(), tracks.end());
        }
        session.completeActiveAction(&result.crystalPuffs);
        presentation.finishAction(session.state());
        presentation.overturn(overturned);
        // finishAction synchronizes structural changes and committed positions.
        // The committed state deliberately excludes actions that are still in
        // flight, so restore their exact samples before this frame is rendered.
        // This is required even when the completion consumed all remaining time.
        seekAllInFlight(session, presentation);
        const bool solvedNow = after != After::GoOn && wins(puzzle, session);
        if (solvedNow && !previouslySolved && forwardCompletion) {
            result.sounds.push_back({ .sound = GameplaySound::PuzzleComplete,
                .source = { .survivesWorldChange = true } });
        }
        previouslySolved = solvedNow;
        if (solvedNow) {
            if (after == After::NoteWin) {
                result.draftSolved = true;
            } else {
                result.puzzleSolved = true;
                presentation.advanceWorldEffects(remainingTime);
                appendLecternSounds();
                return result;
            }
        } else {
            result.stateCommitted = true;
        }
    }
    appendLecternSounds();
    return result;
}

std::optional<MoveDirection> GameplayLoop::pressedVertical(
    const InputFrame& input)
{
    return pressedAxis(
        input.up, input.down, MoveDirection::Up, MoveDirection::Down);
}

std::optional<MoveDirection> GameplayLoop::pressedHorizontal(
    const InputFrame& input)
{
    return pressedAxis(
        input.left,
        input.right,
        MoveDirection::Left,
        MoveDirection::Right);
}

std::optional<MoveDirection> GameplayLoop::heldVertical(
    const InputFrame& input)
{
    return heldAxis(
        input.up, input.down, MoveDirection::Up, MoveDirection::Down);
}

std::optional<MoveDirection> GameplayLoop::heldHorizontal(
    const InputFrame& input)
{
    return heldAxis(
        input.left,
        input.right,
        MoveDirection::Left,
        MoveDirection::Right);
}

} // namespace sokoban
