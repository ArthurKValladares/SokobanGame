#pragma once

#include "engine/UserSettingsConfig.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <thread>

namespace sokoban {

enum class SimulationSuspension : uint8_t {
    Minimized = 1U << 0,
    Backgrounded = 1U << 1,
};

enum class FramePacingSuspension : uint8_t {
    Unfocused = 1U << 0,
    Minimized = 1U << 1,
    Backgrounded = 1U << 2,
};

enum class FramePacingActivity : uint8_t {
    Focused,
    Unfocused,
    Minimized,
    Backgrounded,
};

// Keeps the foreground cap player-configurable while avoiding unnecessary
// rendering work in states where the game cannot be interacted with. Lifecycle
// updates are lock-free because SDL event watches may run off the main thread;
// pace() remains main-thread-only.
class FramePacer {
public:
    static constexpr int unfocusedFrameRateLimit = 20;
    static constexpr int minimizedFrameRateLimit = 5;

    void setSuspended(
        FramePacingSuspension reason,
        bool suspended) noexcept
    {
        const std::uint64_t bit = static_cast<std::uint64_t>(reason);
        if (suspended) {
            suspensions_.fetch_or(bit, std::memory_order_release);
        } else {
            suspensions_.fetch_and(~bit, std::memory_order_release);
        }
    }

    void setFrameRateLimit(int framesPerSecond) noexcept
    {
        frameRateLimit_.store(
            std::clamp(framesPerSecond, 0, 1000),
            std::memory_order_release);
    }

    [[nodiscard]] int frameRateLimit() const noexcept
    {
        return frameRateLimit_.load(std::memory_order_acquire);
    }

    [[nodiscard]] FramePacingActivity activity() const noexcept
    {
        const std::uint64_t state = suspensions_.load(std::memory_order_acquire);
        if ((state & static_cast<std::uint64_t>(
                FramePacingSuspension::Backgrounded)) != 0) {
            return FramePacingActivity::Backgrounded;
        }
        if ((state & static_cast<std::uint64_t>(
                FramePacingSuspension::Minimized)) != 0) {
            return FramePacingActivity::Minimized;
        }
        if ((state & static_cast<std::uint64_t>(
                FramePacingSuspension::Unfocused)) != 0) {
            return FramePacingActivity::Unfocused;
        }
        return FramePacingActivity::Focused;
    }

    [[nodiscard]] static constexpr std::chrono::nanoseconds targetInterval(
        FramePacingActivity activity,
        int foregroundFrameRateLimit) noexcept
    {
        const int framesPerSecond =
            activity == FramePacingActivity::Backgrounded ||
                activity == FramePacingActivity::Minimized
            ? minimizedFrameRateLimit
            : activity == FramePacingActivity::Unfocused
            ? unfocusedFrameRateLimit
            : foregroundFrameRateLimit;
        return framesPerSecond <= 0
            ? std::chrono::nanoseconds::zero()
            : std::chrono::nanoseconds { 1'000'000'000LL / framesPerSecond };
    }

    void pace()
    {
        const std::chrono::nanoseconds interval = targetInterval(
            activity(), frameRateLimit());
        const auto now = Clock::now();
        if (interval == std::chrono::nanoseconds::zero()) {
            deadline_ = now;
            return;
        }
        deadline_ = nextDeadline(deadline_, now, interval);
        if (deadline_ > now) std::this_thread::sleep_until(deadline_);
    }

    // When the next frame may start. Each deadline follows the one before it
    // and not the frame, so that a late wake-up or a wait for the display is
    // made up for and the limit is the rate that comes out. More than one
    // whole interval behind, the schedule starts afresh.
    [[nodiscard]] static std::chrono::steady_clock::time_point nextDeadline(
        std::chrono::steady_clock::time_point previous,
        std::chrono::steady_clock::time_point now,
        std::chrono::nanoseconds interval) noexcept
    {
        const auto next = previous + interval;
        return next + interval < now ? now : std::min(next, now + interval);
    }

private:
    using Clock = std::chrono::steady_clock;

    std::atomic<std::uint64_t> suspensions_ { 0 };
    std::atomic<int> frameRateLimit_ { 0 };
    Clock::time_point deadline_ = Clock::now();
};

// When the player has stopped, and so has what they set in motion: then
// little is lost by drawing less often. See config::restingFrameRateLimit.
class RestTimer {
public:
    using Clock = std::chrono::steady_clock;

    explicit RestTimer(Clock::time_point now = Clock::now()) noexcept : pressed_(now), moved_(now) { }

    void pressed(Clock::time_point now) noexcept { pressed_ = now; }
    void moved(Clock::time_point now) noexcept { moved_ = now; }
    [[nodiscard]] bool resting(Clock::time_point now) const noexcept
    {
        constexpr auto still = std::chrono::seconds(config::restingAfterSeconds);
        return now - pressed_ >= still &&
            (now - moved_ >= still ||
                now - pressed_ >= std::chrono::seconds(config::restingInMotionAfterSeconds));
    }

private:
    Clock::time_point pressed_;
    Clock::time_point moved_;
};

// Main-thread simulation timing policy with thread-safe lifecycle updates.
// SDL can deliver application background events from an event-watch thread,
// so reasons and their transition generation share one atomic value. The
// first frame after any transition is discarded, resetting the wall-clock
// baseline without replaying time spent suspended.
class SimulationTiming {
public:
    static constexpr float maximumDeltaSeconds = 0.1f;

    // Scales a sanitized frame delta. The wall-clock delta has already been
    // capped by frameDelta(); applying the scale afterwards lets values above
    // 1x actually advance faster. Rendering and input continue at wall-clock
    // speed; every simulation consumer receives this one shared scaled delta.
    [[nodiscard]] static float scaledDelta(
        float frameDeltaSeconds,
        float scale) noexcept
    {
        if (!std::isfinite(frameDeltaSeconds) || frameDeltaSeconds <= 0.0f ||
            !std::isfinite(scale) || scale <= 0.0f) {
            return 0.0f;
        }
        return frameDeltaSeconds * scale;
    }

    void setSuspended(
        SimulationSuspension reason,
        bool suspended) noexcept
    {
        const std::uint64_t reasonBit = static_cast<std::uint64_t>(reason);
        std::uint64_t observed = lifecycleState_.load(
            std::memory_order_relaxed);
        for (;;) {
            const std::uint64_t reasons = observed & suspensionReasonMask_;
            const std::uint64_t updatedReasons = suspended
                ? reasons | reasonBit
                : reasons & ~reasonBit;
            if (updatedReasons == reasons) {
                return;
            }

            const std::uint64_t desired =
                ((observed & ~suspensionReasonMask_) + generationStep_) |
                updatedReasons;
            if (lifecycleState_.compare_exchange_weak(
                    observed,
                    desired,
                    std::memory_order_release,
                    std::memory_order_relaxed)) {
                return;
            }
        }
    }

    [[nodiscard]] bool suspended() const noexcept
    {
        return (lifecycleState_.load(std::memory_order_acquire) &
                   suspensionReasonMask_) != 0;
    }

    // Called once per main-loop frame with the elapsed wall-clock time. This
    // method itself is main-thread-only; lifecycle updates may be concurrent.
    [[nodiscard]] float frameDelta(float elapsedSeconds) noexcept
    {
        const std::uint64_t state = lifecycleState_.load(
            std::memory_order_acquire);
        const std::uint64_t generation = state & ~suspensionReasonMask_;
        if (generation != observedGeneration_) {
            observedGeneration_ = generation;
            return 0.0f;
        }
        if ((state & suspensionReasonMask_) != 0 ||
            !std::isfinite(elapsedSeconds) || elapsedSeconds <= 0.0f) {
            return 0.0f;
        }
        return std::min(elapsedSeconds, maximumDeltaSeconds);
    }

private:
    static constexpr std::uint64_t suspensionReasonMask_ =
        static_cast<std::uint64_t>(SimulationSuspension::Minimized) |
        static_cast<std::uint64_t>(SimulationSuspension::Backgrounded);
    static constexpr std::uint64_t generationStep_ =
        suspensionReasonMask_ + 1U;

    std::atomic<std::uint64_t> lifecycleState_ { 0 };
    std::uint64_t observedGeneration_ = 0;
};

class FrameTimer {
public:
    [[nodiscard]] float tick(SimulationTiming& timing)
    {
        const auto now = Clock::now();
        const std::chrono::duration<float> elapsed = now - previous_;
        previous_ = now;
        return timing.frameDelta(elapsed.count());
    }

private:
    using Clock = std::chrono::steady_clock;

    Clock::time_point previous_ = Clock::now();
};

} // namespace sokoban
