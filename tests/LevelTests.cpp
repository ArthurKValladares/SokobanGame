// Headless tests for the .scr parser, serializer, normalization, and queries.

#include "TestHarness.hpp"

#include "engine/Level.hpp"
#include "engine/LightingMoodJson.hpp"
#include "engine/Solution.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace sokoban;

void checkThrowsContaining(const std::function<void()>& operation, std::string_view expected)
{
    try {
        operation();
        CHECK(false);
    } catch (const std::runtime_error& error) {
        CHECK(std::string_view(error.what()).find(expected) != std::string_view::npos);
    } catch (...) {
        CHECK(false);
    }
}

void testLegacyAndLayeredParsing()
{
    TEST("legacyAndLayeredParsing");
    const std::vector<std::string> legacy { "C.", " #" };
    const Level::LayerRows legacyLayers = Level::parseLayerRows(legacy, "legacy");
    CHECK(legacyLayers.size() == 1);
    CHECK(legacyLayers[0] == legacy);

    const std::vector<std::string> layered {
        "",
        "@layer 0",
        "...",
        "...",
        "",
        "@layer 1",
        "C R",
        "",
    };
    const Level::LayerRows layers = Level::parseLayerRows(layered, "layered");
    CHECK(layers.size() == 2);
    CHECK(layers[0] == std::vector<std::string>({ "...", "..." }));
    CHECK(layers[1] == std::vector<std::string>({ "C R" }));
}

void testButtonPlacementsRoundTripAndKeepPlateSemantics()
{
    TEST("buttonPlacementsRoundTripAndKeepPlateSemantics");
    constexpr std::array buttons { TileType::ButtonNorth, TileType::ButtonEast,
        TileType::ButtonSouth, TileType::ButtonWest };
    const Level::Definition definition {
        .layers = { { "......" }, { "Qbyz~G" } },
        .gates = { { .cell = { 5, 0, 1 },
                     .pressurePlates = { { 1, 0, 1 }, { 2, 0, 1 },
                                        { 3, 0, 1 }, { 4, 0, 1 } } } },
    };
    const auto lines = Level::serializeDefinition(definition);
    CHECK(Level::parseDefinition(lines, "button placements") == definition);
    const Level level = Level::loadFromLines(lines, "button placements");
    CHECK(level.pressurePlates().size() == buttons.size());
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        const TileType tile = buttons[index];
        const GridPosition3 cell { static_cast<int>(index + 1), 0, 1 };
        CHECK(level.tileAt(cell.x, cell.y, cell.z) == tile);
        CHECK(level.plateAt(cell) == tile);
        CHECK(level.isWalkable(cell));
        CHECK(tileTypeIsButton(tile) && tileTypeIsSignalSource(tile));
        CHECK(tileTypeIsPlate(tile) && tileTypeIsSurfaceEntity(tile));
        CHECK(!tileTypeIsSolidBlock(tile));
        CHECK(buttonOrientationQuarterTurns(tile) == index);
        CHECK(charToTileType(tileTypeToChar(tile)) == tile);
        CHECK(tileTypeFromName(tileTypeName(tile)) == tile);
    }

    auto covered = definition;
    covered.layers[1][0] = "QRRRRG";
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        covered.plates.push_back({ { static_cast<int>(index + 1), 0, 1 }, buttons[index] });
    }
    const auto coveredLines = Level::serializeDefinition(covered);
    CHECK(Level::parseDefinition(coveredLines, "covered button placements") == covered);
    const Level coveredLevel = Level::loadFromLines(coveredLines, "covered button placements");
    CHECK(coveredLevel.pressurePlates() == level.pressurePlates());
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        CHECK(coveredLevel.plateAt({ static_cast<int>(index + 1), 0, 1 }) == buttons[index]);
    }
    CHECK(TileType::Button == TileType::ButtonNorth);
    CHECK(tileTypeToChar(TileType::Button) == 'b');
    CHECK(tileTypeFromName("Button") == TileType::ButtonNorth);
    CHECK(!tileTypeIsButton(TileType::PressurePlate));
    CHECK(!buttonOrientationQuarterTurns(TileType::PressurePlate));
    const auto legacyCovered = Level::parseDefinition({
        "@plate {\"cell\":[0,0,1],\"tile\":\"Button\"}",
        "@layer 0", ".", "@layer 1", "Q",
    }, "legacy covered button");
    CHECK(legacyCovered.plates[0].tile == TileType::ButtonNorth);
    const auto legacyLines = Level::serializeDefinition(legacyCovered);
    CHECK(std::ranges::find(legacyLines,
        "@plate {\"cell\":[0,0,1],\"tile\":\"Button\"}") != legacyLines.end());
    CHECK(Level::parseDefinition(legacyLines, "saved legacy button") == legacyCovered);
}

void testLeverPlacementsRoundTripAndKeepPlateSemantics()
{
    TEST("leverPlacementsRoundTripAndKeepPlateSemantics");
    constexpr std::array levers { TileType::LeverNorth, TileType::LeverEast,
        TileType::LeverSouth, TileType::LeverWest };
    const Level::Definition definition {
        .layers = { { "......" }, { "Q%&[]G" } },
        .gates = { { .cell = { 5, 0, 1 },
                     .pressurePlates = { { 1, 0, 1 }, { 2, 0, 1 },
                                        { 3, 0, 1 }, { 4, 0, 1 } } } },
    };
    const auto lines = Level::serializeDefinition(definition);
    CHECK(Level::parseDefinition(lines, "lever placements") == definition);
    const Level level = Level::loadFromLines(lines, "lever placements");
    CHECK(level.pressurePlates().size() == levers.size());
    auto covered = definition;
    covered.layers[1][0] = "QRRRRG";
    for (std::size_t index = 0; index < levers.size(); ++index) {
        const TileType tile = levers[index];
        const GridPosition3 cell { static_cast<int>(index + 1), 0, 1 };
        CHECK(level.plateAt(cell) == tile);
        CHECK(level.isWalkable(cell));
        CHECK(tileTypeIsLever(tile) && tileTypeIsSignalSource(tile));
        CHECK(tileTypeIsPlate(tile) && tileTypeIsSurfaceEntity(tile));
        CHECK(!tileTypeIsSolidBlock(tile));
        CHECK(leverOrientationQuarterTurns(tile) == index);
        CHECK(charToTileType(tileTypeToChar(tile)) == tile);
        CHECK(tileTypeFromName(tileTypeName(tile)) == tile);
        covered.plates.push_back({ cell, tile });
    }
    const auto coveredLines = Level::serializeDefinition(covered);
    CHECK(Level::parseDefinition(coveredLines, "covered lever placements") == covered);
    const Level coveredLevel = Level::loadFromLines(coveredLines, "covered lever placements");
    CHECK(coveredLevel.pressurePlates() == level.pressurePlates());
    for (std::size_t index = 0; index < levers.size(); ++index) {
        CHECK(coveredLevel.plateAt({ static_cast<int>(index + 1), 0, 1 }) == levers[index]);
    }
    CHECK(tileTypeFromName("Lever") == TileType::LeverNorth);
    CHECK(!tileTypeIsLever(TileType::ButtonNorth));
    CHECK(!leverOrientationQuarterTurns(TileType::ButtonNorth));
}

void testSerializationRoundTrip()
{
    TEST("serializationRoundTrip");
    const Level::LayerRows single { { "C.", " #" } };
    CHECK(Level::serializeLayerRows(single) == single[0]);

    const Level::LayerRows layered {
        { "....", ".." },
        { "C R", "  #" },
    };
    const std::vector<std::string> serialized = Level::serializeLayerRows(layered);
    CHECK(serialized.front() == "@layer 0");
    CHECK(serialized[3].empty());
    CHECK(serialized[4] == "@layer 1");
    CHECK(Level::parseLayerRows(serialized, "round trip") == layered);
}

void testRobotHeadingsRoundTripAsMovableUnits()
{
    TEST("robotHeadingsRoundTripAsMovableUnits");
    constexpr std::array robots { TileType::RobotNorth, TileType::RobotEast,
        TileType::RobotSouth, TileType::RobotWest };
    const Level::Definition definition {
        .layers = { { "......" }, { "Q{}:; " } },
        .plates = { { { 2, 0, 1 }, TileType::PressurePlate } },
        .objectLinks = { { .cell = { 3, 0, 1 }, .color = { 0.2f, 0.4f, 0.8f } } },
    };
    const auto lines = Level::serializeDefinition(definition);
    CHECK(Level::parseDefinition(lines, "robot headings") == definition);
    const Level level = Level::loadFromLines(lines, "robot headings");
    CHECK(level.movableTiles().size() == robots.size());
    for (std::size_t index = 0; index < robots.size(); ++index) {
        const TileType tile = robots[index];
        const GridPosition3 cell { static_cast<int>(index + 1), 0, 1 };
        CHECK(level.movableTiles()[index].type == tile);
        CHECK(level.movableTiles()[index].position == cell);
        CHECK(tileTypeIsRobot(tile));
        CHECK(tileTypeIsMovableObject(tile));
        CHECK(tileTypeOccupiesLevelCell(tile));
        CHECK(tileTypeCanStandOnPlate(tile));
        CHECK(tileTypeCanCoverSurface(tile, TileType::PressurePlate));
        CHECK(!tileTypeCanCoverSurface(tile, TileType::RailStraightEastWest));
        CHECK(!tileTypeAllowsEntity(tile));
        CHECK(robotOrientationQuarterTurns(tile) == index);
        CHECK(charToTileType(tileTypeToChar(tile)) == tile);
        CHECK(tileTypeFromName(tileTypeName(tile)) == tile);
        CHECK(rotateTileType(tile, 1) == robots[(index + 1) % robots.size()]);
        CHECK(rotateTileType(tile, -1) == robots[(index + 3) % robots.size()]);
        CHECK(level.tileAt(cell.x, cell.y, cell.z) ==
            (index == 1 ? TileType::PressurePlate : TileType::Air));
    }
    CHECK(level.plateAt({ 2, 0, 1 }) == TileType::PressurePlate);
    CHECK(level.movableLinkColor(2) == std::optional<Vec3>(Vec3 { 0.2f, 0.4f, 0.8f }));
    CHECK(tileTypeFromName("Robot") == TileType::RobotNorth);
    CHECK(!tileTypeIsRobot(TileType::Rock));
    CHECK(!robotOrientationQuarterTurns(TileType::Rock));
}

void testRoundRocksRoundTripAsLinkedMovableUnits()
{
    TEST("roundRocksRoundTripAsLinkedMovableUnits");
    const Level::Definition definition {
        .layers = { { "...." }, { "Q\\R " } },
        .plates = { { { 1, 0, 1 }, TileType::PressurePlate } },
        .objectLinks = {
            { .cell = { 1, 0, 1 }, .color = { 0.2f, 0.4f, 0.8f } },
            { .cell = { 2, 0, 1 }, .color = { 0.2f, 0.4f, 0.8f } },
        },
    };
    const auto lines = Level::serializeDefinition(definition);
    CHECK(Level::parseDefinition(lines, "round rock authoring") == definition);
    const Level level = Level::loadFromLines(lines, "round rock authoring");
    CHECK(level.movableTiles().size() == 2);
    CHECK(level.movableTiles()[0].type == TileType::RoundRock);
    CHECK(level.movableTiles()[0].position == GridPosition3({ 1, 0, 1 }));
    CHECK(level.movableTiles()[1].type == TileType::Rock);
    CHECK(level.movablesAreLinked(0, 1));
    CHECK(level.tileAt(1, 0, 1) == TileType::PressurePlate);
    CHECK(tileTypeIsMovableObject(TileType::RoundRock));
    CHECK(tileTypeCanStandOnPlate(TileType::RoundRock));
    CHECK(tileTypeToChar(TileType::RoundRock) == '\\');
    CHECK(charToTileType('\\') == TileType::RoundRock);
    CHECK(tileTypeFromName("Round Rock") == TileType::RoundRock);
    CHECK(tileTypeFromName(tileTypeName(TileType::RoundRock)) == TileType::RoundRock);
}

void testCrystalAuthoringPreservesLegacySymbols()
{
    TEST("crystalAuthoringPreservesLegacySymbols");
    CHECK(charToTileType('b') == TileType::ButtonNorth);
    CHECK(charToTileType('g') == TileType::MinecartGate);
    for (const auto& definition : tileTypeDefinitions()) {
        CHECK(charToTileType(tileTypeToChar(definition.type)) == definition.type);
    }
    Level::Definition definition { .layers = { { "....." }, { "QR\\b " } } };
    definition.layers[1][0][1] = tileTypeToChar(TileType::Crystal);
    definition.layers[1][0][2] = tileTypeToChar(TileType::SkippingCrystal);
    const auto lines = Level::serializeDefinition(definition);
    CHECK(Level::parseDefinition(lines, "crystals") == definition);
    for (const auto& line : lines) {
        CHECK(line.find('\x01') == std::string::npos);
        CHECK(line.find('\x02') == std::string::npos);
    }
    const auto level = Level::loadFromLines(lines, "crystals");
    CHECK(level.movableTiles().size() == 2);
    CHECK(level.movableTiles()[0].type == TileType::Crystal);
    CHECK(level.movableTiles()[1].type == TileType::SkippingCrystal);
    CHECK(level.pressurePlates().size() == 1);
    CHECK(tileTypeIsMovableObject(TileType::Crystal));
    CHECK(tileTypeIsSkippingStone(TileType::SkippingCrystal));
    CHECK(!tileTypeIsSkippingStone(TileType::Crystal));
    // Single-layer saves must still include a layer header before metadata.
    definition.layers = { { "Q " } };
    definition.layers[0][0][1] = tileTypeToChar(TileType::Crystal);
    CHECK(Level::parseDefinition(Level::serializeDefinition(definition), "single crystal") == definition);
    checkThrowsContaining([] {
        (void)Level::parseDefinition({ "@crystal {\"cell\":[1,0,1]}",
            "@layer 0", "..", "@layer 1", "Qb" }, "bad crystal");
    }, "matching rock tile");
}

void testGemsAndReceiversRoundTripWithoutChangingLegacySymbols()
{
    TEST("gemsAndReceiversRoundTripWithoutChangingLegacySymbols");
    CHECK(charToTileType('R') == TileType::Rock);
    CHECK(charToTileType('P') == TileType::PressurePlate);
    CHECK(tileTypeFromName("Gem") == TileType::Gem);
    CHECK(tileTypeFromName("Gem Receiver") == TileType::GemReceiver);
    CHECK(tileTypeIsMovableObject(TileType::Gem));
    CHECK(tileTypeOccupiesLevelCell(TileType::Gem));
    CHECK(!tileTypeIsOrganic(TileType::Gem));
    CHECK(!tileTypeIsStone(TileType::Gem));
    CHECK(tileTypeIsPlate(TileType::GemReceiver));
    CHECK(tileTypeAllowsEntity(TileType::GemReceiver));
    CHECK(!tileTypeIsSignalSource(TileType::GemReceiver));
    CHECK(tileTypeCanCoverSurface(TileType::Gem, TileType::GemReceiver));

    Level::Definition definition {
        .layers = { { "......" }, { "QRPP R" } },
        .plates = {
            { .cell = { 1, 0, 1 }, .tile = TileType::GemReceiver },
            { .cell = { 5, 0, 1 }, .tile = TileType::PressurePlate },
        },
    };
    definition.layers[1][0][1] = tileTypeToChar(TileType::Gem);
    definition.layers[1][0][2] = tileTypeToChar(TileType::GemReceiver);
    definition.layers[1][0][5] = tileTypeToChar(TileType::Gem);
    const auto lines = Level::serializeDefinition(definition);
    CHECK(Level::parseDefinition(lines, "gem puzzle") == definition);
    for (const auto& line : lines) {
        for (const char character : line)
            CHECK(static_cast<unsigned char>(character) >= 0x20 &&
                static_cast<unsigned char>(character) <= 0x7e);
    }
    CHECK(std::ranges::find(lines, R"(@gem {"cell":[1,0,1]})") != lines.end());
    CHECK(std::ranges::find(lines, R"(@gemreceiver {"cell":[2,0,1]})") != lines.end());
    CHECK(std::ranges::find(lines, R"(@plate {"cell":[1,0,1],"tile":"Gem Receiver"})") != lines.end());
    const Level level = Level::loadFromLines(lines, "gem puzzle");
    CHECK(level.movableTiles().size() == 2);
    CHECK(level.movableTiles()[0].type == TileType::Gem);
    CHECK(level.movableTiles()[1].type == TileType::Gem);
    CHECK(level.gemReceivers() == std::vector<GridPosition3>({ { 1, 0, 1 }, { 2, 0, 1 } }));
    CHECK(level.pressurePlates() == std::vector<GridPosition3>({ { 3, 0, 1 }, { 5, 0, 1 } }));
    CHECK(level.plateAt({ 1, 0, 1 }) == TileType::GemReceiver);
    CHECK(level.tileAt(1, 0, 1) == TileType::GemReceiver);
    CHECK(level.isWalkable({ 1, 0, 1 }));

    definition.layers = { { "QR" } };
    definition.plates.clear();
    definition.layers[0][0][1] = tileTypeToChar(TileType::Gem);
    CHECK(Level::parseDefinition(Level::serializeDefinition(definition), "single gem layer") == definition);
    definition.layers[0][0][1] = tileTypeToChar(TileType::GemReceiver);
    CHECK(Level::parseDefinition(Level::serializeDefinition(definition), "single receiver layer") == definition);

    checkThrowsContaining([] {
        (void)Level::parseDefinition({ R"(@gem {"cell":[1,0,0]})", "@layer 0", "QP" }, "bad gem");
    }, "requires a rock tile");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({ R"(@gemreceiver {"cell":[1,0,0]})", "@layer 0", "QR" }, "bad receiver");
    }, "requires a pressure plate tile");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({ R"(@gem {"cell":[1,0,0]})", R"(@gem {"cell":[1,0,0]})",
            "@layer 0", "QR" }, "duplicate gem");
    }, "Duplicate gem piece cell");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({ R"(@gemreceiver {"cell":[2,0,0]})", "@layer 0", "QP" }, "outside receiver");
    }, "outside screen");
}

void testPlainMirrorsAreMirrorRecordsOverTheMirrorSymbols()
{
    TEST("plainMirrorsAreMirrorRecordsOverTheMirrorSymbols");
    // The four symbols a mirror has always had are still the magic mirrors,
    // so every screen written before plain mirrors existed reads as it did.
    CHECK(charToTileType('1') == TileType::MagicMirrorNorthWest);
    CHECK(charToTileType('2') == TileType::MagicMirrorNorthEast);
    CHECK(charToTileType('3') == TileType::MagicMirrorSouthWest);
    CHECK(charToTileType('4') == TileType::MagicMirrorSouthEast);
    // So are their stored names, which saves and recorded solutions hold,
    // and the ids those names stand for.
    CHECK(tileTypeName(TileType::MagicMirrorNorthWest) == "Mirror North-West");
    CHECK(tileTypeFromName("Mirror South-East") == TileType::MagicMirrorSouthEast);
    CHECK(static_cast<int>(TileType::MagicMirrorNorthWest) == 22);
    CHECK(tileTypeFromName("Plain Mirror South-East") == TileType::PlainMirrorSouthEast);
    // What a player reads is the other way about.
    CHECK(tileTypeDisplayName(TileType::MagicMirrorNorthWest) == "Magic Mirror North-West");
    CHECK(tileTypeDisplayName(TileType::PlainMirrorNorthWest) == "Mirror North-West");
    CHECK(tileTypeDisplayName(TileType::PlainMirrorSouthEast) == "Mirror South-East");

    Level::Definition definition {
        .layers = { { "......" }, { "Q1234." }, { "      " } } };
    definition.layers[1][0][2] = tileTypeToChar(TileType::PlainMirrorNorthEast);
    definition.layers[1][0][4] = tileTypeToChar(TileType::PlainMirrorSouthEast);
    definition.layers[2][0][5] = tileTypeToChar(TileType::PlainMirrorSouthWest);
    const auto lines = Level::serializeDefinition(definition);
    // On disk a plain mirror is a record over the magic mirror facing the
    // same corner, so the grid stays printable and still shows the mirror.
    for (const auto& line : lines) {
        for (const char character : line) {
            CHECK(static_cast<unsigned char>(character) >= 0x20);
        }
    }
    const auto has = [&](const std::string& line) {
        return std::ranges::find(lines, line) != lines.end();
    };
    CHECK(has(R"(@mirror {"cell":[2,0,1],"kind":"plain"})"));
    CHECK(has(R"(@mirror {"cell":[4,0,1],"kind":"plain"})"));
    CHECK(has(R"(@mirror {"cell":[5,0,2],"kind":"plain"})"));
    CHECK(std::ranges::count_if(lines, [](const std::string& line) {
        return line.starts_with("@mirror ");
    }) == 3);
    CHECK(has("Q1234."));
    CHECK(has("     3"));
    CHECK(Level::parseDefinition(lines, "plain mirrors") == definition);
    CHECK(Level::serializeDefinition(Level::parseDefinition(lines, "plain mirrors")) == lines);

    const auto level = Level::loadFromLines(lines, "plain mirrors");
    CHECK(level.movableTiles().size() == 5);
    CHECK(level.movableTiles()[0].type == TileType::MagicMirrorNorthWest);
    CHECK(level.movableTiles()[1].type == TileType::PlainMirrorNorthEast);
    CHECK(level.movableTiles()[2].type == TileType::MagicMirrorSouthWest);
    CHECK(level.movableTiles()[3].type == TileType::PlainMirrorSouthEast);
    CHECK(level.movableTiles()[4].type == TileType::PlainMirrorSouthWest);

    // A screen without records is written as it always was.
    const Level::Definition magic { .layers = { { "....." }, { "Q1234" } } };
    CHECK(std::ranges::none_of(Level::serializeDefinition(magic),
        [](const std::string& line) { return line.starts_with("@mirror "); }));
    // Single-layer saves must still include a layer header before metadata.
    Level::Definition single { .layers = { { "Q " } } };
    single.layers[0][0][1] = tileTypeToChar(TileType::PlainMirrorNorthWest);
    CHECK(Level::parseDefinition(Level::serializeDefinition(single), "single mirror") == single);

    // No mirror under the record, a kind nobody makes, a cell off the board,
    // the same cell twice, and records that are not what a record is.
    const std::vector<std::string> board { "@layer 0", "..", "@layer 1", "Q1" };
    const auto rejected = [&](std::vector<std::string> records, std::string_view expected,
                              std::vector<std::string> grid = {}) {
        if (grid.empty()) grid = board;
        records.insert(records.end(), grid.begin(), grid.end());
        checkThrowsContaining([&] {
            (void)Level::parseDefinition(records, "bad mirror");
        }, expected);
    };
    rejected({ R"(@mirror {"cell":[1,0,1],"kind":"plain"})" }, "matching mirror tile",
        { "@layer 0", "..", "@layer 1", "QR" });
    rejected({ R"(@mirror {"cell":[1,0,1],"kind":"silvered"})" }, "Unknown mirror kind");
    rejected({ R"(@mirror {"cell":[7,0,1],"kind":"plain"})" }, "outside screen");
    rejected({ R"(@mirror {"cell":[1,0,1],"kind":"plain"})",
        R"(@mirror {"cell":[1,0,1],"kind":"plain"})" }, "Duplicate mirror cell");
    rejected({ R"(@mirror {"cell":[1,0,1]})" }, "Invalid mirror metadata");
    rejected({ R"(@mirror [1,0,1])" }, "Invalid mirror metadata");
    rejected({ R"(@mirror {"cell":[1,0],"kind":"plain"})" }, "three integers");
}

void testCameraMetadataRoundTripAndValidation()
{
    TEST("cameraMetadataRoundTripAndValidation");
    const CameraAngles angles { .pitchDegrees = 52.5f, .yawDegrees = -125.0f };
    const Level::Definition definition {
        .layers = { { "C." } },
        .cameraAngles = angles,
    };
    const auto lines = Level::serializeDefinition(definition);
    CHECK(lines.front().starts_with("@camera "));
    const auto parsed = Level::parseDefinition(lines, "camera round trip");
    CHECK(parsed == definition);
    CHECK(Level::loadFromDefinition(parsed, "camera").cameraAngles() == angles);
    CHECK(!Level::loadFromLines({ "C." }, "legacy").cameraAngles());
    CHECK(Level::serializeDefinition({ .layers = { { "C." } } }) ==
        std::vector<std::string> { "C." });

    for (const std::string payload : {
             "{}", "[]", "{\"pitch\":30}", "{\"pitch\":true,\"yaw\":0}",
             "{\"pitch\":\"30\",\"yaw\":0}", "{\"pitch\":-1,\"yaw\":0}",
             "{\"pitch\":90,\"yaw\":0}", "{\"pitch\":30,\"yaw\":181}",
             "{\"pitch\":30,\"yaw\":-181}", "{\"pitch\":1e100,\"yaw\":0}",
             "{invalid}" }) {
        checkThrowsContaining([&] {
            (void)Level::parseDefinition({ "@camera " + payload, "@layer 0", "C." }, "bad camera");
        }, "amera");
    }
    checkThrowsContaining([&] {
        (void)Level::parseDefinition({ lines.front(), lines.front(), "@layer 0", "C." }, "duplicate camera");
    }, "more than one '@camera'");
    checkThrowsContaining([&] {
        (void)Level::parseDefinition({ "@layer 0", "C.", lines.front() }, "late camera");
    }, "before '@layer 0'");
    checkThrowsContaining([&] {
        (void)Level::parseDefinition({ lines.front(), "C." }, "missing layers");
    }, "requires explicit");
    Level::Definition invalid = definition;
    invalid.cameraAngles->pitchDegrees = std::numeric_limits<float>::infinity();
    checkThrowsContaining([&] { (void)Level::serializeDefinition(invalid); }, "finite");
    checkThrowsContaining([&] { (void)Level::loadFromDefinition(invalid, "bad camera"); }, "finite");
    for (CameraAngles boundary : { CameraAngles { 0.0f, -180.0f }, CameraAngles { 89.0f, 180.0f } }) {
        invalid.cameraAngles = boundary;
        CHECK(Level::parseDefinition(Level::serializeDefinition(invalid), "boundary") == invalid);
    }
}

void testScreenLightingRecord()
{
    TEST("screenLightingRecord");
    Level::Definition definition { .layers = { { "C." } } };
    CHECK(!Level::loadFromLines({ "C." }, "legacy screen").lighting());
    for (const auto mood : lightingMoods) {
        definition.lighting = ScreenLighting { -142.5f, 72.25f, mood };
        const auto preset = definition.lighting->palette();
        CHECK(preset.groundFog == 0.0f);
        CHECK(preset.groundFogColor == preset.atmosphereColor);
        const auto lines = Level::serializeDefinition(definition);
        CHECK(lines.front().starts_with("@lighting "));
        CHECK(Level::parseDefinition(lines, "screen lighting") == definition);
        CHECK(Level::loadFromLines(lines, "screen lighting").lighting() == definition.lighting);
    }
    for (const std::string payload : {
            R"({"azimuth":0,"tilt":0,"mood":"unknown"})",
            R"({"azimuth":181,"tilt":0,"mood":"daylight"})",
            R"({"azimuth":0,"tilt":-91,"mood":"daylight"})",
            R"({"azimuth":false,"tilt":0,"mood":"overcast"})",
            R"({"azimuth":0,"tilt":1e100,"mood":"moonlight"})",
            R"({"azimuth":0,"tilt":0})" }) {
        checkThrowsContaining([&] {
            (void)Level::parseDefinition({ "@lighting " + payload, "@layer 0", "C." }, "bad record");
        }, "lighting");
    }
    const auto record = Level::serializeDefinition(definition).front();
    checkThrowsContaining([&] {
        (void)Level::parseDefinition({ record, record, "@layer 0", "C." }, "duplicate");
    }, "more than one '@lighting'");
    definition.lighting->sunTiltDegrees = std::numeric_limits<float>::quiet_NaN();
    checkThrowsContaining([&] { (void)Level::serializeDefinition(definition); }, "lighting");
    checkThrowsContaining([&] { (void)Level::loadFromDefinition(definition, "invalid"); }, "lighting");
}

void testCustomLightingSnapshotRoundTripAndValidation()
{
    TEST("customLightingSnapshotRoundTripAndValidation");
    const NamedLightingMood lantern {
        .name = "Lantern glow",
        .palette = {
            .sunColor = { 1, 0.4f, 0.2f }, .sunIntensity = 2.25f,
            .ambientColor = { 0.5f, 0.25f, 0.1f }, .ambientIntensity = 0.4f,
            .atmosphereColor = { 0.3f, 0.1f, 0.05f }, .skyTint = { 1.4f, 0.6f, 0.3f },
            .groundFog = 0.65f, .groundFogColor = { 0.2f, 0.65f, 0.75f },
        },
    };
    const nlohmann::json encoded = lantern;
    CHECK(encoded.get<NamedLightingMood>() == lantern);
    auto legacy = encoded;
    auto expectedLegacy = lantern;
    legacy.at("palette").erase("groundFogColor");
    expectedLegacy.palette.groundFogColor = expectedLegacy.palette.atmosphereColor;
    CHECK(legacy.get<NamedLightingMood>() == expectedLegacy);
    legacy.at("palette").erase("groundFog");
    expectedLegacy.palette.groundFog = 0.0f;
    CHECK(legacy.get<NamedLightingMood>() == expectedLegacy);
    Level::Definition definition {
        .layers = { { "C." } },
        .lighting = ScreenLighting { 90, -40, LightingMood::GoldenHour, lantern },
    };
    const auto lines = Level::serializeDefinition(definition);
    const auto level = Level::loadFromLines(lines, "standalone screen");
    CHECK(level.lighting() == definition.lighting);
    CHECK(level.lighting()->palette() == lantern.palette);
    CHECK(level.lighting()->moodName() == lantern.name);
    definition.lighting->customMood.reset();
    CHECK(Level::serializeDefinition(definition).front().find("customMood") == std::string::npos);

    for (const auto name : { "", " Day", "overCAST", "Golden hour", "bad\nname", "bad\xff" }) {
        CHECK(!NamedLightingMood::validName(name));
    }
    CHECK(!NamedLightingMood::validName(std::string(NamedLightingMood::maxNameBytes + 1, 'a')));
    for (const auto& [field, value] : std::vector<std::pair<std::string, nlohmann::json>> {
             { "sunIntensity", 4.1f }, { "ambientIntensity", -1 }, { "ambientColor", { 0, 1 } },
             { "sunColor", { true, 0, 1 } }, { "atmosphereColor", { 0, 0, 1.1f } },
             { "skyTint", { 2.01f, 1, 1 } }, { "groundFog", -0.01f }, { "groundFog", 1.01f },
             { "groundFog", false }, { "groundFog", nullptr }, { "groundFogColor", { 1, 0 } },
             { "groundFogColor", { 0, true, 1 } }, { "groundFogColor", { -0.1f, 0, 1 } },
             { "groundFogColor", { 0, 0, 1.01f } } }) {
        auto invalid = encoded;
        invalid.at("palette")[field] = value;
        checkThrowsContaining([&] { (void)invalid.get<NamedLightingMood>(); }, "lighting");
    }
    definition.lighting->customMood = lantern;
    definition.lighting->customMood->palette.skyTint.x = std::numeric_limits<float>::quiet_NaN();
    checkThrowsContaining([&] { (void)Level::serializeDefinition(definition); }, "lighting");
    checkThrowsContaining([&] { (void)nlohmann::json(*definition.lighting->customMood); }, "lighting");
}

void testCharacterMetadataRoundTripAndLegacyDefault()
{
    TEST("characterMetadataRoundTripAndLegacyDefault");
    const Level::Definition definition {
        .layers = {
            { "..." },
            { "C  " },
        },
        .character = CharacterType::Knight,
    };
    const std::vector<std::string> serialized =
        Level::serializeDefinition(definition);
    CHECK(serialized[0] == "@character knight");
    CHECK(serialized[1].empty());

    const Level::Definition parsed =
        Level::parseDefinition(serialized, "knight round trip");
    CHECK(parsed == definition);
    CHECK(Level::loadFromDefinition(parsed, "knight").character() ==
        CharacterType::Knight);

    auto thiefDefinition = definition;
    thiefDefinition.character = CharacterType::Thief;
    const auto thiefSerialized = Level::serializeDefinition(thiefDefinition);
    CHECK(thiefSerialized[0] == "@character thief");
    CHECK(Level::loadFromLines(thiefSerialized, "thief").character() == CharacterType::Thief);

    auto druidDefinition = definition;
    druidDefinition.character = CharacterType::Druid;
    auto druidSerialized = Level::serializeDefinition(druidDefinition);
    CHECK(druidSerialized[0] == "@character druid");
    CHECK(Level::loadFromLines(druidSerialized, "druid").character() == CharacterType::Druid);
    druidSerialized[0] = "@character crystal-druid";
    CHECK(Level::parseDefinition(druidSerialized, "legacy druid name") == druidDefinition);

    auto paladinDefinition = definition;
    paladinDefinition.character = CharacterType::Rogue;
    auto paladinSerialized = Level::serializeDefinition(paladinDefinition);
    CHECK(paladinSerialized[0] == "@character paladin");
    CHECK(Level::parseDefinition(paladinSerialized, "paladin round trip") ==
        paladinDefinition);
    paladinSerialized[0] = "@character rogue";
    CHECK(Level::parseDefinition(paladinSerialized, "legacy rogue") ==
        paladinDefinition);

    Level::Definition witchDefinition = definition;
    witchDefinition.character = CharacterType::Witch;
    const std::vector<std::string> witchSerialized =
        Level::serializeDefinition(witchDefinition);
    CHECK(witchSerialized[0] == "@character witch");
    CHECK(Level::parseDefinition(witchSerialized, "witch round trip") ==
        witchDefinition);

    Level::Definition bardDefinition = definition;
    bardDefinition.character = CharacterType::Bard;
    const std::vector<std::string> bardSerialized =
        Level::serializeDefinition(bardDefinition);
    CHECK(bardSerialized[0] == "@character bard");
    CHECK(Level::parseDefinition(bardSerialized, "bard round trip") ==
        bardDefinition);

    Level::Definition lorekeeperDefinition = definition;
    lorekeeperDefinition.character = CharacterType::Lorekeeper;
    const std::vector<std::string> lorekeeperSerialized =
        Level::serializeDefinition(lorekeeperDefinition);
    CHECK(lorekeeperSerialized[0] == "@character lorekeeper");
    CHECK(Level::parseDefinition(
        lorekeeperSerialized, "lorekeeper round trip") == lorekeeperDefinition);

    const Level legacy = Level::loadFromLines({ "C." }, "legacy rogue");
    CHECK(legacy.character() == CharacterType::Rogue);
}

void testClericStartsAndWardrobesRoundTrip()
{
    TEST("cleric starts and wardrobes round trip without control bytes on disk");
    Level::Definition definition { .layers = { { "....." }, { "CQ R0" } } };
    definition.layers[1][0][0] = tileTypeToChar(TileType::Cleric);
    definition.layers[1][0][4] = tileTypeToChar(TileType::WardrobeCleric);
    definition.layers[1][0][3] = tileTypeToChar(TileType::Crystal);
    const auto serialized = Level::serializeDefinition(definition);
    CHECK(std::ranges::any_of(serialized, [](const auto& line) { return line.starts_with("@cleric "); }));
    CHECK(std::ranges::none_of(serialized, [](const auto& line) {
        return line.find('\x03') != std::string::npos || line.find('\x04') != std::string::npos;
    }));
    const auto parsed = Level::parseDefinition(serialized, "Cleric round trip");
    CHECK(parsed == definition);
    const auto level = Level::loadFromDefinition(parsed, "Cleric round trip");
    CHECK(level.playerStarts().size() == 2);
    CHECK(level.playerStarts()[0].character == CharacterType::Cleric);
    CHECK(level.playerStarts()[1].character == CharacterType::Rogue);
    CHECK(level.wardrobes()[0].character == CharacterType::Cleric);
    CHECK(level.isWalkable({ 4, 0, 1 }));
    definition.character = CharacterType::Cleric;
    CHECK(Level::parseDefinition(Level::serializeDefinition(definition), "Cleric character") == definition);
    CHECK(characterTypeFromName("cleric") == CharacterType::Cleric);

    checkThrowsContaining([] { (void)Level::parseDefinition({ "@cleric {\"cell\":[8,0,1]}",
        "@layer 0", "...", "@layer 1", "C  " }, "bad Cleric cell"); }, "outside screen");
    checkThrowsContaining([] { (void)Level::parseDefinition({ "@cleric {\"cell\":[0,0,1]}",
        "@cleric {\"cell\":[0,0,1]}", "@layer 0", "...", "@layer 1", "C  " }, "duplicate Cleric"); }, "Duplicate cleric");
    checkThrowsContaining([] { (void)Level::parseDefinition({ "@cleric {\"cell\":[1,0,1]}",
        "@layer 0", "...", "@layer 1", "CR " }, "Cleric on rock"); }, "matching player");
}

void testRangerStartsAndWardrobesRoundTrip()
{
    TEST("rangerStartsAndWardrobesRoundTrip");
    Level::Definition definition { .layers = { { "...." }, { "CC00" } } };
    definition.layers[1][0][0] = tileTypeToChar(TileType::Ranger);
    definition.layers[1][0][1] = tileTypeToChar(TileType::Cleric);
    definition.layers[1][0][2] = tileTypeToChar(TileType::WardrobeRanger);
    const auto serialized = Level::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const auto& line) {
        return line.starts_with("@ranger ");
    }) == 2);
    CHECK(Level::parseDefinition(serialized, "ranger round trip") == definition);
    const auto level = Level::loadFromDefinition(definition, "ranger tiles");
    CHECK(level.playerStarts()[0].character == CharacterType::Ranger);
    CHECK(level.playerStarts()[1].character == CharacterType::Cleric);
    CHECK(level.wardrobes()[0].character == CharacterType::Ranger);
    const auto legacyStart = Level::parseDefinition(
        { "@character ranger", "@layer 0", "C." }, "ranger directive");
    CHECK(legacyStart.character == CharacterType::Ranger);

    definition.layers[1][0][1] = tileTypeToChar(TileType::Druid);
    definition.layers[1][0][3] = tileTypeToChar(TileType::WardrobeDruid);
    const auto druidSerialized = Level::serializeDefinition(definition);
    CHECK(std::ranges::count_if(druidSerialized, [](const auto& line) {
        return line.starts_with("@druid ");
    }) == 2);
    CHECK(Level::parseDefinition(druidSerialized, "druid round trip") == definition);

    const auto mixed = Level::loadFromLines({
        "@character thief",
        R"(@druid {"cell":[1,0,1]})",
        R"(@druid {"cell":[3,0,1],"wardrobe":true})",
        "@layer 0", "....", "@layer 1", "CC*0"
    }, "Thief and Druid starts and wardrobes");
    CHECK(mixed.playerStarts().size() == 2);
    CHECK(mixed.playerStarts().at(0).character == CharacterType::Thief);
    CHECK(mixed.playerStarts().at(1).character == CharacterType::Druid);
    CHECK(mixed.wardrobes().size() == 2);
    CHECK(mixed.wardrobes().at(0).character == CharacterType::Thief);
    CHECK(mixed.wardrobes().at(1).character == CharacterType::Druid);
}

void testPowerupsRoundTripAndRemainWalkable()
{
    TEST("powerupsRoundTripAndRemainWalkable");
    Level::Definition definition {
        .layers = { { "....." }, { "CCR D" } },
        .plates = { { { 0, 0, 1 }, TileType::PowerupForcePush },
                    { { 2, 0, 1 }, TileType::PowerupForcePush } },
    };
    definition.layers[1][0][4] = tileTypeToChar(TileType::PowerupForcePush);
    const auto lines = Level::serializeDefinition(definition);
    CHECK(std::ranges::count_if(lines, [](const auto& line) {
        return line.starts_with("@powerup ");
    }) == 3);
    CHECK(std::ranges::none_of(lines, [](const auto& line) {
        return line.find('\x8e') != std::string::npos;
    }));
    CHECK(Level::parseDefinition(lines, "powerup round trip") == definition);
    const auto level = Level::loadFromDefinition(definition, "powerup tiles");
    CHECK(level.powerups() == (std::vector<Level::Powerup> {
        { { 0, 0, 1 }, TileType::PowerupForcePush },
        { { 2, 0, 1 }, TileType::PowerupForcePush },
        { { 4, 0, 1 }, TileType::PowerupForcePush },
    }));
    CHECK(level.isWalkable({ 0, 0, 1 }));
    CHECK(level.isWalkable({ 4, 0, 1 }));
    CHECK(level.movableTiles().size() == 1);
    CHECK(!tileTypeIsMovableObject(TileType::PowerupForcePush));
    CHECK(!tileTypeSupportsEntity(TileType::PowerupForcePush));
    CHECK(!tileTypeIsSignalSource(TileType::PowerupForcePush));
    CHECK(level.pressurePlates().empty());
    checkThrowsContaining([] {
        (void)Level::parseDefinition({ "@powerup {\"cell\":[1,0,1],\"type\":\"unknown\"}",
            "@layer 0", "..", "@layer 1", "CD" }, "bad powerup type");
    }, "Unknown powerup");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({ "@powerup {\"cell\":[1,0,1],\"type\":\"force-push\"}",
            "@powerup {\"cell\":[1,0,1],\"type\":\"force-push\"}",
            "@layer 0", "..", "@layer 1", "CD" }, "duplicate powerup");
    }, "Duplicate powerup");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({ "@powerup {\"cell\":[1,0,1],\"type\":\"force-push\"}",
            "@layer 0", "..", "@layer 1", "C#" }, "powerup on wall");
    }, "placeholder or a unit");
}

void testEngineerStartsAndWardrobesRoundTrip()
{
    TEST("engineerStartsAndWardrobesRoundTrip");
    Level::Definition definition { .layers = { { "...." }, { "CC00" } } };
    definition.layers[1][0][0] = tileTypeToChar(TileType::Engineer);
    definition.layers[1][0][2] = tileTypeToChar(TileType::WardrobeEngineer);
    const auto serialized = Level::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const auto& line) {
        return line.starts_with("@engineer ");
    }) == 2);
    CHECK(std::ranges::none_of(serialized, [](const auto& line) {
        return line.find('\x8c') != std::string::npos || line.find('\x8d') != std::string::npos;
    }));
    CHECK(Level::parseDefinition(serialized, "engineer round trip") == definition);
    const auto level = Level::loadFromDefinition(definition, "engineer tiles");
    CHECK(level.playerStarts()[0].character == CharacterType::Engineer);
    CHECK(level.playerStarts()[1].character == CharacterType::Rogue);
    CHECK(level.wardrobes()[0].character == CharacterType::Engineer);
    CHECK(level.isWalkable({ 2, 0, 1 }));
    CHECK(tileTypeIsOrganic(TileType::Engineer));
    CHECK(baseCharacterAbilities(CharacterType::Engineer).pushPower == 0);
    CHECK(characterTypeName(CharacterType::Engineer) == "engineer");
    const auto legacy = Level::loadFromLines(
        { "@character engineer", "@layer 0", "....", "@layer 1", "C   " },
        "legacy Engineer");
    CHECK(legacy.character() == CharacterType::Engineer);
    CHECK(legacy.playerStarts()[0].character == CharacterType::Engineer);

    checkThrowsContaining([] {
        (void)Level::parseDefinition({ "@engineer {\"cell\":[0,0,1]}",
            "@engineer {\"cell\":[0,0,1]}", "@layer 0", "...", "@layer 1", "C  " },
            "duplicate Engineer");
    }, "Duplicate engineer");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({ "@engineer {\"cell\":[1,0,1]}",
            "@layer 0", "...", "@layer 1", "CR " }, "Engineer on rock");
    }, "matching player");
}

void testWardrobeVariantsRoundTripAndRemainTraversable()
{
    TEST("wardrobeVariantsRoundTripAndRemainTraversable");
    const Level::Definition definition {
        .layers = {
            { "......." },
            { "C09+*/?" },
        },
        .character = CharacterType::Lorekeeper,
    };
    const std::vector<std::string> serialized =
        Level::serializeDefinition(definition);
    CHECK(Level::parseDefinition(serialized, "wardrobe round trip") ==
        definition);

    const Level level = Level::loadFromDefinition(definition, "wardrobes");
    const std::array<CharacterType, 6> characters {
        CharacterType::Lorekeeper,
        CharacterType::Rogue,
        CharacterType::Knight,
        CharacterType::Thief,
        CharacterType::Witch,
        CharacterType::Bard,
    };
    CHECK(level.wardrobes().size() == characters.size());
    for (std::size_t i = 0; i < characters.size(); ++i) {
        const GridPosition3 position { static_cast<int>(i + 1), 0, 1 };
        CHECK(level.isWalkable(position));
        const Level::Wardrobe* wardrobe = level.wardrobeAt(position);
        CHECK(wardrobe != nullptr);
        CHECK(wardrobe && wardrobe->character == characters[i]);
        CHECK(wardrobeTileForCharacter(characters[i]) ==
            level.tileAt(position.x, position.y, position.z));
    }
}

void testStoneWallVariantsRoundTripAndSupportUnits()
{
    TEST("stoneWallVariantsRoundTripAndSupportUnits");
    const Level::Definition definition {
        .layers = {
            { "........." },
            { "C#dfhikmr" },
            { "         " },
        },
    };
    const auto serialized = Level::serializeDefinition(definition);
    CHECK(Level::parseDefinition(serialized, "stone wall round trip") == definition);
    const Level level = Level::loadFromLines(serialized, "stone walls");
    const std::array walls {
        TileType::Wall, TileType::WallStone02, TileType::WallStone03,
        TileType::WallStone04, TileType::WallStone05, TileType::WallStone06,
        TileType::WallStone07, TileType::WallStone08,
    };
    CHECK(walls.size() == wallStoneVariantCount);
    CHECK(tileTypeToChar(TileType::Wall) == '#');
    for (std::size_t i = 0; i < walls.size(); ++i) {
        const int x = static_cast<int>(i + 1);
        const TileType tile = walls[i];
        CHECK(level.tileAt(x, 0, 1) == tile);
        CHECK(charToTileType(tileTypeToChar(tile)) == tile);
        CHECK(tileTypeFromName(tileTypeName(tile)) == tile);
        CHECK(tileTypeIsWall(tile));
        CHECK(wallStoneVariantFor(tile) == i);
        CHECK(tileTypeIsSolidBlock(tile));
        CHECK(tileTypeSupportsEntity(tile));
        CHECK(!tileTypeAllowsEntity(tile));
        CHECK(!tileTypeIsGround(tile));
        CHECK(!level.isWalkable({ x, 0, 1 }));
        CHECK(level.isWalkable({ x, 0, 2 }));
        CHECK(level.supportingTileAt({ x, 0, 2 }) == tile);
    }
    CHECK(!tileTypeIsWall(TileType::Ground));
    CHECK(!tileTypeIsWall(TileType::Rock));
}

void testWaterLayerMetadataAndTileResolution()
{
    TEST("waterLayerMetadataAndTileResolution");
    const std::vector<std::string> lines {
        "@water 0",
        "",
        "@layer 0",
        " . ",
        "",
        "@layer 1",
        "C  ",
    };
    const Level::Definition definition =
        Level::parseDefinition(lines, "water metadata");
    CHECK(definition.waterLayer == 0U);
    CHECK(definition.layers.size() == 2);
    CHECK(Level::serializeDefinition(definition) == lines);

    const Level level =
        Level::loadFromDefinition(definition, "water metadata");
    CHECK(level.waterLayer() == 0U);
    CHECK(level.authoredTileAt(0, 0, 0) == TileType::Air);
    CHECK(level.tileAt(0, 0, 0) == TileType::Water);
    CHECK(level.tileAt(1, 0, 0) == TileType::Ground);
    CHECK(level.tileAt(2, 0, 0) == TileType::Water);
    CHECK(level.width() == 3);
    CHECK(level.height() == 1);
    CHECK(level.isWalkable({ 0, 0, 1 }));
}

void testDecorationMetadataRoundTrip()
{
    TEST("decorationMetadataRoundTrip");
    const Level::Decoration decoration {
        .model = "Stone",
        .position = { 1.5f, 2.25f, 3.0f },
        .rotationDegrees = { 15.0f, -25.0f, 90.0f },
        .scale = { 0.5f, 1.25f, 2.0f },
        .pointLight = Level::Decoration::PointLight {
            .offset = { 0.1f, -0.2f, 0.8f },
            .color = { 0.25f, 0.5f, 1.0f },
            .intensity = 3.5f,
            .range = 7.0f,
            .castsShadows = true,
            .shadowBias = 0.004f,
            .shadowOpacity = 0.7f,
        },
    };
    const Level::Definition definition {
        .layers = {
            { "..." },
            { "C  " },
        },
        .decorations = { decoration },
    };

    const std::vector<std::string> serialized =
        Level::serializeDefinition(definition);
    CHECK(serialized.front().starts_with("@decoration {"));
    CHECK(serialized.front().find("\"light\"") != std::string::npos);
    CHECK(serialized[1].empty());
    CHECK(serialized[2] == "@layer 0");
    const Level::Definition parsed =
        Level::parseDefinition(serialized, "decoration round trip");
    CHECK(parsed == definition);

    const Level level =
        Level::loadFromDefinition(parsed, "decoration round trip");
    CHECK(level.decorations().size() == 1);
    CHECK(level.decorations().front() == decoration);
    CHECK(level.tileAt(1, 0, 1) == TileType::Air);
    CHECK(level.isWalkable({ 1, 0, 1 }));
}

void testSelectorMetadataRoundTripAndLookup()
{
    TEST("selectorMetadataRoundTripAndLookup");
    const Level::Definition definition {
        .layers = {
            { "..." },
            { "C  " },
        },
        .selectors = {
            {
                .id = 1,
                .cell = { 1, 0, 1 },
                .target = LevelLocation { .level = 2, .screen = 3 },
            },
            {
                .id = 4,
                .cell = { 2, 0, 1 },
                .target = std::nullopt,
            },
        },
    };

    const std::vector<std::string> serialized =
        Level::serializeDefinition(definition);
    CHECK(serialized[0] ==
        "@selector {\"cell\":[1,0,1],\"id\":1,\"target\":{\"level\":2,\"screen\":3}}");
    CHECK(serialized[1] ==
        "@selector {\"cell\":[2,0,1],\"id\":4,\"target\":null}");
    CHECK(serialized[2].empty());

    const Level::Definition parsed =
        Level::parseDefinition(serialized, "selector round trip");
    CHECK(parsed == definition);

    const Level level =
        Level::loadFromDefinition(parsed, "selector round trip");
    CHECK(level.selectors().size() == 2);
    CHECK(level.selectorAt({ 1, 0, 1 }) != nullptr);
    CHECK(level.selectorAt({ 1, 0, 1 })->id == 1);
    CHECK(level.selectorAt({ 1, 0, 1 })->target ==
        std::optional<LevelLocation>({ .level = 2, .screen = 3 }));
    CHECK(level.selectorAt({ 0, 0, 1 }) == nullptr);
    CHECK(level.tileAt(1, 0, 1) == TileType::Air);
    CHECK(level.isWalkable({ 1, 0, 1 }));
}

void testEnemyGateMetadataRoundTripAndValidation()
{
    TEST("enemy gate metadata round trip and validation");
    const auto definition = Level::parseDefinition({
        "@gate {\"cell\":[2,0,1],\"plates\":[],\"color\":[1,0.025,0.68],\"enemyGate\":true,\"startOpen\":true}",
        "@layer 0", "...", "@layer 1", "C G",
    }, "enemy gate");
    CHECK(charToTileType(definition.layers[1][0][2]) == TileType::EnemyGate);
    CHECK(definition.gates[0].enemyGate);
    CHECK(definition.gates[0].startOpen);
    const auto serialized = Level::serializeDefinition(definition);
    CHECK(serialized.back() == "C G");
    CHECK(Level::parseDefinition(serialized, "enemy gate round trip") == definition);
    const auto level = Level::loadFromDefinition(definition, "enemy gate runtime");
    CHECK(level.tileAt(2, 0, 1) == TileType::EnemyGate);
    CHECK(!level.isWalkable({ 2, 0, 1 }));
    CHECK(tileTypeFromName("Enemy Gate") == TileType::EnemyGate);
    checkThrowsContaining([] {
        (void)Level::parseDefinition({
            "@gate {\"cell\":[2,0,1],\"plates\":[[1,0,1]],\"color\":[1,0,1],\"enemyGate\":true}",
            "@layer 0", "...", "@layer 1", "CPG",
        }, "invalid enemy gate links");
    }, "cannot link");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({
            "@gate {\"cell\":[2,0,1],\"plates\":[],\"color\":[1,0,1],\"enemyGate\":\"yes\"}",
            "@layer 0", "...", "@layer 1", "C G",
        }, "invalid enemy gate mode");
    }, "must be true or false");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({
            "@gate {\"cell\":[9,0,1],\"plates\":[],\"color\":[1,0,1],\"enemyGate\":true}",
            "@layer 0", "...", "@layer 1", "C G",
        }, "invalid enemy gate cell");
    }, "inside the screen");
}

void testGateMetadataRoundTripAndValidation()
{
    TEST("gateMetadataRoundTripAndValidation");
    const Level::Definition definition {
        .layers = {
            { "...." },
            { "CPG " },
        },
        .gates = { Level::Gate {
            .cell = { 2, 0, 1 },
            .pressurePlates = { { 1, 0, 1 } },
            .color = { 0.2f, 0.65f, 1.0f },
        } },
    };
    const std::vector<std::string> serialized =
        Level::serializeDefinition(definition);
    CHECK(serialized.front().starts_with("@gate "));
    const Level::Definition parsed =
        Level::parseDefinition(serialized, "gate round trip");
    CHECK(parsed == definition);

    const Level level = Level::loadFromDefinition(parsed, "gate level");
    CHECK(tileTypeToChar(TileType::Gate) == 'G');
    CHECK(charToTileType('G') == TileType::Gate);
    CHECK(level.gates().size() == 1);
    CHECK(level.gateAt({ 2, 0, 1 }) == &level.gates().front());
    CHECK(level.gateForPressurePlate({ 1, 0, 1 }) ==
        &level.gates().front());
    CHECK(!level.isWalkable({ 2, 0, 1 }));

    checkThrowsContaining([] {
        (void)Level::loadFromDefinition({
            .layers = {
                { "..." },
                { "C G" },
            },
        }, "gate missing metadata");
    }, "requires an '@gate'");
    checkThrowsContaining([] {
        (void)Level::loadFromDefinition({
            .layers = {
                { "..." },
                { "C.G" },
            },
            .gates = { Level::Gate {
                .cell = { 2, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
            } },
        }, "gate bad link");
    }, "Pressure, Button or Lever tiles");
}

void testRotatorMetadataRoundTripAndValidation()
{
    TEST("rotatorMetadataRoundTripAndValidation");
    const Level::Definition definition {
        .layers = {
            { "....." },
            { "CP)(G" },
        },
        .gates = { Level::Gate {
            .cell = { 4, 0, 1 },
            .pressurePlates = { { 1, 0, 1 } },
        } },
        .rotators = {
            Level::Rotator {
                .cell = { 2, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
                .color = { 0.9f, 0.3f, 0.2f },
            },
            Level::Rotator { .cell = { 3, 0, 1 } },
        },
    };
    const std::vector<std::string> serialized =
        Level::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const std::string& line) {
        return line.starts_with("@rotator ");
    }) == 2);
    const Level::Definition parsed =
        Level::parseDefinition(serialized, "rotator round trip");
    CHECK(parsed == definition);

    const Level level = Level::loadFromDefinition(parsed, "rotator level");
    CHECK(tileTypeToChar(TileType::RotatorClockwise) == ')');
    CHECK(tileTypeToChar(TileType::RotatorCounterClockwise) == '(');
    CHECK(charToTileType(')') == TileType::RotatorClockwise);
    CHECK(charToTileType('(') == TileType::RotatorCounterClockwise);
    CHECK(rotatorQuarterTurns(TileType::RotatorClockwise) == 1);
    CHECK(rotatorQuarterTurns(TileType::RotatorCounterClockwise) == -1);
    CHECK(!rotatorQuarterTurns(TileType::PressurePlate));
    CHECK(level.rotators().size() == 2);
    CHECK(level.rotatorAt({ 2, 0, 1 }) == &level.rotators().front());
    CHECK(level.rotatorForPressurePlate({ 1, 0, 1 }) ==
        &level.rotators().front());
    CHECK(level.isWalkable({ 2, 0, 1 }));
    CHECK(level.isWalkable({ 3, 0, 1 }));
    // A plate linked to both a gate and a rotator takes the gate's color.
    CHECK(level.pressurePlateLinkColor({ 1, 0, 1 }) ==
        std::optional<Vec3>(level.gates().front().color));

    checkThrowsContaining([] {
        (void)Level::loadFromDefinition({
            .layers = {
                { "..." },
                { "C )" },
            },
        }, "rotator missing metadata");
    }, "requires an '@rotator'");
    checkThrowsContaining([] {
        (void)Level::loadFromDefinition({
            .layers = {
                { "..." },
                { "C.)" },
            },
            .rotators = { Level::Rotator {
                .cell = { 2, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
            } },
        }, "rotator bad link");
    }, "Pressure, Button or Lever tiles");
    checkThrowsContaining([] {
        (void)Level::loadFromDefinition({
            .layers = {
                { "..." },
                { "CP." },
            },
            .rotators = { Level::Rotator {
                .cell = { 2, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
            } },
        }, "rotator record without tile");
    }, "must contain a Rotator tile");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            {
                "@layer 0",
                "...",
                "@rotator {\"cell\":[2,0,1],\"plates\":[],\"color\":[2,0,0]}",
            },
            "rotator after layer");
    }, "before '@layer 0'");
}

void testElevatorMetadataRoundTripAndValidation()
{
    TEST("elevatorMetadataRoundTripAndValidation");
    const Level::Definition definition {
        .layers = {
            { "....=" },
            { "CP.  " },
            { "     " },
            { "     " },
        },
        .elevators = { Level::Elevator {
            .cell = { 4, 0, 0 },
            .pressurePlates = { { 1, 0, 1 } },
            .color = { 0.2f, 0.4f, 0.9f },
            .levels = { 0, 3, 2 },
        } },
    };
    const std::vector<std::string> serialized =
        Level::serializeDefinition(definition);
    const auto record = std::ranges::find_if(
        serialized,
        [](const std::string& line) { return line.starts_with("@elevator "); });
    CHECK(record != serialized.end());
    // Stops keep their authored travel order.
    CHECK(record != serialized.end() &&
        record->find("\"levels\":[0,3,2]") != std::string::npos);
    const Level::Definition parsed =
        Level::parseDefinition(serialized, "elevator round trip");
    CHECK(parsed == definition);

    const Level level = Level::loadFromDefinition(parsed, "elevator level");
    CHECK(tileTypeToChar(TileType::Elevator) == '=');
    CHECK(charToTileType('=') == TileType::Elevator);
    CHECK(tileTypeIsElevator(TileType::Elevator));
    CHECK(tileTypeIsSolidBlock(TileType::Elevator));
    CHECK(!tileTypeAllowsEntity(TileType::Elevator));
    CHECK(level.elevators().size() == 1);
    CHECK(level.elevatorAt({ 4, 0, 0 }) == &level.elevators().front());
    CHECK(level.elevatorForPressurePlate({ 1, 0, 1 }) ==
        &level.elevators().front());
    CHECK(level.elevators().front().startStop() == 0);
    CHECK(level.pressurePlateLinkColor({ 1, 0, 1 }) ==
        std::optional<Vec3>(definition.elevators.front().color));
    // The platform's starting cell supports a unit like any block.
    CHECK(level.isWalkable({ 4, 0, 1 }));

    const auto loadWith = [](std::vector<int> levels, std::string top) {
        return [levels = std::move(levels), top = std::move(top)] {
            (void)Level::loadFromDefinition({
                .layers = {
                    { "..=" },
                    { "CP " },
                    { std::string(top) },
                },
                .elevators = { Level::Elevator {
                    .cell = { 2, 0, 0 },
                    .pressurePlates = { { 1, 0, 1 } },
                    .levels = levels,
                } },
            }, "elevator validation");
        };
    };
    checkThrowsContaining(loadWith({ 1, 2 }, "   "), "include the layer");
    checkThrowsContaining(loadWith({ 0, 3 }, "   "), "existing layers");
    checkThrowsContaining(loadWith({ 0, 2, 0 }, "   "), "more than once");
    checkThrowsContaining(loadWith({}, "   "), "at least one stop");
    checkThrowsContaining(loadWith({ 0, -1 }, "   "), "must not be negative");
    checkThrowsContaining([] {
        (void)Level::loadFromDefinition({
            .layers = { { "..=" }, { "C  " } },
        }, "elevator missing metadata");
    }, "requires an '@elevator'");
    checkThrowsContaining([] {
        (void)Level::loadFromDefinition({
            .layers = { { "..." }, { "CP " } },
            .elevators = { Level::Elevator {
                .cell = { 2, 0, 0 },
                .levels = { 0 },
            } },
        }, "elevator record without tile");
    }, "must contain an Elevator tile");
    checkThrowsContaining([] {
        (void)Level::loadFromDefinition({
            .layers = { { "..=" }, { "C. " } },
            .elevators = { Level::Elevator {
                .cell = { 2, 0, 0 },
                .pressurePlates = { { 1, 0, 1 } },
                .levels = { 0 },
            } },
        }, "elevator bad link");
    }, "Pressure, Button or Lever tiles");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            {
                "@elevator {\"cell\":[2,0,0],\"plates\":[],\"color\":[1,1,1]}",
                "@layer 0",
                "..=",
            },
            "elevator without levels");
    }, "'levels'");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            {
                "@layer 0",
                "..=",
                "@elevator {\"cell\":[2,0,0],\"plates\":[],\"color\":[1,1,1],\"levels\":[0]}",
            },
            "elevator after layer");
    }, "before '@layer 0'");
}

void testGateStartOpenRoundTrips()
{
    TEST("gateStartOpenRoundTrips");
    const Level::Definition definition {
        .layers = { { "...." }, { "CPGG" } },
        .gates = {
            Level::Gate {
                .cell = { 2, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
            },
            Level::Gate {
                .cell = { 3, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
                .startOpen = true,
            },
        },
    };
    const std::vector<std::string> serialized =
        Level::serializeDefinition(definition);
    // Only the start-open gate writes the field, so older screens are
    // unchanged by a save.
    CHECK(std::ranges::count_if(serialized, [](const std::string& line) {
        return line.find("startOpen") != std::string::npos;
    }) == 1);
    const Level::Definition parsed =
        Level::parseDefinition(serialized, "start-open round trip");
    CHECK(parsed == definition);
    const Level level = Level::loadFromDefinition(parsed, "start-open level");
    CHECK(!level.gateAt({ 2, 0, 1 })->startOpen);
    CHECK(level.gateAt({ 3, 0, 1 })->startOpen);

    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            {
                "@gate {\"cell\":[1,0,0],\"plates\":[],\"color\":[1,1,1],\"startOpen\":1}",
                "@layer 0",
                ".G",
            },
            "start-open not a boolean");
    }, "'startOpen'");
}

void testEditorLinkColorsRoundTripAndDoNotAffectGameplay()
{
    TEST("editorLinkColorsRoundTripAndDoNotAffectGameplay");
    const Level::Definition definition {
        .layers = { { "...." }, { "CPPG" } },
        .gates = { Level::Gate {
            .cell = { 3, 0, 1 },
            .pressurePlates = { { 1, 0, 1 } },
        } },
        .linkColors = { Level::LinkColor {
            .cell = { 2, 0, 1 },
            .color = { 0.1f, 0.9f, 0.2f },
        } },
    };
    const std::vector<std::string> serialized =
        Level::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const std::string& line) {
        return line.starts_with("@linkcolor ");
    }) == 1);
    const Level::Definition parsed =
        Level::parseDefinition(serialized, "link color round trip");
    CHECK(parsed == definition);
    // Gameplay reads only the explicit plate list.
    const Level level = Level::loadFromDefinition(parsed, "link color level");
    CHECK(level.gateAt({ 3, 0, 1 })->pressurePlates ==
        (std::vector<GridPosition3> { { 1, 0, 1 } }));
    CHECK(!level.pressurePlateLinkColor(GridPosition3 { 2, 0, 1 }).has_value());

    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            {
                "@linkcolor {\"cell\":[1,0,1],\"color\":[2,0,0]}",
                "@layer 0",
                "...",
            },
            "bad link color");
    }, "from zero to one");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            {
                "@layer 0",
                "...",
                "@linkcolor {\"cell\":[1,0,1],\"color\":[1,0,0]}",
            },
            "late link color");
    }, "before '@layer 0'");
}

void testLinkGroupNamesRoundTripWithoutChangingGameplay()
{
    TEST("linkGroupNamesRoundTripWithoutChangingGameplay");
    const Vec3 color { 0.25f, 0.5f, 0.75f };
    const Level::Definition legacy {
        .layers = { { "...." }, { "CPRG" } },
        .gates = { Level::Gate {
            .cell = { 3, 0, 1 },
            .pressurePlates = { { 1, 0, 1 } },
            .color = color,
        } },
        .objectLinks = { Level::ObjectLink {
            .cell = { 2, 0, 1 },
            .color = color,
        } },
    };
    CHECK(Level::parseDefinition(Level::serializeDefinition(legacy), "legacy links")
        .linkGroupNames.empty());
    Level::Definition named = legacy;
    const Level::LinkGroupName device { .color = color, .name = "Porte \xc3\xa9troite" };
    const Level::LinkGroupName object {
        .kind = Level::LinkGroupKind::Object,
        .color = color,
        .name = "Counterweight",
    };
    named.linkGroupNames = { object, device };
    const auto serialized = Level::serializeDefinition(named);
    const auto parsed = Level::parseDefinition(serialized, "named links");
    CHECK(parsed.linkGroupNames == (std::vector { device, object }));
    CHECK(Level::serializeDefinition(parsed) == serialized);
    CHECK(parsed.gates == legacy.gates);
    CHECK(parsed.objectLinks == legacy.objectLinks);
    CHECK(solution::levelDigest(parsed) == solution::levelDigest(legacy));
    const Level level = Level::loadFromDefinition(parsed, "named links");
    CHECK(level.gateAt({ 3, 0, 1 })->pressurePlates ==
        (std::vector<GridPosition3> { { 1, 0, 1 } }));
    CHECK(level.movableLinkColor(0) == std::optional(color));

    Level::Definition flat = Level::parseDefinition({ "C." }, "flat screen");
    flat.linkGroupNames.push_back(device);
    CHECK(Level::parseDefinition(Level::serializeDefinition(flat), "flat named screen") == flat);
}

void testLinkGroupNameValidation()
{
    TEST("linkGroupNameValidation");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({
            R"(@linkname {"color":[0.25,0.5,0.75],"name":"First"})",
            R"(@linkname {"color":[0.251,0.5,0.75],"kind":"device","name":"Second"})",
            "@layer 0",
            "C.",
        }, "duplicate names");
    }, "duplicate names");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({
            "@layer 0",
            "C.",
            R"(@linkname {"color":[0,0,0],"name":"Late"})",
        }, "late name");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({
            R"(@linkname {"color":[0,0,0],"kind":"portal","name":"Wrong kind"})",
            "@layer 0",
            "C.",
        }, "wrong kind");
    }, "'kind'");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({
            R"(@linkname {"color":[-0.5,0,0],"name":"Wrong color"})",
            "@layer 0",
            "C.",
        }, "wrong color");
    }, "from zero to one");
    CHECK(!Level::isValidLinkGroupName(""));
    CHECK(!Level::isValidLinkGroupName("   "));
    CHECK(!Level::isValidLinkGroupName("First\nSecond"));
    CHECK(!Level::isValidLinkGroupName("First\xe2\x80\xa8Second"));
    CHECK(!Level::isValidLinkGroupName("Invalid \xc0"));
    CHECK(!Level::isValidLinkGroupName(std::string(Level::maxLinkGroupNameBytes + 1, 'a')));
    CHECK(Level::isValidLinkGroupName(std::string(Level::maxLinkGroupNameBytes, 'a')));
}

void testObjectLinksRoundTripAndValidateMovableCells()
{
    TEST("objectLinksRoundTripAndValidateMovableCells");
    const Vec3 blue { 0.2f, 0.4f, 1.0f };
    const Level::Definition definition {
        .layers = { { "....." }, { "CR n " } },
        .objectLinks = {
            { .cell = { 1, 0, 1 }, .color = blue },
            { .cell = { 3, 0, 1 }, .color = blue },
        },
    };
    const std::vector<std::string> serialized =
        Level::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const std::string& line) {
        return line.starts_with("@objectlink ");
    }) == 2);
    const Level::Definition parsed =
        Level::parseDefinition(serialized, "object link round trip");
    CHECK(parsed == definition);

    const Level level = Level::loadFromDefinition(parsed, "object link level");
    CHECK(level.objectLinks() == definition.objectLinks);
    CHECK(level.movableLinkColor(0) == std::optional<Vec3>(blue));
    CHECK(level.movableLinkColor(1) == std::optional<Vec3>(blue));
    CHECK(level.movablesAreLinked(0, 1));
    CHECK(!level.movablesAreLinked(0, 99));

    checkThrowsContaining([] {
        (void)Level::loadFromDefinition({
            .layers = { { "..." }, { "C  " } },
            .objectLinks = {
                { .cell = { 1, 0, 1 }, .color = { 1.0f, 0.0f, 0.0f } },
            },
        }, "object link without object");
    }, "must contain a movable object");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            {
                "@objectlink {\"cell\":[1,0,1],\"color\":[2,0,0]}",
                "@layer 0",
                "...",
            },
            "bad object link color");
    }, "from zero to one");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            {
                "@layer 0",
                "...",
                "@objectlink {\"cell\":[1,0,1],\"color\":[1,0,0]}",
            },
            "late object link");
    }, "before '@layer 0'");
}

void testOrganicPropertyIdentifiesCharactersCrystalsAndTurrets()
{
    TEST("organicPropertyIdentifiesCharactersCrystalsAndTurrets");
    constexpr std::array organicTypes {
        TileType::Player, TileType::Rogue, TileType::Knight, TileType::Thief,
        TileType::Witch, TileType::Bard, TileType::Cleric, TileType::Ranger,
        TileType::Druid, TileType::Engineer, TileType::Enemy,
        TileType::Crystal, TileType::SkippingCrystal,
        TileType::TurretNorth, TileType::TurretEast,
        TileType::TurretSouth, TileType::TurretWest,
    };
    for (const auto& definition : tileTypeDefinitions()) {
        const bool expected = std::ranges::find(organicTypes, definition.type) !=
            organicTypes.end();
        CHECK(tileTypeIsOrganic(definition.type) == expected);
        CHECK(tileTypeHasProperty(definition.type, TileProperty::Organic) == expected);
        CHECK(hasProperty(definition.properties, TileProperty::Organic) == expected);
    }
    CHECK(!tileTypeIsOrganic(TileType::Count));
}

void testPlatePropertyAndCoveredPlateRecords()
{
    TEST("platePropertyAndCoveredPlateRecords");
    for (const TileType plate : {
             TileType::PressurePlate,
             TileType::End,
             TileType::RotatorClockwise,
             TileType::RotatorCounterClockwise,
         }) {
        CHECK(tileTypeIsPlate(plate));
        CHECK(tileTypeHasProperty(plate, TileProperty::Plate));
        CHECK(tileTypeIsSurfaceEntity(plate));
        CHECK(!tileTypeCanStandOnPlate(plate));
    }
    for (const TileType other : {
             TileType::Ground, TileType::Wall, TileType::Gate,
             TileType::Rock, TileType::MagicMirrorNorthWest, TileType::Rogue,
         }) {
        CHECK(!tileTypeIsPlate(other));
    }
    for (const TileType occupant : {
             TileType::Rock, TileType::Ice, TileType::Enemy,
             TileType::TurretEast, TileType::Knight, TileType::Player,
             TileType::MagicMirrorSouthEast,
         }) {
        CHECK(tileTypeCanStandOnPlate(occupant));
    }
    CHECK(!tileTypeCanStandOnPlate(TileType::Wall));
    CHECK(!tileTypeCanStandOnPlate(TileType::Air));
    CHECK(tileTypeFromName("Rotator Counter-Clockwise") ==
        TileType::RotatorCounterClockwise);
    CHECK(!tileTypeFromName("Not A Tile"));

    const Level::Definition definition {
        .layers = {
            { "......" },
            { "QPR1(E" },
        },
        .rotators = {
            Level::Rotator {
                .cell = { 3, 0, 1 },
                .pressurePlates = { { 1, 0, 1 }, { 2, 0, 1 } },
            },
            Level::Rotator { .cell = { 4, 0, 1 } },
        },
        .plates = {
            Level::Plate { .cell = { 2, 0, 1 }, .tile = TileType::PressurePlate },
            Level::Plate { .cell = { 0, 0, 1 }, .tile = TileType::End },
            Level::Plate { .cell = { 3, 0, 1 }, .tile = TileType::RotatorClockwise },
        },
    };
    const std::vector<std::string> serialized =
        Level::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const std::string& line) {
        return line.starts_with("@plate ");
    }) == 3);
    const Level::Definition parsed =
        Level::parseDefinition(serialized, "plate round trip");
    // Parsing puts records in canonical cell order.
    CHECK(parsed.plates.size() == 3);
    CHECK(parsed.plates.front().cell == GridPosition3({ 0, 0, 1 }));
    CHECK(Level::serializeDefinition(parsed) == serialized);

    const Level level = Level::loadFromDefinition(parsed, "plate level");
    CHECK(level.coveredPlates().size() == 3);
    // A unit standing on a plate leaves the plate in the static grid.
    CHECK(level.tileAt(0, 0, 1) == TileType::End);
    CHECK(level.tileAt(2, 0, 1) == TileType::PressurePlate);
    // Mirrors leave their plate in the static grid, just like other units.
    CHECK(level.tileAt(3, 0, 1) == TileType::RotatorClockwise);
    CHECK(level.plateAt({ 3, 0, 1 }) == TileType::RotatorClockwise);
    CHECK(level.plateAt({ 4, 0, 1 }) == TileType::RotatorCounterClockwise);
    CHECK(level.plateAt({ 5, 0, 1 }) == TileType::End);
    CHECK(!level.plateAt({ 0, 0, 0 }));
    CHECK(level.pressurePlates().size() == 2);
    CHECK(level.ends().size() == 2);
    CHECK(level.movableTiles().size() == 2);
    CHECK(level.playerStarts().front().position == GridPosition3({ 0, 0, 1 }));

    const auto plateUnder = [](char occupant, TileType plate) {
        std::string row = "Q ";
        row += occupant;
        return Level::Definition {
            .layers = { { "..." }, { row } },
            .plates = { Level::Plate { .cell = { 2, 0, 1 }, .tile = plate } },
        };
    };
    // Pushing the mirror away exposes the End for a hero.
    const Level coveredEnd = Level::loadFromDefinition(
        plateUnder('1', TileType::End), "end under mirror");
    CHECK(coveredEnd.ends().size() == 1);
    CHECK(coveredEnd.plateAt({ 2, 0, 1 }) == TileType::End);

    checkThrowsContaining([&] {
        (void)Level::loadFromDefinition(
            plateUnder('#', TileType::PressurePlate), "plate under wall");
    }, "beneath a unit or mirror");
    checkThrowsContaining([&] {
        (void)Level::loadFromDefinition(
            plateUnder(' ', TileType::PressurePlate), "plate under air");
    }, "beneath a unit or mirror");
    checkThrowsContaining([&] {
        (void)Level::loadFromDefinition({
            .layers = { { "..." }, { "Q R" } },
            .plates = { Level::Plate { .cell = { 7, 0, 1 } } },
        }, "plate outside board");
    }, "beneath a unit or mirror");
    checkThrowsContaining([&] {
        (void)Level::loadFromDefinition(
            plateUnder('R', TileType::RotatorClockwise), "rotator plate without record");
    }, "requires an '@rotator'");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            {
                "@plate {\"cell\":[1,0,1],\"tile\":\"Wall\"}",
                "",
                "@layer 0",
                "..",
            },
            "non-plate record");
    }, "must name a plate tile");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            {
                "@plate {\"cell\":[1,0,1],\"tile\":\"End\"}",
                "@plate {\"cell\":[1,0,1],\"tile\":\"Pressure\"}",
                "",
                "@layer 0",
                "..",
            },
            "duplicate plate");
    }, "more than one plate record");
}

void testParserRejectsMalformedStructure()
{
    TEST("parserRejectsMalformedStructure");
    checkThrowsContaining([] { (void)Level::parseLayerRows({}, "empty"); }, "Level is empty");
    checkThrowsContaining([] {
        (void)Level::parseLayerRows({ "@layer 1", "C" }, "bad start");
    }, "sequential");
    checkThrowsContaining([] {
        (void)Level::parseLayerRows({ "@layer 0", "C", "@layer 2", "." }, "gap");
    }, "sequential");
    checkThrowsContaining([] {
        (void)Level::parseLayerRows({ "C", "@layer 0", "." }, "early data");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Level::parseLayerRows({ "@layer 0", "C", "@layer 1", "" }, "empty layer");
    }, "Every layer");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({ "@water 0", "C" }, "water legacy");
    }, "requires explicit");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@decoration {}", "C" }, "decoration legacy");
    }, "requires explicit");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@selector {}", "C" }, "selector legacy");
    }, "requires explicit");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@character wizard", "@layer 0", "C" },
            "unknown character");
    }, "expected '@character lorekeeper'");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@character rogue", "@character knight", "@layer 0", "C" },
            "duplicate character");
    }, "more than one '@character'");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@layer 0", "C", "@character rogue" },
            "late character");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@water nope", "@layer 0", "C" },
            "bad water");
    }, "expected '@water N'");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@water 0", "@water 0", "@layer 0", "C" },
            "duplicate water");
    }, "more than one");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@water 1", "@layer 0", "C" },
            "missing water layer");
    }, "existing layer");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@layer 0", "C", "@water 0" },
            "late water");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@decoration not-json", "@layer 0", "C" },
            "bad decoration json");
    }, "Invalid decoration JSON");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@decoration {\"model\":\"Stone\",\"position\":[0,0,0],"
              "\"rotation\":[0,0,0],\"scale\":[1,0,1]}",
              "@layer 0", "C" },
            "zero decoration scale");
    }, "greater than zero");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@decoration {\"model\":\"Lamp\",\"position\":[0,0,0],"
              "\"rotation\":[0,0,0],\"scale\":[1,1,1],"
              "\"light\":{\"offset\":[0,0,1],\"color\":[1,1,1],"
              "\"intensity\":2,\"range\":0,\"castsShadows\":true,"
              "\"shadowBias\":0.01,\"shadowOpacity\":1}}",
              "@layer 0", "C" },
            "zero point light range");
    }, "out of range");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@layer 0", "C",
              "@decoration {\"model\":\"Stone\",\"position\":[0,0,0],"
              "\"rotation\":[0,0,0],\"scale\":[1,1,1]}" },
            "late decoration");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@selector not-json", "@layer 0", "C" },
            "bad selector json");
    }, "Invalid selector JSON");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@selector {\"id\":0,\"cell\":[0,0,0],\"target\":null}",
              "@layer 0", "C" },
            "zero selector id");
    }, "greater than zero");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@selector {\"id\":1,\"cell\":[0,-1,0],\"target\":null}",
              "@layer 0", "C" },
            "negative selector cell");
    }, "must not be negative");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@selector {\"id\":1,\"cell\":[0,0,0],\"target\":null}",
              "@selector {\"id\":1,\"cell\":[1,0,0],\"target\":null}",
              "@layer 0", "C." },
            "duplicate selector id");
    }, "duplicate selector id");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@selector {\"id\":1,\"cell\":[0,0,0],\"target\":null}",
              "@selector {\"id\":2,\"cell\":[0,0,0],\"target\":null}",
              "@layer 0", "C" },
            "duplicate selector cell");
    }, "more than one selector at cell");
    checkThrowsContaining([] {
        (void)Level::parseDefinition(
            { "@layer 0", "C",
              "@selector {\"id\":1,\"cell\":[0,0,0],\"target\":null}" },
            "late selector");
    }, "before '@layer 0'");
}

void testLevelValidationErrors()
{
    TEST("levelValidationErrors");
    constexpr char unknownTile = [] {
        for (int byte = 255; byte >= 0; --byte) {
            const char candidate = static_cast<char>(byte);
            if (!tileTypeDefinitionsContainCharacter(candidate)) return candidate;
        }
        return char {};
    }();
    static_assert(!tileTypeDefinitionsContainCharacter(unknownTile));
    checkThrowsContaining([] {
        (void)Level::loadFromLayers({}, "no layers");
    }, "no layers");
    checkThrowsContaining([] {
        (void)Level::loadFromLayers({ { "" } }, "no tiles");
    }, "no tiles");
    checkThrowsContaining([] {
        (void)Level::loadFromLayers({ { "..." } }, "no player");
    }, "missing a hero");
    const Level multipleHeroes = Level::loadFromLayers(
        { { "QKUHB" } }, "multiple heroes");
    CHECK(multipleHeroes.playerStarts().size() == 5);
    CHECK(multipleHeroes.playerStarts()[0].character == CharacterType::Rogue);
    CHECK(multipleHeroes.playerStarts()[1].character == CharacterType::Knight);
    CHECK(multipleHeroes.playerStarts()[2].character == CharacterType::Thief);
    CHECK(multipleHeroes.playerStarts()[3].character == CharacterType::Witch);
    CHECK(multipleHeroes.playerStarts()[4].character == CharacterType::Bard);
    checkThrowsContaining([] {
        (void)Level::loadFromLayers({ { std::string("C") + unknownTile } }, "unknown tile");
    }, "Unknown level tile");
    checkThrowsContaining([] {
        (void)Level::loadFromLayers({ { "..." }, { "LC " } }, "unsupported ladder");
    }, "same layer");
    checkThrowsContaining([] {
        (void)Level::loadFromLayers(
            { { "." }, { "C" } },
            "unsupported selector",
            std::nullopt,
            {},
            { Level::ScreenSelector {
                .id = 1,
                .cell = { 0, 0, 0 },
            } });
    }, "supported walkable cell");
}

void testMinecartMetadataRoutesAndValidation()
{
    TEST("minecartMetadataRoutesAndValidation");
    // The shared corner GLB is authored north-west. These rotations must
    // agree with the connector masks or a track can look joined in the editor
    // while route construction sees it as disconnected.
    CHECK(railOrientationQuarterTurns(TileType::RailCornerNorthWest) == 0U);
    CHECK(railOrientationQuarterTurns(TileType::RailCornerNorthEast) == 1U);
    CHECK(railOrientationQuarterTurns(TileType::RailCornerSouthEast) == 2U);
    CHECK(railOrientationQuarterTurns(TileType::RailCornerSouthWest) == 3U);
    const Level::Definition eastDefinition {
        .layers = {
            { "......" },
            { "_-M-_C" },
        },
        .plates = {
            { .cell = { 2, 0, 1 }, .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Level::Minecart {
            .cell = { 2, 0, 1 },
            .pressurePlates = {},
            .initialDirection = 1,
        } },
        .character = CharacterType::Rogue,
    };
    const std::vector<std::string> serialized =
        Level::serializeDefinition(eastDefinition);
    CHECK(Level::parseDefinition(serialized, "minecart round trip") ==
        eastDefinition);

    const Level east = Level::loadFromDefinition(eastDefinition, "east route");
    CHECK(east.minecarts().size() == 1);
    CHECK(east.minecartRoutes()[0].stops ==
        (std::vector<GridPosition3> {
            { 2, 0, 1 }, { 4, 0, 1 },
        }));
    CHECK(!east.minecartRoutes()[0].loop);

    Level::Definition westDefinition = eastDefinition;
    westDefinition.minecarts[0].initialDirection = 3;
    const Level west = Level::loadFromDefinition(westDefinition, "west route");
    CHECK(west.minecartRoutes()[0].stops ==
        (std::vector<GridPosition3> {
            { 2, 0, 1 }, { 0, 0, 1 },
        }));

    const Level loop = Level::loadFromDefinition({
        .layers = {
            { "....", "....", "...." },
            { "6M7C", "| !P", "5_8." },
        },
        .plates = {
            { .cell = { 1, 0, 1 }, .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Level::Minecart {
            .cell = { 1, 0, 1 },
            .pressurePlates = { { 3, 1, 1 } },
            .initialDirection = 1,
        } },
        .character = CharacterType::Rogue,
    }, "loop route");
    CHECK(loop.minecartRoutes()[0].loop);
    CHECK(loop.minecartRoutes()[0].stops ==
        (std::vector<GridPosition3> {
            { 1, 0, 1 }, { 2, 1, 1 }, { 1, 2, 1 },
        }));

    Level::Definition missingStop = eastDefinition;
    missingStop.plates.clear();
    checkThrowsContaining([&] {
        (void)Level::loadFromDefinition(missingStop, "missing stop");
    }, "on top of a Rail Stop");

    Level::Definition wrongDirection = eastDefinition;
    wrongDirection.minecarts[0].initialDirection = 0;
    checkThrowsContaining([&] {
        (void)Level::loadFromDefinition(wrongDirection, "wrong direction");
    }, "must follow its starting Rail Stop");
}

void testRaggedLayersNormalizeToAir()
{
    TEST("raggedLayersNormalizeToAir");
    const Level level = Level::loadFromLayers({
        { "....", ".." },
        { "C", " R#" },
    }, "ragged");

    CHECK(level.width() == 4);
    CHECK(level.height() == 2);
    CHECK(level.depth() == 2);
    CHECK(level.playerStart() == GridPosition3({ 0, 0, 1 }));
    CHECK(level.movableTiles().size() == 1);
    CHECK(level.movableTiles()[0].position == GridPosition3({ 1, 1, 1 }));
    CHECK(level.tileAt(0, 0, 1) == TileType::Air);
    CHECK(level.tileAt(1, 1, 1) == TileType::Air);
    CHECK(level.tileAt(3, 1, 1) == TileType::Air);
    CHECK(level.supportingTileAt({ 0, 0, 1 }) == TileType::Ground);
    CHECK(level.isWalkable({ 0, 0, 1 }));
    CHECK(!level.isWalkable({ 3, 1, 1 }));
    CHECK(!level.inBounds({ -1, 0, 0 }));
    CHECK(!level.supportingTileAt({ 0, 0, 0 }));
}

void testDecorativeTileIsSerializedAndGameplayTransparent()
{
    TEST("decorativeTileIsSerializedAndGameplayTransparent");
    CHECK(tileTypeToChar(TileType::Decorative) == 'D');
    CHECK(charToTileType('D') == TileType::Decorative);
    CHECK(tileTypeName(TileType::Decorative) == "Decorative Block");
    CHECK(tileTypeAllowsEntity(TileType::Decorative));
    CHECK(!tileTypeIsSolidBlock(TileType::Decorative));
    CHECK(!tileTypeSupportsEntity(TileType::Decorative));
    CHECK(!tileTypeOccupiesLevelCell(TileType::Decorative));
    CHECK(!tileTypeAffectsCameraFit(TileType::Decorative));

    const Level::LayerRows layers {
        { "..." },
        { "CD " },
    };
    const Level level = Level::loadFromLayers(layers, "decorative tile");
    CHECK(level.tileAt(1, 0, 1) == TileType::Decorative);
    CHECK(level.isWalkable({ 1, 0, 1 }));
    CHECK(Level::parseLayerRows(
        Level::serializeLayerRows(layers), "decorative round trip") == layers);
}

void testLadderRequiresSameLayerGround()
{
    TEST("ladderRequiresSameLayerGround");
    const Level level = Level::loadFromLayers({
        { "..." },
        { "L.C" },
    }, "valid ladder");
    CHECK(level.tileAt(0, 0, 1) == TileType::Ladder);
    CHECK(level.tileAt(1, 0, 1) == TileType::Ground);
}

void testFileLoadingHandlesCrLfAndMissingFiles()
{
    TEST("fileLoadingHandlesCrLfAndMissingFiles");
    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root = std::filesystem::temp_directory_path() /
        ("sokoban_level_tests_" + std::to_string(unique));
    const std::filesystem::path path = root / "windows.scr";
    std::filesystem::create_directories(root);
    {
        std::ofstream file(path, std::ios::binary);
        file << "@layer 0\r\n..\r\n\r\n@layer 1\r\nC \r\n";
    }

    const Level level = Level::loadFromFile(path);
    CHECK(level.width() == 2);
    CHECK(level.height() == 1);
    CHECK(level.depth() == 2);
    CHECK(level.playerStart() == GridPosition3({ 0, 0, 1 }));
    checkThrowsContaining([&] {
        (void)Level::loadFromFile(root / "missing.scr");
    }, "Failed to open");

    std::error_code error;
    std::filesystem::remove_all(root, error);
}

void testPortalMetadata()
{
    TEST("portalMetadataRoundTripsAndValidatesCells");
    const Level::Definition definition {
        .layers = { { ".....", "....." }, { "CO   ", "   O " } },
        .portals = { { .cell = { 1, 0, 1 }, .color = { 0.2f, 0.4f, 1.0f } },
                     { .cell = { 3, 1, 1 }, .color = { 0.2f, 0.4f, 1.0f } } },
    };
    const auto lines = Level::serializeDefinition(definition);
    const auto parsed = Level::parseDefinition(lines, "portal metadata");
    CHECK(parsed == definition);
    CHECK(
        Level::loadFromDefinition(parsed, "portals").portalExit({ 1, 0, 1 }) ==
        GridPosition3({ 3, 1, 1 }));
    auto invalid = definition;
    invalid.portals[0].cell = { 0, 0, 1 };
    checkThrowsContaining(
        [&] { (void)Level::loadFromDefinition(invalid, "bad cell"); },
        "Portal metadata cell");
    invalid = definition;
    invalid.portals.push_back(invalid.portals.front());
    checkThrowsContaining(
        [&] { (void)Level::loadFromDefinition(invalid, "duplicate"); },
        "same cell");
    invalid = definition;
    invalid.portals[0].color.x = 2.0f;
    checkThrowsContaining(
        [&] { (void)Level::loadFromDefinition(invalid, "invalid color"); },
        "zero to one");
    CHECK(tileTypeIsPlate(TileType::PortalNorth));
    CHECK(tileTypeAllowsEntity(TileType::PortalNorth));
    CHECK(!tileTypeIsMovableObject(TileType::PortalNorth));
}


void testLockPlateMetadata()
{
    TEST("lockPlateMetadata");
    const Level::Definition definition {
        .layers = { { "...." }, { "CPRJ" } },
        .lockPlates = {
            { .cell = { 2, 0, 1 }, .pressurePlates = { { 1, 0, 1 } }, .startEnabled = true },
            { .cell = { 3, 0, 1 } },
        },
        .plates = { { .cell = { 2, 0, 1 }, .tile = TileType::LockPlate } },
    };
    const auto parsed = Level::parseDefinition(Level::serializeDefinition(definition), "lock roundtrip");
    CHECK(parsed == definition);
    const auto level = Level::loadFromDefinition(parsed, "lock");
    CHECK(level.plateAt({ 2, 0, 1 }) == TileType::LockPlate);
    CHECK(level.lockPlateForPressurePlate({ 1, 0, 1 }) == level.lockPlateAt({ 2, 0, 1 }));
    CHECK(level.pressurePlateLinkColor({ 1, 0, 1 }) == definition.lockPlates[0].color);
    CHECK(tileTypeFromName("Lock Plate") == TileType::LockPlate);
    auto invalid = definition;
    invalid.lockPlates.clear();
    checkThrowsContaining([&] { (void)Level::loadFromDefinition(invalid, "missing"); }, "@lockplate");
    invalid = definition;
    invalid.lockPlates[0].pressurePlates = { { 0, 0, 1 } };
    checkThrowsContaining([&] { (void)Level::loadFromDefinition(invalid, "bad link"); }, "Pressure, Button or Lever tiles");
    checkThrowsContaining([&] { (void)Level::parseDefinition({
        "@lockplate {\"cell\":[0,0,1],\"plates\":[],\"color\":[1,1,1],\"startEnabled\":1}",
        "@layer 0", "..", "@layer 1", "CJ" }, "bad toggle"); }, "startEnabled");
}

void testMinecartGatePreservesRailsAndRoutes()
{
    TEST("minecartGatePreservesRailsAndRoutes");
    CHECK(charToTileType('g') == TileType::MinecartGate);
    CHECK(!tileTypeAllowsEntity(TileType::MinecartGate));
    CHECK(!tileTypeSupportsEntity(TileType::MinecartGate));
    for (TileType rail : { TileType::RailStraightNorthSouth,
             TileType::RailStraightEastWest, TileType::RailCornerNorthEast,
             TileType::RailCornerSouthEast, TileType::RailCornerSouthWest,
             TileType::RailCornerNorthWest, TileType::RailStopNorthSouth,
             TileType::RailStopEastWest }) {
        const Level::Definition definition {
            .layers = { { ".." }, { "Cg" } },
            .plates = { { .cell = { 1, 0, 1 }, .tile = rail } },
        };
        const auto text = Level::serializeDefinition(definition);
        const auto parsed = Level::parseDefinition(text, "gate rail round trip");
        const Level level = Level::loadFromDefinition(parsed, "gate rail");
        CHECK(level.tileAt(1, 0, 1) == TileType::MinecartGate);
        CHECK(level.plateAt({ 1, 0, 1 }) == rail);
        CHECK(Level::serializeDefinition(parsed) == text);
    }
    const Level loop = Level::loadFromDefinition({
        .layers = { { "....", "....", "...." },
                    { "6MgC", "| !P", "5_8." } },
        .plates = {
            { .cell = { 1, 0, 1 }, .tile = TileType::RailStopEastWest },
            { .cell = { 2, 0, 1 }, .tile = TileType::RailCornerSouthWest },
        },
        .minecarts = { { .cell = { 1, 0, 1 },
            .pressurePlates = { { 3, 1, 1 } }, .initialDirection = 1 } },
    }, "gate over corner");
    CHECK(loop.minecartRoutes()[0].loop);
    CHECK(std::ranges::find(loop.minecartRoutes()[0].cells, GridPosition3 { 2, 0, 1 }) !=
        loop.minecartRoutes()[0].cells.end());
    checkThrowsContaining([] {
        (void)Level::loadFromDefinition({
            .layers = { { ".." }, { "Cg" } },
            .plates = { { .cell = { 1, 0, 1 }, .tile = TileType::PressurePlate } },
        }, "gate on wrong surface");
    }, "compatible with its surface");
}

void testGroundSplatMetadata()
{
    TEST("groundSplatMetadata");
    Level::Definition definition {
        .layers = { { "..." }, { "C  " } },
        .groundSplats = {
            { "Meadow", "Grass", "Stone", "MeadowMask", { 0, 1, 0 }, "AutumnGrass", "AutumnRock" },
            { "Sand", "Sand", "Mud", "SandMask", { 1, 0, 0 } },
        },
        .groundPaint = { { { 2, 0, 0 }, "Sand" } },
    };
    const auto lines = Level::serializeDefinition(definition);
    const auto parsed = Level::parseDefinition(lines, "ground round trip");
    CHECK(parsed.groundSplats == definition.groundSplats);
    CHECK(parsed.groundSplats[0].texture2 == "AutumnGrass");
    CHECK(parsed.groundSplats[0].texture3 == "AutumnRock");
    CHECK(parsed.groundSplats[1].texture2.empty());
    CHECK(parsed.groundSplats[1].texture3.empty());
    CHECK(parsed.groundPaint == definition.groundPaint);
    const auto level = Level::loadFromDefinition(parsed, "ground runtime");
    CHECK(level.groundSplats() == definition.groundSplats);
    CHECK(Level::groundSplatAt(level.groundSplats(), level.groundPaint(), { 0, 0, 0 })->name == "Meadow");
    CHECK(Level::groundSplatAt(level.groundSplats(), level.groundPaint(), { 2, 0, 0 })->name == "Sand");
    CHECK(Level::groundSplatAt(level.groundSplats(), level.groundPaint(), { 2, 0, 1 })->name == "Meadow");
    checkThrowsContaining([&] { auto bad = definition; bad.groundPaint[0].splat = "Missing";
        (void)Level::serializeDefinition(bad); }, "unknown splat");
    checkThrowsContaining([&] { auto bad = definition; bad.groundSplats[1].color = { 0, 1, 0 };
        (void)Level::loadFromDefinition(bad, "duplicate colors"); }, "colors must be unique");
    checkThrowsContaining([&] { auto bad = definition; bad.groundSplats[1].name = "Meadow";
        (void)Level::serializeDefinition(bad); }, "names must be unique");
    checkThrowsContaining([&] { auto bad = definition; bad.groundPaint.push_back(bad.groundPaint[0]);
        (void)Level::serializeDefinition(bad); }, "Duplicate ground paint");
    checkThrowsContaining([&] { auto bad = definition; bad.groundPaint[0].cell.z = 1;
        (void)Level::serializeDefinition(bad); }, "ground or cliff tile inside");
    checkThrowsContaining([&] { auto bad = definition; bad.groundSplats[0].color.x = -1;
        (void)Level::serializeDefinition(bad); }, "finite and in");
    checkThrowsContaining([&] { auto bad = definition; bad.groundSplats[0].mask.clear();
        (void)Level::serializeDefinition(bad); }, "must not be empty");
    CHECK(Level::parseDefinition({ "C." }, "legacy ground").groundSplats.empty());
}

void testTileRotationMetadata()
{
    TEST("tileRotationMetadataRoundTripsAndValidatesCells");
    const Level::Definition definition {
        .layers = { { "#...", "...." }, { " CR ", "    " } },
        .plates = { { .cell = { 2, 0, 1 }, .tile = TileType::PressurePlate } },
        .tileRotations = {
            { .cell = { 0, 0, 0 }, .quarterTurns = 1 },
            { .cell = { 1, 0, 0 }, .quarterTurns = 2 },
            { .cell = { 2, 0, 1 }, .quarterTurns = 3 },
        },
    };
    const auto lines = Level::serializeDefinition(definition);
    CHECK(std::ranges::any_of(lines, [](const std::string& line) {
        return line.starts_with("@tilerotation ");
    }));
    const auto parsed = Level::parseDefinition(lines, "tile rotation round trip");
    CHECK(parsed == definition);
    const auto level = Level::loadFromDefinition(parsed, "tile rotation runtime");
    CHECK(level.tileRotations() == definition.tileRotations);
    CHECK(level.tileRotationQuarterTurns({ 0, 0, 0 }) == 1);
    CHECK(level.tileRotationQuarterTurns({ 1, 0, 0 }) == 2);
    CHECK(level.tileRotationQuarterTurns({ 2, 0, 1 }) == 3);
    CHECK(level.tileRotationQuarterTurns({ 3, 0, 0 }) == 0);
    CHECK(level.tileRotationQuarterTurns({ -1, 0, 0 }) == 0);
    CHECK(level.plateAt({ 2, 0, 1 }) == TileType::PressurePlate);
    CHECK(Level::loadFromLines(lines, "tile rotation lines").tileRotations() ==
        definition.tileRotations);
    auto unsorted = definition;
    std::ranges::reverse(unsorted.tileRotations);
    const auto reordered = Level::loadFromDefinition(unsorted, "unsorted authored rotations");
    CHECK(reordered.tileRotations() == definition.tileRotations);
    CHECK(reordered.tileRotationQuarterTurns({ 0, 0, 0 }) == 1);
    CHECK(reordered.tileRotationQuarterTurns({ 1, 0, 0 }) == 2);
    CHECK(reordered.tileRotationQuarterTurns({ 2, 0, 1 }) == 3);
    CHECK(reordered.tileRotationQuarterTurns({ 0, 1, 0 }) == 0);
    CHECK(Level::parseDefinition({
        "@tilerotation {\"cell\":[2,0,1],\"quarterTurns\":3}",
        "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":2}",
        "@tilerotation {\"cell\":[0,0,0],\"quarterTurns\":1}",
        "@plate {\"cell\":[2,0,1],\"tile\":\"Pressure\"}",
        "@layer 0", "#...", "....", "@layer 1", " CR ", "    ",
    }, "unsorted rotation records").tileRotations == definition.tileRotations);

    // Adding rotation to a one-layer legacy document must retain it on save.
    auto legacy = Level::parseDefinition({ "C.#" }, "legacy tiles");
    CHECK(legacy.tileRotations.empty());
    CHECK(Level::serializeDefinition(legacy) == std::vector<std::string>({ "C.#" }));
    legacy.tileRotations.push_back({ .cell = { 2, 0, 0 }, .quarterTurns = 1 });
    CHECK(Level::parseDefinition(Level::serializeDefinition(legacy),
        "rotated legacy tiles") == legacy);

    auto bad = definition;
    bad.tileRotations.push_back(bad.tileRotations.front());
    checkThrowsContaining([&] { (void)Level::serializeDefinition(bad); }, "Duplicate tile rotation");
    checkThrowsContaining([&] { (void)Level::loadFromDefinition(bad, "duplicate rotation"); }, "Duplicate tile rotation");
    for (const GridPosition3 cell : { GridPosition3 { -1, 0, 0 },
             GridPosition3 { 4, 0, 0 }, GridPosition3 { 0, 2, 0 },
             GridPosition3 { 0, 0, 2 }, GridPosition3 { 0, 0, 1 } }) {
        bad = definition;
        bad.tileRotations[0].cell = cell;
        checkThrowsContaining([&] { (void)Level::serializeDefinition(bad); }, "non-air tile inside");
        checkThrowsContaining([&] { (void)Level::loadFromDefinition(bad, "invalid rotation cell"); }, "non-air tile inside");
    }
    for (const uint8_t turns : { uint8_t { 0 }, uint8_t { 4 }, uint8_t { 255 } }) {
        bad = definition;
        bad.tileRotations[0].quarterTurns = turns;
        checkThrowsContaining([&] { (void)Level::serializeDefinition(bad); }, "quarterTurns");
        checkThrowsContaining([&] { (void)Level::loadFromDefinition(bad, "invalid rotation"); }, "quarterTurns");
    }
    for (const std::string value : { "-1", "0", "4", "256", "4294967296",
             "18446744073709551615", "1.5", "true", "null", "\"east\"" }) {
        checkThrowsContaining([&] {
            (void)Level::parseDefinition({
                "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":" + value + "}",
                "@layer 0", "C#",
            }, "invalid rotation turns");
        }, "quarterTurns");
    }
    for (const std::string coordinate : { "4294967297", "-4294967296", "-9223372036854775808" }) {
        checkThrowsContaining([&] {
            (void)Level::parseDefinition({
                "@tilerotation {\"cell\":[" + coordinate + ",0,0],\"quarterTurns\":1}",
                "@layer 0", "C#",
            }, "overflow rotation cell");
        }, "out of range");
    }
    checkThrowsContaining([] {
        (void)Level::parseDefinition({
            "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":1}",
            "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":2}",
            "@layer 0", "C#",
        }, "duplicate parsed rotation");
    }, "Duplicate tile rotation");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({ "@layer 0", "C#",
            "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":1}",
        }, "late rotation");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({
            "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":1}", "C#",
        }, "unlayered rotation");
    }, "explicit '@layer 0'");
}

void testCliffWallStylesAreSolidAndSaveSplatAssignments()
{
    TEST("cliffWallStylesAreSolidAndSaveSplatAssignments");
    const Level::Definition definition {
        .layers = { { "..." }, { "Cux" }, { "   " } },
        .groundSplats = {
            { "Meadow", "Grass", "Stone", "MeadowMask", { 0, 1, 0 } },
            { "Sand", "Sand", "Mud", "SandMask", { 1, 0, 0 } },
        },
        .groundPaint = { { { 1, 0, 1 }, "Sand" }, { { 2, 0, 1 }, "Sand" } },
    };
    const auto serialized = Level::serializeDefinition(definition);
    CHECK(Level::parseDefinition(serialized, "cliff styles") == definition);
    const Level level = Level::loadFromLines(serialized, "cliff styles");
    const std::array cliffs { TileType::CliffWall, TileType::CliffWall02 };
    CHECK(cliffs.size() == cliffWallVariantCount);
    for (std::size_t index = 0; index < cliffs.size(); ++index) {
        const int x = static_cast<int>(index + 1);
        const TileType tile = cliffs[index];
        CHECK(level.tileAt(x, 0, 1) == tile);
        CHECK(tileTypeFromName(tileTypeName(tile)) == tile);
        CHECK(charToTileType(tileTypeToChar(tile)) == tile);
        CHECK(cliffWallVariantFor(tile) == index);
        CHECK(tileTypeIsCliffWall(tile) && tileTypeIsWall(tile));
        CHECK(!tileTypeIsGround(tile));
        CHECK(tileTypeHasSplatTop(tile));
        CHECK(tileTypeIsSolidBlock(tile) && tileTypeSupportsEntity(tile));
        CHECK(!tileTypeAllowsEntity(tile));
        CHECK(!level.isWalkable({ x, 0, 1 }));
        CHECK(level.isWalkable({ x, 0, 2 }));
        CHECK(level.supportingTileAt({ x, 0, 2 }) == tile);
        CHECK(Level::groundSplatAt(level.groundSplats(), level.groundPaint(), { x, 0, 1 })->name == "Sand");
    }
    CHECK(tileTypeHasSplatTop(TileType::GroundRock10));
    CHECK(!tileTypeHasSplatTop(TileType::WallStone02));
    checkThrowsContaining([&] {
        auto stone = definition;
        stone.layers[1][0][1] = '#';
        (void)Level::serializeDefinition(stone);
    }, "ground or cliff tile inside");
}

} // namespace

int main()
{
    testEnemyGateMetadataRoundTripAndValidation();
    testClericStartsAndWardrobesRoundTrip();
    testRangerStartsAndWardrobesRoundTrip();
    testEngineerStartsAndWardrobesRoundTrip();
    testPowerupsRoundTripAndRemainWalkable();
    TEST("lecternMetadata");
    const Level::Definition lecternDefinition {
        .layers = { { "..." }, { "CT " } },
        .lecterns = { { .cell = { 1, 0, 1 }, .text = "Use \"arrows\".\n\nPush the rock.\\" } },
    };
    const auto lecternLines = Level::serializeDefinition(lecternDefinition);
    CHECK(Level::parseDefinition(lecternLines, "lectern").lecterns == lecternDefinition.lecterns);
    const Level lecternLevel = Level::loadFromLines(lecternLines, "lectern");
    CHECK(lecternLevel.lecternAt({ 1, 0, 1 }) != nullptr);
    CHECK(lecternLevel.lecternAt({ 1, 0, 1 })->text == lecternDefinition.lecterns[0].text);
    CHECK(!lecternLevel.isWalkable({ 1, 0, 1 }));
    CHECK(!lecternLevel.lecternAt({ 0, 0, 1 }));
    checkThrowsContaining([&] {
        auto bad = lecternDefinition;
        bad.lecterns.push_back(bad.lecterns[0]);
        (void)Level::loadFromDefinition(bad, "duplicate");
    }, "Duplicate lectern");
    checkThrowsContaining([&] {
        auto bad = lecternDefinition;
        bad.lecterns[0].cell = { 0, 0, 1 };
        (void)Level::loadFromDefinition(bad, "wrong tile");
    }, "must reference");
    checkThrowsContaining([] {
        (void)Level::parseDefinition({ "@lectern {\"cell\":[1,0,1],\"text\":3}", "@layer 0", "CT" }, "bad text");
    }, "Invalid lectern");
    CHECK(Level::loadFromLayers({ { ".." }, { "CT" } }, "blank book").lecternAt({ 1, 0, 1 })->text.empty());
    CHECK(lecternLevel.tileAt(1, 0, 1) == TileType::LecternSouth);
    CHECK(Level::loadFromLines({
        "@lectern {\"cell\":[1,0,1],\"text\":\"Legacy book\"}",
        "@layer 0", "..", "@layer 1", "CT",
    }, "legacy book").tileAt(1, 0, 1) == TileType::LecternSouth);
    constexpr std::array lecternTiles { TileType::LecternNorth, TileType::LecternEast,
        TileType::LecternSouth, TileType::LecternWest };
    for (std::size_t direction = 0; direction < lecternTiles.size(); ++direction) {
        auto rotated = lecternDefinition;
        rotated.layers[1][0][1] = tileTypeToChar(lecternTiles[direction]);
        const auto lines = Level::serializeDefinition(rotated);
        CHECK(Level::parseDefinition(lines, "rotated book").lecterns == rotated.lecterns);
        const auto level = Level::loadFromLines(lines, "rotated book");
        CHECK(level.tileAt(1, 0, 1) == lecternTiles[direction]);
        CHECK(level.lecternAt({ 1, 0, 1 })->text == rotated.lecterns[0].text);
        CHECK(!level.isWalkable({ 1, 0, 1 }));
        CHECK(Level::loadFromLines({
            "@lectern {\"cell\":[1,0,1],\"text\":\"Book\",\"direction\":" + std::to_string(direction) + "}",
            "@layer 0", "..", "@layer 1", "CT",
        }, "metadata direction").tileAt(1, 0, 1) == lecternTiles[direction]);
    }
    for (const std::string value : { "-1", "4", "256", "4294967296", "18446744073709551615",
             "1.5", "true", "null", "\"north\"" }) {
        checkThrowsContaining([&] {
            (void)Level::parseDefinition({
                "@lectern {\"cell\":[1,0,1],\"text\":\"Book\",\"direction\":" + value + "}",
                "@layer 0", "CT",
            }, "bad direction");
        }, "direction");
    }
    CHECK(tileTypeFromName("Lectern") == TileType::LecternSouth);
    testLockPlateMetadata();
    testPortalMetadata();
    testGroundSplatMetadata();
    testTileRotationMetadata();
    testCliffWallStylesAreSolidAndSaveSplatAssignments();
    testLegacyAndLayeredParsing();
    testButtonPlacementsRoundTripAndKeepPlateSemantics();
    testLeverPlacementsRoundTripAndKeepPlateSemantics();
    testSerializationRoundTrip();
    testRobotHeadingsRoundTripAsMovableUnits();
    testRoundRocksRoundTripAsLinkedMovableUnits();
    testCrystalAuthoringPreservesLegacySymbols();
    testGemsAndReceiversRoundTripWithoutChangingLegacySymbols();
    testPlainMirrorsAreMirrorRecordsOverTheMirrorSymbols();
    testCameraMetadataRoundTripAndValidation();
    testScreenLightingRecord();
    testCustomLightingSnapshotRoundTripAndValidation();
    testCharacterMetadataRoundTripAndLegacyDefault();
    testWardrobeVariantsRoundTripAndRemainTraversable();
    testStoneWallVariantsRoundTripAndSupportUnits();
    testWaterLayerMetadataAndTileResolution();
    testDecorationMetadataRoundTrip();
    testSelectorMetadataRoundTripAndLookup();
    testGateMetadataRoundTripAndValidation();
    testRotatorMetadataRoundTripAndValidation();
    testElevatorMetadataRoundTripAndValidation();
    testEditorLinkColorsRoundTripAndDoNotAffectGameplay();
    testLinkGroupNamesRoundTripWithoutChangingGameplay();
    testLinkGroupNameValidation();
    testGateStartOpenRoundTrips();
    testObjectLinksRoundTripAndValidateMovableCells();
    testOrganicPropertyIdentifiesCharactersCrystalsAndTurrets();
    testPlatePropertyAndCoveredPlateRecords();
    testParserRejectsMalformedStructure();
    testLevelValidationErrors();
    testMinecartMetadataRoutesAndValidation();
    testMinecartGatePreservesRailsAndRoutes();
    testRaggedLayersNormalizeToAir();
    testDecorativeTileIsSerializedAndGameplayTransparent();
    testLadderRequiresSameLayerGround();
    testFileLoadingHandlesCrLfAndMissingFiles();

    if (failures == 0) {
        std::cout << "LevelTests: " << checks << " checks passed\n";
        return 0;
    }

    std::cerr << "LevelTests: " << failures << " of " << checks << " checks failed\n";
    return 1;
}
