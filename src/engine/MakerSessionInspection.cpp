#include "engine/MakerSession.hpp"

#include "engine/EditorParts.hpp"
#include "engine/Lookup.hpp"
#include "engine/TileTypes.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <utility>

// The properties of one tile, and changing them in place.
namespace sokoban {
namespace {

bool hasFence(const std::vector<Puzzle::Fence>& fences, const Puzzle::Fence& fence)
{
    return std::ranges::binary_search(fences, fence.edgeKey(), {}, &Puzzle::Fence::edgeKey);
}

// Everything in a cell, in the order that the inspector goes through it.
FrameArray<TileType> stackAt(const PuzzleEditor& editor, GridPosition3 cell, FrameArena* arena)
{
    // At most a selector, a plate, the tile, four fences, a grate and water.
    FrameArray<TileType> stack(arena, 9);
    if (editorParts::recordAt(editor.selectors(), cell)) stack.push_back(TileType::Air);

    // Keep the existing device controls first on covered locks and lifts.
    // Everything sharing the cell remains independently selectable.
    const auto top = Puzzle::authoredTile(editor.documentLayers(), cell);
    const auto plate = editor.documentPlateAt(cell);
    const bool covered = plate && *plate != top;
    const bool deviceFirst = plate == TileType::LockPlate || plate == TileType::Elevator;
    if (covered && deviceFirst) stack.push_back(*plate);
    if (top != TileType::Air && !tileTypeIsWater(top)) stack.push_back(top);
    if (covered && !deviceFirst) stack.push_back(*plate);
    for (const auto side : { TileType::FenceNorth, TileType::FenceEast, TileType::FenceSouth, TileType::FenceWest }) {
        // An edge that the next cell owns is inspected there.
        if (contains(editor.fences(), Puzzle::Fence { cell, side })) stack.push_back(side);
    }
    if (contains(editor.fences(), Puzzle::Fence { cell, TileType::GrateFloor })) stack.push_back(TileType::GrateFloor);
    // Keep water in the same slot when a stream replaces implicit water
    // underneath a fence.
    if (tileTypeIsWater(top)) stack.push_back(top);
    else if (top == TileType::Air && editor.waterLayer() == static_cast<uint32_t>(cell.z))
        stack.push_back(TileType::Water);
    return stack;
}

} // namespace

bool MakerSession::inspectTile(GridPosition3 cell)
{
    endStroke();
    if (editor_.layerLocked()) cell.z = static_cast<int>(editor_.activeLayer());
    clearTileInspection();
    if (!tilePropertiesAt(cell, nullptr)) {
        const auto address = screenCell(cell);
        return refuse(address && address->screen != currentScreen_
            ? MakerText::SwitchToThatOverworldScreenTo : MakerText::SelectATileToInspectIts);
    }
    inspectedCell_ = cell;
    status_.clear();
    return true;
}

void MakerSession::clearTileInspection()
{
    inspectedCell_.reset();
    inspectedFocus_ = 0;
    otherInspectedFences_.clear();
}

std::optional<MakerSession::TileProperties> MakerSession::tileProperties(FrameArena* arena) const
{
    return inspectedCell_ ? tilePropertiesAt(*inspectedCell_, arena) : std::nullopt;
}

std::optional<MakerSession::TileProperties> MakerSession::tilePropertiesAt(
    GridPosition3 cell, FrameArena* arena) const
{
    if (!editor_.onBoard(cell)) return std::nullopt;
    TileProperties properties { .cell = cell, .stack = stackAt(editor_, cell, arena) };
    const auto& stack = properties.stack;
    if (stack.empty()) return std::nullopt;

    properties.focus = inspectedFocus_ < stack.size() ? inspectedFocus_ : 0;
    // An edge can change its position in the stack when rotated or undone.
    // Keep following it by excluding the other fences that stayed put.
    if (!otherInspectedFences_.empty()) {
        const auto moved = std::ranges::find_if(stack, [&](TileType side) {
            return tileTypeIsFence(side) && !contains(otherInspectedFences_, side);
        });
        if (moved != stack.end()) properties.focus = static_cast<std::size_t>(moved - stack.begin());
    }
    const TileType tile = properties.tile = stack[properties.focus];
    properties.selector = tile == TileType::Air;
    properties.lectern = tileTypeIsLectern(tile);
    if (properties.selector) return properties;

    auto& variants = properties.variants = editor_.tileVariants(tile, arena);
    if (tileTypeIsFence(tile)) {
        // The opposite side of a shared edge may belong to a different screen.
        const auto taken = std::ranges::remove_if(variants, [&](TileType side) {
            return side != tile &&
                (hasFence(editor_.fences(), { cell, side }) || fenceAcross(cell, side, false));
        });
        variants.erase(taken.begin(), taken.end());
    }
    const TileType top = Puzzle::authoredTile(editor_.documentLayers(), cell);
    if (tile == top && rotateTileType(tile, 1) == tile)
        properties.rotationQuarterTurns = editor_.tileRotationQuarterTurns(cell);
    if (tileTypeIsGate(tile)) {
        if (const auto* gate = editorParts::recordAt(editor_.gates(), cell)) {
            properties.gateStartOpen = gate->startOpen;
            properties.gateLifts = gate->lifts;
        }
    } else if (tileTypeIsLockPlate(tile)) {
        if (const auto* lock = editorParts::recordAt(editor_.lockPlates(), cell))
            properties.lockPlateStartEnabled = lock->startEnabled;
    } else if (tileTypeIsMinecart(tile)) {
        if (const auto cart = editorParts::indexAt(editor_.minecarts(), cell)) {
            properties.minecartDirection = editor_.minecarts()[*cart].initialDirection;
            properties.minecartDirectionsMask =
                railConnectionMask(editor_.documentPlateAt(cell).value_or(TileType::Air));
            if (const auto& route = editor_.minecartRoutesView()[*cart])
                properties.minecartRoute = { route->cells.size(), route->stops.size(), route->loop };
        }
    } else if (tileTypeIsElevator(tile)) {
        if (const auto* elevator = editorParts::recordAt(editor_.elevators(), cell)) {
            properties.elevatorStops = FrameArray<int>(arena, elevator->levels.size());
            for (const int level : elevator->levels) (void)properties.elevatorStops.push_back(level);
        }
    }
    return properties;
}

bool MakerSession::setInspectionFocus(std::size_t focus)
{
    const auto properties = tileProperties();
    if (!properties || focus >= properties->stack.size() || focus == properties->focus) return false;
    inspectedFocus_ = focus;
    otherInspectedFences_.clear();
    status_.clear();
    return true;
}

bool MakerSession::setInspectedTileVariant(TileType tile)
{
    endStroke();
    const auto properties = tileProperties();
    if (!properties || properties->tile == tile || !contains(properties->variants, tile) ||
        !editBoard([&] { return editor_.setTileVariant(properties->cell, properties->tile, tile); }))
        return false;
    if (tileTypeIsFence(tile)) {
        otherInspectedFences_.clear();
        for (const auto side : properties->stack) {
            if (tileTypeIsFence(side) && side != properties->tile) otherInspectedFences_.push_back(side);
        }
    }
    return true;
}

// Changes a property, if the inspected tile has it.
bool MakerSession::editInspected(auto TileProperties::* property, const auto& edit)
{
    endStroke();
    const auto properties = tileProperties();
    return properties && *properties.*property && editBoard([&] { return edit(properties->cell); });
}

bool MakerSession::setInspectedTileRotation(uint32_t quarterTurns)
{
    return editInspected(&TileProperties::rotationQuarterTurns, [&](GridPosition3 cell) {
        return editor_.setAuthoredTileRotation(cell, quarterTurns);
    });
}

bool MakerSession::setInspectedGateStartOpen(bool startOpen)
{
    return editInspected(&TileProperties::gateStartOpen, [&](GridPosition3 cell) {
        return editor_.setGateStartOpen(*editorParts::indexAt(editor_.gates(), cell), startOpen);
    });
}

bool MakerSession::setInspectedGateLifts(bool lifts)
{
    return editInspected(&TileProperties::gateLifts, [&](GridPosition3 cell) {
        return editor_.setGateLifts(*editorParts::indexAt(editor_.gates(), cell), lifts);
    });
}

bool MakerSession::setInspectedLockPlateStartEnabled(bool startEnabled)
{
    return editInspected(&TileProperties::lockPlateStartEnabled, [&](GridPosition3 cell) {
        return editor_.setLockPlateStartEnabled(*editorParts::indexAt(editor_.lockPlates(), cell), startEnabled);
    });
}

bool MakerSession::setInspectedMinecartDirection(uint8_t direction)
{
    return editInspected(&TileProperties::minecartDirection, [&](GridPosition3 cell) {
        return editor_.setMinecartInitialDirection(*editorParts::indexAt(editor_.minecarts(), cell), direction);
    });
}

bool MakerSession::setElevatorRoute(GridPosition3 cell, std::vector<int> stops)
{
    endStroke();
    const auto elevator = editorParts::indexAt(editor_.elevators(), cell);
    if (!elevator) return refuse(MakerText::TheSelectedElevatorIsNoLonger);
    return editBoard([&] { return editor_.setElevatorLevels(*elevator, std::move(stops)); });
}

} // namespace sokoban
