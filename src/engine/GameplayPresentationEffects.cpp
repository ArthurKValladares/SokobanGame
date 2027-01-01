#include "engine/GameplayPresentation.hpp"

#include "engine/ActionFeedbackConfig.hpp"
#include "engine/Lookup.hpp"
#include "engine/MotionTracks.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/PhysicalAudio.hpp"
#include "engine/PresentationTransactionBuilder.hpp"
#include "engine/RockScratchConfig.hpp"
#include "engine/StateUnits.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/WaterConfig.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>

// The effects that run on their own clocks beside the actions: water ripples,
// rock scratches, breaking floors, turret recoil, and heroes shoving at what
// will not move.
namespace sokoban {
namespace {

// Out by `peak` of the way through and back at the end, eased both ways.
float lunge(float progress, float peak)
{
    progress = std::clamp(progress, 0.0f, 1.0f);
    return progress < peak ? smoothstep(progress / peak)
                           : 1.0f - smoothstep((progress - peak) / (1.0f - peak));
}

bool scratchIsOver(const RenderFrameData::RockScratch& scratch)
{
    return scratch.ageSeconds >= config::rockScratchLifetimeSeconds + scratch.durationSeconds;
}

// A rock dragged along one axis of the ground, not lifted off it.
bool dragsAlongGround(const ActionMotionTrack& track)
{
    const Vec3 delta = track.to - track.from;
    return !track.teleport && track.durationSeconds > trackEpsilon &&
        (std::abs(delta.x) > trackEpsilon) != (std::abs(delta.y) > trackEpsilon) &&
        delta.z <= trackEpsilon &&
        std::abs(track.from.z - std::round(track.from.z)) <= trackEpsilon;
}

// When the floor below `cell` breaks: as the unit that stood on it, or passed
// over it on a long stride, crosses its edge. A teleport touches only its
// first and last cells.
float departureSeconds(const GameplaySession::Action& action, GridPosition3 cell)
{
    const auto& motions = action.presentation.motions;
    const Vec3 feet = toVec3(cell) + Vec3 { 0, 0, 1 };
    for (const auto& track : motions) {
        if (track.target.kind == EntityKind::Elevator || track.target.kind == EntityKind::Minecart ||
            (track.teleport && track.from != feet) || (xy(track.to) == xy(feet) && track.to.z <= feet.z)) {
            continue;
        }
        const float distance = gridDistance(track.from, track.to);
        const float walked = gridDistance(track.from, feet);
        if (walked >= distance || interpolateGridMotion(track.from, track.to, walked, 1.0f) != feet) continue;
        const float departure = track.startSeconds + track.durationSeconds *
            (track.teleport ? 0.5f : std::min(1.0f, (walked + 0.55f) / distance));
        // At normal push speed, the shards need a head start to visibly
        // separate before a follower falls through the vacated cell.
        constexpr float shardSeparationSeconds = 0.15f;
        const auto drop = std::ranges::find_if(motions, [&](const auto& follower) {
            return follower.from == feet && xy(follower.to) == xy(feet) && follower.to.z < feet.z;
        });
        return drop == motions.end() ? departure
            : std::clamp(drop->startSeconds - shardSeparationSeconds, track.startSeconds, departure);
    }
    return action.durationSeconds * 0.5f;
}

} // namespace

// ------------------------------------------------------------------ Water

void GameplayPresentation::scheduleRipple(RenderFrameData::WaterRipple ripple)
{
    // Pending contacts follow the recorded hops, so a long route keeps its
    // first impacts even when it has more than are ever drawn at once.
    constexpr std::size_t pendingCapacity = 4096;
    if (ripple.ageSeconds >= config::waterImpactRippleLifetimeSeconds) return;
    if (waterRipples_.size() == pendingCapacity) waterRipples_.erase(waterRipples_.begin());
    waterRipples_.push_back(ripple);
}

void GameplayPresentation::scheduleWaterEntries(
    const Puzzle& puzzle,
    const GameplaySession::Action& action,
    std::span<const ActionLeg> legs,
    float elapsedSeconds)
{
    if (action.reversed) clearWaterRipples();
    for (const auto& contact : waterEntryContacts(puzzle, action, legs)) {
        scheduleRipple({ .position = contact.position, .ageSeconds = elapsedSeconds - contact.triggerSeconds });
    }
}

void GameplayPresentation::scheduleRoundRockSkips(
    const Puzzle& puzzle, const GameplaySession::Action& action, float elapsedSeconds)
{
    if (action.reversed) clearWaterRipples();
    for (const auto& contact : waterSkipContacts(puzzle, action)) {
        scheduleRipple({
            .position = contact.position,
            .ageSeconds = elapsedSeconds - contact.triggerSeconds,
            .radiusScale = 0.35f,
            .intensity = 0.75f,
        });
    }
}

void GameplayPresentation::forgetRipplesAfter(
    const Puzzle& puzzle, const GameplaySession::Action& planned, float seconds)
{
    const auto forget = [&](const std::vector<WaterContact>& contacts) {
        for (const auto& contact : contacts) {
            if (contact.triggerSeconds <= seconds + timelineEpsilon) continue;
            // Only that of this contact is still to come there.
            const auto pending = std::ranges::find_if(waterRipples_, [&](const auto& ripple) {
                return ripple.ageSeconds < 0.0f && length(ripple.position - contact.position) < trackEpsilon;
            });
            if (pending != waterRipples_.end()) waterRipples_.erase(pending);
        }
    };
    forget(waterSkipContacts(puzzle, planned));
}

void GameplayPresentation::advanceWaterRipples(float dt)
{
    for (auto& ripple : waterRipples_) ripple.ageSeconds += std::max(dt, 0.0f);
    std::erase_if(waterRipples_, [](const auto& ripple) {
        return ripple.ageSeconds >= config::waterImpactRippleLifetimeSeconds;
    });
}

void GameplayPresentation::clearWaterRipples() { waterRipples_.clear(); }

void GameplayPresentation::appendWaterRippleRenderData(RenderFrameData& frame) const
{
    for (const auto& ripple : waterRipples_) {
        if (ripple.ageSeconds < 0.0f) continue;
        // Prefer the recent contacts if a crowded surface fills the budget.
        if (frame.waterRippleCount == frame.waterRipples.size()) {
            std::ranges::rotate(frame.waterRipples, frame.waterRipples.begin() + 1);
            --frame.waterRippleCount;
        }
        frame.waterRipples[frame.waterRippleCount++] = ripple;
    }
}

// ----------------------------------------------------------- Rock scratches

void GameplayPresentation::scheduleRockScratches(
    const Puzzle& puzzle, const GameplaySession::Action& action, float elapsedSeconds)
{
    if (action.reversed) {
        clearRockScratches();
        return;
    }
    if (!action.playerPushing && !action.playerPulling) return;
    for (const ActionMotionTrack& track : action.presentation.motions) {
        const auto* rock = track.target.kind == EntityKind::Movable
            ? rules::findUnit(action.before.movables, track.target.id) : nullptr;
        if (rock && rules::isLive(*rock) && dragsAlongGround(track) &&
            (rock->type == TileType::Rock || tileTypeIsSkippingStone(rock->type))) {
            scratchAlong(puzzle, track, elapsedSeconds);
        }
    }
}

// Scratches the ground cells under one track, each with its own reveal time.
void GameplayPresentation::scratchAlong(
    const Puzzle& puzzle, const ActionMotionTrack& track, float elapsedSeconds)
{
    // Grid motion travels horizontally before dropping. Keep only the part in
    // contact with the ground when a rock is dragged off a ledge or into water.
    const Vec3 motion = track.to - track.from;
    const Vec3 delta { motion.x, motion.y, 0.0f };
    const float duration = track.durationSeconds * (std::abs(delta.x) + std::abs(delta.y)) /
        gridDistance(track.from, track.to);
    const Vec3 start = track.from + tileCentre;
    const Vec3 end = start + delta;
    const bool alongX = std::abs(delta.x) > trackEpsilon;
    const float fromAxis = alongX ? start.x : start.y;
    const float toAxis = alongX ? end.x : end.y;

    // Cut at every cell boundary strictly between the ends, as a fraction of
    // the way. Counted in cells, so it is computed rather than accumulated.
    std::vector<float> cuts { 0.0f, 1.0f };
    const float firstBoundary = std::floor(std::min(fromAxis, toAxis)) + 1.0f;
    const float maximum = std::max(fromAxis, toAxis);
    for (int cell = 0; firstBoundary + static_cast<float>(cell) < maximum - trackEpsilon; ++cell) {
        const float boundary = firstBoundary + static_cast<float>(cell);
        cuts.push_back((boundary - fromAxis) / (toAxis - fromAxis));
    }
    std::ranges::sort(cuts);

    // One pattern across all the cells of this drag.
    const auto pattern = nextRockScratchPattern_++;
    for (std::size_t index = 1; index < cuts.size(); ++index) {
        const float from = cuts[index - 1];
        const float to = cuts[index];
        const Vec3 middle = start + delta * ((from + to) * 0.5f);
        const auto support = puzzle.supportingTileAt(nearestCell(middle - tileCentre));
        if (!support || !tileTypeIsGround(*support)) continue;
        retainScratch({
            .start = start + delta * from,
            .end = start + delta * to,
            .ageSeconds = elapsedSeconds - track.startSeconds - duration * from,
            .durationSeconds = duration * (to - from),
            .pattern = pattern,
        });
    }
}

// Kept from the first deposited to the last rather than as they were admitted:
// a deferred action may have been admitted before a push already running.
void GameplayPresentation::retainScratch(const RenderFrameData::RockScratch& scratch)
{
    if (scratchIsOver(scratch)) return;
    if (rockScratches_.size() == RenderFrameData::rockScratchCapacity) {
        if (scratch.ageSeconds > rockScratches_.front().ageSeconds) return;
        rockScratches_.erase(rockScratches_.begin());
    }
    rockScratches_.insert(std::ranges::upper_bound(rockScratches_, scratch.ageSeconds,
        std::ranges::greater {}, &RenderFrameData::RockScratch::ageSeconds), scratch);
}

void GameplayPresentation::advanceRockScratches(float dt)
{
    for (auto& scratch : rockScratches_) scratch.ageSeconds += std::max(dt, 0.0f);
    std::erase_if(rockScratches_, scratchIsOver);
}

void GameplayPresentation::clearRockScratches()
{
    rockScratches_.clear();
    nextRockScratchPattern_ = 0;
}

void GameplayPresentation::appendRockScratchRenderData(RenderFrameData& frame) const
{
    for (const auto& scratch : rockScratches_) {
        if (scratch.ageSeconds >= 0.0f && frame.rockScratchCount < frame.rockScratches.size()) {
            frame.rockScratches[frame.rockScratchCount++] = scratch;
        }
    }
}

// ----------------------------------------------------------- Breaking floors

void GameplayPresentation::scheduleFloorBreaks(
    const GameplaySession::Action& action, float elapsedSeconds)
{
    const auto& before = action.before.crumbledFloors;
    const auto& after = action.after.crumbledFloors;
    if (before == after) return;
    const bool restoring = after.size() < before.size();
    const auto& broken = restoring ? before : after;
    const auto& previous = restoring ? after : before;
    for (const GridPosition3 cell : broken) {
        if (std::ranges::binary_search(previous, gridOrder(cell), {}, gridOrder)) continue;
        // Undo may catch the same shards still falling. Bring them back
        // from their current pose before the returning unit reaches them.
        const float age = std::clamp(
            floorBreakAge(cell).value_or(floorBreakDuration), 0.0f, floorBreakDuration);
        std::erase_if(floorBreaks_, [cell](const auto& shown) { return shown.cell == cell; });
        if (restoring && !action.reversed) continue; // Restart restores at commit.
        const float departure = departureSeconds(action, cell);
        const float rate = restoring
            ? -age / std::max(0.001f, action.durationSeconds - departure)
            : 1.0f;
        floorBreaks_.push_back({
            .cell = cell,
            .age = restoring ? age + elapsedSeconds * rate : elapsedSeconds - departure,
            .untilCommit = action.durationSeconds - elapsedSeconds,
            .playbackRate = rate,
        });
    }
}

void GameplayPresentation::advanceWorldEffects(float dt)
{
    advanceWaterRipples(dt);
    advanceRockScratches(dt);
    for (auto& effect : floorBreaks_) {
        effect.age += effect.playbackRate * dt;
        effect.untilCommit -= dt;
    }
    // A long action still owns its pre-move world. Keep hiding a spent
    // tile until the broken cell has made it into the committed state.
    std::erase_if(floorBreaks_, [](const FloorBreak& effect) {
        return effect.untilCommit <= 0.00001f &&
            (effect.playbackRate <= 0.0f || effect.age >= floorBreakDuration);
    });
}

std::optional<float> GameplayPresentation::floorBreakAge(GridPosition3 cell) const
{
    const auto* found = findIn(floorBreaks_, cell, &FloorBreak::cell);
    return found ? std::optional(found->age) : std::nullopt;
}

// ------------------------------------------------------------ Turret recoil

void GameplayPresentation::triggerTurretShot(
    EntityId turretId, MoveDirection direction, float delaySeconds)
{
    if (turretId == invalidEntityId) return;
    turretRecoils_.push_back({
        .turretId = turretId,
        .direction = direction,
        .ageSeconds = -std::max(delaySeconds, 0.0f),
    });
}

Vec2 GameplayPresentation::turretRecoilOffset(EntityId turretId) const
{
    Vec2 offset {};
    for (const TurretRecoil& recoil : turretRecoils_) {
        if (recoil.turretId != turretId || recoil.ageSeconds < 0.0f) continue;
        const float kick = lunge(recoil.ageSeconds / config::turretRecoilDurationSeconds, 0.18f);
        offset -= toVec2(rules::directionOffset(recoil.direction)) * (config::turretRecoilDistance * kick);
    }
    return offset;
}

// -------------------------------------------------- Shoving at what won't move

void GameplayPresentation::noteBlockedStep(
    const GameState& state,
    EntityId controller,
    MoveDirection direction,
    bool pressed,
    EntityId player,
    std::optional<GridPosition3> teleportDestination,
    std::optional<GridPosition3> strideDestination)
{
    if (!config::actionFeedbackEnabled) return;
    // A direction held against a wall comes through here every frame, so the
    // heroes are visited where they are.
    const auto anyHero = [&](const auto& matches) {
        for (std::size_t index = 0; index < state.players.size(); ++index) {
            const EntityId id = rules::idAt(state.players, index);
            if (!state.players[index].dead && rules::playerControllerId(state, index) == controller &&
                (player == invalidEntityId || id == player) && matches(id)) {
                return true;
            }
        }
        return false;
    };
    const bool armed = anyHero([&](EntityId id) { return contains(stepBumpArmed_, id); });
    if (!armed && (!pressed || !anyHero([](EntityId) { return true; }))) return;
    std::erase_if(stepBumpArmed_, [&](EntityId armedId) {
        return anyHero([&](EntityId id) { return id == armedId; });
    });
    const BlockedStepReport report { controller, direction, player, teleportDestination, strideDestination };
    const auto pending = std::ranges::find_if(pendingBlockedSteps_, [&](const auto& candidate) {
        return candidate.controller == controller && candidate.direction == direction &&
            candidate.player == player;
    });
    if (pending == pendingBlockedSteps_.end()) pendingBlockedSteps_.push_back(report);
    else *pending = report;
}

std::vector<GameplayFeedbackCue> GameplayPresentation::startDueStepBumps(
    const Puzzle& puzzle, const GameState& state,
    std::span<const ActionScheduler::InFlight> actions)
{
    std::vector<GameplayFeedbackCue> cues;
    if (pendingBlockedSteps_.empty()) return cues;
    const auto forEachHeroOf = [&](const BlockedStepReport& report, const auto& visit) {
        for (std::size_t index = 0; index < std::min(state.players.size(), players_.size()); ++index) {
            if (!state.players[index].dead &&
                rules::playerControllerId(state, index) == report.controller &&
                (report.player == invalidEntityId || players_[index].motion.target.id == report.player)) {
                visit(index);
            }
        }
    };
    // A report waits, frame after frame, until none of its heroes is under way.
    std::erase_if(pendingBlockedSteps_, [&](const BlockedStepReport& report) {
        bool busy = false;
        forEachHeroOf(report, [&](std::size_t index) {
            const EntityVisual& hero = players_[index].motion;
            // Teleport visuals deliberately never report moving. Wait for
            // their transaction to commit before showing a later rejection.
            busy = busy || hero.moving || std::ranges::any_of(actions, [&](const auto& action) {
                return contains(action.plan.presentation.motions, hero.target, &ActionMotionTrack::target);
            });
        });
        if (busy) return false;
        forEachHeroOf(report, [&](std::size_t index) { startStepBump(puzzle, state, report, index, cues); });
        return true;
    });
    applyStepBumpAnimations();
    return cues;
}

void GameplayPresentation::startStepBump(
    const Puzzle& puzzle, const GameState& state, const BlockedStepReport& report,
    std::size_t index, std::vector<GameplayFeedbackCue>& cues)
{
    PlayerVisual& visual = players_[index];
    const EntityTarget target = visual.motion.target;
    endStepBump(target.id);
    std::erase_if(stepRefusals_, [&](const StepRefusal& refusal) { return refusal.playerId == target.id; });
    const auto attempted = rules::heroMovementTarget(puzzle, state, index, report.direction);
    const bool teleport = report.teleportDestination.has_value() ||
        (report.player == invalidEntityId && attempted.teleportBeam == BeamColor::Pink);
    const auto stride = report.player == invalidEntityId
        ? rules::heroStrideTarget(puzzle, state, index, report.direction) : report.strideDestination;
    const GridPosition3 cell = state.players[index].cell;
    const GridPosition3 ahead = report.teleportDestination.value_or(stride.value_or(attempted.cell));
    // Neither long step meets what is next to the hero.
    const bool far = teleport || stride;
    // Something stands there to shove at, rather than an edge to stop short of.
    const bool met = !far && ahead != cell && puzzle.inBounds(ahead) &&
        (!rules::cellAllowsEntity(puzzle, state, ahead) || rules::liveUnitAt(state, ahead));
    stepBumps_.push_back({
        .playerId = target.id,
        .direction = report.direction,
        .pushes = met,
        .pushClipStartSeconds = visual.clipTimeFor(AnimationUse::PlayerPush),
    });
    if ((met || far) &&
        state.players[index].character.value_or(puzzle.character()) != CharacterType::Engineer) {
        visual.shovedToward = report.direction;
    }
    const Vec2 heading = toVec2(rules::directionOffset(report.direction));
    if (far && ahead != cell) stepRefusals_.push_back({ .playerId = target.id, .cell = ahead });
    if (far) {
        cues.push_back({
            .kind = GameplayFeedback::TeleportBlocked,
            .position = toVec3(ahead) + tileCentre,
            .direction = heading,
            .entity = target,
            .color = config::actionFeedbackTeleportBlockedColor,
        });
        return;
    }
    const auto support = puzzle.supportingTileAt(cell);
    if (met && support && tileTypeIsGround(*support)) {
        const Vec2 contact = toVec2(ahead) + Vec2 { 0.5f, 0.5f } - heading * 0.5f;
        cues.push_back({
            .kind = GameplayFeedback::Bump,
            .position = { contact.x, contact.y, visual.motion.renderPosition.z },
            .direction = heading,
            .entity = target,
        });
    }
}

void GameplayPresentation::applyStepBumpAnimations()
{
    for (const StepBump& bump : stepBumps_) {
        PlayerVisual* visual = bump.pushes ? hero(bump.playerId) : nullptr;
        if (!visual) continue;
        if (bump.ageSeconds < config::actionFeedbackBumpSeconds) {
            // Set from the bump's own age on every frame, not left to run:
            // anything that settles the board in the meantime puts every
            // hero back at rest, this one included.
            visual->show(AnimationUse::PlayerPush, bump.pushClipStartSeconds + bump.ageSeconds);
            visual->clipPlaybackRate = 1.0f;
            visual->animationCrossfades = true;
        } else if (visual->animationUse == AnimationUse::PlayerPush) {
            visual->rest(AnimationUse::PlayerIdle);
        }
    }
}

void GameplayPresentation::endStepBump(EntityId playerId)
{
    const auto bump = std::ranges::find(stepBumps_, playerId, &StepBump::playerId);
    if (bump == stepBumps_.end()) return;
    // Whatever ends the shove early finds the hero standing, not pushing: an
    // action that animates the hero says so itself, and one that only moves
    // it would otherwise leave it pushing at nothing.
    PlayerVisual* visual = bump->pushes ? hero(playerId) : nullptr;
    if (visual && visual->animationUse == AnimationUse::PlayerPush) {
        visual->rest(AnimationUse::PlayerIdle);
    }
    stepBumps_.erase(bump);
}

float GameplayPresentation::StepRefusal::flash() const
{
    const float progress = ageSeconds / std::max(config::actionFeedbackRefusedSeconds, 0.001f);
    const float struck = smoothstep(std::clamp(progress / 0.06f, 0.0f, 1.0f));
    const float fading = smoothstep(
        std::clamp((progress - fadeStart) / (1.0f - fadeStart), 0.0f, 1.0f));
    // The dip between the two flashes of the alarm.
    const float away = std::abs(progress - 0.34f) / 0.16f;
    const float dip = 0.55f * smoothstep(std::clamp(1.0f - away, 0.0f, 1.0f));
    return struck * (1.0f - dip) * (1.0f - fading);
}

const GameplayPresentation::StepRefusal* GameplayPresentation::stepRefusal(EntityId playerId) const
{
    return findIn(stepRefusals_, playerId, &StepRefusal::playerId);
}

float GameplayPresentation::shoveFacingOffsetRadians(EntityId playerId) const
{
    const PlayerVisual* visual = heroVisual(playerId);
    if (!visual || !visual->shovedToward) return 0.0f;
    // Round to the obstacle at once, as a hero turns to walk. The turn is
    // the short way round, and a half turn goes the same way every time.
    const int turns = (static_cast<int>(rules::facingQuarterTurns(*visual->shovedToward)) -
        static_cast<int>(visual->facingQuarterTurns % 4U) + 5) % 4 - 1;
    return static_cast<float>(turns) * (pi * 0.5f);
}

Vec2 GameplayPresentation::stepBumpOffset(EntityId playerId) const
{
    Vec2 offset {};
    for (const StepBump& bump : stepBumps_) {
        if (bump.playerId != playerId) continue;
        // Out fast and back slower: a lunge that is stopped, not a sway.
        const float reach = lunge(
            bump.ageSeconds / std::max(config::actionFeedbackBumpSeconds, 0.001f), 0.3f);
        offset += toVec2(rules::directionOffset(bump.direction)) * (config::actionFeedbackBumpDistance * reach);
    }
    return offset;
}

} // namespace sokoban
