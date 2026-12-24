#pragma once

#include <chrono>
#include <cstdint>

namespace sokoban {

using SteadyTime = std::chrono::steady_clock::time_point;

[[nodiscard]] inline std::int64_t microsecondsBetween(SteadyTime from, SteadyTime to)
{
    return std::chrono::duration_cast<std::chrono::microseconds>(to - from).count();
}

[[nodiscard]] inline std::int64_t microsecondsSince(SteadyTime start)
{
    return microsecondsBetween(start, std::chrono::steady_clock::now());
}

[[nodiscard]] inline double millisecondsBetween(SteadyTime from, SteadyTime to)
{
    return std::chrono::duration<double, std::milli>(to - from).count();
}

[[nodiscard]] inline double elapsedMilliseconds(SteadyTime start)
{
    return millisecondsBetween(start, std::chrono::steady_clock::now());
}

// Times work that is done in phases, one after the other, in microseconds.
class PhaseStopwatch {
public:
    // The time since the last lap, or since the stopwatch was made.
    std::int64_t lap()
    {
        const SteadyTime now = std::chrono::steady_clock::now();
        const std::int64_t elapsed = microsecondsBetween(lapStart_, now);
        lapStart_ = now;
        return elapsed;
    }
    [[nodiscard]] std::int64_t total() const { return microsecondsSince(start_); }

private:
    SteadyTime start_ = std::chrono::steady_clock::now();
    SteadyTime lapStart_ = start_;
};

} // namespace sokoban
