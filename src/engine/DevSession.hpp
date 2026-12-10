#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace sokoban {

// Remember the last editor setup for explicit --edit launches. Ordinary game
// launches always enter the world recorded in the active campaign save.
struct DevSession {
    // Restore tool and layer when explicitly reopening this document.
    bool resumeOnLaunch = true;
    // The puzzle document open in the editor, as a source path. Empty when the
    // editor had nothing open.
    std::filesystem::path editorDocument;
    // Whether the editor view (rather than gameplay) was showing.
    bool editingDocument = false;
    int activeLayer = 0;
    // "tiles", "decorations", or "selectors".
    std::string tool = "tiles";
};

// Returns nullopt when the file is missing or unreadable. A damaged file is
// not an error worth stopping a launch for; the caller starts normally.
[[nodiscard]] std::optional<DevSession> loadDevSession(
    const std::filesystem::path& path);

// Atomic replacement. Throws on failure.
void saveDevSession(const std::filesystem::path& path, const DevSession& session);

} // namespace sokoban
