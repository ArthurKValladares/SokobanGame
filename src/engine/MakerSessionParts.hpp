#pragma once

#include "engine/OverworldMap.hpp"

#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Changes to a screen of an overworld that the files of the Maker's session
// share.
namespace sokoban::makerSessionParts {

// Gives a screen empty layers up to and including `layer`.
void reachLayer(Puzzle::Definition& definition, std::size_t layer);

// The screens of an overworld share their water.
void setWater(Puzzle::Definition& definition, std::optional<uint32_t> water);

// Takes the selectors out of what those of the screen wait for.
void dropPrerequisites(Puzzle::Definition& definition, const std::set<Puzzle::SelectorRef>& selectors);

// Takes a screen that leaves the map out of what the others link to.
void unlinkScreen(const OverworldDefinitionOverride& screen,
    std::vector<OverworldDefinitionOverride>& others);

// Fits a screen from the archive in with those on the map, which may have
// changed since it left. Returns a sentence for each thing that it lost.
[[nodiscard]] std::string fitRestoredScreen(
    const OverworldDraftOverride& map, OverworldDefinitionOverride& restored);

} // namespace sokoban::makerSessionParts
