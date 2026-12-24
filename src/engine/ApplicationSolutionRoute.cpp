#include "engine/Application.hpp"

#include "engine/Log.hpp"
#include "engine/Rules.hpp"

#include <nlohmann/json.hpp>

#include <stdexcept>

namespace sokoban {

void Application::initializeSolutionRoute()
{
    std::filesystem::path directory = options_.solutionsDirectory;
    if (directory.empty()) {
#if SOKOBAN_ENABLE_DEBUG_UI
        directory = std::filesystem::path(SOKOBAN_SOURCE_CAMPAIGN_DIR).parent_path() / "solutions";
#else
        directory = std::filesystem::current_path() / "solutions";
#endif
    }
    log::info(log::Category::Application) << "Preparing solution route " << options_.solutionRoute;
    solutionRoutePlan_ = std::make_unique<SolutionRoutePlan>(compileSolutionRoute(
        loadSolutionRoute(options_.solutionRoute), assetRoot_ / "campaign", directory, &animationCatalog_));
    routeIdentity_ = solutionRoutePlan_->fingerprint;
    startSolutionRouteSegment();
    routeUserSettings_ = settingsCoordinator_.userSettings();
    routeWindowPixels_ = window_.sizeInPixels();
    routeActualState_ = solutionRouteStateFingerprint(played_.session);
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
    played_.session = GameplaySession {};
    loadWorldForRoute(solutionRoutePlan_->route.randomSeed);
    solutionRouteFrame_ = 0;
    solutionRouteNextSegment_ = false;
    if (performanceSession_.active()) {
        (void)performanceSession_.recordEvent(routeFramesCompleted_ + 1, "solution_start",
            "puzzle=" + std::to_string(segment.location.value), performanceSessionSeconds());
    }
}

void Application::prepareSolutionRouteInput(InputRouter::Frame& input, float& seconds)
{
    const auto& frame = solutionRoutePlan_->segments.at(solutionRouteSegment_).frames.at(solutionRouteFrame_);
    input = {};
    input.gameplay = frame.input;
    seconds = frame.elapsedSeconds;
}

void Application::finishSolutionRouteFrame()
{
    if (renderer_.submittedApplicationFrameId() != routeFramesCompleted_ + 1 || renderer_.hasFatalFailure()) {
        failGameplayRoute("A solution route frame was not submitted to the GPU");
        return;
    }
    const auto& segment = solutionRoutePlan_->segments.at(solutionRouteSegment_);
    const auto& expected = segment.frames.at(solutionRouteFrame_);
    const auto actual = solutionRouteStateFingerprint(played_.session);
    ++routeFramesCompleted_;
    ++solutionRouteFrame_;
    if (actual != expected.stateFingerprint) {
        failGameplayRoute("Solution diverged at puzzle " + std::to_string(segment.location.value) + " frame " + std::to_string(solutionRouteFrame_) +
            ": expected " + expected.stateFingerprint + ", actual " + actual);
        return;
    }
    const bool last = solutionRouteFrame_ == segment.frames.size();
    if (last && !rules::isAtUnlockedEnd(played_.puzzle, played_.session.state())) {
        failGameplayRoute("Solution finished without reaching the puzzle's winning state");
        return;
    }
    if (last) {
        solutionRouteActualEnds_ += actual + '\n';
        ++solutionRouteCompleted_;
        (void)performanceSession_.recordEvent(routeFramesCompleted_, "solution_complete",
            "puzzle=" + std::to_string(segment.location.value), performanceSessionSeconds());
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
    recordRouteResult(result.dump());
}

} // namespace sokoban
