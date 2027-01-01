#include "engine/GameplayPresentation.hpp"

#include "engine/Beams.hpp"
#include "engine/EntityPose.hpp"
#include "engine/GameplayConfig.hpp"
#include "engine/Lookup.hpp"
#include "engine/MotionTracks.hpp"
#include "engine/PresentationTransactionBuilder.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

// Works out what an action looks like: when every unit moves, what the heroes
// and enemies are animated doing, and when every plate, gate and piston
// travels. The result is recorded with the action, and both playback and undo
// only sample it.
namespace sokoban {
namespace {

using PortalTransits = std::vector<rules::PortalTransit>;

// ------------------------------------------------------- Plates, gates, pistons

// Records the travel of everything mechanical that one leg switches.
class ControlTracks {
public:
    ControlTracks(ActionPresentationTimeline& timeline, const Puzzle& puzzle, const ActionLeg& leg,
        std::span<const GridPosition3> pulsedButtons)
        : timeline_(timeline)
        , puzzle_(puzzle)
        , leg_(leg)
        , boarded_(boardingState(leg.before, leg.after, leg.platforms, leg.lightMoves))
        , pulsedButtons_(pulsedButtons)
    {
    }

    void append()
    {
        puzzle_.forEachSignalCell([&](GridPosition3 cell) { appendPlate(cell); });
        for (const auto& gate : puzzle_.gates()) appendGate(gate);
        const std::size_t pistons = std::min({ puzzle_.pistons().size(),
            leg_.before.pistons.size(), leg_.after.pistons.size() });
        for (std::size_t index = 0; index < pistons; ++index) appendPiston(index);
    }

private:
    static constexpr float pressureTravelSeconds = 0.12f;
    static constexpr float leverTravelSeconds = 0.22f;
    static constexpr float buttonPressSeconds = 0.07f;
    static constexpr float buttonReleaseStartSeconds = 0.10f;
    static constexpr float buttonReleaseSeconds = 0.12f;

    void add(GridPosition3 cell, bool from, bool to, float start, float duration)
    {
        timeline_.controls.push_back({ cell, from ? 1.0f : 0.0f, to ? 1.0f : 0.0f, start, duration });
        timeline_.durationSeconds = std::max(timeline_.durationSeconds, start + duration);
    }

    // Something a foot switches, within the `duration` of the foot's movement.
    // An inverted gate closes on the press that opens the others.
    void addPressureEdge(GridPosition3 cell, bool wasActive, bool active,
        float start, float duration, bool inverted = false)
    {
        if (wasActive == active) return;
        const float travel = duration > 0.0f
            ? std::min(pressureTravelSeconds, duration)
            : pressureTravelSeconds;
        // A departing foot releases early; an arriving foot presses near the
        // end of its movement.
        const bool pressed = active != inverted;
        float edgeStart = start + (pressed ? std::max(duration - travel, 0.0f) : 0.0f);
        // Reflection has no mechanical travel time. Give its pressure edges
        // visible travel too, and keep an instantaneous boarding press/release
        // in order instead of putting both at time zero.
        for (const ActionControlTrack& previous : timeline_.controls) {
            if (previous.cell == cell) {
                edgeStart = std::max(edgeStart, previous.startSeconds + previous.durationSeconds);
            }
        }
        add(cell, wasActive, active, edgeStart, travel);
    }

    [[nodiscard]] bool plateActive(const GameState& state, GridPosition3 cell) const
    {
        return rules::isPressurePlateActive(puzzle_, state, cell);
    }

    void appendPlate(GridPosition3 cell)
    {
        const TileType tile = puzzle_.plateAt(cell).value_or(TileType::Air);
        const bool was = plateActive(leg_.before, cell);
        const bool is = plateActive(leg_.after, cell);
        if (tileTypeIsButton(tile)) {
            // Each Activate is a fresh physical cycle, including consecutive
            // pulses whose logical before/after states are identical.
            if (!contains(pulsedButtons_, cell)) return;
            add(cell, false, true, 0.0f, buttonPressSeconds);
            add(cell, true, false, buttonReleaseStartSeconds, buttonReleaseSeconds);
        } else if (tileTypeIsLever(tile)) {
            if (was != is) add(cell, was, is, 0.0f, leverTravelSeconds);
        } else {
            const bool pressedAtBoarding = plateActive(boarded_, cell);
            addPressureEdge(cell, was, pressedAtBoarding, 0.0f, leg_.stepSeconds);
            addPressureEdge(cell, pressedAtBoarding, is, leg_.stepSeconds, leg_.platformSeconds);
        }
    }

    // Records effective openness on the leg that changes it: a slide can cross
    // a plate and leave it again before the action commits.
    void appendGate(const Puzzle::Gate& gate)
    {
        const auto edge = [&](const GameState& from, const GameState& to, float start, float duration) {
            const bool wasOpen = rules::isGateOpen(puzzle_, from, gate);
            const bool open = rules::isGateOpen(puzzle_, to, gate);
            if (wasOpen == open) return;
            if (gate.lifts && !open && duration > 0.0f) {
                // It takes as long to come up as what it takes along.
                add(gate.cell, wasOpen, open, start, duration);
                return;
            }
            const bool pressureChanged = std::ranges::any_of(gate.pressurePlates, [&](GridPosition3 cell) {
                return puzzle_.plateAt(cell) == TileType::PressurePlate &&
                    plateActive(from, cell) != plateActive(to, cell);
            });
            if (pressureChanged) {
                addPressureEdge(gate.cell, wasOpen, open, start, duration, gate.startOpen);
            } else {
                // Others, including stationary red unlocks, use the whole step.
                add(gate.cell, wasOpen, open, start, duration);
            }
        };
        if (!pulsedButtons_.empty()) {
            GameState powered = boarded_;
            powered.activeButtons.assign(pulsedButtons_.begin(), pulsedButtons_.end());
            edge(leg_.before, powered, 0.0f, buttonPressSeconds);
            edge(powered, leg_.after,
                std::max(leg_.stepSeconds + leg_.platformSeconds, buttonReleaseStartSeconds),
                buttonReleaseSeconds);
            return;
        }
        edge(leg_.before, boarded_, 0.0f, leg_.stepSeconds);
        if (!leg_.platforms.empty()) {
            edge(boarded_, leg_.after, leg_.stepSeconds, leg_.platformSeconds);
        }
    }

    // Recorded transitions include a successful shove that releases its own
    // source and retracts before the rule step ends, which the endpoint states
    // cannot show. A jammed head has no transition to draw. Older recordings
    // and callers without transitions keep the path between the endpoints.
    void appendPiston(std::size_t index)
    {
        const GridPosition3 cell = puzzle_.pistons()[index].cell;
        // The working stroke overlaps the unit's mechanical travel; another
        // transition of this head follows with visible travel.
        const float workingStroke = std::max(leg_.stepSeconds, pistonTravelSeconds);
        bool pose = leg_.before.pistons[index].extended;
        bool recorded = false;
        float start = 0.0f;
        for (const auto& change : leg_.pistonChanges) {
            if (change.cell != cell) continue;
            recorded = true;
            if (change.extended == pose) continue;
            const float travel = start == 0.0f ? workingStroke : pistonTravelSeconds;
            add(cell, pose, change.extended, start, travel);
            start += travel;
            pose = change.extended;
        }
        const bool extended = leg_.after.pistons[index].extended;
        if (!recorded && pose != extended) add(cell, pose, extended, 0.0f, workingStroke);
    }

    ActionPresentationTimeline& timeline_;
    const Puzzle& puzzle_;
    const ActionLeg& leg_;
    // Occupancy once everyone has walked, before the platforms set off.
    GameState boarded_;
    std::span<const GridPosition3> pulsedButtons_;
};

// ------------------------------------------------------------------ One leg

// One unit over a leg: it walks from its cell to `walkedTo` and is carried the
// rest of the way when a platform took it along.
template <rules::Unit T>
struct UnitStep {
    std::size_t index = 0;
    EntityTarget target;
    const T& before;
    const T& after;
    const PlatformMove* ride = nullptr;
    // Or light took it on from the platform that lifted it.
    const rules::LightMove* lift = nullptr;
    // What light and pistons did to it on its way, and once light had taken it
    // from a platform.
    std::vector<rules::LightMove> jumps;
    std::vector<rules::LightMove> jumpsAfterLift;
    GridPosition3 walkedTo {};
    Vec3 from {};
    Vec3 to {};
    // Falls off the board, or lies there already.
    bool lost = false;

    [[nodiscard]] bool moves() const { return gridDistance(from, to) > trackEpsilon || !jumps.empty(); }
    [[nodiscard]] bool raisedByPiston() const { return !jumps.empty() && !jumps.front().color; }
};

class LegTimeline {
public:
    // `transits` are the recorded portal crossings of the leg, or null for a
    // caller that has none, whose crossings are read off the board.
    LegTimeline(const GameplayPresentation& shown, const AnimationCatalog* catalog,
        const Puzzle* puzzle, const ActionPlan& action, const ActionLeg& leg,
        const PortalTransits* transits, std::span<const rules::CrystalChange> crystalChanges,
        bool firstLeg)
        : shown_(shown)
        , puzzle_(puzzle)
        , action_(action)
        , leg_(leg)
        , before_(leg.before)
        , after_(leg.after)
        , transits_(transits)
        , crystalChanges_(crystalChanges)
        , pushing_(firstLeg && action.playerPushing)
        , pulling_(firstLeg && action.playerPulling)
        , running_(action.playerRunning)
        , walks_(firstLeg && action.facingDirection && !action.reversed)
        , catalog_(catalog)
        , builder_(catalog)
    {
        // Walking pushes carry a heading. Stationary Force Push is part of
        // Activate; recover its exact participants from the same pure preview.
        if (puzzle && pushing_ && !action.facingDirection) {
            forced_ = rules::previewActivation(*puzzle, before_);
        }
        findTeleports();
        findSwaps();
    }

    [[nodiscard]] ActionPresentationTimeline build(std::span<const GridPosition3> pulsedButtons)
    {
        rules::forEachPair(before_.players, after_.players, [&](std::size_t index, const auto&, const auto& after) {
            addHero(stepOf(before_.players, index, after));
        });
        rules::forEachPair(before_.movables, after_.movables, [&](std::size_t index, const auto&, const auto& after) {
            addMovable(stepOf(before_.movables, index, after));
        });
        for (const PlatformMove& move : leg_.platforms) {
            addPlatformTravel(move.target, move, toVec3(move.from), toVec3(move.to));
        }
        rules::forEachPair(before_.enemies, after_.enemies, [&](std::size_t index, const auto&, const auto& after) {
            addEnemy(stepOf(before_.enemies, index, after));
        });
        rules::forEachPair(before_.players, after_.players, [&](std::size_t index, const auto& before, const auto& after) {
            if (!before.dead && after.dead && !lostToVoid(after_, after)) addDeath(index, after.drowned);
        });

        ActionPresentationTimeline timeline = builder_.build();
        // A cast without translation still needs a clock, also retained for undo.
        if (action_.rotatedEmitters) {
            timeline.durationSeconds = std::max(timeline.durationSeconds, leg_.stepSeconds);
        }
        if (puzzle_) ControlTracks(timeline, *puzzle_, leg_, pulsedButtons).append();
        return timeline;
    }

private:
    // ------------------------------------------------------------ Where units go

    template <rules::Unit T>
    [[nodiscard]] UnitStep<T> stepOf(const std::vector<T>& units, std::size_t index, const T& after) const
    {
        const T& before = units[index];
        const EntityTarget target = rules::targetAt(units, index);
        const auto* lift = liftOf(leg_.lightMoves, target);
        const PlatformMove* ride = lift ? nullptr : rideOf(leg_.platforms, before.cell, after.cell);
        const GridPosition3 walkedTo =
            lift ? lift->from : ride ? boardingCell(*ride, after.cell) : after.cell;
        std::vector<rules::LightMove> jumps, jumpsAfterLift;
        for (const auto& move : leg_.lightMoves) {
            if (move.target != target || &move == lift) continue;
            (lift && &move > lift ? jumpsAfterLift : jumps).push_back(move);
        }
        return {
            .index = index,
            .target = target,
            .before = before,
            .after = after,
            .ride = ride,
            .lift = lift,
            .jumps = std::move(jumps),
            .jumpsAfterLift = std::move(jumpsAfterLift),
            .walkedTo = walkedTo,
            .from = restPosition(before_, before),
            .to = lift ? toVec3(walkedTo) : restPosition(after_, after, walkedTo),
            .lost = lostToVoid(after_, after),
        };
    }

    [[nodiscard]] GridPosition3 heroWalkedTo(std::size_t index) const
    {
        const auto& before = before_.players[index];
        const auto* after = rules::findUnit(after_.players, rules::idAt(before_.players, index), index);
        return after ? stepOf(before_.players, index, *after).walkedTo : before.cell;
    }

    // ---------------------------------------------------------------- Teleports

    // The color of the beam that boosts each hero across this leg, if one does.
    void findTeleports()
    {
        teleports_.resize(before_.players.size());
        for (std::size_t index = 0; index < teleports_.size(); ++index) {
            teleports_[index] = launched(rules::idAt(before_.players, index), before_.players[index].cell, heroWalkedTo(index))
                ? std::optional(BeamColor::Blue) : forcedJump(before_.players[index].cell, heroWalkedTo(index));
            if (!teleports_[index]) teleports_[index] = ownTeleport(index);
            if (!teleports_[index]) teleports_[index] = lightJump(before_.players, index, heroWalkedTo(index));
        }
        // A stack follows its carrier through the same discontinuity, including
        // heroes with ordinary step distance riding above the boosted hero.
        for (bool changed = true; changed;) {
            changed = false;
            for (std::size_t index = 0; index < teleports_.size(); ++index) {
                if (teleports_[index]) continue;
                teleports_[index] = carriersTeleport(before_.players[index].cell, heroWalkedTo(index));
                changed |= teleports_[index].has_value();
            }
        }
    }

    // A hero that took the step itself, further than walking goes.
    [[nodiscard]] std::optional<BeamColor> ownTeleport(std::size_t index) const
    {
        const auto& hero = before_.players[index];
        const GridPosition3 to = heroWalkedTo(index);
        if (!puzzle_ || hero.dead || to == hero.cell) return std::nullopt;
        if (action_.facingDirection && !hero.sliding) {
            const auto attempted =
                rules::heroMovementTarget(*puzzle_, before_, index, *action_.facingDirection);
            if (attempted.teleportBeam && xy(attempted.cell) == xy(to) && isPresentAfter(index) &&
                !shovedByAnotherHero(index)) {
                return attempted.teleportBeam;
            }
        }
        const bool strides = gridDistance(xy(hero.cell), xy(to)) > 1 && !crossesPortal(before_.players, index, to) &&
            rules::heroStepDistance(*puzzle_, before_, index) > 1;
        return strides ? std::optional(BeamColor::Orange) : std::nullopt;
    }

    [[nodiscard]] bool isPresentAfter(std::size_t index) const
    {
        return rules::findUnit(after_.players, rules::idAt(before_.players, index), index) != nullptr;
    }

    template <rules::Unit T>
    [[nodiscard]] bool crossesPortal(const std::vector<T>& units, std::size_t index, GridPosition3 to) const
    {
        const T& unit = units[index];
        if (transits_) {
            return contains(*transits_, rules::targetAt(units, index), &rules::PortalTransit::target);
        }
        const auto direction = unit.sliding ? unit.sliding : action_.facingDirection;
        const auto crossing = direction
            ? puzzle_->portalCrossing(unit.cell, rules::directionOffset(*direction))
            : std::nullopt;
        return crossing && xy(crossing->exit) == xy(to);
    }

    // The light that sent a unit something else moved past the next cell: orange
    // lengthens the step and pink takes it to the end of the beam. A Witch that
    // trades places with a unit also moves it further than that.
    template <rules::Unit T>
    [[nodiscard]] std::optional<BeamColor> lightJump(
        const std::vector<T>& units, std::size_t index, GridPosition3 to) const
    {
        const T& unit = units[index];
        const rules::UnitAt at { rules::targetAt(units, index).kind, index };
        if (!puzzle_ || !rules::isLive(unit) || !rules::unitIsOrganic(before_, at) ||
            xy(unit.cell) == xy(to) || crossesPortal(units, index, to)) {
            return std::nullopt;
        }
        bool swapped = false;
        rules::forEachPair(before_.players, after_.players, [&](std::size_t, const auto& hero, const auto& moved) {
            swapped = swapped || (xy(hero.cell) == xy(to) && xy(moved.cell) == xy(unit.cell));
        });
        const bool far = gridDistance(xy(unit.cell), xy(to)) > 1;
        if (far && swapped) return std::nullopt;
        for (const auto direction : { MoveDirection::Up, MoveDirection::Right,
                 MoveDirection::Down, MoveDirection::Left }) {
            const auto end = rules::unitTeleportTarget(*puzzle_, before_, at, direction);
            if (end && xy(end->cell) == xy(to)) return BeamColor::Pink;
        }
        return far && rules::unitStepDistance(*puzzle_, before_, at) > 1
            ? std::optional(BeamColor::Orange) : std::nullopt;
    }

    // Only the group that took input pushes. A hero that another control
    // group's hero stepped in behind, taking the cell it left, was shoved
    // along: it moves, but the push is not its own.
    [[nodiscard]] bool shovedByAnotherHero(std::size_t index) const
    {
        const GridPosition3 from = before_.players[index].cell;
        const auto* after = rules::findUnit(after_.players, rules::idAt(before_.players, index), index);
        const auto direction = after ? stepDirection(xy(from), xy(after->cell)) : std::nullopt;
        if (!direction) return false;
        for (std::size_t other = 0; other < before_.players.size(); ++other) {
            const auto& pusher = before_.players[other];
            const GridPosition3 pushed = puzzle_
                ? rules::heroMovementTarget(*puzzle_, before_, other, *direction).cell
                : rules::movementTarget(pusher.cell, *direction);
            if (pusher.dead || pushed != from ||
                rules::playerControllerId(before_, other) == rules::playerControllerId(before_, index)) {
                continue;
            }
            const auto* pusherAfter =
                rules::findUnit(after_.players, rules::idAt(before_.players, other), other);
            return pusherAfter && xy(pusherAfter->cell) == xy(from);
        }
        return false;
    }

    // The direction of a step to a cell beside this one.
    [[nodiscard]] static std::optional<MoveDirection> stepDirection(GridPosition from, GridPosition to)
    {
        for (const auto direction : { MoveDirection::Up, MoveDirection::Right,
                 MoveDirection::Down, MoveDirection::Left }) {
            const GridPosition offset = rules::directionOffset(direction);
            if (GridPosition { from.x + offset.x, from.y + offset.y } == to) return direction;
        }
        return std::nullopt;
    }

    // Force Push sends it more than one cell, over what is between.
    [[nodiscard]] bool launched(EntityId id, GridPosition3 before, GridPosition3 after) const
    {
        return forced_ && contains(forced_->forcePushedUnits, id) && gridDistance(xy(before), xy(after)) > 1;
    }

    // What rides on a movable that Force Push sends more than one cell jumps
    // with it.
    [[nodiscard]] std::optional<BeamColor> forcedJump(GridPosition3 before, GridPosition3 after) const
    {
        if (!forced_ || gridDistance(xy(before), xy(after)) <= 1) return std::nullopt;
        std::optional<BeamColor> jump;
        rules::forEachPair(before_.movables, after_.movables,
            [&](std::size_t index, const auto& carrier, const auto& carrierAfter) {
                if (rules::isLive(carrier) && xy(carrier.cell) == xy(before) && carrier.cell.z < before.z &&
                    contains(forced_->forcePushedUnits, rules::idAt(before_.movables, index)) &&
                    carrierAfter.cell - carrier.cell == after - before) {
                    jump = BeamColor::Blue;
                }
            });
        return jump;
    }

    // The jump of whatever carries a unit: a hero, or a lit movable anywhere
    // below it in the stack.
    [[nodiscard]] std::optional<BeamColor> carriersTeleport(GridPosition3 before, GridPosition3 after) const
    {
        if (xy(before) != xy(after)) {
            std::optional<BeamColor> jump;
            rules::forEachPair(before_.movables, after_.movables,
                [&](std::size_t index, const auto& carrier, const auto& carrierAfter) {
                    if (!jump && xy(carrier.cell) == xy(before) && carrier.cell.z < before.z &&
                        xy(carrierAfter.cell) == xy(after)) {
                        jump = lightJump(before_.movables, index, carrierAfter.cell);
                    }
                });
            if (jump) return jump;
        }
        const auto carrier = puzzle_ ? rules::carryingPlayer(*puzzle_, before_, before) : std::nullopt;
        if (!carrier || !teleports_[*carrier]) return std::nullopt;
        const GridPosition3 travel = heroWalkedTo(*carrier) - before_.players[*carrier].cell;
        return xy(after - before) == xy(travel) ? teleports_[*carrier] : std::nullopt;
    }

    // ------------------------------------------------------------------- Motion

    // One straight stretch. Returns when it leaves the level of the ledge, as
    // units move horizontally before descending.
    float addStretch(EntityTarget target, Vec3 from, Vec3 to, float start, float duration, float arcHeight,
        bool swap = false)
    {
        builder_.addMotion({ .target = target, .from = from, .to = to,
            .startSeconds = start, .durationSeconds = duration, .arcHeight = arcHeight, .swap = swap });
        const float drop = std::max(from.z - to.z, 0.0f);
        return start + duration * (1.0f - drop / std::max(gridDistance(from, to), 0.001f));
    }

    // How high a unit that jumps through light comes out, before it falls. Pink
    // light can end on another layer than it started on.
    template <rules::Unit T>
    [[nodiscard]] float arrivalHeight(const UnitStep<T>& step, BeamColor color) const
    {
        const float lowest = step.jumps.empty() ? step.to.z : 0.0f;
        const float level = std::max(step.from.z, lowest);
        if (!puzzle_ || color != BeamColor::Pink) return level;
        // What a lit unit carries comes out above it.
        for (GridPosition3 lit = step.before.cell; lit.z >= 0; --lit.z) {
            for (const auto direction : { MoveDirection::Up, MoveDirection::Right,
                     MoveDirection::Down, MoveDirection::Left }) {
                const auto end = rules::beamTeleportTarget(*puzzle_, before_, lit, direction);
                if (end && xy(end->cell) == xy(step.walkedTo)) {
                    const int height = end->cell.z + step.before.cell.z - lit.z;
                    return std::max(static_cast<float>(height), lowest);
                }
            }
        }
        return level;
    }

    // How far a unit falls, with each jump as one tile.
    [[nodiscard]] static float fallTiles(
        std::span<const rules::LightMove> jumps, Vec3 from, Vec3 to)
    {
        float tiles = 0.0f;
        for (const auto& jump : jumps) {
            tiles += gridDistance(from, toVec3(jump.from)) + 1.0f;
            from = toVec3(jump.to);
        }
        return tiles + gridDistance(from, to);
    }

    // A fall. Light makes jumps of parts of it, each in the time of one tile
    // and with the same poof at both ends as a longer step.
    void addFall(EntityTarget target, std::span<const rules::LightMove> jumps,
        Vec3 from, Vec3 to, float start, float duration)
    {
        const float perTile = duration / std::max(fallTiles(jumps, from, to), 0.001f);
        const auto part = [&](Vec3 end, float seconds, std::optional<BeamColor> light) {
            builder_.addMotion({ .target = target, .from = std::exchange(from, end), .to = end,
                .startSeconds = std::exchange(start, start + seconds), .durationSeconds = seconds,
                .teleport = light.has_value(), .teleportBeam = light });
        };
        const auto fall = [&](Vec3 end) {
            const float tiles = gridDistance(from, end);
            if (tiles > trackEpsilon) part(end, tiles * perTile, std::nullopt);
        };
        for (const auto& jump : jumps) {
            fall(toVec3(jump.from));
            part(toVec3(jump.to), perTile, jump.color);
        }
        fall(to);
    }

    // The way of a Witch who changes places with what she sees, two points for
    // each stretch and without the jumps through portals.
    struct Swap {
        GridPosition3 from {};
        GridPosition3 to {};
        std::vector<Vec3> points;
    };

    void findSwaps()
    {
        if (!puzzle_ || !walks_) return;
        rules::forEachPair(before_.players, after_.players, [&](std::size_t index, const auto& before, const auto&) {
            const GridPosition3 to = heroWalkedTo(index);
            if (before.dead || to == before.cell || teleports_[index] ||
                !before.abilities(puzzle_->character()).has(CharacterAbility::Swap)) return;
            const auto sight = rules::witchSight(*puzzle_, before_, index, *action_.facingDirection);
            if (!sight || sight->cell != to || !takesPlace(before_, after_, to, before.cell)) return;
            Swap swap { before.cell, to, { toVec3(before.cell) } };
            const auto mouth = [&](GridPosition3 cell) {
                return portalMouth(cell, portalEdgeOffset(*puzzle_->plateAt(cell)));
            };
            for (const auto& turn : sight->turns) {
                const bool portal = turn.from != turn.to;
                swap.points.push_back(portal ? mouth(turn.from) : toVec3(turn.from));
                swap.points.push_back(portal ? mouth(turn.to) : toVec3(turn.to));
            }
            swap.points.push_back(toVec3(to));
            swaps_.push_back(std::move(swap));
        });
    }

    // Whether what was in one cell went to the other.
    [[nodiscard]] static bool takesPlace(
        const GameState& before, const GameState& after, GridPosition3 from, GridPosition3 to)
    {
        const auto any = [&](const auto& units, const auto& unitsAfter) {
            bool found = false;
            rules::forEachPair(units, unitsAfter, [&](std::size_t, const auto& unit, const auto& unitAfter) {
                found = found || (unit.cell == from && xy(unitAfter.cell) == xy(to));
            });
            return found;
        };
        return any(before.movables, after.movables) || any(before.enemies, after.enemies) ||
            any(before.players, after.players);
    }

    // Both of them go that way, one in each direction, with what they carry.
    template <rules::Unit T>
    [[nodiscard]] std::vector<Vec3> swappedStretches(const UnitStep<T>& step) const
    {
        for (const Swap& swap : swaps_) {
            const bool witch = xy(step.before.cell) == xy(swap.from) && xy(step.walkedTo) == xy(swap.to) &&
                step.before.cell.z >= swap.from.z;
            if (!witch && (step.before.cell != swap.to || xy(step.walkedTo) != xy(swap.from))) continue;
            std::vector<Vec3> points = swap.points;
            if (!witch) std::ranges::reverse(points);
            const Vec3 offset = toVec3(step.before.cell) - points.front();
            for (Vec3& point : points) point = point + offset;
            points.front() = step.from;
            points.back() = step.to;
            return points;
        }
        return {};
    }

    // The points a unit walks between, two for each stretch, without its jumps
    // through portals.
    template <rules::Unit T>
    [[nodiscard]] std::vector<Vec3> walkedStretches(const UnitStep<T>& step) const
    {
        if (auto swapped = swappedStretches(step); !swapped.empty()) return swapped;
        std::vector<Vec3> points { step.from };
        if (puzzle_ && transits_) {
            for (const auto& transit : *transits_) {
                if (transit.target != step.target) continue;
                points.push_back(portalEntry(transit));
                points.push_back(portalExit(*puzzle_, transit));
            }
        } else if (puzzle_) {
            const GridPosition3 cell = step.before.cell;
            const auto exit = puzzle_->portalExit(cell);
            if (exit && xy(*exit) == xy(step.walkedTo) && step.walkedTo.z <= exit->z) {
                points.push_back(portalMouth(cell, portalEdgeOffset(*puzzle_->plateAt(cell))));
                points.push_back(portalMouth(*exit, portalEdgeOffset(*puzzle_->plateAt(*exit))));
            }
        }
        points.push_back(step.to);
        return points;
    }

    // Whether the unit falls through a slab that its previous occupant broke
    // in this same leg.
    template <rules::Unit T>
    [[nodiscard]] bool fallsThroughFreshBreak(const UnitStep<T>& step) const
    {
        if (step.to.z >= step.from.z || xy(step.to) == xy(step.from)) return false;
        const auto support = gridOrder({ step.walkedTo.x, step.walkedTo.y, step.before.cell.z - 1 });
        const auto broken = [&](const GameState& state) {
            return std::ranges::binary_search(state.crumbledFloors, support, {}, gridOrder);
        };
        return broken(after_) && !broken(before_);
    }

    // The unit's own movement, before any ride. Returns when it starts to fall.
    template <rules::Unit T>
    float addWalk(const UnitStep<T>& step, float arcHeight, std::optional<BeamColor> teleport)
    {
        const float duration = leg_.stepSeconds;
        const bool swap = !swappedStretches(step).empty();
        const auto stretch = [&](Vec3 from, Vec3 to, float start, float seconds) {
            return addStretch(step.target, from, to, start, seconds, arcHeight, swap);
        };
        if (teleport) {
            Vec3 entry { step.to.x, step.to.y, arrivalHeight(step, *teleport) };
            if (!step.jumps.empty()) {
                const Vec3 fallsAt = toVec3(step.jumps.front().from);
                entry = { fallsAt.x, fallsAt.y, std::max(entry.z, fallsAt.z) };
            }
            const bool falls = !step.jumps.empty() || step.to.z < entry.z - trackEpsilon;
            const float jump = falls ? duration * 0.5f : duration;
            builder_.addMotion({ .target = step.target, .from = step.from, .to = entry,
                .durationSeconds = jump, .teleport = true, .teleportBeam = teleport });
            if (falls) addFall(step.target, step.jumps, entry, step.to, jump, duration - jump);
            return jump;
        }
        if (step.raisedByPiston()) {
            // The head takes it along, and may go back down from under it.
            const auto& raise = step.jumps.front();
            const float stroke = std::max(duration, pistonTravelSeconds);
            builder_.addMotion({ .target = step.target, .from = step.from, .to = toVec3(raise.to),
                .durationSeconds = stroke });
            if (step.jumps.size() > 1 || gridDistance(toVec3(raise.to), step.to) > trackEpsilon) {
                addFall(step.target, std::span(step.jumps).subspan(1), toVec3(raise.to), step.to,
                    stroke, pistonTravelSeconds);
            }
            return stroke;
        }
        std::vector<Vec3> points = walkedStretches(step);
        if (!step.jumps.empty()) {
            // It walks to where it falls, and light acts on the fall.
            const Vec3 fallsAt = toVec3(step.jumps.front().from);
            const float level = points.size() > 2 ? points[points.size() - 2].z : step.from.z;
            points.back() = { fallsAt.x, fallsAt.y, std::max(level, fallsAt.z) };
            float walked = 0.0f;
            for (std::size_t point = 0; point < points.size(); point += 2) {
                walked += length(points[point + 1] - points[point]);
            }
            const float perTile =
                duration / std::max(walked + fallTiles(step.jumps, points.back(), step.to), 0.001f);
            float start = 0.0f;
            for (std::size_t point = 0; point < points.size(); point += 2) {
                const float seconds = perTile * length(points[point + 1] - points[point]);
                if (seconds > 0.0f) stretch(points[point], points[point + 1], start, seconds);
                start += seconds;
            }
            addFall(step.target, step.jumps, points.back(), step.to, start, duration - start);
            return start;
        }
        if (points.size() > 2) {
            float distance = 0.0f;
            for (std::size_t point = 0; point < points.size(); point += 2) {
                distance += length(points[point + 1] - points[point]);
            }
            float start = 0.0f;
            float fallStart = 0.0f;
            for (std::size_t point = 0; point < points.size(); point += 2) {
                const float seconds = duration * length(points[point + 1] - points[point]) /
                    std::max(distance, 0.001f);
                fallStart = stretch(points[point], points[point + 1], start, seconds);
                start += seconds;
            }
            return fallStart;
        }
        if (fallsThroughFreshBreak(step)) {
            // Keep the follower level past the break cue even when a deep pit
            // would otherwise spend most of the motion falling.
            const Vec3 edge { step.to.x, step.to.y, step.from.z };
            const float approach = duration * 0.75f;
            stretch(step.from, edge, 0.0f, approach);
            return stretch(edge, step.to, approach, duration - approach);
        }
        return stretch(step.from, step.to, 0.0f, duration);
    }

    // The travel of a platform, or of what rides it: `from` and `to` are the
    // entity's own ends.
    void addPlatformTravel(EntityTarget target, const PlatformMove& move, Vec3 from, Vec3 to)
    {
        const std::size_t segments = std::max<std::size_t>(move.path.size(), 2) - 1;
        const float seconds = move.durationSeconds / static_cast<float>(segments);
        const Vec3 offset = from - toVec3(move.from);
        Vec3 position = from;
        for (std::size_t segment = 0; segment < segments; ++segment) {
            const Vec3 next = segment + 1 == segments ? to : toVec3(move.path[segment + 1]) + offset;
            builder_.addMotion({ .target = target, .from = std::exchange(position, next), .to = next,
                .startSeconds = move.startSeconds + seconds * static_cast<float>(segment),
                .durationSeconds = seconds });
        }
    }

    template <rules::Unit T>
    void addRide(const UnitStep<T>& step)
    {
        if (step.ride) {
            addPlatformTravel(step.target, *step.ride, step.to, restPosition(after_, step.after));
        } else if (step.lift && !leg_.platforms.empty()) {
            // It leaves the platform as that sets off, and has landed again
            // by the time it arrives.
            const auto under = std::ranges::find(leg_.platforms, xy(step.lift->from),
                [](const PlatformMove& move) { return xy(move.from); });
            const PlatformMove& platform = under == leg_.platforms.end() ? leg_.platforms.front() : *under;
            const Vec3 arrival = toVec3(step.lift->to);
            const Vec3 landing = restPosition(after_, step.after);
            const bool falls = !step.jumpsAfterLift.empty() || landing.z < arrival.z - trackEpsilon;
            const float jump = platform.durationSeconds * (falls ? 0.5f : 1.0f);
            builder_.addMotion({ .target = step.target, .from = step.to, .to = arrival,
                .startSeconds = platform.startSeconds, .durationSeconds = jump,
                .teleport = true, .teleportBeam = step.lift->color });
            if (falls) {
                addFall(step.target, step.jumpsAfterLift, arrival, landing, platform.startSeconds + jump,
                    platform.durationSeconds - jump);
            }
        }
    }

    // ------------------------------------------------------------- Kinds of unit

    void addHero(const UnitStep<GameState::Player>& step)
    {
        const auto* shown = shown_.heroVisual(step.target.id);
        const auto clipTime = [&](AnimationUse use) { return shown ? shown->clipTimeFor(use) : 0.0f; };
        const AnimationUse resting = restAnimation(step.before);
        builder_.setInitialAnimation(step.target, resting, clipTime(resting));
        // A hero a platform carries walks (if it did) to where it boarded,
        // then rides standing still.
        addRide(step);
        const bool works = worksInPlace(step);
        if (!step.moves() && !works) return;

        const auto teleport = teleports_[step.index];
        // Straight down through the air: nothing to walk on.
        const bool drops = step.from.x == step.to.x && step.from.y == step.to.y &&
            step.to.z < step.from.z;
        const AnimationUse use = teleport || step.raisedByPiston() || (drops && !works) ? resting
            : works ? AnimationUse::PlayerPush
            : pulling_ ? AnimationUse::PlayerPull
            : pushes(step.index) ? AnimationUse::PlayerPush : AnimationUse::PlayerMove;
        const float fallStart = step.moves() ? addWalk(step, 0.0f, teleport) : 0.0f;
        static_cast<void>(builder_.addAnimation({
            .target = step.target,
            .use = use,
            .completionUse = AnimationUse::PlayerIdle,
            .clipStartSeconds = clipTime(use),
            .clipSpeedup = running_ && walks_ && step.moves() && !drops
                ? static_cast<float>(config::runSpeedMultiplier) - 1.0f : 0.0f,
            .durationSeconds = leg_.stepSeconds,
            .loops = true,
        }));
        if (step.lost && !step.before.dead) {
            static_cast<void>(builder_.addAnimation({
                .target = step.target,
                .use = AnimationUse::PlayerDeath,
                .completionUse = AnimationUse::PlayerDeadIdle,
                .fallbackUse = AnimationUse::PlayerDeadIdle,
                .earliestStartSeconds = fallStart,
                .durationSeconds = leg_.stepSeconds - fallStart,
            }));
        }
    }

    // An effort that need not take the hero anywhere: turning into or out of a
    // crystal, breaking a stone, opening a red gate or a Force Push.
    [[nodiscard]] bool worksInPlace(const UnitStep<GameState::Player>& step) const
    {
        if (contains(crystalChanges_, step.target.id, &rules::CrystalChange::actor) ||
            (forced_ && contains(forced_->forcePushPlayers, step.target.id))) {
            return true;
        }
        return puzzle_ && !action_.reversed &&
            (plans::stoneBrokenByPlayer(*puzzle_, before_, after_, action_.facingDirection, step.index) ||
                plans::redGateUnlockedByPlayer(*puzzle_, before_, after_, action_.facingDirection, step.index));
    }

    [[nodiscard]] bool pushes(std::size_t index) const
    {
        if (!pushing_) return false;
        const auto abilities = puzzle_ ? rules::heroAbilities(*puzzle_, before_, index)
                                       : before_.players[index].abilities(CharacterType::Rogue);
        return abilities.pushPower != 0 && !shovedByAnotherHero(index);
    }

    void addMovable(const UnitStep<GameState::Movable>& step)
    {
        // Inventory gems keep their indexed entity while off the board. A
        // placement appears at the receiver, without travelling from the cell
        // where the gem was originally picked up.
        if (step.before.type == TileType::Gem && (step.before.dead || step.after.dead)) return;
        addRide(step);
        if (!step.moves()) return;
        const auto jump = launched(step.target.id, step.before.cell, step.walkedTo) ? std::optional(BeamColor::Blue)
                                 : lightJump(before_.movables, step.index, step.walkedTo);
        addWalk(step, skipsOverWater(step) ? 0.16f : 0.0f,
            jump ? jump : carriersTeleport(step.before.cell, step.walkedTo));
    }

    [[nodiscard]] bool skipsOverWater(const UnitStep<GameState::Movable>& step) const
    {
        const GridPosition3 from = step.before.cell;
        const auto overWater = [&](GridPosition3 cell) {
            return tileTypeIsWater(
                rules::supportingTileAt(*puzzle_, before_, cell).value_or(TileType::Air));
        };
        if (!puzzle_ || !tileTypeIsSkippingStone(step.before.type) || step.before.fallen ||
            step.after.fallen || step.lost || xy(from) == xy(step.walkedTo) ||
            (!overWater(from) && !overWater(step.walkedTo))) {
            return false;
        }
        return !rules::lilyPadAt(before_, from);
    }

    void addEnemy(const UnitStep<GameState::Enemy>& step)
    {
        const auto* shown = shown_.enemyVisual(step.target.id);
        builder_.setInitialAnimation(step.target, AnimationUse::EnemyIdle,
            shown ? shown->clipTimeFor(AnimationUse::EnemyIdle) : 0.0f);
        addRide(step);
        if (step.moves()) {
            auto jump = forcedJump(step.before.cell, step.walkedTo);
            if (!jump) jump = lightJump(before_.enemies, step.index, step.walkedTo);
            addWalk(step, 0.0f, jump ? jump : carriersTeleport(step.before.cell, step.walkedTo));
        }

        std::optional<IntentId> attack;
        const auto strike = [&](std::optional<float> durationSeconds) {
            attack = builder_.addAnimation({
                .target = step.target,
                .use = AnimationUse::EnemyAttack,
                .completionUse = AnimationUse::EnemyIdle,
                .fallbackUse = AnimationUse::EnemyIdle,
                .durationSeconds = durationSeconds,
            });
        };
        rules::forEachPair(before_.players, after_.players, [&](std::size_t hero, const auto& before, const auto& after) {
            if (!attacks(step, before, after)) return;
            if (!attack) strike(std::nullopt);
            attacks_.push_back({ *attack, hero });
        });
        // A blow between enemies, or at a turret, lasts until it lands: the
        // action takes away whatever it kills, often the enemy itself.
        if (!attack && rules::foeKilledBeside(before_, after_, step.target.id)) {
            strike(catalog_ ? std::optional(catalog_->attackContactSeconds()) : std::nullopt);
        }
    }

    [[nodiscard]] bool reaches(GridPosition3 enemy, GridPosition3 hero) const
    {
        return puzzle_ ? rules::enemyReaches(*puzzle_, after_, enemy, hero)
                       : enemy.z == hero.z && gridDistance(enemy, hero) == 1;
    }

    // Whether the enemy strikes this hero: one that dies within its reach, or
    // one that is immune and has only now come within it.
    [[nodiscard]] bool attacks(const UnitStep<GameState::Enemy>& enemy,
        const GameState::Player& before, const GameState::Player& after)
    {
        if (before.dead || after.drowned || lostToVoid(after_, after) ||
            (!rules::isLive(enemy.after) && !rules::foeKilledBeside(before_, after_, enemy.target.id)) ||
            !reaches(enemy.after.cell, after.cell)) {
            return false;
        }
        if (after.dead) return true;
        if (before.cell == after.cell && enemy.before.cell == enemy.after.cell) return false;
        if (after.abilities(puzzle_ ? puzzle_->character() : CharacterType::Rogue)
                .has(CharacterAbility::AttackImmunity)) {
            return true;
        }
        if (!puzzle_) return false;
        if (!clericProtection_) clericProtection_ = rules::clericAttackProtection(*puzzle_, after_);
        return (*clericProtection_)[static_cast<std::size_t>(&after - after_.players.data())] != 0;
    }

    // A hero that does not drown falls when the blow lands.
    void addDeath(std::size_t index, bool drowned)
    {
        const IntentId death = builder_.addAnimation({
            .target = rules::targetAt(before_.players, index),
            .use = AnimationUse::PlayerDeath,
            .completionUse = AnimationUse::PlayerDeadIdle,
            .fallbackUse = AnimationUse::PlayerDeadIdle,
        });
        if (drowned) return;
        for (const Attack& attack : attacks_) {
            if (attack.hero == index && builder_.startAfterCatalogEvent(death, attack.intent)) return;
        }
    }

    using IntentId = PresentationTransactionBuilder::AnimationIntentId;
    struct Attack {
        IntentId intent = 0;
        std::size_t hero = 0;
    };

    // What is on screen as the action starts, for animations that go on.
    const GameplayPresentation& shown_;
    const Puzzle* puzzle_;
    const ActionPlan& action_;
    const ActionLeg& leg_;
    const GameState& before_;
    const GameState& after_;
    const PortalTransits* transits_;
    std::span<const rules::CrystalChange> crystalChanges_;
    // Effort is confined to the first leg. Later ones are momentum spending
    // itself out, and would play the effort for the whole length of a slide.
    bool pushing_;
    bool pulling_;
    bool running_ = false;
    // It goes where somebody told it to.
    bool walks_;
    const AnimationCatalog* catalog_;
    PresentationTransactionBuilder builder_;
    std::optional<rules::MirrorActivationPreview> forced_;
    std::vector<std::optional<BeamColor>> teleports_;
    std::vector<Swap> swaps_;
    std::vector<Attack> attacks_;
    std::optional<std::vector<char>> clericProtection_;
};

// ------------------------------------------------------------- Several legs

// A leg can be shared by a slow leaf and an independent skipping stone. The
// stone keeps its own pace: each hop takes `scale` of its leg, and one that
// follows straight on from the last starts as soon as that has landed.
class HopClock {
public:
    void retime(std::vector<ActionMotionTrack>& motions, float legStart, float scale)
    {
        for (ActionMotionTrack& motion : motions) {
            const auto previous = std::ranges::find(hops_, motion.target, &Hop::target);
            if (motion.arcHeight <= 0.0f) {
                if (previous != hops_.end()) hops_.erase(previous);
                continue;
            }
            const float mechanicalStart = legStart + motion.startSeconds;
            const float mechanicalEnd = mechanicalStart + motion.durationSeconds;
            const bool continues = previous != hops_.end() &&
                std::abs(previous->mechanicalEnd - mechanicalStart) < trackEpsilon &&
                length(previous->landing - motion.from) < trackEpsilon;
            const float start = continues ? previous->end : mechanicalStart;
            motion.startSeconds = start - legStart;
            motion.durationSeconds *= scale;
            const Hop hop { motion.target, motion.to, mechanicalEnd, start + motion.durationSeconds };
            if (previous == hops_.end()) hops_.push_back(hop);
            else *previous = hop;
        }
    }

private:
    struct Hop {
        EntityTarget target;
        Vec3 landing {};
        // When the shared leg ends, and when the hop is seen to.
        float mechanicalEnd = 0.0f;
        float end = 0.0f;
    };
    std::vector<Hop> hops_;
};

} // namespace

ActionPresentationTimeline GameplayPresentation::buildActionPresentation(
    const GameplaySession::Action& action,
    const std::vector<GameState>& legStates,
    const Puzzle* puzzle,
    const std::vector<plans::PlannedAction::PortalCue>* cues,
    float activationStepSeconds,
    std::span<const rules::CrystalChange> crystalChanges,
    std::span<const plans::PlannedAction::PistonCue> pistonChanges,
    std::span<const GridPosition3> pulsedButtons,
    std::span<const plans::PlannedAction::LightCue> lightMoves) const
{
    const auto legs = actionLegs(
        puzzle, action, legStates, action.durationSeconds, activationStepSeconds, pistonChanges, lightMoves);
    // A lift that a hero called comes before anyone walks.
    const std::size_t walk = legs.size() > 1 && legs.front().stepSeconds <= 0.0f ? 1 : 0;
    const auto buildLeg = [&](std::size_t index) {
        PortalTransits transits;
        if (cues) {
            for (const auto& cue : *cues) {
                if (cue.legIndex == index) transits.push_back(cue.transit);
            }
        }
        const bool first = index == walk;
        return LegTimeline(*this, animationCatalog_, puzzle, action, legs[index],
            cues ? &transits : nullptr, first ? crystalChanges : std::span<const rules::CrystalChange> {},
            first).build(legStates.empty() ? pulsedButtons : std::span<const GridPosition3> {});
    };
    if (legs.size() == 1) return buildLeg(0);

    // A chained slide is one action spanning several world steps. Each leg is
    // resolved as its own transaction and the results are laid end to end:
    // interpolating once from start to finish would set a block off at once
    // that only starts to move on the fourth step, and a player crushed or
    // drowned part-way needs its clip on the leg it dies in.
    ActionPresentationTimeline timeline;
    HopClock hops;
    float extraSeconds = 0.0f;
    for (std::size_t index = 0; index < legs.size(); ++index) {
        const ActionLeg& leg = legs[index];
        auto part = buildLeg(index);
        if (index > walk || (index == walk && !action.playerPushing && !action.playerPulling)) {
            hops.retime(part.motions, leg.startSeconds,
                0.5f / plans::stepDurationWeight(puzzle, leg.before, leg.after));
        }
        timeline = concatenateTimelines(std::move(timeline), part, leg.startSeconds);
        extraSeconds += leg.platformSeconds + leg.pistonSeconds;
    }
    // Mechanical leg boundaries still determine travel and platform offsets.
    // A late attack or its dependent death can outlast that travel: retain
    // the resolved animation ends so the action reaches their contact cues
    // and finishes the poses it already scheduled.
    timeline.durationSeconds = std::max(
        timeline.durationSeconds, action.durationSeconds + extraSeconds);
    return timeline;
}

ActionPresentationTimeline GameplayPresentation::buildActionPresentation(
    const GameplaySession::Action& action,
    const Puzzle* puzzle,
    const std::vector<rules::PortalTransit>* transits,
    float activationStepSeconds,
    std::span<const GridPosition3> pulsedButtons) const
{
    // Callers of this overload may only have the powered endpoint. Live
    // session actions supply the sampled pulse list instead.
    if (pulsedButtons.empty()) pulsedButtons = action.after.activeButtons;
    const auto legs = actionLegs(puzzle, action, {}, action.durationSeconds, activationStepSeconds);
    return LegTimeline(*this, animationCatalog_, puzzle, action, legs.front(), transits, {}, true)
        .build(pulsedButtons);
}

float GameplayPresentation::reverseDuration(const GameplaySession::Action& action) const
{
    return action.presentation.empty()
        ? std::max(action.durationSeconds, 0.0f)
        : action.presentation.durationSeconds;
}

} // namespace sokoban
