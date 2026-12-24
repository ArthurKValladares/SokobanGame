#include "engine/Localization.hpp"

#include "engine/ArenaText.hpp"
#include "engine/Character.hpp"
#include "engine/LocalizationConfig.hpp"
#include "engine/Log.hpp"
#include "engine/TileTypes.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <fstream>
#include <memory>
#include <mutex>
#include <ostream>
#include <sstream>
#include <utility>

namespace sokoban {

namespace {

// ---------------------------------------------------------------------------
// The registry: one table per domain.
// ---------------------------------------------------------------------------

#define SOKOBAN_TEXT(id, english) SourceText { #id, english, {} },
#define SOKOBAN_TEXT_PLURAL(id, one, other) SourceText { #id, other, one },

constexpr SourceText commonTexts[] {
#include "engine/text/Common.def"
};
constexpr SourceText shellTexts[] {
#include "engine/text/Shell.def"
};
constexpr SourceText makerTexts[] {
#include "engine/text/Maker.def"
};
constexpr SourceText makerHelpTexts[] {
#include "engine/text/MakerHelp.def"
};
constexpr SourceText makerGuideTexts[] {
#include "engine/text/MakerGuide.def"
};

#undef SOKOBAN_TEXT
#undef SOKOBAN_TEXT_PLURAL

// Control names stay in InputActions.def, where an action's saved name is
// already the stable key and its label the English.
constexpr SourceText controlTexts[] {
#define SOKOBAN_INPUT_ACTION(id, name, label, ...)                             \
    SourceText { name, label, {} },
#include "engine/InputActions.def"
#undef SOKOBAN_INPUT_ACTION
};

// Hero names stay in the roster, keyed by the name board files use.
constexpr auto heroTexts = [] {
    std::array<SourceText, characterRoster.size()> rows {};
    for (std::size_t i = 0; i < rows.size(); ++i) {
        rows[i] = { characterRoster[i].name,
                    characterRoster[i].displayName,
                    {} };
    }
    return rows;
}();

// A tile has no saved name, only a symbol, so its key is its English
// display name with everything but letters and digits removed: "Conveyor
// Up" is "ConveyorUp". Renaming a tile therefore renames its key, and the
// language check reports the old one until the files follow.
struct TileTexts {
    std::vector<std::string> keys;
    std::vector<SourceText> rows;
};

const TileTexts& tileTexts()
{
    static const TileTexts texts = [] {
        TileTexts result;
        const auto& definitions = tileTypeDefinitions();
        result.keys.reserve(definitions.size());
        std::vector<std::string_view> names;
        names.reserve(definitions.size());
        for (const TileTypeDefinition& definition : definitions) {
            names.push_back(tileTypeDisplayName(definition.type));
            std::string key;
            for (const char character : names.back()) {
                if (std::isalnum(static_cast<unsigned char>(character)) != 0) {
                    key.push_back(character);
                }
            }
            result.keys.push_back(std::move(key));
        }
        result.rows.reserve(definitions.size());
        for (std::size_t i = 0; i < definitions.size(); ++i) {
            result.rows.push_back({ result.keys[i], names[i], {} });
        }
        return result;
    }();
    return texts;
}

constexpr std::array<std::string_view, textDomainCount> domainNames {
    "Common", "Shell", "Controls",  "Heroes",
    "Tiles",  "Maker", "MakerHelp", "MakerGuide",
};

std::string textOf(std::initializer_list<std::string_view> parts)
{
    std::string text;
    for (const std::string_view part : parts) text += part;
    return text;
}

using Registry = std::array<std::span<const SourceText>, textDomainCount>;

const Registry& registry()
{
    static const Registry tables = [] {
        Registry result;
        const auto set =
            [&result](TextDomain domain, std::span<const SourceText> rows) {
                result[static_cast<std::size_t>(domain)] = rows;
            };
        set(TextDomain::Common, commonTexts);
        set(TextDomain::Shell, shellTexts);
        set(TextDomain::Controls, controlTexts);
        set(TextDomain::Heroes, heroTexts);
        set(TextDomain::Tiles, tileTexts().rows);
        set(TextDomain::Maker, makerTexts);
        set(TextDomain::MakerHelp, makerHelpTexts);
        set(TextDomain::MakerGuide, makerGuideTexts);
        return result;
    }();
    return tables;
}

[[nodiscard]] const SourceText* sourceText(TextId id)
{
    const auto domain = static_cast<std::size_t>(id.domain);
    if (domain >= textDomainCount) return nullptr;
    const auto rows = registry()[domain];
    return id.index < rows.size() ? &rows[id.index] : nullptr;
}

[[nodiscard]] std::uint32_t orderKey(TextId id)
{
    return (static_cast<std::uint32_t>(id.domain) << 16) | id.index;
}

// ---------------------------------------------------------------------------
// The active language.
// ---------------------------------------------------------------------------

struct Languages {
    std::mutex mutex;
    // Never shrinks: text handed out stays valid for the process.
    std::vector<std::unique_ptr<const LanguageCatalog>> storage;
    // What can be selected now, in the order given to installLanguages.
    std::vector<const LanguageCatalog*> available;
    std::atomic<const LanguageCatalog*> active { nullptr };
};

Languages& languages()
{
    static Languages instance;
    return instance;
}

[[nodiscard]] std::string normalizedTag(std::string_view tag)
{
    std::string result(tag);
    for (char& character : result) {
        character = character == '_'
            ? '-'
            : static_cast<char>(
                  std::tolower(static_cast<unsigned char>(character)));
    }
    // "pt_BR.UTF-8" and "pt-BR@latin" name the same language.
    if (const auto end = result.find_first_of(".@"); end != std::string::npos) {
        result.erase(end);
    }
    return result;
}

[[nodiscard]] std::string_view primaryLanguage(std::string_view normalized)
{
    return normalized.substr(0, normalized.find('-'));
}

// ---------------------------------------------------------------------------
// Placeholders.
// ---------------------------------------------------------------------------

// Calls `text(piece)` for prose and `token(piece)` for each `{name}` and
// `<!tag!>`, in order. `{{` and `}}` reach `text` as written.
template <typename OnText, typename OnToken>
void splitTokens(std::string_view input, OnText&& text, OnToken&& token)
{
    std::size_t start = 0;
    std::size_t i = 0;
    const auto flush = [&](std::size_t end) {
        if (end > start) text(input.substr(start, end - start));
    };
    while (i < input.size()) {
        if (input[i] == '{' && i + 1 < input.size() && input[i + 1] == '{') {
            i += 2;
            continue;
        }
        if (input[i] == '{') {
            const auto close = input.find('}', i + 1);
            if (close != std::string_view::npos && close > i + 1) {
                flush(i);
                token(input.substr(i, close - i + 1));
                i = start = close + 1;
                continue;
            }
        }
        if (input[i] == '<' && i + 1 < input.size() && input[i + 1] == '!') {
            const auto close = input.find("!>", i + 2);
            if (close != std::string_view::npos) {
                flush(i);
                token(input.substr(i, close - i + 2));
                i = start = close + 2;
                continue;
            }
        }
        ++i;
    }
    flush(input.size());
}

// ---------------------------------------------------------------------------
// Reading a language file.
// ---------------------------------------------------------------------------

using Json = nlohmann::json;

[[nodiscard]] std::optional<PluralCategory> pluralCategoryFromName(
    std::string_view name)
{
    for (std::size_t i = 0; i < pluralCategoryCount; ++i) {
        const auto category = static_cast<PluralCategory>(i);
        if (pluralCategoryName(category) == name) return category;
    }
    return std::nullopt;
}

// The categories a language's counts can land in.
[[nodiscard]] std::array<bool, pluralCategoryCount> pluralCategoriesUsed(
    std::string_view tag)
{
    std::array<bool, pluralCategoryCount> used {};
    used[static_cast<std::size_t>(PluralCategory::Other)] = true;
    for (long long count = 0; count <= 200; ++count) {
        used[static_cast<std::size_t>(pluralCategory(tag, count))] = true;
    }
    return used;
}

void checkTokens(
    std::vector<std::string>& problems,
    std::string_view where,
    std::string_view english,
    std::string_view translation)
{
    const auto expected = textPlaceholders(english);
    const auto actual = textPlaceholders(translation);
    if (expected == actual) return;
    const auto list = [](const std::vector<std::string>& tokens) {
        if (tokens.empty()) return std::string("none");
        std::string joined;
        for (const std::string& token : tokens) {
            if (!joined.empty()) joined += ' ';
            joined += token;
        }
        return joined;
    };
    problems.push_back(
        std::string(where) +
        ": placeholders differ from the English (English has " +
        list(expected) + ", this has " + list(actual) + ")");
}

// Campaign prose is keyed by the text as authored, so there is no registry
// row to check a key against. The action tags must still survive
// translation, or a lectern would show a prompt for nothing.
void readCampaign(LanguageParseResult& result, const Json& entries)
{
    if (!entries.is_object()) {
        result.problems.emplace_back(
            "\"campaign\" must be an object of authored text to translation");
        return;
    }
    for (const auto& [authored, translation] : entries.items()) {
        const std::string where = "campaign: \"" + authored + "\"";
        if (!translation.is_string()) {
            result.problems.push_back(where + ": the translation must be text");
            continue;
        }
        auto text = translation.get<std::string>();
        if (authored.empty() || text.empty()) continue;
        checkTokens(result.problems, where, authored, text);
        result.catalog.campaign.push_back({ authored, std::move(text) });
    }
    std::sort(
        result.catalog.campaign.begin(),
        result.catalog.campaign.end(),
        [](const LanguageCatalog::AuthoredText& left,
           const LanguageCatalog::AuthoredText& right) {
            return left.authored < right.authored;
        });
}

void readDomain(
    LanguageParseResult& result,
    TextDomain domain,
    const Json& entries,
    const std::array<bool, pluralCategoryCount>& categoriesUsed)
{
    const std::string domainName(textDomainName(domain));
    if (!entries.is_object()) {
        result.problems.push_back(
            "strings." + domainName + " must be an object");
        return;
    }
    const auto rows = sourceTexts(domain);
    auto& texts = result.catalog.text[static_cast<std::size_t>(domain)];
    for (const auto& [key, value] : entries.items()) {
        const std::string where = textOf({ domainName, ".", key });
        const auto row = std::find_if(
            rows.begin(), rows.end(), [&key](const SourceText& source) {
                return source.key == key;
            });
        if (row == rows.end()) {
            result.problems.push_back(
                where + ": no such string in the registry");
            continue;
        }
        const auto index = static_cast<std::size_t>(row - rows.begin());
        if (value.is_string()) {
            const auto& translation = value.get_ref<const std::string&>();
            if (row->plural()) {
                result.problems.push_back(
                    where +
                    ": a counted string needs an object of plural forms");
                continue;
            }
            checkTokens(result.problems, where, row->english, translation);
            texts[index] = translation;
            continue;
        }
        if (!value.is_object() || !row->plural()) {
            result.problems.push_back(
                where +
                (row->plural()
                     ? ": a counted string needs an object of plural forms"
                     : ": must be a string"));
            continue;
        }
        LanguageCatalog::PluralForms forms {
            .id = { domain, static_cast<std::uint16_t>(index) }
        };
        bool hasOther = false;
        for (const auto& [categoryName, form] : value.items()) {
            const auto category = pluralCategoryFromName(categoryName);
            if (!category || !form.is_string()) {
                result.problems.push_back(
                    textOf({ where, ".", categoryName,
                        ": plural forms are strings named zero, one, two, few, "
                        "many or other" }));
                continue;
            }
            if (!categoriesUsed[static_cast<std::size_t>(*category)]) {
                result.problems.push_back(
                    textOf({ where, ".", categoryName, ": this language has no \"",
                        categoryName, "\" plural form" }));
                continue;
            }
            const auto& translation = form.get_ref<const std::string&>();
            checkTokens(
                result.problems,
                textOf({ where, ".", categoryName }),
                row->english,
                translation);
            if (*category == PluralCategory::Other) {
                hasOther = true;
                texts[index] = translation;
            } else {
                forms.forms[static_cast<std::size_t>(*category)] = translation;
            }
        }
        if (!hasOther) {
            result.problems.push_back(
                where + ": a counted string needs an \"other\" form");
            continue;
        }
        result.catalog.plurals.push_back(std::move(forms));
    }
}

// ---------------------------------------------------------------------------
// The pseudo-language.
// ---------------------------------------------------------------------------

[[nodiscard]] std::string_view accented(char character)
{
    switch (character) {
    case 'a':
        return "á";
    case 'c':
        return "ç";
    case 'e':
        return "é";
    case 'g':
        return "ĝ";
    case 'i':
        return "í";
    case 'n':
        return "ñ";
    case 'o':
        return "ö";
    case 's':
        return "š";
    case 'u':
        return "ü";
    case 'y':
        return "ý";
    case 'z':
        return "ž";
    case 'A':
        return "Å";
    case 'C':
        return "Ç";
    case 'E':
        return "É";
    case 'I':
        return "Î";
    case 'N':
        return "Ñ";
    case 'O':
        return "Ø";
    case 'S':
        return "Š";
    case 'U':
        return "Û";
    case 'Y':
        return "Ý";
    case 'Z':
        return "Ž";
    default:
        return {};
    }
}

[[nodiscard]] std::string pseudoText(std::string_view english)
{
    if (english.empty()) return {};
    std::string result = "[";
    std::size_t letters = 0;
    splitTokens(
        english,
        [&](std::string_view piece) {
            for (const char character : piece) {
                const auto replacement = accented(character);
                if (replacement.empty()) {
                    result.push_back(character);
                } else {
                    result.append(replacement);
                }
                if (std::isalpha(static_cast<unsigned char>(character)) != 0)
                    ++letters;
            }
        },
        [&](std::string_view token) { result.append(token); });
    // Roughly a third longer, as German or Portuguese tends to run.
    const std::size_t padding = (letters + 2) / 3;
    if (padding > 0) {
        result.push_back(' ');
        result.append(padding, '~');
    }
    result.push_back(']');
    return result;
}

} // namespace

// ---------------------------------------------------------------------------
// Registry access.
// ---------------------------------------------------------------------------

std::string_view textDomainName(TextDomain domain)
{
    const auto index = static_cast<std::size_t>(domain);
    return index < domainNames.size() ? domainNames[index]
                                      : std::string_view {};
}

std::optional<TextDomain> textDomainFromName(std::string_view name)
{
    for (std::size_t i = 0; i < domainNames.size(); ++i) {
        if (domainNames[i] == name) return static_cast<TextDomain>(i);
    }
    return std::nullopt;
}

std::span<const SourceText> sourceTexts(TextDomain domain)
{
    const auto index = static_cast<std::size_t>(domain);
    return index < textDomainCount ? registry()[index]
                                   : std::span<const SourceText> {};
}

std::size_t sourceTextCount()
{
    std::size_t count = 0;
    for (const auto rows : registry())
        count += rows.size();
    return count;
}

// ---------------------------------------------------------------------------
// Lookup and formatting.
// ---------------------------------------------------------------------------

std::string_view LanguageCatalog::find(TextId id) const
{
    const auto domain = static_cast<std::size_t>(id.domain);
    if (domain >= textDomainCount || id.index >= text[domain].size()) return {};
    return text[domain][id.index];
}

std::string_view LanguageCatalog::findPlural(TextId id, PluralCategory category)
    const
{
    if (category == PluralCategory::Other) return find(id);
    const auto entry = std::lower_bound(
        plurals.begin(),
        plurals.end(),
        orderKey(id),
        [](const PluralForms& forms, std::uint32_t key) {
            return orderKey(forms.id) < key;
        });
    if (entry == plurals.end() || entry->id != id) return {};
    return entry->forms[static_cast<std::size_t>(category)];
}

std::string_view LanguageCatalog::findCampaign(std::string_view authored) const
{
    const auto entry = std::lower_bound(
        campaign.begin(),
        campaign.end(),
        authored,
        [](const AuthoredText& prose, std::string_view key) {
            return std::string_view(prose.authored) < key;
        });
    if (entry == campaign.end() || entry->authored != authored) return {};
    return entry->translation;
}

std::string_view tr(TextId id)
{
    if (const LanguageCatalog* language =
            languages().active.load(std::memory_order_acquire)) {
        if (const auto translated = language->find(id); !translated.empty()) {
            return translated;
        }
    }
    const SourceText* source = sourceText(id);
    return source != nullptr ? source->english : std::string_view {};
}

namespace {

// Walks `pattern`, handing prose and argument values to `append` in order.
// `count`, when given, answers `{count}` ahead of the caller's arguments.
template <typename Append>
void formatPattern(
    std::string_view pattern,
    std::initializer_list<TextArg> arguments,
    const TextArg* count,
    Append&& append)
{
    std::size_t start = 0;
    const auto flush = [&](std::size_t end) {
        if (end > start) append(pattern.substr(start, end - start));
    };
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        const char character = pattern[i];
        if (character != '{' && character != '}') continue;
        if (i + 1 < pattern.size() && pattern[i + 1] == character) {
            // A doubled brace is one literal brace.
            flush(i + 1);
            start = i + 2;
            ++i;
            continue;
        }
        if (character != '{') continue;
        const auto close = pattern.find('}', i + 1);
        if (close == std::string_view::npos) continue;
        const auto name = pattern.substr(i + 1, close - i - 1);
        const TextArg* found =
            count != nullptr && count->name() == name ? count : nullptr;
        for (const TextArg& candidate : arguments) {
            if (found == nullptr && candidate.name() == name)
                found = &candidate;
        }
        if (found == nullptr) continue;
        flush(i);
        append(found->value());
        start = close + 1;
        i = close;
    }
    flush(pattern.size());
}

// Appends into fixed storage and stops, at a character boundary, when full.
class FixedSink {
public:
    explicit FixedSink(std::span<char> storage)
        : storage_(storage)
    {
    }
    void operator()(std::string_view piece)
    {
        if (full_) return;
        std::size_t length = std::min(piece.size(), storage_.size() - size_);
        if (length < piece.size()) {
            full_ = true;
            // Do not leave the first bytes of a UTF-8 sequence behind.
            while (length > 0 &&
                   (static_cast<unsigned char>(piece[length]) & 0xC0U) ==
                       0x80U) {
                --length;
            }
        }
        std::copy_n(piece.data(), length, storage_.data() + size_);
        size_ += length;
    }
    [[nodiscard]] std::string_view view() const
    {
        return { storage_.data(), size_ };
    }

private:
    std::span<char> storage_;
    std::size_t size_ = 0;
    bool full_ = false;
};

// The pattern a count selects: the active language's plural form, then its
// "other", then the English pair.
[[nodiscard]] std::string_view countedPattern(TextId id, long long count)
{
    std::string_view pattern;
    if (const LanguageCatalog* language =
            languages().active.load(std::memory_order_acquire)) {
        pattern =
            language->findPlural(id, pluralCategory(language->tag, count));
        if (pattern.empty()) pattern = language->find(id);
    }
    if (pattern.empty()) {
        if (const SourceText* source = sourceText(id)) {
            pattern = count == 1 && source->plural() ? source->englishOne
                                                     : source->english;
        }
    }
    return pattern;
}

} // namespace

void TextArg::setNumber(long long magnitude, bool negative)
{
    // Negation in unsigned arithmetic, so the smallest long long is safe.
    auto remaining = static_cast<unsigned long long>(magnitude);
    if (negative) remaining = 0ULL - remaining;
    std::size_t position = digits_.size();
    do {
        digits_[--position] = static_cast<char>('0' + remaining % 10ULL);
        remaining /= 10ULL;
    } while (remaining != 0ULL);
    if (negative) digits_[--position] = '-';
    digitCount_ = digits_.size() - position;
}

std::string formatText(
    std::string_view pattern,
    std::initializer_list<TextArg> arguments)
{
    std::string result;
    result.reserve(pattern.size() + 16);
    formatPattern(
        pattern, arguments, nullptr, [&result](std::string_view piece) {
            result.append(piece);
        });
    return result;
}

std::string_view formatTextTo(
    std::span<char> storage,
    std::string_view pattern,
    std::initializer_list<TextArg> arguments)
{
    FixedSink sink(storage);
    formatPattern(pattern, arguments, nullptr, sink);
    return sink.view();
}

std::string trf(TextId id, std::initializer_list<TextArg> arguments)
{
    return formatText(tr(id), arguments);
}

std::string trn(
    TextId id,
    long long count,
    std::initializer_list<TextArg> arguments)
{
    const TextArg counted { "count", count };
    std::string result;
    formatPattern(
        countedPattern(id, count),
        arguments,
        &counted,
        [&result](std::string_view piece) { result.append(piece); });
    return result;
}

std::string_view trnTo(
    std::span<char> storage,
    TextId id,
    long long count,
    std::initializer_list<TextArg> arguments)
{
    const TextArg counted { "count", count };
    FixedSink sink(storage);
    formatPattern(countedPattern(id, count), arguments, &counted, sink);
    return sink.view();
}

namespace {

// Measures, then writes, so the arena gives up exactly what the text needs.
template <typename Format>
[[nodiscard]] std::string_view writeText(FrameArena& arena, Format&& format)
{
    std::size_t length = 0;
    format([&length](std::string_view piece) { length += piece.size(); });
    if (length == 0) return {};
    char* const text = arena.allocateUninitialized<char>(length);
    if (text == nullptr) return {};
    char* end = text;
    format([&end](std::string_view piece) { end = std::copy_n(piece.data(), piece.size(), end); });
    return { text, length };
}

} // namespace

std::string_view trf(FrameArena& arena, TextId id, std::initializer_list<TextArg> arguments)
{
    return writeText(arena, [&](auto&& append) { formatPattern(tr(id), arguments, nullptr, append); });
}

std::string_view trn(
    FrameArena& arena, TextId id, long long count, std::initializer_list<TextArg> arguments)
{
    const TextArg counted { "count", count };
    return writeText(arena, [&](auto&& append) {
        formatPattern(countedPattern(id, count), arguments, &counted, append);
    });
}

std::string_view joinText(FrameArena& arena, std::initializer_list<TextPiece> pieces)
{
    return writeText(arena, [&](auto&& append) {
        for (const TextPiece& piece : pieces) append(piece.view());
    });
}

std::string_view tileTypeLocalizedName(TileType type)
{
    // The Tiles domain is the definition table, which is in enum order.
    if (static_cast<std::size_t>(type) >= tileTypeCount) return tileTypeDisplayName(type);
    return tr(TextId { TextDomain::Tiles, static_cast<std::uint16_t>(type) });
}

std::string_view characterLocalizedName(CharacterType type)
{
    // The Heroes domain is the roster, which is in enum order.
    return tr(TextId {
        TextDomain::Heroes,
        static_cast<std::uint16_t>(characterDefinition(type).type),
    });
}

std::ostream& operator<<(std::ostream& stream, const Text& text)
{
    return stream << text.view();
}

std::vector<std::string> textPlaceholders(std::string_view text)
{
    std::vector<std::string> tokens;
    splitTokens(
        text,
        [](std::string_view) {},
        [&tokens](std::string_view token) { tokens.emplace_back(token); });
    std::sort(tokens.begin(), tokens.end());
    return tokens;
}

// ---------------------------------------------------------------------------
// Plural rules (CLDR cardinals, whole numbers only).
// ---------------------------------------------------------------------------

std::string_view pluralCategoryName(PluralCategory category)
{
    switch (category) {
    case PluralCategory::Zero:
        return "zero";
    case PluralCategory::One:
        return "one";
    case PluralCategory::Two:
        return "two";
    case PluralCategory::Few:
        return "few";
    case PluralCategory::Many:
        return "many";
    case PluralCategory::Other:
    case PluralCategory::Count:
        break;
    }
    return "other";
}

PluralCategory pluralCategory(std::string_view languageTag, long long count)
{
    const std::string normalized = normalizedTag(languageTag);
    const std::string_view language = primaryLanguage(normalized);
    const long long n = count < 0 ? -count : count;
    const long long mod10 = n % 10;
    const long long mod100 = n % 100;
    const auto any = [language](std::initializer_list<std::string_view> list) {
        return std::find(list.begin(), list.end(), language) != list.end();
    };

    if (any({ "ja", "zh", "ko", "th", "vi", "id", "ms" }))
        return PluralCategory::Other;
    if (any({ "fr", "pt", "hi" }) && normalized != "pt-pt") {
        return n <= 1 ? PluralCategory::One : PluralCategory::Other;
    }
    if (any({ "ru", "uk" })) {
        if (mod10 == 1 && mod100 != 11) return PluralCategory::One;
        if (mod10 >= 2 && mod10 <= 4 && (mod100 < 12 || mod100 > 14))
            return PluralCategory::Few;
        return PluralCategory::Many;
    }
    if (language == "pl") {
        if (n == 1) return PluralCategory::One;
        if (mod10 >= 2 && mod10 <= 4 && (mod100 < 12 || mod100 > 14))
            return PluralCategory::Few;
        return PluralCategory::Many;
    }
    if (any({ "cs", "sk" })) {
        if (n == 1) return PluralCategory::One;
        return n >= 2 && n <= 4 ? PluralCategory::Few : PluralCategory::Other;
    }
    if (language == "ar") {
        if (n == 0) return PluralCategory::Zero;
        if (n == 1) return PluralCategory::One;
        if (n == 2) return PluralCategory::Two;
        if (mod100 >= 3 && mod100 <= 10) return PluralCategory::Few;
        return mod100 >= 11 ? PluralCategory::Many : PluralCategory::Other;
    }
    if (language == "he") {
        if (n == 1) return PluralCategory::One;
        return n == 2 ? PluralCategory::Two : PluralCategory::Other;
    }
    // English, German, Spanish, Italian, Dutch, the Nordic languages,
    // Turkish, European Portuguese and anything not listed above.
    return n == 1 ? PluralCategory::One : PluralCategory::Other;
}

// ---------------------------------------------------------------------------
// Language files.
// ---------------------------------------------------------------------------

LanguageParseResult parseLanguageCatalog(std::string_view json)
{
    LanguageParseResult result;
    for (std::size_t i = 0; i < textDomainCount; ++i) {
        result.catalog.text[i].resize(registry()[i].size());
    }

    Json root;
    try {
        root = Json::parse(json);
    } catch (const Json::parse_error& error) {
        result.problems.push_back(
            std::string("not valid JSON: ") + error.what());
        return result;
    }
    if (!root.is_object()) {
        result.problems.emplace_back("the document must be an object");
        return result;
    }
    for (const auto& [key, value] : root.items()) {
        if (key != "format" && key != "language" && key != "name" &&
            key != "comment" && key != "strings" && key != "campaign") {
            result.problems.push_back("unknown property \"" + key + "\"");
        }
    }
    if (!root.contains("format") || !root["format"].is_number_integer() ||
        root["format"].get<int>() != 1) {
        result.problems.emplace_back("\"format\" must be 1");
    }
    const auto text = [&root, &result](const char* property) {
        if (root.contains(property) && root[property].is_string() &&
            !root[property].get_ref<const std::string&>().empty()) {
            return root[property].get<std::string>();
        }
        result.problems.push_back(
            std::string("\"") + property + "\" must be a non-empty string");
        return std::string();
    };
    result.catalog.tag = text("language");
    result.catalog.name = text("name");
    if (!root.contains("strings") || !root["strings"].is_object()) {
        result.problems.emplace_back(
            "\"strings\" must be an object of domains");
        return result;
    }

    const auto categoriesUsed = pluralCategoriesUsed(result.catalog.tag);
    for (const auto& [domainName, entries] : root["strings"].items()) {
        const auto domain = textDomainFromName(domainName);
        if (!domain) {
            result.problems.push_back(
                "strings." + domainName + ": no such domain");
            continue;
        }
        readDomain(result, *domain, entries, categoriesUsed);
    }
    if (root.contains("campaign")) readCampaign(result, root["campaign"]);
    std::sort(
        result.catalog.plurals.begin(),
        result.catalog.plurals.end(),
        [](const LanguageCatalog::PluralForms& left,
           const LanguageCatalog::PluralForms& right) {
            return orderKey(left.id) < orderKey(right.id);
        });
    for (const auto& domain : result.catalog.text) {
        result.catalog.translated += static_cast<std::size_t>(std::count_if(
            domain.begin(), domain.end(), [](const std::string& entry) {
                return !entry.empty();
            }));
    }
    return result;
}

LanguageParseResult loadLanguageCatalog(const std::filesystem::path& file)
{
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        LanguageParseResult result;
        result.problems.emplace_back("the file could not be opened");
        return result;
    }
    std::ostringstream contents;
    contents << input.rdbuf();
    return parseLanguageCatalog(contents.str());
}

std::filesystem::path languageFilePath(
    const std::filesystem::path& contentRoot,
    std::string_view tag)
{
    return contentRoot / std::filesystem::path(config::localizationDirectory) /
        (std::string(tag) + ".json");
}

std::vector<LanguageCatalog> loadShippedLanguages(
    const std::filesystem::path& contentRoot)
{
    std::vector<LanguageCatalog> loaded;
    for (const std::string_view tag : config::shippedLanguages) {
        const auto file = languageFilePath(contentRoot, tag);
        LanguageParseResult result = loadLanguageCatalog(file);
        if (result.ok() &&
            normalizedTag(result.catalog.tag) != normalizedTag(tag)) {
            result.problems.push_back(
                "\"language\" is " + result.catalog.tag + " in the file for " +
                std::string(tag));
        }
        if (!result.ok()) {
            auto message = log::error(log::Category::Assets);
            message << "Language " << tag << " is unavailable ("
                    << file.string() << "):";
            for (const std::string& problem : result.problems)
                message << "\n  " << problem;
            continue;
        }
        log::info(log::Category::Assets)
            << "Language " << result.catalog.tag << ": "
            << result.catalog.translated << " of " << sourceTextCount()
            << " strings translated";
        loaded.push_back(std::move(result.catalog));
    }
    return loaded;
}

std::string sourceLanguageTemplate()
{
    nlohmann::ordered_json strings = nlohmann::ordered_json::object();
    for (std::size_t i = 0; i < textDomainCount; ++i) {
        nlohmann::ordered_json domain = nlohmann::ordered_json::object();
        for (const SourceText& source : registry()[i]) {
            if (source.plural()) {
                domain[std::string(source.key)] = {
                    { "one", source.englishOne },
                    { "other", source.english },
                };
            } else {
                domain[std::string(source.key)] = source.english;
            }
        }
        strings[std::string(domainNames[i])] = std::move(domain);
    }
    const nlohmann::ordered_json root {
        { "format", 1 },
        { "language", localization::sourceLanguageTag },
        { "name", localization::sourceLanguageName },
        { "strings", std::move(strings) },
    };
    return root.dump(2) + "\n";
}

LanguageCatalog pseudoLanguageCatalog()
{
    LanguageCatalog catalog;
    catalog.tag = pseudoLanguageTag;
    catalog.name = "[Pseudo]";
    for (std::size_t i = 0; i < textDomainCount; ++i) {
        const auto rows = registry()[i];
        catalog.text[i].reserve(rows.size());
        for (std::size_t row = 0; row < rows.size(); ++row) {
            catalog.text[i].push_back(pseudoText(rows[row].english));
            if (rows[row].plural()) {
                LanguageCatalog::PluralForms forms {
                    .id = { static_cast<TextDomain>(i),
                            static_cast<std::uint16_t>(row) },
                };
                forms.forms[static_cast<std::size_t>(PluralCategory::One)] =
                    pseudoText(rows[row].englishOne);
                catalog.plurals.push_back(std::move(forms));
            }
        }
        catalog.translated += rows.size();
    }
    return catalog;
}

// ---------------------------------------------------------------------------
// The active language.
// ---------------------------------------------------------------------------

namespace localization {

void installLanguages(std::vector<LanguageCatalog> installed)
{
    Languages& state = languages();
    const std::lock_guard lock(state.mutex);
    const LanguageCatalog* previous =
        state.active.load(std::memory_order_acquire);
    const std::string previousTag =
        previous != nullptr ? normalizedTag(previous->tag) : std::string();
    state.available.clear();
    const LanguageCatalog* replacement = nullptr;
    for (LanguageCatalog& language : installed) {
        state.storage.push_back(
            std::make_unique<const LanguageCatalog>(std::move(language)));
        const LanguageCatalog* stored = state.storage.back().get();
        state.available.push_back(stored);
        if (previous != nullptr && normalizedTag(stored->tag) == previousTag)
            replacement = stored;
    }
    state.active.store(replacement, std::memory_order_release);
}

std::vector<LanguageInfo> availableLanguages()
{
    Languages& state = languages();
    const std::lock_guard lock(state.mutex);
    std::vector<LanguageInfo> result;
    result.reserve(state.available.size() + 1);
    result.push_back(
        { sourceLanguageTag, sourceLanguageName, sourceTextCount() });
    for (const LanguageCatalog* language : state.available) {
        result.push_back(
            { language->tag, language->name, language->translated });
    }
    return result;
}

std::size_t languageCount()
{
    Languages& state = languages();
    const std::lock_guard lock(state.mutex);
    return state.available.size() + 1;
}

LanguageInfo languageAt(std::size_t index)
{
    if (index == 0)
        return { sourceLanguageTag, sourceLanguageName, sourceTextCount() };
    Languages& state = languages();
    const std::lock_guard lock(state.mutex);
    if (index > state.available.size()) return {};
    const LanguageCatalog* language = state.available[index - 1];
    return { language->tag, language->name, language->translated };
}

bool setActiveLanguage(std::string_view tag)
{
    Languages& state = languages();
    const std::lock_guard lock(state.mutex);
    const std::string wanted = normalizedTag(tag);
    for (const LanguageCatalog* language : state.available) {
        if (normalizedTag(language->tag) == wanted) {
            state.active.store(language, std::memory_order_release);
            return true;
        }
    }
    state.active.store(nullptr, std::memory_order_release);
    return wanted.empty() || wanted == sourceLanguageTag;
}

std::string_view activeLanguage()
{
    const LanguageCatalog* language =
        languages().active.load(std::memory_order_acquire);
    return language != nullptr ? std::string_view(language->tag)
                               : sourceLanguageTag;
}

std::string_view campaignText(std::string_view authored)
{
    if (const LanguageCatalog* language =
            languages().active.load(std::memory_order_acquire)) {
        if (const auto translated = language->findCampaign(authored);
            !translated.empty()) {
            return translated;
        }
    }
    return authored;
}

std::string resolveLanguage(
    std::string_view requested,
    std::span<const std::string> preferredLocales)
{
    const auto available = availableLanguages();
    const auto match =
        [&available](std::string_view wanted) -> std::optional<std::string> {
        const std::string normalized = normalizedTag(wanted);
        if (normalized.empty()) return std::nullopt;
        for (const LanguageInfo& language : available) {
            if (normalizedTag(language.tag) == normalized)
                return std::string(language.tag);
        }
        for (const LanguageInfo& language : available) {
            const std::string candidate = normalizedTag(language.tag);
            if (primaryLanguage(candidate) == primaryLanguage(normalized)) {
                return std::string(language.tag);
            }
        }
        return std::nullopt;
    };
    if (auto exact = match(requested)) return *exact;
    for (const std::string& locale : preferredLocales) {
        if (auto found = match(locale)) return *found;
    }
    return std::string(sourceLanguageTag);
}

ScopedLanguage::ScopedLanguage(std::string_view tag)
    : previous_(activeLanguage())
{
    setActiveLanguage(tag);
}

ScopedLanguage::~ScopedLanguage()
{
    setActiveLanguage(previous_);
}

} // namespace localization

} // namespace sokoban
