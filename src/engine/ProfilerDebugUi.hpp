#pragma once

#include "engine/PerformanceAnalysis.hpp"
#include "engine/Profiler.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace sokoban {

struct RenderStats;

class ProfilerDebugUi {
public:
    void draw(const RenderStats& stats);

private:
    // The latest values of something, the oldest first.
    class History {
    public:
        void push(float value);
        void clear() { count_ = 0; }
        [[nodiscard]] std::span<const float> values() const { return std::span(values_).first(count_); }

    private:
        std::array<float, 240> values_ {};
        std::size_t count_ = 0;
    };

    // GPU memory taken and given back from one memory sample to the next.
    struct Churn {
        uint64_t sample = 0;
        uint64_t allocatedBefore = 0;
        uint64_t freedBefore = 0;
        uint64_t allocated = 0;
        uint64_t freed = 0;

        void update(const RenderStats& stats);
    };

    void appendHistory(const RenderStats& stats);
    void drawControls();
    void drawSummary(const RenderStats& stats) const;
    void drawTimingHistory() const;
    void drawMemory(const RenderStats& stats) const;

    // The captured frame that is on screen.
    CpuProfileFrame frame_;
    PerformanceAnalysis analysis_;
    uint64_t lastHistoryFrame_ = 0;
    History totalCpu_;
    History rendererCpu_;
    History gpu_;
    History processMemory_;
    History gpuMemory_;
    Churn churn_;
    float frameBudgetMilliseconds_ = 16.667f;
    std::string exportStatus_;
};

} // namespace sokoban
