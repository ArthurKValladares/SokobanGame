#include "ScopedTestDirectory.hpp"
#include "SolutionRouteFixture.hpp"
#include "TestHarness.hpp"

#include "engine/GameplayRoute.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/Solution.hpp"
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
using solutionRouteFixture::Fixtures;
using solutionRouteFixture::readText;
using solutionRouteFixture::writePuzzle;
using solutionRouteFixture::writeText;

void verifyRenderedFrames(const SolutionRoutePlan& plan, const std::filesystem::path& campaignRoot,
    const AnimationCatalog* animations = nullptr)
{
    std::string finals;
    std::size_t count = 0;
    for (const auto& segment : plan.segments) {
        const auto definition = Puzzle::loadDefinitionFromFile(puzzleFilePath(campaignRoot, segment.location));
        const auto puzzle = Puzzle::loadFromDefinition(definition, "independent plan replay");
        GameplaySession session;
        session.reset(puzzle);
        GameplayPresentation presentation;
        presentation.setAnimationCatalog(animations);
        presentation.resetEntities(session.state());
        for (const auto& frame : segment.frames) {
            presentation.advanceClocks(frame.elapsedSeconds,
                session.moving() && session.activeAction().reversed);
            (void)GameplayLoop::update(puzzle, session, presentation, frame.input,
                frame.elapsedSeconds, segment.playingDraft);
            CHECK(solutionRouteStateFingerprint(session) == frame.stateFingerprint);
            ++count;
        }
        CHECK(rules::isAtUnlockedEnd(puzzle, session.state()));
        finals += solutionRouteStateFingerprint(session) + '\n';
    }
    CHECK(count == plan.frameCount);
    CHECK(gameplayRouteTextFingerprint(finals) == plan.expectedFinalAggregate);
}

void testDefinitionAndManagedLibrary()
{
    TEST("solution route definitions and managed library");
    ScopedTestDirectory temp("sokoban-solution-route-library");
    const SolutionRoute route { .name = "Two boards", .puzzles = { { 8 }, { 2 } }, .randomSeed = 123 };
    const auto text = serializeSolutionRoute(route);
    CHECK(parseSolutionRoute(text) == route);
    const auto old = parseSolutionRoute(R"({"schema":"sokoban.performance.solution_route","schema_version":1,
        "name":"Two boards","random_seed":123,"screens":[{"level":1,"screen":2},{"level":0,"screen":1}]})");
    CHECK(old == route);
    CHECK(validSolutionRouteSlug("route-2_A"));
    for (const auto slug : { "", "../escape", "route/name", "C:drive", ".hidden", " route", "bad name" }) {
        CHECK(!validSolutionRouteSlug(slug));
        checkThrows([&] { (void)saveSolutionRoute(temp.path(), slug, route); }, "invalid managed filename");
    }
    auto duplicate = route;
    duplicate.puzzles.push_back(duplicate.puzzles.front());
    checkThrows([&] { (void)serializeSolutionRoute(duplicate); }, "duplicate puzzle");
    auto empty = route;
    empty.puzzles.clear();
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
    TEST("campaign and draft solutions compile to their recorded gameplay frames in selected order");
    ScopedTestDirectory temp("sokoban-solution-route-compiler");
    Fixtures fixture(temp.path());
    const SolutionRoute route { .name = "Mixed", .puzzles = { { 2 }, { 0 } } };
    const auto sources = scanSolutionRouteSources(fixture.campaignRoot, fixture.solutions);
    CHECK(sources.size() == 2 && sources[0].available() && sources[1].available());
    CHECK(sources[1].inputs == fixture.campaign.run.inputCount);
    const auto plan = compileSolutionRoute(route, fixture.campaignRoot, fixture.solutions);
    CHECK(plan.segments.size() == 2 && plan.frameCount > 0);
    CHECK(plan.segments[0].location == PuzzleId({ 2 }));
    CHECK(!plan.segments[0].playingDraft && plan.segments[1].playingDraft);
    CHECK(plan.segments[0].frames.size() == fixture.campaign.run.frames.size());
    for (std::size_t i = 0; i < plan.segments[0].frames.size(); ++i) {
        CHECK(plan.segments[0].frames[i].elapsedSeconds == fixture.campaign.run.frames[i].elapsedSeconds);
        CHECK(plan.segments[0].frames[i].input == fixture.campaign.run.frames[i].input);
    }
    for (const auto& frame : plan.segments[1].frames) CHECK(frame.elapsedSeconds == 0.02f);
    verifyRenderedFrames(plan, fixture.campaignRoot);
    CHECK(compileSolutionRoute(route, fixture.campaignRoot, fixture.solutions).fingerprint == plan.fingerprint);
    auto renamed = route;
    renamed.name = "Display name changed";
    CHECK(compileSolutionRoute(renamed, fixture.campaignRoot, fixture.solutions).fingerprint == plan.fingerprint);
    auto reseeded = route;
    ++reseeded.randomSeed;
    CHECK(compileSolutionRoute(reseeded, fixture.campaignRoot, fixture.solutions).fingerprint != plan.fingerprint);
    const auto path = fixture.solutions / solution::fileNameFor({ 0 });
    const auto original = readText(path);
    writeText(path, original + "\n");
    const auto changed = compileSolutionRoute(route, fixture.campaignRoot, fixture.solutions);
    CHECK(changed.fingerprint != plan.fingerprint && changed.solutionsFingerprint != plan.solutionsFingerprint);
    std::filesystem::remove(path);
    const auto missing = scanSolutionRouteSources(fixture.campaignRoot, fixture.solutions);
    CHECK(!missing[0].available() && missing[1].available());
    checkThrows([&] { (void)compileSolutionRoute(route, fixture.campaignRoot, fixture.solutions); }, "missing selection fails whole plan");
    auto stale = solution::parse(original);
    ++stale.puzzleDigest;
    writeText(path, solution::serialize(stale));
    CHECK(!scanSolutionRouteSources(fixture.campaignRoot, fixture.solutions)[0].available());
    checkThrows([&] { (void)compileSolutionRoute(route, fixture.campaignRoot, fixture.solutions); }, "stale selection fails whole plan");
}

void testEveryCurrentSolutionCompilesAndReplays()
{
    TEST("all shipped solutions compile and replay with actual animation timings");
    const std::filesystem::path root = SOKOBAN_TEST_SOURCE_DIR;
    const auto animations = solution::loadReplayAnimationCatalog(root / "assets");
    CHECK(animations.has_value());
    if (!animations) return;
    const auto sources = scanSolutionRouteSources(root / "campaign", root / "solutions", &*animations);
    SolutionRoute route { .name = "Every current solution" };
    for (const auto& source : sources) {
        CHECK_MESSAGE(source.available(), source.error.c_str());
        if (source.available()) route.puzzles.push_back(source.location);
    }
    CHECK(!route.puzzles.empty());
    const auto plan = compileSolutionRoute(route, root / "campaign", root / "solutions", &*animations);
    CHECK(plan.segments.size() == sources.size());
    verifyRenderedFrames(plan, root / "campaign", &*animations);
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
