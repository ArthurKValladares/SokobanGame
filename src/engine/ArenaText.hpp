#pragma once

#include "engine/FrameArena.hpp"
#include "engine/Text.hpp"

#include <concepts>
#include <initializer_list>
#include <string_view>

// Text built for one frame. Each function writes into the arena and returns a
// view that is good until the arena is reset, so a label rebuilt every frame
// costs no heap allocation and needs no size chosen for it. An arena with no
// room gives an empty view, having logged once.
//
// The arena is the first argument in place of the std::string that trf() and
// trn() return. Text that outlives the frame still belongs in a std::string.
namespace sokoban {

[[nodiscard]] std::string_view trf(FrameArena& arena, TextId id, std::initializer_list<TextArg> arguments);
template <TextEnum E>
[[nodiscard]] std::string_view trf(FrameArena& arena, E value, std::initializer_list<TextArg> arguments)
{
    return trf(arena, textId(value), arguments);
}

[[nodiscard]] std::string_view trn(
    FrameArena& arena, TextId id, long long count, std::initializer_list<TextArg> arguments = {});
template <TextEnum E>
[[nodiscard]] std::string_view trn(
    FrameArena& arena, E value, long long count, std::initializer_list<TextArg> arguments = {})
{
    return trn(arena, textId(value), count, arguments);
}

// One piece of joinText(): text, or a whole number in decimal.
class TextPiece {
public:
    template <typename T>
        requires std::convertible_to<const T&, std::string_view>
    TextPiece(const T& text)
        : value_({}, std::string_view(text))
    {
    }
    template <std::integral Number>
        requires(!std::same_as<Number, bool> && !std::same_as<Number, char>)
    TextPiece(Number number)
        : value_({}, number)
    {
    }
    [[nodiscard]] std::string_view view() const { return value_.value(); }

private:
    TextArg value_;
};

// Pieces end to end, for numbers, names and marks that read the same in every
// language. A sentence is one registered string filled in with trf().
[[nodiscard]] std::string_view joinText(FrameArena& arena, std::initializer_list<TextPiece> pieces);

} // namespace sokoban
