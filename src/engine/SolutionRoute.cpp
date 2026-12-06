#include "engine/SolutionRoute.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/GameplayRoute.hpp"
#include "engine/LevelCatalog.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace sokoban {
namespace {

using Json = nlohmann::json;
constexpr std::size_t maximumDefinitionBytes = 1024 * 1024;
constexpr std::size_t maximumSourceBytes = 64 * 1024 * 1024;
constexpr float legacyFrameSeconds = 1.0f / 60.0f;

[[noreturn]] void fail(std::string message)
{
    throw std::runtime_error("Solution route: " + std::move(message));
}

std::string locationText(LevelLocation location)
{
    return "level" + std::to_string(location.level) + "/screen" + std::to_string(location.screen);
}

std::string readText(const std::filesystem::path& path, std::size_t maximumBytes)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) fail("cannot read " + path.string());
    const auto size = input.tellg();
    if (size < 0 || static_cast<uint64_t>(size) > maximumBytes) fail("file exceeds size limit: " + path.string());
    std::string text(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    input.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (!input || input.peek() != std::char_traits<char>::eof()) fail("file changed while reading: " + path.string());
    return text;
}

void validateRoute(const SolutionRoute& route)
{
    if (route.name.empty() || route.name.size() > solutionRouteMaximumNameBytes ||
        std::ranges::all_of(route.name, [](unsigned char c) { return c == ' ' || c == '\t'; }) ||
        std::ranges::any_of(route.name, [](unsigned char c) { return c < 0x20 || c == 0x7f; })) {
        fail("name must contain 1..128 bytes of non-control text");
    }
    if (route.screens.empty() || route.screens.size() > solutionRouteMaximumScreens) {
        fail("select between 1 and 256 puzzle screens");
    }
    std::set<std::pair<int, int>> selected;
    for (const auto location : route.screens) {
        if (location.level < 0 || location.screen < 0 ||
            !selected.emplace(location.level, location.screen).second) {
            fail("screen selections must be nonnegative and unique");
        }
    }
}

Json routeJson(const SolutionRoute& route)
{
    validateRoute(route);
    Json screens = Json::array();
    for (const auto location : route.screens) screens.push_back({ { "level", location.level }, { "screen", location.screen } });
    return { { "schema", "sokoban.performance.solution_route" }, { "schema_version", 1 },
        { "name", route.name }, { "random_seed", route.randomSeed }, { "screens", std::move(screens) } };
}

void requireFields(const Json& value, std::initializer_list<std::string_view> fields)
{
    if (!value.is_object() || value.size() != fields.size()) fail("missing or unknown JSON fields");
    for (const auto field : fields) if (!value.contains(std::string(field))) fail("missing field " + std::string(field));
}

uint64_t unsignedNumber(const Json& value, uint64_t maximum)
{
    if (!value.is_number_integer() || (!value.is_number_unsigned() && value.get<int64_t>() < 0)) {
        fail("expected a nonnegative integer");
    }
    const auto number = value.get<uint64_t>();
    if (number > maximum) fail("integer exceeds its limit");
    return number;
}

std::filesystem::path managedPath(const std::filesystem::path& directory, std::string_view slug)
{
    if (!validSolutionRouteSlug(slug)) fail("filename must use 1..64 ASCII letters, digits, '-' or '_'");
    if (directory.empty()) fail("route directory is empty");
    const auto root = std::filesystem::absolute(directory).lexically_normal();
    const auto file = root / (std::string(slug) + ".json");
    const auto status = std::filesystem::symlink_status(file);
    if (std::filesystem::exists(status) && !std::filesystem::is_regular_file(status)) {
        fail("managed route target is not an ordinary file: " + file.string());
    }
    return file;
}

void appendPart(std::string& into, std::string_view bytes)
{
    into += std::to_string(bytes.size());
    into += ':';
    into += bytes;
}

bool matchesExpected(const solution::Step& expected, const GameplaySession& session)
{
    GameState state = expected.state;
    const auto& actual = session.state();
    for (std::size_t i = 0; i < state.players.size() && i < actual.players.size(); ++i) {
        if (!state.players[i].facing) state.players[i].facing = actual.players[i].facing;
    }
    for (std::size_t i = 0; i < state.movables.size() && i < actual.movables.size(); ++i) {
        auto& origin = state.movables[i].crystalOrigin;
        if (origin && actual.movables[i].crystalOrigin && !origin->facing) origin->facing = actual.movables[i].crystalOrigin->facing;
    }
    return state == actual && expected.activeHeroController == session.activeHeroController() &&
        expected.automaticMotionPaused == session.automaticMotionPaused();
}

GameplayLoop::InputFrame inputFor(solution::Input input)
{
    GameplayLoop::InputFrame result;
    switch (input) {
    case solution::Input::Up: result.up.pressed = true; break;
    case solution::Input::Down: result.down.pressed = true; break;
    case solution::Input::Left: result.left.pressed = true; break;
    case solution::Input::Right: result.right.pressed = true; break;
    case solution::Input::CycleHero: result.cycleHeroPressed = true; break;
    case solution::Input::Interact: result.interactPressed = true; break;
    case solution::Input::HandleGem: result.handleGemPressed = true; break;
    case solution::Input::Undo: result.undoPressed = true; break;
    }
    return result;
}

SolutionRouteSegment compileSegment(LevelLocation location, const Level& level,
    const solution::Solution& recorded, const AnimationCatalog* animations, std::size_t& totalFrames)
{
    SolutionRouteSegment segment { .location = location,
        .playingDraft = recorded.timed ? recorded.timed->playingDraft : true };
    GameplaySession session;
    session.reset(level);
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(animations);
    presentation.resetEntities(session.state());
    const auto advance = [&](GameplayLoop::InputFrame input, float seconds, int robotRate) {
        if (totalFrames >= solutionRouteMaximumFrames) fail("compiled route exceeds 216000 frames");
        auto rates = session.stepRates();
        rates.robot = robotRate;
        session.setStepRates(rates);
        presentation.advanceClocks(seconds, session.moving() && session.activeAction().reversed);
        const auto result = GameplayLoop::update(level, session, presentation, input, seconds, segment.playingDraft);
        segment.frames.push_back({ input, seconds, robotRate, solutionRouteStateFingerprint(session) });
        ++totalFrames;
        return result.screenSolved || result.draftSolved;
    };
    if (recorded.timed) {
        const auto& timed = *recorded.timed;
        for (std::size_t index = 0; index < timed.frames.size(); ++index) {
            const auto& frame = timed.frames[index];
            const bool solved = advance(frame.input, frame.elapsedSeconds, 1);
            if (solved != (index + 1 == timed.frames.size())) fail(locationText(location) + ": timed solution wins on a different frame");
        }
        if (session.state() != timed.finalState || session.activeHeroController() != timed.activeHeroController ||
            session.automaticMotionPaused() != timed.automaticMotionPaused) fail(locationText(location) + ": timed final state diverged");
    } else {
        for (std::size_t index = 0; index < recorded.steps.size(); ++index) {
            // The legacy driver waits out the previous patrol's dwell before
            // admitting its next input. Render those waiting frames with motors
            // disabled so no later batch starts while the dwell elapses.
            float waited = 0.0f;
            while (!session.moving()) {
                auto rates = session.stepRates();
                rates.robot = 1;
                session.setStepRates(rates);
                const auto wake = session.timeToNextRobotPatrol();
                if (!wake) break;
                const float seconds = std::min(legacyFrameSeconds, *wake);
                if (!(seconds > 0.0f) || (waited += seconds) > 120.0f) fail(locationText(location) + ": robot dwell did not finish");
                (void)advance({}, seconds, 0);
            }
            (void)advance(inputFor(recorded.steps[index].input), legacyFrameSeconds, 1);
            std::size_t settlingFrames = 0;
            while (session.moving() || !matchesExpected(recorded.steps[index], session)) {
                if (++settlingFrames > 7200) fail(locationText(location) + ": step " + std::to_string(index + 1) + " did not reach its recorded state");
                (void)advance({}, legacyFrameSeconds, 0);
            }
            if (rules::isAtUnlockedEnd(level, session.state()) && index + 1 < recorded.steps.size()) {
                fail(locationText(location) + ": legacy solution wins before its final step");
            }
        }
    }
    if (segment.frames.empty() || !rules::isAtUnlockedEnd(level, session.state())) fail(locationText(location) + ": solution did not finish the puzzle");
    return segment;
}

} // namespace

bool validSolutionRouteSlug(std::string_view slug) noexcept
{
    const auto alphaNumeric = [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    };
    return !slug.empty() && slug.size() <= solutionRouteMaximumSlugBytes && alphaNumeric(slug.front()) &&
        std::ranges::all_of(slug, [&](unsigned char c) { return alphaNumeric(c) || c == '-' || c == '_'; });
}

std::string serializeSolutionRoute(const SolutionRoute& route)
{
    return routeJson(route).dump(2) + '\n';
}

SolutionRoute parseSolutionRoute(std::string_view text)
{
    if (text.empty() || text.size() > maximumDefinitionBytes) fail("definition is empty or too large");
    std::vector<std::set<std::string>> keys;
    const auto parsed = Json::parse(text, [&](int, Json::parse_event_t event, Json& value) {
        if (event == Json::parse_event_t::object_start) keys.emplace_back();
        else if (event == Json::parse_event_t::object_end) keys.pop_back();
        else if (event == Json::parse_event_t::key && !keys.back().insert(value.get<std::string>()).second) fail("duplicate JSON key");
        return true;
    });
    requireFields(parsed, { "schema", "schema_version", "name", "random_seed", "screens" });
    if (parsed.at("schema") != "sokoban.performance.solution_route" || unsignedNumber(parsed.at("schema_version"), 1) != 1) fail("unsupported definition schema");
    if (!parsed.at("name").is_string() || !parsed.at("screens").is_array()) fail("invalid name or screens");
    SolutionRoute route { .name = parsed.at("name").get<std::string>(),
        .screens = {}, .randomSeed = static_cast<uint32_t>(unsignedNumber(parsed.at("random_seed"), std::numeric_limits<uint32_t>::max())) };
    if (parsed.at("screens").size() > solutionRouteMaximumScreens) fail("too many screens");
    for (const auto& item : parsed.at("screens")) {
        requireFields(item, { "level", "screen" });
        route.screens.push_back({ static_cast<int>(unsignedNumber(item.at("level"), std::numeric_limits<int>::max())),
            static_cast<int>(unsignedNumber(item.at("screen"), std::numeric_limits<int>::max())) });
    }
    validateRoute(route);
    return route;
}

SolutionRoute loadSolutionRoute(const std::filesystem::path& file)
{
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(file))) fail("definition is not an ordinary file: " + file.string());
    return parseSolutionRoute(readText(file, maximumDefinitionBytes));
}

std::filesystem::path saveSolutionRoute(const std::filesystem::path& directory,
    std::string_view slug, const SolutionRoute& route, bool overwrite)
{
    const auto path = managedPath(directory, slug);
    const auto text = serializeSolutionRoute(route);
    std::filesystem::create_directories(path.parent_path());
    if (overwrite) {
        atomicFile::write(path, text);
    } else {
        static std::atomic<uint64_t> serial { 0 };
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        std::filesystem::path staging;
        for (int attempt = 0; attempt < 100; ++attempt) {
            staging = path.parent_path() / (".route-save-" + std::to_string(stamp) + "-" + std::to_string(serial.fetch_add(1)));
            if (std::filesystem::create_directory(staging)) break;
            staging.clear();
        }
        if (staging.empty()) fail("could not reserve route save staging directory");
        const auto payload = staging / "payload";
        try {
            atomicFile::write(payload, text);
            std::filesystem::create_hard_link(payload, path);
        } catch (...) {
            std::error_code ignored;
            std::filesystem::remove(payload, ignored);
            std::filesystem::remove(staging, ignored);
            throw;
        }
        std::error_code ignored;
        std::filesystem::remove(payload, ignored);
        std::filesystem::remove(staging, ignored);
    }
    return path;
}

void removeSolutionRoute(const std::filesystem::path& directory, std::string_view slug)
{
    const auto path = managedPath(directory, slug);
    if (!std::filesystem::remove(path)) fail("route does not exist: " + path.string());
}

std::vector<SolutionRouteDocument> listSolutionRoutes(const std::filesystem::path& directory)
{
    std::vector<SolutionRouteDocument> result;
    if (!std::filesystem::exists(directory)) return result;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().extension() != ".json") continue;
        SolutionRouteDocument document { .file = entry.path() };
        try { document.route = loadSolutionRoute(entry.path()); }
        catch (const std::exception& error) { document.error = error.what(); }
        result.push_back(std::move(document));
    }
    std::ranges::sort(result, {}, &SolutionRouteDocument::file);
    return result;
}

std::vector<SolutionRouteSource> scanSolutionRouteSources(const std::filesystem::path& levelsRoot,
    const std::filesystem::path& solutionsRoot, const AnimationCatalog* animations)
{
    std::vector<SolutionRouteSource> result;
    const auto catalog = loadPuzzleCatalog(levelsRoot);
    for (std::size_t levelIndex = 0; levelIndex < catalog.levels.size(); ++levelIndex) {
        const auto& entry = catalog.levels[levelIndex];
        for (std::size_t screenIndex = 0; screenIndex < entry.screens.size(); ++screenIndex) {
            const LevelLocation location { static_cast<int>(levelIndex), static_cast<int>(screenIndex) };
            SolutionRouteSource source { .location = location,
                .solutionFile = solutionsRoot / solution::fileNameFor(location),
                .label = locationText(location) };
            if (!entry.metadata.name.empty()) source.label += " - " + entry.metadata.name;
            if (screenIndex < entry.metadata.screenNames.size() && !entry.metadata.screenNames[screenIndex].empty()) source.label += " / " + entry.metadata.screenNames[screenIndex];
            try {
                const auto definition = Level::loadDefinitionFromFile(entry.screens[screenIndex]);
                const auto recorded = solution::parse(readText(source.solutionFile, maximumSourceBytes));
                source.timed = recorded.timed.has_value();
                source.inputs = recorded.stepCount();
                if (recorded.levelDigest != solution::levelDigest(definition)) fail("solution belongs to different gameplay content");
                const auto report = solution::replay(Level::loadFromDefinition(definition, source.label), recorded, animations);
                if (!report.passed) fail(report.message);
            } catch (const std::exception& error) { source.error = error.what(); }
            result.push_back(std::move(source));
        }
    }
    return result;
}

std::string solutionRouteStateFingerprint(const GameplaySession& session)
{
    const auto controller = session.activeHeroController();
    const bool paused = session.automaticMotionPaused();
    std::ostringstream state;
    state.imbue(std::locale::classic());
    state << std::setprecision(std::numeric_limits<double>::max_digits10)
        << solution::stateDigest(session.state(), controller, paused) << '|'
        << solution::stateDigest(session.projectedStateView(), controller, paused) << '|'
        << session.playerMoveCount() << '|' << session.undoCount() << '|' << session.completedActionCount() << '|';
    if (const auto reading = session.readingLectern()) state << reading->x << ',' << reading->y << ',' << reading->z;
    state << '|';
    for (const auto& action : session.inFlight()) {
        state << action.id << ',' << action.baseStep << ',' << action.causalGroup << ','
            << action.elapsedSeconds << ',' << action.mechanicalDurationSeconds << ','
            << action.plan.durationSeconds << ',' << action.plan.reversed << ','
            << solution::stateDigest(action.plan.before, controller, paused) << ','
            << solution::stateDigest(action.plan.after, controller, paused) << ':';
        for (const float duration : action.legDurationsSeconds) state << duration << ',';
        state << ':';
        for (const float end : action.presentationLegEnds) state << end << ',';
        state << '|';
    }
    return gameplayRouteTextFingerprint(state.str());
}

SolutionRoutePlan compileSolutionRoute(const SolutionRoute& route, const std::filesystem::path& levelsRoot,
    const std::filesystem::path& solutionsRoot, const AnimationCatalog* animations)
{
    validateRoute(route);
    SolutionRoutePlan plan { .route = route };
    const auto catalog = loadPuzzleCatalog(levelsRoot);
    std::string solutions, content, finals, identity;
    auto workload = routeJson(route);
    workload.erase("name");
    appendPart(identity, workload.dump());
    appendPart(identity, solutionRoutePlaybackPolicy);
    for (const auto location : route.screens) {
        const auto* levelPath = catalog.findScreen(location);
        if (!levelPath) fail("missing puzzle " + locationText(location));
        const auto solutionPath = solutionsRoot / solution::fileNameFor(location);
        const auto solutionText = readText(solutionPath, maximumSourceBytes);
        const auto recorded = solution::parse(solutionText);
        const auto definition = Level::loadDefinitionFromFile(*levelPath);
        const auto level = Level::loadFromDefinition(definition, locationText(location));
        if (recorded.levelDigest != solution::levelDigest(definition)) fail(locationText(location) + ": stale solution");
        const auto replay = solution::replay(level, recorded, animations);
        if (!replay.passed) fail(locationText(location) + ": " + replay.message);
        auto segment = compileSegment(location, level, recorded, animations, plan.frameCount);
        segment.solutionFingerprint = gameplayRouteTextFingerprint(solutionText);
        appendPart(solutions, locationText(location));
        appendPart(solutions, solutionText);
        appendPart(content, locationText(location));
        appendPart(content, readText(*levelPath, maximumSourceBytes));
        finals += segment.frames.back().stateFingerprint + '\n';
        identity += segment.playingDraft ? "draft|" : "campaign|";
        for (const auto& frame : segment.frames) {
            std::ostringstream description;
            description.imbue(std::locale::classic());
            description << std::setprecision(std::numeric_limits<float>::max_digits10) << frame.elapsedSeconds
                << '|' << frame.robotStepRate << '|' << packGameplayRouteInput({ .gameplay = frame.input }).gameplay << '|' << frame.stateFingerprint;
            appendPart(identity, description.str());
        }
        plan.segments.push_back(std::move(segment));
    }
    if (plan.frameCount == 0) fail("compiled route is empty");
    // Source checkouts keep catalogs in assets/, while the runtime keeps them
    // beside levels/. Bind the bytes actually available to this launch.
    auto assets = levelsRoot.parent_path();
    if (!std::filesystem::is_regular_file(assets / "animation_catalog.json")) assets /= "assets";
    for (const auto* file : { "manifest.json", "animation_catalog.json" }) {
        if (std::filesystem::is_regular_file(assets / file)) {
            appendPart(content, file);
            appendPart(content, readText(assets / file, maximumSourceBytes));
        } else if (animations != nullptr) {
            fail("animation-backed compilation needs " + (assets / file).string());
        }
    }
    plan.solutionsFingerprint = gameplayRouteTextFingerprint(solutions);
    plan.contentFingerprint = gameplayRouteTextFingerprint(content);
    plan.expectedFinalAggregate = gameplayRouteTextFingerprint(finals);
    appendPart(identity, plan.solutionsFingerprint);
    appendPart(identity, plan.contentFingerprint);
    plan.fingerprint = gameplayRouteTextFingerprint(identity);
    return plan;
}

} // namespace sokoban
