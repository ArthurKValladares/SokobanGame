#pragma once

#include "engine/Profiler.hpp"
#include "engine/render/RenderTypes.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <iosfwd>
#include <string_view>
#include <vector>

namespace sokoban {

enum class PerformancePriority : uint8_t {
    Low,
    Medium,
    High,
};

struct PerformanceFinding {
    // The texts are the rule's own, so they are string literals.
    std::string_view id;
    std::string_view title;
    std::string_view recommendation;
    PerformancePriority priority = PerformancePriority::Low;
    double score = 0.0;
    // What was measured, in one sentence.
    std::array<char, 256> evidence {};
};

struct PerformanceAnalysis {
    double frameBudgetMilliseconds = 16.667;
    std::vector<PerformanceFinding> findings;

    // The evidence is given like printf's. A score is around 50 for what is
    // worth a look and from 90 for what comes first.
    template <class... Numbers>
        requires(sizeof...(Numbers) > 0)
    void add(std::string_view id, std::string_view title, std::string_view recommendation, double score,
        const char* evidence, Numbers... numbers)
    {
        PerformanceFinding& finding = findings.emplace_back(PerformanceFinding {
            .id = id,
            .title = title,
            .recommendation = recommendation,
            .priority = score >= 90.0 ? PerformancePriority::High
                : score >= 55.0 ? PerformancePriority::Medium : PerformancePriority::Low,
            .score = score,
        });
        std::snprintf(finding.evidence.data(), finding.evidence.size(), evidence, numbers...);
    }
    // Puts the findings in order, the highest score first.
    void rank();
};

// Converts the profiler's raw counters and timings into a short, ranked list
// of optimization candidates. The rules intentionally diagnose rather than
// gate: hardware-dependent measurements belong in evidence reports, while
// deterministic unit tests pin the classification logic.
[[nodiscard]] PerformanceAnalysis analyzePerformance(
    const RenderStats& stats,
    const CpuProfileFrame& cpuFrame,
    double frameBudgetMilliseconds = 16.667);
// The same into an analysis that is kept, for a window that does this every
// frame.
void analyzePerformance(
    const RenderStats& stats,
    const CpuProfileFrame& cpuFrame,
    double frameBudgetMilliseconds,
    PerformanceAnalysis& analysis);

[[nodiscard]] const char* performancePriorityName(
    PerformancePriority priority) noexcept;

void writePerformanceAnalysisMarkdown(
    std::ostream& output,
    const PerformanceAnalysis& analysis);

} // namespace sokoban
