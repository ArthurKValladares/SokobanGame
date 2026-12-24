#include "TestHarness.hpp"
#include "ScopedTestDirectory.hpp"

#include "engine/CampaignLibrary.hpp"
#include "engine/CampaignContent.hpp"
#include "engine/CampaignSession.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/SaveSlotManager.hpp"

#include <array>
#include <iostream>
#include <utility>

namespace {

using namespace sokoban;

CampaignSession configuredCampaign()
{
    CampaignSession campaign;
    campaign.setPuzzleIds({ { 77 }, { 5 }, { 13 } });
    campaign.setOverworldTargets({
        { 5 },
        { 13 },
        { 77 },
        { 77 },
    });
    return campaign;
}

void testCatalogAndProfileRestore()
{
    TEST("catalogAndProfileRestore");
    CampaignSession campaign = configuredCampaign();
    PlayerProfile profile;

    CHECK(campaign.puzzleExists({ 77 }));
    CHECK(!campaign.puzzleExists({ 6 }));
    CHECK(campaign.overworldTargets().size() == 3);
    CHECK(campaign.restoreProfileLocation(profile));
    CHECK(profile.progressEmpty());
    CHECK(campaign.inOverworld());
    CHECK(!campaign.startPuzzle(profile, { 99 }));
    CHECK(campaign.startPuzzle(profile, { 77 }));
    CHECK(!campaign.inOverworld());
    CHECK(campaign.currentPuzzle() == (PuzzleId { 77 }));

    PlayerProfile invalidPuzzle;
    invalidPuzzle.worldContext = PlayerProfile::WorldContext::Puzzle;
    invalidPuzzle.currentPuzzle = { 94 };
    CHECK(!campaign.restoreProfileLocation(invalidPuzzle));
    CHECK(campaign.inOverworld());
    CHECK(invalidPuzzle.worldContext == PlayerProfile::WorldContext::Overworld);
}

void testCampaignCountsOnlySelectorTargets()
{
    TEST("campaignCountsOnlySelectorTargets");
    CampaignSession campaign;
    campaign.setPuzzleIds({ { 77 }, { 5 }, { 13 } });
    campaign.setOverworldTargets({ { 5 }, { 13 } });
    CHECK(campaign.overworldTargets().size() == 2);

    PlayerProfile profile;
    profile.recordPuzzleCompletion({ 5 }, 3, 1.0);
    profile.recordPuzzleCompletion({ 13 }, 3, 1.0);
    CHECK(campaign.allTargetsCompleted(profile));

    bool rejected = false;
    try {
        campaign.setOverworldTargets(
            { { 5 }, { 77 }, { 13 }, { 44 } });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
    CHECK(campaign.overworldTargets().size() == 2);

    campaign.setOverworldTargets({ { 5 }, { 77 }, { 13 } });
    profile.recordPuzzleCompletion({ 77 }, 3, 1.0);
    CHECK(campaign.allTargetsCompleted(profile));
}

void testSelectorInteractionRequiresAllLivingPlayersTogether()
{
    TEST("selectorInteractionRequiresAllLivingPlayersTogether");
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = {
            { "..." },
            { "C  " },
        },
        .selectors = {
            { .id = 1, .cell = { 0, 0, 1 }, .target = PuzzleId { 5 } },
            { .id = 2, .cell = { 1, 0, 1 }, .target = PuzzleId { 77 } },
        },
    }, "selector interaction");

    GameState state;
    CHECK(CampaignSession::selectorForInteraction(puzzleBoard, state) == nullptr);
    state.players.push_back({ .cell = { 0, 0, 1 } });
    const Puzzle::PuzzleSelector* selector =
        CampaignSession::selectorForInteraction(puzzleBoard, state);
    CHECK(selector != nullptr && selector->id == 1);

    state.players.push_back({ .cell = { 0, 0, 1 } });
    selector = CampaignSession::selectorForInteraction(puzzleBoard, state);
    CHECK(selector != nullptr && selector->id == 1);
    state.players[1].cell = { 1, 0, 1 };
    CHECK(CampaignSession::selectorForInteraction(puzzleBoard, state) == nullptr);
    state.players[1].cell = { 0, 0, 1 };
    state.players[1].dead = true;
    CHECK(CampaignSession::selectorForInteraction(puzzleBoard, state) == nullptr);
    state.players[1].dead = false;
    state.players[1].cell = { 2, 0, 1 };
    CHECK(CampaignSession::selectorForInteraction(puzzleBoard, state) == nullptr);
}

void testAuthoredOrderAppliesToIndividualFlags()
{
    TEST("authoredOrderAppliesToIndividualFlags");
    CampaignSession campaign = configuredCampaign();
    const PuzzleId first { 5 };
    const PuzzleId second { 77 };
    const PuzzleId other { 13 };
    const std::array flags {
        OverworldSelectorRuntime { .runtimeId = 1, .target = first, .prerequisites = { 2, 3 } },
        OverworldSelectorRuntime { .runtimeId = 2, .target = second },
        OverworldSelectorRuntime { .runtimeId = 3, .target = other },
        OverworldSelectorRuntime { .runtimeId = 4, .target = first },
    };
    campaign.setAuthoredSelectorOrder(flags);
    PlayerProfile profile;
    CHECK(campaign.selectorViewState(profile, second, 2).status == PuzzleSelectorStatus::Playable);
    CHECK(campaign.selectorViewState(profile, first, 1).status == PuzzleSelectorStatus::Unavailable);
    CHECK(campaign.selectorViewState(profile, first, 4).status == PuzzleSelectorStatus::Playable);
    CHECK(!campaign.enterSelector(profile, first, {}, 1));
    profile.recordPuzzleCompletion(second, 1, 1.0);
    CHECK(campaign.selectorViewState(profile, first, 1).status == PuzzleSelectorStatus::Unavailable);
    profile.recordPuzzleCompletion(other, 1, 1.0);
    CHECK(campaign.selectorViewState(profile, first, 1).status == PuzzleSelectorStatus::Playable);
    profile.recordPuzzleCompletion(first, 1, 1.0);
    CHECK(campaign.selectorViewState(profile, first, 4).status == PuzzleSelectorStatus::Solved);
    CHECK(campaign.allTargetsCompleted(profile));
}

void testSelectorWorksDuringAnUnrelatedPatrol()
{
    TEST("selectorWorksDuringAnUnrelatedPatrol");
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { ".......", ".......", "......." },
            { " }     ", "       ", " C     " } },
        .selectors = {
            { 1, { 1, 2, 1 }, PuzzleId { 13 } },
            { 2, { 2, 2, 1 }, PuzzleId { 5 } },
            { 3, { 3, 2, 1 }, PuzzleId { 77 } },
        },
    }, "selector with robot patrol");

    GameplaySession gameplay;
    gameplay.reset(puzzleBoard);
    CHECK(rules::hasPendingMotion(puzzleBoard, gameplay.state()));
    CHECK(CampaignSession::selectorForInteraction(puzzleBoard, gameplay) ==
        &puzzleBoard.selectors()[0]);
    CHECK(gameplay.tryStartNextAction(puzzleBoard, {}));
    CHECK(gameplay.moving());
    CHECK(CampaignSession::selectorForInteraction(puzzleBoard, gameplay) ==
        &puzzleBoard.selectors()[0]);

    gameplay.queueMove(MoveDirection::Right);
    CHECK(gameplay.tryStartNextAction(puzzleBoard, {}));
    CHECK(CampaignSession::selectorForInteraction(puzzleBoard, gameplay) == nullptr);
    gameplay.advanceActiveAction(gameplay.stepDurationSeconds());
    gameplay.completeActiveAction();
    CHECK(gameplay.moving());
    CHECK(CampaignSession::selectorForInteraction(puzzleBoard, gameplay) ==
        &puzzleBoard.selectors()[1]);

    CampaignSession campaign = configuredCampaign();
    PlayerProfile profile;
    campaign.startNewGame(profile);
    campaign.finishWorldLoad(profile);
    CHECK(campaign.enterSelector(profile, { 5 }, gameplay.snapshot()));
    CHECK(campaign.currentPuzzle() == (PuzzleId { 5 }));
    (void)campaign.completePuzzle(profile, 3);
    CHECK(campaign.inOverworld());
    const auto returned = campaign.prepareWorldLoad(profile).snapshot;
    CHECK(returned.has_value());
    if (returned) {
        GameplaySession restored;
        CHECK(restored.restore(puzzleBoard, *returned, true));
        CHECK(CampaignSession::selectorForInteraction(puzzleBoard, restored) ==
            &puzzleBoard.selectors()[1]);
    }
}

void testSelectorWaitsForPartyMotion()
{
    TEST("selectorWaitsForPartyMotion");
    const Puzzle conveyor = Puzzle::loadFromDefinition({
        .layers = { { "..." }, { "C> " } },
        .selectors = { { 1, { 1, 0, 1 }, PuzzleId { 5 } } },
    }, "selector on conveyor");
    GameplaySession gameplay;
    gameplay.reset(conveyor);
    gameplay.queueMove(MoveDirection::Right);
    CHECK(gameplay.tryStartNextAction(conveyor, {}));
    gameplay.advanceActiveAction(gameplay.activeActionRemainingSeconds());
    gameplay.completeActiveAction();
    CHECK(CampaignSession::selectorForInteraction(conveyor, gameplay.state()) ==
        &conveyor.selectors()[0]);
    CHECK(rules::hasPendingMotion(conveyor, gameplay.state()));
    CHECK(CampaignSession::selectorForInteraction(conveyor, gameplay) == nullptr);

    const Puzzle platform = Puzzle::loadFromLayers(
        { { "......" }, { "  }   " }, { "  C   " } },
        "robot carrying a hero");
    gameplay.reset(platform);
    CHECK(gameplay.readyForPuzzleSelection(platform));
    CHECK(gameplay.tryStartNextAction(platform, {}));
    CHECK(!gameplay.readyForPuzzleSelection(platform));
}

void testSelectorEntryAndBothCheckpointKinds()
{
    TEST("selectorEntryAndBothCheckpointKinds");
    CampaignSession campaign = configuredCampaign();
    PlayerProfile profile;
    campaign.startNewGame(profile);
    campaign.finishWorldLoad(profile);

    GameplaySession::Snapshot overworld;
    overworld.playerMoveCount = 6;
    CHECK(campaign.enterSelector(profile, { 13 }, overworld));
    CHECK(!campaign.inOverworld());
    CHECK(profile.overworldCheckpoint.has_value());
    CHECK(profile.overworldCheckpoint->topologyFingerprint == 0);
    CHECK(profile.overworldCheckpoint->activeScreen == 1);
    CHECK(profile.overworldCheckpoint->session.playerMoveCount == 6);
    CHECK(profile.worldContext == PlayerProfile::WorldContext::Puzzle);

    campaign.finishWorldLoad(profile);
    campaign.addElapsedTime(1.25f);
    GameplaySession::Snapshot puzzle;
    puzzle.playerMoveCount = 7;
    puzzle.undoStack.resize(1);
    const GameplaySession::Action* undoStorage = puzzle.undoStack.data();
    campaign.writeCheckpoint(profile, std::move(puzzle));
    CHECK(profile.activePuzzle.has_value());
    CHECK(profile.activePuzzle->session.playerMoveCount == 7);
    CHECK(profile.activePuzzle->session.undoStack.data() == undoStorage);
    CHECK(profile.activePuzzle->elapsedSeconds == 1.25);

    CampaignSession resumed = configuredCampaign();
    CHECK(resumed.restoreProfileLocation(profile));
    CHECK(!resumed.inOverworld());
    const CampaignSession::WorldRestore puzzleRestore =
        resumed.prepareWorldLoad(profile);
    CHECK(puzzleRestore.checkpointMatched);
    CHECK(puzzleRestore.snapshot.has_value());
    CHECK(puzzleRestore.snapshot->playerMoveCount == 7);

    const CampaignSession::PuzzleCompleted completed =
        resumed.completePuzzle(profile, 7);
    CHECK(completed.puzzle == (PuzzleId { 13 }));
    CHECK(resumed.inOverworld());
    const CampaignSession::WorldRestore overworldRestore =
        resumed.prepareWorldLoad(profile);
    CHECK(overworldRestore.checkpointMatched);
    CHECK(overworldRestore.snapshot.has_value());
    CHECK(overworldRestore.snapshot->playerMoveCount == 6);
}

void testOverworldTopologyCheckpointValidation()
{
    TEST("overworldTopologyCheckpointValidation");
    CampaignSession campaign = configuredCampaign();
    campaign.setOverworldTopology(1234, { 9, 4 }, 4);
    PlayerProfile profile;
    campaign.startNewGame(profile);
    CHECK(campaign.activeOverworldScreen() == 4);
    CHECK(campaign.overworldScreenDiscovered(profile, 4));
    CHECK(!campaign.overworldScreenDiscovered(profile, 9));
    CHECK(!campaign.transitionOverworldScreen(profile, 7));
    CHECK(campaign.transitionOverworldScreen(profile, 9));
    CHECK(campaign.overworldScreenDiscovered(profile, 4));
    CHECK(campaign.overworldScreenDiscovered(profile, 9));
    CHECK(profile.overworldDiscovery.screens ==
        std::vector<OverworldScreenId>({ 4, 9 }));

    GameplaySession::Snapshot snapshot;
    snapshot.playerMoveCount = 12;
    campaign.writeCheckpoint(profile, snapshot);
    CHECK(profile.overworldCheckpoint.has_value());
    CHECK(profile.overworldCheckpoint->topologyFingerprint == 1234);
    CHECK(profile.overworldCheckpoint->activeScreen == 9);

    CampaignSession resumed = configuredCampaign();
    resumed.setOverworldTopology(1234, { 4, 9 }, 4);
    CHECK(resumed.restoreProfileLocation(profile));
    CHECK(resumed.activeOverworldScreen() == 9);
    CHECK(resumed.overworldScreenDiscovered(profile, 4));
    CHECK(resumed.overworldScreenDiscovered(profile, 9));
    const CampaignSession::WorldRestore restore =
        resumed.prepareWorldLoad(profile);
    CHECK(restore.checkpointMatched);
    CHECK(restore.snapshot.has_value());
    CHECK(restore.snapshot->playerMoveCount == 12);

    CampaignSession changed = configuredCampaign();
    changed.setOverworldTopology(5678, { 4, 9 }, 4);
    CHECK(!changed.restoreProfileLocation(profile));
    CHECK(changed.activeOverworldScreen() == 4);
    CHECK(!profile.overworldCheckpoint.has_value());
    CHECK(profile.overworldDiscovery.topologyFingerprint == 5678);
    CHECK(profile.overworldDiscovery.screens ==
        std::vector<OverworldScreenId>({ 4 }));
    CHECK(profile.worldContext == PlayerProfile::WorldContext::Overworld);
}

void testIndependentCompletionAndAllTargets()
{
    TEST("independentCompletionAndAllTargets");
    CampaignSession campaign = configuredCampaign();
    PlayerProfile profile;
    campaign.startNewGame(profile);

    CHECK(campaign.selectorViewState(profile, { 5 }).status ==
        PuzzleSelectorStatus::Playable);
    CHECK(campaign.selectorViewState(profile, { 77 }).status ==
        PuzzleSelectorStatus::Playable);
    CHECK(campaign.selectorViewState(profile, { 13 }).status ==
        PuzzleSelectorStatus::Playable);
    CHECK(campaign.startPuzzle(profile, { 13 }));
    CHECK(profile.currentPuzzle.value == 13);
    campaign.addElapsedTime(3.0f);
    CampaignSession::PuzzleCompleted first =
        campaign.completePuzzle(profile, 4);
    CHECK(first.puzzle == (PuzzleId { 13 }));
    CHECK(first.moves == 4);
    CHECK(first.timeSeconds == 3.0);
    CHECK(first.newBestMoves);
    CHECK(first.newBestTime);
    CHECK(!first.gameCompleted);
    CHECK(profile.puzzleCompleted({ 13 }));
    CHECK(!campaign.allTargetsCompleted(profile));
    CHECK(campaign.selectorViewState(profile, { 77 }).status ==
        PuzzleSelectorStatus::Playable);

    CHECK(campaign.startPuzzle(profile, { 5 }));
    campaign.addElapsedTime(2.0f);
    const CampaignSession::PuzzleCompleted middle =
        campaign.completePuzzle(profile, 3);
    CHECK(!middle.gameCompleted);
    CHECK(campaign.selectorViewState(profile, { 5 }).status ==
        PuzzleSelectorStatus::Solved);
    CHECK(campaign.selectorViewState(profile, { 77 }).status ==
        PuzzleSelectorStatus::Playable);

    CHECK(campaign.startPuzzle(profile, { 77 }));
    const CampaignSession::PuzzleCompleted final =
        campaign.completePuzzle(profile, 2);
    CHECK(final.gameCompleted);
    CHECK(campaign.allTargetsCompleted(profile));
    CHECK(profile.puzzleCompleted({ 77 }));
}

void testAdjacentSelectorsReturnToEntryFlag()
{
    TEST("adjacentSelectorsReturnToEntryFlag");
    const Puzzle map = Puzzle::loadFromDefinition({
        .layers = { { ".." }, { "C " } },
        .selectors = {
            { 1, { 0, 0, 1 }, PuzzleId { 20 } },
            { 2, { 1, 0, 1 }, PuzzleId { 21 } },
        },
    }, "adjacent selectors");
    CampaignSession campaign;
    campaign.setPuzzleIds({ { 20 }, { 21 } });
    campaign.setOverworldSelectors(map.selectors());
    GameplaySession gameplay;
    gameplay.reset(map);
    const auto entry = gameplay.snapshot();
    PlayerProfile profile;
    CHECK(campaign.enterSelector(profile, { 20 }, entry));
    (void)campaign.completePuzzle(profile, 2);
    CHECK(campaign.inOverworld());
    CHECK(profile.puzzleCompleted({ 20 }));
    CHECK(!profile.puzzleCompleted({ 21 }));
    const auto saved = decodePlayerProfile(profile.serialize());
    CHECK(campaign.prepareWorldLoad(saved).snapshot == entry);
}

void testPuzzleOnlyTimingAndDeferredCheckpoint()
{
    TEST("puzzleOnlyTimingAndDeferredCheckpoint");
    CampaignSession campaign = configuredCampaign();
    PlayerProfile profile;
    campaign.startNewGame(profile);
    campaign.addElapsedTime(5.0f);
    CHECK(campaign.puzzleElapsedSeconds() == 0.0);

    CHECK(campaign.startPuzzle(profile, { 77 }));
    campaign.addElapsedTime(1.5f);
    CHECK(campaign.puzzleElapsedSeconds() == 1.5);
    CHECK(!campaign.deferCheckpoint());
    CHECK(!campaign.updateDeferredCheckpoint(1.9f, false, false));
    CHECK(campaign.updateDeferredCheckpoint(0.2f, false, false));
    CHECK(!campaign.updateDeferredCheckpoint(1.0f, false, true));
}

void testPlayPublishedCampaignAndReloadProgress()
{
    TEST("playPublishedCampaignAndReloadProgress");
    const ScopedTestDirectory temporary("sokoban-campaign-play");
    const auto& saves = temporary.path();
    const CampaignLibrary library(saves, {});
    const auto first = library.create("Garden");
    const auto other = library.create("Island");
    MakerDraftStore drafts(saves / "maker-drafts", library.openWorkspace(first) / "maker-drafts");
    Puzzle::Definition definition;
    definition.layers = { { "....." }, { " C  E" } };
    const auto savedPuzzle = drafts.save("Garden path", definition);
    auto authoredWorld = drafts.loadOverworld("Overworld");
    auto& selector = authoredWorld.definitions.at(0).definition.selectors.at(0);
    selector.draftId = savedPuzzle.id;
    selector.draftName = savedPuzzle.name;
    drafts.saveOverworld("Overworld", authoredWorld, true);
    const auto revision = library.publish(first);
    const auto installed = library.get(first.id);
    CHECK(installed.contentRoot != first.contentRoot);
    CHECK(installed.contentRoot == revision.contentRoot);
    auto content = loadCampaignContent(installed.contentRoot);
    const auto& catalog = content.puzzles;
    const auto& world = content.overworld.value().board();
    auto& campaign = content.session;
    PlayerProfile profile;
    campaign.startNewGame(profile);
    GameplaySession gameplay;
    gameplay.reset(world);
    campaign.finishWorldLoad(profile);
    const auto stepRight = [&](const Puzzle& puzzleBoard) {
        gameplay.queueMove(MoveDirection::Right);
        CHECK(gameplay.tryStartNextAction(puzzleBoard, {}));
        gameplay.advanceActiveAction(gameplay.stepDurationSeconds());
        gameplay.completeActiveAction();
    };
    CHECK(CampaignSession::selectorForInteraction(world, gameplay) == nullptr);
    stepRight(world);
    const auto* flag = CampaignSession::selectorForInteraction(world, gameplay);
    CHECK(flag && flag->target);
    if (!flag || !flag->target) return;
    const auto target = *flag->target;
    CHECK(campaign.enterSelector(profile, target, gameplay.snapshot(), flag->id));
    const auto* entry = catalog.find(campaign.currentPuzzle());
    CHECK(entry != nullptr);
    if (!entry) return;
    const auto puzzle = Puzzle::loadFromFile(entry->path);
    gameplay.reset(puzzle);
    campaign.finishWorldLoad(profile);
    CHECK(!rules::isAtUnlockedEnd(puzzle, gameplay.state()));
    stepRight(puzzle);
    stepRight(puzzle);
    CHECK(!rules::isAtUnlockedEnd(puzzle, gameplay.state()));
    stepRight(puzzle);
    CHECK(rules::isAtUnlockedEnd(puzzle, gameplay.state()));
    const auto result = campaign.completePuzzle(profile, gameplay.playerMoveCount());
    CHECK(result.gameCompleted && result.moves == 3);
    CHECK(campaign.inOverworld());
    const auto restore = campaign.prepareWorldLoad(profile);
    CHECK(restore.checkpointMatched && restore.snapshot);
    if (!restore.snapshot) return;
    CHECK(gameplay.restore(world, *restore.snapshot, true));
    CHECK(CampaignSession::selectorForInteraction(world, gameplay) == flag);
    campaign.finishWorldLoad(profile);
    campaign.writeCheckpoint(profile, gameplay.snapshot());
    {
        SaveSlotManager slots(saves, campaignProgressDirectory(saves, installed));
        slots.saveProgress(profile, true);
        CHECK(slots.flush().allPersisted());
    }

    SaveSlotManager otherSlots(saves, campaignProgressDirectory(saves, other));
    CHECK(otherSlots.loadActiveProfile().progressEmpty());
    SaveSlotManager reopened(saves, campaignProgressDirectory(saves, library.get(first.id)));
    auto saved = reopened.loadActiveProfile();
    auto resumed = loadCampaignContent(installed.contentRoot).session;
    CHECK(resumed.restoreProfileLocation(saved));
    CHECK(resumed.inOverworld() && resumed.allTargetsCompleted(saved));
    CHECK(resumed.selectorViewState(saved, target, flag->id).status == PuzzleSelectorStatus::Solved);
    CHECK(resumed.prepareWorldLoad(saved).snapshot == gameplay.snapshot());
}

} // namespace

int main()
{
    try {
    testCatalogAndProfileRestore();
    testAuthoredOrderAppliesToIndividualFlags();
    testCampaignCountsOnlySelectorTargets();
    testSelectorInteractionRequiresAllLivingPlayersTogether();
    testSelectorWorksDuringAnUnrelatedPatrol();
    testSelectorWaitsForPartyMotion();
    testSelectorEntryAndBothCheckpointKinds();
    testOverworldTopologyCheckpointValidation();
    testIndependentCompletionAndAllTargets();
    testAdjacentSelectorsReturnToEntryFlag();
    testPuzzleOnlyTimingAndDeferredCheckpoint();
    testPlayPublishedCampaignAndReloadProgress();
    } catch (const std::exception& error) {
        std::cerr << "UNCAUGHT: " << error.what() << '\n';
        return 1;
    }

    if (failures == 0) {
        std::cout << "CampaignSessionTests: " << checks
                  << " checks passed\n";
        return 0;
    }
    std::cerr << "CampaignSessionTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
