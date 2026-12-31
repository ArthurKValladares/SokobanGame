// Draws the developer windows that need no GPU and presses their buttons with
// mouse events. Once a window has settled, its frames may take no memory.
#include "ScopedTestDirectory.hpp"
#include "SolutionRouteFixture.hpp"
#include "TestHarness.hpp"

#include "engine/AllocationTracker.hpp"
#include "engine/AnimationCatalog.hpp"
#include "engine/DemoList.hpp"
#include "engine/DemoListDebugUi.hpp"
#include "engine/Log.hpp"
#include "engine/LogDebugUi.hpp"
#include "engine/Profiler.hpp"
#include "engine/ProfilerDebugUi.hpp"
#include "engine/SolutionRouteDebugUi.hpp"
#include "engine/Tuning.hpp"
#include "engine/TuningDebugUi.hpp"

#if SOKOBAN_ENABLE_DEBUG_UI
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {

using namespace sokoban;

class WindowTest {
public:
    explicit WindowTest(std::function<void()> draw)
        : draw_(std::move(draw))
        , previousContext_(ImGui::GetCurrentContext())
        , context_(ImGui::CreateContext())
    {
        ImGui::SetCurrentContext(context_);
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.DisplaySize = { 1600.0f, 3000.0f };
        io.DeltaTime = 1.0f / 60.0f;
        io.Fonts->Build();
        io.Fonts->SetTexID(1);
        frame();
        frame();
    }

    ~WindowTest()
    {
        ImGui::DestroyContext(context_);
        ImGui::SetCurrentContext(previousContext_);
    }

    WindowTest(const WindowTest&) = delete;
    WindowTest& operator=(const WindowTest&) = delete;

    // Draws the window and keeps the text it shows. Returns the middle of a
    // widget, if that is asked for and on screen.
    std::optional<ImVec2> frame(ImGuiID widget = 0)
    {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({ 0, 0 });
        ImGui::SetNextWindowSize({ 1500, 2900 });
        ImGui::Begin(windowName, nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        if (widget != 0) {
            // Navigation records the bounds of the widget that has it.
            context_->NavWindow = window;
            ImGui::SetNavID(widget, ImGuiNavLayer_Main, window->NavRootFocusScopeId, ImRect());
            context_->NavIdIsAlive = false;
        }
        ImGui::LogToBuffer(0);
        allocationTracker::beginFrame(static_cast<std::uint64_t>(ImGui::GetFrameCount()));
        draw_();
        allocationTracker::endFrame();
        text_ = context_->LogBuffer.c_str();
        ImGui::LogFinish();
        std::optional<ImVec2> center;
        if (widget != 0 && context_->NavId == widget && context_->NavIdIsAlive) {
            center = ImGui::WindowRectRelToAbs(window, window->NavRectRel[ImGuiNavLayer_Main]).GetCenter();
        }
        ImGui::End();
        ImGui::Render();
        return center;
    }

    // `owner` is the object whose address the window uses as an ID scope.
    void click(const char* label, const void* owner = nullptr)
    {
        ImGuiWindow* window = ImGui::FindWindowByName(windowName);
        const ImGuiID scope = owner != nullptr ? window->GetID(owner) : window->ID;
        const auto center = frame(ImHashStr(label, 0, scope));
        if (!center) throw std::runtime_error(std::string("Missing control: ") + label);
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(center->x, center->y);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    }

    void type(const char* text)
    {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
    }

    [[nodiscard]] bool shows(std::string_view text)
    {
        frame();
        return text_.find(text) != std::string::npos;
    }

    void checkSteadyFramesTakeNoMemory(const char* name)
    {
        for (int i = 0; i < 4; ++i) frame();
        allocationTracker::reset();
        for (int i = 0; i < 16; ++i) frame();
        const auto totals = allocationTracker::totals();
        CHECK_MESSAGE(totals.count == 0, name);
        if (totals.count != 0) allocationTracker::writeReport(stdout);
    }

private:
    static constexpr const char* windowName = "Developer window";

    std::function<void()> draw_;
    ImGuiContext* previousContext_;
    ImGuiContext* context_;
    std::string text_;
};

void theTrackerCountsAWindowsAllocations()
{
    TEST("the allocation checks below would notice an allocation");
    std::string kept;
    WindowTest window([&] { kept = std::string(100, 'x') + "y"; });
    allocationTracker::reset();
    window.frame();
    CHECK(allocationTracker::totals().count > 0);
}

void logWindowFiltersWhatItShows()
{
    TEST("the log window filters by level and text, and follows new messages");
    log::reset();
    log::configure({ .stderrEnabled = false });
    log::setHistoryEnabled(true);
    log::info(log::Category::Audio) << "opened the device";
    log::warning(log::Category::Assets) << "a slow file";
    log::error(log::Category::Audio) << "first line\nsecond line";

    LogDebugUi ui;
    WindowTest window([&] { ui.draw(); });
    CHECK(window.shows("3 visible / 3 retained"));
    CHECK(window.shows("[multiline]") && !window.shows("second line"));
    window.checkSteadyFramesTakeNoMemory("log window");

    window.click("INFO");
    CHECK(window.shows("2 visible / 3 retained") && !window.shows("opened the device"));
    window.click("INFO");
    log::info(log::Category::Editor) << "a later message";
    CHECK(window.shows("4 visible / 4 retained") && window.shows("a later message"));

    // Every word is looked for in the message, the level and the category.
    window.click("##LogSearch");
    window.type("audio error");
    CHECK(window.shows("1 visible / 4 retained") && window.shows("first line"));

    window.click("Pause");
    log::error(log::Category::Audio) << "while paused";
    CHECK(window.shows("1 visible / 4 retained"));
    window.click("Pause");
    CHECK(window.shows("2 visible / 5 retained"));
    window.click("Clear");
    CHECK(window.shows("0 visible / 0 retained"));
    log::reset();
}

void tuningWindowRevertsASection()
{
    TEST("the tuning window counts and reverts a section's edits");
    CHECK(!tuning::entries().empty());
    const auto entry = std::ranges::find(tuning::entries(), tuning::Kind::Float, &tuning::Entry::kind);
    if (entry == tuning::entries().end()) return;

    ScopedTestDirectory directory("sokoban-tuning-window");
    TuningDebugUi ui(directory.path());
    WindowTest window([&] { ui.draw(); });
    CHECK(window.shows(entry->section->title) && !window.shows("unsaved)"));
    window.checkSteadyFramesTakeNoMemory("tuning window");

    float& value = *static_cast<float*>(entry->value);
    value = entry->saved.x + 1.0f;
    CHECK(window.shows("(1 unsaved)"));
    window.checkSteadyFramesTakeNoMemory("tuning window with an edit");
    window.click("Revert all", entry->section);
    CHECK(value == entry->saved.x);
    CHECK(!window.shows("unsaved)"));
}

RenderStats busyStats()
{
    const auto timing = [](double milliseconds) {
        return RenderPhaseTiming { .available = true, .samples = 120, .latestMilliseconds = milliseconds,
            .averageMilliseconds = milliseconds, .p95Milliseconds = milliseconds, .p99Milliseconds = milliseconds };
    };
    RenderStats stats;
    stats.cpuFrameTiming = timing(20.0);
    stats.gpuFrameTiming = timing(9.0);
    stats.scenePreparationTiming = timing(8.0);
    stats.gpuTimestampsSupported = true;
    stats.gpuShadowTiming = timing(4.0);
    stats.processMemoryAvailable = true;
    stats.gpuMemoryHeapCount = 2;
    for (auto& heap : stats.gpuMemoryHeaps) heap = { .usageBytes = 50, .budgetBytes = 100 };
    return stats;
}

void profilerWindowShowsTheLatestFrame()
{
    TEST("the profiler window shows the latest frame and what to look into");
    CpuProfiler& profiler = CpuProfiler::instance();
    profiler.setEnabled(true);
    profiler.setPaused(false);
    profiler.clearCapture();
    RenderStats stats = busyStats();
    ProfilerDebugUi ui;
    const auto capture = [&] {
        profiler.beginFrame(++stats.frameIndex);
        {
            CpuProfileScope outer("Window test outer scope");
            CpuProfileScope inner("Window test inner scope");
        }
        profiler.endFrame();
    };
    WindowTest window([&] { ui.draw(stats); });
    CHECK(window.shows("CPU timeline is waiting for a captured frame."));
    // Until the histories are full.
    for (int i = 0; i < 250; ++i) {
        capture();
        window.frame();
    }
    CHECK(window.shows("Window test inner scope"));
    CHECK(window.shows("[high] CPU frame time exceeds the target"));
    CHECK(window.shows("Evidence: CPU p95/latest is 20.00 ms against a 16.67 ms budget; GPU is 9.00 ms."));
    CHECK(window.shows("GPU shadows"));
    CHECK(window.shows("Process resident MiB"));
    window.checkSteadyFramesTakeNoMemory("profiler window");

    window.click("Pause capture");
    CHECK(profiler.paused());
    window.click("Clear history");
    CHECK(window.shows("CPU timeline is waiting for a captured frame."));
    profiler.setPaused(false);
    profiler.setEnabled(false);
}

void routeWindowSavesAndRunsARoute()
{
    TEST("the routes window makes, saves, runs and renames a route");
    ScopedTestDirectory directory("sokoban-route-window");
    const solutionRouteFixture::Fixtures fixture(directory.path());
    const auto routes = directory.path() / "profiling" / "routes";
    const AnimationCatalog animations;
    SolutionRouteDebugUi ui(fixture.campaignRoot);
    std::string_view unavailable;
    std::filesystem::path run;
    WindowTest window([&] {
        const std::filesystem::path* file =
            ui.draw({ .animations = animations, .runUnavailable = unavailable });
        if (file != nullptr) run = *file;
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!window.shows("Checked 2 puzzles; 2 solutions available.")) {
        if (std::chrono::steady_clock::now() > deadline) throw std::runtime_error("The route scan did not finish");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(window.shows("No saved routes.") && window.shows("0 selected / 2 available / 2 total"));
    CHECK(window.shows("Use 1-64 letters"));
    window.checkSteadyFramesTakeNoMemory("routes window");

    window.click("All available", &ui);
    window.click("Name", &ui);
    window.type("both");
    CHECK(window.shows("2 selected") && window.shows("Unsaved changes"));
    window.click("Run saved route", &ui);
    CHECK(run.empty());
    window.click("Save route", &ui);
    CHECK(window.shows("Saved both.") && !window.shows("Unsaved changes"));
    CHECK(loadSolutionRoute(routes / "both.json").puzzles == std::vector<PuzzleId>({ { 0 }, { 2 } }));
    window.checkSteadyFramesTakeNoMemory("routes window with a route");

    unavailable = "Not now.";
    window.click("Run saved route", &ui);
    CHECK(run.empty() && window.shows("Not now."));
    unavailable = {};
    window.click("Run saved route", &ui);
    CHECK(run == routes / "both.json");

    // A new name moves the file.
    window.click("Name", &ui);
    window.type("2");
    window.click("Save route", &ui);
    CHECK(window.shows("Saved both2."));
    CHECK(std::filesystem::exists(routes / "both2.json") && !std::filesystem::exists(routes / "both.json"));

    window.click("None", &ui);
    CHECK(window.shows("Select at least one puzzle"));
    window.click("Revert changes", &ui);
    CHECK(window.shows("2 selected") && window.shows("Reverted unsaved changes."));
    window.click("New route", &ui);
    CHECK(window.shows("0 selected") && window.shows("both2"));
}

void demoWindowEditsTheList()
{
    TEST("the demo window shows and saves the list of levels");
    ScopedTestDirectory directory("sokoban-demo-window");
    const auto file = directory.path() / "demo" / "demo.json";
    DemoList list { .title = "Demo" };
    list.groups = { { .name = "Start", .levels = {} } };
    list.add(0, "one", "Old Name").name = "First Steps";
    list.add(0, "gone", "Gone");
    saveDemoList(file, list);
    DemoListDebugUi ui(directory.path());
    int asked = 0;
    WindowTest window([&] {
        ui.draw([&] {
            ++asked;
            return std::vector<DemoListDebugUi::Level> {
                { "two", "Second", std::nullopt }, { "one", "Regular", 12 } };
        });
    });
    CHECK(window.shows("Regular (puzzle 12)") && window.shows("Second") && window.shows("Gone (deleted)"));
    CHECK(window.shows("The level 'Gone' is not in the Maker any more.") && asked == 1);
    window.checkSteadyFramesTakeNoMemory("demo window");
    CHECK(!ui.dirty());

    window.click("Title of the demo", &ui);
    window.type("2");
    CHECK(ui.dirty() && window.shows("Unsaved changes"));
    window.click("Revert", &ui);
    CHECK(!ui.dirty());
    window.click("Add group", &ui);
    CHECK(window.shows("Group 2, 0 levels") && window.shows("The group 'Group 2' has no levels."));
    window.checkSteadyFramesTakeNoMemory("demo window with changes");
    window.click("Save", &ui);
    CHECK(!ui.dirty() && loadDemoList(file).groups.size() == 2);
}

} // namespace
#endif

int main()
{
#if SOKOBAN_ENABLE_DEBUG_UI
    try {
        allocationTracker::setWarmup(0);
        theTrackerCountsAWindowsAllocations();
        logWindowFiltersWhatItShows();
        tuningWindowRevertsASection();
        profilerWindowShowsTheLatestFrame();
        routeWindowSavesAndRunsARoute();
        demoWindowEditsTheList();
    } catch (const std::exception& error) {
        std::cerr << "Developer window test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << checks << " developer window checks, " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
#else
    std::cout << "Developer windows are disabled in this build\n";
    return 77;
#endif
}
