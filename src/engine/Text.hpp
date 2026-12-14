#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

// Player-facing text.
//
// Every string a player reads is named in a registry and looked up in the
// active language with tr(). English is compiled in, so text is available
// before any content loads and a build with no language files still reads
// correctly; a translation that lacks an entry shows the English for it.
//
// A registry is a *domain*: one table of (key, English) pairs. Most are a
// `.def` file under engine/text/ with an enum beside it. A few reuse a
// table the engine already had, so that an action's or a tile's name is
// still written in one place. engine/Localization.cpp lists them all.
//
// Logs, exception messages, developer tools and anything stored in a file
// stay in English and do not go through here.

namespace sokoban {

// Append only: a language file names domains by textDomainName(), not by
// number, but TextId values are compared and stored in tables.
enum class TextDomain : std::uint8_t {
    Common,
    Shell,
    Controls,
    Heroes,
    Tiles,
    Maker,
    MakerHelp,
    MakerGuide,
    Count,
};

inline constexpr std::size_t textDomainCount =
    static_cast<std::size_t>(TextDomain::Count);

// One registered string: its domain and its row in that domain's table.
struct TextId {
    TextDomain domain = TextDomain::Common;
    std::uint16_t index = 0;

    constexpr bool operator==(const TextId&) const = default;
};

// An enum of one domain's rows; see the headers in engine/text/. Each is
// declared from its `.def` file and names its domain with textDomainOf().
template <typename E>
concept TextEnum = std::is_enum_v<E> && requires(E value) {
    { textDomainOf(value) } -> std::same_as<TextDomain>;
};

template <TextEnum E> [[nodiscard]] constexpr TextId textId(E value) noexcept
{
    return { textDomainOf(value), static_cast<std::uint16_t>(value) };
}

// The string in the active language, or its English when the language has
// no entry for it. The view stays valid until the process exits: language
// tables are never freed, so a caller may keep it across a language change
// (it will then be in the language it was read in).
[[nodiscard]] std::string_view tr(TextId id);

template <TextEnum E> [[nodiscard]] std::string_view tr(E value)
{
    return tr(textId(value));
}

// A named value for a `{name}` placeholder. It refers to the text it is
// given, which must outlive the call it is passed to, and holds a number's
// digits itself, so building one never allocates.
class TextArg {
public:
    TextArg(std::string_view argumentName, std::string_view text)
        : name_(argumentName)
        , text_(text)
    {
    }
    TextArg(std::string_view argumentName, const char* text)
        : name_(argumentName)
        , text_(text)
    {
    }
    TextArg(std::string_view argumentName, const std::string& text)
        : name_(argumentName)
        , text_(text)
    {
    }
    template <std::integral Number>
        requires(!std::same_as<Number, bool> && !std::same_as<Number, char>)
    TextArg(std::string_view argumentName, Number number)
        : name_(argumentName)
    {
        setNumber(static_cast<long long>(number), std::cmp_less(number, 0));
    }

    [[nodiscard]] std::string_view name() const { return name_; }
    [[nodiscard]] std::string_view value() const
    {
        return digitCount_ == 0
            ? text_
            : std::string_view(
                  digits_.data() + digits_.size() - digitCount_, digitCount_);
    }

private:
    // `magnitude` is the value itself, or for an unsigned type too large for
    // long long its bit pattern, which `negative == false` then reads back.
    void setNumber(long long magnitude, bool negative);

    std::string_view name_;
    std::string_view text_;
    // Right-aligned: sign, then up to twenty digits.
    std::array<char, 21> digits_ {};
    std::size_t digitCount_ = 0;
};

// Replaces each `{name}` in `pattern` with the argument of that name. `{{`
// and `}}` stand for the braces themselves. A placeholder with no argument
// is left as written, which is how a mistake shows up on screen.
[[nodiscard]] std::string formatText(
    std::string_view pattern,
    std::initializer_list<TextArg> arguments);
// The same into `storage`, returning what was written. Text that does not
// fit is cut at a character boundary. This is the form for drawing code
// that runs every frame: it does not allocate.
std::string_view formatTextTo(
    std::span<char> storage,
    std::string_view pattern,
    std::initializer_list<TextArg> arguments);

// tr() followed by formatText(). Sentences are never built by joining
// pieces: word order differs between languages, so the whole sentence is
// one registered string with placeholders.
[[nodiscard]] std::string trf(
    TextId id,
    std::initializer_list<TextArg> arguments);

template <TextEnum E>
[[nodiscard]] std::string trf(E value, std::initializer_list<TextArg> arguments)
{
    return trf(textId(value), arguments);
}

// The form of a counted string that the active language uses for `count`,
// with `{count}` filled in beside any other arguments. The string must be
// registered with SOKOBAN_TEXT_PLURAL.
[[nodiscard]] std::string trn(
    TextId id,
    long long count,
    std::initializer_list<TextArg> arguments = {});
std::string_view trnTo(
    std::span<char> storage,
    TextId id,
    long long count,
    std::initializer_list<TextArg> arguments = {});

template <TextEnum E>
[[nodiscard]] std::string trn(
    E value,
    long long count,
    std::initializer_list<TextArg> arguments = {})
{
    return trn(textId(value), count, arguments);
}

// Formatted text in storage of its own, for a label that is rebuilt every
// frame. Menus are held to zero allocations a frame, and trf() returns a
// std::string. Size it for the longest translation, not for the English.
template <std::size_t Capacity> class TextBuffer {
public:
    template <TextEnum E>
    std::string_view format(E value, std::initializer_list<TextArg> arguments)
    {
        return formatTextTo(storage_, tr(value), arguments);
    }
    template <TextEnum E>
    std::string_view count(
        E value,
        long long number,
        std::initializer_list<TextArg> arguments = {})
    {
        return trnTo(storage_, textId(value), number, arguments);
    }

    // For formatText patterns that are not registered text.
    [[nodiscard]] std::span<char> storage() { return storage_; }

private:
    std::array<char, Capacity> storage_ {};
};

// Text for a table that is built before any language is known: either a
// registered string, read in the active language each time it is used, or
// fixed text that is the same in every language (a number, a resolution,
// a name the player typed).
class Text {
public:
    constexpr Text() = default;
    constexpr Text(TextId id)
        : id_(id)
        , registered_(true)
    {
    }
    template <TextEnum E>
    constexpr Text(E value)
        : Text(textId(value))
    {
    }
    [[nodiscard]] static constexpr Text fixed(std::string_view text)
    {
        Text result;
        result.fixed_ = text;
        return result;
    }

    [[nodiscard]] std::string_view view() const
    {
        return registered_ ? tr(id_) : fixed_;
    }
    [[nodiscard]] std::string str() const { return std::string(view()); }
    [[nodiscard]] bool empty() const { return view().empty(); }
    operator std::string_view() const { return view(); }

    [[nodiscard]] constexpr bool registered() const { return registered_; }
    [[nodiscard]] constexpr TextId id() const { return id_; }

    friend bool operator==(const Text& left, std::string_view right)
    {
        return left.view() == right;
    }

private:
    TextId id_ {};
    std::string_view fixed_;
    bool registered_ = false;
};

std::ostream& operator<<(std::ostream& stream, const Text& text);

} // namespace sokoban
