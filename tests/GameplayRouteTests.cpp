#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/GameplayRoute.hpp"
#include "engine/PlayerProfile.hpp"
#include "engine/Time.hpp"

#include <nlohmann/json.hpp>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <string>
#include <thread>

namespace {

using Json = nlohmann::json;

sokoban::GameplayRoute exampleRoute()
{
    return {
        .initialProfile = sokoban::PlayerProfile {}.serialize(),
        .contentFingerprint = sokoban::gameplayRouteTextFingerprint("content"),
        .initialStateFingerprint = sokoban::gameplayRouteTextFingerprint("initial state"),
        .settingsFingerprint = sokoban::gameplayRouteTextFingerprint("settings"),
        .randomSeed = 0x51a7U,
        .frames = {
            { 0.0f, { 1U, 3U }, sokoban::gameplayRouteTextFingerprint("state 1") },
            { 1.0f / 144.0f, { 128U, 4U }, sokoban::gameplayRouteTextFingerprint("state 2") },
            { sokoban::SimulationTiming::maximumDeltaSeconds, { 0U, 0U },
                sokoban::gameplayRouteTextFingerprint("state 3") },
        },
    };
}

void writeText(const std::filesystem::path& path, std::string_view text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out) {
        throw std::runtime_error("Could not write test fixture");
    }
}

std::string readText(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
}

void testInputWireContract()
{
    TEST("the gameplay/view wire masks preserve every pressed and held input");
    sokoban::InputRouter::Frame source;
    source.gameplay = {
        .up = { true, false }, .down = { false, true },
        .left = { true, false }, .right = { false, true },
        .undoPressed = true, .undoDown = false,
        .restartPressed = true, .cycleHeroPressed = false,
        .interactPressed = true, .dismissPressed = false,
        .handleGemPressed = true,
    };
    source.showTopDownView = true;
    source.showOverworldMap = false;
    source.previewPuzzle = true;
    const auto packed = sokoban::packGameplayRouteInput(source);
    CHECK(packed.gameplay == (1U | 8U | 16U | 128U | 256U | 1024U | 4096U | 16384U));
    CHECK(packed.views == 5U);
    const auto restored = sokoban::unpackGameplayRouteInput(packed);
    CHECK(restored.gameplay == source.gameplay);
    CHECK(restored.showTopDownView && !restored.showOverworldMap && restored.previewPuzzle);
    for (uint32_t bit = 0; bit < 15; ++bit) {
        const sokoban::GameplayRouteInput input { 1U << bit, 7U };
        CHECK(sokoban::packGameplayRouteInput(sokoban::unpackGameplayRouteInput(input)) == input);
    }
    const sokoban::GameplayRouteInput all { sokoban::gameplayRouteGameplayMask,
        sokoban::gameplayRouteViewMask };
    CHECK(sokoban::packGameplayRouteInput(sokoban::unpackGameplayRouteInput(all)) == all);

    source.title.confirm = true;
    source.options.confirm = true;
    source.pointer.primaryDown = true;
    source.editor.savePressed = true;
    source.toggleMakerPlaytestPressed = true;
    CHECK(sokoban::packGameplayRouteInput(source) == packed);
    const auto gameplayOnly = sokoban::unpackGameplayRouteInput(packed);
    CHECK(!gameplayOnly.title.confirm && !gameplayOnly.options.confirm);
    CHECK(!gameplayOnly.pointer.primaryDown && !gameplayOnly.editor.savePressed);
    CHECK(!gameplayOnly.toggleMakerPlaytestPressed);
    checkThrows([] { (void)sokoban::unpackGameplayRouteInput({ 1U << 15U, 0 }); },
        "unknown gameplay bits are rejected");
    checkThrows([] { (void)sokoban::unpackGameplayRouteInput({ 0, 8 }); },
        "unknown view bits are rejected");
}

void testCanonicalRoundTrip()
{
    TEST("canonical route identity survives outer JSON formatting and exact float roundtrip");
    const auto original = exampleRoute();
    const auto text = sokoban::serializeGameplayRoute(original);
    const auto decoded = sokoban::parseGameplayRoute(text);
    CHECK(decoded.initialProfile == original.initialProfile);
    CHECK(decoded.contentFingerprint == original.contentFingerprint);
    CHECK(decoded.initialStateFingerprint == original.initialStateFingerprint);
    CHECK(decoded.settingsFingerprint == original.settingsFingerprint);
    CHECK(decoded.randomSeed == original.randomSeed);
    CHECK(decoded.frames.size() == original.frames.size());
    for (std::size_t index = 0; index < original.frames.size(); ++index) {
        CHECK(decoded.frames[index].wallSeconds == original.frames[index].wallSeconds);
        CHECK(decoded.frames[index].input == original.frames[index].input);
        CHECK(decoded.frames[index].stateFingerprint == original.frames[index].stateFingerprint);
    }
    const auto compact = Json::parse(text).dump();
    CHECK(sokoban::gameplayRouteFingerprint(sokoban::parseGameplayRoute(compact)) ==
        sokoban::gameplayRouteFingerprint(original));
    CHECK(sokoban::serializeGameplayRoute(decoded) == text);
    CHECK(sokoban::gameplayRouteTextFingerprint("") == "cbf29ce484222325");
    CHECK(sokoban::gameplayRouteTextFingerprint("a") == "af63dc4c8601ec8c");
}

void testMalformedRoutes()
{
    TEST("malformed, coercing and tampered routes never become a partial replay");
    const auto text = sokoban::serializeGameplayRoute(exampleRoute());
    const auto valid = Json::parse(text);
    const auto reject = [&](auto mutate, const char* label) {
        auto document = valid;
        mutate(document);
        checkThrows([&] { (void)sokoban::parseGameplayRoute(document.dump()); }, label);
    };
    reject([](Json& value) { value["schema_version"] = 2; }, "future route version");
    reject([](Json& value) { value["schema_version"] = true; }, "coercing route version");
    reject([](Json& value) { value["unexpected"] = 1; }, "unknown root field");
    reject([](Json& value) { value.erase("random_seed"); }, "missing root field");
    reject([](Json& value) { value["random_seed"] = uint64_t { 1 } << 32U; }, "seed overflow");
    reject([](Json& value) { value["frame_count"] = 1; }, "frame count mismatch");
    reject([](Json& value) { value["frame_count"] = 0; value["frames"] = Json::array(); }, "empty route");
    reject([](Json& value) { value["frame_count"] = sokoban::gameplayRouteMaximumFrames + 1; }, "frame count bound");
    reject([](Json& value) { value["frames"][0]["unknown"] = 0; }, "unknown frame field");
    reject([](Json& value) { value["frames"][0]["wall_seconds"] = true; }, "boolean duration");
    reject([](Json& value) { value["frames"][0]["wall_seconds"] = -0.001; }, "negative duration");
    reject([](Json& value) { value["frames"][0]["wall_seconds"] = 0.101; }, "oversized duration");
    reject([](Json& value) { value["frames"][0]["wall_seconds"] = 1e300; }, "duration overflow");
    reject([](Json& value) { value["frames"][0]["gameplay"] = 1U << 14U; }, "unsupported gameplay bit");
    reject([](Json& value) { value["frames"][0]["views"] = -1; }, "negative view mask");
    reject([](Json& value) { value["frames"][0]["views"] = 8; }, "unsupported view bit");
    reject([](Json& value) { value["content_fingerprint"] = "123"; }, "malformed content fingerprint");
    reject([](Json& value) { value["frames"][0]["state_fingerprint"] = "ABCDEFGHIJKLMNOP"; }, "malformed state fingerprint");
    reject([](Json& value) { value["frames"][0]["wall_seconds"] = 0.01; }, "payload checksum mismatch");
    reject([](Json& value) { value["initial_profile"] = "{}"; }, "invalid initial profile");

    std::string duplicate = text;
    const auto version = duplicate.find("\"schema_version\"");
    duplicate.insert(version, "\"schema_version\":1,");
    checkThrows([&] { (void)sokoban::parseGameplayRoute(duplicate); }, "duplicate JSON key");
    std::string nonfinite = text;
    const auto duration = nonfinite.find("\"wall_seconds\":");
    const auto valueStart = nonfinite.find(':', duration) + 1;
    const auto valueEnd = nonfinite.find_first_of(",}\n", valueStart);
    nonfinite.replace(valueStart, valueEnd - valueStart, " NaN");
    checkThrows([&] { (void)sokoban::parseGameplayRoute(nonfinite); }, "nonstandard NaN");
    std::string surrogate = text;
    const auto fingerprint = surrogate.find("\"content_fingerprint\"");
    const auto quote = surrogate.find('"', surrogate.find(':', fingerprint));
    surrogate.replace(quote + 1, 16, "\\ud800");
    checkThrows([&] { (void)sokoban::parseGameplayRoute(surrogate); }, "unpaired Unicode surrogate");
    checkThrows([&] { (void)sokoban::parseGameplayRoute(text.substr(0, text.size() / 2)); }, "truncated route");

    auto bad = exampleRoute();
    bad.frames[0].wallSeconds = std::numeric_limits<float>::infinity();
    checkThrows([&] { (void)sokoban::serializeGameplayRoute(bad); }, "nonfinite source duration");
    bad = exampleRoute();
    bad.initialProfile.insert(1, "\"format\":0,");
    checkThrows([&] { (void)sokoban::serializeGameplayRoute(bad); }, "duplicate key inside profile string");
    bad = exampleRoute();
    bad.frames.clear();
    checkThrows([&] { (void)sokoban::serializeGameplayRoute(bad); }, "empty source route");
    bad = exampleRoute();
    bad.frames.resize(sokoban::gameplayRouteMaximumFrames + 1);
    checkThrows([&] { (void)sokoban::serializeGameplayRoute(bad); }, "bounded source frame count");
}

void testCompleteNoOverwritePublication()
{
    TEST("file publication exposes complete routes and never replaces an existing file");
    ScopedTestDirectory temporary("sokoban-gameplay-route");
    const auto path = temporary.path() / "nested" / "play.route.json";
    const auto route = exampleRoute();
    sokoban::writeGameplayRoute(path, route);
    CHECK(sokoban::gameplayRouteFingerprint(sokoban::loadGameplayRoute(path)) ==
        sokoban::gameplayRouteFingerprint(route));
    const auto first = readText(path);
    auto other = route;
    other.randomSeed += 1;
    checkThrows([&] { sokoban::writeGameplayRoute(path, other); }, "existing route refuses overwrite");
    CHECK(readText(path) == first);
    CHECK(std::distance(std::filesystem::directory_iterator(path.parent_path()),
              std::filesystem::directory_iterator()) == 1);

    const auto raced = temporary.path() / "race.route.json";
    std::atomic<int> successes { 0 };
    std::atomic<int> rejected { 0 };
    const auto writer = [&](const sokoban::GameplayRoute& candidate) {
        try {
            sokoban::writeGameplayRoute(raced, candidate);
            ++successes;
        } catch (const std::exception&) {
            ++rejected;
        }
    };
    std::thread firstWriter([&] { writer(route); });
    std::thread secondWriter([&] { writer(other); });
    firstWriter.join();
    secondWriter.join();
    CHECK(successes == 1 && rejected == 1);
    const auto saved = sokoban::loadGameplayRoute(raced);
    CHECK(saved.randomSeed == route.randomSeed || saved.randomSeed == other.randomSeed);
}

void makeContent(const std::filesystem::path& root)
{
    writeText(root / "manifest.json", "{}");
    writeText(root / "animation_catalog.json", "{}");
    writeText(root / "campaign" / "puzzles" / "puzzle1.scr", "R\n");
    writeText(root / "campaign" / "puzzles" / "puzzle1.json", "{}");
}

void testContentUsesActualSortedBytes()
{
    TEST("content identities use sorted paths and bytes while allowing payload optimizations");
    ScopedTestDirectory temporary("sokoban-route-content");
    const auto first = temporary.path() / "first";
    const auto second = temporary.path() / "second";
    makeContent(first);
    // Different creation order and absolute location must not change identity.
    writeText(second / "campaign" / "puzzles" / "puzzle1.json", "{}");
    writeText(second / "campaign" / "puzzles" / "puzzle1.scr", "R\n");
    writeText(second / "animation_catalog.json", "{}");
    writeText(second / "manifest.json", "{}");
    const auto initial = sokoban::gameplayRouteContentFingerprint(first);
    CHECK(initial == sokoban::gameplayRouteContentFingerprint(second));
    writeText(first / "models" / "hero.glb", "changed model bytes");
    writeText(first / "shaders" / "scene.spv", "changed shader bytes");
    writeText(first / "textures" / "water.png", "changed texture bytes");
    writeText(first / "campaign" / "readme.txt", "not a puzzle definition");
    CHECK(initial == sokoban::gameplayRouteContentFingerprint(first));
    writeText(first / "campaign" / "puzzles" / "puzzle1.scr", "Q\n");
    CHECK(initial != sokoban::gameplayRouteContentFingerprint(first));
    writeText(first / "campaign" / "puzzles" / "puzzle1.scr", "R\n");
    CHECK(initial == sokoban::gameplayRouteContentFingerprint(first));
    writeText(first / "animation_catalog.json", "[]");
    CHECK(initial != sokoban::gameplayRouteContentFingerprint(first));
    writeText(first / "animation_catalog.json", "{}");
    std::filesystem::rename(first / "campaign" / "puzzles" / "puzzle1.scr",
        first / "campaign" / "puzzles" / "puzzle4.scr");
    CHECK(initial != sokoban::gameplayRouteContentFingerprint(first));
    std::filesystem::remove(first / "manifest.json");
    checkThrows([&] { (void)sokoban::gameplayRouteContentFingerprint(first); }, "missing required content file");
}

} // namespace

int main()
{
    try {
        testInputWireContract();
        testCanonicalRoundTrip();
        testMalformedRoutes();
        testCompleteNoOverwritePublication();
        testContentUsesActualSortedBytes();
    } catch (const std::exception& error) {
        std::cerr << "Gameplay route test exception: " << error.what() << '\n';
        return 1;
    }
    if (failures != 0) {
        return 1;
    }
    std::cout << "GameplayRouteTests: passed\n";
    return 0;
}
