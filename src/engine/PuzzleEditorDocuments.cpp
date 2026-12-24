#include "engine/PuzzleEditor.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/AuthoredRecords.hpp"
#include "engine/ContentPipeline.hpp"
#include "engine/EditorParts.hpp"
#include "engine/LinkColors.hpp"
#include "engine/OverworldMapEditor.hpp"
#include "engine/PathText.hpp"
#include "engine/Paths.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

// Which document is open: loading, saving, unsaved drafts, and playing it.
namespace sokoban {
namespace {

// Pads every layer to the widest row and tallest layer, the rectangular
// shape the editor works on. Returns that size.
GridPosition padToRectangle(Puzzle::Definition& definition)
{
    std::size_t width = 0;
    std::size_t height = 0;
    for (const auto& layer : definition.layers) {
        height = std::max(height, layer.size());
        for (const std::string& row : layer) width = std::max(width, row.size());
    }
    const char air = tileTypeToChar(TileType::Air);
    for (auto& layer : definition.layers) {
        layer.resize(height);
        for (std::string& row : layer) row.resize(width, air);
    }
    return { static_cast<int>(width), static_cast<int>(height) };
}

// Replaces the generic start of older boards with the hero it stood for.
void expandLegacyPlayerStarts(Puzzle::Definition& definition)
{
    const TileType start = startTileForCharacter(definition.character.value_or(CharacterType::Rogue));
    // The generic start still needs its board-wide character directive.
    if (start == TileType::Player) return;
    authored::forEachCell(definition.layers, [&](GridPosition3, char& symbol) {
        if (symbol == tileTypeToChar(TileType::Player)) symbol = tileTypeToChar(start);
    });
    definition.character.reset();
}

void addMissingLecterns(Puzzle::Definition& definition)
{
    authored::forEachCell(definition.layers, [&](GridPosition3 cell, char symbol) {
        if (tileTypeIsLectern(charToTileType(symbol).value_or(TileType::Air)) &&
            !editorParts::recordAt(definition.lecterns, cell)) {
            definition.lecterns.push_back({ .cell = cell, .text = {} });
        }
    });
}

} // namespace

// Which files have unsaved changes.

std::filesystem::path PuzzleEditor::documentKey(const std::filesystem::path& path)
{
    return path.empty() ? std::filesystem::path {} : normalizedPath(path);
}

bool PuzzleEditor::documentDirty(const Document& document) const
{
    const auto saved = savedDocuments_.find(document.loadedPath);
    return saved == savedDocuments_.end()
        ? !document.layers.empty()
        : saved->second.publicationPending || saved->second.content != document;
}

bool PuzzleEditor::hasUnsavedDocuments() const
{
    return dirty() || std::ranges::any_of(drafts_,
        [this](const auto& draft) { return documentDirty(draft.second.document); });
}

bool PuzzleEditor::hasInProgressDraft(const std::filesystem::path& path) const
{
    if (path.empty()) return false;
    if (path == document_.loadedPath) return dirty();
    const auto draft = drafts_.find(path);
    return draft != drafts_.end() && documentDirty(draft->second.document);
}

PuzzleEditor::SavedDocument& PuzzleEditor::noteSavedDocument(
    const std::filesystem::path& path, const MoodLibrary* library)
{
    const auto key = documentKey(path);
    const bool moved = document_.loadedPath != key;
    const bool refreshed = refreshBoardMood(document_.lighting, library);
    if (moved || refreshed) {
        // Undo/redo keeps the current path and the saved fallback for a linked mood.
        reviseEarlierVersions([&](DocumentVersion& version) {
            if (version.identity != document_.identity) return;
            if (moved) {
                version.loadedPath = key;
                version.filePath = path;
            }
            if (refreshed) refreshBoardMood(version.lighting, library);
        });
        trimHistory();
    }
    document_.loadedPath = key;
    document_.filePath = path;
    drafts_.erase(key);
    return savedDocuments_.insert_or_assign(key, SavedDocument { .content = document_ }).first->second;
}

void PuzzleEditor::markDraftSaved(const MoodLibrary* library)
{
    if (document_.loadedPath.empty()) noteSavedDocument({}, library);
}

void PuzzleEditor::cacheActiveDraft()
{
    endStroke();
    const std::filesystem::path& key = document_.loadedPath;
    if (key.empty()) return;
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

bool PuzzleEditor::restoreDraft(const std::filesystem::path& path)
{
    auto parked = drafts_.extract(documentKey(path));
    if (parked.empty()) return false;
    DraftState& draft = parked.mapped();
    // The project may have changed in the meantime.
    draft.document.sourceCampaignRoot = std::move(document_.sourceCampaignRoot);
    draft.document.runtimeCampaignRoot = std::move(document_.runtimeCampaignRoot);
    draft.document.browserRoot = std::move(document_.browserRoot);
    document_ = std::move(draft.document);
    document_.filePath = path;
    document_.playingDraft = false;
    document_.editingDocument = true;
    document_.status = "Restored in-progress draft " + pathText(path);
    editHistory_ = std::move(draft.editHistory);
    redoHistory_ = std::move(draft.redoHistory);
    decorationTransformBefore_.reset();
    pendingMove_.reset();
    draftOverworldMap_.reset();
    return true;
}

// Opening documents.

void PuzzleEditor::selectDocument(const std::filesystem::path& path)
{
    document_.filePath = path;
    document_.status = "Selected " + pathText(path);
}

void PuzzleEditor::newDocument(int width, int height, bool recordHistory)
{
    setGroundAssignmentPainting(false);
    auto before = recordHistory ? captureBeforeDocumentChange() : std::nullopt;
    width = std::max(width, 1);
    height = std::max(height, 1);
    pendingMove_.reset();
    static_cast<Puzzle::Definition&>(document_) = { .layers = editorParts::newBoard(width, height, {}) };
    document_.selectedGroundRock.reset();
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
    if (recordHistory) recordDocumentChange(std::move(before));
}

bool PuzzleEditor::openDocument(const std::filesystem::path& path)
{
    setGroundAssignmentPainting(false);
    if (path.empty()) return refuse("Cannot open an empty document path.");
    const std::filesystem::path activeKey = document_.loadedPath;
    if (activeKey == documentKey(path)) {
        document_.filePath = path;
        document_.playingDraft = false;
        document_.editingDocument = true;
        document_.status = "Editing " + pathText(path);
        return true;
    }

    cacheActiveDraft();
    if (restoreDraft(path)) return true;
    if (loadDocument(path, false)) {
        clearHistory();
        return true;
    }
    // The current document is still active after a failed load. It owns
    // the transferred histories again, so remove its cached draft.
    if (auto parked = drafts_.extract(activeKey); !parked.empty()) {
        editHistory_ = std::move(parked.mapped().editHistory);
        redoHistory_ = std::move(parked.mapped().redoHistory);
    }
    return false;
}

bool PuzzleEditor::loadDocument(const std::filesystem::path& path, bool recordHistory)
{
    auto before = recordHistory ? captureBeforeDocumentChange() : std::nullopt;
    pendingMove_.reset();
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return refuse("Failed to load: " + pathText(path));

    Puzzle::Definition definition;
    try {
        definition = Puzzle::loadDefinitionFromFile(path);
        if (overworldScreenIdForPath(path)) {
            // The complete composed map validates the single Player tile
            // across every overworld component.
            (void)OverworldMap::load(path.parent_path());
        } else {
            expandLegacyPlayerStarts(definition);
            (void)Puzzle::loadFromDefinition(definition, pathText(path));
        }
    } catch (const std::exception& exception) {
        draftOverworldMap_.reset();
        return refuse(exception.what());
    }

    installDocument(std::move(definition), path);
    document_.selectedGroundRock.reset();
    if (recordHistory) recordDocumentChange(std::move(before));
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
    discardStroke();
    decorationTransformBefore_.reset();
    draftOverworldMap_.reset();
    setActiveLayer(layer);
    clearHistory();
    markDraftSaved();
}

void PuzzleEditor::installDocument(Puzzle::Definition definition, const std::filesystem::path& path)
{
    document_.draftOverworldScreen.reset();
    const GridPosition size = padToRectangle(definition);
    linkColors::Grouping grouping;
    if (explicitLinkEditing_) linkColors::addSourceColors(definition);
    else grouping = linkColors::groupByColor(definition);
    std::ranges::sort(definition.fences, {}, &Puzzle::Fence::edgeKey);
    std::ranges::sort(definition.tileRotations, {},
        [](const Puzzle::TileRotation& rotation) { return gridOrder(rotation.cell); });
    addMissingLecterns(definition);

    static_cast<Puzzle::Definition&>(document_) = std::move(definition);
    groundAssignmentPainting_ = false;
    document_.selectedDecoration.reset();
    document_.selectedSelector.reset();
    // This is the one place the in-memory document takes on a new origin by
    // reading; a browser selection deliberately does not.
    document_.filePath = path;
    document_.loadedPath = documentKey(path);
    document_.identity = ++documentSequence_;
    document_.requestedWidth = size.x;
    document_.requestedHeight = size.y;
    document_.activeLayer = 0;
    if (!path.empty()) noteSavedDocument(path);
    document_.playingDraft = false;
    document_.editingDocument = true;
    document_.status = path.empty() ? "Loaded draft" : "Loaded " + pathText(path);
    if (grouping.regrouped) {
        document_.status +=
            ". Some pressure plates drove devices with different plate "
            "lists, which link colors cannot express; they now follow their "
            "color groups. Check the links before saving.";
    } else if (grouping.recolored) {
        document_.status += ". Gave its link groups distinct colors; the links are unchanged.";
    }
}

bool PuzzleEditor::reloadFromDisk()
{
    if (document_.loadedPath.empty() || dirty() || strokeBefore_ || decorationTransformBefore_) return false;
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
        if (Puzzle::serializeDefinition(onDisk) == Puzzle::serializeDefinition(current)) {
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
    if (!loadDocument(path, false)) return false;
    // The history described the old contents.
    clearHistory();
    document_.editingDocument = editing;
    document_.playingDraft = playing;
    setActiveLayer(activeLayer);
    document_.status = "Reloaded " + pathText(path.filename()) + " after it changed on disk.";
    return true;
}

// Saving.

PuzzleEditor::SaveResult PuzzleEditor::saveLoadedDocument()
{
    endStroke();
    if (document_.loadedPath.empty()) {
        document_.status = "This document has never been saved; enter a path and press Save.";
        return {};
    }
    // Saving assigns the member that this copies.
    const std::filesystem::path path = document_.loadedPath;
    return saveDocument(path);
}

PuzzleEditor::SaveResult PuzzleEditor::saveDocument(const std::filesystem::path& path)
{
    if (document_.layers.empty()) {
        document_.status = "Nothing to save.";
        return {};
    }
    const std::filesystem::path sourcePath = normalizedPath(path);
    const bool overworld = overworldScreenIdForPath(sourcePath).has_value();
    std::string contents;
    std::filesystem::path canonical;
    try {
        contents = fileContents(sourcePath, overworld);
        if (const auto puzzle = puzzleIdFromPath(sourcePath)) {
            canonical = normalizedPath(puzzleFilePath(document_.browserRoot, *puzzle));
        }
    } catch (const std::exception& exception) {
        document_.status = "Failed to save " + pathText(sourcePath) + ": " + exception.what();
        return {};
    }
    if (overworld) return saveOverworldScreen(sourcePath, contents);

    // An imported campaign keeps its puzzles in other files. Saving one
    // converts the whole project to the names it should have.
    if (!canonical.empty() && canonical != sourcePath &&
        samePath(sourcePath.parent_path().parent_path(), document_.browserRoot)) {
        const auto relative = canonical.lexically_relative(normalizedPath(document_.browserRoot));
        if (!applyProjectMutation([&](const std::filesystem::path& root) {
                editorParts::writeBoard(root / relative, contents);
            })) return {};
        noteSavedDocument(canonical, moodLibrary_);
        document_.status = "Saved puzzle to " + pathText(canonical) + ".";
        return { .outcome = SaveResult::Outcome::Saved };
    }
    return saveFile(sourcePath, contents);
}

// What saving writes. Throws when the document may not be saved to `path`.
std::string PuzzleEditor::fileContents(const std::filesystem::path& path, bool overworld)
{
    const auto puzzle = puzzleIdFromPath(path);
    if (path.parent_path() == normalizedPath(document_.browserRoot / "puzzles") &&
        (!puzzle || path != normalizedPath(puzzleFilePath(document_.browserRoot, *puzzle)))) {
        throw std::runtime_error("use a canonical puzzle<N>.scr filename");
    }
    auto definition = overworld ? documentDefinition() : bakedDocumentDefinition();
    refreshBoardMood(definition.lighting, moodLibrary_);
    const auto lines = Puzzle::serializeDefinition(definition);
    if (!overworld) {
        const Puzzle playable = Puzzle::loadFromLines(lines, pathText(path));
        if (puzzle && !playable.selectors().empty()) {
            throw std::runtime_error("puzzle selectors are only allowed in overworld content");
        }
    }
    return Puzzle::fileText(lines);
}

// A component edit can invalidate the unique Player tile, common
// dimensions, or water metadata. Route it through the
// same whole-project validator as topology edits so source and runtime can
// never disagree or expose a half-valid map.
PuzzleEditor::SaveResult PuzzleEditor::saveOverworldScreen(
    const std::filesystem::path& path, const std::string& contents)
{
    if (!isInFolder(path, document_.browserRoot)) {
        document_.status = "Overworld screen is outside the active puzzle project.";
        return {};
    }
    const std::filesystem::path relative = path.lexically_relative(normalizedPath(document_.browserRoot));
    const bool movesPlayer = editorParts::containsPlayer(document_);
    if (!applyProjectMutation([&](const std::filesystem::path& root) {
            if (movesPlayer) {
                const OverworldLayout layout = loadOverworldLayout(root / "overworld/layout.json");
                for (const OverworldScreenSpec& screen : layout.screens) {
                    const std::filesystem::path other = root / "overworld" / screen.file;
                    if (samePath(other, root / relative)) continue;
                    Puzzle::Definition definition = Puzzle::loadDefinitionFromFile(other);
                    if (!editorParts::removePlayer(definition)) continue;
                    refreshBoardMood(definition.lighting, moodLibrary_);
                    editorParts::writeBoard(other, definition);
                }
            }
            editorParts::writeBoard(root / relative, contents);
        })) return {};
    noteSavedDocument(path, moodLibrary_);
    document_.status = "Saved overworld screen and validated the complete map.";
    return { .outcome = SaveResult::Outcome::Saved };
}

PuzzleEditor::SaveResult PuzzleEditor::saveFile(const std::filesystem::path& path, const std::string& contents)
{
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) {
        document_.status = "Failed to create directories: " + error.message();
        return {};
    }
    try {
        atomicFile::write(path, contents);
    } catch (const std::exception& exception) {
        document_.status = "Failed to save " + pathText(path) + ": " + exception.what();
        return {};
    }

    // The source is now authoritative even if refreshing its derived runtime
    // mirror fails. Keep the document dirty in that case so Save retries the
    // mirror, but accurately record where this in-memory document was saved.
    invalidateBrowserSnapshots();
    SavedDocument& saved = noteSavedDocument(path, moodLibrary_);
    const std::filesystem::path mirrorPath = runtimeMirrorPath(path);
    if (mirrorPath.empty()) {
        document_.status = "Saved " + pathText(path);
        return { .outcome = SaveResult::Outcome::Saved };
    }
    ++sourcePuzzleSaveRevision_;
    saved.publicationPending = true;
    const SaveResult result = updateRuntimeMirror(mirrorPath, contents);
    if (result) {
        saved.publicationPending = false;
        document_.status = "Saved " + pathText(path) + " and updated runtime mirror.";
    }
    return result;
}

PuzzleEditor::SaveResult PuzzleEditor::updateRuntimeMirror(
    const std::filesystem::path& mirrorPath, const std::string& contents)
{
    std::error_code error;
    std::filesystem::create_directories(mirrorPath.parent_path(), error);
    if (error) {
        document_.status = "Saved source, but failed to create runtime mirror directories: " + error.message();
        return { .outcome = SaveResult::Outcome::SourceSavedMirrorStale };
    }
    try {
        atomicFile::write(mirrorPath, contents);
    } catch (const std::exception& exception) {
        document_.status = "Saved source, but failed to update runtime mirror " +
            pathText(mirrorPath) + ": " + exception.what();
        return { .outcome = SaveResult::Outcome::SourceSavedMirrorStale };
    }
    ++runtimePublicationRevision_;
    try {
        (void)refreshContentPackageIndex(document_.runtimeCampaignRoot.parent_path());
    } catch (const std::exception& exception) {
        document_.status =
            "Saved source and runtime mirror, but failed to refresh the "
            "runtime content index: " + std::string(exception.what());
        return { .outcome = SaveResult::Outcome::SourceAndMirrorSavedIndexStale };
    }
    return { .outcome = SaveResult::Outcome::Saved };
}

std::filesystem::path PuzzleEditor::runtimeMirrorPath(const std::filesystem::path& sourcePath) const
{
    if (!isInFolder(sourcePath, document_.sourceCampaignRoot)) return {};
    return normalizedPath(document_.runtimeCampaignRoot /
        normalizedPath(sourcePath).lexically_relative(normalizedPath(document_.sourceCampaignRoot)));
}

// The document as a definition and as a puzzle.

Puzzle PuzzleEditor::documentToPuzzle() const
{
    return Puzzle::loadFromDefinition(documentDefinition(), "puzzle editor draft");
}

Puzzle::Definition PuzzleEditor::documentDefinition() const
{
    return linkedDefinition(document_);
}

std::optional<Puzzle::Definition> PuzzleEditor::definitionForDocument(const std::filesystem::path& path) const
{
    const std::filesystem::path key = documentKey(path);
    if (key.empty()) return std::nullopt;
    if (document_.loadedPath == key) return documentDefinition();
    if (const auto draft = drafts_.find(key); draft != drafts_.end()) {
        return linkedDefinition(draft->second.document);
    }
    try {
        if (std::filesystem::is_regular_file(path)) return Puzzle::loadDefinitionFromFile(path);
    } catch (const std::exception&) { // NOLINT(bugprone-empty-catch): falls through to the default below
        // A missing or partially written component is not a usable fallback.
    }
    return std::nullopt;
}

std::optional<Puzzle> PuzzleEditor::beginDraftPlayback(
    const OverworldMapEditor* topologyDraft, std::optional<GridPosition3> heroStart)
{
    endStroke();
    if (heroStart && editingOverworld()) {
        // The composed overworld has exactly one Player tile across all of
        // its screens, so relocating it would mean editing another screen.
        document_.status = "Play from cursor is only available on puzzles.";
        return std::nullopt;
    }
    try {
        std::optional<Puzzle> puzzle;
        std::optional<OverworldMap> overworld;
        if (heroStart) {
            puzzle = puzzleFromCursor(*heroStart);
            if (!puzzle) return std::nullopt;
        } else if (const auto screen = overworldScreenId()) {
            overworld = composeOverworld(*screen, topologyDraft);
            puzzle = overworld->board();
        } else {
            puzzle = documentToPuzzle();
        }
        draftOverworldMap_ = std::move(overworld);
        setPlayingDraft(true);
        document_.status = draftOverworldMap_
            ? "Playing composed overworld draft; selectors are disabled."
            : heroStart ? "Playing editor draft from the cursor."
                        : "Playing editor draft.";
        return puzzle;
    } catch (const std::exception& error) {
        draftOverworldMap_.reset();
        document_.status = error.what();
        return std::nullopt;
    }
}

// The document with its first hero above the cell under the cursor.
std::optional<Puzzle> PuzzleEditor::puzzleFromCursor(GridPosition3 heroStart)
{
    if (!overBoard({ heroStart.x, heroStart.y, 0 })) {
        document_.status = "Point at a cell on the board to play from the cursor.";
        return std::nullopt;
    }
    Puzzle::Definition definition = documentDefinition();
    auto& layers = definition.layers;
    // Lift out the first hero in scan order - the one the puzzle
    // starts controlling - or use a Rogue when the draft has none.
    char hero = tileTypeToChar(TileType::Rogue);
    std::optional<GridPosition3> lifted;
    authored::forEachCell(layers, [&](GridPosition3 cell, char& symbol) {
        if (lifted || !tileTypeIsPlayerStart(charToTileType(symbol).value_or(TileType::Air))) return;
        hero = std::exchange(symbol, tileTypeToChar(TileType::Air));
        lifted = cell;
    });
    // The same cell a paint click would fill, judged without the
    // lifted hero so pointing at the hero's own column works.
    GridPosition3 start { heroStart.x, heroStart.y, static_cast<int>(layers.size()) };
    const auto occupied = [&](GridPosition3 cell) { return Puzzle::authoredTile(layers, cell) != TileType::Air; };
    if (document_.layerLocked) start.z = document_.activeLayer;
    else while (start.z > 0 && !occupied({ start.x, start.y, start.z - 1 })) --start.z;
    if (occupied(start)) {
        document_.status = "The cursor cell is occupied.";
        return std::nullopt;
    }
    if (std::cmp_equal(start.z, layers.size())) {
        layers.push_back(editorParts::emptyLayer(
            static_cast<int>(documentWidth()), static_cast<int>(documentHeight())));
    }
    layers[static_cast<std::size_t>(start.z)][static_cast<std::size_t>(start.y)]
        [static_cast<std::size_t>(start.x)] = hero;
    if (lifted) {
        if (auto* rotation = editorParts::recordAt(definition.tileRotations, *lifted)) rotation->cell = start;
    }
    return Puzzle::loadFromDefinition(definition, "puzzle editor draft (play from cursor)");
}

OverworldMap PuzzleEditor::composeOverworld(
    OverworldScreenId screen, const OverworldMapEditor* topologyDraft) const
{
    OverworldDefinitionOverride active { .screen = screen, .definition = documentDefinition() };
    OverworldDraftOverride draft;
    if (topologyDraft && topologyDraft->loaded() &&
        samePath(topologyDraft->projectCampaignRoot(), document_.browserRoot)) {
        draft = topologyDraft->draftOverride(std::move(active));
    } else {
        draft.definitions.push_back(std::move(active));
    }
    return OverworldMap::load(document_.browserRoot / "overworld", std::move(draft));
}

} // namespace sokoban
