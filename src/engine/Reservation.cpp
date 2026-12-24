#include "engine/Reservation.hpp"

#include "engine/Lookup.hpp"
#include "engine/StateUnits.hpp"

#include <algorithm>
#include <span>
#include <utility>

namespace sokoban {
namespace {

// The states an action passes through after its first. One without legs of its
// own goes straight to where it ends.
std::span<const GameState> legsOf(const plans::PlannedAction& planned)
{
    return planned.legs.empty()
        ? std::span(&planned.action.after, 1) : std::span(planned.legs);
}

// The state after this many legs.
const GameState& stateAt(const plans::PlannedAction& planned, std::size_t legs)
{
    return legs == 0 ? planned.action.before : legsOf(planned)[legs - 1];
}

void addReservation(
    std::vector<Reservation>& into, const Reservation& reservation)
{
    if (!contains(into, reservation)) {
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
        const auto below = rules::liveUnitAt(state, cell);
        if (!below) break;
        if (below->kind == EntityKind::Player) {
            addReservation(into, { .cell = cell, .firstStep = 0, .lastStep = lastStep });
        }
    }
}

// Claims the path of every unit this action moves, changes, creates or
// removes.
//
// Claiming every unit in the world was the original reading and it is wrong: a
// plan that does not touch a unit would still claim the cell that unit is
// resting on, open-ended. Since every plan is computed from the same whole
// state, every plan claimed every stationary unit's cell, so no two plans
// could ever be concurrent - the reservation table would reject a player step
// on the far side of the board from a sliding block.
//
// Stationary dependencies are not movement claims. Changes to physical plate
// signals are protected separately by the world signal claim.
template <typename Unit>
void addUnitReservations(const plans::PlannedAction& planned,
    const std::vector<Unit> GameState::* list, std::vector<Reservation>& into)
{
    const std::size_t legCount = legsOf(planned).size();
    // Past the end of the first list, because an action may *add* units:
    // mirror activation clones a player.
    std::size_t unitCount = 0;
    for (std::size_t instant = 0; instant <= legCount; ++instant) {
        unitCount = std::max(unitCount, (stateAt(planned, instant).*list).size());
    }

    for (std::size_t index = 0; index < unitCount; ++index) {
        const auto unitAt = [&](std::size_t instant) {
            const std::vector<Unit>& units = stateAt(planned, instant).*list;
            return index < units.size() ? &units[index] : nullptr;
        };
        // Zero for anything present when the action began. A unit the action
        // creates is claimed from the instant it appears: it did not exist
        // before that, and claiming a cell it was not standing in would refuse
        // concurrency that is in fact fine.
        std::size_t first = 0;
        while (!unitAt(first)) ++first;
        bool involved = first > 0;
        for (std::size_t instant = 1; !involved && instant <= legCount; ++instant) {
            // Removed counts as involved: the action took it out of the world,
            // which is as much a change as moving it.
            involved = !unitAt(instant) || *unitAt(instant) != *unitAt(0);
        }
        if (!involved) {
            continue;
        }

        // Every cell on the path is held from the action's own start, not from
        // the instant the unit arrives. A cell it is going to occupy is as much
        // its own as one it occupies now - the outcome was settled when the
        // action began, and anything that walked in ahead of it would have to
        // be pushed aside by a plan that has already been made. What time still
        // buys is the trailing half: the claim ends at the last instant the
        // unit stands in the cell, so something else may follow in behind it.
        std::vector<Reservation> path;
        GridPosition3 cell {};
        for (std::size_t instant = first; instant <= legCount; ++instant) {
            // A unit that vanishes keeps its last known cell, which is the
            // conservative reading: the cell stays claimed.
            if (const Unit* unit = unitAt(instant)) {
                cell = unit->cell;
            }
            const int step = static_cast<int>(instant);
            const auto held = std::ranges::find(path, cell, &Reservation::cell);
            if (held != path.end()) {
                held->lastStep = step;
            } else {
                path.push_back({
                    .cell = cell, .firstStep = static_cast<int>(first), .lastStep = step });
            }
            addHeroSupportReservations(stateAt(planned, instant), cell,
                instant == legCount ? std::nullopt : std::optional(step + 1), into);
        }
        // The cell it finishes on gets no end at all: it is still standing
        // there long after the action is over, which is precisely what a later
        // action needs to know.
        std::ranges::find(path, cell, &Reservation::cell)->lastStep.reset();
        for (const Reservation& reservation : path) {
            addReservation(into, reservation);
        }
    }
}

// Live units stacked directly on a platform resting in `platform`.
int ridersAbove(const GameState& state, GridPosition3 platform)
{
    int count = 0;
    while (rules::liveUnitAt(state, { platform.x, platform.y, platform.z + 1 + count })) {
        ++count;
    }
    return count;
}

// A platform that moves claims every cell it and the units it carries pass
// through, plus the cell just above the column, which something walking onto
// the platform would otherwise enter while it is leaving. For an elevator that
// is its shaft. A minecart's route can bend between two stops and the planned
// state stores only those, so it claims the whole rectangle around them.
//
// Riders already claim where they start and finish; this covers the cells in
// between. Claims run from the action's start to the instant the move
// finishes, except the platform's final cell, which it keeps.
template <typename Platform>
void addPlatformReservations(const plans::PlannedAction& planned,
    const std::vector<Platform> GameState::* list, std::vector<Reservation>& into)
{
    const std::size_t legCount = legsOf(planned).size();
    const std::size_t platformCount = std::min(
        (planned.action.before.*list).size(), (stateAt(planned, legCount).*list).size());
    for (std::size_t index = 0; index < platformCount; ++index) {
        const auto cellAt = [&](std::size_t instant) {
            return (stateAt(planned, instant).*list)[index].cell;
        };
        for (std::size_t leg = 1; leg <= legCount; ++leg) {
            const GridPosition3 from = cellAt(leg - 1);
            const GridPosition3 to = cellAt(leg);
            if (from == to) {
                continue;
            }
            const int top = std::max(from.z, to.z) +
                ridersAbove(stateAt(planned, leg - 1), from) + 1;
            for (int y = std::min(from.y, to.y); y <= std::max(from.y, to.y); ++y) {
                for (int x = std::min(from.x, to.x); x <= std::max(from.x, to.x); ++x) {
                    for (int z = std::min(from.z, to.z); z <= top; ++z) {
                        addReservation(into, {
                            .cell = { x, y, z },
                            .firstStep = 0,
                            .lastStep = static_cast<int>(leg),
                        });
                    }
                }
            }
        }
        if (cellAt(legCount) != cellAt(0)) {
            addReservation(into, {
                .cell = cellAt(legCount),
                .firstStep = 0,
                .lastStep = std::nullopt,
            });
        }
    }
}

} // namespace

bool Reservation::overlaps(const Reservation& other) const
{
    if (cell != other.cell) {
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
    addUnitReservations(planned, &GameState::players, result.cells);
    addUnitReservations(planned, &GameState::movables, result.cells);
    addUnitReservations(planned, &GameState::enemies, result.cells);
    for (const auto& cue : planned.portalTransits) {
        const int last = static_cast<int>(cue.legIndex) + 1;
        addReservation(
            result.cells,
            { .cell = cue.transit.entrance, .firstStep = 0, .lastStep = last });
        addReservation(
            result.cells,
            { .cell = cue.transit.exit, .firstStep = 0, .lastStep = last });
    }
    addPlatformReservations(planned, &GameState::elevators, result.cells);
    addPlatformReservations(planned, &GameState::minecarts, result.cells);
    return result;
}

} // namespace plans

namespace {

// The same claim on the shared clock.
[[nodiscard]] Reservation offsetBy(Reservation reservation, int baseStep)
{
    reservation.firstStep += baseStep;
    if (reservation.lastStep) {
        *reservation.lastStep += baseStep;
    }
    return reservation;
}

} // namespace

void ReservationTable::admit(
    std::size_t actionId,
    ActionReservations reservations,
    int baseStep,
    std::size_t causalGroup)
{
    for (Reservation& reservation : reservations.cells) {
        reservation = offsetBy(reservation, baseStep);
    }
    entries_.push_back({
        .actionId = actionId,
        .causalGroup = causalGroup,
        .reservations = std::move(reservations),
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
        for (const Reservation& reservation : reservations.cells) {
            const Reservation wanted = offsetBy(reservation, baseStep);
            for (const Reservation& held : entry.reservations.cells) {
                if (wanted.overlaps(held)) {
                    return Conflict {
                        .heldBy = entry.actionId,
                        .cell = held.cell,
                        .step = std::max(wanted.firstStep, held.firstStep),
                    };
                }
            }
        }
    }
    return std::nullopt;
}

} // namespace sokoban
