#pragma once

#include "engine/ScreenLighting.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace sokoban {

// Both editors share this collection. Screens keep their own copy of an
// applied mood so drafts and exported levels can travel independently.
class MoodLibrary {
public:
    explicit MoodLibrary(std::filesystem::path path);

    [[nodiscard]] const std::vector<NamedLightingMood>& entries() const { return entries_; }
    [[nodiscard]] const std::string& status() const { return status_; }
    // Saving an existing name updates its library entry.
    [[nodiscard]] bool save(const NamedLightingMood& mood);

private:
    std::filesystem::path path_;
    std::vector<NamedLightingMood> entries_;
    std::string status_;
};

} // namespace sokoban
