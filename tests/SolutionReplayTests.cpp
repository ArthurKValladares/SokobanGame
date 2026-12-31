// Recorded solutions: file format, recording, readable replay failures, and a
// replay of every recorded solution against the current rules and puzzles.

#include "ScopedTestDirectory.hpp"
#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/BoardSketch.hpp"
#include "engine/GameplayConfig.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/GameplayRoute.hpp"
#include "engine/Puzzle.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/Solution.hpp"
#include "engine/SolutionCoverage.hpp"
#include "engine/SolutionPlayback.hpp"
#include "engine/SolutionStore.hpp"
#include "engine/TileTypes.hpp"
#include "engine/Time.hpp"
#include "engine/UserSettingsConfig.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifndef SOKOBAN_TEST_SOURCE_DIR
#error "SOKOBAN_TEST_SOURCE_DIR must name the repository root"
#endif

namespace {

using namespace sokoban;

std::vector<solution::TimedFrame> timedMoves(
    std::span<const PlayerInput> inputs, float elapsed = config::stepDurationSeconds)
{
    std::vector<solution::TimedFrame> frames;
    frames.reserve(inputs.size());
    for (const PlayerInput input : inputs) {
        solution::TimedFrame frame { .elapsedSeconds = elapsed };
        switch (input) {
        case PlayerInput::Up: frame.input.up.pressed = true; break;
        case PlayerInput::Down: frame.input.down.pressed = true; break;
        case PlayerInput::Left: frame.input.left.pressed = true; break;
        case PlayerInput::Right: frame.input.right.pressed = true; break;
        case PlayerInput::CycleHero: frame.input.cycleHeroPressed = true; break;
        case PlayerInput::Interact: frame.input.interactPressed = true; break;
        case PlayerInput::HandleGem: frame.input.handleGemPressed = true; break;
        case PlayerInput::Undo: frame.input.undoPressed = true; break;
        }
        frames.push_back(frame);
    }
    return frames;
}

const Puzzle::Definition walkAndPushDefinition {
    .layers = {
        { "......", "......", "......" },
        { "C    E", "  R   ", "      " },
    },
};

const Puzzle::Definition coverageWalkDefinition {
    .layers = { { "..." }, { "C E" } },
};

const Puzzle::Definition circlingPadDefinition {
    .layers = {
        { "......", "\",....", "'`...." },
        { "Q E   ", "$     ", "      " },
    },
};

void testEngineerGemActionsAndInventorySurviveSolutionReplay()
{
    TEST("engineerGemActionsAndInventorySurviveSolutionReplay");
    const auto definition = Puzzle::parseDefinition({
        "@character engineer",
        "@gem {\"cell\":[1,0,1]}", "@gem {\"cell\":[2,0,1]}",
        "@layer 0", ".......", "@layer 1", "CRR   E",
    }, "engineer solution");
    const auto puzzleBoard = Puzzle::loadFromDefinition(definition, "engineer solution");
    const std::array inputs {
        PlayerInput::Right, PlayerInput::HandleGem, PlayerInput::Right, PlayerInput::HandleGem,
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
    };
    const auto recording = solution::recordTimed(puzzleBoard, definition, timedMoves(inputs, 0.5f), "engineer solution");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    const auto parsed = solution::parse(solution::serialize(recording.solution));
    CHECK(parsed == recording.solution);
    CHECK(parsed.run.frames[1].input.handleGemPressed);
    CHECK(solution::replay(puzzleBoard, parsed).passed);
    const auto& holding = parsed.run.finalState;
    if (holding.players.at(0).carriedGems.size() != 2) {
        CHECK_MESSAGE(false, "the Engineer carries both collected gems to the exit");
        return;
    }
    auto reordered = holding;
    std::ranges::reverse(reordered.players[0].carriedGems);
    CHECK(solution::stateDigest(holding, parsed.run.activeHeroController, false) !=
        solution::stateDigest(reordered, parsed.run.activeHeroController, false));
    for (const auto& inventory : { std::vector<EntityId> { 0 },
             std::vector<EntityId> { holding.players[0].carriedGems[0], holding.players[0].carriedGems[0] } }) {
        auto malformed = parsed;
        malformed.run.finalState.players[0].carriedGems = inventory;
        checkThrows([&] { (void)solution::parse(solution::serialize(malformed)); },
            "invalid carried gem identities are rejected by the solution codec");
    }
}

void testForcePushConsumptionAndGrantSurviveSolutionReplay()
{
    TEST("forcePushConsumptionAndGrantSurviveSolutionReplay");
    Puzzle::Definition definition {
        .layers = { { "......", "......" }, { "C R#  ", "     E" } },
        .character = CharacterType::Engineer,
    };
    definition.layers[1][0][1] = tileTypeToChar(TileType::PowerupForcePush);
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition(definition, "force push solution");
    const std::vector<PlayerInput> inputs {
        PlayerInput::Right, PlayerInput::Interact, PlayerInput::Down,
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
    };
    const auto recording = solution::recordTimed(puzzleBoard, definition, timedMoves(inputs, 0.5f), "force push solution");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    CHECK(recording.solution.run.finalState.collectedPowerups ==
        std::vector<GridPosition3>({ { 1, 0, 1 } }));
    CHECK(recording.solution.run.finalState.players[0].abilities(puzzleBoard.character()).has(CharacterAbility::ForcePush));
    CHECK(recording.solution.run.finalState.movables[0].cell == GridPosition3({ 4, 0, 1 }));
    const auto text = solution::serialize(recording.solution);
    CHECK(text.find("collectedPowerups") != std::string::npos);
    const auto parsed = solution::parse(text);
    CHECK(parsed == recording.solution);
    CHECK(solution::replay(puzzleBoard, parsed).passed);
    for (const auto& cells : std::vector<std::vector<GridPosition3>> {
             { { 1, 0, 1 }, { 1, 0, 1 } }, { { 3, 0, 1 }, { 1, 0, 1 } },
             { { -1, 0, 1 } } }) {
        auto invalid = recording.solution;
        invalid.run.finalState.collectedPowerups = cells;
        checkThrows([&] { (void)solution::parse(solution::serialize(invalid)); },
            "solution state rejects duplicate, unordered or negative consumed powerup cells");
    }
    auto changed = recording.solution;
    changed.run.finalState.collectedPowerups = { { 2, 0, 1 } };
    CHECK(!solution::replay(puzzleBoard, changed).passed);

    auto direct = definition;
    direct.layers[1][0][1] = ' ';
    CHECK(solution::puzzleDigest(direct) != solution::puzzleDigest(definition));
    auto covered = direct;
    covered.plates.push_back({ .cell = { 0, 0, 1 }, .tile = TileType::PowerupForcePush });
    CHECK(solution::puzzleDigest(covered) != solution::puzzleDigest(direct));
    CHECK(solution::puzzleDigest(Puzzle::parseDefinition(Puzzle::serializeDefinition(covered), "covered powerup digest")) ==
        solution::puzzleDigest(covered));
}

void testCrumblingFloorExampleReplay()
{
    TEST("crumblingFloorExampleReplay");
    const auto definition = Puzzle::loadDefinitionFromFile(
        std::filesystem::path(SOKOBAN_TEST_SOURCE_DIR) / "docs/examples/crumbling_floor.scr");
    const auto board = Puzzle::loadFromDefinition(definition, "Crumbling floor example");
    const std::vector<PlayerInput> inputs(5, PlayerInput::Right);
    const auto recording = solution::recordTimed(
        board, definition, timedMoves(inputs, 0.5f), "Crumbling floor");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    const auto parsed = solution::parse(solution::serialize(recording.solution));
    CHECK(parsed == recording.solution);
    CHECK(parsed.run.finalState.crumbledFloors ==
        std::vector<GridPosition3>({ { 2, 1, 0 }, { 3, 1, 0 }, { 4, 1, 0 } }));
    CHECK(solution::replay(board, parsed).passed);
    auto changed = parsed;
    changed.run.finalState.crumbledFloors.clear();
    CHECK(!solution::replay(board, changed).passed);
    changed.run.finalState.crumbledFloors = { { 2, 1, 0 }, { 2, 1, 0 } };
    checkThrows([&] { (void)solution::parse(solution::serialize(changed)); },
        "solution state rejects duplicate broken floors");
}

void testVerticalMirrorExampleReplay()
{
    TEST("verticalMirrorExampleReplay");
    const auto definition = Puzzle::loadDefinitionFromFile(
        std::filesystem::path(SOKOBAN_TEST_SOURCE_DIR) / "docs/examples/vertical_mirrors.scr");
    const auto board = Puzzle::loadFromDefinition(definition, "Vertical mirror example");
    const std::vector<PlayerInput> inputs {
        PlayerInput::Right, PlayerInput::Interact, PlayerInput::Right, PlayerInput::Right };
    const auto recording = solution::recordTimed(
        board, definition, timedMoves(inputs, 1.0f), "Vertical mirrors");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    CHECK(solution::replay(board, solution::parse(solution::serialize(recording.solution))).passed);
}

void testRotatorExampleReplaysBothPowerups()
{
    TEST("rotatorExampleReplaysBothPowerups");
    const auto definition = Puzzle::loadDefinitionFromFile(
        std::filesystem::path(SOKOBAN_TEST_SOURCE_DIR) / "docs/examples/rotator.scr");
    const auto board = Puzzle::loadFromDefinition(definition, "Rotator example");
    const std::vector<PlayerInput> inputs {
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
        PlayerInput::Down, PlayerInput::Right, PlayerInput::Interact,
        PlayerInput::Right, PlayerInput::Down, PlayerInput::Down,
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
    };
    const auto recording = solution::recordTimed(board, definition, timedMoves(inputs, 0.5f), "Rotator");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    const auto parsed = solution::parse(solution::serialize(recording.solution));
    CHECK(parsed == recording.solution);
    const auto& final = parsed.run.finalState;
    CHECK(final.collectedPowerups.size() == 2);
    CHECK(final.players[0].abilities(board.character()).has(CharacterAbility::Rotator));
    CHECK(final.players[0].abilities(board.character()).has(CharacterAbility::ForcePush));
    CHECK(solution::replay(board, parsed).passed);
}

void testStateDigestTracksMechanicalStateAndController()
{
    TEST("stateDigestTracksMechanicalStateAndController");
    const auto puzzleBoard = Puzzle::loadFromDefinition(walkAndPushDefinition, "state digest");
    const auto state = rules::initialState(puzzleBoard);
    const auto controller = rules::playerControllerId(state, 0);
    const auto digest = solution::stateDigest(state, controller, false);
    CHECK(solution::stateDigest(GameState(state), controller, false) == digest);
    CHECK(solution::stateDigest(state, invalidEntityId, false) != digest);
    CHECK(solution::stateDigest(state, controller, true) != digest);
    const auto changed = [&](auto mutate) {
        auto other = state;
        mutate(other);
        CHECK(solution::stateDigest(other, controller, false) != digest);
    };
    changed([](auto& other) { ++other.players[0].cell.x; });
    changed([](auto& other) { ++other.players[0].abilityGrants.pushPower; });
    changed([](auto& other) { other.players[0].sliding = MoveDirection::Left; });
    changed([](auto& other) {
        other.players[0].facing = other.players[0].facing == MoveDirection::Left
            ? MoveDirection::Right : MoveDirection::Left;
    });
    changed([](auto& other) { other.movables[0].dead = true; });
    changed([](auto& other) {
        other.movables[0].crystalOrigin = GameState::CrystalOrigin {
            .character = CharacterType::Ranger,
            .controller = 17,
        };
    });
    changed([](auto& other) { other.enemies.push_back({ .id = 17, .cell = { 1, 1, 1 } }); });
    changed([](auto& other) { other.elevators.push_back({ .cell = { 1, 1, 1 }, .phase = 1 }); });
    changed([](auto& other) { other.minecarts.push_back({ .cell = { 1, 1, 1 }, .phase = 1 }); });
    changed([](auto& other) {
        other.wardrobes.push_back({ .cell = { 1, 1, 1 }, .character = CharacterType::Ranger });
    });
    changed([](auto& other) { other.activeButtons.push_back({ 1, 1, 1 }); });
    changed([](auto& other) { other.activeLevers.push_back({ 1, 1, 1 }); });
    changed([](auto& other) { other.unlockedGates.push_back({ 1, 1, 1 }); });
    changed([](auto& other) { other.collectedPowerups.push_back({ 1, 1, 1 }); });
    changed([](auto& other) { other.crumbledFloors.push_back({ 1, 1, 0 }); });

    solution::Solution recording {
        .puzzleDigest = solution::puzzleDigest(walkAndPushDefinition),
        .recordedFor = "state digest",
        .run = { .frames = timedMoves(std::array { PlayerInput::Right }), .inputCount = 1,
            .finalState = state, .activeHeroController = controller },
    };
    const auto parsed = solution::parse(solution::serialize(recording));
    CHECK(solution::stateDigest(parsed.run.finalState,
        parsed.run.activeHeroController, parsed.run.automaticMotionPaused) == digest);
}

void testDruidTransformationSurvivesSolutionReplay()
{
    TEST("druidTransformationSurvivesSolutionReplay");
    const auto puzzle = Puzzle::parseDefinition({
        "@ranger {\"cell\":[0,0,1]}",
        "@druid {\"cell\":[1,0,1]}",
        "@layer 0", ".....",
        "@layer 1", "CC E ",
    }, "druid solution");
    const auto playablePuzzle = Puzzle::loadFromDefinition(puzzle, "druid solution");
    const std::array inputs {
        PlayerInput::CycleHero, PlayerInput::Left, PlayerInput::Left, PlayerInput::Undo,
        PlayerInput::Undo, PlayerInput::Left, PlayerInput::Right, PlayerInput::Right,
    };
    const auto frames = timedMoves(inputs, 0.5f);
    GameplaySession session;
    session.reset(playablePuzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto advance = [&](const solution::TimedFrame& frame) {
        (void)GameplayLoop::update(playablePuzzle, session, presentation, frame.input, frame.elapsedSeconds, true);
    };
    const auto original = session.state();
    advance(frames[0]);
    advance(frames[1]);
    const auto petrified = session.state();
    advance(frames[2]);
    CHECK(session.state().movables.empty());
    CHECK(session.state().players.back() == original.players.front());
    advance(frames[3]);
    CHECK(session.state() == petrified);
    advance(frames[4]);
    CHECK(session.state() == original);

    const auto recording = solution::recordTimed(playablePuzzle, puzzle, frames, "druid solution");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (recording.solved) {
        const auto parsed = solution::parse(solution::serialize(recording.solution));
        CHECK(parsed.run.finalState.movables.size() == 1);
        CHECK(parsed.run.finalState.movables.at(0).type == TileType::SkippingCrystal);
        const auto& origin = parsed.run.finalState.movables.at(0).crystalOrigin;
        CHECK(origin && origin->character == CharacterType::Ranger);
        CHECK(solution::replay(playablePuzzle, parsed).passed);
    }
}

void testRecordSerializeParse()
{
    TEST("timed solution control frames and final state round trip");
    const auto puzzleBoard = Puzzle::loadFromDefinition(walkAndPushDefinition, "solution test");
    const std::array inputs {
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Down, PlayerInput::Up,
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
    };
    auto frames = timedMoves(inputs);
    const auto recording = solution::recordTimed(puzzleBoard, walkAndPushDefinition, frames, "test puzzle", nullptr, false);
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    const auto parsed = solution::parse(solution::serialize(recording.solution));
    CHECK(parsed == recording.solution);
    CHECK(parsed.run.frames == frames);
    CHECK(parsed.run.inputCount == inputs.size());
    CHECK(parsed.run.finalState.movables.at(0).cell == GridPosition3({ 2, 2, 1 }));
    CHECK(solution::replay(puzzleBoard, parsed).passed);

    frames.pop_back();
    CHECK(!solution::recordTimed(puzzleBoard, walkAndPushDefinition, frames, "incomplete").solved);
    const auto text = solution::serialize(parsed);
    const auto mode = text.find("mode campaign\n");
    auto missingMode = text;
    missingMode.erase(mode, std::string_view("mode campaign\n").size());
    checkThrows([&] { (void)solution::parse(missingMode); }, "a timed recording requires a playback mode");
    auto duplicateMode = text;
    duplicateMode.insert(mode, "mode draft\n");
    checkThrows([&] { (void)solution::parse(duplicateMode); }, "playback mode must be unique");
    for (const auto version : { 2, 3, 4, 5 }) {
        auto obsolete = text;
        obsolete.replace(obsolete.find("format 6"), 8, "format " + std::to_string(version));
        checkThrows([&] { (void)solution::parse(obsolete); }, "obsolete recordings require migration");
    }
}

void testCanonicalCharacterNamesInRecordings()
{
    TEST("canonical hero names survive in players, wardrobes and crystal origins");
    Puzzle::Definition definition { .layers = { { "..." }, { "C E" } } };
    const std::string gameplayFields = "@layer 0\n...\n@layer 1\nC E\n@water none";
    CHECK(solution::digestText(solution::puzzleDigest(definition)) ==
        gameplayRouteTextFingerprint(gameplayFields + "default"));
    definition.character = CharacterType::Thief;
    CHECK(solution::digestText(solution::puzzleDigest(definition)) ==
        gameplayRouteTextFingerprint(gameplayFields + "thief"));
    definition.character = CharacterType::Druid;
    CHECK(solution::digestText(solution::puzzleDigest(definition)) ==
        gameplayRouteTextFingerprint(gameplayFields + "druid"));

    GameState state;
    state.players = { { .id = 1, .character = CharacterType::Thief },
                      { .id = 2, .character = CharacterType::Druid }, { .id = 5 } };
    state.wardrobes = { { .character = CharacterType::Druid }, { .character = CharacterType::Thief } };
    state.movables = {
        { .id = 3, .type = TileType::Crystal,
          .crystalOrigin = GameState::CrystalOrigin { .character = CharacterType::Druid } },
        { .id = 4, .type = TileType::Crystal, .crystalOrigin = GameState::CrystalOrigin {} },
    };
    const solution::Solution recording { .run = { .frames = timedMoves(std::array { PlayerInput::Right }),
        .inputCount = 1, .finalState = state } };
    const auto text = solution::serialize(recording);
    const auto encoded = nlohmann::json::parse(text.substr(text.find("\nstate ") + 7));
    CHECK(encoded["players"][0]["character"] == "thief");
    CHECK(encoded["players"][1]["character"] == "druid");
    CHECK(encoded["players"][2]["character"].is_null());
    CHECK(encoded["wardrobes"][0]["character"] == "druid");
    CHECK(encoded["wardrobes"][1]["character"] == "thief");
    CHECK(encoded["movables"][0]["crystalOrigin"]["character"] == "druid");
    CHECK(encoded["movables"][1]["crystalOrigin"]["character"].is_null());
    CHECK(solution::parse(text) == recording);
    CHECK(solution::digestText(solution::stateDigest(state, recording.run.activeHeroController, false)) ==
        gameplayRouteTextFingerprint(encoded.dump()));
    auto obsolete = encoded;
    obsolete["movables"][0]["crystalOrigin"]["character"] = "crystal-druid";
    const auto statePrefix = text.substr(0, text.find("\nstate ") + 7);
    checkThrows([&] { (void)solution::parse(statePrefix + obsolete.dump()); },
        "the current recording rejects an obsolete name inside a crystal origin");
}

void testWardrobeStateSurvivesSolutionRoundTrip()
{
    TEST("wardrobeStateSurvivesSolutionRoundTrip");
    const Puzzle::Definition definition {
        .layers = {
            { "..." },
            { "C9E" },
        },
        .character = CharacterType::Lorekeeper,
    };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition(definition, "wardrobe solution");
    const std::vector<PlayerInput> inputs { PlayerInput::Right, PlayerInput::Right };
    const auto recording = solution::recordTimed(puzzleBoard, definition, timedMoves(inputs), "wardrobe solution");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    CHECK(recording.solution.run.finalState.players[0].character ==
        CharacterType::Rogue);
    CHECK(recording.solution.run.finalState.wardrobes[0].character ==
        CharacterType::Lorekeeper);

    const std::string text = solution::serialize(recording.solution);
    CHECK(text.find("\"wardrobes\"") != std::string::npos);
    const solution::Solution parsed = solution::parse(text);
    CHECK(parsed == recording.solution);
    CHECK(solution::replay(puzzleBoard, parsed).passed);

    auto turned = definition;
    turned.tileRotations = { { { 1, 0, 1 }, 2 }, { { 2, 0, 0 }, 1 } };
    CHECK(solution::puzzleDigest(turned) == solution::puzzleDigest(definition));
    turned.tileRotations[0].quarterTurns = 1;
    CHECK(solution::puzzleDigest(turned) != solution::puzzleDigest(definition));
}

void testLeverStateSurvivesSolutionRoundTrip()
{
    TEST("leverStateSurvivesSolutionRoundTrip");
    const Puzzle::Definition definition {
        .layers = { { "...." }, { "Q GE" } },
        .gates = { { .cell = { 2, 0, 1 }, .pressurePlates = { { 0, 0, 1 } } } },
        .plates = { { { 0, 0, 1 }, TileType::LeverWest } },
    };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition(definition, "lever solution");
    const std::vector<PlayerInput> inputs { PlayerInput::Interact, PlayerInput::Interact,
        PlayerInput::Interact, PlayerInput::Right, PlayerInput::Right, PlayerInput::Right };
    const auto recording = solution::recordTimed(puzzleBoard, definition, timedMoves(inputs, 0.5f), "lever solution");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    CHECK(recording.solution.run.finalState.activeLevers.size() == 1);
    const std::string text = solution::serialize(recording.solution);
    CHECK(text.find("\"activeLevers\"") != std::string::npos);
    const auto parsed = solution::parse(text);
    CHECK(parsed == recording.solution);
    CHECK(solution::replay(puzzleBoard, parsed).passed);
}

void testRedGateUnlockStateSurvivesSolutionRoundTrip()
{
    TEST("redGateUnlockStateSurvivesSolutionRoundTrip");
    Puzzle::Definition definition {
        .layers = { { ".....", "....." }, { "     ", "QGE  " } },
        .gates = { { .cell = { 1, 1, 1 }, .color = { 1, 0, 0 } } },
    };
    definition.layers[1][0][0] = tileTypeToChar(TileType::BeamEmitterRedSouth);
    const auto puzzleBoard = loadWithBeamPower(definition, "red gate solution");
    const std::vector<PlayerInput> inputs { PlayerInput::Right, PlayerInput::Right, PlayerInput::Right };
    const auto recording = solution::recordTimed(puzzleBoard, definition, timedMoves(inputs, 0.5f), "red gate solution");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    CHECK(recording.solution.run.finalState.unlockedGates == std::vector<GridPosition3>({ { 1, 1, 1 } }));
    const auto text = solution::serialize(recording.solution);
    CHECK(text.find("\"unlockedGates\"") != std::string::npos);
    const auto parsed = solution::parse(text);
    CHECK(parsed == recording.solution);
    CHECK(solution::replay(puzzleBoard, parsed).passed);
}

void testDigestTracksGameplayContentOnly()
{
    TEST("digestTracksGameplayContentOnly");
    Puzzle::Definition decorated = walkAndPushDefinition;
    decorated.decorations.push_back({ .model = "tree" });
    CHECK(solution::puzzleDigest(decorated) ==
        solution::puzzleDigest(walkAndPushDefinition));
    Puzzle::Definition padded = walkAndPushDefinition;
    padded.layers[1][2] += "   ";
    CHECK(solution::puzzleDigest(padded) ==
        solution::puzzleDigest(walkAndPushDefinition));
    Puzzle::Definition moved = walkAndPushDefinition;
    moved.layers[1][1] = "   R  ";
    CHECK(solution::puzzleDigest(moved) !=
        solution::puzzleDigest(walkAndPushDefinition));
    Puzzle::Definition linked = walkAndPushDefinition;
    linked.objectLinks.push_back({
        .cell = { 2, 1, 1 },
        .color = { 0.2f, 0.4f, 1.0f },
    });
    CHECK(solution::puzzleDigest(linked) !=
        solution::puzzleDigest(walkAndPushDefinition));
    auto portal = walkAndPushDefinition;
    portal.portals.push_back(
        { .cell = { 2, 1, 1 }, .color = { 0.2f, 0.4f, 1 } });
    const auto portalDigest = solution::puzzleDigest(portal);
    auto lock = walkAndPushDefinition;
    lock.lockPlates.push_back({ .cell = { 2, 1, 1 } });
    const auto lockDigest = solution::puzzleDigest(lock);
    CHECK(lockDigest != solution::puzzleDigest(walkAndPushDefinition));
    lock.lockPlates[0].startEnabled = true;
    CHECK(solution::puzzleDigest(lock) != lockDigest);
    const auto enabledDigest = solution::puzzleDigest(lock);
    lock.lockPlates[0].pressurePlates.push_back({ 1, 1, 1 });
    CHECK(solution::puzzleDigest(lock) != enabledDigest);
    CHECK(portalDigest != solution::puzzleDigest(walkAndPushDefinition));
    portal.portals[0].color.x = 0.2001f;
    CHECK(solution::puzzleDigest(portal) == portalDigest);
    portal.portals[0].color.x = 1.0f;
    CHECK(solution::puzzleDigest(portal) != portalDigest);

    // Gates: only a start-open gate adds to the digest.
    auto gated = walkAndPushDefinition;
    gated.layers[1][2] = "G     ";
    gated.gates.push_back({ .cell = { 0, 2, 1 } });
    const auto gatedDigest = solution::puzzleDigest(gated);
    gated.gates[0].startOpen = true;
    CHECK(solution::puzzleDigest(gated) != gatedDigest);
}

void testCoveredButtonDigestSurvivesPuzzleRoundTrip()
{
    TEST("covered button digest survives puzzle round trip");
    const auto definition = Puzzle::parseDefinition({
        "@plate {\"cell\":[0,0,1],\"tile\":\"Button\"}",
        "@layer 0", "...", "@layer 1", "Q E",
    }, "covered button");
    const auto saved = Puzzle::parseDefinition(Puzzle::serializeDefinition(definition), "saved covered button");
    CHECK(solution::puzzleDigest(saved) == solution::puzzleDigest(definition));
}

void writePuzzle(
    const std::filesystem::path& path, const Puzzle::Definition& definition)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    for (const std::string& line : Puzzle::serializeDefinition(definition)) {
        stream << line << '\n';
    }
}

void writeText(const std::filesystem::path& path, std::string_view text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream << text;
    if (!stream) throw std::runtime_error("cannot write fixture " + path.string());
}

solution::Solution coverageWalkSolution()
{
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition(coverageWalkDefinition, "coverage walk");
    const std::vector<PlayerInput> inputs { PlayerInput::Right, PlayerInput::Right };
    const auto recording =
        solution::recordTimed(puzzleBoard, coverageWalkDefinition, timedMoves(inputs), "coverage walk");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    return recording.solution;
}

bool hasDiagnostic(const std::vector<std::string>& messages, std::string_view text)
{
    return std::ranges::any_of(messages, [text](const auto& message) {
        return message.find(text) != std::string::npos;
    });
}

void writeDraftCoverage(
    const std::filesystem::path& solutions,
    PuzzleId location,
    const Puzzle::Definition& definition,
    std::string_view reason)
{
    // Fixture reasons below contain no characters requiring JSON escaping.
    std::ostringstream text;
    text << "{\"format\":2,\"drafts\":[{\"puzzle\":" << location.value << ",\"puzzle-digest\":\""
         << solution::digestText(solution::puzzleDigest(definition))
         << "\",\"reason\":\"" << reason << "\"}]}";
    writeText(solutions / "coverage.json", text.str());
}

std::string readText(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    std::stringstream text;
    text << stream.rdbuf();
    return text.str();
}

std::size_t inputCountIn(const std::filesystem::path& path)
{
    return solution::parse(readText(path)).run.inputCount;
}

bool hasKind(
    const std::vector<solution::StoreChange>& changes,
    solution::StoreChange::Kind kind)
{
    return std::ranges::any_of(changes, [kind](const auto& change) {
        return change.kind == kind;
    });
}

void testTimedSolveReplaysAndStoresWhileCurrentKeepsMoving()
{
    TEST("timed solve verifies and stores a win while a lily pad is still circling");
    ScopedTestDirectory temp("sokoban-solution-timed-store");
    const auto campaignRoot = temp.path() / "campaign";
    const auto solutions = temp.path() / "solutions";
    const auto puzzleFile = puzzleFilePath(campaignRoot, { 0 });
    writePuzzle(puzzleFile, circlingPadDefinition);
    PuzzleEditor editor;
    editor.initialize(campaignRoot, temp.path() / "runtime", { 0 });
    const bool opened = editor.openDocument(puzzleFile);
    CHECK_MESSAGE(opened, editor.status().c_str());
    if (!opened) return;
    const auto playable = editor.beginDraftPlayback();
    CHECK_MESSAGE(playable.has_value(), editor.status().c_str());
    if (!playable) return;
    const Puzzle& puzzleBoard = *playable;
    const auto definition = editor.documentDefinition();
    CHECK(solution::puzzleDigest(definition) == solution::puzzleDigest(circlingPadDefinition));
    const std::vector<PlayerInput> inputs { PlayerInput::Right, PlayerInput::Right };

    constexpr std::size_t winningFrameCount = 28;
    std::vector<solution::TimedFrame> frames(winningFrameCount + 1);
    for (auto& frame : frames) {
        frame.elapsedSeconds = 1.0f / 32.0f;
    }
    frames[12].input.right.pressed = true;
    // The second press queues while the hero's first move and the pad's ride
    // are both in flight.
    frames[16].input.right.pressed = true;
    frames.back().input.left.pressed = true;

    GameplaySession session;
    session.reset(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    for (std::size_t frame = 0; frame < winningFrameCount; ++frame) {
        const auto update = GameplayLoop::update(puzzleBoard, session, presentation,
            frames[frame].input, frames[frame].elapsedSeconds, true);
        CHECK(update.draftSolved == (frame + 1 == winningFrameCount));
        if (frame == 16) {
            CHECK(session.inFlight().size() == 2);
        }
    }
    CHECK(session.state().players[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(session.state().movables[0].cell == GridPosition3({ 1, 1, 1 }));
    CHECK(session.inFlight().size() == 1);

    const auto recorded = solution::recordTimed(puzzleBoard, definition, frames, "puzzle0.scr (draft)");
    CHECK_MESSAGE(recorded.solved, recorded.error.c_str());
    CHECK(recorded.solution.run.inputCount == inputs.size());
    CHECK(recorded.solution.run.frames.size() == winningFrameCount);
    CHECK(recorded.solution.run.finalState == session.state());

    const std::string text = solution::serialize(recorded.solution);
    CHECK(text.find("format 6\n") != std::string::npos);
    const auto parsed = solution::parse(text);
    CHECK(parsed == recorded.solution);
    CHECK(solution::replay(puzzleBoard, parsed).passed);

    auto changed = parsed;
    changed.run.finalState.movables[0].cell = { 0, 1, 1 };
    const auto wrongState = solution::replay(puzzleBoard, changed);
    CHECK(!wrongState.passed);
    CHECK(wrongState.message.find("frame 28") != std::string::npos);
    changed = parsed;
    changed.run.frames[16].input.right.pressed = false;
    CHECK(!solution::replay(puzzleBoard, changed).passed);
    changed = parsed;
    ++changed.run.inputCount;
    CHECK(!solution::replay(puzzleBoard, changed).passed);

    const auto changes = solution::reconcileStore(campaignRoot, solutions,
        solution::SolveToStore { "puzzle0.scr (draft)", definition, frames });
    CHECK(std::ranges::any_of(changes, [&](const auto& change) {
        return change.kind == solution::StoreChange::Kind::Saved && change.inputCount == inputs.size();
    }));
    const auto file = solutions / solution::fileNameFor({ 0 });
    CHECK(std::filesystem::is_regular_file(file));
    if (!std::filesystem::is_regular_file(file)) return;
    const auto stored = solution::parse(readText(file));
    CHECK(stored.recordedFor == "puzzle0");
    CHECK(stored.run == parsed.run);
    const auto coverage = solution::auditCoverage(campaignRoot, solutions);
    CHECK(coverage.passed());
    CHECK(coverage.puzzles == 1 && coverage.replayed == 1);

    auto draft = definition;
    draft.layers[0][0].back() = 'W';
    const auto draftPuzzle = Puzzle::loadFromDefinition(draft, "edited circling lily pad");
    const auto draftDigest = solution::puzzleDigest(draft);
    CHECK(draftDigest != stored.puzzleDigest);
    CHECK(hasKind(solution::reconcileStore(campaignRoot, solutions,
        solution::SolveToStore { "puzzle0.scr (draft)", draft, frames }),
        solution::StoreChange::Kind::Saved));
    const auto draftFile = solutions / "drafts" / (solution::digestText(draftDigest) + ".solution");
    CHECK(std::filesystem::is_regular_file(draftFile));
    if (!std::filesystem::is_regular_file(draftFile)) return;
    const std::string draftText = readText(draftFile);
    const auto draftProof = solution::parse(draftText);
    CHECK(solution::replay(draftPuzzle, draftProof).passed);
    CHECK(solution::parse(readText(file)) == stored);

    auto invalidDraft = draftProof;
    ++invalidDraft.run.inputCount;
    writeText(draftFile, solution::serialize(invalidDraft));
    writePuzzle(puzzleFile, draft);
    CHECK(!hasKind(solution::reconcileStore(campaignRoot, solutions), solution::StoreChange::Kind::Moved));
    CHECK(solution::parse(readText(file)) == stored);
    CHECK(!solution::auditCoverage(campaignRoot, solutions).passed());

    writeText(draftFile, draftText);
    CHECK(hasKind(solution::reconcileStore(campaignRoot, solutions), solution::StoreChange::Kind::Moved));
    CHECK(!std::filesystem::exists(draftFile));
    const auto promoted = solution::parse(readText(file));
    CHECK(promoted.recordedFor == "puzzle0");
    CHECK(promoted.puzzleDigest == draftDigest);
    CHECK(promoted.run == draftProof.run);
    CHECK(solution::auditCoverage(campaignRoot, solutions).passed());
}

solution::Solution recordedAs(const Puzzle::Definition& definition, std::vector<solution::TimedFrame> frames,
    const std::string& name = "board")
{
    auto recorded = solution::recordTimed(Puzzle::loadFromDefinition(definition, name), definition, frames, name);
    CHECK_MESSAGE(recorded.solved, recorded.error.c_str());
    return std::move(recorded.solution);
}

std::vector<solution::TimedFrame> framesOf(std::string_view keys)
{
    std::vector<solution::TimedFrame> frames;
    for (const char key : keys) {
        solution::TimedFrame frame { .elapsedSeconds = 1.0f };
        auto& input = frame.input;
        switch (key) {
        case 'U': input.up.pressed = true; break;
        case 'D': input.down.pressed = true; break;
        case 'L': input.left.pressed = true; break;
        case 'R': input.right.pressed = true; break;
        case 'Z': input.undoPressed = true; break;
        case 'S': input.restartPressed = true; break;
        default: break;
        }
        frames.push_back(frame);
        frames.push_back({ .elapsedSeconds = 1.0f });
    }
    return frames;
}

void testKeysOfASolutionLeaveOutWhatWasInVain()
{
    TEST("the keys of a recorded solution leave out what was in vain");
    const Puzzle::Definition definition { .layers = {
        { ".....", "....." },
        { "C R E", "     " },
    } };
    const auto board = Puzzle::loadFromDefinition(definition, "a rock on the way");
    const auto keys = [&](std::string_view pressed) {
        return solution::keysOf(board, recordedAs(definition, framesOf(pressed)));
    };
    CHECK(keys("DRRRRU") == "DRRRRU");
    // Started over, taken back, walked up to and back, and against the edge.
    CHECK(keys("RRSDRRRRU") == "DRRRRU");
    CHECK(keys("RRZZDRRRRU") == "DRRRRU");
    CHECK(keys("RLDRRRRU") == "DRRRRU");
    CHECK(keys("DRRLRLLRRRRU") == "DRRRRU");

    // The rock moved, so the way there is not in vain, even if the hero is
    // back where it was.
    CHECK(keys("RRLDRRRU") == "RRLDRRRU");

    // An earlier version of the board, which it still solves.
    auto edited = definition;
    edited.layers[1][0] = "C   E";
    const auto editedBoard = Puzzle::loadFromDefinition(edited, "nothing on the way");
    const auto recording = recordedAs(definition, framesOf("RLDRRRRU"));
    CHECK(solution::keysOf(editedBoard, recording) == "DRRRRU");
    CHECK(solution::Playback::of(editedBoard, recording).has_value());
    edited.layers[1][1] = "   # ";
    const auto blocked = Puzzle::loadFromDefinition(edited, "a wall on the way");
    CHECK(!solution::keysOf(blocked, recording));
    CHECK(!solution::Playback::of(blocked, recording));
}

void testPlaybackOfABoardThatNeverRests()
{
    TEST("a board that never comes to rest is played as it was recorded");
    const auto board = Puzzle::loadFromDefinition(circlingPadDefinition, "circling lily pad");
    std::vector<solution::TimedFrame> frames(18, { .elapsedSeconds = 1.0f / 32.0f });
    frames[2].input.right.pressed = true;
    frames[6].input.right.pressed = true;
    const auto recording = recordedAs(circlingPadDefinition, frames);
    CHECK(!solution::keysOf(board, recording));
    // On screens that are faster, as fast, and slower.
    for (const float screen : { 1.0f / 144.0f, 1.0f / 32.0f, 1.0f / 20.0f }) {
        auto playback = solution::Playback::of(board, recording);
        CHECK(playback.has_value());
        if (!playback) return;
        GameplaySession session;
        session.reset(board);
        GameplayPresentation presentation;
        presentation.resetEntities(session.state());
        const solution::Playback::Board shown { board, session, presentation };
        const auto watch = [&] {
            for (int frame = 0; frame < 200; ++frame) {
                GameplayLoop::InputFrame player { .left = { .pressed = true } };
                float seconds = screen;
                playback->advance(shown, player, seconds);
                if (GameplayLoop::update(board, session, presentation, player, seconds, true).draftSolved) return true;
            }
            return false;
        };
        CHECK(playback->moves() == "RR" && playback->playing());
        CHECK(watch());
        CHECK(session.state() == recording.run.finalState);
        CHECK(playback->made() == 2 && !playback->playing());
        CHECK(playback->play(shown));
        CHECK(playback->made() == 0);
        CHECK(watch());
        CHECK(session.state() == recording.run.finalState);

        // Step by step. Nothing moves in between, not even the pad.
        CHECK(playback->show(shown, 0));
        const auto start = session.state();
        CHECK(!watch());
        CHECK(session.state() == start && playback->made() == 0);
        CHECK(!playback->stepForward(shown));
        CHECK(!watch());
        const auto between = session.projectedState();
        CHECK(playback->made() == 1 && !(between == start));
        CHECK(!playback->stepForward(shown));
        CHECK(watch());
        CHECK(session.state() == recording.run.finalState);
        CHECK(playback->stepBack(shown));
        CHECK(playback->made() == 1 && session.projectedState() == between);
        CHECK(playback->stepBack(shown));
        CHECK(playback->made() == 0 && session.state() == start);
        CHECK(!playback->stepBack(shown));
    }
}

// A board that a solution is shown on, without a window.
struct Screen {
    Screen(const Puzzle& puzzle, solution::Playback shownSolution)
        : board(puzzle)
        , playback(std::move(shownSolution))
    {
        session.reset(board);
        presentation.resetEntities(session.state());
    }

    [[nodiscard]] solution::Playback::Board shown() { return { board, session, presentation }; }
    void frame()
    {
        GameplayLoop::InputFrame input;
        float seconds = 1.0f / 60.0f;
        playback.advance(shown(), input, seconds);
        solved |= GameplayLoop::update(board, session, presentation, input, seconds, true).draftSolved;
    }
    // Until nothing has moved for a while.
    void rest()
    {
        int resting = 0;
        for (int frames = 0; frames < 900 && resting < 8; ++frames) {
            frame();
            resting = session.moving() ? 0 : resting + 1;
        }
        CHECK(resting == 8);
    }

    const Puzzle& board;
    solution::Playback playback;
    GameplaySession session;
    GameplayPresentation presentation;
    bool solved = false;
};

// Forward, back and straight to every move of a solution.
void checkEveryMove(const Puzzle& board, const solution::Playback& playback, const char* name)
{
    Screen screen(board, playback);
    auto& shown = screen.playback;
    (void)shown.show(screen.shown(), 0);
    std::vector<GameState> states { screen.session.state() };
    const std::size_t moves = shown.moves().size();
    for (std::size_t made = 1; made <= moves; ++made) {
        CHECK_MESSAGE(!shown.stepForward(screen.shown()), name);
        screen.rest();
        CHECK_MESSAGE(shown.made() == made && !shown.playing(), name);
        states.push_back(screen.session.state());
    }
    CHECK_MESSAGE(screen.solved, name);
    for (std::size_t made = moves; made-- > 0;) {
        CHECK_MESSAGE(!shown.stepBack(screen.shown()) || shown.moves()[made] == 'C', name);
        CHECK_MESSAGE(shown.made() == made, name);
        screen.rest();
        CHECK_MESSAGE(screen.session.state() == states[made], name);
    }
    for (std::size_t made = 0; made <= moves; ++made) {
        CHECK_MESSAGE(shown.show(screen.shown(), made), name);
        CHECK_MESSAGE(screen.session.state() == states[made], name);
        screen.rest();
        CHECK_MESSAGE(screen.session.state() == states[made], name);
    }
}

void testPlaybackStepsThroughTheMoves()
{
    TEST("a solution can be stepped through, forward and back");
    const Puzzle::Definition definition { .layers = { { ".....", "....." }, { "C R E", "     " } } };
    const auto board = Puzzle::loadFromDefinition(definition, "a rock on the way");
    const auto playback = solution::Playback::of(board, recordedAs(definition, framesOf("RRLDRRRU")));
    CHECK(playback.has_value());
    if (!playback) return;
    CHECK(playback->moves() == "RRLDRRRU" && playback->made() == 0 && playback->playing());
    checkEveryMove(board, *playback, "a rock on the way");

    // Asked for while the board is still moving.
    Screen screen(board, *playback);
    auto& shown = screen.playback;
    (void)shown.show(screen.shown(), 1);
    const auto afterOne = screen.session.state();
    CHECK(!shown.stepForward(screen.shown()));
    for (int frame = 0; frame < 8; ++frame) screen.frame();
    CHECK(screen.session.moving());
    CHECK(shown.stepBack(screen.shown()));
    for (int frame = 0; frame < 4; ++frame) screen.frame();
    CHECK(screen.session.moving() && screen.session.activeAction().reversed);
    CHECK(shown.stepForward(screen.shown()));
    CHECK(shown.stepForward(screen.shown()));
    CHECK(shown.stepBack(screen.shown()));
    CHECK(shown.stepBack(screen.shown()));
    screen.rest();
    CHECK(shown.made() == 1 && screen.session.state() == afterOne);

    // Goes on from where it stands, and from the start after the end.
    CHECK(!shown.play(screen.shown()));
    CHECK(shown.playing());
    while (shown.made() < 3) screen.frame();
    shown.pause();
    screen.rest();
    CHECK(shown.made() == 3 && !screen.solved);
    CHECK(!shown.play(screen.shown()));
    for (int frame = 0; frame < 600 && shown.playing(); ++frame) screen.frame();
    CHECK(screen.solved && !shown.playing() && shown.made() == shown.moves().size());
    CHECK(!shown.stepForward(screen.shown()));
    CHECK(shown.play(screen.shown()));
    CHECK(shown.made() == 0 && shown.playing());
}

void testPlaybackStepsThroughTheCampaign()
{
    TEST("every solution of the campaign can be stepped through");
    const std::filesystem::path root(SOKOBAN_TEST_SOURCE_DIR);
    std::size_t resting = 0;
    for (const auto& entry : std::filesystem::directory_iterator(root / "solutions")) {
        const auto name = entry.path().stem().string();
        if (entry.path().extension() != ".solution" || !name.starts_with("puzzle")) continue;
        const auto board = Puzzle::loadFromFile(root / "campaign" / "puzzles" / (name + ".scr"));
        const auto playback = solution::Playback::of(board, solution::parse(readText(entry.path())));
        CHECK_MESSAGE(playback.has_value(), name.c_str());
        if (!playback) continue;
        if (name == "puzzle21") {
            // Never comes to rest, so it plays as it was recorded.
            Screen screen(board, *playback);
            auto& shown = screen.playback;
            // After the last move it goes on by itself.
            for (std::size_t made = 1; made < shown.moves().size(); ++made) {
                CHECK(shown.show(screen.shown(), made));
                const auto after = screen.session.projectedState();
                CHECK(shown.stepBack(screen.shown()));
                CHECK(shown.made() == made - 1);
                CHECK(!shown.stepForward(screen.shown()));
                for (int frame = 0; frame < 900; ++frame) screen.frame();
                CHECK(shown.made() == made && screen.session.projectedState() == after);
            }
            CHECK(!shown.stepForward(screen.shown()));
            for (int frame = 0; frame < 900 && !screen.solved; ++frame) screen.frame();
            CHECK(screen.solved);
            continue;
        }
        checkEveryMove(board, *playback, name.c_str());
        ++resting;
    }
    CHECK(resting >= 25);
}

void testRecordingsOfAPuzzleAreFound()
{
    TEST("recordings of a puzzle are found by its content and by its name");
    ScopedTestDirectory temp("sokoban-find-recordings");
    const auto solutions = temp.path() / "solutions";
    const Puzzle::Definition definition { .layers = { { "...", "..." }, { "C E", "   " } } };
    auto edited = definition;
    edited.layers[1][1] = " W ";
    CHECK(solution::findRecordings(solutions, definition, "Level").empty());
    const auto write = [&](const char* file, const solution::Solution& recording) {
        std::filesystem::create_directories((solutions / file).parent_path());
        writeText(solutions / file, solution::serialize(recording));
    };
    const auto shortest = recordedAs(definition, framesOf("RR"), "puzzle4");
    const auto longer = recordedAs(definition, framesOf("RLRR"), "Level");
    const auto other = recordedAs(edited, framesOf("RR"), "Level");
    write("drafts/a.solution", longer);
    write("drafts/b.solution", other);
    write("puzzle4.solution", shortest);
    writeText(solutions / "drafts" / "broken.solution", "format 6\n");
    CHECK((solution::findRecordings(solutions, definition, "Level") ==
        std::vector { shortest, longer, other }));
    CHECK((solution::findRecordings(solutions, definition, "") == std::vector { shortest, longer }));
    CHECK((solution::findRecordings(solutions, edited, "Somewhere") == std::vector { other }));
}

void testCampaignTimedSolveStopsOnWinningCommit()
{
    TEST("campaign timed replay stops at the winning commit during continuous motion");
    const auto puzzleBoard = Puzzle::loadFromDefinition(circlingPadDefinition, "campaign current");
    constexpr std::size_t winningFrameCount = 51;
    std::vector<solution::TimedFrame> frames(winningFrameCount + 1);
    for (auto& frame : frames) {
        frame.elapsedSeconds = 1.0f / 32.0f;
    }
    frames[35].input.right.pressed = true;
    frames[39].input.right.pressed = true;
    // The hero reaches the End at 51/32 seconds. The pad's second leg ends
    // at 1.6 seconds, also within the last frame.
    frames[winningFrameCount - 1].elapsedSeconds *= 2.0f;
    frames.back().input.left.pressed = true;

    const auto play = [&](bool playingDraft) {
        GameplaySession session;
        session.reset(puzzleBoard);
        GameplayPresentation presentation;
        presentation.resetEntities(session.state());
        for (std::size_t frame = 0; frame < winningFrameCount; ++frame) {
            const auto update = GameplayLoop::update(puzzleBoard, session, presentation,
                frames[frame].input, frames[frame].elapsedSeconds, playingDraft);
            const bool winningFrame = frame + 1 == winningFrameCount;
            CHECK(update.puzzleSolved == (winningFrame && !playingDraft));
            CHECK(update.draftSolved == (winningFrame && playingDraft));
        }
        CHECK(session.playerMoveCount() == 2);
        return session.state();
    };
    const auto campaign = play(false);
    CHECK(campaign.players[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(campaign.movables[0].cell == GridPosition3({ 1, 1, 1 }));
    CHECK(play(true).movables[0].cell == GridPosition3({ 1, 2, 1 }));

    ScopedTestDirectory temp("sokoban-solution-campaign-timing");
    const auto campaignRoot = temp.path() / "campaign";
    const auto solutions = temp.path() / "solutions";
    writePuzzle(puzzleFilePath(campaignRoot, { 0 }), circlingPadDefinition);
    const auto changes = solution::reconcileStore(campaignRoot, solutions, solution::SolveToStore {
        .name = "puzzle0",
        .definition = circlingPadDefinition,
        .frames = frames,
        .playingDraft = false,
    });
    CHECK(hasKind(changes, solution::StoreChange::Kind::Saved));
    const auto file = solutions / solution::fileNameFor({ 0 });
    CHECK(std::filesystem::is_regular_file(file));
    if (!std::filesystem::is_regular_file(file)) return;
    const auto stored = solution::parse(readText(file));
    CHECK(stored.run.inputCount == 2);
    CHECK(stored.run.frames.size() == winningFrameCount);
    CHECK(stored.run.finalState == campaign);
    CHECK(!stored.run.playingDraft);
    CHECK(solution::replay(puzzleBoard, stored).passed);
    auto wrongMode = stored;
    wrongMode.run.playingDraft = true;
    CHECK(!solution::replay(puzzleBoard, wrongMode).passed);
    CHECK(solution::auditCoverage(campaignRoot, solutions).passed());
}

void testRecordingsKeepTheTimeThatPassed()
{
    TEST("a solve with run, fast time or slow time held plays back, also when they are tuned");
    // The Witch changes places with the rock while it falls past.
    const auto definition = boardSketch::parse(R"(hero knight
key w  witch
@fence {"cell":[3,0,2],"edge":"east"}
board
%%%%..E.E
above
%%%w.....
above
%%%:.....
above
C.R......
)");
    const auto board = Puzzle::loadFromDefinition(definition, "falling rock");
    using Keys = GameplayLoop::InputFrame;
    constexpr std::array held {
        &Keys::runDown, &Keys::fastTimeDown, &Keys::runSlowTimeDown };
    for (const auto key : held) {
        std::vector<solution::TimedFrame> frames;
        const auto press = [&](PlayerInput input, float seconds) {
            auto frame = timedMoves(std::array { input }, 1.0f / 60.0f).front();
            frame.input.*key = true;
            // As long in the simulation, whichever key is held.
            const auto count = static_cast<int>(
                std::ceil(seconds * 60.0f / GameplayLoop::timeScale(frame.input)));
            for (int index = 0; index < count; ++index) {
                frames.push_back(frame);
                frame.input = {};
                frame.input.*key = true;
            }
        };
        press(PlayerInput::CycleHero, 0.1f);
        press(PlayerInput::Right, 0.5f);
        press(PlayerInput::Right, 0.5f);
        press(PlayerInput::Right, 0.01f);
        press(PlayerInput::CycleHero, 0.01f);
        press(PlayerInput::Right, 1.5f);
        for (int step = 0; step < 4; ++step) press(PlayerInput::Right, 0.5f);
        press(PlayerInput::CycleHero, 0.1f);
        for (int step = 0; step < 6; ++step) press(PlayerInput::Right, 0.8f);

        const auto recording = solution::recordTimed(board, definition, frames, "falling rock");
        CHECK_MESSAGE(recording.solved, recording.error.c_str());
        if (!recording.solved) continue;
        const auto parsed = solution::parse(solution::serialize(recording.solution));
        CHECK(parsed == recording.solution);
        for (const auto& frame : parsed.run.frames) {
            CHECK(!frame.input.fastTimeDown && !frame.input.runSlowTimeDown);
            CHECK(frame.input.runDown == (key != &Keys::fastTimeDown));
        }
        const auto report = solution::replay(board, parsed);
        CHECK_MESSAGE(report.passed, report.message.c_str());
#if SOKOBAN_ENABLE_DEBUG_UI
        const float slow = std::exchange(config::slowTimeScale, 0.1f);
        const float fast = std::exchange(config::fastTimeScale, 7.0f);
        CHECK(solution::replay(board, parsed).passed);
        config::slowTimeScale = slow;
        config::fastTimeScale = fast;
#endif
    }

    // The longest frame there is, with the fastest speed of the game and of the key.
    solution::TimedFrame longest {
        .elapsedSeconds = SimulationTiming::maximumDeltaSeconds *
            config::simulationSpeedSliderMaximum * config::fastTimeScaleMaximum };
    longest.input.right.pressed = true;
    const auto walk = Puzzle::loadFromDefinition(coverageWalkDefinition, "coverage walk");
    const auto recording = solution::recordTimed(
        walk, coverageWalkDefinition, std::array { longest, longest }, "long frames");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    CHECK(solution::parse(solution::serialize(recording.solution)) == recording.solution);
}

void testStoreRejectsIncompleteTimedCapture()
{
    TEST("the store only publishes a complete timed capture");
    const auto puzzleBoard = Puzzle::loadFromDefinition(coverageWalkDefinition, "timed walk");
    ScopedTestDirectory temp("sokoban-solution-timed-first");
    const auto campaignRoot = temp.path() / "campaign";
    const auto solutions = temp.path() / "solutions";
    writePuzzle(puzzleFilePath(campaignRoot, { 0 }), coverageWalkDefinition);
    solution::SolveToStore solve {
        .name = "puzzle0",
        .definition = coverageWalkDefinition,
        .playingDraft = false,
    };
    const auto file = solutions / solution::fileNameFor({ 0 });
    CHECK(hasKind(solution::reconcileStore(campaignRoot, solutions, solve),
        solution::StoreChange::Kind::NotRecorded));
    CHECK(!std::filesystem::exists(file));
    solve.frames = timedMoves(std::array { PlayerInput::Right });
    CHECK(hasKind(solution::reconcileStore(campaignRoot, solutions, solve),
        solution::StoreChange::Kind::NotRecorded));
    CHECK(!std::filesystem::exists(file));

    solve.frames = timedMoves(std::array { PlayerInput::Right, PlayerInput::Right });
    CHECK(hasKind(solution::reconcileStore(campaignRoot, solutions, solve),
        solution::StoreChange::Kind::Saved));
    CHECK(std::filesystem::is_regular_file(file));
    if (!std::filesystem::is_regular_file(file)) return;
    const auto stored = solution::parse(readText(file));
    CHECK(stored.run.inputCount == 2);
    CHECK(solution::replay(puzzleBoard, stored).passed);
}

void testStoreKeepsOneShortestRecordingPerPuzzle()
{
    TEST("storeKeepsOneShortestRecordingPerPuzzle");
    using Kind = solution::StoreChange::Kind;
    ScopedTestDirectory temp("sokoban-solution-store");
    const std::filesystem::path campaignRoot = temp.path() / "campaign";
    const std::filesystem::path solutions = temp.path() / "solutions";
    const std::filesystem::path puzzleFile =
        puzzleFilePath(campaignRoot, { 0 });
    const std::filesystem::path solutionFile =
        solutions / solution::fileNameFor({ 0 });
    writePuzzle(puzzleFile, walkAndPushDefinition);

    const std::vector<PlayerInput> shortest {
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Down, PlayerInput::Up,
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
    };
    std::vector<PlayerInput> longer { PlayerInput::Right, PlayerInput::Left };
    longer.insert(longer.end(), shortest.begin(), shortest.end());

    // A longer solve is saved when nothing is stored yet...
    auto changes = solution::reconcileStore(campaignRoot, solutions,
        solution::SolveToStore { "puzzle0.scr", walkAndPushDefinition, timedMoves(longer) });
    CHECK(hasKind(changes, Kind::Saved));
    CHECK(inputCountIn(solutionFile) == longer.size());
    // ...replaced by a shorter one, which is then kept over a longer one.
    changes = solution::reconcileStore(campaignRoot, solutions,
        solution::SolveToStore { "puzzle0.scr", walkAndPushDefinition, timedMoves(shortest) });
    CHECK(hasKind(changes, Kind::Saved));
    CHECK(inputCountIn(solutionFile) == shortest.size());
    changes = solution::reconcileStore(campaignRoot, solutions,
        solution::SolveToStore { "puzzle0.scr", walkAndPushDefinition, timedMoves(longer) });
    CHECK(hasKind(changes, Kind::KeptExisting));
    CHECK(!hasKind(changes, Kind::Saved));
    CHECK(inputCountIn(solutionFile) == shortest.size());

    // A solve that does not replay is reported and stores nothing.
    changes = solution::reconcileStore(campaignRoot, solutions,
        solution::SolveToStore { "puzzle0.scr", walkAndPushDefinition,
            timedMoves(std::array { PlayerInput::Right }) });
    CHECK(hasKind(changes, Kind::NotRecorded));

    // A draft that is not on disk waits in drafts/...
    Puzzle::Definition draft = walkAndPushDefinition;
    draft.layers[1][0] = "C     ";
    draft.layers[1][2] = "     E";
    const std::vector<PlayerInput> draftInputs {
        PlayerInput::Down, PlayerInput::Down, PlayerInput::Right, PlayerInput::Right,
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
    };
    changes = solution::reconcileStore(campaignRoot, solutions,
        solution::SolveToStore { "puzzle0.scr (draft)", draft, timedMoves(draftInputs) });
    CHECK(hasKind(changes, Kind::Saved));
    const std::filesystem::path draftFile = solutions / "drafts" /
        (solution::digestText(solution::puzzleDigest(draft)) + ".solution");
    CHECK(std::filesystem::is_regular_file(draftFile));
    CHECK(inputCountIn(solutionFile) == shortest.size());

    // ...and takes the puzzle's file once the draft is saved. The old
    // recording is parked in drafts/ rather than lost.
    writePuzzle(puzzleFile, draft);
    changes = solution::reconcileStore(campaignRoot, solutions);
    CHECK(hasKind(changes, Kind::Moved));
    CHECK(inputCountIn(solutionFile) == draftInputs.size());
    CHECK(!std::filesystem::exists(draftFile));
    const std::filesystem::path parked = solutions / "drafts" /
        (solution::digestText(solution::puzzleDigest(walkAndPushDefinition)) +
            ".solution");
    CHECK(std::filesystem::is_regular_file(parked));

    // Undoing the edit brings the original recording back.
    writePuzzle(puzzleFile, walkAndPushDefinition);
    changes = solution::reconcileStore(campaignRoot, solutions);
    CHECK(inputCountIn(solutionFile) == shortest.size());
    CHECK(std::filesystem::is_regular_file(draftFile));
    CHECK(!std::filesystem::exists(parked));

    // Nothing to do leaves everything alone.
    CHECK(solution::reconcileStore(campaignRoot, solutions).empty());
}

void testStorePrefersPassingRecordingsOverShorterInvalidOnes()
{
    TEST("storePrefersPassingRecordingsOverShorterInvalidOnes");
    using Kind = solution::StoreChange::Kind;
    const auto puzzleBoard = Puzzle::loadFromDefinition(coverageWalkDefinition, "coverage walk");
    auto invalid = coverageWalkSolution();
    ++invalid.run.finalState.players.at(0).cell.x;
    CHECK(!solution::replay(puzzleBoard, invalid).passed);
    const auto invalidText = solution::serialize(invalid);
    const std::vector<PlayerInput> longer { PlayerInput::Right, PlayerInput::Left, PlayerInput::Right, PlayerInput::Right };

    for (const bool savedPuzzle : { false, true }) {
        ScopedTestDirectory temp("sokoban-solution-store-verify");
        const auto campaignRoot = temp.path() / "campaign";
        const auto solutions = temp.path() / "solutions";
        const auto draft = solutions / "drafts" /
            (solution::digestText(invalid.puzzleDigest) + ".solution");
        const auto canonical = solutions / solution::fileNameFor({ 0 });
        const auto& path = savedPuzzle ? canonical : draft;
        if (savedPuzzle) {
            writePuzzle(puzzleFilePath(campaignRoot, { 0 }), coverageWalkDefinition);
        }
        writeText(path, invalidText);

        CHECK(solution::reconcileStore(campaignRoot, solutions).empty());
        CHECK(readText(path) == invalidText);

        const auto changes = solution::reconcileStore(campaignRoot, solutions,
            solution::SolveToStore { "coverage walk", coverageWalkDefinition, timedMoves(longer) });
        CHECK(hasKind(changes, Kind::Saved));
        CHECK(!hasKind(changes, Kind::KeptExisting));
        const auto passing = readText(path);
        CHECK(solution::replay(puzzleBoard, solution::parse(passing)).passed);
        CHECK(inputCountIn(path) == longer.size());

        if (savedPuzzle) {
            // Reconcile-only must promote a passing draft even when the
            // current puzzle already has a shorter, broken recording.
            writeText(draft, passing);
            writeText(canonical, invalidText);
            CHECK(hasKind(solution::reconcileStore(campaignRoot, solutions), Kind::Moved));
            CHECK(solution::replay(puzzleBoard, solution::parse(readText(canonical))).passed);
            CHECK(!std::filesystem::exists(draft));
        }
    }
}

void testStoreRestoresOriginalsWhenPublicationFails()
{
    TEST("storeRestoresOriginalsWhenPublicationFails");
    const Puzzle::Definition revised { .layers = { { "...." }, { "C  E" } } };
    const auto puzzleBoard = Puzzle::loadFromDefinition(revised, "revised coverage walk");
    const std::vector<PlayerInput> inputs { PlayerInput::Right, PlayerInput::Right, PlayerInput::Right };
    const auto recording = solution::recordTimed(puzzleBoard, revised, timedMoves(inputs), "draft");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    const auto original = coverageWalkSolution();
    const auto originalText = solution::serialize(original);
    const auto draftText = solution::serialize(recording.solution);

    for (const bool afterInstall : { false, true }) {
        ScopedTestDirectory temp("sokoban-solution-store-rollback");
        const auto campaignRoot = temp.path() / "campaign";
        const auto solutions = temp.path() / "solutions";
        const auto canonical = solutions / solution::fileNameFor({ 0 });
        const auto draft = solutions / "drafts" /
            (solution::digestText(recording.solution.puzzleDigest) + ".solution");
        const auto parked = solutions / "drafts" /
            (solution::digestText(original.puzzleDigest) + ".solution");
        const auto coverage = solutions / "coverage.json";
        writePuzzle(puzzleFilePath(campaignRoot, { 0 }), revised);
        writeText(canonical, originalText);
        writeText(draft, draftText);
        writeText(coverage, "{\"format\":1,\"drafts\":[]}\n");

        // Two replacements and two backups are staged first. One live file
        // is then installed before the second publication reports failure.
        atomicFile::failReplaceAfterForTesting(5, std::errc::permission_denied, afterInstall);
        bool failed = false;
        try {
            (void)solution::reconcileStore(campaignRoot, solutions);
        } catch (const std::system_error& error) {
            failed = error.code() == std::make_error_code(std::errc::permission_denied);
        }
        CHECK(failed);
        CHECK(readText(canonical) == originalText);
        CHECK(readText(draft) == draftText);
        CHECK(!std::filesystem::exists(parked));
        CHECK(readText(coverage) == "{\"format\":1,\"drafts\":[]}\n");

        CHECK(hasKind(solution::reconcileStore(campaignRoot, solutions), solution::StoreChange::Kind::Moved));
        CHECK(solution::replay(puzzleBoard, solution::parse(readText(canonical))).passed);
        CHECK(readText(parked) == originalText);
        CHECK(!std::filesystem::exists(draft));
    }
}

void testCoverageRequiresCurrentPassingRecording()
{
    TEST("coverageRequiresCurrentPassingRecording");
    ScopedTestDirectory temp("sokoban-solution-coverage-current");
    const auto campaignRoot = temp.path() / "campaign";
    const auto solutions = temp.path() / "solutions";
    const auto puzzleFile = puzzleFilePath(campaignRoot, { 0 });
    const auto recordingFile = solutions / solution::fileNameFor({ 0 });
    writePuzzle(puzzleFile, coverageWalkDefinition);

    const auto missing = solution::auditCoverage(campaignRoot, solutions);
    CHECK(!missing.passed());
    CHECK(missing.puzzles == 1 && missing.replayed == 0 && missing.drafts == 0);
    CHECK(missing.errors.size() == 1);
    CHECK(hasDiagnostic(missing.errors, "puzzle0: missing current recording"));

    writeText(recordingFile, solution::serialize(coverageWalkSolution()));
    const auto current = solution::auditCoverage(campaignRoot, solutions);
    CHECK(current.passed());
    CHECK(current.puzzles == 1 && current.replayed == 1 && current.drafts == 0);
    CHECK(current.notes.empty());

    // The old recording still has this puzzle's filename and valid syntax,
    // but changing gameplay content must make coverage fail until re-recorded.
    Puzzle::Definition changed { .layers = { { "...." }, { "C  E" } } };
    CHECK(solution::puzzleDigest(changed) != solution::puzzleDigest(coverageWalkDefinition));
    writePuzzle(puzzleFile, changed);
    const auto stale = solution::auditCoverage(campaignRoot, solutions);
    CHECK(!stale.passed());
    CHECK(stale.puzzles == 1 && stale.replayed == 0 && stale.drafts == 0);
    CHECK(stale.errors.size() == 1);
    CHECK(hasDiagnostic(stale.errors, "puzzle0: missing current recording"));
    CHECK(hasDiagnostic(stale.notes, "puzzle0.solution: matches no current puzzle"));
}

void testCoverageRejectsMatchingDigestWithInvalidReplay()
{
    TEST("coverageRejectsMatchingDigestWithInvalidReplay");
    ScopedTestDirectory temp("sokoban-solution-coverage-replay");
    const auto campaignRoot = temp.path() / "campaign";
    const auto solutions = temp.path() / "solutions";
    writePuzzle(puzzleFilePath(campaignRoot, { 0 }), coverageWalkDefinition);
    auto invalid = coverageWalkSolution();
    ++invalid.run.finalState.players.at(0).cell.x;
    writeText(solutions / solution::fileNameFor({ 0 }), solution::serialize(invalid));
    writeText(solutions / "zz-passing.solution", solution::serialize(coverageWalkSolution()));

    const auto report = solution::auditCoverage(campaignRoot, solutions);
    CHECK(!report.passed());
    CHECK(report.puzzles == 1 && report.replayed == 0 && report.drafts == 0);
    CHECK(report.errors.size() == 1);
    CHECK(hasDiagnostic(report.errors, "puzzle0 (puzzle0.solution)"));
    CHECK(hasDiagnostic(report.errors, "frame 2 of 2"));
    CHECK(hasDiagnostic(report.errors, "should be 3 but is 2"));

    // A draft exempts missing coverage, not a matching recording that now
    // disagrees with the rules.
    writeDraftCoverage(solutions, { 0 }, coverageWalkDefinition,
        "Puzzle draft awaiting review.");
    const auto exempted = solution::auditCoverage(campaignRoot, solutions);
    CHECK(!exempted.passed());
    CHECK(exempted.puzzles == 1 && exempted.replayed == 0 && exempted.drafts == 1);
    CHECK(hasDiagnostic(exempted.errors, "frame 2 of 2"));
    CHECK(hasDiagnostic(exempted.errors, "should be 3 but is 2"));
}

void testCoverageDraftMustMatchCurrentScreenAndHaveReason()
{
    TEST("coverageDraftMustMatchCurrentScreenAndHaveReason");
    ScopedTestDirectory temp("sokoban-solution-coverage-draft");
    const auto campaignRoot = temp.path() / "campaign";
    const auto solutions = temp.path() / "solutions";
    const auto puzzleFile = puzzleFilePath(campaignRoot, { 0 });
    const Puzzle::Definition draft { .layers = { { "..." }, { "C  " } } };
    constexpr std::string_view reason = "Mechanics draft has no completion objective.";
    writePuzzle(puzzleFile, draft);
    writeDraftCoverage(solutions, { 0 }, draft, reason);

    const auto current = solution::auditCoverage(campaignRoot, solutions);
    CHECK(current.passed());
    CHECK(current.puzzles == 1 && current.replayed == 0 && current.drafts == 1);
    CHECK(current.notes.size() == 1);
    CHECK(hasDiagnostic(current.notes, "puzzle0: draft: Mechanics draft"));

    CHECK(std::filesystem::remove(solutions / "coverage.json"));
    const auto unlisted = solution::auditCoverage(campaignRoot, solutions);
    CHECK(!unlisted.passed());
    CHECK(unlisted.puzzles == 1 && unlisted.drafts == 0);
    CHECK(hasDiagnostic(unlisted.errors, "puzzle0: missing current recording"));
    writeDraftCoverage(solutions, { 0 }, draft, reason);

    Puzzle::Definition changed = draft;
    changed.layers[1][0] = "CI ";
    CHECK(solution::puzzleDigest(changed) != solution::puzzleDigest(draft));
    writePuzzle(puzzleFile, changed);
    const auto stale = solution::auditCoverage(campaignRoot, solutions);
    CHECK(!stale.passed());
    CHECK(stale.puzzles == 1 && stale.replayed == 0 && stale.drafts == 0);
    CHECK(hasDiagnostic(stale.errors, "puzzle0: draft changed"));
    CHECK(hasDiagnostic(stale.errors, "puzzle0: missing current recording"));

    writePuzzle(puzzleFile, draft);
    writeDraftCoverage(solutions, { 0 }, draft, "   ");
    const auto unexplained = solution::auditCoverage(campaignRoot, solutions);
    CHECK(!unexplained.passed());
    CHECK(unexplained.drafts == 0);
    CHECK(hasDiagnostic(unexplained.errors, "coverage.json: draft needs a nonempty reason"));
    CHECK(hasDiagnostic(unexplained.errors, "puzzle0: missing current recording"));

    writeDraftCoverage(solutions, { 0 }, draft, reason);
    CHECK(std::filesystem::remove(puzzleFile));
    const auto missing = solution::auditCoverage(campaignRoot, solutions);
    CHECK(!missing.passed());
    CHECK(missing.puzzles == 0 && missing.drafts == 0);
    CHECK(hasDiagnostic(missing.errors,
        "puzzle0: coverage exception names a missing puzzle"));
}

void testCoverageEnumeratesSparsePuzzleIds()
{
    TEST("coverageEnumeratesSparsePuzzleIds");
    ScopedTestDirectory temp("sokoban-solution-coverage-gaps");
    const auto campaignRoot = temp.path() / "campaign";
    const auto solutions = temp.path() / "solutions";
    const std::vector<PuzzleId> locations { { 0 }, { 5 }, { 3 }, { 31 } };
    for (const auto location : locations) {
        writePuzzle(puzzleFilePath(campaignRoot, location),
            coverageWalkDefinition);
    }
    const auto missing = solution::auditCoverage(campaignRoot, solutions);
    CHECK(!missing.passed());
    CHECK(missing.puzzles == locations.size());
    CHECK(missing.replayed == 0 && missing.drafts == 0);
    CHECK(missing.errors.size() == locations.size());
    for (const auto location : locations) {
        CHECK(hasDiagnostic(missing.errors,
            "puzzle" + std::to_string(location.value) + ": missing current recording"));
    }

    // One matching gameplay digest covers each identical puzzle regardless of
    // gaps or filenames; every discovered puzzle must still be replayed.
    writeText(solutions / solution::fileNameFor({ 0 }),
        solution::serialize(coverageWalkSolution()));
    const auto covered = solution::auditCoverage(campaignRoot, solutions);
    CHECK(covered.passed());
    CHECK(covered.puzzles == locations.size() && covered.replayed == locations.size());
    CHECK(covered.drafts == 0);
}

void testCoverageRejectsNoncanonicalPuzzleNames()
{
    TEST("coverageRejectsNoncanonicalPuzzleNames");
    ScopedTestDirectory temp("sokoban-solution-coverage-alias");
    const auto campaign = temp.path() / "campaign";
    const auto alias = campaign / "puzzles" / "puzzle01.scr";
    writePuzzle(puzzleFilePath(campaign, { 1 }), coverageWalkDefinition);
    writePuzzle(alias, coverageWalkDefinition);
    const auto report = solution::auditCoverage(campaign, temp.path() / "solutions");
    CHECK(!report.passed());
    CHECK(hasDiagnostic(report.errors, "Invalid puzzle file"));
    CHECK(hasDiagnostic(report.errors, alias.filename().string()));
}

void testCurrentCampaignHasCompletePassingSolutionCoverage()
{
    TEST("currentCampaignHasCompletePassingSolutionCoverage");
    const auto started = std::chrono::steady_clock::now();
    const std::filesystem::path root = SOKOBAN_TEST_SOURCE_DIR;
    const auto report = solution::auditCoverage(root / "campaign", root / "solutions");
    std::string diagnostics = "Current campaign solution coverage failed:";
    for (const auto& error : report.errors) diagnostics += "\n  " + error;
    CHECK_MESSAGE(report.passed(), diagnostics.c_str());
    CHECK(report.puzzles > 0);
    for (const auto& note : report.notes) std::cout << "  note: " << note << '\n';
    const double seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - started).count();
    std::cout << "  audited " << report.puzzles << " puzzles: "
              << report.replayed << " current recordings replayed, " << report.drafts
              << " reviewed drafts in " << seconds << " s\n";
}

} // namespace

int main()
{
    try {
        testEngineerGemActionsAndInventorySurviveSolutionReplay();
        testForcePushConsumptionAndGrantSurviveSolutionReplay();
        testCrumblingFloorExampleReplay();
        testVerticalMirrorExampleReplay();
    testRotatorExampleReplaysBothPowerups();
        testRedGateUnlockStateSurvivesSolutionRoundTrip();
        testStateDigestTracksMechanicalStateAndController();
        testDruidTransformationSurvivesSolutionReplay();
        testRecordSerializeParse();
        testCanonicalCharacterNamesInRecordings();
        testWardrobeStateSurvivesSolutionRoundTrip();
        testLeverStateSurvivesSolutionRoundTrip();
        testDigestTracksGameplayContentOnly();
        testCoveredButtonDigestSurvivesPuzzleRoundTrip();
        testTimedSolveReplaysAndStoresWhileCurrentKeepsMoving();
        testCampaignTimedSolveStopsOnWinningCommit();
        testKeysOfASolutionLeaveOutWhatWasInVain();
        testPlaybackOfABoardThatNeverRests();
        testPlaybackStepsThroughTheMoves();
        testPlaybackStepsThroughTheCampaign();
        testRecordingsOfAPuzzleAreFound();
        testRecordingsKeepTheTimeThatPassed();
        testStoreRejectsIncompleteTimedCapture();
        testStoreKeepsOneShortestRecordingPerPuzzle();
        testStorePrefersPassingRecordingsOverShorterInvalidOnes();
        testStoreRestoresOriginalsWhenPublicationFails();
        testCoverageRequiresCurrentPassingRecording();
        testCoverageRejectsMatchingDigestWithInvalidReplay();
        testCoverageDraftMustMatchCurrentScreenAndHaveReason();
        testCoverageEnumeratesSparsePuzzleIds();
        testCoverageRejectsNoncanonicalPuzzleNames();
        testCurrentCampaignHasCompletePassingSolutionCoverage();
    } catch (const std::exception& error) {
        std::cerr << "SolutionReplayTests: unexpected exception: "
                  << error.what() << "\n";
        return 2;
    }
    if (failures == 0) {
        std::cout << "SolutionReplayTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "SolutionReplayTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
