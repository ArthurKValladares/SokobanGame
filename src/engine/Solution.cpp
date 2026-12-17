#include "engine/Solution.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/Character.hpp"
#include "engine/CrystalOriginJson.hpp"
#include "engine/Rules.hpp"
#include "engine/Time.hpp"
#include "engine/UserSettingsConfig.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace sokoban::solution {
namespace {

constexpr float maximumTimedFrameSeconds = SimulationTiming::maximumDeltaSeconds *
    config::simulationSpeedSliderMaximum;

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
        std::pair { 'G', &input.handleGemPressed },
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

Json cellJson(GridPosition3 cell)
{
    return Json::array({ cell.x, cell.y, cell.z });
}

template <typename Integer> Integer exactInteger(const Json& value)
{
    if (!value.is_number_integer()) {
        throw std::runtime_error("state expects an integer");
    }
    if (value.is_number_unsigned()) {
        if (value.get<std::uint64_t>() >
            static_cast<std::uint64_t>(std::numeric_limits<Integer>::max())) {
            throw std::runtime_error("state integer is out of range");
        }
    } else {
        const auto number = value.get<std::int64_t>();
        if constexpr (std::is_unsigned_v<Integer>) {
            if (number < 0 ||
                static_cast<std::uint64_t>(number) >
                    std::numeric_limits<Integer>::max()) {
                throw std::runtime_error("state integer is out of range");
            }
        } else if (
            number < std::numeric_limits<Integer>::min() ||
            number > std::numeric_limits<Integer>::max()) {
            throw std::runtime_error("state integer is out of range");
        }
    }
    return value.get<Integer>();
}

GridPosition3 parseCell(const Json& value)
{
    if (!value.is_array() || value.size() != 3) {
        throw std::runtime_error("state cell needs three coordinates");
    }
    return { exactInteger<int>(value[0]),
             exactInteger<int>(value[1]),
             exactInteger<int>(value[2]) };
}

Json directionJson(std::optional<MoveDirection> direction)
{
    return direction ? Json(static_cast<int>(*direction)) : Json(nullptr);
}

std::optional<MoveDirection> parseDirection(const Json& value)
{
    if (value.is_null()) return std::nullopt;
    const int direction = exactInteger<int>(value);
    if (direction < 0 || direction > static_cast<int>(MoveDirection::Right)) {
        throw std::runtime_error("state has an unknown sliding direction");
    }
    return static_cast<MoveDirection>(direction);
}

uint8_t parseTurns(const Json& value)
{
    const auto turns = exactInteger<uint8_t>(value);
    if (turns > 3) throw std::runtime_error("state quarterTurns must be 0-3");
    return turns;
}

Json stateJson(
    const GameState& state,
    EntityId activeController,
    bool motionPaused)
{
    Json result = {
        { "activeHeroController", activeController },
        { "automaticMotionPaused", motionPaused },
        { "players", Json::array() },
        { "movables", Json::array() },
        { "enemies", Json::array() },
        { "elevators", Json::array() },
        { "minecarts", Json::array() },
        { "wardrobes", Json::array() },
        { "activeButtons", Json::array() },
        { "activeLevers", Json::array() },
    };
    for (const auto& player : state.players) {
        result["players"].push_back(
            {
                { "id", player.id },
                { "cell", cellJson(player.cell) },
                { "character",
                  player.character ? Json(characterTypeName(*player.character))
                                   : Json(nullptr) },
                { "controller", player.controller },
                { "dead", player.dead },
                { "drowned", player.drowned },
                { "sliding", directionJson(player.sliding) },
                { "quarterTurns", player.quarterTurns },
            });
        if (const auto grants = player.abilityGrants.packed(); grants != 0) {
            result["players"].back()["abilityGrants"] = grants;
        }
        if (player.facing) result["players"].back()["facing"] = directionJson(player.facing);
        if (!player.carriedGems.empty()) {
            result["players"].back()["carriedGems"] = player.carriedGems;
        }
    }
    for (const auto& movable : state.movables) {
        result["movables"].push_back(
            {
                { "id", movable.id },
                { "type", tileTypeName(movable.type) },
                { "cell", cellJson(movable.cell) },
                { "dead", movable.dead },
                { "fallen", movable.fallen },
                { "sliding", directionJson(movable.sliding) },
                { "quarterTurns", movable.quarterTurns },
            });
        if (movable.crystalOrigin) {
            result["movables"].back()["crystalOrigin"] = crystalOriginToJson<Json>(
                *movable.crystalOrigin);
        }
    }
    for (const auto& enemy : state.enemies) {
        result["enemies"].push_back(
            {
                { "id", enemy.id },
                { "cell", cellJson(enemy.cell) },
                { "dead", enemy.dead },
                { "fallen", enemy.fallen },
                { "sliding", directionJson(enemy.sliding) },
                { "quarterTurns", enemy.quarterTurns },
            });
    }
    for (const auto& elevator : state.elevators) {
        result["elevators"].push_back(
            {
                { "cell", cellJson(elevator.cell) },
                { "phase", elevator.phase },
            });
    }
    for (const auto& minecart : state.minecarts) {
        result["minecarts"].push_back(
            {
                { "cell", cellJson(minecart.cell) },
                { "phase", minecart.phase },
            });
    }
    if (!state.pistons.empty()) {
        result["pistons"] = Json::array();
        for (const auto& piston : state.pistons) {
            result["pistons"].push_back({ { "extended", piston.extended } });
        }
    }
    for (const auto& wardrobe : state.wardrobes) {
        result["wardrobes"].push_back(
            {
                { "cell", cellJson(wardrobe.cell) },
                { "character", characterTypeName(wardrobe.character) },
            });
    }
    for (const auto button : state.activeButtons) {
        result["activeButtons"].push_back(cellJson(button));
    }
    for (const auto lever : state.activeLevers) {
        result["activeLevers"].push_back(cellJson(lever));
    }
    // Empty sets stay absent so old solution files and digests remain valid.
    const auto writeCells = [&](const char* name, const std::vector<GridPosition3>& cells) {
        if (cells.empty()) return;
        Json& items = result[name] = Json::array();
        for (const auto cell : cells) {
            items.push_back(cellJson(cell));
        }
    };
    writeCells("unlockedGates", state.unlockedGates);
    writeCells("collectedPowerups", state.collectedPowerups);
    writeCells("crumbledFloors", state.crumbledFloors);
    return result;
}

void parseState(const Json& value, GameState& output,
    EntityId& activeHeroController, bool& automaticMotionPaused)
{
    GameState state;
    activeHeroController =
        exactInteger<EntityId>(value.at("activeHeroController"));
    automaticMotionPaused = value.at("automaticMotionPaused").get<bool>();
    const auto array = [&](const char* name) -> const Json& {
        const auto& items = value.at(name);
        if (!items.is_array()) {
            throw std::runtime_error(
                std::string("state '") + name + "' must be an array");
        }
        return items;
    };
    for (const auto& item : array("players")) {
        std::optional<CharacterType> character;
        if (!item.at("character").is_null()) {
            character =
                characterTypeFromName(item.at("character").get<std::string>());
            if (!character)
                throw std::runtime_error("state has an unknown character");
        }
        const auto grants = item.contains("abilityGrants")
            ? exactInteger<uint32_t>(item.at("abilityGrants")) : 0;
        if (grants > CharacterAbilityGrants::maxPacked) {
            throw std::runtime_error("state has unknown ability grant bits");
        }
        state.players.push_back(
            {
                .id = exactInteger<EntityId>(item.at("id")),
                .cell = parseCell(item.at("cell")),
                .character = character,
                .controller = exactInteger<EntityId>(item.at("controller")),
                .dead = item.at("dead").get<bool>(),
                .drowned = item.at("drowned").get<bool>(),
                .sliding = parseDirection(item.at("sliding")),
                .quarterTurns = parseTurns(item.at("quarterTurns")),
                .abilityGrants = CharacterAbilityGrants::unpack(grants),
                .facing = item.contains("facing") ? parseDirection(item.at("facing")) : std::nullopt,
            });
        if (item.contains("carriedGems")) {
            const auto& inventory = item.at("carriedGems");
            if (!inventory.is_array() || inventory.empty()) {
                throw std::runtime_error("state carriedGems must be a non-empty array");
            }
            state.players.back().carriedGems = carriedGemsFromJson(inventory);
        }
    }
    for (const auto& item : array("movables")) {
        const auto type = tileTypeFromName(item.at("type").get<std::string>());
        if (!type)
            throw std::runtime_error("state has an unknown movable type");
        state.movables.push_back(
            {
                .id = exactInteger<EntityId>(item.at("id")),
                .type = *type,
                .cell = parseCell(item.at("cell")),
                .fallen = item.at("fallen").get<bool>(),
                .dead = item.at("dead").get<bool>(),
                .sliding = parseDirection(item.at("sliding")),
                .quarterTurns = parseTurns(item.at("quarterTurns")),
                .crystalOrigin = item.contains("crystalOrigin")
                    ? std::optional(crystalOriginFromJson(item.at("crystalOrigin"), *type))
                    : std::nullopt,
            });
    }
    for (const auto& item : array("enemies")) {
        state.enemies.push_back(
            {
                .id = exactInteger<EntityId>(item.at("id")),
                .cell = parseCell(item.at("cell")),
                .fallen = item.at("fallen").get<bool>(),
                .dead = item.at("dead").get<bool>(),
                .sliding = parseDirection(item.at("sliding")),
                .quarterTurns = parseTurns(item.at("quarterTurns")),
            });
    }
    for (const auto& item : array("elevators")) {
        const auto phase = exactInteger<uint8_t>(item.at("phase"));
        if (phase > 1) throw std::runtime_error("Elevator phase must be 0 or 1");
        state.elevators.push_back({ .cell = parseCell(item.at("cell")), .phase = phase });
    }
    for (const auto& item : array("minecarts")) {
        state.minecarts.push_back(
            { .cell = parseCell(item.at("cell")),
              .phase = exactInteger<uint16_t>(item.at("phase")) });
    }
    if (value.contains("pistons")) {
        for (const auto& item : array("pistons")) {
            state.pistons.push_back({ .extended = item.at("extended").get<bool>() });
        }
    }
    for (const auto& item : array("wardrobes")) {
        const std::optional<CharacterType> character =
            characterTypeFromName(item.at("character").get<std::string>());
        if (!character) {
            throw std::runtime_error("state has an unknown wardrobe character");
        }
        state.wardrobes.push_back({
            .cell = parseCell(item.at("cell")),
            .character = *character,
        });
    }
    for (const auto& item : array("activeButtons")) {
        state.activeButtons.push_back(parseCell(item));
    }
    for (const auto& item : array("activeLevers")) {
        const GridPosition3 cell = parseCell(item);
        if (std::ranges::find(state.activeLevers, cell) != state.activeLevers.end()) {
            throw std::runtime_error("state has a duplicate active lever");
        }
        state.activeLevers.push_back(cell);
    }
    const auto readOrderedCells = [&](const char* name, std::vector<GridPosition3>& cells) {
        if (!value.contains(name)) return;
        for (const auto& item : array(name)) {
            const GridPosition3 cell = parseCell(item);
            if (cell.x < 0 || cell.y < 0 || cell.z < 0) {
                throw std::runtime_error(std::string("state has negative ") + name + " coordinates");
            }
            if (!cells.empty() && gridOrder(cell) <= gridOrder(cells.back())) {
                throw std::runtime_error(
                    std::string("state ") + name + " must be unique and in z/y/x order");
            }
            cells.push_back(cell);
        }
    };
    readOrderedCells("unlockedGates", state.unlockedGates);
    readOrderedCells("collectedPowerups", state.collectedPowerups);
    readOrderedCells("crumbledFloors", state.crumbledFloors);
    // Reject unknown fields and coercions, rather than silently losing state.
    const Json canonical = stateJson(state, activeHeroController, automaticMotionPaused);
    if (canonical != value) {
        throw std::runtime_error(
            "state contains unknown or noncanonical fields");
    }
    output = std::move(state);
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
    // Rotator links decide which plates turn which units. Hashed only when
    // present so digests of puzzles without rotators stay unchanged.
    std::vector<Puzzle::Rotator> rotators = definition.rotators;
    const auto cellOrder = [](GridPosition3 cell) {
        return std::array { cell.z, cell.y, cell.x };
    };
    std::ranges::sort(rotators, { }, [&](const Puzzle::Rotator& rotator) {
        return cellOrder(rotator.cell);
    });
    for (Puzzle::Rotator& rotator : rotators) {
        std::ranges::sort(rotator.pressurePlates, { }, cellOrder);
        std::string text = "@rotator " + std::to_string(rotator.cell.x) + "," +
            std::to_string(rotator.cell.y) + "," +
            std::to_string(rotator.cell.z) + ":";
        for (GridPosition3 plate : rotator.pressurePlates) {
            text += " " + std::to_string(plate.x) + "," +
                std::to_string(plate.y) + "," + std::to_string(plate.z);
        }
        hashBytes(hash, text + "\n");
    }
    std::vector<Puzzle::Piston> pistons = definition.pistons;
    std::ranges::sort(pistons, {}, [&](const Puzzle::Piston& piston) {
        return cellOrder(piston.cell);
    });
    for (auto& piston : pistons) {
        std::ranges::sort(piston.pressurePlates, {}, cellOrder);
        std::string text = "@piston " + std::to_string(piston.cell.x) + "," +
            std::to_string(piston.cell.y) + "," + std::to_string(piston.cell.z) + ":";
        for (const auto plate : piston.pressurePlates) {
            text += " " + std::to_string(plate.x) + "," +
                std::to_string(plate.y) + "," + std::to_string(plate.z);
        }
        hashBytes(hash, text + "\n");
    }
    std::vector<Puzzle::LockPlate> lockPlates = definition.lockPlates;
    std::ranges::sort(lockPlates, { }, [&](const Puzzle::LockPlate& plate) {
        return cellOrder(plate.cell);
    });
    for (auto& plate : lockPlates) {
        std::ranges::sort(plate.pressurePlates, { }, cellOrder);
        std::string text = "@lockplate " + std::to_string(plate.cell.x) + "," +
            std::to_string(plate.cell.y) + "," + std::to_string(plate.cell.z) +
            (plate.startEnabled ? ":enabled" : ":disabled");
        for (GridPosition3 link : plate.pressurePlates) {
            text += " " + std::to_string(link.x) + "," +
                std::to_string(link.y) + "," + std::to_string(link.z);
        }
        hashBytes(hash, text + "\n");
    }
    // The two automatic stops and initial position determine the ride.
    std::vector<Puzzle::Elevator> elevators = definition.elevators;
    std::ranges::sort(elevators, { }, [&](const Puzzle::Elevator& elevator) {
        return cellOrder(elevator.cell);
    });
    for (const Puzzle::Elevator& elevator : elevators) {
        std::string text = "@elevator " + std::to_string(elevator.cell.x) +
            "," + std::to_string(elevator.cell.y) + "," +
            std::to_string(elevator.cell.z) + ": automatic";
        for (const int stop : elevator.levels) {
            text += " " + std::to_string(stop);
        }
        hashBytes(hash, text + "\n");
    }
    std::vector<Puzzle::Minecart> minecarts = definition.minecarts;
    std::ranges::sort(minecarts, { }, [&](const Puzzle::Minecart& minecart) {
        return cellOrder(minecart.cell);
    });
    for (Puzzle::Minecart& minecart : minecarts) {
        std::ranges::sort(minecart.pressurePlates, { }, cellOrder);
        std::string text = "@minecart " + std::to_string(minecart.cell.x) +
            "," + std::to_string(minecart.cell.y) + "," +
            std::to_string(minecart.cell.z) + ":";
        for (GridPosition3 plate : minecart.pressurePlates) {
            text += " " + std::to_string(plate.x) + "," +
                std::to_string(plate.y) + "," + std::to_string(plate.z);
        }
        text += " direction " + std::to_string(minecart.initialDirection);
        hashBytes(hash, text + "\n");
    }
    // Explicit plate links, including an empty list, determine gate behavior.
    // Colors are editor bookkeeping; record/link ordering is not gameplay.
    std::vector<Puzzle::Gate> gates = definition.gates;
    std::ranges::sort(gates, { }, [&](const Puzzle::Gate& gate) {
        return cellOrder(gate.cell);
    });
    for (auto& gate : gates) {
        std::ranges::sort(gate.pressurePlates, { }, cellOrder);
        std::string text = "@gate " + std::to_string(gate.cell.x) + "," +
            std::to_string(gate.cell.y) + "," + std::to_string(gate.cell.z) +
            (gate.startOpen ? ":open" : ":closed");
        for (GridPosition3 plate : gate.pressurePlates) {
            text += " " + std::to_string(plate.x) + "," +
                std::to_string(plate.y) + "," + std::to_string(plate.z);
        }
        hashBytes(hash, text + "\n");
    }
    // Object-link colors are gameplay groups. Hash the same 8-bit channels
    // the editor uses for equality so insignificant float spelling changes do
    // not invalidate a recording while a real regrouping always does.
    std::vector<Puzzle::ObjectLink> objectLinks = definition.objectLinks;
    std::ranges::sort(objectLinks, { }, [&](const Puzzle::ObjectLink& link) {
        return cellOrder(link.cell);
    });
    const auto colorChannel = [](float value) {
    return static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
    };
    for (const Puzzle::ObjectLink& link : objectLinks) {
        hashBytes(
            hash,
            "@objectlink " + std::to_string(link.cell.x) + "," +
                std::to_string(link.cell.y) + "," +
                std::to_string(link.cell.z) + ":" +
                std::to_string(colorChannel(link.color.x)) + "," +
                std::to_string(colorChannel(link.color.y)) + "," +
                std::to_string(colorChannel(link.color.z)) + "\n");
    }
    std::vector<Puzzle::Portal> portals = definition.portals;
    std::ranges::sort(portals, { }, [&](const auto& portal) {
        return cellOrder(portal.cell);
    });
    for (const auto& portal : portals) {
        hashBytes(
            hash,
            "@portal " + std::to_string(portal.cell.x) + "," +
                std::to_string(portal.cell.y) + "," +
                std::to_string(portal.cell.z) + ":" +
                std::to_string(colorChannel(portal.color.x)) + "," +
                std::to_string(colorChannel(portal.color.y)) + "," +
                std::to_string(colorChannel(portal.color.z)) + "\n");
    }
    // The physical edge is the same whichever side was painted.
    auto fences = definition.fences;
    std::ranges::sort(fences, {}, &Puzzle::Fence::edgeKey);
    for (const auto& fence : fences) {
        const auto [z, y, x, axis] = fence.edgeKey();
        hashBytes(hash, "@fence " + std::to_string(x) + "," + std::to_string(y) +
            "," + std::to_string(z) + ":" + std::to_string(axis) + "\n");
    }
    // Plates authored beneath units change what the puzzle does from its
    // first step; hashed only when present, like rotators.
    std::vector<Puzzle::Plate> plates = definition.plates;
    std::ranges::sort(plates, { }, [&](const Puzzle::Plate& plate) {
        return cellOrder(plate.cell);
    });
    for (const Puzzle::Plate& plate : plates) {
        const auto name = tileTypeName(plate.tile);
        hashBytes(
            hash,
            "@plate " + std::to_string(plate.cell.x) + "," +
                std::to_string(plate.cell.y) + "," +
                std::to_string(plate.cell.z) + ":" +
                std::string(name) + "\n");
    }
    return hash;
}

std::uint64_t stateDigest(const GameState& state,
    EntityId activeHeroController, bool automaticMotionPaused)
{
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    hashBytes(hash, stateJson(state, activeHeroController, automaticMotionPaused).dump());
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
        stateJson(run.finalState, run.activeHeroController, run.automaticMotionPaused).dump() +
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

std::string describeStateMismatch(const Json& expected, const Json& actual)
{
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
    result.run.frames.assign(usedFrames.begin(), usedFrames.end());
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
        return { .message = where + ": " + describeStateMismatch(
            stateJson(expected.finalState, expected.activeHeroController, expected.automaticMotionPaused),
            stateJson(actual.finalState, actual.activeHeroController, actual.automaticMotionPaused)) };
    }
    return { .passed = true, .message = "solved in " + std::to_string(expected.inputCount) + " inputs" };
}

} // namespace sokoban::solution
