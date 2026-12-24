#pragma once

#include "engine/ContentPipeline.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// Shared by the files of the content pipeline: ContentInventory.cpp (what
// belongs in a package), ContentStage.cpp (building one), ContentPackage.cpp
// (its index), GltfContent.cpp and AssetPublication.cpp.
namespace sokoban::contentPipeline {

// A path below some root. Anything else is an error that names `label`.
[[nodiscard]] std::filesystem::path normalizedRelativePath(
    const std::filesystem::path& path, std::string_view label);
[[nodiscard]] std::filesystem::path canonicalRoot(const std::filesystem::path& root, std::string_view label);
[[nodiscard]] bool isWithin(const std::filesystem::path& root, const std::filesystem::path& candidate);
// The absolute path of a file that has to exist, or an empty one if it may be
// missing. Links must not lead out of the root.
[[nodiscard]] std::filesystem::path sourceFile(const std::filesystem::path& root,
    const std::filesystem::path& relative, std::string_view label, bool allowMissing = false);
// Licenses and the like, which are shipped along with the files beside them.
[[nodiscard]] bool isNoticeFile(const std::filesystem::path& path);

// The files that a glTF document names, sorted and each only once.
[[nodiscard]] std::vector<std::filesystem::path> externalGltfFiles(
    const GltfAssetDependencies& dependencies, const std::filesystem::path& document);
// The path of one of them, relative to the same root as the document.
[[nodiscard]] std::filesystem::path gltfExternalRelativePath(
    const std::filesystem::path& document, std::string_view uri);
[[nodiscard]] std::vector<ResolvedMaterialTexture> materialTextures(const GltfAssetDependencies& dependencies,
    const std::filesystem::path& document, std::string_view assetLabel);

inline constexpr std::string_view contentIndexName = "content.index";
[[nodiscard]] std::string contentIndexText(
    const std::vector<ContentFile>& files, std::uintmax_t totalBytes, std::string_view gameVersion);
// Calls visit(entry, relative path) for every file of a package. A package
// has files and directories, and nothing else.
void forEachPackageFile(const std::filesystem::path& root,
    const std::function<void(const std::filesystem::directory_entry&, const std::filesystem::path&)>& visit);

} // namespace sokoban::contentPipeline
