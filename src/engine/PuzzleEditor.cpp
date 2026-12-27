#include "engine/PuzzleEditor.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/EditorParts.hpp"
#include "engine/Lookup.hpp"
#include "engine/Paths.hpp"
#include "engine/Profiler.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <string>
#include <system_error>
#include <utility>

namespace sokoban {
namespace {

// Quarter turns after `more` further ones, in either direction.
uint32_t turned(uint32_t quarterTurns, int more)
{
    return static_cast<uint32_t>((static_cast<int>(quarterTurns) + more % 4 + 4) % 4);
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
    document_.browserRoot = documentKey(sourceCampaignRoot);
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
    clearHistory();
    discardStroke();
    drafts_.clear();
    pendingMove_.reset();
    // Start the recent strip with the default brush so slot 1 is useful
    // before anything has been chosen from the palette.
    noteRecentTile(document_.selectedTile);
}

void PuzzleEditor::setPlayingDraft(bool playingDraft)
{
    document_.playingDraft = playingDraft;
    if (playingDraft) {
        document_.editingDocument = false;
        pendingMove_.reset();
    } else {
        draftOverworldMap_.reset();
    }
}

void PuzzleEditor::setEditingDocument(bool editingDocument)
{
    document_.editingDocument = editingDocument;
    if (editingDocument) document_.playingDraft = false;
    else pendingMove_.reset();
}

// The document's settings.

void PuzzleEditor::setRequestedSize(int width, int height)
{
    document_.requestedWidth = std::max(width, 1);
    document_.requestedHeight = std::max(height, 1);
}

void PuzzleEditor::setWaterLayer(std::optional<uint32_t> layer)
{
    if (layer && *layer >= document_.layers.size()) {
        document_.status = "Water layer must refer to an existing layer.";
        return;
    }
    if (document_.waterLayer == layer) return;
    edit(layer ? "Water enabled on layer " + std::to_string(*layer + 1) + "." : "Water disabled.",
        [&] { document_.waterLayer = layer; });
}

template <class Setting>
void PuzzleEditor::changeSetting(std::optional<Setting> Puzzle::Definition::* setting,
    const std::optional<Setting>& value, const SettingStatus& status)
{
    if (value && !value->valid()) document_.status = status.invalid;
    else if (document_.*setting != value) {
        edit(value ? status.updated : status.reset, [&] { document_.*setting = value; });
    }
}

void PuzzleEditor::setCameraAngles(std::optional<CameraAngles> angles)
{
    changeSetting(&Puzzle::Definition::cameraAngles, angles,
        { .invalid = "Camera tilt must be 0 to 89 degrees and rotation -180 to 180 degrees.",
            .updated = "Camera updated.", .reset = "Camera reset to default." });
}

void PuzzleEditor::setZoom(std::optional<BoardZoom> zoom)
{
    changeSetting(&Puzzle::Definition::zoom, zoom,
        { .invalid = "Invalid zoom.", .updated = "Zoom updated.", .reset = "Zoom reset to automatic." });
}

void PuzzleEditor::setLighting(std::optional<BoardLighting> lighting)
{
    changeSetting(&Puzzle::Definition::lighting, lighting,
        { .invalid = "Invalid lighting.", .updated = "Lighting updated.",
            .reset = "Lighting reset to default." });
}

void PuzzleEditor::setWaterLook(std::optional<BoardWater> water)
{
    changeSetting(&Puzzle::Definition::waterLook, water,
        { .invalid = "Invalid water.", .updated = "Water updated.", .reset = "Water reset to default." });
}

void PuzzleEditor::setWeather(std::optional<BoardWeather> weather)
{
    changeSetting(&Puzzle::Definition::weather, weather,
        { .invalid = "Invalid weather.", .updated = "Weather updated.", .reset = "Weather cleared." });
}

void PuzzleEditor::setLevelType(LevelType type)
{
    if (document_.levelType == type) return;
    edit(type == LevelType::Grounded ? "Level is grounded: no sky is drawn." : "Level is floating.",
        [&] { document_.levelType = type; });
}

void PuzzleEditor::setIslandBiome(IslandBiome biome)
{
    if (document_.islandBiome == biome) return;
    edit("Islands: " + std::string(islandBiomeName(biome)) + ".", [&] { document_.islandBiome = biome; });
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
    const TileType start = startTileForCharacter(character);
    // Only the generic start needs the board to say who it is.
    const auto generic = start == TileType::Player ? std::optional { character } : std::nullopt;
    auto before = captureBeforeDocumentChange();
    bool changed = document_.character != generic;
    document_.character = generic;
    authored::forEachCell(document_.layers, [&](GridPosition3, char& symbol) {
        const auto tile = charToTileType(symbol).value_or(TileType::Air);
        if (!tileTypeIsPlayerStart(tile) || tile == start) return;
        symbol = tileTypeToChar(start);
        changed = true;
    });
    if (!changed) return;
    document_.status = "All placed heroes changed to " + std::string(characterTypeName(character)) + ".";
    recordDocumentChange(std::move(before));
}

CharacterType PuzzleEditor::character() const
{
    if (editingOverworld()) return CharacterType::Lorekeeper;
    const auto generic = document_.character.value_or(CharacterType::Rogue);
    for (const auto& layer : document_.layers) {
        for (const std::string& row : layer) {
            for (const char symbol : row) {
                const auto tile = charToTileType(symbol).value_or(TileType::Air);
                if (tileTypeIsPlayerStart(tile)) return characterForStartTile(tile, generic);
            }
        }
    }
    return generic;
}

BoardZoom PuzzleEditor::automaticZoom() const
{
    return Puzzle::automaticZoom(document_).value_or(BoardZoom {});
}

// The active layer.

uint32_t PuzzleEditor::activeLayer() const
{
    return static_cast<uint32_t>(std::max(document_.activeLayer, 0));
}

void PuzzleEditor::setActiveLayer(int layer)
{
    layer = std::clamp(layer, 0, std::max(static_cast<int>(documentDepth()) - 1, 0));
    if (layer == document_.activeLayer) return;
    (void)endSelectedDecorationTransform();
    document_.activeLayer = layer;
}

void PuzzleEditor::stepActiveLayer(int delta)
{
    setActiveLayer(document_.activeLayer + delta);
    document_.status = "Active layer " + std::to_string(document_.activeLayer + 1) + " of " +
        std::to_string(documentDepth()) +
        (document_.layerLocked ? "." : ". Lock the layer to paint only on it.");
}

void PuzzleEditor::setLayerLocked(bool locked)
{
    if (locked != document_.layerLocked) (void)endSelectedDecorationTransform();
    document_.layerLocked = locked;
}

void PuzzleEditor::toggleLayerLock()
{
    setLayerLocked(!document_.layerLocked);
    document_.status = document_.layerLocked
        ? "Edits locked to layer " + std::to_string(document_.activeLayer + 1) + "."
        : "Layer lock off.";
}

// The tools and their brushes.

void PuzzleEditor::cycleTool()
{
    // In the order of the enumerators.
    constexpr std::array<std::string_view, 4> names {
        "Tiles", "Mesh Decorations", "Tile Decorations", "Selectors" };
    const std::size_t available = editingOverworld() ? names.size() : names.size() - 1;
    std::size_t next = static_cast<std::size_t>(document_.tool) + 1;
    if (next >= available) next = 0;
    document_.tool = static_cast<Tool>(next);
    pendingMove_.reset();
    document_.status = "Tool: " + std::string(names[next]) + ".";
}

void PuzzleEditor::setSelectedTile(TileType tile)
{
    if (document_.selectedTile != tile) document_.selectedTileQuarterTurns = 0;
    document_.selectedTile = tile;
    document_.tool = Tool::Tiles;
    noteRecentTile(tile);
}

void PuzzleEditor::rotateSelectedTile(int quarterTurns)
{
    TileType& tile = document_.selectedTile;
    if (rotateTileType(tile, 1) != tile) {
        tile = rotateTileType(tile, quarterTurns);
        document_.selectedTileQuarterTurns = 0;
    } else if (tile != TileType::Air) {
        document_.selectedTileQuarterTurns = turned(document_.selectedTileQuarterTurns, quarterTurns);
        // Half a turn leaves a wardrobe leading the same way.
        if (tileTypeIsWardrobe(tile)) document_.selectedTileQuarterTurns %= 2;
    }
    document_.status = "Rotated " + std::string(tileTypeDisplayName(tile)) + ".";
}

void PuzzleEditor::noteRecentTile(TileType tile)
{
    if (tile == TileType::Air || contains(recentTiles_, tile)) return;
    recentTiles_.insert(recentTiles_.begin(), tile);
    if (recentTiles_.size() > recentTileCapacity) recentTiles_.resize(recentTileCapacity);
}

bool PuzzleEditor::selectRecentTile(std::size_t slot)
{
    if (slot >= recentTiles_.size()) return false;
    setSelectedTile(recentTiles_[slot]);
    document_.status = "Selected " + std::string(tileTypeDisplayName(document_.selectedTile)) + ".";
    return true;
}

std::optional<GridPosition3> PuzzleEditor::topCell(GridPosition3 column,
    TileType (PuzzleEditor::*tileAt)(GridPosition3) const) const
{
    const int top = document_.layerLocked ? document_.activeLayer : static_cast<int>(documentDepth()) - 1;
    const int bottom = document_.layerLocked ? top : 0;
    for (int z = top; z >= bottom; --z) {
        const GridPosition3 cell { column.x, column.y, z };
        if ((this->*tileAt)(cell) != TileType::Air) return cell;
    }
    return std::nullopt;
}

TileType PuzzleEditor::pickableTileAt(GridPosition3 cell) const
{
    // A fence brush can pick or move its own edge over an occupied square.
    // Other brushes can still reach the unit or surface in the same cell.
    if (tileTypeIsFence(selectedTile()) && contains(fences(), Puzzle::Fence { cell, selectedTile() })) {
        return selectedTile();
    }
    const TileType tile = authoredTileAt(cell);
    if (tile != TileType::Air) return tile;
    const auto* fence = editorParts::recordAt(fences(), cell);
    return fence ? fence->tile : TileType::Air;
}

std::optional<TileType> PuzzleEditor::pickTile(GridPosition3 pickedCell)
{
    const auto cell = topCell(pickedCell, &PuzzleEditor::pickableTileAt);
    if (!cell) {
        document_.status = "Nothing to pick there.";
        return std::nullopt;
    }
    const TileType tile = pickableTileAt(*cell);
    const std::string name(tileTypeDisplayName(tile));
    setSelectedTile(tile);
    document_.status = "Picked " + name + ".";
    if (tileTypeIsFence(tile)) return tile;
    document_.selectedTileQuarterTurns = tileRotationQuarterTurns(*cell);
    if (tileTypeHasSplatTop(tile)) document_.selectedGroundRock = groundRockAt(*cell);
    // Picking a pressure plate, device, or linked movable object also picks
    // up its link color.
    if (const auto color = tileTypeIsMovableObject(tile) ? objectLinkColorAt(*cell) : linkColorAt(*cell)) {
        activeLinkColor_ = *color;
        document_.status = "Picked " + name + " and its link color.";
    }
    return tile;
}

void PuzzleEditor::setSelectedDecorationModel(std::string modelName)
{
    document_.selectedDecorationModel = std::move(modelName);
    document_.meshDecorationPlacementEnabled = true;
    document_.tool = Tool::Decorations;
}

void PuzzleEditor::setTileDecorationBrush(TileDecorations::Brush brush, bool preserveVariant)
{
    brush = TileDecorations::normalized(brush);
    if (brush.randomVariation && !preserveVariant) {
        if (document_.tileDecorationBrush.randomVariation) {
            // Style, layout, orientation and resume actions retain the next
            // variant already shown by the placement preview.
            brush.variant = document_.tileDecorationBrush.variant;
        } else {
            std::uniform_int_distribution<uint32_t> choose(0, TileDecorations::variantCount - 1);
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
    brush.quarterTurns = static_cast<uint8_t>(turned(brush.quarterTurns, quarterTurns));
    setTileDecorationBrush(brush);
}

std::string_view PuzzleEditor::selectedTileDecorationModel() const
{
    return TileDecorations::modelName(document_.tileDecorationBrush);
}

// The document's size and tiles.

uint32_t PuzzleEditor::documentWidth() const
{
    return documentHeight() == 0 ? 0U : static_cast<uint32_t>(document_.layers.front().front().size());
}

uint32_t PuzzleEditor::documentHeight() const
{
    return document_.layers.empty() ? 0U : static_cast<uint32_t>(document_.layers.front().size());
}

bool PuzzleEditor::containsRegion(GridPosition3 min, GridPosition3 max) const
{
    return min.x >= 0 && min.y >= 0 && min.z >= 0 && min.z == max.z &&
        min.x <= max.x && min.y <= max.y && std::cmp_less(max.x, documentWidth()) &&
        std::cmp_less(max.y, documentHeight()) && std::cmp_less(max.z, documentDepth());
}

bool PuzzleEditor::overBoard(GridPosition3 cell) const
{
    return cell.z >= 0 && inRectangle(xy(cell), {},
        static_cast<int>(documentWidth()), static_cast<int>(documentHeight()));
}

std::optional<TileType> PuzzleEditor::documentPlateAt(GridPosition3 cell) const
{
    if (!onBoard(cell)) return std::nullopt;
    if (const auto* covered = editorParts::recordAt(document_.plates, cell)) return covered->tile;
    const TileType tile = authoredTileAt(cell);
    return tileTypeIsPlate(tile) ? std::optional(tile) : std::nullopt;
}

uint32_t PuzzleEditor::tileRotationQuarterTurns(GridPosition3 cell) const
{
    const auto rotation = std::ranges::lower_bound(document_.tileRotations, gridOrder(cell), {},
        [](const Puzzle::TileRotation& candidate) { return gridOrder(candidate.cell); });
    return rotation != document_.tileRotations.end() && rotation->cell == cell ? rotation->quarterTurns : 0U;
}

// Which screen of the overworld the document is.

bool PuzzleEditor::editingOverworld() const
{
    if (document_.draftOverworldScreen) return true;
    if (document_.loadedPath.empty()) return false;
    return loadedOverworldScreen().has_value() || loadedScreen_.composedOverworld;
}

std::optional<OverworldScreenId> PuzzleEditor::overworldScreenId() const
{
    return document_.draftOverworldScreen ? document_.draftOverworldScreen : loadedOverworldScreen();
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
    if (samePaths) {
        // Asked many times a frame, and looking at a file's time takes longer
        // than most of what a frame does.
        const auto now = std::chrono::steady_clock::now();
        if (now - known.checkedAt < browserRefreshInterval) return known.screen;
        known.checkedAt = now;
        if (layoutTime(known.layouts[0]) == known.layoutTimes[0] &&
            layoutTime(known.layouts[1]) == known.layoutTimes[1]) {
            return known.screen;
        }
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
    known.checkedAt = std::chrono::steady_clock::now();
    known.valid = true;
    return known.screen;
}

std::optional<OverworldScreenId> PuzzleEditor::overworldScreenIdForPath(const std::filesystem::path& path) const
{
    SOKOBAN_PROFILE_SCOPE("Editor.Resolve overworld screen");
    if (path.empty()) return std::nullopt;
    for (const std::filesystem::path& root : { document_.browserRoot, document_.sourceCampaignRoot }) {
        // Puzzle documents cannot belong to a composed overworld. This query
        // is used throughout the editor UI; avoid reopening and parsing the
        // layout for each palette button and each gameplay frame.
        const std::filesystem::path folder = root / "overworld";
        if (!isInFolder(path, folder)) continue;
        const std::filesystem::path layoutPath = folder / "layout.json";
        if (!std::filesystem::is_regular_file(layoutPath)) continue;
        try {
            SOKOBAN_PROFILE_SCOPE("Editor.Parse overworld layout");
            const OverworldLayout layout = loadOverworldLayout(layoutPath);
            for (const OverworldScreenSpec& screen : layout.screens) {
                if (samePath(folder / screen.file, path)) return screen.id;
            }
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

} // namespace sokoban
