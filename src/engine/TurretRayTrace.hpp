#pragma once

#include "engine/Beams.hpp"
#include "engine/Rules.hpp"

#include <utility>
#include <cstdint>

namespace sokoban::rules {

enum class TurretRayCell : uint8_t { Open, Occupied, Blocked };

// The rules and editor use the same traversal, including front-edge portal
// crossings, turns at the front of mirrors and loop detection. Queries let
// unfinished drafts supply their authored terrain and occupants without
// constructing a playable Puzzle. `mirrorAt` says where a ray that goes into the
// front of a mirror goes on.
// A blocked ray ends at the near edge of terrain, or at an occupant's center.
template<class CellQuery, class PortalQuery, class MirrorQuery, class SegmentSink>
bool traceTurretRayWithSegments(
    GridPosition3 turret,
    LightDirection direction,
    std::optional<GridPosition3> target,
    CellQuery cellAt,
    PortalQuery portalAt,
    MirrorQuery mirrorAt,
    SegmentSink appendSegment)
{
    GridPosition3 segmentStart = turret;
    GridPosition3 startEdge {};
    GridPosition3 cell = turret;
    // Brent's cycle detector retains one checkpoint instead of allocating a
    // visited list for every sightline query. Traversal is deterministic while
    // the board is unchanged, so repeating (cell, direction) proves a loop.
    auto checkpoint = std::pair { cell, direction };
    std::size_t power = 1;
    std::size_t distance = 0;
    const auto finish = [&](GridPosition3 edge) {
        appendSegment(TurretRaySegment { segmentStart, cell, startEdge, edge });
    };
    while (true) {
        const auto key = std::pair { cell, direction };
        if (distance != 0 && key == checkpoint) {
            finish({});
            return false;
        }
        if (distance == power) {
            checkpoint = key;
            power *= 2;
            distance = 0;
        }
        ++distance;
        // Portals stand on the sides of a cell.
        if (const auto crossing = direction.vertical() ? std::nullopt : portalAt(cell, direction)) {
            finish(direction.offset);
            cell = crossing->exit;
            direction = LightDirection({ crossing->direction.x, crossing->direction.y, 0 });
            segmentStart = cell;
            startEdge = direction.back();
        } else {
            cell = cell + direction.offset;
        }
        const TurretRayCell status = cellAt(cell);
        if (status == TurretRayCell::Blocked) {
            finish(direction.back());
            return false;
        }
        if (const auto turned = mirrorAt(cell, direction)) {
            finish({});
            segmentStart = cell;
            startEdge = {};
            direction = *turned;
            continue;
        }
        if (cell == target) {
            finish({});
            return true;
        }
        if (status == TurretRayCell::Occupied) {
            finish({});
            return false;
        }
    }
}

template<class CellQuery, class PortalQuery, class MirrorQuery>
bool traceTurretRay(
    GridPosition3 turret,
    LightDirection direction,
    std::optional<GridPosition3> target,
    CellQuery cellAt,
    PortalQuery portalAt,
    MirrorQuery mirrorAt,
    std::vector<TurretRaySegment>* segments)
{
    return traceTurretRayWithSegments(turret, direction, target, cellAt, portalAt, mirrorAt,
        [segments](const TurretRaySegment& segment) {
            if (segments) {
                segments->push_back(segment);
            }
        });
}

} // namespace sokoban::rules
