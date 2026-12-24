#pragma once

#include <nlohmann/json.hpp>

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace sokoban {

// A whole number from `least` to `most`, or nothing for any other value: the
// library's own get<Integer>() cuts off what does not fit.
template <std::integral Integer>
[[nodiscard]] std::optional<Integer> wholeNumber(const auto& json,
    Integer least = std::numeric_limits<Integer>::min(), Integer most = std::numeric_limits<Integer>::max())
{
    const auto fitted = [=](auto number) {
        const bool fits = std::cmp_greater_equal(number, least) && std::cmp_less_equal(number, most);
        return fits ? std::optional(static_cast<Integer>(number)) : std::nullopt;
    };
    if (json.is_number_unsigned()) return fitted(json.template get<uint64_t>());
    return json.is_number_integer() ? fitted(json.template get<int64_t>()) : std::nullopt;
}

// Gives `append` the pieces of a JSON string that holds some text. What is not
// UTF-8 becomes the replacement character.
void jsonText(std::string_view text, const auto& append)
{
    const bool plain = std::ranges::all_of(
        text, [](char c) { return c >= ' ' && c <= '~' && c != '"' && c != '\\'; });
    if (plain) {
        append("\"");
        append(text);
        append("\"");
    } else {
        append(nlohmann::json(text).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
    }
}

// Whether text is UTF-8, which is all that JSON can hold, on a single line.
[[nodiscard]] inline bool isSingleLineText(std::string_view text)
{
    if (std::ranges::any_of(text, [](unsigned char byte) { return byte < 32 || byte == 127; })) return false;
    // The line breaks outside ASCII.
    for (const std::string_view lineBreak : { "\xc2\x85", "\xe2\x80\xa8", "\xe2\x80\xa9" }) {
        if (text.find(lineBreak) != std::string_view::npos) return false;
    }
    try {
        (void)nlohmann::json(text).dump();
        return true;
    } catch (const nlohmann::json::type_error&) {
        return false;
    }
}

} // namespace sokoban
