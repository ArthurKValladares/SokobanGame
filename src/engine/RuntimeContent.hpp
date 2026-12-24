#pragma once

#include <filesystem>

namespace sokoban {

// The read-only content root installed beside the current executable. The path
// comes from SDL, which caches it in a global on first use, so resolve it on
// the thread that owns SDL; it needs no SDL_Init.
[[nodiscard]] std::filesystem::path runtimeContentRootPath();
// Recovers an interrupted editor publication under `sourceCampaignRoot`, when one
// is given, then validates the package at `root`. Reads and writes only the
// filesystem.
void validateRuntimeContent(
    const std::filesystem::path& root,
    const std::filesystem::path& sourceCampaignRoot = {});

} // namespace sokoban
