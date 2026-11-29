#pragma once

#include "engine/render/RuntimeTextureCatalog.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace sokoban {

// Names how a catalog is made from a manifest and its documents: what
// inspectGltfAssetDependencies reports about a document's materials and
// prepared sizes, how resolveGltfMaterialTexturesUnder and
// manifestTextureSourceIdentity turn images into texture identities, and how
// buildRuntimeTextureCatalog and collectRuntimeTextureCatalog assemble the
// result. A catalog is kept between launches under this name, so any change
// that would give the same manifest and the same files a different catalog
// must change this string, or launches will keep using catalogs from before
// the change. The sizes of the elements the prepared sizes count are recorded
// separately and need no new revision.
inline constexpr std::string_view runtimeTextureCatalogRevision =
    "runtime-texture-catalog r1";

// The size of every element type a catalog's prepared sizes count: those of
// gltfPreparedSizeElementBytes() and what collection itself adds.
[[nodiscard]] std::vector<uint64_t> runtimeTextureCatalogElementBytes();

// A catalog and what it was collected from, other than the code: the
// manifest text, by digest, and each document's size and modification time
// when it was read.
struct RuntimeTextureCatalogSnapshot {
    struct Document {
        // Relative to the asset root, spelled as the manifest first spells
        // it, which is the spelling that was opened.
        std::filesystem::path path;
        uint64_t fileBytes = 0;
        // The file clock's own count, which only the standard library that
        // wrote it can interpret. Another one finds no match and scans.
        int64_t modifiedTicks = 0;

        bool operator==(const Document&) const = default;
    };

    uint64_t manifestDigest = 0;
    std::vector<Document> documents;
    RuntimeTextureCatalog catalog;

    bool operator==(const RuntimeTextureCatalogSnapshot&) const = default;
};

// The cache file: a checked envelope around a snapshot, the catalog revision
// and the element sizes the catalog was collected with.
[[nodiscard]] std::vector<std::byte> encodeRuntimeTextureCatalogSnapshot(
    uint64_t manifestDigest,
    std::span<const RuntimeTextureCatalogSnapshot::Document> documents,
    const RuntimeTextureCatalog& catalog);
// Nothing unless the bytes are a complete file this revision wrote for these
// element sizes. A damaged, truncated or foreign file is not an error.
[[nodiscard]] std::optional<RuntimeTextureCatalogSnapshot>
decodeRuntimeTextureCatalogSnapshot(std::span<const std::byte> file);

// The same with the revision and element sizes given, so that a test can
// write the file another build would have.
[[nodiscard]] std::vector<std::byte> encodeRuntimeTextureCatalogSnapshot(
    uint64_t manifestDigest,
    std::span<const RuntimeTextureCatalogSnapshot::Document> documents,
    const RuntimeTextureCatalog& catalog,
    std::string_view revision,
    std::span<const uint64_t> elementBytes);
[[nodiscard]] std::optional<RuntimeTextureCatalogSnapshot>
decodeRuntimeTextureCatalogSnapshot(
    std::span<const std::byte> file,
    std::string_view revision,
    std::span<const uint64_t> elementBytes);

// Nothing when the file is absent, unreadable or implausibly large.
[[nodiscard]] std::optional<std::vector<std::byte>>
readRuntimeTextureCatalogCacheFile(const std::filesystem::path& path);
// Replaces the file as a whole, creating its directory. Throws on failure.
void writeRuntimeTextureCatalogCacheFile(
    const std::filesystem::path& path,
    std::span<const std::byte> file);

} // namespace sokoban
