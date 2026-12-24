#pragma once

#include "engine/Puzzle.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <set>
#include <span>
#include <string_view>

// Links are edited by color: a signal source drives the devices of its color.
// Board files list each device's sources instead. This converts between them.
namespace sokoban::linkColors {

// Colors are compared as the 8-bit RGB the color picker shows, so two that
// look identical in the editor always group together.
using Key = std::array<long, 3>;
using Keys = std::set<Key>;

[[nodiscard]] Key key(Vec3 color);
[[nodiscard]] bool same(Vec3 left, Vec3 right);
[[nodiscard]] bool valid(Vec3 color);

// Enemy gates react to the enemy population, not to plates, so they are not
// linked devices. This is decided by overload resolution rather than by a
// requires-expression inside the generic lambda below: with the latter, the
// MSVC that CI builds with took enemy gates for linked devices and recolored
// them with their neighbours.
[[nodiscard]] inline bool isLinked(const Puzzle::Gate& gate) { return !gate.enemyGate; }
[[nodiscard]] bool isLinked(const auto&) { return true; }

// Visits every linked device, in the order Puzzle uses to color a plate that
// drives more than one.
void forEachDevice(auto& definition, const auto& visit)
{
    const auto visitRecords = [&](auto& records) {
        for (auto& record : records) {
            if (isLinked(record)) visit(record);
        }
    };
    visitRecords(definition.gates);
    visitRecords(definition.rotators);
    visitRecords(definition.lockPlates);
    visitRecords(definition.minecarts);
    visitRecords(definition.pistons);
}

// The same, with the signal sources before them and the portals after them:
// every colored thing but the movable objects, which are a group of their own.
void forEachWired(auto& definition, const auto& visit)
{
    std::ranges::for_each(definition.linkColors, visit);
    forEachDevice(definition, visit);
    std::ranges::for_each(definition.portals, visit);
}

// Every color a definition uses, its group names' included.
[[nodiscard]] Keys used(const Puzzle::Definition& definition);
// A color that is not among the taken ones, and easy to tell from them for as
// long as there are any.
[[nodiscard]] Vec3 unused(const Keys& taken);
// The first color that is not taken of the sequence that an 8-bit RGB starts.
[[nodiscard]] Vec3 unusedFrom(uint32_t rgb, const Keys& taken);

// Colors for portals that no other portal has, so that none is linked by
// chance.
class PortalColors {
public:
    void avoid(const Puzzle::Definition& definition);
    // Gives another each time.
    [[nodiscard]] Vec3 take();

private:
    Keys taken_;
};

// Whether a group of that kind, other than `except`, already has a name, in
// whatever case.
[[nodiscard]] bool nameTaken(std::span<const Puzzle::LinkGroupName> groups,
    Puzzle::LinkGroupKind kind, std::string_view name, const Puzzle::LinkGroupName* except = nullptr);

// Gives every signal source that has no color the color of a device it drives,
// or one of its own. The devices' lists of sources stay the links.
void addSourceColors(Puzzle::Definition& definition);

struct Grouping {
    // Device colors had to change so the groups stay apart.
    bool recolored = false;
    // Some explicit links could not be expressed by color groups at all.
    bool regrouped = false;
};

// Turns a board's explicit links into color groups: a source takes the color
// of the device it drives, or its stored link color when it drives nothing.
// Boards authored before color grouping can link plates in ways colors do not
// reproduce (two gates sharing a color but not their plates); those devices
// and plates get distinct colors so that, wherever possible, `listSources`
// gives back exactly the links that were loaded.
Grouping groupByColor(Puzzle::Definition& definition);

// The opposite: lists each device's sources again, and keeps the link colors
// of only the sources that drive nothing.
void listSources(Puzzle::Definition& definition);

} // namespace sokoban::linkColors
