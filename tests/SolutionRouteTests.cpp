#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/GameplayRoute.hpp"
#include "engine/LevelCatalog.hpp"
#include "engine/SolutionRoute.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#ifndef SOKOBAN_TEST_SOURCE_DIR
#error "SOKOBAN_TEST_SOURCE_DIR must name the repository root"
#endif

namespace {

using namespace sokoban;

void writeText(const std::filesystem::path& path, std::string_view text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!output) throw std::runtime_error("cannot write fixture");
}

std::string readText(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
}

void writeScreen(const std::filesystem::path& path, const Level::Definition& definition)
{
    std::string text;
    for (const auto& line : Level::serializeDefinition(definition)) text += line + '\n';
    writeText(path, text);
}

struct Fixtures {
    std::filesystem::path levels;
    std::filesystem::path solutions;
    solution::Solution timed;

    explicit Fixtures(const std::filesystem::path& root)
        : levels(root / "levels"), solutions(root / "solutions")
    {
        const Level::Definition definition { .layers = { { "..." }, { "C E" } } };
        const auto level = Level::loadFromDefinition(definition, "route fixture");
        writeScreen(screenFilePath(levelDirectoryPath(levels, 0), 0), definition);
        writeScreen(screenFilePath(levelDirectoryPath(levels, 0), 1), definition);
        const std::vector<solution::Input> steps { solution::Input::Right, solution::Input::Right };
        const auto legacy = solution::record(level, definition, steps, "fixture legacy");
        if (!legacy.solved) throw std::runtime_error(legacy.error);
        writeText(solutions / solution::fileNameFor({ 0, 0 }), solution::serialize(legacy.solution));
        std::vector<solution::TimedFrame> frames(100);
        for (auto& frame : frames) {
            frame.input.right.down = true;
            frame.elapsedSeconds = 0.02f;
        }
        frames.front().input.right.pressed = true;
        const auto recording = solution::recordTimed(level, definition, frames, "fixture timed", nullptr, false);
        if (!recording.solved) throw std::runtime_error(recording.error);
        timed = recording.solution;
        writeText(solutions / solution::fileNameFor({ 0, 1 }), solution::serialize(timed));
    }
};

void verifyRenderedFrames(const SolutionRoutePlan& plan, const std::filesystem::path& levels,
    const AnimationCatalog* animations = nullptr)
{
    std::string finals;
    std::size_t count = 0;
    for (const auto& segment : plan.segments) {
        const auto definition = Level::loadDefinitionFromFile(screenFilePath(
            levelDirectoryPath(levels, segment.location.level), segment.location.screen));
        const auto level = Level::loadFromDefinition(definition, "independent plan replay");
        GameplaySession session;
        session.reset(level);
        GameplayPresentation presentation;
        presentation.setAnimationCatalog(animations);
        presentation.resetEntities(session.state());
        for (const auto& frame : segment.frames) {
            auto rates = session.stepRates();
            rates.robot = frame.robotStepRate;
            session.setStepRates(rates);
            presentation.advanceClocks(frame.elapsedSeconds,
                session.moving() && session.activeAction().reversed);
            (void)GameplayLoop::update(level, session, presentation, frame.input,
                frame.elapsedSeconds, segment.playingDraft);
            CHECK(solutionRouteStateFingerprint(session) == frame.stateFingerprint);
            ++count;
        }
        CHECK(rules::isAtUnlockedEnd(level, session.state()));
        finals += solutionRouteStateFingerprint(session) + '\n';
    }
    CHECK(count == plan.frameCount);
    CHECK(gameplayRouteTextFingerprint(finals) == plan.expectedFinalAggregate);
}

void testDefinitionAndManagedLibrary()
{
    TEST("solution route definitions and managed library");
    ScopedTestDirectory temp("sokoban-solution-route-library");
    const SolutionRoute route { .name = "Two boards", .screens = { { 1, 2 }, { 0, 1 } }, .randomSeed = 123 };
    const auto text = serializeSolutionRoute(route);
    CHECK(parseSolutionRoute(text) == route);
    CHECK(validSolutionRouteSlug("route-2_A"));
    for (const auto slug : { "", "../escape", "route/name", "C:drive", ".hidden", " route", "bad name" }) {
        CHECK(!validSolutionRouteSlug(slug));
        checkThrows([&] { (void)saveSolutionRoute(temp.path(), slug, route); }, "invalid managed filename");
    }
    auto duplicate = route;
    duplicate.screens.push_back(duplicate.screens.front());
    checkThrows([&] { (void)serializeSolutionRoute(duplicate); }, "duplicate screen");
    auto empty = route;
    empty.screens.clear();
    checkThrows([&] { (void)serializeSolutionRoute(empty); }, "empty route");
    auto badName = route;
    badName.name = "bad\nname";
    checkThrows([&] { (void)serializeSolutionRoute(badName); }, "control character in name");
    checkThrows([&] { (void)parseSolutionRoute("{\"schema\":1,\"schema\":2}"); }, "duplicate JSON field");
    checkThrows([&] { (void)parseSolutionRoute(text.substr(0, text.size() / 2)); }, "truncated definition");
    const auto file = saveSolutionRoute(temp.path(), "route", route, false);
    CHECK(loadSolutionRoute(file) == route);
    checkThrows([&] { (void)saveSolutionRoute(temp.path(), "route", route, false); }, "Save As preserves existing route");
    CHECK(readText(file) == text);
    auto edited = route;
    edited.name = "Edited";
    (void)saveSolutionRoute(temp.path(), "route", edited);
    CHECK(loadSolutionRoute(file) == edited);
    writeText(temp.path() / "broken.json", "{");
    const auto listed = listSolutionRoutes(temp.path());
    CHECK(listed.size() == 2);
    CHECK(!listed[0].route && !listed[0].error.empty());
    CHECK(listed[1].route == edited);
    removeSolutionRoute(temp.path(), "route");
    CHECK(!std::filesystem::exists(file));
    checkThrows([&] { removeSolutionRoute(temp.path(), "../broken"); }, "delete cannot escape managed root");
    CHECK(std::filesystem::exists(temp.path() / "broken.json"));
}

void testCompilationAndSourceIdentity()
{
    TEST("legacy and timed solutions compile to actual gameplay frames in selected order");
    ScopedTestDirectory temp("sokoban-solution-route-compiler");
    Fixtures fixture(temp.path());
    const SolutionRoute route { .name = "Mixed", .screens = { { 0, 1 }, { 0, 0 } } };
    const auto sources = scanSolutionRouteSources(fixture.levels, fixture.solutions);
    CHECK(sources.size() == 2 && sources[0].available() && sources[1].available());
    CHECK(!sources[0].timed && sources[1].timed);
    const auto plan = compileSolutionRoute(route, fixture.levels, fixture.solutions);
    CHECK(plan.segments.size() == 2 && plan.frameCount > 0);
    CHECK(plan.segments[0].location == LevelLocation({ 0, 1 }));
    CHECK(!plan.segments[0].playingDraft && plan.segments[1].playingDraft);
    CHECK(plan.segments[0].frames.size() == fixture.timed.timed->frames.size());
    for (std::size_t i = 0; i < plan.segments[0].frames.size(); ++i) {
        CHECK(plan.segments[0].frames[i].elapsedSeconds == fixture.timed.timed->frames[i].elapsedSeconds);
        CHECK(plan.segments[0].frames[i].input == fixture.timed.timed->frames[i].input);
    }
    for (const auto& frame : plan.segments[1].frames) CHECK(frame.elapsedSeconds == 1.0f / 60.0f);
    verifyRenderedFrames(plan, fixture.levels);
    CHECK(compileSolutionRoute(route, fixture.levels, fixture.solutions).fingerprint == plan.fingerprint);
    auto renamed = route;
    renamed.name = "Display name changed";
    CHECK(compileSolutionRoute(renamed, fixture.levels, fixture.solutions).fingerprint == plan.fingerprint);
    auto reseeded = route;
    ++reseeded.randomSeed;
    CHECK(compileSolutionRoute(reseeded, fixture.levels, fixture.solutions).fingerprint != plan.fingerprint);
    const auto path = fixture.solutions / solution::fileNameFor({ 0, 0 });
    const auto original = readText(path);
    writeText(path, original + "\n");
    const auto changed = compileSolutionRoute(route, fixture.levels, fixture.solutions);
    CHECK(changed.fingerprint != plan.fingerprint && changed.solutionsFingerprint != plan.solutionsFingerprint);
    std::filesystem::remove(path);
    const auto missing = scanSolutionRouteSources(fixture.levels, fixture.solutions);
    CHECK(!missing[0].available() && missing[1].available());
    checkThrows([&] { (void)compileSolutionRoute(route, fixture.levels, fixture.solutions); }, "missing selection fails whole plan");
    auto stale = solution::parse(original);
    ++stale.levelDigest;
    writeText(path, solution::serialize(stale));
    CHECK(!scanSolutionRouteSources(fixture.levels, fixture.solutions)[0].available());
    checkThrows([&] { (void)compileSolutionRoute(route, fixture.levels, fixture.solutions); }, "stale selection fails whole plan");
}

void testEveryCurrentSolutionCompilesAndReplays()
{
    TEST("all shipped solution formats compile and replay with actual animation timings");
    const std::filesystem::path root = SOKOBAN_TEST_SOURCE_DIR;
    const auto animations = solution::loadReplayAnimationCatalog(root / "assets");
    CHECK(animations.has_value());
    if (!animations) return;
    const auto sources = scanSolutionRouteSources(root / "levels", root / "solutions", &*animations);
    SolutionRoute route { .name = "Every current solution" };
    for (const auto& source : sources) {
        CHECK_MESSAGE(source.available(), source.error.c_str());
        if (source.available()) route.screens.push_back(source.location);
    }
    CHECK(!route.screens.empty());
    const auto plan = compileSolutionRoute(route, root / "levels", root / "solutions", &*animations);
    CHECK(plan.segments.size() == sources.size());
    verifyRenderedFrames(plan, root / "levels", &*animations);
    std::cout << "Compiled " << plan.segments.size() << " solutions into " << plan.frameCount << " actual gameplay frames\n";
}

} // namespace

int main()
{
    try {
        testDefinitionAndManagedLibrary();
        testCompilationAndSourceIdentity();
        testEveryCurrentSolutionCompilesAndReplays();
    } catch (const std::exception& error) {
        std::cerr << "FAIL [" << currentTest << "]: " << error.what() << '\n';
        return 1;
    }
    if (failures != 0) return 1;
    std::cout << "SolutionRouteTests: " << checks << " checks passed\n";
    return 0;
}
