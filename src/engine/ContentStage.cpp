#include "engine/AssetManifest.hpp"
#include "engine/AtomicFile.hpp"
#include "engine/BoardGroundGeometry.hpp"
#include "engine/ContentPipelineParts.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/Paths.hpp"
#include "engine/Puzzle.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/TileThumbnailPaths.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/CompressedTextureArtifact.hpp"
#include "engine/render/ProcessedGroundArtifact.hpp"
#include "engine/render/TextureSourceLoader.hpp"

#include <array>
#include <bit>
#include <chrono>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <system_error>
#include <unordered_set>
#include <utility>

namespace sokoban {
namespace fs = std::filesystem;
namespace {

using namespace contentPipeline;

// FNV-1a is enough for what these digests do: name cache entries and notice
// that a file or record changed. Every cache hit is also confirmed against
// the complete key text, and a file's size is recorded next to its digest.
class Digest {
public:
    void add(std::string_view bytes)
    {
        for (const char byte : bytes) {
            value_ ^= static_cast<unsigned char>(byte);
            value_ *= 1099511628211ULL;
        }
    }

    [[nodiscard]] std::string text() const
    {
        std::string hex(16, '0');
        for (std::size_t digit = 0; digit < hex.size(); ++digit) {
            hex[hex.size() - 1 - digit] = "0123456789abcdef"[value_ >> (4U * digit) & 0xFU];
        }
        return hex;
    }

private:
    uint64_t value_ = 14695981039346656037ULL;
};

std::string textDigest(std::string_view text)
{
    Digest digest;
    digest.add(text);
    return digest.text();
}

std::string fileDigest(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    Digest digest;
    std::array<char, std::size_t { 64 } * 1024U> buffer {};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        digest.add({ buffer.data(), static_cast<std::size_t>(input.gcount()) });
    }
    if (input.bad() || !input.eof()) {
        throw std::runtime_error("cannot read texture source for the artifact cache: " + path.string());
    }
    return digest.text();
}

// Returns nullopt when the file cannot be read, which callers treat as "no
// match" rather than as an error of their own.
std::optional<std::string> fileBytes(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::nullopt;
    std::string bytes { std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
    return input.bad() ? std::nullopt : std::optional(std::move(bytes));
}

std::string_view asText(std::span<const std::byte> bytes)
{
    return { reinterpret_cast<const char*>(bytes.data()), bytes.size() };
}

// Every file whose bytes a texture source decodes from. A buffer-view source
// lists its document and all of the document's external files: more than the
// one buffer it reads, which can only cause an unnecessary re-encode, never a
// stale artifact.
std::vector<fs::path> textureSourceFiles(const fs::path& assetRoot, const TextureSource& source)
{
    if (const auto* external = std::get_if<ExternalTextureSource>(&source)) return { external->path };
    if (const auto* view = std::get_if<GltfBufferViewTextureSource>(&source)) {
        auto files = resolveGltfExternalFiles(assetRoot, view->document, "texture cache source");
        files.insert(files.begin(), view->document);
        return files;
    }
    // A data URI carries its bytes in the identity key itself.
    return {};
}

// Everything a compressed artifact is a function of. Two sources with equal
// keys encode to identical bytes, so a stored artifact with the same key can
// stand in for encoding.
std::string compressedTextureCacheKey(const fs::path& assetRoot, const TextureSourceIdentity& identity)
{
    const std::string identityKey = textureSourceIdentityKey(identity);
    std::string key = "sokoban-compressed-texture-cache 1\n";
    key += "encoder " + std::string(compressedTextureEncoderRevision) + '\n';
    key += "identity " + textDigest(identityKey) + ' ' + std::to_string(identityKey.size()) + '\n';
    for (const fs::path& relative : textureSourceFiles(assetRoot, identity.source)) {
        const fs::path path = assetRoot / relative;
        key += "file " + std::to_string(fs::file_size(path)) + ' ' + fileDigest(path) + ' ' +
            relative.generic_string() + '\n';
    }
    return key;
}

// A build-local, content-addressed store of compressed textures. Entries are
// named by the digest of their key; the key text is stored beside the
// artifact and must match exactly, and the artifact must parse, before an
// entry is used. The cache is disposable: deleting it only costs re-encoding.
class CompressedTextureCache {
public:
    explicit CompressedTextureCache(fs::path directory) : directory_(std::move(directory)) {}

    [[nodiscard]] bool enabled() const { return !directory_.empty(); }

    [[nodiscard]] std::optional<std::vector<std::byte>> find(const std::string& key)
    {
        if (!enabled()) return std::nullopt;
        const Entry entry = entryOf(key);
        if (fileBytes(entry.key) != key) return std::nullopt;
        const auto stored = fileBytes(entry.artifact);
        if (!stored) return std::nullopt;
        const auto bytes = std::as_bytes(std::span(*stored));
        std::vector<std::byte> artifact(bytes.begin(), bytes.end());
        try {
            (void)parseBc7Ktx2(artifact, entry.artifact);
        } catch (const std::exception&) {
            return std::nullopt;
        }
        used_.insert(entry.stem);
        const auto now = fs::file_time_type::clock::now();
        for (const fs::path& file : { entry.key, entry.artifact }) {
            std::error_code error;
            fs::last_write_time(file, now, error);
        }
        return artifact;
    }

    // Returns false when the entry could not be written. That is not a
    // staging failure: it only means the next stage encodes again. The key is
    // written last, so a key on disk implies a complete artifact beside it.
    [[nodiscard]] bool store(const std::string& key, std::span<const std::byte> artifact)
    {
        if (!enabled()) return true;
        try {
            fs::create_directories(directory_);
            const Entry entry = entryOf(key);
            atomicFile::write(entry.artifact, asText(artifact));
            atomicFile::write(entry.key, key);
            used_.insert(entry.stem);
            return true;
        } catch (const std::exception&) {
            return false;
        }
    }

    // Removes entries this stage did not use and nothing has used for
    // `unusedFor`, so the cache stays bounded without evicting anything a
    // branch switch is likely to want back.
    void prune(std::chrono::hours unusedFor) const
    {
        if (!enabled()) return;
        const auto cutoff = fs::file_time_type::clock::now() - unusedFor;
        std::error_code error;
        for (fs::directory_iterator it(directory_, error), end; !error && it != end; it.increment(error)) {
            const fs::path& path = it->path();
            if (used_.contains(path.stem().string())) continue;
            std::error_code fileError;
            const auto written = fs::last_write_time(path, fileError);
            if (!fileError && written < cutoff) (void)fs::remove(path, fileError);
        }
    }

private:
    struct Entry {
        std::string stem;
        fs::path key;
        fs::path artifact;
    };

    [[nodiscard]] Entry entryOf(const std::string& key) const
    {
        const std::string stem = textDigest(key);
        return { stem, directory_ / (stem + ".key"), directory_ / (stem + ".ktx2") };
    }

    fs::path directory_;
    std::unordered_set<std::string> used_;
};

// What the output tree is a function of, apart from the output itself. The
// record written after a stage is this text plus the digest of the
// content.index that stage produced; a later run whose text and staged index
// both still match has nothing to do.
std::string stageInputRecord(const ContentSourceRoots& roots, const ContentInventory& inventory,
    std::string_view gameVersion, std::string_view toolIdentity)
{
    std::string record = "sokoban-content-stage-record 1\n";
    record += "game-version " + std::string(gameVersion) + '\n';
    record += "tool " + std::string(toolIdentity) + '\n';
    record += "encoder " + std::string(compressedTextureEncoderRevision) + '\n';
    record += "ground-format " + std::to_string(processedGroundArtifactFormatVersion) + '\n';
    record += "ground-compiler " + std::to_string(processedGroundArtifactCompilerRevision) + '\n';
    record += "ground-profile " + std::to_string(std::bit_cast<uint32_t>(processedGroundArtifactRimWidth)) +
        ' ' + std::to_string(std::bit_cast<uint32_t>(processedGroundArtifactRimDepth)) + '\n';
    for (const fs::path* root : { &roots.assets, &roots.campaign, &roots.shaders }) {
        record += "root " + normalizedPath(*root).generic_string() + '\n';
    }
    for (const ContentFile& file : inventory.files) {
        record += "file " + std::to_string(file.size) + ' ' +
            std::to_string(fs::last_write_time(file.source).time_since_epoch().count()) + ' ' +
            file.destination.generic_string() + " <- " + file.source.generic_string() + '\n';
    }
    for (const TextureSourceIdentity& identity : inventory.textureSources) {
        record += "texture " + textDigest(textureSourceIdentityKey(identity)) + '\n';
    }
    for (const ContentGroundGeometrySource& source : inventory.groundGeometrySources) {
        record += "ground " + source.source.generic_string() + ' ' +
            (source.composedOverworld ? "composed " : "screen ") +
            groundGeometryArtifactPath(source.source).generic_string() + '\n';
    }
    return record;
}

// The path without links, also if the end of it does not exist yet.
fs::path resolvedOutput(const fs::path& path)
{
    std::error_code error;
    fs::path existing = normalizedPath(path);
    fs::path missing;
    while (!fs::exists(existing, error)) {
        if (error) {
            throw std::runtime_error(
                "cannot inspect content output path: " + path.string() + ": " + error.message());
        }
        const fs::path parent = existing.parent_path();
        if (parent.empty() || parent == existing) {
            throw std::runtime_error("cannot resolve content output path: " + path.string());
        }
        missing = missing.empty() ? existing.filename() : existing.filename() / missing;
        existing = parent;
    }
    existing = fs::canonical(existing, error);
    if (error) {
        throw std::runtime_error(
            "cannot resolve content output path: " + path.string() + ": " + error.message());
    }
    return missing.empty() ? existing : (existing / missing).lexically_normal();
}

void requireSafeOutput(const ContentSourceRoots& roots, const fs::path& outputRoot)
{
    if (outputRoot.empty() || outputRoot == outputRoot.root_path()) {
        throw std::runtime_error("refusing to stage content into an unsafe output path");
    }
    const fs::path output = resolvedOutput(outputRoot);
    for (const fs::path* root : { &roots.assets, &roots.campaign, &roots.shaders }) {
        const fs::path source = fs::canonical(*root);
        if (isWithin(output, source) || isWithin(source, output)) {
            throw std::runtime_error("refusing to replace a content source directory: " + output.string());
        }
    }
}

// One run of stageContent. The package is built beside the output, which it
// replaces only once it is complete.
class ContentStager {
public:
    ContentStager(const ContentSourceRoots& roots, const fs::path& outputRoot, std::string_view gameVersion,
        const ContentStageOptions& options)
        : roots_(roots), outputRoot_(outputRoot), gameVersion_(gameVersion), options_(options)
        , stagingRoot_(sibling(".staging")), backupRoot_(sibling(".previous"))
        , recordPath_(sibling(".stage-record"))
        , manifest_(AssetManifest::loadFromFile(roots.assets / "manifest.json"))
        , cache_(options.textureCache)
    {
        report_.inventory = collectContentInventory(roots);
        if (options.playOnly) leaveOutUnplayed(report_.inventory);
        record_ = stageInputRecord(roots, report_.inventory, gameVersion, options.toolIdentity);
    }

    ContentStageReport run()
    {
        if (options_.skipWhenUpToDate && !options_.forceRestage && isUpToDate()) {
            report_.upToDate = true;
            return std::move(report_);
        }
        // A stale record must not survive into a stage that fails part way.
        std::error_code error;
        fs::remove(recordPath_, error);
        fs::remove_all(stagingRoot_, error);
        if (error) throw std::runtime_error("cannot clean temporary content directory: " + error.message());
        fs::create_directories(stagingRoot_);
        try {
            copySources();
            stageTextures();
            stageGround();
            const ContentInventory& inventory = report_.inventory;
            atomicFile::write(stagingRoot_ / contentIndexName,
                contentIndexText(inventory.files, inventory.totalBytes, gameVersion_));
            validateContentPackage(stagingRoot_, gameVersion_);
            replaceOutput();
        } catch (...) {
            fs::remove_all(stagingRoot_, error);
            throw;
        }
        cache_.prune(std::chrono::hours(24 * 30));
        if (options_.skipWhenUpToDate) {
            const auto record = completeRecord();
            if (!record) {
                throw std::runtime_error("cannot read the content index just staged: " +
                    (outputRoot_ / contentIndexName).string());
            }
            atomicFile::write(recordPath_, *record);
        }
        return std::move(report_);
    }

private:
    [[nodiscard]] fs::path sibling(std::string_view suffix) const
    {
        return outputRoot_.parent_path() / (outputRoot_.filename().string() + std::string(suffix));
    }

    // The record of the package that is in the output now.
    [[nodiscard]] std::optional<std::string> completeRecord() const
    {
        const auto index = fileBytes(outputRoot_ / contentIndexName);
        return index ? std::optional(record_ + "output-index " + textDigest(*index) + '\n') : std::nullopt;
    }

    [[nodiscard]] Puzzle groundBoard(const ContentGroundGeometrySource& source) const
    {
        const fs::path path = roots_.campaign / source.source;
        return source.composedOverworld ? OverworldMap::load(path.parent_path()).board()
                                        : Puzzle::loadFromFile(path);
    }

    // Also completes the inventory if it is.
    bool isUpToDate()
    {
        const auto record = completeRecord();
        if (!record || fileBytes(recordPath_) != record) return false;
        try {
            // The stage record checks inputs and the index, while
            // package validation checks actual file coverage and sizes.
            // Ground artifacts additionally verify their full contents
            // and current semantic source, including same-metadata edits.
            validateContentPackage(outputRoot_, gameVersion_);
            ContentInventory inventory = report_.inventory;
            const auto addStaged = [&](const fs::path& relative) {
                addGenerated(inventory, relative, fs::file_size(outputRoot_ / relative));
            };
            for (const TextureSourceIdentity& identity : inventory.textureSources) {
                addStaged(compressedTextureArtifactPath(identity));
            }
            for (const ContentGroundGeometrySource& source : inventory.groundGeometrySources) {
                const fs::path relative = groundGeometryArtifactPath(source.source);
                if (loadProcessedGroundArtifact(outputRoot_ / relative).sourceFingerprint !=
                    boardGroundGeometryFingerprint(groundBoard(source), manifest_)) {
                    return false;
                }
                addStaged(relative);
            }
            report_.inventory = std::move(inventory);
            return true;
        } catch (const std::runtime_error&) {
            // Disposable derived output can be missing, corrupt, or stale
            // despite an unchanged index. Build a clean package instead.
            return false;
        }
    }

    // See ContentStageOptions::playOnly.
    void leaveOutUnplayed(ContentInventory& inventory) const
    {
        std::unordered_set<std::string> unplayed;
        for (const AssetManifest::Texture& texture : manifest_.textures()) unplayed.insert(pathKey(texture.path));
        for (const TileTypeDefinition& tile : tileTypeDefinitions()) {
            unplayed.insert(pathKey(tileThumbnails::assetPathFor(tile.type)));
        }
        for (const GroundBodySet rock : groundBodySets) {
            unplayed.insert(pathKey(tileThumbnails::assetPathFor(rock)));
        }
        // The game looks for the images that a model names, whether or not it
        // reads them.
        for (const ResolvedMaterialTexture& texture : inventory.materialTextures) {
            if (const auto* external = std::get_if<ExternalTextureSource>(&texture.identity.source)) {
                unplayed.erase(pathKey(external->path));
            }
        }
        std::erase_if(inventory.files, [&](const ContentFile& file) {
            if (!unplayed.contains(pathKey(file.destination))) return false;
            inventory.totalBytes -= file.size;
            return true;
        });
    }

    static void addGenerated(ContentInventory& inventory, const fs::path& relative, std::uintmax_t size)
    {
        inventory.files.push_back(
            { .source = {}, .destination = relative, .size = size, .generated = true });
        inventory.totalBytes += size;
    }

    void copySources()
    {
        for (const ContentFile& file : report_.inventory.files) {
            const fs::path destination = stagingRoot_ / file.destination;
            fs::create_directories(destination.parent_path());
            fs::copy_file(file.source, destination, fs::copy_options::overwrite_existing);
            packagePaths_.insert(pathKey(file.destination));
        }
    }

    // Keeps the path of a generated file for it.
    void reserve(const fs::path& relative, std::string_view kind)
    {
        if (!packagePaths_.insert(pathKey(relative)).second) {
            throw std::runtime_error(
                std::string(kind) + " artifact path collides with another package file: " + relative.string());
        }
    }

    void writeGenerated(const fs::path& relative, std::span<const std::byte> bytes)
    {
        const fs::path destination = stagingRoot_ / relative;
        fs::create_directories(destination.parent_path());
        std::ofstream output(destination, std::ios::binary);
        output << asText(bytes);
        output.close();
        if (!output) throw std::runtime_error("cannot write generated content: " + destination.string());
        addGenerated(report_.inventory, relative, bytes.size());
    }

    void stageTextures()
    {
        struct Artifact {
            const TextureSourceIdentity* source;
            fs::path relative;
            std::string cacheKey;
            std::vector<std::byte> bytes;
        };
        std::vector<Artifact> artifacts;
        for (const TextureSourceIdentity& identity : report_.inventory.textureSources) {
            Artifact artifact { .source = &identity, .relative = compressedTextureArtifactPath(identity) };
            reserve(artifact.relative, "compressed texture");
            if (cache_.enabled()) artifact.cacheKey = compressedTextureCacheKey(roots_.assets, identity);
            if (auto cached = cache_.find(artifact.cacheKey)) artifact.bytes = std::move(*cached);
            artifacts.push_back(std::move(artifact));
        }
        std::vector<Artifact*> misses;
        for (Artifact& artifact : artifacts) {
            if (artifact.bytes.empty()) misses.push_back(&artifact);
        }
        report_.texturesEncoded = misses.size();
        report_.texturesFromCache = artifacts.size() - misses.size();

        // Each texture is independent and the encoder is reentrant after its
        // one-time table initialization, so misses are encoded in parallel.
        // Results land in their own slots and are written below in inventory
        // order, so the package does not depend on scheduling.
        const auto encode = [&](std::size_t begin, std::size_t end) {
            for (std::size_t index = begin; index < end; ++index) {
                Artifact& artifact = *misses[index];
                artifact.bytes = buildBc7Ktx2(loadRgbaTextureSource(roots_.assets, artifact.source->source),
                    artifact.source->interpretation);
            }
        };
        if (misses.size() > 1 && options_.encoderThreads != 1) {
            TaskSystem(options_.encoderThreads).parallelFor(misses.size(), 1, encode);
        } else {
            encode(0, misses.size());
        }
        for (const Artifact* artifact : misses) {
            report_.textureCacheWriteFailures += !cache_.store(artifact->cacheKey, artifact->bytes);
        }
        for (const Artifact& artifact : artifacts) writeGenerated(artifact.relative, artifact.bytes);
    }

    void stageGround()
    {
        for (const ContentGroundGeometrySource& source : report_.inventory.groundGeometrySources) {
            const fs::path relative = groundGeometryArtifactPath(source.source);
            reserve(relative, "ground geometry");
            writeGenerated(relative,
                serializeProcessedGroundArtifact(compileBoardGroundGeometry(groundBoard(source), manifest_)));
        }
    }

    void replaceOutput() const
    {
        std::error_code error;
        fs::remove_all(backupRoot_, error);
        if (error) throw std::runtime_error("cannot clean content backup directory: " + error.message());
        const bool hadOutput = fs::exists(outputRoot_);
        if (hadOutput) fs::rename(outputRoot_, backupRoot_);
        try {
            fs::rename(stagingRoot_, outputRoot_);
        } catch (...) {
            if (hadOutput && !fs::exists(outputRoot_)) fs::rename(backupRoot_, outputRoot_, error);
            throw;
        }
        fs::remove_all(backupRoot_, error);
    }

    const ContentSourceRoots& roots_;
    const fs::path& outputRoot_;
    std::string_view gameVersion_;
    const ContentStageOptions& options_;
    fs::path stagingRoot_;
    fs::path backupRoot_;
    fs::path recordPath_;
    AssetManifest manifest_;
    CompressedTextureCache cache_;
    ContentStageReport report_;
    std::string record_;
    // Of everything in the package so far.
    std::unordered_set<std::string> packagePaths_;
};

} // namespace

ContentInventory stageContent(
    const ContentSourceRoots& roots, const fs::path& outputRoot, std::string_view gameVersion)
{
    return stageContent(roots, outputRoot, gameVersion, {}).inventory;
}

ContentStageReport stageContent(const ContentSourceRoots& roots, const fs::path& outputRoot,
    std::string_view gameVersion, const ContentStageOptions& options)
{
    requireSafeOutput(roots, outputRoot);
    return ContentStager(roots, outputRoot, gameVersion, options).run();
}

} // namespace sokoban
