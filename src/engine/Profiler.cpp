#include "engine/Profiler.hpp"
#include "engine/ArenaArray.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <array>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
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

std::string boundedProfileName(const std::string& source, std::size_t maximum)
{
    std::size_t count = std::min(source.size(), maximum);
    if (count < source.size()) {
        while (count > 0 && (static_cast<unsigned char>(source[count]) & 0xc0U) == 0x80U) --count;
    }
    return source.substr(0, count);
}

std::string jsonEscaped(const std::string& input)
{
    std::ostringstream output;
    for (const unsigned char value : input) {
        switch (value) {
        case '"': output << "\\\""; break;
        case '\\': output << "\\\\"; break;
        case '\b': output << "\\b"; break;
        case '\f': output << "\\f"; break;
        case '\n': output << "\\n"; break;
        case '\r': output << "\\r"; break;
        case '\t': output << "\\t"; break;
        default:
            if (value < 0x20) {
                output << "\\u" << std::hex << std::setw(4)
                       << std::setfill('0') << static_cast<unsigned>(value)
                       << std::dec;
            } else {
                output << static_cast<char>(value);
            }
            break;
        }
    }
    return output.str();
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
    std::size_t maximumNameBytes = 0;
    for (const auto& event : frame.events) {
        maximumNameBytes = std::max(maximumNameBytes, event.name.size());
    }
    std::ranges::sort(order, {}, [&](std::size_t index) -> std::string_view {
        return frame.events[index].name;
    });
    std::size_t hotPathCount = 0;
    for (std::size_t first = 0; first < order.size();) {
        const std::string& name = frame.events[order[first]].name;
        if (hotPathCount == frame.hotPaths.size()) {
            frame.hotPaths.emplace_back();
        }
        CpuHotPath& value = frame.hotPaths[hotPathCount++];
        // Sorting moves names between slots. Give each slot room for any name
        // in this frame so a change in timing/order does not force a new string.
        value.name.reserve(maximumNameBytes);
        value.name = name;
        value.calls = 0;
        value.inclusiveMilliseconds = 0.0;
        value.exclusiveMilliseconds = 0.0;
        value.maximumMilliseconds = 0.0;
        do {
            const std::size_t index = order[first++];
            const CpuProfileEvent& event = frame.events[index];
            ++value.calls;
            value.inclusiveMilliseconds += event.durationMilliseconds;
            value.exclusiveMilliseconds += std::max(
                0.0, event.durationMilliseconds - childMilliseconds[index]);
            value.maximumMilliseconds = std::max(
                value.maximumMilliseconds, event.durationMilliseconds);
        } while (first < order.size() && frame.events[order[first]].name == name);
    }
    frame.hotPaths.resize(hotPathCount);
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
    // History owns these buffers across frames. Overwriting a ring slot retains
    // its event/thread strings and vector capacity instead of freeing a deque node.
    std::array<CpuProfileFrame, capturedFrameCapacity> captured;
    std::size_t captureCount = 0;
    std::size_t captureHead = 0;
    FrameArena analysisArena { "CPU profiler analysis", std::size_t { 4 } * 1024U * 1024U };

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
    std::size_t eventCount = 0;

    {
        const std::scoped_lock registryLock(impl_->registryMutex);
        frame.threads.resize(impl_->threadBuffers.size());
        for (const auto& ownedBuffer : impl_->threadBuffers) {
            CpuThreadBuffer& buffer = *ownedBuffer;
            const std::scoped_lock bufferLock(buffer.mutex);
            frame.threads[buffer.index].index = buffer.index;
            frame.threads[buffer.index].name = buffer.name;
            frame.droppedEvents += buffer.droppedEvents;
            buffer.droppedEvents = 0;
            auto event = buffer.events.begin();
            while (event != buffer.events.end()) {
                if (event->captureEpoch != impl_->captureEpoch.load(std::memory_order_acquire)) {
                    event = buffer.events.erase(event);
                    continue;
                }
                // Long-running worker tasks can cross a frame boundary. They
                // become visible in the first snapshot taken after they
                // finish instead of being silently discarded.
                if (event->frameIndex <= frameIndex) {
                    if (eventCount == frame.events.size()) {
                        frame.events.emplace_back();
                    }
                    CpuProfileEvent& output = frame.events[eventCount++];
                    output.name = event->name ? event->name : "(unnamed)";
                    output.threadIndex = buffer.index;
                    output.depth = event->depth;
                    output.startMilliseconds = nanosecondsToMilliseconds(
                        event->startNanoseconds - frameStart);
                    output.durationMilliseconds = nanosecondsToMilliseconds(
                        event->endNanoseconds - event->startNanoseconds);
                    output.originFrameIndex = event->frameIndex;
                }
                if (event->frameIndex <= frameIndex) {
                    event = buffer.events.erase(event);
                } else {
                    ++event;
                }
            }
        }
    }
    frame.events.resize(eventCount);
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
    const std::scoped_lock lock(impl_->captureMutex);
    return impl_->captureCount == 0
        ? CpuProfileFrame {}
        : impl_->captured[(impl_->captureHead + capturedFrameCapacity - 1) % capturedFrameCapacity];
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
    CpuProfileSnapshot result;
    result.frame.frameIndex = frameIndex;
    const std::scoped_lock lock(impl_->captureMutex);
    const CpuProfileFrame* source = nullptr;
    if (!SOKOBAN_ENABLE_DEBUG_UI || !enabled() || paused()) {
        result.availability = !SOKOBAN_ENABLE_DEBUG_UI ? CpuProfileAvailability::instrumentationDisabled
            : !enabled() ? CpuProfileAvailability::disabled : CpuProfileAvailability::paused;
        return result;
    }
    if (impl_->attemptedFrame.load(std::memory_order_acquire) == frameIndex &&
        !impl_->attemptedFrameCaptured.load(std::memory_order_acquire)) return result;
    // IDs can restart when the debug UI creates a fresh application in the
    // same process. Always prefer the newest completed frame with this ID.
    for (std::size_t offset = 0; offset < impl_->captureCount; ++offset) {
        const auto& candidate = impl_->captured[(impl_->captureHead + capturedFrameCapacity - 1 - offset) % capturedFrameCapacity];
        if (candidate.frameIndex == frameIndex) {
            source = &candidate;
            break;
        }
    }
    if (!source) {
        result.availability = !SOKOBAN_ENABLE_DEBUG_UI
            ? CpuProfileAvailability::instrumentationDisabled
            : !enabled() ? CpuProfileAvailability::disabled
            : paused() ? CpuProfileAvailability::paused : CpuProfileAvailability::notCaptured;
        return result;
    }
    // A shipping binary has no macro-instrumented scopes, even if frame timing
    // is enabled programmatically. Do not advertise a complete empty CPU trace.
    result.availability = SOKOBAN_ENABLE_DEBUG_UI ? CpuProfileAvailability::available
        : CpuProfileAvailability::instrumentationDisabled;
    result.frame.durationMilliseconds = source->durationMilliseconds;
    result.frame.traceStartMicroseconds = source->traceStartMicroseconds;
    result.frame.droppedEvents = source->droppedEvents;
    result.sourceEvents = source->events.size();
    const std::size_t count = std::min({ maximumEvents, std::size_t { 1024 }, source->events.size() });
    result.truncatedEvents = source->events.size() - count;
    std::vector<const CpuProfileEvent*> selected;
    selected.reserve(count);
    const auto longer = [](const CpuProfileEvent* left, const CpuProfileEvent* right) {
        return left->durationMilliseconds > right->durationMilliseconds;
    };
    for (const auto& event : source->events) {
        if ((event.name.starts_with("Effects.") ||
             event.name == "Renderer.Prepare flame volumes" ||
             event.name == "Renderer.Prepare particles" ||
             event.name == "Renderer.Record flame foreground") &&
            event.durationMilliseconds > result.effectScopeMaximumMilliseconds) {
            result.effectScopeMaximumMilliseconds = event.durationMilliseconds;
            result.effectScopeName = boundedProfileName(event.name, 128);
            result.effectScopeOriginFrameIndex = event.originFrameIndex;
        }
        if (selected.size() < count) {
            selected.push_back(&event);
            std::push_heap(selected.begin(), selected.end(), longer);
        } else if (count != 0 && event.durationMilliseconds > selected.front()->durationMilliseconds) {
            std::pop_heap(selected.begin(), selected.end(), longer);
            selected.back() = &event;
            std::push_heap(selected.begin(), selected.end(), longer);
        }
    }
    std::sort(selected.begin(), selected.end(), [](const auto* left, const auto* right) {
        return std::tie(left->threadIndex, left->startMilliseconds, left->depth) <
            std::tie(right->threadIndex, right->startMilliseconds, right->depth);
    });
    result.frame.events.reserve(count);
    for (const auto* event : selected) {
        CpuProfileEvent bounded;
        bounded.name = boundedProfileName(event->name, 128);
        bounded.threadIndex = event->threadIndex;
        bounded.depth = event->depth;
        bounded.startMilliseconds = event->startMilliseconds;
        bounded.durationMilliseconds = event->durationMilliseconds;
        bounded.originFrameIndex = event->originFrameIndex;
        if (event->name.size() > 128) {
            ++result.truncatedNames;
        }
        result.frame.events.push_back(std::move(bounded));
    }
    result.truncatedThreads = source->threads.size() - std::min(source->threads.size(), std::size_t { 64 });
    for (std::size_t index = 0; index < std::min(source->threads.size(), std::size_t { 64 }); ++index) {
        CpuProfileThread bounded;
        bounded.index = source->threads[index].index;
        bounded.name = boundedProfileName(source->threads[index].name, 64);
        if (source->threads[index].name.size() > 64) {
            ++result.truncatedNames;
        }
        result.frame.threads.push_back(std::move(bounded));
    }
    return result;
}

std::vector<CpuProfileFrame> CpuProfiler::capturedFrames() const
{
    const std::scoped_lock lock(impl_->captureMutex);
    std::vector<CpuProfileFrame> frames;
    frames.reserve(impl_->captureCount);
    const std::size_t first =
        (impl_->captureHead + capturedFrameCapacity - impl_->captureCount) % capturedFrameCapacity;
    for (std::size_t index = 0; index < impl_->captureCount; ++index) {
        frames.push_back(impl_->captured[(first + index) % capturedFrameCapacity]);
    }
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
                   << ",\"args\":{\"name\":\""
                   << jsonEscaped(name) << "\"}}";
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
                output << ",\n{\"name\":\"" << jsonEscaped(event.name)
                       << "\",\"cat\":\"cpu\",\"ph\":\"X\","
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
