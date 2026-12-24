#pragma once

#include "engine/OverworldMap.hpp"

#include <nlohmann/json.hpp>

#include <string>
#include <string_view>

namespace sokoban::makerDraftCodec {

// Saved and recovery drafts allow incomplete puzzles and overworlds.
void validateDraftGrid(const Puzzle::Definition& definition);
// A puzzle as the lines of its file, for a JSON document. A tile is one byte,
// and those from Hedge Wall on are bytes JSON refuses, because they are not
// UTF-8. So a row is written with each of them as its Latin-1 character.
[[nodiscard]] nlohmann::json encodeDefinition(
    const Puzzle::Definition& definition);
[[nodiscard]] Puzzle::Definition decodeDefinition(
    const nlohmann::json& encoded,
    std::string_view name);
[[nodiscard]] std::string utf8FromLatin1(std::string_view text);
[[nodiscard]] nlohmann::json encodeOverworld(
    const OverworldDraftOverride& draft);
[[nodiscard]] OverworldDraftOverride decodeOverworld(
    const nlohmann::json& encoded,
    std::string_view name);

} // namespace sokoban::makerDraftCodec
