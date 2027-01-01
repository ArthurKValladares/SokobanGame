#include "engine/MechanismAudio.hpp"

#include "engine/Lookup.hpp"
#include "engine/MotionTracks.hpp"
#include "engine/SoundCues.hpp"
#include "engine/StateUnits.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace sokoban {
namespace {

class MechanismCues {
public:
    MechanismCues(std::vector<GameplaySoundCue>& cues, const Puzzle& puzzle, const ActionPlan& action,
        std::optional<EntityId> singer)
        : cues_(cues)
        , puzzle_(puzzle)
        , action_(action)
        , motions_(action.presentation.motions)
        , singer_(singer)
    {
    }

    // Physical control tracks preserve short strokes whose endpoint poses
    // match. Use their actual ordering and times, including a retraction that
    // finishes after its mechanical leg.
    void addPistonStrokes()
    {
        for (const auto& track : action_.presentation.controls) {
            if (!puzzle_.pistonAt(track.cell) || std::abs(track.to - track.from) < trackEpsilon) continue;
            addAt(track.cell, track.to > track.from ? GameplaySound::GateClose : GameplaySound::GateOpen,
                track.startSeconds);
        }
    }

    void addLeg(const ActionLeg& leg)
    {
        addSwitches(leg);
        addGoals(leg);
        if (action_.rotatedEmitters) addTurnedEmitters(leg);
        else addReversedRobots(leg);
        addBards(leg);
    }

    void addPlatforms()
    {
        for (const auto& motion : motions_) {
            const bool cart = motion.target.kind == EntityKind::Minecart;
            if ((!cart && motion.target.kind != EntityKind::Elevator) ||
                motion.durationSeconds <= trackEpsilon || length(motion.to - motion.from) <= trackEpsilon) {
                continue;
            }
            if (std::ranges::none_of(motions_, [&](const auto& other) { return leadsInto(other, motion); })) {
                add(motion.target, cart ? GameplaySound::MinecartDepart : GameplaySound::ElevatorDepart,
                    motion.from, motion.startSeconds);
            }
            if (std::ranges::none_of(motions_, [&](const auto& other) { return leadsInto(motion, other); })) {
                add(motion.target, cart ? GameplaySound::MinecartArrive : GameplaySound::ElevatorArrive,
                    motion.to, endOf(motion));
            }
            const GridPosition3 from = nearestCell(motion.from);
            if (cart && length(toVec3(from) - motion.from) < trackEpsilon &&
                puzzle_.tileAt(from) == TileType::MinecartGate) {
                // MinecartGateVisuals holds the boom fully raised until the
                // cart centre is half a tile away, then lowers it as the rear
                // clears.
                const float distance = length(motion.to - motion.from);
                add(motion.target, GameplaySound::MinecartGateClose, motion.from,
                    motion.startSeconds + motion.durationSeconds * std::min(0.5f / distance, 1.0f));
            }
        }
    }

    // Two steps for every rung-high layer a hero climbs by itself.
    void addLadders()
    {
        for (const auto& motion : motions_) {
            const Vec3 delta = motion.to - motion.from;
            const float vertical = std::abs(delta.z);
            const bool up = delta.z > 0.0f;
            const Vec3 foot = up ? motion.from : motion.to;
            if (motion.target.kind != EntityKind::Player || motion.durationSeconds <= trackEpsilon ||
                motion.teleport || motion.arcHeight > trackEpsilon || vertical < trackEpsilon ||
                puzzle_.tileAt(nearestCell(foot)) != TileType::Ladder || carried(motion, motions_)) {
                continue;
            }
            const float horizontal = std::abs(delta.x) + std::abs(delta.y);
            const float distance = vertical + horizontal;
            const float climbStart = motion.startSeconds +
                (up ? 0.0f : motion.durationSeconds * horizontal / distance);
            const float climbSeconds = motion.durationSeconds * vertical / distance;
            const int steps = std::max(1, static_cast<int>(std::ceil(vertical * 2.0f)));
            for (int step = 0; step < steps; ++step) {
                const float fraction = (static_cast<float>(step) + 0.5f) / static_cast<float>(steps);
                add(motion.target, GameplaySound::LadderStep,
                    { foot.x, foot.y, motion.from.z + delta.z * fraction },
                    climbStart + climbSeconds * fraction, SoundMaterial::Wood, 0.55f);
            }
        }
    }

private:
    void add(std::optional<EntityTarget> entity, GameplaySound sound, Vec3 position, float time,
        SoundMaterial material = SoundMaterial::Metal, float intensity = 1.0f)
    {
        appendUnique(cues_, {
            .sound = sound,
            .triggerSeconds = time,
            .source = { .position = position, .entity = entity, .material = material, .intensity = intensity },
        });
    }

    void addAt(GridPosition3 cell, GameplaySound sound, float time)
    {
        add(std::nullopt, sound, toVec3(cell), time);
    }

    // One track picks up where the other left off.
    [[nodiscard]] static bool leadsInto(const ActionMotionTrack& earlier, const ActionMotionTrack& later)
    {
        return &earlier != &later && earlier.target == later.target &&
            std::abs(endOf(earlier) - later.startSeconds) < trackEpsilon &&
            length(earlier.to - later.from) < trackEpsilon;
    }

    // Everything on the board that the leg leaves switched the other way.
    void addSwitches(const ActionLeg& leg)
    {
        const auto addEdge = [&](GridPosition3 cell, bool was, bool is, GameplaySound on, GameplaySound off) {
            if (was != is) addAt(cell, is ? on : off, leg.startSeconds);
        };
        for (std::size_t index = 0; index < puzzle_.pistons().size(); ++index) {
            const GridPosition3 cell = puzzle_.pistons()[index].cell;
            // Callers reconstructing an older endpoint-only action still
            // receive its single mechanical edge when no track was stored.
            if (contains(action_.presentation.controls, cell, &ActionControlTrack::cell)) continue;
            const auto extended = [&](const GameState& state) {
                return index < state.pistons.size() && state.pistons[index].extended;
            };
            addEdge(cell, extended(leg.before), extended(leg.after),
                GameplaySound::GateClose, GameplaySound::GateOpen);
        }
        for (const auto& plate : puzzle_.lockPlates()) {
            addEdge(plate.cell, rules::isLockPlateEnabled(puzzle_, leg.before, plate),
                rules::isLockPlateEnabled(puzzle_, leg.after, plate),
                GameplaySound::LockEngage, GameplaySound::LockRelease);
        }
        for (const GridPosition3 cell : puzzle_.pressurePlates()) {
            if (!tileTypeIsLever(puzzle_.plateAt(cell).value_or(TileType::Air))) continue;
            addEdge(cell, rules::isPressurePlateActive(puzzle_, leg.before, cell),
                rules::isPressurePlateActive(puzzle_, leg.after, cell),
                GameplaySound::LeverOn, GameplaySound::LeverOff);
        }
    }

    // ------------------------------------------------------------------- Goals

    struct GoalOccupant {
        EntityTarget hero;
        GridPosition3 cell {};
    };

    [[nodiscard]] std::optional<GoalOccupant> occupantOf(const GameState& state, GridPosition3 end) const
    {
        const auto cell = rules::endCell(puzzle_, state, end);
        const auto hero = cell ? rules::liveIndexAt(state.players, *cell) : std::nullopt;
        return hero ? std::optional(GoalOccupant { rules::targetAt(state.players, *hero), *cell })
                    : std::nullopt;
    }

    // One sound for all the heroes that arrive on goals together, and one for
    // all that leave.
    void addGoals(const ActionLeg& leg)
    {
        bool entered = false;
        bool left = false;
        for (const auto end : puzzle_.ends()) {
            const auto previous = occupantOf(leg.before, end);
            const auto current = occupantOf(leg.after, end);
            if (!previous && current && !std::exchange(entered, true)) {
                add(current->hero, GameplaySound::GoalEnter, toVec3(current->cell),
                    goalContactSeconds(leg, *current, true), SoundMaterial::Stone, 0.8f);
            } else if (previous && !current && !std::exchange(left, true)) {
                add(previous->hero, GameplaySound::GoalLeave, toVec3(previous->cell),
                    goalContactSeconds(leg, *previous, false), SoundMaterial::Stone, 0.6f);
            }
        }
    }

    [[nodiscard]] float goalContactSeconds(
        const ActionLeg& leg, const GoalOccupant& occupant, bool arriving) const
    {
        std::optional<float> earliest;
        for (const auto& track : motions_) {
            const float contact = arriving ? endOf(track) : track.startSeconds;
            const Vec3 position = arriving ? track.to : track.from;
            if (track.target != occupant.hero || track.startSeconds + trackEpsilon < leg.startSeconds ||
                contact > leg.endSeconds + trackEpsilon ||
                length(position - toVec3(occupant.cell)) > trackEpsilon) {
                continue;
            }
            earliest = std::min(earliest.value_or(contact), contact);
        }
        return earliest.value_or(arriving ? leg.endSeconds : leg.startSeconds);
    }

    // ------------------------------------------------------- Emitters and robots

    // A robot riding an emitter can turn halfway around without reversing its
    // patrol. Only the carrier makes a sound.
    void addTurnedEmitters(const ActionLeg& leg)
    {
        rules::forEachPair(leg.before.movables, leg.after.movables,
            [&](std::size_t index, const auto& before, const auto& after) {
                if (tileTypeIsBeamEmitter(before.type) && rules::isLive(before) &&
                    (before.quarterTurns != after.quarterTurns || before.type != after.type)) {
                    add(rules::targetAt(leg.before.movables, index), GameplaySound::RotatorTurn,
                        toVec3(before.cell), leg.startSeconds);
                }
            });
    }

    void addReversedRobots(const ActionLeg& leg)
    {
        rules::forEachPair(leg.before.movables, leg.after.movables,
            [&](std::size_t index, const auto& before, const auto& after) {
                if (!tileTypeIsRobot(before.type) || !rules::isLive(before) || !rules::isLive(after) ||
                    before.cell != after.cell) {
                    return;
                }
                const int turns = after.quarterTurns - before.quarterTurns - rotatorTurns(leg, before.cell);
                if ((turns + 8) % 4 != 2) return;
                add(rules::targetAt(leg.before.movables, index), GameplaySound::RobotReverse,
                    toVec3(before.cell), leg.startSeconds, SoundMaterial::Metal, 0.7f);
            });
    }

    // How far a rotator plate in `cell` turned what stands on it.
    [[nodiscard]] int rotatorTurns(const ActionLeg& leg, GridPosition3 cell) const
    {
        const auto* rotator = findIn(puzzle_.rotators(), cell, &Puzzle::Rotator::cell);
        if (!rotator || rules::isRotatorEngaged(puzzle_, leg.before, *rotator) ||
            !rules::isRotatorEngaged(puzzle_, leg.after, *rotator) ||
            !rules::isPressurePlateActive(puzzle_, leg.after, cell)) {
            return 0;
        }
        return puzzle_.plateAt(cell) == TileType::RotatorClockwise ? 1 : 3;
    }

    // ------------------------------------------------------------------- Bards

    void addBards(const ActionLeg& leg)
    {
        rules::forEachPair(leg.before.players, leg.after.players,
            [&](std::size_t index, const auto& bard, const auto& moved) {
                const EntityTarget target = rules::targetAt(leg.before.players, index);
                if (commandsAura(leg, index) && walks(target, leg) && auraMovedUnit(leg, target, bard, moved)) {
                    add(target, GameplaySound::BardMove, toVec3(bard.cell), leg.startSeconds,
                        SoundMaterial::Unknown, 0.75f);
                }
            });
    }

    [[nodiscard]] bool commandsAura(const ActionLeg& leg, std::size_t index) const
    {
        const GameState::Player& hero = leg.before.players[index];
        return !hero.dead && (!singer_ || rules::playerControllerId(leg.before, index) == *singer_) &&
            hero.abilities(puzzle_.character()).has(CharacterAbility::MovementAura);
    }

    // Whether the hero starts to walk, push or pull during the leg.
    [[nodiscard]] bool walks(EntityTarget hero, const ActionLeg& leg) const
    {
        const auto* track = findIn(action_.presentation.animations, hero, &ActionAnimationTrack::target);
        return track && std::ranges::any_of(track->segments, [&](const auto& segment) {
            return (segment.use == AnimationUse::PlayerMove || segment.use == AnimationUse::PlayerPush ||
                       segment.use == AnimationUse::PlayerPull) &&
                segment.startSeconds + trackEpsilon >= leg.startSeconds &&
                segment.startSeconds < leg.endSeconds;
        });
    }

    [[nodiscard]] static std::optional<MoveDirection> headingOf(Vec3 travel)
    {
        const bool alongX = std::abs(travel.x) > trackEpsilon;
        const bool alongY = std::abs(travel.y) > trackEpsilon;
        if (alongX == alongY) return std::nullopt;
        if (alongX) return travel.x > 0.0f ? MoveDirection::Right : MoveDirection::Left;
        return travel.y > 0.0f ? MoveDirection::Down : MoveDirection::Up;
    }

    // The way a unit first travels in the leg.
    [[nodiscard]] std::optional<MoveDirection> headingIn(
        const ActionLeg& leg, EntityTarget target, GridPosition3 from, GridPosition3 to) const
    {
        const ActionMotionTrack* first = nullptr;
        for (const auto& track : motions_) {
            if (track.target == target && track.startSeconds + trackEpsilon >= leg.startSeconds &&
                track.startSeconds < leg.endSeconds && headingOf(track.to - track.from) &&
                (!first || track.startSeconds < first->startSeconds)) {
                first = &track;
            }
        }
        return headingOf(first ? first->to - first->from : toVec3(to) - toVec3(from));
    }

    [[nodiscard]] static bool inAura(GridPosition3 bard, GridPosition3 unit)
    {
        return std::abs(unit.x - bard.x) <= 2 && std::abs(unit.y - bard.y) <= 2 &&
            std::abs(unit.z - bard.z) <= 1;
    }

    // The way a bard that acts in this leg leads the units around it.
    [[nodiscard]] std::optional<MoveDirection> ledDirection(const ActionLeg& leg, EntityTarget target,
        const GameState::Player& bard, const GameState::Player& after) const
    {
        const bool moved = xy(after.cell) != xy(bard.cell);
        const bool spentMomentum = bard.sliding && after.sliding != bard.sliding && !after.dead;
        const bool turned = after.facing != bard.facing && !after.dead;
        if (!moved && !spentMomentum && !turned) return std::nullopt;
        const auto direction = bard.sliding ? bard.sliding : headingIn(leg, target, bard.cell, after.cell);
        return !direction && turned ? action_.facingDirection : direction;
    }

    // Rules give an uncontested bard pulse priority over the unit's own
    // momentum, conveyor and patrol. Opposing bards cancel that priority,
    // allowing ordinary momentum or belt motion to continue.
    [[nodiscard]] bool contested(const ActionLeg& leg, GridPosition3 cell, MoveDirection direction) const
    {
        bool opposed = false;
        rules::forEachPair(leg.before.players, leg.after.players,
            [&](std::size_t index, const auto& bard, const auto& after) {
                if (opposed || !commandsAura(leg, index) || !inAura(bard.cell, cell) ||
                    rules::isUnitLocked(puzzle_, leg.before, bard.cell)) {
                    return;
                }
                const auto led = ledDirection(leg, rules::targetAt(leg.before.players, index), bard, after);
                opposed = led && *led != direction;
            });
        return opposed;
    }

    [[nodiscard]] bool auraMovedUnit(const ActionLeg& leg, EntityTarget target,
        const GameState::Player& bard, const GameState::Player& moved) const
    {
        const GameState& state = leg.before;
        const auto direction = bard.sliding ? bard.sliding : headingIn(leg, target, bard.cell, moved.cell);
        if (!direction || rules::isUnitLocked(puzzle_, state, bard.cell)) return false;
        bool found = false;
        const auto look = [&](const auto& units, const auto& unitsAfter) {
            rules::forEachPair(units, unitsAfter, [&](std::size_t index, const auto& unit, const auto& after) {
                found = found || (rules::isLive(unit) && inAura(bard.cell, unit.cell) &&
                    !rules::isUnitLocked(puzzle_, state, unit.cell) && !stoppedByCurrent(state, unit) &&
                    headingIn(leg, rules::targetAt(units, index), unit.cell, after.cell) == direction &&
                    !contested(leg, unit.cell, *direction));
            });
        };
        look(state.movables, leg.after.movables);
        look(state.enemies, leg.after.enemies);
        return found;
    }

    // This interception precedes bard priority in the rules: a saved leaf
    // impulse on an exposed current is cleared before the unit can move.
    template <rules::Unit T>
    [[nodiscard]] bool stoppedByCurrent(const GameState& state, const T& unit) const
    {
        if constexpr (requires { unit.type; }) {
            return unit.type == TileType::LilyPad && unit.sliding &&
                rules::waterStreamDirectionAt(puzzle_, unit.cell) &&
                !rules::fallenMovableAt(state, unit.cell) &&
                !rules::conveyorDirectionForTile(puzzle_.tileAt(unit.cell));
        } else {
            return false;
        }
    }

    std::vector<GameplaySoundCue>& cues_;
    const Puzzle& puzzle_;
    const ActionPlan& action_;
    std::span<const ActionMotionTrack> motions_;
    std::optional<EntityId> singer_;
};

} // namespace

void appendMechanismSoundCues(std::vector<GameplaySoundCue>& cues,
    const Puzzle& puzzle, const ActionPlan& action, std::span<const ActionLeg> legs,
    std::optional<EntityId> singer)
{
    if (action.reversed) return;
    MechanismCues mechanisms(cues, puzzle, action, singer);
    mechanisms.addPistonStrokes();
    for (const ActionLeg& leg : legs) mechanisms.addLeg(leg);
    mechanisms.addPlatforms();
    mechanisms.addLadders();
}

} // namespace sokoban
