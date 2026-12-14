// Headless tests for the save-slot lifecycle: marker, settings sharing,
// summaries, switching, and deletion.

#include "TestHarness.hpp"
#include "ScopedTestDirectory.hpp"

#include "engine/SaveSlotManager.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using TemporaryDirectory = ScopedTestDirectory;

constexpr auto instantWrites = std::chrono::milliseconds(0);
constexpr std::array<sokoban::PuzzleId, 5> puzzleTargets {{
    { 0 }, { 1 }, { 2 }, { 3 }, { 4 },
}};

[[nodiscard]] bool directoryEmpty(const std::filesystem::path& path)
{
    return std::filesystem::directory_iterator(path) ==
        std::filesystem::directory_iterator();
}

[[nodiscard]] sokoban::PlayerProfile profileWithProgress(int count)
{
    sokoban::PlayerProfile profile;
    profile.setCurrentPuzzle({ count });
    profile.overworldDiscovery.screens.push_back(1);
    for (int completed = 0; completed < count; ++completed)
        profile.recordPuzzleCompletion({ completed }, 3, 1.0);
    profile.normalize();
    return profile;
}

[[nodiscard]] std::string futureProfileContents()
{
    nlohmann::json document = nlohmann::json::parse(
        sokoban::PlayerProfile {}.serialize());
    document["format"] = sokoban::currentPlayerProfileFormat + 1;
    return document.dump();
}

void testFreshInstallWritesNothing()
{
    TemporaryDirectory directory;
    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    CHECK_MESSAGE(manager.activeSlot() == 0, "fresh install defaults to slot 1");

    const sokoban::PlayerProfile profile = manager.loadActiveProfile();
    CHECK_MESSAGE(profile == sokoban::PlayerProfile {}, "fresh profile is default");
    CHECK_MESSAGE(manager.flush().allPersisted(),
        "fresh profile flush reports both channels settled");
    CHECK_MESSAGE(directoryEmpty(directory.path()), "fresh install writes no files");
}

void testCampaignProgressUsesSeparateSlotsAndSharedSettings()
{
    TemporaryDirectory directory;
    const auto customRoot = directory.path() / "campaign-progress" / "test";
    sokoban::SaveSlotManager original(directory.path(), instantWrites);
    auto profile = profileWithProgress(2);
    profile.settings.audio.musicVolume = 0.4f;
    original.saveProgress(profile, true);
    original.saveSettings(profile, true);
    CHECK(original.flush().allPersisted());
    {
        sokoban::SaveSlotManager custom(directory.path(), customRoot, instantWrites);
        const auto empty = custom.loadActiveProfile();
        CHECK(empty.progressEmpty());
        CHECK(empty.settings.audio.musicVolume == 0.4f);
        CHECK(custom.switchTo(1, empty).has_value());
        custom.saveProgress(profileWithProgress(4), true);
        CHECK(custom.flush().allPersisted());
        CHECK(custom.slotSummaries(profileWithProgress(4), puzzleTargets).front().state == sokoban::SaveSlotState::Empty);
    }
    sokoban::SaveSlotManager reopened(directory.path(), customRoot, instantWrites);
    CHECK(reopened.activeSlot() == 1);
    CHECK(reopened.loadActiveProfile().currentPuzzle.value == 4);
    CHECK(reopened.deleteSlot(1).succeeded);
    CHECK(original.activeSlot() == 0);
    CHECK(original.loadActiveProfile().currentPuzzle.value == 2);
}

#if SOKOBAN_ENABLE_DEBUG_UI
void testWipeProgressAcrossCampaigns()
{
    TemporaryDirectory directory;
    const auto custom = directory.path() / "campaign-progress" / "garden";
    const auto revision = custom / "autumn";
    const auto profile = profileWithProgress(2);
    for (const auto& root : { directory.path(), custom, revision }) {
        sokoban::SaveSlotManager slots(directory.path(), root, instantWrites);
        for (int slot = 0; slot < sokoban::SaveSlotManager::slotCount; ++slot) {
            if (slot) CHECK(slots.switchTo(slot, profile).has_value());
            slots.saveProgress(profile, true);
            CHECK(slots.flush().allPersisted());
        }
    }
    const auto draft = directory.path() / "maker-drafts" / "garden.scr";
    std::filesystem::create_directories(draft.parent_path());
    std::ofstream(draft) << "my puzzle";
    {
        sokoban::SaveSlotManager live(directory.path(), revision, std::chrono::hours(1));
        auto active = live.loadActiveProfile();
        active.settings.audio.musicVolume = 0.35f;
        live.saveSettings(active, true);
        live.saveProgress(profileWithProgress(3), false);
        live.wipeAllProgress();
        CHECK(live.flush().allPersisted());
    }
    for (const auto& root : { directory.path(), custom, revision }) {
        sokoban::SaveSlotManager reopened(directory.path(), root, instantWrites);
        const auto fresh = reopened.loadActiveProfile();
        CHECK(reopened.activeSlot() == 0);
        CHECK(fresh.progressEmpty());
        CHECK(fresh.settings.audio.musicVolume == 0.35f);
        for (const auto& slot : reopened.slotSummaries(fresh, puzzleTargets)) {
            CHECK(slot.state == sokoban::SaveSlotState::Empty);
        }
    }
    CHECK(std::filesystem::is_regular_file(draft));
}
#endif

void testUnsupportedActiveDataStopsLoading()
{
    TemporaryDirectory directory;
    const std::string future = futureProfileContents();
    {
        std::ofstream stream(
            directory.path() / "profile.json",
            std::ios::binary | std::ios::trunc);
        stream << future;
    }

    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    bool threw = false;
    try {
        (void)manager.loadActiveProfile();
    } catch (const std::runtime_error& error) {
        threw = std::string_view(error.what()).find("unsupported") !=
            std::string_view::npos;
    }
    CHECK_MESSAGE(threw, "unsupported active profile stops loading with an accurate error");

    std::ifstream stream(directory.path() / "profile.json", std::ios::binary);
    const std::string preserved {
        std::istreambuf_iterator<char>(stream),
        std::istreambuf_iterator<char>() };
    CHECK_MESSAGE(preserved == future,
        "stopped active-profile load preserves the future-version file");
    CHECK_MESSAGE(!std::filesystem::exists(directory.path() / "settings.json"),
        "stopped active-profile load does not create replacement settings");

    TemporaryDirectory inactiveDirectory;
    sokoban::SaveSlotManager inactiveManager(
        inactiveDirectory.path(), instantWrites);
    const sokoban::PlayerProfile active = inactiveManager.loadActiveProfile();
    const std::filesystem::path inactivePath =
        inactiveDirectory.path() / "profile-slot2.json";
    {
        std::ofstream inactiveStream(
            inactivePath, std::ios::binary | std::ios::trunc);
        inactiveStream << future;
    }
    CHECK_MESSAGE(inactiveManager.slotSummaries(active, puzzleTargets)[1].state ==
            sokoban::SaveSlotState::Unavailable,
        "unsupported inactive profile is presented as unavailable");
    bool switchThrew = false;
    try {
        (void)inactiveManager.switchTo(1, active);
    } catch (const std::runtime_error& error) {
        switchThrew = std::string_view(error.what()).find("unsupported") !=
            std::string_view::npos;
    }
    CHECK_MESSAGE(switchThrew,
        "switching to an unsupported profile stops with an accurate error");
    std::ifstream inactiveStream(inactivePath, std::ios::binary);
    const std::string inactivePreserved {
        std::istreambuf_iterator<char>(inactiveStream),
        std::istreambuf_iterator<char>() };
    CHECK_MESSAGE(inactivePreserved == future,
        "rejected slot switch preserves the future-version profile");
}

void testInterruptedActiveSlotMarkerRecovery()
{
    TemporaryDirectory temporary;
    const std::filesystem::path marker = temporary.path() / "active-slot.txt";
    {
        std::ofstream stream(marker.string() + ".tmp");
        stream << "2\n";
    }

    sokoban::SaveSlotManager temporaryRecovered(temporary.path(), instantWrites);
    CHECK_MESSAGE(temporaryRecovered.activeSlot() == 1,
        "temporary active-slot marker is promoted at startup");
    CHECK_MESSAGE(!std::filesystem::exists(marker.string() + ".tmp"),
        "promoted active-slot temporary is removed");

    TemporaryDirectory displacedDirectory;
    const std::filesystem::path displacedMarker =
        displacedDirectory.path() / "active-slot.txt";
    {
        std::ofstream stream(displacedMarker.string() + ".tmp");
        stream << "invalid";
    }
    {
        std::ofstream stream(displacedMarker.string() + ".replace-old");
        stream << "3\n";
    }

    sokoban::SaveSlotManager displacedRecovered(
        displacedDirectory.path(), instantWrites);
    CHECK_MESSAGE(displacedRecovered.activeSlot() == 2,
        "displaced active-slot marker restores after a corrupt temporary");
    CHECK_MESSAGE(!std::filesystem::exists(displacedMarker.string() + ".tmp") &&
            !std::filesystem::exists(
                displacedMarker.string() + ".replace-old"),
        "active-slot fallback cleans both artifacts");
}

void testOverworldTargetSummaries()
{
    TemporaryDirectory directory;
    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    sokoban::PlayerProfile profile = manager.loadActiveProfile();
    const std::vector<sokoban::PuzzleId> targets {
        { 17 },
        { 1 },
    };

    profile.recordPuzzleCompletion({ 17 }, 4, 3.0);
    auto summaries = manager.slotSummaries(profile, targets);
    CHECK_MESSAGE(summaries[0].state == sokoban::SaveSlotState::Ready,
        "puzzle completion makes overworld slot ready");
    CHECK_MESSAGE(summaries[0].completedPuzzles == 1,
        "summary counts completed selector targets");
    CHECK_MESSAGE(!summaries[0].completed,
        "one unsolved target keeps slot incomplete");

    profile.recordPuzzleCompletion({ 1 }, 2, 1.0);
    summaries = manager.slotSummaries(profile, targets);
    CHECK_MESSAGE(summaries[0].completedPuzzles == 2,
        "all solved selector targets are counted");
    CHECK_MESSAGE(summaries[0].completed,
        "all selector targets complete the slot");
}

void testSharedSettingsWinOverSlotCopies()
{
    TemporaryDirectory directory;
    {
        // A slot file that happens to carry settings too.
        sokoban::SaveStore combined(directory.path());
        sokoban::PlayerProfile profile = profileWithProgress(1);
        profile.settings.audio.musicVolume = 0.25f;
        CHECK_MESSAGE(combined.save(profile), "combined slot file written");
        sokoban::SaveStore settings(directory.path(), "settings");
        sokoban::PlayerProfile shared;
        shared.settings.audio.musicVolume = 0.9f;
        CHECK_MESSAGE(settings.save(shared), "shared settings written");
    }

    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    const sokoban::PlayerProfile merged = manager.loadActiveProfile();
    CHECK_MESSAGE(merged.settings.audio.musicVolume == 0.9f,
        "shared settings win over slot copy");
    CHECK_MESSAGE(merged.currentPuzzle.value == 1, "slot progress still intact");
}

void testObsoleteSavesStartFresh()
{
    TemporaryDirectory directory;
    nlohmann::json obsolete = nlohmann::json::parse(
        profileWithProgress(2).serialize());
    obsolete["format"] = sokoban::oldestReadablePlayerProfileFormat - 1;
    obsolete["settings"]["audio"]["musicVolume"] = 0.1;
    for (const char* name :
         { "profile.json", "settings.json", "profile-slot2.json" }) {
        std::ofstream(directory.path() / name, std::ios::binary)
            << obsolete.dump();
    }

    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    sokoban::PlayerProfile profile;
    bool loaded = true;
    try {
        profile = manager.loadActiveProfile();
    } catch (const std::exception&) {
        loaded = false;
    }
    CHECK_MESSAGE(loaded, "obsolete saves do not stop the game from starting");
    CHECK_MESSAGE(profile == sokoban::PlayerProfile {},
        "obsolete progress and settings are replaced by defaults");
    CHECK_MESSAGE(!std::filesystem::exists(directory.path() / "profile.json") &&
            !std::filesystem::exists(directory.path() / "settings.json"),
        "the active slot and shared settings were set aside");

    const std::vector<sokoban::SaveSlotManager::SlotSummary> summaries =
        manager.slotSummaries(profile, puzzleTargets);
    CHECK_MESSAGE(summaries[1].state == sokoban::SaveSlotState::Empty,
        "an obsolete inactive slot shows as empty");
    const std::optional<sokoban::PlayerProfile> switched =
        manager.switchTo(1, profile);
    CHECK_MESSAGE(switched && switched->progressEmpty(),
        "switching to an obsolete slot starts it fresh");
    CHECK_MESSAGE(!std::filesystem::exists(
            directory.path() / "profile-slot2.json"),
        "the obsolete inactive slot was set aside when opened");
}

void testSummariesSwitchingAndDeletion()
{
    TemporaryDirectory directory;
    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    sokoban::PlayerProfile active = manager.loadActiveProfile();

    // Slot 2 on disk with progress; slot 3 corrupt.
    {
        sokoban::SaveStore second(directory.path(), "profile-slot2");
        CHECK_MESSAGE(second.save(profileWithProgress(2)), "slot 2 saved");
        std::ofstream corrupt(
            directory.path() / "profile-slot3.json", std::ios::binary);
        corrupt << "not json";
    }

    std::vector<sokoban::SaveSlotManager::SlotSummary> summaries =
        manager.slotSummaries(active, puzzleTargets);
    CHECK_MESSAGE(summaries.size() == 3, "three slot summaries");
    CHECK_MESSAGE(summaries[0].state == sokoban::SaveSlotState::Empty,
        "live empty profile summarizes as empty");
    CHECK_MESSAGE(summaries[1].state == sokoban::SaveSlotState::Ready &&
            summaries[1].completedPuzzles == 2,
        "on-disk slot summarized from its file");
    CHECK_MESSAGE(summaries[2].state == sokoban::SaveSlotState::Corrupt,
        "corrupt slot is reported as corrupt");

    bool corruptSwitchRejected = false;
    try {
        (void)manager.switchTo(2, active);
    } catch (const std::runtime_error&) {
        corruptSwitchRejected = true;
    }
    CHECK_MESSAGE(corruptSwitchRejected, "corrupt slot cannot be switched into");
    CHECK_MESSAGE(manager.activeSlot() == 0,
        "rejected corrupt switch keeps active slot");
    CHECK_MESSAGE(std::filesystem::is_regular_file(
            directory.path() / "profile-slot3.json"),
        "rejected corrupt switch does not archive the save");

    // The regression that shipped: a reset live profile must read as empty.
    active = profileWithProgress(1);
    CHECK_MESSAGE(manager.slotSummaries(active, puzzleTargets)[0].state ==
            sokoban::SaveSlotState::Ready,
        "live progress summarizes as non-empty");
    active.resetProgress();
    CHECK_MESSAGE(manager.slotSummaries(active, puzzleTargets)[0].state ==
            sokoban::SaveSlotState::Empty,
        "reset live profile summarizes as empty again");

    // Switching: invalid and same-slot requests are rejected.
    CHECK_MESSAGE(!manager.switchTo(-1, active), "negative slot rejected");
    CHECK_MESSAGE(!manager.switchTo(3, active), "out-of-range slot rejected");
    CHECK_MESSAGE(!manager.switchTo(0, active), "same slot rejected");

    active.settings.audio.musicVolume = 0.33f;
    std::optional<sokoban::PlayerProfile> switched = manager.switchTo(1, active);
    CHECK_MESSAGE(switched.has_value(), "switch to slot 2 succeeds");
    CHECK_MESSAGE(manager.activeSlot() == 1, "active slot updated");
    CHECK_MESSAGE(switched->currentPuzzle.value == 2, "slot 2 progress loaded");
    CHECK_MESSAGE(switched->settings.audio.musicVolume == 0.33f, "live settings carried over");

    // The marker survives into a new manager instance.
    {
        sokoban::SaveSlotManager reopened(directory.path(), instantWrites);
        CHECK_MESSAGE(reopened.activeSlot() == 1, "marker remembers the active slot");
    }

    // Deletion removes files without touching neighbours; a pending write
    // must not resurrect the deleted save.
    manager.saveProgress(*switched, true);
    CHECK_MESSAGE(manager.deleteSlot(1).succeeded, "slot 2 deletion succeeds");
    CHECK_MESSAGE(!std::filesystem::exists(directory.path() / "profile-slot2.json"),
        "deleted slot primary removed");
    CHECK_MESSAGE(!std::filesystem::exists(directory.path() / "profile-slot2.backup.json"),
        "deleted slot backup removed");
    CHECK_MESSAGE(std::filesystem::is_regular_file(
            directory.path() / "profile-slot2.deleted"),
        "deleted slot retains its durable deletion marker");
    CHECK_MESSAGE(std::filesystem::exists(directory.path() / "active-slot.txt"),
        "marker untouched by deletion");

    // Settings-only saves never contain progress.
    manager.saveSettings(*switched, true);
    CHECK_MESSAGE(manager.flush().allPersisted(),
        "settings-only save reports durable completion");
    sokoban::SaveStore settings(directory.path(), "settings");
    const sokoban::PlayerProfile sharedSettings = settings.load().profile;
    CHECK_MESSAGE(sharedSettings.progressEmpty(), "settings file carries no progress");
    CHECK_MESSAGE(sharedSettings.settings.audio.musicVolume == 0.33f, "settings file has live values");
}

void testSummaryCacheInvalidation()
{
    TemporaryDirectory directory;
    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    sokoban::PlayerProfile active = manager.loadActiveProfile();

    // Seed the two non-active slots on disk before the first read.
    {
        sokoban::SaveStore s1(directory.path(), "profile-slot2");
        CHECK_MESSAGE(s1.save(profileWithProgress(2)), "slot 2 seeded");
        sokoban::SaveStore s2(directory.path(), "profile-slot3");
        CHECK_MESSAGE(s2.save(profileWithProgress(1)), "slot 3 seeded");
    }
    CHECK_MESSAGE(manager.slotSummaries(active, puzzleTargets)[1].completedPuzzles == 2, "slot 2 decoded");
    CHECK_MESSAGE(manager.slotSummaries(active, puzzleTargets)[2].completedPuzzles == 1, "slot 3 decoded");

    // An external overwrite of a cached non-active slot is intentionally not
    // reflected: only this process mutates slots during a run.
    {
        sokoban::SaveStore s1(directory.path(), "profile-slot2");
        CHECK_MESSAGE(s1.save(profileWithProgress(3)), "slot 2 overwritten externally");
    }
    CHECK_MESSAGE(manager.slotSummaries(active, puzzleTargets)[1].completedPuzzles == 2, "cache reused");

    // The real update path: write the active slot, then switch away. The
    // switch invalidates the cache so the now-non-active slot 0 reflects its
    // saved progress (the behavior the pre-cache code had).
    active = profileWithProgress(1);
    active.settings.audio.musicVolume = 0.4f;
    manager.saveProgress(active, true);
    CHECK_MESSAGE(manager.flush().allPersisted(),
        "progress save reports durable completion before switching");
    std::optional<sokoban::PlayerProfile> switched = manager.switchTo(1, active);
    CHECK_MESSAGE(switched.has_value(), "switch to slot 2");
    CHECK_MESSAGE(manager.slotSummaries(*switched, puzzleTargets)[0].completedPuzzles == 1,
        "switched-away slot reflects its saved progress");
    // Slot 2 (now the freshly-decoded on-disk value) shows the external write.
    CHECK_MESSAGE(manager.slotSummaries(*switched, puzzleTargets)[1].completedPuzzles == 3,
        "switch invalidation re-decodes each non-active slot");

    // Deleting a non-active slot invalidates just that entry to empty.
    CHECK_MESSAGE(manager.slotSummaries(*switched, puzzleTargets)[2].completedPuzzles == 1,
        "slot 3 primed before delete");
    CHECK_MESSAGE(manager.deleteSlot(2).succeeded, "slot 3 deletion succeeds");
    CHECK_MESSAGE(manager.slotSummaries(*switched, puzzleTargets)[2].state ==
            sokoban::SaveSlotState::Empty,
        "delete invalidates the slot's cached summary");
    CHECK_MESSAGE(manager.slotSummaries(*switched, puzzleTargets)[0].completedPuzzles == 1,
        "delete leaves other cached summaries intact");

    // A changed selector target list invalidates completed flags across the board.
    // Fresh directory so no active-slot marker bleeds in; slot 1 stays
    // non-active (the cached-decode path).
    TemporaryDirectory puzzleCountDir;
    sokoban::SaveSlotManager fresh(puzzleCountDir.path(), instantWrites);
    const sokoban::PlayerProfile freshActive = fresh.loadActiveProfile();
    {
        sokoban::PlayerProfile complete;
        complete.recordPuzzleCompletion({ 0 }, 5, 1.0);
        complete.recordPuzzleCompletion({ 1 }, 5, 1.0);
        complete.normalize();
        sokoban::SaveStore s(puzzleCountDir.path(), "profile-slot2");
        CHECK_MESSAGE(s.save(complete), "slot 2 completed 0 and 1");
    }
    CHECK_MESSAGE(fresh.slotSummaries(freshActive, std::span(puzzleTargets).first(2))[1].completed,
        "two-target campaign marks the slot complete");
    CHECK_MESSAGE(!fresh.slotSummaries(freshActive, puzzleTargets)[1].completed,
        "five-target campaign re-evaluates completion");
}

void testSlotInspectionIsNonMutating()
{
    TemporaryDirectory directory;
    {
        sokoban::SaveStore recoverable(directory.path(), "profile-slot2");
        CHECK_MESSAGE(recoverable.save(profileWithProgress(1)),
            "recoverable slot initial profile saved");
        CHECK_MESSAGE(recoverable.save(profileWithProgress(2)),
            "recoverable slot backup created");
        std::ofstream(recoverable.primaryPath(), std::ios::binary | std::ios::trunc)
            << "corrupt primary";
    }
    const std::filesystem::path unavailable =
        directory.path() / "profile-slot3.json";
    std::filesystem::create_directories(unavailable);

    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    const sokoban::PlayerProfile active = manager.loadActiveProfile();
    const std::vector<sokoban::SaveSlotManager::SlotSummary> summaries =
        manager.slotSummaries(active, puzzleTargets);

    CHECK_MESSAGE(summaries[1].state == sokoban::SaveSlotState::Recoverable,
        "valid backup is reported as recoverable");
    CHECK_MESSAGE(summaries[1].completedPuzzles == 1,
        "recoverable summary comes from backup");
    CHECK_MESSAGE(summaries[2].state == sokoban::SaveSlotState::Unavailable,
        "non-file save path is reported as unavailable");

    std::ifstream primary(directory.path() / "profile-slot2.json");
    std::string primaryContents;
    std::getline(primary, primaryContents);
    primary.close();
    CHECK_MESSAGE(primaryContents == "corrupt primary",
        "inspection does not archive corrupt primary");
    CHECK_MESSAGE(std::filesystem::is_regular_file(
            directory.path() / "profile-slot2.backup.json"),
        "inspection does not consume recoverable backup");

    const std::optional<sokoban::PlayerProfile> recovered =
        manager.switchTo(1, active);
    CHECK_MESSAGE(recovered.has_value() && recovered->currentPuzzle.value == 1,
        "explicit switch recovers backup profile");
    CHECK_MESSAGE(sokoban::SaveStore(directory.path(), "profile-slot2").inspect()
            .disposition ==
            sokoban::SaveStore::InspectionDisposition::PrimaryValid,
        "recovered slot has a valid primary after switch");
}

void testFailedMarkerCommitRollsBackSwitch()
{
    TemporaryDirectory directory;
    {
        sokoban::SaveStore second(directory.path(), "profile-slot2");
        CHECK_MESSAGE(second.save(profileWithProgress(1)), "slot 2 seeded for rollback");
        sokoban::SaveStore third(directory.path(), "profile-slot3");
        CHECK_MESSAGE(third.save(profileWithProgress(2)), "slot 3 seeded for rollback");
    }

    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    sokoban::PlayerProfile active = manager.loadActiveProfile();
    std::optional<sokoban::PlayerProfile> third = manager.switchTo(2, active);
    CHECK_MESSAGE(third.has_value() && manager.activeSlot() == 2,
        "precondition switch to slot 3 succeeds");

    // A non-empty directory at the temporary path reliably prevents the
    // marker's atomic writer from creating its temporary file.
    const std::filesystem::path blockedTemporary =
        directory.path() / "active-slot.txt.tmp";
    std::filesystem::create_directories(blockedTemporary);
    std::ofstream(blockedTemporary / "blocker.txt") << "blocked";

    bool threw = false;
    try {
        (void)manager.switchTo(1, *third);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK_MESSAGE(threw, "marker commit failure is reported");
    CHECK_MESSAGE(manager.activeSlot() == 2,
        "failed switch keeps previous active slot");

    std::ifstream marker(directory.path() / "active-slot.txt");
    int markedSlot = 0;
    marker >> markedSlot;
    CHECK_MESSAGE(markedSlot == 3, "failed switch preserves previous marker");

    sokoban::PlayerProfile replacement = profileWithProgress(0);
    manager.saveProgress(replacement, true);
    CHECK_MESSAGE(manager.flush().allPersisted(),
        "post-rollback save reports durable completion");
    CHECK_MESSAGE(sokoban::SaveStore(directory.path(), "profile-slot3").load()
            .profile.currentPuzzle.value == 0,
        "post-failure saves still target previous slot");
    CHECK_MESSAGE(sokoban::SaveStore(directory.path(), "profile-slot2").load()
            .profile.currentPuzzle.value == 1,
        "failed destination is not used by later saves");
}

void testFailedOutgoingSavePreventsSlotSwitch()
{
    TemporaryDirectory directory;
    sokoban::SaveSlotManager manager(directory.path(), std::chrono::hours(1));
    (void)manager.loadActiveProfile();

    const sokoban::PlayerProfile committed = profileWithProgress(1);
    manager.saveProgress(committed, true);
    CHECK_MESSAGE(manager.flush().allPersisted(),
        "initial outgoing profile reports durable completion");

    const std::filesystem::path blockedTemporary =
        directory.path() / "profile.json.tmp";
    std::filesystem::create_directories(blockedTemporary);
    std::ofstream(blockedTemporary / "blocker.txt") << "blocked";

    const sokoban::PlayerProfile latest = profileWithProgress(3);
    manager.saveProgress(latest, true);
    bool threw = false;
    try {
        (void)manager.switchTo(1, latest);
    } catch (const std::runtime_error& error) {
        threw = std::string_view(error.what()).find(
                    "outgoing save slot could not be persisted") !=
            std::string_view::npos;
    }
    CHECK_MESSAGE(threw, "failed outgoing save prevents slot switching");
    CHECK_MESSAGE(manager.activeSlot() == 0,
        "failed outgoing save keeps the original slot active");
    CHECK_MESSAGE(manager.progressDiagnostics().pending &&
            !manager.progressDiagnostics().lastWriteSucceeded,
        "failed outgoing snapshot remains pending with failure diagnostics");
    CHECK_MESSAGE(manager.progressStatus().starts_with("Player profile save failed:"),
        "failed outgoing save status remains visible after rejected switch");

    std::ifstream committedStream(
        directory.path() / "profile.json", std::ios::binary);
    const std::string committedContents {
        std::istreambuf_iterator<char>(committedStream),
        std::istreambuf_iterator<char>() };
    committedStream.close();
    CHECK_MESSAGE(sokoban::decodePlayerProfile(committedContents).profile == committed,
        "rejected switch leaves the last committed outgoing profile intact");

    std::filesystem::remove_all(blockedTemporary);
    manager.saveProgress(latest, true);
    const std::optional<sokoban::PlayerProfile> switched =
        manager.switchTo(1, latest);
    CHECK_MESSAGE(switched.has_value() && manager.activeSlot() == 1,
        "resubmitting after storage recovery permits the switch");
    CHECK_MESSAGE(sokoban::SaveStore(directory.path()).load().profile == latest,
        "successful retry persists the newest outgoing profile");
}

void testDeletionFailurePreservesSummaryAndFiles()
{
    TemporaryDirectory directory;
    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    const sokoban::PlayerProfile active = manager.loadActiveProfile();
    const std::filesystem::path primary = directory.path() / "profile-slot2.json";
    const std::filesystem::path backup =
        directory.path() / "profile-slot2.backup.json";

    {
        sokoban::SaveStore second(directory.path(), "profile-slot2");
        CHECK_MESSAGE(second.save(profileWithProgress(1)), "slot 2 seeded for delete failure");
    }
    CHECK_MESSAGE(manager.slotSummaries(active, puzzleTargets)[1].state ==
            sokoban::SaveSlotState::Ready,
        "slot 2 summary is primed before deletion failure");

    // A non-empty directory cannot be removed by std::filesystem::remove.
    // It deterministically exercises the error path without relying on OS
    // file-lock or permission behavior.
    std::filesystem::remove(primary);
    std::filesystem::create_directories(primary);
    std::ofstream(primary / "blocker.txt") << "blocked";
    std::ofstream(backup) << "backup must remain";

    const sokoban::SaveSlotManager::DeleteResult result = manager.deleteSlot(1);
    CHECK_MESSAGE(result.succeeded, "deletion commits before artifact cleanup");
    CHECK_MESSAGE(result.cleanupPending, "partial cleanup is reported");
    CHECK_MESSAGE(result.message.find("profile-slot2.json") != std::string::npos,
        "cleanup warning identifies the path");
    CHECK_MESSAGE(std::filesystem::exists(primary / "blocker.txt"),
        "blocked primary artifact remains for later cleanup");
    CHECK_MESSAGE(!std::filesystem::exists(backup),
        "cleanup continues to remove other recovery candidates");
    CHECK_MESSAGE(std::filesystem::is_regular_file(
            directory.path() / "profile-slot2.deleted"),
        "deletion marker remains while cleanup is pending");
    CHECK_MESSAGE(manager.slotSummaries(active, puzzleTargets)[1].state ==
            sokoban::SaveSlotState::Empty,
        "committed deletion immediately empties the cached summary");

    const std::optional<sokoban::PlayerProfile> deleted =
        manager.switchTo(1, active);
    CHECK_MESSAGE(deleted && deleted->progressEmpty(),
        "cleanup failure cannot resurrect the deleted slot");
}

void testDeletionRemovesEveryRecoverableArtifact()
{
    TemporaryDirectory directory;
    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    const sokoban::PlayerProfile active = manager.loadActiveProfile();
    const sokoban::SaveStore slot(directory.path(), "profile-slot2");
    const std::string profile = profileWithProgress(3).serialize(
        sokoban::ProfileSections::ProgressOnly);
    for (const std::filesystem::path& artifact :
         slot.recoverableArtifactPaths()) {
        std::ofstream(artifact, std::ios::binary) << profile;
    }
    const std::filesystem::path diagnostic =
        slot.primaryPath().string() + ".corrupt-diagnostic";
    std::ofstream(diagnostic, std::ios::binary) << profile;

    CHECK_MESSAGE(manager.deleteSlot(1).succeeded,
        "slot with every recovery artifact deletes successfully");
    for (const std::filesystem::path& artifact :
         slot.recoverableArtifactPaths()) {
        CHECK_MESSAGE(!std::filesystem::exists(artifact),
            "deleted slot has no eligible recovery artifact");
    }
    CHECK_MESSAGE(std::filesystem::is_regular_file(slot.deletionMarkerPath()),
        "complete deletion retains its commit marker");
    CHECK_MESSAGE(std::filesystem::is_regular_file(diagnostic),
        "non-recoverable corrupt diagnostics are preserved");

    sokoban::SaveSlotManager reopened(directory.path(), instantWrites);
    const std::optional<sokoban::PlayerProfile> loaded =
        reopened.switchTo(1, active);
    CHECK_MESSAGE(loaded && loaded->progressEmpty(),
        "reopening cannot recover deleted temporary or displaced data");
    reopened.saveProgress(profileWithProgress(1), true);
    CHECK_MESSAGE(reopened.flush().allPersisted(),
        "new save reports durable completion after deletion");
    CHECK_MESSAGE(!std::filesystem::exists(slot.deletionMarkerPath()),
        "a successful new save replaces the deletion marker");
    CHECK_MESSAGE(sokoban::SaveStore(directory.path(), "profile-slot2").load()
            .profile.currentPuzzle.value == 1,
        "the replacement slot loads its new progress");
}

void testDeletionMarkerFailurePreservesTheSlot()
{
    TemporaryDirectory directory;
    sokoban::SaveSlotManager manager(directory.path(), instantWrites);
    const sokoban::PlayerProfile active = manager.loadActiveProfile();
    sokoban::SaveStore slot(directory.path(), "profile-slot2");
    CHECK_MESSAGE(slot.save(profileWithProgress(2)),
        "slot is seeded before marker failure");
    const std::filesystem::path blockedTemporary =
        slot.deletionMarkerPath().string() + ".tmp";
    std::filesystem::create_directories(blockedTemporary);
    std::ofstream(blockedTemporary / "blocker.txt") << "blocked";

    const sokoban::SaveSlotManager::DeleteResult result = manager.deleteSlot(1);
    CHECK_MESSAGE(!result.succeeded, "uncommitted deletion reports failure");
    CHECK_MESSAGE(std::filesystem::is_regular_file(slot.primaryPath()),
        "marker failure leaves the primary save intact");
    CHECK_MESSAGE(manager.slotSummaries(active, puzzleTargets)[1].state ==
            sokoban::SaveSlotState::Ready,
        "marker failure preserves the saved-slot summary");
}

void testActiveDeletionDiscardsPendingSnapshotWithCleanupFailure()
{
    TemporaryDirectory directory;
    sokoban::SaveSlotManager manager(directory.path(), std::chrono::hours(1));
    (void)manager.loadActiveProfile();
    const std::filesystem::path blockedTemporary =
        directory.path() / "profile.json.tmp";
    std::filesystem::create_directories(blockedTemporary);
    std::ofstream(blockedTemporary / "blocker.txt") << "blocked";
    manager.saveProgress(profileWithProgress(3), false);

    const sokoban::SaveSlotManager::DeleteResult result = manager.deleteSlot(0);
    CHECK_MESSAGE(result.succeeded && result.cleanupPending,
        "active deletion commits despite a blocked recovery artifact");
    CHECK_MESSAGE(!manager.progressDiagnostics().pending,
        "committed deletion discards the retained failed snapshot");
    const sokoban::SaveSlotManager::FlushResult afterDeletion = manager.flush();
    CHECK_MESSAGE(afterDeletion.progress.outcome ==
            sokoban::AsyncSaveStore::PersistenceOutcome::Persisted &&
            afterDeletion.progress.requestedRevision == 0 &&
            afterDeletion.progress.persistedRevision == 0,
        "committed deletion starts a fresh progress revision epoch");
    std::filesystem::remove_all(blockedTemporary);

    sokoban::SaveSlotManager reopened(directory.path(), instantWrites);
    CHECK_MESSAGE(reopened.loadActiveProfile().progressEmpty(),
        "discarded pending progress cannot return after restart");
}

void testFailedActiveDeletionRetainsItsPendingSnapshot()
{
    TemporaryDirectory directory;
    sokoban::SaveSlotManager manager(directory.path(), std::chrono::hours(1));
    (void)manager.loadActiveProfile();
    const sokoban::SaveStore slot(directory.path());
    const std::filesystem::path blockedTemporary =
        slot.deletionMarkerPath().string() + ".tmp";
    std::filesystem::create_directories(blockedTemporary);
    std::ofstream(blockedTemporary / "blocker.txt") << "blocked";
    const sokoban::PlayerProfile latest = profileWithProgress(3);
    manager.saveProgress(latest, false);

    const sokoban::SaveSlotManager::DeleteResult result = manager.deleteSlot(0);
    CHECK_MESSAGE(!result.succeeded, "active marker failure rejects deletion");
    CHECK_MESSAGE(manager.progressDiagnostics().pending,
        "rejected deletion retains the queued active snapshot");

    std::filesystem::remove_all(blockedTemporary);
    manager.saveProgress(latest, true);
    CHECK_MESSAGE(manager.flush().allPersisted(),
        "retained snapshot reports durable completion after retry");
    CHECK_MESSAGE(sokoban::SaveStore(directory.path()).load().profile == latest,
        "queued progress remains persistable after deletion fails");
}

} // namespace

int main()
{
    testFreshInstallWritesNothing();
    testCampaignProgressUsesSeparateSlotsAndSharedSettings();
#if SOKOBAN_ENABLE_DEBUG_UI
    testWipeProgressAcrossCampaigns();
#endif
    testUnsupportedActiveDataStopsLoading();
    testInterruptedActiveSlotMarkerRecovery();
    testOverworldTargetSummaries();
    testSharedSettingsWinOverSlotCopies();
    testObsoleteSavesStartFresh();
    testSummariesSwitchingAndDeletion();
    testSummaryCacheInvalidation();
    testSlotInspectionIsNonMutating();
    testFailedOutgoingSavePreventsSlotSwitch();
    testFailedMarkerCommitRollsBackSwitch();
    testDeletionFailurePreservesSummaryAndFiles();
    testDeletionRemovesEveryRecoverableArtifact();
    testDeletionMarkerFailurePreservesTheSlot();
    testActiveDeletionDiscardsPendingSnapshotWithCleanupFailure();
    testFailedActiveDeletionRetainsItsPendingSnapshot();

    if (failures == 0) {
        std::cout << "SaveSlotManagerTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "SaveSlotManagerTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
