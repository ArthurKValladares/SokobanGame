#include "engine/PuzzleCatalog.hpp"
#include "engine/PathText.hpp"

#include <array>
#include <nlohmann/json.hpp>

#include <charconv>
#include <cstddef>
#include <fstream>
#include <algorithm>
#include <limits>
#include <map>
#include <stdexcept>
#include <system_error>

namespace sokoban {
namespace {

std::optional<int> numberedNameIndex(
    std::string_view value,
    std::string_view prefix,
    std::string_view suffix = {}) noexcept
{
    if (!value.starts_with(prefix) || !value.ends_with(suffix) ||
        value.size() <= prefix.size() + suffix.size()) {
        return std::nullopt;
    }

    const char* begin = value.data() + prefix.size();
    const char* end = value.data() + value.size() - suffix.size();
    int number = 0;
    const auto parsed = std::from_chars(begin, end, number);
    if (parsed.ec != std::errc {} || parsed.ptr != end || number < 0) {
        return std::nullopt;
    }
    return number;
}

nlohmann::json readMetadata(const std::filesystem::path& path)
{
    std::ifstream file(path);
    if (!file) throw std::runtime_error("Cannot open puzzle metadata " + pathText(path));
    auto object = nlohmann::json::parse(file);
    if (!object.is_object() || object.value("format", 0) != 1)
        throw std::runtime_error("Invalid puzzle metadata " + pathText(path));
    return object;
}

std::optional<PuzzleId> readSoundtrack(const nlohmann::json& metadata)
{
    const auto track = metadata.find("soundtrack");
    if (track == metadata.end() || track->is_null()) return std::nullopt;
    if (!track->is_number_integer() || *track < 0 || *track > std::numeric_limits<int>::max())
        throw std::runtime_error("Invalid puzzle soundtrack ID");
    return PuzzleId{track->get<int>()};
}

void readLegacyDirectory(PuzzleCatalog& result, const std::filesystem::path& dir, int level, bool strict)
{
    const auto metadataPath = dir / "metadata.json";
    const auto metadata = std::filesystem::exists(metadataPath)
        ? readMetadata(metadataPath) : nlohmann::json::object();
    const auto names = metadata.value("screens", std::vector<std::string>{});
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.path() == metadataPath) continue;
        const auto filename = pathText(entry.path().filename());
        const auto screen = numberedNameIndex(filename, "screen", ".scr");
        if (!screen || !entry.is_regular_file()) {
            if (strict) throw std::runtime_error("Unexpected puzzle file " + pathText(entry.path()));
            continue;
        }
        if (filename != "screen" + std::to_string(*screen) + ".scr")
            throw std::runtime_error("Noncanonical legacy puzzle filename " + pathText(entry.path()));
        const auto index = static_cast<std::size_t>(*screen);
        const auto name = index < names.size() && !names[index].empty()
            ? names[index] : metadata.value("name", std::string {});
        result.puzzles.push_back({legacyPuzzleId(level, *screen), entry.path(), name});
    }
}

} // namespace

std::optional<PuzzleId> tryLegacyPuzzleId(int level, int screen) noexcept
{
    if (level < 0 || screen < 0) return std::nullopt;
    const auto sum = static_cast<uint64_t>(level) + static_cast<uint64_t>(screen);
    const auto id = sum * (sum + 1) / 2 + static_cast<uint64_t>(screen);
    if (id > static_cast<uint64_t>(std::numeric_limits<int>::max()))
        return std::nullopt;
    return PuzzleId { static_cast<int>(id) };
}

PuzzleId legacyPuzzleId(int level, int screen)
{
    const auto id = tryLegacyPuzzleId(level, screen);
    if (!id) throw std::runtime_error("Invalid legacy puzzle address");
    return *id;
}

std::pair<int, int> legacyPuzzleAddress(PuzzleId id)
{
    if (id.value < 0) throw std::runtime_error("Negative puzzle ID");
    int64_t low = 0;
    int64_t high = 65536;
    while (high - low > 1) {
        const auto mid = (low + high) / 2;
        if (mid * (mid + 1) / 2 <= id.value) low = mid;
        else high = mid;
    }
    const auto screen = id.value - low * (low + 1) / 2;
    return {static_cast<int>(low - screen), static_cast<int>(screen)};
}

bool hasLegacyPuzzleFiles(const std::filesystem::path& root)
{
    if (!std::filesystem::is_directory(root)) return false;
    for (const auto& entry : std::filesystem::directory_iterator(root))
        if (entry.is_directory() && numberedNameIndex(pathText(entry.path().filename()), "level")) return true;
    return false;
}

std::filesystem::path puzzleFilePath(const std::filesystem::path& root, PuzzleId id)
{
    return root / "puzzles" / ("puzzle" + std::to_string(id.value) + ".scr");
}

std::optional<PuzzleId> puzzleIdFromPath(const std::filesystem::path& path)
{
    // The editor asks for its document's ID every frame, so the last two names
    // are read where they are instead of as paths of their own. A name that is
    // not ASCII or is longer than any of ours is none of ours.
    struct Name {
        std::array<char, 40> text {};
        std::size_t size = 0;

        [[nodiscard]] std::string_view view() const { return { text.data(), size }; }
    };
    std::basic_string_view<std::filesystem::path::value_type> rest = path.native();
    const auto separator = [](auto c) {
        return c == '/' || c == std::filesystem::path::preferred_separator;
    };
    const auto takeLast = [&] {
        std::size_t begin = rest.size();
        while (begin > 0 && !separator(rest[begin - 1])) --begin;
        Name name;
        if (rest.size() - begin <= name.text.size()) {
            for (const auto c : rest.substr(begin)) {
                name.text[name.size++] = c > 0 && c < 128 ? static_cast<char>(c) : '?';
            }
        }
        while (begin > 0 && separator(rest[begin - 1])) --begin;
        rest = rest.substr(0, begin);
        return name;
    };
    const Name file = takeLast();
    const Name folder = takeLast();
    if (folder.view() != "puzzles") {
        const auto l = numberedNameIndex(folder.view(), "level");
        const auto s = numberedNameIndex(file.view(), "screen", ".scr");
        return l && s ? std::optional {legacyPuzzleId(*l, *s)} : std::nullopt;
    }
    constexpr std::string_view prefix = "puzzle";
    const auto id = numberedNameIndex(file.view(), prefix, ".scr");
    if (!id) return std::nullopt;
    // Only the name puzzleFilePath gives: no sign and no leading zeros.
    const std::string_view digits = file.view().substr(prefix.size());
    if (digits[0] == '-' || (digits[0] == '0' && digits[1] != '.')) return std::nullopt;
    return PuzzleId {*id};
}

std::filesystem::path puzzleMetadataPath(std::filesystem::path puzzleFile)
{
    return puzzleFile.replace_extension(".json");
}

void writePuzzleMetadata(const std::filesystem::path& puzzleFile, std::string_view name,
    std::optional<PuzzleId> soundtrack)
{
    if (soundtrack && soundtrack->value < 0) throw std::invalid_argument("Invalid puzzle soundtrack ID");
    const auto path = puzzleMetadataPath(puzzleFile);
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::trunc);
    nlohmann::ordered_json metadata { {"format", 1}, {"name", name} };
    if (soundtrack) metadata["soundtrack"] = soundtrack->value;
    file << metadata.dump(2) << '\n';
    file.close();
    if (!file) throw std::runtime_error("Cannot write puzzle metadata " + pathText(path));
}

void writePuzzleName(const std::filesystem::path& puzzleFile, std::string_view name)
{
    const auto metadata = puzzleMetadataPath(puzzleFile);
    const auto soundtrack = std::filesystem::is_regular_file(metadata)
        ? readSoundtrack(readMetadata(metadata)) : std::nullopt;
    writePuzzleMetadata(puzzleFile, name, soundtrack);
}

std::vector<PuzzleId> PuzzleCatalog::ids() const
{
    std::vector<PuzzleId> result;
    result.reserve(puzzles.size());
    for (const auto& puzzle : puzzles) result.push_back(puzzle.id);
    return result;
}

const PuzzleCatalog::Entry* PuzzleCatalog::find(PuzzleId id) const noexcept
{
    const auto it = std::ranges::lower_bound(puzzles, id, {}, &Entry::id);
    return it != puzzles.end() && it->id == id ? &*it : nullptr;
}

PuzzleCatalog loadPuzzleCatalog(const std::filesystem::path& root, PuzzleCatalogEntries entries)
{
    const bool strict = entries == PuzzleCatalogEntries::RejectUnrelated;
    PuzzleCatalog catalog;
    for (const auto& item : std::filesystem::directory_iterator(root)) {
        if (!item.is_directory()) continue;
        const auto& path = item.path();
        const auto name = pathText(path.filename());
        if (name == "Deleted" || name == "overworld") continue;
        if (const auto legacy = numberedNameIndex(name, "level")) {
            if (name != "level" + std::to_string(*legacy))
                throw std::runtime_error("Noncanonical legacy directory " + pathText(path));
            readLegacyDirectory(catalog, path, *legacy, strict);
            continue;
        }
        if (name != "puzzles") {
            if (strict) throw std::runtime_error("Unexpected campaign directory " + pathText(path));
            continue;
        }
        for (const auto& entry : std::filesystem::directory_iterator(path)) {
            auto file = entry.path();
            if (file.extension() == ".json") {
                file.replace_extension(".scr");
                if (puzzleIdFromPath(file) && std::filesystem::is_regular_file(file)) continue;
            }
            const auto id = puzzleIdFromPath(entry.path());
            if (!entry.is_regular_file() || !id) {
                if (strict || entry.path().extension() == ".scr")
                    throw std::runtime_error("Invalid puzzle file " + pathText(entry.path()));
                continue;
            }
            const auto meta = puzzleMetadataPath(file);
            auto metadata = std::filesystem::exists(meta) ? readMetadata(meta) : nlohmann::json::object();
            catalog.puzzles.push_back({ *id, file, metadata.value("name", std::string{}), readSoundtrack(metadata) });
        }
    }
    std::ranges::sort(catalog.puzzles, {}, &PuzzleCatalog::Entry::id);
    if (std::ranges::adjacent_find(catalog.puzzles, {}, &PuzzleCatalog::Entry::id) != catalog.puzzles.end())
        throw std::runtime_error("Duplicate puzzle ID in " + pathText(root));
    return catalog;
}

} // namespace sokoban
