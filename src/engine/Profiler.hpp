#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#ifndef SOKOBAN_ENABLE_DEBUG_UI
#error "SOKOBAN_ENABLE_DEBUG_UI must be defined by the build (see CMakeLists.txt)"
#endif

namespace sokoban {

struct CpuProfileEvent {
    // What the scope was given, so it is only good while that lives: scopes
    // are named with string literals.
    std::string_view name;
    uint32_t threadIndex = 0;
    uint16_t depth = 0;
    double startMilliseconds = 0.0;
    double durationMilliseconds = 0.0;
    // Scope's original beginFrame ID. A completed worker scope can be drained
    // into a later snapshot; its timestamps still describe its actual lifetime.
    uint64_t originFrameIndex = 0;
};

struct CpuProfileThread {
    uint32_t index = 0;
    std::string name;
};

struct CpuHotPath {
    std::string_view name;
    uint64_t calls = 0;
    double inclusiveMilliseconds = 0.0;
    double exclusiveMilliseconds = 0.0;
    double maximumMilliseconds = 0.0;
};

struct CpuProfileFrame {
    uint64_t frameIndex = 0;
    double durationMilliseconds = 0.0;
    uint64_t droppedEvents = 0;
    int64_t traceStartMicroseconds = 0;
    std::vector<CpuProfileThread> threads;
    std::vector<CpuProfileEvent> events;
    std::vector<CpuHotPath> hotPaths;
};

enum class CpuProfileAvailability {
    available, disabled, paused, instrumentationDisabled, notCaptured
};

struct CpuProfileSnapshot {
    CpuProfileFrame frame; // hotPaths is intentionally empty.
    CpuProfileAvailability availability = CpuProfileAvailability::notCaptured;
    uint64_t sourceEvents = 0;
    uint64_t truncatedEvents = 0;
    uint64_t truncatedNames = 0;
    uint64_t truncatedThreads = 0;
    double effectScopeMaximumMilliseconds = -1.0;
    std::string_view effectScopeName;
    uint64_t effectScopeOriginFrameIndex = 0;
};

[[nodiscard]] const char* cpuProfileAvailabilityName(CpuProfileAvailability value) noexcept;
// The longest part of a name that fits, without half a UTF-8 character.
[[nodiscard]] std::string_view boundedProfileName(std::string_view name, std::size_t maximumBytes) noexcept;
// Shared exporter for live history and independently retained session outliers.
// frame_id is the snapshot association; origin_frame_id is the scope's start.
[[nodiscard]] bool exportCpuChromeTrace(const std::filesystem::path& path,
    std::span<const CpuProfileFrame> frames, std::string* error = nullptr) noexcept;

// Thread-aware, bounded CPU timeline recorder. Scope completion is the only
// hot-path synchronization: each thread writes to its own small buffer, while
// endFrame drains those buffers after the application has joined its per-frame
// work. Captured history is bounded so leaving profiling enabled cannot grow
// memory without limit.
class CpuProfiler {
public:
    static constexpr std::size_t capturedFrameCapacity = 240;
    static constexpr std::size_t eventsPerThreadCapacity = 16'384;

    [[nodiscard]] static CpuProfiler& instance();

    void setEnabled(bool enabled) noexcept;
    [[nodiscard]] bool enabled() const noexcept;
    void setPaused(bool paused) noexcept;
    [[nodiscard]] bool paused() const noexcept;

    void beginFrame(uint64_t frameIndex);
    void endFrame();
    // Start a fresh application lifetime before IDs restart. Clear pending
    // completions and reject scopes that started in any preceding lifetime.
    void beginCaptureEpoch();
    void setCurrentThreadName(const char* name);

    [[nodiscard]] CpuProfileFrame latestFrame() const;
    // The same into a frame that is kept, which takes no memory once it has
    // grown large enough.
    void copyLatestFrame(CpuProfileFrame& frame) const;
    // Exact-ID lookup, bounded to 1024 events / 64 thread names / 128-byte names.
    // If truncated, retain longest scopes. Never copies the hot-path analysis.
    [[nodiscard]] CpuProfileSnapshot snapshotFrame(uint64_t frameIndex,
        std::size_t maximumEvents = 1024) const;
    [[nodiscard]] std::vector<CpuProfileFrame> capturedFrames() const;
    void clearCapture();
    // Writes Chrome/Perfetto trace-event JSON. Returns false and optionally
    // describes the filesystem failure instead of throwing through the UI.
    [[nodiscard]] bool exportChromeTrace(
        const std::filesystem::path& path,
        std::string* error = nullptr) const noexcept;

private:
    friend class CpuProfileScope;
    struct Impl;

    CpuProfiler();
    ~CpuProfiler();
    CpuProfiler(const CpuProfiler&) = delete;
    CpuProfiler& operator=(const CpuProfiler&) = delete;

    void* beginEvent(
        const char* name,
        uint64_t& frameIndex,
        uint64_t& captureEpoch,
        int64_t& startNanoseconds,
        uint16_t& depth) noexcept;
    void endEvent(
        void* buffer,
        const char* name,
        uint64_t frameIndex,
        uint64_t captureEpoch,
        int64_t startNanoseconds,
        uint16_t depth) noexcept;

    Impl* impl_ = nullptr;
};

// Times the block it is declared in. The name has to outlive the captured
// frames, so it should be a string literal.
class CpuProfileScope {
public:
    explicit CpuProfileScope(const char* name) noexcept;
    ~CpuProfileScope();

    CpuProfileScope(const CpuProfileScope&) = delete;
    CpuProfileScope& operator=(const CpuProfileScope&) = delete;

private:
    const char* name_ = nullptr;
    void* buffer_ = nullptr;
    uint64_t frameIndex_ = 0;
    uint64_t captureEpoch_ = 0;
    int64_t startNanoseconds_ = 0;
    uint16_t depth_ = 0;
};

class CpuProfileFrameScope {
public:
    explicit CpuProfileFrameScope(uint64_t frameIndex);
    ~CpuProfileFrameScope();

    CpuProfileFrameScope(const CpuProfileFrameScope&) = delete;
    CpuProfileFrameScope& operator=(const CpuProfileFrameScope&) = delete;
};

#define SOKOBAN_PROFILE_CONCAT_INNER(left, right) left##right
#define SOKOBAN_PROFILE_CONCAT(left, right) \
    SOKOBAN_PROFILE_CONCAT_INNER(left, right)
#if SOKOBAN_ENABLE_DEBUG_UI
#define SOKOBAN_PROFILE_SCOPE(name) \
    ::sokoban::CpuProfileScope SOKOBAN_PROFILE_CONCAT( \
        sokobanProfileScope_, __LINE__)(name)
#define SOKOBAN_PROFILE_FUNCTION() SOKOBAN_PROFILE_SCOPE(__func__)
#else
#define SOKOBAN_PROFILE_SCOPE(name) ((void)0)
#define SOKOBAN_PROFILE_FUNCTION() ((void)0)
#endif

} // namespace sokoban
