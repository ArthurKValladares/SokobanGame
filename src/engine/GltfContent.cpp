#include "engine/ContentPipelineParts.hpp"
#include "engine/Lookup.hpp"
#include "engine/Paths.hpp"
#include "engine/render/GltfMesh.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

// Which files and textures a glTF document needs, from what it says itself.
namespace sokoban {
namespace fs = std::filesystem;

namespace contentPipeline {
namespace {

TextureColorSpace colorSpaceFor(MaterialTextureSemantic semantic)
{
    const bool color =
        semantic == MaterialTextureSemantic::BaseColor || semantic == MaterialTextureSemantic::Emissive;
    return color ? TextureColorSpace::Srgb : TextureColorSpace::Linear;
}

// What a sampler setting is here, or an error for one that is not.
template <typename Gltf, typename Ours, std::size_t Count>
Ours translated(const std::array<std::pair<Gltf, Ours>, Count>& table, Gltf value, std::string_view what)
{
    const auto* found = findIn(table, value, &std::pair<Gltf, Ours>::first);
    if (!found) throw std::runtime_error("unsupported glTF " + std::string(what));
    return found->second;
}

TextureInterpretation interpretationFor(
    const GltfAssetDependencies& dependencies, const GltfMaterialTextureDependency& texture)
{
    TextureInterpretation result { .colorSpace = colorSpaceFor(texture.semantic) };
    if (!texture.samplerIndex) return result;
    if (*texture.samplerIndex >= dependencies.samplers.size()) {
        throw std::runtime_error("sampler index is out of range");
    }

    using Wrap = GltfSamplerWrap;
    using Address = TextureAddressMode;
    constexpr std::array wraps {
        std::pair { Wrap::ClampToEdge, Address::ClampToEdge },
        std::pair { Wrap::MirroredRepeat, Address::MirroredRepeat },
        std::pair { Wrap::Repeat, Address::Repeat },
    };
    using Filter = GltfSamplerFilter;
    using Magnification = TextureMagnificationFilter;
    constexpr std::array magnifications {
        std::pair { Filter::Unspecified, Magnification::Linear },
        std::pair { Filter::Linear, Magnification::Linear },
        std::pair { Filter::Nearest, Magnification::Nearest },
    };
    using Minification = TextureMinificationFilter;
    constexpr std::array minifications {
        std::pair { Filter::Unspecified, Minification::LinearMipmapLinear },
        std::pair { Filter::Nearest, Minification::Nearest },
        std::pair { Filter::Linear, Minification::Linear },
        std::pair { Filter::NearestMipmapNearest, Minification::NearestMipmapNearest },
        std::pair { Filter::LinearMipmapNearest, Minification::LinearMipmapNearest },
        std::pair { Filter::NearestMipmapLinear, Minification::NearestMipmapLinear },
        std::pair { Filter::LinearMipmapLinear, Minification::LinearMipmapLinear },
    };
    const GltfSamplerDependency& sampler = dependencies.samplers[*texture.samplerIndex];
    result.wrapU = translated(wraps, sampler.wrapS, "sampler wrap mode");
    result.wrapV = translated(wraps, sampler.wrapT, "sampler wrap mode");
    result.magFilter = translated(magnifications, sampler.magFilter, "magnification filter");
    result.minFilter = translated(minifications, sampler.minFilter, "minification filter");
    return result;
}

TextureSource sourceForImage(const fs::path& document, const GltfImageDependency& image)
{
    switch (image.sourceKind) {
    case GltfImageSourceKind::ExternalUri:
        return ExternalTextureSource { gltfExternalRelativePath(document, image.uri) };
    case GltfImageSourceKind::DataUri:
        if (!image.uri.starts_with("data:image/png;base64,") &&
            !image.uri.starts_with("data:image/jpeg;base64,")) {
            throw std::runtime_error("unsupported glTF image data URI");
        }
        return DataUriTextureSource { image.uri };
    case GltfImageSourceKind::BufferView:
        if (!image.bufferViewIndex) {
            throw std::runtime_error("glTF buffer-view image has no buffer view index");
        }
        return GltfBufferViewTextureSource {
            .document = document,
            .bufferViewIndex = *image.bufferViewIndex,
            .mimeType = image.mimeType,
        };
    }
    throw std::logic_error("unknown glTF image source kind");
}

// Some exporters (the Kenney kits among them) attach KHR_texture_transform
// to every texture with nothing but the texture coordinate set it already
// uses. That changes nothing, so it needs no UV transform support.
bool changesNothing(const GltfTextureTransformDependency& transform, uint32_t texcoord)
{
    return transform.offset == Vec2 {} && transform.scale == Vec2 { 1.0f, 1.0f } &&
        transform.rotation == 0.0f && transform.texcoord.value_or(texcoord) == texcoord;
}

TextureSourceIdentity identityOf(const GltfAssetDependencies& dependencies,
    const GltfMaterialTextureDependency& texture, const fs::path& document)
{
    if (!texture.imageIndex || *texture.imageIndex >= dependencies.images.size()) {
        throw std::runtime_error("glTF material texture has no supported core image");
    }
    if (texture.texcoord > 1U) {
        throw std::runtime_error("texture coordinate set " + std::to_string(texture.texcoord) +
            " is unsupported; only TEXCOORD_0 and TEXCOORD_1 are available");
    }
    if (texture.transform && !changesNothing(*texture.transform, texture.texcoord)) {
        throw std::runtime_error("KHR_texture_transform is unsupported until its "
                                 "UV transform is represented in MeshMaterial");
    }
    return {
        .source = sourceForImage(document, dependencies.images[*texture.imageIndex]),
        .interpretation = interpretationFor(dependencies, texture),
    };
}

} // namespace

fs::path gltfExternalRelativePath(const fs::path& document, std::string_view uri)
{
    // URI decoding is deliberately not implicit. Reject percent escapes,
    // schemes, fragments and platform separators so encoded traversal and
    // two spellings of the same source cannot acquire different identities.
    if (uri.empty() || uri.find_first_of(std::string_view("\\%:?#\0", 6)) != std::string_view::npos) {
        throw std::runtime_error(
            "unsupported external glTF URI in " + document.string() + ": " + std::string(uri));
    }
    return normalizedRelativePath(document.parent_path() / fs::path(std::u8string(uri.begin(), uri.end())),
        "external glTF URI in " + document.string());
}

std::vector<fs::path> externalGltfFiles(const GltfAssetDependencies& dependencies, const fs::path& document)
{
    std::vector<fs::path> files;
    for (const GltfBufferDependency& buffer : dependencies.buffers) {
        if (buffer.sourceKind == GltfBufferSourceKind::ExternalUri) {
            files.push_back(gltfExternalRelativePath(document, buffer.uri));
        }
    }
    for (const GltfImageDependency& image : dependencies.images) {
        if (image.sourceKind == GltfImageSourceKind::ExternalUri) {
            files.push_back(gltfExternalRelativePath(document, image.uri));
        }
    }
    std::ranges::sort(files, {}, pathKey);
    const auto repeated = std::ranges::unique(files, {}, pathKey);
    files.erase(repeated.begin(), repeated.end());
    return files;
}

std::vector<ResolvedMaterialTexture> materialTextures(
    const GltfAssetDependencies& dependencies, const fs::path& document, std::string_view assetLabel)
{
    std::vector<ResolvedMaterialTexture> result;
    for (std::size_t index = 0; index < dependencies.materials.size(); ++index) {
        const GltfMaterialDependency& material = dependencies.materials[index];
        for (const GltfMaterialTextureDependency& texture : material.textures) {
            try {
                result.push_back({
                    .document = document,
                    .assetLabel = std::string(assetLabel),
                    .materialIndex = static_cast<uint32_t>(index),
                    .materialName = material.name,
                    .textureName = texture.textureName,
                    .semantic = texture.semantic,
                    .identity = identityOf(dependencies, texture, document),
                    .texcoord = texture.texcoord,
                    .scale = texture.scale,
                });
            } catch (const std::runtime_error& error) {
                throw std::runtime_error(std::string(assetLabel) + " in " + document.string() +
                    ", material " + std::to_string(index) + " '" + material.name + "', texture '" +
                    texture.textureName + "': " + error.what());
            }
        }
    }
    return result;
}

} // namespace contentPipeline

using namespace contentPipeline;

std::vector<fs::path> resolveGltfExternalFiles(
    const fs::path& assetRoot, const fs::path& document, std::string_view assetLabel)
{
    const fs::path root = canonicalAssetRoot(assetRoot);
    const fs::path relative = normalizedRelativePath(document, assetLabel);
    auto files = externalGltfFiles(
        inspectGltfAssetDependencies(sourceFile(root, relative, assetLabel)), relative);
    for (const fs::path& file : files) {
        (void)sourceFile(root, file, std::string(assetLabel) + " external dependency");
    }
    return files;
}

std::vector<ResolvedMaterialTexture> resolveGltfMaterialTextures(
    const fs::path& assetRoot, const fs::path& document, std::string_view assetLabel)
{
    const fs::path relative = normalizedRelativePath(document, assetLabel);
    const fs::path file = sourceFile(canonicalAssetRoot(assetRoot), relative, assetLabel);
    return materialTextures(inspectGltfAssetDependencies(file), relative, assetLabel);
}

std::vector<ResolvedMaterialTexture> resolveGltfMaterialTextures(const fs::path& assetRoot,
    const fs::path& document, std::string_view assetLabel, const GltfAssetDependencies& dependencies)
{
    return resolveGltfMaterialTexturesUnder(
        canonicalAssetRoot(assetRoot), document, assetLabel, dependencies);
}

fs::path canonicalAssetRoot(const fs::path& assetRoot)
{
    return canonicalRoot(assetRoot, "asset source");
}

std::vector<ResolvedMaterialTexture> resolveGltfMaterialTexturesUnder(const fs::path& canonicalAssetRoot,
    const fs::path& document, std::string_view assetLabel, const GltfAssetDependencies& dependencies)
{
    const fs::path relative = normalizedRelativePath(document, assetLabel);
    (void)sourceFile(canonicalAssetRoot, relative, assetLabel);
    return materialTextures(dependencies, relative, assetLabel);
}

} // namespace sokoban
