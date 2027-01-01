#include "engine/SolutionStore.hpp"

#include "engine/AnimationCatalog.hpp"
#include "engine/AtomicFile.hpp"
#include "engine/PuzzleCatalog.hpp"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace sokoban::solution {

namespace {

struct Stored {
    std::filesystem::path path;
    Solution solution;
};

struct CatalogPuzzle {
    PuzzleId location;
    Puzzle board;
};

std::string locationName(PuzzleId location)
{
    return "puzzle" + std::to_string(location.value);
}

// Unreadable puzzles are reported by the content pipeline.
std::multimap<std::uint64_t, CatalogPuzzle> currentPuzzles(const std::filesystem::path& root)
{
    std::multimap<std::uint64_t, CatalogPuzzle> puzzles;
    if (!std::filesystem::exists(root)) return puzzles;
    for (const auto& entry : loadPuzzleCatalog(root).puzzles) {
        try {
            const auto definition = Puzzle::loadDefinitionFromFile(entry.path);
            puzzles.emplace(puzzleDigest(definition), CatalogPuzzle {
                .location = entry.id,
                .board = Puzzle::loadFromDefinition(definition, locationName(entry.id)),
            });
        } catch (const std::exception&) {
            continue;
        }
    }
    return puzzles;
}

std::string readBytes(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw std::runtime_error("cannot read " + path.string());
    }
    return { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
}

// Parsable recordings directly inside `directory`. Files that do not parse
// are left alone.
std::vector<Stored> readRecordings(const std::filesystem::path& directory)
{
    std::vector<Stored> recordings;
    std::error_code error;
    if (!std::filesystem::is_directory(directory, error)) {
        return recordings;
    }
    for (const auto& entry :
         std::filesystem::directory_iterator(directory, error)) {
        if (entry.path().extension() != ".solution" ||
            !std::filesystem::is_regular_file(entry.symlink_status(error))) {
            continue;
        }
        try {
            recordings.push_back({ entry.path(), parse(readBytes(entry.path())) });
        } catch (const std::exception&) {
            continue;
        }
    }
    std::ranges::sort(recordings, {}, &Stored::path);
    return recordings;
}

const Stored* bestRecording(
    const std::vector<Stored>& stored, std::uint64_t digest, const Puzzle& board,
    const std::filesystem::path& preferredPath, const AnimationCatalog* animations)
{
    const Stored* best = nullptr;
    for (const Stored& entry : stored) {
        if (entry.solution.puzzleDigest != digest) {
            continue;
        }
        const std::size_t inputCount = entry.solution.run.inputCount;
        if ((best == nullptr || inputCount < best->solution.run.inputCount ||
                (inputCount == best->solution.run.inputCount &&
                    entry.path == preferredPath)) &&
            replay(board, entry.solution, animations).passed) {
            best = &entry;
        }
    }
    return best;
}

struct Placed {
    Solution solution;
    // Where the content came from; empty for the new recording.
    std::filesystem::path source;
};

struct FileChange {
    std::filesystem::path destination;
    // Null when removing an obsolete recording.
    const Solution* replacement = nullptr;
    std::filesystem::path staged;
    std::filesystem::path backup;
    bool attempted = false;
};

std::filesystem::path createStagingDirectory(const std::filesystem::path& draftsDir)
{
    std::filesystem::create_directories(draftsDir);
    if (!std::filesystem::is_directory(std::filesystem::symlink_status(draftsDir))) {
        throw std::runtime_error("draft recordings path is not a directory " + draftsDir.string());
    }
    for (int attempt = 0; attempt < 100; ++attempt) {
        auto path = draftsDir / (".txn-" + std::to_string(attempt));
        if (std::filesystem::create_directory(path)) {
            return path;
        }
    }
    throw std::runtime_error("cannot allocate a solution staging directory in " + draftsDir.string());
}

void publishChanges(
    const std::filesystem::path& solutionsDir, const std::filesystem::path& draftsDir,
    std::vector<FileChange>& files)
{
    if (files.empty()) {
        return;
    }
    const auto transaction = createStagingDirectory(draftsDir);
    const auto cleanup = [&] {
        std::error_code ignored;
        std::filesystem::remove_all(transaction, ignored);
    };
    try {
        // Synchronize the new files and exact originals before touching the
        // store. Backups use the same relative paths as the live recordings.
        for (FileChange& change : files) {
            const auto relative = change.destination.lexically_relative(solutionsDir);
            const auto status = std::filesystem::symlink_status(change.destination);
            if (std::filesystem::exists(status)) {
                if (!std::filesystem::is_regular_file(status)) {
                    throw std::runtime_error("recording path is not a regular file " +
                        change.destination.string());
                }
                change.backup = transaction / "old" / relative;
                std::filesystem::create_directories(change.backup.parent_path());
                atomicFile::write(change.backup, readBytes(change.destination));
            }
            if (change.replacement != nullptr) {
                change.staged = transaction / "new" / relative;
                std::filesystem::create_directories(change.staged.parent_path());
                atomicFile::write(change.staged, serialize(*change.replacement));
            }
        }
        for (FileChange& change : files) {
            // Atomic replacement can report a final synchronization failure
            // after the new file has been installed.
            change.attempted = true;
            if (change.replacement != nullptr) {
                atomicFile::replace(change.destination, change.staged);
            } else {
                std::filesystem::remove(change.destination);
            }
        }
    } catch (const std::exception& failure) {
        std::string rollbackErrors;
        for (const auto& change : files | std::views::reverse) {
            if (!change.attempted) {
                continue;
            }
            try {
                // An install which left its source in place or a removal
                // which left its target alone has nothing to undo.
                const auto& remaining = change.replacement != nullptr
                    ? change.staged : change.destination;
                if (std::filesystem::exists(remaining)) {
                    continue;
                }
                if (change.backup.empty()) {
                    std::filesystem::remove(change.destination);
                } else {
                    auto restoration = change.backup;
                    restoration += ".r";
                    std::filesystem::copy_file(change.backup, restoration);
                    atomicFile::replace(change.destination, restoration);
                }
            } catch (const std::exception& rollbackFailure) {
                rollbackErrors += "\nCannot restore " + change.destination.string() +
                    " (" + rollbackFailure.what() + ')';
            }
        }
        if (!rollbackErrors.empty()) {
            throw std::runtime_error(std::string(failure.what()) +
                "\nOriginal backups are available in " + (transaction / "old").string() +
                rollbackErrors);
        }
        cleanup();
        throw;
    }
    cleanup();
}

} // namespace

std::vector<StoreChange> reconcileStore(
    const std::filesystem::path& campaignRoot,
    const std::filesystem::path& solutionsDir,
    const std::optional<SolveToStore>& solve)
{
    static std::mutex storeMutex;
    const std::scoped_lock lock(storeMutex);
    const std::filesystem::path draftsDir = solutionsDir / "drafts";
    const auto puzzles = currentPuzzles(campaignRoot);
    std::vector<Stored> stored = readRecordings(solutionsDir);
    for (Stored& draft : readRecordings(draftsDir)) {
        stored.push_back(std::move(draft));
    }
    const bool needsAnimations = (solve && !solve->frames.empty()) || !stored.empty();
    const auto animations = needsAnimations
        ? loadReplayAnimationCatalog(campaignRoot.parent_path() / "assets") : std::nullopt;

    std::vector<StoreChange> changes;
    std::optional<Solution> candidate;
    std::optional<Puzzle> draftPuzzle;
    if (solve) {
        const std::uint64_t digest = puzzleDigest(solve->definition);
        const auto puzzle = puzzles.find(digest);
        if (puzzle == puzzles.end()) {
            draftPuzzle.emplace(Puzzle::loadFromDefinition(solve->definition, solve->name));
        }
        const Puzzle& board = draftPuzzle ? *draftPuzzle : puzzle->second.board;
        const std::string recordedFor = draftPuzzle
            ? solve->name : locationName(puzzle->second.location);
        Recording recording = recordTimed(board, solve->definition, solve->frames,
            recordedFor, animations ? &*animations : nullptr, solve->playingDraft);
        if (recording.solved) {
            candidate = std::move(recording.solution);
        } else {
            changes.push_back({
                .kind = StoreChange::Kind::NotRecorded,
                .message = "Timed replay failed (" + recording.error + ").",
            });
        }
    }

    const auto draftPath = [&](std::uint64_t digest) {
        return draftsDir / (digestText(digest) + ".solution");
    };
    std::map<std::filesystem::path, Placed> layout;
    std::set<std::uint64_t> verifiedDigests;

    // Ties keep the shortest verified recording already in place.
    const auto placeVerified = [&](std::uint64_t digest, const Stored* best,
                                   const std::filesystem::path& target,
                                   std::string_view recordedFor) {
        const bool hasCandidate = candidate && candidate->puzzleDigest == digest;
        if (best == nullptr && !hasCandidate) {
            return;
        }
        verifiedDigests.insert(digest);
        if (hasCandidate && (best == nullptr ||
                candidate->run.inputCount < best->solution.run.inputCount)) {
            layout[target] = { .solution = *candidate, .source = {} };
            return;
        }

        Placed placed { .solution = best->solution, .source = best->path };
        if (best->path != target && !recordedFor.empty()) {
            placed.solution.recordedFor = recordedFor;
        }
        layout[target] = std::move(placed);
        if (hasCandidate) {
            changes.push_back({
                .kind = StoreChange::Kind::KeptExisting,
                .file = target,
                .inputCount = best->solution.run.inputCount,
            });
        }
    };
    const AnimationCatalog* replayAnimations = animations ? &*animations : nullptr;
    for (const auto& [digest, puzzle] : puzzles) {
        const auto target = solutionsDir / fileNameFor(puzzle.location);
        const Stored* best = bestRecording(
            stored, digest, puzzle.board, target, replayAnimations);
        placeVerified(digest, best, target, locationName(puzzle.location));
    }
    if (candidate && draftPuzzle) {
        const auto digest = candidate->puzzleDigest;
        const auto preferred = draftPath(digest);
        const Stored* best = bestRecording(
            stored, digest, *draftPuzzle, preferred, replayAnimations);
        const auto& target = best && !layout.contains(best->path) ? best->path : preferred;
        placeVerified(digest, best, target, {});
    }

    // Keep recordings without a verified replacement, including those for
    // unavailable layouts. If displaced, park them without replacing an
    // existing draft whose content cannot be verified here.
    std::vector<const Stored*> displaced;
    for (const Stored& entry : stored) {
        if (verifiedDigests.contains(entry.solution.puzzleDigest)) {
            continue;
        }
        if (layout.contains(entry.path)) {
            displaced.push_back(&entry);
        } else {
            layout[entry.path] = { .solution = entry.solution, .source = entry.path };
        }
    }
    for (const Stored* entry : displaced) {
        const auto digest = entry->solution.puzzleDigest;
        auto path = draftPath(digest);
        for (std::size_t suffix = 1; layout.contains(path) ||
             std::filesystem::exists(std::filesystem::symlink_status(path)); ++suffix) {
            path = draftsDir / (digestText(digest) + '-' + std::to_string(suffix) + ".solution");
        }
        layout[path] = { .solution = entry->solution, .source = entry->path };
    }

    std::vector<FileChange> files;
    for (const auto& [path, placed] : layout) {
        if (placed.source == path) {
            const auto original = std::ranges::find(stored, path, &Stored::path);
            if (original != stored.end() &&
                original->solution == placed.solution) {
                continue;
            }
        }
        files.push_back({ .destination = path, .replacement = &placed.solution });
        changes.push_back({
            .kind = placed.source.empty() ? StoreChange::Kind::Saved
                                          : StoreChange::Kind::Moved,
            .file = path,
            .inputCount = placed.solution.run.inputCount,
            .message = placed.source.empty()
                ? std::string {}
                : "from " + placed.source.filename().string(),
        });
    }
    for (const Stored& entry : stored) {
        if (!layout.contains(entry.path)) {
            files.push_back({ .destination = entry.path });
        }
    }
    publishChanges(solutionsDir, draftsDir, files);
    return changes;
}

std::vector<Solution> findRecordings(const std::filesystem::path& solutionsDir,
    const Puzzle::Definition& definition, std::string_view name)
{
    const auto digest = puzzleDigest(definition);
    std::vector<Stored> found;
    for (const auto& directory : { solutionsDir, solutionsDir / "drafts" }) {
        for (Stored& stored : readRecordings(directory)) {
            const auto& solution = stored.solution;
            if (solution.puzzleDigest == digest || (!name.empty() && solution.recordedFor == name))
                found.push_back(std::move(stored));
        }
    }
    const auto age = [](const Stored& stored) {
        std::error_code ignored;
        return std::filesystem::last_write_time(stored.path, ignored);
    };
    std::ranges::sort(found, [&](const Stored& left, const Stored& right) {
        const bool leftExact = left.solution.puzzleDigest == digest;
        const bool rightExact = right.solution.puzzleDigest == digest;
        if (leftExact != rightExact) return leftExact;
        if (leftExact) return left.solution.run.inputCount < right.solution.run.inputCount;
        return age(left) > age(right);
    });
    std::vector<Solution> solutions;
    for (Stored& stored : found) solutions.push_back(std::move(stored.solution));
    return solutions;
}

std::map<std::uint64_t, Solution> shortestRecordings(const std::filesystem::path& solutionsDir)
{
    std::map<std::uint64_t, Solution> shortest;
    for (const auto& directory : { solutionsDir, solutionsDir / "drafts" }) {
        for (Stored& stored : readRecordings(directory)) {
            const auto digest = stored.solution.puzzleDigest;
            const auto known = shortest.find(digest);
            if (known == shortest.end() || stored.solution.run.inputCount < known->second.run.inputCount)
                shortest.insert_or_assign(digest, std::move(stored.solution));
        }
    }
    return shortest;
}

} // namespace sokoban::solution
