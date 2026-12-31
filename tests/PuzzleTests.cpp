// Headless tests for the .scr parser, serializer, normalization, and queries.

#include "TestHarness.hpp"

#include "engine/Puzzle.hpp"
#include "engine/LightingMoodJson.hpp"
#include "engine/Solution.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <cmath>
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
        CHECK_MESSAGE(std::string_view(error.what()).find(expected) != std::string_view::npos,
            ("Expected '" + std::string(expected) + "' in: " + error.what()).c_str());
    } catch (...) {
        CHECK(false);
    }
}

void testLegacyAndLayeredParsing()
{
    TEST("legacyAndLayeredParsing");
    const std::vector<std::string> legacy { "C.", " #" };
    const Puzzle::LayerRows legacyLayers = Puzzle::parseLayerRows(legacy, "legacy");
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
    const Puzzle::LayerRows layers = Puzzle::parseLayerRows(layered, "layered");
    CHECK(layers.size() == 2);
    CHECK(layers[0] == std::vector<std::string>({ "...", "..." }));
    CHECK(layers[1] == std::vector<std::string>({ "C R" }));
}

void testCrumblingFloorRoundTripAndValidation()
{
    TEST("crumblingFloorRoundTripAndValidation");
    constexpr auto tile = TileType::CrumblingFloor;
    CHECK(tileTypeFromName("Crumbling Floor") == tile);
    CHECK(tileTypeIsSolidBlock(tile));
    CHECK(!tileTypeAllowsEntity(tile));
    CHECK(!tileTypeHasSplatTop(tile));
    Puzzle::Definition definition { .layers = { { "..." }, { "Q E" } } };
    const auto plain = solution::puzzleDigest(definition);
    definition.layers[0][0][1] = tileTypeToChar(tile);
    const auto lines = Puzzle::serializeDefinition(definition);
    const std::string record = R"(@crumble {"cell":[1,0,0]})";
    CHECK(std::ranges::find(lines, record) != lines.end());
    CHECK(std::ranges::find(lines, "...") != lines.end());
    CHECK(Puzzle::parseDefinition(lines, "bridge") == definition);
    CHECK(solution::puzzleDigest(definition) != plain);
    const auto board = Puzzle::loadFromLines(lines, "bridge");
    CHECK(board.tileAt({ 1, 0, 0 }) == tile);
    CHECK(board.isWalkable({ 1, 0, 1 }));
    CHECK(!board.isWalkable({ 1, 0, 0 }));
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ record, record, "@layer 0", ".." }, "duplicate");
    }, "crumbling floor");
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ record, "@layer 0", "." }, "outside");
    }, "crumbling floor");
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ record, "@layer 0", ".#" }, "wall");
    }, "crumbling floor");
}

void testPistonMetadataRejectsInvalidDirectionsCellsAndSources()
{
    TEST("pistonMetadataRejectsInvalidDirectionsCellsAndSources");
    const auto record = [](std::string_view direction) {
        return std::string(R"(@piston {"cell":[5,0,1],"plates":[[1,0,1],[2,0,1],[3,0,1]],"color":[0.95,0.55,0.16],"direction":)") +
            std::string(direction) + "}";
    };
    const auto linesFor = [](const std::string& metadata) {
        return std::vector<std::string> { metadata, "@layer 0", "......", "@layer 1", "QPb% D" };
    };
    constexpr std::array directions { "north", "east", "south", "west" };
    for (uint32_t turn = 0; turn < directions.size(); ++turn) {
        const auto lines = linesFor(record("\"" + std::string(directions[turn]) + "\""));
        const auto parsed = Puzzle::parseDefinition(lines, "directional piston");
        const auto puzzle = Puzzle::loadFromDefinition(parsed, "directional piston");
        const auto type = puzzle.authoredTileAt({ 5, 0, 1 });
        CHECK(tileTypeQuarterTurns(type) == turn);
        CHECK(puzzle.pistons().size() == 1);
        CHECK(puzzle.pistons()[0].pressurePlates.size() == 3);
        CHECK(puzzle.pistonForPressurePlate({ 2, 0, 1 }) == puzzle.pistonAt({ 5, 0, 1 }));
        CHECK(!puzzle.pistonForPressurePlate({ 0, 0, 1 }));
        CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(parsed), "piston canonical") == parsed);
        for (const auto& line : Puzzle::serializeDefinition(parsed)) {
            CHECK(std::ranges::all_of(line, [](unsigned char value) { return value < 128; }));
        }
    }
    for (const std::string value : { "null", "0", "4", "true", "\"down\"", "\"North\"" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition(linesFor(record(value)), "invalid direction");
        }, "direction");
    }
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition(linesFor(
            R"(@piston {"cell":[5,0,1],"plates":[],"color":[1,0.5,0.2]})"), "missing direction");
    }, "direction");
    const auto valid = record("\"east\"");
    checkThrowsContaining([&] {
        auto lines = linesFor(valid);
        lines.back() = "QPb% #";
        (void)Puzzle::parseDefinition(lines, "wrong symbol");
    }, "needs one of these");
    checkThrowsContaining([&] {
        auto lines = linesFor(valid);
        lines.back() = "QPb%";
        (void)Puzzle::parseDefinition(lines, "outside piston");
    }, "outside the board");
    checkThrowsContaining([&] {
        auto lines = linesFor(valid);
        lines.insert(lines.begin(), valid);
        (void)Puzzle::parseDefinition(lines, "duplicate piston");
    }, "more than one record");
    checkThrowsContaining([&] {
        auto lines = linesFor(valid);
        lines.erase(lines.begin());
        lines.push_back(valid);
        (void)Puzzle::parseDefinition(lines, "late piston");
    }, "before");
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ valid, "C" }, "unlayered piston");
    }, "explicit '@layer");
    auto definition = Puzzle::parseDefinition(linesFor(valid), "valid piston");
    definition.pistons[0].pressurePlates = { { 0, 0, 1 } };
    checkThrowsContaining([&] {
        (void)Puzzle::loadFromDefinition(definition, "hero is not a signal source");
    }, "links must refer");
    definition.pistons[0].pressurePlates = { { 1, 0, 1 }, { 1, 0, 1 } };
    checkThrowsContaining([&] {
        (void)Puzzle::loadFromDefinition(definition, "duplicate source");
    }, "same pressure plate");
    definition.pistons.clear();
    checkThrowsContaining([&] {
        (void)Puzzle::loadFromDefinition(definition, "missing piston record");
    }, "requires an '@piston'");
    checkThrowsContaining([&] {
        (void)Puzzle::serializeDefinition(definition);
    }, "requires an '@piston'");
}

void testFenceEdgesRoundTripIndependentlyOfOccupants()
{
    TEST("fenceEdgesRoundTripIndependentlyOfOccupants");
    constexpr GridPosition3 center { 1, 1, 1 };
    Puzzle::Definition definition {
        .layers = { { "...", "...", "..." }, { "   ", " Q ", "   " } },
        .plates = { { center, TileType::End } },
    };
    const auto original = solution::puzzleDigest(definition);
    for (int turn = 0; turn < 4; ++turn) {
        const auto tile = rotateTileType(TileType::FenceNorth, turn);
        CHECK(tileTypeIsFence(tile));
        CHECK(rotateTileType(tile, -turn) == TileType::FenceNorth);
        CHECK(tileTypeFromName(tileTypeName(tile)) == tile);
        definition.fences.push_back({ center, tile });
    }
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count_if(lines, [](const auto& line) { return line.starts_with("@fence "); }) == 4);
    const auto parsed = Puzzle::parseDefinition(lines, "four fences");
    CHECK(parsed.layers == definition.layers);
    CHECK(Puzzle::serializeDefinition(parsed) == lines);
    const auto board = Puzzle::loadFromDefinition(parsed, "four fences");
    CHECK(board.fences().size() == 4);
    CHECK(board.playerStart() == center && board.isEnd(center) && board.isWalkable(center));
    for (const auto& fence : definition.fences) {
        const auto edge = fenceEdgeOffset(fence.tile);
        const GridPosition3 neighbor { center.x + edge.x, center.y + edge.y, 1 };
        CHECK(board.hasFenceBetween(center, neighbor));
        CHECK(board.hasFenceBetween(neighbor, center));
    }
    CHECK(!board.hasFenceBetween(center, { 2, 2, 1 }));
    CHECK(!board.hasFenceBetween(center, { 1, 1, 2 }));
    CHECK(!board.hasFenceBetween(center, { std::numeric_limits<int>::min(), 1, 1 }));
    const auto digest = solution::puzzleDigest(parsed);
    CHECK(digest != original);
    std::ranges::reverse(definition.fences);
    definition.fences.back() = { { 1, 0, 1 }, TileType::FenceSouth };
    CHECK(solution::puzzleDigest(definition) == digest);
    definition.fences.push_back({ center, TileType::FenceNorth });
    checkThrowsContaining([&] { (void)Puzzle::serializeDefinition(definition); }, "Duplicate fence");
    auto rows = definition.layers;
    rows[1][1][0] = tileTypeToChar(TileType::FenceEast);
    const auto generated = Puzzle::loadFromLayers(rows, "generated edge");
    CHECK(generated.isWalkable({ 0, 1, 1 }));
    CHECK(generated.hasFenceBetween({ 0, 1, 1 }, center));
    const auto disk = Puzzle::parseDefinition(Puzzle::serializeLayerRows(rows), "generated edge");
    CHECK(disk.fences == generated.fences());
    CHECK(disk.layers[1][1][0] == ' ');
    for (const auto& [record, error] : std::initializer_list<std::pair<std::string, std::string_view>> {
             { R"({"cell":[0,0,0],"edge":"up"})", "'edge' cannot be 'up'" },
             { R"({"cell":[1,0,0],"edge":"west"})", "inside the board" },
             { R"({"cell":[4294967296,0,0],"edge":"west"})", "out of range" } }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({ "@fence " + record, "@layer 0", "Q" }, "bad fence");
        }, error);
    }
}

void testButtonPlacementsRoundTripAndKeepPlateSemantics()
{
    TEST("buttonPlacementsRoundTripAndKeepPlateSemantics");
    constexpr std::array buttons { TileType::ButtonNorth, TileType::ButtonEast,
        TileType::ButtonSouth, TileType::ButtonWest };
    const Puzzle::Definition definition {
        .layers = { { "......" }, { "Qbyz~G" } },
        .gates = { { .cell = { 5, 0, 1 },
                     .pressurePlates = { { 1, 0, 1 }, { 2, 0, 1 },
                                        { 3, 0, 1 }, { 4, 0, 1 } } } },
    };
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(lines, "button placements") == definition);
    const Puzzle puzzle = Puzzle::loadFromLines(lines, "button placements");
    CHECK(puzzle.pressurePlates().size() == buttons.size());
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        const TileType tile = buttons[index];
        const GridPosition3 cell { static_cast<int>(index + 1), 0, 1 };
        CHECK(puzzle.tileAt(cell) == tile);
        CHECK(puzzle.plateAt(cell) == tile);
        CHECK(puzzle.isWalkable(cell));
        CHECK(tileTypeIsButton(tile) && tileTypeIsSignalSource(tile));
        CHECK(tileTypeIsPlate(tile) && tileTypeIsSurfaceEntity(tile));
        CHECK(!tileTypeIsSolidBlock(tile));
        CHECK(tileTypeQuarterTurns(tile) == index);
        CHECK(charToTileType(tileTypeToChar(tile)) == tile);
        CHECK(tileTypeFromName(tileTypeName(tile)) == tile);
    }

    auto covered = definition;
    covered.layers[1][0] = "QRRRRG";
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        covered.plates.push_back({ { static_cast<int>(index + 1), 0, 1 }, buttons[index] });
    }
    const auto coveredLines = Puzzle::serializeDefinition(covered);
    CHECK(Puzzle::parseDefinition(coveredLines, "covered button placements") == covered);
    const Puzzle coveredPuzzle = Puzzle::loadFromLines(coveredLines, "covered button placements");
    CHECK(coveredPuzzle.pressurePlates() == puzzle.pressurePlates());
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        CHECK(coveredPuzzle.plateAt({ static_cast<int>(index + 1), 0, 1 }) == buttons[index]);
    }
    CHECK(TileType::Button == TileType::ButtonNorth);
    CHECK(tileTypeToChar(TileType::Button) == 'b');
    CHECK(tileTypeFromName("Button") == TileType::ButtonNorth);
    CHECK(!tileTypeIsButton(TileType::PressurePlate));
    CHECK(!tileTypeQuarterTurns(TileType::PressurePlate));
    const auto legacyCovered = Puzzle::parseDefinition({
        "@plate {\"cell\":[0,0,1],\"tile\":\"Button\"}",
        "@layer 0", ".", "@layer 1", "Q",
    }, "legacy covered button");
    CHECK(legacyCovered.plates[0].tile == TileType::ButtonNorth);
    const auto legacyLines = Puzzle::serializeDefinition(legacyCovered);
    CHECK(std::ranges::find(legacyLines,
        "@plate {\"cell\":[0,0,1],\"tile\":\"Button\"}") != legacyLines.end());
    CHECK(Puzzle::parseDefinition(legacyLines, "saved legacy button") == legacyCovered);
}

void testLeverPlacementsRoundTripAndKeepPlateSemantics()
{
    TEST("leverPlacementsRoundTripAndKeepPlateSemantics");
    constexpr std::array levers { TileType::LeverNorth, TileType::LeverEast,
        TileType::LeverSouth, TileType::LeverWest };
    const Puzzle::Definition definition {
        .layers = { { "......" }, { "Q%&[]G" } },
        .gates = { { .cell = { 5, 0, 1 },
                     .pressurePlates = { { 1, 0, 1 }, { 2, 0, 1 },
                                        { 3, 0, 1 }, { 4, 0, 1 } } } },
    };
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(lines, "lever placements") == definition);
    const Puzzle puzzle = Puzzle::loadFromLines(lines, "lever placements");
    CHECK(puzzle.pressurePlates().size() == levers.size());
    auto covered = definition;
    covered.layers[1][0] = "QRRRRG";
    for (std::size_t index = 0; index < levers.size(); ++index) {
        const TileType tile = levers[index];
        const GridPosition3 cell { static_cast<int>(index + 1), 0, 1 };
        CHECK(puzzle.plateAt(cell) == tile);
        CHECK(puzzle.isWalkable(cell));
        CHECK(tileTypeIsLever(tile) && tileTypeIsSignalSource(tile));
        CHECK(tileTypeIsPlate(tile) && tileTypeIsSurfaceEntity(tile));
        CHECK(!tileTypeIsSolidBlock(tile));
        CHECK(tileTypeQuarterTurns(tile) == index);
        CHECK(charToTileType(tileTypeToChar(tile)) == tile);
        CHECK(tileTypeFromName(tileTypeName(tile)) == tile);
        covered.plates.push_back({ cell, tile });
    }
    const auto coveredLines = Puzzle::serializeDefinition(covered);
    CHECK(Puzzle::parseDefinition(coveredLines, "covered lever placements") == covered);
    const Puzzle coveredPuzzle = Puzzle::loadFromLines(coveredLines, "covered lever placements");
    CHECK(coveredPuzzle.pressurePlates() == puzzle.pressurePlates());
    for (std::size_t index = 0; index < levers.size(); ++index) {
        CHECK(coveredPuzzle.plateAt({ static_cast<int>(index + 1), 0, 1 }) == levers[index]);
    }
    CHECK(tileTypeFromName("Lever") == TileType::LeverNorth);
    CHECK(!tileTypeIsLever(TileType::ButtonNorth));
}

void testSerializationRoundTrip()
{
    TEST("serializationRoundTrip");
    const Puzzle::LayerRows single { { "C.", " #" } };
    CHECK(Puzzle::serializeLayerRows(single) == single[0]);

    const Puzzle::LayerRows layered {
        { "....", ".." },
        { "C R", "  #" },
    };
    const std::vector<std::string> serialized = Puzzle::serializeLayerRows(layered);
    CHECK(serialized.front() == "@layer 0");
    CHECK(serialized[3].empty());
    CHECK(serialized[4] == "@layer 1");
    CHECK(Puzzle::parseLayerRows(serialized, "round trip") == layered);
}

void testRobotHeadingsRoundTripAsMovableUnits()
{
    TEST("robotHeadingsRoundTripAsMovableUnits");
    constexpr std::array robots { TileType::RobotNorth, TileType::RobotEast,
        TileType::RobotSouth, TileType::RobotWest };
    const Puzzle::Definition definition {
        .layers = { { "......" }, { "Q{}:; " } },
        .plates = { { { 2, 0, 1 }, TileType::PressurePlate } },
        .objectLinks = { { .cell = { 3, 0, 1 }, .color = { 0.2f, 0.4f, 0.8f } } },
    };
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(lines, "robot headings") == definition);
    const Puzzle puzzle = Puzzle::loadFromLines(lines, "robot headings");
    CHECK(puzzle.movableTiles().size() == robots.size());
    for (std::size_t index = 0; index < robots.size(); ++index) {
        const TileType tile = robots[index];
        const GridPosition3 cell { static_cast<int>(index + 1), 0, 1 };
        CHECK(puzzle.movableTiles()[index].type == tile);
        CHECK(puzzle.movableTiles()[index].position == cell);
        CHECK(tileTypeIsRobot(tile));
        CHECK(tileTypeIsMovableObject(tile));
        CHECK(tileTypeOccupiesBoardCell(tile));
        CHECK(tileTypeCanStandOnPlate(tile));
        CHECK(tileTypeCanCoverSurface(tile, TileType::PressurePlate));
        CHECK(!tileTypeCanCoverSurface(tile, TileType::RailStraightEastWest));
        CHECK(!tileTypeAllowsEntity(tile));
        CHECK(tileTypeQuarterTurns(tile) == index);
        CHECK(charToTileType(tileTypeToChar(tile)) == tile);
        CHECK(tileTypeFromName(tileTypeName(tile)) == tile);
        CHECK(rotateTileType(tile, 1) == robots[(index + 1) % robots.size()]);
        CHECK(rotateTileType(tile, -1) == robots[(index + 3) % robots.size()]);
        CHECK(puzzle.tileAt(cell) ==
            (index == 1 ? TileType::PressurePlate : TileType::Air));
    }
    CHECK(puzzle.plateAt({ 2, 0, 1 }) == TileType::PressurePlate);
    CHECK(puzzle.movableLinkColor(2) == std::optional<Vec3>(Vec3 { 0.2f, 0.4f, 0.8f }));
    CHECK(tileTypeFromName("Robot") == TileType::RobotNorth);
    CHECK(!tileTypeIsRobot(TileType::Rock));
    CHECK(!tileTypeQuarterTurns(TileType::Rock));
}

void testRoundRocksRoundTripAsLinkedMovableUnits()
{
    TEST("roundRocksRoundTripAsLinkedMovableUnits");
    const Puzzle::Definition definition {
        .layers = { { "...." }, { "Q\\R " } },
        .plates = { { { 1, 0, 1 }, TileType::PressurePlate } },
        .objectLinks = {
            { .cell = { 1, 0, 1 }, .color = { 0.2f, 0.4f, 0.8f } },
            { .cell = { 2, 0, 1 }, .color = { 0.2f, 0.4f, 0.8f } },
        },
    };
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(lines, "round rock authoring") == definition);
    const Puzzle puzzle = Puzzle::loadFromLines(lines, "round rock authoring");
    CHECK(puzzle.movableTiles().size() == 2);
    CHECK(puzzle.movableTiles()[0].type == TileType::RoundRock);
    CHECK(puzzle.movableTiles()[0].position == GridPosition3({ 1, 0, 1 }));
    CHECK(puzzle.movableTiles()[1].type == TileType::Rock);
    CHECK(puzzle.movablesAreLinked(0, 1));
    CHECK(puzzle.tileAt({ 1, 0, 1 }) == TileType::PressurePlate);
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
    Puzzle::Definition definition { .layers = { { "....." }, { "QR\\b " } } };
    definition.layers[1][0][1] = tileTypeToChar(TileType::Crystal);
    definition.layers[1][0][2] = tileTypeToChar(TileType::SkippingCrystal);
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(lines, "crystals") == definition);
    for (const auto& line : lines) {
        CHECK(line.find('\x01') == std::string::npos);
        CHECK(line.find('\x02') == std::string::npos);
    }
    const auto puzzle = Puzzle::loadFromLines(lines, "crystals");
    CHECK(puzzle.movableTiles().size() == 2);
    CHECK(puzzle.movableTiles()[0].type == TileType::Crystal);
    CHECK(puzzle.movableTiles()[1].type == TileType::SkippingCrystal);
    CHECK(puzzle.pressurePlates().size() == 1);
    CHECK(tileTypeIsMovableObject(TileType::Crystal));
    CHECK(tileTypeIsSkippingStone(TileType::SkippingCrystal));
    CHECK(!tileTypeIsSkippingStone(TileType::Crystal));
    // Single-layer saves must still include a layer header before metadata.
    definition.layers = { { "Q " } };
    definition.layers[0][0][1] = tileTypeToChar(TileType::Crystal);
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(definition), "single crystal") == definition);
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ "@crystal {\"cell\":[1,0,1]}",
            "@layer 0", "..", "@layer 1", "Qb" }, "bad crystal");
    }, "needs one of these");
}

void testGemsAndReceiversRoundTripWithoutChangingLegacySymbols()
{
    TEST("gemsAndReceiversRoundTripWithoutChangingLegacySymbols");
    CHECK(charToTileType('R') == TileType::Rock);
    CHECK(charToTileType('P') == TileType::PressurePlate);
    CHECK(tileTypeFromName("Gem") == TileType::Gem);
    CHECK(tileTypeFromName("Gem Receiver") == TileType::GemReceiver);
    CHECK(tileTypeIsMovableObject(TileType::Gem));
    CHECK(tileTypeOccupiesBoardCell(TileType::Gem));
    CHECK(!tileTypeIsOrganic(TileType::Gem));
    CHECK(!tileTypeIsStone(TileType::Gem));
    CHECK(tileTypeIsPlate(TileType::GemReceiver));
    CHECK(tileTypeAllowsEntity(TileType::GemReceiver));
    CHECK(!tileTypeIsSignalSource(TileType::GemReceiver));
    CHECK(tileTypeCanCoverSurface(TileType::Gem, TileType::GemReceiver));

    Puzzle::Definition definition {
        .layers = { { "......" }, { "QRPP R" } },
        .plates = {
            { .cell = { 1, 0, 1 }, .tile = TileType::GemReceiver },
            { .cell = { 5, 0, 1 }, .tile = TileType::PressurePlate },
        },
    };
    definition.layers[1][0][1] = tileTypeToChar(TileType::Gem);
    definition.layers[1][0][2] = tileTypeToChar(TileType::GemReceiver);
    definition.layers[1][0][5] = tileTypeToChar(TileType::Gem);
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(lines, "gem puzzle") == definition);
    for (const auto& line : lines) {
        for (const char character : line)
            CHECK(static_cast<unsigned char>(character) >= 0x20 &&
                static_cast<unsigned char>(character) <= 0x7e);
    }
    CHECK(std::ranges::find(lines, R"(@gem {"cell":[1,0,1]})") != lines.end());
    CHECK(std::ranges::find(lines, R"(@gemreceiver {"cell":[2,0,1]})") != lines.end());
    CHECK(std::ranges::find(lines, R"(@plate {"cell":[1,0,1],"tile":"Gem Receiver"})") != lines.end());
    const Puzzle puzzle = Puzzle::loadFromLines(lines, "gem puzzle");
    CHECK(puzzle.movableTiles().size() == 2);
    CHECK(puzzle.movableTiles()[0].type == TileType::Gem);
    CHECK(puzzle.movableTiles()[1].type == TileType::Gem);
    CHECK(puzzle.gemReceivers() == std::vector<GridPosition3>({ { 1, 0, 1 }, { 2, 0, 1 } }));
    CHECK(puzzle.pressurePlates() == std::vector<GridPosition3>({ { 3, 0, 1 }, { 5, 0, 1 } }));
    CHECK(puzzle.plateAt({ 1, 0, 1 }) == TileType::GemReceiver);
    CHECK(puzzle.tileAt({ 1, 0, 1 }) == TileType::GemReceiver);
    CHECK(puzzle.isWalkable({ 1, 0, 1 }));

    definition.layers = { { "QR" } };
    definition.plates.clear();
    definition.layers[0][0][1] = tileTypeToChar(TileType::Gem);
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(definition), "single gem layer") == definition);
    definition.layers[0][0][1] = tileTypeToChar(TileType::GemReceiver);
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(definition), "single receiver layer") == definition);

    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ R"(@gem {"cell":[1,0,0]})", "@layer 0", "QP" }, "bad gem");
    }, "needs one of these");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ R"(@gemreceiver {"cell":[1,0,0]})", "@layer 0", "QR" }, "bad receiver");
    }, "needs one of these");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ R"(@gem {"cell":[1,0,0]})", R"(@gem {"cell":[1,0,0]})",
            "@layer 0", "QR" }, "duplicate gem");
    }, "more than one record");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ R"(@gemreceiver {"cell":[2,0,0]})", "@layer 0", "QP" }, "outside receiver");
    }, "outside the board");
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

    Puzzle::Definition definition {
        .layers = { { "......" }, { "Q1234." }, { "      " } } };
    definition.layers[1][0][2] = tileTypeToChar(TileType::PlainMirrorNorthEast);
    definition.layers[1][0][4] = tileTypeToChar(TileType::PlainMirrorSouthEast);
    definition.layers[2][0][5] = tileTypeToChar(TileType::PlainMirrorSouthWest);
    const auto lines = Puzzle::serializeDefinition(definition);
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
    CHECK(Puzzle::parseDefinition(lines, "plain mirrors") == definition);
    CHECK(Puzzle::serializeDefinition(Puzzle::parseDefinition(lines, "plain mirrors")) == lines);

    const auto puzzle = Puzzle::loadFromLines(lines, "plain mirrors");
    CHECK(puzzle.movableTiles().size() == 5);
    CHECK(puzzle.movableTiles()[0].type == TileType::MagicMirrorNorthWest);
    CHECK(puzzle.movableTiles()[1].type == TileType::PlainMirrorNorthEast);
    CHECK(puzzle.movableTiles()[2].type == TileType::MagicMirrorSouthWest);
    CHECK(puzzle.movableTiles()[3].type == TileType::PlainMirrorSouthEast);
    CHECK(puzzle.movableTiles()[4].type == TileType::PlainMirrorSouthWest);

    // A board without records is written as it always was.
    const Puzzle::Definition magic { .layers = { { "....." }, { "Q1234" } } };
    CHECK(std::ranges::none_of(Puzzle::serializeDefinition(magic),
        [](const std::string& line) { return line.starts_with("@mirror "); }));
    // Single-layer saves must still include a layer header before metadata.
    Puzzle::Definition single { .layers = { { "Q " } } };
    single.layers[0][0][1] = tileTypeToChar(TileType::PlainMirrorNorthWest);
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(single), "single mirror") == single);

    // No mirror under the record, a kind nobody makes, a cell off the board,
    // the same cell twice, and records that are not what a record is.
    const std::vector<std::string> board { "@layer 0", "..", "@layer 1", "Q1" };
    const auto rejected = [&](std::vector<std::string> records, std::string_view expected,
                              std::vector<std::string> grid = {}) {
        if (grid.empty()) grid = board;
        records.insert(records.end(), grid.begin(), grid.end());
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition(records, "bad mirror");
        }, expected);
    };
    rejected({ R"(@mirror {"cell":[1,0,1],"kind":"plain"})" }, "needs one of these",
        { "@layer 0", "..", "@layer 1", "QR" });
    rejected({ R"(@mirror {"cell":[1,0,1],"kind":"silvered"})" }, "'kind' must be");
    rejected({ R"(@mirror {"cell":[7,0,1],"kind":"plain"})" }, "outside the board");
    rejected({ R"(@mirror {"cell":[1,0,1],"kind":"plain"})",
        R"(@mirror {"cell":[1,0,1],"kind":"plain"})" }, "more than one record");
    rejected({ R"(@mirror {"cell":[1,0,1]})" }, "Invalid mirror");
    rejected({ R"(@mirror [1,0,1])" }, "Invalid mirror");
    rejected({ R"(@mirror {"cell":[1,0],"kind":"plain"})" }, "three numbers");
}

void testVerticalMirrorsAndGratesRoundTrip()
{
    TEST("verticalMirrorsAndGratesRoundTrip");
    Puzzle::Definition definition { .layers = { { "................." }, { std::string(17, ' ') } } };
    for (int index = 0; index < 16; ++index) {
        definition.layers[1][0][static_cast<std::size_t>(index)] = tileTypeToChar(
            static_cast<TileType>(static_cast<int>(TileType::MagicMirrorUpNorth) + index));
    }
    definition.layers[1][0][16] = 'Q';
    definition.layers[0][0][3] = tileTypeToChar(TileType::GrateFloor);
    const auto lines = Puzzle::serializeDefinition(definition);
    const auto has = [&](const std::string& line) { return std::ranges::find(lines, line) != lines.end(); };
    CHECK(has("@layer 0"));
    CHECK(has("................."));
    // The symbol of each is that of the corner mirror with as many turns.
    CHECK(has("1243124312431243Q"));
    CHECK(has(R"(@mirror {"cell":[0,0,1],"facing":"up","kind":"magic"})"));
    CHECK(has(R"(@mirror {"cell":[12,0,1],"facing":"down","kind":"plain"})"));
    CHECK(has(R"(@grate {"cell":[3,0,0]})"));
    CHECK(Puzzle::parseDefinition(lines, "vertical mirrors") == definition);

    // One over a crystal on a plate, and one over an empty cell given as if
    // something were there.
    Puzzle::Definition under { .layers = { { "..." }, { "C " + std::string(1, tileTypeToChar(TileType::Crystal)) } } };
    under.plates = { { .cell = { 2, 0, 1 }, .tile = TileType::PressurePlate } };
    under.fences = { { .cell = { 1, 0, 1 }, .tile = TileType::GrateFloor },
        { .cell = { 2, 0, 1 }, .tile = TileType::GrateFloor } };
    const auto parsed = Puzzle::parseDefinition(Puzzle::serializeDefinition(under), "under a grate");
    CHECK(parsed.fences == std::vector<Puzzle::Fence>({ { { 2, 0, 1 }, TileType::GrateFloor } }));
    CHECK(Puzzle::authoredTile(parsed.layers, { 1, 0, 1 }) == TileType::GrateFloor);
    CHECK(Puzzle::authoredTile(parsed.layers, { 2, 0, 1 }) == TileType::Crystal);
    CHECK(parsed.plates == under.plates);
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(parsed), "again") == parsed);
    const Puzzle puzzle = Puzzle::loadFromDefinition(parsed, "under a grate");
    CHECK(!puzzle.hasGrate({ 0, 0, 1 }) && puzzle.hasGrate({ 1, 0, 1 }) && puzzle.hasGrate({ 2, 0, 1 }));
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ R"(@grate {"cell":[1,0,0]})", "@layer 0", "C#" }, "bad grate");
    }, "needs one of these");
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ R"(@mirror {"cell":[0,0,0],"kind":"magic","facing":"in"})",
            "@layer 0", "1" }, "bad mirror");
    }, "'facing' must be");
}

void testCameraMetadataRoundTripAndValidation()
{
    TEST("cameraMetadataRoundTripAndValidation");
    const CameraAngles angles { .pitchDegrees = 52.5f, .yawDegrees = -125.0f };
    const Puzzle::Definition definition {
        .layers = { { "C." } },
        .cameraAngles = angles,
    };
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(lines.front().starts_with("@camera "));
    const auto parsed = Puzzle::parseDefinition(lines, "camera round trip");
    CHECK(parsed == definition);
    CHECK(Puzzle::loadFromDefinition(parsed, "camera").cameraAngles() == angles);
    CHECK(!Puzzle::loadFromLines({ "C." }, "legacy").cameraAngles());
    CHECK(Puzzle::serializeDefinition({ .layers = { { "C." } } }) ==
        std::vector<std::string> { "C." });

    for (const std::string payload : {
             "{}", "[]", "{\"pitch\":30}", "{\"pitch\":true,\"yaw\":0}",
             "{\"pitch\":\"30\",\"yaw\":0}", "{\"pitch\":-1,\"yaw\":0}",
             "{\"pitch\":90,\"yaw\":0}", "{\"pitch\":30,\"yaw\":181}",
             "{\"pitch\":30,\"yaw\":-181}", "{\"pitch\":1e100,\"yaw\":0}",
             "{invalid}" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({ "@camera " + payload, "@layer 0", "C." }, "bad camera");
        }, "amera");
    }
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ lines.front(), lines.front(), "@layer 0", "C." }, "duplicate camera");
    }, "more than one '@camera'");
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ "@layer 0", "C.", lines.front() }, "late camera");
    }, "before '@layer 0'");
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ lines.front(), "C." }, "missing layers");
    }, "requires explicit");
    Puzzle::Definition invalid = definition;
    invalid.cameraAngles->pitchDegrees = std::numeric_limits<float>::infinity();
    checkThrowsContaining([&] { (void)Puzzle::serializeDefinition(invalid); }, "finite");
    checkThrowsContaining([&] { (void)Puzzle::loadFromDefinition(invalid, "bad camera"); }, "finite");
    for (CameraAngles boundary : { CameraAngles { 0.0f, -180.0f }, CameraAngles { 89.0f, 180.0f } }) {
        invalid.cameraAngles = boundary;
        CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(invalid), "boundary") == invalid);
    }
}

void testBoardLightingRecord()
{
    TEST("boardLightingRecord");
    Puzzle::Definition definition { .layers = { { "C." } } };
    CHECK(!Puzzle::loadFromLines({ "C." }, "legacy screen").lighting());
    for (const auto mood : lightingMoods) {
        definition.lighting = BoardLighting { -142.5f, 72.25f, mood };
        const auto preset = definition.lighting->palette();
        CHECK(preset.groundFog == 0.0f);
        CHECK(preset.groundFogColor == preset.atmosphereColor);
        const auto lines = Puzzle::serializeDefinition(definition);
        CHECK(lines.front().starts_with("@lighting "));
        CHECK(Puzzle::parseDefinition(lines, "board lighting") == definition);
        CHECK(Puzzle::loadFromLines(lines, "board lighting").lighting() == definition.lighting);
    }
    for (const std::string payload : {
            R"({"azimuth":0,"tilt":0,"mood":"unknown"})",
            R"({"azimuth":181,"tilt":0,"mood":"daylight"})",
            R"({"azimuth":0,"tilt":-91,"mood":"daylight"})",
            R"({"azimuth":false,"tilt":0,"mood":"overcast"})",
            R"({"azimuth":0,"tilt":1e100,"mood":"moonlight"})",
            R"({"azimuth":0,"tilt":0})" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({ "@lighting " + payload, "@layer 0", "C." }, "bad record");
        }, "lighting");
    }
    const auto record = Puzzle::serializeDefinition(definition).front();
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ record, record, "@layer 0", "C." }, "duplicate");
    }, "more than one '@lighting'");
    definition.lighting->sunTiltDegrees = std::numeric_limits<float>::quiet_NaN();
    checkThrowsContaining([&] { (void)Puzzle::serializeDefinition(definition); }, "lighting");
    checkThrowsContaining([&] { (void)Puzzle::loadFromDefinition(definition, "invalid"); }, "lighting");
}

void testBoardWaterRecord()
{
    TEST("boardWaterRecord");
    Puzzle::Definition definition { .layers = { { "C." } } };
    CHECK(!Puzzle::loadFromLines({ "C." }, "legacy screen").waterLook());
    definition.waterLook = BoardWater { { 0.0f, 0.42f, 1.0f }, 0.6f };
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(lines.front().starts_with("@waterlook "));
    CHECK(Puzzle::parseDefinition(lines, "board water") == definition);
    CHECK(Puzzle::loadFromLines(lines, "board water").waterLook() == definition.waterLook);
    // The depth is written only when it is not the usual one, so a board from
    // before it existed reads and writes as it was.
    CHECK(lines.front().find("depth") == std::string::npos);
    CHECK(definition.waterLook->depth == BoardWater::defaultDepth);
    auto deep = definition;
    deep.waterLook->depth = 0.85f;
    const auto deepLines = Puzzle::serializeDefinition(deep);
    CHECK(deepLines.front().find(R"("depth":)") != std::string::npos);
    CHECK(Puzzle::parseDefinition(deepLines, "deep water") == deep);
    CHECK(!(deep == definition));
    for (const std::string payload : {
            R"({"color":[0,0.5,1],"clarity":0.5,"depth":1.2})",
            R"({"color":[0,0.5,1],"clarity":0.5,"depth":"deep"})",
            R"({"color":[0,0.5],"clarity":0.5})",
            R"({"color":[0,0.5,"1"],"clarity":0.5})",
            R"({"color":[0,0.5,1.2],"clarity":0.5})",
            R"({"color":[0,0.5,1],"clarity":0})",
            R"({"color":[0,0.5,1],"clarity":true})",
            R"({"color":[0,0.5,1]})" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({ "@waterlook " + payload, "@layer 0", "C." }, "bad record");
        }, "water");
    }
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ lines.front(), lines.front(), "@layer 0", "C." }, "duplicate");
    }, "more than one '@waterlook'");
    definition.waterLook->clarity = std::numeric_limits<float>::quiet_NaN();
    checkThrowsContaining([&] { (void)Puzzle::serializeDefinition(definition); }, "water");
    checkThrowsContaining([&] { (void)Puzzle::loadFromDefinition(definition, "invalid"); }, "water");
}

void testLevelTypeRecord()
{
    TEST("levelTypeRecord");
    // A level is Floating unless it says otherwise, and a Floating level
    // says nothing: every file written before the record existed is one.
    Puzzle::Definition definition { .layers = { { "C." } } };
    CHECK(definition.levelType == LevelType::Floating);
    CHECK(Puzzle::loadFromLines({ "C." }, "legacy").levelType() == LevelType::Floating);
    for (const std::string& line : Puzzle::serializeDefinition(definition)) {
        CHECK(!line.starts_with("@level"));
    }
    definition.levelType = LevelType::Grounded;
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count(lines, std::string { R"(@level {"type":"grounded"})" }) == 1);
    const Puzzle::Definition read = Puzzle::parseDefinition(lines, "grounded");
    CHECK(read == definition && read.levelType == LevelType::Grounded);
    CHECK(Puzzle::loadFromLines(lines, "grounded").levelType() == LevelType::Grounded);
    CHECK(Puzzle::serializeDefinition(read) == lines);
    // Two levels that differ only in their type are different levels.
    Puzzle::Definition floating = definition;
    floating.levelType = LevelType::Floating;
    CHECK(!(floating == definition));
    CHECK(Puzzle::parseDefinition({ R"(@level {"type":"floating"})", "@layer 0", "C." }, "said aloud")
        .levelType == LevelType::Floating);

    for (const std::string payload : {
            R"({"type":"underwater"})", R"({"type":3})", R"({})", R"(["grounded"])", R"({"type":"Grounded"})" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({ "@level " + payload, "@layer 0", "C." }, "bad record");
        }, "Invalid level: 'type'");
    }
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition(
            { lines.front(), lines.front(), "@layer 0", "C." }, "duplicate");
    }, "more than one '@level'");

    // What the islands of its sky look like goes in the same record, and
    // woodland, what they all were, goes unsaid.
    CHECK(floating.islandBiome == IslandBiome::Woodland);
    floating.islandBiome = IslandBiome::Snow;
    const auto snowy = Puzzle::serializeDefinition(floating);
    CHECK(std::ranges::count(snowy, std::string { R"(@level {"islands":"snow","type":"floating"})" }) == 1);
    CHECK(Puzzle::parseDefinition(snowy, "snowy") == floating);
    CHECK(Puzzle::loadFromLines(snowy, "snowy").islandBiome() == IslandBiome::Snow);
    CHECK(Puzzle::loadFromLines({ "C." }, "legacy").islandBiome() == IslandBiome::Woodland);
    // Two levels that differ only in their islands are different levels.
    CHECK(!(floating == Puzzle::Definition { .layers = { { "C." } } }));
    for (const auto& [biome, name] : islandBiomeNames) {
        floating.islandBiome = biome;
        CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(floating), std::string { name }) == floating);
    }
    // A grounded level shows none, and keeps the choice for when it floats.
    definition.islandBiome = IslandBiome::Volcanic;
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(definition), "grounded") == definition);

    for (const std::string islands : { R"("tundra")", R"("Snow")", R"("")", "4", "null" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition(
                { "@level {\"islands\":" + islands + ",\"type\":\"floating\"}", "@layer 0", "C." }, "bad islands");
        }, "Invalid level: 'islands'");
    }
}

void testBackgroundIslandsRecord()
{
    TEST("backgroundIslandsRecord");
    Puzzle::Definition definition { .layers = { { "C." } } };
    // Unbaked: no record, and no islands to draw.
    for (const std::string& line : Puzzle::serializeDefinition(definition)) {
        CHECK(!line.starts_with("@islands"));
    }
    CHECK(Puzzle::loadFromDefinition(definition, "unbaked").backgroundIslands().empty());

    const std::vector<BackgroundIsland> islands {
        { .position = { -18.875f, -34.875f, -34.8125f }, .yawDegrees = 287.0f, .scale = 1.09375f,
          .kind = 1, .farCopy = false, .key = 4270505812U },
        { .position = { 62.8125f, -69.75f, -85.625f }, .yawDegrees = 0.0f, .scale = 1.421875f,
          .kind = 2, .farCopy = true, .key = 0U },
    };
    definition.backgroundIslands = { .seed = 1527245519U, .islands = islands };
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count_if(lines, [](const std::string& line) {
        return line.starts_with("@islands ");
    }) == 1);
    const Puzzle::Definition read = Puzzle::parseDefinition(lines, "baked");
    CHECK(read.backgroundIslands.seed == 1527245519U);
    CHECK(read.backgroundIslands.islands == islands);
    CHECK(Puzzle::serializeDefinition(read) == lines);
    CHECK(Puzzle::loadFromLines(lines, "baked").backgroundIslands() == islands);

    // Where the islands stand follows from the rest of the level: two
    // levels are the same level whatever was baked for each.
    Puzzle::Definition unbaked = definition;
    unbaked.backgroundIslands = {};
    CHECK(unbaked == definition);

    // Baked and found to have room for none is not the same as unbaked.
    definition.backgroundIslands.islands = std::vector<BackgroundIsland> {};
    const auto none = Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count(none, std::string { R"(@islands {"placed":[],"seed":1527245519})" }) == 1);
    const Puzzle::Definition empty = Puzzle::parseDefinition(none, "no room");
    CHECK(empty.backgroundIslands.islands.has_value() && empty.backgroundIslands.islands->empty());
    CHECK(empty.backgroundIslands.seed == 1527245519U);

    // A Grounded level has no sky: it keeps no islands in its file and
    // draws none it was handed.
    definition.backgroundIslands.islands = islands;
    definition.levelType = LevelType::Grounded;
    for (const std::string& line : Puzzle::serializeDefinition(definition)) {
        CHECK(!line.starts_with("@islands"));
    }
    CHECK(Puzzle::loadFromDefinition(definition, "grounded").backgroundIslands().empty());
    definition.levelType = LevelType::Floating;

    const auto bad = [](std::string payload) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({ "@islands " + payload, "@layer 0", "C." }, "bad record");
        }, "background island");
    };
    bad(R"({"seed":1})");
    bad(R"({"placed":[]})");
    bad(R"({"seed":-1,"placed":[]})");
    bad(R"({"seed":1,"placed":{}})");
    bad(R"({"seed":1,"placed":[{"at":[0,0],"turn":0,"scale":1,"kind":0,"key":1}]})");
    bad(R"({"seed":1,"placed":[{"at":[0,0,5],"turn":0,"scale":1,"kind":0,"key":1}]})"); // above the board
    bad(R"({"seed":1,"placed":[{"at":[0,0,-40],"turn":0,"scale":9,"kind":0,"key":1}]})");
    bad(R"({"seed":1,"placed":[{"at":[0,0,-40],"turn":0,"scale":1,"kind":99,"key":1}]})");
    bad(R"({"seed":1,"placed":[{"at":[0,0,-40],"turn":1e9,"scale":1,"kind":0,"key":1}]})");
    bad(R"({"seed":1,"placed":[{"at":[0,0,-40],"turn":0,"scale":1,"kind":0}]})");
    std::string crowded = R"({"seed":1,"placed":[)";
    for (std::size_t index = 0; index <= backgroundIslandBakeCapacity; ++index) {
        crowded += index == 0 ? "" : ",";
        crowded += R"({"at":[0,0,-40],"turn":0,"scale":1,"kind":0,"key":1})";
    }
    bad(crowded + "]}");
    const std::string record = *std::ranges::find_if(lines, [](const std::string& line) {
        return line.starts_with("@islands ");
    });
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ record, record, "@layer 0", "C." }, "duplicate");
    }, "more than one '@islands'");
    // What cannot be read back cannot be written either.
    definition.backgroundIslands.islands = std::vector<BackgroundIsland> {
        { .position = { 0.0f, 0.0f, std::numeric_limits<float>::quiet_NaN() } } };
    checkThrowsContaining([&] { (void)Puzzle::serializeDefinition(definition); }, "background island");
    checkThrowsContaining([&] { (void)Puzzle::loadFromDefinition(definition, "invalid"); }, "background island");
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
    Puzzle::Definition definition {
        .layers = { { "C." } },
        .lighting = BoardLighting { 90, -40, LightingMood::GoldenHour, lantern },
    };
    const auto lines = Puzzle::serializeDefinition(definition);
    const auto puzzle = Puzzle::loadFromLines(lines, "standalone screen");
    CHECK(puzzle.lighting() == definition.lighting);
    CHECK(puzzle.lighting()->palette() == lantern.palette);
    CHECK(puzzle.lighting()->moodName() == lantern.name.view());
    definition.lighting->customMood.reset();
    CHECK(Puzzle::serializeDefinition(definition).front().find("customMood") == std::string::npos);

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
    checkThrowsContaining([&] { (void)Puzzle::serializeDefinition(definition); }, "lighting");
    checkThrowsContaining([&] { (void)nlohmann::json(*definition.lighting->customMood); }, "lighting");
}

void testCharacterMetadataRoundTripAndLegacyDefault()
{
    TEST("characterMetadataRoundTripAndLegacyDefault");
    const Puzzle::Definition definition {
        .layers = {
            { "..." },
            { "C  " },
        },
        .character = CharacterType::Knight,
    };
    const std::vector<std::string> serialized =
        Puzzle::serializeDefinition(definition);
    CHECK(serialized[0] == "@character knight");
    CHECK(serialized[1].empty());

    const Puzzle::Definition parsed =
        Puzzle::parseDefinition(serialized, "knight round trip");
    CHECK(parsed == definition);
    CHECK(Puzzle::loadFromDefinition(parsed, "knight").character() ==
        CharacterType::Knight);

    auto thiefDefinition = definition;
    thiefDefinition.character = CharacterType::Thief;
    const auto thiefSerialized = Puzzle::serializeDefinition(thiefDefinition);
    CHECK(thiefSerialized[0] == "@character thief");
    CHECK(Puzzle::loadFromLines(thiefSerialized, "thief").character() == CharacterType::Thief);

    auto druidDefinition = definition;
    druidDefinition.character = CharacterType::Druid;
    auto druidSerialized = Puzzle::serializeDefinition(druidDefinition);
    CHECK(druidSerialized[0] == "@character druid");
    CHECK(Puzzle::loadFromLines(druidSerialized, "druid").character() == CharacterType::Druid);
    druidSerialized[0] = "@character crystal-druid";
    CHECK(Puzzle::parseDefinition(druidSerialized, "legacy druid name") == druidDefinition);

    auto paladinDefinition = definition;
    paladinDefinition.character = CharacterType::Rogue;
    auto paladinSerialized = Puzzle::serializeDefinition(paladinDefinition);
    CHECK(paladinSerialized[0] == "@character paladin");
    CHECK(Puzzle::parseDefinition(paladinSerialized, "paladin round trip") ==
        paladinDefinition);
    paladinSerialized[0] = "@character rogue";
    CHECK(Puzzle::parseDefinition(paladinSerialized, "legacy rogue") ==
        paladinDefinition);

    Puzzle::Definition witchDefinition = definition;
    witchDefinition.character = CharacterType::Witch;
    const std::vector<std::string> witchSerialized =
        Puzzle::serializeDefinition(witchDefinition);
    CHECK(witchSerialized[0] == "@character witch");
    CHECK(Puzzle::parseDefinition(witchSerialized, "witch round trip") ==
        witchDefinition);

    Puzzle::Definition bardDefinition = definition;
    bardDefinition.character = CharacterType::Bard;
    const std::vector<std::string> bardSerialized =
        Puzzle::serializeDefinition(bardDefinition);
    CHECK(bardSerialized[0] == "@character bard");
    CHECK(Puzzle::parseDefinition(bardSerialized, "bard round trip") ==
        bardDefinition);

    Puzzle::Definition lorekeeperDefinition = definition;
    lorekeeperDefinition.character = CharacterType::Lorekeeper;
    const std::vector<std::string> lorekeeperSerialized =
        Puzzle::serializeDefinition(lorekeeperDefinition);
    CHECK(lorekeeperSerialized[0] == "@character lorekeeper");
    CHECK(Puzzle::parseDefinition(
        lorekeeperSerialized, "lorekeeper round trip") == lorekeeperDefinition);

    const Puzzle legacy = Puzzle::loadFromLines({ "C." }, "legacy rogue");
    CHECK(legacy.character() == CharacterType::Rogue);
}

void testClericStartsAndWardrobesRoundTrip()
{
    TEST("cleric starts and wardrobes round trip without control bytes on disk");
    Puzzle::Definition definition { .layers = { { "....." }, { "CQ R0" } } };
    definition.layers[1][0][0] = tileTypeToChar(TileType::Cleric);
    definition.layers[1][0][4] = tileTypeToChar(TileType::WardrobeCleric);
    definition.layers[1][0][3] = tileTypeToChar(TileType::Crystal);
    const auto serialized = Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::any_of(serialized, [](const auto& line) { return line.starts_with("@cleric "); }));
    CHECK(std::ranges::none_of(serialized, [](const auto& line) {
        return line.find('\x03') != std::string::npos || line.find('\x04') != std::string::npos;
    }));
    const auto parsed = Puzzle::parseDefinition(serialized, "Cleric round trip");
    CHECK(parsed == definition);
    const auto puzzle = Puzzle::loadFromDefinition(parsed, "Cleric round trip");
    CHECK(puzzle.playerStarts().size() == 2);
    CHECK(puzzle.playerStarts()[0].character == CharacterType::Cleric);
    CHECK(puzzle.playerStarts()[1].character == CharacterType::Rogue);
    CHECK(puzzle.wardrobes()[0].character == CharacterType::Cleric);
    CHECK(puzzle.isWalkable({ 4, 0, 1 }));
    definition.character = CharacterType::Cleric;
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(definition), "Cleric character") == definition);
    CHECK(characterTypeFromName("cleric") == CharacterType::Cleric);

    checkThrowsContaining([] { (void)Puzzle::parseDefinition({ "@cleric {\"cell\":[8,0,1]}",
        "@layer 0", "...", "@layer 1", "C  " }, "bad Cleric cell"); }, "outside the board");
    checkThrowsContaining([] { (void)Puzzle::parseDefinition({ "@cleric {\"cell\":[0,0,1]}",
        "@cleric {\"cell\":[0,0,1]}", "@layer 0", "...", "@layer 1", "C  " }, "duplicate Cleric"); }, "more than one record");
    checkThrowsContaining([] { (void)Puzzle::parseDefinition({ "@cleric {\"cell\":[1,0,1]}",
        "@layer 0", "...", "@layer 1", "CR " }, "Cleric on rock"); }, "needs one of these");
}

void testRangerStartsAndWardrobesRoundTrip()
{
    TEST("rangerStartsAndWardrobesRoundTrip");
    Puzzle::Definition definition { .layers = { { "...." }, { "CC00" } } };
    definition.layers[1][0][0] = tileTypeToChar(TileType::Ranger);
    definition.layers[1][0][1] = tileTypeToChar(TileType::Cleric);
    definition.layers[1][0][2] = tileTypeToChar(TileType::WardrobeRanger);
    const auto serialized = Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const auto& line) {
        return line.starts_with("@ranger ");
    }) == 2);
    CHECK(Puzzle::parseDefinition(serialized, "ranger round trip") == definition);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "ranger tiles");
    CHECK(puzzle.playerStarts()[0].character == CharacterType::Ranger);
    CHECK(puzzle.playerStarts()[1].character == CharacterType::Cleric);
    CHECK(puzzle.wardrobes()[0].character == CharacterType::Ranger);
    const auto legacyStart = Puzzle::parseDefinition(
        { "@character ranger", "@layer 0", "C." }, "ranger directive");
    CHECK(legacyStart.character == CharacterType::Ranger);

    definition.layers[1][0][1] = tileTypeToChar(TileType::Druid);
    definition.layers[1][0][3] = tileTypeToChar(TileType::WardrobeDruid);
    const auto druidSerialized = Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count_if(druidSerialized, [](const auto& line) {
        return line.starts_with("@druid ");
    }) == 2);
    CHECK(Puzzle::parseDefinition(druidSerialized, "druid round trip") == definition);

    const auto mixed = Puzzle::loadFromLines({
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
    Puzzle::Definition definition {
        .layers = { { "....." }, { "CCR D" } },
        .plates = { { { 0, 0, 1 }, TileType::PowerupForcePush },
                    { { 2, 0, 1 }, TileType::PowerupRotator } },
    };
    definition.layers[1][0][3] = tileTypeToChar(TileType::PowerupRotator);
    definition.layers[1][0][4] = tileTypeToChar(TileType::PowerupForcePush);
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count_if(lines, [](const auto& line) {
        return line.starts_with("@powerup ") && line.find(R"("type":"rotator")") != std::string::npos;
    }) == 2);
    CHECK(std::ranges::count_if(lines, [](const auto& line) {
        return line.starts_with("@powerup ") && line.find(R"("type":"force-push")") != std::string::npos;
    }) == 2);
    CHECK(std::ranges::none_of(lines, [](const auto& line) {
        return line.find_first_of("\x8e\x8f") != std::string::npos;
    }));
    CHECK(Puzzle::parseDefinition(lines, "powerup round trip") == definition);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "powerup tiles");
    CHECK(puzzle.powerups() == (std::vector<Puzzle::Powerup> {
        { { 0, 0, 1 }, TileType::PowerupForcePush },
        { { 2, 0, 1 }, TileType::PowerupRotator },
        { { 3, 0, 1 }, TileType::PowerupRotator },
        { { 4, 0, 1 }, TileType::PowerupForcePush },
    }));
    CHECK(puzzle.isWalkable({ 0, 0, 1 }));
    CHECK(puzzle.isWalkable({ 3, 0, 1 }));
    CHECK(puzzle.isWalkable({ 4, 0, 1 }));
    CHECK(puzzle.movableTiles().size() == 1);
    for (const auto type : { TileType::PowerupForcePush, TileType::PowerupRotator }) {
        CHECK(!tileTypeIsMovableObject(type));
        CHECK(!tileTypeSupportsEntity(type));
        CHECK(!tileTypeIsSignalSource(type));
        CHECK(!tileTypeIsRotator(type));
    }
    CHECK(puzzle.pressurePlates().empty());
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ "@powerup {\"cell\":[1,0,1],\"type\":\"unknown\"}",
            "@layer 0", "..", "@layer 1", "CD" }, "bad powerup type");
    }, "'type' cannot be");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ "@powerup {\"cell\":[1,0,1],\"type\":\"force-push\"}",
            "@powerup {\"cell\":[1,0,1],\"type\":\"rotator\"}",
            "@layer 0", "..", "@layer 1", "CD" }, "duplicate powerup");
    }, "or a unit");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ "@powerup {\"cell\":[1,0,1],\"type\":\"force-push\"}",
            "@layer 0", "..", "@layer 1", "C#" }, "powerup on wall");
    }, "or a unit");
}

void testEngineerStartsAndWardrobesRoundTrip()
{
    TEST("engineerStartsAndWardrobesRoundTrip");
    Puzzle::Definition definition { .layers = { { "...." }, { "CC00" } } };
    definition.layers[1][0][0] = tileTypeToChar(TileType::Engineer);
    definition.layers[1][0][2] = tileTypeToChar(TileType::WardrobeEngineer);
    const auto serialized = Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const auto& line) {
        return line.starts_with("@engineer ");
    }) == 2);
    CHECK(std::ranges::none_of(serialized, [](const auto& line) {
        return line.find('\x8c') != std::string::npos || line.find('\x8d') != std::string::npos;
    }));
    CHECK(Puzzle::parseDefinition(serialized, "engineer round trip") == definition);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "engineer tiles");
    CHECK(puzzle.playerStarts()[0].character == CharacterType::Engineer);
    CHECK(puzzle.playerStarts()[1].character == CharacterType::Rogue);
    CHECK(puzzle.wardrobes()[0].character == CharacterType::Engineer);
    CHECK(puzzle.isWalkable({ 2, 0, 1 }));
    CHECK(tileTypeIsOrganic(TileType::Engineer));
    CHECK(baseCharacterAbilities(CharacterType::Engineer).pushPower == 0);
    CHECK(characterTypeName(CharacterType::Engineer) == "engineer");
    const auto legacy = Puzzle::loadFromLines(
        { "@character engineer", "@layer 0", "....", "@layer 1", "C   " },
        "legacy Engineer");
    CHECK(legacy.character() == CharacterType::Engineer);
    CHECK(legacy.playerStarts()[0].character == CharacterType::Engineer);

    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ "@engineer {\"cell\":[0,0,1]}",
            "@engineer {\"cell\":[0,0,1]}", "@layer 0", "...", "@layer 1", "C  " },
            "duplicate Engineer");
    }, "more than one record");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ "@engineer {\"cell\":[1,0,1]}",
            "@layer 0", "...", "@layer 1", "CR " }, "Engineer on rock");
    }, "needs one of these");
}

void testWardrobeVariantsRoundTripAndRemainTraversable()
{
    TEST("wardrobeVariantsRoundTripAndRemainTraversable");
    const Puzzle::Definition definition {
        .layers = {
            { "......." },
            { "C09+*/?" },
        },
        .character = CharacterType::Lorekeeper,
    };
    const std::vector<std::string> serialized =
        Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(serialized, "wardrobe round trip") ==
        definition);

    const Puzzle puzzle = Puzzle::loadFromDefinition(definition, "wardrobes");
    const std::array<CharacterType, 6> characters {
        CharacterType::Lorekeeper,
        CharacterType::Rogue,
        CharacterType::Knight,
        CharacterType::Thief,
        CharacterType::Witch,
        CharacterType::Bard,
    };
    CHECK(puzzle.wardrobes().size() == characters.size());
    for (std::size_t i = 0; i < characters.size(); ++i) {
        const GridPosition3 position { static_cast<int>(i + 1), 0, 1 };
        CHECK(puzzle.isWalkable(position));
        const Puzzle::Wardrobe* wardrobe = puzzle.wardrobeAt(position);
        CHECK(wardrobe != nullptr);
        CHECK(wardrobe && wardrobe->character == characters[i]);
        CHECK(wardrobeTileForCharacter(characters[i]) ==
            puzzle.tileAt(position));
    }
}

void testStoneWallVariantsRoundTripAndSupportUnits()
{
    TEST("stoneWallVariantsRoundTripAndSupportUnits");
    const Puzzle::Definition definition {
        .layers = {
            { "........." },
            { "C#dfhikmr" },
            { "         " },
        },
    };
    const auto serialized = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(serialized, "stone wall round trip") == definition);
    const Puzzle puzzle = Puzzle::loadFromLines(serialized, "stone walls");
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
        CHECK(puzzle.tileAt({ x, 0, 1 }) == tile);
        CHECK(charToTileType(tileTypeToChar(tile)) == tile);
        CHECK(tileTypeFromName(tileTypeName(tile)) == tile);
        CHECK(tileTypeIsWall(tile));
        CHECK(wallStoneVariantFor(tile) == i);
        CHECK(tileTypeIsSolidBlock(tile));
        CHECK(tileTypeSupportsEntity(tile));
        CHECK(!tileTypeAllowsEntity(tile));
        CHECK(!tileTypeIsGround(tile));
        CHECK(!puzzle.isWalkable({ x, 0, 1 }));
        CHECK(puzzle.isWalkable({ x, 0, 2 }));
        CHECK(puzzle.supportingTileAt({ x, 0, 2 }) == tile);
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
    const Puzzle::Definition definition =
        Puzzle::parseDefinition(lines, "water metadata");
    CHECK(definition.waterLayer == 0U);
    CHECK(definition.layers.size() == 2);
    CHECK(Puzzle::serializeDefinition(definition) == lines);

    const Puzzle puzzle =
        Puzzle::loadFromDefinition(definition, "water metadata");
    CHECK(puzzle.waterLayer() == 0U);
    CHECK(puzzle.authoredTileAt({ 0, 0, 0 }) == TileType::Air);
    CHECK(puzzle.tileAt({ 0, 0, 0 }) == TileType::Water);
    CHECK(puzzle.tileAt({ 1, 0, 0 }) == TileType::Ground);
    CHECK(puzzle.tileAt({ 2, 0, 0 }) == TileType::Water);
    CHECK(puzzle.width() == 3);
    CHECK(puzzle.height() == 1);
    CHECK(puzzle.isWalkable({ 0, 0, 1 }));
}

void testDecorationMetadataRoundTrip()
{
    TEST("decorationMetadataRoundTrip");
    const Puzzle::Decoration decoration {
        .model = "Stone",
        .position = { 1.5f, 2.25f, 3.0f },
        .rotationDegrees = { 15.0f, -25.0f, 90.0f },
        .scale = { 0.5f, 1.25f, 2.0f },
        .pointLight = Puzzle::Decoration::PointLight {
            .offset = { 0.1f, -0.2f, 0.8f },
            .color = { 0.25f, 0.5f, 1.0f },
            .intensity = 3.5f,
            .range = 7.0f,
            .castsShadows = true,
            .shadowBias = 0.004f,
            .shadowOpacity = 0.7f,
        },
    };
    const Puzzle::Definition definition {
        .layers = {
            { "..." },
            { "C  " },
        },
        .decorations = { decoration },
    };

    const std::vector<std::string> serialized =
        Puzzle::serializeDefinition(definition);
    CHECK(serialized.front().starts_with("@decoration {"));
    CHECK(serialized.front().find("\"light\"") != std::string::npos);
    CHECK(serialized[1].empty());
    CHECK(serialized[2] == "@layer 0");
    const Puzzle::Definition parsed =
        Puzzle::parseDefinition(serialized, "decoration round trip");
    CHECK(parsed == definition);

    const Puzzle puzzle =
        Puzzle::loadFromDefinition(parsed, "decoration round trip");
    CHECK(puzzle.decorations().size() == 1);
    CHECK(puzzle.decorations().front() == decoration);
    CHECK(puzzle.tileAt({ 1, 0, 1 }) == TileType::Air);
    CHECK(puzzle.isWalkable({ 1, 0, 1 }));
}

void testSelectorMetadataRoundTripAndLookup()
{
    TEST("selectorMetadataRoundTripAndLookup");
    const Puzzle::Definition definition {
        .layers = {
            { "..." },
            { "C  " },
        },
        .selectors = {
            {
                .id = 1,
                .cell = { 1, 0, 1 },
                .target = PuzzleId { 18 },
            },
            {
                .id = 4,
                .cell = { 2, 0, 1 },
                .target = std::nullopt,
            },
        },
    };

    const std::vector<std::string> serialized =
        Puzzle::serializeDefinition(definition);
    CHECK(serialized[0] ==
        "@selector {\"cell\":[1,0,1],\"id\":1,\"target\":{\"puzzle\":18}}");
    CHECK(serialized[1] ==
        "@selector {\"cell\":[2,0,1],\"id\":4,\"target\":null}");
    CHECK(serialized[2].empty());
    auto legacy = serialized;
    legacy[0] = R"(@selector {"cell":[1,0,1],"id":1,"target":{"level":2,"screen":3}})";
    CHECK(Puzzle::parseDefinition(legacy, "legacy selector") == definition);

    const Puzzle::Definition parsed =
        Puzzle::parseDefinition(serialized, "selector round trip");
    CHECK(parsed == definition);

    const Puzzle puzzle =
        Puzzle::loadFromDefinition(parsed, "selector round trip");
    CHECK(puzzle.selectors().size() == 2);
    CHECK(puzzle.selectorAt({ 1, 0, 1 }) != nullptr);
    CHECK(puzzle.selectorAt({ 1, 0, 1 })->id == 1);
    CHECK(puzzle.selectorAt({ 1, 0, 1 })->target ==
        std::optional { PuzzleId { 18 } });
    CHECK(puzzle.selectorAt({ 0, 0, 1 }) == nullptr);
    CHECK(puzzle.tileAt({ 1, 0, 1 }) == TileType::Air);
    CHECK(puzzle.isWalkable({ 1, 0, 1 }));
}

void testEnemyGateMetadataRoundTripAndValidation()
{
    TEST("enemy gate metadata round trip and validation");
    const auto definition = Puzzle::parseDefinition({
        "@gate {\"cell\":[2,0,1],\"plates\":[],\"color\":[1,0.025,0.68],\"enemyGate\":true,\"startOpen\":true}",
        "@layer 0", "...", "@layer 1", "C G",
    }, "enemy gate");
    CHECK(charToTileType(definition.layers[1][0][2]) == TileType::EnemyGate);
    CHECK(definition.gates[0].enemyGate);
    CHECK(definition.gates[0].startOpen);
    const auto serialized = Puzzle::serializeDefinition(definition);
    CHECK(serialized.back() == "C G");
    CHECK(Puzzle::parseDefinition(serialized, "enemy gate round trip") == definition);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "enemy gate runtime");
    CHECK(puzzle.tileAt({ 2, 0, 1 }) == TileType::EnemyGate);
    CHECK(!puzzle.isWalkable({ 2, 0, 1 }));
    CHECK(tileTypeFromName("Enemy Gate") == TileType::EnemyGate);
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({
            "@gate {\"cell\":[2,0,1],\"plates\":[[1,0,1]],\"color\":[1,0,1],\"enemyGate\":true}",
            "@layer 0", "...", "@layer 1", "CPG",
        }, "invalid enemy gate links");
    }, "cannot link");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({
            "@gate {\"cell\":[2,0,1],\"plates\":[],\"color\":[1,0,1],\"enemyGate\":\"yes\"}",
            "@layer 0", "...", "@layer 1", "C G",
        }, "invalid enemy gate mode");
    }, "must be true or false");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({
            "@gate {\"cell\":[9,0,1],\"plates\":[],\"color\":[1,0,1],\"enemyGate\":true}",
            "@layer 0", "...", "@layer 1", "C G",
        }, "invalid enemy gate cell");
    }, "outside the board");
}

void testGateMetadataRoundTripAndValidation()
{
    TEST("gateMetadataRoundTripAndValidation");
    const Puzzle::Definition definition {
        .layers = {
            { "...." },
            { "CPG " },
        },
        .gates = { Puzzle::Gate {
            .cell = { 2, 0, 1 },
            .pressurePlates = { { 1, 0, 1 } },
            .color = { 0.2f, 0.65f, 1.0f },
        } },
    };
    const std::vector<std::string> serialized =
        Puzzle::serializeDefinition(definition);
    CHECK(serialized.front().starts_with("@gate "));
    const Puzzle::Definition parsed =
        Puzzle::parseDefinition(serialized, "gate round trip");
    CHECK(parsed == definition);

    const Puzzle puzzle = Puzzle::loadFromDefinition(parsed, "gate puzzle");
    CHECK(tileTypeToChar(TileType::Gate) == 'G');
    CHECK(charToTileType('G') == TileType::Gate);
    CHECK(puzzle.gates().size() == 1);
    CHECK(puzzle.gateAt({ 2, 0, 1 }) == &puzzle.gates().front());
    CHECK(puzzle.gateForPressurePlate({ 1, 0, 1 }) ==
        &puzzle.gates().front());
    CHECK(!puzzle.isWalkable({ 2, 0, 1 }));

    checkThrowsContaining([] {
        (void)Puzzle::loadFromDefinition({
            .layers = {
                { "..." },
                { "C G" },
            },
        }, "gate missing metadata");
    }, "requires an '@gate'");
    checkThrowsContaining([] {
        (void)Puzzle::loadFromDefinition({
            .layers = {
                { "..." },
                { "C.G" },
            },
            .gates = { Puzzle::Gate {
                .cell = { 2, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
            } },
        }, "gate bad link");
    }, "Pressure, Button or Lever tiles");
}

void testRotatorMetadataRoundTripAndValidation()
{
    TEST("rotatorMetadataRoundTripAndValidation");
    const Puzzle::Definition definition {
        .layers = {
            { "....." },
            { "CP)(G" },
        },
        .gates = { Puzzle::Gate {
            .cell = { 4, 0, 1 },
            .pressurePlates = { { 1, 0, 1 } },
        } },
        .rotators = {
            Puzzle::Rotator {
                .cell = { 2, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
                .color = { 0.9f, 0.3f, 0.2f },
            },
            Puzzle::Rotator { .cell = { 3, 0, 1 } },
        },
    };
    const std::vector<std::string> serialized =
        Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const std::string& line) {
        return line.starts_with("@rotator ");
    }) == 2);
    const Puzzle::Definition parsed =
        Puzzle::parseDefinition(serialized, "rotator round trip");
    CHECK(parsed == definition);

    const Puzzle puzzle = Puzzle::loadFromDefinition(parsed, "rotator puzzle");
    CHECK(tileTypeToChar(TileType::RotatorClockwise) == ')');
    CHECK(tileTypeToChar(TileType::RotatorCounterClockwise) == '(');
    CHECK(charToTileType(')') == TileType::RotatorClockwise);
    CHECK(charToTileType('(') == TileType::RotatorCounterClockwise);
    CHECK(rotatorQuarterTurns(TileType::RotatorClockwise) == 1);
    CHECK(rotatorQuarterTurns(TileType::RotatorCounterClockwise) == -1);
    CHECK(!rotatorQuarterTurns(TileType::PressurePlate));
    CHECK(puzzle.rotators().size() == 2);
    CHECK(puzzle.rotatorAt({ 2, 0, 1 }) == &puzzle.rotators().front());
    CHECK(puzzle.rotatorForPressurePlate({ 1, 0, 1 }) ==
        &puzzle.rotators().front());
    CHECK(puzzle.isWalkable({ 2, 0, 1 }));
    CHECK(puzzle.isWalkable({ 3, 0, 1 }));
    // A plate linked to both a gate and a rotator takes the gate's color.
    CHECK(puzzle.pressurePlateLinkColor({ 1, 0, 1 }) ==
        std::optional<Vec3>(puzzle.gates().front().color));

    checkThrowsContaining([] {
        (void)Puzzle::loadFromDefinition({
            .layers = {
                { "..." },
                { "C )" },
            },
        }, "rotator missing metadata");
    }, "requires an '@rotator'");
    checkThrowsContaining([] {
        (void)Puzzle::loadFromDefinition({
            .layers = {
                { "..." },
                { "C.)" },
            },
            .rotators = { Puzzle::Rotator {
                .cell = { 2, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
            } },
        }, "rotator bad link");
    }, "Pressure, Button or Lever tiles");
    checkThrowsContaining([] {
        (void)Puzzle::loadFromDefinition({
            .layers = {
                { "..." },
                { "CP." },
            },
            .rotators = { Puzzle::Rotator {
                .cell = { 2, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
            } },
        }, "rotator record without tile");
    }, "must contain its tile: Rotator");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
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
    const Puzzle::Definition definition {
        .layers = { { "....." }, { "CP. =" }, { "     " }, { "     " } },
        .elevators = { {
            .cell = { 4, 0, 1 },
            .color = { 0.2f, 0.4f, 0.9f },
            .levels = { 1, 3 },
        } },
    };
    const auto serialized = Puzzle::serializeDefinition(definition);
    const auto record = std::ranges::find_if(
        serialized,
        [](const std::string& line) { return line.starts_with("@elevator "); });
    CHECK(record != serialized.end() && record->find("\"levels\":[1,3]") != std::string::npos);
    CHECK(record != serialized.end() && record->find("\"plates\"") == std::string::npos);
    const auto parsed = Puzzle::parseDefinition(serialized, "elevator round trip");
    CHECK(parsed == definition);
    const Puzzle puzzle = Puzzle::loadFromDefinition(parsed, "elevator level");
    CHECK(tileTypeToChar(TileType::Elevator) == '=');
    CHECK(charToTileType('=') == TileType::Elevator);
    CHECK(tileTypeIsElevator(TileType::Elevator));
    CHECK(tileTypeIsPlate(TileType::Elevator));
    CHECK(!tileTypeIsSolidBlock(TileType::Elevator));
    CHECK(tileTypeAllowsEntity(TileType::Elevator));
    CHECK(puzzle.elevators().size() == 1);
    CHECK(puzzle.elevatorAt({ 4, 0, 1 }) == &puzzle.elevators().front());
    CHECK(puzzle.elevators().front().startStop() == 0);
    CHECK(!puzzle.pressurePlateLinkColor({ 1, 0, 1 }));
    CHECK(puzzle.isWalkable({ 4, 0, 1 }));
    CHECK(!puzzle.isWalkable({ 4, 0, 2 }));

    auto occupied = definition;
    occupied.layers[1][0][4] = 'R';
    occupied.plates.push_back({ { 4, 0, 1 }, TileType::Elevator });
    const auto covered = Puzzle::parseDefinition(Puzzle::serializeDefinition(occupied), "loaded lift");
    CHECK(covered == occupied);
    const auto loaded = Puzzle::loadFromDefinition(covered, "loaded lift");
    CHECK(loaded.plateAt({ 4, 0, 1 }) == TileType::Elevator);
    CHECK(loaded.movableTiles().size() == 1);
    occupied.elevators.clear();
    checkThrowsContaining([&] { (void)Puzzle::loadFromDefinition(occupied, "missing lift"); },
        "requires an '@elevator'");

    const auto loadWith = [&](std::vector<int> levels) {
        return [&, levels = std::move(levels)] {
            auto invalid = definition;
            invalid.elevators.front().levels = levels;
            (void)Puzzle::loadFromDefinition(invalid, "elevator validation");
        };
    };
    checkThrowsContaining(loadWith({ 0, 2 }), "include the layer");
    checkThrowsContaining(loadWith({ 1, 4 }), "existing layers");
    checkThrowsContaining(loadWith({ 1, 1 }), "more than once");
    checkThrowsContaining(loadWith({}), "exactly two");
    checkThrowsContaining(loadWith({ 1 }), "exactly two");
    checkThrowsContaining(loadWith({ 1, 2, 3 }), "exactly two");
    checkThrowsContaining(loadWith({ 1, -1 }), "must not be negative");
    checkThrowsContaining([] {
        (void)Puzzle::loadFromDefinition({
            .layers = { { "..." }, { "CP " } },
            .elevators = { { .cell = { 2, 0, 0 }, .levels = { 0, 1 } } },
        }, "elevator record without tile");
    }, "must contain its tile: Elevator");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            {
                "@elevator {\"cell\":[2,0,0],\"color\":[1,1,1]}",
                "@layer 0",
                "..=",
            },
            "elevator without levels");
    }, "'levels'");
    for (const std::string levels : { "[]", "[0]", "[0,1,2]" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({
                R"(@elevator {"cell":[2,0,0],"levels":)" + levels + "}",
                "@layer 0", "..=", "@layer 1", "C  ", "@layer 2", "   ",
            }, "invalid two-stop route");
        }, "exactly two");
    }
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            {
                "@layer 0",
                "..=",
                "@elevator {\"cell\":[2,0,0],\"plates\":[],\"color\":[1,1,1],\"levels\":[0]}",
            },
            "elevator after layer");
    }, "before '@layer 0'");
}

void testLegacyElevatorMigration()
{
    TEST("old three-stop lifts retain all destinations at rider height");
    const std::vector<std::string> lines {
        R"(@elevator {"cell":[2,1,0],"color":[0.1,0.7,1.0],"levels":[0,1,3],"plates":[[1,1,1]]})",
        "@layer 0", "FFFF", "FF=A",
        "@layer 1", "   .", "CP .",
        "@layer 2", "   .", "    ",
        "@layer 3", "   .", "   .",
    };
    const auto original = lines;
    const auto upgraded = Puzzle::parseDefinition(lines, "legacy multi-stop lift");
    CHECK(lines == original);
    CHECK(upgraded.layers.size() == 5);
    CHECK(upgraded.layers[0][1] == "FFFA");
    CHECK(upgraded.layers[1][1] == "CP=.");
    CHECK(upgraded.layers.back()[0] == "  = ");
    CHECK(upgraded.elevators.size() == 2);
    const auto puzzle = Puzzle::loadFromDefinition(upgraded, "upgraded lift");
    const auto* low = puzzle.elevatorAt({ 2, 1, 1 });
    const auto* high = puzzle.elevatorAt({ 2, 0, 4 });
    CHECK(low && low->levels == std::vector<int>({ 1, 2 }));
    CHECK(high && high->levels == std::vector<int>({ 1, 4 }));
    CHECK(low && high && low->color == high->color && low->color.y == 0.7f);
    CHECK(!puzzle.pressurePlateLinkColor({ 1, 1, 1 }));
    const auto saved = Puzzle::serializeDefinition(upgraded);
    CHECK(std::ranges::none_of(saved, [](const auto& line) {
        return line.starts_with("@elevator ") && line.find("\"plates\"") != std::string::npos;
    }));
    CHECK(Puzzle::parseDefinition(saved, "upgraded lift reload") == upgraded);

    TEST("nonsequential legacy routes allocate separate shafts for each additional stop");
    const auto extra = Puzzle::loadFromLines({
        R"(@elevator {"cell":[2,0,0],"levels":[0,1,3,2],"plates":[]})",
        "@layer 0", "FF=FF", "@layer 1", "C    ", "@layer 2", "     ", "@layer 3", "     ",
    }, "four old stops");
    CHECK(extra.elevators().size() == 3);
    CHECK(extra.elevatorAt({ 2, 0, 1 }) != nullptr);
    CHECK(extra.elevatorAt({ 1, 0, 4 }) != nullptr);
    CHECK(extra.elevatorAt({ 3, 0, 3 }) != nullptr);

    TEST("unfinished old routes gain a second stop without displacing a rider");
    for (const std::string levels : { "", R"(,"levels":[])", R"(,"levels":[0])" }) {
        const auto draft = Puzzle::parseDefinition({
            R"(@elevator {"cell":[1,0,0],"plates":[])" + levels + "}",
            "@layer 0", ".=.", "@layer 1", " C ",
        }, "legacy draft");
        CHECK(draft.layers[1][0] == " C ");
        CHECK(draft.layers.size() == 3);
        CHECK(draft.elevators.size() == 1);
        CHECK(draft.elevators.front().levels == std::vector<int>({ 1, 2 }));
        const auto board = Puzzle::loadFromDefinition(draft, "covered old lift");
        CHECK(board.plateAt({ 1, 0, 1 }) == TileType::Elevator);
        CHECK((board.playerStart() == GridPosition3 { 1, 0, 1 }));
        CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(draft), "saved draft") == draft);
    }

    TEST("a descending old lift leaves the shaft open and carries its existing occupant");
    const auto descending = Puzzle::parseDefinition({
        R"(@elevator {"cell":[1,0,2],"levels":[0,2],"plates":[]})",
        "@layer 0", "...", "@layer 1", "C  ", "@layer 2", ".=.", "@layer 3", " R ",
    }, "descending legacy lift");
    CHECK(descending.layers[2][0] == ". .");
    CHECK(descending.layers[3][0] == " R ");
    const auto lower = Puzzle::loadFromDefinition(descending, "lower landing");
    CHECK(lower.elevatorAt({ 1, 0, 3 }) != nullptr);
    CHECK(lower.plateAt({ 1, 0, 3 }) == TileType::Elevator);
    CHECK(lower.movableTiles().size() == 1);

    TEST("existing surfaces above an old lift stay intact");
    const auto occupied = Puzzle::parseDefinition({
        R"(@elevator {"cell":[1,0,0],"levels":[0,2],"plates":[]})",
        R"(@plate {"cell":[1,0,1],"tile":"End"})",
        "@layer 0", ".=.", "@layer 1", " C ", "@layer 2", "   ",
    }, "covered goal over legacy lift");
    const auto retained = Puzzle::loadFromDefinition(occupied, "retained goal");
    CHECK(retained.plateAt({ 1, 0, 1 }) == TileType::End);
    CHECK(retained.elevatorAt({ 1, 0, 0 }) != nullptr);
}

void testGateStartOpenRoundTrips()
{
    TEST("gateStartOpenRoundTrips");
    const Puzzle::Definition definition {
        .layers = { { "...." }, { "CPGG" } },
        .gates = {
            Puzzle::Gate {
                .cell = { 2, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
            },
            Puzzle::Gate {
                .cell = { 3, 0, 1 },
                .pressurePlates = { { 1, 0, 1 } },
                .startOpen = true,
            },
        },
    };
    const std::vector<std::string> serialized =
        Puzzle::serializeDefinition(definition);
    // Only the start-open gate writes the field, so older screens are
    // unchanged by a save.
    CHECK(std::ranges::count_if(serialized, [](const std::string& line) {
        return line.find("startOpen") != std::string::npos;
    }) == 1);
    const Puzzle::Definition parsed =
        Puzzle::parseDefinition(serialized, "start-open round trip");
    CHECK(parsed == definition);
    const Puzzle puzzle = Puzzle::loadFromDefinition(parsed, "start-open puzzle");
    CHECK(!puzzle.gateAt({ 2, 0, 1 })->startOpen);
    CHECK(puzzle.gateAt({ 3, 0, 1 })->startOpen);

    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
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
    const Puzzle::Definition definition {
        .layers = { { "...." }, { "CPPG" } },
        .gates = { Puzzle::Gate {
            .cell = { 3, 0, 1 },
            .pressurePlates = { { 1, 0, 1 } },
        } },
        .linkColors = { Puzzle::LinkColor {
            .cell = { 2, 0, 1 },
            .color = { 0.1f, 0.9f, 0.2f },
        } },
    };
    const std::vector<std::string> serialized =
        Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const std::string& line) {
        return line.starts_with("@linkcolor ");
    }) == 1);
    const Puzzle::Definition parsed =
        Puzzle::parseDefinition(serialized, "link color round trip");
    CHECK(parsed == definition);
    // Gameplay reads only the explicit plate list.
    const Puzzle puzzle = Puzzle::loadFromDefinition(parsed, "link color puzzle");
    CHECK(puzzle.gateAt({ 3, 0, 1 })->pressurePlates ==
        (std::vector<GridPosition3> { { 1, 0, 1 } }));
    CHECK(!puzzle.pressurePlateLinkColor(GridPosition3 { 2, 0, 1 }).has_value());

    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            {
                "@linkcolor {\"cell\":[1,0,1],\"color\":[2,0,0]}",
                "@layer 0",
                "...",
            },
            "bad link color");
    }, "from zero to one");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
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
    const Puzzle::Definition legacy {
        .layers = { { "...." }, { "CPRG" } },
        .gates = { Puzzle::Gate {
            .cell = { 3, 0, 1 },
            .pressurePlates = { { 1, 0, 1 } },
            .color = color,
        } },
        .objectLinks = { Puzzle::ObjectLink {
            .cell = { 2, 0, 1 },
            .color = color,
        } },
    };
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(legacy), "legacy links")
        .linkGroupNames.empty());
    Puzzle::Definition named = legacy;
    const Puzzle::LinkGroupName device { .color = color, .name = "Porte \xc3\xa9troite" };
    const Puzzle::LinkGroupName object {
        .kind = Puzzle::LinkGroupKind::Object,
        .color = color,
        .name = "Counterweight",
    };
    named.linkGroupNames = { object, device };
    const auto serialized = Puzzle::serializeDefinition(named);
    const auto parsed = Puzzle::parseDefinition(serialized, "named links");
    CHECK(parsed.linkGroupNames == (std::vector { device, object }));
    CHECK(Puzzle::serializeDefinition(parsed) == serialized);
    CHECK(parsed.gates == legacy.gates);
    CHECK(parsed.objectLinks == legacy.objectLinks);
    CHECK(solution::puzzleDigest(parsed) == solution::puzzleDigest(legacy));
    const Puzzle puzzle = Puzzle::loadFromDefinition(parsed, "named links");
    CHECK(puzzle.gateAt({ 3, 0, 1 })->pressurePlates ==
        (std::vector<GridPosition3> { { 1, 0, 1 } }));
    CHECK(puzzle.movableLinkColor(0) == std::optional(color));

    Puzzle::Definition flat = Puzzle::parseDefinition({ "C." }, "flat screen");
    flat.linkGroupNames.push_back(device);
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(flat), "flat named screen") == flat);
}

void testLinkGroupNameValidation()
{
    TEST("linkGroupNameValidation");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({
            R"(@linkname {"color":[0.25,0.5,0.75],"name":"First"})",
            R"(@linkname {"color":[0.251,0.5,0.75],"kind":"device","name":"Second"})",
            "@layer 0",
            "C.",
        }, "duplicate names");
    }, "duplicate names");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({
            "@layer 0",
            "C.",
            R"(@linkname {"color":[0,0,0],"name":"Late"})",
        }, "late name");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({
            R"(@linkname {"color":[0,0,0],"kind":"portal","name":"Wrong kind"})",
            "@layer 0",
            "C.",
        }, "wrong kind");
    }, "'kind'");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({
            R"(@linkname {"color":[-0.5,0,0],"name":"Wrong color"})",
            "@layer 0",
            "C.",
        }, "wrong color");
    }, "from zero to one");
    CHECK(!Puzzle::isValidLinkGroupName(""));
    CHECK(!Puzzle::isValidLinkGroupName("   "));
    CHECK(!Puzzle::isValidLinkGroupName("First\nSecond"));
    CHECK(!Puzzle::isValidLinkGroupName("First\xe2\x80\xa8Second"));
    CHECK(!Puzzle::isValidLinkGroupName("Invalid \xc0"));
    CHECK(!Puzzle::isValidLinkGroupName(std::string(Puzzle::maxLinkGroupNameBytes + 1, 'a')));
    CHECK(Puzzle::isValidLinkGroupName(std::string(Puzzle::maxLinkGroupNameBytes, 'a')));
}

void testObjectLinksRoundTripAndValidateMovableCells()
{
    TEST("objectLinksRoundTripAndValidateMovableCells");
    const Vec3 blue { 0.2f, 0.4f, 1.0f };
    const Puzzle::Definition definition {
        .layers = { { "....." }, { "CR n " } },
        .objectLinks = {
            { .cell = { 1, 0, 1 }, .color = blue },
            { .cell = { 3, 0, 1 }, .color = blue },
        },
    };
    const std::vector<std::string> serialized =
        Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const std::string& line) {
        return line.starts_with("@objectlink ");
    }) == 2);
    const Puzzle::Definition parsed =
        Puzzle::parseDefinition(serialized, "object link round trip");
    CHECK(parsed == definition);

    const Puzzle puzzle = Puzzle::loadFromDefinition(parsed, "object link puzzle");
    CHECK(puzzle.objectLinks() == definition.objectLinks);
    CHECK(puzzle.movableLinkColor(0) == std::optional<Vec3>(blue));
    CHECK(puzzle.movableLinkColor(1) == std::optional<Vec3>(blue));
    CHECK(puzzle.movablesAreLinked(0, 1));
    CHECK(!puzzle.movablesAreLinked(0, 99));

    checkThrowsContaining([] {
        (void)Puzzle::loadFromDefinition({
            .layers = { { "..." }, { "C  " } },
            .objectLinks = {
                { .cell = { 1, 0, 1 }, .color = { 1.0f, 0.0f, 0.0f } },
            },
        }, "object link without object");
    }, "must contain a movable object");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            {
                "@objectlink {\"cell\":[1,0,1],\"color\":[2,0,0]}",
                "@layer 0",
                "...",
            },
            "bad object link color");
    }, "from zero to one");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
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
        const bool expected = tileTypeIsCrystalBeamEmitter(definition.type) ||
            crystalMagicMirrorTiles.contains(definition.type) ||
            std::ranges::find(organicTypes, definition.type) != organicTypes.end();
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

    const Puzzle::Definition definition {
        .layers = {
            { "......" },
            { "QPR1(E" },
        },
        .rotators = {
            Puzzle::Rotator {
                .cell = { 3, 0, 1 },
                .pressurePlates = { { 1, 0, 1 }, { 2, 0, 1 } },
            },
            Puzzle::Rotator { .cell = { 4, 0, 1 } },
        },
        .plates = {
            Puzzle::Plate { .cell = { 2, 0, 1 }, .tile = TileType::PressurePlate },
            Puzzle::Plate { .cell = { 0, 0, 1 }, .tile = TileType::End },
            Puzzle::Plate { .cell = { 3, 0, 1 }, .tile = TileType::RotatorClockwise },
        },
    };
    const std::vector<std::string> serialized =
        Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count_if(serialized, [](const std::string& line) {
        return line.starts_with("@plate ");
    }) == 3);
    const Puzzle::Definition parsed =
        Puzzle::parseDefinition(serialized, "plate round trip");
    // Parsing puts records in canonical cell order.
    CHECK(parsed.plates.size() == 3);
    CHECK(parsed.plates.front().cell == GridPosition3({ 0, 0, 1 }));
    CHECK(Puzzle::serializeDefinition(parsed) == serialized);

    const Puzzle puzzle = Puzzle::loadFromDefinition(parsed, "plate puzzle");
    CHECK(puzzle.coveredPlates().size() == 3);
    // A unit standing on a plate leaves the plate in the static grid.
    CHECK(puzzle.tileAt({ 0, 0, 1 }) == TileType::End);
    CHECK(puzzle.tileAt({ 2, 0, 1 }) == TileType::PressurePlate);
    // Mirrors leave their plate in the static grid, just like other units.
    CHECK(puzzle.tileAt({ 3, 0, 1 }) == TileType::RotatorClockwise);
    CHECK(puzzle.plateAt({ 3, 0, 1 }) == TileType::RotatorClockwise);
    CHECK(puzzle.plateAt({ 4, 0, 1 }) == TileType::RotatorCounterClockwise);
    CHECK(puzzle.plateAt({ 5, 0, 1 }) == TileType::End);
    CHECK(!puzzle.plateAt({ 0, 0, 0 }));
    CHECK(puzzle.pressurePlates().size() == 2);
    CHECK(puzzle.ends().size() == 2);
    CHECK(puzzle.movableTiles().size() == 2);
    CHECK(puzzle.playerStarts().front().position == GridPosition3({ 0, 0, 1 }));

    const auto plateUnder = [](char occupant, TileType plate) {
        std::string row = "Q ";
        row += occupant;
        return Puzzle::Definition {
            .layers = { { "..." }, { row } },
            .plates = { Puzzle::Plate { .cell = { 2, 0, 1 }, .tile = plate } },
        };
    };
    // Pushing the mirror away exposes the End for a hero.
    const Puzzle coveredEnd = Puzzle::loadFromDefinition(
        plateUnder('1', TileType::End), "end under mirror");
    CHECK(coveredEnd.ends().size() == 1);
    CHECK(coveredEnd.plateAt({ 2, 0, 1 }) == TileType::End);

    checkThrowsContaining([&] {
        (void)Puzzle::loadFromDefinition(
            plateUnder('#', TileType::PressurePlate), "plate under wall");
    }, "beneath a unit, mirror, gate or water");
    checkThrowsContaining([&] {
        (void)Puzzle::loadFromDefinition(
            plateUnder(' ', TileType::PressurePlate), "plate under air");
    }, "beneath a unit, mirror, gate or water");
    checkThrowsContaining([&] {
        (void)Puzzle::loadFromDefinition({
            .layers = { { "..." }, { "Q R" } },
            .plates = { Puzzle::Plate { .cell = { 7, 0, 1 } } },
        }, "plate outside board");
    }, "beneath a unit, mirror, gate or water");
    checkThrowsContaining([&] {
        (void)Puzzle::loadFromDefinition(
            plateUnder('R', TileType::RotatorClockwise), "rotator plate without record");
    }, "requires an '@rotator'");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            {
                "@plate {\"cell\":[1,0,1],\"tile\":\"Wall\"}",
                "",
                "@layer 0",
                "..",
            },
            "non-plate record");
    }, "must name a plate tile");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            {
                "@plate {\"cell\":[1,0,1],\"tile\":\"End\"}",
                "@plate {\"cell\":[1,0,1],\"tile\":\"Pressure\"}",
                "",
                "@layer 0",
                "..",
            },
            "duplicate plate");
    }, "more than one Plate record");
}

void testParserRejectsMalformedStructure()
{
    TEST("parserRejectsMalformedStructure");
    checkThrowsContaining([] { (void)Puzzle::parseLayerRows({}, "empty"); }, "Puzzle is empty");
    checkThrowsContaining([] {
        (void)Puzzle::parseLayerRows({ "@layer 1", "C" }, "bad start");
    }, "sequential");
    checkThrowsContaining([] {
        (void)Puzzle::parseLayerRows({ "@layer 0", "C", "@layer 2", "." }, "gap");
    }, "sequential");
    checkThrowsContaining([] {
        (void)Puzzle::parseLayerRows({ "C", "@layer 0", "." }, "early data");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Puzzle::parseLayerRows({ "@layer 0", "C", "@layer 1", "" }, "empty layer");
    }, "Every layer");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ "@water 0", "C" }, "water legacy");
    }, "requires explicit");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@decoration {}", "C" }, "decoration legacy");
    }, "requires explicit");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@selector {}", "C" }, "selector legacy");
    }, "requires explicit");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@character wizard", "@layer 0", "C" },
            "unknown character");
    }, "expected '@character lorekeeper'");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@character rogue", "@character knight", "@layer 0", "C" },
            "duplicate character");
    }, "more than one '@character'");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@layer 0", "C", "@character rogue" },
            "late character");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@water nope", "@layer 0", "C" },
            "bad water");
    }, "expected '@water N'");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@water 0", "@water 0", "@layer 0", "C" },
            "duplicate water");
    }, "more than one");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@water 1", "@layer 0", "C" },
            "missing water layer");
    }, "existing layer");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@layer 0", "C", "@water 0" },
            "late water");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@decoration not-json", "@layer 0", "C" },
            "bad decoration json");
    }, "Invalid decoration JSON");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@decoration {\"model\":\"Stone\",\"position\":[0,0,0],"
              "\"rotation\":[0,0,0],\"scale\":[1,0,1]}",
              "@layer 0", "C" },
            "zero decoration scale");
    }, "greater than zero");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@decoration {\"model\":\"Lamp\",\"position\":[0,0,0],"
              "\"rotation\":[0,0,0],\"scale\":[1,1,1],"
              "\"light\":{\"offset\":[0,0,1],\"color\":[1,1,1],"
              "\"intensity\":2,\"range\":0,\"castsShadows\":true,"
              "\"shadowBias\":0.01,\"shadowOpacity\":1}}",
              "@layer 0", "C" },
            "zero point light range");
    }, "out of range");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@layer 0", "C",
              "@decoration {\"model\":\"Stone\",\"position\":[0,0,0],"
              "\"rotation\":[0,0,0],\"scale\":[1,1,1]}" },
            "late decoration");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@selector not-json", "@layer 0", "C" },
            "bad selector json");
    }, "Invalid selector JSON");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@selector {\"id\":0,\"cell\":[0,0,0],\"target\":null}",
              "@layer 0", "C" },
            "zero selector id");
    }, "greater than zero");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@selector {\"id\":1,\"cell\":[0,-1,0],\"target\":null}",
              "@layer 0", "C" },
            "negative selector cell");
    }, "must not be negative");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@selector {\"id\":1,\"cell\":[0,0,0],\"target\":null}",
              "@selector {\"id\":1,\"cell\":[1,0,0],\"target\":null}",
              "@layer 0", "C." },
            "duplicate selector id");
    }, "duplicate selector id");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@selector {\"id\":1,\"cell\":[0,0,0],\"target\":null}",
              "@selector {\"id\":2,\"cell\":[0,0,0],\"target\":null}",
              "@layer 0", "C" },
            "duplicate selector cell");
    }, "more than one selector at the same cell");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition(
            { "@layer 0", "C",
              "@selector {\"id\":1,\"cell\":[0,0,0],\"target\":null}" },
            "late selector");
    }, "before '@layer 0'");
}

void testPuzzleValidationErrors()
{
    TEST("puzzleValidationErrors");
    constexpr char unknownTile = [] {
        for (int byte = 255; byte >= 0; --byte) {
            const char candidate = static_cast<char>(byte);
            if (!tileTypeDefinitionsContainCharacter(candidate)) return candidate;
        }
        return char {};
    }();
    static_assert(!tileTypeDefinitionsContainCharacter(unknownTile));
    checkThrowsContaining([] {
        (void)Puzzle::loadFromLayers({}, "no layers");
    }, "no layers");
    checkThrowsContaining([] {
        (void)Puzzle::loadFromLayers({ { "" } }, "no tiles");
    }, "no tiles");
    checkThrowsContaining([] {
        (void)Puzzle::loadFromLayers({ { "..." } }, "no player");
    }, "missing a hero");
    const Puzzle multipleHeroes = Puzzle::loadFromLayers(
        { { "QKUHB" } }, "multiple heroes");
    CHECK(multipleHeroes.playerStarts().size() == 5);
    CHECK(multipleHeroes.playerStarts()[0].character == CharacterType::Rogue);
    CHECK(multipleHeroes.playerStarts()[1].character == CharacterType::Knight);
    CHECK(multipleHeroes.playerStarts()[2].character == CharacterType::Thief);
    CHECK(multipleHeroes.playerStarts()[3].character == CharacterType::Witch);
    CHECK(multipleHeroes.playerStarts()[4].character == CharacterType::Bard);
    checkThrowsContaining([] {
        (void)Puzzle::loadFromLayers({ { std::string("C") + unknownTile } }, "unknown tile");
    }, "Unknown puzzle tile");
    checkThrowsContaining([] {
        (void)Puzzle::loadFromLayers({ { "..." }, { "LC " } }, "unsupported ladder");
    }, "same layer");
    checkThrowsContaining([] {
        (void)Puzzle::loadFromDefinition({
            .layers = { { "." }, { "C" } },
            .selectors = { Puzzle::PuzzleSelector {
                .id = 1,
                .cell = { 0, 0, 0 },
            } },
        }, "unsupported selector");
    }, "supported walkable cell");
}

void testMinecartMetadataRoutesAndValidation()
{
    TEST("minecartMetadataRoutesAndValidation");
    // The shared corner GLB is authored north-west. These rotations must
    // agree with the connector masks or a track can look joined in the editor
    // while route construction sees it as disconnected.
    CHECK(tileTypeQuarterTurns(TileType::RailCornerNorthWest) == 0U);
    CHECK(tileTypeQuarterTurns(TileType::RailCornerNorthEast) == 1U);
    CHECK(tileTypeQuarterTurns(TileType::RailCornerSouthEast) == 2U);
    CHECK(tileTypeQuarterTurns(TileType::RailCornerSouthWest) == 3U);
    const Puzzle::Definition eastDefinition {
        .layers = {
            { "......" },
            { "_-M-_C" },
        },
        .plates = {
            { .cell = { 2, 0, 1 }, .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Puzzle::Minecart {
            .cell = { 2, 0, 1 },
            .pressurePlates = {},
            .initialDirection = 1,
        } },
        .character = CharacterType::Rogue,
    };
    const std::vector<std::string> serialized =
        Puzzle::serializeDefinition(eastDefinition);
    CHECK(Puzzle::parseDefinition(serialized, "minecart round trip") ==
        eastDefinition);

    const Puzzle east = Puzzle::loadFromDefinition(eastDefinition, "east route");
    CHECK(east.minecarts().size() == 1);
    CHECK(east.minecartRoutes()[0].stops ==
        (std::vector<GridPosition3> {
            { 2, 0, 1 }, { 4, 0, 1 },
        }));
    CHECK(!east.minecartRoutes()[0].loop);

    Puzzle::Definition westDefinition = eastDefinition;
    westDefinition.minecarts[0].initialDirection = 3;
    const Puzzle west = Puzzle::loadFromDefinition(westDefinition, "west route");
    CHECK(west.minecartRoutes()[0].stops ==
        (std::vector<GridPosition3> {
            { 2, 0, 1 }, { 0, 0, 1 },
        }));

    const Puzzle loop = Puzzle::loadFromDefinition({
        .layers = {
            { "....", "....", "...." },
            { "6M7C", "| !P", "5_8." },
        },
        .plates = {
            { .cell = { 1, 0, 1 }, .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Puzzle::Minecart {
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

    Puzzle::Definition missingStop = eastDefinition;
    missingStop.plates.clear();
    checkThrowsContaining([&] {
        (void)Puzzle::loadFromDefinition(missingStop, "missing stop");
    }, "on top of a Rail Stop");

    Puzzle::Definition wrongDirection = eastDefinition;
    wrongDirection.minecarts[0].initialDirection = 0;
    checkThrowsContaining([&] {
        (void)Puzzle::loadFromDefinition(wrongDirection, "wrong direction");
    }, "must follow its starting Rail Stop");
}

void testRaggedLayersNormalizeToAir()
{
    TEST("raggedLayersNormalizeToAir");
    const Puzzle puzzle = Puzzle::loadFromLayers({
        { "....", ".." },
        { "C", " R#" },
    }, "ragged");

    CHECK(puzzle.width() == 4);
    CHECK(puzzle.height() == 2);
    CHECK(puzzle.depth() == 2);
    CHECK(puzzle.playerStart() == GridPosition3({ 0, 0, 1 }));
    CHECK(puzzle.movableTiles().size() == 1);
    CHECK(puzzle.movableTiles()[0].position == GridPosition3({ 1, 1, 1 }));
    CHECK(puzzle.tileAt({ 0, 0, 1 }) == TileType::Air);
    CHECK(puzzle.tileAt({ 1, 1, 1 }) == TileType::Air);
    CHECK(puzzle.tileAt({ 3, 1, 1 }) == TileType::Air);
    CHECK(puzzle.supportingTileAt({ 0, 0, 1 }) == TileType::Ground);
    CHECK(puzzle.isWalkable({ 0, 0, 1 }));
    CHECK(!puzzle.isWalkable({ 3, 1, 1 }));
    CHECK(!puzzle.inBounds({ -1, 0, 0 }));
    CHECK(!puzzle.supportingTileAt({ 0, 0, 0 }));
}

void testDecorativeBlocksBecomeGround()
{
    TEST("decorativeBlocksBecomeGround");
    // The tile is gone, though boards still hold its symbol as a placeholder.
    CHECK(!charToTileType('D'));
    const auto rows = [](const Puzzle::Definition& definition, std::size_t layer) {
        return definition.layers.at(layer).at(0);
    };
    // Around the puzzle: the board keeps the frame the blocks were left out of.
    const auto surrounded = Puzzle::parseDefinition({
        "@layer 0", "D...D", "@layer 1", " C P ", "@layer 2", "D   D" }, "surrounded");
    CHECK(rows(surrounded, 0) == "....." && rows(surrounded, 2) == ".   .");
    CHECK((surrounded.zoom == BoardZoom { .cell = { 1, 0, 0 }, .width = 3, .height = 1, .depth = 2 }));
    CHECK(!Puzzle::loadFromDefinition(surrounded, "surrounded").isWalkable({ 0, 0, 2 }));
    const auto saved = Puzzle::serializeDefinition(surrounded);
    CHECK(std::ranges::none_of(saved, [](const auto& line) { return line.find('D') != std::string::npos; }));
    CHECK(Puzzle::parseDefinition(saved, "saved") == surrounded);

    // Within what was framed already, nothing needs to be kept.
    const auto inside = Puzzle::parseDefinition({ "@layer 0", "...", "@layer 1", "CDP" }, "inside");
    CHECK(rows(inside, 1) == "C.P" && !inside.zoom);
    CHECK(rows(Puzzle::parseDefinition({ "CD." }, "plain rows"), 0) == "C..");
    // A zoom that was set wins over the one the blocks imply.
    const auto set = Puzzle::parseDefinition({ R"(@zoom {"cell":[0,0,0],"size":[2,1,1]})",
        "@layer 0", "...D", "@layer 1", "C P " }, "already set");
    CHECK((set.zoom == BoardZoom { .width = 2 }));

    // A piston and a powerup keep the placeholder on disk, and only there.
    Puzzle::Definition placed { .layers = { { "......" }, { "C     " } },
        .pistons = { { .cell = { 2, 0, 1 } } } };
    placed.layers[1][0][2] = tileTypeToChar(TileType::PistonEast);
    placed.layers[1][0][4] = tileTypeToChar(TileType::PowerupRotator);
    auto lines = Puzzle::serializeDefinition(placed);
    CHECK(std::ranges::count(lines, "C D D ") == 1);
    CHECK(Puzzle::parseDefinition(lines, "placeholders") == placed);
    std::ranges::replace(lines, std::string("C D D "), std::string("C D DD"));
    placed.layers[1][0][5] = tileTypeToChar(TileType::Ground);
    CHECK(Puzzle::parseDefinition(lines, "placeholders and a block") == placed);
}

void testBoardZoomRecord()
{
    TEST("boardZoomRecord");
    Puzzle::Definition definition { .layers = { { "C." } } };
    CHECK((Puzzle::loadFromLines({ "C." }, "legacy screen").framedBox() == BoardZoom { .width = 2 }));
    CHECK((Puzzle::automaticZoom(definition) == BoardZoom { .width = 2 }));
    CHECK(!Puzzle::automaticZoom({ .layers = { { "  " } } }));
    definition.zoom = BoardZoom { .cell = { -2, 1, 0 }, .width = 9, .height = 5, .depth = 2 };
    auto lines = Puzzle::serializeDefinition(definition);
    CHECK(lines.front() == R"(@zoom {"cell":[-2,1,0],"size":[9,5,2]})");
    CHECK(Puzzle::parseDefinition(lines, "board zoom") == definition);
    CHECK(Puzzle::loadFromLines(lines, "board zoom").framedBox() == definition.zoom);
    definition.zoom->scale = 1.25f;
    lines = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(lines, "scaled zoom") == definition);
    for (const std::string payload : {
            R"({"cell":[0,0,0]})",
            R"({"cell":[0,0],"size":[2,1,1]})",
            R"({"cell":[0,0,0.5],"size":[2,1,1]})",
            R"({"cell":[0,0,0],"size":[0,1,1]})",
            R"({"cell":[0,0,0],"size":[2,-1,1]})",
            R"({"cell":[0,0,0],"size":[2,1,99999999999]})",
            R"({"cell":[0,0,0],"size":[2,1,1],"scale":0})",
            R"({"cell":[0,0,0],"size":[2,1,1],"scale":"1"})" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({ "@zoom " + payload, "@layer 0", "C." }, "bad record");
        }, "zoom");
    }
    checkThrowsContaining([&] {
        (void)Puzzle::parseDefinition({ lines.front(), lines.front(), "@layer 0", "C." }, "duplicate");
    }, "more than one '@zoom'");
    definition.zoom->scale = std::numeric_limits<float>::quiet_NaN();
    checkThrowsContaining([&] { (void)Puzzle::serializeDefinition(definition); }, "zoom");
    checkThrowsContaining([&] { (void)Puzzle::loadFromDefinition(definition, "invalid"); }, "zoom");

    // The editors' sliders count tiles along the longer side.
    BoardZoom zoom { .cell = { 3, 3, 1 }, .width = 9, .height = 5, .depth = 2 };
    CHECK(zoom.framedTiles() == 9.0f);
    zoom.setFramedTiles(13.52f);
    CHECK(std::abs(zoom.framedTiles() - 13.5f) < 0.0001f && std::abs(zoom.framedHeight() - 7.5f) < 0.0001f);
    CHECK(zoom.nextWholeTile() == 14.0f && zoom.previousWholeTile() == 13.0f);
    // A size stays a whole one after its trip through the scale, which ends at
    // ten times the box: 90 tiles here.
    for (int tiles = 3; tiles < 90; ++tiles) {
        const auto whole = static_cast<float>(tiles);
        zoom.setFramedTiles(whole);
        CHECK(zoom.nextWholeTile() == whole + 1.0f && zoom.previousWholeTile() == whole - 1.0f);
        zoom.setFramedTiles(whole + 0.1f);
        CHECK(zoom.nextWholeTile() == whole + 1.0f && zoom.previousWholeTile() == whole);
        zoom.setFramedTiles(whole - 0.1f);
        CHECK(zoom.nextWholeTile() == whole && zoom.previousWholeTile() == whole - 1.0f);
    }
    zoom.setFramedTiles(9.04f);
    CHECK(zoom.scale == 1.0f);
    const auto range = zoom.tileRange({ .width = 40, .height = 12 });
    CHECK(range.least == 9.0f && range.most == 80.0f);
    CHECK(zoom.tileRange(zoom).least == 3.0f && zoom.tileRange(zoom).most == 40.0f);
}

void testLadderRequiresSameLayerGround()
{
    TEST("ladderRequiresSameLayerGround");
    const Puzzle puzzle = Puzzle::loadFromLayers({
        { "..." },
        { "L.C" },
    }, "valid ladder");
    CHECK(puzzle.tileAt({ 0, 0, 1 }) == TileType::Ladder);
    CHECK(puzzle.tileAt({ 1, 0, 1 }) == TileType::Ground);
}

void testFileLoadingHandlesCrLfAndMissingFiles()
{
    TEST("fileLoadingHandlesCrLfAndMissingFiles");
    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root = std::filesystem::temp_directory_path() /
        ("sokoban_puzzle_tests_" + std::to_string(unique));
    const std::filesystem::path path = root / "windows.scr";
    std::filesystem::create_directories(root);
    {
        std::ofstream file(path, std::ios::binary);
        file << "@layer 0\r\n..\r\n\r\n@layer 1\r\nC \r\n";
    }

    const Puzzle puzzle = Puzzle::loadFromFile(path);
    CHECK(puzzle.width() == 2);
    CHECK(puzzle.height() == 1);
    CHECK(puzzle.depth() == 2);
    CHECK(puzzle.playerStart() == GridPosition3({ 0, 0, 1 }));
    checkThrowsContaining([&] {
        (void)Puzzle::loadFromFile(root / "missing.scr");
    }, "Failed to open");

    std::error_code error;
    std::filesystem::remove_all(root, error);
}

void testPortalMetadata()
{
    TEST("portalMetadataRoundTripsAndValidatesCells");
    const Puzzle::Definition definition {
        .layers = { { ".....", "....." }, { "CO   ", "   O " } },
        .portals = { { .cell = { 1, 0, 1 }, .color = { 0.2f, 0.4f, 1.0f } },
                     { .cell = { 3, 1, 1 }, .color = { 0.2f, 0.4f, 1.0f } } },
    };
    const auto lines = Puzzle::serializeDefinition(definition);
    const auto parsed = Puzzle::parseDefinition(lines, "portal metadata");
    CHECK(parsed == definition);
    CHECK(
        Puzzle::loadFromDefinition(parsed, "portals").portalExit({ 1, 0, 1 }) ==
        GridPosition3({ 3, 1, 1 }));
    auto invalid = definition;
    invalid.portals[0].cell = { 0, 0, 1 };
    checkThrowsContaining(
        [&] { (void)Puzzle::loadFromDefinition(invalid, "bad cell"); },
        "Portal metadata cell");
    invalid = definition;
    invalid.portals.push_back(invalid.portals.front());
    checkThrowsContaining(
        [&] { (void)Puzzle::loadFromDefinition(invalid, "duplicate"); },
        "same cell");
    invalid = definition;
    invalid.portals[0].color.x = 2.0f;
    checkThrowsContaining(
        [&] { (void)Puzzle::loadFromDefinition(invalid, "invalid color"); },
        "zero to one");
    CHECK(tileTypeIsPlate(TileType::PortalNorth));
    CHECK(tileTypeAllowsEntity(TileType::PortalNorth));
    CHECK(!tileTypeIsMovableObject(TileType::PortalNorth));
}


void testLockPlateMetadata()
{
    TEST("lockPlateMetadata");
    const Puzzle::Definition definition {
        .layers = { { "...." }, { "CPRJ" } },
        .lockPlates = {
            { .cell = { 2, 0, 1 }, .pressurePlates = { { 1, 0, 1 } }, .startEnabled = true },
            { .cell = { 3, 0, 1 } },
        },
        .plates = { { .cell = { 2, 0, 1 }, .tile = TileType::LockPlate } },
    };
    const auto parsed = Puzzle::parseDefinition(Puzzle::serializeDefinition(definition), "lock roundtrip");
    CHECK(parsed == definition);
    const auto puzzle = Puzzle::loadFromDefinition(parsed, "lock");
    CHECK(puzzle.plateAt({ 2, 0, 1 }) == TileType::LockPlate);
    CHECK(puzzle.lockPlateForPressurePlate({ 1, 0, 1 }) == puzzle.lockPlateAt({ 2, 0, 1 }));
    CHECK(puzzle.pressurePlateLinkColor({ 1, 0, 1 }) == definition.lockPlates[0].color);
    CHECK(tileTypeFromName("Lock Plate") == TileType::LockPlate);
    auto invalid = definition;
    invalid.lockPlates.clear();
    checkThrowsContaining([&] { (void)Puzzle::loadFromDefinition(invalid, "missing"); }, "@lockplate");
    invalid = definition;
    invalid.lockPlates[0].pressurePlates = { { 0, 0, 1 } };
    checkThrowsContaining([&] { (void)Puzzle::loadFromDefinition(invalid, "bad link"); }, "Pressure, Button or Lever tiles");
    checkThrowsContaining([&] { (void)Puzzle::parseDefinition({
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
        const Puzzle::Definition definition {
            .layers = { { ".." }, { "Cg" } },
            .plates = { { .cell = { 1, 0, 1 }, .tile = rail } },
        };
        const auto text = Puzzle::serializeDefinition(definition);
        const auto parsed = Puzzle::parseDefinition(text, "gate rail round trip");
        const Puzzle puzzle = Puzzle::loadFromDefinition(parsed, "gate rail");
        CHECK(puzzle.tileAt({ 1, 0, 1 }) == TileType::MinecartGate);
        CHECK(puzzle.plateAt({ 1, 0, 1 }) == rail);
        CHECK(Puzzle::serializeDefinition(parsed) == text);
    }
    const Puzzle loop = Puzzle::loadFromDefinition({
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
        (void)Puzzle::loadFromDefinition({
            .layers = { { ".." }, { "Cg" } },
            .plates = { { .cell = { 1, 0, 1 }, .tile = TileType::PressurePlate } },
        }, "gate on wrong surface");
    }, "compatible with its surface");
}

void testGroundSplatMetadata()
{
    TEST("groundSplatMetadata");
    Puzzle::Definition definition {
        .layers = { { "..." }, { "C  " } },
        .groundSplats = {
            { "Meadow", "Grass", "Stone", "MeadowMask", { 0, 1, 0 }, "AutumnGrass", "AutumnRock" },
            { "Sand", "Sand", "Mud", "SandMask", { 1, 0, 0 } },
        },
        .groundPaint = { { { 2, 0, 0 }, "Sand" } },
    };
    const auto lines = Puzzle::serializeDefinition(definition);
    const auto parsed = Puzzle::parseDefinition(lines, "ground round trip");
    CHECK(parsed.groundSplats == definition.groundSplats);
    CHECK(parsed.groundSplats[0].texture2 == "AutumnGrass");
    CHECK(parsed.groundSplats[0].texture3 == "AutumnRock");
    CHECK(parsed.groundSplats[1].texture2.empty());
    CHECK(parsed.groundSplats[1].texture3.empty());
    CHECK(parsed.groundPaint == definition.groundPaint);
    const auto puzzle = Puzzle::loadFromDefinition(parsed, "ground runtime");
    CHECK(puzzle.groundSplats() == definition.groundSplats);
    CHECK(Puzzle::groundSplatAt(puzzle.groundSplats(), puzzle.groundPaint(), { 0, 0, 0 })->name == "Meadow");
    CHECK(Puzzle::groundSplatAt(puzzle.groundSplats(), puzzle.groundPaint(), { 2, 0, 0 })->name == "Sand");
    CHECK(Puzzle::groundSplatAt(puzzle.groundSplats(), puzzle.groundPaint(), { 2, 0, 1 })->name == "Meadow");
    checkThrowsContaining([&] { auto bad = definition; bad.groundPaint[0].splat = "Missing";
        (void)Puzzle::serializeDefinition(bad); }, "unknown splat");
    checkThrowsContaining([&] { auto bad = definition; bad.groundSplats[1].color = { 0, 1, 0 };
        (void)Puzzle::loadFromDefinition(bad, "duplicate colors"); }, "colors must be unique");
    checkThrowsContaining([&] { auto bad = definition; bad.groundSplats[1].name = "Meadow";
        (void)Puzzle::serializeDefinition(bad); }, "names must be unique");
    checkThrowsContaining([&] { auto bad = definition; bad.groundPaint.push_back(bad.groundPaint[0]);
        (void)Puzzle::serializeDefinition(bad); }, "Duplicate ground paint");
    checkThrowsContaining([&] { auto bad = definition; bad.groundPaint[0].cell.z = 1;
        (void)Puzzle::serializeDefinition(bad); }, "ground or cliff tile inside");
    checkThrowsContaining([&] {
        auto bad = definition;
        bad.layers[0][0][2] = tileTypeToChar(TileType::CrumblingFloor);
        (void)Puzzle::serializeDefinition(bad);
    }, "ground or cliff tile inside");
    checkThrowsContaining([&] { auto bad = definition; bad.groundSplats[0].color.x = -1;
        (void)Puzzle::serializeDefinition(bad); }, "finite and in");
    checkThrowsContaining([&] { auto bad = definition; bad.groundSplats[0].mask.clear();
        (void)Puzzle::serializeDefinition(bad); }, "must not be empty");
    CHECK(Puzzle::parseDefinition({ "C." }, "legacy ground").groundSplats.empty());
}

void testTileRotationMetadata()
{
    TEST("tileRotationMetadataRoundTripsAndValidatesCells");
    const Puzzle::Definition definition {
        .layers = { { "#...", "...." }, { " CR ", "    " } },
        .plates = { { .cell = { 2, 0, 1 }, .tile = TileType::PressurePlate } },
        .tileRotations = {
            { .cell = { 0, 0, 0 }, .quarterTurns = 1 },
            { .cell = { 1, 0, 0 }, .quarterTurns = 2 },
            { .cell = { 2, 0, 1 }, .quarterTurns = 3 },
        },
    };
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::any_of(lines, [](const std::string& line) {
        return line.starts_with("@tilerotation ");
    }));
    const auto parsed = Puzzle::parseDefinition(lines, "tile rotation round trip");
    CHECK(parsed == definition);
    const auto puzzle = Puzzle::loadFromDefinition(parsed, "tile rotation runtime");
    CHECK(puzzle.tileRotations() == definition.tileRotations);
    CHECK(puzzle.tileRotationQuarterTurns({ 0, 0, 0 }) == 1);
    CHECK(puzzle.tileRotationQuarterTurns({ 1, 0, 0 }) == 2);
    CHECK(puzzle.tileRotationQuarterTurns({ 2, 0, 1 }) == 3);
    CHECK(puzzle.tileRotationQuarterTurns({ 3, 0, 0 }) == 0);
    CHECK(puzzle.tileRotationQuarterTurns({ -1, 0, 0 }) == 0);
    CHECK(puzzle.plateAt({ 2, 0, 1 }) == TileType::PressurePlate);
    CHECK(Puzzle::loadFromLines(lines, "tile rotation lines").tileRotations() ==
        definition.tileRotations);
    auto unsorted = definition;
    std::ranges::reverse(unsorted.tileRotations);
    const auto reordered = Puzzle::loadFromDefinition(unsorted, "unsorted authored rotations");
    CHECK(reordered.tileRotations() == definition.tileRotations);
    CHECK(reordered.tileRotationQuarterTurns({ 0, 0, 0 }) == 1);
    CHECK(reordered.tileRotationQuarterTurns({ 1, 0, 0 }) == 2);
    CHECK(reordered.tileRotationQuarterTurns({ 2, 0, 1 }) == 3);
    CHECK(reordered.tileRotationQuarterTurns({ 0, 1, 0 }) == 0);
    CHECK(Puzzle::parseDefinition({
        "@tilerotation {\"cell\":[2,0,1],\"quarterTurns\":3}",
        "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":2}",
        "@tilerotation {\"cell\":[0,0,0],\"quarterTurns\":1}",
        "@plate {\"cell\":[2,0,1],\"tile\":\"Pressure\"}",
        "@layer 0", "#...", "....", "@layer 1", " CR ", "    ",
    }, "unsorted rotation records").tileRotations == definition.tileRotations);

    // Adding rotation to a one-layer legacy document must retain it on save.
    auto legacy = Puzzle::parseDefinition({ "C.#" }, "legacy tiles");
    CHECK(legacy.tileRotations.empty());
    CHECK(Puzzle::serializeDefinition(legacy) == std::vector<std::string>({ "C.#" }));
    legacy.tileRotations.push_back({ .cell = { 2, 0, 0 }, .quarterTurns = 1 });
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(legacy),
        "rotated legacy tiles") == legacy);

    // Also of tiles that have a symbol in the file that is not their own.
    Puzzle::Definition pieces { .layers = { { "...." }, { "C   " } }, .pistons = { { .cell = { 1, 0, 1 } } } };
    pieces.layers[1][0][1] = tileTypeToChar(TileType::PistonEast);
    pieces.layers[1][0][2] = tileTypeToChar(TileType::PowerupForcePush);
    pieces.tileRotations = { { { 1, 0, 1 }, 1 }, { { 2, 0, 1 }, 2 } };
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(pieces), "rotated pieces") == pieces);

    auto bad = definition;
    bad.tileRotations.push_back(bad.tileRotations.front());
    checkThrowsContaining([&] { (void)Puzzle::serializeDefinition(bad); }, "more than one Tile rotation");
    checkThrowsContaining([&] { (void)Puzzle::loadFromDefinition(bad, "duplicate rotation"); }, "more than one Tile rotation");
    for (const GridPosition3 cell : { GridPosition3 { -1, 0, 0 },
             GridPosition3 { 4, 0, 0 }, GridPosition3 { 0, 2, 0 },
             GridPosition3 { 0, 0, 2 }, GridPosition3 { 0, 0, 1 } }) {
        bad = definition;
        bad.tileRotations[0].cell = cell;
        checkThrowsContaining([&] { (void)Puzzle::serializeDefinition(bad); }, "Tile rotation");
        checkThrowsContaining([&] { (void)Puzzle::loadFromDefinition(bad, "invalid rotation cell"); }, "Tile rotation");
    }
    for (const uint8_t turns : { uint8_t { 0 }, uint8_t { 4 }, uint8_t { 255 } }) {
        bad = definition;
        bad.tileRotations[0].quarterTurns = turns;
        checkThrowsContaining([&] { (void)Puzzle::serializeDefinition(bad); }, "quarterTurns");
        checkThrowsContaining([&] { (void)Puzzle::loadFromDefinition(bad, "invalid rotation"); }, "quarterTurns");
    }
    for (const std::string value : { "-1", "0", "4", "256", "4294967296",
             "18446744073709551615", "1.5", "true", "null", "\"east\"" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({
                "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":" + value + "}",
                "@layer 0", "C#",
            }, "invalid rotation turns");
        }, "quarterTurns");
    }
    for (const std::string coordinate : { "4294967297", "-4294967296", "-9223372036854775808" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({
                "@tilerotation {\"cell\":[" + coordinate + ",0,0],\"quarterTurns\":1}",
                "@layer 0", "C#",
            }, "overflow rotation cell");
        }, "out of range");
    }
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({
            "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":1}",
            "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":2}",
            "@layer 0", "C#",
        }, "duplicate parsed rotation");
    }, "more than one Tile rotation");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ "@layer 0", "C#",
            "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":1}",
        }, "late rotation");
    }, "before '@layer 0'");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({
            "@tilerotation {\"cell\":[1,0,0],\"quarterTurns\":1}", "C#",
        }, "unlayered rotation");
    }, "explicit '@layer 0'");
}

void testCliffWallStylesAreSolidAndSaveSplatAssignments()
{
    TEST("cliffWallStylesAreSolidAndSaveSplatAssignments");
    const Puzzle::Definition definition {
        .layers = { { "..." }, { "Cux" }, { "   " } },
        .groundSplats = {
            { "Meadow", "Grass", "Stone", "MeadowMask", { 0, 1, 0 } },
            { "Sand", "Sand", "Mud", "SandMask", { 1, 0, 0 } },
        },
        .groundPaint = { { { 1, 0, 1 }, "Sand" }, { { 2, 0, 1 }, "Sand" } },
    };
    const auto serialized = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(serialized, "cliff styles") == definition);
    const Puzzle puzzle = Puzzle::loadFromLines(serialized, "cliff styles");
    const std::array cliffs { TileType::CliffWall, TileType::CliffWall02 };
    CHECK(cliffs.size() == cliffWallVariantCount);
    for (std::size_t index = 0; index < cliffs.size(); ++index) {
        const int x = static_cast<int>(index + 1);
        const TileType tile = cliffs[index];
        CHECK(puzzle.tileAt({ x, 0, 1 }) == tile);
        CHECK(tileTypeFromName(tileTypeName(tile)) == tile);
        CHECK(charToTileType(tileTypeToChar(tile)) == tile);
        CHECK(cliffWallVariantFor(tile) == index);
        CHECK(tileTypeIsCliffWall(tile) && tileTypeIsWall(tile));
        CHECK(!tileTypeIsGround(tile));
        CHECK(tileTypeHasSplatTop(tile));
        CHECK(tileTypeIsSolidBlock(tile) && tileTypeSupportsEntity(tile));
        CHECK(!tileTypeAllowsEntity(tile));
        CHECK(!puzzle.isWalkable({ x, 0, 1 }));
        CHECK(puzzle.isWalkable({ x, 0, 2 }));
        CHECK(puzzle.supportingTileAt({ x, 0, 2 }) == tile);
        CHECK(Puzzle::groundSplatAt(puzzle.groundSplats(), puzzle.groundPaint(), { x, 0, 1 })->name == "Sand");
    }
    CHECK(tileTypeHasSplatTop(TileType::GroundRock10));
    CHECK(!tileTypeHasSplatTop(TileType::WallStone02));
    checkThrowsContaining([&] {
        auto stone = definition;
        stone.layers[1][0][1] = '#';
        (void)Puzzle::serializeDefinition(stone);
    }, "ground or cliff tile inside");
}

} // namespace

void testBoardWeatherRecord()
{
    TEST("boardWeatherRecord");
    Puzzle::Definition definition { .layers = { { "C." } } };
    CHECK(!Puzzle::loadFromDefinition(definition, "clear").weather());
    CHECK(Puzzle::serializeDefinition(definition).front().find("weather") == std::string::npos);
    for (const auto& kind : weatherKinds) {
        definition.weather = BoardWeather::standard(kind.kind);
        const auto lines = Puzzle::serializeDefinition(definition);
        CHECK(lines.front().starts_with("@weather "));
        CHECK(Puzzle::parseDefinition(lines, std::string { kind.name }) == definition);
        CHECK(Puzzle::loadFromLines(lines, "weather").weather() == definition.weather);
    }
    // What a record leaves out is the kind's own.
    const auto brief = Puzzle::parseDefinition(
        { R"(@weather {"kind":"snow","wind":0.75})", "@layer 0", "C." }, "brief");
    auto snow = BoardWeather::standard(WeatherKind::Snow);
    snow.wind = 0.75f;
    CHECK(brief.weather == snow);
    for (const std::string payload : { R"({"kind":"frogs"})", R"({"intensity":0.5})",
             R"({"kind":"rain","intensity":0})", R"({"kind":"rain","wind":1.5})",
             R"({"kind":"rain","direction":-20})", R"({"kind":"rain","clear":"yes"})" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({ "@weather " + payload, "@layer 0", "C." }, "bad record");
        }, "weather");
    }
}

int main()
{
    testEnemyGateMetadataRoundTripAndValidation();
    testClericStartsAndWardrobesRoundTrip();
    testRangerStartsAndWardrobesRoundTrip();
    testEngineerStartsAndWardrobesRoundTrip();
    testPowerupsRoundTripAndRemainWalkable();
    TEST("lecternMetadata");
    const Puzzle::Definition lecternDefinition {
        .layers = { { "..." }, { "CT " } },
        .lecterns = { { .cell = { 1, 0, 1 }, .text = "Use \"arrows\".\n\nPush the rock.\\" } },
    };
    const auto lecternLines = Puzzle::serializeDefinition(lecternDefinition);
    CHECK(Puzzle::parseDefinition(lecternLines, "lectern").lecterns == lecternDefinition.lecterns);
    const Puzzle lecternPuzzle = Puzzle::loadFromLines(lecternLines, "lectern");
    CHECK(lecternPuzzle.lecternAt({ 1, 0, 1 }) != nullptr);
    CHECK(lecternPuzzle.lecternAt({ 1, 0, 1 })->text == lecternDefinition.lecterns[0].text);
    CHECK(!lecternPuzzle.isWalkable({ 1, 0, 1 }));
    CHECK(!lecternPuzzle.lecternAt({ 0, 0, 1 }));
    checkThrowsContaining([&] {
        auto bad = lecternDefinition;
        bad.lecterns.push_back(bad.lecterns[0]);
        (void)Puzzle::loadFromDefinition(bad, "duplicate");
    }, "more than one Lectern");
    checkThrowsContaining([&] {
        auto bad = lecternDefinition;
        bad.lecterns[0].cell = { 0, 0, 1 };
        (void)Puzzle::loadFromDefinition(bad, "wrong tile");
    }, "must reference");
    checkThrowsContaining([] {
        (void)Puzzle::parseDefinition({ "@lectern {\"cell\":[1,0,1],\"text\":3}", "@layer 0", "CT" }, "bad text");
    }, "Invalid lectern");
    CHECK(Puzzle::loadFromLayers({ { ".." }, { "CT" } }, "blank book").lecternAt({ 1, 0, 1 })->text.empty());
    CHECK(lecternPuzzle.tileAt({ 1, 0, 1 }) == TileType::LecternSouth);
    CHECK(Puzzle::loadFromLines({
        "@lectern {\"cell\":[1,0,1],\"text\":\"Legacy book\"}",
        "@layer 0", "..", "@layer 1", "CT",
    }, "legacy book").tileAt({ 1, 0, 1 }) == TileType::LecternSouth);
    constexpr std::array lecternTiles { TileType::LecternNorth, TileType::LecternEast,
        TileType::LecternSouth, TileType::LecternWest };
    for (std::size_t direction = 0; direction < lecternTiles.size(); ++direction) {
        auto rotated = lecternDefinition;
        rotated.layers[1][0][1] = tileTypeToChar(lecternTiles[direction]);
        const auto lines = Puzzle::serializeDefinition(rotated);
        CHECK(Puzzle::parseDefinition(lines, "rotated book").lecterns == rotated.lecterns);
        const auto puzzle = Puzzle::loadFromLines(lines, "rotated book");
        CHECK(puzzle.tileAt({ 1, 0, 1 }) == lecternTiles[direction]);
        CHECK(puzzle.lecternAt({ 1, 0, 1 })->text == rotated.lecterns[0].text);
        CHECK(!puzzle.isWalkable({ 1, 0, 1 }));
        CHECK(Puzzle::loadFromLines({
            "@lectern {\"cell\":[1,0,1],\"text\":\"Book\",\"direction\":" + std::to_string(direction) + "}",
            "@layer 0", "..", "@layer 1", "CT",
        }, "metadata direction").tileAt({ 1, 0, 1 }) == lecternTiles[direction]);
    }
    for (const std::string value : { "-1", "4", "256", "4294967296", "18446744073709551615",
             "1.5", "true", "null", "\"north\"" }) {
        checkThrowsContaining([&] {
            (void)Puzzle::parseDefinition({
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
    testCrumblingFloorRoundTripAndValidation();
    testPistonMetadataRejectsInvalidDirectionsCellsAndSources();
    testFenceEdgesRoundTripIndependentlyOfOccupants();
    testButtonPlacementsRoundTripAndKeepPlateSemantics();
    testLeverPlacementsRoundTripAndKeepPlateSemantics();
    testSerializationRoundTrip();
    testRobotHeadingsRoundTripAsMovableUnits();
    testRoundRocksRoundTripAsLinkedMovableUnits();
    testCrystalAuthoringPreservesLegacySymbols();
    testGemsAndReceiversRoundTripWithoutChangingLegacySymbols();
    testPlainMirrorsAreMirrorRecordsOverTheMirrorSymbols();
    testVerticalMirrorsAndGratesRoundTrip();
    testCameraMetadataRoundTripAndValidation();
    testBoardLightingRecord();
    testBoardWaterRecord();
    testBoardWeatherRecord();
    testBoardZoomRecord();
    testLevelTypeRecord();
    testBackgroundIslandsRecord();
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
    testLegacyElevatorMigration();
    testEditorLinkColorsRoundTripAndDoNotAffectGameplay();
    testLinkGroupNamesRoundTripWithoutChangingGameplay();
    testLinkGroupNameValidation();
    testGateStartOpenRoundTrips();
    testObjectLinksRoundTripAndValidateMovableCells();
    testOrganicPropertyIdentifiesCharactersCrystalsAndTurrets();
    testPlatePropertyAndCoveredPlateRecords();
    testParserRejectsMalformedStructure();
    testPuzzleValidationErrors();
    testMinecartMetadataRoutesAndValidation();
    testMinecartGatePreservesRailsAndRoutes();
    testRaggedLayersNormalizeToAir();
    testDecorativeBlocksBecomeGround();
    testLadderRequiresSameLayerGround();
    testFileLoadingHandlesCrLfAndMissingFiles();

    if (failures == 0) {
        std::cout << "PuzzleTests: " << checks << " checks passed\n";
        return 0;
    }

    std::cerr << "PuzzleTests: " << failures << " of " << checks << " checks failed\n";
    return 1;
}
