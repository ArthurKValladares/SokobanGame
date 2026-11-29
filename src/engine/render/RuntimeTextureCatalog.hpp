#pragma once

#include "engine/AssetManifest.hpp"
#include "engine/ContentPipeline.hpp"
#include "engine/render/GltfMesh.hpp"
#include "engine/render/TextureDescriptorSpace.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace sokoban {

struct RuntimeTextureDefinition {
    TextureSourceIdentity identity;
    std::string label;
    bool manifestOwned = false;

    bool operator==(const RuntimeTextureDefinition&) const = default;
};

[[nodiscard]] RuntimeTextureDefinition runtimeTextureDefinitionFor(
    const AssetManifest::Texture& texture);

struct RuntimeModelTextures {
    // Logical catalog indices. VulkanModelResources maps discovered entries
    // to stable high descriptor slots after the device capacity is selected.
    std::vector<uint32_t> requiredTextures;
    std::vector<PrimitiveMaterialBinding> primitiveMaterials;
    // Auto is resolved here and never reaches a draw. Keeping the effective
    // mode beside the resolved bindings makes startup and editor-added models
    // take exactly the same rendering path.
    ModelMaterialMode materialMode = ModelMaterialMode::Untextured;
    uint64_t preparedBytes = 0;

    bool operator==(const RuntimeModelTextures&) const = default;
};

// Where a collection may keep its catalog between launches, and what names
// the manifest it is collecting for.
struct RuntimeTextureCatalogCache {
    std::filesystem::path file;
    // AssetManifest::textDigest() of the text the manifest was parsed from.
    // A kept catalog is only reused under the digest it was built under, so
    // this must not be handed in for a manifest changed since it was parsed.
    uint64_t manifestDigest = 0;
};

// What a collection did with its cache, for the log and for tests.
struct RuntimeTextureCatalogCacheReport {
    enum class Outcome : uint8_t {
        // No cache was given.
        NotAsked,
        // The kept catalog was returned and no document was opened.
        Reused,
        NoFile,
        // Damaged, or kept by another revision of the scan or by a build
        // whose prepared sizes count differently sized elements.
        NotThisBuilds,
        ManifestChanged,
        DocumentsChanged,
    };
    Outcome outcome = Outcome::NotAsked;
    // The documents the kept catalog lists when one was checked, otherwise
    // those the manifest names.
    std::size_t documents = 0;
    // Kept documents whose file is no longer the one the catalog was built
    // from. Counted only when the manifest is unchanged.
    std::size_t changedDocuments = 0;
    // Documents modified too recently for a catalog built from them to be
    // kept. Any of them stops the file being written.
    std::size_t unsettledDocuments = 0;
    bool written = false;
    // Encoding and replacing the file, which happens before the catalog is
    // returned and so is part of what a launch that scans waits for.
    uint64_t writeMicroseconds = 0;
};

class RuntimeTextureCatalog {
public:
    [[nodiscard]] const std::vector<RuntimeTextureDefinition>& textures() const
    {
        return textures_;
    }
    [[nodiscard]] const RuntimeModelTextures& model(uint32_t index) const
    {
        return models_.at(index);
    }
    [[nodiscard]] uint64_t animationPreparedBytes(uint32_t index) const
    {
        return animationPreparedBytes_.at(index);
    }
    [[nodiscard]] uint32_t manifestTextureCount() const
    {
        return manifestTextureCount_;
    }
    [[nodiscard]] uint32_t discoveredTextureCount() const
    {
        return static_cast<uint32_t>(textures_.size()) - manifestTextureCount_;
    }
    // Manifest-owned slots remain at the bottom of the heap so editor-created
    // RenderTexture ids stay stable. Discovered glTF maps occupy the top of
    // the selected fixed-capacity heap, leaving the middle available for
    // later manifest appends.
    [[nodiscard]] uint32_t descriptorIndex(
        uint32_t logicalIndex,
        uint32_t descriptorCapacity) const;

    bool operator==(const RuntimeTextureCatalog&) const = default;

private:
    friend RuntimeTextureCatalog buildRuntimeTextureCatalog(
        const AssetManifest&,
        std::span<const ResolvedMaterialTexture>);
    friend RuntimeTextureCatalog collectRuntimeTextureCatalog(
        const std::filesystem::path&,
        const AssetManifest&,
        const RuntimeTextureCatalogCache*,
        RuntimeTextureCatalogCacheReport*);
    // Reads and writes the members for the cache file.
    friend struct RuntimeTextureCatalogSnapshotCodec;

    // Whether there is an entry for each of the manifest's textures, models
    // and animations, as there is in any catalog collected for it.
    [[nodiscard]] bool fits(const AssetManifest& manifest) const;

    uint32_t manifestTextureCount_ = 0;
    std::vector<RuntimeTextureDefinition> textures_;
    std::vector<RuntimeModelTextures> models_;
    std::vector<uint64_t> animationPreparedBytes_;
};

// Pure catalog assembly used by tests and by runtime collection.
[[nodiscard]] RuntimeTextureCatalog buildRuntimeTextureCatalog(
    const AssetManifest& manifest,
    std::span<const ResolvedMaterialTexture> materialTextures);

// Inspects each distinct model, attachment, and animation document without
// loading buffer or image payloads. The resulting catalog carries stable
// texture slots and decoded-size metadata for CPU admission.
//
// With a cache, the catalog kept by the last collection is returned instead,
// and no document is opened, when it was built from this manifest text and
// every document it was built from still has the size and modification time
// it had then. Otherwise the documents are scanned as without a cache and the
// file is replaced. The catalog is the same either way. The file is
// disposable: missing, damaged or kept by another build, it costs the scan
// and nothing else. RuntimeTextureCatalogCache.hpp says what a kept catalog
// depends on besides the manifest and the documents.
[[nodiscard]] RuntimeTextureCatalog collectRuntimeTextureCatalog(
    const std::filesystem::path& assetRoot,
    const AssetManifest& manifest,
    const RuntimeTextureCatalogCache* cache = nullptr,
    RuntimeTextureCatalogCacheReport* report = nullptr);

// collectRuntimeTextureCatalog() plus the startup phase line the performance
// runner reads and, with a cache, a line saying what became of it. The
// renderer uses it for its own discovery, and so does an application that
// starts discovery before the renderer exists.
[[nodiscard]] RuntimeTextureCatalog collectTimedRuntimeTextureCatalog(
    const std::filesystem::path& assetRoot,
    const AssetManifest& manifest,
    const RuntimeTextureCatalogCache* cache = nullptr);

// Reconciles a freshly collected logical catalog with a live descriptor heap.
// Existing source identities keep their descriptors. New discovered textures
// claim high slots downward, preserving both manifest ids and every descriptor
// already used by a loaded model. Returns logical-catalog to descriptor indices.
[[nodiscard]] std::vector<uint32_t> reconcileRuntimeTextureCatalog(
    const RuntimeTextureCatalog& catalog,
    TextureDescriptorSpace& descriptorSpace,
    std::vector<std::optional<RuntimeTextureDefinition>>& definitions);

// Applies a logical-to-descriptor mapping to every texture handle carried by a
// model. Startup and incremental model registration use this same operation.
[[nodiscard]] RuntimeModelTextures remapRuntimeModelTextures(
    const RuntimeModelTextures& model,
    std::span<const uint32_t> logicalToDescriptor);

} // namespace sokoban
