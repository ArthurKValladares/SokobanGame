#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <ranges>

namespace sokoban {

// Whether `range` holds `value`. This is std::ranges::contains, which C++20
// does not have yet.
template <std::ranges::input_range Range, typename Value, typename Projection = std::identity>
[[nodiscard]] constexpr bool contains(const Range& range, const Value& value, Projection projection = {})
{
    return std::ranges::find(range, value, projection) != std::ranges::end(range);
}

// The first element whose projection equals `value`, or null. For the many
// short lists of records that are looked up by their cell or id.
template <std::ranges::forward_range Range, typename Value, typename Projection = std::identity>
    requires std::ranges::borrowed_range<Range>
[[nodiscard]] constexpr auto findIn(Range&& range, const Value& value, Projection projection = {})
    -> decltype(std::addressof(*std::ranges::begin(range)))
{
    const auto found = std::ranges::find(range, value, projection);
    return found == std::ranges::end(range) ? nullptr : std::addressof(*found);
}

} // namespace sokoban
