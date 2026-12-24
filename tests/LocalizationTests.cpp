#include "TestHarness.hpp"

#include "engine/InputBindings.hpp"
#include "engine/Localization.hpp"
#include "engine/LocalizationConfig.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/text/ShellText.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace sokoban;

// Enough of JSON's string escaping for prose: quotes and backslashes.
std::string jsonQuoted(std::string_view text)
{
    std::string quoted = "\"";
    for (const char character : text) {
        if (character == '"' || character == '\\') quoted += '\\';
        quoted += character;
    }
    quoted += '"';
    return quoted;
}

bool mentions(const std::vector<std::string>& problems, std::string_view needle)
{
    return std::any_of(
        problems.begin(), problems.end(), [needle](const std::string& problem) {
            return problem.find(needle) != std::string::npos;
        });
}

LanguageParseResult parse(
    std::string_view strings,
    std::string_view tag = "pt-BR")
{
    return parseLanguageCatalog(
        R"({"format":1,"language":")" + std::string(tag) +
        R"(","name":"Test","strings":)" + std::string(strings) + "}");
}

void registryIsWellFormed()
{
    TEST("registry");
    std::size_t total = 0;
    for (std::size_t i = 0; i < textDomainCount; ++i) {
        const auto domain = static_cast<TextDomain>(i);
        CHECK(!textDomainName(domain).empty());
        CHECK(textDomainFromName(textDomainName(domain)) == domain);
        std::set<std::string_view> keys;
        for (const SourceText& source : sourceTexts(domain)) {
            CHECK_MESSAGE(!source.key.empty(), "every string has a key");
            CHECK_MESSAGE(!source.english.empty(), "every string has English");
            if (!keys.insert(source.key).second) {
                ++failures;
                std::cerr << "FAIL [registry] duplicate key "
                          << textDomainName(domain) << '.' << source.key
                          << '\n';
            }
            // A counted string says how many in both of its forms.
            if (source.plural()) {
                CHECK(
                    textPlaceholders(source.english) ==
                    textPlaceholders(source.englishOne));
            }
            ++total;
        }
        CHECK(!keys.empty());
    }
    CHECK(total == sourceTextCount());
    CHECK(!textDomainFromName("NoSuchDomain"));

    // Control names come from the action registry, in its order.
    const auto controls = sourceTexts(TextDomain::Controls);
    CHECK(controls.size() == inputActionCount);
    for (std::size_t i = 0; i < controls.size() && i < inputActionCount; ++i) {
        CHECK(controls[i].key == inputActionDefinitions[i].name);
        CHECK(controls[i].english == inputActionDefinitions[i].label);
    }
}

void englishIsBuiltIn()
{
    TEST("english");
    const localization::ScopedLanguage english("en");
    CHECK(localization::activeLanguage() == "en");
    CHECK(tr(CommonText::Back) == "Back");
    CHECK(tr(ShellText::OptionsGraphics) == "Graphics");
    CHECK(tr(TextId { TextDomain::Count, 0 }).empty());
    CHECK(tr(TextId { TextDomain::Common, 60000 }).empty());

    const Text registered = CommonText::Cancel;
    const Text fixed = Text::fixed("1920 x 1080");
    CHECK(registered == "Cancel" && registered.registered());
    CHECK(fixed == "1920 x 1080" && !fixed.registered());
    CHECK(std::string_view(registered) == "Cancel");
    CHECK(Text().empty());
}

void formattingFillsNamedPlaceholders()
{
    TEST("format");
    CHECK(formatText("Slot {slot}", { { "slot", 3 } }) == "Slot 3");
    CHECK(formatText("{a}{b}{a}", { { "a", "x" }, { "b", "y" } }) == "xyx");
    // A missing argument stays visible; doubled braces are literal.
    CHECK(formatText("Hello {name}", {}) == "Hello {name}");
    CHECK(formatText("{{literal}} {x}", { { "x", 1 } }) == "{literal} 1");
    CHECK(formatText("open { brace", { { "brace", 1 } }) == "open { brace");
    // A value is not scanned again.
    CHECK(formatText("{a}", { { "a", "{b}" }, { "b", "no" } }) == "{b}");

    const localization::ScopedLanguage english("en");
    CHECK(
        trf(ShellText::SlotDeleteQuestion, { { "slot", 2 } }) ==
        "Delete slot 2?");
    CHECK(trn(ShellText::SlotPuzzlesSolved, 1) == "1 puzzle solved");
    CHECK(trn(ShellText::SlotPuzzlesSolved, 0) == "0 puzzles solved");
    CHECK(trn(ShellText::SlotPuzzlesSolved, 12) == "12 puzzles solved");

    // Numbers keep their sign and their full range.
    CHECK(formatText("{n}", { { "n", -42 } }) == "-42");
    CHECK(formatText("{n}", { { "n", 0U } }) == "0");
    CHECK(
        formatText("{n}", { { "n", std::numeric_limits<long long>::min() } }) ==
        "-9223372036854775808");
    CHECK(
        formatText(
            "{n}",
            { { "n", std::numeric_limits<unsigned long long>::max() } }) ==
        "18446744073709551615");
    CHECK(formatText("{n}", { { "n", std::size_t { 7 } } }) == "7");

    // The fixed-storage forms give the same text without allocating, and
    // cut what does not fit between characters, never inside one.
    TextBuffer<64> buffer;
    CHECK(
        buffer.format(ShellText::SlotDeleteQuestion, { { "slot", 2 } }) ==
        "Delete slot 2?");
    CHECK(buffer.count(ShellText::SlotPuzzlesSolved, 1) == "1 puzzle solved");
    CHECK(buffer.count(ShellText::SlotPuzzlesSolved, 3) == "3 puzzles solved");
    std::array<char, 5> small {};
    CHECK(formatTextTo(small, "abcdefgh", {}) == "abcde");
    CHECK(formatTextTo(small, "{x}", { { "x", "123456789" } }) == "12345");
    CHECK(formatTextTo(small, "abcdé", {}) == "abcd");
    CHECK(formatTextTo(small, "abcé", {}) == "abcé");
    CHECK(formatTextTo(small, "ab", {}) == "ab");
    CHECK(formatTextTo(std::span<char> {}, "ab", {}).empty());

    CHECK(
        (textPlaceholders("{b} and {a} <!Move Up!> {{x}}") ==
         std::vector<std::string> { "<!Move Up!>", "{a}", "{b}" }));
    CHECK(textPlaceholders("plain").empty());
}

void pluralRulesFollowCldr()
{
    TEST("plurals");
    using enum PluralCategory;
    CHECK(pluralCategory("en", 1) == One && pluralCategory("en", 0) == Other);
    CHECK(pluralCategory("de-DE", 2) == Other);
    // Brazilian Portuguese and French count zero as singular.
    CHECK(
        pluralCategory("pt-BR", 0) == One && pluralCategory("pt_BR", 1) == One);
    CHECK(pluralCategory("pt-BR", 2) == Other);
    CHECK(pluralCategory("pt-PT", 0) == Other);
    CHECK(pluralCategory("fr", 0) == One && pluralCategory("fr", 2) == Other);
    CHECK(pluralCategory("ja", 1) == Other);
    CHECK(pluralCategory("ru", 1) == One && pluralCategory("ru", 21) == One);
    CHECK(pluralCategory("ru", 3) == Few && pluralCategory("ru", 24) == Few);
    CHECK(pluralCategory("ru", 11) == Many && pluralCategory("ru", 5) == Many);
    CHECK(
        pluralCategory("ru", 12) == Many && pluralCategory("ru", 100) == Many);
    CHECK(pluralCategory("pl", 1) == One && pluralCategory("pl", 22) == Few);
    CHECK(pluralCategory("pl", 21) == Many && pluralCategory("pl", 5) == Many);
    CHECK(pluralCategory("cs", 3) == Few && pluralCategory("cs", 5) == Other);
    CHECK(pluralCategory("ar", 0) == Zero && pluralCategory("ar", 2) == Two);
    CHECK(pluralCategory("ar", 7) == Few && pluralCategory("ar", 11) == Many);
    CHECK(pluralCategory("ar", 100) == Other);
    CHECK(pluralCategory("he", 2) == Two);
    CHECK(pluralCategory("xx", 1) == One && pluralCategory("xx", 2) == Other);
}

void languageFilesAreChecked()
{
    TEST("parse");
    const auto good = parse(R"({
        "Common": { "Back": "Voltar" },
        "Shell": {
            "SlotDeleteQuestion": "Apagar o espaço {slot}?",
            "SlotPuzzlesSolved": { "one": "{count} puzzle resolvido", "other": "{count} puzzles resolvidos" }
        }
    })");
    CHECK(good.ok());
    CHECK(good.catalog.tag == "pt-BR" && good.catalog.name == "Test");
    CHECK(good.catalog.translated == 3);
    CHECK(good.catalog.find(textId(CommonText::Back)) == "Voltar");
    CHECK(good.catalog.find(textId(CommonText::Cancel)).empty());
    CHECK(
        good.catalog.findPlural(
            textId(ShellText::SlotPuzzlesSolved), PluralCategory::One) ==
        "{count} puzzle resolvido");
    CHECK(
        good.catalog.findPlural(
            textId(ShellText::SlotPuzzlesSolved), PluralCategory::Other) ==
        "{count} puzzles resolvidos");
    CHECK(good.catalog
              .findPlural(
                  textId(ShellText::SlotPuzzlesSolved), PluralCategory::Few)
              .empty());

    CHECK(mentions(
        parse(R"({"Common":{"Bcak":"x"}})").problems,
        "Common.Bcak: no such string"));
    CHECK(mentions(parse(R"({"Nowhere":{}})").problems, "no such domain"));
    CHECK(mentions(
        parse(R"({"Common":{"Back":7}})").problems, "must be a string"));
    CHECK(mentions(parse(R"({"Common":[]})").problems, "must be an object"));
    CHECK(mentions(
        parse(R"({"Shell":{"SlotDeleteQuestion":"Apagar {espaco}?"}})")
            .problems,
        "placeholders differ"));
    CHECK(mentions(
        parse(R"({"Shell":{"SlotDeleteQuestion":"Apagar?"}})").problems,
        "placeholders differ"));
    CHECK(mentions(
        parse(R"({"Shell":{"SlotPuzzlesSolved":"{count}"}})").problems,
        "needs an object of plural forms"));
    CHECK(mentions(
        parse(R"({"Shell":{"SlotPuzzlesSolved":{"one":"{count}"}}})").problems,
        "needs an \"other\" form"));
    // Portuguese has no "few"; Russian does.
    const char* few =
        R"({"Shell":{"SlotPuzzlesSolved":{"few":"{count}","other":"{count}"}}})";
    CHECK(mentions(parse(few).problems, "has no \"few\" plural form"));
    CHECK(parse(few, "ru").ok());
    CHECK(mentions(
        parse(
            R"({"Shell":{"SlotPuzzlesSolved":{"some":"{count}","other":"{count}"}}})")
            .problems,
        "plural forms are strings named"));

    CHECK(mentions(parseLanguageCatalog("{nope").problems, "not valid JSON"));
    CHECK(mentions(parseLanguageCatalog("[]").problems, "must be an object"));
    CHECK(mentions(
        parseLanguageCatalog(
            R"({"format":2,"language":"x","name":"y","strings":{}})")
            .problems,
        "\"format\" must be 1"));
    CHECK(mentions(
        parseLanguageCatalog(R"({"format":1,"name":"y","strings":{}})")
            .problems,
        "\"language\" must be"));
    CHECK(mentions(
        parseLanguageCatalog(R"({"format":1,"language":"x","name":"y"})")
            .problems,
        "\"strings\" must be"));
    CHECK(mentions(
        parseLanguageCatalog(
            R"({"format":1,"language":"x","name":"y","strings":{},"extra":1})")
            .problems,
        "unknown property \"extra\""));
    CHECK(
        parseLanguageCatalog(
            R"({"format":1,"language":"x","name":"y","comment":"draft","strings":{}})")
            .ok());
    CHECK(mentions(
        loadLanguageCatalog("no/such/file.json").problems,
        "could not be opened"));

    // Campaign prose is keyed by the text as authored.
    const auto prose = parseLanguageCatalog(R"json({
        "format": 1, "language": "pt-BR", "name": "Test", "strings": {},
        "campaign": {
            "Push the rock.": "Empurre a pedra.",
            "Move with <!Move Up!>": "Mova-se com <!Move Up!>",
            "Untranslated": ""
        }
    })json");
    CHECK(prose.ok());
    CHECK(prose.catalog.campaign.size() == 2);
    CHECK(prose.catalog.findCampaign("Push the rock.") == "Empurre a pedra.");
    CHECK(prose.catalog.findCampaign("Untranslated").empty());
    CHECK(prose.catalog.findCampaign("Push the rock").empty());
    CHECK(prose.catalog.translated == 0);
    CHECK(mentions(
        parseLanguageCatalog(
            R"json({"format":1,"language":"x","name":"y","strings":{},
                "campaign":{"Move with <!Move Up!>":"Mova-se"}})json")
            .problems,
        "placeholders differ"));
    CHECK(mentions(
        parseLanguageCatalog(
            R"json({"format":1,"language":"x","name":"y","strings":{},"campaign":[]})json")
            .problems,
        "\"campaign\" must be"));
    CHECK(mentions(
        parseLanguageCatalog(
            R"json({"format":1,"language":"x","name":"y","strings":{},"campaign":{"A":1}})json")
            .problems,
        "must be text"));
}

void sourceTemplateRoundTrips()
{
    TEST("template");
    const auto english = parseLanguageCatalog(sourceLanguageTemplate());
    CHECK(english.ok());
    CHECK(english.catalog.tag == "en");
    CHECK(english.catalog.translated == sourceTextCount());
    for (std::size_t i = 0; i < textDomainCount; ++i) {
        const auto domain = static_cast<TextDomain>(i);
        const auto rows = sourceTexts(domain);
        for (std::size_t row = 0; row < rows.size(); ++row) {
            const TextId id { domain, static_cast<std::uint16_t>(row) };
            CHECK(english.catalog.find(id) == rows[row].english);
            if (rows[row].plural()) {
                CHECK(
                    english.catalog.findPlural(id, PluralCategory::One) ==
                    rows[row].englishOne);
            }
        }
    }
}

void activeLanguageDrivesLookup()
{
    TEST("active");
    auto portuguese = parse(R"({
        "Common": { "Back": "Voltar" },
        "Shell": {
            "SlotDeleteQuestion": "Apagar o espaço {slot}?",
            "SlotPuzzlesSolved": { "one": "{count} puzzle resolvido", "other": "{count} puzzles resolvidos" }
        }
    })");
    CHECK(portuguese.ok());
    std::vector<LanguageCatalog> installed;
    portuguese.catalog.campaign.push_back(
        { "Push the rock.", "Empurre a pedra." });
    installed.push_back(std::move(portuguese.catalog));
    installed.push_back(pseudoLanguageCatalog());
    localization::installLanguages(std::move(installed));

    const auto available = localization::availableLanguages();
    CHECK(available.size() == 3);
    CHECK(localization::languageCount() == 3);
    for (std::size_t i = 0; i < available.size(); ++i) {
        CHECK(localization::languageAt(i).tag == available[i].tag);
        CHECK(localization::languageAt(i).name == available[i].name);
    }
    CHECK(localization::languageAt(3).tag.empty());
    CHECK(
        available[0].tag == "en" &&
        available[0].translated == sourceTextCount());
    CHECK(available[1].tag == "pt-BR" && available[1].translated == 3);
    CHECK(available[2].tag == pseudoLanguageTag);

    const std::string_view englishBack = tr(CommonText::Back);
    CHECK(localization::campaignText("Push the rock.") == "Push the rock.");
    {
        const localization::ScopedLanguage language("pt-br");
        CHECK(localization::activeLanguage() == "pt-BR");
        CHECK(tr(CommonText::Back) == "Voltar");
        CHECK(
            localization::campaignText("Push the rock.") == "Empurre a pedra.");
        CHECK(localization::campaignText("Pull the rock.") == "Pull the rock.");
        // Untranslated strings read in English.
        CHECK(tr(CommonText::Cancel) == "Cancel");
        CHECK(
            trf(ShellText::SlotDeleteQuestion, { { "slot", 2 } }) ==
            "Apagar o espaço 2?");
        CHECK(trn(ShellText::SlotPuzzlesSolved, 0) == "0 puzzle resolvido");
        CHECK(trn(ShellText::SlotPuzzlesSolved, 5) == "5 puzzles resolvidos");
        const Text label = CommonText::Back;
        CHECK(label == "Voltar");
        // Text read earlier is still there.
        CHECK(englishBack == "Back");
    }
    CHECK(localization::activeLanguage() == "en");
    CHECK(tr(CommonText::Back) == "Back");

    CHECK(!localization::setActiveLanguage("xx"));
    CHECK(localization::activeLanguage() == "en");
    CHECK(localization::setActiveLanguage(""));
    CHECK(localization::setActiveLanguage("en"));

    {
        const localization::ScopedLanguage pseudo(pseudoLanguageTag);
        const std::string_view back = tr(CommonText::Back);
        CHECK(back.starts_with('[') && back.ends_with(']') && back != "[Back]");
        // Placeholders survive, so formatting still works.
        const std::string question =
            trf(ShellText::SlotDeleteQuestion, { { "slot", 4 } });
        CHECK(question.find('4') != std::string::npos);
        CHECK(question.find("{slot}") == std::string::npos);
        CHECK(
            trn(ShellText::SlotPuzzlesSolved, 1).find('1') !=
            std::string::npos);
    }

    // Installing again keeps the active language when it is still offered,
    // and what was read from the earlier tables stays valid.
    CHECK(localization::setActiveLanguage("pt-BR"));
    const std::string_view before = tr(CommonText::Back);
    auto again = parse(R"({"Common":{"Back":"Retornar"}})");
    std::vector<LanguageCatalog> reinstalled;
    reinstalled.push_back(std::move(again.catalog));
    localization::installLanguages(std::move(reinstalled));
    CHECK(localization::activeLanguage() == "pt-BR");
    CHECK(tr(CommonText::Back) == "Retornar");
    CHECK(before == "Voltar");
    localization::installLanguages({});
    CHECK(localization::activeLanguage() == "en");
}

void languagesResolveFromSettingsAndSystem()
{
    TEST("resolve");
    auto portuguese = parse("{}");
    std::vector<LanguageCatalog> installed;
    installed.push_back(std::move(portuguese.catalog));
    localization::installLanguages(std::move(installed));

    const std::vector<std::string> none;
    const std::vector<std::string> brazil { "pt_BR.UTF-8", "en_US" };
    const std::vector<std::string> portugal { "pt-PT", "en" };
    const std::vector<std::string> german { "de-DE", "fr" };
    const std::vector<std::string> germanThenPortuguese { "de", "pt" };

    CHECK(localization::resolveLanguage("", none) == "en");
    CHECK(localization::resolveLanguage("", brazil) == "pt-BR");
    // Another country's Portuguese is closer than English.
    CHECK(localization::resolveLanguage("", portugal) == "pt-BR");
    CHECK(localization::resolveLanguage("", german) == "en");
    CHECK(localization::resolveLanguage("", germanThenPortuguese) == "pt-BR");
    // A saved choice wins over the system, and a choice that is no longer
    // offered falls back to the system.
    CHECK(localization::resolveLanguage("en", brazil) == "en");
    CHECK(localization::resolveLanguage("PT-br", german) == "pt-BR");
    CHECK(localization::resolveLanguage("ja", brazil) == "pt-BR");
    CHECK(localization::resolveLanguage("ja", german) == "en");
    localization::installLanguages({});
}

// Every language the package ships: the file exists, states its own tag,
// and has nothing the registry does not, with matching placeholders.
void shippedLanguagesAreValid()
{
    TEST("shipped");
    const std::filesystem::path assets = SOKOBAN_TEST_ASSET_DIR;
    // A campaign translation is keyed by the authored text, so rewording a
    // lectern orphans its translation. The shipped campaign stores that text
    // as a JSON string, which is how it is looked for here.
    std::string shippedCampaign;
    const std::filesystem::path campaign = assets.parent_path() / "campaign";
    if (std::filesystem::is_directory(campaign)) {
        for (const auto& entry :
             std::filesystem::recursive_directory_iterator(campaign)) {
            if (!entry.is_regular_file()) continue;
            std::ifstream input(entry.path(), std::ios::binary);
            shippedCampaign.append(std::istreambuf_iterator<char>(input), {});
            shippedCampaign += '\n';
        }
    }
    CHECK(!shippedCampaign.empty());
    for (const std::string_view tag : config::shippedLanguages) {
        const auto file = languageFilePath(assets, tag);
        const auto result = loadLanguageCatalog(file);
        for (const std::string& problem : result.problems) {
            ++failures;
            std::cerr << "FAIL [shipped] " << file.string() << ": " << problem
                      << '\n';
        }
        CHECK(result.catalog.tag == tag);
        CHECK(!result.catalog.name.empty());
        for (const auto& prose : result.catalog.campaign) {
            if (shippedCampaign.find(jsonQuoted(prose.authored)) !=
                std::string::npos) {
                ++checks;
                continue;
            }
            ++failures;
            std::cerr << "FAIL [shipped] " << file.string()
                      << ": no shipped lectern says \"" << prose.authored
                      << "\"\n";
        }
        std::cout << "language " << tag << ": " << result.catalog.translated
                  << " of " << sourceTextCount() << " strings translated\n";
    }
    CHECK(
        loadShippedLanguages(assets).size() == config::shippedLanguages.size());
}

} // namespace

int main()
{
    registryIsWellFormed();
    englishIsBuiltIn();
    formattingFillsNamedPlaceholders();
    pluralRulesFollowCldr();
    languageFilesAreChecked();
    sourceTemplateRoundTrips();
    activeLanguageDrivesLookup();
    languagesResolveFromSettingsAndSystem();
    shippedLanguagesAreValid();
    return failures == 0 ? 0 : 1;
}
