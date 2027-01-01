#include "engine/Application.hpp"

#include "engine/ApplicationBoardPictures.hpp"
#include "engine/DemoMode.hpp"
#include "engine/GraphicsPresets.hpp"
#include "engine/Log.hpp"
#include "engine/PerformanceFixtures.hpp"
#include "engine/Profiler.hpp"
#include "engine/RuntimeContent.hpp"
#include "engine/Stopwatch.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/UserSettingsConfig.hpp"
#if SOKOBAN_ENABLE_DEBUG_UI
#include "engine/ApplicationTools.hpp"
#include "engine/DebugUi.hpp"
#endif

#include <SDL3/SDL.h>

#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

// Construction, launch and shutdown: what is loaded beside the window and the
// device, what the first frame shows, and what is saved at the end.

namespace sokoban {
namespace {

CampaignInfo initialCampaign(const CampaignLibrary& library, const std::filesystem::path& saves,
    const ApplicationOptions& options)
{
    // Capture and replay tools fingerprint the staged content package.
    if (options.smokeFrames || !options.evidenceOutputDirectory.empty() ||
        !options.recordRoute.empty() || !options.replayRoute.empty() || !options.solutionRoute.empty()) {
        return library.shipped();
    }
    std::ifstream marker(saves / "active-campaign.txt");
    std::string id;
    if (std::getline(marker, id) && !id.empty()) {
        try {
            return library.get(id);
        } catch (const std::exception& error) {
            log::warning(log::Category::Persistence) << "Could not reopen campaign: " << error.what();
        }
    }
    return library.get(CampaignLibrary::defaultId);
}

PlayerProfile solutionRouteProfile(const ApplicationOptions& options)
{
    PlayerProfile profile;
    if (options.solutionRouteSettings) profile.settings = *options.solutionRouteSettings;
    // Solution frame deltas already describe simulation time.
    profile.settings.gameplay.simulationSpeed = 1.0f;
    // Nobody watches a check, so it does not wait for the screen.
    if (options.checkSolutions) {
        profile.settings.video.vsync = false;
        profile.settings.video.frameRateLimit = 0;
    }
    return profile;
}

void checkStartupClose(const Window& window)
{
    // There is only one window during startup. Leave the other queued
    // events for the main loop once the application is ready.
    SDL_PumpEvents();
    if (SDL_HasEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED) ||
        SDL_HasEvent(SDL_EVENT_QUIT)) {
        SDL_HideWindow(window.nativeHandle());
        throw ApplicationStartupCancelled {};
    }
}

std::shared_future<std::filesystem::path> startContentValidation(
    const ApplicationOptions& options)
{
    // Resolved here rather than on the worker: SDL caches it on first use.
    std::filesystem::path root = runtimeContentRootPath();
    std::filesystem::path sourceCampaignRoot;
#if SOKOBAN_ENABLE_DEBUG_UI
    if (options.smokeFrames == 0 && options.evidenceOutputDirectory.empty() &&
        options.recordRoute.empty() && options.replayRoute.empty() && options.solutionRoute.empty()) {
        sourceCampaignRoot = SOKOBAN_SOURCE_CAMPAIGN_DIR;
    }
#else
    (void)options;
#endif
    return std::async(std::launch::async,
        [root = std::move(root), sourceCampaignRoot = std::move(sourceCampaignRoot)] {
            const auto started = std::chrono::steady_clock::now();
            validateRuntimeContent(root, sourceCampaignRoot);
            log::info(log::Category::Application)
                << "Asset startup phase (us): content-validation="
                << microsecondsSince(started);
            return root;
        }).share();
}

std::shared_future<std::shared_ptr<const StartupManifest>> startManifestLoad(
    std::shared_future<std::filesystem::path> validatedRoot)
{
    return std::async(std::launch::async,
        [validatedRoot = std::move(validatedRoot)] {
            // Rethrows a validation failure, so a package that failed its
            // checks is never parsed.
            const std::filesystem::path& root = validatedRoot.get();
            const auto started = std::chrono::steady_clock::now();
            // The digest is of the very bytes parsed. One taken from the
            // file a moment later could name a manifest saved in between.
            uint64_t textDigest = 0;
            AssetManifest parsed = AssetManifest::loadFromFile(
                root / "manifest.json", &textDigest);
            std::shared_ptr<const StartupManifest> manifest =
                std::make_shared<const StartupManifest>(StartupManifest {
                    .manifest = std::move(parsed),
                    .textDigest = textDigest,
                });
            log::info(log::Category::Application)
                << "Asset startup phase (us): manifest="
                << microsecondsSince(started);
            return manifest;
        }).share();
}

std::shared_future<std::shared_ptr<StartupAssets>> startStartupAssetLoad(
    std::shared_future<std::filesystem::path> validatedRoot,
    std::shared_future<std::shared_ptr<const StartupManifest>> manifest)
{
    return std::async(std::launch::async,
        [validatedRoot = std::move(validatedRoot),
            manifest = std::move(manifest)] {
            const std::filesystem::path& root = validatedRoot.get();
            const AssetManifest& assets = manifest.get()->manifest;
            const auto timed = [](std::string_view phase, auto&& load) {
                const auto started = std::chrono::steady_clock::now();
                auto result = load();
                log::info(log::Category::Application)
                    << "Asset startup phase (us): " << phase << '='
                    << microsecondsSince(started);
                return result;
            };
            // The font first: the renderer needs it before anything needs
            // the other assets.
            FontAtlas font = timed("font-atlas", [&root] {
                return FontAtlas::loadDefault(root);
            });
            AnimationCatalog animations =
                timed("animation-catalog", [&root, &assets] {
                    return AnimationCatalog::loadFromFile(
                        root / "animation_catalog.json", assets);
                });
            // A language that does not read is logged and left out.
            std::vector<LanguageCatalog> languages =
                timed("languages", [&root] {
                    return loadShippedLanguages(root);
                });
            return std::make_shared<StartupAssets>(StartupAssets {
                .animations = std::move(animations),
                .font = std::move(font),
                .languages = std::move(languages),
            });
        }).share();
}

std::future<RuntimeTextureCatalog> startTextureCatalog(
    std::shared_future<std::filesystem::path> validatedRoot,
    std::shared_future<std::shared_ptr<const StartupManifest>> manifest,
    std::shared_future<std::shared_ptr<StartupAssets>> startupAssets,
    std::filesystem::path cacheFile)
{
    return std::async(std::launch::async,
        [validatedRoot = std::move(validatedRoot),
            manifest = std::move(manifest),
            startupAssets = std::move(startupAssets),
            cacheFile = std::move(cacheFile)] {
            // Discovery fills the task workers, and the small files load
            // far slower beside it than before it. Only waits: whether they
            // loaded is for the main thread to find out.
            startupAssets.wait();
            // A launch whose manifest and documents are as the last one left
            // them takes the catalog that launch kept and opens no document,
            // which leaves the task workers to the renderer starting beside
            // this.
            const StartupManifest& loaded = *manifest.get();
            const RuntimeTextureCatalogCache cache {
                .file = cacheFile,
                .manifestDigest = loaded.textDigest,
            };
            return collectTimedRuntimeTextureCatalog(
                validatedRoot.get(), loaded.manifest, &cache);
        });
}

// Waits for work started before the window existed and reports how long the
// main thread actually stood still for it, which is the part that costs
// launch time. The work's own duration is logged by the worker.
template<class Future>
decltype(auto) joinAssetStartup(
    const Window& window, std::string_view phase, const Future& future)
{
    const auto started = std::chrono::steady_clock::now();
    decltype(auto) result = future.get();
    log::info(log::Category::Application)
        << "Asset startup phase (us): " << phase << '='
        << microsecondsSince(started);
    checkStartupClose(window);
    return result;
}

AssetLoadingBudget assetLoadingBudgetFor(const ApplicationOptions& options)
{
    AssetLoadingBudget budget;
    // Decode on as many workers as can be spared from the frame's own
    // parallel loops, rather than on two whatever the machine has.
    budget.maxConcurrentCpuJobs =
        assetCpuJobsForWorkers(taskSystem().workerCount());
    if (options.textureResidencyBudgetKiB != 0) {
        if (options.textureResidencyBudgetKiB >
            std::numeric_limits<uint64_t>::max() / 1024ULL) {
            throw std::invalid_argument(
                "Texture residency budget is too large");
        }
        budget.textureResidencyBytes =
            options.textureResidencyBudgetKiB * 1024ULL;
    }
    return budget;
}

// What the first launch goes by. The GPU is known only once the renderer is
// there, and until then it is taken for a card of its own.
GraphicsHardware graphicsHardware(SDL_Window* window, bool integratedGpu)
{
    GraphicsHardware hardware { .integratedGpu = integratedGpu };
    const SDL_PowerState power = SDL_GetPowerInfo(nullptr, nullptr);
    hardware.laptop = power == SDL_POWERSTATE_ON_BATTERY || power == SDL_POWERSTATE_CHARGING ||
        power == SDL_POWERSTATE_CHARGED;
    if (const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(window))) {
        const double pixels = static_cast<double>(mode->w) * mode->h * mode->pixel_density * mode->pixel_density;
        hardware.screenPixels = static_cast<std::uint64_t>(pixels);
    }
    return hardware;
}

bool configureStartupWindow(
    Window& window, PlayerProfile& profile, const ApplicationOptions& options, bool& graphicsChosen)
{
    checkStartupClose(window);
    // Apply the persisted mode before Vulkan creates its surface and
    // swapchain. Creating a default window first and changing it after the
    // renderer exists forces an otherwise redundant swapchain generation
    // before frame one.
    profile.normalize();
    // Automated renders need only the window's initial surface and extent.
    // Xvfb has no window manager to acknowledge fullscreen/maximize requests,
    // so keep the constructor's windowed mode for smoke and evidence runs.
    if (options.smokeFrames != 0 || options.checkSolutions) {
        return true;
    }
    // Here, so that the renderer starts with the settings it will keep.
    graphicsChosen = options.ordinaryPlay() &&
        chooseFirstGraphics(profile.settings.video, graphicsHardware(window.nativeHandle(), false));
    const UserSettings::Video& video = profile.settings.video;
    if (video.fullscreen) {
        window.setFullscreen(true);
    } else if (video.windowMaximized) {
        window.setWindowedMaximized();
    } else {
        window.setWindowedSize(video.windowWidth, video.windowHeight);
    }
    checkStartupClose(window);
    return true;
}

// An evidence run names its own video settings, so that none of a
// workstation's saved profile shows in a capture.
PresentationPolicy startupPresentation(
    const ApplicationOptions& options, const UserSettings::Video& video)
{
    if (!options.evidenceOutputDirectory.empty()) {
        return { .vsync = options.evidenceVsyncEnabled, .allowTearing = !options.evidenceVsyncEnabled };
    }
    return { .vsync = video.vsync, .allowTearing = video.allowTearing };
}

AntiAliasingMode startupAntiAliasing(
    const ApplicationOptions& options, const UserSettings::Video& video)
{
    return antiAliasingModeForSamples(options.evidenceOutputDirectory.empty()
        ? video.antiAliasingSamples : options.evidenceAntiAliasingSamples);
}

int startupRenderScale(const ApplicationOptions& options, const UserSettings::Video& video)
{
    return options.evidenceOutputDirectory.empty()
        ? video.effectiveRenderScalePercent() : options.evidenceRenderScalePercent;
}

GraphicsQuality startupShadowQuality(
    const ApplicationOptions& options, const UserSettings::Video& video)
{
    return options.evidenceOutputDirectory.empty() ? video.shadowQuality : options.evidenceShadowQuality;
}

bool SDLCALL simulationTimingEventWatch(void* userdata, SDL_Event* event)
{
    const auto& state = *static_cast<ApplicationTimingEventWatchState*>(
        userdata);
    auto& timing = *state.simulation;
    auto& framePacer = *state.framePacer;
    switch (event->type) {
    case SDL_EVENT_WINDOW_MINIMIZED:
        timing.setSuspended(SimulationSuspension::Minimized, true);
        framePacer.setSuspended(FramePacingSuspension::Minimized, true);
        break;
    case SDL_EVENT_WINDOW_RESTORED:
        timing.setSuspended(SimulationSuspension::Minimized, false);
        framePacer.setSuspended(FramePacingSuspension::Minimized, false);
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        framePacer.setSuspended(FramePacingSuspension::Unfocused, true);
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        framePacer.setSuspended(FramePacingSuspension::Unfocused, false);
        break;
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
    case SDL_EVENT_DID_ENTER_BACKGROUND:
        timing.setSuspended(SimulationSuspension::Backgrounded, true);
        framePacer.setSuspended(FramePacingSuspension::Backgrounded, true);
        break;
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        timing.setSuspended(SimulationSuspension::Backgrounded, false);
        framePacer.setSuspended(FramePacingSuspension::Backgrounded, false);
        break;
    default:
        break;
    }
    return true;
}

} // namespace

Application::Application(ApplicationOptions options)
    : options_(std::move(options))
    , saveDirectory_(options_.saveDirectoryOverride.empty()
              ? defaultSaveDirectory()
              : options_.saveDirectoryOverride)
    , campaignLibrary_(saveDirectory_, runtimeContentRootPath() / "campaign")
    , activeCampaign_(initialCampaign(campaignLibrary_, saveDirectory_, options_))
    , saveSlots_(saveDirectory_, campaignProgressDirectory(saveDirectory_, activeCampaign_))
    , playerProfile_(!options_.solutionRoute.empty() ? solutionRouteProfile(options_)
          : options_.routeReplay ? decodePlayerProfile(options_.routeReplay->initialProfile)
          : saveSlots_.loadActiveProfile())
    , contentRootStartup_(startContentValidation(options_))
    , manifestStartup_(startManifestLoad(contentRootStartup_))
    , startupAssetsStartup_(
          startStartupAssetLoad(contentRootStartup_, manifestStartup_))
    , textureCatalogStartup_(startTextureCatalog(
          contentRootStartup_,
          manifestStartup_,
          startupAssetsStartup_,
          // Beside the pipeline cache, and as disposable.
          saveSlots_.directory() / "texture_catalog_cache.bin"))
    , window_("Sokoban 3D", config::windowWidth, config::windowHeight,
          // The loader's first call and instance creation need nothing of
          // SDL and take about as long as the gamepad start-up and window
          // creation that follow video, so they run on another thread
          // beside those.
          [this] { vulkanInstanceStartup_ = startVulkanInstance(); })
    , startupWindowConfigured_(
          configureStartupWindow(window_, playerProfile_, options_, firstGraphicsChosen_))
    , assetRoot_(
          joinAssetStartup(window_, "content-wait", contentRootStartup_))
    , assetManifest_(
          joinAssetStartup(window_, "manifest-wait", manifestStartup_)
              ->manifest)
    , audioStartup_(std::async(std::launch::async, [this] {
          return std::make_unique<AudioSystem>(assetRoot_, assetManifest_);
      }))
    , startupAssets_(joinAssetStartup(
          window_, "startup-assets-wait", startupAssetsStartup_))
    , animationCatalog_(std::move(startupAssets_->animations))
    , uiFont_(std::move(startupAssets_->font))
    , renderer_(
          window_.nativeHandle(),
          assetRoot_,
          saveSlots_.directory() / "vulkan_pipeline_cache.bin",
          assetManifest_,
          uiFont_,
          startupAntiAliasing(options_, playerProfile_.settings.video),
          startupRenderScale(options_, playerProfile_.settings.video),
          startupPresentation(options_, playerProfile_.settings.video),
          assetLoadingBudgetFor(options_),
          options_.parallelScenePreparationEnabled,
          options_.pointShadowOptimizationsEnabled,
          options_.recorderScratchReuseEnabled,
          options_.showFailureDialogs,
          options_.waterCellCacheEnabled,
          std::move(textureCatalogStartup_),
          std::move(vulkanInstanceStartup_),
          startupShadowQuality(options_, playerProfile_.settings.video))
    , ui_(uiFont_)
    , audioSystem_(audioStartup_.get())
    , mirrorSwapParticleEffect_(
          makeMirrorSwapParticleEffect(assetManifest_))
    , crystalChangeParticleEffect_(
          makeCrystalChangeParticleEffect(assetManifest_))
    , actionFeedbackEffects_(assetManifest_)
    , turretParticleEffects_(
          makeTurretParticleEffects(assetManifest_))
    , beamEffectTextures_(makeBeamEffectTextures(assetManifest_))
    , settingsCoordinator_(playerProfile_, presentationSettings_)
#if SOKOBAN_ENABLE_DEBUG_UI
    , tools_(std::make_unique<ApplicationTools>(
          assetManifest_, renderer_, SOKOBAN_SOURCE_ASSET_DIR, assetRoot_))
#endif
    , renderFrameArenas_ {
          FrameArena("render frame A", 2 * renderFrameArenaBytes()),
          FrameArena("render frame B", 2 * renderFrameArenaBytes()),
      }
    , performanceSessionRoot_(options_.performanceSessionDirectory.empty()
          ? saveSlots_.directory() / "profiling" / "sessions"
          : std::filesystem::path(options_.performanceSessionDirectory))
    , performanceToggleRequested_(!options_.performanceSessionDirectory.empty())
{
    // Languages go in before the settings are applied, which choose one.
    installLanguages(std::move(startupAssets_->languages));
    // Emptied into animationCatalog_ and uiFont_ above.
    startupAssets_.reset();
    startupAssetsStartup_ = {};
    checkStartupClose(window_);
    log::info(log::Category::Persistence)
        << saveSlots_.progressStatus();
    loadFirstCampaign();
    startDemo();
    chooseGraphics();
    SettingsEffects initialSettings = settingsCoordinator_.initialize();
    // The window was configured before renderer construction so Vulkan saw
    // the final startup extent. Reapplying it here would synchronize the OS
    // window and request a second swapchain for no visual change.
    initialSettings.window.reset();
    applySettingsEffects(initialSettings);
    applyDiagnosticOptions();
    played_.presentation.setAnimationCatalog(&animationCatalog_);
    preview_.presentation.setAnimationCatalog(&animationCatalog_);
    startHeroSkeletons();
    checkStartupClose(window_);

#if SOKOBAN_ENABLE_DEBUG_UI
    const auto toolsStart = std::chrono::steady_clock::now();
    initializeDeveloperTools();
    log::info(log::Category::Application)
        << "Asset startup phase (us): developer-tools="
        << microsecondsSince(toolsStart);
    checkStartupClose(window_);
    addDeveloperTabs();
#endif

    if (!SDL_AddEventWatch(
            simulationTimingEventWatch, &timingEventWatchState_)) {
        throw std::runtime_error(
            std::string("SDL_AddEventWatch failed: ") + SDL_GetError());
    }
}

Application::~Application()
{
    finishGameplayRoute(std::uncaught_exceptions() == 0);
    stopPerformanceSession(std::uncaught_exceptions() == 0);
    // Playback runs on its own thread. Release it before waiting on saves
    // or graphics work, including exits before the run loop.
    audioSystem_.reset();
    maker_.shutdown();
    if (demo_) {
        demo_->screen.close();
        demo_->keepOpinion();
    }
    SDL_RemoveEventWatch(
        simulationTimingEventWatch, &timingEventWatchState_);

    // No longer waits for the world to go quiet.
    //
    // The gate was there because a snapshot taken mid-action could catch an
    // unreplayable half-transition. It does not: a snapshot normally holds the
    // committed state and its undo chain. If a later completed action already
    // used cells an older slide released, the snapshot first folds only those
    // completed slide legs into a copy of the chain. The remaining in-flight
    // action is lost on reload, but its momentum is still on disk, so ambient
    // motion simply plans the rest again.
    //
    // Under concurrency the world is rarely idle, so keeping the gate meant
    // saves quietly became rare exactly when there was most to lose. Restored
    // slide momentum recovers the completed action that caused it, so the
    // continuation still folds into the same undo entry.
    if (campaign_.gameLoaded()) {
        checkpointCurrentWorld(false);
    } else if (!playerProfile_.progressEmpty()) {
        persistProfile(true);
    }

    // Give pending presents a visible window while the queues drain. The
    // save worker can write the checkpoint during this wait.
    renderer_.waitIdle();
    log::debug(log::Category::Rendering) << "Renderer idle for shutdown.";
    (void)SDL_HideWindow(window_.nativeHandle());

    const SaveSlotManager::FlushResult persistence = saveSlots_.flush();
    log::debug(log::Category::Persistence) << "Save queues drained for shutdown.";
    if (persistence.progress.outcome ==
        AsyncSaveStore::PersistenceOutcome::RetryableFailure) {
        log::error(log::Category::Persistence)
            << persistence.progress.message;
    }
    if (persistence.settings.outcome ==
        AsyncSaveStore::PersistenceOutcome::RetryableFailure) {
        log::error(log::Category::Persistence)
            << persistence.settings.message;
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    if (developerFilesWritable()) {
        tools_->solutions.flush();
        saveDevSession();
    }
    tools_->detachedCamera.attach(window_.nativeHandle());
    tools_->shutdownEditorCursors();
    DebugUi::clearTabs();
#endif
}

void Application::loadFirstCampaign()
{
    const auto started = std::chrono::steady_clock::now();
    try {
        buildPuzzleCatalog();
    } catch (const std::exception& error) {
        if (activeCampaign_.contentRoot == assetRoot_ / "campaign") throw;
        log::warning(log::Category::Gameplay)
            << "Could not load " << activeCampaign_.name << ". Opening the shipped campaign: " << error.what();
        activeCampaign_ = campaignLibrary_.shipped();
        saveSlots_ = SaveSlotManager(saveDirectory_);
        playerProfile_ = saveSlots_.loadActiveProfile();
        buildPuzzleCatalog();
    }
    restoreProfileLocation();
    log::info(log::Category::Application)
        << "Asset startup phase (us): puzzle-catalog="
        << microsecondsSince(started);
}

// The switches that change how the scene is drawn. They are laid over the
// player's settings for this process and never saved.
void Application::applyDiagnosticOptions()
{
    if (!options_.evidenceOutputDirectory.empty()) {
        CpuProfiler::instance().setEnabled(options_.evidenceProfilerEnabled);
#if !SOKOBAN_ENABLE_DEBUG_UI
        if (options_.evidenceDebugUi) {
            throw std::invalid_argument("--evidence-debug-ui requires developer tools");
        }
#endif
        // Reapplied now that the user's settings are, so later swapchain
        // recreation cannot silently return an explicitly non-vsync capture
        // to the persisted/default FIFO policy.
        renderer_.setPresentationPolicy(
            startupPresentation(options_, playerProfile_.settings.video));
        presentationSettings_.lighting.ambientOcclusionEnabled =
            options_.evidenceAmbientOcclusionEnabled;
        presentationSettings_.quality = {
            .shadows = options_.evidenceShadowQuality,
            .weather = options_.evidenceWeatherQuality,
            .fog = options_.evidenceFogQuality,
        };
        if (options_.evidenceWaterEnabled) {
            presentationSettings_.water =
                RenderFrameData::defaultWaterRendering();
        }
        renderer_.setFrustumCullingEnabled(
            options_.evidenceFrustumCullingEnabled);
    }
    presentationSettings_.applyTileScales(assetManifest_);
    auto& geometry = presentationSettings_.geometry;
    geometry.processGroundGeometry = options_.groundGeometryProcessingEnabled;
    geometry.smoothGroundRim = options_.groundRimEnabled;
    geometry.groundChunks = options_.groundChunksEnabled;
    geometry.groundChunkMeshoptimizer = options_.groundChunkMeshoptimizerEnabled;
    presentationSettings_.normalize();
}

// The first launch again, now that the GPU is known. Until the settings settle
// the game goes on watching how the GPU copes with them.
void Application::chooseGraphics()
{
    auto& video = playerProfile_.settings.video;
    if (!options_.ordinaryPlay() || !video.automaticGraphics) return;
    if (firstGraphicsChosen_) {
        const GraphicsHardware hardware = graphicsHardware(window_.nativeHandle(), !renderer_.hasDiscreteGpu());
        if (hardware.integratedGpu) {
            applyGraphicsPreset(video, suggestedGraphicsPreset(hardware));
            video.powerSaving = true;
            renderer_.setAntiAliasingMode(antiAliasingModeForSamples(video.antiAliasingSamples));
            renderer_.setRenderScalePercent(video.effectiveRenderScalePercent());
            renderer_.setShadowQuality(video.shadowQuality);
        }
        log::info(log::Category::Application)
            << "First launch graphics: preset " << static_cast<int>(suggestedGraphicsPreset(hardware))
            << ", integrated-gpu=" << hardware.integratedGpu << " laptop=" << hardware.laptop
            << " screen-pixels=" << hardware.screenPixels << " power-saving=" << video.powerSaving;
        persistSettings(false);
    }
    graphicsTuner_.start();
}

void Application::tuneGraphics()
{
    if (!graphicsTuner_.watching()) return;
    const auto& video = settingsCoordinator_.userSettings().video;
    if (!video.automaticGraphics || video.frameRateLimit <= 0) {
        graphicsTuner_.stop();
        return;
    }
    const auto loading = renderer_.assetLoadingStats();
    // A GPU that is given less to do lowers its clock, and then a frame takes
    // it longer than it has to.
    if (framePacer_.activity() != FramePacingActivity::Focused || resting() ||
        loading.pendingModels + loading.pendingTextures + loading.pendingAnimations != 0) {
        graphicsTuner_.disturb();
        return;
    }
    const auto gpu = renderer_.latestGpuFrameMilliseconds();
    if (!gpu) return;
    const GraphicsTuner::Advice advice = graphicsTuner_.observe(*gpu, 1000.0 / video.frameRateLimit);
    if (advice == GraphicsTuner::Advice::None) return;
    UserSettings::Video next = video;
    const auto preset = graphicsPresetOf(next);
    bool finished = advice == GraphicsTuner::Advice::Finished;
    if (!finished && preset && *preset > GraphicsTuner::lowest) {
        const auto lower = static_cast<GraphicsPreset>(static_cast<int>(*preset) - 1);
        applyGraphicsPreset(next, lower);
        log::info(log::Category::Application)
            << "The GPU needed " << *gpu << " ms for a frame; graphics lowered to preset "
            << static_cast<int>(lower);
    } else {
        finished = true;
    }
    if (finished) graphicsTuner_.stop();
    applySettingsEffects(settingsCoordinator_.applyAutomaticGraphics(next, finished));
}

void Application::startHeroSkeletons()
{
    // The manifest is read here, on this thread. The task only opens the
    // files it names.
    try {
        heroSkeletonsLoading_ = std::async(std::launch::async,
            [sources = heroSkeletonSources(assetManifest_, assetRoot_)] {
                return loadHeroSkeletons(sources);
            });
    } catch (const std::exception& error) {
        // Grounded cadence remains available when pose data cannot be read.
        log::warning(log::Category::Application)
            << "Foot contact tracking unavailable; using audio cadence: " << error.what();
    }
}

void Application::pollHeroSkeletons()
{
    if (!heroSkeletonsLoading_.valid() ||
        heroSkeletonsLoading_.wait_for(std::chrono::seconds(0)) !=
            std::future_status::ready) {
        return;
    }
    try {
        footfalls_.setSkeletons(heroSkeletonsLoading_.get());
    } catch (const std::exception& error) {
        // Grounded cadence remains available when pose data cannot be read.
        log::warning(log::Category::Application)
            << "Foot contact tracking unavailable; using audio cadence: " << error.what();
    }
}

void Application::launch()
{
    CpuProfiler::instance().beginCaptureEpoch();
    checkStartupClose(window_);
    startupConstructionMicroseconds_ = microsecondsSince(startupStarted_);
    const auto started = std::chrono::steady_clock::now();
    openFirstWorld();
    initializeGameplayRoute();
    checkStartupClose(window_);
    launchMicroseconds_ = microsecondsSince(started);
}

// What the first frame shows: a new game for a smoke run, otherwise whatever
// the command line asked for.
void Application::openFirstWorld()
{
    if (!options_.solutionRoute.empty()) {
        // Route initialization loads each authored start directly.
        startNewGame();
    } else if (gameplayRouteMode() ||
        (options_.smokeFrames == 0 && options_.evidenceOutputDirectory.empty()) ||
        // A demo has nothing else to show, also to a smoke run.
        (demo_ && options_.evidencePuzzle < 0 && options_.boardFile.empty())) {
        applyLaunchRequest();
    } else if (!options_.boardFile.empty()) {
        startNewGame();
        openPicturedBoard();
    } else if (options_.smokeFrames > 0) {
        log::info(log::Category::Application)
            << "Smoke run: starting a new game and rendering "
            << options_.smokeFrames << " frames.";
        startNewGame();
        if (options_.evidencePuzzle >= 0) {
            const PuzzleId location { options_.evidencePuzzle };
            if (!campaign_.puzzleExists(location) ||
                !campaign_.startPuzzle(playerProfile_, location)) {
                throw std::invalid_argument("Evidence puzzle does not exist");
            }
            loadCurrentWorld();
        }
    }
}

void Application::applyLaunchRequest()
{
    // Older builds let a player select a custom campaign and quit its menu
    // without ever starting it. Only played slots have a location to resume.
    if (!options_.showTitle && playerProfile_.progressEmpty() &&
        activeCampaign_.id != CampaignLibrary::defaultId &&
        options_.startPuzzle < 0 && options_.editDocument.empty()) {
        activateCampaign(campaignLibrary_.get(CampaignLibrary::defaultId),
            [&] { rememberActiveCampaign(CampaignLibrary::defaultId); });
    }
#if !SOKOBAN_ENABLE_DEBUG_UI
    if (options_.startPuzzle >= 0 || !options_.editDocument.empty()) {
        if (gameplayRouteMode()) {
            throw std::runtime_error("Route --puzzle selection requires a build with developer tools");
        }
        log::warning(log::Category::Application)
            << "--puzzle and --edit need a Debug build with developer tools; "
               "ignoring them.";
    }
#endif
    handleShellEvent(ShellLaunchRequested { options_.showTitle || demo_, playerProfile_.progressEmpty() });
    if (demo_) return;
#if SOKOBAN_ENABLE_DEBUG_UI
    if (options_.showTitle) return;
    if (options_.startPuzzle >= 0) {
        const PuzzleId start { options_.startPuzzle };
        if (campaign_.puzzleExists(start)) {
            checkpointCurrentWorld(true);
            if (campaign_.startPuzzle(playerProfile_, start)) {
                loadCurrentWorld();
            }
        } else if (gameplayRouteMode()) {
            throw std::runtime_error("The requested route starting puzzle does not exist");
        } else {
            log::warning(log::Category::Application)
                << "--puzzle " << start.value << " does not exist";
        }
    }
    if (!options_.editDocument.empty()) {
        openLaunchDocument();
    }
#endif
}

} // namespace sokoban
