#pragma once

#include "engine/AnimationCatalog.hpp"
#include "engine/SaveSlotManager.hpp"
#include "engine/ShellFlow.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/AudioSystem.hpp"
#include "engine/BeamEffects.hpp"
#include "engine/ActionFeedbackEffects.hpp"
#include "engine/EffectMetrics.hpp"
#include "engine/Footfalls.hpp"
#include "engine/MirrorParticleEffect.hpp"
#include "engine/ParticleSystem.hpp"
#include "engine/TurretParticleEffect.hpp"
#include "engine/OverworldView.hpp"
#include "engine/CampaignSession.hpp"
#include "engine/CampaignLibrary.hpp"
#include "engine/CampaignContent.hpp"
#include "engine/DetachedCamera.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/GameplayRoute.hpp"
#include "engine/SolutionRoute.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/GroundGeometry.hpp"
#include "engine/BoardGroundGeometry.hpp"
#include "engine/InputRouter.hpp"
#include "engine/LaunchOptions.hpp"
#include "engine/Localization.hpp"
#include "engine/Input.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/Puzzle.hpp"
#include "engine/MakerController.hpp"
#include "engine/WorldTransition.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/Math.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/PerformanceSessionRecorder.hpp"
#include "engine/PlayedBoard.hpp"
#include "engine/PlayerProfile.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/SettingsCoordinator.hpp"
#include "engine/GraphicsPresets.hpp"
#include "engine/Stopwatch.hpp"
#include "engine/Time.hpp"
#include "engine/Window.hpp"
#include "engine/render/VulkanRenderer.hpp"
#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/InputPrompts.hpp"
#include "engine/ui/OptionsMenu.hpp"
#include "engine/ui/SdlTextInput.hpp"
#include "engine/ui/TitleScreen.hpp"
#include "engine/ui/LecternDialog.hpp"
#include "engine/ui/UiSound.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <iosfwd>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef SOKOBAN_ENABLE_DEBUG_UI
// Deliberately fatal rather than defaulting to 0. This flag decides whether
// Application and DebugUi declare some of their members, so a translation unit
// that quietly assumed a value would disagree with the rest of the program
// about those class layouts - and link anyway. CMake defines it PUBLIC on
// sokoban_core, so anything linking a Sokoban library already has it.
#error "SOKOBAN_ENABLE_DEBUG_UI must be defined by the build (see CMakeLists.txt)"
#endif

namespace sokoban {

class RockScratchEvidenceFixture;

// Non-default process configuration for automated smoke/evidence runs and
// deterministic renderer validation. Ordinary play uses the defaults.
// The switches shared with the command line are declared once, in
// LaunchOptions. The location and editor requests are honoured only by
// builds with developer tools.
struct ApplicationOptions : LaunchOptions {
    // Automated smoke runs have no operator who can dismiss an OS dialog.
    // Errors still reach the log and process exit code.
    bool showFailureDialogs = true;
    // Roots saves, settings and the pipeline cache here instead of the user's
    // preference path. Empty keeps the normal location.
    std::filesystem::path saveDirectoryOverride;
    // Optional smoke-run artifact destination. See CommandLineOptions: this
    // is deliberately explicit so ordinary play never performs readback.
    std::filesystem::path evidenceOutputDirectory;
    // Puzzle document to open in the editor; see CommandLineOptions.
    std::filesystem::path editDocument;
    std::vector<std::string> launchArguments;
    std::shared_ptr<const GameplayRoute> routeReplay;
    std::optional<UserSettings> solutionRouteSettings;

    // Somebody plays. A run that measures, compares or checks has to draw what
    // it was told to, as often as it was told to.
    [[nodiscard]] bool ordinaryPlay() const
    {
        return smokeFrames == 0 && evidenceOutputDirectory.empty() && performanceSessionDirectory.empty() &&
            recordRoute.empty() && replayRoute.empty() && solutionRoute.empty() && boardFile.empty() &&
            !checkSolutions;
    }
};

struct ApplicationTimingEventWatchState {
    SimulationTiming* simulation = nullptr;
    FramePacer* framePacer = nullptr;
};

struct ApplicationStartupCancelled {};

// The manifest a startup worker parsed, with the digest that names its text
// to whatever is kept between launches for exactly this manifest.
struct StartupManifest {
    AssetManifest manifest;
    uint64_t textDigest = 0;
};

// The small files a launch reads before it can build its renderer and UI.
// A worker loads them between the manifest and texture discovery; see the
// startup futures in Application.
struct StartupAssets {
    AnimationCatalog animations;
    FontAtlas font;
    std::vector<LanguageCatalog> languages;
};

class DemoMode;

#if SOKOBAN_ENABLE_DEBUG_UI
class ApplicationTools;
namespace solution { struct SolveToStore; }
#endif

// MakerHost is implemented privately: the Maker reaches the renderer, the
// window and the shell only through that interface.
class Application : private MakerHost {
public:
    explicit Application(ApplicationOptions options = {});
    ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    [[nodiscard]] bool run();
    [[nodiscard]] const std::filesystem::path& requestedSolutionRoute() const { return requestedSolutionRoute_; }
    [[nodiscard]] UserSettings routeLaunchSettings() const { return settingsCoordinator_.userSettings(); }
#if SOKOBAN_ENABLE_DEBUG_UI
    // Renders each tile type through the normal frame path and writes the
    // captured result to the source and staged asset trees. Returns false if
    // any tile failed. Blocking; the process is expected to exit afterwards.
    [[nodiscard]] bool bakeTileThumbnails();
#endif

private:
    // The definitions are split by topic over Application*.cpp, in the order
    // the groups below are in.

    // --- Application.cpp: the main loop and the played board's update.
    struct LoopFrame;
    [[nodiscard]] bool renderLoopFrame(LoopFrame& frame);
    [[nodiscard]] bool routeLoopInput(LoopFrame& frame);
    void pumpEvents();
    [[nodiscard]] bool confirmingQuit() const;
    [[nodiscard]] SessionFrame describeSessionFrame(const LoopFrame& frame) const;
    void reportStartup(const LoopFrame& frame);
    [[nodiscard]] bool playingEditorDraft() const;
    [[nodiscard]] bool editingDocument() const;
    [[nodiscard]] bool detachedCameraActive() const;
    void update(float dt, const InputRouter::Frame& input);
    void updateGameplayCamera(float dt, const InputRouter::Frame& input);
    [[nodiscard]] bool updateInsteadOfGameplay(float dt, const InputRouter::Frame& input);
    void updateGameplay(float dt, const InputRouter::Frame& input);
#if SOKOBAN_ENABLE_DEBUG_UI
    void captureSolve(const GameplayLoop::UpdateResult& result);
#endif
    void followPlayerAcrossScreens();
    void presentGameplayEffects(PlayedBoard& board, const GameplayLoop::UpdateResult& result,
        const GameplayLoop::InputFrame& input, float dt);
    void playGameplaySounds(std::span<const GameplaySoundEvent> events);
    void playUiSounds(std::span<const UiSoundQueue::Sounds> queues);
    void updateGameplayAudio(float dt, const PlayedBoard& board);
    // Foot contacts drive sound and optional dust from the same rendered pose.
    void presentFootfalls(const RenderFrameData& frame, PlayedBoard& board, FrameArena& arena);

    // --- ApplicationStartup.cpp
    void loadFirstCampaign();
    void applyDiagnosticOptions();
    void chooseGraphics();
    void tuneGraphics();
    [[nodiscard]] bool resting() const;
    void restBetweenFrames();
    void startHeroSkeletons();
    void pollHeroSkeletons();
    void launch();
    void openFirstWorld();
    // Runs the launch shortcuts, or resumes the saved game, before the first
    // frame. Skipped by smoke and evidence runs.
    void applyLaunchRequest();

    // --- ApplicationFrames.cpp
    // The ground a content build processed for a board, and which of its files
    // that is: none for a board no build has seen.
    struct BuiltGround {
        RuntimeGroundGeometryStore store;
        std::filesystem::path source;

        void open(std::filesystem::path file)
        {
            store.invalidate();
            source = std::move(file);
        }
    };
    // The map under the board being played, when there is one.
    struct PlayedOverworld {
        const OverworldMap* map = nullptr;
        // The campaign's own map, rather than one being edited.
        bool campaign = false;
        std::optional<OverworldScreenId> screen;
    };
    // Advances to the arena the previous prepared frame does not reference,
    // clears it, and returns it. The only place a render-frame arena is reset.
    [[nodiscard]] FrameArena& beginRenderFrameArena();
    // Picks the frame for whatever is on screen: a Maker playtest or edit
    // frame, an evidence fixture, a developer tool, or gameplay.
    [[nodiscard]] RenderFrameData buildRenderFrame(const InputRouter::Frame& input, FrameArena& arena);
    // Keeps every body of the ground and cliff variants an edited frame
    // draws loaded; see the definition.
    void warmEditedModuleBodies(const RenderFrameData& frame);
    [[nodiscard]] RenderFrameBuilder::GameplayInput playedBoardInput(PlayedBoard& board) const;
    void attachBuiltGround(RenderFrameData& frame, const PlayedBoard& board, BuiltGround& ground);
    void addBoardEffects(RenderFrameData& frame, PlayedBoard& board, FrameArena& arena);
    [[nodiscard]] PlayedOverworld playedOverworld() const;
    [[nodiscard]] CameraAngles gameplayCameraAngles() const;
    [[nodiscard]] RenderFrameData buildGameplayFrame(FrameArena& arena);
    [[nodiscard]] RenderFrameData buildMakerPlaytestFrame(FrameArena& arena);
    [[nodiscard]] std::optional<RenderFrameData> buildPuzzlePreviewRenderFrame(FrameArena& arena);
#if SOKOBAN_ENABLE_DEBUG_UI
    [[nodiscard]] RenderFrameData buildEditorRenderFrame(
        const InputRouter::EditorInput& editorInput, FrameArena& arena);
#endif

    // --- ApplicationUi.cpp
    [[nodiscard]] bool titleCampaignRenameOpen() const;
    [[nodiscard]] bool handleNativeTextInputEvent(const SDL_Event& event);
    [[nodiscard]] BindingDeviceClass activeBindingDevice() const;
    [[nodiscard]] const VulkanRenderer::PreparedFrame* shownFrame() const;
    // One UI frame; returns whether the developer workspace is visible, which
    // the renderer needs too.
    // UI motion uses wall-clock seconds independently of gameplay speed.
    [[nodiscard]] bool drawUiFrame(const InputRouter::Frame& input, float dt);
#if SOKOBAN_ENABLE_DEBUG_UI
    [[nodiscard]] bool drawDeveloperWorkspace();
#endif
    void drawGameplayOverlays(Vec2 viewport);
    void drawOptionsMenu(const InputRouter::Frame& input, Vec2 viewport, std::optional<Vec2> wheelPosition);
    void drawSelectorPrompt();
    void drawAssetLoadingOverlay(Vec2 viewport);
    [[nodiscard]] ShellFacts shellFacts() const;
    void handleShellEvent(const ShellEvent& event);
    void executeShellCommand(const ShellCommand& command);
    [[nodiscard]] bool shellMenuOpen() const;
    void handleBackAction();
    [[nodiscard]] InputRouter::RoutingContext inputRoutingContext() const;
    void persistSettings(bool immediate);
    void applySettingsEffects(const SettingsEffects& effects);
    // Makes the shipped languages selectable, and the pseudo-language too
    // in a developer build.
    void installLanguages(std::vector<LanguageCatalog> languages);
    // Selects the saved language, or the system's when none is saved.
    void applyLanguage(std::string_view saved);

    // --- ApplicationCampaign.cpp
    void loadCurrentWorld(bool previewEmptySlot = false);
    [[nodiscard]] bool applyPuzzle(
        Puzzle puzzle,
        const GameplaySession::Snapshot* snapshot = nullptr,
        std::optional<PuzzleId> location = std::nullopt,
        bool composedOverworld = false);
    void advanceScreen();
    void handlePuzzleCompleted(const CampaignSession::PuzzleCompleted& completed,
        bool campaignWasComplete);
    void beginWorldTransition(std::function<void()> midpointAction,
        std::optional<GameplaySound> sound = std::nullopt);
    void updateWorldTransition(float dt);
    [[nodiscard]] const Puzzle::PuzzleSelector* currentOverworldSelector() const;
    [[nodiscard]] const Puzzle::PuzzleSelector* enterableSelector() const;
    [[nodiscard]] bool tryEnterSelector();
    [[nodiscard]] bool updatePuzzlePreview(float dt);
    void clearPuzzlePreview();
    void clearWorldView();
    void ensureMenuWorld();
    void openTitleScreen();
    void refreshCampaignList();
    void rememberActiveCampaign(std::string_view id) const;
    void selectCampaign(std::string_view id);
    void activateCampaign(CampaignInfo incoming, const std::function<void()>& commit);
    void installActiveCampaign(CampaignInfo incoming, CampaignContent content);
    void renameCampaign(std::string_view id, std::string_view name) override;
    void removeCampaign(std::string_view id) override;
    void refreshSaveSlots();
    [[nodiscard]] bool switchSaveSlot(int slot);
    void deleteSaveSlot(int slot);
#if SOKOBAN_ENABLE_DEBUG_UI
    void wipeSaves();
#endif
    void startNewGame();
    void checkpointCurrentWorld(bool immediateSave);
    void persistProfile(bool immediate);
    [[nodiscard]] std::optional<PuzzleId> currentSoundtrack() const;
    [[nodiscard]] std::filesystem::path puzzlePath(PuzzleId id) const;
    [[nodiscard]] std::filesystem::path overworldPath() const;
    [[nodiscard]] std::filesystem::path overworldRoot() const;
    [[nodiscard]] const Puzzle& catalogOverworldBoard() const;
    // A staged catalog is reused across transitions. Developer publications
    // invalidate it, and the next world load adopts it at a safe boundary.
    void refreshPuzzleCatalogIfNeeded();
    void buildPuzzleCatalog();
    void installCampaignContent(CampaignContent content);
    void restoreProfileLocation();
    // Plans what to load ahead of need: a title screen's world, the screens
    // an overworld crossing brings into view, then the puzzles in reach.
    void restartAssetPrefetch();
    void serviceUpcomingAssetPrefetch();
    void prefetchOverworldAssets();
    void prefetchUpcomingPuzzleAssets();

    // --- ApplicationDemo.cpp
    // Makes this a demo, if the package is one.
    void startDemo();
    void openDemoScreen();
    void playDemoLevel(int level);
    void finishDemoLevel(int moves);
    void drawDemoScreen(const InputRouter::Frame& input, Vec2 viewport, std::optional<Vec2> wheelPosition);
    [[nodiscard]] bool demoScreenOpen() const;
    // Whether the field for the player's opinion is on screen.
    [[nodiscard]] bool demoTextAvailable() const;

    // --- ApplicationMakerHost.cpp, and the text input of ApplicationUi.cpp:
    // MakerHost.
    [[nodiscard]] std::optional<MakerSceneCamera> sceneCamera() override;
    [[nodiscard]] std::optional<GridPosition3> pickCell(Vec2 position, UiRect scene) override;
    [[nodiscard]] std::optional<Vec3> pickGroundPoint(Vec2 position, UiRect scene) override;
    [[nodiscard]] std::optional<std::size_t> pickMeshDecoration(Vec2 position, UiRect scene) override;
    [[nodiscard]] std::optional<ImageData> loadGroundMask(std::string_view name) override;
    [[nodiscard]] std::optional<GridPosition3> pickPortalCell(Vec2 position, UiRect scene) override;
    [[nodiscard]] std::optional<GridPosition3> pickCellOnPlane(Vec2 position, UiRect scene, int layer) override;
    [[nodiscard]] std::optional<Vec2> projectToScene(Vec3 worldPoint, UiRect scene) override;
    [[nodiscard]] std::optional<UiRect> primaryPlayerBounds() override;
    void drawHeroPrompts(const Puzzle& puzzle, const GameplaySession& session,
        UiRect scene, Vec2 viewport) override;
    [[nodiscard]] bool boardAssetsLoading() override;
    [[nodiscard]] RenderTexture tileThumbnail(TileType tile) override;
    [[nodiscard]] RenderTexture rockThumbnail(GroundBodySet rock) override;
    [[nodiscard]] std::filesystem::path sourceCampaignPublishRoot() const override;
#if SOKOBAN_ENABLE_DEBUG_UI
    void publishSourceCampaign(const CampaignLibrary& library, const CampaignInfo& campaign,
        const std::filesystem::path& root) override;
#endif
    [[nodiscard]] bool recordsSolutions() const override;
    void savePlaytestSolution(solution::SolveToStore solve) override;
    [[nodiscard]] std::vector<solution::Solution> recordedSolutions(
        const Puzzle::Definition& definition, std::string_view name) override;
    [[nodiscard]] std::vector<std::filesystem::path> unregisteredDecorationMeshes() override;
    [[nodiscard]] std::optional<std::string> registerDecorationMesh(const std::filesystem::path& path) override;
    [[nodiscard]] SDL_Window* window() override;
    [[nodiscard]] Vec2 windowSize() override;
    [[nodiscard]] Vec2 windowPixelSize() override;
    [[nodiscard]] float displayScale() override;
    [[nodiscard]] bool optionsOpen() override;
    void saveMakerUiScale(int percent) override;
    void requestBack() override;
    [[nodiscard]] bool textInputFocused() const override;
    void blurTextInput() override;
    void refreshTextInput() override;
    void configurePlaytest(GameplaySession& session, GameplayPresentation& presentation) override;
    [[nodiscard]] const AnimationCatalog* animations() const override { return &animationCatalog_; }
    void ensurePuzzleAssets(const Puzzle& puzzle) override;
    void setAtmosphere(const Puzzle& puzzle) override;
    void restoreAtmosphere() override;
    void drawLectern(LecternDialog& dialog, const Puzzle& puzzle, GridPosition3 cell, Vec2 viewport) override;
    void updateMakerPlaytest(float wallSeconds, const InputRouter::Frame& input);

#if SOKOBAN_ENABLE_DEBUG_UI
    // --- ApplicationAuthoring.cpp
    void initializeDeveloperTools();
    void addDeveloperTabs();
    void saveDevSession() const;
    [[nodiscard]] std::filesystem::path devSessionPath() const;
    void openLaunchDocument();
    void serviceDeveloperTools(std::uint64_t renderedFrames);
    void resumeCampaign();
    // Puzzle editor draft playback: the Play Draft button, F5 and Shift+F5.
    void startEditorDraft(Puzzle puzzle, bool fromAuthoredStart);
    void playEditorDraft(std::optional<GridPosition3> heroStart);
    void handleDraftPlaybackShortcuts(const InputRouter::Frame& input);
    // Reloads source puzzles, textures, the manifest and the animation
    // catalog edited outside the game (DI-10). Called between frames.
    void serviceSourceWatcher();
    void observeEditorPuzzleSaves();
    void observeEditorPuzzlePublications();
    void invalidatePuzzleCatalog();
    // False for smoke and evidence runs, which must not write into the
    // source tree (source reloads, recorded solutions).
    [[nodiscard]] bool developerFilesWritable() const
    {
        return options_.smokeFrames == 0 && options_.evidenceOutputDirectory.empty() && !gameplayRouteMode();
    }
    void configureSourceWatcher();
    void reloadSourcePuzzles(const std::vector<std::filesystem::path>& sources);
    void reloadSourceTexture(
        const std::filesystem::path& source,
        const std::string& textureName,
        const std::string& relativePath);
    void reloadSourceManifest(const std::filesystem::path& source);
    void reloadSourceAnimationCatalog(const std::filesystem::path& source);
#endif

    // --- ApplicationRoute.cpp and ApplicationSolutionRoute.cpp
    [[nodiscard]] bool gameplayRouteMode() const {
        return !options_.recordRoute.empty() || routePlaybackMode();
    }
    [[nodiscard]] bool routePlaybackMode() const {
        return static_cast<bool>(options_.routeReplay) || !options_.solutionRoute.empty();
    }
    void initializeGameplayRoute();
    void loadWorldForRoute(uint32_t randomSeed);
    void prepareGameplayRouteInput(InputRouter::Frame& input, float& wallSeconds);
    void finishGameplayRouteFrame(const InputRouter::Frame& input, float wallSeconds);
    void recordRouteResult(const std::string& result);
    void finishGameplayRoute(bool complete = true) noexcept;
    void failGameplayRoute(std::string reason, bool aborted = false);
    [[nodiscard]] std::string gameplayRouteStateFingerprint() const;
    void initializeSolutionRoute();
    void startSolutionRouteSegment();
    void prepareSolutionRouteInput(InputRouter::Frame& input, float& seconds);
    void finishSolutionRouteFrame();
    void finishSolutionRouteSegment();
    void finishSolutionRoute(bool complete);
    // Whether the frame being made is drawn. Some runs only need its step.
    [[nodiscard]] bool drawsThisFrame() const;
    [[nodiscard]] bool drawsSolutionRouteFrame() const;
    // Whether all that the last drawn frame asked for can be seen.
    [[nodiscard]] bool visibleAssetsLoaded() const;

    // --- ApplicationPerformance.cpp
    void servicePerformanceSession(uint64_t nextFrameId);
    void stopPerformanceSession(bool complete = true) noexcept;
    void collectPerformanceGpuFrames();
    void recordPerformanceFrame(SessionFrame frame);
    // How far into the recorded session a moment is.
    [[nodiscard]] double performanceSessionSeconds(
        std::chrono::steady_clock::time_point at = std::chrono::steady_clock::now()) const;
#if SOKOBAN_ENABLE_DEBUG_UI
    void drawPerformanceSessionControls();
#endif

    // --- ApplicationEvidence.cpp
    [[nodiscard]] RenderFrameData buildEvidenceBoard(FrameArena& arena);
    void appendEvidenceFixtures(RenderFrameData& frame);
    void appendEvidenceEffects(RenderFrameData& frame);
    [[nodiscard]] std::string evidenceSuffix() const;
    void captureEvidenceScene();
    void finishEvidenceCapture();
    void writeEvidenceReport(std::ostream& report) const;
    // A run that takes pictures of one board (ApplicationBoardPictures.cpp).
    void openPicturedBoard();
    // Presses the next key, if it is time for it. Returns the seconds to pass.
    [[nodiscard]] float advanceBoardPictures(GameplayLoop::InputFrame& input);
    [[nodiscard]] bool boardPictureDue() const;
    [[nodiscard]] bool drawsBoardPictureFrame() const;
    void takeBoardPictureIfDue();
    // The end of a smoke run, if this frame is the one that ends it.
    void finishSmokeRunIfDue(std::uint64_t renderedFrames);

    // First member so the first-frame metric includes every other member's
    // construction, including the platform window and renderer.
    std::chrono::steady_clock::time_point startupStarted_ =
        std::chrono::steady_clock::now();
    // What this process was asked to do. Nothing changes it after launch.
    const ApplicationOptions options_;
    // Owns slot stores, the shared settings store, the marker, and every
    // other disk decision; Application owns the live profile and the
    // gameplay consequences.
    std::filesystem::path saveDirectory_;
    CampaignLibrary campaignLibrary_;
    CampaignInfo activeCampaign_;
    SaveSlotManager saveSlots_;
    PlayerProfile playerProfile_;
    // Package validation, the manifest parse, the small startup files and
    // texture discovery only read files, so they run on workers, one after
    // another, while SDL starts and the window and device are created.
    // Declared before the window so they start first; each is joined where
    // its result is needed. The later ones read the worker's own manifest,
    // which assetManifest_ is copied from, so they never observe the member
    // being constructed.
    //
    // The small files go before texture discovery because discovery takes
    // every task worker for about half a second of a Debug launch, and
    // whatever parses beside it takes many times as long as it does alone.
    std::shared_future<std::filesystem::path> contentRootStartup_;
    std::shared_future<std::shared_ptr<const StartupManifest>> manifestStartup_;
    std::shared_future<std::shared_ptr<StartupAssets>> startupAssetsStartup_;
    std::future<RuntimeTextureCatalog> textureCatalogStartup_;
    // Begun from inside window_'s construction, as soon as video is up, and
    // handed to renderer_. Declared before the window so that it exists by
    // then; the task makes no SDL call, so it does not matter that an
    // abandoned launch joins it after the window has shut SDL down.
    std::future<std::unique_ptr<VulkanInstance>> vulkanInstanceStartup_;
    Window window_;
    // Whether this launch picked the graphics. Set by the line after it.
    bool firstGraphicsChosen_ = false;
    // Initialization barrier: applies the profile's window mode before the
    // renderer member constructs its first swapchain.
    bool startupWindowConfigured_ = false;
    std::filesystem::path assetRoot_;
    // Declared before the renderer/audio members that hold references to it.
    AssetManifest assetManifest_;
    // Audio device creation and sound decoding are independent of the rest of
    // content startup. Start them as soon as the manifest is available, then
    // join at the member's normal lifetime position.
    std::future<std::unique_ptr<AudioSystem>> audioStartup_;
    // Joined here and emptied into the three members after it, which other
    // members hold references to. Released once construction is over.
    std::shared_ptr<StartupAssets> startupAssets_;
    AnimationCatalog animationCatalog_;
    FontAtlas uiFont_;
    InputPromptCatalog inputPrompts_;
    VulkanRenderer renderer_;
    UiContext ui_;
    OptionsMenu optionsMenu_;
    TitleScreen titleScreen_;
    // Only in a demo, whose menu takes the place of the title screen.
    std::unique_ptr<DemoMode> demo_;
    std::unique_ptr<AudioSystem> audioSystem_;
    ParticleEffectDefinition mirrorSwapParticleEffect_;
    ParticleEffectDefinition crystalChangeParticleEffect_;
    ActionFeedbackEffects actionFeedbackEffects_;
    // Finds foot contacts for audio and dust in the frames being drawn.
    // Skeletons load off-thread; audio uses a grounded cadence until ready.
    FootfallTracker footfalls_;
    std::future<HeroSkeletons> heroSkeletonsLoading_;
    std::vector<uint64_t> footfallHeroes_;
    bool footstepAudioActive_ = false;
    TurretParticleEffects turretParticleEffects_;
    BeamEffectTextures beamEffectTextures_;
    // The world being played, or the editor's draft of one.
    PlayedBoard played_;
    // The puzzle shown while the player looks through its selector, and
    // whether this frame does.
    PlayedBoard preview_;
    std::optional<PuzzleId> previewTarget_;
    bool previewActive_ = false;
    PuzzleCatalog puzzleCatalog_;
    std::optional<OverworldMap> overworldMap_;
    std::optional<Puzzle> legacyOverworld_;
    bool puzzleCatalogStale_ = true;
    // Whether the campaign's puzzles are the game's own, for which the build
    // has processed the ground and there are numbered ground maps.
    bool shippedPuzzles_ = false;
#if SOKOBAN_ENABLE_DEBUG_UI
    uint64_t editorSourcePuzzleSaveRevision_ = 0;
    uint64_t editorPuzzlePublicationRevision_ = 0;
    uint64_t editorOverworldPublicationRevision_ = 0;
#endif
    CampaignSession campaign_;
    InputState input_;
    SimulationTiming simulationTiming_;
    FrameTimer frameTimer_;
    FramePacer framePacer_;
    GraphicsTuner graphicsTuner_;
    RestTimer restTimer_;
    SteadyTime restDeadline_ {};
    ApplicationTimingEventWatchState timingEventWatchState_ {
        &simulationTiming_, &framePacer_ };
    PresentationSettings presentationSettings_;
    GroundGeometryCache editorGroundGeometryCache_;
    BuiltGround playedGround_;
    BuiltGround previewGround_;
    SettingsCoordinator settingsCoordinator_;
    WorldTransition worldTransition_;
    std::function<void()> worldTransitionMidpointAction_;
#if SOKOBAN_ENABLE_DEBUG_UI
    std::unique_ptr<ApplicationTools> tools_;
    // The gameplay session still contains the draft after F5 returns to editing.
    bool draftWorldLoaded_ = false;
    // Captures a campaign or draft puzzle from authored start to its first solve.
    std::unique_ptr<solution::SolveToStore> solveCapture_;
#endif
    // Two arenas, alternating. The previous frame's PreparedFrame still holds
    // a RenderFrameData whose arrays point into the arena it was built from,
    // and the update step reads those tiles - decoration picking and player
    // bounds - before the next frame is built.
    //
    // One arena made that safe only by accident of ordering: every such read
    // happened earlier in the loop than the reset buried inside
    // buildRenderFrame. Moving that reset to the top of the loop, which is the
    // natural place for it, would have turned it into a use-after-free that
    // tests that do not run the application frame loop cannot catch.
    // Alternating means the arena being reset is never the one the previous
    // prepared frame points into, and the invariant stops being invisible.
    //
    // Each arena holds both the main scene and the optional selector preview.
    // The cost is a second arena's worth of memory. Only one frame is ever
    // read back, so two is enough.
    std::array<FrameArena, 2> renderFrameArenas_;
    std::size_t renderFrameArenaIndex_ = 0;
    std::unique_ptr<GameplayRoute> routeRecording_;
    uint64_t routeFramesCompleted_ = 0;
    UserSettings routeUserSettings_;
    Vec2 routeWindowPixels_ {};
    std::string routeIdentity_;
    std::string routeActualState_;
    std::string routeFailure_;
    bool routeInitialized_ = false;
    bool routeFinalized_ = false;
    bool routeStopRequested_ = false;
    bool routeAborted_ = false;
    struct BoardPictures;
    std::unique_ptr<BoardPictures> boardPictures_;
    std::unique_ptr<SolutionRoutePlan> solutionRoutePlan_;
    std::size_t solutionRouteSegment_ = 0;
    std::size_t solutionRouteFrame_ = 0;
    std::size_t solutionRouteCompleted_ = 0;
    std::string solutionRouteActualEnds_;
    bool solutionRouteNextSegment_ = false;
    // The frame that was drawn last before the puzzle began.
    uint64_t solutionRouteDrawnBefore_ = 0;
    // A check has played the puzzle and waits for the last of its models and
    // textures, since this time.
    std::optional<std::chrono::steady_clock::time_point> solutionRouteLoading_;
    std::filesystem::path requestedSolutionRoute_;
    PerformanceSessionRecorder performanceSession_;
    std::optional<EffectMetrics> frameEffectMetrics_;
    std::filesystem::path performanceSessionRoot_;
    std::chrono::steady_clock::time_point performanceSessionStarted_ {};
    std::chrono::steady_clock::time_point performanceMemorySampled_ {};
    std::array<uint64_t, 18> performanceContext_ {};
    uint64_t performanceFirstFrame_ = 0;
    uint64_t performanceLastFrame_ = 0;
    bool performanceToggleRequested_ = false;
    bool performanceMarkerRequested_ = false;
    bool performanceContextRecorded_ = false;
    bool performanceSessionFailed_ = false;
    std::string performanceSessionMessage_;
    RenderStats evidenceStats_ {};
    std::optional<RenderFrameData> evidenceEffectSnapshot_;
    std::unique_ptr<RockScratchEvidenceFixture> evidenceRockScratchFixture_;
    FrameTimeTelemetry applicationFrameTelemetry_;
    FrameTimeTelemetry applicationIntervalTelemetry_;
    FrameTimeTelemetry applicationPacingTelemetry_;
    FrameTimeTelemetry applicationUpdateTelemetry_;
    FrameTimeTelemetry applicationUiTelemetry_;
    FrameTimeTelemetry applicationBuildTelemetry_;
    std::optional<VulkanRenderer::PreparedFrame> preparedRenderFrame_;
    float overworldOverviewProgress_ = 0.0f;
    std::optional<OverworldFogReveal> overworldFogReveal_;
    std::int64_t startupConstructionMicroseconds_ = 0;
    std::int64_t launchMicroseconds_ = 0;
    // Group small routing states and flags; the initialization barrier above
    // stays before renderer_ so its first surface sees the configured window.
    OptionsMenuView optionsMenuView_;
    // After the save slots, UI, input and asset data it is constructed from.
    MakerController maker_ {
        *this, ui_, input_, assetManifest_, presentationSettings_, saveSlots_.directory(),
        assetRoot_ / "campaign",
    };
    SdlTextInput nativeTextInput_;
    // Pure shell routing; Application executes the commands it emits.
    ShellFlow shellFlow_;
    InputRouter inputRouter_;
    bool evidenceSceneCaptured_ = false;
    bool startupReported_ = false;
    bool upcomingAssetPrefetchPending_ = true;
    // Set with a new plan and cleared once the puzzles are queued, which
    // waits for the overworld planner to finish.
    bool puzzleAssetPrefetchPending_ = false;
    OverworldTransitionAssetPlanner overworldTransitionPlanner_;
    // Variants already passed to warmEditedModuleBodies, as the mask
    // moduleBodyVariantsInFrame returns.
    uint64_t editedModuleVariantsWarmed_ = 0;
    bool running_ = true;
};

} // namespace sokoban
