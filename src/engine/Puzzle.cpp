#include "engine/Puzzle.hpp"
#include "engine/ElevatorRoute.hpp"
#include "engine/TileTypes.hpp"

#include "engine/LightingMoodJson.hpp"
#include "engine/PathText.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace sokoban {
namespace {

constexpr std::string_view layerPrefix = "@layer ";
constexpr std::string_view waterPrefix = "@water ";
constexpr std::string_view cameraPrefix = "@camera ";
constexpr std::string_view zoomPrefix = "@zoom ";
constexpr std::string_view lightingPrefix = "@lighting ";
constexpr std::string_view waterLookPrefix = "@waterlook ";
constexpr std::string_view levelPrefix = "@level ";
constexpr std::string_view islandsPrefix = "@islands ";
constexpr std::string_view characterPrefix = "@character ";
constexpr std::string_view decorationPrefix = "@decoration ";
constexpr std::string_view lecternPrefix = "@lectern ";
constexpr std::string_view selectorPrefix = "@selector ";
constexpr std::string_view gatePrefix = "@gate ";
constexpr std::string_view rotatorPrefix = "@rotator ";
constexpr std::string_view pistonPrefix = "@piston ";
constexpr std::string_view lockPlatePrefix = "@lockplate ";
constexpr std::string_view elevatorPrefix = "@elevator ";
constexpr std::string_view minecartPrefix = "@minecart ";
constexpr std::string_view portalPrefix = "@portal ";
constexpr std::string_view objectLinkPrefix = "@objectlink ";
constexpr std::string_view linkColorPrefix = "@linkcolor ";
constexpr std::string_view linkGroupNamePrefix = "@linkname ";
constexpr std::string_view platePrefix = "@plate ";
constexpr std::string_view fencePrefix = "@fence ";
constexpr std::string_view crumblePrefix = "@crumble ";
constexpr std::string_view powerupPrefix = "@powerup ";
constexpr std::string_view groundSplatPrefix = "@groundsplat ";
constexpr std::string_view groundPaintPrefix = "@groundpaint ";
constexpr std::string_view tileRotationPrefix = "@tilerotation ";

using Json = nlohmann::json;

// Stands in a board's rows for a piston or an uncovered powerup, whose record
// says what is really there. It was once a tile of its own, the decorative
// block (see replaceDecorativeBlocks).
constexpr char placeholderToken = 'D';

// Reads everything but the board's named pieces, which are taken out of the
// lines and put back by the parseWith... functions below.
Puzzle::Definition parseBoard(
    const std::vector<std::string>& lines,
    std::string_view sourceName);

void validateCameraAngles(
    const CameraAngles& angles, std::string_view sourceName)
{
    if (!angles.valid()) {
        throw std::runtime_error(
            "Camera angles must be finite, with pitch in [0, 89] and yaw in "
            "[-180, 180]: " + std::string(sourceName));
    }
}

CameraAngles parseCameraAngles(
    std::string_view payload, std::string_view sourceName)
{
    try {
        const Json object = Json::parse(payload);
        if (!object.is_object() || !object.contains("pitch") ||
            !object.at("pitch").is_number() || !object.contains("yaw") ||
            !object.at("yaw").is_number()) {
            throw std::runtime_error(
                "Camera metadata requires numeric 'pitch' and 'yaw': " +
                std::string(sourceName));
        }
        const CameraAngles angles {
            .pitchDegrees = object.at("pitch").get<float>(),
            .yawDegrees = object.at("yaw").get<float>(),
        };
        validateCameraAngles(angles, sourceName);
        return angles;
    } catch (const Json::exception& error) {
        throw std::runtime_error(
            "Invalid camera JSON in " + std::string(sourceName) +
            ": " + error.what());
    }
}

void validateZoom(const BoardZoom& zoom, std::string_view sourceName)
{
    if (!zoom.valid()) {
        throw std::runtime_error(
            "Board zoom requires a box of at least one tile and a scale in [0.1, 10]: " +
            std::string(sourceName));
    }
}

BoardZoom parseZoom(std::string_view payload, std::string_view sourceName)
{
    try {
        const Json object = Json::parse(payload);
        const Json& cell = object.at("cell");
        const Json& size = object.at("size");
        // JSON whole numbers may be wider than the fields they are read into.
        const auto whole = [](const Json& value) {
            return value.is_number_integer() && value.get<double>() >= -65536.0 &&
                value.get<double>() <= 65536.0;
        };
        if (!cell.is_array() || cell.size() != 3 || !std::ranges::all_of(cell, whole) ||
            !size.is_array() || size.size() != 3 || !std::ranges::all_of(size, whole) ||
            (object.contains("scale") && !object.at("scale").is_number())) {
            throw std::runtime_error(
                "Board zoom requires a 'cell' and a 'size' of three whole numbers: " +
                std::string(sourceName));
        }
        // A negative size becomes a huge one, which is no more valid.
        const BoardZoom zoom {
            .cell = { cell[0].get<int>(), cell[1].get<int>(), cell[2].get<int>() },
            .width = static_cast<uint32_t>(size[0].get<int>()),
            .height = static_cast<uint32_t>(size[1].get<int>()),
            .depth = static_cast<uint32_t>(size[2].get<int>()),
            .scale = object.value("scale", 1.0f),
        };
        validateZoom(zoom, sourceName);
        return zoom;
    } catch (const Json::exception& error) {
        throw std::runtime_error("Invalid zoom JSON in " + std::string(sourceName) +
            ": " + error.what());
    }
}

struct LevelRecord {
    LevelType type = LevelType::Floating;
    IslandBiome islands = IslandBiome::Woodland;
};

LevelRecord parseLevelRecord(std::string_view payload, std::string_view sourceName)
{
    try {
        const Json object = Json::parse(payload);
        const auto type = object.is_object() && object.contains("type") && object.at("type").is_string()
            ? levelTypeFromName(object.at("type").get<std::string>())
            : std::nullopt;
        if (!type) {
            throw std::runtime_error(
                "Level metadata requires 'type' to be 'floating' or 'grounded': " +
                std::string(sourceName));
        }
        LevelRecord record { .type = *type };
        if (object.contains("islands")) {
            const auto biome = object.at("islands").is_string()
                ? islandBiomeFromName(object.at("islands").get<std::string>())
                : std::nullopt;
            if (!biome) {
                throw std::runtime_error(
                    "Level metadata names no island biome in 'islands': " +
                    std::string(sourceName));
            }
            record.islands = *biome;
        }
        return record;
    } catch (const Json::exception& error) {
        throw std::runtime_error(
            "Invalid level JSON in " + std::string(sourceName) + ": " + error.what());
    }
}

// What a baked island may be. The renderer leaves out a kind it has no model
// for, so this only keeps nonsense out of a level.
void validateBackgroundIslands(
    const BakedBackgroundIslands& baked, std::string_view sourceName)
{
    if (!baked.islands) return;
    const auto fail = [&](std::string_view reason) {
        throw std::runtime_error(
            "Invalid background islands (" + std::string(reason) + "): " + std::string(sourceName));
    };
    if (baked.islands->size() > backgroundIslandBakeCapacity) fail("too many");
    for (const BackgroundIsland& island : *baked.islands) {
        const Vec3 at = island.position;
        if (!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z) ||
            std::abs(at.x) > 100000.0f || std::abs(at.y) > 100000.0f) fail("position");
        if (!(at.z < 0.0f) || at.z < -1000.0f) fail("an island must lie below the board");
        if (!std::isfinite(island.yawDegrees) || std::abs(island.yawDegrees) > 360.0f) fail("turn");
        if (!(island.scale >= 0.25f && island.scale <= 4.0f)) fail("scale");
        if (island.kind > 15) fail("kind");
    }
}

BakedBackgroundIslands parseBackgroundIslands(
    std::string_view payload, std::string_view sourceName)
{
    const auto fail = [&](std::string_view reason) {
        throw std::runtime_error(
            "Invalid background islands (" + std::string(reason) + "): " + std::string(sourceName));
    };
    // A whole number that fits `limit`; JSON has no narrower kind.
    const auto whole = [&](const Json& value, uint64_t limit, std::string_view name) {
        if (!value.is_number_unsigned() || value.get<uint64_t>() > limit) fail(name);
        return value.get<uint64_t>();
    };
    try {
        const Json object = Json::parse(payload);
        if (!object.is_object() || !object.contains("seed") || !object.contains("placed") ||
            !object.at("placed").is_array()) {
            fail("expected a 'seed' and a 'placed' list");
        }
        BakedBackgroundIslands baked;
        baked.seed = static_cast<uint32_t>(
            whole(object.at("seed"), std::numeric_limits<uint32_t>::max(), "seed"));
        baked.islands.emplace();
        for (const Json& entry : object.at("placed")) {
            if (!entry.is_object()) fail("an island must be an object");
            const Json& at = entry.at("at");
            if (!at.is_array() || at.size() != 3) fail("'at' must be [x, y, z]");
            baked.islands->push_back({
                .position = { at[0].get<float>(), at[1].get<float>(), at[2].get<float>() },
                .yawDegrees = entry.at("turn").get<float>(),
                .scale = entry.at("scale").get<float>(),
                .kind = static_cast<uint8_t>(whole(entry.at("kind"), 255, "kind")),
                .farCopy = entry.value("far", false),
                .key = static_cast<uint32_t>(
                    whole(entry.at("key"), std::numeric_limits<uint32_t>::max(), "key")),
            });
        }
        validateBackgroundIslands(baked, sourceName);
        return baked;
    } catch (const Json::exception& error) {
        throw std::runtime_error(
            "Invalid background island JSON in " + std::string(sourceName) + ": " + error.what());
    }
}

constexpr std::string_view lightingMoodId(LightingMood mood)
{
    switch (mood) {
    case LightingMood::Daylight: return "daylight";
    case LightingMood::GoldenHour: return "golden-hour";
    case LightingMood::Overcast: return "overcast";
    case LightingMood::Moonlight: return "moonlight";
    }
    return {};
}

void validateLighting(const BoardLighting& lighting, std::string_view sourceName)
{
    if (!lighting.valid()) {
        throw std::runtime_error(
            "Board lighting requires a valid mood, azimuth in [-180, 180] and "
            "tilt in [-90, 90]: " + std::string(sourceName));
    }
}

BoardLighting parseLighting(std::string_view payload, std::string_view sourceName)
{
    try {
        const Json object = Json::parse(payload);
        const auto moodId = object.at("mood").get<std::string>();
        const auto mood = std::ranges::find(lightingMoods, moodId, lightingMoodId);
        if (mood == lightingMoods.end()) {
            throw std::runtime_error("Unknown lighting mood '" + moodId + "': " +
                std::string(sourceName));
        }
        if (!object.at("azimuth").is_number() || !object.at("tilt").is_number()) {
            throw std::runtime_error("Board lighting angles must be numbers: " +
                std::string(sourceName));
        }
        BoardLighting lighting {
            .sunAzimuthDegrees = object.at("azimuth").get<float>(),
            .sunTiltDegrees = object.at("tilt").get<float>(),
            .mood = *mood,
        };
        if (const auto custom = object.find("customMood"); custom != object.end()) {
            lighting.customMood = custom->get<NamedLightingMood>();
        }
        validateLighting(lighting, sourceName);
        return lighting;
    } catch (const Json::exception& error) {
        throw std::runtime_error("Invalid lighting JSON in " + std::string(sourceName) +
            ": " + error.what());
    }
}

void validateWaterLook(const BoardWater& water, std::string_view sourceName)
{
    if (!water.valid()) {
        throw std::runtime_error(
            "Board water requires a color of three numbers in [0, 1] and a "
            "clarity in [0.05, 0.95], and a depth in [0, 1] if it has one: " + std::string(sourceName));
    }
}

BoardWater parseWaterLook(std::string_view payload, std::string_view sourceName)
{
    try {
        const Json object = Json::parse(payload);
        const Json& color = object.at("color");
        const Json& clarity = object.at("clarity");
        const auto depth = object.find("depth");
        if (!color.is_array() || color.size() != 3 || !clarity.is_number() ||
            (depth != object.end() && !depth->is_number()) ||
            !std::ranges::all_of(color, [](const Json& part) { return part.is_number(); })) {
            throw std::runtime_error(
                "Board water color, clarity and depth must be numbers: " + std::string(sourceName));
        }
        const BoardWater water {
            .color = { color[0].get<float>(), color[1].get<float>(), color[2].get<float>() },
            .clarity = clarity.get<float>(),
            .depth = depth == object.end() ? BoardWater::defaultDepth : depth->get<float>(),
        };
        validateWaterLook(water, sourceName);
        return water;
    } catch (const Json::exception& error) {
        throw std::runtime_error("Invalid water JSON in " + std::string(sourceName) +
            ": " + error.what());
    }
}

std::runtime_error unknownPuzzleCharacter(char value)
{
    return std::runtime_error(std::string("Unknown puzzle tile character: '") + value + "'");
}

std::optional<uint32_t> parseLayerHeader(std::string_view line)
{
    if (!line.starts_with(layerPrefix)) {
        return std::nullopt;
    }

    uint32_t layer = 0;
    const char* begin = line.data() + layerPrefix.size();
    const char* end = line.data() + line.size();
    const auto result = std::from_chars(begin, end, layer);
    if (result.ec != std::errc {} || result.ptr != end) {
        return std::nullopt;
    }
    return layer;
}

std::optional<uint32_t> parseWaterHeader(std::string_view line)
{
    if (!line.starts_with(waterPrefix)) {
        return std::nullopt;
    }

    uint32_t layer = 0;
    const char* begin = line.data() + waterPrefix.size();
    const char* end = line.data() + line.size();
    const auto result = std::from_chars(begin, end, layer);
    if (result.ec != std::errc {} || result.ptr != end) {
        return std::nullopt;
    }
    return layer;
}

Vec3 parseDecorationVec3(
    const Json& object,
    std::string_view field,
    std::string_view sourceName)
{
    const auto found = object.find(field);
    if (found == object.end() || !found->is_array() || found->size() != 3) {
        throw std::runtime_error(
            "Decoration '" + std::string(field) +
            "' must be an array of three numbers: " +
            std::string(sourceName));
    }

    Vec3 value;
    float* components[] { &value.x, &value.y, &value.z };
    for (size_t i = 0; i < 3; ++i) {
        if (!(*found)[i].is_number()) {
            throw std::runtime_error(
                "Decoration '" + std::string(field) +
                "' must contain only numbers: " +
                std::string(sourceName));
        }
        *components[i] = (*found)[i].get<float>();
        if (!std::isfinite(*components[i])) {
            throw std::runtime_error(
                "Decoration '" + std::string(field) +
                "' must contain finite numbers: " +
                std::string(sourceName));
        }
    }
    return value;
}

void validateDecoration(
    const Puzzle::Decoration& decoration,
    std::string_view sourceName)
{
    if (decoration.model.empty()) {
        throw std::runtime_error(
            "Decoration model must not be empty: " +
            std::string(sourceName));
    }
    const auto finite = [](Vec3 value) {
        return std::isfinite(value.x) &&
            std::isfinite(value.y) &&
            std::isfinite(value.z);
    };
    if (!finite(decoration.position) ||
        !finite(decoration.rotationDegrees) ||
        !finite(decoration.scale)) {
        throw std::runtime_error(
            "Decoration transforms must contain finite numbers: " +
            std::string(sourceName));
    }
    if (decoration.scale.x <= 0.0f ||
        decoration.scale.y <= 0.0f ||
        decoration.scale.z <= 0.0f) {
        throw std::runtime_error(
            "Decoration scale components must be greater than zero: " +
            std::string(sourceName));
    }
    if (decoration.pointLight) {
        const Puzzle::Decoration::PointLight& light = *decoration.pointLight;
        if (!finite(light.offset) || !finite(light.color) ||
            !std::isfinite(light.intensity) || !std::isfinite(light.range) ||
            !std::isfinite(light.shadowBias) ||
            !std::isfinite(light.shadowOpacity)) {
            throw std::runtime_error(
                "Decoration point-light settings must contain finite values: " +
                std::string(sourceName));
        }
        if (light.color.x < 0.0f || light.color.y < 0.0f ||
            light.color.z < 0.0f || light.intensity < 0.0f ||
            light.range <= 0.0f || light.shadowBias < 0.0f ||
            light.shadowOpacity < 0.0f || light.shadowOpacity > 1.0f) {
            throw std::runtime_error(
                "Decoration point-light color, intensity, range, and shadow settings are out of range: " +
                std::string(sourceName));
        }
    }
}

Puzzle::Decoration parseDecoration(
    std::string_view payload,
    std::string_view sourceName)
{
    try {
        const Json object = Json::parse(payload);
        if (!object.is_object()) {
            throw std::runtime_error("decoration payload is not an object");
        }
        const auto model = object.find("model");
        if (model == object.end() || !model->is_string()) {
            throw std::runtime_error("decoration 'model' must be a string");
        }
        Puzzle::Decoration decoration {
            .model = model->get<std::string>(),
            .position = parseDecorationVec3(
                object, "position", sourceName),
            .rotationDegrees = parseDecorationVec3(
                object, "rotation", sourceName),
            .scale = parseDecorationVec3(
                object, "scale", sourceName),
        };
        if (const auto light = object.find("light");
            light != object.end() && !light->is_null()) {
            if (!light->is_object()) {
                throw std::runtime_error(
                    "decoration 'light' must be an object or null");
            }
            const auto number = [&](std::string_view field) {
                const auto value = light->find(field);
                if (value == light->end() || !value->is_number()) {
                    throw std::runtime_error(
                        "decoration light '" + std::string(field) +
                        "' must be a number");
                }
                return value->get<float>();
            };
            const auto castsShadows = light->find("castsShadows");
            if (castsShadows == light->end() || !castsShadows->is_boolean()) {
                throw std::runtime_error(
                    "decoration light 'castsShadows' must be a boolean");
            }
            decoration.pointLight = Puzzle::Decoration::PointLight {
                .offset = parseDecorationVec3(*light, "offset", sourceName),
                .color = parseDecorationVec3(*light, "color", sourceName),
                .intensity = number("intensity"),
                .range = number("range"),
                .castsShadows = castsShadows->get<bool>(),
                .shadowBias = number("shadowBias"),
                .shadowOpacity = number("shadowOpacity"),
            };
        }
        validateDecoration(decoration, sourceName);
        return decoration;
    } catch (const nlohmann::json::exception& error) {
        throw std::runtime_error(
            "Invalid decoration JSON in " + std::string(sourceName) +
            ": " + error.what());
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(
            "Invalid decoration in " + std::string(sourceName) +
            ": " + error.what());
    }
}

std::string serializeDecoration(const Puzzle::Decoration& decoration)
{
    validateDecoration(decoration, "serialized puzzle");
    Json object {
        { "model", decoration.model },
        { "position", {
              decoration.position.x,
              decoration.position.y,
              decoration.position.z,
          } },
        { "rotation", {
              decoration.rotationDegrees.x,
              decoration.rotationDegrees.y,
              decoration.rotationDegrees.z,
          } },
        { "scale", {
              decoration.scale.x,
              decoration.scale.y,
              decoration.scale.z,
        } },
    };
    if (decoration.pointLight) {
        const Puzzle::Decoration::PointLight& light = *decoration.pointLight;
        object["light"] = {
            { "offset", { light.offset.x, light.offset.y, light.offset.z } },
            { "color", { light.color.x, light.color.y, light.color.z } },
            { "intensity", light.intensity },
            { "range", light.range },
            { "castsShadows", light.castsShadows },
            { "shadowBias", light.shadowBias },
            { "shadowOpacity", light.shadowOpacity },
        };
    }
    return std::string(decorationPrefix) + object.dump();
}

template <typename Integer>
Integer parseSelectorInteger(
    const Json& object,
    std::string_view field,
    std::string_view sourceName)
{
    const auto found = object.find(field);
    if (found == object.end() || !found->is_number_integer()) {
        throw std::runtime_error(
            "Selector '" + std::string(field) +
            "' must be an integer: " + std::string(sourceName));
    }
    const auto value = found->is_number_unsigned()
        ? found->get<uint64_t>()
        : static_cast<uint64_t>(found->get<int64_t>());
    if ((found->is_number_unsigned() || found->get<int64_t>() >= 0) &&
        std::in_range<Integer>(value)) {
        return static_cast<Integer>(value);
    }
    throw std::runtime_error(
        "Selector '" + std::string(field) +
        "' is out of range: " + std::string(sourceName));
}

GridPosition3 parseSelectorCell(
    const Json& object,
    std::string_view sourceName)
{
    const auto found = object.find("cell");
    if (found == object.end() || !found->is_array() || found->size() != 3) {
        throw std::runtime_error(
            "Selector 'cell' must be an array of three integers: " +
            std::string(sourceName));
    }
    GridPosition3 cell;
    int* components[] { &cell.x, &cell.y, &cell.z };
    for (size_t i = 0; i < 3; ++i) {
        if (!(*found)[i].is_number_integer()) {
            throw std::runtime_error(
                "Selector 'cell' must contain only integers: " +
                std::string(sourceName));
        }
        *components[i] = (*found)[i].get<int>();
        if (*components[i] < 0) {
            throw std::runtime_error(
                "Selector cell coordinates must not be negative: " +
                std::string(sourceName));
        }
    }
    return cell;
}

void validateSelectorRecord(
    const Puzzle::PuzzleSelector& selector,
    std::string_view sourceName)
{
    if (selector.id == 0) {
        throw std::runtime_error(
            "Selector id must be greater than zero: " +
            std::string(sourceName));
    }
    if (selector.cell.x < 0 || selector.cell.y < 0 || selector.cell.z < 0) {
        throw std::runtime_error(
            "Selector cell coordinates must not be negative: " +
            std::string(sourceName));
    }
    if (selector.target &&
        selector.target->value < 0) {
        throw std::runtime_error(
            "Selector target coordinates must not be negative: " +
            std::string(sourceName));
    }
    if (((selector.draftName || selector.draftId) && selector.target) ||
        (selector.draftName && selector.draftName->empty()) || (selector.draftId && selector.draftId->empty())) {
        throw std::runtime_error(
            "A puzzle selector must have a single nonempty target: " + std::string(sourceName));
    }
    std::vector<std::pair<uint32_t, uint32_t>> refs;
    refs.reserve(selector.prerequisites.size());
    for (const Puzzle::SelectorRef ref : selector.prerequisites) {
        if (ref.screen == 0 || ref.id == 0) {
            throw std::runtime_error(
                "Selector prerequisite screen and id must be greater than zero: " +
                std::string(sourceName));
        }
        refs.emplace_back(ref.screen, ref.id);
    }
    std::ranges::sort(refs);
    if (std::ranges::adjacent_find(refs) != refs.end()) {
        throw std::runtime_error("Duplicate selector prerequisite: " + std::string(sourceName));
    }
}

Puzzle::PuzzleSelector parseSelector(
    std::string_view payload,
    std::string_view sourceName)
{
    try {
        const Json object = Json::parse(payload);
        if (!object.is_object()) {
            throw std::runtime_error("selector payload is not an object");
        }
        const auto target = object.find("target");
        if (target == object.end()) {
            throw std::runtime_error("selector 'target' is required");
        }
        std::optional<PuzzleId> location;
        if (!target->is_null()) {
            if (!target->is_object()) {
                throw std::runtime_error(
                    "selector 'target' must be an object or null");
            }
            if (target->contains("puzzle")) {
                location = PuzzleId { parseSelectorInteger<int>(*target, "puzzle", sourceName) };
            } else {
                location = legacyPuzzleId(parseSelectorInteger<int>(*target, "level", sourceName),
                    parseSelectorInteger<int>(*target, "screen", sourceName));
            }
        }
        Puzzle::PuzzleSelector selector {
            .id = parseSelectorInteger<uint32_t>(object, "id", sourceName),
            .cell = parseSelectorCell(object, sourceName),
            .target = location,
        };
        if (const auto draft = object.find("draft"); draft != object.end()) {
            selector.draftName = draft->get<std::string>();
        }
        if (const auto id = object.find("draftId"); id != object.end()) {
            selector.draftId = id->get<std::string>();
        }
        if (const auto links = object.find("prerequisites"); links != object.end()) {
            if (!links->is_array()) {
                throw std::runtime_error("selector 'prerequisites' must be an array");
            }
            for (const Json& link : *links) {
                selector.prerequisites.push_back({
                    .screen = parseSelectorInteger<uint32_t>(link, "screen", sourceName),
                    .id = parseSelectorInteger<uint32_t>(link, "id", sourceName),
                });
            }
        }
        validateSelectorRecord(selector, sourceName);
        return selector;
    } catch (const nlohmann::json::exception& error) {
        throw std::runtime_error(
            "Invalid selector JSON in " + std::string(sourceName) +
            ": " + error.what());
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(
            "Invalid selector in " + std::string(sourceName) +
            ": " + error.what());
    }
}

std::string serializeSelector(const Puzzle::PuzzleSelector& selector)
{
    validateSelectorRecord(selector, "serialized puzzle");
    Json target = nullptr;
    if (selector.target) {
        target = { { "puzzle", selector.target->value } };
    }
    Json object {
        { "id", selector.id },
        { "cell", {
              selector.cell.x,
              selector.cell.y,
              selector.cell.z,
          } },
        { "target", std::move(target) },
    };
    if (selector.draftName) object["draft"] = *selector.draftName;
    if (selector.draftId) object["draftId"] = *selector.draftId;
    if (!selector.prerequisites.empty()) {
        Json links = Json::array();
        for (const Puzzle::SelectorRef& prerequisite : selector.prerequisites) {
            links.push_back({ { "screen", prerequisite.screen }, { "id", prerequisite.id } });
        }
        object["prerequisites"] = std::move(links);
    }
    return std::string(selectorPrefix) + object.dump();
}

// Gates and rotators are both linked to pressure plates by an authored
// metadata record with the same shape: the device cell, the plates that drive
// it, and the color the device and its plates share. `kind` is the capitalized
// record name used in diagnostics ("Gate", "Rotator").
std::string lowercaseKind(std::string_view kind)
{
    std::string lowered(kind);
    for (char& character : lowered) {
        character = static_cast<char>(
            std::tolower(static_cast<unsigned char>(character)));
    }
    return lowered;
}

GridPosition3 parseLinkedCell(
    const Json& value,
    std::string_view field,
    std::string_view sourceName,
    std::string_view kind)
{
    if (!value.is_array() || value.size() != 3) {
        throw std::runtime_error(
            std::string(kind) + " '" + std::string(field) +
            "' must be an array of three integers: " +
            std::string(sourceName));
    }
    GridPosition3 cell;
    int* components[] { &cell.x, &cell.y, &cell.z };
    for (std::size_t i = 0; i < 3; ++i) {
        if (!value[i].is_number_integer() || value[i] > std::numeric_limits<int>::max() ||
            value[i] < std::numeric_limits<int>::min()) {
            throw std::runtime_error(
                std::string(kind) + " '" + std::string(field) +
                "' must contain only integers: " +
                std::string(sourceName));
        }
        *components[i] = value[i].get<int>();
        if (*components[i] < 0) {
            throw std::runtime_error(
                std::string(kind) + " cell coordinates must not be negative: " +
                std::string(sourceName));
        }
    }
    return cell;
}

Puzzle::TileRotation parseTileRotation(
    std::string_view payload, std::string_view sourceName)
{
    try {
        const Json object = Json::parse(payload);
        const auto turns = object.find("quarterTurns");
        if (!object.is_object() || !object.contains("cell") ||
            turns == object.end() || !turns->is_number_integer() ||
            *turns < 1 || *turns > 3) {
            throw std::runtime_error(
                "Tile rotation requires 'cell' and integer 'quarterTurns' from 1 to 3");
        }
        const Json& cell = object.at("cell");
        if (cell.is_array()) {
            for (const Json& component : cell) {
                if (component.is_number_integer() &&
                    (component < 0 || component > std::numeric_limits<int>::max())) {
                    throw std::runtime_error("Tile rotation cell coordinates are out of range");
                }
            }
        }
        return {
            .cell = parseLinkedCell(cell, "cell", sourceName, "Tile rotation"),
            .quarterTurns = turns->get<uint8_t>(),
        };
    } catch (const std::exception& error) {
        throw std::runtime_error("Invalid tile rotation in " +
            std::string(sourceName) + ": " + error.what());
    }
}

void validateTileRotations(
    const Puzzle::Definition& definition, std::string_view sourceName)
{
    const auto fail = [&](const char* message) {
        throw std::runtime_error(std::string(message) + ": " + std::string(sourceName));
    };
    for (std::size_t i = 0; i < definition.tileRotations.size(); ++i) {
        const Puzzle::TileRotation& rotation = definition.tileRotations[i];
        if (rotation.quarterTurns < 1 || rotation.quarterTurns > 3) {
            fail("Tile rotation quarterTurns must be from 1 to 3; omit zero rotations");
        }
        const GridPosition3 cell = rotation.cell;
        if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
            static_cast<std::size_t>(cell.z) >= definition.layers.size() ||
            static_cast<std::size_t>(cell.y) >= definition.layers[static_cast<std::size_t>(cell.z)].size() ||
            static_cast<std::size_t>(cell.x) >= definition.layers[static_cast<std::size_t>(cell.z)][static_cast<std::size_t>(cell.y)].size() ||
            charToTileType(definition.layers[static_cast<std::size_t>(cell.z)][static_cast<std::size_t>(cell.y)][static_cast<std::size_t>(cell.x)]).value_or(TileType::Air) == TileType::Air) {
            fail("Tile rotation must reference a non-air tile inside the board");
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (definition.tileRotations[j].cell == cell) {
                fail("Duplicate tile rotation cell");
            }
        }
    }
}

Puzzle::Lectern parseLectern(std::string_view payload, std::string_view sourceName,
    std::optional<TileType>& legacyDirection)
{
    try {
        const Json object = Json::parse(payload);
        if (!object.is_object() || !object.contains("cell") ||
            !object.contains("text") || !object["text"].is_string()) {
            throw std::runtime_error("expected an object with cell and text");
        }
        Puzzle::Lectern lectern {
            .cell = parseLinkedCell(object["cell"], "cell", sourceName, "Lectern"),
            .text = object["text"].get<std::string>(),
        };
        if (const auto direction = object.find("direction"); direction != object.end()) {
            if (!direction->is_number_integer() || *direction < 0 || *direction > 3) {
                throw std::runtime_error("lectern 'direction' must be an integer from 0 to 3");
            }
            constexpr std::array directions { TileType::LecternNorth, TileType::LecternEast,
                TileType::LecternSouth, TileType::LecternWest };
            legacyDirection = directions[direction->get<std::size_t>()];
        }
        return lectern;
    } catch (const std::exception& error) {
        throw std::runtime_error("Invalid lectern in " + std::string(sourceName) +
            ": " + error.what());
    }
}

template <typename Record>
void validateLinkedRecord(
    const Record& record,
    std::string_view sourceName,
    std::string_view kind)
{
    if (record.cell.x < 0 || record.cell.y < 0 || record.cell.z < 0) {
        throw std::runtime_error(
            std::string(kind) + " cell coordinates must not be negative: " +
            std::string(sourceName));
    }
    const auto validColor = [](float component) {
        return std::isfinite(component) && component >= 0.0f &&
            component <= 1.0f;
    };
    if constexpr (requires { record.enemyGate; }) {
        if (record.enemyGate && !record.pressurePlates.empty()) {
            throw std::runtime_error("Enemy gates cannot link to pressure plates: " + std::string(sourceName));
        }
    }
    if (!validColor(record.color.x) || !validColor(record.color.y) ||
        !validColor(record.color.z)) {
        throw std::runtime_error(
            std::string(kind) +
            " color components must be finite values from zero to one: " +
            std::string(sourceName));
    }
    if constexpr (requires { record.levels; }) {
        if (record.levels.size() != elevatorStopCount) {
            throw std::runtime_error("Elevator requires exactly two stop levels: " +
                std::string(sourceName));
        }
        for (std::size_t i = 0; i < record.levels.size(); ++i) {
            if (record.levels[i] < 0) {
                throw std::runtime_error(
                    std::string(kind) + " stop levels must not be negative: " +
                    std::string(sourceName));
            }
            if (std::ranges::find(
                    record.levels.begin(),
                    record.levels.begin() + static_cast<std::ptrdiff_t>(i),
                    record.levels[i]) !=
                record.levels.begin() + static_cast<std::ptrdiff_t>(i)) {
                throw std::runtime_error(
                    std::string(kind) +
                    " lists the same stop level more than once: " +
                    std::string(sourceName));
            }
        }
        if (std::ranges::find(record.levels, record.cell.z) ==
            record.levels.end()) {
            throw std::runtime_error(
                std::string(kind) +
                " stop levels must include the layer its tile is on: " +
                std::string(sourceName));
        }
    }
    if constexpr (requires { record.initialDirection; }) {
        if (record.initialDirection > 3) {
            throw std::runtime_error(
                std::string(kind) +
                " initial direction must be 0 (north), 1 (east), 2 (south), or 3 (west): " +
                std::string(sourceName));
        }
    }
    if constexpr (requires { record.pressurePlates; }) {
        for (std::size_t i = 0; i < record.pressurePlates.size(); ++i) {
            const GridPosition3 plate = record.pressurePlates[i];
            if (plate.x < 0 || plate.y < 0 || plate.z < 0) {
                throw std::runtime_error(
                    std::string(kind) +
                    " pressure-plate coordinates must not be negative: " +
                    std::string(sourceName));
            }
            if (std::ranges::find(
                    record.pressurePlates.begin(),
                    record.pressurePlates.begin() +
                        static_cast<std::ptrdiff_t>(i),
                    plate) != record.pressurePlates.begin() +
                        static_cast<std::ptrdiff_t>(i)) {
                throw std::runtime_error(
                    std::string(kind) +
                    " contains the same pressure plate more than once: " +
                    std::string(sourceName));
            }
        }
    }
}

template <typename Record>
Record parseLinkedRecord(
    std::string_view payload,
    std::string_view sourceName,
    std::string_view kind,
    bool* legacyElevator = nullptr)
{
    const std::string lower = lowercaseKind(kind);
    try {
        const Json object = Json::parse(payload);
        if (!object.is_object()) {
            throw std::runtime_error(lower + " payload is not an object");
        }
        const auto cell = object.find("cell");
        const auto plates = object.find("plates");
        const auto color = object.find("color");
        if (cell == object.end()) {
            throw std::runtime_error(lower + " 'cell' is required");
        }
        if constexpr (requires(Record r) { r.pressurePlates; }) {
            if (plates == object.end() || !plates->is_array()) {
                throw std::runtime_error(lower + " 'plates' must be an array");
            }
        }
        if ((color == object.end() && !requires(Record r) { r.levels; }) ||
            (color != object.end() && (!color->is_array() || color->size() != 3))) {
            throw std::runtime_error(
                lower + " 'color' must be an array of three numbers");
        }
        Record record {
            .cell = parseLinkedCell(*cell, "cell", sourceName, kind),
        };
        if constexpr (requires { record.enemyGate; }) {
            const auto enemyGate = object.find("enemyGate");
            if (enemyGate != object.end()) {
                if (!enemyGate->is_boolean()) {
                    throw std::runtime_error("gate 'enemyGate' must be true or false");
                }
                record.enemyGate = enemyGate->get<bool>();
            }
            if (record.enemyGate && !plates->empty()) {
                throw std::runtime_error("enemy gates cannot link to pressure plates");
            }
        }
        if constexpr (requires { record.pressurePlates; }) {
            record.pressurePlates.reserve(plates->size());
            for (const Json& plate : *plates) {
                record.pressurePlates.push_back(
                    parseLinkedCell(plate, "plates", sourceName, kind));
            }
        }
        if (color != object.end()) {
            float* components[] {
                &record.color.x, &record.color.y, &record.color.z,
            };
            for (std::size_t i = 0; i < 3; ++i) {
                if (!(*color)[i].is_number()) {
                    throw std::runtime_error(
                        lower + " 'color' must contain only numbers");
                }
                *components[i] = (*color)[i].get<float>();
            }
        }
        if constexpr (requires { record.levels; }) {
            // Old Maker always wrote a plates array, including for an
            // unlinked lift. Only that format may have an unfinished route.
            if (plates != object.end() && !plates->is_array()) {
                throw std::runtime_error(lower + " 'plates' must be an array");
            }
            const bool legacy = legacyElevator && plates != object.end();
            const auto levels = object.find("levels");
            if (levels == object.end() ? !legacy : !levels->is_array()) {
                throw std::runtime_error(
                    lower + " 'levels' must be an array of layer numbers");
            }
            if (levels != object.end()) {
                for (const Json& stop : *levels) {
                    if (!stop.is_number_integer() || stop < std::numeric_limits<int>::min() ||
                        stop > std::numeric_limits<int>::max()) {
                        throw std::runtime_error(
                            lower + " 'levels' must contain only integers");
                    }
                    record.levels.push_back(stop.get<int>());
                }
            }
            if (legacy) {
                // Defer validation until the board and its occupants are
                // known and the old block has been converted to a plate.
                *legacyElevator = true;
                return record;
            }
        }
        if constexpr (requires { record.startEnabled; }) {
            const auto enabled = object.find("startEnabled");
            if (enabled != object.end()) {
                if (!enabled->is_boolean()) {
                    throw std::runtime_error(
                        lower + " 'startEnabled' must be true or false");
                }
                record.startEnabled = enabled->get<bool>();
            }
        }
        if constexpr (requires { record.startOpen; }) {
            const auto startOpen = object.find("startOpen");
            if (startOpen != object.end()) {
                if (!startOpen->is_boolean()) {
                    throw std::runtime_error(
                        lower + " 'startOpen' must be true or false");
                }
                record.startOpen = startOpen->get<bool>();
            }
        }
        if constexpr (requires { record.initialDirection; }) {
            const auto direction = object.find("direction");
            if (direction == object.end() || !direction->is_number_integer()) {
                throw std::runtime_error(
                    lower + " 'direction' must be an integer from 0 to 3");
            }
            const int value = direction->get<int>();
            if (value < 0 || value > 3) {
                throw std::runtime_error(
                    lower + " 'direction' must be an integer from 0 to 3");
            }
            record.initialDirection = static_cast<uint8_t>(value);
        }
        validateLinkedRecord(record, sourceName, kind);
        return record;
    } catch (const nlohmann::json::exception& error) {
        throw std::runtime_error(
            "Invalid " + lower + " JSON in " + std::string(sourceName) +
            ": " + error.what());
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(
            "Invalid " + lower + " in " + std::string(sourceName) +
            ": " + error.what());
    }
}

template <typename Record>
std::string serializeLinkedRecord(
    const Record& record,
    std::string_view prefix,
    std::string_view kind)
{
    validateLinkedRecord(record, "serialized puzzle", kind);
    Json object {
        { "cell", { record.cell.x, record.cell.y, record.cell.z } },
        { "color", { record.color.x, record.color.y, record.color.z } },
    };
    if constexpr (requires { record.pressurePlates; }) {
        Json plates = Json::array();
        for (GridPosition3 plate : record.pressurePlates) {
            plates.push_back({ plate.x, plate.y, plate.z });
        }
        object["plates"] = std::move(plates);
    }
    if constexpr (requires { record.enemyGate; }) {
        if (record.enemyGate) object["enemyGate"] = true;
    }
    if constexpr (requires { record.levels; }) {
        object["levels"] = record.levels;
    }
    if constexpr (requires { record.startEnabled; }) {
        if (record.startEnabled) {
            object["startEnabled"] = true;
        }
    }
    if constexpr (requires { record.startOpen; }) {
        // Omitted when false so existing boards serialize unchanged.
        if (record.startOpen) {
            object["startOpen"] = true;
        }
    }
    if constexpr (requires { record.initialDirection; }) {
        object["direction"] = record.initialDirection;
    }
    return std::string(prefix) + object.dump();
}

// Sorts records into canonical z/y/x order and rejects invalid or duplicate
// cells, so parsing, serialization and runtime puzzles agree on one order.
template <typename Record>
void canonicalizeLinkedRecords(
    std::vector<Record>& records,
    std::string_view sourceName,
    std::string_view kind)
{
    std::ranges::sort(records, {}, [](const Record& record) {
        return std::array { record.cell.z, record.cell.y, record.cell.x };
    });
    for (std::size_t i = 0; i < records.size(); ++i) {
        validateLinkedRecord(records[i], sourceName, kind);
        if (i > 0 && records[i - 1].cell == records[i].cell) {
            throw std::runtime_error(
                "Puzzle contains more than one " + lowercaseKind(kind) +
                " record at the same cell: " + std::string(sourceName));
        }
    }
}

Puzzle::Plate parsePlate(std::string_view payload, std::string_view sourceName)
{
    try {
        const Json object = Json::parse(payload);
        if (!object.is_object()) {
            throw std::runtime_error("plate payload is not an object");
        }
        const auto cell = object.find("cell");
        const auto tile = object.find("tile");
        if (cell == object.end()) {
            throw std::runtime_error("plate 'cell' is required");
        }
        if (tile == object.end() || !tile->is_string()) {
            throw std::runtime_error("plate 'tile' must be a tile name");
        }
        const std::optional<TileType> type =
            tileTypeFromName(tile->get<std::string>());
        if (!type || (!tileTypeIsPlate(*type) && !tileTypeIsRail(*type))) {
            throw std::runtime_error(
                "plate 'tile' must name a plate tile (Pressure, End, Portal, "
                "Rotator or Rail)");
        }
        return Puzzle::Plate {
            .cell = parseLinkedCell(*cell, "cell", sourceName, "Plate"),
            .tile = *type,
        };
    } catch (const nlohmann::json::exception& error) {
        throw std::runtime_error(
            "Invalid plate JSON in " + std::string(sourceName) +
            ": " + error.what());
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(
            "Invalid plate in " + std::string(sourceName) +
            ": " + error.what());
    }
}

std::string serializePowerup(const PowerupDefinition& powerup, Json cell)
{
    const Json object { { "cell", std::move(cell) }, { "type", powerup.name } };
    return std::string(powerupPrefix) + object.dump();
}

std::string serializePlate(const Puzzle::Plate& plate)
{
    if (!tileTypeIsPlate(plate.tile) && !tileTypeIsRail(plate.tile)) {
        throw std::runtime_error("Cannot serialize a plate record for a non-plate tile");
    }
    if (const auto* powerup = powerupDefinition(plate.tile)) {
        return serializePowerup(*powerup, { plate.cell.x, plate.cell.y, plate.cell.z });
    }
    // Retain the original spelling for the north placement so unchanged
    // legacy boards keep their serialized content and map fingerprints.
    const auto name = plate.tile == TileType::ButtonNorth
        ? std::string_view("Button") : tileTypeName(plate.tile);
    const Json object {
        { "cell", { plate.cell.x, plate.cell.y, plate.cell.z } },
        { "tile", std::string(name) },
    };
    return std::string(platePrefix) + object.dump();
}

void canonicalizePlates(
    std::vector<Puzzle::Plate>& plates, std::string_view sourceName)
{
    std::ranges::sort(plates, {}, [](const Puzzle::Plate& plate) {
        return std::array { plate.cell.z, plate.cell.y, plate.cell.x };
    });
    for (std::size_t i = 0; i < plates.size(); ++i) {
        const GridPosition3 cell = plates[i].cell;
        if (cell.x < 0 || cell.y < 0 || cell.z < 0) {
            throw std::runtime_error(
                "Plate cell coordinates must not be negative: " +
                std::string(sourceName));
        }
        if (!tileTypeIsPlate(plates[i].tile) && !tileTypeIsRail(plates[i].tile)) {
            throw std::runtime_error(
                "Plate records must name a plate tile: " +
                std::string(sourceName));
        }
        if (i > 0 && plates[i - 1].cell == cell) {
            throw std::runtime_error(
                "Puzzle contains more than one plate record at the same cell: " +
                std::string(sourceName));
        }
    }
}

Puzzle::LinkColor parseLinkColor(
    std::string_view payload, std::string_view sourceName)
{
    try {
        const Json object = Json::parse(payload);
        if (!object.is_object()) {
            throw std::runtime_error("link color payload is not an object");
        }
        const auto cell = object.find("cell");
        const auto color = object.find("color");
        if (cell == object.end()) {
            throw std::runtime_error("link color 'cell' is required");
        }
        if (color == object.end() || !color->is_array() ||
            color->size() != 3) {
            throw std::runtime_error(
                "link color 'color' must be an array of three numbers");
        }
        Puzzle::LinkColor record {
            .cell = parseLinkedCell(*cell, "cell", sourceName, "Link color"),
        };
        float* components[] {
            &record.color.x, &record.color.y, &record.color.z,
        };
        for (std::size_t i = 0; i < 3; ++i) {
            if (!(*color)[i].is_number()) {
                throw std::runtime_error(
                    "link color 'color' must contain only numbers");
            }
            *components[i] = (*color)[i].get<float>();
        }
        return record;
    } catch (const nlohmann::json::exception& error) {
        throw std::runtime_error(
            "Invalid link color JSON in " + std::string(sourceName) +
            ": " + error.what());
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(
            "Invalid link color in " + std::string(sourceName) +
            ": " + error.what());
    }
}

std::string serializeLinkColor(const Puzzle::LinkColor& record)
{
    const Json object {
        { "cell", { record.cell.x, record.cell.y, record.cell.z } },
        { "color", { record.color.x, record.color.y, record.color.z } },
    };
    return std::string(linkColorPrefix) + object.dump();
}

void canonicalizeLinkColors(
    std::vector<Puzzle::LinkColor>& records, std::string_view sourceName)
{
    std::ranges::sort(records, {}, [](const Puzzle::LinkColor& record) {
        return std::array { record.cell.z, record.cell.y, record.cell.x };
    });
    const auto validColor = [](float component) {
        return std::isfinite(component) && component >= 0.0f &&
            component <= 1.0f;
    };
    for (std::size_t i = 0; i < records.size(); ++i) {
        const Puzzle::LinkColor& record = records[i];
        if (record.cell.x < 0 || record.cell.y < 0 || record.cell.z < 0) {
            throw std::runtime_error(
                "Link color cell coordinates must not be negative: " +
                std::string(sourceName));
        }
        if (!validColor(record.color.x) || !validColor(record.color.y) ||
            !validColor(record.color.z)) {
            throw std::runtime_error(
                "Link color components must be finite values from zero to one: " +
                std::string(sourceName));
        }
        if (i > 0 && records[i - 1].cell == record.cell) {
            throw std::runtime_error(
                "Puzzle contains more than one link color at the same cell: " +
                std::string(sourceName));
        }
    }
}

Puzzle::ObjectLink parseObjectLink(
    std::string_view payload, std::string_view sourceName)
{
    const Puzzle::LinkColor parsed = parseLinkColor(payload, sourceName);
    return { .cell = parsed.cell, .color = parsed.color };
}

Puzzle::Portal parsePortal(std::string_view payload, std::string_view sourceName)
{
    const Puzzle::LinkColor parsed = parseLinkColor(payload, sourceName);
    Puzzle::Portal portal { .cell = parsed.cell, .color = parsed.color };
    const Json object = Json::parse(payload);
    if (const auto pair = object.find("overworldPair"); pair != object.end()) {
        if (!pair->is_number_unsigned() || pair->get<uint64_t>() > std::numeric_limits<uint32_t>::max()) {
            throw std::runtime_error("Invalid overworld portal pair in " + std::string(sourceName));
        }
        portal.overworldPair = pair->get<uint32_t>();
    }
    return portal;
}

std::string serializeObjectLink(const Puzzle::ObjectLink& record)
{
    const Json object {
        { "cell", { record.cell.x, record.cell.y, record.cell.z } },
        { "color", { record.color.x, record.color.y, record.color.z } },
    };
    return std::string(objectLinkPrefix) + object.dump();
}

template <typename Record>
void canonicalizeObjectLinks(std::vector<Record>& records, std::string_view sourceName)
{
    std::ranges::sort(records, {}, [](const Record& record) {
        return std::array { record.cell.z, record.cell.y, record.cell.x };
    });
    const auto validColor = [](float component) {
        return std::isfinite(component) && component >= 0.0f &&
            component <= 1.0f;
    };
    for (std::size_t i = 0; i < records.size(); ++i) {
        const Record& record = records[i];
        if (record.cell.x < 0 || record.cell.y < 0 || record.cell.z < 0) {
            throw std::runtime_error(
                "Object link cell coordinates must not be negative: " +
                std::string(sourceName));
        }
        if (!validColor(record.color.x) || !validColor(record.color.y) ||
            !validColor(record.color.z)) {
            throw std::runtime_error(
                "Object link color components must be finite values from zero to one: " +
                std::string(sourceName));
        }
        if (i > 0 && records[i - 1].cell == record.cell) {
            throw std::runtime_error(
                "Puzzle contains more than one object link at the same cell: " +
                std::string(sourceName));
        }
    }
}

std::array<int, 3> objectLinkColorKey(Vec3 color)
{
    const auto channel = [](float value) {
        return static_cast<int>(std::lround(
            std::clamp(value, 0.0f, 1.0f) * 255.0f));
    };
    return { channel(color.x), channel(color.y), channel(color.z) };
}

Puzzle::LinkGroupName parseLinkGroupName(
    std::string_view payload, std::string_view sourceName)
{
    try {
        const Json object = Json::parse(payload);
        const auto kind = object.value("kind", std::string("device"));
        if (kind != "device" && kind != "object") {
            throw std::runtime_error("'kind' must be 'device' or 'object'");
        }
        const auto& color = object.at("color");
        if (!color.is_array() || color.size() != 3 ||
            !std::ranges::all_of(color, &Json::is_number)) {
            throw std::runtime_error("'color' must be an array of three numbers");
        }
        return {
            .kind = kind == "device" ? Puzzle::LinkGroupKind::Device
                                     : Puzzle::LinkGroupKind::Object,
            .color = { color[0].get<float>(), color[1].get<float>(),
                color[2].get<float>() },
            .name = object.at("name").get<std::string>(),
        };
    } catch (const Json::exception& error) {
        throw std::runtime_error(
            "Invalid link group name in " + std::string(sourceName) +
            ": " + error.what());
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(
            "Invalid link group name in " + std::string(sourceName) +
            ": " + error.what());
    }
}

void canonicalizeLinkGroupNames(
    std::vector<Puzzle::LinkGroupName>& records, std::string_view sourceName)
{
    for (const auto& record : records) {
        if (record.kind != Puzzle::LinkGroupKind::Device &&
            record.kind != Puzzle::LinkGroupKind::Object) {
            throw std::runtime_error(
                "Invalid link group kind: " + std::string(sourceName));
        }
        for (float component : { record.color.x, record.color.y, record.color.z }) {
            if (!std::isfinite(component) || component < 0.0f || component > 1.0f) {
                throw std::runtime_error(
                    "Link group color components must be finite values from zero to one: " +
                    std::string(sourceName));
            }
        }
        if (!Puzzle::isValidLinkGroupName(record.name)) {
            throw std::runtime_error(
                "Link group name must be nonblank single-line UTF-8 text within " +
                std::to_string(Puzzle::maxLinkGroupNameBytes) + " bytes: " +
                std::string(sourceName));
        }
    }

    const auto key = [](const Puzzle::LinkGroupName& record) {
        return std::pair(record.kind, objectLinkColorKey(record.color));
    };
    std::ranges::sort(records, {}, key);
    if (std::ranges::adjacent_find(records, {}, key) != records.end()) {
        throw std::runtime_error(
            "Puzzle contains duplicate names for the same link group: " +
            std::string(sourceName));
    }
}

size_t tileIndex(uint32_t x, uint32_t y, uint32_t z, uint32_t width, uint32_t height)
{
    return (static_cast<size_t>(z) * height + y) * width + x;
}

bool hasAdjacentGround(const Puzzle& puzzle, GridPosition3 position)
{
    constexpr std::array<GridPosition, 4> offsets {
        GridPosition { 0, -1 },
        GridPosition { 1, 0 },
        GridPosition { 0, 1 },
        GridPosition { -1, 0 },
    };

    for (GridPosition offset : offsets) {
        const GridPosition3 neighbor {
            position.x + offset.x,
            position.y + offset.y,
            position.z,
        };
        if (!puzzle.inBounds(neighbor)) {
            continue;
        }
        if (tileTypeIsGround(puzzle.tileAt(
                static_cast<uint32_t>(neighbor.x),
                static_cast<uint32_t>(neighbor.y),
                static_cast<uint32_t>(neighbor.z)))) {
            return true;
        }
    }

    return false;
}

} // namespace

namespace {

uint8_t railDirectionBit(uint8_t direction)
{
    return static_cast<uint8_t>(1U << direction);
}

uint8_t oppositeRailDirectionBit(uint8_t direction)
{
    return railDirectionBit(static_cast<uint8_t>((direction + 2U) % 4U));
}

GridPosition railDirectionOffset(uint8_t direction)
{
    constexpr std::array<GridPosition, 4> offsets {
        GridPosition { 0, -1 },
        GridPosition { 1, 0 },
        GridPosition { 0, 1 },
        GridPosition { -1, 0 },
    };
    return offsets.at(direction);
}

TileType railTileAt(const Puzzle& puzzle, GridPosition3 cell)
{
    if (!puzzle.inBounds(cell)) {
        return TileType::Air;
    }
    const std::optional<TileType> plate = puzzle.plateAt(cell);
    if (plate && tileTypeIsRail(*plate)) {
        return *plate;
    }
    return puzzle.tileAt(
        static_cast<uint32_t>(cell.x),
        static_cast<uint32_t>(cell.y),
        static_cast<uint32_t>(cell.z));
}

bool railsConnect(
    const std::function<TileType(GridPosition3)>& railAt,
    GridPosition3 from,
    uint8_t direction,
    GridPosition3 to)
{
    return (railConnectionMask(railAt(from)) &
               railDirectionBit(direction)) != 0 &&
        (railConnectionMask(railAt(to)) &
               oppositeRailDirectionBit(direction)) != 0;
}

} // namespace

Puzzle::MinecartRoute Puzzle::buildMinecartRoute(
    const Puzzle::Minecart& minecart,
    const std::function<TileType(GridPosition3)>& railAt,
    std::string_view sourceName)
{
    Puzzle::MinecartRoute route;
    route.cells.push_back(minecart.cell);
    route.stops.push_back(minecart.cell);
    route.stopCellIndices.push_back(0);

    if (minecart.initialDirection >= 4) {
        return route;
    }

    const GridPosition firstOffset =
        railDirectionOffset(minecart.initialDirection);
    GridPosition3 previous = minecart.cell;
    GridPosition3 current {
        minecart.cell.x + firstOffset.x,
        minecart.cell.y + firstOffset.y,
        minecart.cell.z,
    };
    if (!railsConnect(
            railAt, minecart.cell, minecart.initialDirection, current)) {
        return route;
    }

    while (true) {
        if (current == minecart.cell) {
            route.loop = true;
            break;
        }
        if (std::ranges::find(route.cells, current) != route.cells.end()) {
            throw std::runtime_error(
                "Minecart rail route intersects itself before returning to its start: " +
                std::string(sourceName));
        }
        route.cells.push_back(current);
        if (tileTypeIsRailStop(railAt(current))) {
            route.stops.push_back(current);
            route.stopCellIndices.push_back(route.cells.size() - 1);
        }

        const uint8_t connections = railConnectionMask(railAt(current));
        bool foundNext = false;
        GridPosition3 next {};
        for (uint8_t direction = 0; direction < 4; ++direction) {
            if ((connections & railDirectionBit(direction)) == 0) {
                continue;
            }
            const GridPosition offset = railDirectionOffset(direction);
            const GridPosition3 candidate {
                current.x + offset.x,
                current.y + offset.y,
                current.z,
            };
            if (candidate == previous ||
                !railsConnect(railAt, current, direction, candidate)) {
                continue;
            }
            if (foundNext) {
                throw std::runtime_error(
                    "Minecart rail route branches: " +
                    std::string(sourceName));
            }
            foundNext = true;
            next = candidate;
        }
        if (!foundNext) {
            break;
        }
        previous = current;
        current = next;
    }
    return route;
}

bool Puzzle::isValidLinkGroupName(std::string_view name)
{
    if (name.size() > maxLinkGroupNameBytes ||
        name.find_first_not_of(' ') == std::string_view::npos ||
        std::ranges::any_of(name, [](unsigned char byte) {
            return byte < 32 || byte == 127;
        }) ||
        name.find("\xc2\x85") != std::string_view::npos ||
        name.find("\xe2\x80\xa8") != std::string_view::npos ||
        name.find("\xe2\x80\xa9") != std::string_view::npos) {
        return false;
    }
    try {
        (void)Json(name).dump();
        return true;
    } catch (const Json::type_error&) {
        return false;
    }
}

Puzzle Puzzle::loadFromFile(const std::filesystem::path& path)
{
    return loadFromDefinition(loadDefinitionFromFile(path), pathText(path));
}

Puzzle::Definition Puzzle::loadDefinitionFromFile(
    const std::filesystem::path& path, bool* hasLegacySelectorTargets)
{
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("Failed to open puzzle file: " + pathText(path));
    }

    std::vector<std::string> lines;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (hasLegacySelectorTargets && !*hasLegacySelectorTargets && line.starts_with(selectorPrefix) &&
            line.find(R"("level")") != std::string::npos) {
            const auto encoded = Json::parse(line.substr(selectorPrefix.size()), nullptr, false);
            const auto target = encoded.find("target");
            if (target != encoded.end() && target->is_object() && !target->contains("puzzle") &&
                target->contains("level") && target->contains("screen"))
                *hasLegacySelectorTargets = true;
        }
        lines.push_back(line);
    }

    return parseDefinition(lines, pathText(path));
}

namespace {

using CellTiles = std::vector<std::pair<GridPosition3, TileType>>;

[[nodiscard]] bool definitionContains(const Puzzle::Definition& definition, GridPosition3 cell)
{
    return cell.x >= 0 && cell.y >= 0 && cell.z >= 0 &&
        static_cast<std::size_t>(cell.z) < definition.layers.size() &&
        static_cast<std::size_t>(cell.y) < definition.layers[cell.z].size() &&
        static_cast<std::size_t>(cell.x) < definition.layers[cell.z][cell.y].size();
}

constexpr std::array<std::string_view, 4> fenceEdges { "north", "east", "south", "west" };

Puzzle::Fence parseFence(std::string_view body, std::string_view sourceName)
{
    try {
        const Json object = Json::parse(body);
        const auto cell = parseLinkedCell(object.at("cell"), "cell", sourceName, "Fence");
        const auto edge = std::ranges::find(fenceEdges, object.at("edge").get<std::string>());
        if (edge == fenceEdges.end()) {
            throw std::runtime_error("Fence edge must be north, east, south or west: " +
                std::string(sourceName));
        }
        return { cell, rotateTileType(TileType::FenceNorth, static_cast<int>(edge - fenceEdges.begin())) };
    } catch (const Json::exception& error) {
        throw std::runtime_error("Invalid fence in " + std::string(sourceName) + ": " + error.what());
    }
}

void sortFenceEdges(std::vector<Puzzle::Fence>& fences, std::string_view sourceName)
{
    std::ranges::sort(fences, {}, &Puzzle::Fence::edgeKey);
    if (std::ranges::adjacent_find(fences, {}, &Puzzle::Fence::edgeKey) != fences.end()) {
        throw std::runtime_error("Duplicate fence edge: " + std::string(sourceName));
    }
}

void canonicalizeFences(std::vector<Puzzle::Fence>& fences,
    const Puzzle::Definition& definition, std::string_view sourceName)
{
    for (const auto& fence : fences) {
        if (!tileTypeIsFence(fence.tile) || !definitionContains(definition, fence.cell)) {
            throw std::runtime_error("Fence requires a valid edge and cell inside the board: " +
                std::string(sourceName));
        }
    }
    sortFenceEdges(fences, sourceName);
}

// Hero tiles with printable ASCII symbols stay in the grid. Other heroes use
// named records over generic player or wardrobe placeholders.
[[nodiscard]] bool needsNamedHeroToken(char token)
{
    const auto value = static_cast<unsigned char>(token);
    return value < 0x20 || value > 0x7e;
}

[[nodiscard]] const CharacterDefinition* namedHeroForLine(std::string_view line)
{
    if (!line.starts_with('@')) return nullptr;
    const auto space = line.find(' ');
    if (space == std::string_view::npos) return nullptr;
    const auto hero = std::ranges::find(characterRoster, line.substr(1, space - 1),
        &CharacterDefinition::name);
    if (hero == characterRoster.end()) return nullptr;
    if (!needsNamedHeroToken(tileTypeToChar(hero->startTile)) &&
        !needsNamedHeroToken(tileTypeToChar(hero->wardrobeTile))) {
        return nullptr;
    }
    return &*hero;
}

// Named hero records keep the grid printable. The editor uses distinct
// internal tokens so heroes and wardrobes can be painted independently.
Puzzle::Definition parseWithNamedHeroes(
    const std::vector<std::string>& lines,
    std::string_view sourceName)
{
    const std::string source(sourceName);
    CellTiles namedHeroes;
    std::vector<std::string> heroGridLines;
    for (const auto& line : lines) {
        const auto* hero = namedHeroForLine(line);
        if (!hero) {
            heroGridLines.push_back(line);
            continue;
        }
        const auto name = hero->name;
        try {
            const Json object = Json::parse(line.substr(name.size() + 2));
            const auto cell = parseLinkedCell(object.at("cell"), "cell", sourceName, name);
            if (std::ranges::any_of(namedHeroes,
                    [&](const auto& entry) { return entry.first == cell; })) {
                throw std::runtime_error("Duplicate " + std::string(name) + " cell: " + source);
            }
            const auto tile = object.value("wardrobe", false)
                ? hero->wardrobeTile : hero->startTile;
            namedHeroes.emplace_back(cell, tile);
        } catch (const Json::exception& error) {
            throw std::runtime_error("Invalid " + std::string(name) +
                " metadata: " + error.what());
        }
    }
    Puzzle::Definition result = parseBoard(heroGridLines, sourceName);
    for (const auto& [cell, tile] : namedHeroes) {
        if (!definitionContains(result, cell)) {
            throw std::runtime_error("Named hero cell outside board: " + source);
        }
        char& token = result.layers[cell.z][cell.y][cell.x];
        const auto placeholder = tileTypeIsWardrobe(tile)
            ? TileType::WardrobeLorekeeper : TileType::Player;
        if (token != tileTypeToChar(placeholder)) {
            throw std::runtime_error(
                "Named hero metadata requires matching player or wardrobe tile: " + source);
        }
        token = tileTypeToChar(tile);
    }
    return result;
}

[[nodiscard]] bool isCrystalLine(const std::string& line)
{
    return line.starts_with("@crystal ");
}

// Printable grid symbols are exhausted. Crystals use named metadata on disk
// and unique byte tokens in editor rows, preserving every legacy symbol.
Puzzle::Definition parseWithCrystals(
    const std::vector<std::string>& lines,
    std::string_view sourceName)
{
    const std::string source(sourceName);
    std::vector<std::string> gridLines;
    CellTiles crystals;
    for (const auto& line : lines) {
        if (!isCrystalLine(line)) {
            gridLines.push_back(line);
            continue;
        }
        try {
            const Json object = Json::parse(line.substr(9));
            const auto cell = parseLinkedCell(object.at("cell"), "cell", sourceName, "Crystal");
            const auto type = object.value("skipping", false)
                ? TileType::SkippingCrystal : TileType::Crystal;
            if (std::ranges::any_of(crystals, [&](const auto& entry) { return entry.first == cell; }))
                throw std::runtime_error("Duplicate crystal cell: " + source);
            crystals.emplace_back(cell, type);
        } catch (const Json::exception& error) {
            throw std::runtime_error("Invalid crystal metadata: " + std::string(error.what()));
        }
    }
    Puzzle::Definition result = parseBoard(gridLines, sourceName);
    for (const auto& [cell, type] : crystals) {
        if (!definitionContains(result, cell))
            throw std::runtime_error("Crystal cell outside board: " + source);
        char& token = result.layers[cell.z][cell.y][cell.x];
        const auto expected = type == TileType::Crystal ? TileType::Rock : TileType::RoundRock;
        if (token != tileTypeToChar(expected))
            throw std::runtime_error("Crystal metadata requires matching rock tile: " + source);
        token = tileTypeToChar(type);
    }
    return result;
}

[[nodiscard]] bool isGemPieceLine(const std::string& line)
{
    return line.starts_with("@gem ") || line.starts_with("@gemreceiver ");
}

// Keep authored rows printable without reassigning any existing symbol.
// A covered receiver already has a named @plate record; uncovered ones
// use the pressure-plate symbol, and gems use the rock symbol on disk.
Puzzle::Definition parseWithGemPieces(
    const std::vector<std::string>& lines,
    std::string_view sourceName)
{
    const std::string source(sourceName);
    std::vector<std::string> gridLines;
    CellTiles pieces;
    for (const auto& line : lines) {
        if (!isGemPieceLine(line)) {
            gridLines.push_back(line);
            continue;
        }
        try {
            const bool receiver = line.starts_with("@gemreceiver ");
            const Json object = Json::parse(line.substr(receiver ? 13 : 5));
            const auto cell = parseLinkedCell(object.at("cell"), "cell", sourceName,
                receiver ? "Gem receiver" : "Gem");
            if (std::ranges::any_of(pieces, [&](const auto& entry) { return entry.first == cell; }))
                throw std::runtime_error("Duplicate gem piece cell: " + source);
            pieces.emplace_back(cell, receiver ? TileType::GemReceiver : TileType::Gem);
        } catch (const Json::exception& error) {
            throw std::runtime_error("Invalid gem metadata: " + std::string(error.what()));
        }
    }
    Puzzle::Definition result = parseBoard(gridLines, sourceName);
    for (const auto& [cell, type] : pieces) {
        if (!definitionContains(result, cell))
            throw std::runtime_error("Gem piece cell outside board: " + source);
        char& token = result.layers[cell.z][cell.y][cell.x];
        const auto expected = type == TileType::Gem ? TileType::Rock : TileType::PressurePlate;
        if (token != tileTypeToChar(expected))
            throw std::runtime_error(type == TileType::Gem
                ? "Gem metadata requires a rock tile: " + source
                : "Gem receiver metadata requires a pressure plate tile: " + source);
        token = tileTypeToChar(type);
    }
    return result;
}

[[nodiscard]] bool isPowerupLine(const std::string& line)
{
    return line.starts_with(powerupPrefix);
}

// Named collectibles preserve printable board rows. An uncovered item leaves
// the placeholder token in its cell; beneath a unit it uses the ordinary
// covered-surface record so editor moves, regions and undo retain it.
Puzzle::Definition parseWithPowerups(
    const std::vector<std::string>& lines,
    std::string_view sourceName)
{
    const std::string source(sourceName);
    std::vector<std::string> gridLines;
    CellTiles powerups;
    for (const auto& line : lines) {
        if (!isPowerupLine(line)) {
            gridLines.push_back(line);
            continue;
        }
        try {
            const Json object = Json::parse(line.substr(powerupPrefix.size()));
            const auto powerup = std::ranges::find(powerupDefinitions,
                object.at("type").get<std::string>(), &PowerupDefinition::name);
            if (powerup == powerupDefinitions.end()) {
                throw std::runtime_error("Unknown powerup type: " + source);
            }
            const auto cell = parseLinkedCell(object.at("cell"), "cell", sourceName, "Powerup");
            if (std::ranges::any_of(powerups, [&](const auto& entry) { return entry.first == cell; })) {
                throw std::runtime_error("Duplicate powerup cell: " + source);
            }
            powerups.emplace_back(cell, powerup->tile);
        } catch (const Json::exception& error) {
            throw std::runtime_error("Invalid powerup metadata: " + std::string(error.what()));
        }
    }
    Puzzle::Definition result = parseBoard(gridLines, sourceName);
    for (const auto& [cell, type] : powerups) {
        if (!definitionContains(result, cell)) {
            throw std::runtime_error("Powerup cell outside board: " + source);
        }
        char& token = result.layers[cell.z][cell.y][cell.x];
        const auto top = charToTileType(token).value_or(TileType::Air);
        if (token == placeholderToken) {
            token = tileTypeToChar(type);
        } else if (tileTypeCanCoverSurface(top, type)) {
            result.plates.push_back({ cell, type });
        } else {
            throw std::runtime_error("Powerup metadata requires a 'D' placeholder or a unit: " + source);
        }
    }
    canonicalizePlates(result.plates, sourceName);
    return result;
}

[[nodiscard]] bool isBeamEmitterLine(const std::string& line)
{
    return line.starts_with("@beam ");
}

// Beam emitters follow the crystals: named metadata on disk over a printable
// placeholder, and unique byte tokens in editor rows. The placeholder is the
// turret that faces the way the emitter casts, so a board file still shows
// where each beam starts out.
Puzzle::Definition parseWithBeamEmitters(
    const std::vector<std::string>& lines,
    std::string_view sourceName)
{
    const std::string source(sourceName);
    std::vector<std::string> gridLines;
    std::vector<std::pair<GridPosition3, BeamColor>> emitters;
    for (const auto& line : lines) {
        if (!isBeamEmitterLine(line)) {
            gridLines.push_back(line);
            continue;
        }
        try {
            const Json object = Json::parse(line.substr(6));
            const auto cell = parseLinkedCell(object.at("cell"), "cell", sourceName, "Beam");
            const auto color = beamColorFromName(object.at("color").get<std::string>());
            if (!color) {
                throw std::runtime_error("Unknown beam color: " + source);
            }
            if (std::ranges::any_of(emitters, [&](const auto& entry) { return entry.first == cell; }))
                throw std::runtime_error("Duplicate beam emitter cell: " + source);
            emitters.emplace_back(cell, *color);
        } catch (const Json::exception& error) {
            throw std::runtime_error("Invalid beam metadata: " + std::string(error.what()));
        }
    }
    Puzzle::Definition result = parseBoard(gridLines, sourceName);
    for (const auto& [cell, color] : emitters) {
        if (!definitionContains(result, cell))
            throw std::runtime_error("Beam emitter cell outside board: " + source);
        char& token = result.layers[cell.z][cell.y][cell.x];
        const auto placeholder = charToTileType(token).value_or(TileType::Air);
        if (!tileTypeIsTurret(placeholder))
            throw std::runtime_error("Beam metadata requires matching turret tile: " + source);
        token = tileTypeToChar(beamEmitterTile(color,
            static_cast<uint32_t>(placeholder) - static_cast<uint32_t>(TileType::TurretNorth)));
    }
    return result;
}

[[nodiscard]] bool isPlainMirrorLine(const std::string& line)
{
    return line.starts_with("@mirror ");
}

// Plain mirrors follow the beam emitters. The placeholder is the magic
// mirror facing the same corner, whose symbol is the one a mirror has always
// had, so a board file still shows where each mirror stands and which way
// it faces, and a mirror without a record is the magic one it always was.
Puzzle::Definition parseWithPlainMirrors(
    const std::vector<std::string>& lines,
    std::string_view sourceName)
{
    const std::string source(sourceName);
    std::vector<std::string> gridLines;
    std::vector<GridPosition3> mirrors;
    for (const auto& line : lines) {
        if (!isPlainMirrorLine(line)) {
            gridLines.push_back(line);
            continue;
        }
        try {
            const Json object = Json::parse(line.substr(8));
            const auto cell = parseLinkedCell(object.at("cell"), "cell", sourceName, "Mirror");
            if (object.at("kind").get<std::string>() != "plain") {
                throw std::runtime_error("Unknown mirror kind: " + source);
            }
            if (std::ranges::find(mirrors, cell) != mirrors.end())
                throw std::runtime_error("Duplicate mirror cell: " + source);
            mirrors.push_back(cell);
        } catch (const Json::exception& error) {
            throw std::runtime_error("Invalid mirror metadata: " + std::string(error.what()));
        }
    }
    Puzzle::Definition result = parseBoard(gridLines, sourceName);
    for (const GridPosition3 cell : mirrors) {
        if (!definitionContains(result, cell))
            throw std::runtime_error("Mirror cell outside board: " + source);
        char& token = result.layers[cell.z][cell.y][cell.x];
        const auto placeholder = charToTileType(token).value_or(TileType::Air);
        if (!tileTypeIsMagicMirror(placeholder))
            throw std::runtime_error("Mirror metadata requires matching mirror tile: " + source);
        token = tileTypeToChar(plainMirrorTileFor(placeholder));
    }
    return result;
}

// Records that only a file with '@layer' sections may carry.
[[nodiscard]] bool needsLayerSections(const std::string& line)
{
    return line.starts_with(waterPrefix) ||
        line.starts_with(cameraPrefix) ||
        line.starts_with(lightingPrefix) ||
        line.starts_with(characterPrefix) ||
        line.starts_with(decorationPrefix) ||
        line.starts_with(selectorPrefix) ||
        line.starts_with(lecternPrefix) ||
        line.starts_with(gatePrefix) ||
        line.starts_with(rotatorPrefix) ||
        line.starts_with(pistonPrefix) ||
        line.starts_with(lockPlatePrefix) ||
        line.starts_with(elevatorPrefix) ||
        line.starts_with(minecartPrefix) ||
        line.starts_with(objectLinkPrefix) ||
        line.starts_with(linkColorPrefix) ||
        line.starts_with(linkGroupNamePrefix) ||
        line.starts_with(platePrefix) ||
        line.starts_with(fencePrefix) ||
        line.starts_with(crumblePrefix) ||
        line.starts_with(groundSplatPrefix) ||
        line.starts_with(groundPaintPrefix) ||
        line.starts_with(tileRotationPrefix);
}

// One line of a layered file while it is being read. Every record comes
// before the first '@layer' header.
struct RecordLine {
    const std::string& text;
    std::string_view sourceName;
    const std::string& source;
    bool layersStarted;

    // The text after `prefix` when this line is that kind of record. `kind`
    // names the record in the error for one that comes too late.
    [[nodiscard]] std::optional<std::string_view> body(
        std::string_view prefix, std::string_view kind) const
    {
        if (!text.starts_with(prefix)) return std::nullopt;
        if (layersStarted) {
            throw std::runtime_error(
                std::string(kind) + " metadata must appear before '@layer 0': " + source);
        }
        return std::string_view(text).substr(prefix.size());
    }
};

GroundBodySet parseGroundBody(const Json& object, const RecordLine& line)
{
    const std::string key =
        object.value("body", std::string(groundBodySetKey(GroundBodySet::Classic)));
    const auto set = groundBodySetFromKey(key);
    if (!set) throw std::runtime_error("Unknown ground body '" + key + "' in " + line.source);
    return *set;
}

void readGroundRecord(
    std::string_view body, bool splat, const RecordLine& line, Puzzle::Definition& definition)
{
    try {
        const Json object = Json::parse(body);
        if (splat) {
            definition.groundSplats.push_back({
                .name = object.at("name").get<std::string>(),
                .base = object.at("base").get<std::string>(),
                .detail = object.at("detail").get<std::string>(),
                .mask = object.at("mask").get<std::string>(),
                .color = parseDecorationVec3(object, "color", line.sourceName),
                .texture2 = object.value("texture2", std::string {}),
                .texture3 = object.value("texture3", std::string {}),
                .paintedMask = object.contains("maskPng") ? GroundBlendMask::fromPngHex(
                    object.at("maskPng").get_ref<const std::string&>()) : GroundBlendMask{},
                .body = parseGroundBody(object, line),
                .rockColor = object.contains("rock")
                    ? parseDecorationVec3(object, "rock", line.sourceName) : defaultGroundRockColor,
            });
        } else {
            Puzzle::GroundPaint paint {
                .cell = parseLinkedCell(object.at("cell"), "cell", line.sourceName, "Ground paint"),
            };
            if (object.contains("body")) {
                paint.rock = GroundRock {
                    .body = parseGroundBody(object, line),
                    .color = object.contains("rock")
                        ? parseDecorationVec3(object, "rock", line.sourceName) : defaultGroundRockColor,
                };
                paint.splat = object.value("splat", std::string {});
            } else {
                paint.splat = object.at("splat").get<std::string>();
            }
            definition.groundPaint.push_back(std::move(paint));
        }
    } catch (const Json::exception& error) {
        throw std::runtime_error("Invalid ground JSON in " + line.source + ": " + error.what());
    }
}

// Tile rotations, ground, camera, zoom, lighting, water and character: how the board looks and who
// plays it. Returns whether the line was one of them.
bool readPresentationRecord(const RecordLine& line, Puzzle::Definition& definition)
{
    if (const auto body = line.body(tileRotationPrefix, "Tile rotation")) {
        definition.tileRotations.push_back(parseTileRotation(*body, line.sourceName));
        return true;
    }
    const bool splat = line.text.starts_with(groundSplatPrefix);
    if (const auto body = line.body(splat ? groundSplatPrefix : groundPaintPrefix, "Ground")) {
        readGroundRecord(*body, splat, line, definition);
        return true;
    }
    if (const auto body = line.body(cameraPrefix, "Camera")) {
        if (definition.cameraAngles) {
            throw std::runtime_error(
                "Puzzle contains more than one '@camera' directive: " + line.source);
        }
        definition.cameraAngles = parseCameraAngles(*body, line.sourceName);
        return true;
    }
    if (const auto body = line.body(zoomPrefix, "Zoom")) {
        if (definition.zoom) {
            throw std::runtime_error(
                "Puzzle contains more than one '@zoom' directive: " + line.source);
        }
        definition.zoom = parseZoom(*body, line.sourceName);
        return true;
    }
    if (const auto body = line.body(lightingPrefix, "Lighting")) {
        if (definition.lighting) {
            throw std::runtime_error(
                "Puzzle contains more than one '@lighting' directive: " + line.source);
        }
        definition.lighting = parseLighting(*body, line.sourceName);
        return true;
    }
    if (const auto body = line.body(waterLookPrefix, "Water look")) {
        if (definition.waterLook) {
            throw std::runtime_error(
                "Puzzle contains more than one '@waterlook' directive: " + line.source);
        }
        definition.waterLook = parseWaterLook(*body, line.sourceName);
        return true;
    }
    if (const auto body = line.body(levelPrefix, "Level")) {
        if (definition.levelType != LevelType::Floating ||
            definition.islandBiome != IslandBiome::Woodland) {
            throw std::runtime_error(
                "Puzzle contains more than one '@level' directive: " + line.source);
        }
        const LevelRecord record = parseLevelRecord(*body, line.sourceName);
        definition.levelType = record.type;
        definition.islandBiome = record.islands;
        return true;
    }
    if (const auto body = line.body(islandsPrefix, "Background island")) {
        if (definition.backgroundIslands.islands || definition.backgroundIslands.seed != 0) {
            throw std::runtime_error(
                "Puzzle contains more than one '@islands' directive: " + line.source);
        }
        definition.backgroundIslands = parseBackgroundIslands(*body, line.sourceName);
        return true;
    }
    if (const auto body = line.body(characterPrefix, "Character")) {
        if (definition.character) {
            throw std::runtime_error(
                "Puzzle contains more than one '@character' directive: " + line.source);
        }
        definition.character = authoredCharacterTypeFromName(*body);
        if (!definition.character) {
            std::string expected;
            for (const auto& hero : characterRoster) {
                if (!expected.empty()) expected += ", ";
                expected += "'@character " + std::string(hero.name) + "'";
            }
            throw std::runtime_error("Invalid character metadata; expected " + expected + ": " + line.source);
        }
        return true;
    }
    return false;
}

// Everything that sits on a cell or links cells: lecterns, selectors,
// decorations, devices, portals and link groups. Returns whether the line
// was one of them.
bool readPlacedRecord(
    const RecordLine& line, Puzzle::Definition& definition, CellTiles& legacyLecternDirections,
    std::vector<Puzzle::Elevator>& legacyElevators, CellTiles& pistonDirections)
{
    const std::string_view sourceName = line.sourceName;
    if (const auto body = line.body(lecternPrefix, "Lectern")) {
        std::optional<TileType> legacyDirection;
        definition.lecterns.push_back(parseLectern(*body, sourceName, legacyDirection));
        if (legacyDirection) {
            legacyLecternDirections.emplace_back(definition.lecterns.back().cell, *legacyDirection);
        }
    } else if (const auto selector = line.body(selectorPrefix, "Selector")) {
        definition.selectors.push_back(parseSelector(*selector, sourceName));
    } else if (const auto decoration = line.body(decorationPrefix, "Decoration")) {
        definition.decorations.push_back(parseDecoration(*decoration, sourceName));
    } else if (const auto gate = line.body(gatePrefix, "Gate")) {
        definition.gates.push_back(parseLinkedRecord<Puzzle::Gate>(*gate, sourceName, "Gate"));
    } else if (const auto plate = line.body(platePrefix, "Plate")) {
        definition.plates.push_back(parsePlate(*plate, sourceName));
    } else if (const auto fence = line.body(fencePrefix, "Fence")) {
        definition.fences.push_back(parseFence(*fence, sourceName));
    } else if (const auto rotator = line.body(rotatorPrefix, "Rotator")) {
        definition.rotators.push_back(
            parseLinkedRecord<Puzzle::Rotator>(*rotator, sourceName, "Rotator"));
    } else if (const auto piston = line.body(pistonPrefix, "Piston")) {
        const auto record = parseLinkedRecord<Puzzle::Piston>(*piston, sourceName, "Piston");
        const Json object = Json::parse(*piston);
        const auto direction = object.find("direction");
        constexpr std::array<std::string_view, 4> names { "north", "east", "south", "west" };
        if (direction == object.end() || !direction->is_string()) {
            throw std::runtime_error("Piston 'direction' must be north, east, south or west: " + line.source);
        }
        const auto found = std::ranges::find(names, direction->get<std::string>());
        if (found == names.end()) {
            throw std::runtime_error("Piston 'direction' must be north, east, south or west: " + line.source);
        }
        pistonDirections.emplace_back(record.cell, static_cast<TileType>(
            static_cast<uint32_t>(TileType::PistonNorth) + static_cast<uint32_t>(found - names.begin())));
        definition.pistons.push_back(record);
    } else if (const auto lockPlate = line.body(lockPlatePrefix, "LockPlate")) {
        definition.lockPlates.push_back(
            parseLinkedRecord<Puzzle::LockPlate>(*lockPlate, sourceName, "LockPlate"));
    } else if (const auto elevator = line.body(elevatorPrefix, "Elevator")) {
        bool legacy = false;
        auto record = parseLinkedRecord<Puzzle::Elevator>(*elevator, sourceName, "Elevator", &legacy);
        (legacy ? legacyElevators : definition.elevators).push_back(std::move(record));
    } else if (const auto minecart = line.body(minecartPrefix, "Minecart")) {
        definition.minecarts.push_back(
            parseLinkedRecord<Puzzle::Minecart>(*minecart, sourceName, "Minecart"));
    } else if (const auto portal = line.body(portalPrefix, "Portal")) {
        definition.portals.push_back(parsePortal(*portal, sourceName));
    } else if (const auto objectLink = line.body(objectLinkPrefix, "Object link")) {
        definition.objectLinks.push_back(parseObjectLink(*objectLink, sourceName));
    } else if (const auto linkColor = line.body(linkColorPrefix, "Link color")) {
        definition.linkColors.push_back(parseLinkColor(*linkColor, sourceName));
    } else if (const auto linkGroupName = line.body(linkGroupNamePrefix, "Link group name")) {
        definition.linkGroupNames.push_back(parseLinkGroupName(*linkGroupName, sourceName));
    } else {
        return false;
    }
    return true;
}

bool readWaterRecord(const RecordLine& line, Puzzle::Definition& definition)
{
    if (!line.body(waterPrefix, "Water")) return false;
    const std::optional<uint32_t> waterLayer = parseWaterHeader(line.text);
    if (!waterLayer) {
        throw std::runtime_error(
            "Invalid water layer metadata; expected '@water N': " + line.source);
    }
    if (definition.waterLayer) {
        throw std::runtime_error(
            "Puzzle contains more than one '@water' directive: " + line.source);
    }
    definition.waterLayer = waterLayer;
    return true;
}

void requireCompleteLayers(const Puzzle::Definition& definition, const std::string& source)
{
    if (definition.layers.empty()) {
        throw std::runtime_error("Puzzle contains no layers: " + source);
    }
    if (std::ranges::any_of(
            definition.layers,
            [](const std::vector<std::string>& layer) {
                return layer.empty();
            })) {
        throw std::runtime_error("Every layer must contain at least one row: " + source);
    }
    if (definition.waterLayer &&
        *definition.waterLayer >= definition.layers.size()) {
        throw std::runtime_error(
            "Water layer must refer to an existing layer: " + source);
    }
}

void canonicalizeSelectors(Puzzle::Definition& definition, std::string_view sourceName)
{
    const std::string source(sourceName);
    std::ranges::sort(
        definition.selectors, {}, &Puzzle::PuzzleSelector::id);
    for (size_t i = 0; i < definition.selectors.size(); ++i) {
        const Puzzle::PuzzleSelector& selector = definition.selectors[i];
        validateSelectorRecord(selector, sourceName);
        if (i > 0 && definition.selectors[i - 1].id == selector.id) {
            throw std::runtime_error(
                "Puzzle contains duplicate selector id " +
                std::to_string(selector.id) + ": " + source);
        }
        for (size_t j = 0; j < i; ++j) {
            if (definition.selectors[j].cell == selector.cell) {
                throw std::runtime_error(
                    "Puzzle contains more than one selector at cell " +
                    std::to_string(selector.cell.x) + "," +
                    std::to_string(selector.cell.y) + "," +
                    std::to_string(selector.cell.z) + ": " + source);
            }
        }
    }
}

// Accept files saved by the earlier metadata-based direction picker.
// Directional grid tiles are authoritative; only the legacy T is converted.
void applyLegacyLecternDirections(
    Puzzle::Definition& definition, const CellTiles& directions, const std::string& source)
{
    for (const auto& [cell, direction] : directions) {
        if (!definitionContains(definition, cell)) {
            throw std::runtime_error("Lectern metadata must reference a Lectern tile: " + source);
        }
        char& tile = definition.layers[cell.z][cell.y][cell.x];
        if (tile == tileTypeToChar(TileType::LecternSouth)) {
            tile = tileTypeToChar(direction);
        }
    }
}

// Legacy lifts were solid blocks. Their passengers and landing surfaces
// were one layer higher than the stored stops. Convert only in memory, so
// opening a draft cannot rewrite the original file.
void upgradeLegacyElevators(Puzzle::Definition& board,
    const std::vector<Puzzle::Elevator>& oldLifts, const std::string& source)
{
    if (oldLifts.empty()) return;
    const int depth = static_cast<int>(board.layers.size());
    int width = 0, height = 0;
    for (const auto& layer : board.layers) {
        height = std::max(height, static_cast<int>(layer.size()));
        for (const auto& row : layer) width = std::max(width, static_cast<int>(row.size()));
    }
    const auto tileAt = [&](GridPosition3 cell) {
        if (!definitionContains(board, cell)) return TileType::Air;
        return charToTileType(board.layers[cell.z][cell.y][cell.x]).value_or(TileType::Wall);
    };
    const auto ensureLayer = [&](int z) {
        while (std::cmp_greater_equal(z, board.layers.size()))
            board.layers.emplace_back(height, std::string(width, ' '));
    };
    const auto writeTile = [&](GridPosition3 cell, TileType type) {
        auto& rows = board.layers[cell.z];
        if (std::cmp_greater_equal(cell.y, rows.size())) rows.resize(cell.y + 1, " ");
        auto& row = rows[cell.y];
        if (std::cmp_greater_equal(cell.x, row.size())) row.resize(cell.x + 1, ' ');
        row[cell.x] = tileTypeToChar(type);
    };

    for (const auto& old : oldLifts) {
        const GridPosition3 base = old.cell;
        if (tileAt(base) != TileType::Elevator) {
            throw std::runtime_error("Elevator metadata cell must contain an Elevator tile: " + source);
        }
        GridPosition3 start { base.x, base.y, base.z + 1 };
        const TileType occupant = tileAt(start);
        const bool freeSurface = std::ranges::find(board.plates, start, &Puzzle::Plate::cell)
            == board.plates.end();
        // Never replace a second surface, scenery or a blocked ceiling.
        const bool raise = freeSurface &&
            (occupant == TileType::Air || tileTypeCanCoverSurface(occupant, TileType::Elevator));
        if (!raise) start = base;
        std::vector<int> destinations;
        for (const int stop : old.levels) {
            if (stop < 0 || stop >= depth) {
                throw std::runtime_error("Elevator stop levels must refer to existing layers: " + source);
            }
            const int landing = stop + (raise ? 1 : 0);
            if (landing != start.z && std::ranges::find(destinations, landing) == destinations.end())
                destinations.push_back(landing);
        }
        if (destinations.empty()) {
            // An unconfigured old lift needs a second stop. Prefer the
            // layer above, or descend if a ceiling prevents that.
            const bool ceiling = tileAt({ start.x, start.y, start.z + 1 }) != TileType::Air;
            destinations.push_back(ceiling && start.z > 0 ? start.z - 1 : start.z + 1);
        }
        ensureLayer(std::max(start.z, std::ranges::max(destinations)));
        if (raise) {
            // Continue the surrounding floor only below the shaft. A
            // descending lift needs that cell to remain open.
            TileType floor = TileType::Air;
            if (destinations.front() > start.z) {
                for (GridPosition offset : std::array { GridPosition { -1, 0 }, GridPosition { 1, 0 },
                         GridPosition { 0, -1 }, GridPosition { 0, 1 } }) {
                    const auto adjacent = tileAt({ base.x + offset.x, base.y + offset.y, base.z });
                    if (tileTypeIsGround(adjacent)) {
                        floor = adjacent;
                        break;
                    }
                }
            }
            writeTile(base, floor);
            if (occupant == TileType::Air) writeTile(start, TileType::Elevator);
            else board.plates.push_back({ start, TileType::Elevator });
            if (floor == TileType::Air) {
                for (auto& rotation : board.tileRotations)
                    if (rotation.cell == base) rotation.cell = start;
            }
        }
        board.elevators.push_back({ .cell = start, .color = old.color,
            .levels = { start.z, destinations.front() } });

        // Split additional stops into two-stop lifts serving the original
        // landing. Choose the nearest clear column, preferring north on a
        // tie. If the board is full, use a new column at the right edge.
        for (std::size_t n = 1; n < destinations.size(); ++n) {
            const int target = destinations[n];
            GridPosition3 extra { width, start.y, target };
            int best = std::numeric_limits<int>::max();
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    const int distance = std::abs(x - start.x) + std::abs(y - start.y);
                    if (distance == 0 || distance >= best) continue;
                    const auto sharesColumn = [x, y](const Puzzle::Elevator& lift) {
                        return lift.cell.x == x && lift.cell.y == y;
                    };
                    if (std::ranges::any_of(board.elevators, sharesColumn) ||
                        std::ranges::any_of(oldLifts, sharesColumn)) continue;
                    bool clear = true;
                    for (int z = std::min(start.z, target); z <= std::max(start.z, target); ++z) {
                        if (tileAt({ x, y, z }) != TileType::Air ||
                            board.waterLayer == static_cast<uint32_t>(z)) {
                            clear = false;
                            break;
                        }
                    }
                    if (clear) {
                        extra = { x, y, target };
                        best = distance;
                    }
                }
            }
            if (extra.x == width) ++width;
            writeTile(extra, TileType::Elevator);
            board.elevators.push_back({ .cell = extra, .color = old.color,
                .levels = { start.z, target } });
        }
    }
}

// An enemy gate is a Gate tile on disk with a flag on its record.
void markEnemyGates(Puzzle::Definition& definition, const std::string& source)
{
    for (const Puzzle::Gate& gate : definition.gates) {
        if (!gate.enemyGate) continue;
        const auto cell = gate.cell;
        if (!definitionContains(definition, cell) ||
            !tileTypeIsGate(charToTileType(definition.layers[cell.z][cell.y][cell.x]).value_or(TileType::Air))) {
            throw std::runtime_error("Enemy gate metadata requires a Gate tile inside the board: " + source);
        }
        definition.layers[cell.z][cell.y][cell.x] = tileTypeToChar(TileType::EnemyGate);
    }
}

// Boards used to have a decorative block: a solid-looking tile that nothing
// could stand on and that the camera did not frame, which was how a level got
// scenery around its edges. Such a tile is now ground. When that would change
// what is framed, the board keeps the frame it had.
void replaceDecorativeBlocks(Puzzle::Definition& definition)
{
    const auto before = definition.zoom ? definition.zoom : Puzzle::automaticZoom(definition);
    bool replaced = false;
    for (auto& layer : definition.layers) {
        for (std::string& row : layer) {
            for (char& token : row) {
                if (token != placeholderToken) continue;
                token = tileTypeToChar(TileType::Ground);
                replaced = true;
            }
        }
    }
    if (replaced && before != Puzzle::automaticZoom(definition)) definition.zoom = before;
}

Puzzle::Definition parseBoard(
    const std::vector<std::string>& lines,
    std::string_view sourceName)
{
    const std::string source(sourceName);
    if (lines.empty()) {
        throw std::runtime_error("Puzzle is empty: " + source);
    }
    // Hero and crystal records are taken out first; each of these parses the
    // remaining lines through this function again.
    if (std::ranges::any_of(lines, namedHeroForLine)) {
        return parseWithNamedHeroes(lines, sourceName);
    }
    if (std::ranges::any_of(lines, isCrystalLine)) {
        return parseWithCrystals(lines, sourceName);
    }
    if (std::ranges::any_of(lines, isGemPieceLine)) {
        return parseWithGemPieces(lines, sourceName);
    }
    if (std::ranges::any_of(lines, isPowerupLine)) {
        return parseWithPowerups(lines, sourceName);
    }
    if (std::ranges::any_of(lines, isBeamEmitterLine)) {
        return parseWithBeamEmitters(lines, sourceName);
    }
    if (std::ranges::any_of(lines, isPlainMirrorLine)) {
        return parseWithPlainMirrors(lines, sourceName);
    }
    const bool layered = std::ranges::any_of(lines, [](const std::string& line) {
        return line.starts_with(layerPrefix);
    });
    if (!layered) {
        if (std::ranges::any_of(lines, needsLayerSections)) {
            throw std::runtime_error(
                "Puzzle metadata requires explicit '@layer 0' sections: " + source);
        }
        return { .layers = { lines } };
    }

    Puzzle::Definition definition;
    CellTiles legacyLecternDirections;
    CellTiles pistonDirections;
    std::vector<Puzzle::Elevator> legacyElevators;
    std::vector<GridPosition3> crumblingFloors;
    for (const std::string& text : lines) {
        const RecordLine line {
            .text = text,
            .sourceName = sourceName,
            .source = source,
            .layersStarted = !definition.layers.empty(),
        };
        if (readPresentationRecord(line, definition) ||
            readPlacedRecord(line, definition, legacyLecternDirections, legacyElevators, pistonDirections) ||
            readWaterRecord(line, definition)) {
            continue;
        }
        if (const auto body = line.body(crumblePrefix, "Crumbling floor")) {
            try {
                const Json object = Json::parse(*body);
                crumblingFloors.push_back(parseLinkedCell(
                    object.at("cell"), "cell", sourceName, "Crumbling floor"));
            } catch (const Json::exception& error) {
                throw std::runtime_error("Invalid crumbling floor in " + source + ": " + error.what());
            }
            continue;
        }
        if (text.starts_with(layerPrefix)) {
            const std::optional<uint32_t> layer = parseLayerHeader(text);
            if (!layer || *layer != definition.layers.size()) {
                throw std::runtime_error(
                    "Layer headers must be sequential, starting with '@layer 0': " + source);
            }
            definition.layers.emplace_back();
            continue;
        }
        if (text.empty()) {
            continue;
        }
        if (!line.layersStarted) {
            throw std::runtime_error("Puzzle data appears before '@layer 0': " + source);
        }
        definition.layers.back().push_back(text);
    }

    requireCompleteLayers(definition, source);
    for (const auto& [cell, tile] : pistonDirections) {
        if (!definitionContains(definition, cell) ||
            definition.layers[cell.z][cell.y][cell.x] != placeholderToken) {
            throw std::runtime_error("Piston requires a 'D' placeholder inside the board: " + source);
        }
        definition.layers[cell.z][cell.y][cell.x] = tileTypeToChar(tile);
    }
    // Each record replaces one plain ground symbol. Converting it immediately
    // also rejects a second record for the same cell.
    for (const auto cell : crumblingFloors) {
        if (!definitionContains(definition, cell) ||
            definition.layers[cell.z][cell.y][cell.x] != tileTypeToChar(TileType::Ground)) {
            throw std::runtime_error("Crumbling floor requires a '.' ground tile inside the board: " + source);
        }
        definition.layers[cell.z][cell.y][cell.x] = tileTypeToChar(TileType::CrumblingFloor);
    }
    canonicalizeSelectors(definition, sourceName);
    applyLegacyLecternDirections(definition, legacyLecternDirections, source);
    upgradeLegacyElevators(definition, legacyElevators, source);

    canonicalizeLinkedRecords(definition.gates, sourceName, "Gate");
    markEnemyGates(definition, source);
    canonicalizeLinkedRecords(definition.rotators, sourceName, "Rotator");
    canonicalizeLinkedRecords(definition.pistons, sourceName, "Piston");
    canonicalizeLinkedRecords(definition.lockPlates, sourceName, "LockPlate");
    canonicalizeLinkedRecords(definition.elevators, sourceName, "Elevator");
    canonicalizeLinkedRecords(definition.minecarts, sourceName, "Minecart");
    canonicalizeObjectLinks(definition.objectLinks, sourceName);
    canonicalizeObjectLinks(definition.portals, sourceName);
    canonicalizePlates(definition.plates, sourceName);
    canonicalizeFences(definition.fences, definition, sourceName);
    canonicalizeLinkColors(definition.linkColors, sourceName);
    canonicalizeLinkGroupNames(definition.linkGroupNames, sourceName);
    Puzzle::validateGroundSplats(definition, sourceName);
    validateTileRotations(definition, sourceName);
    std::ranges::sort(definition.tileRotations, {}, [](const Puzzle::TileRotation& rotation) {
        return std::array { rotation.cell.z, rotation.cell.y, rotation.cell.x };
    });

    return definition;
}

} // namespace

Puzzle::Definition Puzzle::parseDefinition(
    const std::vector<std::string>& lines,
    std::string_view sourceName)
{
    Definition definition = parseBoard(lines, sourceName);
    replaceDecorativeBlocks(definition);
    return definition;
}

std::optional<BoardZoom> Puzzle::automaticZoom(const Definition& definition)
{
    std::optional<BoardZoom> zoom;
    const auto include = [&zoom](GridPosition3 cell) {
        if (!zoom) zoom = BoardZoom { .cell = cell };
        zoom->include(cell);
    };
    for (std::size_t z = 0; z < definition.layers.size(); ++z) {
        for (std::size_t y = 0; y < definition.layers[z].size(); ++y) {
            const std::string& row = definition.layers[z][y];
            for (std::size_t x = 0; x < row.size(); ++x) {
                if (tileTypeAffectsCameraFit(charToTileType(row[x]).value_or(TileType::Air))) {
                    include({ static_cast<int>(x), static_cast<int>(y), static_cast<int>(z) });
                }
            }
        }
    }
    for (const Fence& fence : definition.fences) include(fence.cell);
    for (const Elevator& elevator : definition.elevators) {
        for (const int level : elevator.levels) {
            include({ elevator.cell.x, elevator.cell.y, level });
        }
    }
    return zoom;
}

Puzzle::LayerRows Puzzle::parseLayerRows(
    const std::vector<std::string>& lines,
    std::string_view sourceName)
{
    return parseDefinition(lines, sourceName).layers;
}

std::vector<std::string> Puzzle::serializeDefinition(
    const Definition& definition)
{
    Definition disk = definition;
    std::vector<std::string> pistonRecords;
    canonicalizeLinkedRecords(disk.pistons, "serialized puzzle", "Piston");
    for (const Piston& piston : disk.pistons) {
        if (!definitionContains(definition, piston.cell)) {
            throw std::runtime_error("Piston metadata cell is outside the board: serialized puzzle");
        }
        char& token = disk.layers[piston.cell.z][piston.cell.y][piston.cell.x];
        const auto turns = pistonOrientationQuarterTurns(charToTileType(token).value_or(TileType::Air));
        if (!turns) {
            throw std::runtime_error("Piston metadata cell must contain a Piston tile: serialized puzzle");
        }
        Json object = Json::parse(serializeLinkedRecord(piston, "", "Piston"));
        constexpr std::array<std::string_view, 4> names { "north", "east", "south", "west" };
        object["direction"] = names[*turns];
        pistonRecords.push_back(std::string(pistonPrefix) + object.dump());
        token = placeholderToken;
    }
    disk.pistons.clear();
    std::vector<std::string> namedHeroes;
    std::vector<std::string> crystals;
    std::vector<std::string> gemPieces;
    std::vector<std::string> crumblingFloors;
    std::vector<std::string> powerups;
    std::vector<std::string> beamEmitters;
    std::vector<std::string> plainMirrors;
    bool convertedEnemyGates = false;
    for (std::size_t z = 0; z < disk.layers.size(); ++z) {
        for (std::size_t y = 0; y < disk.layers[z].size(); ++y) {
            for (std::size_t x = 0; x < disk.layers[z][y].size(); ++x) {
                char& token = disk.layers[z][y][x];
                const auto type = charToTileType(token).value_or(TileType::Air);
                if (tileTypeIsPiston(type)) {
                    throw std::runtime_error("Every Piston tile requires an '@piston' metadata record: serialized puzzle");
                }
                if (type == TileType::CrumblingFloor) {
                    const Json object { { "cell", { x, y, z } } };
                    crumblingFloors.push_back(std::string(crumblePrefix) + object.dump());
                    token = tileTypeToChar(TileType::Ground);
                    continue;
                }
                if (tileTypeIsFence(type)) {
                    // Internal row tokens are convenient for generated puzzles.
                    // On disk the edge always has its own printable record.
                    disk.fences.push_back({ { static_cast<int>(x), static_cast<int>(y),
                        static_cast<int>(z) }, type });
                    token = tileTypeToChar(TileType::Air);
                    continue;
                }
                if (type == TileType::EnemyGate) {
                    token = tileTypeToChar(TileType::Gate);
                    convertedEnemyGates = true;
                    continue;
                }
                if (needsNamedHeroToken(token) &&
                    (tileTypeIsPlayerStart(type) || tileTypeIsWardrobe(type))) {
                    const bool wardrobe = tileTypeIsWardrobe(type);
                    const auto hero = wardrobeCharacterForTile(type)
                        .value_or(characterForStartTile(type));
                    Json object { { "cell", { x, y, z } }, { "wardrobe", wardrobe } };
                    namedHeroes.push_back("@" + std::string(characterTypeName(hero)) + " " + object.dump());
                    token = tileTypeToChar(wardrobe ? TileType::WardrobeLorekeeper : TileType::Player);
                    continue;
                }
                if (const auto beam = beamColorForTile(type)) {
                    Json object { { "cell", { x, y, z } }, { "color", beamColorName(*beam) } };
                    beamEmitters.push_back("@beam " + object.dump());
                    token = tileTypeToChar(static_cast<TileType>(
                        static_cast<uint32_t>(TileType::TurretNorth) +
                        *beamEmitterOrientationQuarterTurns(type)));
                    continue;
                }
                if (tileTypeIsPlainMirror(type)) {
                    Json object { { "cell", { x, y, z } }, { "kind", "plain" } };
                    plainMirrors.push_back("@mirror " + object.dump());
                    token = tileTypeToChar(magicMirrorTileFor(type));
                    continue;
                }
                if (type == TileType::Gem || type == TileType::GemReceiver) {
                    Json object { { "cell", { x, y, z } } };
                    const bool receiver = type == TileType::GemReceiver;
                    gemPieces.push_back(std::string(receiver ? "@gemreceiver " : "@gem ") + object.dump());
                    token = tileTypeToChar(receiver ? TileType::PressurePlate : TileType::Rock);
                    continue;
                }
                if (const auto* powerup = powerupDefinition(type)) {
                    powerups.push_back(serializePowerup(*powerup, { x, y, z }));
                    token = placeholderToken;
                    continue;
                }
                if (!tileTypeIsCrystal(type)) continue;
                const bool skipping = type == TileType::SkippingCrystal;
                Json object { { "cell", { x, y, z } }, { "skipping", skipping } };
                crystals.push_back("@crystal " + object.dump());
                token = tileTypeToChar(skipping ? TileType::RoundRock : TileType::Rock);
            }
        }
    }
    if (!pistonRecords.empty() || convertedEnemyGates || disk.fences.size() != definition.fences.size() ||
        !crystals.empty() || !namedHeroes.empty() || !crumblingFloors.empty() ||
        !beamEmitters.empty() || !plainMirrors.empty() || !gemPieces.empty() || !powerups.empty()) {
        // A '.' placeholder would otherwise make the slab look paintable.
        if (!crumblingFloors.empty() && !definition.groundPaint.empty()) {
            validateGroundSplats(definition, "serialized puzzle");
        }
        auto lines = serializeDefinition(disk);
        if (disk.layers.size() == 1 && std::ranges::none_of(lines,
                [](const std::string& line) { return line.starts_with(layerPrefix); }))
            lines.insert(lines.begin(), "@layer 0");
        lines.insert(lines.begin(), plainMirrors.begin(), plainMirrors.end());
        lines.insert(lines.begin(), pistonRecords.begin(), pistonRecords.end());
        lines.insert(lines.begin(), beamEmitters.begin(), beamEmitters.end());
        lines.insert(lines.begin(), crystals.begin(), crystals.end());
        lines.insert(lines.begin(), gemPieces.begin(), gemPieces.end());
        lines.insert(lines.begin(), crumblingFloors.begin(), crumblingFloors.end());
        lines.insert(lines.begin(), powerups.begin(), powerups.end());
        lines.insert(lines.begin(), namedHeroes.begin(), namedHeroes.end());
        return lines;
    }
    validateGroundSplats(definition, "serialized puzzle");
    validateTileRotations(definition, "serialized puzzle");
    if (definition.layers.size() == 1 && !definition.character &&
        !definition.waterLayer && !definition.cameraAngles && !definition.zoom && !definition.lighting &&
        !definition.waterLook && definition.levelType == LevelType::Floating &&
        definition.islandBiome == IslandBiome::Woodland && !definition.backgroundIslands.islands &&
        definition.decorations.empty() &&
        definition.selectors.empty() && definition.lecterns.empty() && definition.gates.empty() &&
        definition.rotators.empty() && definition.pistons.empty() && definition.lockPlates.empty() &&
        definition.elevators.empty() &&
        definition.minecarts.empty() && definition.objectLinks.empty() &&
        definition.portals.empty() && definition.linkColors.empty() &&
        definition.linkGroupNames.empty() &&
        definition.plates.empty() && definition.fences.empty() && definition.groundSplats.empty() &&
        definition.groundPaint.empty() && definition.tileRotations.empty()) {
        return definition.layers.front();
    }

    std::vector<std::string> lines;
    for (const GroundSplat& splat : definition.groundSplats) {
        Json object {
            { "name", splat.name }, { "base", splat.base },
            { "detail", splat.detail }, { "mask", splat.mask },
            { "color", { splat.color.x, splat.color.y, splat.color.z } },
        };
        if (!splat.texture2.empty()) object["texture2"] = splat.texture2;
        if (!splat.texture3.empty()) object["texture3"] = splat.texture3;
        if (splat.paintedMask) object["maskPng"] = splat.paintedMask.pngHex();
        if (splat.body != GroundBodySet::Classic) object["body"] = groundBodySetKey(splat.body);
        if (splat.rockColor != defaultGroundRockColor) {
            object["rock"] = { splat.rockColor.x, splat.rockColor.y, splat.rockColor.z };
        }
        lines.push_back(std::string(groundSplatPrefix) + object.dump());
    }
    std::vector<GroundPaint> paint = definition.groundPaint;
    std::ranges::sort(paint, [](const GroundPaint& a, const GroundPaint& b) {
        if (a.cell.z != b.cell.z) return a.cell.z < b.cell.z;
        if (a.cell.y != b.cell.y) return a.cell.y < b.cell.y;
        return a.cell.x < b.cell.x;
    });
    for (const GroundPaint& tile : paint) {
        Json object { { "cell", { tile.cell.x, tile.cell.y, tile.cell.z } } };
        if (!tile.splat.empty()) object["splat"] = tile.splat;
        if (tile.rock) {
            object["body"] = groundBodySetKey(tile.rock->body);
            if (tile.rock->color != defaultGroundRockColor) {
                object["rock"] = { tile.rock->color.x, tile.rock->color.y, tile.rock->color.z };
            }
        }
        lines.push_back(std::string(groundPaintPrefix) + object.dump());
    }
    std::vector<TileRotation> tileRotations = definition.tileRotations;
    std::ranges::sort(tileRotations, {}, [](const TileRotation& rotation) {
        return std::array { rotation.cell.z, rotation.cell.y, rotation.cell.x };
    });
    for (const TileRotation& rotation : tileRotations) {
        const Json object {
            { "cell", { rotation.cell.x, rotation.cell.y, rotation.cell.z } },
            { "quarterTurns", rotation.quarterTurns },
        };
        lines.push_back(std::string(tileRotationPrefix) + object.dump());
    }
    if (definition.cameraAngles) {
        validateCameraAngles(*definition.cameraAngles, "serialized puzzle");
        const Json object {
            { "pitch", definition.cameraAngles->pitchDegrees },
            { "yaw", definition.cameraAngles->yawDegrees },
        };
        lines.push_back(std::string(cameraPrefix) + object.dump());
    }
    if (definition.zoom) {
        validateZoom(*definition.zoom, "serialized puzzle");
        const BoardZoom& zoom = *definition.zoom;
        Json object {
            { "cell", { zoom.cell.x, zoom.cell.y, zoom.cell.z } },
            { "size", { zoom.width, zoom.height, zoom.depth } },
        };
        if (zoom.scale != 1.0f) object["scale"] = zoom.scale;
        lines.push_back(std::string(zoomPrefix) + object.dump());
    }
    if (definition.lighting) {
        validateLighting(*definition.lighting, "serialized puzzle");
        Json object {
            { "azimuth", definition.lighting->sunAzimuthDegrees },
            { "tilt", definition.lighting->sunTiltDegrees },
            { "mood", lightingMoodId(definition.lighting->mood) },
        };
        if (definition.lighting->customMood)
            object["customMood"] = *definition.lighting->customMood;
        lines.push_back(std::string(lightingPrefix) + object.dump());
    }
    if (definition.waterLook) {
        validateWaterLook(*definition.waterLook, "serialized puzzle");
        const Vec3 color = definition.waterLook->color;
        Json object {
            { "color", { color.x, color.y, color.z } },
            { "clarity", definition.waterLook->clarity },
        };
        if (definition.waterLook->depth != BoardWater::defaultDepth) {
            object["depth"] = definition.waterLook->depth;
        }
        lines.push_back(std::string(waterLookPrefix) + object.dump());
    }
    if (definition.levelType != LevelType::Floating ||
        definition.islandBiome != IslandBiome::Woodland) {
        Json object { { "type", levelTypeName(definition.levelType) } };
        if (definition.islandBiome != IslandBiome::Woodland) {
            object["islands"] = islandBiomeName(definition.islandBiome);
        }
        lines.push_back(std::string(levelPrefix) + object.dump());
    }
    // Only a Floating level has islands, and only once it has been baked.
    if (definition.levelType == LevelType::Floating && definition.backgroundIslands.islands) {
        validateBackgroundIslands(definition.backgroundIslands, "serialized puzzle");
        Json placed = Json::array();
        for (const BackgroundIsland& island : *definition.backgroundIslands.islands) {
            Json entry {
                { "at", { island.position.x, island.position.y, island.position.z } },
                { "turn", island.yawDegrees },
                { "scale", island.scale },
                { "kind", island.kind },
                { "key", island.key },
            };
            if (island.farCopy) entry["far"] = true;
            placed.push_back(std::move(entry));
        }
        const Json object {
            { "seed", definition.backgroundIslands.seed },
            { "placed", std::move(placed) },
        };
        lines.push_back(std::string(islandsPrefix) + object.dump());
    }
    if (definition.character) {
        lines.push_back(
            std::string(characterPrefix) +
            std::string(characterTypeName(*definition.character)));
    }
    if (definition.waterLayer) {
        lines.push_back(
            std::string(waterPrefix) +
            std::to_string(*definition.waterLayer));
    }
    std::vector<Lectern> lecterns = definition.lecterns;
    std::ranges::sort(lecterns, {}, [](const Lectern& lectern) {
        return std::array { lectern.cell.z, lectern.cell.y, lectern.cell.x };
    });
    for (const Lectern& lectern : lecterns) {
        const Json object {
            { "cell", { lectern.cell.x, lectern.cell.y, lectern.cell.z } },
            { "text", lectern.text },
        };
        lines.push_back(std::string(lecternPrefix) + object.dump());
    }
    std::vector<PuzzleSelector> selectors = definition.selectors;
    std::ranges::sort(selectors, {}, &PuzzleSelector::id);
    for (const PuzzleSelector& selector : selectors) {
        lines.push_back(serializeSelector(selector));
    }
    std::vector<Gate> gates = definition.gates;
    std::ranges::sort(gates, {}, [](const Gate& gate) {
        return std::array { gate.cell.z, gate.cell.y, gate.cell.x };
    });
    for (const Gate& gate : gates) {
        lines.push_back(serializeLinkedRecord(gate, gatePrefix, "Gate"));
    }
    std::vector<Rotator> rotators = definition.rotators;
    std::ranges::sort(rotators, {}, [](const Rotator& rotator) {
        return std::array { rotator.cell.z, rotator.cell.y, rotator.cell.x };
    });
    for (const Rotator& rotator : rotators) {
        lines.push_back(
            serializeLinkedRecord(rotator, rotatorPrefix, "Rotator"));
    }
    std::vector<LockPlate> lockPlates = definition.lockPlates;
    std::ranges::sort(lockPlates, {}, [](const LockPlate& lockPlate) {
        return std::array { lockPlate.cell.z, lockPlate.cell.y, lockPlate.cell.x };
    });
    for (const LockPlate& lockPlate : lockPlates) {
        lines.push_back(
            serializeLinkedRecord(lockPlate, lockPlatePrefix, "LockPlate"));
    }
    std::vector<Elevator> elevators = definition.elevators;
    std::ranges::sort(elevators, {}, [](const Elevator& elevator) {
        return std::array { elevator.cell.z, elevator.cell.y, elevator.cell.x };
    });
    for (const Elevator& elevator : elevators) {
        lines.push_back(
            serializeLinkedRecord(elevator, elevatorPrefix, "Elevator"));
    }
    std::vector<Minecart> minecarts = definition.minecarts;
    std::ranges::sort(minecarts, {}, [](const Minecart& minecart) {
        return std::array { minecart.cell.z, minecart.cell.y, minecart.cell.x };
    });
    for (const Minecart& minecart : minecarts) {
        lines.push_back(
            serializeLinkedRecord(minecart, minecartPrefix, "Minecart"));
    }
    std::vector<Portal> portals = definition.portals;
    canonicalizeObjectLinks(portals, "serialized puzzle");
    for (const Portal& portal : portals) {
        Json object {
            { "cell", { portal.cell.x, portal.cell.y, portal.cell.z } },
            { "color", { portal.color.x, portal.color.y, portal.color.z } },
        };
        if (portal.overworldPair != 0) object["overworldPair"] = portal.overworldPair;
        lines.push_back(std::string(portalPrefix) + object.dump());
    }
    std::vector<ObjectLink> objectLinks = definition.objectLinks;
    canonicalizeObjectLinks(objectLinks, "serialized puzzle");
    for (const ObjectLink& objectLink : objectLinks) {
        lines.push_back(serializeObjectLink(objectLink));
    }
    std::vector<Plate> plates = definition.plates;
    std::ranges::sort(plates, {}, [](const Plate& plate) {
        return std::array { plate.cell.z, plate.cell.y, plate.cell.x };
    });
    for (const Plate& plate : plates) {
        lines.push_back(serializePlate(plate));
    }
    canonicalizeFences(disk.fences, definition, "serialized puzzle");
    for (const Fence& fence : disk.fences) {
        const Json object {
            { "cell", { fence.cell.x, fence.cell.y, fence.cell.z } },
            { "edge", fenceEdges[static_cast<std::size_t>(fence.tile) -
                static_cast<std::size_t>(TileType::FenceNorth)] },
        };
        lines.push_back(std::string(fencePrefix) + object.dump());
    }
    std::vector<LinkColor> linkColors = definition.linkColors;
    canonicalizeLinkColors(linkColors, "serialized puzzle");
    for (const LinkColor& record : linkColors) {
        lines.push_back(serializeLinkColor(record));
    }
    std::vector<LinkGroupName> linkGroupNames = definition.linkGroupNames;
    canonicalizeLinkGroupNames(linkGroupNames, "serialized puzzle");
    for (const auto& record : linkGroupNames) {
        Json object {
            { "color", { record.color.x, record.color.y, record.color.z } },
            { "name", record.name },
        };
        if (record.kind == LinkGroupKind::Object) {
            object["kind"] = "object";
        }
        lines.push_back(std::string(linkGroupNamePrefix) + object.dump());
    }
    for (const Decoration& decoration : definition.decorations) {
        lines.push_back(serializeDecoration(decoration));
    }
    if (!lines.empty()) {
        lines.emplace_back();
    }
    for (size_t layer = 0; layer < definition.layers.size(); ++layer) {
        if (layer > 0) {
            lines.emplace_back();
        }
        lines.push_back(std::string(layerPrefix) + std::to_string(layer));
        lines.insert(
            lines.end(),
            definition.layers[layer].begin(),
            definition.layers[layer].end());
    }
    return lines;
}

std::vector<std::string> Puzzle::serializeLayerRows(const LayerRows& layers)
{
    return serializeDefinition({ .layers = layers });
}

Puzzle Puzzle::loadFromLines(const std::vector<std::string>& lines, std::string_view sourceName)
{
    return loadFromDefinition(parseDefinition(lines, sourceName), sourceName);
}

Puzzle Puzzle::loadFromDefinition(
    const Definition& definition,
    std::string_view sourceName)
{
    if (definition.cameraAngles) {
        validateCameraAngles(*definition.cameraAngles, sourceName);
    }
    if (definition.zoom) {
        validateZoom(*definition.zoom, sourceName);
    }
    if (definition.lighting) {
        validateLighting(*definition.lighting, sourceName);
    }
    if (definition.waterLook) {
        validateWaterLook(*definition.waterLook, sourceName);
    }
    Puzzle puzzle = loadFromLayers(
        definition.layers,
        sourceName,
        definition.waterLayer,
        definition.decorations,
        definition.selectors,
        definition.gates,
        definition.rotators,
        definition.plates,
        definition.character.value_or(CharacterType::Rogue),
        definition.elevators,
        definition.minecarts,
        definition.objectLinks,
        definition.portals,
        definition.lockPlates,
        definition.lecterns,
        definition.pistons);
    puzzle.cameraAngles_ = definition.cameraAngles;
    puzzle.zoom_ = definition.zoom;
    puzzle.lighting_ = definition.lighting;
    puzzle.waterLook_ = definition.waterLook;
    puzzle.levelType_ = definition.levelType;
    puzzle.islandBiome_ = definition.islandBiome;
    validateBackgroundIslands(definition.backgroundIslands, sourceName);
    if (definition.levelType == LevelType::Floating && definition.backgroundIslands.islands) {
        puzzle.backgroundIslands_ = *definition.backgroundIslands.islands;
    }
    if (!definition.fences.empty()) {
        puzzle.fences_.insert(puzzle.fences_.end(), definition.fences.begin(), definition.fences.end());
        canonicalizeFences(puzzle.fences_, definition, sourceName);
    }
    validateGroundSplats(definition, sourceName);
    validateTileRotations(definition, sourceName);
    puzzle.groundSplats_ = definition.groundSplats;
    puzzle.groundPaint_ = definition.groundPaint;
    puzzle.tileRotations_ = definition.tileRotations;
    std::ranges::sort(puzzle.tileRotations_, {}, [](const TileRotation& rotation) {
        return std::array { rotation.cell.z, rotation.cell.y, rotation.cell.x };
    });
    return puzzle;
}

uint32_t Puzzle::tileRotationQuarterTurns(GridPosition3 cell) const
{
    const auto found = std::ranges::lower_bound(tileRotations_,
        std::array { cell.z, cell.y, cell.x }, {}, [](const TileRotation& rotation) {
            return std::array { rotation.cell.z, rotation.cell.y, rotation.cell.x };
        });
    return found == tileRotations_.end() || found->cell != cell ? 0u : found->quarterTurns;
}

const Puzzle::GroundSplat* Puzzle::groundSplatAt(
    const std::vector<GroundSplat>& splats,
    const std::vector<GroundPaint>& paint, GridPosition3 cell)
{
    if (splats.empty()) return nullptr;
    const auto assigned = std::ranges::find(paint, cell, &GroundPaint::cell);
    if (assigned == paint.end()) return &splats.front();
    const auto found = std::ranges::find(splats, assigned->splat, &GroundSplat::name);
    return found == splats.end() ? &splats.front() : &*found;
}

GroundRock Puzzle::groundRockAt(
    const std::vector<GroundSplat>& splats,
    const std::vector<GroundPaint>& paint, GridPosition3 cell)
{
    const auto own = std::ranges::find(paint, cell, &GroundPaint::cell);
    if (own != paint.end() && own->rock) return *own->rock;
    const GroundSplat* splat = groundSplatAt(splats, paint, cell);
    return splat ? splat->rock() : GroundRock {};
}

void Puzzle::validateGroundSplats(const Definition& definition, std::string_view sourceName)
{
    const auto fail = [&](const char* message) {
        throw std::runtime_error(std::string(message) + ": " + std::string(sourceName));
    };
    const auto colorKey = [](Vec3 color) {
        return std::array<int, 3> { static_cast<int>(std::lround(color.x * 255.0f)),
            static_cast<int>(std::lround(color.y * 255.0f)),
            static_cast<int>(std::lround(color.z * 255.0f)) };
    };
    for (std::size_t i = 0; i < definition.groundSplats.size(); ++i) {
        const GroundSplat& splat = definition.groundSplats[i];
        if (splat.name.empty() || splat.base.empty() || splat.detail.empty() || splat.mask.empty())
            fail("Ground splat names and texture names must not be empty");
        for (float component : { splat.color.x, splat.color.y, splat.color.z,
                 splat.rockColor.x, splat.rockColor.y, splat.rockColor.z }) {
            if (!std::isfinite(component) || component < 0 || component > 1)
                fail("Ground splat colors must be finite and in [0, 1]");
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (definition.groundSplats[j].name == splat.name)
                fail("Ground splat names must be unique within a board");
            if (colorKey(definition.groundSplats[j].color) == colorKey(splat.color))
                fail("Ground splat colors must be unique within a board");
        }
    }
    for (std::size_t i = 0; i < definition.groundPaint.size(); ++i) {
        const GroundPaint& paint = definition.groundPaint[i];
        if (paint.splat.empty()) {
            if (!paint.rock) fail("Ground paint must name a splat map or a rock");
        } else if (std::ranges::find(definition.groundSplats, paint.splat, &GroundSplat::name) == definition.groundSplats.end()) {
            fail("Ground paint references an unknown splat map");
        }
        if (paint.rock) {
            for (float component : { paint.rock->color.x, paint.rock->color.y, paint.rock->color.z }) {
                if (!std::isfinite(component) || component < 0 || component > 1)
                    fail("Ground rock colors must be finite and in [0, 1]");
            }
        }
        const GridPosition3 cell = paint.cell;
        if (cell.x < 0 || cell.y < 0 || cell.z < 0 ||
            static_cast<std::size_t>(cell.z) >= definition.layers.size() ||
            static_cast<std::size_t>(cell.y) >= definition.layers[static_cast<std::size_t>(cell.z)].size() ||
            static_cast<std::size_t>(cell.x) >= definition.layers[static_cast<std::size_t>(cell.z)][static_cast<std::size_t>(cell.y)].size() ||
            !tileTypeHasSplatTop(charToTileType(definition.layers[static_cast<std::size_t>(cell.z)][static_cast<std::size_t>(cell.y)][static_cast<std::size_t>(cell.x)]).value_or(TileType::Air)))
            fail("Ground paint must reference a ground or cliff tile inside the board");
        for (std::size_t j = 0; j < i; ++j) {
            if (definition.groundPaint[j].cell == cell) fail("Duplicate ground paint cell");
        }
    }
}

Puzzle Puzzle::loadFromLayers(
    const LayerRows& sourceLayers,
    std::string_view sourceName,
    std::optional<uint32_t> waterLayer,
    const std::vector<Decoration>& decorations,
    const std::vector<PuzzleSelector>& selectors,
    const std::vector<Gate>& gates,
    const std::vector<Rotator>& rotators,
    const std::vector<Plate>& plates,
    CharacterType selectedCharacter,
    const std::vector<Elevator>& elevators,
    const std::vector<Minecart>& minecarts,
    const std::vector<ObjectLink>& objectLinks,
    const std::vector<Portal>& portals,
    const std::vector<LockPlate>& lockPlates,
    const std::vector<Lectern>& lecterns,
    const std::vector<Piston>& pistons)
{
    const std::string source(sourceName);
    if (sourceLayers.empty()) {
        throw std::runtime_error("Puzzle contains no layers: " + source);
    }

    Puzzle puzzle;
    puzzle.character_ = selectedCharacter;
    puzzle.depth_ = static_cast<uint32_t>(sourceLayers.size());
    if (waterLayer && *waterLayer >= puzzle.depth_) {
        throw std::runtime_error(
            "Water layer must refer to an existing layer: " + source);
    }
    puzzle.waterLayer_ = waterLayer;
    for (const Decoration& decoration : decorations) {
        validateDecoration(decoration, sourceName);
    }
    puzzle.decorations_ = decorations;
    puzzle.selectors_ = selectors;
    std::ranges::sort(puzzle.selectors_, {}, &PuzzleSelector::id);
    for (size_t i = 0; i < puzzle.selectors_.size(); ++i) {
        validateSelectorRecord(puzzle.selectors_[i], sourceName);
        if (i > 0 &&
            puzzle.selectors_[i - 1].id == puzzle.selectors_[i].id) {
            throw std::runtime_error(
                "Puzzle contains duplicate selector id " +
                std::to_string(puzzle.selectors_[i].id) + ": " + source);
        }
        for (size_t j = 0; j < i; ++j) {
            if (puzzle.selectors_[j].cell == puzzle.selectors_[i].cell) {
                throw std::runtime_error(
                    "Puzzle contains more than one selector at the same cell: " +
                    source);
            }
        }
    }
    puzzle.gates_ = gates;
    canonicalizeLinkedRecords(puzzle.gates_, sourceName, "Gate");
    puzzle.rotators_ = rotators;
    canonicalizeLinkedRecords(puzzle.rotators_, sourceName, "Rotator");
    puzzle.pistons_ = pistons;
    canonicalizeLinkedRecords(puzzle.pistons_, sourceName, "Piston");
    puzzle.lockPlates_ = lockPlates;
    canonicalizeLinkedRecords(puzzle.lockPlates_, sourceName, "LockPlate");
    puzzle.elevators_ = elevators;
    canonicalizeLinkedRecords(puzzle.elevators_, sourceName, "Elevator");
    puzzle.minecarts_ = minecarts;
    canonicalizeLinkedRecords(puzzle.minecarts_, sourceName, "Minecart");
    puzzle.portals_ = portals;
    canonicalizeObjectLinks(puzzle.portals_, sourceName);
    puzzle.objectLinks_ = objectLinks;
    canonicalizeObjectLinks(puzzle.objectLinks_, sourceName);
    puzzle.coveredPlates_ = plates;
    canonicalizePlates(puzzle.coveredPlates_, sourceName);
    for (const auto& layer : sourceLayers) {
        puzzle.height_ = std::max(puzzle.height_, static_cast<uint32_t>(layer.size()));
        for (const std::string& row : layer) {
            puzzle.width_ = std::max(puzzle.width_, static_cast<uint32_t>(row.size()));
        }
    }

    if (puzzle.width_ == 0 || puzzle.height_ == 0) {
        throw std::runtime_error("Puzzle has no tiles: " + source);
    }

    puzzle.tiles_.assign(
        static_cast<size_t>(puzzle.width_) * puzzle.height_ * puzzle.depth_,
        TileType::Air);
    std::size_t matchedCoveredPlates = 0;

    for (uint32_t z = 0; z < puzzle.depth_; ++z) {
        const auto& layer = sourceLayers[z];
        for (uint32_t y = 0; y < static_cast<uint32_t>(layer.size()); ++y) {
            for (uint32_t x = 0; x < static_cast<uint32_t>(layer[y].size()); ++x) {
                const char character = layer[y][x];
                const GridPosition3 position {
                    static_cast<int>(x),
                    static_cast<int>(y),
                    static_cast<int>(z),
                };

                auto tile = charToTileType(character);
                if (!tile) {
                    throw unknownPuzzleCharacter(character);
                }
                if (tileTypeIsFence(*tile)) {
                    puzzle.fences_.push_back({ position, *tile });
                    tile = TileType::Air;
                }

                if (tileTypeIsPlayerStart(*tile)) {
                    const CharacterType heroCharacter =
                        characterForStartTile(*tile, selectedCharacter);
                    puzzle.playerStarts_.push_back({ position, heroCharacter });
                    if (puzzle.playerStarts_.size() == 1) {
                        puzzle.playerStart_ = position;
                        puzzle.character_ = heroCharacter;
                    }
                }

                if (const std::optional<CharacterType> wardrobeCharacter =
                        wardrobeCharacterForTile(*tile)) {
                    puzzle.wardrobes_.push_back({
                        .cell = position,
                        .character = *wardrobeCharacter,
                    });
                }

                if (tileTypeIsMovableObject(*tile)) {
                    puzzle.movableTiles_.push_back({
                        .type = *tile,
                        .position = position,
                    });
                }

                if (*tile == TileType::Enemy) {
                    puzzle.enemyStarts_.push_back(position);
                }

                // Movable units leave their covered plate in the static grid.
                const auto covered = std::ranges::find(
                    puzzle.coveredPlates_, position, &Plate::cell);
                if (covered != puzzle.coveredPlates_.end()) {
                    if (!tileTypeCanCoverSurface(*tile, covered->tile)) {
                        throw std::runtime_error(
                            "A '@plate' record must lie beneath a unit or mirror (or a minecart or minecart gate) compatible with its surface, not '" +
                            std::string(tileTypeName(*tile)) + "': " + source);
                    }
                    ++matchedCoveredPlates;
                }
                const TileType plate =
                    covered != puzzle.coveredPlates_.end()
                    ? covered->tile
                    : (tileTypeIsPlate(*tile)
                            ? *tile
                            : TileType::Air);
                puzzle.tiles_[tileIndex(x, y, z, puzzle.width_, puzzle.height_)] =
                    tileTypeOccupiesBoardCell(*tile)
                    ? plate
                    : *tile;
                if (tileTypeIsSignalSource(plate)) {
                    puzzle.pressurePlates_.push_back(position);
                }
                if (plate == TileType::GemReceiver) {
                    puzzle.gemReceivers_.push_back(position);
                }
                if (tileTypeIsPowerup(plate)) {
                    puzzle.powerups_.push_back({ position, plate });
                }
                if (plate == TileType::End) {
                    puzzle.ends_.push_back(position);
                }
            }
        }
    }

    sortFenceEdges(puzzle.fences_, sourceName);
    if (matchedCoveredPlates != puzzle.coveredPlates_.size()) {
        throw std::runtime_error(
            "A '@plate' record must lie beneath a unit or mirror (or a minecart or minecart gate): " + source);
    }

    for (const Portal& portal : puzzle.portals_) {
        if (!tileTypeIsPortal(
                puzzle.plateAt(portal.cell).value_or(TileType::Air))) {
            throw std::runtime_error(
                "Portal metadata cell must contain a Portal tile: " + source);
        }
    }

    for (const ObjectLink& link : puzzle.objectLinks_) {
        const auto movable = std::ranges::find(
            puzzle.movableTiles_, link.cell, &MovableTile::position);
        if (movable == puzzle.movableTiles_.end()) {
            throw std::runtime_error(
                "Object link metadata cell must contain a movable object: " +
                source);
        }
    }

    if (puzzle.playerStarts_.empty()) {
        throw std::runtime_error(
            "Puzzle is missing a hero start tile: " + source);
    }

    for (const Gate& gate : puzzle.gates_) {
        if (!puzzle.inBounds(gate.cell) ||
            puzzle.authoredTileAt(
                static_cast<uint32_t>(gate.cell.x),
                static_cast<uint32_t>(gate.cell.y),
                static_cast<uint32_t>(gate.cell.z)) !=
                    (gate.enemyGate ? TileType::EnemyGate : TileType::Gate)) {
            throw std::runtime_error(
                "Gate metadata cell must contain a Gate tile: " + source);
        }
        for (GridPosition3 plate : gate.pressurePlates) {
            if (!tileTypeIsSignalSource(puzzle.plateAt(plate).value_or(TileType::Air))) {
                throw std::runtime_error(
                    "Gate links must refer to Pressure, Button or Lever tiles: " + source);
            }
        }
    }
    for (const Piston& piston : puzzle.pistons_) {
        if (!puzzle.inBounds(piston.cell) || !tileTypeIsPiston(puzzle.authoredTileAt(
                static_cast<uint32_t>(piston.cell.x), static_cast<uint32_t>(piston.cell.y),
                static_cast<uint32_t>(piston.cell.z)))) {
            throw std::runtime_error("Piston metadata cell must contain a Piston tile: " + source);
        }
        for (GridPosition3 plate : piston.pressurePlates) {
            if (!tileTypeIsSignalSource(puzzle.plateAt(plate).value_or(TileType::Air))) {
                throw std::runtime_error("Piston links must refer to Pressure, Button or Lever tiles: " + source);
            }
        }
    }
    for (const Rotator& rotator : puzzle.rotators_) {
        if (!tileTypeIsRotator(
                puzzle.plateAt(rotator.cell).value_or(TileType::Air))) {
            throw std::runtime_error(
                "Rotator metadata cell must contain a Rotator tile: " + source);
        }
        for (GridPosition3 plate : rotator.pressurePlates) {
            if (!tileTypeIsSignalSource(puzzle.plateAt(plate).value_or(TileType::Air))) {
                throw std::runtime_error(
                    "Rotator links must refer to Pressure, Button or Lever tiles: " + source);
            }
        }
    }
    for (const LockPlate& lockPlate : puzzle.lockPlates_) {
        if (!tileTypeIsLockPlate(
                puzzle.plateAt(lockPlate.cell).value_or(TileType::Air))) {
            throw std::runtime_error(
                "LockPlate metadata cell must contain a LockPlate tile: " + source);
        }
        for (GridPosition3 plate : lockPlate.pressurePlates) {
            if (!tileTypeIsSignalSource(puzzle.plateAt(plate).value_or(TileType::Air))) {
                throw std::runtime_error(
                    "LockPlate links must refer to Pressure, Button or Lever tiles: " + source);
            }
        }
    }
    for (const Elevator& elevator : puzzle.elevators_) {
        if (puzzle.plateAt(elevator.cell) != TileType::Elevator) {
            throw std::runtime_error(
                "Elevator metadata cell must contain an Elevator tile: " + source);
        }
        for (const int stop : elevator.levels) {
            if (stop >= static_cast<int>(puzzle.depth_)) {
                throw std::runtime_error(
                    "Elevator stop levels must refer to existing layers: " +
                    source);
            }
        }
    }
    puzzle.minecartRoutes_.reserve(puzzle.minecarts_.size());
    for (const Minecart& minecart : puzzle.minecarts_) {
        if (!puzzle.inBounds(minecart.cell) ||
            puzzle.authoredTileAt(
                static_cast<uint32_t>(minecart.cell.x),
                static_cast<uint32_t>(minecart.cell.y),
                static_cast<uint32_t>(minecart.cell.z)) != TileType::Minecart) {
            throw std::runtime_error(
                "Minecart metadata cell must contain a Minecart tile: " + source);
        }
        const TileType stop = puzzle.plateAt(minecart.cell).value_or(TileType::Air);
        if (!tileTypeIsRailStop(stop)) {
            throw std::runtime_error(
                "A Minecart must be authored on top of a Rail Stop: " + source);
        }
        if ((railConnectionMask(stop) &
                railDirectionBit(minecart.initialDirection)) == 0) {
            throw std::runtime_error(
                "Minecart initial direction must follow its starting Rail Stop: " +
                source);
        }
        for (GridPosition3 plate : minecart.pressurePlates) {
            if (!tileTypeIsSignalSource(puzzle.plateAt(plate).value_or(TileType::Air))) {
                throw std::runtime_error(
                    "Minecart links must refer to Pressure, Button or Lever tiles: " + source);
            }
        }
        puzzle.minecartRoutes_.push_back(
            buildMinecartRoute(minecart,
                [&](GridPosition3 cell) { return railTileAt(puzzle, cell); }, sourceName));
    }
    for (uint32_t z = 0; z < puzzle.depth_; ++z) {
        for (uint32_t y = 0; y < puzzle.height_; ++y) {
            for (uint32_t x = 0; x < puzzle.width_; ++x) {
                const GridPosition3 cell {
                    static_cast<int>(x),
                    static_cast<int>(y),
                    static_cast<int>(z),
                };
                const TileType authored = puzzle.authoredTileAt(x, y, z);
                if (puzzle.plateAt(cell) == TileType::Elevator &&
                    puzzle.elevatorAt(cell) == nullptr) {
                    throw std::runtime_error(
                        "Every Elevator tile requires an '@elevator' metadata record: " +
                        source);
                }
                if (authored == TileType::Minecart &&
                    puzzle.minecartAt(cell) == nullptr) {
                    throw std::runtime_error(
                        "Every Minecart tile requires an '@minecart' metadata record: " +
                        source);
                }
                if (tileTypeIsGate(authored) &&
                    puzzle.gateAt(cell) == nullptr) {
                    throw std::runtime_error(
                        "Every Gate tile requires an '@gate' metadata record: " +
                        source);
                }
                if (tileTypeIsPiston(authored) && puzzle.pistonAt(cell) == nullptr) {
                    throw std::runtime_error("Every Piston tile requires an '@piston' metadata record: " + source);
                }
                if (tileTypeIsRotator(puzzle.plateAt(cell).value_or(authored)) &&
                    puzzle.rotatorAt(cell) == nullptr) {
                    throw std::runtime_error(
                        "Every Rotator tile requires an '@rotator' metadata record: " +
                        source);
                }
                if (tileTypeIsLockPlate(puzzle.plateAt(cell).value_or(authored)) &&
                    puzzle.lockPlateAt(cell) == nullptr) {
                    throw std::runtime_error(
                        "Every LockPlate tile requires an '@lockplate' metadata record: " +
                        source);
                }
            }
        }
    }

    puzzle.lecterns_ = lecterns;
    for (std::size_t i = 0; i < puzzle.lecterns_.size(); ++i) {
        const Lectern& lectern = puzzle.lecterns_[i];
        if (!puzzle.inBounds(lectern.cell) ||
            !tileTypeIsLectern(puzzle.authoredTileAt(static_cast<uint32_t>(lectern.cell.x),
                static_cast<uint32_t>(lectern.cell.y),
                static_cast<uint32_t>(lectern.cell.z)))) {
            throw std::runtime_error("Lectern metadata must reference a Lectern tile: " + source);
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (puzzle.lecterns_[j].cell == lectern.cell) {
                throw std::runtime_error("Duplicate lectern cell: " + source);
            }
        }
    }
    // Unconfigured stands still read as a blank book while being authored.
    for (uint32_t z = 0; z < puzzle.depth_; ++z) {
        for (uint32_t y = 0; y < puzzle.height_; ++y) {
            for (uint32_t x = 0; x < puzzle.width_; ++x) {
                const GridPosition3 cell { static_cast<int>(x), static_cast<int>(y), static_cast<int>(z) };
                if (tileTypeIsLectern(puzzle.authoredTileAt(x, y, z)) && !puzzle.lecternAt(cell)) {
                    puzzle.lecterns_.push_back({ .cell = cell, .text = {} });
                }
            }
        }
    }

    for (const PuzzleSelector& selector : puzzle.selectors_) {
        if (!puzzle.isWalkable(selector.cell)) {
            throw std::runtime_error(
                "Selector " + std::to_string(selector.id) +
                " must be placed on a supported walkable cell: " + source);
        }
    }

    for (uint32_t z = 0; z < puzzle.depth_; ++z) {
        for (uint32_t y = 0; y < puzzle.height_; ++y) {
            for (uint32_t x = 0; x < puzzle.width_; ++x) {
                if (puzzle.tileAt(x, y, z) != TileType::Ladder) {
                    continue;
                }
                const GridPosition3 position {
                    static_cast<int>(x),
                    static_cast<int>(y),
                    static_cast<int>(z),
                };
                if (!hasAdjacentGround(puzzle, position)) {
                    throw std::runtime_error(
                        "Ladder tile 'L' must be next to a ground tile on the same layer: " + source);
                }
            }
        }
    }

    return puzzle;
}

TileType Puzzle::tileAt(uint32_t x, uint32_t y, uint32_t z) const
{
    const TileType authored = authoredTileAt(x, y, z);
    if (authored == TileType::Air &&
        waterLayer_ &&
        z == *waterLayer_) {
        return TileType::Water;
    }
    return authored;
}

TileType Puzzle::authoredTileAt(uint32_t x, uint32_t y, uint32_t z) const
{
    return tiles_[tileIndex(x, y, z, width_, height_)];
}

std::optional<TileType> Puzzle::supportingTileAt(GridPosition3 position) const
{
    const GridPosition3 support {
        position.x,
        position.y,
        position.z - 1,
    };
    if (!inBounds(support)) {
        return std::nullopt;
    }

    return tileAt(
        static_cast<uint32_t>(support.x),
        static_cast<uint32_t>(support.y),
        static_cast<uint32_t>(support.z));
}

bool Puzzle::inBounds(GridPosition3 position) const
{
    return position.x >= 0 &&
        position.y >= 0 &&
        position.z >= 0 &&
        position.x < static_cast<int>(width_) &&
        position.y < static_cast<int>(height_) &&
        position.z < static_cast<int>(depth_);
}

bool Puzzle::hasFenceBetween(GridPosition3 from, GridPosition3 to) const
{
    if (fences_.empty() || from.z != to.z) return false;
    const bool eastWest = from.y == to.y && std::abs(int64_t { from.x } - to.x) == 1;
    const bool northSouth = from.x == to.x && std::abs(int64_t { from.y } - to.y) == 1;
    if (!eastWest && !northSouth) return false;
    const std::array<int, 4> edge { from.z, std::max(from.y, to.y),
        std::max(from.x, to.x), eastWest };
    return std::ranges::binary_search(fences_, edge, {}, &Fence::edgeKey);
}

bool Puzzle::isWalkable(GridPosition3 position) const
{
    if (!inBounds(position)) {
        return false;
    }

    const TileType tile = tileAt(
        static_cast<uint32_t>(position.x),
        static_cast<uint32_t>(position.y),
        static_cast<uint32_t>(position.z));
    const std::optional<TileType> support = supportingTileAt(position);
    return tileTypeIsElevator(tile) ||
        (tileTypeAllowsEntity(tile) && support && tileTypeSupportsEntity(*support));
}

bool Puzzle::isEnd(GridPosition3 position) const
{
    if (!inBounds(position)) {
        return false;
    }

    return tileAt(
        static_cast<uint32_t>(position.x),
        static_cast<uint32_t>(position.y),
        static_cast<uint32_t>(position.z)) == TileType::End;
}

const Puzzle::Lectern* Puzzle::lecternAt(GridPosition3 cell) const
{
    const auto found = std::ranges::find(lecterns_, cell, &Lectern::cell);
    return found == lecterns_.end() ? nullptr : &*found;
}

const Puzzle::PuzzleSelector* Puzzle::selectorAt(GridPosition3 cell) const
{
    const auto found = std::ranges::find(selectors_, cell, &PuzzleSelector::cell);
    return found == selectors_.end() ? nullptr : &*found;
}

const Puzzle::Wardrobe* Puzzle::wardrobeAt(GridPosition3 cell) const
{
    const auto found = std::ranges::find(wardrobes_, cell, &Wardrobe::cell);
    return found == wardrobes_.end() ? nullptr : &*found;
}

const Puzzle::Gate* Puzzle::gateAt(GridPosition3 cell) const
{
    const auto found = std::ranges::find(gates_, cell, &Gate::cell);
    return found == gates_.end() ? nullptr : &*found;
}

const Puzzle::Gate* Puzzle::gateForPressurePlate(GridPosition3 cell) const
{
    const auto found = std::ranges::find_if(gates_, [cell](const Gate& gate) {
        return std::ranges::find(gate.pressurePlates, cell) !=
            gate.pressurePlates.end();
    });
    return found == gates_.end() ? nullptr : &*found;
}

const Puzzle::Rotator* Puzzle::rotatorAt(GridPosition3 cell) const
{
    const auto found = std::ranges::find(rotators_, cell, &Rotator::cell);
    return found == rotators_.end() ? nullptr : &*found;
}

const Puzzle::Piston* Puzzle::pistonAt(GridPosition3 cell) const
{
    const auto found = std::ranges::find(pistons_, cell, &Piston::cell);
    return found == pistons_.end() ? nullptr : &*found;
}

const Puzzle::Piston* Puzzle::pistonForPressurePlate(GridPosition3 cell) const
{
    const auto found = std::ranges::find_if(pistons_, [cell](const Piston& piston) {
        return std::ranges::find(piston.pressurePlates, cell) != piston.pressurePlates.end();
    });
    return found == pistons_.end() ? nullptr : &*found;
}

const Puzzle::LockPlate* Puzzle::lockPlateAt(GridPosition3 cell) const
{
    const auto found = std::ranges::find(lockPlates_, cell, &LockPlate::cell);
    return found == lockPlates_.end() ? nullptr : &*found;
}

const Puzzle::Rotator* Puzzle::rotatorForPressurePlate(GridPosition3 cell) const
{
    const auto found = std::ranges::find_if(
        rotators_,
        [cell](const Rotator& rotator) {
            return std::ranges::find(rotator.pressurePlates, cell) !=
                rotator.pressurePlates.end();
        });
    return found == rotators_.end() ? nullptr : &*found;
}

const Puzzle::LockPlate* Puzzle::lockPlateForPressurePlate(GridPosition3 cell) const
{
    const auto found = std::ranges::find_if(
        lockPlates_,
        [cell](const LockPlate& lockPlate) {
            return std::ranges::find(lockPlate.pressurePlates, cell) !=
                lockPlate.pressurePlates.end();
        });
    return found == lockPlates_.end() ? nullptr : &*found;
}

std::size_t Puzzle::Elevator::startStop() const
{
    const auto found = std::ranges::find(levels, cell.z);
    return found == levels.end()
        ? 0
        : static_cast<std::size_t>(std::distance(levels.begin(), found));
}

const Puzzle::Elevator* Puzzle::elevatorAt(GridPosition3 cell) const
{
    const auto found = std::ranges::find(elevators_, cell, &Elevator::cell);
    return found == elevators_.end() ? nullptr : &*found;
}

const Puzzle::Minecart* Puzzle::minecartAt(GridPosition3 cell) const
{
    const auto found = std::ranges::find(minecarts_, cell, &Minecart::cell);
    return found == minecarts_.end() ? nullptr : &*found;
}

const Puzzle::Minecart* Puzzle::minecartForPressurePlate(GridPosition3 cell) const
{
    const auto found = std::ranges::find_if(
        minecarts_,
        [cell](const Minecart& minecart) {
            return std::ranges::find(minecart.pressurePlates, cell) !=
                minecart.pressurePlates.end();
        });
    return found == minecarts_.end() ? nullptr : &*found;
}

std::optional<TileType> Puzzle::plateAt(GridPosition3 cell) const
{
    if (!inBounds(cell)) {
        return std::nullopt;
    }
    const auto covered = std::ranges::find(coveredPlates_, cell, &Plate::cell);
    if (covered != coveredPlates_.end()) {
        return covered->tile;
    }
    const TileType tile = authoredTileAt(
        static_cast<uint32_t>(cell.x),
        static_cast<uint32_t>(cell.y),
        static_cast<uint32_t>(cell.z));
    return tileTypeIsPlate(tile) ? std::optional<TileType>(tile) : std::nullopt;
}

std::optional<Vec3> Puzzle::pressurePlateLinkColor(GridPosition3 cell) const
{
    if (const Gate* gate = gateForPressurePlate(cell)) {
        return gate->color;
    }
    if (const Rotator* rotator = rotatorForPressurePlate(cell)) {
        return rotator->color;
    }
    if (const LockPlate* lockPlate = lockPlateForPressurePlate(cell)) {
        return lockPlate->color;
    }
    if (const Minecart* minecart = minecartForPressurePlate(cell)) {
        return minecart->color;
    }
    if (const Piston* piston = pistonForPressurePlate(cell)) {
        return piston->color;
    }
    return std::nullopt;
}

const Puzzle::Portal* Puzzle::portalAt(GridPosition3 cell) const
{
    const auto found = std::ranges::find(portals_, cell, &Portal::cell);
    return found == portals_.end() ? nullptr : &*found;
}

std::optional<GridPosition3> Puzzle::portalExit(GridPosition3 cell) const
{
    const Portal* entrance = portalAt(cell);
    if (!entrance) {
        return std::nullopt;
    }
    const Portal* exit = nullptr;
    for (const Portal& candidate : portals_) {
        if (candidate.cell == cell || candidate.overworldPair != entrance->overworldPair) {
            continue;
        }
        if (entrance->overworldPair == 0 && (candidate.scope != entrance->scope ||
            objectLinkColorKey(candidate.color) != objectLinkColorKey(entrance->color))) {
            continue;
        }
        if (exit) {
            return std::nullopt;
        }
        exit = &candidate;
    }
    return exit ? std::optional<GridPosition3>(exit->cell) : std::nullopt;
}

std::optional<Puzzle::PortalCrossing> Puzzle::portalCrossing(
    GridPosition3 from,
    GridPosition direction) const
{
    const TileType entrance = plateAt(from).value_or(TileType::Air);
    if (!tileTypeIsPortal(entrance) ||
        portalEdgeOffset(entrance) != direction) {
        return std::nullopt;
    }
    const auto exit = portalExit(from);
    if (!exit || !tileTypeIsPortal(plateAt(*exit).value_or(TileType::Air))) {
        return std::nullopt;
    }
    const GridPosition edge = portalEdgeOffset(*plateAt(*exit));
    const GridPosition outgoing { -edge.x, -edge.y };
    GridPosition rotated = direction;
    int turns = 0;
    while (rotated != outgoing) {
        rotated = { -rotated.y, rotated.x };
        ++turns;
    }
    return PortalCrossing { *exit, outgoing, turns };
}

std::optional<Vec3> Puzzle::movableLinkColor(std::size_t movableIndex) const
{
    if (movableIndex >= movableTiles_.size()) {
        return std::nullopt;
    }
    const auto found = std::ranges::find(
        objectLinks_, movableTiles_[movableIndex].position, &ObjectLink::cell);
    return found == objectLinks_.end()
        ? std::nullopt
        : std::optional<Vec3>(found->color);
}

bool Puzzle::movablesAreLinked(std::size_t left, std::size_t right) const
{
    if (left >= movableTiles_.size() || right >= movableTiles_.size()) {
        return false;
    }
    const auto linkFor = [&](std::size_t index) {
        return std::ranges::find(
            objectLinks_, movableTiles_[index].position, &ObjectLink::cell);
    };
    const auto leftLink = linkFor(left);
    const auto rightLink = linkFor(right);
    return leftLink != objectLinks_.end() && rightLink != objectLinks_.end() &&
        leftLink->scope == rightLink->scope &&
        objectLinkColorKey(leftLink->color) ==
            objectLinkColorKey(rightLink->color);
}

} // namespace sokoban
