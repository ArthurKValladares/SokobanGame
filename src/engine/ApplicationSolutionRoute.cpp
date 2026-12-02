#include "engine/Application.hpp"

#include "engine/Log.hpp"
#include "engine/Rules.hpp"

#include <nlohmann/json.hpp>

#include <stdexcept>

namespace sokoban {

void Application::initializeSolutionRoute()
{
    auto directory = solutionsDirectory_;
    if (directory.empty()) {
#if SOKOBAN_ENABLE_DEBUG_UI
        directory = std::filesystem::path(SOKOBAN_SOURCE_LEVEL_DIR).parent_path() / "solutions";
#else
        directory = std::filesystem::current_path() / "solutions";
#endif
    }
    log::info(log::Category::Application) << "Preparing solution route " << solutionRoutePath_.string();
    solutionRoutePlan_ = std::make_unique<SolutionRoutePlan>(compileSolutionRoute(
        loadSolutionRoute(solutionRoutePath_), assetRoot_ / "levels", directory, &animationCatalog_));
    routeIdentity_ = solutionRoutePlan_->fingerprint;
    if (heroSkeletonsLoading_.valid()) footfalls_.setSkeletons(heroSkeletonsLoading_.get());
    startSolutionRouteSegment();
    routeUserSettings_ = settingsCoordinator_.userSettings();
    routeWindowPixels_ = window_.sizeInPixels();
    routeActualState_ = solutionRouteStateFingerprint(gameplaySession_);
    routeInitialized_ = true;
    log::info(log::Category::Application) << "Playing solution route " << solutionRoutePlan_->route.name
        << " (" << solutionRoutePlan_->segments.size() << " puzzles, " << solutionRoutePlan_->frameCount << " frames)";
}

void Application::startSolutionRouteSegment()
{
    const auto& segment = solutionRoutePlan_->segments.at(solutionRouteSegment_);
    if (!campaign_.startPuzzle(playerProfile_, segment.location)) {
        throw std::runtime_error("A solution route puzzle is absent from the runtime catalog");
    }
    gameplaySession_ = GameplaySession {};
    presentation_ = GameplayPresentation {};
    presentation_.setAnimationCatalog(&animationCatalog_);
    levelTransition_ = LevelTransition {};
    levelTransitionMidpointAction_ = {};
    overworldFogReveal_.reset();
    overworldOverviewProgress_ = 0.0f;
    screenPreviewActive_ = false;
    preparedRenderFrame_.reset();
    screenPreviewLevel_.reset();
    screenPreviewTarget_.reset();
    lecternDialog_.reset();
    loadCurrentScreen();
    particleSystem_ = ParticleSystem(solutionRoutePlan_->route.randomSeed);
    audioSystem_->setRandomSeed(solutionRoutePlan_->route.randomSeed);
    turretFlames_.reset();
    beams_.reset();
    footfalls_.forget();
    solutionRouteFrame_ = 0;
    solutionRouteNextSegment_ = false;
    if (performanceSession_.active()) {
        (void)performanceSession_.recordEvent(routeFramesCompleted_ + 1, "solution_start",
            "level=" + std::to_string(segment.location.level) + " screen=" + std::to_string(segment.location.screen),
            std::chrono::duration<double>(std::chrono::steady_clock::now() - performanceSessionStarted_).count());
    }
}

void Application::prepareSolutionRouteInput(InputRouter::Frame& input, float& seconds)
{
    const auto& frame = solutionRoutePlan_->segments.at(solutionRouteSegment_).frames.at(solutionRouteFrame_);
    input = {};
    input.gameplay = frame.input;
    seconds = frame.elapsedSeconds;
    auto rates = gameplaySession_.stepRates();
    rates.robot = frame.robotStepRate;
    gameplaySession_.setStepRates(rates);
}

void Application::finishSolutionRouteFrame()
{
    if (renderer_.submittedApplicationFrameId() != routeFramesCompleted_ + 1 || renderer_.hasFatalFailure()) {
        failGameplayRoute("A solution route frame was not submitted to the GPU");
        return;
    }
    const auto& segment = solutionRoutePlan_->segments.at(solutionRouteSegment_);
    const auto& expected = segment.frames.at(solutionRouteFrame_);
    const auto actual = solutionRouteStateFingerprint(gameplaySession_);
    ++routeFramesCompleted_;
    ++solutionRouteFrame_;
    if (actual != expected.stateFingerprint) {
        failGameplayRoute("Solution diverged at level " + std::to_string(segment.location.level) +
            " screen " + std::to_string(segment.location.screen) + " frame " + std::to_string(solutionRouteFrame_) +
            ": expected " + expected.stateFingerprint + ", actual " + actual);
        return;
    }
    const bool last = solutionRouteFrame_ == segment.frames.size();
    if (last && !rules::isAtUnlockedEnd(level_, gameplaySession_.state())) {
        failGameplayRoute("Solution finished without reaching the puzzle's winning state");
        return;
    }
    if (last) {
        solutionRouteActualEnds_ += actual + '\n';
        ++solutionRouteCompleted_;
        (void)performanceSession_.recordEvent(routeFramesCompleted_, "solution_complete",
            "level=" + std::to_string(segment.location.level) + " screen=" + std::to_string(segment.location.screen),
            std::chrono::duration<double>(std::chrono::steady_clock::now() - performanceSessionStarted_).count());
        if (++solutionRouteSegment_ == solutionRoutePlan_->segments.size()) running_ = false;
        else solutionRouteNextSegment_ = true;
    }
}

void Application::finishSolutionRoute(bool complete)
{
    if (!complete && routeFailure_.empty()) failGameplayRoute("Solution route interrupted by an application failure", true);
    if (routeFailure_.empty() && (solutionRouteCompleted_ != solutionRoutePlan_->segments.size() ||
            routeFramesCompleted_ != solutionRoutePlan_->frameCount)) {
        failGameplayRoute("Solution route ended before every selected puzzle completed", true);
    }
    const auto actualFinal = gameplayRouteTextFingerprint(solutionRouteActualEnds_);
    if (routeFailure_.empty() && actualFinal != solutionRoutePlan_->expectedFinalAggregate) {
        failGameplayRoute("Solution route final-state aggregate differs from its preflight");
    }
    const nlohmann::json result {
        { "route_id", routeIdentity_ },
        { "status", routeFailure_.empty() ? "verified" : routeAborted_ ? "aborted" : "diverged" },
        { "expected_frames", solutionRoutePlan_->frameCount }, { "actual_frames", routeFramesCompleted_ },
        { "expected_solutions", solutionRoutePlan_->segments.size() }, { "completed_solutions", solutionRouteCompleted_ },
        { "expected_final_state", solutionRoutePlan_->expectedFinalAggregate },
        { "actual_final_state", actualFinal }, { "reason", routeFailure_ },
    };
    (void)performanceSession_.recordEvent(routeFramesCompleted_, "route_result", result.dump(),
        std::chrono::duration<double>(std::chrono::steady_clock::now() - performanceSessionStarted_).count());
    log::info(log::Category::Application) << "Gameplay route result: " << result.dump();
}

} // namespace sokoban
