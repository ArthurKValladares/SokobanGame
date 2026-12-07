#include "engine/CampaignLibrary.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/FileLock.hpp"
#include "engine/LevelCatalog.hpp"
#include "engine/Log.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerRecoveryStore.hpp"
#include "engine/MakerSession.hpp"
#include "engine/PathText.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <map>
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

Json readJson(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open " + pathText(path));
    auto result = Json::parse(file);
    if (result.at("format") != 1)
        throw std::runtime_error("Unsupported format in " + pathText(path));
    return result;
}

Json campaignManifest(const fs::path& path, std::string_view id)
{
    if (id == CampaignLibrary::defaultId && !fs::exists(path))
        return { { "format", 1 }, { "name", officialName },
                 { "revision", nullptr }, { "progressKey", "" } };
    return readJson(path);
}

CampaignInfo infoFromManifest(
    std::string_view id,
    const fs::path& directory,
    const fs::path& bundledLevels,
    const Json& manifest)
{
    CampaignInfo info { std::string(id), manifest.at("name").get<std::string>(),
                        bundledLevels, id == CampaignLibrary::defaultId,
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
    info.levelsRoot = directory / "revisions" / revisionId / "levels";
    if (!fs::is_regular_file(info.levelsRoot / "overworld/layout.json"))
        throw std::runtime_error("The saved campaign overworld is missing.");
    return info;
}

void writeDefinition(const fs::path& path, const Level::Definition& definition)
{
    std::string text;
    for (const auto& row : Level::serializeDefinition(definition)) {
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
    if (name == officialName && owner != CampaignLibrary::defaultId)
        throw std::runtime_error("This name is reserved for the official campaign.");
    for (const auto& campaign : library.list())
        if (campaign.id != owner && campaign.name == name)
            throw std::runtime_error("A campaign with this name already exists.");
}

void writeStarter(const fs::path& root, uint32_t width, uint32_t height)
{
    Level::Definition puzzle;
    puzzle.layers = { { ".....", ".....", "....." },
                      { "     ", " C E ", "     " } };
    writeDefinition(root / "level0/screen0.scr", puzzle);
    Level::Definition world;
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
        { .id = 1, .cell = flag, .target = LevelLocation { 0, 0 } });
    writeDefinition(root / "overworld/screen1.scr", world);
    writeOverworldLayout(
        root / "overworld/layout.json",
        { .screenWidth = width,
          .screenHeight = height,
          .screens = { { 1, "screen1.scr", { } } },
          .authoredSelectorOrder = true });
}

void validateProject(const fs::path& root)
{
    const auto catalog = loadPuzzleCatalog(root);
    for (const auto& level : catalog.levels)
        for (const auto& screen : level.screens)
            (void)Level::loadFromFile(screen);
    OverworldMap::load(root / "overworld")
        .validatePuzzleSelectors(
            catalog.screenCounts(), OverworldValidationMode::Structural);
}

void installRevision(
    const fs::path& directory,
    std::string_view name,
    std::string_view progressKey,
    FreshDirectory& revision)
{
    validateProject(revision.path / "levels");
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

// Screen names need not be unique or even legal Maker draft names. Prefixing
// each imported name with its address makes editing a multi-screen level clear.
std::string draftLabel(int level, int screen, std::string_view label)
{
    const auto prefix =
        "Level " + std::to_string(level) + " Screen " + std::to_string(screen);
    const auto name = prefix + " - " + std::string(label);
    if (label.empty() || name.size() > MakerDraftStore::maxNameBytes ||
        name.back() == ' ' || name.find_first_of("/\\") != std::string::npos ||
        std::ranges::any_of(
            label, [](unsigned char c) { return c < 32 || c == 127; }))
        return prefix;
    return name;
}

using Address = std::pair<int, int>;

Json singlePuzzle(const MakerDraftStore::SavedLevel& puzzle)
{
    Json entry = { { "id", puzzle.id }, { "name", puzzle.name }, { "label", puzzle.name } };
    return { { "name", puzzle.name }, { "screens", Json::array({ entry }) } };
}

Json puzzleOrderFile(const Json& groups)
{
    return { { "format", 1 }, { "sharedPuzzles", true }, { "levels", groups } };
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

std::string puzzleOrigin(const MakerDraftStore::SavedLevel& puzzle, const std::string& library)
{
    return puzzle.importKey.empty() ? "draft/" + library + "/" + puzzle.id : puzzle.importKey;
}

Json portablePuzzleOrder(Json groups, const MakerDraftStore& shared, const fs::path& sharedRoot)
{
    const auto library = libraryIdentity(sharedRoot);
    for (auto& group : groups) {
        for (auto& member : group.at("screens")) {
            const auto saved = shared.findLevelById(member.at("id").get<std::string>());
            if (!saved) throw std::runtime_error("A campaign puzzle was deleted before it could be saved.");
            member["origin"] = puzzleOrigin(*saved, library);
        }
    }
    return puzzleOrderFile(groups);
}

std::string puzzleSource(std::string_view campaign, int level, int screen)
{
    return std::string(campaign) + "/" + std::to_string(level) + "/" + std::to_string(screen);
}

MakerDraftStore::SavedLevel importScreen(const MakerDraftStore& store, const std::string& key,
    std::string_view preferredId, std::string_view name, const fs::path& file, bool shipped)
{
    if (const auto existing = store.findImportedLevel(key)) return *existing;
    return store.importLevel(key, preferredId, name, Level::loadDefinitionFromFile(file), shipped);
}

Json importCatalog(const CampaignInfo& info, bool originalBundle, const fs::path& sharedRoot)
{
    if (info.levelsRoot.empty() || (originalBundle && !fs::is_directory(info.levelsRoot))) return Json::array();
    const MakerDraftStore shared(sharedRoot);
    const auto revisionOrder = info.levelsRoot.parent_path() / "order.json";
    const auto published = !originalBundle && fs::is_regular_file(revisionOrder)
        ? readJson(revisionOrder) : Json::object();
    if (published.value("sharedPuzzles", false)) {
        auto groups = published.at("levels");
        const auto library = libraryIdentity(sharedRoot);
        for (std::size_t l = 0; l < groups.size(); ++l) {
            auto& screens = groups[l].at("screens");
            for (std::size_t s = 0; s < screens.size(); ++s) {
                auto& member = screens[s];
                const auto id = member.at("id").get<std::string>();
                const auto origin = member.value("origin", "installed/" + info.id + "/" + id);
                auto entry = shared.findLevelById(id);
                if (entry && puzzleOrigin(*entry, library) == origin) continue;
                entry = shared.findImportedLevel(origin);
                const bool retiredLocal = origin == "draft/" + library + "/" + id && shared.levelRetired(id);
                if (!entry && !retiredLocal && !shared.importRetired(origin)) {
                    const auto file = screenFilePath(levelDirectoryPath(info.levelsRoot, static_cast<int>(l)), static_cast<int>(s));
                    entry = shared.importLevel(origin, id, member.at("name").get<std::string>(),
                        Level::loadDefinitionFromFile(file));
                    member["name"] = entry->name;
                }
                member["id"] = entry ? entry->id : "missing-" + id;
            }
        }
        return groups;
    }
    const auto source = originalBundle ? std::string("default")
        : "installed/" + info.id + "/" + pathText(info.levelsRoot.parent_path().filename());
    const auto catalog = loadPuzzleCatalog(info.levelsRoot);
    Json groups = Json::array();
    for (const auto& level : catalog.levels) {
        const int group = static_cast<int>(groups.size());
        Json screens = Json::array();
        for (const auto& file : level.screens) {
            const int index = static_cast<int>(screens.size());
            const auto& label = level.metadata.screenNames[screens.size()];
            const auto name = draftLabel(
                group, index, label.empty() ? level.metadata.name : label);
            std::string previousId;
            if (published.contains("levels"))
                previousId = published.at("levels").at(group).at("screens").at(index).at("id").get<std::string>();
            const auto saved = importScreen(shared, puzzleSource(source, group, index),
                previousId, name, file, originalBundle);
            screens.push_back({ { "id", saved.id }, { "name", saved.name }, { "label", label } });
        }
        groups.push_back(
            { { "name", level.metadata.name },
              { "screens", std::move(screens) } });
    }

    return groups;
}

OverworldDraftOverride importOverworld(const CampaignInfo& info, const Json& groups)
{
    const auto worldRoot = info.levelsRoot / "overworld";
    OverworldDraftOverride draft;
    draft.layout = loadOverworldLayout(worldRoot / "layout.json");
    std::map<Address, Level::SelectorRef> flags;
    for (const auto& screen : draft.layout->screens) {
        auto definition =
            Level::loadDefinitionFromFile(worldRoot / screen.file);
        for (const auto& flag : definition.selectors) {
            if (flag.target)
                flags.try_emplace(
                    { flag.target->level, flag.target->screen },
                    Level::SelectorRef { screen.id, flag.id });
        }
        draft.definitions.push_back({ screen.id, std::move(definition) });
    }
    for (auto& component : draft.definitions) {
        for (auto& flag : component.definition.selectors) {
            if (!flag.target) continue;
            const auto location = *flag.target;
            const auto& saved = groups.at(location.level).at("screens").at(location.screen);
            if (!draft.layout->authoredSelectorOrder && location.screen > 0) {
                const auto previous =
                    flags.find({ location.level, location.screen - 1 });
                if (previous != flags.end() &&
                    std::ranges::find(flag.prerequisites, previous->second) ==
                        flag.prerequisites.end())
                    flag.prerequisites.push_back(previous->second);
            }
            flag.draftId = saved.at("id").get<std::string>();
            flag.draftName = saved.at("name").get<std::string>();
            flag.target.reset();
        }
    }
    return draft;
}

void importProject(const CampaignInfo& info, const fs::path& directory,
    bool originalBundle, const fs::path& sharedRoot)
{
    const auto groups = importCatalog(info, originalBundle, sharedRoot);
    MakerDraftStore(directory / "maker-drafts").saveOverworld("Overworld", importOverworld(info, groups));
    atomicFile::write(directory / "order.json", puzzleOrderFile(groups).dump(2));
    atomicFile::write(
        directory / "import.json",
        Json { { "format", 1 },
               { "sharedPuzzles", true },
               { "levels", groups },
               { "revision",
                 originalBundle
                     ? ""
                     : pathText(info.levelsRoot.parent_path().filename()) } }
            .dump());
}

// Preserve the relative order and metadata of existing numbered screens. Append
// new puzzles in selector order so moving a flag does not renumber a campaign.
Json orderedPuzzles(const Json& previous, const std::vector<MakerDraftStore::SavedLevel>& saved)
{
    std::map<std::string, std::string> names;
    for (const auto& puzzle : saved)
        names.emplace(puzzle.id, puzzle.name);
    Json groups = Json::array();
    for (const auto& group : previous) {
        Json screens = Json::array();
        for (auto entry : group.at("screens")) {
            auto found = names.find(entry.at("id").get<std::string>());
            if (found == names.end()) continue;
            if (entry.at("name") != found->second) {
                entry["label"] = found->second;
                entry["name"] = found->second;
            }
            screens.push_back(std::move(entry));
            names.erase(found);
        }
        if (!screens.empty())
            groups.push_back(
                { { "name", group.at("name") },
                  { "screens", std::move(screens) } });
    }
    for (const auto& puzzle : saved)
        if (names.contains(puzzle.id)) groups.push_back(singlePuzzle(puzzle));
    return groups;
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
                if (const auto saved = store.resolveLevel(std::nullopt, flag.draftName))
                    flag.draftId = saved->id;
            }
            if (flag.draftId && seen.insert(*flag.draftId).second)
                ids.push_back(*flag.draftId);
        }
    }
    return ids;
}

using MigratedLevels = std::map<std::string, MakerDraftStore::SavedLevel>;

void migrateTargets(OverworldDraftOverride& world, const MakerDraftStore& local,
    const MigratedLevels& migrated)
{
    for (auto& screen : world.definitions) {
        for (auto& flag : screen.definition.selectors) {
            if (!flag.draftId && !flag.draftName) continue;
            const auto old = local.resolveLevel(flag.draftId, flag.draftName);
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
    auto groups = orderedPuzzles(order.at("levels"), local.listLevels());
    const auto imported = readJson(workspace / "import.json");
    std::map<std::string, Address> originalScreens;
    if (campaign == CampaignLibrary::defaultId && !bundled.empty() && imported.at("revision") == "") {
        const auto& levels = imported.at("levels");
        for (std::size_t l = 0; l < levels.size(); ++l) {
            const auto& screens = levels[l].at("screens");
            for (std::size_t s = 0; s < screens.size(); ++s)
                originalScreens.emplace(screens[s].at("id").get<std::string>(),
                    Address { static_cast<int>(l), static_cast<int>(s) });
        }
    }

    MigratedLevels migrated;
    Json aliases = Json::object();
    for (const auto& puzzle : local.listLevels()) {
        const auto definition = local.loadById(puzzle.id);
        std::optional<MakerDraftStore::SavedLevel> replacement;
        if (const auto original = originalScreens.find(puzzle.id); original != originalScreens.end()) {
            const auto [l, s] = original->second;
            const auto path = screenFilePath(levelDirectoryPath(bundled, l), s);
            if (fs::is_regular_file(path) && Level::loadDefinitionFromFile(path) == definition &&
                imported.at("levels").at(l).at("screens").at(s).at("name") == puzzle.name) {
                replacement = shared.importLevel(puzzleSource("default", l, s), {}, puzzle.name, definition, true);
            }
        }
        if (!replacement)
            replacement = shared.importLevel("workspace/" + campaign + "/" + puzzle.id,
                puzzle.id, puzzle.name, definition);
        aliases[puzzle.id] = replacement->id;
        migrated.emplace(puzzle.id, std::move(*replacement));
    }
    for (auto& group : groups) {
        for (auto& member : group.at("screens")) {
            const auto& replacement = migrated.at(member.at("id").get<std::string>());
            member["id"] = replacement.id;
            member["name"] = replacement.name;
        }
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
                if (const auto original = local.resolveLevel(journal->draftId, journal->draftName)) {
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
    atomicFile::write(staging / "order.json", puzzleOrderFile(groups).dump(2));
}

void migrateWorkspace(const fs::path& workspace, const fs::path& bundled, const MakerDraftStore& shared)
{
    const auto orderPath = workspace / "order.json";
    if (!fs::is_regular_file(orderPath)) return;
    const auto order = readJson(orderPath);
    if (order.value("sharedPuzzles", false)) return;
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
    atomicFile::write(orderPath, readJson(pending / "order.json").dump(2));
    std::error_code ignored;
    fs::remove_all(pending, ignored);
}

// Caller holds the library lock through import and any following publication.
fs::path campaignWorkspace(const fs::path& campaigns, const fs::path& bundled, const CampaignInfo& info)
{
    const auto parent = campaigns.parent_path() / "campaign-workspaces";
    const auto workspace = parent / info.id;
    const MakerDraftStore shared(campaigns.parent_path() / "maker-drafts");
    if (fs::is_regular_file(workspace / "order.json")) {
        migrateWorkspace(workspace, bundled, shared);
        return workspace;
    }
    FreshDirectory staging(parent);
    const auto sharedRoot = campaigns.parent_path() / "maker-drafts";
    const bool shipped = info.levelsRoot == bundled;
    if (!shipped && !bundled.empty()) {
        const CampaignInfo original { std::string(CampaignLibrary::defaultId), std::string(officialName), bundled, true, {} };
        (void)importCatalog(original, true, sharedRoot);
    }
    importProject(info, staging.path, shipped, sharedRoot);
    fs::rename(staging.path, workspace);
    return workspace;
}

Json publishedPuzzleOrder(
    const CampaignInfo& info,
    const fs::path& workspace,
    bool originalBundle)
{
    const auto imported = readJson(workspace / "import.json");
    const auto currentRevision = originalBundle
        ? ""
        : pathText(info.levelsRoot.parent_path().filename());
    const auto baseline = imported.at("revision") == currentRevision
        ? imported : readJson(info.levelsRoot.parent_path() / "order.json");
    auto groups = baseline.at("levels");
    if (!baseline.value("sharedPuzzles", false) && fs::is_regular_file(workspace / "shared-ids.json")) {
        const auto aliases = readJson(workspace / "shared-ids.json").at("ids");
        for (auto& group : groups) {
            for (auto& entry : group.at("screens")) {
                const auto id = entry.at("id").get<std::string>();
                // A deleted private draft can share its old ID with an unrelated global draft.
                entry["id"] = aliases.value(id, "missing-" + id);
            }
        }
    }
    return groups;
}

std::string progressKeyFor(const CampaignInfo& info, const Json& previous, const Json& next)
{
    for (std::size_t level = 0; level < previous.size(); ++level) {
        if (level >= next.size()) return freshId();
        const auto& before = previous[level].at("screens");
        const auto& after = next[level].at("screens");
        if (before.size() > after.size()) return freshId();
        for (std::size_t screen = 0; screen < before.size(); ++screen) {
            if (before[screen].at("id") != after[screen].at("id"))
                return freshId();
        }
    }
    return info.progressKey;
}

struct CampaignProject {
    Json puzzleOrder;
    std::vector<LevelMetadata> levels;
    std::vector<std::pair<fs::path, Level::Definition>> documents;
    OverworldLayout layout;

    // Compare the content that gameplay loads while the working drafts are
    // locked. A repeated publish needs neither a new revision nor disk writes.
    bool matches(const fs::path& root) const
    {
        try {
            const auto catalog = loadPuzzleCatalog(root);
            if (catalog.levels.size() != levels.size() ||
                loadOverworldLayout(root / "overworld/layout.json") != layout)
                return false;
            for (std::size_t level = 0; level < levels.size(); ++level) {
                if (catalog.levels[level].metadata != levels[level])
                    return false;
            }
            for (const auto& [file, definition] : documents) {
                if (Level::loadDefinitionFromFile(root / file) != definition)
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
        for (std::size_t level = 0; level < levels.size(); ++level)
            writeLevelMetadata(
                levelDirectoryPath(root, static_cast<int>(level)),
                levels[level]);
        writeOverworldLayout(root / "overworld/layout.json", layout);
    }
};

CampaignProject prepareProject(
    const Json& previous,
    const MakerDraftStore& store,
    OverworldDraftOverride world)
{
    OverworldMap::validateDraft(world);
    CampaignProject project;
    std::vector<MakerDraftStore::SavedLevel> puzzles;
    for (const auto& id : selectorPuzzleIds(world, store)) {
        if (auto saved = store.findLevelById(id))
            puzzles.push_back(std::move(*saved));
    }
    project.puzzleOrder = orderedPuzzles(previous, puzzles);
    const auto& groups = project.puzzleOrder;
    project.layout = std::move(*world.layout);
    project.layout.authoredSelectorOrder = true;
    std::ranges::sort(project.layout.screens, { }, &OverworldScreenSpec::id);
    std::map<std::string, LevelLocation> locations;
    for (std::size_t groupIndex = 0; groupIndex < groups.size(); ++groupIndex) {
        const int level = static_cast<int>(groupIndex);
        const auto levelDir = levelDirectoryName(level);
        const auto& group = groups[groupIndex];
        LevelMetadata metadata { .name = group.at("name").get<std::string>() };
        for (const auto& entry : group.at("screens")) {
            const auto id = entry.at("id").get<std::string>();
            const int screen = static_cast<int>(metadata.screenNames.size());
            locations.emplace(id, LevelLocation { level, screen });
            metadata.screenNames.push_back(
                entry.at("label").get<std::string>());
            const auto file = screenFilePath(levelDir, screen);
            project.documents.emplace_back(file, store.loadById(id));
        }
        project.levels.push_back(std::move(metadata));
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
    if (groups.empty())
        throw std::runtime_error("Link a saved puzzle to an overworld selector before saving the campaign for play.");
    return project;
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
    writeProject(revision.path / "levels");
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

CampaignLibrary::CampaignLibrary(
    fs::path saveDirectory,
    fs::path bundledLevelsRoot)
    : campaigns_(std::move(saveDirectory) / "campaigns")
    , bundled_(std::move(bundledLevelsRoot))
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
        std::string(defaultId), std::string(officialName), bundled_, true, { }
    };
}

CampaignInfo CampaignLibrary::get(std::string_view id) const
{
    validateCampaignId(id);
    const auto directory = campaigns_ / std::string(id);
    try {
        return infoFromManifest(
            id, directory, bundled_, campaignManifest(directory / "campaign.json", id));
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
    auto manifest = campaignManifest(path, id);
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
    if (fs::is_regular_file(workspace / "order.json")) {
        migrateWorkspace(workspace, bundled_, shared);
    } else {
        // Even a partially recovered workspace can still contain valid saved drafts.
        const MakerDraftStore local(workspace / "maker-drafts");
        for (const auto& puzzle : local.listLevels())
            shared.importLevel("workspace/" + std::string(id) + "/" + puzzle.id,
                puzzle.id, puzzle.name, local.loadById(puzzle.id));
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
        const auto puzzle = Level::loadDefinitionFromFile(root / "level0/screen0.scr");
        const auto saved = shared.listLevels();
        const auto existing = std::ranges::find_if(saved, [&](const MakerDraftStore::SavedLevel& entry) {
            return entry.importKey.starts_with("starter/") && shared.loadById(entry.id) == puzzle;
        });
        const auto starter = existing != saved.end() ? *existing :
            shared.importLevel("starter/" + pathText(root.parent_path().filename()),
                {}, "First Steps", puzzle);
        writeLevelMetadata(root / "level0", { .name = starter.name, .screenNames = { starter.name } });
        atomicFile::write(root.parent_path() / "order.json",
            portablePuzzleOrder(Json::array({ singlePuzzle(starter) }), shared, sharedRoot).dump(2));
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
        const auto project = prepareProject(Json::array(), source, world);
        project.write(root);
        atomicFile::write(root.parent_path() / "order.json", portablePuzzleOrder(project.puzzleOrder, source, sharedRoot).dump(2));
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
    if (!usesShippedLevels(official) && !fs::is_regular_file(workspaces / defaultId / "order.json")) {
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
        const auto groups = importCatalog(info, usesShippedLevels(info), sharedRoot);
        if (groups.empty()) return std::vector<std::string>{};
        auto world = importOverworld(info, groups);
        return selectorPuzzleIds(world, store);
    };
    try {
        if (fs::is_regular_file(workspace / "order.json")) {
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
    const bool originalBundle = usesShippedLevels(info);
    const auto workspace = campaignWorkspace(campaigns_, bundled_, info);
    const auto directory = campaigns_ / info.id;
    const auto drafts = workspace / "maker-drafts";
    const auto sharedRoot = campaigns_.parent_path() / "maker-drafts";
    const FileLock puzzleSnapshot(sharedRoot / ".writer.lock", "shared puzzle snapshot");
    const FileLock worldSnapshot(drafts / ".writer.lock", "campaign overworld snapshot");
    const MakerDraftStore store(sharedRoot, drafts);
    const auto previousOrder = publishedPuzzleOrder(info, workspace, originalBundle);
    const auto project = prepareProject(previousOrder, store, store.loadOverworld(overworldName));
    const auto progressKey = progressKeyFor(info, previousOrder, project.puzzleOrder);
    if (!originalBundle && progressKey == info.progressKey &&
        project.matches(info.levelsRoot))
        return info;
    FreshDirectory revision(directory / "revisions");
    project.write(revision.path / "levels");
    atomicFile::write(revision.path / "order.json",
        portablePuzzleOrder(project.puzzleOrder, store, sharedRoot).dump(2));
    installRevision(directory, info.name, progressKey, revision);
    return get(info.id);
}

} // namespace sokoban
