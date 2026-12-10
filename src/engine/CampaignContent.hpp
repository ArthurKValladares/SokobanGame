#pragma once

#include "engine/CampaignSession.hpp"
#include "engine/PuzzleCatalog.hpp"

namespace sokoban {

// Fully prepared before a title-screen switch changes the active progress slot.
struct CampaignContent {
    PuzzleCatalog puzzles;
    std::optional<OverworldMap> overworld;
    std::optional<Puzzle> legacyOverworld;
    CampaignSession session;
};

[[nodiscard]] CampaignContent loadCampaignContent(
    const std::filesystem::path& contentRoot, CampaignSession session = {},
    const PlayerProfile* profile = nullptr);
// Existing saves replay undo from the original spawn. Slot changes can switch
// between that board and the current one without changing the campaign.
[[nodiscard]] bool campaignStartNeedsReload(const OverworldMap& map, const PlayerProfile& profile);

} // namespace sokoban
