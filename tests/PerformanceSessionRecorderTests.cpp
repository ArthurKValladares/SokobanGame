#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/PerformanceSessionRecorder.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace {

using Json = nlohmann::json;

std::string readText(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Cannot read test artifact " + path.string());
    }
    return { std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
}

Json readJson(const std::filesystem::path& path)
{
    return Json::parse(readText(path));
}

std::vector<Json> readLines(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    std::vector<Json> rows;
    std::string line;
    while (std::getline(input, line)) {
        rows.push_back(Json::parse(line));
    }
    return rows;
}

sokoban::CpuProfileSnapshot cpuSnapshot(uint64_t frameId, std::size_t events = 1)
{
    sokoban::CpuProfileSnapshot snapshot;
    snapshot.availability = sokoban::CpuProfileAvailability::available;
    snapshot.sourceEvents = events;
    snapshot.frame.frameIndex = frameId;
    snapshot.frame.durationMilliseconds = 3.0;
    snapshot.frame.traceStartMicroseconds = 9'000'000'000'000 + static_cast<int64_t>(frameId) * 1000;
    snapshot.frame.threads.push_back({ 0, "Test main" });
    for (std::size_t index = 0; index < events; ++index) {
        sokoban::CpuProfileEvent event;
        event.name = "Scope";
        event.startMilliseconds = -0.25;
        event.durationMilliseconds = 0.5;
        event.originFrameIndex = frameId > 1 ? frameId - 1 : frameId;
        snapshot.frame.events.push_back(std::move(event));
    }
    return snapshot;
}

void drainCpuSnapshots(sokoban::PerformanceSessionRecorder& recorder, uint64_t count)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (recorder.status().cpuFrames.written < count) {
        if (std::chrono::steady_clock::now() >= deadline) throw std::runtime_error("CPU snapshot writer did not drain");
        std::this_thread::yield();
    }
}

const Json& indexedFrame(const Json& index, uint64_t frameId)
{
    for (const auto& frame : index["cpu_frames"]) {
        if (frame["frame_id"] == frameId) return frame;
    }
    throw std::runtime_error("Missing expected outlier CPU frame " + std::to_string(frameId));
}

const Json& candidateFor(const Json& index, std::string_view metric, uint64_t frameId)
{
    for (const auto& candidate : index["candidates"]) {
        if (candidate["metric"] == std::string(metric) && candidate["frame_id"] == frameId) return candidate;
    }
    throw std::runtime_error("Missing expected outlier candidate " + std::to_string(frameId));
}

void testWholeSessionOutlierScopes()
{
    TEST("whole-session CPU/effect/interval/GPU outliers retain exact IDs and honest missing history");
    ScopedTestDirectory temporary("sokoban-performance-outliers");
    sokoban::PerformanceSessionRecorder recorder(8192);
    CHECK(recorder.start(temporary.path(), {}));
    for (uint64_t frameId = 1; frameId <= 500; ++frameId) {
        auto snapshot = cpuSnapshot(frameId);
        if (frameId == 100) {
            snapshot.sourceEvents = 10;
            snapshot.truncatedEvents = 9;
            snapshot.frame.droppedEvents = 2;
            snapshot.effectScopeMaximumMilliseconds = 20.0;
            snapshot.effectScopeName = "Effects.Flame update";
            snapshot.effectScopeOriginFrameIndex = 99;
        }
        if (frameId == 400) snapshot.availability = sokoban::CpuProfileAvailability::disabled;
        CHECK(recorder.recordCpuFrame(std::move(snapshot)));
        sokoban::SessionFrame frame;
        frame.frameId = frameId;
        frame.applicationMilliseconds = frameId == 10 ? 1000.0 : frameId == 400 ? 900.0 : 1.0;
        frame.intervalFrameId = frameId - 1;
        frame.frameIntervalMilliseconds = frameId == 300 ? 99.0 : -1.0;
        frame.effectsAvailable = frameId == 100;
        frame.effects.activeFlameJets = 3;
        frame.effects.emittedSmokeParticles = 7;
        CHECK(recorder.recordFrame(frame));
        if (frameId == 35 || frameId == 205 || frameId == 500) {
            sokoban::GpuFrameSample gpu;
            gpu.frameId = frameId == 35 ? 30 : frameId == 205 ? 200 : 13;
            gpu.available = frameId != 205;
            gpu.frameMilliseconds = frameId == 35 ? 20.0 : 19.0;
            if (frameId == 205) {
                gpu.executedPhaseMask = uint64_t { 1 } << 7;
                gpu.availablePhaseMask = gpu.executedPhaseMask;
                gpu.phaseMilliseconds[7] = 9.0;
            }
            CHECK(recorder.recordGpuFrame(gpu));
        }
        // Keep this deterministic without depending on disk/thread speed or
        // intentionally triggering the independent diagnostic queue limit.
        drainCpuSnapshots(recorder, frameId);
    }
    recorder.stop();
    CHECK(recorder.status().complete && !recorder.status().traceWriteFailed);
    const auto output = recorder.outputDirectory();
    const auto index = readJson(output / "outliers.json");
    CHECK(index["schema"] == "sokoban.performance.outliers");
    CHECK(indexedFrame(index, 10)["complete"] == true);
    CHECK(indexedFrame(index, 30)["trace_available"] == true);
    CHECK(indexedFrame(index, 13)["trace_available"] == false);
    CHECK(indexedFrame(index, 13)["status"] == "history_unavailable");
    CHECK(indexedFrame(index, 100)["complete"] == false);
    CHECK(indexedFrame(index, 100)["truncated_events"] == 9);
    CHECK(indexedFrame(index, 100)["dropped_events"] == 2);
    CHECK(indexedFrame(index, 400)["status"] == "disabled");
    CHECK(indexedFrame(index, 400)["trace_available"] == false);
    CHECK(candidateFor(index, "start_to_start_interval", 299)["row_frame_id"] == 300);
    CHECK(candidateFor(index, "gpu_frame", 30)["gpu_frame_ms"] == 20.0);
    CHECK(candidateFor(index, "gpu.scene_particles", 200)["gpu_frame_ms"].is_null());
    CHECK(candidateFor(index, "gpu.scene_particles", 200)["ms"] == 9.0);
    CHECK(candidateFor(index, "cpu_effect_scope_max", 100)["scope_name"] == "Effects.Flame update");
    CHECK(candidateFor(index, "cpu_effect_scope_max", 100)["scope_origin_frame_id"] == 99);
    CHECK(index["cpu_frames"].size() <= 120);
    const auto trace = readJson(output / "outliers.trace.json");
    bool oldSpike = false;
    bool originalWorkerFrame = false;
    for (const auto& event : trace["traceEvents"]) {
        if (event.value("cat", "") == "cpu") {
            CHECK(event["args"].contains("frame_id"));
            CHECK(event["args"].contains("origin_frame_id"));
            if (event["args"]["frame_id"] == 10) oldSpike = true;
            if (event["args"]["frame_id"] == 30 && event["args"]["origin_frame_id"] == 29) originalWorkerFrame = true;
        }
        CHECK(event.value("cat", "") != "gpu");
    }
    CHECK(oldSpike && originalWorkerFrame);
    const auto rows = readLines(output / "frames.jsonl");
    CHECK(rows.front()["effects"].is_null());
    bool effectCounts = false;
    for (const auto& row : rows) {
        if (row["type"] == "frame" && row["frame_id"] == 100) {
            effectCounts = row["effects"]["activeFlameJets"] == 3 && row["effects"]["emittedSmokeParticles"] == 7;
        }
    }
    CHECK(effectCounts);
}

void testOutlierCapsAndReplacement()
{
    TEST("outlier candidates replace old windows and global trace event cap is explicit");
    ScopedTestDirectory temporary("sokoban-performance-outlier-caps");
    sokoban::PerformanceSessionRecorder recorder(8192);
    CHECK(recorder.start(temporary.path(), {}));
    for (uint64_t frameId = 1; frameId <= 260; ++frameId) {
        CHECK(recorder.recordCpuFrame(cpuSnapshot(frameId, 1024)));
        sokoban::SessionFrame frame;
        frame.frameId = frameId;
        // Initial low-valued candidates must disappear as better ones arrive.
        frame.applicationMilliseconds = frameId % 10 == 0 && frameId <= 80 ? 100.0 + static_cast<double>(frameId) : 1.0;
        frame.intervalFrameId = frameId - 1;
        frame.frameIntervalMilliseconds = frameId > 100 && frameId <= 171 && frameId % 10 == 1 ? 50.0 : -1.0;
        CHECK(recorder.recordFrame(frame));
        if (frameId >= 190 && frameId <= 260 && frameId % 10 == 0) {
            sokoban::GpuFrameSample gpu;
            gpu.frameId = frameId;
            gpu.available = true;
            gpu.frameMilliseconds = 25.0;
            CHECK(recorder.recordGpuFrame(gpu));
        }
        drainCpuSnapshots(recorder, frameId);
    }
    recorder.stop();
    const auto index = readJson(recorder.outputDirectory() / "outliers.json");
    CHECK(index["cpu_frames"].size() <= 120);
    CHECK(index["candidates"].size() == 24);
    CHECK(std::ranges::none_of(index["cpu_frames"], [](const auto& frame) { return frame["frame_id"] == 1; }));
    std::size_t retainedEvents = 0;
    bool outputTruncation = false;
    for (const auto& frame : index["cpu_frames"]) {
        retainedEvents += frame["retained_events"].template get<std::size_t>();
        if (frame.contains("output_truncated_events") && frame["output_truncated_events"] != 0) {
            outputTruncation = true;
            CHECK(frame["complete"] == false);
        }
    }
    CHECK(retainedEvents == 65'536);
    CHECK(outputTruncation);
    const auto trace = readJson(recorder.outputDirectory() / "outliers.trace.json");
    const auto scopeCount = std::ranges::count_if(trace["traceEvents"], [](const auto& event) { return event.value("cat", "") == "cpu"; });
    CHECK(scopeCount == 65'536);
}

void testOptionalTraceFailure()
{
    TEST("optional trace artifact failure preserves numeric capture integrity");
    ScopedTestDirectory temporary("sokoban-performance-trace-error");
    sokoban::PerformanceSessionRecorder recorder;
    CHECK(recorder.start(temporary.path(), {}));
    CHECK(recorder.recordFrame({}));
    CHECK(std::filesystem::create_directory(recorder.outputDirectory() / "outliers.trace.json"));
    recorder.stop();
    CHECK(recorder.status().complete);
    CHECK(!recorder.status().writeFailed);
    CHECK(recorder.status().traceWriteFailed);
    CHECK(!recorder.status().traceError.empty());
    const auto manifest = readJson(recorder.outputDirectory() / "manifest.json");
    CHECK(manifest["complete"] == true);
    CHECK(manifest["outlier_diagnostics"]["write_failed"] == true);
}

void testFlushAndDelayedGpuCorrelation()
{
    TEST("stop flushes accepted records and delayed GPU IDs survive");
    ScopedTestDirectory temporary("sokoban-performance-session");
    sokoban::PerformanceSessionRecorder recorder;
    sokoban::SessionMetadata metadata;
    metadata.fields.emplace_back("build", "test-build");
    CHECK(recorder.start(temporary.path(), metadata));
    CHECK(recorder.active());
    const auto output = recorder.outputDirectory();
    CHECK(!readJson(output / "manifest.json")["complete"].get<bool>());

    sokoban::SessionFrame frame;
    frame.frameId = 71;
    frame.puzzle = 5;
    frame.overworldScreen = 3;
    frame.context = "gameplay";
    frame.applicationMilliseconds = 5.0;
    frame.stats.drawCalls = 25;
    frame.stats.commandRecordingTiming.available = true;
    frame.stats.commandRecordingTiming.latestMilliseconds = 1.25;
    frame.stats.commandRecordingTiming.averageMilliseconds = 99.0;
    CHECK(recorder.recordFrame(frame));
    frame.frameId = 72;
    frame.intervalFrameId = 71;
    frame.frameIntervalMilliseconds = 16.667;
    CHECK(recorder.recordFrame(frame));
    sokoban::GpuFrameSample gpu;
    gpu.frameId = 71;
    gpu.available = true;
    gpu.frameMilliseconds = 3.0;
    gpu.executedPhaseMask = 3;
    gpu.availablePhaseMask = 1;
    gpu.phaseMilliseconds[0] = 0.75;
    CHECK(recorder.recordGpuFrame(gpu));
    gpu.frameId = 72;
    gpu.available = false;
    // A missing whole-frame end query does not invalidate completed child pairs.
    CHECK(recorder.recordGpuFrame(gpu));
    CHECK(recorder.recordEvent(72, "marker", "after pushing", 1.0));
    sokoban::SessionMemory memory;
    memory.frameId = 72;
    memory.stats.processMemoryAvailable = true;
    memory.stats.processResidentBytes = 123456;
    memory.stats.gpuMemoryAllocationBytes = 654321;
    CHECK(recorder.recordMemory(memory));
    recorder.stop();
    recorder.stop();
    const auto status = recorder.status();
    CHECK(!status.active);
    CHECK(status.complete);
    CHECK(!status.writeFailed);
    CHECK(status.queueDepth == 0);
    CHECK(status.frames.accepted == 2 && status.frames.written == 2);
    CHECK(status.gpuFrames.written == 2 && status.events.written == 1);
    CHECK(status.memorySamples.written == 1);

    const auto rows = readLines(output / "frames.jsonl");
    CHECK(rows.size() == 4);
    CHECK(rows[0]["frame_id"] == 71);
    CHECK(rows[1]["frame_id"] == 72);
    CHECK(rows[2]["type"] == "gpu_frame");
    CHECK(rows[2]["frame_id"] == 71);
    CHECK(rows[0]["timings_ms"]["start_to_start_interval"].is_null());
    CHECK(rows[1]["interval_frame_id"] == 71);
    CHECK(rows[0]["cpu_phases_ms"]["command_recording"] == 1.25);
    CHECK(rows[0]["workload"]["drawCalls"] == 25);
    CHECK(rows[2]["phases"][0]["ms"] == 0.75);
    CHECK(rows[2]["phases"][1]["executed"] == true);
    CHECK(rows[2]["phases"][1]["available"] == false);
    CHECK(rows[2]["phases"][1]["ms"].is_null());
    CHECK(rows[2]["phases"][2]["executed"] == false);
    CHECK(rows[3]["available"] == false);
    CHECK(rows[3]["frame_ms"].is_null());
    CHECK(rows[3]["phases"][0]["available"] == true);
    CHECK(rows[3]["phases"][0]["ms"] == 0.75);
    const auto events = readLines(output / "events.jsonl");
    CHECK(events.size() == 2);
    CHECK(events[1]["bytes"]["processResidentBytes"] == 123456);
    const auto manifest = readJson(output / "manifest.json");
    CHECK(manifest["schema_version"] == 1);
    CHECK(manifest["complete"] == true);
    CHECK(manifest["gpu_phases"][2]["parent_index"] == 1);
    CHECK(manifest["records"]["frames"]["written"] == 2);
    CHECK(readText(output / "summary.md").find("123456") != std::string::npos);
    CHECK(readText(output / "summary.md").find("| shadows | 2 | 0.750 |") != std::string::npos);
}

void testJsonEscapingAndUnavailableValues()
{
    TEST("JSON escapes controls and converts unavailable metrics to null");
    ScopedTestDirectory temporary("sokoban-performance-json");
    sokoban::PerformanceSessionRecorder recorder;
    sokoban::SessionMetadata metadata;
    const std::string text = "quotes\" backslash\\ newline\n control\x01";
    metadata.fields.emplace_back(text, text);
    CHECK(recorder.start(temporary.path(), metadata));
    sokoban::SessionFrame frame;
    frame.frameId = 1;
    frame.context = text;
    frame.applicationMilliseconds = std::numeric_limits<double>::infinity();
    frame.updateMilliseconds = std::numeric_limits<double>::quiet_NaN();
    frame.rendererMilliseconds = -10.0;
    CHECK(recorder.recordFrame(frame));
    CHECK(recorder.recordEvent(1, text, text));
    CHECK(recorder.recordEvent(1, "long", std::string(4096, 'x')));
    CHECK(recorder.recordEvent(1, "utf8", std::string("\xc3\xa9 \xff", 4)));
    frame.context = std::string(255, 'x') + "\xc3\xa9";
    CHECK(recorder.recordFrame(frame));
    recorder.stop();
    const auto output = recorder.outputDirectory();
    const auto frames = readLines(output / "frames.jsonl");
    CHECK(frames[0]["context"] == text);
    CHECK(frames[0]["timings_ms"]["application"].is_null());
    CHECK(frames[0]["timings_ms"]["update"].is_null());
    CHECK(frames[0]["timings_ms"]["renderer"].is_null());
    CHECK(recorder.status().invalidMetrics == 4);
    CHECK(frames[1]["context_truncated"] == true);
    const auto events = readLines(output / "events.jsonl");
    CHECK(events[0]["kind"] == text);
    CHECK(events[0]["detail"] == text);
    CHECK(events[1]["truncated"] == true);
    CHECK(events[1]["detail"].get<std::string>().size() == 2048);
    CHECK(events[2]["detail"] == std::string("\xc3\xa9 \xef\xbf\xbd"));
    CHECK(readJson(output / "manifest.json")["metadata"][0]["value"] == text);
}

void testWholeSessionAndUniqueOutput()
{
    TEST("summaries cover the whole session and restart never overwrites it");
    ScopedTestDirectory temporary("sokoban-performance-full");
    sokoban::PerformanceSessionRecorder recorder;
    CHECK(recorder.start(temporary.path(), {}));
    const auto firstOutput = recorder.outputDirectory();
    for (uint64_t index = 0; index < 200; ++index) {
        sokoban::SessionFrame frame;
        frame.frameId = index + 1;
        frame.applicationMilliseconds = index < 100 ? 1.0 : 2.0;
        CHECK(recorder.recordFrame(frame));
    }
    recorder.stop();
    CHECK(recorder.status().frames.written == 200);
    const auto summary = readText(firstOutput / "summary.md");
    CHECK(summary.find("| application | 200 | 1.500 |") != std::string::npos);
    CHECK(summary.find("quantiles") != std::string::npos);
    CHECK(recorder.start(temporary.path(), {}));
    CHECK(firstOutput != recorder.outputDirectory());
    std::string error;
    CHECK(!recorder.start(temporary.path(), {}, &error));
    CHECK(!error.empty());
    recorder.stop();
    CHECK(readJson(firstOutput / "manifest.json")["records"]["frames"]["written"] == 200);
}

void testOverloadAndIncompleteCapture()
{
    TEST("bounded queue losses are explicit and cannot masquerade as a full capture");
    ScopedTestDirectory temporary("sokoban-performance-drops");
    sokoban::PerformanceSessionRecorder recorder(0);
    CHECK(recorder.start(temporary.path(), {}));
    CHECK(!recorder.recordFrame({}));
    CHECK(!recorder.recordGpuFrame({}));
    CHECK(!recorder.recordEvent(1, "marker", "test"));
    CHECK(!recorder.recordMemory({}));
    recorder.stop();
    const auto status = recorder.status();
    CHECK(status.queueDepth == 0 && status.queueCapacity == 0);
    CHECK(!status.complete && !status.writeFailed);
    CHECK(status.frames.dropped == 1 && status.gpuFrames.dropped == 1);
    CHECK(status.events.dropped == 1 && status.memorySamples.dropped == 1);
    CHECK(status.frames.accepted == 0 && status.frames.written == 0);
    CHECK(readLines(recorder.outputDirectory() / "frames.jsonl").empty());
    CHECK(readJson(recorder.outputDirectory() / "manifest.json")["complete"] == false);

    sokoban::PerformanceSessionRecorder interrupted;
    CHECK(interrupted.start(temporary.path(), {}));
    CHECK(interrupted.recordFrame({}));
    interrupted.stop(false);
    CHECK(!interrupted.status().complete);
    CHECK(interrupted.status().frames.written == 1);

    std::filesystem::path abandonedOutput;
    {
        sokoban::PerformanceSessionRecorder abandoned;
        CHECK(abandoned.start(temporary.path(), {}));
        abandonedOutput = abandoned.outputDirectory();
        CHECK(abandoned.recordFrame({}));
    }
    CHECK(readJson(abandonedOutput / "manifest.json")["complete"] == false);
    CHECK(readLines(abandonedOutput / "frames.jsonl").size() == 1);
}

void testWriteFailuresAreVisible()
{
    TEST("startup and final artifact failures remain visible");
    ScopedTestDirectory temporary("sokoban-performance-errors");
    const auto occupiedRoot = temporary.path() / "file";
    { std::ofstream file(occupiedRoot); file << "keep me"; }
    sokoban::PerformanceSessionRecorder recorder;
    std::string error;
    CHECK(!recorder.start(occupiedRoot, {}, &error));
    CHECK(!error.empty() && !recorder.active());
    CHECK(readText(occupiedRoot) == "keep me");
    CHECK(recorder.start(temporary.path(), {}));
    const auto output = recorder.outputDirectory();
    CHECK(recorder.recordFrame({}));
    // Summary is opened at stop: an occupied directory deterministically makes
    // this write fail without platform-specific device files or fault hooks.
    CHECK(std::filesystem::create_directory(output / "summary.md"));
    recorder.stop();
    CHECK(!recorder.active());
    CHECK(recorder.status().writeFailed);
    CHECK(!recorder.status().complete);
    CHECK(!recorder.status().error.empty());
    const auto manifest = readJson(output / "manifest.json");
    CHECK(manifest["write_failed"] == true);
    CHECK(manifest["complete"] == false);
    CHECK(readLines(output / "frames.jsonl").size() == 1);
}

} // namespace

int main()
{
    try {
        testFlushAndDelayedGpuCorrelation();
        testJsonEscapingAndUnavailableValues();
        testWholeSessionAndUniqueOutput();
        testOverloadAndIncompleteCapture();
        testWriteFailuresAreVisible();
        testWholeSessionOutlierScopes();
        testOutlierCapsAndReplacement();
        testOptionalTraceFailure();
    } catch (const std::exception& exception) {
        std::cerr << "Performance session test exception: " << exception.what() << '\n';
        return 1;
    }
    if (failures != 0) {
        return 1;
    }
    std::cout << "PerformanceSessionRecorderTests: passed\n";
    return 0;
}
