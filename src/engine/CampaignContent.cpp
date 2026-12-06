#include "engine/CampaignContent.hpp"

#include <utility>

namespace sokoban {

CampaignContent loadCampaignContent(const std::filesystem::path& levelsRoot, CampaignSession session)
{
    CampaignContent content;
    content.puzzles = loadPuzzleCatalog(levelsRoot);
    const auto counts = content.puzzles.screenCounts();
    session.setLevelScreenCounts(counts);
    const auto worldRoot = levelsRoot / "overworld";
    if (std::filesystem::is_regular_file(worldRoot / "layout.json")) {
        auto& map = content.overworld.emplace(OverworldMap::load(worldRoot));
        map.validatePuzzleSelectors(counts, OverworldValidationMode::Structural);
        session.setOverworldSelectors(map.level().selectors());
        if (map.layout().authoredSelectorOrder) session.setAuthoredSelectorOrder(map.selectors());
        std::vector<OverworldScreenId> ids;
        ids.reserve(map.screens().size());
        for (const auto& screen : map.screens()) ids.push_back(screen.id);
        session.setOverworldTopology(map.fingerprint(), std::move(ids), map.startScreen());
    } else {
        auto& world = content.legacyOverworld.emplace(Level::loadFromFile(levelsRoot / "overworld.scr"));
        session.setOverworldSelectors(world.selectors());
        session.setOverworldTopology(0, { 1 }, 1);
    }
    content.session = std::move(session);
    return content;
}

} // namespace sokoban
