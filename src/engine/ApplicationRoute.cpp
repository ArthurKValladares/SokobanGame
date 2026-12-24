#include "engine/Application.hpp"

#include "engine/Log.hpp"
#include "engine/Solution.hpp"
#include "engine/SolutionRoute.hpp"

#include <nlohmann/json.hpp>

#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace sokoban {

std::string Application::gameplayRouteStateFingerprint() const
{
    const auto controller = played_.session.activeHeroController();
    const bool paused = played_.session.automaticMotionPaused();
    std::ostringstream state;
    state.imbue(std::locale::classic());
    state << std::setprecision(std::numeric_limits<double>::max_digits10)
        << solution::stateDigest(played_.session.state(), controller, paused) << '|'
        << solution::stateDigest(played_.session.projectedStateView(), controller, paused) << '|'
        << campaign_.inOverworld() << '|' << (campaign_.inOverworld() ? -1 : campaign_.currentPuzzle().value) << '|'
        << (campaign_.inOverworld() ? campaign_.activeOverworldScreen() : 0U) << '|' << campaign_.puzzleElapsedSeconds() << '|'
        << played_.session.playerMoveCount() << '|' << played_.session.undoCount() << '|'
        << played_.session.completedActionCount() << '|' << worldTransition_.active() << '|'
        << worldTransition_.amount() << '|' << played_.presentation.worldAnimationTimeSeconds() << '|'
        << overworldOverviewProgress_ << '|' << previewActive_ << '|'
        << played_.particles.activeParticleCount() << '|' << played_.particles.activeRibbonCount() << '|'
        << window_.sizeInPixels().x << '|' << window_.sizeInPixels().y << '|';
    writeActionsInFlight(state, played_.session);
    return gameplayRouteTextFingerprint(state.str());
}

void Application::initializeGameplayRoute()
{
    if (!gameplayRouteMode()) return;
    if (!options_.solutionRoute.empty()) {
        initializeSolutionRoute();
        return;
    }
    if (options_.routeReplay && options_.routeReplay->frames.empty()) {
        throw std::runtime_error("A gameplay route must contain at least one frame");
    }
    if (!campaign_.gameLoaded() || shellMenuOpen() || worldTransition_.active()) {
        throw std::runtime_error("A gameplay route must start in a loaded campaign world");
    }
    const auto content = gameplayRouteContentFingerprint(assetRoot_);
    if (options_.routeReplay && options_.routeReplay->contentFingerprint != content) {
        throw std::runtime_error("Route gameplay content differs (campaign, manifest or animation catalog)");
    }

    // A save snapshot deliberately normalizes pending/in-flight work. Both
    // capture and replay reload that same boundary before tick zero.
    PlayerProfile seed = playerProfile_;
    CampaignSession seedCampaign = campaign_;
    seedCampaign.writeCheckpoint(seed, played_.session.snapshot());
    playerProfile_ = std::move(seed);
    restoreProfileLocation();
    const uint32_t seedValue = options_.routeReplay ? options_.routeReplay->randomSeed : 0x534f4b4fU;
    loadWorldForRoute(seedValue);
    routeUserSettings_ = settingsCoordinator_.userSettings();
    routeWindowPixels_ = window_.sizeInPixels();
    routeActualState_ = gameplayRouteStateFingerprint();
    const auto settings = gameplayRouteTextFingerprint(
        playerProfile_.settingsOnly().serialize(ProfileSections::SettingsOnly));
    if (options_.routeReplay) {
        routeIdentity_ = gameplayRouteFingerprint(*options_.routeReplay);
        if (options_.routeReplay->settingsFingerprint != settings || options_.routeReplay->initialStateFingerprint != routeActualState_) {
            throw std::runtime_error("Route starting state/settings could not be restored exactly");
        }
    } else {
        routeRecording_ = std::make_unique<GameplayRoute>();
        auto initial = playerProfile_;
        auto initialCampaign = campaign_;
        initialCampaign.writeCheckpoint(initial, played_.session.snapshot());
        routeRecording_->initialProfile = initial.serialize(ProfileSections::All);
        routeRecording_->contentFingerprint = content;
        routeRecording_->settingsFingerprint = settings;
        routeRecording_->initialStateFingerprint = routeActualState_;
        routeRecording_->randomSeed = seedValue;
        routeRecording_->frames.reserve(static_cast<std::size_t>(
            options_.routeFrames == 0 ? 3600 : options_.routeFrames));
    }
    routeInitialized_ = true;
    log::info(log::Category::Application)
        << (options_.routeReplay ? "Replaying gameplay route " + routeIdentity_
                         : "Recording gameplay route; press F10 or close the window to finish");
}

// Loads the current world as every run of a route has to see it: with nothing
// left over from what was shown before, and with the route's own seed.
void Application::loadWorldForRoute(uint32_t randomSeed)
{
    if (heroSkeletonsLoading_.valid()) {
        // Readiness must not decide which route frame first emits foot dust.
        footfalls_.setSkeletons(heroSkeletonsLoading_.get());
    }
    played_.presentation = GameplayPresentation {};
    played_.presentation.setAnimationCatalog(&animationCatalog_);
    played_.lecternDialog.reset();
    clearWorldView();
    preparedRenderFrame_.reset();
    loadCurrentWorld();
    played_.particles = ParticleSystem(randomSeed);
    audioSystem_->setRandomSeed(randomSeed);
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
    if (options_.routeReplay) {
        if (routeFramesCompleted_ >= options_.routeReplay->frames.size()) {
            failGameplayRoute("Replay attempted to advance beyond its final frame");
            return;
        }
        const auto& frame = options_.routeReplay->frames[static_cast<std::size_t>(routeFramesCompleted_)];
        input = unpackGameplayRouteInput(frame.input);
        wallSeconds = frame.wallSeconds;
        return;
    }
    if (input.pointer.primaryPressedAt || input.pointer.primaryReleasedAt || input.pointer.middlePressedAt ||
        input.pointer.wheel.x != 0.0f || input.pointer.wheel.y != 0.0f) {
        failGameplayRoute("Pointer actions (including lectern paging) are outside gameplay routes; use keyboard/gamepad controls");
        return;
    }
    pressScriptedKeys(options_.routeMoves, routeFramesCompleted_, input.gameplay);
}

void Application::finishGameplayRouteFrame(const InputRouter::Frame& input, float wallSeconds)
{
    if (!gameplayRouteMode() || !routeInitialized_) return;
    if (solutionRoutePlan_) {
        finishSolutionRouteFrame();
        return;
    }
    if (renderer_.submittedApplicationFrameId() != routeFramesCompleted_ + 1 || renderer_.hasFatalFailure()) {
        failGameplayRoute("A route frame was not submitted to the GPU");
        return;
    }
    routeActualState_ = gameplayRouteStateFingerprint();
    if (options_.routeReplay) {
        const auto& expected = options_.routeReplay->frames[static_cast<std::size_t>(routeFramesCompleted_)];
        if (routeActualState_ != expected.stateFingerprint) {
            failGameplayRoute("Diverged at route frame " + std::to_string(routeFramesCompleted_ + 1) +
                ": expected " + expected.stateFingerprint + ", actual " + routeActualState_);
        }
    } else {
        if (routeRecording_->frames.size() == gameplayRouteMaximumFrames) {
            failGameplayRoute("Recording exceeded the route frame limit");
            return;
        }
        routeRecording_->frames.push_back({ wallSeconds, packGameplayRouteInput(input), routeActualState_ });
    }
    ++routeFramesCompleted_;
    const bool finished = options_.routeReplay
        ? routeFramesCompleted_ == options_.routeReplay->frames.size()
        : routeFramesCompleted_ == gameplayRouteMaximumFrames ||
            (options_.routeFrames != 0 && routeFramesCompleted_ == options_.routeFrames);
    if (finished) running_ = false;
}

void Application::recordRouteResult(const std::string& result)
{
    (void)performanceSession_.recordEvent(
        routeFramesCompleted_, "route_result", result, performanceSessionSeconds());
    log::info(log::Category::Application) << "Gameplay route result: " << result;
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
        if (options_.routeReplay) {
            const auto expectedFrames = options_.routeReplay->frames.size();
            if (routeFramesCompleted_ != expectedFrames && routeFailure_.empty()) {
                failGameplayRoute("Replay ended before its final frame", true);
            }
            const nlohmann::json result {
                { "route_id", routeIdentity_ },
                { "status", routeFailure_.empty() ? "verified" : routeAborted_ ? "aborted" : "diverged" },
                { "expected_frames", expectedFrames }, { "actual_frames", routeFramesCompleted_ },
                { "expected_final_state", options_.routeReplay->frames.back().stateFingerprint },
                { "actual_final_state", routeActualState_ }, { "reason", routeFailure_ },
            };
            recordRouteResult(result.dump());
        } else if (routeFailure_.empty()) {
            writeGameplayRoute(options_.recordRoute, *routeRecording_);
            log::info(log::Category::Application) << "Saved " << routeFramesCompleted_
                << " route frames to " << options_.recordRoute;
        }
    } catch (const std::exception& error) {
        failGameplayRoute(error.what());
    } catch (...) {
        failGameplayRoute("Unknown route finalization failure");
    }
}

} // namespace sokoban
