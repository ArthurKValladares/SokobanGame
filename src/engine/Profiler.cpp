#include "engine/Profiler.hpp"

#include "engine/ArenaArray.hpp"
#include "engine/JsonValues.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <exception>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <tuple>
#include <utility>

namespace sokoban {
namespace {

using Clock = std::chrono::steady_clock;

int64_t nowNanoseconds() noexcept
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        Clock::now().time_since_epoch()).count();
}

double nanosecondsToMilliseconds(int64_t nanoseconds) noexcept
{
    return static_cast<double>(nanoseconds) / 1'000'000.0;
}

struct RawCpuEvent {
    const char* name = nullptr;
    uint64_t frameIndex = 0;
    uint64_t captureEpoch = 0;
    int64_t startNanoseconds = 0;
    int64_t endNanoseconds = 0;
    uint16_t depth = 0;
};

struct CpuThreadBuffer {
    uint32_t index = 0;
    std::thread::id id;
    std::string name;
    std::mutex mutex;
    std::vector<RawCpuEvent> events;
    uint64_t droppedEvents = 0;
};

struct ThreadLocalProfileState {
    CpuThreadBuffer* buffer = nullptr;
    uint16_t depth = 0;
    uint64_t captureEpoch = 0;
};

thread_local ThreadLocalProfileState localState;

void buildHotPaths(CpuProfileFrame& frame, FrameArena& arena)
{
    arena.reset();
    ArenaArray<std::size_t> order(arena, frame.events.size());
    double* childMilliseconds = arena.allocateUninitialized<double>(frame.events.size());
    std::size_t* stack = arena.allocateUninitialized<std::size_t>(frame.events.size());
    if (order.capacity() != frame.events.size() || !childMilliseconds || !stack) {
        frame.hotPaths.clear();
        return;
    }
    std::fill_n(childMilliseconds, frame.events.size(), 0.0);
    for (std::size_t index = 0; index < frame.events.size(); ++index) {
        order.push_back(index);
    }
    std::ranges::sort(order, {}, [&](std::size_t index) {
        const CpuProfileEvent& event = frame.events[index];
        return std::tuple { event.threadIndex, event.startMilliseconds, event.depth };
    });

    std::size_t stackSize = 0;
    uint32_t activeThread = std::numeric_limits<uint32_t>::max();
    for (std::size_t eventIndex : order) {
        const CpuProfileEvent& event = frame.events[eventIndex];
        if (event.threadIndex != activeThread) {
            stackSize = 0;
            activeThread = event.threadIndex;
        }
        stackSize = std::min(stackSize, static_cast<std::size_t>(event.depth));
        if (stackSize != 0) {
            childMilliseconds[stack[stackSize - 1]] += event.durationMilliseconds;
        }
        stack[stackSize++] = eventIndex;
    }

    // Group equal names using the same arena indices, without map nodes.
    std::ranges::sort(order, {}, [&](std::size_t index) { return frame.events[index].name; });
    frame.hotPaths.clear();
    for (const std::size_t index : order) {
        const CpuProfileEvent& event = frame.events[index];
        if (frame.hotPaths.empty() || frame.hotPaths.back().name != event.name) {
            frame.hotPaths.push_back({ .name = event.name });
        }
        CpuHotPath& path = frame.hotPaths.back();
        ++path.calls;
        path.inclusiveMilliseconds += event.durationMilliseconds;
        path.exclusiveMilliseconds += std::max(0.0, event.durationMilliseconds - childMilliseconds[index]);
        path.maximumMilliseconds = std::max(path.maximumMilliseconds, event.durationMilliseconds);
    }
    std::ranges::sort(frame.hotPaths, std::greater {}, &CpuHotPath::exclusiveMilliseconds);
}

} // namespace

struct CpuProfiler::Impl {
    std::atomic<bool> enabled { SOKOBAN_ENABLE_DEBUG_UI != 0 };
    std::atomic<bool> paused { false };
    std::atomic<uint64_t> activeFrame { 0 };
    std::atomic<uint64_t> attemptedFrame { 0 };
    std::atomic<bool> attemptedFrameCaptured { false };
    std::atomic<uint64_t> captureEpoch { 1 };
    std::atomic<int64_t> frameStartNanoseconds { 0 };
    mutable std::mutex registryMutex;
    std::vector<std::unique_ptr<CpuThreadBuffer>> threadBuffers;
    mutable std::mutex captureMutex;
    // A ring of the latest frames. Each keeps its memory when a newer frame
    // takes its place.
    std::array<CpuProfileFrame, capturedFrameCapacity> captured;
    std::size_t captureCount = 0;
    std::size_t captureHead = 0;
    FrameArena analysisArena { "CPU profiler analysis", std::size_t { 4 } * 1024U * 1024U };

    // The frame captured `age` frames before the latest one.
    [[nodiscard]] const CpuProfileFrame& capturedFrame(std::size_t age) const
    {
        return captured[(captureHead + capturedFrameCapacity - 1 - age) % capturedFrameCapacity];
    }

    CpuThreadBuffer* bufferForCurrentThread()
    {
        if (localState.buffer) {
            return localState.buffer;
        }
        const std::scoped_lock lock(registryMutex);
        const std::thread::id id = std::this_thread::get_id();
        for (const auto& buffer : threadBuffers) {
            if (buffer->id == id) {
                localState.buffer = buffer.get();
                return localState.buffer;
            }
        }
        auto buffer = std::make_unique<CpuThreadBuffer>();
        buffer->index = static_cast<uint32_t>(threadBuffers.size());
        buffer->id = id;
        buffer->name = buffer->index == 0
            ? "Main"
            : "Worker " + std::to_string(buffer->index);
        buffer->events.reserve(512);
        localState.buffer = buffer.get();
        threadBuffers.push_back(std::move(buffer));
        return localState.buffer;
    }
};

CpuProfiler& CpuProfiler::instance()
{
    static CpuProfiler profiler;
    return profiler;
}

CpuProfiler::CpuProfiler()
    : impl_(new Impl)
{
}

CpuProfiler::~CpuProfiler()
{
    delete impl_;
}

void CpuProfiler::setEnabled(bool enabled) noexcept
{
    impl_->enabled.store(enabled, std::memory_order_release);
    if (!enabled) {
        impl_->activeFrame.store(0, std::memory_order_release);
    }
}

bool CpuProfiler::enabled() const noexcept
{
    return impl_->enabled.load(std::memory_order_acquire);
}

void CpuProfiler::setPaused(bool paused) noexcept
{
    impl_->paused.store(paused, std::memory_order_release);
    if (paused) {
        impl_->activeFrame.store(0, std::memory_order_release);
    }
}

bool CpuProfiler::paused() const noexcept
{
    return impl_->paused.load(std::memory_order_acquire);
}

void CpuProfiler::beginFrame(uint64_t frameIndex)
{
    impl_->attemptedFrame.store(frameIndex, std::memory_order_release);
    impl_->attemptedFrameCaptured.store(false, std::memory_order_release);
    if (!enabled() || paused() || frameIndex == 0) {
        impl_->activeFrame.store(0, std::memory_order_release);
        return;
    }
    const int64_t start = nowNanoseconds();
    impl_->frameStartNanoseconds.store(start, std::memory_order_release);
    impl_->activeFrame.store(frameIndex, std::memory_order_release);
}

void CpuProfiler::beginCaptureEpoch()
{
    impl_->activeFrame.store(0, std::memory_order_release);
    impl_->captureEpoch.fetch_add(1, std::memory_order_acq_rel);
    impl_->attemptedFrame.store(0, std::memory_order_release);
    impl_->attemptedFrameCaptured.store(false, std::memory_order_release);
    const std::scoped_lock captureLock(impl_->captureMutex);
    impl_->captureHead = 0;
    impl_->captureCount = 0;
    const std::scoped_lock registryLock(impl_->registryMutex);
    for (const auto& ownedBuffer : impl_->threadBuffers) {
        const std::scoped_lock bufferLock(ownedBuffer->mutex);
        ownedBuffer->events.clear();
        ownedBuffer->droppedEvents = 0;
    }
}

void CpuProfiler::endFrame()
{
    const uint64_t frameIndex =
        impl_->activeFrame.exchange(0, std::memory_order_acq_rel);
    if (frameIndex == 0) {
        return;
    }
    const int64_t frameStart =
        impl_->frameStartNanoseconds.load(std::memory_order_acquire);
    const int64_t frameEnd = nowNanoseconds();
    const std::scoped_lock captureLock(impl_->captureMutex);
    CpuProfileFrame& frame = impl_->captured[impl_->captureHead];
    frame.frameIndex = frameIndex;
    frame.durationMilliseconds = nanosecondsToMilliseconds(frameEnd - frameStart);
    frame.traceStartMicroseconds = frameStart / 1'000;
    frame.droppedEvents = 0;
    frame.events.clear();
    {
        const std::scoped_lock registryLock(impl_->registryMutex);
        const uint64_t epoch = impl_->captureEpoch.load(std::memory_order_acquire);
        frame.threads.resize(impl_->threadBuffers.size());
        for (const auto& ownedBuffer : impl_->threadBuffers) {
            CpuThreadBuffer& buffer = *ownedBuffer;
            const std::scoped_lock bufferLock(buffer.mutex);
            frame.threads[buffer.index].index = buffer.index;
            frame.threads[buffer.index].name = buffer.name;
            frame.droppedEvents += std::exchange(buffer.droppedEvents, 0);
            // Long-running worker tasks can cross a frame boundary. They
            // become visible in the first snapshot taken after they finish
            // instead of being silently discarded.
            for (const RawCpuEvent& event : buffer.events) {
                if (event.captureEpoch != epoch || event.frameIndex > frameIndex) continue;
                frame.events.push_back({
                    .name = event.name ? event.name : "(unnamed)",
                    .threadIndex = buffer.index,
                    .depth = event.depth,
                    .startMilliseconds = nanosecondsToMilliseconds(event.startNanoseconds - frameStart),
                    .durationMilliseconds = nanosecondsToMilliseconds(event.endNanoseconds - event.startNanoseconds),
                    .originFrameIndex = event.frameIndex,
                });
            }
            std::erase_if(buffer.events, [&](const RawCpuEvent& event) {
                return event.captureEpoch != epoch || event.frameIndex <= frameIndex;
            });
        }
    }
    buildHotPaths(frame, impl_->analysisArena);
    impl_->captureHead = (impl_->captureHead + 1) % capturedFrameCapacity;
    impl_->captureCount = std::min(impl_->captureCount + 1, capturedFrameCapacity);
    impl_->attemptedFrameCaptured.store(true, std::memory_order_release);
}

void CpuProfiler::setCurrentThreadName(const char* name)
{
    CpuThreadBuffer* buffer = impl_->bufferForCurrentThread();
    const std::scoped_lock lock(buffer->mutex);
    buffer->name = name && *name ? name : "Unnamed";
}

CpuProfileFrame CpuProfiler::latestFrame() const
{
    CpuProfileFrame frame;
    copyLatestFrame(frame);
    return frame;
}

void CpuProfiler::copyLatestFrame(CpuProfileFrame& frame) const
{
    const std::scoped_lock lock(impl_->captureMutex);
    if (impl_->captureCount == 0) {
        frame = {};
    } else {
        frame = impl_->capturedFrame(0);
    }
}

std::string_view boundedProfileName(std::string_view name, std::size_t maximumBytes) noexcept
{
    std::size_t count = std::min(name.size(), maximumBytes);
    if (count < name.size()) {
        while (count > 0 && (static_cast<unsigned char>(name[count]) & 0xc0U) == 0x80U) --count;
    }
    return name.substr(0, count);
}

const char* cpuProfileAvailabilityName(CpuProfileAvailability value) noexcept
{
    switch (value) {
    case CpuProfileAvailability::available: return "available";
    case CpuProfileAvailability::disabled: return "disabled";
    case CpuProfileAvailability::paused: return "paused";
    case CpuProfileAvailability::instrumentationDisabled: return "instrumentation_disabled";
    default: return "not_captured";
    }
}

CpuProfileSnapshot CpuProfiler::snapshotFrame(uint64_t frameIndex,
    std::size_t maximumEvents) const
{
    constexpr std::size_t maximumNameBytes = 128;
    constexpr std::size_t maximumThreadNameBytes = 64;
    constexpr std::size_t maximumThreads = 64;
    CpuProfileSnapshot result;
    result.frame.frameIndex = frameIndex;
    // A shipping binary has no macro-instrumented scopes, even if frame timing
    // is enabled programmatically. Do not advertise a complete empty CPU trace.
    if (!SOKOBAN_ENABLE_DEBUG_UI || !enabled() || paused()) {
        result.availability = !SOKOBAN_ENABLE_DEBUG_UI ? CpuProfileAvailability::instrumentationDisabled
            : !enabled() ? CpuProfileAvailability::disabled : CpuProfileAvailability::paused;
        return result;
    }
    const std::scoped_lock lock(impl_->captureMutex);
    if (impl_->attemptedFrame.load(std::memory_order_acquire) == frameIndex &&
        !impl_->attemptedFrameCaptured.load(std::memory_order_acquire)) return result;
    // IDs can restart when the debug UI creates a fresh application in the
    // same process. Always prefer the newest completed frame with this ID.
    std::size_t age = 0;
    while (age < impl_->captureCount && impl_->capturedFrame(age).frameIndex != frameIndex) ++age;
    if (age == impl_->captureCount) return result;

    const CpuProfileFrame& source = impl_->capturedFrame(age);
    result.availability = CpuProfileAvailability::available;
    result.frame.durationMilliseconds = source.durationMilliseconds;
    result.frame.traceStartMicroseconds = source.traceStartMicroseconds;
    result.frame.droppedEvents = source.droppedEvents;
    result.sourceEvents = source.events.size();
    for (const CpuProfileEvent& event : source.events) {
        const bool effect = event.name.starts_with("Effects.") ||
            event.name == "Renderer.Prepare flame volumes" ||
            event.name == "Renderer.Prepare particles" ||
            event.name == "Renderer.Record flame foreground";
        if (effect && event.durationMilliseconds > result.effectScopeMaximumMilliseconds) {
            result.effectScopeMaximumMilliseconds = event.durationMilliseconds;
            result.effectScopeName = boundedProfileName(event.name, maximumNameBytes);
            result.effectScopeOriginFrameIndex = event.originFrameIndex;
        }
    }

    // The longest scopes, in the order of the timeline.
    auto& events = result.frame.events;
    events.resize(std::min({ maximumEvents, std::size_t { 1024 }, source.events.size() }));
    std::ranges::partial_sort_copy(source.events, events, std::ranges::greater {},
        &CpuProfileEvent::durationMilliseconds, &CpuProfileEvent::durationMilliseconds);
    std::ranges::sort(events, {}, [](const CpuProfileEvent& event) {
        return std::tuple { event.threadIndex, event.startMilliseconds, event.depth };
    });
    result.truncatedEvents = source.events.size() - events.size();
    for (CpuProfileEvent& event : events) {
        if (event.name.size() > maximumNameBytes) ++result.truncatedNames;
        event.name = boundedProfileName(event.name, maximumNameBytes);
    }

    const std::size_t threads = std::min(source.threads.size(), maximumThreads);
    result.truncatedThreads = source.threads.size() - threads;
    for (const CpuProfileThread& thread : std::span(source.threads).first(threads)) {
        if (thread.name.size() > maximumThreadNameBytes) ++result.truncatedNames;
        result.frame.threads.push_back({
            .index = thread.index,
            .name = std::string(boundedProfileName(thread.name, maximumThreadNameBytes)),
        });
    }
    return result;
}

std::vector<CpuProfileFrame> CpuProfiler::capturedFrames() const
{
    const std::scoped_lock lock(impl_->captureMutex);
    std::vector<CpuProfileFrame> frames;
    frames.reserve(impl_->captureCount);
    for (std::size_t age = impl_->captureCount; age-- > 0;) frames.push_back(impl_->capturedFrame(age));
    return frames;
}

void CpuProfiler::clearCapture()
{
    const std::scoped_lock lock(impl_->captureMutex);
    impl_->captureCount = 0;
    impl_->captureHead = 0;
}

bool CpuProfiler::exportChromeTrace(
    const std::filesystem::path& path,
    std::string* error) const noexcept
{
    try {
        const auto frames = capturedFrames();
        return exportCpuChromeTrace(path, frames, error);
    } catch (const std::exception& exception) {
        if (error) *error = exception.what();
        return false;
    } catch (...) {
        if (error) *error = "Unknown CPU trace snapshot failure";
        return false;
    }
}

bool exportCpuChromeTrace(const std::filesystem::path& path,
    std::span<const CpuProfileFrame> frames, std::string* error) noexcept
{
    try {
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path());
        }
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        if (!output) {
            if (error) {
                *error = "Could not open " + path.string();
            }
            return false;
        }
        output.imbue(std::locale::classic());
        output << std::setprecision(std::numeric_limits<double>::max_digits10);
        // Subtract the clock epoch while it is still an integer. Absolute
        // steady-clock timestamps lose short event offsets when formatted as
        // doubles, and all frames must share one origin to remain aligned.
        const int64_t traceOriginMicroseconds =
            frames.empty() ? 0 : frames.front().traceStartMicroseconds;
        output << "{\n\"displayTimeUnit\":\"ms\",\n\"traceEvents\":[\n";
        bool first = true;
        const auto writeText = [&](std::string_view text) {
            jsonText(text, [&](std::string_view piece) { output << piece; });
        };
        std::map<uint32_t, std::string> threadNames;
        for (const CpuProfileFrame& frame : frames) {
            for (const CpuProfileThread& thread : frame.threads) {
                threadNames[thread.index] = thread.name;
            }
        }
        for (const auto& [index, name] : threadNames) {
            if (!first) output << ",\n";
            first = false;
            output << "{\"name\":\"thread_name\",\"ph\":\"M\","
                   << "\"pid\":1,\"tid\":" << index
                   << ",\"args\":{\"name\":";
            writeText(name);
            output << "}}";
        }
        for (const CpuProfileFrame& frame : frames) {
            const int64_t frameStartMicroseconds =
                frame.traceStartMicroseconds - traceOriginMicroseconds;
            if (!first) output << ",\n";
            first = false;
            output << "{\"name\":\"Frame " << frame.frameIndex
                   << "\",\"cat\":\"frame\",\"ph\":\"X\","
                   << "\"pid\":1,\"tid\":0,\"ts\":"
                   << frameStartMicroseconds << ",\"dur\":"
                   << frame.durationMilliseconds * 1000.0
                   << ",\"args\":{\"frame_id\":" << frame.frameIndex << "}}";
            for (const CpuProfileEvent& event : frame.events) {
                output << ",\n{\"name\":";
                writeText(event.name);
                output << ",\"cat\":\"cpu\",\"ph\":\"X\","
                       << "\"pid\":1,\"tid\":" << event.threadIndex
                       << ",\"ts\":"
                       << static_cast<double>(frameStartMicroseconds) +
                              event.startMilliseconds * 1000.0
                       << ",\"dur\":"
                       << event.durationMilliseconds * 1000.0
                       << ",\"args\":{\"frame_id\":" << frame.frameIndex
                       << ",\"origin_frame_id\":" << event.originFrameIndex << "}}";
            }
        }
        output << "\n]}\n";
        if (!output) {
            if (error) {
                *error = "Failed while writing " + path.string();
            }
            return false;
        }
        if (error) {
            error->clear();
        }
        return true;
    } catch (const std::exception& exception) {
        if (error) {
            *error = exception.what();
        }
        return false;
    }
}

void* CpuProfiler::beginEvent(
    const char*,
    uint64_t& frameIndex,
    uint64_t& captureEpoch,
    int64_t& startNanoseconds,
    uint16_t& depth) noexcept
{
    if (!enabled() || paused()) {
        return nullptr;
    }
    captureEpoch = impl_->captureEpoch.load(std::memory_order_acquire);
    frameIndex = impl_->activeFrame.load(std::memory_order_acquire);
    if (frameIndex == 0) {
        return nullptr;
    }
    CpuThreadBuffer* buffer = impl_->bufferForCurrentThread();
    if (captureEpoch != impl_->captureEpoch.load(std::memory_order_acquire)) return nullptr;
    if (localState.captureEpoch != captureEpoch) {
        localState.captureEpoch = captureEpoch;
        localState.depth = 0;
    }
    depth = localState.depth++;
    startNanoseconds = nowNanoseconds();
    return buffer;
}

void CpuProfiler::endEvent(
    void* opaqueBuffer,
    const char* name,
    uint64_t frameIndex,
    uint64_t captureEpoch,
    int64_t startNanoseconds,
    uint16_t depth) noexcept
{
    if (!opaqueBuffer) {
        return;
    }
    if (localState.captureEpoch == captureEpoch && localState.depth != 0) {
        --localState.depth;
    }
    auto& buffer = *static_cast<CpuThreadBuffer*>(opaqueBuffer);
    const RawCpuEvent event {
        .name = name,
        .frameIndex = frameIndex,
        .captureEpoch = captureEpoch,
        .startNanoseconds = startNanoseconds,
        .endNanoseconds = nowNanoseconds(),
        .depth = depth,
    };
    try {
        const std::scoped_lock lock(buffer.mutex);
        if (captureEpoch != impl_->captureEpoch.load(std::memory_order_acquire)) return;
        if (buffer.events.size() < eventsPerThreadCapacity) {
            buffer.events.push_back(event);
        } else {
            ++buffer.droppedEvents;
        }
    } catch (...) {
        const std::scoped_lock lock(buffer.mutex);
        if (captureEpoch == impl_->captureEpoch.load(std::memory_order_acquire)) ++buffer.droppedEvents;
    }
}

CpuProfileScope::CpuProfileScope(const char* name) noexcept
    : name_(name)
{
    buffer_ = CpuProfiler::instance().beginEvent(
        name_, frameIndex_, captureEpoch_, startNanoseconds_, depth_);
}

CpuProfileScope::~CpuProfileScope()
{
    CpuProfiler::instance().endEvent(
        buffer_, name_, frameIndex_, captureEpoch_, startNanoseconds_, depth_);
}

CpuProfileFrameScope::CpuProfileFrameScope(uint64_t frameIndex)
{
    CpuProfiler::instance().beginFrame(frameIndex);
}

CpuProfileFrameScope::~CpuProfileFrameScope()
{
    CpuProfiler::instance().endFrame();
}

} // namespace sokoban
