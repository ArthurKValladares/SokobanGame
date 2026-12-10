#pragma once

#include "engine/PuzzleId.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace sokoban {

[[nodiscard]] bool hasLegacyPuzzleFiles(const std::filesystem::path& root);
[[nodiscard]] std::filesystem::path puzzleFilePath(const std::filesystem::path& root, PuzzleId id);
[[nodiscard]] std::optional<PuzzleId> puzzleIdFromPath(const std::filesystem::path& path);
[[nodiscard]] std::filesystem::path puzzleMetadataPath(std::filesystem::path puzzleFile);
void writePuzzleMetadata(const std::filesystem::path& puzzleFile, std::string_view name,
    std::optional<PuzzleId> soundtrack);
void writePuzzleName(const std::filesystem::path& puzzleFile, std::string_view name);

// Reconstructs old save/import keys while reading or hashing legacy content.
[[nodiscard]] std::pair<int, int> legacyPuzzleAddress(PuzzleId id);

struct PuzzleCatalog {
    struct Entry {
        PuzzleId id;
        std::filesystem::path path;
        std::string name;
        // Music in the shipped manifest can be reused under any campaign-local puzzle ID.
        std::optional<PuzzleId> soundtrack {};
    };
    std::vector<Entry> puzzles;
    [[nodiscard]] std::vector<PuzzleId> ids() const;
    [[nodiscard]] const Entry* find(PuzzleId id) const noexcept;
};

enum class PuzzleCatalogEntries : uint8_t { IgnoreUnrelated, RejectUnrelated };

[[nodiscard]] PuzzleCatalog loadPuzzleCatalog(
    const std::filesystem::path& root,
    PuzzleCatalogEntries entries = PuzzleCatalogEntries::IgnoreUnrelated);

} // namespace sokoban
