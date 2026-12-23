#include "engine/PuzzleEditor.hpp"
#include "engine/PuzzleAssetAssociations.hpp"
#include "engine/TileTypes.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/BeamConfig.hpp"
#include "engine/ContentPipeline.hpp"
#include "engine/CliffWallGeometry.hpp"
#include "engine/EditorTilePalette.hpp"
#include "engine/ElevatorRoute.hpp"
#include "engine/OverworldMapEditor.hpp"
#include "engine/SplatCanvas.hpp"

#include "engine/PuzzleCatalog.hpp"
#include "engine/Profiler.hpp"
#include "engine/OverworldMap.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <exception>
#include <fstream>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace sokoban {
namespace {

std::size_t addHistoryBytes(std::size_t left, std::size_t right)
{
    const auto maximum = std::numeric_limits<std::size_t>::max();
    return right > maximum - left ? maximum : left + right;
}

std::filesystem::path normalizedAbsolutePath(const std::filesystem::path& path)
{
    return std::filesystem::absolute(path).lexically_normal();
}

bool pathStartsWith(const std::filesystem::path& path, const std::filesystem::path& root)
{
    const std::filesystem::path normalizedPath = normalizedAbsolutePath(path);
    const std::filesystem::path normalizedRoot = normalizedAbsolutePath(root);
    auto pathIt = normalizedPath.begin();
    auto rootIt = normalizedRoot.begin();

    for (; rootIt != normalizedRoot.end(); ++rootIt, ++pathIt) {
        if (pathIt == normalizedPath.end() || *pathIt != *rootIt) {
            return false;
        }
    }

    return true;
}

std::string screenContents(const std::vector<std::string>& rows)
{
    std::size_t size = rows.size();
    for (const std::string& row : rows) {
        size += row.size();
    }

    std::string contents;
    contents.reserve(size);
    for (const std::string& row : rows) {
        contents += row;
        contents += '\n';
    }
    return contents;
}

void writeScreenRows(
    const std::filesystem::path& path,
    const std::vector<std::string>& rows)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::trunc);
    if (!file) {
        throw std::runtime_error("cannot write board " + path.string());
    }
    for (const std::string& row : rows) {
        file << row << '\n';
    }
    file.close();
    if (!file) {
        throw std::runtime_error("cannot write board " + path.string());
    }
}

template <typename Mutate>
void rewriteOverworldSelectors(
    const std::filesystem::path& root,
    Mutate&& mutate)
{
    auto rewriteFile = [&](const std::filesystem::path& path) {
        std::ifstream file(path);
        if (!file) {
            throw std::runtime_error("cannot read overworld " + path.string());
        }
        std::vector<std::string> lines;
        std::string line;
        while (std::getline(file, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            lines.push_back(line);
        }
        Puzzle::Definition definition =
            Puzzle::parseDefinition(lines, path.string());
        mutate(definition.selectors);
        writeScreenRows(path, Puzzle::serializeDefinition(definition));
    };

    const std::filesystem::path layoutPath = root / "overworld/layout.json";
    if (std::filesystem::is_regular_file(layoutPath)) {
        const OverworldLayout layout = loadOverworldLayout(layoutPath);
        for (const OverworldScreenSpec& screen : layout.screens) {
            rewriteFile(root / "overworld" / screen.file);
        }
        return;
    }

    const std::filesystem::path path = root / "overworld.scr";
    if (std::filesystem::is_regular_file(path)) {
        rewriteFile(path);
    }
}

// Pads every layer to the widest row and tallest layer, the rectangular
// shape the editor works on. Returns that width and height.
std::pair<uint32_t, uint32_t> padToRectangle(Puzzle::Definition& definition)
{
    uint32_t width = 0;
    uint32_t height = 0;
    for (const std::vector<std::string>& layer : definition.layers) {
        height = std::max(height, static_cast<uint32_t>(layer.size()));
        for (const std::string& row : layer) {
            width = std::max(width, static_cast<uint32_t>(row.size()));
        }
    }
    const char fill = tileTypeToChar(TileType::Air);
    for (std::vector<std::string>& layer : definition.layers) {
        layer.resize(height, std::string(width, fill));
        for (std::string& row : layer) {
            row.resize(width, fill);
        }
    }
    return { width, height };
}

void expandLegacyPlayerStarts(Puzzle::Definition& definition)
{
    const CharacterType character = definition.character.value_or(CharacterType::Rogue);
    const TileType concrete = startTileForCharacter(character);
    if (concrete == TileType::Player) {
        // The generic start still needs its board-wide character directive.
        return;
    }
    for (auto& layer : definition.layers) {
        for (auto& row : layer) {
            std::ranges::replace(row, tileTypeToChar(TileType::Player), tileTypeToChar(concrete));
        }
    }
    definition.character.reset();
}

// Linked devices share a cell, a color and a list of signal sources.
template <typename Record>
void translateLinkedRecords(
    std::vector<Record>& records, int columns, int rows)
{
    for (Record& record : records) {
        record.cell.x += columns;
        record.cell.y += rows;
        for (GridPosition3& plate : record.pressurePlates) {
            plate.x += columns;
            plate.y += rows;
        }
    }
}

template <typename Record>
void cropLinkedRecords(std::vector<Record>& records, const BoardResize& board)
{
    std::erase_if(records, [&](Record& record) {
        if (!board.contains(record.cell)) {
            return true;
        }
        std::erase_if(record.pressurePlates, [&](GridPosition3 plate) {
            return !board.contains(plate);
        });
        return false;
    });
}

template <typename Record>
void shiftLinkedRecordsForInsertedLayer(
    std::vector<Record>& records, int insertionIndex)
{
    for (Record& record : records) {
        if (record.cell.z >= insertionIndex) {
            ++record.cell.z;
        }
        for (GridPosition3& plate : record.pressurePlates) {
            if (plate.z >= insertionIndex) {
                ++plate.z;
            }
        }
    }
}

template <typename Record>
void removeLinkedRecordLayer(std::vector<Record>& records, int deletedLayer)
{
    std::erase_if(records, [&](Record& record) {
        if (record.cell.z == deletedLayer) {
            return true;
        }
        if (record.cell.z > deletedLayer) {
            --record.cell.z;
        }
        std::erase_if(record.pressurePlates, [&](GridPosition3& plate) {
            if (plate.z == deletedLayer) {
                return true;
            }
            if (plate.z > deletedLayer) {
                --plate.z;
            }
            return false;
        });
        return false;
    });
}

// What a cell shows after painting `tile` over `top` (the grid tile) with
// `covered` beneath it (an `@plate` record, when present).
//
// Plates (TileProperty::Plate) and what can stand on them stack instead of
// replacing each other: painting a unit or mirror on a plate keeps the plate
// underneath, painting a plate under a unit or mirror slides it beneath, and
// erasing a stacked cell lifts the occupant off and leaves the plate.
// Minecart gates likewise retain any rail underneath. Other tiles replace
// the whole stack.
struct PaintedCell {
    TileType top = TileType::Air;
    std::optional<TileType> covered;

    bool operator==(const PaintedCell&) const = default;

    [[nodiscard]] std::optional<TileType> plate() const
    {
        if (covered) {
            return covered;
        }
        return tileTypeIsPlate(top) || tileTypeIsRail(top)
            ? std::optional<TileType>(top) : std::nullopt;
    }
};

PaintedCell stackPaint(PaintedCell current, TileType tile)
{
    if (tile == TileType::Air) {
        return current.covered
            ? PaintedCell { .top = *current.covered }
            : PaintedCell {};
    }
    if (tileTypeCanCoverSurface(current.top, tile)) {
        return { .top = current.top, .covered = tile };
    }
    if (current.plate() && tileTypeCanCoverSurface(tile, *current.plate())) {
        return { .top = tile, .covered = current.plate() };
    }
    return { .top = tile };
}

// Gives a cell a rock of its own, or none when its splat map already has it.
void assignGroundRock(Puzzle::Definition& definition, GridPosition3 cell, std::optional<GroundRock> rock)
{
    auto& paint = definition.groundPaint;
    const auto* splat = Puzzle::groundSplatAt(definition.groundSplats, paint, cell);
    if (rock && rock->sameLook(splat ? splat->rock() : GroundRock {})) rock.reset();
    if (rock && rock->body == GroundBodySet::Classic) rock->color = defaultGroundRockColor;
    const auto found = std::ranges::find(paint, cell, &Puzzle::GroundPaint::cell);
    if (found == paint.end()) {
        if (rock) paint.push_back({ .cell = cell, .splat = {}, .rock = rock });
    } else if (rock || !found->splat.empty()) {
        found->rock = rock;
    } else {
        paint.erase(found);
    }
}

// Removes every legacy Player tile (the overworld has exactly one). A Player
// standing on a plate leaves that plate behind in the grid.
bool removePlayerTiles(
    Puzzle::LayerRows& layers, std::vector<Puzzle::Plate>& plates,
    std::vector<Puzzle::TileRotation>& tileRotations)
{
    bool changed = false;
    const char player = tileTypeToChar(TileType::Player);
    for (std::size_t z = 0; z < layers.size(); ++z) {
        for (std::size_t y = 0; y < layers[z].size(); ++y) {
            for (std::size_t x = 0; x < layers[z][y].size(); ++x) {
                char& tile = layers[z][y][x];
                if (tile != player) {
                    continue;
                }
                const GridPosition3 cell {
                    static_cast<int>(x),
                    static_cast<int>(y),
                    static_cast<int>(z),
                };
                std::erase_if(tileRotations, [&](const Puzzle::TileRotation& rotation) {
                    return rotation.cell == cell;
                });
                const auto covered =
                    std::ranges::find(plates, cell, &Puzzle::Plate::cell);
                if (covered != plates.end()) {
                    tile = tileTypeToChar(covered->tile);
                    plates.erase(covered);
                } else {
                    tile = tileTypeToChar(TileType::Air);
                }
                changed = true;
            }
        }
    }
    return changed;
}

// Restore the metadata that setCell recreated with defaults at the destination.
template <typename Record>
void restoreRecordAfterMove(
    std::vector<Record>& records,
    const std::vector<Record>& before,
    bool movedDevice,
    GridPosition3 source,
    GridPosition3 destination,
    GridPosition prepend = {})
{
    if (!movedDevice) {
        return;
    }
    const auto oldRecord = std::ranges::find(before, source, &Record::cell);
    const auto newRecord = std::ranges::find(records, destination, &Record::cell);
    if (oldRecord == before.end() || newRecord == records.end()) {
        return;
    }
    *newRecord = *oldRecord;
    newRecord->cell = destination;
    if constexpr (requires { newRecord->pressurePlates; }) {
        for (auto& sourceCell : newRecord->pressurePlates) {
            sourceCell.x += prepend.x;
            sourceCell.y += prepend.y;
        }
    }
    // An elevator starts where its tile is, so a move to another layer moves
    // that stop with it.
    if constexpr (requires { newRecord->levels; }) {
        if (std::ranges::find(newRecord->levels, destination.z) ==
            newRecord->levels.end()) {
            std::ranges::replace(newRecord->levels, source.z, destination.z);
        }
    }
}

// Link colors are compared as the 8-bit RGB the color picker shows, so two
// colors that look identical in the editor always group together.
std::array<long, 3> linkColorKey(Vec3 color)
{
    const auto channel = [](float value) {
        return std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f);
    };
    return { channel(color.x), channel(color.y), channel(color.z) };
}

bool sameColor(Vec3 left, Vec3 right)
{
    return linkColorKey(left) == linkColorKey(right);
}

bool sameGroupName(std::string_view left, std::string_view right)
{
    const auto lower = [](unsigned char value) {
        return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value;
    };
    return std::ranges::equal(left, right,
        [&](char a, char b) { return lower(static_cast<unsigned char>(a)) == lower(static_cast<unsigned char>(b)); });
}

bool validLinkColor(Vec3 color)
{
    return std::ranges::all_of(std::array { color.x, color.y, color.z },
        [](float channel) { return std::isfinite(channel) && channel >= 0.0f && channel <= 1.0f; });
}

std::array<int, 3> cellOrder(GridPosition3 cell)
{
    return { cell.z, cell.y, cell.x };
}

void sortLinkColors(std::vector<Puzzle::LinkColor>& colors)
{
    std::ranges::sort(colors, {}, [](const Puzzle::LinkColor& record) {
        return cellOrder(record.cell);
    });
}

// Unlinked pressure plates from boards authored before color grouping get
// this, unless a device already uses it.
constexpr Vec3 unlinkedPlateColor { 0.55f, 0.55f, 0.55f };

// Spread early picks around the hue circle. Continue through the rest of the
// RGB space when a large board has already used those colors.
Vec3 freshLinkColor(const auto& used)
{
    for (int attempt = 0; attempt < 1024; ++attempt) {
        const float hue = std::fmod(
            0.11f + static_cast<float>(attempt) * 0.6180339887f, 1.0f);
        const float sector = hue * 6.0f;
        const float fraction = sector - std::floor(sector);
        const float value = 0.95f;
        const float low = value * (1.0f - 0.7f);
        const float falling = value * (1.0f - 0.7f * fraction);
        const float rising = value * (1.0f - 0.7f * (1.0f - fraction));
        Vec3 color {};
        switch (static_cast<int>(sector) % 6) {
        case 0: color = { value, rising, low }; break;
        case 1: color = { falling, value, low }; break;
        case 2: color = { low, value, rising }; break;
        case 3: color = { low, falling, value }; break;
        case 4: color = { rising, low, value }; break;
        default: color = { value, low, falling }; break;
        }
        if (!used(linkColorKey(color))) {
            return color;
        }
    }
    for (long rgb = 0; rgb < 0x1000000; ++rgb) {
        const std::array<long, 3> key { rgb >> 16, (rgb >> 8) & 255, rgb & 255 };
        if (!used(key)) {
            return { static_cast<float>(key[0]) / 255.0f,
                static_cast<float>(key[1]) / 255.0f, static_cast<float>(key[2]) / 255.0f };
        }
    }
    throw std::runtime_error("No unused link colors remain.");
}

// Every signal source in a definition, uncovered or beneath an occupant, in
// z/y/x order.
std::vector<GridPosition3> pressurePlateCells(const Puzzle::Definition& definition)
{
    std::vector<GridPosition3> cells;
    for (std::size_t z = 0; z < definition.layers.size(); ++z) {
        for (std::size_t y = 0; y < definition.layers[z].size(); ++y) {
            for (std::size_t x = 0; x < definition.layers[z][y].size(); ++x) {
                const auto tile = charToTileType(definition.layers[z][y][x]);
                if (tile && tileTypeIsSignalSource(*tile)) {
                    cells.push_back({
                        static_cast<int>(x),
                        static_cast<int>(y),
                        static_cast<int>(z),
                    });
                }
            }
        }
    }
    for (const Puzzle::Plate& plate : definition.plates) {
        if (tileTypeIsSignalSource(plate.tile)) {
            cells.push_back(plate.cell);
        }
    }
    std::ranges::sort(cells, {}, cellOrder);
    return cells;
}

// The linked devices of a definition, seen only as a color and
// an explicit plate list.
struct LinkedDevice {
    Vec3* color = nullptr;
    std::vector<GridPosition3> plates;
};

// Enemy gates react to the enemy population, not to plates, so they are not
// linked devices. This is decided by overload resolution rather than by a
// requires-expression inside the nested generic lambda below: with the
// latter, the MSVC that CI builds with took enemy gates for linked devices
// and recolored them with their neighbours.
bool isLinkedDevice(const Puzzle::Gate& gate)
{
    return !gate.enemyGate;
}

bool isLinkedDevice(const auto&)
{
    return true;
}

void forEachLinkedDevice(auto& definition, const auto& visit)
{
    const auto visitRecords = [&](auto& records) {
        for (auto& record : records) {
            if (!isLinkedDevice(record)) continue;
            visit(record);
        }
    };
    // Keep the same order Puzzle uses to color a plate linked to more than one
    // device.
    visitRecords(definition.gates);
    visitRecords(definition.rotators);
    visitRecords(definition.lockPlates);
    visitRecords(definition.minecarts);
    visitRecords(definition.pistons);
}

using LinkColorKeys = std::set<std::array<long, 3>>;

LinkColorKeys usedLinkColors(const Puzzle::Definition& definition)
{
    LinkColorKeys used;
    const auto add = [&](const auto& record) { used.insert(linkColorKey(record.color)); };
    forEachLinkedDevice(definition, add);
    std::ranges::for_each(definition.linkColors, add);
    std::ranges::for_each(definition.linkGroupNames, add);
    std::ranges::for_each(definition.portals, add);
    std::ranges::for_each(definition.objectLinks, add);
    return used;
}

void keepExplicitLinks(Puzzle::Definition& definition)
{
    LinkColorKeys used = usedLinkColors(definition);
    for (const GridPosition3 cell : pressurePlateCells(definition)) {
        if (std::ranges::find(definition.linkColors, cell, &Puzzle::LinkColor::cell) !=
            definition.linkColors.end()) {
            continue;
        }
        std::optional<Vec3> color;
        forEachLinkedDevice(definition, [&](const auto& device) {
            if (!color && std::ranges::find(device.pressurePlates, cell) != device.pressurePlates.end()) {
                color = device.color;
            }
        });
        if (!color) {
            color = freshLinkColor([&](const auto& key) { return used.contains(key); });
            used.insert(linkColorKey(*color));
        }
        definition.linkColors.push_back({ .cell = cell, .color = *color });
    }
    sortLinkColors(definition.linkColors);
}

struct LinkColoring {
    // Device colors had to change so the groups stay apart.
    bool recolored = false;
    // Some explicit links could not be expressed by color groups at all.
    bool regrouped = false;
};

// Turns a board's explicit links into the editor's color groups: a plate
// takes the color of the device it drives, or its stored link color when it
// drives nothing. Boards authored before color grouping can link plates in
// ways colors do not reproduce (two gates sharing a color but not their
// plates); those devices and plates get distinct colors so that, wherever
// possible, saving reproduces exactly the links that were loaded.
LinkColoring colorLinks(Puzzle::Definition& definition)
{
    LinkColoring result;
    const std::vector<GridPosition3> cells = pressurePlateCells(definition);
    std::vector<Puzzle::LinkColor> plateColors;
    plateColors.reserve(cells.size());
    std::vector<LinkedDevice> devices;
    forEachLinkedDevice(definition, [&](auto& record) {
        auto plates = std::exchange(record.pressurePlates, {});
        std::ranges::sort(plates, {}, cellOrder);
        devices.push_back({ .color = &record.color, .plates = std::move(plates) });
    });
    const auto storedColor = [&](GridPosition3 cell) -> std::optional<Vec3> {
        const auto found = std::ranges::find(
            definition.linkColors, cell, &Puzzle::LinkColor::cell);
        return found == definition.linkColors.end()
            ? std::nullopt
            : std::optional<Vec3>(found->color);
    };
    const auto firstDriver = [&](GridPosition3 cell) -> const LinkedDevice* {
        const auto found = std::ranges::find_if(devices, [&](const auto& device) {
            return std::ranges::find(device.plates, cell) != device.plates.end();
        });
        return found == devices.end() ? nullptr : &*found;
    };
    const auto assignPlates = [&]() {
        plateColors.clear();
        for (const GridPosition3 cell : cells) {
            const LinkedDevice* driver = firstDriver(cell);
            plateColors.push_back({
                .cell = cell,
                .color = driver != nullptr
                    ? *driver->color
                    : storedColor(cell).value_or(unlinkedPlateColor),
            });
        }
    };
    const auto groupsMatchLinks = [&]() {
        for (const LinkedDevice& device : devices) {
            std::vector<GridPosition3> grouped;
            for (const Puzzle::LinkColor& plate : plateColors) {
                if (sameColor(plate.color, *device.color)) {
                    grouped.push_back(plate.cell);
                }
            }
            if (grouped != device.plates) {
                return false;
            }
        }
        return true;
    };

    assignPlates();
    if (!groupsMatchLinks()) {
        // Devices with the same plate list share one color; every other
        // device, and every plate that drives nothing, gets a color of its
        // own.
        result.recolored = true;
        LinkColorKeys used;
        const auto isUsed = [&](const auto& key) { return used.contains(key); };
        std::vector<std::pair<std::vector<GridPosition3>, Vec3>> groups;
        for (LinkedDevice& device : devices) {
            const auto group = std::ranges::find_if(groups, [&](const auto& entry) {
                return !device.plates.empty() && entry.first == device.plates;
            });
            if (group != groups.end()) {
                *device.color = group->second;
                continue;
            }
            if (isUsed(linkColorKey(*device.color))) {
                *device.color = freshLinkColor(isUsed);
            }
            used.insert(linkColorKey(*device.color));
            if (!device.plates.empty()) {
                groups.emplace_back(device.plates, *device.color);
            }
        }
        for (const GridPosition3 cell : cells) {
            if (firstDriver(cell) != nullptr) {
                continue;
            }
            const auto stored = std::ranges::find(
                definition.linkColors, cell, &Puzzle::LinkColor::cell);
            const Vec3 color = storedColor(cell).value_or(unlinkedPlateColor);
            if (isUsed(linkColorKey(color))) {
                const Vec3 replacement = freshLinkColor(isUsed);
                if (stored != definition.linkColors.end()) {
                    stored->color = replacement;
                } else {
                    definition.linkColors.push_back(
                        { .cell = cell, .color = replacement });
                }
            }
        }
        assignPlates();
        result.regrouped = !groupsMatchLinks();
    }

    // In the editor the groups are the links.
    definition.linkColors = std::move(plateColors);
    return result;
}

template <typename LinkRecord>
void translateLinkColors(
    std::vector<LinkRecord>& colors, int columns, int rows)
{
    for (LinkRecord& record : colors) {
        record.cell.x += columns;
        record.cell.y += rows;
    }
}

// Moves everything that names a cell along with the cells, when columns or
// rows are added or removed at the left or top. The layers are up to the
// caller.
void translateRecords(Puzzle::Definition& definition, int columns, int rows)
{
    for (Puzzle::Decoration& decoration : definition.decorations) {
        decoration.position.x += static_cast<float>(columns);
        decoration.position.y += static_cast<float>(rows);
    }
    if (definition.zoom) {
        definition.zoom->cell.x += columns;
        definition.zoom->cell.y += rows;
    }
    translateLinkColors(definition.selectors, columns, rows);
    translateLinkColors(definition.lecterns, columns, rows);
    translateLinkColors(definition.groundPaint, columns, rows);
    translateLinkColors(definition.tileRotations, columns, rows);
    translateLinkColors(definition.fences, columns, rows);
    translateLinkColors(definition.elevators, columns, rows);
    translateLinkColors(definition.plates, columns, rows);
    translateLinkColors(definition.linkColors, columns, rows);
    translateLinkColors(definition.objectLinks, columns, rows);
    translateLinkColors(definition.portals, columns, rows);
    translateLinkedRecords(definition.gates, columns, rows);
    translateLinkedRecords(definition.rotators, columns, rows);
    translateLinkedRecords(definition.pistons, columns, rows);
    translateLinkedRecords(definition.lockPlates, columns, rows);
    translateLinkedRecords(definition.minecarts, columns, rows);
}

} // namespace

void PuzzleEditor::initialize(
    const std::filesystem::path& sourceCampaignRoot,
    const std::filesystem::path& runtimeCampaignRoot,
    PuzzleId currentPuzzle,
    const std::filesystem::path& sourceManifestPath,
    const std::filesystem::path& runtimeManifestPath)
{
    document_.sourceCampaignRoot = sourceCampaignRoot;
    document_.runtimeCampaignRoot = runtimeCampaignRoot;
    document_.browserRoot = sourceCampaignRoot;
    invalidateBrowserSnapshots();
    savedDocuments_.clear();
    sourceManifestPath_ = sourceManifestPath;
    runtimeManifestPath_ = runtimeManifestPath;

    auto currentSourcePath = puzzleFilePath(document_.browserRoot, currentPuzzle);
    if (!std::filesystem::is_regular_file(currentSourcePath)) {
        for (const auto& entry : collectPuzzles()) {
            if (entry.id == currentPuzzle) currentSourcePath = entry.path;
        }
    }
    if (std::filesystem::is_regular_file(currentSourcePath)) {
        (void)loadDocument(currentSourcePath, false);
    } else {
        newDocument(document_.requestedWidth, document_.requestedHeight, false);
    }
    document_.playingDraft = false;
    document_.editingDocument = false;
    clearHistory(editHistory_);
    clearHistory(redoHistory_);
    strokeBefore_.reset();
    strokeChanges_ = 0;
    drafts_.clear();
    pendingMove_.reset();
    // Start the recent strip with the default brush so slot 1 is useful
    // before anything has been chosen from the palette.
    noteRecentTile(document_.selectedTile);
}

void PuzzleEditor::setPlayingDraft(bool playingDraft)
{
    document_.playingDraft = playingDraft;
    if (!playingDraft) {
        draftOverworldMap_.reset();
    }
    if (playingDraft) {
        document_.editingDocument = false;
        pendingMove_.reset();
    }
}

bool PuzzleEditor::playingDraft() const
{
    return document_.playingDraft;
}

void PuzzleEditor::setEditingDocument(bool editingDocument)
{
    document_.editingDocument = editingDocument;
    if (editingDocument) {
        document_.playingDraft = false;
    } else {
        pendingMove_.reset();
    }
}

bool PuzzleEditor::editingDocument() const
{
    return document_.editingDocument;
}

void PuzzleEditor::setShowOverworldNeighbors(bool show)
{
    showOverworldNeighbors_ = show;
}

bool PuzzleEditor::showOverworldNeighbors() const
{
    return showOverworldNeighbors_;
}

void PuzzleEditor::markDraftSolved()
{
    document_.status = "Draft solved.";
}

void PuzzleEditor::setRequestedSize(int width, int height)
{
    document_.requestedWidth = std::max(width, 1);
    document_.requestedHeight = std::max(height, 1);
}

int PuzzleEditor::requestedWidth() const
{
    return document_.requestedWidth;
}

int PuzzleEditor::requestedHeight() const
{
    return document_.requestedHeight;
}

void PuzzleEditor::setActiveLayer(int layer)
{
    const int lastLayer = std::max(static_cast<int>(document_.layers.size()) - 1, 0);
    const int nextLayer = std::clamp(layer, 0, lastLayer);
    if (nextLayer != document_.activeLayer) {
        (void)endSelectedDecorationTransform();
        document_.activeLayer = nextLayer;
    }
}

void PuzzleEditor::stepActiveLayer(int delta)
{
    setActiveLayer(document_.activeLayer + delta);
    document_.status = "Active layer " +
        std::to_string(document_.activeLayer + 1) + " of " +
        std::to_string(documentDepth()) +
        (document_.layerLocked
                ? "."
                : ". Lock the layer to paint only on it.");
}

void PuzzleEditor::setWaterLayer(std::optional<uint32_t> layer)
{
    if (layer && *layer >= document_.layers.size()) {
        document_.status = "Water layer must refer to an existing layer.";
        return;
    }
    if (document_.waterLayer == layer) {
        return;
    }

    auto before = captureBeforeDocumentChange();
    document_.waterLayer = layer;
    document_.status = layer
        ? "Water enabled on layer " + std::to_string(*layer + 1) + "."
        : "Water disabled.";
    recordDocumentChange(std::move(before));
}

void PuzzleEditor::setCameraAngles(std::optional<CameraAngles> angles)
{
    if (angles && !angles->valid()) {
        document_.status =
            "Camera tilt must be 0 to 89 degrees and rotation -180 to 180 degrees.";
        return;
    }
    if (document_.cameraAngles == angles) {
        return;
    }
    auto before = captureBeforeDocumentChange();
    document_.cameraAngles = angles;
    document_.status = angles
        ? "Camera updated."
        : "Camera reset to default.";
    recordDocumentChange(std::move(before));
}

void PuzzleEditor::setZoom(std::optional<BoardZoom> zoom)
{
    if (zoom && !zoom->valid()) {
        document_.status = "Invalid zoom.";
        return;
    }
    if (document_.zoom == zoom) return;
    auto before = captureBeforeDocumentChange();
    document_.zoom = zoom;
    document_.status = zoom ? "Zoom updated." : "Zoom reset to automatic.";
    recordDocumentChange(std::move(before));
}

BoardZoom PuzzleEditor::automaticZoom() const
{
    return Puzzle::automaticZoom(document_).value_or(BoardZoom {});
}

void PuzzleEditor::setLighting(std::optional<BoardLighting> lighting)
{
    if (lighting && !lighting->valid()) {
        document_.status = "Invalid lighting.";
        return;
    }
    if (document_.lighting == lighting) return;
    auto before = captureBeforeDocumentChange();
    document_.lighting = lighting;
    document_.status = lighting ? "Lighting updated." : "Lighting reset to default.";
    recordDocumentChange(std::move(before));
}

void PuzzleEditor::setWaterLook(std::optional<BoardWater> water)
{
    if (water && !water->valid()) {
        document_.status = "Invalid water.";
        return;
    }
    if (document_.waterLook == water) return;
    auto before = captureBeforeDocumentChange();
    document_.waterLook = water;
    document_.status = water ? "Water updated." : "Water reset to default.";
    recordDocumentChange(std::move(before));
}

void PuzzleEditor::setLevelType(LevelType type)
{
    if (document_.levelType == type) return;
    auto before = captureBeforeDocumentChange();
    document_.levelType = type;
    document_.status = type == LevelType::Grounded
        ? "Level is grounded: no sky is drawn."
        : "Level is floating.";
    recordDocumentChange(std::move(before));
}

void PuzzleEditor::setIslandBiome(IslandBiome biome)
{
    if (document_.islandBiome == biome) return;
    auto before = captureBeforeDocumentChange();
    document_.islandBiome = biome;
    document_.status = "Islands: " + std::string(islandBiomeName(biome)) + ".";
    recordDocumentChange(std::move(before));
}

uint32_t PuzzleEditor::backgroundIslandSeed()
{
    while (document_.backgroundIslands.seed == 0) {
        document_.backgroundIslands.seed = std::random_device {}();
    }
    return document_.backgroundIslands.seed;
}

void PuzzleEditor::bakeBackgroundIslands(Puzzle::Definition& definition)
{
    if (editingOverworld()) return;
    if (definition.levelType != LevelType::Floating) {
        definition.backgroundIslands.islands.reset();
    } else if (islandBaker_) {
        definition.backgroundIslands.seed = backgroundIslandSeed();
        if (auto islands = islandBaker_(definition, definition.backgroundIslands.seed)) {
            definition.backgroundIslands.islands = std::move(islands);
        }
    }
    // Derived from the rest of the document, and never part of a
    // comparison: remembering it is no edit.
    document_.backgroundIslands = definition.backgroundIslands;
}

Puzzle::Definition PuzzleEditor::bakedDocumentDefinition()
{
    Puzzle::Definition definition = documentDefinition();
    bakeBackgroundIslands(definition);
    return definition;
}

void PuzzleEditor::setCharacter(CharacterType character)
{
    if (editingOverworld()) {
        document_.status = "Overworld hero placement is fixed to the Lorekeeper.";
        return;
    }
    auto before = captureBeforeDocumentChange();
    const TileType replacementType = startTileForCharacter(character);
    const char replacement = tileTypeToChar(replacementType);
    const std::optional<CharacterType> genericCharacter =
        replacementType == TileType::Player ? std::optional { character } : std::nullopt;
    bool changed = document_.character != genericCharacter;
    for (std::vector<std::string>& layer : document_.layers) {
        for (std::string& row : layer) {
            for (char& tile : row) {
                const std::optional<TileType> type = charToTileType(tile);
                if (type && tileTypeIsPlayerStart(*type) &&
                    tile != replacement) {
                    tile = replacement;
                    changed = true;
                }
            }
        }
    }
    document_.character = genericCharacter;
    if (!changed) {
        return;
    }
    document_.status = "All placed heroes changed to " +
        std::string(characterTypeName(character)) + ".";
    recordDocumentChange(std::move(before));
}

void PuzzleEditor::setLayerLocked(bool locked)
{
    if (locked != document_.layerLocked) {
        (void)endSelectedDecorationTransform();
    }
    document_.layerLocked = locked;
}

void PuzzleEditor::toggleLayerLock()
{
    setLayerLocked(!document_.layerLocked);
    document_.status = document_.layerLocked
        ? "Edits locked to layer " +
            std::to_string(document_.activeLayer + 1) + "."
        : "Layer lock off.";
}

void PuzzleEditor::setSelectedTile(TileType tile)
{
    if (document_.selectedTile != tile) {
        document_.selectedTileQuarterTurns = 0;
    }
    document_.selectedTile = tile;
    document_.tool = Tool::Tiles;
    noteRecentTile(tile);
}

void PuzzleEditor::rotateSelectedTile(int quarterTurns)
{
    const TileType rotated = rotateTileType(document_.selectedTile, quarterTurns);
    if (rotateTileType(document_.selectedTile, 1) != document_.selectedTile) {
        document_.selectedTile = rotated;
        document_.selectedTileQuarterTurns = 0;
    } else if (document_.selectedTile != TileType::Air) {
        document_.selectedTileQuarterTurns = static_cast<uint32_t>(
            (static_cast<int>(document_.selectedTileQuarterTurns) + quarterTurns % 4 + 4) % 4);
    }
    document_.status = "Rotated " + std::string(tileTypeDisplayName(document_.selectedTile)) + ".";
}

uint32_t PuzzleEditor::selectedTileQuarterTurns() const
{
    return document_.selectedTileQuarterTurns;
}

uint32_t PuzzleEditor::tileRotationQuarterTurns(GridPosition3 cell) const
{
    const auto rotation = std::ranges::lower_bound(document_.tileRotations,
        std::array { cell.z, cell.y, cell.x }, {}, [](const Puzzle::TileRotation& candidate) {
            return std::array { candidate.cell.z, candidate.cell.y, candidate.cell.x };
        });
    return rotation != document_.tileRotations.end() && rotation->cell == cell
        ? rotation->quarterTurns : 0U;
}

const std::vector<Puzzle::TileRotation>& PuzzleEditor::tileRotations() const
{
    return document_.tileRotations;
}

void PuzzleEditor::setTileRotation(GridPosition3 cell, uint32_t quarterTurns)
{
    const auto rotation = std::ranges::lower_bound(document_.tileRotations,
        std::array { cell.z, cell.y, cell.x }, {}, [](const Puzzle::TileRotation& candidate) {
            return std::array { candidate.cell.z, candidate.cell.y, candidate.cell.x };
        });
    const auto normalized = static_cast<uint8_t>(quarterTurns % 4);
    if (rotation != document_.tileRotations.end() && rotation->cell == cell) {
        if (normalized == 0) document_.tileRotations.erase(rotation);
        else rotation->quarterTurns = normalized;
    } else if (normalized != 0) {
        document_.tileRotations.insert(rotation, { .cell = cell, .quarterTurns = normalized });
    }
}

void PuzzleEditor::setSelectedGroundRock(GroundRock rock)
{
    document_.selectedGroundRock = rock;
}

GroundRock PuzzleEditor::selectedGroundRock() const
{
    if (document_.selectedGroundRock) return *document_.selectedGroundRock;
    return document_.groundSplats.empty() ? GroundRock {} : document_.groundSplats.front().rock();
}

GroundRock PuzzleEditor::groundRockAt(GridPosition3 cell) const
{
    return Puzzle::groundRockAt(document_.groundSplats, document_.groundPaint, cell);
}

bool PuzzleEditor::applySelectedGroundRock(bool cliffs)
{
    endStroke();
    auto before = captureBeforeDocumentChange();
    const GroundRock rock = selectedGroundRock();
    std::size_t changed = 0;
    for (std::size_t z = 0; z < document_.layers.size(); ++z) {
        for (std::size_t y = 0; y < document_.layers[z].size(); ++y) {
            for (std::size_t x = 0; x < document_.layers[z][y].size(); ++x) {
                const auto tile = charToTileType(document_.layers[z][y][x]).value_or(TileType::Air);
                if (!tileTypeHasSplatTop(tile) || tileTypeIsGround(tile) == cliffs) continue;
                const GridPosition3 cell { static_cast<int>(x), static_cast<int>(y), static_cast<int>(z) };
                if (groundRockAt(cell).sameLook(rock)) continue;
                assignGroundRock(document_, cell, rock);
                ++changed;
            }
        }
    }
    if (changed == 0) return false;
    pendingMove_.reset();
    recordDocumentChange(std::move(before));
    return true;
}

void PuzzleEditor::setTool(Tool tool)
{
    document_.tool = tool;
}

void PuzzleEditor::cycleTool()
{
    switch (document_.tool) {
    case Tool::Tiles:
        document_.tool = Tool::Decorations;
        break;
    case Tool::Decorations:
        document_.tool = Tool::TileDecorations;
        break;
    case Tool::TileDecorations:
        document_.tool = editingOverworld() ? Tool::Selectors : Tool::Tiles;
        break;
    case Tool::Selectors:
        document_.tool = Tool::Tiles;
        break;
    }
    pendingMove_.reset();
    document_.status = document_.tool == Tool::Tiles
        ? "Tool: Tiles."
        : document_.tool == Tool::Decorations
            ? "Tool: Mesh Decorations."
            : document_.tool == Tool::TileDecorations
                ? "Tool: Tile Decorations."
                : "Tool: Selectors.";
}

void PuzzleEditor::noteRecentTile(TileType tile)
{
    if (tile == TileType::Air || std::ranges::find(recentTiles_, tile) != recentTiles_.end()) {
        return;
    }
    recentTiles_.insert(recentTiles_.begin(), tile);
    if (recentTiles_.size() > recentTileCapacity) {
        recentTiles_.resize(recentTileCapacity);
    }
}

const std::vector<TileType>& PuzzleEditor::recentTiles() const
{
    return recentTiles_;
}

bool PuzzleEditor::selectRecentTile(std::size_t slot)
{
    if (slot >= recentTiles_.size()) {
        return false;
    }
    setSelectedTile(recentTiles_[slot]);
    document_.status = "Selected " +
        std::string(tileTypeDisplayName(document_.selectedTile)) + ".";
    return true;
}

TileType PuzzleEditor::pickableTileAt(GridPosition3 cell) const
{
    // A fence brush can pick or move its own edge over an occupied square.
    // Other brushes can still reach the unit or surface in the same cell.
    const TileType tile = authoredTileAt(cell);
    if (tileTypeIsFence(selectedTile()) &&
        std::ranges::find(fences(), Puzzle::Fence { cell, selectedTile() }) != fences().end()) {
        return selectedTile();
    }
    if (tile != TileType::Air) return tile;
    const auto fence = std::ranges::find(fences(), cell, &Puzzle::Fence::cell);
    return fence != fences().end() ? fence->tile : TileType::Air;
}

std::optional<TileType> PuzzleEditor::pickTile(GridPosition3 pickedCell)
{
    std::optional<TileType> picked;
    GridPosition3 selectedCell = pickedCell;
    if (document_.layerLocked) {
        const TileType tile =
            pickableTileAt({ pickedCell.x, pickedCell.y, document_.activeLayer });
        if (tile != TileType::Air) {
            picked = tile;
            selectedCell.z = document_.activeLayer;
        }
    } else {
        for (int z = static_cast<int>(documentDepth()) - 1; z >= 0; --z) {
            const TileType tile = pickableTileAt({ pickedCell.x, pickedCell.y, z });
            if (tile != TileType::Air) {
                picked = tile;
                selectedCell.z = z;
                break;
            }
        }
    }
    if (!picked) {
        document_.status = "Nothing to pick there.";
        return std::nullopt;
    }
    setSelectedTile(*picked);
    document_.status =
        "Picked " + std::string(tileTypeDisplayName(*picked)) + ".";
    if (tileTypeIsFence(*picked)) return picked;
    document_.selectedTileQuarterTurns = tileRotationQuarterTurns(selectedCell);
    if (tileTypeHasSplatTop(*picked)) document_.selectedGroundRock = groundRockAt(selectedCell);
    // Picking a pressure plate, device, or linked movable object also picks
    // up its link color.
    for (int z = static_cast<int>(documentDepth()) - 1; z >= 0; --z) {
        if (document_.layerLocked && z != document_.activeLayer) {
            continue;
        }
        const GridPosition3 cell { pickedCell.x, pickedCell.y, z };
        if (authoredTileAt(cell) == TileType::Air) {
            continue;
        }
        const std::optional<Vec3> color = tileTypeIsMovableObject(*picked)
            ? objectLinkColorAt(cell)
            : linkColorAt(cell);
        if (color) {
            activeLinkColor_ = *color;
            document_.status = "Picked " +
                std::string(tileTypeDisplayName(*picked)) +
                " and its link color.";
        }
        break;
    }
    return picked;
}

void PuzzleEditor::setSelectedDecorationModel(std::string modelName)
{
    document_.selectedDecorationModel = std::move(modelName);
    document_.meshDecorationPlacementEnabled = true;
    document_.tool = Tool::Decorations;
}

void PuzzleEditor::setTileDecorationBrush(TileDecorations::Brush brush,
    bool preserveVariant)
{
    brush = TileDecorations::normalized(brush);
    if (brush.randomVariation && !preserveVariant) {
        if (document_.tileDecorationBrush.randomVariation) {
            // Style, layout, orientation and resume actions retain the next
            // variant already shown by the placement preview.
            brush.variant = document_.tileDecorationBrush.variant;
        } else {
            std::uniform_int_distribution<uint32_t> choose(
                0, TileDecorations::variantCount - 1);
            brush.variant = static_cast<uint8_t>(choose(tileDecorationRandom_));
        }
    }
    document_.tileDecorationBrush = brush;
    document_.tileDecorationPlacementEnabled = true;
    document_.tool = Tool::TileDecorations;
}

void PuzzleEditor::rotateTileDecorationBrush(int quarterTurns)
{
    auto brush = document_.tileDecorationBrush;
    brush.quarterTurns = static_cast<uint8_t>(
        (brush.quarterTurns + quarterTurns % 4 + 4) % 4);
    setTileDecorationBrush(brush);
}

const TileDecorations::Brush& PuzzleEditor::tileDecorationBrush() const
{
    return document_.tileDecorationBrush;
}

std::string_view PuzzleEditor::selectedTileDecorationModel() const
{
    return TileDecorations::modelName(document_.tileDecorationBrush);
}

bool PuzzleEditor::decorationToolActive() const
{
    return document_.tool == Tool::Decorations ||
        document_.tool == Tool::TileDecorations;
}

bool PuzzleEditor::placingDecoration() const
{
    return document_.tool == Tool::TileDecorations
        ? document_.tileDecorationPlacementEnabled
        : document_.tool == Tool::Decorations && document_.meshDecorationPlacementEnabled &&
            !document_.selectedDecorationModel.empty();
}

std::optional<Puzzle::Decoration> PuzzleEditor::decorationPlacementPreview(
    GridPosition3 surfaceCell) const
{
    const auto previews = decorationPlacementPreviews(surfaceCell);
    return previews.empty() ? std::nullopt : std::optional(previews.front());
}

std::vector<Puzzle::Decoration> PuzzleEditor::decorationPlacementPreviews(
    GridPosition3 surfaceCell) const
{
    if (document_.layerLocked) {
        surfaceCell.z = document_.activeLayer;
    }
    if (!placingDecoration() ||
        surfaceCell.x < 0 || surfaceCell.y < 0 || surfaceCell.z < 0 ||
        surfaceCell.x >= static_cast<int>(documentWidth()) ||
        surfaceCell.y >= static_cast<int>(documentHeight())) {
        return {};
    }
    const bool tileDecoration = document_.tool == Tool::TileDecorations;
    if (tileDecoration && TileDecorations::isGroundFence(document_.tileDecorationBrush.style)) {
        // A rustic fence stands just inside each decorated edge of the tile:
        // one section between two posts, the posts inset as far from the
        // edge's ends as the line is from the edge, so two edges of a tile
        // meet at one corner post. A free end reaches across the seam to a
        // post already standing on its line, such as the end of a run on the
        // next tile, so runs join without a gap or a double post.
        const auto& brush = document_.tileDecorationBrush;
        const uint8_t selected = TileDecorations::edgeMask(brush);
        const float elevation = static_cast<float>(surfaceCell.z);
        const Vec2 origin { static_cast<float>(surfaceCell.x), static_cast<float>(surfaceCell.y) };
        const auto edgeLine = [&](std::size_t side, float u) -> Vec2 {
            if (side == 0) return origin + Vec2 { u, TileDecorations::groundFenceInset };
            if (side == 1) return origin + Vec2 { 1 - TileDecorations::groundFenceInset, u };
            if (side == 2) return origin + Vec2 { 1 - u, 1 - TileDecorations::groundFenceInset };
            return origin + Vec2 { TileDecorations::groundFenceInset, 1 - u };
        };
        const auto level = [&](const Puzzle::Decoration& decoration) {
            return approximately(decoration.position.z, elevation, .0002f);
        };
        const auto postAt = [&](Vec2 point) {
            return [&, point](const Puzzle::Decoration& decoration) {
                return TileDecorations::isFencePost(decoration.model) && level(decoration) &&
                    approximately(decoration.position.x, point.x, .0002f) &&
                    approximately(decoration.position.y, point.y, .0002f);
            };
        };
        std::vector<Puzzle::Decoration> result;
        for (std::size_t side = 0; side < 4; ++side) {
            if ((selected & (1U << side)) == 0) continue;
            std::array<Vec2, 2> ends { edgeLine(side, TileDecorations::groundFenceInset),
                edgeLine(side, 1 - TileDecorations::groundFenceInset) };
            const Vec2 along = edgeLine(side, 1) - edgeLine(side, 0);
            const Vec2 across { -along.y, along.x };
            const auto onLine = [&](Vec2 point) {
                return std::abs(dot(point - ends[0], across)) < .002f;
            };
            // The edge is already fenced when a section lies along its line
            // with its middle inside this tile.
            const bool fenced = std::ranges::any_of(document_.decorations, [&](const auto& existing) {
                if (!TileDecorations::isFenceSlats(existing.model) || !level(existing)) return false;
                const Vec2 middle { existing.position.x, existing.position.y };
                const float u = dot(middle - edgeLine(side, 0), along);
                return onLine(middle) && u > 0 && u < 1 &&
                    approximately(std::remainder(existing.rotationDegrees.z -
                        static_cast<float>(side) * 90.0f, 180.0f), 0.0f, .02f);
            });
            if (fenced) continue;
            for (std::size_t end = 0; end < 2; ++end) {
                const std::size_t adjacent = (side + (end == 0 ? 3 : 1)) % 4;
                if ((selected & (1U << adjacent)) != 0) continue;
                const Vec2 outward = end == 0 ? -along : along;
                const float reach = 2 * TileDecorations::groundFenceInset + .03f;
                std::optional<Vec2> nearest;
                for (const auto& existing : document_.decorations) {
                    if (!TileDecorations::isFencePost(existing.model) || !level(existing)) continue;
                    const Vec2 point { existing.position.x, existing.position.y };
                    const float distance = dot(point - ends[end], outward);
                    if (!onLine(point) || distance <= .001f || distance > reach) continue;
                    if (!nearest || distance < dot(*nearest - ends[end], outward)) nearest = point;
                }
                if (nearest) ends[end] = *nearest;
            }
            const Vec2 span = ends[1] - ends[0];
            const Vec2 middle = (ends[0] + ends[1]) * .5f;
            const float yaw = radiansToDegrees(std::atan2(span.y, span.x));
            result.push_back(Puzzle::Decoration {
                .model = std::string(selectedTileDecorationModel()),
                .position = { middle.x, middle.y, elevation },
                .rotationDegrees = { 0, 0, yaw },
                .scale = { std::sqrt(dot(span, span)), 1, 1 },
            });
            for (const Vec2 point : ends) {
                if (std::ranges::any_of(document_.decorations, postAt(point)) ||
                    std::ranges::any_of(result, postAt(point))) continue;
                result.push_back(Puzzle::Decoration {
                    .model = std::string(TileDecorations::postModel(brush.style, brush.variant)),
                    .position = { point.x, point.y, elevation },
                    .rotationDegrees = { 0, 0, yaw },
                });
            }
        }
        return result;
    }
    if (tileDecoration && document_.tileDecorationBrush.style == TileDecorations::Style::Fence) {
        const GridPosition3 wallCell { surfaceCell.x, surfaceCell.y,
            document_.layerLocked ? surfaceCell.z : surfaceCell.z - 1 };
        const auto tileAt = [&](GridPosition3 cell) {
            if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
                cell.x >= static_cast<int>(documentWidth()) ||
                cell.y >= static_cast<int>(documentHeight()) ||
                cell.z >= static_cast<int>(documentDepth())) return TileType::Air;
            return charToTileType(document_.layers[static_cast<std::size_t>(cell.z)]
                [static_cast<std::size_t>(cell.y)][static_cast<std::size_t>(cell.x)])
                .value_or(TileType::Air);
        };
        const TileType wall = tileAt(wallCell);
        if (!tileTypeIsWall(wall)) return {};

        constexpr std::array<GridPosition, 4> neighbors {{
            { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 },
        }};
        uint8_t exposed = 15;
        for (std::size_t side = 0; side < neighbors.size(); ++side) {
            if (tileTypeIsWall(tileAt({ wallCell.x + neighbors[side].x,
                    wallCell.y + neighbors[side].y, wallCell.z }))) {
                exposed &= static_cast<uint8_t>(~(1U << side));
            }
        }
        const uint8_t selected = TileDecorations::edgeMask(document_.tileDecorationBrush) & exposed;
        if (selected == 0) return {};

        // Fence timbers are rigid meshes. Follow the broad rock face with a
        // small inward lean, keeping the thin slats outside its seam collars.
        // A constant lean across both native variants preserves full-height
        // post joins when neighboring tiles have different randomized rocks.
        const bool cliff = tileTypeIsCliffWall(wall);
        // Shared clearance lets stone and cliff sections meet at one post.
        constexpr float clearance = .06f;
        const float chamfer = cliff ? cliffWallCornerTaperRadius * .25f : .018f;
        const float lean = cliff ? cliffWallCornerTaperAmounts[1] * .5f : 0.0f;
        const float tilt = -radiansToDegrees(std::atan(lean));
        const float verticalScale = std::sqrt(1.0f + lean * lean);
        const float elevation = static_cast<float>(wallCell.z);
        const Vec2 origin { static_cast<float>(wallCell.x), static_cast<float>(wallCell.y) };
        const auto edgePoint = [](std::size_t side, float u) -> Vec2 {
            if (side == 0) return { u, 0 };
            if (side == 1) return { 1, u };
            if (side == 2) return { 1 - u, 1 };
            return { 0, 1 - u };
        };
        const auto samePosition = [](Vec3 a, Vec3 b) {
            return approximately(a.x, b.x, .0002f) &&
                approximately(a.y, b.y, .0002f) && approximately(a.z, b.z, .0002f);
        };
        const auto sameSlats = [&](const Puzzle::Decoration& a, const Puzzle::Decoration& b) {
            return TileDecorations::isFenceSlats(a.model) && samePosition(a.position, b.position) &&
                approximately(a.scale.x, b.scale.x, .0002f) &&
                // Reversing a section's local X direction or wrapping its yaw
                // does not create another span between the same two posts.
                approximately(std::remainder(a.rotationDegrees.z - b.rotationDegrees.z,
                    180.0f), 0.0f, .0002f);
        };
        std::vector<Puzzle::Decoration> result;
        std::array<Puzzle::Decoration, 4> sides;
        std::array<std::array<Vec2, 2>, 4> endpoints;
        std::array<bool, 4> sidePresent {};
        const auto slatsBetween = [&](Vec2 first, Vec2 second) {
            const Vec2 span = second - first;
            return Puzzle::Decoration {
                .model = std::string(selectedTileDecorationModel()),
                .position = { (first.x + second.x) * .5f,
                    (first.y + second.y) * .5f, elevation },
                .rotationDegrees = { tilt, 0, radiansToDegrees(std::atan2(span.y, span.x)) },
                .scale = { std::sqrt(dot(span, span)), 1, verticalScale },
            };
        };
        const auto faceSection = [&](GridPosition3 owner, std::size_t side)
            -> const Puzzle::Decoration* {
            const Vec2 center = Vec2 { static_cast<float>(owner.x), static_cast<float>(owner.y) } +
                edgePoint(side, .5f) + Vec2 { static_cast<float>(neighbors[side].x),
                    static_cast<float>(neighbors[side].y) } * clearance;
            const auto found = std::ranges::find_if(document_.decorations, [&](const auto& existing) {
                if (!TileDecorations::isFenceSlats(existing.model) ||
                    !approximately(existing.position.z, static_cast<float>(owner.z), .0002f) ||
                    !approximately(existing.rotationDegrees.y, 0.0f, .0002f) ||
                    !approximately(std::remainder(existing.rotationDegrees.z -
                        static_cast<float>(side) * 90.0f, 180.0f), 0.0f, .0002f) ||
                    existing.scale.x < .88f || existing.scale.x > 1.1f) return false;
                // Recognize a face previously shortened at a convex corner,
                // or extended to an older neighbor's endpoint. Leave freely
                // moved/scaled decorations outside this narrow authored band.
                return side % 2 == 0
                    ? approximately(existing.position.y, center.y, .0002f) &&
                        approximately(existing.position.x, center.x, .06f)
                    : approximately(existing.position.x, center.x, .0002f) &&
                        approximately(existing.position.y, center.y, .06f);
            });
            return found == document_.decorations.end() ? nullptr : &*found;
        };
        const auto sectionEndpoints = [&](const Puzzle::Decoration& section, std::size_t side) {
            const float yaw = degreesToRadians(section.rotationDegrees.z);
            Vec2 halfSpan { std::cos(yaw) * section.scale.x * .5f,
                std::sin(yaw) * section.scale.x * .5f };
            const Vec2 direction = edgePoint(side, 1) - edgePoint(side, 0);
            if (dot(halfSpan, direction) < 0) halfSpan = -halfSpan;
            const Vec2 center { section.position.x, section.position.y };
            return std::array<Vec2, 2> { center - halfSpan, center + halfSpan };
        };
        for (std::size_t side = 0; side < sides.size(); ++side) {
            if (const auto* existing = faceSection(wallCell, side)) {
                // Wall edits can change the expected chamfer. Existing fence
                // timbers keep their authored transforms and terminal posts.
                sides[side] = *existing;
                endpoints[side] = sectionEndpoints(*existing, side);
                sidePresent[side] = true;
                continue;
            }
            const std::size_t previous = (side + 3) % 4;
            const std::size_t next = (side + 1) % 4;
            const Vec2 outward { static_cast<float>(neighbors[side].x),
                static_cast<float>(neighbors[side].y) };
            // Only exposed convex corners are chamfered. Hidden neighbor joins
            // end exactly at the cell seam, so an arbitrarily long run shares
            // one post there rather than leaving gaps or double posts.
            const float start = (exposed & (1U << previous)) != 0 ? chamfer : 0.0f;
            const float end = (exposed & (1U << next)) != 0 ? 1.0f - chamfer : 1.0f;
            endpoints[side] = { origin + edgePoint(side, start) + outward * clearance,
                origin + edgePoint(side, end) + outward * clearance };
            for (std::size_t endpoint = 0; endpoint < 2; ++endpoint) {
                const std::size_t adjacent = endpoint == 0 ? previous : next;
                if ((exposed & (1U << adjacent)) != 0) continue;
                const GridPosition3 neighbor { wallCell.x + neighbors[adjacent].x,
                    wallCell.y + neighbors[adjacent].y, wallCell.z };
                if (const auto* existing = faceSection(neighbor, side)) {
                    const Vec2 join = sectionEndpoints(*existing, side)[1 - endpoint];
                    const Vec2 gap = join - endpoints[side][endpoint];
                    if (dot(gap, gap) <= .09f * .09f) endpoints[side][endpoint] = join;
                }
            }
            sides[side] = slatsBetween(endpoints[side][0], endpoints[side][1]);
            sidePresent[side] = (selected & (1U << side)) != 0 ||
                std::ranges::any_of(document_.decorations, [&](const auto& existing) {
                    return sameSlats(existing, sides[side]);
                });
        }
        const auto addSection = [&](const Puzzle::Decoration& section,
                                    const std::array<Vec2, 2>& points) {
            if (!std::ranges::any_of(document_.decorations, [&](const auto& existing) {
                    return sameSlats(existing, section);
                }) && !std::ranges::any_of(result, [&](const auto& existing) {
                    return sameSlats(existing, section);
                })) result.push_back(section);
            for (const Vec2 point : points) {
                const Vec3 position { point.x, point.y, elevation };
                const auto hasPost = [&](const auto& existing) {
                    return TileDecorations::isFencePost(existing.model) &&
                        samePosition(existing.position, position);
                };
                if (std::ranges::any_of(document_.decorations, hasPost) ||
                    std::ranges::any_of(result, hasPost)) continue;
                result.push_back(Puzzle::Decoration {
                    .model = std::string(TileDecorations::fencePostModels[
                        document_.tileDecorationBrush.variant]),
                    .position = position,
                    .rotationDegrees = section.rotationDegrees,
                    .scale = { 1, 1, verticalScale },
                });
            }
        };
        for (std::size_t side = 0; side < sides.size(); ++side) {
            if ((selected & (1U << side)) != 0) addSection(sides[side], endpoints[side]);
        }
        for (std::size_t side = 0; side < sides.size(); ++side) {
            const std::size_t next = (side + 1) % 4;
            const uint8_t cornerMask = static_cast<uint8_t>((1U << side) | (1U << next));
            if ((exposed & cornerMask) != cornerMask || (selected & cornerMask) == 0 ||
                !sidePresent[side] || !sidePresent[next]) continue;
            const std::array<Vec2, 2> points { endpoints[side][1], endpoints[next][0] };
            addSection(slatsBetween(points[0], points[1]), points);
        }
        // At an inward bend, the incident faces belong to two different wall
        // cells. Bridge their terminal posts across the small empty notch.
        for (std::size_t side = 0; side < sides.size(); ++side) {
            if ((selected & (1U << side)) == 0) continue;
            for (std::size_t endpoint = 0; endpoint < 2; ++endpoint) {
                const std::size_t adjacent = (side + (endpoint == 0 ? 3 : 1)) % 4;
                if ((exposed & (1U << adjacent)) != 0) continue;
                const GridPosition3 otherWall {
                    wallCell.x + neighbors[side].x + neighbors[adjacent].x,
                    wallCell.y + neighbors[side].y + neighbors[adjacent].y, wallCell.z };
                if (!tileTypeIsWall(tileAt(otherWall))) continue;
                const std::size_t otherSide = (adjacent + 2) % 4;
                const auto* otherSection = faceSection(otherWall, otherSide);
                if (!otherSection) continue;
                const Vec2 corner = origin + edgePoint(side, static_cast<float>(endpoint));
                const Vec2 target = corner + Vec2 { static_cast<float>(neighbors[otherSide].x),
                    static_cast<float>(neighbors[otherSide].y) } * clearance;
                const auto otherEndpoints = sectionEndpoints(*otherSection, otherSide);
                const Vec2 firstGap = otherEndpoints[0] - target;
                const Vec2 secondGap = otherEndpoints[1] - target;
                const Vec2 otherPoint = dot(firstGap, firstGap) < dot(secondGap, secondGap)
                    ? otherEndpoints[0] : otherEndpoints[1];
                std::array<Vec2, 2> points { endpoints[side][endpoint], otherPoint };
                const Vec2 gap = points[1] - points[0];
                if (dot(gap, gap) > .15f * .15f || dot(gap, gap) < .0002f * .0002f) continue;
                // Keep the panel's lean toward the supporting walls for
                // either painting order around this concave corner.
                const Vec2 inward { static_cast<float>(neighbors[adjacent].x - neighbors[side].x),
                    static_cast<float>(neighbors[adjacent].y - neighbors[side].y) };
                if (dot(Vec2 { -gap.y, gap.x }, inward) < 0) std::swap(points[0], points[1]);
                addSection(slatsBetween(points[0], points[1]), points);
            }
        }
        return result;
    }
    return { Puzzle::Decoration {
        .model = tileDecoration
            ? std::string(selectedTileDecorationModel())
            : document_.selectedDecorationModel,
        .position = {
            static_cast<float>(surfaceCell.x) + 0.5f,
            static_cast<float>(surfaceCell.y) + 0.5f,
            static_cast<float>(surfaceCell.z),
        },
        .rotationDegrees = {
            0.0f, 0.0f, tileDecoration
                ? static_cast<float>(document_.tileDecorationBrush.quarterTurns) * 90.0f
                : 0.0f,
        },
    } };
}

bool PuzzleEditor::placeSelector(GridPosition3 cell)
{
    if (!editingOverworld()) {
        document_.status =
            "Puzzle selectors can only be placed in the overworld.";
        return false;
    }
    const auto existing = std::ranges::find(
        document_.selectors, cell, &Puzzle::PuzzleSelector::cell);
    if (existing != document_.selectors.end()) {
        document_.selectedSelector = static_cast<std::size_t>(
            std::distance(document_.selectors.begin(), existing));
        document_.tool = Tool::Selectors;
        document_.status =
            "Selected Selector " + std::to_string(existing->id) + ".";
        return true;
    }
    if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
        cell.x >= static_cast<int>(documentWidth()) ||
        cell.y >= static_cast<int>(documentHeight()) ||
        cell.z >= static_cast<int>(documentDepth())) {
        document_.status = "Selectors must be placed on the board.";
        return false;
    }

    uint32_t highestId = 0;
    for (const Puzzle::PuzzleSelector& selector : document_.selectors) {
        highestId = std::max(highestId, selector.id);
    }
    if (highestId == std::numeric_limits<uint32_t>::max()) {
        document_.status = "This screen has run out of puzzle selector IDs.";
        return false;
    }
    const uint32_t nextId = highestId + 1;
    auto before = captureBeforeDocumentChange();
    document_.selectors.push_back({ .id = nextId, .cell = cell });
    std::ranges::sort(
        document_.selectors, {}, &Puzzle::PuzzleSelector::id);
    const auto added = std::ranges::find(
        document_.selectors, nextId, &Puzzle::PuzzleSelector::id);
    document_.selectedSelector = static_cast<std::size_t>(
        std::distance(document_.selectors.begin(), added));
    document_.tool = Tool::Selectors;
    document_.status =
        "Placed Selector " + std::to_string(nextId) + ".";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::selectSelector(std::size_t index)
{
    if (index >= document_.selectors.size()) {
        return false;
    }
    document_.selectedSelector = index;
    document_.tool = Tool::Selectors;
    return true;
}

void PuzzleEditor::clearSelectorSelection()
{
    document_.selectedSelector.reset();
}

bool PuzzleEditor::updateSelectedSelectorTarget(
    std::optional<PuzzleId> target)
{
    if (!document_.selectedSelector ||
        *document_.selectedSelector >= document_.selectors.size()) {
        return false;
    }
    if (target && target->value < 0) {
        document_.status = "Selector targets must not be negative.";
        return false;
    }
    Puzzle::PuzzleSelector& selector =
        document_.selectors[*document_.selectedSelector];
    if (selector.target == target && !selector.draftName && !selector.draftId) {
        return true;
    }
    auto before = captureBeforeDocumentChange();
    selector.target = target;
    selector.draftName.reset();
    selector.draftId.reset();
    document_.status = target
        ? "Assigned Selector " + std::to_string(selector.id) +
            " to puzzle " + std::to_string(target->value) + "."
        : "Unassigned Selector " + std::to_string(selector.id) + ".";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::deleteSelectedSelector()
{
    if (!document_.selectedSelector ||
        *document_.selectedSelector >= document_.selectors.size()) {
        return false;
    }
    auto before = captureBeforeDocumentChange();
    const uint32_t id =
        document_.selectors[*document_.selectedSelector].id;
    document_.selectors.erase(
        document_.selectors.begin() +
        static_cast<std::ptrdiff_t>(*document_.selectedSelector));
    if (document_.selectors.empty()) {
        document_.selectedSelector.reset();
    } else {
        document_.selectedSelector = std::min(
            *document_.selectedSelector,
            document_.selectors.size() - 1);
    }
    document_.status = "Deleted Selector " + std::to_string(id) + ".";
    recordDocumentChange(std::move(before));
    return true;
}

void PuzzleEditor::selectDocument(const std::filesystem::path& path)
{
    document_.filePath = path;
    document_.status = "Selected " + path.string();
}

std::filesystem::path PuzzleEditor::draftKey(
    const std::filesystem::path& path)
{
    return path.empty()
        ? std::filesystem::path {}
        : normalizedAbsolutePath(path);
}

bool PuzzleEditor::documentDirty(const Document& document) const
{
    const auto saved = savedDocuments_.find(draftKey(document.loadedPath));
    return saved == savedDocuments_.end()
        ? !document.layers.empty()
        : saved->second.publicationPending || saved->second.content != document;
}

PuzzleEditor::SavedDocument& PuzzleEditor::noteSavedDocument(
    const std::filesystem::path& path, const MoodLibrary* library)
{
    const auto key = draftKey(path);
    const bool moved = draftKey(document_.loadedPath) != key;
    const bool refreshed = refreshBoardMood(document_.lighting, library);
    if (moved || refreshed) {
        // Undo/redo keeps the current path and the saved fallback for a linked mood.
        const auto bindSavedVersion = [&](DocumentVersion& snapshot) {
            if (snapshot.identity == document_.identity) {
                if (moved) {
                    snapshot.loadedPath = path;
                    snapshot.filePath = path;
                }
                if (refreshed) refreshBoardMood(snapshot.lighting, library);
            }
        };
        for (EditHistory* history : { &editHistory_, &redoHistory_ }) {
            for (EditActionRecord& record : *history) {
                bindSavedVersion(record.before);
                bindSavedVersion(record.after);
                record.retainedBytes = recordStorageBytes(record);
            }
        }
        if (strokeBefore_) bindSavedVersion(*strokeBefore_);
        if (decorationTransformBefore_) bindSavedVersion(*decorationTransformBefore_);
        trimHistory();
    }
    document_.loadedPath = path;
    document_.filePath = path;
    drafts_.erase(key);
    return savedDocuments_.insert_or_assign(
        key, SavedDocument { .content = document_ }).first->second;
}

void PuzzleEditor::cacheActiveDraft()
{
    endStroke();
    const std::filesystem::path key = draftKey(document_.loadedPath);
    if (key.empty()) {
        return;
    }
    if (!dirty()) {
        drafts_.erase(key);
        return;
    }
    // Complete the potentially throwing document copy before transferring
    // its histories. The active document owns them again if opening fails.
    DraftState& draft = drafts_.try_emplace(key).first->second;
    draft.document = document_;
    draft.editHistory = std::move(editHistory_);
    draft.redoHistory = std::move(redoHistory_);
}

bool PuzzleEditor::setBrowserRoot(const std::filesystem::path& path)
{
    std::error_code error;
    if (!std::filesystem::exists(path, error) ||
        !std::filesystem::is_directory(path, error)) {
        document_.status = "Browser root does not exist or is not a directory.";
        return false;
    }

    document_.browserRoot = path;
    invalidateBrowserSnapshots();
    document_.status = "Browser root changed.";
    return true;
}

bool PuzzleEditor::paintCell(GridPosition3 position)
{
    return setCellWithRotation(position, document_.selectedTile, document_.selectedTileQuarterTurns);
}

std::optional<Puzzle::Fence> PuzzleEditor::fenceToErase(GridPosition3 position) const
{
    if (!containsRegion(position, position) || fences().empty()) return std::nullopt;
    if (tileTypeIsFence(selectedTile())) {
        const auto key = Puzzle::Fence { position, selectedTile() }.edgeKey();
        const auto edge = std::ranges::lower_bound(fences(), key, {}, &Puzzle::Fence::edgeKey);
        if (edge != fences().end() && edge->edgeKey() == key) return *edge;
    } else if (authoredTileAt(position) == TileType::Air) {
        const auto edge = std::ranges::find(fences(), position, &Puzzle::Fence::cell);
        if (edge != fences().end()) return *edge;
    }
    return std::nullopt;
}

bool PuzzleEditor::eraseFence(Puzzle::Fence fence)
{
    const auto at = std::ranges::lower_bound(document_.fences, fence.edgeKey(), {}, &Puzzle::Fence::edgeKey);
    if (at == document_.fences.end() || *at != fence) return false;
    auto before = captureBeforeDocumentChange();
    document_.fences.erase(at);
    document_.activeLayer = fence.cell.z;
    document_.status = "Removed fence.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::eraseCell(GridPosition3 position)
{
    // With a fence brush, a missed edge must never erase the underlying
    // occupant or a different edge. The same edge is reachable from either side.
    if (const auto edge = fenceToErase(position)) return eraseFence(*edge);
    if (tileTypeIsFence(selectedTile())) return false;
    if (tileTypeIsWaterStream(authoredTileAt(position))) {
        const bool implicitWater = document_.waterLayer &&
            static_cast<uint32_t>(position.z) == *document_.waterLayer;
        return setCell(position, implicitWater ? TileType::Air : TileType::Water);
    }
    return setCell(position, TileType::Air);
}

namespace {

struct EditRectangle {
    GridPosition3 min;
    GridPosition3 max;

    [[nodiscard]] bool contains(GridPosition3 cell) const
    {
        return cell.z == min.z && cell.x >= min.x && cell.x <= max.x &&
            cell.y >= min.y && cell.y <= max.y;
    }

    [[nodiscard]] bool containsDecoration(const Puzzle::Decoration& decoration) const
    {
        // Decorations rest on the top face of the selected layer.
        const auto& position = decoration.position;
        return position.x >= static_cast<float>(min.x) && position.x < static_cast<float>(max.x + 1) &&
            position.y >= static_cast<float>(min.y) && position.y < static_cast<float>(max.y + 1) &&
            position.z > static_cast<float>(min.z) && position.z <= static_cast<float>(min.z + 1);
    }
};

void visitRegionRecordFields(const auto& visit)
{
    visit(&Puzzle::Definition::selectors);
    visit(&Puzzle::Definition::lecterns);
    visit(&Puzzle::Definition::gates);
    visit(&Puzzle::Definition::rotators);
    visit(&Puzzle::Definition::pistons);
    visit(&Puzzle::Definition::lockPlates);
    visit(&Puzzle::Definition::plates);
    visit(&Puzzle::Definition::fences);
    visit(&Puzzle::Definition::elevators);
    visit(&Puzzle::Definition::minecarts);
    visit(&Puzzle::Definition::objectLinks);
    visit(&Puzzle::Definition::portals);
    visit(&Puzzle::Definition::linkColors);
    visit(&Puzzle::Definition::groundPaint);
    visit(&Puzzle::Definition::tileRotations);
}

void eraseRegionContents(Puzzle::Definition& definition, const EditRectangle& rectangle,
    uint32_t selectorScreen)
{
    std::set<uint32_t> deletedSelectors;
    for (const auto& selector : definition.selectors) {
        if (rectangle.contains(selector.cell)) deletedSelectors.insert(selector.id);
    }
    visitRegionRecordFields([&](auto field) {
        std::erase_if(definition.*field, [&](const auto& record) { return rectangle.contains(record.cell); });
    });
    std::erase_if(definition.decorations, [&](const auto& decoration) {
        return rectangle.containsDecoration(decoration);
    });
    forEachLinkedDevice(definition, [&](auto& device) {
        std::erase_if(device.pressurePlates, [&](GridPosition3 source) { return rectangle.contains(source); });
    });
    for (auto& selector : definition.selectors) {
        std::erase_if(selector.prerequisites, [&](Puzzle::SelectorRef source) {
            return source.screen == selectorScreen && deletedSelectors.contains(source.id);
        });
    }
    auto& layer = definition.layers[rectangle.min.z];
    for (int y = rectangle.min.y; y <= rectangle.max.y; ++y) {
        std::fill_n(layer[y].begin() + rectangle.min.x,
            rectangle.max.x - rectangle.min.x + 1, tileTypeToChar(TileType::Air));
    }
}

void makePastedLinksIndependent(Puzzle::Definition& contents, const Puzzle::Definition& destination)
{
    auto used = usedLinkColors(destination);
    std::map<std::array<long, 3>, Vec3> deviceColors, objectColors;
    std::map<std::pair<uint32_t, std::array<long, 3>>, Vec3> portalColors;
    const auto newColor = [&](auto& colors, const auto& key) {
        const auto [found, inserted] = colors.try_emplace(key);
        if (inserted) {
            found->second = freshLinkColor([&](const auto& rgb) { return used.contains(rgb); });
            used.insert(linkColorKey(found->second));
        }
        return found->second;
    };
    const auto recolorDevice = [&](auto& record) {
        record.color = newColor(deviceColors, linkColorKey(record.color));
    };
    forEachLinkedDevice(contents, recolorDevice);
    std::ranges::for_each(contents.linkColors, recolorDevice);
    for (auto& record : contents.objectLinks) {
        record.color = newColor(objectColors, linkColorKey(record.color));
        record.scope = 0;
    }
    for (auto& portal : contents.portals) {
        // A copied local pair gets a fresh color. An explicit pair's source
        // identity must never reconnect a pasted portal to a different screen.
        portal.color = newColor(portalColors, std::pair { portal.overworldPair,
            portal.overworldPair == 0 ? linkColorKey(portal.color) : std::array<long, 3> {} });
        portal.scope = 0;
        portal.overworldPair = 0;
    }
    for (std::size_t index = 0; index < contents.linkGroupNames.size(); ++index) {
        auto& group = contents.linkGroupNames[index];
        const auto& colors = group.kind == Puzzle::LinkGroupKind::Object ? objectColors : deviceColors;
        const auto color = colors.find(linkColorKey(group.color));
        if (color == colors.end()) {
            group.name.clear();
            continue;
        }
        group.color = color->second;
        const std::string original = group.name;
        const auto matches = [&](const auto& existing) {
            return group.kind == existing.kind && sameGroupName(group.name, existing.name);
        };
        const auto earlierCopies = std::span(contents.linkGroupNames).first(index);
        for (std::size_t copy = 1; std::ranges::any_of(destination.linkGroupNames, matches) ||
            std::ranges::any_of(earlierCopies, matches); ++copy) {
            group.name = original + (copy == 1 ? " Copy" : " Copy " + std::to_string(copy));
        }
    }
    std::erase_if(contents.linkGroupNames, [](const auto& group) { return !Puzzle::isValidLinkGroupName(group.name); });
}

} // namespace

bool PuzzleEditor::containsRegion(GridPosition3 min, GridPosition3 max) const
{
    return min.x >= 0 && min.y >= 0 && min.z >= 0 && min.z == max.z &&
        min.x <= max.x && min.y <= max.y && std::cmp_less(max.x, documentWidth()) &&
        std::cmp_less(max.y, documentHeight()) && std::cmp_less(max.z, documentDepth());
}

std::optional<PuzzleEditor::RegionClipboard> PuzzleEditor::copyRegion(GridPosition3 min, GridPosition3 max) const
{
    if (!containsRegion(min, max)) return std::nullopt;
    const EditRectangle rectangle { min, max };
    RegionClipboard clipboard;
    clipboard.width = static_cast<uint32_t>(max.x - min.x + 1);
    clipboard.height = static_cast<uint32_t>(max.y - min.y + 1);
    clipboard.origin = min;
    clipboard.documentIdentity = document_.identity;
    auto& contents = clipboard.contents;
    auto& copiedLayer = contents.layers.emplace_back();
    copiedLayer.reserve(clipboard.height);
    for (int y = min.y; y <= max.y; ++y) {
        copiedLayer.push_back(document_.layers[min.z][y].substr(min.x, clipboard.width));
    }
    if (document_.waterLayer == static_cast<uint32_t>(min.z)) contents.waterLayer = 0;

    visitRegionRecordFields([&](auto field) {
        std::ranges::copy_if(document_.*field, std::back_inserter(contents.*field),
            [&](const auto& record) { return rectangle.contains(record.cell); });
    });
    std::ranges::copy_if(document_.decorations, std::back_inserter(contents.decorations),
        [&](const auto& decoration) { return rectangle.containsDecoration(decoration); });
    forEachLinkedDevice(contents, [&](auto& device) {
        std::erase_if(device.pressurePlates, [&](GridPosition3 cell) { return !rectangle.contains(cell); });
    });
    const auto screen = overworldScreenId().value_or(0);
    for (auto& selector : contents.selectors) {
        std::erase_if(selector.prerequisites, [&](Puzzle::SelectorRef source) {
            return source.screen != screen ||
                std::ranges::find(contents.selectors, source.id, &Puzzle::PuzzleSelector::id) == contents.selectors.end();
        });
    }
    const auto usedColors = usedLinkColors(contents);
    std::ranges::copy_if(document_.linkGroupNames, std::back_inserter(contents.linkGroupNames),
        [&](const auto& group) { return usedColors.contains(linkColorKey(group.color)); });
    std::ranges::copy_if(document_.groundSplats, std::back_inserter(contents.groundSplats), [&](const auto& splat) {
        return std::ranges::find(contents.groundPaint, splat.name, &Puzzle::GroundPaint::splat) != contents.groundPaint.end();
    });
    // The board it lands on may have another rock, so every tile carries its own.
    for (int y = min.y; y <= max.y; ++y) {
        for (int x = min.x; x <= max.x; ++x) {
            const GridPosition3 cell { x, y, min.z };
            if (!tileTypeHasSplatTop(authoredTileAt(cell))) continue;
            const GroundRock rock = groundRockAt(cell);
            const auto found = std::ranges::find(contents.groundPaint, cell, &Puzzle::GroundPaint::cell);
            if (found != contents.groundPaint.end()) found->rock = rock;
            else contents.groundPaint.push_back({ .cell = cell, .splat = {}, .rock = rock });
        }
    }
    return clipboard;
}

bool PuzzleEditor::pasteRegion(GridPosition3 origin, const RegionClipboard& clipboard)
{
    endStroke();
    const auto& source = clipboard.contents;
    const auto xEnd = static_cast<int64_t>(origin.x) + clipboard.width - 1;
    const auto yEnd = static_cast<int64_t>(origin.y) + clipboard.height - 1;
    if (clipboard.width == 0 || clipboard.height == 0 || source.layers.size() != 1 ||
        source.layers.front().size() != clipboard.height ||
        std::ranges::any_of(source.layers.front(), [&](const auto& row) { return row.size() != clipboard.width; }) ||
        !std::in_range<int>(xEnd) || !std::in_range<int>(yEnd)) {
        document_.status = "There is no valid copied area to paste.";
        return false;
    }
    const GridPosition3 max { static_cast<int>(xEnd), static_cast<int>(yEnd), origin.z };
    if (!containsRegion(origin, max)) {
        document_.status = "The copied area must fit inside the board.";
        return false;
    }
    if (origin == clipboard.origin && document_.identity == clipboard.documentIdentity &&
        copyRegion(origin, max)->contents == source) {
        document_.status = "The copied area is already here.";
        return false;
    }

    auto pasted = source;
    const GridPosition3 offset { origin.x - clipboard.origin.x, origin.y - clipboard.origin.y,
        origin.z - clipboard.origin.z };
    const auto translate = [&](GridPosition3& cell) {
        cell.x += offset.x;
        cell.y += offset.y;
        cell.z += offset.z;
    };
    for (auto& elevator : pasted.elevators) {
        for (int& stop : elevator.levels) {
            const auto shifted = static_cast<int64_t>(stop) + offset.z;
            if (shifted < 0 || std::cmp_greater_equal(shifted, documentDepth())) {
                document_.status = "The pasted elevator needs all its stop layers.";
                return false;
            }
            stop = static_cast<int>(shifted);
        }
    }
    const auto screen = overworldScreenId().value_or(0);
    if (!pasted.selectors.empty() && screen == 0) {
        document_.status = "Puzzle Selectors can only be pasted into the overworld.";
        return false;
    }
    uint32_t lastSelector = 0;
    for (const auto& selector : document_.selectors) lastSelector = std::max(lastSelector, selector.id);
    if (pasted.selectors.size() > std::numeric_limits<uint32_t>::max() - lastSelector) {
        document_.status = "This screen has run out of puzzle selector IDs.";
        return false;
    }
    std::map<uint32_t, uint32_t> selectorIds;
    for (auto& selector : pasted.selectors) {
        selectorIds.emplace(selector.id, ++lastSelector);
        selector.id = lastSelector;
    }
    for (auto& selector : pasted.selectors) {
        for (auto& prerequisite : selector.prerequisites) {
            prerequisite = { .screen = screen, .id = selectorIds.at(prerequisite.id) };
        }
    }
    makePastedLinksIndependent(pasted, document_);

    auto destination = static_cast<const Puzzle::Definition&>(document_);
    eraseRegionContents(destination, { origin, max }, screen);
    // An adjacent cell outside the pasted area may already own a border edge.
    std::erase_if(pasted.fences, [&](Puzzle::Fence fence) {
        translate(fence.cell);
        return std::ranges::binary_search(destination.fences, fence.edgeKey(), {}, &Puzzle::Fence::edgeKey);
    });
    auto& rows = pasted.layers.front();
    const bool overworld = editingOverworld();
    if (overworld && std::ranges::any_of(pasted.plates, [](const auto& plate) { return plate.tile == TileType::End; })) {
        document_.status = "End tiles are only available in puzzles.";
        return false;
    }
    const bool destinationHasImplicitWater = destination.waterLayer == static_cast<uint32_t>(origin.z);
    std::size_t pastedPlayers = 0;
    for (auto& row : rows) {
        for (char& glyph : row) {
            const auto tile = charToTileType(glyph).value_or(TileType::Air);
            if (overworld && tileTypeIsPlayerStart(tile)) {
                glyph = tileTypeToChar(TileType::Player);
                ++pastedPlayers;
            } else if (!overworld && tile == TileType::Player) {
                glyph = tileTypeToChar(TileType::Rogue);
            } else if (tile == TileType::Air && pasted.waterLayer && !destinationHasImplicitWater) {
                glyph = tileTypeToChar(TileType::Water);
            }
        }
    }
    if (pastedPlayers > 1) {
        document_.status = "Only one Lorekeeper can be pasted into the overworld.";
        return false;
    }
    if (pastedPlayers != 0) (void)removePlayerTiles(destination.layers, destination.plates, destination.tileRotations);
    for (std::size_t row = 0; row < rows.size(); ++row) {
        destination.layers[origin.z][origin.y + row].replace(origin.x, clipboard.width, rows[row]);
    }
    for (auto& paint : pasted.groundPaint) {
        const auto splat = std::ranges::find(pasted.groundSplats, paint.splat, &Puzzle::GroundSplat::name);
        if (splat == pasted.groundSplats.end() ||
            std::ranges::find(destination.groundSplats, *splat) == destination.groundSplats.end())
            paint.splat.clear();
    }
    const auto pastedRocks = pasted.groundPaint;
    forEachLinkedDevice(pasted, [&](auto& device) {
        for (auto& sourceCell : device.pressurePlates) translate(sourceCell);
    });
    visitRegionRecordFields([&](auto field) {
        for (auto& record : pasted.*field) {
            translate(record.cell);
            (destination.*field).push_back(std::move(record));
        }
    });
    for (auto& decoration : pasted.decorations) {
        decoration.position.x += static_cast<float>(offset.x);
        decoration.position.y += static_cast<float>(offset.y);
        decoration.position.z += static_cast<float>(offset.z);
        destination.decorations.push_back(std::move(decoration));
    }
    // Stored only where it differs from the rock of the map it landed on.
    for (const auto& paint : pastedRocks) {
        GridPosition3 cell = paint.cell;
        translate(cell);
        assignGroundRock(destination, cell, paint.rock);
    }
    for (auto& group : pasted.linkGroupNames) destination.linkGroupNames.push_back(std::move(group));
    sortLinkColors(destination.linkColors);
    std::ranges::sort(destination.fences, {}, &Puzzle::Fence::edgeKey);
    std::ranges::sort(destination.tileRotations, {}, [](const Puzzle::TileRotation& rotation) {
        return std::array { rotation.cell.z, rotation.cell.y, rotation.cell.x };
    });
    if (destination == document_) {
        document_.status = "The pasted area is unchanged.";
        return false;
    }
    auto before = captureDocumentSnapshot();
    static_cast<Puzzle::Definition&>(document_) = std::move(destination);
    for (int y = origin.y; y <= max.y; ++y) {
        for (int x = origin.x; x <= max.x; ++x) {
            const GridPosition3 cell { x, y, origin.z };
            if (const auto error = tilePlacementError(cell, authoredTileAt(cell)); !error.empty()) {
                document_.status = error;
                static_cast<DocumentVersion&>(document_) = std::move(before);
                return false;
            }
        }
    }
    document_.selectedDecoration.reset();
    document_.selectedSelector.reset();
    document_.status = "Pasted area.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::paintRegionCells(std::span<const GridPosition3> cells)
{
    endStroke();
    if (editingOverworld() && tileTypeIsPlayerStart(selectedTile()) && cells.size() > 1) {
        document_.status = "Place the Lorekeeper in a single cell.";
        return false;
    }
    (void)beginStroke();
    const auto reject = [&](std::string_view error) {
        document_.status = error;
        static_cast<DocumentVersion&>(document_) = std::move(*strokeBefore_);
        strokeBefore_.reset();
        strokeChanges_ = 0;
        return false;
    };
    for (const GridPosition3 cell : cells) {
        if (const auto error = tilePlacementError(cell, selectedTile()); !error.empty()) return reject(error);
        paintCell(cell);
    }
    // Painting one cell can remove support needed by another in the same area.
    for (const GridPosition3 cell : cells) {
        if (const auto error = tilePlacementError(cell, selectedTile()); !error.empty()) return reject(error);
    }
    const bool changed = endStroke();
    document_.status = changed ? "Filled area." : "The area already has the selected tile.";
    return changed;
}

bool PuzzleEditor::fillRegion(GridPosition3 min, GridPosition3 max, bool erase)
{
    endStroke();
    if (!containsRegion(min, max)) {
        document_.status = "Select an area inside one layer of the board.";
        return false;
    }
    if (erase) {
        auto before = captureDocumentSnapshot();
        eraseRegionContents(document_, { min, max }, overworldScreenId().value_or(0));
        if (static_cast<const Puzzle::Definition&>(before) == document_) {
            document_.status = "The area is already clear.";
            return false;
        }
        document_.selectedSelector.reset();
        document_.selectedDecoration.reset();
        document_.status = "Cleared area.";
        recordDocumentChange(std::move(before));
        return true;
    }
    std::vector<GridPosition3> cells;
    cells.reserve(static_cast<std::size_t>(max.x - min.x + 1) * (max.y - min.y + 1));
    for (int y = min.y; y <= max.y; ++y) {
        for (int x = min.x; x <= max.x; ++x) cells.push_back({ x, y, min.z });
    }
    return paintRegionCells(cells);
}

bool PuzzleEditor::floodFill(GridPosition3 cell)
{
    endStroke();
    if (!containsRegion(cell, cell)) {
        document_.status = "Choose a cell inside the board to fill.";
        return false;
    }
    const auto kindAt = [&](GridPosition3 position) {
        const auto tile = authoredTileAt(position);
        return tile == TileType::Air && documentHasWater(position) ? TileType::Water : tile;
    };
    const auto target = kindAt(cell);
    const auto width = static_cast<std::size_t>(documentWidth());
    std::vector<bool> visited(width * documentHeight());
    visited[cell.y * width + cell.x] = true;
    std::vector<GridPosition3> cells { cell };
    constexpr std::array<GridPosition, 4> neighbors { { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } } };
    for (std::size_t index = 0; index < cells.size(); ++index) {
        const auto current = cells[index];
        for (const auto delta : neighbors) {
            const GridPosition3 adjacent { current.x + delta.x, current.y + delta.y, current.z };
            if (!containsRegion(adjacent, adjacent)) continue;
            const auto mark = adjacent.y * width + adjacent.x;
            if (!visited[mark] && kindAt(adjacent) == target) cells.push_back(adjacent);
            visited[mark] = true;
        }
    }
    return paintRegionCells(cells);
}

bool PuzzleEditor::randomizeRocks(std::optional<uint32_t> seed)
{
    // A toolbar command must not become part of a still-open paint stroke.
    endStroke();
    auto before = captureBeforeDocumentChange();
    std::mt19937 random(seed ? *seed : std::random_device {}());
    std::uniform_int_distribution<uint32_t> choose(
        0, static_cast<uint32_t>(groundRockVariantCount - 1));
    std::uniform_int_distribution<uint32_t> chooseRotation(0, 3);
    std::size_t rocks = 0;
    std::size_t changed = 0;
    for (std::size_t z = 0; z < document_.layers.size(); ++z) {
        auto& layer = document_.layers[z];
        for (std::size_t y = 0; y < layer.size(); ++y) {
            auto& row = layer[y];
            for (std::size_t x = 0; x < row.size(); ++x) {
                char& character = row[x];
                const auto tile = charToTileType(character);
                if (!tile || !tileTypeIsGround(*tile)) continue;
                ++rocks;
                const uint32_t variant = choose(random);
                const TileType replacement = variant == 0 ? TileType::Ground
                    : static_cast<TileType>(static_cast<uint32_t>(TileType::GroundRock02) + variant - 1);
                const char replacementCharacter = tileTypeToChar(replacement);
                const GridPosition3 cell { static_cast<int>(x), static_cast<int>(y), static_cast<int>(z) };
                const uint32_t rotation = chooseRotation(random);
                changed += character != replacementCharacter || tileRotationQuarterTurns(cell) != rotation;
                character = replacementCharacter;
                setTileRotation(cell, rotation);
            }
        }
    }
    if (changed == 0) {
        document_.status = rocks == 0 ? "No ground rocks to randomize."
            : "Ground rock choices are unchanged.";
        return false;
    }
    pendingMove_.reset();
    document_.status = "Randomized " + std::to_string(rocks) +
        " ground rocks (" + std::to_string(changed) + " changed).";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::randomizeWalls(std::optional<uint32_t> seed)
{
    endStroke();
    auto before = captureBeforeDocumentChange();
    std::mt19937 random(seed ? *seed : std::random_device {}());
    std::uniform_int_distribution<uint32_t> choose(
        0, static_cast<uint32_t>(wallStoneVariantCount - 1));
    std::uniform_int_distribution<uint32_t> chooseCliff(
        0, static_cast<uint32_t>(cliffWallVariantCount - 1));
    std::uniform_int_distribution<uint32_t> chooseHedge(
        0, static_cast<uint32_t>(hedgeWallVariantCount - 1));
    std::uniform_int_distribution<uint32_t> chooseSandstone(
        0, static_cast<uint32_t>(sandstoneWallVariantCount - 1));
    std::uniform_int_distribution<uint32_t> chooseBasalt(
        0, static_cast<uint32_t>(basaltWallVariantCount - 1));
    std::uniform_int_distribution<uint32_t> chooseRuin(
        0, static_cast<uint32_t>(mossyRuinWallVariantCount - 1));
    std::uniform_int_distribution<uint32_t> choosePalisade(
        0, static_cast<uint32_t>(logPalisadeWallVariantCount - 1));
    std::uniform_int_distribution<uint32_t> chooseAdobe(
        0, static_cast<uint32_t>(adobeWallVariantCount - 1));
    std::uniform_int_distribution<uint32_t> chooseStackedSlate(
        0, static_cast<uint32_t>(stackedSlateWallVariantCount - 1));
    std::uniform_int_distribution<uint32_t> chooseIceBlock(
        0, static_cast<uint32_t>(iceBlockWallVariantCount - 1));
    std::uniform_int_distribution<uint32_t> choosePackedSnow(
        0, static_cast<uint32_t>(packedSnowWallVariantCount - 1));
    std::uniform_int_distribution<uint32_t> chooseRotation(0, 3);
    std::size_t walls = 0;
    std::size_t changed = 0;
    for (std::size_t z = 0; z < document_.layers.size(); ++z) {
        auto& layer = document_.layers[z];
        for (std::size_t y = 0; y < layer.size(); ++y) {
            auto& row = layer[y];
            for (std::size_t x = 0; x < row.size(); ++x) {
                char& character = row[x];
                const auto tile = charToTileType(character);
                if (!tile || !tileTypeIsWall(*tile)) continue;
                ++walls;
                const bool cliff = tileTypeIsCliffWall(*tile);
                const bool hedge = tileTypeIsHedgeWall(*tile);
                const bool sandstone = tileTypeIsSandstoneWall(*tile);
                const bool basalt = tileTypeIsBasaltWall(*tile);
                const bool ruin = tileTypeIsMossyRuinWall(*tile);
                const bool palisade = tileTypeIsLogPalisadeWall(*tile);
                const bool adobe = tileTypeIsAdobeWall(*tile);
                const bool slate = tileTypeIsStackedSlateWall(*tile);
                const bool ice = tileTypeIsIceBlockWall(*tile);
                const bool snow = tileTypeIsPackedSnowWall(*tile);
                // Each wall family keeps to its own versions.
                const uint32_t variant = cliff ? chooseCliff(random)
                    : hedge                    ? chooseHedge(random)
                    : sandstone                ? chooseSandstone(random)
                    : basalt                   ? chooseBasalt(random)
                    : ruin                     ? chooseRuin(random)
                    : palisade                 ? choosePalisade(random)
                    : adobe                    ? chooseAdobe(random)
                    : slate                    ? chooseStackedSlate(random)
                    : ice                      ? chooseIceBlock(random)
                    : snow                     ? choosePackedSnow(random)
                                               : choose(random);
                const TileType replacement = cliff
                    ? (variant == 0 ? TileType::CliffWall : TileType::CliffWall02)
                    : hedge ? static_cast<TileType>(static_cast<uint32_t>(TileType::HedgeWall) + variant)
                    : sandstone
                    ? static_cast<TileType>(static_cast<uint32_t>(TileType::SandstoneWall) + variant)
                    : basalt
                    ? static_cast<TileType>(static_cast<uint32_t>(TileType::BasaltWall) + variant)
                    : ruin
                    ? static_cast<TileType>(static_cast<uint32_t>(TileType::MossyRuinWall) + variant)
                    : palisade
                    ? static_cast<TileType>(static_cast<uint32_t>(TileType::LogPalisadeWall) + variant)
                    : adobe
                    ? static_cast<TileType>(static_cast<uint32_t>(TileType::AdobeWall) + variant)
                    : slate
                    ? static_cast<TileType>(static_cast<uint32_t>(TileType::StackedSlateWall) + variant)
                    : ice
                    ? static_cast<TileType>(static_cast<uint32_t>(TileType::IceBlockWall) + variant)
                    : snow
                    ? static_cast<TileType>(static_cast<uint32_t>(TileType::PackedSnowWall) + variant)
                    : variant == 0 ? TileType::Wall
                        : static_cast<TileType>(static_cast<uint32_t>(TileType::WallStone02) + variant - 1);
                const char replacementCharacter = tileTypeToChar(replacement);
                const GridPosition3 cell { static_cast<int>(x), static_cast<int>(y), static_cast<int>(z) };
                const uint32_t rotation = chooseRotation(random);
                changed += character != replacementCharacter || tileRotationQuarterTurns(cell) != rotation;
                character = replacementCharacter;
                setTileRotation(cell, rotation);
            }
        }
    }
    if (changed == 0) {
        document_.status = walls == 0 ? "No walls to randomize."
            : "Wall choices are unchanged.";
        return false;
    }
    pendingMove_.reset();
    document_.status = "Randomized " + std::to_string(walls) +
        " walls (" + std::to_string(changed) + " changed).";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::randomizeFences(std::optional<uint32_t> seed)
{
    endStroke();
    auto before = captureBeforeDocumentChange();
    std::mt19937 random(seed ? *seed : std::random_device {}());
    std::uniform_int_distribution<uint32_t> choose(0, TileDecorations::variantCount - 1);
    std::size_t fences = 0;
    std::size_t changed = 0;
    for (auto& decoration : document_.decorations) {
        const bool post = TileDecorations::isFencePost(decoration.model);
        if (!post && !TileDecorations::isFenceSlats(decoration.model)) continue;
        ++fences;
        // Each piece keeps its own fence; only its variation changes.
        const auto style = TileDecorations::brushForModel(decoration.model)->style;
        const auto variant = static_cast<uint8_t>(choose(random));
        const std::string replacement(post ? TileDecorations::postModel(style, variant)
            : TileDecorations::modelName({ .style = style, .variant = variant }));
        changed += decoration.model != replacement;
        decoration.model = replacement;
    }
    if (changed == 0) {
        document_.status = fences == 0 ? "No fences to randomize." : "Fence choices are unchanged.";
        return false;
    }
    document_.status = "Randomized " + std::to_string(fences) + " fence meshes (" +
        std::to_string(changed) + " changed).";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::beginStroke()
{
    if (strokeBefore_) {
        return false;
    }
    strokeBefore_ = captureDocumentSnapshot();
    strokeChanges_ = 0;
    return true;
}

bool PuzzleEditor::endStroke()
{
    if (!strokeBefore_) {
        return false;
    }
    DocumentVersion before = std::move(*strokeBefore_);
    strokeBefore_.reset();
    const std::size_t changes = std::exchange(strokeChanges_, 0);
    if (changes == 0) {
        return false;
    }
    if (changes > 1) {
        document_.status = "Edited " + std::to_string(changes) +
            " cells in one stroke.";
    }
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::strokeActive() const
{
    return strokeBefore_.has_value();
}

const std::optional<PuzzleEditor::MoveObject>& PuzzleEditor::pendingMove() const
{
    return pendingMove_;
}

bool PuzzleEditor::beginMove(GridPosition3 source)
{
    if (tileTypeIsFence(selectedTile())) {
        // Match the highlighted edge even when its owner is on the far side.
        const auto fence = fenceToErase(source);
        if (!fence) {
            pendingMove_.reset();
            document_.status = "Select a fence on this edge to move.";
            return false;
        }
        pendingMove_ = MoveObject { .source = fence->cell, .tile = fence->tile };
        document_.status = "Fence selected. Hold Move Tile and click its destination.";
        return true;
    }
    const auto selector = std::ranges::find(
        document_.selectors, source, &Puzzle::PuzzleSelector::cell);
    if (selector != document_.selectors.end()) {
        document_.selectedSelector = static_cast<std::size_t>(
            std::distance(document_.selectors.begin(), selector));
        pendingMove_ = MoveObject {
            .kind = MoveObject::Kind::PuzzleSelector,
            .source = source,
            .selectorId = selector->id,
        };
        document_.status =
            "Object selected. Hold Move Tile and click its destination.";
        return true;
    }

    const TileType tile = pickableTileAt(source);
    if (tile == TileType::Air) {
        pendingMove_.reset();
        document_.status = "Select an occupied object to move.";
        return false;
    }
    pendingMove_ = MoveObject {
        .kind = MoveObject::Kind::Tile,
        .source = source,
        .tile = tile,
    };
    document_.status =
        "Object selected. Hold Move Tile and click its destination.";
    return true;
}

void PuzzleEditor::cancelMove()
{
    if (pendingMove_) {
        document_.status = "Cancelled object move.";
    }
    pendingMove_.reset();
}

bool PuzzleEditor::moveObject(GridPosition3 destination)
{
    const std::optional<MoveObject> move = pendingMove_;
    pendingMove_.reset();
    if (!move) {
        document_.status = "Select an occupied object to move first.";
        return false;
    }
    if (move->source == destination) {
        document_.status = "Move destination must differ from the source.";
        return false;
    }

    const auto tileAt = [&](GridPosition3 cell) {
        if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
            cell.x >= static_cast<int>(documentWidth()) ||
            cell.y >= static_cast<int>(documentHeight()) ||
            cell.z >= static_cast<int>(documentDepth())) {
            return TileType::Air;
        }
        return charToTileType(
            document_.layers[static_cast<std::size_t>(cell.z)]
                [static_cast<std::size_t>(cell.y)]
                [static_cast<std::size_t>(cell.x)]).value_or(TileType::Air);
    };
    const auto selectorAt = [&](GridPosition3 cell) {
        return std::ranges::find(
            document_.selectors, cell, &Puzzle::PuzzleSelector::cell);
    };

    if (move->kind == MoveObject::Kind::PuzzleSelector) {
        const auto selector = std::ranges::find(
            document_.selectors,
            move->selectorId,
            &Puzzle::PuzzleSelector::id);
        if (selector == document_.selectors.end()) {
            document_.status = "The selected object no longer exists.";
            return false;
        }
        if (destination.x < 0 || destination.y < 0 || destination.z < 0 ||
            destination.x >= static_cast<int>(documentWidth()) ||
            destination.y >= static_cast<int>(documentHeight()) ||
            destination.z >= static_cast<int>(documentDepth())) {
            document_.status = "The object must stay on the board.";
            return false;
        }
        if (tileAt(destination) != TileType::Air ||
            selectorAt(destination) != document_.selectors.end()) {
            document_.status = "Move destination must be empty.";
            return false;
        }

        auto before = captureBeforeDocumentChange();
        selector->cell = destination;
        document_.selectedSelector = static_cast<std::size_t>(
            std::distance(document_.selectors.begin(), selector));
        document_.status = "Moved object.";
        recordDocumentChange(std::move(before));
        return true;
    }

    if (move->tile == TileType::Air) {
        document_.status = "The selected object no longer exists.";
        return false;
    }
    if (!canPlaceWaterTile(destination, move->tile)) {
        document_.status = move->tile == TileType::LilyPad
            ? "Lily pads must be placed in an empty cell directly above water."
            : "Water streams must be placed on existing water.";
        return false;
    }
    // Units and mirrors may move onto plates; minecart gates onto rails.
    const bool ontoPlate = tileTypeCanCoverSurface(move->tile, tileAt(destination));
    const bool ontoWater = tileTypeIsWaterStream(move->tile) &&
        tileTypeIsWater(tileAt(destination));
    const bool movingFence = tileTypeIsFence(move->tile);
    if (!movingFence && ((tileAt(destination) != TileType::Air && !ontoPlate && !ontoWater) ||
        selectorAt(destination) != document_.selectors.end())) {
        document_.status = move->tile == TileType::MinecartGate
            ? "Move destination must be empty or an unoccupied rail."
            : tileTypeCanStandOnPlate(move->tile)
            ? "Move destination must be empty or an unoccupied plate."
            : "Move destination must be empty.";
        return false;
    }

    DocumentVersion before = captureDocumentSnapshot();
    // The erase and the placement are one command: record neither
    // separately, and leave the history untouched if the placement fails.
    historySuppressed_ = true;
    const bool removed = movingFence
        ? std::erase(document_.fences, Puzzle::Fence { move->source, move->tile }) != 0
        : setCell(move->source, tileTypeIsWaterStream(move->tile) ? TileType::Water : TileType::Air);
    const bool placed = removed && (setCell(destination, move->tile) ||
        (tileTypeIsWaterStream(move->tile) && tileAt(destination) == move->tile));
    historySuppressed_ = false;
    if (!placed) {
        applyDocumentSnapshot(before);
        document_.status = "Tile cannot be moved to that destination.";
        return false;
    }
    if (movingFence) {
        document_.status = "Moved fence.";
        recordDocumentChange(std::move(before));
        return true;
    }

    // Placing beyond the left/top edge prepends columns/rows. All metadata
    // must use the placed cell in the expanded document; source lookups still
    // use the original coordinates in the before snapshot.
    const GridPosition prepend {
        std::max(-destination.x, 0), std::max(-destination.y, 0),
    };
    destination.x += prepend.x;
    destination.y += prepend.y;

    // setCell keeps gate metadata valid at every intermediate point. Restore
    // the authored relationships after the two-cell transaction completes.
    restoreRecordAfterMove(
        document_.lecterns, before.lecterns, tileTypeIsLectern(move->tile),
        move->source, destination);
    const auto rotation = std::ranges::find(before.tileRotations, move->source,
        &Puzzle::TileRotation::cell);
    setTileRotation(destination,
        rotation == before.tileRotations.end() ? 0U : rotation->quarterTurns);
    if (tileTypeHasSplatTop(move->tile)) {
        // Placing it above gave the cell the brush's rock; a moved tile keeps its own.
        std::erase_if(document_.groundPaint, [&](const Puzzle::GroundPaint& paint) {
            return paint.cell == destination;
        });
        const auto paint = std::ranges::find(before.groundPaint, move->source, &Puzzle::GroundPaint::cell);
        if (paint != before.groundPaint.end()) {
            document_.groundPaint.push_back({ .cell = destination, .splat = paint->splat, .rock = paint->rock });
        }
    }
    restoreRecordAfterMove(
        document_.gates,
        before.gates,
        tileTypeIsGate(move->tile),
        move->source,
        destination, prepend);
    restoreRecordAfterMove(
        document_.rotators,
        before.rotators,
        tileTypeIsRotator(move->tile),
        move->source,
        destination, prepend);
    restoreRecordAfterMove(document_.pistons, before.pistons, tileTypeIsPiston(move->tile),
        move->source, destination, prepend);
    restoreRecordAfterMove(
        document_.lockPlates,
        before.lockPlates,
        tileTypeIsLockPlate(move->tile),
        move->source,
        destination, prepend);
    restoreRecordAfterMove(
        document_.elevators,
        before.elevators,
        tileTypeIsElevator(move->tile),
        move->source,
        destination, prepend);
    restoreRecordAfterMove(
        document_.minecarts,
        before.minecarts,
        tileTypeIsMinecart(move->tile),
        move->source,
        destination, prepend);
    if (tileTypeIsMinecart(move->tile)) {
        const auto cart = std::ranges::find(
            document_.minecarts, destination, &Puzzle::Minecart::cell);
        const uint8_t mask = railConnectionMask(
            documentPlateAt(destination).value_or(TileType::Air));
        if (cart != document_.minecarts.end() &&
            (mask & static_cast<uint8_t>(1U << cart->initialDirection)) == 0) {
            for (uint8_t direction = 0; direction < 4; ++direction) {
                if ((mask & static_cast<uint8_t>(1U << direction)) != 0) {
                    cart->initialDirection = direction;
                    break;
                }
            }
        }
    }
    // Keep both the source's color and the devices it actually drove.
    if (tileTypeIsSignalSource(move->tile)) {
        const auto oldColor = std::ranges::find(
            before.linkColors, move->source, &Puzzle::LinkColor::cell);
        const auto newColor = std::ranges::find(
            document_.linkColors, destination, &Puzzle::LinkColor::cell);
        if (oldColor != before.linkColors.end() &&
            newColor != document_.linkColors.end()) {
            newColor->color = oldColor->color;
        }
        if (explicitLinkEditing_) {
            std::set<std::array<int, 3>> drivenDevices;
            forEachLinkedDevice(before, [&](const auto& device) {
                if (std::ranges::find(device.pressurePlates, move->source) != device.pressurePlates.end()) {
                    drivenDevices.insert(cellOrder({
                        device.cell.x + prepend.x, device.cell.y + prepend.y, device.cell.z,
                    }));
                }
            });
            forEachLinkedDevice(document_, [&](auto& device) {
                if (drivenDevices.contains(cellOrder(device.cell))) {
                    device.pressurePlates.push_back(destination);
                    std::ranges::sort(device.pressurePlates, {}, cellOrder);
                }
            });
        }
    }
    restoreRecordAfterMove(document_.portals, before.portals, tileTypeIsPortal(move->tile),
        move->source, destination);
    if (tileTypeIsMovableObject(move->tile)) {
        const auto oldLink = std::ranges::find(
            before.objectLinks, move->source, &Puzzle::ObjectLink::cell);
        if (oldLink != before.objectLinks.end()) {
            auto movedLink = *oldLink;
            movedLink.cell = destination;
            document_.objectLinks.push_back(movedLink);
            std::ranges::sort(
                document_.objectLinks, {}, [](const auto& link) {
                    return std::array {
                        link.cell.z, link.cell.y, link.cell.x,
                    };
                });
        }
    }

    document_.status = "Moved object.";
    recordDocumentChange(std::move(before));
    return true;
}

GridPosition3 PuzzleEditor::resolveMoveTarget(GridPosition3 pickedCell) const
{
    if (pendingMove_) {
        return resolveEditTarget(pickedCell, false, false);
    }
    if (document_.layerLocked) {
        pickedCell.z = document_.activeLayer;
        return pickedCell;
    }
    if (std::ranges::find(
            document_.selectors,
            pickedCell,
            &Puzzle::PuzzleSelector::cell) != document_.selectors.end()) {
        return pickedCell;
    }
    return resolveEditTarget(pickedCell, true, false);
}

GridPosition3 PuzzleEditor::resolveEditTarget(
    GridPosition3 pickedCell,
    bool deleting,
    bool replaceLayer) const
{
    if (document_.layerLocked) {
        pickedCell.z = document_.activeLayer;
        return pickedCell;
    }

    auto topmostOccupiedLayer = [&]() -> std::optional<int> {
        for (int z = static_cast<int>(document_.layers.size()) - 1;
             z >= 0;
             --z) {
            if (pickedCell.y < 0 || pickedCell.x < 0 ||
                pickedCell.y >= static_cast<int>(
                    document_.layers[static_cast<size_t>(z)].size()) ||
                pickedCell.x >= static_cast<int>(
                    document_.layers[static_cast<size_t>(z)]
                        [static_cast<size_t>(pickedCell.y)].size())) {
                continue;
            }
            if (charToTileType(
                    document_.layers[static_cast<size_t>(z)]
                        [static_cast<size_t>(pickedCell.y)]
                        [static_cast<size_t>(pickedCell.x)])
                    .value_or(TileType::Air) != TileType::Air) {
                return z;
            }
        }
        return std::nullopt;
    };

    if (deleting) {
        auto occupied = topmostOccupiedLayer();
        for (const auto& fence : fences()) {
            if (occupied && fence.cell.z <= *occupied) continue;
            const GridPosition3 cell { pickedCell.x, pickedCell.y, fence.cell.z };
            if (fence.cell == cell || (tileTypeIsFence(selectedTile()) &&
                    fence.edgeKey() == Puzzle::Fence { cell, selectedTile() }.edgeKey())) {
                occupied = fence.cell.z;
            }
        }
        pickedCell.z = occupied.value_or(pickedCell.z);
        return pickedCell;
    }
    const TileType placementTile = pendingMove_
        ? pendingMove_->kind == MoveObject::Kind::Tile ? pendingMove_->tile : TileType::Air
        : document_.tool == Tool::Tiles ? document_.selectedTile : TileType::Air;
    if (tileTypeIsFence(placementTile)) {
        // Fences share the walker's layer, even over a plate or starting unit.
        if (!replaceLayer) pickedCell.z = topmostOccupiedLayer().value_or(pickedCell.z);
        if (tileTypeSupportsEntity(authoredTileAt(pickedCell))) ++pickedCell.z;
        return pickedCell;
    }
    if (placementTile == TileType::LilyPad || tileTypeIsWaterStream(placementTile)) {
        // A water brush follows the surface that was actually picked, never
        // the normal "add another block" height. A pad is the only occupied
        // pick through which the water directly below remains editable.
        const auto authoredTileAt = [&](GridPosition3 cell) {
            if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
                cell.x >= static_cast<int>(documentWidth()) ||
                cell.y >= static_cast<int>(documentHeight()) ||
                cell.z >= static_cast<int>(documentDepth())) {
                return TileType::Air;
            }
            return charToTileType(document_.layers[static_cast<std::size_t>(cell.z)]
                [static_cast<std::size_t>(cell.y)][static_cast<std::size_t>(cell.x)])
                .value_or(TileType::Air);
        };
        std::optional<int> surface;
        if (documentHasWater(pickedCell)) {
            surface = pickedCell.z;
        } else if ((authoredTileAt(pickedCell) == TileType::Air ||
                       authoredTileAt(pickedCell) == TileType::LilyPad) &&
            documentHasWater({ pickedCell.x, pickedCell.y, pickedCell.z - 1 })) {
            surface = pickedCell.z - 1;
        } else if (authoredTileAt(pickedCell) == TileType::Air && document_.waterLayer) {
            const int water = static_cast<int>(*document_.waterLayer);
            const auto occupied = topmostOccupiedLayer();
            // Empty implicit-water columns sometimes arrive as a plane pick.
            // Do not project the brush through a wall or another unit.
            if ((!occupied || *occupied <= water) &&
                documentHasWater({ pickedCell.x, pickedCell.y, water })) {
                surface = water;
            }
        }
        if (surface) {
            pickedCell.z = *surface + (placementTile == TileType::LilyPad ? 1 : 0);
        }
        return pickedCell;
    }
    if (replaceLayer) {
        return pickedCell;
    }

    const bool outsideDocument =
        pickedCell.x < 0 || pickedCell.y < 0 ||
        pickedCell.x >= static_cast<int>(documentWidth()) ||
        pickedCell.y >= static_cast<int>(documentHeight());
    if (outsideDocument) {
        pickedCell.z = 0;
        return pickedCell;
    }

    const std::optional<int> occupied = topmostOccupiedLayer();
    if (occupied) {
        const GridPosition3 top { pickedCell.x, pickedCell.y, *occupied };
        const auto tile = authoredTileAt(top);
        if ((tileTypeIsElevator(placementTile) && (tileTypeIsElevator(tile) ||
                tileTypeCanCoverSurface(tile, placementTile))) ||
            (tileTypeIsElevator(tile) && tileTypeCanCoverSurface(placementTile, tile))) {
            return top;
        }
    }
    pickedCell.z = occupied ? *occupied + 1 : 0;
    if (document_.tool == Tool::TileDecorations &&
        TileDecorations::isUnderwater(document_.tileDecorationBrush.style)) {
        // Pieces for the bottom of water sink through it to the bed.
        while (documentHasWater({ pickedCell.x, pickedCell.y, pickedCell.z - 1 }))
            --pickedCell.z;
    }
    return pickedCell;
}

GridPosition3 PuzzleEditor::resolveSelectorTarget(
    GridPosition3 pickedCell) const
{
    if (document_.layerLocked) {
        pickedCell.z = document_.activeLayer;
        return pickedCell;
    }

    const auto selector = std::ranges::find_if(
        document_.selectors,
        [&](const Puzzle::PuzzleSelector& candidate) {
            return candidate.cell.x == pickedCell.x &&
                candidate.cell.y == pickedCell.y;
        });
    if (selector != document_.selectors.end()) {
        return selector->cell;
    }

    for (int z = static_cast<int>(document_.layers.size()) - 1;
         z >= 0;
         --z) {
        if (pickedCell.x < 0 || pickedCell.y < 0 ||
            pickedCell.y >= static_cast<int>(
                document_.layers[static_cast<std::size_t>(z)].size()) ||
            pickedCell.x >= static_cast<int>(
                document_.layers[static_cast<std::size_t>(z)]
                    [static_cast<std::size_t>(pickedCell.y)].size())) {
            continue;
        }
        const TileType tile = charToTileType(
            document_.layers[static_cast<std::size_t>(z)]
                [static_cast<std::size_t>(pickedCell.y)]
                [static_cast<std::size_t>(pickedCell.x)])
                                  .value_or(TileType::Air);
        if (tile != TileType::Air) {
            pickedCell.z = z + 1;
            return pickedCell;
        }
    }
    pickedCell.z = 0;
    return pickedCell;
}

bool PuzzleEditor::setCell(GridPosition3 position, TileType tile)
{
    uint32_t rotation = 0;
    if (position.x >= 0 && position.y >= 0 && position.z >= 0 &&
        position.x < static_cast<int>(documentWidth()) &&
        position.y < static_cast<int>(documentHeight()) &&
        position.z < static_cast<int>(documentDepth()) &&
        charToTileType(document_.layers[static_cast<std::size_t>(position.z)]
            [static_cast<std::size_t>(position.y)][static_cast<std::size_t>(position.x)]) == tile) {
        rotation = tileRotationQuarterTurns(position);
    }
    return setCellWithRotation(position, tile, rotation);
}

std::vector<TileType> PuzzleEditor::tileVariants(TileType tile) const
{
    const FrameArray<TileType> choices = tileVariants(tile, nullptr);
    return { choices.begin(), choices.end() };
}

FrameArray<TileType> PuzzleEditor::tileVariants(TileType tile, FrameArena* arena) const
{
    FrameArray<TileType> choices;
    if (arena) choices = FrameArray<TileType>(*arena, tileTypeCount);
    const auto add = [&](std::span<const TileType> tiles) {
        for (const TileType choice : tiles) (void)choices.push_back(choice);
    };
    if (tileTypeIsBeamEmitter(tile)) {
        for (const auto& group : editorTilePalette::groups) {
            if (!tileTypeIsBeamEmitter(group.tiles.front())) continue;
            add(group.variants());
        }
    } else if (tileTypeIsPlayerStart(tile)) {
        if (!editingOverworld()) {
            for (const auto& hero : characterRoster) {
                if (hero.startTile != TileType::Player) choices.push_back(hero.startTile);
            }
        }
    } else if (tileTypeIsWater(tile)) {
        add(std::array { TileType::Water, TileType::StreamUp, TileType::StreamRight,
            TileType::StreamDown, TileType::StreamLeft });
    } else if (tileTypeIsCrystal(tile)) {
        add(std::array { TileType::Crystal, TileType::SkippingCrystal });
    } else if (tile == TileType::Rock || tile == TileType::RoundRock) {
        add(std::array { TileType::Rock, TileType::RoundRock });
    } else if (tileTypeIsPowerup(tile)) {
        for (const auto& powerup : powerupDefinitions) choices.push_back(powerup.tile);
    } else if (const auto* group = editorTilePalette::groupFor(tile)) {
        add(group->variants());
    }
    return choices;
}

bool PuzzleEditor::setTileVariant(GridPosition3 cell, TileType current, TileType replacement)
{
    if (current == replacement || !containsRegion(cell, cell)) return false;
    const auto choices = tileVariants(current);
    if (std::ranges::find(choices, replacement) == choices.end()) return false;

    // Edit the precise record being inspected. Repainting would re-stack the
    // occupant, reset rotations, or change the active layer and link color.
    if (tileTypeIsFence(current)) {
        const Puzzle::Fence edge { cell, replacement };
        const auto fence = std::ranges::find(document_.fences, Puzzle::Fence { cell, current });
        if (fence == document_.fences.end() ||
            std::ranges::binary_search(document_.fences, edge.edgeKey(), {}, &Puzzle::Fence::edgeKey))
            return false;
        auto before = captureBeforeDocumentChange();
        *fence = edge;
        std::ranges::sort(document_.fences, {}, &Puzzle::Fence::edgeKey);
        recordDocumentChange(std::move(before));
        return true;
    }

    const auto top = authoredTileAt(cell);
    const bool implicitWater = current == TileType::Water && top == TileType::Air && documentHasWater(cell);
    const auto plate = std::ranges::find(document_.plates, cell, &Puzzle::Plate::cell);
    if (current != top && !implicitWater &&
        (plate == document_.plates.end() || plate->tile != current ||
            !tileTypeCanCoverSurface(top, replacement)))
        return false;
    if (const auto error = tilePlacementError(cell, replacement); !error.empty()) {
        document_.status = error;
        return false;
    }

    auto before = captureBeforeDocumentChange();
    if (current == top || implicitWater) {
        document_.layers[cell.z][cell.y][cell.x] = tileTypeToChar(replacement);
    } else {
        plate->tile = replacement;
        if (tileTypeIsMinecart(top)) {
            // Rotating a stop also turns its cart onto the new track axis.
            const auto cart = std::ranges::find(document_.minecarts, cell, &Puzzle::Minecart::cell);
            if (cart != document_.minecarts.end())
                cart->initialDirection = static_cast<uint8_t>((cart->initialDirection + 1) % 4);
        }
    }
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::setAuthoredTileRotation(GridPosition3 cell, uint32_t quarterTurns)
{
    const auto tile = authoredTileAt(cell);
    if (tile == TileType::Air || rotateTileType(tile, 1) != tile ||
        quarterTurns > 3 || quarterTurns == tileRotationQuarterTurns(cell))
        return false;
    auto before = captureBeforeDocumentChange();
    setTileRotation(cell, quarterTurns);
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::documentHasWater(GridPosition3 position) const
{
    if (position.x < 0 || position.y < 0 || position.z < 0 ||
        position.x >= static_cast<int>(documentWidth()) ||
        position.y >= static_cast<int>(documentHeight()) ||
        position.z >= static_cast<int>(documentDepth())) {
        return false;
    }
    const TileType authored = charToTileType(
        document_.layers[static_cast<std::size_t>(position.z)]
            [static_cast<std::size_t>(position.y)][static_cast<std::size_t>(position.x)])
        .value_or(TileType::Air);
    return tileTypeIsWater(authored) ||
        (authored == TileType::Air && document_.waterLayer &&
            static_cast<uint32_t>(position.z) == *document_.waterLayer);
}

bool PuzzleEditor::canPlaceWaterTile(GridPosition3 position, TileType tile) const
{
    if (tileTypeIsWaterStream(tile)) {
        return documentHasWater(position);
    }
    if (tile != TileType::LilyPad) {
        return true;
    }
    if (position.z <= 0 || documentHasWater(position) ||
        !documentHasWater({ position.x, position.y, position.z - 1 })) {
        return false;
    }
    // A pad can create the layer immediately above the document's water.
    if (position.z >= static_cast<int>(documentDepth())) {
        return true;
    }
    const TileType current = charToTileType(
        document_.layers[static_cast<std::size_t>(position.z)]
            [static_cast<std::size_t>(position.y)][static_cast<std::size_t>(position.x)])
        .value_or(TileType::Air);
    return current == TileType::Air || current == TileType::LilyPad;
}

std::string_view PuzzleEditor::tilePlacementError(GridPosition3 position, TileType tile) const
{
    if (!canPlaceWaterTile(position, tile)) {
        return tile == TileType::LilyPad
            ? "Lily pads must be placed in an empty cell directly above water."
            : "Water streams must be placed on existing water.";
    }

    const int width = static_cast<int>(documentWidth());
    const int height = static_cast<int>(documentHeight());
    if (editingOverworld()) {
        if (tile == TileType::End) return "End tiles are not allowed in overworld screens.";
        if (position.x < 0 || position.y < 0 || position.x >= width || position.y >= height) {
            return "Overworld screen dimensions are fixed by layout.json.";
        }
    }
    if (tile == TileType::Ladder) {
        constexpr std::array<GridPosition, 4> offsets {{ { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } }};
        const auto depth = static_cast<int>(documentDepth());
        const bool adjacentGround = std::ranges::any_of(offsets, [&](GridPosition offset) {
            const auto x = static_cast<int64_t>(position.x) + offset.x;
            const auto y = static_cast<int64_t>(position.y) + offset.y;
            if (position.z < 0 || position.z >= depth) return false;
            if (x >= 0 && x < width && y >= 0 && y < height) {
                const char authored = document_.layers[static_cast<std::size_t>(position.z)]
                    [static_cast<std::size_t>(y)][static_cast<std::size_t>(x)];
                return tileTypeIsGround(charToTileType(authored).value_or(TileType::Air));
            }
            // The paint path considers ground on the base layer within its expanded bounds.
            return position.z == 0 && x >= std::min(0, position.x) && x <= std::max(width - 1, position.x) &&
                y >= std::min(0, position.y) && y <= std::max(height - 1, position.y);
        });
        if (!adjacentGround) return "Ladders must be next to ground on the same layer.";
    }
    if (tileTypeIsMinecart(tile) && !tileTypeIsRailStop(documentPlateAt(position).value_or(TileType::Air))) {
        return "Minecarts must be painted on top of a Rail Stop.";
    }
    return {};
}

bool PuzzleEditor::setCellWithRotation(GridPosition3 position, TileType tile, uint32_t quarterTurns)
{
    if (editingOverworld() && tileTypeIsPlayerStart(tile)) {
        tile = TileType::Player;
    } else if (!editingOverworld() && tile == TileType::Player) {
        tile = TileType::Rogue;
    }
    quarterTurns = tile == TileType::Air || rotateTileType(tile, 1) != tile
        ? 0U : quarterTurns % 4;
    if (document_.layers.empty() || position.z < 0) {
        return false;
    }
    if (const auto error = tilePlacementError(position, tile); !error.empty()) {
        document_.status = error;
        return false;
    }
    const int oldHeight = static_cast<int>(documentHeight());
    const int oldWidth = static_cast<int>(documentWidth());
    const int prependColumns = std::max(-position.x, 0);
    const int prependRows = std::max(-position.y, 0);
    const int appendColumns = std::max(position.x - oldWidth + 1, 0);
    const int appendRows = std::max(position.y - oldHeight + 1, 0);
    const bool expandsDocument =
        prependColumns > 0 || prependRows > 0 ||
        appendColumns > 0 || appendRows > 0;
    if (tile == TileType::Air && expandsDocument) {
        return false;
    }
    const int width = oldWidth + prependColumns + appendColumns;
    const int height = oldHeight + prependRows + appendRows;
    GridPosition3 translatedPosition {
        position.x + prependColumns,
        position.y + prependRows,
        position.z,
    };

    if (tile == TileType::Air &&
        translatedPosition.z >= static_cast<int>(document_.layers.size())) {
        return false;
    }
    // The grid tile and any plate recorded beneath it, read from the current
    // document (callers pass coordinates that are valid after expansion).
    const auto paintedCellAt = [&](GridPosition3 cell) {
        const auto covered =
            std::ranges::find(document_.plates, cell, &Puzzle::Plate::cell);
        return PaintedCell {
            .top = charToTileType(
                document_.layers[static_cast<size_t>(cell.z)]
                    [static_cast<size_t>(cell.y)]
                    [static_cast<size_t>(cell.x)]).value_or(TileType::Air),
            .covered = covered != document_.plates.end()
                ? std::optional<TileType>(covered->tile)
                : std::nullopt,
        };
    };
    if (tileTypeIsFence(tile)) {
        const Puzzle::Fence candidate { position, tile };
        if (std::ranges::binary_search(fences(), candidate.edgeKey(), {}, &Puzzle::Fence::edgeKey)) {
            return false;
        }
    } else if (!expandsDocument &&
        translatedPosition.z < static_cast<int>(document_.layers.size())) {
        const PaintedCell current = paintedCellAt(translatedPosition);
        const PaintedCell painted = stackPaint(current, tile);
        const uint32_t rotation = painted.top != tile && painted.top == current.top
            ? tileRotationQuarterTurns(translatedPosition) : quarterTurns;
        const bool sameRock = !tileTypeHasSplatTop(tile) || (document_.selectedGroundRock
            ? groundRockAt(translatedPosition).sameLook(*document_.selectedGroundRock)
            : std::ranges::none_of(document_.groundPaint, [&](const Puzzle::GroundPaint& paint) {
                  return paint.cell == translatedPosition && paint.rock;
              }));
        if (painted == current && sameRock && rotation == tileRotationQuarterTurns(translatedPosition)) {
            // Painting a pressure plate, device or movable object over itself
            // gives it the active link color. This is how an ordinary object
            // first joins a linked group.
            const bool linkable = tileTypeIsSignalSource(tile) ||
                tile == TileType::Gate || tileTypeIsPiston(tile) || tileTypeIsPortal(tile) ||
                tileTypeIsRotator(tile) || tileTypeIsLockPlate(tile) ||
                tileTypeIsMinecart(tile) || tileTypeIsMovableObject(tile);
            const std::optional<Vec3> color = tileTypeIsMovableObject(tile)
                ? objectLinkColorAt(translatedPosition)
                : linkColorAt(translatedPosition);
            if (!explicitLinkEditing_ && linkable &&
                (!color || !sameColor(*color, activeLinkColor_))) {
                return setLinkColor(translatedPosition, activeLinkColor_);
            }
            return false;
        }
    }

    auto before = captureBeforeDocumentChange();
    if (expandsDocument) {
        for (size_t layerIndex = 0;
             layerIndex < document_.layers.size();
             ++layerIndex) {
            std::vector<std::string> expanded(
                static_cast<size_t>(height),
                std::string(
                    static_cast<size_t>(width),
                    tileTypeToChar(TileType::Air)));
            for (size_t y = 0; y < document_.layers[layerIndex].size(); ++y) {
                std::copy(
                    document_.layers[layerIndex][y].begin(),
                    document_.layers[layerIndex][y].end(),
                    expanded[y + static_cast<size_t>(prependRows)].begin() +
                        prependColumns);
            }
            document_.layers[layerIndex] = std::move(expanded);
        }
        document_.requestedWidth = width;
        document_.requestedHeight = height;
        translateRecords(document_, prependColumns, prependRows);
    }

    while (translatedPosition.z >= static_cast<int>(document_.layers.size())) {
        document_.layers.emplace_back(
            static_cast<size_t>(height),
            std::string(static_cast<size_t>(width), tileTypeToChar(TileType::Air)));
    }

    if (tileTypeIsFence(tile)) {
        const Puzzle::Fence fence { translatedPosition, tile };
        const auto at = std::ranges::lower_bound(document_.fences, fence.edgeKey(), {}, &Puzzle::Fence::edgeKey);
        document_.fences.insert(at, fence);
        document_.activeLayer = translatedPosition.z;
        document_.status = "Placed " + std::string(tileTypeDisplayName(tile)) + ".";
        recordDocumentChange(std::move(before));
        return true;
    }
    if (editingOverworld() && tile == TileType::Player) {
        (void)removePlayerTiles(document_.layers, document_.plates, document_.tileRotations);
    }

    const PaintedCell previous = paintedCellAt(translatedPosition);
    const PaintedCell painted = stackPaint(previous, tile);
    const TileType previousPlate =
        previous.plate().value_or(TileType::Air);
    const TileType paintedPlate = painted.plate().value_or(TileType::Air);
    const auto placedLinkColor = [&] {
        return explicitLinkEditing_ ? unusedLinkColor() : activeLinkColor_;
    };
    if (tileTypeIsMovableObject(previous.top) &&
        !tileTypeIsMovableObject(painted.top)) {
        std::erase_if(
            document_.objectLinks,
            [&](const Puzzle::ObjectLink& link) {
                return link.cell == translatedPosition;
            });
    }
    if (tileTypeIsLectern(previous.top) && !tileTypeIsLectern(painted.top)) {
        std::erase_if(document_.lecterns, [&](const Puzzle::Lectern& lectern) {
            return lectern.cell == translatedPosition;
        });
    }
    if (tileTypeIsLectern(painted.top) && !tileTypeIsLectern(previous.top)) {
        document_.lecterns.push_back({ .cell = translatedPosition, .text = {} });
    }
    if (tileTypeIsGate(previous.top) && previous.top != painted.top) {
        std::erase_if(document_.gates, [&](const Puzzle::Gate& gate) {
            return gate.cell == translatedPosition;
        });
    }
    // Swapping a rotator's direction keeps its record, and so its links.
    if (tileTypeIsPiston(previous.top) && !tileTypeIsPiston(painted.top)) {
        std::erase_if(document_.pistons, [&](const Puzzle::Piston& piston) {
            return piston.cell == translatedPosition;
        });
    }
    if (tileTypeIsRotator(previousPlate) && !tileTypeIsRotator(paintedPlate)) {
        std::erase_if(document_.rotators, [&](const Puzzle::Rotator& rotator) {
            return rotator.cell == translatedPosition;
        });
    }
    if (tileTypeIsLockPlate(previousPlate) && !tileTypeIsLockPlate(paintedPlate)) {
        std::erase_if(document_.lockPlates, [&](const Puzzle::LockPlate& lockPlate) {
            return lockPlate.cell == translatedPosition;
        });
    }
    if (tileTypeIsPortal(previousPlate) && !tileTypeIsPortal(paintedPlate)) {
        std::erase_if(document_.portals, [&](const Puzzle::Portal& portal) {
            return portal.cell == translatedPosition;
        });
    }
    if (tileTypeIsPortal(paintedPlate) && !tileTypeIsPortal(previousPlate)) {
        document_.portals.push_back(
            { .cell = translatedPosition, .color = placedLinkColor() });
        std::ranges::sort(document_.portals, {}, [](const auto& portal) {
            return std::array { portal.cell.z, portal.cell.y, portal.cell.x };
        });
    }
    // A pressure plate keeps its link color while it stays; a new one takes
    // the active color.
    if (tileTypeIsSignalSource(previousPlate) &&
        !tileTypeIsSignalSource(paintedPlate)) {
        std::erase_if(document_.linkColors, [&](const Puzzle::LinkColor& plate) {
            return plate.cell == translatedPosition;
        });
        if (explicitLinkEditing_) {
            forEachLinkedDevice(document_, [&](auto& device) {
                std::erase(device.pressurePlates, translatedPosition);
            });
        }
    }
    if (tileTypeIsSignalSource(paintedPlate) &&
        !tileTypeIsSignalSource(previousPlate)) {
        document_.linkColors.push_back({
            .cell = translatedPosition,
            .color = placedLinkColor(),
        });
        sortLinkColors(document_.linkColors);
    }
    if (tileTypeIsGate(painted.top) && previous.top != painted.top) {
        document_.gates.push_back({
            .cell = translatedPosition,
            .color = painted.top == TileType::EnemyGate ? enemyGateColor : placedLinkColor(),
            .enemyGate = painted.top == TileType::EnemyGate,
        });
    }
    if (tileTypeIsRotator(paintedPlate) && !tileTypeIsRotator(previousPlate)) {
        document_.rotators.push_back({
            .cell = translatedPosition,
            .color = placedLinkColor(),
        });
    }
    if (tileTypeIsPiston(painted.top) && !tileTypeIsPiston(previous.top)) {
        document_.pistons.push_back({ .cell = translatedPosition, .color = placedLinkColor() });
    }
    if (tileTypeIsLockPlate(paintedPlate) && !tileTypeIsLockPlate(previousPlate)) {
        document_.lockPlates.push_back({
            .cell = translatedPosition,
            .color = placedLinkColor(),
        });
    }
    if (tileTypeIsElevator(previousPlate) && !tileTypeIsElevator(paintedPlate)) {
        std::erase_if(document_.elevators, [&](const Puzzle::Elevator& elevator) {
            return elevator.cell == translatedPosition;
        });
    }
    if (tileTypeIsElevator(paintedPlate) && !tileTypeIsElevator(previousPlate)) {
        // Prefer a clear stop above. An upper landing can reach down into
        // an open shaft. On a new board, add headroom above the floor.
        const int start = translatedPosition.z;
        const auto clear = [&](int layer) {
            const GridPosition3 stop { translatedPosition.x, translatedPosition.y, layer };
            return layer >= 0 && std::cmp_less(layer, documentDepth()) &&
                authoredTileAt(stop) == TileType::Air && !documentHasWater(stop);
        };
        const int other = !clear(start + 1) && clear(start - 1) ? start - 1 : start + 1;
        if (std::cmp_greater_equal(other, documentDepth()) && !historySuppressed_) {
            document_.layers.emplace_back(static_cast<std::size_t>(height),
                std::string(static_cast<std::size_t>(width), tileTypeToChar(TileType::Air)));
        }
        document_.elevators.push_back({
            .cell = translatedPosition,
            .levels = { start, other },
        });
    }
    if (tileTypeIsMinecart(previous.top) &&
        !tileTypeIsMinecart(painted.top)) {
        std::erase_if(document_.minecarts, [&](const Puzzle::Minecart& minecart) {
            return minecart.cell == translatedPosition;
        });
    }
    if (tileTypeIsMinecart(painted.top) &&
        !tileTypeIsMinecart(previous.top)) {
        const uint8_t mask = railConnectionMask(paintedPlate);
        uint8_t direction = 0;
        while (direction < 4 &&
            (mask & static_cast<uint8_t>(1U << direction)) == 0) {
            ++direction;
        }
        document_.minecarts.push_back({
            .cell = translatedPosition,
            .color = placedLinkColor(),
            .initialDirection = direction < 4 ? direction : uint8_t { 0 },
        });
    } else if (tileTypeIsMinecart(painted.top)) {
        const auto found = std::ranges::find(
            document_.minecarts, translatedPosition, &Puzzle::Minecart::cell);
        if (found != document_.minecarts.end() &&
            (railConnectionMask(paintedPlate) &
                static_cast<uint8_t>(1U << found->initialDirection)) == 0) {
            for (uint8_t direction = 0; direction < 4; ++direction) {
                if ((railConnectionMask(paintedPlate) &
                        static_cast<uint8_t>(1U << direction)) != 0) {
                    found->initialDirection = direction;
                    break;
                }
            }
        }
    }
    std::erase_if(document_.plates, [&](const Puzzle::Plate& plate) {
        return plate.cell == translatedPosition;
    });
    if (painted.covered) {
        document_.plates.push_back({
            .cell = translatedPosition,
            .tile = *painted.covered,
        });
    }

    if (!tileTypeHasSplatTop(tile)) {
        std::erase_if(document_.groundPaint, [&](const Puzzle::GroundPaint& paint) {
            return paint.cell == translatedPosition;
        });
    } else {
        assignGroundRock(document_, translatedPosition, document_.selectedGroundRock);
    }
    document_.layers[static_cast<size_t>(translatedPosition.z)]
        [static_cast<size_t>(translatedPosition.y)]
        [static_cast<size_t>(translatedPosition.x)] =
        tileTypeToChar(painted.top);
    if (painted.top == tile || painted.top != previous.top) {
        setTileRotation(translatedPosition, quarterTurns);
    }
    document_.activeLayer = translatedPosition.z;
    if (expandsDocument) {
        document_.status =
            "Expanded board to " + std::to_string(width) + " x " +
            std::to_string(height) + " and painted layer " +
            std::to_string(translatedPosition.z + 1) + ".";
    } else {
        document_.status = tile == TileType::Air
            ? (previous.covered
                    ? "Lifted the tile off its plate on layer " +
                        std::to_string(translatedPosition.z + 1) + "."
                    : "Deleted tile from layer " +
                        std::to_string(translatedPosition.z + 1) + ".")
            : (painted.covered
                    ? "Painted layer " +
                        std::to_string(translatedPosition.z + 1) +
                        " with a tile standing on a plate."
                    : "Painted layer " +
                        std::to_string(translatedPosition.z + 1) + ".");
    }
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::placeDecoration(GridPosition3 surfaceCell)
{
    if (!placingDecoration()) {
        document_.status = "Select a decoration to place first.";
        return false;
    }
    if (document_.layerLocked) {
        surfaceCell.z = document_.activeLayer;
    }
    if (surfaceCell.x < 0 || surfaceCell.y < 0 || surfaceCell.z < 0 ||
        surfaceCell.x >= static_cast<int>(documentWidth()) ||
        surfaceCell.y >= static_cast<int>(documentHeight())) {
        document_.status = "Decorations must be placed over the board.";
        return false;
    }

    const auto additions = decorationPlacementPreviews(surfaceCell);
    if (additions.empty()) {
        if (document_.tool == Tool::TileDecorations &&
            document_.tileDecorationBrush.style == TileDecorations::Style::Fence) {
            document_.status = "Fence needs an exposed stone or cliff wall edge; "
                "existing sections are already filled.";
        }
        return false;
    }
    auto before = captureBeforeDocumentChange();
    document_.decorations.insert(document_.decorations.end(), additions.begin(), additions.end());
    document_.status = "Placed decoration " +
        additions.front().model + ".";
    recordDocumentChange(std::move(before));
    if (document_.tool == Tool::TileDecorations &&
        document_.tileDecorationBrush.randomVariation) {
        // Each of the other variants is equally likely. Never immediately
        // repeat the one just placed, and only roll after a successful edit.
        std::uniform_int_distribution<uint32_t> step(
            1, TileDecorations::variantCount - 1);
        auto& variant = document_.tileDecorationBrush.variant;
        variant = static_cast<uint8_t>(
            (variant + step(tileDecorationRandom_)) % TileDecorations::variantCount);
    }
    return true;
}

void PuzzleEditor::cancelDecorationPlacement(bool keepMeshChoice)
{
    if (document_.tool == Tool::TileDecorations) {
        document_.tileDecorationPlacementEnabled = false;
    } else {
        document_.meshDecorationPlacementEnabled = false;
        if (!keepMeshChoice) document_.selectedDecorationModel.clear();
    }
    document_.status = "Cancelled decoration placement.";
}

bool PuzzleEditor::selectDecoration(std::size_t index)
{
    if (index >= document_.decorations.size()) {
        return false;
    }
    if (!decorationEditable(document_.decorations[index])) {
        document_.status = "Decoration is outside the locked layer.";
        return false;
    }
    document_.selectedDecoration = index;
    document_.tool = TileDecorations::isTileDecoration(document_.decorations[index].model)
        ? Tool::TileDecorations : Tool::Decorations;
    return true;
}

void PuzzleEditor::clearDecorationSelection()
{
    document_.selectedDecoration.reset();
}

bool PuzzleEditor::decorationEditable(const Puzzle::Decoration& decoration) const
{
    const float layer = static_cast<float>(document_.activeLayer);
    return !document_.layerLocked ||
        (decoration.position.z >= layer && decoration.position.z < layer + 1.0f);
}

bool PuzzleEditor::updateSelectedDecoration(
    const Puzzle::Decoration& decoration)
{
    if (!document_.selectedDecoration ||
        *document_.selectedDecoration >= document_.decorations.size()) {
        return false;
    }
    if (!validDecorationTransform(decoration)) {
        document_.status = "Decoration transform is invalid.";
        return false;
    }

    Puzzle::Decoration& current =
        document_.decorations[*document_.selectedDecoration];
    if (!decorationEditable(current) || !decorationEditable(decoration)) {
        document_.status = "Decoration edits are locked to the current layer.";
        return false;
    }
    if (current == decoration) {
        return false;
    }
    auto before = captureBeforeDocumentChange();
    current = decoration;
    document_.status = "Updated decoration transform.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::beginSelectedDecorationTransform()
{
    if (decorationTransformBefore_ ||
        !document_.selectedDecoration ||
        *document_.selectedDecoration >= document_.decorations.size()) {
        return false;
    }
    if (!decorationEditable(document_.decorations[*document_.selectedDecoration])) {
        document_.status = "Decoration is outside the locked layer.";
        return false;
    }
    decorationTransformBefore_ = captureDocumentSnapshot();
    return true;
}

bool PuzzleEditor::previewSelectedDecorationTransform(
    const Puzzle::Decoration& decoration)
{
    if (!decorationTransformBefore_ ||
        !document_.selectedDecoration ||
        *document_.selectedDecoration >= document_.decorations.size() ||
        !validDecorationTransform(decoration)) {
        return false;
    }
    Puzzle::Decoration& current =
        document_.decorations[*document_.selectedDecoration];
    if (!decorationEditable(current) || !decorationEditable(decoration)) {
        document_.status = "Decoration edits are locked to the current layer.";
        return false;
    }
    if (current == decoration) {
        return false;
    }
    current = decoration;
    document_.status = "Transforming decoration.";
    return true;
}

bool PuzzleEditor::endSelectedDecorationTransform(bool commit)
{
    if (!decorationTransformBefore_) {
        return false;
    }
    DocumentVersion before = std::move(*decorationTransformBefore_);
    decorationTransformBefore_.reset();
    if (!commit) {
        applyDocumentSnapshot(before);
        document_.status = "Cancelled decoration transform.";
        return true;
    }
    recordDocumentChange(std::move(before));
    document_.status = "Updated decoration transform.";
    return true;
}

bool PuzzleEditor::transformingSelectedDecoration() const
{
    return decorationTransformBefore_.has_value();
}

bool PuzzleEditor::selectedDecorationTransformChanged() const
{
    if (!decorationTransformBefore_) return false;
    const auto index = decorationTransformBefore_->selectedDecoration;
    return index && *index < document_.decorations.size() &&
        document_.decorations[*index] != decorationTransformBefore_->decorations[*index];
}

bool PuzzleEditor::validDecorationTransform(
    const Puzzle::Decoration& decoration) const
{
    const auto finite = [](Vec3 value) {
        return std::isfinite(value.x) &&
            std::isfinite(value.y) &&
            std::isfinite(value.z);
    };
    const bool lightValid = !decoration.pointLight ||
        (finite(decoration.pointLight->offset) &&
         finite(decoration.pointLight->color) &&
         std::isfinite(decoration.pointLight->intensity) &&
         std::isfinite(decoration.pointLight->range) &&
         std::isfinite(decoration.pointLight->shadowBias) &&
         std::isfinite(decoration.pointLight->shadowOpacity) &&
         decoration.pointLight->color.x >= 0.0f &&
         decoration.pointLight->color.y >= 0.0f &&
         decoration.pointLight->color.z >= 0.0f &&
         decoration.pointLight->intensity >= 0.0f &&
         decoration.pointLight->range > 0.0f &&
         decoration.pointLight->shadowBias >= 0.0f &&
         decoration.pointLight->shadowOpacity >= 0.0f &&
         decoration.pointLight->shadowOpacity <= 1.0f);
    return !decoration.model.empty() &&
        finite(decoration.position) &&
        finite(decoration.rotationDegrees) &&
        finite(decoration.scale) &&
        decoration.scale.x > 0.0f &&
        decoration.scale.y > 0.0f &&
        decoration.scale.z > 0.0f &&
        lightValid;
}

bool PuzzleEditor::duplicateSelectedDecoration()
{
    if (!document_.selectedDecoration ||
        *document_.selectedDecoration >= document_.decorations.size()) {
        return false;
    }
    if (!decorationEditable(document_.decorations[*document_.selectedDecoration])) {
        document_.status = "Decoration is outside the locked layer.";
        return false;
    }
    auto before = captureBeforeDocumentChange();
    Puzzle::Decoration duplicate =
        document_.decorations[*document_.selectedDecoration];
    duplicate.position.x += 0.25f;
    duplicate.position.y += 0.25f;
    document_.decorations.push_back(std::move(duplicate));
    document_.selectedDecoration = document_.decorations.size() - 1;
    document_.status = "Duplicated decoration.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::deleteSelectedDecoration()
{
    if (!document_.selectedDecoration ||
        *document_.selectedDecoration >= document_.decorations.size()) {
        return false;
    }
    if (!decorationEditable(document_.decorations[*document_.selectedDecoration])) {
        document_.status = "Decoration is outside the locked layer.";
        return false;
    }
    auto before = captureBeforeDocumentChange();
    document_.decorations.erase(
        document_.decorations.begin() +
        static_cast<std::ptrdiff_t>(*document_.selectedDecoration));
    if (document_.decorations.empty()) {
        document_.selectedDecoration.reset();
    } else {
        document_.selectedDecoration = std::min(
            *document_.selectedDecoration,
            document_.decorations.size() - 1);
    }
    document_.status = "Deleted decoration.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::tryUndoEdit()
{
    endStroke();
    pendingMove_.reset();
    if (editHistory_.empty()) {
        return false;
    }

    applyDocumentSnapshot(editHistory_.back().before);
    redoHistory_.push_back(std::move(editHistory_.back()));
    editHistory_.pop_back();
    if (editHistory_.empty()) clearHistory(editHistory_);
    document_.status = "Undid editor change.";
    return true;
}

bool PuzzleEditor::tryRedoEdit()
{
    endStroke();
    pendingMove_.reset();
    if (redoHistory_.empty()) {
        return false;
    }

    applyDocumentSnapshot(redoHistory_.back().after);
    editHistory_.push_back(std::move(redoHistory_.back()));
    redoHistory_.pop_back();
    if (redoHistory_.empty()) clearHistory(redoHistory_);
    document_.status = "Redid editor change.";
    return true;
}

bool PuzzleEditor::canUndo() const
{
    return !editHistory_.empty() || strokeChanges_ != 0;
}

bool PuzzleEditor::canRedo() const
{
    return !redoHistory_.empty() && strokeChanges_ == 0;
}

void PuzzleEditor::setHistoryLimits(HistoryLimits limits)
{
    historyLimits_ = limits;
    trimHistory();
}

PuzzleEditor::HistoryLimits PuzzleEditor::historyLimits() const
{
    return historyLimits_;
}

PuzzleEditor::HistoryStats PuzzleEditor::historyStats() const
{
    HistoryStats stats;
    const auto add = [&](const EditHistory& undo, const EditHistory& redo) {
        stats.undoRecords += undo.size();
        stats.redoRecords += redo.size();
        for (const auto* history : { &undo, &redo }) {
            for (const EditActionRecord& record : *history) {
                stats.retainedBytes = addHistoryBytes(stats.retainedBytes, record.retainedBytes);
            }
        }
    };
    add(editHistory_, redoHistory_);
    for (const auto& [key, draft] : drafts_) {
        add(draft.editHistory, draft.redoHistory);
    }
    return stats;
}

void PuzzleEditor::clearHistory(EditHistory& history)
{
    // Some deque implementations keep all previously allocated blocks after
    // clear/pop. Empty inactive histories should not retain those buffers.
    EditHistory empty;
    history.swap(empty);
}

void PuzzleEditor::trimHistory()
{
    for (;;) {
        const HistoryStats stats = historyStats();
        if (stats.undoRecords + stats.redoRecords <= historyLimits_.maxRecords &&
            stats.retainedBytes <= historyLimits_.maxBytes) {
            return;
        }
        EditHistory* oldest = nullptr;
        const auto consider = [&](EditHistory& history) {
            if (!history.empty() &&
                (!oldest || history.front().sequence < oldest->front().sequence)) {
                oldest = &history;
            }
        };
        consider(editHistory_);
        consider(redoHistory_);
        for (auto& [key, draft] : drafts_) {
            consider(draft.editHistory);
            consider(draft.redoHistory);
        }
        if (!oldest) {
            return;
        }
        // Undo's oldest past and redo's farthest future are the boundaries
        // that can be dropped without skipping an intermediate document.
        oldest->pop_front();
        if (oldest->empty()) clearHistory(*oldest);
    }
}

uint32_t PuzzleEditor::documentWidth() const
{
    return document_.layers.empty() || document_.layers.front().empty()
        ? 0U
        : static_cast<uint32_t>(document_.layers.front().front().size());
}

uint32_t PuzzleEditor::documentHeight() const
{
    return document_.layers.empty() ? 0U : static_cast<uint32_t>(document_.layers.front().size());
}

uint32_t PuzzleEditor::documentDepth() const
{
    return static_cast<uint32_t>(document_.layers.size());
}

uint32_t PuzzleEditor::activeLayer() const
{
    return static_cast<uint32_t>(std::max(document_.activeLayer, 0));
}

std::optional<uint32_t> PuzzleEditor::waterLayer() const
{
    return document_.waterLayer;
}

std::optional<CameraAngles> PuzzleEditor::cameraAngles() const
{
    return document_.cameraAngles;
}

CharacterType PuzzleEditor::character() const
{
    if (editingOverworld()) {
        return CharacterType::Lorekeeper;
    }
    const auto genericCharacter = document_.character.value_or(CharacterType::Rogue);
    for (const std::vector<std::string>& layer : document_.layers) {
        for (const std::string& row : layer) {
            for (char encoded : row) {
                const std::optional<TileType> tile = charToTileType(encoded);
                if (tile && tileTypeIsPlayerStart(*tile)) {
                    return characterForStartTile(*tile, genericCharacter);
                }
            }
        }
    }
    return genericCharacter;
}

bool PuzzleEditor::layerLocked() const
{
    return document_.layerLocked;
}

const std::vector<std::string>& PuzzleEditor::documentRows() const
{
    return document_.layers[static_cast<size_t>(document_.activeLayer)];
}

const Puzzle::LayerRows& PuzzleEditor::documentLayers() const
{
    return document_.layers;
}

TileType PuzzleEditor::selectedTile() const
{
    return document_.selectedTile;
}

PuzzleEditor::Tool PuzzleEditor::tool() const
{
    return document_.tool;
}

const std::string& PuzzleEditor::selectedDecorationModel() const
{
    return document_.selectedDecorationModel;
}

const std::vector<Puzzle::Decoration>& PuzzleEditor::decorations() const
{
    return document_.decorations;
}

std::optional<std::size_t> PuzzleEditor::selectedDecorationIndex() const
{
    return document_.selectedDecoration;
}

const Puzzle::Decoration* PuzzleEditor::selectedDecoration() const
{
    if (!document_.selectedDecoration ||
        *document_.selectedDecoration >= document_.decorations.size()) {
        return nullptr;
    }
    return &document_.decorations[*document_.selectedDecoration];
}

const std::vector<Puzzle::PuzzleSelector>& PuzzleEditor::selectors() const
{
    return document_.selectors;
}

std::optional<std::size_t> PuzzleEditor::selectedSelectorIndex() const
{
    return document_.selectedSelector;
}

const Puzzle::PuzzleSelector* PuzzleEditor::selectedSelector() const
{
    if (!document_.selectedSelector ||
        *document_.selectedSelector >= document_.selectors.size()) {
        return nullptr;
    }
    return &document_.selectors[*document_.selectedSelector];
}

const std::vector<Puzzle::Lectern>& PuzzleEditor::lecterns() const
{
    return document_.lecterns;
}

bool PuzzleEditor::setLecternText(std::size_t index, std::string text)
{
    if (index >= document_.lecterns.size() || document_.lecterns[index].text == text) {
        return false;
    }
    auto before = captureBeforeDocumentChange();
    document_.lecterns[index].text = std::move(text);
    document_.status = "Updated lectern text.";
    recordDocumentChange(std::move(before));
    return true;
}

const std::vector<Puzzle::Gate>& PuzzleEditor::gates() const
{
    return document_.gates;
}

const std::vector<Puzzle::Rotator>& PuzzleEditor::rotators() const
{
    return document_.rotators;
}

const std::vector<Puzzle::Piston>& PuzzleEditor::pistons() const
{
    return document_.pistons;
}

const std::vector<Puzzle::LockPlate>& PuzzleEditor::lockPlates() const
{
    return document_.lockPlates;
}

const std::vector<Puzzle::Elevator>& PuzzleEditor::elevators() const
{
    return document_.elevators;
}

const std::vector<Puzzle::Minecart>& PuzzleEditor::minecarts() const
{
    return document_.minecarts;
}

const std::vector<Puzzle::Portal>& PuzzleEditor::portals() const
{
    return document_.portals;
}

const std::vector<Puzzle::ObjectLink>& PuzzleEditor::objectLinks() const
{
    return document_.objectLinks;
}

const std::vector<Puzzle::Plate>& PuzzleEditor::coveredPlates() const
{
    return document_.plates;
}

std::optional<TileType> PuzzleEditor::documentPlateAt(GridPosition3 cell) const
{
    if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
        cell.x >= static_cast<int>(documentWidth()) ||
        cell.y >= static_cast<int>(documentHeight()) ||
        cell.z >= static_cast<int>(documentDepth())) {
        return std::nullopt;
    }
    const auto covered =
        std::ranges::find(document_.plates, cell, &Puzzle::Plate::cell);
    if (covered != document_.plates.end()) {
        return covered->tile;
    }
    const TileType tile = charToTileType(
        document_.layers[static_cast<std::size_t>(cell.z)]
            [static_cast<std::size_t>(cell.y)]
            [static_cast<std::size_t>(cell.x)]).value_or(TileType::Air);
    return tileTypeIsPlate(tile) ? std::optional<TileType>(tile) : std::nullopt;
}

bool PuzzleEditor::sameLinkColor(Vec3 left, Vec3 right)
{
    return sameColor(left, right);
}

Vec3 PuzzleEditor::activeLinkColor() const
{
    return activeLinkColor_;
}

void PuzzleEditor::setActiveLinkColor(Vec3 color)
{
    activeLinkColor_ = {
        std::clamp(color.x, 0.0f, 1.0f),
        std::clamp(color.y, 0.0f, 1.0f),
        std::clamp(color.z, 0.0f, 1.0f),
    };
}

const std::vector<Puzzle::LinkColor>& PuzzleEditor::pressurePlateColors() const
{
    return document_.linkColors;
}

TileType PuzzleEditor::authoredTileAt(GridPosition3 cell) const
{
    if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
        cell.x >= static_cast<int>(documentWidth()) ||
        cell.y >= static_cast<int>(documentHeight()) ||
        cell.z >= static_cast<int>(documentDepth())) {
        return TileType::Air;
    }
    return charToTileType(document_.layers[static_cast<std::size_t>(cell.z)]
        [static_cast<std::size_t>(cell.y)][static_cast<std::size_t>(cell.x)]).value_or(TileType::Air);
}

std::optional<PuzzleEditor::LinkEndpoint> PuzzleEditor::linkEndpointAt(GridPosition3 cell) const
{
    if (tileTypeIsMinecart(authoredTileAt(cell))) {
        return LinkEndpoint { cell, LinkEndpointKind::Device };
    }
    if (hasLinkEndpoint({ cell, LinkEndpointKind::GateColor })) {
        return LinkEndpoint { cell, LinkEndpointKind::GateColor };
    }
    for (const auto kind : { LinkEndpointKind::Object, LinkEndpointKind::Source,
             LinkEndpointKind::Device, LinkEndpointKind::Portal }) {
        if (hasLinkEndpoint({ cell, kind })) return LinkEndpoint { cell, kind };
    }
    return std::nullopt;
}

bool PuzzleEditor::hasLinkEndpoint(LinkEndpoint endpoint) const
{
    const auto top = authoredTileAt(endpoint.cell);
    const auto plate = documentPlateAt(endpoint.cell).value_or(TileType::Air);
    switch (endpoint.kind) {
    case LinkEndpointKind::Source: return tileTypeIsSignalSource(plate);
    case LinkEndpointKind::Device:
        return top == TileType::Gate || tileTypeIsPiston(top) || tileTypeIsMinecart(top) ||
            tileTypeIsRotator(plate) || tileTypeIsLockPlate(plate);
    case LinkEndpointKind::Portal: return tileTypeIsPortal(plate);
    case LinkEndpointKind::Object: return tileTypeIsMovableObject(top);
    case LinkEndpointKind::GateColor:
        return tileTypeIsBeamEmitter(top) && beamColorForTile(top) == BeamColor::Red;
    }
    return false;
}

std::optional<Vec3> PuzzleEditor::linkEndpointColor(LinkEndpoint endpoint) const
{
    const auto colorOf = [&](const auto& records) -> std::optional<Vec3> {
        const auto found = std::ranges::find_if(records, [&](const auto& record) {
            if constexpr (requires { record.enemyGate; }) {
                if (record.enemyGate) return false;
            }
            return record.cell == endpoint.cell;
        });
        return found == records.end() ? std::nullopt : std::optional { found->color };
    };
    switch (endpoint.kind) {
    case LinkEndpointKind::Source: return colorOf(document_.linkColors);
    case LinkEndpointKind::Device:
        if (const auto color = colorOf(document_.gates)) return color;
        if (const auto color = colorOf(document_.rotators)) return color;
        if (const auto color = colorOf(document_.lockPlates)) return color;
        if (const auto color = colorOf(document_.pistons)) return color;
        return colorOf(document_.minecarts);
    case LinkEndpointKind::Portal: return colorOf(document_.portals);
    case LinkEndpointKind::Object: return objectLinkColorAt(endpoint.cell);
    case LinkEndpointKind::GateColor:
        return hasLinkEndpoint(endpoint)
            ? std::optional { config::beamLightColor(BeamColor::Red) } : std::nullopt;
    }
    return std::nullopt;
}

template <class Cells>
void PuzzleEditor::collectLinkSources(GridPosition3 cell, Cells& sources) const
{
    if (!explicitLinkEditing_) {
        if (const auto color = linkEndpointColor({ cell, LinkEndpointKind::Device })) {
            for (const Puzzle::LinkColor& plate : document_.linkColors) {
                if (sameColor(plate.color, *color)) sources.push_back(plate.cell);
            }
        }
        return;
    }
    forEachLinkedDevice(document_, [&](const auto& device) {
        if (device.cell != cell) return;
        sources.clear();
        for (const GridPosition3 plate : device.pressurePlates) sources.push_back(plate);
    });
}

std::vector<GridPosition3> PuzzleEditor::linkSourcesForDevice(GridPosition3 cell) const
{
    std::vector<GridPosition3> sources;
    collectLinkSources(cell, sources);
    return sources;
}

void PuzzleEditor::appendLinkSourcesForDevice(
    GridPosition3 cell, ArenaVector<GridPosition3>& sources) const
{
    collectLinkSources(cell, sources);
}

std::vector<GridPosition3> PuzzleEditor::devicesDrivenBy(GridPosition3 source) const
{
    std::vector<GridPosition3> devices;
    collectDevicesDrivenBy(source, devices);
    return devices;
}

void PuzzleEditor::appendDevicesDrivenBy(
    GridPosition3 source, ArenaVector<GridPosition3>& devices) const
{
    collectDevicesDrivenBy(source, devices);
}

template <class Cells>
void PuzzleEditor::collectDevicesDrivenBy(GridPosition3 source, Cells& devices) const
{
    const auto color = linkEndpointColor({ source, LinkEndpointKind::Source });
    forEachLinkedDevice(document_, [&](const auto& device) {
        const bool driven = explicitLinkEditing_
            ? std::ranges::find(device.pressurePlates, source) != device.pressurePlates.end()
            : color && sameColor(device.color, *color);
        if (driven) devices.push_back(device.cell);
    });
}

const std::vector<Puzzle::LinkGroupName>& PuzzleEditor::linkGroupNames() const
{
    return document_.linkGroupNames;
}

std::string_view PuzzleEditor::linkGroupName(Puzzle::LinkGroupKind kind, Vec3 color) const
{
    const auto found = std::ranges::find_if(document_.linkGroupNames, [&](const auto& group) {
        return group.kind == kind && sameColor(group.color, color);
    });
    return found == document_.linkGroupNames.end() ? std::string_view {} : found->name;
}

void PuzzleEditor::enableExplicitLinkEditing()
{
    if (!document_.layers.empty()) {
        throw std::logic_error("Enable explicit links before opening a document.");
    }
    explicitLinkEditing_ = true;
}

Vec3 PuzzleEditor::unusedLinkColor() const
{
    const auto used = usedLinkColors(document_);
    return freshLinkColor([&](const auto& key) { return used.contains(key); });
}

bool PuzzleEditor::hasLinkGroup(Puzzle::LinkGroupKind kind, Vec3 color) const
{
    if (!linkGroupName(kind, color).empty()) return true;
    return std::ranges::any_of(linkGroupsView(), [&](const auto& group) {
        return sameColor(group.color, color) && (kind == Puzzle::LinkGroupKind::Object
            ? !group.objects.empty() : group.hasDevice() || !group.pressurePlates.empty());
    });
}

bool PuzzleEditor::portalIsPaired(LinkEndpoint endpoint) const
{
    const auto portal = std::ranges::find(document_.portals, endpoint.cell, &Puzzle::Portal::cell);
    return portal != document_.portals.end() &&
        std::ranges::any_of(document_.portals, [&](const auto& other) {
            return other.cell != endpoint.cell && other.scope == portal->scope &&
                sameColor(other.color, portal->color);
        });
}

void PuzzleEditor::updateLinkEndpoint(LinkEndpoint endpoint, Vec3 color)
{
    const auto recolorOrInsert = [&](auto& records) {
        const auto found = std::ranges::find_if(records,
            [&](const auto& record) { return record.cell == endpoint.cell; });
        if (found != records.end()) {
            found->color = color;
        } else {
            records.push_back({ .cell = endpoint.cell, .color = color });
            std::ranges::sort(records, {}, [](const auto& record) { return cellOrder(record.cell); });
        }
    };
    switch (endpoint.kind) {
    case LinkEndpointKind::Source:
        recolorOrInsert(document_.linkColors);
        forEachLinkedDevice(document_, [&](auto& device) {
            std::erase(device.pressurePlates, endpoint.cell);
            if (sameColor(device.color, color)) {
                device.pressurePlates.push_back(endpoint.cell);
                std::ranges::sort(device.pressurePlates, {}, cellOrder);
            }
        });
        break;
    case LinkEndpointKind::Device: {
        const auto top = authoredTileAt(endpoint.cell);
        const auto plate = documentPlateAt(endpoint.cell).value_or(TileType::Air);
        if (top == TileType::Gate) recolorOrInsert(document_.gates);
        else if (tileTypeIsPiston(top)) recolorOrInsert(document_.pistons);
        else if (tileTypeIsMinecart(top)) {
            const auto found = std::ranges::find(document_.minecarts, endpoint.cell, &Puzzle::Minecart::cell);
            if (found != document_.minecarts.end()) found->color = color;
            else {
                const uint8_t mask = railConnectionMask(plate);
                uint8_t direction = 0;
                while (direction < 3 && (mask & static_cast<uint8_t>(1U << direction)) == 0) ++direction;
                document_.minecarts.push_back({ .cell = endpoint.cell, .color = color, .initialDirection = direction });
            }
        } else if (tileTypeIsRotator(plate)) recolorOrInsert(document_.rotators);
        else if (tileTypeIsLockPlate(plate)) recolorOrInsert(document_.lockPlates);
        forEachLinkedDevice(document_, [&](auto& device) {
            if (device.cell == endpoint.cell) device.pressurePlates = linkedPressurePlates(color);
        });
        break;
    }
    case LinkEndpointKind::Portal: recolorOrInsert(document_.portals); break;
    case LinkEndpointKind::Object: recolorOrInsert(document_.objectLinks); break;
    case LinkEndpointKind::GateColor: break;
    }
}

void PuzzleEditor::nameNewLinkGroup(Puzzle::LinkGroupKind kind, Vec3 color)
{
    if (!linkGroupName(kind, color).empty()) return;
    const std::string_view prefix = kind == Puzzle::LinkGroupKind::Object
        ? "Sync group " : "Device group ";
    for (std::size_t index = 1;; ++index) {
        std::string name = std::string(prefix) + std::to_string(index);
        const bool exists = std::ranges::any_of(document_.linkGroupNames, [&](const auto& group) {
            return group.kind == kind && sameGroupName(group.name, name);
        });
        if (!exists) {
            document_.linkGroupNames.push_back({ .kind = kind, .color = color, .name = std::move(name) });
            return;
        }
    }
}

bool PuzzleEditor::connectLinkEndpoints(LinkEndpoint first, LinkEndpoint second)
{
    using Kind = LinkEndpointKind;
    using Group = Puzzle::LinkGroupKind;
    if (!explicitLinkEditing_ || !hasLinkEndpoint(first) || !hasLinkEndpoint(second) || first == second) {
        return false;
    }
    const auto firstColor = linkEndpointColor(first);
    const auto secondColor = linkEndpointColor(second);
    auto before = captureBeforeDocumentChange();
    if (first.kind == Kind::GateColor || second.kind == Kind::GateColor) {
        const auto gate = first.kind == Kind::GateColor ? second : first;
        const auto found = std::ranges::find(document_.gates, gate.cell, &Puzzle::Gate::cell);
        if (gate.kind != Kind::Device || authoredTileAt(gate.cell) != TileType::Gate ||
            found == document_.gates.end() || found->enemyGate) {
            document_.status = "Connect a red beam emitter to a regular gate to color it red.";
            return false;
        }
        const Vec3 red = config::beamLightColor(BeamColor::Red);
        if (sameColor(found->color, red)) {
            document_.status = "This gate is already red.";
            return false;
        }
        // Color is an authored gate setting here. Keep actual signal wires
        // and other members of its existing group exactly as they are.
        found->color = red;
        document_.status = "Colored gate red.";
    } else if (first.kind == Kind::Portal && second.kind == Kind::Portal) {
        if (portalIsPaired(first) || portalIsPaired(second)) {
            document_.status = "Disconnect an assigned portal before making a new pair.";
            return false;
        }
        const Vec3 color = firstColor ? *firstColor : unusedLinkColor();
        updateLinkEndpoint(first, color);
        updateLinkEndpoint(second, color);
        document_.status = "Paired portals.";
    } else if (first.kind == Kind::Object && second.kind == Kind::Object) {
        if (firstColor && secondColor && sameColor(*firstColor, *secondColor)) {
            document_.status = "These objects already share a sync group.";
            return false;
        }
        const Vec3 color = secondColor ? *secondColor : firstColor ? *firstColor : unusedLinkColor();
        updateLinkEndpoint(first, color);
        updateLinkEndpoint(second, color);
        nameNewLinkGroup(Group::Object, color);
        document_.status = "Linked objects.";
    } else {
        const auto source = first.kind == Kind::Source ? first : second;
        const auto device = first.kind == Kind::Device ? first : second;
        if (source.kind != Kind::Source || device.kind != Kind::Device) {
            document_.status = "Connect a source to a device, two portals, two movable objects, or a red beam emitter to a gate.";
            return false;
        }
        const auto sourceColor = linkEndpointColor(source);
        const auto deviceColor = linkEndpointColor(device);
        if (!sourceColor) return false;

        const auto sources = linkSourcesForDevice(device.cell);
        if (std::ranges::find(sources, source.cell) != sources.end()) {
            document_.status = "This source already drives the device.";
            return false;
        }
        bool sourceIsAssigned = !linkGroupName(Group::Device, *sourceColor).empty() ||
            linkedPressurePlates(*sourceColor).size() > 1;
        forEachLinkedDevice(document_, [&](const auto& linkedDevice) {
            sourceIsAssigned |= sameColor(linkedDevice.color, *sourceColor) ||
                std::ranges::find(linkedDevice.pressurePlates, source.cell) != linkedDevice.pressurePlates.end();
        });

        if (deviceColor && (!sources.empty() ||
                !linkGroupName(Group::Device, *deviceColor).empty() ||
                sameColor(*sourceColor, *deviceColor))) {
            const auto groupSources = linkedPressurePlates(*deviceColor);
            if (!sourceIsAssigned) {
                const auto found = std::ranges::find(document_.linkColors, source.cell, &Puzzle::LinkColor::cell);
                found->color = *deviceColor;
            }
            // Older boards can wire same-colored devices to different sources.
            // Include regular group members and preserve explicit legacy peers.
            forEachLinkedDevice(document_, [&](auto& linkedDevice) {
                if (linkedDevice.cell == device.cell ||
                    (!sourceIsAssigned && sameColor(linkedDevice.color, *deviceColor) &&
                        linkedDevice.pressurePlates == groupSources)) {
                    linkedDevice.pressurePlates.push_back(source.cell);
                    std::ranges::sort(linkedDevice.pressurePlates, {}, cellOrder);
                }
            });
            nameNewLinkGroup(Group::Device, *deviceColor);
        } else {
            updateLinkEndpoint(device, *sourceColor);
            nameNewLinkGroup(Group::Device, *sourceColor);
        }
        document_.status = "Connected source and device.";
    }
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::disconnectLinkEndpoint(LinkEndpoint endpoint)
{
    if (!explicitLinkEditing_ || !hasLinkEndpoint(endpoint)) return false;
    const auto color = linkEndpointColor(endpoint);
    if (!color) return false;
    auto before = captureBeforeDocumentChange();
    switch (endpoint.kind) {
    case LinkEndpointKind::Object:
        std::erase_if(document_.objectLinks, [&](const auto& object) { return object.cell == endpoint.cell; });
        break;
    case LinkEndpointKind::GateColor: return false;
    case LinkEndpointKind::Portal:
        if (!portalIsPaired(endpoint)) return false;
        updateLinkEndpoint(endpoint, unusedLinkColor());
        break;
    case LinkEndpointKind::Source:
    case LinkEndpointKind::Device:
        if (linkGroupName(Puzzle::LinkGroupKind::Device, *color).empty() &&
            linkedPressurePlates(*color).size() <= 1) {
            bool assigned = false;
            forEachLinkedDevice(document_, [&](const auto& device) {
                assigned |= endpoint.kind == LinkEndpointKind::Device
                    ? device.cell == endpoint.cell && !device.pressurePlates.empty()
                    : std::ranges::find(device.pressurePlates, endpoint.cell) != device.pressurePlates.end();
                assigned |= sameColor(device.color, *color) && device.cell != endpoint.cell;
            });
            if (!assigned) return false;
        }
        updateLinkEndpoint(endpoint, unusedLinkColor());
        break;
    }
    document_.status = "Disconnected.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::assignLinkEndpoint(LinkEndpoint endpoint, Vec3 color)
{
    if (!explicitLinkEditing_ || !hasLinkEndpoint(endpoint) || endpoint.kind == LinkEndpointKind::Portal ||
        endpoint.kind == LinkEndpointKind::GateColor ||
        !validLinkColor(color)) return false;
    const auto kind = endpoint.kind == LinkEndpointKind::Object
        ? Puzzle::LinkGroupKind::Object : Puzzle::LinkGroupKind::Device;
    if (!hasLinkGroup(kind, color)) {
        document_.status = "Choose an existing group.";
        return false;
    }
    const auto current = linkEndpointColor(endpoint);
    if (current && sameColor(*current, color)) return false;
    auto before = captureBeforeDocumentChange();
    updateLinkEndpoint(endpoint, color);
    document_.status = "Assigned to group.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::createLinkGroup(LinkEndpoint endpoint, std::string name)
{
    if (!explicitLinkEditing_ || !hasLinkEndpoint(endpoint) || endpoint.kind == LinkEndpointKind::Portal ||
        endpoint.kind == LinkEndpointKind::GateColor) return false;
    const auto kind = endpoint.kind == LinkEndpointKind::Object
        ? Puzzle::LinkGroupKind::Object : Puzzle::LinkGroupKind::Device;
    if (!Puzzle::isValidLinkGroupName(name)) {
        document_.status = "Enter a valid group name.";
        return false;
    }
    if (std::ranges::any_of(document_.linkGroupNames, [&](const auto& group) {
            return group.kind == kind && sameGroupName(group.name, name);
        })) {
        document_.status = "A group with that name already exists.";
        return false;
    }
    auto before = captureBeforeDocumentChange();
    const Vec3 color = unusedLinkColor();
    updateLinkEndpoint(endpoint, color);
    document_.linkGroupNames.push_back({ .kind = kind, .color = color, .name = std::move(name) });
    document_.status = "Created link group.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::setLinkGroupName(Puzzle::LinkGroupKind kind, Vec3 color, std::string name)
{
    if (!validLinkColor(color) || !hasLinkGroup(kind, color)) return false;
    if (!name.empty() && !Puzzle::isValidLinkGroupName(name)) {
        document_.status = "Enter a valid group name.";
        return false;
    }
    if (!name.empty() && std::ranges::any_of(document_.linkGroupNames, [&](const auto& group) {
            return group.kind == kind && !sameColor(group.color, color) && sameGroupName(group.name, name);
        })) {
        document_.status = "A group with that name already exists.";
        return false;
    }
    const auto found = std::ranges::find_if(document_.linkGroupNames, [&](const auto& group) {
        return group.kind == kind && sameColor(group.color, color);
    });
    if (linkGroupName(kind, color) == name) return false;
    auto before = captureBeforeDocumentChange();
    if (found == document_.linkGroupNames.end()) {
        document_.linkGroupNames.push_back({ .kind = kind, .color = color, .name = std::move(name) });
    } else if (name.empty()) {
        document_.linkGroupNames.erase(found);
    } else {
        found->name = std::move(name);
    }
    document_.status = "Updated link group name.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::recolorLinkGroup(LinkEndpoint endpoint, Vec3 color)
{
    if (!explicitLinkEditing_ || !hasLinkEndpoint(endpoint) || endpoint.kind == LinkEndpointKind::GateColor) return false;
    if (!validLinkColor(color)) {
        document_.status = "Enter a valid group color.";
        return false;
    }
    const auto from = linkEndpointColor(endpoint);
    if (!from || sameColor(*from, color)) return false;

    if (endpoint.kind == LinkEndpointKind::Portal) {
        const auto selected = std::ranges::find(document_.portals, endpoint.cell, &Puzzle::Portal::cell);
        const auto scope = selected->scope;
        if (std::ranges::any_of(document_.portals, [&](const Puzzle::Portal& portal) {
                return portal.scope == scope && sameColor(portal.color, color);
            })) {
            document_.status = "That color is already used by other portals.";
            return false;
        }
        auto before = captureBeforeDocumentChange();
        for (auto& portal : document_.portals) {
            if (portal.scope == scope && sameColor(portal.color, *from)) portal.color = color;
        }
        document_.status = "Updated portal color.";
        recordDocumentChange(std::move(before));
        return true;
    }

    const bool objects = endpoint.kind == LinkEndpointKind::Object;
    const auto kind = objects ? Puzzle::LinkGroupKind::Object : Puzzle::LinkGroupKind::Device;
    if (hasLinkGroup(kind, color)) {
        document_.status = "That color is already used by another group of this type.";
        return false;
    }
    auto before = captureBeforeDocumentChange();
    const auto recolor = [&](auto& record) {
        if (sameColor(record.color, *from)) record.color = color;
    };
    for (auto& group : document_.linkGroupNames) {
        if (group.kind == kind) recolor(group);
    }
    if (objects) {
        std::ranges::for_each(document_.objectLinks, recolor);
    } else {
        // RGB identifies the group in the editor. The existing source lists
        // express the actual connections, including cross-group wires.
        std::ranges::for_each(document_.linkColors, recolor);
        forEachLinkedDevice(document_, recolor);
    }
    document_.status = "Updated link group color.";
    recordDocumentChange(std::move(before));
    return true;
}

std::optional<Vec3> PuzzleEditor::objectLinkColorAt(GridPosition3 cell) const
{
    const auto object = std::ranges::find(
        document_.objectLinks, cell, &Puzzle::ObjectLink::cell);
    return object == document_.objectLinks.end()
        ? std::nullopt
        : std::optional<Vec3>(object->color);
}

std::optional<Vec3> PuzzleEditor::linkColorAt(GridPosition3 cell) const
{
    if (const std::optional<Vec3> color = objectLinkColorAt(cell)) {
        return color;
    }
    const auto plate = std::ranges::find(
        document_.linkColors, cell, &Puzzle::LinkColor::cell);
    if (plate != document_.linkColors.end()) {
        return plate->color;
    }
    const auto colorOf = [&](const auto& records) -> std::optional<Vec3> {
        const auto found = std::ranges::find_if(records, [&](const auto& record) {
            if constexpr (requires { record.enemyGate; }) {
                if (record.enemyGate) return false;
            }
            return record.cell == cell;
        });
        return found == records.end()
            ? std::nullopt
            : std::optional<Vec3>(found->color);
    };
    if (const std::optional<Vec3> color = colorOf(document_.gates)) {
        return color;
    }
    if (const std::optional<Vec3> color = colorOf(document_.rotators)) {
        return color;
    }
    if (const std::optional<Vec3> color = colorOf(document_.lockPlates)) {
        return color;
    }
    if (const auto color = colorOf(document_.portals)) {
        return color;
    }
    if (const auto color = colorOf(document_.pistons)) return color;
    return colorOf(document_.minecarts);
}

std::vector<GridPosition3> PuzzleEditor::linkedPressurePlates(Vec3 color) const
{
    std::vector<GridPosition3> plates;
    for (const Puzzle::LinkColor& plate : document_.linkColors) {
        if (sameColor(plate.color, color)) {
            plates.push_back(plate.cell);
        }
    }
    return plates;
}

std::vector<PuzzleEditor::LinkGroup> PuzzleEditor::linkGroups() const
{
    return linkGroupsView();
}

const std::vector<PuzzleEditor::LinkGroup>& PuzzleEditor::linkGroupsView() const
{
    const auto visitInputs = [&](auto visit) {
        const auto records = [&](const auto& values, uint8_t kind) {
            for (const auto& value : values) {
                if constexpr (requires { value.enemyGate; }) {
                    if (value.enemyGate) continue;
                }
                visit(LinkInput { value.cell, value.color, kind });
            }
        };
        records(document_.linkColors, 0);
        records(document_.gates, 1);
        records(document_.rotators, 2);
        records(document_.lockPlates, 3);
        records(document_.minecarts, 4);
        records(document_.portals, 5);
        records(document_.objectLinks, 6);
        records(document_.pistons, 7);
    };
    std::size_t count = 0;
    bool changed = false;
    visitInputs([&](const LinkInput& input) {
        changed |= count >= cachedLinkInputs_.size() || !(cachedLinkInputs_[count] == input);
        ++count;
    });
    if (!changed && count == cachedLinkInputs_.size()) return cachedLinkGroups_;
    cachedLinkInputs_.clear();
    visitInputs([&](const LinkInput& input) { cachedLinkInputs_.push_back(input); });
    auto& groups = cachedLinkGroups_;
    groups.clear();
    const auto groupFor = [&](Vec3 color) -> LinkGroup& {
        const auto found = std::ranges::find_if(groups, [&](const LinkGroup& group) {
            return sameColor(group.color, color);
        });
        if (found != groups.end()) {
            return *found;
        }
        return groups.emplace_back(LinkGroup { .color = color });
    };
    for (const Puzzle::LinkColor& plate : document_.linkColors) {
        groupFor(plate.color).pressurePlates.push_back(plate.cell);
    }
    for (const Puzzle::Gate& gate : document_.gates) {
        if (gate.enemyGate) continue;
        groupFor(gate.color).gates.push_back(gate.cell);
    }
    for (const Puzzle::Rotator& rotator : document_.rotators) {
        groupFor(rotator.color).rotators.push_back(rotator.cell);
    }
    for (const Puzzle::LockPlate& lockPlate : document_.lockPlates) {
        groupFor(lockPlate.color).lockPlates.push_back(lockPlate.cell);
    }
    for (const Puzzle::Minecart& minecart : document_.minecarts) {
        groupFor(minecart.color).minecarts.push_back(minecart.cell);
    }
    for (const Puzzle::Piston& piston : document_.pistons) {
        groupFor(piston.color).pistons.push_back(piston.cell);
    }
    for (const Puzzle::Portal& portal : document_.portals) {
        groupFor(portal.color).portals.push_back(portal.cell);
    }
    for (const Puzzle::ObjectLink& object : document_.objectLinks) {
        groupFor(object.color).objects.push_back(object.cell);
    }
    return groups;
}

const std::vector<std::optional<Puzzle::MinecartRoute>>&
PuzzleEditor::minecartRoutesView() const
{
    if (document_.minecarts.empty()) {
        cachedRouteMinecarts_.clear();
        cachedMinecartRoutes_.clear();
        return cachedMinecartRoutes_;
    }
    if (cachedRouteLayers_ == document_.layers && cachedRoutePlates_ == document_.plates &&
        cachedRouteMinecarts_ == document_.minecarts) {
        return cachedMinecartRoutes_;
    }
    cachedRouteLayers_ = document_.layers;
    cachedRoutePlates_ = document_.plates;
    cachedRouteMinecarts_ = document_.minecarts;
    cachedMinecartRoutes_.clear();
    cachedMinecartRoutes_.reserve(document_.minecarts.size());
    const auto railAt = [this](GridPosition3 cell) {
        if (const auto plate = documentPlateAt(cell)) return *plate;
        if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
            cell.z >= static_cast<int>(document_.layers.size())) return TileType::Air;
        const auto& layer = document_.layers[static_cast<std::size_t>(cell.z)];
        if (cell.y >= static_cast<int>(layer.size()) ||
            cell.x >= static_cast<int>(layer[static_cast<std::size_t>(cell.y)].size())) {
            return TileType::Air;
        }
        return charToTileType(layer[static_cast<std::size_t>(cell.y)]
            [static_cast<std::size_t>(cell.x)]).value_or(TileType::Air);
    };
    for (const auto& cart : document_.minecarts) {
        try {
            cachedMinecartRoutes_.push_back(Puzzle::buildMinecartRoute(
                cart, railAt, "puzzle editor debug view"));
        } catch (const std::runtime_error&) {
            // An unfinished track has no route until another edit changes it.
            cachedMinecartRoutes_.push_back(std::nullopt);
        }
    }
    return cachedMinecartRoutes_;
}

bool PuzzleEditor::setLinkColor(GridPosition3 cell, Vec3 color)
{
    const auto validColor = [](float component) {
        return std::isfinite(component) && component >= 0.0f &&
            component <= 1.0f;
    };
    if (!validColor(color.x) || !validColor(color.y) || !validColor(color.z)) {
        document_.status = "Link colors must be between zero and one.";
        return false;
    }
    const auto tileAt = [&](GridPosition3 position) {
        if (position.x < 0 || position.y < 0 || position.z < 0 ||
            position.z >= static_cast<int>(document_.layers.size()) ||
            position.y >= static_cast<int>(
                document_.layers[static_cast<std::size_t>(position.z)].size()) ||
            position.x >= static_cast<int>(
                document_.layers[static_cast<std::size_t>(position.z)]
                    [static_cast<std::size_t>(position.y)].size())) {
            return TileType::Air;
        }
        return charToTileType(
            document_.layers[static_cast<std::size_t>(position.z)]
                [static_cast<std::size_t>(position.y)]
                [static_cast<std::size_t>(position.x)]).value_or(TileType::Air);
    };
    const bool movableObject = tileTypeIsMovableObject(tileAt(cell));
    const std::optional<Vec3> current = movableObject
        ? objectLinkColorAt(cell)
        : linkColorAt(cell);
    const bool unlinkedObject = movableObject && !current;
    const bool unlinkedPortal =
        !movableObject && tileTypeIsPortal(tileAt(cell)) && !current;
    if (!current && !unlinkedObject && !unlinkedPortal) {
        document_.status =
            "Only signal sources, devices and movable objects have link colors.";
        return false;
    }
    if (current && sameColor(*current, color)) {
        return false;
    }
    auto before = captureBeforeDocumentChange();
    if (unlinkedPortal) {
        document_.portals.push_back({ .cell = cell, .color = color });
        std::ranges::sort(document_.portals, {}, [](const auto& portal) {
            return std::array { portal.cell.z, portal.cell.y, portal.cell.x };
        });
    }
    if (unlinkedObject) {
        document_.objectLinks.push_back({ .cell = cell, .color = color });
        std::ranges::sort(document_.objectLinks, {}, [](const auto& link) {
            return std::array { link.cell.z, link.cell.y, link.cell.x };
        });
    }
    const auto recolor = [&](auto& records) {
        for (auto& record : records) {
            if (record.cell == cell) {
                record.color = color;
            }
        }
    };
    if (movableObject) {
        // A movable can stand on a linkable plate at the same cell. The brush
        // targets the visible object, so do not silently recolor what is
        // underneath it.
        recolor(document_.objectLinks);
    } else {
        recolor(document_.linkColors);
        recolor(document_.gates);
        recolor(document_.rotators);
        recolor(document_.pistons);
        recolor(document_.lockPlates);
        recolor(document_.minecarts);
        recolor(document_.portals);
    }
    const std::size_t linkedPlates = linkedPressurePlates(color).size();
    const std::size_t linkedObjects = std::ranges::count_if(
        document_.objectLinks,
        [&](const Puzzle::ObjectLink& object) {
            return sameColor(object.color, color);
        });
    document_.status = "Recolored; that color now groups " +
        std::to_string(linkedPlates) + " signal source" +
        (linkedPlates == 1 ? "" : "s") + " and " +
        std::to_string(linkedObjects) + " movable object" +
        (linkedObjects == 1 ? "" : "s") + ".";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::paintLinkColorAt(GridPosition3 pickedCell)
{
    const auto occupied = [&](int z) {
        return charToTileType(
                   document_.layers[static_cast<std::size_t>(z)]
                                   [static_cast<std::size_t>(pickedCell.y)]
                                   [static_cast<std::size_t>(pickedCell.x)])
                   .value_or(TileType::Air) != TileType::Air;
    };
    if (pickedCell.x < 0 || pickedCell.y < 0 ||
        pickedCell.x >= static_cast<int>(documentWidth()) ||
        pickedCell.y >= static_cast<int>(documentHeight())) {
        return false;
    }
    std::optional<GridPosition3> target;
    for (int z = static_cast<int>(documentDepth()) - 1; z >= 0; --z) {
        if (document_.layerLocked && z != document_.activeLayer) {
            continue;
        }
        if (occupied(z)) {
            target = GridPosition3 { pickedCell.x, pickedCell.y, z };
            break;
        }
    }
    const bool movableObject = target && tileTypeIsMovableObject(
        charToTileType(
            document_.layers[static_cast<std::size_t>(target->z)]
                [static_cast<std::size_t>(target->y)]
                [static_cast<std::size_t>(target->x)]).value_or(TileType::Air));
    const bool portal = target &&
        tileTypeIsPortal(documentPlateAt(*target).value_or(TileType::Air));
    if (!target || (!linkColorAt(*target) && !movableObject && !portal)) {
        document_.status =
            "The link-color brush paints pressure plates, buttons, levers, gates, rotators, lock plates, pistons, "
            "minecarts, portals and movable objects.";
        return false;
    }
    return setLinkColor(*target, activeLinkColor_);
}

bool PuzzleEditor::recolorLinkGroup(Vec3 from, Vec3 to)
{
    if (sameColor(from, to)) {
        return false;
    }
    auto before = captureBeforeDocumentChange();
    bool changed = false;
    const auto recolor = [&](auto& records) {
        for (auto& record : records) {
            if (sameColor(record.color, from)) {
                if constexpr (requires { record.enemyGate; }) {
                    if (record.enemyGate) continue;
                }
                record.color = to;
                changed = true;
            }
        }
    };
    const bool merges = std::ranges::any_of(
        linkGroups(),
        [&](const LinkGroup& group) { return sameColor(group.color, to); });
    recolor(document_.linkColors);
    recolor(document_.gates);
    recolor(document_.rotators);
    recolor(document_.pistons);
    recolor(document_.lockPlates);
    recolor(document_.minecarts);
    recolor(document_.objectLinks);
    recolor(document_.portals);
    if (!changed) {
        return false;
    }
    if (sameColor(activeLinkColor_, from)) {
        activeLinkColor_ = to;
    }
    document_.status = merges
        ? "Merged two link groups."
        : "Recolored a link group.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::setElevatorLevels(std::size_t index, std::vector<int> levels)
{
    if (index >= document_.elevators.size()) {
        return false;
    }
    const Puzzle::Elevator& current = document_.elevators[index];
    if (auto error = elevatorRouteError(levels, current.cell.z, 0, documentDepth()); !error.empty()) {
        document_.status = std::move(error);
        return false;
    }
    if (levels == current.levels) {
        return false;
    }
    auto before = captureBeforeDocumentChange();
    document_.elevators[index].levels = std::move(levels);
    document_.status = "Updated elevator stops.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::setGateStartOpen(std::size_t index, bool startOpen)
{
    if (index >= document_.gates.size() ||
        document_.gates[index].startOpen == startOpen) {
        return false;
    }
    auto before = captureBeforeDocumentChange();
    document_.gates[index].startOpen = startOpen;
    document_.status = startOpen
        ? "Gate now starts open and closes when its plates are pressed."
        : "Gate now starts closed and opens when its plates are pressed.";
    if (document_.gates[index].enemyGate) {
        document_.status = startOpen
            ? "Enemy gate opens while enemies remain and closes when all are defeated."
            : "Enemy gate closes while enemies remain and opens when all are defeated.";
    }
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::setLockPlateStartEnabled(std::size_t index, bool startEnabled)
{
    if (index >= document_.lockPlates.size() ||
        document_.lockPlates[index].startEnabled == startEnabled) {
        return false;
    }
    auto before = captureBeforeDocumentChange();
    document_.lockPlates[index].startEnabled = startEnabled;
    document_.status = startEnabled
        ? "Lock Plate starts enabled and releases units when its plates are pressed."
        : "Lock Plate starts disabled and locks units when its plates are pressed.";
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::setMinecartInitialDirection(
    std::size_t index, uint8_t direction)
{
    if (index >= document_.minecarts.size() || direction > 3) {
        return false;
    }
    Puzzle::Minecart& minecart = document_.minecarts[index];
    const TileType stop = documentPlateAt(minecart.cell).value_or(TileType::Air);
    if (!tileTypeIsRailStop(stop) ||
        (railConnectionMask(stop) &
            static_cast<uint8_t>(1U << direction)) == 0) {
        document_.status =
            "The minecart direction must follow one of its stop rail's two exits.";
        return false;
    }
    if (minecart.initialDirection == direction) {
        return false;
    }
    auto before = captureBeforeDocumentChange();
    minecart.initialDirection = direction;
    document_.status = "Updated minecart route direction.";
    recordDocumentChange(std::move(before));
    return true;
}

Puzzle::Definition PuzzleEditor::linkedDefinition(const Puzzle::Definition& authored) const
{
    Puzzle::Definition definition = authored;
    if (explicitLinkEditing_) {
        return definition;
    }
    // The export contains explicit device links. Link colors are only saved
    // for signal sources that still have no device to supply their color.
    std::size_t unlinkedCount = 0;
    for (const Puzzle::LinkColor& plate : authored.linkColors) {
        bool linked = false;
        forEachLinkedDevice(definition, [&](auto& device) {
            if (sameColor(plate.color, device.color)) {
                device.pressurePlates.push_back(plate.cell);
                linked = true;
            }
        });
        if (!linked) {
            definition.linkColors[unlinkedCount++] = plate;
        }
    }
    definition.linkColors.resize(unlinkedCount);
    return definition;
}

bool PuzzleEditor::editingOverworld() const
{
    if (document_.draftOverworldScreen) return true;
    if (document_.loadedPath.empty()) {
        return false;
    }
    return loadedOverworldScreen().has_value() || loadedScreen_.composedOverworld;
}

std::optional<OverworldScreenId> PuzzleEditor::overworldScreenId() const
{
    return document_.draftOverworldScreen
        ? document_.draftOverworldScreen : loadedOverworldScreen();
}

bool PuzzleEditor::dirty() const
{
    return documentDirty(document_);
}

bool PuzzleEditor::hasUnsavedDocuments() const
{
    return dirty() || std::ranges::any_of(drafts_, [this](const auto& draft) {
        return documentDirty(draft.second.document);
    });
}

bool PuzzleEditor::hasInProgressDraft(
    const std::filesystem::path& path) const
{
    const std::filesystem::path key = draftKey(path);
    if (key.empty()) {
        return false;
    }
    if (draftKey(document_.loadedPath) == key) {
        return dirty();
    }
    const auto draft = drafts_.find(key);
    return draft != drafts_.end() && documentDirty(draft->second.document);
}

const std::filesystem::path& PuzzleEditor::documentPath() const
{
    return document_.filePath;
}

const std::filesystem::path& PuzzleEditor::loadedDocumentPath() const
{
    return document_.loadedPath;
}

const std::filesystem::path& PuzzleEditor::browserRoot() const
{
    return document_.browserRoot;
}

const std::filesystem::path& PuzzleEditor::sourceCampaignRoot() const
{
    return document_.sourceCampaignRoot;
}

const std::filesystem::path& PuzzleEditor::runtimeCampaignRoot() const
{
    return document_.runtimeCampaignRoot;
}

void PuzzleEditor::clearStatus()
{
    document_.status.clear();
}

const std::string& PuzzleEditor::status() const
{
    return document_.status;
}

std::optional<OverworldScreenId> PuzzleEditor::loadedOverworldScreen() const
{
    LoadedScreen& known = loadedScreen_;
    const auto layoutTime = [](const std::filesystem::path& layout) {
        std::error_code error;
        const auto time = std::filesystem::last_write_time(layout, error);
        return error ? std::filesystem::file_time_type::min() : time;
    };
    const bool samePaths = known.valid &&
        known.document.native() == document_.loadedPath.native() &&
        known.browserRoot.native() == document_.browserRoot.native() &&
        known.sourceRoot.native() == document_.sourceCampaignRoot.native();
    if (samePaths && layoutTime(known.layouts[0]) == known.layoutTimes[0] &&
        layoutTime(known.layouts[1]) == known.layoutTimes[1]) {
        return known.screen;
    }
    known.valid = false;
    known.document = document_.loadedPath;
    known.browserRoot = document_.browserRoot;
    known.sourceRoot = document_.sourceCampaignRoot;
    known.layouts = { known.browserRoot / "overworld/layout.json",
        known.sourceRoot / "overworld/layout.json" };
    // The times are read before the layouts, so a write in between shows as a
    // change on the next call.
    known.layoutTimes = { layoutTime(known.layouts[0]), layoutTime(known.layouts[1]) };
    known.screen = overworldScreenIdForPath(known.document);
    known.composedOverworld = known.document.filename() == "overworld.scr";
    known.valid = true;
    return known.screen;
}

std::optional<OverworldScreenId> PuzzleEditor::overworldScreenIdForPath(
    const std::filesystem::path& path) const
{
    SOKOBAN_PROFILE_SCOPE("Editor.Resolve overworld screen");
    if (path.empty()) {
        return std::nullopt;
    }
    const std::filesystem::path normalizedPath = normalizedAbsolutePath(path);
    for (const std::filesystem::path& root : {
             document_.browserRoot,
             document_.sourceCampaignRoot }) {
        // Puzzle documents cannot belong to a composed overworld. This query
        // is used throughout the editor UI; avoid reopening and parsing the
        // layout for each palette button and each gameplay frame.
        if (!pathStartsWith(normalizedPath,
                normalizedAbsolutePath(root / "overworld"))) {
            continue;
        }
        const std::filesystem::path layoutPath = root / "overworld/layout.json";
        if (!std::filesystem::is_regular_file(layoutPath)) {
            continue;
        }
        try {
            SOKOBAN_PROFILE_SCOPE("Editor.Parse overworld layout");
            const OverworldLayout layout = loadOverworldLayout(layoutPath);
            for (const OverworldScreenSpec& screen : layout.screens) {
                if (normalizedAbsolutePath(root / "overworld" / screen.file) ==
                    normalizedPath) {
                    return screen.id;
                }
            }
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

void PuzzleEditor::newDocument(int width, int height, bool recordHistory)
{
    setGroundAssignmentPainting(false);
    document_.selectedGroundRock.reset();
    auto before = recordHistory ? captureBeforeDocumentChange() : std::nullopt;
    pendingMove_.reset();
    width = std::max(width, 1);
    height = std::max(height, 1);

    Puzzle::Definition definition {
        .layers = {
            std::vector<std::string>(
                static_cast<std::size_t>(height),
                std::string(static_cast<std::size_t>(width), tileTypeToChar(TileType::Ground))),
            std::vector<std::string>(
                static_cast<std::size_t>(height),
                std::string(static_cast<std::size_t>(width), tileTypeToChar(TileType::Air))),
        },
    };
    definition.layers[1].front().front() = tileTypeToChar(TileType::Rogue);
    static_cast<Puzzle::Definition&>(document_) = std::move(definition);
    document_.selectedDecoration.reset();
    document_.selectedSelector.reset();
    // A new document has no saved identity, so it has
    // no splat map of its own and previews the shared fallback.
    document_.loadedPath.clear();
    document_.draftOverworldScreen.reset();
    document_.identity = ++documentSequence_;
    document_.requestedWidth = width;
    document_.requestedHeight = height;
    document_.activeLayer = 1;
    document_.playingDraft = false;
    document_.editingDocument = true;
    document_.status = "Created new puzzle.";
    if (recordHistory) {
        recordDocumentChange(std::move(before));
    }
}

void PuzzleEditor::resizeDocument(int width, int height, bool recordHistory)
{
    (void)resizeDocument(BoardResize { .size = { width, height } }, recordHistory);
}

bool PuzzleEditor::resizeDocument(
    BoardResize board, bool recordHistory, const GroundMaskLoader& loadMask)
{
    const int width = board.size.x = std::max(board.size.x, 1);
    const int height = board.size.y = std::max(board.size.y, 1);
    if (editingOverworld() &&
        (board.origin != GridPosition {} ||
         width != static_cast<int>(documentWidth()) ||
         height != static_cast<int>(documentHeight()))) {
        document_.status =
            "Overworld screen dimensions are fixed by layout.json.";
        return false;
    }
    auto before = recordHistory ? captureBeforeDocumentChange() : std::nullopt;

    const bool shifts = board.origin != GridPosition {};
    auto resizedMaps = document_.groundSplats;
    if (resizedMaps.empty() && shifts && loadMask) resizedMaps.push_back(defaultGroundSplat());
    for (auto& map : resizedMaps) {
        // A map that is still the shared texture covers the board from its
        // first cell. It only needs a copy of its own when that cell moves.
        if (!map.paintedMask && (!shifts || !loadMask)) continue;
        if (!GroundBlendMask::supportsBoardDimensions(width, height)) {
            document_.status = "The resized board exceeds the blend mask size limit.";
            return false;
        }
        std::optional<SplatCanvas> canvas;
        if (map.paintedMask) {
            canvas = SplatCanvas::fromImage(map.paintedMask.image());
        } else if (const auto image = loadMask(map.mask)) {
            canvas = SplatCanvas::fromImage(*image);
        }
        if (!canvas) {
            document_.status = "Could not load blend mask " + map.mask + ".";
            return false;
        }
        // New cells are blank in a painted map. A shared texture is drawn
        // with its edge there, and goes on looking like that.
        const std::optional<uint8_t> fill = map.paintedMask ? std::optional<uint8_t>(0) : std::nullopt;
        if (canvas->resizeToBoard(width, height, fill, board.origin))
            map.paintedMask = GroundBlendMask::fromImage(canvas->toImage());
    }
    document_.groundSplats = std::move(resizedMaps);
    for (size_t layerIndex = 0; layerIndex < document_.layers.size(); ++layerIndex) {
        const char fill = layerIndex == 0
            ? tileTypeToChar(TileType::Ground)
            : tileTypeToChar(TileType::Air);
        const auto& rows = document_.layers[layerIndex];
        std::vector<std::string> resized(
            static_cast<size_t>(height),
            std::string(static_cast<size_t>(width), fill));
        for (int y = 0; y < height; ++y) {
            const int sourceY = y + board.origin.y;
            if (sourceY < 0 || sourceY >= static_cast<int>(rows.size())) continue;
            const std::string& source = rows[static_cast<size_t>(sourceY)];
            const int first = std::max(board.origin.x, 0);
            const int last = std::min(board.origin.x + width, static_cast<int>(source.size()));
            if (first >= last) continue;
            std::copy(source.begin() + first, source.begin() + last,
                resized[static_cast<size_t>(y)].begin() + (first - board.origin.x));
        }
        document_.layers[layerIndex] = std::move(resized);
    }

    const auto crop = [&](auto& records) {
        std::erase_if(records, [&](const auto& record) { return !board.contains(record.cell); });
    };
    const auto selectedSelector = document_.selectedSelector
        ? std::optional(document_.selectors[*document_.selectedSelector].cell) : std::nullopt;
    crop(document_.selectors);
    if (selectedSelector) {
        const auto kept = std::ranges::find(document_.selectors, *selectedSelector, &Puzzle::PuzzleSelector::cell);
        if (kept == document_.selectors.end()) document_.selectedSelector.reset();
        else document_.selectedSelector = static_cast<std::size_t>(kept - document_.selectors.begin());
    }
    crop(document_.lecterns);
    crop(document_.groundPaint);
    crop(document_.tileRotations);
    crop(document_.fences);
    cropLinkedRecords(document_.gates, board);
    cropLinkedRecords(document_.rotators, board);
    cropLinkedRecords(document_.pistons, board);
    cropLinkedRecords(document_.lockPlates, board);
    crop(document_.elevators);
    cropLinkedRecords(document_.minecarts, board);
    crop(document_.portals);
    crop(document_.plates);
    crop(document_.linkColors);
    crop(document_.objectLinks);
    if (shifts) translateRecords(document_, -board.origin.x, -board.origin.y);

    document_.requestedWidth = width;
    document_.requestedHeight = height;
    document_.status = "Resized board.";
    if (recordHistory) {
        recordDocumentChange(std::move(before));
    }
    return true;
}

void PuzzleEditor::addLayerAbove()
{
    insertLayerAt(document_.activeLayer + 1, "Added layer above.");
}

void PuzzleEditor::addLayerBelow()
{
    insertLayerAt(document_.activeLayer, "Added layer below.");
}

void PuzzleEditor::insertLayerAt(int insertionIndex, const char* status)
{
    auto before = captureBeforeDocumentChange();
    const int width = std::max(document_.requestedWidth, 1);
    const int height = std::max(document_.requestedHeight, 1);
    insertionIndex = std::clamp(
        insertionIndex,
        0,
        static_cast<int>(document_.layers.size()));
    if (document_.waterLayer &&
        *document_.waterLayer >= static_cast<uint32_t>(insertionIndex)) {
        ++*document_.waterLayer;
    }
    if (document_.zoom) {
        // A layer below the framed box moves it up; one inside it grows it.
        BoardZoom& zoom = *document_.zoom;
        if (zoom.cell.z >= insertionIndex) ++zoom.cell.z;
        else if (zoom.cell.z + static_cast<int>(zoom.depth) > insertionIndex) ++zoom.depth;
    }
    document_.layers.insert(
        document_.layers.begin() + insertionIndex,
        std::vector<std::string>(
            static_cast<size_t>(height),
            std::string(static_cast<size_t>(width), tileTypeToChar(TileType::Air))));
    for (Puzzle::Decoration& decoration : document_.decorations) {
        if (decoration.position.z >= static_cast<float>(insertionIndex)) {
            decoration.position.z += 1.0f;
        }
    }
    for (Puzzle::PuzzleSelector& selector : document_.selectors) {
        if (selector.cell.z >= insertionIndex) {
            ++selector.cell.z;
        }
    }
    for (Puzzle::Lectern& lectern : document_.lecterns) {
        if (lectern.cell.z >= insertionIndex) ++lectern.cell.z;
    }
    shiftLinkedRecordsForInsertedLayer(document_.gates, insertionIndex);
    shiftLinkedRecordsForInsertedLayer(document_.rotators, insertionIndex);
    shiftLinkedRecordsForInsertedLayer(document_.pistons, insertionIndex);
    shiftLinkedRecordsForInsertedLayer(document_.lockPlates, insertionIndex);
    for (auto& elevator : document_.elevators) {
        if (elevator.cell.z >= insertionIndex) ++elevator.cell.z;
        for (int& stop : elevator.levels) {
            if (stop >= insertionIndex) ++stop;
        }
    }
    shiftLinkedRecordsForInsertedLayer(document_.minecarts, insertionIndex);
    for (Puzzle::Plate& plate : document_.plates) {
        if (plate.cell.z >= insertionIndex) {
            ++plate.cell.z;
        }
    }
    for (Puzzle::LinkColor& plate : document_.linkColors) {
        if (plate.cell.z >= insertionIndex) {
            ++plate.cell.z;
        }
    }
    for (Puzzle::Portal& portal : document_.portals) {
        if (portal.cell.z >= insertionIndex) {
            ++portal.cell.z;
        }
    }
    for (Puzzle::ObjectLink& link : document_.objectLinks) {
        if (link.cell.z >= insertionIndex) {
            ++link.cell.z;
        }
    }
    for (Puzzle::GroundPaint& paint : document_.groundPaint) {
        if (paint.cell.z >= insertionIndex) ++paint.cell.z;
    }
    for (Puzzle::TileRotation& rotation : document_.tileRotations) {
        if (rotation.cell.z >= insertionIndex) ++rotation.cell.z;
    }
    for (Puzzle::Fence& fence : document_.fences) {
        if (fence.cell.z >= insertionIndex) ++fence.cell.z;
    }
    document_.activeLayer = insertionIndex;
    document_.status = status;
    recordDocumentChange(std::move(before));
}

void PuzzleEditor::deleteActiveLayer()
{
    if (document_.layers.size() <= 1) {
        document_.status = "A board must contain at least one layer.";
        return;
    }

    auto before = captureBeforeDocumentChange();
    const uint32_t deletedLayer =
        static_cast<uint32_t>(document_.activeLayer);
    if (document_.waterLayer == deletedLayer) {
        document_.waterLayer.reset();
    } else if (document_.waterLayer &&
               *document_.waterLayer > deletedLayer) {
        --*document_.waterLayer;
    }
    if (document_.zoom) {
        BoardZoom& zoom = *document_.zoom;
        const int removed = static_cast<int>(deletedLayer);
        if (zoom.cell.z > removed) --zoom.cell.z;
        else if (zoom.cell.z + static_cast<int>(zoom.depth) > removed && zoom.depth > 1) --zoom.depth;
    }
    document_.layers.erase(document_.layers.begin() + document_.activeLayer);
    std::erase_if(document_.decorations, [&](Puzzle::Decoration& decoration) {
        if (decoration.position.z >= static_cast<float>(deletedLayer + 1)) {
            decoration.position.z -= 1.0f;
            return false;
        }
        return decoration.position.z >= static_cast<float>(deletedLayer);
    });
    document_.selectedDecoration.reset();
    std::erase_if(
        document_.selectors,
        [&](Puzzle::PuzzleSelector& selector) {
            if (selector.cell.z == static_cast<int>(deletedLayer)) {
                return true;
            }
            if (selector.cell.z > static_cast<int>(deletedLayer)) {
                --selector.cell.z;
            }
            return false;
        });
    if (document_.selectedSelector &&
        *document_.selectedSelector >= document_.selectors.size()) {
        document_.selectedSelector.reset();
    }
    std::erase_if(document_.lecterns, [&](Puzzle::Lectern& lectern) {
        if (lectern.cell.z == static_cast<int>(deletedLayer)) return true;
        if (lectern.cell.z > static_cast<int>(deletedLayer)) --lectern.cell.z;
        return false;
    });
    std::erase_if(document_.groundPaint, [&](Puzzle::GroundPaint& paint) {
        if (paint.cell.z == static_cast<int>(deletedLayer)) return true;
        if (paint.cell.z > static_cast<int>(deletedLayer)) --paint.cell.z;
        return false;
    });
    std::erase_if(document_.tileRotations, [&](Puzzle::TileRotation& rotation) {
        if (rotation.cell.z == static_cast<int>(deletedLayer)) return true;
        if (rotation.cell.z > static_cast<int>(deletedLayer)) --rotation.cell.z;
        return false;
    });
    std::erase_if(document_.fences, [&](Puzzle::Fence& fence) {
        if (fence.cell.z == static_cast<int>(deletedLayer)) return true;
        if (fence.cell.z > static_cast<int>(deletedLayer)) --fence.cell.z;
        return false;
    });
    removeLinkedRecordLayer(document_.gates, static_cast<int>(deletedLayer));
    removeLinkedRecordLayer(document_.pistons, static_cast<int>(deletedLayer));
    removeLinkedRecordLayer(
        document_.rotators, static_cast<int>(deletedLayer));
    removeLinkedRecordLayer(
        document_.lockPlates, static_cast<int>(deletedLayer));
    std::erase_if(document_.elevators, [&](Puzzle::Elevator& elevator) {
        const int removed = static_cast<int>(deletedLayer);
        if (elevator.cell.z == removed) return true;
        if (elevator.cell.z > removed) --elevator.cell.z;
        if (documentDepth() == 1) {
            // No second stop is possible. Keep a unit standing over the lift.
            const auto cell = elevator.cell;
            if (tileTypeIsElevator(authoredTileAt(cell))) {
                document_.layers[cell.z][cell.y][cell.x] = tileTypeToChar(TileType::Air);
                setTileRotation(cell, 0);
            }
            return true;
        }
        const int last = static_cast<int>(documentDepth()) - 1;
        for (int& stop : elevator.levels) {
            if (stop == removed) {
                // Retain the nearest surviving landing in the same direction
                // when possible, otherwise put it on the other side.
                stop = removed > elevator.cell.z ? std::min(removed, last) : std::max(removed - 1, 0);
                if (stop == elevator.cell.z) stop = stop == 0 ? 1 : stop - 1;
            } else if (stop > removed) {
                --stop;
            }
        }
        return false;
    });
    removeLinkedRecordLayer(
        document_.minecarts, static_cast<int>(deletedLayer));
    std::erase_if(document_.plates, [&](Puzzle::Plate& plate) {
        if (documentDepth() == 1 && tileTypeIsElevator(plate.tile)) return true;
        if (plate.cell.z == static_cast<int>(deletedLayer)) {
            return true;
        }
        if (plate.cell.z > static_cast<int>(deletedLayer)) {
            --plate.cell.z;
        }
        return false;
    });
    std::erase_if(document_.linkColors, [&](Puzzle::LinkColor& plate) {
        if (plate.cell.z == static_cast<int>(deletedLayer)) {
            return true;
        }
        if (plate.cell.z > static_cast<int>(deletedLayer)) {
            --plate.cell.z;
        }
        return false;
    });
    std::erase_if(document_.portals, [&](Puzzle::Portal& portal) {
        if (portal.cell.z == static_cast<int>(deletedLayer)) {
            return true;
        }
        if (portal.cell.z > static_cast<int>(deletedLayer)) {
            --portal.cell.z;
        }
        return false;
    });
    std::erase_if(document_.objectLinks, [&](Puzzle::ObjectLink& link) {
        if (link.cell.z == static_cast<int>(deletedLayer)) {
            return true;
        }
        if (link.cell.z > static_cast<int>(deletedLayer)) {
            --link.cell.z;
        }
        return false;
    });
    document_.activeLayer = std::min(
        document_.activeLayer,
        static_cast<int>(document_.layers.size()) - 1);
    document_.status = "Deleted layer.";
    recordDocumentChange(std::move(before));
}

PuzzleEditor::SaveResult PuzzleEditor::saveLoadedDocument()
{
    endStroke();
    if (document_.loadedPath.empty()) {
        document_.status =
            "This document has never been saved; enter a path and press Save.";
        return {};
    }
    const std::filesystem::path path = document_.loadedPath;
    return saveDocument(path);
}

bool PuzzleEditor::openDocument(const std::filesystem::path& path)
{
    setGroundAssignmentPainting(false);
    const std::filesystem::path targetKey = draftKey(path);
    if (targetKey.empty()) {
        document_.status = "Cannot open an empty document path.";
        return false;
    }

    const std::filesystem::path activeKey = draftKey(document_.loadedPath);
    if (activeKey == targetKey) {
        document_.filePath = path;
        document_.playingDraft = false;
        document_.editingDocument = true;
        document_.status = "Editing " + path.string();
        return true;
    }

    cacheActiveDraft();
    if (auto found = drafts_.find(targetKey); found != drafts_.end()) {
        DraftState draft = std::move(found->second);
        drafts_.erase(found);

        const std::filesystem::path sourceRoot = document_.sourceCampaignRoot;
        const std::filesystem::path runtimeRoot = document_.runtimeCampaignRoot;
        const std::filesystem::path browserRoot = document_.browserRoot;
        document_ = std::move(draft.document);
        document_.sourceCampaignRoot = sourceRoot;
        document_.runtimeCampaignRoot = runtimeRoot;
        document_.browserRoot = browserRoot;
        document_.filePath = path;
        document_.loadedPath = path;
        document_.playingDraft = false;
        document_.editingDocument = true;
        document_.status = "Restored in-progress draft " + path.string();
        editHistory_ = std::move(draft.editHistory);
        redoHistory_ = std::move(draft.redoHistory);
        decorationTransformBefore_.reset();
        pendingMove_.reset();
        draftOverworldMap_.reset();
        return true;
    }

    if (!loadDocument(path, false)) {
        // The current document is still active after a failed load. It owns
        // the transferred histories again, so remove its cached draft.
        if (auto found = drafts_.find(activeKey); found != drafts_.end()) {
            editHistory_ = std::move(found->second.editHistory);
            redoHistory_ = std::move(found->second.redoHistory);
            drafts_.erase(found);
        }
        return false;
    }
    clearHistory(editHistory_);
    clearHistory(redoHistory_);
    return true;
}

bool PuzzleEditor::loadDocument(const std::filesystem::path& path, bool recordHistory)
{
    auto before = recordHistory ? captureBeforeDocumentChange() : std::nullopt;
    pendingMove_.reset();
    std::ifstream file(path);
    if (!file) {
        document_.status = "Failed to load: " + path.string();
        return false;
    }

    std::vector<std::string> rows;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        rows.push_back(line);
    }

    Puzzle::Definition definition;
    try {
        definition = Puzzle::parseDefinition(rows, path.string());
        const bool overworld = overworldScreenIdForPath(path).has_value();
        if (!overworld) {
            expandLegacyPlayerStarts(definition);
        }
        if (overworld) {
            // The complete composed map validates the single Player tile
            // across every overworld component.
            (void)OverworldMap::load(path.parent_path());
        } else {
            (void)Puzzle::loadFromDefinition(definition, path.string());
        }
    } catch (const std::exception& error) {
        draftOverworldMap_.reset();
        document_.status = error.what();
        return false;
    }

    installDocument(std::move(definition), path);
    document_.selectedGroundRock.reset();
    if (recordHistory) {
        recordDocumentChange(std::move(before));
    }
    return true;
}

void PuzzleEditor::loadDraft(Puzzle::Definition definition)
{
    expandLegacyPlayerStarts(definition);
    installDraft(std::move(definition), std::nullopt);
    // Another board: painting starts from the rock it already has.
    document_.selectedGroundRock.reset();
}

void PuzzleEditor::loadOverworldDraft(Puzzle::Definition definition, OverworldScreenId screen)
{
    definition.character = CharacterType::Lorekeeper;
    installDraft(std::move(definition), screen);
}

void PuzzleEditor::installDraft(Puzzle::Definition definition, std::optional<OverworldScreenId> screen)
{
    const int layer = document_.activeLayer;
    installDocument(std::move(definition), {});
    document_.draftOverworldScreen = screen;
    pendingMove_.reset();
    strokeBefore_.reset();
    strokeChanges_ = 0;
    decorationTransformBefore_.reset();
    draftOverworldMap_.reset();
    setActiveLayer(layer);
    clearHistory(editHistory_);
    clearHistory(redoHistory_);
    markDraftSaved();
}

bool PuzzleEditor::removeOverworldPlayer(Puzzle::Definition& definition)
{
    return removePlayerTiles(definition.layers, definition.plates, definition.tileRotations);
}

void PuzzleEditor::markDraftSaved(const MoodLibrary* library)
{
    if (document_.loadedPath.empty()) {
        noteSavedDocument({}, library);
    }
}

void PuzzleEditor::installDocument(Puzzle::Definition definition, const std::filesystem::path& path)
{
    document_.draftOverworldScreen.reset();
    const auto [width, height] = padToRectangle(definition);
    LinkColoring coloring;
    if (explicitLinkEditing_) {
        keepExplicitLinks(definition);
    } else {
        coloring = colorLinks(definition);
    }

    std::ranges::sort(definition.fences, {}, &Puzzle::Fence::edgeKey);
    std::ranges::sort(definition.tileRotations, {}, [](const Puzzle::TileRotation& rotation) {
        return std::array { rotation.cell.z, rotation.cell.y, rotation.cell.x };
    });
    for (std::size_t z = 0; z < definition.layers.size(); ++z) {
        for (std::size_t y = 0; y < definition.layers[z].size(); ++y) {
            for (std::size_t x = 0; x < definition.layers[z][y].size(); ++x) {
                const GridPosition3 cell { static_cast<int>(x), static_cast<int>(y), static_cast<int>(z) };
                if (tileTypeIsLectern(charToTileType(definition.layers[z][y][x]).value_or(TileType::Air)) &&
                    std::ranges::find(definition.lecterns, cell, &Puzzle::Lectern::cell) == definition.lecterns.end()) {
                    definition.lecterns.push_back({ .cell = cell, .text = {} });
                }
            }
        }
    }
    static_cast<Puzzle::Definition&>(document_) = std::move(definition);
    groundAssignmentPainting_ = false;
    document_.selectedDecoration.reset();
    document_.selectedSelector.reset();
    document_.filePath = path;
    // This is the one place the in-memory document takes on a new origin by
    // reading; a browser selection deliberately does not.
    document_.loadedPath = path;
    document_.identity = ++documentSequence_;
    document_.requestedHeight = static_cast<int>(height);
    document_.requestedWidth = static_cast<int>(width);
    document_.activeLayer = 0;
    if (!path.empty()) {
        noteSavedDocument(path);
    }
    document_.playingDraft = false;
    document_.editingDocument = true;
    document_.status = path.empty() ? "Loaded draft" : "Loaded " + path.string();
    if (coloring.regrouped) {
        document_.status +=
            ". Some pressure plates drove devices with different plate "
            "lists, which link colors cannot express; they now follow their "
            "color groups. Check the links before saving.";
    } else if (coloring.recolored) {
        document_.status +=
            ". Gave its link groups distinct colors; the links are unchanged.";
    }
}

bool PuzzleEditor::reloadFromDisk()
{
    if (document_.loadedPath.empty() || dirty() || strokeBefore_ ||
        decorationTransformBefore_) {
        return false;
    }
    const std::filesystem::path path = document_.loadedPath;
    try {
        Puzzle::Definition onDisk = Puzzle::loadDefinitionFromFile(path);
        (void)padToRectangle(onDisk);
        // Compare all persisted content in its canonical serialized order.
        // The editor's own saves and reordered records must preserve history,
        // while changes to any metadata must be adopted before the next save.
        Puzzle::Definition current = documentDefinition();
        // Baked islands follow from the rest of the file. A file that
        // differs only in them is the same document with a fresher bake:
        // take the bake and keep the history.
        current.backgroundIslands = onDisk.backgroundIslands;
        if (Puzzle::serializeDefinition(onDisk) ==
            Puzzle::serializeDefinition(current)) {
            document_.backgroundIslands = onDisk.backgroundIslands;
            return false;
        }
    } catch (const std::exception&) {
        // A half-written or invalid file: keep the document until it parses.
        return false;
    }
    const bool editing = document_.editingDocument;
    const bool playing = document_.playingDraft;
    const int activeLayer = document_.activeLayer;
    if (!loadDocument(path, false)) {
        return false;
    }
    // The history described the old contents.
    clearHistory(editHistory_);
    clearHistory(redoHistory_);
    pendingMove_.reset();
    document_.editingDocument = editing;
    document_.playingDraft = playing;
    setActiveLayer(activeLayer);
    document_.status =
        "Reloaded " + path.filename().string() + " after it changed on disk.";
    return true;
}

PuzzleEditor::SaveResult PuzzleEditor::saveDocument(
    const std::filesystem::path& path)
{
    if (document_.layers.empty()) {
        document_.status = "Nothing to save.";
        return {};
    }

    const std::filesystem::path sourcePath = normalizedAbsolutePath(path);
    const bool overworld = overworldScreenIdForPath(sourcePath).has_value();
    const bool documentContainsPlayer = overworld && std::ranges::any_of(
        document_.layers,
        [](const std::vector<std::string>& layer) {
            return std::ranges::any_of(
                layer,
                [](const std::string& row) {
                    return row.find(tileTypeToChar(TileType::Player)) !=
                        std::string::npos;
                });
        });
    std::vector<std::string> serialized;
    std::optional<PuzzleId> puzzle;
    try {
        puzzle = puzzleIdFromPath(sourcePath);
        if (sourcePath.parent_path() == normalizedAbsolutePath(document_.browserRoot / "puzzles") &&
            (!puzzle || sourcePath != normalizedAbsolutePath(puzzleFilePath(document_.browserRoot, *puzzle)))) {
            throw std::runtime_error("use a canonical puzzle<N>.scr filename");
        }
        auto definition = overworld ? documentDefinition() : bakedDocumentDefinition();
        refreshBoardMood(definition.lighting, moodLibrary_);
        serialized = Puzzle::serializeDefinition(definition);
        if (!overworld) {
            const Puzzle playable = Puzzle::loadFromLines(serialized, sourcePath.string());
            if (puzzle && !playable.selectors().empty()) {
                throw std::runtime_error("puzzle selectors are only allowed in overworld content");
            }
        }
    } catch (const std::exception& exception) {
        document_.status = "Failed to save " + sourcePath.string() +
            ": " + exception.what();
        return {};
    }

    if (puzzle && sourcePath.parent_path().parent_path() == normalizedAbsolutePath(document_.browserRoot)) {
        const auto canonical = normalizedAbsolutePath(puzzleFilePath(document_.browserRoot, *puzzle));
        if (canonical != sourcePath) {
            if (!applyProjectMutation([&](const std::filesystem::path& root) {
                    writeScreenRows(puzzleFilePath(root, *puzzle), serialized);
                })) return {};
            noteSavedDocument(canonical, moodLibrary_);
            document_.status = "Saved puzzle to " + canonical.string() + ".";
            return { .outcome = SaveResult::Outcome::Saved };
        }
    }
    // A component edit can invalidate the unique Player tile, common
    // dimensions, or water metadata. Route it through the
    // same whole-project validator as topology edits so source and runtime can
    // never disagree or expose a half-valid map.
    if (overworld) {
        const std::filesystem::path projectRoot =
            normalizedAbsolutePath(document_.browserRoot);
        const std::filesystem::path relative =
            sourcePath.lexically_relative(projectRoot);
        if (relative.empty() ||
            (relative.begin() != relative.end() && *relative.begin() == "..")) {
            document_.status =
                "Overworld screen is outside the active puzzle project.";
            return {};
        }
        if (!applyProjectMutation(
                [relative, serialized, documentContainsPlayer, library = moodLibrary_](
                    const std::filesystem::path& root) {
                    if (documentContainsPlayer) {
                        const OverworldLayout layout = loadOverworldLayout(
                            root / "overworld/layout.json");
                        const std::filesystem::path current =
                            (root / relative).lexically_normal();
                        for (const OverworldScreenSpec& screen :
                             layout.screens) {
                            const std::filesystem::path other =
                                (root / "overworld" / screen.file)
                                    .lexically_normal();
                            if (other == current) {
                                continue;
                            }
                            Puzzle::Definition definition =
                                Puzzle::loadDefinitionFromFile(other);
                            const bool changed = removePlayerTiles(
                                definition.layers, definition.plates, definition.tileRotations);
                            if (changed) {
                                refreshBoardMood(definition.lighting, library);
                                writeScreenRows(
                                    other,
                                    Puzzle::serializeDefinition(definition));
                            }
                        }
                    }
                    writeScreenRows(root / relative, serialized);
                })) {
            return {};
        }
        noteSavedDocument(sourcePath, moodLibrary_);
        document_.status =
            "Saved overworld screen and validated the complete map.";
        return { .outcome = SaveResult::Outcome::Saved };
    }

    std::error_code error;
    if (sourcePath.has_parent_path()) {
        std::filesystem::create_directories(sourcePath.parent_path(), error);
        if (error) {
            document_.status = "Failed to create directories: " + error.message();
            return {};
        }
    }

    const std::string contents = screenContents(serialized);
    try {
        atomicFile::write(sourcePath, contents);
    } catch (const std::exception& exception) {
        document_.status = "Failed to save " + sourcePath.string() +
            ": " + exception.what();
        return {};
    }

    // The source is now authoritative even if refreshing its derived runtime
    // mirror fails. Keep the document dirty in that case so Save retries the
    // mirror, but accurately record where this in-memory document was saved.
    invalidateBrowserSnapshots();
    SavedDocument& saved = noteSavedDocument(sourcePath, moodLibrary_);

    const std::filesystem::path mirrorPath = runtimeMirrorPath(sourcePath);
    if (!mirrorPath.empty()) {
        ++sourcePuzzleSaveRevision_;
        saved.publicationPending = true;
        if (mirrorPath.has_parent_path()) {
            std::filesystem::create_directories(mirrorPath.parent_path(), error);
            if (error) {
                document_.status = "Saved source, but failed to create runtime mirror directories: " + error.message();
                return {
                    .outcome = SaveResult::Outcome::SourceSavedMirrorStale,
                };
            }
        }

        try {
            atomicFile::write(mirrorPath, contents);
        } catch (const std::exception& exception) {
            document_.status =
                "Saved source, but failed to update runtime mirror " +
                mirrorPath.string() + ": " + exception.what();
            return {
                .outcome = SaveResult::Outcome::SourceSavedMirrorStale,
            };
        }
        ++runtimePublicationRevision_;

        try {
            (void)refreshContentPackageIndex(
                document_.runtimeCampaignRoot.parent_path());
        } catch (const std::exception& exception) {
            document_.status =
                "Saved source and runtime mirror, but failed to refresh the "
                "runtime content index: " + std::string(exception.what());
            return {
                .outcome =
                    SaveResult::Outcome::SourceAndMirrorSavedIndexStale,
            };
        }
    }

    saved.publicationPending = false;
    document_.status = mirrorPath.empty()
        ? "Saved " + sourcePath.string()
        : "Saved " + sourcePath.string() + " and updated runtime mirror.";
    return { .outcome = SaveResult::Outcome::Saved };
}

void PuzzleEditor::addPuzzle()
{
    PuzzleId created;
    const auto rows = defaultPuzzleRows();
    if (!applyProjectMutation([&](const std::filesystem::path& root) {
            const auto active = loadPuzzleCatalog(root);
            const auto archived = std::filesystem::is_directory(root / "Deleted")
                ? loadPuzzleCatalog(root / "Deleted") : PuzzleCatalog {};
            while (active.find(created) || archived.find(created) ||
                std::filesystem::exists(root / "Deleted/retired" / std::to_string(created.value))) {
                if (created.value == std::numeric_limits<int>::max()) {
                    throw std::runtime_error("no puzzle IDs available");
                }
                ++created.value;
            }
            writeScreenRows(puzzleFilePath(root, created), rows);
        })) return;
    (void)openDocument(puzzleFilePath(document_.browserRoot, created));
    document_.status = "Added puzzle.";
}

void PuzzleEditor::renamePuzzle(const PuzzleFile& puzzle, const std::string& name)
{
    if (!isActivePuzzle(puzzle)) {
        document_.status = "Choose a puzzle from the active project.";
        return;
    }
    if (applyProjectMutation([&](const std::filesystem::path& root) {
            const auto path = puzzleFilePath(root, puzzle.id);
            if (!std::filesystem::is_regular_file(path)) throw std::runtime_error("puzzle is missing");
            writePuzzleName(path, name);
        })) {
        document_.status = name.empty() ? "Cleared puzzle name." : "Named puzzle " + name + ".";
    }
}

namespace {
void movePuzzleFiles(const std::filesystem::path& from, const std::filesystem::path& to)
{
    if (std::filesystem::exists(to) || std::filesystem::exists(puzzleMetadataPath(to))) {
        throw std::runtime_error("destination puzzle ID is already in use");
    }
    std::filesystem::create_directories(to.parent_path());
    std::filesystem::rename(from, to);
    if (std::filesystem::exists(puzzleMetadataPath(from))) {
        std::filesystem::rename(puzzleMetadataPath(from), puzzleMetadataPath(to));
    }
}
}

void PuzzleEditor::deletePuzzle(const PuzzleFile& puzzle)
{
    if (!isActivePuzzle(puzzle)) {
        document_.status = "Choose a puzzle from the active project.";
        return;
    }
    const auto archivedPath = puzzleFilePath(deletedPuzzleRoot(), puzzle.id);
    const bool loaded = draftKey(puzzle.path) == draftKey(document_.loadedPath);
    std::optional<DeletedPuzzleAssetAssociations> assets;
    PuzzleProjectStore::Mutation removeAssets;
    if (!sourceManifestPath_.empty() && normalizedAbsolutePath(document_.browserRoot) == normalizedAbsolutePath(document_.sourceCampaignRoot)) {
        removeAssets = [&](const auto& path) { removePuzzleAssetAssociations(path, puzzle.id); };
    }
    if (!applyProjectMutation([&](const std::filesystem::path& root) {
            const auto archived = puzzleFilePath(root / "Deleted", puzzle.id);
            if (removeAssets) assets = capturePuzzleAssetAssociations(sourceManifestPath_, puzzle.id);
            movePuzzleFiles(puzzleFilePath(root, puzzle.id), archived);
            if (assets) writeDeletedPuzzleAssetAssociations(archived, *assets);
            rewriteOverworldSelectors(root, [&](auto& selectors) {
                for (auto& selector : selectors) {
                    if (selector.target == puzzle.id) selector.target.reset();
                }
            });
        }, {{ puzzle.path, archivedPath, puzzle.id }}, removeAssets)) return;
    if (loaded) loadFirstAvailablePuzzle();
    document_.status = "Moved puzzle to Deleted.";
}

void PuzzleEditor::restoreDeletedPuzzle(const std::filesystem::path& path)
{
    if (!canPermanentlyDelete(path)) {
        document_.status = "Choose a puzzle from the Deleted tab.";
        return;
    }
    const auto id = *puzzleIdFromPath(path);
    const auto destination = puzzleFilePath(document_.browserRoot, id);
    std::optional<DeletedPuzzleAssetAssociations> assets;
    PuzzleProjectStore::Mutation restoreAssets;
    if (!sourceManifestPath_.empty() && normalizedAbsolutePath(document_.browserRoot) == normalizedAbsolutePath(document_.sourceCampaignRoot)) {
        restoreAssets = [&](const auto& manifest) {
            if (assets) restorePuzzleAssetAssociations(manifest, *assets);
        };
    }
    if (!applyProjectMutation([&](const std::filesystem::path& root) {
            const auto archived = puzzleFilePath(root / "Deleted", id);
            assets = readDeletedPuzzleAssetAssociations(archived);
            movePuzzleFiles(archived, puzzleFilePath(root, id));
            removeDeletedPuzzleAssetAssociations(archived);
        }, {{path, destination, std::nullopt}}, restoreAssets)) return;
    (void)openDocument(destination);
    document_.status = "Restored puzzle.";
}

bool PuzzleEditor::canPermanentlyDelete(const std::filesystem::path& path) const
{
    const auto id = puzzleIdFromPath(path);
    return id && normalizedAbsolutePath(path) == normalizedAbsolutePath(puzzleFilePath(deletedPuzzleRoot(), *id)) &&
        std::filesystem::is_regular_file(path);
}

bool PuzzleEditor::permanentlyDelete(const std::filesystem::path& path)
{
    if (!canPermanentlyDelete(path)) {
        document_.status = "Choose a puzzle from the Deleted tab.";
        return false;
    }
    const auto id = *puzzleIdFromPath(path);
    if (!applyProjectMutation([&](const std::filesystem::path& root) {
            const auto archived = puzzleFilePath(root / "Deleted", id);
            if (!std::filesystem::remove(archived)) throw std::runtime_error("puzzle is missing");
            std::filesystem::remove(puzzleMetadataPath(archived));
            removeDeletedPuzzleAssetAssociations(archived);
            // Saved progress can still refer to this ID after permanent deletion.
            const auto retired = root / "Deleted/retired";
            std::filesystem::create_directories(retired);
            atomicFile::write(retired / std::to_string(id.value), "");
        }, {{path, std::nullopt, std::nullopt}})) return false;
    document_.status = "Permanently deleted puzzle.";
    return true;
}

std::optional<PuzzleEditor::DocumentVersion> PuzzleEditor::captureBeforeDocumentChange() const
{
    return historySuppressed_ || strokeBefore_
        ? std::nullopt : std::optional<DocumentVersion>(captureDocumentSnapshot());
}

void PuzzleEditor::recordDocumentChange(std::optional<DocumentVersion> before)
{
    if (historySuppressed_) {
        return;
    }
    if (strokeBefore_) {
        // Folded into the stroke's single record by endStroke().
        ++strokeChanges_;
        return;
    }
    if (!before) {
        return;
    }
    if (static_cast<const Puzzle::Definition&>(*before) == document_ &&
        before->filePath == document_.filePath &&
        before->loadedPath == document_.loadedPath &&
        before->requestedWidth == document_.requestedWidth &&
        before->requestedHeight == document_.requestedHeight &&
        before->activeLayer == document_.activeLayer) {
        return;
    }

    EditActionRecord record {
        .before = std::move(*before),
        .after = captureDocumentSnapshot(),
        .sequence = ++historySequence_,
    };
    record.retainedBytes = recordStorageBytes(record);
    if (historyLimits_.maxRecords == 0 || record.retainedBytes > historyLimits_.maxBytes) {
        // The document changed, but retaining this transaction would exceed
        // the whole budget. Older edits cannot be undone across that gap.
        clearHistory(editHistory_);
        clearHistory(redoHistory_);
        return;
    }
    editHistory_.push_back(std::move(record));
    if (!redoHistory_.empty()) clearHistory(redoHistory_);
    trimHistory();
}

std::size_t PuzzleEditor::snapshotStorageBytes(const DocumentVersion& snapshot)
{
    std::size_t bytes = 0;
    const auto add = [&](std::size_t count, std::size_t elementBytes) {
        const auto maximum = std::numeric_limits<std::size_t>::max();
        bytes = count > maximum / elementBytes
            ? maximum : addHistoryBytes(bytes, count * elementBytes);
    };
    const auto vector = [&](const auto& values) { add(values.capacity(), sizeof(values[0])); };
    const auto string = [&](const auto& value) {
        add(value.capacity(), sizeof(value[0]));
        add(1, sizeof(value[0]));
    };
    vector(snapshot.layers);
    for (const auto& layer : snapshot.layers) {
        vector(layer);
        for (const auto& row : layer) string(row);
    }
    vector(snapshot.decorations);
    for (const auto& decoration : snapshot.decorations) string(decoration.model);
    vector(snapshot.selectors);
    vector(snapshot.lecterns);
    for (const auto& lectern : snapshot.lecterns) string(lectern.text);
    vector(snapshot.groundSplats);
    for (const auto& splat : snapshot.groundSplats) {
        string(splat.name);
        string(splat.base);
        string(splat.detail);
        string(splat.mask);
        string(splat.texture2);
        string(splat.texture3);
    }
    vector(snapshot.groundPaint);
    for (const auto& paint : snapshot.groundPaint) string(paint.splat);
    vector(snapshot.tileRotations);
    vector(snapshot.fences);
    const auto linked = [&](const auto& records) {
        vector(records);
        for (const auto& record : records) vector(record.pressurePlates);
    };
    linked(snapshot.gates);
    linked(snapshot.rotators);
    linked(snapshot.pistons);
    linked(snapshot.lockPlates);
    vector(snapshot.elevators);
    for (const auto& elevator : snapshot.elevators) vector(elevator.levels);
    linked(snapshot.minecarts);
    vector(snapshot.plates);
    vector(snapshot.objectLinks);
    vector(snapshot.portals);
    vector(snapshot.linkColors);
    vector(snapshot.linkGroupNames);
    for (const auto& group : snapshot.linkGroupNames) string(group.name);
    string(snapshot.filePath.native());
    string(snapshot.loadedPath.native());
    return bytes;
}

std::size_t PuzzleEditor::recordStorageBytes(const EditActionRecord& record)
{
    auto bytes = addHistoryBytes(sizeof(EditActionRecord), addHistoryBytes(
        snapshotStorageBytes(record.before), snapshotStorageBytes(record.after)));
    // Unchanged maps share pixels between snapshots. A brush edit retains
    // both versions until the user releases this undo/redo record.
    const auto countReplaced = [&](const DocumentVersion& from, const DocumentVersion& to) {
        for (const auto& map : from.groundSplats) {
            if (map.paintedMask && std::ranges::none_of(to.groundSplats, [&](const auto& other) {
                    return map.paintedMask.sharesImage(other.paintedMask);
                }))
                bytes = addHistoryBytes(bytes, map.paintedMask.image().rgba.size());
        }
    };
    countReplaced(record.before, record.after);
    countReplaced(record.after, record.before);
    return bytes;
}

void PuzzleEditor::applyDocumentSnapshot(const DocumentVersion& snapshot)
{
    pendingMove_.reset();
    // The seed a document's islands are arranged by is chosen once and is
    // no edit: going back to before it was chosen keeps it.
    const uint32_t islandSeed = document_.backgroundIslands.seed;
    static_cast<DocumentVersion&>(document_) = snapshot;
    if (document_.backgroundIslands.seed == 0) document_.backgroundIslands.seed = islandSeed;
    document_.playingDraft = false;
    document_.editingDocument = true;
}

Puzzle PuzzleEditor::documentToPuzzle() const
{
    return Puzzle::loadFromDefinition(
        documentDefinition(), "puzzle editor draft");
}

Puzzle::Definition PuzzleEditor::documentDefinition() const
{
    return linkedDefinition(document_);
}

std::optional<Puzzle::Definition> PuzzleEditor::definitionForDocument(
    const std::filesystem::path& path) const
{
    const std::filesystem::path key = draftKey(path);
    if (key.empty()) return std::nullopt;
    if (draftKey(document_.loadedPath) == key) return documentDefinition();
    if (const auto draft = drafts_.find(key); draft != drafts_.end()) {
        return linkedDefinition(draft->second.document);
    }
    try {
        if (std::filesystem::is_regular_file(path)) {
            return Puzzle::loadDefinitionFromFile(path);
        }
    } catch (const std::exception&) { // NOLINT(bugprone-empty-catch): falls through to the default below
        // A missing or partially written component is not a usable fallback.
    }
    return std::nullopt;
}

bool PuzzleEditor::remapGroundSplatMask(
    const std::filesystem::path& path,
    const std::optional<Puzzle::GroundSplat>& before,
    const Puzzle::GroundSplat& after)
{
    const std::filesystem::path key = draftKey(path);
    if (key.empty()) return false;
    bool changed = false;
    const auto remapSplats = [&](Puzzle::Definition& content) {
        auto& splats = content.groundSplats;
        if (!before) {
            if (splats.empty()) {
                splats.push_back(after);
                changed = true;
            }
            return;
        }
        for (Puzzle::GroundSplat& splat : splats) {
            if (splat.name == before->name && splat.base == before->base &&
                splat.detail == before->detail && splat.mask == before->mask &&
                splat.texture2 == before->texture2 && splat.texture3 == before->texture3 &&
                splat.mask != after.mask) {
                splat.mask = after.mask;
                changed = true;
            }
        }
    };
    const auto remap = [&](auto& document) {
        if (draftKey(document.loadedPath) == key) {
            remapSplats(document);
        }
    };
    const auto remapHistory = [&](EditHistory& history) {
        for (EditActionRecord& record : history) {
            remap(record.before);
            remap(record.after);
            record.retainedBytes = recordStorageBytes(record);
        }
    };
    if (auto saved = savedDocuments_.find(key); saved != savedDocuments_.end()) {
        remapSplats(saved->second.content);
    }
    remap(document_);
    remapHistory(editHistory_);
    remapHistory(redoHistory_);
    if (strokeBefore_) remap(*strokeBefore_);
    if (decorationTransformBefore_) remap(*decorationTransformBefore_);
    for (auto& [draftPath, draft] : drafts_) {
        (void)draftPath;
        remap(draft.document);
        remapHistory(draft.editHistory);
        remapHistory(draft.redoHistory);
    }
    if (changed) trimHistory();
    return changed;
}

void PuzzleEditor::selectGroundSplat(std::size_t index)
{
    if (index < document_.groundSplats.size()) {
        endStroke();
        selectedGroundSplatName_ = document_.groundSplats[index].name;
    }
}

const Puzzle::GroundSplat* PuzzleEditor::selectedGroundSplat() const
{
    const auto found = std::ranges::find(document_.groundSplats,
        selectedGroundSplatName_, &Puzzle::GroundSplat::name);
    return found != document_.groundSplats.end() ? &*found :
        document_.groundSplats.empty() ? nullptr : &document_.groundSplats.front();
}

void PuzzleEditor::setGroundAssignmentPainting(bool enabled)
{
    endStroke();
    groundAssignmentPainting_ = enabled && selectedGroundSplat();
    if (groundAssignmentPainting_) {
        document_.editingDocument = true;
        showGroundAssignmentColors_ = true;
    }
}

Puzzle::GroundSplat PuzzleEditor::defaultGroundSplat()
{
    return {
        .name = "Ground",
        .base = std::string(groundSplatBaseTextureName),
        .detail = std::string(groundSplatDetailTextureName),
        .mask = std::string(groundSplatMapTextureName),
    };
}

bool PuzzleEditor::addGroundSplat(Puzzle::GroundSplat splat)
{
    Puzzle::Definition candidate = documentDefinition();
    candidate.groundSplats.push_back(splat);
    try {
        Puzzle::validateGroundSplats(candidate, "editor ground splats");
    } catch (const std::exception& error) {
        document_.status = error.what();
        return false;
    }
    auto before = captureBeforeDocumentChange();
    document_.groundSplats.push_back(std::move(splat));
    selectedGroundSplatName_ = document_.groundSplats.back().name;
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::updateGroundSplat(std::size_t index, const Puzzle::GroundSplat& splat)
{
    if (index >= document_.groundSplats.size() || document_.groundSplats[index] == splat) return false;
    Puzzle::Definition candidate = documentDefinition();
    const std::string oldName = candidate.groundSplats[index].name;
    candidate.groundSplats[index] = splat;
    for (Puzzle::GroundPaint& paint : candidate.groundPaint) {
        if (paint.splat == oldName) paint.splat = splat.name;
    }
    try {
        Puzzle::validateGroundSplats(candidate, "editor ground splats");
    } catch (const std::exception& error) {
        document_.status = error.what();
        return false;
    }
    auto before = captureBeforeDocumentChange();
    document_.groundSplats = std::move(candidate.groundSplats);
    document_.groundPaint = std::move(candidate.groundPaint);
    if (selectedGroundSplatName_ == oldName) selectedGroundSplatName_ = splat.name;
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::removeGroundSplat(std::size_t index)
{
    if (index >= document_.groundSplats.size()) return false;
    // Keep a default for all unassigned ground. Deleting an additional map
    // returns its tiles to that default without changing their geometry.
    if (index == 0) {
        document_.status = "The first splat map is the default for unpainted ground. Edit it instead.";
        return false;
    }
    auto before = captureBeforeDocumentChange();
    const std::string name = document_.groundSplats[index].name;
    // Losing the map must not change the rock a tile stands on.
    for (std::size_t at = document_.groundPaint.size(); at-- > 0;) {
        if (document_.groundPaint[at].splat != name) continue;
        const GridPosition3 cell = document_.groundPaint[at].cell;
        const GroundRock rock = groundRockAt(cell);
        document_.groundPaint[at].splat.clear();
        assignGroundRock(document_, cell, rock);
    }
    document_.groundSplats.erase(document_.groundSplats.begin() + static_cast<std::ptrdiff_t>(index));
    recordDocumentChange(std::move(before));
    return true;
}

bool PuzzleEditor::paintGroundSplat(GridPosition3 cell)
{
    const Puzzle::GroundSplat* splat = selectedGroundSplat();
    if (!splat || cell.x < 0 || cell.y < 0 || cell.z < 0 ||
        cell.x >= static_cast<int>(documentWidth()) || cell.y >= static_cast<int>(documentHeight()) ||
        cell.z >= static_cast<int>(documentDepth()) ||
        !tileTypeHasSplatTop(charToTileType(document_.layers[static_cast<std::size_t>(cell.z)][static_cast<std::size_t>(cell.y)][static_cast<std::size_t>(cell.x)]).value_or(TileType::Air))) return false;
    const auto found = std::ranges::find(document_.groundPaint, cell, &Puzzle::GroundPaint::cell);
    const bool isDefault = splat == &document_.groundSplats.front();
    if (splat == Puzzle::groundSplatAt(document_.groundSplats, document_.groundPaint, cell)) return false;
    auto before = captureBeforeDocumentChange();
    // A map paints the top; the rock under it stays what it was.
    const GroundRock rock = groundRockAt(cell);
    if (isDefault) {
        found->splat.clear();
    } else if (found == document_.groundPaint.end()) {
        document_.groundPaint.push_back({ .cell = cell, .splat = splat->name });
    } else {
        found->splat = splat->name;
    }
    assignGroundRock(document_, cell, rock);
    recordDocumentChange(std::move(before));
    return true;
}

std::optional<Puzzle> PuzzleEditor::beginDraftPlayback(
    const OverworldMapEditor* topologyDraft,
    std::optional<GridPosition3> heroStart)
{
    endStroke();
    if (heroStart && editingOverworld()) {
        // The composed overworld has exactly one Player tile across all of
        // its screens, so relocating it would mean editing another screen.
        document_.status =
            "Play from cursor is only available on puzzles.";
        return std::nullopt;
    }
    try {
        Puzzle puzzleBoard;
        if (heroStart) {
            Puzzle::Definition definition = documentDefinition();
            if (heroStart->x < 0 || heroStart->y < 0 ||
                heroStart->x >= static_cast<int>(documentWidth()) ||
                heroStart->y >= static_cast<int>(documentHeight())) {
                document_.status = "Point at a cell on the board to play "
                                   "from the cursor.";
                return std::nullopt;
            }
            // Lift out the first hero in scan order - the one the puzzle
            // starts controlling - or use a Rogue when the draft has none.
            char hero = tileTypeToChar(TileType::Rogue);
            bool lifted = false;
            std::optional<GridPosition3> heroCell;
            for (std::size_t layerIndex = 0; layerIndex < definition.layers.size(); ++layerIndex) {
                auto& layer = definition.layers[layerIndex];
                for (std::size_t rowIndex = 0; rowIndex < layer.size(); ++rowIndex) {
                    auto& row = layer[rowIndex];
                    for (std::size_t column = 0; column < row.size(); ++column) {
                        char& tile = row[column];
                        const std::optional<TileType> type =
                            charToTileType(tile);
                        if (!lifted && type && tileTypeIsPlayerStart(*type)) {
                            hero = tile;
                            heroCell = GridPosition3 { static_cast<int>(column),
                                static_cast<int>(rowIndex), static_cast<int>(layerIndex) };
                            tile = tileTypeToChar(TileType::Air);
                            lifted = true;
                        }
                    }
                }
            }
            // The same cell a paint click would fill, judged without the
            // lifted hero so pointing at the hero's own column works.
            const auto x = static_cast<std::size_t>(heroStart->x);
            const auto y = static_cast<std::size_t>(heroStart->y);
            std::size_t z = 0;
            if (document_.layerLocked) {
                z = static_cast<std::size_t>(document_.activeLayer);
            } else {
                for (std::size_t layer = definition.layers.size(); layer > 0;
                     --layer) {
                    if (charToTileType(definition.layers[layer - 1][y][x])
                            .value_or(TileType::Air) != TileType::Air) {
                        z = layer;
                        break;
                    }
                }
            }
            while (z >= definition.layers.size()) {
                definition.layers.emplace_back(
                    documentHeight(),
                    std::string(documentWidth(), tileTypeToChar(TileType::Air)));
            }
            char& targetTile = definition.layers[z][y][x];
            if (charToTileType(targetTile).value_or(TileType::Air) !=
                TileType::Air) {
                document_.status = "The cursor cell is occupied.";
                return std::nullopt;
            }
            targetTile = hero;
            if (heroCell) {
                const auto rotation = std::ranges::find(definition.tileRotations,
                    *heroCell, &Puzzle::TileRotation::cell);
                if (rotation != definition.tileRotations.end()) {
                    rotation->cell = { static_cast<int>(x), static_cast<int>(y), static_cast<int>(z) };
                }
            }
            puzzleBoard = Puzzle::loadFromDefinition(
                definition, "puzzle editor draft (play from cursor)");
            draftOverworldMap_.reset();
        } else if (const std::optional<OverworldScreenId> screenId =
                overworldScreenId()) {
            OverworldDefinitionOverride activeDefinition {
                .screen = *screenId,
                .definition = documentDefinition(),
            };
            OverworldDraftOverride draft;
            if (topologyDraft && topologyDraft->loaded() &&
                normalizedAbsolutePath(topologyDraft->projectCampaignRoot()) ==
                    normalizedAbsolutePath(document_.browserRoot)) {
                draft = topologyDraft->draftOverride(
                    std::move(activeDefinition));
            } else {
                draft.definitions.push_back(std::move(activeDefinition));
            }
            OverworldMap map = OverworldMap::load(
                document_.browserRoot / "overworld",
                std::move(draft));
            puzzleBoard = map.board();
            draftOverworldMap_ = std::move(map);
        } else {
            puzzleBoard = documentToPuzzle();
            draftOverworldMap_.reset();
        }
        setPlayingDraft(true);
        document_.status = draftOverworldMap_
            ? "Playing composed overworld draft; selectors are disabled."
            : heroStart ? "Playing editor draft from the cursor."
                        : "Playing editor draft.";
        return puzzleBoard;
    } catch (const std::exception& error) {
        draftOverworldMap_.reset();
        document_.status = error.what();
        return std::nullopt;
    }
}

PuzzleEditor::DocumentVersion PuzzleEditor::captureDocumentSnapshot() const
{
    return document_;
}

std::filesystem::path PuzzleEditor::runtimeMirrorPath(const std::filesystem::path& sourcePath) const
{
    const std::filesystem::path normalizedSourceRoot = normalizedAbsolutePath(document_.sourceCampaignRoot);
    const std::filesystem::path normalizedSourcePath = normalizedAbsolutePath(sourcePath);
    if (!pathStartsWith(normalizedSourcePath, normalizedSourceRoot)) {
        return {};
    }

    const std::filesystem::path relativePath = normalizedSourcePath.lexically_relative(normalizedSourceRoot);
    if (relativePath.empty()) {
        return {};
    }

    return normalizedAbsolutePath(document_.runtimeCampaignRoot / relativePath);
}

std::filesystem::path PuzzleEditor::deletedPuzzleRoot() const
{
    return document_.browserRoot / "Deleted";
}

bool PuzzleEditor::isActivePuzzle(const PuzzleFile& puzzle) const
{
    if (puzzle.id.value < 0 || !std::filesystem::is_regular_file(puzzle.path)) return false;
    const auto active = collectPuzzles();
    const auto entry = std::ranges::find(active, puzzle.id, &PuzzleFile::id);
    return entry != active.end() && draftKey(entry->path) == draftKey(puzzle.path);
}

std::vector<PuzzleEditor::PuzzleFile> PuzzleEditor::collectPuzzles() const
{
    SOKOBAN_PROFILE_SCOPE("Editor.Scan puzzles");
    if (!std::filesystem::is_directory(document_.browserRoot)) return {};
    return loadPuzzleCatalog(document_.browserRoot).puzzles;
}

std::vector<PuzzleEditor::PuzzleFile> PuzzleEditor::collectDeletedPuzzles() const
{
    if (!std::filesystem::is_directory(deletedPuzzleRoot() / "puzzles")) return {};
    return loadPuzzleCatalog(deletedPuzzleRoot()).puzzles;
}

void PuzzleEditor::invalidateBrowserSnapshots() const
{
    // Keep the vectors intact: UI commands can invalidate while iterating a
    // listing. Rebuild lazily at the next presentation read.
    activeBrowserSnapshot_.valid = false;
    deletedBrowserSnapshot_.valid = false;
}

bool PuzzleEditor::browserSnapshotStale(BrowserSnapshot& snapshot,
    bool deleted, std::chrono::steady_clock::time_point now) const
{
    if (snapshot.valid && now - snapshot.refreshedAt < browserRefreshInterval) return false;
    snapshot.refreshedAt = now;
    if (!snapshot.listing || snapshot.browserRoot.native() != document_.browserRoot.native()) {
        snapshot.browserRoot = document_.browserRoot;
        snapshot.listing.emplace(deleted ? deletedPuzzleRoot() : snapshot.browserRoot, true);
        snapshot.valid = false;
    }
    if (snapshot.listing->refresh()) snapshot.valid = false;
    // A renamed puzzle is an edit of its metadata, which its folder's time
    // does not show.
    std::uint64_t contents = snapshot.listing->files().size();
    for (const auto& file : snapshot.listing->files()) {
        std::error_code error;
        const auto time = std::filesystem::last_write_time(file, error);
        const auto size = std::filesystem::file_size(file, error);
        for (const std::uint64_t value : {
                 static_cast<std::uint64_t>(time.time_since_epoch().count()),
                 static_cast<std::uint64_t>(size) }) {
            contents = (contents ^ value) * 1099511628211ULL;
        }
    }
    if (contents != snapshot.contents) snapshot.valid = false;
    snapshot.contents = contents;
    return !snapshot.valid;
}

const std::vector<PuzzleEditor::PuzzleFile>& PuzzleEditor::puzzleBrowserSnapshot(
    std::chrono::steady_clock::time_point now) const
{
    auto& snapshot = activeBrowserSnapshot_;
    if (browserSnapshotStale(snapshot, false, now)) {
        snapshot.puzzles = collectPuzzles();
        snapshot.valid = true;
    }
    return snapshot.puzzles;
}

const std::vector<PuzzleEditor::PuzzleFile>& PuzzleEditor::deletedPuzzleBrowserSnapshot(
    std::chrono::steady_clock::time_point now) const
{
    auto& snapshot = deletedBrowserSnapshot_;
    if (browserSnapshotStale(snapshot, true, now)) {
        SOKOBAN_PROFILE_SCOPE("Editor.Scan deleted directories");
        snapshot.puzzles = collectDeletedPuzzles();
        snapshot.valid = true;
    }
    return snapshot.puzzles;
}

std::string PuzzleEditor::selectorTargetLabel(
    const Puzzle::PuzzleSelector& selector,
    const std::vector<PuzzleFile>& puzzles)
{
    std::string label;
    appendSelectorTargetLabel(label, selector, puzzles);
    return label;
}

void PuzzleEditor::appendSelectorTargetLabel(std::string& label,
    const Puzzle::PuzzleSelector& selector,
    const std::vector<PuzzleFile>& puzzles)
{
    if (selector.draftName) {
        label += *selector.draftName;
    } else if (selector.draftId) {
        label += "Saved Maker puzzle";
    } else if (!selector.target) {
        label += "Unassigned";
    } else {
        const auto puzzle = std::ranges::find(puzzles, *selector.target, &PuzzleFile::id);
        if (puzzle != puzzles.end() && !puzzle->name.empty()) {
            label += puzzle->name;
            return;
        }
        label += puzzle == puzzles.end() ? "Missing Puzzle " : "Puzzle ";
        label += std::to_string(selector.target->value);
    }
}

std::vector<std::string> PuzzleEditor::defaultPuzzleRows() const
{
    const int width = std::max(document_.requestedWidth, 1);
    const int height = std::max(document_.requestedHeight, 1);
    Puzzle::LayerRows layers {
        std::vector<std::string>(
            static_cast<size_t>(height),
            std::string(static_cast<size_t>(width), tileTypeToChar(TileType::Ground))),
        std::vector<std::string>(
            static_cast<size_t>(height),
            std::string(static_cast<size_t>(width), tileTypeToChar(TileType::Air))),
    };
    layers[1][static_cast<size_t>(height / 2)][static_cast<size_t>(width / 2)] =
        tileTypeToChar(TileType::Rogue);
    return Puzzle::serializeLayerRows(layers);
}

void PuzzleEditor::applyPuzzleFileRemaps(
    const PuzzleFileRemaps& remaps)
{
    const auto remapPath = [&](std::filesystem::path& path) {
        if (path.empty()) {
            return;
        }
        const std::filesystem::path normalizedPath =
            normalizedAbsolutePath(path);
        const auto remap = std::ranges::find_if(
            remaps,
            [&](const PuzzleFileRemap& candidate) {
                return normalizedAbsolutePath(candidate.sourcePath) ==
                    normalizedPath;
            });
        if (remap == remaps.end()) {
            return;
        }
        path = remap->destinationPath
            ? normalizedAbsolutePath(*remap->destinationPath)
            : std::filesystem::path {};
    };
    const auto remapContent = [&](Puzzle::Definition& content) {
        for (auto& selector : content.selectors) {
            if (selector.target && std::ranges::any_of(remaps, [&](const auto& remap) {
                    return selector.target == remap.unassignedPuzzle;
                })) selector.target.reset();
        }
    };
    const auto remapDocument = [&](auto& document) {
        remapContent(document);
        remapPath(document.filePath);
        remapPath(document.loadedPath);
    };
    const auto remapHistory = [&](EditHistory& history) {
        for (EditActionRecord& record : history) {
            remapDocument(record.before);
            remapDocument(record.after);
            record.retainedBytes = recordStorageBytes(record);
        }
    };

    remapDocument(document_);
    remapHistory(editHistory_);
    remapHistory(redoHistory_);
    if (decorationTransformBefore_) {
        remapDocument(*decorationTransformBefore_);
    }
    if (strokeBefore_) {
        remapDocument(*strokeBefore_);
    }

    std::map<std::filesystem::path, SavedDocument> remappedSavedDocuments;
    for (auto& [path, saved] : savedDocuments_) {
        auto remappedPath = path;
        remapPath(remappedPath);
        if (!remappedPath.empty()) {
            remapContent(saved.content);
            remappedSavedDocuments.insert_or_assign(std::move(remappedPath), std::move(saved));
        }
    }
    savedDocuments_ = std::move(remappedSavedDocuments);

    std::map<std::filesystem::path, DraftState> remappedDrafts;
    for (auto& entry : drafts_) {
        DraftState& draft = entry.second;
        remapDocument(draft.document);
        remapHistory(draft.editHistory);
        remapHistory(draft.redoHistory);
        const std::filesystem::path remappedKey =
            draftKey(draft.document.loadedPath);
        if (!remappedKey.empty()) {
            remappedDrafts.insert_or_assign(remappedKey, std::move(draft));
        }
    }
    drafts_ = std::move(remappedDrafts);
    trimHistory();
}

bool PuzzleEditor::applyProjectMutation(
    const PuzzleProjectStore::Mutation& mutation,
    const PuzzleFileRemaps& fileRemaps,
    const PuzzleProjectStore::Mutation& manifestMutation)
{
    std::optional<std::filesystem::path> runtimeRoot;
    if (normalizedAbsolutePath(document_.browserRoot) ==
        normalizedAbsolutePath(document_.sourceCampaignRoot)) {
        runtimeRoot = document_.runtimeCampaignRoot;
    }

    std::optional<PuzzleProjectStore::ManifestTransaction> companion;
    if (manifestMutation && !sourceManifestPath_.empty()) {
        std::optional<std::filesystem::path> runtimeManifest;
        if (runtimeRoot && !runtimeManifestPath_.empty()) {
            runtimeManifest = runtimeManifestPath_;
        }
        companion = PuzzleProjectStore::ManifestTransaction {
            .sourcePath = sourceManifestPath_,
            .runtimePath = runtimeManifest,
            .mutation = manifestMutation,
        };
    }

    auto remaps = fileRemaps;
    const PuzzleProjectStore::Result result = PuzzleProjectStore::transact(
        document_.browserRoot,
        runtimeRoot,
        [&](const std::filesystem::path& root) {
            // This transaction also converts imported campaign files to canonical puzzle paths.
            // Retain any unsaved documents and their history at the published locations.
            for (const auto& original : collectPuzzles()) {
                const auto canonical = puzzleFilePath(document_.browserRoot, original.id);
                if (draftKey(original.path) != draftKey(canonical) &&
                    std::ranges::none_of(remaps, [&](const auto& entry) {
                        return draftKey(entry.sourcePath) == draftKey(original.path);
                    })) {
                    remaps.push_back({ original.path, canonical, std::nullopt });
                }
            }
            mutation(root);
        },
        companion);
    invalidateBrowserSnapshots();
    if (!result.succeeded) {
        document_.status = result.originalsPreserved
            ? "Project change failed; original files were preserved: " +
                result.message
            : "Project change failed and rollback was incomplete; backups "
                "were retained: " + result.message;
        return false;
    }
    if (runtimeRoot) {
        ++runtimePublicationRevision_;
    }
    if (!remaps.empty()) {
        // The source/runtime transaction has committed, so paths now identify
        // their new archive locations. Remap the active document/history
        // directly; a subsequent switch caches that remapped identity.
        endStroke();
        applyPuzzleFileRemaps(remaps);
    }
    return true;
}

void PuzzleEditor::loadFirstAvailablePuzzle()
{
    const auto puzzles = collectPuzzles();
    if (!puzzles.empty()) {
        (void)openDocument(puzzles.front().path);
    } else {
        cacheActiveDraft();
        document_.filePath.clear();
        newDocument(document_.requestedWidth, document_.requestedHeight, false);
        clearHistory(editHistory_);
        clearHistory(redoHistory_);
    }
}

} // namespace sokoban
