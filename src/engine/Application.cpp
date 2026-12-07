#include "engine/Application.hpp"

#include "engine/Profiler.hpp"
#include "engine/EffectLights.hpp"
#include "engine/AtomicFile.hpp"
#if SOKOBAN_ENABLE_DEBUG_UI
#include "engine/ApplicationTools.hpp"
#include "engine/ContentPipeline.hpp"
#include "engine/DebugUi.hpp"
#include "engine/DevSession.hpp"
#include "engine/LevelProjectStore.hpp"
#include "engine/SolutionStore.hpp"
#include <imgui.h>
#endif

#include "engine/ActionFeedbackConfig.hpp"
#include "engine/GameplayAudioMotion.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/PerformanceFixtures.hpp"
#include "engine/GroundTileGeometry.hpp"
#include "engine/render/CameraConfig.hpp"
#include "engine/render/CompressedTextureArtifact.hpp"
#include "engine/render/ImageData.hpp"
#include "engine/render/FogOfWarConfig.hpp"
#include "engine/render/WaterGeometry.hpp"

#include "engine/Log.hpp"
#include "engine/PathText.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/Rules.hpp"
#include "engine/RuntimeContent.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/UserSettingsConfig.hpp"
#include "engine/ui/SelectorPrompt.hpp"
#include "engine/ui/UiConfig.hpp"
#include "engine/ui/UiScale.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <fstream>
#include <functional>
#include <limits>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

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
    return profile;
}

ScreenSelectorViewState makerSelectorState(const PuzzleCatalog& catalog, LevelLocation target)
{
    if (!catalog.findScreen(target)) return {};
    return {
        .status = ScreenSelectorStatus::Playable,
        .lastScreenInLevel = static_cast<std::size_t>(target.screen) + 1 ==
            catalog.levels[static_cast<std::size_t>(target.level)].screens.size(),
    };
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

std::int64_t microsecondsSince(std::chrono::steady_clock::time_point started)
{
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - started).count();
}

std::shared_future<std::filesystem::path> startContentValidation(
    const ApplicationOptions& options)
{
    // Resolved here rather than on the worker: SDL caches it on first use.
    std::filesystem::path root = runtimeContentRootPath();
    std::filesystem::path sourceLevelRoot;
#if SOKOBAN_ENABLE_DEBUG_UI
    if (options.smokeFrames == 0 && options.evidenceOutputDirectory.empty() &&
        options.recordRoute.empty() && options.replayRoute.empty() && options.solutionRoute.empty()) {
        sourceLevelRoot = SOKOBAN_SOURCE_LEVEL_DIR;
    }
#else
    (void)options;
#endif
    return std::async(std::launch::async,
        [root = std::move(root), sourceLevelRoot = std::move(sourceLevelRoot)] {
            const auto started = std::chrono::steady_clock::now();
            validateRuntimeContent(root, sourceLevelRoot);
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
            // the other two.
            FontAtlas font = timed("font-atlas", [&root] {
                return FontAtlas::loadDefault(root);
            });
            AnimationCatalog animations =
                timed("animation-catalog", [&root, &assets] {
                    return AnimationCatalog::loadFromFile(
                        root / "animation_catalog.json", assets);
                });
            InputPromptCatalog inputPrompts =
                timed("input-prompts", [&root, &assets] {
                    return InputPromptCatalog(root, assets);
                });
            return std::make_shared<StartupAssets>(StartupAssets {
                .animations = std::move(animations),
                .font = std::move(font),
                .inputPrompts = std::move(inputPrompts),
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

AntiAliasingMode antiAliasingModeForSamples(int samples)
{
    switch (samples) {
    case 1: return AntiAliasingMode::None;
    case 2: return AntiAliasingMode::Msaa2x;
    case 4: return AntiAliasingMode::Msaa4x;
    default: return AntiAliasingMode::Msaa8x;
    }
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

bool configureStartupWindow(
    Window& window, PlayerProfile& profile, bool smokeRun)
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
    if (smokeRun) {
        return true;
    }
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

void appendEvidenceWaterFixture(RenderFrameData& frame)
{
    if (frame.levelWidth == 0 || frame.levelHeight == 0) {
        return;
    }

    // Cross the board edge so one stable draw exercises water over both opaque
    // geometry and the clear background. Lift this evidence-only surface above
    // the ground; authored water sits below the surrounding lip and would be
    // depth-occluded if it were placed directly over an ordinary floor.
    const RenderFrameData::CameraExtent fixtureExtent =
        frame.cameraExtent.value_or(RenderFrameData::CameraExtent {
            .width = frame.levelWidth,
            .height = frame.levelHeight,
            .depth = frame.levelDepth,
        });
    constexpr float stripLeft = -1.0f;
    constexpr float stripWidth = 2.0f;
    const float stripTop = static_cast<float>(fixtureExtent.originY);
    const float stripHeight = std::max(
        static_cast<float>(fixtureExtent.height), 1.0f);
    constexpr uint32_t shorelineMask =
        waterShorelineBit(WaterShorelineEdge::PositiveX) |
        waterShorelineBit(WaterShorelineCorner::PositiveXNegativeY) |
        waterShorelineBit(WaterShorelineCorner::PositiveXPositiveY);
    frame.waterSurfaces.push_back({
        .cell = {
            static_cast<int>(stripLeft),
            fixtureExtent.originY,
            0,
        },
        .position = { stripLeft, stripTop },
        .size = { stripWidth, stripHeight },
        .color = frame.waterRendering.surfaceColor,
        .elevation = 1.0f + config::waterDepthBelowGround,
        .shorelineMask = shorelineMask,
        .pickable = false,
    });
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
    : saveDirectory_(options.saveDirectoryOverride.empty()
              ? SaveStore::preferencePath("Sokoban3D", "Sokoban3D")
              : options.saveDirectoryOverride)
    , campaignLibrary_(saveDirectory_, runtimeContentRootPath() / "levels")
    , activeCampaign_(initialCampaign(campaignLibrary_, saveDirectory_, options))
    , saveSlots_(saveDirectory_, campaignProgressDirectory(saveDirectory_, activeCampaign_))
    , playerProfile_(!options.solutionRoute.empty() ? solutionRouteProfile(options) : options.routeReplay
          ? decodePlayerProfile(options.routeReplay->initialProfile).profile
          : saveSlots_.loadActiveProfile())
    , contentRootStartup_(startContentValidation(options))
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
          configureStartupWindow(window_, playerProfile_, options.smokeFrames != 0))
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
    , inputPrompts_(std::move(startupAssets_->inputPrompts))
    , renderer_(
          window_.nativeHandle(),
          assetRoot_,
          saveSlots_.directory() / "vulkan_pipeline_cache.bin",
          assetManifest_,
          uiFont_,
          antiAliasingModeForSamples(
              options.evidenceOutputDirectory.empty()
                  ? playerProfile_.settings.video.antiAliasingSamples
                  : options.evidenceAntiAliasingSamples),
          options.evidenceOutputDirectory.empty()
              ? playerProfile_.settings.video.effectiveRenderScalePercent()
              : options.evidenceRenderScalePercent,
          {
              .vsync = options.evidenceOutputDirectory.empty()
                  ? playerProfile_.settings.video.vsync
                  : options.evidenceVsyncEnabled,
              .allowTearing = options.evidenceOutputDirectory.empty()
                  ? playerProfile_.settings.video.allowTearing
                  : !options.evidenceVsyncEnabled,
          },
          assetLoadingBudgetFor(options),
          options.parallelScenePreparationEnabled,
          options.pointShadowOptimizationsEnabled,
          options.recorderScratchReuseEnabled,
          options.showFailureDialogs,
          options.waterCellCacheEnabled,
          std::move(textureCatalogStartup_),
          std::move(vulkanInstanceStartup_))
    , ui_(uiFont_)
    , audioSystem_(audioStartup_.get())
    , mirrorSwapParticleEffect_(
          makeMirrorSwapParticleEffect(assetManifest_))
    , witchSwapParticleEffect_(
          makeWitchSwapParticleEffect(assetManifest_))
    , crystalChangeParticleEffect_(
          makeCrystalChangeParticleEffect(assetManifest_))
    , actionFeedbackEffects_(assetManifest_)
    , turretParticleEffects_(
          makeTurretParticleEffects(assetManifest_))
    , beamEffectTextures_(makeBeamEffectTextures(assetManifest_))
    , settingsCoordinator_(playerProfile_, presentationSettings_)
#if SOKOBAN_ENABLE_DEBUG_UI
    , tools_(std::make_unique<ApplicationTools>())
#endif
    , renderFrameArenas_ {
          FrameArena("render frame A", 2 * renderFrameArenaBytes()),
          FrameArena("render frame B", 2 * renderFrameArenaBytes()),
      }
    , smokeFrames_(options.smokeFrames)
    , launchLevel_(options.startLevel)
    , launchScreen_(options.startScreen)
    , launchEditDocument_(std::move(options.editDocument))
#if SOKOBAN_ENABLE_DEBUG_UI
    , devSessionPath_(saveSlots_.directory() / "dev-session.json")
#endif
    , evidenceOutputDirectory_(
          std::move(options.evidenceOutputDirectory))
    , routeRecordPath_(options.recordRoute)
    , routeReplay_(std::move(options.routeReplay))
    , routeFrameLimit_(options.routeFrames)
    , routeMoves_(std::move(options.routeMoves))
    , solutionRoutePath_(options.solutionRoute)
    , solutionsDirectory_(options.solutionsDirectory)
    , solutionRouteUsesEditorSettings_(options.solutionRouteSettings.has_value())
    , evidenceLevel_(options.evidenceLevel)
    , evidenceScreen_(options.evidenceScreen)
    , evidenceEffects_(std::move(options.evidenceEffects))
    , evidenceMoves_(std::move(options.evidenceMoves))
    , launchContinue_(options.continueGame)
    , launchShowTitle_(options.showTitle)
    , evidenceAmbientOcclusionEnabled_(
          options.evidenceAmbientOcclusionEnabled)
    , evidenceWaterEnabled_(options.evidenceWaterEnabled)
    , evidencePointLightEnabled_(options.evidencePointLightEnabled)
    , evidencePointLightStressEnabled_(
          options.evidencePointLightStressEnabled)
    , evidenceDebugUi_(options.evidenceDebugUi)
    , evidenceAnimate_(options.evidenceAnimate)
    , evidenceWaterDisabled_(options.evidenceWaterDisabled)
    , evidenceWaterReflectionsDisabled_(options.evidenceWaterReflectionsDisabled)
{
    performanceSessionRoot_ = options.performanceSessionDirectory.empty()
        ? saveSlots_.directory() / "profiling" / "sessions"
        : std::filesystem::path(options.performanceSessionDirectory);
    performanceToggleRequested_ = !options.performanceSessionDirectory.empty();
    sessionLaunchArguments_ = std::move(options.launchArguments);
    // Emptied into animationCatalog_, uiFont_ and inputPrompts_ above.
    startupAssets_.reset();
    startupAssetsStartup_ = {};
    checkStartupClose(window_);
    log::info(log::Category::Persistence)
        << saveSlots_.progressStatus();
    const auto levelCatalogStart = std::chrono::steady_clock::now();
    std::string campaignLoadError;
    try {
        buildLevelCatalog();
    } catch (const std::exception& error) {
        if (activeCampaign_.levelsRoot == assetRoot_ / "levels") throw;
        log::warning(log::Category::Gameplay)
            << "Could not load " << activeCampaign_.name << ". Opening the shipped campaign: " << error.what();
        activeCampaign_ = campaignLibrary_.shipped();
        saveSlots_ = SaveSlotManager(saveDirectory_);
        playerProfile_ = saveSlots_.loadActiveProfile();
        buildLevelCatalog();
        campaignLoadError = "The selected campaign could not be loaded. The shipped campaign is available.";
    }
    restoreProfileLocation();
    log::info(log::Category::Application)
        << "Asset startup phase (us): level-catalog="
        << std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now() - levelCatalogStart).count();
    SettingsEffects initialSettings = settingsCoordinator_.initialize();
    // The window was configured before renderer construction so Vulkan saw
    // the final startup extent. Reapplying it here would synchronize the OS
    // window and request a second swapchain for no visual change.
    initialSettings.window.reset();
    applySettingsEffects(initialSettings);
    if (!evidenceOutputDirectory_.empty()) {
        CpuProfiler::instance().setEnabled(options.evidenceProfilerEnabled);
#if !SOKOBAN_ENABLE_DEBUG_UI
        if (evidenceDebugUi_) {
            throw std::invalid_argument("--evidence-debug-ui requires developer tools");
        }
#endif
        // Evidence presentation policy is a process-local diagnostic override,
        // just like scale and MSAA above. Reapply it after user settings are
        // initialized so later swapchain recreation cannot silently return an
        // explicitly non-vsync capture to the persisted/default FIFO policy.
        renderer_.setPresentationPolicy({
            .vsync = options.evidenceVsyncEnabled,
            .allowTearing = !options.evidenceVsyncEnabled,
        });
        presentationSettings_.lighting.ambientOcclusionEnabled =
            evidenceAmbientOcclusionEnabled_;
        if (evidenceWaterEnabled_) {
            presentationSettings_.water =
                RenderFrameData::defaultWaterRendering();
        }
        renderer_.setFrustumCullingEnabled(
            options.evidenceFrustumCullingEnabled);
    }
    presentationSettings_.applyTileScales(assetManifest_);
    presentationSettings_.geometry.processGroundGeometry =
        options.groundGeometryProcessingEnabled;
    presentationSettings_.geometry.smoothGroundRim = options.groundRimEnabled;
    presentationSettings_.geometry.groundChunks = options.groundChunksEnabled;
    presentationSettings_.geometry.groundChunkMeshoptimizer = options.groundChunkMeshoptimizerEnabled;
    evidenceGroundRimFixture_ = options.evidenceGroundRimFixture;
    presentationSettings_.normalize();
    presentation_.setAnimationCatalog(&animationCatalog_);
    screenPreviewPresentation_.setAnimationCatalog(&animationCatalog_);
    startHeroSkeletons();
    checkStartupClose(window_);
    // The title needs no world assets. Speculative work starts after the first
    // draw, using the saved screen or the nearby selectable puzzles only.
    openTitleScreen();
    if (!campaignLoadError.empty()) titleScreen_.setCampaignError(std::move(campaignLoadError));

#if SOKOBAN_ENABLE_DEBUG_UI
    const auto toolsStartupStart = std::chrono::steady_clock::now();
    DebugUi::initialize();
    tools_->levelEditor.setMoodLibrary(&maker_.moodLibrary());
    tools_->overworldMapEditor.setMoodLibrary(&maker_.moodLibrary());
    tools_->initialize(
        SOKOBAN_SOURCE_LEVEL_DIR,
        SOKOBAN_SOURCE_ASSET_DIR,
        assetRoot_,
        campaign_.currentLevel(),
        campaign_.currentScreen(),
        assetManifest_,
        animationCatalog_);
    log::info(log::Category::Application)
        << "Asset startup phase (us): developer-tools="
        << std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now() - toolsStartupStart).count();
    checkStartupClose(window_);

    DebugUi::addTab("Engine", [this] {
        int completedTargets = 0;
        for (LevelLocation target : campaign_.overworldTargets()) {
            completedTargets += playerProfile_.screenCompleted(target) ? 1 : 0;
        }
        tools_->applicationDebugUi.draw({
            .currentLevel = campaign_.currentLevel(),
            .currentScreen = campaign_.currentScreen(),
            .inOverworld = campaign_.inOverworld(),
            .completedSelectorTargets = completedTargets,
            .selectorTargetCount = static_cast<int>(
                campaign_.overworldTargets().size()),
            .level = level_,
            .gameplaySession = gameplaySession_,
            .input = input_,
            .renderer = renderer_,
            .settings = presentationSettings_,
            .audio = *audioSystem_,
            .saveDiagnostics = saveSlots_.progressDiagnostics(),
            .audioSettings = playerProfile_.settings.audio,
            .updateAudioSettings = [this](
                PlayerProfile::AudioSettings settings,
                bool persist) {
                applySettingsEffects(
                    settingsCoordinator_.applyAudioSettings(settings, persist));
            },
        });
    });
    DebugUi::addTab("Profiler", [this] {
        drawPerformanceSessionControls();
        tools_->profilerDebugUi.draw(renderer_);
    });
    DebugUi::addTab("Performance Routes", [this] {
        const bool unsaved = tools_->levelEditor.hasUnsavedDocuments() || tools_->overworldMapEditor.dirty() ||
            tools_->splatPainter.dirty() || tools_->assetManifestEditor.dirty() || tools_->animationCatalogEditor.dirty();
        tools_->solutionRouteDebugUi.draw({
            .levelsRoot = SOKOBAN_SOURCE_LEVEL_DIR,
            .solutionsRoot = std::filesystem::path(SOKOBAN_SOURCE_LEVEL_DIR).parent_path() / "solutions",
            .routesRoot = std::filesystem::path(SOKOBAN_SOURCE_LEVEL_DIR).parent_path() / "profiling" / "routes",
            .animations = &animationCatalog_,
            .run = [this](std::filesystem::path path) { requestedSolutionRoute_ = std::move(path); },
            .runPending = !requestedSolutionRoute_.empty(),
            .runAvailable = !unsaved,
            .status = unsaved ? "Save or discard unsaved editor changes before starting an isolated route run." : "",
        });
    });
    if (const std::optional<DevSession> session =
            loadDevSession(devSessionPath_)) {
        tools_->resumeOnLaunch = session->resumeOnLaunch;
    }
    DebugUi::addMenu("Session", [this] {
        if (ImGui::MenuItem("Performance Routes...")) DebugUi::requestTabFocus("Performance Routes");
        const LevelEditor& editor = tools_->levelEditor;
        if ((editor.editingDocument() || editor.playingDraft()) &&
            ImGui::MenuItem("Resume Campaign")) {
            resumeCampaign();
        }
        tools_->drawSessionMenu();
    });
    DebugUi::addMenu("Camera", [this] {
        tools_->drawDetachedCameraMenu(
            window_.nativeHandle(),
            preparedRenderFrame_ ? &*preparedRenderFrame_ : nullptr);
    });
    DebugUi::addTopBarControl([this] {
        float speed = settingsCoordinator_.userSettings()
                          .gameplay.simulationSpeed;
        ImGui::SetNextItemWidth(180.0f);
        const bool changed = ImGui::SliderFloat(
            "Simulation speed",
            &speed,
            config::simulationSpeedSliderMinimum,
            config::simulationSpeedSliderMaximum,
            "%.3fx");
        const bool committed = ImGui::IsItemDeactivatedAfterEdit();
        if (changed || committed) {
            applySettingsEffects(
                settingsCoordinator_.applySimulationSpeed(
                    speed, committed));
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Ctrl-click to type any non-negative value, including above "
                "10x. Rendering and editor input remain at normal speed.");
        }
    });
    tools_->enableShaderHotReload(assetRoot_);
    DebugUi::addTab("Tuning", [this] {
        tools_->tuningDebugUi.draw();
    });
    DebugUi::addTab("Shaders", [this] {
        tools_->drawShaderHotReloadPanel(renderer_);
    });
    DebugUi::addTab("Log", [this] {
        tools_->logDebugUi.draw();
    });
    DebugUi::addTab("Asset Manifest", [this] {
        tools_->assetManifestDebugUi.draw(
            tools_->assetManifestEditor, *audioSystem_, window_.nativeHandle());
        tools_->drawManifestReloadStatus();
    });
    DebugUi::addTab("Level Editor", [this] {
        tools_->levelEditorDebugUi.draw(
            tools_->levelEditor,
            tools_->overworldMapEditor,
            tools_->splatPainter,
            settingsCoordinator_.userSettings().input,
            {
            .playDraft = [this](Level level) {
                startEditorDraft(std::move(level), true);
            },
            .resumeCampaign = [this] { resumeCampaign(); },
            .openGroundPainting = [this] {
                return tools_->openGroundPainting(
                    SOKOBAN_SOURCE_ASSET_DIR,
                    assetRoot_,
                    assetManifest_,
                    renderer_);
            },
            .createGroundSplatMap = [this] {
                return tools_->createGroundSplatMap(
                    SOKOBAN_SOURCE_ASSET_DIR,
                    assetRoot_,
                    assetManifest_,
                    renderer_);
            },
            .createGroundBlendMask = [this] {
                return tools_->createGroundBlendMask(
                    SOKOBAN_SOURCE_ASSET_DIR,
                    assetRoot_,
                    assetManifest_,
                    renderer_);
            },
            .prepareGroundBlendMask = [this](std::string_view textureName) {
                return tools_->prepareGroundBlendMask(textureName,
                    SOKOBAN_SOURCE_ASSET_DIR, assetRoot_, assetManifest_, renderer_);
            },
            .assetManifest = [this]() -> const AssetManifest& { return assetManifest_; },
            .tileThumbnail = [this](TileType tile) {
                // VkDescriptorSet is what ImGui's Vulkan backend uses as a
                // texture id; null means "no thumbnail, draw the swatch".
                return reinterpret_cast<uint64_t>(
                    renderer_.tileThumbnail(tile));
            },
            .bakeTileThumbnails = [this] {
                // Deferred, not run here: this callback executes inside the
                // debug UI's ImGui frame, and the bake begins ImGui and UI
                // frames of its own. Nesting them would trip ImGui's
                // frame-scope assertion.
                tools_->bakeThumbnailsRequested = true;
                return true;
            },
            .decorationMeshes = [this]()
                -> const std::vector<DecorationMeshCatalog::Entry>& {
                return tools_->decorationMeshes(
                    SOKOBAN_SOURCE_ASSET_DIR, assetManifest_).entries();
            },
            .decorationMeshStatus = [this]() -> const std::string& {
                return tools_->decorationMeshes(
                    SOKOBAN_SOURCE_ASSET_DIR, assetManifest_).status();
            },
            .refreshDecorationMeshes = [this] {
                tools_->refreshDecorationMeshes(
                    SOKOBAN_SOURCE_ASSET_DIR, assetManifest_);
            },
            .registerDecorationMesh = [this](
                const std::filesystem::path& relativePath) {
                return tools_->registerDecorationMesh(
                    SOKOBAN_SOURCE_ASSET_DIR,
                    assetRoot_,
                    relativePath,
                    assetManifest_,
                    renderer_);
            },
            }, {
                .sunAzimuthDegrees = presentationSettings_.lighting.sunAzimuthDegrees,
                .sunTiltDegrees = presentationSettings_.lighting.sunTiltDegrees,
            }, &maker_.moodLibrary(), presentationSettings_.lightingPalette());
        tools_->drawSolutionPanel();
    });
    DebugUi::addTab("Animation", [this] {
        if (tools_->animationCatalogDebugUi.draw(
                tools_->animationCatalogEditor,
                assetManifest_,
                tools_->animationPreviewDebugUi,
                renderer_)) {
            animationCatalog_ = tools_->animationCatalogEditor.catalog();
        }
    });
    if (evidenceDebugUi_) {
        DebugUi::requestTabFocus("Level Editor");
    }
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
    // saves quietly became rare exactly when there was most to lose. The one
    // Restored slide momentum recovers the completed action that caused it, so
    // the continuation still folds into the same undo entry.
    if (campaign_.gameLoaded()) {
        checkpointCurrentScreen(false);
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
        tools_->flushSolutionStore();
        saveDevSession();
    }
    tools_->shutdownDetachedCamera(window_.nativeHandle());
    tools_->shutdownEditorCursors();
    DebugUi::clearTabs();
#endif
}

#if SOKOBAN_ENABLE_DEBUG_UI
void Application::saveDevSession() const
{
    const LevelEditor& editor = tools_->levelEditor;
    DevSession session {
        .resumeOnLaunch = tools_->resumeOnLaunch,
        .editorDocument = editor.loadedDocumentPath(),
        .editingDocument = editor.editingDocument(),
        .activeLayer = static_cast<int>(editor.activeLayer()),
    };
    switch (editor.tool()) {
    case LevelEditor::Tool::Tiles:
        session.tool = "tiles";
        break;
    case LevelEditor::Tool::Decorations:
        session.tool = "decorations";
        break;
    case LevelEditor::Tool::TileDecorations:
        session.tool = "tile-decorations";
        break;
    case LevelEditor::Tool::Selectors:
        session.tool = "selectors";
        break;
    }
    try {
        sokoban::saveDevSession(devSessionPath_, session);
    } catch (const std::exception& error) {
        log::warning(log::Category::Editor)
            << "Could not save the developer session: " << error.what();
    }
}
#endif

void Application::applyLaunchRequest()
{
    bool continueGame = launchContinue_;
    std::filesystem::path editDocument = launchEditDocument_;
    std::optional<LevelLocation> startLocation;
    if (launchLevel_ >= 0) {
        startLocation = LevelLocation {
            .level = launchLevel_,
            .screen = launchScreen_,
        };
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    std::optional<DevSession> session;
    const bool explicitRequest =
        launchShowTitle_ || continueGame || startLocation || !editDocument.empty();
    if (!explicitRequest) {
        session = loadDevSession(devSessionPath_);
        if (session && session->resumeOnLaunch) {
            continueGame = true;
            if (session->editingDocument) {
                editDocument = session->editorDocument;
            }
            log::info(log::Category::Application)
                << "Resuming the last developer session (Session menu, or "
                   "--title, to start at the title instead).";
        }
    }
#else
    if (startLocation || !editDocument.empty()) {
        if (gameplayRouteMode()) {
            throw std::runtime_error("Route --level selection requires a build with developer tools");
        }
        log::warning(log::Category::Application)
            << "--level and --edit need a Debug build with developer tools; "
               "ignoring them.";
        startLocation.reset();
        editDocument.clear();
    }
#endif
    if (!continueGame && !startLocation && editDocument.empty()) {
        return;
    }

    // Continue exactly as the title's Continue does. A slot with no progress
    // has nothing to continue, so start it the way New Game would.
    if (playerProfile_.progressEmpty()) {
        startNewGame();
    } else {
        handleShellEvent(ShellTitleAction { title::Continue {} });
    }

#if SOKOBAN_ENABLE_DEBUG_UI
    if (startLocation) {
        if (!campaign_.screenExists(startLocation->level, startLocation->screen)) {
            if (gameplayRouteMode()) {
                throw std::runtime_error("The requested route starting level/screen does not exist");
            }
            log::warning(log::Category::Application)
                << "--level " << startLocation->level << " --screen "
                << startLocation->screen << " does not exist";
        } else {
            checkpointCurrentScreen(true);
            if (campaign_.startPuzzle(playerProfile_, *startLocation)) {
                loadCurrentScreen();
            }
        }
    }
    if (!editDocument.empty()) {
        LevelEditor& editor = tools_->levelEditor;
        std::filesystem::path path = editDocument;
        if (path.is_relative() && !std::filesystem::exists(path)) {
            // Accept paths relative to the repository as well as the
            // working directory: levels/level3/screen2.scr.
            path = std::filesystem::path(SOKOBAN_SOURCE_LEVEL_DIR).parent_path() /
                editDocument;
        }
        editor.selectDocument(path);
        if (editor.openDocument(path)) {
            if (session && session->editorDocument == editDocument) {
                if (session->tool == "decorations") {
                    editor.setTool(LevelEditor::Tool::Decorations);
                } else if (session->tool == "tile-decorations") {
                    editor.setTool(LevelEditor::Tool::TileDecorations);
                } else if (session->tool == "selectors") {
                    editor.setTool(LevelEditor::Tool::Selectors);
                } else {
                    editor.setTool(LevelEditor::Tool::Tiles);
                }
                editor.setActiveLayer(session->activeLayer);
            }
            editor.setEditingDocument(true);
            tools_->levelEditorDebugUi.initialize(editor);
            log::info(log::Category::Editor)
                << "Editing " << path.string() << " (layer "
                << editor.activeLayer() << ")";
        } else {
            log::warning(log::Category::Editor)
                << "Could not open " << path.string()
                << " for editing: " << editor.status();
        }
    }
#endif
}

#if SOKOBAN_ENABLE_DEBUG_UI
bool Application::bakeTileThumbnails()
{
    // The offline bake requests each icon's assets separately. Startup world
    // prefetches would also drain here and exhaust the shared upload ring.
    renderer_.cancelQueuedAssetPrefetches();
    return tools_->bakeTileThumbnails(
        renderer_,
        ui_,
        assetManifest_,
        presentationSettings_,
        animationCatalog_,
        SOKOBAN_SOURCE_ASSET_DIR,
        assetRoot_,
        window_.sizeInPixels());
}
#endif

bool Application::titleCampaignRenameOpen() const
{
    return titleScreen_.isOpen() && titleScreen_.page() == TitleScreen::Page::CampaignRename &&
        !maker_.isOpen() && !optionsMenu_.isOpen();
}

bool Application::nativeTextFocused() const
{
    if (maker_.editing() && !optionsMenu_.isOpen()) return maker_.textFocused();
    if (titleCampaignRenameOpen()) return titleScreen_.textFocused();
    return optionsMenuView_.controlsSearchFocused(optionsMenu_.state());
}

void Application::blurNativeTextInput()
{
    maker_.blurTextFields();
    titleScreen_.blurTextField();
    optionsMenuView_.blurControlsSearch();
    nativeTextInput_.setTarget(nullptr, nullptr);
}

void Application::updateNativeTextInput()
{
    const bool makerInteractive =
        maker_.editing() && maker_.textFieldsAvailable() && !optionsMenu_.isOpen();
    UiTextEdit* target = nullptr;
    UiRect caret {};
    if (makerInteractive) {
        target = maker_.activeTextEdit();
        caret = maker_.textCaret();
    } else if (titleCampaignRenameOpen()) {
        target = titleScreen_.activeTextEdit();
        caret = titleScreen_.textInputArea();
    } else {
        target = optionsMenuView_.activeTextEdit(optionsMenu_.state());
        caret = optionsMenuView_.textCaret();
    }
    SDL_Rect area {};
    if (target) {
        const Vec2 size = window_.size();
        const Vec2 pixels = window_.sizeInPixels();
        if (pixels.x > 0.0f && pixels.y > 0.0f) {
            const Vec2 position = scaleUiPosition(caret.position, pixels, size);
            const Vec2 extent = scaleUiPosition(caret.size, pixels, size);
            area = {
                static_cast<int>(std::floor(position.x)),
                static_cast<int>(std::floor(position.y)),
                std::max(1, static_cast<int>(std::ceil(extent.x))),
                std::max(1, static_cast<int>(std::ceil(extent.y))),
            };
        }
    }
    nativeTextInput_.setTarget(window_.nativeHandle(), target, area);
}

bool Application::handleNativeTextInputEvent(const SDL_Event& event)
{
    const auto& options = optionsMenu_.state();
    const bool makerInteractive = maker_.editing() && !options.open;
    const bool titleRename = titleCampaignRenameOpen();
    if (makerInteractive && (!maker_.textFieldsAvailable() || maker_.toolbarOverflowOpen())) return false;
    if ((options.open || makerInteractive || titleRename) && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
        event.button.button == SDL_BUTTON_LEFT &&
        event.button.windowID == SDL_GetWindowID(window_.nativeHandle())) {
        const Vec2 position = scaleUiPosition({ event.button.x, event.button.y },
            window_.size(), window_.sizeInPixels());
        const bool extend = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
        bool focusChanged;
        if (makerInteractive) focusChanged = maker_.handleTextPress(position, extend);
        else if (titleRename) focusChanged = titleScreen_.handleTextPress(ui_, position, extend);
        else focusChanged = optionsMenuView_.handleControlsSearchPress(ui_, options, position, extend);
        if (focusChanged) {
            updateNativeTextInput();
        }
    }
    if ((options.open || (makerInteractive && maker_.searchShortcutAvailable())) &&
        event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
        event.key.scancode == SDL_SCANCODE_F &&
        (event.key.mod & SDL_KMOD_CTRL) != 0 &&
        (event.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) == 0) {
        const auto* target = makerInteractive ? maker_.searchTextEdit()
            : optionsMenuView_.activeTextEdit(options);
        if (!target || target->composition().text.empty()) {
            const bool focused = makerInteractive ? maker_.focusSearch()
                : optionsMenuView_.focusControlsSearch(options);
            if (focused) {
                updateNativeTextInput();
                return true;
            }
        }
    }
    if (makerInteractive && maker_.handlePickerKey(event)) return true;
    const auto result = nativeTextInput_.handleEvent(event);
    if (makerInteractive) {
        if (const auto consumed = maker_.handleTextResult(event, result)) return *consumed;
    }
    if (titleRename && (result == SdlTextInputResult::Submit || result == SdlTextInputResult::Blur)) {
        titleScreen_.handleTextResult(event, result);
        return true;
    }
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
        result == SdlTextInputResult::Submit || result == SdlTextInputResult::Blur) {
        blurNativeTextInput();
    }
    return result != SdlTextInputResult::Ignored;
}

// MakerHost: the Maker's view of the renderer, the window, the shell and the
// game systems a Test Play borrows.

std::optional<MakerSceneCamera> Application::sceneCamera()
{
    if (!preparedRenderFrame_) return std::nullopt;
    const auto& frame = *preparedRenderFrame_;
    return MakerSceneCamera {
        .position = frame.cameraPosition,
        .forward = frame.cameraForward,
        .right = frame.cameraRight,
        .verticalFovDegrees = frame.cameraVerticalFovDegrees,
        .valid = frame.cameraValid,
    };
}

std::optional<GridPosition3> Application::pickCell(Vec2 position, UiRect scene)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.pickIsoGridCell(*preparedRenderFrame_, position, scene);
}

std::optional<Vec3> Application::pickGroundPoint(Vec2 position, UiRect scene)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.pickIsoGroundPoint(*preparedRenderFrame_, position, scene);
}

std::optional<ImageData> Application::loadGroundMask(std::string_view name)
{
    const auto texture = assetManifest_.findTextureIdByName(name);
    if (texture.isNone()) return std::nullopt;
    const auto& entry = assetManifest_.textures().at(texture.index());
    return loadRgbaImage(assetRoot_ / entry.path);
}

std::optional<std::size_t> Application::pickMeshDecoration(Vec2 position, UiRect scene)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.pickDecoration(*preparedRenderFrame_, position, scene);
}

std::optional<GridPosition3> Application::pickPortalCell(Vec2 position, UiRect scene)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.pickIsoPortalCell(*preparedRenderFrame_, position, scene);
}

std::optional<GridPosition3> Application::pickCellOnPlane(Vec2 position, UiRect scene, int layer)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.pickIsoGridCellOnPlane(*preparedRenderFrame_, position, scene, layer);
}

std::optional<Vec2> Application::projectToScene(Vec3 worldPoint, UiRect scene)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.projectToPixels(*preparedRenderFrame_, worldPoint, scene);
}

std::optional<UiRect> Application::primaryPlayerBounds()
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.primaryPlayerBoundsToPixels(*preparedRenderFrame_);
}

bool Application::boardAssetsLoading()
{
    // Background warming is not the board loading: only what the frame on
    // screen is still missing.
    return renderer_.assetLoadingStats().visiblePendingAssets != 0;
}

std::vector<std::filesystem::path> Application::unregisteredDecorationMeshes()
{
    std::vector<std::filesystem::path> paths;
#if SOKOBAN_ENABLE_DEBUG_UI
    tools_->refreshDecorationMeshes(SOKOBAN_SOURCE_ASSET_DIR, assetManifest_);
    for (const auto& mesh : tools_->decorationMeshes(SOKOBAN_SOURCE_ASSET_DIR, assetManifest_).entries())
        if (!mesh.registered()) paths.push_back(mesh.relativePath);
#endif
    return paths;
}

std::optional<std::string> Application::registerDecorationMesh(const std::filesystem::path& path)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    return tools_->registerDecorationMesh(SOKOBAN_SOURCE_ASSET_DIR, assetRoot_, path, assetManifest_, renderer_);
#else
    (void)path;
    return std::nullopt;
#endif
}

RenderTexture Application::tileThumbnail(TileType tile)
{
    return renderer_.makerTileThumbnail(tile);
}

SDL_Window* Application::window()
{
    return window_.nativeHandle();
}

Vec2 Application::windowSize()
{
    return window_.size();
}

Vec2 Application::windowPixelSize()
{
    return window_.sizeInPixels();
}

float Application::displayScale()
{
    return SDL_GetWindowDisplayScale(window_.nativeHandle());
}

bool Application::optionsOpen()
{
    return optionsMenu_.isOpen();
}

void Application::requestBack()
{
    handleShellEvent(ShellBackPressed {});
}

bool Application::textInputFocused()
{
    return nativeTextFocused();
}

void Application::blurTextInput()
{
    blurNativeTextInput();
}

void Application::refreshTextInput()
{
    updateNativeTextInput();
}

void Application::configurePlaytest(GameplaySession& session, GameplayPresentation& presentation)
{
    session.setStepDurationSeconds(gameplaySession_.stepDurationSeconds());
    session.setStepRates(gameplaySession_.stepRates());
    presentation.setAnimationCatalog(&animationCatalog_);
    // A new board: its heroes' feet are wherever they are, not where the
    // last board's were.
    footfalls_.forget();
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

void Application::presentFootfalls(
    const RenderFrameData& frame,
    const Level& level,
    const GameplaySession& session,
    const GameplayPresentation& presentation,
    ParticleSystem& particles,
    FrameArena& arena)
{
    if (!footfalls_.ready()) {
        return;
    }
    // Asked of the catalog every frame: the animation editor can bind a use
    // to another clip while the game runs.
    const std::array walking {
        animationCatalog_.animation(AnimationUse::PlayerMove),
        animationCatalog_.animation(AnimationUse::PlayerPush),
        animationCatalog_.animation(AnimationUse::PlayerPull),
    };
    footfallHeroes_.clear();
    if (footstepAudioActive_) {
        walkingHeroesOnGround(level, presentation, session.inFlight(), footfallHeroes_);
        std::erase_if(footfallHeroes_, [&](uint64_t id) {
            const auto hero = std::ranges::find_if(presentation.players(),
                [id](const auto& candidate) { return candidate.motion.target.id == id; });
            // A stationary shove/spell can use a walking clip. Only an actual
            // walk already followed by the tracker gets its final idle contact.
            return hero != presentation.players().end() && !hero->motion.moving &&
                !footfalls_.following(id);
        });
    }
    for (const GameplayFeedbackCue& cue :
         footfalls_.update(frame, footfallHeroes_, walking, arena)) {
        if (config::actionFeedbackEnabled) {
            actionFeedbackEffects_.emit(particles, cue);
        }
        audioSystem_->playFootstep({
            .position = cue.position - Vec3 { 0.5f, 0.5f, 0.0f },
            .entity = cue.entity,
            .material = SoundMaterial::Stone,
            .intensity = cue.strength,
        });
    }
}

void Application::ensureLevelAssets(const Level& level)
{
    // The frame asks for what it draws; this covers the rest of the board.
    renderer_.warmAssets(renderAssetRequirementsForLevel(
        level, assetManifest_, std::nullopt, &animationCatalog_));
}

void Application::setAtmosphere(const Level& level)
{
    footfalls_.forget();
    audioSystem_->setAtmosphericLevel(level);
}

void Application::restoreAtmosphere()
{
    footfalls_.forget();
    audioSystem_->setAtmosphericLevel(level_);
}

void Application::drawLectern(LecternDialog& dialog, const Level& level, GridPosition3 cell, Vec2 viewport)
{
    drawLecternDialog(dialog, level, cell, viewport);
}

void Application::drawLecternDialog(
    LecternDialog& dialog, const Level& level, GridPosition3 cell, Vec2 viewport)
{
    if (const auto* lectern = level.lecternAt(cell)) {
        dialog.draw(ui_, viewport, lectern->text, {
            .bindings = &input_.bindings(),
            .prompts = &inputPrompts_,
            .deviceClass = input_.activeDevice() == ActiveInputDevice::Gamepad
                ? BindingDeviceClass::Gamepad : BindingDeviceClass::Keyboard,
            .gamepad = input_.activeGamepadPresentation(),
        });
        playUiSounds(dialog.takeSounds());
    }
}

// One UI frame: sizes, the pointer mapping, every panel and overlay that can
// draw, and the ImGui/UI frame that brackets them.
//
// Returns whether the developer workspace is visible, because the renderer
// needs the same answer a few lines later - that one value is the only thing
// this phase leaves behind, which is what made it liftable out of a 281-line
// loop body.
bool Application::drawUiFrame(
    const InputRouter::Frame& routedInput, [[maybe_unused]] float dt)
{
    const auto uiStart = std::chrono::steady_clock::now();
    const Vec2 windowSize = window_.size();
    const Vec2 pixelSize = window_.sizeInPixels();
#if SOKOBAN_ENABLE_DEBUG_UI
    bool developerWorkspaceVisible =
        (evidenceOutputDirectory_.empty() || evidenceDebugUi_) &&
        !shellMenuOpen() && !gameplayRouteMode();
    if (!developerWorkspaceVisible) {
        tools_->releaseDetachedCameraMouse(window_.nativeHandle());
        renderer_.setGameViewportDisplay(std::nullopt);
    }
#else
    constexpr bool developerWorkspaceVisible = false;
#endif
    const auto mapPointer = [&](Vec2 position) {
        return renderer_.mapPointerToGameViewport(
            scaleUiPosition(position, windowSize, pixelSize), pixelSize);
    };
    const auto mapPointerEdge = [&](std::optional<Vec2> position) -> std::optional<Vec2> {
        return position ? std::optional { mapPointer(*position) } : std::nullopt;
    };

    ui_.beginFrame(pixelSize, {
        .position = mapPointer(routedInput.pointer.position),
        .down = routedInput.pointer.primaryDown,
        .pressedAt = mapPointerEdge(routedInput.pointer.primaryPressedAt),
        .releasedAt = mapPointerEdge(routedInput.pointer.primaryReleasedAt),
    });

    const auto debugFrameStart = std::chrono::steady_clock::now();
    renderer_.beginDebugUiFrame();
    const auto workspaceStart = std::chrono::steady_clock::now();
#if SOKOBAN_ENABLE_DEBUG_UI
    if (developerWorkspaceVisible) {
        const VkExtent2D gameExtent = renderer_.renderExtent();
        const DebugUi::DrawResult workspace = DebugUi::draw({
            .texture = renderer_.gameViewportTexture(),
            .width = gameExtent.width,
            .height = gameExtent.height,
        });
        if (workspace.gameplayFullWindow) {
            // Bypass the docked texture view so the renderer can present the
            // game directly across the full swapchain client area.
            developerWorkspaceVisible = false;
            renderer_.setGameViewportDisplay(std::nullopt);
        } else if (workspace.viewportWidth > 0.0f &&
            workspace.viewportHeight > 0.0f) {
            renderer_.setGameViewportDisplay(
                VulkanRenderer::GameViewportDisplay {
                    .position = {
                        workspace.viewportX,
                        workspace.viewportY,
                    },
                    .size = {
                        workspace.viewportWidth,
                        workspace.viewportHeight,
                    },
                    .hovered = workspace.viewportHovered,
                    .focused = workspace.viewportFocused,
                });
        } else {
            renderer_.setGameViewportDisplay(std::nullopt);
        }
    } else {
        renderer_.setGameViewportDisplay(std::nullopt);
    }
#endif
    const auto overlaysStart = std::chrono::steady_clock::now();
    if (!maker_.isOpen()) {
        if (const auto cell = gameplaySession_.readingLectern(); cell && !shellMenuOpen()) {
            drawLecternDialog(lecternDialog_, level_, *cell, pixelSize);
        } else if (screenPreviewActive_) {
            drawScreenPreviewOverlay(pixelSize);
        } else {
            drawSelectorPrompt(
                preparedRenderFrame_ ? &*preparedRenderFrame_ : nullptr);
        }
#if SOKOBAN_ENABLE_DEBUG_UI
        if (!gameplayRouteMode()) {
            tools_->drawShaderHotReloadOverlay(renderer_);
            tools_->drawDraftExitConfirmation();
            tools_->drawBrushPreview(
                renderer_,
                preparedRenderFrame_ ? &*preparedRenderFrame_ : nullptr);
            tools_->drawDecorationGizmo(
                renderer_,
                preparedRenderFrame_ ? &*preparedRenderFrame_ : nullptr,
                input_.mousePosition(),
                window_.size(),
                window_.sizeInPixels(),
                renderer_.wantsMouseCapture());
            tools_->drawSelectorLabels(
                renderer_,
                preparedRenderFrame_ ? &*preparedRenderFrame_ : nullptr);
        }
#endif
    }

    if (maker_.isOpen()) {
        maker_.drawWorkspace(pixelSize, routedInput, mapPointerEdge(routedInput.pointer.wheelPosition));
    } else if (titleScreen_.isOpen() && optionsMenu_.isOpen()) {
        TitleScreen::drawBackground(ui_, pixelSize);
    } else if (const std::optional<TitleAction> titleAction = titleScreen_.draw(
                   ui_, pixelSize, routedInput.title)) {
        handleShellEvent(ShellTitleAction { *titleAction });
    }

    if (const auto query = optionsMenuView_.controlsSearchQuery(optionsMenu_.state());
        query && *query != optionsMenu_.state().controlsFilter) {
        (void)optionsMenu_.dispatch(settingsCoordinator_.userSettings(),
            options::intent::SetControlsFilter { std::string(*query) });
    }
    if (const std::optional<OptionsAction> optionsAction =
            optionsMenu_.handleInput(
                settingsCoordinator_.userSettings(),
                routedInput.options)) {
        handleShellEvent(ShellOptionsAction { *optionsAction });
    }
    const GamepadPresentation gamepadPresentation =
        input_.activeGamepadPresentation();
    if (const std::optional<OptionsMenuIntent> intent =
            optionsMenuView_.draw(
                ui_,
                pixelSize,
                optionsMenu_.state(),
                settingsCoordinator_.userSettings(),
                &inputPrompts_,
                &gamepadPresentation,
                {
                    .wheelY = routedInput.pointer.wheel.y,
                    .wheelPosition = mapPointerEdge(routedInput.pointer.wheelPosition),
                    .revealSelection = routedInput.options.up ||
                        routedInput.options.down || routedInput.options.left ||
                        routedInput.options.right || routedInput.options.confirm,
                    .extendTextSelection = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0,
                })) {
        if (const std::optional<OptionsAction> optionsAction =
                optionsMenu_.dispatch(
                    settingsCoordinator_.userSettings(),
                    *intent)) {
            handleShellEvent(ShellOptionsAction { *optionsAction });
        }
    }
    updateNativeTextInput();
    if (!ui_.drawData().sceneViewport) {
        drawAssetLoadingOverlay(pixelSize);
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    tools_->animationPreviewDebugUi.update(dt, renderer_);
#endif
    ui_.endFrame();
    auto uiSounds = titleScreen_.takeSounds();
    const auto appendUiSounds = [&](const auto& sounds) {
        uiSounds.insert(uiSounds.end(), sounds.begin(), sounds.end());
    };
    appendUiSounds(optionsMenu_.takeSounds());
    appendUiSounds(maker_.takeSounds());
    playUiSounds(uiSounds);
    if (!startupReported_) {
        const auto elapsedUs = [](auto start, auto end) {
            return std::chrono::duration_cast<std::chrono::microseconds>(
                end - start).count();
        };
        log::info(log::Category::Application)
            << "UI first-frame work (us): begin="
            << elapsedUs(uiStart, debugFrameStart)
            << " debug-frame=" << elapsedUs(debugFrameStart, workspaceStart)
            << " workspace=" << elapsedUs(workspaceStart, overlaysStart)
            << " overlays=" << elapsedUs(overlaysStart, std::chrono::steady_clock::now());
    }
    return developerWorkspaceVisible;
}

// The end of a smoke run: the evidence capture one frame early, the capture
// finish, the residency and phase-timing report, and the stop.
void Application::finishSmokeRunIfDue(std::uint64_t renderedFrames)
{
    if (!evidenceOutputDirectory_.empty() &&
        renderedFrames + 1 == smokeFrames_) {
        captureEvidenceScene();
    }
    if (smokeFrames_ > 0 && renderedFrames >= smokeFrames_) {
        if (!evidenceOutputDirectory_.empty()) {
            finishEvidenceCapture();
        }
        const VulkanModelResources::LoadingStats assetStats =
            renderer_.assetLoadingStats();
        log::info(log::Category::Rendering)
            << "Texture residency "
            << assetStats.textureResidencyBytes << " / "
            << assetStats.textureResidencyBudgetBytes
            << " bytes; mip levels "
            << assetStats.residentTextureMipLevels << " / "
            << assetStats.availableTextureMipLevels << "; "
            << assetStats.mipDegradedTextures
            << " reduced textures omitted "
            << assetStats.mipOmittedBytes << " bytes.";
        // Eviction counters were reachable only from the debug panel,
        // which a headless smoke run never draws - so the two numbers that
        // say whether residency was under pressure, and whether it coped,
        // were missing from exactly the captures taken to find out.
        log::info(log::Category::Rendering)
            << "Residency evictions " << assetStats.residencyEvictions
            << "; capacity blocks " << assetStats.residencyBudgetBlocks
            << " (" << assetStats.residencyOversizedBlocks
            << " larger than the budget, "
            << assetStats.residencyMipPlanBlocks
            << " no mip tail fits, "
            << assetStats.residencyNoVictimBlocks
            << " nothing evictable)"
            << "; dropped draws " << assetStats.droppedDrawInstances
            << ", dropped skinned poses "
            << assetStats.droppedSkinningInstances
            << "; model residency " << assetStats.modelResidencyBytes
            << " / " << assetStats.modelResidencyBudgetBytes
            << " bytes (peak " << assetStats.modelResidencyPeakBytes
            << ").";
        log::info(log::Category::Rendering)
            << "Asset transient memory " << assetStats.transientAssetBytes
            << " bytes (peak " << assetStats.transientAssetPeakBytes
            << "); prepared payload " << assetStats.preparedAssetBytes
            << " + " << assetStats.activeDecodeReservationBytes
            << " decoding bytes / "
            << assetStats.preparedAssetBudgetBytes
            << " budget; prepared-budget deferrals "
            << assetStats.preparedBudgetDeferrals
            << ", oversized starts " << assetStats.oversizedAssetStarts
            << "; skinned packing " << assetStats.skinnedPackingPasses
            << " passes, " << assetStats.skinnedPackingAllocations
            << " allocations, " << assetStats.skinnedPackingTemporaryBytes
            << " cumulative temporary bytes (peak "
            << assetStats.skinnedPackingPeakBytes << "), "
            << assetStats.skinnedUploadBytes << " upload bytes"
            << "; queued source bytes "
            << assetStats.modelStages.queuedSourceBytes << " models, "
            << assetStats.textureStages.queuedSourceBytes << " textures, "
            << assetStats.animationStages.queuedSourceBytes << " animations"
            << "; decoding source bytes "
            << assetStats.modelStages.decodingSourceBytes << " models, "
            << assetStats.textureStages.decodingSourceBytes << " textures, "
            << assetStats.animationStages.decodingSourceBytes << " animations"
            << "; residency deferrals "
            << assetStats.modelStages.residencyDeferrals << " models over "
            << assetStats.modelStages.residencyDeferredMicroseconds
            << " us, " << assetStats.textureStages.residencyDeferrals
            << " textures over "
            << assetStats.textureStages.residencyDeferredMicroseconds
            << " us.";
        log::info(log::Category::Application)
            << "Smoke run finished after " << renderedFrames
            << " frames.";
        running_ = false;
    }
}

// What the first frame shows: a new game for a smoke run, otherwise whatever
// the command line asked for.
void Application::startLaunch()
{
    if (!solutionRoutePath_.empty()) {
        // Route initialization loads each authored start directly.
        startNewGame();
    } else if (gameplayRouteMode()) {
        launchContinue_ = true;
        applyLaunchRequest();
    } else if (smokeFrames_ > 0) {
        // Nobody is here to press New Game, and the title screen draws no
        // world behind it, so a smoke run that stayed on the title would
        // never record a tile, model, shadow or AO pass.
        log::info(log::Category::Application)
            << "Smoke run: starting a new game and rendering "
            << smokeFrames_ << " frames.";
        startNewGame();
        if (evidenceLevel_ >= 0) {
            const LevelLocation location { evidenceLevel_, evidenceScreen_ };
            if (!campaign_.screenExists(location.level, location.screen) ||
                !campaign_.startPuzzle(playerProfile_, location)) {
                throw std::invalid_argument("Evidence puzzle screen does not exist");
            }
            loadCurrentScreen();
        }
    } else if (evidenceOutputDirectory_.empty()) {
        applyLaunchRequest();
    }
}

#if SOKOBAN_ENABLE_DEBUG_UI
// Serviced between frames, where no ImGui or UI frame is open.
void Application::serviceDeveloperTools(std::uint64_t renderedFrames)
{
    if (gameplayRouteMode()) return;
    if (tools_->bakeThumbnailsRequested) {
        tools_->bakeThumbnailsRequested = false;
        (void)bakeTileThumbnails();
        // The bake drives its own frames. Do not use an older gameplay
        // frame for editor picking or gizmo projection afterward.
        preparedRenderFrame_.reset();
        // The files on disk changed, so drop what the palette already
        // loaded; it would otherwise keep showing the old pictures until
        // the next launch.
        renderer_.invalidateTileThumbnails();
    }
    tools_->serviceShaderHotReload(renderer_);
    observeEditorLevelPublications();
    if (renderedFrames > 0) {
        serviceSourceWatcher();
    }
    tools_->serviceSolutionStore();
}
#endif

void Application::pumpEvents()
{
    SOKOBAN_PROFILE_SCOPE("Application.Events");
    SDL_Event event {};
    while (SDL_PollEvent(&event)) {
        if (gameplayRouteMode()) {
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
                (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_F10)) {
                routeStopRequested_ = true;
                if (routePlaybackMode()) failGameplayRoute("Replay aborted by the operator", true);
                continue;
            }
            // Replay owns controls; OS/window events still reach the renderer.
            if (routePlaybackMode() && (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ||
                event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                event.type == SDL_EVENT_MOUSE_BUTTON_UP || event.type == SDL_EVENT_MOUSE_WHEEL ||
                event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
                event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION)) continue;
        }
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            ui_.cancelPointerInteraction();
            maker_.windowFocusLost();
        }
        if (maker_.handleCameraEvent(event) || handleNativeTextInputEvent(event)) {
            continue;
        }
        renderer_.handleEvent(event);
#if SOKOBAN_ENABLE_DEBUG_UI
        const bool detachedCameraConsumed =
            tools_->handleDetachedCameraEvent(
                event,
                window_.nativeHandle(),
                !shellMenuOpen() && evidenceOutputDirectory_.empty(),
                renderer_.wantsMouseCapture());
        if (detachedCameraConsumed) {
            continue;
        }
#endif
        InputRouter::EventContext eventContext {
            .bindingCapture = optionsMenu_.capturingBinding(),
            .shellMenuOpen = shellMenuOpen(),
            .keyboardCaptured = renderer_.wantsKeyboardCapture(),
            .mouseCaptured = renderer_.wantsMouseCapture(),
        };
#if SOKOBAN_ENABLE_DEBUG_UI
        eventContext.editorEditing =
            tools_->levelEditor.editingDocument();
        if (tools_->detachedCameraCapturingMouse()) {
            eventContext.keyboardCaptured = false;
            eventContext.mouseCaptured = false;
        }
#endif
        const InputRouter::EventResult routedEvent =
            inputRouter_.routeEvent(event, input_, eventContext);
        if (routedEvent.bindingCandidate) {
            if (const std::optional<OptionsAction> action =
                    optionsMenu_.provideBindingCandidate(
                        settingsCoordinator_.userSettings(),
                        *routedEvent.bindingCandidate)) {
                handleShellEvent(ShellOptionsAction { *action });
            }
        }
        if (routedEvent.closeRequested) {
            handleShellEvent(ShellCloseRequested {});
        }
    }
}

// Back closes one thing at a time: a developer confirmation, a pending
// decoration, a level of Maker state, and only then the shell.
void Application::handleBackAction()
{
    const InputRouter::BackAction backAction = !maker_.isOpen() && levelTransition_.active()
        ? InputRouter::BackAction::None
        : inputRouter_.backAction(input_, inputRoutingContext());
    switch (backAction) {
    case InputRouter::BackAction::CloseDraftConfirmation:
#if SOKOBAN_ENABLE_DEBUG_UI
        tools_->draftExitConfirmationOpen = false;
#endif
        break;
    case InputRouter::BackAction::OpenDraftConfirmation:
#if SOKOBAN_ENABLE_DEBUG_UI
        tools_->draftExitConfirmationOpen = true;
#endif
        break;
    case InputRouter::BackAction::CancelDecorationPlacement:
#if SOKOBAN_ENABLE_DEBUG_UI
        tools_->levelEditor.cancelDecorationPlacement();
#endif
        break;
    case InputRouter::BackAction::ShellBack:
        // The Maker unwinds its own state one level at a time; the shell
        // gets the press only when nothing there is left to close.
        if (titleCampaignRenameOpen() || !maker_.handleBack()) handleShellEvent(ShellBackPressed {});
        break;
    case InputRouter::BackAction::None:
        break;
    }
}

// When each part of the first frame began, for the startup log.
struct Application::FirstFrameTimes {
    using TimePoint = std::chrono::steady_clock::time_point;
    TimePoint launchStart;
    TimePoint launchFinished;
    TimePoint frameStart;
    TimePoint eventsStart;
    TimePoint eventsFinished;
    TimePoint updateStart;
    TimePoint uiStart;
    TimePoint buildStart;
    TimePoint renderStart;
};

void Application::reportStartup(const FirstFrameTimes& times)
{
    startupReported_ = true;
    log::info(log::Category::Application)
        << "Application startup phases (us): construction="
        << startupConstructionMicroseconds_
        << " first-frame="
        << std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now() - startupStarted_)
               .count();
    const auto elapsedUs = [](auto start, auto end) {
        return std::chrono::duration_cast<std::chrono::microseconds>(
            end - start).count();
    };
    log::info(log::Category::Application)
        << "Application first-frame work (us): launch="
        << elapsedUs(times.launchStart, times.launchFinished)
        << " services=" << elapsedUs(times.frameStart, times.eventsStart)
        << " events=" << elapsedUs(times.eventsStart, times.eventsFinished)
        << " input=" << elapsedUs(times.eventsFinished, times.updateStart)
        << " update=" << elapsedUs(times.updateStart, times.uiStart)
        << " ui=" << elapsedUs(times.uiStart, times.buildStart)
        << " build=" << elapsedUs(times.buildStart, times.renderStart)
        << " render=" << elapsedUs(times.renderStart, std::chrono::steady_clock::now());
    const RenderStats stats = renderer_.renderStats();
    log::info(log::Category::Application)
        << "Renderer first-frame work (ms): scheduling="
        << stats.assetSchedulingTiming.latestMilliseconds
        << " fence=" << stats.frameFenceWaitTiming.latestMilliseconds
        << " maintenance=" << stats.assetMaintenanceTiming.latestMilliseconds
        << " acquire=" << stats.imageAcquisitionTiming.latestMilliseconds
        << " commands=" << stats.commandRecordingTiming.latestMilliseconds
        << " present=" << stats.submitPresentTiming.latestMilliseconds;
}

bool Application::run()
{
    CpuProfiler::instance().beginCaptureEpoch();
    checkStartupClose(window_);
    startupConstructionMicroseconds_ =
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - startupStarted_).count();
    const auto launchStart = std::chrono::steady_clock::now();
    startLaunch();
    initializeGameplayRoute();
    checkStartupClose(window_);
    const auto launchFinished = std::chrono::steady_clock::now();
    std::uint64_t renderedFrames = 0;
    CpuProfiler::instance().setCurrentThreadName("Main");
    auto previousFrameStart = std::chrono::steady_clock::now();
    const auto confirmingQuit = [this] {
        return optionsMenu_.isOpen() &&
            optionsMenu_.state().page == OptionsMenuPage::QuitConfirmation;
    };
    while (running_) {
        if (solutionRouteNextSegment_) startSolutionRouteSegment();
        particleSystem_.beginMetricsFrame();
        turretFlames_.beginMetricsFrame();
        if (auto* playtest = maker_.playtest()) {
            playtest->board.particles.beginMetricsFrame();
            playtest->board.turretFlames.beginMetricsFrame();
            if (playtest->puzzle) {
                playtest->puzzle->board.particles.beginMetricsFrame();
                playtest->puzzle->board.turretFlames.beginMetricsFrame();
            }
        }
        // File setup and final GPU-query draining happen between measurement
        // windows, never in a frame being recorded.
        servicePerformanceSession(renderedFrames + 1);
        if (routePlaybackMode() && !performanceSession_.active()) {
            failGameplayRoute("Replay performance recording could not remain active");
            break;
        }
        const bool wasConfirmingQuit = confirmingQuit();
        const auto applicationFrameStart = std::chrono::steady_clock::now();
        std::optional<SessionFrame> sessionFrame;
        if (performanceSession_.active()) {
            sessionFrame.emplace();
            sessionFrame->frameId = renderedFrames + 1;
            sessionFrame->elapsedSeconds = std::chrono::duration<double>(
                applicationFrameStart - performanceSessionStarted_).count();
            if (sessionFrame->frameId > performanceFirstFrame_) {
                sessionFrame->intervalFrameId = renderedFrames;
                sessionFrame->frameIntervalMilliseconds =
                    std::chrono::duration<double, std::milli>(
                        applicationFrameStart - previousFrameStart).count();
            }
        }
        if (renderedFrames > 0 && !evidenceSceneCaptured_) {
            applicationIntervalTelemetry_.record(
                std::chrono::duration<double, std::milli>(
                    applicationFrameStart - previousFrameStart).count());
        }
        previousFrameStart = applicationFrameStart;
        CpuProfiler::instance().beginFrame(renderedFrames + 1);
        framePacer_.beginFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
        serviceDeveloperTools(renderedFrames);
        if (!requestedSolutionRoute_.empty()) {
            CpuProfiler::instance().endFrame();
            break;
        }
#endif
        const auto eventsStart = std::chrono::steady_clock::now();
        input_.beginFrame();

        pumpEvents();
        if (gameplayRouteMode() && routeStopRequested_) {
            CpuProfiler::instance().endFrame();
            break;
        }
#if SOKOBAN_ENABLE_DEBUG_UI
        if (!gameplayRouteMode() && input_.keyPressed(SDL_SCANCODE_F8)) {
            performanceToggleRequested_ = true;
        }
        if (!gameplayRouteMode() && input_.keyPressed(SDL_SCANCODE_F9)) {
            performanceMarkerRequested_ = true;
        }
#endif

        const auto eventsFinished = std::chrono::steady_clock::now();
        if (!routePlaybackMode()) {
            if (gameplayRouteMode() && inputRouter_.backAction(input_, inputRoutingContext()) != InputRouter::BackAction::None) {
                failGameplayRoute("Shell/menu navigation is outside gameplay routes; stop with F10 first");
                CpuProfiler::instance().endFrame();
                break;
            }
            handleBackAction();
        }

        InputRouter::Frame routedInput =
            inputRouter_.routeFrame(input_, inputRoutingContext());
        // An evidence run plays its scripted keys as if they were pressed.
        for (const EvidenceMove& move : evidenceMoves_) {
            if (renderedFrames < move.frame ||
                renderedFrames - move.frame >= move.heldFrames) {
                continue;
            }
            const bool pressed = renderedFrames == move.frame;
            GameplayLoop::InputFrame& keys = routedInput.gameplay;
            switch (move.key) {
            case 'U': keys.up = { pressed, true }; break;
            case 'D': keys.down = { pressed, true }; break;
            case 'L': keys.left = { pressed, true }; break;
            case 'R': keys.right = { pressed, true }; break;
            case 'Z': keys.undoPressed = pressed; keys.undoDown = true; break;
            case 'G': keys.handleGemPressed = pressed; break;
            case 'A': keys.interactPressed = pressed; break;
            default: break;
            }
        }
#if SOKOBAN_ENABLE_DEBUG_UI
        if (!gameplayRouteMode()) handleDraftPlaybackShortcuts(routedInput);
#endif
        const float measuredDt = frameTimer_.tick(simulationTiming_);
        // Animated evidence advances by a fixed step, independent of GPU speed.
        // Otherwise freeze the scene for the existing image A/B workflow.
        float wallClockDt = evidenceOutputDirectory_.empty()
            ? measuredDt
            : (evidenceAnimate_ && renderedFrames + 1 < smokeFrames_ ? 1.0f / 60.0f : 0.0f);
        prepareGameplayRouteInput(routedInput, wallClockDt);
        if (!routeFailure_.empty()) {
            CpuProfiler::instance().endFrame();
            break;
        }
        const float dt = solutionRoutePlan_ ? wallClockDt : SimulationTiming::scaledDelta(
            wallClockDt,
            settingsCoordinator_.userSettings().gameplay.simulationSpeed);
        maker_.updateDetachedCamera(wallClockDt);
        const auto updateStart = std::chrono::steady_clock::now();
        {
            SOKOBAN_PROFILE_SCOPE("Application.Update");
            update(
                dt,
                routedInput,
                preparedRenderFrame_ ? &*preparedRenderFrame_ : nullptr);
        }
        const auto uiStart = std::chrono::steady_clock::now();
        if (!evidenceSceneCaptured_) {
            applicationUpdateTelemetry_.record(
                std::chrono::duration<double, std::milli>(uiStart - updateStart).count());
        }
        bool developerWorkspaceVisible = false;
        {
            SOKOBAN_PROFILE_SCOPE("Application.UI");
            // Menus and developer tools remain responsive in wall-clock time,
            // independent of the selected gameplay simulation speed.
            developerWorkspaceVisible = drawUiFrame(routedInput, wallClockDt);
        }
        maker_.updateAutosave();
        if (!running_) {
            renderer_.discardDebugUiFrame();
            CpuProfiler::instance().endFrame();
            break;
        }
        if (!wasConfirmingQuit && confirmingQuit() && campaign_.gameLoaded()) {
            // Gameplay is paused by the dialog. Start saving that checkpoint
            // while the player decides, and still capture it on exit.
            checkpointCurrentScreen(true);
        }
        const auto buildStart = std::chrono::steady_clock::now();
        if (!evidenceSceneCaptured_) {
            applicationUiTelemetry_.record(
                std::chrono::duration<double, std::milli>(buildStart - uiStart).count());
        }
        {
            SOKOBAN_PROFILE_SCOPE("Application.Build render frame");
            RenderFrameData frame = buildRenderFrame(routedInput);
            auto preview = buildScreenPreviewRenderFrame(
                renderFrameArenas_[renderFrameArenaIndex_]);
            preparedRenderFrame_ = renderer_.prepareFrame(
                std::move(frame), std::move(preview));
        }
        if (!evidenceSceneCaptured_) {
            applicationBuildTelemetry_.record(
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - buildStart).count());
        }
        const auto renderStart = std::chrono::steady_clock::now();
        {
            SOKOBAN_PROFILE_SCOPE("Application.Render");
            renderer_.drawFrame(
                *preparedRenderFrame_,
                ui_.drawData(),
                developerWorkspaceVisible,
                renderedFrames + 1);
        }
        const auto renderFinished = std::chrono::steady_clock::now();
        // Publish CPU work before deliberate pacing and evidence readback.
        // The application telemetry also includes the profiler's processing.
        CpuProfiler::instance().endFrame();
        const auto profilerFinished = std::chrono::steady_clock::now();
        // Verification is capture overhead, outside application timing scopes.
        (void)finishGameplayRouteFrame(routedInput, wallClockDt);
        if (sessionFrame) {
            const auto milliseconds = [](auto elapsed) {
                return std::chrono::duration<double, std::milli>(elapsed).count();
            };
            sessionFrame->applicationMilliseconds = milliseconds(
                profilerFinished - applicationFrameStart);
            sessionFrame->updateMilliseconds = milliseconds(uiStart - updateStart);
            sessionFrame->uiMilliseconds = milliseconds(buildStart - uiStart);
            sessionFrame->buildMilliseconds = milliseconds(renderStart - buildStart);
            sessionFrame->rendererMilliseconds = milliseconds(renderFinished - renderStart);
            sessionFrame->profilerMilliseconds = milliseconds(profilerFinished - renderFinished);
            if (renderer_.submittedApplicationFrameId() == sessionFrame->frameId) {
                sessionFrame->stats = renderer_.lastFrameStats();
            }
            sessionFrame->effectsAvailable = frameEffectMetrics_.has_value();
            if (frameEffectMetrics_) sessionFrame->effects = *frameEffectMetrics_;
            const bool campaignView = campaign_.gameLoaded() && !maker_.isOpen();
            sessionFrame->level = campaignView && !campaign_.inOverworld()
                ? campaign_.currentLevel() : -1;
            sessionFrame->screen = campaignView
                ? campaign_.inOverworld() ? static_cast<int>(campaign_.activeOverworldScreen())
                    : campaign_.currentScreen()
                : -1;
            sessionFrame->context = maker_.isOpen() ? "maker"
                : optionsMenu_.isOpen() ? "menu"
                : titleScreen_.isOpen() ? "title"
                : developerWorkspaceVisible ? "developer_workspace"
                : campaign_.inOverworld() ? "overworld" : "gameplay";
#if SOKOBAN_ENABLE_DEBUG_UI
            if (!maker_.isOpen() && (tools_->levelEditor.editingDocument() || tools_->levelEditor.playingDraft())) {
                sessionFrame->level = -1;
                sessionFrame->screen = -1;
                sessionFrame->context = tools_->levelEditor.playingDraft() ? "draft_playtest" : "developer_editor";
            }
#endif
            sessionFrame->recorderMilliseconds =
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - profilerFinished).count();
        }
        if (!evidenceSceneCaptured_) {
            applicationFrameTelemetry_.record(
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - applicationFrameStart).count());
        }
        if (!startupReported_) {
            reportStartup({
                .launchStart = launchStart,
                .launchFinished = launchFinished,
                .frameStart = applicationFrameStart,
                .eventsStart = eventsStart,
                .eventsFinished = eventsFinished,
                .updateStart = updateStart,
                .uiStart = uiStart,
                .buildStart = buildStart,
                .renderStart = renderStart,
            });
        }
        ++renderedFrames;
        if (renderer_.hasFatalFailure()) {
            log::error(log::Category::Application)
                << "Rendering stopped: " << renderer_.fatalFailureMessage();
            running_ = false;
        } else {
            finishSmokeRunIfDue(renderedFrames);
        }
        if (running_) {
            serviceUpcomingAssetPrefetch();
            const auto pacingStart = std::chrono::steady_clock::now();
            if (sessionFrame) {
                sessionFrame->postRenderMilliseconds =
                    std::chrono::duration<double, std::milli>(pacingStart - profilerFinished).count()
                    - sessionFrame->recorderMilliseconds;
            }
            framePacer_.pace();
            applicationPacingTelemetry_.record(
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - pacingStart).count());
            if (sessionFrame) {
                sessionFrame->framePacingMilliseconds =
                    std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - pacingStart).count();
            }
        }
        if (sessionFrame) {
            // Include post-render work such as transition prefetch planning.
            // Deliberate pacing and capture snapshot/collection are separate.
            sessionFrame->applicationMilliseconds =
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - applicationFrameStart).count()
                - std::max(0.0, sessionFrame->framePacingMilliseconds)
                - sessionFrame->recorderMilliseconds;
            recordPerformanceFrame(std::move(*sessionFrame));
        }
    }
    finishGameplayRoute();
    stopPerformanceSession(routeFailure_.empty());
    audioSystem_.reset();
    log::debug(log::Category::Application) << "Audio stopped for shutdown.";
#if SOKOBAN_ENABLE_DEBUG_UI
    observeEditorLevelSaves();
#endif
    return !renderer_.hasFatalFailure() && !performanceSessionFailed_ && routeFailure_.empty();
}

void Application::updateMakerPlaytest(float dt, const InputRouter::Frame& input)
{
    if (optionsMenu_.isOpen()) {
        audioSystem_->update(dt, false, false);
        return;
    }

    if (input.gameplay.interactPressed && maker_.tryEnterPlaytestSelector()) {
        audioSystem_->update(dt, false, false);
        return;
    }

    auto& playtest = *maker_.playtest();
    auto& board = playtest.activeBoard();
    auto& session = board.session;
    auto& presentation = board.presentation;
    const auto* world = !playtest.puzzle && playtest.overworld ? &*playtest.overworld : nullptr;
    const CameraAngles angles = makerPlaytestAngles(board.level, world, session.state());
    presentation.advanceClocks(dt, session.moving() && session.activeAction().reversed);
    presentation.updateCameraPitch(input.showTopDownView ? 0.0f : angles.pitchDegrees,
        dt, config::cameraPitchTransitionSeconds);
    presentation.updateCameraYaw(angles.yawDegrees, dt, config::cameraPitchTransitionSeconds);

    const auto reading = session.readingLectern();
    const auto result = GameplayLoop::update(
        board.level, session, presentation, input.gameplay, dt, true);
    if (reading && (input.gameplay.interactPressed || input.gameplay.dismissPressed)) {
        playGameplaySounds(result.sounds);
        audioSystem_->update(dt, false, false);
        return;
    }
    if (session.readingLectern() && session.readingLectern() != reading) {
        board.lecternDialog.reset();
    }
    if (!reading || !session.readingLectern() || session.moving() || result.stateCommitted) {
        board.particles.update(dt);
    }
    if (input.gameplay.restartPressed && !reading) {
        board.solved = false;
    }
    if (result.draftSolved && playtest.puzzle) playtest.progress.recordCompletion(playtest.puzzle->id);
    board.solved |= result.draftSolved;
    presentGameplayEffects(board.level, session, presentation, board.particles,
        board.turretFlames, board.beams, result, input.gameplay, dt);
    updateGameplayAudio(dt, board.level, session, presentation);
}

void Application::update(
    float dt,
    const InputRouter::Frame& input,
    const VulkanRenderer::PreparedFrame* previousRenderFrame)
{
    footstepAudioActive_ = false;
    screenPreviewActive_ = false;
    pollHeroSkeletons();
    if (maker_.playing()) {
        updateMakerPlaytest(dt, input);
        return;
    }
    if (titleScreen_.isOpen() || maker_.isOpen()) {
        audioSystem_->playMusicForLevel(0);
    }
#if !SOKOBAN_ENABLE_DEBUG_UI
    (void)previousRenderFrame;
#endif

    const bool reversed =
        gameplaySession_.moving() &&
        gameplaySession_.activeAction().reversed;
    presentation_.advanceClocks(dt, reversed);
#if SOKOBAN_ENABLE_DEBUG_UI
    const bool editorDraftPlaying = tools_->levelEditor.playingDraft();
    if (!editorDraftPlaying && solveCapture_ && solveCapture_->playingDraft) {
        solveCapture_.reset();
    }
#else
    constexpr bool editorDraftPlaying = false;
#endif
    const bool detachedCameraActive =
#if SOKOBAN_ENABLE_DEBUG_UI
        tools_->detachedCameraActive();
#else
        false;
#endif
    const bool showOverworldMap =
        !detachedCameraActive && input.showOverworldMap &&
        campaign_.inOverworld() &&
        !editorDraftPlaying;
    const CameraAngles cameraAngles = gameplayCameraAngles();
    presentation_.updateCameraPitch(
        (!detachedCameraActive &&
                (input.showTopDownView || showOverworldMap))
            ? 0.0f
            : cameraAngles.pitchDegrees,
        dt,
        config::cameraPitchTransitionSeconds);
    presentation_.updateCameraYaw(
        cameraAngles.yawDegrees, dt, config::cameraPitchTransitionSeconds);
    const float overviewStep = config::cameraPitchTransitionSeconds <= 0.0f
        ? 1.0f
        : std::max(dt, 0.0f) / config::cameraPitchTransitionSeconds;
    overworldOverviewProgress_ = showOverworldMap
        ? std::min(overworldOverviewProgress_ + overviewStep, 1.0f)
        : std::max(overworldOverviewProgress_ - overviewStep, 0.0f);

#if SOKOBAN_ENABLE_DEBUG_UI
    // Last frame's board interaction decides the editor's tool cursor; any
    // menu, modal or fly camera puts the ordinary cursor back.
    tools_->updateEditorCursor(
        !shellMenuOpen() && !tools_->draftExitConfirmationOpen &&
        !detachedCameraActive && tools_->levelEditor.editingDocument());
#endif
    if (shellMenuOpen()) {
        audioSystem_->update(dt, false, false);
        return;
    }

#if SOKOBAN_ENABLE_DEBUG_UI
    if (tools_->draftExitConfirmationOpen) {
        audioSystem_->update(dt, false, false);
        return;
    }
    if (detachedCameraActive) {
        tools_->updateDetachedCamera(dt, input_);
    }
    if (tools_->levelEditor.editingDocument()) {
        audioSystem_->update(dt, false, false);
        audioSystem_->playMusicForLevel(
            campaign_.inOverworld() ? 0 : campaign_.currentLevel());
        if (!detachedCameraActive) {
            tools_->updateEditorInteraction(
                input.editor,
                previousRenderFrame,
                renderer_,
                window_.size(),
                window_.sizeInPixels());
        }
        return;
    }
#endif

    if (overworldFogReveal_) {
        overworldFogReveal_->progress += std::max(dt, 0.0f) /
            config::fogOfWarRevealDurationSeconds;
        if (overworldFogReveal_->progress >= 1.0f) {
            overworldFogReveal_.reset();
        }
    }

    if (levelTransition_.active()) {
        updateLevelTransition(dt);
        audioSystem_->update(dt, false, false);
        return;
    }

    if (!gameplaySession_.readingLectern() && updateScreenPreview(
            !detachedCameraActive && input.previewScreen,
            dt)) {
        audioSystem_->update(dt, false, false);
        return;
    }

    const auto readingBeforeUpdate = gameplaySession_.readingLectern();
    if (!readingBeforeUpdate && input.gameplay.interactPressed &&
        tryEnterSelector()) {
        audioSystem_->update(dt, false, false);
        return;
    }
    const bool dismissingLectern = readingBeforeUpdate &&
        (input.gameplay.interactPressed || input.gameplay.dismissPressed);
    const GameplayLoop::InputFrame gameplayInput = detachedCameraActive && !dismissingLectern
        ? GameplayLoop::InputFrame {} : input.gameplay;
    if (!readingBeforeUpdate) {
        if (!editorDraftPlaying) {
            campaign_.addElapsedTime(dt);
        }
        particleSystem_.update(dt);
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    if (solveCapture_) {
        solveCapture_->frames.push_back({ .input = gameplayInput, .elapsedSeconds = dt });
    }
#endif
    const GameplayLoop::UpdateResult gameplayResult = GameplayLoop::update(
        level_,
        gameplaySession_,
        presentation_,
        gameplayInput,
        dt,
        solutionRoutePlan_ ? solutionRoutePlan_->segments[solutionRouteSegment_].playingDraft : editorDraftPlaying);
    if (dismissingLectern) {
        playGameplaySounds(gameplayResult.sounds);
        audioSystem_->update(dt, false, false);
        return;
    }
    if (const auto reading = gameplaySession_.readingLectern(); reading && reading != readingBeforeUpdate) {
        lecternDialog_.reset();
    }
    if (readingBeforeUpdate && (!gameplaySession_.readingLectern() ||
        gameplaySession_.moving() || gameplayResult.stateCommitted)) {
        if (!editorDraftPlaying) {
            campaign_.addElapsedTime(dt);
        }
        particleSystem_.update(dt);
    }
    if (gameplayResult.stateCommitted && campaign_.inOverworld() &&
        overworldMap_ && !editorDraftPlaying) {
        const std::optional<OverworldScreenId> playerScreen =
            CampaignSession::sharedPlayerScreen(
                *overworldMap_, gameplaySession_.state());
        if (playerScreen &&
            *playerScreen != campaign_.activeOverworldScreen()) {
            const bool firstVisit = !campaign_.overworldScreenDiscovered(
                playerProfile_, *playerScreen);
            if (!campaign_.transitionOverworldScreen(
                    playerProfile_, *playerScreen)) {
                log::error(log::Category::Gameplay)
                    << "Could not commit overworld screen transition to "
                    << *playerScreen;
            } else {
                upcomingAssetPrefetchPending_ = true;
                if (firstVisit && !gameplaySession_.state().players.empty()) {
                    const GridPosition3 entry =
                        gameplaySession_.state().players.front().cell;
                    audioSystem_->playOneShot(soundSetName(GameplaySound::WorldDiscover), 0.0f,
                        { .position = Vec3 { static_cast<float>(entry.x),
                            static_cast<float>(entry.y), static_cast<float>(entry.z) } });
                    overworldFogReveal_ = OverworldFogReveal {
                        .screen = *playerScreen,
                        .origin = {
                            static_cast<float>(entry.x) + 0.5f,
                            static_cast<float>(entry.y) + 0.5f,
                        },
                    };
                }
            }
        }
    }
    presentGameplayEffects(level_, gameplaySession_, presentation_, particleSystem_,
        turretFlames_, beams_, gameplayResult, input.gameplay, dt);
#if SOKOBAN_ENABLE_DEBUG_UI
    if (!solutionRoutePlan_ && gameplayResult.draftSolved) {
        tools_->levelEditor.markDraftSolved();
    }
    if (solveCapture_ && (solveCapture_->playingDraft ? gameplayResult.draftSolved
                                                    : gameplayResult.screenSolved)) {
        auto solve = std::move(solveCapture_);
        tools_->saveSolve(std::move(*solve));
    } else if (gameplayResult.screenSolved && !campaign_.inOverworld() && developerFilesWritable()) {
        log::info(log::Category::Editor)
            << "Campaign solve of level" << campaign_.currentLevel()
            << "/screen" << campaign_.currentScreen() << " resumed from a checkpoint. "
               "Play Draft starts the screen at its authored state and captures the full solve.";
    }
#endif
    if (gameplayResult.screenSolved && !solutionRoutePlan_) {
        advanceScreen();
    } else if (!editorDraftPlaying && gameplayResult.stateCommitted &&
        campaign_.deferCheckpoint()) {
        checkpointCurrentScreen(true);
    }
    if (!gameplaySession_.readingLectern() && campaign_.updateDeferredCheckpoint(
            dt,
            gameplaySession_.moving(),
            editorDraftPlaying)) {
        checkpointCurrentScreen(true);
    }

    updateGameplayAudio(dt, level_, gameplaySession_, presentation_);
}

void Application::presentGameplayEffects(const Level& level, const GameplaySession& session,
    GameplayPresentation& presentation, ParticleSystem& particles,
    TurretFlameSystem& turretFlames, BeamEffectSystem& beams,
    const GameplayLoop::UpdateResult& result,
    const GameplayLoop::InputFrame& input, float dt)
{
    if (result.mirrorActivated) {
        SoundSource source;
        if (!result.mirrorSwapDestinations.empty()) {
            const auto cell = result.mirrorSwapDestinations.front();
            source.position = Vec3 { static_cast<float>(cell.x),
                static_cast<float>(cell.y), static_cast<float>(cell.z) };
        }
        audioSystem_->playOneShot("mirror-swap", 0.0f, source);
        for (GridPosition3 destination :
             result.mirrorSwapDestinations) {
            particles.emit(
                {
                    static_cast<float>(destination.x) + 0.5f,
                    static_cast<float>(destination.y) + 0.5f,
                    static_cast<float>(destination.z) +
                        config::mirrorSwapSmokeElevation,
                },
                mirrorSwapParticleEffect_);
        }
    }
    if (result.witchSwapped) {
        for (GridPosition3 destination :
             result.witchSwapDestinations) {
            particles.emit(
                {
                    static_cast<float>(destination.x) + 0.5f,
                    static_cast<float>(destination.y) + 0.5f,
                    static_cast<float>(destination.z) +
                        config::mirrorSwapSmokeElevation,
                },
                witchSwapParticleEffect_);
        }
    }
    for (GridPosition3 cell : result.crystalPuffs) {
        particles.emit(
            { static_cast<float>(cell.x) + 0.5f,
              static_cast<float>(cell.y) + 0.5f,
              static_cast<float>(cell.z) + 0.4f },
            crystalChangeParticleEffect_);
    }
    for (const GameplayFeedbackCue& cue : result.feedback) {
        actionFeedbackEffects_.emit(particles, cue);
    }
    if (input.undoPressed || input.undoDown || input.restartPressed) {
        turretFlames.reset();
    }
    turretFlames.update(level, session.state(), session.readingLectern() ? 0.0f : dt,
        &presentation);
    for (const GameplayLoop::UpdateResult::TurretShotPresentation& shot :
         result.turretShots) {
        turretFlames.triggerShot(shot.shot, shot.impactDelaySeconds);
        presentation.triggerTurretShot(
            shot.shot.turret.id,
            shot.shot.direction);
    }
    // Beams are traced from where things are drawn, so after the
    // presentation has taken this frame's step.
    beams.update(level, session.state(), session.readingLectern() ? 0.0f : dt,
        &presentation);
    playGameplaySounds(result.sounds);
}

void Application::playGameplaySounds(std::span<const GameplaySoundEvent> events)
{
    if (std::ranges::any_of(events, [](const auto& event) {
            return event.sound == GameplaySound::Undo || event.sound == GameplaySound::Restart;
        })) {
        audioSystem_->stopOneShots();
    }
    for (const auto& event : events) {
        audioSystem_->playOneShot(soundSetName(event.sound), 0.0f, event.source);
    }
}

void Application::playUiSounds(std::span<const UiSound> sounds)
{
    std::array<bool, 256> played {};
    for (const auto sound : sounds) {
        const auto index = static_cast<std::size_t>(sound);
        if (played[index]) continue;
        played[index] = true;
        audioSystem_->playOneShot(uiSoundSetName(sound));
    }
}

void Application::updateGameplayAudio(float dt, const Level& level, const GameplaySession& session,
    const GameplayPresentation& presentation)
{
    footstepAudioActive_ = dt > 0.0f && !session.readingLectern();
    walkingHeroesOnGround(level, presentation, session.inFlight(), footfallHeroes_);
    bool fallbackWalking = false;
    for (std::size_t index = 0; index < session.state().players.size(); ++index) {
        const auto& player = session.state().players[index];
        const EntityId id = resolvedEntityId(EntityKind::Player, player.id, index);
        if (std::ranges::find(footfallHeroes_, id) == footfallHeroes_.end()) continue;
        const auto hero = std::ranges::find_if(presentation.players(),
            [id](const auto& candidate) { return candidate.motion.target.id == id; });
        if (hero == presentation.players().end() || !hero->motion.moving) continue;
        fallbackWalking |= !footfalls_.tracks(
            assetManifest_.characterModel(player.character.value_or(level.character())),
            animationCatalog_.animation(hero->animationUse));
    }
    const auto movementLoops = footstepAudioActive_
        ? movementLoopState(level, presentation, session.inFlight()) : MovementLoopState {};
    audioSystem_->update(dt, fallbackWalking && footstepAudioActive_,
        footstepAudioActive_ && stonesScrapingGround(level, presentation, session.inFlight()),
        movementLoops.minecartTravel, movementLoops.elevatorTravel,
        AtmosphericAudio::listenerPosition(session.state(), presentation,
            session.activeHeroController()), movementLoops);
    audioSystem_->playMusicForLevel(
        maker_.playing() || campaign_.inOverworld() ? 0 : campaign_.currentLevel(),
        session.activeHeroCharacter());
}

void Application::loadCurrentScreen()
{
    overworldFogReveal_.reset();
    refreshLevelCatalogIfNeeded();
    if (!campaign_.inOverworld() && !campaign_.screenExists(
            campaign_.currentLevel(), campaign_.currentScreen())) {
        restoreProfileLocation();
    }
    const CampaignSession::WorldRestore restore =
        campaign_.prepareWorldLoad(playerProfile_);

    const std::optional<LevelLocation> location = campaign_.inOverworld()
        ? std::nullopt
        : std::optional<LevelLocation> { campaign_.location() };
    const std::filesystem::path path = campaign_.inOverworld()
        ? (overworldMap_ ? overworldRoot() : overworldPath())
        : screenPath(campaign_.currentLevel(), campaign_.currentScreen());

    auto puzzleDefinition = location
        ? std::optional { Level::loadDefinitionFromFile(path) } : std::nullopt;
    Level loadedLevel = puzzleDefinition
        ? Level::loadFromDefinition(*puzzleDefinition, pathText(path))
        : catalogOverworldLevel();

    const bool shippedLevels = campaignLibrary_.usesShippedLevels(activeCampaign_);
    const bool restored = applyLevel(
        std::move(loadedLevel),
        restore.snapshot ? &*restore.snapshot : nullptr,
        shippedLevels ? location : std::nullopt,
        campaign_.inOverworld() && overworldMap_.has_value());
    if (shippedLevels) {
        gameplayGroundGeometrySource_ = (campaign_.inOverworld() && overworldMap_
            ? path / "layout.json" : path).lexically_relative(activeCampaign_.levelsRoot);
    }
    if (restore.checkpointMatched && !restored) {
        log::warning(log::Category::Persistence)
            << "Discarded invalid gameplay checkpoint for "
            << (campaign_.inOverworld() ? "the overworld" : "puzzle");
        if (campaign_.inOverworld()) {
            playerProfile_.overworldCheckpoint.reset();
        } else {
            playerProfile_.activeScreen.reset();
        }
    }
    campaign_.finishWorldLoad(playerProfile_);
#if SOKOBAN_ENABLE_DEBUG_UI
    draftWorldLoaded_ = false;
    if (location && developerFilesWritable() && shippedLevels) {
        const auto& state = gameplaySession_.state();
        const EntityId firstController = state.players.empty()
            ? invalidEntityId : rules::playerControllerId(state, 0);
        // A validated empty history starts on the authored board. The
        // controller and ambient-motion flag are independent of that history.
        const bool atAuthoredStart = !restored ||
            (restore.snapshot->undoStack.empty() && !gameplaySession_.automaticMotionPaused() &&
                gameplaySession_.activeHeroController() == firstController);
        if (atAuthoredStart) {
            solveCapture_ = std::make_unique<solution::SolveToStore>(solution::SolveToStore {
                .name = "level" + std::to_string(location->level) +
                    "/screen" + std::to_string(location->screen),
                .definition = std::move(*puzzleDefinition),
                .playingDraft = false,
            });
        }
    }
    tools_->levelEditor.setPlayingDraft(false);
    tools_->levelEditor.setEditingDocument(false);
    tools_->hoverCell.reset();
    tools_->pickedCell.reset();
#endif
    checkpointCurrentScreen(true);
    upcomingAssetPrefetchPending_ = true;

    log::debug(log::Category::Gameplay)
        << "player entered "
        << (campaign_.inOverworld() ? "the overworld" : "puzzle");
}

bool Application::applyLevel(
    Level level,
    const GameplaySession::Snapshot* snapshot,
    std::optional<LevelLocation> location,
    bool composedOverworld)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    solveCapture_.reset();
#endif
    // A level change makes speculative work for the prior world irrelevant,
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
        renderer_.warmAssets(renderActionAssetRequirementsForLevel(
            level, assetManifest_, &animationCatalog_));
    } else {
        renderer_.warmAssets(renderAssetRequirementsForLevel(
            level, assetManifest_, location, &animationCatalog_));
    }
    gameplayGroundGeometryStore_.invalidate();
    gameplayGroundGeometrySource_.clear();
    level_ = std::move(level);
    bool restored = snapshot && gameplaySession_.restore(
        level_, *snapshot, campaign_.inOverworld());
    if (restored && composedOverworld && overworldMap_ &&
        !overworldActionStateAllowed(*overworldMap_, gameplaySession_.state())) {
        restored = false;
    }
    if (!restored) {
        gameplaySession_.reset(level_);
    }
    if (composedOverworld && overworldMap_) {
        gameplaySession_.setActionAdmissionPolicy([this](const GameState& state) {
            return overworldMap_ &&
                overworldActionStateAllowed(*overworldMap_, state);
        });
    } else {
        gameplaySession_.clearActionAdmissionPolicy();
    }
    presentation_.resetEntities(gameplaySession_.state());
    audioSystem_->setAtmosphericLevel(level_);
    audioSystem_->playMusicForLevel(
        campaign_.inOverworld() ? 0 : campaign_.currentLevel(),
        gameplaySession_.activeHeroCharacter());
    particleSystem_.reset();
    turretFlames_.reset();
    beams_.reset();
    footfalls_.forget();
    campaign_.markWorldLoaded();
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
    const int moveCount = gameplaySession_.playerMoveCount();
    beginLevelTransition([this, moveCount] {
        refreshLevelCatalogIfNeeded();
        if (!campaign_.screenExists(campaign_.currentLevel(), campaign_.currentScreen())) {
            loadCurrentScreen();
            return;
        }
        const bool campaignWasComplete = campaign_.allTargetsCompleted(playerProfile_);
        handlePuzzleCompleted(campaign_.completePuzzle(
            playerProfile_, moveCount, &catalogOverworldLevel()), campaignWasComplete);
    }, GameplaySound::WorldReturn);
}

void Application::handlePuzzleCompleted(
    const CampaignSession::PuzzleCompleted& completed, bool campaignWasComplete)
{
    auto& checkpoint = playerProfile_.overworldCheckpoint;
    if (!completed.nextPuzzle && overworldMap_ && checkpoint &&
        checkpoint->topologyFingerprint == overworldMap_->fingerprint()) {
        const auto screen = CampaignSession::sharedPlayerScreen(
            *overworldMap_, checkpoint->session.state);
        if (screen && *screen != checkpoint->activeScreen &&
            campaign_.transitionOverworldScreen(playerProfile_, *screen)) {
            checkpoint->activeScreen = *screen;
        }
    }
    persistProfile(true);
    if (completed.nextPuzzle) {
        (void)campaign_.startPuzzle(playerProfile_, *completed.nextPuzzle);
    }
    loadCurrentScreen();
    if (completed.gameCompleted && !campaignWasComplete) {
        audioSystem_->playOneShot(soundSetName(GameplaySound::CampaignComplete), 0.0f,
            { .survivesWorldChange = true });
    }
}

void Application::beginLevelTransition(
    std::function<void()> midpointAction, std::optional<GameplaySound> sound)
{
    if (!midpointAction || !levelTransition_.start()) {
        return;
    }
    levelTransitionMidpointAction_ = std::move(midpointAction);
    if (sound) {
        audioSystem_->playOneShot(soundSetName(*sound), 0.0f,
            { .survivesWorldChange = true });
    }
    screenPreviewActive_ = false;
}

void Application::updateLevelTransition(float dt)
{
    const LevelTransition::UpdateResult result = levelTransition_.update(dt);
    if (!result.midpointReached || !levelTransitionMidpointAction_) {
        return;
    }

    std::function<void()> action =
        std::move(levelTransitionMidpointAction_);
    levelTransitionMidpointAction_ = {};
    action();
}

const Level::ScreenSelector* Application::currentOverworldSelector() const
{
    if (!campaign_.gameLoaded() || !campaign_.inOverworld() ||
        levelTransition_.active() || shellMenuOpen()
#if SOKOBAN_ENABLE_DEBUG_UI
        || tools_->levelEditor.editingDocument() ||
        tools_->levelEditor.playingDraft() || tools_->detachedCameraActive()
#endif
    ) {
        return nullptr;
    }
    return CampaignSession::selectorForInteraction(level_, gameplaySession_);
}

bool Application::tryEnterSelector()
{
    const Level::ScreenSelector* sharedSelector =
        currentOverworldSelector();
    if (!sharedSelector || !sharedSelector->target) {
        if (sharedSelector) {
            log::warning(log::Category::Gameplay)
                << "Selector " << sharedSelector->id
                << " has no assigned screen";
        }
        return false;
    }
    if (!campaign_.screenExists(
            sharedSelector->target->level,
            sharedSelector->target->screen)) {
        log::warning(log::Category::Gameplay)
            << "Selector " << sharedSelector->id
            << " targets missing screen " << sharedSelector->target->level
            << ':' << sharedSelector->target->screen;
        return false;
    }
    if (campaign_.selectorViewState(
            playerProfile_, *sharedSelector->target, sharedSelector->id).status ==
        ScreenSelectorStatus::Unavailable) {
        log::debug(log::Category::Gameplay)
            << "Selector " << sharedSelector->id
            << " has an unfinished prerequisite";
        return false;
    }

    // Queue the current return point before changing the profile context.
    checkpointCurrentScreen(true);
    const LevelLocation target = *sharedSelector->target;
    beginLevelTransition([this, target] {
        refreshLevelCatalogIfNeeded();
        (void)campaign_.startPuzzle(playerProfile_, target);
        loadCurrentScreen();
    }, GameplaySound::WorldEnter);
    return true;
}

bool Application::updateScreenPreview(bool requested, float dt)
{
    if (!requested) {
        return false;
    }

    const Level::ScreenSelector* selector =
        currentOverworldSelector();
    if (!selector || !selector->target ||
        !campaign_.screenExists(
            selector->target->level, selector->target->screen) ||
        campaign_.selectorViewState(
            playerProfile_, *selector->target, selector->id).status ==
            ScreenSelectorStatus::Unavailable) {
        return false;
    }

    if (!screenPreviewLevel_ ||
        screenPreviewTarget_ != selector->target) {
        try {
            Level preview = Level::loadFromFile(screenPath(
                selector->target->level,
                selector->target->screen));
            screenPreviewSession_.reset(preview);
            screenPreviewPresentation_.resetEntities(
                screenPreviewSession_.state());
            screenPreviewLevel_ = std::move(preview);
            screenPreviewTarget_ = *selector->target;
            previewGroundGeometryStore_.invalidate();
            previewGroundGeometrySource_ = screenPath(
                selector->target->level, selector->target->screen)
                .lexically_relative(activeCampaign_.levelsRoot);
        } catch (const std::exception& error) {
            log::error(log::Category::Gameplay)
                << "Could not preview screen "
                << selector->target->level << ':'
                << selector->target->screen << ": " << error.what();
            screenPreviewLevel_.reset();
            screenPreviewTarget_.reset();
            return false;
        }
    }

    screenPreviewPresentation_.advanceClocks(dt, false);
    screenPreviewActive_ = true;
    return true;
}

std::optional<RenderFrameData>
Application::buildScreenPreviewRenderFrame(FrameArena& arena) const
{
    if (!screenPreviewActive_ || !screenPreviewLevel_ ||
        !screenPreviewTarget_) {
        return std::nullopt;
    }

    const GameState& projectedState = screenPreviewSession_.projectedStateView();
    const auto& activationPreview = screenPreviewSession_.activationPreview(*screenPreviewLevel_);
    const bool shippedLevels = campaignLibrary_.usesShippedLevels(activeCampaign_);
    RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = assetManifest_,
        .level = *screenPreviewLevel_,
        .state = screenPreviewSession_.state(),
        .activeHeroController =
            screenPreviewSession_.activeHeroController(),
        .moving = false,
        .projectedState = projectedState,
        .presentation = screenPreviewPresentation_,
        .settings = presentationSettings_,
        .animations = &animationCatalog_,
        .conveyorBeltScrollOffset =
            screenPreviewPresentation_.conveyorBeltScrollOffset(
                screenPreviewSession_.stepDurationSeconds()),
        .levelLocation = screenPreviewTarget_,
        .useNumberedGroundMaps = shippedLevels,
        .selectorState = [this](LevelLocation target) {
            return campaign_.selectorViewState(playerProfile_, target);
        },
        .cachedActivationPreviews = true,
        .activationPreview = activationPreview ? &*activationPreview : nullptr,
        .invalidMirrorBeams = screenPreviewSession_.invalidMirrorBeams(*screenPreviewLevel_),
        .invalidMirrorEntities = screenPreviewSession_.invalidMirrorPreview(*screenPreviewLevel_).entities,
        .groundGeometryCache = &previewGroundGeometryCache_,
        .moodLibrary = &maker_.moodLibrary(),
    }, arena);
    if (shippedLevels && presentationSettings_.geometry.smoothGroundRim &&
        presentationSettings_.geometry.processGroundGeometry) {
        frame.processedGroundArtifact = previewGroundGeometryStore_.get(
            previewGroundGeometrySource_, *screenPreviewLevel_, assetManifest_,
            previewGroundGeometryCache_.rebuildCount(), assetRoot_);
    }
    // The preview and live world can contain the same stable actor IDs. Keep
    // their GPU animation instances independent so one idle pose cannot
    // overwrite the other's skinning buffers.
    constexpr uint64_t previewInstanceNamespace = uint64_t { 1 } << 63;
    for (RenderFrameData::Tile& tile : frame.tiles) {
        if (tile.animationInstanceId != 0) {
            tile.animationInstanceId |= previewInstanceNamespace;
        }
    }
    return frame;
}

void Application::drawSelectorPrompt(
    const VulkanRenderer::PreparedFrame* frame)
{
    if (!frame) {
        return;
    }

    const Level::ScreenSelector* selector =
        currentOverworldSelector();
    if (!selector || !selector->target ||
        !campaign_.screenExists(
            selector->target->level, selector->target->screen) ||
        campaign_.selectorViewState(
            playerProfile_, *selector->target, selector->id).status ==
            ScreenSelectorStatus::Unavailable ||
        presentation_.players().empty()) {
        return;
    }

    const std::optional<UiRect> playerBounds =
        renderer_.primaryPlayerBoundsToPixels(*frame);
    std::optional<Vec2> arrowTip;
    if (playerBounds) {
        constexpr float gapAbovePlayer = 10.0f;
        constexpr float minimumArrowTipY = 56.0f;
        arrowTip = Vec2 {
            playerBounds->position.x + playerBounds->size.x * 0.5f,
            std::max(
                playerBounds->position.y - gapAbovePlayer,
                minimumArrowTipY),
        };
    }
    const BindingDeviceClass device =
        input_.activeDevice() == ActiveInputDevice::Gamepad
        ? BindingDeviceClass::Gamepad
        : BindingDeviceClass::Keyboard;
    const InputBinding* enterBinding =
        SelectorPrompt::bindingView(
            input_.bindings(), InputAction::MenuConfirm, device);
    const InputBinding* previewBinding =
        SelectorPrompt::bindingView(
            input_.bindings(), InputAction::PreviewScreen, device);
    if (arrowTip && enterBinding && previewBinding) {
        const GamepadPresentation gamepad = input_.activeGamepadPresentation();
        const std::optional<InputPromptGlyph> enterGlyph =
            inputPrompts_.glyphForBinding(*enterBinding, gamepad);
        const std::optional<InputPromptGlyph> previewGlyph =
            inputPrompts_.glyphForBinding(*previewBinding, gamepad);
        if (enterGlyph && previewGlyph) {
            SelectorPrompt::draw(ui_, *arrowTip, *enterGlyph, *previewGlyph);
        } else {
            const std::string_view enterLabel =
                SelectorPrompt::bindingLabel(
                    input_.bindings(), InputAction::MenuConfirm, device, ui_.frameArena());
            const std::string_view previewLabel =
                SelectorPrompt::bindingLabel(
                    input_.bindings(), InputAction::PreviewScreen, device, ui_.frameArena());
            if (!enterLabel.empty() && !previewLabel.empty()) {
                SelectorPrompt::draw(ui_, *arrowTip, enterLabel, previewLabel);
            }
        }
    }
}

void Application::drawAssetLoadingOverlay(Vec2 viewport)
{
    const VulkanModelResources::LoadingStats stats =
        renderer_.assetLoadingStats();
    // Only what the frame on screen is missing. Upcoming and prefetched
    // content loads behind it without the player waiting on anything.
    const uint32_t pending = stats.visiblePendingAssets;
    if (pending == 0 && stats.failedAssets == 0) {
        return;
    }

    const float width = std::min(460.0f, std::max(260.0f, viewport.x - 32.0f));
    const UiRect panel {
        .position = { (viewport.x - width) * 0.5f, 22.0f },
        .size = { width, stats.failedAssets > 0 ? 104.0f : 78.0f },
    };
    ui_.rect(panel, { 0.025f, 0.035f, 0.045f, 0.90f });
    ui_.rect({
        .position = panel.position,
        .size = { panel.size.x, 2.0f },
    }, { 0.24f, 0.70f, 0.95f, 0.95f });
    ui_.centeredText({
        .position = { panel.position.x, panel.position.y + 8.0f },
        .size = { panel.size.x, 24.0f },
    }, "Loading world assets", { 0.91f, 0.95f, 1.0f, 1.0f }, 19.0f);

    const uint32_t requested = stats.visibleRequestedAssets;
    const uint32_t ready = requested - std::min(pending, requested);
    const float progress = requested == 0
        ? 0.0f
        : std::clamp(
            static_cast<float>(ready) / static_cast<float>(requested),
            0.0f,
            1.0f);
    const UiRect track {
        .position = { panel.position.x + 18.0f, panel.position.y + 39.0f },
        .size = { panel.size.x - 36.0f, 10.0f },
    };
    ui_.rect(track, { 0.12f, 0.16f, 0.20f, 1.0f });
    ui_.rect({
        .position = track.position,
        .size = { track.size.x * progress, track.size.y },
    }, { 0.24f, 0.70f, 0.95f, 1.0f });

    char detail[96] {};
    std::snprintf(detail, sizeof(detail), "%u / %u ready  -  %u pending",
        ready, requested, pending);
    ui_.centeredText({
        .position = { panel.position.x, panel.position.y + 53.0f },
        .size = { panel.size.x, 20.0f },
    }, detail, { 0.76f, 0.82f, 0.88f, 1.0f }, 15.0f);
    if (stats.failedAssets > 0) {
        ui_.centeredText({
            .position = { panel.position.x, panel.position.y + 76.0f },
            .size = { panel.size.x, 20.0f },
        }, "Some art failed to load; fallback visuals are in use.",
            { 1.0f, 0.72f, 0.38f, 1.0f }, 14.0f);
    }
}

void Application::drawScreenPreviewOverlay(Vec2 viewport)
{
    ScreenPreviewOverlay::draw(ui_, viewport);
}

void Application::openTitleScreen()
{
    refreshCampaignList();
    titleScreen_.setSaveSlots(saveSlotInfos(), saveSlots_.activeSlot());
    titleScreen_.open();
    audioSystem_->playMusicForLevel(0);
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
    if (incoming.id == activeCampaign_.id && incoming.levelsRoot == activeCampaign_.levelsRoot) {
        commit();
        activeCampaign_.name = std::move(incoming.name);
        return;
    }
    auto content = loadCampaignContent(incoming.levelsRoot);
    if (campaign_.gameLoaded()) checkpointCurrentScreen(true);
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
    content.session.resetForProfile(profile);

    // The replacement is ready and the outgoing progress writer is idle. A failed
    // selection or removal can still leave the outgoing campaign active.
    commit();
    if (incomingSlots) saveSlots_ = std::move(*incomingSlots);
    playerProfile_ = std::move(profile);
    activeCampaign_ = std::move(incoming);
    installCampaignContent(std::move(content));
    levelTransition_ = {};
    levelTransitionMidpointAction_ = {};
    screenPreviewActive_ = false;
    screenPreviewLevel_.reset();
    screenPreviewTarget_.reset();
    overworldFogReveal_.reset();
    overworldOverviewProgress_ = 0.0f;
    overworldTransitionPlanner_.cancel();
    renderer_.cancelQueuedAssetPrefetches();
    upcomingAssetPrefetchPending_ = true;
#if SOKOBAN_ENABLE_DEBUG_UI
    solveCapture_.reset();
    draftWorldLoaded_ = false;
    tools_->levelEditor.setEditingDocument(false);
    tools_->levelEditor.setPlayingDraft(false);
#endif
}

void Application::selectCampaign(std::string_view id)
{
    try {
        activateCampaign(campaignLibrary_.get(id), [&] {
            if (id != activeCampaign_.id) {
                std::filesystem::create_directories(saveDirectory_);
                atomicFile::write(saveDirectory_ / "active-campaign.txt", std::string(id) + '\n');
            }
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
                atomicFile::write(saveDirectory_ / "active-campaign.txt", activeCampaign_.id + '\n');
            } catch (const std::exception& error) {
                log::warning(log::Category::Persistence) << "Could not update the active campaign marker: " << error.what();
            }
        }
    } else {
        remove();
    }
    refreshCampaignList();
    titleScreen_.setSaveSlots(saveSlotInfos(), saveSlots_.activeSlot());
}

std::vector<SaveSlotInfo> Application::saveSlotInfos() const
{
    std::vector<SaveSlotInfo> slots;
    for (const SaveSlotManager::SlotSummary& summary :
        saveSlots_.slotSummaries(
            playerProfile_, campaign_.overworldTargets())) {
        slots.push_back({
            .state = summary.state,
            .completed = summary.completed,
            .currentLevel = summary.currentLevel,
            .completedLevels = summary.completedLevels,
        });
    }
    return slots;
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
        checkpointCurrentScreen(true);
    } else {
        persistProfile(true);
    }

    std::optional<PlayerProfile> switched;
    try {
        switched = saveSlots_.switchTo(slot, playerProfile_);
    } catch (const std::exception& error) {
        const std::string message =
            "Could not switch to save slot " + std::to_string(slot + 1) +
            ": " + error.what();
        log::error(log::Category::Persistence) << message;
        titleScreen_.setSaveSlotError(message);
        return false;
    }
    if (!switched) {
        return false;
    }
    playerProfile_ = std::move(*switched);
    titleScreen_.setSaveSlotError({});
    log::info(log::Category::Persistence)
        << saveSlots_.progressStatus();

    // The new slot's world loads on Continue/New Game, like at boot.
    campaign_.resetForProfile(playerProfile_);
    renderer_.cancelQueuedAssetPrefetches();
    upcomingAssetPrefetchPending_ = true;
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
        const std::string message =
            "Could not delete save slot " + std::to_string(slot + 1) +
            ": " + deletion.message;
        log::error(log::Category::Persistence) << message;
        // Keep the current profile and world exactly as they were. Refreshing
        // the summaries retains the saved slot instead of presenting a false
        // empty state.
        titleScreen_.setSaveSlots(saveSlotInfos(), saveSlots_.activeSlot());
        titleScreen_.setSaveSlotError(message);
        return;
    }

    if (slot == saveSlots_.activeSlot()) {
        // The file stays absent until the player starts playing again.
        playerProfile_.resetProgress();
        campaign_.resetForProfile(playerProfile_);
        renderer_.cancelQueuedAssetPrefetches();
        upcomingAssetPrefetchPending_ = true;
    }
    titleScreen_.setSaveSlots(saveSlotInfos(), saveSlots_.activeSlot());
    if (deletion.cleanupPending) {
        log::warning(log::Category::Persistence) << deletion.message;
        titleScreen_.setSaveSlotError(deletion.message);
    } else {
        titleScreen_.setSaveSlotError({});
    }
}

void Application::persistSettings(bool immediate)
{
    saveSlots_.saveSettings(playerProfile_, immediate);
}

ShellFacts Application::shellFacts() const
{
    return {
        .gameLoaded = campaign_.gameLoaded(),
        .optionsOpen = optionsMenu_.isOpen(),
        .titleOpen = titleScreen_.isOpen(),
        .titleAtMainPage = titleScreen_.page() == TitleScreen::Page::Main,
#if SOKOBAN_ENABLE_DEBUG_UI
        .editorActive = tools_->levelEditor.editingDocument() || draftWorldLoaded_,
#endif
        .makerOpen = maker_.isOpen(),
    };
}

void Application::handleShellEvent(const ShellEvent& event)
{
    for (const ShellCommand& command : shellFlow_.handle(event, shellFacts())) {
        executeShellCommand(command);
    }
}

void Application::executeShellCommand(const ShellCommand& command)
{
    std::visit(flow::Overloaded {
        [&](const shell::LoadCurrentScreen&) {
            restoreProfileLocation();
            loadCurrentScreen();
        },
        [&](const shell::ResumeCampaign&) {
#if SOKOBAN_ENABLE_DEBUG_UI
            resumeCampaign();
#endif
        },
        [&](const shell::CloseTitle&) { titleScreen_.close(); },
        [&](const shell::OpenTitle&) { openTitleScreen(); },
        [&](const shell::TitleBack&) { titleScreen_.back(); },
        [&](const shell::OpenMaker&) { maker_.open(); },
        [&](const shell::CloseMaker&) {
            maker_.close();
            selectCampaign(activeCampaign_.id);
        },
        [&](const shell::SelectCampaign& action) { selectCampaign(action.id); },
        [&](const shell::RenameCampaign& action) {
            try {
                renameCampaign(action.id, action.name);
                titleScreen_.campaignRenamed();
            } catch (const std::exception& error) {
                titleScreen_.setCampaignError(error.what());
            }
        },
        [&](const shell::RemoveCampaign& action) {
            try {
                removeCampaign(action.id);
            } catch (const std::exception& error) {
                titleScreen_.setCampaignError(error.what());
            }
        },
        [&](const shell::StartNewGame&) { startNewGame(); },
        [&](const shell::StartNewGameOnSlot& start) {
            (void)executeNewGameOnSlot(
                start,
                [&](int slot) { return switchSaveSlot(slot); },
                [&] { startNewGame(); });
        },
        [&](const shell::SwitchSlot& switchSlot) {
            (void)switchSaveSlot(switchSlot.slot);
        },
        [&](const shell::DeleteSlot& deleteSlot) {
            deleteSaveSlot(deleteSlot.slot);
        },
        [&](const shell::OpenOptions& open) {
            maker_.releaseCameraMouse();
            optionsMenu_.open(open.pauseContext);
        },
        [&](const shell::CloseOptions&) { optionsMenu_.close(); },
        [&](const shell::OptionsBack&) { optionsMenu_.back(); },
        [&](const shell::ApplySettings& apply) {
            applySettingsEffects(
                settingsCoordinator_.applyUserSettings(
                    apply.settings));
        },
        [&](const shell::RequestQuitConfirmation&) {
            maker_.prepareForQuitConfirmation();
            blurNativeTextInput();
            optionsMenu_.requestQuitConfirmation();
        },
        [&](const shell::Quit&) { running_ = false; },
    }, command);
}

bool Application::shellMenuOpen() const
{
    return optionsMenu_.isOpen() || titleScreen_.isOpen() || maker_.isOpen();
}

void Application::startNewGame()
{
    titleScreen_.close();
    refreshLevelCatalogIfNeeded();
    campaign_.startNewGame(playerProfile_);
    loadCurrentScreen();
}

void Application::checkpointCurrentScreen(bool immediateSave)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (draftWorldLoaded_) {
        persistProfile(immediateSave);
        return;
    }
#endif
    campaign_.writeCheckpoint(playerProfile_, gameplaySession_.snapshot());
    persistProfile(immediateSave);
}

void Application::applySettingsEffects(const SettingsEffects& effects)
{
    if (effects.window) {
        if (effects.window->fullscreen) {
            window_.setFullscreen(true);
        } else if (effects.window->maximized) {
            window_.setWindowedMaximized();
        } else {
            window_.setWindowedSize(
                effects.window->width, effects.window->height);
        }
    }
    if (effects.antiAliasingSamples) {
        renderer_.setAntiAliasingMode(
            antiAliasingModeForSamples(*effects.antiAliasingSamples));
    }
    if (effects.renderScalePercent) {
        renderer_.setRenderScalePercent(*effects.renderScalePercent);
    }
    if (effects.presentation) {
        renderer_.setPresentationPolicy(*effects.presentation);
    }
    if (effects.frameRateLimit) {
        framePacer_.setFrameRateLimit(*effects.frameRateLimit);
    }
    if (effects.audio) {
        audioSystem_->setMasterVolume(effects.audio->masterVolume);
        audioSystem_->setMusicVolume(effects.audio->musicVolume);
        audioSystem_->setSoundVolume(effects.audio->soundVolume);
    }
    if (effects.input) {
        input_.setBindings(*effects.input);
    }
    if (effects.saveProgress) {
        persistProfile(effects.immediatePersistence);
    }
    if (effects.saveSettings) {
        persistSettings(effects.immediatePersistence);
    }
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

InputRouter::RoutingContext Application::inputRoutingContext() const
{
    InputRouter::RoutingContext context {
        .optionsOpen = optionsMenu_.isOpen(),
        .titleOpen = titleScreen_.isOpen(),
        .makerOpen = maker_.isOpen(),
        .makerPlaying = maker_.playing(),
        .lecternOpen = maker_.playing()
            ? maker_.playtest()->activeBoard().session.readingLectern().has_value()
            : gameplaySession_.readingLectern().has_value() && !shellMenuOpen(),
        .keyboardCaptured = renderer_.wantsKeyboardCapture(),
        .mouseCaptured = renderer_.wantsMouseCapture(),
        .nativeTextEditing = nativeTextFocused(),
        .makerDialogOpen = maker_.dialogOpen(),
        .makerVariationMenuOpen = maker_.variationMenuOpen(),
        .makerBoardFocused = maker_.boardCursorFocused(),
    };
#if SOKOBAN_ENABLE_DEBUG_UI
    context.editorEditing = tools_->levelEditor.editingDocument();
    context.tilePlacementReady = context.editorEditing &&
        tools_->levelEditor.tool() == LevelEditor::Tool::Tiles;
    context.decorationPlacementReady =
        context.editorEditing &&
        tools_->levelEditor.placingDecoration();
    context.tileDecorationPlacementReady = context.decorationPlacementReady &&
        tools_->levelEditor.tool() == LevelEditor::Tool::TileDecorations;
    context.editorViewportShortcutsAllowed =
        renderer_.allowsViewportShortcuts();
    context.draftPlaying = tools_->levelEditor.playingDraft();
    context.draftExitConfirmationOpen = tools_->draftExitConfirmationOpen;
#endif
    return context;
}

std::filesystem::path Application::screenPath(
    int levelIndex,
    int screenIndex) const
{
    if (const auto* path = puzzleCatalog_.findScreen({ levelIndex, screenIndex })) {
        return *path;
    }
    throw std::out_of_range("puzzle screen " + std::to_string(levelIndex) + ':' +
        std::to_string(screenIndex) + " is not in the staged catalog");
}

std::filesystem::path Application::overworldPath() const
{
    return activeCampaign_.levelsRoot / "overworld.scr";
}

std::filesystem::path Application::overworldRoot() const
{
    return activeCampaign_.levelsRoot / "overworld";
}

const Level& Application::catalogOverworldLevel() const
{
    return overworldMap_ ? overworldMap_->level() : *legacyOverworld_;
}

void Application::refreshLevelCatalogIfNeeded()
{
#if SOKOBAN_ENABLE_DEBUG_UI
    observeEditorLevelPublications();
#endif
    if (levelCatalogStale_) {
        try {
            buildLevelCatalog();
        } catch (const std::exception& error) {
            levelCatalogStale_ = false;
            log::error(log::Category::Gameplay)
                << "Could not refresh staged campaign catalog: " << error.what();
        }
    }
}

void Application::buildLevelCatalog()
{
    installCampaignContent(loadCampaignContent(activeCampaign_.levelsRoot, campaign_));
}

void Application::installCampaignContent(CampaignContent content)
{
    puzzleCatalog_ = std::move(content.puzzles);
    overworldMap_ = std::move(content.overworld);
    legacyOverworld_ = std::move(content.legacyOverworld);
    campaign_ = std::move(content.session);
    levelCatalogStale_ = false;
}

void Application::restoreProfileLocation()
{
    refreshLevelCatalogIfNeeded();
    const bool restoringOverworld =
        playerProfile_.worldContext == PlayerProfile::WorldContext::Overworld;
    const LevelLocation saved {
        .level = playerProfile_.currentLevel,
        .screen = playerProfile_.currentScreen,
    };
    if (!campaign_.restoreProfileLocation(playerProfile_)) {
        if (restoringOverworld) {
            log::warning(log::Category::Persistence)
                << "Saved overworld checkpoint does not match the current "
                   "topology; returning to the authored start";
        } else {
            log::warning(log::Category::Persistence)
                << "Saved level location " << saved.level << ':' <<
                saved.screen << " does not exist; falling back to the overworld";
        }
    }
}

void Application::serviceUpcomingAssetPrefetch()
{
    if (levelCatalogStale_) {
        return;
    }
    if (upcomingAssetPrefetchPending_) {
        upcomingAssetPrefetchPending_ = false;
        renderer_.cancelQueuedAssetPrefetches();
        overworldTransitionPlanner_.cancel();
        puzzleAssetPrefetchPending_ = false;
#if SOKOBAN_ENABLE_DEBUG_UI
        if (tools_->levelEditor.editingDocument() ||
            tools_->levelEditor.playingDraft()) {
            return;
        }
#endif
        // Overworld plans are queued ahead of the puzzles, which the player
        // reaches only through the overworld.
        const bool shippedLevels = campaignLibrary_.usesShippedLevels(activeCampaign_);
        try {
            if (campaign_.gameLoaded()) {
                if (campaign_.inOverworld() && overworldMap_) {
                    // The frame already draws the active screen and the ones
                    // around it. Crossing a seam makes a neighbour the
                    // active screen and brings the screens around that one
                    // into view, so warm those one crossing ahead. A
                    // committed crossing sets the pending flag again, which
                    // replans from the new screen.
                    renderer_.preloadAssets(overworldTransitionPlanner_.begin(
                        *overworldMap_, campaign_.activeOverworldScreen(),
                        assetManifest_, &animationCatalog_, shippedLevels));
                }
            } else if (campaign_.inOverworld()) {
                // Still on the title, and Continue or New Game opens the
                // overworld. Its frames ask for exactly what they draw, but
                // none exists yet, so use the wait: warm what the saved
                // screen's first frame shows.
                renderer_.preloadAssets(overworldMap_
                    ? renderAssetRequirementsForOverworldNeighborhood(
                          *overworldMap_, campaign_.activeOverworldScreen(),
                          assetManifest_, &animationCatalog_, shippedLevels)
                    : renderAssetRequirementsForLevel(
                          catalogOverworldLevel(), assetManifest_,
                          std::nullopt, &animationCatalog_));
            }
        } catch (const std::exception& error) {
            overworldTransitionPlanner_.cancel();
            log::warning(log::Category::Assets)
                << "overworld asset preload skipped: " << error.what();
        }
        puzzleAssetPrefetchPending_ = true;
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
    if (puzzleAssetPrefetchPending_) {
        puzzleAssetPrefetchPending_ = false;
        prefetchUpcomingPuzzleAssets();
    }
}

void Application::prefetchUpcomingPuzzleAssets()
{
    std::vector<LevelLocation> targets;
    if (!campaign_.gameLoaded() && !campaign_.inOverworld()) {
        targets.push_back({ campaign_.currentLevel(), campaign_.currentScreen() });
    } else {
        targets = puzzleAssetPrefetchTargets(
            campaign_, playerProfile_, overworldMap_ ? &*overworldMap_ : nullptr);
    }
    RenderAssetRequirements requirements;
    const bool shippedLevels = campaignLibrary_.usesShippedLevels(activeCampaign_);
    for (LevelLocation target : targets) {
        try {
            requirements.merge(renderAssetRequirementsForLevel(
                Level::loadFromFile(screenPath(target.level, target.screen)),
                assetManifest_,
                shippedLevels ? std::optional { target } : std::nullopt,
                &animationCatalog_));
        } catch (const std::exception& error) {
            log::warning(log::Category::Assets)
                << "asset preload skipped "
                << target.level << ':' << target.screen
                << ": " << error.what();
        }
    }
    renderer_.preloadAssets(requirements);
}

void Application::warmEditedModuleBodies(const RenderFrameData& frame)
{
    // A played level asks only for the ground and cliff bodies it draws. An
    // edit can change which body any neighbouring cell selects, and one that
    // is not loaded yet would leave its cell empty for a few frames, so an
    // edited board keeps every body of the variants it uses loaded. Hover
    // previews are tiles of the frame too, which warms a variant as soon as
    // the brush shows it.
    const uint32_t variants = moduleBodyVariantsInFrame(frame);
    const uint32_t unwarmed = variants & ~editedModuleVariantsWarmed_;
    if (unwarmed == 0) {
        return;
    }
    editedModuleVariantsWarmed_ |= unwarmed;
    renderer_.warmAssets(
        renderAssetRequirementsForModuleVariants(unwarmed, assetManifest_));
}

FrameArena& Application::beginRenderFrameArena()
{
    renderFrameArenaIndex_ =
        (renderFrameArenaIndex_ + 1) % renderFrameArenas_.size();
    FrameArena& arena = renderFrameArenas_[renderFrameArenaIndex_];
    arena.reset();
    return arena;
}

#if SOKOBAN_ENABLE_DEBUG_UI
void Application::resumeCampaign()
{
    tools_->splatPainter.close();
    tools_->draftExitConfirmationOpen = false;
    if (draftWorldLoaded_ || levelCatalogStale_) {
        if (!draftWorldLoaded_) {
            checkpointCurrentScreen(false);
        }
        loadCurrentScreen();
    } else {
        tools_->levelEditor.setEditingDocument(false);
        tools_->hoverCell.reset();
        tools_->pickedCell.reset();
        upcomingAssetPrefetchPending_ = true;
    }
    DebugUi::requestGameViewportFocus();
}

void Application::startEditorDraft(Level level, bool fromAuthoredStart)
{
    // F5 can return to the editor while the draft still owns the gameplay
    // session. Save the campaign before the first draft replaces that session.
    if (!draftWorldLoaded_) {
        checkpointCurrentScreen(true);
        draftWorldLoaded_ = true;
    }
    // A puzzle draft keeps the campaign wherever it currently is,
    // so derive its render assets from the edited document rather
    // than from the unrelated campaign location. Composed
    // overworld drafts select maps through their per-screen
    // regions instead.
    const std::optional<LevelLocation> draftLocation =
        tools_->levelEditor.draftOverworldMap()
        ? std::nullopt
        : levelLocationFromScreenPath(
              tools_->levelEditor.loadedDocumentPath());
    // Playing a draft leaves the document view; a half-finished
    // paint session would otherwise keep painting on the level
    // being played.
    tools_->splatPainter.close();
    (void)applyLevel(
        std::move(level), nullptr, draftLocation);
    if (tools_->levelEditor.draftOverworldMap()) {
        gameplaySession_.setActionAdmissionPolicy(
            [this](const GameState& state) {
                const OverworldMap* map =
                    tools_->levelEditor.draftOverworldMap();
                return map &&
                    overworldActionStateAllowed(*map, state);
            });
    } else if (fromAuthoredStart && !tools_->levelEditor.editingOverworld() &&
        developerFilesWritable()) {
        const LevelEditor& editor = tools_->levelEditor;
        const auto& path = editor.loadedDocumentPath();
        std::string name = "the editor draft";
        if (!path.empty()) {
            const auto absolute = std::filesystem::absolute(path).lexically_normal();
            const auto sourceRoot = std::filesystem::absolute(editor.sourceLevelRoot()).lexically_normal();
            const auto relative = absolute.lexically_relative(sourceRoot);
            const auto display = (!relative.empty() && *relative.begin() != ".."
                    ? relative : absolute).generic_u8string();
            name.assign(display.begin(), display.end());
            name += " (draft)";
        }
        solveCapture_ = std::make_unique<solution::SolveToStore>(solution::SolveToStore {
            .name = std::move(name),
            .definition = editor.documentDefinition(),
            .playingDraft = true,
        });
    }
}

void Application::playEditorDraft(std::optional<GridPosition3> heroStart)
{
    if (std::optional<Level> level =
            tools_->levelEditor.beginDraftPlayback(
                &tools_->overworldMapEditor, heroStart)) {
        startEditorDraft(std::move(*level), !heroStart);
    }
}

namespace {

// Copies an edited source file over its staged copy, so a later load (and
// the next launch) sees it without a content build.
void mirrorIntoRuntime(
    const std::filesystem::path& source,
    const std::filesystem::path& runtime)
{
    std::ifstream stream(source, std::ios::binary);
    if (!stream) {
        throw std::runtime_error("cannot read " + source.string());
    }
    std::ostringstream contents;
    contents << stream.rdbuf();
    std::filesystem::create_directories(runtime.parent_path());
    atomicFile::write(runtime, contents.str());
}

} // namespace

void Application::configureSourceWatcher()
{
    const std::filesystem::path sourceAssets = SOKOBAN_SOURCE_ASSET_DIR;
    SourceWatcher& watcher = tools_->sourceWatcher;
    watcher.watchTree(SOKOBAN_SOURCE_LEVEL_DIR, { ".scr", ".json" }, true);
    std::vector<std::filesystem::path> files {
        sourceAssets / "manifest.json",
        sourceAssets / "animation_catalog.json",
    };
    for (const AssetManifest::Texture& texture : assetManifest_.textures()) {
        files.push_back(sourceAssets / texture.path);
    }
    watcher.setWatchedFiles(files);
    (void)watcher.poll();
    log::info(log::Category::Assets)
        << "Watching " << watcher.watchedCount()
        << " source files for edits made outside the game.";
}

void Application::observeEditorLevelSaves()
{
    const auto revision = tools_->levelEditor.sourceLevelSaveRevision();
    if (developerFilesWritable() && revision != editorSourceLevelSaveRevision_) {
        editorSourceLevelSaveRevision_ = revision;
        tools_->requestSolutionReconcile();
    }
}

void Application::observeEditorLevelPublications()
{
    observeEditorLevelSaves();
    const auto levelRevision = tools_->levelEditor.runtimePublicationRevision();
    const auto overworldRevision = tools_->overworldMapEditor.runtimePublicationRevision();
    if (levelRevision == editorLevelPublicationRevision_ &&
        overworldRevision == editorOverworldPublicationRevision_) {
        return;
    }
    editorLevelPublicationRevision_ = levelRevision;
    editorOverworldPublicationRevision_ = overworldRevision;
    if (activeCampaign_.levelsRoot == assetRoot_ / "levels") invalidateLevelCatalog();
}

void Application::invalidateLevelCatalog()
{
    // The active world still uses the old topology until a world load.
    levelCatalogStale_ = true;
    screenPreviewActive_ = false;
    screenPreviewLevel_.reset();
    screenPreviewTarget_.reset();
    gameplayGroundGeometryStore_.invalidate();
    previewGroundGeometryStore_.invalidate();
    renderer_.cancelQueuedAssetPrefetches();
}

void Application::serviceSourceWatcher()
{
    // Smoke and evidence runs must see exactly the staged content.
    if (!developerFilesWritable()) {
        return;
    }
    const std::uint64_t now = SDL_GetTicks();
    if (now - tools_->lastSourcePollTicks < 500) {
        return;
    }
    tools_->lastSourcePollTicks = now;
    if (!tools_->sourceWatcherConfigured) {
        tools_->sourceWatcherConfigured = true;
        configureSourceWatcher();
        // Levels may have changed while the game was closed.
        tools_->requestSolutionReconcile();
        return;
    }
    const std::filesystem::path sourceLevels = SOKOBAN_SOURCE_LEVEL_DIR;
    const std::filesystem::path sourceAssets = SOKOBAN_SOURCE_ASSET_DIR;
    std::vector<std::filesystem::path> changedLevels;
    for (const std::filesystem::path& changed : tools_->sourceWatcher.poll()) {
        try {
            const std::filesystem::path relativeToLevels =
                changed.lexically_relative(sourceLevels);
            if (!relativeToLevels.empty() &&
                *relativeToLevels.begin() != "..") {
                if (*relativeToLevels.begin() != "Deleted") {
                    changedLevels.push_back(changed);
                }
                continue;
            }
            if (changed == (sourceAssets / "manifest.json").lexically_normal()) {
                reloadSourceManifest(changed);
                continue;
            }
            if (changed ==
                (sourceAssets / "animation_catalog.json").lexically_normal()) {
                reloadSourceAnimationCatalog(changed);
                continue;
            }
            for (const AssetManifest::Texture& texture :
                 assetManifest_.textures()) {
                if ((sourceAssets / texture.path).lexically_normal() ==
                    changed) {
                    reloadSourceTexture(changed, texture.name, texture.path);
                    break;
                }
            }
        } catch (const std::exception& error) {
            log::error(log::Category::Assets)
                << "Could not reload " << changed.string() << ": "
                << error.what();
        }
    }
    if (!changedLevels.empty()) {
        try {
            reloadSourceLevels(changedLevels);
        } catch (const std::exception& error) {
            log::error(log::Category::Assets)
                << "Could not reload source levels: " << error.what();
        }
    }
}

void Application::reloadSourceLevels(
    const std::vector<std::filesystem::path>& sources)
{
    const std::filesystem::path sourceLevels = SOKOBAN_SOURCE_LEVEL_DIR;
    const std::filesystem::path runtimeLevels = assetRoot_ / "levels";
    const auto result = LevelProjectStore::publishRuntime(sourceLevels, runtimeLevels);
    if (!result.succeeded) {
        throw std::runtime_error(result.message);
    }
    if (activeCampaign_.levelsRoot == runtimeLevels) invalidateLevelCatalog();
    // A saved draft may now match a recording waiting in solutions/drafts/.
    tools_->requestSolutionReconcile();

    LevelEditor& editor = tools_->levelEditor;
    const std::filesystem::path openDocument = editor.loadedDocumentPath().empty()
        ? std::filesystem::path {}
        : std::filesystem::absolute(editor.loadedDocumentPath()).lexically_normal();
    const auto changedDocument = std::ranges::find(sources, openDocument);
    if (changedDocument != sources.end()) {
        if (editor.dirty()) {
            log::warning(log::Category::Editor)
                << changedDocument->filename().string()
                << " changed on disk; the editor keeps your unsaved draft.";
        } else if (std::filesystem::is_regular_file(*changedDocument) &&
            editor.reloadFromDisk()) {
            log::info(log::Category::Editor)
                << "Reloaded " << changedDocument->filename().string()
                << " in the editor after it changed on disk.";
        }
    }

    if (activeCampaign_.levelsRoot != runtimeLevels || !campaign_.gameLoaded() || campaign_.inOverworld() ||
        editor.editingDocument() || editor.playingDraft() || levelTransition_.active()) {
        return;
    }
    const auto currentScreen = screenPath(campaign_.currentLevel(), campaign_.currentScreen());
    const auto currentSource = sourceLevels / currentScreen.lexically_relative(runtimeLevels);
    if (std::ranges::find(sources, currentSource.lexically_normal()) == sources.end()) {
        return;
    }
    campaign_.writeCheckpoint(playerProfile_, gameplaySession_.snapshot());
    loadCurrentScreen();
    log::info(log::Category::Gameplay)
        << "Reloaded gameplay after its source levels changed.";
}

void Application::reloadSourceTexture(
    const std::filesystem::path& source,
    const std::string& textureName,
    const std::string& relativePath)
{
    const std::filesystem::path runtime = assetRoot_ / relativePath;
    mirrorIntoRuntime(source, runtime);
    // Prepared (BC7) copies of the old pixels would otherwise win on the
    // next load.
    invalidateCompressedTextureArtifactsForSource(assetRoot_, relativePath);
    (void)refreshContentPackageIndex(assetRoot_);
    const RenderTexture texture =
        assetManifest_.findTextureIdByName(textureName);
    // A texture that is not resident yet picks the file up when it loads.
    const bool updated = !texture.isNone() &&
        renderer_.updateTexture(texture, loadRgbaImage(runtime));
    log::info(log::Category::Assets)
        << "Reloaded texture " << textureName
        << (updated ? "" : " (loads on first use)");
}

void Application::reloadSourceManifest(const std::filesystem::path& source)
{
    AssetManifest updated = AssetManifest::loadFromFile(source);
    if (assetManifest_ == updated) {
        // An edit that needed a restart may have been reverted.
        if (!tools_->manifestReloadStatus.empty()) {
            tools_->manifestReloadStatus =
                "manifest.json matches the running game again.";
        }
        return;
    }
    if (!assetManifest_.adoptLiveFields(updated)) {
        tools_->manifestReloadStatus =
            "manifest.json changed in a way that needs a restart (a model, "
            "texture, animation, role or tile model). Tile scales and "
            "volumes apply live.";
        log::warning(log::Category::Assets) << tools_->manifestReloadStatus;
        return;
    }
    mirrorIntoRuntime(source, assetRoot_ / "manifest.json");
    (void)refreshContentPackageIndex(assetRoot_);
    presentationSettings_.applyTileScales(assetManifest_);
    gameplayGroundGeometryStore_.invalidate();
    previewGroundGeometryStore_.invalidate();
    // A scale decides whether a ground cell draws a native body, which the
    // overworld planner resolved with the old ones.
    overworldTransitionPlanner_.reset();
    upcomingAssetPrefetchPending_ = true;
    audioSystem_->applyManifestVolumes();
    tools_->manifestReloadStatus =
        "Applied manifest.json live (tile scales and volumes).";
    log::info(log::Category::Assets) << tools_->manifestReloadStatus;
}

void Application::reloadSourceAnimationCatalog(
    const std::filesystem::path& source)
{
    AnimationCatalogEditor& editor = tools_->animationCatalogEditor;
    if (editor.dirty()) {
        log::warning(log::Category::Assets)
            << "animation_catalog.json changed on disk; the Animation tab "
               "keeps your unsaved edits.";
        return;
    }
    if (!editor.reload(assetManifest_)) {
        log::warning(log::Category::Assets) << editor.status();
        return;
    }
    mirrorIntoRuntime(source, assetRoot_ / "animation_catalog.json");
    (void)refreshContentPackageIndex(assetRoot_);
    animationCatalog_ = editor.catalog();
    log::info(log::Category::Assets)
        << "Reloaded animation_catalog.json after it changed on disk.";
}

void Application::handleDraftPlaybackShortcuts(const InputRouter::Frame& input)
{
    if (levelTransition_.active()) {
        return;
    }
    if (input.toggleDraftPlaybackPressed &&
        tools_->levelEditor.playingDraft()) {
        tools_->stopDraftPlayback();
        return;
    }
    if (!tools_->levelEditor.editingDocument()) {
        return;
    }
    if (input.toggleDraftPlaybackPressed) {
        playEditorDraft(std::nullopt);
    } else if (input.playDraftFromCursorPressed) {
        // Off the board, the editor reports that the cursor must be on it.
        playEditorDraft(
            tools_->pickedCell.value_or(GridPosition3 { -1, -1, 0 }));
    }
}
#endif

#if SOKOBAN_ENABLE_DEBUG_UI
// Builds the editor-only frame from the open document, pending move,
// neighbouring overworld screens, and palette selector state.
RenderFrameData Application::buildEditorRenderFrame(
    const InputRouter::EditorInput& editorInput, float beltScrollOffset,
    FrameArena& arena)
{
    const auto& editorLevels = tools_->levelEditor.levelBrowserSnapshot();
    const std::optional<LevelEditor::MoveObject>& pendingMove =
        tools_->levelEditor.pendingMove();
    const std::optional<TileType> movedTile =
        pendingMove &&
            pendingMove->kind == LevelEditor::MoveObject::Kind::Tile
        ? std::optional<TileType> { pendingMove->tile }
        : std::nullopt;
    ArenaArray<RenderFrameBuilder::EditorInput::OverworldNeighbor>
        overworldNeighbors(arena, 8);
    const std::optional<OverworldScreenId> editedOverworldScreen =
        tools_->levelEditor.overworldScreenId();
    const OverworldMapEditor& topology = tools_->overworldMapEditor;
    const bool matchingTopologyRoot =
        tools_->levelEditor.showOverworldNeighbors() &&
        editedOverworldScreen && topology.loaded() &&
        tools_->matchingOverworldEditorRoot();
    if (tools_->levelEditor.showOverworldNeighbors() &&
        editedOverworldScreen && topology.loaded() &&
        matchingTopologyRoot) {
        const OverworldScreenSpec* active =
            topology.screen(*editedOverworldScreen);
        if (active) {
            for (const OverworldScreenSpec& candidate :
                 topology.layout().screens) {
                const int deltaX = candidate.slot.x - active->slot.x;
                const int deltaY = candidate.slot.y - active->slot.y;
                if ((deltaX == 0 && deltaY == 0) ||
                    std::abs(deltaX) > 1 || std::abs(deltaY) > 1) {
                    continue;
                }
                if (const Level::Definition* definition =
                        tools_->groundPaintingNeighborDefinition(candidate.id)) {
                    overworldNeighbors.push_back({
                        .screen = candidate.id,
                        .origin = {
                            deltaX * static_cast<int>(
                                topology.layout().screenWidth),
                            deltaY * static_cast<int>(
                                topology.layout().screenHeight),
                        },
                        .width = topology.layout().screenWidth,
                        .height = topology.layout().screenHeight,
                        .definition = definition,
                    });
                }
            }
        }
    }
    return RenderFrameBuilder::buildEditor({
        .manifest = assetManifest_,
        .editor = tools_->levelEditor,
        .settings = presentationSettings_,
        .ambientLife = true,
        .animations = &animationCatalog_,
        .showDebugView = tools_->levelEditorDebugUi.showDebugView(),
        .hoverCell = tools_->hoverCell,
        .hoverDecoration = tools_->hoverDecoration,
        .deleting =
            (editorInput.deleting &&
                tools_->levelEditor.tool() == LevelEditor::Tool::Tiles) ||
            (editorInput.moving && !pendingMove),
        .selectingMoveSource = editorInput.moving && !pendingMove,
        .editorPreviewTile = editorInput.moving
            ? movedTile
            : std::nullopt,
        .worldAnimationTimeSeconds =
            presentation_.worldAnimationTimeSeconds(),
        .animationTransitionTimeSeconds =
            presentation_.animationTransitionTimeSeconds(),
        .conveyorBeltScrollOffset = beltScrollOffset,
        .levelLocation =
            levelLocationFromScreenPath(tools_->levelEditor.loadedDocumentPath()),
        .overworldScreen = editedOverworldScreen,
        .overworldNeighbors = overworldNeighbors,
        .selectorState = [this, &editorLevels](LevelLocation target) {
            const auto level = std::ranges::find(
                editorLevels,
                target.level,
                &LevelEditor::LevelDirectory::index);
            const bool targetExists = level != editorLevels.end() &&
                std::ranges::find(
                    level->screens,
                    target.screen,
                    &LevelEditor::ScreenFile::index) != level->screens.end();
            return ScreenSelectorViewState {
                .status = targetExists
                    ? playerProfile_.selectorStatus(target)
                    : ScreenSelectorStatus::Unavailable,
                .lastScreenInLevel = targetExists &&
                    level->screens.back().index == target.screen,
            };
        },
        .groundGeometryCache = &editorGroundGeometryCache_,
        .lightingPreview = tools_->levelEditorDebugUi.lightingPreview(tools_->levelEditor),
        .moodLibrary = &maker_.moodLibrary(),
    }, arena);
}
#endif

// The two evidence point-light fixtures: one animated caster, or the stress
// grid. Only a capture run turns either on, and neither has anything to say
// about an ordinary frame, which is why they are out of buildRenderFrame().
void Application::appendEvidencePointLights(RenderFrameData& frame) const
{
    if (evidencePointLightEnabled_) {
        std::optional<std::size_t> animatedCaster;
        for (std::size_t tileIndex = 0;
             tileIndex < frame.tiles.size();
             ++tileIndex) {
            if (frame.tiles[tileIndex].animationInstanceId != 0) {
                animatedCaster = tileIndex;
                break;
            }
        }
        frame.lighting.pointLightCount = 1;
        frame.lighting.pointLights[0] = {
            .position = {
                static_cast<float>(frame.levelWidth) * 0.42f,
                static_cast<float>(frame.levelHeight) * 0.45f,
                2.25f,
            },
            .color = { 1.0f, 0.72f, 0.48f },
            .intensity = 7.0f,
            .range = 3.5f,
            .castsShadows = true,
            .shadowBias = 0.012f,
            .shadowOpacity = 0.85f,
            .emitterTileIndex = animatedCaster,
        };
    } else if (evidencePointLightStressEnabled_) {
        constexpr std::array<Vec3, RenderFrameData::pointLightCapacity>
            stressColors {
                Vec3 { 1.0f, 0.42f, 0.30f },
                Vec3 { 0.35f, 0.62f, 1.0f },
                Vec3 { 0.45f, 1.0f, 0.52f },
                Vec3 { 1.0f, 0.82f, 0.34f },
                Vec3 { 0.90f, 0.38f, 1.0f },
                Vec3 { 0.30f, 1.0f, 0.92f },
                Vec3 { 1.0f, 0.56f, 0.74f },
                Vec3 { 0.72f, 0.76f, 1.0f },
            };
        constexpr std::array<Vec2, RenderFrameData::pointLightCapacity>
            stressPositions {
                Vec2 { 0.18f, 0.18f }, Vec2 { 0.50f, 0.15f },
                Vec2 { 0.82f, 0.18f }, Vec2 { 0.85f, 0.50f },
                Vec2 { 0.82f, 0.82f }, Vec2 { 0.50f, 0.85f },
                Vec2 { 0.18f, 0.82f }, Vec2 { 0.15f, 0.50f },
            };
        const float width = static_cast<float>(frame.levelWidth);
        const float height = static_cast<float>(frame.levelHeight);
        const float range = std::max(width, height) * 1.35f;
        frame.lighting.pointLightCount =
            RenderFrameData::pointLightCapacity;
        for (std::size_t lightIndex = 0;
             lightIndex < RenderFrameData::pointLightCapacity;
             ++lightIndex) {
            frame.lighting.pointLights[lightIndex] = {
                .position = {
                    width * stressPositions[lightIndex].x,
                    height * stressPositions[lightIndex].y,
                    2.1f + 0.15f * static_cast<float>(lightIndex % 3),
                },
                .color = stressColors[lightIndex],
                .intensity = 3.5f,
                .range = range,
                .castsShadows = true,
                .shadowBias = 0.012f,
                .shadowOpacity = 0.72f,
            };
        }
    }
}

CameraAngles Application::gameplayCameraAngles() const
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (tools_->levelEditor.editingDocument()) {
        return tools_->levelEditor.cameraAngles().value_or(CameraAngles {});
    }
    const OverworldMap* draftOverworld = tools_->levelEditor.draftOverworldMap();
    const bool editorDraftPlaying = tools_->levelEditor.playingDraft();
#else
    constexpr const OverworldMap* draftOverworld = nullptr;
    constexpr bool editorDraftPlaying = false;
#endif
    const OverworldMap* overworld = draftOverworld
        ? draftOverworld
        : (!editorDraftPlaying && campaign_.inOverworld() && overworldMap_
              ? &*overworldMap_
              : nullptr);
    if (overworld) {
        const std::optional<OverworldScreenId> activeScreen = draftOverworld
            ? CampaignSession::sharedPlayerScreen(*overworld, gameplaySession_.state())
            : std::optional<OverworldScreenId> { campaign_.activeOverworldScreen() };
        if (activeScreen) {
            if (const OverworldScreenRuntime* screen = overworld->screen(*activeScreen)) {
                return screen->definition.cameraAngles.value_or(CameraAngles {});
            }
        }
    }
    return level_.cameraAngles().value_or(CameraAngles {});
}

RenderFrameData Application::buildGroundRimEvidenceFrame(FrameArena& arena) const
{
    RenderFrameData frame(arena);
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.levelWidth = 10;
    frame.levelHeight = 7;
    frame.cameraExtent = RenderFrameData::CameraExtent { 0, 0, 0, 10, 7, 1 };
    frame.cameraPitchDegrees = 40.0f;
    frame.cameraYawDegrees = -35.0f;
    frame.lighting = presentationSettings_.renderLighting();
    frame.gridOverlay = presentationSettings_.renderGridOverlay();
    frame.outputTransform = presentationSettings_.renderOutputTransform();
    frame.waterRendering = presentationSettings_.water;
    frame.waterGridBounds = { 0, 0, 10, 7 };
    frame.groundSplat = groundSplatTexturesForScreen(
        [this](std::string_view name) { return assetManifest_.findTextureIdByName(name); },
        std::nullopt);
    const auto append = [&](int x, int y) {
        auto tile = tileVisual(TileType::Ground, { x, y, 0 }, assetManifest_, presentationSettings_);
        constexpr std::array<std::string_view, 10> names {
            "GroundRock01", "GroundRock02", "GroundRock03", "GroundRock04", "GroundRock05",
            "GroundRock06", "GroundRock07", "GroundRock08", "GroundRock09", "GroundRock10",
        };
        if (auto model = assetManifest_.findModelIdByName(names[(x + y * 3) % 10])) {
            tile.model = *model;
            tile.groundRockVariant = static_cast<uint32_t>((x + y * 3) % 10);
        }
        frame.tiles.push_back(tile);
    };
    for (int y = 1; y <= 3; ++y) for (int x = 1; x <= 3; ++x) {
        if (x != 2 || y != 2) append(x, y);
    }
    for (int y = 1; y <= 2; ++y) for (int x = 6; x <= 7; ++x) append(x, y);
    for (int x = 5; x <= 8; ++x) append(x, 5);
    append(1, 5);
    frame.waterSurfaces.push_back({ .cell = { 0, 1, 0 }, .position = { 0, 1 },
        .size = { 1, 1 }, .color = { 0.2f, 0.4f, 0.7f, 1.0f }, .elevation = 0.85f });
    frame.lighting.pointLights[0] = { .position = { 4, 3, 4 },
        .color = { 1.0f, 0.82f, 0.65f }, .intensity = 5.0f, .range = 10.0f };
    frame.lighting.pointLightCount = 1;
    processGroundTileGeometry({ frame.tiles.data(), frame.tiles.size() }, assetManifest_, &arena);
    if (presentationSettings_.geometry.processGroundGeometry) {
        processGroundGeometry({ frame.tiles.data(), frame.tiles.size() }, assetManifest_,
            &arena, &gameplayGroundGeometryCache_);
        if (presentationSettings_.geometry.smoothGroundRim) {
            frame.requestedGroundRimWidth = presentationSettings_.geometry.groundRimWidth;
            frame.requestedGroundRimDepth = presentationSettings_.geometry.groundRimDepth;
            for (auto& tile : frame.tiles) if (tile.groundGeometryEligible) {
                tile.groundRimWidth = frame.requestedGroundRimWidth;
                tile.groundRimDepth = frame.requestedGroundRimDepth;
            }
        }
    }
    return frame;
}

RenderFrameData Application::buildMakerPlaytestFrame(FrameArena& arena)
{
    auto& playtest = *maker_.playtest();
    auto& board = playtest.activeBoard();
    const auto& level = board.level;
    const auto& session = board.session;
    const auto& presentation = board.presentation;
    const GameState projectedState = session.projectedState();
    const auto* world = !playtest.puzzle && playtest.overworld ? &*playtest.overworld : nullptr;
    std::optional<OverworldView> worldView;
    if (world && !presentation.players().empty()) {
        worldView = calculateOverworldView(*world, makerPlaytestScreen(*world, session.state()),
            session.state(), projectedState, presentation.players().front().motion.renderPosition, 0.0f, &arena);
    }
    std::function<bool(GridPosition3)> visibleCell;
    ArenaArray<RenderFrameBuilder::GameplayInput::GroundSplatRegion> splats(
        arena, worldView ? worldView->visibleScreens.size() : 0);
    if (worldView) {
        visibleCell = [world, &worldView](GridPosition3 cell) {
            const auto owner = world->screenAt(cell);
            return owner && std::ranges::find(worldView->visibleScreens, *owner) != worldView->visibleScreens.end();
        };
        for (const auto id : worldView->visibleScreens) {
            if (const auto* screen = world->screen(id)) {
                splats.push_back({
                    .screenId = id, .origin = screen->origin, .width = world->layout().screenWidth,
                    .height = world->layout().screenHeight, .definition = &screen->definition,
                });
            }
        }
    }
    const auto& activation = session.activationPreview(level);
    const auto& projectedActivation = session.activationPreview(level, true);
    RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = assetManifest_,
        .level = level,
        .state = session.state(),
        .activeHeroController = session.activeHeroController(),
        .moving = session.moving(),
        .projectedState = projectedState,
        .presentation = presentation,
        .settings = presentationSettings_,
        .ambientLife = true,
        .animations = &animationCatalog_,
        .conveyorBeltScrollOffset = presentation.conveyorBeltScrollOffset(
            session.stepDurationSeconds()),
        .overworldLighting = worldView ? worldView->lighting : std::nullopt,
        .cameraPitchDegrees = presentation.cameraPitchDegrees(),
        .cameraYawDegrees = presentation.cameraYawDegrees(),
        .cameraExtent = worldView ? std::optional { worldView->cameraExtent } : std::nullopt,
        .cameraOffset = worldView ? worldView->cameraOffset : Vec2 {},
        .visibleCell = std::move(visibleCell),
        .groundSplatRegions = splats,
        .useNumberedGroundMaps = false,
        .selectorInstanceState = [this, world](const Level::ScreenSelector& selector) -> std::optional<ScreenSelectorViewState> {
            if (!world) return std::nullopt;
            const auto* runtime = MakerLevelProgress::findSelector(world->selectors(), selector.id);
            return runtime ? ScreenSelectorViewState { .status = maker_.playtestSelectorStatus(*runtime) }
                           : ScreenSelectorViewState {};
        },
        .cachedActivationPreviews = true,
        .activationPreview = activation ? &*activation : nullptr,
        .projectedActivationPreview = session.moving() && projectedActivation
            ? &*projectedActivation : nullptr,
        .invalidMirrorBeams = session.invalidMirrorBeams(level),
        .projectedInvalidMirrorBeams = session.invalidMirrorBeams(level, true),
        .invalidMirrorEntities = session.invalidMirrorPreview(level).entities,
        .projectedInvalidMirrorEntities = session.invalidMirrorPreview(level, true).entities,
        .groundGeometryCache = &board.groundGeometry,
        .moodLibrary = &maker_.moodLibrary(),
    }, arena);
    presentFootfalls(frame, level, session, presentation, board.particles, arena);
    board.particles.appendRenderData(frame);
    board.turretFlames.appendRenderData(frame, turretParticleEffects_);
    board.beams.appendRenderData(frame, beamEffectTextures_);
    frameEffectMetrics_ = combineEffectMetrics(board.particles.metrics(), board.turretFlames.metrics());
    appendEffectLights(frame, presentationSettings_);
    return frame;
}

RenderFrameData Application::buildRenderFrame(const InputRouter::Frame& input)
{
    frameEffectMetrics_.reset();
    FrameArena& arena = beginRenderFrameArena();
    if (maker_.playing()) {
        return buildMakerPlaytestFrame(arena);
    }
    if (ui_.drawData().sceneViewport && maker_.hasSession()) {
        RenderFrameData frame = maker_.buildEditFrame(input, arena, {
            .animations = &animationCatalog_,
            .worldAnimationTimeSeconds = presentation_.worldAnimationTimeSeconds(),
            .animationTransitionTimeSeconds = presentation_.animationTransitionTimeSeconds(),
            .selectorState = [this](LevelLocation target) { return makerSelectorState(puzzleCatalog_, target); },
            .groundGeometryCache = &editorGroundGeometryCache_,
        });
        warmEditedModuleBodies(frame);
        return frame;
    }
    if (evidenceEffects_ == "rock-scratches") {
        if (!evidenceRockScratchFixture_) {
            evidenceRockScratchFixture_ =
                std::make_unique<RockScratchEvidenceFixture>(&animationCatalog_);
        }
        return evidenceRockScratchFixture_->build(assetManifest_, presentationSettings_,
            gameplayGroundGeometryCache_, arena);
    }
    if (evidenceGroundRimFixture_) {
        return buildGroundRimEvidenceFrame(arena);
    }
    const float beltScrollOffset =
        presentation_.conveyorBeltScrollOffset(
            gameplaySession_.stepDurationSeconds());
#if SOKOBAN_ENABLE_DEBUG_UI
    if (std::optional<RenderFrameData> preview =
            tools_->animationPreviewDebugUi.previewFrame(
                assetManifest_, presentationSettings_, &arena)) {
        RenderFrameData frame = std::move(*preview);
        tools_->applyDetachedCamera(frame);
        return frame;
    }
    if (tools_->levelEditor.editingDocument()) {
        RenderFrameData frame =
            buildEditorRenderFrame(input.editor, beltScrollOffset, arena);
        tools_->applyDetachedCamera(frame);
        warmEditedModuleBodies(frame);
        return frame;
    }
#endif

    if (!campaign_.gameLoaded()) {
        // Title-only: nothing to draw behind the fullscreen menu.
        return RenderFrameData {};
    }

    return buildGameplayFrame(arena, beltScrollOffset);
}

// The overworld around the screen being drawn, and the part of it in view.
struct Application::RenderedOverworld {
    // The editor draft's map while one is playing, the campaign's map in the
    // overworld, and null inside a puzzle.
    const OverworldMap* map = nullptr;
    // Whether `map` is the campaign's, which alone has fog and discovery.
    bool campaign = false;
    bool editorDraftPlaying = false;
    std::optional<OverworldView> view;
};

Application::RenderedOverworld Application::resolveRenderedOverworld(
    const GameState& projectedState, FrameArena& arena)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    const OverworldMap* draftOverworld =
        tools_->levelEditor.draftOverworldMap();
    const bool editorDraftPlaying = tools_->levelEditor.playingDraft();
#else
    constexpr const OverworldMap* draftOverworld = nullptr;
    constexpr bool editorDraftPlaying = false;
#endif
    // A regular editor draft does not change the campaign location. Do not
    // let an overworld underneath that draft contribute its camera,
    // visibility mask, or splat regions to the draft frame.
    const bool renderCampaignOverworld =
        !editorDraftPlaying &&
        campaign_.inOverworld() && overworldMap_;
    const OverworldMap* renderedOverworld = draftOverworld
        ? draftOverworld
        : (renderCampaignOverworld
              ? &*overworldMap_
              : nullptr);
    RenderedOverworld rendered {
        .map = renderedOverworld,
        .campaign = renderCampaignOverworld,
        .editorDraftPlaying = editorDraftPlaying,
    };
    std::optional<OverworldScreenId> renderedActiveScreen;
    if (renderedOverworld && !presentation_.players().empty()) {
        renderedActiveScreen = draftOverworld
            ? CampaignSession::sharedPlayerScreen(
                  *renderedOverworld, gameplaySession_.state())
            : std::optional<OverworldScreenId> {
                  campaign_.activeOverworldScreen() };
    }
    if (renderedOverworld && renderedActiveScreen &&
        !presentation_.players().empty()) {
        rendered.view = calculateOverworldView(
            *renderedOverworld,
            *renderedActiveScreen,
            gameplaySession_.state(),
            projectedState,
            presentation_.players().front().motion.renderPosition,
            overworldOverviewProgress_, &arena);
    }
    return rendered;
}

RenderFrameData Application::buildGameplayFrame(FrameArena& arena, float beltScrollOffset)
{
    // Held by reference for the duration of the call, so it has to outlive it.
    const GameState& projectedState = gameplaySession_.projectedStateView();
    const RenderedOverworld overworld = resolveRenderedOverworld(projectedState, arena);
    const std::optional<OverworldView>& overworldView = overworld.view;
    std::function<bool(GridPosition3)> visibleOverworldCell;
    ArenaArray<RenderFrameBuilder::GameplayInput::GroundSplatRegion>
        groundSplatRegions(arena, overworldView ? overworldView->visibleScreens.size() : 0);
    if (overworldView && overworld.map) {
        visibleOverworldCell = [
            renderedOverworld = overworld.map,
            &overworldView
        ](GridPosition3 cell) {
            const std::optional<OverworldScreenId> owner =
                renderedOverworld->screenAt(cell);
            const auto& visibleScreens = overworldView->visibleScreens;
            return owner && std::ranges::find(visibleScreens, *owner) !=
                visibleScreens.end();
        };
        for (OverworldScreenId screenId : overworldView->visibleScreens) {
            const OverworldScreenRuntime* screen =
                overworld.map->screen(screenId);
            if (screen == nullptr) {
                continue;
            }
            groundSplatRegions.push_back({
                .screenId = screenId,
                .origin = screen->origin,
                .width = overworld.map->layout().screenWidth,
                .height = overworld.map->layout().screenHeight,
                .definition = &screen->definition,
            });
        }
    }
    const auto& activationPreview = gameplaySession_.activationPreview(level_);
    const auto& projectedActivationPreview = gameplaySession_.activationPreview(level_, true);
    RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = assetManifest_,
        .level = level_,
        .state = gameplaySession_.state(),
        .activeHeroController = gameplaySession_.activeHeroController(),
        .moving = gameplaySession_.moving(),
        .projectedState = projectedState,
        .presentation = presentation_,
        .settings = presentationSettings_,
        .ambientLife = true,
        .animations = &animationCatalog_,
        .conveyorBeltScrollOffset = beltScrollOffset,
        .overworldLighting = overworldView ? overworldView->lighting : std::nullopt,
        .cameraPitchDegrees = presentation_.cameraPitchDegrees(),
        .cameraYawDegrees = presentation_.cameraYawDegrees(),
        .cameraExtent = overworldView
            ? std::optional<RenderFrameData::CameraExtent> {
                  overworldView->cameraExtent }
            : std::nullopt,
        .cameraExtentTransitionTarget = overworldView
            ? std::optional<RenderFrameData::CameraExtent> {
                  overworldView->overviewCameraExtent }
            : std::nullopt,
        .cameraExtentTransitionProgress = overworldView
            ? overworldView->overviewProgress
            : 0.0f,
        .cameraOffset = overworldView
            ? overworldView->cameraOffset
            : Vec2 {},
        .visibleCell = std::move(visibleOverworldCell),
        .groundSplatRegions = groundSplatRegions,
        // Draft play does not move the campaign. Select the map belonging to
        // the edited puzzle even when the campaign is in the overworld or on
        // another screen, matching the editor preview above.
#if SOKOBAN_ENABLE_DEBUG_UI
        .levelLocation = overworld.editorDraftPlaying
            ? levelLocationFromScreenPath(
                  tools_->levelEditor.loadedDocumentPath())
            : campaign_.inOverworld()
                ? std::nullopt
                : std::optional<LevelLocation> { campaign_.location() },
#else
        .levelLocation = campaign_.inOverworld()
            ? std::nullopt
            : std::optional<LevelLocation> { campaign_.location() },
#endif
        .useNumberedGroundMaps = overworld.editorDraftPlaying || campaignLibrary_.usesShippedLevels(activeCampaign_),
        .selectorState = [this](LevelLocation target) {
            return campaign_.selectorViewState(playerProfile_, target);
        },
        .selectorInstanceState = [this, &overworld](const Level::ScreenSelector& flag) -> std::optional<ScreenSelectorViewState> {
            if (!overworld.map || !overworld.map->layout().authoredSelectorOrder || !flag.target) return std::nullopt;
            return campaign_.selectorViewState(playerProfile_, *flag.target, flag.id);
        },
        .cachedActivationPreviews = true,
        .activationPreview = activationPreview ? &*activationPreview : nullptr,
        .projectedActivationPreview = gameplaySession_.moving() && projectedActivationPreview
            ? &*projectedActivationPreview : nullptr,
        .invalidMirrorBeams = gameplaySession_.invalidMirrorBeams(level_),
        .projectedInvalidMirrorBeams = gameplaySession_.invalidMirrorBeams(level_, true),
        .invalidMirrorEntities = gameplaySession_.invalidMirrorPreview(level_).entities,
        .projectedInvalidMirrorEntities = gameplaySession_.invalidMirrorPreview(level_, true).entities,
        .groundGeometryCache = &gameplayGroundGeometryCache_,
        .moodLibrary = &maker_.moodLibrary(),
    }, arena);
    finishGameplayFrame(frame, overworld);
    return frame;
}

// What a gameplay frame carries beyond the board: processed ground, fog,
// particles, the level transition and the evidence fixtures.
void Application::finishGameplayFrame(RenderFrameData& frame, const RenderedOverworld& overworld)
{
    frame.groundChunksRequested = !overworld.editorDraftPlaying && presentationSettings_.geometry.groundChunks &&
        presentationSettings_.geometry.processGroundGeometry && presentationSettings_.geometry.smoothGroundRim;
    frame.groundChunkMeshoptimizer = presentationSettings_.geometry.groundChunkMeshoptimizer;
    if (!overworld.editorDraftPlaying && !gameplayGroundGeometrySource_.empty() &&
        presentationSettings_.geometry.smoothGroundRim &&
        presentationSettings_.geometry.processGroundGeometry) {
        frame.processedGroundArtifact = gameplayGroundGeometryStore_.get(
            gameplayGroundGeometrySource_, level_, assetManifest_,
            gameplayGroundGeometryCache_.rebuildCount(), assetRoot_);
    }
    if (overworld.campaign && overworld.view && overworld.map) {
        appendOverworldFogVolumes(
            frame.overworldFogVolumes,
            *overworld.map,
            overworld.view->visibleScreens,
            playerProfile_.overworldDiscovery.screens,
            overworldFogReveal_);
    }
    presentFootfalls(frame, level_, gameplaySession_, presentation_, particleSystem_,
        renderFrameArenas_[renderFrameArenaIndex_]);
    particleSystem_.appendRenderData(frame);
    turretFlames_.appendRenderData(frame, turretParticleEffects_);
    beams_.appendRenderData(frame, beamEffectTextures_);
    if (evidenceEffects_.empty()) {
        frameEffectMetrics_ = combineEffectMetrics(particleSystem_.metrics(), turretFlames_.metrics());
    }
    // Once everything that glows is in the frame, the flames last.
    appendEffectLights(frame, presentationSettings_);
    frame.levelTransitionAmount = levelTransition_.amount();
    if (evidenceWaterEnabled_) {
        appendEvidenceWaterFixture(frame);
    }
    appendEvidencePointLights(frame);
    appendEvidenceEffects(frame);
    if (evidenceWaterDisabled_) {
        frame.waterSurfaces.clear();
    }
    if (evidenceWaterReflectionsDisabled_) {
        frame.waterRendering.reflectionStrength = 0.0f;
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    tools_->applyDetachedCamera(frame);
#endif
}

} // namespace sokoban
