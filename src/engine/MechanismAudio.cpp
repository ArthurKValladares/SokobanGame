#include "engine/MechanismAudio.hpp"

#include "engine/PhysicalAudio.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace sokoban {
namespace {

constexpr float epsilon = 0.0001f;

Vec3 positionOf(GridPosition3 cell)
{
    return { static_cast<float>(cell.x), static_cast<float>(cell.y),
        static_cast<float>(cell.z) };
}

GridPosition3 cellOf(Vec3 position)
{
    return { static_cast<int>(std::lround(position.x)),
        static_cast<int>(std::lround(position.y)), static_cast<int>(std::lround(position.z)) };
}

template <EntityKind kind, typename Entity>
const Entity* sameEntity(const std::vector<Entity>& entities, EntityId id)
{
    for (std::size_t index = 0; index < entities.size(); ++index) {
        if (resolvedEntityId(kind, entities[index].id, index) == id) return &entities[index];
    }
    return nullptr;
}

void append(std::vector<GameplaySoundCue>& cues, GameplaySound sound, Vec3 position,
    float time, SoundMaterial material, std::optional<EntityTarget> entity = std::nullopt,
    float intensity = 1.0f)
{
    const bool duplicate = std::ranges::any_of(cues, [&](const auto& cue) {
        return cue.sound == sound && cue.source.entity == entity &&
            cue.source.position == position && std::abs(cue.triggerSeconds - time) < epsilon;
    });
    if (duplicate) return;
    cues.push_back({
        .sound = sound,
        .triggerSeconds = std::max(time, 0.0f),
        .source = { .position = position, .entity = entity,
            .material = material, .intensity = intensity },
    });
}

const GameState::Player* goalOccupant(const GameState& state, GridPosition3 cell)
{
    const auto player = std::ranges::find_if(state.players, [&](const auto& unit) {
        return !unit.dead && !unit.drowned && unit.cell == cell;
    });
    return player == state.players.end() ? nullptr : &*player;
}

EntityTarget playerTarget(const GameState& state, const GameState::Player& player)
{
    return { EntityKind::Player, resolvedEntityId(EntityKind::Player, player.id,
        static_cast<std::size_t>(&player - state.players.data())) };
}

float goalContactTime(const ActionPlan& action, EntityTarget target,
    GridPosition3 cell, float start, float end, bool arriving)
{
    std::optional<float> time;
    for (const auto& track : action.presentation.motions) {
        if (track.target != target || track.startSeconds + epsilon < start ||
            track.startSeconds >= end + epsilon) continue;
        const float contact = arriving ? track.startSeconds + track.durationSeconds : track.startSeconds;
        const Vec3 position = arriving ? track.to : track.from;
        if (contact > end + epsilon || length(position - positionOf(cell)) > epsilon) continue;
        if (!time || contact < *time) time = contact;
    }
    return time.value_or(arriving ? end : start);
}

bool connected(const ActionMotionTrack& earlier, const ActionMotionTrack& later)
{
    return earlier.target == later.target &&
        std::abs(earlier.startSeconds + earlier.durationSeconds - later.startSeconds) < epsilon &&
        length(earlier.to - later.from) < epsilon;
}

void platformCues(std::vector<GameplaySoundCue>& cues, const Puzzle& puzzle,
    const ActionPlan& action)
{
    const auto& motions = action.presentation.motions;
    for (const auto& motion : motions) {
        if ((motion.target.kind != EntityKind::Minecart && motion.target.kind != EntityKind::Elevator) ||
            motion.durationSeconds <= epsilon || length(motion.to - motion.from) <= epsilon) continue;
        const bool cart = motion.target.kind == EntityKind::Minecart;
        const bool continuation = std::ranges::any_of(motions, [&](const auto& previous) {
            return &previous != &motion && connected(previous, motion);
        });
        const bool continues = std::ranges::any_of(motions, [&](const auto& next) {
            return &next != &motion && connected(motion, next);
        });
        if (!continuation) {
            append(cues, cart ? GameplaySound::MinecartDepart : GameplaySound::ElevatorDepart,
                motion.from, motion.startSeconds, SoundMaterial::Metal, motion.target);
        }
        if (!continues) {
            append(cues, cart ? GameplaySound::MinecartArrive : GameplaySound::ElevatorArrive,
                motion.to, motion.startSeconds + motion.durationSeconds, SoundMaterial::Metal, motion.target);
        }
        const auto from = cellOf(motion.from);
        if (cart && length(positionOf(from) - motion.from) < epsilon &&
            puzzle.tileAt(from.x, from.y, from.z) == TileType::MinecartGate) {
            // MinecartGateVisuals holds the boom fully raised until the cart
            // centre is half a tile away, then lowers it as the rear clears.
            const float distance = length(motion.to - motion.from);
            append(cues, GameplaySound::MinecartGateClose, motion.from,
                motion.startSeconds + motion.durationSeconds * std::min(0.5f / distance, 1.0f),
                SoundMaterial::Metal, motion.target);
        }
    }
}

void ladderCues(std::vector<GameplaySoundCue>& cues, const Puzzle& puzzle,
    const ActionPlan& action)
{
    for (const auto& motion : action.presentation.motions) {
        if (motion.target.kind != EntityKind::Player || motion.durationSeconds <= epsilon ||
            motion.teleport || motion.arcHeight > epsilon) continue;
        const Vec3 delta = motion.to - motion.from;
        const float vertical = std::abs(delta.z);
        if (vertical < epsilon) continue;
        const auto from = cellOf(motion.from);
        const auto to = cellOf(motion.to);
        const auto ladder = [&](GridPosition3 cell) {
            return puzzle.inBounds(cell) && puzzle.tileAt(cell.x, cell.y, cell.z) == TileType::Ladder;
        };
        if (!(delta.z > 0.0f ? ladder(from) : ladder(to))) continue;
        const bool carried = std::ranges::any_of(action.presentation.motions, [&](const auto& other) {
            const auto offset = motion.from - other.from;
            return other.target != motion.target && std::abs(offset.x) < epsilon &&
                std::abs(offset.y) < epsilon && std::abs(offset.z - 1.0f) < epsilon &&
                std::abs(other.startSeconds - motion.startSeconds) < epsilon &&
                std::abs(other.durationSeconds - motion.durationSeconds) < epsilon &&
                length((other.to - other.from) - delta) < epsilon;
        });
        if (carried) continue;
        const float horizontal = std::abs(delta.x) + std::abs(delta.y);
        const float distance = vertical + horizontal;
        const float climbStart = motion.startSeconds +
            (delta.z < 0.0f ? motion.durationSeconds * horizontal / distance : 0.0f);
        const float climbDuration = motion.durationSeconds * vertical / distance;
        const int contacts = std::max(1, static_cast<int>(std::ceil(vertical * 2.0f)));
        for (int contact = 0; contact < contacts; ++contact) {
            const float fraction = (static_cast<float>(contact) + 0.5f) / static_cast<float>(contacts);
            append(cues, GameplaySound::LadderStep,
                { delta.z > 0.0f ? motion.from.x : motion.to.x,
                    delta.z > 0.0f ? motion.from.y : motion.to.y,
                    motion.from.z + delta.z * fraction },
                climbStart + climbDuration * fraction, SoundMaterial::Wood, motion.target, 0.55f);
        }
    }
}

std::optional<MoveDirection> heading(Vec3 from, Vec3 to)
{
    const auto delta = to - from;
    if (std::abs(delta.x) > epsilon && std::abs(delta.y) < epsilon)
        return delta.x > 0.0f ? MoveDirection::Right : MoveDirection::Left;
    if (std::abs(delta.y) > epsilon && std::abs(delta.x) < epsilon)
        return delta.y > 0.0f ? MoveDirection::Down : MoveDirection::Up;
    return std::nullopt;
}

std::optional<MoveDirection> physicalHeading(const ActionPlan& action,
    EntityTarget target, float start, float end, GridPosition3 from, GridPosition3 to)
{
    const ActionMotionTrack* first = nullptr;
    for (const auto& track : action.presentation.motions) {
        if (track.target != target || track.startSeconds + epsilon < start || track.startSeconds >= end)
            continue;
        if (heading(track.from, track.to) && (!first || track.startSeconds < first->startSeconds))
            first = &track;
    }
    return first ? heading(first->from, first->to) : heading(positionOf(from), positionOf(to));
}

bool inAura(GridPosition3 bard, GridPosition3 unit)
{
    return std::abs(unit.x - bard.x) <= 2 && std::abs(unit.y - bard.y) <= 2 &&
        std::abs(unit.z - bard.z) <= 1;
}

bool auraMovedUnit(const Puzzle& puzzle, const ActionPlan& action, const GameState& before,
    const GameState& after, const GameState::Player& bard, const GameState::Player& moved,
    float start, float end)
{
    const auto target = playerTarget(before, bard);
    const auto direction = bard.sliding ? bard.sliding :
        physicalHeading(action, target, start, end, bard.cell, moved.cell);
    if (!direction || rules::isUnitLocked(puzzle, before, bard.cell)) return false;
    const auto influenced = [&](EntityTarget unit, GridPosition3 from, GridPosition3 to) {
        if (!inAura(bard.cell, from) || rules::isUnitLocked(puzzle, before, from) ||
            physicalHeading(action, unit, start, end, from, to) != direction) return false;
        // Rules give an uncontested Bard pulse priority over the unit's own
        // momentum, conveyor and patrol. Opposing active Bard directions cancel
        // that priority, allowing ordinary momentum/belt motion to continue.
        for (std::size_t index = 0; index < before.players.size(); ++index) {
            const auto& other = before.players[index];
            if (other.dead || !other.abilities(puzzle.character()).has(CharacterAbility::MovementAura) ||
                !inAura(other.cell, from) || rules::isUnitLocked(puzzle, before, other.cell)) continue;
            const auto id = resolvedEntityId(EntityKind::Player, other.id, index);
            const auto* next = sameEntity<EntityKind::Player>(after.players, id);
            if (!next) continue;
            const bool displaced = next->cell.x != other.cell.x || next->cell.y != other.cell.y;
            const bool spentMomentum = other.sliding && next->sliding != other.sliding && !next->dead;
            const bool facedInput = next->facing != other.facing && !next->dead;
            if (!displaced && !spentMomentum && !facedInput) continue;
            auto intent = other.sliding ? other.sliding : physicalHeading(action,
                { EntityKind::Player, id }, start, end, other.cell, next->cell);
            if (!intent && facedInput) intent = action.facingDirection;
            if (intent && intent != direction) return false;
        }
        return true;
    };
    for (std::size_t index = 0; index < before.movables.size(); ++index) {
        const auto& unit = before.movables[index];
        if (unit.dead || unit.fallen) continue;
        // This interception precedes Bard priority in the rules: a saved leaf
        // impulse on an exposed current is cleared before the unit can move.
        if (unit.type == TileType::LilyPad && unit.sliding &&
            rules::waterStreamDirectionAt(puzzle, unit.cell) &&
            !rules::fallenMovableAt(before, unit.cell) &&
            !rules::conveyorDirectionForTile(puzzle.tileAt(unit.cell.x, unit.cell.y, unit.cell.z))) continue;
        const auto id = resolvedEntityId(EntityKind::Movable, unit.id, index);
        const auto* next = sameEntity<EntityKind::Movable>(after.movables, id);
        if (next && influenced({ EntityKind::Movable, id }, unit.cell, next->cell)) return true;
    }
    for (std::size_t index = 0; index < before.enemies.size(); ++index) {
        const auto& unit = before.enemies[index];
        if (unit.dead || unit.fallen) continue;
        const auto id = resolvedEntityId(EntityKind::Enemy, unit.id, index);
        const auto* next = sameEntity<EntityKind::Enemy>(after.enemies, id);
        if (next && influenced({ EntityKind::Enemy, id }, unit.cell, next->cell)) return true;
    }
    return false;
}

unsigned rotatorTurn(const Puzzle& puzzle, const GameState& before,
    const GameState& after, GridPosition3 cell)
{
    for (const auto& rotator : puzzle.rotators()) {
        if (rotator.cell == cell && !rules::isRotatorEngaged(puzzle, before, rotator) &&
            rules::isRotatorEngaged(puzzle, after, rotator) &&
            rules::isPressurePlateActive(puzzle, after, cell)) {
            return puzzle.plateAt(cell) == TileType::RotatorClockwise ? 1U : 3U;
        }
    }
    return 0U;
}

} // namespace

void appendMechanismSoundCues(std::vector<GameplaySoundCue>& cues,
    const Puzzle& puzzle, const ActionPlan& action, const std::vector<GameState>& legs,
    float mechanicalDurationSeconds, float activationStepSeconds,
    std::span<const plans::PlannedAction::PistonCue> pistonChanges)
{
    if (action.reversed) return;
    // Physical control tracks preserve short strokes whose endpoint poses
    // match. Use their actual ordering and times, including a retraction
    // that finishes after its mechanical leg, without replaying undo sounds.
    for (const auto& track : action.presentation.controls) {
        if (!puzzle.pistonAt(track.cell) || std::abs(track.to - track.from) < epsilon) continue;
        append(cues, track.to > track.from ? GameplaySound::GateClose : GameplaySound::GateOpen,
            positionOf(track.cell), track.startSeconds, SoundMaterial::Metal);
    }
    const auto ends = physicalActionLegEnds(
        puzzle, action, legs, mechanicalDurationSeconds, activationStepSeconds, pistonChanges);
    const std::size_t count = std::max<std::size_t>(legs.size(), 1);
    float start = 0.0f;
    for (std::size_t leg = 0; leg < count; ++leg) {
        const auto& before = leg == 0 ? action.before : legs[leg - 1];
        const auto& after = legs.empty() ? action.after : legs[leg];
        const float end = ends[leg];
        for (std::size_t index = 0; index < puzzle.pistons().size(); ++index) {
            const auto cell = puzzle.pistons()[index].cell;
            if (std::ranges::any_of(action.presentation.controls,
                    [cell](const auto& track) { return track.cell == cell; })) continue;
            // Callers reconstructing an older endpoint-only action still
            // receive its single mechanical edge when no track was stored.
            const bool wasExtended = index < before.pistons.size() && before.pistons[index].extended;
            const bool extended = index < after.pistons.size() && after.pistons[index].extended;
            if (wasExtended != extended) {
                append(cues, extended ? GameplaySound::GateClose : GameplaySound::GateOpen,
                    positionOf(cell), start, SoundMaterial::Metal);
            }
        }
        for (const auto& plate : puzzle.lockPlates()) {
            const bool wasLocked = rules::isLockPlateEnabled(puzzle, before, plate);
            const bool locked = rules::isLockPlateEnabled(puzzle, after, plate);
            if (wasLocked != locked) {
                append(cues, locked ? GameplaySound::LockEngage : GameplaySound::LockRelease,
                    positionOf(plate.cell), start, SoundMaterial::Metal);
            }
        }
        for (const auto cell : puzzle.pressurePlates()) {
            if (!tileTypeIsLever(puzzle.plateAt(cell).value_or(TileType::Air))) continue;
            const bool wasOn = rules::isPressurePlateActive(puzzle, before, cell);
            const bool on = rules::isPressurePlateActive(puzzle, after, cell);
            if (wasOn != on) {
                append(cues, on ? GameplaySound::LeverOn : GameplaySound::LeverOff,
                    positionOf(cell), start, SoundMaterial::Metal);
            }
        }
        bool entered = false;
        bool left = false;
        for (const auto authoredEnd : puzzle.ends()) {
            const auto previousCell = rules::endCell(puzzle, before, authoredEnd);
            const auto currentCell = rules::endCell(puzzle, after, authoredEnd);
            const auto* previous = previousCell ? goalOccupant(before, *previousCell) : nullptr;
            const auto* current = currentCell ? goalOccupant(after, *currentCell) : nullptr;
            if (!previous && current && !entered) {
                const auto target = playerTarget(after, *current);
                append(cues, GameplaySound::GoalEnter, positionOf(*currentCell),
                    goalContactTime(action, target, *currentCell, start, end, true),
                    SoundMaterial::Stone, target, 0.8f);
                entered = true;
            } else if (previous && !current && !left) {
                const auto target = playerTarget(before, *previous);
                append(cues, GameplaySound::GoalLeave, positionOf(*previousCell),
                    goalContactTime(action, target, *previousCell, start, end, false),
                    SoundMaterial::Stone, target, 0.6f);
                left = true;
            }
        }
        for (std::size_t index = 0; index < before.movables.size(); ++index) {
            const auto& unit = before.movables[index];
            if (action.rotatedEmitters) {
                // A robot riding an emitter can turn halfway around without
                // reversing its patrol. Only the carrier makes a sound.
                if (!tileTypeIsBeamEmitter(unit.type) || unit.dead || unit.fallen) continue;
                const auto id = resolvedEntityId(EntityKind::Movable, unit.id, index);
                const auto* next = sameEntity<EntityKind::Movable>(after.movables, id);
                if (next && unit.quarterTurns != next->quarterTurns) {
                    append(cues, GameplaySound::RotatorTurn, positionOf(unit.cell), start,
                        SoundMaterial::Metal, EntityTarget { EntityKind::Movable, id });
                }
                continue;
            }
            if (!tileTypeIsRobot(unit.type) || unit.dead || unit.fallen) continue;
            const auto id = resolvedEntityId(EntityKind::Movable, unit.id, index);
            const auto* next = sameEntity<EntityKind::Movable>(after.movables, id);
            if (next && !next->dead && !next->fallen && next->cell == unit.cell &&
                ((next->quarterTurns + 8U - unit.quarterTurns -
                    rotatorTurn(puzzle, before, after, unit.cell)) % 4U) == 2U) {
                append(cues, GameplaySound::RobotReverse, positionOf(unit.cell), start,
                    SoundMaterial::Metal, EntityTarget { EntityKind::Movable, id }, 0.7f);
            }
        }
        for (std::size_t index = 0; index < before.players.size(); ++index) {
            const auto& bard = before.players[index];
            if (bard.dead || !bard.abilities(puzzle.character()).has(CharacterAbility::MovementAura)) continue;
            const auto id = resolvedEntityId(EntityKind::Player, bard.id, index);
            const auto* moved = sameEntity<EntityKind::Player>(after.players, id);
            const bool walking = std::ranges::any_of(action.presentation.animations, [&](const auto& track) {
                if (track.target != EntityTarget { EntityKind::Player, id }) return false;
                return std::ranges::any_of(track.segments, [&](const auto& segment) {
                    return (segment.use == AnimationUse::PlayerMove || segment.use == AnimationUse::PlayerPush ||
                        segment.use == AnimationUse::PlayerPull) && segment.startSeconds + epsilon >= start &&
                        segment.startSeconds < end;
                });
            });
            if (moved && walking && auraMovedUnit(puzzle, action, before, after, bard, *moved, start, end)) {
                append(cues, GameplaySound::BardMove, positionOf(bard.cell), start,
                    SoundMaterial::Unknown, EntityTarget { EntityKind::Player, id }, 0.75f);
            }
        }
        start = end;
    }
    platformCues(cues, puzzle, action);
    ladderCues(cues, puzzle, action);
}

} // namespace sokoban
