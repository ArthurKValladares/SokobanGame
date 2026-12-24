#include "engine/MakerSessionParts.hpp"

#include "engine/EditorParts.hpp"
#include "engine/LinkColors.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <map>

namespace sokoban::makerSessionParts {
namespace {

using Pairs = std::map<uint32_t, std::size_t>;

// How many portals of each pair across screens there are.
void countPairs(const Puzzle::Definition& definition, Pairs& pairs)
{
    for (const auto& portal : definition.portals) {
        if (portal.overworldPair != 0) ++pairs[portal.overworldPair];
    }
}

// Unlinks an archived pair that the map has another use for by now. The
// portals on the map keep their links, and those of the screen stay linked to
// each other.
void keepPortalsOfMap(const OverworldDraftOverride& map, Puzzle::Definition& restored, const auto& note)
{
    Pairs onMap, onScreen;
    for (const auto& component : map.definitions) countPairs(component.definition, onMap);
    countPairs(restored, onScreen);
    linkColors::PortalColors colors;
    colors.avoid(restored);
    std::map<uint32_t, Vec3> localColors;
    bool unmatched = false;
    for (auto& portal : restored.portals) {
        const uint32_t pair = portal.overworldPair;
        if (pair == 0) continue;
        if (onMap[pair] == 0 || onMap[pair] + onScreen[pair] <= 2) {
            unmatched |= onMap[pair] + onScreen[pair] != 2;
            continue;
        }
        const auto [color, first] = localColors.try_emplace(pair);
        if (first) color->second = colors.take();
        portal.overworldPair = 0;
        portal.scope = 0;
        portal.color = color->second;
        unmatched |= onScreen[pair] != 2;
    }
    if (!localColors.empty()) note(tr(MakerText::KeptTheCurrentMapSPortal));
    if (unmatched) note(tr(MakerText::UseConnectToPairUnmatchedPortals));
}

} // namespace

void reachLayer(Puzzle::Definition& definition, std::size_t layer)
{
    if (layer < definition.layers.size()) return;
    const auto& rows = definition.layers.front();
    definition.layers.resize(layer + 1,
        editorParts::emptyLayer(static_cast<int>(rows.front().size()), static_cast<int>(rows.size())));
}

void setWater(Puzzle::Definition& definition, std::optional<uint32_t> water)
{
    definition.waterLayer = water;
    if (water) reachLayer(definition, *water);
}

void dropPrerequisites(Puzzle::Definition& definition, const std::set<Puzzle::SelectorRef>& selectors)
{
    for (auto& selector : definition.selectors) {
        std::erase_if(selector.prerequisites,
            [&](Puzzle::SelectorRef source) { return selectors.contains(source); });
    }
}

void unlinkScreen(const OverworldDefinitionOverride& screen, std::vector<OverworldDefinitionOverride>& others)
{
    Pairs before, after;
    countPairs(screen.definition, before);
    linkColors::PortalColors colors;
    for (const auto& other : others) {
        countPairs(other.definition, after);
        colors.avoid(other.definition);
    }
    for (auto& other : others) {
        for (auto& selector : other.definition.selectors) {
            std::erase_if(selector.prerequisites,
                [&](Puzzle::SelectorRef source) { return source.screen == screen.screen; });
        }
        auto& portals = other.definition.portals;
        for (auto& portal : portals) {
            if (!before.contains(portal.overworldPair) || after[portal.overworldPair] != 1) continue;
            // An orphan becomes an ordinary, unpaired portal. Its color must
            // not accidentally connect it to an existing local pair.
            const bool meetsPair = std::ranges::any_of(portals, [&](const Puzzle::Portal& local) {
                return local.overworldPair == 0 && linkColors::same(local.color, portal.color);
            });
            if (meetsPair) portal.color = colors.take();
            portal.overworldPair = 0;
        }
    }
}

std::string fitRestoredScreen(const OverworldDraftOverride& map, OverworldDefinitionOverride& restored)
{
    auto& definition = restored.definition;
    std::string notes;
    const auto note = [&notes](std::string_view sentence) { (notes += ' ') += sentence; };

    const bool hasStart = std::ranges::any_of(map.definitions,
        [](const auto& component) { return editorParts::containsPlayer(component.definition); });
    if (hasStart && editorParts::removePlayer(definition))
        note(tr(MakerText::KeptTheExistingLorekeeperStart));

    const auto water = map.definitions.front().definition.waterLayer;
    if (definition.waterLayer != water) {
        setWater(definition, water);
        note(tr(MakerText::UsedTheCurrentMapSWater));
    }

    std::set<Puzzle::SelectorRef> selectors;
    const auto addSelectors = [&](const OverworldDefinitionOverride& component) {
        for (const auto& selector : component.definition.selectors)
            selectors.insert({ component.screen, selector.id });
    };
    std::ranges::for_each(map.definitions, addSelectors);
    addSelectors(restored);
    std::size_t missing = 0;
    for (auto& selector : definition.selectors) {
        missing += std::erase_if(selector.prerequisites,
            [&](Puzzle::SelectorRef source) { return !selectors.contains(source); });
    }
    if (missing == 1) note(tr(MakerText::RemovedOneMissingSelectorPrerequisite));
    else if (missing > 1)
        note(trn(MakerText::RemovedMissingPrerequisites, static_cast<long long>(missing)));

    keepPortalsOfMap(map, definition, note);
    return notes;
}

} // namespace sokoban::makerSessionParts
