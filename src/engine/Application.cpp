#include "engine/Application.hpp"

#include "engine/ActionFeedbackConfig.hpp"
#include "engine/AllocationTracker.hpp"
#include "engine/GameplayAudioMotion.hpp"
#include "engine/Log.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/Profiler.hpp"
#include "engine/StateUnits.hpp"
#include "engine/Stopwatch.hpp"
#include "engine/render/CameraConfig.hpp"
#include "engine/render/FogOfWarConfig.hpp"
#if SOKOBAN_ENABLE_DEBUG_UI
#include "engine/ApplicationTools.hpp"
#include "engine/SolutionStore.hpp"
#endif

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <thread>
#include <utility>

namespace sokoban {

// One turn of the main loop: its number, counted from one, what it was asked
// to do, and when each part of it began.
struct Application::LoopFrame {
    uint64_t number = 0;
    InputRouter::Frame input;
    float wallSeconds = 0.0f;
    bool developerWorkspaceVisible = false;
    SteadyTime start;
    SteadyTime events;
    SteadyTime routing;
    SteadyTime update;
    SteadyTime ui;
    SteadyTime build;
    SteadyTime render;
    SteadyTime rendered;
    SteadyTime profiled;
};

bool Application::run()
{
    launch();
    CpuProfiler::instance().setCurrentThreadName("Main");
    uint64_t renderedFrames = 0;
    SteadyTime previousStart = std::chrono::steady_clock::now();
    while (running_) {
        if (solutionRouteNextSegment_) startSolutionRouteSegment();
        played_.beginMetricsFrame();
        if (auto* playtest = maker_.playtest()) {
            playtest->board.beginMetricsFrame();
            if (playtest->puzzle) playtest->puzzle->board.beginMetricsFrame();
        }
        // File setup and final GPU-query draining happen between measurement
        // windows, never in a frame being recorded.
        servicePerformanceSession(renderedFrames + 1);
        const bool recording = performanceSession_.active();
        if (routePlaybackMode() && !recording && !options_.checkSolutions) {
            failGameplayRoute("Replay performance recording could not remain active");
            break;
        }
        LoopFrame frame { .number = renderedFrames + 1, .start = std::chrono::steady_clock::now() };
        const double interval = millisecondsBetween(std::exchange(previousStart, frame.start), frame.start);
        if (renderedFrames > 0 && !evidenceSceneCaptured_) {
            applicationIntervalTelemetry_.record(interval);
        }
        CpuProfiler::instance().beginFrame(frame.number);
        allocationTracker::beginFrame(frame.number);
        const bool rendered = renderLoopFrame(frame);
        // Publish CPU work before deliberate pacing and evidence readback.
        // The application telemetry also includes the profiler's processing.
        CpuProfiler::instance().endFrame();
        if (!rendered) break;
        frame.profiled = std::chrono::steady_clock::now();
        // Verification is capture overhead, outside application timing scopes.
        finishGameplayRouteFrame(frame.input, frame.wallSeconds);
        std::optional<SessionFrame> session;
        if (recording) {
            session = describeSessionFrame(frame);
            if (frame.number > performanceFirstFrame_) {
                session->intervalFrameId = renderedFrames;
                session->frameIntervalMilliseconds = interval;
            }
            session->recorderMilliseconds = elapsedMilliseconds(frame.profiled);
        }
        if (!evidenceSceneCaptured_) {
            applicationUpdateTelemetry_.record(millisecondsBetween(frame.update, frame.ui));
            applicationUiTelemetry_.record(millisecondsBetween(frame.ui, frame.build));
            applicationBuildTelemetry_.record(millisecondsBetween(frame.build, frame.render));
            applicationFrameTelemetry_.record(elapsedMilliseconds(frame.start));
        }
        if (!startupReported_) reportStartup(frame);
        ++renderedFrames;
        if (renderer_.hasFatalFailure()) {
            log::error(log::Category::Application)
                << "Rendering stopped: " << renderer_.fatalFailureMessage();
            running_ = false;
        } else {
            finishSmokeRunIfDue(renderedFrames);
        }
        double pacing = 0.0;
        if (running_) {
            serviceUpcomingAssetPrefetch();
            allocationTracker::endFrame();
            if (allocationTracker::frameLimit() != 0 &&
                renderedFrames >= allocationTracker::frameLimit()) {
                running_ = false;
            }
            const auto pacingStart = std::chrono::steady_clock::now();
            tuneGraphics();
            framePacer_.pace();
            restBetweenFrames();
            pacing = elapsedMilliseconds(pacingStart);
            applicationPacingTelemetry_.record(pacing);
            if (session) {
                session->postRenderMilliseconds =
                    millisecondsBetween(frame.profiled, pacingStart) - session->recorderMilliseconds;
                session->framePacingMilliseconds = pacing;
            }
        }
        if (session) {
            // Include post-render work such as transition prefetch planning.
            // Deliberate pacing and capture snapshot/collection are separate.
            session->applicationMilliseconds =
                elapsedMilliseconds(frame.start) - pacing - session->recorderMilliseconds;
            recordPerformanceFrame(std::move(*session));
        }
    }
    allocationTracker::writeReport();
    finishGameplayRoute();
    stopPerformanceSession(routeFailure_.empty());
    audioSystem_.reset();
    log::debug(log::Category::Application) << "Audio stopped for shutdown.";
#if SOKOBAN_ENABLE_DEBUG_UI
    observeEditorPuzzleSaves();
#endif
    return !renderer_.hasFatalFailure() && !performanceSessionFailed_ && routeFailure_.empty();
}

// From the window's events to the image handed to the GPU. False when the run
// ends before the frame is drawn.
bool Application::renderLoopFrame(LoopFrame& frame)
{
    const bool wasConfirmingQuit = confirmingQuit();
#if SOKOBAN_ENABLE_DEBUG_UI
    serviceDeveloperTools(frame.number - 1);
    if (!requestedSolutionRoute_.empty()) return false;
#endif
    frame.events = std::chrono::steady_clock::now();
    input_.beginFrame();
    pumpEvents();
    if (gameplayRouteMode() && routeStopRequested_) return false;
#if SOKOBAN_ENABLE_DEBUG_UI
    if (!gameplayRouteMode()) {
        if (input_.keyPressed(SDL_SCANCODE_F8)) performanceToggleRequested_ = true;
        if (input_.keyPressed(SDL_SCANCODE_F9)) performanceMarkerRequested_ = true;
    }
#endif

    frame.routing = std::chrono::steady_clock::now();
    if (!routeLoopInput(frame)) return false;
    maker_.updateDetachedCamera(frame.wallSeconds);

    frame.update = std::chrono::steady_clock::now();
    {
        SOKOBAN_PROFILE_SCOPE("Application.Update");
        update(solutionRoutePlan_ ? frame.wallSeconds
                                  : SimulationTiming::scaledDelta(frame.wallSeconds,
                                        settingsCoordinator_.userSettings().gameplay.simulationSpeed),
            frame.input);
    }

    if (!drawsThisFrame()) {
        // The frame is built all the same, as footsteps come from it. What
        // was drawn last refers to an arena that is about to be used again.
        frame.ui = frame.build = std::chrono::steady_clock::now();
        preparedRenderFrame_.reset();
        (void)buildRenderFrame(frame.input, beginRenderFrameArena());
        frame.render = frame.rendered = std::chrono::steady_clock::now();
        return true;
    }

    frame.ui = std::chrono::steady_clock::now();
    {
        SOKOBAN_PROFILE_SCOPE("Application.UI");
        // Menus and developer tools remain responsive in wall-clock time,
        // independent of the selected gameplay simulation speed.
        frame.developerWorkspaceVisible = drawUiFrame(frame.input, frame.wallSeconds);
    }
    maker_.updateAutosave();
    if (!running_) {
        renderer_.discardDebugUiFrame();
        return false;
    }
    if (!wasConfirmingQuit && confirmingQuit() && campaign_.gameLoaded()) {
        // Gameplay is paused by the dialog. Start saving that checkpoint
        // while the player decides, and still capture it on exit.
        checkpointCurrentWorld(true);
    }

    frame.build = std::chrono::steady_clock::now();
    {
        SOKOBAN_PROFILE_SCOPE("Application.Build render frame");
        FrameArena& arena = beginRenderFrameArena();
        RenderFrameData scene = buildRenderFrame(frame.input, arena);
        preparedRenderFrame_ = renderer_.prepareFrame(
            std::move(scene), buildPuzzlePreviewRenderFrame(arena));
    }

    frame.render = std::chrono::steady_clock::now();
    {
        SOKOBAN_PROFILE_SCOPE("Application.Render");
        renderer_.drawFrame(*preparedRenderFrame_, ui_.drawData(),
            frame.developerWorkspaceVisible, frame.number);
    }
    frame.rendered = std::chrono::steady_clock::now();
    return true;
}

// Drawing takes nearly all the time of a frame, so the runs that are only
// after the outcome of a list of moves go without most of it.
bool Application::drawsThisFrame() const
{
    if (boardPictures_) return drawsBoardPictureFrame();
    return !options_.checkSolutions || drawsSolutionRouteFrame();
}

bool Application::visibleAssetsLoaded() const
{
    return renderer_.assetLoadingStats().visiblePendingAssets == 0;
}

bool Application::confirmingQuit() const
{
    return optionsMenu_.isOpen() &&
        optionsMenu_.state().page == OptionsMenuPage::QuitConfirmation;
}

// What the player, a script or a recorded route does this frame, and how much
// time passes. False when that ends the run.
bool Application::routeLoopInput(LoopFrame& frame)
{
    if (!routePlaybackMode()) {
        if (gameplayRouteMode() &&
            inputRouter_.backAction(input_, inputRoutingContext()) != InputRouter::BackAction::None) {
            failGameplayRoute("Shell/menu navigation is outside gameplay routes; stop with F10 first");
            return false;
        }
        handleBackAction();
    }
    frame.input = inputRouter_.routeFrame(input_, inputRoutingContext());
    // An evidence run plays its scripted keys as if they were pressed.
    pressScriptedKeys(options_.evidenceMoves, frame.number - 1, frame.input.gameplay);
#if SOKOBAN_ENABLE_DEBUG_UI
    if (!gameplayRouteMode()) handleDraftPlaybackShortcuts(frame.input);
#endif
    frame.wallSeconds = frameTimer_.tick(simulationTiming_);
    if (!options_.evidenceOutputDirectory.empty()) {
        // Animated evidence advances by a fixed step, independent of GPU speed.
        // Otherwise freeze the scene for the existing image A/B workflow.
        frame.wallSeconds = options_.evidenceAnimate && frame.number < options_.smokeFrames ? 1.0f / 60.0f : 0.0f;
        if (boardPictures_) frame.wallSeconds = advanceBoardPictures(frame.input.gameplay);
    }
    prepareGameplayRouteInput(frame.input, frame.wallSeconds);
    return routeFailure_.empty();
}

namespace {

// A stick at rest still trembles, and that is nobody's doing.
bool isPlayerInput(const SDL_Event& event)
{
    constexpr int leaning = 8000;
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_MOTION: return true;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: return event.gaxis.value > leaning || event.gaxis.value < -leaning;
    default: return false;
    }
}

} // namespace

// Whether the player has stopped for a while, with power saving on. The world
// goes on, at a lower frame rate.
bool Application::resting() const
{
    return settingsCoordinator_.userSettings().video.powerSaving && options_.ordinaryPlay() &&
        !performanceSession_.active() && framePacer_.activity() == FramePacingActivity::Focused &&
        restTimer_.resting(std::chrono::steady_clock::now());
}

// Waits on after the frame rate limit did, until the next frame is due or
// something is pressed, so that the first press is as quick as any other.
void Application::restBetweenFrames()
{
    const auto* playtest = maker_.playtest();
    const bool moving = !shellMenuOpen() && (played_.session.moving() || worldTransition_.active() ||
        (playtest && (playtest->board.session.moving() ||
            (playtest->puzzle && playtest->puzzle->board.session.moving()))));
    if (moving) restTimer_.moved(std::chrono::steady_clock::now());
    if (!resting()) return;
    constexpr auto slice = std::chrono::milliseconds(4);
    restDeadline_ = FramePacer::nextDeadline(restDeadline_, std::chrono::steady_clock::now(),
        std::chrono::nanoseconds(1'000'000'000LL / config::restingFrameRateLimit));
    const SteadyTime due = restDeadline_;
    for (SteadyTime now = std::chrono::steady_clock::now(); now < due; now = std::chrono::steady_clock::now()) {
        std::this_thread::sleep_until(std::min(due, now + slice));
        SDL_PumpEvents();
        if (SDL_HasEvents(SDL_EVENT_KEY_DOWN, SDL_EVENT_MOUSE_WHEEL) ||
            // Not for a stick, which trembles all the time.
            SDL_HasEvents(SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_EVENT_GAMEPAD_BUTTON_UP) ||
            SDL_HasEvents(SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_MOTION)) return;
    }
}

void Application::pumpEvents()
{
    SOKOBAN_PROFILE_SCOPE("Application.Events");
    SDL_Event event {};
    while (SDL_PollEvent(&event)) {
        if (isPlayerInput(event)) restTimer_.pressed(std::chrono::steady_clock::now());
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
            tools_->detachedCamera.handleEvent(event, window_.nativeHandle(),
                !shellMenuOpen() && options_.evidenceOutputDirectory.empty() &&
                    !renderer_.wantsMouseCapture());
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
        eventContext.editorEditing = editingDocument();
        if (tools_->detachedCamera.capturingMouse()) {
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

SessionFrame Application::describeSessionFrame(const LoopFrame& frame) const
{
    SessionFrame session;
    session.frameId = frame.number;
    session.elapsedSeconds = performanceSessionSeconds(frame.start);
    session.updateMilliseconds = millisecondsBetween(frame.update, frame.ui);
    session.uiMilliseconds = millisecondsBetween(frame.ui, frame.build);
    session.buildMilliseconds = millisecondsBetween(frame.build, frame.render);
    session.rendererMilliseconds = millisecondsBetween(frame.render, frame.rendered);
    session.profilerMilliseconds = millisecondsBetween(frame.rendered, frame.profiled);
    if (renderer_.submittedApplicationFrameId() == frame.number) {
        session.stats = renderer_.lastFrameStats();
    }
    session.effectsAvailable = frameEffectMetrics_.has_value();
    if (frameEffectMetrics_) session.effects = *frameEffectMetrics_;
    if (maker_.isOpen()) {
        session.context = "maker";
        return session;
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    if (tools_->puzzleEditor.playingDraft()) {
        session.context = "draft_playtest";
        return session;
    }
    if (tools_->puzzleEditor.editingDocument()) {
        session.context = "developer_editor";
        return session;
    }
#endif
    const bool overworld = campaign_.inOverworld();
    if (campaign_.gameLoaded()) {
        if (overworld) session.overworldScreen = static_cast<int>(campaign_.activeOverworldScreen());
        else session.puzzle = campaign_.currentPuzzle().value;
    }
    session.context = optionsMenu_.isOpen() ? "menu"
        : titleScreen_.isOpen() || demoScreenOpen() ? "title"
        : frame.developerWorkspaceVisible ? "developer_workspace"
        : overworld ? "overworld" : "gameplay";
    return session;
}

void Application::reportStartup(const LoopFrame& frame)
{
    startupReported_ = true;
    log::info(log::Category::Application)
        << "Application startup phases (us): construction="
        << startupConstructionMicroseconds_
        << " first-frame="
        << microsecondsSince(startupStarted_);
    log::info(log::Category::Application)
        << "Application first-frame work (us): launch=" << launchMicroseconds_
        << " services=" << microsecondsBetween(frame.start, frame.events)
        << " events=" << microsecondsBetween(frame.events, frame.routing)
        << " input=" << microsecondsBetween(frame.routing, frame.update)
        << " update=" << microsecondsBetween(frame.update, frame.ui)
        << " ui=" << microsecondsBetween(frame.ui, frame.build)
        << " build=" << microsecondsBetween(frame.build, frame.render)
        << " render=" << microsecondsSince(frame.render);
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

// Whether the board on screen is the developer editor's document being played.
bool Application::playingEditorDraft() const
{
#if SOKOBAN_ENABLE_DEBUG_UI
    return tools_->puzzleEditor.playingDraft();
#else
    return false;
#endif
}

bool Application::editingDocument() const
{
#if SOKOBAN_ENABLE_DEBUG_UI
    return tools_->puzzleEditor.editingDocument();
#else
    return false;
#endif
}

bool Application::detachedCameraActive() const
{
#if SOKOBAN_ENABLE_DEBUG_UI
    return tools_->detachedCamera.active();
#else
    return false;
#endif
}

void Application::update(float dt, const InputRouter::Frame& input)
{
    footstepAudioActive_ = false;
    previewActive_ = false;
    pollHeroSkeletons();
    if (maker_.playing()) {
        updateMakerPlaytest(dt, input);
        return;
    }
    if (maker_.isOpen()) {
        audioSystem_->playMusicForPuzzle();
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    if (solveCapture_ && solveCapture_->playingDraft && !playingEditorDraft()) {
        solveCapture_.reset();
    }
#endif
    updateGameplayCamera(dt, input);
    if (updateInsteadOfGameplay(dt, input)) {
        audioSystem_->update(dt);
    } else {
        updateGameplay(dt, input);
    }
}

// The camera, and the clocks everything drawn moves by. Both go on behind a
// menu and in the editor.
void Application::updateGameplayCamera(float dt, const InputRouter::Frame& input)
{
    GameplayPresentation& presentation = played_.presentation;
    const GameplaySession& session = played_.session;
    presentation.advanceClocks(dt, session.moving() && session.activeAction().reversed);

    const bool detached = detachedCameraActive();
    const bool showOverworldMap = !detached && input.showOverworldMap &&
        campaign_.inOverworld() && !playingEditorDraft();
    const bool topDown = showOverworldMap || (!detached && input.showTopDownView);
    const CameraAngles angles = gameplayCameraAngles();
    presentation.updateCameraPitch(topDown ? 0.0f : angles.pitchDegrees,
        dt, config::cameraPitchTransitionSeconds);
    presentation.updateCameraYaw(angles.yawDegrees, dt, config::cameraPitchTransitionSeconds);

    const float step = config::cameraPitchTransitionSeconds <= 0.0f
        ? 1.0f : std::max(dt, 0.0f) / config::cameraPitchTransitionSeconds;
    overworldOverviewProgress_ = std::clamp(
        overworldOverviewProgress_ + (showOverworldMap ? step : -step), 0.0f, 1.0f);
}

// A menu, the editor, a transition or the preview of a puzzle holds the board
// still. True when one of them took this frame.
bool Application::updateInsteadOfGameplay(float dt, const InputRouter::Frame& input)
{
    // The demo's menu comes up while the picture opens again.
    if (demoScreenOpen() && worldTransition_.active()) {
        updateWorldTransition(dt);
        return true;
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    const bool detached = detachedCameraActive();
    const bool dialogOpen = shellMenuOpen() || tools_->draftExitConfirmationOpen;
    // Last frame's board interaction decides the editor's tool cursor; any
    // menu, modal or fly camera puts the ordinary cursor back.
    tools_->updateEditorCursor(!dialogOpen && !detached && editingDocument());
    if (dialogOpen) return true;
    if (detached) {
        tools_->detachedCamera.update(dt, input_);
    }
    if (editingDocument()) {
        audioSystem_->playMusicForPuzzle(currentSoundtrack());
        if (!detached) {
            tools_->updateEditorInteraction(input.editor, shownFrame(),
                window_.size(), window_.sizeInPixels());
        }
        return true;
    }
#else
    if (shellMenuOpen()) return true;
#endif

    if (overworldFogReveal_) {
        overworldFogReveal_->progress += std::max(dt, 0.0f) / config::fogOfWarRevealDurationSeconds;
        if (overworldFogReveal_->progress >= 1.0f) {
            overworldFogReveal_.reset();
        }
    }
    if (worldTransition_.active()) {
        updateWorldTransition(dt);
        return true;
    }
    if (played_.session.readingLectern()) return false;
    return (input.previewPuzzle && !detachedCameraActive() && updatePuzzlePreview(dt)) ||
        (input.gameplay.interactPressed && tryEnterSelector());
}

void Application::updateGameplay(float dt, const InputRouter::Frame& input)
{
    GameplaySession& session = played_.session;
    const bool draft = playingEditorDraft();
    const auto reading = session.readingLectern();
    const bool dismissingLectern = reading &&
        (input.gameplay.interactPressed || input.gameplay.dismissPressed);
    // The fly camera takes the movement keys, but a lectern still closes.
    const GameplayLoop::InputFrame gameplayInput = detachedCameraActive() && !dismissingLectern
        ? GameplayLoop::InputFrame {} : input.gameplay;
    const auto passTime = [&] {
        if (!draft) campaign_.addElapsedTime(dt);
        played_.particles.update(dt);
    };
    if (!reading) passTime();
#if SOKOBAN_ENABLE_DEBUG_UI
    if (solveCapture_) {
        solveCapture_->frames.push_back({ .input = gameplayInput, .elapsedSeconds = dt });
    }
#endif
    const GameplayLoop::UpdateResult result = GameplayLoop::update(
        played_.puzzle, session, played_.presentation, gameplayInput, dt,
        solutionRoutePlan_ ? solutionRoutePlan_->segments[solutionRouteSegment_].playingDraft : draft);
    if (dismissingLectern) {
        playGameplaySounds(result.sounds);
        audioSystem_->update(dt);
        return;
    }
    const auto nowReading = session.readingLectern();
    if (nowReading && nowReading != reading) {
        played_.lecternDialog.reset();
    }
    if (reading && (!nowReading || session.moving() || result.stateCommitted)) passTime();
    if (result.stateCommitted && !draft) followPlayerAcrossScreens();
    presentGameplayEffects(played_, result, input.gameplay, dt);
#if SOKOBAN_ENABLE_DEBUG_UI
    captureSolve(result);
#endif
    // A solved board stays for its last picture.
    if (result.puzzleSolved && !solutionRoutePlan_ && !boardPictures_) {
        advanceScreen();
    } else if (!draft && result.stateCommitted && campaign_.deferCheckpoint()) {
        checkpointCurrentWorld(true);
    }
    if (!session.readingLectern() &&
        campaign_.updateDeferredCheckpoint(dt, session.moving(), draft)) {
        checkpointCurrentWorld(true);
    }
    updateGameplayAudio(dt, played_);
}

#if SOKOBAN_ENABLE_DEBUG_UI
// Keeps what was just played when it solved the puzzle from its authored start.
void Application::captureSolve(const GameplayLoop::UpdateResult& result)
{
    if (!solutionRoutePlan_ && result.draftSolved) {
        tools_->puzzleEditor.markDraftSolved();
    }
    if (solveCapture_ && (solveCapture_->playingDraft ? result.draftSolved : result.puzzleSolved)) {
        auto solve = std::move(solveCapture_);
        tools_->solutions.save(std::move(*solve));
    } else if (result.puzzleSolved && !campaign_.inOverworld() && developerFilesWritable()) {
        log::info(log::Category::Editor)
            << "Campaign solve of puzzle " << campaign_.currentPuzzle().value << " resumed from a checkpoint. "
               "Play Draft starts the puzzle at its authored state and captures the full solve.";
    }
}
#endif

// Makes the overworld screen the player just stepped onto the active one, and
// clears the fog from it on a first visit.
void Application::followPlayerAcrossScreens()
{
    if (!campaign_.inOverworld() || !overworldMap_) return;
    const GameState& state = played_.session.state();
    const auto screen = CampaignSession::sharedPlayerScreen(*overworldMap_, state);
    if (!screen || *screen == campaign_.activeOverworldScreen()) return;
    const bool firstVisit = !campaign_.overworldScreenDiscovered(playerProfile_, *screen);
    if (!campaign_.transitionOverworldScreen(playerProfile_, *screen)) {
        log::error(log::Category::Gameplay)
            << "Could not commit overworld screen transition to " << *screen;
        return;
    }
    upcomingAssetPrefetchPending_ = true;
    if (!firstVisit || state.players.empty()) return;
    const Vec3 entry = toVec3(state.players.front().cell);
    audioSystem_->playOneShot(soundSetName(GameplaySound::WorldDiscover), 0.0f, { .position = entry });
    overworldFogReveal_ = OverworldFogReveal {
        .screen = *screen, .origin = xy(entry) + Vec2 { 0.5f, 0.5f } };
}

void Application::presentGameplayEffects(PlayedBoard& board, const GameplayLoop::UpdateResult& result,
    const GameplayLoop::InputFrame& input, float dt)
{
    const auto emitAt = [&board](const auto& cells, float elevation, const ParticleEffectDefinition& effect) {
        for (const GridPosition3 cell : cells) {
            board.particles.emit(toVec3(cell) + Vec3 { 0.5f, 0.5f, elevation }, effect);
        }
    };
    if (result.mirrorActivated) {
        SoundSource source;
        if (!result.mirrorSwapDestinations.empty()) {
            source.position = toVec3(result.mirrorSwapDestinations.front());
        }
        audioSystem_->playOneShot("mirror-swap", 0.0f, source);
        emitAt(result.mirrorSwapDestinations, config::mirrorSwapSmokeElevation, mirrorSwapParticleEffect_);
    }
    emitAt(result.crystalPuffs, 0.4f, crystalChangeParticleEffect_);
    for (const GameplayFeedbackCue& cue : result.feedback) {
        actionFeedbackEffects_.emit(board.particles, cue);
    }
    if (input.undoPressed || input.undoDown || input.restartPressed) {
        board.turretFlames.reset();
    }
    const float effectSeconds = board.session.readingLectern() ? 0.0f : dt;
    board.turretFlames.update(board.puzzle, board.session.state(), effectSeconds, &board.presentation);
    for (const auto& shot : result.turretShots) {
        board.turretFlames.triggerShot(shot.shot, shot.impactDelaySeconds);
        board.presentation.triggerTurretShot(shot.shot.turret.id, shot.shot.direction);
    }
    // Beams are traced from where things are drawn, so after the
    // presentation has taken this frame's step.
    board.beams.update(board.puzzle, board.session.state(), effectSeconds, &board.presentation);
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

void Application::playUiSounds(std::span<const UiSoundQueue::Sounds> queues)
{
    std::array<bool, 256> played {};
    for (const auto& sounds : queues) {
        for (const auto sound : sounds) {
            const auto index = static_cast<std::size_t>(sound);
            if (played[index]) continue;
            played[index] = true;
            audioSystem_->playOneShot(uiSoundSetName(sound));
        }
    }
}

void Application::updateGameplayAudio(float dt, const PlayedBoard& board)
{
    const Puzzle& puzzle = board.puzzle;
    const GameplaySession& session = board.session;
    const GameplayPresentation& presentation = board.presentation;
    footstepAudioActive_ = dt > 0.0f && !session.readingLectern();
    ContinuousSounds sounds;
    sounds.listener = AtmosphericAudio::listenerPosition(
        session.state(), presentation, session.activeHeroController());
    if (footstepAudioActive_) {
        // Feet the footfall tracker follows sound their own contacts.
        walkingHeroesOnGround(puzzle, presentation, session.inFlight(), footfallHeroes_);
        sounds.walking = std::ranges::any_of(footfallHeroes_, [&](EntityId id) {
            const auto* player = rules::findUnit(session.state().players, id);
            const auto* hero = presentation.heroVisual(id);
            return player && hero && hero->motion.moving && !footfalls_.tracks(
                assetManifest_.characterModel(player->character.value_or(puzzle.character())),
                animationCatalog_.animation(hero->animationUse));
        });
        sounds.stoneScraping = stonesScrapingGround(puzzle, presentation, session.inFlight());
        sounds.movement = movementLoopState(puzzle, presentation, session.inFlight());
    }
    audioSystem_->update(dt, sounds);
    audioSystem_->playMusicForPuzzle(currentSoundtrack(), session.activeHeroCharacter());
}

void Application::presentFootfalls(const RenderFrameData& frame, PlayedBoard& board, FrameArena& arena)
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
        animationCatalog_.animation(AnimationUse::SongDanceMove),
    };
    footfallHeroes_.clear();
    if (footstepAudioActive_) {
        walkingHeroesOnGround(board.puzzle, board.presentation, board.session.inFlight(), footfallHeroes_);
        std::erase_if(footfallHeroes_, [&](EntityId id) {
            const auto* hero = board.presentation.heroVisual(id);
            // A stationary shove/spell can use a walking clip. Only an actual
            // walk already followed by the tracker gets its final idle contact.
            return hero && !hero->motion.moving && !footfalls_.following(id);
        });
    }
    for (const GameplayFeedbackCue& cue :
         footfalls_.update(frame, footfallHeroes_, walking, arena)) {
        if (config::actionFeedbackEnabled) {
            actionFeedbackEffects_.emit(board.particles, cue);
        }
        audioSystem_->playFootstep({
            .position = cue.position - Vec3 { 0.5f, 0.5f, 0.0f },
            .entity = cue.entity,
            .material = SoundMaterial::Stone,
            .intensity = cue.strength,
        });
    }
}

} // namespace sokoban
