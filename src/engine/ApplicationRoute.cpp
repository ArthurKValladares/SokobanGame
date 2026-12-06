#include "engine/Application.hpp"

#include "engine/Log.hpp"
#include "engine/Solution.hpp"

#include <nlohmann/json.hpp>

#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace sokoban {

std::string Application::gameplayRouteStateFingerprint() const
{
    const auto controller = gameplaySession_.activeHeroController();
    const bool paused = gameplaySession_.automaticMotionPaused();
    std::ostringstream state;
    state.imbue(std::locale::classic());
    state << std::setprecision(std::numeric_limits<double>::max_digits10)
        << solution::stateDigest(gameplaySession_.state(), controller, paused) << '|'
        << solution::stateDigest(gameplaySession_.projectedStateView(), controller, paused) << '|'
        << campaign_.inOverworld() << '|' << (campaign_.inOverworld() ? -1 : campaign_.currentLevel())
        << '|' << (campaign_.inOverworld() ? -1 : campaign_.currentScreen()) << '|'
        << (campaign_.inOverworld() ? campaign_.activeOverworldScreen() : 0U) << '|' << campaign_.puzzleElapsedSeconds() << '|'
        << gameplaySession_.playerMoveCount() << '|' << gameplaySession_.undoCount() << '|'
        << gameplaySession_.completedActionCount() << '|' << levelTransition_.active() << '|'
        << levelTransition_.amount() << '|' << presentation_.worldAnimationTimeSeconds() << '|'
        << overworldOverviewProgress_ << '|' << screenPreviewActive_ << '|'
        << particleSystem_.activeParticleCount() << '|' << particleSystem_.activeRibbonCount() << '|'
        << window_.sizeInPixels().x << '|' << window_.sizeInPixels().y << '|';
    if (const auto reading = gameplaySession_.readingLectern()) {
        state << reading->x << ',' << reading->y << ',' << reading->z;
    }
    state << '|';
    for (const auto& action : gameplaySession_.inFlight()) {
        state << action.id << ',' << action.baseStep << ',' << action.causalGroup << ','
            << action.elapsedSeconds << ',' << action.mechanicalDurationSeconds << ','
            << action.plan.durationSeconds << ',' << action.plan.reversed << ','
            << solution::stateDigest(action.plan.before, controller, paused) << ','
            << solution::stateDigest(action.plan.after, controller, paused) << ':';
        for (const float duration : action.legDurationsSeconds) state << duration << ',';
        state << ':';
        for (const float end : action.presentationLegEnds) state << end << ',';
        state << '|';
    }
    return gameplayRouteTextFingerprint(state.str());
}

void Application::initializeGameplayRoute()
{
    if (!gameplayRouteMode()) return;
    if (!solutionRoutePath_.empty()) {
        initializeSolutionRoute();
        return;
    }
    if (routeReplay_ && routeReplay_->frames.empty()) {
        throw std::runtime_error("A gameplay route must contain at least one frame");
    }
    if (!campaign_.gameLoaded() || shellMenuOpen() || levelTransition_.active()) {
        throw std::runtime_error("A gameplay route must start in a loaded campaign world");
    }
    const auto content = gameplayRouteContentFingerprint(assetRoot_);
    if (routeReplay_ && routeReplay_->contentFingerprint != content) {
        throw std::runtime_error("Route gameplay content differs (levels, manifest or animation catalog)");
    }

    // A save snapshot deliberately normalizes pending/in-flight work. Both
    // capture and replay reload that same boundary before tick zero.
    PlayerProfile seed = playerProfile_;
    CampaignSession seedCampaign = campaign_;
    seedCampaign.writeCheckpoint(seed, gameplaySession_.snapshot());
    playerProfile_ = std::move(seed);
    presentation_ = GameplayPresentation {};
    presentation_.setAnimationCatalog(&animationCatalog_);
    restoreProfileLocation();
    loadCurrentScreen();
    levelTransition_ = LevelTransition {};
    levelTransitionMidpointAction_ = {};
    overworldFogReveal_.reset();
    overworldOverviewProgress_ = 0.0f;
    screenPreviewActive_ = false;
    preparedRenderFrame_.reset();
    screenPreviewLevel_.reset();
    screenPreviewTarget_.reset();
    lecternDialog_.reset();
    const uint32_t seedValue = routeReplay_ ? routeReplay_->randomSeed : 0x534f4b4fU;
    particleSystem_ = ParticleSystem(seedValue);
    audioSystem_->setRandomSeed(seedValue);
    turretFlames_.reset();
    beams_.reset();
    if (heroSkeletonsLoading_.valid()) {
        // Readiness must not decide which route frame first emits foot dust.
        footfalls_.setSkeletons(heroSkeletonsLoading_.get());
    }
    footfalls_.forget();
    routeUserSettings_ = settingsCoordinator_.userSettings();
    routeWindowPixels_ = window_.sizeInPixels();
    routeActualState_ = gameplayRouteStateFingerprint();
    const auto settings = gameplayRouteTextFingerprint(
        playerProfile_.settingsOnly().serializeForSave(ProfileSections::SettingsOnly));
    if (routeReplay_) {
        routeIdentity_ = gameplayRouteFingerprint(*routeReplay_);
        if (routeReplay_->settingsFingerprint != settings || routeReplay_->initialStateFingerprint != routeActualState_) {
            throw std::runtime_error("Route starting state/settings could not be restored exactly");
        }
    } else {
        routeRecording_ = std::make_unique<GameplayRoute>();
        auto initial = playerProfile_;
        auto initialCampaign = campaign_;
        initialCampaign.writeCheckpoint(initial, gameplaySession_.snapshot());
        routeRecording_->initialProfile = initial.serializeForSave(ProfileSections::All);
        routeRecording_->contentFingerprint = content;
        routeRecording_->settingsFingerprint = settings;
        routeRecording_->initialStateFingerprint = routeActualState_;
        routeRecording_->randomSeed = seedValue;
        routeRecording_->frames.reserve(static_cast<std::size_t>(
            routeFrameLimit_ == 0 ? 3600 : routeFrameLimit_));
    }
    routeInitialized_ = true;
    log::info(log::Category::Application)
        << (routeReplay_ ? "Replaying gameplay route " + routeIdentity_
                         : "Recording gameplay route; press F10 or close the window to finish");
}

void Application::failGameplayRoute(std::string reason, bool aborted)
{
    if (routeFailure_.empty()) {
        routeFailure_ = std::move(reason);
        routeAborted_ = aborted;
        log::error(log::Category::Application) << "Gameplay route: " << routeFailure_;
    }
    running_ = false;
}

void Application::prepareGameplayRouteInput(InputRouter::Frame& input, float& wallSeconds)
{
    if (!gameplayRouteMode() || !routeInitialized_) return;
    if (settingsCoordinator_.userSettings() != routeUserSettings_) {
        failGameplayRoute("Settings changed during the route");
        return;
    }
    if (window_.sizeInPixels().x != routeWindowPixels_.x || window_.sizeInPixels().y != routeWindowPixels_.y) {
        failGameplayRoute("Window dimensions changed during the route");
        return;
    }
    if (shellMenuOpen() || maker_.isOpen()) {
        failGameplayRoute("Shell, Maker and editor interaction is outside gameplay routes");
        return;
    }
    if (solutionRoutePlan_) {
        prepareSolutionRouteInput(input, wallSeconds);
        return;
    }
    if (routeReplay_) {
        if (routeFramesCompleted_ >= routeReplay_->frames.size()) {
            failGameplayRoute("Replay attempted to advance beyond its final frame");
            return;
        }
        const auto& frame = routeReplay_->frames[static_cast<std::size_t>(routeFramesCompleted_)];
        input = unpackGameplayRouteInput(frame.input);
        wallSeconds = frame.wallSeconds;
        return;
    }
    if (input.pointer.primaryPressedAt || input.pointer.primaryReleasedAt || input.pointer.middlePressedAt ||
        input.pointer.wheel.x != 0.0f || input.pointer.wheel.y != 0.0f) {
        failGameplayRoute("Pointer actions (including lectern paging) are outside gameplay routes; use keyboard/gamepad controls");
        return;
    }
    for (const auto& move : routeMoves_) {
        if (routeFramesCompleted_ < move.frame || routeFramesCompleted_ - move.frame >= move.heldFrames) continue;
        const bool pressed = routeFramesCompleted_ == move.frame;
        auto& keys = input.gameplay;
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
}

double Application::finishGameplayRouteFrame(const InputRouter::Frame& input, float wallSeconds)
{
    if (!gameplayRouteMode() || !routeInitialized_) return 0.0;
    if (solutionRoutePlan_) {
        finishSolutionRouteFrame();
        return 0.0;
    }
    const auto started = std::chrono::steady_clock::now();
    if (renderer_.submittedApplicationFrameId() != routeFramesCompleted_ + 1 || renderer_.hasFatalFailure()) {
        failGameplayRoute("A route frame was not submitted to the GPU");
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    }
    routeActualState_ = gameplayRouteStateFingerprint();
    if (routeReplay_) {
        const auto& expected = routeReplay_->frames[static_cast<std::size_t>(routeFramesCompleted_)];
        if (routeActualState_ != expected.stateFingerprint) {
            failGameplayRoute("Diverged at route frame " + std::to_string(routeFramesCompleted_ + 1) +
                ": expected " + expected.stateFingerprint + ", actual " + routeActualState_);
        }
    } else {
        if (routeRecording_->frames.size() == gameplayRouteMaximumFrames) {
            failGameplayRoute("Recording exceeded the route frame limit");
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        }
        routeRecording_->frames.push_back({ wallSeconds, packGameplayRouteInput(input), routeActualState_ });
    }
    ++routeFramesCompleted_;
    if ((routeReplay_ && routeFramesCompleted_ == routeReplay_->frames.size()) ||
        (!routeReplay_ && (routeFramesCompleted_ == gameplayRouteMaximumFrames ||
            (routeFrameLimit_ != 0 && routeFramesCompleted_ == routeFrameLimit_)))) {
        running_ = false;
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
}

void Application::finishGameplayRoute(bool complete) noexcept
{
    if (!routeInitialized_ || routeFinalized_) return;
    routeFinalized_ = true;
    try {
        if (solutionRoutePlan_) {
            finishSolutionRoute(complete);
            return;
        }
        if (!complete && routeFailure_.empty()) failGameplayRoute("Route interrupted by an application failure", true);
        if (routeReplay_) {
            const auto expectedFrames = routeReplay_->frames.size();
            if (routeFramesCompleted_ != expectedFrames && routeFailure_.empty()) {
                failGameplayRoute("Replay ended before its final frame", true);
            }
            const nlohmann::json result {
                { "route_id", routeIdentity_ },
                { "status", routeFailure_.empty() ? "verified" : routeAborted_ ? "aborted" : "diverged" },
                { "expected_frames", expectedFrames }, { "actual_frames", routeFramesCompleted_ },
                { "expected_final_state", routeReplay_->frames.back().stateFingerprint },
                { "actual_final_state", routeActualState_ }, { "reason", routeFailure_ },
            };
            (void)performanceSession_.recordEvent(routeFramesCompleted_, "route_result", result.dump(),
                std::chrono::duration<double>(std::chrono::steady_clock::now() - performanceSessionStarted_).count());
            log::info(log::Category::Application) << "Gameplay route result: " << result.dump();
        } else if (routeFailure_.empty()) {
            writeGameplayRoute(routeRecordPath_, *routeRecording_);
            log::info(log::Category::Application) << "Saved " << routeFramesCompleted_
                << " route frames to " << routeRecordPath_.string();
        }
    } catch (const std::exception& error) {
        failGameplayRoute(error.what());
    } catch (...) {
        failGameplayRoute("Unknown route finalization failure");
    }
}

} // namespace sokoban
