#include "BuildProvenance.hpp"
#include "engine/Application.hpp"

#include "engine/Log.hpp"
#include "engine/Profiler.hpp"
#include "engine/Stopwatch.hpp"
#include "engine/render/VulkanDebugUtils.hpp"

#include <SDL3/SDL.h>
#if SOKOBAN_ENABLE_DEBUG_UI
#include <imgui.h>
#endif
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#elif defined(__i386__) || defined(__x86_64__)
#include <cpuid.h>
#endif

#include <cstring>
#include <iomanip>
#include <locale>
#include <sstream>

namespace sokoban {
namespace {

std::string cpuDescription()
{
    std::array<char, 49> brand {};
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int registers[4] {};
    __cpuid(registers, static_cast<int>(0x80000000U));
    if (static_cast<unsigned int>(registers[0]) >= 0x80000004U) {
        for (std::size_t i = 0; i < 3; ++i) {
            __cpuid(registers, static_cast<int>(0x80000002U + i));
            std::memcpy(brand.data() + i * 16, registers, 16);
        }
    }
#elif defined(__i386__) || defined(__x86_64__)
    if (__get_cpuid_max(0x80000000U, nullptr) >= 0x80000004U) {
        for (unsigned int i = 0; i < 3; ++i) {
            unsigned int registers[4] {};
            __cpuid(0x80000002U + i, registers[0], registers[1], registers[2], registers[3]);
            std::memcpy(brand.data() + i * 16, registers, 16);
        }
    }
#endif
    return brand[0] != '\0' ? std::string(brand.data()) : "unavailable";
}

uint64_t contextKind(std::string_view context)
{
    if (context == "maker") return 1;
    if (context == "menu") return 2;
    if (context == "title") return 3;
    if (context == "developer_workspace") return 4;
    if (context == "overworld") return 5;
    if (context == "draft_playtest") return 6;
    if (context == "developer_editor") return 7;
    return 0;
}

} // namespace

void Application::servicePerformanceSession(uint64_t nextFrameId)
{
    if (!performanceToggleRequested_) return;
    performanceToggleRequested_ = false;
    if (performanceFirstFrame_ != 0) {
        stopPerformanceSession();
        return;
    }
    SessionMetadata metadata;
    const auto& video = settingsCoordinator_.userSettings().video;
    metadata.targetFrameMilliseconds = video.frameRateLimit > 0
        ? 1000.0 / video.frameRateLimit : 1000.0 / 60.0;
    metadata.fields = {
        { "game_version", SOKOBAN_GAME_VERSION },
        { "source_revision_at_configure", SOKOBAN_PROFILE_REVISION },
        { "source_dirty_at_configure", SOKOBAN_PROFILE_DIRTY },
        { "build_configuration", SOKOBAN_PROFILE_CONFIG },
        { "compiler", SOKOBAN_PROFILE_COMPILER },
        { "sanitizers", SOKOBAN_PROFILE_SANITIZERS ? "enabled" : "disabled" },
        { "developer_tools", SOKOBAN_ENABLE_DEBUG_UI ? "enabled" : "disabled" },
        { "validation_active", vulkanDebug::validationActive() ? "true" : "false" },
        { "platform", SDL_GetPlatform() },
        { "cpu", cpuDescription() },
        { "logical_cpu_cores", std::to_string(SDL_GetNumLogicalCPUCores()) },
        { "system_ram_mib", std::to_string(SDL_GetSystemRAM()) },
        { "gpu", std::string(renderer_.physicalDeviceName()) },
        { "gpu_type", renderer_.physicalDeviceTypeName() },
        { "gpu_driver_version_raw", std::to_string(renderer_.physicalDeviceDriverVersion()) },
        { "vulkan_api_version_raw", std::to_string(renderer_.physicalDeviceApiVersion()) },
        { "present_mode_at_start", renderer_.presentModeName() },
        { "fullscreen", video.fullscreen ? "true" : "false" },
        { "requested_vsync", video.vsync ? "true" : "false" },
        { "frame_rate_limit", std::to_string(video.frameRateLimit) },
        { "power_saving", video.powerSaving ? "true" : "false" },
        { "shadow_quality", std::string(graphicsQualityName(video.shadowQuality)) },
        { "weather_quality", std::string(graphicsQualityName(video.weatherQuality)) },
        { "fog_quality", std::string(graphicsQualityName(video.fogQuality)) },
        { "water_reflections", video.waterReflections ? "true" : "false" },
        { "bloom", video.bloom ? "true" : "false" },
        { "background_islands", video.backgroundIslands ? "true" : "false" },
        { "analysis_budget_source", video.frameRateLimit > 0 ? "frame_rate_limit" : "60_hz_reference" },
        { "simulation", solutionRoutePlan_ ? "solution_frames_v1" : options_.routeReplay ? "route_recorded_delta_v1" : options_.evidenceOutputDirectory.empty() ? "ordinary_wall_clock"
            : options_.evidenceAnimate ? "evidence_fixed_60_hz" : "evidence_frozen" },
        { "memory_sampling", "at most 4 Hz; frame_id identifies the sampling boundary" },
        { "cpu_instrumentation_at_start", CpuProfiler::instance().enabled() ? "enabled" : "disabled" },
        { "cpu_capture_paused_at_start", CpuProfiler::instance().paused() ? "true" : "false" },
    };
    if (options_.routeReplay) {
        metadata.fields.insert(metadata.fields.end(), {
            { "route_mode", "replay" },
            { "route_id", routeIdentity_ },
            { "route_content_fingerprint", options_.routeReplay->contentFingerprint },
            { "route_initial_state_fingerprint", options_.routeReplay->initialStateFingerprint },
            { "route_settings_fingerprint", options_.routeReplay->settingsFingerprint },
            { "route_timing_policy", "recorded_delta_v1" },
            { "route_expected_frames", std::to_string(options_.routeReplay->frames.size()) },
            { "route_asset_policy", "normal_streaming_v1" },
        });
    } else if (solutionRoutePlan_) {
        metadata.fields.insert(metadata.fields.end(), {
            { "route_mode", "solution_replay" },
            { "route_id", routeIdentity_ },
            { "route_content_fingerprint", solutionRoutePlan_->contentFingerprint },
            { "route_initial_state_fingerprint", routeActualState_ },
            { "route_settings_fingerprint", gameplayRouteTextFingerprint(
                playerProfile_.settingsOnly().serialize(ProfileSections::SettingsOnly)) },
            { "route_timing_policy", std::string(solutionRoutePlaybackPolicy) },
            { "route_expected_frames", std::to_string(solutionRoutePlan_->frameCount) },
            { "route_asset_policy", "normal_streaming_v1" },
            { "route_solutions_fingerprint", solutionRoutePlan_->solutionsFingerprint },
            { "route_solution_count", std::to_string(solutionRoutePlan_->segments.size()) },
            { "route_name", solutionRoutePlan_->route.name },
            { "route_definition", std::filesystem::absolute(options_.solutionRoute).string() },
            { "route_settings_source", options_.solutionRouteSettings ? "editor_snapshot" : "defaults" },
        });
    }
    std::ostringstream commandLine;
    commandLine.imbue(std::locale::classic());
    for (const auto& argument : options_.launchArguments) {
        if (commandLine.tellp() > 0) commandLine << ' ';
        commandLine << std::quoted(argument);
    }
    metadata.fields.emplace_back("launch_arguments", commandLine.str());
    metadata.fields.emplace_back("launch_arguments_scope", "original_process");
    std::string error;
    if (!performanceSession_.start(performanceSessionRoot_, metadata, &error)) {
        performanceSessionMessage_ = "Session capture could not start: " + error;
        performanceSessionFailed_ = true;
        log::error(log::Category::Application) << performanceSessionMessage_;
        return;
    }
    performanceFirstFrame_ = nextFrameId;
    performanceLastFrame_ = 0;
    performanceContextRecorded_ = false;
    performanceSessionStarted_ = std::chrono::steady_clock::now();
    performanceMemorySampled_ = {};
    performanceMarkerRequested_ = false;
    renderer_.setGpuFrameCaptureEnabled(true);
    performanceSessionMessage_ = "Recording to " + performanceSession_.outputDirectory().string();
    log::info(log::Category::Application) << performanceSessionMessage_;
}

double Application::performanceSessionSeconds(std::chrono::steady_clock::time_point at) const
{
    return std::chrono::duration<double>(at - performanceSessionStarted_).count();
}

void Application::collectPerformanceGpuFrames()
{
    for (const auto& sample : renderer_.completedGpuFrames()) {
        if (sample.frameId >= performanceFirstFrame_ && sample.frameId <= performanceLastFrame_) {
            (void)performanceSession_.recordGpuFrame(sample);
        }
    }
    renderer_.clearCompletedGpuFrames();
}

void Application::stopPerformanceSession(bool complete) noexcept
{
    if (performanceFirstFrame_ == 0) return;
    complete = complete && !renderer_.hasFatalFailure();
    try {
        renderer_.finishGpuFrameCapture();
        collectPerformanceGpuFrames();
        complete = complete && renderer_.droppedGpuFrameSamples() == 0;
        (void)performanceSession_.recordEvent(performanceLastFrame_, "capture_end",
            "gpu_sample_queue_dropped=" + std::to_string(renderer_.droppedGpuFrameSamples()),
            performanceSessionSeconds());
    } catch (const std::exception& error) {
        performanceSessionFailed_ = true;
        complete = false;
        (void)performanceSession_.recordEvent(performanceLastFrame_, "gpu_drain_failed", error.what());
        log::error(log::Category::Rendering) << "Could not finish GPU session capture: " << error.what();
    } catch (...) {
        performanceSessionFailed_ = true;
        complete = false;
        (void)performanceSession_.recordEvent(performanceLastFrame_, "gpu_drain_failed", "unknown error");
    }
    performanceSession_.stop(complete);
    performanceFirstFrame_ = 0;
    const auto status = performanceSession_.status();
    performanceSessionFailed_ = performanceSessionFailed_ || !status.complete;
    performanceSessionMessage_ = status.writeFailed
        ? "Session capture failed: " + status.error
        : std::string(status.complete ? "Saved " : "Saved incomplete capture to ")
            + performanceSession_.outputDirectory().string();
    log::info(log::Category::Application) << performanceSessionMessage_;
}

void Application::recordPerformanceFrame(SessionFrame frame)
{
    const auto collectionStart = std::chrono::steady_clock::now();
    try {
        (void)performanceSession_.recordCpuFrame(CpuProfiler::instance().snapshotFrame(frame.frameId));
    } catch (...) {
        // Optional diagnostic history must not stop an intact numeric capture.
        CpuProfileSnapshot missing;
        missing.frame.frameIndex = frame.frameId;
        (void)performanceSession_.recordCpuFrame(std::move(missing));
        (void)performanceSession_.recordEvent(frame.frameId, "cpu_trace_snapshot_failed",
            "CPU diagnostic snapshot could not be copied", frame.elapsedSeconds);
    }
    performanceLastFrame_ = frame.frameId;
    const auto& stats = frame.stats;
    const auto& video = settingsCoordinator_.userSettings().video;
    const auto& lighting = presentationSettings_.lighting;
    const uint64_t features = static_cast<uint64_t>(lighting.ambientOcclusionEnabled)
        | (static_cast<uint64_t>(lighting.islandMistEnabled) << 1U)
        | (static_cast<uint64_t>(lighting.cloudLightEnabled) << 2U)
        | (static_cast<uint64_t>(lighting.windEnabled) << 3U)
        | (static_cast<uint64_t>(lighting.ambientMotesEnabled) << 4U)
        // The player's quality, two bits for each level.
        | (static_cast<uint64_t>(video.shadowQuality) << 5U)
        | (static_cast<uint64_t>(video.weatherQuality) << 7U)
        | (static_cast<uint64_t>(video.fogQuality) << 9U)
        | (static_cast<uint64_t>(video.waterReflections) << 11U)
        | (static_cast<uint64_t>(video.bloom) << 12U)
        | (static_cast<uint64_t>(video.backgroundIslands) << 13U);
    const std::array<uint64_t, 18> context {
        static_cast<uint64_t>(static_cast<int64_t>(frame.puzzle) + 1), static_cast<uint64_t>(static_cast<int64_t>(frame.overworldScreen) + 1),
        contextKind(frame.context), stats.swapchainWidth, stats.swapchainHeight,
        stats.renderWidth, stats.renderHeight, stats.renderScalePercent, stats.activeSamples,
        static_cast<uint64_t>(video.frameRateLimit), static_cast<uint64_t>(framePacer_.activity()),
        features, static_cast<uint64_t>(CpuProfiler::instance().enabled()) |
            (static_cast<uint64_t>(CpuProfiler::instance().paused()) << 1U),
        stats.pipelineRebuilds, stats.swapchainRecreations, stats.renderResourceReconfigurations,
        static_cast<uint64_t>(stats.fifoPresentationEnabled),
        static_cast<uint64_t>(renderer_.submittedApplicationFrameId() == frame.frameId),
    };
    if (!performanceContextRecorded_ || context != performanceContext_) {
        std::ostringstream detail;
        detail.imbue(std::locale::classic());
        detail << "context=" << frame.context << " puzzle=" << frame.puzzle << " overworldScreen=" << frame.overworldScreen
            << " swapchain=" << stats.swapchainWidth << 'x' << stats.swapchainHeight
            << " render=" << stats.renderWidth << 'x' << stats.renderHeight
            << " render_scale_percent=" << stats.renderScalePercent << " msaa=" << stats.activeSamples
            << " current_present_mode=" << renderer_.presentModeName() << " frame_cap=" << video.frameRateLimit
            << " pacing_activity=" << context[10] << " lighting_feature_mask=" << features
            << " cpu_instrumentation=" << CpuProfiler::instance().enabled()
            << " cpu_capture_paused=" << CpuProfiler::instance().paused()
            << " pipeline_rebuilds=" << stats.pipelineRebuilds
            << " swapchain_recreations=" << stats.swapchainRecreations
            << " render_resource_reconfigurations=" << stats.renderResourceReconfigurations
            << " submitted=" << context[17];
        (void)performanceSession_.recordEvent(frame.frameId, "context", detail.str(), frame.elapsedSeconds);
        performanceContext_ = context;
        performanceContextRecorded_ = true;
    }
    if (performanceMarkerRequested_) {
        (void)performanceSession_.recordEvent(frame.frameId, "user_marker", "F9 / profiler marker", frame.elapsedSeconds);
        performanceMarkerRequested_ = false;
    }
    collectPerformanceGpuFrames();
    if (performanceMemorySampled_ == std::chrono::steady_clock::time_point {} ||
        collectionStart - performanceMemorySampled_ >= std::chrono::milliseconds(250)) {
        performanceMemorySampled_ = collectionStart;
        const double sampleElapsed = performanceSessionSeconds(collectionStart);
        (void)performanceSession_.recordMemory({ frame.frameId, sampleElapsed, renderer_.renderStats() });
        const auto loading = renderer_.assetLoadingStats();
        std::ostringstream detail;
        detail.imbue(std::locale::classic());
        detail << "visible_pending=" << loading.visiblePendingAssets << " queued=" << loading.queuedAssets
            << " cpu_jobs=" << loading.activeCpuJobs << " failed=" << loading.failedAssets
            << " prepared_bytes=" << loading.preparedAssetBytes
            << " residency_evictions=" << loading.residencyEvictions;
        (void)performanceSession_.recordEvent(frame.frameId, "asset_streaming", detail.str(), sampleElapsed);
        if (performanceSession_.status().writeFailed) {
            performanceToggleRequested_ = true;
        }
    }
    // Collection time before the frame enqueue; included in the next frame's
    // start-to-start interval, excluded from application work and pacing.
    frame.recorderMilliseconds += elapsedMilliseconds(collectionStart);
    (void)performanceSession_.recordFrame(frame);
}

#if SOKOBAN_ENABLE_DEBUG_UI
void Application::drawPerformanceSessionControls()
{
    ImGui::TextWrapped("Sessions retain bounded slow-frame CPU trace windows and correlated GPU phase costs. "
        "Use analyze_performance_outliers.py for exact slowest-5%%/1%% metrics and frame context.");
    const bool recording = performanceFirstFrame_ != 0;
    if (ImGui::Button(recording ? "Stop session recording (F8)" : "Record gameplay session (F8)")) {
        performanceToggleRequested_ = true;
    }
    if (recording) {
        ImGui::SameLine();
        if (ImGui::Button("Add marker (F9)")) performanceMarkerRequested_ = true;
        const auto status = performanceSession_.status();
        ImGui::Text("%.1f s, %llu frames written, %llu records dropped",
            performanceSessionSeconds(),
            static_cast<unsigned long long>(status.frames.written),
            static_cast<unsigned long long>(status.frames.dropped + status.gpuFrames.dropped +
                status.events.dropped + status.memorySamples.dropped));
    }
    if (!performanceSessionMessage_.empty()) ImGui::TextWrapped("%s", performanceSessionMessage_.c_str());
    ImGui::Separator();
}
#endif

} // namespace sokoban
