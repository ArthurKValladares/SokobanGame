#include "engine/PuzzleRecords.hpp"

#include "engine/JsonValues.hpp"
#include "engine/LightingMoodJson.hpp"
#include "engine/Lookup.hpp"
#include "engine/TileTypes.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <utility>

namespace sokoban::puzzleRecords {
namespace {

using Json = nlohmann::json;
using Board = Puzzle::Definition;

// The fields of a record. Each of these names the field that it cannot read.

const Json& field(const Json& record, const char* name)
{
    const auto found = record.find(name);
    if (found == record.end()) fail("'", name, "' is required");
    return *found;
}

bool has(const Json& record, const char* name)
{
    return record.find(name) != record.end();
}

std::string text(const Json& record, const char* name)
{
    const Json& value = field(record, name);
    if (!value.is_string()) fail("'", name, "' must be text");
    return value.get<std::string>();
}

// One that may be left out.
std::string optionalText(const Json& record, const char* name)
{
    return has(record, name) ? text(record, name) : std::string {};
}

// Something that `find` knows by its name.
auto named(const Json& record, const char* name, const auto& find)
{
    const std::string value = text(record, name);
    const auto found = find(std::string_view(value));
    if (!found) fail("'", name, "' cannot be '", value, "'");
    return *found;
}

bool flag(const Json& record, const char* name)
{
    if (!has(record, name)) return false;
    if (!record.at(name).is_boolean()) fail("'", name, "' must be true or false");
    return record.at(name).get<bool>();
}

float number(const Json& record, const char* name)
{
    const Json& value = field(record, name);
    if (!value.is_number()) fail("'", name, "' must be a number");
    return value.get<float>();
}

float optionalNumber(const Json& record, const char* name, float standard)
{
    return has(record, name) ? number(record, name) : standard;
}

template <typename Integer>
Integer whole(const Json& value, const char* name)
{
    if (!value.is_number_integer()) fail("'", name, "' must be a whole number");
    const auto result = wholeNumber<Integer>(value);
    if (!result) fail("'", name, "' is out of range");
    return *result;
}

template <typename Integer>
Integer wholeField(const Json& record, const char* name)
{
    return whole<Integer>(field(record, name), name);
}

// One that is not negative.
int count(const Json& value, const char* name)
{
    const int result = whole<int>(value, name);
    if (result < 0) fail("'", name, "' must not be negative");
    return result;
}

const Json& list(const Json& record, const char* name)
{
    const Json& value = field(record, name);
    if (!value.is_array()) fail("'", name, "' must be a list");
    return value;
}

const Json& three(const Json& value, const char* name)
{
    if (!value.is_array() || value.size() != 3) fail("'", name, "' must be a list of three numbers");
    return value;
}

Vec3 vector(const Json& record, const char* name)
{
    const Json& value = three(field(record, name), name);
    if (!std::ranges::all_of(value, &Json::is_number)) fail("'", name, "' must contain only numbers");
    return { value[0].get<float>(), value[1].get<float>(), value[2].get<float>() };
}

Vec3 color(const Json& record)
{
    return vector(record, "color");
}

GridPosition3 toCell(const Json& value, const char* name)
{
    three(value, name);
    return { count(value[0], name), count(value[1], name), count(value[2], name) };
}

GridPosition3 cell(const Json& record)
{
    return toCell(field(record, "cell"), "cell");
}

std::vector<GridPosition3> plates(const Json& record)
{
    std::vector<GridPosition3> cells;
    for (const Json& plate : list(record, "plates")) cells.push_back(toCell(plate, "plates"));
    return cells;
}

constexpr std::array<std::string_view, 4> directionNames { "north", "east", "south", "west" };

std::optional<int> directionFromName(std::string_view name)
{
    const auto* found = findIn(directionNames, name);
    return found ? std::optional(static_cast<int>(found - directionNames.data())) : std::nullopt;
}

// Clockwise turns from north.
int turnsFromNorth(const Json& record, const char* name)
{
    const int turns = wholeField<int>(record, name);
    if (turns < 0 || turns > 3) fail("'", name, "' must be from 0 (north) to 3 (west)");
    return turns;
}

// Writing.

Json json(Vec3 value)
{
    return { value.x, value.y, value.z };
}

Json json(GridPosition3 cell)
{
    return { cell.x, cell.y, cell.z };
}

Json json(const std::vector<GridPosition3>& cells)
{
    Json result = Json::array();
    for (const GridPosition3 cell : cells) result.push_back(json(cell));
    return result;
}

std::string line(std::string_view name, const Json& record)
{
    return "@" + std::string(name) + " " + record.dump();
}

// The records, in the order of the table below: how each is read and written.
// What is the default is left out of the file.

GroundRock groundRock(const Json& record)
{
    GroundRock rock;
    if (has(record, "body")) rock.body = named(record, "body", groundBodySetFromKey);
    if (has(record, "rock")) rock.color = vector(record, "rock");
    return rock;
}

void readGroundSplat(const Json& record, BoardFile& file)
{
    const GroundRock rock = groundRock(record);
    file.board.groundSplats.push_back({
        .name = text(record, "name"),
        .base = text(record, "base"),
        .detail = text(record, "detail"),
        .mask = text(record, "mask"),
        .color = color(record),
        .texture2 = optionalText(record, "texture2"),
        .texture3 = optionalText(record, "texture3"),
        .paintedMask = has(record, "maskPng")
            ? GroundBlendMask::fromPngHex(text(record, "maskPng")) : GroundBlendMask {},
        .body = rock.body,
        .rockColor = rock.color,
    });
}

void writeGroundSplats(const Board& board, Lines& lines)
{
    for (const Puzzle::GroundSplat& splat : board.groundSplats) {
        Json record { { "name", splat.name }, { "base", splat.base }, { "detail", splat.detail },
            { "mask", splat.mask }, { "color", json(splat.color) } };
        if (!splat.texture2.empty()) record["texture2"] = splat.texture2;
        if (!splat.texture3.empty()) record["texture3"] = splat.texture3;
        if (splat.paintedMask) record["maskPng"] = splat.paintedMask.pngHex();
        if (splat.body != GroundBodySet::Classic) record["body"] = groundBodySetKey(splat.body);
        if (splat.rockColor != defaultGroundRockColor) record["rock"] = json(splat.rockColor);
        lines.push_back(line("groundsplat", record));
    }
}

void readGroundPaint(const Json& record, BoardFile& file)
{
    // A tile without a rock of its own has to name its map.
    const bool hasRock = has(record, "body");
    file.board.groundPaint.push_back({
        .cell = cell(record),
        .splat = hasRock ? optionalText(record, "splat") : text(record, "splat"),
        .rock = hasRock ? std::optional(groundRock(record)) : std::nullopt,
    });
}

void writeGroundPaint(const Board& board, Lines& lines)
{
    for (const Puzzle::GroundPaint& paint : board.groundPaint) {
        Json record { { "cell", json(paint.cell) } };
        if (!paint.splat.empty()) record["splat"] = paint.splat;
        if (paint.rock) {
            record["body"] = groundBodySetKey(paint.rock->body);
            if (paint.rock->color != defaultGroundRockColor) record["rock"] = json(paint.rock->color);
        }
        lines.push_back(line("groundpaint", record));
    }
}

void readTileRotation(const Json& record, BoardFile& file)
{
    file.board.tileRotations.push_back({
        .cell = cell(record), .quarterTurns = wholeField<uint8_t>(record, "quarterTurns") });
}

void writeTileRotations(const Board& board, Lines& lines)
{
    for (const Puzzle::TileRotation& rotation : board.tileRotations) {
        lines.push_back(line("tilerotation",
            { { "cell", json(rotation.cell) }, { "quarterTurns", rotation.quarterTurns } }));
    }
}

void readCamera(const Json& record, BoardFile& file)
{
    file.board.cameraAngles = {
        .pitchDegrees = number(record, "pitch"), .yawDegrees = number(record, "yaw") };
}

void writeCamera(const Board& board, Lines& lines)
{
    if (!board.cameraAngles) return;
    lines.push_back(line("camera",
        { { "pitch", board.cameraAngles->pitchDegrees }, { "yaw", board.cameraAngles->yawDegrees } }));
}

void readZoom(const Json& record, BoardFile& file)
{
    const Json& cell = three(field(record, "cell"), "cell");
    const Json& size = three(field(record, "size"), "size");
    file.board.zoom = {
        .cell = { whole<int>(cell[0], "cell"), whole<int>(cell[1], "cell"), whole<int>(cell[2], "cell") },
        .width = whole<uint32_t>(size[0], "size"),
        .height = whole<uint32_t>(size[1], "size"),
        .depth = whole<uint32_t>(size[2], "size"),
        .scale = optionalNumber(record, "scale", 1.0f),
    };
}

void writeZoom(const Board& board, Lines& lines)
{
    if (!board.zoom) return;
    const BoardZoom& zoom = *board.zoom;
    Json record { { "cell", json(zoom.cell) }, { "size", { zoom.width, zoom.height, zoom.depth } } };
    if (zoom.scale != 1.0f) record["scale"] = zoom.scale;
    lines.push_back(line("zoom", record));
}

constexpr std::array<std::string_view, lightingMoods.size()> lightingMoodIds {
    "daylight", "golden-hour", "overcast", "moonlight",
};

std::optional<LightingMood> lightingMoodFromId(std::string_view id)
{
    const auto* found = findIn(lightingMoodIds, id);
    return found ? std::optional(lightingMoods[static_cast<std::size_t>(found - lightingMoodIds.data())])
                 : std::nullopt;
}

void readLighting(const Json& record, BoardFile& file)
{
    file.board.lighting = {
        .sunAzimuthDegrees = number(record, "azimuth"),
        .sunTiltDegrees = number(record, "tilt"),
        .mood = named(record, "mood", lightingMoodFromId),
    };
    if (has(record, "customMood")) {
        file.board.lighting->customMood = record.at("customMood").get<NamedLightingMood>();
    }
}

void writeLighting(const Board& board, Lines& lines)
{
    if (!board.lighting) return;
    const BoardLighting& lighting = *board.lighting;
    const auto mood = std::ranges::find(lightingMoods, lighting.mood) - lightingMoods.begin();
    Json record { { "azimuth", lighting.sunAzimuthDegrees }, { "tilt", lighting.sunTiltDegrees },
        { "mood", lightingMoodIds[static_cast<std::size_t>(mood)] } };
    if (lighting.customMood) record["customMood"] = *lighting.customMood;
    lines.push_back(line("lighting", record));
}

void readWaterLook(const Json& record, BoardFile& file)
{
    file.board.waterLook = {
        .color = color(record),
        .clarity = number(record, "clarity"),
        .depth = optionalNumber(record, "depth", BoardWater::defaultDepth),
    };
}

void writeWaterLook(const Board& board, Lines& lines)
{
    if (!board.waterLook) return;
    Json record { { "color", json(board.waterLook->color) }, { "clarity", board.waterLook->clarity } };
    if (board.waterLook->depth != BoardWater::defaultDepth) record["depth"] = board.waterLook->depth;
    lines.push_back(line("waterlook", record));
}

void readWeather(const Json& record, BoardFile& file)
{
    BoardWeather weather = BoardWeather::standard(named(record, "kind", weatherKindFromName));
    weather.intensity = optionalNumber(record, "intensity", weather.intensity);
    weather.wind = optionalNumber(record, "wind", weather.wind);
    weather.directionDegrees = optionalNumber(record, "direction", weather.directionDegrees);
    weather.clear = optionalNumber(record, "clear", weather.clear);
    file.board.weather = weather;
}

// Written whole: a level keeps its weather when a kind's own is retuned.
void writeWeather(const Board& board, Lines& lines)
{
    if (!board.weather) return;
    const BoardWeather& weather = *board.weather;
    lines.push_back(line("weather", { { "kind", weatherKindName(weather.kind) },
        { "intensity", weather.intensity }, { "wind", weather.wind },
        { "direction", weather.directionDegrees }, { "clear", weather.clear } }));
}

void readLevel(const Json& record, BoardFile& file)
{
    file.board.levelType = named(record, "type", levelTypeFromName);
    if (has(record, "islands")) file.board.islandBiome = named(record, "islands", islandBiomeFromName);
}

void writeLevel(const Board& board, Lines& lines)
{
    if (board.levelType == LevelType::Floating && board.islandBiome == IslandBiome::Woodland) return;
    Json record { { "type", levelTypeName(board.levelType) } };
    if (board.islandBiome != IslandBiome::Woodland) record["islands"] = islandBiomeName(board.islandBiome);
    lines.push_back(line("level", record));
}

void readIslands(const Json& record, BoardFile& file)
{
    BakedBackgroundIslands& baked = file.board.backgroundIslands;
    baked.seed = wholeField<uint32_t>(record, "seed");
    baked.islands.emplace();
    for (const Json& island : list(record, "placed")) {
        baked.islands->push_back({
            .position = vector(island, "at"),
            .yawDegrees = number(island, "turn"),
            .scale = number(island, "scale"),
            .kind = wholeField<uint8_t>(island, "kind"),
            .farCopy = flag(island, "far"),
            .key = wholeField<uint32_t>(island, "key"),
        });
    }
}

// Only a Floating level has islands, and only once it has been baked.
void writeIslands(const Board& board, Lines& lines)
{
    if (board.levelType != LevelType::Floating || !board.backgroundIslands.islands) return;
    Json placed = Json::array();
    for (const BackgroundIsland& island : *board.backgroundIslands.islands) {
        Json entry { { "at", json(island.position) }, { "turn", island.yawDegrees }, { "scale", island.scale },
            { "kind", island.kind }, { "key", island.key } };
        if (island.farCopy) entry["far"] = true;
        placed.push_back(std::move(entry));
    }
    lines.push_back(line("islands", { { "seed", board.backgroundIslands.seed }, { "placed", std::move(placed) } }));
}

void readCharacter(std::string_view name, BoardFile& file)
{
    file.board.character = authoredCharacterTypeFromName(name);
    if (file.board.character) return;
    std::string expected;
    for (const CharacterDefinition& hero : characterRoster) {
        expected += (expected.empty() ? "'@character " : ", '@character ") + std::string(hero.name) + "'";
    }
    fail("expected ", expected);
}

void writeCharacter(const Board& board, Lines& lines)
{
    if (board.character) lines.push_back("@character " + std::string(characterTypeName(*board.character)));
}

void readWater(std::string_view text, BoardFile& file)
{
    uint32_t layer = 0;
    const auto read = std::from_chars(text.data(), text.data() + text.size(), layer);
    if (read.ec != std::errc {} || read.ptr != text.data() + text.size()) fail("expected '@water N'");
    file.board.waterLayer = layer;
}

void writeWater(const Board& board, Lines& lines)
{
    if (board.waterLayer) lines.push_back("@water " + std::to_string(*board.waterLayer));
}

void readLectern(const Json& record, BoardFile& file)
{
    file.board.lecterns.push_back({ .cell = cell(record), .text = text(record, "text") });
    // The direction was part of the record before it was part of the tile.
    if (has(record, "direction")) {
        file.oldLecterns.push_back({ .cell = file.board.lecterns.back().cell,
            .tile = rotateTileType(TileType::LecternNorth, turnsFromNorth(record, "direction")),
            .kind = "lectern" });
    }
}

void writeLecterns(const Board& board, Lines& lines)
{
    for (const Puzzle::Lectern& lectern : board.lecterns) {
        lines.push_back(line("lectern", { { "cell", json(lectern.cell) }, { "text", lectern.text } }));
    }
}

void readSelector(const Json& record, BoardFile& file)
{
    Puzzle::PuzzleSelector selector { .id = wholeField<uint32_t>(record, "id"), .cell = cell(record) };
    const Json& target = field(record, "target");
    if (has(target, "puzzle")) {
        selector.target = PuzzleId { count(target.at("puzzle"), "puzzle") };
    } else if (!target.is_null()) {
        selector.target = legacyPuzzleId(
            count(field(target, "level"), "level"), count(field(target, "screen"), "screen"));
        file.hasOldSelectorTargets = true;
    }
    if (has(record, "draft")) selector.draftName = text(record, "draft");
    if (has(record, "draftId")) selector.draftId = text(record, "draftId");
    if (has(record, "prerequisites")) {
        for (const Json& prerequisite : list(record, "prerequisites")) {
            selector.prerequisites.push_back({ .screen = wholeField<uint32_t>(prerequisite, "screen"),
                .id = wholeField<uint32_t>(prerequisite, "id") });
        }
    }
    file.board.selectors.push_back(std::move(selector));
}

void writeSelectors(const Board& board, Lines& lines)
{
    for (const Puzzle::PuzzleSelector& selector : board.selectors) {
        Json record { { "id", selector.id }, { "cell", json(selector.cell) }, { "target", nullptr } };
        if (selector.target) record["target"] = { { "puzzle", selector.target->value } };
        if (selector.draftName) record["draft"] = *selector.draftName;
        if (selector.draftId) record["draftId"] = *selector.draftId;
        for (const Puzzle::SelectorRef& prerequisite : selector.prerequisites) {
            record["prerequisites"].push_back({ { "screen", prerequisite.screen }, { "id", prerequisite.id } });
        }
        lines.push_back(line("selector", record));
    }
}

// Of the devices that signal sources drive.
Json deviceJson(const auto& device)
{
    return { { "cell", json(device.cell) }, { "plates", json(device.pressurePlates) },
        { "color", json(device.color) } };
}

void readGate(const Json& record, BoardFile& file)
{
    file.board.gates.push_back({
        .cell = cell(record),
        .pressurePlates = plates(record),
        .color = color(record),
        .startOpen = flag(record, "startOpen"),
        .enemyGate = flag(record, "enemyGate"),
        .lifts = flag(record, "lifts"),
    });
    const Puzzle::Gate& gate = file.board.gates.back();
    if (gate.enemyGate) file.pieces.push_back({ gate.cell, TileType::EnemyGate, "enemy gate" });
    if (has(record, "enemyArea")) {
        const auto corners = record.at("enemyArea").get<std::vector<int>>();
        if (corners.size() != 4 || corners[0] > corners[2] || corners[1] > corners[3]) {
            fail("'enemyArea' has to be [left, top, right, bottom]");
        }
        file.board.gates.back().enemyArea = Puzzle::Gate::Area {
            { corners[0], corners[1] }, { corners[2], corners[3] } };
    }
}

void writeGates(const Board& board, Lines& lines)
{
    for (const Puzzle::Gate& gate : board.gates) {
        Json record = deviceJson(gate);
        if (gate.startOpen) record["startOpen"] = true;
        if (gate.enemyGate) record["enemyGate"] = true;
        if (gate.lifts) record["lifts"] = true;
        if (const auto& area = gate.enemyArea) {
            record["enemyArea"] = { area->from.x, area->from.y, area->to.x, area->to.y };
        }
        lines.push_back(line("gate", record));
    }
}

void readRotator(const Json& record, BoardFile& file)
{
    file.board.rotators.push_back({ cell(record), plates(record), color(record) });
}

void writeRotators(const Board& board, Lines& lines)
{
    for (const Puzzle::Rotator& rotator : board.rotators) lines.push_back(line("rotator", deviceJson(rotator)));
}

void readLockPlate(const Json& record, BoardFile& file)
{
    file.board.lockPlates.push_back(
        { cell(record), plates(record), color(record), flag(record, "startEnabled") });
}

void writeLockPlates(const Board& board, Lines& lines)
{
    for (const Puzzle::LockPlate& lockPlate : board.lockPlates) {
        Json record = deviceJson(lockPlate);
        if (lockPlate.startEnabled) record["startEnabled"] = true;
        lines.push_back(line("lockplate", record));
    }
}

void readElevator(const Json& record, BoardFile& file)
{
    // Old files have a list of plates, also for an elevator without any, and
    // only those may leave the stops out.
    const bool old = has(record, "plates");
    if (old) (void)list(record, "plates");
    Puzzle::Elevator elevator { .cell = cell(record) };
    if (has(record, "color")) elevator.color = color(record);
    if (!old || has(record, "levels")) {
        for (const Json& stop : list(record, "levels")) elevator.levels.push_back(whole<int>(stop, "levels"));
    }
    (old ? file.oldElevators : file.board.elevators).push_back(std::move(elevator));
}

void writeElevators(const Board& board, Lines& lines)
{
    for (const Puzzle::Elevator& elevator : board.elevators) {
        lines.push_back(line("elevator", { { "cell", json(elevator.cell) }, { "color", json(elevator.color) },
            { "levels", elevator.levels } }));
    }
}

void readMinecart(const Json& record, BoardFile& file)
{
    file.board.minecarts.push_back({ cell(record), plates(record), color(record),
        static_cast<uint8_t>(turnsFromNorth(record, "direction")) });
}

void writeMinecarts(const Board& board, Lines& lines)
{
    for (const Puzzle::Minecart& minecart : board.minecarts) {
        Json record = deviceJson(minecart);
        record["direction"] = minecart.initialDirection;
        lines.push_back(line("minecart", record));
    }
}

void readPortal(const Json& record, BoardFile& file)
{
    file.board.portals.push_back({
        .cell = cell(record),
        .color = color(record),
        .overworldPair = has(record, "overworldPair") ? wholeField<uint32_t>(record, "overworldPair") : 0,
    });
}

void writePortals(const Board& board, Lines& lines)
{
    for (const Puzzle::Portal& portal : board.portals) {
        Json record { { "cell", json(portal.cell) }, { "color", json(portal.color) } };
        if (portal.overworldPair != 0) record["overworldPair"] = portal.overworldPair;
        lines.push_back(line("portal", record));
    }
}

void readObjectLink(const Json& record, BoardFile& file)
{
    file.board.objectLinks.push_back({ .cell = cell(record), .color = color(record) });
}

void writeObjectLinks(const Board& board, Lines& lines)
{
    for (const Puzzle::ObjectLink& link : board.objectLinks) {
        lines.push_back(line("objectlink", { { "cell", json(link.cell) }, { "color", json(link.color) } }));
    }
}

void readPlate(const Json& record, BoardFile& file)
{
    file.board.plates.push_back({ .cell = cell(record), .tile = named(record, "tile", tileTypeFromName) });
}

void writePlates(const Board& board, Lines& lines)
{
    for (const Puzzle::Plate& plate : board.plates) {
        if (tileTypeIsPowerup(plate.tile)) {
            lines.push_back(pieceRecord(plate.tile, plate.cell, {}).line);
            continue;
        }
        // Its first name, so that old boards keep their content and with it
        // the fingerprints of their maps.
        const auto name = plate.tile == TileType::ButtonNorth ? "Button" : tileTypeName(plate.tile);
        lines.push_back(line("plate", { { "cell", json(plate.cell) }, { "tile", name } }));
    }
}

void readFence(const Json& record, BoardFile& file)
{
    file.board.fences.push_back({ .cell = cell(record),
        .tile = rotateTileType(TileType::FenceNorth, named(record, "edge", directionFromName)) });
}

void writeFences(const Board& board, Lines& lines)
{
    for (const Puzzle::Fence& fence : board.fences) {
        if (fence.tile == TileType::GrateFloor) {
            lines.push_back(line("grate", { { "cell", json(fence.cell) } }));
            continue;
        }
        lines.push_back(line("fence",
            { { "cell", json(fence.cell) }, { "edge", directionNames[fenceTiles.indexOf(fence.tile)] } }));
    }
}

void readLinkColor(const Json& record, BoardFile& file)
{
    file.board.linkColors.push_back({ .cell = cell(record), .color = color(record) });
}

void writeLinkColors(const Board& board, Lines& lines)
{
    for (const Puzzle::LinkColor& link : board.linkColors) {
        lines.push_back(line("linkcolor", { { "cell", json(link.cell) }, { "color", json(link.color) } }));
    }
}

std::optional<Puzzle::LinkGroupKind> linkGroupKindFromName(std::string_view name)
{
    if (name == "device") return Puzzle::LinkGroupKind::Device;
    return name == "object" ? std::optional(Puzzle::LinkGroupKind::Object) : std::nullopt;
}

void readLinkName(const Json& record, BoardFile& file)
{
    file.board.linkGroupNames.push_back({
        .kind = has(record, "kind") ? named(record, "kind", linkGroupKindFromName)
                                    : Puzzle::LinkGroupKind::Device,
        .color = color(record),
        .name = text(record, "name"),
    });
}

void writeLinkNames(const Board& board, Lines& lines)
{
    for (const Puzzle::LinkGroupName& group : board.linkGroupNames) {
        Json record { { "color", json(group.color) }, { "name", group.name } };
        if (group.kind == Puzzle::LinkGroupKind::Object) record["kind"] = "object";
        lines.push_back(line("linkname", record));
    }
}

void readDecoration(const Json& record, BoardFile& file)
{
    Puzzle::Decoration decoration {
        .model = text(record, "model"),
        .position = vector(record, "position"),
        .rotationDegrees = vector(record, "rotation"),
        .scale = vector(record, "scale"),
    };
    if (has(record, "light") && !record.at("light").is_null()) {
        const Json& light = record.at("light");
        (void)field(light, "castsShadows");
        decoration.pointLight = {
            .offset = vector(light, "offset"),
            .color = color(light),
            .intensity = number(light, "intensity"),
            .range = number(light, "range"),
            .castsShadows = flag(light, "castsShadows"),
            .shadowBias = number(light, "shadowBias"),
            .shadowOpacity = number(light, "shadowOpacity"),
        };
    }
    file.board.decorations.push_back(std::move(decoration));
}

void writeDecorations(const Board& board, Lines& lines)
{
    for (const Puzzle::Decoration& decoration : board.decorations) {
        Json record { { "model", decoration.model }, { "position", json(decoration.position) },
            { "rotation", json(decoration.rotationDegrees) }, { "scale", json(decoration.scale) } };
        if (const auto& light = decoration.pointLight) {
            record["light"] = { { "offset", json(light->offset) }, { "color", json(light->color) },
                { "intensity", light->intensity }, { "range", light->range },
                { "castsShadows", light->castsShadows }, { "shadowBias", light->shadowBias },
                { "shadowOpacity", light->shadowOpacity } };
        }
        lines.push_back(line("decoration", record));
    }
}

// Pieces. Beams and mirrors take their direction from the symbol in their cell.

void readPowerup(const Json& record, BoardFile& file)
{
    const auto find = [](std::string_view name) { return findIn(powerupDefinitions, name, &PowerupDefinition::name); };
    file.pieces.push_back({ cell(record), named(record, "type", find).tile, "powerup" });
}

void readCrumblingFloor(const Json& record, BoardFile& file)
{
    file.pieces.push_back({ cell(record), TileType::CrumblingFloor, "crumbling floor" });
}

void readGem(const Json& record, BoardFile& file)
{
    file.pieces.push_back({ cell(record), TileType::Gem, "gem" });
}

void readGemReceiver(const Json& record, BoardFile& file)
{
    file.pieces.push_back({ cell(record), TileType::GemReceiver, "gem receiver" });
}

void readCrystal(const Json& record, BoardFile& file)
{
    file.pieces.push_back(
        { cell(record), flag(record, "skipping") ? TileType::SkippingCrystal : TileType::Crystal, "crystal" });
}

void readTree(const Json& record, BoardFile& file)
{
    file.pieces.push_back({ cell(record), TileType::Tree, "tree" });
}

void readBeam(const Json& record, BoardFile& file)
{
    const BeamColor color = named(record, "color", beamColorFromName);
    const std::string facing = record.value("facing", std::string());
    const bool crystal = record.value("crystal", false);
    if (!facing.empty() && facing != "up" && facing != "down")
        fail("A beam emitter's \"facing\" can only be \"up\" or \"down\"");
    file.pieces.push_back(
        { cell(record), facing.empty() ? beamEmitterTile(color, 0, crystal) : beamEmitterVerticalTile(color, facing == "up" ? 1 : -1, crystal),
            "beam emitter" });
}

void readPiston(const Json& record, BoardFile& file)
{
    file.board.pistons.push_back({ cell(record), plates(record), color(record) });
    const TileType tile = text(record, "direction") == "up"
        ? TileType::PistonUp
        : rotateTileType(TileType::PistonNorth, named(record, "direction", directionFromName));
    file.pieces.push_back({ file.board.pistons.back().cell, tile, "piston" });
}

void readGrateFloor(const Json& record, BoardFile& file)
{
    file.pieces.push_back({ cell(record), TileType::GrateFloor, "grate floor" });
}

void readMirror(const Json& record, BoardFile& file)
{
    const std::string kind = text(record, "kind");
    TileType tile = TileType::PlainMirrorNorthWest;
    if (has(record, "facing")) {
        const std::string facing = text(record, "facing");
        if (facing != "up" && facing != "down") fail("'facing' must be 'up' or 'down'");
        if (kind != "plain" && kind != "magic") fail("'kind' must be 'plain' or 'magic'");
        tile = facing == "up" ? TileType::PlainMirrorUpNorth : TileType::PlainMirrorDownNorth;
        if (kind == "magic") tile = magicMirrorTileFor(tile);
    } else if (kind == "crystal") {
        tile = TileType::CrystalMagicMirrorNorthWest;
    } else if (kind != "plain") {
        fail("'kind' must be 'plain' or 'crystal'");
    }
    file.pieces.push_back({ cell(record), tile, "mirror" });
}

template <void (*read)(const Json&, BoardFile&)>
void fromJson(std::string_view text, BoardFile& file)
{
    read(Json::parse(text), file);
}

constexpr std::array recordTable {
    RecordType { "groundsplat", "ground", fromJson<readGroundSplat>, writeGroundSplats },
    RecordType { "groundpaint", "ground", fromJson<readGroundPaint>, writeGroundPaint },
    RecordType { "tilerotation", "tile rotation", fromJson<readTileRotation>, writeTileRotations },
    RecordType { "camera", "camera", fromJson<readCamera>, writeCamera, RecordRule::Once },
    RecordType { "zoom", "zoom", fromJson<readZoom>, writeZoom, RecordRule::Once },
    RecordType { "lighting", "lighting", fromJson<readLighting>, writeLighting, RecordRule::Once },
    RecordType { "waterlook", "water look", fromJson<readWaterLook>, writeWaterLook, RecordRule::Once },
    RecordType { "weather", "weather", fromJson<readWeather>, writeWeather, RecordRule::Once },
    RecordType { "level", "level", fromJson<readLevel>, writeLevel, RecordRule::Once },
    RecordType { "islands", "background island", fromJson<readIslands>, writeIslands, RecordRule::Once },
    RecordType { "character", "character", readCharacter, writeCharacter, RecordRule::Once },
    RecordType { "water", "water layer", readWater, writeWater, RecordRule::Once },
    RecordType { "lectern", "lectern", fromJson<readLectern>, writeLecterns },
    RecordType { "selector", "selector", fromJson<readSelector>, writeSelectors },
    RecordType { "gate", "gate", fromJson<readGate>, writeGates },
    RecordType { "rotator", "rotator", fromJson<readRotator>, writeRotators },
    RecordType { "lockplate", "lock plate", fromJson<readLockPlate>, writeLockPlates },
    RecordType { "elevator", "elevator", fromJson<readElevator>, writeElevators },
    RecordType { "minecart", "minecart", fromJson<readMinecart>, writeMinecarts },
    RecordType { "portal", "portal", fromJson<readPortal>, writePortals },
    RecordType { "objectlink", "object link", fromJson<readObjectLink>, writeObjectLinks },
    RecordType { "plate", "plate", fromJson<readPlate>, writePlates },
    RecordType { "fence", "fence", fromJson<readFence>, writeFences },
    RecordType { "linkcolor", "link color", fromJson<readLinkColor>, writeLinkColors },
    RecordType { "linkname", "link group name", fromJson<readLinkName>, writeLinkNames },
    RecordType { "decoration", "decoration", fromJson<readDecoration>, writeDecorations },
    // Pieces.
    RecordType { "powerup", "powerup", fromJson<readPowerup>, nullptr, RecordRule::Anywhere },
    RecordType { "crumble", "crumbling floor", fromJson<readCrumblingFloor> },
    RecordType { "grate", "grate floor", fromJson<readGrateFloor> },
    RecordType { "gem", "gem", fromJson<readGem>, nullptr, RecordRule::Anywhere },
    RecordType { "gemreceiver", "gem receiver", fromJson<readGemReceiver>, nullptr, RecordRule::Anywhere },
    RecordType { "crystal", "crystal", fromJson<readCrystal>, nullptr, RecordRule::Anywhere },
    RecordType { "tree", "tree", fromJson<readTree>, nullptr, RecordRule::Anywhere },
    RecordType { "beam", "beam emitter", fromJson<readBeam>, nullptr, RecordRule::Anywhere },
    RecordType { "piston", "piston", fromJson<readPiston> },
    RecordType { "mirror", "mirror", fromJson<readMirror>, nullptr, RecordRule::Anywhere },
};

bool printable(TileType tile)
{
    const char symbol = tileTypeToChar(tile);
    return symbol >= ' ' && symbol <= '~';
}

} // namespace

std::span<const RecordType> recordTypes()
{
    return recordTable;
}

const CharacterDefinition* recordedHero(std::string_view name)
{
    const auto* hero = findIn(characterRoster, name, &CharacterDefinition::name);
    return hero && !(printable(hero->startTile) && printable(hero->wardrobeTile)) ? hero : nullptr;
}

void readHero(const CharacterDefinition& hero, std::string_view text, BoardFile& file)
{
    const Json record = Json::parse(text);
    file.pieces.push_back(
        { cell(record), flag(record, "wardrobe") ? hero.wardrobeTile : hero.startTile, hero.name });
}

char printedSymbol(TileType tile)
{
    if (tileTypeIsPiston(tile) || tileTypeIsPowerup(tile)) return placeholderSymbol;
    TileType shown = tile;
    if (tileTypeIsBeamEmitter(tile)) {
        shown = rotateTileType(TileType::TurretNorth, static_cast<int>(tileTypeQuarterTurns(tile).value_or(0)));
    } else if (tileTypeIsVerticalMirror(tile)) {
        // Of the four symbols, the one as many turns from the first.
        shown = rotateTileType(TileType::MagicMirrorNorthWest, static_cast<int>(*tileTypeQuarterTurns(tile)));
    } else if (tileTypeIsPlainMirror(tile) || crystalMagicMirrorTiles.contains(tile)) {
        // A mirror without a record is the magic one that it always was.
        shown = magicMirrorTileFor(tile);
    } else if (tile == TileType::Crystal || tile == TileType::Gem || tile == TileType::Tree) {
        shown = TileType::Rock;
    } else if (tile == TileType::SkippingCrystal) {
        shown = TileType::RoundRock;
    } else if (tile == TileType::GemReceiver) {
        shown = TileType::PressurePlate;
    } else if (tile == TileType::CrumblingFloor || tile == TileType::GrateFloor) {
        shown = TileType::Ground;
    } else if (tile == TileType::EnemyGate) {
        shown = TileType::Gate;
    } else if (!printable(tile) && tileTypeIsPlayerStart(tile)) {
        shown = TileType::Player;
    } else if (!printable(tile) && tileTypeIsWardrobe(tile)) {
        shown = TileType::WardrobeLorekeeper;
    }
    return tileTypeToChar(shown);
}

PieceRecord pieceRecord(TileType tile, GridPosition3 cell, const std::vector<Puzzle::Piston>& pistons)
{
    Json record { { "cell", json(cell) } };
    if (tileTypeIsPlayerStart(tile) || tileTypeIsWardrobe(tile)) {
        record["wardrobe"] = tileTypeIsWardrobe(tile);
        const auto hero = wardrobeCharacterForTile(tile).value_or(characterForStartTile(tile));
        return { 0, line(characterTypeName(hero), record) };
    }
    if (const auto* powerup = powerupDefinition(tile)) {
        record["type"] = powerup->name;
        return { 1, line("powerup", record) };
    }
    if (tile == TileType::CrumblingFloor) return { 2, line("crumble", record) };
    if (tile == TileType::GrateFloor) return { 2, line("grate", record) };
    if (tile == TileType::Gem) return { 3, line("gem", record) };
    if (tile == TileType::GemReceiver) return { 3, line("gemreceiver", record) };
    if (tile == TileType::Crystal || tile == TileType::SkippingCrystal) {
        record["skipping"] = tile == TileType::SkippingCrystal;
        return { 4, line("crystal", record) };
    }
    if (tile == TileType::Tree) return { 4, line("tree", record) };
    if (const auto beam = beamColorForTile(tile)) {
        record["color"] = beamColorName(*beam);
        if (const int vertical = beamEmitterVertical(tile)) record["facing"] = vertical > 0 ? "up" : "down";
        if (tileTypeIsCrystalBeamEmitter(tile)) record["crystal"] = true;
        return { 5, line("beam", record) };
    }
    if (tileTypeIsPiston(tile)) {
        const auto* piston = findIn(pistons, cell, &Puzzle::Piston::cell);
        if (!piston) fail("Every Piston tile requires an '@piston' metadata record");
        record = deviceJson(*piston);
        record["direction"] = tile == TileType::PistonUp ? "up" : directionNames[*tileTypeQuarterTurns(tile)];
        return { 6, line("piston", record) };
    }
    const bool crystalMirror = crystalMagicMirrorTiles.contains(tile);
    if (tileTypeIsPlainMirror(tile) || tileTypeIsVerticalMirror(tile) || crystalMirror) {
        record["kind"] = crystalMirror ? "crystal" : tileTypeIsPlainMirror(tile) ? "plain" : "magic";
        if (tileTypeIsVerticalMirror(tile)) record["facing"] = mirrorVerticalFace(tile) > 0 ? "up" : "down";
        return { 7, line("mirror", record) };
    }
    return {};
}

} // namespace sokoban::puzzleRecords
