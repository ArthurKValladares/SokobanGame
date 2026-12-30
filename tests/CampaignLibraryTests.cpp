#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/CampaignLibrary.hpp"
#include "engine/AtomicFile.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/PuzzleAssetAssociations.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerRecoveryStore.hpp"
#include "engine/TileTypes.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <utility>

namespace {
using namespace sokoban;
namespace fs = std::filesystem;

std::map<fs::path, std::string> fileContents(const fs::path& root)
{
    std::map<fs::path, std::string> contents;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (!entry.is_regular_file()) continue;
        std::ifstream stream(entry.path(), std::ios::binary);
        contents.emplace(entry.path().lexically_relative(root),
            std::string(std::istreambuf_iterator<char>(stream), {}));
    }
    return contents;
}

void checkOfficialSourcePublication()
{
    TEST("publish an official Maker workspace into source and a playable mirror");
    const ScopedTestDirectory temp("official-campaign-source");
    const auto source = temp.path() / "source";
    const auto runtime = temp.path() / "runtime";
    const auto saves = temp.path() / "saves";
    const CampaignLibrary seed(temp.path() / "seed", {});
    const auto starter = seed.create("Small source fixture");
    fs::copy(starter.contentRoot, source, fs::copy_options::recursive);
    fs::copy(source, runtime, fs::copy_options::recursive);
    std::ofstream(source / "puzzles/puzzle0.json", std::ios::app) << "\n  \n";
    std::ofstream(source / "overworld/layout.json", std::ios::app) << "\n  \n";
    fs::create_directory(source / "Deleted");
    std::ofstream(source / "Deleted/notes.txt") << "Archived project notes";
    std::ofstream(source / "notes.txt") << "Developer notes";
    const auto originalFiles = fileContents(source);

    const CampaignLibrary library(saves, runtime);
    const auto official = library.shipped();
    const auto workspace = library.openWorkspace(official);
    const MakerDraftStore drafts(saves / "maker-drafts", workspace / "maker-drafts");
    const auto starterId = library.puzzleIds(official).at(0);
    const auto custom = library.create("Local campaign");
    checkThrows([&] { library.publishToSource(custom, source, runtime); }, "custom campaign source publication");
    CHECK(fileContents(source) == originalFiles);

    auto edited = drafts.loadById(starterId);
    edited.cameraAngles = CameraAngles { .pitchDegrees = 35, .yawDegrees = 63 };
    drafts.saveById(starterId, edited);
    const auto added = drafts.save("Upper room", edited);
    auto world = drafts.loadOverworld("Overworld");
    auto& flags = world.definitions.at(0).definition.selectors;
    const auto origin = world.definitions.at(0).screen;
    flags.push_back({ .id = 2, .cell = {3, 1, 1}, .draftId = added.id,
        .prerequisites = { {origin, flags.front().id} } });
    drafts.saveOverworld("Overworld", world, true);
    library.publishToSource(official, source, runtime);
    for (const auto& root : {source, runtime}) {
        const auto catalog = loadPuzzleCatalog(root);
        CHECK((catalog.ids() == std::vector<PuzzleId>{{0}, {1}}));
        CHECK(catalog.puzzles.at(1).name == added.name);
        CHECK(Puzzle::loadDefinitionFromFile(catalog.puzzles.at(0).path) == edited);
        const auto published = OverworldMap::load(root / "overworld");
        CHECK(published.selectors().at(0).target == PuzzleId{0});
        CHECK(published.selectors().at(1).target == PuzzleId{1});
        CHECK(published.screen(origin)->definition.selectors.at(1).prerequisites == flags[1].prerequisites);
    }
    CHECK(library.get(official.id).contentRoot == runtime);
    const auto goodSource = fileContents(source);
    const auto goodRuntime = fileContents(runtime);
    for (const auto* file : {"puzzles/puzzle0.json", "overworld/layout.json", "Deleted/notes.txt", "notes.txt"})
        CHECK(goodSource.at(file) == originalFiles.at(file));
    library.publishToSource(official, source, runtime);
    CHECK(fileContents(source) == goodSource);

    // A later incomplete linked draft cannot replace either playable tree.
    auto incomplete = edited;
    incomplete.layers.at(1).at(1).at(1) = tileTypeToChar(TileType::Air);
    drafts.saveById(added.id, incomplete);
    checkThrows([&] { library.publishToSource(official, source, runtime); }, "invalid linked puzzle");
    CHECK(fileContents(source) == goodSource);
    CHECK(fileContents(runtime) == goodRuntime);
    drafts.saveById(added.id, edited);
    flags.pop_back();
    drafts.saveOverworld("Overworld", world, true);
    library.publishToSource(official, source, runtime);
    CHECK(!fs::exists(source / "puzzles/puzzle1.scr"));
    CHECK(!fs::exists(source / "puzzles/puzzle1.json"));
    CHECK(!fs::exists(runtime / "puzzles/puzzle1.scr"));
    CHECK(drafts.findPuzzleById(added.id).has_value());

    // A new author opens the published package without the first author's library.
    const auto freshSaves = temp.path() / "fresh";
    const CampaignLibrary reopened(freshSaves, runtime);
    const auto freshOfficial = reopened.shipped();
    const MakerDraftStore fresh(freshSaves / "maker-drafts", reopened.openWorkspace(freshOfficial) / "maker-drafts");
    CHECK(fresh.loadById(reopened.puzzleIds(freshOfficial).at(0)) == edited);
    auto freshWorld = fresh.loadOverworld("Overworld");
    const auto next = fresh.save("Another room", edited);
    freshWorld.definitions.at(0).definition.selectors.push_back({ .id = 3, .cell = {4, 1, 1}, .draftId = next.id });
    fresh.saveOverworld("Overworld", freshWorld, true);
    reopened.publishToSource(freshOfficial, source, runtime);
    const auto installed = OverworldMap::load(runtime / "overworld");
    CHECK(installed.selectors().at(0).target == PuzzleId{0});
    CHECK(installed.selectors().at(1).target && installed.selectors().at(1).target != PuzzleId{1});
    CHECK(installed.selectors().at(1).target != PuzzleId{0});
}

void checkRepositoryPuzzleRecovery()
{
    TEST("recover repository puzzle archives into shared drafts and retain the official puzzle ID");
    const ScopedTestDirectory temp("repository-puzzle-archive");
    const auto source = temp.path() / "repo/campaign";
    const auto runtime = temp.path() / "game/assets/campaign";
    const auto saves = temp.path() / "saves";
    fs::create_directories(source.parent_path() / "assets");
    fs::create_directories(runtime.parent_path());
    const CampaignLibrary seed(temp.path() / "seed", {});
    fs::copy(seed.create("Fixture").contentRoot, source, fs::copy_options::recursive);
    constexpr PuzzleId id{97};
    std::ofstream(source / "campaign.json") << R"({"format":1,"name":"Official Campaign","highestPuzzleId":97})";
    fs::copy(source, runtime, fs::copy_options::recursive);
    const auto archived = puzzleFilePath(source / "Deleted", id);
    fs::create_directories(archived.parent_path());
    fs::copy_file(puzzleFilePath(source, {0}), archived);
    writePuzzleMetadata(archived, "Garden", {});
    writeDeletedPuzzleAssetAssociations(archived, {
        .puzzle = id, .splatMaps = {{.name = "GroundSplatMapPuzzle97", .path = "textures/garden.png"}},
        .music = AssetManifest::MusicTrack{.puzzle = id.value, .file = "audio/garden.ogg"}});

    const CampaignLibrary library(saves, runtime);
    const auto official = library.shipped();
    const auto workspace = library.openWorkspace(official);
    const MakerDraftStore drafts(saves / "maker-drafts", workspace / "maker-drafts");
    auto world = drafts.loadOverworld("Overworld");
    const auto original = world.definitions.front().definition.selectors.front();
    auto& flag = world.definitions.front().definition.selectors.front();
    const auto unrelated = drafts.save("Garden", drafts.loadById(*original.draftId));
    CHECK(library.archivedPuzzles(source).at(0).id == id);
    const auto recovered = library.restoreArchivedPuzzle(source, id);
    CHECK(recovered.id != unrelated.id && recovered.name != unrelated.name);
    CHECK(recovered.soundtrack == id);
    auto edited = drafts.loadById(recovered.id);
    edited.cameraAngles = CameraAngles{.pitchDegrees = 32, .yawDegrees = 61};
    drafts.saveById(recovered.id, edited);
    CHECK(library.restoreArchivedPuzzle(source, id).id == recovered.id);
    CHECK(drafts.loadById(recovered.id) == edited);
    CHECK(fs::is_regular_file(archived));
    flag.draftId = recovered.id;
    flag.draftName.reset();
    drafts.saveOverworld("Overworld", world, true);
    const auto local = library.publish(official);
    CHECK(OverworldMap::load(local.contentRoot / "overworld").selectors().front().target == id);
    // A missing manifest must roll back the archive and all campaign changes.
    const auto before = fileContents(source);
    checkThrows([&] { library.publishToSource(official, source, runtime); }, "missing legacy asset manifest");
    CHECK(fileContents(source) == before);
    const auto manifest = source.parent_path() / "assets/manifest.json";
    std::ofstream(manifest) << R"({
        "format":1, "textures":[],
        "models":[{"name":"Hero","path":"hero.glb","geometry":"skinned","role":"player"}],
        "animations":[
            {"name":"Idle","path":"hero.glb","role":"player-idle"},
            {"name":"Move","path":"hero.glb","role":"player-move"},
            {"name":"Push","path":"hero.glb","role":"player-push"},
            {"name":"Death","path":"hero.glb","role":"player-death"},
            {"name":"DeadIdle","path":"hero.glb","role":"player-dead-idle"}]
    })";
    library.publishToSource(official, source, runtime);
    for (const auto& root : {source, runtime}) {
        CHECK(OverworldMap::load(root / "overworld").selectors().front().target == id);
        CHECK(Puzzle::loadDefinitionFromFile(puzzleFilePath(root, id)) == edited);
    }
    CHECK(!fs::exists(archived));
    CHECK(!readDeletedPuzzleAssetAssociations(archived));
    for (const auto& path : {manifest, runtime.parent_path() / "manifest.json"}) {
        const auto assets = capturePuzzleAssetAssociations(path, id);
        CHECK(assets.music && assets.music->file == "audio/garden.ogg");
        CHECK(assets.splatMaps.size() == 1);
    }
    drafts.deletePuzzle(recovered.id);
    library.preparePuzzleLibrary();
    CHECK(drafts.puzzleRetired(recovered.id));
    CHECK(drafts.restoreArchivedPuzzle(recovered.id).id == recovered.id);

    flag = original;
    drafts.saveOverworld("Overworld", world, true);
    library.publishToSource(official, source, runtime);
    CHECK(fs::is_regular_file(archived));
    // Recover a deleted local draft from the repository with its existing selector identity.
    drafts.deletePuzzle(recovered.id);
    writeDeletedPuzzleAssetAssociations(archived, {.puzzle = {23}});
    checkThrows([&] { (void)library.restoreArchivedPuzzle(source, id); }, "inconsistent archived asset sidecar");
    CHECK(drafts.puzzleRetired(recovered.id));
    removeDeletedPuzzleAssetAssociations(archived);
    const auto previous = fileContents(workspace).at("source-publication.json");
    for (unsigned successfulWrites : {0U, 1U}) {
        atomicFile::failWriteAfterForTesting(successfulWrites, std::errc::permission_denied);
        checkThrows([&] { (void)library.restoreArchivedPuzzle(source, id); }, "failed binding or draft write");
        CHECK(drafts.puzzleRetired(recovered.id));
        CHECK(fileContents(workspace).at("source-publication.json") == previous);
    }
    CHECK(library.restoreArchivedPuzzle(source, id).id == recovered.id);
    CHECK(drafts.loadById(recovered.id) == edited);
    library.purgeArchivedPuzzle(source, id);
    CHECK(!fs::exists(archived));
    CHECK(fs::is_regular_file(source / "Deleted/retired/97"));
    CHECK(drafts.findPuzzleById(recovered.id).has_value());
    CHECK(drafts.findPuzzleById(unrelated.id) == unrelated);
    checkThrows([&] { (void)library.restoreArchivedPuzzle(source, id); }, "permanently purged archive");
    flag.draftId = recovered.id;
    flag.draftName.reset();
    drafts.saveOverworld("Overworld", world, true);
    library.publishToSource(official, source, runtime);
    CHECK(OverworldMap::load(source / "overworld").selectors().front().target->value > id.value);
    CHECK(!fs::exists(puzzleFilePath(source, id)));
}

void checkAlternatingOfficialPublications()
{
    TEST("official puzzle identities survive alternating repository and local saves");
    const ScopedTestDirectory temp("official-campaign-publication-ids");
    const auto source = temp.path() / "source";
    const auto runtime = temp.path() / "runtime";
    const auto saves = temp.path() / "saves";
    const CampaignLibrary seed(temp.path() / "seed", {});
    const auto starter = seed.create("Fixture");
    fs::copy(starter.contentRoot, source, fs::copy_options::recursive);
    fs::copy(source, runtime, fs::copy_options::recursive);

    const CampaignLibrary library(saves, runtime);
    const auto official = library.shipped();
    const MakerDraftStore drafts(saves / "maker-drafts", library.openWorkspace(official) / "maker-drafts");
    auto world = drafts.loadOverworld("Overworld");
    auto& flag = world.definitions.at(0).definition.selectors.at(0);
    const auto board = drafts.loadById(flag.draftId.value());
    const auto a = drafts.save("Source A", board);
    const auto b = drafts.save("Local B", board);
    const auto c = drafts.save("Source C", board);
    auto attach = [&](const MakerDraftStore::SavedPuzzle& puzzle) {
        flag.draftId = puzzle.id;
        flag.draftName.reset();
        drafts.saveOverworld("Overworld", world, true);
    };
    auto target = [](const fs::path& root) {
        return OverworldMap::load(root / "overworld").selectors().at(0).target.value();
    };

    const auto originalId = target(source);
    attach(a);
    library.publishToSource(official, source, runtime);
    const auto aId = target(source);
    CHECK(aId != originalId);
    attach(b);
    const auto bId = target(library.publish(official).contentRoot);
    CHECK(bId != aId && bId != originalId);
    attach(c);
    library.publishToSource(official, source, runtime);
    const auto cId = target(source);
    CHECK(cId != bId && cId != aId && cId != originalId);

    attach(b);
    library.publishToSource(official, source, runtime);
    CHECK(target(source) == bId);
    attach(a);
    CHECK(target(library.publish(official).contentRoot) == aId);
}

void checkBundledRoundTrip()
{
    TEST(
        "official campaign, independent puzzles, selectors, assets and "
        "progression");
    const ScopedTestDirectory temp("campaign-library");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_CAMPAIGN);
    const auto official = library.get(CampaignLibrary::defaultId);
    const auto original = loadPuzzleCatalog(official.contentRoot);
    const auto originalMap =
        OverworldMap::load(official.contentRoot / "overworld");
    CHECK(originalMap.startScreen() == 1);
    const auto workspace = library.openWorkspace(official);
    const MakerDraftStore store(temp.path() / "maker-drafts", workspace / "maker-drafts");
    CHECK(official.bundled && official.progressKey.empty());
    CHECK(library.openWorkspace(official) == workspace);
    const auto copy = library.publish(official);
    CHECK(
        copy.id == official.id && copy.contentRoot != official.contentRoot &&
        copy.progressKey.empty());
    const auto catalog = loadPuzzleCatalog(copy.contentRoot);
    CHECK(catalog.ids() == original.ids());
    for (const auto& puzzle : original.puzzles) {
        const auto* exported = catalog.find(puzzle.id);
        CHECK(exported && exported->name == puzzle.name && exported->soundtrack == puzzle.soundtrack);
        CHECK(exported && Puzzle::loadDefinitionFromFile(exported->path) == Puzzle::loadDefinitionFromFile(puzzle.path));
    }
    const auto map = OverworldMap::load(copy.contentRoot / "overworld");
    CHECK(map.fingerprint() == originalMap.fingerprint());
    CHECK(map.layout() == originalMap.layout());
    for (const auto& old : originalMap.screens())
        CHECK(map.screen(old.id)->definition == old.definition);
    CHECK(library.get("default").contentRoot == copy.contentRoot);
    const auto retitled = library.rename(official.id, "My official maps");
    CHECK(retitled.contentRoot == copy.contentRoot);
    const auto republished = library.publish(official);
    CHECK(republished.contentRoot == copy.contentRoot && republished.name == retitled.name);
    CHECK(!store.listPuzzles().empty());

    const auto restoredTitle = library.rename(official.id, official.name);
    const auto checkout = temp.path() / "checkout/campaign";
    fs::create_directories(checkout.parent_path());
    fs::copy(official.contentRoot, checkout, fs::copy_options::recursive);
    auto expectedFiles = fileContents(checkout);
    library.publishToSource(restoredTitle, checkout);
    CHECK(fileContents(checkout) == expectedFiles);
    const auto& first = original.puzzles.at(0);
    const auto draft = store.findImportedPuzzle("default/puzzle/" + std::to_string(first.id.value)).value();
    auto edited = store.loadById(draft.id);
    edited.cameraAngles = edited.cameraAngles ? std::nullopt : std::optional{CameraAngles{}};
    store.saveById(draft.id, edited);
    library.publishToSource(restoredTitle, checkout);
    const auto changedFile = first.path.lexically_relative(official.contentRoot);
    auto actualFiles = fileContents(checkout);
    CHECK(actualFiles.at(changedFile) != expectedFiles.at(changedFile));
    CHECK(Puzzle::loadDefinitionFromFile(checkout / changedFile) == edited);
    actualFiles.erase(changedFile);
    expectedFiles.erase(changedFile);
    CHECK(actualFiles == expectedFiles);

    CHECK(library.hasLocalChanges(official.id));
    const auto legacySave = temp.path() / "profile.json";
    std::ofstream(legacySave) << "legacy official progress";
    const auto alternateSlots = temp.path() / "campaign-progress/default/changed";
    fs::create_directories(alternateSlots);
    std::ofstream(alternateSlots / "profile.json") << "edited campaign progress";
    library.remove(official.id);
    CHECK(!library.hasLocalChanges(official.id));
    CHECK(!fs::exists(workspace) && !fs::exists(copy.contentRoot));
    CHECK(library.list().size() == 1);
    CHECK(library.get(official.id).contentRoot == official.contentRoot);
    CHECK(library.get(official.id).name == official.name);
    CHECK(fs::is_regular_file(legacySave));
    CHECK(fs::is_regular_file(alternateSlots / "profile.json"));
    CHECK(fs::is_regular_file(official.contentRoot / "overworld/layout.json"));
}

void checkConcurrentSourcePuzzleEdits()
{
    TEST("repository publishing preserves independent puzzle edits and rejects conflicting edits atomically");
    const ScopedTestDirectory temp("official-source-conflicts");
    const auto source = temp.path() / "source";
    const auto runtime = temp.path() / "runtime";
    const auto saves = temp.path() / "saves";
    const CampaignLibrary seed(temp.path() / "seed", {});
    fs::copy(seed.create("Two rooms").contentRoot, source, fs::copy_options::recursive);
    const auto writeBoard = [](const fs::path& path, const Puzzle::Definition& board) {
        std::ofstream output(path);
        for (const auto& line : Puzzle::serializeDefinition(board)) output << line << '\n';
    };
    const auto first = puzzleFilePath(source, {0});
    const auto second = puzzleFilePath(source, {1});
    fs::copy_file(first, second);
    writePuzzleName(second, "Second room");
    const auto map = OverworldMap::load(source / "overworld");
    const auto& screen = map.screens().at(0);
    auto world = screen.definition;
    world.selectors.push_back({ .id = 2, .cell = {3, 1, 1}, .target = PuzzleId{1} });
    writeBoard(source / "overworld" / screen.file, world);
    fs::copy(source, runtime, fs::copy_options::recursive);

    const CampaignLibrary library(saves, runtime);
    const auto official = library.shipped();
    const MakerDraftStore drafts(saves / "maker-drafts", library.openWorkspace(official) / "maker-drafts");
    const auto draftId = library.puzzleIds(official).at(0);
    auto makerEdit = drafts.loadById(draftId);
    makerEdit.cameraAngles = CameraAngles{35, 63};
    drafts.saveById(draftId, makerEdit);
    auto externalEdit = Puzzle::loadDefinitionFromFile(second);
    externalEdit.cameraAngles = CameraAngles{42, 51};
    writeBoard(second, externalEdit);
    library.publishToSource(official, source, runtime);
    for (const auto& root : {source, runtime}) {
        CHECK(Puzzle::loadDefinitionFromFile(puzzleFilePath(root, {0})) == makerEdit);
        CHECK(Puzzle::loadDefinitionFromFile(puzzleFilePath(root, {1})) == externalEdit);
    }

    auto conflict = makerEdit;
    conflict.cameraAngles = CameraAngles{48, 70};
    writeBoard(first, conflict);
    makerEdit.cameraAngles = CameraAngles{39, 36};
    drafts.saveById(draftId, makerEdit);
    drafts.renamePuzzle(draftId, "Workshop");
    const auto sourceBefore = fileContents(source);
    const auto runtimeBefore = fileContents(runtime);
    std::string diagnostic;
    try {
        library.publishToSource(official, source, runtime);
    } catch (const std::runtime_error& error) {
        diagnostic = error.what();
    }
    CHECK(diagnostic.find("puzzles/puzzle0.scr") != std::string::npos);
    CHECK(fileContents(source) == sourceBefore);
    CHECK(fileContents(runtime) == runtimeBefore);

    fs::copy_file(puzzleFilePath(runtime, {0}), first, fs::copy_options::overwrite_existing);
    library.publishToSource(official, source, runtime);
    for (const auto& root : {source, runtime}) {
        CHECK(loadPuzzleCatalog(root).puzzles.at(0).name == "Workshop");
        CHECK(Puzzle::loadDefinitionFromFile(puzzleFilePath(root, {0})) == makerEdit);
        CHECK(Puzzle::loadDefinitionFromFile(puzzleFilePath(root, {1})) == externalEdit);
    }
}

void checkArchivedSourceScreen()
{
    TEST("restore an archived repository screen with its selector, edit it, and publish it again");
    const ScopedTestDirectory temp("official-archived-screen");
    const auto source = temp.path() / "source";
    const auto runtime = temp.path() / "runtime";
    const auto saves = temp.path() / "saves";
    const CampaignLibrary seed(temp.path() / "seed", {});
    fs::copy(seed.create("Fixture").contentRoot, source, fs::copy_options::recursive);
    fs::copy(source, runtime, fs::copy_options::recursive);
    const auto archive = source / "overworld/Deleted/screen12.scr";
    fs::create_directories(archive.parent_path());
    auto original = Puzzle::loadDefinitionFromFile(source / "overworld/screen1.scr");
    original.layers[1][1][1] = tileTypeToChar(TileType::Air);
    const auto writeArchive = [&](const Puzzle::Definition& board) {
        std::ofstream output(archive);
        for (const auto& line : Puzzle::serializeDefinition(board)) output << line << '\n';
    };
    writeArchive(original);
    std::ofstream(archive.parent_path() / "notes.txt") << "retained";
    const CampaignLibrary library(saves, runtime);
    const auto info = library.shipped();
    const MakerDraftStore store(saves / "maker-drafts", library.openWorkspace(info) / "maker-drafts");
    auto world = store.loadOverworld("Overworld");
    std::ofstream(archive.parent_path() / "screen13.scr") << "unreadable board";
    CHECK(library.archivedOverworldScreenIds(source) == (std::vector<OverworldScreenId>{12, 13}));
    auto archived = library.loadArchivedOverworldScreen(source, 12);
    const auto& flag = archived.definition.selectors.at(0);
    CHECK(!flag.target && flag.draftId == world.definitions.at(0).definition.selectors.at(0).draftId);
    const OverworldScreenSpec restoredSlot{12, "screen12.scr", {-1, 0}};
    world.layout->screens.push_back(restoredSlot);
    world.definitions.push_back(archived);
    world.definitions.back().definition.cameraAngles = CameraAngles{35, 50};
    store.saveOverworld("Overworld", world, true);
    const auto local = library.publish(info);
    CHECK(OverworldMap::load(local.contentRoot / "overworld").screen(12)->slot == restoredSlot.slot);
    CHECK(fs::is_regular_file(archive) && !fs::exists(source / "overworld/screen12.scr"));

    auto externallyEdited = original;
    externallyEdited.cameraAngles = CameraAngles{40, 75};
    writeArchive(externallyEdited);
    const auto before = fileContents(source);
    checkThrows([&] { library.publishToSource(info, source, runtime); }, "archive changed after restore");
    CHECK(fileContents(source) == before && !fs::exists(runtime / "overworld/screen12.scr"));
    writeArchive(original);
    library.publishToSource(info, source, runtime);
    CHECK(!fs::exists(archive));
    CHECK(fs::is_regular_file(archive.parent_path() / "notes.txt"));
    CHECK(OverworldMap::load(runtime / "overworld").screen(12)->definition.cameraAngles ==
        world.definitions.back().definition.cameraAngles);

    world.archivedScreens.push_back(world.definitions.back());
    world.definitions.pop_back();
    world.layout->screens.pop_back();
    store.saveOverworld("Overworld", world, true);
    library.publishToSource(info, source, runtime);
    CHECK(fs::exists(archive) && !fs::exists(runtime / "overworld/screen12.scr"));
    world.layout->screens.push_back(restoredSlot);
    world.definitions.push_back(world.archivedScreens.front());
    world.archivedScreens.clear();
    store.saveOverworld("Overworld", world, true);
    library.publishToSource(info, source, runtime);
    CHECK(!fs::exists(archive) && fs::exists(runtime / "overworld/screen12.scr"));
}

void checkRenaming()
{
    TEST("rename campaigns without changing their revisions, workspaces or play slots");
    const ScopedTestDirectory temp("campaign-library-rename");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_CAMPAIGN);
    const auto shipped = library.shipped();
    const auto custom = library.create("Starter");
    const auto workspace = library.openWorkspace(custom);
    const MakerDraftStore drafts(temp.path() / "maker-drafts", workspace / "maker-drafts");
    const auto unfinished = drafts.save("Still editing", drafts.loadById(library.puzzleIds(custom).at(0)));
    const auto progress = campaignProgressDirectory(temp.path(), custom);
    fs::create_directories(progress);
    std::ofstream(progress / "profile-slot2.json") << "saved";

    CHECK(library.rename(shipped.id, shipped.name).name == shipped.name);
    CHECK(!library.hasLocalChanges(shipped.id));
    const auto official = library.rename(shipped.id, "Shipped puzzles");
    CHECK(official.id == shipped.id && official.bundled && library.usesShippedPuzzles(official));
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
    CHECK(retitled.id == custom.id && retitled.contentRoot == custom.contentRoot);
    CHECK(retitled.progressKey == custom.progressKey && !retitled.bundled);
    CHECK(campaignProgressDirectory(temp.path(), retitled) == progress);
    CHECK(fs::is_regular_file(progress / "profile-slot2.json"));
    const CampaignLibrary reopened(temp.path(), SOKOBAN_TEST_CAMPAIGN);
    CHECK(reopened.openWorkspace(retitled) == workspace);
    CHECK(drafts.resolvePuzzle(unfinished.id, unfinished.name).has_value());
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
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_CAMPAIGN);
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
    const CampaignLibrary reopened(temp.path(), SOKOBAN_TEST_CAMPAIGN);
    CHECK(!fs::exists(journal));
    CHECK(fs::is_regular_file(recovery / "pending"));
    CHECK(fs::is_regular_file(progress / "profile-slot2.json"));

    checkThrows([&] { reopened.remove("../campaign-progress"); }, "invalid deletion id");
    CHECK(reopened.get(chosen.id).contentRoot == chosen.contentRoot);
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
    CHECK(reopened.get(other.id).contentRoot == other.contentRoot);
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
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_CAMPAIGN);
    const auto initial = library.create("My campaign");
    const auto defaultLayout = loadOverworldLayout(initial.contentRoot / "overworld/layout.json");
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
    const auto first = store.findPuzzleById(library.puzzleIds(initial).at(0)).value();
    const auto puzzle = store.loadById(first.id);
    CHECK(library.publish(initial).contentRoot == initial.contentRoot);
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
    const auto revisions = both.contentRoot.parent_path().parent_path();
    const auto revisionCount = [&] {
        return std::distance(
            fs::directory_iterator(revisions), fs::directory_iterator { });
    };
    // A previous Maker version could leave a manual list newer than the published
    // revision. Even an unlinked draft in that list must not renumber the playable flags.
    auto staleOrder = nlohmann::json::parse(std::ifstream(workspace / "puzzles.json"));
    auto& staleScreen = staleOrder.at("puzzles").at(0);
    const auto unlinked = store.save("Unused listed puzzle", puzzle);
    staleScreen["id"] = unlinked.id;
    staleScreen["name"] = unlinked.name;
    std::ofstream(workspace / "puzzles.json") << staleOrder;

    const auto beforeRepeat = revisionCount();
    CHECK(library.publish(initial).contentRoot == both.contentRoot);
    CHECK(revisionCount() == beforeRepeat);
    auto unfinished = puzzle;
    unfinished.layers[1][1][1] = tileTypeToChar(TileType::Air);
    store.saveById(added.id, unfinished);
    checkThrows(
        [&] { (void)library.publish(initial); },
        "incomplete puzzle in a staged revision");
    CHECK(library.get(initial.id).contentRoot == both.contentRoot);
    CHECK(revisionCount() == beforeRepeat);
    store.saveById(added.id, puzzle);
    const auto map = OverworldMap::load(both.contentRoot / "overworld");
    const PuzzleId secondTarget { 1 };
    CHECK(
        map.screens().at(0).definition.selectors.at(1).target == secondTarget);
    CHECK(
        map.screens().at(0).definition.selectors.at(1).prerequisites ==
        flags[1].prerequisites);
    CHECK(library.get(other.id).contentRoot == other.contentRoot);
    store.renamePuzzle(added.id, "Second, renamed");
    const auto renamed = library.publish(initial);
    CHECK(renamed.progressKey == both.progressKey);
    CHECK(renamed.contentRoot != both.contentRoot);
    CHECK(
        loadPuzzleCatalog(renamed.contentRoot)
            .puzzles.at(1).name == "Second, renamed");

    flags[0].draftId = "missing-id";
    store.saveOverworld("Overworld", world, true);
    CHECK(store.findPuzzleById(first.id).has_value());
    const auto beforeFailure = revisionCount();
    checkThrows(
        [&] { (void)library.publish(initial); },
        "dangling selector refuses publication");
    CHECK(library.get(initial.id).contentRoot == renamed.contentRoot);
    CHECK(revisionCount() == beforeFailure);
    flags.erase(flags.begin());
    flags.at(0).prerequisites.clear();
    store.saveOverworld("Overworld", world, true);
    const auto changed = library.publish(initial);
    CHECK(changed.progressKey == both.progressKey);
    CHECK(library.rename(initial.id, "Reordered puzzles").progressKey == changed.progressKey);
    CHECK(library.publish(initial).progressKey == changed.progressKey);
    CHECK(
        loadPuzzleCatalog(changed.contentRoot).ids() ==
        std::vector<PuzzleId> { {1} });
    CHECK(
        loadPuzzleCatalog(both.contentRoot).puzzles.size() ==
        2);
    flags.push_back({.id = 3, .cell = {4, 1, 1}, .draftId = unlinked.id});
    store.saveOverworld("Overworld", world, true);
    const auto extended = library.publish(changed);
    CHECK((loadPuzzleCatalog(extended.contentRoot).ids() == std::vector<PuzzleId>{{1}, {2}}));
    flags.back().draftId = first.id;
    store.saveOverworld("Overworld", world, true);
    const auto restored = library.publish(extended);
    CHECK((loadPuzzleCatalog(restored.contentRoot).ids() == std::vector<PuzzleId>{{0}, {1}}));
    CHECK(restored.progressKey == changed.progressKey);

}

void checkStarterDimensions()
{
    TEST("campaign starter overworld dimensions");
    const ScopedTestDirectory temp("campaign-library-sizes");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_CAMPAIGN);
    const std::pair<uint32_t, uint32_t> sizes[] { { 1, 1 }, { 1, 8 }, { 12, 1 }, { 9, 6 }, { 64, 64 } };
    for (const auto& [width, height] : sizes) {
        const auto name = std::to_string(width) + "x" + std::to_string(height);
        const auto campaign = library.create(name, width, height);
        const auto map = OverworldMap::load(campaign.contentRoot / "overworld");
        CHECK(map.layout().screenWidth == width && map.layout().screenHeight == height);
        CHECK(map.board().width() == width && map.board().height() == height);
        const auto spawn = map.board().playerStarts().at(0).position;
        const auto flag = map.selectors().at(0).globalCell;
        const int distance = std::abs(spawn.x - flag.x) + std::abs(spawn.y - flag.y);
        CHECK(distance == (width == 1 && height == 1 ? 0 : 1));
        map.validatePuzzleSelectors(loadPuzzleCatalog(campaign.contentRoot).ids(), OverworldValidationMode::Production);
        const auto puzzle = Puzzle::loadFromFile(campaign.contentRoot / "puzzles/puzzle0.scr");
        CHECK(puzzle.width() == 5 && puzzle.height() == 3);

        const MakerDraftStore store(library.openWorkspace(campaign) / "maker-drafts");
        const auto world = store.loadOverworld("Overworld");
        CHECK(world.layout && world.layout->screenWidth == width && world.layout->screenHeight == height);
        CHECK(library.publish(campaign).contentRoot == campaign.contentRoot);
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
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_CAMPAIGN);
    const MakerDraftStore shared(temp.path() / "maker-drafts");
    library.preparePuzzleLibrary();
    CHECK(!library.hasLocalChanges("default"));
    const auto shippedIds = library.defaultPuzzleIds();
    CHECK(!shippedIds.empty());
    const auto numbers = library.defaultPuzzleNumbers();
    CHECK(numbers.size() == loadPuzzleCatalog(SOKOBAN_TEST_CAMPAIGN).puzzles.size());
    CHECK(std::ranges::all_of(shippedIds, [&](const auto& id) { return numbers.contains(id); }));
    for (const auto& [id, number] : numbers) CHECK(shared.findPuzzleById(id)->soundtrack == number);
    library.preparePuzzleLibrary();
    CHECK(library.defaultPuzzleIds() == shippedIds);
    CHECK(shared.listPuzzles().size() == shippedIds.size());
    const auto soundtrackId = std::ranges::find_if(shippedIds, [&](const auto& id) {
        return shared.findPuzzleById(id)->soundtrack == PuzzleId{12};
    });
    CHECK(soundtrackId != shippedIds.end());
    if (soundtrackId != shippedIds.end()) {
        const auto cross = library.create("Borrowed music");
        const auto workspace = library.openWorkspace(cross);
        const MakerDraftStore maps(workspace / "maker-drafts");
        auto world = maps.loadOverworld("Overworld");
        world.definitions[0].definition.selectors.push_back({ .id = 2, .cell = {3,1,1}, .draftId = *soundtrackId });
        maps.saveOverworld("Overworld", world, true);
        const auto published = library.publish(cross);
        const auto catalog = loadPuzzleCatalog(published.contentRoot);
        CHECK(!catalog.find({0})->soundtrack);
        CHECK(catalog.find({1})->soundtrack == PuzzleId{12});
    }
    const auto a = library.create("North");
    const auto b = library.create("South");
    const auto starterId = library.puzzleIds(a).at(0);
    CHECK(library.puzzleIds(b) == std::vector<std::string> { starterId });
    const auto original = shared.loadById(starterId);
    const auto puzzle = shared.save("Passage", original);
    const auto unused = shared.save("Loose draft", original);
    CHECK(!library.defaultPuzzleNumbers().contains(unused.id));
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
    CHECK(loadPuzzleCatalog(publishedA.contentRoot).puzzles.size() == 2);
    auto edited = original;
    edited.cameraAngles = CameraAngles { .pitchDegrees = 42.0f, .yawDegrees = 63.0f };
    edited.decorations.push_back({
        .model = "Decoration_cactus_small_A", .position = {1.5f, 2.5f, 1},
        .rotationDegrees = {0, 0, 90}, .scale = {1, 2, 1},
        .pointLight = Puzzle::Decoration::PointLight { .offset = {0.5f, 0, 1}, .intensity = 3.5f },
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
    CHECK(Puzzle::loadDefinitionFromFile(revisedA.contentRoot / "puzzles/puzzle1.scr") == edited);
    CHECK(Puzzle::loadDefinitionFromFile(publishedB.contentRoot / "puzzles/puzzle1.scr") == original);
    // Removing one of two links keeps its puzzle. Removing the last drops it on the next publish.
    flags.pop_back();
    south.saveOverworld("Overworld", sharedWorld, true);
    CHECK(loadPuzzleCatalog(library.publish(b).contentRoot).puzzles.size() == 2);
    flags.pop_back();
    south.saveOverworld("Overworld", sharedWorld, true);
    const auto revisedB = library.publish(b);
    CHECK(loadPuzzleCatalog(revisedB.contentRoot).puzzles.size() == 1);
    CHECK(shared.loadById(puzzle.id) == edited);
    flags.clear();
    south.saveOverworld("Overworld", sharedWorld, true);
    CHECK(library.puzzleIds(b).empty());
    checkThrows([&] { (void)library.publish(b); }, "no linked puzzles to play");
    CHECK(library.get(b.id).contentRoot == revisedB.contentRoot);
    library.remove(a.id);
    library.remove(b.id);
    CHECK(shared.findPuzzleById(puzzle.id).has_value());
    CHECK(shared.findPuzzleById(unused.id).has_value());
}

void checkShippedPuzzleUpdates()
{
    TEST("copies of shipped puzzles follow new boards until they are edited");
    const ScopedTestDirectory temp("campaign-shipped-updates");
    const auto bundled = temp.path() / "bundled";
    std::filesystem::copy(SOKOBAN_TEST_CAMPAIGN, bundled, std::filesystem::copy_options::recursive);
    const auto saves = temp.path() / "saves";
    const MakerDraftStore shared(saves / "maker-drafts");
    CampaignLibrary(saves, bundled).preparePuzzleLibrary();
    const auto catalog = loadPuzzleCatalog(bundled);
    CHECK(catalog.puzzles.size() >= 3);
    if (catalog.puzzles.size() < 3) return;
    const auto copyOf = [&](std::size_t index) {
        return shared.findImportedPuzzle("default/puzzle/" + std::to_string(catalog.puzzles[index].id.value)).value();
    };
    const auto ship = [&](float azimuth) {
        for (std::size_t index = 0; index < 3; ++index) {
            auto board = Puzzle::loadDefinitionFromFile(catalog.puzzles[index].path);
            if (!board.lighting) board.lighting.emplace();
            board.lighting->sunAzimuthDegrees = azimuth;
            std::ofstream output(catalog.puzzles[index].path, std::ios::binary);
            for (const auto& line : Puzzle::serializeDefinition(board)) output << line << '\n';
        }
    };
    const auto shipped = [&](std::size_t index) { return Puzzle::loadDefinitionFromFile(catalog.puzzles[index].path); };

    // The second copy is edited, and the third is from before fingerprints.
    auto edited = shared.loadById(copyOf(1).id);
    if (!edited.lighting) edited.lighting.emplace();
    edited.lighting->sunAzimuthDegrees = 11.0f;
    (void)shared.saveById(copyOf(1).id, edited);
    const auto unmarked = shared.loadById(copyOf(2).id);
    const auto unmarkedPath = [&] {
        for (const auto& entry : std::filesystem::directory_iterator(saves / "maker-drafts"))
            if (entry.path().filename().string().find(copyOf(2).id) != std::string::npos) return entry.path();
        return std::filesystem::path {};
    }();
    std::string text;
    {
        std::ifstream input(unmarkedPath, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(input), {});
    }
    const auto key = text.find("\"importBoard\":\"");
    CHECK(key != std::string::npos);
    if (key == std::string::npos) return;
    text.erase(key, text.find(',', key) + 1 - key);
    std::ofstream(unmarkedPath, std::ios::binary) << text;
    CHECK(copyOf(2).importBoard.empty());

    const auto first = copyOf(0);
    ship(22.0f);
    CampaignLibrary(saves, bundled).preparePuzzleLibrary();
    CHECK(shared.loadById(first.id) == shipped(0));
    CHECK(copyOf(0).id == first.id && copyOf(0).name == first.name && copyOf(0).soundtrack == first.soundtrack);
    CHECK(shared.loadById(copyOf(1).id) == edited);
    CHECK(shared.loadById(copyOf(2).id) == unmarked);
    // Once an unmarked copy equals the shipped board it follows it again.
    (void)shared.saveById(copyOf(2).id, shipped(2));
    CampaignLibrary(saves, bundled).preparePuzzleLibrary();
    CHECK(!copyOf(2).importBoard.empty());
    ship(33.0f);
    CampaignLibrary(saves, bundled).preparePuzzleLibrary();
    CHECK(shared.loadById(copyOf(0).id) == shipped(0));
    CHECK(shared.loadById(copyOf(1).id) == edited);
    CHECK(shared.loadById(copyOf(2).id) == shipped(2));
}

void checkLegacySharedMigration()
{
    TEST("migrate private puzzle drafts, flags and journals once");
    const ScopedTestDirectory temp("campaign-legacy-shared");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_CAMPAIGN);
    const auto campaign = library.create("Older campaign");
    const auto workspace = library.openWorkspace(campaign);
    const MakerDraftStore shared(temp.path() / "maker-drafts");
    const MakerDraftStore privateStore(workspace / "maker-drafts");
    const auto starter = shared.findPuzzleById(library.puzzleIds(campaign).at(0)).value();
    const auto puzzle = shared.loadById(starter.id);
    auto edited = puzzle;
    edited.cameraAngles = CameraAngles { .pitchDegrees = 35.0f, .yawDegrees = 63.0f };
    const auto local = privateStore.importPuzzle("fixture", starter.id, starter.name, edited);
    const auto loose = privateStore.save("Unpublished local puzzle", puzzle);
    // An old workspace can share both a name and an ID with an unrelated global draft.
    CHECK(local.id == starter.id && local.name == starter.name);
    using Json = nlohmann::json;
    const Json member = { { "name", local.name }, { "id", local.id }, { "label", "First Steps" } };
    const Json levels = Json::array({ { { "name", "First Steps" }, { "screens", Json::array({ member }) } } });
    fs::remove(workspace / "puzzles.json");
    std::ofstream(workspace / "order.json") << Json { { "format", 1 }, { "levels", levels } };
    std::ofstream(workspace / "import.json") << Json { { "format", 1 }, { "levels", levels },
        { "revision", campaign.contentRoot.parent_path().filename().string() } };
    auto world = privateStore.loadOverworld("Overworld");
    world.definitions[0].definition.selectors[0].draftId.reset(); // Pre-stable-ID flag.
    privateStore.saveOverworld("Overworld", world, true);
    const MakerRecoveryStore recovery(workspace / "maker-recovery");
    recovery.save({ .draftName = local.name, .draftId = local.id, .document = edited });
    recovery.save({ .draftName = "Overworld", .activeScreen = 1, .document = world });

    // Fail the migration marker write after the maps and journals were converted.
    const auto blockedWrite = workspace / "puzzles.json.tmp";
    fs::create_directories(blockedWrite / "occupied");
    library.preparePuzzleLibrary();
    CHECK(fs::is_regular_file(workspace / ".shared-migration/puzzles.json"));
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
    CHECK(loadPuzzleCatalog(published.contentRoot).puzzles.size() == 1);
    CHECK(Puzzle::loadDefinitionFromFile(published.contentRoot / "puzzles/puzzle0.scr") == edited);
    library.preparePuzzleLibrary();
    CHECK(library.puzzleIds(campaign) == ids);
    library.remove(campaign.id);
    CHECK(shared.findPuzzleById(ids[0]).has_value());
    CHECK(shared.findPuzzleById(loose.id).has_value());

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
    shared.importPuzzle("unrelated", id, "First Steps", unrelated);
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
    shared.deletePuzzle(importedId);
    const auto missing = arrival.puzzleIds(c).at(0);
    CHECK(!shared.findPuzzleById(missing));
    checkThrows([&] { (void)arrival.publish(c); }, "deleted portable member stays missing");
    CHECK(shared.restoreArchivedPuzzle(importedId).id == missing);
    CHECK(arrival.puzzleIds(c) == std::vector<std::string>{importedId});
    CHECK(loadPuzzleCatalog(arrival.publish(c).contentRoot).puzzles.size() == 1);
    CHECK(shared.loadById(id) == unrelated);
}

void checkDetachedPuzzleIdentity()
{
    TEST("detached puzzle progress survives reattachment and foreign draft ID collisions");
    const ScopedTestDirectory original("campaign-detached-original"), installed("campaign-detached-installed");
    const CampaignLibrary source(original.path(), {}), arrival(installed.path(), {});
    const auto campaign = source.create("Paths");
    const MakerDraftStore drafts(original.path() / "maker-drafts"), world(source.openWorkspace(campaign) / "maker-drafts");
    const auto definition = drafts.loadById(source.puzzleIds(campaign).at(0));
    const auto detached = drafts.save("Crossing", definition);
    auto map = world.loadOverworld("Overworld");
    auto& flags = map.definitions[0].definition.selectors;
    flags.push_back({ .id = 2, .cell = {3, 1, 1}, .draftId = detached.id });
    const auto carrier = source.createFromDraft("More paths", map);
    CHECK(campaignProgressDirectory(original.path(), campaign) != campaignProgressDirectory(original.path(), carrier));
    world.saveOverworld("Overworld", map, true);
    CHECK(loadPuzzleCatalog(source.publish(campaign).contentRoot).find({1}));
    flags.pop_back();
    world.saveOverworld("Overworld", map, true);
    CHECK(!loadPuzzleCatalog(source.publish(campaign).contentRoot).find({1}));

    const auto install = [&](const CampaignInfo& info) {
        const auto target = installed.path() / "campaigns" / info.id;
        fs::create_directories(target.parent_path());
        fs::copy(original.path() / "campaigns" / info.id, target, fs::copy_options::recursive);
    };
    const MakerDraftStore shared(installed.path() / "maker-drafts");
    const auto unrelated = shared.importPuzzle("unrelated", detached.id, "Something else", definition);
    CHECK(unrelated.id == detached.id);
    install(campaign);
    const MakerDraftStore arrivalWorld(arrival.openWorkspace(campaign) / "maker-drafts");
    auto local = arrivalWorld.loadOverworld("Overworld");
    auto& localFlags = local.definitions[0].definition.selectors;
    localFlags.push_back({ .id = 2, .cell = {3, 1, 1}, .draftId = unrelated.id });
    arrivalWorld.saveOverworld("Overworld", local, true);
    const auto revised = arrival.publish(campaign);
    const auto revisedMap = OverworldMap::load(revised.contentRoot / "overworld");
    CHECK(revisedMap.selectors().at(1).target == PuzzleId{2});
    CHECK(!loadPuzzleCatalog(revised.contentRoot).find({1}));

    install(carrier);
    const auto imported = arrival.puzzleIds(carrier).at(1);
    CHECK(imported != unrelated.id);
    localFlags.push_back({ .id = 3, .cell = {4, 1, 1}, .draftId = imported });
    arrivalWorld.saveOverworld("Overworld", local, true);
    const auto restored = arrival.publish(campaign);
    const auto restoredMap = OverworldMap::load(restored.contentRoot / "overworld");
    CHECK(restoredMap.selectors().at(1).target == PuzzleId{2});
    CHECK(restoredMap.selectors().at(2).target == PuzzleId{1});
    CHECK(campaignProgressDirectory(installed.path(), revised) == campaignProgressDirectory(installed.path(), restored));
}

void checkLooseDraftAndMalformedEntries()
{
    TEST(
        "independent campaign from an unsaved overworld; damaged catalog "
        "entries");
    const ScopedTestDirectory temp("campaign-library");
    const CampaignLibrary library(temp.path(), SOKOBAN_TEST_CAMPAIGN);
    const auto first = library.create("Starter", 4, 2);
    const MakerDraftStore store(temp.path() / "maker-drafts", library.openWorkspace(first) / "maker-drafts");
    const auto linked = store.findPuzzleById(library.puzzleIds(first).at(0)).value();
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
    store.deletePuzzle(linked.id);
    CHECK(
        loadPuzzleCatalog(copy.contentRoot).puzzles.size() ==
        1);
    const auto map = OverworldMap::load(copy.contentRoot / "overworld");
    CHECK(map.layout().screenWidth == 4 && map.layout().screenHeight == 2);
    CHECK(map.selectors().size() == 2);
    CHECK(map.selectors()[0].target == map.selectors()[1].target);
    CHECK(map.selectors()[1].prerequisites.size() == 1);
    CHECK(
        Puzzle::loadDefinitionFromFile(copy.contentRoot / "puzzles/puzzle0.scr") ==
        definition);
    checkThrows(
        [&] { (void)library.createFromDraft("Missing", world); },
        "broken draft reference");
    CHECK(library.list().size() == 3);
    fs::create_directories(temp.path() / "campaigns/default");
    std::ofstream(temp.path() / "campaigns/default/campaign.json") << "{";
    std::ofstream(temp.path() / "campaigns" / first.id / "campaign.json")
        << "{";
    CHECK(library.get("default").contentRoot == library.shipped().contentRoot);
    CHECK(library.list().size() == 2);
    CHECK(!library.create("New").id.empty());
}
} // namespace

int main()
{
    try {
        checkBundledRoundTrip();
        checkOfficialSourcePublication();
        checkRepositoryPuzzleRecovery();
        checkArchivedSourceScreen();
        checkAlternatingOfficialPublications();
        checkAuthoring();
        checkSharedSelectorLinks();
        checkShippedPuzzleUpdates();
        checkLegacySharedMigration();
        checkPortableMembership();
        checkDetachedPuzzleIdentity();
        checkStarterDimensions();
        checkLooseDraftAndMalformedEntries();
        checkRemoval();
        checkConcurrentSourcePuzzleEdits();
        checkRenaming();
    } catch (const std::exception& error) {
        std::cerr << currentTest << ": " << error.what() << '\n';
        return 1;
    }
    return failures == 0 ? 0 : 1;
}
