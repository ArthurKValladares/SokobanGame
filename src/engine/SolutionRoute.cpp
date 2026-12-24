#include "engine/SolutionRoute.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/GameplayRoute.hpp"
#include "engine/JsonValues.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/Solution.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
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
constexpr std::size_t maximumDefinitionBytes = 1U << 20;
constexpr std::size_t maximumSourceBytes = 64U << 20;

[[noreturn]] void fail(std::string message)
{
    throw std::runtime_error("Solution route: " + std::move(message));
}

std::filesystem::path solutionInputPath(const std::filesystem::path& directory, PuzzleId puzzle)
{
    auto canonical = directory / solution::fileNameFor(puzzle);
    if (std::filesystem::exists(canonical)) return canonical;
    const auto [group, index] = legacyPuzzleAddress(puzzle);
    auto legacy = directory / ("level" + std::to_string(group) +
        "-screen" + std::to_string(index) + ".solution");
    if (std::filesystem::exists(legacy)) return legacy;
    return canonical;
}

std::string locationText(PuzzleId location)
{
    return "Puzzle " + std::to_string(location.value);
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
    if (route.puzzles.empty() || route.puzzles.size() > solutionRouteMaximumPuzzles) {
        fail("select between 1 and 256 puzzles");
    }
    std::set<PuzzleId> selected;
    for (const auto location : route.puzzles) {
        if (location.value < 0 || !selected.insert(location).second) {
            fail("puzzle selections must be nonnegative and unique");
        }
    }
}

Json routeJson(const SolutionRoute& route)
{
    validateRoute(route);
    Json puzzles = Json::array();
    for (const auto location : route.puzzles) puzzles.push_back(location.value);
    return { { "schema", "sokoban.performance.solution_route" }, { "schema_version", 2 },
        { "name", route.name }, { "random_seed", route.randomSeed }, { "puzzles", std::move(puzzles) } };
}

void requireFields(const Json& value, std::initializer_list<std::string_view> fields)
{
    if (!value.is_object() || value.size() != fields.size()) fail("missing or unknown JSON fields");
    for (const auto field : fields) if (!value.contains(std::string(field))) fail("missing field " + std::string(field));
}

uint64_t unsignedNumber(const Json& value, uint64_t maximum)
{
    const auto number = wholeNumber<uint64_t>(value, 0, maximum);
    if (!number) fail("expected a whole number up to " + std::to_string(maximum));
    return *number;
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

SolutionRouteSegment compileSegment(PuzzleId location, const Puzzle& puzzle,
    const solution::Solution& recorded, const AnimationCatalog* animations, std::size_t& totalFrames)
{
    const auto& run = recorded.run;
    if (run.frames.empty()) fail(locationText(location) + ": solution has no frames");
    if (run.frames.size() > solutionRouteMaximumFrames - totalFrames) fail("compiled route exceeds 216000 frames");

    SolutionRouteSegment segment { .location = location, .playingDraft = run.playingDraft };
    segment.frames.reserve(run.frames.size());
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(animations);
    presentation.resetEntities(session.state());
    for (const auto& frame : run.frames) {
        presentation.advanceClocks(frame.elapsedSeconds, session.moving() && session.activeAction().reversed);
        const auto result = GameplayLoop::update(puzzle, session, presentation, frame.input,
            frame.elapsedSeconds, segment.playingDraft);
        segment.frames.push_back({ frame.input, frame.elapsedSeconds, solutionRouteStateFingerprint(session) });
        const bool finalFrame = segment.frames.size() == run.frames.size();
        if ((result.puzzleSolved || result.draftSolved) != finalFrame)
            fail(locationText(location) + ": solution wins on a different frame");
    }
    if (session.state() != run.finalState || session.activeHeroController() != run.activeHeroController ||
        session.automaticMotionPaused() != run.automaticMotionPaused) fail(locationText(location) + ": final state diverged");
    totalFrames += segment.frames.size();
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
    const auto version = unsignedNumber(parsed.at("schema_version"), 2);
    if (parsed.at("schema") != "sokoban.performance.solution_route" || version < 1)
        fail("unsupported definition schema");
    const std::string_view field = version == 1 ? "screens" : "puzzles";
    requireFields(parsed, { "schema", "schema_version", "name", "random_seed", field });
    const auto& entries = parsed.at(std::string(field));
    if (!parsed.at("name").is_string() || !entries.is_array()) fail("invalid name or puzzle list");
    SolutionRoute route { .name = parsed.at("name").get<std::string>(),
        .randomSeed = static_cast<uint32_t>(unsignedNumber(parsed.at("random_seed"), std::numeric_limits<uint32_t>::max())) };
    if (entries.size() > solutionRouteMaximumPuzzles) fail("too many puzzles");
    const auto index = [](const Json& value) {
        return static_cast<int>(unsignedNumber(value, std::numeric_limits<int>::max()));
    };
    for (const auto& entry : entries) {
        if (version == 1) {
            requireFields(entry, { "level", "screen" });
            route.puzzles.push_back(legacyPuzzleId(index(entry.at("level")), index(entry.at("screen"))));
        } else {
            route.puzzles.push_back({ index(entry) });
        }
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

std::vector<SolutionRouteSource> scanSolutionRouteSources(const std::filesystem::path& campaignRoot,
    const std::filesystem::path& solutionsRoot, const AnimationCatalog* animations)
{
    std::vector<SolutionRouteSource> result;
    const auto catalog = loadPuzzleCatalog(campaignRoot);
    for (const auto& entry : catalog.puzzles) {
        const auto location = entry.id;
        SolutionRouteSource source { .location = location,
            .solutionFile = solutionInputPath(solutionsRoot, location),
            .label = locationText(location) };
        if (!entry.name.empty()) source.label += " - " + entry.name;
        try {
            const auto definition = Puzzle::loadDefinitionFromFile(entry.path);
            const auto recorded = solution::parse(readText(source.solutionFile, maximumSourceBytes));
            source.inputs = recorded.run.inputCount;
            if (recorded.puzzleDigest != solution::puzzleDigest(definition)) fail("solution belongs to different gameplay content");
            const auto report = solution::replay(Puzzle::loadFromDefinition(definition, source.label), recorded, animations);
            if (!report.passed) fail(report.message);
        } catch (const std::exception& error) { source.error = error.what(); }
        result.push_back(std::move(source));
    }
    return result;
}

void writeActionsInFlight(std::ostream& state, const GameplaySession& session)
{
    const auto controller = session.activeHeroController();
    const bool paused = session.automaticMotionPaused();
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
    writeActionsInFlight(state, session);
    return gameplayRouteTextFingerprint(state.str());
}

SolutionRoutePlan compileSolutionRoute(const SolutionRoute& route, const std::filesystem::path& campaignRoot,
    const std::filesystem::path& solutionsRoot, const AnimationCatalog* animations)
{
    validateRoute(route);
    SolutionRoutePlan plan { .route = route };
    const auto catalog = loadPuzzleCatalog(campaignRoot);
    std::string solutions, content, finals, identity;
    auto workload = routeJson(route);
    workload.erase("name");
    appendPart(identity, workload.dump());
    appendPart(identity, solutionRoutePlaybackPolicy);
    for (const auto location : route.puzzles) {
        const auto* entry = catalog.find(location);
        if (!entry) fail("missing puzzle " + locationText(location));
        const auto solutionPath = solutionInputPath(solutionsRoot, location);
        const auto solutionText = readText(solutionPath, maximumSourceBytes);
        const auto recorded = solution::parse(solutionText);
        const auto definition = Puzzle::loadDefinitionFromFile(entry->path);
        const auto puzzle = Puzzle::loadFromDefinition(definition, locationText(location));
        if (recorded.puzzleDigest != solution::puzzleDigest(definition)) fail(locationText(location) + ": stale solution");
        const auto replay = solution::replay(puzzle, recorded, animations);
        if (!replay.passed) fail(locationText(location) + ": " + replay.message);
        auto segment = compileSegment(location, puzzle, recorded, animations, plan.frameCount);
        segment.solutionFingerprint = gameplayRouteTextFingerprint(solutionText);
        appendPart(solutions, locationText(location));
        appendPart(solutions, solutionText);
        appendPart(content, locationText(location));
        appendPart(content, readText(entry->path, maximumSourceBytes));
        finals += segment.frames.back().stateFingerprint + '\n';
        identity += segment.playingDraft ? "draft|" : "campaign|";
        for (const auto& frame : segment.frames) {
            std::ostringstream description;
            description.imbue(std::locale::classic());
            description << std::setprecision(std::numeric_limits<float>::max_digits10) << frame.elapsedSeconds
                << '|' << packGameplayRouteInput({ .gameplay = frame.input }).gameplay << '|' << frame.stateFingerprint;
            appendPart(identity, description.str());
        }
        plan.segments.push_back(std::move(segment));
    }
    if (plan.frameCount == 0) fail("compiled route is empty");
    // Source checkouts keep catalogs in assets/, while the runtime keeps them
    // beside campaign/. Bind the bytes actually available to this launch.
    auto assets = campaignRoot.parent_path();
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
