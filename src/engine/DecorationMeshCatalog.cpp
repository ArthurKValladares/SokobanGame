#include "engine/DecorationMeshCatalog.hpp"

#include "engine/Paths.hpp"

#include <algorithm>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace sokoban {
bool isMeshFile(const std::filesystem::path& path)
{
    const std::string extension = lowercase(path.extension().string());
    return extension == ".gltf" || extension == ".glb";
}

bool DecorationMeshCatalog::refresh(
    const std::filesystem::path& sourceAssetRoot,
    const AssetManifest& manifest)
{
    entries_.clear();
    std::error_code error;
    if (!std::filesystem::is_directory(sourceAssetRoot, error)) {
        status_ = "Source asset directory is unavailable: " +
            sourceAssetRoot.string();
        return false;
    }

    std::unordered_map<std::string, std::string> registeredModels;
    registeredModels.reserve(manifest.models().size());
    for (const AssetManifest::Model& model : manifest.models()) {
        registeredModels.try_emplace(pathKey(model.path), model.name);
    }

    std::filesystem::recursive_directory_iterator iterator(
        sourceAssetRoot,
        std::filesystem::directory_options::skip_permission_denied,
        error);
    const std::filesystem::recursive_directory_iterator end;
    while (iterator != end) {
        if (error) {
            error.clear();
            iterator.increment(error);
            continue;
        }
        const std::filesystem::directory_entry& entry = *iterator;
        if (entry.is_regular_file(error) && !error &&
            isMeshFile(entry.path())) {
            const std::filesystem::path relative =
                entry.path().lexically_relative(sourceAssetRoot);
            const auto registered = registeredModels.find(pathKey(relative));
            entries_.push_back({
                .relativePath = relative.generic_string(),
                .modelName = registered == registeredModels.end()
                    ? std::string {}
                    : registered->second,
            });
        }
        error.clear();
        iterator.increment(error);
    }

    // The ones that can be placed first.
    std::ranges::sort(entries_, {}, [](const Entry& entry) {
        return std::pair { !entry.registered(), std::string_view(entry.relativePath) };
    });
    const std::size_t registeredCount = static_cast<std::size_t>(
        std::ranges::count_if(entries_, &Entry::registered));
    status_ = "Found " + std::to_string(entries_.size()) +
        " mesh files (" + std::to_string(registeredCount) +
        " registered in the manifest).";
    return true;
}

} // namespace sokoban
