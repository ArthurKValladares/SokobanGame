#include "engine/DecorationAssetRegistry.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/ContentPipeline.hpp"
#include "engine/DecorationMeshCatalog.hpp"
#include "engine/Lookup.hpp"
#include "engine/Paths.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace sokoban {
namespace {

bool escapesRoot(const std::filesystem::path& relative)
{
    if (relative.empty() || relative.is_absolute()) {
        return true;
    }
    const std::filesystem::path normalized = relative.lexically_normal();
    return normalized.empty() || *normalized.begin() == "..";
}

std::vector<std::filesystem::path> meshFiles(
    const std::filesystem::path& sourceRoot,
    const std::filesystem::path& relativeMesh)
{
    if (escapesRoot(relativeMesh) || !isMeshFile(relativeMesh)) {
        throw std::runtime_error(
            "decoration mesh must be an asset-relative .gltf or .glb path");
    }

    std::vector<std::filesystem::path> files { relativeMesh.lexically_normal() };
    std::vector<std::filesystem::path> dependencies =
        resolveGltfExternalFiles(
            sourceRoot, relativeMesh, "decoration mesh");
    files.insert(
        files.end(), dependencies.begin(), dependencies.end());
    std::ranges::sort(files);
    files.erase(std::unique(files.begin(), files.end()), files.end());
    return files;
}

void copyMeshFiles(
    const std::filesystem::path& sourceRoot,
    const std::filesystem::path& runtimeRoot,
    const std::vector<std::filesystem::path>& files)
{
    for (const std::filesystem::path& relative : files) {
        const std::filesystem::path source = sourceRoot / relative;
        std::error_code error;
        if (!std::filesystem::is_regular_file(source, error) || error) {
            throw std::runtime_error(
                "decoration asset is missing: " + source.string());
        }
        const std::filesystem::path destination = runtimeRoot / relative;
        std::filesystem::create_directories(destination.parent_path());
        std::filesystem::copy_file(
            source,
            destination,
            std::filesystem::copy_options::overwrite_existing);
    }
}

// The model or texture that comes from a file, or null.
template <class Asset>
const Asset* assetForPath(const std::vector<Asset>& assets, const std::filesystem::path& relativePath)
{
    return findIn(assets, pathKey(relativePath), [](const Asset& asset) { return pathKey(asset.path); });
}

// A name after the file, with a number if it is taken.
template <class Asset>
std::string unusedName(std::string prefix, const std::filesystem::path& file, const std::vector<Asset>& assets)
{
    for (const unsigned char character : file.stem().string()) {
        prefix += std::isalnum(character) ? static_cast<char>(character) : '_';
    }
    std::string name = prefix;
    for (std::size_t suffix = 2; contains(assets, name, &Asset::name); ++suffix) {
        name = prefix + "_" + std::to_string(suffix);
    }
    return name;
}

std::optional<std::filesystem::path> singleBaseColorTexture(
    const std::filesystem::path& sourceRoot,
    const std::filesystem::path& relativeMesh)
{
    std::vector<TextureSourceIdentity> sources;
    for (const ResolvedMaterialTexture& texture : resolveGltfMaterialTextures(
             sourceRoot, relativeMesh, "decoration mesh")) {
        if (texture.semantic == MaterialTextureSemantic::BaseColor &&
            std::ranges::none_of(
                sources,
                [&](const TextureSourceIdentity& source) {
                    return textureSourceIdentityKey(source) ==
                        textureSourceIdentityKey(texture.identity);
                })) {
            sources.push_back(texture.identity);
        }
    }
    if (sources.size() != 1) {
        return std::nullopt;
    }
    const ExternalTextureSource* external =
        std::get_if<ExternalTextureSource>(&sources.front().source);
    return external ? std::optional(external->path) : std::nullopt;
}

struct RegisteredTexture {
    AssetManifest::Texture texture;
    bool added = false;
};

// Finds the texture of a mesh that has only one, or adds it to the manifest.
std::optional<RegisteredTexture> registerTexture(AssetManifestEditor& editor,
    const std::filesystem::path& sourceRoot, const std::filesystem::path& relativeMesh)
{
    const auto path = singleBaseColorTexture(sourceRoot, relativeMesh);
    if (!path) return std::nullopt;
    if (const AssetManifest::Texture* existing = assetForPath(editor.textures(), *path)) {
        return RegisteredTexture { .texture = *existing };
    }
    RegisteredTexture result {
        .texture = {
            .name = unusedName("DecorationTexture_", *path, editor.textures()),
            .path = path->generic_string(),
        },
        .added = true,
    };
    editor.add(result.texture);
    return result;
}

struct RegisteredModel {
    AssetManifest::Model model;
    bool added = false;
    // An older entry got what new ones have.
    bool upgraded = false;
};

// Finds the model of a mesh, or adds it to the manifest.
RegisteredModel registerModel(AssetManifestEditor& editor, const std::filesystem::path& relativeMesh,
    const std::optional<RegisteredTexture>& texture)
{
    const auto useTexture = [&](AssetManifest::Model& model) {
        model.materialMode = ModelMaterialMode::SingleTexture;
        model.materialTextureName = texture->texture.name;
    };
    if (const AssetManifest::Model* existing = assetForPath(editor.models(), relativeMesh)) {
        RegisteredModel result { .model = *existing };
        // Other models are not made here, so they are left as they are.
        if (existing->name.starts_with("Decoration_")) {
            const bool needsTexture = texture && existing->materialMode == ModelMaterialMode::Untextured;
            if (needsTexture) useTexture(result.model);
            result.model.preserveSourceScale = true;
            result.upgraded = needsTexture || !existing->preserveSourceScale;
        }
        if (result.upgraded) {
            editor.update(static_cast<std::size_t>(existing - editor.models().data()), result.model);
        }
        return result;
    }
    RegisteredModel result {
        .model = {
            .name = unusedName("Decoration_", relativeMesh, editor.models()),
            .path = relativeMesh.generic_string(),
            .preserveSourceScale = true,
        },
        .added = true,
    };
    if (texture) useTexture(result.model);
    editor.add(result.model);
    return result;
}

// Makes both known to the running game. Returns its entry for the model.
const AssetManifest::Model& registerLive(AssetManifest& manifest, const std::filesystem::path& relativeMesh,
    const AssetManifest::Model& model, const std::optional<RegisteredTexture>& texture)
{
    if (texture && manifest.findTextureIdByName(texture->texture.name).isNone() &&
        manifest.addTexture(texture->texture).isNone()) {
        throw std::runtime_error("could not append decoration texture to the live manifest");
    }
    if (const AssetManifest::Model* existing = assetForPath(manifest.models(), relativeMesh)) return *existing;
    const RenderModel added = manifest.addModel(model);
    if (added.isCube()) throw std::runtime_error("could not append decoration model to the live manifest");
    return manifest.model(added);
}

} // namespace

DecorationAssetRegistry::Result DecorationAssetRegistry::registerMesh(
    const Request& request)
{
    try {
        AssetManifestEditor& editor = request.manifestEditor;
        const std::filesystem::path relative = request.relativeMeshPath.lexically_normal();
        copyMeshFiles(request.sourceAssetRoot, request.runtimeAssetRoot,
            meshFiles(request.sourceAssetRoot, relative));

        const auto texture = registerTexture(editor, request.sourceAssetRoot, relative);
        const bool textureAdded = texture && texture->added;
        const RegisteredModel registered = registerModel(editor, relative, texture);
        const bool changed = textureAdded || registered.added || registered.upgraded;
        if (changed && !editor.save()) {
            const std::string failure = editor.status();
            (void)editor.reload();
            throw std::runtime_error(failure);
        }

        const AssetManifest::Model& liveModel =
            registerLive(request.runtimeManifest, relative, registered.model, texture);

        // Saving also writes the runtime files, if the editor knows these.
        const std::filesystem::path runtimeManifest = request.runtimeAssetRoot / "manifest.json";
        const bool savedByEditor = pathKey(editor.runtimePath()) == pathKey(runtimeManifest);
        if (!savedByEditor) atomicFile::write(runtimeManifest, editor.serialize());
        if (!savedByEditor || !changed) (void)refreshContentPackageIndex(request.runtimeAssetRoot);

        const std::string& name = registered.model.name;
        std::string status = registered.added
            ? "Added " + name + " to the manifest."
            : "Loaded existing source-manifest model " + name + ".";
        if (textureAdded) status += " Registered texture " + texture->texture.name + ".";
        if (changed && !registered.added &&
            liveModel.preserveSourceScale != registered.model.preserveSourceScale) {
            status += " Restart the editor to reload the upgraded model.";
        }
        return {
            .succeeded = true,
            .added = registered.added,
            .modelName = liveModel.name,
            .status = std::move(status),
        };
    } catch (const std::exception& error) {
        std::string status = "Could not register decoration mesh: " +
            std::string(error.what());
        try {
            (void)refreshContentPackageIndex(request.runtimeAssetRoot);
        } catch (const std::exception& refreshError) {
            status += "; runtime content index recovery also failed: " +
                std::string(refreshError.what());
        }
        return {
            .status = std::move(status),
        };
    }
}

} // namespace sokoban
