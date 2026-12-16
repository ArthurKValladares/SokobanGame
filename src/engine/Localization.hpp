#pragma once

#include "engine/LocalizationConfig.hpp"
#include "engine/Text.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Languages: the registry every language is checked against, the files
// translations are read from, and the process-wide active language that
// tr() reads. See engine/Text.hpp for what goes through it.

namespace sokoban {

// One registered string as its domain's table declares it.
struct SourceText {
    // Names the string in a language file, unique within its domain.
    std::string_view key;
    // The English, and for a counted string its form for any count but one.
    std::string_view english;
    // A counted string's English for exactly one; empty for other strings.
    std::string_view englishOne;

    [[nodiscard]] constexpr bool plural() const { return !englishOne.empty(); }
};

[[nodiscard]] std::string_view textDomainName(TextDomain domain);
[[nodiscard]] std::optional<TextDomain> textDomainFromName(
    std::string_view name);
[[nodiscard]] std::span<const SourceText> sourceTexts(TextDomain domain);
[[nodiscard]] std::size_t sourceTextCount();

// The CLDR plural categories, in the order language files may name them.
enum class PluralCategory : std::uint8_t {
    Zero,
    One,
    Two,
    Few,
    Many,
    Other,
    Count,
};

inline constexpr std::size_t pluralCategoryCount =
    static_cast<std::size_t>(PluralCategory::Count);

[[nodiscard]] std::string_view pluralCategoryName(PluralCategory category);
// The category a whole number takes in a language, by the CLDR cardinal
// rules for the languages listed in Localization.cpp. A language that is
// not listed counts as English does: one, and other.
[[nodiscard]] PluralCategory pluralCategory(
    std::string_view languageTag,
    long long count);

// One language's translations.
struct LanguageCatalog {
    // BCP 47, as the file states it: "pt-BR".
    std::string tag;
    // The language's own name for itself, shown in the language list.
    std::string name;
    // A row per source text, in registry order. Empty means untranslated.
    std::array<std::vector<std::string>, textDomainCount> text;

    struct PluralForms {
        TextId id;
        // Indexed by PluralCategory; Other is in `text` and empty here.
        std::array<std::string, pluralCategoryCount> forms;
    };
    // The forms of counted strings, sorted by id.
    std::vector<PluralForms> plurals;

    std::size_t translated = 0;

    // Campaign prose such as lectern text. A campaign is content rather than
    // code, so its text has no registry row: the file's "campaign" object
    // maps the text as authored to its translation. Sorted by `authored`.
    struct AuthoredText {
        std::string authored;
        std::string translation;
    };
    std::vector<AuthoredText> campaign;

    [[nodiscard]] std::string_view find(TextId id) const;
    [[nodiscard]] std::string_view findCampaign(
        std::string_view authored) const;
    [[nodiscard]] std::string_view findPlural(
        TextId id,
        PluralCategory category) const;
};

struct LanguageParseResult {
    LanguageCatalog catalog;
    // What is wrong with the file, one line each. A file with problems is
    // refused by staging and skipped by the game.
    std::vector<std::string> problems;

    [[nodiscard]] bool ok() const { return problems.empty(); }
};

// Reads a language file's text. Missing entries are not problems: the
// language shows English for them, and `catalog.translated` counts the
// rest. These are: a key or domain the registry does not have, a
// placeholder or `<!action!>` tag that differs from the English, a plural
// category the language does not use or a counted string without "other",
// and anything that is not the documented shape.
[[nodiscard]] LanguageParseResult parseLanguageCatalog(std::string_view json);
[[nodiscard]] LanguageParseResult loadLanguageCatalog(
    const std::filesystem::path& file);
// Where a shipped language's file is, under the content root.
[[nodiscard]] std::filesystem::path languageFilePath(
    const std::filesystem::path& contentRoot,
    std::string_view tag);
// Every language in config::shippedLanguages that reads without a problem.
// A file that does not is logged and left out; it is never a reason for a
// launch to fail.
[[nodiscard]] std::vector<LanguageCatalog> loadShippedLanguages(
    const std::filesystem::path& contentRoot);

// The registry as a language file: every key with its English. This is the
// template a translator starts from.
[[nodiscard]] std::string sourceLanguageTemplate();

// English with its letters accented and its length padded, between
// brackets. Text on screen that is not bracketed did not come through
// tr(), and text that is cut off has no room for a longer language.
[[nodiscard]] LanguageCatalog pseudoLanguageCatalog();
inline constexpr std::string_view pseudoLanguageTag = "qps-ploc";

// The placeholders (`{name}`) and action tags (`<!Move Up!>`) in a string,
// sorted, as the checks above compare them.
[[nodiscard]] std::vector<std::string> textPlaceholders(std::string_view text);

namespace localization {

struct LanguageInfo {
    std::string_view tag;
    std::string_view name;
    std::size_t translated = 0;
};

inline constexpr std::string_view sourceLanguageTag = "en";
inline constexpr std::string_view sourceLanguageName = "English";

// Makes these languages selectable beside English. Process-wide, like the
// log: call it on the thread that draws, between frames. Languages
// installed earlier stay in memory, so text read from them stays valid.
void installLanguages(std::vector<LanguageCatalog> languages);
// English first, then the installed languages in the order given.
[[nodiscard]] std::vector<LanguageInfo> availableLanguages();
// The same list without building it, for code that draws every frame.
// An index past the end gives an empty entry.
[[nodiscard]] std::size_t languageCount();
[[nodiscard]] LanguageInfo languageAt(std::size_t index);
// False, and English, when no installed language has that tag.
bool setActiveLanguage(std::string_view tag);
[[nodiscard]] std::string_view activeLanguage();

// Campaign prose in the active language: the translation when the language
// file's "campaign" object has one for this text, otherwise the text as
// authored. The Maker edits the authored text and never calls this.
[[nodiscard]] std::string_view campaignText(std::string_view authored);

// The available language that best fits what was asked for: `requested`
// when it names one, otherwise the first of `preferredLocales` ("pt-BR",
// "pt_PT", "es") that matches by tag or by language alone, otherwise
// English. An empty `requested` means "follow the system".
[[nodiscard]] std::string resolveLanguage(
    std::string_view requested,
    std::span<const std::string> preferredLocales);

// Restores the language that was active when it was made; for tests.
class ScopedLanguage {
public:
    explicit ScopedLanguage(std::string_view tag);
    ~ScopedLanguage();
    ScopedLanguage(const ScopedLanguage&) = delete;
    ScopedLanguage& operator=(const ScopedLanguage&) = delete;

private:
    std::string previous_;
};

} // namespace localization

} // namespace sokoban
