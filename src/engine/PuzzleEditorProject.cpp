#include "engine/PuzzleEditor.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/EditorParts.hpp"
#include "engine/Lookup.hpp"
#include "engine/Paths.hpp"
#include "engine/Profiler.hpp"
#include "engine/PuzzleAssetAssociations.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

// The puzzles of the project: browsing, adding, deleting and restoring them.
namespace sokoban {
namespace {

// Edits the puzzle selectors of every overworld screen in a project.
void rewriteOverworldSelectors(const std::filesystem::path& root, const auto& change)
{
    const auto rewrite = [&](const std::filesystem::path& path) {
        Puzzle::Definition definition = Puzzle::loadDefinitionFromFile(path);
        std::ranges::for_each(definition.selectors, change);
        editorParts::writeBoard(path, definition);
    };
    const std::filesystem::path layoutPath = root / "overworld/layout.json";
    if (std::filesystem::is_regular_file(layoutPath)) {
        const OverworldLayout layout = loadOverworldLayout(layoutPath);
        for (const OverworldScreenSpec& screen : layout.screens) rewrite(root / "overworld" / screen.file);
    } else if (std::filesystem::is_regular_file(root / "overworld.scr")) {
        rewrite(root / "overworld.scr");
    }
}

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

// The lowest id that no puzzle has, or had before it was deleted for good.
PuzzleId unusedPuzzleId(const std::filesystem::path& root)
{
    const auto active = loadPuzzleCatalog(root);
    const auto archived = std::filesystem::is_directory(root / "Deleted")
        ? loadPuzzleCatalog(root / "Deleted") : PuzzleCatalog {};
    PuzzleId id;
    while (active.find(id) || archived.find(id) ||
        std::filesystem::exists(root / "Deleted/retired" / std::to_string(id.value))) {
        if (id.value == std::numeric_limits<int>::max()) throw std::runtime_error("no puzzle IDs available");
        ++id.value;
    }
    return id;
}

} // namespace

// Browsing.

bool PuzzleEditor::setBrowserRoot(const std::filesystem::path& path)
{
    std::error_code error;
    if (!std::filesystem::is_directory(path, error)) {
        return refuse("Browser root does not exist or is not a directory.");
    }
    document_.browserRoot = documentKey(path);
    invalidateBrowserSnapshots();
    document_.status = "Browser root changed.";
    return true;
}

std::filesystem::path PuzzleEditor::deletedPuzzleRoot() const
{
    return document_.browserRoot / "Deleted";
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
    loadedScreen_.valid = false;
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

// Changing the project's files.

bool PuzzleEditor::isActivePuzzle(const PuzzleFile& puzzle) const
{
    if (puzzle.id.value < 0 || !std::filesystem::is_regular_file(puzzle.path)) return false;
    const auto active = collectPuzzles();
    const PuzzleFile* entry = findIn(active, puzzle.id, &PuzzleFile::id);
    return entry && samePath(entry->path, puzzle.path);
}

bool PuzzleEditor::editingShippedCampaign() const
{
    return samePath(document_.browserRoot, document_.sourceCampaignRoot);
}

void PuzzleEditor::addPuzzle()
{
    PuzzleId created;
    const int width = std::max(document_.requestedWidth, 1);
    const int height = std::max(document_.requestedHeight, 1);
    if (!applyProjectMutation([&](const std::filesystem::path& root) {
            created = unusedPuzzleId(root);
            editorParts::writeBoard(puzzleFilePath(root, created), Puzzle::fileText(
                Puzzle::serializeLayerRows(editorParts::newBoard(width, height, { width / 2, height / 2 }))));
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
    if (!applyProjectMutation([&](const std::filesystem::path& root) {
            const auto path = puzzleFilePath(root, puzzle.id);
            if (!std::filesystem::is_regular_file(path)) throw std::runtime_error("puzzle is missing");
            writePuzzleName(path, name);
        })) return;
    document_.status = name.empty() ? "Cleared puzzle name." : "Named puzzle " + name + ".";
}

void PuzzleEditor::deletePuzzle(const PuzzleFile& puzzle)
{
    if (!isActivePuzzle(puzzle)) {
        document_.status = "Choose a puzzle from the active project.";
        return;
    }
    const auto archivedPath = puzzleFilePath(deletedPuzzleRoot(), puzzle.id);
    const bool loaded = documentKey(puzzle.path) == document_.loadedPath;
    PuzzleProjectStore::Mutation removeAssets;
    if (!sourceManifestPath_.empty() && editingShippedCampaign()) {
        removeAssets = [&](const auto& manifest) { removePuzzleAssetAssociations(manifest, puzzle.id); };
    }
    if (!applyProjectMutation([&](const std::filesystem::path& root) {
            const auto archived = puzzleFilePath(root / "Deleted", puzzle.id);
            movePuzzleFiles(puzzleFilePath(root, puzzle.id), archived);
            if (removeAssets) {
                writeDeletedPuzzleAssetAssociations(
                    archived, capturePuzzleAssetAssociations(sourceManifestPath_, puzzle.id));
            }
            rewriteOverworldSelectors(root, [&](Puzzle::PuzzleSelector& selector) {
                if (selector.target == puzzle.id) selector.target.reset();
            });
        }, { { puzzle.path, archivedPath, puzzle.id } }, removeAssets)) return;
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
    if (!sourceManifestPath_.empty() && editingShippedCampaign()) {
        restoreAssets = [&](const auto& manifest) {
            if (assets) restorePuzzleAssetAssociations(manifest, *assets);
        };
    }
    if (!applyProjectMutation([&](const std::filesystem::path& root) {
            const auto archived = puzzleFilePath(root / "Deleted", id);
            assets = readDeletedPuzzleAssetAssociations(archived);
            movePuzzleFiles(archived, puzzleFilePath(root, id));
            removeDeletedPuzzleAssetAssociations(archived);
        }, { { path, destination, std::nullopt } }, restoreAssets)) return;
    (void)openDocument(destination);
    document_.status = "Restored puzzle.";
}

bool PuzzleEditor::canPermanentlyDelete(const std::filesystem::path& path) const
{
    const auto id = puzzleIdFromPath(path);
    return id && samePath(path, puzzleFilePath(deletedPuzzleRoot(), *id)) && std::filesystem::is_regular_file(path);
}

bool PuzzleEditor::permanentlyDelete(const std::filesystem::path& path)
{
    if (!canPermanentlyDelete(path)) return refuse("Choose a puzzle from the Deleted tab.");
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
        }, { { path, std::nullopt, std::nullopt } })) return false;
    document_.status = "Permanently deleted puzzle.";
    return true;
}

void PuzzleEditor::loadFirstAvailablePuzzle()
{
    const auto puzzles = collectPuzzles();
    if (!puzzles.empty()) {
        (void)openDocument(puzzles.front().path);
        return;
    }
    cacheActiveDraft();
    document_.filePath.clear();
    newDocument(document_.requestedWidth, document_.requestedHeight, false);
    clearHistory();
}

bool PuzzleEditor::applyProjectMutation(const PuzzleProjectStore::Mutation& mutation,
    const PuzzleFileRemaps& fileRemaps, const PuzzleProjectStore::Mutation& manifestMutation)
{
    std::optional<std::filesystem::path> runtimeRoot;
    if (editingShippedCampaign()) runtimeRoot = document_.runtimeCampaignRoot;
    std::optional<PuzzleProjectStore::ManifestTransaction> manifest;
    if (manifestMutation && !sourceManifestPath_.empty()) {
        manifest = { .sourcePath = sourceManifestPath_, .mutation = manifestMutation };
        if (runtimeRoot && !runtimeManifestPath_.empty()) manifest->runtimePath = runtimeManifestPath_;
    }

    auto remaps = fileRemaps;
    const PuzzleProjectStore::Result result = PuzzleProjectStore::transact(
        document_.browserRoot, runtimeRoot,
        [&](const std::filesystem::path& root) {
            // This transaction also converts imported campaign files to canonical puzzle paths.
            // Retain any unsaved documents and their history at the published locations.
            for (const auto& original : collectPuzzles()) {
                const auto canonical = puzzleFilePath(document_.browserRoot, original.id);
                if (samePath(original.path, canonical) || std::ranges::any_of(remaps, [&](const auto& remap) {
                        return samePath(remap.sourcePath, original.path);
                    })) continue;
                remaps.push_back({ original.path, canonical, std::nullopt });
            }
            mutation(root);
        },
        manifest);
    invalidateBrowserSnapshots();
    if (!result.succeeded) {
        return refuse((result.originalsPreserved
            ? "Project change failed; original files were preserved: "
            : "Project change failed and rollback was incomplete; backups were retained: ") + result.message);
    }
    if (runtimeRoot) ++runtimePublicationRevision_;
    if (!remaps.empty()) {
        // The source/runtime transaction has committed, so paths now identify
        // their new archive locations. Remap the active document/history
        // directly; a subsequent switch caches that remapped identity.
        endStroke();
        applyPuzzleFileRemaps(remaps);
    }
    return true;
}

void PuzzleEditor::applyPuzzleFileRemaps(const PuzzleFileRemaps& remaps)
{
    const auto remapPath = [&](std::filesystem::path& path) {
        if (path.empty()) return;
        for (const PuzzleFileRemap& remap : remaps) {
            if (!samePath(remap.sourcePath, path)) continue;
            path = remap.destinationPath ? normalizedPath(*remap.destinationPath) : std::filesystem::path {};
            return;
        }
    };
    const auto remapContent = [&](Puzzle::Definition& content) {
        for (auto& selector : content.selectors) {
            if (selector.target && contains(remaps, selector.target, &PuzzleFileRemap::unassignedPuzzle)) {
                selector.target.reset();
            }
        }
    };
    reviseEveryVersion([&](DocumentVersion& version) {
        remapContent(version);
        remapPath(version.filePath);
        remapPath(version.loadedPath);
    });

    // What is known of a file goes with it, and is dropped when it is gone.
    std::map<std::filesystem::path, SavedDocument> savedDocuments;
    for (auto& [path, saved] : savedDocuments_) {
        auto moved = path;
        remapPath(moved);
        if (moved.empty()) continue;
        remapContent(saved.content);
        savedDocuments.insert_or_assign(std::move(moved), std::move(saved));
    }
    savedDocuments_ = std::move(savedDocuments);
    std::map<std::filesystem::path, DraftState> drafts;
    for (auto& [path, draft] : drafts_) {
        const auto key = draft.document.loadedPath;
        if (!key.empty()) drafts.insert_or_assign(key, std::move(draft));
    }
    drafts_ = std::move(drafts);
    trimHistory();
}

} // namespace sokoban
