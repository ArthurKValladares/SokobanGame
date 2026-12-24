#include "engine/ProfilerDebugUi.hpp"

#include "engine/DebugUiColors.hpp"
#include "engine/DebugUiWidgets.hpp"
#include "engine/Lookup.hpp"
#include "engine/PathText.hpp"
#include "engine/render/RenderPhases.hpp"
#include "engine/render/RenderTypes.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <limits>

namespace sokoban {
namespace {

using debugUi::count;
using debugUi::Label;
using debugUi::mebibytes;

constexpr float unavailable = std::numeric_limits<float>::quiet_NaN();

ImU32 profileColor(std::string_view name)
{
    const std::size_t hash = std::hash<std::string_view> {}(name);
    const float hue = static_cast<float>(hash % 360U) / 360.0f;
    ImVec4 color { 0.0f, 0.0f, 0.0f, 1.0f };
    ImGui::ColorConvertHSVtoRGB(hue, 0.55f, 0.92f, color.x, color.y, color.z);
    return ImGui::ColorConvertFloat4ToU32(color);
}

void drawFlameChart(const CpuProfileFrame& frame)
{
    if (frame.events.empty()) {
        ImGui::TextDisabled("CPU timeline is waiting for a captured frame.");
        return;
    }
    constexpr float rowHeight = 19.0f;
    constexpr float threadGap = 8.0f;
    // The rows of each thread that did something, one thread under the other.
    struct Lane {
        std::size_t rows = 0;
        float top = 0.0f;
    };
    std::array<Lane, 64> lanes;
    const auto laneOf = [&](const CpuProfileEvent& event) {
        return event.threadIndex < lanes.size() ? &lanes[event.threadIndex] : nullptr;
    };
    for (const CpuProfileEvent& event : frame.events) {
        if (Lane* lane = laneOf(event)) lane->rows = std::max<std::size_t>(lane->rows, event.depth + 1U);
    }
    float height = 0.0f;
    for (Lane& lane : lanes) {
        lane.top = height;
        if (lane.rows != 0) height += static_cast<float>(lane.rows) * rowHeight + threadGap;
    }

    const ImVec2 size { std::max(280.0f, ImGui::GetContentRegionAvail().x), std::clamp(height, 80.0f, 420.0f) };
    ImGui::InvisibleButton("CPU timeline", size);
    const ImVec2 minimum = ImGui::GetItemRectMin();
    const ImVec2 maximum = ImGui::GetItemRectMax();
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.PushClipRect(minimum, maximum, true);
    list.AddRectFilled(minimum, maximum, ImGui::GetColorU32(ImGuiCol_FrameBg));
    for (int division = 1; division < 4; ++division) {
        const float x = minimum.x + size.x * static_cast<float>(division) / 4.0f;
        list.AddLine({ x, minimum.y }, { x, maximum.y }, ImGui::GetColorU32(ImGuiCol_Border, 0.45f));
    }

    const double pixelsPerMillisecond = size.x / std::max(0.001, frame.durationMilliseconds);
    const auto xAt = [&](double time) {
        return minimum.x + static_cast<float>(std::max(0.0, time) * pixelsPerMillisecond);
    };
    const CpuProfileEvent* hovered = nullptr;
    for (const CpuProfileEvent& event : frame.events) {
        const Lane* lane = laneOf(event);
        if (lane == nullptr) continue;
        const ImVec2 low { xAt(event.startMilliseconds),
            minimum.y + lane->top + static_cast<float>(event.depth) * rowHeight };
        const ImVec2 high { std::max(low.x + 1.0f, xAt(event.startMilliseconds + event.durationMilliseconds)),
            low.y + rowHeight - 2.0f };
        list.AddRectFilled(low, high, profileColor(event.name), 2.0f);
        if (high.x - low.x > 34.0f) {
            list.AddText({ low.x + 3.0f, low.y + 2.0f }, IM_COL32(20, 24, 28, 255),
                event.name.data(), event.name.data() + event.name.size());
        }
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        if (mouse.x >= low.x && mouse.x <= high.x && mouse.y >= low.y && mouse.y <= high.y) hovered = &event;
    }
    list.PopClipRect();
    list.AddRect(minimum, maximum, ImGui::GetColorU32(ImGuiCol_Border));
    if (hovered && ImGui::IsItemHovered()) {
        const CpuProfileThread* thread = findIn(frame.threads, hovered->threadIndex, &CpuProfileThread::index);
        ImGui::SetTooltip("%.*s\n%s, depth %u\nStart %.3f ms\nDuration %.3f ms",
            static_cast<int>(hovered->name.size()), hovered->name.data(),
            thread != nullptr ? thread->name.c_str() : "Thread", static_cast<unsigned>(hovered->depth),
            hovered->startMilliseconds, hovered->durationMilliseconds);
    }
}

// A bar that is as long as a time's part of the frame, with the time on it.
void drawShare(double milliseconds, double frameMilliseconds)
{
    const double share = std::clamp(milliseconds / std::max(0.001, frameMilliseconds), 0.0, 1.0);
    ImGui::ProgressBar(static_cast<float>(share), { -1.0f, 0.0f }, Label("%.3f ms", milliseconds));
}

void drawHotPaths(const CpuProfileFrame& frame)
{
    if (frame.hotPaths.empty()) {
        ImGui::TextDisabled("No CPU scopes in the latest frame.");
        return;
    }
    if (!ImGui::BeginTable("Hot paths", 5,
            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp |
                ImGuiTableFlags_ScrollY,
            { 0.0f, 260.0f })) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Scope", ImGuiTableColumnFlags_WidthStretch, 2.2f);
    ImGui::TableSetupColumn("Exclusive", ImGuiTableColumnFlags_WidthStretch, 1.4f);
    ImGui::TableSetupColumn("Inclusive", ImGuiTableColumnFlags_WidthFixed, 78.0f);
    ImGui::TableSetupColumn("Max", ImGuiTableColumnFlags_WidthFixed, 68.0f);
    ImGui::TableSetupColumn("Calls", ImGuiTableColumnFlags_WidthFixed, 48.0f);
    ImGui::TableHeadersRow();
    for (const CpuHotPath& path : frame.hotPaths) {
        ImGui::TableNextColumn();
        debugUi::text(path.name);
        ImGui::TableNextColumn();
        drawShare(path.exclusiveMilliseconds, frame.durationMilliseconds);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f ms", path.inclusiveMilliseconds);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", path.maximumMilliseconds);
        ImGui::TableNextColumn();
        ImGui::Text("%llu", count(path.calls));
    }
    ImGui::EndTable();
}

void drawPhases(const char* tableId, std::span<const RenderPhase> phases, const RenderStats& stats,
    double frameMilliseconds)
{
    if (!ImGui::BeginTable(tableId, 4,
            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    ImGui::TableSetupColumn("Phase", ImGuiTableColumnFlags_WidthStretch, 1.8f);
    ImGui::TableSetupColumn("Latest", ImGuiTableColumnFlags_WidthStretch, 1.4f);
    ImGui::TableSetupColumn("P95", ImGuiTableColumnFlags_WidthFixed, 72.0f);
    ImGui::TableSetupColumn("Worst", ImGuiTableColumnFlags_WidthFixed, 72.0f);
    ImGui::TableHeadersRow();
    for (const RenderPhase& phase : phases) {
        const RenderPhaseTiming& timing = stats.*phase.timing;
        if (!timing.available) continue;
        ImGui::TableNextColumn();
        debugUi::text(phase.label);
        ImGui::TableNextColumn();
        drawShare(timing.latestMilliseconds, frameMilliseconds);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", timing.p95Milliseconds);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", timing.maximumMilliseconds);
    }
    ImGui::EndTable();
}

void drawHeaps(std::span<const RenderMemoryHeapStats> heaps)
{
    // A new docked tab can have zero measured column widths. Equal weights
    // avoid the proportional sizing 0/0 on that first frame, before headers
    // have been measured.
    if (heaps.empty() || !ImGui::BeginTable("Vulkan heaps", 5,
            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchSame)) {
        return;
    }
    for (const char* column : { "Heap", "Type", "Usage", "Budget", "Pressure" }) ImGui::TableSetupColumn(column);
    ImGui::TableHeadersRow();
    for (std::size_t index = 0; index < heaps.size(); ++index) {
        const RenderMemoryHeapStats& heap = heaps[index];
        ImGui::TableNextColumn();
        ImGui::Text("%zu", index);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(heap.deviceLocal ? "Device local" : "Host");
        ImGui::TableNextColumn();
        ImGui::Text("%.1f MiB", mebibytes(heap.usageBytes));
        ImGui::TableNextColumn();
        ImGui::Text("%.1f MiB", mebibytes(heap.budgetBytes));
        ImGui::TableNextColumn();
        const double pressure = heap.budgetBytes == 0 ? 0.0
            : static_cast<double>(heap.usageBytes) / static_cast<double>(heap.budgetBytes);
        ImGui::ProgressBar(static_cast<float>(std::clamp(pressure, 0.0, 1.0)), { -1.0f, 0.0f },
            Label("%.1f%%", pressure * 100.0));
    }
    ImGui::EndTable();
}

void drawMemoryPlot(const char* label, std::span<const float> values)
{
    if (values.empty()) return;
    ImGui::PlotLines(label, values.data(), static_cast<int>(values.size()), 0, nullptr,
        0.0f, std::numeric_limits<float>::max(), { 0.0f, 72.0f });
}

ImVec4 priorityColor(PerformancePriority priority)
{
    switch (priority) {
    case PerformancePriority::High: return debugUiColors::error();
    case PerformancePriority::Medium: return debugUiColors::warning();
    case PerformancePriority::Low: break;
    }
    return ImGui::GetStyleColorVec4(ImGuiCol_TextLink);
}

void drawFindings(std::span<const PerformanceFinding> findings)
{
    if (findings.empty()) ImGui::TextDisabled("No rule-based bottleneck is visible in the current capture.");
    for (std::size_t index = 0; index < findings.size(); ++index) {
        const PerformanceFinding& finding = findings[index];
        ImGui::TextColored(priorityColor(finding.priority), "%zu. [%s] %s", index + 1,
            performancePriorityName(finding.priority), finding.title.data());
        ImGui::TextWrapped("Evidence: %s", finding.evidence.data());
        ImGui::TextWrapped("Next experiment: %s", finding.recommendation.data());
        ImGui::Separator();
    }
}

} // namespace

void ProfilerDebugUi::History::push(float value)
{
    if (count_ == values_.size()) {
        std::ranges::copy(values_.begin() + 1, values_.end(), values_.begin());
        --count_;
    }
    values_[count_++] = value;
}

void ProfilerDebugUi::Churn::update(const RenderStats& stats)
{
    if (stats.memorySampleIndex == sample) return;
    const bool first = sample == 0;
    allocated = first ? 0 : stats.gpuMemoryTotalAllocatedBytes - allocatedBefore;
    freed = first ? 0 : stats.gpuMemoryTotalFreedBytes - freedBefore;
    allocatedBefore = stats.gpuMemoryTotalAllocatedBytes;
    freedBefore = stats.gpuMemoryTotalFreedBytes;
    sample = stats.memorySampleIndex;
}

void ProfilerDebugUi::appendHistory(const RenderStats& stats)
{
    churn_.update(stats);
    if (stats.frameIndex == 0 || stats.frameIndex == lastHistoryFrame_) return;
    lastHistoryFrame_ = stats.frameIndex;
    const auto latest = [](const RenderPhaseTiming& timing) {
        return timing.available ? static_cast<float>(timing.latestMilliseconds) : unavailable;
    };
    totalCpu_.push(frame_.frameIndex == stats.frameIndex
        ? static_cast<float>(frame_.durationMilliseconds) : unavailable);
    rendererCpu_.push(latest(stats.cpuFrameTiming));
    gpu_.push(latest(stats.gpuFrameTiming));
    processMemory_.push(static_cast<float>(mebibytes(stats.processResidentBytes)));
    gpuMemory_.push(static_cast<float>(mebibytes(stats.gpuMemoryAllocationBytes)));
}

void ProfilerDebugUi::drawControls()
{
    CpuProfiler& profiler = CpuProfiler::instance();
    bool enabled = profiler.enabled();
    if (ImGui::Checkbox("CPU instrumentation", &enabled)) profiler.setEnabled(enabled);
    ImGui::SameLine();
    bool paused = profiler.paused();
    if (ImGui::Checkbox("Pause capture", &paused)) profiler.setPaused(paused);
    ImGui::SameLine();
    if (ImGui::Button("Clear history")) {
        profiler.clearCapture();
        for (History* history : { &totalCpu_, &rendererCpu_, &gpu_, &processMemory_, &gpuMemory_ }) history->clear();
        lastHistoryFrame_ = 0;
        churn_ = {};
    }
    ImGui::SameLine();
    if (ImGui::Button("Export Chrome trace")) {
        const std::filesystem::path path = std::filesystem::current_path() / "profiling" / "cpu-trace.json";
        if (profiler.exportChromeTrace(path, &exportStatus_)) exportStatus_ = "Exported " + pathText(path);
    }
    if (!exportStatus_.empty()) debugUi::paragraph(exportStatus_);
    ImGui::SetNextItemWidth(180.0f);
    ImGui::SliderFloat("Frame budget", &frameBudgetMilliseconds_, 4.0f, 50.0f, "%.2f ms",
        ImGuiSliderFlags_AlwaysClamp);
}

void ProfilerDebugUi::drawSummary(const RenderStats& stats) const
{
    if (frame_.frameIndex != 0) {
        ImGui::Text("Frame %llu: %.3f ms total CPU, %zu events, %zu threads%s", count(frame_.frameIndex),
            frame_.durationMilliseconds, frame_.events.size(), frame_.threads.size(),
            frame_.droppedEvents ? " (events dropped)" : "");
    }
    const auto spread = [](const char* label, const RenderPhaseTiming& timing) {
        if (!timing.available) return;
        ImGui::Text("%s median %.3f, p95 %.3f, p99 %.3f ms (jitter %.3f ms)", label, timing.medianMilliseconds,
            timing.p95Milliseconds, timing.p99Milliseconds, timing.standardDeviationMilliseconds);
    };
    spread("Renderer CPU", stats.cpuFrameTiming);
    spread("GPU", stats.gpuFrameTiming);
    ImGui::Text("%u draws, %u triangles, %u pipeline binds, %u barriers", stats.drawCalls, stats.triangles,
        stats.pipelineBinds, stats.imageBarriers);
    if (stats.atmosphereWidth == 0 || stats.atmosphereHeight == 0) return;
    ImGui::SameLine();
    if (stats.atmosphereUnscissoredPixels == 0) {
        ImGui::TextDisabled("Atmosphere %ux%u", stats.atmosphereWidth, stats.atmosphereHeight);
        return;
    }
    ImGui::TextDisabled("Atmosphere %ux%u, %u media, %.1f%% coverage", stats.atmosphereWidth,
        stats.atmosphereHeight, stats.atmosphereMediaCount,
        100.0 * static_cast<double>(stats.atmosphereCompositePixels) /
            static_cast<double>(stats.atmosphereUnscissoredPixels));
}

void ProfilerDebugUi::drawTimingHistory() const
{
    const float budget = frameBudgetMilliseconds_;
    const bool light = debugUiColors::lightBackground();
    struct Line {
        const char* label;
        std::span<const float> values;
        ImVec4 color;
    };
    const std::array lines {
        Line { "Total CPU", totalCpu_.values(),
            light ? ImVec4(0.05f, 0.35f, 0.55f, 1.0f) : ImVec4(0.41f, 0.80f, 1.0f, 1.0f) },
        Line { "Renderer CPU", rendererCpu_.values(),
            light ? ImVec4(0.15f, 0.40f, 0.22f, 1.0f) : ImVec4(0.47f, 0.92f, 0.57f, 1.0f) },
        Line { "GPU", gpu_.values(),
            light ? ImVec4(0.48f, 0.21f, 0.58f, 1.0f) : ImVec4(0.82f, 0.49f, 1.0f, 1.0f) },
    };
    float scale = std::max(1.0f, budget * 1.5f);
    for (const Line& line : lines) {
        for (const float value : line.values) {
            if (std::isfinite(value)) scale = std::max(scale, value * 1.1f);
        }
    }

    const ImVec2 size { std::max(260.0f, ImGui::GetContentRegionAvail().x), 150.0f };
    ImGui::InvisibleButton("Timing history", size);
    const ImVec2 minimum = ImGui::GetItemRectMin();
    const ImVec2 maximum = ImGui::GetItemRectMax();
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.AddRectFilled(minimum, maximum, ImGui::GetColorU32(ImGuiCol_FrameBg));
    list.AddRect(minimum, maximum, ImGui::GetColorU32(ImGuiCol_Border));
    const auto yAt = [&](float value) { return maximum.y - std::clamp(value / scale, 0.0f, 1.0f) * size.y; };
    const float budgetY = yAt(budget);
    list.AddLine({ minimum.x, budgetY }, { maximum.x, budgetY }, ImGui::GetColorU32(debugUiColors::warning()));
    for (const Line& line : lines) {
        const auto point = [&](std::size_t index) {
            const float along = static_cast<float>(index) / static_cast<float>(line.values.size() - 1);
            return ImVec2 { minimum.x + along * size.x, yAt(line.values[index]) };
        };
        for (std::size_t index = 1; index < line.values.size(); ++index) {
            if (std::isfinite(line.values[index - 1]) && std::isfinite(line.values[index])) {
                list.AddLine(point(index - 1), point(index), ImGui::GetColorU32(line.color), 1.8f);
            }
        }
    }
    list.AddText({ minimum.x + 6.0f, minimum.y + 5.0f }, ImGui::GetColorU32(ImGuiCol_Text),
        Label("%d ms", static_cast<int>(std::ceil(scale))));

    if (const std::size_t frames = lines[0].values.size(); ImGui::IsItemHovered() && frames != 0) {
        const float fraction = std::clamp((ImGui::GetIO().MousePos.x - minimum.x) / size.x, 0.0f, 1.0f);
        const std::size_t index =
            std::min(frames - 1, static_cast<std::size_t>(fraction * static_cast<float>(frames)));
        ImGui::SetTooltip("Frame -%zu\nTotal CPU %.3f ms\nRenderer CPU %.3f ms\nGPU %.3f ms",
            frames - 1 - index, lines[0].values[index], lines[1].values[index], lines[2].values[index]);
    }
    for (const Line& line : lines) {
        ImGui::TextColored(line.color, "%s", line.label);
        ImGui::SameLine();
    }
    ImGui::TextColored(debugUiColors::warning(), "Budget %.2f ms", budget);
}

void ProfilerDebugUi::drawMemory(const RenderStats& stats) const
{
    if (stats.processMemoryAvailable) {
        ImGui::Text("Process resident %.1f MiB (peak %.1f), private/virtual %.1f MiB",
            mebibytes(stats.processResidentBytes), mebibytes(stats.processPeakResidentBytes),
            mebibytes(stats.processPrivateBytes));
    } else {
        ImGui::TextDisabled("Process memory counters unavailable.");
    }
    ImGui::Text("CPU arenas %.1f MiB reserved payload in %llu arenas (peak %.1f MiB)",
        mebibytes(stats.frameArenaReservedBytes), count(stats.frameArenaCount),
        mebibytes(stats.frameArenaPeakReservedBytes));
    debugUi::tooltip("Requested arena capacity, excluding heap overhead; included in process memory.\n"
        "Peak is the process-lifetime maximum simultaneous reservation.");
    ImGui::Text("GPU allocations %.1f MiB (peak %.1f) in %u allocations / %u blocks",
        mebibytes(stats.gpuMemoryAllocationBytes), mebibytes(stats.gpuMemoryPeakAllocationBytes),
        stats.gpuMemoryAllocationCount, stats.gpuMemoryBlockCount);
    ImGui::Text("VMA blocks %.1f MiB; %.1f MiB uncommitted within blocks", mebibytes(stats.gpuMemoryBlockBytes),
        std::max(0.0, mebibytes(stats.gpuMemoryBlockBytes) - mebibytes(stats.gpuMemoryAllocationBytes)));
    ImGui::Text("Images %.1f MiB / %u, buffers %.1f MiB / %u", mebibytes(stats.gpuImageBytes),
        stats.gpuImageAllocationCount, mebibytes(stats.gpuBufferBytes), stats.gpuBufferAllocationCount);
    ImGui::Text("Model geometry %.2f MiB payload / %.2f MiB buffer capacity in %u buffers",
        mebibytes(stats.geometryArenaUsedBytes), mebibytes(stats.geometryArenaReservedBytes),
        stats.geometryArenaBlockCount);
    debugUi::tooltip("Model vertex/index slices, including uploads and deferred retirements until safe release.\n"
        "Payload excludes slice alignment gaps. Capacity is requested VkBuffer size,\n"
        "included in GPU buffers above and excluding VMA heap overhead.");
    ImGui::Text("Device-local %.1f MiB, host-visible %.1f MiB", mebibytes(stats.gpuDeviceLocalBytes),
        mebibytes(stats.gpuHostVisibleBytes));
    ImGui::Text("Allocation churn %.1f MiB allocated / %.1f MiB freed; %llu / %llu operations",
        mebibytes(stats.gpuMemoryTotalAllocatedBytes), mebibytes(stats.gpuMemoryTotalFreedBytes),
        count(stats.gpuLifetimeAllocations), count(stats.gpuLifetimeFrees));
    ImGui::Text("Latest sample churn +%.2f / -%.2f MiB", mebibytes(churn_.allocated), mebibytes(churn_.freed));
    drawHeaps(std::span(stats.gpuMemoryHeaps).first(stats.gpuMemoryHeapCount));
    drawMemoryPlot("Process resident MiB", processMemory_.values());
    drawMemoryPlot("GPU allocations MiB", gpuMemory_.values());
}

void ProfilerDebugUi::draw(const RenderStats& stats)
{
    const CpuProfiler& profiler = CpuProfiler::instance();
    profiler.copyLatestFrame(frame_);
    if (!profiler.paused()) appendHistory(stats);

    drawControls();
    drawSummary(stats);
    drawTimingHistory();

    const auto section = [](const char* label) {
        return ImGui::CollapsingHeader(label, ImGuiTreeNodeFlags_DefaultOpen);
    };
    if (section("Optimization Candidates")) {
        analyzePerformance(stats, frame_, frameBudgetMilliseconds_, analysis_);
        drawFindings(analysis_.findings);
    }
    if (section("CPU Timeline")) drawFlameChart(frame_);
    if (section("CPU Hot Paths")) drawHotPaths(frame_);
    if (section("Renderer CPU Breakdown")) {
        drawPhases("Renderer CPU phases", cpuRenderPhases, stats, stats.cpuFrameTiming.available
            ? stats.cpuFrameTiming.latestMilliseconds : frame_.durationMilliseconds);
    }
    if (section("GPU Breakdown")) {
        if (!stats.gpuTimestampsSupported) {
            ImGui::TextDisabled("This graphics queue does not expose Vulkan timestamps.");
        } else if (!stats.gpuFrameTiming.available) {
            ImGui::TextDisabled("GPU timestamp results are pending.");
        } else {
            drawPhases("GPU phases", gpuRenderPhases, stats, stats.gpuFrameTiming.latestMilliseconds);
        }
    }
    if (section("Memory")) drawMemory(stats);
}

} // namespace sokoban
