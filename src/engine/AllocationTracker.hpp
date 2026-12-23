#pragma once

#include <cstdint>
#include <cstdio>

// Finds heap allocations made while a frame is running. Compiled to nothing
// unless the build sets SOKOBAN_TRACK_ALLOCATIONS, which replaces the global
// allocation operators of the game's executable. See docs/frame-allocations.md.
namespace sokoban::allocationTracker {

#if SOKOBAN_TRACK_ALLOCATIONS

// Brackets the work of one frame. Setup between frames is not counted.
void beginFrame(std::uint64_t frameIndex);
void endFrame();

// Leaves out work that is not part of a frame the player waits for, such as
// writing a capture. Applies to the calling thread.
class Pause {
public:
    Pause();
    ~Pause();
    Pause(const Pause&) = delete;
    Pause& operator=(const Pause&) = delete;
};

// Frames to run before the game should stop by itself; 0 for no limit.
[[nodiscard]] std::uint64_t frameLimit();

struct Totals {
    std::uint64_t count = 0;
    std::uint64_t bytes = 0;
};
// What the frame thread and the workers allocated since the last reset.
[[nodiscard]] Totals totals();
void reset();
// Frames to run before the first counted one, in place of the environment's.
void setWarmup(std::uint64_t frames);

// Writes the call stacks that allocated, most frequent first, and stops.
void writeReport();
void writeReport(std::FILE* file);

#else

inline void beginFrame(std::uint64_t) {}
inline void endFrame() {}
class Pause {
public:
    Pause() {}
};
[[nodiscard]] constexpr std::uint64_t frameLimit() { return 0; }
inline void writeReport() {}

#endif

} // namespace sokoban::allocationTracker
