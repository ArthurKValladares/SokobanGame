#include "engine/Reservation.hpp"

#include <algorithm>

namespace sokoban {
namespace {

// Where an entity sits after each leg, keyed so that a mirror activation
// appending players cannot shift one entity's track onto another.
struct EntityTrack {
    // The instant `cells[0]` describes. Zero for anything present when the
    // action began; later for an entity the action creates part-way through.
    int firstInstant = 0;
    // cells[i] is where it stands at instant `firstInstant + i`.
    std::vector<GridPosition3> cells;
};

template <typename Entity>
void collectTracks(
    const std::vector<Entity>& before,
    const std::vector<GameState>& legs,
    const std::vector<Entity> GameState::* entitiesMember,
    std::vector<EntityTrack>& tracks)
{
    // Past the end of `before`, because an action may *add* entities: mirror
    // activation clones a player, and the clone's cell went unclaimed entirely
    // while this loop ran to `before.size()`. An unclaimed cell is one another
    // action is free to walk into.
    std::size_t count = before.size();
    for (const GameState& leg : legs) {
        count = std::max(count, (leg.*entitiesMember).size());
    }

    for (std::size_t index = 0; index < count; ++index) {
        const bool existedBefore = index < before.size();
        // Only entities this action actually involves.
        //
        // Claiming every entity in the world was the original reading and it is
        // wrong: a plan that does not touch an entity would still claim the cell
        // that entity is resting on, open-ended. Since every plan is computed
        // from the same whole state, every plan claimed every stationary
        // entity's cell, so no two plans could ever be concurrent - the
        // reservation table would reject a player step on the far side of the
        // board from a sliding block.
        //
        // Stationary dependencies are not movement claims. Changes to physical
        // plate signals are protected separately by the world signal claim.
        //
        // One the action creates is involved by definition.
        const bool involved = !existedBefore ||
            std::ranges::any_of(
                legs,
                [&](const GameState& state) {
                    const std::vector<Entity>& leg = state.*entitiesMember;
                    // Removed counts as involved: the action took it out of the
                    // world, which is as much a change as moving it.
                    return index >= leg.size() || !(leg[index] == before[index]);
                });
        if (!involved) {
            continue;
        }

        EntityTrack track;
        if (existedBefore) {
            track.cells.push_back(before[index].cell);
        } else {
            // Claimed from the instant it appears rather than from the start of
            // the action. It did not exist before that, and claiming a cell it
            // was not standing in would refuse concurrency that is in fact
            // fine.
            const auto appears = std::ranges::find_if(
                legs,
                [index, entitiesMember](const GameState& state) {
                    return index < (state.*entitiesMember).size();
                });
            if (appears == legs.end()) {
                continue;
            }
            track.firstInstant =
                static_cast<int>(std::distance(legs.begin(), appears)) + 1;
        }

        for (std::size_t leg = 0; leg < legs.size(); ++leg) {
            // Instants before it exists are not its to claim.
            if (static_cast<int>(leg) + 1 < track.firstInstant) {
                continue;
            }
            // An entity that vanishes keeps its last known cell, which is the
            // conservative reading: the cell stays claimed.
            const std::vector<Entity>& entities = legs[leg].*entitiesMember;
            track.cells.push_back(index < entities.size()
                    ? entities[index].cell
                    : track.cells.back());
        }
        tracks.push_back(std::move(track));
    }
}

[[nodiscard]] bool sameCell(GridPosition3 a, GridPosition3 b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

void addReservation(
    std::vector<Reservation>& into, const Reservation& reservation)
{
    if (std::ranges::find(into, reservation) == into.end()) {
        into.push_back(reservation);
    }
}

// An arriving or departing rider depends on the heroes supporting its stack.
// Their own paths are at a different height, so reserve those cells until the
// rider's move settles even when the heroes stand still.
void addHeroSupportReservations(
    const GameState& state, GridPosition3 cell, std::optional<int> lastStep,
    std::vector<Reservation>& into)
{
    for (--cell.z; cell.z >= 0; --cell.z) {
        if (std::ranges::any_of(state.players, [&](const auto& hero) {
                return !hero.dead && hero.cell == cell;
            })) {
            addReservation(into, { .cell = cell, .firstStep = 0, .lastStep = lastStep });
        } else if (!rules::movableAt(state, cell) && !rules::enemyAt(state, cell)) {
            break;
        }
    }
}

// Live units stacked directly on a platform resting in `platform`.
int ridersAbove(const GameState& state, GridPosition3 platform)
{
    const auto occupied = [&](GridPosition3 cell) {
        return std::ranges::any_of(
                   state.players,
                   [&](const GameState::Player& player) {
                       return !player.dead && player.cell == cell;
                   }) ||
            std::ranges::any_of(
                state.movables,
                [&](const GameState::Movable& movable) {
                    return !movable.fallen && !movable.dead &&
                        movable.cell == cell;
                }) ||
            std::ranges::any_of(
                state.enemies,
                [&](const GameState::Enemy& enemy) {
                    return !enemy.fallen && !enemy.dead && enemy.cell == cell;
                });
    };
    int count = 0;
    while (occupied({ platform.x, platform.y, platform.z + 1 + count })) {
        ++count;
    }
    return count;
}

// An elevator that moves claims its whole shaft: every cell the platform and
// the units it carries pass through, plus the cell just above the column,
// which something walking onto the platform would otherwise enter while it
// is leaving. Riders already claim where they start and finish; this covers
// the cells in between. Claims run from the action's start to the instant
// the move finishes, except the platform's final cell, which it keeps.
void addElevatorReservations(
    const plans::PlannedAction& planned, std::vector<Reservation>& into)
{
    const GameState& before = planned.action.before;
    for (std::size_t index = 0; index < before.elevators.size(); ++index) {
        GridPosition3 previous = before.elevators[index].cell;
        const GameState* previousState = &before;
        GridPosition3 resting = previous;
        for (std::size_t leg = 0; leg < planned.legs.size(); ++leg) {
            const GameState& state = planned.legs[leg];
            if (index >= state.elevators.size()) {
                break;
            }
            const GridPosition3 current = state.elevators[index].cell;
            if (!(current == previous)) {
                const int riders = ridersAbove(*previousState, previous);
                const int low = std::min(previous.z, current.z);
                const int high = std::max(previous.z, current.z) + riders + 1;
                for (int z = low; z <= high; ++z) {
                    addReservation(into, {
                        .cell = { previous.x, previous.y, z },
                        .firstStep = 0,
                        .lastStep = static_cast<int>(leg) + 1,
                    });
                }
                resting = current;
            }
            previous = current;
            previousState = &state;
        }
        if (!(resting == before.elevators[index].cell)) {
            addReservation(into, {
                .cell = resting,
                .firstStep = 0,
                .lastStep = std::nullopt,
            });
        }
    }
}

// Minecart routes can bend between two stops. Planned state stores the stop
// endpoints rather than every rail cell, so conservatively reserve their
// bounding rectangle for the platform and its rider stack during the leg.
void addMinecartReservations(
    const plans::PlannedAction& planned, std::vector<Reservation>& into)
{
    const GameState& before = planned.action.before;
    for (std::size_t index = 0; index < before.minecarts.size(); ++index) {
        GridPosition3 previous = before.minecarts[index].cell;
        const GameState* previousState = &before;
        GridPosition3 resting = previous;
        for (std::size_t leg = 0; leg < planned.legs.size(); ++leg) {
            const GameState& state = planned.legs[leg];
            if (index >= state.minecarts.size()) {
                break;
            }
            const GridPosition3 current = state.minecarts[index].cell;
            if (!(current == previous)) {
                const int riders = ridersAbove(*previousState, previous);
                for (int y = std::min(previous.y, current.y);
                     y <= std::max(previous.y, current.y);
                     ++y) {
                    for (int x = std::min(previous.x, current.x);
                         x <= std::max(previous.x, current.x);
                         ++x) {
                        for (int z = previous.z;
                             z <= previous.z + riders + 1;
                             ++z) {
                            addReservation(into, {
                                .cell = { x, y, z },
                                .firstStep = 0,
                                .lastStep = static_cast<int>(leg) + 1,
                            });
                        }
                    }
                }
                resting = current;
            }
            previous = current;
            previousState = &state;
        }
        if (!(resting == before.minecarts[index].cell)) {
            addReservation(into, {
                .cell = resting,
                .firstStep = 0,
                .lastStep = std::nullopt,
            });
        }
    }
}

} // namespace

bool Reservation::overlaps(const Reservation& other) const
{
    if (!sameCell(cell, other.cell)) {
        return false;
    }
    // Unset ends run forever, which is how a resting entity keeps its cell.
    const bool startsAfterOtherEnds =
        other.lastStep.has_value() && firstStep > *other.lastStep;
    const bool endsBeforeOtherStarts =
        lastStep.has_value() && *lastStep < other.firstStep;
    return !startsAfterOtherEnds && !endsBeforeOtherStarts;
}

namespace plans {

ActionReservations reservationsFor(const PlannedAction& planned)
{
    ActionReservations result {
        .pressurePlateActivityChanged = planned.pressurePlateActivityChanged,
    };
    if (planned.legs.empty()) {
        return result;
    }

    std::vector<EntityTrack> tracks;
    collectTracks(
        planned.action.before.players,
        planned.legs,
        &GameState::players,
        tracks);
    collectTracks(
        planned.action.before.movables,
        planned.legs,
        &GameState::movables,
        tracks);
    collectTracks(
        planned.action.before.enemies,
        planned.legs,
        &GameState::enemies,
        tracks);

    for (const EntityTrack& track : tracks) {
        // The last instant at which the entity is standing in each cell - the
        // instant it leaves it, in other words. The claim runs from the start of
        // the action up to and including that instant.
        struct Span {
            GridPosition3 cell {};
            int lastStep = 0;
        };
        std::vector<Span> spans;
        const auto claim = [&spans](GridPosition3 at, int step) {
            for (Span& span : spans) {
                if (sameCell(span.cell, at)) {
                    span.lastStep = std::max(span.lastStep, step);
                    return;
                }
            }
            spans.push_back({ .cell = at, .lastStep = step });
        };

        for (std::size_t i = 0; i < track.cells.size(); ++i) {
            const int instant = track.firstInstant + static_cast<int>(i);
            claim(track.cells[i], instant);
            const auto& state = instant == 0
                ? planned.action.before : planned.legs[static_cast<std::size_t>(instant - 1)];
            addHeroSupportReservations(state, track.cells[i],
                i + 1 == track.cells.size() ? std::nullopt : std::optional<int>(instant + 1),
                result.cells);
        }

        // Every cell on the path is held from the action's own start, not from
        // the instant the entity arrives. A cell it is going to occupy is as
        // much its own as one it occupies now - the outcome was settled when the
        // action began, and anything that walked in ahead of it would have to be
        // pushed aside by a plan that has already been made. What time still
        // buys is the trailing half: once the entity has left, the cell is free,
        // so something else may follow in behind a slide.
        //
        // `firstInstant` is zero for everything present when the action began.
        // It is later only for an entity the action adds part-way through, which
        // was standing nowhere at all before that.
        //
        // The cell it finishes on gets no end at all: it is still standing there
        // long after the action is over, which is precisely what a later action
        // needs to know.
        const GridPosition3 resting = track.cells.back();
        for (const Span& span : spans) {
            addReservation(result.cells, {
                .cell = span.cell,
                .firstStep = track.firstInstant,
                .lastStep = sameCell(span.cell, resting)
                    ? std::nullopt
                    : std::optional<int>(span.lastStep),
            });
        }
    }
    for (const auto& cue : planned.portalTransits) {
        const int last = static_cast<int>(cue.legIndex) + 1;
        addReservation(
            result.cells,
            { .cell = cue.transit.entrance, .firstStep = 0, .lastStep = last });
        addReservation(
            result.cells,
            { .cell = cue.transit.exit, .firstStep = 0, .lastStep = last });
    }
    addElevatorReservations(planned, result.cells);
    addMinecartReservations(planned, result.cells);
    return result;
}

} // namespace plans

namespace {

[[nodiscard]] std::vector<Reservation> offsetBy(
    const std::vector<Reservation>& reservations, int baseStep)
{
    std::vector<Reservation> result;
    result.reserve(reservations.size());
    for (const Reservation& reservation : reservations) {
        result.push_back({
            .cell = reservation.cell,
            .firstStep = reservation.firstStep + baseStep,
            .lastStep = reservation.lastStep
                ? std::optional<int>(*reservation.lastStep + baseStep)
                : std::nullopt,
        });
    }
    return result;
}

} // namespace

void ReservationTable::admit(
    std::size_t actionId,
    const ActionReservations& reservations,
    int baseStep,
    std::size_t causalGroup)
{
    entries_.push_back({
        .actionId = actionId,
        .causalGroup = causalGroup,
        .reservations = {
            .cells = offsetBy(reservations.cells, baseStep),
            .pressurePlateActivityChanged = reservations.pressurePlateActivityChanged,
        },
    });
}

void ReservationTable::release(std::size_t actionId)
{
    std::erase_if(entries_, [actionId](const Entry& entry) {
        return entry.actionId == actionId;
    });
}

void ReservationTable::holdUntilCompletion(std::size_t actionId)
{
    const auto entry = std::ranges::find(entries_, actionId, &Entry::actionId);
    if (entry == entries_.end()) return;
    for (auto& cell : entry->reservations.cells) cell.lastStep.reset();
}

void ReservationTable::clear()
{
    entries_.clear();
}

std::optional<ReservationTable::Conflict> ReservationTable::conflict(
    const ActionReservations& reservations,
    int baseStep,
    std::size_t exemptGroup) const
{
    const std::vector<Reservation> cells =
        offsetBy(reservations.cells, baseStep);

    const auto clash = [](
        const std::vector<Reservation>& left,
        const std::vector<Reservation>& right)
        -> std::optional<Reservation> {
        for (const Reservation& a : left) {
            for (const Reservation& b : right) {
                if (a.overlaps(b)) {
                    return Reservation {
                        .cell = a.cell,
                        .firstStep = std::max(a.firstStep, b.firstStep),
                        .lastStep = std::nullopt,
                    };
                }
            }
        }
        return std::nullopt;
    };

    for (const Entry& entry : entries_) {
        if (exemptGroup != 0 && entry.causalGroup == exemptGroup) {
            continue;
        }
        // Cell paths cannot describe every reader of a plate: gates also
        // change support and turret sightlines elsewhere on the board. Hold
        // signal-changing actions exclusive until they commit, in either
        // admission order, while allowing their own planned consequences.
        if (reservations.pressurePlateActivityChanged ||
            entry.reservations.pressurePlateActivityChanged) {
            return Conflict {
                .heldBy = entry.actionId,
                .cell = {},
                .step = baseStep,
            };
        }
        // Two entities exchanging cells needs no separate check any more. Each
        // one's claim on its destination begins at its own instant 0, where the
        // other is still standing, so they overlap on both cells.
        if (const std::optional<Reservation> found =
                clash(cells, entry.reservations.cells)) {
            return Conflict {
                .heldBy = entry.actionId,
                .cell = found->cell,
                .step = found->firstStep,
            };
        }
    }
    return std::nullopt;
}

} // namespace sokoban
