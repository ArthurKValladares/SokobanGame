#include "engine/ActionScheduler.hpp"

#include "engine/StateDelta.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sokoban {

std::optional<ActionScheduler::Rejection> ActionScheduler::ownershipConflict(
    const ActionPlan& plan, std::size_t causalGroup) const
{
    // The entities a plan writes are the ones it is answerable for. The delta
    // owns that domain interpretation and preserves its canonical kind order.
    const std::vector<EntityId> wanted =
        StateDelta::between(plan.before, plan.after).changedEntityIds();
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
    for (const InFlight& action : inFlight_) {
        if (causalGroup != 0 && action.causalGroup == causalGroup) {
            continue;
        }
        if (changesCollision(plan) || changesCollision(action.plan) ||
            StateDelta::between(action.plan.before, action.plan.after)
                .changesAny(wanted)) {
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

const GameState& ActionScheduler::InFlight::stateAtCurrentProgress() const
{
    if (elapsedSeconds < 0.0f || legs.empty()) {
        return plan.before;
    }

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
    return completedLegs == 0 ? plan.before : legs[completedLegs - 1];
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

std::variant<ActionScheduler::Started, ActionScheduler::Rejection>
ActionScheduler::tryStart(
    const ActionPlan& plan,
    const ActionReservations& reservations,
    std::vector<GameState> legs,
    std::size_t causalGroup,
    ActionDeferral deferral,
    std::vector<plans::TurretShotCue> turretShots,
    std::vector<plans::PlannedAction::PortalCue> portalTransits,
    std::vector<float> legDurationsSeconds,
    std::vector<rules::CrystalChange> crystalChanges,
    std::vector<plans::PlannedAction::PistonCue> pistonChanges,
    std::vector<GridPosition3> pulsedButtons)
{
    // Rounded down deliberately. An action starting part-way through a step
    // gets claims that begin fractionally early, which can only make the check
    // stricter - the opposite mistake would let two actions slip past each
    // other by a fraction of a step.
    // Ownership first, and it is the check that matters. An entity another
    // action is already moving is spoken for, whatever the cells say.
    if (const std::optional<Rejection> owned =
            ownershipConflict(plan, causalGroup)) {
        ++admissionStats_.refusedByOwnership;
        return *owned;
    }

    const int baseStep = currentStep() + std::max(deferral.steps, 0);
    if (const std::optional<ReservationTable::Conflict> conflict =
            reservations_.conflict(reservations, baseStep, causalGroup)) {
        ++admissionStats_.refusedByReservation;
        return Rejection {
            .blockedBy = conflict->heldBy,
            .cell = conflict->cell,
            .step = conflict->step,
        };
    }

    ++admissionStats_.admitted;
    const std::size_t id = nextId_++;
    reservations_.admit(id, reservations, baseStep, causalGroup);
    inFlight_.push_back({
        .id = id,
        .plan = plan,
        .legs = std::move(legs),
        .legDurationsSeconds = std::move(legDurationsSeconds),
        .turretShots = std::move(turretShots),
        .portalTransits = std::move(portalTransits),
        .crystalChanges = std::move(crystalChanges),
        .pistonChanges = std::move(pistonChanges),
        .pulsedButtons = std::move(pulsedButtons),
        .mechanicalDurationSeconds = plan.durationSeconds,
        // Counts up to zero first. The action is admitted and holds its claims
        // from now, so nothing can take the cells out from under it, but it
        // does not run until its cause has finished.
        .elapsedSeconds = -std::max(deferral.seconds, 0.0f),
        .baseStep = baseStep,
        .causalGroup = causalGroup,
    });
    ++stateRevision_;
    return Started { .id = id };
}

std::optional<ActionScheduler::Rejection> ActionScheduler::tryStartAll(
    std::vector<Pending> batch, std::size_t causalGroup)
{
    // Checked in full before anything is admitted, so a refusal late in the
    // batch cannot leave the earlier members running.
    for (const Pending& pending : batch) {
        if (const std::optional<Rejection> owned =
                ownershipConflict(pending.plan, causalGroup)) {
            ++admissionStats_.refusedByOwnership;
            return owned;
        }
        const int baseStep = currentStep() + std::max(pending.deferral.steps, 0);
        if (const std::optional<ReservationTable::Conflict> conflict =
                reservations_.conflict(
                    pending.reservations, baseStep, causalGroup)) {
            ++admissionStats_.refusedByReservation;
            return Rejection {
                .blockedBy = conflict->heldBy,
                .cell = conflict->cell,
                .step = conflict->step,
            };
        }
    }

    for (Pending& pending : batch) {
        const std::variant<Started, Rejection> started = tryStart(
            pending.plan,
            pending.reservations,
            std::move(pending.legs),
            causalGroup,
            pending.deferral,
            std::move(pending.turretShots),
            std::move(pending.portalTransits),
            std::move(pending.legDurationsSeconds),
            std::move(pending.crystalChanges),
            std::move(pending.pistonChanges),
            std::move(pending.pulsedButtons));
        // Unreachable: every member was just checked against the same table,
        // and admitting a member of this group cannot refuse a later one - the
        // group is exempt from itself.
        if (const Rejection* rejection = std::get_if<Rejection>(&started)) {
            return *rejection;
        }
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
    struct Finished {
        std::size_t id = 0;
        float overshoot = 0.0f;
    };
    std::vector<Finished> finished;
    for (const InFlight& action : inFlight_) {
        // A deferred action has not started, so it cannot have finished -
        // including an instantaneous one, whose duration it would otherwise
        // already satisfy while still counting up to its start.
        if (action.elapsedSeconds >= 0.0f &&
            action.elapsedSeconds >= action.plan.durationSeconds) {
            finished.push_back({
                .id = action.id,
                // How far past its end it ran, so the one that finished
                // earliest commits first.
                .overshoot = action.elapsedSeconds - action.plan.durationSeconds,
            });
        }
    }

    // Largest overshoot finished furthest in the past. Ties break on id, which
    // is admission order, so the commit order is reproducible.
    std::ranges::sort(finished, [](const Finished& a, const Finished& b) {
        if (a.overshoot != b.overshoot) {
            return a.overshoot > b.overshoot;
        }
        return a.id < b.id;
    });

    std::vector<InFlight> completed;
    completed.reserve(finished.size());
    for (const Finished& entry : finished) {
        const auto found = std::ranges::find(inFlight_, entry.id, &InFlight::id);
        if (found == inFlight_.end()) {
            continue;
        }
        // Only what this action changed. Anything else in flight has been
        // writing its own entities, and a whole-state assignment would undo it.
        StateDelta::between(found->plan.before, found->plan.after)
            .applyTo(state_);
        reservations_.release(entry.id);
        completed.push_back(std::move(*found));
        inFlight_.erase(found);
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
