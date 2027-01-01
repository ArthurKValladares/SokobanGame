#include "engine/GameplayPresentation.hpp"

#include "engine/ActionFeedbackConfig.hpp"
#include "engine/EntityPose.hpp"
#include "engine/Lookup.hpp"
#include "engine/MotionTracks.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/RobotVisuals.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/AnimationConfig.hpp"
#include "engine/render/CameraConfig.hpp"
#include "engine/render/SongAreaConfig.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

// The visuals of the units and platforms: matching them to the game state, and
// moving, turning and animating them along the actions in flight.
namespace sokoban {
namespace {

using EntityVisual = GameplayPresentation::EntityVisual;
using AnimatedActorVisual = GameplayPresentation::AnimatedActorVisual;

const EntityVisual& motionOf(const EntityVisual& visual) { return visual; }
const EntityVisual& motionOf(const AnimatedActorVisual& visual) { return visual.motion; }
EntityVisual& motionOf(EntityVisual& visual) { return visual; }
EntityVisual& motionOf(AnimatedActorVisual& visual) { return visual.motion; }

template <typename Visual>
const Visual* findVisual(const std::vector<Visual>& visuals, EntityTarget target, std::size_t expected = 0)
{
    if (expected < visuals.size() && motionOf(visuals[expected]).target == target) return &visuals[expected];
    const auto found = std::ranges::find_if(visuals,
        [&](const Visual& visual) { return motionOf(visual).target == target; });
    return found == visuals.end() ? nullptr : &*found;
}

// Gives every unit of the state its visual, in the state's order. A unit keeps
// the one it had; `create(unit)` makes one for a unit that is new.
template <typename Visual, rules::Unit T, typename Create>
void matchVisuals(std::vector<Visual>& visuals, const std::vector<T>& units, Create create)
{
    bool matches = visuals.size() == units.size();
    for (std::size_t index = 0; matches && index < units.size(); ++index) {
        matches = motionOf(visuals[index]).target == rules::targetAt(units, index);
    }
    if (matches) return;
    std::vector<Visual> old = std::exchange(visuals, {});
    visuals.reserve(units.size());
    for (std::size_t index = 0; index < units.size(); ++index) {
        const EntityTarget target = rules::targetAt(units, index);
        auto* kept = const_cast<Visual*>(findVisual(old, target, index));
        visuals.push_back(kept ? std::move(*kept) : create(units[index]));
        motionOf(visuals.back()).target = target;
    }
}

// How far a robot has driven at `sourceTime` of an action, backwards being
// negative, in the time its drive clip takes for that distance.
float robotSignedTravel(
    const GameplaySession::Action& action, EntityTarget target, float sourceTime)
{
    // Undo retains the original forward timeline but swaps the state endpoints.
    const auto* robot = rules::findUnit(
        (action.reversed ? action.after : action.before).movables, target.id);
    const auto direction = robot ? rules::robotDirection(*robot) : std::nullopt;
    if (!direction) return 0.0f;
    Vec2 heading = toVec2(rules::directionOffset(*direction));
    // Its tracks in the order they start, and in their own order where two
    // start together. This is sampled every frame of the action and a robot
    // has few, so each is looked for rather than all of them sorted.
    const auto trackAfter = [&](const ActionMotionTrack* last) {
        const ActionMotionTrack* next = nullptr;
        for (const auto& track : action.presentation.motions) {
            if (track.target != target || track.teleport) continue;
            if (last && (track.startSeconds < last->startSeconds ||
                    (track.startSeconds == last->startSeconds && &track <= last))) continue;
            if (!next || track.startSeconds < next->startSeconds) next = &track;
        }
        return next;
    };
    const ActionMotionTrack* previous = nullptr;
    float previousSign = 1.0f;
    float travel = 0.0f;
    for (const auto* track = trackAfter(nullptr); track; track = trackAfter(track)) {
        const Vec3 delta = track->to - track->from;
        const float horizontal = std::abs(delta.x) + std::abs(delta.y);
        if (horizontal > trackEpsilon && track->durationSeconds > 0.0f) {
            // Portal segments omit the jump between their mouths. Rotate the
            // local drive axis with the outgoing segment, retaining whether
            // the robot entered forwards or was shoved backwards.
            if (previous && length(track->from - previous->to) > 0.001f) {
                heading = { delta.x / horizontal * previousSign, delta.y / horizontal * previousSign };
            }
            const float sign = dot(xy(delta), heading) < -trackEpsilon ? -1.0f : 1.0f;
            const Vec3 sample = interpolateGridMotion(track->from, track->to,
                std::clamp(sourceTime - track->startSeconds, 0.0f, track->durationSeconds),
                track->durationSeconds / gridDistance(track->from, track->to));
            travel += sign * (std::abs(sample.x - track->from.x) + std::abs(sample.y - track->from.y));
            previousSign = sign;
        }
        previous = track;
    }
    return travel * config::robotDriveClipSecondsPerTile;
}

// The way a unit faces after its tracks jumped it somewhere else, if they do:
// along the stretch it is on. Continuous paths keep their group's facing.
std::optional<MoveDirection> facingAfterJump(
    const ActionPresentationTimeline& timeline, const ActionMotionTrack& shown)
{
    const ActionMotionTrack* previous = nullptr;
    bool jumped = false;
    for (const auto& track : timeline.motions) {
        if (track.target != shown.target) continue;
        jumped = jumped || (previous && length(track.from - previous->to) > 0.001f);
        previous = &track;
    }
    if (!jumped) return std::nullopt;
    const Vec3 delta = shown.to - shown.from;
    if (std::abs(delta.x) > 0.001f) return delta.x > 0 ? MoveDirection::Right : MoveDirection::Left;
    if (std::abs(delta.y) > 0.001f) return delta.y > 0 ? MoveDirection::Down : MoveDirection::Up;
    return std::nullopt;
}

uint32_t turned(uint32_t quarterTurns, int by)
{
    return static_cast<uint32_t>(((static_cast<int>(quarterTurns) + by) % 4 + 4) % 4);
}

} // namespace

GameplayPresentation::GameplayPresentation()
    : cameraPitch_ { config::cameraPitchDegrees, config::cameraPitchDegrees, config::cameraPitchDegrees }
    , cameraYaw_ { config::cameraYawDegrees, config::cameraYawDegrees, config::cameraYawDegrees }
{
}

void GameplayPresentation::CameraAngle::moveTo(
    float newTarget, float dt, float transitionSeconds, bool wraps)
{
    const auto turn = [wraps](float from, float to) {
        return wraps ? std::remainder(to - from, 360.0f) : to - from;
    };
    if (std::abs(turn(target, newTarget)) > 0.0001f) {
        start = degrees;
        target = newTarget;
        elapsedSeconds = 0.0f;
    }
    if (transitionSeconds <= 0.0f) {
        degrees = target;
        elapsedSeconds = 0.0f;
        return;
    }
    elapsedSeconds = std::min(elapsedSeconds + std::max(dt, 0.0f), transitionSeconds);
    degrees = start + turn(start, target) * smoothstep(elapsedSeconds / transitionSeconds);
    if (wraps) degrees = std::remainder(degrees, 360.0f);
}

void GameplayPresentation::updateCameraPitch(float targetDegrees, float dt, float transitionSeconds)
{
    cameraPitch_.moveTo(std::clamp(targetDegrees, 0.0f, CameraAngles::maximumPitchDegrees),
        dt, transitionSeconds, false);
}

void GameplayPresentation::updateCameraYaw(float targetDegrees, float dt, float transitionSeconds)
{
    cameraYaw_.moveTo(std::remainder(targetDegrees, 360.0f), dt, transitionSeconds, true);
}

void GameplayPresentation::AnimatedActorVisual::show(
    AnimationUse use, float timeSeconds, std::optional<AnimationUse> fallback, bool loops)
{
    setClipTimeFor(animationUse, clipTimeSeconds);
    animationUse = use;
    setClipTimeFor(use, timeSeconds);
    animationFallbackUse = fallback;
    animationLoops = loops;
}

void GameplayPresentation::AnimatedActorVisual::rest(AnimationUse use)
{
    setClipTimeFor(animationUse, clipTimeSeconds);
    show(use, clipTimeFor(use));
    clipPlaybackRate = 1.0f;
    animationCrossfades = true;
}

// ---------------------------------------------------------- Finding a visual

const GameplayPresentation::PlayerVisual* GameplayPresentation::heroVisual(
    EntityId id, std::size_t expected) const
{
    return findVisual(players_, { EntityKind::Player, id }, expected);
}

const GameplayPresentation::EnemyVisual* GameplayPresentation::enemyVisual(
    EntityId id, std::size_t expected) const
{
    return findVisual(enemies_, { EntityKind::Enemy, id }, expected);
}

const GameplayPresentation::EntityVisual* GameplayPresentation::visualOf(
    EntityTarget target, std::size_t expected) const
{
    const auto motionIn = [&](const auto& visuals) -> const EntityVisual* {
        const auto* visual = findVisual(visuals, target, expected);
        return visual ? &motionOf(*visual) : nullptr;
    };
    switch (target.kind) {
    case EntityKind::Player: return motionIn(players_);
    case EntityKind::Movable: return motionIn(movables_);
    case EntityKind::Enemy: return motionIn(enemies_);
    case EntityKind::Elevator: return motionIn(elevators_);
    case EntityKind::Minecart: return motionIn(minecarts_);
    default: return nullptr;
    }
}

GameplayPresentation::PlayerVisual* GameplayPresentation::hero(EntityId id)
{
    return const_cast<PlayerVisual*>(std::as_const(*this).heroVisual(id));
}

GameplayPresentation::EnemyVisual* GameplayPresentation::enemy(EntityId id)
{
    return const_cast<EnemyVisual*>(std::as_const(*this).enemyVisual(id));
}

GameplayPresentation::EntityVisual* GameplayPresentation::motion(EntityTarget target)
{
    return const_cast<EntityVisual*>(std::as_const(*this).visualOf(target));
}

GameplayPresentation::AnimatedActorVisual* GameplayPresentation::actor(EntityTarget target)
{
    if (target.kind == EntityKind::Player) return hero(target.id);
    if (target.kind == EntityKind::Enemy) return enemy(target.id);
    return nullptr;
}

// ------------------------------------------------- Following the game state

void GameplayPresentation::resetEntities(const GameState& state)
{
    reverseSourceStartSeconds_ = 0.0f;
    players_.clear();
    movables_.clear();
    enemies_.clear();
    elevators_.clear();
    minecarts_.clear();
    controls_.clear();
    turretRecoils_.clear();
    stepBumps_.clear();
    stepRefusals_.clear();
    stepBumpArmed_.clear();
    pendingBlockedSteps_.clear();
    floorBreaks_.clear();
    playedSong_ = {};
    leavingSong_ = {};
    clearWaterRipples();
    clearRockScratches();
    syncToGameState(state);
}

void GameplayPresentation::syncToGameState(const GameState& state)
{
    const bool newBoard = players_.empty();
    matchVisuals(players_, state.players, [&](const GameState::Player& player) {
        // A copy that a mirror makes faces the way the first hero does.
        PlayerVisual visual;
        visual.facingQuarterTurns = player.facing ? rules::facingQuarterTurns(*player.facing)
            : newBoard || players_.empty() ? player.quarterTurns % 4
            : players_.front().facingQuarterTurns;
        return visual;
    });
    matchVisuals(movables_, state.movables, [](const auto&) { return EntityVisual {}; });
    matchVisuals(enemies_, state.enemies, [](const GameState::Enemy& enemy) {
        EnemyVisual visual;
        visual.rotatorYawOffsetRadians = static_cast<float>(enemy.quarterTurns) * (pi * 0.5f);
        return visual;
    });
    const auto settle = [&](auto& visuals, const auto& units) {
        for (std::size_t index = 0; index < units.size(); ++index) {
            EntityVisual& motion = motionOf(visuals[index]);
            motion.activatedTurn = {};
            motion.settleAt(restPosition(state, units[index]));
        }
    };
    settle(players_, state.players);
    settle(movables_, state.movables);
    settle(enemies_, state.enemies);
    for (std::size_t index = 0; index < players_.size(); ++index) {
        players_[index].rest(restAnimation(state.players[index]));
    }
    for (EnemyVisual& visual : enemies_) visual.rest(AnimationUse::EnemyIdle);

    const auto settlePlatforms = [](std::vector<EntityVisual>& visuals, EntityKind kind, const auto& platforms) {
        visuals.resize(platforms.size());
        for (std::size_t index = 0; index < platforms.size(); ++index) {
            visuals[index].target = { kind, resolvedEntityId(kind, invalidEntityId, index) };
            visuals[index].settleAt(toVec3(platforms[index].cell));
        }
    };
    settlePlatforms(elevators_, EntityKind::Elevator, state.elevators);
    settlePlatforms(minecarts_, EntityKind::Minecart, state.minecarts);
    // Every hero was just put at rest. One in the middle of a shove is not.
    applyStepBumpAnimations();
}

float GameplayPresentation::EntityVisual::Overturned::risen() const
{
    return smoothstep(std::clamp((elapsedSeconds - config::overturnedHoldSeconds) /
        config::overturnedRiseSeconds, 0.0f, 1.0f));
}

void GameplayPresentation::overturn(std::span<const ActionOverturnTrack> tracks)
{
    for (const ActionOverturnTrack& track : tracks) {
        if (EntityVisual* visual = motion(track.target)) {
            visual->overturned = EntityVisual::Overturned { .axes = track.axes };
        }
    }
}

void GameplayPresentation::EntityVisual::settleAt(Vec3 position)
{
    renderPosition = position;
    animationStart = position;
    animationEnd = position;
    animationElapsed = 0.0f;
    animationDuration = 0.0f;
    animationSecondsPerTile = 0.0f;
    arcHeight = 0.0f;
    moving = false;
}

// -------------------------------------------------------------------- Clocks

void GameplayPresentation::advanceClocks(float dt, bool reversed)
{
    const float forward = std::max(dt, 0.0f);
    worldAnimationTimeSeconds_ += static_cast<double>(reversed ? -dt : dt);
    animationTransitionTimeSeconds_ += static_cast<double>(forward);
    const auto advanceClip = [dt](AnimatedActorVisual& actor) {
        actor.setClipTimeFor(actor.animationUse, actor.clipTimeSeconds + dt * actor.clipPlaybackRate);
    };
    std::ranges::for_each(players_, advanceClip);
    std::ranges::for_each(enemies_, advanceClip);
    for (TurretRecoil& recoil : turretRecoils_) recoil.ageSeconds += forward;
    std::erase_if(turretRecoils_, [](const TurretRecoil& recoil) {
        return recoil.ageSeconds >= config::turretRecoilDurationSeconds;
    });
    for (StepBump& bump : stepBumps_) bump.ageSeconds += forward;
    // A shove that has run its time has just been stood down, and is over.
    applyStepBumpAnimations();
    std::erase_if(stepBumps_, [](const StepBump& bump) {
        return bump.ageSeconds >= config::actionFeedbackBumpSeconds;
    });
    for (StepRefusal& refusal : stepRefusals_) refusal.ageSeconds += forward;
    std::erase_if(stepRefusals_, [](const StepRefusal& refusal) {
        return refusal.ageSeconds >= config::actionFeedbackRefusedSeconds;
    });
}

void GameplayPresentation::followPlayedHero(EntityId controller, float dt)
{
    if (playedSong_.controller != controller) {
        const SongFade returning = leavingSong_.controller == controller ? leavingSong_ : SongFade { controller };
        const bool first = playedSong_.controller == invalidEntityId;
        leavingSong_ = std::exchange(playedSong_, returning);
        if (first) playedSong_.strength = 1.0f;
    }
    const float step = std::max(dt, 0.0f) / config::songFadeSeconds;
    playedSong_.strength = std::min(playedSong_.strength + step, 1.0f);
    leavingSong_.strength = std::max(leavingSong_.strength - step, 0.0f);
}

float GameplayPresentation::songStrength(EntityId controller, EntityId played) const
{
    if (playedSong_.controller == invalidEntityId) return controller == played ? 1.0f : 0.0f;
    return controller == playedSong_.controller ? playedSong_.strength
        : controller == leavingSong_.controller ? leavingSong_.strength : 0.0f;
}

void GameplayPresentation::advanceAnimations(float dt, const GameState& state)
{
    const auto getUp = [&](EntityVisual& visual) {
        auto& overturned = visual.overturned;
        if (!overturned || overturned->rewinds) return;
        overturned->elapsedSeconds += dt * (overturned->hurries ? config::overturnedHurry : 1.0f);
        if (overturned->risen() >= 1.0f) overturned.reset();
    };
    const float settled = std::max(dt, 0.0f) / std::max(config::witchSwapSettleSeconds, 0.001f);
    const auto advance = [&](EntityVisual& visual) {
        getUp(visual);
        visual.ether = std::max(visual.ether - settled, 0.0f);
    };
    for (PlayerVisual& player : players_) advance(player.motion);
    for (EnemyVisual& enemy : enemies_) advance(enemy.motion);
    for (EntityVisual& movable : movables_) advance(movable);
    const float blend = config::enemyFacingSlerpSeconds <= 0.0f
        ? 1.0f
        : 1.0f - std::exp(-4.0f * std::max(dt, 0.0f) / config::enemyFacingSlerpSeconds);
    for (std::size_t index = 0; index < std::min(enemies_.size(), state.enemies.size()); ++index) {
        if (!rules::isLive(state.enemies[index])) continue;
        EnemyVisual& enemy = enemies_[index];
        const std::optional<Vec2> gaze = enemyGaze(enemy, state);
        if (!gaze || std::abs(gaze->x) + std::abs(gaze->y) <= 0.0001f) continue;
        // A rotator plate's turn holds until the next action begins (see
        // turnEnemies); otherwise the enemy faces the hero squarely.
        const Quat target = quatFromAxisAngle({ 0.0f, 0.0f, 1.0f },
            std::atan2(-gaze->x, gaze->y) + enemy.rotatorYawOffsetRadians);
        enemy.orientation = slerp(enemy.orientation, target, blend);
    }
}

std::optional<Vec2> GameplayPresentation::enemyGaze(EnemyVisual& enemy, const GameState& state) const
{
    const Vec2 from = xy(enemy.motion.renderPosition);
    if (enemy.foe) {
        const EntityId id = enemy.foe->id;
        const auto* other = rules::findUnit(state.enemies, id);
        const auto* turret = rules::findUnit(state.movables, id);
        const EntityVisual* visual = visualOf(*enemy.foe);
        if (visual && ((other && rules::isLive(*other)) || (turret && rules::isLive(*turret)))) {
            return xy(visual->renderPosition) - from;
        }
        enemy.foe.reset();
    }
    std::optional<Vec2> nearest;
    for (std::size_t hero = 0; hero < std::min(players_.size(), state.players.size()); ++hero) {
        if (state.players[hero].dead) continue;
        const Vec2 offset = xy(players_[hero].motion.renderPosition) - from;
        if (!nearest || lengthSquared(offset) < lengthSquared(*nearest)) nearest = offset;
    }
    return nearest;
}

float GameplayPresentation::conveyorBeltScrollOffset(float stepDurationSeconds) const
{
    if (stepDurationSeconds <= 0.0f) return 0.0f;
    // Taken from the unwrapped clock, so the belt neither loses precision in a
    // long session nor jumps when the float clock wraps.
    return static_cast<float>(std::fmod(
        worldAnimationTimeSeconds_ / static_cast<double>(stepDurationSeconds), 1.0));
}

float GameplayPresentation::wrappedClockSeconds(double clockSeconds)
{
    return static_cast<float>(std::fmod(clockSeconds, clockWrapSeconds));
}

// -------------------------------------------------------- Starting an action

void GameplayPresentation::beginAction(
    const GameplaySession::Action& action, const GameState& worldState, float elapsedSeconds)
{
    scheduleFloorBreaks(action, elapsedSeconds);
    // Structural sync - creating visuals for players a mirror just made, and
    // dropping ones undo removed - comes from the world, not from this action's
    // snapshot of it. The two are the same value today, because state does not
    // advance until an action completes; they stop being the same the moment a
    // second action is in flight, and then rebuilding from one action's `before`
    // would snap the other action's entities back to where they started.
    syncToGameState(worldState);
    reverseSourceStartSeconds_ = action.reversed ? action.presentation.durationSeconds : 0.0f;
    releaseShoves(action);
    for (PlayerVisual& player : players_) {
        auto& overturned = player.motion.overturned;
        if (!overturned) continue;
        // Light that takes the hero along is no step.
        const auto* track = findIn(action.presentation.motions, player.motion.target, &ActionMotionTrack::target);
        overturned->hurries |= action.facingDirection && track && !track->teleport;
    }
    if (action.reversed) clearOverturned();
    startRobotTreads(action, worldState);
    faceHeroes(action);
    turnEnemies(action);
}

// Ends the shoving of the heroes an action has something for.
void GameplayPresentation::releaseShoves(const GameplaySession::Action& action)
{
    if (action.reversed) {
        // Rewinding takes back whatever the hero was about to show, and the
        // way it turned to shove with it.
        while (!stepBumps_.empty()) endStepBump(stepBumps_.back().playerId);
        for (PlayerVisual& player : players_) player.shovedToward.reset();
        stepBumpArmed_.clear();
        pendingBlockedSteps_.clear();
        stepRefusals_.clear();
        return;
    }
    const auto& heroes = action.before.players;
    for (std::size_t index = 0; index < heroes.size(); ++index) {
        const EntityTarget target = rules::targetAt(heroes, index);
        const bool moves = contains(action.presentation.motions, target, &ActionMotionTrack::target);
        const auto* animation = findIn(action.presentation.animations, target, &ActionAnimationTrack::target);
        // The action has the hero now, and its own animation with it.
        if (moves || animation) endStepBump(target.id);
        // And its facing: a hero the action moves, changes in any way or gives
        // something to do no longer stands turned to what it last shoved at.
        // One that only stands by goes on looking at it, and an action keeps
        // every hero standing with a track of its own, so that is not what
        // tells them apart.
        const bool acts = animation && std::ranges::any_of(animation->segments, [](const auto& segment) {
            return segment.use != AnimationUse::PlayerIdle && segment.use != AnimationUse::PlayerDeadIdle;
        });
        const auto* after = rules::findUnit(action.after.players, target.id, index);
        PlayerVisual* visual = hero(target.id);
        if (visual && (moves || acts || !after || *after != heroes[index])) visual->shovedToward.reset();
        if (!moves) continue;
        // What it does now is no failure, so the red of the last one goes.
        if (auto* refusal = findIn(stepRefusals_, target.id, &StepRefusal::playerId)) {
            refusal->ageSeconds = std::max(refusal->ageSeconds,
                config::actionFeedbackRefusedSeconds * StepRefusal::fadeStart);
        }
        // A hero that goes somewhere may bump into what stops it next, and is
        // no longer about to bump into what stopped it last.
        if (!contains(stepBumpArmed_, target.id)) stepBumpArmed_.push_back(target.id);
        std::erase_if(pendingBlockedSteps_, [&](const auto& report) {
            return report.player != invalidEntityId ? report.player == target.id
                : report.controller == rules::playerControllerId(action.before, index);
        });
    }
}

void GameplayPresentation::startRobotTreads(
    const GameplaySession::Action& action, const GameState& worldState)
{
    const auto* key = action.presentation.motions.data();
    for (std::size_t index = 0; index < movables_.size(); ++index) {
        EntityVisual& visual = movables_[index];
        if (!tileTypeIsRobot(worldState.movables[index].type) ||
            !contains(action.presentation.motions, visual.target, &ActionMotionTrack::target)) {
            continue;
        }
        // An allocator may reuse storage from an already completed action.
        std::erase_if(visual.robotDriveSamples, [&](const auto& sample) { return sample.timeline == key; });
        visual.robotDriveSamples.push_back({ key,
            robotSignedTravel(action, visual.target, reverseSourceStartSeconds_), false });
    }
}

// Turns the heroes the way they act. Only the control groups that take part
// turn: authored heroes have distinct controller ids, while mirror copies
// inherit their source's id. That keeps a blocked mirror copy visually tied to
// the copy that moved without rotating unrelated, inactive heroes.
void GameplayPresentation::faceHeroes(const GameplaySession::Action& action)
{
    const auto& heroes = action.before.players;
    const auto afterOf = [&](std::size_t index) {
        return rules::findUnit(action.after.players, rules::idAt(heroes, index), index);
    };
    std::vector<EntityId> actingControllers;
    if (action.facingDirection) {
        const auto platforms = platformMoves(action.before, action.after, 0.0f, nullptr);
        for (std::size_t index = 0; index < heroes.size(); ++index) {
            const auto* after = afterOf(index);
            if (!after) continue;
            const auto* track = findIn(action.presentation.animations,
                rules::targetAt(heroes, index), &ActionAnimationTrack::target);
            // A hero only carried by a platform did not walk anywhere.
            const bool acts = heroes[index].cell == after->cell
                ? track && contains(track->segments, AnimationUse::PlayerPush, &ActionAnimationSegment::use)
                : rideOf(platforms, heroes[index].cell, after->cell) == nullptr;
            if (acts) actingControllers.push_back(rules::playerControllerId(action.before, index));
        }
    }
    for (std::size_t index = 0; index < heroes.size(); ++index) {
        const auto& before = heroes[index];
        const auto* after = afterOf(index);
        PlayerVisual* visual = hero(rules::idAt(heroes, index));
        if (!visual) continue;
        // Every hero of a controller that acts faces the way it acts, the ones
        // that stay where they are too. An engineer turns only by walking.
        const bool stays = !after || after->cell == before.cell;
        if (contains(actingControllers, rules::playerControllerId(action.before, index)) &&
            !(before.character == CharacterType::Engineer && stays)) {
            visual->facingQuarterTurns = rules::facingQuarterTurns(*action.facingDirection);
            visual->shovedToward.reset();
        }
        if (!after) continue;
        // Heroes a rotator turns face their new direction from the start of
        // the action; the frame builder unwinds the turn until the action
        // completes, so the hero is seen turning rather than snapping.
        if (after->quarterTurns != before.quarterTurns) {
            visual->facingQuarterTurns = turned(visual->facingQuarterTurns,
                static_cast<int>(after->quarterTurns) - static_cast<int>(before.quarterTurns));
        }
        if ((after->facing || before.facing) && *after != before) {
            visual->facingQuarterTurns = rules::facingQuarterTurns(rules::playerFacing(*after));
        }
    }
}

// Enemies are turned by rotators only until the board next changes: any new
// action releases every held turn, so they go back to facing the nearest hero.
// A forward action that turns an enemy then holds its new turn. Undo never
// adds one; it just lets the enemy face the hero again.
void GameplayPresentation::turnEnemies(const GameplaySession::Action& action)
{
    for (EnemyVisual& enemy : enemies_) {
        enemy.rotatorYawOffsetRadians = 0.0f;
        if (action.reversed) enemy.foe.reset();
    }
    if (action.reversed) return;
    rules::forEachPair(action.before.enemies, action.after.enemies,
        [&](std::size_t index, const auto& before, const auto& after) {
            const EntityId id = rules::idAt(action.before.enemies, index);
            if (const auto foe = rules::foeKilledBeside(action.before, action.after, id)) {
                if (EnemyVisual* fighter = enemy(id)) fighter->foe = foe;
            }
            const auto turns = turned(after.quarterTurns, -static_cast<int>(before.quarterTurns));
            EnemyVisual* visual = turns == 0 ? nullptr : enemy(id);
            // 3 clockwise quarter turns read as one counter-clockwise.
            if (visual) visual->rotatorYawOffsetRadians = (turns == 3 ? -1.0f : static_cast<float>(turns)) * (pi * 0.5f);
        });
}

// ------------------------------------------------------- Playing one back

void GameplayPresentation::seekAction(const GameplaySession::Action& action, float elapsedSeconds)
{
    if (action.presentation.empty()) return;
    const ActionPresentationTimeline& timeline = action.presentation;
    const float elapsed = std::max(elapsedSeconds, 0.0f);
    const float sourceTime = std::clamp(
        action.reversed ? reverseSourceStartSeconds_ - elapsed : elapsed, 0.0f, timeline.durationSeconds);
    if (action.rotatedEmitters && timeline.durationSeconds > 0.0f) {
        seekTurns(action, smoothstep(std::clamp(elapsed / timeline.durationSeconds, 0.0f, 1.0f)));
    }
    for (EntityVisual& visual : movables_) {
        auto* sample = findIn(visual.robotDriveSamples, timeline.motions.data(),
            &EntityVisual::RobotDriveSample::timeline);
        if (!sample) continue;
        const float travel = robotSignedTravel(action, visual.target, sourceTime);
        visual.robotDriveTimeSeconds += travel - sample->signedTravel;
        sample->signedTravel = travel;
        sample->complete = elapsed >= timeline.durationSeconds;
    }
    // Forward, a unit gets up in its own time, also after the action. An undo
    // has to have it lying again when it reaches the swap.
    if (action.reversed) {
        constexpr float whole = config::overturnedHoldSeconds + config::overturnedRiseSeconds;
        for (const ActionOverturnTrack& track : timeline.overturned) {
            EntityVisual* visual = motion(track.target);
            if (!visual) continue;
            const float since = sourceTime - track.startSeconds;
            const float room = std::min(whole, timeline.durationSeconds - track.startSeconds);
            visual->overturned.reset();
            if (since <= 0.0f || since >= room) continue;
            visual->overturned = EntityVisual::Overturned {
                .axes = track.axes, .elapsedSeconds = since * whole / room, .rewinds = true };
        }
    }
    seekControls(timeline, sourceTime);
    seekMotions(timeline, sourceTime, action.reversed);
    seekAnimations(timeline, sourceTime, action.reversed);
}

void GameplayPresentation::seekTurns(const GameplaySession::Action& action, float progress)
{
    const auto sample = [&](const auto& units, const auto& unitsAfter) {
        rules::forEachPair(units, unitsAfter, [&](std::size_t index, const auto& before, const auto& after) {
            const auto turns = static_cast<int>(
                turned(after.quarterTurns, -static_cast<int>(before.quarterTurns)));
            EntityVisual* visual = turns == 0 ? nullptr : motion(rules::targetAt(units, index));
            if (!visual) return;
            // A half turn must retrace the same arc on undo.
            visual->activatedTurn = {
                turns == 3 ? -1 : turns == 2 && action.reversed ? -2 : turns, progress };
        });
    };
    sample(action.before.movables, action.after.movables);
    sample(action.before.players, action.after.players);
}

void GameplayPresentation::seekControls(const ActionPresentationTimeline& timeline, float sourceTime)
{
    for (const ActionControlTrack& any : timeline.controls) {
        // One visual for each control, at the first of its tracks.
        if (findIn(timeline.controls, any.cell, &ActionControlTrack::cell) != &any) continue;
        const ActionControlTrack& track = *trackAt(timeline.controls, sourceTime,
            [&](const auto& candidate) { return candidate.cell == any.cell; });
        const float progress = track.durationSeconds > 0.0f
            ? std::clamp((sourceTime - track.startSeconds) / track.durationSeconds, 0.0f, 1.0f)
            : (sourceTime >= track.startSeconds ? 1.0f : 0.0f);
        const float activation = std::lerp(track.from, track.to, smoothstep(progress));
        if (auto* visual = findIn(controls_, track.cell, &ControlVisual::cell)) {
            visual->activation = activation;
        } else {
            controls_.push_back({ track.cell, activation });
        }
    }
}

// When a unit sets off on its way through a swap, and when it has arrived.
float swapStart(const ActionPresentationTimeline& timeline, EntityTarget target)
{
    float start = std::numeric_limits<float>::max();
    for (const auto& track : timeline.motions) {
        if (track.swap && track.target == target) start = std::min(start, track.startSeconds);
    }
    return start;
}

float swapEnd(const ActionPresentationTimeline& timeline, EntityTarget target)
{
    float end = 0.0f;
    for (const auto& track : timeline.motions) {
        if (track.swap && track.target == target) end = std::max(end, endOf(track));
    }
    return end;
}

// Only the entities this action drives. With two actions in flight, clearing
// every visual would let whichever seeks last stop the other's entities dead
// every frame. Entities this action does not touch are not its business:
// either nothing is moving them, or another action is, and sets them itself.
void GameplayPresentation::seekMotions(
    const ActionPresentationTimeline& timeline, float sourceTime, bool reversed)
{
    for (const ActionMotionTrack& any : timeline.motions) {
        if (findIn(timeline.motions, any.target, &ActionMotionTrack::target) != &any) continue;
        EntityVisual* visual = motion(any.target);
        if (!visual) continue;
        const ActionMotionTrack& track = *trackAt(timeline.motions, sourceTime,
            [&](const auto& candidate) { return candidate.target == any.target; });
        if (track.target.kind == EntityKind::Player) {
            if (const auto facing = facingAfterJump(timeline, track)) {
                hero(track.target.id)->facingQuarterTurns = rules::facingQuarterTurns(*facing);
            }
        }
        if (track.swap && sourceTime > track.startSeconds && sourceTime < endOf(track)) {
            // Gone as soon as it sets off, whichever way the time runs.
            const float away = reversed ? swapEnd(timeline, track.target) - sourceTime
                                        : sourceTime - swapStart(timeline, track.target);
            visual->ether = std::max(visual->ether,
                std::clamp(away / std::max(config::witchSwapVanishSeconds, 0.001f), 0.0f, 1.0f));
        }
        if (track.teleport) {
            visual->settleAt(positionOnTrack(track, sourceTime));
        } else if (sourceTime < track.startSeconds || (reversed && sourceTime <= track.startSeconds) ||
            track.durationSeconds <= 0.0f) {
            visual->settleAt(track.from);
        } else if (sourceTime >= endOf(track)) {
            visual->settleAt(track.to);
        } else {
            const float distance = gridDistance(track.from, track.to);
            visual->renderPosition = positionOnTrack(track, sourceTime);
            visual->animationStart = track.from;
            visual->animationEnd = track.to;
            visual->animationElapsed = sourceTime - track.startSeconds;
            visual->animationDuration = track.durationSeconds;
            visual->animationSecondsPerTile =
                distance > trackEpsilon ? track.durationSeconds / distance : 0.0f;
            visual->arcHeight = track.arcHeight;
            visual->moving = distance > trackEpsilon;
        }
    }
}

void GameplayPresentation::seekAnimations(
    const ActionPresentationTimeline& timeline, float sourceTime, bool reversed)
{
    for (const ActionAnimationTrack& track : timeline.animations) {
        AnimatedActorVisual* visual = actor(track.target);
        if (!visual) continue;
        visual->animationCrossfades = !reversed;
        visual->clipPlaybackRate = reversed ? -1.0f : 1.0f;
        visual->show(track.initialUse, track.initialClipTimeSeconds + sourceTime);
        for (const ActionAnimationSegment& segment : track.segments) {
            if (sourceTime < segment.startSeconds) break;
            const float end = segment.startSeconds + segment.durationSeconds;
            if (sourceTime < end) {
                visual->show(segment.use, segment.clipTimeAfter(sourceTime - segment.startSeconds),
                    segment.fallbackUse, segment.loops);
                continue;
            }
            // Commit the sampled phase even though the completion pose uses a
            // different clip. The next action can then continue this loop
            // instead of borrowing the idle clock and restarting at zero.
            visual->setClipTimeFor(segment.use, segment.clipTimeAfter(segment.durationSeconds));
            visual->show(segment.completionUse, sourceTime - end);
        }
    }
}

void GameplayPresentation::clearOverturned()
{
    for (PlayerVisual& player : players_) player.motion.overturned.reset();
    for (EnemyVisual& enemy : enemies_) enemy.motion.overturned.reset();
    for (EntityVisual& movable : movables_) movable.overturned.reset();
}

void GameplayPresentation::finishAction(const GameState& state)
{
    // An undo has it all as it was before the swap.
    if (reverseSourceStartSeconds_ > 0.0f) clearOverturned();
    for (auto& visual : movables_) {
        std::erase_if(visual.robotDriveSamples, [](const auto& sample) { return sample.complete; });
    }
    syncToGameState(state);
    controls_.clear();
    reverseSourceStartSeconds_ = 0.0f;
}

std::optional<float> GameplayPresentation::controlActivation(GridPosition3 cell) const
{
    const auto* visual = findIn(controls_, cell, &ControlVisual::cell);
    return visual ? std::optional(visual->activation) : std::nullopt;
}

} // namespace sokoban
