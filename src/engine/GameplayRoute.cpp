#include "engine/GameplayRoute.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/JsonValues.hpp"
#include "engine/PathText.hpp"
#include "engine/PlayerProfile.hpp"
#include "engine/Time.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <set>
#include <stdexcept>
#include <system_error>

namespace sokoban {
namespace {

using Json = nlohmann::json;
constexpr uint64_t digestOffset = 0xcbf29ce484222325ULL;
constexpr uint64_t digestPrime = 0x100000001b3ULL;
constexpr std::string_view routeSchema = "sokoban.gameplay.route";
constexpr uint64_t routeVersion = 1;

[[noreturn]] void fail(std::string message)
{
    throw std::runtime_error("gameplay route: " + std::move(message));
}

void appendDigest(uint64_t& digest, std::string_view text)
{
    for (const char byte : text) {
        digest ^= static_cast<unsigned char>(byte);
        digest *= digestPrime;
    }
}

void appendLength(uint64_t& digest, uint64_t value)
{
    // Explicit little endian framing is stable across host architectures and
    // prevents path/data boundaries from changing a stream's interpretation.
    for (unsigned int index = 0; index < 8; ++index) {
        digest ^= value & 0xffU;
        digest *= digestPrime;
        value >>= 8U;
    }
}

std::string digestText(uint64_t digest)
{
    std::string text(16, '0');
    for (std::size_t index = text.size(); index != 0; --index) {
        text[index - 1] = "0123456789abcdef"[digest & 0xfU];
        digest >>= 4U;
    }
    return text;
}

std::string relativePathText(const std::filesystem::path& path)
{
    const auto utf8 = path.generic_u8string();
    return { utf8.begin(), utf8.end() };
}

bool validFingerprint(std::string_view fingerprint)
{
    return fingerprint.size() == 16 && std::ranges::all_of(fingerprint, [](char character) {
        return (character >= '0' && character <= '9') ||
            (character >= 'a' && character <= 'f');
    });
}

void requireFingerprint(std::string_view value, std::string_view name)
{
    if (!validFingerprint(value)) {
        fail(std::string(name) + " must be sixteen lower-case hex characters");
    }
}

Json strictJson(std::string_view text)
{
    std::vector<std::set<std::string>> keys;
    return Json::parse(text, [&](int depth, Json::parse_event_t event, Json& value) {
        if (depth > 128) {
            fail("JSON exceeds the nesting limit");
        }
        if (event == Json::parse_event_t::object_start) {
            keys.emplace_back();
        } else if (event == Json::parse_event_t::key) {
            if (keys.empty() || !keys.back().insert(value.get<std::string>()).second) {
                fail("JSON contains a duplicate object key");
            }
        } else if (event == Json::parse_event_t::object_end) {
            keys.pop_back();
        }
        return true;
    });
}

void requireFields(const Json& value, std::initializer_list<std::string_view> fields,
    std::string_view name)
{
    if (!value.is_object()) {
        fail(std::string(name) + " must be an object");
    }
    if (value.size() != fields.size()) {
        fail(std::string(name) + " has missing or unknown fields");
    }
    for (const std::string_view key : fields) {
        if (!value.contains(std::string(key))) {
            fail(std::string(name) + " is missing " + std::string(key));
        }
    }
}

std::string requireText(const Json& value, std::string_view name,
    std::size_t maximumBytes = gameplayRouteMaximumProfileBytes)
{
    if (!value.is_string()) {
        fail(std::string(name) + " must be text");
    }
    const auto& text = value.get_ref<const std::string&>();
    if (text.size() > maximumBytes) {
        fail(std::string(name) + " exceeds its text size limit");
    }
    return text;
}

uint64_t requireUnsigned(const Json& value, uint64_t maximum, std::string_view name)
{
    const auto result = wholeNumber<uint64_t>(value, 0, maximum);
    if (!result) fail(std::string(name) + " must be a whole number up to " + std::to_string(maximum));
    return *result;
}

void validateProfile(std::string_view text)
{
    if (text.empty() || text.size() > gameplayRouteMaximumProfileBytes) {
        fail("initial profile exceeds its size limit or is empty");
    }
    // decodePlayerProfile is the current-format semantic validator. Parse once
    // with duplicate detection first because its general JSON reader accepts
    // duplicate keys by replacing an earlier value.
    const Json profile = strictJson(text);
    if (!profile.is_object() || !profile.contains("progress") || !profile.contains("settings")) {
        fail("initial profile must contain both progress and settings");
    }
    (void)decodePlayerProfile(text);
}

void validateInput(GameplayRouteInput input)
{
    if ((input.gameplay & ~gameplayRouteGameplayMask) != 0 ||
        (input.views & ~gameplayRouteViewMask) != 0) {
        fail("input contains unsupported control bits");
    }
}

void validateFrame(const GameplayRouteFrame& frame)
{
    if (!std::isfinite(frame.wallSeconds) || frame.wallSeconds < 0.0f ||
        frame.wallSeconds > SimulationTiming::maximumDeltaSeconds) {
        fail("frame wall_seconds must be finite and between zero and 0.1 seconds");
    }
    validateInput(frame.input);
    requireFingerprint(frame.stateFingerprint, "frame state_fingerprint");
}

Json payload(const GameplayRoute& route)
{
    if (route.frames.empty() || route.frames.size() > gameplayRouteMaximumFrames) {
        fail("frame count must be between 1 and 216000");
    }
    validateProfile(route.initialProfile);
    requireFingerprint(route.contentFingerprint, "content_fingerprint");
    requireFingerprint(route.initialStateFingerprint, "initial_state_fingerprint");
    requireFingerprint(route.settingsFingerprint, "settings_fingerprint");
    Json frames = Json::array();
    frames.get_ref<Json::array_t&>().reserve(route.frames.size());
    for (const auto& frame : route.frames) {
        validateFrame(frame);
        frames.push_back({
            { "wall_seconds", frame.wallSeconds },
            { "gameplay", frame.input.gameplay },
            { "views", frame.input.views },
            { "state_fingerprint", frame.stateFingerprint },
        });
    }
    return {
        { "schema", routeSchema },
        { "schema_version", routeVersion },
        { "initial_profile", route.initialProfile },
        { "content_fingerprint", route.contentFingerprint },
        { "initial_state_fingerprint", route.initialStateFingerprint },
        { "settings_fingerprint", route.settingsFingerprint },
        { "random_seed", route.randomSeed },
        { "frame_count", route.frames.size() },
        { "frames", std::move(frames) },
    };
}

std::string readBoundedFile(const std::filesystem::path& path, std::size_t maximumBytes)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) {
        fail("cannot open " + pathText(path));
    }
    const auto end = input.tellg();
    if (end < 0 || static_cast<uint64_t>(end) > maximumBytes) {
        fail("file exceeds its size limit: " + pathText(path));
    }
    std::string text(static_cast<std::size_t>(end), '\0');
    input.seekg(0);
    input.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (!input || input.peek() != std::char_traits<char>::eof()) {
        fail("file changed or could not be read completely: " + pathText(path));
    }
    return text;
}

class StagingDirectory {
public:
    explicit StagingDirectory(const std::filesystem::path& destination)
    {
        static std::atomic<uint64_t> serial { 0 };
        const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (int attempt = 0; attempt < 100; ++attempt) {
            auto name = destination.filename();
            name += ".route-stage-" + std::to_string(timestamp) + "-" +
                std::to_string(serial.fetch_add(1, std::memory_order_relaxed));
            path = destination.parent_path() / name;
            if (std::filesystem::create_directory(path)) {
                return;
            }
        }
        fail("could not reserve a route staging directory");
    }

    ~StagingDirectory()
    {
        // Only these names were created by this writer. No recursive cleanup
        // can accidentally erase files another process placed nearby.
        std::error_code ignored;
        std::filesystem::remove(path / "payload.tmp", ignored);
        std::filesystem::remove(path / "payload", ignored);
        std::filesystem::remove(path, ignored);
    }

    std::filesystem::path path;
};

} // namespace

void pressScriptedKeys(std::span<const EvidenceMove> moves, uint64_t frame, GameplayLoop::InputFrame& keys)
{
    for (const EvidenceMove& move : moves) {
        if (frame < move.frame || frame - move.frame >= move.heldFrames) {
            continue;
        }
        const bool pressed = frame == move.frame;
        switch (move.key) {
        case 'U': keys.up = { pressed, true }; break;
        case 'D': keys.down = { pressed, true }; break;
        case 'L': keys.left = { pressed, true }; break;
        case 'R': keys.right = { pressed, true }; break;
        case 'Z': keys.undoPressed = pressed; keys.undoDown = true; break;
        case 'G': keys.handleGemPressed = pressed; break;
        case 'A': keys.interactPressed = pressed; break;
        default: break;
        }
    }
}

GameplayRouteInput packGameplayRouteInput(const InputRouter::Frame& input)
{
    const auto& keys = input.gameplay;
    const std::array states {
        keys.up.pressed, keys.up.down, keys.down.pressed, keys.down.down,
        keys.left.pressed, keys.left.down, keys.right.pressed, keys.right.down,
        keys.undoPressed, keys.undoDown, keys.restartPressed, keys.cycleHeroPressed,
        keys.interactPressed, keys.dismissPressed,
        keys.handleGemPressed, keys.runDown, keys.fastTimeDown, keys.runSlowTimeDown,
    };
    GameplayRouteInput result;
    for (std::size_t index = 0; index < states.size(); ++index) {
        if (states[index]) {
            result.gameplay |= 1U << index;
        }
    }
    result.views = static_cast<uint32_t>(input.showTopDownView) |
        (static_cast<uint32_t>(input.showOverworldMap) << 1U) |
        (static_cast<uint32_t>(input.previewPuzzle) << 2U);
    return result;
}

InputRouter::Frame unpackGameplayRouteInput(GameplayRouteInput input)
{
    validateInput(input);
    InputRouter::Frame result;
    auto& keys = result.gameplay;
    const std::array targets {
        &keys.up.pressed, &keys.up.down, &keys.down.pressed, &keys.down.down,
        &keys.left.pressed, &keys.left.down, &keys.right.pressed, &keys.right.down,
        &keys.undoPressed, &keys.undoDown, &keys.restartPressed, &keys.cycleHeroPressed,
        &keys.interactPressed, &keys.dismissPressed,
        &keys.handleGemPressed, &keys.runDown, &keys.fastTimeDown, &keys.runSlowTimeDown,
    };
    for (std::size_t index = 0; index < targets.size(); ++index) {
        *targets[index] = (input.gameplay & (1U << index)) != 0;
    }
    result.showTopDownView = (input.views & 1U) != 0;
    result.showOverworldMap = (input.views & 2U) != 0;
    result.previewPuzzle = (input.views & 4U) != 0;
    return result;
}

std::string gameplayRouteTextFingerprint(std::string_view text)
{
    uint64_t digest = digestOffset;
    appendDigest(digest, text);
    return digestText(digest);
}

std::string gameplayRouteFingerprint(const GameplayRoute& route)
{
    return gameplayRouteTextFingerprint(payload(route).dump());
}

std::string serializeGameplayRoute(const GameplayRoute& route)
{
    Json document = payload(route);
    document["payload_fingerprint"] = gameplayRouteTextFingerprint(document.dump());
    std::string text = document.dump(2) + '\n';
    if (text.size() > gameplayRouteMaximumFileBytes) {
        fail("serialized file exceeds its 64 MiB size limit");
    }
    return text;
}

GameplayRoute parseGameplayRoute(std::string_view text)
{
    if (text.empty() || text.size() > gameplayRouteMaximumFileBytes) {
        fail("file is empty or exceeds its 64 MiB size limit");
    }
    const Json document = strictJson(text);
    requireFields(document, { "schema", "schema_version", "initial_profile",
        "content_fingerprint", "initial_state_fingerprint", "settings_fingerprint",
        "random_seed", "frame_count", "frames", "payload_fingerprint" }, "root");
    if (requireText(document.at("schema"), "schema") != routeSchema ||
        requireUnsigned(document.at("schema_version"), routeVersion, "schema_version") != routeVersion) {
        fail("unsupported schema or version");
    }
    const auto frameCount = requireUnsigned(document.at("frame_count"), gameplayRouteMaximumFrames,
        "frame_count");
    if (frameCount == 0) {
        fail("frame count must be between 1 and 216000");
    }
    const Json& frames = document.at("frames");
    if (!frames.is_array() || frames.size() != frameCount) {
        fail("frame_count differs from the frames array");
    }
    GameplayRoute route {
        .initialProfile = requireText(document.at("initial_profile"), "initial_profile"),
        .contentFingerprint = requireText(document.at("content_fingerprint"), "content_fingerprint", 16),
        .initialStateFingerprint = requireText(document.at("initial_state_fingerprint"), "initial_state_fingerprint", 16),
        .settingsFingerprint = requireText(document.at("settings_fingerprint"), "settings_fingerprint", 16),
        .randomSeed = static_cast<uint32_t>(requireUnsigned(document.at("random_seed"),
            std::numeric_limits<uint32_t>::max(), "random_seed")),
        .frames = {},
    };
    route.frames.reserve(static_cast<std::size_t>(frameCount));
    for (const auto& item : frames) {
        requireFields(item, { "wall_seconds", "gameplay", "views", "state_fingerprint" }, "frame");
        const Json& time = item.at("wall_seconds");
        if (!time.is_number() || !std::isfinite(time.get<double>()) || time.get<double>() < 0.0 ||
            time.get<double>() > static_cast<double>(SimulationTiming::maximumDeltaSeconds)) {
            fail("frame wall_seconds must be finite and between zero and 0.1 seconds");
        }
        route.frames.push_back({
            .wallSeconds = time.get<float>(),
            .input = {
                .gameplay = static_cast<uint32_t>(requireUnsigned(item.at("gameplay"),
                    gameplayRouteGameplayMask, "frame gameplay")),
                .views = static_cast<uint32_t>(requireUnsigned(item.at("views"),
                    gameplayRouteViewMask, "frame views")),
            },
            .stateFingerprint = requireText(item.at("state_fingerprint"), "frame state_fingerprint", 16),
        });
    }
    const auto expected = requireText(document.at("payload_fingerprint"), "payload_fingerprint", 16);
    requireFingerprint(expected, "payload_fingerprint");
    if (gameplayRouteFingerprint(route) != expected) {
        fail("payload fingerprint mismatch");
    }
    return route;
}

GameplayRoute loadGameplayRoute(const std::filesystem::path& path)
{
    return parseGameplayRoute(readBoundedFile(path, gameplayRouteMaximumFileBytes));
}

void writeGameplayRoute(const std::filesystem::path& path, const GameplayRoute& route)
{
    if (path.empty() || path.filename().empty()) {
        fail("destination must name a file");
    }
    const auto destination = std::filesystem::absolute(path);
    if (std::filesystem::exists(std::filesystem::symlink_status(destination))) {
        fail("destination already exists: " + pathText(destination));
    }
    const std::string text = serializeGameplayRoute(route);
    std::filesystem::create_directories(destination.parent_path());
    StagingDirectory staging(destination);
    const auto temporary = staging.path / "payload.tmp";
    const auto complete = staging.path / "payload";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) {
            fail("cannot open route staging file");
        }
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out) {
            fail("cannot flush route staging file");
        }
        out.close();
        if (!out) {
            fail("cannot close route staging file");
        }
    }
    atomicFile::replace(complete, temporary);
    // Link creation exposes only the complete, synchronized payload and cannot
    // overwrite a destination created after our preliminary existence check.
    std::filesystem::create_hard_link(complete, destination);
}

std::string gameplayRouteContentFingerprint(const std::filesystem::path& assetRoot)
{
    if (!std::filesystem::is_directory(assetRoot / "campaign")) {
        fail("content fingerprint needs a campaign directory");
    }
    std::vector<std::filesystem::path> paths { "manifest.json", "animation_catalog.json" };
    for (const auto& entry : std::filesystem::recursive_directory_iterator(assetRoot / "campaign")) {
        if (entry.is_symlink() && entry.is_directory()) {
            fail("content fingerprint does not follow linked campaign directories");
        }
        if (entry.is_regular_file()) {
            const auto extension = entry.path().extension();
            if (extension == ".scr" || extension == ".json") {
                if (paths.size() >= 65'536) {
                    fail("content fingerprint exceeds its campaign file count limit");
                }
                paths.push_back(entry.path().lexically_relative(assetRoot));
            }
        }
    }
    if (paths.size() == 2) {
        fail("content fingerprint found no campaign definitions");
    }
    std::ranges::sort(paths, [](const auto& left, const auto& right) {
        return relativePathText(left) < relativePathText(right);
    });
    uint64_t digest = digestOffset;
    appendDigest(digest, "sokoban.gameplay.route.content.v1");
    std::array<char, 65536> buffer {};
    for (const auto& relative : paths) {
        const auto path = assetRoot / relative;
        if (!std::filesystem::is_regular_file(path)) {
            fail("missing content file " + pathText(relative));
        }
        const std::string name = relativePathText(relative);
        const auto size = std::filesystem::file_size(path);
        appendLength(digest, static_cast<uint64_t>(name.size()));
        appendDigest(digest, name);
        appendLength(digest, size);
        std::ifstream input(path, std::ios::binary);
        if (!input) {
            fail("cannot read content file " + pathText(relative));
        }
        uint64_t read = 0;
        while (input) {
            input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            const auto count = input.gcount();
            if (count > 0) {
                appendDigest(digest, { buffer.data(), static_cast<std::size_t>(count) });
                read += static_cast<uint64_t>(count);
            }
        }
        if (!input.eof() || read != size || std::filesystem::file_size(path) != size) {
            fail("content file changed or could not be read completely: " + pathText(relative));
        }
    }
    return digestText(digest);
}

} // namespace sokoban
