#pragma once

#include "engine/PuzzleId.hpp"

#include <algorithm>
#include <charconv>
#include <string>
#include <string_view>

namespace sokoban {

// Older bundled and installed revisions used two decimal address components.
// Canonicalize only those known origins. Private/imported IDs are opaque.
inline std::string canonicalPuzzleImportKey(std::string_view key)
{
    const auto slashes = std::ranges::count(key, '/');
    if (!(key.starts_with("default/") && slashes == 2) &&
        !(key.starts_with("installed/") && slashes == 4)) return std::string(key);
    const auto end = key.rfind('/');
    const auto middle = key.rfind('/', end - 1);
    if (key.substr(middle + 1, end - middle - 1) == "puzzle") return std::string(key);
    const auto parse = [](std::string_view part) -> std::optional<int> {
        int number = 0;
        const auto result = std::from_chars(part.data(), part.data() + part.size(), number);
        if (result.ec != std::errc{} || result.ptr != part.data() + part.size() || number < 0) return {};
        return number;
    };
    const auto l = parse(key.substr(middle + 1, end - middle - 1));
    const auto s = parse(key.substr(end + 1));
    const auto id = l && s ? tryLegacyPuzzleId(*l, *s) : std::nullopt;
    if (!id) return std::string(key);
    return std::string(key.substr(0, middle)) + "/puzzle/" + std::to_string(id->value);
}

} // namespace sokoban
