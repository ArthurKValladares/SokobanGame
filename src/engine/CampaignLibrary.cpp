#include "engine/CampaignLibrary.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/FileLock.hpp"
#include "engine/GameplayRoute.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/PuzzleProjectStore.hpp"
#include "engine/PuzzleImportKey.hpp"
#include "engine/Log.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerRecoveryStore.hpp"
#include "engine/MakerSession.hpp"
#include "engine/PathText.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <map>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace sokoban {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr std::string_view hex = "0123456789abcdef";
constexpr std::string_view officialName = "Official Campaign";

bool validId(std::string_view id)
{
    return id.size() == 32 &&
        id.find_first_not_of(hex) == std::string_view::npos;
}

void validateCampaignId(std::string_view id)
{
    if (id != CampaignLibrary::defaultId && !validId(id))
        throw std::runtime_error("Invalid campaign ID.");
}

std::string freshId()
{
    std::random_device random;
    std::uniform_int_distribution<unsigned> nibble(0, 15);
    std::string result(32, '0');
    for (char& digit : result)
        digit = hex[nibble(random)];
    return result;
}

// The only directories cleaned on failure are private, freshly reserved staging
// directories. A published revision remains readable for sessions using it.
class FreshDirectory {
public:
    explicit FreshDirectory(const fs::path& parent)
    {
        fs::create_directories(parent);
        do {
            path = parent / freshId();
        } while (!fs::create_directory(path));
    }
    ~FreshDirectory()
    {
        if (retained) return;
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    fs::path path;
    bool retained = false;
};

// Workspace, progress and published data live in separate directories. Move
// each one into a journal before committing the deletion with one rename.
// A crash before that rename can restore every moved directory by its name.
constexpr std::string_view removedPrefix = "removed-";

bool storageDirectoryExists(const fs::path& path)
{
    const auto status = fs::symlink_status(path);
    if (!fs::exists(status)) return false;
    if (!fs::is_directory(status))
        throw std::runtime_error("Invalid campaign storage directory: " + pathText(path));
    return true;
}

std::vector<fs::path> removalSources(const fs::path& campaigns, std::string_view id)
{
    validateCampaignId(id);
    const auto saves = campaigns.parent_path();
    std::vector<fs::path> paths { saves / "campaign-workspaces" / id };
    if (id != CampaignLibrary::defaultId) paths.push_back(saves / "campaign-progress" / id);
    paths.push_back(campaigns / id);
    for (const auto& path : paths)
        (void)storageDirectoryExists(path.parent_path());
    return paths;
}

void restoreRemoval(const std::vector<fs::path>& sources, const fs::path& journal)
{
    for (const auto& source : sources) {
        const auto staged = journal / source.parent_path().filename();
        if (!fs::exists(fs::symlink_status(staged))) continue;
        if (fs::exists(fs::symlink_status(source)))
            throw std::runtime_error("Cannot restore campaign data over " + pathText(source));
        fs::create_directories(source.parent_path());
        fs::rename(staged, source);
    }
    fs::remove(journal);
}

void cleanRemovedData(const fs::path& removed)
{
    std::error_code error;
    fs::remove_all(removed, error);
    if (error)
        log::warning(log::Category::Persistence) << "Campaign removed; cleanup will retry: " << error.message();
}

// Caller holds the library lock. Only our validated journals are touched.
void recoverRemovals(const fs::path& campaigns)
{
    const auto journals = campaigns / ".removals";
    if (!storageDirectoryExists(journals)) return;
    for (const auto& entry : fs::directory_iterator(journals)) {
        if (!fs::is_directory(entry.symlink_status())) continue;
        const auto name = pathText(entry.path().filename());
        if (name == CampaignLibrary::defaultId || validId(name)) {
            restoreRemoval(removalSources(campaigns, name), entry.path());
        } else if (name.starts_with(removedPrefix) &&
            validId(std::string_view(name).substr(removedPrefix.size()))) {
            cleanRemovedData(entry.path());
        }
    }
    std::error_code ignored;
    fs::remove(journals, ignored);
}

Json readJson(const fs::path& path, int maxFormat = 1)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open " + pathText(path));
    auto result = Json::parse(file);
    const auto format = result.at("format").get<int>();
    if (format < 1 || format > maxFormat)
        throw std::runtime_error("Unsupported format in " + pathText(path));
    return result;
}

Json campaignManifest(const fs::path& path, std::string_view id, const fs::path& bundled)
{
    if (id == CampaignLibrary::defaultId && !fs::exists(path))
        return { { "format", 1 }, { "name", shippedCampaignName(bundled) },
                 { "revision", nullptr }, { "progressKey", "" } };
    return readJson(path);
}

CampaignInfo infoFromManifest(
    std::string_view id,
    const fs::path& directory,
    const fs::path& bundledContent,
    const Json& manifest)
{
    CampaignInfo info { std::string(id), manifest.at("name").get<std::string>(),
                        bundledContent, id == CampaignLibrary::defaultId,
                        manifest.at("progressKey").get<std::string>() };
    if (!info.progressKey.empty() && !validId(info.progressKey))
        throw std::runtime_error("Invalid campaign progress key.");
    const auto& revision = manifest.at("revision");
    // A local title for the shipped content needs no playable revision.
    if (info.bundled && revision.is_null() && info.progressKey.empty())
        return info;
    const auto revisionId = revision.get<std::string>();
    if (!validId(revisionId))
        throw std::runtime_error("Invalid campaign revision.");
    const auto revisionPath = directory / "revisions" / revisionId;
    info.contentRoot = revisionPath / "campaign";
    if (!fs::is_directory(info.contentRoot)) info.contentRoot = revisionPath / "levels";
    if (!fs::is_regular_file(info.contentRoot / "overworld/layout.json"))
        throw std::runtime_error("The saved campaign overworld is missing.");
    return info;
}

void writeDefinition(const fs::path& path, const Puzzle::Definition& definition)
{
    std::string text;
    for (const auto& row : Puzzle::serializeDefinition(definition)) {
        text += row;
        text += '\n';
    }
    fs::create_directories(path.parent_path());
    atomicFile::write(path, text);
}

void validateName(std::string_view name)
{
    if (name.empty() || name.size() > MakerDraftStore::maxNameBytes ||
        name.front() == ' ' || name.back() == ' ' ||
        std::ranges::any_of(
            name, [](unsigned char c) { return c < 32 || c == 127; }))
        throw std::runtime_error(
            "Enter a campaign name of 1 to 64 bytes without surrounding spaces "
            "or controls.");
    (void)Json(std::string(name))
        .dump(); // Reject malformed UTF-8 before creating any files.
}

// Caller holds the library lock across this check and the manifest write.
void requireAvailableName(
    const CampaignLibrary& library,
    std::string_view name,
    std::string_view owner = {})
{
    if (owner != CampaignLibrary::defaultId && name == library.shipped().name)
        throw std::runtime_error("This name is reserved for the official campaign.");
    for (const auto& campaign : library.list())
        if (campaign.id != owner && campaign.name == name)
            throw std::runtime_error("A campaign with this name already exists.");
}

void writeStarter(const fs::path& root, uint32_t width, uint32_t height)
{
    Puzzle::Definition puzzle;
    puzzle.layers = { { ".....", ".....", "....." },
                      { "     ", " C E ", "     " } };
    writeDefinition(puzzleFilePath(root, {0}), puzzle);
    Puzzle::Definition world;
    world.layers = {
        std::vector<std::string>(height, std::string(width, tileTypeToChar(TileType::Ground))),
        std::vector<std::string>(height, std::string(width, tileTypeToChar(TileType::Air))),
    };
    const GridPosition3 flag { static_cast<int>(width / 2), static_cast<int>(height / 2), 1 };
    auto spawn = flag;
    if (width > 1) --spawn.x;
    else if (height > 1) --spawn.y;
    world.layers[1][spawn.y][spawn.x] = tileTypeToChar(TileType::Player);
    world.character = CharacterType::Lorekeeper;
    world.selectors.push_back(
        { .id = 1, .cell = flag, .target = PuzzleId { 0 } });
    writeDefinition(root / "overworld/screen1.scr", world);
    writeOverworldLayout(
        root / "overworld/layout.json",
        { .screenWidth = width,
          .screenHeight = height,
          .screens = { { 1, "screen1.scr", { } } } });
}

void validateProject(const fs::path& root)
{
    const auto catalog = loadPuzzleCatalog(root);
    for (const auto& puzzle : catalog.puzzles) (void)Puzzle::loadFromFile(puzzle.path);
    OverworldMap::load(root / "overworld")
        .validatePuzzleSelectors(
            catalog.ids(), OverworldValidationMode::Structural);
}

void installRevision(
    const fs::path& directory,
    std::string_view name,
    std::string_view progressKey,
    FreshDirectory& revision)
{
    validateProject(revision.path / "campaign");
    const Json manifest = { { "format", 1 },
                            { "name", name },
                            { "progressKey", progressKey },
                            { "revision",
                              pathText(revision.path.filename()) } };
    const auto pointer = directory / "campaign.json";
    try {
        atomicFile::write(pointer, manifest.dump(2));
    } catch (...) {
        // Replacement may have succeeded before a final filesystem sync
        // failed. Remove only a revision that the pointer did not select.
        try {
            revision.retained = fs::exists(pointer) &&
                readJson(pointer).at("revision") == manifest.at("revision");
        } catch (...) {
            revision.retained = true;
        }
        throw;
    }
    revision.retained = true;
}

std::string draftLabel(PuzzleId id, const std::string& name)
{
    if (name.empty() || name.size() > MakerDraftStore::maxNameBytes ||
        name.back() == ' ' || name.find_first_of("/\\\\") != std::string::npos ||
        std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127; }))
        return "Puzzle " + std::to_string(id.value);
    return name;
}

Json puzzleRecord(const MakerDraftStore::SavedPuzzle& puzzle, int number)
{
    Json record { {"puzzle", number}, {"id", puzzle.id}, {"name", puzzle.name}, {"label", puzzle.name} };
    if (puzzle.soundtrack) record["soundtrack"] = puzzle.soundtrack->value;
    return record;
}

fs::path puzzleManifestPath(const fs::path& directory)
{
    const auto path = directory / "puzzles.json";
    const auto legacy = directory / "order.json";
    return !fs::is_regular_file(path) && fs::is_regular_file(legacy) ? legacy : path;
}

Json puzzleManifest(const Json& puzzles)
{
    return { { "format", 2 }, { "sharedPuzzles", true }, { "puzzles", puzzles } };
}

// Import the historic manifest at the boundary; all callers receive flat records.
Json puzzleRecords(const Json& manifest)
{
    if (manifest.contains("puzzles")) return manifest.at("puzzles");
    Json puzzles = Json::array();
    if (!manifest.contains("levels")) return puzzles;
    int level = 0;
    for (const auto& group : manifest.at("levels")) {
        int screen = 0;
        for (auto member : group.at("screens")) {
            member["puzzle"] = legacyPuzzleId(level, screen++).value;
            puzzles.push_back(std::move(member));
        }
        ++level;
    }
    return puzzles;
}

// A legacy name-derived ID can occur in two different libraries. Include its
// origin in portable revisions so installation cannot replace a local puzzle
// just because its ID (or its display name) happens to match.
std::string libraryIdentity(const fs::path& sharedRoot)
{
    const auto path = sharedRoot / "library.json";
    if (fs::is_regular_file(path)) {
        const auto id = readJson(path).at("id").get<std::string>();
        if (!validId(id)) throw std::runtime_error("Invalid shared puzzle library identity.");
        return id;
    }
    fs::create_directories(sharedRoot);
    const auto id = freshId();
    atomicFile::write(path, Json { { "format", 1 }, { "id", id } }.dump());
    return id;
}

std::string puzzleOrigin(const MakerDraftStore::SavedPuzzle& puzzle, const std::string& library)
{
    return puzzle.importKey.empty() ? "draft/" + library + "/" + puzzle.id : canonicalPuzzleImportKey(puzzle.importKey);
}

Json portablePuzzleManifest(Json puzzles, const MakerDraftStore& shared, const fs::path& sharedRoot)
{
    const auto library = libraryIdentity(sharedRoot);
    for (auto& member : puzzles) {
        const auto id = member.at("id").get<std::string>();
        const bool retired = member.value("retired", false);
        if (retired && member.contains("origin")) continue;
        const auto saved = shared.findPuzzleById(id);
        if (!saved && !retired) throw std::runtime_error("A campaign puzzle was deleted before it could be saved.");
        member["origin"] = saved ? puzzleOrigin(*saved, library) : "draft/" + library + "/" + id;
    }
    return puzzleManifest(puzzles);
}

std::string puzzleSource(std::string_view source, PuzzleId id)
{
    return std::string(source) + "/puzzle/" + std::to_string(id.value);
}

Json reservedPuzzleRecord(int number)
{
    const auto key = "repository-reserved/" + std::to_string(number);
    return {{"puzzle", number}, {"id", key}, {"origin", key}, {"retired", true}};
}

int sourceIdWatermark(const fs::path& root)
{
    const auto file = root / "campaign.json";
    if (!fs::is_regular_file(file)) return -1;
    const auto data = readJson(file);
    if (!data.contains("highestPuzzleId")) return -1;
    const auto& value = data.at("highestPuzzleId");
    if (!value.is_number_integer() || value < 0 || value > std::numeric_limits<int>::max())
        throw std::runtime_error("Invalid highestPuzzleId in " + pathText(file));
    return value.get<int>();
}

Json importCatalog(const CampaignInfo& info, bool originalBundle, const fs::path& sharedRoot)
{
    if (info.contentRoot.empty() || (originalBundle && !fs::is_directory(info.contentRoot))) return Json::array();
    const MakerDraftStore shared(sharedRoot);
    const auto revisionOrder = puzzleManifestPath(info.contentRoot.parent_path());
    const auto published = !originalBundle && fs::is_regular_file(revisionOrder)
        ? readJson(revisionOrder, 2) : Json::object();
    const auto catalog = loadPuzzleCatalog(info.contentRoot);
    auto puzzles = puzzleRecords(published);
    if (published.value("sharedPuzzles", false)) {
        const auto library = libraryIdentity(sharedRoot);
        for (auto& member : puzzles) {
            const auto id = member.at("id").get<std::string>();
            const auto origin = member.value("origin", "installed/" + info.id + "/" + id);
            member["origin"] = origin;
            if (member.value("retired", false)) continue;
            auto entry = shared.findPuzzleById(id);
            if (entry && puzzleOrigin(*entry, library) == canonicalPuzzleImportKey(origin)) continue;
            entry = shared.findImportedPuzzle(origin);
            const bool retiredLocal = origin == "draft/" + library + "/" + id && shared.puzzleRetired(id);
            if (!entry && !retiredLocal && !shared.importRetired(origin)) {
                const auto* puzzle = catalog.find({member.at("puzzle").get<int>()});
                if (!puzzle) throw std::runtime_error("Published campaign is missing a puzzle.");
                entry = shared.importPuzzle(origin, id, member.at("name").get<std::string>(),
                    Puzzle::loadDefinitionFromFile(puzzle->path), false, puzzle->soundtrack);
                member["name"] = entry->name;
            }
            member["id"] = entry ? entry->id : "missing-" + id;
        }
        return puzzles;
    }
    const auto source = originalBundle ? std::string("default")
        : "installed/" + info.id + "/" + pathText(info.contentRoot.parent_path().filename());
    Json result = Json::array();
    for (const auto& puzzle : catalog.puzzles) {
        const auto previous = std::ranges::find_if(puzzles, [&](const auto& record) {
            return record.at("puzzle") == puzzle.id.value;
        });
        const auto previousId = previous == puzzles.end() ? std::string{} : previous->at("id").get<std::string>();
        const auto key = puzzleSource(source, puzzle.id);
        auto saved = shared.findImportedPuzzle(key);
        if (!saved) saved = shared.importPuzzle(key, previousId, draftLabel(puzzle.id, puzzle.name),
            Puzzle::loadDefinitionFromFile(puzzle.path), originalBundle,
            originalBundle && puzzle.path.parent_path().filename() != "puzzles" ? std::optional{puzzle.id} : puzzle.soundtrack);
        auto record = puzzleRecord(*saved, puzzle.id.value);
        record["label"] = puzzle.name;
        result.push_back(std::move(record));
    }
    if (originalBundle) {
        const int watermark = sourceIdWatermark(info.contentRoot);
        if (watermark >= 0 && !catalog.find({watermark}))
            result.push_back(reservedPuzzleRecord(watermark));
    }
    return result;
}

OverworldDraftOverride importOverworld(const CampaignInfo& info, const Json& puzzles)
{
    const auto world = OverworldMap::load(info.contentRoot / "overworld");
    OverworldDraftOverride draft;
    draft.layout = world.layout();
    std::map<int, const Json*> records;
    for (const auto& record : puzzles)
        if (!record.value("retired", false)) records.emplace(record.at("puzzle").get<int>(), &record);
    for (const auto& screen : world.screens()) {
        auto definition = screen.definition;
        for (auto& flag : definition.selectors) {
            if (!flag.target) continue;
            const auto& saved = *records.at(flag.target->value);
            flag.draftId = saved.at("id").get<std::string>();
            flag.draftName = saved.at("name").get<std::string>();
            flag.target.reset();
        }
        draft.definitions.push_back({screen.id, std::move(definition)});
    }
    return draft;
}

// Store semantic values for metadata and layout, and compact fingerprints for
// boards. Formatting and comments in repository files can then survive edits.
Json metadataValue(std::string_view name, std::optional<PuzzleId> soundtrack)
{
    Json value { { "format", 1 }, { "name", name } };
    if (soundtrack) value["soundtrack"] = soundtrack->value;
    return value;
}

Json layoutValue(OverworldLayout layout)
{
    std::ranges::sort(layout.screens, {}, &OverworldScreenSpec::id);
    Json screens = Json::array();
    for (const auto& screen : layout.screens)
        screens.push_back({screen.id, screen.slot.x, screen.slot.y, screen.file.generic_string()});
    return {layout.screenWidth, layout.screenHeight, std::move(screens)};
}

std::string boardFingerprint(const Puzzle::Definition& definition)
{
    return gameplayRouteTextFingerprint(Json(Puzzle::serializeDefinition(definition)).dump());
}

Json sourceFiles(const fs::path& root)
{
    Json files = Json::object();
    files["campaign.json"] = shippedCampaignName(root);
    const auto layout = loadOverworldLayout(root / "overworld/layout.json");
    files["overworld/layout.json"] = layoutValue(layout);
    for (const auto& screen : layout.screens) {
        const auto file = fs::path("overworld") / screen.file;
        files[file.generic_string()] = boardFingerprint(Puzzle::loadDefinitionFromFile(root / file));
    }
    for (const auto& entry : loadPuzzleCatalog(root).puzzles) {
        const auto file = puzzleFilePath({}, entry.id);
        files[file.generic_string()] = boardFingerprint(Puzzle::loadDefinitionFromFile(entry.path));
        files[puzzleMetadataPath(file).generic_string()] = metadataValue(entry.name, entry.soundtrack);
    }
    return files;
}

void importProject(const CampaignInfo& info, const fs::path& directory,
    bool originalBundle, const fs::path& sharedRoot, const fs::path& bundled)
{
    const auto puzzles = importCatalog(info, originalBundle, sharedRoot);
    MakerDraftStore(directory / "maker-drafts").saveOverworld("Overworld", importOverworld(info, puzzles));
    auto manifest = puzzleManifest(puzzles);
    atomicFile::write(directory / "puzzles.json", manifest.dump(2));
    manifest["revision"] = originalBundle ? "" : pathText(info.contentRoot.parent_path().filename());
    if (info.id == CampaignLibrary::defaultId && fs::is_regular_file(bundled / "overworld/layout.json"))
        manifest["sourceFiles"] = sourceFiles(bundled);
    atomicFile::write(directory / "import.json", manifest.dump());
}

// The manifest binds stable runtime IDs to shared draft IDs. A retired ID stays
// reserved so removing or reattaching a flag cannot transfer another puzzle's progress.
Json publishedPuzzles(Json records, const std::vector<MakerDraftStore::SavedPuzzle>& saved,
    const std::string& library = {})
{
    std::map<std::string, const MakerDraftStore::SavedPuzzle*> remaining;
    std::map<std::string, std::string> idsByOrigin;
    for (const auto& puzzle : saved) {
        remaining.emplace(puzzle.id, &puzzle);
        if (!library.empty()) idsByOrigin.emplace(puzzleOrigin(puzzle, library), puzzle.id);
    }
    int maxId = -1;
    for (auto& entry : records) {
        maxId = std::max(maxId, entry.at("puzzle").get<int>());
        auto it = remaining.end();
        if (entry.contains("origin") && !library.empty()) {
            const auto origin = idsByOrigin.find(canonicalPuzzleImportKey(entry.at("origin").get<std::string>()));
            if (origin != idsByOrigin.end()) it = remaining.find(origin->second);
        } else {
            it = remaining.find(entry.at("id").get<std::string>());
        }
        if (it == remaining.end()) {
            entry["retired"] = true;
            continue;
        }
        entry.erase("retired");
        entry["id"] = it->second->id;
        if (it->second->soundtrack) entry["soundtrack"] = it->second->soundtrack->value;
        else entry.erase("soundtrack");
        if (entry.at("name") != it->second->name) {
            entry["name"] = it->second->name;
            entry["label"] = it->second->name;
        }
        remaining.erase(it);
    }
    for (const auto& puzzle : saved) {
        if (!remaining.contains(puzzle.id)) continue;
        if (maxId == std::numeric_limits<int>::max()) throw std::runtime_error("Campaign puzzle IDs exhausted");
        records.push_back(puzzleRecord(puzzle, ++maxId));
    }
    return records;
}

// Canonicalize older name-only links in this in-memory copy before assigning
// numeric addresses. An explicit missing ID stays broken even if a name is reused.
std::vector<std::string> selectorPuzzleIds(OverworldDraftOverride& world, const MakerDraftStore& store)
{
    std::vector<std::string> ids;
    std::set<std::string> seen;
    for (auto& component : world.definitions) {
        for (auto& flag : component.definition.selectors) {
            if (!flag.draftId && flag.draftName) {
                if (const auto saved = store.resolvePuzzle(std::nullopt, flag.draftName))
                    flag.draftId = saved->id;
            }
            if (flag.draftId && seen.insert(*flag.draftId).second)
                ids.push_back(*flag.draftId);
        }
    }
    return ids;
}

using MigratedPuzzles = std::map<std::string, MakerDraftStore::SavedPuzzle>;

void migrateTargets(OverworldDraftOverride& world, const MakerDraftStore& local,
    const MigratedPuzzles& migrated)
{
    for (auto& screen : world.definitions) {
        for (auto& flag : screen.definition.selectors) {
            if (!flag.draftId && !flag.draftName) continue;
            const auto old = local.resolvePuzzle(flag.draftId, flag.draftName);
            if (old) {
                const auto& shared = migrated.at(old->id);
                flag.draftId = shared.id;
                flag.draftName = shared.name;
            } else {
                // Keep a missing private ID or name from attaching to an unrelated global puzzle.
                flag.draftId = "missing-" + freshId();
            }
        }
    }
}

// The shared import key makes each puzzle copy idempotent. The last write
// commits the new shared IDs after updating the editable maps
// and any in-flight recovery journals. Private originals remain available if
// an interrupted migration has to be retried.
void stageWorkspaceMigration(const fs::path& workspace, const fs::path& bundled,
    const MakerDraftStore& shared, const Json& order, const fs::path& staging)
{
    const auto campaign = pathText(workspace.filename());
    MakerDraftStore local(workspace / "maker-drafts");
    auto puzzles = publishedPuzzles(puzzleRecords(order), local.listPuzzles());
    const auto imported = readJson(workspace / "import.json", 2);
    std::map<std::string, Json> originals;
    if (campaign == CampaignLibrary::defaultId && !bundled.empty() && imported.at("revision") == "") {
        for (const auto& entry : puzzleRecords(imported))
            originals.emplace(entry.at("id").get<std::string>(), entry);
    }
    const auto catalog = originals.empty() ? PuzzleCatalog{} : loadPuzzleCatalog(bundled);
    MigratedPuzzles migrated;
    Json aliases = Json::object();
    for (const auto& puzzle : local.listPuzzles()) {
        const auto definition = local.loadById(puzzle.id);
        std::optional<MakerDraftStore::SavedPuzzle> replacement;
        if (const auto it = originals.find(puzzle.id); it != originals.end()) {
            const PuzzleId id {it->second.at("puzzle").get<int>()};
            const auto* original = catalog.find(id);
            if (original && Puzzle::loadDefinitionFromFile(original->path) == definition &&
                it->second.at("name") == puzzle.name)
                replacement = shared.importPuzzle(puzzleSource("default", id), {}, puzzle.name, definition, true,
                    original->soundtrack ? original->soundtrack : std::optional{id});
        }
        if (!replacement)
            replacement = shared.importPuzzle("workspace/" + campaign + "/" + puzzle.id,
                puzzle.id, puzzle.name, definition, false, puzzle.soundtrack);
        aliases[puzzle.id] = replacement->id;
        migrated.emplace(puzzle.id, std::move(*replacement));
    }
    for (auto& member : puzzles) {
        if (member.value("retired", false)) continue;
        const auto& replacement = migrated.at(member.at("id").get<std::string>());
        member["id"] = replacement.id;
        member["name"] = replacement.name;
    }
    for (const auto& name : local.listOverworlds()) {
        auto world = local.loadOverworld(name);
        migrateTargets(world, local, migrated);
        MakerDraftStore(staging / "maker-drafts").saveOverworld(name, world);
    }
    const MakerRecoveryStore recovery(workspace / "maker-recovery");
    for (const auto kind : { MakerRecoveryKind::Puzzle, MakerRecoveryKind::Overworld }) {
        if (auto journal = recovery.load(kind)) {
            if (kind == MakerRecoveryKind::Overworld) {
                migrateTargets(std::get<OverworldDraftOverride>(journal->document), local, migrated);
            } else if (journal->draftId || !journal->draftName.empty()) {
                if (const auto original = local.resolvePuzzle(journal->draftId, journal->draftName)) {
                    const auto& entry = migrated.at(original->id);
                    journal->draftId = entry.id;
                    journal->draftName = entry.name;
                } else {
                    journal->draftId.reset();
                    journal->draftName.clear();
                }
            }
            MakerRecoveryStore(staging / "maker-recovery").save(*journal);
        }
    }
    atomicFile::write(staging / "shared-ids.json", Json { { "format", 1 }, { "ids", aliases } }.dump());
    atomicFile::write(staging / "puzzles.json", puzzleManifest(puzzles).dump(2));
}

void migrateWorkspace(const fs::path& workspace, const fs::path& bundled, const MakerDraftStore& shared)
{
    const auto orderPath = puzzleManifestPath(workspace);
    if (!fs::is_regular_file(orderPath)) return;
    const auto order = readJson(orderPath, 2);
    if (order.value("sharedPuzzles", false)) {
        if (!order.contains("puzzles"))
            atomicFile::write(workspace / "puzzles.json", puzzleManifest(puzzleRecords(order)).dump(2));
        return;
    }
    const auto pending = workspace / ".shared-migration";
    if (!storageDirectoryExists(pending)) {
        FreshDirectory staging(workspace);
        stageWorkspaceMigration(workspace, bundled, shared, order, staging.path);
        fs::rename(staging.path, pending);
    }
    const MakerDraftStore staged(pending / "maker-drafts"), target(workspace / "maker-drafts");
    for (const auto& name : staged.listOverworlds())
        target.saveOverworld(name, staged.loadOverworld(name), true);
    const MakerRecoveryStore stagedRecovery(pending / "maker-recovery"), recovery(workspace / "maker-recovery");
    for (const auto kind : { MakerRecoveryKind::Puzzle, MakerRecoveryKind::Overworld })
        if (const auto journal = stagedRecovery.load(kind)) recovery.save(*journal);
    atomicFile::write(workspace / "shared-ids.json", readJson(pending / "shared-ids.json").dump());
    atomicFile::write(workspace / "puzzles.json", readJson(puzzleManifestPath(pending), 2).dump(2));
    std::error_code ignored;
    fs::remove_all(pending, ignored);
}

// Caller holds the library lock through import and any following publication.
fs::path campaignWorkspace(const fs::path& campaigns, const fs::path& bundled, const CampaignInfo& info)
{
    const auto parent = campaigns.parent_path() / "campaign-workspaces";
    const auto workspace = parent / info.id;
    const MakerDraftStore shared(campaigns.parent_path() / "maker-drafts");
    if (fs::is_regular_file(puzzleManifestPath(workspace))) {
        migrateWorkspace(workspace, bundled, shared);
        return workspace;
    }
    FreshDirectory staging(parent);
    const auto sharedRoot = campaigns.parent_path() / "maker-drafts";
    const bool shipped = info.contentRoot == bundled;
    if (!shipped && !bundled.empty()) {
        const CampaignInfo original { std::string(CampaignLibrary::defaultId), std::string(officialName), bundled, true, {} };
        (void)importCatalog(original, true, sharedRoot);
    }
    importProject(info, staging.path, shipped, sharedRoot, bundled);
    fs::rename(staging.path, workspace);
    return workspace;
}

Json publishedPuzzleRecords(
    const CampaignInfo& info,
    const fs::path& workspace,
    bool originalBundle)
{
    const auto imported = readJson(workspace / "import.json", 2);
    const auto currentRevision = originalBundle
        ? ""
        : pathText(info.contentRoot.parent_path().filename());
    const auto baseline = imported.at("revision") == currentRevision
        ? imported : readJson(puzzleManifestPath(info.contentRoot.parent_path()), 2);
    auto puzzles = puzzleRecords(baseline);
    if (!baseline.value("sharedPuzzles", false) && fs::is_regular_file(workspace / "shared-ids.json")) {
        const auto aliases = readJson(workspace / "shared-ids.json").at("ids");
        for (auto& entry : puzzles) {
            const auto id = entry.at("id").get<std::string>();
            entry["id"] = aliases.value(id, "missing-" + id);
        }
    }
    return puzzles;
}

struct CampaignProject {
    Json puzzleRecords;
    struct Metadata {
        std::string name;
        std::optional<PuzzleId> soundtrack;
    };
    std::map<PuzzleId, Metadata> metadata;
    std::vector<std::pair<fs::path, Puzzle::Definition>> documents;
    OverworldLayout layout;

    // Compare the content that gameplay loads while the working drafts are
    // locked. A repeated publish needs neither a new revision nor disk writes.
    bool matches(const fs::path& root) const
    {
        try {
            const auto catalog = loadPuzzleCatalog(root);
            if (catalog.puzzles.size() != metadata.size() ||
                loadOverworldLayout(root / "overworld/layout.json") != layout)
                return false;
            for (const auto& entry : catalog.puzzles) {
                const auto found = metadata.find(entry.id);
                if (found == metadata.end() || found->second.name != entry.name ||
                    found->second.soundtrack != entry.soundtrack) return false;
            }
            for (const auto& [file, definition] : documents) {
                if (Puzzle::loadDefinitionFromFile(root / file) != definition)
                    return false;
            }
            return true;
        } catch (const std::exception& error) {
            log::warning(log::Category::Persistence)
                << "Replacing an unreadable published campaign revision: "
                << error.what();
            return false;
        }
    }

    void write(const fs::path& root) const
    {
        for (const auto& [file, definition] : documents)
            writeDefinition(root / file, definition);
        for (const auto& [id, item] : metadata)
            writePuzzleMetadata(puzzleFilePath(root, id), item.name, item.soundtrack);
        writeOverworldLayout(root / "overworld/layout.json", layout);
    }
};

CampaignProject prepareProject(
    const Json& previous,
    const MakerDraftStore& store,
    const fs::path& sharedRoot,
    OverworldDraftOverride world)
{
    OverworldMap::validateDraft(world);
    CampaignProject project;
    std::vector<MakerDraftStore::SavedPuzzle> puzzles;
    for (const auto& id : selectorPuzzleIds(world, store)) {
        if (auto saved = store.findPuzzleById(id))
            puzzles.push_back(std::move(*saved));
    }
    project.puzzleRecords = publishedPuzzles(previous, puzzles, libraryIdentity(sharedRoot));
    project.layout = std::move(*world.layout);
    std::ranges::sort(project.layout.screens, { }, &OverworldScreenSpec::id);
    std::map<std::string, PuzzleId> locations;
    for (const auto& record : project.puzzleRecords) {
        if (record.value("retired", false)) continue;
        const auto id = record.at("id").get<std::string>();
        const PuzzleId number {record.at("puzzle").get<int>()};
        locations.emplace(id, number);
        const auto track = record.find("soundtrack");
        project.metadata.emplace(number, CampaignProject::Metadata{record.at("label").get<std::string>(),
            track == record.end() ? std::nullopt : std::optional{PuzzleId{track->get<int>()}}});
        project.documents.emplace_back(puzzleFilePath({}, number), store.loadById(id));
    }
    for (auto& component : world.definitions) {
        for (auto& flag : component.definition.selectors) {
            if (flag.target)
                throw std::runtime_error(
                    "Choose a saved puzzle for the legacy selector.");
            if (!flag.draftId && !flag.draftName) continue;
            const auto location = flag.draftId ? locations.find(*flag.draftId) : locations.end();
            if (location == locations.end())
                throw std::runtime_error(
                    "Selector " + std::to_string(flag.id) +
                    " on overworld screen " + std::to_string(component.screen) +
                    " references a missing puzzle draft.");
            flag.target = location->second;
            flag.draftId.reset();
            flag.draftName.reset();
        }
        const auto screen = std::ranges::find(
            project.layout.screens, component.screen, &OverworldScreenSpec::id);
        project.documents.emplace_back(
            "overworld" / screen->file, std::move(component.definition));
    }
    if (locations.empty())
        throw std::runtime_error("Link a saved puzzle to an overworld selector before saving the campaign for play.");
    return project;
}

// A fresh Maker installation only sees the active runtime catalog. An ID can
// also belong to an archive, a permanently deleted puzzle, or a source-only edit.
Json reserveRepositoryIds(Json records, const fs::path& root, const Json& baseline,
    const Json& sourceHistory)
{
    std::set<int> reserved;
    const int watermark = sourceIdWatermark(root);
    if (watermark >= 0) reserved.insert(watermark);
    for (const auto& puzzle : loadPuzzleCatalog(root).puzzles) reserved.insert(puzzle.id.value);
    const auto deleted = root / "Deleted";
    if (fs::is_directory(deleted)) {
        for (const auto& puzzle : loadPuzzleCatalog(deleted).puzzles) reserved.insert(puzzle.id.value);
        if (fs::is_directory(deleted / "retired")) {
            for (const auto& entry : fs::directory_iterator(deleted / "retired")) {
                const auto number = entry.path().filename().string();
                if (const auto id = puzzleIdFromPath(fs::path("puzzles") / ("puzzle" + number + ".scr")))
                    reserved.insert(id->value);
            }
        }
    }
    Json result = Json::array();
    for (auto& record : records) {
        const int number = record.at("puzzle").get<int>();
        const bool boundInSource = std::ranges::any_of(sourceHistory, [&](const Json& entry) {
            return entry.at("puzzle") == number;
        });
        if (reserved.contains(number) && !boundInSource &&
            !baseline.contains(puzzleFilePath({}, {number}).generic_string()) &&
            record.at("id") != reservedPuzzleRecord(number).at("id"))
            throw std::runtime_error("Puzzle ID " + std::to_string(number) +
                " is already reserved in the repository and assigned in your local campaign. "
                "Keep a copy of your local drafts and reconcile this ID before publishing.");
        reserved.erase(number);
        result.push_back(std::move(record));
    }
    for (int number : reserved) result.push_back(reservedPuzzleRecord(number));
    return result;
}

// Both the local official revision and the shipped one use the same play slots.
// Retain assignments from either history, irrespective of which was published last.
Json mergeOfficialPuzzleRecords(Json local, const Json& source)
{
    for (const auto& record : source) {
        const auto it = std::ranges::find_if(local, [&](const Json& existing) {
            return existing.at("puzzle") == record.at("puzzle");
        });
        if (it == local.end()) local.push_back(record);
        else if (it->at("id") != record.at("id") &&
            !(it->contains("origin") && record.contains("origin") && it->at("origin") == record.at("origin")))
            throw std::runtime_error("The local and repository histories assign puzzle ID " +
                record.at("puzzle").dump() + " to different drafts. Reconcile those assignments before publishing.");
    }
    return local;
}

void preserveSourceIdWatermark(const fs::path& stage, const Json& records)
{
    int highest = -1;
    for (const auto& record : records) highest = std::max(highest, record.at("puzzle").get<int>());
    const auto active = loadPuzzleCatalog(stage);
    if (highest < 0 || (!active.puzzles.empty() && highest <= active.puzzles.back().id.value) ||
        highest <= sourceIdWatermark(stage)) return;
    const auto path = stage / "campaign.json";
    if (fs::is_symlink(path)) throw std::runtime_error("Cannot publish through a symbolic link: campaign.json");
    auto metadata = fs::exists(path) ? readJson(path) : Json{{"format", 1}, {"name", officialName}};
    metadata["highestPuzzleId"] = highest;
    atomicFile::write(path, metadata.dump(2) + '\n');
}

void requireLocalPath(const fs::path& root, const fs::path& relative)
{
    auto path = root;
    for (const auto& component : relative) {
        path /= component;
        if (fs::is_symlink(fs::symlink_status(path)))
            throw std::runtime_error("Cannot publish through a symbolic link: " + pathText(relative));
    }
}

fs::path sourceArchivePath(const fs::path& file)
{
    return *file.begin() == "puzzles" ? "Deleted" / file : fs::path("overworld/Deleted") / file.filename();
}

// Only managed files in the active source catalog or the projected campaign
// are candidates. Even a malformed save-private receipt cannot name a destination.
void mergeOfficialSource(const fs::path& stage, const fs::path& projection,
    const Json& baseline, const Json& current, const Json& desired, const Json& previousRecords)
{
    std::set<std::string> files;
    for (const auto& [file, value] : current.items()) files.insert(file);
    for (const auto& [file, value] : desired.items()) files.insert(file);
    std::set<int> restorable;
    for (const auto& record : previousRecords) {
        if (record.value("retired", false) && !record.at("id").get<std::string>().starts_with("repository-reserved/"))
            restorable.insert(record.at("puzzle").get<int>());
    }
    for (const auto& key : files) {
        const Json base = baseline.value(key, Json(nullptr));
        const Json source = current.value(key, Json(nullptr));
        const Json draft = desired.value(key, Json(nullptr));
        if (draft == source || draft == base) continue;
        if (source != base) {
            throw std::runtime_error("Both Maker and the repository changed " + key +
                ". Merge the repository changes into your draft or revert that file before publishing.");
        }
        const fs::path file(key);
        requireLocalPath(stage, file);
        const auto output = stage / file;
        if (key == "campaign.json") {
            auto metadata = fs::exists(output) ? readJson(output) : Json{{"format", 1}};
            metadata["name"] = draft;
            if (draft.get_ref<const std::string&>() == officialName && metadata.size() == 2) fs::remove(output);
            else atomicFile::write(output, metadata.dump(2) + '\n');
            continue;
        }
        const auto archive = sourceArchivePath(file);
        if (draft.is_null()) {
            if (!fs::exists(output)) continue;
            requireLocalPath(stage, archive);
            if (fs::exists(stage / archive))
                throw std::runtime_error("Move the existing archive " + archive.generic_string() +
                    " aside before archiving " + key + ".");
            fs::create_directories((stage / archive).parent_path());
            fs::rename(output, stage / archive);
            continue;
        }
        if (source.is_null() && fs::exists(output))
            throw std::runtime_error("An untracked file already occupies " + key + ". Move it aside before publishing.");
        fs::create_directories(output.parent_path());
        if (source.is_null() && fs::exists(stage / archive)) {
            requireLocalPath(stage, archive);
            auto board = file;
            board.replace_extension(".scr");
            const auto id = puzzleIdFromPath(board);
            if ((id && restorable.contains(id->value)) ||
                (file.parent_path() == "overworld" && file.extension() == ".scr" &&
                 boardFingerprint(Puzzle::loadDefinitionFromFile(stage / archive)) == draft.get_ref<const std::string&>()))
                fs::rename(stage / archive, output);
        }
        if (file.parent_path() == "puzzles" && file.extension() == ".json" && fs::exists(output)) {
            auto metadata = readJson(output);
            metadata.update(draft);
            if (!draft.contains("soundtrack")) metadata.erase("soundtrack");
            atomicFile::write(output, metadata.dump(2) + '\n');
        } else {
            fs::copy_file(projection / file, output, fs::copy_options::overwrite_existing);
        }
    }
}

template <typename WriteProject>
CampaignInfo createCampaign(
    const CampaignLibrary& library,
    const fs::path& campaigns,
    std::string_view name,
    const WriteProject& writeProject)
{
    validateName(name);
    const FileLock lock(campaigns / ".library.lock", "campaign library");
    recoverRemovals(campaigns);
    requireAvailableName(library, name);
    FreshDirectory project(campaigns / ".staging");
    FreshDirectory revision(project.path / "revisions");
    writeProject(revision.path / "campaign");
    installRevision(project.path, name, "", revision);
    std::string id;
    do {
        id = freshId();
    } while (fs::exists(campaigns / id));
    fs::rename(project.path, campaigns / id);
    project.retained = true;
    return library.get(id);
}
} // namespace

std::string shippedCampaignName(const fs::path& campaignRoot)
{
    const auto metadata = campaignRoot / "campaign.json";
    if (campaignRoot.empty() || !fs::exists(metadata)) return std::string(officialName);
    auto name = readJson(metadata).at("name").get<std::string>();
    validateName(name);
    return name;
}

CampaignLibrary::CampaignLibrary(
    fs::path saveDirectory,
    fs::path bundledContentRoot)
    : campaigns_(std::move(saveDirectory) / "campaigns")
    , bundled_(std::move(bundledContentRoot))
{
    if (fs::exists(campaigns_ / ".removals")) {
        (void)storageDirectoryExists(campaigns_);
        const FileLock lock(campaigns_ / ".library.lock", "campaign library");
        recoverRemovals(campaigns_);
    }
}

fs::path campaignProgressDirectory(
    const fs::path& saves,
    const CampaignInfo& info)
{
    if (info.id == CampaignLibrary::defaultId && info.progressKey.empty())
        return saves;
    if ((info.id != CampaignLibrary::defaultId && !validId(info.id)) ||
        (!info.progressKey.empty() && !validId(info.progressKey)))
        throw std::runtime_error("Invalid campaign progress identity.");
    const auto root = saves / "campaign-progress" / info.id;
    return info.progressKey.empty() ? root : root / info.progressKey;
}

CampaignInfo CampaignLibrary::shipped() const
{
    return {
        std::string(defaultId), shippedCampaignName(bundled_), bundled_, true, { }
    };
}

CampaignInfo CampaignLibrary::get(std::string_view id) const
{
    validateCampaignId(id);
    const auto directory = campaigns_ / std::string(id);
    try {
        return infoFromManifest(
            id, directory, bundled_, campaignManifest(directory / "campaign.json", id, bundled_));
    } catch (const std::exception& error) {
        if (id != defaultId) throw;
        log::warning(log::Category::Persistence)
            << "Loading the shipped campaign after a local override error: "
            << error.what();
        return shipped();
    }
}

CampaignInfo CampaignLibrary::rename(std::string_view id, std::string_view name) const
{
    validateCampaignId(id);
    validateName(name);
    const FileLock lock(campaigns_ / ".library.lock", "campaign library");
    recoverRemovals(campaigns_);
    const auto directory = campaigns_ / id;
    const auto path = directory / "campaign.json";
    auto manifest = campaignManifest(path, id, bundled_);
    auto info = infoFromManifest(id, directory, bundled_, manifest);
    if (info.name == name) return info;
    requireAvailableName(*this, name, id);
    manifest["name"] = name;
    fs::create_directories(directory);
    atomicFile::write(path, manifest.dump(2));
    info.name = name;
    return info;
}

bool CampaignLibrary::hasLocalChanges(std::string_view id) const
{
    validateCampaignId(id);
    return fs::exists(fs::symlink_status(campaigns_ / id)) ||
        fs::exists(fs::symlink_status(campaigns_.parent_path() / "campaign-workspaces" / id));
}

void CampaignLibrary::remove(std::string_view id) const
{
    const auto sources = removalSources(campaigns_, id);
    const FileLock lock(campaigns_ / ".library.lock", "campaign library");
    recoverRemovals(campaigns_);
    const MakerDraftStore shared(campaigns_.parent_path() / "maker-drafts");
    const auto& workspace = sources.front();
    (void)storageDirectoryExists(workspace);
    if (fs::is_regular_file(puzzleManifestPath(workspace))) {
        migrateWorkspace(workspace, bundled_, shared);
    } else {
        // Even a partially recovered workspace can still contain valid saved drafts.
        const MakerDraftStore local(workspace / "maker-drafts");
        for (const auto& puzzle : local.listPuzzles())
            shared.importPuzzle("workspace/" + std::string(id) + "/" + puzzle.id,
                puzzle.id, puzzle.name, local.loadById(puzzle.id), false, puzzle.soundtrack);
    }
    if (std::ranges::none_of(sources, [](const fs::path& source) {
            return fs::exists(fs::symlink_status(source));
        }))
        return;
    const auto parent = campaigns_ / ".removals";
    fs::create_directories(parent);
    const auto journal = parent / id;
    if (!fs::create_directory(journal))
        throw std::runtime_error("Unable to start campaign removal: " + pathText(journal));
    const auto committed = parent / (std::string(removedPrefix) + freshId());
    try {
        for (const auto& source : sources) {
            if (fs::exists(fs::symlink_status(source)))
                fs::rename(source, journal / source.parent_path().filename());
        }
        fs::rename(journal, committed);
    } catch (...) {
        restoreRemoval(sources, journal);
        throw;
    }
    cleanRemovedData(committed);
    std::error_code ignored;
    fs::remove(parent, ignored); // A failed cleanup keeps its journal for the next launch.
}

std::vector<CampaignInfo> CampaignLibrary::list() const
{
    std::vector<CampaignInfo> result { get(defaultId) };
    if (!fs::exists(campaigns_)) return result;
    for (const auto& entry : fs::directory_iterator(campaigns_)) {
        const auto id = pathText(entry.path().filename());
        if (!validId(id)) continue;
        try {
            if (entry.is_directory() &&
                fs::is_regular_file(entry.path() / "campaign.json"))
                result.push_back(get(id));
        } catch (const std::exception& error) {
            log::warning(log::Category::Persistence)
                << "Skipping unreadable campaign " << id << ": "
                << error.what();
        }
    }
    std::sort(
        result.begin() + 1, result.end(), [](const auto& a, const auto& b) {
            return std::tie(a.name, a.id) < std::tie(b.name, b.id);
        });
    return result;
}

CampaignInfo CampaignLibrary::create(std::string_view name, uint32_t screenWidth, uint32_t screenHeight) const
{
    constexpr auto minimum = MakerSession::minDraftDimension;
    constexpr auto maximum = MakerSession::maxDraftDimension;
    if (screenWidth < minimum || screenWidth > maximum || screenHeight < minimum || screenHeight > maximum)
        throw std::runtime_error("Overworld screen width and height must be between " +
            std::to_string(minimum) + " and " + std::to_string(maximum) + " tiles.");
    return createCampaign(*this, campaigns_, name, [&](const fs::path& root) {
        writeStarter(root, screenWidth, screenHeight);
        const auto sharedRoot = campaigns_.parent_path() / "maker-drafts";
        const MakerDraftStore shared(sharedRoot);
        const auto puzzle = Puzzle::loadDefinitionFromFile(puzzleFilePath(root, {0}));
        const auto saved = shared.listPuzzles();
        const auto existing = std::ranges::find_if(saved, [&](const MakerDraftStore::SavedPuzzle& entry) {
            return entry.importKey.starts_with("starter/") && shared.loadById(entry.id) == puzzle;
        });
        const auto starter = existing != saved.end() ? *existing :
            shared.importPuzzle("starter/" + pathText(root.parent_path().filename()),
                {}, "First Steps", puzzle);
        writePuzzleName(puzzleFilePath(root, {0}), starter.name);
        atomicFile::write(root.parent_path() / "puzzles.json",
            portablePuzzleManifest(Json::array({ puzzleRecord(starter, 0) }), shared, sharedRoot).dump(2));
    });
}

CampaignInfo CampaignLibrary::createFromDraft(
    std::string_view name,
    const OverworldDraftOverride& world) const
{
    return createCampaign(*this, campaigns_, name, [&](const fs::path& root) {
        const auto sharedRoot = campaigns_.parent_path() / "maker-drafts";
        const FileLock snapshot(sharedRoot / ".writer.lock", "shared puzzle snapshot");
        const MakerDraftStore source(sharedRoot);
        const auto project = prepareProject(Json::array(), source, sharedRoot, world);
        project.write(root);
        atomicFile::write(root.parent_path() / "puzzles.json", portablePuzzleManifest(project.puzzleRecords, source, sharedRoot).dump(2));
    });
}

void CampaignLibrary::preparePuzzleLibrary() const
{
    const FileLock lock(campaigns_ / ".library.lock", "campaign library");
    recoverRemovals(campaigns_);
    const auto sharedRoot = campaigns_.parent_path() / "maker-drafts";
    const MakerDraftStore shared(sharedRoot);
    (void)importCatalog(shipped(), true, sharedRoot);
    const auto workspaces = campaigns_.parent_path() / "campaign-workspaces";
    const auto official = get(defaultId);
    if (!usesShippedPuzzles(official) && !fs::is_regular_file(puzzleManifestPath(workspaces / defaultId))) {
        try {
            (void)importCatalog(official, false, sharedRoot);
        } catch (const std::exception& error) {
            log::warning(log::Category::Persistence) << "Could not import the local default puzzle list: " << error.what();
        }
    }
    if (!storageDirectoryExists(workspaces)) return;
    for (const auto& entry : fs::directory_iterator(workspaces)) {
        const auto id = pathText(entry.path().filename());
        if ((id == defaultId || validId(id)) && fs::is_directory(entry.symlink_status())) {
            try {
                migrateWorkspace(entry.path(), bundled_, shared);
            } catch (const std::exception& error) {
                log::warning(log::Category::Persistence) << "Could not migrate puzzles in campaign " << id << ": " << error.what();
            }
        }
    }
}

std::vector<std::string> CampaignLibrary::defaultPuzzleIds() const
{
    const FileLock lock(campaigns_ / ".library.lock", "campaign library");
    recoverRemovals(campaigns_);
    const auto workspace = campaigns_.parent_path() / "campaign-workspaces" / defaultId;
    const auto sharedRoot = campaigns_.parent_path() / "maker-drafts";
    const MakerDraftStore store(sharedRoot, workspace / "maker-drafts");
    const auto publishedIds = [&](const CampaignInfo& info) {
        const auto puzzles = importCatalog(info, usesShippedPuzzles(info), sharedRoot);
        if (puzzles.empty()) return std::vector<std::string>{};
        auto world = importOverworld(info, puzzles);
        return selectorPuzzleIds(world, store);
    };
    try {
        if (fs::is_regular_file(puzzleManifestPath(workspace))) {
            migrateWorkspace(workspace, bundled_, store);
            auto world = store.loadOverworld("Overworld");
            return selectorPuzzleIds(world, store);
        }
        return publishedIds(get(defaultId));
    } catch (const std::exception& error) {
        log::warning(log::Category::Persistence) << "Using the shipped puzzle list after a local error: " << error.what();
        return publishedIds(shipped());
    }
}

std::vector<std::string> CampaignLibrary::puzzleIds(const CampaignInfo& campaign) const
{
    const FileLock lock(campaigns_ / ".library.lock", "campaign library");
    recoverRemovals(campaigns_);
    const auto workspace = campaignWorkspace(campaigns_, bundled_, get(campaign.id));
    const MakerDraftStore store(campaigns_.parent_path() / "maker-drafts", workspace / "maker-drafts");
    auto world = store.loadOverworld("Overworld");
    return selectorPuzzleIds(world, store);
}

fs::path CampaignLibrary::openWorkspace(const CampaignInfo& campaign) const
{
    const FileLock lock(campaigns_ / ".library.lock", "campaign library");
    recoverRemovals(campaigns_);
    const auto info = get(campaign.id);
    return campaignWorkspace(campaigns_, bundled_, info);
}

CampaignInfo CampaignLibrary::publish(
    const CampaignInfo& campaign,
    std::string_view overworldName) const
{
    const FileLock lock(campaigns_ / ".library.lock", "campaign library");
    recoverRemovals(campaigns_);
    const auto info = get(campaign.id);
    const bool originalBundle = usesShippedPuzzles(info);
    const auto workspace = campaignWorkspace(campaigns_, bundled_, info);
    const auto directory = campaigns_ / info.id;
    const auto drafts = workspace / "maker-drafts";
    const auto sharedRoot = campaigns_.parent_path() / "maker-drafts";
    const FileLock puzzleSnapshot(sharedRoot / ".writer.lock", "shared puzzle snapshot");
    const FileLock worldSnapshot(drafts / ".writer.lock", "campaign overworld snapshot");
    const MakerDraftStore store(sharedRoot, drafts);
    auto previousRecords = publishedPuzzleRecords(info, workspace, originalBundle);
    const auto receipt = workspace / "source-publication.json";
    if (info.id == defaultId && fs::is_regular_file(receipt))
        previousRecords = mergeOfficialPuzzleRecords(std::move(previousRecords), readJson(receipt).at("puzzles"));
    const auto project = prepareProject(previousRecords, store, sharedRoot, store.loadOverworld(overworldName));
    if (!originalBundle && project.matches(info.contentRoot))
        return info;
    FreshDirectory revision(directory / "revisions");
    project.write(revision.path / "campaign");
    atomicFile::write(revision.path / "puzzles.json",
        portablePuzzleManifest(project.puzzleRecords, store, sharedRoot).dump(2));
    installRevision(directory, info.name, info.progressKey, revision);
    return get(info.id);
}

void CampaignLibrary::publishToSource(const CampaignInfo& campaign, const fs::path& sourceRoot,
    std::optional<fs::path> runtimeRoot, std::string_view overworldName) const
{
    if (campaign.id != defaultId)
        throw std::runtime_error("Only the official campaign can be published to repository source.");
    const FileLock lock(campaigns_ / ".library.lock", "campaign library");
    recoverRemovals(campaigns_);
    const auto info = get(defaultId);
    const auto workspace = campaignWorkspace(campaigns_, bundled_, info);
    const auto drafts = workspace / "maker-drafts";
    const auto shared = campaigns_.parent_path() / "maker-drafts";
    const FileLock puzzleSnapshot(shared / ".writer.lock", "shared puzzle snapshot");
    const FileLock worldSnapshot(drafts / ".writer.lock", "campaign overworld snapshot");
    const MakerDraftStore store(shared, drafts);
    const auto world = store.loadOverworld(overworldName);
    const auto receipt = workspace / "source-publication.json";
    Json nextReceipt;
    const auto result = PuzzleProjectStore::transact(sourceRoot, runtimeRoot, [&](const fs::path& stage) {
        if (!fs::is_regular_file(stage / "overworld/layout.json"))
            throw std::runtime_error("Choose an existing repository campaign with an overworld layout.");
        const bool hasReceipt = fs::is_regular_file(receipt);
        Json baseline;
        Json sourceHistory = Json::array();
        if (hasReceipt) {
            const auto saved = readJson(receipt);
            baseline = saved.at("files");
            sourceHistory = saved.at("puzzles");
        } else {
            const auto imported = readJson(workspace / "import.json", 2);
            baseline = imported.contains("sourceFiles") ? imported.at("sourceFiles") : sourceFiles(bundled_);
        }
        auto records = mergeOfficialPuzzleRecords(publishedPuzzleRecords(info, workspace, usesShippedPuzzles(info)), sourceHistory);
        records = reserveRepositoryIds(std::move(records), stage, baseline, sourceHistory);
        const auto project = prepareProject(records, store, shared, world);
        FreshDirectory projection(campaigns_ / ".staging");
        project.write(projection.path);
        if (info.name != officialName)
            atomicFile::write(projection.path / "campaign.json",
                Json{{"format", 1}, {"name", info.name}}.dump(2) + '\n');
        validateProject(projection.path);
        const auto desired = sourceFiles(projection.path);
        const auto current = sourceFiles(stage);
        mergeOfficialSource(stage, projection.path, baseline, current, desired, sourceHistory);
        preserveSourceIdWatermark(stage, project.puzzleRecords);
        nextReceipt = {{"format", 1}, {"files", desired}, {"puzzles", project.puzzleRecords}};
    }, std::nullopt, PuzzleProjectStore::Receipt{receipt, [&] { return nextReceipt.dump(); }});
    if (!result.succeeded) throw std::runtime_error(result.message);
}

} // namespace sokoban
