#include "TestHarness.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/TileTypes.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <latch>
#include <string>
#include <utility>

namespace {

using namespace sokoban;
namespace fs = std::filesystem;

struct TemporaryDirectory {
    fs::path root = fs::temp_directory_path() / ("sokoban_maker_draft_store_tests_" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    ~TemporaryDirectory()
    {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

Puzzle::Definition draftDefinition(TileType tile = TileType::Air)
{
    const char ground = tileTypeToChar(TileType::Ground);
    const char air = tileTypeToChar(TileType::Air);
    return {
        .layers = {
            { std::string(2, ground), std::string(2, ground) },
            { std::string { tileTypeToChar(tile), air }, std::string(2, air) },
        },
        .cameraAngles = CameraAngles { .pitchDegrees = 36.0f, .yawDegrees = 12.0f },
    };
}

void testDraftsRoundTrip()
{
    TEST("draftsRoundTrip");
    TemporaryDirectory directory;
    const auto root = directory.root / u8"drafts-\u00e9";
    constexpr std::string_view unicodeName = "Caf\xC3\xA9";
    const auto unfinished = draftDefinition();
    checkThrows([&] { (void)Puzzle::loadFromDefinition(unfinished, "incomplete"); },
        "draft deliberately has no hero");
    {
        MakerDraftStore store(root);
        CHECK(store.list().empty());
        CHECK(!fs::exists(root));
        store.save(unicodeName, unfinished);
        store.save("CON", draftDefinition(TileType::Wall));
        store.save("con", draftDefinition(TileType::Rock));
    }

    MakerDraftStore reopened(root);
    CHECK(reopened.list() == (std::vector<std::string> { "CON", std::string(unicodeName), "con" }));
    const auto loaded = reopened.load(unicodeName);
    CHECK(loaded.layers == unfinished.layers);
    CHECK(loaded.cameraAngles == unfinished.cameraAngles);
    CHECK(reopened.load("CON").layers == draftDefinition(TileType::Wall).layers);
    CHECK(reopened.load("con").layers == draftDefinition(TileType::Rock).layers);
}

void testCollisionAndInterruptedOverwrite()
{
    TEST("collisionAndInterruptedOverwrite");
    TemporaryDirectory directory;
    const MakerDraftStore store(directory.root);
    const auto before = draftDefinition(TileType::Rock);
    const auto after = draftDefinition(TileType::Wall);
    store.save("Puzzle", before);

    bool collision = false;
    try {
        store.save("Puzzle", after);
    } catch (const MakerDraftStore::NameExists&) {
        collision = true;
    }
    CHECK(collision);
    CHECK(store.load("Puzzle").layers == before.layers);

    atomicFile::failReplaceAfterForTesting(0, std::errc::permission_denied);
    checkThrows([&] { store.save("Puzzle", after, true); }, "failed atomic replacement");
    CHECK(store.load("Puzzle").layers == before.layers);
    CHECK(store.list() == std::vector<std::string> { "Puzzle" });
    store.save("Puzzle", after, true);
    CHECK(store.load("Puzzle").layers == after.layers);
}

void testPuzzleIdSurvivesRenameAndOverwrite()
{
    TEST("puzzleIdSurvivesRenameAndOverwrite");
    TemporaryDirectory directory;
    const auto rock = draftDefinition(TileType::Rock);
    const auto wall = draftDefinition(TileType::Wall);
    const MakerDraftStore store(directory.root);
    const auto first = store.save("Original", rock);
    CHECK(!first.id.empty() && !first.legacyName);
    CHECK(store.save("Original", wall, true).id == first.id);
    CHECK(store.draftVersionById(first.id).has_value());
    CHECK(store.loadById(first.id) == wall);

    const auto other = store.save("Occupied", rock);
    checkThrows([&] { (void)store.renamePuzzle(first.id, other.name); }, "rename to occupied name");
    CHECK(store.findPuzzleById(other.id) == other);
    CHECK(store.findPuzzleById(first.id) == first);
    atomicFile::failReplaceAfterForTesting(0, std::errc::permission_denied);
    checkThrows([&] { (void)store.renamePuzzle(first.id, "Renamed"); }, "interrupted rename");
    CHECK(store.findPuzzleById(first.id) == first);

    const auto renamed = store.renamePuzzle(first.id, "Renamed");
    const MakerDraftStore reopened(directory.root);
    CHECK(renamed.id == first.id && renamed.name == "Renamed" && renamed.legacyName == "Original");
    CHECK(reopened.findPuzzleById(first.id) == renamed);
    CHECK(reopened.resolvePuzzle(first.id, "Original") == renamed);
    CHECK(!reopened.resolvePuzzle("missing", "Renamed"));
    CHECK(!reopened.findPuzzleByName("Original"));
    CHECK(reopened.list() == (std::vector<std::string> { "Occupied", "Renamed" }));
    CHECK(reopened.saveById(first.id, rock) == renamed);
    CHECK(reopened.load("Renamed") == rock);
    const auto replacement = reopened.save("Original", wall);
    CHECK(replacement.id != first.id && reopened.findPuzzleByName("Original") == replacement);
    CHECK(reopened.resolvePuzzle(std::nullopt, "Original") == renamed);
    checkThrows([&] { (void)reopened.saveById("missing", wall); }, "unknown identity must not create a puzzle");
}

void testRenameCopiesBoardBytes()
{
    TEST("renameCopiesBoardBytes");
    TemporaryDirectory directory;
    const MakerDraftStore store(directory.root);
    const auto definition = draftDefinition(TileType::Rock);
    const auto saved = store.save("Before", definition);
    const fs::path path = directory.root / ("puzzle-" + saved.id + ".puzzle");
    const auto readAll = [&] {
        std::ifstream input(path, std::ios::binary);
        return std::string { std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
    };

    // Rewrite the board with CRLF endings: still loadable, but not what the
    // serializer would produce, so a parse-and-reserialize rename changes it.
    const auto original = readAll();
    const auto headerEnd = original.find('\n');
    CHECK(headerEnd != std::string::npos);
    if (headerEnd == std::string::npos) return;
    std::string edited = original.substr(0, headerEnd + 1);
    for (const char byte : original.substr(headerEnd + 1)) {
        if (byte == '\n') edited += '\r';
        edited += byte;
    }
    atomicFile::write(path, edited);
    CHECK(store.loadById(saved.id) == definition);

    const auto renamed = store.renamePuzzle(saved.id, "After");
    const auto content = readAll();
    const auto renamedHeaderEnd = content.find('\n');
    CHECK(renamed.name == "After" && renamed.legacyName == "Before");
    CHECK(renamedHeaderEnd != std::string::npos);
    CHECK(content.substr(renamedHeaderEnd) == edited.substr(headerEnd));
    CHECK(content.substr(0, renamedHeaderEnd).find("\"After\"") != std::string::npos);
    CHECK(store.findPuzzleById(saved.id) == renamed);
    CHECK(store.loadById(saved.id) == definition);
}

void testLegacyPuzzleRenameReservesLinkAlias()
{
    TEST("legacyPuzzleRenameReservesLinkAlias");
    TemporaryDirectory directory;
    fs::create_directories(directory.root);
    const auto old = draftDefinition(TileType::Rock);
    const auto another = draftDefinition(TileType::Wall);
    const fs::path legacyPath = directory.root / "draft-4f6c64.draft";
    {
        std::ofstream legacy(legacyPath);
        for (const auto& line : Puzzle::serializeDefinition(old)) legacy << line << '\n';
    }

    const MakerDraftStore store(directory.root);
    const auto legacy = store.findPuzzleByName("Old");
    CHECK(legacy.has_value() && legacy->legacyName == "Old");
    if (!legacy) return;
    const auto renamed = store.renamePuzzle(legacy->id, "New Display Name");
    CHECK(renamed.id == legacy->id && renamed.legacyName == "Old");
    CHECK(fs::is_regular_file(legacyPath));
    CHECK(store.list() == std::vector<std::string> { "New Display Name" });

    const auto reused = store.save("Old", another);
    const MakerDraftStore reopened(directory.root);
    CHECK(reused.id != legacy->id);
    CHECK(reopened.findPuzzleByName("Old") == reused);
    CHECK(reopened.resolvePuzzle(std::nullopt, "Old") == renamed);
    CHECK(reopened.loadById(legacy->id) == old);
    CHECK(reopened.load("Old") == another);
    CHECK(reopened.renamePuzzle(renamed.id, "Third Name").id == legacy->id);
    const auto resolved = reopened.resolvePuzzle(std::nullopt, "Old");
    CHECK(resolved.has_value() && resolved->id == renamed.id && resolved->name == "Third Name");
}

void testDeletedPuzzlesNeverResolveToReplacementDrafts()
{
    TEST("deletedPuzzlesNeverResolveToReplacementDrafts");
    TemporaryDirectory directory;
    const MakerDraftStore store(directory.root);
    const auto definition = draftDefinition(TileType::Wall);
    const auto saved = store.save("Original", definition);
    (void)store.renamePuzzle(saved.id, "Renamed");
    const auto reusedAlias = store.save("Original", definition);

    atomicFile::failReplaceAfterForTesting(0, std::errc::permission_denied);
    checkThrows([&] { store.deletePuzzle(saved.id); }, "interrupted delete");
    CHECK(store.loadById(saved.id) == definition);
    const auto oldAlias = store.resolvePuzzle(std::nullopt, "Original");
    CHECK(oldAlias && oldAlias->id == saved.id);

    store.deletePuzzle(saved.id);
    const MakerDraftStore reopened(directory.root);
    const auto reusedName = reopened.save("Renamed", definition);
    CHECK(reusedName.id != saved.id);
    CHECK(reopened.findPuzzleByName("Renamed") == reusedName);
    CHECK(reopened.findPuzzleByName("Original") == reusedAlias);
    CHECK(!reopened.findPuzzleById(saved.id));
    CHECK(!reopened.draftVersionById(saved.id));
    CHECK(!reopened.resolvePuzzle(saved.id, "Renamed"));
    CHECK(!reopened.resolvePuzzle(std::nullopt, "Original"));
    CHECK(!reopened.resolvePuzzle(std::nullopt, "Renamed"));
    CHECK(reopened.resolvePuzzle(reusedName.id, "Renamed") == reusedName);
    checkThrows([&] { (void)reopened.loadById(saved.id); }, "load deleted identity");
    checkThrows([&] { reopened.deletePuzzle(saved.id); }, "delete missing puzzle");
    std::vector<std::string> retired;
    CHECK(reopened.listPuzzles(&retired).size() == 2);
    CHECK(retired == (std::vector<std::string> { "Original", "Renamed" }));
}

void testDeleteLegacyPuzzleKeepsItsOldFileHidden()
{
    TEST("deleteLegacyPuzzleKeepsItsOldFileHidden");
    TemporaryDirectory directory;
    fs::create_directories(directory.root);
    const auto definition = draftDefinition(TileType::Rock);
    const auto legacyPath = directory.root / "draft-4f6c64.draft";
    const auto writeOldDraft = [&] {
        std::ofstream file(legacyPath);
        for (const auto& line : Puzzle::serializeDefinition(definition)) file << line << '\n';
    };
    writeOldDraft();
    const MakerDraftStore store(directory.root);
    const auto old = store.findPuzzleByName("Old");
    CHECK(old.has_value());
    if (!old) return;
    (void)store.renamePuzzle(old->id, "New");
    store.deletePuzzle(old->id);
    CHECK(!fs::exists(legacyPath));

    // Emulate another process or an interrupted cleanup leaving an old file.
    writeOldDraft();
    const MakerDraftStore reopened(directory.root);
    CHECK(reopened.list().empty());
    CHECK(!reopened.resolvePuzzle(std::nullopt, "Old"));
    const auto replacement = reopened.save("Old", definition);
    CHECK(replacement.id != old->id);
    CHECK(reopened.findPuzzleByName("Old") == replacement);
    CHECK(!reopened.resolvePuzzle(std::nullopt, "Old"));
    CHECK(!reopened.findPuzzleById(old->id));
}

void testConcurrentSameNameCreatesOneDraft()
{
    TEST("concurrentSameNameCreatesOneDraft");
    TemporaryDirectory directory;
    const MakerDraftStore first(directory.root);
    const MakerDraftStore second(directory.root);
    const auto before = draftDefinition(TileType::Rock);
    const auto after = draftDefinition(TileType::Wall);
    std::latch ready(2);
    const auto save = [&](const MakerDraftStore& store, const Puzzle::Definition& draft) {
        ready.arrive_and_wait();
        try {
            store.save("Same name", draft);
            return true;
        } catch (const MakerDraftStore::NameExists&) {
            return false;
        }
    };

    auto firstSave = std::async(std::launch::async, [&] { return save(first, before); });
    auto secondSave = std::async(std::launch::async, [&] { return save(second, after); });
    const bool firstWon = firstSave.get();
    const bool secondWon = secondSave.get();
    CHECK(firstWon != secondWon);
    CHECK(first.list() == std::vector<std::string> { "Same name" });
    CHECK(first.load("Same name").layers == (firstWon ? before.layers : after.layers));
}

void testRestoreAndPurgeArchivedPuzzle()
{
    TEST("restore and purge shared puzzle archives by stable ID");
    TemporaryDirectory directory;
    const auto shared = directory.root / "shared";
    const MakerDraftStore first(shared, directory.root / "first");
    const MakerDraftStore second(shared, directory.root / "second");
    const auto local = draftDefinition(TileType::Rock);
    const auto source = draftDefinition(TileType::Wall);
    const auto puzzle = first.importPuzzle("workshop/example", {}, "Workshop", source, false, PuzzleId{7});
    first.saveById(puzzle.id, local);
    first.deletePuzzle(puzzle.id);
    CHECK(second.archivedPuzzles() == std::vector{puzzle});
    const auto replacement = second.save("Workshop", source);
    atomicFile::failReplaceAfterForTesting(0, std::errc::permission_denied);
    checkThrows([&] { second.restoreArchivedPuzzle(puzzle.id); }, "interrupted restore");
    CHECK(first.archivedPuzzles() == std::vector{puzzle});
    const auto restored = second.restoreArchivedPuzzle(puzzle.id, &source);
    CHECK(restored.id == puzzle.id && restored.name == "Workshop (2)" && restored.soundtrack == PuzzleId{7});
    CHECK(first.resolvePuzzle(std::nullopt, "Workshop") == restored);
    CHECK(first.findPuzzleByName("Workshop") == replacement);
    CHECK(first.loadById(puzzle.id) == local && first.archivedPuzzles().empty());
    checkThrows([&] { first.purgeArchivedPuzzle(restored.id); }, "purge live puzzle");

    first.deletePuzzle(restored.id);
    atomicFile::failReplaceAfterForTesting(0, std::errc::permission_denied);
    checkThrows([&] { first.purgeArchivedPuzzle(puzzle.id); }, "interrupted purge");
    CHECK(second.archivedPuzzles() == std::vector{restored});
    first.purgeArchivedPuzzle(puzzle.id);
    CHECK(second.archivedPuzzles().empty() && second.puzzleRetired(puzzle.id));
    CHECK(second.importRetired(puzzle.importKey));
    checkThrows([&] { second.restoreArchivedPuzzle(puzzle.id); }, "purged legacy tombstone has no board");
    CHECK(first.loadById(replacement.id) == source);
    CHECK(second.restoreArchivedPuzzle(puzzle.id, &source).id == puzzle.id);
    CHECK(first.loadById(puzzle.id) == source);
}

void testInvalidNamesAndForeignEntries()
{
    TEST("invalidNamesAndForeignEntries");
    TemporaryDirectory directory;
    const MakerDraftStore store(directory.root);
    const auto draft = draftDefinition();
    for (const std::string_view name : { "", " ", "..", "../outside", "a\\b", "a\nb", "\xff" }) {
        checkThrows([&] { store.save(name, draft); }, "invalid draft name");
    }
    checkThrows([&] { store.save(std::string(MakerDraftStore::maxNameBytes + 1, 'a'), draft); },
        "oversized draft name");
    CHECK(!fs::exists(directory.root));
    store.save("Good", draft);
    std::ofstream(directory.root / "notes.txt") << "Not a draft";
    std::ofstream(directory.root / "draft-41.draft.tmp") << "Interrupted write";
    std::ofstream(directory.root / "draft-nothex.draft") << "Foreign file";
    fs::create_directory(directory.root / "draft-42.draft");
    CHECK(store.list() == std::vector<std::string> { "Good" });
    checkThrows([&] { (void)store.load("Absent"); }, "missing draft");
    checkThrows([&] { store.save("B", draft, true); }, "draft name occupied by directory");

    // A recognizable draft stays visible even if its contents are damaged.
    std::ofstream(directory.root / "draft-43.draft") << "@layer 9\n";
    std::ofstream(directory.root / "draft-44.draft") << '\xff';
    CHECK(store.list() == (std::vector<std::string> { "C", "D", "Good" }));
    checkThrows([&] { (void)store.load("C"); }, "damaged draft");
    checkThrows([&] { (void)store.load("D"); }, "unknown tile in a draft");
}

OverworldDraftOverride overworldDraft()
{
    auto home = draftDefinition(TileType::Player);
    home.character = CharacterType::Lorekeeper;
    home.layers[1][0][1] = tileTypeToChar(TileType::WardrobeLorekeeper);
    home.layers[1][1][0] = tileTypeToChar(TileType::LecternNorth);
    home.lecterns.push_back({ .cell = { 0, 1, 1 }, .text = "Explore the workshop." });
    home.selectors.push_back({
        .id = 4, .cell = { 1, 1, 1 }, .target = PuzzleId { 7 },
    });
    return {
        .layout = OverworldLayout {
            .screenWidth = 2,
            .screenHeight = 2,
            .screens = { { 1, "screen1.scr", { 0, 0 } }, { 3, "screen3.scr", { -1, 0 } } },
        },
        .definitions = { { 1, std::move(home) }, { 3, draftDefinition(TileType::Rock) } },
    };
}

void testOverworldDraftsRoundTrip()
{
    TEST("overworldDraftsRoundTrip");
    TemporaryDirectory directory;
    const MakerDraftStore store(directory.root);
    const auto overworld = overworldDraft();
    CHECK(store.listOverworlds().empty());
    store.save("Shared name", draftDefinition());
    store.saveOverworld("Shared name", overworld);
    checkThrows([&] { store.saveOverworld("Shared name", overworld); }, "overworld name collision");

    const MakerDraftStore reopened(directory.root);
    CHECK(reopened.list() == std::vector<std::string> { "Shared name" });
    CHECK(reopened.listOverworlds() == std::vector<std::string> { "Shared name" });
    const auto loaded = reopened.loadOverworld("Shared name");
    CHECK(loaded.layout == overworld.layout);
    CHECK(loaded.definitions.size() == overworld.definitions.size());
    for (std::size_t i = 0; i < loaded.definitions.size(); ++i) {
        CHECK(loaded.definitions[i].screen == overworld.definitions[i].screen);
        CHECK(loaded.definitions[i].definition == overworld.definitions[i].definition);
    }

    auto incomplete = overworld;
    incomplete.definitions[0].definition.layers[1][0][0] = tileTypeToChar(TileType::Air);
    atomicFile::failReplaceAfterForTesting(0, std::errc::permission_denied);
    checkThrows([&] { store.saveOverworld("Shared name", incomplete, true); }, "failed overworld replacement");
    CHECK(reopened.loadOverworld("Shared name").definitions[0].definition == overworld.definitions[0].definition);
    store.saveOverworld("Shared name", incomplete, true);
    CHECK(reopened.loadOverworld("Shared name").definitions[0].definition == incomplete.definitions[0].definition);
}

void testCampaignsSharePuzzlesAndKeepSeparateOverworlds()
{
    TEST("campaignsSharePuzzlesAndKeepSeparateOverworlds");
    TemporaryDirectory directory;
    const auto library = directory.root / "puzzles";
    const MakerDraftStore first(library, directory.root / "first");
    const MakerDraftStore second(library, directory.root / "second");
    const auto original = draftDefinition(TileType::Wall);
    const auto edited = draftDefinition(TileType::Rock);
    const auto puzzle = first.save("Bridge", original);
    CHECK(second.findPuzzleById(puzzle.id) == puzzle);
    second.saveById(puzzle.id, edited);
    CHECK(first.loadById(puzzle.id) == edited);

    auto world = overworldDraft();
    first.saveOverworld("Overworld", world);
    CHECK(second.listOverworlds().empty());
    second.saveOverworld("Overworld", world);
    second.renameOverworld("Overworld", "New World");
    second.deleteOverworld("New World");
    CHECK(first.loadOverworld("Overworld").layout == world.layout);
    CHECK(second.load("Bridge") == edited);
}

void testPuzzleImportsPreserveIdentityAndLocalEdits()
{
    TEST("puzzleImportsPreserveIdentityAndLocalEdits");
    TemporaryDirectory directory;
    const MakerDraftStore store(directory.root);
    const auto privatePuzzle = draftDefinition(TileType::Wall);
    const auto localEdit = draftDefinition(TileType::Rock);
    constexpr auto originalId = "1234567890abcdef1234567890abcdef";
    const auto first = store.importPuzzle("campaign-a/first", originalId, "Bridge", privatePuzzle);
    CHECK(first.id == originalId && first.name == "Bridge" && !first.defaultPuzzle);
    const auto other = store.importPuzzle("campaign-b/first", originalId, "Bridge", localEdit);
    CHECK(other.id != originalId && other.name == "Bridge (2)");
    CHECK(store.loadById(first.id) == privatePuzzle && store.loadById(other.id) == localEdit);
    const auto renamed = store.renamePuzzle(first.id, "River");
    store.saveById(first.id, localEdit);
    const MakerDraftStore reopened(directory.root);
    CHECK(reopened.findImportedPuzzle("campaign-a/first") == renamed);
    CHECK(reopened.importPuzzle("campaign-a/first", originalId, "Bridge", privatePuzzle) == renamed);
    CHECK(reopened.loadById(first.id) == localEdit);
    CHECK(!reopened.puzzleRetired(first.id));
    reopened.deletePuzzle(first.id);
    CHECK(!reopened.findImportedPuzzle("campaign-a/first"));
    CHECK(reopened.puzzleRetired(first.id) && reopened.importRetired("campaign-a/first"));
    CHECK(!reopened.importRetired("campaign-b/first") && !reopened.importRetired("never-imported"));
    checkThrows([&] { reopened.importPuzzle("campaign-a/first", originalId, "Bridge", privatePuzzle); },
        "reimport of a deleted user draft");

    const auto shipped = reopened.importPuzzle("default/1/3", {}, "First Steps", privatePuzzle, true);
    const MakerDraftStore clean(directory.root / "separate-install");
    CHECK(clean.importPuzzle("default/1/3", {}, "First Steps", privatePuzzle, true).id == shipped.id);
    reopened.saveById(shipped.id, localEdit);
    const auto edited = reopened.renamePuzzle(shipped.id, "My First Steps");
    CHECK(edited.defaultPuzzle && reopened.findPuzzleById(shipped.id) == edited);
    CHECK(reopened.importPuzzle("default/puzzle/13", {}, "First Steps", privatePuzzle, true) == edited);
    const auto oldInstalled = reopened.importPuzzle("installed/campaign/revision/1/3", {}, "Old", privatePuzzle);
    reopened.deletePuzzle(oldInstalled.id);
    CHECK(reopened.importRetired("installed/campaign/revision/puzzle/13"));
    checkThrows([&] {
        (void)reopened.importPuzzle("installed/campaign/revision/puzzle/13", {}, "New", privatePuzzle);
    }, "flat keys respect retired legacy imports");
    checkThrows([&] { reopened.deletePuzzle(shipped.id); }, "removing shipped default puzzle source");
    CHECK(reopened.loadById(shipped.id) == localEdit);

    atomicFile::failReplaceAfterForTesting(0, std::errc::io_error, true);
    checkThrows([&] { reopened.importPuzzle("campaign-c/bridge", {}, "Canal", privatePuzzle); },
        "interrupted import after atomic replacement");
    const auto committed = reopened.findImportedPuzzle("campaign-c/bridge");
    CHECK(committed && reopened.importPuzzle("campaign-c/bridge", {}, "Canal", localEdit) == *committed);
    CHECK(reopened.load("Canal") == privatePuzzle);
}

void testRenameAndDeleteOverworldDraft()
{
    TEST("renameAndDeleteOverworldDraft");
    TemporaryDirectory directory;
    const MakerDraftStore store(directory.root);
    auto world = overworldDraft();
    const auto puzzle = store.save("World", draftDefinition());
    auto& selector = world.definitions.front().definition.selectors.front();
    selector.target.reset();
    selector.draftId = puzzle.id;
    selector.draftName = puzzle.name;
    store.saveOverworld("World", world);
    store.saveOverworld("Taken", overworldDraft());
    checkThrows([&] { store.renameOverworld("World", "Taken"); }, "overworld rename collision");
    checkThrows([&] { store.renameOverworld("World", "../World"); }, "invalid overworld name");
    atomicFile::failReplaceAfterForTesting(0, std::errc::permission_denied);
    checkThrows([&] { store.renameOverworld("World", "Renamed"); }, "interrupted overworld rename");
    CHECK(store.listOverworlds() == (std::vector<std::string> { "Taken", "World" }));

    store.renameOverworld("World", "Renamed");
    const MakerDraftStore reopened(directory.root);
    CHECK(reopened.listOverworlds() == (std::vector<std::string> { "Renamed", "Taken" }));
    CHECK(reopened.findPuzzleByName("World") == puzzle);
    const auto loaded = reopened.loadOverworld("Renamed");
    CHECK(loaded.layout == world.layout);
    CHECK(loaded.definitions.size() == world.definitions.size());
    for (std::size_t index = 0; index < loaded.definitions.size(); ++index) {
        CHECK(loaded.definitions[index].screen == world.definitions[index].screen);
        CHECK(loaded.definitions[index].definition == world.definitions[index].definition);
    }

    reopened.deleteOverworld("Renamed");
    CHECK(store.listOverworlds() == std::vector<std::string> { "Taken" });
    checkThrows([&] { (void)reopened.loadOverworld("Renamed"); }, "load deleted overworld");
    checkThrows([&] { reopened.deleteOverworld("Renamed"); }, "delete missing overworld");
    CHECK(reopened.findPuzzleByName("World") == puzzle);
}

void testInvalidOverworldDrafts()
{
    TEST("invalidOverworldDrafts");
    TemporaryDirectory directory;
    const MakerDraftStore store(directory.root);
    const auto valid = overworldDraft();

    auto invalid = valid;
    invalid.layout->screens[1].slot = invalid.layout->screens[0].slot;
    checkThrows([&] { store.saveOverworld("Invalid", invalid); }, "duplicate slots");
    invalid = valid;
    invalid.definitions[1].definition.layers[1][0][0] = tileTypeToChar(TileType::Player);
    checkThrows([&] { store.saveOverworld("Invalid", invalid); }, "duplicate starts");
    invalid = valid;
    invalid.definitions[1].screen = 9;
    checkThrows([&] { store.saveOverworld("Invalid", invalid); }, "unmatched definitions");
    invalid = valid;
    invalid.layout->screens[1].slot = { 128, 0 };
    checkThrows([&] { store.saveOverworld("Invalid", invalid); }, "unsupported slot span");
    invalid = valid;
    invalid.definitions[1].definition.layers[1][0].push_back(tileTypeToChar(TileType::Air));
    checkThrows([&] { store.saveOverworld("Invalid", invalid); }, "incorrect screen size");
    CHECK(store.listOverworlds().empty());
    std::ofstream(directory.root / "draft-41.world") << R"({"format":1,"width":4294967297,"height":1,"screens":[]})";
    checkThrows([&] { (void)store.loadOverworld("A"); }, "integer out of range");
}

void testSavedPuzzleSelectorLinksRoundTrip()
{
    TEST("savedPuzzleSelectorLinksRoundTrip");
    TemporaryDirectory directory;
    const MakerDraftStore store(directory.root);
    auto world = overworldDraft();
    auto& first = world.definitions[0].definition.selectors.front();
    first.target.reset();
    first.draftName = "Caf\xc3\xa9 \"Puzzle\"";
    auto& otherSelectors = world.definitions[1].definition.selectors;
    otherSelectors.push_back({
        .id = first.id,
        .cell = { 1, 1, 1 },
        .draftName = "Next Puzzle",
        .prerequisites = { { 1, first.id } },
    });
    store.save(*first.draftName, draftDefinition());
    store.save(*otherSelectors[0].draftName, draftDefinition());
    store.saveOverworld("New format", world);
    const auto reopened = store.loadOverworld("New format");
    CHECK(reopened.definitions[0].definition.selectors == world.definitions[0].definition.selectors);
    CHECK(reopened.definitions[1].definition.selectors == otherSelectors);
    CHECK(store.list() == (std::vector<std::string> { *first.draftName, *otherSelectors[0].draftName }));

    otherSelectors[0].prerequisites.push_back({ 1, first.id + 1 });
    checkThrows([&] { store.saveOverworld("Dangling selector", world); }, "missing prerequisite selector");
    otherSelectors[0].prerequisites.pop_back();
    first.prerequisites.push_back({ 3, first.id });
    checkThrows([&] { store.saveOverworld("Cyclic selectors", world); }, "cyclic prerequisite selectors");
}

} // namespace

int main()
{
    testDraftsRoundTrip();
    testCollisionAndInterruptedOverwrite();
    testPuzzleIdSurvivesRenameAndOverwrite();
    testRenameCopiesBoardBytes();
    testLegacyPuzzleRenameReservesLinkAlias();
    testDeletedPuzzlesNeverResolveToReplacementDrafts();
    testDeleteLegacyPuzzleKeepsItsOldFileHidden();
    testRestoreAndPurgeArchivedPuzzle();
    testConcurrentSameNameCreatesOneDraft();
    testInvalidNamesAndForeignEntries();
    testOverworldDraftsRoundTrip();
    testCampaignsSharePuzzlesAndKeepSeparateOverworlds();
    testPuzzleImportsPreserveIdentityAndLocalEdits();
    testRenameAndDeleteOverworldDraft();
    testInvalidOverworldDrafts();
    testSavedPuzzleSelectorLinksRoundTrip();
    if (failures != 0) {
        std::cerr << "MakerDraftStoreTests: " << failures << " failures of " << checks << " checks\n";
        return 1;
    }
    std::cout << "MakerDraftStoreTests: " << checks << " checks passed\n";
    return 0;
}
