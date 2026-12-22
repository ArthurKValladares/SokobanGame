#include "engine/MakerDraftStore.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/FileLock.hpp"
#include "engine/GameplayRoute.hpp"
#include "engine/MakerDraftCodec.hpp"
#include "engine/PathText.hpp"
#include "engine/PuzzleImportKey.hpp"
#include "engine/text/MakerText.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <random>
#include <tuple>
#include <utility>

namespace sokoban {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view prefix = "draft-";
constexpr std::string_view draftSuffix = ".draft";
constexpr std::string_view overworldSuffix = ".world";
constexpr std::string_view oldPrefix = "level-";
constexpr std::string_view oldSuffix = ".level";
constexpr std::string_view puzzlePrefix = "puzzle-";
constexpr std::string_view puzzleSuffix = ".puzzle";
constexpr std::string_view legacyIdPrefix = "legacy-";
constexpr std::string_view hexDigits = "0123456789abcdef";
constexpr std::size_t maxImportKeyBytes = 256;

std::string_view nameError(std::string_view name)
{
    if (name.empty() || name.find_first_not_of(' ') == std::string_view::npos) {
        return tr(MakerText::EnterADraftName);
    }
    if (name.size() > MakerDraftStore::maxNameBytes) {
        return tr(MakerText::TheDraftNameIsTooLong);
    }
    if (name.front() == ' ' || name.back() == ' ') {
        return tr(MakerText::RemoveSpacesFromTheBeginningAnd);
    }
    if (name == "." || name == ".." ||
        name.find_first_of("/\\") != std::string_view::npos ||
        std::ranges::any_of(name, [](unsigned char byte) {
            return byte < 32 || byte == 127;
        })) {
        return tr(MakerText::TheDraftNameContainsAnUnsupported);
    }
    try {
        // The JSON encoder checks that every input byte is valid UTF-8.
        (void)nlohmann::json(std::string(name)).dump();
    } catch (const nlohmann::json::type_error&) {
        return tr(MakerText::TheDraftNameMustBeValid);
    }
    return {};
}

std::string hexName(std::string_view name)
{
    if (const auto error = nameError(name); !error.empty()) {
        throw std::runtime_error(std::string(error));
    }
    // Encode bytes so each name is one portable path component. Filesystem
    // case folding and Windows device names cannot alias another draft.
    std::string hex;
    hex.reserve(name.size() * 2);
    for (unsigned char byte : name) {
        hex += hexDigits[byte >> 4];
        hex += hexDigits[byte & 15];
    }
    return hex;
}

std::string draftFilename(std::string_view name, std::string_view suffix)
{
    auto filename = std::string(prefix) + hexName(name);
    filename += suffix;
    return filename;
}

std::optional<std::string> nameFromHex(std::string_view hex)
{
    if (hex.size() > MakerDraftStore::maxNameBytes * 2 || hex.size() % 2 != 0) {
        return std::nullopt;
    }
    std::string name;
    name.reserve(hex.size() / 2);
    for (std::size_t offset = 0; offset < hex.size(); offset += 2) {
        const auto high = hexDigits.find(hex[offset]);
        const auto low = hexDigits.find(hex[offset + 1]);
        if (high == std::string_view::npos || low == std::string_view::npos) {
            return std::nullopt;
        }
        name += static_cast<char>(high * 16 + low);
    }
    return nameError(name).empty() ? std::optional(std::move(name))
                                   : std::nullopt;
}

std::optional<std::string> draftName(
    std::string_view filename,
    std::string_view suffix)
{
    if (!filename.starts_with(prefix) || !filename.ends_with(suffix))
        return std::nullopt;
    filename.remove_prefix(prefix.size());
    filename.remove_suffix(suffix.size());
    return nameFromHex(filename);
}

std::string legacyId(std::string_view name)
{
    return std::string(legacyIdPrefix) + hexName(name);
}

std::optional<std::string> legacyName(std::string_view id)
{
    if (!id.starts_with(legacyIdPrefix)) return std::nullopt;
    return nameFromHex(id.substr(legacyIdPrefix.size()));
}

bool validPuzzleId(std::string_view id)
{
    constexpr std::size_t idLength = 32;
    if (id.starts_with(legacyIdPrefix)) return legacyName(id).has_value();
    return id.size() == idLength && std::ranges::all_of(id, [](char character) {
               return hexDigits.find(character) != std::string_view::npos;
           });
}

fs::path stablePuzzlePath(const fs::path& root, std::string_view id)
{
    const auto legacy = root / (std::string(oldPrefix) + std::string(id) + std::string(oldSuffix));
    if (fs::exists(fs::symlink_status(legacy))) return legacy;
    auto filename = std::string(puzzlePrefix);
    filename += id;
    filename += puzzleSuffix;
    return root / filename;
}

std::string newPuzzleId(const fs::path& root)
{
    std::random_device random;
    std::uniform_int_distribution<unsigned> byte(0, 255);
    std::string id(32, '0');
    do {
        for (std::size_t position = 0; position < id.size(); position += 2) {
            const auto value = byte(random);
            id[position] = hexDigits[value >> 4];
            id[position + 1] = hexDigits[value & 15];
        }
    } while (fs::exists(fs::symlink_status(stablePuzzlePath(root, id))));
    return id;
}

// Give the same shipped screen the same ID on a fresh installation. The full
// source key in the header distinguishes imports even if two hashes collide.
std::string importedPuzzleId(std::string_view sourceKey)
{
    uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : sourceKey) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    std::string id(32, '0');
    for (std::size_t digit = id.size(); digit > 16; --digit) {
        id[digit - 1] = hexDigits[hash & 15];
        hash >>= 4;
    }
    return id;
}

bool regularFileExists(const fs::path& path)
{
    const auto status = fs::symlink_status(path);
    if (!fs::exists(status)) {
        return false;
    }
    if (!fs::is_regular_file(status)) {
        throw std::runtime_error(
            std::string(tr(MakerText::TheDraftPathIsOccupiedBy)));
    }
    return true;
}

std::vector<std::string> listDraftNames(
    const fs::path& root,
    std::string_view suffix)
{
    std::vector<std::string> names;
    if (!fs::exists(root)) {
        return names;
    }
    for (const auto& entry : fs::directory_iterator(root)) {
        std::error_code statusError;
        if (!fs::is_regular_file(entry.symlink_status(statusError))) {
            continue;
        }
        if (auto name = draftName(pathText(entry.path().filename()), suffix)) {
            names.push_back(std::move(*name));
        }
    }
    std::ranges::sort(names);
    return names;
}

std::optional<fs::path> puzzlePathForId(
    const fs::path& root,
    std::string_view id)
{
    if (!validPuzzleId(id)) return std::nullopt;
    auto path = stablePuzzlePath(root, id);
    std::error_code error;
    const auto status = fs::symlink_status(path, error);
    if (!error && fs::is_regular_file(status)) return path;
    if (status.type() != fs::file_type::not_found) return std::nullopt;

    if (const auto oldName = legacyName(id)) {
        path = root / draftFilename(*oldName, draftSuffix);
        if (fs::is_regular_file(fs::symlink_status(path, error)) && !error)
            return path;
    }
    return std::nullopt;
}

std::optional<PuzzleId> legacyDefaultSoundtrack(std::string_view key)
{
    if (!key.starts_with("default/")) return std::nullopt;
    const auto canonical = canonicalPuzzleImportKey(key);
    constexpr std::string_view defaultKeyPrefix = "default/puzzle/";
    if (!canonical.starts_with(defaultKeyPrefix)) return std::nullopt;
    int id = -1;
    const auto* end = canonical.data() + canonical.size();
    const auto parsed = std::from_chars(canonical.data() + defaultKeyPrefix.size(), end, id);
    if (parsed.ec != std::errc{} || parsed.ptr != end || id < 0) return std::nullopt;
    return PuzzleId{id};
}

struct StablePuzzleHeader {
    MakerDraftStore::SavedPuzzle puzzle;
    bool deleted = false;
    bool archived = false;
};

std::optional<StablePuzzleHeader> readStablePuzzle(
    std::istream& stream,
    std::string_view id)
{
    // Metadata occupies a fixed-size first line. Catalog operations do not
    // need to read or parse the board, even for large drafts.
    std::array<char, MakerDraftStore::maxNameBytes * 4 + maxImportKeyBytes * 2 + 192> line {};
    if (!stream.getline(line.data(), static_cast<std::streamsize>(line.size())))
        return std::nullopt;
    const auto header = nlohmann::json::parse(line.data(), nullptr, false);
    if (!header.is_object() || !header.contains("format") ||
        !header.at("format").is_number_integer() || header.at("format") != 1 ||
        !header.contains("name") || !header.at("name").is_string()) {
        return std::nullopt;
    }
    auto name = header.at("name").get<std::string>();
    if (!nameError(name).empty()) return std::nullopt;
    auto alias = legacyName(id);
    if (!alias && header.contains("legacyName")) {
        if (!header.at("legacyName").is_string()) return std::nullopt;
        alias = header.at("legacyName").get<std::string>();
        if (!nameError(*alias).empty()) return std::nullopt;
    }
    if (header.contains("deleted") && !header.at("deleted").is_boolean())
        return std::nullopt;
    if (header.contains("archived") && !header.at("archived").is_boolean())
        return std::nullopt;
    if (header.contains("defaultPuzzle") && !header.at("defaultPuzzle").is_boolean())
        return std::nullopt;
    if (header.contains("importKey") && !header.at("importKey").is_string())
        return std::nullopt;
    if (header.contains("importBoard") && !header.at("importBoard").is_string())
        return std::nullopt;
    const auto key = header.value("importKey", std::string {});
    std::optional<PuzzleId> soundtrack;
    if (const auto track = header.find("soundtrack"); track != header.end()) {
        if (!track->is_null()) {
            if (!track->is_number_integer() || *track < 0 || *track > std::numeric_limits<int>::max()) return std::nullopt;
            soundtrack = PuzzleId{track->get<int>()};
        }
    } else {
        soundtrack = legacyDefaultSoundtrack(key);
    }
    return StablePuzzleHeader {
        { std::string(id), std::move(name), std::move(alias),
          header.value("defaultPuzzle", false), key, soundtrack,
          header.value("importBoard", std::string {}) },
        header.value("deleted", false),
        header.value("archived", false),
    };
}

std::optional<StablePuzzleHeader> readStablePuzzle(
    const fs::path& path,
    std::string_view id)
{
    std::ifstream input(path, std::ios::binary);
    return readStablePuzzle(input, id);
}

std::vector<StablePuzzleHeader> stablePuzzleRecords(const fs::path& root)
{
    std::vector<StablePuzzleHeader> records;
    if (!fs::exists(root)) return records;
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto filename = pathText(entry.path().filename());
        std::string_view id(filename);
        if (id.starts_with(puzzlePrefix) && id.ends_with(puzzleSuffix)) {
            id.remove_prefix(puzzlePrefix.size());
            id.remove_suffix(puzzleSuffix.size());
        } else if (id.starts_with(oldPrefix) && id.ends_with(oldSuffix)) {
            id.remove_prefix(oldPrefix.size());
            id.remove_suffix(oldSuffix.size());
        } else {
            continue;
        }
        std::error_code error;
        if (!validPuzzleId(id) || !fs::is_regular_file(entry.symlink_status(error)) || error) continue;
        if (auto record = readStablePuzzle(entry.path(), id)) records.push_back(std::move(*record));
    }
    return records;
}

std::optional<StablePuzzleHeader> importedRecord(const fs::path& root, std::string_view sourceKey)
{
    if (sourceKey.empty()) return std::nullopt;
    const auto id = importedPuzzleId(sourceKey);
    const auto path = stablePuzzlePath(root, id);
    if (fs::is_regular_file(fs::symlink_status(path))) {
        auto record = readStablePuzzle(path, id);
        if (record && record->puzzle.importKey == sourceKey) return record;
    }
    // Older campaign workspaces normally preserve their pre-existing puzzle IDs.
    const auto canonical = canonicalPuzzleImportKey(sourceKey);
    for (auto& record : stablePuzzleRecords(root)) {
        if (record.puzzle.importKey == sourceKey || canonicalPuzzleImportKey(record.puzzle.importKey) == canonical)
            return std::move(record);
    }
    return std::nullopt;
}

std::string readBinaryFile(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    std::string content { std::istreambuf_iterator<char>(input),
                          std::istreambuf_iterator<char>() };
    if (input.bad())
        throw std::runtime_error("Could not read the saved puzzle.");
    return content;
}

nlohmann::json puzzleHeader(const MakerDraftStore::SavedPuzzle& puzzle)
{
    nlohmann::json header { { "format", 1 }, { "name", puzzle.name } };
    if (puzzle.legacyName && !puzzle.id.starts_with(legacyIdPrefix))
        header["legacyName"] = *puzzle.legacyName;
    if (puzzle.defaultPuzzle) header["defaultPuzzle"] = true;
    if (puzzle.soundtrack) header["soundtrack"] = puzzle.soundtrack->value;
    else if (puzzle.importKey.starts_with("default/")) header["soundtrack"] = nullptr;
    if (!puzzle.importKey.empty()) header["importKey"] = puzzle.importKey;
    if (!puzzle.importBoard.empty()) header["importBoard"] = puzzle.importBoard;
    return header;
}

std::string importedBoardFingerprint(const Puzzle::Definition& definition)
{
    std::string text;
    for (const auto& line : Puzzle::serializeDefinition(definition)) {
        text += line;
        text += '\n';
    }
    return gameplayRouteTextFingerprint(text);
}

void writeSavedPuzzle(
    const fs::path& root,
    const MakerDraftStore::SavedPuzzle& puzzle,
    const Puzzle::Definition& definition)
{
    const auto path = stablePuzzlePath(root, puzzle.id);
    (void)regularFileExists(path);
    makerDraftCodec::validateDraftGrid(definition);
    auto content = puzzleHeader(puzzle).dump();
    content += '\n';
    for (const auto& line : Puzzle::serializeDefinition(definition)) {
        content += line;
        content += '\n';
    }
    atomicFile::write(path, content);
}

void writePuzzleHeader(const fs::path& output, const fs::path& original, const nlohmann::json& header)
{
    const auto bytes = readBinaryFile(original);
    const auto board = original.extension() == draftSuffix ? 0 : bytes.find('\n');
    if (board == std::string::npos || bytes.empty() ||
        (original.extension() != draftSuffix && board + 1 == bytes.size()))
        throw std::runtime_error("The saved puzzle board is missing.");
    auto content = header.dump();
    if (original.extension() == draftSuffix) content += '\n';
    content.append(bytes, board);
    atomicFile::write(output, content);
}

std::string availablePuzzleName(std::string_view name,
    const std::vector<MakerDraftStore::SavedPuzzle>& puzzles)
{
    std::string displayName(name);
    for (unsigned number = 2; std::ranges::find(puzzles, displayName, &MakerDraftStore::SavedPuzzle::name) != puzzles.end(); ++number) {
        const auto suffix = " (" + std::to_string(number) + ")";
        auto length = std::min(name.size(), MakerDraftStore::maxNameBytes - suffix.size());
        while (length < name.size() && (static_cast<unsigned char>(name[length]) & 0xc0) == 0x80) --length;
        displayName = std::string(name.substr(0, length)) + suffix;
    }
    return displayName;
}

StablePuzzleHeader retiredRecord(const fs::path& root, std::string_view id)
{
    const auto path = puzzlePathForId(root, id);
    if (path && path->extension() != draftSuffix) {
        if (auto record = readStablePuzzle(*path, id); record && record->deleted)
            return std::move(*record);
    }
    throw std::runtime_error("This puzzle is no longer in the archive.");
}

} // namespace

MakerDraftStore::MakerDraftStore(std::filesystem::path root)
    : MakerDraftStore(root, root)
{}

MakerDraftStore::MakerDraftStore(std::filesystem::path puzzleRoot, std::filesystem::path overworldRoot)
    : root_(std::move(puzzleRoot)), overworldRoot_(std::move(overworldRoot))
{
    if (root_.empty() || overworldRoot_.empty()) {
        throw std::invalid_argument("The Maker drafts directory is missing.");
    }
}

std::vector<std::string> MakerDraftStore::list() const
{
    std::vector<std::string> names;
    for (auto& puzzle : listPuzzles())
        names.push_back(std::move(puzzle.name));
    return names;
}

std::vector<MakerDraftStore::SavedPuzzle> MakerDraftStore::listPuzzles(
    std::vector<std::string>* retiredNames) const
{
    std::vector<SavedPuzzle> puzzles;
    if (retiredNames) retiredNames->clear();
    if (!fs::exists(root_)) return puzzles;
    for (auto& record : stablePuzzleRecords(root_)) {
        if (!record.deleted) {
            puzzles.push_back(std::move(record.puzzle));
        } else if (retiredNames) {
            retiredNames->push_back(std::move(record.puzzle.name));
            if (record.puzzle.legacyName)
                retiredNames->push_back(std::move(*record.puzzle.legacyName));
        }
    }
    for (const auto& name : listDraftNames(root_, draftSuffix)) {
        auto id = legacyId(name);
        const auto stable = stablePuzzlePath(root_, id);
        // Leave older .draft files intact. Once their canonical record exists
        // they are backups, not additional entries in the Maker library.
        if (fs::symlink_status(stable).type() == fs::file_type::not_found) {
            puzzles.push_back({ std::move(id), name, name });
        }
    }
    std::ranges::sort(
        puzzles, [](const SavedPuzzle& first, const SavedPuzzle& second) {
            return std::tie(first.name, first.id) <
                std::tie(second.name, second.id);
        });
    // A manually copied file may duplicate a name. Keep the picker unambiguous.
    const auto duplicates = std::ranges::unique(puzzles, {}, &SavedPuzzle::name);
    puzzles.erase(duplicates.begin(), duplicates.end());
    if (retiredNames) {
        std::ranges::sort(*retiredNames);
        const auto duplicateNames = std::ranges::unique(*retiredNames);
        retiredNames->erase(duplicateNames.begin(), duplicateNames.end());
    }
    return puzzles;
}

std::optional<MakerDraftStore::SavedPuzzle> MakerDraftStore::findPuzzleByName(
    std::string_view name) const
{
    if (!nameError(name).empty()) return std::nullopt;
    auto puzzles = listPuzzles();
    const auto found = std::ranges::find(puzzles, name, &SavedPuzzle::name);
    return found == puzzles.end() ? std::nullopt
                                 : std::optional(std::move(*found));
}

std::optional<MakerDraftStore::SavedPuzzle> MakerDraftStore::findPuzzleById(
    std::string_view id) const
{
    const auto path = puzzlePathForId(root_, id);
    if (!path) return std::nullopt;
    if (path->extension() != draftSuffix) {
        auto record = readStablePuzzle(*path, id);
        if (!record || record->deleted) return std::nullopt;
        return std::move(record->puzzle);
    }
    const auto name = legacyName(id);
    return SavedPuzzle { std::string(id), *name, name };
}

std::optional<MakerDraftStore::SavedPuzzle> MakerDraftStore::resolvePuzzle(
    std::optional<std::string_view> id,
    std::optional<std::string_view> legacy) const
{
    if (id) return findPuzzleById(*id);
    if (!legacy || !nameError(*legacy).empty()) return std::nullopt;
    const auto originalId = legacyId(*legacy);
    if (auto existing = findPuzzleById(originalId)) return existing;
    if (fs::exists(fs::symlink_status(stablePuzzlePath(root_, originalId))))
        return std::nullopt;
    std::vector<std::string> retiredNames;
    auto puzzles = listPuzzles(&retiredNames);
    const auto alias =
        std::ranges::find_if(puzzles, [&](const SavedPuzzle& puzzle) {
            return puzzle.legacyName && *puzzle.legacyName == *legacy;
        });
    if (alias != puzzles.end()) return std::move(*alias);
    if (std::ranges::binary_search(retiredNames, *legacy)) return std::nullopt;
    const auto current = std::ranges::find(puzzles, *legacy, &SavedPuzzle::name);
    return current == puzzles.end() ? std::nullopt
                                   : std::optional(std::move(*current));
}

MakerDraftStore::SavedPuzzle MakerDraftStore::save(
    std::string_view name,
    const Puzzle::Definition& definition,
    bool overwrite) const
{
    const fs::path path = root_ / draftFilename(name, draftSuffix);
    const FileLock lock(root_ / ".writer.lock", "Maker draft writer");
    (void)regularFileExists(path);
    auto existing = findPuzzleByName(name);
    if (existing && !overwrite) throw NameExists {};
    auto puzzle = existing
        ? std::move(*existing)
        : SavedPuzzle { newPuzzleId(root_), std::string(name), {} };
    writeSavedPuzzle(root_, puzzle, definition);
    return puzzle;
}

std::optional<MakerDraftStore::SavedPuzzle> MakerDraftStore::findImportedPuzzle(std::string_view sourceKey) const
{
    auto record = importedRecord(root_, sourceKey);
    if (!record || record->deleted) return std::nullopt;
    return std::move(record->puzzle);
}

bool MakerDraftStore::puzzleRetired(std::string_view id) const
{
    const auto path = puzzlePathForId(root_, id);
    if (!path || path->extension() == draftSuffix) return false;
    const auto record = readStablePuzzle(*path, id);
    return record && record->deleted;
}

bool MakerDraftStore::importRetired(std::string_view sourceKey) const
{
    const auto record = importedRecord(root_, sourceKey);
    return record && record->deleted;
}

std::string MakerDraftStore::expectedImportId(std::string_view sourceKey) const
{
    if (const auto record = importedRecord(root_, sourceKey)) return record->puzzle.id;
    auto id = importedPuzzleId(sourceKey);
    for (unsigned collision = 1; fs::exists(fs::symlink_status(stablePuzzlePath(root_, id))); ++collision)
        id = importedPuzzleId(std::string(sourceKey) + "#" + std::to_string(collision));
    return id;
}

MakerDraftStore::SavedPuzzle MakerDraftStore::importPuzzle(
    std::string_view sourceKey, std::string_view preferredId, std::string_view name,
    const Puzzle::Definition& definition, bool defaultPuzzle, std::optional<PuzzleId> soundtrack,
    const BindPuzzle& bind) const
{
    if (const auto error = nameError(name); !error.empty()) throw std::runtime_error(std::string(error));
    if (sourceKey.empty() || sourceKey.size() > maxImportKeyBytes ||
        std::ranges::any_of(sourceKey, [](unsigned char c) { return c < 32 || c == 127; }))
        throw std::invalid_argument("Invalid puzzle import key.");
    if (soundtrack && soundtrack->value < 0) throw std::invalid_argument("Invalid puzzle soundtrack ID.");
    if (!preferredId.empty() && !validPuzzleId(preferredId))
        throw std::invalid_argument("Invalid puzzle draft ID.");

    const FileLock lock(root_ / ".writer.lock", "Maker draft writer");
    if (auto record = importedRecord(root_, sourceKey)) {
        if (record->deleted) throw std::runtime_error("The imported draft was deleted.");
        if (bind) bind(record->puzzle);
        return std::move(record->puzzle);
    }

    std::vector<std::string> retired;
    const auto puzzles = listPuzzles(&retired);
    auto displayName = availablePuzzleName(name, puzzles);

    auto id = preferredId.empty() ? expectedImportId(sourceKey) : std::string(preferredId);
    const auto alias = legacyName(id);
    // A private, name-derived ID cannot claim a standalone map's older link.
    if (fs::exists(fs::symlink_status(stablePuzzlePath(root_, id))) ||
        (alias && (resolvePuzzle(std::nullopt, *alias) || std::ranges::binary_search(retired, *alias)))) {
        id = newPuzzleId(root_);
    }
    if (!soundtrack && sourceKey.starts_with("default/") && !sourceKey.starts_with("default/puzzle/"))
        soundtrack = legacyDefaultSoundtrack(sourceKey);
    SavedPuzzle result { id, std::move(displayName), legacyName(id), defaultPuzzle, std::string(sourceKey), soundtrack,
        defaultPuzzle ? importedBoardFingerprint(definition) : std::string {} };
    if (bind) bind(result);
    writeSavedPuzzle(root_, result, definition);
    return result;
}

bool MakerDraftStore::refreshImportedPuzzle(std::string_view sourceKey, const Puzzle::Definition& definition) const
{
    const FileLock lock(root_ / ".writer.lock", "Maker draft writer");
    auto record = importedRecord(root_, sourceKey);
    if (!record || record->deleted || !record->puzzle.defaultPuzzle) return false;
    auto& puzzle = record->puzzle;
    const auto shipped = importedBoardFingerprint(definition);
    if (puzzle.importBoard == shipped) return false;
    const auto saved = importedBoardFingerprint(loadById(puzzle.id));
    if (saved == shipped) {
        // A copy from before fingerprints, or one published since.
        puzzle.importBoard = shipped;
        const auto path = puzzlePathForId(root_, puzzle.id);
        if (path) writePuzzleHeader(stablePuzzlePath(root_, puzzle.id), *path, puzzleHeader(puzzle));
        return false;
    }
    // An unmarked copy that differs may hold edits, so it is kept as well.
    if (saved != puzzle.importBoard) return false;
    puzzle.importBoard = shipped;
    writeSavedPuzzle(root_, puzzle, definition);
    return true;
}

MakerDraftStore::SavedPuzzle MakerDraftStore::saveById(
    std::string_view id,
    const Puzzle::Definition& definition) const
{
    const FileLock lock(root_ / ".writer.lock", "Maker draft writer");
    auto puzzle = findPuzzleById(id);
    if (!puzzle) throw std::runtime_error("This draft is no longer available.");
    writeSavedPuzzle(root_, *puzzle, definition);
    return std::move(*puzzle);
}

MakerDraftStore::SavedPuzzle MakerDraftStore::renamePuzzle(
    std::string_view id,
    std::string_view name) const
{
    const fs::path legacyPath = root_ / draftFilename(name, draftSuffix);
    const FileLock lock(root_ / ".writer.lock", "Maker draft writer");
    auto puzzle = findPuzzleById(id);
    if (!puzzle) throw std::runtime_error("This draft is no longer available.");
    if (puzzle->name != name) {
        (void)regularFileExists(legacyPath);
        if (findPuzzleByName(name)) throw NameExists {};
        const auto path = puzzlePathForId(root_, id);
        if (!path)
            throw std::runtime_error("This draft is no longer available.");
        if (!puzzle->legacyName) {
            const auto oldTarget = resolvePuzzle(std::nullopt, puzzle->name);
            if (oldTarget && oldTarget->id == id)
                puzzle->legacyName = puzzle->name;
        }
        puzzle->name = name;
        writePuzzleHeader(stablePuzzlePath(root_, id), *path, puzzleHeader(*puzzle));
    }
    return std::move(*puzzle);
}

void MakerDraftStore::deletePuzzle(std::string_view id) const
{
    const FileLock lock(root_ / ".writer.lock", "Maker draft writer");
    const auto puzzle = findPuzzleById(id);
    if (!puzzle) throw std::runtime_error("This draft is no longer available.");
    if (puzzle->defaultPuzzle)
        throw std::runtime_error("Shipped default puzzles are kept in the puzzle library.");

    const auto path = stablePuzzlePath(root_, id);
    (void)regularFileExists(path);
    auto header = puzzleHeader(*puzzle);
    header["deleted"] = true;
    header["archived"] = true;
    writePuzzleHeader(path, *puzzlePathForId(root_, id), header);
    if (const auto originalName = legacyName(id)) {
        const auto original = root_ / draftFilename(*originalName, draftSuffix);
        std::error_code error;
        if (fs::is_regular_file(fs::symlink_status(original, error)) &&
            !error) {
            fs::remove(original, error);
        }
    }
}

std::vector<MakerDraftStore::SavedPuzzle> MakerDraftStore::archivedPuzzles() const
{
    std::vector<SavedPuzzle> archived;
    for (auto& record : stablePuzzleRecords(root_)) {
        if (record.deleted && record.archived) archived.push_back(std::move(record.puzzle));
    }
    std::ranges::sort(archived, [](const SavedPuzzle& first, const SavedPuzzle& second) {
        return std::tie(first.name, first.id) < std::tie(second.name, second.id);
    });
    return archived;
}

MakerDraftStore::SavedPuzzle MakerDraftStore::restoreArchivedPuzzle(
    std::string_view id, const Puzzle::Definition* sourceFallback, const BindPuzzle& bind) const
{
    const FileLock lock(root_ / ".writer.lock", "Maker draft writer");
    auto record = retiredRecord(root_, id);
    auto& puzzle = record.puzzle;
    const auto name = availablePuzzleName(puzzle.name, listPuzzles());
    if (name != puzzle.name) {
        if (puzzle.legacyName && puzzle.legacyName != puzzle.name)
            throw std::runtime_error("Rename the active puzzle named " + puzzle.name + " before restoring this draft.");
        puzzle.legacyName = puzzle.name;
        puzzle.name = name;
    }
    if (!record.archived && !sourceFallback) throw std::runtime_error("This puzzle has no archived board.");
    if (bind) bind(puzzle);
    if (record.archived) {
        const auto path = stablePuzzlePath(root_, id);
        writePuzzleHeader(path, path, puzzleHeader(puzzle));
    } else {
        writeSavedPuzzle(root_, puzzle, *sourceFallback);
    }
    return std::move(puzzle);
}

void MakerDraftStore::purgeArchivedPuzzle(std::string_view id) const
{
    const FileLock lock(root_ / ".writer.lock", "Maker draft writer");
    const auto record = retiredRecord(root_, id);
    if (!record.archived) throw std::runtime_error("This puzzle has no archived board.");
    auto header = puzzleHeader(record.puzzle);
    header["deleted"] = true;
    atomicFile::write(stablePuzzlePath(root_, id), header.dump() + '\n');
}

Puzzle::Definition MakerDraftStore::load(std::string_view name) const
{
    const auto puzzle = findPuzzleByName(name);
    if (!puzzle) throw std::runtime_error("This draft is no longer available.");
    return loadById(puzzle->id);
}

Puzzle::Definition MakerDraftStore::loadById(std::string_view id) const
{
    const auto path = puzzlePathForId(root_, id);
    if (!path) throw std::runtime_error("This draft is no longer available.");
    Puzzle::Definition definition;
    if (path->extension() != draftSuffix) {
        std::ifstream input(*path, std::ios::binary);
        const auto record = readStablePuzzle(input, id);
        if (!record)
            throw std::runtime_error("The saved puzzle metadata is damaged.");
        if (record->deleted)
            throw std::runtime_error("This draft is no longer available.");
        std::vector<std::string> lines;
        std::string line;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
        }
        if (input.bad())
            throw std::runtime_error("Could not read the saved puzzle.");
        definition = Puzzle::parseDefinition(lines, record->puzzle.name);
    } else {
        definition = Puzzle::loadDefinitionFromFile(*path);
    }
    makerDraftCodec::validateDraftGrid(definition);
    return definition;
}

std::optional<MakerDraftStore::DraftVersion> MakerDraftStore::draftVersion(
    std::string_view name) const
{
    const auto puzzle = findPuzzleByName(name);
    return puzzle ? draftVersionById(puzzle->id) : std::nullopt;
}

std::optional<MakerDraftStore::DraftVersion> MakerDraftStore::draftVersionById(
    std::string_view id) const
{
    const auto path = puzzlePathForId(root_, id);
    if (!path) return std::nullopt;
    if (path->extension() != draftSuffix) {
        const auto record = readStablePuzzle(*path, id);
        if (!record || record->deleted) return std::nullopt;
    }
    std::error_code error;
    const fs::directory_entry draft(*path, error);
    if (error) return std::nullopt;
    const auto status = draft.symlink_status(error);
    if (error || !fs::is_regular_file(status)) return std::nullopt;

    const auto modified = draft.last_write_time(error);
    if (error) return std::nullopt;
    const auto bytes = draft.file_size(error);
    if (error) return std::nullopt;

    return DraftVersion { .modified = modified, .bytes = bytes };
}

std::vector<std::string> MakerDraftStore::listOverworlds() const
{
    return listDraftNames(overworldRoot_, overworldSuffix);
}

void MakerDraftStore::saveOverworld(
    std::string_view name,
    const OverworldDraftOverride& draft,
    bool overwrite) const
{
    const fs::path path = overworldRoot_ / draftFilename(name, overworldSuffix);
    const FileLock lock(overworldRoot_ / ".writer.lock", "Maker draft writer");
    if (regularFileExists(path) && !overwrite) throw NameExists {};

    atomicFile::write(path, makerDraftCodec::encodeOverworld(draft).dump());
}

void MakerDraftStore::renameOverworld(
    std::string_view oldName,
    std::string_view newName) const
{
    const auto source = overworldRoot_ / draftFilename(oldName, overworldSuffix);
    const auto destination = overworldRoot_ / draftFilename(newName, overworldSuffix);
    const FileLock lock(overworldRoot_ / ".writer.lock", "Maker draft writer");
    if (!regularFileExists(source))
        throw std::runtime_error(
            std::string(tr(MakerText::ThisOverworldDraftIsNoLonger)));
    if (source == destination) return;
    if (regularFileExists(destination)) throw NameExists {};
    atomicFile::replace(destination, source);
}

void MakerDraftStore::deleteOverworld(std::string_view name) const
{
    const auto path = overworldRoot_ / draftFilename(name, overworldSuffix);
    const FileLock lock(overworldRoot_ / ".writer.lock", "Maker draft writer");
    if (!regularFileExists(path) || !fs::remove(path)) {
        throw std::runtime_error(
            std::string(tr(MakerText::ThisOverworldDraftIsNoLonger)));
    }
}

OverworldDraftOverride MakerDraftStore::loadOverworld(
    std::string_view name) const
{
    const fs::path path = overworldRoot_ / draftFilename(name, overworldSuffix);
    if (!regularFileExists(path))
        throw std::runtime_error(
            std::string(tr(MakerText::ThisOverworldDraftIsNoLonger)));
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Could not read the overworld draft.");
    try {
        return makerDraftCodec::decodeOverworld(
            nlohmann::json::parse(input), name);
    } catch (const nlohmann::json::exception&) {
        throw std::runtime_error("The overworld draft is damaged.");
    }
}

} // namespace sokoban
