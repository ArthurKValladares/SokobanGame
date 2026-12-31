#include "engine/ActionScheduler.hpp"

#include "engine/PresentationTransactionBuilder.hpp"
#include "engine/StateDelta.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <utility>

namespace sokoban {

std::optional<ActionScheduler::Rejection> ActionScheduler::ownershipConflict(
    const ActionPlan& plan, std::size_t causalGroup) const
{
    // A floor breaking can change support and open a sightline. Like switch
    // and gate changes, it invalidates plans made on the old board.
    const auto changesCollision = [](const ActionPlan& candidate) {
        const auto& before = candidate.before;
        const auto& after = candidate.after;
        return !before.activeButtons.empty() || !after.activeButtons.empty() ||
            before.activeLevers != after.activeLevers ||
            before.unlockedGates != after.unlockedGates ||
            before.crumbledFloors != after.crumbledFloors ||
            before.pistons != after.pistons;
    };
    const bool planChangesCollision = changesCollision(plan);
    // The entities a plan writes are the ones it is answerable for.
    const std::vector<EntityId> wanted =
        StateDelta::changedEntityIds(plan.before, plan.after);
    for (const InFlight& action : inFlight_) {
        if (causalGroup != 0 && action.causalGroup == causalGroup && !action.independent) {
            continue;
        }
        if (planChangesCollision || changesCollision(action.plan) ||
            StateDelta::changesAny(action.plan.before, action.plan.after, wanted)) {
            return Rejection {
                .blockedBy = action.id,
                // Deliberately unset. The refusal is about an entity rather
                // than a place, and naming a cell would suggest the cell was
                // the problem.
                .cell = {},
                .step = currentStep(),
            };
        }
    }
    return std::nullopt;
}

void ActionScheduler::reset(GameState state, float stepDurationSeconds)
{
    admissionStats_ = {};
    state_ = std::move(state);
    ++stateRevision_;
    inFlight_.clear();
    reservations_.clear();
    clockSeconds_ = 0.0f;
    stepDurationSeconds_ = std::max(stepDurationSeconds, 0.0001f);
    nextId_ = 1;
}

int ActionScheduler::currentStep() const
{
    return static_cast<int>(
        std::floor(clockSeconds_ / stepDurationSeconds_));
}

void ActionScheduler::setStepDurationSeconds(float seconds)
{
    stepDurationSeconds_ = std::max(seconds, 0.0001f);
}

void ActionScheduler::delayDeferredConsequences(std::size_t sourceActionId, float extraSeconds)
{
    if (!std::isfinite(extraSeconds) || extraSeconds <= 0.0f) return;
    const auto source = std::ranges::find(inFlight_, sourceActionId, &InFlight::id);
    if (source == inFlight_.end() || source->causalGroup == 0) return;
    const auto group = source->causalGroup;
    bool changed = false;
    for (auto& action : inFlight_) {
        if (action.id <= sourceActionId || action.causalGroup != group ||
            action.elapsedSeconds >= 0.0f) continue;
        action.elapsedSeconds -= extraSeconds;
        reservations_.holdUntilCompletion(action.id);
        changed = true;
    }
    if (changed) ++stateRevision_;
}

float ActionScheduler::endAfterLegs(std::size_t actionId, std::size_t legs)
{
    InFlight* action = find(actionId);
    if (!action || legs == 0 || legs >= action->legs.size()) return 0.0f;
    const float mechanical = action->legBoundarySeconds(legs);
    // Platforms can make a leg end later for the eye than for the rules.
    const float seconds = legs <= action->presentationLegEnds.size()
        ? action->presentationLegEnds[legs - 1] : mechanical;
    action->legs.resize(legs);
    if (action->legDurationsSeconds.size() > legs) action->legDurationsSeconds.resize(legs);
    if (action->presentationLegEnds.size() > legs) action->presentationLegEnds.resize(legs);
    action->plan.after = action->legs.back();
    action->mechanicalDurationSeconds = mechanical;
    action->plan.durationSeconds = seconds;
    endTimelineAt(action->plan.presentation, seconds);
    const auto ofLaterLeg = [&](const auto& cue) { return cue.legIndex >= legs; };
    std::erase_if(action->turretShots, ofLaterLeg);
    std::erase_if(action->portalTransits, ofLaterLeg);
    std::erase_if(action->pistonChanges, ofLaterLeg);
    std::erase_if(action->lightMoves, ofLaterLeg);
    // What happens as the last leg ends is still part of it.
    const auto later = [&](const auto& cue) { return cue.triggerSeconds > seconds + timelineEpsilon; };
    std::erase_if(action->soundCues, later);
    std::erase_if(action->feedbackCues, later);
    ++stateRevision_;
    return seconds;
}

std::vector<ActionPlan> ActionScheduler::dropConsequences(std::size_t actionId)
{
    std::vector<ActionPlan> dropped;
    const InFlight* source = find(actionId);
    if (!source || source->causalGroup == 0) return dropped;
    const std::size_t group = source->causalGroup;
    for (InFlight& action : inFlight_) {
        if (action.id <= actionId || action.causalGroup != group || action.elapsedSeconds >= 0.0f) continue;
        reservations_.release(action.id);
        dropped.push_back(std::move(action.plan));
        action.id = 0;
    }
    if (dropped.empty()) return dropped;
    std::erase_if(inFlight_, [](const InFlight& action) { return action.id == 0; });
    ++stateRevision_;
    return dropped;
}

const GameState& ActionScheduler::InFlight::stateAtCurrentProgress() const
{
    const std::size_t done = completedLegs();
    return done == 0 ? plan.before : legs[done - 1];
}

std::size_t ActionScheduler::InFlight::completedLegs() const
{
    if (elapsedSeconds < 0.0f || legs.empty()) return 0;

    std::size_t completedLegs = 0;
    if (mechanicalDurationSeconds <= 0.0f ||
        elapsedSeconds >= mechanicalDurationSeconds) {
        completedLegs = legs.size();
    } else if (legDurationsSeconds.size() == legs.size()) {
        float boundary = 0.0f;
        for (float duration : legDurationsSeconds) {
            boundary += duration;
            if (elapsedSeconds < boundary) break;
            ++completedLegs;
        }
    } else {
        const float legDuration = mechanicalDurationSeconds /
            static_cast<float>(legs.size());
        completedLegs = std::min(
            static_cast<std::size_t>(
                std::floor(elapsedSeconds / legDuration)),
            legs.size());
    }
    return completedLegs;
}

float ActionScheduler::InFlight::legBoundarySeconds(std::size_t completedLegs) const
{
    if (completedLegs == 0) return 0.0f;
    if (legs.empty() || completedLegs >= legs.size()) {
        return mechanicalDurationSeconds;
    }
    if (legDurationsSeconds.size() == legs.size()) {
        float boundary = 0.0f;
        for (std::size_t index = 0; index < completedLegs; ++index) {
            boundary += legDurationsSeconds[index];
        }
        return boundary;
    }
    return mechanicalDurationSeconds * static_cast<float>(completedLegs) /
        static_cast<float>(legs.size());
}

GameState ActionScheduler::stateAtCurrentProgress() const
{
    return stateAtCurrentProgressView();
}

const GameState& ActionScheduler::stateAtCurrentProgressView() const
{
    if (inFlight_.empty()) {
        return state_;
    }
    bool changed = progressRevision_ != stateRevision_ ||
        progressSources_.size() != inFlight_.size();
    for (std::size_t index = 0; !changed && index < inFlight_.size(); ++index) {
        changed = progressSources_[index] !=
            &inFlight_[index].stateAtCurrentProgress();
    }
    if (changed) {
        progressState_ = state_;
        progressSources_.clear();
        for (const InFlight& action : inFlight_) {
            const GameState& source = action.stateAtCurrentProgress();
            StateDelta::between(action.plan.before, source).applyTo(progressState_);
            progressSources_.push_back(&source);
        }
        progressRevision_ = stateRevision_;
        ++progressGeneration_;
    }
    return progressState_;
}

const GameState& ActionScheduler::projectedStateView() const
{
    if (inFlight_.empty()) {
        return state_;
    }
    if (projectedRevision_ != stateRevision_) {
        projectedState_ = state_;
        for (const InFlight& action : inFlight_) {
            StateDelta::between(action.plan.before, action.plan.after)
                .applyTo(projectedState_);
        }
        projectedRevision_ = stateRevision_;
    }
    return projectedState_;
}

const ActionScheduler::InFlight* ActionScheduler::oldest() const
{
    return inFlight_.empty() ? nullptr : &inFlight_.front();
}

ActionScheduler::InFlight* ActionScheduler::find(std::size_t id)
{
    const auto found = std::ranges::find(inFlight_, id, &InFlight::id);
    return found == inFlight_.end() ? nullptr : &*found;
}

int ActionScheduler::baseStep(const Pending& pending) const
{
    // The current step is rounded down deliberately. An action starting
    // part-way through a step gets claims that begin fractionally early, which
    // can only make the check stricter - the opposite mistake would let two
    // actions slip past each other by a fraction of a step.
    return currentStep() + std::max(pending.deferral.steps, 0);
}

std::optional<ActionScheduler::Rejection> ActionScheduler::refusal(
    const Pending& pending, std::size_t causalGroup)
{
    if (pending.independent) causalGroup = 0;
    // Ownership first, and it is the check that matters. An entity another
    // action is already moving is spoken for, whatever the cells say.
    if (const std::optional<Rejection> owned =
            ownershipConflict(pending.plan, causalGroup)) {
        ++admissionStats_.refusedByOwnership;
        return owned;
    }
    if (const std::optional<ReservationTable::Conflict> conflict =
            reservations_.conflict(pending.reservations, baseStep(pending), causalGroup)) {
        ++admissionStats_.refusedByReservation;
        return Rejection {
            .blockedBy = conflict->heldBy,
            .cell = conflict->cell,
            .step = conflict->step,
        };
    }
    return std::nullopt;
}

std::size_t ActionScheduler::admit(Pending pending, std::size_t causalGroup)
{
    ++admissionStats_.admitted;
    ++stateRevision_;
    const std::size_t id = nextId_++;
    const int base = baseStep(pending);
    const float durationSeconds = pending.plan.durationSeconds;
    reservations_.admit(id, std::move(pending.reservations), base,
        pending.independent ? 0 : causalGroup);
    inFlight_.push_back({
        .id = id,
        .plan = std::move(pending.plan),
        .legs = std::move(pending.legs),
        .legDurationsSeconds = std::move(pending.legDurationsSeconds),
        .turretShots = std::move(pending.turretShots),
        .portalTransits = std::move(pending.portalTransits),
        .crystalChanges = std::move(pending.crystalChanges),
        .pistonChanges = std::move(pending.pistonChanges),
        .lightMoves = std::move(pending.lightMoves),
        .pulsedButtons = std::move(pending.pulsedButtons),
        .mechanicalDurationSeconds = durationSeconds,
        // Counts up to zero first. The action is admitted and holds its claims
        // from now, so nothing can take the cells out from under it, but it
        // does not run until its cause has finished.
        .elapsedSeconds = -std::max(pending.deferral.seconds, 0.0f),
        .baseStep = base,
        .causalGroup = causalGroup,
        .independent = pending.independent,
    });
    return id;
}

std::variant<ActionScheduler::Started, ActionScheduler::Rejection>
ActionScheduler::tryStart(Pending pending, std::size_t causalGroup)
{
    if (const std::optional<Rejection> refused = refusal(pending, causalGroup)) {
        return *refused;
    }
    return Started { .id = admit(std::move(pending), causalGroup) };
}

std::optional<ActionScheduler::Rejection> ActionScheduler::tryStartAll(
    std::vector<Pending> batch, std::size_t causalGroup)
{
    // Checked in full before anything is admitted, so a refusal late in the
    // batch cannot leave the earlier members running. Admitting one member
    // cannot refuse a later one: the group is exempt from itself.
    for (const Pending& pending : batch) {
        if (const std::optional<Rejection> refused = refusal(pending, causalGroup)) {
            return refused;
        }
    }
    for (Pending& pending : batch) {
        admit(std::move(pending), causalGroup);
    }
    return std::nullopt;
}

void ActionScheduler::advanceClock(float deltaSeconds)
{
    if (inFlight_.empty()) {
        return;
    }
    const float step = std::max(deltaSeconds, 0.0f);
    clockSeconds_ += step;
    // Deliberately not clamped to the duration. How far an action ran past its
    // end is what orders the commits below, and clamping would erase it.
    // Readers that want a sampling time clamp on the way out.
    for (InFlight& action : inFlight_) {
        action.elapsedSeconds += step;
    }
}

std::vector<ActionScheduler::InFlight> ActionScheduler::commitFinished()
{
    if (std::ranges::none_of(inFlight_, &InFlight::finished)) {
        return {};
    }
    // The rest stay where they are, in admission order.
    const auto firstFinished = std::stable_partition(inFlight_.begin(), inFlight_.end(),
        [](const InFlight& action) { return !action.finished(); });
    std::vector<InFlight> completed(
        std::make_move_iterator(firstFinished), std::make_move_iterator(inFlight_.end()));
    inFlight_.erase(firstFinished, inFlight_.end());

    // How far past its end each ran, so the one that finished earliest commits
    // first. Ties keep admission order, so the commit order is reproducible.
    std::ranges::stable_sort(completed, std::ranges::greater {}, [](const InFlight& action) {
        return action.elapsedSeconds - action.plan.durationSeconds;
    });
    for (const InFlight& action : completed) {
        // Only what this action changed. Anything else in flight has been
        // writing its own entities, and a whole-state assignment would undo it.
        StateDelta::between(action.plan.before, action.plan.after).applyTo(state_);
        reservations_.release(action.id);
        ++stateRevision_;
    }
    return completed;
}

std::vector<ActionScheduler::InFlight> ActionScheduler::advance(
    float deltaSeconds)
{
    advanceClock(deltaSeconds);
    return commitFinished();
}

} // namespace sokoban
