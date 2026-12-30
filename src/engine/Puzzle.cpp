#include "engine/Puzzle.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Lookup.hpp"
#include "engine/PuzzleRecords.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace sokoban {
namespace {

using puzzleRecords::fail;

// The first device that a signal source drives, or null.
auto* drivenBy(const auto& devices, GridPosition3 source)
{
    const auto found = std::ranges::find_if(
        devices, [source](const auto& device) { return contains(device.pressurePlates, source); });
    return found == devices.end() ? nullptr : &*found;
}

} // namespace

Puzzle Puzzle::loadFromDefinition(Definition definition, std::string_view sourceName)
{
    return puzzleRecords::inSource(sourceName, [&] {
        if (definition.layers.empty()) fail("Puzzle contains no layers");
        puzzleRecords::canonicalize(definition);

        Puzzle puzzle;
        puzzle.coveredPlates_ = std::move(definition.plates);
        puzzle.readTiles(definition);
        puzzle.framedBox_ = definition.zoom ? *definition.zoom : *automaticZoom(definition);
        puzzle.fences_ = std::move(definition.fences);
        puzzle.layGrates();
        puzzle.gates_ = std::move(definition.gates);
        puzzle.rotators_ = std::move(definition.rotators);
        puzzle.pistons_ = std::move(definition.pistons);
        puzzle.lockPlates_ = std::move(definition.lockPlates);
        puzzle.elevators_ = std::move(definition.elevators);
        puzzle.minecarts_ = std::move(definition.minecarts);
        puzzle.portals_ = std::move(definition.portals);
        puzzle.objectLinks_ = std::move(definition.objectLinks);
        puzzle.selectors_ = std::move(definition.selectors);
        puzzle.lecterns_ = std::move(definition.lecterns);
        puzzle.waterLayer_ = definition.waterLayer;
        puzzle.cameraAngles_ = definition.cameraAngles;
        puzzle.lighting_ = definition.lighting;
        puzzle.waterLook_ = definition.waterLook;
        puzzle.weather_ = definition.weather;
        puzzle.levelType_ = definition.levelType;
        puzzle.islandBiome_ = definition.islandBiome;
        if (definition.levelType == LevelType::Floating && definition.backgroundIslands.islands) {
            puzzle.backgroundIslands_ = std::move(*definition.backgroundIslands.islands);
        }
        puzzle.decorations_ = std::move(definition.decorations);
        puzzle.groundSplats_ = std::move(definition.groundSplats);
        puzzle.groundPaint_ = std::move(definition.groundPaint);
        puzzle.tileRotations_ = std::move(definition.tileRotations);

        puzzle.requireRecords();
        puzzle.findWaterGates();
        puzzle.findMinecartRoutes();
        puzzle.finishLecterns();
        return puzzle;
    });
}

// Sorts the tiles of the rows into those that stay, and the units and other
// pieces that the game starts with.
void Puzzle::readTiles(const Definition& definition)
{
    depth_ = static_cast<uint32_t>(definition.layers.size());
    for (const auto& rows : definition.layers) {
        height_ = std::max(height_, static_cast<uint32_t>(rows.size()));
        for (const std::string& row : rows) width_ = std::max(width_, static_cast<uint32_t>(row.size()));
    }
    if (width_ == 0 || height_ == 0) fail("Puzzle has no tiles");
    tiles_.assign(tileIndex({ 0, 0, static_cast<int>(depth_) }), TileType::Air);
    plates_ = tiles_;
    character_ = definition.character.value_or(CharacterType::Rogue);

    // The covered plates are in the order of the cells.
    auto covered = coveredPlates_.begin();
    authored::forEachCell(definition.layers, [&](GridPosition3 cell, char symbol) {
        const auto read = charToTileType(symbol);
        if (!read) fail("Unknown puzzle tile character: '", std::string(1, symbol), "'");
        const TileType tile = *read;

        if (tileTypeIsPlayerStart(tile)) {
            playerStarts_.push_back({ cell, characterForStartTile(tile, character_) });
        } else if (const auto wardrobe = wardrobeCharacterForTile(tile)) {
            wardrobes_.push_back({ .cell = cell, .character = *wardrobe });
        } else if (tileTypeIsMovableObject(tile)) {
            movableTiles_.push_back({ .type = tile, .position = cell });
        } else if (tile == TileType::Enemy) {
            enemyStarts_.push_back(cell);
        }

        TileType plate = tileTypeIsPlate(tile) ? tile : TileType::Air;
        if (covered != coveredPlates_.end() && covered->cell == cell) {
            if (!tileTypeCanCoverSurface(tile, covered->tile)) {
                fail("A '@plate' record must lie beneath a unit, mirror, gate or water (or a minecart or minecart gate) "
                     "compatible with its surface, not '", tileTypeName(tile), "'");
            }
            plate = covered++->tile;
        }
        const std::size_t index = tileIndex(cell);
        plates_[index] = plate;
        tiles_[index] = tileTypeOccupiesBoardCell(tile) ? plate : tile;
        if (tileTypeIsSignalSource(plate)) pressurePlates_.push_back(cell);
        if (plate == TileType::GemReceiver) gemReceivers_.push_back(cell);
        if (tileTypeIsPowerup(plate)) powerups_.push_back({ cell, plate });
        if (plate == TileType::End) ends_.push_back(cell);
    });
    if (covered != coveredPlates_.end()) {
        fail("A '@plate' record must lie beneath a unit, mirror, gate or water (or a minecart or minecart gate)");
    }
    if (playerStarts_.empty()) fail("Puzzle is missing a hero start tile");
    playerStart_ = playerStarts_.front().position;
    character_ = playerStarts_.front().character;
}

// Checks the records against the tiles.
void Puzzle::requireRecords() const
{
    // Whether a cell has such a tile, on its own or beneath whatever covers it.
    const auto hasTile = [this](std::size_t index, bool (*isTile)(TileType)) {
        return isTile(tiles_[index]) || isTile(plates_[index]);
    };
    const auto cellHasTile = [&](GridPosition3 cell, bool (*isTile)(TileType)) {
        return inBounds(cell) && hasTile(tileIndex(cell), isTile);
    };
    // Every device stands on its own tile, every such tile has a device, and
    // only signal sources drive it.
    const auto requireDevices = [&](const auto& devices, std::string_view kind, std::string_view record,
                                    bool (*isTile)(TileType)) {
        for (const auto& device : devices) {
            if (!cellHasTile(device.cell, isTile)) {
                fail("The cell of an '@", record, "' record must contain its tile: ", kind);
            }
            if constexpr (requires { device.pressurePlates; }) {
                for (const GridPosition3 source : device.pressurePlates) {
                    if (!cellHasTile(source, tileTypeIsSignalSource)) {
                        fail(kind, " links must refer to Pressure, Button or Lever tiles");
                    }
                }
            }
        }
        std::size_t tiles = 0;
        for (std::size_t index = 0; index < tiles_.size(); ++index) tiles += hasTile(index, isTile);
        if (tiles != devices.size()) fail("Every ", kind, " tile requires an '@", record, "' metadata record");
    };
    requireDevices(gates_, "Gate", "gate", tileTypeIsGate);
    for (const Gate& gate : gates_) {
        if (gate.enemyGate != (authoredTileAt(gate.cell) == TileType::EnemyGate)) {
            fail("Only the record of an Enemy Gate tile can have 'enemyGate'");
        }
        if (gate.enemyArea && !gate.enemyGate) fail("Only an Enemy Gate can have an 'enemyArea'");
    }
    requireDevices(pistons_, "Piston", "piston", tileTypeIsPiston);
    requireDevices(rotators_, "Rotator", "rotator", tileTypeIsRotator);
    requireDevices(lockPlates_, "LockPlate", "lockplate", tileTypeIsLockPlate);
    requireDevices(minecarts_, "Minecart", "minecart", tileTypeIsMinecart);
    requireDevices(elevators_, "Elevator", "elevator", tileTypeIsElevator);
    for (const Elevator& elevator : elevators_) {
        if (std::cmp_greater_equal(std::ranges::max(elevator.levels), depth_)) {
            fail("Elevator stop levels must refer to existing layers");
        }
    }
    for (const Portal& portal : portals_) {
        if (!cellHasTile(portal.cell, tileTypeIsPortal)) {
            fail("Portal metadata cell must contain a Portal tile");
        }
    }
    for (const ObjectLink& link : objectLinks_) {
        const auto* hero = findIn(playerStarts_, link.cell, &PlayerStart::position);
        if (!hero && !contains(movableTiles_, link.cell, &MovableTile::position)) {
            fail("Object link metadata cell must contain a movable object or a hero");
        }
        for (const ObjectLink& other : objectLinks_) {
            if (other.scope != link.scope || !linkColors::same(other.color, link.color)) continue;
            const auto* joined = findIn(playerStarts_, other.cell, &PlayerStart::position);
            if (!hero != !joined || (hero && hero->character != joined->character)) {
                fail("Only heroes of one kind can move as one, and not together with objects");
            }
        }
    }
    for (const PuzzleSelector& selector : selectors_) {
        if (!isWalkable(selector.cell)) {
            fail("Selector ", std::to_string(selector.id), " must be placed on a supported walkable cell");
        }
    }
    forEachCell([this](GridPosition3 cell) {
        if (tileAt(cell) == TileType::Ladder && std::ranges::none_of(sideOffsets,
                [&](GridPosition side) { return tileTypeIsGround(tileAt(cell + side)); })) {
            fail("Ladder tile 'L' must be next to a ground tile on the same layer");
        }
    });
}

void Puzzle::findWaterGates()
{
    const auto isWater = [this](GridPosition3 cell) {
        // Past the board's edge its water layer goes on as open sea.
        return inBounds(cell) ? tileTypeIsWater(tileAt(cell)) || gateHoldsWater(cell)
            : waterLayer_ == static_cast<uint32_t>(cell.z);
    };
    // Each pass lets the water one gate further in.
    for (bool found = true; found;) {
        found = false;
        for (const Gate& gate : gates_) {
            const auto [x, y, z] = gate.cell;
            if (gateHoldsWater(gate.cell) ||
                (!isWater({ x - 1, y, z }) && !isWater({ x + 1, y, z }) &&
                    !isWater({ x, y - 1, z }) && !isWater({ x, y + 1, z }))) {
                continue;
            }
            waterGates_.push_back(gate.cell);
            found = true;
        }
    }
}

void Puzzle::findMinecartRoutes()
{
    const auto railAt = [this](GridPosition3 cell) { return plateAt(cell).value_or(tileAt(cell)); };
    for (const Minecart& minecart : minecarts_) {
        const TileType stop = railAt(minecart.cell);
        if (!tileTypeIsRailStop(stop)) fail("A Minecart must be authored on top of a Rail Stop");
        if (railDirection(stop, minecart.initialDirection) != minecart.initialDirection) {
            fail("Minecart initial direction must follow its starting Rail Stop");
        }
        minecartRoutes_.push_back(buildMinecartRoute(minecart, railAt));
    }
}

// Unconfigured stands still read as a blank book while being authored.
void Puzzle::finishLecterns()
{
    std::vector<Lectern> lecterns;
    auto written = lecterns_.begin();
    forEachCell([&](GridPosition3 cell) {
        if (!tileTypeIsLectern(authoredTileAt(cell))) return;
        if (written != lecterns_.end() && written->cell == cell) lecterns.push_back(std::move(*written++));
        else lecterns.push_back({ .cell = cell, .text = {} });
    });
    if (written != lecterns_.end()) fail("Lectern metadata must reference a Lectern tile");
    lecterns_ = std::move(lecterns);
}

Puzzle::MinecartRoute Puzzle::buildMinecartRoute(
    const Minecart& minecart, const std::function<TileType(GridPosition3)>& railAt)
{
    // Whether two rails meet: the one at the cell, and the next one that way.
    const auto connects = [&](GridPosition3 cell, uint32_t direction) {
        const auto reaches = [&](GridPosition3 rail, uint32_t side) {
            return (railConnectionMask(railAt(rail)) >> side & 1U) != 0;
        };
        return reaches(cell, direction) && reaches(cell + sideOffsets[direction], (direction + 2) % 4);
    };
    MinecartRoute route { .cells = { minecart.cell }, .stops = { minecart.cell }, .stopCellIndices = { 0 } };
    if (minecart.initialDirection > 3 || !connects(minecart.cell, minecart.initialDirection)) return route;

    GridPosition3 previous = minecart.cell;
    GridPosition3 current = previous + sideOffsets[minecart.initialDirection];
    while (current != minecart.cell) {
        if (contains(route.cells, current)) {
            fail("Minecart rail route intersects itself before returning to its start");
        }
        route.cells.push_back(current);
        if (tileTypeIsRailStop(railAt(current))) {
            route.stops.push_back(current);
            route.stopCellIndices.push_back(route.cells.size() - 1);
        }
        std::optional<GridPosition3> next;
        for (uint32_t direction = 0; direction < sideOffsets.size(); ++direction) {
            const GridPosition3 neighbor = current + sideOffsets[direction];
            if (neighbor == previous || !connects(current, direction)) continue;
            if (next) fail("Minecart rail route branches");
            next = neighbor;
        }
        if (!next) return route;
        previous = std::exchange(current, *next);
    }
    route.loop = true;
    return route;
}

std::optional<BoardZoom> Puzzle::automaticZoom(const Definition& definition)
{
    std::optional<BoardZoom> zoom;
    const auto include = [&zoom](GridPosition3 cell) {
        if (!zoom) zoom = BoardZoom { .cell = cell };
        zoom->include(cell);
    };
    authored::forEachCell(definition.layers, [&](GridPosition3 cell, char symbol) {
        if (tileTypeAffectsCameraFit(charToTileType(symbol).value_or(TileType::Air))) include(cell);
    });
    for (const Fence& fence : definition.fences) include(fence.cell);
    for (const Elevator& elevator : definition.elevators) {
        for (const int level : elevator.levels) include({ elevator.cell.x, elevator.cell.y, level });
    }
    return zoom;
}

TileType Puzzle::authoredTile(const LayerRows& layers, GridPosition3 cell)
{
    const char* symbol = puzzleRecords::symbolAt(layers, cell);
    return symbol ? charToTileType(*symbol).value_or(TileType::Air) : TileType::Air;
}

uint32_t Puzzle::tileRotationQuarterTurns(GridPosition3 cell) const
{
    const auto found = std::ranges::lower_bound(tileRotations_, gridOrder(cell), {},
        [](const TileRotation& rotation) { return gridOrder(rotation.cell); });
    return found == tileRotations_.end() || found->cell != cell ? 0u : found->quarterTurns;
}

Puzzle::GroundLook Puzzle::groundLookAt(
    const std::vector<GroundSplat>& splats, const std::vector<GroundPaint>& paint, GridPosition3 cell)
{
    const GroundPaint* own = findIn(paint, cell, &GroundPaint::cell);
    const GroundSplat* splat = own ? findIn(splats, own->splat, &GroundSplat::name) : nullptr;
    if (!splat && !splats.empty()) splat = &splats.front();
    if (own && own->rock) return { splat, *own->rock };
    return { splat, splat ? splat->rock() : GroundRock {} };
}

TileType Puzzle::tileAt(GridPosition3 position) const
{
    if (!inBounds(position)) return TileType::Air;
    const TileType authored = authoredTileAt(position);
    return authored == TileType::Air && waterLayer_ == static_cast<uint32_t>(position.z) ? TileType::Water : authored;
}

TileType Puzzle::authoredTileAt(GridPosition3 position) const
{
    return tiles_[tileIndex(position)];
}

std::optional<TileType> Puzzle::supportingTileAt(GridPosition3 position) const
{
    --position.z;
    if (hasGrate(position)) return TileType::GrateFloor;
    return inBounds(position) ? std::optional(tileAt(position)) : std::nullopt;
}

bool Puzzle::inBounds(GridPosition3 position) const
{
    return inStandingBounds(position) && position.z < static_cast<int>(depth_);
}

bool Puzzle::inStandingBounds(GridPosition3 position) const
{
    return position.x >= 0 && position.y >= 0 && position.z >= 0 && position.x < static_cast<int>(width_) &&
        position.y < static_cast<int>(height_) && position.z <= static_cast<int>(depth_);
}

bool Puzzle::hasFenceBetween(GridPosition3 from, GridPosition3 to) const
{
    if (fences_.empty() || from.z != to.z) return false;
    const bool eastWest = from.y == to.y && std::abs(int64_t { from.x } - to.x) == 1;
    const bool northSouth = from.x == to.x && std::abs(int64_t { from.y } - to.y) == 1;
    if (!eastWest && !northSouth) return false;
    const std::array<int, 4> edge { from.z, std::max(from.y, to.y), std::max(from.x, to.x), eastWest };
    return std::ranges::binary_search(fences_, edge, {}, &Fence::edgeKey);
}

void Puzzle::layGrates()
{
    const auto lay = [this](GridPosition3 cell) {
        if (grates_.empty()) grates_.assign(tiles_.size(), 0);
        grates_[tileIndex(cell)] = 1;
    };
    forEachCell([&](GridPosition3 cell) {
        if (tileAt(cell) == TileType::GrateFloor) lay(cell);
    });
    for (const Fence& fence : fences_) {
        if (fence.tile == TileType::GrateFloor) lay(fence.cell);
    }
}

bool Puzzle::hasGrate(GridPosition3 cell) const
{
    return !grates_.empty() && inBounds(cell) && grates_[tileIndex(cell)] != 0;
}

bool Puzzle::isWalkable(GridPosition3 position) const
{
    if (!inBounds(position)) return false;
    const TileType tile = tileAt(position);
    const std::optional<TileType> support = supportingTileAt(position);
    return tileTypeIsElevator(tile) ||
        (tileTypeAllowsEntity(tile) && support && tileTypeSupportsEntity(*support));
}

bool Puzzle::isEnd(GridPosition3 position) const
{
    return tileAt(position) == TileType::End || plateAt(position) == TileType::End;
}

std::optional<TileType> Puzzle::plateAt(GridPosition3 cell) const
{
    if (!inBounds(cell)) return std::nullopt;
    const TileType plate = plates_[tileIndex(cell)];
    return plate == TileType::Air ? std::nullopt : std::optional(plate);
}

const Puzzle::Lectern* Puzzle::lecternAt(GridPosition3 cell) const
{
    return findIn(lecterns_, cell, &Lectern::cell);
}

const Puzzle::PuzzleSelector* Puzzle::selectorAt(GridPosition3 cell) const
{
    return findIn(selectors_, cell, &PuzzleSelector::cell);
}

const Puzzle::Wardrobe* Puzzle::wardrobeAt(GridPosition3 cell) const
{
    return findIn(wardrobes_, cell, &Wardrobe::cell);
}

const Puzzle::Gate* Puzzle::gateAt(GridPosition3 cell) const
{
    return findIn(gates_, cell, &Gate::cell);
}

bool Puzzle::gateHoldsWater(GridPosition3 cell) const
{
    return contains(waterGates_, cell);
}

const Puzzle::Rotator* Puzzle::rotatorAt(GridPosition3 cell) const
{
    return findIn(rotators_, cell, &Rotator::cell);
}

const Puzzle::Piston* Puzzle::pistonAt(GridPosition3 cell) const
{
    return findIn(pistons_, cell, &Piston::cell);
}

const Puzzle::LockPlate* Puzzle::lockPlateAt(GridPosition3 cell) const
{
    return findIn(lockPlates_, cell, &LockPlate::cell);
}

const Puzzle::Elevator* Puzzle::elevatorAt(GridPosition3 cell) const
{
    return findIn(elevators_, cell, &Elevator::cell);
}

const Puzzle::Minecart* Puzzle::minecartAt(GridPosition3 cell) const
{
    return findIn(minecarts_, cell, &Minecart::cell);
}

const Puzzle::Portal* Puzzle::portalAt(GridPosition3 cell) const
{
    return findIn(portals_, cell, &Portal::cell);
}

const Puzzle::Gate* Puzzle::gateForPressurePlate(GridPosition3 cell) const
{
    return drivenBy(gates_, cell);
}

const Puzzle::Rotator* Puzzle::rotatorForPressurePlate(GridPosition3 cell) const
{
    return drivenBy(rotators_, cell);
}

const Puzzle::Piston* Puzzle::pistonForPressurePlate(GridPosition3 cell) const
{
    return drivenBy(pistons_, cell);
}

const Puzzle::LockPlate* Puzzle::lockPlateForPressurePlate(GridPosition3 cell) const
{
    return drivenBy(lockPlates_, cell);
}

const Puzzle::Minecart* Puzzle::minecartForPressurePlate(GridPosition3 cell) const
{
    return drivenBy(minecarts_, cell);
}

std::optional<Vec3> Puzzle::pressurePlateLinkColor(GridPosition3 cell) const
{
    if (const Gate* gate = gateForPressurePlate(cell)) return gate->color;
    if (const Rotator* rotator = rotatorForPressurePlate(cell)) return rotator->color;
    if (const LockPlate* lockPlate = lockPlateForPressurePlate(cell)) return lockPlate->color;
    if (const Minecart* minecart = minecartForPressurePlate(cell)) return minecart->color;
    if (const Piston* piston = pistonForPressurePlate(cell)) return piston->color;
    return std::nullopt;
}

std::size_t Puzzle::Elevator::startStop() const
{
    const int* found = findIn(levels, cell.z);
    return found ? static_cast<std::size_t>(found - levels.data()) : 0;
}

std::optional<GridPosition3> Puzzle::portalExit(GridPosition3 cell) const
{
    const Portal* entrance = portalAt(cell);
    if (!entrance) return std::nullopt;
    const Portal* exit = nullptr;
    for (const Portal& candidate : portals_) {
        if (candidate.cell == cell || candidate.overworldPair != entrance->overworldPair) continue;
        if (entrance->overworldPair == 0 && (candidate.scope != entrance->scope ||
                !linkColors::same(candidate.color, entrance->color))) continue;
        if (exit) return std::nullopt;
        exit = &candidate;
    }
    return exit ? std::optional(exit->cell) : std::nullopt;
}

std::optional<Puzzle::PortalCrossing> Puzzle::portalCrossing(
    GridPosition3 from, GridPosition direction) const
{
    const TileType entrance = plateAt(from).value_or(TileType::Air);
    if (!tileTypeIsPortal(entrance) || portalEdgeOffset(entrance) != direction) return std::nullopt;
    const auto exit = portalExit(from);
    const TileType portal = exit ? plateAt(*exit).value_or(TileType::Air) : TileType::Air;
    return tileTypeIsPortal(portal) ? std::optional(crossingInto(*exit, portal, direction)) : std::nullopt;
}

Puzzle::PortalCrossing Puzzle::crossingInto(GridPosition3 exit, TileType tile, GridPosition direction)
{
    const GridPosition edge = portalEdgeOffset(tile);
    const GridPosition outgoing { -edge.x, -edge.y };
    int turns = 0;
    for (; direction != outgoing; ++turns) direction = { -direction.y, direction.x };
    return { exit, outgoing, turns };
}

std::size_t Puzzle::leadingStart(std::size_t playerIndex) const
{
    const auto linkOf = [&](std::size_t index) {
        return findIn(objectLinks_, playerStarts_[index].position, &ObjectLink::cell);
    };
    if (const ObjectLink* own = linkOf(playerIndex)) {
        for (std::size_t index = 0; index < playerIndex; ++index) {
            const ObjectLink* other = linkOf(index);
            if (other && other->scope == own->scope && linkColors::same(other->color, own->color)) return index;
        }
    }
    return playerIndex;
}

std::optional<Vec3> Puzzle::movableLinkColor(std::size_t movableIndex) const
{
    if (movableIndex >= movableTiles_.size()) return std::nullopt;
    const ObjectLink* link = findIn(objectLinks_, movableTiles_[movableIndex].position, &ObjectLink::cell);
    return link ? std::optional(link->color) : std::nullopt;
}

bool Puzzle::movablesAreLinked(std::size_t left, std::size_t right) const
{
    if (left >= movableTiles_.size() || right >= movableTiles_.size()) return false;
    const auto* first = findIn(objectLinks_, movableTiles_[left].position, &ObjectLink::cell);
    const auto* second = findIn(objectLinks_, movableTiles_[right].position, &ObjectLink::cell);
    return first && second && first->scope == second->scope && linkColors::same(first->color, second->color);
}

} // namespace sokoban
