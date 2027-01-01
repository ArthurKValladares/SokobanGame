#include "engine/GameplayPresentation.hpp"

#include "engine/ActionFeedbackConfig.hpp"
#include "engine/BeamConfig.hpp"
#include "engine/CombatAudio.hpp"
#include "engine/HeroAudio.hpp"
#include "engine/Lookup.hpp"
#include "engine/MechanismAudio.hpp"
#include "engine/MotionTracks.hpp"
#include "engine/PhysicalAudio.hpp"
#include "engine/StateUnits.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>

// What an action is heard doing, and the dust and light it raises, read off
// its recorded timeline.
namespace sokoban {
namespace {

// Gate sounds start with the corresponding fade, including a press and release
// in different phases of the same step.
void appendGateCues(
    std::vector<GameplaySoundCue>& cues, const Puzzle& puzzle, const ActionPlan& action)
{
    for (const auto& track : action.presentation.controls) {
        if (!puzzle.gateAt(track.cell)) continue;
        cues.push_back({
            .sound = track.to > track.from ? GameplaySound::GateOpen : GameplaySound::GateClose,
            .triggerSeconds = track.startSeconds,
            .source = { .position = toVec3(track.cell), .material = SoundMaterial::Metal },
        });
    }
}

void appendPlateCues(std::vector<GameplaySoundCue>& cues, const Puzzle& puzzle,
    const GameState& before, const GameState& after, float time)
{
    puzzle.forEachSignalCell([&](GridPosition3 plate) {
        const TileType tile = puzzle.plateAt(plate).value_or(TileType::Air);
        if (tileTypeIsButton(tile) || tileTypeIsLever(tile)) return;
        const bool pressed = rules::isPressurePlateActive(puzzle, after, plate);
        if (rules::isPressurePlateActive(puzzle, before, plate) == pressed) return;
        cues.push_back({
            .sound = pressed ? GameplaySound::PressurePlatePress : GameplaySound::PressurePlateRelease,
            .triggerSeconds = time,
            .source = { .position = toVec3(plate), .material = SoundMaterial::Metal },
        });
    });
}

// `pulsedButtons` are those an activation presses. Each pulse is a fresh
// press, even when consecutive ones leave the same buttons active.
void appendSignalCues(std::vector<GameplaySoundCue>& cues, const Puzzle& puzzle,
    const ActionLeg& leg, std::span<const GridPosition3> pulsedButtons)
{
    // Rules resolve boarding and platform travel together. Recover the
    // boarding pose so a plate can press, start its elevator, and release when
    // the rider leaves it, all within the same leg.
    GameState boarded = boardingState(leg.before, leg.after, leg.platforms, leg.lightMoves);
    const float walked = leg.startSeconds + leg.stepSeconds;
    appendPlateCues(cues, puzzle, leg.before, boarded, walked);
    appendPlateCues(cues, puzzle, boarded, leg.after, walked + leg.platformSeconds);

    std::optional<GameState> released;
    if (!pulsedButtons.empty()) {
        released = leg.before;
        released->activeButtons.clear();
        boarded.activeButtons.assign(pulsedButtons.begin(), pulsedButtons.end());
        for (const auto button : pulsedButtons) {
            cues.push_back({
                .sound = GameplaySound::ButtonPress,
                .triggerSeconds = leg.startSeconds,
                .source = { .position = toVec3(button), .material = SoundMaterial::Metal },
            });
        }
    }
    for (const auto& rotator : puzzle.rotators()) {
        if (rules::isRotatorEngaged(puzzle, released ? *released : leg.before, rotator) ||
            !rules::isRotatorEngaged(puzzle, boarded, rotator) ||
            !rules::isPressurePlateActive(puzzle, boarded, rotator.cell)) {
            continue;
        }
        cues.push_back({
            .sound = GameplaySound::RotatorTurn,
            .triggerSeconds = walked,
            .source = { .position = toVec3(rotator.cell), .material = SoundMaterial::Metal },
        });
    }
}

// Units coming out of portals, and minecarts coming up to their gates.
void appendTravelCues(std::vector<GameplaySoundCue>& cues, const Puzzle& puzzle,
    const ActionPlan& action, std::span<const plans::PlannedAction::PortalCue> portals)
{
    const std::span<const ActionMotionTrack> motions = action.presentation.motions;
    for (std::size_t index = 0; index < motions.size(); ++index) {
        const ActionMotionTrack& motion = motions[index];
        const GridPosition3 destination = nearestCell(motion.to);
        if (motion.target.kind == EntityKind::Minecart &&
            puzzle.tileAt(destination) == TileType::MinecartGate && length(motion.to - motion.from) > 0.001f) {
            // Match MinecartGateVisuals: opening begins when the cart reaches
            // 0.95 tiles from the barrier on its incoming segment.
            cues.push_back({
                .sound = GameplaySound::MinecartGateOpen,
                .triggerSeconds = motion.startSeconds + motion.durationSeconds * 0.05f,
                .source = { .position = toVec3(destination), .entity = motion.target,
                    .material = SoundMaterial::Metal },
            });
        }
        if (portals.empty()) continue;
        const ActionMotionTrack* previous = nullptr;
        for (const ActionMotionTrack& earlier : motions.first(index)) {
            if (earlier.target == motion.target) previous = &earlier;
        }
        const auto crossed = !previous ? portals.end() : std::ranges::find_if(portals, [&](const auto& portal) {
            return portal.transit.target == motion.target &&
                length(previous->to - portalEntry(portal.transit)) < 0.001f &&
                length(motion.from - portalExit(puzzle, portal.transit)) < 0.001f;
        });
        if (crossed != portals.end()) {
            cues.push_back({
                .sound = GameplaySound::PortalTravel,
                .triggerSeconds = motion.startSeconds,
                .source = { .position = toVec3(crossed->transit.exit), .entity = motion.target },
            });
        }
    }
}

} // namespace

std::vector<GameplaySoundCue> GameplayPresentation::buildActionSoundCues(
    const Puzzle& puzzle,
    const GameplaySession::Action& action,
    std::span<const ActionLeg> legs,
    std::span<const plans::PlannedAction::PortalCue> portals,
    std::span<const plans::TurretShotCue> shots,
    std::span<const GridPosition3> pulsedButtons,
    std::optional<EntityId> singer) const
{
    std::vector<GameplaySoundCue> cues;
    if (action.reversed) return cues;
    appendGateCues(cues, puzzle, action);
    for (const ActionLeg& leg : legs) appendSignalCues(cues, puzzle, leg, pulsedButtons);
    appendTravelCues(cues, puzzle, action, portals);
    appendPhysicalSoundCues(cues, puzzle, action, legs);
    appendCombatSoundCues(cues, puzzle, action, legs, animationCatalog_, shots);
    appendHeroSoundCues(cues, puzzle, action, legs);
    appendMechanismSoundCues(cues, puzzle, action, legs, singer);
    std::ranges::stable_sort(cues, {}, &GameplaySoundCue::triggerSeconds);
    return cues;
}

namespace {

// What each of the two units of a swap leaves in the air along its own way.
void appendSwapCues(const ActionPresentationTimeline& timeline, std::vector<GameplayFeedbackCue>& cues)
{
    for (const auto& motion : timeline.motions) {
        if (!motion.swap) continue;
        const auto cue = [&](GameplayFeedback kind, float progress, Vec2 heading) {
            cues.push_back({
                .kind = kind,
                .position = lerp(motion.from, motion.to, progress) + tileCentre,
                .direction = heading,
                .triggerSeconds = motion.startSeconds + motion.durationSeconds * progress,
                .entity = motion.target,
                .color = config::witchSwapColor,
            });
        };
        const auto sameUnit = [&](const auto& other) { return other.swap && other.target == motion.target; };
        const bool first = std::ranges::none_of(timeline.motions, [&](const auto& other) {
            return sameUnit(other) && other.startSeconds < motion.startSeconds;
        });
        const bool last = std::ranges::none_of(timeline.motions, [&](const auto& other) {
            return sameUnit(other) && other.startSeconds > motion.startSeconds;
        });
        const float distance = length(motion.to - motion.from);
        const Vec2 along = xy(motion.to - motion.from);
        const Vec2 heading = length(along) > trackEpsilon ? along / length(along) : Vec2 {};
        if (first) cue(GameplayFeedback::SwapLeave, 0.0f, heading);
        const int knots = static_cast<int>(std::floor(distance / config::witchSwapTrailSpacing));
        for (int knot = 1; knot <= knots; ++knot) {
            cue(GameplayFeedback::SwapTrail,
                static_cast<float>(knot) * config::witchSwapTrailSpacing / distance, heading);
        }
        if (last) cue(GameplayFeedback::SwapArrive, 1.0f, heading);
    }
}

} // namespace

std::vector<GameplayFeedbackCue> GameplayPresentation::buildActionFeedbackCues(
    const Puzzle& puzzle, const GameplaySession::Action& action) const
{
    if (!config::actionFeedbackEnabled || action.reversed) return {};
    auto cues = physicalFeedbackCues(puzzle, action);
    for (const auto cell : action.after.collectedPowerups) {
        if (contains(action.before.collectedPowerups, cell)) continue;
        cues.push_back({
            .kind = GameplayFeedback::Teleport,
            .position = toVec3(cell) + Vec3 { 0.5f, 0.5f, 0.10f },
            .triggerSeconds = action.durationSeconds,
            .color = { 1.0f, 0.75f, 0.16f },
        });
    }
    for (std::size_t index = 0; index < action.before.players.size(); ++index) {
        const auto broken = plans::stoneBrokenByPlayer(puzzle, action, index);
        if (!broken) continue;
        const EntityTarget stone = rules::targetAt(action.before.movables, *broken);
        const GridPosition3 cell = action.before.movables[*broken].cell;
        if (std::ranges::any_of(cues, [&](const auto& cue) {
                return cue.kind == GameplayFeedback::StoneBreak && cue.entity == stone;
            })) {
            continue;
        }
        cues.push_back({
            .kind = GameplayFeedback::StoneBreak,
            .position = toVec3(cell) + tileCentre,
            .triggerSeconds = plans::stoneBreakContactSeconds(action, index, cell),
            .entity = stone,
            .color = config::beamLightColor(BeamColor::Yellow),
        });
    }
    for (const auto& motion : action.presentation.motions) {
        if (!motion.teleport) continue;
        for (const Vec3 endpoint : { motion.from, motion.to }) {
            cues.push_back({
                .kind = GameplayFeedback::Teleport,
                .position = endpoint + tileCentre,
                .triggerSeconds = motion.startSeconds + motion.durationSeconds * 0.5f,
                .entity = motion.target,
                .color = config::beamLightColor(motion.teleportBeam.value_or(BeamColor::Orange)),
            });
        }
    }
    appendSwapCues(action.presentation, cues);
    std::ranges::stable_sort(cues, {}, &GameplayFeedbackCue::triggerSeconds);
    return cues;
}

} // namespace sokoban
