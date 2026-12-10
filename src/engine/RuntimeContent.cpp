#include "engine/RuntimeContent.hpp"

#include "engine/ContentPipeline.hpp"
#include "engine/PuzzleProjectStore.hpp"

#include <SDL3/SDL_filesystem.h>

#include <stdexcept>
#include <string>
#include <string_view>

namespace sokoban {

std::filesystem::path runtimeContentRootPath()
{
    const char* basePath = SDL_GetBasePath();
    if (basePath == nullptr || *basePath == '\0') {
        throw std::runtime_error("SDL_GetBasePath failed: executable directory is unavailable");
    }

    const std::string_view utf8(basePath);
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())) / "assets";
}

void validateRuntimeContent(
    const std::filesystem::path& root,
    const std::filesystem::path& sourceCampaignRoot)
{
    if (!sourceCampaignRoot.empty()) {
        PuzzleProjectStore::recover(sourceCampaignRoot);
    }
    validateContentPackage(root, SOKOBAN_GAME_VERSION);
}

std::filesystem::path runtimeContentRoot(
    const std::filesystem::path& sourceCampaignRoot)
{
    std::filesystem::path root = runtimeContentRootPath();
    validateRuntimeContent(root, sourceCampaignRoot);
    return root;
}

} // namespace sokoban
