#pragma once

#include "engine/BoardLighting.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

// Gameplay and both editors resolve named board moods through this collection.
class MoodLibrary {
public:
    explicit MoodLibrary(std::filesystem::path path);

    [[nodiscard]] const std::vector<NamedLightingMood>& entries() const { return entries_; }
    [[nodiscard]] const NamedLightingMood* find(std::string_view name) const;
    // The embedded copy supplies the palette when opening a board without its library.
    [[nodiscard]] const NamedLightingMood& resolve(const NamedLightingMood& embedded) const;
    [[nodiscard]] const std::string& status() const { return status_; }
    // Saving an existing name updates its library entry.
    [[nodiscard]] bool save(const NamedLightingMood& mood);

private:
    std::filesystem::path path_;
    std::vector<NamedLightingMood> entries_;
    std::string status_;
};

} // namespace sokoban
