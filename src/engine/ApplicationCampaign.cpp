#include "engine/Application.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/BoardSketch.hpp"
#include "engine/DemoMode.hpp"
#include "engine/Log.hpp"
#include "engine/PathText.hpp"
#include "engine/text/ShellText.hpp"
#if SOKOBAN_ENABLE_DEBUG_UI
#include "engine/ApplicationTools.hpp"
#include "engine/Rules.hpp"
#include "engine/SolutionStore.hpp"
#endif

#include <exception>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// Where the player is: the campaign and save slot being played, the world
// loaded for them, moving between worlds, and loading ahead of the player.

namespace sokoban {

void Application::loadCurrentWorld(bool previewEmptySlot)
{
    overworldFogReveal_.reset();
    refreshPuzzleCatalogIfNeeded();
    if (!campaign_.inOverworld() && !campaign_.puzzleExists(campaign_.currentPuzzle())) {
        restoreProfileLocation();
    }
    const CampaignSession::WorldRestore restore =
        campaign_.prepareWorldLoad(playerProfile_);

    const std::optional<PuzzleId> location = campaign_.inOverworld()
        ? std::nullopt
        : std::optional<PuzzleId> { campaign_.currentPuzzle() };
    // Stands in for the puzzle that the campaign takes it for.
    const bool pictured = boardPictures_ && location;
    const std::filesystem::path path = pictured ? std::filesystem::path(options_.boardFile)
        : campaign_.inOverworld() ? (overworldMap_ ? overworldRoot() : overworldPath())
                                  : puzzlePath(campaign_.currentPuzzle());

    auto puzzleDefinition = pictured ? std::optional { boardSketch::load(path) }
        : location ? std::optional { Puzzle::loadDefinitionFromFile(path) } : std::nullopt;
    Puzzle loadedPuzzle = puzzleDefinition
        ? Puzzle::loadFromDefinition(*puzzleDefinition, pathText(path))
        : catalogOverworldBoard();

    const bool restored = applyPuzzle(
        std::move(loadedPuzzle),
        restore.snapshot ? &*restore.snapshot : nullptr,
        shippedPuzzles_ && !pictured ? location : std::nullopt,
        campaign_.inOverworld() && overworldMap_.has_value());
    if (shippedPuzzles_ && !pictured) {
        playedGround_.open((campaign_.inOverworld() && overworldMap_
            ? path / "layout.json" : path).lexically_relative(activeCampaign_.contentRoot));
    }
    if (restore.checkpointMatched && !restored) {
        log::warning(log::Category::Persistence)
            << "Discarded invalid gameplay checkpoint for "
            << (campaign_.inOverworld() ? "the overworld" : "puzzle");
        if (campaign_.inOverworld()) {
            playerProfile_.overworldCheckpoint.reset();
        } else {
            playerProfile_.activePuzzle.reset();
        }
    }
    if (!previewEmptySlot) campaign_.finishWorldLoad(playerProfile_);
#if SOKOBAN_ENABLE_DEBUG_UI
    draftWorldLoaded_ = false;
    if (location && developerFilesWritable() && shippedPuzzles_) {
        const auto& state = played_.session.state();
        const EntityId firstController = state.players.empty()
            ? invalidEntityId : rules::playerControllerId(state, 0);
        // A validated empty history starts on the authored board. The
        // controller and ambient-motion flag are independent of that history.
        const bool atAuthoredStart = !restored ||
            (restore.snapshot->undoStack.empty() && !played_.session.automaticMotionPaused() &&
                played_.session.activeHeroController() == firstController);
        if (atAuthoredStart) {
            solveCapture_ = std::make_unique<solution::SolveToStore>(solution::SolveToStore {
                .name = "puzzle" + std::to_string(location->value),
                .definition = std::move(*puzzleDefinition),
                .playingDraft = false,
            });
        }
    }
    tools_->puzzleEditor.setPlayingDraft(false);
    tools_->puzzleEditor.setEditingDocument(false);
    tools_->hoverCell.reset();
    tools_->pickedCell.reset();
#endif
    if (!previewEmptySlot) checkpointCurrentWorld(true);
    upcomingAssetPrefetchPending_ = true;

    log::debug(log::Category::Gameplay)
        << "player entered "
        << (campaign_.inOverworld() ? "the overworld" : "puzzle");
}

bool Application::applyPuzzle(
    Puzzle puzzleBoard,
    const GameplaySession::Snapshot* snapshot,
    std::optional<PuzzleId> location,
    bool composedOverworld)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    solveCapture_.reset();
#endif
    // A world change makes speculative work for the prior world irrelevant,
    // and its warm set with it. Running tasks may finish, but queued disk
    // work is discarded before it competes with the assets the player is
    // about to see.
    renderer_.cancelQueuedBackgroundAssets();
    // That included any bodies queued for an edited board.
    editedModuleVariantsWarmed_ = 0;
    // A composed overworld includes distant screens. drawFrame requests its
    // exact visible models, splats and dependencies, and the prefetch plans
    // the screens a crossing can reach once the world is up. Warm action
    // clips and brief effects before first use in both worlds.
    //
    // Both requests may name content that is not on screen yet, so they
    // queue behind what the first frame draws.
    if (composedOverworld) {
        renderer_.warmAssets(renderActionAssetRequirementsForPuzzle(
            puzzleBoard, assetManifest_, &animationCatalog_));
    } else {
        renderer_.warmAssets(renderAssetRequirementsForPuzzle(
            puzzleBoard, assetManifest_, location, &animationCatalog_));
    }
    playedGround_.open({});
    played_.puzzle = std::move(puzzleBoard);
    bool restored = snapshot && played_.session.restore(
        played_.puzzle, *snapshot, campaign_.inOverworld());
    if (restored && composedOverworld && overworldMap_ &&
        !overworldActionStateAllowed(*overworldMap_, played_.session.state())) {
        restored = false;
    }
    if (!restored) {
        played_.session.reset(played_.puzzle);
    }
    if (composedOverworld && overworldMap_) {
        played_.session.setActionAdmissionPolicy([this](const GameState& state) {
            return overworldMap_ &&
                overworldActionStateAllowed(*overworldMap_, state);
        });
    } else {
        played_.session.clearActionAdmissionPolicy();
    }
    played_.presentation.resetEntities(played_.session.state());
    audioSystem_->setAtmosphericBoard(played_.puzzle);
    audioSystem_->playMusicForPuzzle(currentSoundtrack(), played_.session.activeHeroCharacter());
    played_.particles.reset();
    played_.turretFlames.reset();
    played_.beams.reset();
    footfalls_.forget();
    return restored;
}

void Application::advanceScreen()
{
    if (campaign_.inOverworld()) {
        log::warning(log::Category::Gameplay)
            << "Ignored an overworld completion event; overworlds may not "
               "contain End tiles";
        return;
    }
    const int moveCount = played_.session.playerMoveCount();
    if (demo_) {
        finishDemoLevel(moveCount);
        return;
    }
    beginWorldTransition([this, moveCount] {
        refreshPuzzleCatalogIfNeeded();
        if (!campaign_.puzzleExists(campaign_.currentPuzzle())) {
            loadCurrentWorld();
            return;
        }
        const bool campaignWasComplete = campaign_.allTargetsCompleted(playerProfile_);
        handlePuzzleCompleted(campaign_.completePuzzle(
            playerProfile_, moveCount), campaignWasComplete);
    }, GameplaySound::WorldReturn);
}

void Application::handlePuzzleCompleted(
    const CampaignSession::PuzzleCompleted& completed, bool campaignWasComplete)
{
    auto& checkpoint = playerProfile_.overworldCheckpoint;
    if (overworldMap_ && checkpoint &&
        checkpoint->topologyFingerprint == overworldMap_->fingerprint()) {
        const auto screen = CampaignSession::sharedPlayerScreen(
            *overworldMap_, checkpoint->session.state);
        if (screen && *screen != checkpoint->activeScreen &&
            campaign_.transitionOverworldScreen(playerProfile_, *screen)) {
            checkpoint->activeScreen = *screen;
        }
    }
    persistProfile(true);
    loadCurrentWorld();
    if (completed.gameCompleted && !campaignWasComplete) {
        audioSystem_->playOneShot(soundSetName(GameplaySound::CampaignComplete), 0.0f,
            { .survivesWorldChange = true });
    }
}

void Application::beginWorldTransition(
    std::function<void()> midpointAction, std::optional<GameplaySound> sound)
{
    if (!midpointAction || !worldTransition_.start()) {
        return;
    }
    worldTransitionMidpointAction_ = std::move(midpointAction);
    if (sound) {
        audioSystem_->playOneShot(soundSetName(*sound), 0.0f,
            { .survivesWorldChange = true });
    }
    previewActive_ = false;
}

void Application::updateWorldTransition(float dt)
{
    if (!worldTransition_.update(dt).midpointReached) {
        return;
    }
    // The action can load a world, and with it start over.
    if (const auto action = std::exchange(worldTransitionMidpointAction_, {})) {
        action();
    }
}

// The overworld's selector the player stands at, while they can use it.
const Puzzle::PuzzleSelector* Application::currentOverworldSelector() const
{
    if (!campaign_.gameLoaded() || !campaign_.inOverworld() ||
        worldTransition_.active() || shellMenuOpen() ||
        editingDocument() || playingEditorDraft() || detachedCameraActive()) {
        return nullptr;
    }
    return CampaignSession::selectorForInteraction(played_.puzzle, played_.session);
}

// That selector, when it opens a puzzle the player may enter.
const Puzzle::PuzzleSelector* Application::enterableSelector() const
{
    const auto* selector = currentOverworldSelector();
    return selector && selector->target && campaign_.puzzleExists(*selector->target) &&
            campaign_.selectorViewState(playerProfile_, *selector->target, selector->id).status !=
                PuzzleSelectorStatus::Unavailable
        ? selector : nullptr;
}

bool Application::tryEnterSelector()
{
    const auto* selector = enterableSelector();
    if (!selector) {
        const auto* closed = currentOverworldSelector();
        if (closed && !closed->target) {
            log::warning(log::Category::Gameplay)
                << "Selector " << closed->id << " has no assigned puzzle";
        } else if (closed && !campaign_.puzzleExists(*closed->target)) {
            log::warning(log::Category::Gameplay)
                << "Selector " << closed->id << " targets missing puzzle " << closed->target->value;
        }
        return false;
    }

    // Queue the current return point before changing the profile context.
    checkpointCurrentWorld(true);
    beginWorldTransition([this, target = *selector->target] {
        refreshPuzzleCatalogIfNeeded();
        (void)campaign_.startPuzzle(playerProfile_, target);
        loadCurrentWorld();
    }, GameplaySound::WorldEnter);
    return true;
}

// Shows the puzzle behind the selector the player stands at. False when there
// is none to show.
bool Application::updatePuzzlePreview(float dt)
{
    const auto* selector = enterableSelector();
    if (!selector) {
        return false;
    }
    if (previewTarget_ != selector->target) {
        const PuzzleId target = *selector->target;
        const std::filesystem::path path = puzzlePath(target);
        try {
            preview_.puzzle = Puzzle::loadFromFile(path);
        } catch (const std::exception& error) {
            log::error(log::Category::Gameplay)
                << "Could not preview puzzle " << target.value << ": " << error.what();
            previewTarget_.reset();
            return false;
        }
        preview_.session.reset(preview_.puzzle);
        preview_.presentation.resetEntities(preview_.session.state());
        previewTarget_ = target;
        previewGround_.open(shippedPuzzles_ ? path.lexically_relative(activeCampaign_.contentRoot)
                                             : std::filesystem::path {});
    }
    preview_.presentation.advanceClocks(dt, false);
    previewActive_ = true;
    return true;
}

// Forgets everything shown over or beside the world: a transition under way,
// the overview, the fog being cleared, and the puzzle in the preview.
void Application::clearWorldView()
{
    worldTransition_ = {};
    worldTransitionMidpointAction_ = {};
    overworldFogReveal_.reset();
    overworldOverviewProgress_ = 0.0f;
    clearPuzzlePreview();
}

void Application::clearPuzzlePreview()
{
    previewActive_ = false;
    previewTarget_.reset();
}

void Application::ensureMenuWorld()
{
    // A newly selected empty slot has a real board behind the menu. Its first
    // checkpoint and overworld discovery belong to entering gameplay.
    if (!campaign_.gameLoaded()) loadCurrentWorld(playerProfile_.progressEmpty());
}

void Application::openTitleScreen()
{
    if (demo_) {
        openDemoScreen();
        return;
    }
    ensureMenuWorld();
    refreshCampaignList();
    refreshSaveSlots();
    titleScreen_.open();
}

void Application::refreshCampaignList()
{
    try {
        std::vector<TitleCampaignInfo> entries;
        for (const auto& info : campaignLibrary_.list()) {
            entries.push_back({ info.id, info.name, !info.bundled || campaignLibrary_.hasLocalChanges(info.id) });
        }
        titleScreen_.setCampaigns(std::move(entries), activeCampaign_.id);
    } catch (const std::exception& error) {
        titleScreen_.setCampaignError(error.what());
    }
}

void Application::activateCampaign(CampaignInfo incoming, const std::function<void()>& commit)
{
    if (incoming.id == activeCampaign_.id && incoming.contentRoot == activeCampaign_.contentRoot) {
        commit();
        activeCampaign_.name = std::move(incoming.name);
        return;
    }
    if (campaign_.gameLoaded()) checkpointCurrentWorld(true);
    else persistProfile(true);
    if (!saveSlots_.flush().allPersisted()) {
        throw std::runtime_error("Could not finish saving the current campaign.");
    }

    const auto directory = campaignProgressDirectory(saveDirectory_, incoming);
    std::optional<SaveSlotManager> incomingSlots;
    PlayerProfile profile = playerProfile_;
    if (directory != saveSlots_.progressDirectory()) {
        incomingSlots.emplace(saveDirectory_, directory);
        profile = incomingSlots->loadForCampaignSwitch(playerProfile_);
    }
    auto content = loadCampaignContent(incoming.contentRoot, {}, &profile);
    content.session.resetForProfile(profile);

    // The replacement is ready and the outgoing progress writer is idle. A failed
    // selection or removal can still leave the outgoing campaign active.
    commit();
    if (incomingSlots) saveSlots_ = std::move(*incomingSlots);
    playerProfile_ = std::move(profile);
    installActiveCampaign(std::move(incoming), std::move(content));
}

void Application::installActiveCampaign(CampaignInfo incoming, CampaignContent content)
{
    activeCampaign_ = std::move(incoming);
    installCampaignContent(std::move(content));
    clearWorldView();
    overworldTransitionPlanner_.cancel();
    restartAssetPrefetch();
#if SOKOBAN_ENABLE_DEBUG_UI
    solveCapture_.reset();
    draftWorldLoaded_ = false;
    tools_->puzzleEditor.setEditingDocument(false);
    tools_->puzzleEditor.setPlayingDraft(false);
#endif
}

// Notes which campaign the next launch opens.
void Application::rememberActiveCampaign(std::string_view id) const
{
    std::filesystem::create_directories(saveDirectory_);
    atomicFile::write(saveDirectory_ / "active-campaign.txt", std::string(id) + '\n');
}

void Application::selectCampaign(std::string_view id)
{
    try {
        activateCampaign(campaignLibrary_.get(id), [&] {
            if (id != activeCampaign_.id) rememberActiveCampaign(id);
        });
        titleScreen_.setCampaignError({});
        openTitleScreen();
    } catch (const std::exception& error) {
        titleScreen_.setCampaignError(error.what());
        log::warning(log::Category::Gameplay) << "Could not select campaign: " << error.what();
    }
}

void Application::renameCampaign(std::string_view id, std::string_view name)
{
    const CampaignInfo renamed = campaignLibrary_.rename(id, name);
    if (activeCampaign_.id == renamed.id) activeCampaign_.name = renamed.name;
    maker_.campaignRenamed(renamed.id, renamed.name);
    refreshCampaignList();
}

void Application::removeCampaign(std::string_view id)
{
    const std::string targetId(id);
    const auto remove = [&] {
        maker_.leaveCampaignForRemoval(targetId);
        campaignLibrary_.remove(targetId);
    };
    if (targetId == activeCampaign_.id) {
        const bool restoringShipped = targetId == CampaignLibrary::defaultId;
        activateCampaign(restoringShipped ? campaignLibrary_.shipped()
                                          : campaignLibrary_.get(CampaignLibrary::defaultId), remove);
        if (!restoringShipped) {
            // A missing campaign ID also resolves to default at startup, including
            // if the process stops between deleting the campaign and updating this marker.
            try {
                rememberActiveCampaign(activeCampaign_.id);
            } catch (const std::exception& error) {
                log::warning(log::Category::Persistence) << "Could not update the active campaign marker: " << error.what();
            }
        }
    } else {
        remove();
    }
    if (titleScreen_.isOpen() && !maker_.isOpen()) ensureMenuWorld();
    refreshCampaignList();
    refreshSaveSlots();
}

void Application::refreshSaveSlots()
{
    std::vector<SaveSlotInfo> slots;
    for (const SaveSlotManager::SlotSummary& summary :
        saveSlots_.slotSummaries(playerProfile_, campaign_.overworldTargets())) {
        slots.push_back({
            .state = summary.state,
            .completed = summary.completed,
            .completedPuzzles = summary.completedPuzzles,
        });
    }
    titleScreen_.setSaveSlots(std::move(slots), saveSlots_.activeSlot());
}

bool Application::switchSaveSlot(int slot)
{
    if (slot < 0 || slot >= SaveSlotManager::slotCount) {
        return false;
    }
    if (slot == saveSlots_.activeSlot()) {
        return true;
    }

    // Settle the outgoing slot on disk first. Not gated on the world being
    // idle - see the destructor for why that gate was wrong under concurrency.
    if (campaign_.gameLoaded()) {
        checkpointCurrentWorld(true);
    } else {
        persistProfile(true);
    }

    std::optional<PlayerProfile> switched;
    try {
        switched = saveSlots_.switchTo(slot, playerProfile_);
    } catch (const std::exception& error) {
        log::error(log::Category::Persistence)
            << "Could not switch to save slot " << slot + 1 << ": " << error.what();
        titleScreen_.setSaveSlotError(trf(ShellText::SlotSwitchFailed,
            { { "slot", slot + 1 }, { "reason", error.what() } }));
        return false;
    }
    if (!switched) {
        return false;
    }
    playerProfile_ = std::move(*switched);
    titleScreen_.setSaveSlotError({});
    log::info(log::Category::Persistence)
        << saveSlots_.progressStatus();

    restoreProfileLocation();
    restartAssetPrefetch();
    openTitleScreen();
    return true;
}

void Application::deleteSaveSlot(int slot)
{
    if (slot < 0 || slot >= SaveSlotManager::slotCount) {
        return;
    }
    const SaveSlotManager::DeleteResult deletion = saveSlots_.deleteSlot(slot);
    if (!deletion.succeeded) {
        log::error(log::Category::Persistence)
            << "Could not delete save slot " << slot + 1 << ": " << deletion.message;
        // Keep the current profile and world exactly as they were. Refreshing
        // the summaries retains the saved slot instead of presenting a false
        // empty state.
        refreshSaveSlots();
        titleScreen_.setSaveSlotError(trf(ShellText::SlotDeleteFailed,
            { { "slot", slot + 1 }, { "reason", deletion.message } }));
        return;
    }

    if (slot == saveSlots_.activeSlot()) {
        // The file stays absent until the player starts playing again.
        playerProfile_.resetProgress();
        restoreProfileLocation();
        restartAssetPrefetch();
        ensureMenuWorld();
    }
    refreshSaveSlots();
    if (deletion.cleanupPending) {
        log::warning(log::Category::Persistence) << deletion.message;
        titleScreen_.setSaveSlotError(deletion.message);
    } else {
        titleScreen_.setSaveSlotError({});
    }
}

#if SOKOBAN_ENABLE_DEBUG_UI
void Application::wipeSaves()
{
    try {
        auto official = campaignLibrary_.get(CampaignLibrary::defaultId);
        auto content = loadCampaignContent(official.contentRoot);
        const auto directory = campaignProgressDirectory(saveDirectory_, official);
        const auto settings = saveSlots_.flush().settings;
        if (settings.outcome != AsyncSaveStore::PersistenceOutcome::Persisted) {
            throw std::runtime_error(settings.message);
        }
        saveSlots_.wipeAllProgress();
        playerProfile_.resetProgress();
        campaign_.resetForProfile(playerProfile_);
        rememberActiveCampaign(official.id);
        saveSlots_ = SaveSlotManager(saveDirectory_, directory);
        installActiveCampaign(std::move(official), std::move(content));
        optionsMenu_.close();
        startNewGame();
    } catch (const std::exception& error) {
        const std::string message = std::string("Save reset failed: ") + error.what();
        optionsMenu_.setWipeError(message);
        log::error(log::Category::Persistence) << message;
    }
}
#endif

void Application::startNewGame()
{
    titleScreen_.close();
    refreshPuzzleCatalogIfNeeded();
    if (overworldMap_ && campaignStartNeedsReload(*overworldMap_, PlayerProfile {})) {
        installCampaignContent(loadCampaignContent(activeCampaign_.contentRoot));
    }
    campaign_.startNewGame(playerProfile_);
    loadCurrentWorld();
}

void Application::checkpointCurrentWorld(bool immediateSave)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (draftWorldLoaded_) {
        persistProfile(immediateSave);
        return;
    }
#endif
    campaign_.writeCheckpoint(playerProfile_, played_.session.snapshot());
    persistProfile(immediateSave);
}

void Application::persistProfile(bool immediate)
{
    // Slots with no progress stay off disk entirely (settings persist through
    // their own shared store), preserving the fresh-install empty slate.
    if (!campaign_.gameLoaded() && playerProfile_.progressEmpty()) {
        return;
    }
    saveSlots_.saveProgress(playerProfile_, immediate);
}

std::optional<PuzzleId> Application::currentSoundtrack() const
{
    if (maker_.playing() || campaign_.inOverworld()) return std::nullopt;
    const auto* puzzle = puzzleCatalog_.find(campaign_.currentPuzzle());
    return puzzle ? puzzle->soundtrack : std::nullopt;
}

std::filesystem::path Application::puzzlePath(PuzzleId id) const
{
    if (const auto* puzzle = puzzleCatalog_.find(id)) return puzzle->path;
    throw std::out_of_range("Puzzle " + std::to_string(id.value) + " is missing from the campaign");
}

std::filesystem::path Application::overworldPath() const
{
    return activeCampaign_.contentRoot / "overworld.scr";
}

std::filesystem::path Application::overworldRoot() const
{
    return activeCampaign_.contentRoot / "overworld";
}

const Puzzle& Application::catalogOverworldBoard() const
{
    return overworldMap_ ? overworldMap_->board() : *legacyOverworld_;
}

void Application::refreshPuzzleCatalogIfNeeded()
{
#if SOKOBAN_ENABLE_DEBUG_UI
    observeEditorPuzzlePublications();
#endif
    if (puzzleCatalogStale_) {
        try {
            buildPuzzleCatalog();
        } catch (const std::exception& error) {
            puzzleCatalogStale_ = false;
            log::error(log::Category::Gameplay)
                << "Could not refresh staged campaign catalog: " << error.what();
        }
    }
}

void Application::buildPuzzleCatalog()
{
    installCampaignContent(loadCampaignContent(activeCampaign_.contentRoot, campaign_, &playerProfile_));
}

void Application::installCampaignContent(CampaignContent content)
{
    puzzleCatalog_ = std::move(content.puzzles);
    overworldMap_ = std::move(content.overworld);
    legacyOverworld_ = std::move(content.legacyOverworld);
    campaign_ = std::move(content.session);
    puzzleCatalogStale_ = false;
    shippedPuzzles_ = campaignLibrary_.usesShippedPuzzles(activeCampaign_);
}

void Application::restoreProfileLocation()
{
    refreshPuzzleCatalogIfNeeded();
    if (overworldMap_ && campaignStartNeedsReload(*overworldMap_, playerProfile_)) buildPuzzleCatalog();
    const bool restoringOverworld =
        playerProfile_.worldContext == PlayerProfile::WorldContext::Overworld;
    const auto saved = playerProfile_.currentPuzzle;
    if (!campaign_.restoreProfileLocation(playerProfile_)) {
        if (restoringOverworld) {
            log::warning(log::Category::Persistence)
                << "Saved overworld checkpoint does not match the current "
                   "topology; returning to the authored start";
        } else {
            log::warning(log::Category::Persistence)
                << "Saved puzzle " << saved.value << " does not exist; falling back to the overworld";
        }
    }
}

// Drops what was queued ahead of the player and plans it again.
void Application::restartAssetPrefetch()
{
    renderer_.cancelQueuedAssetPrefetches();
    upcomingAssetPrefetchPending_ = true;
}

void Application::serviceUpcomingAssetPrefetch()
{
    if (puzzleCatalogStale_) {
        return;
    }
    if (upcomingAssetPrefetchPending_) {
        upcomingAssetPrefetchPending_ = false;
        renderer_.cancelQueuedAssetPrefetches();
        overworldTransitionPlanner_.cancel();
        // A document being edited or tried out leads nowhere.
        puzzleAssetPrefetchPending_ = !editingDocument() && !playingEditorDraft();
        if (!puzzleAssetPrefetchPending_) {
            return;
        }
        // Queued ahead of the puzzles, which the player reaches only through
        // the overworld.
        prefetchOverworldAssets();
    }
    if (overworldTransitionPlanner_.pending()) {
        // One drawn set a frame: resolving its bodies is as much work as
        // the frame's own ground selection, and nothing waits on it.
        try {
            if (overworldMap_) {
                renderer_.preloadAssets(overworldTransitionPlanner_.step(
                    *overworldMap_, assetManifest_));
            } else {
                overworldTransitionPlanner_.cancel();
            }
        } catch (const std::exception& error) {
            overworldTransitionPlanner_.cancel();
            log::warning(log::Category::Assets)
                << "overworld asset preload stopped: " << error.what();
        }
        return;
    }
    if (std::exchange(puzzleAssetPrefetchPending_, false)) {
        prefetchUpcomingPuzzleAssets();
    }
}

void Application::prefetchOverworldAssets()
{
    if (!campaign_.inOverworld()) {
        return;
    }
    try {
        if (!campaign_.gameLoaded()) {
            // Still on the title, and Continue or New Game opens the
            // overworld. Its frames ask for exactly what they draw, but none
            // exists yet, so use the wait: warm what the saved screen's first
            // frame shows.
            renderer_.preloadAssets(overworldMap_
                ? renderAssetRequirementsForOverworldNeighborhood(
                      *overworldMap_, campaign_.activeOverworldScreen(),
                      assetManifest_, &animationCatalog_, shippedPuzzles_)
                : renderAssetRequirementsForPuzzle(
                      catalogOverworldBoard(), assetManifest_,
                      std::nullopt, &animationCatalog_));
        } else if (overworldMap_) {
            // The frame already draws the active screen and the ones around
            // it. Crossing a seam makes a neighbour the active screen and
            // brings the screens around that one into view, so warm those one
            // crossing ahead. A committed crossing sets the pending flag
            // again, which replans from the new screen.
            renderer_.preloadAssets(overworldTransitionPlanner_.begin(
                *overworldMap_, campaign_.activeOverworldScreen(),
                assetManifest_, &animationCatalog_, shippedPuzzles_));
        }
    } catch (const std::exception& error) {
        overworldTransitionPlanner_.cancel();
        log::warning(log::Category::Assets)
            << "overworld asset preload skipped: " << error.what();
    }
}

void Application::prefetchUpcomingPuzzleAssets()
{
    std::vector<PuzzleId> targets;
    if (!campaign_.gameLoaded() && !campaign_.inOverworld()) {
        targets.push_back(campaign_.currentPuzzle());
    } else if (demo_) {
        const auto place = demo_->list.find(campaign_.currentPuzzle().value);
        if (const auto next = place ? demo_->list.after(*place) : std::nullopt) {
            targets.push_back({ demo_->list.at(*next).number });
        }
    } else {
        targets = puzzleAssetPrefetchTargets(
            campaign_, playerProfile_, overworldMap_ ? &*overworldMap_ : nullptr);
    }
    RenderAssetRequirements requirements;
    for (PuzzleId target : targets) {
        try {
            requirements.merge(renderAssetRequirementsForPuzzle(
                Puzzle::loadFromFile(puzzlePath(target)),
                assetManifest_,
                shippedPuzzles_ ? std::optional { target } : std::nullopt,
                &animationCatalog_));
        } catch (const std::exception& error) {
            log::warning(log::Category::Assets)
                << "asset preload skipped "
                << target.value
                << ": " << error.what();
        }
    }
    renderer_.preloadAssets(requirements);
}

} // namespace sokoban
