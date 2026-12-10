#pragma once

#include "engine/AssetManifest.hpp"
#include "engine/PuzzleId.hpp"

#include <filesystem>
#include <optional>
#include <vector>

namespace sokoban {

struct DeletedPuzzleAssetAssociations {
    PuzzleId puzzle;
    std::vector<AssetManifest::Texture> splatMaps;
    std::optional<AssetManifest::MusicTrack> music;
};

void removePuzzleAssetAssociations(const std::filesystem::path& manifestPath, PuzzleId puzzle);

[[nodiscard]] DeletedPuzzleAssetAssociations capturePuzzleAssetAssociations(
    const std::filesystem::path& manifestPath,
    PuzzleId puzzle);
void writeDeletedPuzzleAssetAssociations(
    const std::filesystem::path& archivedPuzzle,
    const DeletedPuzzleAssetAssociations& associations);
[[nodiscard]] std::optional<DeletedPuzzleAssetAssociations>
readDeletedPuzzleAssetAssociations(const std::filesystem::path& archivedPuzzle);
void removeDeletedPuzzleAssetAssociations(
    const std::filesystem::path& archivedPuzzle);
void restorePuzzleAssetAssociations(
    const std::filesystem::path& manifestPath,
    const DeletedPuzzleAssetAssociations& associations);

} // namespace sokoban
