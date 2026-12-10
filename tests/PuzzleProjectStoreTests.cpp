#include "TestHarness.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/CampaignContent.hpp"
#include "engine/ContentPipeline.hpp"
#include "engine/PuzzleProjectStore.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/PuzzleCatalog.hpp"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

#ifdef _WIN32
#include <thread>
#include <windows.h>
#endif

namespace {

struct TemporaryProject {
    TemporaryProject()
    {
        root = std::filesystem::temp_directory_path() /
            ("sokoban_puzzle_project_store_tests_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        project = root / "project";
        runtime = root / "runtime";
        std::filesystem::create_directories(project / "puzzles");
        std::filesystem::create_directories(runtime);
        std::filesystem::copy_file(
            std::filesystem::path(SOKOBAN_TEST_SOURCE_DIR) /
                "campaign/puzzles/puzzle0.scr",
            project / "puzzles/puzzle0.scr");
        write(project / "notes.txt", "original-note");
        write(runtime / "old-runtime.txt", "old-runtime");
    }

    ~TemporaryProject()
    {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    static void write(const std::filesystem::path& path, std::string_view value)
    {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        stream << value;
    }

    static std::string read(const std::filesystem::path& path)
    {
        std::ifstream stream(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(stream), {} };
    }

    std::filesystem::path root;
    std::filesystem::path project;
    std::filesystem::path runtime;
};

void checkNoWorkingTrees(const TemporaryProject& project)
{
    CHECK(!std::filesystem::exists(project.project.string() + ".editor-stage"));
    CHECK(!std::filesystem::exists(project.project.string() + ".editor-backup"));
    CHECK(!std::filesystem::exists(project.runtime.string() + ".editor-stage"));
    CHECK(!std::filesystem::exists(project.runtime.string() + ".editor-backup"));
}

void testSuccessfulTransactionCommitsProjectAndRuntimeMirror()
{
    TemporaryProject project;
    const auto result = sokoban::PuzzleProjectStore::transact(
        project.project,
        project.runtime,
        [](const std::filesystem::path& stage) {
            TemporaryProject::write(stage / "notes.txt", "changed-note");
        });

    CHECK(result.succeeded);
    CHECK(result.originalsPreserved);
    CHECK(result.message.empty());
    CHECK(TemporaryProject::read(project.project / "notes.txt") == "changed-note");
    CHECK(std::filesystem::exists(project.runtime / "puzzles/puzzle0.scr"));
    CHECK(!std::filesystem::exists(project.runtime / "old-runtime.txt"));
    CHECK(!std::filesystem::exists(project.runtime / "notes.txt"));
    checkNoWorkingTrees(project);
}

#ifdef _WIN32
void testPublicationWaitsForTransientWindowsRenameDenial()
{
    TEST("publicationWaitsForTransientWindowsRenameDenial");
    TemporaryProject project;
    const HANDLE directory = CreateFileW(project.project.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    CHECK(directory != INVALID_HANDLE_VALUE);
    if (directory == INVALID_HANDLE_VALUE) return;

    const auto backup = project.root / "project.editor-backup";
    std::error_code renameError;
    std::filesystem::rename(project.project, backup, renameError);
    const bool locked = renameError.value() == ERROR_ACCESS_DENIED ||
        renameError.value() == ERROR_SHARING_VIOLATION;
    CHECK_MESSAGE(locked, "the open directory handle must deny renames");
    if (!locked) {
        CloseHandle(directory);
        return;
    }

    const auto journal = project.root / "project.editor-transaction.json";
    std::jthread releaseHandle([&](std::stop_token stop) {
        while (!stop.stop_requested() &&
            GetFileAttributesW(journal.c_str()) == INVALID_FILE_ATTRIBUTES) {
            Sleep(1);
        }
        // Keep the denial in place until publication has begun.
        if (!stop.stop_requested()) Sleep(40);
        CloseHandle(directory);
    });
    const auto result = sokoban::PuzzleProjectStore::transact(
        project.project,
        project.runtime,
        [](const std::filesystem::path& stage) {
            TemporaryProject::write(stage / "notes.txt", "changed-note");
        });
    releaseHandle.request_stop();
    releaseHandle.join();
    CHECK_MESSAGE(result.succeeded, result.message.c_str());
    CHECK(TemporaryProject::read(project.project / "notes.txt") == "changed-note");
    CHECK(std::filesystem::exists(project.runtime / "puzzles/puzzle0.scr"));
    CHECK(!std::filesystem::exists(journal));
    checkNoWorkingTrees(project);
}
#endif

void testRejectedMutationPreservesBothOriginalTrees()
{
    TemporaryProject project;
    const std::string originalScreen =
        TemporaryProject::read(project.project / "puzzles/puzzle0.scr");
    const auto result = sokoban::PuzzleProjectStore::transact(
        project.project,
        project.runtime,
        [](const std::filesystem::path& stage) {
            TemporaryProject::write(
                stage / "puzzles/puzzle0.scr", "@layer 0\n????\n");
        });

    CHECK(!result.succeeded);
    CHECK(result.originalsPreserved);
    CHECK(!result.message.empty());
    CHECK(TemporaryProject::read(project.project / "puzzles/puzzle0.scr") ==
        originalScreen);
    CHECK(TemporaryProject::read(project.project / "notes.txt") ==
        "original-note");
    CHECK(TemporaryProject::read(project.runtime / "old-runtime.txt") ==
        "old-runtime");
    checkNoWorkingTrees(project);
}

void testLegacyProjectMigration()
{
    using namespace sokoban;
    namespace fs = std::filesystem;
    TEST("legacy projects retain puzzles, selector gates and checkpoint identity");
    TemporaryProject project;
    const auto old = project.project / "level1";
    fs::create_directories(old);
    fs::rename(project.project / "puzzles/puzzle0.scr", old / "screen0.scr");
    fs::copy_file(old / "screen0.scr", old / "screen1.scr");
    TemporaryProject::write(old / "metadata.json", R"({"format":1,"screens":["Bridge","Causeway"]})");
    const auto world = project.project / "overworld";
    fs::create_directories(world);
    constexpr auto flags =
        "@selector {\"id\":1,\"cell\":[1,0,1],\"target\":{\"level\":1,\"screen\":0},\"prerequisites\":[{\"screen\":1,\"id\":2}]}\n"
        "@selector {\"id\":2,\"cell\":[2,0,1],\"target\":{\"level\":1,\"screen\":1}}\n"
        "@layer 0\n...\n\n@layer 1\nC  \n";
    // The single-file reader and layouts without authored ordering ignored the saved reverse link.
    TemporaryProject::write(project.project / "overworld.scr", flags);
    const auto single = loadCampaignContent(project.project);
    CHECK(single.session.selectorViewState({}, {1}).status == PuzzleSelectorStatus::Playable);
    CHECK(single.session.selectorViewState({}, {4}).status == PuzzleSelectorStatus::Unavailable);
    fs::remove(project.project / "overworld.scr");
    TemporaryProject::write(world / "screen1.scr", flags);
    TemporaryProject::write(world / "layout.json",
        R"({"format":3,"screenSize":[3,1],"screens":[{"id":1,"file":"screen1.scr","slot":[0,0]}],"authoredSelectorOrder":true})");
    const auto authored = OverworldMap::load(world);
    CHECK(authored.selectors().at(0).prerequisites == std::vector<uint32_t>{2});
    CHECK(authored.selectors().at(1).prerequisites.empty());
    TemporaryProject::write(world / "layout.json",
        R"({"format":3,"screenSize":[3,1],"screens":[{"id":1,"file":"screen1.scr","slot":[0,0]}]})");
    const auto prior = OverworldMap::load(world);
    CHECK(prior.selectors().at(0).prerequisites.empty());
    CHECK(prior.selectors().at(1).prerequisites == std::vector<uint32_t>{1});
    const auto result = PuzzleProjectStore::transact(project.project, project.runtime,
        [](const auto& staged) { writePuzzleName(puzzleFilePath(staged, {4}), "Open Gate"); });
    CHECK(result.succeeded);
    for (const auto& root : {project.project, project.runtime}) {
        const auto catalog = loadPuzzleCatalog(root);
        CHECK((catalog.ids() == std::vector<PuzzleId>{{1},{4}}));
        CHECK(catalog.find({4}) && catalog.find({4})->name == "Open Gate");
        CHECK(!fs::exists(root / "level1"));
        const auto map = OverworldMap::load(root / "overworld");
        CHECK(map.fingerprint() == prior.fingerprint());
        CHECK(map.selectors().at(1).prerequisites == prior.selectors().at(1).prerequisites);
    }
}

void testPaddedPuzzlePathsCannotBePublished()
{
    TEST("paddedPuzzlePathsCannotBePublished");
    TemporaryProject project;
    for (const auto& [canonical, padded] : std::array {
             std::pair { "puzzles/puzzle0.scr", "puzzles/puzzle00.scr" },
         }) {
        const auto result = sokoban::PuzzleProjectStore::transact(
            project.project,
            project.runtime,
            [&](const std::filesystem::path& stage) {
                std::filesystem::rename(stage / canonical, stage / padded);
            });

        CHECK(!result.succeeded);
        CHECK(result.originalsPreserved);
        CHECK(result.message.find("puzzle00.scr") != std::string::npos);
        CHECK(std::filesystem::exists(project.project / "puzzles/puzzle0.scr"));
        CHECK(std::filesystem::exists(project.runtime / "old-runtime.txt"));
        checkNoWorkingTrees(project);
    }
}

void testThrowingMutationIsContainedAndCleanedUp()
{
    TemporaryProject project;
    const auto result = sokoban::PuzzleProjectStore::transact(
        project.project,
        std::nullopt,
        [](const std::filesystem::path&) {
            throw std::runtime_error("mutation failed deliberately");
        });

    CHECK(!result.succeeded);
    CHECK(result.originalsPreserved);
    CHECK(result.message.find("mutation failed deliberately") !=
        std::string::npos);
    CHECK(TemporaryProject::read(project.project / "notes.txt") ==
        "original-note");
    CHECK(!std::filesystem::exists(
        project.project.string() + ".editor-stage"));
}

void testInterruptedBackupIsRecoveredBeforeNextTransaction()
{
    TemporaryProject project;
    const auto backup = std::filesystem::path(
        project.project.string() + ".editor-backup");
    std::filesystem::rename(project.project, backup);
    std::filesystem::create_directories(
        project.project.string() + ".editor-stage");

    const auto result = sokoban::PuzzleProjectStore::transact(
        project.project,
        std::nullopt,
        [](const std::filesystem::path&) {});

    CHECK(result.succeeded);
    CHECK(TemporaryProject::read(project.project / "notes.txt") ==
        "original-note");
    CHECK(!std::filesystem::exists(backup));
    CHECK(!std::filesystem::exists(
        project.project.string() + ".editor-stage"));
}

void testJournalRecoversWholePublication()
{
    namespace fs = std::filesystem;
    for (const bool committed : { false, true }) {
        TemporaryProject project;
        const fs::path sourceManifest = project.root / "manifest.json";
        const fs::path assets = project.root / "assets";
        const fs::path runtime = assets / "campaign";
        const fs::path index = assets / "content.index";
        fs::create_directories(runtime);
        const auto sourceBackup = project.root / "project.editor-backup";
        fs::rename(project.project, sourceBackup);
        fs::create_directory(project.project);
        TemporaryProject::write(project.project / "notes.txt", "new-source");
        TemporaryProject::write(sourceManifest, committed ? "new-manifest" : "old-manifest");
        TemporaryProject::write(index, committed ? "new-index" : "old-index");
        TemporaryProject::write(runtime / "level.txt", "new-runtime");
        fs::create_directory(project.root / "assets.campaign.editor-backup");
        TemporaryProject::write(project.root / "assets.campaign.editor-backup/level.txt", "old-runtime");

        // In the pending case the manifest was only staged, while the source
        // and runtime had already been installed. A committed journal has
        // completed all the installations and only needs cleanup.
        TemporaryProject::write(project.root /
            (committed ? "manifest.json.editor-backup" : "manifest.json.editor-stage"),
            committed ? "old-manifest" : "new-manifest");
        if (committed) {
            TemporaryProject::write(project.root / "assets.content.index.editor-backup", "old-index");
        } else {
            TemporaryProject::write(assets / "content.index.tmp", "interrupted-index");
        }
        const fs::path journal = project.root / "project.editor-transaction.json";
        {
            std::ofstream stream(journal, std::ios::binary);
            stream << R"({"version":1,"project":)"
                   << std::quoted(fs::weakly_canonical(project.project).generic_string())
                   << R"(,"committed":)" << std::boolalpha << committed
                   << R"(,"entries":[)";
            const auto entry = [&](const fs::path& destination, bool outsidePackage) {
                stream << R"({"destination":)"
                       << std::quoted(fs::weakly_canonical(destination).generic_string())
                       << R"(,"outsidePackage":)" << outsidePackage
                       << R"(,"hadOriginal":true})";
            };
            entry(project.project, false);
            stream << ',';
            entry(sourceManifest, false);
            stream << ',';
            entry(runtime, true);
            stream << ',';
            entry(index, true);
            stream << "]}";
        }

        sokoban::PuzzleProjectStore::recover(project.project);
        sokoban::PuzzleProjectStore::recover(project.project);
        CHECK(TemporaryProject::read(project.project / "notes.txt") ==
            (committed ? "new-source" : "original-note"));
        CHECK(TemporaryProject::read(sourceManifest) ==
            (committed ? "new-manifest" : "old-manifest"));
        CHECK(TemporaryProject::read(runtime / "level.txt") ==
            (committed ? "new-runtime" : "old-runtime"));
        CHECK(TemporaryProject::read(index) == (committed ? "new-index" : "old-index"));
        CHECK(!fs::exists(sourceBackup));
        CHECK(!fs::exists(project.root / "assets.campaign.editor-backup"));
        CHECK(!fs::exists(assets / "content.index.tmp"));
        CHECK(!fs::exists(journal));
    }
}

void testRuntimePublicationValidatesBeforeReplacingAndRestoresIndex()
{
    namespace fs = std::filesystem;
    TemporaryProject project;
    const fs::path assets = project.root / "assets";
    const fs::path runtime = assets / "campaign";
    const fs::path index = assets / "content.index";
    const fs::path screen = "puzzles/puzzle0.scr";
    const std::string original = "@layer 0\n....\n@layer 1\nC  E\n";
    const std::string edited = "@layer 0\n.....\n@layer 1\nC   E\n";
    const std::string overworld = "@layer 0\n....\n@layer 1\nC   \n";
    fs::create_directories(runtime / "puzzles");
    TemporaryProject::write(project.project / "overworld.scr", overworld);
    TemporaryProject::write(runtime / "overworld.scr", overworld);
    TemporaryProject::write(runtime / screen, original);
    TemporaryProject::write(runtime / "puzzles/puzzle1.scr", original);
    TemporaryProject::write(assets / "manifest.json", "{}");
    TemporaryProject::write(index, "format 1\ngame-version test\n");
    CHECK(sokoban::refreshContentPackageIndex(assets));
    const std::string oldIndex = TemporaryProject::read(index);

    TemporaryProject::write(project.project / screen, "@layer 0\n????\n");
    auto result = sokoban::PuzzleProjectStore::publishRuntime(project.project, runtime);
    CHECK(!result.succeeded && result.originalsPreserved);
    CHECK(TemporaryProject::read(runtime / screen) == original);
    CHECK(TemporaryProject::read(index) == oldIndex);

    TemporaryProject::write(project.project / screen, edited);
    // The journal is written first. Fail after replacing the live index.
    sokoban::atomicFile::failReplaceAfterForTesting(1, std::errc::io_error, true);
    result = sokoban::PuzzleProjectStore::publishRuntime(project.project, runtime);
    CHECK(!result.succeeded && result.originalsPreserved);
    CHECK(TemporaryProject::read(runtime / screen) == original);
    CHECK(TemporaryProject::read(index) == oldIndex);
    CHECK(fs::exists(runtime / "puzzles/puzzle1.scr"));
    sokoban::validateContentPackage(assets, "test");

    result = sokoban::PuzzleProjectStore::publishRuntime(project.project, runtime);
    CHECK_MESSAGE(result.succeeded, result.message.c_str());
    CHECK(TemporaryProject::read(runtime / screen) == edited);
    CHECK(!fs::exists(runtime / "puzzles/puzzle1.scr"));
    sokoban::validateContentPackage(assets, "test");
}

void testRuntimeIndexFailureRollsBackCompanionManifests()
{
    TemporaryProject project;
    const std::filesystem::path runtimeAssets = project.root / "runtime-assets";
    const std::filesystem::path runtimeCampaign = runtimeAssets / "campaign";
    const std::filesystem::path sourceManifest = project.root / "manifest.json";
    const std::filesystem::path runtimeManifest =
        runtimeAssets / "manifest.json";
    std::filesystem::create_directories(runtimeCampaign / "puzzles");
    std::filesystem::copy_file(
        project.project / "puzzles/puzzle0.scr",
        runtimeCampaign / "puzzles/puzzle0.scr");
    const std::string originalManifest = R"json({
      "format": 1,
      "textures": [{ "name": "GroundSplatMap0_0", "path": "maps/old.png" }],
      "models": [{ "name": "Hero", "path": "hero.glb", "geometry": "skinned", "role": "player" }],
      "animations": [
        { "name": "Idle", "path": "hero.glb", "role": "player-idle" },
        { "name": "Move", "path": "hero.glb", "role": "player-move" },
        { "name": "Push", "path": "hero.glb", "role": "player-push" },
        { "name": "Death", "path": "hero.glb", "role": "player-death" },
        { "name": "DeadIdle", "path": "hero.glb", "role": "player-dead-idle" }
      ]
    })json";
    TemporaryProject::write(sourceManifest, originalManifest);
    TemporaryProject::write(runtimeManifest, originalManifest);
    TemporaryProject::write(
        runtimeAssets / "content.index",
        "format 1\ngame-version transaction-test\n");

    const auto result = sokoban::PuzzleProjectStore::transact(
        project.project,
        runtimeCampaign,
        [](const std::filesystem::path& stage) {
            TemporaryProject::write(stage / "notes.txt", "changed-note");
        },
        sokoban::PuzzleProjectStore::ManifestTransaction {
            .sourcePath = sourceManifest,
            .runtimePath = runtimeManifest,
            .mutation = [&](const std::filesystem::path& stagedManifest) {
                std::string changed = originalManifest;
                changed.replace(changed.find("maps/old.png"),
                    std::string("maps/old.png").size(), "maps/new.png");
                TemporaryProject::write(stagedManifest, changed);
                std::filesystem::remove(runtimeAssets / "content.index");
                std::filesystem::create_directory(
                    runtimeAssets / "content.index");
                TemporaryProject::write(
                    runtimeAssets / "content.index/obstruction", "x");
            },
        });

    CHECK(!result.succeeded);
    CHECK(result.originalsPreserved);
    CHECK(TemporaryProject::read(project.project / "notes.txt") ==
        "original-note");
    CHECK(TemporaryProject::read(sourceManifest) == originalManifest);
    CHECK(TemporaryProject::read(runtimeManifest) == originalManifest);
    CHECK(std::filesystem::exists(runtimeCampaign / "puzzles/puzzle0.scr"));
    CHECK(!std::filesystem::exists(
        sourceManifest.string() + ".editor-stage"));
    CHECK(!std::filesystem::exists(
        sourceManifest.string() + ".editor-backup"));
}

} // namespace

int main()
{
    testSuccessfulTransactionCommitsProjectAndRuntimeMirror();
#ifdef _WIN32
    testPublicationWaitsForTransientWindowsRenameDenial();
#endif
    testRejectedMutationPreservesBothOriginalTrees();
    testLegacyProjectMigration();
    testPaddedPuzzlePathsCannotBePublished();
    testThrowingMutationIsContainedAndCleanedUp();
    testInterruptedBackupIsRecoveredBeforeNextTransaction();
    testJournalRecoversWholePublication();
    testRuntimePublicationValidatesBeforeReplacingAndRestoresIndex();
    testRuntimeIndexFailureRollsBackCompanionManifests();

    if (failures != 0) {
        std::cerr << "PuzzleProjectStoreTests: " << failures
                  << " failure(s) of " << checks << " checks\n";
        return 1;
    }
    std::cout << "PuzzleProjectStoreTests: " << checks << " checks passed\n";
    return 0;
}
