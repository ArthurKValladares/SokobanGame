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

constexpr std::array inputNames {
    std::pair { Input::Up, std::string_view("up") },
    std::pair { Input::Down, std::string_view("down") },
    std::pair { Input::Left, std::string_view("left") },
    std::pair { Input::Right, std::string_view("right") },
    std::pair { Input::CycleHero, std::string_view("cycle") },
    std::pair { Input::Interact, std::string_view("interact") },
    std::pair { Input::Undo, std::string_view("undo") },
    std::pair { Input::HandleGem, std::string_view("handleGem") },
};

// Two minutes of game time after one input is far beyond any settle this
// game has; running past it means the world never comes to rest.
constexpr float maximumSettleSeconds = 120.0f;
// Also guard zero-duration or otherwise non-advancing action cycles.
constexpr int maximumSettleTransitions = 10'000;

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

// Version 1 recordings use these identifiers in saved states and digests.
std::string_view solutionCharacterName(CharacterType character)
{
    switch (character) {
    case CharacterType::Rogue:
        return "rogue";
    case CharacterType::Druid:
        return "druid";
    default:
        return characterTypeName(character);
    }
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
        { "turnedMirrors", Json::array() },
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
                  player.character ? Json(solutionCharacterName(*player.character))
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
            result["movables"].back()["crystalOrigin"] = crystalOriginToJson<Json>(*movable.crystalOrigin);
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
    for (const auto& mirror : state.turnedMirrors) {
        result["turnedMirrors"].push_back(
            {
                { "cell", cellJson(mirror.cell) },
                { "quarterTurns", mirror.quarterTurns },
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
    for (const auto& wardrobe : state.wardrobes) {
        result["wardrobes"].push_back(
            {
                { "cell", cellJson(wardrobe.cell) },
                { "character", solutionCharacterName(wardrobe.character) },
            });
    }
    for (const auto button : state.activeButtons) {
        result["activeButtons"].push_back(cellJson(button));
    }
    for (const auto lever : state.activeLevers) {
        result["activeLevers"].push_back(cellJson(lever));
    }
    // Omit the empty set so existing state digests and recordings are stable.
    if (!state.unlockedGates.empty()) {
        result["unlockedGates"] = Json::array();
        for (const auto gate : state.unlockedGates) {
            result["unlockedGates"].push_back(cellJson(gate));
        }
    }
    if (!state.collectedPowerups.empty()) {
        result["collectedPowerups"] = Json::array();
        for (const auto powerup : state.collectedPowerups) {
            result["collectedPowerups"].push_back(cellJson(powerup));
        }
    }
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
    for (const auto& item : array("turnedMirrors")) {
        state.turnedMirrors.push_back(
            { .cell = parseCell(item.at("cell")),
              .quarterTurns = parseTurns(item.at("quarterTurns")) });
    }
    for (const auto& item : array("elevators")) {
        state.elevators.push_back(
            { .cell = parseCell(item.at("cell")),
              .phase = exactInteger<uint8_t>(item.at("phase")) });
    }
    for (const auto& item : array("minecarts")) {
        state.minecarts.push_back(
            { .cell = parseCell(item.at("cell")),
              .phase = exactInteger<uint16_t>(item.at("phase")) });
    }
    const bool hasWardrobes = value.contains("wardrobes");
    if (hasWardrobes) {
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
    }
    for (const auto& item : array("activeButtons")) {
        state.activeButtons.push_back(parseCell(item));
    }
    const bool hasLevers = value.contains("activeLevers");
    if (hasLevers) {
        for (const auto& item : array("activeLevers")) {
            const GridPosition3 cell = parseCell(item);
            if (std::ranges::find(state.activeLevers, cell) != state.activeLevers.end()) {
                throw std::runtime_error("state has a duplicate active lever");
            }
            state.activeLevers.push_back(cell);
        }
    }
    if (value.contains("unlockedGates")) {
        for (const auto& item : array("unlockedGates")) {
            const GridPosition3 cell = parseCell(item);
            if (cell.x < 0 || cell.y < 0 || cell.z < 0) {
                throw std::runtime_error("state has negative unlocked gate coordinates");
            }
            if (!state.unlockedGates.empty()) {
                const auto previous = state.unlockedGates.back();
                if (std::array { cell.z, cell.y, cell.x } <=
                    std::array { previous.z, previous.y, previous.x }) {
                    throw std::runtime_error("state unlocked gates must be unique and in z/y/x order");
                }
            }
            state.unlockedGates.push_back(cell);
        }
    }
    if (value.contains("collectedPowerups")) {
        for (const auto& item : array("collectedPowerups")) {
            const GridPosition3 cell = parseCell(item);
            if (cell.x < 0 || cell.y < 0 || cell.z < 0) {
                throw std::runtime_error("state has negative collected powerup coordinates");
            }
            if (!state.collectedPowerups.empty()) {
                const auto previous = state.collectedPowerups.back();
                if (std::array { cell.z, cell.y, cell.x } <=
                    std::array { previous.z, previous.y, previous.x }) {
                    throw std::runtime_error("state collected powerups must be unique and in z/y/x order");
                }
            }
            state.collectedPowerups.push_back(cell);
        }
    }
    // Reject unknown fields and coercions, rather than silently losing state.
    Json canonical = stateJson(
        state, activeHeroController, automaticMotionPaused);
    // Recorded solutions created before wardrobes existed have no such key.
    // Preserve that canonical legacy form while still rejecting every other
    // unknown field or coercion.
    if (!hasWardrobes) {
        canonical.erase("wardrobes");
    }
    if (!hasLevers) {
        canonical.erase("activeLevers");
    }
    if (canonical != value) {
        throw std::runtime_error(
            "state contains unknown or noncanonical fields");
    }
    output = std::move(state);
}

char kindLetter(EntityChange::Kind kind)
{
    switch (kind) {
    case EntityChange::Kind::Player:
        return 'p';
    case EntityChange::Kind::Movable:
        return 'm';
    case EntityChange::Kind::Enemy:
        return 'e';
    }
    return '?';
}

std::string_view kindWord(EntityChange::Kind kind)
{
    switch (kind) {
    case EntityChange::Kind::Player:
        return "player";
    case EntityChange::Kind::Movable:
        return "movable";
    case EntityChange::Kind::Enemy:
        return "enemy";
    }
    return "entity";
}

std::string cellText(GridPosition3 cell)
{
    return "(" + std::to_string(cell.x) + ", " + std::to_string(cell.y) + ", " +
        std::to_string(cell.z) + ")";
}

std::string describe(const EntityChange& change)
{
    std::string text = cellText(change.cell);
    if (change.dead) {
        text += ", dead";
    }
    if (change.fallen) {
        text += ", fallen";
    }
    if (change.drowned) {
        text += ", drowned";
    }
    return text;
}

std::string label(const EntityChange& change)
{
    return std::string(kindWord(change.kind)) + " " + std::to_string(change.id);
}

std::vector<EntityChange> snapshotEntities(const GameState& state)
{
    std::vector<EntityChange> entities;
    entities.reserve(
        state.players.size() + state.movables.size() + state.enemies.size());
    for (const GameState::Player& player : state.players) {
        entities.push_back(
            {
                .kind = EntityChange::Kind::Player,
                .id = player.id,
                .cell = player.cell,
                .dead = player.dead,
                .drowned = player.drowned,
            });
    }
    for (const GameState::Movable& movable : state.movables) {
        entities.push_back(
            {
                .kind = EntityChange::Kind::Movable,
                .id = movable.id,
                .cell = movable.cell,
                .dead = movable.dead,
                .fallen = movable.fallen,
            });
    }
    for (const GameState::Enemy& enemy : state.enemies) {
        entities.push_back(
            {
                .kind = EntityChange::Kind::Enemy,
                .id = enemy.id,
                .cell = enemy.cell,
                .dead = enemy.dead,
                .fallen = enemy.fallen,
            });
    }
    return entities;
}

int parseInt(std::string_view text, std::size_t line)
{
    int value = 0;
    const auto [end, error] =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc { } || end != text.data() + text.size()) {
        throw std::runtime_error(
            "solution line " + std::to_string(line) + ": '" +
            std::string(text) + "' is not a number");
    }
    return value;
}

// `m7=3,4,1+dead+fallen`
EntityChange parseChange(std::string_view token, std::size_t line)
{
    const auto fail = [&](const std::string& why) -> EntityChange {
        throw std::runtime_error(
            "solution line " + std::to_string(line) + ": change '" +
            std::string(token) + "' " + why);
    };
    const std::size_t equals = token.find('=');
    if (token.size() < 4 || equals == std::string_view::npos || equals < 2) {
        return fail("must look like m7=3,4,1");
    }
    EntityChange change;
    switch (token.front()) {
    case 'p':
        change.kind = EntityChange::Kind::Player;
        break;
    case 'm':
        change.kind = EntityChange::Kind::Movable;
        break;
    case 'e':
        change.kind = EntityChange::Kind::Enemy;
        break;
    default:
        return fail("has an unknown entity kind");
    }
    const std::string_view id = token.substr(1, equals - 1);
    const auto [idEnd, idError] =
        std::from_chars(id.data(), id.data() + id.size(), change.id);
    if (idError != std::errc { } || idEnd != id.data() + id.size() ||
        change.id == invalidEntityId) {
        return fail("has an invalid entity id");
    }
    std::string_view rest = token.substr(equals + 1);
    std::string_view flags;
    if (const std::size_t plus = rest.find('+');
        plus != std::string_view::npos) {
        flags = rest.substr(plus);
        rest = rest.substr(0, plus);
    }
    std::array<int, 3> coordinates { };
    for (std::size_t axis = 0; axis < coordinates.size(); ++axis) {
        const std::size_t comma = rest.find(',');
        if ((axis < 2) == (comma == std::string_view::npos)) {
            return fail("needs three coordinates");
        }
        coordinates[axis] = parseInt(rest.substr(0, comma), line);
        rest = comma == std::string_view::npos ? std::string_view { }
                                               : rest.substr(comma + 1);
    }
    change.cell = { coordinates[0], coordinates[1], coordinates[2] };
    while (!flags.empty()) {
        flags.remove_prefix(1);
        const std::size_t next = flags.find('+');
        const std::string_view flag = flags.substr(0, next);
        if (flag == "dead") {
            change.dead = true;
        } else if (flag == "fallen") {
            change.fallen = true;
        } else if (flag == "drowned") {
            change.drowned = true;
        } else {
            return fail("has an unknown flag");
        }
        flags = next == std::string_view::npos ? std::string_view { }
                                               : flags.substr(next);
    }
    return change;
}

std::string changeToken(const EntityChange& change)
{
    std::string token(1, kindLetter(change.kind));
    token += std::to_string(change.id) + "=" + std::to_string(change.cell.x) +
        "," + std::to_string(change.cell.y) + "," +
        std::to_string(change.cell.z);
    if (change.dead) {
        token += "+dead";
    }
    if (change.fallen) {
        token += "+fallen";
    }
    if (change.drowned) {
        token += "+drowned";
    }
    return token;
}

} // namespace

std::string_view inputName(Input input)
{
    for (const auto& [candidate, name] : inputNames) {
        if (candidate == input) {
            return name;
        }
    }
    return "?";
}

std::optional<Input> inputFromName(std::string_view name)
{
    for (const auto& [input, candidate] : inputNames) {
        if (candidate == name) {
            return input;
        }
    }
    return std::nullopt;
}

std::uint64_t levelDigest(const Level::Definition& definition)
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
            ? std::string(solutionCharacterName(*definition.character))
            : std::string("default"));
    // Rotator links decide which plates turn which units. Hashed only when
    // present so digests of screens without rotators stay unchanged.
    std::vector<Level::Rotator> rotators = definition.rotators;
    const auto cellOrder = [](GridPosition3 cell) {
        return std::array { cell.z, cell.y, cell.x };
    };
    std::ranges::sort(rotators, { }, [&](const Level::Rotator& rotator) {
        return cellOrder(rotator.cell);
    });
    for (Level::Rotator& rotator : rotators) {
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
    std::vector<Level::LockPlate> lockPlates = definition.lockPlates;
    std::ranges::sort(lockPlates, { }, [&](const Level::LockPlate& plate) {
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
    // Elevator links and stops decide which plates move which platforms and
    // where to; hashed only when present, like rotators.
    std::vector<Level::Elevator> elevators = definition.elevators;
    std::ranges::sort(elevators, { }, [&](const Level::Elevator& elevator) {
        return cellOrder(elevator.cell);
    });
    for (Level::Elevator& elevator : elevators) {
        std::ranges::sort(elevator.pressurePlates, { }, cellOrder);
        std::string text = "@elevator " + std::to_string(elevator.cell.x) +
            "," + std::to_string(elevator.cell.y) + "," +
            std::to_string(elevator.cell.z) + ":";
        for (GridPosition3 plate : elevator.pressurePlates) {
            text += " " + std::to_string(plate.x) + "," +
                std::to_string(plate.y) + "," + std::to_string(plate.z);
        }
        text += " levels";
        // Stop order is travel order, so it is hashed as authored.
        for (const int stop : elevator.levels) {
            text += " " + std::to_string(stop);
        }
        hashBytes(hash, text + "\n");
    }
    std::vector<Level::Minecart> minecarts = definition.minecarts;
    std::ranges::sort(minecarts, { }, [&](const Level::Minecart& minecart) {
        return cellOrder(minecart.cell);
    });
    for (Level::Minecart& minecart : minecarts) {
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
    std::vector<Level::Gate> gates = definition.gates;
    std::ranges::sort(gates, { }, [&](const Level::Gate& gate) {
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
    std::vector<Level::ObjectLink> objectLinks = definition.objectLinks;
    std::ranges::sort(objectLinks, { }, [&](const Level::ObjectLink& link) {
        return cellOrder(link.cell);
    });
    const auto colorChannel = [](float value) {
    return static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
    };
    for (const Level::ObjectLink& link : objectLinks) {
        hashBytes(
            hash,
            "@objectlink " + std::to_string(link.cell.x) + "," +
                std::to_string(link.cell.y) + "," +
                std::to_string(link.cell.z) + ":" +
                std::to_string(colorChannel(link.color.x)) + "," +
                std::to_string(colorChannel(link.color.y)) + "," +
                std::to_string(colorChannel(link.color.z)) + "\n");
    }
    std::vector<Level::Portal> portals = definition.portals;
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
    // Plates authored beneath units change what the screen does from its
    // first step; hashed only when present, like rotators.
    std::vector<Level::Plate> plates = definition.plates;
    std::ranges::sort(plates, { }, [&](const Level::Plate& plate) {
        return cellOrder(plate.cell);
    });
    for (const Level::Plate& plate : plates) {
        // The original button now appears as "Button North" in the editor.
        // Keep its preexisting digest spelling so recorded solutions still
        // match unchanged screens containing a covered legacy button.
        const auto name = plate.tile == TileType::ButtonNorth
            ? std::string_view("Button") : tileTypeName(plate.tile);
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
        "test;\n# see README.md > Solutions. ";
    text += solution.timed
        ? "Simulation time and controls per frame, then the winning state.\nformat 3\n"
        : "One input per step, then what it changed and its complete settled state.\nformat 2\n";
    text += "level-digest " + digestText(solution.levelDigest) + "\n";
    if (!solution.recordedFor.empty()) {
        text += "recorded-for " + solution.recordedFor + "\n";
    }
    if (const auto& run = solution.timed) {
        if (!run->playingDraft) text += "mode campaign\n";
        for (const TimedFrame& frame : run->frames) {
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
        text += "win " + std::to_string(run->inputCount) + "\nstate " +
            stateJson(run->finalState, run->activeHeroController, run->automaticMotionPaused).dump() +
            '\n';
        return text;
    }
    for (const Step& step : solution.steps) {
        text += "step ";
        text += inputName(step.input);
        for (const EntityChange& change : step.changes) {
            text += " " + changeToken(change);
        }
        text += "\n";
        text += "state " +
            stateJson(
                step.state,
                step.activeHeroController,
                step.automaticMotionPaused)
                .dump() +
            "\n";
    }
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
            if (version == "3") {
                if (!solution.steps.empty()) fail("timed recordings use frame lines");
                solution.timed.emplace();
            } else if (version != "2") {
                fail("unsupported format '" + version + "'; expected 2 or 3");
            }
            sawFormat = true;
        } else if (keyword == "level-digest") {
            if (sawDigest) fail("duplicate level-digest line");
            std::string digest;
            words >> digest;
            std::uint64_t value = 0;
            const auto [end, error] = std::from_chars(
                digest.data(), digest.data() + digest.size(), value, 16);
            if (digest.size() != 16 || error != std::errc { } ||
                end != digest.data() + digest.size()) {
                fail("level-digest must be 16 hex digits");
            }
            solution.levelDigest = value;
            sawDigest = true;
        } else if (keyword == "recorded-for") {
            std::getline(words >> std::ws, solution.recordedFor);
        } else if (keyword == "mode") {
            if (!solution.timed || sawMode || !solution.timed->frames.empty()) {
                fail("mode may appear once before the first timed frame");
            }
            std::string mode;
            std::string extra;
            words >> mode;
            if ((mode != "campaign" && mode != "draft") || (words >> extra)) {
                fail("expected campaign or draft mode");
            }
            solution.timed->playingDraft = mode == "draft";
            sawMode = true;
        } else if (keyword == "step") {
            if (solution.timed) fail("timed recordings use frame lines");
            std::string name;
            words >> name;
            const std::optional<Input> input = inputFromName(name);
            if (!input) {
                fail("unknown input '" + name + "'");
            }
            Step step { .input = *input };
            std::string token;
            while (words >> token) {
                step.changes.push_back(parseChange(token, lineNumber));
            }
            solution.steps.push_back(std::move(step));
            needsState = true;
        } else if (keyword == "frame") {
            if (!solution.timed) fail("frame requires format 3");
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
            solution.timed->frames.push_back(frame);
        } else if (keyword == "win") {
            if (!solution.timed || solution.timed->frames.empty()) {
                fail("win must follow at least one timed frame");
            }
            std::string count;
            words >> count;
            const auto [end, error] = std::from_chars(
                count.data(), count.data() + count.size(), solution.timed->inputCount);
            std::string extra;
            if (error != std::errc {} || end != count.data() + count.size() || (words >> extra)) {
                fail("invalid winning input count");
            }
            sawWin = true;
            needsState = true;
        } else if (keyword == "state") {
            if (!needsState) fail("state must immediately follow a step or win line");
            std::string payload;
            std::getline(words >> std::ws, payload);
            try {
                const Json state = Json::parse(payload);
                if (auto& run = solution.timed) {
                    parseState(state, run->finalState, run->activeHeroController, run->automaticMotionPaused);
                } else {
                    Step& step = solution.steps.back();
                    parseState(state, step.state, step.activeHeroController, step.automaticMotionPaused);
                }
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
            "solution is missing its format or level-digest line");
    }
    if (needsState) {
        throw std::runtime_error(
            "solution is missing its final state line");
    }
    if (solution.timed && !sawWin) {
        throw std::runtime_error("timed solution is missing its win line");
    }
    return solution;
}

std::string fileNameFor(LevelLocation location)
{
    return "level" + std::to_string(location.level) + "-screen" +
        std::to_string(location.screen) + ".solution";
}

Driver::Driver(const Level& level)
    : level_(level)
{
    session_.reset(level_);
}

bool Driver::settled() const
{
    // Pending motion counts only when it can run: after an undo, slides and
    // belts wait for the next step, and while a hero is dead nothing runs.
    return !session_.moving() &&
        (rules::anyPlayerDead(session_.state()) ||
         session_.automaticMotionPaused() ||
         !rules::hasPendingMotion(level_, session_.state(), false));
}

bool Driver::runUntilSettled()
{
    float elapsedSeconds = 0.0f;
    // Recorded inputs advance discrete beats. Finish the previous tile's
    // pause before admitting the next beat, even when the input is blocked.
    while (!session_.moving()) {
        const auto robotWake = session_.timeToNextRobotPatrol();
        if (!robotWake) break;
        elapsedSeconds += *robotWake;
        if (elapsedSeconds > maximumSettleSeconds) return false;
        session_.advanceActiveAction(*robotWake);
    }
    const auto originalRates = session_.stepRates();
    struct RestoreRates {
        GameplaySession& session;
        rules::StepRates rates;
        ~RestoreRates() { session.setStepRates(rates); }
    } restoreRates { session_, originalRates };
    for (int transition = 0; transition < maximumSettleTransitions;
         ++transition) {
        // Patrol motors repeat indefinitely. Only the initial admission batch
        // may start them; otherwise staggered tile pauses can keep one motor
        // running forever while another waits. Finite slides and belts still
        // settle completely before the next recorded input.
        if (transition > 0 && settled()) {
            return true;
        }
        // This is GameplayLoop's mechanical core without presentation work:
        // admit everything that can run concurrently, advance exactly to the
        // next completion, commit it, and repeat from the new world state.
        while (session_.tryStartNextAction(level_, { })) { }
        if (transition == 0) {
            auto settlingRates = originalRates;
            settlingRates.robot = 0;
            session_.setStepRates(settlingRates);
        }
        if (settled()) {
            return true;
        }
        if (!session_.moving()) {
            // A blocked belt or a current at a bank retains its direction,
            // but has no action to run. The admission pass has already tried
            // every source, so this idle state is a settled endpoint.
            return true;
        }
        const float step = session_.timeToNextCompletion();
        elapsedSeconds += step;
        if (elapsedSeconds > maximumSettleSeconds) {
            return false;
        }
        session_.advanceActiveAction(step);
        if (!session_.anyActionComplete()) {
            return false;
        }
        session_.completeActiveAction();
    }
    return settled();
}

bool Driver::apply(Input input)
{
    switch (input) {
    case Input::Up:
        session_.queueMove(MoveDirection::Up);
        break;
    case Input::Down:
        session_.queueMove(MoveDirection::Down);
        break;
    case Input::Left:
        session_.queueMove(MoveDirection::Left);
        break;
    case Input::Right:
        session_.queueMove(MoveDirection::Right);
        break;
    case Input::CycleHero:
        session_.cycleActiveHero();
        break;
    case Input::Interact:
        session_.queueActivate();
        break;
    case Input::HandleGem:
        session_.queueHandleGem();
        break;
    case Input::Undo:
        session_.queueUndo();
        break;
    }
    return runUntilSettled();
}

bool Driver::solved() const
{
    return rules::isAtUnlockedEnd(level_, session_.state());
}

bool Driver::anyPlayerDead() const
{
    return rules::anyPlayerDead(session_.state());
}

std::vector<EntityChange> changesBetween(
    const GameState& before,
    const GameState& after)
{
    const std::vector<EntityChange> previous = snapshotEntities(before);
    std::vector<EntityChange> changes;
    for (const EntityChange& entity : snapshotEntities(after)) {
        const auto match =
            std::ranges::find_if(previous, [&](const EntityChange& candidate) {
                return candidate.kind == entity.kind &&
                    candidate.id == entity.id;
            });
        if (match == previous.end() || !(*match == entity)) {
            changes.push_back(entity);
        }
    }
    return changes;
}

Recording record(
    const Level& level,
    const Level::Definition& definition,
    std::span<const Input> inputs,
    std::string recordedFor)
{
    Recording recording;
    recording.solution.levelDigest = levelDigest(definition);
    recording.solution.recordedFor = std::move(recordedFor);
    Driver driver(level);
    for (std::size_t index = 0; index < inputs.size(); ++index) {
        const GameState before = driver.state();
        if (!driver.apply(inputs[index])) {
            recording.error =
                "step " + std::to_string(index + 1) + " never came to rest";
            return recording;
        }
        recording.solution.steps.push_back(
            {
                .input = inputs[index],
                .changes = changesBetween(before, driver.state()),
                .state = driver.state(),
                .activeHeroController = driver.activeHeroController(),
                .automaticMotionPaused = driver.automaticMotionPaused(),
            });
        if (driver.solved() && index + 1 < inputs.size()) {
            recording.error = "solved after step " + std::to_string(index + 1) +
                " of " + std::to_string(inputs.size());
            return recording;
        }
    }
    if (!driver.solved()) {
        recording.error = "the inputs do not solve the screen when each "
                          "one is allowed to finish before the next";
        return recording;
    }
    recording.solved = true;
    return recording;
}

namespace {

struct TimedResult {
    std::size_t winningFrame = 0;
    TimedRun run;
    std::string error;
};

TimedResult playTimed(const Level& level, std::span<const TimedFrame> frames,
    const AnimationCatalog* animations, bool playingDraft)
{
    GameplaySession session;
    session.reset(level);
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(animations);
    presentation.resetEntities(session.state());
    for (std::size_t index = 0; index < frames.size(); ++index) {
        const TimedFrame& frame = frames[index];
        if (!validFrameDuration(frame.elapsedSeconds)) {
            return { .error = "frame " + std::to_string(index + 1) + ": invalid duration" };
        }
        const auto result = GameplayLoop::update(
            level, session, presentation, frame.input, frame.elapsedSeconds, playingDraft);
        if (result.screenSolved || result.draftSolved) {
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
    return { .error = "the timed inputs do not solve the screen" };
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

ReplayReport replayTimed(const Level& level, const TimedRun& expected,
    const AnimationCatalog* animations)
{
    const auto result = playTimed(level, expected.frames, animations, expected.playingDraft);
    if (!result.error.empty()) return { .message = result.error };
    const std::string where = "frame " + std::to_string(result.winningFrame) + " of " +
        std::to_string(expected.frames.size());
    if (result.winningFrame != expected.frames.size()) {
        return { .message = where + ": the screen is already solved" };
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

} // namespace

Recording recordTimed(
    const Level& level,
    const Level::Definition& definition,
    std::span<const TimedFrame> frames,
    std::string recordedFor,
    const AnimationCatalog* animations,
    bool playingDraft)
{
    auto result = playTimed(level, frames, animations, playingDraft);
    if (!result.error.empty()) return { .error = std::move(result.error) };
    const auto usedFrames = frames.first(result.winningFrame);
    result.run.frames.assign(usedFrames.begin(), usedFrames.end());
    return {
        .solved = true,
        .solution = {
            .levelDigest = levelDigest(definition),
            .recordedFor = std::move(recordedFor),
            .timed = std::move(result.run),
        },
    };
}

std::optional<AnimationCatalog> loadReplayAnimationCatalog(const std::filesystem::path& assetsRoot)
{
    if (!std::filesystem::exists(assetsRoot)) return std::nullopt;
    const AssetManifest manifest = AssetManifest::loadFromFile(assetsRoot / "manifest.json");
    return AnimationCatalog::loadFromFile(assetsRoot / "animation_catalog.json", manifest);
}

ReplayReport replay(const Level& level, const Solution& solution, const AnimationCatalog* animations)
{
    if (solution.timed) return replayTimed(level, *solution.timed, animations);
    Driver driver(level);
    for (std::size_t index = 0; index < solution.steps.size(); ++index) {
        const Step& step = solution.steps[index];
        const std::string where = "step " + std::to_string(index + 1) + " of " +
            std::to_string(solution.steps.size()) + " (" +
            std::string(inputName(step.input)) + ")";
        const GameState before = driver.state();
        if (!driver.apply(step.input)) {
            return { .message = where + ": the world never came to rest" };
        }
        const std::vector<EntityChange> actual =
            changesBetween(before, driver.state());
        const std::vector<EntityChange> current =
            snapshotEntities(driver.state());
        for (const EntityChange& expected : step.changes) {
            const auto found = std::ranges::find_if(
                current, [&](const EntityChange& candidate) {
                    return candidate.kind == expected.kind &&
                        candidate.id == expected.id;
                });
            if (found == current.end()) {
                return {
                    .message =
                        where + ": " + label(expected) + " no longer exists",
                };
            }
            if (!(*found == expected)) {
                return {
                    .message = where + ": " + label(expected) +
                        " should be at " + describe(expected) + " but is at " +
                        describe(*found),
                };
            }
        }
        for (const EntityChange& change : actual) {
            const bool expected = std::ranges::any_of(
                step.changes, [&](const EntityChange& candidate) {
                    return candidate.kind == change.kind &&
                        candidate.id == change.id;
                });
            if (!expected) {
                return {
                    .message = where + ": " + label(change) +
                        " unexpectedly changed to " + describe(change),
                };
            }
        }
        // Older recordings leave movement facing unspecified. Their replay
        // supplies it, while explicit headings in current recordings must match.
        GameState expected = step.state;
        for (std::size_t i = 0; i < expected.players.size() && i < driver.state().players.size(); ++i) {
            if (!expected.players[i].facing) expected.players[i].facing = driver.state().players[i].facing;
        }
        for (std::size_t i = 0; i < expected.movables.size() && i < driver.state().movables.size(); ++i) {
            auto& origin = expected.movables[i].crystalOrigin;
            const auto& actualOrigin = driver.state().movables[i].crystalOrigin;
            if (origin && actualOrigin && !origin->facing) origin->facing = actualOrigin->facing;
        }
        if (expected != driver.state() ||
            step.activeHeroController != driver.activeHeroController() ||
            step.automaticMotionPaused != driver.automaticMotionPaused()) {
            const Json expectedState = stateJson(
                expected,
                step.activeHeroController,
                step.automaticMotionPaused);
            const Json currentState = stateJson(
                driver.state(),
                driver.activeHeroController(),
                driver.automaticMotionPaused());
            return { .message = where + ": " + describeStateMismatch(expectedState, currentState) };
        }
        if (driver.solved() && index + 1 < solution.steps.size()) {
            return {
                .message = where + ": the screen is already solved, " +
                    std::to_string(solution.steps.size() - index - 1) +
                    " steps early",
            };
        }
    }
    if (!driver.solved()) {
        return {
            .message = "every step matched, but the screen is not solved "
                       "at the end",
        };
    }
    return {
        .passed = true,
        .message =
            "solved in " + std::to_string(solution.steps.size()) + " steps",
    };
}

} // namespace sokoban::solution
