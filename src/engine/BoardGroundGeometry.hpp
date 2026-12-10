#pragma once

#include "engine/AssetManifest.hpp"
#include "engine/Puzzle.hpp"
#include "engine/render/ProcessedGroundArtifact.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>

namespace sokoban {

// Compile authored static ground in the board's final world coordinates. A
// composed overworld must be normalized/composed before it reaches this API;
// fracture patterns cannot be translated from independent screen-local bakes.
[[nodiscard]] ProcessedGroundArtifact compileBoardGroundGeometry(
    const Puzzle& puzzle, const AssetManifest& manifest);

// Native modules already contain their final edges/sides. Only legacy source
// models need a generated .grm package artifact or runtime artifact lookup.
[[nodiscard]] bool boardHasLegacyGroundGeometry(const Puzzle& puzzle, const AssetManifest& manifest);

// Stable semantic identity of the authored ground and its model eligibility.
// Camera, paint, actors, non-ground cells and surrounding empty extent are
// excluded. Compiler revision and the baked rim profile are included.
[[nodiscard]] uint64_t boardGroundGeometryFingerprint(
    const Puzzle& puzzle, const AssetManifest& manifest);

// Source paths are relative to campaign/. Returns a path relative to the content
// root, and rejects absolute paths, parent traversal and unsupported sources.
[[nodiscard]] std::filesystem::path groundGeometryArtifactPath(
    const std::filesystem::path& relativeToCampaign);

// A main-thread loader retaining only the current board's owning artifact.
// Frames can retain their shared pointer after a board switch or invalidation.
// The revision is a caller-supplied change hint; a stable path/root/revision
// performs neither filesystem work nor semantic scans or allocations. Source
// publication and manifest reloads must invalidate the store to retry files.
class RuntimeGroundGeometryStore {
public:
    [[nodiscard]] std::shared_ptr<const ProcessedGroundArtifact> get(
        const std::filesystem::path& relativeSource,
        const Puzzle& puzzle,
        const AssetManifest& manifest,
        uint64_t sourceRevision,
        const std::filesystem::path& contentRoot);

    void invalidate() noexcept;

private:
    std::filesystem::path sourcePath_;
    std::filesystem::path contentRoot_;
    uint64_t sourceRevision_ = 0;
    std::shared_ptr<const ProcessedGroundArtifact> artifact_;
    bool initialized_ = false;
};

} // namespace sokoban
