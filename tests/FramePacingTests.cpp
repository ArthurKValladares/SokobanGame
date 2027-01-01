#include "TestHarness.hpp"

#include "engine/PresentationPolicy.hpp"
#include "engine/Time.hpp"

#include <chrono>
#include <iostream>

namespace {

void testPresentationPolicyUsesOnlyRequestedSafeModes()
{
    using namespace sokoban;
    constexpr PresentationModeSupport fullSupport {
        .fifo = true,
        .mailbox = true,
        .immediate = true,
    };
    CHECK(choosePresentationMode(fullSupport, { .vsync = true }) ==
        PresentationMode::Fifo);
    CHECK(choosePresentationMode(fullSupport, {
        .vsync = false, .allowTearing = false }) == PresentationMode::Mailbox);
    CHECK(choosePresentationMode({ .fifo = true, .immediate = true }, {
        .vsync = false, .allowTearing = false }) == PresentationMode::Fifo);
    CHECK(choosePresentationMode({ .fifo = true, .immediate = true }, {
        .vsync = false, .allowTearing = true }) == PresentationMode::Immediate);
    CHECK(choosePresentationMode({}, {
        .vsync = false, .allowTearing = true }) == PresentationMode::Fifo);
}

void testFramePacerPrioritizesLifecycleThrottles()
{
    using namespace sokoban;
    FramePacer pacer;
    pacer.setFrameRateLimit(120);
    CHECK(pacer.activity() == FramePacingActivity::Focused);
    CHECK(FramePacer::targetInterval(pacer.activity(), pacer.frameRateLimit()) ==
        std::chrono::nanoseconds { 1'000'000'000LL / 120 });

    pacer.setSuspended(FramePacingSuspension::Unfocused, true);
    CHECK(pacer.activity() == FramePacingActivity::Unfocused);
    CHECK(FramePacer::targetInterval(pacer.activity(), pacer.frameRateLimit()) ==
        std::chrono::milliseconds { 50 });

    pacer.setSuspended(FramePacingSuspension::Minimized, true);
    CHECK(pacer.activity() == FramePacingActivity::Minimized);
    CHECK(FramePacer::targetInterval(pacer.activity(), pacer.frameRateLimit()) ==
        std::chrono::milliseconds { 200 });

    pacer.setSuspended(FramePacingSuspension::Backgrounded, true);
    CHECK(pacer.activity() == FramePacingActivity::Backgrounded);
    pacer.setSuspended(FramePacingSuspension::Backgrounded, false);
    CHECK(pacer.activity() == FramePacingActivity::Minimized);
    pacer.setSuspended(FramePacingSuspension::Minimized, false);
    CHECK(pacer.activity() == FramePacingActivity::Unfocused);
    pacer.setSuspended(FramePacingSuspension::Unfocused, false);
    CHECK(pacer.activity() == FramePacingActivity::Focused);
}

void testUnlimitedForegroundDoesNotBusyWaitWhenThrottled()
{
    using namespace sokoban;
    CHECK(FramePacer::targetInterval(FramePacingActivity::Focused, 0) ==
        std::chrono::nanoseconds::zero());
    CHECK(FramePacer::targetInterval(FramePacingActivity::Unfocused, 0) ==
        std::chrono::milliseconds { 50 });
    CHECK(FramePacer::targetInterval(FramePacingActivity::Minimized, 0) ==
        std::chrono::milliseconds { 200 });
}

void testRestStartsAfterAQuietWhile()
{
    using namespace sokoban;
    using namespace std::chrono_literals;
    const std::chrono::steady_clock::time_point start {};
    constexpr auto quiet = std::chrono::seconds(config::restingAfterSeconds);
    RestTimer timer(start);
    CHECK(!timer.resting(start) && !timer.resting(start + quiet - 1ms));
    CHECK(timer.resting(start + quiet));
    timer.pressed(start + quiet);
    CHECK(!timer.resting(start + quiet + 1ms) && timer.resting(start + quiet + quiet));
    // What was set in motion is seen to its end, but a patrol has none.
    constexpr auto patient = std::chrono::seconds(config::restingInMotionAfterSeconds);
    for (auto now = start + quiet; now < start + quiet + patient; now += 100ms) {
        timer.moved(now);
        CHECK(!timer.resting(now));
    }
    timer.moved(start + quiet + patient);
    CHECK(timer.resting(start + quiet + patient));
}

void testDeadlinesKeepTheRate()
{
    using namespace sokoban;
    using namespace std::chrono_literals;
    const std::chrono::steady_clock::time_point start {};
    constexpr std::chrono::nanoseconds interval = 10ms;
    // A frame that was done early or woke late does not move the schedule.
    CHECK(FramePacer::nextDeadline(start, start + 2ms, interval) == start + 10ms);
    CHECK(FramePacer::nextDeadline(start, start + 13ms, interval) == start + 10ms);
    CHECK(FramePacer::nextDeadline(start + 10ms, start + 15ms, interval) == start + 20ms);
    // A long stall is not made up for with a burst of frames.
    CHECK(FramePacer::nextDeadline(start, start + 500ms, interval) == start + 500ms);
    // A schedule left from a much slower rate does not hold up a faster one.
    CHECK(FramePacer::nextDeadline(start + 200ms, start, interval) == start + 10ms);
}

} // namespace

int main()
{
    testRestStartsAfterAQuietWhile();
    testDeadlinesKeepTheRate();
    testPresentationPolicyUsesOnlyRequestedSafeModes();
    testFramePacerPrioritizesLifecycleThrottles();
    testUnlimitedForegroundDoesNotBusyWaitWhenThrottled();

    if (failures == 0) {
        std::cout << "FramePacingTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "FramePacingTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
