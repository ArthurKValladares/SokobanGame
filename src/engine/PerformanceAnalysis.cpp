#include "engine/PerformanceAnalysis.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <ostream>

namespace sokoban {
namespace {

constexpr double bytesPerMiB = 1024.0 * 1024.0;

double ratio(uint64_t part, uint64_t whole)
{
    return static_cast<double>(part) / static_cast<double>(whole);
}

double mebibytes(uint64_t bytes)
{
    return static_cast<double>(bytes) / bytesPerMiB;
}

double representative(const RenderPhaseTiming& timing)
{
    if (!timing.available) return 0.0;
    return timing.p95Milliseconds > 0.0 ? timing.p95Milliseconds : timing.latestMilliseconds;
}

// A frame-slot fence is also the renderer's normal GPU back-pressure point.
// Calling every such wait a CPU bottleneck sends optimization work toward
// deeper buffering, which can only move the wait and increase input latency.
// Model the steady-state wait from measured averages: GPU time minus the CPU
// work performed outside the fence. A close match means the fence is pacing
// submission behind real GPU work; a material excess remains actionable.
bool fenceWaitIsExpectedGpuBackPressure(const RenderStats& stats)
{
    if (!stats.cpuFrameTiming.available ||
        !stats.gpuFrameTiming.available ||
        !stats.frameFenceWaitTiming.available) {
        return false;
    }

    const double cpu = stats.cpuFrameTiming.averageMilliseconds;
    const double gpu = stats.gpuFrameTiming.averageMilliseconds;
    const double wait = stats.frameFenceWaitTiming.averageMilliseconds;
    if (cpu <= 0.0 || gpu <= 0.0 || wait <= 0.0) return false;

    const double cpuOutsideFence = std::max(0.0, cpu - wait);
    const double modeledWait = std::max(0.0, gpu - cpuOutsideFence);
    const double tolerance = std::max(0.5, gpu * 0.25);
    const bool modeledByGpuWork = modeledWait > 0.0 &&
        std::abs(wait - modeledWait) <= tolerance;
    const bool cpuAndGpuArePacedTogether = gpu >= cpu * 0.65;
    return modeledByGpuWork || cpuAndGpuArePacedTogether;
}

// FIFO presentation intentionally applies display/compositor backpressure.
// Depending on the WSI implementation, that wait can surface when a frame
// slot's fence is recycled rather than inside acquire or present. Aggregate
// fence telemetry cannot distinguish that normal pacing from an avoidable
// synchronization stall. Non-FIFO evidence captures provide the diagnostic
// control when this phase needs investigation.
bool synchronizationIsExpectedBackPressure(const RenderStats& stats)
{
    return stats.fifoPresentationEnabled || fenceWaitIsExpectedGpuBackPressure(stats);
}

// The frame's CPU and GPU time next to the budget.
struct FrameTimes {
    double budget;
    double cpu;
    double gpu;
    bool cpuOverBudget;
    bool gpuOverBudget;
};

void checkFrameBudget(const RenderStats& stats, const FrameTimes& times, PerformanceAnalysis& analysis)
{
    if (!times.cpuOverBudget && !times.gpuOverBudget) return;
    if (times.cpuOverBudget && (!times.gpuOverBudget || times.cpu > times.gpu * 1.15)) {
        analysis.add("cpu-frame-budget", "CPU frame time exceeds the target",
            "Start with the largest exclusive CPU hot path and the largest renderer CPU phase; capture a trace before changing code.",
            100.0 + (times.cpu / times.budget - 1.0) * 35.0,
            stats.gpuFrameTiming.available
                ? "CPU p95/latest is %.2f ms against a %.2f ms budget; GPU is %.2f ms."
                : "CPU p95/latest is %.2f ms against a %.2f ms budget.",
            times.cpu, times.budget, times.gpu);
    } else if (times.gpuOverBudget && (!times.cpuOverBudget || times.gpu > times.cpu * 1.15)) {
        analysis.add("gpu-frame-budget", "GPU frame time exceeds the target",
            "Optimize the dominant GPU pass first, then verify at the same resolution, render scale, and MSAA setting.",
            100.0 + (times.gpu / times.budget - 1.0) * 35.0,
            stats.cpuFrameTiming.available
                ? "GPU p95/latest is %.2f ms against a %.2f ms budget; renderer CPU is %.2f ms."
                : "GPU p95/latest is %.2f ms against a %.2f ms budget.",
            times.gpu, times.budget, times.cpu);
    } else {
        analysis.add("frame-budget", "CPU and GPU both exceed the frame budget",
            "Treat this as a pipeline-wide workload issue: reduce CPU submission cost and GPU shading/load independently, then remeasure overlap.",
            110.0 + std::max(times.cpu, times.gpu) / times.budget * 10.0,
            "CPU is %.2f ms and GPU is %.2f ms against a %.2f ms budget.", times.cpu, times.gpu, times.budget);
    }
}

void checkFramePacing(const RenderPhaseTiming& cpu, double budget, PerformanceAnalysis& analysis)
{
    if (!cpu.available) return;
    const double jitter = cpu.standardDeviationMilliseconds;
    const bool dispersed = jitter > std::max(0.001, cpu.averageMilliseconds) * 0.20;
    const bool longTail = cpu.p99Milliseconds > std::max(budget, cpu.p95Milliseconds * 1.35);
    if (!dispersed && !longTail) return;
    analysis.add("cpu-frame-jitter", "CPU frame pacing has a long tail",
        "Inspect the slowest trace frames for waits, asset publication, allocator growth, and uneven task chunks instead of optimizing only the average.",
        longTail ? 82.0 : 58.0,
        "CPU standard deviation is %.2f ms, p95 is %.2f ms, and p99 is %.2f ms.",
        jitter, cpu.p95Milliseconds, cpu.p99Milliseconds);
}

struct PhaseRule {
    std::string_view id;
    std::string_view title;
    RenderPhaseTiming RenderStats::* timing;
    std::string_view recommendation;
};

constexpr PhaseRule fenceWaitRule { "fence-wait", "Frame synchronization is consuming CPU time",
    &RenderStats::frameFenceWaitTiming,
    "Investigate frames-in-flight pressure, long GPU work, and avoidable queue-idle or fence waits." };

constexpr PhaseRule cpuPhaseRules[] {
    { "scene-preparation", "Scene preparation is a CPU hot phase", &RenderStats::scenePreparationTiming,
        "Profile culling, face generation, depth sorting, bounds-cache misses, and parallel chunk balance." },
    { "command-recording", "Command recording is a CPU hot phase", &RenderStats::commandRecordingTiming,
        "Reduce state churn and command count, retain scratch capacity, and consider parallel recording only after measuring its scheduling cost." },
    { "asset-maintenance", "Asset maintenance is a CPU hot phase", &RenderStats::assetMaintenanceTiming,
        "Batch publication and reclamation work and move non-critical maintenance away from latency-sensitive frames." },
    { "image-acquisition", "Swapchain acquisition is a CPU hot phase", &RenderStats::imageAcquisitionTiming,
        "Correlate acquisition stalls with present mode, GPU saturation, and window-system pacing." },
};

constexpr PhaseRule gpuPhaseRules[] {
    { "gpu-shadows", "Shadow rendering is the dominant GPU pass", &RenderStats::gpuShadowTiming,
        "Reduce shadow caster volume, cache stable point-light faces, and tune shadow resolution before simplifying unrelated passes." },
    { "gpu-scene", "Main scene rendering is the dominant GPU pass", &RenderStats::gpuSceneTiming,
        "Inspect overdraw, material complexity, MSAA cost, visibility, and resolution scaling with a GPU capture." },
    { "gpu-ssao", "SSAO is a dominant GPU pass", &RenderStats::gpuSsaoTiming,
        "Measure occlusion resolution, sample count, snapshot bandwidth, and composite cost separately." },
    { "gpu-atmosphere", "Atmosphere is a dominant GPU pass", &RenderStats::gpuAtmosphereTiming,
        "Reduce ray-march work or render resolution and verify quality with matched evidence captures." },
    { "gpu-weather", "Weather is a dominant GPU pass", &RenderStats::gpuWeatherTiming,
        "Measure the air march, the particle count, and the composite separately before lowering the resolution of the air." },
    { "gpu-output", "Output and UI are a dominant GPU pass", &RenderStats::gpuOutputTiming,
        "Inspect fullscreen bandwidth, tone mapping, UI overdraw, and final target transitions." },
};

void checkPhases(const RenderStats& stats, const FrameTimes& times, PerformanceAnalysis& analysis)
{
    const auto check = [&](const PhaseRule& rule, const char* frameName, double frame, double leastTime,
                           double leastShare, double baseScore, double shareScore, bool overBudget) {
        const double time = representative(stats.*rule.timing);
        const double share = time / frame;
        if (time < leastTime || share < leastShare) return;
        analysis.add(rule.id, rule.title, rule.recommendation,
            baseScore + share * shareScore + (overBudget ? 20.0 : 0.0),
            "%s: %.2f ms (%.1f%% of the %s frame).", rule.title.data(), time, share * 100.0, frameName);
    };
    if (times.cpu > 0.0) {
        const auto checkCpu = [&](const PhaseRule& rule) {
            check(rule, "renderer CPU", times.cpu, 0.35, 0.15, 45.0, 180.0, times.cpuOverBudget);
        };
        if (!synchronizationIsExpectedBackPressure(stats)) checkCpu(fenceWaitRule);
        for (const PhaseRule& rule : cpuPhaseRules) checkCpu(rule);
    }
    if (times.gpu > 0.0) {
        for (const PhaseRule& rule : gpuPhaseRules) {
            check(rule, "GPU", times.gpu, 0.5, 0.22, 48.0, 160.0, times.gpuOverBudget);
        }
    }
}

void checkSubmission(const RenderStats& stats, PerformanceAnalysis& analysis)
{
    if (stats.drawCalls >= 256 && stats.triangles != 0) {
        const double trianglesPerDraw = ratio(stats.triangles, stats.drawCalls);
        if (trianglesPerDraw < 64.0) {
            analysis.add("draw-granularity", "Draw submission is unusually fine grained",
                "Prioritize instancing, compatible material sorting, and eliminating tiny or duplicate submissions; verify that draw count and command-recording time fall together.",
                62.0 + std::min(40.0, stats.drawCalls / 100.0),
                "%u draws submit %u triangles (%.1f triangles/draw).", stats.drawCalls, stats.triangles,
                trianglesPerDraw);
        }
    }
    const uint32_t bounds = stats.reusedRenderableBounds + stats.rebuiltRenderableBounds;
    if (bounds >= 256) {
        const double reuse = ratio(stats.reusedRenderableBounds, bounds);
        if (reuse < 0.75) {
            analysis.add("bounds-cache-reuse", "Renderable-bounds cache reuse is low",
                "Keep stable renderable identities and bounds revisions across frames; investigate systems that rebuild unchanged presentation data.",
                46.0 + (0.75 - reuse) * 100.0,
                "%u of %u bounds were reused (%.1f%%).", stats.reusedRenderableBounds, bounds, reuse * 100.0);
        }
    }
    if (stats.imageBarriers >= 96) {
        analysis.add("barrier-count", "The frame records many image barriers",
            "Use a GPU capture to identify redundant transitions and opportunities to keep resources in a compatible layout across adjacent passes.",
            48.0 + std::min(35.0, (stats.imageBarriers - 96) / 4.0),
            "%u image barriers were recorded in one frame.", stats.imageBarriers);
    }
}

void checkGpuMemory(const RenderStats& stats, PerformanceAnalysis& analysis)
{
    for (uint32_t index = 0; index < stats.gpuMemoryHeapCount; ++index) {
        const RenderMemoryHeapStats& heap = stats.gpuMemoryHeaps[index];
        if (heap.budgetBytes == 0) continue;
        const double pressure = ratio(heap.usageBytes, heap.budgetBytes);
        if (pressure < 0.85) continue;
        analysis.add("gpu-memory-pressure", "A Vulkan memory heap is close to its budget",
            "Reduce resident textures and render targets, tighten streaming residency, and remeasure peak usage during scene transitions.",
            75.0 + (pressure - 0.85) * 220.0,
            "Heap %u uses %.1f MiB of %.1f MiB (%.1f%%).", index, mebibytes(heap.usageBytes),
            mebibytes(heap.budgetBytes), pressure * 100.0);
    }

    if (stats.gpuMemoryBlockBytes > stats.gpuMemoryAllocationBytes) {
        const uint64_t unused = stats.gpuMemoryBlockBytes - stats.gpuMemoryAllocationBytes;
        const double unusedShare = ratio(unused, stats.gpuMemoryBlockBytes);
        if (mebibytes(unused) >= 64.0 && unusedShare >= 0.25) {
            analysis.add("gpu-memory-slack", "GPU allocator blocks contain substantial unused space",
                "Inspect VMA block sizing and pool segregation; distinguish healthy retained capacity from fragmentation with repeated load/unload captures.",
                52.0 + unusedShare * 75.0,
                "%.1f MiB of %.1f MiB is uncommitted (%.1f%%).", mebibytes(unused),
                mebibytes(stats.gpuMemoryBlockBytes), unusedShare * 100.0);
        }
    }

    if (stats.gpuLifetimeAllocations >= 1000 && stats.gpuMemoryPeakAllocationBytes > 0) {
        const double turnover = ratio(stats.gpuMemoryTotalAllocatedBytes, stats.gpuMemoryPeakAllocationBytes);
        if (turnover >= 4.0) {
            analysis.add("gpu-allocation-churn", "GPU allocation lifetime traffic is high",
                "Reuse transient buffers and images, pool same-shaped resources, and correlate churn deltas with asset publication and renderer reconfiguration.",
                64.0 + std::min(30.0, turnover),
                "%.1f MiB was allocated across %llu operations versus a %.1f MiB peak.",
                mebibytes(stats.gpuMemoryTotalAllocatedBytes),
                static_cast<unsigned long long>(stats.gpuLifetimeAllocations),
                mebibytes(stats.gpuMemoryPeakAllocationBytes));
        }
    }
}

void checkHotPath(const CpuProfileFrame& frame, PerformanceAnalysis& analysis)
{
    if (frame.hotPaths.empty() || frame.durationMilliseconds <= 0.0) return;
    const CpuHotPath& hot =
        *std::ranges::max_element(frame.hotPaths, {}, &CpuHotPath::exclusiveMilliseconds);
    const double share = hot.exclusiveMilliseconds / frame.durationMilliseconds;
    if (hot.exclusiveMilliseconds < 0.25 || share < 0.12) return;
    const std::string_view name = boundedProfileName(hot.name, 128);
    analysis.add("cpu-hot-path", "A CPU scope dominates exclusive frame time",
        "Drill into this scope with child instrumentation and optimize its exclusive work before its callers' inclusive totals.",
        55.0 + share * 160.0,
        "`%.*s` accounts for %.2f ms exclusive (%.1f%%) across %llu call(s).",
        static_cast<int>(name.size()), name.data(), hot.exclusiveMilliseconds, share * 100.0,
        static_cast<unsigned long long>(hot.calls));
}

} // namespace

void PerformanceAnalysis::rank()
{
    std::ranges::sort(findings, [](const PerformanceFinding& left, const PerformanceFinding& right) {
        return left.score != right.score ? left.score > right.score : left.id < right.id;
    });
}

void analyzePerformance(
    const RenderStats& stats,
    const CpuProfileFrame& cpuFrame,
    double frameBudgetMilliseconds,
    PerformanceAnalysis& analysis)
{
    const double budget = std::max(0.1, frameBudgetMilliseconds);
    const double cpu = representative(stats.cpuFrameTiming);
    const double gpu = representative(stats.gpuFrameTiming);
    const FrameTimes times { budget, cpu, gpu, cpu > budget, gpu > budget };

    analysis.frameBudgetMilliseconds = budget;
    analysis.findings.clear();
    checkFrameBudget(stats, times, analysis);
    checkFramePacing(stats.cpuFrameTiming, budget, analysis);
    checkPhases(stats, times, analysis);
    checkSubmission(stats, analysis);
    checkGpuMemory(stats, analysis);
    checkHotPath(cpuFrame, analysis);
    analysis.rank();
}

PerformanceAnalysis analyzePerformance(
    const RenderStats& stats,
    const CpuProfileFrame& cpuFrame,
    double frameBudgetMilliseconds)
{
    PerformanceAnalysis analysis;
    analyzePerformance(stats, cpuFrame, frameBudgetMilliseconds, analysis);
    return analysis;
}

const char* performancePriorityName(PerformancePriority priority) noexcept
{
    switch (priority) {
    case PerformancePriority::Low:
        return "low";
    case PerformancePriority::Medium:
        return "medium";
    case PerformancePriority::High:
        return "high";
    }
    return "unknown";
}

void writePerformanceAnalysisMarkdown(
    std::ostream& output,
    const PerformanceAnalysis& analysis)
{
    output << "\n## Ranked optimization candidates\n\n";
    if (analysis.findings.empty()) {
        output << "No rule-based bottleneck was detected in this capture. "
                  "Compare this baseline with a heavier representative scene "
                  "before concluding that no optimization is needed.\n";
        return;
    }
    for (std::size_t index = 0; index < analysis.findings.size(); ++index) {
        const PerformanceFinding& finding = analysis.findings[index];
        output << index + 1 << ". **" << finding.title << "** ("
               << performancePriorityName(finding.priority) << ", score "
               << std::fixed << std::setprecision(1) << finding.score << ")\n"
               << "   - Evidence: " << finding.evidence.data() << "\n"
               << "   - Next experiment: " << finding.recommendation << "\n";
    }
}

} // namespace sokoban
