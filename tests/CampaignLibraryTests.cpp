#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/CampaignLibrary.hpp"
#include "engine/LevelCatalog.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerRecoveryStore.hpp"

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
    const MakerDraftStore store(workspace / "maker-drafts");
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
    const MakerDraftStore drafts(workspace / "maker-drafts");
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
    const MakerDraftStore store(workspace / "maker-drafts");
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
    const auto both = library.publish(initial);
    CHECK(both.progressKey.empty());
    const auto revisions = both.levelsRoot.parent_path().parent_path();
    const auto revisionCount = [&] {
        return std::distance(
            fs::directory_iterator(revisions), fs::directory_iterator { });
    };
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

    store.deleteLevel(first.id);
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

void checkLooseDraftAndMalformedEntries()
{
    TEST(
        "independent campaign from an unsaved overworld; damaged catalog "
        "entries");
    const ScopedTestDirectory temp("campaign-library");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_LEVELS);
    const auto first = library.create("Starter", 4, 2);
    const MakerDraftStore store(library.openWorkspace(first) / "maker-drafts");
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
    auto edited = definition;
    edited.cameraAngles =
        CameraAngles { .pitchDegrees = 42.0f, .yawDegrees = 63.0f };
    const MakerRecoverySnapshot dirty { .draftName = linked.name,
                                        .draftId = linked.id,
                                        .document = edited };
    const auto copy = library.createFromDraft("Imported", store, world, &dirty);
    CHECK(store.loadById(linked.id) == definition);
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
        edited);
    checkThrows(
        [&] { (void)library.createFromDraft("Missing", store, world); },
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
