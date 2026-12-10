#include "engine/CampaignContent.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace sokoban {

CampaignContent loadCampaignContent(const std::filesystem::path& contentRoot, CampaignSession session)
{
    CampaignContent content;
    content.puzzles = loadPuzzleCatalog(contentRoot);
    const auto puzzles = content.puzzles.ids();
    session.setPuzzleIds(puzzles);
    const auto worldRoot = contentRoot / "overworld";
    if (std::filesystem::is_regular_file(worldRoot / "layout.json")) {
        auto& map = content.overworld.emplace(OverworldMap::load(worldRoot));
        map.validatePuzzleSelectors(puzzles, OverworldValidationMode::Structural);
        session.setOverworldSelectors(map.board().selectors());
        session.setAuthoredSelectorOrder(map.selectors());
        std::vector<OverworldScreenId> ids;
        ids.reserve(map.screens().size());
        for (const auto& screen : map.screens()) ids.push_back(screen.id);
        session.setOverworldTopology(map.fingerprint(), std::move(ids), map.startScreen());
    } else {
        const auto path = contentRoot / "overworld.scr";
        bool legacyTargets = false;
        auto definition = Puzzle::loadDefinitionFromFile(path, &legacyTargets);
        auto& world = content.legacyOverworld.emplace(Puzzle::loadFromDefinition(definition, "overworld"));
        session.setOverworldSelectors(world.selectors());
        std::map<PuzzleId, uint32_t> ids;
        for (const auto& flag : world.selectors())
            if (flag.target) ids.try_emplace(*flag.target, flag.id);
        std::vector<OverworldSelectorRuntime> flags;
        for (const auto& flag : world.selectors()) {
            auto& runtime = flags.emplace_back(OverworldSelectorRuntime{
                .screen = 1, .localId = flag.id, .runtimeId = flag.id, .target = flag.target });
            if (!legacyTargets) {
                for (const auto& prerequisite : flag.prerequisites)
                    runtime.prerequisites.push_back(prerequisite.screen == 1 ? prerequisite.id : 0);
            } else if (flag.target) {
                const auto [l, s] = legacyPuzzleAddress(*flag.target);
                if (s > 0) {
                    const auto previous = ids.find(legacyPuzzleId(l, s - 1));
                    runtime.prerequisites.push_back(previous == ids.end() ? 0 : previous->second);
                }
            }
        }
        session.setAuthoredSelectorOrder(flags);
        session.setOverworldTopology(0, { 1 }, 1);
    }
    content.session = std::move(session);
    return content;
}

} // namespace sokoban
