#pragma once

#include "engine/DemoList.hpp"

#include <filesystem>
#include <string_view>

namespace sokoban {

class MakerDraftStore;

// Writes the campaign that a demo's package is made from: the boards of the
// listed levels as they are saved in the Maker now, under their names in the
// demo. `root` must not exist yet or be an earlier one, which is replaced.
void writeDemoCampaign(const DemoList& list, const MakerDraftStore& store,
    const std::filesystem::path& root, std::string_view build);

} // namespace sokoban
