#include "engine/render/RuntimeTextureCatalog.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/Log.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/render/RuntimeTextureCatalogCache.hpp"
#include "engine/render/TextureDescriptorSpace.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <exception>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace sokoban {
namespace {

std::string documentKey(const std::filesystem::path& path)
{
    std::string key = path.lexically_normal().generic_string();
#ifdef _WIN32
    std::ranges::transform(key, key.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
#endif
    return key;
}

void requireOnce(std::vector<uint32_t>& required, uint32_t texture)
{
    if (std::ranges::find(required, texture) == required.end()) {
        required.push_back(texture);
    }
}

uint64_t saturatedAdd(uint64_t left, uint64_t right)
{
    if (left > std::numeric_limits<uint64_t>::max() - right) {
        return std::numeric_limits<uint64_t>::max();
    }
    return left + right;
}

uint64_t microsecondsSince(std::chrono::steady_clock::time_point started)
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - started).count());
}

// What collection adds to a model's prepared size for each attachment, beyond
// the document estimates. Named here so that
// runtimeTextureCatalogElementBytes() reports the size collection uses.
constexpr uint64_t skinnedAttachmentBytes = sizeof(SkinnedAttachment);

// How long a document must have gone unmodified before a catalog built from
// it is kept. A file written again within one step of its file system's
// clock keeps its modification time, and can keep its size, so a catalog
// built from a file that fresh could later be taken for one built from
// different bytes. FAT's two-second step is the coarsest in use.
constexpr std::chrono::seconds cacheSettleTime { 3 };

// What a kept catalog's documents are checked against.
struct DocumentFile {
    uint64_t bytes = 0;
    int64_t modifiedTicks = 0;
    bool settled = false;
};

// Nothing for anything but a regular file whose size and time can be read.
std::optional<DocumentFile> documentFile(
    const std::filesystem::path& path,
    std::filesystem::file_time_type scanStarted)
{
    std::error_code error;
    const std::filesystem::directory_entry entry(path, error);
    if (error || !entry.is_regular_file(error) || error) {
        return std::nullopt;
    }
    const std::uintmax_t bytes = entry.file_size(error);
    if (error) {
        return std::nullopt;
    }
    const std::filesystem::file_time_type modified =
        entry.last_write_time(error);
    if (error) {
        return std::nullopt;
    }
    return DocumentFile {
        .bytes = static_cast<uint64_t>(bytes),
        .modifiedTicks =
            static_cast<int64_t>(modified.time_since_epoch().count()),
        .settled = modified <= scanStarted - cacheSettleTime,
    };
}

// The catalog the cache file keeps, when it was built from this manifest text
// and from documents that are all still the files they were. Opens none of
// them: a size and a time are read for each.
std::optional<RuntimeTextureCatalog> keptCatalog(
    const std::filesystem::path& assetRoot,
    const RuntimeTextureCatalogCache& cache,
    RuntimeTextureCatalogCacheReport& report)
{
    using Outcome = RuntimeTextureCatalogCacheReport::Outcome;
    const std::optional<std::vector<std::byte>> file =
        readRuntimeTextureCatalogCacheFile(cache.file);
    if (!file) {
        report.outcome = Outcome::NoFile;
        return std::nullopt;
    }
    std::optional<RuntimeTextureCatalogSnapshot> snapshot =
        decodeRuntimeTextureCatalogSnapshot(*file);
    if (!snapshot) {
        report.outcome = Outcome::NotThisBuilds;
        return std::nullopt;
    }
    if (snapshot->manifestDigest != cache.manifestDigest) {
        report.outcome = Outcome::ManifestChanged;
        return std::nullopt;
    }

    const std::vector<RuntimeTextureCatalogSnapshot::Document>& documents =
        snapshot->documents;
    const std::filesystem::file_time_type now =
        std::filesystem::file_time_type::clock::now();
    std::atomic<std::size_t> changed { 0 };
    taskSystem().parallelFor(
        documents.size(), 16, [&](std::size_t begin, std::size_t end) {
            std::size_t changedHere = 0;
            for (std::size_t index = begin; index < end; ++index) {
                const RuntimeTextureCatalogSnapshot::Document& document =
                    documents[index];
                const std::optional<DocumentFile> current =
                    documentFile(assetRoot / document.path, now);
                if (!current || current->bytes != document.fileBytes ||
                    current->modifiedTicks != document.modifiedTicks) {
                    ++changedHere;
                }
            }
            changed.fetch_add(changedHere, std::memory_order_relaxed);
        });
    report.documents = documents.size();
    report.changedDocuments = changed.load(std::memory_order_relaxed);
    if (report.changedDocuments != 0) {
        report.outcome = Outcome::DocumentsChanged;
        return std::nullopt;
    }
    report.outcome = Outcome::Reused;
    return std::move(snapshot->catalog);
}

} // namespace

std::vector<uint64_t> runtimeTextureCatalogElementBytes()
{
    std::vector<uint64_t> bytes = gltfPreparedSizeElementBytes();
    bytes.push_back(skinnedAttachmentBytes);
    return bytes;
}

bool RuntimeTextureCatalog::fits(const AssetManifest& manifest) const
{
    return manifestTextureCount_ == manifest.textures().size() &&
        models_.size() == manifest.models().size() &&
        animationPreparedBytes_.size() == manifest.animations().size();
}

RuntimeTextureDefinition runtimeTextureDefinitionFor(
    const AssetManifest::Texture& texture)
{
    return {
        .identity = manifestTextureSourceIdentity(texture, texture.path),
        .label = "texture '" + texture.name + "'",
        .manifestOwned = true,
    };
}

uint32_t RuntimeTextureCatalog::descriptorIndex(
    uint32_t logicalIndex,
    uint32_t descriptorCapacity) const
{
    if (logicalIndex >= textures_.size() ||
        textures_.size() > descriptorCapacity) {
        throw std::out_of_range(
            "Runtime texture index or descriptor capacity is invalid");
    }
    // Kept ahead of the overlap test, exactly as before: a manifest index is
    // answerable even from a heap whose ranges collide, and callers rely on
    // that. Only the discovered half needs a well-formed partition.
    if (logicalIndex < manifestTextureCount_) {
        return logicalIndex;
    }
    // The partition arithmetic is shared with the renderer, which lays out
    // the same heap from the other side; only this error is ours.
    const uint32_t discoveredBase = TextureDescriptorSpace::discoveredBaseFor(
        descriptorCapacity, discoveredTextureCount());
    if (TextureDescriptorSpace::rangesOverlap(
            manifestTextureCount_, discoveredBase)) {
        throw std::out_of_range(
            "Runtime texture ranges overlap in the descriptor heap");
    }
    return TextureDescriptorSpace::descriptorIndexFor(
        logicalIndex, manifestTextureCount_, discoveredBase);
}

RuntimeTextureCatalog buildRuntimeTextureCatalog(
    const AssetManifest& manifest,
    std::span<const ResolvedMaterialTexture> materialTextures)
{
    if (manifest.textures().size() > std::numeric_limits<uint32_t>::max()) {
        throw std::runtime_error("Manifest texture catalog is too large");
    }

    RuntimeTextureCatalog catalog;
    catalog.manifestTextureCount_ =
        static_cast<uint32_t>(manifest.textures().size());
    catalog.textures_.reserve(
        manifest.textures().size() + materialTextures.size());

    std::unordered_map<std::string, uint32_t> logicalIndexByIdentity;
    for (uint32_t index = 0; index < manifest.textures().size(); ++index) {
        const AssetManifest::Texture& texture = manifest.textures()[index];
        RuntimeTextureDefinition definition =
            runtimeTextureDefinitionFor(texture);
        logicalIndexByIdentity.try_emplace(
            textureSourceIdentityKey(definition.identity), index);
        catalog.textures_.push_back(std::move(definition));
    }

    catalog.models_.resize(manifest.models().size());
    catalog.animationPreparedBytes_.resize(manifest.animations().size());
    std::unordered_map<std::string, std::vector<uint32_t>> modelsByDocument;
    for (uint32_t index = 0; index < manifest.models().size(); ++index) {
        const AssetManifest::Model& definition = manifest.models()[index];
        modelsByDocument[documentKey(definition.path)].push_back(index);
        RuntimeModelTextures& model = catalog.models_[index];
        model.materialMode = definition.materialMode == ModelMaterialMode::Auto
            ? ModelMaterialMode::PrimitiveMaterials
            : definition.materialMode;
        model.primitiveMaterials.resize(definition.primitiveMaterials.size());
        for (PrimitiveMaterialBinding& binding : model.primitiveMaterials) {
            binding.bindBaseColorTexture = false;
        }
        if (definition.materialMode == ModelMaterialMode::SingleTexture) {
            requireOnce(model.requiredTextures, definition.textureIndex);
        } else if (
            definition.materialMode == ModelMaterialMode::PrimitiveMaterials) {
            for (uint32_t materialIndex = 0;
                 materialIndex < definition.primitiveMaterials.size();
                 ++materialIndex) {
                const AssetManifest::Model::PrimitiveMaterial& source =
                    definition.primitiveMaterials[materialIndex];
                PrimitiveMaterialBinding& binding =
                    model.primitiveMaterials[materialIndex];
                binding.textureIndex = source.textureIndex;
                binding.flags = source.scrollV
                    ? PrimitiveMaterialScrollV
                    : PrimitiveMaterialNone;
                binding.bindBaseColorTexture = true;
                requireOnce(model.requiredTextures, source.textureIndex);
            }
        }
    }

    for (const ResolvedMaterialTexture& texture : materialTextures) {
        const auto modelsIt = modelsByDocument.find(documentKey(texture.document));
        if (modelsIt == modelsByDocument.end()) {
            continue;
        }
        const auto acceptsTexture = [&](uint32_t modelIndex) {
            const ModelMaterialMode mode =
                manifest.models()[modelIndex].materialMode;
            return mode != ModelMaterialMode::Untextured &&
                (texture.semantic != MaterialTextureSemantic::BaseColor ||
                    mode == ModelMaterialMode::Auto);
        };
        if (std::ranges::none_of(modelsIt->second, acceptsTexture)) {
            continue;
        }

        const std::string identityKey =
            textureSourceIdentityKey(texture.identity);
        uint32_t logicalIndex = 0;
        const auto existing = logicalIndexByIdentity.find(identityKey);
        if (existing != logicalIndexByIdentity.end()) {
            logicalIndex = existing->second;
        } else {
            if (catalog.textures_.size() >=
                std::numeric_limits<uint32_t>::max()) {
                throw std::runtime_error("Runtime texture catalog is too large");
            }
            logicalIndex = static_cast<uint32_t>(catalog.textures_.size());
            logicalIndexByIdentity.emplace(identityKey, logicalIndex);
            catalog.textures_.push_back({
                .identity = texture.identity,
                .label = texture.assetLabel + ", material " +
                    std::to_string(texture.materialIndex) + " '" +
                    texture.materialName + "', texture '" +
                    texture.textureName + "'",
            });
        }

        for (uint32_t modelIndex : modelsIt->second) {
            // `none` is an explicit opt-out. Manifest base-colour mappings are
            // overrides, while every other core map can still augment them.
            if (!acceptsTexture(modelIndex)) {
                continue;
            }
            RuntimeModelTextures& model = catalog.models_[modelIndex];
            if (model.primitiveMaterials.size() <= texture.materialIndex) {
                const std::size_t previousSize =
                    model.primitiveMaterials.size();
                model.primitiveMaterials.resize(texture.materialIndex + 1);
                for (std::size_t index = previousSize;
                     index < model.primitiveMaterials.size();
                     ++index) {
                    model.primitiveMaterials[index].bindBaseColorTexture =
                        false;
                }
            }
            PrimitiveMaterialBinding& binding =
                model.primitiveMaterials[texture.materialIndex];
            switch (texture.semantic) {
            case MaterialTextureSemantic::BaseColor:
                binding.textureIndex = logicalIndex;
                binding.bindBaseColorTexture = true;
                break;
            case MaterialTextureSemantic::Normal:
                binding.normalTextureIndex = logicalIndex;
                break;
            case MaterialTextureSemantic::MetallicRoughness:
                binding.metallicRoughnessTextureIndex = logicalIndex;
                break;
            case MaterialTextureSemantic::Emissive:
                binding.emissiveTextureIndex = logicalIndex;
                break;
            case MaterialTextureSemantic::Occlusion:
                binding.occlusionTextureIndex = logicalIndex;
                break;
            }
            requireOnce(model.requiredTextures, logicalIndex);
        }
    }

    return catalog;
}

RuntimeTextureCatalog collectRuntimeTextureCatalog(
    const std::filesystem::path& assetRoot,
    const AssetManifest& manifest,
    const RuntimeTextureCatalogCache* cache,
    RuntimeTextureCatalogCacheReport* report)
{
    using Outcome = RuntimeTextureCatalogCacheReport::Outcome;
    RuntimeTextureCatalogCacheReport unreported;
    RuntimeTextureCatalogCacheReport& cacheReport =
        report != nullptr ? *report : unreported;
    cacheReport = {};
    const bool caching = cache != nullptr && !cache->file.empty();
    if (caching) {
        std::optional<RuntimeTextureCatalog> kept =
            keptCatalog(assetRoot, *cache, cacheReport);
        if (kept) {
            if (kept->fits(manifest)) {
                return std::move(*kept);
            }
            // The digest handed in named a manifest of another shape.
            // Nothing kept under it can be this manifest's catalog.
            cacheReport.outcome = Outcome::ManifestChanged;
        }
    }
    // Taken before any document is read, so that a write racing the scan
    // leaves the document looking too fresh to keep rather than settled.
    const std::filesystem::file_time_type scanStarted =
        std::filesystem::file_time_type::clock::now();

    // One entry per distinct glTF document, in the order the manifest first
    // names it. Inspecting a document parses its JSON and resolving its
    // materials walks the result; both depend on that document alone, so the
    // documents are processed in parallel and merged in manifest order.
    struct Document {
        // The spelling of the first reference, which is the one opened.
        std::filesystem::path path;
        // Set by the first model that names the document as its own file.
        // Attachments and animations are inspected but contribute no
        // material textures.
        bool resolvesMaterials = false;
        std::filesystem::path materialPath;
        std::string materialLabel;
        GltfAssetDependencies dependencies;
        std::vector<ResolvedMaterialTexture> materialTextures;
        // The file as it was just before it was read, when there is a cache
        // to record that in.
        std::optional<DocumentFile> file;
        std::exception_ptr inspectFailure;
        std::exception_ptr resolveFailure;
    };
    // What a sequential walk of the manifest would do, in its order. A failure
    // is reported for the earliest step that failed, so the message does not
    // depend on which worker happened to reach its document first.
    struct Step {
        std::size_t document = 0;
        bool resolve = false;
    };
    std::vector<Document> documents;
    std::vector<Step> steps;
    std::unordered_map<std::string, std::size_t> documentByKey;
    const auto documentFor = [&](const std::filesystem::path& relative) {
        const auto [entry, added] =
            documentByKey.try_emplace(documentKey(relative), documents.size());
        if (added) {
            documents.push_back({ .path = relative });
            steps.push_back({ .document = entry->second });
        }
        return entry->second;
    };

    std::vector<std::size_t> modelDocuments;
    std::vector<std::vector<std::size_t>> attachmentDocuments;
    modelDocuments.reserve(manifest.models().size());
    attachmentDocuments.reserve(manifest.models().size());
    for (const AssetManifest::Model& model : manifest.models()) {
        const std::size_t index = documentFor(model.path);
        modelDocuments.push_back(index);
        if (!documents[index].resolvesMaterials) {
            documents[index].resolvesMaterials = true;
            documents[index].materialPath = model.path;
            documents[index].materialLabel = "model '" + model.name + "'";
            steps.push_back({ .document = index, .resolve = true });
        }
        std::vector<std::size_t>& attachments =
            attachmentDocuments.emplace_back();
        attachments.reserve(model.attachments.size());
        for (const AssetManifest::Model::Attachment& attachment :
             model.attachments) {
            attachments.push_back(documentFor(attachment.path));
        }
    }
    std::vector<std::size_t> animationDocuments;
    animationDocuments.reserve(manifest.animations().size());
    for (const AssetManifest::Animation& animation : manifest.animations()) {
        animationDocuments.push_back(documentFor(animation.path));
    }

    // Resolved once for the whole catalog. Resolving it per document cost two
    // extra file-system round trips for each of several hundred models.
    std::filesystem::path canonicalRoot;
    std::exception_ptr rootFailure;
    try {
        canonicalRoot = canonicalAssetRoot(assetRoot);
    } catch (...) {
        rootFailure = std::current_exception();
    }

    taskSystem().parallelFor(
        documents.size(), 4, [&](std::size_t begin, std::size_t end) {
            for (std::size_t index = begin; index < end; ++index) {
                Document& document = documents[index];
                if (caching) {
                    document.file = documentFile(
                        assetRoot / document.path, scanStarted);
                }
                try {
                    document.dependencies =
                        inspectGltfAssetDependencies(assetRoot / document.path);
                } catch (...) {
                    document.inspectFailure = std::current_exception();
                    continue;
                }
                if (!document.resolvesMaterials) {
                    continue;
                }
                if (rootFailure) {
                    document.resolveFailure = rootFailure;
                    continue;
                }
                try {
                    document.materialTextures =
                        resolveGltfMaterialTexturesUnder(
                            canonicalRoot,
                            document.materialPath,
                            document.materialLabel,
                            document.dependencies);
                } catch (...) {
                    document.resolveFailure = std::current_exception();
                }
            }
        });

    std::vector<ResolvedMaterialTexture> textures;
    for (const Step& step : steps) {
        Document& document = documents[step.document];
        if (document.inspectFailure) {
            std::rethrow_exception(document.inspectFailure);
        }
        if (!step.resolve) {
            continue;
        }
        if (document.resolveFailure) {
            std::rethrow_exception(document.resolveFailure);
        }
        textures.insert(
            textures.end(),
            std::make_move_iterator(document.materialTextures.begin()),
            std::make_move_iterator(document.materialTextures.end()));
        document.materialTextures.clear();
    }

    RuntimeTextureCatalog catalog =
        buildRuntimeTextureCatalog(manifest, textures);
    for (uint32_t modelIndex = 0;
         modelIndex < manifest.models().size();
         ++modelIndex) {
        const AssetManifest::Model& model = manifest.models()[modelIndex];
        const GltfAssetDependencies& dependencies =
            documents[modelDocuments[modelIndex]].dependencies;
        RuntimeModelTextures& runtime = catalog.models_[modelIndex];
        if (model.materialMode == ModelMaterialMode::Auto &&
            runtime.primitiveMaterials.size() < dependencies.materials.size()) {
            // Texture discovery cannot see constant-only material slots. Auto
            // bindings still cover those slots so the loader retains their
            // authored factors without treating them as missing overrides.
            // Explicit manifest mappings keep their existing slot validation.
            const std::size_t previousSize = runtime.primitiveMaterials.size();
            runtime.primitiveMaterials.resize(dependencies.materials.size());
            for (std::size_t index = previousSize;
                 index < runtime.primitiveMaterials.size();
                 ++index) {
                runtime.primitiveMaterials[index].bindBaseColorTexture = false;
            }
        }
        const GltfPreparedSizeMetadata& prepared =
            dependencies.preparedSizes;
        uint64_t bytes = model.geometry == ModelGeometry::Skinned
            ? prepared.skinnedMeshBytes
            : prepared.staticMeshBytes;
        for (const std::size_t attachment : attachmentDocuments[modelIndex]) {
            const GltfPreparedSizeMetadata& attachmentPrepared =
                documents[attachment].dependencies.preparedSizes;
            bytes = saturatedAdd(bytes, attachmentPrepared.staticMeshBytes);
            bytes = saturatedAdd(bytes, attachmentPrepared.materialBytes);
            bytes = saturatedAdd(bytes, skinnedAttachmentBytes);
        }
        runtime.preparedBytes = bytes;
    }
    for (uint32_t animationIndex = 0;
         animationIndex < manifest.animations().size();
         ++animationIndex) {
        const AssetManifest::Animation& animation =
            manifest.animations()[animationIndex];
        const std::vector<uint64_t>& estimates =
            documents[animationDocuments[animationIndex]]
                .dependencies.preparedSizes.animationBytes;
        const uint32_t clipIndex =
            animationIndexFromManifestClip(animation.clip);
        if (clipIndex >= estimates.size()) {
            throw std::runtime_error(
                "Animation '" + animation.name +
                "' references a clip outside its glTF document");
        }
        catalog.animationPreparedBytes_[animationIndex] =
            estimates[clipIndex];
    }

    if (caching) {
        const auto started = std::chrono::steady_clock::now();
        cacheReport.documents = documents.size();
        std::vector<RuntimeTextureCatalogSnapshot::Document> kept;
        kept.reserve(documents.size());
        for (const Document& document : documents) {
            if (!document.file || !document.file->settled) {
                ++cacheReport.unsettledDocuments;
                continue;
            }
            kept.push_back({
                .path = document.path,
                .fileBytes = document.file->bytes,
                .modifiedTicks = document.file->modifiedTicks,
            });
        }
        // All or nothing: a catalog is only as current as the least settled
        // document it was built from.
        if (cacheReport.unsettledDocuments == 0) {
            try {
                writeRuntimeTextureCatalogCacheFile(
                    cache->file,
                    encodeRuntimeTextureCatalogSnapshot(
                        cache->manifestDigest, kept, catalog));
                cacheReport.written = true;
            } catch (const std::exception& error) {
                log::warning(log::Category::Rendering)
                    << "Texture catalog cache was not written: "
                    << error.what();
            }
        }
        cacheReport.writeMicroseconds = microsecondsSince(started);
    }
    return catalog;
}

std::vector<uint32_t> reconcileRuntimeTextureCatalog(
    const RuntimeTextureCatalog& catalog,
    TextureDescriptorSpace& descriptorSpace,
    std::vector<std::optional<RuntimeTextureDefinition>>& definitions)
{
    if (definitions.size() != descriptorSpace.capacity() ||
        catalog.manifestTextureCount() != descriptorSpace.manifestCount()) {
        throw std::runtime_error(
            "Runtime texture catalog does not match the live descriptor heap");
    }

    std::unordered_map<std::string, uint32_t> descriptorByIdentity;
    for (uint32_t logicalIndex = 0;
         logicalIndex < catalog.manifestTextureCount();
         ++logicalIndex) {
        if (!definitions[logicalIndex] ||
            textureSourceIdentityKey(definitions[logicalIndex]->identity) !=
                textureSourceIdentityKey(catalog.textures()[logicalIndex].identity)) {
            throw std::runtime_error(
                "Manifest texture definitions changed while synchronizing models");
        }
        descriptorByIdentity.try_emplace(
            textureSourceIdentityKey(definitions[logicalIndex]->identity),
            logicalIndex);
    }
    for (uint32_t descriptor : descriptorSpace.active()) {
        if (descriptor < descriptorSpace.manifestCount()) {
            continue;
        }
        if (descriptor >= definitions.size() || !definitions[descriptor]) {
            throw std::runtime_error(
                "Active texture descriptor has no runtime definition");
        }
        descriptorByIdentity.try_emplace(
            textureSourceIdentityKey(definitions[descriptor]->identity),
            descriptor);
    }

    std::unordered_set<std::string> missingIdentities;
    for (uint32_t logicalIndex = catalog.manifestTextureCount();
         logicalIndex < catalog.textures().size();
         ++logicalIndex) {
        const std::string key = textureSourceIdentityKey(
            catalog.textures()[logicalIndex].identity);
        if (!descriptorByIdentity.contains(key)) {
            missingIdentities.insert(key);
        }
    }
    if (missingIdentities.size() > descriptorSpace.manifestHeadroom()) {
        throw std::runtime_error(
            "Discovered model textures exceed the remaining descriptor capacity");
    }

    std::vector<uint32_t> logicalToDescriptor(catalog.textures().size());
    for (uint32_t logicalIndex = 0;
         logicalIndex < catalog.manifestTextureCount();
         ++logicalIndex) {
        logicalToDescriptor[logicalIndex] = logicalIndex;
    }
    for (uint32_t logicalIndex = catalog.manifestTextureCount();
         logicalIndex < catalog.textures().size();
         ++logicalIndex) {
        const RuntimeTextureDefinition& definition =
            catalog.textures()[logicalIndex];
        const std::string key = textureSourceIdentityKey(definition.identity);
        const auto existing = descriptorByIdentity.find(key);
        if (existing != descriptorByIdentity.end()) {
            logicalToDescriptor[logicalIndex] = existing->second;
            continue;
        }

        const std::optional<uint32_t> descriptor =
            descriptorSpace.claimDiscoveredSlot();
        if (!descriptor) {
            throw std::runtime_error(
                "Discovered model textures exceed the remaining descriptor capacity");
        }
        definitions[*descriptor] = definition;
        descriptorByIdentity.emplace(key, *descriptor);
        logicalToDescriptor[logicalIndex] = *descriptor;
    }
    return logicalToDescriptor;
}

RuntimeModelTextures remapRuntimeModelTextures(
    const RuntimeModelTextures& model,
    std::span<const uint32_t> logicalToDescriptor)
{
    const auto descriptorFor = [logicalToDescriptor](uint32_t logicalIndex) {
        if (logicalIndex >= logicalToDescriptor.size()) {
            throw std::out_of_range(
                "Model material references an invalid runtime texture index");
        }
        return logicalToDescriptor[logicalIndex];
    };
    const auto remapOptional = [&descriptorFor](std::optional<uint32_t>& index) {
        if (index) {
            *index = descriptorFor(*index);
        }
    };

    RuntimeModelTextures mapped = model;
    for (uint32_t& texture : mapped.requiredTextures) {
        texture = descriptorFor(texture);
    }
    for (PrimitiveMaterialBinding& binding : mapped.primitiveMaterials) {
        if (binding.bindBaseColorTexture) {
            binding.textureIndex = descriptorFor(binding.textureIndex);
        }
        remapOptional(binding.normalTextureIndex);
        remapOptional(binding.metallicRoughnessTextureIndex);
        remapOptional(binding.emissiveTextureIndex);
        remapOptional(binding.occlusionTextureIndex);
    }
    return mapped;
}

RuntimeTextureCatalog collectTimedRuntimeTextureCatalog(
    const std::filesystem::path& assetRoot,
    const AssetManifest& manifest,
    const RuntimeTextureCatalogCache* cache)
{
    using Outcome = RuntimeTextureCatalogCacheReport::Outcome;
    const auto started = std::chrono::steady_clock::now();
    RuntimeTextureCatalogCacheReport report;
    RuntimeTextureCatalog catalog =
        collectRuntimeTextureCatalog(assetRoot, manifest, cache, &report);
    log::info(log::Category::Rendering)
        << "Asset startup phase (us): texture-catalog="
        << microsecondsSince(started);
    if (report.outcome == Outcome::NotAsked) {
        return catalog;
    }

    log::Message line = log::info(log::Category::Rendering);
    line << "Texture catalog cache: ";
    switch (report.outcome) {
    case Outcome::NotAsked:
        break;
    case Outcome::Reused:
        line << "reused, " << report.documents << " documents unchanged";
        return catalog;
    case Outcome::NoFile:
        line << "no file";
        break;
    case Outcome::NotThisBuilds:
        line << "not this build's";
        break;
    case Outcome::ManifestChanged:
        line << "manifest changed";
        break;
    case Outcome::DocumentsChanged:
        line << "documents changed: " << report.changedDocuments << " of "
             << report.documents;
        break;
    }
    if (report.written) {
        line << "; written in " << report.writeMicroseconds << " us";
    } else if (report.unsettledDocuments != 0) {
        line << "; not written, documents modified in the last "
             << cacheSettleTime.count() << " s or dated ahead: "
             << report.unsettledDocuments;
    } else {
        line << "; not written";
    }
    return catalog;
}

} // namespace sokoban
