#include "engine/Solution.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/Character.hpp"
#include "engine/GameStateJson.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"
#include "engine/Time.hpp"
#include "engine/UserSettingsConfig.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace sokoban::solution {
namespace {

constexpr float maximumTimedFrameSeconds = SimulationTiming::maximumDeltaSeconds *
    config::simulationSpeedSliderMaximum * config::fastTimeScaleMaximum;

bool validFrameDuration(float elapsedSeconds)
{
    return std::isfinite(elapsedSeconds) && elapsedSeconds >= 0.0f &&
        elapsedSeconds <= maximumTimedFrameSeconds;
}

// Uppercase letters press a control. Lowercase letters hold it for the frame.
template <typename Frame>
auto frameControls(Frame& input)
{
    return std::array {
        std::pair { 'U', &input.up.pressed }, std::pair { 'u', &input.up.down },
        std::pair { 'D', &input.down.pressed }, std::pair { 'd', &input.down.down },
        std::pair { 'L', &input.left.pressed }, std::pair { 'l', &input.left.down },
        std::pair { 'R', &input.right.pressed }, std::pair { 'r', &input.right.down },
        std::pair { 'Z', &input.undoPressed }, std::pair { 'z', &input.undoDown },
        std::pair { 'S', &input.restartPressed }, std::pair { 'C', &input.cycleHeroPressed },
        std::pair { 'I', &input.interactPressed }, std::pair { 'X', &input.dismissPressed },
        std::pair { 'G', &input.handleGemPressed }, std::pair { 'q', &input.runDown },
    };
}

void hashBytes(std::uint64_t& hash, std::string_view bytes)
{
    for (const char byte : bytes) {
        hash ^= static_cast<unsigned char>(byte);
        hash *= 0x100000001b3ULL;
    }
}

using Json = nlohmann::json;

constexpr JsonPlace statePlace { .name = "state" };

// The state of a recording and what the session keeps beside it.
template <class Archive>
void recordedFields(Archive& json, Field<Archive, GameState>& state,
    Field<Archive, EntityId>& activeController, Field<Archive, bool>& motionPaused)
{
    json("activeHeroController", activeController);
    json("automaticMotionPaused", motionPaused);
    fields(json, state);
}

std::string stateText(const GameState& state, EntityId activeController, bool motionPaused)
{
    std::string text;
    writeJsonObject<SolutionJson>(
        text, statePlace, [&](auto& json) { recordedFields(json, state, activeController, motionPaused); });
    return text;
}

void parseState(const Json& value, GameState& output, EntityId& activeController, bool& motionPaused)
{
    GameState state;
    readJsonObject<SolutionJson>(
        value, statePlace, [&](auto& json) { recordedFields(json, state, activeController, motionPaused); });
    output = std::move(state);
}

std::string cellText(GridPosition3 cell)
{
    return std::to_string(cell.x) + ',' + std::to_string(cell.y) + ',' + std::to_string(cell.z);
}

std::string cellsText(std::vector<GridPosition3> cells)
{
    std::ranges::sort(cells, {}, gridOrder);
    std::string text;
    for (const GridPosition3 cell : cells) text += ' ' + cellText(cell);
    return text;
}

// The 8-bit channels that the editor uses for equality, so insignificant
// float spelling changes do not invalidate a recording while a real
// regrouping always does.
std::string colorText(Vec3 color)
{
    const linkColors::Key key = linkColors::key(color);
    return std::to_string(key[0]) + ',' + std::to_string(key[1]) + ',' + std::to_string(key[2]);
}

// Hashes "@name x,y,z:" and then rest(record) for each record. The order that
// they were authored in is not gameplay.
void hashRecords(std::uint64_t& hash, std::string_view name, auto records, const auto& rest)
{
    std::ranges::sort(records, {}, [](const auto& record) { return gridOrder(record.cell); });
    for (const auto& record : records) {
        hashBytes(hash, '@' + std::string(name) + ' ' + cellText(record.cell) + ':' + rest(record) + '\n');
    }
}

} // namespace

std::uint64_t puzzleDigest(const Puzzle::Definition& definition)
{
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (std::size_t z = 0; z < definition.layers.size(); ++z) {
        hashBytes(hash, "@layer " + std::to_string(z) + "\n");
        for (const std::string& row : definition.layers[z]) {
            // Trailing air is not content; editors may trim or pad it.
            const std::size_t end = row.find_last_not_of(' ');
            hashBytes(
                hash,
                end == std::string::npos
                    ? std::string_view { }
                    : std::string_view(row).substr(0, end + 1));
            hashBytes(hash, "\n");
        }
    }
    hashBytes(
        hash,
        definition.waterLayer
            ? "@water " + std::to_string(*definition.waterLayer)
            : std::string("@water none"));
    hashBytes(
        hash,
        definition.character
            ? std::string(characterTypeName(*definition.character))
            : std::string("default"));
    // Records are hashed only when present, so that the digests of puzzles
    // without them stay unchanged. Links to plates decide what those operate.
    hashRecords(hash, "rotator", definition.rotators,
        [](const Puzzle::Rotator& rotator) { return cellsText(rotator.pressurePlates); });
    hashRecords(hash, "piston", definition.pistons,
        [](const Puzzle::Piston& piston) { return cellsText(piston.pressurePlates); });
    hashRecords(hash, "lockplate", definition.lockPlates, [](const Puzzle::LockPlate& plate) {
        return (plate.startEnabled ? "enabled" : "disabled") + cellsText(plate.pressurePlates);
    });
    // The two automatic stops and initial position determine the ride.
    hashRecords(hash, "elevator", definition.elevators, [](const Puzzle::Elevator& elevator) {
        std::string text = " automatic";
        for (const int stop : elevator.levels) text += ' ' + std::to_string(stop);
        return text;
    });
    hashRecords(hash, "minecart", definition.minecarts, [](const Puzzle::Minecart& minecart) {
        return cellsText(minecart.pressurePlates) + " direction " + std::to_string(minecart.initialDirection);
    });
    // Explicit plate links, including an empty list, determine gate behavior.
    // Colors are editor bookkeeping there, but gameplay groups below.
    hashRecords(hash, "gate", definition.gates, [](const Puzzle::Gate& gate) {
        return (gate.startOpen ? "open" : "closed") + cellsText(gate.pressurePlates);
    });
    hashRecords(hash, "objectlink", definition.objectLinks,
        [](const Puzzle::ObjectLink& link) { return colorText(link.color); });
    hashRecords(hash, "portal", definition.portals,
        [](const Puzzle::Portal& portal) { return colorText(portal.color); });
    // The physical edge is the same whichever side was painted.
    auto fences = definition.fences;
    std::ranges::sort(fences, {}, &Puzzle::Fence::edgeKey);
    for (const auto& fence : fences) {
        const auto [z, y, x, axis] = fence.edgeKey();
        hashBytes(hash, "@fence " + std::to_string(x) + "," + std::to_string(y) +
            "," + std::to_string(z) + ":" + std::to_string(axis) + "\n");
    }
    // Plates authored beneath units change what the puzzle does from its
    // first step.
    hashRecords(hash, "plate", definition.plates,
        [](const Puzzle::Plate& plate) { return std::string(tileTypeName(plate.tile)); });
    // How a wardrobe is turned decides which way it leads. Nothing else that is
    // turned plays differently.
    auto verticalWardrobes = definition.tileRotations;
    std::erase_if(verticalWardrobes, [&](const Puzzle::TileRotation& rotation) {
        return rotation.quarterTurns % 2 == 0 ||
            !tileTypeIsWardrobe(Puzzle::authoredTile(definition.layers, rotation.cell));
    });
    hashRecords(hash, "wardrobe", verticalWardrobes, [](const auto&) { return "vertical"; });
    return hash;
}

std::uint64_t stateDigest(const GameState& state,
    EntityId activeHeroController, bool automaticMotionPaused)
{
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    hashBytes(hash, stateText(state, activeHeroController, automaticMotionPaused));
    return hash;
}

std::string digestText(std::uint64_t digest)
{
    std::array<char, 17> text { };
    std::snprintf(
        text.data(),
        text.size(),
        "%016llx",
        static_cast<unsigned long long>(digest));
    return std::string(text.data());
}

std::string serialize(const Solution& solution)
{
    std::string text =
        "# Sokoban 3D recorded solution. Replayed by the solution_replay "
        "test;\n# see README.md > Solutions. Simulation time and controls per frame, "
        "then the winning state.\nformat 6\n";
    text += "puzzle-digest " + digestText(solution.puzzleDigest) + "\n";
    if (!solution.recordedFor.empty()) {
        text += "recorded-for " + solution.recordedFor + "\n";
    }
    const auto& run = solution.run;
    text += run.playingDraft ? "mode draft\n" : "mode campaign\n";
    for (const TimedFrame& frame : run.frames) {
        std::array<char, 32> seconds;
        const auto [end, error] = std::to_chars(
            seconds.data(), seconds.data() + seconds.size(), frame.elapsedSeconds);
        if (error != std::errc {}) {
            throw std::runtime_error("cannot write the timed frame duration");
        }
        text += "frame ";
        text.append(seconds.data(), end);
        std::string controls;
        for (const auto& [code, active] : frameControls(frame.input)) {
            if (*active) controls += code;
        }
        if (!controls.empty()) text += " " + controls;
        text += '\n';
    }
    text += "win " + std::to_string(run.inputCount) + "\nstate " +
        stateText(run.finalState, run.activeHeroController, run.automaticMotionPaused) +
        '\n';
    return text;
}

Solution parse(std::string_view text)
{
    Solution solution;
    bool sawFormat = false;
    bool sawDigest = false;
    bool needsState = false;
    bool sawWin = false;
    bool sawMode = false;
    std::size_t lineNumber = 0;
    std::istringstream stream { std::string(text) };
    std::string line;
    while (std::getline(stream, line)) {
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line.front() == '#') {
            continue;
        }
        std::istringstream words(line);
        std::string keyword;
        words >> keyword;
        const auto fail = [&](const std::string& why) {
            throw std::runtime_error(
                "solution line " + std::to_string(lineNumber) + ": " + why);
        };
        if (!sawFormat && keyword != "format") fail("expected a format line");
        if (needsState && keyword != "state") {
            fail("expected a state line");
        }
        if (sawWin && !needsState) {
            fail("the winning state must end the timed recording");
        }
        if (keyword == "format") {
            std::string version;
            words >> version;
            if (sawFormat) fail("duplicate format line");
            if (version != "6") fail("unsupported format '" + version + "'; expected 6");
            if (words >> version) fail("unexpected format data");
            sawFormat = true;
        } else if (keyword == "puzzle-digest" || keyword == "level-digest") {
            if (sawDigest) fail("duplicate puzzle-digest line");
            std::string digest;
            std::string extra;
            words >> digest;
            if (words >> extra) fail("unexpected puzzle-digest data");
            std::uint64_t value = 0;
            const auto [end, error] = std::from_chars(
                digest.data(), digest.data() + digest.size(), value, 16);
            if (digest.size() != 16 || error != std::errc { } ||
                end != digest.data() + digest.size()) {
                fail("puzzle-digest must be 16 hex digits");
            }
            solution.puzzleDigest = value;
            sawDigest = true;
        } else if (keyword == "recorded-for") {
            std::getline(words >> std::ws, solution.recordedFor);
        } else if (keyword == "mode") {
            if (sawMode || !solution.run.frames.empty()) {
                fail("mode may appear once before the first timed frame");
            }
            std::string mode;
            std::string extra;
            words >> mode;
            if ((mode != "campaign" && mode != "draft") || (words >> extra)) {
                fail("expected campaign or draft mode");
            }
            solution.run.playingDraft = mode == "draft";
            sawMode = true;
        } else if (keyword == "frame") {
            if (!sawDigest || !sawMode) fail("frame requires a puzzle digest and playback mode");
            TimedFrame frame;
            std::string seconds;
            words >> seconds;
            const auto [end, error] = std::from_chars(
                seconds.data(), seconds.data() + seconds.size(), frame.elapsedSeconds);
            if (error != std::errc {} || end != seconds.data() + seconds.size() ||
                !validFrameDuration(frame.elapsedSeconds)) {
                fail("invalid frame duration");
            }
            std::string codes;
            words >> codes;
            const auto controls = frameControls(frame.input);
            for (char code : codes) {
                const auto control = std::ranges::find_if(controls,
                    [code](const auto& candidate) { return candidate.first == code; });
                if (control == controls.end() || *control->second) {
                    fail("unknown or repeated frame control '" + std::string(1, code) + "'");
                }
                *control->second = true;
            }
            std::string extra;
            if (words >> extra) fail("unexpected frame data");
            solution.run.frames.push_back(frame);
        } else if (keyword == "win") {
            if (solution.run.frames.empty()) {
                fail("win must follow at least one timed frame");
            }
            std::string count;
            words >> count;
            const auto [end, error] = std::from_chars(
                count.data(), count.data() + count.size(), solution.run.inputCount);
            std::string extra;
            if (error != std::errc {} || end != count.data() + count.size() || (words >> extra)) {
                fail("invalid winning input count");
            }
            sawWin = true;
            needsState = true;
        } else if (keyword == "state") {
            if (!needsState) fail("state must immediately follow a win line");
            std::string payload;
            std::getline(words >> std::ws, payload);
            try {
                const Json state = Json::parse(payload);
                auto& run = solution.run;
                parseState(state, run.finalState, run.activeHeroController, run.automaticMotionPaused);
            } catch (const std::exception& error) {
                fail(std::string("invalid state: ") + error.what());
            }
            needsState = false;
        } else {
            fail("unknown keyword '" + keyword + "'");
        }
    }
    if (!sawFormat || !sawDigest) {
        throw std::runtime_error(
            "solution is missing its format or puzzle-digest line");
    }
    if (needsState) {
        throw std::runtime_error(
            "solution is missing its final state line");
    }
    if (!sawWin) {
        throw std::runtime_error("timed solution is missing its win line");
    }
    return solution;
}

std::string fileNameFor(PuzzleId location)
{
    return "puzzle" + std::to_string(location.value) + ".solution";
}

namespace {

struct TimedResult {
    std::size_t winningFrame = 0;
    TimedRun run;
    std::string error;
};

TimedResult playTimed(const Puzzle& puzzle, std::span<const TimedFrame> frames,
    const AnimationCatalog* animations, bool playingDraft)
{
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(animations);
    presentation.resetEntities(session.state());
    for (std::size_t index = 0; index < frames.size(); ++index) {
        const TimedFrame& frame = frames[index];
        if (!validFrameDuration(frame.elapsedSeconds)) {
            return { .error = "frame " + std::to_string(index + 1) + ": invalid duration" };
        }
        const auto result = GameplayLoop::update(
            puzzle, session, presentation, frame.input, frame.elapsedSeconds, playingDraft);
        if (result.puzzleSolved || result.draftSolved) {
            return {
                .winningFrame = index + 1,
                .run = {
                    .inputCount = session.inputLog().size(),
                    .finalState = session.state(),
                    .activeHeroController = session.activeHeroController(),
                    .automaticMotionPaused = session.automaticMotionPaused(),
                    .playingDraft = playingDraft,
                },
            };
        }
    }
    return { .error = "the timed inputs do not solve the puzzle" };
}

// What the frame did, so a recording does not depend on how fast the keys for time
// are when it is played.
TimedFrame asRecorded(TimedFrame frame)
{
    frame.elapsedSeconds *= GameplayLoop::timeScale(frame.input);
    frame.input.runDown |= frame.input.runSlowTimeDown;
    frame.input.fastTimeDown = frame.input.runSlowTimeDown = false;
    return frame;
}

std::string describeStateMismatch(const TimedRun& expectedRun, const TimedRun& actualRun)
{
    const auto stateOf = [](const TimedRun& run) {
        return Json::parse(stateText(run.finalState, run.activeHeroController, run.automaticMotionPaused));
    };
    const Json expected = stateOf(expectedRun);
    const Json actual = stateOf(actualRun);
    const Json differences = Json::diff(expected, actual);
    if (differences.empty()) {
        return "gameplay state differs in a field absent from the recording codec";
    }
    const std::string path = differences.at(0).at("path").get<std::string>();
    const Json::json_pointer pointer(path);
    const auto valueAt = [&](const Json& state) {
        return state.contains(pointer) ? state.at(pointer).dump() : "<missing>";
    };
    return "state " + path + " should be " + valueAt(expected) + " but is " + valueAt(actual);
}

} // namespace

Recording recordTimed(
    const Puzzle& puzzle,
    const Puzzle::Definition& definition,
    std::span<const TimedFrame> frames,
    std::string recordedFor,
    const AnimationCatalog* animations,
    bool playingDraft)
{
    auto result = playTimed(puzzle, frames, animations, playingDraft);
    if (!result.error.empty()) return { .error = std::move(result.error) };
    const auto usedFrames = frames.first(result.winningFrame);
    result.run.frames.reserve(usedFrames.size());
    std::ranges::transform(usedFrames, std::back_inserter(result.run.frames), asRecorded);
    return {
        .solved = true,
        .solution = {
            .puzzleDigest = puzzleDigest(definition),
            .recordedFor = std::move(recordedFor),
            .run = std::move(result.run),
        },
    };
}

std::optional<AnimationCatalog> loadReplayAnimationCatalog(const std::filesystem::path& assetsRoot)
{
    if (!std::filesystem::exists(assetsRoot)) return std::nullopt;
    const AssetManifest manifest = AssetManifest::loadFromFile(assetsRoot / "manifest.json");
    return AnimationCatalog::loadFromFile(assetsRoot / "animation_catalog.json", manifest);
}

ReplayReport replay(const Puzzle& puzzle, const Solution& solution, const AnimationCatalog* animations)
{
    const auto& expected = solution.run;
    const auto result = playTimed(puzzle, expected.frames, animations, expected.playingDraft);
    if (!result.error.empty()) return { .message = result.error };
    const std::string where = "frame " + std::to_string(result.winningFrame) + " of " +
        std::to_string(expected.frames.size());
    if (result.winningFrame != expected.frames.size()) {
        return { .message = where + ": the puzzle is already solved" };
    }
    const TimedRun& actual = result.run;
    if (actual.inputCount != expected.inputCount) {
        return { .message = where + ": winning input count should be " +
            std::to_string(expected.inputCount) + " but is " + std::to_string(actual.inputCount) };
    }
    if (actual.finalState != expected.finalState ||
        actual.activeHeroController != expected.activeHeroController ||
        actual.automaticMotionPaused != expected.automaticMotionPaused) {
        return { .message = where + ": " + describeStateMismatch(expected, actual) };
    }
    return { .passed = true, .message = "solved in " + std::to_string(expected.inputCount) + " inputs" };
}

} // namespace sokoban::solution
