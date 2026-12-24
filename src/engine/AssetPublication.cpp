#include "engine/AssetManifest.hpp"
#include "engine/AtomicFile.hpp"
#include "engine/ContentPipelineParts.hpp"
#include "engine/Log.hpp"
#include "engine/Paths.hpp"
#include "engine/render/CompressedTextureArtifact.hpp"
#include "engine/render/GltfMesh.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <map>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace sokoban {
namespace fs = std::filesystem;
namespace {

using namespace contentPipeline;

// False also if `destination` does not exist.
bool sameBytes(const fs::path& source, const fs::path& destination)
{
    if (!fs::is_regular_file(destination) || fs::file_size(source) != fs::file_size(destination)) return false;
    std::ifstream left(source, std::ios::binary);
    std::ifstream right(destination, std::ios::binary);
    if (!left || !right) throw std::runtime_error("cannot compare publication asset: " + source.string());
    std::array<char, std::size_t { 64 } * 1024U> leftBytes {};
    std::array<char, std::size_t { 64 } * 1024U> rightBytes {};
    while (left && right) {
        left.read(leftBytes.data(), static_cast<std::streamsize>(leftBytes.size()));
        right.read(rightBytes.data(), static_cast<std::streamsize>(rightBytes.size()));
        if (left.bad() || right.bad()) {
            throw std::runtime_error("cannot read publication asset: " + source.string());
        }
        if (!std::ranges::equal(std::views::take(leftBytes, left.gcount()),
                std::views::take(rightBytes, right.gcount()))) return false;
    }
    return true;
}

// What a changed file does to the compressed textures of the package.
enum class TextureInvalidation : uint8_t { None, Source, All };

// The manifest's files, by the pathKey of their place in the package.
class PublicationFiles {
public:
    struct File {
        fs::path source;
        fs::path relative;
        TextureInvalidation invalidation = TextureInvalidation::None;
    };

    PublicationFiles(const AssetManifest& manifest, const fs::path& sourceRoot, const fs::path& manifestName)
        : sourceRoot_(sourceRoot), manifestKey_(pathKey(manifestName))
    {
        for (const auto& texture : manifest.textures()) {
            add(texture.path, "texture '" + texture.name + "'", TextureInvalidation::Source);
        }
        for (const auto& model : manifest.models()) {
            addDocument(model.path, "model '" + model.name + "'");
            for (const auto& attachment : model.attachments) {
                addDocument(attachment.path, "attachment on model '" + model.name + "'");
            }
        }
        for (const auto& animation : manifest.animations()) {
            addDocument(animation.path, "animation '" + animation.name + "'");
        }
        for (const auto& sound : manifest.soundSets()) {
            for (const auto& file : sound.files) {
                add(file, "sound set '" + sound.name + "'", TextureInvalidation::None, true);
            }
        }
        for (const auto& track : manifest.musicTracks()) add(track.file, "music", TextureInvalidation::None);
        addNotices();
    }

    [[nodiscard]] auto all() const { return std::views::values(files_); }

private:
    void add(const fs::path& path, std::string_view label, TextureInvalidation invalidation,
        bool optional = false)
    {
        const fs::path relative = normalizedRelativePath(path, label);
        const std::string key = pathKey(relative);
        if (key == manifestKey_ || key == contentIndexName ||
            pathKey(*relative.begin()) == "compiled-textures") {
            throw std::runtime_error("asset collides with runtime package metadata: " + relative.string());
        }
        const fs::path source = sourceFile(sourceRoot_, relative, label, optional);
        if (source.empty()) return;
        File& file = files_.try_emplace(key, File { source, relative, invalidation }).first->second;
        if (file.source != source) throw std::runtime_error("multiple assets map to " + relative.string());
        file.invalidation = std::max(file.invalidation, invalidation);
    }

    void addDocument(const fs::path& path, std::string_view label)
    {
        const fs::path relative = normalizedRelativePath(path, label);
        add(relative, label, TextureInvalidation::All);
        if (!documents_.insert(pathKey(relative)).second) return;
        const auto dependencies = inspectGltfAssetDependencies(sourceFile(sourceRoot_, relative, label));
        const std::string dependencyLabel = "external dependency of " + relative.string();
        for (const auto& buffer : dependencies.buffers) {
            if (buffer.sourceKind == GltfBufferSourceKind::ExternalUri) {
                add(gltfExternalRelativePath(relative, buffer.uri), dependencyLabel, TextureInvalidation::All);
            }
        }
        for (const auto& image : dependencies.images) {
            if (image.sourceKind == GltfImageSourceKind::ExternalUri) {
                add(gltfExternalRelativePath(relative, image.uri), dependencyLabel, TextureInvalidation::Source);
            }
        }
    }

    // Imported assets must carry the same adjacent attribution notices as a
    // normal content stage. Discover first so adding notices cannot recurse.
    void addNotices()
    {
        std::set<fs::path> directories;
        for (const File& file : all()) {
            for (fs::path directory = file.source.parent_path();
                 directory != sourceRoot_ && isWithin(sourceRoot_, directory);
                 directory = directory.parent_path()) {
                directories.insert(directory);
            }
        }
        for (const fs::path& directory : directories) {
            for (const auto& entry : fs::directory_iterator(directory)) {
                if (entry.is_regular_file() && isNoticeFile(entry.path())) {
                    add(entry.path().lexically_relative(sourceRoot_), "asset notice", TextureInvalidation::None);
                }
            }
        }
    }

    const fs::path& sourceRoot_;
    std::string manifestKey_;
    std::map<std::string, File> files_;
    std::set<std::string> documents_;
};

// One publication: a copy of the package is brought up to date beside it, and
// then the files that differ are replaced one by one, with a backup of each.
// Whatever fails, undo() puts back what was there.
class Publication {
public:
    Publication(const fs::path& sourceManifest, const fs::path& runtimeManifest)
        : sourceRoot_(canonicalRoot(fs::absolute(sourceManifest).parent_path(), "asset source"))
        , sourcePath_(sourceRoot_ / sourceManifest.filename())
        , manifestName_(normalizedPath(runtimeManifest).filename())
        , runtimeRoot_(fs::weakly_canonical(normalizedPath(runtimeManifest).parent_path()))
        , staging_(beside(runtimeRoot_, ".manifest-stage"))
        , backup_(beside(runtimeRoot_, ".manifest-backup"))
        , sourceStaging_(beside(sourcePath_, ".publish-stage"))
        , sourceBackup_(beside(sourcePath_, ".publish-backup"))
    {
        requireSafePaths();
    }

    void run(const AssetManifest& manifest, std::string_view contents)
    {
        const PublicationFiles files(manifest, sourceRoot_, manifestName_);
        try {
            stage(files, contents);
            findChanges();
            keepBackups();
            install();
        } catch (const std::exception& error) {
            throw std::runtime_error(error.what() + undo());
        }
        for (const Leftover& leftover : leftovers_) {
            std::error_code error;
            fs::remove_all(leftover.path, error);
            if (error) {
                log::warning(log::Category::Assets)
                    << "Cannot remove " << leftover.what << ": " << leftover.path.string();
            }
        }
    }

private:
    struct Change {
        fs::path relative;
        bool hadOriginal = false;
        bool deletion = false;
        bool attempted = false;
    };
    // Something of this publication's own that is on disk until it ends.
    struct Leftover {
        fs::path path;
        std::string_view what;
        bool isBackup = false;
    };

    static fs::path beside(const fs::path& path, std::string_view suffix)
    {
        return path.parent_path() / (path.filename().string() + std::string(suffix));
    }

    void requireSafePaths() const
    {
        if (!fs::is_regular_file(sourcePath_) || fs::is_symlink(sourcePath_)) {
            throw std::runtime_error("source manifest must be a regular file: " + sourcePath_.string());
        }
        const auto overlap = [](const fs::path& outer, const fs::path& inner) {
            return isWithin(pathKey(outer), pathKey(inner));
        };
        if (runtimeRoot_ == runtimeRoot_.root_path() || manifestName_.empty() ||
            overlap(runtimeRoot_, sourceRoot_)) {
            throw std::runtime_error("runtime package must not contain the source assets directory");
        }
        const fs::path sourceTemporary = sourceStaging_.string() + ".tmp";
        for (const fs::path* directory : { &runtimeRoot_, &staging_, &backup_ }) {
            for (const fs::path* file : { &sourcePath_, &sourceStaging_, &sourceBackup_, &sourceTemporary }) {
                if (overlap(*directory, *file) || overlap(*file, *directory)) {
                    throw std::runtime_error("runtime publication directory overlaps source transaction path: " +
                        directory->string() + " and " + file->string());
                }
            }
        }
        for (const fs::path* own : { &staging_, &backup_, &sourceStaging_, &sourceBackup_, &sourceTemporary }) {
            if (fs::symlink_status(*own).type() != fs::file_type::not_found) {
                throw std::runtime_error("publication transaction path already exists: " + own->string());
            }
        }
    }

    void createDirectory(const fs::path& path, std::string_view what, bool isBackup)
    {
        if (!fs::create_directory(path)) {
            throw std::runtime_error("cannot create " + std::string(what) + ": " + path.string());
        }
        leftovers_.push_back({ path, what, isBackup });
    }

    // Makes the package as it will be, and the source manifest next to its own.
    void stage(const PublicationFiles& files, std::string_view contents)
    {
        fs::create_directories(runtimeRoot_.parent_path());
        createDirectory(staging_, "publication stage", false);
        if (fs::exists(runtimeRoot_)) {
            // Copy explicitly instead of following directory links in a
            // recursive copy. Overlays must never write through a link
            // inherited from the old package.
            forEachPackageFile(runtimeRoot_, [&](const fs::directory_entry& entry, const fs::path& relative) {
                fs::create_directories((staging_ / relative).parent_path());
                fs::copy_file(entry.path(), staging_ / relative);
            });
        }
        bool allTextures = false;
        std::vector<fs::path> images;
        for (const PublicationFiles::File& file : files.all()) {
            const fs::path destination = staging_ / file.relative;
            if (sameBytes(file.source, destination)) continue;
            allTextures |= file.invalidation == TextureInvalidation::All;
            if (file.invalidation == TextureInvalidation::Source) images.push_back(file.relative);
            fs::create_directories(destination.parent_path());
            fs::copy_file(file.source, destination, fs::copy_options::overwrite_existing);
        }
        if (allTextures) {
            // Prepared texture names encode identity, not source bytes. This
            // also covers images embedded in changed glTF buffers/documents,
            // including identities only used by an older manifest.
            fs::remove_all(staging_ / "compiled-textures");
        } else {
            for (const fs::path& image : images) invalidateCompressedTextureArtifactsForSource(staging_, image);
        }
        atomicFile::write(staging_ / manifestName_, contents);
        (void)refreshContentPackageIndex(staging_);
        leftovers_.push_back({ sourceStaging_, "source manifest stage", false });
        atomicFile::write(sourceStaging_, contents);
    }

    // Music streams keep files open without delete sharing on Windows. Listing
    // each file keeps identical ones and their directories in place throughout.
    void findChanges()
    {
        std::set<std::string> staged;
        forEachPackageFile(staging_, [&](const fs::directory_entry& entry, const fs::path& relative) {
            staged.insert(pathKey(relative));
            const fs::path destination = runtimeRoot_ / relative;
            if (!sameBytes(entry.path(), destination)) {
                changes_.push_back({ .relative = relative, .hadOriginal = fs::exists(destination) });
            }
        });
        if (fs::exists(runtimeRoot_)) {
            forEachPackageFile(runtimeRoot_, [&](const fs::directory_entry&, const fs::path& relative) {
                if (!staged.contains(pathKey(relative))) {
                    changes_.push_back({ .relative = relative, .hadOriginal = true, .deletion = true });
                }
            });
        }
        // The manifest after the files that it names, and the index last.
        std::ranges::sort(changes_, {}, [&](const Change& change) {
            std::string key = pathKey(change.relative);
            const int order = key == contentIndexName ? 2 : key == pathKey(manifestName_) ? 1 : 0;
            return std::pair(order, std::move(key));
        });
    }

    void keepBackups()
    {
        createDirectory(backup_, "publication backup", true);
        for (const Change& change : changes_) {
            if (!change.hadOriginal) continue;
            fs::create_directories((backup_ / change.relative).parent_path());
            fs::copy_file(runtimeRoot_ / change.relative, backup_ / change.relative);
        }
        leftovers_.push_back({ sourceBackup_, "source manifest backup", true });
        fs::copy_file(sourcePath_, sourceBackup_);
    }

    void install()
    {
        for (Change& change : changes_) {
            const fs::path destination = runtimeRoot_ / change.relative;
            if (!change.deletion) createDirectories(destination.parent_path());
            // replace can throw after installation during synchronization.
            change.attempted = true;
            if (change.deletion) fs::remove(destination);
            else atomicFile::replace(destination, staging_ / change.relative);
        }
        sourceAttempted_ = true;
        atomicFile::replace(sourcePath_, sourceStaging_);
    }

    void createDirectories(const fs::path& directory)
    {
        if (directory == runtimeRoot_.parent_path() || fs::exists(directory)) return;
        createDirectories(directory.parent_path());
        if (fs::create_directory(directory)) createdDirectories_.push_back(directory);
    }

    // Returns what went wrong with that, for the end of the error.
    [[nodiscard]] std::string undo()
    {
        std::string problems;
        const auto remove = [&](const fs::path& path, std::string_view what, bool withContents) {
            std::error_code error;
            if (withContents) fs::remove_all(path, error);
            else fs::remove(path, error);
            if (error) {
                problems += "; cannot remove " + std::string(what) + " " + path.string() + ": " + error.message();
            }
        };
        const auto restore = [&](const fs::path& destination, const fs::path& backup, const fs::path& temporary) {
            try {
                // A failed install may have left the original untouched and
                // locked by another reader; do not try to replace it again.
                if (sameBytes(backup, destination)) return;
                // Keep the backup even if restoring it fails after the
                // replacement is installed but before synchronization.
                fs::create_directories(temporary.parent_path());
                fs::copy_file(backup, temporary, fs::copy_options::overwrite_existing);
                atomicFile::replace(destination, temporary);
            } catch (const std::exception& error) {
                problems += "; cannot restore " + destination.string() + "; backup retained at " +
                    backup.string() + ": " + error.what();
            }
        };
        if (sourceAttempted_) restore(sourcePath_, sourceBackup_, sourceStaging_);
        for (const Change& change : changes_ | std::views::reverse) {
            const fs::path file = runtimeRoot_ / change.relative;
            if (!change.attempted) continue;
            if (change.hadOriginal) restore(file, backup_ / change.relative, staging_ / change.relative);
            else remove(file, "failed publication file", false);
        }
        for (const fs::path& directory : createdDirectories_ | std::views::reverse) {
            remove(directory, "new publication directory", false);
        }
        const bool undone = problems.empty();
        for (const Leftover& leftover : leftovers_) {
            if (undone || !leftover.isBackup) remove(leftover.path, leftover.what, true);
        }
        return problems;
    }

    fs::path sourceRoot_;
    fs::path sourcePath_;
    fs::path manifestName_;
    fs::path runtimeRoot_;
    fs::path staging_;
    fs::path backup_;
    fs::path sourceStaging_;
    fs::path sourceBackup_;

    std::vector<Leftover> leftovers_;
    std::vector<Change> changes_;
    std::vector<fs::path> createdDirectories_;
    bool sourceAttempted_ = false;
};

} // namespace

void publishAssetManifest(
    const fs::path& sourceManifest, const fs::path& runtimeManifest, std::string_view contents)
{
    const AssetManifest manifest = AssetManifest::parse(contents);
    Publication(sourceManifest, runtimeManifest).run(manifest, contents);
}

} // namespace sokoban
