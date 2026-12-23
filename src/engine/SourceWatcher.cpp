#include "engine/SourceWatcher.hpp"

#include <algorithm>
#include <chrono>
#include <system_error>
#include <utility>

namespace sokoban {
namespace {

std::optional<std::filesystem::file_time_type> folderTime(const std::filesystem::path& path)
{
    std::error_code error;
    if (!std::filesystem::is_directory(path, error) || error) return std::nullopt;
    const auto modified = std::filesystem::last_write_time(path, error);
    return error ? std::nullopt : std::optional(modified);
}

} // namespace

FolderListing::FolderListing(std::filesystem::path root, bool recursive)
    : root_(root.lexically_normal())
    , recursive_(recursive)
{
}

bool FolderListing::refresh()
{
    if (!unsettled_ && std::ranges::all_of(folders_, [](const Folder& folder) {
            return folderTime(folder.path) == folder.modified;
        })) {
        return false;
    }
    folders_.clear();
    files_.clear();
    // Each folder's time is read before its files, so that a file added while
    // they are read shows as a change on the next refresh.
    folders_.push_back({ root_, folderTime(root_) });
    for (std::size_t index = 0; index < folders_.size(); ++index) {
        if (!folders_[index].modified) continue;
        std::error_code error;
        for (std::filesystem::directory_iterator it(folders_[index].path,
                 std::filesystem::directory_options::skip_permission_denied, error);
             !error && it != std::filesystem::directory_iterator();
             it.increment(error)) {
            std::error_code entryError;
            if (it->is_regular_file(entryError)) {
                files_.push_back(it->path().lexically_normal());
            } else if (recursive_ && !entryError && it->is_directory(entryError) &&
                !it->is_symlink(entryError)) {
                folders_.push_back({ it->path(), folderTime(it->path()) });
            }
        }
    }
    const auto recent = std::filesystem::file_time_type::clock::now() - std::chrono::seconds(3);
    unsettled_ = std::ranges::any_of(folders_, [&](const Folder& folder) {
        return folder.modified && *folder.modified > recent;
    });
    return true;
}

void SourceWatcher::watchFile(const std::filesystem::path& path)
{
    const std::filesystem::path normalized = path.lexically_normal();
    if (std::ranges::find(files_, normalized) == files_.end()) {
        files_.push_back(normalized);
        pathsStale_ = true;
        if (primed_) {
            stamps_[normalized] = stampOf(normalized);
        }
    }
}

void SourceWatcher::watchTree(
    const std::filesystem::path& root,
    std::vector<std::string> extensions,
    bool reportRemovals)
{
    trees_.push_back({ FolderListing(root, true), std::move(extensions), reportRemovals });
    pathsStale_ = true;
    if (primed_) {
        refreshPaths();
        for (const std::filesystem::path& path : paths_) {
            if (!stamps_.contains(path)) {
                stamps_[path] = stampOf(path);
            }
        }
    }
}

void SourceWatcher::setWatchedFiles(
    const std::vector<std::filesystem::path>& paths)
{
    files_.clear();
    pathsStale_ = true;
    for (const std::filesystem::path& path : paths) {
        watchFile(path);
    }
    // Forget stamps nothing watches any more.
    refreshPaths();
    std::erase_if(stamps_, [&](const auto& entry) {
        return !std::ranges::binary_search(paths_, entry.first);
    });
}

SourceWatcher::Stamp SourceWatcher::stampOf(const std::filesystem::path& path)
{
    std::error_code error;
    Stamp stamp;
    if (!std::filesystem::is_regular_file(path, error) || error) {
        return stamp;
    }
    stamp.modified = std::filesystem::last_write_time(path, error);
    if (error) {
        return {};
    }
    stamp.size = std::filesystem::file_size(path, error);
    if (error) {
        return {};
    }
    stamp.exists = true;
    return stamp;
}

void SourceWatcher::refreshPaths()
{
    for (Tree& tree : trees_) {
        if (tree.listing.refresh()) pathsStale_ = true;
    }
    if (!pathsStale_) return;
    pathsStale_ = false;
    paths_ = files_;
    for (const Tree& tree : trees_) {
        for (const std::filesystem::path& path : tree.listing.files()) {
            if (std::ranges::find(tree.extensions, path.extension().string()) !=
                tree.extensions.end()) {
                paths_.push_back(path);
            }
        }
    }
    std::ranges::sort(paths_);
    const auto duplicates = std::ranges::unique(paths_);
    paths_.erase(duplicates.begin(), duplicates.end());
}

std::vector<std::filesystem::path> SourceWatcher::poll()
{
    std::vector<std::filesystem::path> changed;
    refreshPaths();
    for (const std::filesystem::path& path : paths_) {
        const Stamp stamp = stampOf(path);
        const auto found = stamps_.find(path);
        const bool differs = found == stamps_.end()
            ? stamp.exists
            : !(found->second == stamp);
        if (found == stamps_.end()) {
            stamps_.emplace(path, stamp);
        } else {
            found->second = stamp;
        }
        if (primed_ && differs && stamp.exists) {
            changed.push_back(path);
        }
    }
    std::erase_if(stamps_, [&](const auto& entry) {
        if (std::ranges::binary_search(paths_, entry.first)) {
            return false;
        }
        std::error_code error;
        if (std::filesystem::exists(entry.first, error) || error) {
            return false;
        }
        const bool report = std::ranges::any_of(trees_, [&](const Tree& tree) {
            const auto relative = entry.first.lexically_relative(tree.listing.root());
            return tree.reportRemovals && !relative.empty() &&
                *relative.begin() != ".." &&
                std::ranges::find(tree.extensions, entry.first.extension().string()) !=
                    tree.extensions.end();
        });
        if (primed_ && report && entry.second.exists) {
            changed.push_back(entry.first);
        }
        return true;
    });
    primed_ = true;
    return changed;
}

} // namespace sokoban
