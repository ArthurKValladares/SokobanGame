#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/CampaignLibrary.hpp"
#include "engine/LevelCatalog.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerRecoveryStore.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace {
using namespace sokoban;
namespace fs = std::filesystem;

void checkBundledRoundTrip()
{
    TEST(
        "official campaign, multi-screen levels, selectors, assets and "
        "progression");
    const ScopedTestDirectory temp("campaign-library");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_LEVELS);
    const auto official = library.get(CampaignLibrary::defaultId);
    const auto original = loadPuzzleCatalog(official.levelsRoot);
    const auto originalMap =
        OverworldMap::load(official.levelsRoot / "overworld");
    const auto workspace = library.openWorkspace(official);
    const MakerDraftStore store(temp.path() / "maker-drafts", workspace / "maker-drafts");
    CHECK(official.bundled && official.progressKey.empty());
    CHECK(library.openWorkspace(official) == workspace);
    const auto copy = library.publish(official);
    CHECK(
        copy.id == official.id && copy.levelsRoot != official.levelsRoot &&
        copy.progressKey.empty());
    const auto catalog = loadPuzzleCatalog(copy.levelsRoot);
    CHECK(catalog.screenCounts() == original.screenCounts());
    for (std::size_t i = 0; i < original.levels.size(); ++i) {
        CHECK(catalog.levels.at(i).metadata == original.levels[i].metadata);
        for (std::size_t s = 0; s < original.levels[i].screens.size(); ++s)
            CHECK(
                Level::loadDefinitionFromFile(
                    catalog.levels[i].screens.at(s)) ==
                Level::loadDefinitionFromFile(original.levels[i].screens[s]));
    }
    const auto map = OverworldMap::load(copy.levelsRoot / "overworld");
    CHECK(map.fingerprint() == originalMap.fingerprint());
    auto expectedLayout = originalMap.layout();
    expectedLayout.authoredSelectorOrder = true;
    CHECK(map.layout() == expectedLayout);
    for (const auto& old : originalMap.screens()) {
        auto rebuilt = map.screen(old.id)->definition;
        CHECK(rebuilt.selectors.size() == old.definition.selectors.size());
        for (std::size_t index = 0; index < rebuilt.selectors.size(); ++index) {
            auto& flag = rebuilt.selectors[index];
            if (flag.target && flag.target->screen > 0) {
                CHECK(
                    std::ranges::any_of(
                        flag.prerequisites, [&](const auto& ref) {
                            const auto& flags =
                                map.screen(ref.screen)->definition.selectors;
                            const auto previous = std::ranges::find(
                                flags, ref.id, &Level::ScreenSelector::id);
                            return previous != flags.end() &&
                                previous->target &&
                                previous->target->level == flag.target->level &&
                                previous->target->screen ==
                                flag.target->screen - 1;
                        }));
            }
            flag.prerequisites =
                old.definition.selectors.at(index).prerequisites;
        }
        CHECK(rebuilt == old.definition);
    }
    CHECK(library.get("default").levelsRoot == copy.levelsRoot);
    const auto retitled = library.rename(official.id, "My official maps");
    CHECK(retitled.levelsRoot == copy.levelsRoot);
    const auto republished = library.publish(official);
    CHECK(republished.levelsRoot == copy.levelsRoot && republished.name == retitled.name);
    CHECK(!store.listLevels().empty());

    CHECK(library.hasLocalChanges(official.id));
    const auto legacySave = temp.path() / "profile.json";
    std::ofstream(legacySave) << "legacy official progress";
    const auto alternateSlots = temp.path() / "campaign-progress/default/changed";
    fs::create_directories(alternateSlots);
    std::ofstream(alternateSlots / "profile.json") << "edited campaign progress";
    library.remove(official.id);
    CHECK(!library.hasLocalChanges(official.id));
    CHECK(!fs::exists(workspace) && !fs::exists(copy.levelsRoot));
    CHECK(library.list().size() == 1);
    CHECK(library.get(official.id).levelsRoot == official.levelsRoot);
    CHECK(library.get(official.id).name == official.name);
    CHECK(fs::is_regular_file(legacySave));
    CHECK(fs::is_regular_file(alternateSlots / "profile.json"));
    CHECK(fs::is_regular_file(official.levelsRoot / "overworld/layout.json"));
}

void checkRenaming()
{
    TEST("rename campaigns without changing their revisions, workspaces or play slots");
    const ScopedTestDirectory temp("campaign-library-rename");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_LEVELS);
    const auto shipped = library.shipped();
    const auto custom = library.create("Starter");
    const auto workspace = library.openWorkspace(custom);
    const MakerDraftStore drafts(temp.path() / "maker-drafts", workspace / "maker-drafts");
    const auto unfinished = drafts.save("Still editing", drafts.loadById(drafts.listLevels().at(0).id));
    const auto progress = campaignProgressDirectory(temp.path(), custom);
    fs::create_directories(progress);
    std::ofstream(progress / "profile-slot2.json") << "saved";

    CHECK(library.rename(shipped.id, shipped.name).name == shipped.name);
    CHECK(!library.hasLocalChanges(shipped.id));
    const auto official = library.rename(shipped.id, "Shipped puzzles");
    CHECK(official.id == shipped.id && official.bundled && library.usesShippedLevels(official));
    CHECK(campaignProgressDirectory(temp.path(), official) == temp.path());
    CHECK(!fs::exists(temp.path() / "campaigns/default/revisions"));
    CHECK(!fs::exists(temp.path() / "campaign-workspaces/default"));
    CHECK(library.hasLocalChanges(shipped.id));
    checkThrows([&] { (void)library.create(shipped.name); }, "reserved original title");
    checkThrows([&] { (void)library.rename(custom.id, shipped.name); }, "reserved rename");
    checkThrows([&] { (void)library.rename(custom.id, official.name); }, "duplicate rename");
    checkThrows([&] { (void)library.rename(custom.id, " "); }, "blank title");
    checkThrows([&] { (void)library.rename(custom.id, std::string(65, 'a')); }, "long title");
    checkThrows([&] { (void)library.rename("../invalid", "Changed"); }, "invalid campaign ID");
    CHECK(library.get(custom.id).name == custom.name);

    const auto retitled = library.rename(custom.id, "New title");
    CHECK(retitled.id == custom.id && retitled.levelsRoot == custom.levelsRoot);
    CHECK(retitled.progressKey == custom.progressKey && !retitled.bundled);
    CHECK(campaignProgressDirectory(temp.path(), retitled) == progress);
    CHECK(fs::is_regular_file(progress / "profile-slot2.json"));
    const CampaignLibrary reopened(temp.path(), SOKOBAN_TEST_LEVELS);
    CHECK(reopened.openWorkspace(retitled) == workspace);
    CHECK(drafts.resolveLevel(unfinished.id, unfinished.name).has_value());
    const auto campaigns = reopened.list();
    CHECK(campaigns.size() == 2);
    CHECK(campaigns.at(0).name == official.name && campaigns.at(1).name == "New title");
    CHECK(reopened.create(custom.name).id != retitled.id);

    // Force a manifest write failure. Submitting the current name has no write to fail.
    const auto temporary = temp.path() / "campaigns" / custom.id / "campaign.json.tmp";
    fs::create_directories(temporary / "occupied");
    CHECK(reopened.rename(custom.id, "New title").name == "New title");
    checkThrows([&] { (void)reopened.rename(custom.id, "Lost write"); }, "failed manifest write");
    CHECK(reopened.get(custom.id).name == "New title");
    reopened.remove(shipped.id);
    CHECK(reopened.get(shipped.id).name == shipped.name);
    CHECK(!reopened.hasLocalChanges(shipped.id));
}

void checkRemoval()
{
    TEST("remove a campaign and all of its play slots");
    const ScopedTestDirectory temp("campaign-library-removal");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_LEVELS);
    const auto chosen = library.create("First");
    const auto other = library.create("Second");
    const auto workspace = library.openWorkspace(chosen);
    const auto recovery = workspace / "maker-recovery";
    fs::create_directory(recovery);
    std::ofstream(recovery / "pending") << "draft";
    const auto otherWorkspace = library.openWorkspace(other);
    const auto progress = campaignProgressDirectory(temp.path(), chosen);
    const auto otherProgress = campaignProgressDirectory(temp.path(), other);
    fs::create_directories(progress / "older-namespace");
    fs::create_directories(otherProgress);
    std::ofstream(progress / "older-namespace/profile.json") << "old slot";
    std::ofstream(progress / "profile-slot2.json") << "current slot";
    std::ofstream(otherProgress / "profile.json") << "other save";
    const auto standalone = temp.path() / "maker-drafts";
    fs::create_directory(standalone);
    std::ofstream(standalone / "mine.level") << "unrelated draft";
    std::ofstream(temp.path() / "settings.json") << "global";

    // Recover an interrupted multi-directory move before the library opens.
    const auto journal = temp.path() / "campaigns/.removals" / chosen.id;
    fs::create_directories(journal);
    fs::rename(workspace, journal / "campaign-workspaces");
    fs::rename(progress, journal / "campaign-progress");
    const CampaignLibrary reopened(temp.path(), SOKOBAN_TEST_LEVELS);
    CHECK(!fs::exists(journal));
    CHECK(fs::is_regular_file(recovery / "pending"));
    CHECK(fs::is_regular_file(progress / "profile-slot2.json"));

    checkThrows([&] { reopened.remove("../campaign-progress"); }, "invalid deletion id");
    CHECK(reopened.get(chosen.id).levelsRoot == chosen.levelsRoot);
    // Deletion does not depend on a readable manifest or revision.
    std::ofstream(temp.path() / "campaigns" / chosen.id / "campaign.json") << "{";
    reopened.remove(chosen.id);
    reopened.remove(chosen.id);
    checkThrows([&] { (void)reopened.get(chosen.id); }, "removed campaign id");
    CHECK(!reopened.hasLocalChanges(chosen.id));
    CHECK(!fs::exists(temp.path() / "campaigns" / chosen.id));
    CHECK(!fs::exists(workspace) && !fs::exists(progress));
    CHECK(reopened.list().size() == 2);
    CHECK(fs::exists(otherWorkspace));
    CHECK(reopened.get(other.id).levelsRoot == other.levelsRoot);
    CHECK(fs::is_regular_file(otherProgress / "profile.json"));
    CHECK(fs::is_regular_file(temp.path() / "settings.json"));
    CHECK(fs::is_regular_file(standalone / "mine.level"));
    CHECK(reopened.create("First").id != chosen.id);
}

void checkAuthoring()
{
    TEST(
        "isolated campaign publication, progress identity and failed "
        "publication");
    const ScopedTestDirectory temp("campaign-library");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_LEVELS);
    const auto initial = library.create("My campaign");
    const auto defaultLayout = loadOverworldLayout(initial.levelsRoot / "overworld/layout.json");
    CHECK(defaultLayout.screenWidth == 5 && defaultLayout.screenHeight == 3);
    const auto other = library.create("Another campaign");
    CHECK(
        initial.id != other.id && !initial.bundled &&
        library.list().size() == 3);
    checkThrows(
        [&] { (void)library.create("Another campaign"); },
        "conflicting campaign name");
    checkThrows([&] { (void)library.get("../invalid"); }, "invalid ID");
    const auto workspace = library.openWorkspace(initial);
    const MakerDraftStore store(temp.path() / "maker-drafts", workspace / "maker-drafts");
    CHECK(workspace != library.openWorkspace(other));
    const auto first = store.listLevels().at(0);
    const auto puzzle = store.loadById(first.id);
    CHECK(library.publish(initial).levelsRoot == initial.levelsRoot);
    const auto added = store.save("Second", puzzle);
    auto world = store.loadOverworld("Overworld");
    auto& component = world.definitions.at(0);
    auto& flags = component.definition.selectors;
    CHECK(flags.at(0).draftId == first.id && !flags[0].target);
    flags.push_back(
        { .id = 2,
          .cell = { 3, 1, 1 },
          .draftName = added.name,
          .draftId = added.id,
          .prerequisites = { { component.screen, flags[0].id } } });
    store.saveOverworld("Overworld", world, true);
    CHECK(library.puzzleIds(initial) == (std::vector<std::string> { first.id, added.id }));
    CHECK(library.puzzleIds(other) == std::vector<std::string> { first.id });
    const auto both = library.publish(initial);
    CHECK(both.progressKey.empty());
    const auto revisions = both.levelsRoot.parent_path().parent_path();
    const auto revisionCount = [&] {
        return std::distance(
            fs::directory_iterator(revisions), fs::directory_iterator { });
    };
    // A previous Maker version could leave a manual list newer than the published
    // revision. Even an unlinked draft in that list must not renumber the playable flags.
    auto staleOrder = nlohmann::json::parse(std::ifstream(workspace / "order.json"));
    auto& staleScreen = staleOrder.at("levels").at(0).at("screens").at(0);
    const auto unlinked = store.save("Unused listed puzzle", puzzle);
    staleScreen["id"] = unlinked.id;
    staleScreen["name"] = unlinked.name;
    std::ofstream(workspace / "order.json") << staleOrder;

    const auto beforeRepeat = revisionCount();
    CHECK(library.publish(initial).levelsRoot == both.levelsRoot);
    CHECK(revisionCount() == beforeRepeat);
    auto unfinished = puzzle;
    unfinished.layers[1][1][1] = tileTypeToChar(TileType::Air);
    store.saveById(added.id, unfinished);
    checkThrows(
        [&] { (void)library.publish(initial); },
        "incomplete puzzle in a staged revision");
    CHECK(library.get(initial.id).levelsRoot == both.levelsRoot);
    CHECK(revisionCount() == beforeRepeat);
    store.saveById(added.id, puzzle);
    const auto map = OverworldMap::load(both.levelsRoot / "overworld");
    const LevelLocation secondTarget { 1, 0 };
    CHECK(
        map.screens().at(0).definition.selectors.at(1).target == secondTarget);
    CHECK(
        map.screens().at(0).definition.selectors.at(1).prerequisites ==
        flags[1].prerequisites);
    CHECK(library.get(other.id).levelsRoot == other.levelsRoot);
    store.renameLevel(added.id, "Second, renamed");
    const auto renamed = library.publish(initial);
    CHECK(renamed.progressKey == both.progressKey);
    CHECK(renamed.levelsRoot != both.levelsRoot);
    CHECK(
        loadPuzzleCatalog(renamed.levelsRoot)
            .levels.at(1)
            .metadata.screenNames.at(0) == "Second, renamed");

    flags[0].draftId = "missing-id";
    store.saveOverworld("Overworld", world, true);
    CHECK(store.findLevelById(first.id).has_value());
    const auto beforeFailure = revisionCount();
    checkThrows(
        [&] { (void)library.publish(initial); },
        "dangling selector refuses publication");
    CHECK(library.get(initial.id).levelsRoot == renamed.levelsRoot);
    CHECK(revisionCount() == beforeFailure);
    flags.erase(flags.begin());
    flags.at(0).prerequisites.clear();
    store.saveOverworld("Overworld", world, true);
    const auto changed = library.publish(initial);
    CHECK(!changed.progressKey.empty());
    CHECK(library.rename(initial.id, "Reordered puzzles").progressKey == changed.progressKey);
    CHECK(library.publish(initial).progressKey == changed.progressKey);
    CHECK(
        loadPuzzleCatalog(changed.levelsRoot).screenCounts() ==
        std::vector<int> { 1 });
    CHECK(
        loadPuzzleCatalog(both.levelsRoot).screenCounts() ==
        (std::vector<int> { 1, 1 }));
}

void checkStarterDimensions()
{
    TEST("campaign starter overworld dimensions");
    const ScopedTestDirectory temp("campaign-library-sizes");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_LEVELS);
    const std::pair<uint32_t, uint32_t> sizes[] { { 1, 1 }, { 1, 8 }, { 12, 1 }, { 9, 6 }, { 64, 64 } };
    for (const auto& [width, height] : sizes) {
        const auto name = std::to_string(width) + "x" + std::to_string(height);
        const auto campaign = library.create(name, width, height);
        const auto map = OverworldMap::load(campaign.levelsRoot / "overworld");
        CHECK(map.layout().screenWidth == width && map.layout().screenHeight == height);
        CHECK(map.level().width() == width && map.level().height() == height);
        const auto spawn = map.level().playerStarts().at(0).position;
        const auto flag = map.selectors().at(0).globalCell;
        const int distance = std::abs(spawn.x - flag.x) + std::abs(spawn.y - flag.y);
        CHECK(distance == (width == 1 && height == 1 ? 0 : 1));
        map.validatePuzzleSelectors(loadPuzzleCatalog(campaign.levelsRoot).screenCounts(), OverworldValidationMode::Production);
        const auto puzzle = Level::loadFromFile(campaign.levelsRoot / "level0/screen0.scr");
        CHECK(puzzle.width() == 5 && puzzle.height() == 3);

        const MakerDraftStore store(library.openWorkspace(campaign) / "maker-drafts");
        const auto world = store.loadOverworld("Overworld");
        CHECK(world.layout && world.layout->screenWidth == width && world.layout->screenHeight == height);
        CHECK(library.publish(campaign).levelsRoot == campaign.levelsRoot);
    }
    const auto before = library.list().size();
    const std::pair<uint32_t, uint32_t> invalidSizes[] { { 0, 3 }, { 5, 0 }, { 65, 3 }, { 5, 65 } };
    for (const auto& [width, height] : invalidSizes) {
        checkThrows([&] { (void)library.create("Invalid", width, height); }, "invalid screen size");
    }
    CHECK(library.list().size() == before);
}

void checkSharedSelectorLinks()
{
    TEST("shared draft identity, default tab and independent playable revisions");
    const ScopedTestDirectory temp("campaign-shared-selectors");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_LEVELS);
    const MakerDraftStore shared(temp.path() / "maker-drafts");
    library.preparePuzzleLibrary();
    CHECK(!library.hasLocalChanges("default"));
    const auto shippedIds = library.defaultPuzzleIds();
    CHECK(!shippedIds.empty());
    library.preparePuzzleLibrary();
    CHECK(library.defaultPuzzleIds() == shippedIds);
    CHECK(shared.listLevels().size() == shippedIds.size());
    const auto a = library.create("North");
    const auto b = library.create("South");
    const auto starterId = library.puzzleIds(a).at(0);
    CHECK(library.puzzleIds(b) == std::vector<std::string> { starterId });
    const auto original = shared.loadById(starterId);
    const auto puzzle = shared.save("Passage", original);
    const auto unused = shared.save("Loose draft", original);
    const auto official = library.shipped();
    const MakerDraftStore defaultWorld(library.openWorkspace(official) / "maker-drafts");
    auto world = defaultWorld.loadOverworld("Overworld");
    const auto originalWorld = world;
    auto& flag = world.definitions.at(0).definition.selectors.at(0);
    flag.draftId = puzzle.id;
    flag.draftName = puzzle.name;
    defaultWorld.saveOverworld("Overworld", world, true);
    const auto defaults = library.defaultPuzzleIds();
    CHECK(std::ranges::find(defaults, puzzle.id) != defaults.end());
    defaultWorld.saveOverworld("Overworld", originalWorld, true);
    CHECK(library.defaultPuzzleIds() == shippedIds);

    const MakerDraftStore north(library.openWorkspace(a) / "maker-drafts");
    const MakerDraftStore south(library.openWorkspace(b) / "maker-drafts");
    auto sharedWorld = north.loadOverworld("Overworld");
    auto& flags = sharedWorld.definitions[0].definition.selectors;
    flags.push_back({ .id = 2, .cell = {3, 1, 1}, .draftName = puzzle.name });
    flags.push_back({ .id = 3, .cell = {4, 1, 1}, .draftId = puzzle.id });
    north.saveOverworld("Overworld", sharedWorld, true);
    south.saveOverworld("Overworld", sharedWorld, true);
    CHECK(library.puzzleIds(a) == (std::vector<std::string>{starterId, puzzle.id}));
    const auto publishedA = library.publish(a);
    const auto publishedB = library.publish(b);
    CHECK(loadPuzzleCatalog(publishedA.levelsRoot).screenCounts() == (std::vector<int>{1, 1}));
    auto edited = original;
    edited.cameraAngles = CameraAngles { .pitchDegrees = 42.0f, .yawDegrees = 63.0f };
    edited.decorations.push_back({
        .model = "Decoration_cactus_small_A", .position = {1.5f, 2.5f, 1},
        .rotationDegrees = {0, 0, 90}, .scale = {1, 2, 1},
        .pointLight = Level::Decoration::PointLight { .offset = {0.5f, 0, 1}, .intensity = 3.5f },
    });
    const auto weights = GroundBlendMask::fromImage({
        .width = 1, .height = 1, .rgba = {std::byte{64}, std::byte{32}, std::byte{7}, std::byte{152}},
    });
    edited.groundSplats.push_back({
        .name = "Path", .base = "GroundGrass", .detail = "GroundRock", .mask = "GroundSplatMap",
        .paintedMask = weights,
    });
    shared.saveById(puzzle.id, edited);
    const auto revisedA = library.publish(a);
    CHECK(Level::loadDefinitionFromFile(revisedA.levelsRoot / "level1/screen0.scr") == edited);
    CHECK(Level::loadDefinitionFromFile(publishedB.levelsRoot / "level1/screen0.scr") == original);
    // Removing one of two links keeps its puzzle. Removing the last drops it on the next publish.
    flags.pop_back();
    south.saveOverworld("Overworld", sharedWorld, true);
    CHECK(loadPuzzleCatalog(library.publish(b).levelsRoot).screenCounts() == (std::vector<int>{1, 1}));
    flags.pop_back();
    south.saveOverworld("Overworld", sharedWorld, true);
    const auto revisedB = library.publish(b);
    CHECK(loadPuzzleCatalog(revisedB.levelsRoot).screenCounts() == std::vector<int>{1});
    CHECK(shared.loadById(puzzle.id) == edited);
    flags.clear();
    south.saveOverworld("Overworld", sharedWorld, true);
    CHECK(library.puzzleIds(b).empty());
    checkThrows([&] { (void)library.publish(b); }, "no linked puzzles to play");
    CHECK(library.get(b.id).levelsRoot == revisedB.levelsRoot);
    library.remove(a.id);
    library.remove(b.id);
    CHECK(shared.findLevelById(puzzle.id).has_value());
    CHECK(shared.findLevelById(unused.id).has_value());
}

void checkLegacySharedMigration()
{
    TEST("migrate private puzzle drafts, flags and journals once");
    const ScopedTestDirectory temp("campaign-legacy-shared");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_LEVELS);
    const auto campaign = library.create("Older campaign");
    const auto workspace = library.openWorkspace(campaign);
    const MakerDraftStore shared(temp.path() / "maker-drafts");
    const MakerDraftStore privateStore(workspace / "maker-drafts");
    const auto starter = shared.findLevelById(library.puzzleIds(campaign).at(0)).value();
    const auto puzzle = shared.loadById(starter.id);
    auto edited = puzzle;
    edited.cameraAngles = CameraAngles { .pitchDegrees = 35.0f, .yawDegrees = 63.0f };
    const auto local = privateStore.importLevel("fixture", starter.id, starter.name, edited);
    const auto loose = privateStore.save("Unpublished local puzzle", puzzle);
    // An old workspace can share both a name and an ID with an unrelated global draft.
    CHECK(local.id == starter.id && local.name == starter.name);
    using Json = nlohmann::json;
    const Json member = { { "name", local.name }, { "id", local.id }, { "label", "First Steps" } };
    const Json levels = Json::array({ { { "name", "First Steps" }, { "screens", Json::array({ member }) } } });
    std::ofstream(workspace / "order.json") << Json { { "format", 1 }, { "levels", levels } };
    std::ofstream(workspace / "import.json") << Json { { "format", 1 }, { "levels", levels },
        { "revision", campaign.levelsRoot.parent_path().filename().string() } };
    auto world = privateStore.loadOverworld("Overworld");
    world.definitions[0].definition.selectors[0].draftId.reset(); // Pre-stable-ID flag.
    privateStore.saveOverworld("Overworld", world, true);
    const MakerRecoveryStore recovery(workspace / "maker-recovery");
    recovery.save({ .draftName = local.name, .draftId = local.id, .document = edited });
    recovery.save({ .draftName = "Overworld", .activeScreen = 1, .document = world });

    // Fail the migration marker write after the maps and journals were converted.
    const auto blockedWrite = workspace / "order.json.tmp";
    fs::create_directories(blockedWrite / "occupied");
    library.preparePuzzleLibrary();
    CHECK(fs::is_regular_file(workspace / ".shared-migration/order.json"));
    checkThrows([&] { library.remove(campaign.id); }, "keep a workspace whose migration cannot commit");
    CHECK(fs::is_directory(workspace));
    fs::remove(blockedWrite / "occupied");
    fs::remove(blockedWrite);
    library.preparePuzzleLibrary();
    const auto ids = library.puzzleIds(campaign);
    CHECK(ids.size() == 1 && ids[0] != starter.id);
    CHECK(shared.loadById(loose.id) == puzzle);
    CHECK(shared.loadById(ids[0]) == edited);
    CHECK(shared.loadById(starter.id) == puzzle);
    CHECK(privateStore.loadOverworld("Overworld").definitions[0].definition.selectors[0].draftId == ids[0]);
    CHECK(recovery.load(MakerRecoveryKind::Puzzle)->draftId == ids[0]);
    const auto journal = recovery.load(MakerRecoveryKind::Overworld);
    CHECK(std::get<OverworldDraftOverride>(journal->document).definitions[0].definition.selectors[0].draftId == ids[0]);
    const auto published = library.publish(campaign);
    CHECK(published.progressKey.empty());
    CHECK(loadPuzzleCatalog(published.levelsRoot).screenCounts() == std::vector<int>{1});
    CHECK(Level::loadDefinitionFromFile(published.levelsRoot / "level0/screen0.scr") == edited);
    library.preparePuzzleLibrary();
    CHECK(library.puzzleIds(campaign) == ids);
    library.remove(campaign.id);
    CHECK(shared.findLevelById(ids[0]).has_value());
    CHECK(shared.findLevelById(loose.id).has_value());

    const auto unopened = library.create("Unopened legacy workspace");
    const MakerDraftStore orphaned(temp.path() / "campaign-workspaces" / unopened.id / "maker-drafts");
    const auto privateOnly = orphaned.save("Rescued draft", puzzle);
    library.remove(unopened.id);
    CHECK(shared.loadById(privateOnly.id) == puzzle);
}

void checkPortableMembership()
{
    TEST("open downloaded playable copies in an independent puzzle library");
    const ScopedTestDirectory sourceSave("campaign-membership-source"), arrivalSave("campaign-membership-arrival");
    const CampaignLibrary source(sourceSave.path(), {}), arrival(arrivalSave.path(), {});
    const auto a = source.create("First world");
    const auto b = source.create("Another world");
    const auto c = source.create("Later world");
    const auto id = source.puzzleIds(a).at(0);
    const MakerDraftStore sourceDrafts(sourceSave.path() / "maker-drafts"), shared(arrivalSave.path() / "maker-drafts");
    const auto definition = sourceDrafts.loadById(id);
    auto unrelated = definition;
    unrelated.cameraAngles = CameraAngles { .pitchDegrees = 35.0f, .yawDegrees = 63.0f };
    shared.importLevel("unrelated", id, "First Steps", unrelated);
    for (const auto& campaign : {a, b, c}) {
        const auto target = arrivalSave.path() / "campaigns" / campaign.id;
        fs::create_directories(target.parent_path());
        fs::copy(sourceSave.path() / "campaigns" / campaign.id, target, fs::copy_options::recursive);
    }
    const auto importedId = arrival.puzzleIds(a).at(0);
    CHECK(importedId != id && shared.loadById(importedId) == definition && shared.loadById(id) == unrelated);
    CHECK(arrival.puzzleIds(b) == std::vector<std::string> {importedId});
    const MakerDraftStore localWorld(arrival.openWorkspace(a) / "maker-drafts");
    CHECK(localWorld.loadOverworld("Overworld").definitions[0].definition.selectors[0].draftId == importedId);
    CHECK(arrival.publish(a).progressKey.empty());
    shared.deleteLevel(importedId);
    const auto missing = arrival.puzzleIds(c).at(0);
    CHECK(!shared.findLevelById(missing));
    checkThrows([&] { (void)arrival.publish(c); }, "deleted portable member stays missing");
    CHECK(shared.loadById(id) == unrelated);
}

void checkLooseDraftAndMalformedEntries()
{
    TEST(
        "independent campaign from an unsaved overworld; damaged catalog "
        "entries");
    const ScopedTestDirectory temp("campaign-library");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_LEVELS);
    const auto first = library.create("Starter", 4, 2);
    const MakerDraftStore store(temp.path() / "maker-drafts", library.openWorkspace(first) / "maker-drafts");
    const auto linked = store.listLevels().at(0);
    const auto definition = store.loadById(linked.id);
    store.save("Unused", definition);
    auto world = store.loadOverworld("Overworld");
    auto& original = world.definitions[0];
    auto neighbor = original;
    neighbor.screen = 2;
    neighbor.definition.layers[1][1][1] = tileTypeToChar(TileType::Air);
    neighbor.definition.selectors[0].prerequisites = {
        { original.screen, original.definition.selectors[0].id }
    };
    world.layout->screens.push_back({ 2, "screen2.scr", { 1, 0 } });
    world.definitions.push_back(neighbor);
    const auto copy = library.createFromDraft("Imported", world);
    CHECK(store.loadById(linked.id) == definition);
    CHECK(library.puzzleIds(copy) == std::vector<std::string> { linked.id });
    store.deleteLevel(linked.id);
    CHECK(
        loadPuzzleCatalog(copy.levelsRoot).screenCounts() ==
        std::vector<int> { 1 });
    const auto map = OverworldMap::load(copy.levelsRoot / "overworld");
    CHECK(map.layout().screenWidth == 4 && map.layout().screenHeight == 2);
    CHECK(map.selectors().size() == 2);
    CHECK(map.selectors()[0].target == map.selectors()[1].target);
    CHECK(map.selectors()[1].prerequisites.size() == 1);
    CHECK(
        Level::loadDefinitionFromFile(copy.levelsRoot / "level0/screen0.scr") ==
        definition);
    checkThrows(
        [&] { (void)library.createFromDraft("Missing", world); },
        "broken draft reference");
    CHECK(library.list().size() == 3);
    fs::create_directories(temp.path() / "campaigns/default");
    std::ofstream(temp.path() / "campaigns/default/campaign.json") << "{";
    std::ofstream(temp.path() / "campaigns" / first.id / "campaign.json")
        << "{";
    CHECK(library.get("default").levelsRoot == library.shipped().levelsRoot);
    CHECK(library.list().size() == 2);
    CHECK(!library.create("New").id.empty());
}
} // namespace

int main()
{
    try {
        checkBundledRoundTrip();
        checkAuthoring();
        checkSharedSelectorLinks();
        checkLegacySharedMigration();
        checkPortableMembership();
        checkStarterDimensions();
        checkLooseDraftAndMalformedEntries();
        checkRemoval();
        checkRenaming();
    } catch (const std::exception& error) {
        std::cerr << currentTest << ": " << error.what() << '\n';
        return 1;
    }
    return failures == 0 ? 0 : 1;
}
