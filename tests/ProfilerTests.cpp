#include "TestHarness.hpp"

#include "engine/Profiler.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>

namespace {

void waitBriefly()
{
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

void testNestedScopesAndHotPaths()
{
    sokoban::CpuProfiler& profiler = sokoban::CpuProfiler::instance();
    profiler.setEnabled(true);
    profiler.setPaused(false);
    profiler.clearCapture();
    profiler.setCurrentThreadName("Profiler test");
    profiler.beginFrame(42);
    {
        sokoban::CpuProfileScope outer("Outer");
        waitBriefly();
        {
            sokoban::CpuProfileScope inner("Inner");
            waitBriefly();
        }
    }
    profiler.endFrame();

    const sokoban::CpuProfileFrame frame = profiler.latestFrame();
    CHECK_MESSAGE(frame.frameIndex == 42, "retains the frame identity");
    CHECK_MESSAGE(frame.events.size() == 2, "captures nested events");
    CHECK_MESSAGE(frame.hotPaths.size() == 2, "aggregates both scope names");
    const auto outer = std::ranges::find_if(
        frame.events,
        [](const sokoban::CpuProfileEvent& event) {
            return event.name == "Outer";
        });
    const auto inner = std::ranges::find_if(
        frame.events,
        [](const sokoban::CpuProfileEvent& event) {
            return event.name == "Inner";
        });
    CHECK_MESSAGE(outer != frame.events.end(), "outer event is present");
    CHECK_MESSAGE(inner != frame.events.end(), "inner event is present");
    if (outer != frame.events.end() && inner != frame.events.end()) {
        CHECK_MESSAGE(outer->depth == 0, "outer scope has depth zero");
        CHECK_MESSAGE(inner->depth == 1, "inner scope has nested depth");
        CHECK_MESSAGE(
            outer->durationMilliseconds >= inner->durationMilliseconds,
            "outer duration includes inner duration");
    }
}

void testPauseAndBoundedHistory()
{
    sokoban::CpuProfiler& profiler = sokoban::CpuProfiler::instance();
    profiler.clearCapture();
    profiler.setPaused(true);
    profiler.beginFrame(1);
    profiler.endFrame();
    CHECK_MESSAGE(
        profiler.capturedFrames().empty(),
        "paused profiler does not append frames");
    profiler.setPaused(false);
    for (std::size_t index = 0;
         index < sokoban::CpuProfiler::capturedFrameCapacity + 3;
         ++index) {
        profiler.beginFrame(index + 1);
        profiler.endFrame();
    }
    const auto frames = profiler.capturedFrames();
    CHECK_MESSAGE(
        frames.size() == sokoban::CpuProfiler::capturedFrameCapacity,
        "capture history remains bounded");
    CHECK_MESSAGE(frames.front().frameIndex == 4, "history drops oldest frames");
}

void testBoundedExactSnapshot()
{
    TEST("exact CPU snapshots retain longest scopes and report unavailable capture");
    auto& profiler = sokoban::CpuProfiler::instance();
    profiler.setEnabled(true);
    profiler.setPaused(false);
    profiler.clearCapture();
    const std::string threadName = std::string(63, 't') + "\xf0\x9f\x98\x80";
    const std::string scopeName = "Effects." + std::string(119, 's') + "\xf0\x9f\x98\x80";
    profiler.setCurrentThreadName(threadName.c_str());
    profiler.beginFrame(7100);
    for (int index = 0; index < 4; ++index) {
        sokoban::CpuProfileScope small("Small");
    }
    {
        sokoban::CpuProfileScope longest(scopeName.c_str());
        waitBriefly();
    }
    profiler.endFrame();
    profiler.beginFrame(7101);
    profiler.endFrame();
    const auto snapshot = profiler.snapshotFrame(7100, 1);
    CHECK(snapshot.availability == sokoban::CpuProfileAvailability::available);
    CHECK(snapshot.frame.frameIndex == 7100);
    CHECK(snapshot.sourceEvents == 5 && snapshot.truncatedEvents == 4);
    CHECK(snapshot.frame.events.size() == 1);
    CHECK(snapshot.frame.hotPaths.empty());
    CHECK(snapshot.frame.events.front().name == scopeName.substr(0, 127));
    CHECK(snapshot.frame.events.front().originFrameIndex == 7100);
    CHECK(snapshot.effectScopeName == scopeName.substr(0, 127));
    CHECK(snapshot.effectScopeMaximumMilliseconds > 0.0);
    CHECK(snapshot.truncatedNames >= 2);
    CHECK(std::ranges::any_of(snapshot.frame.threads, [&](const auto& thread) {
        return thread.name == threadName.substr(0, 63);
    }));
    CHECK(profiler.snapshotFrame(7099).availability == sokoban::CpuProfileAvailability::notCaptured);
    profiler.setPaused(true);
    CHECK(profiler.snapshotFrame(7099).availability == sokoban::CpuProfileAvailability::paused);
    profiler.setPaused(false);
    profiler.setEnabled(false);
    CHECK(profiler.snapshotFrame(7099).availability == sokoban::CpuProfileAvailability::disabled);
    CHECK(profiler.snapshotFrame(7100).availability == sokoban::CpuProfileAvailability::disabled);
    profiler.setEnabled(true);
    profiler.beginFrame(7100);
    { sokoban::CpuProfileScope repeated("Fresh application"); }
    profiler.endFrame();
    const auto repeated = profiler.snapshotFrame(7100);
    CHECK(repeated.sourceEvents == 1);
    CHECK(repeated.frame.events.front().name == "Fresh application");
    profiler.setEnabled(false);
    profiler.beginFrame(7100);
    profiler.setEnabled(true); // Enabled by UI after this frame had begun.
    profiler.endFrame();
    CHECK(profiler.snapshotFrame(7100).availability == sokoban::CpuProfileAvailability::notCaptured);
}

void testCaptureEpochDropsPreviousApplicationScopes()
{
    TEST("capture epochs reject buffered and in-flight scopes from preceding applications");
    auto& profiler = sokoban::CpuProfiler::instance();
    profiler.setEnabled(true);
    profiler.setPaused(false);
    profiler.beginCaptureEpoch();
    profiler.beginFrame(8100);
    auto completedLate = std::make_unique<sokoban::CpuProfileScope>("Old buffered");
    profiler.endFrame();
    profiler.beginFrame(8101);
    auto stillRunning = std::make_unique<sokoban::CpuProfileScope>("Old in-flight");
    profiler.endFrame();
    completedLate.reset(); // Completion buffered after the last frame drain.
    profiler.beginCaptureEpoch();
    CHECK(profiler.capturedFrames().empty());
    profiler.beginFrame(1);
    {
        sokoban::CpuProfileScope outer("New outer");
        stillRunning.reset(); // Must not decrement the new epoch's depth.
        sokoban::CpuProfileScope inner("New inner");
    }
    profiler.endFrame();
    const auto snapshot = profiler.snapshotFrame(1);
    CHECK(snapshot.sourceEvents == 2);
    CHECK(std::ranges::none_of(snapshot.frame.events, [](const auto& event) { return event.name.starts_with("Old"); }));
    CHECK(std::ranges::any_of(snapshot.frame.events, [](const auto& event) { return event.name == "New outer" && event.depth == 0; }));
    CHECK(std::ranges::any_of(snapshot.frame.events, [](const auto& event) { return event.name == "New inner" && event.depth == 1; }));
    // Previously buffered frame IDs also cannot leak when the new app reaches them.
    profiler.beginFrame(8100);
    profiler.endFrame();
    CHECK(profiler.snapshotFrame(8100).sourceEvents == 0);
}

void testWorkerAndCrossFrameScopes()
{
    sokoban::CpuProfiler& profiler = sokoban::CpuProfiler::instance();
    profiler.clearCapture();
    profiler.beginFrame(500);
    std::thread worker([&] {
        profiler.setCurrentThreadName("Test worker");
        sokoban::CpuProfileScope scope("Worker scope");
        waitBriefly();
    });
    worker.join();
    auto crossing = std::make_unique<sokoban::CpuProfileScope>("Cross-frame");
    profiler.endFrame();

    const sokoban::CpuProfileFrame first = profiler.latestFrame();
    CHECK_MESSAGE(
        std::ranges::any_of(first.events, [](const auto& event) {
            return event.name == "Worker scope";
        }),
        "collects worker-thread scopes");
    CHECK_MESSAGE(
        std::ranges::any_of(first.threads, [](const auto& thread) {
            return thread.name == "Test worker";
        }),
        "retains worker-thread names");

    profiler.beginFrame(501);
    crossing.reset();
    profiler.endFrame();
    const sokoban::CpuProfileFrame second = profiler.latestFrame();
    CHECK_MESSAGE(
        std::ranges::any_of(second.events, [](const auto& event) {
            return event.name == "Cross-frame";
        }),
        "publishes a cross-frame scope when it completes");
}

class CommaDecimalPunctuation : public std::numpunct<char> {
protected:
    char do_decimal_point() const override { return ','; }
    char do_thousands_sep() const override { return '.'; }
    std::string do_grouping() const override { return "\3"; }
};

std::string traceEvent(const std::string& trace, std::string_view name)
{
    const std::size_t start = trace.find("{\"name\":\"" + std::string(name) + "\"");
    CHECK_MESSAGE(start != std::string::npos, "export retains the named trace event");
    return start == std::string::npos ? std::string {}
        : trace.substr(start, trace.find('\n', start) - start);
}

double traceNumber(const std::string& event, const std::string& name)
{
    const std::string key = "\"" + name + "\":";
    const std::size_t start = event.find(key);
    CHECK_MESSAGE(start != std::string::npos, "trace event retains its timing field");
    if (start == std::string::npos) {
        return 0.0;
    }
    std::istringstream input(event.substr(start + key.size()));
    input.imbue(std::locale::classic());
    double value = 0.0;
    input >> value;
    CHECK_MESSAGE(input && (input.peek() == ',' || input.peek() == '}'),
        "trace timing uses JSON numeric punctuation");
    return value;
}

void testTraceExportPreservesRelativeTimings()
{
    sokoban::CpuProfiler& profiler = sokoban::CpuProfiler::instance();
    profiler.clearCapture();
    profiler.beginFrame(10'001);
    auto crossing = std::make_unique<sokoban::CpuProfileScope>("Cross-frame export");
    waitBriefly();
    profiler.endFrame();
    // The crossing scope now predates the first retained frame. Its negative
    // offset must survive export rather than being clamped to the origin.
    profiler.clearCapture();
    profiler.beginFrame(10'002);
    {
        sokoban::CpuProfileScope scope("Precise event");
        waitBriefly();
    }
    crossing.reset();
    profiler.endFrame();
    profiler.beginFrame(10'003);
    {
        sokoban::CpuProfileScope scope("Later event");
        waitBriefly();
    }
    profiler.endFrame();
    const auto frames = profiler.capturedFrames();
    const auto path = std::filesystem::temp_directory_path() /
        ("sokoban-profiler-trace-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
    std::string error;
    const std::locale previous = std::locale::global(
        std::locale(std::locale::classic(), new CommaDecimalPunctuation));
    const bool exported = profiler.exportChromeTrace(path, &error);
    std::locale::global(previous);
    CHECK_MESSAGE(exported && error.empty(), "exports a CPU trace under a non-JSON locale");
    std::string trace;
    {
        std::ifstream input(path, std::ios::binary);
        trace.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    }
    std::error_code cleanupError;
    std::filesystem::remove(path, cleanupError);

    const int64_t origin = frames.front().traceStartMicroseconds;
    for (const auto& frame : frames) {
        const double frameStart = static_cast<double>(frame.traceStartMicroseconds - origin);
        const auto marker = traceEvent(trace, "Frame " + std::to_string(frame.frameIndex));
        CHECK_MESSAGE(traceNumber(marker, "ts") == frameStart,
            "all frame markers share a session-relative origin");
        CHECK_MESSAGE(std::abs(traceNumber(marker, "dur") -
            frame.durationMilliseconds * 1000.0) < 1e-9,
            "export preserves frame duration precision");
        for (const auto& event : frame.events) {
            const auto exportedEvent = traceEvent(trace, event.name);
            CHECK_MESSAGE(std::abs(traceNumber(exportedEvent, "ts") -
                (frameStart + event.startMilliseconds * 1000.0)) < 1e-9,
                "export preserves event offsets without rounding the clock epoch");
            CHECK_MESSAGE(std::abs(traceNumber(exportedEvent, "dur") -
                event.durationMilliseconds * 1000.0) < 1e-9,
                "export preserves short scope duration precision");
        }
    }
    CHECK_MESSAGE(traceNumber(traceEvent(trace, "Cross-frame export"), "ts") < 0.0,
        "export retains a scope starting before the first captured frame");
    CHECK_MESSAGE(traceNumber(traceEvent(trace, "Later event"), "ts") >
        traceNumber(traceEvent(trace, "Precise event"), "ts"),
        "export retains distinct scope start times across frames");
}

} // namespace

int main()
{
    testNestedScopesAndHotPaths();
    testPauseAndBoundedHistory();
    testBoundedExactSnapshot();
    testCaptureEpochDropsPreviousApplicationScopes();
    testWorkerAndCrossFrameScopes();
    testTraceExportPreservesRelativeTimings();
    if (failures == 0) {
        std::cout << "ProfilerTests: passed\n";
        return 0;
    }
    return 1;
}
