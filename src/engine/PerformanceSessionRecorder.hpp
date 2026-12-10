#pragma once

#include "engine/Profiler.hpp"
#include "engine/EffectMetrics.hpp"
#include "engine/render/GpuFrameSample.hpp"
#include "engine/render/RenderTypes.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sokoban {

struct SessionMetadata {
    double targetFrameMilliseconds = 16.667;
    // Build, device, driver and settings values supplied by the application.
    // The recorder never launches subprocesses or discovers private file paths.
    std::vector<std::pair<std::string, std::string>> fields;
};

struct SessionFrame {
    uint64_t frameId = 0;
    // The preceding application frame. Its pacing contributes to this interval.
    uint64_t intervalFrameId = 0;
    double elapsedSeconds = -1.0;
    int puzzle = -1;
    int overworldScreen = -1;
    std::string context;
    bool contextTruncated = false;
    // Negative and nonfinite values are unavailable and serialize as null.
    // Application time includes waits and profiling, but excludes pacing and
    // session recording. Interval is start-to-start; the first is unavailable.
    double applicationMilliseconds = -1.0;
    double frameIntervalMilliseconds = -1.0;
    double updateMilliseconds = -1.0;
    double uiMilliseconds = -1.0;
    double buildMilliseconds = -1.0;
    double rendererMilliseconds = -1.0;
    double postRenderMilliseconds = -1.0;
    double profilerMilliseconds = -1.0;
    double framePacingMilliseconds = -1.0;
    double recorderMilliseconds = -1.0;
    EffectMetrics effects;
    bool effectsAvailable = false;
    // Only latest CPU phase values are exported. Rolling GPU timing summaries
    // are deliberately excluded: delayed GPU records carry their original ID.
    RenderStats stats;
};

struct SessionMemory {
    uint64_t frameId = 0;
    double elapsedSeconds = -1.0;
    RenderStats stats;
};

struct SessionRecordCounts {
    uint64_t accepted = 0;
    uint64_t written = 0;
    uint64_t dropped = 0;
    uint64_t failed = 0;
};

struct PerformanceSessionStatus {
    SessionRecordCounts frames;
    SessionRecordCounts gpuFrames;
    SessionRecordCounts events;
    SessionRecordCounts memorySamples;
    // Optional diagnostics have independent integrity; dropping a scope
    // snapshot does not discard an otherwise complete numeric frame log.
    SessionRecordCounts cpuFrames;
    std::size_t queueDepth = 0;
    std::size_t queueCapacity = 0;
    uint64_t invalidMetrics = 0;
    bool active = false;
    bool complete = false;
    bool writeFailed = false;
    bool traceWriteFailed = false;
    std::string traceError;
    std::string error;
};

// Main-thread lifecycle, thread-safe record/status calls. Disk serialization
// runs on one worker behind a bounded queue. A full queue drops a record rather
// than waiting for disk. Stop joins and flushes; destruction also stops capture.
// Frame/context strings are bounded, as are retained worst frames and summary
// histograms. No history grows with session duration.
class PerformanceSessionRecorder {
public:
    static constexpr std::size_t outlierFramesPerMetric = 8;
    static constexpr std::size_t recentCpuFrameCapacity = 96;
    static constexpr std::size_t queuedCpuFrameCapacity = 16;
    // Zero deliberately rejects all records; useful to exercise overload paths.
    explicit PerformanceSessionRecorder(std::size_t queueCapacity = 512);
    ~PerformanceSessionRecorder();
    PerformanceSessionRecorder(const PerformanceSessionRecorder&) = delete;
    PerformanceSessionRecorder& operator=(const PerformanceSessionRecorder&) = delete;

    // Creates a unique session-* child of root. Never truncates an existing run.
    [[nodiscard]] bool start(const std::filesystem::path& root,
        const SessionMetadata& metadata, std::string* error = nullptr) noexcept;
    [[nodiscard]] bool recordFrame(const SessionFrame& frame) noexcept;
    // Submit the exact just-ended application frame before collecting delayed
    // GPU samples. Only bounded scopes are retained, never hot-path tables.
    [[nodiscard]] bool recordCpuFrame(CpuProfileSnapshot snapshot) noexcept;
    [[nodiscard]] bool recordGpuFrame(const GpuFrameSample& frame) noexcept;
    [[nodiscard]] bool recordEvent(uint64_t frameId, std::string_view kind,
        std::string_view detail, double elapsedSeconds = -1.0) noexcept;
    [[nodiscard]] bool recordMemory(const SessionMemory& sample) noexcept;
    void stop(bool complete = true) noexcept;
    [[nodiscard]] bool active() const noexcept;
    [[nodiscard]] PerformanceSessionStatus status() const;
    [[nodiscard]] std::filesystem::path outputDirectory() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sokoban
