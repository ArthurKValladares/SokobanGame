#include "engine/AuthoredRecords.hpp"
#include "engine/ElevatorRoute.hpp"
#include "engine/JsonValues.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Lookup.hpp"
#include "engine/PuzzleRecords.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// What the records of a board may say, whoever wrote them.
namespace sokoban {
namespace puzzleRecords {
namespace {

bool finite(Vec3 value)
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

template <typename Values, typename Order = std::identity>
bool hasTwice(Values values, Order order = {})
{
    std::ranges::sort(values, {}, order);
    return std::ranges::adjacent_find(values, {}, order) != values.end();
}

// Fences are records, but rows made in code may have their symbols.
void takeFencesFromRows(Puzzle::Definition& board)
{
    authored::forEachCell(board.layers, [&](GridPosition3 cell, char& symbol) {
        const TileType tile = charToTileType(symbol).value_or(TileType::Air);
        if (!tileTypeIsFence(tile)) return;
        board.fences.push_back({ cell, tile });
        symbol = tileTypeToChar(TileType::Air);
    });
}

// Puts records in the order of their cells, which each have one at most.
void sortByCell(auto& records, std::string_view kind)
{
    const auto order = [](const auto& record) { return gridOrder(record.cell); };
    std::ranges::sort(records, {}, order);
    if (std::ranges::adjacent_find(records, {}, order) != records.end()) {
        fail("Puzzle contains more than one ", kind, " record at the same cell");
    }
    for (const auto& record : records) {
        const GridPosition3 cell = record.cell;
        if (cell.x < 0 || cell.y < 0 || cell.z < 0) fail(kind, " cell coordinates must not be negative");
    }
}

void sortColored(auto& records, std::string_view kind)
{
    sortByCell(records, kind);
    for (const auto& record : records) {
        if (!linkColors::valid(record.color)) {
            fail(kind, " color components must be finite values from zero to one");
        }
    }
}

void sortDevices(auto& devices, std::string_view kind)
{
    sortColored(devices, kind);
    for (const auto& device : devices) {
        if (hasTwice(device.pressurePlates, gridOrder)) fail(kind, " contains the same pressure plate more than once");
    }
}

void requireStops(const Puzzle::Elevator& elevator)
{
    const auto& stops = elevator.levels;
    if (stops.size() != elevatorStopCount) fail("Elevator requires exactly two stop levels");
    if (std::ranges::min(stops) < 0) fail("Elevator stop levels must not be negative");
    if (hasTwice(stops)) fail("Elevator lists the same stop level more than once");
    if (!contains(stops, elevator.cell.z)) fail("Elevator stop levels must include the layer its tile is on");
}

void requireIslands(const std::vector<BackgroundIsland>& islands)
{
    // The renderer leaves out a kind that it has no model for, so this only
    // keeps nonsense out of a level.
    const auto require = [](bool valid, std::string_view what) {
        if (!valid) fail("Invalid background islands (", what, ")");
    };
    require(islands.size() <= backgroundIslandBakeCapacity, "too many");
    for (const BackgroundIsland& island : islands) {
        const Vec3 at = island.position;
        require(finite(at) && std::abs(at.x) <= 100000.0f && std::abs(at.y) <= 100000.0f, "position");
        require(at.z < 0.0f && at.z >= -1000.0f, "an island must lie below the board");
        require(std::isfinite(island.yawDegrees) && std::abs(island.yawDegrees) <= 360.0f, "turn");
        require(island.scale >= 0.25f && island.scale <= 4.0f, "scale");
        require(island.kind <= 15, "kind");
    }
}

void requireDecoration(const Puzzle::Decoration& decoration)
{
    if (decoration.model.empty()) fail("Decoration model must not be empty");
    if (!finite(decoration.position) || !finite(decoration.rotationDegrees) || !finite(decoration.scale)) {
        fail("Decoration transforms must contain finite numbers");
    }
    if (const Vec3 scale = decoration.scale; scale.x <= 0.0f || scale.y <= 0.0f || scale.z <= 0.0f) {
        fail("Decoration scale components must be greater than zero");
    }
    if (!decoration.pointLight) return;
    const Puzzle::Decoration::PointLight& light = *decoration.pointLight;
    const bool inRange = finite(light.offset) && finite(light.color) && light.color.x >= 0.0f &&
        light.color.y >= 0.0f && light.color.z >= 0.0f && std::isfinite(light.intensity) &&
        light.intensity >= 0.0f && std::isfinite(light.range) && light.range > 0.0f &&
        std::isfinite(light.shadowBias) && light.shadowBias >= 0.0f && light.shadowOpacity >= 0.0f &&
        light.shadowOpacity <= 1.0f;
    if (!inRange) fail("Decoration point-light color, intensity, range, and shadow settings are out of range");
}

void sortSelectors(std::vector<Puzzle::PuzzleSelector>& selectors)
{
    std::ranges::sort(selectors, {}, &Puzzle::PuzzleSelector::id);
    if (const auto twice = std::ranges::adjacent_find(selectors, {}, &Puzzle::PuzzleSelector::id);
        twice != selectors.end()) {
        fail("Puzzle contains duplicate selector id ", std::to_string(twice->id));
    }
    std::vector<GridPosition3> cells;
    for (const Puzzle::PuzzleSelector& selector : selectors) {
        cells.push_back(selector.cell);
        if (selector.id == 0) fail("Selector id must be greater than zero");
        if (selector.target && selector.target->value < 0) fail("Selector target must not be negative");
        const bool draft = selector.draftName || selector.draftId;
        if ((draft && selector.target) || selector.draftName == "" || selector.draftId == "") {
            fail("A puzzle selector must have a single nonempty target");
        }
        for (const Puzzle::SelectorRef& prerequisite : selector.prerequisites) {
            if (prerequisite.screen == 0 || prerequisite.id == 0) {
                fail("Selector prerequisite screen and id must be greater than zero");
            }
        }
        if (hasTwice(selector.prerequisites)) fail("Duplicate selector prerequisite");
    }
    if (hasTwice(cells, gridOrder)) fail("Puzzle contains more than one selector at the same cell");
}

void sortLinkNames(std::vector<Puzzle::LinkGroupName>& groups)
{
    for (const Puzzle::LinkGroupName& group : groups) {
        if (!linkColors::valid(group.color)) {
            fail("Link group color components must be finite values from zero to one");
        }
        if (!Puzzle::isValidLinkGroupName(group.name)) {
            fail("Link group name must be nonblank single-line UTF-8 text within ",
                std::to_string(Puzzle::maxLinkGroupNameBytes), " bytes");
        }
    }
    const auto key = [](const Puzzle::LinkGroupName& group) {
        return std::pair(group.kind, linkColors::key(group.color));
    };
    std::ranges::sort(groups, {}, key);
    if (std::ranges::adjacent_find(groups, {}, key) != groups.end()) {
        fail("Puzzle contains duplicate names for the same link group");
    }
}

void sortFences(Puzzle::Definition& board)
{
    for (const Puzzle::Fence& fence : board.fences) {
        const bool grate = fence.tile == TileType::GrateFloor;
        if ((!tileTypeIsFence(fence.tile) && !grate) || !symbolAt(board.layers, fence.cell)) {
            fail("Fence requires a valid edge and cell inside the board");
        }
        const TileType below = Puzzle::authoredTile(board.layers, fence.cell);
        if (grate && below != TileType::Air && !tileTypeFitsUnderGrate(below)) {
            fail("A grate cannot lie over '", tileTypeName(below), "' in its own cell");
        }
    }
    settleGrates(board);
    std::ranges::sort(board.fences, {}, &Puzzle::Fence::edgeKey);
    if (std::ranges::adjacent_find(board.fences, {}, &Puzzle::Fence::edgeKey) != board.fences.end()) {
        fail("Duplicate fence edge");
    }
}

void requireGround(const Puzzle::Definition& board)
{
    std::vector<linkColors::Key> colors;
    for (const Puzzle::GroundSplat& splat : board.groundSplats) {
        if (splat.name.empty() || splat.base.empty() || splat.detail.empty() || splat.mask.empty()) {
            fail("Ground splat names and texture names must not be empty");
        }
        if (!linkColors::valid(splat.color) || !linkColors::valid(splat.rockColor)) {
            fail("Ground splat colors must be finite and in [0, 1]");
        }
        if (findIn(board.groundSplats, splat.name, &Puzzle::GroundSplat::name) != &splat) {
            fail("Ground splat names must be unique within a board");
        }
        colors.push_back(linkColors::key(splat.color));
        if (std::ranges::count(colors, colors.back()) > 1) {
            fail("Ground splat colors must be unique within a board");
        }
    }
    std::vector<GridPosition3> cells;
    for (const Puzzle::GroundPaint& paint : board.groundPaint) {
        if (paint.splat.empty() ? !paint.rock.has_value()
                                : !contains(board.groundSplats, paint.splat, &Puzzle::GroundSplat::name)) {
            fail(paint.splat.empty() ? "Ground paint must name a splat map or a rock"
                                     : "Ground paint references an unknown splat map");
        }
        if (paint.rock && !linkColors::valid(paint.rock->color)) {
            fail("Ground rock colors must be finite and in [0, 1]");
        }
        if (!tileTypeHasSplatTop(Puzzle::authoredTile(board.layers, paint.cell))) {
            fail("Ground paint must reference a ground or cliff tile inside the board");
        }
        cells.push_back(paint.cell);
    }
    if (hasTwice(cells, gridOrder)) fail("Duplicate ground paint cell");
}

} // namespace

void settleGrates(Puzzle::Definition& board)
{
    std::erase_if(board.fences, [&](const Puzzle::Fence& fence) {
        if (fence.tile != TileType::GrateFloor) return false;
        char* symbol = symbolAt(board.layers, fence.cell);
        const TileType below = symbol ? charToTileType(*symbol).value_or(TileType::Air) : TileType::GrateFloor;
        if (below == TileType::Air) *symbol = tileTypeToChar(TileType::GrateFloor);
        return !tileTypeFitsUnderGrate(below);
    });
}

void canonicalize(Puzzle::Definition& board)
{
    if (board.waterLayer && *board.waterLayer >= board.layers.size()) {
        fail("Water layer must refer to an existing layer");
    }
    if (board.cameraAngles && !board.cameraAngles->valid()) {
        fail("Camera angles must be finite, with pitch in [0, 89] and yaw in [-180, 180]");
    }
    if (board.zoom && !board.zoom->valid()) {
        fail("Board zoom requires a box of at least one tile and a scale in [0.1, 10]");
    }
    if (board.lighting && !board.lighting->valid()) {
        fail("Board lighting requires a valid mood, azimuth in [-180, 180] and tilt in [-90, 90]");
    }
    if (board.waterLook && !board.waterLook->valid()) {
        fail("Board water requires a color and a depth in [0, 1], and a clarity in [0.05, 0.95]");
    }
    if (board.weather && !board.weather->valid()) {
        fail("Board weather requires an intensity in [0.05, 1], a wind and a clearness in [0, 1], "
             "and a direction in [0, 360]");
    }
    if (board.backgroundIslands.islands) requireIslands(*board.backgroundIslands.islands);
    std::ranges::for_each(board.decorations, requireDecoration);

    sortSelectors(board.selectors);
    sortByCell(board.lecterns, "Lectern");
    sortDevices(board.gates, "Gate");
    for (const Puzzle::Gate& gate : board.gates) {
        if (gate.enemyGate && !gate.pressurePlates.empty()) fail("Enemy gates cannot link to pressure plates");
    }
    sortDevices(board.rotators, "Rotator");
    sortDevices(board.pistons, "Piston");
    sortDevices(board.lockPlates, "LockPlate");
    sortDevices(board.minecarts, "Minecart");
    for (const Puzzle::Minecart& minecart : board.minecarts) {
        if (minecart.initialDirection > 3) fail("Minecart direction must be from 0 (north) to 3 (west)");
    }
    sortColored(board.elevators, "Elevator");
    std::ranges::for_each(board.elevators, requireStops);
    sortColored(board.portals, "Portal");
    sortColored(board.objectLinks, "Object link");
    sortColored(board.linkColors, "Link color");
    sortLinkNames(board.linkGroupNames);
    sortByCell(board.plates, "Plate");
    for (const Puzzle::Plate& plate : board.plates) {
        if (!tileTypeIsPlate(plate.tile) && !tileTypeIsRail(plate.tile)) {
            fail("Plate records must name a plate tile (Pressure, End, Portal, Rotator or Rail)");
        }
    }
    takeFencesFromRows(board);
    sortFences(board);

    requireGround(board);
    sortByCell(board.groundPaint, "Ground paint");
    sortByCell(board.tileRotations, "Tile rotation");
    for (const Puzzle::TileRotation& rotation : board.tileRotations) {
        if (rotation.quarterTurns < 1 || rotation.quarterTurns > 3) {
            fail("Tile rotation quarterTurns must be from 1 to 3; omit zero rotations");
        }
        if (Puzzle::authoredTile(board.layers, rotation.cell) == TileType::Air) {
            fail("Tile rotation must reference a non-air tile inside the board");
        }
    }
}

} // namespace puzzleRecords

void Puzzle::validateGroundSplats(const Definition& definition, std::string_view sourceName)
{
    puzzleRecords::inSource(sourceName, [&] { puzzleRecords::requireGround(definition); });
}

bool Puzzle::isValidLinkGroupName(std::string_view name)
{
    return name.size() <= maxLinkGroupNameBytes && name.find_first_not_of(' ') != std::string_view::npos &&
        isSingleLineText(name);
}

} // namespace sokoban
