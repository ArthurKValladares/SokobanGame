#include "engine/PerformanceSessionRecorder.hpp"

#include "engine/AtomicFile.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <variant>

namespace sokoban {
namespace {

constexpr int schemaVersion = 1;
constexpr std::size_t maximumQueueCapacity = 8192;
constexpr std::size_t maximumContextBytes = 256;
constexpr std::size_t maximumEventKindBytes = 64;
constexpr std::size_t maximumEventDetailBytes = 2048;
constexpr std::size_t worstFrameCapacity = 16;
constexpr double histogramBucketMilliseconds = 0.125;
constexpr std::size_t histogramBucketCount = 4096;

bool validMetric(double value)
{
    return std::isfinite(value) && value >= 0.0;
}

void jsonString(std::ostream& out, std::string_view value)
{
    constexpr char hex[] = "0123456789abcdef";
    out.put('"');
    for (std::size_t index = 0; index < value.size(); ++index) {
        const char character = value[index];
        const auto byte = static_cast<unsigned char>(character);
        if (byte >= 0x80U) {
            const std::size_t length = byte >= 0xc2U && byte <= 0xdfU ? 2
                : byte >= 0xe0U && byte <= 0xefU ? 3
                : byte >= 0xf0U && byte <= 0xf4U ? 4 : 0;
            bool valid = length != 0 && index + length <= value.size();
            for (std::size_t offset = 1; valid && offset < length; ++offset) {
                const auto next = static_cast<unsigned char>(value[index + offset]);
                valid = next >= 0x80U && next <= 0xbfU;
            }
            if (valid && length >= 3) {
                const auto next = static_cast<unsigned char>(value[index + 1]);
                valid = !((byte == 0xe0U && next < 0xa0U) ||
                    (byte == 0xedU && next >= 0xa0U) ||
                    (byte == 0xf0U && next < 0x90U) ||
                    (byte == 0xf4U && next >= 0x90U));
            }
            if (valid) {
                out.write(value.data() + index, static_cast<std::streamsize>(length));
                index += length - 1;
            } else {
                // Invalid UTF-8 and a clipped terminal sequence must still
                // produce parseable Unicode JSON, including on Windows.
                out << "\\ufffd";
            }
            continue;
        }
        switch (character) {
        case '"': out << "\\\""; break;
        case '\\': out << "\\\\"; break;
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        default:
            if (byte < 0x20U) {
                out << "\\u00" << hex[byte >> 4U] << hex[byte & 0x0fU];
            } else {
                out.put(character);
            }
        }
    }
    out.put('"');
}

void jsonMetric(std::ostream& out, double value, uint64_t& invalidMetrics)
{
    if (validMetric(value)) {
        out << value;
    } else {
        out << "null";
        if (!std::isfinite(value)) {
            ++invalidMetrics;
        }
    }
}

struct Distribution {
    uint64_t count = 0;
    uint64_t overBudget = 0;
    double mean = 0.0;
    double minimum = std::numeric_limits<double>::max();
    double maximum = 0.0;
    std::array<uint64_t, histogramBucketCount> buckets {};

    void record(double value, double budget)
    {
        if (!validMetric(value)) {
            return;
        }
        ++count;
        mean += (value - mean) / static_cast<double>(count);
        minimum = std::min(minimum, value);
        maximum = std::max(maximum, value);
        overBudget += value > budget ? 1U : 0U;
        const auto bucket = static_cast<std::size_t>(std::min(
            value / histogramBucketMilliseconds,
            static_cast<double>(histogramBucketCount - 1)));
        ++buckets[bucket];
    }

    [[nodiscard]] double quantile(double percentile) const
    {
        if (count == 0) {
            return 0.0;
        }
        const auto rank = static_cast<uint64_t>(
            std::ceil(static_cast<double>(count) * percentile));
        uint64_t accumulated = 0;
        for (std::size_t index = 0; index < buckets.size(); ++index) {
            accumulated += buckets[index];
            if (accumulated >= rank) {
                // Overflow has no finite bucket bound: report the observed max.
                return index + 1 == buckets.size() ? maximum
                    : std::min(maximum,
                          (static_cast<double>(index) + 1.0) *
                              histogramBucketMilliseconds);
            }
        }
        return maximum;
    }
};

struct ApplicationTiming {
    std::string_view name;
    double SessionFrame::*value;
};

constexpr std::array applicationTimings {
    ApplicationTiming { "application", &SessionFrame::applicationMilliseconds },
    ApplicationTiming { "start_to_start_interval", &SessionFrame::frameIntervalMilliseconds },
    ApplicationTiming { "update", &SessionFrame::updateMilliseconds },
    ApplicationTiming { "ui", &SessionFrame::uiMilliseconds },
    ApplicationTiming { "build", &SessionFrame::buildMilliseconds },
    ApplicationTiming { "renderer", &SessionFrame::rendererMilliseconds },
    ApplicationTiming { "post_render_work", &SessionFrame::postRenderMilliseconds },
    ApplicationTiming { "profiler", &SessionFrame::profilerMilliseconds },
    ApplicationTiming { "frame_pacing", &SessionFrame::framePacingMilliseconds },
    ApplicationTiming { "recorder_collection", &SessionFrame::recorderMilliseconds },
};

struct CpuPhase {
    std::string_view name;
    RenderPhaseTiming RenderStats::*value;
};

constexpr std::array cpuPhases {
    CpuPhase { "scene_preparation", &RenderStats::scenePreparationTiming },
    CpuPhase { "asset_scheduling", &RenderStats::assetSchedulingTiming },
    CpuPhase { "frame_fence_wait", &RenderStats::frameFenceWaitTiming },
    CpuPhase { "asset_maintenance", &RenderStats::assetMaintenanceTiming },
    CpuPhase { "image_acquisition", &RenderStats::imageAcquisitionTiming },
    CpuPhase { "command_recording", &RenderStats::commandRecordingTiming },
    CpuPhase { "submit_present", &RenderStats::submitPresentTiming },
    CpuPhase { "recorder_setup", &RenderStats::recorderSetupTiming },
    CpuPhase { "game_command_recording", &RenderStats::gameCommandRecordingTiming },
    CpuPhase { "shadow_command_recording", &RenderStats::shadowCommandRecordingTiming },
    CpuPhase { "scene_command_recording", &RenderStats::sceneCommandRecordingTiming },
    CpuPhase { "ssao_command_recording", &RenderStats::ssaoCommandRecordingTiming },
    CpuPhase { "atmosphere_command_recording", &RenderStats::atmosphereCommandRecordingTiming },
    CpuPhase { "preview_command_recording", &RenderStats::previewCommandRecordingTiming },
    CpuPhase { "output_command_recording", &RenderStats::outputCommandRecordingTiming },
};

struct SessionEvent {
    uint64_t frameId = 0;
    double elapsedSeconds = -1.0;
    std::string kind;
    std::string detail;
    bool truncated = false;
};

using Record = std::variant<SessionFrame, GpuFrameSample, SessionEvent, SessionMemory>;

SessionRecordCounts& recordCounts(PerformanceSessionStatus& status, std::size_t index)
{
    switch (index) {
    case 0: return status.frames;
    case 1: return status.gpuFrames;
    case 2: return status.events;
    default: return status.memorySamples;
    }
}

uint64_t droppedCount(const PerformanceSessionStatus& status)
{
    return status.frames.dropped + status.gpuFrames.dropped +
        status.events.dropped + status.memorySamples.dropped;
}

struct WorstFrame {
    uint64_t frameId = 0;
    double milliseconds = 0.0;
    int level = -1;
    int screen = -1;
};

void writeCounts(std::ostream& out, const SessionRecordCounts& counts)
{
    out << "{\"accepted\":" << counts.accepted
        << ",\"written\":" << counts.written
        << ",\"dropped\":" << counts.dropped
        << ",\"failed\":" << counts.failed << '}';
}

void initializeStream(std::ofstream& stream, const std::filesystem::path& path)
{
    stream.open(path, std::ios::out | std::ios::binary | std::ios::trunc);
    stream.imbue(std::locale::classic());
    stream << std::setprecision(12);
    if (!stream) {
        throw std::runtime_error("Could not open performance artifact: " + path.string());
    }
}

} // namespace

struct PerformanceSessionRecorder::Impl {
    explicit Impl(std::size_t capacity)
        : queueCapacity(std::min(capacity, maximumQueueCapacity))
    {
        state.queueCapacity = queueCapacity;
    }

    std::size_t queueCapacity;
    mutable std::mutex mutex;
    std::condition_variable available;
    std::deque<Record> queue;
    std::thread worker;
    bool stopping = false;
    PerformanceSessionStatus state;
    std::filesystem::path directory;
    SessionMetadata metadata;
    int64_t startUnixMilliseconds = 0;
    std::ofstream frames;
    std::ofstream events;
    std::array<Distribution, applicationTimings.size()> applicationDistributions;
    std::array<Distribution, cpuPhases.size()> cpuDistributions;
    Distribution gpuDistribution;
    std::array<Distribution, gpuFramePhaseCount> gpuPhaseDistributions;
    std::array<WorstFrame, worstFrameCapacity> worstFrames;
    std::size_t worstFrameCount = 0;
    uint64_t gpuUnavailable = 0;
    uint64_t memorySamples = 0;
    uint64_t processMemorySamples = 0;
    uint64_t observedResidentBytes = 0;
    uint64_t observedGpuAllocationBytes = 0;
    uint64_t observedArenaReservedBytes = 0;

    [[nodiscard]] PerformanceSessionStatus snapshot() const
    {
        std::lock_guard lock(mutex);
        PerformanceSessionStatus result = state;
        result.queueDepth = queue.size();
        return result;
    }

    void fail(std::string message)
    {
        std::lock_guard lock(mutex);
        state.writeFailed = true;
        state.complete = false;
        if (state.error.empty()) {
            state.error = std::move(message);
        }
    }

    bool enqueue(Record&& record) noexcept
    {
        try {
            std::lock_guard lock(mutex);
            if (!state.active || stopping) {
                return false;
            }
            SessionRecordCounts& counts = recordCounts(state, record.index());
            if (state.writeFailed || queue.size() >= queueCapacity) {
                ++counts.dropped;
                return false;
            }
            queue.push_back(std::move(record));
            ++counts.accepted;
            available.notify_one();
            return true;
        } catch (...) {
            // Allocation failure is observable as dropped data, never a frame stall.
            std::lock_guard lock(mutex);
            ++recordCounts(state, record.index()).dropped;
            return false;
        }
    }

    void recordAllocationDrop(std::size_t index) noexcept
    {
        std::lock_guard lock(mutex);
        if (state.active && !stopping) {
            ++recordCounts(state, index).dropped;
        }
    }

    void writeManifest()
    {
        const PerformanceSessionStatus current = snapshot();
        std::ofstream out;
        const auto temporary = directory / "manifest.json.tmp";
        initializeStream(out, temporary);
        out << "{\n\"schema\":\"sokoban.performance.session\",\"schema_version\":"
            << schemaVersion << ",\n\"start_unix_ms\":" << startUnixMilliseconds
            << ",\"target_frame_ms\":" << metadata.targetFrameMilliseconds
            << ",\n\"complete\":" << (current.complete ? "true" : "false")
            << ",\"write_failed\":" << (current.writeFailed ? "true" : "false")
            << ",\"error\":";
        jsonString(out, current.error);
        out << ",\n\"queue_capacity_records\":" << queueCapacity
            << ",\"invalid_metric_values\":" << current.invalidMetrics
            << ",\n\"records\":{\"frames\":";
        writeCounts(out, current.frames);
        out << ",\"gpu_frames\":";
        writeCounts(out, current.gpuFrames);
        out << ",\"events\":";
        writeCounts(out, current.events);
        out << ",\"memory_samples\":";
        writeCounts(out, current.memorySamples);
        out << "},\n\"metadata\":[";
        for (std::size_t index = 0; index < metadata.fields.size(); ++index) {
            if (index != 0) {
                out << ',';
            }
            out << "{\"key\":";
            jsonString(out, metadata.fields[index].first);
            out << ",\"value\":";
            jsonString(out, metadata.fields[index].second);
            out << '}';
        }
        out << "],\n\"gpu_phases\":[";
        for (std::size_t index = 0; index < gpuFramePhaseCount; ++index) {
            if (index != 0) {
                out << ',';
            }
            out << "{\"index\":" << index << ",\"name\":";
            jsonString(out, gpuFramePhases[index].name);
            out << ",\"parent_index\":" << gpuFramePhases[index].parentIndex << '}';
        }
        out << "],\n\"semantics\":{"
               "\"frame_ids\":\"Application frame IDs; gpu_frame rows arrive later and retain the submitted frame ID.\","
               "\"timings\":\"Milliseconds; null means unavailable. CPU phases are per-frame latest values, never rolling averages.\","
               "\"application\":\"Includes waits and profiler, excludes frame pacing and session recording.\","
               "\"interval\":\"Start-to-start interval ending at frame_id; interval_frame_id identifies its preceding frame.\","
               "\"recorder_collection\":\"Current snapshot/collection CPU cost; excludes final enqueue and background writer.\","
               "\"gpu_phases\":\"Nested inclusive regions overlap. Do not add parent and child times. Unexecuted and unavailable phases differ. GPU frame includes work outside named phases.\","
               "\"memory\":\"Low-rate samples in bytes; process and GPU lifetime peaks can predate capture. Arena reservations are already included in process memory.\","
               "\"summary\":\"Whole session, successfully written rows only. Bounded 0.125 ms histogram; quantiles are bucket upper bounds below 511.875 ms, overflow uses exact observed maximum.\","
               "\"integrity\":\"complete requires clean stop, successful flushes and no queue drops. Written counts are provisional if a later flush fails.\"}}\n";
        out.flush();
        if (!out) {
            throw std::runtime_error("Could not flush performance manifest");
        }
        out.close();
        if (!out) {
            throw std::runtime_error("Could not close performance manifest");
        }
        // Preserve the initial incomplete manifest if the final write fails.
        atomicFile::replace(directory / "manifest.json", temporary);
    }

    void writeFrame(const SessionFrame& frame, uint64_t& invalid)
    {
        frames << "{\"type\":\"frame\",\"frame_id\":" << frame.frameId
               << ",\"interval_frame_id\":" << frame.intervalFrameId
               << ",\"elapsed_s\":";
        jsonMetric(frames, frame.elapsedSeconds, invalid);
        frames << ",\"level\":" << frame.level << ",\"screen\":" << frame.screen
               << ",\"context\":";
        jsonString(frames, frame.context);
        frames << ",\"context_truncated\":" << (frame.contextTruncated ? "true" : "false")
               << ",\"timings_ms\":{";
        for (std::size_t index = 0; index < applicationTimings.size(); ++index) {
            if (index != 0) {
                frames << ',';
            }
            jsonString(frames, applicationTimings[index].name);
            frames << ':';
            jsonMetric(frames, frame.*applicationTimings[index].value, invalid);
        }
        frames << "},\"cpu_phases_ms\":{";
        for (std::size_t index = 0; index < cpuPhases.size(); ++index) {
            if (index != 0) {
                frames << ',';
            }
            jsonString(frames, cpuPhases[index].name);
            frames << ':';
            const auto& phase = frame.stats.*cpuPhases[index].value;
            jsonMetric(frames, phase.available ? phase.latestMilliseconds : -1.0, invalid);
        }
        frames << "},\"workload\":{\"renderer_frame_id\":" << frame.stats.frameIndex;
#define SESSION_COUNT(name) frames << ",\"" #name "\":" << frame.stats.name
        SESSION_COUNT(drawCalls);
        SESSION_COUNT(triangles);
        SESSION_COUNT(vertices);
        SESSION_COUNT(pipelineBinds);
        SESSION_COUNT(renderPasses);
        SESSION_COUNT(imageBarriers);
        SESSION_COUNT(scenePreparations);
        SESSION_COUNT(preparedModels);
        SESSION_COUNT(unavailableModels);
        SESSION_COUNT(preparedIsoFaces);
        SESSION_COUNT(preparedShadowFaces);
        SESSION_COUNT(preparedParticles);
        SESSION_COUNT(particleDrawCalls);
        SESSION_COUNT(preparedWaterFaces);
        SESSION_COUNT(preparedEnergyFaces);
        SESSION_COUNT(preparedEnergyModels);
        SESSION_COUNT(preparedBlurModels);
        SESSION_COUNT(persistentRenderables);
        SESSION_COUNT(visibleRenderables);
        SESSION_COUNT(culledRenderables);
        SESSION_COUNT(reusedRenderableBounds);
        SESSION_COUNT(rebuiltRenderableBounds);
        SESSION_COUNT(pointShadowCubeFacesRendered);
        SESSION_COUNT(pointShadowCubeFacesReused);
        SESSION_COUNT(pointShadowFacesCulled);
        SESSION_COUNT(pointShadowModelsCulled);
        SESSION_COUNT(assetPublications);
        SESSION_COUNT(assetPublicationFrames);
        SESSION_COUNT(textureUploadSubmissions);
        SESSION_COUNT(textureUploadCompletions);
        SESSION_COUNT(textureUploadsInFlight);
        SESSION_COUNT(recorderScratchGrowths);
        SESSION_COUNT(recorderScratchCapacityBytes);
        SESSION_COUNT(pipelineRebuilds);
        SESSION_COUNT(swapchainRecreations);
        SESSION_COUNT(swapchainRecreationDeferrals);
        SESSION_COUNT(renderResourceReconfigurations);
        SESSION_COUNT(presentQueueRetirementWaits);
        SESSION_COUNT(retiredRenderResourceSets);
        SESSION_COUNT(swapchainWidth);
        SESSION_COUNT(swapchainHeight);
        SESSION_COUNT(renderWidth);
        SESSION_COUNT(renderHeight);
        SESSION_COUNT(renderScalePercent);
        SESSION_COUNT(activeSamples);
        SESSION_COUNT(atmosphereMediaCount);
        SESSION_COUNT(atmosphereCompositePixels);
        SESSION_COUNT(atmosphereUnscissoredPixels);
        SESSION_COUNT(groundChunkUploads);
        SESSION_COUNT(groundChunkCacheRebuilds);
        SESSION_COUNT(groundRimSurfaceCacheRebuilds);
        SESSION_COUNT(waterCellCacheRebuilds);
#undef SESSION_COUNT
        frames << "},\"gpu_timestamps_supported\":"
               << (frame.stats.gpuTimestampsSupported ? "true" : "false")
               << ",\"fifo_presentation\":"
               << (frame.stats.fifoPresentationEnabled ? "true" : "false")
               << "}\n";
    }

    void writeGpuFrame(const GpuFrameSample& sample, uint64_t& invalid)
    {
        frames << "{\"type\":\"gpu_frame\",\"frame_id\":" << sample.frameId
               << ",\"available\":" << (sample.available ? "true" : "false")
               << ",\"frame_ms\":";
        jsonMetric(frames, sample.available ? sample.frameMilliseconds : -1.0, invalid);
        frames << ",\"phases\":[";
        for (std::size_t index = 0; index < gpuFramePhaseCount; ++index) {
            if (index != 0) {
                frames << ',';
            }
            const uint64_t mask = uint64_t { 1 } << index;
            const bool executed = (sample.executedPhaseMask & mask) != 0;
            const bool phaseAvailable = executed &&
                (sample.availablePhaseMask & mask) != 0;
            frames << "{\"index\":" << index
                   << ",\"executed\":" << (executed ? "true" : "false")
                   << ",\"available\":" << (phaseAvailable ? "true" : "false")
                   << ",\"ms\":";
            jsonMetric(frames, phaseAvailable ? sample.phaseMilliseconds[index] : -1.0, invalid);
            frames << '}';
        }
        frames << "]}\n";
    }

    void writeEvent(const SessionEvent& event, uint64_t& invalid)
    {
        events << "{\"type\":\"event\",\"frame_id\":" << event.frameId
               << ",\"elapsed_s\":";
        jsonMetric(events, event.elapsedSeconds, invalid);
        events << ",\"kind\":";
        jsonString(events, event.kind);
        events << ",\"detail\":";
        jsonString(events, event.detail);
        events << ",\"truncated\":" << (event.truncated ? "true" : "false") << "}\n";
    }

    void writeMemory(const SessionMemory& sample, uint64_t& invalid)
    {
        events << "{\"type\":\"memory\",\"frame_id\":" << sample.frameId
               << ",\"elapsed_s\":";
        jsonMetric(events, sample.elapsedSeconds, invalid);
        events << ",\"process_memory_available\":"
               << (sample.stats.processMemoryAvailable ? "true" : "false")
               << ",\"bytes\":{\"memory_sample_index\":" << sample.stats.memorySampleIndex;
#define SESSION_MEMORY(name) events << ",\"" #name "\":" << sample.stats.name
        SESSION_MEMORY(processResidentBytes);
        SESSION_MEMORY(processPeakResidentBytes);
        SESSION_MEMORY(processPrivateBytes);
        SESSION_MEMORY(frameArenaReservedBytes);
        SESSION_MEMORY(frameArenaPeakReservedBytes);
        SESSION_MEMORY(gpuMemoryAllocationBytes);
        SESSION_MEMORY(gpuMemoryBlockBytes);
        SESSION_MEMORY(gpuMemoryPeakAllocationBytes);
        SESSION_MEMORY(gpuMemoryTotalAllocatedBytes);
        SESSION_MEMORY(gpuMemoryTotalFreedBytes);
        SESSION_MEMORY(gpuImageBytes);
        SESSION_MEMORY(gpuBufferBytes);
        SESSION_MEMORY(geometryArenaUsedBytes);
        SESSION_MEMORY(geometryArenaReservedBytes);
        SESSION_MEMORY(gpuDeviceLocalBytes);
        SESSION_MEMORY(gpuHostVisibleBytes);
#undef SESSION_MEMORY
        events << "},\"gpu_lifetime_allocations\":" << sample.stats.gpuLifetimeAllocations
               << ",\"gpu_lifetime_frees\":" << sample.stats.gpuLifetimeFrees
               << ",\"gpu_heaps\":[";
        const auto heapCount = std::min<std::size_t>(sample.stats.gpuMemoryHeapCount,
            sample.stats.gpuMemoryHeaps.size());
        for (std::size_t index = 0; index < heapCount; ++index) {
            if (index != 0) {
                events << ',';
            }
            const auto& heap = sample.stats.gpuMemoryHeaps[index];
            events << "{\"index\":" << index
                   << ",\"device_local\":" << (heap.deviceLocal ? "true" : "false")
                   << ",\"allocation_bytes\":" << heap.allocationBytes
                   << ",\"block_bytes\":" << heap.blockBytes
                   << ",\"usage_bytes\":" << heap.usageBytes
                   << ",\"budget_bytes\":" << heap.budgetBytes << '}';
        }
        events << "]}\n";
    }

    void summarize(const SessionFrame& frame)
    {
        for (std::size_t index = 0; index < applicationTimings.size(); ++index) {
            applicationDistributions[index].record(frame.*applicationTimings[index].value,
                metadata.targetFrameMilliseconds);
        }
        for (std::size_t index = 0; index < cpuPhases.size(); ++index) {
            const auto& phase = frame.stats.*cpuPhases[index].value;
            if (phase.available) {
                cpuDistributions[index].record(phase.latestMilliseconds,
                    metadata.targetFrameMilliseconds);
            }
        }
        if (!validMetric(frame.applicationMilliseconds)) {
            return;
        }
        const auto end = worstFrames.begin() + static_cast<std::ptrdiff_t>(worstFrameCount);
        const auto position = std::find_if(worstFrames.begin(), end,
            [&](const WorstFrame& item) { return frame.applicationMilliseconds > item.milliseconds; });
        if (position == end && worstFrameCount == worstFrameCapacity) {
            return;
        }
        const auto offset = static_cast<std::size_t>(position - worstFrames.begin());
        worstFrameCount = std::min(worstFrameCount + 1, worstFrameCapacity);
        for (std::size_t index = worstFrameCount - 1; index > offset; --index) {
            worstFrames[index] = std::move(worstFrames[index - 1]);
        }
        worstFrames[offset] = { frame.frameId, frame.applicationMilliseconds,
            frame.level, frame.screen };
    }

    void summarize(const GpuFrameSample& sample)
    {
        if (!sample.available) {
            ++gpuUnavailable;
        } else {
            gpuDistribution.record(sample.frameMilliseconds, metadata.targetFrameMilliseconds);
        }
        for (std::size_t index = 0; index < gpuFramePhaseCount; ++index) {
            const uint64_t mask = uint64_t { 1 } << index;
            if ((sample.availablePhaseMask & sample.executedPhaseMask & mask) != 0) {
                gpuPhaseDistributions[index].record(sample.phaseMilliseconds[index],
                    metadata.targetFrameMilliseconds);
            }
        }
    }

    void summarize(const SessionMemory& sample)
    {
        ++memorySamples;
        if (sample.stats.processMemoryAvailable) {
            ++processMemorySamples;
            observedResidentBytes = std::max(observedResidentBytes, sample.stats.processResidentBytes);
        }
        observedGpuAllocationBytes = std::max(observedGpuAllocationBytes, sample.stats.gpuMemoryAllocationBytes);
        observedArenaReservedBytes = std::max(observedArenaReservedBytes, sample.stats.frameArenaReservedBytes);
    }

    static void summarize(const SessionEvent&) {}

    void run() noexcept
    {
        while (true) {
            Record record;
            bool alreadyFailed = false;
            {
                std::unique_lock lock(mutex);
                available.wait(lock, [&] { return stopping || !queue.empty(); });
                if (queue.empty()) {
                    break;
                }
                record = std::move(queue.front());
                queue.pop_front();
                alreadyFailed = state.writeFailed;
            }
            bool succeeded = false;
            uint64_t invalid = 0;
            if (!alreadyFailed) {
                try {
                    std::visit([&](const auto& item) {
                        using Item = std::decay_t<decltype(item)>;
                        if constexpr (std::is_same_v<Item, SessionFrame>) {
                            writeFrame(item, invalid);
                        } else if constexpr (std::is_same_v<Item, GpuFrameSample>) {
                            writeGpuFrame(item, invalid);
                        } else if constexpr (std::is_same_v<Item, SessionEvent>) {
                            writeEvent(item, invalid);
                        } else {
                            writeMemory(item, invalid);
                        }
                    }, record);
                    if (!frames || !events) {
                        throw std::runtime_error("Performance record write failed");
                    }
                    std::visit([&](const auto& item) { summarize(item); }, record);
                    succeeded = true;
                } catch (const std::exception& exception) {
                    fail(exception.what());
                } catch (...) {
                    fail("Unknown performance record write failure");
                }
            }
            {
                std::lock_guard lock(mutex);
                SessionRecordCounts& counts = recordCounts(state, record.index());
                if (succeeded) {
                    ++counts.written;
                } else {
                    ++counts.failed;
                }
                state.invalidMetrics += invalid;
            }
        }
    }

    static void distributionRow(std::ostream& out, std::string_view name,
        const Distribution& value)
    {
        if (value.count == 0) {
            return;
        }
        out << "| " << name << " | " << value.count << " | " << value.mean
            << " | " << value.minimum << " | " << value.quantile(0.50)
            << " | " << value.quantile(0.95) << " | " << value.quantile(0.99)
            << " | " << value.maximum << " | " << value.overBudget << " |\n";
    }

    void writeSummary()
    {
        const auto current = snapshot();
        std::ofstream out;
        initializeStream(out, directory / "summary.md");
        out << std::fixed << std::setprecision(3)
            << "# Gameplay performance session\n\n"
            << "- Schema version: " << schemaVersion
            << "\n- Capture: " << (current.complete ? "complete" : "incomplete")
            << "\n- Target frame budget: " << metadata.targetFrameMilliseconds << " ms\n"
            << "- Invalid nonfinite values serialized as null: " << current.invalidMetrics << "\n\n"
            << "| Record | Accepted | Written | Dropped | Failed |\n"
            << "|---|---:|---:|---:|---:|\n";
        const auto countRow = [&](std::string_view name, const SessionRecordCounts& counts) {
            out << "| " << name << " | " << counts.accepted << " | " << counts.written
                << " | " << counts.dropped << " | " << counts.failed << " |\n";
        };
        countRow("CPU frames", current.frames);
        countRow("GPU frames", current.gpuFrames);
        countRow("Events", current.events);
        countRow("Memory samples", current.memorySamples);
        out << "\nCPU rows and GPU rows are asynchronous streams joined by application frame ID. "
               "Their counts can differ because timestamps are unsupported, pending, unavailable, "
               "or dropped. Missing GPU rows are never zero-cost frames. "
            << gpuUnavailable << " written GPU rows explicitly have unavailable timestamps.\n\n"
            << "All distributions cover successfully written rows across this entire capture; "
               "no rolling-window averages are reused. Quantiles are approximate upper bounds "
               "from bounded 0.125 ms buckets below 511.875 ms. Overflow quantiles use the "
               "observed maximum. Minima, maxima, means and over-budget counts are exact for "
               "valid written samples. Nested CPU/GPU phases overlap and must not be added.\n\n"
            << "| Timing (ms) | Samples | Mean | Min | Approx p50 | Approx p95 | Approx p99 | Max | Over budget |\n"
            << "|---|---:|---:|---:|---:|---:|---:|---:|---:|\n";
        for (std::size_t index = 0; index < applicationTimings.size(); ++index) {
            distributionRow(out, applicationTimings[index].name, applicationDistributions[index]);
        }
        for (std::size_t index = 0; index < cpuPhases.size(); ++index) {
            distributionRow(out, cpuPhases[index].name, cpuDistributions[index]);
        }
        distributionRow(out, "gpu_frame", gpuDistribution);
        for (std::size_t index = 0; index < gpuFramePhaseCount; ++index) {
            distributionRow(out, gpuFramePhases[index].name, gpuPhaseDistributions[index]);
        }
        out << "\n## Slowest application frames\n\n"
            << "At most " << worstFrameCapacity << " retained; see frames.jsonl for all written rows. "
               "Application time excludes pacing and session recording.\n\n"
            << "| Frame ID | Application ms | Level | Screen |\n|---|---:|---:|---:|\n";
        for (std::size_t index = 0; index < worstFrameCount; ++index) {
            const auto& frame = worstFrames[index];
            out << "| " << frame.frameId << " | " << frame.milliseconds << " | "
                << frame.level << " | " << frame.screen << " |\n";
        }
        out << "\n## Memory\n\n"
            << "- Written low-rate samples: " << memorySamples
            << "\n- Maximum observed resident bytes: ";
        if (processMemorySamples != 0) {
            out << observedResidentBytes;
        } else {
            out << "unavailable";
        }
        out << "\n- Maximum observed GPU allocation bytes: " << observedGpuAllocationBytes
            << "\n- Maximum observed CPU arena reservation bytes: " << observedArenaReservedBytes
            << "\n\nLow-rate sampled maxima can miss short peaks. Process/GPU lifetime peak "
               "fields in events.jsonl may include activity before capture. Arena reservations "
               "are included in process memory and exclude allocator overhead.\n";
        if (!current.error.empty()) {
            out << "\nWrite error: ";
            jsonString(out, current.error);
            out << "\nWritten counts may be provisional after a flush failure.\n";
        }
        out.flush();
        if (!out) {
            throw std::runtime_error("Could not flush performance summary");
        }
    }
};

PerformanceSessionRecorder::PerformanceSessionRecorder(std::size_t queueCapacity)
    : impl_(std::make_unique<Impl>(queueCapacity))
{
}

PerformanceSessionRecorder::~PerformanceSessionRecorder()
{
    stop(false);
}

bool PerformanceSessionRecorder::start(const std::filesystem::path& root,
    const SessionMetadata& metadata, std::string* error) noexcept
{
    if (active()) {
        if (error != nullptr) {
            *error = "A performance session is already active";
        }
        return false;
    }
    try {
        if (root.empty() || !validMetric(metadata.targetFrameMilliseconds) ||
            metadata.targetFrameMilliseconds == 0.0) {
            throw std::invalid_argument("A session needs an output root and positive finite frame budget");
        }
        if (metadata.fields.size() > 128) {
            throw std::invalid_argument("Performance metadata exceeds 128 fields");
        }
        for (const auto& field : metadata.fields) {
            if (field.first.size() > 128 || field.second.size() > 4096) {
                throw std::invalid_argument("Performance metadata field exceeds its size limit");
            }
        }
        const std::size_t capacity = impl_->queueCapacity;
        impl_ = std::make_unique<Impl>(capacity);
        impl_->metadata = metadata;
        const auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        impl_->startUnixMilliseconds = timestamp;
        std::filesystem::create_directories(root);
        static std::atomic<uint64_t> serial { 0 };
        for (std::size_t attempt = 0; attempt < 1000; ++attempt) {
            const auto candidate = root / ("session-" + std::to_string(timestamp) + "-" +
                std::to_string(serial.fetch_add(1, std::memory_order_relaxed)));
            if (std::filesystem::create_directory(candidate)) {
                impl_->directory = std::filesystem::absolute(candidate);
                break;
            }
        }
        if (impl_->directory.empty()) {
            throw std::runtime_error("Could not reserve a unique performance session directory");
        }
        initializeStream(impl_->frames, impl_->directory / "frames.jsonl");
        initializeStream(impl_->events, impl_->directory / "events.jsonl");
        impl_->writeManifest();
        {
            std::lock_guard lock(impl_->mutex);
            impl_->state.active = true;
        }
        impl_->worker = std::thread([this] { impl_->run(); });
        if (error != nullptr) {
            error->clear();
        }
        return true;
    } catch (const std::exception& exception) {
        impl_->fail(exception.what());
        {
            std::lock_guard lock(impl_->mutex);
            impl_->state.active = false;
        }
        if (error != nullptr) {
            *error = exception.what();
        }
        return false;
    } catch (...) {
        impl_->fail("Unknown performance session startup failure");
        if (error != nullptr) {
            *error = "Unknown performance session startup failure";
        }
        return false;
    }
}

bool PerformanceSessionRecorder::recordFrame(const SessionFrame& frame) noexcept
{
    try {
        SessionFrame bounded = frame;
        bounded.contextTruncated = frame.contextTruncated || frame.context.size() > maximumContextBytes;
        bounded.context.resize(std::min(bounded.context.size(), maximumContextBytes));
        return impl_->enqueue(Record { std::move(bounded) });
    } catch (...) {
        impl_->recordAllocationDrop(0);
        return false;
    }
}

bool PerformanceSessionRecorder::recordGpuFrame(const GpuFrameSample& frame) noexcept
{
    return impl_->enqueue(Record { frame });
}

bool PerformanceSessionRecorder::recordEvent(uint64_t frameId, std::string_view kind,
    std::string_view detail, double elapsedSeconds) noexcept
{
    try {
        SessionEvent event {
            frameId, elapsedSeconds,
            std::string(kind.substr(0, maximumEventKindBytes)),
            std::string(detail.substr(0, maximumEventDetailBytes)),
            kind.size() > maximumEventKindBytes || detail.size() > maximumEventDetailBytes,
        };
        return impl_->enqueue(Record { std::move(event) });
    } catch (...) {
        impl_->recordAllocationDrop(2);
        return false;
    }
}

bool PerformanceSessionRecorder::recordMemory(const SessionMemory& sample) noexcept
{
    return impl_->enqueue(Record { sample });
}

void PerformanceSessionRecorder::stop(bool complete) noexcept
{
    if (!active()) {
        return;
    }
    {
        std::lock_guard lock(impl_->mutex);
        impl_->stopping = true;
    }
    impl_->available.notify_one();
    if (impl_->worker.joinable()) {
        impl_->worker.join();
    }
    impl_->frames.flush();
    impl_->events.flush();
    if (!impl_->frames || !impl_->events) {
        impl_->fail("Could not flush performance frame/event streams");
    }
    impl_->frames.close();
    impl_->events.close();
    if (impl_->frames.fail() || impl_->events.fail()) {
        impl_->fail("Could not close performance frame/event streams");
    }
    {
        std::lock_guard lock(impl_->mutex);
        impl_->state.active = false;
        impl_->state.complete = complete && !impl_->state.writeFailed && droppedCount(impl_->state) == 0;
    }
    try {
        impl_->writeSummary();
    } catch (const std::exception& exception) {
        impl_->fail(exception.what());
    } catch (...) {
        impl_->fail("Unknown performance summary write failure");
    }
    try {
        impl_->writeManifest();
    } catch (const std::exception& exception) {
        impl_->fail(exception.what());
    } catch (...) {
        impl_->fail("Unknown performance manifest write failure");
    }
}

bool PerformanceSessionRecorder::active() const noexcept
{
    std::lock_guard lock(impl_->mutex);
    return impl_->state.active;
}

PerformanceSessionStatus PerformanceSessionRecorder::status() const
{
    return impl_->snapshot();
}

std::filesystem::path PerformanceSessionRecorder::outputDirectory() const
{
    std::lock_guard lock(impl_->mutex);
    return impl_->directory;
}

} // namespace sokoban
