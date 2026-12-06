#pragma once

#include "engine/CampaignSession.hpp"
#include "engine/LevelCatalog.hpp"

namespace sokoban {

// Fully prepared before a title-screen switch changes the active progress slot.
struct CampaignContent {
    PuzzleCatalog puzzles;
    std::optional<OverworldMap> overworld;
    std::optional<Level> legacyOverworld;
    CampaignSession session;
};

[[nodiscard]] CampaignContent loadCampaignContent(
    const std::filesystem::path& levelsRoot, CampaignSession session = {});

} // namespace sokoban
