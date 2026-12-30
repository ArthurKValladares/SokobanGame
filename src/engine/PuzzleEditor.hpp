#pragma once

#include "engine/ArenaVector.hpp"
#include "engine/BoardResize.hpp"
#include "engine/FrameArray.hpp"
#include "engine/Puzzle.hpp"
#include "engine/PuzzleProjectStore.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/SourceWatcher.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/TileDecorations.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sokoban {

class OverworldMapEditor;

// Headless editor state and commands. UI layers should only read this state and
// invoke these operations; no presentation framework is required to use it.
class PuzzleEditor {
public:
    struct SaveResult {
        enum class Outcome : uint8_t {
            Failed,
            Saved,
            SourceSavedMirrorStale,
            SourceAndMirrorSavedIndexStale,
        };

        Outcome outcome = Outcome::Failed;

        [[nodiscard]] bool succeeded() const noexcept
        {
            return outcome == Outcome::Saved;
        }

        [[nodiscard]] bool sourceSaved() const noexcept
        {
            return outcome != Outcome::Failed;
        }

        [[nodiscard]] bool mirrorStale() const noexcept
        {
            return outcome == Outcome::SourceSavedMirrorStale;
        }

        // Preserve the existing if/CHECK calling convention while allowing
        // callers that handle partial saves to inspect the exact outcome.
        operator bool() const noexcept { return succeeded(); }
    };

    enum class Tool : uint8_t {
        Tiles,
        Decorations,
        TileDecorations,
        Selectors,
    };

    // Movement is tool-independent: selectors carry extra assignment data,
    // but participate in picking and placement like other authored objects.
    struct MoveObject {
        enum class Kind : uint8_t {
            Tile,
            PuzzleSelector,
        };

        Kind kind = Kind::Tile;
        GridPosition3 source;
        TileType tile = TileType::Air;
        uint32_t selectorId = 0;
    };

    using PuzzleFile = PuzzleCatalog::Entry;

    void initialize(
        const std::filesystem::path& sourceCampaignRoot,
        const std::filesystem::path& runtimeCampaignRoot,
        PuzzleId currentPuzzle,
        const std::filesystem::path& sourceManifestPath = {},
        const std::filesystem::path& runtimeManifestPath = {});

    void setPlayingDraft(bool playingDraft);
    [[nodiscard]] bool playingDraft() const { return document_.playingDraft; }
    void setEditingDocument(bool editingDocument);
    [[nodiscard]] bool editingDocument() const { return document_.editingDocument; }
    void markDraftSolved() { document_.status = "Draft solved."; }

    void setRequestedSize(int width, int height);
    [[nodiscard]] int requestedWidth() const { return document_.requestedWidth; }
    [[nodiscard]] int requestedHeight() const { return document_.requestedHeight; }
    void setActiveLayer(int layer);
    // PageUp/PageDown: moves the active layer and reports it in status().
    void stepActiveLayer(int delta);
    void setWaterLayer(std::optional<uint32_t> layer);
    void setCameraAngles(std::optional<CameraAngles> angles);
    // The size the board is framed at. Without one it is framed automatically.
    void setZoom(std::optional<BoardZoom> zoom);
    void setLighting(std::optional<BoardLighting> lighting);
    void setWaterLook(std::optional<BoardWater> water);
    void setWeather(std::optional<BoardWeather> weather);
    void setMoodLibrary(const MoodLibrary* library) { moodLibrary_ = library; }
    void setLevelType(LevelType type);
    void setIslandBiome(IslandBiome biome);
    // Places the islands under a Floating level (render/BackgroundIslandBake.hpp):
    // given the level and the seed its arrangement keeps, returns its
    // islands, or nothing when the level cannot be baked. The editor has no
    // asset manifest of its own, so whoever owns it supplies this. Without
    // one, a document keeps the islands it was loaded with.
    using BackgroundIslandBaker = std::function<
        std::optional<std::vector<BackgroundIsland>>(const Puzzle::Definition&, uint32_t seed)>;
    void setBackgroundIslandBaker(BackgroundIslandBaker baker) { islandBaker_ = std::move(baker); }
    // The seed the document's islands are arranged by, chosen now if it has
    // none yet. Choosing one is not an edit.
    [[nodiscard]] uint32_t backgroundIslandSeed();
    void setCharacter(CharacterType character);
    void setLayerLocked(bool locked);
    // The L shortcut; reports the new state in status().
    void toggleLayerLock();
    void setShowOverworldNeighbors(bool show) { showOverworldNeighbors_ = show; }
    void setSelectedTile(TileType tile);
    void rotateSelectedTile(int quarterTurns = 1);
    [[nodiscard]] uint32_t selectedTileQuarterTurns() const { return document_.selectedTileQuarterTurns; }
    [[nodiscard]] uint32_t tileRotationQuarterTurns(GridPosition3 cell) const;
    [[nodiscard]] const std::vector<Puzzle::TileRotation>& tileRotations() const { return document_.tileRotations; }
    // The rock painted ground and cliff tiles take. Until one is chosen, new
    // tiles follow the rock of the splat map they land on.
    void setSelectedGroundRock(GroundRock rock) { document_.selectedGroundRock = rock; }
    [[nodiscard]] GroundRock selectedGroundRock() const;
    [[nodiscard]] GroundRock groundRockAt(GridPosition3 cell) const;
    // Gives every placed ground tile, or every cliff tile, the selected rock.
    bool applySelectedGroundRock(bool cliffs);
    void setTool(Tool tool) { document_.tool = tool; }
    // Tiles -> Decorations -> TileDecorations -> Selectors (overworld only) -> Tiles.
    void cycleTool();
    // Recently chosen tiles, newest first. A tile keeps its slot until newer
    // choices push it out, so number-key shortcuts stay stable while you
    // alternate between tiles already in the list.
    static constexpr std::size_t recentTileCapacity = 9;
    [[nodiscard]] const std::vector<TileType>& recentTiles() const { return recentTiles_; }
    [[nodiscard]] bool selectRecentTile(std::size_t slot);
    // Eyedropper: selects the tile shown in the picked column (or on the
    // active layer when the layer is locked). Returns the picked tile.
    std::optional<TileType> pickTile(GridPosition3 pickedCell);
    void setSelectedDecorationModel(std::string modelName);
    // Transferring a live brush between Maker screens preserves its already
    // chosen random preview rather than rolling another variant.
    void setTileDecorationBrush(TileDecorations::Brush brush,
        bool preserveVariant = false);
    void rotateTileDecorationBrush(int quarterTurns = 1);
    [[nodiscard]] const TileDecorations::Brush& tileDecorationBrush() const { return document_.tileDecorationBrush; }
    [[nodiscard]] std::string_view selectedTileDecorationModel() const;
    [[nodiscard]] bool decorationToolActive() const;
    [[nodiscard]] bool placingDecoration() const;
    // Both the rendered ghost and the placement command use this transform.
    [[nodiscard]] std::optional<Puzzle::Decoration> decorationPlacementPreview(
        GridPosition3 surfaceCell) const;
    // All new meshes in the placement, including a fence's section endpoints.
    // Fence pivots belong to the supporting wall's base layer. Unlocked picks
    // name its top surface; a locked pick names the active wall layer itself.
    [[nodiscard]] std::vector<Puzzle::Decoration> decorationPlacementPreviews(
        GridPosition3 surfaceCell) const;
    void selectDocument(const std::filesystem::path& path);
    [[nodiscard]] bool setBrowserRoot(const std::filesystem::path& path);

    void newDocument(int width, int height, bool recordHistory = true);
    // Resizes from the right and bottom edges.
    void resizeDocument(int width, int height, bool recordHistory = true);
    using GroundMaskLoader = std::function<std::optional<ImageData>(std::string_view)>;
    // Resizes from any edges. Everything on the cells that stay moves with
    // them. When the board's first cell changes, ground that is still blended
    // by a texture from the manifest gets a copy of it that moved too, which
    // takes `loadMask`; without one such ground keeps the texture in place.
    // That includes the ground of a board with no blend of its own.
    // False, with the reason in status(), when the board stays as it was.
    bool resizeDocument(BoardResize board, bool recordHistory = true, const GroundMaskLoader& loadMask = {});
    void addLayerAbove() { insertLayerAt(document_.activeLayer + 1, "Added layer above."); }
    void addLayerBelow() { insertLayerAt(document_.activeLayer, "Added layer below."); }
    void deleteActiveLayer();
    // Opens a path for editing without discarding unsaved work in the current
    // path. Returning to a previously opened dirty path restores its draft
    // and its document-local undo history.
    [[nodiscard]] bool openDocument(const std::filesystem::path& path);
    [[nodiscard]] bool loadDocument(const std::filesystem::path& path, bool recordHistory = true);
    // Adopt a parsed, standalone draft even when it is still unplayable.
    void loadDraft(Puzzle::Definition definition);
    // Installs a private component copied from Maker's in-memory world draft.
    void loadOverworldDraft(Puzzle::Definition definition, OverworldScreenId screen);
    // Track the saved contents of a standalone draft without binding a path.
    void markDraftSaved(const MoodLibrary* library = nullptr);
    [[nodiscard]] SaveResult saveDocument(const std::filesystem::path& path);
    // The loaded file changed outside the editor (a text editor, a merge).
    // Reloads it when there are no unsaved edits, and clears the history,
    // which described the old contents. Returns whether it reloaded; the
    // editor's own saves never trigger a reload.
    [[nodiscard]] bool reloadFromDisk();
    // Ctrl+S: saves back to the file the document was loaded from. A new,
    // never-saved document has no such file and needs an explicit path.
    [[nodiscard]] SaveResult saveLoadedDocument();
    [[nodiscard]] Puzzle::Definition documentDefinition() const;
    // The document as it is written and played: documentDefinition() with
    // its islands baked afresh, which the document then keeps. Baking is
    // not an edit: it leaves the undo history and the saved state alone.
    // An overworld screen is returned as it is; the overworld has no bake.
    [[nodiscard]] Puzzle::Definition bakedDocumentDefinition();
    // Active and parked drafts take precedence over their saved component.
    [[nodiscard]] std::optional<Puzzle::Definition> definitionForDocument(
        const std::filesystem::path& path) const;
    // Rebase a persisted mask migration through drafts and their histories
    // without saving unrelated work or adding an editor undo step. No before
    // splat means the document used the implicit legacy ground splat.
    bool remapGroundSplatMask(
        const std::filesystem::path& path,
        const std::optional<Puzzle::GroundSplat>& before,
        const Puzzle::GroundSplat& after);
    [[nodiscard]] const std::vector<Puzzle::GroundSplat>& groundSplats() const { return document_.groundSplats; }
    [[nodiscard]] const std::vector<Puzzle::GroundPaint>& groundPaint() const { return document_.groundPaint; }
    // What a board without a ground blend of its own is drawn with.
    [[nodiscard]] static Puzzle::GroundSplat defaultGroundSplat();
    bool addGroundSplat(Puzzle::GroundSplat splat);
    bool updateGroundSplat(std::size_t index, const Puzzle::GroundSplat& splat);
    bool removeGroundSplat(std::size_t index);
    bool paintGroundSplat(GridPosition3 cell);
    void selectGroundSplat(std::size_t index);
    // The first map until another is chosen. Nothing without one.
    [[nodiscard]] std::optional<std::size_t> selectedGroundSplatIndex() const;
    [[nodiscard]] const Puzzle::GroundSplat* selectedGroundSplat() const;
    void setGroundAssignmentPainting(bool enabled);
    [[nodiscard]] bool groundAssignmentPainting() const { return groundAssignmentPainting_; }
    [[nodiscard]] bool& showGroundAssignmentColors() { return showGroundAssignmentColors_; }
    [[nodiscard]] bool showGroundAssignmentColors() const { return showGroundAssignmentColors_; }
    [[nodiscard]] Puzzle documentToPuzzle() const;
    // `heroStart`, when given, is a picked board cell: playback moves the
    // draft's first hero start to the placement cell above it (puzzle
    // screens only). The document itself is not changed.
    [[nodiscard]] std::optional<Puzzle> beginDraftPlayback(
        const OverworldMapEditor* topologyDraft = nullptr,
        std::optional<GridPosition3> heroStart = std::nullopt);
    [[nodiscard]] const OverworldMap* draftOverworldMap() const
    {
        return draftOverworldMap_ ? &*draftOverworldMap_ : nullptr;
    }

    // Each returns whether the document changed.
    bool paintCell(GridPosition3 position);
    [[nodiscard]] std::optional<Puzzle::Fence> fenceToErase(GridPosition3 position) const;
    bool eraseFence(Puzzle::Fence fence);
    bool eraseCell(GridPosition3 position);
    bool setCell(GridPosition3 position, TileType tile);
    // In-place property edits preserve the stack, wiring and brush settings.
    [[nodiscard]] std::vector<TileType> tileVariants(TileType tile) const;
    // The same, in the arena if there is one.
    [[nodiscard]] FrameArray<TileType> tileVariants(TileType tile, FrameArena* arena) const;
    bool setTileVariant(GridPosition3 cell, TileType current, TileType replacement);
    bool setAuthoredTileRotation(GridPosition3 cell, uint32_t quarterTurns);
    struct RegionClipboard {
        uint32_t width = 0;
        uint32_t height = 0;

    private:
        friend class PuzzleEditor;
        GridPosition3 origin;
        uint64_t documentIdentity = 0;
        Puzzle::Definition contents;
    };

    // Rectangles include both corners and edit exactly one authored layer.
    [[nodiscard]] std::optional<RegionClipboard> copyRegion(GridPosition3 min, GridPosition3 max) const;
    bool pasteRegion(GridPosition3 origin, const RegionClipboard& clipboard);
    bool fillRegion(GridPosition3 min, GridPosition3 max, bool erase = false);
    bool floodFill(GridPosition3 cell);
    // The cells a flood fill covers: those of the same kind as `cell` that can
    // be reached from it on its layer.
    [[nodiscard]] std::vector<GridPosition3> connectedCells(GridPosition3 cell) const;
    // Returns the placement rule that would reject a paint operation, if any.
    [[nodiscard]] std::string_view tilePlacementError(GridPosition3 position, TileType tile) const;
    // Streams replace an existing water surface; lily pads occupy the empty
    // cell immediately above one. Includes implicit water-layer cells and
    // rejects horizontal expansion. Other tiles have no water placement restriction.
    [[nodiscard]] bool canPlaceWaterTile(GridPosition3 position, TileType tile) const;
    // Randomizes ground rock variants and quarter turns on every document
    // layer as one undo step, preserving tile assignments. A seed is repeatable.
    bool randomizeRocks(std::optional<uint32_t> seed = std::nullopt);
    // Randomizes each wall's stone/cliff style variants and quarter turns on
    // every layer as one undo step, preserving its family and splat assignments.
    bool randomizeWalls(std::optional<uint32_t> seed = std::nullopt);
    // Re-roll placed fence slats and posts without changing their joins or
    // orientation. All variants are changed together as one undo step.
    bool randomizeFences(std::optional<uint32_t> seed = std::nullopt);
    // A stroke groups every change made until endStroke() into one undo
    // record, so a drag that paints forty cells undoes in one step. Undo,
    // redo and document switches end an open stroke first.
    [[nodiscard]] bool beginStroke();
    // Returns whether the stroke changed the document.
    bool endStroke();
    [[nodiscard]] bool strokeActive() const { return strokeBefore_.has_value(); }
    [[nodiscard]] bool beginMove(GridPosition3 source);
    void cancelMove();
    [[nodiscard]] bool moveObject(GridPosition3 destination);
    [[nodiscard]] const std::optional<MoveObject>& pendingMove() const { return pendingMove_; }
    [[nodiscard]] GridPosition3 resolveMoveTarget(
        GridPosition3 pickedCell) const;
    [[nodiscard]] bool placeDecoration(GridPosition3 surfaceCell);
    void cancelDecorationPlacement(bool keepMeshChoice = false);
    [[nodiscard]] bool selectDecoration(std::size_t index);
    void clearDecorationSelection() { document_.selectedDecoration.reset(); }
    // A decoration belongs to the unit-height layer containing its pivot.
    // Shared by edit guards, visible lists and world picking while locked.
    [[nodiscard]] bool decorationEditable(const Puzzle::Decoration& decoration) const;
    [[nodiscard]] bool updateSelectedDecoration(
        const Puzzle::Decoration& decoration);
    // Gizmo drags preview many transforms but produce one undo record. The
    // session begins from a full document snapshot so cancellation is exact.
    [[nodiscard]] bool beginSelectedDecorationTransform();
    [[nodiscard]] bool previewSelectedDecorationTransform(
        const Puzzle::Decoration& decoration);
    [[nodiscard]] bool endSelectedDecorationTransform(bool commit = true);
    [[nodiscard]] bool transformingSelectedDecoration() const { return decorationTransformBefore_.has_value(); }
    [[nodiscard]] bool selectedDecorationTransformChanged() const;
    [[nodiscard]] bool duplicateSelectedDecoration();
    [[nodiscard]] bool deleteSelectedDecoration();
    [[nodiscard]] bool placeSelector(GridPosition3 cell);
    [[nodiscard]] bool selectSelector(std::size_t index);
    void clearSelectorSelection() { document_.selectedSelector.reset(); }
    [[nodiscard]] bool updateSelectedSelectorTarget(
        std::optional<PuzzleId> target);
    [[nodiscard]] bool deleteSelectedSelector();
    [[nodiscard]] GridPosition3 resolveEditTarget(
        GridPosition3 pickedCell,
        bool deleting,
        bool replaceLayer) const;
    // Unlocked selector clicks prefer a flag already in the picked column;
    // locked editing treats selectors like every other object on that layer.
    // Empty unlocked columns resolve to the surface placement cell.
    [[nodiscard]] GridPosition3 resolveSelectorTarget(
        GridPosition3 pickedCell) const;
    [[nodiscard]] bool tryUndoEdit();
    // Re-applies the most recently undone change. Any new edit clears the
    // redo history.
    [[nodiscard]] bool tryRedoEdit();
    [[nodiscard]] bool canUndo() const;
    [[nodiscard]] bool canRedo() const;

    // One budget covers committed undo and redo records in this document and
    // every inactive screen draft. Eviction removes the oldest undo or the
    // farthest future redo at a history boundary, preserving contiguous edits.
    // An edit too large to retain clears that document's undo/redo chain.
    struct HistoryLimits {
        std::size_t maxRecords = 128;
        std::size_t maxBytes = std::size_t { 64 } * 1024U * 1024U;
    };
    struct HistoryStats {
        std::size_t undoRecords = 0;
        std::size_t redoRecords = 0;
        // Conservative snapshot storage: record objects and owned vector,
        // string and path capacities (including small-string capacity).
        // Excludes live/draft documents, open stroke/transform rollback
        // snapshots, and deque/allocator bookkeeping.
        std::size_t retainedBytes = 0;
    };
    // Changes take effect immediately. Zero in either limit disables history.
    void setHistoryLimits(HistoryLimits limits);
    [[nodiscard]] HistoryLimits historyLimits() const { return historyLimits_; }
    [[nodiscard]] HistoryStats historyStats() const;

    void addPuzzle();
    void renamePuzzle(const PuzzleFile& puzzle, const std::string& name);
    void deletePuzzle(const PuzzleFile& puzzle);
    void restoreDeletedPuzzle(const std::filesystem::path& path);
    [[nodiscard]] bool canPermanentlyDelete(const std::filesystem::path& path) const;
    [[nodiscard]] bool permanentlyDelete(const std::filesystem::path& path);
    [[nodiscard]] std::vector<PuzzleFile> collectPuzzles() const;
    [[nodiscard]] std::vector<PuzzleFile> collectDeletedPuzzles() const;
    // Presentation listings reuse metadata between frames. Local project
    // changes invalidate immediately; external edits (including deletions)
    // become visible within this bounded refresh interval. Transactional
    // commands continue to use the fresh collect methods above.
    // References remain valid until that listing's next refresh.
    static constexpr auto browserRefreshInterval = std::chrono::milliseconds(500);
    [[nodiscard]] const std::vector<PuzzleFile>& puzzleBrowserSnapshot(
        std::chrono::steady_clock::time_point now =
            std::chrono::steady_clock::now()) const;
    [[nodiscard]] const std::vector<PuzzleFile>& deletedPuzzleBrowserSnapshot(
        std::chrono::steady_clock::time_point now =
            std::chrono::steady_clock::now()) const;
    [[nodiscard]] static std::string selectorTargetLabel(
        const Puzzle::PuzzleSelector& selector,
        const std::vector<PuzzleFile>& puzzles);
    // Adds it to `label`, for text that is written again every frame.
    static void appendSelectorTargetLabel(std::string& label,
        const Puzzle::PuzzleSelector& selector,
        const std::vector<PuzzleFile>& puzzles);

    [[nodiscard]] uint32_t documentWidth() const;
    [[nodiscard]] uint32_t documentHeight() const;
    [[nodiscard]] uint32_t documentDepth() const
    {
        return static_cast<uint32_t>(document_.layers.size());
    }
    // Whether both corners of a rectangle are on the board, on one layer.
    [[nodiscard]] bool containsRegion(GridPosition3 min, GridPosition3 max) const;
    [[nodiscard]] bool onBoard(GridPosition3 cell) const { return containsRegion(cell, cell); }
    // Whether a cell is above the board, at whatever height.
    [[nodiscard]] bool overBoard(GridPosition3 cell) const;
    [[nodiscard]] uint32_t activeLayer() const;
    [[nodiscard]] std::optional<uint32_t> waterLayer() const { return document_.waterLayer; }
    [[nodiscard]] std::optional<CameraAngles> cameraAngles() const { return document_.cameraAngles; }
    [[nodiscard]] const std::optional<BoardZoom>& zoom() const { return document_.zoom; }
    // What the board as it stands is framed at when no zoom is set.
    [[nodiscard]] BoardZoom automaticZoom() const;
    [[nodiscard]] const std::optional<BoardLighting>& lighting() const { return document_.lighting; }
    [[nodiscard]] const std::optional<BoardWater>& waterLook() const { return document_.waterLook; }
    [[nodiscard]] const std::optional<BoardWeather>& weather() const { return document_.weather; }
    [[nodiscard]] LevelType levelType() const { return document_.levelType; }
    [[nodiscard]] IslandBiome islandBiome() const { return document_.islandBiome; }
    [[nodiscard]] const BakedBackgroundIslands& backgroundIslands() const
    {
        return document_.backgroundIslands;
    }
    [[nodiscard]] uint64_t documentIdentity() const { return document_.identity; }
    [[nodiscard]] CharacterType character() const;
    [[nodiscard]] bool layerLocked() const { return document_.layerLocked; }
    [[nodiscard]] bool showOverworldNeighbors() const { return showOverworldNeighbors_; }
    [[nodiscard]] bool dirty() const { return documentDirty(document_); }
    [[nodiscard]] bool hasUnsavedDocuments() const;
    // For the files of a browser listing, every frame: takes a path as the
    // listing writes it, which is absolute and has no `.` or `..` in it.
    [[nodiscard]] bool hasInProgressDraft(
        const std::filesystem::path& path) const;
    [[nodiscard]] const Puzzle::LayerRows& documentLayers() const { return document_.layers; }
    // The whole document, saved or not. Its explicit pressure plate lists are
    // rebuilt only when it is saved: until then the link colors say what
    // drives what.
    [[nodiscard]] const Puzzle::Definition& definition() const { return document_; }
    [[nodiscard]] TileType selectedTile() const { return document_.selectedTile; }
    [[nodiscard]] Tool tool() const { return document_.tool; }
    [[nodiscard]] const std::string& selectedDecorationModel() const { return document_.selectedDecorationModel; }
    [[nodiscard]] const std::vector<Puzzle::Decoration>& decorations() const { return document_.decorations; }
    [[nodiscard]] std::optional<std::size_t> selectedDecorationIndex() const { return document_.selectedDecoration; }
    [[nodiscard]] const Puzzle::Decoration* selectedDecoration() const;
    [[nodiscard]] const std::vector<Puzzle::PuzzleSelector>& selectors() const { return document_.selectors; }
    [[nodiscard]] const std::vector<Puzzle::Lectern>& lecterns() const { return document_.lecterns; }
    [[nodiscard]] bool setLecternText(std::size_t index, std::string text);
    [[nodiscard]] std::optional<std::size_t> selectedSelectorIndex() const { return document_.selectedSelector; }
    [[nodiscard]] const Puzzle::PuzzleSelector* selectedSelector() const;
    // Gates, rotators, lock plates, minecarts and pistons of the document. In the editor a device
    // is linked to every pressure plate of its color (see linkGroups), so
    // these records carry their color but no explicit `pressurePlates`; the
    // lists are filled in from the color groups when the document becomes a
    // Puzzle or is saved.
    [[nodiscard]] const std::vector<Puzzle::Gate>& gates() const { return document_.gates; }
    [[nodiscard]] const std::vector<Puzzle::Rotator>& rotators() const { return document_.rotators; }
    [[nodiscard]] const std::vector<Puzzle::Piston>& pistons() const { return document_.pistons; }
    [[nodiscard]] const std::vector<Puzzle::LockPlate>& lockPlates() const { return document_.lockPlates; }
    [[nodiscard]] bool setLockPlateStartEnabled(std::size_t index, bool startEnabled);
    [[nodiscard]] const std::vector<Puzzle::Elevator>& elevators() const { return document_.elevators; }
    [[nodiscard]] const std::vector<Puzzle::Minecart>& minecarts() const { return document_.minecarts; }
    [[nodiscard]] const std::vector<Puzzle::ObjectLink>& objectLinks() const { return document_.objectLinks; }
    [[nodiscard]] const std::vector<Puzzle::Portal>& portals() const { return document_.portals; }
    // Plates authored beneath a unit or mirror (see Puzzle::Plate).
    [[nodiscard]] const std::vector<Puzzle::Plate>& coveredPlates() const { return document_.plates; }
    [[nodiscard]] const std::vector<Puzzle::Fence>& fences() const { return document_.fences; }
    // The plate at `cell` in the document, uncovered or beneath something.
    [[nodiscard]] std::optional<TileType> documentPlateAt(GridPosition3 cell) const;

    // Linking by color. Devices are driven by the pressure plates that share
    // their color; movable objects in a color group repeat one another's
    // successful moves. Colors match as the 8-bit RGB the picker shows.
    struct LinkGroup {
        Vec3 color {};
        std::vector<GridPosition3> pressurePlates;
        std::vector<GridPosition3> gates;
        std::vector<GridPosition3> rotators;
        std::vector<GridPosition3> lockPlates;
        std::vector<GridPosition3> minecarts;
        std::vector<GridPosition3> pistons;
        std::vector<GridPosition3> objects;
        std::vector<GridPosition3> portals;

        [[nodiscard]] bool hasDevice() const
        {
            return !gates.empty() || !rotators.empty() || !lockPlates.empty() || !minecarts.empty() || !pistons.empty();
        }
    };
    // The color newly painted pressure plates and devices take, and the color
    // assigned by the link brush to movable objects.
    [[nodiscard]] Vec3 activeLinkColor() const { return activeLinkColor_; }
    void setActiveLinkColor(Vec3 color);
    // Every pressure plate's color, in z/y/x order.
    [[nodiscard]] const std::vector<Puzzle::LinkColor>& pressurePlateColors() const { return document_.linkColors; }
    [[nodiscard]] std::optional<Vec3> objectLinkColorAt(
        GridPosition3 cell) const;
    // Whether what is in the cell can be in the object group of that color.
    // Heroes only go with heroes of their kind, and objects with objects.
    [[nodiscard]] bool canSyncWith(GridPosition3 cell, Vec3 color) const;
    // The hero that starts in the cell.
    [[nodiscard]] std::optional<CharacterType> heroStartingAt(GridPosition3 cell) const;
    // The link color of the pressure plate, device, or linked movable object
    // at `cell`; empty for an unlinked movable object.
    [[nodiscard]] std::optional<Vec3> linkColorAt(GridPosition3 cell) const;
    // The pressure plates a device of `color` is driven by.
    [[nodiscard]] std::vector<GridPosition3> linkedPressurePlates(Vec3 color) const;
    // Every color in use, with its members, ordered by first appearance.
    [[nodiscard]] std::vector<LinkGroup> linkGroups() const { return linkGroupsView(); }
    // Derived document data retained until its exact source records change.
    [[nodiscard]] const std::vector<LinkGroup>& linkGroupsView() const;
    // GateColor endpoints are fixed red beam references, not signal sources.
    enum class LinkEndpointKind : uint8_t { Source, Device, Portal, Object, GateColor };
    struct LinkEndpoint {
        GridPosition3 cell;
        LinkEndpointKind kind;
        bool operator==(const LinkEndpoint&) const = default;
    };
    [[nodiscard]] std::optional<LinkEndpoint> linkEndpointAt(GridPosition3 cell) const;
    [[nodiscard]] bool hasLinkEndpoint(LinkEndpoint endpoint) const;
    [[nodiscard]] std::optional<Vec3> linkEndpointColor(LinkEndpoint endpoint) const;
    [[nodiscard]] std::vector<GridPosition3> linkSourcesForDevice(GridPosition3 cell) const;
    [[nodiscard]] std::vector<GridPosition3> devicesDrivenBy(GridPosition3 source) const;
    // The same two for a caller that asks every frame.
    void appendLinkSourcesForDevice(GridPosition3 cell, ArenaVector<GridPosition3>& sources) const;
    void appendDevicesDrivenBy(GridPosition3 source, ArenaVector<GridPosition3>& devices) const;
    [[nodiscard]] const std::vector<Puzzle::LinkGroupName>& linkGroupNames() const { return document_.linkGroupNames; }
    [[nodiscard]] std::string_view linkGroupName(Puzzle::LinkGroupKind kind, Vec3 color) const;
    void enableExplicitLinkEditing();
    [[nodiscard]] bool connectLinkEndpoints(LinkEndpoint first, LinkEndpoint second);
    [[nodiscard]] bool disconnectLinkEndpoint(LinkEndpoint endpoint);
    [[nodiscard]] bool assignLinkEndpoint(LinkEndpoint endpoint, Vec3 color);
    [[nodiscard]] bool createLinkGroup(LinkEndpoint endpoint, std::string name);
    [[nodiscard]] bool setLinkGroupName(Puzzle::LinkGroupKind kind, Vec3 color, std::string name);
    // Recolors the endpoint's group within its link namespace, preserving
    // explicit signal wiring. A color in use in that namespace is rejected.
    [[nodiscard]] bool recolorLinkGroup(LinkEndpoint endpoint, Vec3 color);
    [[nodiscard]] const std::vector<std::optional<Puzzle::MinecartRoute>>&
        minecartRoutesView() const;
    // Recolors the linkable thing at `cell`, one undoable command.
    [[nodiscard]] bool setLinkColor(GridPosition3 cell, Vec3 color);
    // The link-color brush: gives the topmost tile in the picked column
    // (on the active layer while it is locked) the active link color, if it
    // is a pressure plate, device, rock, ice block, or turret. Picks the same
    // visible tile as pickTile.
    [[nodiscard]] bool paintLinkColorAt(GridPosition3 pickedCell);
    // Recolors every member of the group colored `from`, one undoable
    // command. Choosing another group's color merges the two.
    [[nodiscard]] bool recolorLinkGroup(Vec3 from, Vec3 to);
    // The two stops must include the authored starting layer.
    [[nodiscard]] bool setElevatorLevels(std::size_t index, std::vector<int> levels);
    // Inverts a gate so it is open while its plates are released and closed
    // while they are all pressed. One undoable command.
    [[nodiscard]] bool setGateStartOpen(std::size_t index, bool startOpen);
    // Whether a gate takes what stands in its cell up with it when it closes
    // instead of destroying it.
    [[nodiscard]] bool setGateLifts(std::size_t index, bool lifts);
    // The part of the board whose enemies and turrets an enemy gate reacts to,
    // or all of it.
    [[nodiscard]] bool setEnemyGateArea(
        std::size_t index, std::optional<Puzzle::Gate::Area> area);
    // Chooses the first rail connector the cart follows from its starting
    // stop: 0/1/2/3 are north/east/south/west.
    [[nodiscard]] bool setMinecartInitialDirection(
        std::size_t index, uint8_t direction);
    [[nodiscard]] bool editingOverworld() const;
    // The path shown in the UI, which the file browser changes on a single
    // click. It is a *selection*: the document in memory is unchanged until
    // the selection is actually loaded.
    [[nodiscard]] const std::filesystem::path& documentPath() const { return document_.filePath; }
    // The path the in-memory document actually came from, empty for a new
    // document that has never been saved. Anything deriving from the document
    // itself - such as which ground splat map belongs to the board - must
    // use this, not documentPath(), or merely browsing the file list changes
    // what is rendered.
    [[nodiscard]] const std::filesystem::path& loadedDocumentPath() const { return document_.loadedPath; }
    [[nodiscard]] const std::filesystem::path& browserRoot() const { return document_.browserRoot; }
    [[nodiscard]] const std::filesystem::path& sourceCampaignRoot() const { return document_.sourceCampaignRoot; }
    [[nodiscard]] const std::filesystem::path& runtimeCampaignRoot() const { return document_.runtimeCampaignRoot; }
    // Advances once a standalone source puzzle is saved, even if its runtime
    // mirror cannot be updated.
    [[nodiscard]] uint64_t sourcePuzzleSaveRevision() const
    {
        return sourcePuzzleSaveRevision_;
    }
    [[nodiscard]] uint64_t runtimePublicationRevision() const
    {
        return runtimePublicationRevision_;
    }
    [[nodiscard]] std::optional<OverworldScreenId> overworldScreenId() const;
    // Clear a prior message before a command that may be a silent no-op.
    void clearStatus() { document_.status.clear(); }
    [[nodiscard]] const std::string& status() const { return document_.status; }

private:
    // During editing, linkColors covers every signal source and device
    // pressurePlates lists are derived on export by linkedDefinition().
    struct DocumentVersion : Puzzle::Definition {
        std::optional<OverworldScreenId> draftOverworldScreen;
        // Selected path (browser clicks move this).
        std::filesystem::path filePath;
        // Where `layers` was actually read from or written to. Empty for an
        // unsaved new document.
        std::filesystem::path loadedPath; // A documentKey().
        int requestedWidth = 12;
        int requestedHeight = 8;
        int activeLayer = 0;
        std::optional<std::size_t> selectedDecoration;
        std::optional<std::size_t> selectedSelector;
        uint64_t identity = 0;
    };

    struct Document : DocumentVersion {
        std::filesystem::path browserRoot;
        std::filesystem::path sourceCampaignRoot;
        std::filesystem::path runtimeCampaignRoot;
        std::string status;
        TileType selectedTile = TileType::Wall;
        uint32_t selectedTileQuarterTurns = 0;
        std::optional<GroundRock> selectedGroundRock;
        Tool tool = Tool::Tiles;
        std::string selectedDecorationModel;
        bool meshDecorationPlacementEnabled = true;
        TileDecorations::Brush tileDecorationBrush;
        bool tileDecorationPlacementEnabled = true;
        bool layerLocked = false;
        bool playingDraft = false;
        bool editingDocument = false;
    };

    struct SavedDocument {
        Puzzle::Definition content;
        bool publicationPending = false;
    };

    struct EditActionRecord {
        DocumentVersion before;
        DocumentVersion after;
        std::size_t retainedBytes = 0;
        uint64_t sequence = 0;
    };
    using EditHistory = std::deque<EditActionRecord>;

    struct DraftState {
        Document document;
        EditHistory editHistory;
        EditHistory redoHistory;
    };

    struct PuzzleFileRemap {
        std::filesystem::path sourcePath;
        std::optional<std::filesystem::path> destinationPath;
        std::optional<PuzzleId> unassignedPuzzle;
    };
    using PuzzleFileRemaps = std::vector<PuzzleFileRemap>;

    struct SettingStatus {
        std::string_view invalid;
        std::string_view updated;
        std::string_view reset;
    };

    struct RandomizeStatus {
        std::string_view none;
        std::string_view unchanged;
        // What there are several of.
        std::string_view things;
    };

    // What painting a tile makes of one of the two places in a cell.
    struct TileChange {
        TileType before = TileType::Air;
        TileType after = TileType::Air;

        [[nodiscard]] bool loses(bool (*is)(TileType)) const { return is(before) && !is(after); }
        [[nodiscard]] bool gains(bool (*is)(TileType)) const { return !is(before) && is(after); }
    };

    // Every command changes the document through these two, or through
    // captureBeforeDocumentChange and recordDocumentChange where it can still
    // turn out that there is nothing to change.
    //
    // Makes one undoable change. Always true, for a command to return.
    bool edit(const auto& change)
    {
        auto before = captureBeforeDocumentChange();
        change();
        recordDocumentChange(std::move(before));
        return true;
    }
    bool edit(std::string_view status, const auto& change)
    {
        edit(change);
        document_.status = status;
        return true;
    }
    // Reports why a command does nothing. Always false, to return likewise.
    bool refuse(std::string_view why)
    {
        document_.status = why;
        return false;
    }
    [[nodiscard]] std::optional<DocumentVersion> captureBeforeDocumentChange() const;
    void recordDocumentChange(std::optional<DocumentVersion> before);
    [[nodiscard]] DocumentVersion captureDocumentSnapshot() const { return document_; }
    void applyDocumentSnapshot(const DocumentVersion& snapshot);
    void discardStroke();

    [[nodiscard]] static std::size_t snapshotStorageBytes(const DocumentVersion& snapshot);
    [[nodiscard]] static std::size_t recordStorageBytes(const EditActionRecord& record);
    static void clearHistory(EditHistory& history);
    void clearHistory();
    void trimHistory();
    // Changes the versions that a history keeps, or that the active document
    // can go back to, or all there are of every open document.
    static void reviseHistory(EditHistory& history, const auto& revise)
    {
        for (EditActionRecord& record : history) {
            revise(record.before);
            revise(record.after);
            record.retainedBytes = recordStorageBytes(record);
        }
    }
    void reviseEarlierVersions(const auto& revise)
    {
        reviseHistory(editHistory_, revise);
        reviseHistory(redoHistory_, revise);
        if (strokeBefore_) revise(*strokeBefore_);
        if (decorationTransformBefore_) revise(*decorationTransformBefore_);
    }
    void reviseEveryVersion(const auto& revise)
    {
        revise(static_cast<DocumentVersion&>(document_));
        reviseEarlierVersions(revise);
        for (auto& [path, draft] : drafts_) {
            revise(static_cast<DocumentVersion&>(draft.document));
            reviseHistory(draft.editHistory, revise);
            reviseHistory(draft.redoHistory, revise);
        }
    }

    template <class Setting>
    void changeSetting(std::optional<Setting> Puzzle::Definition::* setting,
        const std::optional<Setting>& value, const SettingStatus& status);
    // Bakes `definition` in place, as bakedDocumentDefinition describes.
    void bakeBackgroundIslands(Puzzle::Definition& definition);
    void noteRecentTile(TileType tile);

    [[nodiscard]] TileType authoredTileAt(GridPosition3 cell) const
    {
        return Puzzle::authoredTile(document_.layers, cell);
    }
    [[nodiscard]] TileType pickableTileAt(GridPosition3 cell) const;
    // The highest cell of a column with a tile in it, or the one on the active
    // layer while edits are locked to that.
    [[nodiscard]] std::optional<GridPosition3> topCell(GridPosition3 column,
        TileType (PuzzleEditor::*tileAt)(GridPosition3) const = &PuzzleEditor::authoredTileAt) const;
    [[nodiscard]] GridPosition3 resolveWaterTarget(GridPosition3 pickedCell, TileType tile) const;
    bool moveSelector(const MoveObject& move, GridPosition3 destination);
    bool moveTile(const MoveObject& move, GridPosition3 destination);
    void restoreMovedRecords(
        const DocumentVersion& before, GridPosition3 source, GridPosition3 destination, TileType tile);

    bool setCellWithRotation(GridPosition3 position, TileType tile, uint32_t quarterTurns);
    bool addFence(Puzzle::Fence fence);
    void insertFence(Puzzle::Fence fence);
    bool relinkPainted(GridPosition3 cell, TileType tile);
    void updateRecords(GridPosition3 cell, TileChange top, TileChange plate);
    void addElevator(GridPosition3 cell);
    // Adds the columns, rows and layers a cell needs. `position` becomes the
    // place it then has. Returns whether the board got wider or higher.
    bool growBoardTo(GridPosition3& position);
    void setTile(GridPosition3 cell, TileType tile);
    void setTileRotation(GridPosition3 cell, uint32_t quarterTurns);
    [[nodiscard]] bool documentHasWater(GridPosition3 position) const;
    [[nodiscard]] bool besideGround(GridPosition3 position) const;
    bool randomizeTiles(std::optional<uint32_t> seed, bool (*includes)(TileType), const RandomizeStatus& status);
    bool finishRandomizing(std::optional<DocumentVersion> before,
        std::size_t total, std::size_t changed, const RandomizeStatus& status);
    bool paintRegionCells(std::span<const GridPosition3> cells);
    // For edits that take selectors away or put them in another order.
    [[nodiscard]] std::optional<uint32_t> selectedSelectorId() const;
    void reselectSelector(std::optional<uint32_t> id);
    void insertLayerAt(int insertionIndex, std::string_view status);
    [[nodiscard]] std::optional<std::vector<Puzzle::GroundSplat>> resizedGroundSplats(
        const BoardResize& board, const GroundMaskLoader& loadMask);

    // The selected decoration. Null, saying so, when it is off the locked layer.
    [[nodiscard]] Puzzle::Decoration* editableDecoration();
    bool canMoveDecoration(const Puzzle::Decoration& from, const Puzzle::Decoration& to);
    bool groundSplatsUsable(const Puzzle::Definition& candidate);

    [[nodiscard]] Vec3 unusedLinkColor() const;
    [[nodiscard]] bool hasLinkGroup(Puzzle::LinkGroupKind kind, Vec3 color) const;
    [[nodiscard]] bool portalIsPaired(LinkEndpoint endpoint) const;
    // Whether a source or device of that color is in a group with a name or
    // with other members.
    [[nodiscard]] bool isGrouped(LinkEndpoint endpoint, Vec3 color) const;
    void updateLinkEndpoint(LinkEndpoint endpoint, Vec3 color);
    void nameNewLinkGroup(Puzzle::LinkGroupKind kind, Vec3 color);
    bool colorGateRed(LinkEndpoint gate);
    bool pairPortals(LinkEndpoint first, LinkEndpoint second);
    bool linkObjects(LinkEndpoint first, LinkEndpoint second);
    bool wireDevice(LinkEndpoint source, LinkEndpoint device);
    bool recolorPortals(LinkEndpoint portal, Vec3 color);
    void collectLinkSources(GridPosition3 cell, auto& sources) const;
    void collectDevicesDrivenBy(GridPosition3 source, auto& devices) const;
    // The document as a puzzle definition, with each device's plate list
    // filled in from its color group and the colors of plates that drive
    // nothing kept as editor-only link colors.
    [[nodiscard]] Puzzle::Definition linkedDefinition(const Puzzle::Definition& authored) const;

    void installDocument(Puzzle::Definition definition, const std::filesystem::path& path);
    void installDraft(Puzzle::Definition definition, std::optional<OverworldScreenId> screen);
    [[nodiscard]] bool restoreDraft(const std::filesystem::path& path);
    void cacheActiveDraft();
    [[nodiscard]] bool documentDirty(const Document& document) const;
    SavedDocument& noteSavedDocument(const std::filesystem::path& path, const MoodLibrary* library = nullptr);
    // The one way to write a path that documents and drafts are kept under.
    [[nodiscard]] static std::filesystem::path documentKey(const std::filesystem::path& path);
    [[nodiscard]] std::string fileContents(const std::filesystem::path& path, bool overworld);
    [[nodiscard]] SaveResult saveOverworldScreen(const std::filesystem::path& path, const std::string& contents);
    [[nodiscard]] SaveResult saveFile(const std::filesystem::path& path, const std::string& contents);
    [[nodiscard]] SaveResult updateRuntimeMirror(
        const std::filesystem::path& mirrorPath, const std::string& contents);
    [[nodiscard]] std::filesystem::path runtimeMirrorPath(const std::filesystem::path& sourcePath) const;
    [[nodiscard]] std::optional<Puzzle> puzzleFromCursor(GridPosition3 heroStart);
    [[nodiscard]] OverworldMap composeOverworld(
        OverworldScreenId screen, const OverworldMapEditor* topologyDraft) const;

    [[nodiscard]] std::filesystem::path deletedPuzzleRoot() const;
    [[nodiscard]] bool isActivePuzzle(const PuzzleFile& puzzle) const;
    [[nodiscard]] bool editingShippedCampaign() const;
    void applyPuzzleFileRemaps(const PuzzleFileRemaps& remaps);
    [[nodiscard]] bool applyProjectMutation(
        const PuzzleProjectStore::Mutation& mutation,
        const PuzzleFileRemaps& fileRemaps = {},
        const PuzzleProjectStore::Mutation& manifestMutation = {});
    void loadFirstAvailablePuzzle();
    [[nodiscard]] std::optional<OverworldScreenId> overworldScreenIdForPath(
        const std::filesystem::path& path) const;

    // What the link groups were last derived from: each record's color, and
    // the list of a group that its cell goes to.
    struct LinkInput {
        GridPosition3 cell;
        Vec3 color;
        std::vector<GridPosition3> LinkGroup::* members = nullptr;
        bool operator==(const LinkInput&) const = default;
    };
    mutable std::vector<LinkInput> cachedLinkInputs_;
    mutable std::vector<LinkGroup> cachedLinkGroups_;
    mutable std::vector<std::vector<std::string>> cachedRouteLayers_;
    mutable std::vector<Puzzle::Plate> cachedRoutePlates_;
    mutable std::vector<Puzzle::Minecart> cachedRouteMinecarts_;
    mutable std::vector<std::optional<Puzzle::MinecartRoute>> cachedMinecartRoutes_;
    Document document_;
    const MoodLibrary* moodLibrary_ = nullptr;
    BackgroundIslandBaker islandBaker_;
    struct BrowserSnapshot {
        std::vector<PuzzleFile> puzzles;
        // What the folder held when it was read, so that a refresh that finds
        // it unchanged keeps the puzzles.
        std::filesystem::path browserRoot;
        std::optional<FolderListing> listing;
        std::uint64_t contents = 0;
        std::chrono::steady_clock::time_point refreshedAt;
        bool valid = false;
    };
    void invalidateBrowserSnapshots() const;
    // Whether the snapshot must be read again.
    [[nodiscard]] bool browserSnapshotStale(BrowserSnapshot& snapshot,
        bool deleted, std::chrono::steady_clock::time_point now) const;

    // The screen the loaded document is. The editor asks several times in a
    // frame, and finding it parses the layout.
    struct LoadedScreen {
        std::filesystem::path document;
        std::filesystem::path browserRoot;
        std::filesystem::path sourceRoot;
        std::array<std::filesystem::path, 2> layouts;
        std::array<std::filesystem::file_time_type, 2> layoutTimes {};
        std::chrono::steady_clock::time_point checkedAt;
        std::optional<OverworldScreenId> screen;
        // An overworld.scr, which is no one screen.
        bool composedOverworld = false;
        bool valid = false;
    };
    [[nodiscard]] std::optional<OverworldScreenId> loadedOverworldScreen() const;
    mutable LoadedScreen loadedScreen_;
    mutable BrowserSnapshot activeBrowserSnapshot_;
    mutable BrowserSnapshot deletedBrowserSnapshot_;
    EditHistory editHistory_;
    EditHistory redoHistory_;
    HistoryLimits historyLimits_;
    uint64_t historySequence_ = 0;
    uint64_t documentSequence_ = 0;
    uint64_t sourcePuzzleSaveRevision_ = 0;
    uint64_t runtimePublicationRevision_ = 0;
    std::map<std::filesystem::path, SavedDocument> savedDocuments_;
    // Open stroke: the snapshot from before its first change, plus how many
    // cell edits it has absorbed.
    std::optional<DocumentVersion> strokeBefore_;
    std::string selectedGroundSplatName_;
    bool groundAssignmentPainting_ = false;
    bool showGroundAssignmentColors_ = false;
    std::size_t strokeChanges_ = 0;
    // Set while a compound command (moveObject) makes intermediate changes
    // that it records itself.
    bool historySuppressed_ = false;
    bool explicitLinkEditing_ = false;
    Vec3 activeLinkColor_ { 1.0f, 0.72f, 0.12f };
    std::vector<TileType> recentTiles_;
    std::mt19937 tileDecorationRandom_ { std::random_device {}() };
    std::map<std::filesystem::path, DraftState> drafts_;
    std::optional<DocumentVersion> decorationTransformBefore_;
    std::optional<MoveObject> pendingMove_;
    std::optional<OverworldMap> draftOverworldMap_;
    bool showOverworldNeighbors_ = false;
    std::filesystem::path sourceManifestPath_;
    std::filesystem::path runtimeManifestPath_;
};

} // namespace sokoban
