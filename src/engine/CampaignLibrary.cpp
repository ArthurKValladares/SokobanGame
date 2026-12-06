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
    writeLevelMetadata(
        root / "level0",
        { .name = "First Steps", .screenNames = { "First Steps" } });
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

void importProject(
    const CampaignInfo& info,
    const fs::path& directory,
    bool originalBundle)
{
    const auto catalog = loadPuzzleCatalog(info.levelsRoot);
    MakerDraftStore store(directory / "maker-drafts");
    Json groups = Json::array();
    std::map<Address, MakerDraftStore::SavedLevel> targets;
    for (const auto& level : catalog.levels) {
        const int group = static_cast<int>(groups.size());
        Json screens = Json::array();
        for (const auto& file : level.screens) {
            const int index = static_cast<int>(screens.size());
            const auto& label = level.metadata.screenNames[screens.size()];
            const auto name = draftLabel(
                group, index, label.empty() ? level.metadata.name : label);
            const auto saved =
                store.save(name, Level::loadDefinitionFromFile(file));
            targets.emplace(Address { group, index }, saved);
            screens.push_back(
                { { "id", saved.id }, { "name", name }, { "label", label } });
        }
        groups.push_back(
            { { "name", level.metadata.name },
              { "screens", std::move(screens) } });
    }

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
            const auto& saved = targets.at({ location.level, location.screen });
            if (!draft.layout->authoredSelectorOrder && location.screen > 0) {
                const auto previous =
                    flags.find({ location.level, location.screen - 1 });
                if (previous != flags.end() &&
                    std::ranges::find(flag.prerequisites, previous->second) ==
                        flag.prerequisites.end())
                    flag.prerequisites.push_back(previous->second);
            }
            flag.draftId = saved.id;
            flag.draftName = saved.name;
            flag.target.reset();
        }
    }
    store.saveOverworld("Overworld", draft);
    const auto order = Json { { "format", 1 }, { "levels", groups } }.dump(2);
    atomicFile::write(directory / "order.json", order);
    atomicFile::write(
        directory / "import.json",
        Json { { "format", 1 },
               { "levels", groups },
               { "revision",
                 originalBundle
                     ? ""
                     : pathText(info.levelsRoot.parent_path().filename()) } }
            .dump());
}

// Caller holds the library lock through import and any following publication.
fs::path campaignWorkspace(const fs::path& campaigns, const CampaignInfo& info, bool originalBundle)
{
    const auto parent = campaigns.parent_path() / "campaign-workspaces";
    const auto workspace = parent / info.id;
    if (fs::is_regular_file(workspace / "order.json")) return workspace;
    FreshDirectory staging(parent);
    importProject(info, staging.path, originalBundle);
    fs::rename(staging.path, workspace);
    return workspace;
}

// Keep the original level/screen ordering and labels. A newly authored puzzle
// starts a new campaign level. Deletions close gaps in the numbered catalog.
Json orderedPuzzles(const fs::path& workspace, const MakerDraftStore& store)
{
    const auto previous = readJson(workspace / "order.json").at("levels");
    const auto saved = store.listLevels();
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
    for (const auto& puzzle : saved) {
        if (!names.contains(puzzle.id)) continue;
        Json entry = { { "id", puzzle.id },
                       { "name", puzzle.name },
                       { "label", puzzle.name } };
        groups.push_back(
            { { "name", puzzle.name }, { "screens", Json::array({ entry }) } });
    }
    return groups;
}

std::string progressKeyFor(
    const CampaignInfo& info,
    const Json& next,
    const fs::path& workspace,
    bool originalBundle)
{
    const auto imported = readJson(workspace / "import.json");
    const auto currentRevision = originalBundle
        ? ""
        : pathText(info.levelsRoot.parent_path().filename());
    const auto previous = imported.at("revision") == currentRevision
        ? imported.at("levels")
        : readJson(info.levelsRoot.parent_path() / "order.json").at("levels");
    for (std::size_t level = 0; level < previous.size(); ++level) {
        if (level >= next.size()) return freshId();
        const auto& before = previous[level].at("screens");
        const auto& after = next[level].at("screens");
        if (before.size() > after.size()) return freshId();
        for (std::size_t screen = 0; screen < before.size(); ++screen)
            if (before[screen].at("id") != after[screen].at("id"))
                return freshId();
    }
    return info.progressKey;
}

struct CampaignProject {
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
    const Json& groups,
    const MakerDraftStore& store,
    OverworldDraftOverride world,
    const MakerRecoverySnapshot* workingPuzzle = nullptr)
{
    OverworldMap::validateDraft(world);
    CampaignProject project;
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
            if (workingPuzzle && workingPuzzle->draftId == id &&
                workingPuzzle->kind() == MakerRecoveryKind::Puzzle) {
                project.documents.emplace_back(
                    file, std::get<Level::Definition>(workingPuzzle->document));
            } else {
                project.documents.emplace_back(file, store.loadById(id));
            }
        }
        project.levels.push_back(std::move(metadata));
    }
    for (auto& component : world.definitions) {
        for (auto& flag : component.definition.selectors) {
            if (flag.target)
                throw std::runtime_error(
                    "Choose a campaign puzzle for the legacy selector.");
            if (!flag.draftId && !flag.draftName) continue;
            const auto saved = store.resolveLevel(flag.draftId, flag.draftName);
            if (!saved || !locations.contains(saved->id))
                throw std::runtime_error(
                    "Selector " + std::to_string(flag.id) +
                    " on overworld screen " + std::to_string(component.screen) +
                    " references a missing campaign puzzle.");
            flag.target = locations.at(saved->id);
            flag.draftId.reset();
            flag.draftName.reset();
        }
        const auto screen = std::ranges::find(
            project.layout.screens, component.screen, &OverworldScreenSpec::id);
        project.documents.emplace_back(
            "overworld" / screen->file, std::move(component.definition));
    }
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
    });
}

CampaignInfo CampaignLibrary::createFromDraft(
    std::string_view name,
    const MakerDraftStore& source,
    const OverworldDraftOverride& world,
    const MakerRecoverySnapshot* workingPuzzle) const
{
    return createCampaign(*this, campaigns_, name, [&](const fs::path& root) {
        Json groups = Json::array();
        std::set<std::string> included;
        for (const auto& component : world.definitions) {
            for (const auto& flag : component.definition.selectors) {
                if (!flag.draftId && !flag.draftName) continue;
                const auto puzzle =
                    source.resolveLevel(flag.draftId, flag.draftName);
                if (!puzzle)
                    throw std::runtime_error(
                        "A selector points to a missing saved puzzle.");
                if (!included.insert(puzzle->id).second) continue;
                Json entry = { { "id", puzzle->id },
                               { "name", puzzle->name },
                               { "label", puzzle->name } };
                groups.push_back(
                    { { "name", puzzle->name },
                      { "screens", Json::array({ entry }) } });
            }
        }
        prepareProject(groups, source, world, workingPuzzle).write(root);
    });
}

fs::path CampaignLibrary::openWorkspace(const CampaignInfo& campaign) const
{
    const FileLock lock(campaigns_ / ".library.lock", "campaign library");
    recoverRemovals(campaigns_);
    const auto info = get(campaign.id);
    return campaignWorkspace(campaigns_, info, usesShippedLevels(info));
}

CampaignInfo CampaignLibrary::publish(
    const CampaignInfo& campaign,
    std::string_view overworldName) const
{
    const FileLock lock(campaigns_ / ".library.lock", "campaign library");
    recoverRemovals(campaigns_);
    const auto info = get(campaign.id);
    const bool originalBundle = usesShippedLevels(info);
    const auto workspace = campaignWorkspace(campaigns_, info, originalBundle);
    const auto directory = campaigns_ / info.id;
    const auto drafts = workspace / "maker-drafts";
    const FileLock snapshot(drafts / ".writer.lock", "campaign snapshot");
    const MakerDraftStore store(drafts);
    const auto groups = orderedPuzzles(workspace, store);
    const auto progressKey =
        progressKeyFor(info, groups, workspace, originalBundle);
    const auto project =
        prepareProject(groups, store, store.loadOverworld(overworldName));
    if (!originalBundle && progressKey == info.progressKey &&
        project.matches(info.levelsRoot))
        return info;
    FreshDirectory revision(directory / "revisions");
    project.write(revision.path / "levels");
    // Update the working order first. A failed publish leaves a valid working
    // order and the previous playable campaign, so publishing can be retried.
    const auto order = Json { { "format", 1 }, { "levels", groups } }.dump(2);
    atomicFile::write(revision.path / "order.json", order);
    atomicFile::write(workspace / "order.json", order);
    installRevision(directory, info.name, progressKey, revision);
    return get(info.id);
}

} // namespace sokoban
