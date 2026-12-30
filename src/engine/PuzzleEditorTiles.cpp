#include "engine/PuzzleEditor.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/EditorParts.hpp"
#include "engine/EditorTilePalette.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Lookup.hpp"
#include "engine/PuzzleRecords.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <utility>

// Placing and erasing single tiles, and the records that come with them.
namespace sokoban {
namespace {

// What a cell shows: the grid tile, and the plate or rail beneath it when it
// stands on one (an `@plate` record).
struct PaintedCell {
    TileType top = TileType::Air;
    std::optional<TileType> covered;

    bool operator==(const PaintedCell&) const = default;

    [[nodiscard]] TileType plate() const
    {
        return covered ? *covered : tileTypeIsPlate(top) || tileTypeIsRail(top) ? top : TileType::Air;
    }
};

PaintedCell paintedCell(const Puzzle::Definition& definition, GridPosition3 cell)
{
    const auto* covered = editorParts::recordAt(definition.plates, cell);
    return { .top = Puzzle::authoredTile(definition.layers, cell),
        .covered = covered ? std::optional(covered->tile) : std::nullopt };
}

// What a cell shows after painting `tile` over what it shows now.
//
// Plates (TileProperty::Plate) and what can stand on them stack instead of
// replacing each other: painting a unit or mirror on a plate keeps the plate
// underneath, painting a plate under a unit or mirror slides it beneath, and
// erasing a stacked cell lifts the occupant off and leaves the plate.
// Minecart gates likewise retain any rail underneath. Other tiles replace
// the whole stack.
PaintedCell stackPaint(PaintedCell current, TileType tile)
{
    if (tile == TileType::Air) return { .top = current.covered.value_or(TileType::Air) };
    // What fits below the bars of a grate leaves it where it is.
    if (tile == TileType::GrateFloor && tileTypeFitsUnderGrate(current.top)) return current;
    if (tileTypeCanCoverSurface(current.top, tile)) return { .top = current.top, .covered = tile };
    const TileType plate = current.plate();
    if (plate != TileType::Air && tileTypeCanCoverSurface(tile, plate)) return { .top = tile, .covered = plate };
    return { .top = tile };
}

} // namespace

bool PuzzleEditor::paintCell(GridPosition3 position)
{
    return setCellWithRotation(position, document_.selectedTile, document_.selectedTileQuarterTurns);
}

bool PuzzleEditor::setCell(GridPosition3 position, TileType tile)
{
    const bool same = onBoard(position) && authoredTileAt(position) == tile;
    return setCellWithRotation(position, tile, same ? tileRotationQuarterTurns(position) : 0);
}

bool PuzzleEditor::eraseCell(GridPosition3 position)
{
    // With a fence brush, a missed edge must never erase the underlying
    // occupant or a different edge. The same edge is reachable from either side.
    if (const auto edge = fenceToErase(position)) return eraseFence(*edge);
    if (tileTypeIsFence(selectedTile())) return false;
    // Under a stream is water, which the layer may supply.
    const bool leavesWater = tileTypeIsWaterStream(authoredTileAt(position)) &&
        document_.waterLayer != static_cast<uint32_t>(position.z);
    return setCell(position, leavesWater ? TileType::Water : TileType::Air);
}

std::optional<Puzzle::Fence> PuzzleEditor::fenceToErase(GridPosition3 position) const
{
    if (!onBoard(position) || fences().empty()) return std::nullopt;
    if (tileTypeIsFence(selectedTile()) || selectedTile() == TileType::GrateFloor) {
        const auto key = Puzzle::Fence { position, selectedTile() }.edgeKey();
        const auto edge = std::ranges::lower_bound(fences(), key, {}, &Puzzle::Fence::edgeKey);
        if (edge != fences().end() && edge->edgeKey() == key) return *edge;
    } else if (authoredTileAt(position) == TileType::Air) {
        if (const auto* fence = editorParts::recordAt(fences(), position)) return *fence;
    }
    return std::nullopt;
}

bool PuzzleEditor::eraseFence(Puzzle::Fence fence)
{
    return contains(document_.fences, fence) && edit("Removed fence.", [&] {
        std::erase(document_.fences, fence);
        document_.activeLayer = fence.cell.z;
    });
}

bool PuzzleEditor::addFence(Puzzle::Fence fence)
{
    if (std::ranges::binary_search(fences(), fence.edgeKey(), {}, &Puzzle::Fence::edgeKey)) return false;
    return edit("Placed " + std::string(tileTypeDisplayName(fence.tile)) + ".", [&] {
        growBoardTo(fence.cell);
        insertFence(fence);
        document_.activeLayer = fence.cell.z;
    });
}

void PuzzleEditor::insertFence(Puzzle::Fence fence)
{
    document_.fences.insert(
        std::ranges::lower_bound(document_.fences, fence.edgeKey(), {}, &Puzzle::Fence::edgeKey), fence);
}

// Changing the tile in a cell without repainting it.

std::vector<TileType> PuzzleEditor::tileVariants(TileType tile) const
{
    const FrameArray<TileType> choices = tileVariants(tile, nullptr);
    return { choices.begin(), choices.end() };
}

FrameArray<TileType> PuzzleEditor::tileVariants(TileType tile, FrameArena* arena) const
{
    FrameArray<TileType> choices(arena, tileTypeCount);
    const auto add = [&](std::span<const TileType> tiles) {
        for (const TileType choice : tiles) (void)choices.push_back(choice);
    };
    if (tileTypeIsBeamEmitter(tile)) {
        for (const auto& group : editorTilePalette::groups) {
            if (tileTypeIsBeamEmitter(group.tiles.front())) add(group.variants());
        }
    } else if (tileTypeIsPlayerStart(tile)) {
        if (editingOverworld()) return choices;
        for (const auto& hero : characterRoster) {
            if (hero.startTile != TileType::Player) (void)choices.push_back(hero.startTile);
        }
    } else if (tileTypeIsWater(tile)) {
        add(std::array { TileType::Water, TileType::StreamUp, TileType::StreamRight,
            TileType::StreamDown, TileType::StreamLeft });
    } else if (tileTypeIsCrystal(tile) || tile == TileType::Tree) {
        add(std::array { TileType::Crystal, TileType::SkippingCrystal, TileType::Tree });
    } else if (tile == TileType::Rock || tile == TileType::RoundRock) {
        add(std::array { TileType::Rock, TileType::RoundRock });
    } else if (tileTypeIsPowerup(tile)) {
        for (const auto& powerup : powerupDefinitions) (void)choices.push_back(powerup.tile);
    } else if (const auto* group = editorTilePalette::groupFor(tile)) {
        add(group->variants());
    }
    return choices;
}

bool PuzzleEditor::setTileVariant(GridPosition3 cell, TileType current, TileType replacement)
{
    if (current == replacement || !onBoard(cell) || !contains(tileVariants(current), replacement)) return false;

    // Edit the precise record being inspected. Repainting would re-stack the
    // occupant, reset rotations, or change the active layer and link color.
    if (tileTypeIsFence(current)) {
        const Puzzle::Fence edge { cell, replacement };
        const auto fence = std::ranges::find(document_.fences, Puzzle::Fence { cell, current });
        if (fence == document_.fences.end() ||
            std::ranges::binary_search(document_.fences, edge.edgeKey(), {}, &Puzzle::Fence::edgeKey)) return false;
        return edit([&] {
            *fence = edge;
            std::ranges::sort(document_.fences, {}, &Puzzle::Fence::edgeKey);
        });
    }

    const TileType top = authoredTileAt(cell);
    const bool implicitWater = current == TileType::Water && top == TileType::Air && documentHasWater(cell);
    const bool isTop = current == top || implicitWater;
    auto* plate = editorParts::recordAt(document_.plates, cell);
    if (!isTop && (!plate || plate->tile != current || !tileTypeCanCoverSurface(top, replacement))) return false;
    if (const auto error = tilePlacementError(cell, replacement); !error.empty()) return refuse(error);
    return edit([&] {
        if (isTop) {
            setTile(cell, replacement);
            return;
        }
        plate->tile = replacement;
        // Rotating a stop also turns its cart onto the new track axis.
        if (!tileTypeIsMinecart(top)) return;
        if (auto* cart = editorParts::recordAt(document_.minecarts, cell)) {
            cart->initialDirection = static_cast<uint8_t>((cart->initialDirection + 1) % 4);
        }
    });
}

bool PuzzleEditor::setAuthoredTileRotation(GridPosition3 cell, uint32_t quarterTurns)
{
    const auto tile = authoredTileAt(cell);
    if (tile == TileType::Air || rotateTileType(tile, 1) != tile ||
        quarterTurns > 3 || quarterTurns == tileRotationQuarterTurns(cell)) return false;
    return edit([&] { setTileRotation(cell, quarterTurns); });
}

void PuzzleEditor::setTile(GridPosition3 cell, TileType tile)
{
    document_.layers[static_cast<std::size_t>(cell.z)][static_cast<std::size_t>(cell.y)]
        [static_cast<std::size_t>(cell.x)] = tileTypeToChar(tile);
}

void PuzzleEditor::setTileRotation(GridPosition3 cell, uint32_t quarterTurns)
{
    auto& rotations = document_.tileRotations;
    const auto at = std::ranges::lower_bound(rotations, gridOrder(cell), {},
        [](const Puzzle::TileRotation& rotation) { return gridOrder(rotation.cell); });
    const bool exists = at != rotations.end() && at->cell == cell;
    const auto turns = static_cast<uint8_t>(quarterTurns % 4);
    if (exists && turns != 0) at->quarterTurns = turns;
    else if (exists) rotations.erase(at);
    else if (turns != 0) rotations.insert(at, { .cell = cell, .quarterTurns = turns });
}

// Where tiles can go.

bool PuzzleEditor::documentHasWater(GridPosition3 position) const
{
    if (!onBoard(position)) return false;
    const TileType authored = authoredTileAt(position);
    return tileTypeIsWater(authored) ||
        (authored == TileType::Air && document_.waterLayer == static_cast<uint32_t>(position.z));
}

bool PuzzleEditor::canPlaceWaterTile(GridPosition3 position, TileType tile) const
{
    if (tileTypeIsWaterStream(tile)) return documentHasWater(position);
    if (tile != TileType::LilyPad) return true;
    // A pad can create the layer immediately above the document's water.
    const TileType current = authoredTileAt(position);
    return position.z > 0 && !documentHasWater(position) &&
        documentHasWater({ position.x, position.y, position.z - 1 }) &&
        (current == TileType::Air || current == TileType::LilyPad);
}

bool PuzzleEditor::besideGround(GridPosition3 position) const
{
    return std::ranges::any_of(sideOffsets, [&](GridPosition offset) {
        return tileTypeIsGround(authoredTileAt(position + offset));
    });
}

std::string_view PuzzleEditor::tilePlacementError(GridPosition3 position, TileType tile) const
{
    if (!canPlaceWaterTile(position, tile)) {
        return tile == TileType::LilyPad
            ? "Lily pads must be placed in an empty cell directly above water."
            : "Water streams must be placed on existing water.";
    }
    if (editingOverworld()) {
        if (tile == TileType::End) return "End tiles are not allowed in overworld screens.";
        if (!overBoard({ position.x, position.y, 0 })) {
            return "Overworld screen dimensions are fixed by layout.json.";
        }
    }
    if (tile == TileType::Ladder && !besideGround(position)) {
        return "Ladders must be next to ground on the same layer.";
    }
    if (tileTypeIsMinecart(tile) && !tileTypeIsRailStop(documentPlateAt(position).value_or(TileType::Air))) {
        return "Minecarts must be painted on top of a Rail Stop.";
    }
    return {};
}

// Painting.

bool PuzzleEditor::setCellWithRotation(GridPosition3 position, TileType tile, uint32_t quarterTurns)
{
    const bool overworld = editingOverworld();
    if (overworld && tileTypeIsPlayerStart(tile)) tile = TileType::Player;
    else if (!overworld && tile == TileType::Player) tile = TileType::Rogue;
    // A tile that turns into another type has no rotation of its own.
    quarterTurns = tile == TileType::Air || rotateTileType(tile, 1) != tile ? 0U : quarterTurns % 4;
    if (document_.layers.empty() || position.z < 0) return false;
    if (const auto error = tilePlacementError(position, tile); !error.empty()) return refuse(error);
    if (tile == TileType::Air && !onBoard(position)) return false;
    if (tileTypeIsFence(tile)) return addFence({ position, tile });
    if (tile == TileType::GrateFloor && onBoard(position) && tileTypeFitsUnderGrate(authoredTileAt(position))) {
        return addFence({ position, tile });
    }

    if (onBoard(position)) {
        const PaintedCell current = paintedCell(document_, position);
        const bool sameRotation = current.top != tile || quarterTurns == tileRotationQuarterTurns(position);
        const auto* paint = editorParts::recordAt(document_.groundPaint, position);
        const bool sameRock = !tileTypeHasSplatTop(tile) || (document_.selectedGroundRock
            ? groundRockAt(position).sameLook(*document_.selectedGroundRock)
            : !paint || !paint->rock);
        if (stackPaint(current, tile) == current && sameRotation && sameRock) return relinkPainted(position, tile);
    }

    auto before = captureBeforeDocumentChange();
    const bool expanded = growBoardTo(position);
    if (overworld && tile == TileType::Player) (void)editorParts::removePlayer(document_);

    const PaintedCell previous = paintedCell(document_, position);
    const PaintedCell painted = stackPaint(previous, tile);
    const bool goesUnderGrate = previous.top == TileType::GrateFloor && tileTypeFitsUnderGrate(painted.top);
    updateRecords(position, { previous.top, painted.top }, { previous.plate(), painted.plate() });
    editorParts::eraseAt(document_.plates, position);
    if (painted.covered) document_.plates.push_back({ .cell = position, .tile = *painted.covered });
    if (tileTypeHasSplatTop(tile)) {
        editorParts::assignGroundRock(document_, position, document_.selectedGroundRock);
    } else {
        editorParts::eraseAt(document_.groundPaint, position);
    }
    setTile(position, painted.top);
    if (goesUnderGrate) insertFence({ position, TileType::GrateFloor });
    puzzleRecords::settleGrates(document_);
    if (painted.top == tile || painted.top != previous.top) setTileRotation(position, quarterTurns);
    document_.activeLayer = position.z;

    const std::string layer = "layer " + std::to_string(position.z + 1);
    if (expanded) {
        document_.status = "Expanded board to " + std::to_string(documentWidth()) + " x " +
            std::to_string(documentHeight()) + " and painted " + layer + ".";
    } else if (tile == TileType::Air) {
        document_.status = (previous.covered ? "Lifted the tile off its plate on " : "Deleted tile from ") + layer + ".";
    } else {
        document_.status = "Painted " + layer + (painted.covered ? " with a tile standing on a plate." : ".");
    }
    recordDocumentChange(std::move(before));
    return true;
}

// Painting a pressure plate, device or movable object over itself gives it the
// active link color. This is how an ordinary object first joins a linked group.
// A hero joins others only when it is linked on purpose.
bool PuzzleEditor::relinkPainted(GridPosition3 cell, TileType tile)
{
    const bool movable = tileTypeIsMovableObject(tile);
    const bool linkable = movable || tileTypeIsSignalSource(tile) || tile == TileType::Gate ||
        tileTypeIsPiston(tile) || tileTypeIsPortal(tile) || tileTypeIsRotator(tile) ||
        tileTypeIsLockPlate(tile) || tileTypeIsMinecart(tile);
    if (explicitLinkEditing_ || !linkable) return false;
    const std::optional<Vec3> color = movable ? objectLinkColorAt(cell) : linkColorAt(cell);
    return !(color && linkColors::same(*color, activeLinkColor_)) && setLinkColor(cell, activeLinkColor_);
}

bool PuzzleEditor::growBoardTo(GridPosition3& position)
{
    const int width = static_cast<int>(documentWidth());
    const int height = static_cast<int>(documentHeight());
    const GridPosition shift { std::max(-position.x, 0), std::max(-position.y, 0) };
    position = position + shift;
    const GridPosition size { std::max(width + shift.x, position.x + 1), std::max(height + shift.y, position.y + 1) };
    const bool expands = size != GridPosition { width, height };
    if (expands) {
        const char air = tileTypeToChar(TileType::Air);
        for (auto& layer : document_.layers) {
            for (std::string& row : layer) {
                row.insert(0, static_cast<std::size_t>(shift.x), air);
                row.resize(static_cast<std::size_t>(size.x), air);
            }
            const std::string empty(static_cast<std::size_t>(size.x), air);
            layer.insert(layer.begin(), static_cast<std::size_t>(shift.y), empty);
            layer.resize(static_cast<std::size_t>(size.y), empty);
        }
        document_.requestedWidth = size.x;
        document_.requestedHeight = size.y;
        authored::moveCells(document_, [&](GridPosition3 cell) { return std::optional(cell + shift); });
        authored::shiftScenery(document_, shift);
    }
    while (std::cmp_greater_equal(position.z, documentDepth())) {
        document_.layers.push_back(editorParts::emptyLayer(size.x, size.y));
    }
    return expands;
}

// Keeps the records of a cell in step with the tiles in it. What stays there,
// like a rotator that only changes direction, keeps its record and its links.
void PuzzleEditor::updateRecords(GridPosition3 cell, TileChange top, TileChange plate)
{
    const auto erase = [&](auto& records) { editorParts::eraseAt(records, cell); };
    const auto linkColor = [&] { return explicitLinkEditing_ ? unusedLinkColor() : activeLinkColor_; };
    // One hero does not become the other, nor does an object become a hero.
    if (top.loses(tileTypeIsMovableObject) || (top.before != top.after && tileTypeIsPlayerStart(top.before)))
        erase(document_.objectLinks);
    if (top.loses(tileTypeIsLectern)) erase(document_.lecterns);
    if (top.gains(tileTypeIsLectern)) document_.lecterns.push_back({ .cell = cell, .text = {} });
    // One kind of gate does not become the other.
    if (top.before != top.after && tileTypeIsGate(top.before)) erase(document_.gates);
    if (top.loses(tileTypeIsPiston)) erase(document_.pistons);
    if (plate.loses(tileTypeIsRotator)) erase(document_.rotators);
    if (plate.loses(tileTypeIsLockPlate)) erase(document_.lockPlates);
    if (plate.loses(tileTypeIsPortal)) erase(document_.portals);
    if (plate.gains(tileTypeIsPortal)) {
        editorParts::insertByCell(document_.portals, Puzzle::Portal { .cell = cell, .color = linkColor() });
    }
    if (plate.loses(tileTypeIsSignalSource)) {
        erase(document_.linkColors);
        if (explicitLinkEditing_) {
            linkColors::forEachDevice(document_, [&](auto& device) { std::erase(device.pressurePlates, cell); });
        }
    }
    if (plate.gains(tileTypeIsSignalSource)) {
        editorParts::insertByCell(document_.linkColors, Puzzle::LinkColor { .cell = cell, .color = linkColor() });
    }
    if (top.before != top.after && tileTypeIsGate(top.after)) {
        const bool enemyGate = top.after == TileType::EnemyGate;
        document_.gates.push_back({ .cell = cell,
            .color = enemyGate ? enemyGateColor : linkColor(), .enemyGate = enemyGate });
    }
    if (plate.gains(tileTypeIsRotator)) document_.rotators.push_back({ .cell = cell, .color = linkColor() });
    if (top.gains(tileTypeIsPiston)) document_.pistons.push_back({ .cell = cell, .color = linkColor() });
    if (plate.gains(tileTypeIsLockPlate)) document_.lockPlates.push_back({ .cell = cell, .color = linkColor() });
    if (plate.loses(tileTypeIsElevator)) erase(document_.elevators);
    if (plate.gains(tileTypeIsElevator)) addElevator(cell);
    if (top.loses(tileTypeIsMinecart)) erase(document_.minecarts);
    if (top.gains(tileTypeIsMinecart)) {
        document_.minecarts.push_back({ .cell = cell, .color = linkColor(),
            .initialDirection = railDirection(plate.after) });
    } else if (auto* cart = editorParts::recordAt(document_.minecarts, cell)) {
        cart->initialDirection = railDirection(plate.after, cart->initialDirection);
    }
}

void PuzzleEditor::addElevator(GridPosition3 cell)
{
    // Prefer a clear stop above. An upper landing can reach down into
    // an open shaft. On a new board, add headroom above the floor.
    const auto clear = [&](int layer) {
        const GridPosition3 stop { cell.x, cell.y, layer };
        return onBoard(stop) && authoredTileAt(stop) == TileType::Air && !documentHasWater(stop);
    };
    const int other = !clear(cell.z + 1) && clear(cell.z - 1) ? cell.z - 1 : cell.z + 1;
    if (std::cmp_greater_equal(other, documentDepth()) && !historySuppressed_) {
        document_.layers.push_back(editorParts::emptyLayer(
            static_cast<int>(documentWidth()), static_cast<int>(documentHeight())));
    }
    document_.elevators.push_back({ .cell = cell, .levels = { cell.z, other } });
}

// Choosing variants at random.

bool PuzzleEditor::finishRandomizing(std::optional<DocumentVersion> before,
    std::size_t total, std::size_t changed, const RandomizeStatus& status)
{
    if (changed == 0) return refuse(total == 0 ? status.none : status.unchanged);
    document_.status = "Randomized " + std::to_string(total) + " " + std::string(status.things) +
        " (" + std::to_string(changed) + " changed).";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::randomizeTiles(
    std::optional<uint32_t> seed, bool (*includes)(TileType), const RandomizeStatus& status)
{
    // A toolbar command must not become part of a still-open paint stroke.
    endStroke();
    auto before = captureBeforeDocumentChange();
    std::mt19937 random(seed ? *seed : std::random_device {}());
    const auto choose = [&](std::size_t count) {
        return std::uniform_int_distribution<uint32_t>(0, static_cast<uint32_t>(count) - 1)(random);
    };
    std::size_t total = 0;
    std::size_t changed = 0;
    authored::forEachCell(document_.layers, [&](GridPosition3 cell, char& symbol) {
        const auto tile = charToTileType(symbol).value_or(TileType::Air);
        if (!includes(tile)) return;
        ++total;
        // Each kind of wall keeps to its own versions.
        const auto variants = editorTilePalette::groupFor(tile)->variants();
        const char replacement = tileTypeToChar(variants[choose(variants.size())]);
        const uint32_t rotation = choose(4);
        changed += symbol != replacement || tileRotationQuarterTurns(cell) != rotation;
        symbol = replacement;
        setTileRotation(cell, rotation);
    });
    if (changed != 0) pendingMove_.reset();
    return finishRandomizing(std::move(before), total, changed, status);
}

bool PuzzleEditor::randomizeRocks(std::optional<uint32_t> seed)
{
    return randomizeTiles(seed, tileTypeIsGround,
        { .none = "No ground rocks to randomize.", .unchanged = "Ground rock choices are unchanged.",
            .things = "ground rocks" });
}

bool PuzzleEditor::randomizeWalls(std::optional<uint32_t> seed)
{
    return randomizeTiles(seed, tileTypeIsWall,
        { .none = "No walls to randomize.", .unchanged = "Wall choices are unchanged.", .things = "walls" });
}

bool PuzzleEditor::randomizeFences(std::optional<uint32_t> seed)
{
    endStroke();
    auto before = captureBeforeDocumentChange();
    std::mt19937 random(seed ? *seed : std::random_device {}());
    std::uniform_int_distribution<uint32_t> choose(0, TileDecorations::variantCount - 1);
    std::size_t total = 0;
    std::size_t changed = 0;
    for (auto& decoration : document_.decorations) {
        const bool post = TileDecorations::isFencePost(decoration.model);
        if (!post && !TileDecorations::isFenceSlats(decoration.model)) continue;
        ++total;
        // Each piece keeps its own fence; only its variation changes.
        const auto style = TileDecorations::brushForModel(decoration.model)->style;
        const auto variant = static_cast<uint8_t>(choose(random));
        const std::string_view replacement = post ? TileDecorations::postModel(style, variant)
            : TileDecorations::modelName({ .style = style, .variant = variant });
        changed += decoration.model != replacement;
        decoration.model = replacement;
    }
    return finishRandomizing(std::move(before), total, changed,
        { .none = "No fences to randomize.", .unchanged = "Fence choices are unchanged.",
            .things = "fence meshes" });
}

} // namespace sokoban
