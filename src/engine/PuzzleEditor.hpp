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

        [[nodiscard]] bool packageIndexStale() const noexcept
        {
            return outcome == Outcome::SourceAndMirrorSavedIndexStale;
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
    [[nodiscard]] bool playingDraft() const;
    void setEditingDocument(bool editingDocument);
    [[nodiscard]] bool editingDocument() const;
    void markDraftSolved();

    void setRequestedSize(int width, int height);
    [[nodiscard]] int requestedWidth() const;
    [[nodiscard]] int requestedHeight() const;
    void setActiveLayer(int layer);
    // PageUp/PageDown: moves the active layer and reports it in status().
    void stepActiveLayer(int delta);
    void setWaterLayer(std::optional<uint32_t> layer);
    void setCameraAngles(std::optional<CameraAngles> angles);
    // The size the board is framed at. Without one it is framed automatically.
    void setZoom(std::optional<BoardZoom> zoom);
    void setLighting(std::optional<BoardLighting> lighting);
    void setWaterLook(std::optional<BoardWater> water);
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
    void setShowOverworldNeighbors(bool show);
    void setSelectedTile(TileType tile);
    void rotateSelectedTile(int quarterTurns = 1);
    [[nodiscard]] uint32_t selectedTileQuarterTurns() const;
    [[nodiscard]] uint32_t tileRotationQuarterTurns(GridPosition3 cell) const;
    [[nodiscard]] const std::vector<Puzzle::TileRotation>& tileRotations() const;
    // The rock painted ground and cliff tiles take. Until one is chosen, new
    // tiles follow the rock of the splat map they land on.
    void setSelectedGroundRock(GroundRock rock);
    [[nodiscard]] GroundRock selectedGroundRock() const;
    [[nodiscard]] GroundRock groundRockAt(GridPosition3 cell) const;
    // Gives every placed ground tile, or every cliff tile, the selected rock.
    bool applySelectedGroundRock(bool cliffs);
    void setTool(Tool tool);
    // Tiles -> Decorations -> TileDecorations -> Selectors (overworld only) -> Tiles.
    void cycleTool();
    // Recently chosen tiles, newest first. A tile keeps its slot until newer
    // choices push it out, so number-key shortcuts stay stable while you
    // alternate between tiles already in the list.
    static constexpr std::size_t recentTileCapacity = 9;
    [[nodiscard]] const std::vector<TileType>& recentTiles() const;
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
    [[nodiscard]] const TileDecorations::Brush& tileDecorationBrush() const;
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
    void addLayerAbove();
    void addLayerBelow();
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
    static bool removeOverworldPlayer(Puzzle::Definition& definition);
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
    [[nodiscard]] bool strokeActive() const;
    [[nodiscard]] bool beginMove(GridPosition3 source);
    void cancelMove();
    [[nodiscard]] bool moveObject(GridPosition3 destination);
    [[nodiscard]] const std::optional<MoveObject>& pendingMove() const;
    [[nodiscard]] GridPosition3 resolveMoveTarget(
        GridPosition3 pickedCell) const;
    [[nodiscard]] bool placeDecoration(GridPosition3 surfaceCell);
    void cancelDecorationPlacement(bool keepMeshChoice = false);
    [[nodiscard]] bool selectDecoration(std::size_t index);
    void clearDecorationSelection();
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
    [[nodiscard]] bool transformingSelectedDecoration() const;
    [[nodiscard]] bool selectedDecorationTransformChanged() const;
    [[nodiscard]] bool duplicateSelectedDecoration();
    [[nodiscard]] bool deleteSelectedDecoration();
    [[nodiscard]] bool placeSelector(GridPosition3 cell);
    [[nodiscard]] bool selectSelector(std::size_t index);
    void clearSelectorSelection();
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
    [[nodiscard]] HistoryLimits historyLimits() const;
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
    [[nodiscard]] uint32_t documentDepth() const;
    [[nodiscard]] uint32_t activeLayer() const;
    [[nodiscard]] std::optional<uint32_t> waterLayer() const;
    [[nodiscard]] std::optional<CameraAngles> cameraAngles() const;
    [[nodiscard]] const std::optional<BoardZoom>& zoom() const { return document_.zoom; }
    // What the board as it stands is framed at when no zoom is set.
    [[nodiscard]] BoardZoom automaticZoom() const;
    [[nodiscard]] const std::optional<BoardLighting>& lighting() const { return document_.lighting; }
    [[nodiscard]] const std::optional<BoardWater>& waterLook() const { return document_.waterLook; }
    [[nodiscard]] LevelType levelType() const { return document_.levelType; }
    [[nodiscard]] IslandBiome islandBiome() const { return document_.islandBiome; }
    [[nodiscard]] const BakedBackgroundIslands& backgroundIslands() const
    {
        return document_.backgroundIslands;
    }
    [[nodiscard]] uint64_t documentIdentity() const { return document_.identity; }
    [[nodiscard]] CharacterType character() const;
    [[nodiscard]] bool layerLocked() const;
    [[nodiscard]] bool showOverworldNeighbors() const;
    [[nodiscard]] bool dirty() const;
    [[nodiscard]] bool hasUnsavedDocuments() const;
    [[nodiscard]] bool hasInProgressDraft(
        const std::filesystem::path& path) const;
    [[nodiscard]] const std::vector<std::string>& documentRows() const;
    [[nodiscard]] const Puzzle::LayerRows& documentLayers() const;
    [[nodiscard]] TileType selectedTile() const;
    [[nodiscard]] Tool tool() const;
    [[nodiscard]] const std::string& selectedDecorationModel() const;
    [[nodiscard]] const std::vector<Puzzle::Decoration>& decorations() const;
    [[nodiscard]] std::optional<std::size_t> selectedDecorationIndex() const;
    [[nodiscard]] const Puzzle::Decoration* selectedDecoration() const;
    [[nodiscard]] const std::vector<Puzzle::PuzzleSelector>& selectors() const;
    [[nodiscard]] const std::vector<Puzzle::Lectern>& lecterns() const;
    [[nodiscard]] bool setLecternText(std::size_t index, std::string text);
    [[nodiscard]] std::optional<std::size_t> selectedSelectorIndex() const;
    [[nodiscard]] const Puzzle::PuzzleSelector* selectedSelector() const;
    // Gates, rotators, lock plates, minecarts and pistons of the document. In the editor a device
    // is linked to every pressure plate of its color (see linkGroups), so
    // these records carry their color but no explicit `pressurePlates`; the
    // lists are filled in from the color groups when the document becomes a
    // Puzzle or is saved.
    [[nodiscard]] const std::vector<Puzzle::Gate>& gates() const;
    [[nodiscard]] const std::vector<Puzzle::Rotator>& rotators() const;
    [[nodiscard]] const std::vector<Puzzle::Piston>& pistons() const;
    [[nodiscard]] const std::vector<Puzzle::LockPlate>& lockPlates() const;
    [[nodiscard]] bool setLockPlateStartEnabled(std::size_t index, bool startEnabled);
    [[nodiscard]] const std::vector<Puzzle::Elevator>& elevators() const;
    [[nodiscard]] const std::vector<Puzzle::Minecart>& minecarts() const;
    [[nodiscard]] const std::vector<Puzzle::ObjectLink>& objectLinks() const;
    [[nodiscard]] const std::vector<Puzzle::Portal>& portals() const;
    // Plates authored beneath a unit or mirror (see Puzzle::Plate).
    [[nodiscard]] const std::vector<Puzzle::Plate>& coveredPlates() const;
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
    [[nodiscard]] static bool sameLinkColor(Vec3 left, Vec3 right);
    // The color newly painted pressure plates and devices take, and the color
    // assigned by the link brush to movable objects.
    [[nodiscard]] Vec3 activeLinkColor() const;
    void setActiveLinkColor(Vec3 color);
    // Every pressure plate's color, in z/y/x order.
    [[nodiscard]] const std::vector<Puzzle::LinkColor>& pressurePlateColors() const;
    [[nodiscard]] std::optional<Vec3> objectLinkColorAt(
        GridPosition3 cell) const;
    // The link color of the pressure plate, device, or linked movable object
    // at `cell`; empty for an unlinked movable object.
    [[nodiscard]] std::optional<Vec3> linkColorAt(GridPosition3 cell) const;
    // The pressure plates a device of `color` is driven by.
    [[nodiscard]] std::vector<GridPosition3> linkedPressurePlates(Vec3 color) const;
    // Every color in use, with its members, ordered by first appearance.
    [[nodiscard]] std::vector<LinkGroup> linkGroups() const;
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
    [[nodiscard]] const std::vector<Puzzle::LinkGroupName>& linkGroupNames() const;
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
    // Chooses the first rail connector the cart follows from its starting
    // stop: 0/1/2/3 are north/east/south/west.
    [[nodiscard]] bool setMinecartInitialDirection(
        std::size_t index, uint8_t direction);
    [[nodiscard]] bool editingOverworld() const;
    // The path shown in the UI, which the file browser changes on a single
    // click. It is a *selection*: the document in memory is unchanged until
    // the selection is actually loaded.
    [[nodiscard]] const std::filesystem::path& documentPath() const;
    // The path the in-memory document actually came from, empty for a new
    // document that has never been saved. Anything deriving from the document
    // itself - such as which ground splat map belongs to the board - must
    // use this, not documentPath(), or merely browsing the file list changes
    // what is rendered.
    [[nodiscard]] const std::filesystem::path& loadedDocumentPath() const;
    [[nodiscard]] const std::filesystem::path& browserRoot() const;
    [[nodiscard]] const std::filesystem::path& sourceCampaignRoot() const;
    [[nodiscard]] const std::filesystem::path& runtimeCampaignRoot() const;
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
    void clearStatus();
    [[nodiscard]] const std::string& status() const;

private:
    template <class Cells>
    void collectLinkSources(GridPosition3 cell, Cells& sources) const;
    template <class Cells>
    void collectDevicesDrivenBy(GridPosition3 source, Cells& devices) const;
    // During editing, linkColors covers every signal source and device
    // pressurePlates lists are derived on export by linkedDefinition().
    struct DocumentVersion : Puzzle::Definition {
        std::optional<OverworldScreenId> draftOverworldScreen;
        // Selected path (browser clicks move this).
        std::filesystem::path filePath;
        // Where `layers` was actually read from or written to. Empty for an
        // unsaved new document.
        std::filesystem::path loadedPath;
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

    [[nodiscard]] std::optional<DocumentVersion> captureBeforeDocumentChange() const;
    void recordDocumentChange(std::optional<DocumentVersion> before);
    [[nodiscard]] static std::size_t snapshotStorageBytes(const DocumentVersion& snapshot);
    [[nodiscard]] static std::size_t recordStorageBytes(const EditActionRecord& record);
    void installDocument(Puzzle::Definition definition, const std::filesystem::path& path);
    void installDraft(Puzzle::Definition definition, std::optional<OverworldScreenId> screen);
    static void clearHistory(EditHistory& history);
    void trimHistory();
    bool setCellWithRotation(GridPosition3 position, TileType tile, uint32_t quarterTurns);
    [[nodiscard]] bool containsRegion(GridPosition3 min, GridPosition3 max) const;
    bool paintRegionCells(std::span<const GridPosition3> cells);
    [[nodiscard]] TileType authoredTileAt(GridPosition3 cell) const;
    [[nodiscard]] TileType pickableTileAt(GridPosition3 cell) const;
    [[nodiscard]] Vec3 unusedLinkColor() const;
    [[nodiscard]] bool hasLinkGroup(Puzzle::LinkGroupKind kind, Vec3 color) const;
    [[nodiscard]] bool portalIsPaired(LinkEndpoint endpoint) const;
    void updateLinkEndpoint(LinkEndpoint endpoint, Vec3 color);
    void nameNewLinkGroup(Puzzle::LinkGroupKind kind, Vec3 color);
    [[nodiscard]] bool documentHasWater(GridPosition3 position) const;
    void setTileRotation(GridPosition3 cell, uint32_t quarterTurns);
    // The document as a puzzle definition, with each device's plate list
    // filled in from its color group and the colors of plates that drive
    // nothing kept as editor-only link colors.
    [[nodiscard]] Puzzle::Definition linkedDefinition(const Puzzle::Definition& authored) const;
    [[nodiscard]] bool documentDirty(const Document& document) const;
    SavedDocument& noteSavedDocument(const std::filesystem::path& path, const MoodLibrary* library = nullptr);
    void cacheActiveDraft();
    void noteRecentTile(TileType tile);
    [[nodiscard]] static std::filesystem::path draftKey(
        const std::filesystem::path& path);
    void insertLayerAt(int insertionIndex, const char* status);
    void applyDocumentSnapshot(const DocumentVersion& snapshot);
    [[nodiscard]] DocumentVersion captureDocumentSnapshot() const;
    [[nodiscard]] std::filesystem::path runtimeMirrorPath(const std::filesystem::path& sourcePath) const;
    [[nodiscard]] std::filesystem::path deletedPuzzleRoot() const;
    [[nodiscard]] bool isActivePuzzle(const PuzzleFile& puzzle) const;
    [[nodiscard]] std::vector<std::string> defaultPuzzleRows() const;
    void applyPuzzleFileRemaps(const PuzzleFileRemaps& remaps);
    [[nodiscard]] bool applyProjectMutation(
        const PuzzleProjectStore::Mutation& mutation,
        const PuzzleFileRemaps& fileRemaps = {},
        const PuzzleProjectStore::Mutation& manifestMutation = {});
    void loadFirstAvailablePuzzle();
    [[nodiscard]] bool validDecorationTransform(
        const Puzzle::Decoration& decoration) const;
    [[nodiscard]] std::optional<OverworldScreenId> overworldScreenIdForPath(
        const std::filesystem::path& path) const;

    struct LinkInput {
        GridPosition3 cell;
        Vec3 color;
        uint8_t kind = 0;
        bool operator==(const LinkInput& other) const
        {
            return cell == other.cell && color.x == other.color.x &&
                color.y == other.color.y && color.z == other.color.z && kind == other.kind;
        }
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
    // Bakes `definition` in place, as bakedDocumentDefinition describes.
    void bakeBackgroundIslands(Puzzle::Definition& definition);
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
