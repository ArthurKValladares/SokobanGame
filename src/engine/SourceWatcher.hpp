#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace sokoban {

// The regular files of a folder, listed again only when one of the folders
// they came from changed. Creating, deleting or renaming a file changes its
// folder's modification time, so between such changes a refresh is a stat for
// each folder and allocates nothing, where walking the folder makes a path for
// everything in it.
class FolderListing {
public:
    FolderListing(const std::filesystem::path& root, bool recursive);

    // Returns whether the folder was listed again.
    bool refresh();
    [[nodiscard]] const std::filesystem::path& root() const { return root_; }
    // Normalized, in no particular order.
    [[nodiscard]] const std::vector<std::filesystem::path>& files() const { return files_; }

private:
    struct Folder {
        std::filesystem::path path;
        // Empty while there is no such folder.
        std::optional<std::filesystem::file_time_type> modified;
    };

    std::filesystem::path root_;
    bool recursive_;
    std::vector<Folder> folders_;
    std::vector<std::filesystem::path> files_;
    // A folder that changed just before it was listed can change again
    // without its time showing it.
    bool unsettled_ = true;
};

// Polls source files for edits made outside the game: a board saved from a
// text editor, a texture re-exported from an image editor, a manifest field
// changed by hand. Debug developer builds use it to reload those without a
// rebuild and restart (see Application::serviceSourceWatcher).
//
// Polling rather than OS notifications: it is portable, the watched set is a
// few hundred files, and a stat every half second is cheap. A file counts as
// changed when its size or modification time differs from the last poll. A
// poll that finds nothing new allocates nothing.
class SourceWatcher {
public:
    // Watches one file (it may not exist yet).
    void watchFile(const std::filesystem::path& path);
    // Watches every regular file under `root` whose extension is listed
    // (".scr", ".json"), including files created later.
    void watchTree(
        const std::filesystem::path& root,
        std::vector<std::string> extensions,
        bool reportRemovals = false);
    // Replaces the set of individually watched files, keeping the stamps of
    // files that stay watched.
    void setWatchedFiles(const std::vector<std::filesystem::path>& paths);

    // Files created or modified since the previous poll. The first poll only
    // records stamps. Removals are reported for trees that opt in.
    [[nodiscard]] std::vector<std::filesystem::path> poll();

    [[nodiscard]] std::size_t watchedCount() const { return stamps_.size(); }

private:
    struct Stamp {
        std::filesystem::file_time_type modified {};
        std::uintmax_t size = 0;
        bool exists = false;

        bool operator==(const Stamp&) const = default;
    };
    struct Tree {
        FolderListing listing;
        std::vector<std::string> extensions;
        bool reportRemovals = false;
    };

    [[nodiscard]] static Stamp stampOf(const std::filesystem::path& path);
    // Brings paths_ up to date with the files and trees watched.
    void refreshPaths();

    std::vector<std::filesystem::path> files_;
    std::vector<Tree> trees_;
    // Every path watched, sorted and each once.
    std::vector<std::filesystem::path> paths_;
    bool pathsStale_ = true;
    std::map<std::filesystem::path, Stamp> stamps_;
    bool primed_ = false;
};

} // namespace sokoban
